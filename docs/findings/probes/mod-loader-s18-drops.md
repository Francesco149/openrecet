# Mod loader S18 — enemy drops, chests, bosses, item use (static, + the loader's tests/lua/drops.lua)

## Enemy drop `0x42e1a6(actor)` (L29581; calls `0x42ea2b`, `0x431337`)
One `rand() % 1000` against five cumulative weights (floats `0x438bef4 + 4k`, × 1000): kinds 0 / 1 = fixed lists
`0x52b98c` (ids 4001..4033; `rand % (cap+1)`, cap = min(7 | 19, (floor + 2·dungeon)/3 + 4 | 7); boss classes skip
them), kinds 2 / 3 / 4 = the enemy's own item at rarity 0 / 1 / 2 = `0x43183e(type = actor+0x424, r, variant = actor+0xae4)`
(table `0x53f8e8`, a lookup, no rand), else nothing; one more `rand()` at the end. Unappraised = `rand & 1` unless merchant
level + 1 ≥ item byte +0x47. Weights refreshed by `0x435fbb` after every roll / stage load / trip start: `w = max(base,
base + slope·(n − thr))` capped (thr `0x5c4ffc`, base `0x5c5010`, slope `0x5c5024`, max `0x5c5038`; boss floor kinds ≥ 2
`0x5c504c`: .3 / .1 / .05), kill counters `0x438bf24[k]`. Spawn `0x44b0f3(party *0x56da1b8, x, y, z = actor+0x3e4..,
id + 7, 1, 0, unappraised, 0)` → `0x44af50` (5 rand draws; callees rand / CRT only). Measured under the loader
(dungeon1-run, weights × 3 for unfound ids): 6 rolls, the multiplied weights gone after each roll.

## Chests `0x43824b(x, y, z)` (L37754; open arm call `0x43a5b5`)
Tier `rand % 1000` vs `0x438bedc[6]` (→ `0x6a46f90`), `0x435dcd(0, tier)` re-weights (its reset writes the picked
tier's WEIGHT, not its counter — static), item = weighted walk of the item table (bytes +0x44..0x46: v ≥ 10 → tier v/10,
weight 11 − v%10; else tier v, weight 1). Spawn `0x44aef0(owner, x, y + .5, z, id + 7)` (call `0x4385ea` for the tier
pick). Fixed: d1 14F's first chest 3020 once, d5 29F / 59F lists. **Boss floors spawn no reward chest**: a boss's loot
is its own kill roll (at most one item). Bosses with actor +0xb40 or +0xadc ≠ 0 return before the roll.

## Encyclopedia seen (correction of S11's note)
`0x49126b`: of 100 rows of 0x48 bytes at bank + 0x279d8, the row whose dword +0 = the item's category (+0x38); byte
+7 + the record's sub-index (+0x3c). Marked only when an appraised item enters storage (`0x468d22`), never at a
dungeon pickup.

## Item use in a dungeon (pause Items "Use", `0x47ff40` L91147..91222)
Food `0x4849a6(h, int *dHP, int *dSP)` (1–2 rand; HP `0x56db0bc`, SP `0x56db0c0` floats, clamped; forces HP ≥ 1),
medicine `0x484bcb(h)`; both act on globals only. Gates: stage ≥ 1, `0x56dae9c == 0 && 0x56daea4 == 0`, room to heal.
Bag `0x438b5ec` compacted, length `*0x5c5a98`; `0x468fd0` needs the menu cursor.
