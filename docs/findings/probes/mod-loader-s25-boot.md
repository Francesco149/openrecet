# Mod-loader S25 (2026-12-08): the start of the game, a few dungeon observations

Source: `../recettear-mod-loader` S25 (boot screens, `core/bootui.c`) and the 3rd showcase's captures
(`../recettear-mods/tools/showcase/video/plan_summ.lua`).  Retail en-1.108, wine on maximus + cutestation. [obs] = seen
live, not read from the code.

## Start-up (window → first frame)
- [obs] The window (`0x73dfc7c`) is visible with a white class brush before `Direct3DCreate8` (the "white 4:3 frame"):
  nothing is drawn until the first `Present`.  Between `CreateDevice` and the first `BeginScene` retail makes D3D
  calls on the main thread only (`CreateTexture` from its loads): a loader may `CopyRects` a picture to the back
  buffer and `Present` there without touching device state — retail's first frame is unaffected (wine d3d9 + Windows
  d3d9, backend d3d9 through d3d8to9; lockstep runs not involved).
- [obs] Retail's window procedure tolerates being called from a modal message loop inside `Direct3DCreate8` (activation
  / focus messages forwarded, paint / erase / input swallowed): the game starts normally afterwards.
- Timing, cutestation (Steam exe): DLL attach → bring-up +0.3 s (SteamStub), device +0.63 s, first `BeginScene` +1.4 s.
  wine on maximus: device → first `BeginScene` ≈ 1.1–1.5 s.

## Dungeon
- The actor table `0x76b970` holds enemies only (15 on a Jade Way floor layout: types 0 / 1 / 6 on the Catacombs' 1F);
  the party is not in it.  Writing an actor's x (`+0x3f0`) / z (`+0x3f8`) moves it at once (AI carries on from there);
  HP `+0x42c` can be refilled from `+0x434`.  The leader: x `0x56da1d8`, z `0x56da1e0`, yaw `0x56db05c`.
- Invulnerability ticks `0x56db0f4` rewritten to 30 every tick: no hit reaction, damage numbers still show on enemies.
- Facing: yaw `0x56db05c` = π/2 after a walk Left, 3π/2 after a walk Right on the Catacombs' floors (the camera, and
  so the world direction of "left", differs per floor: on 4F Left = +x).  The sprite's left / right follows the walk,
  the attack follows the yaw: writing the yaw alone leaves the sprite facing one way and the hits going another.
- Louie's second skill (action `0x56db048` = 5) lasts 30 ticks (5/0 … 5/29); SP cost row `0x5ce520` = 5 / 5 / 5.  It
  throws its wave along the yaw (earlier note "no wave visible" = the yaw had been written sideways: retracted).
- [obs] Caillou's fifth skill (pad mask `0x2000`): a white fade, then the party stands elsewhere on the same floor.
- [obs] Jade Way's story event with the kimono girl ("??") fires on a dungeon variant built on Jade Way too (seen on the
  Catacombs after `dungeon.warp`, save `guild-roster-8`): the base dungeon's floor events are not suppressed.
