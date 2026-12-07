# Probe: mod-loader S21 — a new town-map place, event scripts, a mod's own scenes

Scope: what a mod needs to add a place on the town map (a Fortune Summoners location) with its own scenes (standees +
text boxes), choices, a gift, a shop-like menu, and day-triggered cutscenes. Retail Steam EN 1.108
(`recettear.unpacked.exe`). Evidence: [code] = IDA `all_ida.c` + objdump of the unpacked exe, [data] = the extracted
files (`extracted_full/`). **No live run in this probe**: every claim is static; the live checks are listed under "Open".
Builds on `town-map-RE.md`, `opening-prologue.md` (the `.ivt` language), `probes/mod-loader-s17-text-and-scenes.md`,
`probes/mod-loader-s20-custom-content.md`, `probes/mod-loader-s14-deals-orders-time.md`, `merchant-guild-RE.md`.

## 1. The town map (mode 8)

- **Places = 7, hard-coded counts + .data tables** [code]. Init `0x49de20` (on each map entry): `0x5fd588 = 7`
  (immediate), `memset` 0x1c of state `0x9643588[7]` and closed `0x964362c[7]`, map-pos `0x96435d8[i] = i`, then the
  tutorial / period / weekday rules and the event-highlight loop (`0x45de68(d, …, 0)` for d = 1..5, call `0x49df6c`:
  state 1 → 2). Ids by the map's labels: 0 Recettear (home), 1 Market, 2 Town Square, 3 Merchants' Guild, 4 Pub,
  5 Chapel, 6 Adventurers' Guild.
- Layout `0x5fd590 + 12·d` = {float x, float y, int mappoint row} (dumped): 0 (230,400,r0), 1 (43,294,r3), 2 (230,276,r1),
  3 (440,276,r5), 4 (30,196,r4), 5 (160,136,r2), 6 (448,88,r6). The 8th entry `0x5fd5e4` holds (80,240,r0) and has **no
  reference** in the IDA export (only base-indexed reads of `0x5fd590/594/598`): a free (or leftover) slot.
- Nav grid `0x5fd620[col + 3·row]` (3×5, −1 empty, dumped): row0 `-1 -1 -1`, row1 `4 5 6`, row2 `1 2 3`, row3 `1 0 3`,
  row4 `0 -1 0`. Nav `0x49dfc1`: edge bits `0x73dddd4` `0x20000` L / `0x10000` R / `0x40000` U / `0x80000` D, wraps
  (`%3`, `%5`), accepts a cell only if its id is in `0x96435d8[0..count)`. Row 0 is empty: Up from row 1 wraps.
- Beyond index 6 the arrays are free BSS: `0x96435a4..0x96435d4` (state[7..12]), `0x96435f4..0x9643624` (map-pos[7..]),
  `0x9643648..0x9643680` (closed[7..]) — no references in the export. `mappoint.tga` (256×1024, rows of 56 px) uses rows
  0..9; rows 10..17 are empty (alpha scan) → room for a new label row via `mod.assets.replace`.
- Render `0x49e3a3` loops `0x5fd588` places (alpha 0x40 off / 0x7f on / sin pulse for state 2; selected 180×56).
- **Select** = tick `0x49e163`: entry timer `0x9643628` (input > 10), Z (`0x73dddd4 & 0x10`) on state ≠ 0 → exit counter
  `0x964367c`, fade `0x4526f5(0,17)` + SE 0x143 (state 0 → SE 0x16a). When the fade is done: switch on sel `0x9643684`:
  6 → mode 11; 5 → 13 + `0x45e3cd`; 4 → 15 + `0x45e196`; 3 → 6 + `0x490e16(0)` (guild); 2 → 14 + `0x45e019`;
  **default → 6 + `0x490e16(1)` (Market)**; 0 → home (mode 1, `0x438b4dc` = bank +0x2cde0, `0x438b928 = 2`). Arms 3 and
  default share the call **`0x49e2fe` `call 0x490e16`**; then `0x47360f`, `0x44bce7`, `0x436f97`, `0x45281c(0,17)`,
  `0x452cde`. Mode = `0x438b1c0`.
- Time: the town places charge on the way back, not on arrival — their exit sets bank dword `0xb382` (`+0x2ce08`,
  `0x45105a0`, the owed stop; S14 "What a trip costs").
- Map-entry gift precedent [code]: `0x49e163` head, bank byte `+0x2bd02` set and not Survival → `0x44ba2c(12,20,0)`,
  `0x468d22(0x35400)` (storage add, call `0x49e27d`), byte `+0x2bc53 = 1`.

### The location scenes (modes 13–16) [code]

| mode | place | init | tick | render | bg load (group 7, `0x73da000`) |
|---|---|---|---|---|---|
| 13 | Chapel | `0x45e3cd` | `0x45e3dc` (probe call `0x45e448`, start `0x45e461`, filler 16/5) | `0x45e48b` | `0x473972` bg_kyoukai |
| 14 | Town Square | `0x45e019` | `0x45e053` (probe `0x45e0c1`, start `0x45e0f0`, filler 16/1..3 by period) | `0x45e11c` | `0x473991` bg_hiro1..3 |
| 15 | Pub | `0x45e196` | `0x45e1a5` (probe `0x45e211`, start `0x45e22a`, filler 16/4) | `0x45e254` | `0x4739fb` bg_sakaba |
| **16** | **none (unused)** | `0x45e2ce` (no caller) | `0x45e2dd`: no event; waits for Z, then the same exit | `0x45e353` | `0x4739dc` `bg_hiro1.bmp` (own string `0x5c8b3c`) |

- Shape of 13/14/15: tick 0 (`0x6a5d404 == 0`) → `0x45de68(kind, &g, &s, 1)`; an event due → `0x44ba2c(g, s, 0)`, else
  the filler `16/x` ("It looks like nobody's here…"). The update dispatch `0x4536cb` runs these ticks only while
  `dlg 0x438b1c8 == 0` (else only the script walk `0x46c320`), so the scene waits for the script. Tick 1 → `0x6a5d400 = 1`
  + fade; fade done → bank `+0x2ce08 = 1`, mode 8, `0x473969` (free group 7), `0x45281c(0,17)`, `0x452cde`.
- Renders 13–16 draw the loaded bg with colour **0xff000000** (black): what you see is the script's own `bgset`.
  Mode 16's colour is the imm at **`0x45e377`** (`push 0xff000000` at `0x45e376`).
- **Mode 16 is a complete, unused place scene**: nothing writes `0x438b1c0 = 16` (no writer in the export), but the load
  step (`0x452917` case 16 → `0x4739dc`), the update dispatch (13..16 accepted) and the render dispatch (`0x4547ab` case
  16 → `0x45e353`) all handle it. Tick `0x45e2dd`: Z edge → `0x6a5d400 = 1`, fade `0x45e344`; done → owed stop, map.

### Can a mod add a node? Yes (no retail file changed, nothing saved)

1. Post-hook `0x49de20`: `0x5fd588 = 8`, `0x96435d8[7] = 7`, state `0x9643588[7]` (0 / 1 / 2 by the mod's rules),
   closed `0x964362c[7]`. Write layout `0x5fd5e4` = {x, y, row 10} once, and the grid row 0 (`0x5fd620..0x5fd628`) = 7
   (all three cells, like 0 / 1 / 3 occupy several cells: Up from any row-1 place reaches it).
2. `mod.assets.replace("bmp/mappoint.tga", file)`: the shipped picture + the label in row 10 (`mod.image.text`).
3. Callsite pre `0x49e2fe`: if sel == 7 → `0x438b1c0 = 16`, `0x6a5d400 = 0x6a5d404 = 0` (what `0x45e2ce` does), skip.
   The shared tail then frees the map, runs the stage init and loads mode 16 (`bg_hiro1.bmp` via `0x5c8b3c`).
4. Mode 16 entry: pre-hook `0x45e2dd` while `0x6a5d404 == 0` → `dialog.start(g, s, 0)`; for a lit background set the
   imm `0x45e377` = 0xffffffff while the place is active and replace `bmp/ivent/bg_hiro1.bmp` (mode 16 loads it from its
   own string; Town Square loads it too, so toggle the replacement on entry / exit).
- The travel tooltip `0x406584` (mode 8) maps any place but 0 / 6 to band 4 (no time) → right for a stop.
  `mod.game.time.cursor()` / `cost(d)` assume 0..6 (loader: extend). Map state is never saved.
- **Variant alternative** (summoners' "Up on the base" trick): no free key on this map (all four directions move the
  cursor; Z selects). A variant would have to be a box on Z over a base place (`ui.native.yes_no` "Go to … instead?"),
  or replace a place on chosen days — clumsier than a node. Pick the node.

## 2. Event scripts (`.ivt`)

- Files `iv/iv<g>_<s>.ivt` [data]: 215, groups 0..19; Shift-JIS, EN text inline; sources compiled at **each start** by
  `0x46ddea` (`fopen` loose `0x46de1f` first, else `malloc 0x10000` `0x46de43` + archive read `0x4346bf` at `0x46de7d`).
  Language, handlers, return codes: `opening-prologue.md` "the .ivt script language"; start / end / seen flags /
  skips: S17 §1b, §3. Start = `0x44ba2c(g, s, mode)` (= `dialog.start`; refuses while dlg ≠ 0) → `0x452d07` → compile →
  load thread `0x452aab` → assets `0x46bf38` → dlg = 1.
- Command set (no state commands): `bgset` / `polybg` / `bgscroll`, `chr:N:{grp W,H | dir | move | moveto | speed |
  center | col | colto | fadeframe | anim | normal_shade | add … | disp}`, `msg:a:b:text` (`<BR>` `<KEY>` `<W>` `<C>`),
  `windowpos:y,dir` (dir 1 / −1 = bubble tail side, 0 = shout, 2), `wait`, `fadein/out`, `lighton/off`, `rmb`, `music`,
  `holdmusic`, `mfadein/out`, `se`, `skipon/off`, `end:`. **No choice, no flag, no item, no jump command.** Every
  effect of a retail event (flags, items, day changes) is C code around the start / after dlg returns to 0.
- `msg:a:b:` [code `0x46ddea` msg arm + render `0x46c9a2`]: `a` = the chr slot the bubble hangs on (**one digit**, `b`
  is read at a fixed +6), `b` = nameplate cell of `bmp/ivent/chrname.tga` (512×512): b < 22 → (128·⌊b/7⌋, 32·(b mod 7)),
  b ≥ 22 → (128·⌊(b−22)/8⌋, 256 + 32·((b−22) mod 8)); **b may have two digits** (retail uses up to 27: `msg:4:27`;
  correction to S17 "single digits"). Free cells (alpha scan): **21, 28..53** → 27 new nameplates by replacing
  chrname.tga. The msg text is copied **until CR** (`!= 13`): a mod's source must use CRLF line ends.
- Pictures: every event picture goes through `0x47193c` group 8 (`0x46bf38`: ive_window, chrname, `bgset` at 1024×512,
  `chr:grp` at its W,H) → `mod.assets.replace` applies. **A path that does not exist fails in retail's read first**
  (MessageBox; `assets.load` checks for it): today a mod piggybacks existing paths (e.g. `bmp/ivent/bg_sougen.bmp`,
  unused standees) and toggles the replacement around its own scene (event assets load per start, freed at end
  `0x473c0c`). SotES art: the summoners setup already extracts busts / backgrounds and `guests.lua` builds 512×512
  standees from busts.
- **A mod's own script**: id g = 20..46 (seen bytes stay inside the bank and header, S17). Source: (1) the S17 hook at
  `0x46de89` (not in the loader yet) — the loader hands its text to the compiler; the archive read of a missing id must
  be skipped (pre `0x46de7d`, S17 open item: `0x4346bf` retries with `Sleep(500)`); (2) prototype without loader code:
  a loose `iv/iv20_1.ivt` in the game dir (the `fopen` wins; writes the install — not for release).
- What the end writes: seen bytes bank `+0x2d3a0 + 60g + s` and header `0x56e5790 + 60g + s` (S17). Unused indices for
  g ≥ 20 → vanilla ignores them, but the save changes; keep saves byte-identical by putting the two bytes back after the
  end (post `0x46c320` when it returns 1 for a mod id) and keep "seen" in `mod.store`.
- Story / event flags: `data/event.txt` [data] rows `g-s: done-flag: cond1:cond2:cond3: periods: loop: days` per place
  section (Square, Market, Chapel, Pub; file comment: flags ≥ 100 may be renumbered, < 100 are game flags). Loaded at
  boot by `0x475270` into `0x6a49b80 + 20000·section + 200·rec` ({g, s, done, c1..c3, period lo/hi, 20 day ranges,
  loop min, bank dword 3 min}; record 0 hard-coded 11/1). Flags are bank bytes `+0x2bc48 + n` (cleared by a loop reset,
  S17); the probe `0x45de68` with a4 = 1 sets the done byte, the per-place "event today" byte `+0x2bca8 + section`
  (reset daily `0x45e028`) and bank dword `0xb0f8 += 100`. **A mod should write none of these**: answer the probe
  itself (callsite pre, skip) and keep its flags in `mod.store`.

## 3. Background and activities

- Background: a 1024×512 `bgset` picture (640×480 used, like `bg_hiro1` / `bg_guild`); for mode 16 between scripts, the
  scene's own bg with the imm `0x45e377` lit (above) or a quad from an `on_draw` on `0x45e353` (loader: no "place"
  draw slot yet; `on_draw` has map / guild / dungeon / house).
- Choices: hold the script on a question line — pre-hook the WAITKEY handler `0x46d93c` (return 0 = stay) while
  `ui.native.yes_no` (`0x434def`, S19: works outside its tick) or a loader list is up; bg, standees and the box stay
  drawn. Branches: scripts have no jumps; either set the command index `0x73a6bd4` to a branch's first triplet (the
  loader records it at compile, e.g. from a marker line) or end the script and start the branch script (dlg 0 between:
  hold mode 16's tick by skipping `0x45e2dd`). Retail's queue `0x6a4706c..78` → `0x44baad` chains two scripts.
- Item gift: storage add `0x468d22(handle)` (bank list `+24`, 20000 slots, count `+0x2bb18`; retail's own map gift
  `0x49e27d`); handle from `mod.game.items.make(id)`. Loader has it only inside the dungeon keep (`world.lua`); add
  `inventory.give(id [, plus])`. Saved like any retail item: vanilla loads it.
- Shop-like trade: the Merchants' Guild scene (mode 6, `0x490e16(0)`, tick `0x4922c0`, render `0x494a73`, stock built by
  `0x49196f`, bg `bmp/ivent/bg_guild.bmp` + clerk `13syounin_01.tga` in group 7) as a **variant** (summoners' pattern):
  sel 7 → mode 6 variant 0 with the stock list rewritten after `0x49196f`, the two pictures replaced while active, the
  first-visit / event starts (`0x49234e` / `0x49236a` / `0x49237d`) skipped. Buying is retail's (gold, storage, qty
  caps). Selling has no retail town screen; a "sell to X" = a loader list over `inventory.storage()` + gold write (sim
  change, own risk).

## 4. Ranked plan (effort / risk)

| # | step | loader work | effort | risk |
|---|---|---|---|---|
| a1 | node 7 on the map → mode 16 → one mod script (bg + 2 SotES standees, text) → Z → map | node API (post `0x49de20`, `0x5fd5e4`, grid, pre `0x49e2fe`), `dialog.source(g,s,text)` (`0x46de89` + skip `0x46de7d`), seen bytes put back | ~1 session | low: all RAM, retail's own scene / exit / time cost; risks = other code assuming sel ≤ 6 (`time.cursor`, tooltip OK) |
| a2 | pictures under new names | `assets.replace` of a **missing** path (skip retail's read, load the file) | small | low |
| a3 | choices in the scene | WAITKEY hold `0x46d93c` + `yes_no` / list + branch by command index | ~0.5 session | medium (command-index jumps unproven live) |
| b1 | gift an item at a scene end | `inventory.give` (`0x468d22`) | small | low (saved retail data, retail ids only) |
| b2 | "buy from Arche" shop | guild variant (stock after `0x49196f`, pictures, skip guild events) | ~1 session | medium (guild state machine; menus, Talk badge) |
| b3 | sell to a SotES character / mini-game | loader menus over mode 16 (`on_draw` slot on `0x45e353`) | 1+ session | medium (sim writes are the mod's) |
| c1 | cutscene at a retail place on chosen days | callsite pre on the probes `0x45e0c1` / `0x45e211` / `0x45e448` (Market `0x49236a`) → mod (g, s); highlight via post `0x49de20` (state 2) | small | low |
| c2 | cutscene at the map entry / at home | pre `0x49e163` (like 12/20) or `orders.on_morning` + `dialog.start` when `scene.free_roam()` and dlg 0 | small | low–medium (house flow around starts, S17 §2) |

Order: a1 → a2 → c1 (cheapest visible win) → b1 → a3 → b2 → b3.

## Open (live checks before building)

- Mode 16 end to end under `rml` / `rd`: write `0x438b1c0 = 16` at `0x49e2fe`, confirm the load, the black / lit bg, the
  Z exit and the owed stop (`0x45105a0`).
- Node 7: draw, nav (row 0), select; `0x5fd5e4` overwritten with nothing else reading it.
- `0x4346bf` on a missing `iv/` path (S17 open); a CRLF-less mod source (expected: msg overrun).
- Command-index branching (`0x73a6bd4`) mid-script.

## Live (mod-loader S23, 2026-12-07, wine, `rml` + summoners 0.3.0)

- **The map init `0x49de20` runs on the stage-load thread** (`0x45293d` case 8, then `0x4735ad`), not in the map tick:
  an engine-thread hook never sees it. Writing count 8 / map-pos / state / layout from the engine tick once the load
  is done (count back at 7) works: node 7 draws (row 10 label), navigates, selects.
- Grid: row 0 = 7 makes Up from any row-1 place land on 7 (retail wraps Up to row 4 = home): changes retail navigation
  (a replayed movie walked into node 7). Row 4 / column 1 (`0x5fd620 + 4·13`, retail −1) = Down from home, Up from the
  Chapel only.
- Select pre on `0x49e2fe` (sel 7 → skip, mode 16, `0x6a5d400` / `0x6a5d404` = 0): scene 16 loads `bmp/ivent/bg_hiro1.bmp`
  (replaceable), render lit with the imm `0x45e377` = 0xffffffff; Z / the mod's own fade → owed stop set, mode 8.
- A mod script by **redirecting the compiler's loose `fopen` (`0x46de1f`, `[esp]` = path)** to a file the mod wrote:
  compiled and run like retail's (`msg:a:30..32` nameplates, mid-script `chr:N:grp` swaps, `<KEY><W><C>`). The keyword
  table keeps the colon on argument-less keywords (`skipon:` `skipoff:` `lightoff:` `windowset:` `holdmusic:` `end:`):
  a bare `skipon` line = the compiler's modal box. `end:`'s header seen byte (`0x56e5790 + 60·20 + 1`) put back → 0.
- `0x468d22(id << 6)` from the engine tick between scripts: storage +1 (Poison Crystal), saved as retail's.
