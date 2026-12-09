/*
 * scene_pause.c — see scene_pause.h.
 *
 * Engine sources:
 *   - Unnamed FPU init @ 0x435873 (86 bytes; Ghidra missed it)
 *   - FUN_00473a3e         @ 0x473a3e (453 bytes)
 *
 * Both fire from the C4E secondary worker thread proc (LAB_00452c4e at
 * 0x452c4e), in that order, before the shared cleanup tail.
 */

#include "scene_pause.h"

#include <string.h>

#include "worker_load.h"
#include "sim.h"     /* the ramp counters g_sim_counter_998/99c + g_sim_mode_9a0
                      * (engine DAT_06a49998/9c/a0), g_sim_buttons[0] (input) */
#include "scene.h"   /* g_scene_state (engine DAT_0438b1c0) */
#include "scene1_day_close.h" /* day_close_b4e0 — no ESC pause during the night exchange */
#include "scene_day_end.h"   /* pause action 1: the day-end summary (FUN_0048da71/473618) */
#include <stdio.h>
#include "audio.h"   /* audio_play_se_by_id (engine FUN_00499519) */
#include "audio_fade.h"  /* Music/Sound/Voice sliders + FUN_00499583 BGM re-apply */
#include "settings.h"    /* Message Speed / Unread Text Skip sliders (slider3/4) */
#include "save_picker.h" /* FUN_0049b537 perm init + the shared card-list render */
#include "save_bank.h"   /* save_header_get_last_slot = DAT_056e578c */
#include "save_work.h"   /* save_work_dwords_at / _active_slot — the commit source */
#include "encyclopedia.h" /* the type-6 Encyclopedia submenu (FUN_0049f012/f365/f8b8) */
#include "scene1_display_menu.h" /* type-1 Items: display_menu_open/_update/_render (FUN_00468338/00469414/0046b00a) */
#include "fade.h"         /* type-4 Exit: fade_phase1_start/_is_done/_phase_out_start (FUN_004526f5/4528b3/45281c) */
#include "save_io.h"     /* save_io_commit_slot = FUN_004905a8(slot) (M4c) */
#include "choice_box.h"  /* the "Overwriting file." dialog (FUN_00434def/ed2) */
#include "stage_load_pulse.h" /* FUN_004682bf/d0 — DAT_0734b9a0 (stage-load-pulse active) */
#include "scene_guild.h"      /* FUN_0049161d — the mode-6 unpause hook */
#include "scene_adv_guild.h"  /* FUN_0045bd36 — the mode-11 unpause hook */
#include "party_roster.h"       /* DAT_0741bed8 / DAT_07477e74 */
#include "chara_skills.h"      /* FUN_004360b6 — at every pause open */
#include "dungeon_party.h"    /* FUN_0048b6ad */
#include "chara_equip.h"      /* FUN_004844ef — re-aggregate equip stats on unpause */
#include "d3d_pool.h"         /* FUN_00471905 / FUN_00473c03 — release pause assets (type 0xc) */
#include "dungeon_flow.h"     /* DAT_0438b550 / b554 — the thrown-away queue */
#include "item_use.h"         /* FUN_004848c4 / 484948 / 4849a6 / 484bcb / 49ef78 */
#include "dungeon_results.h"  /* pause action 2 */
#include "map_collision.h"    /* *DAT_068dd2f0 (the stage type) */
#include "party.h"            /* HP / SP, dae9c / daea4 */
#include "x87.h"
#include "audio_mci.h"            /* FUN_00451874 (the debug rows) */
#include "skip_event.h"           /* FUN_0046c2cb — the ESC skip box */
#include "scene1_intro_dialogue.h" /* DAT_0438b1c8, the skip_prompt gate */
#include "customer_service.h"     /* FUN_0045e6a5 — the haggle tutorial's cancel box */
#include "scene1_player_ctrl.h"   /* cc08 */
#include "scene1_tutorial_dispatch.h" /* b928 / b924 */
#include "stage_palette.h"        /* *DAT_068dd2f0 */

/* FUN_00435612/625/644/693 — the SHARED hand-cursor snapshot/restore used by the
 * pause open/close (and the Save-submenu B-cancel). Defined in title_save_dialog.c
 * (pure C); forward-declared here so the host-built pause_dispatch/nav can call
 * them (title_save_dialog.h is render-heavy and is only included in the _WIN32
 * block below for the render). */
void title_save_dialog_cursor_set_visible(int on);
int  title_save_dialog_cursor_get_visible(void);
void title_save_dialog_cursor_capture_target(float *x, float *y);
void title_save_dialog_cursor_snap(float x, float y);
void title_save_dialog_cursor_slide(float x, float y);  /* FUN_00435710 — 6-frame ease */
void title_save_dialog_anim_tick(void);   /* FUN_004356cd — cursor bob + slide step */
void title_save_dialog_message_open(const char *msg);   /* FUN_00434ceb */
int  title_save_dialog_gate_tick(void);                 /* FUN_00434d6a */
int  title_save_dialog_get_active_counter(void);        /* DAT_0438b148 */

/* ─── module state ───────────────────────────────────────────────────── */

int32_t g_scene_pause_selector = 0;

/* DAT_005cca80: the Equip screen's slot count (5, set at every pause open) */
static int32_t s_equip_slots = 1;

int32_t g_scene_pause_state_b150 = 0;
int32_t g_scene_pause_state_b158 = 0;
int32_t g_scene_pause_state_b15c = 0;
int32_t g_scene_pause_state_ac18 = 0;
int32_t g_scene_pause_state_ac1c = 0;
int32_t g_scene_pause_state_ac20 = 0;
float   g_scene_pause_state_abf4 = 0.0f;
float   g_scene_pause_state_abf8 = 0.0f;
float   g_scene_pause_state_ac00 = 0.0f;
float   g_scene_pause_state_ac04 = 0.0f;

/* ─── FPU init (engine unnamed @ 0x435873) ───────────────────────────── */

void scene_pause_state_init(void)
{
    /* Write order mirrors the engine asm (see scene_pause.h banner for
     * the disassembly). Polarity matters only insofar as a future
     * consumer can rely on these being the exact post-init values; the
     * end-state is the same regardless of order. */
    g_scene_pause_state_b150 = 1;     /* DAT_0438b150 = 1   */
    g_scene_pause_state_ac00 = 32.0f; /* DAT_0438ac00 = 32  */
    g_scene_pause_state_ac20 = 0;     /* DAT_0438ac20 = 0   */
    g_scene_pause_state_ac18 = 0;     /* DAT_0438ac18 = 0   */
    g_scene_pause_state_ac04 = 80.0f; /* DAT_0438ac04 = 80  */
    g_scene_pause_state_b158 = 0;     /* DAT_0438b158 = 0   */
    g_scene_pause_state_b15c = 0;     /* DAT_0438b15c = 0   */
    g_scene_pause_state_abf4 = 32.0f; /* DAT_0438abf4 = 32  */
    g_scene_pause_state_ac1c = 0;     /* DAT_0438ac1c = 0   */
    g_scene_pause_state_abf8 = 80.0f; /* DAT_0438abf8 = 80  */
}

/* ─── asset-load helpers ─────────────────────────────────────────────── */

/* Per-slot static metadata: fixed filename (NULL = use the selector) +
 * expected dims. Order matches the engine's call sequence in
 * FUN_00473a3e. */
static const struct {
    const char *fname;   /* NULL for slot 0 (selector-driven) */
    int         w, h;
} g_scene_pause_assets[SCENE_PAUSE_LOAD_COUNT] = {
    /* 0  pause / pause_endless (selector-driven)            */ { 0,                       0x400, 0x200 },
    /* 1  pause_bg_rete                                      */ { "bmp/pause_bg_rete.tga", 0x400, 0x200 },
    /* 2  result_bord01                                      */ { "bmp/result_bord01.tga", 0x200, 0x100 },
    /* 3  dungeonbord                                        */ { "bmp/dungeonbord.tga",   0x400, 0x200 },
    /* 4..11  sousa portraits (cursor headshots)             */
    { "bmp/sousa_lui.tga",     0x400, 0x200 },
    { "bmp/sousa_sya.tga",     0x400, 0x200 },
    { "bmp/sousa_cai.tga",     0x400, 0x200 },
    { "bmp/sousa_tel.tga",     0x400, 0x200 },
    { "bmp/sousa_era.tga",     0x400, 0x200 },
    { "bmp/sousa_nag.tga",     0x400, 0x200 },
    { "bmp/sousa_grf.tga",     0x400, 0x200 },
    { "bmp/sousa_arm.tga",     0x400, 0x200 },
    /* 12..19 status portraits (full character body)         */
    { "bmp/st_ryui.tga",       0x200, 0x200 },
    { "bmp/st_sya.tga",        0x200, 0x200 },
    { "bmp/st_caillou.tga",    0x200, 0x200 },
    { "bmp/st_tiers.tga",      0x200, 0x200 },
    { "bmp/st_eran.tga",       0x200, 0x200 },
    { "bmp/st_nagi.tga",       0x200, 0x200 },
    { "bmp/st_griffe.tga",     0x200, 0x200 },
    { "bmp/st_aruma.tga",      0x200, 0x200 },
};

/* Engine .rdata strings:
 *     s_bmp_pause_endless_tga_005c8b6c — "bmp/pause_endless.tga"
 *     s_bmp_pause_tga_005c8b84         — "bmp/pause.tga"
 */
static const char *const g_scene_pause_endless_path = "bmp/pause_endless.tga";
static const char *const g_scene_pause_normal_path  = "bmp/pause.tga";

static const char *scene_pause_slot0_filename(void)
{
    /* Engine polarity at FUN_00473a3e prologue: a == 2 || a == 3 →
     * endless, else normal. */
    const int32_t sel = g_scene_pause_selector;
    return (sel == 2 || sel == 3) ? g_scene_pause_endless_path
                                   : g_scene_pause_normal_path;
}

const char *scene_pause_filename(int slot)
{
    if (slot < 0 || slot >= SCENE_PAUSE_LOAD_COUNT) return 0;
    if (slot == 0) return scene_pause_slot0_filename();
    return g_scene_pause_assets[slot].fname;
}

int scene_pause_slot_dims(int slot, int *out_w, int *out_h)
{
    if (slot < 0 || slot >= SCENE_PAUSE_LOAD_COUNT) return 0;
    if (out_w) *out_w = g_scene_pause_assets[slot].w;
    if (out_h) *out_h = g_scene_pause_assets[slot].h;
    return 1;
}

/* ─── pure-C body ────────────────────────────────────────────────────── */

int scene_pause_load_with(scene_pause_load_fn load_fn, void *userdata)
{
    /* Engine FUN_00473a3e is a straight-line 20-call sequence — no
     * loop bounds, no per-slot predicate. We iterate in slot order so
     * tests can observe deterministic dispatch ordering matching the
     * engine. */
    int loads = 0;
    for (int i = 0; i < SCENE_PAUSE_LOAD_COUNT; i++) {
        const char *fname = (i == 0) ? scene_pause_slot0_filename()
                                     : g_scene_pause_assets[i].fname;
        if (load_fn) load_fn(fname, i,
                             g_scene_pause_assets[i].w,
                             g_scene_pause_assets[i].h,
                             userdata);
        loads++;
    }
    return loads;
}

/* ─── reset ──────────────────────────────────────────────────────────── */

static void scene_pause_state_clear(void)
{
    g_scene_pause_selector   = 0;
    g_scene_pause_state_b150 = 0;
    g_scene_pause_state_b158 = 0;
    g_scene_pause_state_b15c = 0;
    g_scene_pause_state_ac18 = 0;
    g_scene_pause_state_ac1c = 0;
    g_scene_pause_state_ac20 = 0;
    g_scene_pause_state_abf4 = 0.0f;
    g_scene_pause_state_abf8 = 0.0f;
    g_scene_pause_state_ac00 = 0.0f;
    g_scene_pause_state_ac04 = 0.0f;
    pause_sm_reset();
}

/* ─── pause state machine (mode 9) ──────────────────────────────────────
 *
 * Engine: FUN_00453384 (trigger) + FUN_0047f2f6 (menu build) + FUN_0047fa76
 * (update) + FUN_00480614 (nav). The ramp counters live in sim.c (already
 * ported as FUN_004532df, dormant); this module is the setter + consumers.
 * Pure C — host-tested. See docs/plans/pause-menu.md. */

int32_t g_pause_action      = 0;
int32_t g_pause_saved_mode  = 0;
int32_t g_pause_entries[SCENE_PAUSE_MAX_ENTRIES] = { 0 };
int32_t g_pause_count       = 0;
int32_t g_pause_sel         = 0;
int32_t g_pause_sel_anim    = 0;
int32_t g_pause_sub_anim    = 0;
int32_t g_pause_sub_dir     = 0;
int32_t g_pause_row_spacing = 0;
int32_t g_pause_exit_confirm = 0;   /* DAT_074b2830 — the exit-confirm dialog is up
                                     * (1 = just opened; ++ each frame while polling) */
int32_t g_pause_exit_phase   = 0;   /* DAT_073e1550 — the quit-to-title sequence
                                     * counter (0 = polling Yes/No; >=1 = quitting:
                                     * fade-out @0xf → teardown + scene→0 + title load) */
int32_t g_pause_frame       = 0;

/* Save submenu (type 3) picker state — the Save entry's cursor/scroll + the
 * slide/save-phase anims. Engine val[0]/val2[0]/c898/c894/c89c (DAT_074b2834/
 * 2820/2898/2894/289c); `cur` is always 0 for the Save submenu, so val[]/val2[]
 * collapse to single scalars. Seeded by the type-3 commit, read by the render
 * wrapper FUN_004812e4. */
int32_t g_pause_save_cursor  = 0;   /* DAT_074b2834 (val[0])  */
int32_t g_pause_save_scroll  = 0;   /* DAT_074b2820 (val2[0]) */
int32_t g_pause_save_vscroll = 0;   /* DAT_074b2898 (c898)    */
int32_t g_pause_save_hscroll = 0;   /* DAT_074b2894 (c894)    */
int32_t g_pause_save_phase   = 0;   /* DAT_074b289c (c89c)    */
int32_t g_pause_save_warn    = 0;   /* DAT_074b28a0 — the dungeon save warning: 0 / 1 up / 2 done */
int32_t g_pause_save_overwrite = 0; /* DAT_074b28a4 — Save: overwrite-confirm dialog
                                     * up; Items (type 1): place-mode flag (dungeon-
                                     * only, always 0 in the house). ONE engine DAT —
                                     * only one submenu is open at a time, and each
                                     * open resets it, so the storage is shared. */
int32_t g_pause_items_done = 0;     /* DAT_074b28a8 — Items: the use / throw result is up */
int32_t g_pause_value_idx  = 0;     /* DAT_074b288c — the cursor index (Status: the shown party member) */
int32_t g_pause_status_detail = 0;  /* DAT_074b2888 — Status: the detail page is up */
int32_t g_pause_items_opt  = 0;     /* DAT_074b28ac — Items: Use (0) / Throw away (1) */

/* Options submenu (type 2) state — the config-panel cursor row + the dirty/exit
 * phase. Engine row = DAT_074b2834[DAT_074b288c] with 288c == 0 on this page:
 * the very dword the Save page uses as its slot cursor, so g_pause_options_row
 * is an alias of g_pause_save_cursor (scene_pause.h). Phase = DAT_074b2890:
 * 0 clean · 1 dirty (a value changed) · 2 exit-save · 3 exit-no-save. The
 * VALUES are the save-arena header's config fields (DAT_056e5774..5784), reached
 * through audio_fade (Music / Sound / Voice) and settings (Message Speed /
 * Unread Text Skip) — see settings_bind_save_header. */
int32_t g_pause_options_phase = 0;  /* DAT_074b2890    */

/* Pause-open resume snapshot (engine DAT_06a499ac/b0/b4/b8/bc) — captured when
 * the pause opens (pause_dispatch enter), restored on unpause so the underlying
 * scene resumes EXACTLY as it was: the shared hand cursor's visibility+position
 * and the stage-load-pulse / shop-display state. The player/camera need no
 * snapshot — the engine never reloads the scene on unpause (it freezes it
 * through the open/close ramp and resumes in place), so the position survives. */
static int32_t g_pause_snap_cursor_vis = 0;  /* DAT_06a499ac = FUN_00435625 */
static float   g_pause_snap_cursor_x   = 0;  /* DAT_06a499b0 = FUN_00435644 */
static float   g_pause_snap_cursor_y   = 0;  /* DAT_06a499b4               */
static int32_t g_pause_snap_pulse      = 0;  /* DAT_06a499b8 = FUN_004682bf */
static int32_t g_pause_snap_pulse_b    = 0;  /* DAT_06a499bc = FUN_004682b9 */

/* Menu-build inputs (engine DAT_0741bed8 + *DAT_068dd2f0). */
static int g_pause_in_status_count = 0;
static int g_pause_in_stage_type   = 0;

void pause_set_menu_inputs(int status_count, int stage_type)
{
    g_pause_in_status_count = status_count;
    g_pause_in_stage_type   = stage_type;
}

void pause_sm_reset(void)
{
    g_pause_action       = 0;
    g_pause_saved_mode   = 0;
    for (int i = 0; i < SCENE_PAUSE_MAX_ENTRIES; i++) g_pause_entries[i] = 0;
    g_pause_count        = 0;
    g_pause_sel          = 0;
    g_pause_sel_anim     = 0;
    g_pause_sub_anim     = 0;
    g_pause_sub_dir      = 0;
    g_pause_row_spacing  = 0;
    g_pause_exit_confirm = 0;
    g_pause_exit_phase   = 0;
    g_pause_frame        = 0;
    g_pause_save_cursor  = 0;
    g_pause_save_scroll  = 0;
    g_pause_save_vscroll = 0;
    g_pause_save_hscroll = 0;
    g_pause_save_phase   = 0;
    g_pause_save_overwrite = 0;
    g_pause_items_done     = 0;
    g_pause_items_opt      = 0;
    g_pause_options_row   = 0;
    g_pause_options_phase = 0;
    g_pause_snap_cursor_vis = 0;
    g_pause_snap_cursor_x   = 0;
    g_pause_snap_cursor_y   = 0;
    g_pause_snap_pulse      = 0;
    g_pause_snap_pulse_b    = 0;
    g_pause_in_status_count = 0;
    g_pause_in_stage_type   = 0;
}

/* FUN_0046c2cb — the "Do you want to skip this event?" arm: 0 while the
 * prompt is up or the line has shown < 2 frames (DAT_073a3e18 <= 1;
 * DAT_073a6db0, the skip-disable flag, is never set by a ported path). */
static int esc_skip_event_arm(void)
{
    if (skip_event_open() || !scene1_intro_dialogue_skippable())
        return 0;
    return skip_event_arm(1);
}

/* FUN_00453384(action) — ESC (0, FUN_0045337b from the WndProc), the day-end
 * summary (1, FUN_004536b9) and the dungeon results (2, FUN_004536c2): open the
 * pause overlay or close it. On the disasm (0x453384..0x4536b8): v2 (edi) is
 * 1 = toggle, 0 = the 0x16a beep, 2 = a skip box took the press. */
void pause_dispatch(int action)
{
    /* 0x4533a7: a ramp is up with a different action → the denied beep */
    if ((g_scene_state == 9 || sim_get_counter_998() > 0) && g_pause_action != action) {
        audio_play_se_by_id(0x16a);
        return;
    }
    if (worker_load_busy_secondary() != 0)          /* DAT_06a4995c */
        return;
    g_pause_action = action;                        /* DAT_06a4997c */
    int v2 = 1;
    if (g_scene_state == 10 || g_scene_state == 3 || g_scene_state == 2 || g_scene_state == 7)
        v2 = 0;
    if (scene1_intro_dialogue_gate() != 0) {        /* DAT_0438b1c8 */
        if (esc_skip_event_arm()) {                 /* FUN_0046c2cb */
            audio_play_se_by_id(0x143);
            return;
        }
        v2 = 0;
    } else if (choice_box_anim() > 0 || title_save_dialog_get_active_counter() > 0) {
        v2 = 0;                                     /* FUN_00434dd6: af34 / b148 */
    } else if (g_scene_state == 1) {
        const int house = (g_stage_palette ? g_stage_palette->mode : 0) == 0;   /* *DAT_068dd2f0 */
        if (house) {
            if (day_close_b4e0() != 0 && g_pause_action == 0)
                v2 = 0;
            if (player_ctrl_cc08() == 4) {
                if (customer_service_esc_skip_arm() != 0) {   /* FUN_0045e6a5 */
                    v2 = 2;
                    audio_play_se_by_id(0x143);
                } else {
                    v2 = 0;
                }
            }
            if (scene1_beat_flag() == 1 && scene1_beat_counter() <= 0x8c)
                v2 = 0;
            if (player_ctrl_cc08() == 2 || player_ctrl_cc08() == 0x17)
                v2 = 0;
        }
        const uint8_t *w = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
        if (w[0x2bcd8] != 0) v2 = 2;
        if (w[0x2bcf0] != 0) v2 = 2;
        if (w[0x2bced] != 0) v2 = 0;
        if (w[0x2bcfd] != 0) v2 = 0;
    }
    if (v2 == 0)
        audio_play_se_by_id(0x16a);                 /* 0x4534d4 */
    if (v2 != 1)
        return;

    /* 0x4534e8: a fade in flight (DAT_0438bf7c) or the pause fade counter
     * (DAT_06a49990) blocks the ESC toggle; actions 1 / 2 go through */
    if ((g_fade_phase != 0 || sim_get_counter_990() != 0) && g_pause_action != 1 && g_pause_action != 2)
        return;
    /* 0x453511: the floor end (DAT_0438be98) lets only actions 1 / 2 through,
     * and only before its 120th tick */
    if (g_floor_end_kind != 0 && (g_floor_end_timer >= 0x78 || g_pause_action < 1))
        return;
    sim_set_counter_990(0);                         /* 0x453536 */

    if (g_scene_state == 9) {
        /* UNPAUSE (engine L50252): only once fully open (ramp past 0xb).
         *
         * The engine does NOT reload the underlying scene on unpause — it
         * froze it through the open ramp (the per-mode sim dispatch is skipped
         * while g_sim_counter_998 != 0) and resumes it IN PLACE once the close
         * ramp (dir=0) cycles back to 0. Re-spawning the worker (the old
         * PORT-DEBT) re-ran the INGAME case-1 load = scene1_preload_house,
         * whose scene1_postload_pose_player re-seated Recette at the scene
         * SPAWN — the user-observed bug. Run the engine teardown instead
         * (FUN_00453384 L50254-50283); the assets stay resident (the port's
         * pause sprites aren't d3d_pool entries, so the close animation keeps
         * drawing them and a re-pause reloads idempotently). */
        if (sim_get_counter_998() > 0xb) {
            g_scene_state = g_pause_saved_mode;            /* DAT_0438b1c0 = DAT_06a499a8 */
            /* (saved_mode==6 → FUN_00490e15 guild re-init — PORT-DEBT, guild-pause) */
            stage_load_pulse_set_active(0);                /* FUN_004682d0 */
            title_save_dialog_cursor_set_visible(0);       /* FUN_00435612 — hide cursor */
            chara_equip_recompute_aggregate();             /* FUN_004844ef — re-aggregate equip stats */
            if (action == 0)
                d3d_pool_release_type(0xc);                /* FUN_00473c03 — free pause assets (type 0xc) */
            /* actions 1/2 → FUN_00473668/672 (release type 5): the day-end
             * sprites are module-owned and reloaded on the next open. */
            sim_set_mode_9a0(0);                            /* DAT_06a499a0 = 0 (closing) */
            /* Restore the shared hand cursor IFF it was visible at pause
             * (engine L50274). Inert in HOUSE free-roam (cursor hidden). */
            if (g_pause_snap_cursor_vis)
                title_save_dialog_cursor_snap(g_pause_snap_cursor_x,
                                              g_pause_snap_cursor_y);  /* FUN_00435693 */
            /* cc08 == 50 → 1: the house display-cell item status (all_ida 54485) */
            player_ctrl_cc08_item_status_pause_close();
            /* The item window, if one was up at pause (DAT_06a499b8): rebuilt
             * with its first-open reset (cursor / scroll / tab zeroed), slid
             * fully in; modes 6 / 11 put the cursor back below. */
            if (g_pause_snap_pulse) {
                display_menu_open(g_pause_snap_pulse_b, 1);  /* FUN_00468338(b9a4, 1) */
                stage_load_pulse_reset_counter_to_5();      /* FUN_004682e3 */
            }
            if (action == 0)
                display_menu_detail_close();                /* FUN_004681d3 */
            if (g_scene_state == 6)
                scene_guild_unpause();                      /* FUN_0049161d */
            if (g_scene_state == 11)
                scene_adv_guild_unpause();                  /* FUN_0045bd36 */
        }
    } else if (sim_get_counter_998() == 0) {
        /* ENTER PAUSE (engine L50292). */
        sim_set_counter_994(0, sim_get_threshold94());  /* DAT_06a49994 = 0 */
        if (action == 0)
            audio_play_se_by_id(0x16b);                 /* pause-open chime */
        g_pause_saved_mode = g_scene_state;             /* DAT_06a499a8 */
        /* Snapshot the resume state (engine L50298-50302): the shared hand
         * cursor (visibility + slide-target position) and the stage-load-pulse
         * / shop state, restored on unpause above. _DAT_06a499c0 (FUN_004681e6)
         * is write-only in the engine — skipped. */
        g_pause_snap_cursor_vis = title_save_dialog_cursor_get_visible();   /* DAT_06a499ac = FUN_00435625 */
        title_save_dialog_cursor_capture_target(&g_pause_snap_cursor_x,
                                                &g_pause_snap_cursor_y);    /* DAT_06a499b0/b4 = FUN_00435644 */
        g_pause_snap_pulse   = stage_load_pulse_get_active();               /* DAT_06a499b8 = FUN_004682bf */
        g_pause_snap_pulse_b = display_menu_open_mode();                    /* DAT_06a499bc = FUN_004682b9 */
        sim_set_counter_998(1);                         /* ramp = 1     */
        sim_set_counter_99c(1);                         /* slide ramp = 1 */
        sim_set_mode_9a0(1);                            /* dir = opening */
        display_menu_detail_close();                    /* FUN_004681d3 */
        if (g_scene_state == 6 || g_scene_state == 11)
            display_menu_state_save();                  /* FUN_00491618 / FUN_0045bd31 → FUN_004681a6 */
    }
}

/* FUN_0047f2f6 — build the menu entry-type list. */
void pause_menu_setup(void)
{
    /* The submenu scratch (0x47f2f6..): DAT_074b2870 / 2874 / 2878 / 2880 / 2884
     * / 2890 / 28a4 / 28a8 / 28ac, the cursors 2834.. and scrolls 2820.. (one
     * scalar each here: cur is always 0); FUN_004360b6; the thrown-away queue
     * DAT_0438b550 / b554. DAT_07477e9c / 074b286c / 074b287c have no port
     * reader. */
    g_pause_sel_anim     = 0;
    g_pause_frame        = 0;
    g_pause_sel          = 0;
    g_pause_sub_anim     = 0;
    g_pause_sub_dir      = 0;
    g_pause_options_phase = 0;
    g_pause_save_overwrite = 0;
    g_pause_items_done   = 0;
    g_pause_items_opt    = 0;
    g_pause_save_cursor  = 0;
    g_pause_options_row  = 0;
    g_pause_save_scroll  = 0;
    chara_skills_init_at_stage_load();          /* FUN_004360b6 */
    g_dat_0438b550 = 0;
    memset(g_dat_0438b554, 0xff, sizeof g_dat_0438b554);
    g_pause_exit_confirm = 0;
    g_pause_exit_phase   = 0;                   /* DAT_073e1550 */
    s_equip_slots        = 5;                   /* DAT_005cca80 */

    /* FPU layout consts (engine 0x435873, C4E-only; harmless to set here —
     * the basic menu may not read them, but a future status sub-screen
     * does). */
    scene_pause_state_init();

    /* Default-fill 0..7 (L81585-81589) then overwrite with the real list. */
    for (int i = 0; i < SCENE_PAUSE_MAX_ENTRIES; i++) g_pause_entries[i] = i;

    /* Entry-type list (L81591-81606). */
    const int has_status = (g_pause_in_status_count > 0);  /* 0 < DAT_0741bed8 */
    if (has_status)
        g_pause_entries[0] = 0;                 /* adventurer Status */
    const int u = has_status ? 1 : 0;
    g_pause_entries[u] = 1;                      /* Items */
    int n = u + 1;
    if (g_pause_saved_mode == 1 && g_pause_in_stage_type > 0) {
        g_pause_entries[n] = 5;                  /* dungeon-only */
        n = u + 2;
    }
    g_pause_entries[n + 0] = 6;                  /* Encyclopedia */
    g_pause_entries[n + 1] = 2;                  /* Options */
    g_pause_entries[n + 2] = 3;                  /* Save */
    g_pause_entries[n + 3] = 4;                  /* Exit Game */
    g_pause_count = n + 4;                       /* DAT_073e154c */
    g_pause_row_spacing = (0xb - g_pause_count) * 0xc;  /* DAT_005cc678 */
    /* the shared hand goes away (0x47f426) — a menu cursor up at pause (the
     * guild lists) would otherwise draw over the pause menu */
    title_save_dialog_cursor_set_visible(0);     /* FUN_00435612 */

    g_pause_value_idx = chara_equip_get_current_chara();   /* DAT_074b288c = DAT_0438b7d8 */

    /* FUN_0049f012(0) (engine L81616) — build the Encyclopedia catalog from the
     * active bank's discovery store + the item DB.  RNG-neutral / idempotent. */
    encyclopedia_setup(0);
}

/* FUN_00480614 — the main-menu nav. */
void pause_menu_nav(void)
{
    const uint16_t pressed = g_sim_buttons[0].pressed;  /* DAT_073dddd4 */
    const uint16_t held    = g_sim_buttons[0].held;     /* DAT_073dddd6 */

    if (g_pause_sel_anim < 1) {
        uint16_t se;
        if ((pressed & 0x10u) == 0) {            /* A not pressed */
            if (pressed & 0x20u) {               /* B → close (FUN_0045337b) */
                pause_dispatch(0);
                return;
            }
            if (held & 0x4u) {                   /* up */
                g_pause_sel = (g_pause_count - 1 + g_pause_sel) % g_pause_count;
                audio_play_se_by_id(0x146);
            }
            if ((held & 0x8u) == 0)              /* not down → done */
                return;
            se = 0x146;                          /* down */
            g_pause_sel = (g_pause_count + 1 + g_pause_sel) % g_pause_count;
        } else {                                 /* A → start select anim */
            g_pause_sel_anim++;
            se = 0x143;
        }
        audio_play_se_by_id(se);
    } else {
        /* Select anim running (0x480614..): at 15 the selection commits (the
         * shared reset + per-type init, then sub_anim++ / sub_dir = 1 opens the
         * submenu; Exit Game arms its confirm box instead); a select anim that
         * runs past 15 (a type with no submenu) closes the pause
         * (FUN_0045337b). */
        g_pause_sel_anim++;
        if (g_pause_sel_anim != 0xf) {
            if (g_pause_sel_anim > 0xf && g_pause_entries[g_pause_sel] != 4)
                pause_dispatch(0);                           /* FUN_0045337b */
            return;
        }
        const int t = g_pause_entries[g_pause_sel];
        if (t < 0) return;
        if (t == 4) {
            /* type-4 Exit Game: arm the exit-confirm dialog + snap the shared
             * cursor to (180,228); no submenu. DAT_0741bed4 / 074b281c /
             * 073e1548 (also cleared) have no port reader. */
            g_pause_exit_confirm = 1;                       /* DAT_074b2830 = 1 */
            g_pause_exit_phase   = 0;                       /* DAT_073e1550 reset */
            title_save_dialog_cursor_snap(180.0f, 228.0f);  /* FUN_00435693 */
            return;
        }
        if (t > 6) return;
        g_pause_value_idx = 0;                              /* DAT_074b288c */
        g_pause_save_cursor = 0;                            /* DAT_074b2834.. (cur 0) */
        g_pause_options_row = 0;
        g_pause_save_scroll = 0;                            /* DAT_074b2820.. */
        if (t == 0) {
            /* Status: show the active character (DAT_0438b7d8) */
            for (int k = 0; k < party_roster_count(); k++)
                if (party_roster_row_id(k + 1) == chara_equip_get_current_chara())
                    g_pause_value_idx = k;                  /* DAT_07477e74[k] */
            g_pause_status_detail = 0;                      /* DAT_074b2888 */
        }
        if (t == 6) {
            /* Encyclopedia: snap the shared hand cursor to the grid's first
             * cell; the catalog was built in pause_menu_setup (FUN_0049f012). */
            title_save_dialog_cursor_snap(72.0f, 112.0f);   /* FUN_00435693 */
        }
        if (t == 5) {
            /* the Equip screen: the bag list (mode 6) slid in, the
             * equip-slot cursor (28ac 0, 28a4 1) at (16, 80) */
            stage_load_pulse_set_active(1);                 /* FUN_004682c5 */
            display_menu_open(6, 1);                        /* FUN_00468338(6, 1) */
            g_pause_value_idx = 1;
            g_pause_items_opt = 0;
            g_pause_save_overwrite = 1;
            title_save_dialog_cursor_slide(16.0f, 80.0f);   /* FUN_00435710 */
        }
        if (t == 1) {
            /* Items: the display menu in mode 5 (the house inventory) or, on a
             * dungeon floor (saved mode 1, stage type > 0), mode 6 (the bag),
             * slid in from the right; 288c = 1 (its own cursor is used). */
            g_pause_save_overwrite = 0;                     /* DAT_074b28a4 */
            g_pause_value_idx = 1;
            stage_load_pulse_set_active(1);                 /* FUN_004682c5 (DAT_0734b9a0 = 1) */
            const int dmode = (g_pause_saved_mode == 1 && g_pause_in_stage_type > 0) ? 6 : 5;
            display_menu_open(dmode, 1);                    /* FUN_00468338(mode, 1) */
        }
        if (t == 3) {
            /* Save: clear the save anims, init the 100-slot perm, seed the
             * cursor from the last-used slot. */
            g_pause_save_phase   = 0;                       /* DAT_074b289c */
            g_pause_save_warn    = 0;                       /* DAT_074b28a0 */
            g_pause_save_vscroll = 0;                       /* DAT_074b2898 (c898) */
            g_pause_save_hscroll = 0;                       /* DAT_074b2894 (c894) */
            g_save_picker_restricted = 0;                   /* DAT_09643564 */
            save_picker_perm_init();                        /* FUN_0049b537 */
            const int last = save_header_get_last_slot();   /* DAT_056e578c */
            g_pause_save_cursor = last;                     /* val[cur]  */
            g_pause_save_scroll = (last - 2 < 0) ? 0 : last - 2;   /* val2[cur] */
        }
        if (t == 2) {
            /* Options: row 0 + the shared hand cursor on it */
            g_pause_options_row = 0;                        /* DAT_074b2834[cur] */
            title_save_dialog_cursor_snap(168.0f, 168.0f);  /* FUN_00435693 */
        }
        g_pause_sub_anim++;                                 /* DAT_074b2880 — open */
        g_pause_sub_dir = 1;                                /* DAT_074b2884 — opening */
    }
}

/* FUN_0047fe98 — the Status submenu (type 0): B backs out of the detail page,
 * else closes the submenu (SE 317); A toggles the detail page (SE 323); with
 * more than one adventurer left / right (held: 0x20000 / 0x10000 in the dword)
 * page through them (SE 326). The render is not ported. */
static void pause_status_submenu_update(void)
{
    const uint16_t pressed = g_sim_buttons[0].pressed;   /* DAT_073dddd4 */
    const uint16_t held    = g_sim_buttons[0].held;      /* DAT_073dddd6 */
    if (pressed & 0x20u) {
        if (g_pause_status_detail != 0) {
            g_pause_status_detail = 0;
            audio_play_se_by_id(317);
            return;
        }
        audio_play_se_by_id(317);
        g_pause_sub_dir  = 0;                            /* DAT_074b2884 */
        g_pause_sel_anim = 0;                            /* DAT_074b2870 */
    } else if (pressed & 0x10u) {
        g_pause_status_detail ^= 1;
        audio_play_se_by_id(323);
    } else {
        const int n = party_roster_count();              /* DAT_0741bed8 */
        if (n > 1) {
            if (held & 0x2u) {
                g_pause_value_idx = (g_pause_value_idx + n - 1) % n;
                audio_play_se_by_id(326);
            }
            if (held & 0x1u) {
                g_pause_value_idx = (g_pause_value_idx + n + 1) % n;
                audio_play_se_by_id(326);
            }
        }
    }
}

/* The save-card "type" by game mode (engine 0x47f659-0x47f6e0). Written into
 * the working bank at commit, copied to the slot. PIXEL-INVISIBLE here — the
 * picker render (save_picker_render) reads GAME_MODE/SCORE/…, never this
 * 0xb381 field — but kept faithful so the SAVED bytes match retail. */
/* FUN_0047f5bc's switch on the paused mode (IDA): 1 → 0 if not in a stage else 1; 2 → 2; 7 → 0; 6 → 3 / 4 by the
 * guild variant; 11 → the bag preview copied in, 1; else 1. Called after the two preview blocks are cleared. */
static int pause_save_card_type(void)
{
    switch (g_pause_saved_mode) {            /* DAT_06a499a8 (iVar6) */
    case 1: return (g_pause_in_stage_type > 0) ? 1 : 0;  /* *DAT_068dd2f0>0 ? */
    case 2: return 2;
    case 7: return 0;
    case 6: return scene_guild_variant() ? 4 : 3;           /* DAT_0963c5f0: the market 4, the guild 3 */
    case 11: {                                              /* the adventurers' guild: the packed bag's preview */
        uint32_t *wb = save_work_dwords_at(save_work_active_slot());
        const int *bag = adv_guild_bag();                   /* DAT_0438b5ec (38 dwords) */
        if (wb && bag) {
            for (int i = 0; i < 0x1e; i++) wb[0xb75a + i] = (uint32_t)bag[i];       /* qmemcpy(+46938, 0x438b5ec, 120) */
            for (int i = 0; i < 8; i++)    wb[0xb78e + i] = (uint32_t)bag[0x1e + i]; /* qmemcpy(+46990, 0x438b664, 32) */
        }
        return 1;
    }
    default: return 1;
    }
}

/* FUN_0047f5bc commit tail (engine 0x47f63f-0x47f73f) — the phase>=1 sequence:
 * on the first frame (phase==1) snapshot the card fields + play the jingle +
 * write the slot to disk; every frame advance the phase 1→0x3c then wrap to 0. */
static void pause_save_commit_tick(void)
{
    if (g_pause_save_phase == 1) {
        const int tslot  = g_pause_save_cursor;        /* DAT_074b2834[cur] */
        const int active = save_work_active_slot();    /* DAT_0438b1e0 */

        /* card-snapshot (engine 0x47f648-0x47f6f8): clear the 2 preview blocks
         * + stamp the card type in the WORKING bank (the commit then copies it
         * into the slot). */
        uint32_t *wb = save_work_dwords_at(active);
        if (wb) {
            for (int i = 0; i < 0x1e; i++) wb[0xb75a + i] = 0xffffffffu;  /* DAT_04511500 */
            for (int i = 0; i < 8;    i++) wb[0xb78e + i] = 0xffffffffu;  /* DAT_045115d0 */
            wb[0xb381] = (uint32_t)pause_save_card_type();                /* DAT_0451059c */
        }

        /* the streamed save jingle (engine FUN_0049933c @ 0x47f730). */
        audio_play_se_file("bin/se/01ti/system/01ti_sys04.bin");

        save_header_set_last_slot(tslot);              /* DAT_056e578c */

        /* the working bank → backup 1; in a dungeon the slot gets backup 0 (the
         * state at the Adventurers' Guild); then backup 1 comes back */
        save_work_backup_store(1);                     /* FUN_0047f172(1) */
        if (g_pause_saved_mode == 1 && g_pause_in_stage_type >= 1)
            save_work_backup_restore(0);               /* FUN_0047f1a0(0) */
        save_io_commit_slot(tslot);                    /* FUN_004905a8(tslot) */
        save_work_backup_restore(1);                   /* FUN_0047f1a0(1) */
    }

    g_pause_save_phase++;                               /* engine 0x47f73a */
    if (g_pause_save_phase == 0x3c) g_pause_save_phase = 0;
}

/* FUN_0047f5bc — the Save submenu slot-picker nav + A-commit.
 *
 * Dispatched from pause_menu_update when the submenu is fully open
 * (sub_anim==10) and the selected entry is Save (type 3). `cur`
 * (DAT_074b288c) is always 0 for the pause Save submenu, so the engine's
 * 4-wide val[]/val2[] (DAT_074b2834/2820) collapse to the scalars
 * g_pause_save_cursor/scroll. Transcribed from objdump @0x47f5bc..0x47fa4f.
 *
 * Nav model (engine 0x47f85f-0x47fa4e):
 *   U / D  — cursor ±1; when the cursor crosses the 5-row window edge a
 *            c894 row-slide (g_pause_save_hscroll, ±1→±5 over 4 frames →
 *            scroll ±1) animates the catch-up.
 *   L / R  — cursor ±3 (page jump, clamped 0..99); when it crosses the
 *            window a c898 column-slide (g_pause_save_vscroll, → scroll ±3,
 *            clamped 0..97) animates it.
 *   B      — cancel: SE 0x13d, drop sub_dir (the submenu slides closed),
 *            clear sel_anim, hide the shared cursor (FUN_00435612).
 *   A      — confirm (M4c, 0x47f889): SE 0x143; an EMPTY slot commits at once
 *            (phase=1), an OCCUPIED slot pops the "Overwriting file." choice
 *            box (FUN_00434def), whose Yes/No is polled below.
 *
 * In a dungeon (saved_mode 1, stage type >= 1) the "Saving here will save
 * your data<BR>as it was prior to entering." box comes first (DAT_074b28a0:
 * 0 open, 1 until FUN_00434d6a reports it closed, 2 the picker). */
void pause_save_submenu_update(void)
{
    const uint16_t pressed = g_sim_buttons[0].pressed;  /* DAT_073dddd4 */
    const uint16_t held    = g_sim_buttons[0].held;     /* DAT_073dddd6 */

    if (g_pause_saved_mode == 1 && g_pause_in_stage_type >= 1) {
        if (g_pause_save_warn == 0) {
            g_pause_save_warn = 1;
            title_save_dialog_message_open("Saving here will save your data<BR>as it was prior to entering.");
            return;
        }
        if (g_pause_save_warn == 1) {
            if (title_save_dialog_gate_tick() == 1)    /* FUN_00434d6a */
                g_pause_save_warn = 2;
            return;
        }
    }

    /* phase>=1 → the commit animation is running (engine: DAT_074b289c >= 1
     * wraps the whole nav block). Tick the 60-frame sequence and bail. */
    if (g_pause_save_phase >= 1) {
        pause_save_commit_tick();
        return;
    }

    /* ── overwrite-confirm dialog response (engine 0x47f758, DAT_074b28a4==1).
     * The "Overwriting file." box is up; poll Yes/No. Yes → start the commit
     * (phase=1); No → clear the two anim flags the engine resets; busy → hold. */
    if (g_pause_save_overwrite == 1) {
        int r = choice_box_poll(pressed, 1);   /* FUN_00434ed2(1) */
        if (r == CB_OPT0) {                     /* Yes */
            g_pause_save_phase = 1;
        } else if (r == CB_OPT1) {              /* No */
            g_pause_exit_confirm = 0;           /* DAT_074b2830 */
            g_pause_sel_anim     = 0;           /* DAT_074b2870 */
        } else {
            return;                             /* CB_BUSY / CB_INACTIVE: still up */
        }
        g_pause_save_overwrite = 0;             /* DAT_074b28a4 = 0 */
        return;
    }

    /* ── c894 (hscroll) U/D row-slide anim (engine 0x47f793) ─────────────
     * Ramp the counter away from 0; at ±5 commit scroll ±1 and reset. While
     * an anim runs the buttons are not polled (matches the engine return). */
    if (g_pause_save_hscroll != 0) {
        int a = g_pause_save_hscroll;
        if (a < 0) a -= 1;
        if (a > 0) a += 1;
        g_pause_save_hscroll = a;
        if (a == -5)      { g_pause_save_scroll -= 1; g_pause_save_hscroll = 0; }
        else if (a == 5)  { g_pause_save_scroll += 1; g_pause_save_hscroll = 0; }
        return;
    }
    /* ── c898 (vscroll) L/R column-slide anim (engine 0x47f7e9) ──────────
     * At ±5 commit scroll ±3 (clamped 0..97) and reset. */
    if (g_pause_save_vscroll != 0) {
        int a = g_pause_save_vscroll;
        if (a < 0) a -= 1;
        if (a > 0) a += 1;
        g_pause_save_vscroll = a;
        if (a == -5) {
            g_pause_save_vscroll = 0;
            g_pause_save_scroll -= 3;
            if (g_pause_save_scroll < 0) g_pause_save_scroll = 0;
            return;
        }
        if (a == 5) {
            g_pause_save_scroll += 3;
            g_pause_save_vscroll = 0;
            if (g_pause_save_scroll > 0x61) g_pause_save_scroll = 0x61;
        }
        return;
    }

    /* ── buttons (only when no slide anim is in flight) ──────────────────── */
    if (pressed & 0x20u) {                 /* B → cancel / close (0x47f85f) */
        audio_play_se_by_id(0x13d);
        g_pause_sub_dir  = 0;              /* DAT_074b2884 → submenu closes  */
        g_pause_sel_anim = 0;              /* DAT_074b2870                   */
        title_save_dialog_cursor_set_visible(0);  /* FUN_00435612           */
        return;
    }
    if (pressed & 0x10u) {                 /* A → confirm (0x47f889) */
        const int tslot = g_pause_save_cursor;   /* DAT_074b2834[cur], cur=0 */
        audio_play_se_by_id(0x143);              /* FUN_00499519(0x143) */
        /* Occupancy = the target slot bank's playtime dword (engine
         * (&DAT_056e6288)[tslot*0xb7f2]). perm is identity, so val[cur] is the
         * bank slot directly. Empty → commit now; occupied → confirm box. */
        const uint32_t *tb = save_bank_dwords_at(tslot);
        if (!tb || tb[SAVE_BANK_FIELD_OCCUPIED] == 0) {
            g_pause_save_phase = 1;              /* DAT_074b289c = 1 → commit */
            return;
        }
        choice_box_open("Overwriting file. Are you sure?", /*mode=*/1, /*sel=*/0);
        g_pause_save_overwrite = 1;              /* DAT_074b28a4 = 1 */
        return;
    }

    if (held & 0x2u) {                     /* LEFT: cursor -= 3 (0x47f8da) */
        if (g_pause_save_cursor <= 0) return;
        if (g_pause_save_scroll <= 0) return;
        audio_play_se_by_id(0x146);
        g_pause_save_cursor -= 3;
        if (g_pause_save_cursor < 0) g_pause_save_cursor = 0;
        if (g_pause_save_cursor - g_pause_save_scroll >= 0) return;
        g_pause_save_vscroll = -1;         /* start the column slide */
        return;
    }
    if (held & 0x1u) {                     /* RIGHT: cursor += 3 (0x47f943) */
        if (g_pause_save_cursor >= 0x63) return;   /* >= 99 */
        if (g_pause_save_scroll >= 0x61) return;   /* >= 97 */
        audio_play_se_by_id(0x146);
        g_pause_save_cursor += 3;
        if (g_pause_save_cursor > 0x63) g_pause_save_cursor = 0x63;
        if (g_pause_save_cursor - g_pause_save_scroll <= 0) return;
        g_pause_save_vscroll = 1;
        return;
    }
    if (held & 0x4u) {                     /* UP: cursor -= 1 (0x47f9b2) */
        if (g_pause_save_cursor <= 0) return;
        audio_play_se_by_id(0x146);
        g_pause_save_cursor -= 1;
        if (g_pause_save_cursor - g_pause_save_scroll >= 0) return;
        g_pause_save_hscroll = -1;         /* start the row slide */
        return;
    }
    if (held & 0x8u) {                     /* DOWN: cursor += 1 (0x47fa00) */
        if (g_pause_save_cursor >= 0x63) return;   /* >= 99 */
        audio_play_se_by_id(0x146);
        g_pause_save_cursor += 1;
        if (g_pause_save_cursor - g_pause_save_scroll <= 2) return;
        g_pause_save_hscroll = 1;
        return;
    }
}

/* FUN_0047fc44 — the Options (type 2) config-slider nav + exit/save.
 *
 * Dispatched from pause_menu_update at sub_anim==10 when Options is selected.
 * Five rows, each a save-arena HEADER field edited in place (the change is live
 * at once — nothing is staged, no exit discards it):
 *   0 Music   DAT_056e5778 0..9      1 Sound   DAT_056e5774 0..9
 *   2 Voice   DAT_056e577c 0..9      3 Message Speed  DAT_056e5784 0..2
 *   4 Unread Text Skip  s16 DAT_056e5782 0..1
 *   L / R  — decrement / increment the current row's value (clamped). A change
 *            marks the page DIRTY (g_pause_options_phase = 1). Per-row SE: rows
 *            1/3/4 play 0x146; row 0 (Music) re-applies the BGM volume instead
 *            (FUN_00499583); row 2 (Voice) is silent (its filename-SE sibling
 *            FUN_0049933c is the title-only variant).
 *   U / D  — move the cursor row (wrap %5); SE 0x146 + a 6-frame cursor ease to
 *            (168, row*40+168).
 *   A / B  — exit: DIRTY → phase 2, CLEAN → phase 3. The next tick phase 2
 *            writes the whole save arena to save.dat + _save.dat
 *            (save_io_commit_slot(-1) = FUN_004905a8(-1): no slot copy — the
 *            day's progress stays out of the file, the header's new config
 *            goes in); both phases then play SE 0x143, close the page, phase 0.
 *
 * Transcribed 1:1 from objdump @0x47fc44. The port's accessors
 * (audio_fade_*_slider, settings_*_slider3/4) are bound to those header fields
 * (settings_bind_save_header), so the bytes FUN_004905a8 writes carry the edit.
 * rhost: pause-options-saved — save.dat IDENTICAL, 56e5774/78/7c/84 + 74b2890
 * per frame IDENTICAL. */
void pause_options_submenu_update(void)
{
    const uint16_t pressed = g_sim_buttons[0].pressed;   /* DAT_073dddd4 */
    const uint16_t held    = g_sim_buttons[0].held;      /* DAT_073dddd6 */

    /* exit phases (engine 0x47fc4f-0x47fc7d) — committed the frame AFTER A/B. */
    if (g_pause_options_phase == 2 || g_pause_options_phase == 3) {
        if (g_pause_options_phase == 2)
            save_io_commit_slot(-1);                     /* FUN_004905a8(0xffffffff) */
        audio_play_se_by_id(0x143);                      /* FUN_00499519(0x143) */
        g_pause_sub_dir   = 0;                            /* DAT_074b2884 → close */
        g_pause_sel_anim  = 0;                            /* DAT_074b2870 */
        title_save_dialog_cursor_set_visible(0);          /* FUN_00435612 */
        g_pause_options_phase = 0;                        /* DAT_074b2890 */
        return;
    }

    /* A or B → arm the exit (dirty ⇒ save, clean ⇒ no save) (engine 0x47fc7f). */
    if (pressed & 0x30u) {
        title_save_dialog_cursor_set_visible(0);          /* FUN_00435612 */
        g_pause_options_phase = (g_pause_options_phase != 1) + 2;
        return;
    }

    const int row = g_pause_options_row;

    /* LEFT — decrement the current row's value (engine 0x47fc9a). */
    if (held & 0x2u) {
        switch (row) {
        case 0: { int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_BGM);
                  if (v > 0) { audio_fade_set_slider(AUDIO_FADE_CHANNEL_BGM, v - 1);
                               audio_fade_apply(AUDIO_FADE_CHANNEL_BGM); /* FUN_00499583 */
                               g_pause_options_phase = 1; } } break;
        case 1: { int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_SE_A);
                  if (v > 0) { audio_fade_set_slider(AUDIO_FADE_CHANNEL_SE_A, v - 1);
                               audio_play_se_by_id(0x146); g_pause_options_phase = 1; } } break;
        case 2: { int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_SE_B);
                  if (v > 0) { audio_fade_set_slider(AUDIO_FADE_CHANNEL_SE_B, v - 1);
                               g_pause_options_phase = 1; /* silent */ } } break;
        case 3: { int v = settings_get_slider3();
                  if (v > 0) { settings_set_slider3(v - 1);
                               audio_play_se_by_id(0x146); g_pause_options_phase = 1; } } break;
        default: { int v = settings_get_slider4();
                  if (v > 0) { settings_set_slider4(v - 1);
                               audio_play_se_by_id(0x146); g_pause_options_phase = 1; } } break;
        }
    }

    /* RIGHT — increment the current row's value (engine 0x47fd47). Clamps: audio
     * rows max 9 (inc while <=8), slider3 max 2 (inc while <=1), slider4 max 1. */
    if (held & 0x1u) {
        switch (row) {
        case 0: { int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_BGM);
                  if (v <= 8) { audio_fade_set_slider(AUDIO_FADE_CHANNEL_BGM, v + 1);
                                audio_fade_apply(AUDIO_FADE_CHANNEL_BGM);
                                g_pause_options_phase = 1; } } break;
        case 1: { int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_SE_A);
                  if (v <= 8) { audio_fade_set_slider(AUDIO_FADE_CHANNEL_SE_A, v + 1);
                                audio_play_se_by_id(0x146); g_pause_options_phase = 1; } } break;
        case 2: { int v = audio_fade_get_slider(AUDIO_FADE_CHANNEL_SE_B);
                  if (v <= 8) { audio_fade_set_slider(AUDIO_FADE_CHANNEL_SE_B, v + 1);
                                g_pause_options_phase = 1; /* silent */ } } break;
        case 3: { int v = settings_get_slider3();
                  if (v <= 1) { settings_set_slider3(v + 1);
                                audio_play_se_by_id(0x146); g_pause_options_phase = 1; } } break;
        default: { int v = settings_get_slider4();
                  if (v <= 0) { settings_set_slider4(v + 1);
                                audio_play_se_by_id(0x146); g_pause_options_phase = 1; } } break;
        }
    }

    /* UP — cursor row -1 (wrap %5) (engine 0x47fda8). */
    if (held & 0x4u) {
        g_pause_options_row = (g_pause_options_row + 4) % 5;
        audio_play_se_by_id(0x146);
        title_save_dialog_cursor_slide(168.0f,
                                       (float)g_pause_options_row * 40.0f + 168.0f);
    }
    /* DOWN — cursor row +1 (wrap %5) (engine 0x47fdcc). */
    if (held & 0x8u) {
        g_pause_options_row = (g_pause_options_row + 6) % 5;
        audio_play_se_by_id(0x146);
        title_save_dialog_cursor_slide(168.0f,
                                       (float)g_pause_options_row * 40.0f + 168.0f);
    }
}

/* FUN_0047ff40 — the Items submenu (type 1) update.
 *
 * The list (FUN_00469414(1)): Z picks (SE 0x143), B closes the submenu (SE
 * 0x13d); a confirm on a dungeon floor (saved mode 1, stage type >= 1) opens the
 * Use / Throw away choice (DAT_074b28a4 = 1, the cursor at (32, 108 + 56·opt)).
 * In the choice: up / down (held: 0x40000 / 0x80000 in the dword) toggle it (SE 326), B backs out
 * (SE 317), Z acts on the selected item:
 *   - Throw away: queued for FUN_0048b850 (DAT_0438b550 = 1, the first free
 *     DAT_0438b554 slot), out of the bag (FUN_00468fd0), SE 323;
 *   - Use: not while boosted (dae9c / daea4) nor off a floor; Food restores HP /
 *     SP (FUN_004849a6) unless both are full (DAT_0734b9ac); Medicine
 *     (FUN_00484bcb); a used item leaves the bag, SE 323; else SE 362;
 *   - an item flagged 0x20 (or 0x10 for Use) cannot be: SE 362.
 * Every outcome raises the result message (DAT_074b28a8); Z / B then closes it.
 * The render is scene_pause's. */
/* FUN_0047f46a: Equip's "best" (row 0): for each of the 5 slots, the bag's
 * wearable that beats the worn one on the sum of its 4 stats (FUN_0048093f)
 * swaps in; then the bag closes its gaps */
static void pause_equip_auto(int32_t *eq, int chara)
{
    int *bag = adv_guild_bag();
    const int n = adv_guild_bag_size();
    for (int i = 0; i != 5; i++) {
        for (int k = 0; k != n; k++) {
            int *b = &bag[k];
            if (*b == -1 || (*b & 0x10) != 0 || !item_equip_check(chara, i, *b))
                continue;
            int32_t worn[4] = { 0 }, cand[4] = { 0 };
            chara_equip_item_stats((uint32_t)eq[i + 1], worn);
            chara_equip_item_stats((uint32_t)*b, cand);
            if (worn[0] + worn[1] + worn[2] + worn[3] < cand[0] + cand[1] + cand[2] + cand[3]) {
                const int t = eq[i + 1];
                eq[i + 1] = *b;
                *b = t;
            }
        }
    }
    for (int i = 0; i != n; i++) {
        for (int pass = 0; pass < 2 && bag[i] == -1; pass++) {
            for (int j = i; j < n - 1; j++) bag[j] = bag[j + 1];
            bag[n - 1] = -1;
        }
    }
}

/* FUN_0047f46a for the current chara (the floor's "Equip items in bag?" Yes) */
void pause_equip_optimum(void)
{
    const int chara = chara_equip_get_current_chara();
    uint8_t *wb = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (wb == NULL || chara < 0)
        return;
    pause_equip_auto((int32_t *)(void *)(wb + 0x2ceb0 + 108 * chara), chara);
}

/* the Equip cursor's spot: (16, 36 · row + 80) */
static float equip_row_y(void)
{
    return spill32((long double)spill32((long double)(36 * g_pause_items_opt)) + 80.0f);
}

/* FUN_004802cf: the pause's Equip screen (type 5).  28a4 set: the 6-row slot
 * list (row 0 = best, rows 1..5 = the worn items, cursor 28ac); clear: the bag
 * list (mode 6) for the chosen slot. */
void pause_equip_submenu_update(void)
{
    const uint32_t in = (uint32_t)g_sim_buttons[0].pressed | ((uint32_t)g_sim_buttons[0].held << 16);
    const int chara = chara_equip_get_current_chara();
    uint8_t *wb = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (wb == NULL)
        return;
    int32_t *eq = (int32_t *)(void *)(wb + 0x2ceb0 + 108 * chara);   /* DAT_04510648 */
    {
        const int *bag = adv_guild_bag();
        char buf[64];
        for (int k = 0; k < 10; k++) {
            snprintf(buf, sizeof buf, "HI:%d     ", bag[k]);
            audio_mci_record_command(55, k + 10, buf);   /* FUN_00451874 */
        }
    }
    if (g_pause_save_overwrite != 0) {                    /* DAT_074b28a4 */
        if (display_menu_detail() != 0) {                 /* FUN_004681e6 */
            if (in & 0x70u) {
                display_menu_detail_close();              /* FUN_004681d3 */
                title_save_dialog_cursor_set_visible(1);  /* FUN_0043561a */
                audio_play_se_by_id(710);
            }
        } else if (in & 0x20u) {
            audio_play_se_by_id(317);
            g_pause_sub_dir  = 0;                         /* DAT_074b2884 */
            g_pause_sel_anim = 0;                         /* DAT_074b2870 */
            title_save_dialog_cursor_set_visible(0);      /* FUN_00435612 */
            stage_load_pulse_set_active(0);               /* FUN_004682d0 */
        } else if (in & 0x40u) {
            if (g_pause_items_opt > 0 && eq[g_pause_items_opt] != -1) {
                display_menu_detail_open(0);              /* FUN_004681db(0) */
                display_menu_set_highlight(eq[g_pause_items_opt]);   /* FUN_00468286 */
                title_save_dialog_cursor_set_visible(0);
                audio_play_se_by_id(710);
            }
        } else if ((in & 0x10u) == 0) {
            const int rows = s_equip_slots + 1;
            if (in & 0x40000u) g_pause_items_opt = (g_pause_items_opt + s_equip_slots) % rows;
            else if (in & 0x80000u) g_pause_items_opt = (g_pause_items_opt + rows + 1) % rows;
            else goto tail;
            audio_play_se_by_id(326);
            title_save_dialog_cursor_slide(16.0f, equip_row_y());   /* FUN_00435710 */
        } else {
            audio_play_se_by_id(323);
            if (g_pause_items_opt != 0) {
                g_pause_save_overwrite = 0;
                display_menu_cursor_to_row();             /* FUN_0046939a */
                display_menu_set_compare(chara, g_pause_items_opt - 1);   /* FUN_00468233 */
            } else {
                pause_equip_auto(eq, chara);              /* FUN_0047f46a */
                display_menu_open(6, 1);                  /* FUN_00468338(6, 1) */
                stage_load_pulse_reset_counter_to_5();    /* FUN_004682e3 */
                title_save_dialog_cursor_snap(16.0f, equip_row_y());    /* FUN_00435693 */
            }
        }
    } else {
        const int r = display_menu_update(1);             /* FUN_00469414(1) */
        if (r == 2) {
            g_pause_save_overwrite = 1;
            display_menu_set_compare(-1, 0);
            audio_play_se_by_id(317);
            title_save_dialog_cursor_slide(16.0f, equip_row_y());
        } else if (r == 1 || r == 3) {
            const int item = display_menu_selected();     /* FUN_00469a9f */
            if ((item & 0x10) == 0 && item_equip_check(chara, g_pause_items_opt - 1, item)) {
                if (r != 1) {
                    audio_play_se_by_id(323);
                    goto tail;
                }
                g_pause_save_overwrite = 1;
                eq[g_pause_items_opt] = display_menu_swap_selected(eq[g_pause_items_opt]);   /* FUN_00468f6d */
                display_menu_set_compare(-1, 0);
                int *bag = adv_guild_bag();
                const int n = adv_guild_bag_size();
                for (int k = 0; k != n; k++) {
                    if (bag[k] != -1) continue;
                    for (int j = k; j < n - 1; j++) bag[j] = bag[j + 1];
                    bag[n - 1] = -1;
                }
                display_menu_open(6, 0);
                stage_load_pulse_reset_counter_to_5();
                title_save_dialog_cursor_slide(16.0f, equip_row_y());
            } else if (r == 3) {
                audio_play_se_by_id(362);
                display_menu_confirm_cancel();            /* FUN_0046940c */
            }
        }
    }
tail:
    if (g_pause_save_overwrite == 1)
        display_menu_set_highlight(g_pause_items_opt != 0 ? eq[g_pause_items_opt] : -2);
}

void pause_items_submenu_update(void)
{
    const uint16_t pressed = g_sim_buttons[0].pressed;    /* DAT_073dddd4 */
    uint32_t *bank = save_work_dwords_at(save_work_active_slot());
    if (g_pause_save_overwrite != 0) {                    /* DAT_074b28a4 */
        if (g_pause_items_done != 0) {
            if (g_pause_items_opt != 0) display_menu_msg_throw();   /* FUN_00468d0c */
            else display_menu_msg_use();                           /* FUN_00468d05 */
            if (pressed & 0x30u) {
                display_menu_msg_reset();                 /* FUN_00468d13 */
                g_pause_save_overwrite = 0;
                g_pause_items_done = 0;
                title_save_dialog_cursor_set_visible(1);  /* FUN_0043561a */
                display_menu_cursor_to_row();             /* FUN_0046939a */
                display_menu_highlight_row();             /* FUN_00468294 */
            }
            return;
        }
        if (pressed & 0x20u) {
            g_pause_save_overwrite = 0;
            display_menu_cursor_to_row();
            audio_play_se_by_id(317);
            return;
        }
        if ((pressed & 0x10u) == 0) {
            /* DAT_073dddd4 as a dword: 0x40000 / 0x80000 = held (DAT_073dddd6) up / down */
            const uint16_t held = g_sim_buttons[0].held;
            if (held & 0x4u) g_pause_items_opt = (g_pause_items_opt + 1) % 2;
            else if (held & 0x8u) g_pause_items_opt = (g_pause_items_opt + 3) % 2;
            else return;
            audio_play_se_by_id(326);
            title_save_dialog_cursor_slide(32.0f, spill32((long double)spill32((long double)(56 * g_pause_items_opt)) + 108.0f));
            return;
        }
        const int item = display_menu_selected();         /* FUN_00469a9f */
        if (item == -1) return;
        if (item & 0x20) {
            if (g_pause_items_opt != 0) {
                display_menu_msg_throw();
                goto refuse;
            }
        } else if ((item & 0x10) == 0 || g_pause_items_opt != 0) {
            if (g_pause_items_opt != 0) {                 /* Throw away */
                audio_play_se_by_id(323);
                g_dat_0438b550 = 1;
                for (int k = 0; k < 20; k++)
                    if (g_dat_0438b554[k] == -1) { g_dat_0438b554[k] = item; break; }
                display_menu_remove_selected(bank);       /* FUN_00468fd0 */
                display_menu_msg_throw();
                title_save_dialog_cursor_set_visible(0);  /* FUN_00435612 */
                g_pause_items_done = 1;
                return;
            }
            int used = 0;
            display_menu_set_full(0);                     /* DAT_0734b9ac = 0 */
            if (PW(0x56dae9cu).i != 0 || PW(0x56daea4u).i != 0) {
                g_pause_items_done = 1;
                title_save_dialog_cursor_set_visible(0);
                audio_play_se_by_id(362);
                return;
            }
            if (mapcol_maptype() < 1) {
                audio_play_se_by_id(362);
                return;
            }
            if (item_category_is(item, "Food")) {
                const uint8_t *w = (const uint8_t *)bank;
                const uint8_t *c = w ? w + 0x2ceb0 + 0x6c * chara_equip_get_current_chara() : NULL;
                int16_t h0 = 0, h1 = 0, s0 = 0, s1 = 0;
                if (c) { memcpy(&h0, c + 0x3c, 2); memcpy(&h1, c + 0x3e, 2); memcpy(&s0, c + 0x40, 2); memcpy(&s1, c + 0x42, 2); }
                const int32_t hp = item_hp_recovery(item), sp = item_sp_recovery(item);   /* FUN_004848c4 / FUN_00484948 */
                const float hmax = spill32((long double)(h0 + h1)), smax = spill32((long double)(s0 + s1));
                int room;
                if (hp <= 0) room = PW(0x56db0c0u).f < smax;
                else if (sp > 0 && PW(0x56db0c0u).f < smax) room = 1;
                else room = PW(0x56db0bcu).f < hmax;
                if (room) {
                    used = 1;
                    int32_t dh = 0, ds = 0;
                    switch (item_use_food(item, &dh, &ds)) {   /* FUN_004849a6 */
                    case 1: display_menu_set_gains(dh, -1); break;
                    case 2: display_menu_set_gains(-1, ds); break;
                    case 3: display_menu_set_gains(dh, ds); break;
                    default: break;
                    }
                } else {
                    display_menu_set_full(1);
                    g_pause_items_done = 1;
                    title_save_dialog_cursor_set_visible(0);
                }
            }
            if (item_category_is(item, "Medicines")) {
                used = 1;
                display_menu_set_gains(item_use_medicine(item), 0);   /* FUN_00484bcb */
            }
            if (used) {
                display_menu_remove_selected(bank);
                display_menu_msg_use();
                title_save_dialog_cursor_set_visible(0);
                g_pause_items_done = 1;
                audio_play_se_by_id(323);
            } else {
                audio_play_se_by_id(362);
            }
            return;
        }
        display_menu_msg_use();
    refuse:
        audio_play_se_by_id(362);
        title_save_dialog_cursor_set_visible(0);
        g_pause_items_done = 1;
        return;
    }

    const int r = display_menu_update(1);          /* FUN_00469414(1) */
    if (r == 3) {
        audio_play_se_by_id(0x143);                /* pick-up arm SE */
    } else if (r == 2) {                           /* CANCEL → close the submenu */
        g_pause_sub_dir  = 0;                      /* DAT_074b2884 */
        g_pause_sel_anim = 0;                      /* DAT_074b2870 */
        title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
        stage_load_pulse_set_active(0);            /* FUN_004682d0 (DAT_0734b9a0=0) */
        audio_play_se_by_id(0x13d);                /* cancel SE */
    } else if (r == 1 && g_pause_saved_mode == 1 && mapcol_maptype() >= 1) {
        g_pause_save_overwrite = 1;                /* the Use / Throw away choice */
        g_pause_items_opt = 0;
        title_save_dialog_cursor_slide(32.0f, 108.0f);
    }
}

/* The Items submenu is open + navigable (the ITEMS_READY anchor predicate):
 * scene mode 9, sub_anim==10, Items (type 1) selected.  Rebases nav past the
 * per-side-variable pause-open ramp (same as the other pause submenus). */
int pause_items_navigable(int scene_mode)
{
    return scene_mode == 9
        && g_pause_sub_anim == 10
        && g_pause_sel >= 0 && g_pause_sel < SCENE_PAUSE_MAX_ENTRIES
        && g_pause_entries[g_pause_sel] == 1;
}

/* The Options submenu is open + navigable (the anchor OPTIONS_READY predicate):
 * scene mode 9, sub_anim==10, Options (type 2) selected. Rebases nav past the
 * per-side-variable pause-open ramp (same as the save/encyclopedia pickers). */
int pause_options_navigable(int scene_mode)
{
    return scene_mode == 9
        && g_pause_sub_anim == 10
        && g_pause_sel >= 0 && g_pause_sel < SCENE_PAUSE_MAX_ENTRIES
        && g_pause_entries[g_pause_sel] == 2;
}

/* The Save submenu is open + navigable (the anchor SAVE_PICKER_READY predicate):
 * scene mode 9, the submenu fully open (sub_anim==10), Save (type 3) selected. */
int pause_save_picker_navigable(int scene_mode)
{
    return scene_mode == 9
        && g_pause_sub_anim == 10
        && g_pause_sel >= 0 && g_pause_sel < SCENE_PAUSE_MAX_ENTRIES
        && g_pause_entries[g_pause_sel] == 3;
}

/* The Encyclopedia submenu is open + navigable (the anchor ENCYCLOPEDIA_READY
 * predicate): scene mode 9, sub_anim==10, Encyclopedia (type 6) selected.
 * Rebases nav past the per-side-variable pause-open ramp (same as the save
 * picker) so the hand-cursor bob + nav inputs are picker-time-relative. */
int pause_encyclopedia_navigable(int scene_mode)
{
    return scene_mode == 9
        && g_pause_sub_anim == 10
        && g_pause_sel >= 0 && g_pause_sel < SCENE_PAUSE_MAX_ENTRIES
        && g_pause_entries[g_pause_sel] == 6;
}

/* The type-4 Exit-confirm — "Returning to title screen? Are you sure?" → Yes
 * quits to the title, No cancels back to the menu (engine FUN_0047fa76
 * L82059-82102, the DAT_074b2830>=1 branch).
 *
 *   frame 1 (just armed): pop the choice box (FUN_00434def).
 *   while polling (exit_phase < 1): FUN_00434ed2 → 1=Yes (start the quit) /
 *     2=No|B (cancel: clear exit_confirm + sel_anim, back to the menu).
 *   quitting (exit_phase >= 1): tick the counter; @0xf start the fade-OUT
 *     (FUN_004526f5); once the fade completes (FUN_004528b3) AND Exit is still
 *     the selection, run the teardown + scene→TITLE + spawn the title load +
 *     start the fade-IN (FUN_0045281c).
 *
 * The per-scene teardown FUN_00474d92 (saved_mode==1 house) frees the
 * house/shop D3D resources — see the PORT-DEBT at scene1_player_ctrl.c
 * (FUN_00474d92) — a faithful no-op
 * here (the port's resource model differs; the title reloads its own assets).
 * The 6/0xb/8 saved-mode teardowns are other scenes (PORT-DEBT).
 *
 * The title re-init is the worker case-0 (TITLE) load — `worker_load_spawn`
 * here dispatches LAB_0045293d case 0 (= FUN_004733d5 asset reload +
 * FUN_0049a3a3 menu reset), registered as scene_title_reinit at boot.  It
 * resets the stale title sub-state (the boot Continue-picker, submenu_state==1)
 * back to the resting main menu, so Yes→title now lands on the title MENU
 * pixel-bit-exact vs retail (gt8 0.0000% across the settled title window),
 * not the load-game card picker.  See scene_title_reinit + pause-menu.md. */
static void pause_exit_confirm_update(void)
{
    const uint16_t pressed = g_sim_buttons[0].pressed;   /* DAT_073dddd4 */

    if (g_pause_exit_confirm == 1)
        choice_box_open("Returning to title screen. Are you sure?",
                        /*mode=*/1, /*sel=*/0);          /* FUN_00434def */
    g_pause_exit_confirm++;

    if (g_pause_exit_phase < 1) {
        if (g_pause_exit_confirm > 1) {
            const int r = choice_box_poll(pressed, 1);   /* FUN_00434ed2(1) */
            if (r == 1) {                                /* Yes → quit */
                g_pause_exit_phase = 1;
            } else if (r == 2) {                         /* No / B → cancel */
                g_pause_exit_confirm = 0;                /* DAT_074b2830 = 0 */
                g_pause_sel_anim     = 0;                /* DAT_074b2870 = 0 */
            }
        }
    } else {
        g_pause_exit_phase++;
        if (g_pause_exit_phase == 0xf)
            fade_phase1_start(0, 0x11);                  /* FUN_004526f5 — fade out */
        if (g_pause_exit_phase > 0xe && fade_is_done()   /* FUN_004528b3 */
            && g_pause_sel >= 0 && g_pause_sel < SCENE_PAUSE_MAX_ENTRIES
            && g_pause_entries[g_pause_sel] == 4) {
            sim_set_mode_9a0(0);                         /* FUN_00453373 (DAT_06a499a0=0) */
            /* FUN_00474d92 house teardown: see the PORT-DEBT at scene1_player_ctrl.c. */
            d3d_pool_release_type(0xc);                  /* FUN_00473c03 — free pause assets */
            g_scene_state = 0;                           /* DAT_0438b1c0 = 0 → TITLE */
            worker_load_spawn();                         /* FUN_00452cde — title load */
            fade_phase_out_start(0, 0x11);               /* FUN_0045281c — fade in */
        }
    }
}

/* FUN_0047fa76 — the mode-9 per-frame update. */
void pause_menu_update(void)
{
    party_gauge_tick();                      /* FUN_0048b6ad: the HP / SP gauges */
    if (g_pause_exit_confirm < 1) {
        if (g_pause_sub_anim < 1) {
            pause_menu_nav();
        } else {
            /* Submenu open/close anim (L82019-82030). */
            if (g_pause_sub_dir == 0) {
                g_pause_sub_anim--;
                if (g_pause_sub_anim < 1) g_pause_sub_anim = 0;
            } else {
                g_pause_sub_anim++;
                if (g_pause_sub_anim > 10) g_pause_sub_anim = 10;
            }
            /* L82031 — once fully open, dispatch to the per-type submenu
             * updater: Save (3 → FUN_0047f5bc), Status (0 → FUN_0047fe98),
             * Options (2 → FUN_0047fc44), Encyclopedia (6 → FUN_0049f365),
             * Items (1 → FUN_0047ff40), Equip (5 → FUN_004802cf). */
            if (g_pause_sub_anim == 10) {
                const int t = g_pause_entries[g_pause_sel];
                if (t == 3) {
                    pause_save_submenu_update();
                } else if (t == 0) {
                    pause_status_submenu_update();    /* FUN_0047fe98 */
                } else if (t == 2) {
                    pause_options_submenu_update();   /* FUN_0047fc44 */
                } else if (t == 1) {
                    pause_items_submenu_update();     /* FUN_0047ff40 */
                } else if (t == 5) {
                    pause_equip_submenu_update();     /* FUN_004802cf */
                } else if (t == 6) {
                    /* engine L82045: close on B (returns 1). */
                    if (encyclopedia_update() == 1) {
                        g_pause_sub_dir  = 0;     /* DAT_074b2884 */
                        g_pause_sel_anim = 0;     /* DAT_074b2870 */
                        title_save_dialog_cursor_set_visible(0);  /* FUN_00435612 */
                    }
                }
            }
        }
    } else {
        /* exit-confirm (type 4 "Returning to title screen?"): the dialog +
         * Yes→quit-to-title / No→cancel.  Engine FUN_0047fa76 L82059-82102. */
        pause_exit_confirm_update();
    }

    g_pause_frame++;   /* _DAT_074b2874 */
    /* FUN_004356cd (engine L82104) — the shared hand-cursor bob + 6-frame
     * slide step.  Retail runs it at the END of FUN_0047fa76 (pause_menu_update)
     * every menu frame; during mode 9 the per-mode sim dispatch (which ticks
     * the cursor for modes 1/8/6) is SKIPPED (sim.c counter_998 path), so this
     * is the ONLY tick that advances the cursor while the pause menu is up.
     * Without it the Encyclopedia's sliding hand cursor never reaches its nav
     * target (the save submenu hides the hand cursor, so it never surfaced). */
    title_save_dialog_anim_tick();
}

/* ─── Win32 worker_load wiring + sprite storage ─────────────────────── */

/* ─── calendar / quota date math (engine FUN_00482033/59, FUN_0048d997) ───
 *
 * All three read the WORKING save bank by byte offset (engine reads
 * &DAT_044e3798 + slot*0x2dfc8 + off; the port's save_work_dwords_at(slot)
 * is that same arena, dword-indexed).  Field map (dword index / byte off):
 *   gold     3      / 0xc       day      0xb0fb / 0x2c3ec
 *   pe-cache 0xb0fa / 0x2c3e8   xp-cur   0xb0fd / 0x2c3f4
 *   xp-start 0xb0fe / 0x2c3f8   xp-end   0xb0ff / 0x2c3fc
 *   level    0xb100 / 0x2c400   mode     0xb759 / 0x2dd64
 *   discount byte 0x2bc56.
 * NB the save_bank.h "DAY_INDEX"(0xb0fe)/"RANK_THRESHOLD"(0xb0ff) names are
 * the merchant-rank XP start/next-threshold here (FUN_00406xxx XP animator),
 * NOT calendar fields; the calendar day is CARD_DAY (0xb0fb). */

/* FUN_00482033 (all.c:83631) — the calendar "today" day index for `bank`. */
int pause_day_index(const uint32_t *bank)
{
    int day  = (int32_t)bank[0xb0fb];      /* +0x2c3ec */
    int mode = (int32_t)bank[0xb759];      /* +0x2dd64 */
    if (mode != 2) {
        if (mode != 3)
            return day;                     /* normal mode: raw day */
        day -= 0x24;                        /* mode 3: day - 36 */
    }
    return day % 0x23;                      /* mode 2/3: wrap to the 35-day cycle */
}

/* FUN_00482059 (all.c:83649) — the period-end (next "payment due") day, the
 * day rounded up to the next week boundary; cached back to +0x2c3e8 (the
 * engine writes it, idempotent for a given day). */
int pause_period_end(void)
{
    uint32_t *bank = save_work_dwords_at(save_work_active_slot());
    if (!bank) return 0;
    int day  = pause_day_index(bank);
    int mode = (int32_t)bank[0xb759];
    int pe;
    if (mode == 2 || mode == 3) {
        pe = (day / 7) * 7 + 6;
    } else if (day == 0) {
        bank[0xb0fa] = 7;                   /* +0x2c3e8 cache */
        return 7;
    } else {
        pe = ((day - 1) / 7 + 1) * 7;       /* round up to next multiple of 7 */
    }
    bank[0xb0fa] = (uint32_t)pe;
    return pe;
}

/* FUN_0048d997 (all.c:91012) — the weekly quota number (the payment due by
 * the period end); halved-by-100 when the discount byte +0x2bc56 is set. */
int pause_weekly_quota(void)
{
    uint32_t *bank = save_work_dwords_at(save_work_active_slot());
    if (!bank) return 0;
    int mode = (int32_t)bank[0xb759];
    int q = 500000;
    if (mode == 2) {
        int week = (int32_t)bank[0xb0fb] / 7;   /* DAT_0450fb84 = day field +0x2c3ec */
        if (week == 0)      q = 20000;
        else if (week == 1) q = 80000;
        else if (week == 2) q = 200000;
        else if (week == 3) q = 500000;
        else if (week == 4) q = 1000000;
        else if (week == 5) q = 2000000;
        else                q = (week - 3) * 1000000;
    } else {
        int pe = pause_period_end();
        if (pe == 0)        q = 300;
        else if (pe < 9)    q = 10000;
        else if (pe < 0x10) q = 30000;          /* < 16 */
        else if (pe > 0x16) q = (pe > 0x1d) ? 500000   /* > 29: default */
                                            : 200000;  /* 23..29     */
        else                q = 80000;          /* 16..22 */
    }
    if (((const uint8_t *)bank)[0x2bc56] != 0)  /* discount halves to 1/100 */
        q /= 100;
    return q;
}

#ifdef _WIN32

#include <d3d8.h>
#include <math.h>          /* sinf — the selected-row flash */
#include "render_quad.h"   /* render_quad_state_setup / bind / add / flush */
#include "choice_box.h"          /* choice_box_draw = FUN_0043537e (tail) */
#include "title_save_dialog.h"   /* the shared cursor + save-dialog frame (tail) */
#include "save_work.h"           /* save_work_dwords_at / save_work_active_slot (the bank) */
#include "sysassets.h"           /* g_sysassets.item_win_tga = DAT_073d8748 (save-bar) */
#include "dungeon_hud.h"         /* FUN_004072f5, the party panel (dungeon Items) */
#include "font_draw.h"
#include "settings_panel.h"      /* the shared Options config-panel render (FUN_0049c050) */
#include "scene1_top_hud.h"      /* scene1_top_hud_draw_number = FUN_00406a60 (gold/quota) */
#include "scene1_merchant_hud.h" /* scene1_merchant_hud_draw_level = FUN_00481ec3 (level) */

sprite_t g_scene_pause_pause;
sprite_t g_scene_pause_bg_rete;
sprite_t g_scene_pause_result_bord01;
sprite_t g_scene_pause_dungeonbord;
sprite_t g_scene_pause_sousa[SCENE_PAUSE_SOUSA_COUNT];
sprite_t g_scene_pause_status[SCENE_PAUSE_STATUS_COUNT];

static IDirect3DDevice8 *g_scene_pause_dev = 0;

/* Slot → destination sprite_t. Mirrors the engine's BSS layout. */
static sprite_t *scene_pause_slot_dest(int slot)
{
    switch (slot) {
        case 0:  return &g_scene_pause_pause;
        case 1:  return &g_scene_pause_bg_rete;
        case 2:  return &g_scene_pause_result_bord01;
        case 3:  return &g_scene_pause_dungeonbord;
        default: break;
    }
    if (slot >= 4 && slot <= 11) return &g_scene_pause_sousa[slot - 4];
    if (slot >= 12 && slot <= 19) return &g_scene_pause_status[slot - 12];
    return 0;
}

static int win32_load_fn(const char *path, int slot, int w, int h,
                          void *userdata)
{
    IDirect3DDevice8 *dev = (IDirect3DDevice8 *)userdata;
    sprite_t *dst = scene_pause_slot_dest(slot);
    if (!dst) return 0;
    /* Engine: FUN_0047193c(0xc, dst, name, w, h). Format flag 0xc is
     * dropped — same as all other sprite_load call sites. */
    return sprite_load(dev, path, (uint32_t)w, (uint32_t)h, dst);
}

static void scene_pause_body(void)
{
    /* Engine LAB_00452c4e (objdump @ 0x452c4e..c53):
     *
     *     call 0x435873   ; pause-state FPU init
     *     call 0x473a3e   ; 20-asset load
     *
     * Order matters: the FPU init writes the (32,80) pause-layout
     * constants that any consumer of pause-menu rendering reads. Both
     * land in the same secondary worker tick. */
    scene_pause_state_init();
    scene_pause_load_with(win32_load_fn, g_scene_pause_dev);
}

/* Primary worker case 9 (objdump 0x4529c6 — the AUTHORITATIVE live path;
 * the C4E secondary FUN_00452e75 is unreferenced/dead). When the worker is
 * spawned with g_scene_state==9 (at ramp==3) it sub-dispatches on the pause
 * action: action 0 (ESC menu) → FUN_00473a3e (the 20-asset pause load).
 * Actions 1/2 (other entries) = PORT-DEBT. The FPU init (0x435873) is
 * C4E-only; pause_menu_setup already ran it on the main thread. */
static void pause_worker_case9(void)
{
    if (g_pause_action == 0) {
        scene_pause_load_with(win32_load_fn, g_scene_pause_dev);
    } else if (g_pause_action == 1) {
        day_end_init();                                  /* FUN_0048da71 */
        day_end_load_assets(g_scene_pause_dev);          /* FUN_00473618 */
    }
    else if (g_pause_action == 2) {
        dungeon_results_open();                          /* FUN_0048f87c */
        /* PORT-DEBT(render-coupled, FUN_0048f87c): the results screen's assets */
    }
}

void scene_pause_init(struct IDirect3DDevice8 *dev)
{
    g_scene_pause_dev = (IDirect3DDevice8 *)dev;
    /* The C4E secondary body (dead in the engine, kept for completeness). */
    worker_load_set_sec_body(WORKER_LOAD_SEC_BODY_C4E, scene_pause_body);
    /* The LIVE pause-load path: primary worker case 9. */
    worker_load_set_cb(9, pause_worker_case9);
}

/* FUN_004820ba — the pause-menu render.
 *
 * M2  (done): the pause_bg_rete backdrop (engine L83706-83725).
 * M2b (done): the option list (L83726-83789 — COLOROP=ADD icon+label rows
 *             from pause.tga) + the "PAUSE MENU" header (L83790-83800,
 *             COLOROP=MODULATE) + the shared overlay tail (L83953-83955).
 * M2c (this): the calendar/gold/level block (L83801-83930, gated sub_anim<10
 *             → drawn at rest): pause.tga panel + merchant-rank XP bar +
 *             calendar markers (MODULATE) + item_win number glyphs (gold via
 *             FUN_00406a60, quota via FUN_00406a60, level via FUN_00481ec3).
 *             Retail draws [4]=6q panel / [5]=1q today / [6]=3q period-end /
 *             [7]=quota / [8]=gold / [9]=level.
 *
 * The pre-backdrop fx layer [0] (the captured/blurred RT) is drawn by the
 * fade system before this function (M3, done).
 * M4 (this): the sub_anim>0 submenu dispatch (L83931-83952) — Save (type 3)
 *            → FUN_004812e4 → the save-slot card list. The other submenu
 *            renders are dispatched below (Status: see the PORT-DEBT at the
 *            sub_anim dispatch).
 *
 * Geometry/diffuse recovered from objdump 0x4820ba-0x482400 (the decompile
 * dropped the register-built diffuse args + some FP consts; all verified
 * 1:1 against the .rdata float table). */

/* FUN_004812e4 — the pause Save submenu render wrapper. Computes the
 * save-phase pulse (clamp(c89c-30, 0, 30)), renders the shared card list, then
 * (during a commit, c89c>0) the save-progress bar over the selected card. */
void pause_save_picker_render(IDirect3DDevice8 *d)
{
    int phase = g_pause_save_phase - 0x1e;
    if (phase < 0)    phase = 0;
    if (phase > 0x1e) phase = 0x1e;
    save_picker_render(d, 0.0f, g_pause_save_cursor, g_pause_save_scroll,
                       g_pause_save_vscroll, g_pause_save_hscroll, phase,
                       &g_scene_pause_pause);   /* the pause scene's pause.tga */

    /* ── the save-progress bar (engine FUN_004812e4 @ 0x481358, gated c89c>0).
     * Two item_win.tga quads over the selected card under COLOROP=ADDSIGNED:
     * an empty-bar frame + a fill quad whose width grows with c89c/30. The grey
     * passthrough pulses with the same sin the selected card uses; alpha fades
     * out past c89c>0x34. Geometry/consts from objdump 0x481358-0x481408 (the
     * decompile dropped the −128 sin amplitude + reordered the quad args). */
    if (g_pause_save_phase > 0) {
        const sprite_t *iw = &g_sysassets.item_win_tga;   /* DAT_073d8748 */
        const uint32_t iw_w = iw->width, iw_h = iw->height;
        const int c89c = g_pause_save_phase;

        float frac = (float)c89c / 30.0f;                 /* local_8 — fill % */
        if (frac > 1.0f) frac = 1.0f;

        int grey = 0x7f;                                  /* uVar2 */
        if (c89c > 0x1e)
            grey = 0x7f - (int)(sinf((float)(c89c - 0x1e) * 3.1415927f / 30.0f)
                                * -128.0f);
        int alpha = 0xff;                                 /* iVar1 */
        if (c89c > 0x34) alpha = c89c * -0x20 + 0x77f;
        const uint32_t diffuse =
            ((uint32_t)alpha << 24) | ((uint32_t)grey << 16)
            | ((uint32_t)grey << 8) | (uint32_t)grey;

        /* y tracks the selected row: (cursor − scroll)·140 + 96 (local_c). */
        const float by = (float)((g_pause_save_cursor - g_pause_save_scroll) * 0x8c)
                         + 96.0f;

        render_quad_bind(d, iw);                          /* SetTexture(0, item_win) */
        IDirect3DDevice8_SetTextureStageState(d, 0, D3DTSS_COLOROP,
                                              D3DTOP_ADDSIGNED);  /* (0,1,8) */
        {   /* empty-bar frame: dst(180,by,280,40) src(704,896,984,936). */
            const float dst[4] = { 180.0f, by, 280.0f, 40.0f };
            const float src[4] = { 704.0f, 896.0f, 984.0f, 936.0f };
            render_quad_add(dst, src, iw_w, iw_h, diffuse);
        }
        {   /* fill: width = frac·280; dst(180,by,W,40) src(704,936,704+W,976). */
            const float w = frac * 280.0f;
            const float dst[4] = { 180.0f, by, w, 40.0f };
            const float src[4] = { 704.0f, 936.0f, 704.0f + w, 976.0f };
            render_quad_add(dst, src, iw_w, iw_h, diffuse);
        }
        render_quad_flush(d);
        IDirect3DDevice8_SetTextureStageState(d, 0, D3DTSS_COLOROP,
                                              D3DTOP_MODULATE);  /* (0,1,4) */
    }
}

/* FUN_004809c7(chara, x, y, all, optimum): the Equip screen's slot rows —
 * item_win (400,240)-(640,304) at 240 x 38.4, 36 apart from y + 80, x + 16
 * half-alpha, the row DAT_074b28ac (or all) opaque at x + 32; with `optimum`
 * row 0 reads "Optimum Equipment" (centred, 12/13) and row k the chara's
 * slot k, else row k its slot k + 1 (FUN_0046add8 at x + 16, y + 2) */
static void pause_equip_slots(IDirect3DDevice8 *d, int chara, float x, float y, int all, int optimum)
{
    const sprite_t *win = &g_sysassets.item_win_tga;
    const uint8_t *w = save_work_bank_at(save_work_active_slot());
    if (win->tex == NULL || w == NULL || chara < 0) return;
    const int32_t *rec = (const int32_t *)(const void *)(w + 0x2ceb0 + 0x6c * chara);
    const int n = s_equip_slots + (optimum == 1);
    for (int k = 0; k < n; k++) {
        int a = 128;
        float rx = spill32((long double)x + 16.0f);
        const float ry = spill32((long double)spill32((long double)spill32((float)(36 * k)) + y) + 80.0f);
        if (all != 0 || k == g_pause_items_opt) {
            a = 255;
            rx = spill32((long double)x + 32.0f);
        }
        const uint32_t col = 0xffffffu | ((uint32_t)a << 24);
        IDirect3DDevice8_SetTexture(d, 0, (IDirect3DBaseTexture8 *)win->tex);
        {
            const float dst[4] = { rx, ry, 240.0f, 38.400002f };
            const float src[4] = { 400.0f, 240.0f, 640.0f, 304.0f };
            render_quad_add(dst, src, win->width, win->height, col);
        }
        render_quad_flush(d);
        if (optimum == 1 && k == 0) {
            font_draw_text_centered(d, spill32((long double)rx + 120.0f), spill32((long double)ry + 10.0f),
                                    "Optimum Equipment", col, 0.92307699f);
            continue;
        }
        const int32_t item = optimum == 1 ? rec[k] : rec[k + 1];
        if (item != -1)
            item_row_draw(d, spill32((long double)rx + 16.0f), spill32((long double)ry + 2.0f), item, a);
    }
}

/* FUN_00481573(x, y, slot, chara, item): the stat comparison under the Equip
 * slots — per stat (Attack / Defense / Magic / MDef) the slot's item or the
 * candidate touches: base + the equipped sum ("%4d", right at x + 160), "→",
 * and while not picking (DAT_074b28a4 0) the sum with the candidate in the
 * slot (right at x + 226; up 0xffff9b9b, down 0xff9b9bff) when the chara can
 * wear it and it is appraised; 4 rows tighten to 15 apart at 0.7, 3 to 20 */
static void pause_equip_compare(IDirect3DDevice8 *d, float x, float y, int slot, int chara, int item)
{
    const uint8_t *w = save_work_bank_at(save_work_active_slot());
    if (w == NULL || chara < 0) return;
    const int32_t *rec = (const int32_t *)(const void *)(w + 0x2ceb0 + 0x6c * chara);
    static const char *const k_stat[4] = { "Attack", "Defense", "Magic", "MDef" };
    int32_t cur[4] = { 0 }, slot_s[4] = { 0 }, cand[4] = { 0 }, cand_s[4] = { 0 };
    const float cx = spill32((long double)x + 24.0f);
    float cy = spill32((long double)y + 30.0f);
    for (int k = 0; k < 5; k++)
        chara_equip_item_stats((uint32_t)rec[1 + k], cur);
    chara_equip_item_stats((uint32_t)rec[1 + slot], slot_s);
    int can = 0;
    if (g_pause_save_overwrite == 0) {
        for (int k = 0; k < 5; k++)
            chara_equip_item_stats((uint32_t)(k == slot ? item : rec[1 + k]), cand);
        if (item_equip_check(chara, slot, item) != 0) {
            can = 1;
            chara_equip_item_stats((uint32_t)item, cand_s);
        }
    }
    int touched = 0;
    for (int i = 0; i < 4; i++)
        if (slot_s[i] != 0 || cand_s[i] != 0) touched++;
    float step = 24.0f, sc = 0.80000001f;
    if (touched == 4) { cy = spill32((long double)y + 20.0f); step = 15.0f; sc = 0.69999999f; }
    if (touched == 3) { cy = spill32((long double)y + 20.0f); step = 20.0f; }
    for (int i = 0; i < 4; i++) {
        if (slot_s[i] == 0 && cand_s[i] == 0) continue;
        char buf[32];
        font_draw_text(d, spill32((long double)cx + 16.0f), cy, k_stat[i], 0xffffffffu, sc);
        snprintf(buf, sizeof buf, "%4d", cur[i] + rec[11 + i]);
        font_draw_text_right(d, spill32((long double)spill32((long double)cx + 112.0f - 8.0f) + 32.0f),
                             cy, buf, 0xffffffffu, sc);
        font_draw_text(d, spill32((long double)cx + 152.0f), cy, "\x81\xa8", 0xffffffffu, sc);
        if (g_pause_save_overwrite != 1 && !(item & 0x10) && can) {
            uint32_t col = 0xffffffffu;
            if (cand[i] > cur[i]) col = 0xffff9b9bu;
            if (cand[i] < cur[i]) col = 0xff9b9bffu;
            snprintf(buf, sizeof buf, "%4d", cand[i] + rec[11 + i]);
            font_draw_text_right(d, spill32((long double)cx + 202.0f), cy, buf, col, sc);
        }
        cy = spill32((long double)step + cy);
    }
}

/* FUN_0048185d: the Equip screen — the slots (FUN_004809c7 at y -20 with
 * the Optimum row), pause.tga's STATUS plate (720,432)-(992,512) at (x + 4,
 * 274, 272, 76), the comparison once a slot is chosen, the item window */
static void pause_equip_render(IDirect3DDevice8 *d)
{
    const float ex = spill32(640.0L - (long double)spill32((float)(g_pause_sub_anim << 6)));
    const int chara = chara_equip_get_current_chara();
    pause_equip_slots(d, chara, ex, -20.0f, 0, 1);
    if (g_scene_pause_pause.tex) {
        IDirect3DDevice8_SetTexture(d, 0, (IDirect3DBaseTexture8 *)g_scene_pause_pause.tex);
        const float dst[4] = { spill32((long double)ex + 4.0f), 274.0f, 272.0f, 76.0f };
        const float src[4] = { 720.0f, 432.0f, 992.0f, 512.0f };
        render_quad_add(dst, src, g_scene_pause_pause.width, g_scene_pause_pause.height, 0xffffffffu);
        render_quad_flush(d);
    }
    if (g_pause_items_opt > 0)
        pause_equip_compare(d, ex, 262.0f, g_pause_items_opt - 1, chara, display_menu_selected());
    display_menu_render(d, ex);
}

void pause_menu_render(struct IDirect3DDevice8 *dev)
{
    IDirect3DDevice8 *d = (IDirect3DDevice8 *)dev;

    render_quad_state_setup(d);   /* FUN_0049b425 (engine L83706) */

    /* Backdrop alpha (engine L83708-83713): full unless the selected entry
     * is Status (type 0) AND the submenu is opening, where it fades by
     * sub_anim*0x1a. At rest (sub_anim==0) it is always 0xff. */
    int bg_alpha = 0xff;
    if (g_pause_entries[g_pause_sel] == 0) {
        int a = g_pause_sub_anim * 0x1a;
        if (a > 0xff) a = 0xff;
        bg_alpha = 0xff - a;
    }

    /* pause_bg_rete full-screen (engine L83715-83724): dst {0,0,640,480},
     * src {0,0,640,480}, diffuse = alpha<<24 | 0xffffff. */
    render_quad_bind(d, &g_scene_pause_bg_rete);   /* SetTexture(0, bg_rete) */
    {
        const float dst[4] = { 0.0f, 0.0f, 640.0f, 480.0f };
        const float src[4] = { 0.0f, 0.0f, 640.0f, 480.0f };
        render_quad_add(dst, src,
                        g_scene_pause_bg_rete.width, g_scene_pause_bg_rete.height,
                        ((uint32_t)bg_alpha << 24) | 0xffffffu);
    }
    render_quad_flush(d);          /* FUN_00405354 (engine L83725) */

    /* ── option list (engine L83726-83789): icon+label rows from pause.tga
     * under COLOROP=ADD. Each row r (type t = g_pause_entries[r]) draws a
     * highlight icon then its text label. The selected row uses the larger
     * icon and may flash (sel_anim) / slide toward the submenu header
     * (sub_anim); unselected rows fade out by alpha as the submenu opens. */
    render_quad_bind(d, &g_scene_pause_pause);     /* SetTexture(0, pause.tga) L83726 */
    IDirect3DDevice8_SetTextureStageState(d, 0, D3DTSS_COLOROP,
                                          D3DTOP_ADD);    /* L83727 (1,7) */
    if (g_pause_count != 0) {
        const uint32_t pw = g_scene_pause_pause.width;
        const uint32_t ph = g_scene_pause_pause.height;
        for (int r = 0; r < g_pause_count; r++) {
            const int t = g_pause_entries[r];
            float x = (float)((r & 1) * 0x50 + 0x1b0);      /* 432 / 512   */
            float y = (float)(g_pause_row_spacing * r + 0x20);
            const int is_sel = (r == g_pause_sel);
            int flash = 0;                                  /* select-flash grey */
            int alpha;                                      /* diffuse alpha basis */
            float isrc[4], idst[4];

            if (is_sel) {
                if (g_pause_sel_anim > 0)                   /* L83752-83757 */
                    flash = (int)(sinf((float)g_pause_sel_anim * 3.1415927f
                                       / 15.0f) * 64.0f);
                if (g_pause_sub_anim > 0) {                 /* L83758-83762: lerp */
                    const float k = (float)g_pause_sub_anim;
                    x = ((32.0f - x) * k) / 10.0f + x;
                    y = ((-8.0f - y) * k) / 10.0f + y;
                }
                isrc[0] = 720.0f; isrc[1] = 240.0f;         /* 160×128 icon */
                isrc[2] = 880.0f; isrc[3] = 368.0f;
                idst[0] = x - 32.0f; idst[1] = y - 16.0f;
                idst[2] = 160.0f;    idst[3] = 128.0f;
                alpha = 0xff;
            } else {
                alpha = 0xff - g_pause_sub_anim * 0x20;     /* L83740 gate   */
                if (alpha < 0)                              /* row culled    */
                    continue;
                isrc[0] = 720.0f; isrc[1] = 144.0f;         /* 96×96 icon    */
                isrc[2] = 816.0f; isrc[3] = 240.0f;
                idst[0] = x;      idst[1] = y;
                idst[2] = 96.0f;  idst[3] = 96.0f;
            }
            /* icon diffuse: alpha in the high byte, the flash grey in RGB. */
            render_quad_add(idst, isrc, pw, ph,
                            ((uint32_t)alpha << 24)
                            | ((uint32_t)flash << 16)
                            | ((uint32_t)flash << 8)
                            | (uint32_t)flash);

            /* row text label (engine L83773-83782): src column selected by
             * is_sel, src row by entry type t; dst x-32, y+29, 160×39. */
            {
                const float lsrc[4] = {
                    (float)(is_sel * 0xa0 + 0x180),   /* left  384 / 544 */
                    (float)(t * 0x28 + 1),            /* top   t*40 + 1  */
                    (float)(is_sel * 0xa0 + 0x220),   /* right 544 / 704 */
                    (float)((t * 5 + 5) * 8)          /* bottom t*40 + 40 */
                };
                const float ldst[4] = { x - 32.0f, y + 29.0f, 160.0f, 39.0f };
                render_quad_add(ldst, lsrc, pw, ph,
                                ((uint32_t)alpha << 24)
                                | ((uint32_t)flash << 16)
                                | ((uint32_t)flash << 8)
                                | (uint32_t)flash);
            }
        }
    }
    render_quad_flush(d);                              /* L83789 (always)   */

    /* ── "PAUSE MENU" header (engine L83790-83800): one pause.tga quad under
     * COLOROP=MODULATE, src(64,384)-(320,424) → dst(368,428,256,40), white. */
    IDirect3DDevice8_SetTextureStageState(d, 0, D3DTSS_COLOROP,
                                          D3DTOP_MODULATE);  /* L83790 (1,4) */
    {
        const float src[4] = { 64.0f, 384.0f, 320.0f, 424.0f };
        const float dst[4] = { 368.0f, 428.0f, 256.0f, 40.0f };
        render_quad_add(dst, src,
                        g_scene_pause_pause.width, g_scene_pause_pause.height,
                        0xffffffffu);
    }
    render_quad_flush(d);                              /* L83800 */

    /* ── calendar / merchant-rank / numbers (engine L83801-83930) ──────────
     * Still pause.tga, still COLOROP=MODULATE. The whole block slides with
     * ox = -64*sub_anim (0 at rest) and is gated sub_anim<10. Retail draws
     * [4]=6q panel / [5]=1q today / [6]=3q period-end, then the item_win
     * number glyphs [7]=quota / [8]=gold / [9]=level. */
    if (g_pause_sub_anim < 10) {
        const float ox = (float)(int)(g_pause_sub_anim * -0x40);   /* local_8 */
        const uint32_t pw = g_scene_pause_pause.width;
        const uint32_t ph = g_scene_pause_pause.height;
        uint32_t *bank = save_work_dwords_at(save_work_active_slot());

        /* ── [4]: 6 quads (engine L83801-83866) ────────────────────────── */
        /* A — top-left icon: src(720,0)-(768,48) → dst(ox+32,8,48,48). */
        { const float dst[4]={ox+32.0f,8.0f,48.0f,48.0f},
                      src[4]={720.0f,0.0f,768.0f,48.0f};
          render_quad_add(dst,src,pw,ph,0xffffffffu); }
        /* B — label under it: src(720,368)-(864,416) → dst(ox+32,60,144,48). */
        { const float dst[4]={ox+32.0f,60.0f,144.0f,48.0f},
                      src[4]={720.0f,368.0f,864.0f,416.0f};
          render_quad_add(dst,src,pw,ph,0xffffffffu); }
        /* C — XP-bar track bg: src(64,432)-(264,472) → dst(ox+176,64,200,40). */
        { const float dst[4]={ox+176.0f,64.0f,200.0f,40.0f},
                      src[4]={64.0f,432.0f,264.0f,472.0f};
          render_quad_add(dst,src,pw,ph,0xffffffffu); }
        /* D — XP-bar fill (engine L83833-83847): width = (xp_cur-xp_start) /
         * (xp_end-xp_start) * 142, src(310,432)-(452,472) → dst(ox+214,64,
         * fill,40). xp_cur = _DAT_0438b91c which, with no XP animating, equals
         * the value the stage load snapped it to (bank[+0x2c3f4]); see banner. */
        if (bank) {
            float cur   = (float)(int32_t)bank[0xb0fd];                  /* +0x2c3f4 */
            float start = (float)(int32_t)bank[0xb0fe];                  /* +0x2c3f8 */
            float span  = (float)(int32_t)(bank[0xb0ff] - bank[0xb0fe]); /* +0x2c3fc */
            if (span < 1.0f) span = 1.0f;
            float fill = ((cur - start) / span) * 142.0f;
            const float dst[4]={ox+214.0f,64.0f,fill,40.0f},
                        src[4]={310.0f,432.0f,452.0f,472.0f};
            render_quad_add(dst,src,pw,ph,0xffffffffu);
        }
        /* E — XP-bar frame (over the fill): src(480,432)-(680,472) →
         * dst(ox+176,64,200,40). */
        { const float dst[4]={ox+176.0f,64.0f,200.0f,40.0f},
                      src[4]={480.0f,432.0f,680.0f,472.0f};
          render_quad_add(dst,src,pw,ph,0xffffffffu); }
        /* F — the 380×380 calendar board: src(0,0)-(380,380) → dst(ox,100,380,380). */
        { const float dst[4]={ox,100.0f,380.0f,380.0f},
                      src[4]={0.0f,0.0f,380.0f,380.0f};
          render_quad_add(dst,src,pw,ph,0xffffffffu); }
        render_quad_flush(d);                              /* L83866 */

        /* ── [5]/[6]: calendar markers (engine L83867-83923) ───────────── */
        int period_end = pause_period_end();
        if (period_end != 0 && bank) {
            /* [5] today marker: cell ((day+4)%7, (day+4)/7), 45px cols /
             * 48px rows, origin (24,132); x slides with ox, y does not.
             * src(0,384)-(64,448), 64×64. */
            int day = pause_day_index(bank);
            float tx = (float)(((day + 4) % 7) * 0x2d + 0x18) + ox;
            float ty = (float)(((day + 4) / 7) * 0x30 + 0x84);
            { const float dst[4]={tx,ty,64.0f,64.0f},
                          src[4]={0.0f,384.0f,64.0f,448.0f};
              render_quad_add(dst,src,pw,ph,0xffffffffu); }
            render_quad_flush(d);                          /* L83882 */

            int mode = (int32_t)bank[0xb759];              /* +0x2dd64 */
            if (mode != 3) {
                /* [6] period-end (payment-due) marker + two badge sprites
                 * over it (engine L83883-83923). */
                int pe_wk = period_end / 7;
                int col;
                if (mode == 2) { pe_wk += 1; col = 3; }
                else             col = 4;
                float px = (float)(col * 0x2d + 0x18) + ox;
                float py = (float)(pe_wk * 0x30 + 0x84) + ox; /* engine adds local_8 to y too (0 at rest) */
                /* H — period-end marker: src(0,448)-(64,512), 64×64. */
                { const float dst[4]={px,py,64.0f,64.0f},
                              src[4]={0.0f,448.0f,64.0f,512.0f};
                  render_quad_add(dst,src,pw,ph,0xffffffffu); }
                /* I — badge over it: src(720,48)-(880,136) → dst(px+32,py+32,160,88). */
                { const float dst[4]={px+32.0f,py+32.0f,160.0f,88.0f},
                              src[4]={720.0f,48.0f,880.0f,136.0f};
                  render_quad_add(dst,src,pw,ph,0xffffffffu); }
                /* J — sub-badge: src(864,368)-(992,424) → dst(px+56,py+56,128,56). */
                { const float dst[4]={px+56.0f,py+56.0f,128.0f,56.0f},
                              src[4]={864.0f,368.0f,992.0f,424.0f};
                  render_quad_add(dst,src,pw,ph,0xffffffffu); }
                render_quad_flush(d);                      /* L83923 */

                /* [7] quota number near the badge (icon=0, comma=1):
                 * FUN_00406a60(px+168-24, py+60, quota). */
                scene1_top_hud_draw_number(d, (px + 168.0f) - 24.0f, py + 60.0f,
                                           pause_weekly_quota(), 0,
                                           0xffffffffu, 1);
            }
        }

        /* [8] gold (icon=1 "pix", comma=1): FUN_00406a60(ox+256, 28, gold). */
        if (bank)
            scene1_top_hud_draw_number(d, ox + 256.0f, 28.0f,
                                       (int32_t)bank[3], 1, 0xffffffffu, 1);
        /* [9] merchant level badge (drawn as level+1): FUN_00481ec3(ox+192,64). */
        if (bank)
            scene1_merchant_hud_draw_level(d, ox + 192.0f, 64.0f,
                                           (int32_t)bank[0xb100], 0xffffffffu);
    }

    /* ── sub_anim>0 submenu dispatch (engine L83931-83952): the open submenu
     * renders over the (fading) option list. Save (type 3), Encyclopedia
     * (type 6), Options (type 2), Items (type 1) and Equip (type 5) are
     * ported.
     * PORT-DEBT(render-coupled, FUN_00480b65): the Status (type 0) page render —
     * its nav is ported, nothing is drawn for it (retail L92935 default arm). ── */
    if (g_pause_sub_anim > 0) {
        const int t = g_pause_entries[g_pause_sel];
        if (t == 3) {
            pause_save_picker_render(d);     /* FUN_004812e4 */
        } else if (t == 1) {
            /* engine L83946: FUN_0048196b → FUN_0046b00a(640 - sub_anim*64, 0).
             * The house path is just the display-menu grid sliding in from the
             * right (slide_x 640→0 as sub_anim 0→10).  Paused from a dungeon
             * floor it first draws the party panel FUN_004072f5 at y -128 and the
             * Use / Throw Away choice: item_win (400,240)-(640,304) at 240 x 51.2,
             * 56 apart from y 80, x slide + 16 half-alpha, the chosen one
             * (DAT_074b28a4 up, DAT_074b28ac) opaque at x 32; labels centred at
             * scale 14/13.  The result messages ride FUN_00469b3a. */
            const float ix = 640.0f - (float)(g_pause_sub_anim << 6);
            if (g_pause_saved_mode == 1 && mapcol_maptype() >= 1) {
                static const char *const k_opt[2] = { "Use", "Throw Away" };
                dungeon_hud_party_panel(d, ix, -128.0f, chara_equip_get_current_chara(), 0);
                const sprite_t *win = &g_sysassets.item_win_tga;   /* DAT_073d8748 */
                for (int i = 0; i < 2 && win->tex; i++) {
                    int a = 128;
                    float ox = spill32((long double)ix + 16.0f);
                    const float oy = spill32((long double)spill32((long double)(56 * i)) + 80.0f);
                    if (g_pause_save_overwrite != 0 && i == g_pause_items_opt) {
                        a = 255;
                        ox = 32.0f;
                    }
                    const uint32_t col = 0xffffffu | ((uint32_t)a << 24);
                    IDirect3DDevice8_SetTexture(d, 0, (IDirect3DBaseTexture8 *)win->tex);
                    {
                        const float dst[4] = { ox, oy, 240.0f, 51.2f };
                        const float src[4] = { 400.0f, 240.0f, 640.0f, 304.0f };
                        render_quad_add(dst, src, win->width, win->height, col);
                    }
                    render_quad_flush(d);
                    font_draw_text_centered(d, spill32((long double)ox + 120.0f),
                                            spill32((long double)oy + 12.0f), k_opt[i], col, 1.0769231f);
                }
            }
            display_menu_render(d, ix);
        } else if (t == 5) {
            pause_equip_render(d);           /* FUN_0048185d */
        } else if (t == 2) {
            /* engine L83941: FUN_0048150c — slide_x = sub_anim*64-640 (≤0,
             * slides in from the left, rests at 0), base_y 48, row + the
             * exit-save flag (phase==2 → the "Saving" overlay). */
            float slide_x = (float)(g_pause_sub_anim << 6) - 640.0f;
            if (slide_x > 0.0f) slide_x = 0.0f;
            settings_panel_render(d, &g_scene_pause_dungeonbord,
                                  &g_sysassets.savewindow_tga,
                                  slide_x, 48.0f, g_pause_options_row,
                                  g_pause_options_phase == 2);
        } else if (t == 6) {
            /* engine L83937: FUN_0049f8b8(640 - sub_anim*64, 0) — slides in
             * from the right, rests at (0,0).  Board = the pause scene's
             * pause.tga (loaded here; the title passes its own instance). */
            encyclopedia_render(d, 640.0f - (float)(g_pause_sub_anim << 6), 0.0f,
                                &g_scene_pause_pause);
        }
    }

    /* ── shared overlay tail (engine L83953-83955): the choice box, the hand
     * cursor, then the save/load dialog frame. All self-gate (no active box /
     * cursor hidden / no save dialog ⇒ no-ops in the resting pause), called
     * unconditionally to match the engine's draw program. */
    choice_box_draw(d);                  /* FUN_0043537e */
    title_save_dialog_cursor_render(d);  /* FUN_00435747 */
    title_save_dialog_render(d);         /* FUN_00435117 */
}

void scene_pause_reset(void)
{
    /* Win32: zero the sprite_t handles (matches the wall/floor/jutan
     * pattern; lost-device handling is deferred). */
    g_scene_pause_pause.tex = 0;
    g_scene_pause_pause.width = 0;
    g_scene_pause_pause.height = 0;
    g_scene_pause_bg_rete.tex = 0;
    g_scene_pause_bg_rete.width = 0;
    g_scene_pause_bg_rete.height = 0;
    g_scene_pause_result_bord01.tex = 0;
    g_scene_pause_result_bord01.width = 0;
    g_scene_pause_result_bord01.height = 0;
    g_scene_pause_dungeonbord.tex = 0;
    g_scene_pause_dungeonbord.width = 0;
    g_scene_pause_dungeonbord.height = 0;
    for (int i = 0; i < SCENE_PAUSE_SOUSA_COUNT; i++) {
        g_scene_pause_sousa[i].tex = 0;
        g_scene_pause_sousa[i].width = 0;
        g_scene_pause_sousa[i].height = 0;
    }
    for (int i = 0; i < SCENE_PAUSE_STATUS_COUNT; i++) {
        g_scene_pause_status[i].tex = 0;
        g_scene_pause_status[i].width = 0;
        g_scene_pause_status[i].height = 0;
    }
    scene_pause_state_clear();
}

#else  /* !_WIN32 — Linux test build */

void scene_pause_reset(void)
{
    scene_pause_state_clear();
}

#endif /* _WIN32 */
