# Mod loader S14: the price decision seen from outside, the order countdown's call, what a town trip costs (2026-11-28)

Retail facts met while building `../recettear-mod-loader`'s `mod.game.customers.on_deal`, `mod.game.orders` and
`mod.game.time` (API 1.13). Evidence: IDA (`all_ida.c`), live under the loader (wine, `tools/rml`, lockstep replays
of the scenarios named below; `tests/lua/world_deals.lua` 20, `world_orders.lua` 6, `world_time.lua` 12 checks).

## The price decision, one tick at a time

Every machine with a price dial — kind 0 `0x465372` (the customer sells), 1 `0x464af0` (request), 2 `0x4658ab`
(shelf sale), 4 `0x463cfb` (order pickup) — decides inside ONE tick, in state 15, once the Okay! box `0x4622d9` has
counted to 15. Seen from outside the tick (state before → after):

| 15 → | meaning | closeness word (bank dword 0xb484 + roster slot, low s16) | later |
|---|---|---|---|
| 7 | accepted | +5 / +2 / +1 by `0x460672` (kind 4: + the sum of the handed items' +N); −1 first if this was the third offer (`b584 == 3`) | paid when the accept line is confirmed: 7 → 10, gold ± ask, `0x4606fc` queues the EXP rows (`0x730b5c0` = 1) |
| 8 | the customer haggles back | −1 only on the third offer | its first tick zeroes the combo `0x730b5c4`; leaves when `b584` == patience (`0x460f16`: hearts 0 → 2, 1..4 → 3, ≥ 5 → 4) |
| 9 | refused, walks out | −1 | leaves through the master tick's state 11 (`0x462403`), which zeroes the combo |
| 40 | kinds 1 / 4 only: ask > 1.2 × budget `0x45ecc0` | kind 4: −1 (code, not measured); **kind 1: nothing** (measured) | shares state 8's arm (combo zeroed, patience) |
| 6 | Start Again | — | — |

All of it is gated on the tutorial flags (bank bytes 179308 / 179310) as §23 of `customer-service-haggle-RE.md` says.

Measured on `shop-session-week3` (12 decisions; frame = the tick after which the state had changed):

| frame | customer | kind | ask / base | round | → | points | EXP rows |
|---|---|---|---|---|---|---|---|
| 3714 | Alouette 19 | 1 | 5920 / 4550 | 1 | accept | +1 | combo 2, total 12 |
| 4161, 4310 | Old Man 15 | 2 | 2940 / 2800 | 1, 2 | 8, 8 (leaves: hearts 0) | 0 | — |
| 5396 | Arma 9 | 2 | 1470 / 1400 | 1 | accept (near) | +2 | near 15, combo 2, total 17 |
| 6109, 6187 | Charme 3 | 1 | 2800 / 2800 | 1, 2 | 40, 40 (leaves) | 0, 0 | — |
| 6746 | Man 14 | 0 | 2730 / 4550 | 1 | accept | +1 | combo 2, total 12; gold −2730 |
| 7320, 7531, 7718 | Guildmaster 11 | 1 | 2500, 2420, 1950 / 2300 | 1, 2, 3 | 8, 8, 40 | 0, 0, −1 (third offer) | — |
| 8183, 8406 | Old Man 15 | 2 | 4420, 4270 / 3400 | 1, 2 | 8, accept | 0, +1 | total 10 |

Also `order-return-sale` f8089: Louie's pickup (kind 4) accepted at the target on the second offer = +5, the level-up
latch `0x730b53c` = 1, EXP "just" 30 with no combo row; `buy-lowball-walkout` f4948: kind 0 at 834 / 4550 → 9, −1; the combo was 1 on that tick and read 0 once the customer
had left.

**The "Just Combo" is a first-offer combo.** `0x4606fc` extends `0x730b5c4` when the accepted offer was the first
(`b584 == 1`) whatever its grade, else zeroes it; the combo row is 2^streak (cap 128). In the session above a plain
accept at 130 % (grade 0) gave combo 1 → EXP 10 + 2. What ends a streak (every write of `0x730b5c4`): a haggle-back /
over-budget answer (states 8 / 40, first tick), an accept on a later offer (`0x4606fc`), an order pickup answered
without the items (kind 4, state 17), **any visit that ends in the master's state 11** (walk-out, patience out, a
refused order or offer: every exit but a paid deal, which leaves through 10 → 12), and the session's roster build
`0x45edaa`. So a streak never survives a customer who leaves without a deal, and never carries into the next session.

## Orders: where the countdown runs

`0x45e67e` (days − 1 on every active slot) has ONE call site in the exe; a call-site post there is "the morning,
after the countdown". On `order-deadline-missed` it ran at f1682 / f3703 / f5507 / f10219 (the first three are the frames
the probe read the slot change at), 17 ticks after the day dword moved (f1665, f3686, f10202): a watcher on the day dword still sees
yesterday's `days`.

The order's item is a KIND index: name at `0x6a5db98 + 76·kind + 32` ("scarves", "bracelets"; plural only).

### An order on its day: slot → visit queue

Measured on `order-return-sale` (Louie's 2 scarves): at the opening f6454 (`cc08` 10 → 4) slot 0's active flag goes
1 → 0 and the queue `0x730aca0` (count `0x730ac98` = 2) holds `{2, 0, 3, 5, 2, 0}` / `{15, 17, 0, 0, 0, 0}` — record =
{customer, roster slot, kind, order kind, **qty, days**} (the loader's binding had the last two swapped). Visit order
`0x730b1a8` = 1, 0: visit p serves `queue[order[p]]`. `0x730b528` (visits started) reads 1 from f6601 (customer 15
walks in), 2 from f7022 (Louie, `b5a8` 4), 3 at f8258 after he left. Until then the order exists only in the queue.

## What a town trip costs

Two words: the period `bank dword 0xb0fc` (0 morning .. 3 evening; 4 ends the day) and an **owed stop**
`bank dword 0xb382` (`0x45105a0`).

| where | what |
|---|---|
| `0x49174e` (Market / Merchants' Guild scene init) | owed = 1 |
| `0x45e053`, `0x45e1a5`, `0x45e2dd`, `0x45e3dc` (the updates of scenes 13..16 — 13 Chapel, 14 Town Square on `town-rounds-week3` — on the way back to the map; code, not measured: the flag was already 1 there) | owed = 1 |
| house tick `0x48670f`, free roam (`cc08 == 1`, no submenu), owed == 1 | owed = 0, period + 1 (the walk home), the 1-in-5 news roll |
| Adventurers' Guild `0x45c051`, departure | period + 1; owed untouched (the guild never sets it) |
| dungeon exit `0x442cef` (portal) / `0x48f931` (result screen) | period + 1; owed ≠ 0 → owed = 0, period + 1 more |
| map init `0x49de20` | the Adventurers' Guild is off at period ≥ 3, or ≥ 2 with a stop owed |
| shop session end `0x462403` | period + 1 |

So: any number of stops = 1 period, charged on reaching home; a dungeon run = 2 (departure + exit) and leaves you on
the map owing nothing (home is then free); **a stop before the guild makes the run 3**, and a stop after the run
costs the usual 1 on the way home. The map's own box (engine-quirks §118) says "This action will not take any
time" for every place and "Going to a dungeon will take 2 periods of time" for the guild in all of these cases.

Measured (`tests/mods/time_log` in the loader repo):
- `town-rounds-week3`: Market in at f288 → owed 0 → 1; Town Square, Merchant's Guild, Chapel and the Adventurers'
  Guild (in and out, no run) change nothing; home at f3844, period 0 → 1 and owed → 0 on the next tick.
- `dungeon0-wipe`: departure f1032 period 0 → 1; the wipe's result screen → map at f4201 period 1 → 2; home at f4910,
  no change.
- `obsidian-first-trip`: departure f637 period 0 → 1.
- `dungeon0-wipe` with the owed dword set to 1 by the test at f3000 (inside the dungeon): the same exit at f4201
  takes period 1 → 3 and clears it. With the guild not clearing the flag (first bullet), a stop before the run = 3.

## Leads (code only, not measured)

- **(Moot: `0x41ee24` is the dead mode-3 staff roll, engine-quirks §170; see `mod-loader-s15-save-pickers.md`.) The ending's clear-data save writes save slot 0.** The credits function (all_ida.c:19070..19106, counter
  `0x76b96c` ≥ 6244) asks once (`0x434ed2`); Yes sets header word `0x56e5788` = 1, the work bank's byte
  `0x450f429` = 1 and calls the save commit `0x4905a8(0x438b1e0)` — the WORK slot index (0) used as the save slot —
  whatever bank 0 holds; No commits the header only (`0x4905a8(-1)`).
- **The pause Save page's cursor starts on `0x56e578c`**, the bank the run was loaded from (set by the title picker
  and by each pause save); for New Game + / Survival that is the source save.

