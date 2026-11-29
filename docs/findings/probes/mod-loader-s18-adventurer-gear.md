# Mod loader S18 — adventurers as customers: what they take off the shelves, what they wear after paying

Static (IDA `all_ida.c` lines below) + a retail check: `tests/lua/gear.lua` in `../recettear-mod-loader` calls
`0x460b93` directly on 400 crafted gear states (house, save `64d43650865f`) — the Lua mirror (`customers.retail_equip`)
gives the same slot every time (127 worn, 75 with a hint). The port has the same logic (`src/customer_service.c`
`cs_kind_select`, `item_equip_check`, `cs_adventurer_equip_upgrade`; its "REQUEST slots" at `+0x2ceb4` are the worn gear).

## Records
- Customers 2..9 = adventurers 0..7 (Louie, Charme, Caillou, Tielle, Elan, Nagi, Griff, Arma); `0x461444` tests `(b56c − 2) < 8`.
- Gear = bank + 183768 + 108·customer: `+0` level, `+4 + 4k` (k 0..4) worn, slot 0 = weapon; `+0x18 + 4k` the copy restored
  after a dungeon run (`0x48f848`); equal in the shop, a sale writes both. Handle bit `0x20` = theirs.
- Item record `+0x18` wearer mask, `+0x2c` equip class; class list per adventurer `0x5c6f04[20·id]` (−1 ends; [0] = weapon class).
- `0x48093f(h, out[4])` stats (+N on the largest positive stat). `0x49ed12(a, b)` ≠ 0 = different family ({13,14}, {9..12},
  {15,16}, else its own). `0x468ddc(id, slot, h)` "can wear": mask, slot 0 weapon class, class in the list (−1 slot also
  class 0), one per family among the other worn slots. Never compares stats.

## Shelf pick `0x461303` (L64223)
Pass 1 (always): every customer's likes (attribute mask / kinds) + budget. Pass 0 (adventurers, `rand()%5 == 0`, no news
event): "fits some worn slot" (`0x468ddc`, empty slots skipped). Both meet at `0x46168a` (want); budget `0x45ecc0` call at
**`0x46169c`** (×1.2f on row 0 cols 1..4, 11..13), `price < budget` → `b5a4`. Neither pass compares stats.

## Sale `0x460b93` (L63764), called at `0x465c50` (walk-in), `0x4651ea` (request), `0x464850` (order pickup)
h = `bc8` (order return's pick) else `b5a4`. Slot by slot: worn, can wear, same family, one stat strictly higher than the
kept item's and `(float)sum·1.5 > sum_old` → worn there. After each slot, the hint `0x5c6c34` (the upgrade box's slot,
`0x46602e`, written at `0x466759`) wins without a test — so with a hint only slot 0 is tested. Nothing fits → the item is
gone (paid for). Return value unused by the callers. **Retail wears downgrades:** {10,10} → {11,3} passes.
