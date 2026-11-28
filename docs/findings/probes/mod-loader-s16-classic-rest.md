# Mod loader S16: the budget check on the dial, gear stats and the item window, Market render, news text (2026-11-28)

Retail facts met while building `../recettear-mod-loader` API 1.15 (`customers.limit`, `items.stats / on_window`,
`news.text`, `on_draw(fn, "guild")`) for the rebalance mod's 1.5 / 1.9 / 1.10. Evidence: IDA (`all_ida.c`, disasm
checked where marked), live under the loader (wine, `tools/rml`; `tests/lua/world_deals.lua` on `shop-session-week3`,
`tests/lua/classic_rest.lua` on `market-buy-display`).

## The budget check (state 0xf of the request and order-return machines)

- Request `0x464af0` (b5a8 1), all_ida.c 67402–67466: on Okay! (`0x4622d9` → 1): if `b584 == 3 && !f404` the
  closeness word `Bd 0xb484 + slot` is decremented FIRST; then `(float)budget · 1.2 >= (float)ask || f404` → the
  usual branches (9 walk-out / 8 pushback / 7 accept), else **0x28** (over budget). `budget = 0x45ecc0(b56c, b570)`
  is taken after that decrement. `1.2` is a double constant (x87 53-bit = an IEEE double product).
- Order return `0x463cfb` (b5a8 4), 66865–66873: the same decrement, then `(float)(b5dc · budget) · 1.2 >= ask` —
  **no f404 bypass** here (the tutorial skips only the request's check). b5dc = the order's item count.
- Kinds 0 / 2 never check a budget.
- `0x45ecc0(id, slot)` (61896): `v = i16 word / 10` (C truncation), cap 10; `lo + v·(hi − lo)/10`.
- **Measured** (`shop-session-week3`, all 6 request decisions): the prediction `ask > budget·N·1.2` read while the
  price is confirmed (state 15) ⇔ retail's 0x28, every time. Woman (id 11, "some food"): rounds 1 / 2 at 2,500 /
  2,420 passed the check (level 1 → budget 101,350), round 3 at 1,950 failed: the third offer's −1 point took her to
  level 0 first (budget 1,500, max 1,800).

## Gear stats

- **`0x48093f(handle, int out[4])`** (91625–91662, disasm checked: `and esi,0xf`, strict `jle`, `test ecx,ecx / jl`):
  `out[k] += rec +8 / +0xc / +0x10 / +0x14` (ATK, DEF, MAG, MDEF, signed), then **+N (handle & 0xf) is added to the
  single largest positive one** (ties → the earliest: ATK > DEF > MAG > MDEF; all ≤ 0 → N ignored). Handle bits 4 / 5
  are not read. Pure (writes only `out`). Checked against the rule on all 330 gear records at +0 and +3 (660 handles).
- Leader totals `0x4844ef` (94029–94088): the five equipment handles of the adventurer record (108 B at
  `0x4510648 + bank·188360 + 108·adv`, dwords +1..+5) through `0x48093f`, + the record's level stats (+0x2c..+0x38)
  → `0x56db0ac..b8` (ATK, DEF, MAG, MDEF). Nothing else writes those four.
- Food uses the same fields otherwise: ATK = HP restored, DEF = SP (`0x4848c4` / `0x484948`): plus stripped, then
  `v + max(1, v·N/5)` when N ≠ 0.
- **Record +0x2c = equip type** (parsed from the category name by `0x49ed75`): weapons Swords 1, Daggers 2, Staves 3,
  Bows 4, Gloves 5, Spears 6, Claws 7, Arm Parts 84; body Clothes 9, Robes 10, Breastplates 11, Armor 12; Bracelets 13,
  Shields 14; Hats 15, Helms 16; Scarves 17, Shoes 18, Necklaces 19, Charms 20, Capes 21, Rings 22.
  `0x468d6b(handle, adv)`: usable iff `(1 << adv) & rec+0x18` and the type is in the adventurer's list
  `0x5c6f04 + 80·adv` (−1 ended; first entry = the weapon type). `0x468ddc(adv, slot, h)`: slot 0 = the weapon type.
  `0x49ed12`: one item per family ({9..12}, {13, 14}, {15, 16}; each accessory type its own).
  (Code-read by a subagent; the lists not re-checked live.)

## The item window

- **`0x469b3a(float x, float y)`** (71193): the selected item's box, `0x734b998` = the handle (−2 "Equip optimum
  items", −6 another text). Box quad at (x, y + 332, 640 × 160). When `0x7337210[0x734b968] > 0` or mode `0x734b96c` ∈
  {2, 3, 4}: description rows at (x + 80, y + 368 / 394) (`0x47ca05`, scale 0.8, colour `0x5c7184`); if bit 4 (`???`)
  is clear: "Base Price- / Purchase Price- / Sell Price-" (scene 6: `0x491612`) at (x + 80, y + 420), "Number
  possessed-" at (x + 304, y + 420), the news trend word ("Price Up" … at scale 0.6) at (x + 80, y + 446). The box's
  bottom right carries "Button 3: Item Details".
- **Item Details `0x46a336`** (71589; Button 3, drawn right after `0x469b3a` by its callers): for ids < 3000 a stat row
  from `0x48093f` — the non-zero stats as `ATK+x DEF+x MAG+x MDEF+x` (`ATK-3` when negative) — and a portrait per
  adventurer passing `0x468d6b`. Unappraised items still get the row here. This page is the only place retail prints
  gear stats outside the dungeon's Equip preview (`0x481573`: no preview for bit-4 items).

## The Market / Merchants' Guild render

- Scene render **`0x494a73`** (one caller, site `0x490e3a`): backdrop + standees, then `0x49404b` (menus), `0x46b00a`,
  `0x43537e`, `0x491de0`, `0x435747`, `0x435117(0)`. `0x493616` (called from `0x49404b`, site `0x4944bd`) draws only
  the fusion recipe page (option type 3), not the scene.
- Main menu (mode 1) in the Market: three options (types 0 Buy, 1 Sell, 5 Leave) in a six-row panel — rows 4..6
  (virtual y ≈ 180..280, x ≈ 300..620) are empty.

## News

- The active list's market entries are news ids 1..37 (price up / down / crash, fads with rate 0 = trend 'd' 100);
  ids 38..80 are category −100 one-day lines (headlines only, never in the list). `days = 1` = the next morning's
  expiry pass ends it.
- Body `<` + 2 bytes = the splice point for the target item's plural (target > 10 → `0x4681f6` slot), as the
  generator does (news-daily-RE.md "'<'-splice"); `active()` bodies keep the marker, the headline has the name.
- Definition `+0x80` name is English for item / category rows ("Swords", "Shields", "Candy") and SJIS for attribute
  rows (食品, 防具): not usable as display text.
