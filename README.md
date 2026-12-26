# GDFWR - Frame Window Recorder (Geode mod)

Target: **Geometry Dash 2.2091**, **Geode SDK 6.2.0** (as `mod.json` requires; Geode CLI 4.0.0 or newer). Language: C++23.
Concept and specification: the owner. Specification review and this implementation: Claude.

## Build
```
geode sdk install
geode sdk update 6.2.0
geode sdk install-binaries --version 6.2.0
geode build                 # or: cmake + GEODE_SDK, see CMakeLists.txt
```
Before publishing, change `id` and `developer` in `mod.json` (`yourname.gdfwr`).

## What was tested, and what was not (please read)
| Part | Code | Status |
|---|---|---|
| Recording model, segments, bookmarks, final run, junction rule, validation, click edits (Part 1) | `src/core/Session.*` | **Compiled and unit-tested** (271 checks, also under ASan/UBSan) |
| `.gdfwr` file: sections, CRC32, stale rule, damaged / newer file, atomic save + `.bak` (Parts 2, 8.4, 8.5) | `src/core/FileIO.*` | **Compiled and unit-tested**, parsers fuzzed with 20 000 mutated files |
| **Analysis library** (0.4.0, linked window rule 0.4.1, tap rule 0.4.2, killer notes 0.4.3, probe decisions 0.4.4, wave rule 0.4.6): baseline gate, window search (gaps, limits, raw vs effective, linked or strict clicks, tap presses alone), dead clicks, statuses, what ended each window, canaries, result model + file section + JSON/CSV | `src/analysis/*` | **Compiled and unit-tested** against a toy game (with a toy wave) and an exhaustive oracle (109 tests, also under ASan/UBSan; `tests/mutation_check.py` has 135 deliberate regressions: the 42 that are not about the analysis library were run against 0.4.4 and are all caught; the other 93 were last run at 0.4.3, where 115 of 115 were caught, and their code and tests have not changed). The toy proves the LOGIC, not Geometry Dash. |
| Per-click view of a result, real-playback gate, `FWAN` file section, window files (JSON/CSV), counters, rings plan | `src/core/FwView.*`, `Original.*`, `Analysis.*`, `FileIO.*`, `Metrics.*` | **Compiled and unit-tested** (29 integration tests) |
| Import / export, GDR2 reader + writer, cleaning rules, loss list (Part 8.6, 8.7) | `src/core/Formats.*` | **Compiled and unit-tested** (I-2, I-3, I-4 style cases, lossless round trip) |
| Replay buckets, rings plan, precision model (Part 9) | `src/core/Metrics.*` | **Compiled and unit-tested** (precision model is provisional, see below) |
| Real-playback trace and its comparison with the silent replay (0.3.2) | `src/core/Trace.*` | **Compiled and unit-tested** (also warning-free with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion`); the hook that feeds it and the report popup are in the last row |
| Game hooks, game bridge, **real-engine adapter** (`FwAdapter`), analysis job (`FwJob`), replay, UI | `src/game/*`, `src/ui/*` | **Written, NOT compiled against the real SDK and NOT run in the game.** Syntax-checked against a stub (`tests/syntax_check.sh`); the adapter, the whole engine and the 0.4.4 probe also run against a **fake game** (`tests/fw_adapter.sh`, 24 scenarios) that tests OUR control flow, nothing about Geometry Dash. |

The Geode SDK could not be installed in the environment where this was written (no network for the build tools), so the
last row is the honest gap (`docs/ANALYSIS_STATUS.md` lists exactly what is and is not verified, and what to run in the game). Expect a few compile errors on the first `geode build`; they will be small and local.

### Check these first if the build or the first run misbehaves
Everything that depends on a GD 2.2091 / Geode 6.0.0 binding name is marked `[BINDING]`. The source was migrated from 2.2081 / Geode 5.11.2, but the real SDK build and in-game check are still outstanding:
1. `Bridge::tickOf` - tick = `m_gameState.m_levelTime * 240` (read inside `processCommands`, before the original runs).
2. `Bridge::holding` - `PlayerObject::m_holdingButtons[Jump]`.
3. `Bridge::stepTick` - one physics tick = `processCommands(1/240)` + `checkForEnd()` (the end test normally lives in `postUpdate`), or the game's
   own `update(1/240)`. Nobody has confirmed which of the two really moves the player in 2.2091, so `Bridge::calibrateStepper` tries both (and
   `PlayLayer::startGame()`, which the game normally calls a moment after a restart) for 150 ticks before every verification (0.3.3: it also counts the
   steps a way of stepping loses) and keeps the one that moves the player and loses the fewest steps. The result is in the failure message ("stepper: ...") and in the Geode log (`GDFWR: stepper check`).
   The END of the level in our own run (`Bridge::levelEndReason`, `PlayLayer::playEndAnimationToPos` hook): the game calls `levelComplete()` only
   some real time after the end animation starts, so the simulation never waits for it. Signs used: the `playEndAnimationToPos` / `levelComplete`
   hooks, `GJBaseGameLayer::m_levelEndAnimationStarted`, and the player reaching `GJBaseGameLayer::m_endPortal`. A failed verification prints the
   player x and the portal x, and every verification writes one line to the Geode log (`GDFWR: verification ...`).
4. (0.4.0) `RealEngineSimulator::runTrial` (`FwAdapter.cpp`): per tick `stateHash`, `handleButton` for the inputs of the tick, `stepTick`, death / inexact-step / end checks, exactly the sequence the old silent run used. No game checkpoint is used any more (no snapshot tier).
5. Hook signatures in `Hooks.cpp`: `removeCheckpoint(bool)`, `storeCheckpoint(CheckpointObject*)`, `pauseGame(bool)`, `resume()`, `PauseLayer::customSetup/onQuit`.
6. Geode 6 UI/API: `Popup::init(w,h)`, virtual `Popup::onClose`, `addChildAtPosition(node, Anchor, offset, bool)`, `file::pick` + `async::spawn`, `listenForKeybindSettingPresses`, the keybind default format in `mod.json`, and the 4-argument `ButtonSprite::create`. `FilePickOptions` and `Mod::getSaveDir()` now use `asp::fs::Path`; the mod converts those paths at the UI boundary and keeps core file I/O on `std::filesystem`.
7. `GJGameLevel::m_levelVersion`, `m_levelID.value()`, `m_levelString` (level identity and hash), random-trigger object IDs 1912 / 2068.
8. (0.2.1, optional) `PlayLayer::m_anticheatSpike`: `Bridge::isAnticheatSpike`. Written so that it compiles without the member (it then answers "no"). If `Analyze`
   dies at tick 2 even now, the failure message names the object that killed the player; send that line and the Geode log lines `GDFWR: stepper check` / `GDFWR: death at tick`.
9. (0.3.3, optional) `GJBaseGameLayer::m_extraDelta` and `m_resumeTimer`: `Bridge::normaliseUpdateState` clears them before every `update()` call of the silent replay.
   Written so that it compiles without them (it then does nothing; `tests/syntax_check.sh` compiles it both ways). The repeat of a call that took no step
   (`Bridge::stepTick`) needs only `m_gameState.m_levelTime` and the player's x, which the mod already used.

### The real risks of the design (0.4.0)
The old risk (restoring game states with practice checkpoints) is gone: every run now starts from the level start. What remains, all stated in `docs/ANALYSIS_STATUS.md`:
1. **Is the silent replay the real game?** Not assumed: Analyze refuses to measure unless the unchanged macro replays identically several times AND equals a real playback of it tick by tick; the first difference is reported. Nothing is tuned to make it agree.
2. **The state hash is `player-core-v1`, not the full game state**, and the **route signature sees player-state changes only** (no orb / pad / trigger hooks). Edge samples are therefore confirmed by runs to the end of the level, and every result says what it covers.
3. **No fast tier yet.** Every run replays from the level start: correct, but slow on long macros. Speed has not been measured in the game.

## What changed in 0.4.15 (the report: a wave release shows one ring although two release ticks work)
**Not run in Geometry Dash** (Geode-free tests and the glue syntax check only). Long version in `changelog.md`.
- **Fixed.** The wave rule now includes the mini size when a size portal lies between a click and its partner.
- **Added.** `_runs.csv` lists every run of every window: the tick tried, the partner's tick, pass or death.
- **Added (off by default).** Grid test: settings "Grid test: ticks of the clicks" (up to 4, for example `581, 620, 671`) and "Grid test: ticks either way". Analyze then runs every combination after the windows and writes `_grid.csv`.

## What changed in 0.4.12 (the report: the silent replay on "Wave challenge 11" still differs; find the earliest variable that differs)
**Not run in Geometry Dash** (core 4948, view 500, analysis 80,476 checks; `tests/fw_adapter.sh`, 751 checks against the fake game; the glue syntax check). Short version; the long one is in `changelog.md`. **I do not know the cause; nothing was tuned; Analyze on this macro is expected to refuse again.**
- **Known (files of 2026-12-22).** The two real playbacks are identical. The first value that differs is the cube's rotation at tick 569 (slope exit): real 255.913, silent without the game clock 0.000, with it 264.000 or 311.554 depending on the set-up. The portal timing at ticks 667-669 and the wave that follows are a consequence (computed from the dump numbers, not observed).
- **Suspected, unproven.** Something about when the game's clocks (the director's action manager, the player's own action manager) move relative to the physics steps.
- **Changed.** Hidden values of the player, the layer and the game state are recorded in the trace and the earliest one that differs is named (`_trace-variables.csv`, `_trace-frames.csv`; setting `record-hidden-state`); the real playback is compared with the previous one; probe rows 16-25 copy the game's clock order; the focus window is the earliest visible difference and lists the actions and changed memory words; when Analyze finds a mismatch both paths are drawn on screen, green = real playback, red = silent replay (setting `show-diff-overlay`; has a Close button and goes away with the pause screen; the drawing is untested in the game), and the same picture is written as `_trails.svg`.
- **To test:** install, restart, open the level, Replay to the end **twice**, then Analyze; send the log, `_probe.txt` and all csv files (and a screenshot of the trails).

## What changed in 0.4.11 (the report: Analyze refuses on "Wave challenge 11" again; the 0.4.10 retry ran and did not help)
**Not run in Geometry Dash** (core 1878, view 500, analysis 80,476 checks; `tests/fw_adapter.sh`, 601 checks against the fake game; the glue syntax check). Short version; the long one is in `changelog.md`. **This version only measures more; Analyze on this macro is expected to refuse again.**
- **Known.** Stepping in the display frames of the real playback gives exactly the same numbers as one update() call per tick, so the grouping of update() calls is not the cause (the 0.4.9 guess is refuted for this macro). The first difference is at tick 669: same position, and the silent replay has already halved the vertical speed. That is the wave portal (object 660 at (735, 270)), taken one physics step earlier than in the real playback. Afterwards the real player is 0.5708 lower until tick 872, then both are equal again.
- **Computed, not seen in the game.** From the numbers of the dump, the real game takes the portal 1 tick (this run) and 2 ticks (the 0.4.9 run) after the first contact of the ship's hit box with the portal, which fits a game that needs a deeper overlap of about 2.6 to 3.4 units, not a constant delay.
- **Not known.** Why. Ideas, unproven: the rotation of the ship's hit box, a portal that moves or turns in the real game, a mod that changes collision, something done only while the game draws.
- **Changed (measuring only).** The trace also holds the player's rotation, hit-box size and vehicle for every tick (new csv columns, a block "Values that are NOT compared" in the result and the log, and a sentence in every row of the probe's table of set-ups); the probe file holds the rotation, vehicle and oriented box of the player and of the special objects, and a section "Mods in this game"; the tick of a refusal is remembered for the level (also after a restart) and the refusal says what to do next. No number, tolerance, gate rule or set-up changed.
- **To test:** install, restart, set **Probe: also record around tick** to 669, Replay to the end, Analyze; send the log, `_probe.txt` and all csv files.

## What changed in 0.4.10 (the report: Analyze still refuses on "Wave challenge 11", now with "BASELINE_DIED ... dies at tick 781 in the silent replay"; the display-frame retry of 0.4.9 did not run)
**Not run in Geometry Dash** (`tests/fw_adapter.sh`, 574 checks against the fake game; `tests/run_core.sh`, 915; all of `tests/run_all.sh` passes). Short version; the long one is in `changelog.md`:
- **Known.** The log shows `BASELINE_DIED` and no "Trying again in the display frames" line: 0.4.9 retried only a baseline that did not equal the real playback, and the gate checks a death first. The display-frame mode of 0.4.9 has not been run in the real game.
  In the files, one update() call per tick equals the real playback for ticks 0 to 672; the speed-halving mode change then shows at the start of tick 673 in the silent replay and at the start of tick 675 in the real playback (the same real frame, ticks 672 to 675), the real player is 1.2847 lower afterwards and the silent replay dies at tick 781.
- **Not known.** Why the real change is later. The per-`update()` explanation of 0.4.9 is a guess these files neither confirm nor refute (the real change is in the third step of its frame, not the first); display-frame stepping may or may not fix this macro.
- **Changed.** The retry now also runs on `BASELINE_DIED`. A refusal after both tries says "tried in two ways" and writes `_trace-compare-1step.csv` next to the usual files. When the real playback finished the level and the gate refuses, `_probe.txt` lays the macro in every silent set-up next to the real playback tick by tick
  (a table, plus the state around the first difference), and adopts a set-up (1-11) that equals the real playback where the one Analyze used does not (setting `silent-use-adopted`, the gate still decides). New setting **Probe: also record around tick** (`probe-focus-tick`, 0 = off): the Replay also records the real state around that tick;
  with 0 it uses the tick of the last refusal. Nothing is tuned, no tolerance or gate rule changed.

## What changed in 0.4.9 (the report: Analyze refuses with "at tick 667 the silent replay has ... yVel -3.594 and the real playback ... yVel -7.188", although the playback itself is fine and repeatable)
**Not run in Geometry Dash** (tested against the fake game: `tests/fw_adapter.sh`, 511 checks; `tests/run_core.sh`, 856). Short version:
- **What the files show.** `Wave_challenge_11_..._trace-compare.csv`: the silent replay and the real playback are equal for 667 ticks (x equal all the time). At tick 667 the silent replay has a mode change (the vertical
  speed is halved and the player becomes a wave: -4.186 per tick from then on); the real playback has the same change THREE ticks later (tick 670), so from there its player is 2.0 units lower, until both are on the
  floor at tick 859 and equal again. 192 ticks differ, more than the 48 that "Accept short settling differences" allows, so the baseline gate (BASELINE_ORIGINAL_MISMATCH) refuses. Nothing is wrong with the macro or
  with the real playback: `trace-real-playback.csv` is perfectly regular (490 frames of 4 ticks, dt 1/240, time warp 1).
- **Why.** The real game ran 4 physics steps per display frame (60 FPS); the silent replay took ONE step per `update()` call. The game keeps part of its bookkeeping per `update()` call: the probe file shows the
  active-object list changing at frame starts in the real playback (ticks 339, 359, 367) and in every tick in the silent replay (339, 357, 366), and the camera moving every 4 ticks against every tick. A portal that
  depends on that bookkeeping takes effect at another tick. (The exact object at tick 667 is not in the probe window, which only covers the ticks around the first input: the cause is the frame structure as measured,
  not a proven reading of that one portal.) 0.4.5 already noted the difference ("2 ticks per frame against 1") and only tolerated its small effects.
- **Fix: the silent replay can step in the display frames of the real playback** (setting `silent-frame-shape`, default `auto`). The grouping (3, 4, 4, 4 ... ticks per `update()` call) is read from the `isLastTick`
  flags of the real playback's trace (`frameShapeOf`, core/Trace.cpp). With `auto` nothing changes while the gate passes; when it refuses with BASELINE_ORIGINAL_MISMATCH, the baseline is tried again in the real
  playback's frames (`FwAnalysisJob::retryWithFrames`) and, if THAT equals the real playback tick for tick, every run of the analysis is made that way and the result says so (set-up text and the proof lines).
  `always` starts in frames, `off` gives 0.4.8 back. Nothing is tuned: if the frame-shaped replay does not equal the real playback either, the refusal names both first differences.
- **How it steps.** One `update(n/240)` for a group of n ticks; the processCommands hook applies the inputs of each tick inside the loop (as a real playback does) and records, per tick, the state at its start (the same
  moment as the real trace), the route after it and whether the player died (`simPre` / `simPost`, `stepFrame` in Bridge.cpp). The adapter then reads the ticks one by one, so death, rejoin, horizon, slicing and the
  prefix hint work as before. The game tests the end of the level after the LAST step of a frame, so in frames the level end is seen at the end of its frame (up to 3 ticks after the single-step run says it).
- **Limit.** A result made this way is for a playback with the frame structure that was recorded (here 60 FPS). The macro played at another frame rate can differ in the same places.
- **How to check (about 3 minutes):** Replay the macro to the end (so the trace is of this build), then Analyze. The result's proof lines must say that the silent replay equals the real playback in the display frames
  of the real playback. If it still refuses, send the new `_trace-compare.csv` and the Geode log lines `GDFWR: the silent replay (one update() call per tick) differs ...`.

## What changed in 0.4.8 (the report: the same first wave click reads 3 in the level cut after it and 1 in the full level; the ring display stays after a forced replay; clicks delayed after pausing; a Save point)
**Not run in Geometry Dash.** Cause, fix and limits: `changelog.md`, "0.4.8". Short version:
- **The odd offset of the first wave press (setting `fw-wave-local`, default on; needs the wave rule).** The first press turns the wave by one slope, its release by two, so for an odd offset the partner would have to
  move half a tick: whole ticks leave the wave one slope off for the rest of the level, and the run died far later at the tightest click (`wave`: tick 101, the third click). Such an offset is now judged until the NEXT
  click of the same player has acted (`proof: "local"`, listed in the note of the window, `horizon: "screen:N"` when an edge of the window is such an offset); every other offset is still a run to the end. Off gives 0.4.7 back.
  How to check (5 minutes): analyse a wave level, then the same macro in the level cut after the second click; the first ring must read the same. With the setting off the full level reads 1 with a hole at +1.
- **Ring display.** Every display a Replay made is remembered and ended when a playback starts or stops, the level restarts or is set up, or the game is resumed with no playback; it also ends itself when its playback is over
  or the level clock goes back. I could not reproduce your case without the game: if rings still stay, the Geode log is what I need (see `changelog.md`).
- **Pause during a playback.** In the wave and the ship the macro's hold is now pressed again through the game's own button path in the first tick after the resume (it used to be a flag write only). The log says how often
  the game was resumed, how many holds were pressed again and whether any call skipped ticks. Not proven to be the cause of what you saw.
- **Save point** (button next to Cancel on the measuring window): stops, keeps the finished windows, shows them and saves the file when it already has a name; the next Analyze of the same macro continues from it.
- **Version** in `CMakeLists.txt` was 0.4.5 and ended up in every result file; it is 0.4.8 now and `tests/syntax_check.sh` compares it with `mod.json`. Result format 5 (formats 1 to 4 still load).

## What changed in 0.4.7 (faster analysis)
**Not run in Geometry Dash.** See `changelog.md`, "0.4.7": fewer runs per click (scan range 6, repeats only with random triggers, shorter screening), a hint that lets a trial skip checks on the unchanged prefix, a bigger slice of each frame, and the level not drawn during an analysis. Settings you saved keep their old values.

## What changed in 0.4.6 (the report: the first wave ring reads 1 from tick 37 and 2 from tick 36, it is 3; a "70+" ring; every simulation counts an attempt)
**Not run in Geometry Dash.** Cause, fix and limits: `changelog.md`, "0.4.6"; evidence and open gaps: `docs/ANALYSIS_STATUS.md`, section 0 and gap 30. Short version:
- **Wave rule (setting `fw-wave-rule`, default on; linked model only).** The first press of a wave leaves flat ground: it turns the wave by ONE slope, its release by TWO. Moving both by the same number of ticks
  (0.4.1 / 0.4.5) therefore leaves the wave one tick of height off its recorded path for the rest of the level, and the window of that press was read as narrow as the tightest place later (1 from tick 37, 2 from
  tick 36, 3 in truth). Now the partner click moves by `offset * turn / partner's turn` (half, for this press; both roundings and then the old equal move are tried, so a window only grows and every pass is a
  real run to the end). Turns between two slopes are unchanged. `fw-wave-rule` off gives 0.4.5 back.
- **No ring for a window of more than 24 ticks** (`kRingMaxWindow`): not drawn, not played, still counted in the tally.
- **An analysis no longer counts attempts.** Every simulated restart (and the final one that shows the level again) puts the attempt counters back (`resetLevelNoAttempt`). Needs `PlayLayer::m_attempts` and/or
  `GJGameLevel::m_attempts` in the SDK (optional bindings; the Geode log line `GDFWR: attempt counters kept ...` says which exist).
- **Result format 4** stores the wave rule and, per sample, how far the partner moved (formats 1 to 3 still load). JSON: `waveRule`, `partnerTau`. Results of 0.4.5 or older are stale: analyse again.
- **How to check (about 5 minutes):** Analyze "unnamed 69" with the macro as it is, then with the first press moved by one tick (Edit clicks): the first ring must read 3 both times. In Edit clicks put the first
  press at 35, 36 and 37 and Replay each (all finish) and at 34 and 38 (the wave dies). Look at the attempt number before and after an Analyze.

## What changed in 0.4.5 (the report: the ring still shows 18, it is 2; clicks disturb a Replay; a pause breaks it; "nothing was measured" on KOCMOC)
**Not run in Geometry Dash.** Evidence and limits: `changelog.md`, "0.4.5"; ledger: `docs/ANALYSIS_STATUS.md`, section 0 and section 6, item 11. Short version:
- **Why it said 18 (read off your probe file):** the silent replay swallowed the game's anti-cheat call, so the game never recorded that damage works and kept the invisible anti-cheat spike ON the player in every tick (real playback: `damageVerified = 1`, spike parked at x 0; silent replay: `damageVerified = 0`, spike on the player, one call per tick). While that spike came first in the game's hazard loop the left spike was not looked at: seen 16 ticks late (tick 192 instead of 177). 2 real ticks + 16 blind ticks = 18. **Fixed:** the first anti-cheat call now marks the check as passed, as a real playback does (setting `silent-anticheat-verify`, ON). The step "the loop does not go on to the real spike" is inferred from the numbers, not read from the game.
- **Clicks during Replay / Analyze are dropped** (`handleButton` lets only the macro's own inputs through), and a finger that was down when you pressed Replay is not part of the macro.
- **Pause during a playback:** the game releases every button on pause; on resume the macro's hold is put back and the input queue emptied. Best explanation, not proven; the log says what was put back and counts inputs that were applied late.
- **KOCMOC "Nothing was measured":** a difference of 7 to 10 ticks right after a landing that heals is now accepted and said (`FW_SETTLING_DIFF`; setting `fw-accept-transient`). Anything that does not heal, moves x or is next to a click still refuses.
- **How to check (one Analyze of "120 fps jump"):** the first ring reads 2 and the probe file's "[0] as set / no input" line says the silent replay dies at tick 177 (it was 192).

## What changed in 0.4.4 (the report: the first jump still reads 18; with the press moved by +2 the real game dies at tick 177 and the silent replay completes the level)
**Not run in Geometry Dash. The first jump reads 2 only if one of the 11 silent set-ups reproduces the real death; the cause of the missing kill is still not known.** Evidence, design and limits: `changelog.md`, "0.4.4"; ledger: `docs/ANALYSIS_STATUS.md`, section 0 and section 6, item 10. Short version:
- **Proven from your files:** with press 164 the real game dies (tick 177, left spike), the silent replay of the same macro completes the level (tick 543). So the silent replay is not the real game for a shifted macro, and the baseline check cannot see it (it only compares the macro as recorded).
- **Analyze no longer hides that death.** The pre-check that refused when the last Replay had died (it hid the trace report) is gone: Analyze runs and the baseline check reports the mismatch with what killed the real player.
- **The probe** (setting `probe-enabled`, ON): Replay records what the game's collision lists and the objects near the player look like at every tick around the first input (and at the death). After Analyze, the silent replay of the macro is run in 14 set-ups next to the real death. Everything goes into one file, `<Level>_<date>_<time>_probe.txt`, in the recordings folder: **please send it.** The recording is made by Replay, so the macro has to be played with Replay in THIS build before Analyze.
- **One calibration, safeguarded differently from the one removed in 0.4.0:** a set-up is adopted (saved per level, named in the result's `setup` text, switched off by `silent-use-adopted`) only when it makes the silent replay die at the same tick on the same object as the REAL playback did, and the set-up Analyze used did not. The real game's death is the oracle, not the silent replay's agreement with itself. Nothing is adopted when the real playback did not die.
- **How to help (two Analyzes, about 15 minutes):** `docs/ANALYSIS_STATUS.md`, section 6, item 10.

## What changed in 0.4.3 (the report: the first jump still reads 18; in the real game only 2 ticks pass)
**Not a fix. Not run in Geometry Dash.** Evidence, reasoning and limits: `changelog.md`, "0.4.3"; ledger: `docs/ANALYSIS_STATUS.md`, section 0 and section 6, item 9. Short version:
- **What the window file proves.** For the first press (tick 162) the engine passes the offsets +2 to +17, but in the real game +2 (tick 164) dies at the left spike in tick 178. The early side agrees. So the silent replay is missing a kill that the real game makes; the baseline check cannot see it, because in the unchanged macro the cube is high above the spikes. Why it is missing is not known, so no number was changed.
- **The note of every window now says what killed the player at each edge** (object id and positions) when the game says it: in the JSON `note` and the CSV `note` column.
- **The real playback records what killed the player.** The report (popup and `GDFWR-TRACE` log lines) and the text of `BASELINE_ORIGINAL_MISMATCH` say it, and say whether the silent replay died there too.
- **New setting `silent-action-clock` (experiment, OFF by default).** With it off, every number is what 0.4.2 gave.
- **How to help find the cause (about 10 minutes):** `docs/ANALYSIS_STATUS.md`, section 6, item 9: (a) Analyze and send the new `..._windows.json`; (b) Edit clicks, first press +2, Replay (it dies), Analyze, send a screenshot of the top of the result screen and the log lines `GDFWR-TRACE`; (c) optionally turn `silent-action-clock` on, Analyze again, and see whether the first jump drops to 2 while the check still passes. Then Edit clicks > Restore all.

## What changed in 0.4.2 (the report: the first jump reads 18 on the press and 3 on the release; the reference mod draws one ring, "2")
**Not run in Geometry Dash.** Cause, fix and limits: `changelog.md`, "0.4.2"; evidence and open gaps: `docs/ANALYSIS_STATUS.md`, section 0. Short version:
- **Tap rule (setting `fw-tap-rule`, default on).** In the cube, UFO, ball, spider and swing modes a click answers one press with one action and the release does nothing. So only the PRESS is measured: one ring, one number, one count per click. The release of such a click gets no window, no ring and no count (the result lists it as "not measured"; its CSV row says so).
- **The press moves alone.** Every other click stays where it was recorded (under `linked` too): the release of a tap changes nothing, and under the linked rule it tied the click to the NEXT press. One thing is forced by the order of the clicks: a press cannot pass its own release; when it would, the release moves along with it.
- **The mode of a click** is the mode the player is in when the click is applied. The route now starts with each player's starting mode and records the mode of a player that appears later (dual mode). A game that cannot say the mode gets no tap rule, and the result says so. Ship, wave and robot clicks are measured as before (`linked` / `strict`).
- **Result format 3** stores the rule and the list of tap clicks (formats 1 and 2 still load). JSON: `tapRule`, `tap`, `notMeasured`. CSV: a `tap` column and a row for every click. Results of 0.4.1 or older are stale: analyse again.
- **Not known / not promised.** Whether the first jump now reads 2 cannot be said from here. For a plain cube press whose window ends before its release, the press window is the same with and without the rule (tested), so the release ring and its count are gone, but the press may still read 18 if 18 is what the game allows. How to settle it by hand: `docs/ANALYSIS_STATUS.md`, section 6, item 8. `fw-tap-rule` off gives 0.4.1 back.

## What changed in 0.4.1 (the report: five rings that all read "1" where NaN's video shows 10, 5, 5, 6, 6)
**Not run in Geometry Dash.** Cause, fix and limits: `changelog.md`, "0.4.1"; evidence and open gaps: `docs/ANALYSIS_STATUS.md`. Short version:
- **Why it read 1.** 0.4.0 moved one click and kept every later click where it was recorded. In a wave / ship / UFO a click that is late with an unchanged release leaves the player off its line for the rest of the section, so the window of a click was about half of the tightest room anywhere LATER in the section, not the room around the click.
- **The linked rule (setting `fw-window-model`, default `linked`).** The click and the next click of the same player (a press and its release, a release and the next press) move together, so the time between them stays what was played. `strict` gives the rule of 0.4.0 back. The last click of a player, a click before a synthetic release and a press that waits in the input buffer are measured alone (the result says so). Results of the two rules are never mixed.
- **Every window says what ended it.** A death far later in the level (more than 120 ticks after the click) is not an edge of the click: that side shows `N+` and the click the flag `LATER-LIMIT`, and such a click is never `FRAME-PERFECT`.
- **Window files.** After each analysis `<Level>_<date>_<time>_windows.json` and `..._windows.csv` are written next to the recordings (for both ends of every window: what failed there, the death tick, and how many ticks after the click).
- **Not known.** Whether the linked rule is what NaN's numbers mean needs the game: compare the rings with his 10, 5, 5, 6, 6. If they do not match, set `fw-window-model` to `strict`, and send the CSV. Speed is unchanged.

## What changed in 0.4.0 (the analysis was rebuilt)
**Not run in Geometry Dash.** Audit and reasoning: `docs/ANALYSIS_AUDIT.md`; evidence and open gaps: `docs/ANALYSIS_STATUS.md`; details: `changelog.md`, "0.4.0". Short version:
- **The verdict comes from the game, and the replay is proven before anything is measured.** The unchanged macro is replayed by the real engine several times; every tick must agree, and (default) it must equal a **real playback** of the macro. Otherwise nothing is measured and the first difference is reported.
- **Windows can have gaps.** Every tick in the scan range is tested (the search never stops at the first failure); a side that still passes is extended; limits (neighbour click, level start / end, search range) make a window **at least** N.
- **Statuses:** exact, at least, unknown, unstable, dead. Edges are re-run to the end of the level; edge samples are repeated; a baseline canary runs every 40 runs.
- **Raw and effective windows.** The headline is the raw window (presses that act at once); `eff` shows the effective window (early presses that wait in the input buffer included).
- **Dead clicks** (removing them changes nothing) are found and not counted.
- **Results are saved completely** (new `FWAN` section: settings, environment, baseline proof, every tested offset) and can be exported as JSON / CSV.
- **Removed:** the Fit (it could move your clicks), the calibration that tuned the silent replay until it agreed, saved-state / checkpoint measuring, and 11 settings. **Added:** `fw-*` settings (baseline proof, replays, scan range, horizon, canary, dead clicks, trial limit).
- **Old results are stale** (measured with the old engine) and say so.

> Everything in the **0.3.x sections below describes the OLD analysis engine, which 0.4.0 replaced**. They are kept as history.

## What changed in 0.3.7 (two reports: the exact window rule + 240 TPS, and the silent replay that dies where Replay passes)
**Not run in Geometry Dash.** Details and the reasoning: `changelog.md`, "0.3.7". (Its tests belonged to the old engine; see 0.4.0.) Short version:
- **A moved click is followed to the END of the level** (or until the run is provably the verified run again), not only to the release of the next click. The old rule read a click in a wave / ship / UFO section too wide (the report: "3" where the real window was 1). Setting `window-rule` = `next-click` gives the old quick rule back. Old results are STALE when a file is loaded.
- **Long runs are cut into time slices**, so the game does not freeze while one click is followed to the end of the level.
- **240 TPS only.** Analyze refuses a game whose step is not 1/240 s and stops a run in which a step was lost or was not 1/240 s long; the recording / replay watch now sees a game ABOVE 240 TPS too (the old one could not) and stops the recording or the replay with a message. Convergence needs 60 equal ticks in a row (was 4).
- **Analyze uses Replay as the truth when the silent replay dies.** The report you sent shows the two runs equal for ticks 0-49, then a vertical-speed difference at tick 50 (no click anywhere near: the first click is at tick 184), and 20 ticks of a 4x speed portal at the end as a consequence. So the difference comes from the level or from how the game is run, not from a click, the Fit or a lost step (all ruled out by the report). If the silent replay dies and your last Replay of the same macro completed the level, the silent replay is run again in up to 12 other set-ups (Practice Mode off, the game's action clock advanced per tick, jump button cleared on restart, the old stepping, `processCommands()`), each compared with Replay tick by tick. The set-up that follows Replay longest is kept (a set-up that reaches the end wins at once); if none follows it longer than the normal set-up, you get the same failure as before with the table added. Your macro is never changed.
- Setting `silent-calibrate` (default on). It needs a Replay of the macro that completed the level since the game was started (so: Replay first, then Analyze). The report also says whether the game applied any button during Replay that was not the macro's.

## What changed in 0.3.6 (the 0.3.5 bug list)
See `changelog.md` for the details. Short version:
- **Result / failure popups** no longer run off the screen (Geode 6 changed what a `ScrollLayer` position means), are a little smaller, wrap to their real width, and have a **Copy log** button.
- **The cursor** is shown in every popup of the mod (it is hidden while a level runs, and Analyze runs on a running level).
- **Continue Rec** continues a recording that was stopped in the middle of the level; **Analyze again?** protects an up-to-date result.
- **Rings** are the picture of the ring (`resources/ring-tint.png`, tinted per window; setting `ring-style`), not a thin circle.
- **Experiment:** `silent-practice-off` makes the silent replay run in the same mode as Replay (Practice Mode off).
- Not changed: the silent replay itself. If Analyze still dies where Replay passes, send the text of the "Silent replay failed" popup (Copy log).

## What changed in 0.3.4 (Phase 4: the first jump reads `13+`, the second reads `3`)
**Not run in Geometry Dash.** A safety net for the most likely cause, plus a log that shows what each run did. Details and the reasoning: `changelog.md`, "0.3.4".

**What it is.** The analysis now measures a small macro by replaying the level from its start for every run, instead of loading a saved state (new setting **"Measure from the level start"**, default `auto`). If the first jump's wrong `13+` came from a saved state that the game restores almost, but not exactly, the first jump now reads like the second. The result screen says `Every window was measured by replaying the level from its start` when this was used.

**Side effects.** Every run restarts the level, so a small macro takes seconds longer to analyse, the game counts those restarts as attempts, and the level's music may restart with each of them. Set "Measure from the level start" to `never` to get the old way back.

**What to do (five minutes).**
1. Open the same level and the same macro, pause > "FW" > "Analyze". Look at the first jump. If it now reads `3`, that was it. If the result says `Replaying the whole level from its start did not reproduce the checked run`, the exact way could not be used (the reason is in the Geode log); send me that line.
2. If the first jump still reads `13+`, the silent replay itself says that a press up to 12 ticks earlier still gets over the spikes. Check that against the real game: "Edit clicks" > select the first click (`P1 PRESS`) > `-10` > close > **Replay**. If the player gets over the first spikes, the early side really is open and `13+` is right (the real window is at least 13; set "Search beyond 12 ticks" to 40 to see the exact number). If the player dies, the silent replay misses a death the real game has: press **Analyze** (it checks the edited macro) and send a screenshot of the top of the result screen (the comparison of the silent replay with the Replay you just played). When you are done: "Edit clicks" > **Restore all** puts your recorded clicks back.
3. If neither explains it, send the lines of the newest Geode log that contain `GDFWR-RUN`, `GDFWR-RESULT` and `GDFWR: measure-from-start`: they list every shift of the first jump, how it ended, and what killed the player.

## What changed in 0.3.3 (Phase 3: the silent replay no longer loses steps)
**Not run in Geometry Dash.** Cause inferred from the Phase 2 report, fix tested against the fake game. Details: `changelog.md`, "0.3.3".

**What to do (two minutes):** open the same level, pause > "FW" > "Analyze" with the same macro. If the analysis runs through, the windows are measured on a silent replay that takes one real step per tick (the Geode log has a line `GDFWR: silent replay steps:`). If "Silent replay failed" comes up again, scroll the popup, take a screenshot, press "No", and send: the screenshot, the lines of the newest Geode log that contain `GDFWR-TRACE`, `GDFWR: stepper check:` or `GDFWR: silent replay steps:`, and the two `..._trace-*.csv` files if they were written. Then try the settings **"Silent replay: way of stepping (advanced)"** = `direct`, and send what the report says for that too (it tells which way was used).

## What changed in 0.3.2 (Phase 2: measuring where the silent replay and the real playback differ)
Measurement only: nothing about the silent replay is changed, no click is moved. **Not run in Geometry Dash**; the comparison is tested with hand-made traces and the fake game. Details: `changelog.md`, "0.3.2".

**How to run it in the game (about two minutes):**
1. Open the level the macro was recorded on. Do not change your usual setup for this test, but note which other mods are on (click between frames, TPS bypass, noclip, speedhack ...): it is part of the evidence.
2. Pause > the round green "FW" button. The panel line "Level:" must show the level without `LEVEL_MISMATCH`. If the macro is not open, press "Load" and choose the `.gdfwr` file.
3. Press "Replay". Let the macro play without touching anything, until the level is complete (the recording and the normal playback pass it, so it should). Do not restart in between. If it dies somewhere, that is also worth knowing: say where.
4. When the end screen appears, restart the level, pause, "FW" > "Analyze". Analyze 1/2 replays the macro silently. When it dies you get the popup "Silent replay failed": scroll it, take a screenshot, press "No" (nothing is changed). If the silent replay does not die, the same report is at the top of the result screen after the analysis.
5. Send back: the lines of the newest Geode log (`geode/logs`) that contain `GDFWR-TRACE` or `GDFWR:`, the screenshot, the `.gdfwr` file, and (optional) the two `..._trace-*.csv` files from the `gdfwr` recordings folder. Also say which other mods are on (click between frames, TPS bypass, noclip, speedhack...).

**How to read the report.** The first block is measured: the first tick where the two differ and both sets of values. The sentences marked "suspected, not proven" are readings of that, not findings:
- *equal at every tick start, silent replay dies in a step*: the difference is inside the step (what is hit, or when an input counts), not a different clock;
- *whole-state shift k != 0 over the whole run*: a constant offset between the two clocks;
- *equal until tick N, then a shift*: one side lost or gained a step at N;
- *vertical-only shift with x equal*: the jump comes a few ticks earlier or later in one run; the click facts then say whether the mod fed the input in another call than the macro tick, or the game applied it later;
- *nothing fits*: a different frame structure or different physics; the frame-structure lines (calls per display frame, half-tick / last-tick flags, does the game's call move the level clock) are what to look at.
The setting "Record the real playback and compare it with the silent replay" (on by default) switches the recording and the comparison off.

## What changed in 0.3.0 (Analyze reworked)
Reported from a real run: a tight jump recorded at 14-29 FPS. Analyze said "Macro repaired" (190 -> 192, on a second recording 187 -> 190), then showed
`none` for every window and grey `?` rings. Findings, and what was changed. **None of this was run in Geometry Dash**: the logic is tested against the fake game.
- **Why everything was `none`.** A recording made at a low frame rate gets the warnings COARSE_INPUT and UNRELIABLE_TICK, and `makeAnalysisInput`
  marked every click near such a flag `UNRELIABLE`, which is never counted (and gives a grey `?` ring), even though the same popup said "the windows are still
  measured correctly". Now the windows are measured by REPLAYING the level, so the flags of the RECORDING no longer exclude a click (setting "Count clicks of a recording
  with a flagged tick counter", on by default; off = the old rule). `UNRELIABLE` now only means that the replay itself could not be reproduced.
- **Why 190 became 192.** At 14-29 FPS one frame is 8-17 ticks and the recorder can only store the tick at the start of the frame, so a recorded click can be that far from
  the tick the game used. The fit moves a click that does not pass by the smallest shift that gets past the failure (+1, -1, +2, -2 ...; it used to try ten later shifts before the
  first earlier one), searches at least one recorded frame each way, no longer gives up after 5 clicks, and the result lists every moved click as `recorded -> now`
  (and the recorded ticks next to each row). No "Macro repaired" dialog, no question before Analyze; `Edit clicks > Restore all` still brings the recorded ticks back.
- **Saved states that do not restore exactly** no longer ruin a click: see "The one real risk" above.
- **Faster**: a run that is back on the verified run for 60 ticks in a row (0.3.7; it was 4) stops there (setting "Stop a run that is back on the verified run"; 30273 -> 3372 simulated ticks in test T24
  with identical windows), the second tick-by-tick scan of the 20 tightest clicks is off by default (setting "Tick-by-tick scan of the tightest clicks"), and the progress popup
  gives the work about half of each frame (8-40 ms) instead of a fixed 8 ms, which was a tenth of the time at 14 FPS.
- **Rings**: no growing animation; a ring appears at full strength, stays fully visible for 1 s and fades out over 2 s (settings "Ring: seconds fully visible / of fading"). It is drawn
  on the screen where the player was when it clicked, as a child of the replay HUD: before, it lived in the level (scrolled out of the screen) and a ring that was still alive when
  the replay stopped or the level restarted stayed behind in the level for good. Before v0.3.1, a release that never mattered showed a grey `any`; from v0.3.1 onward it is omitted. A click that could not be measured still shows a grey `?`.

## What changed in 0.2.0 (analysis rework)
- **Per-action windows**: the press window moves only the press, the release window only the release (old rule: setting "Press window moves the release too").
- **Width, not only a count**: each window stores where the surviving timings end on each side. Whole-tick runs give "between n-1 and n+1 ticks"; the engine narrows it to 1/16 tick by bisection when the simulator can place an input between two steps. **`GameSimulator` cannot yet**, so this is covered by the mock tests only. Implementing it means splitting the physics step the way click-between-frames does ([BINDING], not attempted blind).
- **Long search** (setting "Search beyond 12 ticks"): steps of 4 after the map, then bisection. Off by default.
- **Nine replay buckets** (1, 2, 3, 4, 5-6, 7-8, 9-12, 13-24, 25+) and rings up to 99.
- **File**: MACR v2, ANAL v2, old files still load.
- **Bounded memory**: long macros are measured in parts (replay from tick 0 per part, only that part's states kept) instead of being refused; see the changelog for why this is not an inline ring buffer.
- **Still open**: sub-tick input in the real game and a precision model confirmed against NaN's calculator.

## Decisions I had to make (all visible in the code)
- **Versions**: this v0.3.5 merge targets Geode 6.0.0 and Geometry Dash 2.2091. The earlier v0.3.4 source targeted Geode 5.11.2 / GD 2.2081.
- **GDR**: GDR 2 (binary, magic `GDR`, layout from the GDReplayFormat readme) is read and written. GDR 1 (msgpack/JSON) is **not** supported. The writer version byte `kGdr2WriterVersion = 2` and the packed-input varint continuation are from the readme and must be confirmed with a real file (spec test I-1).
- **xdBot**: **not enabled.** Its layout is not publicly documented and the spec says "do not guess". `XdBotReader` is a stub; send me a sample `.xd` file or its spec and it is a small addition.
- **Frame offset per format (D9)** is `0` until test I-5 is measured on a real file.
- **Precision readout** ("Raw Precision (24h) in sigma/s") uses my reading of Appendix A item 5: sigma = 1/L seconds, p_i = erf(z/sqrt2) with z = N_i/240/2 * L, an attempt costs the full level time, L solved for 24 h. It is labelled provisional in the settings and must be confirmed before you trust the number.
- Replay numbers come from the stored ANALYSIS (must be CURRENT); windows above 12 land in bucket 9-12 and the ring shows `N+`; unreliable / random / not-analysed windows get a grey `?` ring and are not counted; a release that never mattered is omitted (the old grey `any` ring was removed in v0.3.1); since 0.4.2 the release of a click in a tap mode is not measured at all.
- **Replay needs only a macro** (no analysis, no verification): the button is enabled whenever the file has a macro and grey when it has none. Rings carry numbers only when the analysis is CURRENT and the file VERIFIED; otherwise they are grey.
<<<<<<< HEAD
- **There is no Fit button, and Analyze has no separate verify step** (0.4.0; since 0.5.0 the click editor has a **Verify** button for one edited click, which runs step 1 only and stops before the next click). **Analyze** is one process: 1. replay the unchanged macro with the real engine and prove the replay (repeats itself, and equals a real playback of the macro unless the baseline proof is set to self-consistent), 2. measure every input by running the game with that input moved. The macro is never changed by the analysis. An imported file (PARTIAL until the game's own end-of-level signal is reached) is analysed the same way and becomes COMPLETED when the replay reaches the end of the level.
=======
- **There is no Fit and no Verify button** (0.4.0). **Analyze** is one process: 1. replay the unchanged macro with the real engine and prove the replay (repeats itself, and equals a real playback of the macro unless the baseline proof is set to self-consistent), 2. measure every input by running the game with that input moved. The macro is never changed by the analysis. An imported file (PARTIAL until the game's own end-of-level signal is reached) is analysed the same way and becomes COMPLETED when the replay reaches the end of the level.
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
- A synthetic **last release** (import or pause fix) is treated as "run ends while holding": release window N/A; the press window shifts the press only and cannot pass the end of the level.
- Starting a level with the button already held adds a synthetic press at tick 0 (flagged `SYNTHETIC_EVENTS`).
- Click **source** is stored as `other`: the game-level hook cannot tell keyboard from mouse.
- Panels are full screen (Part 10); every position is a fraction of the window, so everything scales with it. Import, Analyze and Replay need the level open; Save, Save As, Load and Export work anywhere.

## Not in v1 (core is ready where noted)
- Platformer levels, TPS other than 240, seed / random-branch capture (levels with random triggers get `RANDOM` flags instead).
- Early-out on equal state (4.5), chained check (4.12 optional), memoisation (4.15): the engine has the hooks, they are off.
- Platforms: Windows, macOS, iOS, Android 32 and 64 are all built by `.github/workflows/build.yml`. Nothing in `src/` is platform-specific.
- UI to request an extra full scan for a chosen click: `AnalysisParams::selectedClicks` exists, no button yet.

## Layout
```
src/analysis/  the analysis library (Geode-free): window search, baseline gate, dead clicks, statuses, engine, result model + I/O   (tests/test_analysis_*.cpp)
src/core/      Geode-free C++: model, session, file, formats, metrics, trace, per-click view of a result (FwView), real-playback gate (Original), probe decisions + report (Probe)   (tests/test_core.cpp, test_view.cpp)
src/game/      hooks, bridge to the game, real-engine adapter (FwAdapter), analysis job (FwJob), replay, probe of the silent replay against the real game (Probe)
src/ui/        panel, click editor, overlays, result view
tests/         run_all.sh (everything Geode-free), run.sh / run_core.sh / run_view.sh / run_analysis.sh, fw_adapter.sh (real adapter + engine vs. a fake game), syntax_check.sh (glue vs. stub),
               mutation_check.py (do the tests notice deliberate regressions?), ToyGame.hpp (toy game for the analysis tests, with a wave mode), ground_wave_scenario.hpp + test_analysis_g.cpp (the wave rule of 0.4.6: a wave that starts flat on a floor), wave_scenario.hpp (the wave level of the 0.4.1 tests), syntax-stubs
docs/          ANALYSIS_AUDIT.md (what was wrong, written before the rebuild), ANALYSIS_STATUS.md (what is verified, what is not, what to run in the game)

Run every Geode-free check anywhere with a C++23 compiler: `./tests/run_all.sh` (`SAN=1` adds AddressSanitizer + UBSan).

## Geode 6.0.0 migration (v0.3.5)

This merged build targets **Geode 6.0.0** and **Geometry Dash 2.2091**. Use Geode CLI **4.0.0 or newer** and point `GEODE_SDK` at a Geode 6.0.0 SDK checkout before configuring CMake. The project keeps its portable core file layer on `std::filesystem`; Geode's save-directory and native file-picker paths are converted at the SDK boundary with `asp::fs::Path`. The source-level syntax check is still only a small hand-written stub, not a substitute for compiling against the SDK.

The ring sound uses `FMODAudioEngine::playEffect(path, speed, pan, volume)` from the 0.3.1 source. That binding call still needs a real SDK build and in-game check; the stub syntax tests cannot validate the Geometry Dash binding or audio playback.

