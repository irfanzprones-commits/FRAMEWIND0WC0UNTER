#include "Jobs.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "Hidden.hpp"
#include "Overlay.hpp"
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
    overlayClear();                                                                      // v0.4.12: the trails of an earlier analysis go
    hiddenRefresh();                                                                     // v0.4.12: the baseline runs of this analysis carry the hidden values of the game (setting "record-hidden-state")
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
    S.practiceForced = false;
    if (!m_wasPaused && PlayLayer::get() == m_pl) CCDirector::get()->getScheduler()->resumeTarget(m_pl);
    if (resetLevel && m_wasGamePaused && PlayLayer::get() == m_pl) m_pl->pauseGame(false);   // the pause menu the user came from
}
// ---------------------------------------------------------------------------------------------------
// Replay (Part 9)
namespace {
// v0.4.8: every ring display made by startReplay that may still be on screen. State::replay.hud only knows the newest one; a display that a restart, a second Replay or a
// level that was left had replaced stayed in the scene and went on drawing its rings (the report: "the ring still shows up after I force the replay").
std::vector<geode::Ref<cocos2d::CCNode>> s_huds;
}  // namespace

bool startReplay(PlayLayer* pl, std::string& err) {
    auto& S = State::get();
    if (!S.file) { err = "No recording is open."; return false; }
    auto plan = gdfwr::buildReplayPlan(*S.file);
    if (!plan.ok) { err = plan.reason; return false; }
    // v0.4.7: a playback that is still tracked, and any ring display left over from an earlier one, end HERE. `S.replay = ReplayState{}` below drops the Ref to the old
    // HUD, but the HUD is still a child of the UI layer and keeps drawing its rings in the new attempt (the "ring showing after Replay" report).
    if (S.replay.active) stopReplay(nullptr, gdfwr::TraceEnd::Left);
    dropReplayHud();
    S.replay = ReplayState{};
    S.replay.plan = std::move(plan);
    S.replay.events = gdfwr::finalRunEvents(S.file->macro);
    closePauseMenu();
    if (pl->m_isPracticeMode) pl->togglePracticeMode(false);
    pl->removeAllCheckpoints();
    pl->resetLevelFromStart();
    dropReplayHud();         // v0.4.8: whatever the restart left or the old playback still had on screen goes now (the reset hook only sees a playback that is active)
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
    // v0.4.12: the playback before this one stays for the real-vs-real check (only a playback that went on for some time; the macro and the level are compared when it is used)
    overlayClear();          // v0.4.12: the trails of an analysis go
    S.realVsReal.clear();
    if (S.trace.any() && S.trace.calls.size() > 240) {
        S.prevSeries = gdfwr::tickSeries(S.trace);
        S.prevFrameDt = S.trace.frameDt;
        S.prevMacroHash = S.trace.macroHash;
        S.prevLevelId = S.trace.levelId;
    }
    hiddenRefresh();         // v0.4.12: the trace of this playback carries the hidden values of the game (setting "record-hidden-state")
    if (Mod::get()->getSettingValue<bool>("trace-playback"))
        S.trace.begin(gdfwr::computeMacroHash(S.file->macro), S.file->level.levelId, S.file->level.name, S.replay.events.size());
    else
        S.trace = gdfwr::RealTrace{};
    probeRealArm();          // v0.4.4: the recorder of the collision machinery (setting "probe-enabled"); it only reads the game
    auto* hud = ui::ReplayHud::create(S.file->level.endTick);
    hud->setID(std::string(kReplayHudId));
    pl->m_uiLayer->addChild(hud, 99);
    S.replay.hud = hud;
    s_huds.push_back(hud);   // v0.4.8: every display ever made is known here, so dropReplayHud can end all of them, not only the one State points at
    return true;
}

void feedReplay(PlayLayer* pl, int tick) {
    auto& S = State::get();
    auto& R = S.replay;
    // v0.4.8 (diagnostics): a call whose tick is more than one above the call before skipped ticks; whatever was due in them is fed now, late. A pause that moved the level
    // clock would show up here, and in the summary that stopReplay writes.
    if (R.lastFedTick >= 0 && tick > R.lastFedTick + 1) {
        R.gaps++;
        R.gapMax = std::max(R.gapMax, tick - R.lastFedTick - 1);
        if (R.gapFirstTick < 0) R.gapFirstTick = tick;
    }
    R.lastFedTick = tick;
    // v0.4.8: a hold that the game released at a pause is pressed again HERE, in the first call after the resume, through the game's own button path (the same one the macro's
    // presses take), so the mode gets the press it would have got without the pause. Only the wave and the ship (G::holdMode): in every other mode a press is an action.
    for (int p = 0; p < 2; p++) {
        if (!R.repush[size_t(p)]) continue;
        R.repush[size_t(p)] = false;
        PlayerObject* po = p == 0 ? pl->m_player1 : pl->m_player2;
        if (!holdMode(po)) continue;
        R.feeding = true;
        {
            OwnButton own;
            pl->handleButton(true, gdfwr::kJump, p == 0);
        }
        R.feeding = false;
        R.repushed++;
    }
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

// v0.4.7: removes the ring display of a playback: the one State knows and any other node with its id in the UI layer (an orphan of an earlier playback).
// v0.4.8: ALL displays that startReplay ever made and every node with the display's id under the play layer, its UI layer or the running scene (the bounded loops cannot
// spin on a node that will not leave). The rings are children of the display and go with it.
void dropReplayHud() {
    auto& R = State::get().replay;
    auto end = [](cocos2d::CCNode* n) {
        if (n) n->removeFromParent();   // the rings are its children: they go with it
    };
    if (R.hud) end(R.hud.data());
    R.hud = nullptr;
    for (auto& n : s_huds) end(n.data());
    s_huds.clear();
    std::string const id(kReplayHudId);
    auto sweep = [&](cocos2d::CCNode* parent) {
        if (!parent) return;
        for (int guard = 0; guard < 16; guard++) {
            auto* n = parent->getChildByID(id.c_str());
            if (!n) break;
            end(n);
        }
    };
    if (auto* pl = PlayLayer::get()) { sweep(pl->m_uiLayer); sweep(pl); }
    sweep(CCDirector::get()->getRunningScene());
}

void stopReplay(char const* why, gdfwr::TraceEnd end) {
    auto& S = State::get();
    auto& R = S.replay;
    if (!R.active) { dropReplayHud(); return; }   // v0.4.7: no playback, so no rings either
    R.active = false;
    R.traceIdx = -1;
    probeRealDisarm();
    if (S.trace.recording) {   // v0.3.2: the trace of this playback ends here; one summary goes to the Geode log
        S.trace.finish(end);
        logTraceLines(gdfwr::describeRealTrace(S.trace));
        // v0.4.12: did the game do the same as in the playback before this one?
        S.realVsReal.clear();
        if (S.prevSeries.ticksWithData() > 0 && S.prevMacroHash == S.trace.macroHash && S.prevLevelId == S.trace.levelId && S.trace.any()) {
            std::vector<std::string> names;
            if (auto* pl = PlayLayer::get()) names = hiddenChunkNames(pl);
            S.realVsReal = gdfwr::realVsRealLines(S.prevSeries, gdfwr::tickSeries(S.trace), S.prevFrameDt, S.trace.frameDt, names);
            logTraceLines(S.realVsReal);
        }
    }
    dropReplayHud();
    std::string msg = why ? why : "";
    if (R.resumes > 0 || R.gaps > 0 || R.repushed > 0)   // v0.4.8: the facts a report about a pause during a playback needs
        log::info("GDFWR: during this playback the game was resumed {} time(s) (first at tick {}); {} hold(s) were pressed again after a resume; {} call(s) skipped ticks (largest gap {} tick(s), first at tick {})",
                  R.resumes, R.firstResumeTick, R.repushed, R.gaps, R.gapMax, R.gapFirstTick);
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
    // v0.4.8: in the wave and the ship the player is steered by the button being down, and what the pause released is more than a flag. The flag stays off here and the hold is
    // pressed again in the first call after the resume (feedReplay), through the game's own button path; in every other mode the flag is put back as before (no press).
    Hold put = want;
    R.repush = {false, false};
    for (int p = 0; p < 2; p++) {
        PlayerObject* po = p == 0 ? pl->m_player1 : pl->m_player2;
        if (want[size_t(p)] != 0 && (p == 0 || isTwoPlayer(pl)) && holdMode(po)) { put[size_t(p)] = 0; R.repush[size_t(p)] = true; }
    }
    syncHold(pl, put);
    clearQueuedButtons(pl);
    R.resumes++;
    if (R.firstResumeTick < 0) R.firstResumeTick = tickOf(pl);
    log::info("GDFWR: the game was resumed during a playback at tick {} (resume {}): held buttons put back as the macro expects (player 1: {} -> {}{}, player 2: {} -> {}{})", tickOf(pl), R.resumes,
              int(before[0]), int(want[0]), R.repush[0] ? ", pressed again in the next tick" : "", int(before[1]), int(want[1]), R.repush[1] ? ", pressed again in the next tick" : "");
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
    S.replay.traceIdx = S.trace.beginCall(tick, pl->m_gameState.m_levelTime * double(gdfwr::kTps), dt, pl->m_gameState.m_timeWarp, flags, sampleOf(pl, hiddenWanted(tick)));
    return S.replay.traceIdx;
}

int replayPre(PlayLayer* pl, int tick, float dt, bool isHalfTick, bool isLastTick) {
    // v0.4.7: Replay pressed in the middle of a run (45 %, 95 % of the level): the first call of the game after the restart can still carry the level clock of that run.
    // feedReplay then took every input of the macro up to that tick in one go, and every ring of that part of the macro appeared at once (the report: "the rings of 0-45 %
    // show"). The macro starts when the clock is back near 0; until then this call is not part of the playback (nothing is fed, no ring, no trace entry).
    auto& R = State::get().replay;
    if (!R.started) {
        if (tick > kReplayStartSlack) {
            if (R.staleSkipped++ == 0) R.staleFirstTick = tick;
            return -1;
        }
        R.started = true;
        if (R.staleSkipped > 0)
            log::info("GDFWR: {} call(s) after the restart still carried the level clock of the run before it (first at tick {}) and were not part of the playback", R.staleSkipped, R.staleFirstTick);
    }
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
                    (S.practiceForced || (S.practiceWas && !S.cfg.practiceOff) ? "ON" : "off") + " in the silent replay (Replay plays with it off).");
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
    if (auto* pl = PlayLayer::get()) in.chunkNames = hiddenChunkNames(pl);   // v0.4.12: the members of the player object that lie in each 32-byte chunk
    auto rep = gdfwr::buildTraceReport(in);
    appendSetupLines(rep, run.setup);
    if (!S.realVsReal.empty() && rep.compared) {   // v0.4.12: the real playback against the one before it
        for (auto const& l : S.realVsReal) { rep.result.push_back(l); rep.log.push_back(l); }
        rep.popup.push_back(S.realVsReal.back());
    }
    return rep;
}


std::vector<std::filesystem::path> writeTraceFiles(gdfwr::TraceReport const& r, std::string const& levelName, std::filesystem::path const& dir,
                                                   std::string& error, char const* tag) {
    std::vector<std::filesystem::path> written;
    if (!r.compared) return written;
    std::string base = gdfwr::defaultFileName(levelName, localTime(), true, "");   // "Level_2026-11-23_0457"
    struct Item { std::string suffix; std::string const* text; };
    std::vector<Item> items;
    const bool tagged = tag && tag[0] != 0;
    if (!tagged) items.push_back({"_trace-real-playback.csv", &r.callsCsv});
    items.push_back({std::string("_trace-compare") + (tagged ? tag : "") + ".csv", &r.compareCsv});
    items.push_back({std::string("_trace-variables") + (tagged ? tag : "") + ".csv", &r.variablesCsv});   // v0.4.12: the hidden values that differ, tick by tick
    if (!tagged) items.push_back({"_trace-frames.csv", &r.framesCsv});                                    // v0.4.12: the display frames of the real playback (dt, steps)
    if (!tagged) items.push_back({"_trails.svg", &r.trailsSvg});   // v0.4.12: the green / red paths as a picture, for the cases where the game's own screen is not the place to look
    for (Item const& it : items) {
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
