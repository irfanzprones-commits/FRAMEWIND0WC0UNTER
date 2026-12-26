// Global mod state shared by hooks, jobs and UI. Everything that touches the game lives in game/ and ui/;
// everything under core/ is plain C++ without Geode.
#pragma once
#include <Geode/Geode.hpp>

#include <algorithm>
#include <ctime>
#include <deque>
#include <filesystem>
#include <optional>
#include <utility>

#include "core/Metrics.hpp"
#include "core/Model.hpp"
#include "core/Session.hpp"
#include "core/Trace.hpp"

#ifndef GDFWR_VERSION
#define GDFWR_VERSION "0.1.0"
#endif

namespace gdfwr::game {

using Hold = std::array<uint8_t, 2>;
inline constexpr double kStep = 1.0 / 240.0;
inline constexpr int kTpsConfirmSteps = 12;   // consecutive steps of the wrong length before the TPS counts as changed (a lag spike is not a TPS change)

// Flags of OUR OWN re-simulation (verification / analysis). While `active`, all recording hooks stay out of the way.
struct SimFlags {
    bool active = false, dead = false, done = false;
    uint8_t diedMask = 0;
    // v0.4.4 (probe): the tick the game was in when destroyPlayer was called (the same quantity the real playback records, so the two are comparable), the number of
    // destroyPlayer calls that were ignored because they were made with the anti-cheat spike, and the tick of the processCommands call that is running (hook).
    int hookTick = -1, ignoredAnticheat = 0, curTick = -1;
    // v0.2.1: WHO called PlayLayer::destroyPlayer in our own run. Filled by the hook, read only for the failure report and the log
    // (no decision depends on it, except the anti-cheat spike, which is not a hazard of the level and is ignored, see Hooks.cpp).
    bool killerSeen = false, killerHasObject = false;
    int killerId = 0;
    float killerX = 0.f, killerY = 0.f, killedX = 0.f, killedY = 0.f;
    void begin() { active = true; clear(); }
    void clear() {
        dead = done = false; diedMask = 0;
        killerSeen = killerHasObject = false;
        killerId = 0; killerX = killerY = killedX = killedY = 0.f;
        hookTick = -1; ignoredAnticheat = 0; curTick = -1;
    }
    void end() { active = false; clear(); }
};

// How OUR silent simulation advances the game by one tick (chosen by calibrateStepper, see Bridge.cpp):
//  Direct: GJBaseGameLayer::processCommands(1/240) + checkForEnd(). Fast, and what the first versions always did.
//  Update: GJBaseGameLayer::update(1/240), the game's own per-frame function (one physics step, end test included).
enum class StepMode : uint8_t { Direct = 0, Update = 1 };

// v0.3.3 (Phase 3): what the LAST stepTick() did. The start-up check of the stepper reads it after every probe step; StepStats adds it up.
struct StepInfo {
    double advTicks = 0;              // how far the game's own call(s) moved the level clock (ticks); 1 = one whole step
    int calls = 0;                    // update() / processCommands() calls this tick took (more than 1: the game did not take its step the first time)
    bool forced = false;              // no call moved the clock, so the MOD moved it itself (the physics did NOT take a step: the tick is "empty")
    bool clockBad = false;            // v0.3.7: a call moved the clock, but not by one tick (time warp 1): the step was not 1/240 s long
    float dx = 0.f;                   // how far player 1 moved in x during this tick
};

// How OUR silent replay stepped the game. v0.3.2 (Phase 2) counted the steps and the clock moves for the report; v0.3.3 (Phase 3) adds
// the steps that were taken again and the ticks in which the player's x stood still. They are written by stepTick() and by the
// processCommands hook and read for the report that compares the silent replay with the real playback (nothing decides on them).
struct StepStats {
    static constexpr size_t kKeep = 8;   // how many ticks of each kind are remembered for the report
    uint64_t steps = 0;               // stepTick calls
    uint64_t forced = 0;              // ... after which the MOD had to move the level clock itself because no call of the game did
    double advMin = 0, advMax = 0;    // how far (in ticks) the game's own call moved the level clock inside one step
    uint64_t redone = 0;              // v0.3.3: ticks whose FIRST update() call took no step and a repeated call did (the step is taken, nothing is lost)
    uint64_t redoCalls = 0;           // v0.3.3: the repeated calls that took
    uint64_t xStalls = 0, xJumps = 0; // v0.3.3 (diagnostics only): ticks in which the player's x moved much less / much more than in the tick before
    uint64_t startStalls = 0;         // v0.3.3 (diagnostics only): ticks before the player moved at all (0 = it moved in the very first tick, as in the real game)
    std::vector<int> redoTicks, forcedTicks, stallTicks;   // the first kKeep ticks of each kind
    float refDx = 0.f;                // the x step of the ticks before (diagnostics)
    int oddRun = 0;                   // ticks in a row that did not fit refDx: after three the speed is taken as changed
    bool moved = false;               // the player has moved at least once (diagnostics)
    static void keep(std::vector<int>& v, int tick) { if (v.size() < kKeep) v.push_back(tick); }
    void note(int tick, StepInfo const& i) {
        if (steps == 0) advMin = advMax = i.advTicks;
        else { advMin = std::min(advMin, i.advTicks); advMax = std::max(advMax, i.advTicks); }
        steps++;
        if (i.forced) { forced++; keep(forcedTicks, tick); }
        if (i.calls > 1 && !i.forced) { redone++; redoCalls += uint64_t(i.calls - 1); keep(redoTicks, tick); }
        // the x step: a tick in which the player stood still (or jumped two steps) while the ticks before moved evenly
        if (!moved) {
            if (i.dx > 0.f) { moved = true; refDx = i.dx; if (startStalls > 0) keep(stallTicks, tick); }
            else startStalls++;
            return;
        }
        if (i.dx < 0.5f * refDx || i.dx > 1.5f * refDx) {
            if (i.dx < 0.5f * refDx) { xStalls++; keep(stallTicks, tick); } else xJumps++;
            if (++oddRun >= 3) { refDx = i.dx; oddRun = 0; }   // three in a row: the speed changed (a speed portal), not a lost step
        } else {
            oddRun = 0;
            refDx = i.dx;
        }
    }
};
// What the processCommands hook saw while the silent replay ran (Direct: our own call; Update: the calls the game's update() makes itself).
struct SimCallStats {
    uint64_t calls = 0, half = 0, last = 0;
    float dtMin = 0, dtMax = 0;
    void note(float dt, bool isHalfTick, bool isLastTick) {
        if (calls == 0) dtMin = dtMax = dt;
        else { dtMin = std::min(dtMin, dt); dtMax = std::max(dtMax, dt); }
        calls++;
        if (isHalfTick) half++;
        if (isLastTick) last++;
    }
};

// HOW the silent replay is run. Every switch is one place where the silent replay can differ from the real playback (Replay). They are FIXED for the
// whole analysis (settings, recorded in the result): v0.4.0 removed the calibration that used to try other combinations until the silent replay agreed with
// the real playback. If it does not agree, the baseline gate (analysis/Baseline.hpp, core/Original.hpp) refuses to measure and names the first difference.
struct SilentCfg {
    bool practiceOff = false;   // Practice Mode is switched off during the silent replay, as Replay (startReplay) does
    bool actionClock = false;   // after every tick the game's action manager is advanced by one tick of time (real playback runs in real time: delayed actions fire; the silent replay is far faster than real time)
    bool direct = false;        // processCommands() instead of update() (only where the player moves that way)
    bool noStepFix = false;     // the 0.3.2 behaviour: m_extraDelta / m_resumeTimer are not cleared and a call that took no step is not repeated
    bool syncHold = false;      // the jump button is set to "not held" for both players after every restart of the level
    // v0.4.5: the game's anti-cheat spike. Every restart the game puts it ON the player (one tick behind) and calls destroyPlayer with it every tick until the game
    // has recorded that the damage works (PlayLayer::m_damageVerified); a REAL playback does that in the first tick and the spike stays where it was (x = 0). The silent
    // replay used to swallow the call, so the game never recorded it: the spike followed the player for the whole run, and while it came BEFORE a real hazard in the
    // game's hazard loop that hazard was never looked at (the first spike of "120 fps jump" was seen 16 ticks late: window 18 instead of 2). Default ON = the silent replay
    // does what a real playback does: the first call marks the check as passed (OPTIONAL binding), later calls cannot be made any more. OFF = the old behaviour.
    bool verifyAnticheat = true;
    // v0.4.4: set-ups that the probe (Probe.cpp) tries against the REAL game's death. Each is one thing the real frame loop does and the silent one might not. All OPTIONAL
    // bindings (a game without the member / function compiles to nothing). Adopted only when one of them makes the silent replay die where a real playback died.
    bool rebuildSections = false;   // GJBaseGameLayer::updateAllObjectSection() after every restart: the game's own sorting of the objects into its sections
    bool resetActive = false;       // GJBaseGameLayer::m_resetActiveObjects = true before every step: the game rebuilds its list of active objects in every step
    bool visEachTick = false;       // preUpdateVisibility(dt) + updateVisibility(dt) before every step
    bool forceDamage = false;       // GJBaseGameLayer::m_ignoreDamage = false before every step
    int warmup = 0;                 // update() calls with a tiny dt (no physics step) after every restart: frames of the game loop that run before the first step
    // v0.4.12: WHEN the game's own clock (the director's action manager) moves relative to the physics. In the real game the scheduler updates the action manager ONCE per display
    // frame, with that frame's dt, BEFORE the layer's update() takes its 4 steps; the silent replay either never moves it or moves it one tick after every tick. These set-ups copy the
    // real order. Measurements of the probe only (a set-up is adopted only when it equals the real playback, and the baseline gate still decides).
    bool clockBefore = false;       // actionClock one tick BEFORE every step (one update() call per tick)
    int frameClock = 0;             // display frames only: 1 = 1/60 s per real display frame before each group, 2 = the recorded dt of each real display frame before each group, 3 = the recorded dt after each group
    int preAdvance = 0;             // ticks of manager time added after every restart (the real playback starts its first frame with some already gone)
    bool operator==(SilentCfg const& o) const {
        return practiceOff == o.practiceOff && actionClock == o.actionClock && direct == o.direct && noStepFix == o.noStepFix && syncHold == o.syncHold &&
               verifyAnticheat == o.verifyAnticheat && rebuildSections == o.rebuildSections && resetActive == o.resetActive && visEachTick == o.visEachTick && forceDamage == o.forceDamage && warmup == o.warmup &&
               clockBefore == o.clockBefore && frameClock == o.frameClock && preAdvance == o.preAdvance;
    }
    bool operator!=(SilentCfg const& o) const { return !(*this == o); }
};
std::string describeKnob(int i, bool nowOn);            // "Practice Mode off" / "Practice Mode on" ...
std::string describeCfg(SilentCfg const& c, SilentCfg const& base);   // the knobs that differ from `base`, or "as set"
std::string describeProbeKnobs(SilentCfg const& c, SilentCfg const* base);   // v0.4.4: the probe's set-ups that are on (empty = none)

struct ReplayState {
    bool active = false;
    bool started = false;             // v0.4.7: the first processCommands call after the restart has been seen with a tick near 0 (until then nothing of the macro is fed, see replayPre)
    int staleSkipped = 0;             // v0.4.7: calls that were skipped because the level clock still showed the tick of the run before the restart
    int staleFirstTick = -1;
    bool feeding = false;             // v0.3.7: feedReplay is applying one of the macro's own inputs right now (any other button change during a playback is not the macro's)
    std::vector<gdfwr::Event> events;  // final run, in execution order
    size_t next = 0;
    int traceIdx = -1;                 // v0.3.2: index in State::trace.calls of the processCommands call that is running now (-1 = none)
    int late = 0, lateFirstTick = -1, lateMax = 0;   // v0.4.5 (diagnostics): inputs of the macro that were applied LATER than their tick, the first such tick, the largest delay in ticks
    // v0.4.8: pause and resume during a playback (replayResync in Jobs.cpp).
    int resumes = 0, firstResumeTick = -1;           // how often the game was resumed during this playback, and at which tick the first time
    std::array<bool, 2> repush{false, false};        // this player's hold is pressed again through the game's own button path in the first tick after a resume (wave, ship)
    int repushed = 0;                                // how many holds were pressed again
    int lastFedTick = -1;                            // the tick of the previous processCommands call of this playback (to see a call that skipped ticks)
    int gaps = 0, gapMax = 0, gapFirstTick = -1;     // calls whose tick was more than one above the one before: ticks at which no input could be fed (diagnostics)
    gdfwr::ReplayPlan plan;
    std::array<int, gdfwr::kReplayBucketCount> counters{};
    geode::Ref<cocos2d::CCNode> hud;  // ui::ReplayHud
};

// v0.4.4 (probe, src/game/Probe.cpp): the recorder of the REAL playback. While Replay plays, the state of the game's collision machinery is written as text at every tick
// of a window around the first input of the macro. Analyze puts that text next to the silent replay's, in one file. It changes nothing.
struct ProbeState {
    bool armed = false;         // the real playback is recording dumps
    int from = 0, to = -1;      // the ticks of the window
    int firstInput = -1;        // the tick of the first input of the macro that was played
    std::string text;           // the dumps so far (the death included)
    uint64_t macroHash = 0;     // the macro that was played
    int64_t levelId = 0;
    bool full = false;          // the size limit was reached: the rest is not in the text
    bool deathDone = false;     // the death dump was written (only the first death of a playback)
    uint64_t seq = 0;           // number of dumps taken so far (the ring below and the window share the numbering)
    uint64_t lastWritten = 0;   // the number of the last dump that went into `text`
    std::deque<std::pair<uint64_t, std::string>> ring;   // the last few dumps, whatever the window: a death outside the window still has its last ticks
    int adopted = 0;            // the silent set-up (variant id, see core/Probe.hpp) that is in use because it matched a real death earlier (0 = none)
    // v0.4.10: a second window of full dumps around ONE tick: the setting "probe-focus-tick", or - when that is 0 - the tick at which the silent replay first differed from the real
    // playback in the last analysis that was refused (autoFocus, kept across playbacks like `adopted`). The recording of the NEXT Replay then holds what the real game has there.
    int focus = -1;             // that tick (-1 = no second window)
    int ffrom = 0, fto = -1;    // the ticks of the second window
    bool focusMarked = false;   // the marker line of the second window is in the text
    int autoFocus = -1;         // set by the analysis job after a refusal (-1 = none)
    void reset() { armed = false; from = 0; to = -1; firstInput = -1; text.clear(); macroHash = 0; levelId = 0; full = false; deathDone = false; seq = 0; lastWritten = 0; ring.clear();
                   focus = -1; ffrom = 0; fto = -1; focusMarked = false; }
};

// A silent run whose inputs are applied by the processCommands hook, inside the game's own loop (what a real playback does), instead of by the loop that calls update().
struct SimFeed {
    struct Ev { int tick = 0; bool press = false; int player = 0; };
    bool on = false;
    std::vector<Ev> events;
    size_t next = 0;
};

struct State {
    static State& get() { static State s; return s; }

    gdfwr::SessionModel session;
    std::optional<gdfwr::GdfwrFile> file;  // the document the panel works on (the "current macro")
    std::filesystem::path path;            // empty = never saved
    bool dirty = false;
    bool pendingStart = false;             // Record was pressed: the next level reset starts the session
    // v0.3.6: Continue after Stop. When the user presses Stop, finishRecording() keeps a copy of the session here; the panel's "Continue Rec" puts it back
    // (SessionModel::reopen) so the recording goes on. It is dropped by a new Record, by leaving the level, and when the document that Stop made is
    // edited or replaced (its macro hash no longer matches).
    std::optional<gdfwr::SessionModel> resumable;
    uint64_t resumableHash = 0;
    int64_t resumableLevelId = 0;
    SimFlags sim;
    SimFeed feed;                          // v0.4.4: see SimFeed
    // v0.4.9: the silent replay steps in the GROUPS of ticks that the last real playback ran in (one update() call per group, as the game's own display frames). frameShape = the
    // ticks of each group (core/Trace.hpp frameShapeOf, empty = none), frameDefault = the size after the shape has run out, frameMode = the silent replay uses it now
    // (RealEngineSimulator::useFrameShape). Set by the analysis job; nothing outside the analysis reads them.
    std::vector<uint8_t> frameShape;
    int frameDefault = 1;
    bool frameMode = false;
    ProbeState probe;                      // v0.4.4: see ProbeState
    ReplayState replay;
    gdfwr::RealTrace trace;                // v0.3.2: the last real playback, one entry per processCommands call (Jobs.cpp replayBegin / replayEnd)
    // v0.4.12: the real playback BEFORE the last one (same macro, same level), kept to ask whether the game repeats itself; realVsReal = the lines of that comparison (empty: none was made)
    gdfwr::TickSeries prevSeries;
    std::vector<float> prevFrameDt;
    uint64_t prevMacroHash = 0;
    int64_t prevLevelId = 0;
    std::vector<std::string> realVsReal;
    StepStats stepStats;                   // v0.3.2: the steps of the silent replay (reset when a verification run starts)
    SimCallStats simCalls;                 // v0.3.2: the processCommands calls the hook saw while the silent replay ran
    StepMode stepMode = StepMode::Direct;  // set by calibrateStepper at the start of every verification
    bool stepKick = false;                 // the level needed PlayLayer::startGame() after a restart before the player moved
    std::string stepText;                  // what the calibration saw (for the failure report)
    // v0.3.3 (Phase 3): the silent replay no longer hides a step the game did not take.
    bool stepFix = true;                   // setting "silent-step-fix" (read by calibrateStepper): false = the v0.3.2 behaviour (the mod moves the clock itself)
    bool stepOwnClock = false;             // the game's own update() moves the level clock by one step per call in this way of stepping (so a call that does not is a lost step)
    StepInfo lastStep;                     // what the last stepTick() did
    // How the silent replay is run right now (see SilentCfg), the set-up the user's settings ask for, and whether the level was in Practice Mode
    // when the analysis took the game over (Practice Mode is put back to that at the end).
    SilentCfg cfg;
    SilentCfg cfgBase;
    bool warmupBad = false;                // v0.4.4: a warm-up call of the last restartForSim took a physics step (the set-up is not what it says)
    bool practiceWas = false;
    bool practiceForced = false;           // Use Practice Mode: the silent replay is in Practice Mode (checkpoints need it), whatever SilentCfg::practiceOff says
    long actionTicks = 0;                  // ticks after which the action manager was advanced (diagnostics / tests)
    double actionTime = 0;                 // v0.4.12: seconds the silent replay has added to the action manager since the last restart
    // v0.4.12: the display frames of the real playback for the frame-clock set-ups (SilentCfg::frameClock): the dt of each frame and the frame of each group of ticks. Copied from
    // `trace` when a run needs them (Bridge.cpp frameClockPrepare); framePos = the first display frame whose time has not been given to the manager yet; frameGroupIdx = the group of the next stepFrame.
    std::vector<float> frameDts;
    std::vector<uint32_t> groupFrame;
    size_t frameClockKey = 0;
    uint32_t framePos = 0;
    size_t frameGroupIdx = 0;
    bool hiddenOn = true;                  // v0.4.12: the traces carry the hidden values of the game (setting "record-hidden-state", read when a playback / an analysis starts; Hidden.cpp)
    // v0.3.7: this mod measures 240 TPS physics only. True when the start-up check saw the game's level clock take EVERY probe step by exactly one tick
    // (1/240 s): from then on a step that did not (a step lost, or a step of another length) makes the run it belongs to worthless (stepWasInexact).
    bool stepClockOk = false;
    // v0.3.7: the recording / replay hook saw the physics step change length (TPS or physics bypass): handled one frame later (Hooks.cpp).
    bool tpsTripped = false;
    std::string tpsTripText;

    // v0.4.5: handleButton is the one place where the game applies a button change to a player. During a REPLAY and during an ANALYSIS every change that does not
    // come from the macro (a finger, a key, another mod) is dropped there: a click of the user must never change a playback or a measurement. The calls that the mod
    // makes itself (the macro's own inputs) raise ownButtons for their duration (OwnButton below).
    int ownButtons = 0;
    uint64_t blockedButtons = 0;           // changes dropped since the playback / analysis began
    int blockedFirstTick = -1;             // the tick of the first one (diagnostics)

    // live tick bookkeeping (Part 1, 2.4: the counter must never go backwards)
    int lastTick = -1;
    double lastLevelTime = -1;
    bool justReset = true;
    // TPS watch (v0.3.7: core/Session.hpp TpsWatch): only whole ticks are compared, and the TPS is only called changed after kTpsConfirmSteps odd steps in a row
    gdfwr::TpsWatch tpsWatch;
    float fpsAvg = 60.f, fpsMin = 1000.f;
    int fpsSamples = 0;
};

// v0.4.5: wraps the mod's OWN call of handleButton (the macro's inputs): the handleButton hook lets it through and drops every other change during a playback / analysis.
struct OwnButton {
    OwnButton() { State::get().ownButtons++; }
    ~OwnButton() { State::get().ownButtons--; }
    OwnButton(OwnButton const&) = delete;
    OwnButton& operator=(OwnButton const&) = delete;
};

// v0.4.5: true while a playback or an analysis runs and the button change that the game is applying right now is NOT one of the macro's own (the handleButton hook drops it).
inline bool foreignButtonChange() {
    auto& S = State::get();
    return (S.replay.active || S.sim.active) && S.ownButtons == 0;
}

std::filesystem::path recordingsDir();
std::tm localTime();  // thread-safe, portable wrapper
void notify(std::string const& text, bool good = true);
void alertBox(std::string const& title, std::string const& text);

// Builds the session config from the loaded level and starts segment 0 (called from the level reset that Record triggers).
void beginSession(PlayLayer* pl);
// v0.3.7: this mod records, replays and measures at 240 TPS only. resetTpsWatch forgets what the watch has seen (a restart, a checkpoint, a new
// recording or replay); onTpsViolation is what happens when the watch has seen the step length change (Hooks.cpp, processCommands): the recording
// and the replay are stopped and the player is told why, in words.
void resetTpsWatch();
void onTpsViolation(PlayLayer* pl);
// Stops the session, builds the document and (setting "auto-save") writes it to the recordings folder.
void finishRecording(PlayLayer* pl, gdfwr::EndReason why);
// Plain-language text for a warning / error code (Appendix B).
std::string describeCode(std::string const& code);
}  // namespace gdfwr::game
