# Probe: mod-loader S11 bindings (2026-11-27)

Retail facts read live while building `../recettear-mod-loader` `core/lua/world.lua` (the `mod.game` breadth bindings).
Every read: the real Steam-less exe under the loader (wine, lockstep), on openrecet scenarios; the checks are the
loader's `tests/lua/world_*.lua` (they re-run these reads). Before this, most of these addresses were port-only (Po).

| fact | evidence |
|---|---|
| Item records `0x95d37d0 + slot·0x2cc`, count `0x5c80ac` = 571: +4 price, +0x20 rank, +0x34 id, +0x38 category, +0x4a / +0x8a name / plural, +0xca / +0x1ca description lines. Steel Sword = id 3, 3000, rank 3; Apple = 4001; Slime Fluid = 3105 (slot 384) | market-buy-display day 15 (`world_static.lua`) |
| `0x4681f6(id)` → slot, −1 for an unknown id (9999); pure | same |
| Customer records `0x6a5ea90 + id·0x2c670`, +4 name: 2 Louie, 11 Guildmaster, 15 Old Man | same |
| News list `bank + 0x275c8`, headlines `bank + 0x2a6c4 + r·0x100` (count dword 0xa9b0); `0x4361b2(handle)`: −1 for Longsword (news 17 "longswords decreased", trend −1); 0 for Apple while news 30 (trend 100 = 'd') names its item 4008 — the 'd' entries don't count in it. The function also writes `SUB%d` rows to the debug text screen (`0x451874`) | same |
| buy-35pct-accept: the Guildmaster (11) sells Taiyaki, kind `0x730b5a8` = 0. `0x730b534` runs 1 → 2 → 6 → 15 → 7 → 10 → 12 → 0 (kind 0 shares kind 2's numbers for greeting / price / decide / accept); base `0x5c6bc0` 1100, target `0x730b588` 765, offer `0x730b574` 385, the player's ask `0x5c6bb8` 390 → accepted, gold −390. `0x730b590` counts 0 → 15 during state 15 (a timer, not patience); `0x460672` returned 0 there (a seller: the grade is the buyer's) | `world_haggle.lua` |
| The tutorial's Old Man (15), kind 1 (request), runs states 1, 2, 3, 17, 18, 11, 13 | same |
| `0x499200(track)` swaps at once, but the selector asks for its own track on the next tick (play 3 → 9 again a tick later); a pre-hook on `0x499200` that rewrites the arg holds a track | same |
| Dialogue: `0x73a6bd0` = rows of the line on screen (2 for the intro's first line), rows from `0x73a6a38` at `0x73652b8 + r·0x100`; portrait `0x73a3e10` = 2 there | intro-dialogue-lines (`world_dialog.lua`) |
| Encyclopedia seen flags `bank + 0x279d8 + r·0x48`: **`+7 + subindex`** (category 0 shows items 1, 2, 3 ↔ bytes +8, +9, +10; category 2 shows 202 ↔ +9); summed over the catalogue = the page's 65 (`0x964c420`) | pause-encyclopedia f1990 (`world_enc.lua`); encyclopedia-RE.md fixed |
| Guild mode `0x9642c00` main → list → quantity → list → main → expansion → main; options `0x9640624[0x5cfab4]` 0,1,3,6,2,4 → 0,1,3,2,4 after the expansion; shop tier `Bd 0xb378` 0 → 1 | guild-sell-expansion (`world_guild.lua`) |
| Dungeon 0, floor 0: 11 actors in `0x76b970 + i·0xba4` (`+0x428` ≠ 0), HP ≤ max HP; BGM 5 | dungeon0-wipe (`world_dungeon.lua`) |
