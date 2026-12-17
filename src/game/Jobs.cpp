#include "Jobs.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "Probe.hpp"
#include "core/FileIO.hpp"
#include "ui/Overlays.hpp"

using namespace geode::prelude;

namespace gdfwr::game {

// ---------------------------------------------------------------------------------------------------
GameLock::GameLock(PlayLayer* pl) : m_pl(pl) {
    auto* sch = CCDirector::get()->getScheduler();
    // The pause menu (the panel is opened from it) must be closed: a game that is paused is not a game that runs. It comes back
    // when the job is over (release).
    m_wasGamePaused = pl->m_isPaused;
    if (m_wasGamePaused) closePauseMenu();
    m_wasPaused = sch->isTargetPaused(pl);
    if (!m_wasPaused) sch->pauseTarget(pl);     // the game's own update loop must not run while we step
    m_prevPractice = pl->m_isPracticeMode;
    // v0.3.6 (experiment, setting "silent-practice-off", off by default): the real playback (startReplay) turns Practice Mode OFF, the silent replay used to
    // run in whatever mode the level was in, and a recording is made in Practice Mode. If the analysis dies where Replay passes, this removes one
    // difference between the two. release() puts the mode back.
    // v0.3.7: the choice lives in State::cfg (SilentCfg), the setting is the (fixed) choice for the whole analysis; it is recorded in the result.
    auto& S = State::get();
    S.practiceWas = m_prevPractice;
    S.cfgBase = SilentCfg{};
    S.cfgBase.practiceOff = Mod::get()->getSettingValue<bool>("silent-practice-off");
    S.cfgBase.actionClock = Mod::get()->getSettingValue<bool>("silent-action-clock");   // v0.4.3: an experiment the user can switch on (default off)
    S.cfgBase.verifyAnticheat = Mod::get()->getSettingValue<bool>("silent-anticheat-verify");   // v0.4.5: default ON (the silent replay does what a real playback does)
    S.blockedButtons = 0;                                                                // v0.4.5: clicks of the user that the analysis drops are counted from here
    S.blockedFirstTick = -1;
    S.cfg = S.cfgBase;
    // v0.4.4: a silent set-up that an earlier probe found to reproduce a real death of this level (setting "silent-use-adopted"; saved per level). Recorded in the setup text.
    S.probe.adopted = pl->m_level ? probeAdoptedFor(int64_t(pl->m_level->m_levelID.value())) : 0;
    if (S.probe.adopted > 0) S.cfg = probeVariantCfg(S.probe.adopted, S.cfgBase);
    S.actionTicks = 0;
    applySilentPractice(pl);
    S.sim.begin();
    m_held = true;
}
void GameLock::release(bool resetLevel) {
    if (!m_held) return;
    m_held = false;
    auto& S = State::get();
    if (resetLevel && PlayLayer::get() == m_pl) {
        m_pl->removeAllCheckpoints();
        resetLevelNoAttempt(m_pl, true);      // v0.4.6: the restart that shows the level again is not an attempt either (the level's "Attempt N" text reads N as before)
        if (m_pl->m_isPracticeMode != m_prevPractice) m_pl->togglePracticeMode(m_prevPractice);
    }
    S.sim.end();
    S.cfg = SilentCfg{};          // v0.3.7: the silent set-up never outlives the job that chose it
    S.cfgBase = SilentCfg{};
    S.probe.adopted = 0;
    S.practiceWas = false;
    if (!m_wasPaused && PlayLayer::get() == m_pl) CCDirector::get()->getScheduler()->resumeTarget(m_pl);
    if (resetLevel && m_wasGamePaused && PlayLayer::get() == m_pl) m_pl->pauseGame(false);   // the pause menu the user came from
}
// ---------------------------------------------------------------------------------------------------
// Replay (Part 9)
bool startReplay(PlayLayer* pl, std::string& err) {
    auto& S = State::get();
    if (!S.file) { err = "No recording is open."; return false; }
    auto plan = gdfwr::buildReplayPlan(*S.file);
    if (!plan.ok) { err = plan.reason; return false; }
    S.replay = ReplayState{};
    S.replay.plan = std::move(plan);
    S.replay.events = gdfwr::finalRunEvents(S.file->macro);
    closePauseMenu();
    if (pl->m_isPracticeMode) pl->togglePracticeMode(false);
    pl->removeAllCheckpoints();
    pl->resetLevelFromStart();
    S.replay.active = true;  // set AFTER the reset: the reset hook stops a running replay
    // v0.4.5: nothing is held when the macro starts, and nothing that the user did before this moment is waiting in the game's input queue (a finger that was down when
    // Replay was pressed is not part of the macro). From here on the handleButton hook drops every button change that does not come from the macro.
    syncHold(pl, Hold{0, 0});
    clearQueuedButtons(pl);
    S.blockedButtons = 0;
    S.blockedFirstTick = -1;
    resetTpsWatch();         // v0.3.7: the watch runs during a replay too (a replay at another TPS would not be the macro that was recorded)
    // v0.3.2 (measurement only): from here on every processCommands call of the real game is noted (setting "trace-playback"). The trace of an
    // earlier playback goes away either way, so Analyze can never compare with a playback of another macro by accident.
    if (Mod::get()->getSettingValue<bool>("trace-playback"))
        S.trace.begin(gdfwr::computeMacroHash(S.file->macro), S.file->level.levelId, S.file->level.name, S.replay.events.size());
    else
        S.trace = gdfwr::RealTrace{};
    probeRealArm();          // v0.4.4: the recorder of the collision machinery (setting "probe-enabled"); it only reads the game
    auto* hud = ui::ReplayHud::create(S.file->level.endTick);
    pl->m_uiLayer->addChild(hud, 99);
    S.replay.hud = hud;
    return true;
}

void feedReplay(PlayLayer* pl, int tick) {
    auto& S = State::get();
    auto& R = S.replay;
    size_t firstFed = R.next;
    while (R.next < R.events.size() && R.events[R.next].editedTick <= tick) {
        auto const& e = R.events[R.next];
        if (tick > e.editedTick) {   // v0.4.5 (diagnostics only): an input that comes later than its tick is what "the clicks are delayed" looks like from the inside
            R.late++;
            R.lateMax = std::max(R.lateMax, tick - e.editedTick);
            if (R.lateFirstTick < 0) R.lateFirstTick = tick;
        }
        R.feeding = true;   // v0.3.7: this button change is the macro's own (the handleButton hook counts every other one during a playback)
        {
            OwnButton own;  // v0.4.5: ... and drops it, except for the calls made here
            pl->handleButton(e.type == gdfwr::EventType::Press, gdfwr::kJump, e.player == 0);
        }
        R.feeding = false;
        if (auto* hud = static_cast<ui::ReplayHud*>(R.hud.data())) {
            PlayerObject* p = e.player == 0 ? pl->m_player1 : pl->m_player2;
            if (p && R.next < R.plan.rings.size()) {
                CCPoint where = p->getPosition();
                if (auto* parent = p->getParent(); parent && pl->m_objectLayer && parent != pl->m_objectLayer)
                    where = pl->m_objectLayer->convertToNodeSpace(parent->convertToWorldSpace(where));
                hud->onAction(pl, R.plan.rings[R.next], where);
            }
        }
        R.next++;
    }
    if (R.next > firstFed && R.traceIdx >= 0) S.trace.noteFed(R.traceIdx, int(firstFed), int(R.next - firstFed));   // v0.3.2: which call applied which inputs
}

// v0.3.7: the TPS watch saw the step length change. This mod records, replays and measures at 240 TPS only: what is running is stopped, in words.
void onTpsViolation(PlayLayer* pl) {
    auto& S = State::get();
    const bool recording = S.session.unfinished();
    const bool replaying = S.replay.active;
    std::string what = S.tpsTripText.empty() ? "the step length is not 1/240 s" : S.tpsTripText;
    log::warn("GDFWR: not 240 TPS ({}): {}{}", what, recording ? "the recording is stopped. " : "", replaying ? "the replay is stopped." : "");
    if (replaying) stopReplay(nullptr, gdfwr::TraceEnd::Left);
    if (recording) finishRecording(pl, gdfwr::EndReason::Stopped);
    std::string what2 = recording ? "The recording was stopped" : (replaying ? "The replay was stopped" : "Nothing was measured");
    alertBox("Not running at 240 TPS",
             "The game's physics is not running at 240 TPS: " + what + ".\n\nThis mod records, replays and measures at 240 TPS only, so a macro made at "
             "another TPS would not be the macro that is replayed or measured. " + what2 + ". Turn off TPS bypass / physics bypass / mods that change the "
             "game speed for this level, then start again.");
}

void stopReplay(char const* why, gdfwr::TraceEnd end) {
    auto& S = State::get();
    auto& R = S.replay;
    if (!R.active) return;
    R.active = false;
    R.traceIdx = -1;
    probeRealDisarm();
    if (S.trace.recording) {   // v0.3.2: the trace of this playback ends here; one summary goes to the Geode log
        S.trace.finish(end);
        logTraceLines(gdfwr::describeRealTrace(S.trace));
    }
    if (R.hud) R.hud->removeFromParent();
    R.hud = nullptr;
    std::string msg = why ? why : "";
    if (R.late > 0)
        log::warn("GDFWR: {} input(s) of the macro were applied LATER than their tick during this playback (largest delay {} tick(s), first noticed at tick {})", R.late, R.lateMax, R.lateFirstTick);
    if (S.blockedButtons > 0) {
        log::info("GDFWR: {} button change(s) that were not the macro's were ignored during the playback (first at tick {})", S.blockedButtons, S.blockedFirstTick);
        if (why) msg += " " + std::to_string(S.blockedButtons) + " click(s) of yours were ignored during the playback, as intended.";
    }
    if (why) notify(msg);
}

// v0.4.5 (pause fix for the REAL playback). The game releases every button when it is paused (the recorder knows: SessionModel::onGameResume adds a synthetic release for it).
// A playback that is paused and resumed has to go on as if nothing had happened, but the macro has no event that presses again: a hold that was running (a cube that jumps
// again as soon as it lands while the button is down, a ship, a wave) was gone, so the next inputs hit a player that did not hold. Put back what the macro expects at this
// tick, as a checkpoint load does (no press is pushed), and drop what is left in the input queue (the click on "Resume" and its release).
void replayResync(PlayLayer* pl) {
    auto& S = State::get();
    auto& R = S.replay;
    if (!R.active || !pl) return;
    Hold want{0, 0};
    for (size_t i = 0; i < R.next && i < R.events.size(); i++) want[R.events[i].player == 0 ? 0 : 1] = R.events[i].type == gdfwr::EventType::Press ? 1 : 0;
    const Hold before = holdState(pl, Hold{0, 0});
    syncHold(pl, want);
    clearQueuedButtons(pl);
    log::info("GDFWR: the game was resumed during a playback at tick {}: held buttons put back as the macro expects (player 1: {} -> {}, player 2: {} -> {})", tickOf(pl),
              int(before[0]), int(want[0]), int(before[1]), int(want[1]));
}

// ---------------------------------------------------------------------------------------------------
// v0.3.2 (Phase 2): the trace of the real playback and its comparison with the silent replay. MEASUREMENT ONLY: nothing below applies an input,
// moves a click, or changes how the silent replay steps the game.
int replayBegin(PlayLayer* pl, int tick, float dt, bool isHalfTick, bool isLastTick) {
    auto& S = State::get();
    S.replay.traceIdx = -1;
    if (!pl || !S.trace.recording) return -1;
    uint8_t flags = uint8_t((isHalfTick ? gdfwr::TraceFlag::HalfTick : 0) | (isLastTick ? gdfwr::TraceFlag::LastTick : 0));
    // The sample is taken HERE, before feedReplay applies the inputs of this tick: the same moment at which RealEngineSimulator::runTrial takes
    // Baseline::samples (before the inputs of the tick, before the step). Both sides use the same convention, so tick t means the same.
    S.replay.traceIdx = S.trace.beginCall(tick, pl->m_gameState.m_levelTime * double(gdfwr::kTps), dt, pl->m_gameState.m_timeWarp, flags, sampleOf(pl));
    return S.replay.traceIdx;
}

int replayPre(PlayLayer* pl, int tick, float dt, bool isHalfTick, bool isLastTick) {
    probeRealTick(pl, tick, isHalfTick, isLastTick);               // 0. (v0.4.4, reads only) the collision machinery at the START of the tick, before anything of it is applied
    int idx = replayBegin(pl, tick, dt, isHalfTick, isLastTick);   // 1. the state at the START of the tick, before anything of this tick is applied
    feedReplay(pl, tick);                                          // 2. the inputs of this tick (unchanged since v0.3.1)
    return idx;
}

void replayEnd(PlayLayer* pl, int callIdx) {
    if (!pl || callIdx < 0) return;
    State::get().trace.endCall(callIdx, pl->m_gameState.m_levelTime * double(gdfwr::kTps));   // did the game's own call move the level clock, and by how much?
}

// Facts of a finished silent replay of the WHOLE macro (the last run that kept a full trace), for the report that compares it with the real playback.
// Filled by RealEngineSimulator (FwAdapter.cpp); nothing decides on them.
// What differs, in words, in one place: the set-up of the silent replay, and the buttons the game applied during the real playback that did not come from
// the macro (a finger on the screen, another mod): such an input would make the real playback differ from ANY silent replay of the macro, and it would show
// up as a jump with no click of the macro anywhere near it.
static void appendSetupLines(gdfwr::TraceReport& rep, std::string const& setup) {
    auto& S = State::get();
    std::vector<std::string> lines;
    lines.push_back("Silent replay set-up: " + setup + "; Practice Mode was " + (S.practiceWas ? "ON" : "off") + " when Analyze began and is " +
                    (S.practiceWas && !S.cfg.practiceOff ? "ON" : "off") + " in the silent replay (Replay plays with it off).");
    if (S.trace.any()) {
        auto const& fr = S.trace.foreign;
        if (fr.empty()) {
            lines.push_back("Buttons that came into the game during the real playback and that did not come from the macro: none.");
        } else {
            std::string l = "Buttons that came into the game during the real playback and that did NOT come from the macro: " + std::to_string(S.trace.foreignTotal) + " (first: ";
            for (size_t i = 0; i < fr.size() && i < 6; i++) l += std::string(i ? ", " : "") + (fr[i].second ? "press" : "release") + " at tick " + std::to_string(fr[i].first);
            l += "). Since 0.4.5 the mod DROPS them (they never reach the player), so they cannot make the real playback differ from the silent replay.";
            lines.push_back(l);
        }
    }
    for (auto const& l : lines) { rep.popup.push_back(l); rep.result.push_back(l); rep.log.push_back(l); }
}

gdfwr::TraceReport makeTraceReport(gdfwr::GdfwrFile const& file, SilentRunFacts const& run) {
    auto& S = State::get();
    gdfwr::TraceInput in;
    in.modVersion = GDFWR_VERSION;
    in.clickBetweenSteps = Mod::get()->getSettingValue<bool>("click-between-steps");
    in.macro = &file.macro;
    // what the file says about itself
    auto& ff = in.file;
    ff.levelName = file.level.name;
    ff.levelId = file.level.levelId;
    ff.twoPlayer = file.level.twoPlayer || file.level.dual;
    ff.clickResolution = int(file.timing.clickResolution);
    ff.cbf = file.timing.cbf;
    ff.tps = int(file.timing.tps);
    ff.inputs = int(gdfwr::finalRunEvents(file.macro).size());
    {
        float sum = 0.f, lowest = 0.f;
        int n = 0;
        for (auto const& f : file.timing.fps) {
            if (!(f.avg > 0.f)) continue;
            sum += f.avg;
            lowest = n == 0 ? f.min : std::min(lowest, f.min);
            n++;
        }
        if (n > 0) { ff.fpsAvg = sum / float(n); ff.fpsMin = lowest; }
    }
    // the silent replay: samples[t] is the state at the START of tick t, before its inputs (RealEngineSimulator::runTrial)
    auto& sr = in.sim;
    sr.samples = run.samples;
    sr.macroHash = gdfwr::computeMacroHash(file.macro);
    sr.died = run.died;
    sr.deathTick = run.died ? run.deathTick : -1;
    sr.hasDeathSample = run.died && run.hasDeathSample;
    sr.deathSample = run.deathSample;
    sr.killer = run.killer;
    sr.endTick = run.died ? -1 : run.endTick;
    sr.stepMode = S.stepMode == StepMode::Update ? "Update" : "Direct";
    sr.stepKick = S.stepKick;
    sr.stepProbe = S.stepText;
    auto const& st = run.stepStats;
    sr.steps = st.steps;
    sr.clockForced = st.forced;
    sr.clockAdvMin = st.advMin;
    sr.clockAdvMax = st.advMax;
    sr.haveFixInfo = true;
    sr.fixOn = S.stepFix;
    sr.ownClock = S.stepOwnClock;
    sr.redone = st.redone;
    sr.redoCalls = st.redoCalls;
    sr.xStalls = st.xStalls;
    sr.xJumps = st.xJumps;
    sr.startStalls = st.startStalls;
    sr.redoTicks = st.redoTicks;
    sr.forcedTicks = st.forcedTicks;
    sr.stallTicks = st.stallTicks;
    auto const& sc = run.simCalls;
    sr.calls = sc.calls;
    sr.halfCalls = sc.half;
    sr.lastCalls = sc.last;
    sr.dtMin = sc.dtMin;
    sr.dtMax = sc.dtMax;
    // the real playback: only when it is a playback of THIS macro on THIS level
    if (!Mod::get()->getSettingValue<bool>("trace-playback")) in.unavailable = "The setting \"Record the real playback and compare it\" is off.";
    else if (!S.trace.any()) in.unavailable = "No real playback was recorded since the game was started.";
    else if (S.trace.macroHash != sr.macroHash) in.unavailable = "The macro that was played back is not the macro that was checked (it was edited after the playback).";
    else if (S.trace.levelId != file.level.levelId) in.unavailable = "The last playback was of another level.";
    else in.real = &S.trace;
    auto rep = gdfwr::buildTraceReport(in);
    appendSetupLines(rep, run.setup);
    return rep;
}


std::vector<std::filesystem::path> writeTraceFiles(gdfwr::TraceReport const& r, std::string const& levelName, std::filesystem::path const& dir,
                                                   std::string& error) {
    std::vector<std::filesystem::path> written;
    if (!r.compared) return written;
    std::string base = gdfwr::defaultFileName(levelName, localTime(), true, "");   // "Level_2026-11-23_0457"
    struct Item { char const* suffix; std::string const* text; };
    for (Item const& it : {Item{"_trace-real-playback.csv", &r.callsCsv}, Item{"_trace-compare.csv", &r.compareCsv}}) {
        if (it.text->empty()) continue;
        auto path = dir / (base + it.suffix);
        std::vector<uint8_t> bytes(it.text->begin(), it.text->end());
        std::string err;
        if (!gdfwr::writeAtomicBytes(path, bytes, false, &err)) {
            error += (error.empty() ? "" : "; ") + path.filename().string() + ": " + err;
            continue;
        }
        written.push_back(path);
    }
    return written;
}

void logTraceLines(std::vector<std::string> const& lines) {
    for (auto const& l : lines) log::info("GDFWR-TRACE {}", l);
}

}  // namespace gdfwr::game
