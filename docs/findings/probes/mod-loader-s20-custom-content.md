# mod-loader S20 — what new content needs: sprites, adventurer and dungeon slots, names drawn from pictures

Measured 2026-12-07 under the mod loader (wine, `dungeon0-wipe`, `dungeon1-run`, `guild-roster-8`) while building
the loader's custom-content API (`../recettear-mod-loader` MOD-FORMAT 1.20: `mod.game.sprites / adventurers /
dungeons`, `mod.assets.replace / extract / list`) and the `summoners` mod. IDA reads named; [obs] = seen live.

## Character sprites (extends scene1-char-sprite-render.md)

- `0x438abe0` is a **pointer** to the malloc'd `bmp/chr/formdata.bin` blob (FUN_004341fe), not the blob. Per char c
  the BE u32 at `blob + 4c` is the offset of c's tables; the leaf `0x45a56f` adds it with 32-bit wrap, so a block
  anywhere in memory works (offset = block − blob). [obs: a custom block drawn for c = 3]
- Descriptor (`0x438ce88 + 0x5058·c`): `+0x40 / +0x44` = the texture size every sheet load passes to `0x47193c`
  (`dword_438CEC8/CC[5142·c]`); `+0x48` frame w, `+0x4c` frame h, `+0x50` scale ×100, `+0x54` y origin: read only by
  the leaf. LUT `+0x58`: per anim 0x100 dwords, a frame = 6 dwords (forms for banks 0..4, duration). The tick
  `0x482a71` reads the durations and the HALT / −1 markers (sim); nothing else reads the forms.
- The 68 `.idx` files are parsed once at boot by FUN_00479f78, called from the tables loader `0x475270` in WinMain,
  **after** the first loading-screen frames: a mod initialised at the first render must wait for 0x475270's return
  before editing descriptors, or retail overwrites them. [obs]
- **Retail sizes its read buffer from the caller's w / h**: `0x47193c` mallocs w·h·8 and reads the whole file into it.
  Passing a smaller w / h than the file needs (e.g. 512×256 for chr03's 512×1024 BMP) overflows the heap — seen as
  noise in the next sheet loaded (a slime). [obs]
- Adventurer → dungeon char (`0x474a9a`): 0 Louie 3 (kensi), 1 Charme 27, 2 Caillou 28, 3 Tielle 30, 4 Elan 40, 5 Nagi
  31, 6 Griff 41, 7 Arma 42; sheet `bmp/chr/chrNN.bmp` into slot `0x73a9b18 + 16·chr` (group 3).
- Enemy chars come from the enemy record, not the actor: record `0x5c23f0 + 0x68·type` (enemy.txt order) `+0x24` char,
  `+0x44` size (×0.05 in the walker `0x45672a`), `+0x2c..+0x40` HP EXP AT DF MA MD, `+0x60 / +0x64` drops.
- A floor loads the sheets of the enemy types its enemylist section names (`0x473c15`: a loop over the records, chr `+0x24`, group 15, skipped when the slot is loaded); a type
  spawned without its sheet (a boss's summon not listed) draws with `tex_w = 0` → **INT_DIVIDE_BY_ZERO at
  `0x45a742`** in the leaf. Retail's lists name every summon after the boss line (e.g. Obsidian f:5: pumpkin ghost,
  ghost N, ghost O, pumpkin). [obs: crash with only the boss listed; fixed by listing the summons]

## Adventurers' Guild

- List titles `0x5c65d4 + 4·id` ("Swordsman Louie"; `0x5c65d0` = "Leave"), the 4 profile lines `0x5c6550 + 16·id`,
  the record `0x5cc680 + 128·id` (name, `+0x28` fee base, `+0x2c` fee per level), portraits = texture slots
  `0x73da0a0 + 16·id` (st_*.tga, drawn at (0, −31) 511²). Party list ids `0x7477e74[8]` (`0x7477e9c` follows: no room
  for a ninth). Left / Right (edge bits `0x20000` / `0x10000`) are unused while the list is up.
- Chara stats `0x73ae058 + 0x40·id` (tables_chara.h) are re-read when the trip starts: HP / SP on the floor follow
  them. [obs: a stat row edited in the guild → HUD HP 99 / SP 50 on 1F]
- Dungeon map: names `0x5c65f4 + 4·d` (used only by the map plates / floor list); cursor `0x6a49b50`; Up (`0x40000`)
  only acts from dungeon 5.

## Names drawn from pictures

- The dungeon HUD's name = a 180×40 cell of `bmp/item_win.tga` at (448, 520 + 40·d) (`0x407cac`, IDA ~5470+540),
  drawn at screen (468, ~436); the floor digits start at x 560, so ~90 px are visible.
- Entry banners `bmp/title/dungeon_titleN.tga` (1024×256, N = d + 1); boss name plates `bmp/title/bossname_*.tga`
  belong to the **floor** (Jade Way 5F shows `bossname_kingslim` whatever boss spawns there).
- Boss-floor portals: `0x44b2e6(0)` raises portal 0 (next floor), `(1)` the return portal; object records
  `0x695ef78 + 672·idx` (`+0x268` state 3 = sunk). Skipping the `(0)` call leaves only the return portal up.

## Progress written by a Jade Way 1F–5F run

Bank diff over the 5F boss (`dungeon1-run` f39300 → f43790): play time, a town event byte (`+0x2bc8b`, event 2/14
on the walk home), the day-period dwords around `0xb0f8`, the leader record. Deepest floor `0xb101 + d` and the
floor-group dwords `0xb10a + 20·d ..` are the only dungeon progress; no boss flag for Jade Way 5F.

## BGM

`bgm/*.wav` (PCM 44.1 kHz stereo) are loaded at init as DirectMusic segments `0x9643038[t]` (names `0x5d190c[21]`);
the swap `0x499200(t)` plays segment t. Tracks 10, 12, 14, 16, 19 have no name in the binding's table (candidates for a
mod segment).
