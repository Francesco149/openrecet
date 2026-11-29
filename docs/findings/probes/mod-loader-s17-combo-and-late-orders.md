# Mod loader S17: what ends the Just Combo, and the late order pickup (2026-11-29)

For rebalance rows 2.1 (saying no keeps the combo) and 2.2 (orders not silently lost), `../recettear-mods/docs/mods/rebalance.md`.
Evidence: IDA (`all_ida.c`), `objdump` of `recettear.unpacked.exe`, `rd scan` over the scenarios named per row (win, native),
three live `rd` runs (`s17-req` unpoked and filed; `s17-ord` and `s17-late` POKED, so they are not reproducible
and were not filed). Builds on `mod-loader-s14-deals-orders-time.md`, `order-late-pickup.md`, `order-return-sale.md`,
`order-deadline-missed.md`.

Machines by `b5a8` (master `0x462403` dispatch): 0 `0x465372` (they sell to you), 1 `0x464af0` (request),
2 `0x4658ab` (shelf sale), 3 `0x4639f5` (new order), 4 `0x463cfb` (order pickup), 5 `0x464a26` (late pickup).

## 1. Every write of the combo `0x730b5c4`

The combo is read only by `0x4606fc` (the paid accept). Nothing else reads it, the HUD included. Writes:

| VA | where | when |
|---|---|---|
| `0x45edaa` (all_ida.c:62130) | roster build | every opening (the combo never carries into the next session) |
| `0x4606fc` | paid accept | `++` if `b584 == 1` (first offer), else `= 0`. In practice the `= 0` is never a 1 → 0 change: a later offer always follows an 8 / 40, which has already zeroed it |
| `0x465c7d` `mov [..],ebx` | shelf (2), state 8, first tick | the customer haggles back |
| `0x465756` `and [..],0` | seller (0), state 8, first tick | haggle-back |
| `0x465282` `and [..],0` | request (1), states 8 / 40, first tick | haggle-back / ask over 1.2 × budget |
| `0x4648ed` `and [..],0` | pickup (4), states 8 / 40, first tick | the same |
| `0x46443e` `and [..],0` (7 bytes) | pickup (4), state 17, first tick | "All set!" with a row empty (Recette line 2 "We're, uh, a little understocked on that...") |
| `0x463716` `mov [..],ebx` (6 bytes) | master, state 11, **every tick** | every visit that ends without a paid deal |

What leads to state 11 (the state set inside the machine tick; the master zeroes the combo on the next tick):

| b5a8 | path | player action | closeness | measured |
|---|---|---|---|---|
| 0 | 15 → 9 → 11 | offer ≤ floor `b580` (lowball; **the only way to turn down a seller**, Euria included: the dial has no cancel, `0x45ff31`; B on the Okay box = Start Again, state 6) | −1 at the decision (−1 more on the third offer) | `buy-lowball-walkout`: 9 at f4948 (3 → 2), 11 at f5035, combo 1 → 0 at f5036 |
| 0/1/2/4 | 8 / 40 → 11 | patience out after haggle-backs (`b584 == 0x460f16()`) | −1 on the third offer only | combo already 0 from the first 8 |
| 1/2/4 | 15 → 9 → 11 | ask ≥ ceiling `b580` (overpriced walk-out) | −1 | code |
| 1 | 3 → 17 → 18 → 11 | the picker's "Nothing" row = "we don't have it" (17: Recette line 2 "I'm so sorry, but we don't have any right now..."; 18: customer line 9) | none | **`request-refused-nothing`** (new, filed): 17 at f5814, 18 f5881, 11 f5965, combo 1 → 0 at f5966, closeness 4 = 4, gold the same |
| 1 | 4 → 16 → 11 | the item shown is not what they asked for (customer line 8) | none | code |
| 4 | 3 → 17 → 18 → 11 | "All set!" with a row empty | none; picks go back (`0x460eba`); **the order is gone** | `order-return-incomplete`: 17 at f7486, combo 1 → 0 at f7487 (`0x46443e`), 18 f7544, 11 f7589 |
| 4 | 4 → 16 → 11 | a pick that does not match (`0x460eba`) | none | `order-return-wrong-item`: 16 f7603, 11 f7648, combo 1 → 0 at f7649 (`0x463716`) |
| 5 | 2 → 7 → 11 | none (the late visit, below) | none | `order-late-pickup`: 7 f8590, 11 f8680, combo 1 → 0 f8681 |

**Refusing a new order does not touch the combo** (b5a8 3: Okay box No → 16 (customer line 17) → 17 (Recette line 12
"I'm sorry, I can't.") → master 13 → 0; no state 11, no write in `0x4639f5` or in master 12 / 13). Measured: `s17-ord`
(order-late-pickup@7590, combo POKED to 3, "Refuse" at f7885): 16 f7875, 17 f7928, 13 f7970, 0 f8002, combo still 3,
no slot written, closeness 12 = 12. S14's list ("a refused order" leaves through 11) was wrong on this point.
Accepting an order (15 → 10 → 12) does not touch it either.

State 11 itself: `--0x730b52c` (the leave counter, 32 ticks), the combo zeroed each tick, then master line 3 ("... Well,
they went home..."), A → 13 → 0. No EXP rows (only `0x4606fc` writes them), no gold, no closeness.

### What "saying no" is, per arm

- **Saying no:** request "Nothing" (1: 17 → 18 → 11); pickup without the goods (4: 17, then 11); new-order Refuse
  (3: already keeps the combo); turning down a seller = lowball 9 (0: 9 → 11).
- **Bad haggling:** 8 / 40 (any kind), 9 in kinds 1 / 2 / 4 (overpriced), patience out (8/40 → 11), an accept on a later
  offer (`0x4606fc`).
- **Neither (design call):** wrong item (1 / 4: 16 → 11); the late visit (5: 7 → 11).

### Hook (2.1): `customers.on_combo_break{reason, combo}` (cancellable)

No code patch needed. Use the post on the loop's sim call `0x4536cb` (`on_deal` already compares the tick there):
- keep `combo_prev`, and per visit the last state before the current one (`b534` history; a visit starts when `b534` goes 0 → 1);
- `combo_prev != 0 and combo == 0` = a break. Reason from (`b5a8`, the state before the tick, the state before 11):
  8 → `haggle`, 40 → `over_budget`, 17 with b5a8 4 → `no_goods`; 11 from 18 with b5a8 1 → `no_stock`, from 16 → `wrong_item`,
  from 9 → `lowball` (b5a8 0) / `overpriced` (1 / 2 / 4), from 7 with b5a8 5 → `late`; a break with `b534 == 0`
  after `0x45edaa` → `session` (not cancellable: new session).
- cancel = remember `keep = combo_prev`, write `0x730b5c4 = keep` after every tick until the visit is over (`b534`
  back to 0). State 11 re-zeroes it every tick, and pickup 17 is followed by 11, so the rewrite has to continue
  through the whole exit. Because only `0x4606fc` reads it, a single write when `b534` returns to 0 would also be
  enough. Per tick is safer if a mod shows the combo.
- Everything else on those arms stays as it is: the lines, the −1 closeness of a lowball (applied at the decision tick
  before any break), the picks returned by `0x460eba`, the leave counter.
- Alternative with patches: NOP `0x463716` (6 bytes) and `0x46443e` (7 bytes) behind a reason latch set by a post on
  the machine call. That is more fragile: `0x463716` is shared by every reason.

## 2. Orders: slot → queue → visit

- **Countdown** `0x45e67e`: `days − 1` on every slot with `active == 1`. There is no floor: days goes below 0 while
  the slot stays active (`order-late-pickup`: 3 → 2 → 1 → 0 → −1 at f1237 / 3142 / 5048 / 6954).
- **Queue fill** in the roster build `0x45edaa`, loop `0x45f826..0x45f8a7` (all_ida.c:62670): for slots 0..9 in
  order, `active == 1 && days <= 0` → a record at the **front** of the queue (queue positions 0..n−1 = the due slots in
  slot order; only the visit order `0x730b1a8` is shuffled, `0x45e505`): `{rosterEntry[s16 +12].customer, s16 +12,
  kind = 3 + (days < 0) (0x45f859 setl), +4 order kind, +16 qty, +8 days}`. The orderer's roster entry gets
  `[+4] = 0`, so it is not queued a second time that session.
- **Clear** at the end of the same function, `0x45fee7..0x45ff02`: `active == 1 && days <= 0` → `and [slot],0`
  (`0x45fefb`, 3 bytes). Days / kind / qty stay in the inactive slot. A new order taken in the same session takes the
  first free slot, often this one (`order-late-pickup` f7881), so the record is the only copy left by the visit.
- The early returns of `0x45edaa` (tutorial byte 179308, 179310, scripted `0x73dddb8`) come before both loops: on those
  openings due slots are neither queued nor cleared, and keep counting down.
- **Every queue record is served in that session**: the session ends only when visits started `0x730b528 ≥ count + 1`
  (0x462403, all_ida.c:65936). The only early close (`0x730b5e4`, `0x45e6a5`) is the tutorial's cancel box. Order
  records (3 / 4) always become a visit (kinds 0 / 1 can be skipped by `0x461303` / `0x460fa7`).
- **Queue kind → visit** (`0x463308`): kind 4 → `mov b5a8, 5` at `0x463314` (**imm byte at `0x46331a`**); kind 3 →
  `b5a8 = 4` at `0x463374`; then the shared block `0x46331e` loads `b56c` customer, `b570` slot, `b5d8` kind,
  `b5dc` qty, the qty string, and `0x46094a(days)` ("by tomorrow" / "in %d days").

### What reaches kind 4 in retail: not opening on the due day

Retail produces it, and it was measured (`order-late-pickup`): shop closed on the due day (day dword 18) → days −1 at
the next morning → the next opening queues `{.., kind 4, .., days −1}` → `b5a8 5` → `0x464a26`: state 7 = customer
line 18 (Louie: "Recette! I had an order, remember?" / "Try to be here next time, okay?") → 11. There is **no
hand-over, no gold, no item, no closeness change**; the combo is reset (f8681); the order is gone. The rebalance row's
"vanishes if you don't open" does not hold: retail does reach the late kind, but only as a scolding. An order is lost
(not silently) in two ways: (a) this late scolding, (b) the on-time visit answered without the goods (pickup 17,
`order-return-incomplete`, `order-deadline-missed` f7726–8359).

### Proposed intervention (2.2)

1. **Make the late visit a real pickup.** Route queue kind 4 to the pickup machine: set `b5a8 = 4` instead of 5,
   either by patching the imm at `0x46331a` (05 → 04) or with a loader hook at the queue advance. **Tested live
   (POKED):** `s17-late` = order-late-pickup@8458, `b5a8` 5 → 4 at the walk-in. The full pickup machine ran on the
   kind-4 record (qty 2, kind 5): "Hey, I asked for scarves. You got it?", pick rows, "All set!" with the rows empty →
   17 at f8672 → "understocked" → "Don't have it, huh? Ah well." → 0 at f8860; gold unchanged. A paid late pickup was
   not tested: there were no scarves in the bag.
2. **The game's own late line:** pickup state 2 says line 16 via `push 0x10` at `0x463dae` (imm `0x463daf`) →
   `call 0x460a1a` at `0x463db7`. For a late visit, pass 18 instead (an E8 site hook on `0x463db7`, or swap the imm
   while a late flag is set). Line 18 exists for the orderer (Louie measured). That it exists for every customer
   who can place orders is from the code only (`0x464a26` uses it unconditionally).
3. **No reputation gain:** the accept's closeness add is `add word [eax],bx` at `0x46467b` (state 15, after
   `0x460672` at `0x464640`: +5 / +2 / +1 + the Σ+N of the handed items, into `bank + 184848 + 4·b570`). For a late
   visit, skip it (NOP the 3 bytes while late), or restore the word in the tick post when 15 → 7. Payment
   (`state 7`, gold += ask) and EXP (`0x4606fc`) would still apply. Whether a late sale should earn EXP or extend the
   combo is a design question.
4. **(Optional) The on-time miss gets one late chance.** `orders.on_clear` (cancellable): leave retail's clear at
   `0x45fefb` alone. At the end of a pickup visit (b5a8 4, queue kind 3) that was not paid (it left through 17 / 16 /
   9 / patience → 11), re-arm: put `{1, rec[3] kind, days 0, rec[1], rec[0], rec[4] qty}` back into a free slot.
   The source slot is the j-th cleared slot for queue record j = `0x730ac94`, if it is still free and unchanged.
   The next morning's countdown makes it −1 → the next opening queues kind 4. Re-arm only from kind 3, so one miss
   gives exactly one late visit. Cancelling the clear itself (keeping the slot active) is wrong: the record is
   already in today's queue, so a paid pickup would come again tomorrow.

## Tests (scenarios + frames)

- 2.1 off (retail): every break above must fire with its reason, combo 0 after. 2.1 on: `no_stock` (`request-refused-nothing`
  f5966), `no_goods` (`order-return-incomplete` f7487), `lowball` (`buy-lowball-walkout` f5036) keep combo 1 through
  the visit end (f6050 / f7653 / f5168); `haggle` (`shop-session-week3` f4162 shelf, f7321 request), `over_budget`
  (f6110) still zero it; `wrong_item` (`order-return-wrong-item` f7649) and `late` (`order-late-pickup` f8681) per the
  design call. The sim must be unchanged with the row off (combo / closeness / gold traces equal to retail).
- 2.2: `order-late-pickup` (opening f7288, kind-4 record, Louie walk-in f8458): with the row on, `b5a8` 4 and the pick
  rows at ~f8641; line 18 instead of 16; no closeness change. A paid late pickup needs a new recording: the
  `order-return-sale` lineage (buy 2 Old Mufflers at the Market, as ors-1 did) with the due day skipped.

## Open

- A paid late pickup (closeness / EXP / combo with the patch) was not measured: no lineage with the goods and a
  skipped due day.
- Line 18 for orderers other than Louie: from the code only.
- Kind 1 over-budget closeness: S14 measured "nothing". The kind-4 `−1` (`0x4646d0` area) is still from the code only.
