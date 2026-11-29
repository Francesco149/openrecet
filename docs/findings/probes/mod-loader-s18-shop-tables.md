# Mod loader S18 — the window table's unreachable place, house discard, fusion's copy choice

## Window table after the second expansion (verified on a crafted tier-2 save)
Save crafted from `64d43650865f` by retail's own re-layout (`0x4864fd(bank)` with tier `Bd 0xb378` = 2), written back to
slot 19. Origins `Bd 0xb384 + 2t` / `+1` (defaults `0x5cf864 + 80·tier + 8t`, copied only at an expansion by `0x48ffd9`);
tier 2 and 3: t3 (14, 1) 4×1, t5 (11, 0) 1×4. Retail's cell map (`0x48960d` → `0x74b28e8`, 20×15): row 0 cols 11..14 = 3
(t5), col 14 rows 1..4 = 4 (t3): cell (14, 0) has the wall (15) on its right and t3 below → nothing can face it or stand by
it: the table works as 3 places. t3 one row down ends behind the tall cabinet (looked at); t5 one col left `(10, 0)` is
clean (cells 10..13 each with floor below; (14, 0) floor). Origins are read at stage build: changing them live moves the
cells but not the models until the next load. A Continue does not pass through `0x436f97`'s call sites; the load into the
working bank is `0x490259`.

## Throw Away at home
The pause Items page `0x47ff40` has Use / Throw Away (labels `0x5ccaec`), opened only when `0x6a499a8 == 1 && *0x68dd2f0 ≥ 1`
(open `0x47ffbe`, render `0x4819a5` / `0x4819db`; `*0x68dd2f0` = stage kind, 0 = house). With the stage test NOPed it works
in the house (looked at: "Discarded Tough Clothes.", storage 32 → 31). Its drop queue `0x438b554[20]` / `0x438b550` is
read by the dungeon tick `0x48b844` (stage ≠ 0) and cleared only by a pause opening `0x47f2f6` or `0x436623`: a house
discard left queued would fall out on the next floor.

## Fusion (static)
Copies counted in storage only (`0x469118`; shelves never). `0x469155(id, qty, plus)` (only call `0x492ea4`) fills a +N
budget starting at 15: exact match, else the smallest copy above what is left, else the largest below. The confirm box is
"Fusing %s.<BR>Continue?" (`0x5cfcf0`, `0x434def` at `0x49302f`) about the output. Remove-one-handle helper `0x469241(h)`.
