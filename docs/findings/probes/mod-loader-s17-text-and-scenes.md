# Probe: mod-loader S17 — dialogue text, event scripts, seen flags, skips, loop count

For rebalance rows 1.4 (Honest tutorial: replace / add lines, first-time tips) and 3.3 (Skip what you have
seen). Retail Steam EN 1.108 (`recettear.unpacked.exe`). Evidence tags: [code] = IDA `all_ida.c` / disasm,
[live] = `rd` on retail (win-wifi, runs `s17-tuto`, `s17-loop`, `s17-lect`; sessions stopped).
Builds on `opening-prologue.md` ("the `.ivt` script language"), `esc-skip-event.md`, `engine-quirks.md`
§22 / §120, `customer-service-haggle-RE.md` §3.7, `probes/tear-menu-pages.md`, `probes/newgame-plus.md`.

## 0. Two dialogue systems

| | event scripts (`.ivt`) | shop dialogue (counter bubble) |
|---|---|---|
| source | `iv/iv<g>_<s>.ivt` (215 files, groups 0..19), read from the archive (the install has no loose `iv/`) | `data/tuto1..3.txt` (Tear's lessons), `kyaku/*` customer lines |
| id | group `0x5c7a2c`, sub `0x5c7a30` | lesson `0x5c6bb0` (0 sell = tuto1, 1 buy = tuto2, 2 recommend = tuto3), step `0x730b604` |
| compiled / loaded | at every event start, `0x46ddea` (main thread; scene-5 events on the load thread) | once at boot, `0x475270` block 15 → records `0x5d1fc8` |
| line on screen | rows `0x73652b8 + 256·r`, current row `0x73a6a38`, count `0x73a6bd0` | pointer `0x730b270` |
| draw | `0x46c9a2` → `0x405a52` per row, 30 px pitch | `0x465db4(x, 346, 0x730b270, …, reveal 0x730b548)` (site in the counter render) |
| portrait | `msg:a:b` → speaker `0x73a6da0` = a, face `0x73a3e10` = b | side 0 Recette (`CHR0`) / 1 Tear (`CHR1`), face → `0x730b54c[side]` |

**The "open at 130 %" lesson is shop dialogue, not an event script.** It is tuto1, run by the scripted
sale machine `0x461c00` while `dlg 0x438b1c8 == 0` (cc08 4). Tear's pricing lines are tuto1 records
30–31 ("name a price higher than the base"), 40 (wrong-price reprimand), 75–90 (price-tier verdicts) and
the haggling block 91–135. **Record 97** is "A large number of stores sell at about 30% over base price."
[live] `0x730b270 = 0x5d8ff8` (= `0x5d1fc8 + 97·0x128 + 8`) from f5286 to f5360 in `house-customer-tutorial`;
`rd text --at-frame 5340` shows rows "A large number of stores" / "sell at about 3…" at (130, 346).
The same records play again as Tear's **Selling Lecture** (Tear's menu, lesson 0): record 97 at **f8773** in
`tear-menu-pages` (save `1a5a45e631b4`, day 14). So the new lines show in the day-1 tutorial and in the
lecture. On a new loop the day-1 tutorial does not run (§3), but the lecture does.

## 1. Text: where each line comes from, hook points, limits

### 1a. Shop dialogue (tuto records) [code + live]

- Record `0x5d1fc8 + 0xe740·lesson + 0x128·i`: +0 id (GOTO label, 0 = plain), +4 opcode (0 `CHR0`, 1 `CHR1`,
  2 TAGD, 3 PRID, 4 PRIA, 5 BUN0, 6 GOTO, 8 TAGN, 9 TOUT, 10..14 price checks, 20 initial price, −1 end),
  +8 text[256] (NUL-terminated), +0x108 args[7] (GOTO / tier targets as **ids**), +0x124 face. Record i =
  the i-th line of the file that does not start with `/`, CR or LF (counted 0-based; tuto1 = 135 records,
  tuto2 90, tuto3 60; each file owns 200 slots). Layout: `src/tables_tuto.h`.
- Line show: `0x46098f(text, side, face)` (2 sites: the `0x461c00` step dispatch, and the id −3 / −4
  search in `0x462403`) stores the **pointer** in `0x730b270`; `<C>` splits the line: page 1 copied to
  `0x730b31c`, page 2 to `0x730b41c`, flag `0x730b558`; A turns the page (`0x730b270 = 0x730b41c`).
  Customer lines: `0x460a1a(customer record, msg, side)` (random of 20 variants, text at
  `rec + 4·(1280·msg + 7068 + 64·v)`, voice `0x49933c`), same pointer / split.
- GOTO resolver `0x4623bc(id)` scans the lesson's records for id, stopping at opcode −1. Nothing else
  addresses records by slot except the live step `0x730b604`.
- **Best hook: none needed.** The records are static after boot: a loader writes the 256-byte text of record
  (lesson, i) in place (once, after the boot table load; never while `cc08 == 4` runs a lesson). Inserting a
  line = move records i.. up one slot inside the lesson's 200-slot region, new record {id 0, opcode 0/1,
  text, face}; ids keep GOTOs right. Room: tuto1 65 free slots, tuto2 110, tuto3 140.
- Runtime alternative (per-line, keyed by the pointer): pre-hook `0x46098f` and swap `a1` for a
  loader-owned buffer that outlives the line (retail keeps the pointer).

### 1b. Event scripts [code + live]

- Start path: `0x452d07(mode)` (the only in-game entry, 31 call sites incl. `0x44ba2c`, `0x44baad`, 30 inline
  starts in `0x44bd0d` / `0x44c7c3`) → `0x46c01e` → `0x46c295` → `0x46c0ae` (zero rows / state) →
  **`0x46ddea` compile** → then the load thread `0x452aab` (`0x46bf38` assets) sets `dlg 0x438b1c8 = 1`.
  Scene-5 events: `StartAddress` (`0x45293d`) case 5 → `0x46c01e` on the load thread, run by `0x46c039`.
- `0x46ddea`: `sprintf("iv/iv%d_%d.ivt", g, s)`; loose `fopen` (`call 0x5038b0` at `0x46de1f`) fails →
  `malloc(0x10000)` (`0x50381c`) + archive read `0x4346bf(path, buf)` at `0x46de7d` → `buf[size] = 0`.
  Both paths join at **`0x46de89`** with **ebx = the NUL-terminated source, also at `[ebp-0x2c]`**; ebx is
  reloaded from `[ebp-0x2c]` for the second pass and `free`d (`0x5036af`) at `0x46f190`.
- Compile: two passes over the source. Pass 1: any `;` in a line → **MessageBoxA syntax error** (blocking).
  Pass 2: one line → 12-byte triplets `{fn, a1, a2}` at `0x735f4f8` (room ≈ 2000). `msg:a:b:text`
  (a = **one digit** at +4; b read by `atoi` at +6, may be 2 digits — S21) → SPEAKER `0x46d9f3`(a, b) + SHOW `0x46d97b`(row_start, rows)
  [+ WAITKEY `0x46d93c` for `<KEY>`] [+ CLEAR `0x46d9e1` for `<C>`] [+ WAIT `0x46dcd6`(10) for `<W>`];
  the text goes to rows `0x73652b8 + 256·r`, a new row per `<BR>` (1000 rows = `0x3e800` bytes). No other
  command touches game state (keyword list: color, bgset, polybg, bgscroll, rmb, windowset, windowpos,
  skipon / skipoff, fadein(b) / fadeout(b), lighton / lightoff, end, wait, music, holdmusic, mfadein /
  mfadeout, se, chr:N:*, msg).
- Markup (compiler, `0x46ddea` msg arm): `<BR>` = matches `<`,`B`,`R` then skips 4; `<KEY` skips 5; `<W`
  skips 3; `<C` skips 3; any other `<` is printed. Event lines have no in-text `<C>` paging (unlike shop
  lines); `<C>` = close the box after this line.
- [live] `s17-tuto` f9200 (event 1/7, started f8932): row 0 = "And that is, essentially," (iv1_7's first
  msg row), `0x73a6bd4` (cmd index) 41, speaker 1, face 1.
- **Best hook: a mid-function hook at `0x46de89`** (7 bytes `xor edx,edx; xor edi,edi; mov [ebp-0x1c],edx`):
  (g, s) = `0x5c7a2c / 0x5c7a30`; a mod rewrites the source text; the loader allocates the new buffer with
  retail's `malloc 0x50381c`, writes it to both ebx and `[ebp-0x2c]`, and frees the old one with `0x5036af`.
  Works for both start paths (main thread and scene 5's load thread — the hook must be thread-safe).
  Text-level edits keep every compiler rule; a post-compile edit of rows + triplets (post-hook `0x46c295`)
  also works (scripts have no jumps: insert = memmove triplets, append rows) but duplicates the compiler.

### 1c. Limits (both systems)

- No word wrap anywhere: rows break only at `<BR>`. Box = 3 rows: .ivt msgs 1153 / 1508 / 1764 lines of
  1 / 2 / 3 rows (8 longer, credits / captions); tuto 1–3 rows (one 4-row line). Longest row: 35 bytes
  (.ivt), 29 (tuto); keep ≤ ~28 characters per row (proportional font; measure `0x47d0ea`).
- Row / text buffers 256 bytes, unchecked (.ivt rows spill into the next row; tuto text +8..+0x107).
  `.ivt` source line ≤ 512 bytes (stack line buffer `[ebp-0x238..-0x38]`), file ≤ 64 KB on the archive path
  (largest shipped 15,030). No `;` in .ivt lines. Text is Shift-JIS bytes; the EN build prints ASCII.

## 2. A loader-made message box with Tear

- No retail one-off "Tear says" box exists. `0x434def(text, cancellable, cursor)` is the Yes/No choice box
  (no portrait; S15). The shop bubble `0x46098f` shows Tear only inside a lesson (side 1); in a normal sale
  side 1 is the customer, and the call would clobber the customer's line.
- **Retail's own route: a synthetic event script.** Start an unused id with `0x44ba2c(g, s, mode)` (refuses
  while `dlg 0x438b1c8 != 0`; the loader's existing `dialog.start`), and supply its source in the `0x46de89`
  hook. Free ids: groups 20..46 (seen bytes must stay inside the bank, 60·g + s < 3112, and the header,
  60·g + s < 2800). Minimal source (a mod's own text, built like `iv2_6`'s Tear block):
  `windowpos:304,1` / `chr:0:dir:right` / `chr:0:center:-48` / `chr:0:move:-390,0` / `chr:0:moveto:-100,0` /
  `chr:0:speed:8` / `chr:0:grp:bmp/ivent/02tear_00.tga 512,512` / `chr:0:normal_shade` / `chr:0:disp` /
  `wait:30` / `msg:0:<face>:<text><KEY><W><C>` … / `end:`. Mode 0 = no transition (mode 1/2 = melt
  `0x45281c(0,17)` at the end, 3/4 = fade `0x4526f5(0,3)`; set in `0x6a49980`).
- Inserting a line into an existing script = one more `msg:` line in the source (1b hook).
- Where to show the first-time tips (Just Bonus / Near Pin / Just Combo / boom): not mid-deal. Queue the tip
  and start it when the counter is free (`dlg == 0`, cc08 back to 1, no customer at the counter) — retail
  starts its own shop story scenes from the customer flow (`0x462403`), so events in an open shop are normal,
  but none starts during a price dial.

## 3. Seen flags, what reruns on a loop, how events start / end, retail's skips

### Seen flags [code + live]

- Written only by a natural end: the walk's `end:` (handler `0x46dd76`, returns 3) in `0x46c320`:
  `bank[0x2d3a0 + 60·g + s] = 1` (bank = `0x44e3798 + 0x2dfc8·0x438b1e0`, i.e. `0x4510b38[...]`) **and**
  header `0x56e5790[60·g + s] = 1` (header `0x56e5770`, saved in save.dat for every slot). Port:
  `save_work_mark_script_viewed`.
- Read: only the bank copy, by `0x46c320` itself (fast-forward permission, below). The header copy is
  write-only in retail = "seen in any game on this save.dat".
- [live] `house-customer-tutorial`: event 1/7 ends at f9579 → bank +0x2d3a0+67 and header +67 go 0 → 1 the
  same tick; header bytes for 1/1, 1/2 were already 1 from the save.dat (earlier games), the bank's 0.
- The ESC skip's Yes does **not** mark the script seen (it returns 1 before any `end:`).

### What a loop keeps / reruns [code + probes]

- Loop reset `0x49d55c(bank, kind)`: game over (`0x49d8a4`, kind 1), New Game + (title row 4, kind 1),
  Survival (row 6, kind 2). It increments the loop count, sets gold 1000 / day 0, **clears story flags
  bank `+0x2bb1c..+0x2bf1c`** (0x400 bytes), then **pre-sets the tutorial-chain flags** `0x2bc58 59 5a 5c 5d 5e
  60 62 65 66 69 6a 6b 6f 71 72 73 74 75 76 78 79 7a 92` = the day-1/2 tutorial chain counts as done (the done bytes of 1/2 `+0x2bc59`, 1/4 `+0x2bc5e`,
  1/6 `+0x2bc66`, 1/7 `+0x2bc69`, 2/3 `+0x2bc76`, 2/5 `+0x2bc7a` …). 2/6's done byte `+0x2bc7b` is not
  pre-set while its condition `+0x2bc7a` is, so 2/6 reruns. It does not touch the seen bytes (`+0x2d3a0`), so a new loop
  starts with every script of the earlier loops marked seen.
- So on loop 2 the tutorial events do not run at all; what reruns is the loop opening (0/2 dream, 2/6
  "what do I do now" — [live] bank seen byte 126 = 1 at f24605 of `week5-gameover`), the guild intro
  (iv2_7 / iv2_8, `gameover-loop-dungeon0`), daily / town events and every story scene whose trigger flag sits
  in the cleared block (adventurers' arcs, shop story scenes, dungeon story). New Game + likewise, plus its
  short opening 2/6 (`newgame-plus.md`).

### Start / end [code]

- Start: `0x5c7a2c/30 = g, s; 0x6a4706c = 0; 0x438b1b8 = 0; dlg = 2; 0x452d07(mode)`. The trigger code sets
  its own story flags **at the start, synchronously** (e.g. `0x44bd0d`: 1/2 sets `+0x2bc59`, 1/7 sets
  `+0x2bc69` and `+0x2bc6e` = the scripted-sale flag). `0x44ba2c` = the same as a function; refuses (returns 0)
  while dlg ≠ 0. Queued next script: `0x6a4706c/70/74/78` → `0x44baad` (iv1_1 → iv1_2).
- Run: `0x4536cb` (the tick) `if dlg == 1 && 0x46c320() != 0` → **end**: dlg = 0, `0x473c0c` (event assets
  freed), `0x438bf74 = 0`, transition by `0x6a49980`. Effects that wait for the end are C code polling
  `dlg == 0` / their flags (e.g. the day-1 chain in `0x44bd0d`), never the script.

### Retail's skips [code + live]

1. **Hold Button 3 (C, `0x40`) on a seen script = fast-forward.** `0x46c320`: `v15 = bank seen[g,s] ||
   option 0x56e5782` (Options → "Unread Text Skip" OFF / ON, default OFF). Held C && v15 → steps per tick
   `0x5c78ec = 80` (reveal forced 0x800, every wait / box / tween counter runs 80×), voice off (`0x4992db`;
   `se:` plays only at 1 step, engine-quirks §120). WAITKEY auto-advances on held B or C (`0x60`) once the
   dwell ≥ 15. Held B (X key, `0x20`) = 2 steps, any script. Every command still runs and `end:` marks seen.
   [live] `s17-loop` (week5-gameover f24605, loop count 1, script 2/6 seen): C held → the script ends in
   **49 ticks** (dlg 0 at f24654; with A taps it took f24611–25270); B held → 565 ticks.
2. **ESC → "Do you want to skip this event?"** (`0x46c2cb`; needs `skip 0x73a6db0 == 0`, ≥ 2 frames into the
   script `0x73a3e18 > 1`, no box open `0x73a3dec`). Yes (`0x434ed2` → 1) → `0x46c320` returns 1 = the
   normal end path, the remaining commands are not run, **no seen mark**. `skipoff` scripts (the payment
   verdicts 0/4, 0/5, 1/19) cannot be ESC-skipped; their C-hold fast-forward still works.

### Cleanest skip for 3.3

- Do not refuse the start: the trigger's flag writes and the C code around the event depend on the event
  running (refusing at `0x452d07` would leave dlg = 2 / a load thread unstarted / a caller waiting).
- **Recommended: retail's own fast-forward, made automatic.** Pre-hook `0x46c320`: if the mod says skip
  (e.g. loop ≥ 1 and seen, and the player is not holding the watch button) OR `0x40` into the held masks
  `0x73dddd0` (p1) / `0x73dddfa` (p2) for the duration of the call, restore after (post). Only `0x46c320` and
  the handlers it calls (`0x46d93c`) see it, so the C button cannot open the shop or reach any other reader.
  Same outcome as a player holding C: every command runs (music, fades, chr state), the seen mark lands,
  ~40–50 ticks for a short scene. Changes no outcome.
- Faster alternative (ESC-Yes semantics): set the cmd index `0x73a6bd4` to the `end:` triplet (handler
  `0x46dd76`) and `0x73a6d7c` (wait) to 0 → ends this tick with the seen mark. It skips the trailing music /
  fade commands exactly as retail's ESC skip does; respect `0x73a6db0` (skipoff) to stay within what retail
  allows.
- Side-effect risk list: none inside scripts (no state commands). Around them: the start-time flag writes
  (kept, the start runs), end-time C waits (kept, the end path is the normal one), timing-only differences
  (fewer frames → shop clock / RNG-consuming idle frames differ; in a dungeon the actors' AI is frozen while
  dlg ≠ 0, e.g. 12/6), the 1/7 → scripted sale and 2/3 day advance (C code, unaffected). The shop dialogue
  (tuto lessons, customer lines) is not an event: the fast-forward does not apply to it.

## 4. Loop count [code + probes]

- Bank dword **`0xb0f9`** (byte +0x2c3e4): 0 on the first playthrough, +1 per loop reset (`0x49d55c`).
  Shown on the save picker as "LOOP n+1" (`sprintf(off_5d1dc4, bank[45305] + 1)` in the slot render).
  [live] `week5-gameover` after the game over: 1. `newgame-plus.md`: 0 → 1 at New Game +.
- Mode: bank dword `0xb759` (`v4[46937]`: 1 NG+, 2 Survival; Survival kind-2 keeps a few more flags).

## Scenarios / frames for tests

| behaviour | scenario | frame |
|---|---|---|
| tuto1 record 97 ("about 30% over base price") on screen, day-1 tutorial | `house-customer-tutorial` | f5286–5360 (`0x730b604 == 97`); record 31 at f2049 |
| same record in Tear's Selling Lecture | `tear-menu-pages` | f8773 (record 31 at f2597) |
| an event script compiled + running (rows readable), its end marking seen | `house-customer-tutorial` | 1/7: start f8932, end f9579 |
| a seen script on loop 2 (C-hold fast-forward, loop count 1) | `week5-gameover` | 2/6 from f24605 (checkpoint `pre26` in run `s17-loop`) |
| ESC skip prompt | `intro-skip-prompt`, `esc-skip-event.md` | — |

## Open

- `0x4346bf` on a path the archives lack (a synthetic id): the code returns 0 (`v29` initial) but has a
  3-try `Sleep(500)` loop on some status — measure once before relying on synthetic ids (or skip the read in
  the hook for loader-owned ids).
- Auto fast-forward was measured with C held for the whole tick, not with the per-call OR proposed above
  (same reads by construction; confirm with `rml det`).
- The ESC-skip arm conditions in `0x453384` beyond `0x46c2cb` (shop / stage flags) are not needed by either
  proposal and stay as `esc-skip-event.md` left them.
- Speaker `a` in `msg:a:b` = the chr slot that talks (nameplate cell); only checked for Tear (0) / Recette
  (1) in shop events.
