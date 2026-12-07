# mod-loader S24 — summoners polish: load-thread IO, anim rows, ice record, guild menu art

2026-12-08. Retail Steam EN 1.108. IDA reads (`all_ida.c`) + live runs under the loader (wine, lockstep;
`tools/summ/guest_trip.sh`, `camp_map.sh` in `../recettear-mod-loader`). [obs] = seen live. Builds on
`mod-loader-s21-adventurer-movesets.md`, `mod-loader-s21-town-location-events.md`, `merchant-guild-RE.md`.

## 1. Retail's file IO is single-threaded by design (crash: Exit Game inside a mod dungeon)

- The exe links the **single-threaded CRT**: no `_lock` / `_lock_file` / `_mtinit` among the FLIRT names; `_fopen`
  `0x5038b0` is 19 bytes, `_malloc` `0x50381c` 18. Streams and the heap have no locks.
- Retail keeps to one IO thread at a time: while a load runs on its worker (nowload `0x6a49958`, dialogue load
  `0x6a49960`, handle `0x6a49954`) the engine thread only draws the disc.
- The texture loader `0x47193c` → loose `fopen`, else the archive reader `0x4346bf` (index `::Buffer`, entries 140
  bytes; `bin/data%03d.bin`, 10 MB volumes; `malloc(packed)`, `fread`, decompress `0x4349e5` into the caller's
  `8·w·h` buffer). `0x4349e5` trusts its input: garbage in = a read past the block.
- Crash seen on the owner's Deck (2026-12-07, twice, same stack): `[assets] reload bmp/hpmp_base.tga: retail's loader
  left the slot empty`, then AV READ in `0x434a01` ← `0x43497d` ← `0x471a15` ← d3d8.dll. Sequence: Exit Game in a
  dungeon → mode 0 while the title loads on the worker → the loader's variant revert (engine tick) re-ran `0x47193c`
  for its swapped pictures → two threads in one FILE table: the first read came back as garbage (D3DX refused it),
  the second ran the decompressor off its block.
- Not reproducible under lockstep (the loader's clock hook waits for worker loads): Exit Game → title clean there.
- Rule for anything in-process: **no call into retail's loader / CRT file IO from the engine thread while
  `0x6a49958 | 0x6a49960` is set.** Loader fix: `assets_reload` queues the paths and runs them on the first tick
  after the load; `assets.load` answers "retail is loading". [obs] with the flag forced: queued, then reloaded.

## 2. Character anim rows

- Anim record (party: `0x56da1b8 + 2352`): `+0` the row the tick `0x482a71` and the leaf read, `+8` timer (float),
  `+12` ticks in the anim, `+16` frame, `+20` the id the setter compares.
- Setter `0x482a51(rec, a)`: only when `rec[+20] != a`: frame / ticks / timer = 0, `+20 = +0 = a`.
- Tick `0x482a71(rec, chr, speed)`: when `timer ≥ dur(frame)`: frame++, timer = 0; the next frame's form dword
  `0x3ff` = stay on this frame (HALT), `−1` = frame 0 (loop). LUT = descriptor `+0x58`, 20 rows × `0x100` dwords,
  frame = 6 dwords {5 facing forms, duration}.
- Rows a char's code never plays are zero-filled and free: kensi (chr 3) uses 0..5, caillou (28) 0..4, felm (27) 0..6
  (durations: kensi 3 = 4,6,6,6 HALT; caillou 3 = 6,8,6,8 HALT, 4 = 6,6; felm 6 = 20 HALT). [obs] rows 8..16 filled
  with new frames + durations play through `0x482a51(rec, row)`.
- Writing `+0` alone (leaving `+20` at retail's id) shows another row while retail's code keeps "setting" its own:
  the setter stays a no-op, the tick and the leaf follow `+0`. [obs] Caillou's skills / swing drawn from rows 8..16.

## 3. Caillou's attack state `0x497e3a` (chr 28, state 2)

- A held and `+3648 == 0`: anim 4, `+3644`++ (SE 371 at 10, particles 99 from 10, SE 353 + particle 98 at 45).
- Released (or `+3648` set): `+3648 = 1`; `+3644 < 45` → staff swing (anim 3 at tick 1, `+3644 = +3648 = 0`, record 4
  at tick 12, skill chain from 13, done at 35); `≥ 45` → the charged bolt (anim 3, record 82 at tick 20, done at 35).
- His skills (states 4..8: `0x495a32` 96, `0x495c3c` 97, `0x495d8f` 98, `0x495f3b` 106, `0x49630d`): anim 0 → 4 at
  tick 1, anim 3 from tick 10, the record at 26, done at 60.
- Skill start: `0x489d52(party)` (skill keys: pressed word `& 0x200 / 0x400 / 0x800 / 0x1000 / 0x2000` → index 0..4
  into `party[968]` = `+3872`, only when `party[825] == 0 && party[827] == 0`) → `0x489c79(party)` (SP cost
  `0x5ce520[5·chara + idx]` through `0x489b2c`; then state 4..8 from `0x438b7fc[5·chara + idx]`, tick 0). The B path
  calls `0x489c79` directly. Blocking `0x489c79` = the press does nothing (no SP spent). [obs]

## 4. Record 97 (Caillou's ice)

- Spawn `0x44376a` case 97: pos = owner ± 0.8 along the facing bank (`party[+2376]·2π/8`), y + 1.1; velocity 0.1 along
  it; `+0xa8` reach 0.5, `+0x108` scale 0.3.
- Tick `0x43ae20` case 97, timer `+0x98`: < 50 drifts; 50..69 velocity × 0.95; 68..73 six shard overlays; 70 = SE
  696, particle 151, shake `0x44b219(10, 4, 4, 1.0)`, velocity 0, scale 1.5, rises from y −5; 70..289 hits (each hit
  timer += 25); ≥ 285 shrinks; freed at 300.
- Writing timer = 67 while it drifts raises the crystal where the marker is three ticks later. [obs] 15 → 68,
  49 → 68; shards + crystal as retail's.
- Record table `0x69324b0 + 0x124·i` (512): `+0` kind (0 = free), `+0x10` owner, `+0x5c` pos, `+0x68` velocity,
  `+0x98` timer, `+0x11c` seq.

## 5. Louie's skills (chr 3)

- `0x496fca` (state 4): anim 0 → 3 at tick 1, record 34 + `vy = 0.3` at 5, facing += 0.419 per tick over 5..19, done
  at 35. `0x496f12` (state 5): anim 0 → 3, record 81 at 12, done at 30.

## 6. Guild main menu art (for a look-alike)

- `0x49404b`: panel = `bmp/item_win.tga` src (0, 0, 400, 320) at (256, −8); rows at x 376, y 64 + 34·i (text y + 12,
  unselected + 2), scale 1.0769 / 0.8615, colour `0x7f7f7f` under COLOROP ADDSIGNED (8); "New" at (x − 12, y + 8)
  scale 0.5, R = sin(t·0.1)·64 + 191, G = ·32 + 159, B = 0x7f.
- Hand: tween `0x435710(328, 84 + 34·row)`; draw `0x435747`: slot `0x73cc770` src (192, 0, 232, 40) at
  (x − 8·sin(t·0.1), y − 20), 40×40, when `0x438b150 != 0`.
- Event window `bmp/ivent/ive_window.tga` (slot `0x735dc30`, group 8): bubble art (0, 0, 416, 176), spiky bubble
  (0, 180, 416, 340), page-turn books x 416.., 64 px apart. Freed when the script ends. [obs]
- Scene 16's render `0x45e353` draws only the background: a mod's menu there draws all of it itself.

## 7. Town map layout

- `0x5fd590 + 12·i` = {x, y (floats, the label plate's corner on the 640×480 frame), mappoint row}: home (230, 400),
  the mod place's slot 7 `0x5fd5e4`. Plates are 256×56 cells of `mappoint.tga`. [obs]
- Event standees in widescreen: the loader's side anchoring spreads slot 0 / slot 1 outward, so a standee's screen x
  is not `moveto + const` there; calibrate positions at 4:3.
