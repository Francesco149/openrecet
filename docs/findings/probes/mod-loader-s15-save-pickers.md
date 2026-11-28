# Mod loader S15: where the save pickers start, the overwrite box, the dead slot-0 writer (2026-11-28)

Retail facts met while building `../recettear-mod-loader`'s `mod.game.save` 1.14 (run identity, `on_picker`,
`on_overwrite`) for the rebalance mod's 4.12 save protection. Evidence: IDA (`all_ida.c`), live under the loader (wine,
`tools/rml`; `tests/lua/save.lua` on `newgame-plus`, `tests/lua/save_ending.lua` on `ending-week5-paid`).

## The pause Save page starts on the header's last-used slot

- The pause nav `0x480614` increments the press animation `0x74b2870`; at 15 it runs the entry's init. For a type-3
  entry (Save): `0x74b288c` = 0, cursor `0x74b2834[0x74b288c]` = `0x56e578c`, top row `0x74b2820[..]` = cursor − 2
  (clamped at 0) (all_ida.c:91530..91541).
- `0x56e578c` is save-header +0x1c (arena `0x56e5770`), so it persists in save.dat. Written by the title picker's
  confirm (Continue, New Game +, Survival: the bank it loaded, all_ida.c:112109) and by every pause commit (the
  slot written, :90559). The title picker starts there too (:112282).
- So after **New Game** the page starts on the last slot of whatever game was played before; after **New Game + /
  Survival** on the source save. Measured on `newgame-plus` (save c062daff8848, NG+ from 001): page opens on 001,
  007 is the first empty bank.

## The ending's picker keeps whatever cursor it finds

- Scene 7 (`0x49db8a`, story ending): "Save the game?" `0x434def(.., 0, 0)` → Yes → `0x4808e2` (one call site:
  slide flags + `0x49b537`) opens the same picker, nav `0x47f5bc` via `0x4808fb`. Nothing sets the cursor.
- Measured on `ending-week5-paid` (save 67e22cc643bf: Continue from 034, morning saves 035–040, so `0x56e578c` = 039
  before the ending): Yes opens the picker with the cursor on **001** (`0x74b2834[0x74b288c]` = 0), not the last slot
  used. Moving the cursor after the `0x4808e2` call works: A then commits to that bank (an empty one at once).
  `probes/bossrush-obsidian-ending.md` saw 001 too.

## The overwrite box

- `0x434def(text, cancellable, cursor)`: text split into rows at `<BR>` (row k at `0x438af3c + 256·k`, copied at the
  call), `0x438b144` = B allowed, `0x438ac24` = cursor (0 Yes, 1 No); `0x434ed2` steps it and returns 1 Yes / 2 No.
- The picker's A (`0x47f5bc`, all_ida.c:90640) on an occupied bank (`+8` ≠ 0) opens it with "Overwriting file. Are you
  sure?", B allowed, cursor on Yes, whatever game the bank holds; an empty bank commits at once.
- Replacing the text pointer and the cursor argument at that call works (two lines fit the box at 640×480:
  "File 006 holds another game (Day 2)." / "Overwrite it?").

## Correction: the "ending writes save slot 0" lead is moot

S14's lead (`probes/mod-loader-s14-deals-orders-time.md` "Leads") read the credits function's "save clear data" Yes,
`0x4905a8(0x438b1e0)` = bank 0. That function is `0x41ee24`, scene mode 3, the staff roll, which no retail path
reaches (engine-quirks §170). The endings that run in retail ask "Save the game?" and open the picker above (story
ending: scene 7; the Obsidian boss rush shows the same prompt and picker, `probes/bossrush-obsidian-ending.md`).
