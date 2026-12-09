/*
 * scene_title.c — title-screen scene module.
 *
 * Engine source: FUN_004733d5 (texture loader).
 *
 * Asset paths extracted from the unpacked binary's .rdata at
 *   VA 0x005c8688..0x005c86fc
 * via `tools/analyze/pe.py str <VA>`; the (w, h) pairs are the
 * literal arguments FUN_0047193c was called with — they match
 * each file's native resolution (as confirmed by spot-decoding
 * with `sprite_load` against `vendor/original`).
 *
 * The engine's first argument to FUN_0047193c (a "slot/category"
 * tag — 2 for these 7 entries) is the unload-grouping key. We do
 * not need it: our `scene_title_unload_assets` simply releases
 * every slot owned by this module.
 */

#include "choice_box.h"
#include "scene_title.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "audio.h"        /* audio_play_se_by_id for settings SE feedback */
#include "audio_fade.h"   /* slider get/set + apply for BGM/SE-A/SE-B rows */
#include "call_trace.h"   /* CALL_TRACE_ENTER_STUB at scene_title entry points */
#include "encyclopedia.h" /* the all-banks 図鑑 (FUN_0049f012(1)/f365/f8b8) — title submenu_state 3 */
#include "fade.h"         /* scene-fade phase-1 trigger + done query */
#include "movie.h"        /* FUN_0040cc87 — the attract movie */
#include "save_bank.h"    /* save_header_set_*_slider for persistence */
#include "scene.h"        /* g_scene_state transition on fade complete */
#include "settings.h"     /* non-audio rows 3 & 4 */
#include "settings_panel.h" /* the shared FUN_0049c050 render (pause Options arc) */
#include "sim.h"          /* g_sim_buttons for scene_title_sim_default */
#include "title_save_dialog.h" /* FUN_00434d6a/4356cd/etc. — title-frame cluster */
#include "title_continue_picker.h" /* continue/load slot picker (DAT_09643524==1) */
#include "save_picker.h"           /* g_save_picker_frame = _DAT_09643574 (shared breathe) */
#include "save_io.h"               /* save_io_scan_for_title_menu (FUN_0049a324) */
#include "save_work.h"             /* save_work_sync_from_save — populate g_work for the all-banks 図鑑 */
#include "stage_post_load.h"       /* FUN_00435c98 */
#include "music.h"                 /* music_clear_forced_track (FUN_00499560) */

scene_title_menu_t  g_scene_title_menu;
scene_title_anim_t  g_scene_title_anim;

const scene_title_asset_t scene_title_assets[SCENE_TITLE_TEX_COUNT] = {
    [SCENE_TITLE_TEX_BG2]     = { "bmp/title_bg2.bmp",     1024, 1024 },
    [SCENE_TITLE_TEX_01]      = { "bmp/title01.tga",        512,  256 },
    [SCENE_TITLE_TEX_FUKI]    = { "bmp/title_fuki.tga",     512, 1024 },
    [SCENE_TITLE_TEX_WAKU]    = { "bmp/title_waku.tga",    1024,  512 },
    [SCENE_TITLE_TEX_PAUSE]   = { "bmp/pause.tga",         1024,  512 },
    [SCENE_TITLE_TEX_RESULT]  = { "bmp/result_bord01.tga",  512,  256 },
    [SCENE_TITLE_TEX_DUNGEON] = { "bmp/dungeonbord.tga",   1024,  512 },
    [SCENE_TITLE_TEX_ITEM_WIN]= { "bmp/item_win.tga",      1024, 1024 },
};

/* ─── menu init (FUN_0049a43d) ───────────────────────────────────────── */

void scene_title_menu_init(const scene_title_save_t *save,
                           scene_title_menu_t *out)
{
    memset(out, 0, sizeof *out);

    /* The engine's literal "uVar1" bitmask. bit 0 = any cleared adv;
     * bit 1 = any bank has adv8 cleared. uVar1 == 3 ↔ both set. */
    const int uVar1 = (save->has_any_adv_cleared ? 1 : 0)
                    | (save->has_any_adv8_cleared ? 2 : 0);

    int count = 0;
    int *m    = out->items;

    /* Slot 0: New Game vs. (Continue + New). Engine flips between
     * the two flavours via item-code 0 vs. 5+4. */
    if ((uVar1 & 1) == 0) {
        m[count++] = SCENE_TITLE_MENU_NEW_GAME;          /* 0 */
    } else {
        m[count++] = SCENE_TITLE_MENU_CONT_HAS_SAVE;     /* 5 */
        m[count++] = SCENE_TITLE_MENU_NEW_HAS_SAVE;      /* 4 */
    }

    /* Survival unlock — engine literally checks `uVar1 == 3`, not
     * a bit test. Both flags must be set (Adventure 2 cleared on a
     * bank that also has Adventure 8 cleared). */
    if (uVar1 == 3) {
        m[count++] = SCENE_TITLE_MENU_SURVIVAL;          /* 6 */
    }

    /* Quick-Continue: scan-for-any-populated-bank result. Adds
     * item 1 once and sets the default cursor to it. */
    if (save->has_any_score) {
        out->default_cursor = count;
        m[count++] = SCENE_TITLE_MENU_CONTINUE_ANY;      /* 1 */
    }

    /* Ranking is always present. */
    m[count++] = SCENE_TITLE_MENU_RANKING;               /* 7 */

    /* Hidden character (DAT_056e5788) — note the engine *also*
     * unlocks this when (uVar1 & 1) is set, not only via the
     * dedicated flag. Engine quirk; reproduced. */
    if (save->hidden_char_unlocked || (uVar1 & 1)) {
        m[count++] = SCENE_TITLE_MENU_HIDDEN_CHAR;       /* 8 */
    }

    m[count++] = SCENE_TITLE_MENU_OPTIONS;               /* 2 */
    m[count++] = SCENE_TITLE_MENU_EXIT;                  /* 3 */

    out->count = count;

    /* Y-stride / Y-origin table from the count-based switch at the
     * tail of FUN_0049a43d:
     *
     *   count == 8 → stride 27, origin -36
     *   count == 7 → stride 30, origin -36
     *   count == 6 → stride 33, origin -30
     *   else       → stride 33, origin -16
     */
    if (count == 8) {
        out->y_stride = 27.0f;
        out->y_origin = -36.0f;
    } else if (count == 7) {
        out->y_stride = 30.0f;
        out->y_origin = -36.0f;
    } else if (count == 6) {
        out->y_stride = 33.0f;
        out->y_origin = -30.0f;
    } else {
        out->y_stride = 33.0f;
        out->y_origin = -16.0f;
    }
}

void scene_title_menu_init_fresh(scene_title_menu_t *out)
{
    const scene_title_save_t empty = {0};
    scene_title_menu_init(&empty, out);
}

/* ─── sim init + bare-path sim (FUN_0049a3a3 + FUN_0049a59e) ─────────── */

void scene_title_anim_init_fresh(scene_title_anim_t *out)
{
    /* FUN_0049a3a3 line-for-line: all counters zero, fold-out flag set. */
    memset(out, 0, sizeof *out);
    out->menu_folding_out = 1;
    /* `pending_action` lives outside the engine's BSS-zero region — our
     * own outbox field. -1 = no action pending. */
    out->pending_action   = SCENE_TITLE_ACTION_NONE;
    /* Continue/load is off by default; -1 = no slot loaded. (memset
     * already zeroed continue_mode.) */
    out->continue_load_bank = -1;
    /* Submenu fields land in their BSS-zero engine defaults: state=0
     * (main menu), cursor=0, dirty=0. memset above already zeroes
     * them — listed here for documentation. */
}

/* Engine button-mask bits (see input.h "input_binding_mask" docs):
 *   0x04 = UP, 0x08 = DOWN, 0x10 = A. The sim reads UP/DOWN from
 *   `held` (auto-repeat) and A from `pressed` (rising edge). */
#define TITLE_INPUT_RIGHT  SCENE_TITLE_INPUT_RIGHT
#define TITLE_INPUT_LEFT   SCENE_TITLE_INPUT_LEFT
#define TITLE_INPUT_UP     SCENE_TITLE_INPUT_UP
#define TITLE_INPUT_DOWN   SCENE_TITLE_INPUT_DOWN
#define TITLE_INPUT_A      SCENE_TITLE_INPUT_A
#define TITLE_INPUT_B      SCENE_TITLE_INPUT_B

/* SE resource IDs used by the title scene (FUN_00499519 call sites in
 * FUN_0049a59e). 0x143 = confirm / back, 0x146 = cursor tick. */
#define TITLE_SE_CONFIRM   0x0143
#define TITLE_SE_CURSOR    0x0146
#define TITLE_SE_CANCEL    0x013d

/* Settings submenu — 6 rows. Codes match the per-row dispatch in
 * FUN_0049a59e lines 371-475. */
#define SETTINGS_ROW_BGM       0
#define SETTINGS_ROW_SE_A      1
#define SETTINGS_ROW_SE_B      2
#define SETTINGS_ROW_SLIDER3   3
#define SETTINGS_ROW_SLIDER4   4
#define SETTINGS_ROW_CLEAR     5
#define SETTINGS_ROW_COUNT     6

/* ── settings submenu producer (FUN_0049a59e lines 371-475) ──────────
 *
 * Runs once per frame while `submenu_state == 2 && cursor_anim == 10`.
 * Reads the per-frame input masks, mutates the slider state, plays SE
 * feedback. Returns nothing — all state lives in `anim` + audio_fade
 * module + settings module.
 *
 * Bit-for-bit behaviour:
 *   - A or B pressed (rising edge): exit. Sets dirty=2 if was 1 (save
 *     on exit) else 3 (no-save exit). SE 0x143. Engine: line 379-386.
 *   - Row 5 + A: would open the "Clear all data?" modal. Modal flow
 *     isn't ported (no save IO yet); we play the entry SE (0x143)
 *     and consume the press but don't actually exit — engine fidelity
 *     for the input gate, deferred for the modal itself.
 *   - UP held (auto-repeat): cursor = (cursor + 5) % 6. SE 0x146.
 *   - DOWN held: cursor = (cursor + 7) % 6. SE 0x146.
 *   - LEFT held: dec slider at current row, clamped to 0 floor. Plays
 *     SE 0x146 (rows 1/3/4) or the filename feedback (row 2; engine
 *     uses FUN_0049933c on a specific path. Deferred — we play 0x146
 *     instead. See findings/title-settings-submenu.md #50). For row
 *     0 (BGM) NO SE plays; instead `audio_fade_apply(BGM)` re-applies
 *     the running music volume (engine line 457: FUN_00499583).
 *   - RIGHT held: symmetric inc, max 9 (audio rows) / 2 (slider3)
 *     / 1 (slider4).
 *   - Any successful slider change: set dirty = 1.
 *
 * The engine processes LEFT then RIGHT in an if/else (LEFT takes
 * precedence); we keep that ordering.
 */
static void scene_title_settings_apply_slider(int row, int delta, int *out_changed)
{
    *out_changed = 0;
    switch (row) {
    case SETTINGS_ROW_BGM: {
        int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_BGM);
        int nv = v + delta;
        if (nv < 0 || nv > 9) return;
        audio_fade_set_slider(AUDIO_FADE_CHANNEL_BGM, nv);
        save_header_set_bgm_slider(nv);  /* persist via save_io_write_arena at shutdown */
        audio_fade_apply(AUDIO_FADE_CHANNEL_BGM);
        *out_changed = 1;
        return;
    }
    case SETTINGS_ROW_SE_A: {
        int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_SE_A);
        int nv = v + delta;
        if (nv < 0 || nv > 9) return;
        audio_fade_set_slider(AUDIO_FADE_CHANNEL_SE_A, nv);
        save_header_set_se_slider(nv);
        audio_play_se_by_id(TITLE_SE_CURSOR);
        *out_changed = 1;
        return;
    }
    case SETTINGS_ROW_SE_B: {
        int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_SE_B);
        int nv = v + delta;
        if (nv < 0 || nv > 9) return;
        audio_fade_set_slider(AUDIO_FADE_CHANNEL_SE_B, nv);
        save_header_set_se_b_slider(nv);
        /* Engine plays a filename-based SE here (FUN_0049933c against
         * "re_sys01a_b" w/ inc-vs-dec path variants). Filename SE
         * loading isn't ported (separate from the resource-baked SE
         * table). Fall back to the universal cursor SE so the user
         * gets *some* feedback. Documented deviation. */
        audio_play_se_by_id(TITLE_SE_CURSOR);
        *out_changed = 1;
        return;
    }
    case SETTINGS_ROW_SLIDER3: {
        int v = settings_get_slider3();
        int nv = v + delta;
        if (nv < 0 || nv > SETTINGS_SLIDER3_MAX) return;
        settings_set_slider3(nv);
        audio_play_se_by_id(TITLE_SE_CURSOR);
        *out_changed = 1;
        return;
    }
    case SETTINGS_ROW_SLIDER4: {
        int v = settings_get_slider4();
        int nv = v + delta;
        if (nv < 0 || nv > SETTINGS_SLIDER4_MAX) return;
        settings_set_slider4(nv);
        audio_play_se_by_id(TITLE_SE_CURSOR);
        *out_changed = 1;
        return;
    }
    case SETTINGS_ROW_CLEAR:
        /* No slider on the clear-data row. */
        return;
    }
}

static void scene_title_settings_step(scene_title_anim_t *anim,
                                      uint16_t pressed,
                                      uint16_t held)
{
    const int row = (int)anim->submenu_cursor;

    /* The clear-data confirm (DAT_09643548, all_ida 112119): Yes → FUN_004902aa
     * (every save wiped, save.dat written) and the settings count as changed
     * (LABEL_186: DAT_09643560 = 1); No → back to the row. Either way the hand
     * snaps back to the row (FUN_00435693). */
    if (anim->clear_prompt) {
        const int r = choice_box_poll(pressed, 1);              /* FUN_00434ed2(1) */
        if (r == CB_OPT0) {
            anim->clear_prompt = 0;
            save_io_clear_all();                                /* FUN_004902aa */
            title_save_dialog_cursor_snap(168.0f, (float)(40 * row) + 168.0f);
            anim->settings_dirty = 1;
        } else if (r == CB_OPT1) {
            title_save_dialog_cursor_snap(168.0f, (float)(40 * row) + 168.0f);
            anim->clear_prompt = 0;
        }
        return;
    }
    /* Row 5 + A: "Clearing all data. Are you sure?" (FUN_00434def(msg, 0, 1)) */
    if (row == SETTINGS_ROW_CLEAR && (pressed & TITLE_INPUT_A)) {
        choice_box_open("Clearing all data. Are you sure?", 0, 1);
        anim->clear_prompt = 1;
        audio_play_se_by_id(TITLE_SE_CONFIRM);
        return;
    }

    /* A or B pressed: exit. Engine sets dirty 1→2 (exit-save) or
     * 0→3 (exit-no-save). The actual save + slide-out runs the
     * NEXT frame from the top-of-sim dispatch (`settings_dirty != 0`
     * branch). */
    if (pressed & (TITLE_INPUT_A | TITLE_INPUT_B)) {
        audio_play_se_by_id(TITLE_SE_CONFIRM);
        if (anim->settings_dirty == 1) {
            anim->settings_dirty = 2;
            title_save_dialog_cursor_set_visible(0);   /* LABEL_213: FUN_00435612 on the press (all_ida 112158) */
        } else {
            anim->settings_dirty = 3;                  /* the cursor goes in the exit handler, next tick */
        }
        return;
    }

    /* Cursor move. Engine checks UP and DOWN independently (not
     * else-if). On a real D-pad they're mutually exclusive, but we
     * mirror the engine's structure. */
    if (held & TITLE_INPUT_UP) {
        anim->submenu_cursor = (anim->submenu_cursor + 5) % SETTINGS_ROW_COUNT;
        audio_play_se_by_id(TITLE_SE_CURSOR);
        /* Ease the hand to the new row (FUN_00435710): x=168, y=row·40+168. */
        title_save_dialog_cursor_slide(168.0f,
                                       (float)anim->submenu_cursor * 40.0f + 168.0f);
    }
    if (held & TITLE_INPUT_DOWN) {
        anim->submenu_cursor = (anim->submenu_cursor + 7) % SETTINGS_ROW_COUNT;
        audio_play_se_by_id(TITLE_SE_CURSOR);
        title_save_dialog_cursor_slide(168.0f,
                                       (float)anim->submenu_cursor * 40.0f + 168.0f);
    }

    /* LEFT precedence over RIGHT (engine line 398). */
    int changed = 0;
    if (held & TITLE_INPUT_LEFT) {
        scene_title_settings_apply_slider((int)anim->submenu_cursor, -1, &changed);
    } else if (held & TITLE_INPUT_RIGHT) {
        scene_title_settings_apply_slider((int)anim->submenu_cursor, +1, &changed);
    }
    if (changed) {
        anim->settings_dirty = 1;
    }
}

/* ── settings exit handler (FUN_0049a59e top + LAB_0049a5d3) ────────
 *
 * Runs at the top of every sim tick. When `settings_dirty == 2 or 3`,
 * fold back to the main menu. Dirty=2 also triggers save-back (which
 * is stubbed — no save IO). Cursor on main menu seeks to the OPTIONS
 * row so the user lands where they came from. */
static void scene_title_settings_exit_handler(scene_title_anim_t *anim,
                                              const scene_title_menu_t *menu)
{
    if (anim->submenu_state != 2) return;
    if (anim->settings_dirty != 2 && anim->settings_dirty != 3) return;

    if (anim->settings_dirty == 2)
        save_io_commit_slot(-1);       /* FUN_004905a8(-1): the header (the options) → save.dat + _save.dat */

    anim->select_phase     = 0;
    anim->menu_folding_out = 1;        /* start slide-OUT */
    /* FUN_00435612 (the hand off) + FUN_0049a43d: the main menu rebuilt from
     * the arena — a "Clear Save Data" Yes drops Continue (rd probe
     * title-options-save-clear f247: 5 items → 4) */
    title_save_dialog_cursor_set_visible(0);
    if (menu == &g_scene_title_menu) {
        scene_title_save_t sv;
        int old[SCENE_TITLE_MENU_MAX];
        memcpy(old, g_scene_title_menu.items, sizeof old);
        save_io_scan_for_title_menu(&sv);
        scene_title_menu_init(&sv, &g_scene_title_menu);
        /* FUN_0049a43d writes only the rows it builds: the slots past the new
         * count keep the old list's codes */
        for (int i = g_scene_title_menu.count; i < SCENE_TITLE_MENU_MAX; i++)
            g_scene_title_menu.items[i] = old[i];
    }

    /* Seek main-menu cursor to the OPTIONS row (code 2). Engine
     * mirrors this so the user returns to the row they entered from. */
    anim->cursor_pos = 0;
    for (int i = 0; i < menu->count; i++) {
        if (menu->items[i] == SCENE_TITLE_MENU_OPTIONS) {
            anim->cursor_pos = (uint32_t)i;
            break;
        }
    }

    anim->settings_dirty = 0;
    anim->submenu_state  = 0;
}

/* ── Survival difficulty selector state machine ──────────────────────────
 *
 * Engine FUN_0049a59e L101138-L101195 — the `DAT_09643550 >= 1` arm of the
 * main-menu `else`.  Runs once per frame while the selector is open
 * (survival_state >= 1, main menu, cursor_anim == 0); it OWNS input then,
 * replacing the main-menu nav.  Drives the slide-in ramp 1→8, the
 * Hell/Normal toggle (with the shared hand cursor), the B-cancel slide-out
 * 8→0 back to the main menu, and the A-confirm closing ramp (survival_anim
 * 1→0xf) that hands off to the save picker.  Buttons are pressed-EDGE
 * (engine DAT_073dddd4): B=0x20, A=0x10, up/down=0xc. */
static void scene_title_survival_selector_tick(scene_title_anim_t *anim,
                                               uint16_t pressed)
{
    if (anim->survival_anim != 0) {
        /* A-confirm closing animation (engine L101140-L101166): hide the
         * shared cursor, ramp survival_anim 1→0xf, then open the save
         * picker seeded from the last-used slot. */
        title_save_dialog_cursor_set_visible(0);     /* FUN_00435612 */
        anim->survival_anim++;
        if (anim->survival_anim == 0xf) {
            anim->survival_anim = 0;
            /* Hand off to the picker. title_continue_picker_open already
             * models code 6 (cursor→0 + "choose a file" prompt). The
             * FUN_0049b4f4 survival bank-FILTER and the survival game
             * LAUNCH: see the PORT-DEBT in title_continue_picker.c.  survival_state is
             * deliberately left at 8: the render's `basex = 320 -
             * cursor_anim·64` slides the panel off-screen as the picker
             * slides in (the engine never clears it — cancelling the
             * picker returns to the selector). */
            title_continue_picker_open(SCENE_TITLE_MENU_SURVIVAL,
                                       save_header_get_last_slot());
            anim->submenu_state    = 1;   /* DAT_09643524 = 1 (picker)     */
            anim->menu_folding_out = 0;   /* DAT_09643528 = 0 (slide in)   */
            anim->continue_mode    = 0;   /* DAT_0438bed4 = 0              */
        }
        return;
    }

    if (anim->survival_slideout == 0) {
        /* Slide-in ramp then at-rest input (engine L101168-L101191). */
        anim->survival_state++;
        if (anim->survival_state < 9) {
            return;                       /* still sliding in */
        }
        anim->survival_state = 8;         /* pin at rest */
        title_save_dialog_cursor_set_visible(1);     /* FUN_0043561a */

        if (pressed & TITLE_INPUT_B) {
            /* B → slide out back to the main menu. */
            audio_play_se_by_id(TITLE_SE_CANCEL);    /* FUN_00499519(0x13d) */
            anim->survival_slideout = 1;
            title_save_dialog_cursor_set_visible(0); /* LAB_0049b162 */
        } else if (pressed & TITLE_INPUT_A) {
            /* A → begin the closing animation → picker handoff. */
            audio_play_se_by_id(TITLE_SE_CONFIRM);   /* FUN_00499519(0x143) */
            anim->survival_anim = 1;
            title_save_dialog_cursor_set_visible(0); /* LAB_0049b162 */
        } else if (pressed & (TITLE_INPUT_UP | TITLE_INPUT_DOWN)) {
            /* Up/Down toggle Hell↔Normal + ease the hand cursor to the
             * new row (y = option·0x24 + 272 → 272 or 308). */
            anim->survival_option ^= 1u;
            audio_play_se_by_id(TITLE_SE_CURSOR);    /* FUN_00499519(0x146) */
            const float cy = (float)(int)(anim->survival_option * 0x24u) + 272.0f;
            title_save_dialog_cursor_slide(170.0f, cy);  /* FUN_00435710 */
        }
        return;
    }

    /* B-cancel slide-out (engine L101193): ramp survival_state 8→0, then
     * return to the resting main menu (select_phase = 0, fold-out = 1). */
    anim->survival_state--;
    if (anim->survival_state == 0) {
        anim->survival_slideout = 0;
        anim->select_phase     = 0;       /* DAT_09643544 = 0 */
        anim->menu_folding_out = 1;       /* DAT_09643528 = 1 */
    }
}

void scene_title_sim(scene_title_anim_t *anim,
                     const scene_title_menu_t *menu,
                     uint16_t pressed,
                     uint16_t held)
{
    if (!anim || !menu) return;

    /* Engine FUN_0049a59e top: handle a pending settings exit. Runs
     * before the cursor_anim ramp so the slide-out animation can
     * begin on this same frame. */
    scene_title_settings_exit_handler(anim, menu);

    /* Engine FUN_0049a59e L53-77: fade-out countdown. Once the player
     * commits to NEW GAME / CONTINUE, `fade_counter` ticks every frame.
     * Menu input and cursor_anim ramp are gated out — only pulse_phase
     * continues (BG scroll keeps going). At 0x1e the engine fires the
     * scene-transition fade quad (FUN_004526f5 → fade_phase1_start);
     * the title's fade_counter keeps ticking. When fade_is_done()
     * returns 1, the engine transitions scene_state through 8
     * (LOADING) into the destination scene's init path. Destination
     * init isn't ported, so we set LOADING and let fade_render keep
     * drawing the fully-opaque black quad indefinitely. */
    if (anim->fade_counter > 0) {
        anim->fade_counter++;
        if (anim->fade_counter == 0x1e) {
            /* Engine FUN_0049a59e L65: FUN_004526f5(0, 0x11), DAT_0438b1e0
             * = 0 and FUN_00435c98 (the party's stage-entry seeds: HP / SP
             * and their gauges from the bank) — here, 17 frames before the
             * fade-end commit runs it again. */
            fade_phase1_start(0, 0x11);
            save_work_set_active_slot(0);
            stage_post_load_init();
        }
        if (anim->fade_counter >= 0x1e && fade_is_done()) {
            /* Engine FUN_0049a59e L63-77: LOADING → (save-bank reset
             * chain) → INGAME, all in one tick. The save-bank chain is
             * deferred (no readers ported yet); scene_post_fade_init()
             * collapses the transition to its observable endpoint. The
             * ingame scene's placeholder renderer takes over in
             * main.c's render_dispatch on the next frame. */
            scene_post_fade_init();
        }
        anim->pulse_phase++;
        return;
    }

    /* FUN_0049a3a3 line 239-250: cursor_anim slides toward 0 when
     * `menu_folding_out` is set, toward 10 when clear. */
    if (anim->menu_folding_out) {
        if (anim->cursor_anim > 0) {
            anim->cursor_anim--;
        }
        /* Fold-out complete → leave submenu state. Retail (FUN_0049a59e)
         * never clears DAT_09643524 on a back-out: it leaves the submenu
         * id set and relies on the render gate (`cursor_anim >= 1`,
         * FUN_0049c644 L101986/102014) to stop drawing the panel once it
         * has slid off-screen at cursor_anim == 0. The port keeps
         * `submenu_state` set through the slide too (so the picker/panel
         * renders sliding out, not popping) but DOES clear it here at
         * cursor_anim == 0, because the port's main-menu input gate (below)
         * keys on `submenu_state == 0`. Net behaviour is retail-identical:
         * the panel slides off, then main-menu input re-opens on the frame
         * cursor_anim reaches 0. (Steady-state submenu_state then reads 0
         * where retail's stale DAT_09643524 reads its last id — a benign
         * internal-flag difference with no render/input effect, since the
         * render gate is cursor_anim-gated.) */
        if (anim->cursor_anim == 0 && anim->submenu_state != 0) {
            anim->submenu_state = 0;
        }
    } else {
        if (anim->cursor_anim < 10) {
            anim->cursor_anim++;
        }
    }

    /* Submenu input — gated on cursor_anim == 10 (fully slid in).
     * Engine: lines 251-475 of 49a59e.c — states 2 (settings) and 3
     * (encyclopedia) are wired here; states 1/4 handled below / deferred. */
    if (anim->cursor_anim == 10 && anim->submenu_state == 2) {
        scene_title_settings_step(anim, pressed, held);
        anim->pulse_phase++;
        return;
    }

    /* All-banks ENCYCLOPEDIA (図鑑) — engine state DAT_09643524 == 3
     * (FUN_0049a59e L101020). encyclopedia_update (FUN_0049f365) runs the
     * grid nav off the shared button ring (g_sim_buttons[0]) and returns 1
     * on B — it plays its OWN close SE 0x13d internally. The title then
     * layers the menu-back beep 0x143 (FUN_00499519), resets the select
     * countdown, folds the panel out (slide back to the main menu), and
     * hides the shared hand cursor (FUN_00435612). The fold-out clause above
     * clears submenu_state once cursor_anim reaches 0. */
    if (anim->cursor_anim == 10 && anim->submenu_state == 3) {
        if (encyclopedia_update() == 1) {
            audio_play_se_by_id(TITLE_SE_CONFIRM);   /* FUN_00499519(0x143) */
            anim->select_phase     = 0;              /* DAT_09643544 = 0 */
            anim->menu_folding_out = 1;              /* DAT_09643528 = 1  */
            title_save_dialog_cursor_set_visible(0); /* FUN_00435612      */
        }
        anim->pulse_phase++;
        return;
    }

    /* Records / high-score screen — engine state DAT_09643524 == 4
     * (FUN_0049a59e L101019).  A display-only panel: either A or B closes it.
     * On `pressed & (A|B)` (engine `(DAT_073dddd4 & 0x30) != 0`) the engine
     * plays the menu-back beep 0x143, resets the select countdown, and folds
     * the panel out — the common LAB_0049aaff close tail `DAT_09643544 = 0;
     * DAT_09643528 = 1;`.  No hand cursor to hide (Records never showed one).
     * The fold-out clause above clears submenu_state once cursor_anim hits 0. */
    if (anim->cursor_anim == 10 && anim->submenu_state == 4) {
        if (pressed & (SCENE_TITLE_INPUT_A | SCENE_TITLE_INPUT_B)) {
            audio_play_se_by_id(TITLE_SE_CONFIRM);   /* FUN_00499519(0x143) */
            anim->select_phase     = 0;              /* DAT_09643544 = 0 */
            anim->menu_folding_out = 1;              /* DAT_09643528 = 1  */
        }
        anim->pulse_phase++;
        return;
    }

    /* Continue/load slot picker — engine state DAT_09643524 == 1
     * (FUN_0049a59e L100795). A on an occupied slot has already loaded
     * the save into the working arena (title_continue_picker_step);
     * we just start the fade into the in-game scene. B returns to the
     * main menu. */
    if (anim->cursor_anim == 10 && anim->submenu_state == 1) {
        int load_bank = -1;
        title_picker_result_t r =
            title_continue_picker_step((uint16_t)pressed, (uint16_t)held,
                                       &load_bank);
        if (r == TITLE_PICKER_LOAD) {
            /* Engine FUN_0049a59e L100907: DAT_0964351c++ (fade) after
             * FUN_00490259. DAT_0438bed4 stays 0 (CONTINUE). */
            anim->continue_mode      = 1;
            anim->continue_load_bank = load_bank;
            anim->fade_counter       = 1;
        } else if (r == TITLE_PICKER_CANCEL) {
            /* Back out. Engine FUN_0049a59e L101197 (the picker-cancel
             * 0x20→LAB_0049aaff fall-through): `DAT_09643544 = 0;
             * DAT_09643528 = 1;` — reset select_phase AND set the slide
             * direction to fold-out, while LEAVING DAT_09643524 (submenu
             * id) set. The select_phase reset is load-bearing: opening the
             * picker leaves it pinned at 0xf from the A-press countdown,
             * and the main-menu input gate (below) only runs when
             * select_phase == 0; without it the gate takes the countdown
             * `else` branch (a no-op at the pinned 0xf) forever — the
             * input soft-lock. We keep `submenu_state` set so the picker
             * renders sliding off-screen (the fold-out clause above clears
             * it once cursor_anim reaches 0). */
            anim->menu_folding_out = 1;
            anim->select_phase     = 0;
        }
        anim->pulse_phase++;
        return;
    }

    /* Survival difficulty selector (engine FUN_0049a59e: the DAT_09643550
     * >= 1 arm of the main-menu `else`). It REPLACES the main-menu input
     * while open. Snapshot the open state FIRST so (a) the code-6 dispatch's
     * survival_state = 1 (set in the main-menu block below) only engages the
     * selector NEXT frame — matching the engine's single top-of-frame
     * `DAT_09643550 < 1` test — and (b) the B-cancel frame that clears
     * survival_state back to 0 doesn't then also fall into the menu nav. */
    const int survival_active =
        (anim->cursor_anim == 0 && anim->submenu_state == 0
         && anim->survival_state >= 1);
    if (survival_active) {
        scene_title_survival_selector_tick(anim, pressed);
    }

    /* Main menu input — gated on cursor_anim == 0 && submenu_state == 0
     * (and survival_state == 0: the selector owns input while it's open).
     * Engine: line 491-552 (`else` of all the submenu state branches).
     */
    if (anim->cursor_anim == 0 && anim->submenu_state == 0
        && anim->survival_state == 0 && !survival_active) {
        if (anim->select_phase == 0) {
            anim->frame_counter++;

            /* Past 0x1bc6 (7110) the engine stops accepting cursor
             * input — input handling sits inside this `<` gate. At
             * frame == 0x1be4 (7140) it plays recet_op.wmv (below,
             * 0x49b3ed). */
            if (anim->frame_counter < 0x1bc6) {
                if (pressed & TITLE_INPUT_A) {
                    /* Start the select countdown. Engine plays the confirm
                     * SE 0x143 here via FUN_00499519. */
                    anim->select_phase = 1;
                    audio_play_se_by_id(TITLE_SE_CONFIRM);
                } else if (menu->count > 0) {
                    /* UP / DOWN move the cursor with engine wrap math:
                     *   UP   → (count - 1 + cursor) % count
                     *   DOWN → (count + 1 + cursor) % count
                     * Engine plays the cursor SE 0x146 on either move. The
                     * move (and so the SE) keys off `held` and auto-repeats
                     * while the direction is down — confirmed against retail
                     * (the title cursor scrolls + beeps continuously while
                     * held). Same per-move-SE pattern as the settings submenu
                     * above. (Repeat cadence is the held auto-repeat rate; the
                     * port currently moves once per frame — matching the
                     * engine's throttled repeat is a shared input-fidelity
                     * follow-up, see the settings submenu.) */
                    if (held & TITLE_INPUT_UP) {
                        anim->cursor_pos = (anim->cursor_pos
                                            + (uint32_t)(menu->count - 1))
                                           % (uint32_t)menu->count;
                        audio_play_se_by_id(TITLE_SE_CURSOR);
                    } else if (held & TITLE_INPUT_DOWN) {
                        anim->cursor_pos = (anim->cursor_pos
                                            + (uint32_t)(menu->count + 1))
                                           % (uint32_t)menu->count;
                        audio_play_se_by_id(TITLE_SE_CURSOR);
                    }
                }
            }
            /* 0x49b3ed: the attract movie (FUN_0040cc87); while it plays
             * FUN_0040cea6 holds the whole tick (sim_step_a).  On failure
             * the BGM id resets and the counter restarts. */
            if (anim->frame_counter == 0x1be4 && !movie_open("recet_op.wmv")) {
                g_music.current_track = -1;          /* DAT_005d1960 */
                anim->frame_counter = 0;
            }
        } else {
            /* Select-countdown branch. Engine (FUN_0049a59e L521-594):
             *   DAT_09643544 += 1;
             *   if (DAT_09643544 != 0xf) return;
             *   iVar1 = (&DAT_09643358)[DAT_09643540];   // menu item code
             *   switch (iVar1) {
             *     case 3:  PostMessageA(hwnd, WM_CLOSE, 0, 0);          // EXIT
             *     case 2:  DAT_09643524 = 2; DAT_09643528 = 0;          // OPTIONS
             *     case 7:  FUN_0049f012(1); DAT_09643524 = 3; ...       // RANKING
             *     case 8:  DAT_09643524 = 4; ...                        // HIDDEN
             *     case 0, 5: DAT_0964351c += 1; DAT_0438bed4 = 1;       // NEW (loading transition)
             *     case 1, 4: FUN_0049b537(); DAT_09643524 = 1; ...      // CONTINUE
             *     case 6:  DAT_09643550 += 1; ...                       // SURVIVAL
             *   }
             *
             * The engine does NOT reset DAT_09643544 here — it stays at
             * 0xf, but the dispatched action either closes the window
             * (EXIT) or sets `menu_folding_out = 0` so cursor_anim
             * starts incrementing, which gates this entire `cursor_anim
             * == 0` block out on subsequent frames.
             *
             * OPTIONS (code 2) is handled inline: state→2, cursor=0,
             * menu_folding_out=0 (start slide-in). Other codes publish
             * to `pending_action` for main.c.
             *
             * Dispatch is one-shot: fires on the frame select_phase
             * crosses 0→0xf (i.e., reaches 15 for the first time). After
             * that the phase pins at 0xf and the dispatch path is
             * skipped — the engine increments past 0xf instead of
             * pinning, but it gates the dispatch on `== 0xf` so the
             * net effect is the same. The pin is a port choice so
             * consumers can read the latched 0xf value any time. */
            if (anim->select_phase < 0xf) {
                anim->select_phase++;
                if (anim->select_phase == 0xf
                    && menu->count > 0
                    && anim->cursor_pos < (uint32_t)menu->count) {
                    const int code = menu->items[anim->cursor_pos];
                    if (code == SCENE_TITLE_MENU_OPTIONS) {
                        /* Engine FUN_0049a59e L534-543: enter settings. */
                        anim->submenu_state    = 2;
                        anim->submenu_cursor   = 0;
                        anim->menu_folding_out = 0;   /* slide submenu in */
                        /* Snap the shared hand cursor to settings row 0
                         * and show it (FUN_00435693). Target x is the
                         * absolute 168; y = row·40 + 168. */
                        title_save_dialog_cursor_snap(168.0f, 168.0f);
                    } else if (code == SCENE_TITLE_MENU_NEW_GAME
                            || code == SCENE_TITLE_MENU_CONT_HAS_SAVE) {
                        /* Engine FUN_0049a59e L101072: codes {0,5} →
                         * NEW game (DAT_0438bed4 = 1). Start the scene
                         * fade-out; the counter ticks at the top of
                         * every subsequent sim frame and the post-fade
                         * commit runs the fresh-bank new-game path. */
                        anim->continue_mode = 0;
                        anim->fade_counter  = 1;
                    } else if (code == SCENE_TITLE_MENU_CONTINUE_ANY
                            || code == SCENE_TITLE_MENU_NEW_HAS_SAVE) {
                        /* Engine FUN_0049a59e L101099: codes {1,4} →
                         * open the continue/load slot picker
                         * (DAT_09643524 = 1, DAT_0438bed4 = 0). The
                         * picker seeds its cursor from the last-used
                         * save slot and slides in like the settings
                         * submenu. (Code 4 = new-into-slot; only its
                         * load path is wired — see picker PORT-DEBT.) */
                        title_continue_picker_open(
                            code, save_header_get_last_slot());
                        anim->submenu_state    = 1;
                        anim->menu_folding_out = 0;   /* slide picker in */
                        /* LABEL_244: the hand eases to the picker (FUN_00435710(148, 292)) */
                        title_save_dialog_cursor_slide(148.0f, 292.0f);
                    } else if (code == SCENE_TITLE_MENU_RANKING) {
                        /* Engine FUN_0049a59e L101130: code 7 → the all-banks
                         * ENCYCLOPEDIA (図鑑). FUN_0049f012(1) rebuilds the
                         * catalog by ORing discovery across EVERY save bank
                         * (vs the pause's current-bank FUN_0049f012(0)), then
                         * submenu_state = 3 + slide-in. The common select tail
                         * FUN_0043561a shows the shared hand cursor (encyclopedia
                         * _setup already recomputed it to the first grid cell).
                         * (The port author's "RANKING" name is a misnomer — the
                         * dispatch + render are unambiguously the encyclopedia.) */
                        /* The engine reads ALL banks' discovery from the WORKING
                         * arena (DAT_044e3798), which it keeps populated from
                         * save.dat at the title. The port splits save (g_arena)
                         * from working (g_work) and only copies on game-load, so
                         * at the title g_work is empty — sync it from the save
                         * arena first (FUN_004902aa's memcpy step), else the scan
                         * finds zero discoveries and the grid renders empty.
                         * (In-game the pause path's working arena is already the
                         * loaded game, so this is title-only.) */
                        save_work_sync_from_save();
                        encyclopedia_setup(1);              /* FUN_0049f012(1) */
                        anim->submenu_state    = 3;        /* DAT_09643524 = 3 */
                        anim->menu_folding_out = 0;        /* slide in        */
                        title_save_dialog_cursor_set_visible(1); /* FUN_0043561a */
                    } else if (code == SCENE_TITLE_MENU_HIDDEN_CHAR) {
                        /* Engine FUN_0049a59e L101091: code 8 → the Records /
                         * high-score screen (submenu_state 4, render
                         * FUN_0049c439).  No setup fn (the record values are
                         * persistent save-header fields) and NO hand cursor: the
                         * engine `goto`s the dispatch tail directly, skipping the
                         * common FUN_0043561a cursor-show the picker/encyclopedia
                         * take — Records is a display-only panel with no
                         * navigable rows.  (The port author's "HIDDEN_CHAR" name
                         * is a misnomer; the dispatch + render are the Records
                         * screen.) */
                        anim->submenu_state    = 4;        /* DAT_09643524 = 4 */
                        anim->submenu_cursor   = 0;        /* DAT_09643530 = 0 */
                        anim->menu_folding_out = 0;        /* DAT_09643528 = 0 — slide in */
                    } else if (code == SCENE_TITLE_MENU_SURVIVAL) {
                        /* Engine FUN_0049a59e L101124: code 6 → open the
                         * Survival difficulty selector. Unlike every other
                         * row this is NOT a submenu_state — it sets
                         * survival_state = 1 (the slide-in ramp begins) and
                         * snaps the shared hand cursor to the top option
                         * (170, 272). The selector overlays the still-visible
                         * main menu; scene_title_survival_selector_tick (gated
                         * on survival_state >= 1, checked BEFORE this block so
                         * it engages next frame) drives the ramp/nav/confirm. */
                        anim->survival_state  = 1;     /* DAT_09643550 = 1 */
                        anim->survival_option = 0;     /* DAT_09643558 = 0 */
                        title_save_dialog_cursor_snap(170.0f, 272.0f); /* FUN_00435693 */
                    } else if (anim->pending_action == SCENE_TITLE_ACTION_NONE) {
                        anim->pending_action = code;
                    }
                }
            }
        }
    }

    /* LAB_0049b415: tail. Engine increments DAT_0964352c and calls
     * FUN_004356cd (a 3-line shake-effect helper that's a no-op at
     * BSS-zero; stubbed). */
    anim->pulse_phase++;
}

void scene_title_sim_default(void)
{
    /* E.2 probe — FUN_0049a59e @ 0x49a59e. Marked STUB because the
     * engine's title sim is 3719 B and we port only the menu cursor
     * + button handling subset.  Skipped engine logic includes:
     * save/load dialog state machine, DAT_09643520/24/28/40/44/60
     * settings-overlay state, FUN_00499519 SE pings on every cursor
     * move, attract-loop timer (DAT_09643518), and the "saving"
     * overlay path.  The call-count parity holds (we still fire
     * once per title frame), but the body is far from complete.
     *
     * Field-bearing stub (flow_diff): declare the title sim's persisted
     * menu state at entry — the values retail reads from its DAT_096435xx
     * globals at FUN_0049a59e's onEnter (mapping in scene_title.h).  These
     * are read pre-body (this frame's input == last frame's output), so a
     * [data] divergence here means the port's title-menu state stopped
     * tracking retail — the canonical signal that a skipped body branch is
     * load-bearing.  Joined to tools/flow/retail_fields.json by field name. */
    CALL_TRACE_BEGIN_STUB(0x49a59eu);
    CALL_TRACE_U32("frame_counter",   g_scene_title_anim.frame_counter);
    CALL_TRACE_U32("cursor_pos",      g_scene_title_anim.cursor_pos);
    CALL_TRACE_U32("cursor_anim",     g_scene_title_anim.cursor_anim);
    CALL_TRACE_U32("select_phase",    g_scene_title_anim.select_phase);
    CALL_TRACE_U32("pulse_phase",     g_scene_title_anim.pulse_phase);
    CALL_TRACE_I32("menu_folding_out", g_scene_title_anim.menu_folding_out);
    CALL_TRACE_I32("submenu_state",   g_scene_title_anim.submenu_state);
    CALL_TRACE_U32("submenu_cursor",  g_scene_title_anim.submenu_cursor);
    CALL_TRACE_I32("settings_dirty",  g_scene_title_anim.settings_dirty);
    CALL_TRACE_U32("fade_counter",    g_scene_title_anim.fade_counter);
    CALL_TRACE_END();

    /* Engine FUN_0049a59e entry (asm 0x49a5a2..0x49a5aa): FUN_00434d6a() ==
     * -1 (a message box is up — the New Game+ / Survival picker's "Please
     * choose a file" box) → return at once: no sim, no pulse counter, no
     * FUN_004356cd. */
    if (title_save_dialog_gate_tick() == -1)
        return;

    /* Dispatch off the global button ring (sim.c wrote it earlier in
     * the same sim_step_a call). The engine's button masks live at
     * DAT_073dddd4 / DAT_073dddd6 — player 0 only at this layer; the
     * second player's mask is never read by the title sim. */
    scene_title_sim(&g_scene_title_anim,
                    &g_scene_title_menu,
                    g_sim_buttons[0].pressed,
                    g_sim_buttons[0].held);

    /* Engine FUN_0049a59e L101201 tail: FUN_004356cd — anim counter
     * tick + shake interpolation step.  Runs regardless of which
     * branch the sim took above. */
    title_save_dialog_anim_tick();
}

/* ─── worker case-0: title re-init (FUN_004733d5 + FUN_0049a3a3) ──────────
 *
 * The engine's primary load worker (LAB_0045293d) dispatches on the scene
 * state; case 0 (TITLE) @ 0x452961 calls FUN_004733d5 then FUN_0049a3a3.
 * This runs on the worker thread whenever a scene returns to the title
 * (scene_state→0 + FUN_00452cde), so the title resumes in its resting
 * main-menu state rather than whatever sub-state it last held.  Before
 * this was registered, the pause-menu Exit-to-title left the title at its
 * stale boot-time Continue-picker sub-state (submenu_state==1) and the
 * load-game card list rendered instead of the menu. */
void scene_title_reinit(void)
{
    /* FUN_004733d5 — title asset (re)load: a faithful no-op (see the
     * scene_title_reinit banner in scene_title.h — the textures persist
     * from boot). */

    /* FUN_0049a3a3 body. */

    /* FUN_00434ce3 — DAT_0438b148 = 0 (the save/load dialog ramp counter). */
    title_save_dialog_set_active_counter(0);

    /* DAT_09643528 = 1 + the DAT_09643518..0964355c zero block: the port
     * carries this state in scene_title_anim_t, and anim_init_fresh is
     * exactly that reset (every counter 0, menu_folding_out = 1, submenu_
     * state = 0, continue_mode = 0). */
    scene_title_anim_init_fresh(&g_scene_title_anim);

    /* FUN_0049a43d — rebuild the menu entry list from the live save banks
     * (FUN_0049a324's bitmask), then seed the cursor to the quick-continue
     * default (engine DAT_09643540, set inside FUN_0049a43d). */
    {
        scene_title_save_t save;
        save_io_scan_for_title_menu(&save);
        scene_title_menu_init(&save, &g_scene_title_menu);
        g_scene_title_anim.cursor_pos =
            (uint32_t)g_scene_title_menu.default_cursor;
    }

    /* FUN_00435693(_DAT_005d1bc0=212.0, 0x43870000=270.0) then FUN_00435612
     * — snap the shared hand cursor home, then hide it (the title menu uses
     * its own fuki cursor glyph, not the shared hand). */
    title_save_dialog_cursor_snap(212.0f, 270.0f);
    title_save_dialog_cursor_set_visible(0);

    /* FUN_00499560 — release the in-game forced BGM override so the title
     * theme re-selects. */
    music_clear_forced_track();
}

/* TITLE_PICKER_READY source — the Continue/load slot picker (submenu_state 1)
 * is fully open and navigable: scene == TITLE, submenu_state == 1, and the
 * fold-in tween cursor_anim has reached its cap 10 (the exact gate the picker
 * nav runs under, scene_title.c L452 `cursor_anim == 10 && submenu_state == 1`;
 * the render slide x = 640 - cursor_anim*64 = 0 here, i.e. fully slid in). The
 * title picker has NO async asset load (unlike the pause submenus), so this is
 * a clean v3 join anchor: it fires at the same picker-relative frame on both
 * sides, making the post-open browse inputs picker-time-relative + the shared
 * breathe (g_save_picker_frame) aligned regardless of any boot→title skew. */
int scene_title_continue_picker_navigable(int scene_mode)
{
    return scene_mode == 0   /* ANCHOR_SCENE_TITLE */
        && g_scene_title_anim.submenu_state == 1
        && g_scene_title_anim.cursor_anim == 10;
}

/* TITLE_SETTINGS_READY source — the Options/settings submenu (submenu_state 2)
 * is fully open and navigable: scene == TITLE, submenu_state == 2, cursor_anim
 * == 10 (the gate its nav runs under, scene_title.c `cursor_anim == 10 &&
 * submenu_state == 2`). Like the picker, no async load ⇒ a clean +0-stretch v3
 * join anchor for the title settings render (FUN_0049c050). */
int scene_title_settings_navigable(int scene_mode)
{
    return scene_mode == 0   /* ANCHOR_SCENE_TITLE */
        && g_scene_title_anim.submenu_state == 2
        && g_scene_title_anim.cursor_anim == 10;
}

/* TITLE_ENCYCLOPEDIA_READY source — the all-banks 図鑑 (submenu_state 3) is fully
 * open + navigable: scene == TITLE, submenu_state == 3, cursor_anim == 10 (the
 * gate its nav runs under, scene_title.c `cursor_anim == 10 && submenu_state ==
 * 3`). Like the picker/settings, no async load ⇒ a clean +0-stretch v3 join for
 * the title encyclopedia render (FUN_0049f8b8). */
int scene_title_encyclopedia_navigable(int scene_mode)
{
    return scene_mode == 0   /* ANCHOR_SCENE_TITLE */
        && g_scene_title_anim.submenu_state == 3
        && g_scene_title_anim.cursor_anim == 10;
}

int scene_title_records_navigable(int scene_mode)
{
    return scene_mode == 0   /* ANCHOR_SCENE_TITLE */
        && g_scene_title_anim.submenu_state == 4
        && g_scene_title_anim.cursor_anim == 10;
}

int scene_title_survival_navigable(int scene_mode)
{
    /* The Survival difficulty selector is its OWN overlay, not a
     * submenu_state: it's fully open + at rest when survival_state == 8
     * with the main menu still up (submenu_state 0, cursor_anim 0). No
     * async load at the title ⇒ a clean +0-stretch v3 join. */
    return scene_mode == 0   /* ANCHOR_SCENE_TITLE */
        && g_scene_title_anim.submenu_state == 0
        && g_scene_title_anim.cursor_anim == 0
        && g_scene_title_anim.survival_state == 8;
}

#ifdef _WIN32

static sprite_t g_tex[SCENE_TITLE_TEX_COUNT];

int g_scene_title_assets_loaded = 0;

int scene_title_load_assets(IDirect3DDevice8 *dev)
{
    int loaded = 0;
    for (int i = 0; i < SCENE_TITLE_TEX_COUNT; i++) {
        const scene_title_asset_t *a = &scene_title_assets[i];
        if (sprite_load(dev, a->path, a->expected_w, a->expected_h,
                        &g_tex[i])) {
            loaded++;
        }
    }
    g_scene_title_assets_loaded = (loaded == SCENE_TITLE_TEX_COUNT) ? 1 : 0;
    return loaded;
}

const sprite_t *scene_title_get(int slot)
{
    if (slot < 0 || slot >= SCENE_TITLE_TEX_COUNT) {
        static const sprite_t empty = {0};
        return &empty;
    }
    return &g_tex[slot];
}

void scene_title_unload_assets(void)
{
    for (int i = 0; i < SCENE_TITLE_TEX_COUNT; i++) {
        sprite_destroy(&g_tex[i]);
    }
}

/* ─── render (FUN_0049c644 — bare path only) ─────────────────────────── */

#include "font_draw.h"
#include "render_quad.h"
#include "sysassets.h"          /* g_sysassets.item_win_tga (= DAT_073d8748) */
#include "scene1_top_hud.h"     /* scene1_top_hud_draw_number (FUN_00406a60) */
#include "scene1_merchant_hud.h"/* scene1_merchant_hud_draw_level (FUN_00481ec3) */

/* Lookup table at PE 0x005d1cd4 — 9 dwords mapping menu-code →
 * "cursor tile index" in fuki.tga. Extracted via
 *   tools/analyze/pe.py bytes 0x005d1cd4 36
 * Indexing is (row = idx / 4, col = idx % 4). Each tile is 224x128
 * pixels in fuki.tga; rows lay out vertically at 128px stride from
 * top y = 336 (=0x150). */
static const int title_cursor_glyph_lut[9] = {
    0, 1, 2, 3, 4, 0, 7, 6, 5,
};

/* Helper — bind one of our 7 textures and forward to render_quad_add,
 * WITHOUT flushing.  The engine accumulates same-texture quads into one
 * DrawPrimitiveUP batch and flushes only at a texture/state boundary; a
 * caller that draws several quads from the same sheet (the menu-item loop,
 * the selected-row decoration tiles) uses this + one trailing
 * render_quad_flush so the batch shape matches retail (FUN_0049c644 emits
 * the menu items as a single vcount=24 flush, the decoration tiles as one
 * vcount=18 flush). */
static void title_quad_add(IDirect3DDevice8 *dev, int slot,
                           float dx, float dy, float dw, float dh,
                           float sx0, float sy0, float sx1, float sy1,
                           uint32_t color)
{
    const sprite_t *s = &g_tex[slot];
    if (!s->tex) return;
    /* The engine sets the texture *before* each quad-add — every
     * quad in this scene rebinds. We follow the same pattern so
     * the flush emits all quads with their last-bound texture
     * (which the engine relies on too — DrawPrimitiveUP with a
     * single stage 0 binding per flush window). */
    render_quad_bind(dev, s);
    const float dst[4] = { dx, dy, dw, dh };
    const float src[4] = { sx0, sy0, sx1, sy1 };
    render_quad_add(dst, src, s->width, s->height, color);
}

/* Single-quad draw: add + immediate flush.  Used for the standalone
 * background images, each of which is a distinct texture and so flushes on
 * its own in retail too (one vcount=6 per quad). */
static void title_quad(IDirect3DDevice8 *dev, int slot,
                       float dx, float dy, float dw, float dh,
                       float sx0, float sy0, float sx1, float sy1,
                       uint32_t color)
{
    title_quad_add(dev, slot, dx, dy, dw, dh, sx0, sy0, sx1, sy1, color);
    render_quad_flush(dev);
}

/* ─── settings submenu render (FUN_0049c050) ─────────────────────────
 *
 * The title settings submenu and the pause Options submenu are the SAME
 * engine render — FUN_0049c050, called from BOTH the title (FUN_0049c644)
 * and the pause (FUN_0049404b).  Drive the ONE verified shared port
 * (settings_panel_render, settings_panel.c — the pause Options arc's, bit-
 * exact vs retail) instead of a divergent second copy.  g_scene_state picks
 * the row count: 6 on the title (adds the centered "Clear Save Data") / 5 in
 * the pause.  This also restores fidelity the old title copy had dropped: the
 * engine's ADDSIGNED→MODULATE2X back-to-back COLOROP writes (L35-36) and the
 * dirty-exit "Saving" overlay.
 *
 * The title passes its own dungeonbord instance (SCENE_TITLE_TEX_DUNGEON);
 * savewindow is NULL because the title doesn't load savewindow.tga (the
 * dirty-exit "Saving" overlay stays PORT-DEBT — inert unless a setting is
 * changed + exited, which the resting/nav scenarios never do).
 *
 * `cursor_row` = the active settings row 0..5; `saving_flag` mirrors the
 * engine's `DAT_09643560 == 2` test (passed through for fidelity).
 */
static void scene_title_settings_render_panel(IDirect3DDevice8 *dev,
                                              float ox, float oy,
                                              int cursor_row,
                                              int saving_flag)
{
    settings_panel_render(dev, &g_tex[SCENE_TITLE_TEX_DUNGEON], NULL,
                          ox, oy, cursor_row, saving_flag);
}

/* ── Continue / load slot-picker panel (submenu_state == 1) ──
 *
 * The title Continue/load picker and the pause Save submenu are the SAME engine
 * render — FUN_0049b556 (the horizontally-paged save-card grid), called from
 * BOTH FUN_0049c644 (title) and FUN_004812e4 (pause).  Drive the ONE verified
 * shared port (save_picker_render, save_picker.c) here instead of a divergent
 * second copy — the same single-render structure the engine has, and the lesson
 * of save-picker-shared-globals (two copies drift).  The title's old copy had
 * (a) skipped the off-screen wing rows retail draws (an extra `slot < 0` guard
 * FUN_0049b556 lacks) and (b) never drawn the bottom-right game-mode tag;
 * adopting save_picker_render closes both (the mode tag + the wings) plus
 * the >999h TIME clamp, from the objdump-faithful render.
 *
 * State copy: the picker globals FUN_0049b556 reads (perm/count/restricted/wing-
 * anim) come from g_title_continue_picker here (the pause Save submenu sets the
 * same globals from its own state).  The "Merchant Level" plaque texture
 * (pause.tga) is passed explicitly: at the TITLE g_scene_pause_pause is NOT
 * loaded (the pause scene owns + unloads it), so the title passes its own
 * SCENE_TITLE_TEX_PAUSE instance; everything else save_picker_render binds is a
 * sysasset (item_win, font) valid at the title.
 *
 * Args: `param_1` = the open slide X (= 640 - cursor_anim·64); `open` =
 * cursor_anim (0→10 slide-in; the wing gate draws the off-screen L/R pages once
 * fully open).  The breathe counter g_save_picker_frame + wing gate
 * g_save_picker_hpage_anim are shared with the pause (never reset — a Continue-
 * load carries its history into a later pause Save submenu; quirks §124/§125). */
static void scene_title_continue_render_panel(IDirect3DDevice8 *dev,
                                              float param_1, int open)
{
    const title_continue_picker_t *p = &g_title_continue_picker;
    if (!g_sysassets.item_win_tga.tex) return;

    /* Copy the title picker state into the shared FUN_0049b556 globals. */
    g_save_picker_count = p->slot_count;          /* DAT_005d1bbc (= 100) */
    for (int i = 0; i < p->slot_count && i < SAVE_PICKER_SLOTS; i++)
        g_save_picker_perm[i] = p->slot_index[i]; /* DAT_09643380[] (identity) */
    g_save_picker_restricted = p->overwrite_mode; /* DAT_09643564 (new-into-slot dim) */
    g_save_picker_hpage_anim = open;              /* DAT_09643520 wing gate (= cursor_anim) */
    /* g_save_picker_avail[] (per-slot availability) is only read in the
     * restricted/overwrite path; the title load path doesn't populate it
     * (see the PORT-DEBT in title_continue_picker.c; inert for a normal Continue
     * where overwrite_mode == 0). */

    /* param_6 — the A-confirm load-flash counter.  Engine FUN_0049a59e L101990
     * passes DAT_0964351c, the SAME global the title fade rides: 0 while
     * browsing, armed to 1 at confirm, then ++ to 0x1e, so the selected card
     * brightens during the fade-out.  The port keeps it as fade_counter. */
    const int phase = (int)g_scene_title_anim.fade_counter;

    /* The Merchant-Level plaque is the title's own pause.tga instance — the
     * pause scene's g_scene_pause_pause is unloaded at the title. */
    save_picker_render(dev, param_1, p->cursor, p->scroll,
                       p->vscroll_anim, p->hscroll_anim, phase,
                       &g_tex[SCENE_TITLE_TEX_PAUSE]);
}

/* ── Records / high-score screen (submenu_state == 4, FUN_0049c439) ──
 *
 * Engine FUN_0049c644 dispatches to FUN_0049c439 when cursor_anim > 0 &&
 * submenu_state == 4 — the title menu's code-8 row.  The port author's
 * "HIDDEN_CHAR" name is a misnomer (like "RANKING" was for the encyclopedia):
 * the dispatch + render are unambiguously the personal-best Records screen.  A
 * dungeonbord board (src 0,0,320,360) slides in from the right exactly like the
 * settings/encyclopedia panels (slide_x = 640 - cursor_anim·64), with 4 centered
 * label/value rows under the same ADDSIGNED→MODULATE2X COLOROP dance the settings
 * panel uses (grey 0xff7f7f7f, scale 0.8):
 *
 *   Record End-game Score   "%d pt"  / "-- pt"   (DAT_056e60f4)
 *   Record End-game Money   "%d pix" / "-- pix"  (DAT_056e60f8)
 *   Survival Hell Record    "Day %d" / "Day --"  (DAT_056e60fc)
 *   Normal Survival Record  "Day %d" / "Day --"  (DAT_056e60f0)
 *
 * The four record values are persistent save-HEADER fields: the engine's save
 * arena base is DAT_056e5770 (FUN_004905a8 writes the whole arena from there),
 * and DAT_056e60f0/f4/f8/fc sit at arena offsets 0x980/0x984/0x988/0x98c — inside
 * the 0xb10-byte header, so they round-trip through save.dat and are already in
 * the port's g_arena at the title (no separate loader).  The end-of-game producers
 * (FUN_0049d8a4/db8a) that WRITE them stay unported until the game-completion arc —
 * they only matter mid game-over.  0 => "--".
 *
 * The caller passes the constant base y 48.0 (0x42400000) as param_2 and a third
 * arg (DAT_09643530, the submenu cursor) the body ignores — Records has no
 * navigable rows. */
static void scene_title_records_render(IDirect3DDevice8 *dev, float slide_x)
{
    static const char *const labels[4] = {
        "Record End-game Score",
        "Record End-game Money",
        "Survival Hell Record",
        "Normal Survival Record",
    };

    /* board: dungeonbord.tga src(0,0,320,360) → dst(slide_x+160, 80, 320, 360),
     * MODULATE (engine FUN_0049c439 head). */
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    title_quad(dev, SCENE_TITLE_TEX_DUNGEON,
               slide_x + 160.0f, 80.0f, 320.0f, 360.0f,
               0.0f, 0.0f, 320.0f, 360.0f,
               0xFFFFFFFFu);

    /* text under MODULATE2X (engine writes ADDSIGNED then MODULATE2X back-to-
     * back; the second wins — same as the settings panel). */
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_ADDSIGNED);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE2X);

    /* record values from the save-arena header (see header comment). */
    const int32_t *hdr = (const int32_t *)save_arena_base();
    const int32_t rec[4] = {
        hdr[0x261],  /* 0x984 — DAT_056e60f4 end-game score   */
        hdr[0x262],  /* 0x988 — DAT_056e60f8 end-game money   */
        hdr[0x263],  /* 0x98c — DAT_056e60fc survival-hell days */
        hdr[0x260],  /* 0x980 — DAT_056e60f0 normal-survival days */
    };

    const float text_x = slide_x + 320.0f;   /* engine local_8 = param_1 + 320 */
    char buf[64];
    for (int row = 0; row < 4; row++) {
        const float label_y = (float)row * 76.0f + 128.0f;   /* row*76 + (48+80) */
        font_draw_text_centered(dev, text_x, label_y,
                                labels[row], 0xff7f7f7fu, 0.8f);
        switch (row) {
        case 0:
            if (rec[0]) snprintf(buf, sizeof buf, "%d pt",  rec[0]);
            else        snprintf(buf, sizeof buf, "-- pt");
            break;
        case 1:
            if (rec[1]) snprintf(buf, sizeof buf, "%d pix", rec[1]);
            else        snprintf(buf, sizeof buf, "-- pix");
            break;
        case 2:
            if (rec[2]) snprintf(buf, sizeof buf, "Day %d", rec[2]);
            else        snprintf(buf, sizeof buf, "Day --");
            break;
        default:
            if (rec[3]) snprintf(buf, sizeof buf, "Day %d", rec[3]);
            else        snprintf(buf, sizeof buf, "Day --");
            break;
        }
        font_draw_text_centered(dev, text_x, label_y + 32.0f,
                                buf, 0xff7f7f7fu, 0.8f);
    }

    /* restore MODULATE (engine FUN_0049c439 tail). */
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
}

void scene_title_render(IDirect3DDevice8 *dev,
                        const scene_title_menu_t *menu,
                        const scene_title_anim_t *anim)
{
    if (!dev || !menu || !anim) return;

    /* E.2 probe — FUN_0049c644 @ 0x49c644. Marked STUB because the
     * engine's title render is 3233 B and we port only the BG + menu-
     * items subset.  Skipped engine logic includes: save/load dialog
     * frame, settings/options panel, attract-loop fade, the
     * DAT_09643518 timeout banner, and the cursor-shake overlay. */
    CALL_TRACE_ENTER_STUB(0x49c644u);

    render_quad_state_setup(dev);

    /* ── background bg2.bmp ────────────────────────────────────────────
     * Vertical scroll: src.top_y = 360 - (frame * 360 / 7140). On a
     * fresh boot (frame_counter == 0) that's exactly 360, so we sample
     * the 640x480 window at (0, 360)..(640, 840) of the 1024x1024
     * texture. */
    const float scroll_y = 360.0f
        - ((float)anim->frame_counter * 360.0f) / 7140.0f;
    title_quad(dev, SCENE_TITLE_TEX_BG2,
               0.0f, 0.0f, 640.0f, 480.0f,
               0.0f, scroll_y, 640.0f, scroll_y + 480.0f,
               0xFFFFFFFF);

    /* ── waku frame overlay (full screen, opaque tex with alpha cutouts) */
    title_quad(dev, SCENE_TITLE_TEX_WAKU,
               0.0f, 0.0f, 640.0f, 480.0f,
               0.0f, 0.0f, 640.0f, 480.0f,
               0xFFFFFFFF);

    /* ── fuki corner element ──────────────────────────────────────────
     * 416x32 strip pulled from (0, 992)..(416, 1024) of fuki.tga. */
    title_quad(dev, SCENE_TITLE_TEX_FUKI,
               112.0f, 448.0f, 416.0f, 32.0f,
               0.0f, 992.0f, 416.0f, 1024.0f,
               0xFFFFFFFF);

    /* ── title01 animated band ────────────────────────────────────────
     * The engine derives a base offset `local_14 = -cursor_anim * 64`
     * once and reuses it for the band, the menu items, and the
     * selected-row decoration tiles. At fresh boot (cursor_anim == 0)
     * `slide` is 0. */
    const float slide = -(float)(int)anim->cursor_anim * 64.0f;
    title_quad(dev, SCENE_TITLE_TEX_01,
               slide + 64.0f, 0.0f, 512.0f, 256.0f,
               0.0f, 0.0f, 512.0f, 256.0f,
               0xFFFFFFFF);

    /* ── menu items loop ──────────────────────────────────────────────
     * Each item is a 160x32 tile (scale 1.0 selected, 0.8 not) pulled
     * from fuki.tga at (224, code*32)..(384, (code+1)*32). Y position
     * is `index * y_stride + y_origin + 288 - 16*scale`. Colour for
     * the selected slot pulses via sin(select_phase*pi/15); other
     * items use the bit-pattern 0x95 (= 149) as a flat grey. Both
     * paths build a `0xFF | r<<16 | g<<8 | b` greyscale.
     *
     * Blend is D3DTOP_ADDSIGNED (= 8), not D3DTOP_ADD (= 7) — engine
     * FUN_0049c644 L80 passes 8 as the third arg to
     * SetTextureStageState(0, D3DTSS_COLOROP, …). D3DTOP_ADD clips
     * highlights to white and the menu items look washed out;
     * D3DTOP_ADDSIGNED subtracts 0.5 from one term first, preserving
     * the per-item contrast the engine intends. */
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_ADDSIGNED);

    const int selected_idx = (int)anim->cursor_pos;
    for (int i = 0; i < menu->count; i++) {
        const int code  = menu->items[i];
        float scale     = 0.8f;
        /* Engine stores the unselected brightness as the float literal
         * 1.33123e-43 (FUN_0049c644 `else` branch) — a denormal whose 32-bit
         * pattern reinterpreted as an int is 95 (0x5f), the grey byte.  An
         * earlier port read this as "0x95" (a hex/decimal slip: 95 decimal is
         * 0x5f, not 0x95=149), which over-brightened every unselected item.
         * Confirmed 1:1 vs retail via the flow-trace (render_quad_add diffuse
         * = 0xff5f5f5f); cross-checked by the selected-clamp denormal
         * 3.57331e-43 = bit pattern 255 = 0xff.  See engine-quirks. */
        uint32_t bright = 0x5f;  /* 95 = bits of the engine's 1.33123e-43 */

        if (i == selected_idx) {
            scale = 1.0f;
            /* Two sin pulses modulate brightness. Ghidra hides the
             * FPU scale factor inside __ftol; the engine (FUN_0049c644
             * @ 0x49c8ce..0x49c95d) writes `0x7f - iVar1` and
             * `0x20 - iVar1`, where iVar1 = ftol(f32(sin) * SCALE) and
             * the SCALE multiplicands are NEGATIVE float32 constants
             * read straight from .rdata:
             *   SCALE1 @ 0x519468 = -128.0   (select pulse)
             *   SCALE2 @ 0x519820 =  -32.0   (idle pulse)
             * trunc(-x) == -trunc(x), so `0x7f - ftol(sin*-128)`
             * collapses to `0x7f + ftol(sin*128)`. The effective
             * formulas are therefore:
             *   v  = 0x7f + 128 * sin(select_phase * π / 15)
             *   v += 0x20 +  32 * sin((pulse_phase % 45) * 2π / 45)
             * (NB the engine fst's sin to float32 BEFORE the *SCALE
             * fmul — sinf() already returns float32, so this matches.)
             * On a fresh boot (both phases zero) v = 0x9f, slightly
             * brighter than the unselected 0x5f default — enough for
             * ADDSIGNED to show the item as "selected". At press
             * midpoint sin(a)=1 → v peaks near 0xff (clamped).
             *
             * The select scale was previously misread as 127 (a guess);
             * objdump'd as -128 on 2026-06-05 after flow_diff surfaced a
             * 1-LSB select-glyph divergence (port 249 / retail 250) on
             * the title-z-press frame-35 select countdown. Frida-read the
             * render-time counters (select=6,pulse=36, identical both
             * sides) to rule out a phase offset, then read the binary.
             * -128 reproduces retail bit-exactly across the whole ramp;
             * 127 missed only that one frame. See engine-quirks. */
            const float a = (float)anim->select_phase * 3.1415927f / 15.0f;
            const float b = (float)(anim->pulse_phase % 0x2d)
                          * 6.2831855f / 45.0f;
            int v = 0x7f + (int)(sinf(a) * 128.0f);
            v +=    0x20 + (int)(sinf(b) *  32.0f);
            if (v > 0xff) v = 0xff;
            if (v < 0)    v = 0;
            bright = (uint32_t)v;
        }

        const uint32_t color = 0xff000000u
                             | (bright << 16) | (bright << 8) | bright;
        const float dst_x = slide + 320.0f - scale * 80.0f;
        const float dst_y = (float)i * menu->y_stride + menu->y_origin
                          + 288.0f - scale * 16.0f;
        title_quad_add(dev, SCENE_TITLE_TEX_FUKI,
                       dst_x, dst_y, scale * 160.0f, scale * 32.0f,
                       224.0f, (float)(code * 32),
                       384.0f, (float)((code + 1) * 32),
                       color);
    }
    /* One flush for the whole menu-item batch (retail FUN_0049c644: a
     * single vcount = count*6 DrawPrimitiveUP under the ADDSIGNED state,
     * right before COLOROP is restored to MODULATE for the decorations). */
    render_quad_flush(dev);

    /* ── selected-item highlight overlay ──────────────────────────────
     * Restores MODULATE. Then draws three decoration tiles on top of
     * the selected menu row:
     *   1. Top-corner strip at (224, 32)..(384, 64) of fuki.tga, sized
     *      224x112 dst, positioned at selected_y + 216.
     *   2. The big cursor-glyph (224x128) pulled from a 4-col grid at
     *      (lut/4 * 224, lut%4 * 128 + 336) of fuki.tga.
     *   3. A small label strip (192x16) from (0, 144)..(192, 160). */
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);

    if (menu->count > 0) {
        const int sel = selected_idx;
        const int code = menu->items[sel];
        const float sy = (float)sel * menu->y_stride + menu->y_origin;
        const int lut = (code >= 0 && code < 9)
                          ? title_cursor_glyph_lut[code] : 0;

        /* Tiles 1-3 are all FUKI sheet quads under MODULATE — retail
         * (FUN_0049c644) accumulates them into ONE vcount=18 flush. Add
         * without flushing; one render_quad_flush after tile 3. */

        /* Tile 1 — decorative outline frame (224×112) pulled from
         * (0, 0)..(224, 112) of fuki. dst.x = slide + 32. */
        title_quad_add(dev, SCENE_TITLE_TEX_FUKI,
                       slide + 32.0f, sy + 216.0f, 224.0f, 112.0f,
                        0.0f,  0.0f, 224.0f, 112.0f,
                       0xFFFFFFFF);

        /* Tile 2 — the BIG label glyph (e.g. "New Game") via the
         * 9-entry LUT at PE 0x005d1cd4. fuki has a 4-column grid of
         * 224×128 tiles starting at y = 0x150 (336). dst overlaps
         * tile 1 at the same (x, y) — modulate blend stacks them. */
        const float glyph_x0 = (float)((lut / 4) * 0xe0);
        const float glyph_y0 = (float)((lut % 4) * 0x80 + 0x150);
        const float glyph_x1 = (float)(((lut / 4) + 1) * 0xe0);
        const float glyph_y1 = (float)((lut % 4) * 0x80 + 0x1d0);
        title_quad_add(dev, SCENE_TITLE_TEX_FUKI,
                       slide + 32.0f, sy + 216.0f, 224.0f, 128.0f,
                       glyph_x0, glyph_y0, glyph_x1, glyph_y1,
                       0xFFFFFFFF);

        /* Tile 3 — small 192×16 ribbon below the label at
         * (slide + 224, sy + 296). Source (0, 144)..(192, 160). */
        title_quad_add(dev, SCENE_TITLE_TEX_FUKI,
                       slide + 224.0f, sy + 296.0f, 192.0f, 16.0f,
                       0.0f, 144.0f, 192.0f, 160.0f,
                       0xFFFFFFFF);
        render_quad_flush(dev);   /* one flush for tiles 1-3 (vcount=18) */
    }

    /* ── Survival difficulty selector overlay ─────────────────────────
     * Engine FUN_0049c644 @ 0x49cbe8 (`if (0 < DAT_09643550)`). Drawn over
     * the still-visible main menu (NOT gated on submenu_state) whenever the
     * selector is open. Two parts under COLOROP=ADDSIGNED:
     *
     *   backdrop — savewindow.tga (g_sysassets, &DAT_073d8dc0), the SAME
     *     512×128 banner the choice box uses, src(0,0,512,128), diffuse
     *     grey 0xff7f7f7f, alpha = (int)(t·255). It slides/grows with the
     *     ramp t = survival_state/8: dst(basex − t·256, 288 − t·64,
     *     t·512, t·128), where basex = 320 − cursor_anim·64 (= `slide` +
     *     320; the cursor_anim term slides the panel off-screen left as
     *     the picker folds in after an A-confirm).
     *
     *   two labels ("Survival Hell" y=264, "Normal Survival" y=296),
     *     centered at basex, scale 1.0, greyscale ARGB. The SELECTED row
     *     (survival_option) gets a sin-pulse value 127 + sin(survival_anim·
     *     π/15)·64 (so a bright 127 at rest, flashing during the A-confirm
     *     close ramp); the other row is a flat grey 0x60. Both carry the
     *     ramp `alpha`. COLOROP resets to MODULATE at the tail.
     *
     * Geometry/consts transcribed from objdump 0x49cbe8-0x49cde6 (the
     * decompile drops the FPU). See findings/title-survival-RE.md. */
    if (anim->survival_state > 0) {
        const float t = (float)(int)anim->survival_state / 8.0f;
        const float basex = slide + 320.0f;            /* slide = -cursor_anim·64 */
        const uint32_t alpha = (uint32_t)(int)(t * 255.0f);

        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP,
                                              D3DTOP_ADDSIGNED);
        sprite_t *bg = &g_sysassets.savewindow_tga;
        if (bg->tex != NULL) {
            const float dst[4] = { basex - t * 256.0f, 288.0f - t * 64.0f,
                                   t * 512.0f, t * 128.0f };
            const float src[4] = { 0.0f, 0.0f, 512.0f, 128.0f };
            render_quad_bind(dev, bg);
            render_quad_add(dst, src, bg->width, bg->height, 0xff7f7f7fu);
            render_quad_flush(dev);
        }

        /* selected-row sin pulse (0x40490fdb·1/15 = survival_anim·π/15). */
        const int pulse = (int)(127.0f
            + sinf((float)anim->survival_anim * 3.1415927f / 15.0f) * 64.0f);
        const int c0 = (anim->survival_option == 0) ? pulse : 0x60;
        const int c1 = (anim->survival_option == 0) ? 0x60  : pulse;
        const uint32_t col0 = (alpha << 24)
            | ((uint32_t)c0 << 16) | ((uint32_t)c0 << 8) | (uint32_t)c0;
        const uint32_t col1 = (alpha << 24)
            | ((uint32_t)c1 << 16) | ((uint32_t)c1 << 8) | (uint32_t)c1;
        font_draw_text_centered(dev, basex, 264.0f, "Survival Hell",   col0, 1.0f);
        font_draw_text_centered(dev, basex, 296.0f, "Normal Survival", col1, 1.0f);

        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP,
                                              D3DTOP_MODULATE);
    }

    /* Settings submenu overlay — engine FUN_0049c644 lines 229-256
     * dispatches to FUN_0049c050 when cursor_anim > 0 and submenu_state
     * == 2. The panel slides in from the right as cursor_anim ramps
     * 0 → 10, anchored at x = 640 - cursor_anim * 64. Fade-in (state==4)
     * and load-game (state==1) branches in the same arm of the engine
     * stay deferred — their producers haven't ported. */
    if ((int)anim->cursor_anim > 0 && anim->submenu_state == 2) {
        const float ox = 640.0f - (float)(int)anim->cursor_anim * 64.0f;
        const float oy = 48.0f;            /* engine: 0x42400000 */

        scene_title_settings_render_panel(dev, ox, oy,
                                          (int)anim->submenu_cursor,
                                          anim->settings_dirty == 2);

        /* Header tab chrome — item_win.tga sub-tile drawn over the
         * top of the panel area. Engine: FUN_0049c644 L234-244. */
        title_quad(dev, SCENE_TITLE_TEX_ITEM_WIN,
                   ox + 200.0f, 48.0f, 240.0f, 80.0f,
                   448.0f, 816.0f, 688.0f, 896.0f,
                   0xFFFFFFFFu);

        /* "Options" label tile — same 160x32 menu-item tile from fuki
         * that the main menu uses, drawn at code-2 row (`OPTIONS`).
         * Engine: FUN_0049c644 L245-255. */
        title_quad(dev, SCENE_TITLE_TEX_FUKI,
                   ox + 240.0f, 68.0f, 160.0f, 32.0f,
                   224.0f, 64.0f, 384.0f, 96.0f,
                   0xFFFFFFFFu);
    }

    /* Continue / load slot picker — engine FUN_0049c644 dispatches to
     * FUN_0049b556 when cursor_anim > 0 and submenu_state == 1. Slides
     * in from the right like settings (x = 640 - cursor_anim * 64). */
    if ((int)anim->cursor_anim > 0 && anim->submenu_state == 1) {
        const float ox = 640.0f - (float)(int)anim->cursor_anim * 64.0f;
        scene_title_continue_render_panel(dev, ox, (int)anim->cursor_anim);

        /* Header banner — engine FUN_0049c644 L101991-102012, drawn after
         * FUN_0049b556 returns: the item_win gold tab (448,816)-(688,896)
         * + the fuki "Continue/Load" menu-item tile (code 1, src y 32-64).
         * Same chrome the settings header uses, at y=0/20 instead of 48/68. */
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        title_quad(dev, SCENE_TITLE_TEX_ITEM_WIN,
                   ox + 200.0f, 0.0f, 240.0f, 80.0f,
                   448.0f, 816.0f, 688.0f, 896.0f,
                   0xFFFFFFFFu);
        title_quad(dev, SCENE_TITLE_TEX_FUKI,
                   ox + 240.0f, 20.0f, 160.0f, 32.0f,
                   224.0f, 32.0f, 384.0f, 64.0f,
                   0xFFFFFFFFu);
    }

    /* All-banks ENCYCLOPEDIA (図鑑) — engine FUN_0049c644 L102070 dispatches
     * to FUN_0049f8b8 when cursor_anim > 0 && submenu_state == 3. The catalog
     * (built across every save bank by encyclopedia_setup(1) at open) slides in
     * from the right exactly like the picker/settings: x = 640 - cursor_anim*64
     * (0 = fully in). The render is the SAME FUN_0049f8b8 the pause Encyclopedia
     * uses (verified BIT-EXACT there 2026-06-15); the catalog is an OVERLAY (no
     * full-screen backdrop), so the title town shows through the empty grid. The
     * pause.tga `board` (completion panel + slot frames) must be the title's OWN
     * instance — g_scene_pause_pause is unloaded here (same split as the picker
     * plaque), else the board draws vanish. */
    if ((int)anim->cursor_anim > 0 && anim->submenu_state == 3) {
        encyclopedia_render(dev,
                            640.0f - (float)(int)anim->cursor_anim * 64.0f,
                            0.0f,
                            &g_tex[SCENE_TITLE_TEX_PAUSE]);
    }

    /* Records / high-score screen — engine FUN_0049c644 (state-4 arm)
     * dispatches to FUN_0049c439 when cursor_anim > 0 && submenu_state == 4.
     * Slides in from the right like the other submenus (x = 640 -
     * cursor_anim·64), then draws the same item_win gold tab + the fuki
     * code-8 menu-item label as a header — identical to the settings chrome
     * but the fuki source y is code·32 = 256 (settings uses code 2 → 64). The
     * chrome draws under the MODULATE the records render leaves active. */
    if ((int)anim->cursor_anim > 0 && anim->submenu_state == 4) {
        const float ox = 640.0f - (float)(int)anim->cursor_anim * 64.0f;
        scene_title_records_render(dev, ox);

        title_quad(dev, SCENE_TITLE_TEX_ITEM_WIN,
                   ox + 200.0f, 48.0f, 240.0f, 80.0f,
                   448.0f, 816.0f, 688.0f, 896.0f,
                   0xFFFFFFFFu);
        title_quad(dev, SCENE_TITLE_TEX_FUKI,
                   ox + 240.0f, 68.0f, 160.0f, 32.0f,
                   224.0f, 256.0f, 384.0f, 288.0f,
                   0xFFFFFFFFu);
    }

    /* Final flush guard — restore additive→modulate already done. */
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);

    /* Engine FUN_0049c644 L102078-L102080 tail: three render helpers
     * for the dialog/overlay layer.  All three short-circuit on their
     * respective BSS-zero gates in normal play, but the function calls
     * themselves are unconditional — the diff tool sees count parity
     * regardless. */
    title_save_dialog_secondary_render();
    title_save_dialog_cursor_render(dev);
    title_save_dialog_render(dev);

    /* Smoke-test "openrecet 0.1" font draw removed 2026-05-27:
     * pre_3d_trace diff showed it was responsible for +12
     * render_quad_add calls per title frame vs retail (one quad per
     * glyph).  Restore (gated on a flag, not hot path) if we need to
     * eyeball the font atlas again. */
}

#endif /* _WIN32 */
