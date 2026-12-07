# mod-loader S21 — adventurer combat voices: files, pickers, the one hook point

2026-12-07. For a mod that gives an adventurer variant (summoners: Arche on Louie's slot 0, Stella on 1, Sana on 2) its
own voice. IDA reads (`all_ida.c`, call sites checked in the disasm) + one live check under the mod loader (wine).
Extends engine-quirks §87 (filename voice slot) / audio-backend.md. [obs] = seen live.

## Files

- Loose files in the install: `bin/se/<NN><tag>/<group>/<name>.bin`, plain RIFF/WAVE PCM despite `.bin`: all 428
  clips of the 8 adventurers' dirs are **mono 16-bit 44.1 kHz** (python `wave`); combat clips 0.14–3.9 s (mean 0.9).
- Dirs: `02li` Louie, `03sy` Charme, `04ca` Caillou, `05ti` Tielle, `06el` Elan, `07na` Nagi, `08gr` Griff, `09ar` Arma
  (`00re` Recette, `01ti` Tear). Groups: Louie / Charme keep every combat clip in `action/`; the others split
  `attack/ damage/ skill/ start/` (Caillou: `action/ damage/ skill/ start/`). `shop/` + `event/` = shop / `.ivt` lines.
- The paths are **string literals in .data** (VA = file off + 0x401800), pushed straight into the play call: 325
  `bin/se/` literals, no table, no id. Unreferenced by the exe (only `.ivt` `se:` uses or none): `03sy_10c 11a/b 12a/b
  14a/b`.

## Code path

- Play = `0x49933c` `bool __cdecl (const char *path)` — the single filename voice slot (§87): Stop + Unload +
  Release the previous segment `0x9643034`, `MultiByteToWideChar`, loader `0x9643104` `LoadObjectFromFile` (relative →
  search dir = game dir; **absolute paths work** [obs]), `SetRepeats(0)`, Download, SetVolume on SE path B
  `0x9643110` from the voice slider `0x56e577c`, `PlaySegmentEx(…, 0x80 SECONDARY, …, path B)`. **No preload**: every
  voice is loaded from disk at its play. A failed load → `MessageBoxA(path, "File not found")` (modal: blocks the
  main thread). One clip at a time: a new voice cuts the previous one.
- Pick = per action, a `switch` + a **shuffle bag** (shared, not per chara): `0x499fda` 2-way (deck 6),
  `0x49a052` 3-way (9), `0x49a0ca` 4-way (12), `0x49a141` 5-way (15), `0x49a2a9` 8-way (24); `rand()&N` in a few.
- Two different keys select the chara:
  - **adventurer index** `0x438b7d8` (0 Louie … 7 Arma): hurt / KO, floor start, boss intro, Recette's name call;
  - **leader chr id** `0x56da1cc` (3 / 27 / 28 / 30 / 40 / 31 / 41 / 42) in the action dispatcher `0x48cdcc` (switch
    on `p_act` `0x56db048`: 2 = normal attack, 3 = Elan-only, 4..8 = skill slot 0..4, charme-skills.md); its
    `default:` arm = Louie (chr 3).
  A variant on a base slot keeps both keys (the base's index and chr), so retail plays the **base's** clips.

## Per action (VA = picker; tick = `actor+0xe94` state tick; crit = `actor+0xeac`)

| action | picker | Louie (0, chr 3) | Charme (1, 27) | Caillou (2, 28) |
|---|---|---|---|---|
| attack, tick 4 | 0x49831c / 0x4977df→0x4976ae(c) / 0x497e3a | `02li_01 02 03` (3-bag) | `03sy_01a..04b` (8-bag) | tap (<45 held): `04ca_01a 01b 02b 02d` (4-bag) |
| attack crit, tick 4 | same | `02li_04 05a 05b` (3-bag) | `03sy_06a 06b` (2-bag) | `04ca_04a 04b 05a 05c` (4-bag) |
| charged attack, tick 1 | 0x497e3a | — | — | `04ca_03a 03b`; crit `04ca_06a 07c` |
| skill slot 0 (p_act 4), tick 1 | 0x496fca / 0x494f87 / 0x495a32 | `02li_06 07` | `03sy_06a 06b` | `04ca_08a 09a 09c 10a 10d` (5-bag) |
| skill slot 1 (5) | 0x496f12 / 0x49511d (tick 5) / 0x495c3c | `02li_06 07` | `03sy_05a 05b` | same 5 |
| skill slot 2 (6) | — / 0x49508c / 0x495d8f | none | `03sy_07a 07b` | same 5 |
| skill slot 3 (7) | — / — / 0x495f3b | none | none | same 5 |
| skill slot 4 (8) | — / — / 0x49630d | none | none | `04ca_07c` |
| hurt / KO | 0x485979(ko) | `02li_10 11a 11b 11c` (rand&3) | `03sy_09a 09b 10a 10b` (rand&3) | `04ca_14a 15a 15b 16a 16b` (rand%5) |
| floor start (`0x438b8d0`==10, 50 %; else Tear `01ti_btl01`) | 0x48b3f6 | `02li_08a 08b` | `03sy_08a 08b` | `04ca_11a 11d 12a 12d` |
| boss-floor intro shout | 0x44cbe4 | `02li_09` | `03sy_13a 13b` | `04ca_13a 13e` |

- Hurt / KO `0x485979(a1)`: from the HP-loss path `0x485c74` (a1 = HP ≤ 0), the bump / knockback in `0x48cdcc`, and
  `0x43ae20`. Only Griff has a separate KO set (`08gr_16 16b 16c`); everyone else uses one pool for both.
- Boss intro `0x44cbe4`: called by the boss-floor scripts `0x44d0a4` (floor%5 == 4, timer 240), `0x4427f1`
  (Obsidian 50F, 280), `0x44f13d` (240), `0x44d47d` (120). Nagi has none. `0x44d47d` also plays `03sy_13a` for the
  **rival Charme** boss (not the leader), and NPC Charme's AI `0x41fa6e` calls `0x4976ae` — a variant on slot 1
  would swap those too unless the hook checks the context.
- Party down (`0x438be98`==1, `0x438be94`==60, in `0x442cef`): **Recette** calls the leader's name by index:
  `00re_btl11` Louie, `12` Charme, `13` Caillou, `14` Tielle, `16` Elan, `15` Nagi, `17` Griff, `18` Arma. A variant
  hears "Louie!" unless that clip is swapped too.
- No adventurer level-up voice exists (only Tear's `01ti/tuika/ti_lvup`).
- The others, same scheme: Tielle (chr 30) attack 0x49791f, skills 0x4964bf / 0x4965af / 0x49671f / 0x4967c1;
  Elan (40) 0x494ca4, state 3 0x494dc5, skills 0x495305 / — (0x495524) / 0x49594e / 0x495601; Nagi (31) 0x497c83,
  0x496a63 / 0x496c68 / 0x496d6f / 0x496e50; Griff (41) 0x4984bf, skills via helper 0x497745 (also NPC 0x424b42);
  Arma (42) 0x4986ee, 0x49755c; hurt / floor start / boss intro in the three index-keyed pickers above. NPC copies:
  0x423b58 (Tielle), 0x425c3f → 0x498699 (Arma).

## Hook point for a mod

- **Entry of `0x49933c`, rewrite the path.** Every combat voice (82 E8 sites, many shared tails) funnels through it
  with a literal, so one Tier-2 hook covers all of them: `mod.hook.typed(0x49933c, 'int __cdecl (const char *)',
  {pre = function(ctx) local p = ffi.string(ctx.args[1]) … ctx.args[1] = '<abs path>' end})`. Key = retail's path
  string (`bin/se/02li/action/02li_04.bin` → the guest's crit line), gated on the variant being on
  (`mod.game.adventurers.active()` / `trip()`), so shop / `.ivt` uses of the same files stay retail's.
  The bag / `rand()` draws happen before the call, so the swap changes no RNG; the voice slider, path B and the
  one-clip rule still apply. Proven [obs, `rml up s21 --save @fresh`]: the hook rewrote `02li_05a.bin` to
  `Z:\tmp\…\guest.wav`; `play_file` returned 1 and inotify saw wine open `guest.wav`.
- Rules for the replacement: a 16-bit PCM WAV (same format as `load_track`; 44.1 kHz mono matches retail), a
  **checked-existing** absolute path (a miss = the modal MessageBox), one file per retail clip (the bag picks among
  the base's N clips: give N files or map several to one). More than N lines per action need a pre that picks
  itself (e.g. its own rand off the sim RNG, or `ctx.blocked` + its own `play_file`).
- No table to repoint (the literals sit in .data and could be overwritten with ≤ len paths, but they are shared by
  NPC / event uses and too short for an absolute path) and no preloaded buffer to swap. Callsite hooks would need ~40
  sites per chara.
- Existing loader API: `mod.game.audio.play_file(path)` = a direct call of `0x49933c` (goes through the hook too);
  `load_track / set_track` cover BGM only; `mod.assets.replace` covers pictures only. A natural API: a variant def
  `voices = {[retail path] = file}` installed as the hook above while the variant is applied.
