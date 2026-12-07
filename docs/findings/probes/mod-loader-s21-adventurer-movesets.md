# mod-loader S21 — adventurer movesets: what a guest adventurer can run besides its base's attacks

2026-12-07. Scope: can a loader variant (`mod.game.adventurers`, S20) give Arche / Sana / Stella their own moves
instead of Louie's / Caillou's / Charme's? IDA reads (`all_ida.c`) + the port (`src/dungeon_party.c`, `record_hit.c`,
`scene1_records_b_spawn.c`); [obs] = one live run under the loader (wine, `rml up s21b --movie charme-skills`, a temp
probe mod patching 2 bytes; see §4). Builds on `charme-skills.md`, `charge-attacks.md`, `hire-*.md`,
`bosses/combat-core.md` §2 (state table, Louie's swing), `mod-loader-s20-custom-content.md` (sprites, variants).

## 1. Structure

Two ids, read by different code:
- **chara** `s32(0x438b7d8)` 0..7 (Louie … Arma) = the hired adventurer: save record, stats, SP costs, skills, voices.
- **chr** `s32(0x56da1cc)` (party block `0x56da1b8 + 20`) = the sprite char **and the action-code key**. Written once
  per floor load from chara by `0x436f97` (switch `0x4372f7..0x43736d`: 0→3 (`mov [..], esi` at `0x437300`),
  1→27 imm at `0x437313`, 2→28 `0x437324`, 3→30 `0x437334`, 4→40 `0x437345`, 5→31 `0x437356`, 6/7→41/42 computed
  `0x43735c..0x437367`). The dungeon sheet load `0x474a9a` has the same switch (`0x474b8a..0x474bcf`: 0→`mov esi, ebx`
  (3) at `0x474b93`, `push 0x1b` at `0x474b9c`, `0x1c` `0x474ba5`, `0x1e` `0x474bad`, `0x28` `0x474bb6`, `0x1f`
  `0x474bbf`) → `bmp/chr/chrNN.bmp` into `0x73a9b18 + 16·chr`. Only these two chara→chr maps exist.

Per tick (engine thread): `0x48cdcc` (port `party_state_tick`) — state `p_act` `0x56db048`, tick `p_actt` `0x56db04c`.
- State 0: walk `0x489e66` + input `0x48d5d6`: `A` (edge `0x10`; Tielle chr 30 reads it held) → state 2; `B` (0x20) →
  `0x489c79` (selected slot `0x56db0d8`); keys 1..5 (0x200..0x2000) → `0x489d52`; 0x40 cycles the slot. Arma (chr 42)
  ammo / weapon pick in the same function.
- States 2..8 = `switch (chr)` per state, default = Louie:

| state | 27 Charme | 28 Caillou | 30 Tielle | 31 Nagi | 40 Elan | 41 Griff | 42 Arma | default (Louie) |
|---|---|---|---|---|---|---|---|---|
| 2 attack | `0x4977df` | `0x497e3a` | `0x49791f` | `0x497c83` | `0x494ca4` | `0x4984bf` | `0x4986ee` | `0x49831c` |
| 3 | — | — | — | — | `0x494dc5` follow-up | — | — | — |
| 4 skill 0 | `0x494f87` | `0x495a32` | `0x4964bf` | `0x496a63` | `0x495305` | `0x49708e` | `0x49755c` | `0x496fca` |
| 5 skill 1 | `0x49511d` | `0x495c3c` | `0x4965af` | `0x496c68` | `0x495524` | `0x49733d` | (Louie) | `0x496f12` |
| 6 skill 2 | `0x49508c` | `0x495d8f` | `0x49671f` | `0x496d6f` | `0x49594e` | `0x497408` | — | — |
| 7 skill 3 | — | `0x495f3b` | `0x4967c1` | `0x496e50` | `0x495601` | — | — | — |
| 8 skill 4 | — | `0x49630d` | — | — | — | — | — | — |

  All `void __cdecl f(party*)`. Other states: 1 hurt, 11 pickup, 12 / 14 / 15 poses; any other value = nothing runs
  (input stays blocked until something writes 0).
- Skill pick `0x489c79`: cost `dword_5ce520[5·chara + slot]` (.data, int[8][5]; chr 42 = max SP; work `+0x2bc48` → 1),
  spend `0x489b2c` (halved on floor event 1 / acc 2507, not chr 42), then skill id `0x438b7fc[5·chara + slot]` → state
  4 + id. Skill count `0x438b7dc[chara]` = thresholds met in `0x5c5060` (.data, 8 rows × {count, lv×5}; rebuilt by
  `0x4360b6` on every stage load / level-up). Values: costs `{5,5,5,5,0} {5,5,5,5,0} {5,5,5,25,5} {4,5,8,10,0}
  {5,20,5,5,0} {5,8,10,5,0} {10,20,30,5,0} {5,5,5,5,0}`; rows `{2:0,9} {3:0,9,19} {5:0,4,9,24,29} {4:0,4,19,24}
  {3:0,9,19} {4:0,9,19,29} {3:0,9,19} {1:0}`.
- A state function = a tick script: `++p_actt`; at fixed ticks set anim `0x482a51(rec 0x56daae8, n)`, play SE
  (`0x499519(id)` / `0x49933c(path)`: voices are hard-coded `bin/se/NNxx/...` paths of that adventurer), roll crit
  (`rand 0x471089 < stat row 0x73ae058 + 0x40·chara + 0x24` → `0x56db064`), set `p_inv` `0x56db0f4`, hit-stop
  `0x438bed8`, velocity `0x56daabc..c4`, spawn hit records / particles / overlays, accept skill keys after the hit
  connected (`0x56da1b8 & 2`, set by the hit code), end with `p_act = p_actt = 0`. Timings are `cmp imm` in code.
- Anim ids the action code sets (per-char descriptor anims; the S20 overlay map must cover them): Louie 0 3; Charme
  0 3 4 (+6 by the counter); Caillou 0 3 4; Elan 0 3 4 5; Nagi 0 3 5; Tielle 0 3 5 6; Griff 0 3 4 5; Arma 0 3 4; all:
  2 hurt, 4 (state 12), 6 (states 15 / house beat).

**Hit records** (table B `0x69324b0 + 0x124·i`, 512): player spawner `0x44376a(owner = party, kind, -1)` (cdecl; only
the party functions + the record tick `0x43ae20` call it). Preamble: owner `+0x10`, side `+4` = 0, pos = owner pos
(y −0.5), crit `+0xb8` = `0x56db064`, power `+0xb4` = 1.0, seq `+0x11c` = `0x6a46fb8++`. Then a per-kind body sets
power / reach `+0xa8` / velocity `+0x68..70` / count from **immediates** (e.g. 0x22 spin power 2.0; 0x51 1.5; Tielle
0x4d..0x50 0.7 / 1.0 / ×3 / ×5). Kinds it accepts: 2 3 4 8 34 35 36 41 48 62 77..84 88 91 92 94..106 109..126 130 131
133 134 135 138 139 155 157 165 166. Per-kind tick `0x43ae20`; hit `0x43865e` (actor arm ~`0x438a19`):
`v = ftol(ATK/2 − DF/4)`; magic kinds 0x52 0x60 0x61 0x62 0x6a 0x83 use MATK / MD; mixed 0x3e 0x51 0x5f 0x63 0x64
0x69 0x82 average; then `dmg = ftol(v · power)` → labels / crit (combat-core §3). Enemy records use the other spawner
`0x445a8c` (actor owner): boss attacks are not reachable from `0x44376a`.

Kinds by owner: Louie 2 / 84 crit, 34 spin, 81 wave; Charme 3, 62 rush, 83 web; Caillou 4 staff, 82 charged bolt,
96 explosion, 97 ice, 98 homing, 106 orb ring; Tielle 77..80 / 165 / 166 arrows, 99, 100, 105; Nagi 88, 62, 102, 103,
81; Elan 91 / 92 / 94 punches, 95, 133..135; Griff 109..112, 130, 131; Arma 84, 113..126, 155, 157; walk dash 138 / 139.

**Effects** (no damage): particles `0x447f4f(owner, x, y, z, kind, scale, n)` (table A `0x69b2f80`, ~134 kinds,
behaviour in code: e.g. 44 crit flash, 98 / 99 Caillou charge, 145 water splash, 115 rush, 65, 150); overlays
`0x414345` / wrapper `0x4147d5(owner, dx, dy, dz, template, scale, …)`: **templates are data**, `ef/effect{1..4}.dat`
(loaded by `0x412a89`; template = file·100 + row): 1 / 2 / 3 Caillou explosion, 21 / 26..30 Griff, 33 level burst.

**Other chara / chr readers** (what a swap does not move):
- by chara: SP costs + skills (above), stat row (HP/SP/ATK…, move `+0x1c`, dash `+0x20`, crit `+0x24`), equipment
  and weapon class (save record `bank + 0x2ceb0 + 0x6c·chara`), start / hurt voices `0x48b3f6` / `0x485979`, the HUD
  `0x4072f5` (face, name cell, skill icons from `bmp/hpmp_base.tga` at (320 + 32·skill, 96 + 32·chara)), the guard in
  `0x43865e`: Louie / Nagi deflect projectile kinds (chara 0 / 5), Charme's counter (chara 1, `0x56dae30` 1..29 →
  anim 6, SE 379).
- by chr: the dispatch, `0x48d5d6` (Tielle hold, Arma ammo), `0x489b2c` / `0x489c79` (Arma SP), the shown-equipment
  bits `0x4897c6` (27 0xc9, 40 0xa2, 28 / 30 1, 31 0x85, 41 0x90, default 0x20; bit 2 / 4 = walk dash records 138 /
  139), Griff's move cap in states 4 / 5 (`0x48cdcc`, chr 41), HUD gauges `0x407cac` / `0x40a765` (Tielle 30, Arma
  42), the field draw `0x456f56` (sheet `0x73a9b18[4·chr]`).

## 2. Data vs code

| knob | where | kind |
|---|---|---|
| stats, move / dash speed, crit rate | `0x73ae058 + 0x40·chara` | data (variants already write it) |
| SP cost per skill slot | `0x5ce520 + 20·chara` int[5] | data (.data), shared by chara |
| skill count / unlock levels | `0x5c5060 + 24·chara` | data (.data); applied at the next stage load / level-up |
| skill icons, name cell, face | `hpmp_base.tga`, `item_win.tga`, portraits | textures |
| voices / SE | `bin/se/...` paths in each function | files (assets.replace) |
| effect overlays | `ef/effect{1..4}.dat` templates | data files |
| sprite anims | formdata / idx (S20 overlay) | data |
| which function runs | chr (two chara→chr switches) | 2 patchable bytes per adventurer |
| action timing, which kind, invuln, velocities | per-chr state functions | code (immediates) |
| record power / reach / speed / count / life | `0x44376a` bodies, `0x43ae20` | code; fields writable after spawn |
| physical / magic / mixed | `0x43865e` kind lists | code |
| particle kinds | `0x447f4f` | code |

## 3. Options (cheapest first)

1. **Borrow another adventurer's moveset: change chr, keep chara.** [obs] works. Per base slot, while the variant is
   out: the chr byte at `0x437313` (Charme; `0x437324` Caillou, …) **and** the sheet byte at `0x474b9d` (`0x474ba6`, …)
   → donor chr; Louie's slot has no imm: `eb 3d` at `0x437300` jumps to Elan's store `0x43733f`, `eb 21` at
   `0x474b93` to `push 0x28` (rel8 = donor case − next ip); Griff / Arma share the computed tail (`0x43735c`, `0x474bc4`:
   `mov ecx, imm32` + nops). Put the guest's sprite on the **donor** chr (overlay map over the donor's anim ids), copy
   the donor's SP row / skill row into the base's rows (restore on revert). Effort: small (≈ a `moveset = donor`
   field in `adventurers.add`: 2 byte patches + 2 row copies + overlay target). Costs / breaks:
   - donor voices + SE play (hard-coded paths) → `assets.replace` while out, or accept;
   - base chara still drives: equipment class, start / hurt voices, guard (on Charme's slot her counter still fires and
     sets anim 6 on the donor sprite), HUD skill icons (row of the base; swap the texture);
   - donor chr overlay must not be visible elsewhere: Elan 40 / Nagi 31 / Caillou 28 / Louie 3 are not enemy sheets
     as far as the roster shows; enemy Charme / Tielle / Griff / Arma (types 25 / 27 / 28 / 41) — check their chr
     before using 27 / 30 / 41 / 42 as donors;
   - only patch the sheet byte together with the chr byte: a chr without its sheet draws with `tex_w = 0` →
     div-by-zero `0x45a742` (S20) [code];
   - any chr outside {27 28 30 31 40 41 42} runs Louie's code (default arms).
2. **Re-parameterise the base's moves** (Lua): `mod.hook.typed(0x44376a, 'void __cdecl (int, int, int)', {pre, post})`
   filtered on owner = `0x56da1b8`: `pre` rewrites `ctx.args[2]` (kind remap: e.g. Caillou's 82 → 0x51, staff 4 → 3);
   `post` finds the new slot by seq (`0x6a46fb8 − 1` at `+0x11c`) and writes power `+0xb4`, reach `+0xa8`, velocity
   `+0x68..70`, crit `+0xb8`; add particles / overlays via FFI calls to `0x447f4f` / `0x4147d5` (water splash 145,
   template-driven overlays). Effort: low-medium. Risk: each kind's tick is code (sword-type kinds re-anchor to the
   player every tick, 83 / 62 / 0x86 read owner state); damage class fixed per kind; visuals per kind.
3. **Own state scripts in Lua**: `typed(<state fn>, 'void __cdecl (int)', {pre = …; ctx.blocked})` replaces a state
   function (e.g. Louie's swing `0x49831c` for Arche), or a pre-hook on `0x48cdcc` runs custom states (≥ 16: retail's
   switch ignores them, input stays blocked). The script calls the same natives (`0x44376a`, `0x482a51`, `0x499519`,
   `0x447f4f`, `0x4147d5`, `0x489d52` / `0x489c79`) and keeps the invariants (end → `p_act = p_actt = 0`; `p_inv`,
   hit-stop `0x438bed8`, crit `0x56db064`, the connect flag `0x56da1b8 & 2`). Gives combos (Elan's state-3 pattern:
   re-press `A` after tick N if connected → next segment), charge (Caillou's pattern: hold `0x10` counted in
   `0x56daff4`, release → a different kind), multi-thrust, downstab hop (vy `0x56daac0`). Effort: medium per guest.
   Risk: hot path in Lua (one call per tick: fine), skill keys / hit-stop interplay to re-test.
4. **New hit shapes / record behaviours**: a carrier kind (0x51 travels 0.5 / tick, mixed) moved from Lua each tick
   (`+0x5c` pos), or native kinds via `mem.thunk` detours in `0x44376a` / `0x43ae20`. Effort: high.

Per guest:
- (a) **Arche** (Louie's slot): option 3 on `0x49831c` — swing timing / 2–3 segment combo with kind 2 (power, reach
  per segment), charged "fire sword" thrust = hold → release spawns 0x51 with power ↑ + overlays 1 / 2 (Caillou's
  fire burst) + crit flash 44; somersault / downstab = velocity + kind 0x22 (spin, power 2.0). Or option 1 with
  Nagi (31) for a thrust-like set at near-zero cost.
- (b) **Sana** (Caillou's slot): keep Caillou's charge + 5 skills, option 2 remap: 82 → wave 0x51 / Tielle spreads
  0x4f / 0x50 (3 / 5 projectiles) for "wind", splash particle 145 for "water"; SP / unlock rows retuned (data).
- (c) **Stella** (Charme's slot): option 1 — Caillou (28: charge magic, explosion / ice / homing / orb ring) is the
  closest sorceress donor; Elan (40) proven live. Copy the donor's SP + skill rows (Charme's are 5 SP × 3 skills at
  0 / 9 / 19). Only one adventurer is out per trip, so overlaying chr 28 for Stella does not clash with Sana's 28.

## 4. Evidence

- [obs] `rml up s21b --movie charme-skills --mods s21_borrow` (temp mod, removed): `mem.patch(0x437313, '\40')`,
  `mem.patch(0x474b9d, '\40')` at init. Hired Charme (chara 1) → chr **40** at floor load (t703); Elan's sprite drawn
  with his skill-2 aura (state 6, 40 ticks, t1106..1146); HUD face / HP / SP = Charme's. After the movie (`rml tap`):
  punch state 2 spawned kind **91** (0x5b) at actt 7, power 0.70 reach 1.50; key `1` → state 4, kind **95** (0x5f) at
  actt 24; key `2` → Elan's dash (state 5, 60 ticks) costing **5 SP** (101 → 96: Charme's row, not Elan's 20); walk
  spawned dash records 138 (Elan's status bits). Wall-bonk hurt states (60 ticks) from Elan's dash. No crash over
  ~2900 ticks.
- [code] the rest: IDA `sub_48CDCC` (IDA ~100823..100930), `sub_48D5D6`, `sub_489C79`, `sub_44376A`, `sub_43865E`
  ~38335, `sub_436F97` ~37152, `sub_474A9A` ~80550; disasm of `0x4372f7..0x437373`, `0x474b8a..0x474bd1`; `.data`
  reads of `0x5ce520` / `0x5c5060` from the unpacked exe.
- Not checked: donor voices on screen / audio; Charme's counter with a donor sprite; Louie-slot jump patches; enemy
  chr of boss types 25 / 27 / 28 / 41.

## Live (mod-loader S22, 2026-12-07, wine, summoners 0.3.0)

- Charme slot → donor Caillou (imm32 `0x437313` = 28, imm8 `0x474b9d` = 28): chr 28 at floor load, Caillou's attack /
  charge / explosion with the guest's overlay on chr 28; SP row copied (`{5,5,5,25,5}`), skill count 5 at Lv 40 after
  the stage load. Revert restores bytes + rows.
- Replacing Louie's state 2 (`0x49831c`) by a Lua script (typed pre, `ctx.blocked`, the script increments `+3732`):
  records spawn through `0x44376a(party, kind, −1)` (seq `0x6a46fb8` +1 per call); kind 34 (spin) and 81 (wave) work
  from state 2; the crit beat's hit-stop `0x438bed8` = 30 freezes `+3732` for 30 ticks.
- Record velocity rotated after spawn (`+0x68` / `+0x70`): kinds 81 and 82 fly along the new vector (fans).
- Caillou's explosion skill draws its fire from the skill function itself (overlays), not the record: remapping only the
  record kind (96 → 81) leaves the fire visible.
