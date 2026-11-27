# Mod loader S13: a pause-menu entry of an unknown type, the save / load call sites, roster slots (2026-11-27)

Retail facts met while building `../recettear-mod-loader`'s pause-menu pages, `mod.store` and the customer ledger.
Evidence: IDA (`all_ida.c`), port `src/scene_pause.c` / `src/customer_service.c`, live under the loader (wine,
`tools/rml`, save `64d43650865f`; `tests/lua/store.lua` 35 checks).

## Pause list: what an entry type outside 0..6 does

List build `0x47f2f6` (one caller, the ramp == 3 arm of the pause trigger): types `0x74b2844[8]` (default-filled
0..7, then the real list), count `0x73e154c`, pitch `0x5cc678` = (11 − count)·12. Retail's longest list is 7
(dungeon: Status, Items, Equip, Encyclopedia, Options, Save, Exit); the array has room for 8.

For a type-7 entry (probe: inserted before Exit Game, count 8, pitch 36):

| where | behaviour |
|---|---|
| render `0x4820ba` rows | icon as any row; label src = (384 or 544, 7·40+1)–(+160, 320) in `bmp/pause.tga` — fully transparent (alpha 0 in both columns; rows 8, 9 and 12 too, row 10 is not) |
| nav `0x480614` | the press animation `0x74b2870` runs 1..15 as for any entry; at 15 the per-type init is skipped (`> 6` returns); at 16 `!= 4` ⇒ the pause closes (`0x45337b`) |
| update `0x47fa76`, slide == 10 | the type switch has no arm: nothing runs |
| render, slide > 0 | the page switch has no arm: nothing drawn; the selected row still slides to (32, −8) and the others fade, the calendar block slides out (all driven by `0x74b2880`) |
| render tail | `0x43537e(4, 0)`, the hand `0x435747`, the message box `0x435117(1)` — the hand is last of the menu art |

So an extra entry needs only: the list edit after `0x47f2f6`; at animation 14 on that entry skip the nav call and set
`0x74b2870` = 15, `0x74b288c` = 0, `0x74b2880` = 1, `0x74b2884` = 1 (what retail's own commit does); its own input
after `0x47fa76` while the slide is 10; close as the Encyclopedia does (`0x74b2884` = 0, `0x74b2870` = 0, hand hidden
`0x435612`). Verified live: open, rows, close, the pause stays up, Save and Exit Game work after it.

"Returning to title screen. Are you sure?" starts on **Yes** (one more A press leaves).

## Save / load call sites

| call | sites | role |
|---|---|---|
| `0x4905a8(slot)` | 7 in IDA: the pause Save commit; the ending's "Save the game?" (Yes: slot = `0x438b1e0`, No: −1); `−1` (no bank copy) from the pause Options exit and three title paths | working bank → save bank + checksum (dword `0xb7f1`) → `save.dat` |
| `0x490259(slot)` | 1 (the title picker's confirm: Continue, and New Game + / Survival through the same picker) | save bank → working bank |
| `0x47f172(i)` / `0x47f1a0(i)` | store: the Adventurers' Guild entry (0), the Save commit (1); restore: the Save commit (0 in a dungeon, then 1) | working bank ↔ backup i (`0x741bee0 + i·0x2dfc8`) |
| `0x4902aa()` | 1 (Clear Save Data) | re-seed every bank |

A pause Save in the house runs store(1) → commit → restore(1) (probe: the loader's store saw `restore` right after the
write). After Exit Game → title the scene id `0x438b1c0` is 0 before any load.

## Roster slots vs customer ids

The closeness array (bank dword `0xb484 + i`) is indexed by the roster scan's candidate cursor, which is stable
because it only depends on the records' `active` field (`+0x514c`): records 2..49 in order, one slot each, three for
13..17. On en-1.108 (16 active records):

| id | name | slot | | id | name | slot |
|---|---|---|---|---|---|---|
| 2 | Louie | 0 | | 11 | Guildmaster | 8 |
| 3 | Charme | 1 | | 13 | Woman | 9–11 |
| 4 | Caillou | 2 | | 14 | Man | 12–14 |
| 5 | Tielle | 3 | | 15 | Old Man | 15–17 |
| 6 | Elan | 4 | | 17 | Girl | 18–20 |
| 7 | Nagi | 5 | | 18 | Euria | 21 |
| 8 | Griff | 6 | | 19 | Alouette | 22 |
| 9 | Arma | 7 | | 20 | Prime | 23 |

Records 10, 12, 16 and 21+ are not active. Probe values on the day-16 save: Louie 7 points, Charme 4, Guildmaster 10
(hearts 1), Woman 7 / 6 / 6 over her three slots, Old Man 10 / 10 / 10 (hearts 1 on the first), Alouette 1, Prime 2.
The townsfolk copies are not always equal to the first slot.

## The price dial is state 6 in the request machine too

`shop-session-week3` f3112–3841 (Alouette, `b5a8` 1 = a request, "a treasure"): `0x730b534` runs 1, 2, 3 (the item
list), 4, 5, 6 (the dial: f3494–3568), 15 (decision), 7 (accept), 10, 12. State 6 is the dial for kinds 0 and 2 as
well (customer-service-haggle-RE.md), so "state == 6" = "the player is setting a price" for kinds 0 / 1 / 2.

## One texture per glyph, and addresses come back

Retail's text builds one D3D texture per glyph (`0x47cf22`, 200 cached at `0x73dde44`, eviction by age) with plain
`CreateTexture`, and frees UI file textures at scene changes (`0x4718d2` / `0x471905`). A tool that keys anything on
texture pointers (the mod loader's texture → path map) must drop an entry when the device creates a new texture at
that address, or a glyph inherits a freed file texture's identity.

