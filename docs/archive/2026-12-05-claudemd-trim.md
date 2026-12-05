# CLAUDE.md trim (2026-12-05)

Text moved out of `CLAUDE.md` (bloat audit: it must stay an index). Verbatim as it stood.

## Agent-driven probing (CLAUDE.md, moved 2026-12-05; live docs: tools/drive/README.md, DRIVER.md, tools/rhost/README.md gates)

**Agent-driven probing (2026-11-10 — `tools/drive/README.md`, card `tools/drive/DRIVER.md`).**
- `./rd` drives retail LIVE on rhost's headless devices (wine, no X, no GPU): step, read state by
  name, screen text, in-process savestates (restore 0.2 ms), exploration search (`-j N` sessions).
  A run = its movie (a flat trace); `rd verify [--real]`, `rd check TASK`, `rd file R NAME` →
  `rhost.py golden / triage NAME` = the port against a trace nobody played.
- Use it for coverage gaps (FRONT "no recording reaches", unverified PORT-DEBT): write
  `tools/drive/tasks/NAME.md` (start save, ordered state predicates), hand DRIVER.md + the task to
  a subagent, or `tools/drive/agent.sh` (API-billed; only when there is API credit to burn).
  Check the task's precondition first; craft a save if no played one has it
  (`tools/craft_pix_save.py --set`).
- Human free-play traces stay the source for what a player does and for feel; saves from them are
  the agents' start points.
- Gates after touching rhost: `rhost.py headless-check --target wine` (headless ≡ real-device
  goldens), `headless-check --real --target win` (core changes), `snap-check --target wine`;
  `skip-check 414ee2 --mask 76b750:76b7b0,64c514:64da38,649588:649d08 --target wine` when the render skip (default
  in `rd` sessions; `rd verify` replays unskipped) or its mask changes.
- Probe reports (retail facts per behaviour): `docs/findings/probes/` (indexed in `docs/findings/INDEX.md`).

## Open Phase-0 items + Legacy list (CLAUDE.md, moved 2026-12-05; open items live in docs/FRONT.md)

**Open Phase-0 items** (see FRONT):
- port-side determinism, so port↔retail align by frame number;
- `-std=gnu11` switch after the float sweep;
- wine/container target;
- re-verify every earlier "1:1" claim under rhost.

**Legacy — superseded, keep for reference, don't extend:**
- the Frida retail drive (`tools/frida/`, `scenario-test.py --target retail`, `orv3_window.py` retail capture);
- the pins `{phasepin}` `{bgnpcpin}` `{*loadpin}`;
- `flow_diff.py`;
- the live-probe MCP (retired; `.mcp.json` removed).

## rd bullet (CLAUDE.md, moved 2026-12-05; live doc: tools/drive/README.md "Where sessions run")

- **rd:** `./rd new|play|tap|status|text|eval|ram|ck|undo|search|look|strip|verify|check|file|port`
  (`tools/drive/drive.py`). Runs in `/mnt/ephemeral/openrecet/drive/runs/`; live sessions run natively on
  the Windows box when it answers and admits, else on bunker, else under wine on maximus
  (`RD_HOST=auto|win|bunker|wine`; `RHOST_WIN`; ~0.7 GB each, exit after 30 min idle; `./rd stop R`, `./rd ls`);
  `search -j N` workers spill to the next host. Windows-native ≈ 3× wine and is the float-faithful host;
  `rd verify` replays on the session's host (`tools/drive/README.md` "Where sessions run").

## Storage on maximus (CLAUDE.md, moved 2026-12-05; policy: /opt/src/maximus/AGENTS.md "Disk space")

## Storage on maximus (2026-11-06)

- **On cold, not local:** every `rhost-runs/` batch through 2026-11-14 midday (~400 GB incl. October), `bunker-runs/`,
  `rhost-wine/runs/` — parked after the rootfs hit 99% (2026-11-14). Local: goldens, triage, staged_retail,
  decompiled-ida, prefixes, traces, `drive/runs` (~13 GB). rhost batches grow ~30 GB/day under agent probing: park weekly.
- `/mnt/ephemeral/recettear-decomp/` is parked whole (incl. `build/funmatch.json`, the default input of
  `tools/oracle/coverage_join.py`): `offload fetch /mnt/ephemeral/recettear-decomp/build` first.
- **Park run output aggressively:** once a batch is no longer needed day to day (the work it was evidence for is committed), `offload park --fast <batch dirs>` — the copy in and out of cold is cheap (~100–250 MB/s), local disk is not.
- Before recreating any of it (re-running a batch, re-extracting, re-exporting, re-downloading), check cold: the stub `OFFLOADED.md` at the old path, `offload where <path>`, `offload list`; `offload fetch <path>` brings back the whole thing or any sub-path (the cold copy stays, so re-parking is cheap). `/mnt/ephemeral` is now a symlink to `~/data` on maximus rootfs (the btrfs array is retired); cold mirrors it 1:1 at `cold:/gigavault/staging/maximus-ephemeral/<same path>`. Policy: maximus `/opt/src/maximus/AGENTS.md` "Disk space".

## Hosts: bunker + wslop bullets (CLAUDE.md, moved 2026-12-05)

- **bunker** — temporary NixOS box, `root@10.0.10.58` (`RHOST_BUNKER`; access is lost on reboot): rhost headless
  under wine in ONE bounded pool (6 G / 8 CPUs), only `/var/lib/orc-bunker/` + `orc-bunker-*` units
  (`tools/bunker/README.md`). Teardown: `python3 tools/bunker/bunker.py teardown`.
- **`ssh wslop`** — WSL NixOS on the same box. Optional now. Port 22 there is a portproxy
  to WSL. WSL only stays up while the owner has a WSL terminal open: "connection reset"
  means it is down. Ask the owner; don't start keepalives.

