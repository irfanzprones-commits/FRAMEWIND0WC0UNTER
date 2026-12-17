# Analysis subsystem audit (written BEFORE the rebuild)

Scope: how GDFWR 0.3.7 records, replays, injects inputs, measures timing windows and reports results.
Method: every source file under `src/` was read; the existing test suites were built and run (baseline: `tests/run.sh` 1524 checks,
`tests/verify_sim.sh` 791 checks, `tests/syntax_check.sh` OK - all passing). Line numbers refer to the 0.3.7 sources.

## 1. How analysis works today

```
Panel.cpp  runAnalyze
  GameLock            pauses the game's own update loop, marks our hooks as "simulation"
  VerifyJob           "silent replay": restartForSim -> per tick { stateHash, sample, handleButton(inputs), stepTick } to the level end
                      saves game checkpoints (createCheckpoint) at edge-12 / edge-reach; "Fit" may MOVE the user's clicks until it passes;
                      on death + a completed real playback it hill-climbs 5 "silent set-up" switches (Calibrate.*) to follow the real game
  AnalyzeJob          AnalysisEngine (core/Analysis.cpp): per click, 4 walks (press early/late, release early/late), +-1..12 ticks, one run each,
                      run = loadFromCheckpoint -> inject shifted inputs -> step until death / horizon / "converged"
  StreamedAnalyzeJob  same, chunked to bound the number of saved states
  ResultPopup / rings AnalysisData{ClickResult{WindowResult{early,late,...}}}  (one contiguous integer window per edge)
```

Reusable as-is: recording model and final-run logic (`core/Session`), the `.gdfwr` container (sections + CRC, unknown sections skipped),
import/export (`core/Formats`), the real playback and its trace (`game/Jobs` Replay part, `core/Trace`), the stepping/TPS primitives in
`game/Bridge`, `GameLock`, the UI scaffolding (progress / result / choice popups), `core/Metrics` ring plan.

## 2. Problems found (each one can make a reported window wrong or unprovable)

| # | Problem | Where | Effect on measurement |
|---|---------|-------|-----------------------|
| P1 | **The baseline is self-referential and never proven.** `Baseline::hashes` come from the single silent replay that "passed"; "Verified" means "that one run reached the end". It is not compared with the original run, and not replayed twice as a mandatory gate. The whole-run self-test exists only when `measure-from-start` is chosen (skipped for long macros, `decideExact`), the "second replay" exists only in streamed mode. | `Jobs.cpp:607`, `Jobs.cpp` `decideExact` | A silent replay that is not the real game still becomes the reference all windows are judged against. The 0.3.x changelog is a chain of exactly this failure ("dies where Replay passes", "13+ instead of 3", "3 instead of 1"). |
| P2 | **The state hash is far from the full state**: tick, dual flag, time warp, and per player x, y, yVel, speed, gravity and 13 flags. No rotation, size, slope/dash detail, touched/used objects, trigger/group/timer state, random state, queued buttons. | `Bridge.cpp:44, 602` | Hash equality is used to (a) trust game checkpoints, (b) detect desync, (c) declare a run "back on the verified run". It can be equal while the game state is not. The changelog (0.3.4) already records a case where a trusted state "forgot part of a hazard" (13+ vs 3). |
| P3 | **A pass is "alive until horizon / 60 equal-hash ticks".** No route check: a shifted click that skips an orb, pad or portal but survives is a pass. | `Analysis.cpp` `runOffset`, `Jobs.cpp:116-140` | Unintended routes are counted as timing room. |
| P4 | **The scan stops at the first failing offset** in the default mode ("later cells were not tested"). The tick-by-tick scan of every offset is off by default (`full-scan-top` = 0). | `Analysis.cpp:612`, `mod.json full-scan-top` | Disjoint passing intervals (islands) are never found; a window is always one contiguous run around 0. |
| P5 | **Long search assumes pass/fail is monotone** (steps of 4, then bisection). | `Analysis.cpp:534`, `Analysis.hpp:112` | Steps over failures and islands; stated as an assumption, not a result field. |
| P6 | **Statuses are not the requested taxonomy.** There is `StopReason{Death,Cap,Clamp}` plus ad-hoc flags. No Exact / At least / Unknown / Unstable / Dead; nothing ever repeats a trial, so "Unstable" cannot exist; a failed run is conflated with "could not run". | `Model.hpp` `WindowResult` | Results look exact when they are not. |
| P7 | **"Dead" is a heuristic**: a release is "insensitive" when every shifted run hit the 60-tick convergence rule, i.e. it inherits P2. | `Analysis.cpp:715` | A removal is never actually tested. |
| P8 | **No raw vs effective split.** Input buffering is invisible: an early click that waits and then acts is counted as normal window width. | whole engine | The headline width mixes buffer time into precision. |
| P9 | **The measuring engine is tuned until it agrees**: 14 settings steer it (`silent-step-fix`, `silent-step-mode`, `silent-practice-off`, `silent-calibrate`, `measure-from-start`, `window-rule`, `fast-converge`, `search-reach`, ...). On a death the silent replay is re-run in up to 12 combinations of 5 switches and the one that follows the real playback longest is kept (`SILENT_CALIBRATED` is only a warning). | `Calibrate.*`, `Jobs.cpp:380-470`, `State.hpp:123` | The thing being validated is adjusted until it passes validation. |
| P10 | **The user's macro can be changed by the analyzer** (`Fit`: shiftClick +-1..60 ticks until the silent replay passes). Off by default since 0.3.1, still shipped. | `Jobs.cpp:552`, `Repair.*` | Windows would belong to a macro the user never recorded. |
| P11 | **End of level is partly inferred**: end-animation hook, end-portal x position, and as a last resort "a recorded run still alive at the recorded end tick" counts as reaching the end. | `Bridge.cpp` `levelEndReason`, `Jobs.cpp:629` | A "verified" run can be declared complete without the game saying so. |
| P12 | **Results are not reproducible.** Stored: ints per click, a pass-map string for a few clicks. Not stored: environment (game/loader versions, stepping mode), settings used, horizon, trials, per-offset outcomes, what the baseline was proven against. | `Model.hpp` `AnalysisData` | A result cannot be inspected or re-derived, only trusted. |
| P13 | **Tests prove the engine agrees with a fake game written from the same assumptions** (`verify_sim_test.cpp`, 105 KB). They are good tests of control flow, not evidence about Geometry Dash. The README says the game-facing code was "NOT compiled against the real SDK", while the changelog quotes in-game reports; which is current is unclear. | `tests/`, `README.md:24` | 2315 green checks give no statement about measurement accuracy. |
| P14 | Stale/inconsistent project facts: sources say "GD 2.2081, Geode 5.11.2" (`Bridge.cpp:2-3`, `Hooks.cpp:41`), `mod.json` says 2.2091 / Geode 6.1.0; CI uses `sdk: latest` (unpinned); `syntax_check.sh` hard-codes version 0.3.6. | various | Version locking (a plan requirement) is not enforced anywhere. |

Not a problem (kept): input injection by `handleButton` immediately before each step is the same call the real playback makes in the
`processCommands` hook (`Hooks.cpp` / `feedReplay`). Whether the *surrounding* stepping (`update()` vs `processCommands()`) is equivalent to
real play is exactly what P1 leaves unproven - the fix is a gate, not another switch.

## 3. Replacement architecture

Principle: **the game is the only source of verdicts; everything else is bookkeeping that is proven against the game before it is trusted.**

```
ui/Panel, ui/Overlays            (kept; flow + result text adapted)
game/FwJob                       time-sliced driver, owns GameLock; no logic about windows
game/FwAdapter  RealEngineSimulator : fw::ISimulator     the ONLY verdict source: restart -> inject -> step the real engine -> report facts
game/Bridge                      (kept) stepTick / restartForSim / hashes / TPS probe
---------------------------------------------------------------- pure C++23, no Geode, unit-tested
analysis/Interval   IntervalSet (disjoint passing ticks), tick<->ms (timewarp aware)
analysis/Types      Status{Exact,AtLeast,Unknown,Unstable,Dead}, Verdict, Termination, PassProof, InputEvent
analysis/Route      route signature = ordered (player, kind, value, object); first-difference report
analysis/Simulator  ISimulator { environment(); runTrial(request) } - the whole adapter contract
analysis/Judge      the ordered pass/fail rules (death > route > rejoin > horizon)
analysis/Baseline   N identical replays + level-end + original-run check; first mismatch named by field and tick
analysis/Search     per-input state machine: full scan (never stops at first failure), extension, neighbour limits,
                    edge confirmation to completion, repeat for stability, status assignment
analysis/Dead       delete a press+release pair and compare with the baseline tick for tick
analysis/Buffer     raw vs effective windows (action tick from the adapter, else inferred from state classes)
analysis/Engine     resumable orchestrator (baseline -> dead -> per input), budgets, canary re-runs, cancel
analysis/Result     WindowRecord / ResultStore / header (versions, settings, baseline proof)
analysis/ResultIO   JSON, CSV, binary FWAN section (CRC'd, round-trip tested)
core/FwView         ResultStore -> legacy AnalysisData view, so rings / counters / file panel keep working
```

Decisions taken from the design plan: GD 2.2091 only, classic only, 240 TPS ticks, raw is the headline, effective is secondary, sub-tick (CBF),
2D/compensated windows, L* statistics and platformer are NOT in this release. Snapshot tiers (L1/L2) are NOT in this release: L0 (full restart) is the
reference, and acceleration is only allowed after a proof the plan describes (see `ANALYSIS_STATUS.md`).

## 4. File plan

| Action | Files |
|--------|-------|
| **Create** | `src/analysis/*` (above), `src/core/FwView.*`, `src/game/FwAdapter.*`, `src/game/FwJob.*`, `tests/test_analysis.cpp`, `tests/fw_adapter_test.cpp`, `docs/*` |
| **Replace** | analysis part of `src/core/Analysis.*` (engine removed; summary/counter helpers kept), analysis part of `src/game/Jobs.*` (VerifyJob, AnalyzeJob, StreamedAnalyzeJob, calibration removed; GameLock, Replay, trace glue kept), analyze flow in `src/ui/Panel.cpp` |
| **Modify** | `core/Model.hpp` (spec id, `ClickFlag::Dead`, result handle), `core/FileIO.*` (new `FWAN` derived section), `core/Metrics.*` (Dead ring), `ui/Overlays.*` (result text), `game/State.*` (calibration knobs removed), `mod.json` (14 analysis settings replaced by ~10 explicit ones), test scripts, README/changelog |
| **Delete** | `core/Calibrate.*`, `core/Repair.*` (used only by the removed jobs), their tests |
| **Keep untouched** | `core/Session`, `core/Formats`, `core/Util`, `core/Trace`, `game/Hooks.cpp` (recording/replay hooks), `game/RingSound`, `ui/Cursor`, `ui/PitchPopup`, resources, tools |

## 5. What cannot be verified in this environment

No Geode SDK, no bindings, no network and no game are available here. Therefore: the pure core is built and tested for real; the game adapter is only
syntax-checked against the hand-written stub and exercised against a fake game that tests OUR control flow; it uses **only Geode members and functions that
the existing (previously compiled) sources already use**. Anything the design plan wants that needs bindings I could not inspect (orb/pad/portal activation
hooks for a full route signature, the game's input-action tick, a complete state hash, snapshot restore) is NOT invented: it is an explicit, labelled gap
and every result record states which evidence it was produced with.

## 6. Addendum (0.4.1): a problem found after the rebuild

The sections above were written before the rebuild and are left as they were. One finding was added afterwards, from a report on 0.4.0.

| # | Problem | Where | Effect on measurement |
|---|---------|-------|-----------------------|
| P15 | **A window moved ONE input and froze all later ones.** Where the position is the sum of the inputs (wave, ship, UFO) a late click with an unchanged release leaves a persistent offset (about twice the delay in a wave). The moved click was then followed until the player died, the level ended or the run rejoined, so the click was blamed for the tightest place anywhere later in its section. Introduced as the "exact window rule" of 0.3.7 and kept by the rebuild. | `analysis/Search.cpp` (one input moves; its late limit is the next input of the same player) | Clicks before a tight place all read 1: five rings that all read "1" (frame perfect) where the reference video shows 10, 5, 5, 6 and 6. Changed in 0.4.1: the click and the next input of the same player move together (`fw-window-model`, default `linked`; `strict` is the old rule), and every window records what ended it. **Not yet confirmed against the reference in the game**; see `ANALYSIS_STATUS.md`, section 0 and gap 14. |

## 7. Addendum (0.4.2): a release that does nothing was measured and counted

| # | Problem | Where | Effect on measurement |
|---|---------|-------|-----------------------|
| P16 | **Every release was measured and counted, also where it does nothing.** In the cube, UFO, ball, spider and swing modes a click is one press and one action; the release is not part of what the click needs. 0.4.0 and 0.4.1 gave it a window, a ring and a count anyway, and under the linked rule a release moved together with the NEXT press, so the tightness of the next jump was shown as the window of the release. | `analysis/Engine.cpp` (every input was measured), `analysis/Search.cpp` (linked partner), `core/FwView.cpp`, `core/Analysis.cpp`, `core/Metrics.cpp` (counted and drawn) | A first jump read 18 on the press and 3 on the release where the reference mod draws one ring, "2". Changed in 0.4.2: in a tap mode only the press is measured, alone, and the release is "not measured" (`fw-tap-rule`). **Whether the press then reads what the reference reads is NOT confirmed**; for a plain cube press whose window ends before its release the window does not depend on the rule. See `ANALYSIS_STATUS.md`, section 0 and gap 23. |

## 8. Addendum (0.4.3): a missed hazard is invisible to the baseline gate

| # | Problem | Where | Effect on measurement |
|---|---------|-------|-----------------------|
| P17 | **Shifted runs are never compared with the real game.** The gate proves the silent replay equals a real playback for the UNCHANGED macro; every shifted trial of a window is judged by the silent replay alone. If the silent replay lacks a kill (the owner's level: the left spike of a double spike, about 16 ticks of hazard missing on the late side) the unchanged macro cannot show it, because the player is nowhere near it. The measured window is then wider than the real one (18 ticks where the game allows 2) while every check passes. | `src/core/Original.cpp`, `src/analysis/Baseline.*`, whole search | A window can be wrong on one side by a hazard width. Not detected by anything in the mod. 0.4.3 reports what killed the player at each edge and in the real playback so that the disagreement can be traced; the guard that cannot be wrong is an edge audit in the real game (not built). |

## 9. Addendum (0.4.4): the silent replay is not the real game for a shifted macro (proven), and the proof gate hid it

| # | Problem | Where | Effect on measurement |
|---|---------|-------|-----------------------|
| P17 (confirmed) | With the first press moved by +2 ticks the REAL game dies at tick 177 (left spike) while the silent replay of the same macro completes the level. P17 is no longer a suspicion: the owner's files show it. Cause of the missing kill: **not established**. | `src/game/Bridge.cpp` (silent stepping), whole search | The first jump reads 18 where the game allows 2. 0.4.4 adds a probe (what the game's collision lists look like in both runs, 14 silent set-ups tried against the real death) and adopts a set-up only if it reproduces a real death. |
| P18 | **The preflight of Analyze refused when the last real playback had died**, so the trace report of that death (the best evidence of P17) never appeared and `BASELINE_ORIGINAL_MISMATCH` could not be shown. | `src/ui/Panel.cpp` (`proofPreflight`) | Diagnostics hidden. Fixed in 0.4.4: Analyze runs and the gate reports the mismatch. |
