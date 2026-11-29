# Mod loader S18 — payment amounts, the night's verdict, what a dungeon run costs

Static (IDA `all_ida.c`) + the loader's `tests/lua/debt_trips.lua`. Bank `v0 = 0x44e3798 + 188360·slot`.

## Amounts: `0x48d997` (L101202), one exit `0x48da6c`
Story: by period end `0x482059` (`7·((d−1)/7+1)`): <9 10,000, <16 30,000, <23 80,000, <30 200,000, else 500,000 (pe 0 → 300, dead).
Survival (mode `+0x2dd64` == 2): week `day/7 + 1`: 20,000 / 80,000 / 200,000 / 500,000 / 1e6 / 2e6 / (w−4)·1e6. Byte
`+0x2bc56` → ÷ 100. Every immediate is shared between modes: scale at the return. Callers: the day summary `0x48da71`
(call `0x48dae1` → cache `0x74b2f4c`; `0x48db45` = the daily rating's divisor), the pause calendar `0x482939` every frame.
Readers of the cache: countdown `0x48e081..0x48e0eb`, the short check `0x48e37c`, the collection form `0x48e865` / `0x48ea40`.

## The night (L101498..101611)
Z on a pay night: `74b2f0c` = 1; gold < cache → `74b2f10` (short). Countdown: `paid/50 + rand % max(paid/50, 10)` a
frame, capped, `sub [gold]` at `0x48e0f1`; gold 0 → `74b2f54` (broke). A press: broke → script 0/5, day 36 → 1/19,
else 0/4. Fade end (`0x48de22..`): `(paying && short) || story day 8 / 36` → `798 = short`, `79c ? ending : game-over
scene 2`. A partial payment takes all the gold. No save field carries a shortfall.

## Periods per dungeon run
Departure `0x45c31b` `inc [ebx+0x2c3f0]` (guild depart commit); exit `0x44330b` (portal) / `0x48f9b0` (result screen) +1,
+1 more with the owed stop `+0x2ce08`. Map guild gate `0x49df0d`: off when period ≥ 3, or ≥ 2 with a stop owed
(`7d 1d` at `0x49df15`, `cmp eax,ebx(2)` at `0x49df17`). One-period runs: NOP the departure, gate = period 3 with a stop owed.
The map's "2 periods" box is baked art (`item_win.tga` band 0, quirk §118).
