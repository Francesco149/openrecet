# Mod loader S17: floor drops, the enemy HP plate, the companions' billboards, world → screen (2026-11-29)

Retail facts for the rebalance mod's dungeon rows 4.1 (Recette and Tear out of the way), 4.2 (drop labels), 4.3
(boss bar). Evidence: IDA (`all_ida.c` line numbers), `objdump` of `recettear.unpacked.exe` for call-site VAs, live
`rd` reads on `dungeon1-charme` (run `s17`, Windows-native session; pictures = real-device replays,
`rd look`). Nothing here was run under the loader yet.

## Floor drops = record table C

- **Table** `0x6956cb0`, **200 slots × 0x94** (end `0x695e050`); free = type `+0x28` == −1. Allocators
  `0x44aef0` (one slot, state 2), `0x44af50` (n slots, state 0; scans only the first 136 when type ≤ 6) via the
  wrappers `0x44b0f3` (+N rolled) / `0x44b12f` (+N given). Tick `0x44284b` (from the dungeon tick `0x442cef`).
  Port: `src/scene1_records_c_tick.h` / `_spawn.h` (slot dwords). [IDA 48694–48760; probe]
- **Fields** (byte offsets): `+0 / 4 / 8` pos x y z (f32; y = ground at rest), `+0xc..14` velocity, `+0x28` type,
  `+0x2c` age, `+0x30` scale (1.0), `+0x38` **unappraised bit**, `+0x3c` **+N (0..4)**, `+0x40` state
  (0 falling / bouncing, 1 at rest, 2 "pickup bob": rises and goes into the bag by itself at age 0x78), `+0x44` EXP
  value kind, `+0x58` ground y, `+0x90` aux.
- **Type**: 0..3 = EXP orbs (pass C draws them; auto-taken within 1.5 once older than 30 ticks, despawn at age 240);
  **≥ 7 = an item, id = type − 7**. Bag handle on pickup = `(type − 7) << 6 | unappraised << 4 | +N`
  (`0x484dd1`, 94523) = ENGINE-MAP's item handle. Items at rest never despawn (only the floor change clears the
  table, `0x40f64b`).
- **Render bound** `0x76b968` = 1 + the highest used slot, recomputed by the dungeon 3D pass `0x459dfd` (58680) —
  a render-side value; a mod should scan all 200 slots.
- **Probe** (`dungeon1-charme`, 14F): f59532 slot 13 spawns type **3117** (item 3110, +2, appraised), state 0;
  f59588 state 1 (at rest); f59660..59692 `0x56dae40` = 13 (in reach, 1.4 from the leader); taken ≈ f59696 after an
  A press; f58460 slot 0 type 209 (item 202) state 2 = a chest's item rising (no lying phase).

### Created by

- Enemy death `0x42e1a6` (29660–29850): EXP orbs + at most one item through `0x44b0f3` at the actor's hit point
  `+0x3e4..ec`, e1 (unappraised) = `rand & 1` unless merchant level + 1 ≥ the item's byte `+0x47` (record), +N rolled
  by `0x44af50` (50 / 20 / 15 / 10 / 5 % for +0..+4, not for ids 3200..3299 — port header).
- Hits `0x42e791` (EXP orbs per damage, aux 1). Floor-99 orbs `0x44f13d` / `0x44ecc4`.
- Items thrown away from the pause: `0x48b850` → `0x44b12f(party, leader pos, id + 7, 1, 0.7, unappraised, 0, +N)`
  (port `dungeon_party.c` 3156).
- **Chests do not drop**: `0x43824b` (chest roll, from `0x42353c` / `0x43865e`) spawns one state-2 record via
  `0x44aef0` that commits itself to the bag at age 0x78 (`0x44284b` → `0x484dd1`). Breakables: none found that use
  table C.

### Picked up

- `0x48cbf6` (100535, port `party_pickups`): every tick, orbs within 1.5 are taken; the **nearest item (type ≥ 4,
  state ≠ 2) within 1.5 of the leader** (3D distance to `0x56da1d8`) is marked in **`0x56dae40`** (−1 none). With
  the auto-pickup flag `0x56db084` it is taken at once; otherwise the pick action (A near it: `0x48cdcc` state 11,
  tick 6 / `0x48d5d6`) calls `0x484e97`, which takes it (`0x484dd1`) unless the bag is full (`0x484e45`, counts the
  bag + state-2 records) — then a "bag full" notice is placed at the projected position of party slot 2.
- Retail's own highlight: pass D draws the `0x56dae40` item bigger (scale 0.02688 vs 0.0192) with a pulsing colour.

### Drawn by

- `0x4161c7` pass D (14270–14345), called from `0x459dfd` after the walker `0x4552d0`: per item record a billboard
  quad (verts x ±32, y −4..60 at scale 0.0192 → about 0.6 wide, top ≈ 1.15 above the record's y; 1.6 when
  selected) with the item's icon cell (unappraised → cell 0), alpha = 32·(age − 30) while state 2. A label anchor at
  record y + 1.3 clears the icon (tune by eye).

### Name and "seen"

- Name: ENGINE-MAP Items (`0x4681f6(id)` → slot, record `+0x4a`; unappraised shows the `???` record).
- Encyclopedia flag (ENGINE-MAP; `world.lua` `encyclopedia.seen(id)`) is set by `0x49126b` only through
  `0x468d22` = **adding an item to storage** (13 callers: guild departure, dungeon exit `0x48f931`, shop…) — **not**
  on a dungeon pickup (`0x484dd1` → bag only). So an item picked earlier in the same trip still reads "not seen"
  until the trip ends: a "new" mark should also test the bag `0x438b5ec` (size `0x5c5a98`) for the id.

## World → 640×480 virtual screen

- **`0x490c78(float x, float y, float z, float out[3])`** (cdecl, pure apart from reading the device viewport):
  `out[0]` = x, `out[1]` = y on the 640×480 virtual screen, `out[2]` = (int) view-space z (**< 0 = in front**;
  `0x485016` rejects `out[2] >= 0` or x outside 0..640). It calls `0x490d29`: view `0x73de29c` (LookAtRH),
  projection `0x73de2dc` (whatever was set last), `x = 320 − sx·vx/vz`, `y = sy·vy/vz + 240`,
  `sx, sy` = `0x95d37c8/cc` (579.41 = 1.8107·320 = 2.4142·240 at fov 45, 4:3). [IDA 103534–103600]
- The loader's widescreen hook sits on `0x490d29`'s only call (inside `0x490c78`), so an ffi call of `0x490c78`
  gets the Hor+ correction for free. Call it in the render (the view is rebuilt per frame by the pose step in
  `0x45bbf9`); the HUD itself uses it there (`0x407cac`, `0x409925`, `0x484e97`).
- **Checked against a picture** (`dungeon1-charme` f65000, `rd look` 1024×768 = ×1.6): the recipe on the live
  matrices puts Charme (−39.32, 0, −35.82) at (291, 164) (picture feet ≈ (291, 159)), Louie (−41.80, 0, −42.68)
  at (344, 283) (≈ (347, 281)), Recette (−27.97, 0, −41) at (38, …) (≈ 37.5).

## Where a label pass goes

- Scene 1 (house and dungeon) render in `0x4547ab`: `0x45bbf9` (3D; dungeon pass `0x459dfd`) → **`0x40a765`** (HUD)
  → `0x417504` → `0x45404b` → `0x40c962` (call sites `0x4549f8/ff`, `0x454a2a/31`, `0x454a6d/74`, `0x454a9f/a6`).
- Inside `0x40a765`: `0x49065b` (`0x40a784`), 2D state `0x49b425` (`0x40a797`), the HUD slide bars, `0x40c4eb`
  (`0x40a9b6`), then **house `0x409925` at `0x40a9d1`** (`*0x68dd2f0 == 0`) / **dungeon `0x407cac` at
  `0x40a9e0`** (`*0x68dd2f0 >= 1`: minimap, enemy HP plate, chain counter, EXP fans). A **pre-hook on the call at
  `0x40a9e0`** = after the 3D scene, 2D states set, before every dungeon HUD piece — the place for drop labels and a
  boss bar (a post-hook there = over the minimap / plate).

## Enemy HP plate (`0x407cac`, all_ida.c 6389–6480)

- Shown while **`0x438b908` > 0** for actor **`0x438b904`**. Set by the player-hit arm of `0x43865e` (39461:
  `904 = actor, 908 = 180` on every hit that lands), decremented once per world tick in `0x442cef` (45097), zeroed
  at stage load `0x436f97`. Nothing else reads them → writing them is display-only.
- Pieces (virtual px, y0 = `−128·0x438b1dc`, the HUD slide: 1 during a boss intro = off screen, 0 in play):
  ene_hp2 (`0x73cc910`) bar back src (56,148)–(263,167) at (416, y0+20) 207×19; fill src (56,84)–(263,103) width
  207·(`+0x430` bar ÷ max(`+0x434`, 1)); plate src (0,0)–(280,64) at (360, y0); the enemy's mini icon
  `0x73ac878[4·type]` 64×64 at (364, y0−4); "Lv" src (0,192)–(24,216) at (404, y0+32) + level digits
  (`+0xae0` + 1, cap 99) at 418 + 12·i; "HP" (hpmp_base `0x73cc920` src (199,432)–(247,456)) at (456, y0+40) and
  `0x406c64(488, y0+40, hp, max)` digits. `+0x430` eases toward `+0x42c` (2 % per tick).
- **Probe**: f65000 plate on Charme, actor 0, "LV10 HP 255/280" (`908` = 122). Before her first hit (intro, AI
  state 8 until ≈ f64900) `908` = 0 → no plate.
- **Always-on boss bar, two ways**: (a) each tick keep `0x438b904` = the boss slot and `0x438b908` ≥ 2 (retail draws
  it, slide and widescreen anchoring included; a minion hit takes the plate for 180 ticks unless the mod overrides);
  (b) draw a second plate itself from the same atlas pieces at the `0x40a9e0` site (e.g. lower, so the native plate
  keeps showing the last-hit minion).

## Boss floor / boss actor

- **Boss floor** `0x4319d6()` (pure, globals only): d0 f4, d4 f29 / f99, else a checkpoint floor (`0x43195d`: floor
  % 5 == 4; d5 floor ≥ 29) whose enemylist section holds a boss-class type.
- **Boss-class type** `0x431990(type)` (pure): 23..25, 27, 28, 41, 43, 49, 54, 55, 59..73. The boss is normally
  actor 0 (first allocation; `boss-floor-common.md`); pairs / triples take the next slots, minions are other types.
- The enemy-record flag `0x5c23f0 + type·0x68 + 0x20` is **not** a boss test: 0 for Charme (type 25) [probe].
  `+0xb20` / `+0xb54` are per-boss AI flags (0 on Charme) — not a test either.
- HP `+0x42c`, displayed bar `+0x430`, max `+0x434`, level `+0xae0`, use `+0x428` (2 = dying), AI state `+0xa54`
  (8 = intro), alpha `+0x3dc`. Charme f63200..: 280 / 280, L9.

## Companions

- Party slots (`0x56da1cc[k]` char id, pos `0x56da1d8 + 12k`): in a dungeon **0 = the adventurer** (Louie = char 3),
  **1 = Recette (char 0)**, **2 = Tear (char 1)** — Tear does come along: she hovers at y ≈ 2.9–3.2 and follows
  Recette (`0x48a4d1(target = maptype ≥ 1)`, port `party_follow`), Recette follows the leader. [probe f60000 +
  picture: Louie leads, Recette behind, Tear with blue wings behind her]
- **Billboards**: walker `0x4552d0`'s party loop (all_ida.c 56370–56470) draws slots
  0..2 (only slot 0 when `0x438b1a0` == 1 and the stage flag) with **`0x45a56f` at `0x4564d4`**: args
  `[esp]` = `0x56daae8 + 0x2c·slot`, `[esp+4]`, `[esp+8]` = char id, `[esp+0xc]` = world matrix, **`[esp+0x10]` =
  ARGB**; alpha = `0x56daae4` for slot 0, **255 for slots 1–2**; texture `0x73a9b18[4·char]`. Alpha blending is on
  (SRCALPHA / INVSRCALPHA; retail fades enemies the same way). Skipped by retail when `0x56dae18[k]` or
  `0x56dae24[k]` ≤ 0 (sim-owned scales — don't use them to hide).
- **Tear's glow**: `0x456f56` draws `0x45a56f(0x56dab40, 2, 2, m, 0xFF7F7F7F)` at **`0x4571c7`** (texture char 2
  `0x73a9b38`, additive ONE / ONE: fade = scale the RGB, alpha is ignored). The other two calls (`0x4573e1`,
  `0x4575bd`) are slot 0's after-images.
- **Shadows**: `0x45aa36`'s party loop, colour `0x40d11b(0x64bd88, 0xFF000000 | gray·0x10101)` at `0x45ae17`
  (ebx = slot); blend = dest × src colour, so gray 255 = no shadow (Tear's +64 lighter). Fade = lerp gray toward 255;
  hide = the S7 degenerate quad.
- **Sim**: none of these draws feed the sim. Enemy AI / records target the leader (`pos[0]`) only (port
  `actor_ai.c`, `record_hit.c`: no reads of party slots 1–2); Recette / Tear positions only drive their own follow.
  Tear's wing sparkle is a sim-side particle spawn (`0x1f` every 4 ticks) — fading her billboard leaves it.
- **Z gotcha [IDA, not run]**: `0x4552d0` has ZWRITE on and draws enemies **after** the party loop; a translucent
  companion in front of an enemy still writes depth, so the enemy behind her would be cut out. A fade hook should
  set `D3DRS_ZWRITEENABLE` 0 around a faded call (restore 1 after).

## Test frames

| what | scenario | frames |
|---|---|---|
| item lying, in reach, picked | `dungeon1-charme` (14F, b4cc 13) | spawn f59532, at rest f59588, `0x56dae40` = 13 f59660..59692, gone ≈ f59696 |
| chest item (state 2, no lying) | `dungeon1-charme` | f58460 slot 0 type 209 |
| EXP orbs only (no labels expected) | `dungeon1-charme` (15F) | f65000 |
| companions in a line behind the leader (Tear over Recette, Recette under Louie) | `dungeon1-charme` | f60000 |
| boss floor, intro (HUD slid off, plate 0) | `dungeon1-charme` (15F, b4cc 14, Charme type 25) | f63100..64900 |
| boss plate after a hit | `dungeon1-charme` | f65000 (`908` 122, "LV10 255/280") |
| boss pair | `dungeon2-25f-crown-kill` (crown slimes, `crown-slime.md`) | see that card |

## Open

- Several boss-class actors at once (crab / crown slime pairs, Arma golem body + hands): which one an always-on bar
  shows — not decided here.
- The Z gotcha above and the label anchor height are untested on a device.
- `0x56daae4` (slot 0's alpha) writers not traced.
