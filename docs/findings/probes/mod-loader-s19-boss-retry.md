# Mod loader S19 — boss retry: the defeat sequence, retail's Yes / No box from outside its tick, reloading a floor

Measured 2026-12-06 under wine (the loader's `tools/rml`, lockstep movie) on `crown-slime-wipe` (Jade Way 5F, the crown
slime wipes Louie at **f36152**; the movie's own A presses at the defeat start f36532: `--cut 36200` leaves the defeat
to a test). Loader test: `../recettear-mod-loader/tests/lua/boss_retry.lua`.

## The defeat (`0x438be98` = 1)
- Set by the hit path when the leader's HP (`0x56db0bc`) reaches 0 (`record_hit.c`, port), or by a fall with HP 0
  (`dungeon_flow.c`). The floor-end tick (`stage_floor_end`, port `scene1_sim.c`) counts `0x438be94` to 118: the
  character's down voice at 60; at 118 a defeat shows Tear's first-defeat line once (`bank +0x2bc88`, iv 2/13 unless
  story mode 2), then waits for Button 1; 119 = `0x4536c2` (pause action 2, the result screen; scene `0x438b1c0` = 9)
  and the chara's defeat counter (`+0x54`) + 1.
- Holding `0x438be94` below 118 from outside (written every tick) holds the result screen indefinitely; written to
  117 the game's own sequence runs on from there (Tear's line, the result screen, its keep rule — looked at: the keep
  picker "Please select 1 item.").
- `0x438be98` stays 1 through the whole sequence; the control lock reads −1 at timer 29 (not a "party alive" test).

## Retail's Yes / No box from a mod (`0x434def` / `0x434ed2`)
- `0x434def(text, mode, sel)` copies the text (rows at `<`, which skips 4 bytes: `<BR>`) into `0x438af3c` rows; the
  pointer need not live on. `0x434ed2(reset)` is the per-tick poll: it reads the pressed-edge word **`0x73dddd4`**
  (`&0x20` cancel when mode 1, `&0x10` confirm, `&1` / `&2` move) and returns 1 (option 0) / 2 (option 1) once its close
  animation ends; `0x438af34` > 0 while up. The dungeon draws it in the HUD tail (`0x43537e`, ungated).
- **`0x73dddd4` is only live inside retail's own tick:** read from the loader's `on_tick` it is 0 on the tick the game
  got A (mask 0x10) and after; polling there never confirms. The loader feeds the poll edges made from the mask the
  game got that tick (written to `0x73dddd4` around the call, then restored).

## Reloading the same floor (`0x452f16`)
- `0x452f16(stage, fade, no_fade_in, floor)` (cdecl, 66 B): ignored while `0x6a49954` (loader busy); else fade-out
  `0x4526f5(fade, 17)` and the request `0x6a49964` = 1 — the scene dispatch holds until the fade ends, then
  `0x438b4dc` = stage, `0x438b4cc` = floor and the stage loader (layout, actors, the boss + its intro), then the fade
  in. Called with the current `0x438b4dc` / `0x438b4cc` it rebuilds the floor the party is on.
- Done over a defeat (after clearing `0x438be98` / `0x438be94`, the leader's down flag `0x56db048`, hurt timer
  `0x56daeb0`, anim `0x482a51(0x56daae8, 0)`): the floor comes back with the crown slime at 180 / 180 and its intro;
  control returns after the intro with `0x56db048` = 0 and the floor end 0. The loader does **not** reset HP / SP, the
  bag (`0x438b5ec`[38]), the brought list (`0x438b684`[38]) or the chara record (bank `+0x2ceb0 + 0x6c·c`): written
  back before the request, they hold through the load (HP 41 = the floor's start, record bytes identical).
- `0x438b1e8` (the floor timer) is **not** reset by this reload (23,394 after it, ~14.2k ticks after 5F was reached):
  not a "new floor" signal for a same-floor reload.
- Left as found, the party standing idle is wiped again by the boss (no input after the cut): the sequence repeats.

## A gold change mid-trip changes `dungeon0-wipe`'s replay (cause not traced)
- Rebalance's Dungeon Insurance takes 500 pix (bank `+12`) on the first dungeon tick after the guild (f1032). With it,
  `dungeon0-wipe` no longer wipes: at f5179 the party stands on Hall of Trials 1F with HP 16 / 20 (`0x438be98` = 0).
  Same mods with the fee set to 0, or no mods at all: the wipe at **f2604** (3 runs). So something in the trip reads
  gold (directly or through a draw count) — not traced. Movie-driven captures that need the wipe put the gold back one
  tick after the fee (the loader's showcase `plan_ins.lua`).
