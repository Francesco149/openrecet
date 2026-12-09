/*
 * customer_service.c — see customer_service.h.
 *
 * The cc08==4 in-shop customer-service / selling mode.  Transcribed from the
 * unpacked disassembly + docs/decompiled (the integer bookkeeping is faithful in
 * the decompile; the haggle FP lives in customer_haggle.c).  The TUTORIAL haggle
 * is the kind-2 machine FUN_004658ab (NOT the kind-4 FUN_00463cfb — see the RE
 * doc §3.5 correction); this file ports the entry (FUN_0045edaa) first.
 */

#include <stdio.h>            /* snprintf — the <I>/<Y> sale-line macro formats */
#include <math.h>             /* sqrt — the FUN_00460d52 sale-stat root term */

#include "customer_service.h"

#include <string.h>
#include "customer_haggle.h"
#include "stage_load_pulse.h"      /* FUN_004682d0 menu slide-out */
#include "scene1_overlay.h"       /* scene1_overlay_spawn (FUN_00414345) */
#include "x87.h"                /* spill32 — FUN_00465372 decision compare */
#include "rng.h"
#include "save_work.h"
#include "save_bank.h"
#include "scene_buy.h"        /* g_scene_buy_current_page == engine DAT_0730b56c */
#include "worker_load.h"      /* worker_load_spawn_d3e == FUN_00452d3e */
#include "tables_kyaku.h"     /* g_kyaku — the customer tuning fields */
#include "customer_dialogue.h" /* kyaku_dialogue_get — per-kyaku fN.txt lines (L1c) */
#include "dialogue_macros.h"  /* dlg_macro_set — the <I>/<Y> sale-line macros */
#include "tables_item.h"      /* g_item / tables_item_find_slot_by_id (FUN_004681f6) */
#include "customer_roster.h"  /* roster_* helpers (FUN_0045e55c/e80f/e6e0/ed12/e505/a68f/48439a) */
#include "scene1_intro_dialogue.h" /* FUN_0044ba2c — the story probe's scenes */
#include "customer_seller.h"  /* seller_select (FUN_00461792) */
#include "scene1_display_menu.h" /* display_menu_owned_count (FUN_00491b16) */
#include "tables_oder.h"      /* g_oder — the oder (item-request) pool (roster_pick_item) */
#include "tables_news.h"      /* g_news — the daily-news featured-item defs (DAT_056e0de0) */
#include "news_daily.h"       /* news_daily_update (FUN_00436623) + g_news_ticker_timer */
#include "tables_tuto.h"      /* g_tuto — the scripted-sell script (FUN_00461c00 consumer) */
#include "chara_equip.h"     /* chara_equip_item_stats (FUN_0048093f) */
#include "scene1_shop_display.h"  /* SHOP_DISPLAY_TIER_SELECTOR (0xb378) */
#include "scene1_camera.h"        /* scene1_camera_cs_counter_cam (cc08==4 counter cam) */
#include "scene.h"                /* g_scene_state (DAT_0438b1c0) — trend head gate */
#include "scene1_maplight.h"      /* scene1_current_stage_record (maptype) — trend gate */
#include "party.h"
#include "scene1_player_ctrl.h"   /* player_ctrl_cc08_enter_freeroam (b520 leave → cc08=1) */
#include "scene1_day_close.h"     /* day_close_begin (shop-full leave), FUN_0045e028 */
#include "scene1_walker_pass_init.h" /* g_scene1_walker_phase2_count (DAT_0438bfb4) */
#include "record_hit.h"          /* DAT_0438b1a0 g_s_easydisp */
#include "scene1_shop_walker.h"   /* in-shop browsing-customer NPCs (FUN_0046f8ba/892) */
#include "scene1_particles_tick.h" /* g_scene1_player_pos (DAT_056da1d8) — the leave hop-down reposition */
#include "choice_box.h"           /* the ESC "Cancelling tutorial?" prompt (FUN_0045e6a5) */
#include "fade.h"                 /* fade_phase1_start/_is_done/_phase_out_start (b520 dissolve) */
#include "title_save_dialog.h"    /* the shared menu hand-cursor (FUN_00435612/1a/693/710) */
#include "scene1_per_frame_open.h" /* Table-A projected alloc (FUN_004132c1) — the sale coin shower */
#include "audio.h"                /* audio_play_se_by_id (FUN_00499519) — sale SEs 0x14d/0x17b/0x156 */

/* ── per-frame input masks (the engine's DAT_073dddd0/d4/d6 button quad) ──────
 * The cc08==4 driver reads three masks: cur (DAT_073dddd0, this frame's raw
 * accumulated buttons), pressed (DAT_073dddd4, rose this frame: 0x10=Z/A,
 * 0x20=X/B, 0x0c=up/down, 0x40=details), held (DAT_073dddd6, held-with-repeat:
 * bits 1/2/4/8 = L/R/U/D for the digit editor).  Passed into the tick each frame
 * so the logic is host-testable with scripted inputs. */
static uint32_t s_in_cur;       /* DAT_073dddd0 */
static uint32_t s_in_pressed;   /* DAT_073dddd4 */
static uint32_t s_in_held;      /* DAT_073dddd6 */

/* ── save-bank byte offsets of the customer-service flags (rel. DAT_044e3798) ──
 * DAT_0450f400 = displays-suppressed (PC_SHOP_DISPLAY_SUPPRESS_BYTE_OFF 0x2bc68),
 * so the sell flags sit just after it. */
#define CS_F404_SELL_ACTIVE_BYTE_OFF 0x2bc6c   /* DAT_0450f404 — sell-active flag */
#define CS_F406_TUTORIAL_BYTE_OFF    0x2bc6e   /* DAT_0450f406 — forced/tutorial sale */
/* the b520-leave (customer-service exit) flag clears (offsets vs DAT_044e3798;
 * verified by objdump of FUN_00462403 @ 0x462ae0-0x462b0f). */
#define CS_F3FF_BYTE_OFF             0x2bc67   /* DAT_0450f3ff */
#define CS_F400_DISPLAY_SUPPRESS_OFF 0x2bc68   /* DAT_0450f400 — shop-display suppress */
#define CS_F402_BYTE_OFF             0x2bc6a   /* DAT_0450f402 */
#define CS_F405_BYTE_OFF             0x2bc6d   /* DAT_0450f405 */
/* DAT_0450f429 — item requests (oders) unlocked: gates FUN_00460fa7 and the
 * kind-0 queue head's rand&3 oder roll (0x4633c4). */
#define CS_REQUESTS_UNLOCKED_BYTE_OFF 0x2bc91

/* Sale-commit stats accumulator — bank DWORD at byte +0x2c3e0 (engine
 * FUN_00460d52 writes DAT_044e3798 + slot·0x2dfc8 + 0x2c3e0). */
#define CS_SALE_STAT_DWORD_OFF       (0x2c3e0 / 4)

/* The display grid is 15 rows × 20 cols (= 300 dwords) at SAVE_BANK_FIELD_DISPLAY_GRID. */
#define CS_DISPLAY_GRID_ROWS 15
#define CS_DISPLAY_GRID_COLS 20

/* ── the engine customer-service state block (DAT_0730aXXX / DAT_0730bXXX) ─────
 * Modeled as named module statics (house style).  The customer index b56c is the
 * shared engine global g_scene_buy_current_page (scene_buy.c), reused here. */

/* Customer queue — DAT_0730aca0[], stride 6 dwords/entry: {kyaku, item_slot,
 * kind, _, _, _}.  30 entries (span aca0..af78). */
#define CS_QUEUE_ENTRIES 30
#define CS_QUEUE_STRIDE  6
#define CS_ORDERS_OFF    0x2a5f8   /* work +0x2a5f8: 10 × 20-byte orders (FUN_004639f5) */
static int32_t s_queue[CS_QUEUE_ENTRIES * CS_QUEUE_STRIDE]; /* DAT_0730aca0 */
static int32_t s_queue_count;                               /* DAT_0730ac98 */
static int32_t s_queue_cur;                                 /* DAT_0730ac94 — the served entry */

/* Customer-roster permutation — DAT_0730b1a8[50], filled 0,1,2,…  (the
 * eligible-sort scratch; tutorial leaves it as the identity). */
#define CS_ROSTER_PERM_N 50
static int32_t s_roster_perm[CS_ROSTER_PERM_N];             /* DAT_0730b1a8 */

/* Eligible-customer list — DAT_06a5d450[50], terminated by a negative.  Tutorial:
 * {13, -2, -1, …}. */
#define CS_ELIGIBLE_N 50
static int32_t s_eligible[CS_ELIGIBLE_N];                   /* DAT_06a5d450 */

/* Per-candidate spread flag — the +0xc field of the engine's STRIDE-16
 * candidate record array {kyaku,flag,score,extra} at DAT_06a5d558 (Ghidra's
 * `(&DAT_06a5d564)[i*4]` = int-typed base ⇒ base + i·16; live-confirmed
 * 2026-07-10: d564[7] is 0x06a5d5d4, NOT 0x06a5d580).  The port keeps four
 * parallel [100] arrays — index-equivalent.  Set 1 by the roster scan for the
 * kyaku-13..17 3-way spread COPIES; read at serve time by the loyalty-level
 * latch (FUN_00460e50) to suppress the level-up flash on a copy slot.
 * Runtime BSS in retail (not save-persisted), re-zeroed by every scan. */
static int32_t s_cand_extra[100];                           /* DAT_06a5d564 (+0xc of d558) */
static int32_t s_cand_kyaku[100];                           /* DAT_06a5d558 */
static int32_t s_cand_flag[100];                            /* DAT_06a5d55c */
static int32_t s_cand_score[100];                           /* DAT_06a5d560 */

/* Item-pick array — DAT_0730b274[], stride 3 dwords/entry: {id, col, row}.
 * NB the master tick reuses [0].col/[0].row (DAT_0730b278/b27c) as the 2
 * per-customer arrival timers — same storage, temporally separate. */
#define CS_ITEMPICK_N 6
static int32_t s_item_pick[CS_ITEMPICK_N * 3];             /* DAT_0730b274 */

/* per-on-screen-customer active flags — DAT_06a5ea70[2] (the 2 dwords just
 * before the kyaku records at 0x6a5ea90). */
static int32_t s_cust_active[2];                           /* DAT_06a5ea70/74 */

/* ── the b5xx scalar state (the subset the entry + machine touch) ──────────── */
static int32_t s_b318;   /* DAT_0730b318 — queue head/scratch */
static int32_t s_b51c;   /* DAT_0730b51c — debug all-customers latch */
static int32_t s_b520;   /* DAT_0730b520 — leave/dissolve phase */
static int32_t s_b524;   /* DAT_0730b524 — idle/intro counter */
static int32_t s_b528;   /* DAT_0730b528 — queue advance scratch */
static int32_t s_b52c;   /* DAT_0730b52c — closing countdown */
static int32_t s_b530;   /* DAT_0730b530 — sold-pause counter */
static int32_t s_b534;   /* DAT_0730b534 — SELL sub-state */
static int32_t s_b538;   /* DAT_0730b538 — "too expensive" pushback latch */
static int32_t s_b53c;   /* DAT_0730b53c — short flash timer */
static int32_t s_b558;   /* DAT_0730b558 — greeting Z-gate */
static int32_t s_b564;   /* DAT_0730b564 — bubble-emit enable */
static int32_t s_b568;   /* DAT_0730b568 */
static int32_t s_b58c;   /* DAT_0730b58c — per-round input delay */
static int32_t s_b590;   /* DAT_0730b590 — patience */
static int32_t s_b594;   /* DAT_0730b594 */
static int32_t s_b598;   /* DAT_0730b598 */
static int32_t s_b59c;   /* DAT_0730b59c — reaction phase */
static int32_t s_b5a0;   /* DAT_0730b5a0 — arrival-anim counter */
static int32_t s_b5ac;   /* DAT_0730b5ac */
static int32_t s_b5a8;   /* DAT_0730b5a8 — transaction-type selector (-1 init) */
static int32_t s_b5b0;   /* DAT_0730b5b0 */
static int32_t s_b5b4;   /* DAT_0730b5b4 — leave/dissolve frame counter */
static int32_t s_b5b8;   /* DAT_0730b5b8 */
static int32_t s_b5bc;   /* DAT_0730b5bc */
static int32_t s_b5c0;   /* DAT_0730b5c0 */
static int32_t s_b5c4;   /* DAT_0730b5c4 */
static int32_t s_b5c8;   /* DAT_0730b5c8 — item-list scroll */
static int32_t s_b5cc;   /* DAT_0730b5cc — sub-menu open */
static int32_t s_b5d0;   /* DAT_0730b5d0 — pose state */
static int32_t s_cs_variant; /* DAT_0730b5e0 — last cs_pick_line variant (trace probe) */
static int32_t s_b5d4;   /* DAT_0730b5d4 — pose timer */
static int32_t s_b5d8;   /* DAT_0730b5d8 — resolved want-list line index (render) */
static int32_t s_b5dc;   /* DAT_0730b5dc — button-row count (render) */
static int32_t s_b5e4;   /* DAT_0730b5e4 — ESC "Cancelling tutorial?" skip-armed flag */
/* The cc08==4 ESC-skip choice box's b150 hold.  Retail's DAT_0438b150 is set by
 * the cancel-prompt choice_box_open and is NOT cleared by the "Yes" (b5e4→0);
 * it persists through the leave/dissolve → wrap-up → the first customer's cc08
 * re-entry, and is finally cleared by the live machine's FUN_00435612 when the
 * greeting advances to b534==2 (sell-greeting).  rec-20260622: b150 1→0 exactly
 * at the b534 1→2 edge (retail frames 15163→15164).  The port "split" b150 so
 * b5e4 alone closed PAUSE_OPEN at the Yes — this latch reproduces the full hold
 * so a raw-retail ESC-skip→first-customer recording replays past the skip. */
static int32_t s_skip_modal;

/* ── master-tick + scripted-machine scalar state (Chip 2) ─────────────────────
 * The subset of the DAT_0730bXXX block the master tick (FUN_00462403) + the
 * scripted-sell machine (FUN_00461c00) drive beyond Chip 1's entry set. */
static int32_t s_b540;   /* DAT_0730b540 — digit cursor / Yes-No toggle */
static int32_t s_b544;   /* DAT_0730b544 — per-state sub-frame timer (==1 first frame) */
static int32_t s_b548;   /* DAT_0730b548 — text-reveal budget (climbs 1 display-char/frame) */
static int32_t s_b54c;   /* DAT_0730b54c — per-line voice/file id [0] */
static int32_t s_b550;   /* DAT_0730b550 — per-line scratch [1] */
static int32_t s_b55c;   /* DAT_0730b55c — line-done / Z-advance gate */
static char        s_line_buf[0x100];   /* DAT_0730b31c — the active (pre-<C>) line text */
static char        s_line_tail[0x100];  /* DAT_0730b41c — the post-<C> continuation */
static const char *s_b270;              /* DAT_0730b270 — the active line pointer */
static int32_t s_b560;   /* DAT_0730b560 — price-digit cursor (FUN_0045ff11) */
static int32_t s_b570;   /* DAT_0730b570 — the active customer's CANDIDATE index
                          * (queue field +1) = the slot into the per-candidate
                          * closeness array DAT_045109a8 + the d564 spread flag.
                          * NOT an item slot (old misnomer): every serve-time
                          * closeness read/write indexes by it (FUN_0045e80f
                          * param_2, FUN_00460672 deltas, FUN_00460e50/f16). */
static int32_t s_b5a4;   /* DAT_0730b5a4 — offered-item handle (id = b5a4>>6) */
static int32_t s_b600;   /* DAT_0730b600 — script step phase (0 = first frame) */
static int32_t s_b604;   /* DAT_0730b604 — script program counter */
static int32_t s_b608;   /* DAT_0730b608 — script sub-state */
/* haggle working state (the FUN_00460161 binding; driven in Chip 2b). */
static int32_t s_b574;   /* DAT_0730b574 — customer's current offer */
static int32_t s_b57c;   /* DAT_0730b57c — working price (seeded = base) */
static int32_t s_b580;   /* DAT_0730b580 — haggle floor */
static int32_t s_b584;   /* DAT_0730b584 — haggle round (0 = first offer) */
static int32_t s_b588;   /* DAT_0730b588 — accept-test reference */
/* load-worker phase (DAT_0438b1cc): 2 = the cc08==4 asset-load worker (d3e) is
 * running ⇒ the master tick is inert until the load callback clears it. */
static int32_t s_b1cc;   /* DAT_0438b1cc */

/* {csloadpin:N} — trace-harness pin for the cc08==4 d3e asset-load bracket: hold
 * b1cc==2 for exactly N frames on BOTH targets (the Frida agent extends retail's
 * real worker-thread bracket to the same N) so the 目玉 sparkle — which fires
 * THROUGHOUT the b1cc==2 window (player_ctrl_display_sparkle_emit, %8-gated, NOT
 * gated on the load) — consumes the SAME rng count on both sides.  The engine
 * load is a CreateThread race with no min-duration gate (nowloading.c), so its
 * duration is non-deterministic run-to-run (port ~15-18f, retail ~7f); pinning
 * normalizes it for trace comparison, exactly like {phasepin}/{tutloadpin}.
 * 0 = unset (ship behaviour: clear on the async worker).  See RE §20. */
static int32_t s_csload_pin  = 0;   /* pinned bracket length (0 = unset) */
static int32_t s_csload_hold = 0;   /* frames elapsed in the current b1cc==2 bracket */

/* shared price scalars (DAT_005c6bXX). */
/* .data initial values (0x5c6bb0..0x5c6bcf): 1, -1, 1000, 1000, 1000, 5, -1, 1. */
static int32_t s_price_fileidx = 1;     /* DAT_005c6bb0 — active dialogue-file index */
static int32_t s_price_bb4 = -1;        /* DAT_005c6bb4 — committed/prev asking price (-1 = none) */
static int32_t s_price_ask = 1000;      /* DAT_005c6bb8 — player's asking price */
static int32_t s_price_runsum = 1000;   /* DAT_005c6bbc — running base-price sum / item base */
static int32_t s_price_base = 1000;     /* DAT_005c6bc0 — base/reference price (= runsum*count) */
static int32_t s_price_bc4 = 5;         /* DAT_005c6bc4 — item count (base = runsum*count) */
static int32_t s_price_bc8 = -1;        /* DAT_005c6bc8 — alt item handle (-1 = none) */
static int32_t s_price_cursor = 1;      /* DAT_005c6bcc — item-pick cursor */
/* DAT_005c6c34 — adventurer upgrade-hint slot (0..4, .data init -1), read by
 * FUN_00460b93 (cs_adventurer_equip_upgrade); written by the haggle render
 * FUN_0046602e (customer_service_want_panel_tick, quirk §154). */
static int32_t s_equip_hint_slot = -1;

/* customer-service-active global (DAT_0438b7b0) — set 1 on session init. */
static int32_t s_cs_active;      /* DAT_0438b7b0 */

/* ── roster-scan (FUN_0045edaa general branch) session globals ──────────
 * The daily-news featured-event the scan latches + the buysell-debug forced
 * customer.  All reset at scan entry (b5f8/b5e8) or default 0. */
static int32_t s_b5e8;   /* DAT_0730b5e8 — news featured-event active (also news-pair suppress in the sale-commit block) */
static int32_t s_b5f0;   /* DAT_0730b5f0 — featured news category / target id */
static uint32_t s_b5f4;  /* DAT_0730b5f4 — featured news attribute mask        */
static int32_t s_b5ec;   /* DAT_0730b5ec — featured item catalog slot (-1 = by cat/attr) */
static int32_t s_b5f8;   /* DAT_0730b5f8 — reset 0 at scan entry (unused elsewhere) */
static int32_t s_b5fc;   /* DAT_0730b5fc — buysell-debug "all customers eligible" (0) */
static int32_t s_news_target;   /* DAT_005c6bfc — featured news target_group */
static int32_t s_buysell_dbg;   /* DAT_073dddb8 — buysell-debug forced-kyaku enable (0) */
static int32_t s_buysell_kyaku; /* DAT_073dddbc — the forced kyaku id */
static int32_t s_buysell_kind;  /* DAT_073dddc0 — buysell-debug arm (0 buy/oder, 1 sell, else oder) */
/* kinds 2/3/4 text macros (0x46333e, FUN_0046094a) */
static char    s_ac70[16];      /* DAT_0730ac70 — "%d" of queue field 4 */
static char    s_ac80[20];      /* DAT_0730ac80 — "by tomorrow" / "in %d days" */
static int32_t s_b2fc;          /* DAT_0730b2fc — strlen(ac80) */
/* The prologue's customer_count (local_1c, 57456) — the normal-branch pass-1
 * admit cap; passed to cs_roster_scan since it's computed before the branch. */
static int32_t s_roster_customer_count;

/* Golden-replay harness flag (roster_golden_replay.c): when set,
 * customer_service_session_init skips the rng-NEUTRAL scene/worker tails
 * (NPC roster reset/build + the d3e load-worker spawn) that need live scene
 * state — so the scan's RNG-consuming body can be exercised headless at boot
 * on a captured arena.  Never set in the real game. */
static int32_t s_roster_replay;
void customer_service_set_roster_replay(int v) { s_roster_replay = v; }

/* ══ FUN_0045edaa general roster scan (all.c 57474-58212) ════════════════════
 * The customer eligibility / spawn scan: decides WHO walks in + WHAT they want
 * each shop-open when it's neither the scripted tutorial (f406) nor a
 * player-initiated sell (f404).  RNG-EXACT (draw count is deeply data-dependent
 * — the golden reference roster-golden-day1.json shows 134-176 draws/seed).
 *
 * Built on the M1/M2 pure helpers in customer_roster.c (weight e55c, band a68f,
 * shuffle e505, event e6e0, range-gate ed12, item-pick e80f, centroid 48439a).
 * Every Ghidra float subnormal in the decompile (2.8026e-45 etc.) is an INTEGER
 * bit-pattern (gotcha #2): 1.4013e-45=1, 2.8026e-45=2, 4.2039e-45=3, ...,
 * n*1.4013e-45=n; the band scores 3.50325e-44/5.60519e-44/7.70714e-44/1.4013e-43
 * = 25/40/55/100.  All ported as plain ints.
 *
 * RE: docs/findings/roster-scan-RE.md.  ★ VERIFIED 1:1 vs retail (2026-07-10):
 * the golden-replay gate (roster_golden_replay.c + the seed-capture hook)
 * confirmed count/eligible/queue/cand_score + final_seed BIT-EXACT over 6 seeds. */

/* Working-arena base VA (engine DAT_044e3798 = slot-0 working base).  The scan's
 * dozens of per-kyaku story-flag bytes DAT_0450f4xx are read/written by absolute
 * VA to keep the decompile cross-reference verbatim. */
#define RS_ARENA_BASE 0x044e3798u
/* Read a story-flag byte at engine VA `va` from the active working slot. */
static int rs_flag(const uint8_t *bank, uint32_t va) { return bank[va - RS_ARENA_BASE]; }
/* Write a story-flag byte. */
static void rs_flag_set(uint8_t *bank, uint32_t va, int v) { bank[va - RS_ARENA_BASE] = (uint8_t)v; }
/* A per-candidate closeness int16 (DAT_045109a8 low half of each dword). */
static int16_t *rs_close(uint8_t *bank, int kyaku)
{
    return (int16_t *)(bank + SAVE_BANK_FIELD_CLOSENESS * 4 + kyaku * 4);
}
/* The latched loyalty LEVEL 0..8 (DAT_045109aa — the HIGH half of the same
 * dword): the displayed customer rank, only raised by the serve-time latch
 * FUN_00460e50 when closeness/10 outgrows it. */
static int16_t *rs_close_hi(uint8_t *bank, int idx)
{
    return (int16_t *)(bank + SAVE_BANK_FIELD_CLOSENESS * 4 + idx * 4 + 2);
}

static void cs_load_eligible_portraits(const int32_t *eligible);  /* FUN_0046f8ba */

/* The general scan.  `bank` is the WRITABLE active working-slot base (the scan
 * mutates story flags f46d/f460 + closeness).  On return s_queue/s_queue_count/
 * s_eligible/s_roster_perm + the news globals are populated. */
static void cs_roster_scan(uint8_t *bank)
{
    const int32_t *bd = (const int32_t *)bank;

    /* Candidate records (DAT_06a5d558/55c/560/564, 100 records stride-16):
     * module statics — the idle shelf sales (FUN_00461068) read them back. */
    int32_t *cand_kyaku = s_cand_kyaku;   /* d558 */
    int32_t *cand_flag  = s_cand_flag;    /* d55c — 0/1/2 story classification */
    int32_t *cand_score = s_cand_score;   /* d560 */
    /* d564 = the module-static s_cand_extra (read back at serve time). */
    /* Parallel pool/index arrays (local_6a0 init -2, local_a88 init -1). */
    int32_t pool_kyaku[250];   /* local_6a0 */
    int32_t pool_cand [250];   /* local_a88 — candidate index of each pool entry */
    int32_t jitter    [100];   /* local_1b8 — score jitter + index scratch */

    /* Refresh the shop attribute centroid (DAT_0438b4b8/bc via FUN_0048439a) the
     * band classifier (roster_dist_band) reads.  Retail keeps it current on every
     * display change; the port hadn't wired it (PORT-DEBT A3), so the scan read a
     * stale (0,0) centroid → wrong bands → wrong candidate scores.  rng-neutral. */
    roster_compute_centroid(bank);

    s_b5f8 = 0;                /* DAT_0730b5f8 = 0 (57475) */
    s_b5e8 = 0;                /* DAT_0730b5e8 = 0 (57476) news event inactive */

    /* ── 1. News / featured-item block (only if not already latched) ── */
    if (bd[SAVE_BANK_FIELD_NEWS_LATCH] == 0) {
        for (int e = 0; e < SAVE_BANK_NEWS_LIST_COUNT; e++) {
            /* news list entry `e`: {target_id@-8, news_id@-4, trend_char@0}. */
            const int32_t *nl = bd + SAVE_BANK_FIELD_NEWS_LIST + e * SAVE_BANK_NEWS_LIST_STRIDE;
            int32_t news_id   = nl[-1];                 /* DAT_0450ad64 (pcVar11-4) */
            int8_t  trend     = (int8_t)((const uint8_t *)nl)[0]; /* trend char */
            int32_t target_id = nl[-2];                 /* DAT_0450ad60 (pcVar11-8) */
            if (news_id < 1)                            /* (57481) inactive slot */
                continue;
            if (trend != 0 && trend != 'd')             /* (57483) not a live trend */
                continue;
            /* found the first active news entry — resolve its def (g_news[news_id]). */
            const news_record_t *nd = &g_news.records[news_id];
            s_news_target = nd->target_group;           /* DAT_005c6bfc (de0+0xc) */
            s_b5f0        = nd->category;               /* DAT_0730b5f0 (de0+4)   */
            s_b5f4        = (uint32_t)nd->attr_mask;    /* DAT_0730b5f4 (de0+0)   */
            int32_t item  = nd->item_id;               /* de0+8 */
            s_b5ec        = target_id;
            if (target_id != -1 && trend == 'd' && target_id > 10)
                item = tables_item_find_slot_by_id(&g_item, target_id); /* FUN_004681f6 */
            else if (target_id != -1)
                item = target_id;                       /* iVar13 = target_id short-circuit */
            /* target_id == -1 → item stays = nd->item_id */
            s_b5ec = item;                              /* DAT_0730b5ec */

            /* score the display for how well it matches the featured item. */
            int32_t newscore = 0;                       /* local_c */
            for (int row = 0; row < SAVE_BANK_DISPLAY_GRID_ROWS; row++) {
                for (int col = 0; col < SAVE_BANK_DISPLAY_GRID_COLS; col++) {
                    int32_t cell = bd[SAVE_BANK_FIELD_DISPLAY_GRID
                                      + row * SAVE_BANK_DISPLAY_GRID_COLS + col];
                    if (cell == -1)
                        continue;
                    int slot = tables_item_find_slot_by_id(&g_item, cell >> 6);
                    int32_t s = 0;                       /* local_8 */
                    int32_t id = (slot >= 0) ? g_item.records[slot].item_id : 0;
                    if (id < 0x1451 || 0x14b3 < id) {    /* exclude the 5201..5299 range */
                        int match;
                        if (s_b5ec < 0) {
                            if (s_b5f4 == 0) {
                                match = (slot >= 0 && g_item.records[slot].category == s_b5f0);
                            } else {
                                match = (slot >= 0 &&
                                         (g_item.records[slot].attr_mask & s_b5f4) != 0);
                            }
                        } else {
                            match = (slot == s_b5ec);    /* by exact catalog slot */
                        }
                        if (match) {
                            s = 1;
                            if (row == 0) {              /* front-row counter cols → 3 */
                                static const int fc[7] = { 1, 2, 3, 4, 11, 12, 13 };
                                for (int f = 0; f < 7; f++)
                                    if (col == fc[f]) { s = 3; break; }
                            }
                        }
                    }
                    newscore += s;
                }
            }
            /* rng gate (57538): activate the news event iff the display scores high. */
            if ((int32_t)((rng_next15() & 7) + 8) < newscore) {
                s_b5e8 = 1;                              /* news event active */
                ((int32_t *)bank)[SAVE_BANK_FIELD_NEWS_LATCH] = 1; /* latch */
            }
            break;   /* only the first active news entry is processed */
        }
    }

    /* ── 2. init the candidate + pool scratch (57544-57562) ── */
    for (int i = 0; i < 250; i++) { pool_cand[i] = -1; pool_kyaku[i] = -2; }
    for (int i = 0; i < 100; i++) { cand_kyaku[i] = -1; cand_flag[i] = 0;
                                    cand_score[i] = 0; s_cand_extra[i] = 0; }

    /* ── 3. clamp per-customer closeness ≥ 0 (57563-57572) ── */
    for (int i = 0; i < 100; i++) {
        int16_t *c = rs_close(bank, i);
        if (*c < 0) *c = 0;
    }

    int32_t mode = bd[SAVE_BANK_FIELD_GAME_MODE];      /* DAT_045114fc (0xb759) */
    int32_t tod  = bd[SAVE_BANK_FIELD_CLOCK_TARGET];   /* DAT_0450fb88 time-of-day */
    int32_t rank = bd[SAVE_BANK_FIELD_SHOP_RANK];      /* DAT_0450fb98 */
    int32_t day  = bd[SAVE_BANK_FIELD_SHOP_DAY];       /* DAT_0450fb84 */

    /* ── 4. candidate build loop: kyaku 2..49 (57573-57824) ── */
    int qn = 0, en = 0, pooln = 0;   /* queue / eligible / pool counts (phase 7+) */
    int cn = 0;                                        /* local_10 — candidate cursor */
    for (int k = 2; k < 50; k++) {
        const kyaku_record_t *kr = &g_kyaku.records[k];
        if (!kr->active)                               /* DAT_06a63bdc == 0 → skip */
            continue;
        int band = roster_dist_band(kr->attr_y, kr->attr_x); /* FUN_0040a68f(attr_y, attr_x) */
        int bscore = 0;                                /* local_8 band score */
        int eligible_now = (band >= 0) &&
            (kr->activity_time_mask & (1u << (tod & 0x1f))) != 0;
        if (band >= 0) {
            switch (band) { case 1: bscore = 25; break; case 2: bscore = 40; break;
                            case 3: bscore = 55; break; case 4: bscore = 100; break;
                            default: bscore = 0; }
        }
        if (!eligible_now) {
            /* band<0 OR not active this time-of-day → flag-0 candidate(s) (57586). */
            cand_kyaku[cn] = k; cand_flag[cn] = 0;
            if (12 < k && k < 18) {                    /* kyaku 13..17 → 3 copies */
                cand_kyaku[cn + 1] = k; cand_flag[cn + 1] = 0;
                cn += 2;
                cand_kyaku[cn] = k; cand_flag[cn] = 0;
            }
            cn += 1;
            continue;
        }

        /* band>=0 AND active: default flag 2, then the story-flag classification. */
        cand_kyaku[cn] = k; cand_flag[cn] = 2;
        if (mode == 2) {
            /* ── SURVIVAL-mode unlock gates (mode 2 = Survival, IDA 7953 / 111821; all.c 57620-57671) ── */
            if (k == 2) {
                if (rs_flag(bank, 0x0450f4c0) == 0) cand_flag[cn] = 0;
                else cand_flag[cn] = 2;
            } else if (k == 3)  { cand_flag[cn] = rs_flag(bank, 0x0450f4c1) ? 2 : 0; }
            else if (k == 4)    { cand_flag[cn] = rs_flag(bank, 0x0450f4c2) ? 2 : 0; }
            else if (k == 5)    { cand_flag[cn] = rs_flag(bank, 0x0450f4c3) ? 2 : 0; }
            else if (k == 6)    { cand_flag[cn] = rs_flag(bank, 0x0450f4c4) ? 2 : 0; }
            else if (k == 7)    { cand_flag[cn] = rs_flag(bank, 0x0450f4c5) ? 2 : 0; }
            else if (k == 8)    { cand_flag[cn] = rs_flag(bank, 0x0450f4c6) ? 2 : 0; }
            else if (k == 9)    { cand_flag[cn] = rs_flag(bank, 0x0450f4c7) ? 2 : 0; }
            else if (k == 19)   { cand_flag[cn] = rs_flag(bank, 0x0450f4c8) ? 2 : 0; }
            else if (k == 20)   { cand_flag[cn] = rs_flag(bank, 0x0450f4c8) ? 2 : 0; }
            else if (k == 18 && rank > 0) {
                cand_flag[cn] = rs_flag(bank, 0x0450f4c9) ? 2 : 0;
            }
        } else {
            /* ── normal / NG+ / Endless unlock gates (all.c 57672-57786) — where the story probe runs ── */
            if (k == 2) {
                if (rs_flag(bank, 0x0450f41b) == 0) cand_flag[cn] = 0;
                if (rs_flag(bank, 0x0450f478) == 1 && rs_flag(bank, 0x0450f479) == 0)
                    cand_flag[cn] = 1;
            } else if (k == 3) { cand_flag[cn] = rs_flag(bank, 0x0450f425) ? 2 : 0; }
            else if (k == 19)  { cand_flag[cn] = rs_flag(bank, 0x0450f480) ? 2 : 0; }
            else if (k == 20)  { cand_flag[cn] = rs_flag(bank, 0x0450f481) ? 2 : 0; }
            else if (k == 6) {
                cand_flag[cn] = 0;
                if (rs_flag(bank, 0x0450f46c) != 0 && rs_flag(bank, 0x0450f46e) == 0 &&
                    roster_range_gate(bank) != 0) {           /* FUN_0045ed12 */
                    rs_flag_set(bank, 0x0450f46d, 1);
                    cand_flag[cn] = 1;
                }
                if (rs_flag(bank, 0x0450f46e) == 1) cand_flag[cn] = 2;
            } else if (k == 7) {
                cand_flag[cn] = 0;
                if (rs_flag(bank, 0x0450f45b) == 1) {
                    if (rs_flag(bank, 0x0450f45c) == 0) cand_flag[cn] = 1;
                    if (rs_flag(bank, 0x0450f45c) == 1) cand_flag[cn] = 2;
                }
            } else if (k == 8) {
                cand_flag[cn] = 0;
                if (rs_flag(bank, 0x0450f477) == 1 && rs_flag(bank, 0x0450f478) == 0)
                    cand_flag[cn] = 1;
                if (rs_flag(bank, 0x0450f47f) == 1 && rs_flag(bank, 0x0450f482) == 0)
                    cand_flag[cn] = 1;
                if (rs_flag(bank, 0x0450f482) == 1) cand_flag[cn] = 2;
            } else if (k == 9) {
                cand_flag[cn] = 0;
                if (rs_flag(bank, 0x0450f486) == 1) cand_flag[cn] = 1;
                if (rs_flag(bank, 0x0450f487) == 1) cand_flag[cn] = 2;
                if (rs_flag(bank, 0x0450f48b) == 1) {
                    if (rs_flag(bank, 0x0450f498) == 1) cand_flag[cn] = 2;
                    else cand_flag[cn] = 0;
                }
            } else if (k == 18) {
                cand_flag[cn] = (rs_flag(bank, 0x0450f483) == 1) ? 2 : 0;
            } else if (k == 5) {
                cand_flag[cn] = (rs_flag(bank, 0x0450f456) != 0) ? 2 : 0;
            } else if (k == 4) {
                cand_flag[cn] = 0;
                if (rank > 5 && rs_flag(bank, 0x0450f419) != 0)
                    rs_flag_set(bank, 0x0450f460, 1);
                if (rs_flag(bank, 0x0450f460) == 1) cand_flag[cn] = 1;
                if (rs_flag(bank, 0x0450f461) == 1) {
                    cand_flag[cn] = 0;
                    int ev = roster_event_state(bank);       /* FUN_0045e6e0 */
                    if (ev == 1) {
                        int f462 = (uint8_t)rs_flag(bank, 0x0450f462);
                        if ((day - f462) >= 2 && (rng_next15() & 3) == 0)
                            cand_flag[cn] = 1;
                    }
                    if (ev == 2 || ev == 3 || ev == 4) {
                        cand_flag[cn] = 1;
                        s_b568 = 1;                          /* DAT_0730b568 */
                    }
                }
                if (rs_flag(bank, 0x0450f463) == 1) cand_flag[cn] = 2;
            }
        }

        /* weight (57788) + the buysell-debug / f4a1 gate (57791-57818). */
        cand_score[cn] += roster_customer_weight(bank, kr) + bscore;   /* FUN_0045e55c */
        int keep;
        if (s_b5fc == 0) {
            keep = 1;                                    /* debug off → the OR short-circuits */
        } else {
            cand_score[cn] += 200;
            keep = (1 < k && k < 10);
        }
        int spread = 0;
        if (keep) {
            /* the f4a1 restricted-range gate (57794): skip kyaku 11..29 when set. */
            if (rs_flag(bank, 0x0450f4a1) == 1 && (11 <= k && k <= 29)) {
                /* condition false → drop to flag-0 below */
                keep = 0;
            } else {
                spread = 1;
            }
        }
        if (spread && (0xc < k && k < 0x12)) {           /* kyaku 13..17 → 3-way spread */
            /* copy this closeness to the two extra slots, weight -10/-20 (57797-57816). */
            *rs_close(bank, cn + 1) = *rs_close(bank, cn);
            *(rs_close(bank, cn + 1) + 2) = *rs_close(bank, cn);
            s_cand_extra[cn + 1] = 1;
            cand_kyaku[cn + 1] = k; cand_flag[cn + 1] = 2;
            cn += 1;
            cand_score[cn] += roster_customer_weight(bank, kr) - 10 + bscore;
            int j = cn + 1;
            s_cand_extra[j] = 1; cand_kyaku[j] = k; cand_flag[j] = 2;
            cn = j;
            cand_score[cn] += roster_customer_weight(bank, kr) - 0x14 + bscore;
            cn += 1;
            continue;
        }
        if (!spread) cand_flag[cn] = 0;                  /* (57818) */
        cn += 1;
    }

    /* ── 5. rng jitter #1: 100 draws (57825-57835) ── */
    for (int i = 0, base = 0x2d; i < 100; i++, base -= 5)
        jitter[i] = (int32_t)(rng_next15() % 3) + base;
    /* ── 6. shuffle jitter by candidate count + add to flagged scores (57836-57847) ── */
    if (cn > 0) {
        roster_shuffle(jitter, (uint32_t)cn);            /* cn draws */
        for (int i = 0; i < cn; i++)
            if (cand_flag[i] != 0)
                cand_score[i] += jitter[i];
    }

    /* ── 7. scheduled-appointment (予約) injection (57848-57879) ── */
    for (int e = 0; e < SAVE_BANK_SCHED_COUNT; e++) {
        const int32_t *sc = bd + SAVE_BANK_FIELD_SCHED_TABLE + e * SAVE_BANK_SCHED_STRIDE_DWORDS;
        if (sc[0] != 1 || sc[2] >= 1)                    /* active && timer<1 */
            continue;
        int16_t kyaku_s = *(const int16_t *)(sc + 3);    /* sched kyaku_short (+3) */
        int idx = kyaku_s;
        cand_flag[idx] = 0;
        int32_t kv = cand_kyaku[idx];
        s_queue[qn * CS_QUEUE_STRIDE + 0] = kv;          /* kyaku */
        s_queue[qn * CS_QUEUE_STRIDE + 1] = idx;         /* item_slot = candidate idx */
        s_queue[qn * CS_QUEUE_STRIDE + 2] = (sc[2] < 0) + 3; /* kind 3/4 */
        s_queue[qn * CS_QUEUE_STRIDE + 3] = sc[1];       /* field 3 */
        s_queue[qn * CS_QUEUE_STRIDE + 4] = sc[4];       /* field 4 */
        s_queue[qn * CS_QUEUE_STRIDE + 5] = sc[2];       /* field 5 = timer */
        qn++;
        en++;
        s_eligible[pooln] = kv;                          /* eligible[pool] = kv (en==pooln here) */
        pool_kyaku[pooln] = kv;
        pool_cand[pooln]  = e;                           /* sched entry idx */
        pooln++;
    }

    /* ── 8. rng rejection-sample: boost a random flagged candidate (57880-57895) ── */
    for (int tries = 0; ; ) {
        int nflagged = 0;
        for (int i = 0; i < 100; i++) if (cand_flag[i] > 0) nflagged++;
        if (nflagged == 0 || tries == 100) break;
        tries++;
        uint32_t r = (uint32_t)rng_next15() % 100;
        if (cand_flag[r] >= 1) { cand_score[r] += 100; break; }
    }

    /* ── 9. tier select (57896-57969) ── */
    int poolbase = pooln;                                /* local_20 */
    int admit_cap;                                       /* local_1c (news-event pick count) */
    /* customer_count from the prologue is in customer_service_session_init's
     * `customer_count`; re-derive the pass-1 admit cap the same way it survives:
     * normal branch keeps local_1c = that prologue count, news branch overwrites.
     * The prologue value is passed via the module-static below. */
    admit_cap = s_roster_customer_count;
    if (s_b5e8 == 0) {
        int i = 0;                                       /* candidate index */
        int elig_w = en;                                 /* eligible write cursor */
        for (i = 0; i < 100; i++) {
            int save_pool = pooln;
            int fl = cand_flag[i];
            if (fl > 0 && (0x36 < cand_score[i] || fl == 1)) {
                s_eligible[elig_w++] = cand_kyaku[i];
                en++;
            }
            if (fl == 2 && 0x4a < cand_score[i]) {
                pool_kyaku[pooln] = cand_kyaku[i];
                pooln++;
                pool_cand[save_pool] = i;
            }
        }
        if (en > 0x14) en = 0x14;
    } else {
        for (int i = 0; i < 100; i++) {
            int32_t kv = cand_kyaku[i];
            int add = 0;
            if (kv == s_news_target) add = 0x10;
            if ((kv == 2 || kv == 6 || kv == 4) && s_news_target == 0xe && cand_flag[i] == 2)
                add = 1;
            if ((kv == 0x13 || kv == 5) && s_news_target == 0x11 && cand_flag[i] == 2)
                add = 1;
            if (kv == 0xb && (rng_next15() & 3) == 0)
                add = 1;
            while (add-- > 0) {
                if (en < 0x14) s_eligible[en++] = cand_kyaku[i]; /* eligible+20 bound (57947) */
                if (pooln < 0x14) {
                    pool_kyaku[pooln] = cand_kyaku[i];
                    pool_cand[pooln]  = i;
                    pooln++;
                }
            }
        }
        admit_cap = (int)(rng_next15() & 1) + 8;
        if (en < admit_cap) admit_cap = en;
    }

    /* ── 10. shuffle eligible + terminate (57970-57986) ── */
    if (en > 1) roster_shuffle(s_eligible, (uint32_t)en);
    s_eligible[en] = -2;
    for (int i = 0; i < 100; i++) jitter[i] = poolbase + i;
    int pool_new = pooln - poolbase;
    if (pool_new > 1) roster_shuffle(jitter, (uint32_t)pool_new);

    /* ── 11. rng → extra-customer count (57987-58001) ── */
    uint32_t r = rng_next15();
    int extra = (int)(r & 1);
    if (pooln > 4) extra = (int)(r & 1) + (pooln - 4) / 2;
    if (rs_flag(bank, 0x0450f428) == 0) extra = 0;
    if (s_b5e8 != 0) extra = 0;
    if (pool_new < 0) pool_new = 0;                      /* local_8 = fVar15 clamp (57999) */
    int pool_total = pool_new;                           /* local_8 now = shuffled-pool span */

    /* ── 12. news-featured injection (57998-58083) — kind-2 customers ── */
    {
        int news_days;                                   /* local_c */
        int gate_days;
        if (mode == 3 || mode == 2) { gate_days = 1; news_days = 4; }
        else { news_days = 0x23 - day; gate_days = (1 < 0x23 - day); }
        int cond = gate_days && s_b5e8 == 0 &&
            ((((rng_next15() & 1) != 0) && s_b5fc == 0 && 5 < rank) ||
             rs_flag(bank, 0x0450f4a4) != 0);
        int repeat = 0;
        if (cond) {
            repeat = (rs_flag(bank, 0x0450f4a4) != 0) ? 2 : 1;
        }
        for (int rep = 0; rep < repeat; rep++) {
            if (pool_total == 0) break;
            for (int fi = 0; fi < pool_total; fi++) {
                int ji = jitter[fi];
                if (ji == -1) continue;
                if (!(pool_kyaku[ji] >= 0 && pool_kyaku[ji] != 0x12)) continue;
                /* skip if this candidate is already a scheduled appointment. */
                int dup = 0;
                for (int s = 0; s < SAVE_BANK_SCHED_COUNT; s++) {
                    const int32_t *sc = bd + SAVE_BANK_FIELD_SCHED_TABLE
                                        + s * SAVE_BANK_SCHED_STRIDE_DWORDS;
                    if (sc[0] == 1 && pool_cand[ji] == (int16_t)sc[3]) dup = 1;
                }
                if (dup) continue;
                int item_idx = pool_cand[ji];
                int32_t kv   = pool_kyaku[ji];
                s_queue[qn * CS_QUEUE_STRIDE + 0] = kv;          /* kyaku */
                s_queue[qn * CS_QUEUE_STRIDE + 1] = item_idx;    /* item_slot (candidate idx) */
                s_queue[qn * CS_QUEUE_STRIDE + 2] = 2;           /* kind = 2 */
                int16_t clo = *rs_close(bank, item_idx);
                int32_t fld4;
                if (clo < 0x96) {
                    if (clo < 100) {
                        if (0x31 < clo) fld4 = (int)(rng_next15() & 1) + 2;
                        else            fld4 = 2;         /* default (*piVar6 stays 2) */
                    } else {
                        fld4 = (int)(rng_next15() % 3) + 2;
                    }
                } else {
                    fld4 = (int)(rng_next15() & 3) + 2;
                }
                s_queue[qn * CS_QUEUE_STRIDE + 4] = fld4;
                int cnt = (int)(rng_next15() & 1) + 2;
                if (news_days < cnt) cnt = news_days;
                s_queue[qn * CS_QUEUE_STRIDE + 5] = cnt;
                int item = roster_pick_item(bank, &g_kyaku.records[kv], item_idx,
                                            &(roster_news_event_t){ s_b5e8, s_b5f0, s_b5f4 });
                s_queue[qn * CS_QUEUE_STRIDE + 3] = item;
                if (item != -1) { jitter[fi] = -1; qn++; }
                break;   /* one injection per repeat pass */
            }
        }
    }

    /* ── 13. queue fill pass 1: featured-pool (kind 0), cap admit_cap (58084-58111) ── */
    {
        int c1 = 0;
        for (int fi = 0; fi < pool_total; fi++) {
            int ji = jitter[fi];
            if (ji == -1) continue;
            if (admit_cap <= c1) break;
            int32_t kv = pool_kyaku[ji];
            if (kv == 0x12) continue;
            if (rs_flag(bank, 0x0450f4a3) != 0) break;
            if (kv < 0) continue;
            int item_idx = pool_cand[ji];
            jitter[fi] = -1;
            s_queue[qn * CS_QUEUE_STRIDE + 0] = kv;
            s_queue[qn * CS_QUEUE_STRIDE + 1] = item_idx;
            s_queue[qn * CS_QUEUE_STRIDE + 2] = 0;               /* kind 0 */
            qn++; c1++;
        }
    }

    /* ── 14. queue fill pass 2: "any item" (kyaku 0x12, kind 1) (58112-58136) ── */
    int filled = 0;                                      /* local_1c reused */
    for (int fi = 0; fi < pool_total; fi++) {
        int ji = jitter[fi];
        if (ji == -1 || pool_kyaku[ji] != 0x12) continue;
        int item_idx = pool_cand[ji];
        s_queue[qn * CS_QUEUE_STRIDE + 0] = 0x12;
        s_queue[qn * CS_QUEUE_STRIDE + 1] = item_idx;
        s_queue[qn * CS_QUEUE_STRIDE + 2] = 1;                   /* kind 1 */
        int item = roster_pick_item(bank, &g_kyaku.records[0x12], item_idx,
                                    &(roster_news_event_t){ s_b5e8, s_b5f0, s_b5f4 });
        s_queue[qn * CS_QUEUE_STRIDE + 3] = item;
        if (item != -1) { qn++; jitter[fi] = -1; filled++; }
    }

    /* ── 15. queue fill pass 3: remaining eligible pool (kind 1) (58137-58163) ── */
    for (int fi = 0; fi < pool_total; fi++) {
        if (extra <= filled) break;
        int ji = jitter[fi];
        if (ji == -1 || pool_kyaku[ji] < 0) continue;
        int item_idx = pool_cand[ji];
        int32_t kv   = pool_kyaku[ji];
        s_queue[qn * CS_QUEUE_STRIDE + 0] = kv;
        s_queue[qn * CS_QUEUE_STRIDE + 1] = item_idx;
        s_queue[qn * CS_QUEUE_STRIDE + 2] = 1;
        int item = roster_pick_item(bank, &g_kyaku.records[kv], item_idx,
                                    &(roster_news_event_t){ s_b5e8, s_b5f0, s_b5f4 });
        s_queue[qn * CS_QUEUE_STRIDE + 3] = item;
        if (item != -1) { qn++; jitter[fi] = -1; filled++; }
    }

    /* ── 16. finalize: count, perm, roster build, sched reset (58164-58211) ── */
    s_queue_count = qn;                                  /* DAT_0730ac98 */
    for (int i = 0; i < CS_ROSTER_PERM_N; i++) s_roster_perm[i] = i;
    if (qn > 1) roster_shuffle(s_roster_perm, (uint32_t)qn);
    /* (58175-58201 debug tile-draw FUN_005038ff/00451874 — no rng/state, stubbed.) */
    if (!s_roster_replay)
        cs_load_eligible_portraits(s_eligible);          /* FUN_0046f8ba (rng-neutral) */
    /* clear consumed scheduled appointments (58203-58211). */
    for (int e = 0; e < SAVE_BANK_SCHED_COUNT; e++) {
        int32_t *sc = (int32_t *)bank + SAVE_BANK_FIELD_SCHED_TABLE
                      + e * SAVE_BANK_SCHED_STRIDE_DWORDS;
        if (sc[0] == 1 && sc[2] < 1) sc[0] = 0;
    }
}

/* ── FUN_0046f8ba — build the in-shop browsing-customer roster + cap ──────────
 * For each eligible-list entry, matches the kyaku id against the DAT_005c7ce0
 * (char_id,key) sprite-type table and appends the matched table index to the
 * roster (DAT_073a7f30), setting DAT_005c7dd0 = the spawn cap.  The cc08==4
 * per-frame pump (scene1_customer_npc_pump, FUN_0047019f) then spawns + wanders
 * that many chibi customers across the shop floor.  Also resets the NPC array
 * + the spawn/frame counters (engine FUN_0046f892) so the new session starts
 * with all slots free.  No RNG (the pump consumes it). */
static void cs_load_eligible_portraits(const int32_t *eligible)
{
    scene1_customer_npc_reset();              /* FUN_0046f892 — free slots */
    scene1_customer_npc_roster_build(eligible); /* FUN_0046f8ba — cap + roster */
}

/* ── customer_service_session_init — FUN_0045edaa (TUTORIAL path) ───────────── */
void customer_service_session_init(void)
{
    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());

    /* Free the in-shop chibi-NPC slots for EVERY session-init path.  Retail resets
     * the NPC array (FUN_0046f892) at the HOUSE scene load (all.c:34885) + the cs
     * leave (60337) — both of which precede every cc08==4 entry — so the slots are
     * all-free (ACTIVE==-1) before any pump (FUN_0047019f) tick.  The port does NOT
     * port the house-load reset, and only the forced-sale path reset them (via
     * cs_load_eligible_portraits); the scripted-tutorial (sell_active) and the
     * general first-customer (roster-scan) paths left the
     * slots zero-init (ACTIVE==0, read as "active"), so the now-unconditional pump
     * ticked up to 30 GHOST slots → spurious LCG draws retail never makes.  Reset
     * here, before the per-session state, so all paths start with retail's free
     * slots + a zeroed spawn cadence (the forced-sale path resets again in
     * cs_load_eligible_portraits before building its roster — harmless). */
    if (!s_roster_replay)
        scene1_customer_npc_reset();    /* FUN_0046f892 effect (house-load + leave mirror) */

    /* ── shared prologue (all.c:57374-57413): zero the per-session state ── */
    s_b520 = 0;
    /* FUN_0047f1ce() — rebuild the unlocked-party-model list (DAT_0741bed8);
     *   0 in the tutorial (no party yet).  PORT-DEBT(cs-party-list): not modeled
     *   here (the pause-menu Status stub already treats DAT_0741bed8 as 0). */
    /* FUN_004681d3() — DAT_0734b96c = 0 (display-menu reset); inert pre-render. */
    s_b5b4 = 0;
    s_cs_active = 1;                 /* DAT_0438b7b0 = 1 */
    s_b5a8 = -1;                     /* DAT_0730b5a8 = -1 */
    s_b524 = 0;
    s_b528 = 0;
    s_b52c = 0;
    s_b530 = 0;
    s_b534 = 0;
    s_b53c = 0;
    s_b564 = 0;
    s_b544 = 0;                      /* 0x45ee1c */
    s_cust_active[0] = 0;            /* DAT_06a5ea70 */
    s_cust_active[1] = 0;            /* DAT_06a5ea74 */
    s_b558 = 0;
    s_b5ac = 0;
    s_b568 = 0;
    s_b58c = 0;
    s_b590 = 0;
    s_b594 = 0;
    s_b598 = 0;
    s_b59c = 0;
    s_b5a0 = 0;
    s_price_cursor = 1;              /* DAT_005c6bcc = 1 */
    s_b5c8 = 0;
    s_b5cc = 0;
    s_b5d0 = 0;
    s_b5d4 = 0;
    s_item_pick[1] = 0;             /* DAT_0730b278 = 0 (item-pick[0].col / timer0) */
    s_item_pick[2] = 0;             /* DAT_0730b27c = 0 (item-pick[0].row / timer1) */
    s_b5b0 = 0;
    s_b5b8 = 0;
    s_b5bc = 0;
    s_b5c0 = 0;
    s_b5c4 = 0;

    /* queue init (all.c:57415-57422): 30 entries, {kyaku=-1, item_slot=entry, [2]=-1}. */
    for (int e = 0; e < CS_QUEUE_ENTRIES; e++) {
        s_queue[e * CS_QUEUE_STRIDE + 0] = -1;   /* kyaku */
        s_queue[e * CS_QUEUE_STRIDE + 1] = e;    /* item_slot (default = entry idx) */
        s_queue[e * CS_QUEUE_STRIDE + 2] = -1;   /* kind */
    }
    s_b318 = 0;

    /* item-pick[1..5] init (all.c:57424-57430): stride 3, all -1. */
    for (int i = 1; i < CS_ITEMPICK_N; i++) {
        s_item_pick[i * 3 + 0] = -1;
        s_item_pick[i * 3 + 1] = -1;
        s_item_pick[i * 3 + 2] = -1;
    }

    /* count items on display (all.c:57431-57444): the 15×20 display grid. */
    int displayed = 0;
    if (bank != NULL) {
        const int32_t *grid =
            (const int32_t *)(bank) + SAVE_BANK_FIELD_DISPLAY_GRID;
        for (int i = 0; i < CS_DISPLAY_GRID_ROWS * CS_DISPLAY_GRID_COLS; i++)
            if (grid[i] != -1)
                displayed++;
    }
    /* shop-tier bonus (all.c:57445-57454). */
    int tier = (bank != NULL)
             ? (int)((const int32_t *)bank)[SHOP_DISPLAY_TIER_SELECTOR] : 0;
    if (tier == 1) displayed += 3;
    if (tier == 2) displayed += 4;
    if (tier == 3) displayed += 5;

    /* customer-count RNG draw (all.c:57455-57461) — ONE LCG draw, BEFORE the
     * path branch, so it is consumed on EVERY path (load-bearing for RNG parity).
     * The resulting count is unused on the tutorial path (the forced sale queues
     * exactly one customer), but the draw must still happen. */
    uint32_t r = rng_next15();
    int customer_count = (int)(r & 1u) + 1 + displayed / 4;
    {
        /* 0x45ef44: fild; fstp m32; fld m32; fmul DAT_005c6bd0[tier]; __ftol —
         * the count scales by the shop tier (1.0, 6/7, 2/3, 3/7; retail indexes
         * unchecked).  Missing until rd probe venders-limit (tier 1, f2793). */
        static const union { uint32_t u; float f; } k_tier_mult[4] = {
            { 0x3f800000u }, { 0x3f5b6db7u }, { 0x3f2aaaabu }, { 0x3edb6db7u },
        };
        if (tier >= 0 && tier < 4)
            customer_count = x87_ftol((long double)spill32((long double)customer_count)
                                      * k_tier_mult[tier].f);
    }
    if (customer_count > 5)
        customer_count = 5;
    s_roster_customer_count = customer_count;   /* → cs_roster_scan pass-1 admit cap */

    int tutorial = (bank != NULL) && bank[CS_F406_TUTORIAL_BYTE_OFF] != 0;
    int sell_active = (bank != NULL) && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;

    s_b51c = 0;

    /* eligible-list init (all.c:57464-57468): 50 entries = -1. */
    for (int i = 0; i < CS_ELIGIBLE_N; i++)
        s_eligible[i] = -1;

    /* (all.c:57469-57471) if tutorial AND sell-active: clear sell-active. */
    if (tutorial && sell_active)
        sell_active = 0;   /* engine clears the bank byte; mirrored below conceptually */

    if (!sell_active) {
        if (!tutorial) {
            /* ── THE GENERAL ROSTER SCAN (all.c:57474-58212) ──────────────────
             * VERIFIED 1:1 vs retail (2026-07-10): the golden-replay gate
             * (roster_golden_replay.c + the seed-capture Frida hook) confirmed
             * count/eligible/queue/cand_score AND final_seed (the whole RNG
             * consumption) BIT-EXACT across 6 day-2 seeds.  Finding
             * roster-scan-RE.md §M3-GATE. */
            uint8_t *wbank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
            if (wbank != NULL) {
                if (s_buysell_dbg == 0) {
                    cs_roster_scan(wbank);
                } else {
                    /* buysell-debug forced kyaku (58213-58216) — never in ship. */
                    s_queue_count += 1;                 /* DAT_0730ac98++ */
                    s_queue[0 * CS_QUEUE_STRIDE + 0] = s_buysell_kyaku; /* DAT_0730aca0 */
                }
            }
        } else {
            /* ── TUTORIAL forced sale (all.c:58218-58231): one customer = kyaku 13 ── */
            s_queue_count += 1;                 /* DAT_0730ac98++ */
            s_queue[0 * CS_QUEUE_STRIDE + 1] = 0;   /* queue[0].item_slot = 0 */
            s_queue[0 * CS_QUEUE_STRIDE + 0] = 0xd; /* queue[0].kyaku = 13 (Woman) */
            s_queue[0 * CS_QUEUE_STRIDE + 2] = 0;   /* queue[0].kind = 0 */
            for (int i = 0; i < CS_ROSTER_PERM_N; i++)  /* b1a8[i] = i */
                s_roster_perm[i] = i;
            s_eligible[0] = 0xd;                /* DAT_06a5d450 = 13 */
            s_eligible[1] = -2;                 /* DAT_06a5d454 = -2 (terminator) */
            cs_load_eligible_portraits(s_eligible);  /* FUN_0046f8ba */
        }
    } else {
        /* ── SELL-ACTIVE / scripted-sell path (all.c:58234-58248) ──────────────
         * The player-initiated sell (Z at the counter sets f404) — and the
         * customer-service TUTORIAL runs here too (it's a SCRIPTED sell driven by
         * FUN_00461c00 reading g_tuto, NOT the live kind-machine FUN_004658ab —
         * RE doc §3.7).  Latches b51c=1 (the master tick's b534==1 arm then
         * dispatches the scripted machine every frame), and seeds a 3-deep queue
         * of placeholder customers (kyaku=1, kind=0).  The on-screen customer +
         * the haggle tuning come from the script + the offered item, not kyaku 1
         * (matches the BIT-EXACT capture: b56c=1, b5a8=2). */
        s_b51c = 1;                          /* DAT_0730b51c = 1 */
        for (int e = 0; e < 3; e++) {        /* aca0..ace8 = queue[0..2] */
            s_queue[e * CS_QUEUE_STRIDE + 0] = 1;   /* kyaku = 1 */
            s_queue[e * CS_QUEUE_STRIDE + 2] = 0;   /* kind  = 0 (item_slot left = e) */
        }
        s_queue_count = 3;                   /* DAT_0730ac98 = 3 */
        for (int i = 0; i < CS_ROSTER_PERM_N; i++)  /* b1a8[i] = i */
            s_roster_perm[i] = i;
    }

    /* FUN_00452d3e(0) (all.c:58250): spawn the customer-service asset-load worker
     * (DAT_0438b1cc = 2 = "loading" — the master tick is inert until it clears). */
    if (!s_roster_replay) {
        s_b1cc = 2;
        s_csload_hold = 0;                   /* {csloadpin} bracket start */
        worker_load_spawn_d3e(0);
    }
}

/* Load-worker completion (DAT_0438b1cc 2 → 1): the cc08==4 asset-load worker's
 * callback calls this when the customer-service assets finish loading.  The
 * engine's d3e worker BODY (LAB_00452ae8/b13) writes DAT_0438b1cc = 1 — NOT 0 —
 * which is the state BOTH the master tick (runs while != 2) AND the render
 * (FUN_0046602e draws while == 1) read.  The wiring (scene1_player_ctrl) calls
 * this once the d3e worker is no longer pending; host tests call it directly. */
void customer_service_notify_loaded(void) { s_b1cc = 1; }

/* Trace-harness `{csloadpin:N}`: pin the cc08==4 d3e load bracket to N frames
 * (N <= 0 clears the pin → ship behaviour).  Set once at segtrace load (main.c);
 * harness-only, never written by game logic. */
void customer_service_set_load_pin(int n) { s_csload_pin = (n > 0) ? n : 0; }

/* Advance the {csloadpin} bracket counter — called once per cc08==4 frame by the
 * load-gate bridge while b1cc==2.  Returns whether the pinned minimum has elapsed
 * (always 1 when no pin is set, so the gate then clears purely on the async
 * worker, exactly as shipped).  The async-done check is ANDed by the caller, and
 * N is chosen > the port's worst-case async load, so the bracket clears at frame
 * N with the d3e assets already in (the sparkle reads the SAVE grid, not the d3e
 * assets, so its rng is deterministic regardless of asset readiness). */
int customer_service_load_pin_elapsed(void)
{
    if (s_csload_pin <= 0) return 1;
    if (s_csload_hold < s_csload_pin) s_csload_hold++;
    return s_csload_hold >= s_csload_pin;
}

/* Whether a {csloadpin} is in effect.  When set, the cc08==4 load-release bridge
 * (scene1_player_ctrl) force-completes the racy d3e worker at the pinned frame so
 * the load duration is deterministic; unpinned it stays purely async. */
int customer_service_load_pin_active(void) { return s_csload_pin > 0; }

/* ── accessors ─────────────────────────────────────────────────────────────── */
int32_t customer_service_b534(void)        { return s_b534; }
int32_t customer_service_player_ask(void)  { return s_price_ask; }
int32_t customer_service_offer(void)       { return s_b574; }
int32_t customer_service_base_price(void)  { return s_price_base; }
int32_t customer_service_b5a8(void)        { return s_b5a8; }
int32_t customer_service_b56c(void)        { return g_scene_buy_current_page; }
/* DAT_0450f404[slot] — the SELL-ACTIVE flag (1 = a player-initiated sell at the
 * counter; 0 = the autonomous first customer / no sell).  FUN_0048a833 forces
 * its branch selector local_c != 0 on f404 != 0 (by-address 0x48a98b), which
 * selects the at-counter companion arm (co_at_counter_tick); the first customer
 * is f404 == 0 ⇒ the engine runs the free-roam spring-follow (FUN_0048a4d1)
 * instead — see scene1_companion_ctrl_tick. */
int32_t customer_service_f404(void)
{
    const uint8_t *bank =
        (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    return (bank != NULL) && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;
}
int32_t customer_service_arrival_anim(void){ return s_b5a0; }
int32_t customer_service_round(void)       { return s_b584; }
int32_t customer_service_b318(void)        { return s_b318; }
int32_t customer_service_b5d0(void) { return s_b5d0; }
int32_t customer_service_pick_va(uint32_t va)   /* the b5a8 == 4 pick state (state_va rows) */
{
    if (va >= 0x730b274u && va < 0x730b274u + 4u * 3u * CS_ITEMPICK_N) return s_item_pick[(va - 0x730b274u) / 4u];
    switch (va) {
    case 0x5c6bccu: return s_price_cursor;
    case 0x5c6bc8u: return s_price_bc8;
    case 0x730b5c8u: return s_b5c8;
    case 0x730b5ccu: return s_b5cc;
    case 0x730b5dcu: return s_b5dc;
    default: return 0;
    }
}
int32_t customer_service_b5d4(void) { return s_b5d4; }
int32_t customer_service_b5d8(void)        { return s_b5d8; }
int32_t customer_service_b548(void)        { return s_b548; }
int32_t customer_service_b55c(void)        { return s_b55c; }
int32_t customer_service_ea70(void)        { return s_cust_active[0]; }
int32_t customer_service_b528(void)        { return s_b528; }
int32_t customer_service_variant(void)     { return s_cs_variant; }
int32_t customer_service_b520(void)        { return s_b520; }
int32_t customer_service_b524(void)        { return s_b524; }
int32_t customer_service_b544(void)        { return s_b544; }
int32_t customer_service_b590(void)        { return s_b590; }
int32_t customer_service_b1cc(void)        { return s_b1cc; }

/* The cc08==4 d3e asset-load overlay gate (engine DAT_06a49960 = "gate2", raised
 * by FUN_00452d3e alongside b1cc=2 and cleared by the worker reap FUN_00452917).
 * Retail keeps loading_active up THROUGH this load (LOADING_END/HOUSE_FREEROAM
 * fire when it completes, ~off23), so the load-anchored {rngseed} pins land at
 * the same entry-relative offset as the port (RE §21.9).  The port modelled the
 * d3e load (b1cc=2) but never raised the overlay ⇒ its LOADING_END fired at off0
 * (1-frame reload only) and the pins skewed.  b1cc==2 mirrors gate2's lifetime
 * (set at the d3e spawn, cleared when the load — csloadpin-held — completes). */
int customer_service_d3e_loading(void)     { return s_b1cc == 2; }

/* Frame-start snapshot of the d3e-load gate, set by the cc08==4 arm
 * (scene1_player_ctrl_tick) BEFORE its inline notify_loaded clears b1cc, so a
 * consumer that runs LATER in the frame (the companion ctrl in scene1_sim) gates
 * on the load state as it was at frame start — exactly like the master tick's
 * b1cc_pre.  Keeps the companion idle for the WHOLE load incl. the release frame
 * ⇒ its arrival starts the frame AFTER the load clears, matching retail (RE
 * §21.10); without it the companion sees the already-cleared b1cc and arrives 1f
 * early. */
static int s_cs_load_at_frame_start;
void customer_service_note_frame_load(int loading) { s_cs_load_at_frame_start = loading; }
int  customer_service_load_at_frame_start(void)    { return s_cs_load_at_frame_start; }

int32_t customer_service_active(void)      { return s_cs_active; }
int32_t customer_service_b51c(void)        { return s_b51c; }
int32_t customer_service_b608(void)        { return s_b608; }
int32_t customer_service_b604(void)        { return s_b604; }   /* the script PC (g_tuto index) */
int32_t customer_service_b600(void)        { return s_b600; }
int32_t customer_service_fileidx(void)     { return s_price_fileidx; }
/* The BARGAIN price-confirm choice is open — retail sets DAT_0438b150 (the
 * shared modal-cursor flag, → the PAUSE_OPEN anchor) here via choice_box_open;
 * the port split b150 so the haggle never set the flag the anchor reads.  This
 * lets the anchor OR it in so PAUSE_OPEN fires at the BARGAIN like retail
 * (RE §9.6/§11) — the prerequisite for replaying any haggle trace on the port.
 * TWO machines reach the same cs_input_poll (FUN_004622d9) Yes/No state:
 *   • the SCRIPTED tutorial machine (b51c!=0) at b608==4, and
 *   • the LIVE first-customer machine (b51c==0) at b534==0xf (the haggle
 *     decision; FUN_004658ab's poll).  Retail opens the SAME b150 choice box
 *     for both, so rounds 4-5 of the recording (the live practice sale with
 *     Tear) only fire PAUSE_OPEN once the live decision is included here. */
int32_t customer_service_bargain_active(void)
{
    return (s_b51c != 0 && s_b608  == 4)        /* scripted price-confirm   */
        || (s_b51c == 0 && s_b534  == 0xf);     /* live haggle decision     */
}
void    customer_service_set_script_file(int32_t idx) { s_price_fileidx = idx; }
int32_t customer_service_b5e4(void)        { return s_b5e4; }
/* The cc08==4 ESC-skip choice box's b150 hold (see s_skip_modal).  → PAUSE_OPEN
 * at the cancel-prompt arm, held through the leave/wrap-up/first-customer
 * arrival, → PAUSE_CLOSE at the live greeting b534==2 (retail's b150). */
int32_t customer_service_skip_modal_active(void) { return s_skip_modal; }

/* ── FUN_0045e6a5 — the cc08==4 ESC "Cancelling tutorial?" skip gate ──────────
 * Called from the in-game ESC dispatch (esc_dispatch.c) when cc08==4.  During
 * the SCRIPTED haggle tutorial (b51c==1) — and only when not already leaving
 * (b520==0) or armed (b5e4==0) — open the "Cancelling tutorial. Are you sure?"
 * choice box and latch b5e4=1; the master tick's b5e4 poll then drives Yes→leave
 * / No→resume.  This is a SEPARATE mechanism from the prologue/guild skip_event
 * (which is the b1c8-dialogue "Do you want to skip this event?" path); the live
 * customer machine (b51c==0) is NOT skippable, matching retail.  Returns 1 if it
 * armed the prompt (ESC consumed), 0 to fall through to the pause menu. */
int customer_service_esc_skip_arm(void)
{
    if (s_b520 == 0 && s_b51c == 1 && s_b5e4 == 0) {
        s_b5e4 = 1;
        s_skip_modal = 1;   /* DAT_0438b150 = 1 (choice_box_open); held past Yes */
        choice_box_open("Cancelling tutorial. Are you sure?", /*mode=*/1, /*sel=*/0);
        return 1;
    }
    return 0;
}

/* Once-per-frame render-state snapshot (FUN_0046602e + FUN_00466b7b inputs). */
void customer_service_get_render_state(struct cs_render_state *o)
{
    if (!o) return;
    o->b1cc = s_b1cc;          o->cs_active = s_cs_active;
    o->b52c = s_b52c;          o->b530 = s_b530;       o->b53c = s_b53c;
    o->b540 = s_b540;          o->b548 = s_b548;       o->b55c = s_b55c;
    o->b558 = s_b558;
    o->b54c = s_b54c;          o->b550 = s_b550;       o->b56c = g_scene_buy_current_page;
    o->b560 = s_b560;          o->b564 = s_b564;
    o->b58c = s_b58c;          o->b590 = s_b590;       o->b598 = s_b598;
    o->b59c = s_b59c;
    o->b5a0 = s_b5a0;          o->b5a4 = s_b5a4;       o->b5a8 = s_b5a8;
    o->b5b4 = s_b5b4;          o->b5bc = s_b5bc;       o->b5c0 = s_b5c0;
    o->b5c8 = s_b5c8;
    o->b5d0 = s_b5d0;          o->b5d4 = s_b5d4;       o->b5d8 = s_b5d8;
    o->b5dc = s_b5dc;          o->b51c = s_b51c;
    {   /* slot-1 name plate: *(int *)(&DAT_06a5ea90 + b56c*0x2c670) = the active
         * kyaku record's name_index (the first field of the engine record). */
        int ni = g_scene_buy_current_page;            /* b56c */
        o->cust_name_index = (ni >= 0 && ni < KYAKU_COUNT)
                           ? g_kyaku.records[ni].name_index : 0;
    }
    o->cust_active[0] = s_cust_active[0];
    o->cust_active[1] = s_cust_active[1];
    o->pose_timer[0]  = s_item_pick[1];  /* DAT_0730b278 */
    o->pose_timer[1]  = s_item_pick[2];  /* DAT_0730b27c */
    for (int i = 0; i < CS_ITEMPICK_N * 3; i++) o->item_pick[i] = s_item_pick[i];
    o->price_ask = s_price_ask;          o->price_base = s_price_base;
    o->price_count = s_price_bc4;        o->price_fileidx = s_price_fileidx;
    o->price_bc8 = s_price_bc8;          o->price_cursor = s_price_cursor;
    o->line = s_b270;
}

int32_t customer_service_queue_kyaku(int entry)
{
    if (entry < 0 || entry >= CS_QUEUE_ENTRIES) return -1;
    return s_queue[entry * CS_QUEUE_STRIDE + 0];
}
int32_t customer_service_queue_item_slot(int entry)
{
    if (entry < 0 || entry >= CS_QUEUE_ENTRIES) return -1;
    return s_queue[entry * CS_QUEUE_STRIDE + 1];
}
int32_t customer_service_queue_kind(int entry)
{
    if (entry < 0 || entry >= CS_QUEUE_ENTRIES) return -1;
    return s_queue[entry * CS_QUEUE_STRIDE + 2];
}
int32_t customer_service_queue_count(void)  { return s_queue_count; }
int32_t customer_service_eligible(int i)
{
    if (i < 0 || i >= CS_ELIGIBLE_N) return -1;
    return s_eligible[i];
}

/* ── Request category table (DAT_005c6f04 — 8 customers × 20 categories) ────── */
static const int32_t s_cust_req_cats[8][20] = {
    { 1, 9, 11, 12, 14, 13, 15, 16, 18, 17, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0 },
    { 2, 9, 11, 13, 15, 18, 21, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 3, 9, 10, 13, 15, 19, 18, 21, 17, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 4, 9, 11, 13, 15, 19, 18, 17, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 5, 9, 10, 13, 15, 18, 21, 17, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 6, 9, 11, 12, 14, 13, 15, 16, 19, 18, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0 },
    { 7, 9, 10, 11, 15, 18, 21, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 84, 9, 11, 12, 15, 16, 19, 18, 22, 20, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
};

/* ── FUN_0049ed12 — item category family distinctness ──────────────────────── */
static int cs_categories_distinct(int cat1, int cat2)
{
    if (cat1 == cat2) return 0;
    if ((cat1 == 13 || cat1 == 14) && (cat2 == 13 || cat2 == 14)) return 0;
    if ((cat1 >= 9 && cat1 <= 12) && (cat2 >= 9 && cat2 <= 12)) return 0;
    if ((cat1 == 15 || cat1 == 16) && (cat2 == 15 || cat2 == 16)) return 0;
    return 1;
}

/* ── FUN_00468d6b — customer request category match ────────────────────────── */
static int cs_check_customer_request_category(int item_handle, int cust_idx)
{
    if (cust_idx < 0 || cust_idx >= 8) return 0;
    int slot = tables_item_find_slot_by_id(&g_item, item_handle >> 6);
    if (slot < 0) return 0;
    if ((g_item.records[slot].aud_mask & (1u << cust_idx)) == 0) return 0;
    int32_t cat = g_item.records[slot].equip_class;   /* record +0x2c (FUN_00468d6b) */
    for (int i = 0; i < 20; i++) {
        int32_t req_cat = s_cust_req_cats[cust_idx][i];
        if (req_cat == -1) return 0;
        if (cat == req_cat) return 1;
    }
    return 0;
}

/* ── FUN_00468ddc — can adventurer `cust_idx` (0..7, -1 = none) wear
 * `item_handle` in equip slot `slot_idx` (-1 = any) next to its other four
 * slots (work +0x2ceb4 + 0x6c·idx)?  Used by the request-slot checks here and by
 * the item window's row tint (FUN_0046b00a). ──────────────────────────────── */
int item_equip_check(int cust_idx, int slot_idx, int item_handle)
{
    if (cust_idx == -1 || item_handle < 0) return 1;

    int slot = tables_item_find_slot_by_id(&g_item, item_handle >> 6);
    if (slot < 0) return 1;   /* not in the item DB (0x468e1a) */
    /* `shl` takes the count mod 32 and the mask is 8 bits wide: an ordinary
     * customer (b56c − 2 in 8..31, the order's return FUN_00463cfb) fails here */
    if ((g_item.records[slot].aud_mask & (1u << (cust_idx & 31))) == 0) return 0;
    /* PORT-DEBT(stub, FUN_00468ddc): an index < -1 or >= 32 with its mod-32 bit
     * set reads DAT_005c6f04 / the request slots past the eight adventurers */
    if (cust_idx < 0 || cust_idx >= 8) return 1;
    int32_t cat = g_item.records[slot].equip_class;   /* record +0x2c */
    if (slot_idx == 0 && cat != s_cust_req_cats[cust_idx][0]) return 0;

    int matched = cs_check_customer_request_category(item_handle, cust_idx);
    if (!matched) {
        if (slot_idx == -1 && cat == 0) return 1;
        return 0;
    }
    if (slot_idx == -1) return 1;

    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (bank == NULL) return 1;

    const int32_t *req_slots = (const int32_t *)(bank + 0x2ceb4 + cust_idx * 0x6c);
    for (int i = 0; i < 5; i++) {
        if (i != slot_idx) {
            int32_t other_h = req_slots[i];
            if (other_h >= 0) {
                int other_slot = tables_item_find_slot_by_id(&g_item, other_h >> 6);
                if (other_slot >= 0) {
                    int32_t other_cat = g_item.records[other_slot].equip_class;
                    if (!cs_categories_distinct(cat, other_cat)) return 0;
                }
            }
        }
    }
    return 1;
}

/* ── FUN_0045ecc0 — customer budget calculation ────────────────────────────── */
static int32_t cs_budget(int kyaku_id, int cand_idx)
{
    if (kyaku_id < 0 || kyaku_id >= KYAKU_COUNT) return 0;
    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    int cl_raw = 0;
    if (bank != NULL && cand_idx >= 0) {
        const int16_t *cl_ptr = (const int16_t *)(bank + 0x2d210);
        cl_raw = (int)cl_ptr[cand_idx * 2];
    }
    int tier = cl_raw / 10;
    if (tier > 10) tier = 10;
    if (tier < 0) tier = 0;

    int32_t b_low = g_kyaku.records[kyaku_id].budget_low;
    int32_t b_high = g_kyaku.records[kyaku_id].budget_high;
    return ((b_high - b_low) * tier) / 10 + b_low;
}

/* ── FUN_00461011 — budget level scaled by shop day ────────────────────────── */
int32_t customer_service_budget_level_day(int cand_idx)
{
    static const int32_t level_table[9] = { 500, 500, 3000, 6000, 10000, 10000, 15000, 18000, 20000 };
    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (bank == NULL) return 0;

    int level = 0;
    if (cand_idx >= 0) {
        const int16_t *cl_ptr = (const int16_t *)(bank + 0x2d210);
        level = (int)cl_ptr[cand_idx * 2 + 1];
    }
    if (level > 8) level = 8;
    if (level < 0) level = 0;

    int32_t day = *(const int32_t *)(bank + 0x2c3ec);
    float val = (float)level_table[level] * ((float)day / 7.0f);
    return (int32_t)val;
}

/* ── FUN_00461303 — the customer-service kind selector ───────────────────────
 * Binds the active customer (b56c/b570 from the queue) + the offered-item handle
 * + the b5a8==2 dispatch, branching on the sale-flag bytes:
 *   f404 != 0 (scripted player sell, all.c:59312-59317) → b5a4 = 0xc0 (the
 *     script's offered item, id 3 = Steel Sword, base 3000).
 *   f406 != 0 (FORCED first customer, all.c:59320-59348) → b5a4 = 0x3ea00 (id
 *     4008 = Walnut Bread, base 100): scan the 20-slot showcase row
 *     (SAVE_BANK_FIELD_DISPLAY_GRID row 0) for the 0x3ea00 handle (low-6 masked)
 *     and set b564 = 1 iff its slot is one of the 7 special slots
 *     {1,2,3,4,11,12,13} (DAT_005c6be0).  b564 gates a 2-rng particle emit in the
 *     master tick (all.c:60240, FUN_00471089×2), so it is RNG-load-bearing.
 *   else (general live customer, all.c:59350+, rng-DRAWN item) →
 *     Full item search across display grid (request pass local_c=0 or normal pass local_c=1). */
static int cs_kind_select(void)
{
    const uint8_t *bank =
        (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    int e = s_roster_perm[s_b318];

    int kyaku_id = s_queue[e * CS_QUEUE_STRIDE + 0];             /* b56c = queue[*].kyaku */
    int cand_idx = s_queue[e * CS_QUEUE_STRIDE + 1];             /* b570 = queue[*].item_slot */
    g_scene_buy_current_page = kyaku_id;
    s_b570                   = cand_idx;
    s_b5a8                   = 2;

    if (kyaku_id == -1) return 0;

    int f404 = (bank != NULL) && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;
    int f406 = (bank != NULL) && bank[CS_F406_TUTORIAL_BYTE_OFF]    != 0;

    if (f404) {                                                 /* all.c:59312-59317 */
        s_b5a4 = 0xc0;
        return 1;
    }
    if (f406) {                                                 /* all.c:59320-59348 */
        s_b5a4 = 0x3ea00;                                       /* Walnut Bread, id 4008 */
        s_b564 = 0;
        const int32_t *grid = (const int32_t *)bank + SAVE_BANK_FIELD_DISPLAY_GRID;
        int found = -1;
        for (int i = 0; i < 0x14; i++) {                        /* the showcase row (20 cells) */
            uint32_t h = (uint32_t)grid[i];
            if (h != 0xffffffffu && (h & 0xffffffc0u) == 0x3ea00u) { found = i; break; }
        }
        if (found >= 0) {
            static const int special[7] = { 1, 2, 3, 4, 11, 12, 13 }; /* DAT_005c6be0 */
            for (int k = 0; k < 7; k++)
                if (found == special[k]) { s_b564 = 1; break; }
        }
        return 1;
    }

    /* General live customer item selection (all.c:59350-59517) */
    int pass = 1;                                               /* normal WANT pass */
    if (kyaku_id >= 2 && kyaku_id < 10 && (rng_next15() % 5 == 0) && s_b5e8 == 0) {
        pass = 0;                                               /* request pass */
    }

    const int32_t *grid = (const int32_t *)bank + SAVE_BANK_FIELD_DISPLAY_GRID;

    while (pass < 2) {
        int32_t rows[15];
        for (int i = 0; i < 15; i++) rows[i] = i;
        if ((rng_next15() & 3) == 0) {
            roster_shuffle(rows, 15);
        } else if ((rng_next15() & 3) == 0) {
            roster_shuffle(rows + 1, 14);
        }

        for (int r_idx = 0; r_idx < 15; r_idx++) {
            int row = rows[r_idx];
            int32_t cols[20];
            for (int i = 0; i < 20; i++) cols[i] = i;
            roster_shuffle(cols, 20);

            for (int c_idx = 0; c_idx < 20; c_idx++) {
                int col = cols[c_idx];
                int32_t handle = grid[row * 20 + col];
                if (handle == -1) continue;

                int slot = tables_item_find_slot_by_id(&g_item, handle >> 6);
                if (slot < 0) continue;

                int32_t item_id = g_item.records[slot].item_id;
                if (s_b568 != 0 && (item_id == 0xc1d || item_id == 0xc26 || item_id == 0xc22))
                    continue;
                if (item_id > 5200 && item_id < 5300)
                    continue;
                int want = 0;
                if (s_b5e8 == 0) {
                    if ((g_kyaku.records[kyaku_id].like_attr_mask & g_item.records[slot].attr_mask) != 0)
                        want = 1;
                    for (int k = 0; k < g_kyaku.records[kyaku_id].like_count; k++) {
                        if (g_item.records[slot].category == g_kyaku.records[kyaku_id].like_kinds[k]) {
                            want = 1;
                            break;
                        }
                    }
                    if (item_id >= 3000 && item_id <= 3099) {
                        if ((rng_next15() % 10) != 0)
                            want = 0;
                    }
                } else {
                    if (s_b5ec < 0) {
                        if (s_b5f4 == 0)
                            want = (g_item.records[slot].category == s_b5f0);
                        else
                            want = ((g_item.records[slot].attr_mask & s_b5f4) != 0);
                    } else {
                        want = (slot == s_b5ec);
                    }
                }

                if (pass == 0) {
                    want = 0;
                    if (bank != NULL) {
                        const int32_t *req_slots = (const int32_t *)(bank + 0x2ceb4 + (kyaku_id - 2) * 0x6c);
                        for (int req_k = 0; req_k < 5; req_k++) {
                            if (req_slots[req_k] >= 0 && item_equip_check(kyaku_id - 2, req_k, handle)) {
                                want = 1;
                                break;
                            }
                        }
                    }
                }

                if (!want) continue;

                int32_t budget = cs_budget(kyaku_id, cand_idx);
                int is_special = 0;
                if (row == 0) {
                    static const int special[7] = { 1, 2, 3, 4, 11, 12, 13 };
                    for (int k = 0; k < 7; k++) {
                        if (col == special[k]) { is_special = 1; break; }
                    }
                    if (is_special)
                        budget = (int32_t)((float)budget * 1.2f);
                }

                if (budget <= g_item.records[slot].price) continue;

                s_b5a4 = handle;
                s_b564 = is_special ? 1 : 0;
                s_b5a8 = 2;
                return 1;
            }
        }
        pass++;
    }

    return 0;
}

/* ── greeting base/ask (FUN_00462403 @ 0x46343d-0x463503) ────────────────────
 * Run the frame the idle promotes b534 0→1.  base = item.price·count;
 * ask = ftol((float)item.price) when b5a8==2 (the sell path), else
 * ftol((float)item.price·(float)count).  item = the offered handle (b5a4>>6),
 * resolved via FUN_004681f6 → g_item.records[slot].price (= DAT_095d37d4[slot*0xb3]). */
static void cs_greeting_base_ask(void)
{
    int slot = tables_item_find_slot_by_id(&g_item, s_b5a4 >> 6);
    int32_t item_base = (slot >= 0) ? g_item.records[slot].price : 0;
    s_price_runsum = item_base;                          /* bbc */
    s_price_base   = item_base * s_price_bc4;             /* bc0 = bbc·count */
    if (s_b5a8 == 2)
        s_price_ask = (int32_t)(float)item_base;          /* ftol((float)base) */
    else
        s_price_ask = (int32_t)((float)item_base * (float)s_price_bc4);
    s_b584 = 0;
}

/* ── FUN_00460fa7 — the oder (item-request) customer ─────────────────────────
 * Gated on the save byte +0x2bc91 (requests unlocked); binds b56c/b570 from the
 * queue head and picks the oder via FUN_0045e80f → b5d8, b5a8 = 1 (FUN_00464af0
 * machine).  Returns whether an oder was found. */
static int cs_oder_select(void)
{
    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (bank == NULL || bank[CS_REQUESTS_UNLOCKED_BYTE_OFF] == 0)
        return 0;
    int e = s_roster_perm[s_b318];
    g_scene_buy_current_page = s_queue[e * CS_QUEUE_STRIDE + 0];
    s_b570                   = s_queue[e * CS_QUEUE_STRIDE + 1];
    if (g_scene_buy_current_page == -1)
        return 0;
    s_b5d8 = roster_pick_item(bank, &g_kyaku.records[g_scene_buy_current_page], s_b570,
                              &(roster_news_event_t){ s_b5e8, s_b5f0, s_b5f4 });
    s_b5a8 = 1;
    return s_b5d8 != -1;
}

/* ── FUN_00461792 — the seller customer (customer_seller.c) ──────────────────
 * Wraps the pure core over the b5xx statics; b5a8 = 0 (FUN_00465372 machine). */
static int cs_seller_select(void)
{
    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (bank == NULL)
        return 0;
    seller_state_t st = { g_scene_buy_current_page, s_b570, s_b5a4, s_b5a8, s_b5ac };
    int r = seller_select(bank, display_menu_owned_count((const uint32_t *)bank),
                          &s_queue[s_roster_perm[s_b318] * CS_QUEUE_STRIDE], &st);
    g_scene_buy_current_page = st.b56c;
    s_b570 = st.b570;
    s_b5a4 = st.b5a4;
    s_b5a8 = st.b5a8;
    s_b5ac = st.b5ac;
    return r;
}

/* the f404 / debug arms: FUN_00461303 first, FUN_00460fa7 when it finds nothing. */
static int cs_kind_or_oder(void)
{
    return cs_kind_select() != 0 || cs_oder_select() != 0;
}

/* ── kinds 2/3/4: the request delivery / story customers (0x46331e-0x46336a) ──
 * Bind b56c/b570/b5d8/b5dc from the entry and format the two text macros the
 * FUN_004639f5/463cfb/464a26 machines draw: DAT_0730ac70 = "%d" of entry[4]
 * (length → b274) and FUN_0046094a(entry[5]) → DAT_0730ac80 "by tomorrow" /
 * "in %d days" (length → b2fc). */
static void cs_bind_story_entry(const int32_t *q, int32_t kind_b5a8)
{
    s_b5a8 = kind_b5a8;
    g_scene_buy_current_page = q[0];
    s_b570 = q[1];
    s_b5d8 = q[3];
    s_b5dc = q[4];
    s_item_pick[0] = snprintf(s_ac70, sizeof s_ac70, "%d", q[4]);        /* b274 */
    if (q[5] == 1)
        s_b2fc = snprintf(s_ac80, sizeof s_ac80, "by tomorrow");
    else
        s_b2fc = snprintf(s_ac80, sizeof s_ac80, "in %d days", q[5]);
    /* the text box's <D1> / <DA> read these buffers (FUN_00465db4: ac70 by
     * b274, ac80 by b2fc); unset they dropped the tags and the order line
     * revealed 8 ticks early (rd probe venders-limit f7352 vs retail f7360).
     * PORT-DEBT(simplified, FUN_00465db4): <D1>'s length is DAT_0730b274 =
     * the pick row 0 item (s_item_pick[0]) in retail — a later write to that
     * row changes the expanded length there; the macro table keeps strlen. */
    dlg_macro_set(DLG_MAC_D1, s_ac70);
    dlg_macro_set(DLG_MAC_DA, s_ac80);
}

/* ── queue advance (FUN_00462403 b524==0x3c, 0x46324b-0x46343c) ───────────────
 * Arms the leave once the queue is exhausted, then serves the queue head:
 *   f404 (scripted sell) → by dialogue file bb0: 2 → oder, 1 → seller,
 *     else kind-select (FUN_00461303) then oder;
 *   buysell debug (dddb8) → by dddc0, same three arms;
 *   else by the ENTRY's kind: 4/3 → b5a8 5/4 (story), 2 → b5a8 3 (delivery),
 *     1 → seller (FUN_00461792), 0 → [rand&3==0 if requests unlocked → oder]
 *     else kind-select, oder as the fallback; then b318++.
 * A failed arm (or an exhausted queue) drops back to idle: b534 = b524 = 0. */
static void cs_queue_advance(void)
{
    const uint8_t *bank =
        (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    int f404 = (bank != NULL) && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;
    int f406 = (bank != NULL) && bank[CS_F406_TUTORIAL_BYTE_OFF]    != 0;
    int ok = 1;

    s_price_bb4 = -1;                       /* DAT_005c6bb4 = 0xffffffff */
    s_b528 += 1;
    if (!f406 && s_queue_count + 1 <= s_b528)
        s_b520 = 1;
    if (s_b318 >= s_queue_count) {
        ok = 0;
    } else {
        s_b564 = 0;
        s_price_bc4 = 1;                    /* bc4 = count = 1 */
        if (f404) {
            ok = s_price_fileidx == 2 ? cs_oder_select()
               : s_price_fileidx == 1 ? cs_seller_select()
               : cs_kind_or_oder();
        } else if (s_buysell_dbg != 0) {
            ok = s_buysell_kind == 0 ? cs_kind_or_oder()
               : s_buysell_kind == 1 ? cs_seller_select()
               : cs_oder_select();
        } else {
            s_queue_cur = s_roster_perm[s_b318];
            const int32_t *q = &s_queue[s_queue_cur * CS_QUEUE_STRIDE];
            switch (q[2]) {
            case 4: cs_bind_story_entry(q, 5); break;
            case 3: cs_bind_story_entry(q, 4); break;
            case 2: cs_bind_story_entry(q, 3); break;
            case 1: ok = cs_seller_select(); break;
            case 0: {
                int oder_first = 0;
                if (bank != NULL && bank[CS_REQUESTS_UNLOCKED_BYTE_OFF] != 0)
                    oder_first = (rng_next15() & 3) == 0;
                if (s_b5e8 != 0 && s_b5ec >= 0)
                    oder_first = 0;
                ok = (!oder_first && cs_kind_select() != 0) || cs_oder_select() != 0;
                break;
            }
            default: break;
            }
            s_b318 += 1;
        }
    }
    if (!ok) {
        s_b534 = 0;
        s_b524 = 0;
    }
    s_price_bc8 = -1;                       /* DAT_005c6bc8 = 0xffffffff */
    s_b54c = 0;
    s_b550 = 0;
    /* FUN_00452d3e(1) (all.c:60998-61000) — the SECOND d3e load (occ3): a queued
     * customer (b56c>0) with no leave in progress (b520==0) ⇒ spawn the
     * queued-customer asset-load worker.  param=1 (disasm 0x463435 `push 0x1`,
     * NOT session_init's `push 0x0`) picks the b13 thread proc (FUN_0047333b, the
     * per-page buy-phase loader), distinct from session_init's param-0 (ae8) load.
     * Sets DAT_0438b1cc=2 → the master tick goes inert until the worker clears it
     * (the cc08==4 arm bridges g_worker_sec_state_1cc → notify_loaded → b1cc=1).
     * Retail spawns this ~b524==0x3c; the port had only the session_init spawn, so
     * its haggle-window frame count / RNG was ~1-2f shifted vs retail (offer tilt
     * 1536 vs retail-free-run 1548).  Porting it matches the load structure.  RE §8.3. */
    if (s_b520 == 0 && g_scene_buy_current_page > 0) {
        s_b1cc = 2;                          /* DAT_0438b1cc = 2 (master-tick inert gate) */
        s_csload_hold = 0;                   /* {csloadpin} bracket start (occ3) */
        worker_load_spawn_d3e(1);            /* FUN_00452d3e(1) */
    }
}

static void cs_shelf_sales(void);   /* FUN_00461068 */

/* the eligible list DAT_06a5d450 holds kind k (the scan stops at a negative,
 * 40 entries) */
static int cs_eligible_has(int32_t k)
{
    for (int i = 0; i < 40; i++) {
        if (s_eligible[i] < 0) return 0;
        if (s_eligible[i] == k) return 1;
    }
    return 0;
}

static int16_t cs_bank_i16(const uint8_t *b, int32_t idx)
{
    int16_t v;
    memcpy(&v, b + 2 * idx, 2);
    return v;
}

/* FUN_0045e6e0's item quest: hand over items 3101 / 3110 / 3106 — each out of
 * the bag (FUN_00460083 logs it, the bag closes up), or off the display grid
 * when the bag has none; their prices sum into the ask DAT_005c6bb8, scaled by
 * the quest's grade (1: x3, 2: x2, 3: x1.5) */
static void cs_story_item_quest(uint8_t *b, int grade)
{
    static const float k1p5 = 1.5f;
    int32_t *bd = (int32_t *)(void *)b;
    b[179403] = 1;
    s_price_ask = 0;
    for (int k = 0; k != 3; k++) {
        const int32_t id = k == 1 ? 3110 : k == 2 ? 3106 : 3101;
        const int slot = tables_item_find_slot_by_id(&g_item, (uint32_t)id);   /* FUN_004681f6 */
        s_price_ask += slot >= 0 ? g_item.records[slot].price : 0;
        int n = 0;
        int32_t *inv = bd + SAVE_BANK_ITEM_TABLE_DWORD;
        while (id != (inv[n] >> 6)) {
            if (++n == SAVE_BANK_ITEM_TABLE_COUNT) {
                int32_t *grid = bd + 80024 / 4;
                for (int m = 0; m < 15 * 20; m++)
                    if (grid[m] != -1 && id == (grid[m] >> 6)) grid[m] = -1;
                goto next;
            }
        }
        cs_item_log_append(inv[n], 0);                      /* FUN_00460083 */
        for (int m = n; m < SAVE_BANK_ITEM_TABLE_COUNT - 1; m++) inv[m] = inv[m + 1];
        bd[20005] = -1;
        --bd[SAVE_BANK_FIELD_ITEM_COUNT];
next:   ;
    }
    if (grade == 1) s_price_ask *= 3;
    if (grade == 2) s_price_ask *= 2;
    if (grade == 3) s_price_ask = x87_ftol((long double)spill32((long double)s_price_ask) * k1p5);
    ++s_b528;
    s_b568 = 0;
    s_b534 = 30;
}

/* FUN_00462403's b524 == 50 story probe (all_ida 65599..65928): on the day's
 * first customer (b528 0, not survival mode) at most one adventurer story
 * scene per kind in the eligible list, by the work bytes and the friendship
 * counters (int16 +0x2d214..): Charme (3: iv3_4 after floor 15, iv3_5, iv3_7),
 * 2 (iv7_5), 7 (iv8_5 / 8_6), 8 (iv7_4 / 7_9 / 7_10), 9 (iv9_2), 5 (iv4_6,
 * iv17_42), 6 (iv6_5 / 6_6), 4 (the item quest iv5_1..5_7, iv5_5) and 19 (the
 * table DAT_005c6c7c). */
static void cs_story_probe(void)
{
    static const int32_t k_t19[4][4] = {   /* DAT_005c6c7c: flag, threshold, scene, sub */
        { 435, 2, 17, 3 }, { 436, 6, 17, 40 }, { 437, 10, 17, 49 }, { 438, 14, 18, 9 },
    };
    uint8_t *b = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (b == NULL || s_b528 != 0 || ((const int32_t *)(const void *)b)[46937] == 2) return;
    int done = 0;
    if (cs_eligible_has(3)) {
        if (b[179341] != 0) {
            if (b[179342] == 0) {
                b[179342] = 1;
                scene1_intro_dialogue_start_single(3, 4);   /* FUN_0044ba2c(3, 4, 0) */
                done = 1;
            } else if (b[179343] == 0 && cs_bank_i16(b, 92426) > 2) {
                b[179343] = 1;
                b[179277] = 1;
                scene1_intro_dialogue_start_single(3, 5);
                done = 1;
            }
        }
        if (b[179384] == 1 && b[179385] == 0 && b[179277] != 0 && !done) {
            b[179385] = 1;
            scene1_intro_dialogue_start_single(3, 7);
            done = 1;
        }
    }
    if (cs_eligible_has(2) && b[179424] == 1 && b[179425] == 0 && !done) {
        b[179425] = 1;
        scene1_intro_dialogue_start_single(7, 5);
        done = 1;
    }
    if (cs_eligible_has(7)) {
        if (b[179395] == 1 && b[179396] == 0 && !done) {
            b[179396] = 1;
            scene1_intro_dialogue_start_single(8, 5);
            done = 1;
        }
        if (b[179396] == 1 && b[179397] == 0 && cs_bank_i16(b, 92434) > 2 && !done) {
            b[179397] = 1;
            b[179281] = 1;
            scene1_intro_dialogue_start_single(8, 6);
            done = 1;
        }
    }
    if (cs_eligible_has(8)) {
        if (b[179423] == 1 && b[179424] == 0 && !done) {
            b[179424] = 1;
            scene1_intro_dialogue_start_single(7, 4);
            done = 1;
        }
        if (b[179431] == 1 && b[179434] == 0 && !done) {
            b[179434] = 1;
            scene1_intro_dialogue_start_single(7, 9);
            done = 1;
        }
        if (b[179434] == 1 && (b[179282] == 0 || b[179477] == 1) && cs_bank_i16(b, 92436) > 2 && !done) {
            b[179477] = 0;
            b[179282] = 1;
            scene1_intro_dialogue_start_single(7, 10);
            done = 1;
        }
    }
    if (cs_eligible_has(9) && b[179438] == 1 && b[179439] == 0 && !done) {
        b[179439] = 1;
        scene1_intro_dialogue_start_single(9, 2);
        done = 1;
    }
    if (cs_eligible_has(5)) {
        if (b[179390] != 1 || b[179391] != 0) {
            if (b[179391] != 0 && b[179592] != 0 && b[179594] != 0 && b[179595] == 0 && !done) {
                b[179595] = 1;
                scene1_intro_dialogue_start_single(17, 42);
                done = 1;
            }
        } else if (cs_bank_i16(b, 92430) > 2 && !done) {
            b[179391] = 1;
            b[179279] = 1;
            scene1_intro_dialogue_start_single(4, 6);
            done = 1;
        }
    }
    if (cs_eligible_has(6)) {
        if (b[179414] == 0 && b[179413] == 1 && !done) {
            b[179414] = 1;
            scene1_intro_dialogue_start_single(6, 5);
            done = 1;
        }
        if (b[179415] == 0 && b[179414] == 1 && cs_bank_i16(b, 92432) > 2 && !done) {
            b[179415] = 1;
            b[179280] = 1;
            scene1_intro_dialogue_start_single(6, 6);
            done = 1;
        }
    }
    if (cs_eligible_has(4)) {
        int grade = 0;
        if (b[179401] != 0) {
            if (b[179403] == 0) {
                const int32_t ev = roster_event_state(b);   /* FUN_0045e6e0 */
                if (ev != 0 && !done) {
                    if (ev == 1) { scene1_intro_dialogue_start_single(5, 2); done = 1; }
                    if (ev == 2) { scene1_intro_dialogue_start_single(5, 3); grade = 2; done = 1; }
                    if (ev == 3) { scene1_intro_dialogue_start_single(5, 3); grade = 3; done = 1; }
                    if (ev == 4) { scene1_intro_dialogue_start_single(5, 4); grade = 4; done = 1; }
                    if (grade != 0) cs_story_item_quest(b, grade);
                }
            }
        } else if (!done) {
            b[179401] = 1;
            b[179402] = b[181228];
            const int32_t ev = roster_event_state(b);
            done = 1;
            if (ev == 2 || ev == 3 || ev == 4) {
                scene1_intro_dialogue_start_single(5, 7);
                cs_story_item_quest(b, 1);
            } else {
                scene1_intro_dialogue_start_single(5, 1);
            }
        }
        if (b[179403] == 1 && b[179404] == 0 && cs_bank_i16(b, 92428) > 2 && !done) {
            scene1_intro_dialogue_start_single(5, 5);
            b[179404] = 1;
            b[179278] = 1;
            done = 1;
        }
    }
    if (cs_eligible_has(19)) {
        for (int i = 0; i < 4; i++) {
            if (b[k_t19[i][0] + 179272] == 0 && cs_bank_i16(b, 92468) > k_t19[i][1] && !done) {
                b[k_t19[i][0] + 179272] = 1;
                scene1_intro_dialogue_start_single(k_t19[i][2], k_t19[i][3]);
                done = 1;
            }
        }
    }
}

/* ── idle (FUN_00462403 b534==0, all.c:60670-61027) ─────────────────────────
 * The pre-greeting idle: a frame counter (b524) gates the walk-setup (0x14),
 * story-event probe (0x32, cs_story_probe), queue advance (0x3c),
 * and finally the greeting trigger (b524>0x77 AND b52c>=0x20 → b534=1 + base/ask). */
static void cs_idle_tick(void)
{
    s_b524 += 1;
    /* b524==10: FUN_004733cc() — PORT-DEBT(cs-idle-asset-refresh). */
    if (s_b524 == 0x14) {
        /* odd b528 && !f404 → the idle shelf sales (FUN_00461068); either way the
         * rest of the idle is a no-op this frame (engine → LAB_0046350e). */
        const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
        if ((s_b528 & 1) != 0 && bank != NULL && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] == 0)
            cs_shelf_sales();
        if (s_b530 > 0)
            s_b530 -= 1;
        return;
    }
    if (s_b524 == 0x32)
        cs_story_probe();                    /* the day's first customer: a story scene */
    if (s_b524 == 0x3c)
        cs_queue_advance();
    if (0x77 < s_b524) {
        s_b52c += 1;
        s_b530 += 1;
        if (s_b52c < 0x20)
            return;
        s_b544 = 0;
        s_b534 = 1;
        cs_greeting_base_ask();
        return;
    }
    if (s_b530 > 0)                          /* LAB_0046350e */
        s_b530 -= 1;
}

/* ── FUN_004623bc — GOTO: scan the script for id==target, set the PC (b604) ────
 * Walks the file's records from 0; on the first id==target sets b604 to that
 * index; a sentinel (opcode==-1) before a match leaves b604 unchanged. */
static void cs_goto(int target_id)
{
    struct tuto_record *rec = &g_tuto[s_price_fileidx * TUTO_CONSUMER_STRIDE];
    int idx = s_b604;                        /* iVar2 = current PC (default) */
    if (rec[0].opcode != -1) {
        int i = 0;
        for (;;) {
            idx = i;                         /* iVar2 = iVar5 (set before the test) */
            if (rec[i].id == target_id)
                break;
            i++;
            if (rec[i].opcode == -1)         /* sentinel before match → unchanged */
                return;
        }
    }
    s_b604 = idx;
}

/* ── FUN_0045ff11 — count the asking price's decimal digits → b560 ──────────── */
static void cs_digit_count(void)
{
    int n = 0, p = 10;
    do {
        if (s_price_ask < p) { s_b560 = n; return; }
        p *= 10;
        n += 1;
    } while (n != 7);
}

/* ── FUN_0045ff31 — edit the asking-price digit at the cursor (L/R + U/D) ─────
 * Held bits (DAT_073dddd6): 2=R, 1=L move the cursor (mod 7); 4=U, 8=D ±1 the
 * digit.  Result clamped ≥1, and on the b5a8==0 buy path (outside the scripted
 * f404 sell) to the player's gold. */
static void cs_digit_edit(void)
{
    /* Each direction bit plays SE 326 (FUN_00499519(0x146)), all_ida.c 63100-63129. */
    if (s_in_held & 2) { s_b560 = (s_b560 + 8) % 7; audio_play_se_by_id(0x146); } /* R */
    if (s_in_held & 1) { s_b560 = (s_b560 + 6) % 7; audio_play_se_by_id(0x146); } /* L */
    int mul = 1, val = s_price_ask;
    for (int i = s_b560; i != 0; i -= 1) { val /= 10; mul *= 10; }
    val %= 10;
    s_price_ask -= mul * val;
    if (s_in_held & 4) { val += 1; audio_play_se_by_id(0x146); }   /* U */
    if (s_in_held & 8) { val -= 1; audio_play_se_by_id(0x146); }   /* D */
    s_price_ask += mul * val;
    if (s_price_ask < 1)
        s_price_ask = 1;
    const uint32_t *bank = save_work_dwords_at(save_work_active_slot());
    if (s_b5a8 == 0 && bank != NULL &&
        ((const uint8_t *)bank)[CS_F404_SELL_ACTIVE_BYTE_OFF] == 0 &&
        s_price_ask > (int32_t)bank[SAVE_BANK_FIELD_GOLD])
        s_price_ask = (int32_t)bank[SAVE_BANK_FIELD_GOLD];
}

/* ── FUN_004622d9 — the price-confirm input poll (Yes/No + patience) ──────────
 * Returns 1 = commit (patience spent), 2 = cancel, 0 = continue.  SEs per
 * all_ida.c 65172-65194: Z 0x143, X 0x13d, toggle 0x146 (after the slide). */
static int cs_input_poll(void)
{
    int ret = 0;
    if (s_b58c < 5)
        s_b58c += 1;
    if (s_b590 < 1) {
        if (s_in_pressed & 0x10) {              /* Z */
            if (s_b540 == 0) s_b590 = 1;        /* Yes → start the commit countdown */
            else ret = 2;                       /* No → cancel */
            audio_play_se_by_id(0x143);         /* FUN_00499519(323) */
        } else if (s_in_pressed & 0x20) {       /* X → cancel */
            ret = 2;
            audio_play_se_by_id(0x13d);         /* FUN_00499519(317) */
        } else if (s_in_pressed & 0xc) {        /* up/down → toggle Yes/No */
            s_b540 ^= 1;
            /* FUN_00435710 — slide the hand-cursor to the toggled row (x=192,
             * y=b540·0x30 + base; base 210 for the buy menu b5a8==3, else 386). */
            title_save_dialog_cursor_slide(192.0f,
                (float)(s_b540 * 0x30) + (s_b5a8 == 3 ? 210.0f : 386.0f));
            audio_play_se_by_id(0x146);         /* FUN_00499519(326) */
        } else {
            return 0;
        }
    } else {
        s_b590 += 1;
        if (0xe < s_b590) { s_b590 = 0xf; ret = 1; }
    }
    return ret;
}

/* ── FUN_00460161 binding — the customer raises its offer (haggle UP) ─────────
 * Binds the live DAT_0730bXXX / price scalars + the active customer's kyaku
 * tuning (record b56c = g_kyaku.records[b56c]) to the pure haggle_offer_up math
 * (src/customer_haggle.c).  trend = the live FUN_004361b2 classifier
 * (cs_news_price_trend — 0 while the daily-news list is empty, so every
 * pre-day-9 trace keeps its verified rng stream: the round-0 tilt draw only
 * fires on trend != 0); is_tutorial = the f406 override (clears here). */
static void cs_offer_up(void)
{
    int idx = g_scene_buy_current_page;                  /* b56c */
    if (idx < 0 || idx >= KYAKU_COUNT) idx = 0;           /* defensive */
    const kyaku_record_t *kr = &g_kyaku.records[idx];
    haggle_customer_t c = {
        .initial     = kr->initial,
        .random      = kr->random,
        .gullibility = kr->gullibility,
        .rise1       = kr->rise1,
        .rise2       = kr->rise2,
        .budget_low  = kr->budget_low,
        .budget_high = kr->budget_high,
    };
    haggle_state_t st = {
        .round = s_b584, .offer = s_b574, .work_price = s_b57c,
        .floor = s_b580, .accept_ref = s_b588,
    };
    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    int is_tut = (bank != NULL) && bank[CS_F406_TUTORIAL_BYTE_OFF] != 0;
    haggle_offer_up(&st, &c, s_price_base, s_price_ask,
                    cs_news_price_trend(s_b5a4), is_tut);
    s_b584 = st.round; s_b574 = st.offer; s_b57c = st.work_price;
    s_b580 = st.floor; s_b588 = st.accept_ref;
}

/* ── FUN_004603cf binding — the customer lowers its asking price (haggle DOWN) ─
 * The b5a8==0 (customer SELLS) twin of cs_offer_up: same bindings, plus the
 * customer index (kyaku 0x12 pre-scales the work price and the player's ask). */
static void cs_offer_down(void)
{
    int idx = g_scene_buy_current_page;                  /* b56c */
    const kyaku_record_t *kr = &g_kyaku.records[(idx < 0 || idx >= KYAKU_COUNT) ? 0 : idx];
    haggle_customer_t c = {
        .initial     = kr->initial,
        .random      = kr->random,
        .gullibility = kr->gullibility,
        .rise1       = kr->rise1,
        .rise2       = kr->rise2,
        .budget_low  = kr->budget_low,
        .budget_high = kr->budget_high,
    };
    haggle_state_t st = {
        .round = s_b584, .offer = s_b574, .work_price = s_b57c,
        .floor = s_b580, .accept_ref = s_b588,
    };
    const uint8_t *bank = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    int is_tut = (bank != NULL) && bank[CS_F406_TUTORIAL_BYTE_OFF] != 0;
    haggle_offer_down(&st, &c, s_price_base, &s_price_ask,
                      cs_news_price_trend(s_b5a4), is_tut, idx);
    s_b584 = st.round; s_b574 = st.offer; s_b57c = st.work_price;
    s_b580 = st.floor; s_b588 = st.accept_ref;
}

/* ── FUN_004361b2 binding — market price-trend for an item handle ─────────────
 * Pure classifier in src/news_daily.c; this binding evaluates the engine's
 * head gate (all.c:33433: DAT_0438b1c0==1 && stage.maptype==0 && cc08==4 &&
 * f404[slot] != 0 ⇒ scripted/tutorial sell ⇒ neutral 0) from the live engine
 * state and hands the classifier the working bank. */
int32_t cs_news_price_trend(int32_t item_handle)
{
    const uint8_t *bank =
        (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (bank == NULL)
        return 0;
    const stage_record_t *stg = scene1_current_stage_record();
    int tutorial_sell = g_scene_state == 1 &&
                        (stg == NULL || stg->maptype == 0) &&
                        player_ctrl_cc08() == 4 &&
                        bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;
    return news_price_trend(bank, item_handle, tutorial_sell);
}

/* the dialogue-line loader (FUN_0046098f), defined below the master tick but
 * called from the scripted machine's dialogue op. */
static void cs_dialogue_line_setup(const char *text, int idx, int32_t chr_arg);

/* ── FUN_00461c00 — the SCRIPTED-sell machine (the customer-service tutorial) ──
 * The per-frame interpreter dispatched from the master tick's b534==1 arm while
 * b51c==1.  The PC (b604) walks g_tuto[b5b0*200 + pc]; opcodes interleave Tear's
 * dialogue (CHR0/CHR1) with the price UI: price-set (op 2 → base/ask from the
 * offered item), PRID/PRIA (op 3/4 → the digit editor + the customer's offer via
 * FUN_00460161), and conditional GOTOs (op 5/6/0xc/0xd/0xe → cs_goto on ask/base
 * ratio thresholds).  Transcribed from docs/decompiled/by-address/461c00.c with
 * its literal label structure (the b600==0 dispatch falls through into the
 * b600!=0 continuation handlers via the LAB_* gotos).  Externals that are render/
 * audio/item-menu are PORT-DEBT no-ops (inert for the state trajectory). */
static void cs_scripted_tick(void)
{
    int recbase = s_price_fileidx * TUTO_CONSUMER_STRIDE;
    struct tuto_record *r = &g_tuto[recbase + s_b604];
    int op;
    int uVar10 = 0;            /* GOTO target id */

    if (r->opcode == -1) {     /* end of script → closing */
        s_cust_active[0] = 0;
        s_cust_active[1] = 0;
        s_b534 = 0xc;
        s_b55c = 0;
        return;
    }
    /* PORT-DEBT(cs-details-overlay): FUN_004681e6 detail-card open query (0 in
     * steady state) + the Button-3 item-detail draw (all.c:59767-59783, render). */

    if (s_b600 == 0) {
        op = r->opcode;
        s_b600 = 1;
        if (op != 10) {
            if (op == 0xb) {                       /* the pick's verdict */
                /* GOTO args[1]; GOTO args[0] instead when the picked item
                 * (FUN_00469a9f) carries attribute bit 1 (a sword). */
                const int sel = display_menu_selected();
                cs_goto(r->args[1]);
                if (sel != -1) {
                    const int slot = tables_item_find_slot_by_id(&g_item, sel >> 6);
                    if (slot >= 0 && (g_item.records[slot].attr_mask & 1u) != 0)
                        cs_goto(r->args[0]);
                }
                s_b600 = 0;
                s_b608 = -1;
                goto lab_tail;
            }
            if (op == 9) {                         /* TOUT — NPC exits */
                s_b608 = 5;
                goto lab_tout_dec;
            }
            if (op == 8) {                         /* TAGN — hide target window */
                s_b5a0 = 0;
                goto lab_advance;
            }
            if (op == 2) {                         /* price-set: base/ask from item 2 */
                s_b5a0 = 1;
                s_b5a4 = 0x80;
                {
                    int slot = tables_item_find_slot_by_id(&g_item, 2);
                    int32_t pr = (slot >= 0) ? g_item.records[slot].price : 0;
                    s_price_runsum = pr;            /* bbc */
                    s_price_base   = pr;            /* bc0 = bbc */
                    int slot2 = tables_item_find_slot_by_id(&g_item, s_b5a4 >> 6);
                    int32_t pr2 = (slot2 >= 0) ? g_item.records[slot2].price : 0;
                    s_price_ask = (int32_t)(float)pr2;   /* ftol((float)price) */
                }
                s_price_bb4 = -1;
                s_b584 = 0;
                goto lab_advance;
            }
            if (op == 6) { uVar10 = r->args[0]; goto lab_goto; }   /* GOTO */
            if (op == 0x14) {                      /* SET_INITIAL */
                s_b604 += 1;
                s_b608 = -1;
                s_b600 = 0;
                s_price_bb4 = s_price_ask;
                goto lab_tail;
            }
            if (op == 0xc) {                       /* PRICE compare */
                if (s_price_ask <= s_price_runsum) { uVar10 = r->args[1]; goto lab_goto; }
                uVar10 = r->args[0];
                goto lab_goto;
            }
            if (op == 5) {                         /* BUN0 / value compare */
                float fa = (float)s_price_ask, fb = (float)s_price_runsum;
                if (s_price_fileidx == 1) {
                    if (fa <= fb * 0.2f) { uVar10 = r->args[0]; goto lab_goto; }
                    if (fa < fb * 0.7f)  { uVar10 = r->args[1]; goto lab_goto; }
                    if (fa < fb * 0.9f)  { uVar10 = r->args[2]; goto lab_goto; }
                    if (fb <= fa) {
                        if (s_price_ask == s_price_runsum) { uVar10 = r->args[4]; goto lab_goto; }
                        if ((double)s_price_runsum * 1.5 <= (double)s_price_ask)
                            { uVar10 = r->args[6]; goto lab_goto; }
                        uVar10 = r->args[5];
                        goto lab_goto;
                    }
                } else {
                    if (fa < fb * 0.5f) { uVar10 = r->args[0]; goto lab_goto; }
                    if (fa < fb * 0.7f) { uVar10 = r->args[1]; goto lab_goto; }
                    if (fa < fb)        { uVar10 = r->args[2]; goto lab_goto; }
                    if (s_price_ask != s_price_runsum) {
                        if ((double)s_price_runsum * 1.3 <= (double)s_price_ask) {
                            if ((double)s_price_runsum * 2.0 <= (double)s_price_ask)
                                { uVar10 = r->args[6]; goto lab_goto; }
                            uVar10 = r->args[5];
                            goto lab_goto;
                        }
                        uVar10 = r->args[4];
                        goto lab_goto;
                    }
                }
                uVar10 = r->args[3];
                goto lab_goto;
            }
            if (op == 0xd) {                       /* DISCOUNT compare */
                if (s_price_bb4 < s_price_ask) { uVar10 = r->args[6]; goto lab_goto; }
                if (s_price_ask != s_price_bb4) {
                    float fa = (float)s_price_ask, fb = (float)s_price_runsum;
                    if (fb * 0.7f <= fa) {
                        if (fb <= fa) {
                            if (fa < fb * 1.3f) { uVar10 = r->args[2]; goto lab_goto; }
                            uVar10 = r->args[3];
                            goto lab_goto;
                        }
                        uVar10 = r->args[1];
                        goto lab_goto;
                    }
                    uVar10 = r->args[0];
                    goto lab_goto;
                }
                if ((float)s_price_ask < (float)s_price_runsum * 1.3f)
                    { uVar10 = r->args[4]; goto lab_goto; }
                uVar10 = r->args[5];
                goto lab_goto;
            }
            if (op == 0xe) {                       /* MARKUP compare */
                if (s_price_ask < s_price_bb4) { uVar10 = r->args[0]; goto lab_goto; }
                if (s_price_ask == s_price_bb4) {
                    if ((float)s_price_runsum * 0.5f <= (float)s_price_ask)
                        { uVar10 = r->args[2]; goto lab_goto; }
                    uVar10 = r->args[1];
                    goto lab_goto;
                }
                if ((float)s_price_ask < (float)s_price_runsum * 0.9f)
                    { uVar10 = r->args[3]; goto lab_goto; }
                uVar10 = r->args[4];
                goto lab_goto;
            }
            if (op == 3) {                         /* PRID — price-window show */
                cs_digit_count();
                if (s_b59c == 0) s_b59c = 1;
                s_cust_active[1] = 0;
                s_cust_active[0] = 0;
                s_b600 = 0;
                s_b608 = 1;
                goto lab_prid_wait;
            }
            if (op != 4) {                         /* dialogue (CHR0=0 / CHR1=1) */
                s_b55c = 0;
                /* FUN_0046098f: load the line text, split at <C>, reset b548.  The
                 * b55c-gated advance below is driven by cs_dialogue_reveal_tick. */
                cs_dialogue_line_setup(r->text, op, r->chr_arg);
                if (op == 0 || op == 1) {          /* speaker active flag toggle */
                    s_cust_active[op ^ 1] = 0;
                    s_cust_active[op] = 1;
                }
                s_b608 = 0;
                goto lab_b608_dispatch;
            }
            /* op == 4: PRIA — price-input wait */
            if (s_b59c == 0) { cs_digit_count(); s_b59c = 1; }
            s_b608 = 3;
            s_cust_active[0] = 0;
            goto lab_b608_3;
        }
        /* op == 10: ITEM — the master tick opens the pick menu (mode 10, b5b0 =
         * 2, asm 0x461cde) once the poses settle; wait on it (b608 = 6). */
        s_b608 = 6;
        s_b5b0 = 2;
        s_cust_active[1] = 0;
        s_cust_active[0] = 0;
        goto lab_item_menu;
    }

    s_b600 += 1;
lab_b608_dispatch:
    if (s_b608 == 3) {
lab_b608_3:
        s_cust_active[1] = 0;
        title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 — hide while editing digits */
        if (s_b59c == 0) s_b59c = 1;
        if ((s_in_pressed & 0x10) == 0) {
            cs_digit_edit();
        } else {
            s_b608 = 4;
            s_b540 = 0;
            cs_offer_up();                         /* FUN_00460161 — the customer offer */
            s_b590 = 0;
            s_b540 = 0;
            audio_play_se_by_id(0x143);            /* FUN_00499519(323), all_ida.c 65073 */
            /* FUN_00435693 — snap the hand-cursor to the Yes/No row (x=192,
             * y=b540·0x30 + 386; b540 just zeroed → Yes).  The snap also shows it. */
            title_save_dialog_cursor_snap(192.0f, (float)(s_b540 * 0x30) + 386.0f);
        }
    } else {
        if (s_b608 != 4) {
            if (s_b608 == 5) {
                if (s_b600 < 0x20) goto lab_tout_dec;
                s_b52c += 1;
                if (s_b52c < 0x20) goto lab_tail;
            } else {
                if (s_b608 == 6) goto lab_item_menu;
                if (s_b608 != 1) {
                    if (s_b608 != 0) goto lab_check_ret;
                    /* b608 == 0: dialogue — advance on Z-edge or X-held once revealed. */
                    if (s_b55c == 0 ||
                        ((s_in_pressed & 0x10) == 0 && (s_in_cur & 0x20) == 0))
                        goto lab_tail;
                    s_b55c = 0;
                    audio_play_se_by_id(0x144);    /* FUN_00499519(324), all_ida.c 65132 */
                    goto lab_advance_pc;
                }
lab_prid_wait:                                     /* b608 == 1 (PRID) */
                if (s_in_pressed == 0) goto lab_tail;
                s_b55c = 0;
            }
            s_b604 += 1;                            /* b608 ∈ {5,1} fallthrough advance */
            s_b600 = 0;
            goto lab_tail;
        }
        /* b608 == 4: PRIA price-confirm poll (FUN_004622d9). */
        {
            int poll = cs_input_poll();
            if (poll == 1) {
                if (s_price_bb4 == -1)
                    s_price_bb4 = s_price_ask;
                title_save_dialog_cursor_set_visible(0);  /* FUN_00435612 — hide on commit */
                s_b59c = 0;                          /* LAB_00462253 */
                goto lab_advance_pc;                 /* → LAB_004622b7 */
            }
            if (poll == 2)
                s_b608 = 3;
        }
    }
lab_check_ret:                                       /* LAB_004622bd */
    if (s_b608 == 4)
        return;
    goto lab_tail;

lab_advance_pc:                                      /* LAB_004622b7: b600=0; b604++ */
    s_b600 = 0;
    s_b604 += 1;
    goto lab_check_ret;

lab_advance:                                        /* LAB_00461dda: op 2/8 → cont */
    s_b604 += 1;
    s_b600 = 0;
    goto lab_b608_dispatch;

lab_goto:                                           /* LAB_00462065 */
    cs_goto(uVar10);
    s_b608 = -1;
    s_b600 = 0;
    goto lab_tail;

lab_tout_dec:                                       /* LAB_00462200 */
    s_b52c -= 1;
    goto lab_tail;

lab_item_menu:                                      /* LABEL_97: the op-10 pick */
    {
        const int r = display_menu_update(1);       /* FUN_00469414(1) */
        if (r == 3) {
            audio_play_se_by_id(0x143);
        } else if (r == 1) {
            title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
            stage_load_pulse_set_active(0);            /* FUN_004682d0 */
            s_b59c = 0;
            goto lab_advance_pc;                       /* LABEL_101/111 */
        }
    }
    goto lab_check_ret;

lab_tail:                                           /* LAB_004622c6 */
    if (s_b58c > 0)
        s_b58c -= 1;
    return;
}

/* ── FUN_0046098f — load a dialogue line into the active buffer ───────────────
 * The dialogue op (CHR0/CHR1) calls this with the line text (g_tuto[pc].text),
 * the speaker index (0/1 → the b54c/b550 panel-sprite slot), and the per-line
 * voice/sprite id (chr_arg).  Copies the text into s_line_buf, SPLITS at a "<C>"
 * tag (sets b558=1 = a mid-line pause and stashes the post-<C> tail in
 * s_line_tail), and zeroes the reveal budget b548.  b270 points at the visible
 * text (the source when there is no <C>, else the truncated s_line_buf). */
/* the <C> split shared by FUN_0046098f (cs_dialogue_line_setup, the scripted op)
 * and FUN_00460a1a (cs_pick_line, the live picker) — both end identically (the
 * picker tail @0x460a77): copy `text` into s_line_buf; on a "<C>" tag truncate
 * the visible half there, set b558=1, and stash the post-<C> remainder in
 * s_line_tail.  b270 points at the source when there is no <C>, else at the
 * truncated s_line_buf.  Zeroes the reveal budget b548. */
static void cs_split_line(const char *text)
{
    s_b558 = 0;
    s_b548 = 0;
    s_b270 = text;
    int i = 0;
    for (;;) {
        char c = text[i];
        if (c == '\0')                       /* no <C> → b270 stays = source */
            return;
        s_line_buf[i] = c;
        if (c == '<' && text[i + 1] == 'C')
            break;
        i++;
        if (i == 0x100)
            return;
    }
    s_line_buf[i] = '\0';                     /* truncate the visible text at '<' */
    s_b558 = 1;
    if (i != 0x100) {                         /* copy the tail after "<C>" */
        int j = 0;
        for (;;) {
            char c = text[i + 3];             /* skip the 3 chars "<C>" */
            s_line_tail[j] = c;
            if (c == '\0')
                break;
            j++;
            i++;
            if (i == 0x100)
                break;
        }
    }
    s_b270 = s_line_buf;
}

static void cs_dialogue_line_setup(const char *text, int idx, int32_t chr_arg)
{
    if (idx == 0) s_b54c = chr_arg;          /* (&DAT_0730b54c)[idx] = chr_arg */
    else          s_b550 = chr_arg;
    cs_split_line(text);
}

/* ── FUN_00465db4 reveal-complete (the b55c half) — all.c:62828-62836 ─────────
 * The engine sets DAT_0730b55c=1 as a SIDE EFFECT of the speech-bubble text
 * RENDER (FUN_00466b7b @63744 calls FUN_00465db4 with budget = DAT_0730b548):
 * it walks the active line consuming b548 display-chars (an SJIS 2-byte char =
 * a lead byte that costs no budget + a trail that costs 1; "<BR>" = a free row
 * break) and, when the line's '\0' is reached within the budget AND b544>0,
 * sets b55c=1 — the gate the scripted machine's dialogue advance reads.  We run
 * the COUNT here (no draw) at the master-tick HEAD, using b548 as it stood at
 * the end of the prior frame (== the value retail's prior-frame render saw), so
 * the b534==1 dispatch later this frame reads the same b55c retail does.
 * Only SETS b55c (never clears — the dispatch clears it when it loads a line).
 * PORT-DEBT(cs-reveal-in-render): fold this into the Chip 3 FUN_0046602e/66b7b
 * render port so it is the same call site/glyph-walk, not a state-side replica. */
/* FUN_00465db4's b55c side, for any caller (the cs bubble FUN_00466b7b, the
 * Merchants' Guild bubble FUN_0049404b): nothing unless budget > 0; the end of
 * the text reached within the budget with b544 > 0 sets b55c — b544 is the cs
 * state timer, stale outside the shop (the guild's bubble sets it too). */
void customer_service_text_box_reveal(const char *text, int budget)
{
    if (text == NULL || budget <= 0)
        return;
    /* FUN_00465db4 pass 1: the macros (<S>/<I>/<Y>/<D…>/<T>) are expanded first;
     * the reveal budget walks the EXPANDED text (a request's "<S>" = "a treasure"). */
    char expanded[0x100];
    dlg_macro_expand(text, expanded, sizeof expanded);
    const char *p = expanded;
    int in_lead = 0;
    for (int guard = 0; guard < 0x200; guard++) {
        char c = *p;
        if (c == '\0') {                     /* whole line revealed */
            if (s_b544 > 0)
                s_b55c = 1;
            return;
        }
        if (c == '<' && p[1] == 'B' && p[2] == 'R') {   /* "<BR>" row break — free */
            p += 4;
            continue;
        }
        if (c < 0 && in_lead == 0) {
            in_lead = 1;                     /* SJIS lead byte — costs no budget */
        } else {
            in_lead = 0;
            budget -= 1;
            if (budget < 1)                  /* budget exhausted before the end */
                return;
        }
        p += 1;
    }
}

/* PORT-DEBT(render-coupled, FUN_00469b3a): the item info panel's texts also run
 * FUN_00465db4 (budget 1024 or the throw / use message counters) and so set b55c
 * whenever b544 > 0 — e.g. the pause item panel (dungeon2-run f26727: retail 1,
 * port 0); a pause mid-customer-line would let Z advance it early. */
static void cs_dialogue_reveal_tick(void)
{
    if (s_cust_active[0] == 0 && s_cust_active[1] == 0)   /* no active speaker */
        return;
    customer_service_text_box_reveal(s_b270, s_b548);
}

/* ── FUN_00460a1a — pick + load a customer dialogue line ─────────────────────
 * The live machine's line loader.  `rec_index` selects the SPEAKING record's
 * dialogue buffer: 0 = Recette (&DAT_06a5ea90, the slot-0 shopkeeper lines),
 * g_scene_buy_current_page (=b56c) = the customer (slot-1).  `type` is the msgNN
 * line type; `slot` (0/1) is the b54c/b550 sprite slot.  For a REAL customer
 * (f404==0) it draws ONE rng (rand % count[type]) to pick a variant — a
 * load-bearing LCG step; for the forced/tutorial sale it uses variant 0.  Reads
 * the text/sprite from the per-kyaku dialogue buffer (customer_dialogue.c,
 * engine record +0x6e70/0x51d8/0x6df8) and runs the <C> split.
 * PORT-DEBT(cs-dlg-override): the DAT_073dddb8 scripted-override variant table
 * (data/buysell.txt) is not modeled — we always take the rng branch, matching
 * the verified-1:1 consumption in this flow (the override is inactive here).
 * Voice: voice[s] >= 0 plays the record's se_path[voice] (FUN_0049933c on
 * record + voice*0x100 + 0x1444, all_ida.c 63697-63701) after the sprite store. */
static void cs_pick_line(int rec_index, int type, int slot)
{
    const kyaku_dialogue_t *dlg = kyaku_dialogue_get(rec_index);
    const uint8_t *bank =
        (const uint8_t *)save_work_dwords_at(save_work_active_slot());
    int f404 = (bank != NULL) && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;

    int variant;
    if (!f404) {
        uint32_t r = (uint32_t)rng_next15();   /* thunk_FUN_005041f6 */
        int count = (dlg != NULL && (unsigned)type < (unsigned)KYAKU_DLG_TYPES)
                  ? dlg->count[type] : 0;
        /* engine: rand % count[type] (would div-0 on an absent type — vendor
         * data always has the requested type; we clamp to variant 0 for safety
         * while STILL consuming the rng so the LCG stays 1:1 with retail). */
        variant = (count > 0) ? (int)(r % (uint32_t)count) : 0;
    } else {
        variant = 0;                           /* forced sale → variant 0 */
    }

    s_cs_variant = variant;                    /* mirror retail _DAT_0730b5e0 (trace probe) */
    int s = variant + type * KYAKU_DLG_VARIANTS;
    int32_t sprite = 0, voice = -1;
    const char *text = "...";                  /* fallback if the script is absent */
    if (dlg != NULL && (unsigned)s < (unsigned)KYAKU_DLG_SLOTS) {
        sprite = dlg->sprite[s];
        voice  = dlg->voice[s];
        text   = dlg->text[s];
    }
    if (slot == 0) s_b54c = sprite; else s_b550 = sprite;   /* (&b54c)[slot] */
    if (voice >= 0 && voice < KYAKU_DLG_SE_SLOTS)
        audio_play_se_file(dlg->se_path[voice]);           /* FUN_0049933c */
    cs_split_line(text);                        /* sets b558/b548/b270 (+ <C>) */
}

/* ── FUN_004607f3 — set the <I> dialogue macro to the transacted item's name ──
 * b534 30 (Caillou's quest) → the fixed "Charred Lizard, Bat Wings<BR>Slime Liver"
 * (0x5c6d44); b5a8 4 (an order back) → the oder's plural (0x6a5dbb8 + 76·b5d8); else
 * `handle` = id << 6 | plus: the name, "name+P" with a plus (0x5c6d74 "%s+%d").
 * Read by font_draw_text_box (dlg_macro_expand) when a line contains "<I>". */
static void cs_set_item_macro(int handle)
{
    char tmp[DLG_MACRO_BUFSZ];
    if (s_b534 == 30) {
        dlg_macro_set(DLG_MAC_I, "Charred Lizard, Bat Wings<BR>Slime Liver");
        return;
    }
    if (s_b5a8 == 4) {
        dlg_macro_set(DLG_MAC_I, (s_b5d8 >= 0 && s_b5d8 < g_oder.count) ? g_oder.entries[s_b5d8].name_plural : "");
        return;
    }
    int slot = tables_item_find_slot_by_id(&g_item, handle >> 6);   /* FUN_004681f6 */
    const char *name = (slot >= 0) ? g_item.records[slot].singular : "";
    int count = handle & 0xf;
    if (count == 0)
        snprintf(tmp, sizeof tmp, "%s", name);              /* DAT_005c6d7c "%s" */
    else
        snprintf(tmp, sizeof tmp, "%s+%d", name, count);    /* DAT_005c6d74 "%s+%d" */
    dlg_macro_set(DLG_MAC_I, tmp);
}

/* ── FUN_00460672 — grade the ask vs the customer's fair value (b588) ─────────
 * Returns 1 if the ask is within ±0.5% of b588 (great deal → +5 like), 2 within
 * −5%/+5% (ok → +2), else 0 (+1).  Only tunes the like-count; the accept/reject
 * is decided by offer-vs-ask in the machine.  Constants objdump-transcribed
 * (the Ghidra decompile dropped the x87 multiplies): 0x519e08=1.005f,
 * 0x519e00=0.995, 0x5198ac=1.05f, 0x519df8=0.95. */
static int cs_accept_eval(void)
{
    int iVar1 = (int)((float)s_b588 * 1.005f);    /* @0x519e08 */
    int iVar2 = (int)((double)s_b588 * 0.995);    /* @0x519e00 */
    int iVar3 = (int)((float)s_b588 * 1.05f);     /* @0x5198ac */
    int iVar4 = (int)((double)s_b588 * 0.95);     /* @0x519df8 */
    if (s_b588 < 0x6e)
        iVar2 = iVar1;
    int ask = s_price_ask;                         /* DAT_005c6bb8 */
    if (iVar1 < ask || ask < iVar2) {
        if (iVar3 < ask || ask < iVar4)
            return 0;
        return 2;
    }
    return 1;
}

/* ── FUN_00460f16 — pick the "too expensive" pushback line variant (2/3/4) ────
 * Doubles as the customer's PATIENCE: the b534==8 arm makes the customer leave
 * when the haggle round (b584) reaches this variant, so a loyal customer
 * (level 1..4 → 3, level ≥5 → 4) haggles more rounds than a new one (level
 * 0 → 2).  Reads the latched loyalty LEVEL (DAT_045109aa + b570*4). */
static int cs_pushback_line(void)
{
    int ret = 2;
    uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    int16_t lvl = (bank != NULL) ? *rs_close_hi(bank, s_b570) : 0;
    if (lvl < 5) { if (lvl > 0) ret = 3; }
    else         ret = 4;
    if (bank != NULL && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0)
        ret = 3;
    return ret;
}

/* ── FUN_00460e50 — latch the displayed loyalty LEVEL (the rank-up flash) ─────
 * (Was mis-framed as a "sold-streak" counter.)  When the customer's closeness
 * (low short /10) outgrows the latched level (high short) the level snaps up to
 * closeness/10 (capped 8) and the caller arms the b53c flash.  Suppressed on a
 * kyaku-13..17 spread COPY slot (d564[b570] != 0). */
static int cs_loyalty_latch(void)
{
    if (s_cand_extra[s_b570] != 0)
        return 0;
    uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (bank == NULL)
        return 0;
    int16_t *hi  = rs_close_hi(bank, s_b570);
    int16_t  lvl = (int16_t)(*rs_close(bank, s_b570) / 10);
    if (*hi < lvl && *hi < 8) {
        *hi = lvl;
        if (lvl > 7)
            *hi = 8;
        return 1;
    }
    return 0;
}

/* ── FUN_00460d52 — sale-commit stats + the coin-shower fx ───────────────────
 * sign 0 = sell (add), 1 = buy-from-customer (subtract).  Asm-verified
 * 0x460d52..0x460e4f (Ghidra dropped the x87 expressions):
 *   root = signed ftol(sqrt(|ask − base|))            (FUN_005031e4 dbl sqrt)
 *   pct  = ftol((float(ask)/float(base) − 1.0)·100.0) (.rdata 0x519364/68)
 *   bank[+0x2c3e0] += / −= (pct + root)               (per-save stat total)
 *   if (DAT_0438b1a0 == 0)  FUN_004132c1(304.0, 128.0, 100, 1.0, −1, 4)
 *   SE 0x17b; SE 0x156.
 * The Table-A alloc (parent effect entry 100 = 5 sub-records, all
 * age_match 0, templates 173/170/171/172/176 → 28+8+8+8+17 = 69 particles)
 * fires the SAME frame in the FUN_00442cef-tail particles tick — the
 * +261-int/+207-float rng burst on the day2 trace (RE §21.31). */
static void cs_sale_commit_stats_fx(int sign)
{
    int32_t diff = s_price_ask - s_price_base;      /* 5c6bb8 − 5c6bc0 */
    int32_t root = 0;
    if (diff > 0)      root =  (int32_t)sqrt((double)(float)diff);
    else if (diff < 0) root = -(int32_t)sqrt((double)(float)-diff);

    int32_t pct = (int32_t)(((double)(float)s_price_ask /
                             (double)(float)s_price_base - 1.0) * 100.0);

    uint32_t *bank = save_work_dwords_at(save_work_active_slot());
    if (bank) {
        if (sign == 0) bank[CS_SALE_STAT_DWORD_OFF] += (uint32_t)(pct + root);
        else           bank[CS_SALE_STAT_DWORD_OFF] -= (uint32_t)(pct + root);
    }

    /* DAT_0438b1a0 (recet.ini s_easydisp) gates the fx */
    if (g_s_easydisp == 0)
        scene1_pfo_table_a_alloc_projected(304.0f, 128.0f, 100, 1.0f, -1, 4);

    audio_play_se_by_id(0x17b);                     /* FUN_00499519(0x17b) */
    audio_play_se_by_id(0x156);                     /* FUN_00499519(0x156) */
}

/* ── The remaining accept-block helpers (RE §21.31.4 / viewer note #18) ──
 *
 * Engine order inside the f404==0 accept block (all.c:62538-62548):
 *   gold += ask → SE 0x14d → FUN_00460d52(0) → FUN_00460b3a →
 *   FUN_004606fc → FUN_00460083(b5a4,0) → FUN_00460f59(b5a4) →
 *   FUN_0046002a(b5a4,&col,&row) → FUN_00460b93.
 * All but FUN_00460b93 (news suggestion — needs the FUN_00468ddc/
 * FUN_00468d6b eligibility chain, PORT-DEBT(cs-news-suggest)) are
 * ported below. */

/* Sale-fanfare EXP popup queue — FUN_004606fc state.  Renderer =
 * FUN_00485861 → FUN_00406159 (unported; the TOTAL-EXP popup chip).
 * Entry types: 0 = "just price" bonus, 2 = near-price bonus, 1 = combo
 * bonus, 3 = TOTAL. */
#define CS_POPUP_QUEUE_MAX 8
static int32_t s_popup_type[CS_POPUP_QUEUE_MAX];   /* DAT_0730b194[i] */
static int32_t s_popup_val[CS_POPUP_QUEUE_MAX];    /* DAT_06a5ea78[i] */
static int32_t s_popup_disp[5];                    /* DAT_0730b304..314 */
/* s_b5e8 (DAT_0730b5e8) is declared near the top with the roster-scan globals. */

/* FUN_00460b3a — per-item best/worst sale price records. */
static void cs_sale_record_minmax(void)
{
    uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
    int cslot = tables_item_find_slot_by_id(&g_item, s_b5a4 >> 6);
    if (!bankw || cslot < 0) return;
    int32_t *maxp = (int32_t *)bankw + SAVE_BANK_FIELD_SALE_MAX_BASE
                    + cslot * SAVE_BANK_SALE_REC_STRIDE;
    int32_t *minp = (int32_t *)bankw + SAVE_BANK_FIELD_SALE_MIN_BASE
                    + cslot * SAVE_BANK_SALE_REC_STRIDE;
    if (*maxp < s_price_ask) *maxp = s_price_ask;
    if (*minp == 0 || s_price_ask < *minp) *minp = s_price_ask;
}

/* FUN_004606fc — build the sale EXP popup queue.  b584==1 extends the
 * combo streak (b5c4), else resets it; FUN_00460672 (haggle_decide)
 * classifies the accepted price: 1 → 30-exp type-0 entry, 2 → 15-exp
 * type-2 entry, else base 10 with no bonus entry; combo adds a type-1
 * entry worth 2^b5c4 capped 0x80; a type-3 TOTAL entry always closes
 * the queue.  Clears the popup display state (DAT_0730b304..314). */
static void cs_sale_popup_queue_build(void)
{
    s_b5bc = 0;
    s_b5c0 = 1;
    if (s_b584 == 1) s_b5c4 += 1;
    else             s_b5c4 = 0;

    int cls   = haggle_decide(s_price_ask, s_b588);   /* FUN_00460672 */
    int total;
    if (cls == 1) {
        total = 0x1e;
        s_popup_type[s_b5bc] = 0;
        s_popup_val[s_b5bc]  = total;
        s_b5bc += 1;
    } else if (cls == 2) {
        total = 0xf;
        s_popup_type[s_b5bc] = 2;
        s_popup_val[s_b5bc]  = total;
        s_b5bc += 1;
    } else {
        total = 10;
    }

    if (s_b5c4 != 0) {
        int cur = 0;
        for (int n = s_b5c4; n != 0; n--)
            cur = (cur != 0) ? cur * 2 : 2;           /* 2^b5c4 */
        if (cur > 0x80) cur = 0x80;
        if (cur > 0) {
            s_popup_type[s_b5bc] = 1;
            s_popup_val[s_b5bc]  = cur;
            total += cur;
            s_b5bc += 1;
        }
    }

    s_popup_type[s_b5bc] = 3;
    s_popup_val[s_b5bc]  = total;
    s_b5bc += 1;

    for (int i = 0; i < 5; i++) s_popup_disp[i] = 0;
}

/* FUN_00460083 — append the sold item to bank sold-list `type`; the
 * count[8]>8 block also queues a news short-pair.  The trailing 20
 * FUN_005038ff/FUN_00451874 rows write debug text grid 7, which the
 * retail Steam build never draws — no-op here. */
void cs_item_log_append(int32_t item_handle, int type)
{
    uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
    if (!bankw || item_handle == -1) return;
    int32_t *list = (int32_t *)bankw + SAVE_BANK_FIELD_SOLD_LIST
                    + type * SAVE_BANK_SOLD_LIST_ENTRIES;
    for (int i = 0; i < SAVE_BANK_SOLD_LIST_ENTRIES; i++) {
        if (list[i] == -1) {
            list[i] = item_handle;
            bankw[SAVE_BANK_FIELD_SOLD_COUNT + type] += 1;
            break;
        }
    }
    if (type == 0 && s_b5e8 == 0 &&
        (int32_t)bankw[SAVE_BANK_FIELD_SOLD_COUNT + 8] > 8) {
        int16_t *pairs = (int16_t *)((uint8_t *)bankw +
                                     SAVE_BANK_NEWS_PAIRS_BYTE_OFF);
        for (int i = 0; i < SAVE_BANK_NEWS_PAIRS_COUNT; i++) {
            if (pairs[i * 2] == 0) {
                pairs[i * 2]     = (int16_t)(item_handle >> 6);
                pairs[i * 2 + 1] = 3;
                break;
            }
        }
    }
}

/* FUN_00460f59 — encyclopedia "sold" mark: append (catalog_slot, 3) to
 * the 100-pair list; free slot = first int == 0. */
static void cs_encyclopedia_sold_mark(int32_t item_handle)
{
    uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
    if (!bankw) return;
    int32_t cslot = tables_item_find_slot_by_id(&g_item, item_handle >> 6);
    int32_t *pairs = (int32_t *)bankw + SAVE_BANK_FIELD_ENCYC_SOLD;
    for (int i = 0; i < SAVE_BANK_ENCYC_SOLD_PAIRS; i++) {
        if (pairs[i * 2] == 0) {
            pairs[i * 2]     = cslot;
            pairs[i * 2 + 1] = 3;
            return;
        }
    }
}

/* FUN_0046002a — clear the sold item's display-grid cell (row-major
 * scan for the id, set -1) and return its (col,row).  This is what
 * makes the sold item vanish from the display stand (viewer note #18:
 * retail stops drawing the walnut bread at the commit frame). */
static void cs_display_grid_clear(int32_t item_handle,
                                  int32_t *out_col, int32_t *out_row)
{
    uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
    if (!bankw) return;
    int32_t *grid = (int32_t *)bankw + SAVE_BANK_FIELD_DISPLAY_GRID;
    for (int row = 0; row < SAVE_BANK_DISPLAY_GRID_ROWS; row++) {
        for (int col = 0; col < SAVE_BANK_DISPLAY_GRID_COLS; col++) {
            if (grid[col + row * SAVE_BANK_DISPLAY_GRID_COLS] == item_handle) {
                grid[col + row * SAVE_BANK_DISPLAY_GRID_COLS] = -1;
                *out_col = col;
                *out_row = row;
                return;
            }
        }
    }
}

/* ── FUN_00461068 — idle shelf sales (b524==0x14, odd b528, !f404) ───────────
 * Browsing customers buy straight off the furniture shelves while the counter
 * idles: the shelves (DAT_0438bfb4 placements) are visited in a shuffled order;
 * each with its per-furniture dword (0xb1d4+k) set draws one candidate among the
 * story-flagged ones (d55c), whose half budget (FUN_0045ecc0/2) must beat the
 * price of one of three random cells of the shelf's 20-slot list (0xb1e8+20k).
 * 3000-3099 items sell 1 in 10, falling-trend items 1 in 10.  At most half the
 * flagged-and-scored (d560 ≥ 65) candidates shop.  A sale adds the price to
 * gold, logs it sold (FUN_00460083; FUN_00460f59 marks the counter's item
 * DAT_0730b5a4, not the sold one) and empties the cell; any sale plays SE
 * 0x14d.  Disasm 0x461068-0x461302.  The "shelves" are the vending machines
 * (docs/findings/vending-machines-RE.md). */
#define CS_SHELF_FLAGS_DWORD 0xb1d4   /* per-furniture dword (SHOP_DISPLAY_SUPPRESS_FLAGS) */
#define CS_SHELF_ITEMS_DWORD 0xb1e8   /* 20 item handles per furniture (-1 = empty) */
static void cs_shelf_sales(void)
{
    uint32_t *bank = save_work_dwords_at(save_work_active_slot());
    if (bank == NULL) return;
    int32_t order[100];
    for (int i = 0; i < 100; i++) order[i] = i;
    const int32_t nshelf = g_scene1_walker_phase2_count;      /* DAT_0438bfb4 */
    roster_shuffle(order, (uint32_t)nshelf);                  /* FUN_0045e505 */
    int32_t shoppers = 0;
    for (int i = 0; i < 100; i++)
        if (s_cand_flag[i] != 0 && s_cand_score[i] >= 65) shoppers++;
    int sold = 0, visits = 0;
    for (int n = 0; n < nshelf; n++) {
        const int32_t k = order[n];
        if (bank[CS_SHELF_FLAGS_DWORD + k] == 0) continue;
        int32_t cand = -1;
        uint32_t pick = 0;
        for (int pass = 0; pass < 2; pass++) {
            uint32_t m = 0;
            for (int c = 0; c < 100; c++) {
                if (s_cand_flag[c] == 0) continue;
                if (pass == 1 && m == pick) { cand = c; break; }
                m++;
            }
            if (pass == 0) {
                if (m == 0) break;
                pick = rng_next15() % m;
            }
        }
        if (cand == -1) continue;
        const int32_t half_budget = cs_budget(s_cand_kyaku[cand], cand) / 2;
        int32_t cols[10];
        for (int c = 0; c < 10; c++) cols[c] = c;
        roster_shuffle(cols, 10);                             /* inlined at 0x46118b */
        int32_t *row = (int32_t *)bank + CS_SHELF_ITEMS_DWORD + 20 * k;
        for (int t = 0; t < 3; t++) {
            const int32_t h = row[cols[t]];
            if (h == -1) continue;
            const int slot = tables_item_find_slot_by_id(&g_item, h >> 6);
            if (slot < 0) continue;      /* retail reads before the table; never stocked */
            const item_record_t *it = &g_item.records[slot];
            int want = 1;
            if (it->item_id >= 3000 && it->item_id < 3100 && rng_next15() % 10u != 0)
                want = 0;
            if (cs_news_price_trend(h) <= -1 && rng_next15() % 10u != 0)
                want = 0;
            if (!want || it->price >= half_budget) continue;
            bank[SAVE_BANK_FIELD_GOLD] += (uint32_t)it->price;
            sold = 1;
            cs_item_log_append(h, 0);                        /* FUN_00460083(h,0) */
            /* FUN_00460f59 takes no argument (asm 0x460f60 reads DAT_0730b5a4):
             * the call pushes the machine's item (0x4612a4) and the callee
             * marks the COUNTER's last item instead — engine-quirks §167 */
            cs_encyclopedia_sold_mark(s_b5a4);
            row[cols[t]] = -1;
            break;
        }
        if (++visits >= shoppers / 2) break;
    }
    if (sold)
        audio_play_se_by_id(0x14d);
}

/* ── FUN_00460b93 — customer equipment upgrade upon buying an item ───────────
 * Re-checked 2026-10-13 against IDA sub_460B93 + the disassembly
 * (0x460b93..0x460d51).  For an adventurer customer (b56c = kyaku 2..9) with
 * bought item h (bc8 if != -1, else b5a4), per-customer block at
 * bank + 0x2ceb0 + 0x6c*(kyaku-2):
 *   +0x04+4k  REQUEST slot k (k = 0..4)     +0x18+4k  EQUIP slot k
 * For each k with REQUEST[k] >= 0:
 *   FUN_00468ddc(cust, k, h) eligibility, then FUN_0049ed12(cat(REQUEST[k]),
 *   cat(h)) == 0 (same family), then FUN_0048093f stats of h vs the EQUIP[k]
 *   item (@0x460ca3 `push [eax+esi+0x14]` = +0x18+4k — NOT the request slot;
 *   9a41212e compared the request slot here); upgrade iff some stat of h is
 *   strictly greater AND (float)sum(h) * 1.5f > (float)sum(EQUIP[k]) (x87:
 *   fild/fstp f32, fmul f32 [0x5198e0]=1.5f, fcomp f32, ja).  Upgrade writes
 *   h|0x20 into REQUEST[k] and EQUIP[k] and stops.
 * After any non-upgrading slot, if DAT_005c6c34 (upgrade-hint slot, .data
 * init -1) != -1, h|0x20 is written into REQUEST/EQUIP[hint] and the loop
 * stops (so with a hint only slot 0 is ever examined).
 * Epilogue restores b5a4 to its value on entry. */
static void cs_adventurer_equip_upgrade(void)
{
    const int32_t saved_b5a4 = s_b5a4;
    int32_t item_h = (s_price_bc8 != -1) ? s_price_bc8 : s_b5a4;
    int kyaku = g_scene_buy_current_page; /* DAT_0730b56c */
    uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (kyaku < 2 || kyaku > 9 || item_h == -1 || bank == NULL) goto out;

    int cust_idx = kyaku - 2;
    int32_t *req_slots   = (int32_t *)(bank + 0x2ceb4 + cust_idx * 0x6c);
    int32_t *equip_slots = (int32_t *)(bank + 0x2cec8 + cust_idx * 0x6c);
    const uint32_t new_val = (uint32_t)item_h | 0x20u;

    for (int slot_idx = 0; slot_idx < 5; slot_idx++) {
        int32_t req_h = req_slots[slot_idx];
        if (req_h >= 0 && item_equip_check(cust_idx, slot_idx, item_h)) {
            /* retail indexes the item table with whatever FUN_004681f6 returns;
             * a missing id (-1) is out of contract — skip instead of reading
             * record[-1]. */
            int bought_slot = tables_item_find_slot_by_id(&g_item, (uint32_t)item_h >> 6);
            int req_slot    = tables_item_find_slot_by_id(&g_item, (uint32_t)req_h >> 6);
            if (bought_slot >= 0 && req_slot >= 0 &&
                cs_categories_distinct(g_item.records[req_slot].equip_class,
                                       g_item.records[bought_slot].equip_class) == 0) {
                int32_t bought_stats[4] = {0};
                int32_t equip_stats[4]  = {0};
                chara_equip_item_stats((uint32_t)item_h, bought_stats);
                chara_equip_item_stats((uint32_t)equip_slots[slot_idx], equip_stats);

                int32_t bought_sum = 0, equip_sum = 0;
                for (int i = 0; i < 4; i++) {
                    bought_sum += bought_stats[i];
                    equip_sum  += equip_stats[i];
                }
                int stat_better = (bought_stats[0] > equip_stats[0] ||
                                   bought_stats[1] > equip_stats[1] ||
                                   bought_stats[2] > equip_stats[2] ||
                                   bought_stats[3] > equip_stats[3]);
                /* f32-rounded sums; an f32 x 1.5 product is exact in double, so
                 * this matches the x87 compare under any FLT_EVAL_METHOD. */
                if (stat_better &&
                    (double)(float)bought_sum * 1.5 > (double)(float)equip_sum) {
                    req_slots[slot_idx]   = (int32_t)new_val;
                    equip_slots[slot_idx] = (int32_t)new_val;
                    goto out;
                }
            }
        }
        if (s_equip_hint_slot != -1) {
            req_slots[s_equip_hint_slot]   = (int32_t)new_val;
            equip_slots[s_equip_hint_slot] = (int32_t)new_val;
            goto out;
        }
    }
out:
    s_b5a4 = saved_b5a4;
}

/* FUN_0046602e's item-want panel (0x46639e..0x466827): drawn for an adventurer
 * customer (b56c 2..9) while the panel shows (b5a0 != 0 or b5d0 == 2) — and it
 * writes sim state from the render: the upgrade-hint slot DAT_005c6c34 (read by
 * FUN_00460b93 at the sale) and the rare bit 0x20 on that request slot.  The
 * slot: the request slot the offered item h (bc8, else b5a4) beats with the
 * largest stat sum — same family, some stat higher; a slot already holding h's
 * id counts as "found" (the second pass is skipped) and is only taken at a
 * better grade; with nothing found, the first slot (no starter item, h fits)
 * of h's family, else the best sum gain.  Shown (the hint set) only for Louie,
 * a hired / met adventurer (+0x2bc4a / +0x2bd16 / +0x2deae outside mode 2), when
 * the gain · 1.5 tops the slot's current stat sum. */
int32_t customer_service_want_panel_tick(void)
{
    const int kyaku = g_scene_buy_current_page;   /* DAT_0730b56c */
    uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    if (kyaku < 2 || kyaku > 9 || bank == NULL) return -1;
    const int32_t h = (s_price_bc8 != -1) ? s_price_bc8 : s_b5a4;
    if (s_b5a0 == 0 && s_b5d0 != 2) return -1;
    int32_t *req = (int32_t *)(bank + 0x2ceb4 + 0x6c * (kyaku - 2));
    int32_t best = -1, best_gain = 0, found = 0;
    for (int k = 0; k < 5; k++) {
        const int32_t r = req[k];
        if (r < 0) continue;
        if (((r ^ h) & ~0x3f) == 0) {
            found = 1;
            if ((int8_t)(r & 0xf) >= (int8_t)(h & 0xf)) continue;
        }
        if (!item_equip_check(kyaku - 2, k, h)) continue;
        const int hs = tables_item_find_slot_by_id(&g_item, (uint32_t)(h >> 6));
        const int rs = tables_item_find_slot_by_id(&g_item, (uint32_t)(r >> 6));
        if (hs < 0 || rs < 0) continue;      /* retail indexes record[-1] */
        if (cs_categories_distinct(g_item.records[rs].equip_class, g_item.records[hs].equip_class) != 0)
            continue;
        int32_t a[4] = { 0 }, b[4] = { 0 };
        chara_equip_item_stats((uint32_t)h, a);
        found = 1;
        chara_equip_item_stats((uint32_t)r, b);
        if (a[0] > b[0] || a[1] > b[1] || a[2] > b[2] || a[3] > b[3]) {
            const int32_t sum = a[0] + a[1] + a[2] + a[3];
            if (best_gain < sum) {
                best_gain = sum;
                best = k;
            }
        }
    }
    if (!found) {
        for (int k = 0; k < 5; k++) {
            if (save_bank_starter_item(kyaku - 2, k) != -1) continue;   /* FUN_0048ff7e */
            if (!item_equip_check(kyaku - 2, k, h)) continue;
            int32_t a[4] = { 0 };
            chara_equip_item_stats((uint32_t)h, a);
            int32_t gain = a[0] + a[1] + a[2] + a[3];
            if (req[k] >= 0) {
                const int hs = tables_item_find_slot_by_id(&g_item, (uint32_t)(h >> 6));
                const int rs = tables_item_find_slot_by_id(&g_item, (uint32_t)(req[k] >> 6));
                if (hs >= 0 && rs >= 0 &&
                    cs_categories_distinct(g_item.records[rs].equip_class, g_item.records[hs].equip_class) == 0) {
                    best = k;
                    break;
                }
                int32_t b[4] = { 0 };
                chara_equip_item_stats((uint32_t)req[k], b);
                gain -= b[0] + b[1] + b[2] + b[3];
            }
            if (best_gain < gain) {
                best_gain = gain;
                best = k;
            }
        }
    }
    s_equip_hint_slot = -1;
    const int shown = bank[kyaku + 0x2bc4a] != 0 || bank[kyaku + 0x2bd16] != 0 || kyaku == 2 ||
                      (bank[kyaku + 0x2deae] != 0 && ((const int32_t *)bank)[0x2dd64 / 4] != 2);
    if (!shown || best < 0) return -1;
    int32_t c[4] = { 0 };
    chara_equip_item_stats((uint32_t)req[best], c);
    const float gf = spill32((long double)best_gain);
    const float cf = spill32((long double)(c[0] + c[1] + c[2] + c[3]));
    if (!((long double)gf * 1.5f > cf)) return -1;
    s_equip_hint_slot = best;
    if (req[best] != -1) req[best] |= 0x20;
    return best;
}

/* Popup-queue accessors for the renderer chip + host tests. */
int32_t customer_service_popup_queue_len(void)  { return s_b5bc; }
int32_t customer_service_popup_queue_active(void) { return s_b5c0; }
int32_t customer_service_popup_queue_type(int i)
{
    return (i >= 0 && i < CS_POPUP_QUEUE_MAX) ? s_popup_type[i] : -1;
}
int32_t customer_service_popup_queue_val(int i)
{
    return (i >= 0 && i < CS_POPUP_QUEUE_MAX) ? s_popup_val[i] : -1;
}
int32_t customer_service_popup_disp(int i)
{
    return (i >= 0 && i < 5) ? s_popup_disp[i] : 0;
}

/* FUN_004681e6 at a machine's head: while the item-detail popup is up the tick
 * only watches for its close (0x70: the hand back unless b5a0, SE 710) */
static int cs_detail_popup_tick(void)
{
    if (display_menu_detail() == 0) return 0;
    if (s_in_pressed & 0x70) {
        display_menu_detail_close();                      /* FUN_004681d3 */
        if (s_b5a0 == 0) title_save_dialog_cursor_set_visible(1);   /* FUN_0043561a */
        audio_play_se_by_id(710);
    }
    return 1;
}

/* the machines' tail: with the offered item shown (b5a0), 0x40 opens its card */
static void cs_detail_popup_open(void)
{
    if (s_b5a0 != 0 && (s_in_pressed & 0x40) != 0) {
        display_menu_detail_open(1);                      /* FUN_004681db(1) */
        display_menu_set_highlight(s_b5a4);               /* FUN_00468286 */
        audio_play_se_by_id(710);
    }
}

/* ── FUN_004658ab — the LIVE kind-2 sell machine (the first real customer) ────
 * Dispatched from the master tick's b5a8==2 arm for b534 ∈ {2,6,0xf,7,8,9}.
 * State graph (RE §3.5): 2 greeting → 6 reaction/price-edit → 0xf decision →
 * 7 accept / 8 pushback / 9 reject → (master tick: 0xa thanks → 0xc close →
 * 0x14/0x15 queue-advance → idle).  Transcribed by-address from 4658ab.c.
 * Accept side-effects: gold + SE 0x14d + FUN_00460d52 (stats + coin shower) +
 * FUN_00460b3a (per-item max/min sale records) + FUN_004606fc (combo/popup
 * queue) + FUN_00460083 (sold list + news pairs) + FUN_00460f59 (encyclopedia
 * sold mark) + FUN_0046002a (display-grid clear) are ported;
 * PORT-DEBT(cs-news-suggest): FUN_00460b93 (news suggestion) remains.
 * The details overlay (FUN_004681e6/db/68286) is still inert. */
static void cs_live_machine(void)
{
    s_b544 += 1;
    if (cs_detail_popup_tick()) return;                   /* FUN_004681e6 */

    if (s_b534 == 2) {                          /* greeting */
        if (s_b544 == 1) {
            cs_pick_line(g_scene_buy_current_page, 1, 1);  /* FUN_00460a1a(rec,1,1) */
            s_cust_active[1] = -1;              /* DAT_06a5ea74 = -1 */
            s_b5a0 = 1;                         /* arrival anim start */
            s_skip_modal = 0;                  /* close the held ESC-skip b150 HERE — the
                                                * first b534==2 frame, 1f after the b534=1→2
                                                * edge — matching retail's deferred b150 clear
                                                * so PAUSE_CLOSE lands on the b534==2 frame
                                                * (not 1f early); RE §21.11.2. */
            title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 — hide on greet */
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {   /* line up + Z */
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b534 = 6;
            cs_offer_up();                      /* FUN_00460161 — the customer offer */
            s_b544 = 0;
            cs_digit_count();                   /* FUN_0045ff11 */
        }
        goto lab_tail;
    }

    if (s_b534 != 0xf) {
        if (s_b534 == 6) {                      /* reaction / price-edit */
            s_cust_active[1] = 0;
            if (s_b59c == 0) s_b59c = 1;
            if (s_b544 == 1)
                cs_pick_line(0, 9, 0);          /* FUN_00460a1a(&ea90,9,0) */
            title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 — hide while editing */
            if ((s_in_pressed & 0x10) == 0) {
                cs_digit_edit();                /* FUN_0045ff31 — adjust the ask */
            } else {
                s_cust_active[1] = 0;
                s_b534 = 0xf;                   /* → decision */
                s_b590 = 0;
                s_b540 = 0;
                audio_play_se_by_id(0x143);     /* FUN_00499519(323), all_ida.c 67876 */
                /* FUN_00435693 — snap the hand-cursor to the Yes/No row (x=192,
                 * y=b540·0x30 + 386; b540 just zeroed → Yes); the snap shows it. */
                title_save_dialog_cursor_snap(192.0f, (float)(s_b540 * 0x30) + 386.0f);
            }
            goto lab_tail;
        }
        if (s_b534 == 7) {                      /* accept → sale */
            if (s_b544 == 1) {
                cs_pick_line(g_scene_buy_current_page, 5, 1);  /* FUN_00460a1a(rec,5,1) */
                s_cust_active[1] = -1;
            }
            if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
                goto lab_tail;
            s_b55c = 0;
            s_cust_active[1] = 0;
            /* f404==0 → the live-sale commit (engine 4658ab accept block;
             * f404 is 0 on the tutorial walnut-bread sale too — retail runs
             * this block there, RE §21.31).  Engine order all.c:62538-62548. */
            {
                uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
                int f404 = bankw &&
                    ((const uint8_t *)bankw)[CS_F404_SELL_ACTIVE_BYTE_OFF];
                if (!f404) {
                    if (bankw)
                        bankw[SAVE_BANK_FIELD_GOLD] += (uint32_t)s_price_ask;
                    audio_play_se_by_id(0x14d);     /* FUN_00499519(0x14d) */
                    cs_sale_commit_stats_fx(0);     /* FUN_00460d52(0) */
                    cs_sale_record_minmax();        /* FUN_00460b3a */
                    cs_sale_popup_queue_build();    /* FUN_004606fc */
                    cs_item_log_append(s_b5a4, 0); /* FUN_00460083(b5a4,0) */
                    cs_encyclopedia_sold_mark(s_b5a4); /* FUN_00460f59(b5a4) */
                    {
                        int32_t col = 0, row = 0;   /* FUN_0046002a — clears the
                                                     * display-stand cell (note #18) */
                        cs_display_grid_clear(s_b5a4, &col, &row);
                    }
                    cs_adventurer_equip_upgrade();  /* FUN_00460b93 */
                }
            }
            s_b534 = 10;
        } else {
            if (s_b534 == 8) {                  /* pushback ("too much") */
                if (s_b544 == 1) {
                    int line = cs_pushback_line();
                    s_b5c4 = 0;
                    const uint8_t *bank = (const uint8_t *)
                        save_work_dwords_at(save_work_active_slot());
                    int f404 = bank && bank[CS_F404_SELL_ACTIVE_BYTE_OFF];
                    int f406 = bank && bank[CS_F406_TUTORIAL_BYTE_OFF];
                    int uVar6;
                    if (!f404 || s_b538 != 1) {
                        if (s_b584 == line && !f406) uVar6 = 10;
                        else                         uVar6 = 4;
                    } else {
                        uVar6 = 0xe;
                    }
                    cs_pick_line(g_scene_buy_current_page, uVar6, 1);  /* FUN_00460a1a(rec,uVar6,1) */
                    s_cust_active[1] = -1;
                }
                if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
                    s_b55c = 0;
                    s_cust_active[1] = 0;
                    int line = cs_pushback_line();
                    const uint8_t *bank = (const uint8_t *)
                        save_work_dwords_at(save_work_active_slot());
                    int f406 = bank && bank[CS_F406_TUTORIAL_BYTE_OFF];
                    if (s_b584 == line && !f406) {   /* patience spent → leave */
                        s_b534 = 0xb;
                        s_b544 = 0;
                        s_b5a0 = 0;
                        return;
                    }
                    s_b534 = 6;                 /* haggle again (customer re-offers) */
                    s_b544 = 0;
                    cs_offer_up();              /* FUN_00460161 */
                }
                goto lab_tail;
            }
            if (s_b534 != 9)
                goto lab_tail;
            /* b534 == 9: final reject */
            if (s_b544 == 1) {
                cs_pick_line(g_scene_buy_current_page, 6, 1);  /* FUN_00460a1a(rec,6,1) */
                s_cust_active[1] = -1;
            }
            if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
                goto lab_tail;
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b534 = 0xb;
        }
        s_b544 = 0;
        s_b5a0 = 0;
        goto lab_tail;
    }

    /* b534 == 0xf — the HAGGLE DECISION (FUN_004622d9 poll). */
    {
        int poll = cs_input_poll();            /* FUN_004622d9 */
        if (poll != 1) {
            if (poll == 2) s_b534 = 6;         /* cancel → back to reaction */
            goto lab_tail;
        }
        /* poll == 1 — commit the named price.  The closeness deltas (engine
         * 0x4659e3-0x465ab5) all index DAT_045109a8[b570] and are inert for
         * the scripted tutorial (f404) / demo (f406) flags exactly as retail
         * gates them. */
        uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
        int f404 = bank && bank[CS_F404_SELL_ACTIVE_BYTE_OFF];
        int f406 = bank && bank[CS_F406_TUTORIAL_BYTE_OFF];
        s_b538 = 0;
        if (s_b584 == 3 && !f404 && bank)      /* round-3 patience-spent penalty */
            *rs_close(bank, s_b570) -= 1;
        if (s_b574 < s_price_ask) {            /* offer < ask → too expensive */
            if (s_price_ask < s_b580 || f406) {
                s_b534 = 8;                    /* pushback (haggle floor / tutorial) */
            } else {
                s_b534 = 9;                    /* reject → −1 closeness */
                if (!f404 && bank)
                    *rs_close(bank, s_b570) -= 1;
            }
        } else {                               /* offer >= ask → can accept */
            int can = ((double)s_price_base * 0.8 < (double)s_price_ask) || !f404;
            if (can) {
                int grade = cs_accept_eval();  /* FUN_00460672 — the like grade */
                if (!f406 && !f404 && bank) {  /* +5 / +2 / +1 closeness */
                    int16_t *c = rs_close(bank, s_b570);
                    *c = (int16_t)(*c + ((grade == 1) ? 5 : (grade == 2) ? 2 : 1));
                }
                if (cs_loyalty_latch())        /* FUN_00460e50 → rank-up flash */
                    s_b53c = 1;
                s_b534 = 7;                    /* ACCEPT */
            } else {
                s_b538 = 1;
                s_b534 = 8;                    /* pushback */
            }
        }
        if (bank && *rs_close(bank, s_b570) < 0)   /* clamp ≥ 0 (all paths) */
            *rs_close(bank, s_b570) = 0;
        s_b59c = 0;
        s_b544 = 0;
        title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 — hide on decision commit */
    }

lab_tail:
    cs_detail_popup_open();
}

/* ── FUN_00465372 — the b5a8==0 machine: the customer SELLS the player an item ──
 * 2 greeting → (Z) customer names its price (FUN_004603cf) → 6 the player edits
 * an offer (gold-capped) → (Z) 0xf decision:
 *   offer ≥ asking price → [f404: only if base·0.9 > offer] 7 accept (closeness
 *     +5/+2/+1 by the FUN_00460672 grade + the handle's low nibble);
 *   offer < asking price, > floor (or f406) → 8 counter → (Z) the customer comes
 *     down again (FUN_004603cf) unless patience is spent (round == FUN_00460f16
 *     → 0xb leave);
 *   offer ≤ floor → 9 walkout (closeness −1).
 * 7 commit (f404==0): bought list, gold −= offer, stats (sign 1), popups, the
 * item into the bag; → 10.  Disasm 0x465372-0x4658aa. */
static void cs_buy_machine(void)
{
    static const float k_scripted_cap = 0.9f;             /* 0x519718 */
    uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    int f404 = bank && bank[CS_F404_SELL_ACTIVE_BYTE_OFF];
    int f406 = bank && bank[CS_F406_TUTORIAL_BYTE_OFF];
    int rec = g_scene_buy_current_page;                   /* edi = &ea90[b56c] */

    s_b544 += 1;
    if (cs_detail_popup_tick()) return;                   /* FUN_004681e6 */

    switch (s_b534) {
    case 2:                                     /* greeting */
        if (s_b544 == 1) {
            cs_pick_line(rec, 0, 1);            /* FUN_00460a1a(rec,0,1) */
            s_cust_active[1] = -1;
            s_b5a0 = 1;
            title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b534 = 6;
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b544 = 0;
            cs_offer_down();                    /* FUN_004603cf — the asking price */
            cs_digit_count();                   /* FUN_0045ff11 */
        }
        break;

    case 0xf: {                                 /* decision (FUN_004622d9 poll) */
        int poll = cs_input_poll();
        if (poll != 1) {
            if (poll == 2) s_b534 = 6;
            break;
        }
        s_b538 = 0;
        if (s_b584 == 3 && !f404 && bank)       /* round-3 patience penalty */
            *rs_close(bank, s_b570) -= 1;
        if (s_price_ask >= s_b574) {            /* offer meets the asking price */
            if ((long double)spill32(s_price_base) * k_scripted_cap >
                    (long double)spill32(s_price_ask) || !f404) {
                int grade = cs_accept_eval();   /* FUN_00460672 */
                if (!f404 && bank) {
                    int16_t d = (int16_t)(s_b5a4 & 0xf);
                    d += (grade == 1) ? 5 : (grade == 2) ? 2 : 1;
                    *rs_close(bank, s_b570) += d;
                }
                if (cs_loyalty_latch())         /* FUN_00460e50 */
                    s_b53c = 1;
                s_b534 = 7;
            } else {
                s_b538 = 1;
                s_b534 = 8;
            }
        } else if (s_price_ask > s_b580 || f406) {
            s_b534 = 8;                         /* counter */
        } else {
            s_b534 = 9;                         /* at/below the floor → walkout */
            if (!f404 && bank)
                *rs_close(bank, s_b570) -= 1;
        }
        if (bank && *rs_close(bank, s_b570) < 0)
            *rs_close(bank, s_b570) = 0;
        s_b59c = 0;
        s_b544 = 0;
        title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
        break;
    }

    case 6:                                     /* the player edits an offer */
        s_cust_active[1] = 0;
        if (s_b59c == 0) s_b59c = 1;
        if (s_b544 == 1)
            cs_pick_line(0, 10, 0);             /* FUN_00460a1a(&ea90,10,0) */
        title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
        if ((s_in_pressed & 0x10) == 0) {
            cs_digit_edit();                    /* FUN_0045ff31 */
            break;
        }
        s_cust_active[1] = 0;
        s_b534 = 0xf;
        s_b590 = 0;
        s_b540 = 0;
        audio_play_se_by_id(0x143);
        title_save_dialog_cursor_snap(192.0f, (float)(s_b540 * 0x30) + 386.0f);   /* FUN_00435693 */
        break;

    case 7:                                     /* accept */
        if (s_b544 == 1) {
            cs_pick_line(rec, 13, 1);           /* FUN_00460a1a(rec,0xd,1) */
            s_cust_active[1] = -1;
        }
        if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
            break;
        s_b55c = 0;
        s_cust_active[1] = 0;
        if (!f404 && bank) {
            for (int i = 0; i != s_price_bc4; i++)
                cs_item_log_append(s_b5a4, 1); /* FUN_00460083(b5a4,1) — bought list */
            ((uint32_t *)bank)[SAVE_BANK_FIELD_GOLD] -= (uint32_t)s_price_ask;
            audio_play_se_by_id(0x14d);
            cs_sale_commit_stats_fx(1);         /* FUN_00460d52(1) */
            cs_sale_popup_queue_build();        /* FUN_004606fc */
            for (int i = 0; i != s_price_bc4; i++)
                display_menu_inventory_return((uint32_t *)bank, s_b5a4);   /* FUN_00468d22 */
        }
        s_b544 = 0;
        s_b5a0 = 0;
        s_b534 = 10;
        break;

    case 8: {                                   /* counter */
        int patience = cs_pushback_line();      /* FUN_00460f16 */
        if (s_b544 == 1) {
            s_b5c4 = 0;
            int line = (f404 && s_b538 == 1) ? 0xf
                     : (s_b584 == patience && !f406) ? 7 : 3;
            cs_pick_line(rec, line, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
            break;
        s_b55c = 0;
        s_cust_active[1] = 0;
        if (f404 && s_b538 == 1) {
            s_b534 = 6;
        } else if (s_b584 == patience && !f406) {
            s_b534 = 0xb;                       /* patience spent → leave */
            s_b5a0 = 0;
        } else {
            s_b534 = 6;
            cs_offer_down();                    /* FUN_004603cf */
        }
        s_b544 = 0;
        break;
    }

    case 9:                                     /* walkout */
        if (s_b544 == 1) {
            cs_pick_line(rec, 7, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
            break;
        s_b55c = 0;
        s_cust_active[1] = 0;
        s_b534 = 0xb;
        s_b544 = 0;
        s_b5a0 = 0;
        break;

    default:
        break;
    }
    cs_detail_popup_open();
}

/* ── FUN_00464af0 — the b5a8==1 machine: a customer REQUESTS an item ─────────
 * 2 the customer names the request (<S> = the oder's name) → 3 the player picks
 * from the bag/stands (the master tick opened the FUN_00468338 mode-1 menu) →
 * 4 the player's line; Z → match (oder attr & item attr, or the oder's category)
 * → 5 the customer likes it → (Z) offer_up → 6/15 haggle; else 16 / nothing
 * picked 17 → 18 → leave.  15: an ask above budget·1.2f (unless f404) → 40;
 * ask ≤ offer → accept [f404: only if base·0.8f < ask] / pushback; ask > offer:
 * ≥ floor (and !f406) → 9 walkout, else 8 counter.  7 commit: the item leaves the
 * bag (or its stand), sold list, gold += ask, stats.  Disasm 0x464af0-0x465371. */
static void cs_oder_machine(void)
{
    static const float k_budget_cap = 1.2f;              /* 0x519924 */
    static const float k_scripted_floor = 0.8f;          /* 0x519470 */
    uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    int f404 = bank && bank[CS_F404_SELL_ACTIVE_BYTE_OFF];
    int f406 = bank && bank[CS_F406_TUTORIAL_BYTE_OFF];
    int rec = g_scene_buy_current_page;                   /* ebx = &ea90[b56c] */

    s_b544 += 1;
    if (cs_detail_popup_tick()) return;                   /* FUN_004681e6 */

    switch (s_b534) {
    case 2:                                     /* the request */
        if (s_b544 == 1) {
            if (s_b5d8 >= 0 && s_b5d8 < g_oder.count)
                dlg_macro_set(DLG_MAC_S, g_oder.entries[s_b5d8].name_singular);   /* <S> */
            cs_pick_line(rec, 12, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_b544 = 0;
            s_b534 = 3;
            s_cust_active[1] = 0;
            s_b5b0 = 1;                         /* → the master tick opens the pick menu */
            s_b5d0 = 3;
            s_b5d4 = 0;
        }
        break;

    case 3: {                                   /* the pick menu (FUN_00469414(1)) */
        int r = display_menu_update(1);
        if (r == 3) {
            audio_play_se_by_id(0x143);
        } else if (r == 1) {
            s_b544 = 0;
            s_b5a4 = display_menu_selected();   /* FUN_00469a9f */
            title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
            stage_load_pulse_set_active(0);     /* FUN_004682d0 — slide the menu out */
            s_b5d0 = 0;
            if (s_b5a4 == -1) {
                s_b534 = 17;
            } else {
                s_b534 = 4;
                int slot = tables_item_find_slot_by_id(&g_item, s_b5a4 >> 6);
                s_price_runsum = (slot >= 0) ? g_item.records[slot].price : 0;   /* bbc */
                s_price_base   = s_price_runsum;                                 /* bc0 */
                s_price_ask    = x87_ftol(spill32((long double)s_price_runsum)); /* bb8 */
                cs_set_item_macro(s_b5a4);      /* FUN_004607f3 → <I> */
                char pix[DLG_MACRO_BUFSZ];
                snprintf(pix, sizeof pix, "%dpix", s_price_ask);
                dlg_macro_set(DLG_MAC_Y, pix);  /* <Y> */
            }
        }
        break;
    }

    case 4:                                     /* the player's offer line */
        if (s_b544 == 1) {
            cs_pick_line(0, 1, 0);
            s_cust_active[0] = 1;
            s_b5a0 = 1;
        }
        title_save_dialog_cursor_set_visible(0);
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_cust_active[0] = 0;
            int slot = tables_item_find_slot_by_id(&g_item, s_b5a4 >> 6);
            const struct oder_entry *o = (s_b5d8 >= 0 && s_b5d8 < g_oder.count)
                                       ? &g_oder.entries[s_b5d8] : NULL;
            int match = 0;
            if (o != NULL && slot >= 0)
                match = (g_item.records[slot].attr_mask & o->attr_mask) != 0 ||
                        o->attr_index == g_item.records[slot].category;
            s_b534 = match ? 5 : 16;
            s_b544 = 0;
        }
        break;

    case 5:                                     /* the customer likes it */
        if (s_b544 == 1) {
            cs_pick_line(rec, 2, 1);
            s_cust_active[1] = -1;
            title_save_dialog_cursor_set_visible(0);
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b534 = 6;
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b544 = 0;
            cs_offer_up();                      /* FUN_00460161 */
            cs_digit_count();                   /* FUN_0045ff11 */
        }
        break;

    case 17:                                    /* nothing picked */
        if (s_b544 == 1)
            cs_pick_line(0, 2, 0);
        s_cust_active[0] = 1;
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_cust_active[0] = 0;
            s_b534 = 18;
            s_b544 = 0;
        }
        break;

    case 16:                                    /* not what was asked */
    case 18:                                    /* (after nothing picked) */
        if (s_b544 == 1) {
            cs_pick_line(rec, s_b534 == 16 ? 8 : 9, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b534 = 11;
            s_b544 = 0;
            s_b5a0 = 0;
        }
        break;

    case 6:                                     /* the player edits the ask */
        s_cust_active[1] = 0;
        if (s_b59c == 0) s_b59c = 1;
        if (s_b544 == 1)
            cs_pick_line(0, 9, 0);
        title_save_dialog_cursor_set_visible(0);
        if ((s_in_pressed & 0x10) == 0) {
            cs_digit_edit();
            break;
        }
        s_cust_active[1] = 0;
        s_b534 = 0xf;
        s_b590 = 0;
        s_b540 = 0;
        audio_play_se_by_id(0x143);
        title_save_dialog_cursor_snap(192.0f, (float)(s_b540 * 0x30) + 386.0f);
        break;

    case 0xf: {                                 /* decision */
        int poll = cs_input_poll();
        if (poll != 1) {
            if (poll == 2) s_b534 = 6;
            break;
        }
        s_b538 = 0;
        if (s_b584 == 3 && !f404 && bank)
            *rs_close(bank, s_b570) -= 1;
        float ask_f = spill32((long double)s_price_ask);
        float budget_f = spill32((long double)cs_budget(g_scene_buy_current_page, s_b570));
        if (!((long double)budget_f * k_budget_cap >= (long double)ask_f) && !f404) {
            s_b534 = 40;                        /* way over budget */
        } else if (s_price_ask <= s_b574) {
            if ((long double)spill32((long double)s_price_base) * k_scripted_floor <
                    (long double)spill32((long double)s_price_ask) || !f404) {
                int grade = cs_accept_eval();   /* FUN_00460672 */
                if (!f404 && bank) {
                    int16_t d = (int16_t)(s_b5a4 & 0xf);
                    d += (grade == 1) ? 5 : (grade == 2) ? 2 : 1;
                    *rs_close(bank, s_b570) += d;
                }
                if (cs_loyalty_latch())
                    s_b53c = 1;
                s_b534 = 7;
            } else {
                s_b538 = 1;
                s_b534 = 8;
            }
        } else if (s_price_ask >= s_b580 && !f406) {
            s_b534 = 9;
            if (!f404 && bank)
                *rs_close(bank, s_b570) -= 1;
        } else {
            s_b534 = 8;
        }
        if (bank && *rs_close(bank, s_b570) < 0)
            *rs_close(bank, s_b570) = 0;
        s_b544 = 0;
        s_b59c = 0;
        title_save_dialog_cursor_set_visible(0);
        break;
    }

    case 7:                                     /* sold */
        if (s_b544 == 1) {
            cs_pick_line(rec, 5, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
            break;
        s_b55c = 0;
        s_cust_active[1] = 0;
        if (!f404 && bank) {
            int32_t h = display_menu_selected();          /* FUN_00469a9f */
            if (display_menu_inventory_remove((uint32_t *)bank, h) == 0) {   /* FUN_00469241 */
                int32_t col = 0, row = 0;
                cs_display_grid_clear(h, &col, &row);     /* FUN_0046002a — off its stand */
            }
            cs_item_log_append(h, 0);                    /* FUN_00460083(h,0) */
            ((uint32_t *)bank)[SAVE_BANK_FIELD_GOLD] += (uint32_t)s_price_ask;
            audio_play_se_by_id(0x14d);
            cs_sale_commit_stats_fx(0);                   /* FUN_00460d52(0) */
            cs_sale_record_minmax();                      /* FUN_00460b3a */
            cs_sale_popup_queue_build();                  /* FUN_004606fc */
            cs_adventurer_equip_upgrade();                /* FUN_00460b93 */
        }
        s_b544 = 0;
        s_b5a0 = 0;
        s_b534 = 10;
        break;

    case 8:
    case 40: {                                  /* counter / over budget */
        if (s_b544 == 1) {
            int patience = cs_pushback_line();  /* FUN_00460f16 */
            s_b5c4 = 0;
            int line = (f404 && s_b538 == 1) ? 14
                     : (s_b584 != patience || f406) ? (s_b534 == 8 ? 4 : 19) : 10;
            cs_pick_line(rec, line, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
            break;
        s_b55c = 0;
        s_cust_active[1] = 0;
        if (s_b584 == cs_pushback_line() && !f406) {
            s_b534 = 11;
            s_b544 = 0;
            s_b5a0 = 0;
            return;
        }
        s_b534 = 6;
        s_b544 = 0;
        cs_offer_up();
        break;
    }

    case 9:                                     /* walkout */
        if (s_b544 == 1) {
            cs_pick_line(rec, 6, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b534 = 11;
            s_b544 = 0;
            s_b5a0 = 0;
            return;
        }
        break;

    default:
        break;
    }
    cs_detail_popup_open();
}

/* ── FUN_004639f5 — the b5a8==3 machine: a customer ORDERS goods ────────────
 * 2 → 7 the order line (<S> = the oder's plural name, <D1> the count, <DA>
 * the days) → (Z) Recette's reply → 15 Yes / No (FUN_004622d9 poll from tick 16;
 * the hand snaps to (192, 210) at 15): Yes → the master's 10 ("thank you") and
 * the order into the first free of the 10 records at work +0x2a5f8 {1, oder,
 * days, (i16) slot, (i16) kyaku, count}; No → 16 the customer's reply → 17
 * Recette's → 13 the leave.  A detail popup open eats the tick (0x70 closes
 * it); 0x40 on a shown item opens it.  Disasm 0x4639f5-0x463cfa. */
static void cs_delivery_machine(void)
{
    uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
    int rec = g_scene_buy_current_page;                   /* ebx = &ea90[b56c] */

    s_b544 += 1;
    if (display_menu_detail() != 0) {                     /* FUN_004681e6 */
        if (s_in_pressed & 0x70) {
            display_menu_detail_close();                  /* FUN_004681d3 */
            if (s_b5a0 == 0) title_save_dialog_cursor_set_visible(1);   /* FUN_0043561a */
            audio_play_se_by_id(710);
        }
        return;
    }
    switch (s_b534) {
    case 2:
        if (s_b544 == 1) {
            s_b544 = 0;
            s_b534 = 7;
        }
        break;

    case 7:                                     /* the order */
        if (s_b544 == 1) {
            if (s_b5d8 >= 0 && s_b5d8 < g_oder.count)
                dlg_macro_set(DLG_MAC_S, g_oder.entries[s_b5d8].name_plural);   /* <S> */
            cs_pick_line(rec, 15, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            cs_pick_line(0, 13, 0);
            s_cust_active[0] = 1;
            s_cust_active[1] = 0;
            s_b544 = 0;
            s_b534 = 15;
            audio_play_se_by_id(323);
        }
        break;

    case 15:                                    /* Yes / No */
        if (s_b544 == 15) {
            s_b590 = 0;
            s_b540 = 0;
            title_save_dialog_cursor_snap(192.0f, 210.0f);   /* FUN_00435693 */
        }
        if (s_b544 > 15) {
            const int r = cs_input_poll();      /* FUN_004622d9 */
            if (r == 1) {
                s_b544 = 0;
                s_b534 = 10;
                s_b5a0 = 0;
                title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
                const int32_t *q = &s_queue[s_queue_cur * CS_QUEUE_STRIDE];
                uint8_t *o = bank ? bank + CS_ORDERS_OFF : NULL;
                for (int k = 0; o != NULL && k < 10; k++, o += 20) {
                    int32_t used;
                    memcpy(&used, o, 4);
                    if (used != 0) continue;
                    const int32_t one = 1;
                    const int16_t slot = (int16_t)q[1], kyaku = (int16_t)q[0];
                    memcpy(o, &one, 4);
                    memcpy(o + 12, &slot, 2);
                    memcpy(o + 14, &kyaku, 2);
                    memcpy(o + 4, &q[3], 4);
                    memcpy(o + 8, &q[5], 4);
                    memcpy(o + 16, &q[4], 4);
                    break;
                }
            } else if (r == 2) {
                s_b534 = 16;
                s_b544 = 0;
                s_b5a0 = 0;
                title_save_dialog_cursor_set_visible(0);   /* FUN_00435612 */
                s_cust_active[0] = 0;
            }
        }
        break;

    case 16:                                    /* declined: the customer */
        if (s_b544 == 1) {
            cs_pick_line(rec, 17, 1);
            s_cust_active[1] = 1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b534 = 17;
            s_cust_active[1] = 0;
            s_b55c = 0;
            s_b544 = 0;
        }
        break;

    case 17:                                    /* declined: Recette */
        if (s_b544 == 1) {
            cs_pick_line(0, 12, 0);
            s_cust_active[0] = 1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b534 = 13;
            s_cust_active[0] = 0;
            s_b55c = 0;
            s_b544 = 0;
        }
        break;

    default:
        break;
    }
    if (s_b5a0 != 0 && (s_in_pressed & 0x40) != 0) {
        display_menu_detail_open(1);            /* FUN_004681db(1) */
        display_menu_set_highlight(s_b5a4);     /* FUN_00468286 */
        audio_play_se_by_id(710);
    }
}

/* a dword at work + off as retail reads it (no bound: an ordinary customer's
 * "adventurer record" lands past the bank); -1 outside the work arena */
static int32_t cs_work_i32(const uint8_t *bank, int32_t off)
{
    const uint8_t *base = save_work_base();
    if (bank == NULL || bank + off < base || bank + off + 4 > base + SAVE_BANK_ARENA_BYTES)
        return -1;
    int32_t v;
    memcpy(&v, bank + off, 4);
    return v;
}

/* a b5a8 == 4 pick row back where it came from: the bag (col -1, FUN_00468d22)
 * or its display-grid cell (work +0x13898 + 80·row + 4·col) */
static void cs_order_pick_put_back(uint32_t *bankw, const int32_t *p)
{
    if (p[1] == -1)
        display_menu_inventory_return(bankw, p[0]);
    else if (bankw != NULL)
        ((int32_t *)bankw)[SAVE_BANK_FIELD_DISPLAY_GRID + p[2] * SAVE_BANK_DISPLAY_GRID_COLS + p[1]] = p[0];
}

/* FUN_00460eba: every filled pick row 1..b5dc goes back (the order refused,
 * short or walked out on).  Rows past the 5 of DAT_0730b274 would run into the
 * <S> macro buffer in retail; an order is never that large. */
static void cs_order_picks_restore(void)
{
    uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
    for (int32_t i = 1; i <= s_b5dc && i < CS_ITEMPICK_N; i++)
        if (s_item_pick[3 * i] != -1)
            cs_order_pick_put_back(bankw, &s_item_pick[3 * i]);
}

/* ── FUN_00463cfb — the b5a8==4 machine: the order customer comes back ────────
 * (a queue entry of kind 3 = an order filed by FUN_004639f5 whose days ran out
 * on time).  2 the line (<S> = the oder's plural) → 3 the pick rows: row 0
 * "done", rows 1..b5dc (DAT_0730b274 + 12·i {item, col, row}) — up / down
 * (held, 0x40000 / 0x80000 of the dword) move the cursor DAT_005c6bcc, Z on a row focuses
 * the item window (b5cc = 2); its pick leaves the bag or its stand at once
 * (the row's old item goes back); 0x40 shows a row's detail card; Z on "done"
 * → 4 with every row filled, else 17 (+ FUN_00460eba, the picks go back).
 * 4: Recette's offer; the best upgrade among the picks for an adventurer
 * (FUN_0048093f sums over the request slots it can fill) → DAT_005c6bc8; the
 * ask = the picks' price sum (oder match per pick) → 5 (all match) / 16.
 * 5 / 6 / 15 / 7 / 8 / 40 / 9 as the request machine, the budget × b5dc; a
 * sale logs every pick (FUN_00460083) and adds their grades to the closeness.
 * The hand snaps to (16, 140 + 38·(cursor − b5c8)) for 22 ticks, then slides
 * there on a move.  Disasm 0x463cfb-0x464a25. */
static void cs_order_pick_machine(void)
{
    static const float k_budget_cap = 1.2f;              /* 0x519924 */
    static const float k_scripted_floor = 0.8f;          /* 0x519470 */
    static const float k_hand_x = 16.0f, k_hand_y = 140.0f;   /* DAT_005c6c38 / 3c */
    uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
    uint8_t *bank = (uint8_t *)bankw;
    int f404 = bank && bank[CS_F404_SELL_ACTIVE_BYTE_OFF];
    int f406 = bank && bank[CS_F406_TUTORIAL_BYTE_OFF];
    int rec = g_scene_buy_current_page;                   /* ebx = &ea90[b56c] */
    int slide = 0;                                        /* [ebp-8] */

    s_b544 += 1;
    if (display_menu_detail() != 0) {                     /* FUN_004681e6 */
        if (s_in_pressed & 0x70) {
            display_menu_detail_close();                  /* FUN_004681d3 */
            if (s_b5a0 == 0) title_save_dialog_cursor_set_visible(1);   /* FUN_0043561a */
            audio_play_se_by_id(710);
        }
        return;
    }
    switch (s_b534) {
    case 2:                                     /* the order's goods */
        if (s_b544 == 1) {
            if (s_b5d8 >= 0 && s_b5d8 < g_oder.count)
                dlg_macro_set(DLG_MAC_S, g_oder.entries[s_b5d8].name_plural);   /* <S> */
            cs_pick_line(rec, 16, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_b544 = 0;
            s_cust_active[1] = 0;
            s_b5d4 = 0;
            s_b534 = 3;
            s_b5b0 = 1;                         /* → the master tick opens the item window */
            s_b5d0 = 1;
            slide = 1;
            for (int i = 1; i < CS_ITEMPICK_N; i++)
                s_item_pick[3 * i] = s_item_pick[3 * i + 1] = s_item_pick[3 * i + 2] = -1;
            s_price_cursor = 1;
        }
        break;

    case 3:                                     /* the pick rows */
        if (s_b5cc != 0) {                      /* the item window has the focus */
            const int r = display_menu_update(1);           /* FUN_00469414 */
            if (r == 3) {
                audio_play_se_by_id(323);
            } else if (r == 2) {
                audio_play_se_by_id(317);
                s_b5cc = 0;
                slide = 1;
            } else if (r == 1) {
                const int32_t h = display_menu_selected();  /* FUN_00469a9f */
                int32_t *p = &s_item_pick[3 * s_price_cursor];
                if (p[0] != -1)
                    cs_order_pick_put_back(bankw, p);
                p[0] = h;
                /* a pick from the bag leaves the row's col / row as they were: after a
                 * shelf pick on the same row it goes back to that shelf cell */
                if (h != -1 && display_menu_inventory_remove(bankw, h) == 0)   /* FUN_00469241 */
                    cs_display_grid_clear(h, &p[1], &p[2]);  /* FUN_0046002a */
                display_menu_open(1, 0);                     /* FUN_00468338 */
                stage_load_pulse_reset_counter_to_5();       /* FUN_004682e3 */
                s_b5cc = 0;
                slide = 1;
            }
            break;
        }
        if (s_b544 < 23) {
            title_save_dialog_cursor_snap(k_hand_x,
                                          (float)(38 * (s_price_cursor - s_b5c8)) + k_hand_y);
            break;
        }
        if (s_in_pressed & 0x40) {
            if (s_price_cursor > 0 && s_item_pick[3 * s_price_cursor] != -1) {
                display_menu_detail_open(0);                 /* FUN_004681db */
                display_menu_set_highlight(s_item_pick[3 * s_price_cursor]);   /* FUN_00468286 */
                title_save_dialog_cursor_set_visible(0);
                audio_play_se_by_id(710);
            }
        } else if (s_in_pressed & 0x10) {
            audio_play_se_by_id(323);
            if (s_price_cursor != 0) {
                s_b5cc = 2;
                display_menu_cursor_to_row();                /* FUN_0046939a */
            } else {
                int32_t filled = 0;
                for (int32_t i = 1; i <= s_b5dc && i < CS_ITEMPICK_N; i++)
                    if (s_item_pick[3 * i] != -1) ++filled;
                if (filled >= s_b5dc) {
                    s_b534 = 4;
                } else {
                    s_b534 = 17;
                    cs_order_picks_restore();                /* FUN_00460eba */
                }
                s_b544 = 0;
                title_save_dialog_cursor_set_visible(0);
                stage_load_pulse_set_active(0);              /* FUN_004682d0 */
            }
        } else {
            const int32_t rows = s_b5dc + 1;
            int32_t cur = s_price_cursor;
            /* DAT_073dddd4 as a dword: 0x40000 / 0x80000 = held (DAT_073dddd6) up / down */
            if ((s_in_held & 4u) != 0 && s_price_cursor > 0) {
                audio_play_se_by_id(326);
                cur = --s_price_cursor;
                if (s_price_cursor - s_b5c8 < 0) --s_b5c8;
                slide = 1;
            }
            if ((s_in_held & 8u) != 0 && cur < s_b5dc) {
                audio_play_se_by_id(326);
                cur = ++s_price_cursor;
                if (s_price_cursor - s_b5c8 > rows - 1) ++s_b5c8;
                slide = 1;
            }
            display_menu_set_highlight(cur + s_b5c8 != 0 ? s_item_pick[3 * cur] : -1);
        }
        break;

    case 4:                                     /* Recette's offer */
        if (s_b544 == 1) {
            cs_pick_line(0, 1, 0);
            s_b5d0 = 2;
            s_b5d4 = 0;
            s_cust_active[0] = 1;
            if (s_item_pick[3] != -1) {
                /* rows 2.. run FUN_0049ed12 against row 1's category and drop the
                 * result (pure) — skipped.  Then the pick with the largest stat sum
                 * that beats some request slot the customer could fill: work
                 * +0x2ceb4 + 0x6c·(b56c − 2), read for any customer (an ordinary
                 * one's lands past the eight adventurers) */
                const int32_t chara = rec - 2;
                int32_t best = 0;
                for (int32_t i = 1; i <= s_b5dc && i < CS_ITEMPICK_N; i++) {
                    const int32_t h = s_item_pick[3 * i];
                    int32_t a[4] = { 0 };
                    chara_equip_item_stats((uint32_t)h, a);
                    const int32_t sum = a[0] + a[1] + a[2] + a[3];
                    int better = 0;
                    for (int k = 0; k < 5; k++) {
                        const int32_t r = cs_work_i32(bank, 0x2ceb4 + 0x6c * chara + 4 * k);
                        if (r < 0 || !item_equip_check(chara, k, h)) continue;
                        int32_t b[4] = { 0 };
                        chara_equip_item_stats((uint32_t)r, b);
                        if (b[0] + b[1] + b[2] + b[3] < sum) better = 1;
                    }
                    if (better && best < sum) {
                        best = sum;
                        s_price_bc8 = h;
                    }
                }
            }
        }
        title_save_dialog_cursor_set_visible(0);
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_cust_active[0] = 0;
            s_b5a4 = s_item_pick[3];
            cs_set_item_macro(s_item_pick[3]);  /* FUN_004607f3 → <I> */
            {   char pix[DLG_MACRO_BUFSZ];
                snprintf(pix, sizeof pix, "%dpix", s_price_ask);
                dlg_macro_set(DLG_MAC_Y, pix); }  /* <Y> (the old ask) */
            const struct oder_entry *o = (s_b5d8 >= 0 && s_b5d8 < g_oder.count)
                                       ? &g_oder.entries[s_b5d8] : NULL;
            int32_t match = 0;
            s_price_runsum = 0;
            for (int32_t i = 1; i <= s_b5dc && i < CS_ITEMPICK_N; i++) {
                const int32_t h = s_item_pick[3 * i];
                if (h == -1) continue;
                const int slot = tables_item_find_slot_by_id(&g_item, h >> 6);
                if (slot < 0 || o == NULL) continue;     /* retail indexes record[-1] */
                if ((g_item.records[slot].attr_mask & o->attr_mask) != 0 ||
                    g_item.records[slot].category == o->attr_index) {
                    ++match;
                    s_price_runsum += g_item.records[slot].price;
                }
            }
            s_price_base = s_price_runsum;
            s_price_ask = x87_ftol(spill32((long double)s_price_runsum));
            if (match == s_b5dc) {
                s_b534 = 5;
            } else {
                s_b534 = 16;
                cs_order_picks_restore();       /* FUN_00460eba */
            }
            s_b544 = 0;
        }
        break;

    case 5:                                     /* the customer likes them */
        if (s_b544 == 1) {
            cs_pick_line(rec, 2, 1);
            s_cust_active[1] = -1;
            title_save_dialog_cursor_set_visible(0);
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b534 = 6;
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b544 = 0;
            cs_offer_up();                      /* FUN_00460161 */
            cs_digit_count();                   /* FUN_0045ff11 */
        }
        break;

    case 17:                                    /* rows left empty */
        if (s_b544 == 1) {
            s_b5c4 = 0;
            cs_pick_line(0, 2, 0);
        }
        s_cust_active[0] = 1;
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b5d0 = 0;
            s_b55c = 0;
            s_cust_active[0] = 0;
            s_b534 = 18;
            s_b544 = 0;
        }
        break;

    case 16:                                    /* not what was ordered */
    case 18:                                    /* (after rows left empty) */
        if (s_b544 == 1) {
            cs_pick_line(rec, s_b534 == 16 ? 8 : 9, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b5d0 = 0;
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b534 = 11;
            s_b544 = 0;
            s_b5a0 = 0;
        }
        break;

    case 0xf: {                                 /* decision */
        int poll = cs_input_poll();             /* FUN_004622d9 */
        if (poll != 1) {
            if (poll == 2) s_b534 = 6;
            break;
        }
        s_b538 = 0;
        if (s_b584 == 3 && !f404 && bank)
            *rs_close(bank, s_b570) -= 1;
        const float ask_f = spill32((long double)s_price_ask);
        const float budget_f = spill32((long double)(s_b5dc * cs_budget(g_scene_buy_current_page, s_b570)));
        if (!((long double)budget_f * k_budget_cap >= (long double)ask_f)) {
            s_b534 = 40;                        /* way over budget */
            if (!f404 && bank)
                *rs_close(bank, s_b570) -= 1;
        } else if (s_price_ask <= s_b574) {
            if ((long double)spill32((long double)s_price_base) * k_scripted_floor <
                    (long double)spill32((long double)s_price_ask) || !f404) {
                int16_t grades = 0;
                for (int32_t i = 1; i <= s_b5dc && i < CS_ITEMPICK_N; i++) {
                    if (s_item_pick[3 * i] == -1) continue;
                    cs_item_log_append(s_item_pick[3 * i], 0);   /* FUN_00460083(h, 0) */
                    grades = (int16_t)(grades + (s_item_pick[3 * i] & 0xf));
                }
                int grade = cs_accept_eval();   /* FUN_00460672 */
                if (!f404 && bank)
                    *rs_close(bank, s_b570) += (int16_t)(grades + (grade == 1 ? 5 : grade == 2 ? 2 : 1));
                if (cs_loyalty_latch())         /* FUN_00460e50 */
                    s_b53c = 1;
                s_b534 = 7;
            } else {
                s_b538 = 1;
                s_b534 = 8;
            }
        } else if (s_price_ask >= s_b580 && !f406) {
            s_b534 = 9;
            if (!f404 && bank)
                *rs_close(bank, s_b570) -= 1;
            cs_order_picks_restore();           /* FUN_00460eba */
        } else {
            s_b534 = 8;
        }
        if (bank && *rs_close(bank, s_b570) < 0)
            *rs_close(bank, s_b570) = 0;
        s_b544 = 0;
        s_b59c = 0;
        title_save_dialog_cursor_set_visible(0);
        break;
    }

    case 6:                                     /* the player edits the ask */
        s_cust_active[1] = 0;
        if (s_b59c == 0) s_b59c = 1;
        if (s_b544 == 1)
            cs_pick_line(0, 9, 0);
        title_save_dialog_cursor_set_visible(0);
        if ((s_in_pressed & 0x10) == 0) {
            cs_digit_edit();                    /* FUN_0045ff31 */
            break;
        }
        s_cust_active[1] = 0;
        s_b534 = 0xf;
        s_b590 = 0;
        s_b540 = 0;
        audio_play_se_by_id(323);
        title_save_dialog_cursor_snap(192.0f, (float)(s_b540 * 48) + 386.0f);
        break;

    case 7:                                     /* sold */
        if (s_b544 == 1) {
            cs_pick_line(rec, 5, 1);
            s_b5d0 = 0;
            s_cust_active[1] = -1;
        }
        if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
            break;
        s_b55c = 0;
        s_cust_active[1] = 0;
        if (!f404 && bank) {
            bankw[SAVE_BANK_FIELD_GOLD] += (uint32_t)s_price_ask;
            audio_play_se_by_id(333);
            cs_sale_commit_stats_fx(0);         /* FUN_00460d52(0) */
            cs_sale_popup_queue_build();        /* FUN_004606fc */
            cs_adventurer_equip_upgrade();      /* FUN_00460b93 */
        }
        s_b544 = 0;
        s_b5a0 = 0;
        s_b534 = 10;
        break;

    case 8:
    case 40: {                                  /* counter / over budget */
        if (s_b544 == 1) {
            int patience = cs_pushback_line();  /* FUN_00460f16 */
            s_b5c4 = 0;
            int line = (f404 && s_b538 == 1) ? 14
                     : (s_b584 != patience || f406) ? (s_b534 == 8 ? 4 : 19) : 10;
            cs_pick_line(rec, line, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c == 0 || (s_in_pressed & 0x10) == 0)
            break;
        s_b55c = 0;
        s_cust_active[1] = 0;
        if (s_b584 == cs_pushback_line() && !f406) {
            cs_order_picks_restore();           /* FUN_00460eba */
            s_b534 = 11;
            s_b544 = 0;
            s_b5a0 = 0;
            s_b5d0 = 0;
            return;
        }
        s_b534 = 6;
        s_b544 = 0;
        cs_offer_up();
        break;
    }

    case 9:                                     /* walkout */
        if (s_b544 == 1) {
            cs_pick_line(rec, 6, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b534 = 11;
            s_b544 = 0;
            s_b5a0 = 0;
            s_b5d0 = 0;
            return;
        }
        break;

    default:
        break;
    }
    if (s_b5a0 != 0 && (s_in_pressed & 0x40) != 0) {
        display_menu_detail_open(1);            /* FUN_004681db(1) */
        display_menu_set_highlight(s_b5a4);     /* FUN_00468286 */
        audio_play_se_by_id(710);
    }
    if (slide)
        title_save_dialog_cursor_slide(k_hand_x, (float)(38 * (s_price_cursor - s_b5c8)) + k_hand_y);
}

/* ── FUN_00464a26 — the b5a8==5 machine: the order came due and was missed ──
 * 2 → 7 the customer's line 18 → 11 the leave.  Disasm 0x464a26-0x464aef. */
static void cs_order_late_machine(void)
{
    s_b544 += 1;
    if (display_menu_detail() != 0) {                     /* FUN_004681e6 */
        if (s_in_pressed & 0x70) {
            display_menu_detail_close();
            if (s_b5a0 == 0) title_save_dialog_cursor_set_visible(1);
            audio_play_se_by_id(710);
        }
        return;
    }
    if (s_b534 == 2) {
        if (s_b544 == 1) {
            s_b544 = 0;
            s_b534 = 7;
        }
    } else if (s_b534 == 7) {
        if (s_b544 == 1) {
            cs_pick_line(g_scene_buy_current_page, 18, 1);
            s_cust_active[1] = -1;
        }
        if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
            s_b55c = 0;
            s_cust_active[1] = 0;
            s_b534 = 11;
            s_b544 = 0;
            s_b5a0 = 0;
        }
    }
}

/* ── FUN_00414766 — a screen-space overlay particle ───────────────────────────
 * Maps a 640×480 screen point onto the overlay plane (16.5 − x/19.5,
 * 12.4 − y/19.5, z −520) and spawns `tpl` there (FUN_00414345 mode 1).
 * Disasm 0x414766: every step spills to m32. */
static void cs_screen_particle(float x, float y, int tpl, float scale, int dur, int shape_mode)
{
    static const float k_div = 19.5f, k_x0 = 16.5f, k_y0 = 12.4f, k_z = -520.0f;
    float px = spill32((long double)k_x0 - spill32((long double)x / k_div));
    float py = spill32((long double)k_y0 - spill32((long double)y / k_div));
    scene1_overlay_spawn(NULL, px, py, k_z, tpl, scale, dur, 0, shape_mode, 1);
}

/* ── customer_service_master_tick — FUN_00462403 ─────────────────────────────
 * Run every frame while cc08==4 (once the asset-load worker has cleared b1cc).
 * Owns the per-frame timers + the arrival-anim ramp, then the b534 state switch.
 * For the scripted tutorial sell (b51c==1) the b534==1 arm dispatches the scripted
 * machine (FUN_00461c00) every frame; b534 stays 1 (the kind-machine states are
 * never entered — RE doc §3.7).  `pressed`/`held` = the engine masks DAT_073dddd4
 * /DAT_073dddd6.  PORT-DEBT tags mark the off-window branches (leave/closing/fx). */
static void cs_master_tick_body(uint32_t cur, uint32_t pressed, uint32_t held);

/* FUN_00462403, then the text-reveal side effect of the frame's speech-bubble
 * render (FUN_00466b7b → FUN_00465db4: b55c = 1 once the line is out within
 * b548): retail draws after the sim, so b55c rises in the same frame the budget
 * reaches the line's end (rd/portstate day2-shop f1144; the port's tick-head
 * replica of it ran a tick late) */
void customer_service_master_tick(uint32_t cur, uint32_t pressed, uint32_t held)
{
    cs_master_tick_body(cur, pressed, held);
    cs_dialogue_reveal_tick();
}

static void cs_master_tick_body(uint32_t cur, uint32_t pressed, uint32_t held)
{
    s_in_cur     = cur;
    s_in_pressed = pressed;
    s_in_held    = held;

    if (s_b1cc == 2)                         /* asset-load worker running → inert */
        return;

    /* the ESC "Cancelling tutorial?" skip poll (all.c:60168-60186).  Armed by
     * customer_service_esc_skip_arm (FUN_0045e6a5); poll the choice box: Yes
     * (CB_OPT0) → start the leave (b520=1, force b5b4≥0xf0 so the dissolve fires
     * this cycle), No (CB_OPT1) → clear b5e4 and resume the tutorial.  `pressed`
     * (DAT_073dddd4) is the edge retail's FUN_00434ed2 reads internally. */
    if (s_b5e4 == 1) {
        int r = choice_box_poll((uint16_t)s_in_pressed, 1);   /* FUN_00434ed2 */
        if (r != CB_OPT0) {                  /* not Yes */
            if (r == CB_OPT1) {              /* No → cancel the skip, resume */
                s_b5e4 = 0;
                s_skip_modal = 0;            /* No closes the choice box (b150=0) */
            }
            return;
        }
        if (s_b5b4 > 0xef) {                 /* Yes, dissolve counter already past */
            s_b520 = 1;
            s_b5e4 = 0;
            return;
        }
        s_b520 = 1;                          /* Yes → leave, seed the dissolve clock */
        s_b5b4 = 0xf0;
        s_b5e4 = 0;
        return;
    }

    s_b5b4 += 1;
    if (s_b53c > 0) { s_b53c += 1; if (0x4f < s_b53c) s_b53c = 0; }
    player_ctrl_companion_tick_from_cs();    /* FUN_0048a833 — Tear (0x4624a1) */
    if (s_b5d0 == 0) s_b5d4 = 0;
    else if (s_b5d4 < 0xf) s_b5d4 += 1;

    /* on-screen-customer pose timers + the dialogue REVEAL budget (all.c:60198-
     * 60234).  b278/b27c (= s_item_pick[1]/[2]) ramp each speaker's pose in
     * (0→0xf) while active / out (→0) when not; the reveal budget b548 climbs
     * 1/frame per ACTIVE speaker — but the whole block is gated on `settled`
     * (bVar12): while an INACTIVE speaker is still posing OUT (b278>0) the budget
     * is held, which is the inter-line gap retail shows between dialogue lines.
     * Settled && b5b0 → the request pick menu (FUN_00469351 + FUN_00468338). */
    {
        int settled = 1;                         /* bVar12 (init true, 60167) */
        for (int i = 0; i < 2; i++) {
            if (s_cust_active[i] == 0 && s_item_pick[1 + i] > 0) {
                settled = 0;
                s_item_pick[1 + i] -= 1;         /* b278[i] pose-out ramp down */
            }
        }
        int b59c_prev = s_b59c;
        if (s_b59c == 0 && s_b598 > 0) { s_b598 -= 1; settled = 0; }
        if (settled) {
            for (int i = 0; i < 2; i++) {
                if (s_cust_active[i] != 0) {
                    if (s_item_pick[1 + i] < 0xf) {
                        settled = 0;
                        s_item_pick[1 + i] += 1;  /* b278[i] pose-in ramp up */
                    }
                    s_b548 += 1;                  /* reveal budget +1/active speaker */
                }
            }
            if (b59c_prev > 0 && s_b598 < 0xf) s_b598 += 1;
            /* the request pick menu (0x4623xx): opens once the poses settle */
            if (settled && s_b5b0 != 0) {
                const uint8_t *bk = (const uint8_t *)save_work_dwords_at(save_work_active_slot());
                int f404_ = bk != NULL && bk[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;
                display_menu_cursor_snap_to_row();               /* FUN_00469351 */
                display_menu_open((f404_ || s_b5b0 != 1) ? 10 : 1, 1);   /* FUN_00468338 */
                s_b5b0 = 0;
            }
        }
    }

    if (s_b51c == 0 && s_b534 != 0xf && s_b58c > 0)
        s_b58c -= 1;

    /* arrival-anim ramp (0x4625a1-0x46268e): once started (b5a0>0) it climbs to
     * 0x3c; SE 0x17b on its 2nd frame.  A customer whose item sits in a special
     * display slot (b564) gets the screen sparkles: template 0x3b at a random
     * (304,128)±32 every even b5b4 from b5a0 38 on (2 LCG draws each), and one
     * template 0x3d burst at b5a0 29; neither under DAT_0438b1a0 (s_easydisp). */
    if (s_b5a0 > 0) {
        static const float k_half = 0.5f, k_spread = 64.0f, k_cx = 304.0f, k_cy = 128.0f,
                           k_scale = 0.8f;
        if (s_b5a0 >= 0x26 && s_b564 != 0 && s_b5b4 % 2 == 0 && g_s_easydisp == 0) {
            float x = spill32(((long double)rng_next_unit() - k_half) * k_spread + k_cx);
            float y = spill32(((long double)rng_next_unit() - k_half) * k_spread + k_cy);
            cs_screen_particle(x, y, 0x3b, k_scale, -1, 0);   /* FUN_00414766 */
        }
        if (s_b5a0 < 0x3c) {
            if (s_b564 != 0 && s_b5a0 == 0x1d && g_s_easydisp == 0)
                cs_screen_particle(k_cx, k_cy, 0x3d, 1.0f, -1, 0);
            if (++s_b5a0 == 2)
                audio_play_se_by_id(0x17b);
        }
    }
    /* PORT-DEBT(cs-payout-anim): the b5c0 sale-payout coin anim (post-sale). */

    /* the cc08==4 COUNTER camera (all.c:60280-60314).  Pin the lookat to the
     * fixed per-shop-tier counter target + orbit the eye, flag stage_class=1 so
     * the camera function (scene1_camera_pose_compute) uses it instead of the
     * player-follow.  (DAT_0438cc38/3c/40 — the old "cs-bubble-pos" note here —
     * is the camera EYE, not a speech-bubble position.)  Shop tier from the save
     * bank, like session_init.  v3-verified vs retail: tier-0 lookat (-3.0, 0.0),
     * eye (-3.0, 14.0). */
    {
        const uint8_t *bank =
            (const uint8_t *)save_work_dwords_at(save_work_active_slot());
        int tier = (bank != NULL)
                 ? (int)((const int32_t *)bank)[SHOP_DISPLAY_TIER_SELECTOR] : 0;
        scene1_camera_cs_counter_cam(tier);
    }

    /* <C>-pause continue (all.c:60318-60324): a <C>-tagged line is fully revealed
     * (b558==1, b55c) and Z pressed → switch the active pointer to the post-<C>
     * tail (b41c) and restart the reveal (b548=0). */
    /* Sale EXP-popup timeline (engine all.c:60257-60277, runs every master
     * tick before the leave gate).  b5c0 counts frames from 1; queue entry
     * i's display counter (DAT_0730b304[i]) advances while b5c0 > i·0x3c
     * (staggered 60-frame windows); once b5c0 > b5bc·0x3c the queue closes
     * (b5c0=0) and MERCHANT EXP (bank 0xb0fd, DAT_0450fb8c) += the closing
     * type-3 TOTAL — the value the merchant-level bar fill animates toward
     * (viewer note #19).  This clear is also what opens the b520 leave
     * dissolve gate below (b5c0==0). */
    {
        int32_t qlen = s_b5bc;
        if (s_b5c0 > 0) {
            s_b5c0 += 1;
            int32_t t = s_b5c0;
            for (int i = 0; i < qlen; i++) {
                if (i * 0x3c < t)
                    s_popup_disp[i] += 1;
            }
            if (qlen * 0x3c < t) {
                s_b5c0 = 0;
                uint32_t *bankw = save_work_dwords_at(save_work_active_slot());
                if (bankw && qlen > 0)
                    bankw[SAVE_BANK_FIELD_MERCHANT_EXP] +=
                        (uint32_t)s_popup_val[qlen - 1];
            }
        }
    }

    if (s_b558 == 1 && s_b55c != 0 && (s_in_pressed & 0x10)) {
        s_b270 = s_line_tail;
        s_b548 = 0;
        s_b558 = 0;
        s_b55c = 0;
        return;
    }

    if (s_b520 != 0) {
        /* leave/dissolve → free-roam (all.c:60325-60396).  Reached by the ESC
         * skip (b5e4 Yes) and the live customer's f406 close.  Phase 1 = kick the
         * tile-dissolve once the dissolve clock (b5b4) is past 0xf0; phase 2 =
         * wait for it, then restore free-roam (cc08=1) + clear the sale flags. */
        if (s_b5c0 == 0 && s_b5b4 > 0xf0 && s_b520 == 1) {
            fade_phase1_start(0, 0x5a);      /* FUN_004526f5(0, 0x5a) tile-dissolve-out */
            s_b520 = 2;
        }
        if (!fade_is_done())                 /* FUN_004528b3 — still dissolving */
            return;
        /* dissolve complete (all.c:60334-60395).  The Recette hop-down player
         * reposition + the free-roam camera-class reset (both below) ARE now ported
         * — they fix the post-tutorial WRAP-UP camera (note #9, RE §18.3: retail
         * free-roams the CONV_POSE cutscene off the repositioned player, the port had
         * left the stale cc08==4 counter cam).  PORT-DEBT(cs-leave-restore) still
         * defers the render/anim rest: FUN_0048439a (3D scene), FUN_00473332,
         * the player octant DAT_056dab00 + DAT_056db05c/048 of the fb88<4 arm.
         * FUN_0045e028 and the shop-FULL (fb88>=4) branch are ported below.
         * FUN_0046f892 (the cs-NPC array reset) despawns the SERVED customer so
         * it no longer roams through the day-end CONV_POSE cutscene (viewer
         * notes #24/#25; RE §21.33). */
        s_cs_active = 0;                     /* DAT_0438b7b0 = 0 */

        /* FUN_0046f892 (all.c:60337 — retail order b7b0=0 → FUN_00473332 →
         * FUN_0046f892 → fb88++) — reset the in-shop customer-NPC array so the
         * served customer despawns on THIS leave-dissolve-complete frame, exactly
         * when retail's does.  RNG-neutral (no LCG draw — just cap=0 + every slot
         * ACTIVE=-1 + counters=0), so the verified day-end rng stream is
         * unperturbed; it only clears the render.  Without it the customer's
         * bright billboard (tex 747d) + contact shadow (tex 16d2) kept drawing
         * through the whole day-end cutscene (notes #24/#25). */
        scene1_customer_npc_reset();         /* FUN_0046f892 */
        {
            uint8_t *bank = (uint8_t *)save_work_dwords_at(save_work_active_slot());
            if (bank == NULL)
                player_ctrl_cc08_enter_freeroam();
            if (bank != NULL) {
                /* Engine FUN_00462403 L60338-60340: on a real transaction
                 * (f404==0, which includes the tutorial walnut-bread sale)
                 * advance the integer shop-time DAT_0450fb88[slot] by one
                 * (morning→evening→night).  This is the DRIVER of the day-end
                 * dusk tint: sim_step_a's clock-phase ease then sweeps toward
                 * the new target and maplight mode-3 warms the scene (RE §21.32;
                 * ground truth: shoptime 1→2 here, clock eases 1→2).  Read f404
                 * BEFORE the clear below (retail order preserved).  The paired
                 * FUN_0045e028 clears the per-period event-checked bytes. */
                if (bank[CS_F404_SELL_ACTIVE_BYTE_OFF] == 0) {
                    ((int32_t *)bank)[SAVE_BANK_FIELD_CLOCK_TARGET] += 1;
                    shop_period_events_clear(bank);           /* FUN_0045e028 */
                }

                /* The 4th period of the day ends the shop day (all.c:65560-65565):
                 * shop-time = 4, then the night sequence — b4e0 = 1 + the house
                 * re-layout FUN_0048526d (scene1_day_close.c).  No cc08 = 1 /
                 * hop-down seat here: FUN_0048526d seats the actors itself. */
                if (((int32_t *)bank)[SAVE_BANK_FIELD_CLOCK_TARGET] >= 4) {
                    ((int32_t *)bank)[SAVE_BANK_FIELD_CLOCK_TARGET] = 4;
                    day_close_begin();
                } else {
                /* the facing up the room: db05c = −yaw, dab00 its octant
                 * (0x4629d7: fld yaw; fchs; fstp; fld; fadd yaw; fadd π/8;
                 * fdiv 2π; fmul 8; fadd 8; __ftol & 7) */
                {
                    static const float k_pi8 = 0.39269909262657166f, k_2pi = 6.2831854820251465f, k8 = 8.0f;
                    PW(0x56db05cu).f = spill32(-(long double)g_scene1_camera_yaw);
                    g_party.rec[0][6] = x87_ftol(((long double)PW(0x56db05cu).f + g_scene1_camera_yaw + k_pi8)
                                                 / k_2pi * k8 + k8) & 7;
                }
                player_ctrl_cc08_enter_freeroam();   /* DAT_0438cc08 = 1 */

                /* Recette hop-down reposition (all.c:60349-371, the fb88<4 arm).
                 * Read f404 BEFORE the clear below (retail order).  Sets the
                 * free-roam camera CENTER (stage_class=0 at the block end) so the
                 * wrap-up cutscene follows Recette, NOT the fixed counter target.
                 * The HOUSE free-roam clamp caps bias_z at 1.0 (scene1_camera.c:214),
                 * so Z only places the sprite; X is the visible camera center
                 * (sale/tutorial → -1.5, matching the measured retail wrap-up eye). */
                {
                    int sale = bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;   /* f404, pre-clear */
                    int tier = (int)((const int32_t *)bank)[SHOP_DISPLAY_TIER_SELECTOR];
                    if (tier < 3) {
                        g_scene1_player_pos[0] = sale ? -1.5f : 0.8f;     /* 0xbfc00000 / 0x3f4ccccd */
                        g_scene1_player_pos[2] = 9.0f;                     /* 0x41100000 */
                    } else {
                        g_scene1_player_pos[0] = sale ? 9.2f : 11.5f;      /* 0x41133333 / 0x41380000 */
                        g_scene1_player_pos[2] = 16.9f;                    /* 0x41873333 */
                    }
                    /* Mid-day news break (all.c:60356-60360, the f404==0
                     * arm): from day 9 a served customer has a 1-in-3
                     * chance of a fresh newspaper edition + ticker.  The
                     * day gate short-circuits BEFORE the rng draw, so the
                     * tutorial traces (day ≤ 2) stay bit-identical.
                     * FUN_00436623: findings/news-daily-RE.md. */
                    if (!sale &&
                        ((const int32_t *)bank)[SAVE_BANK_FIELD_SHOP_DAY] > 8 &&
                        rng_next15() % 3u == 0) {
                        news_daily_update(bank);
                        g_news_ticker_timer = 1;   /* DAT_0438b92c = 1 */
                    }
                }
                player_ctrl_set_db048(0);            /* DAT_056db048 = 0 (0x462ac1) */
                }
                if (bank[CS_F406_TUTORIAL_BYTE_OFF] != 0) {    /* all.c:60381-384 */
                    bank[CS_F406_TUTORIAL_BYTE_OFF] = 0;
                    bank[CS_F402_BYTE_OFF] = 1;
                }
                if (bank[CS_F404_SELL_ACTIVE_BYTE_OFF] == 1) { /* all.c:60385-392 */
                    bank[CS_F404_SELL_ACTIVE_BYTE_OFF] = 0;
                    if (bank[CS_F405_BYTE_OFF] == 0) {
                        bank[CS_F3FF_BYTE_OFF] = 0;
                        bank[CS_F400_DISPLAY_SUPPRESS_OFF] = 1;
                    }
                    bank[CS_F405_BYTE_OFF] = 0;
                }
            }
        }
        fade_phase_out_start(0, 0x1e);       /* FUN_0045281c(0, 0x1e) fade-IN */
        scene1_camera_set_freeroam_class();  /* DAT_0438b4e8 = 0 (all.c:60394) — drop the
                                              * cc08==4 counter cam so the wrap-up cutscene
                                              * + free-roam use the player-follow camera
                                              * (note #9, RE §18.3).  Retires the camera part
                                              * of PORT-DEBT(camera-hint-b4e8). */
        return;
    }

    if (s_b534 != 0) {
        const uint8_t *bank =
            (const uint8_t *)save_work_dwords_at(save_work_active_slot());
        int f404 = (bank != NULL) && bank[CS_F404_SELL_ACTIVE_BYTE_OFF] != 0;
        int f406 = (bank != NULL) && bank[CS_F406_TUTORIAL_BYTE_OFF] != 0;

        if (s_b534 == 1) {
            if (s_b51c != 0) {
                s_b544 += 1;
                if (s_b544 == 1) { s_b600 = 0; s_b604 = 0; s_b608 = 0; }
                cs_scripted_tick();           /* FUN_00461c00 (the scripted sell) */
                return;
            }
            /* live greeting (all.c:60409-60425): the first real customer greets via
             * the line picker, then Z (after the line reveals) → b534=2 (the live
             * machine).  ea70 (cust_active[0]) is held while waiting so the reveal
             * runs the next frame, like retail. */
            s_b544 += 1;
            if (s_b544 == 1)
                cs_pick_line(0, 0, 0);        /* FUN_00460a1a(&ea90,0,0) */
            if (s_b55c == 0)               { s_cust_active[0] = 1; return; }
            if ((s_in_pressed & 0x10) == 0){ s_cust_active[0] = 1; return; }
            s_cust_active[0] = 0;
            s_b534 = 2;
            /* The held cancel-prompt b150 (s_skip_modal) closes 1f LATER, on the
             * first b534==2 frame in cs_live_machine — NOT inline here.  Retail's
             * b534 1→2 (all.c:60409-425) has NO FUN_00435612; retail clears b150 via
             * the choice-box system the frame AFTER the greeting advances, so its
             * PAUSE_CLOSE lands ON the b534==2 frame.  Clearing inline here fired the
             * port's PAUSE_CLOSE 1f early ⇒ the frame-relative offer-Z + the L90
             * {rngseed} re-pin both applied 1f early ⇒ wrong variant/offer (RE §21.11.2). */
            s_b544 = 0;
            s_b55c = 0;
            return;
        }
        if (s_b534 == 0x1e) {
            /* 30 — Caillou's reagent quest sold (IDA 66103..66129; cs_story_item_quest set
             * the ask): b530 counts up to 32, then on the first tick the <I> / <Y> macros,
             * line 8, the ask paid in, SE 333; A on a shown line ends the visit (b534 0, b524 0). */
            int at32 = s_b530 == 32;
            if (s_b530 < 32) at32 = ++s_b530 == 32;
            if (!at32) return;
            s_b544 += 1;
            s_cust_active[0] = 1;
            if (s_b544 == 1) {
                cs_set_item_macro(s_b5a4);                 /* FUN_004607f3 (the b534 30 string) */
                char pix[DLG_MACRO_BUFSZ];
                snprintf(pix, sizeof pix, "%dpix", s_price_ask);
                dlg_macro_set(DLG_MAC_Y, pix);
                cs_pick_line(0, 8, 0);                     /* FUN_00460a1a(ea90, 8, 0) */
                uint32_t *bw = save_work_dwords_at(save_work_active_slot());
                if (bw) bw[SAVE_BANK_FIELD_GOLD] += (uint32_t)s_price_ask;
                audio_play_se_by_id(333);
            }
            if (s_b55c != 0 && (s_in_pressed & 0x10) != 0) {
                s_b55c = 0;
                s_cust_active[0] = 0;
                s_b534 = 0;
                s_b524 = 0;
            }
            return;
        }
        if (s_b534 == 10) {                   /* 0xa — "thank you" line (60461-60478) */
            s_b544 += 1;
            if (s_b544 == 1)
                cs_pick_line(0, 5, 0);        /* FUN_00460a1a(&ea90,5,0) */
            if (s_b55c == 0)               { s_cust_active[0] = 1; return; }
            if ((s_in_pressed & 0x10) == 0){ s_cust_active[0] = 1; return; }
            s_cust_active[0] = 1;
            s_b534 = 0xc;                     /* → closing */
            s_b544 = 0;
            s_b55c = 0;
            return;
        }
        if (s_b534 == 0xb) {                  /* 0xb — leave/dissolve dialogue (60480-60515) */
            if (!f404 || s_b51c != 0) {
                s_b52c -= 1;
                s_cust_active[0] = 0;
            } else {
                s_b544 += 1;
                if (0x14 < s_b544) { s_b544 = 0; s_b534 = 0x14; s_b5b8 = 1; }
            }
            s_b5c4 = 0;
            if (s_b52c < 1) {
                s_b544 += 1;
                s_b52c = 0;
                if (s_b544 == 1)
                    cs_pick_line(0, 3, 0);    /* FUN_00460a1a(&ea90,3,0) */
                if (s_b55c != 0) {
                    if (s_in_pressed & 0x10) {
                        s_cust_active[0] = 0;
                        s_b534 = 0xd;
                        s_b544 = 0;
                        s_b55c = 0;
                        return;
                    }
                    s_cust_active[0] = 1;
                    return;
                }
                s_cust_active[0] = 1;
                return;
            }
            s_b5c4 = 0;
            return;
        }
        if (s_b534 == 0x15) {                 /* 0x15 — queue-advance countdown (60517-60525) */
            s_b52c -= 1;
            s_cust_active[1] = 0;
            if (0 < s_b52c)
                return;
            s_b52c = 0;
            /* falls to the common tail (idle reset) */
        } else if (s_b534 == 0x14) {          /* 0x14 — queue-advance dialogue (60527-60562) */
            s_b544 += 1;
            s_cust_active[1] = 1;
            if (s_b544 == 1) {
                int line_id;
                if (s_b5b8 == 0) {
                    line_id = (s_b528 == 2) - 4;   /* -4 normal, -3 if b528==2 */
                } else {
                    s_b528 -= 1;
                    s_b318 -= 1;
                    s_b5b8 = 0;
                    line_id = -2;
                }
                /* load the conclusion / next-customer line by NEGATIVE id
                 * (all.c:60540-60549): scan g_tuto[fileidx]'s 200 records for
                 * id==line_id, load its text via cs_dialogue_line_setup (which
                 * runs the <C> page split) — e.g. tuto1 id -4 = "Expertly done.
                 * If you ever wish to practice again, simply ask me<C>any time we
                 * are in the shop." (retires PORT-DEBT(cs-queue-line)). */
                const struct tuto_record *qr =
                    &g_tuto[s_price_fileidx * TUTO_CONSUMER_STRIDE];
                for (int qi = 0; qi < TUTO_CONSUMER_STRIDE; qi++) {
                    if (qr[qi].id == line_id) {
                        cs_dialogue_line_setup(qr[qi].text, 1, 0);  /* FUN_0046098f(text,1,0) */
                        break;
                    }
                }
            }
            if (s_b55c == 0)
                return;
            if (s_in_pressed & 0x10) {
                s_cust_active[0] = 0;
                s_b534 = 0x15;
                s_b544 = 0;
                s_b55c = 0;
                return;
            }
            return;
        } else if (s_b534 != 0xc && s_b534 != 0xd) {
            /* the b5a8 transaction dispatch (all.c:60563-60588) for the live states
             * (2/6/0xf/7/8/9).  b5a8==2 = the SELL machine FUN_004658ab.
             * b5a8==0 = the customer-sells machine FUN_00465372, 1 = the
             * request machine FUN_00464af0.
             * 3 = the order machine FUN_004639f5, 4 / 5 = the order's return
             * FUN_00463cfb / the missed order FUN_00464a26. */
            if (s_b5a8 == 2) {
                cs_live_machine();            /* FUN_004658ab */
                return;
            }
            if (s_b5a8 == 0)
                cs_buy_machine();             /* FUN_00465372 */
            else if (s_b5a8 == 1)
                cs_oder_machine();            /* FUN_00464af0 */
            else if (s_b5a8 == 3)
                cs_delivery_machine();        /* FUN_004639f5 */
            else if (s_b5a8 == 4)
                cs_order_pick_machine();      /* FUN_00463cfb */
            else if (s_b5a8 == 5)
                cs_order_late_machine();      /* FUN_00464a26 */
            return;
        } else {                              /* 0xc / 0xd — closing (all.c:60590-60662) */
            int cVar1 = f404;
            if (cVar1 == 0 || s_b51c != 0)
                s_b52c -= 1;
            if (0 < s_b52c) {
                if (cVar1 == 0)    return;
                if (s_b51c != 0)   return;
            }
            if (cVar1 == 0 || s_b51c != 0)
                s_b52c = 0;
            if (s_b534 == 0xc) {
                s_b544 += 1;
                if (s_b51c != 0) {            /* SCRIPTED tutorial close (ported earlier) */
                    s_b51c = 0;
                    s_b524 = 0;
                    s_b534 = 0;
                    s_b55c = 0;
                    return;
                }
                /* live-customer close (60614-60661): show the close line, Z →
                 * queue-advance (f404) or idle (!f404); f406 → leave/dissolve. */
                s_cust_active[0] = 1;
                if (s_b544 == 1) {
                    /* all.c:60616-60626: set the <I> item-name + <Y> "%dpix"
                     * dialogue macros the close line ("Yay! I sold <I> for <Y>!"
                     * = recette msg08) expands.  uVar18 = the close line type by
                     * transaction kind (all.c:60627-60635).
                     * PORT-DEBT(cs-close-fx): the gold banner + DAT_0438b150
                     * pause FX remain (they don't move the b534 state). */
                    cs_set_item_macro(s_b5a4);             /* FUN_004607f3(b5a4) → <I> */
                    {   char pix[DLG_MACRO_BUFSZ];
                        snprintf(pix, sizeof pix, "%dpix", s_price_ask);  /* "%dpix" b5c6bb8 */
                        dlg_macro_set(DLG_MAC_Y, pix); }   /* → <Y> sale price */
                    int close_line = (s_b5a8 == 3) ? 0xb
                                   : (s_b5a8 == 0) ? 7 : 8;
                    cs_pick_line(0, close_line, 0);  /* FUN_00460a1a(&ea90,uVar18,0) */
                }
                if (s_b55c == 0)
                    return;
                if ((s_in_pressed & 0x10) == 0)
                    return;
                if (!f404) {
                    s_b534 = 0;
                } else {
                    s_b544 = 0;
                    s_b534 = 0x14;            /* → queue-advance the next customer */
                }
                if (!f406) {
                    s_cust_active[0] = 0;
                    s_b524 = 0;
                    s_b55c = 0;
                    return;
                }
                s_cust_active[0] = 0;
                s_b520 = 1;                   /* f406 → leave/dissolve to free-roam */
                s_b524 = 0;
                s_b55c = 0;
                return;
            }
            /* b534 == 0xd: falls to the common tail */
        }

        /* common tail (all.c:60665-60668): reset to idle. */
        s_cust_active[0] = 0;
        s_b524 = 0;
        s_b534 = 0;
        return;
    }

    cs_idle_tick();
}

/* ── customer_service_reset — clear the whole state block (test hook / BSS) ──── */
void customer_service_reset(void)
{
    for (int i = 0; i < (int)(sizeof s_queue / sizeof s_queue[0]); i++) s_queue[i] = 0;
    for (int i = 0; i < CS_ROSTER_PERM_N; i++) s_roster_perm[i] = 0;
    for (int i = 0; i < CS_ELIGIBLE_N; i++) s_eligible[i] = 0;
    for (int i = 0; i < 100; i++)
        s_cand_extra[i] = s_cand_kyaku[i] = s_cand_flag[i] = s_cand_score[i] = 0;
    for (int i = 0; i < (int)(sizeof s_item_pick / sizeof s_item_pick[0]); i++) s_item_pick[i] = 0;
    s_cust_active[0] = s_cust_active[1] = 0;
    s_queue_count = 0;
    s_b318 = s_b51c = s_b520 = s_b524 = s_b528 = s_b52c = s_b530 = s_b534 = 0;
    s_b538 = 0;
    s_b53c = s_b558 = s_b564 = s_b568 = s_b58c = s_b590 = s_b594 = s_b598 = 0;
    s_b59c = s_b5a0 = s_b5ac = s_b5b0 = s_b5b4 = s_b5b8 = s_b5bc = s_b5c0 = 0;
    s_b5c4 = s_b5c8 = s_b5cc = s_b5d0 = s_b5d4 = s_b5e4 = s_skip_modal = 0;
    s_b540 = s_b544 = s_b548 = s_b54c = s_b550 = s_b55c = s_b560 = s_b570 = 0;
    s_b270 = NULL;
    s_line_buf[0] = s_line_tail[0] = '\0';
    s_ac70[0] = s_ac80[0] = '\0';
    s_b2fc = s_b5d8 = s_b5dc = 0;
    s_b5a4 = s_b600 = s_b604 = s_b608 = 0;
    s_b574 = s_b57c = s_b580 = s_b584 = s_b588 = 0;
    s_b1cc = 0;
    s_csload_hold = 0;             /* {csloadpin} bracket counter (pin itself persists) */
    s_in_cur = s_in_pressed = s_in_held = 0;
    s_b5a8 = -1;
    g_scene_buy_current_page = 0;          /* DAT_0730b56c */
    s_price_fileidx = s_price_bb4 = s_price_ask = s_price_runsum = 0;
    s_price_base = s_price_bc4 = s_price_bc8 = s_price_cursor = 0;
    s_equip_hint_slot = -1;   /* .data init; retail never resets it (no writer ported) */
    s_cs_active = 0;
}

/* ── host-test seams — drive the LIVE machine's b534==0xf decision arm
 * (FUN_004658ab) directly, bypassing the session/arrival plumbing. ────────── */
void customer_service_live_haggle_state_for_test(int32_t b534, int32_t b584,
        int32_t b570, int32_t b590, int32_t offer, int32_t ask, int32_t base,
        int32_t haggle_floor, int32_t fair)
{
    s_b534 = b534; s_b584 = b584; s_b570 = b570; s_b590 = b590;
    s_b574 = offer; s_price_ask = ask; s_price_base = base;
    s_b580 = haggle_floor; s_b588 = fair;
    s_b5a8 = 2;                    /* the SELL machine kind */
    s_b540 = 0;                    /* Yes row selected */
}
void customer_service_live_machine_tick_for_test(uint32_t pressed)
{
    s_in_pressed = pressed;
    cs_live_machine();
}
void customer_service_cand_extra_set_for_test(int idx, int32_t v)   /* d564 */
{
    if (idx >= 0 && idx < 100) s_cand_extra[idx] = v;
}
int32_t customer_service_b53c(void) { return s_b53c; }
int32_t customer_service_pushback_line_for_test(void) { return cs_pushback_line(); }
int     customer_service_kind_select_for_test(void) { return cs_kind_select(); }
void    customer_service_set_queue_for_test(int idx, int32_t kyaku, int32_t item_slot, int32_t kind)
{
    if (idx >= 0 && idx < CS_QUEUE_ENTRIES) {
        s_queue[idx * CS_QUEUE_STRIDE + 0] = kyaku;
        s_queue[idx * CS_QUEUE_STRIDE + 1] = item_slot;
        s_queue[idx * CS_QUEUE_STRIDE + 2] = kind;
        s_roster_perm[idx] = idx;
        s_b318 = idx;
    }
}
void customer_service_adventurer_equip_upgrade_for_test(int32_t kyaku, int32_t item_handle)
{
    g_scene_buy_current_page = kyaku;
    s_b5a4 = item_handle;
    s_price_bc8 = -1;
    cs_adventurer_equip_upgrade();
}
void customer_service_set_equip_hint_slot_for_test(int32_t slot)
{
    s_equip_hint_slot = (slot >= 0 && slot < 5) ? slot : -1;
}
int32_t customer_service_b5a4_for_test(void) { return s_b5a4; }
