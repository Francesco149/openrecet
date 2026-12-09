<!--
  The ONE hand-edited status block. tools/gen_port_ledger.py injects everything below the
  marker into docs/STATUS.md's "Current front". Keep it short (60-second read) and ONLY
  open/forward-looking: when an item resolves, move its story to PROGRESS.md / findings in
  the same edit. Old snapshots: docs/archive/FRONT-*.md (the last full one, with the whole
  2026-10..11 arc: docs/archive/FRONT-2026-12-09-full.md). PORT-DEBT: docs/port-debt.md.
-->
<!-- FRONT:BEGIN -->
**Methodology:** in-process retail host (rhost, `docs/audits/2026-10-13-methodology-reset.md`). Retail runs inside
our process deterministically; the port replays the same recordings and must match per tick (RNG + state hashes,
goldens v3) and by byte-identical `save.dat`. Agents author recordings with `./rd` (`tools/drive/README.md`).

### Where it stands (2026-12-09)
- **The whole game is ported and verified on every recorded path**: prologue → shop days → all five dungeons
  (Lapis 1F..100F, Crystal Nightmare 1F..30F), every boss, every adventurer joining, the story scenes, the ending,
  New Game+, Endless, both Survival modes, Boss Rush. Last gate run **222/222** (160 scenarios, Windows `-j8`,
  2026-11-24); corpus triage identical except legacy traces (below). History: `PROGRESS.md`.
- **Retail coverage** (`findings/retail-coverage.md`, headline in `STATUS.md`): 85.0 % of the game code's basic blocks
  run in some recording (223 scenarios, 2026-12-09); every unreached sim function is a debug path or dead code (mapped).
- **Port source unchanged since d773cbdd (2026-11-24)**; 2026-11-25..12-08 went to mod-loader findings.
- **What is left** = the open items below: 43 registered PORT-DEBTs (mostly render side), a few known state
  residuals, reachable-but-unrecorded branches, and render / audio parity (checked far less than logic).

### Open — port parity (agents can do these without the owner)
1. **Sim-relevant PORT-DEBTs** (`port-debt.md`):
   - FUN_00432e50 `collision_query.c`: the customer-service ground height + chr shadow still use the semantic port (no
     retry passes; retail accepts ground > 5 below on pass 3, quirk §142) → move the callers to `map_collision.c`.
   - FUN_0049a59e `scene.c`: the Continue arm's stock / equip validity sweeps and title entries 4 / 6.
   - `scene.c` save bank pinned to 0 (retail: DAT_0438b1e0); `sim.c` loading pump: the legacy `{bgnpcseed}` pin hides
     an unknown draw sequence in retail's primary load (`scene1-rng-stream-parity.md`).
   - FUN_0046c9a2 dialogue `windowpos` handler (box_pos_mode / off) unresolved.
   - 67 legacy kindless `PORT-DEBT(tag)` markers in `src/` are not in the registry (`findings/port-gaps-2026-12-09.md`
     §1: 41 stale, 10 cross-refs, the rest live) → delete the stale ones, re-tag the live ones in the registered shape.
     Live sim: the NG+ / Survival picker lists all slots (retail's FUN_0049b4f4 filters to finished banks).
2. **Known state residuals** (seen in portstate / portblock, not hashed):
   - INGAME order: retail ticks FUN_00406584 (hand slide) BEFORE the dialogue / choice poll (LABEL_112), the port after
     (choice-box slide countdown 1 ahead, 3 scenarios).
   - DAT_09643524 stays 2 after a fold in retail (the port zeroes it; mirror only); the item info panel's FUN_00465db4
     sets b55c (render-coupled FUN_00469b3a); dialogue bgset DAT_073a3df0 rises 1-2 frames late.
   - records A (0x69b2f80) last-ulp residue (not hashed).
3. **Reachable, never recorded** (`where.py --top`, `retail-coverage.md`): the Tielle-boss arrow guarded by Charme's
   counter; Griff skill 5 on a 1-HP enemy; FUN_0049a59e resume, FUN_004922c0 guild tick, FUN_0047b2e7 ESC dispatch;
   boss-card rows not reached (player dies, Ohm's burst-shot hit, Charme's intros / revisit, Tielle's revisit, the
   jellyfish ≥ 8-actor skip, crabs in `dungeon3-deep`); records B type 36 / moai variant > 0; who sets `+0x2bd14`
   (80F seen); Euria's fixed relics (5404 / 5013 / 5111 by decor); 7/10's NG+ replay, 17/42's alternate gate.
4. **Legacy traces with Frida-era `{rngseed}` pins** (`day2-save-commit` 62 pins, the `cad868` first-customer family):
   the pins re-seed both sides and can hide divergences → replace with `rd`-authored or `rhost.py record`ed traces;
   `_probe-dayend-rngcs` has no flat form.
5. **Sound:** the SE / voice call stream is identical to retail over the whole corpus (`rhost.py portse-all`
   2026-12-09: 223 / 223, `findings/port-gaps-2026-12-09.md` §2; 4 `portse` gate rows). Not compared: what the calls
   sound like (BGM, mixing, volumes, the DirectMusic backend) — ears only. Open: SE 710 at FUN_00461c00's detail card
   (IDA 64846 / 64854; no recording opens it); a voice id with no `seNN:` line (retail calls with "", the port skips).
6. **Render parity:** logic is hashed every tick; pixels are not. Live render gaps from the legacy-tag audit: the pause
   Status page, the tier 2 / 3 counter camera, the arrival banner / news ticker, the encyclopedia grid, the day-8
   visitor's sprites. Render-side debts (`render-coupled` /
   `stub` kinds: the sun sprite FUN_00405b1a, Tear's news / orders pages FUN_0040a765, the day-end shop backdrop
   FUN_0048e49c, the floor's render assets FUN_00473c15, the movie BGM loop FUN_0040cea6). The v3 viewer
   (`docs/plans/trace-studio-v3.md`) replays retail's D3D8 stream bit-exact; the port's side and the frame join are
   not wired, so render checks are portshots + human eyes.
7. x87: 284 port functions compile differently under c11 / gnu11 (`findings/x87-float-semantics.md`); the corpus is
   identical on the paths it runs, so convert only where a divergence points.

### Open — tools / infrastructure
- **Windows box RAM** (memslammer 2026-11-25: byte-wide error after 178 s; owner loosened settings). `win` results
  2026-11-07..25 that were state-only and never reproduced are suspect. Once clean, retest on `--target win`:
  `det intro-iv2-v3 -n 4` + `headless-check intro-iv2-v3`; `skip-check 414ee2 arma-weapons --mask …` (wine AND win;
  `arw-1`'s state-hash MISMATCH); `snap-check charme-skills` (undo / write-tracking residue); one `gates -j8` +
  `headless-check --target win`.
- Savestate write tracking: a write fault's exception frame lands on the game stack (one heap dword, one scenario;
  `findings/headless-savestates.md` §3 has two fix designs). One live-session crash (c0000005 at 7aef924a after a
  dungeon results page under `rd play --watch`) not reproduced.
- wine: bounded podman container.

### Free-play capture (`docs/plans/free-play-capture.md`)
Installed (FPC-1..4); no pieces yet (`rhost.py session-status`). FPC-5 (`playpass SESSION`) runs when they arrive.

### Regression gate (before claiming a port change is safe)
`python3 tools/rhost/rhost.py gates` (Windows `-j 8`, ~30 min; `--target wine` works without the box, slower). Rows:
portsave / portrng / portanchors / portstate over the corpus (`GATES` in `rhost.py`). For a new split: `triage`, then
`portblock S --at F-1,F` + port `--watch-write` (pin the exe with `RHOST_PORT_EXE`). Pure functions: `rhost.py verify`
(shadow hooks), `tools/oracle/`.

### Human queue (report at session end; ranked by what it unblocks)
1. **Windows RAM**: is memslammer clean now? (unblocks the four `win` retests above; agents run them).
2. **Free-play capture**: on the Windows desktop, double-click **Recettear capture** and play as you like (close the
   window to stop; re-launch resumes). Every save becomes a scenario + an `rd` start point on a *played* lineage —
   the agents' late-game probes (weeks 3–5, the ending, NG+, levels 10 / 16 / 17) run on saves crafted from the
   day-14 / day-22 played saves, which are not states the game produced. Agent side: `rhost.py session-status`.
3. **Eyes / ears** for what the hashes cannot judge: run the nightly `openrecet.exe` next to `recettear.exe` and report
   anything that looks or sounds different (the render / audio debts above are the known ones).
<!-- FRONT:END -->
