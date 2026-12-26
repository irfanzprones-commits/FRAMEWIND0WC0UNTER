#include "FwAdapter.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "Hidden.hpp"
#include "analysis/Route.hpp"
<<<<<<< HEAD
#include "core/Util.hpp"
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

using namespace geode::prelude;

namespace gdfwr::game {
namespace {
double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
std::string inexactText(int tick, StepInfo const& i) {
    char b[520];
    if (i.forced)
        std::snprintf(b, sizeof b,
                      "At tick %d the game did not take its physics step (no call moved the level clock, the mod had to). From there every state of the replay would be one step "
                      "behind the real game, so the run is not used. Turn off TPS / physics bypass and anything that changes the game speed, then run Analyze again.", tick);
    else
        std::snprintf(b, sizeof b,
                      "At tick %d the game moved the level clock by %.3f ticks in one step instead of exactly 1 (1/240 s). This mod only measures 240 TPS physics, so the run is not "
                      "used. Turn off TPS / physics bypass and anything that changes the game speed, then run Analyze again.", tick, i.advTicks);
    return b;
}
}  // namespace

RealEngineSimulator::RealEngineSimulator(PlayLayer* pl) : m_pl(pl) {}

gdfwr::fw::EnvironmentInfo RealEngineSimulator::environment() {
    if (m_envReady) return m_env;
    auto& S = State::get();
    gdfwr::fw::EnvironmentInfo e;
    e.gameVersion = Loader::get()->getGameVersion();
    e.loaderVersion = "unrecorded";                       // no loader-version call is used anywhere in this mod; see docs/ANALYSIS_STATUS.md
    e.modVersion = GDFWR_VERSION;
    // First release: classic levels only. Refuse BEFORE the probe, which restarts the level.
    if (auto why = unsupportedReason(m_pl); !why.empty()) {
        e.refusal = why;
        e.tpsOk = false;
        m_env = e;
        m_envReady = true;
        return m_env;
    }
    // Is the silent simulation able to run at all, and at 240 TPS? Only the stepping is probed here; nothing is adjusted to make a run agree with anything.
    m_probe = calibrateStepper(m_pl);
    m_startX = playerX(m_pl);
    m_portalX = endPortalX(m_pl);
    e.stepMode = S.stepMode == StepMode::Update ? "update" : "direct";
    State::get().frameMode = m_wantFrames && canFrame();   // v0.4.9: before the set-up is described
    applyGameClock();
    e.setup = describeSetup();
    e.hashCoverage = "player-core-v1: x, y, y-velocity, speed, gravity, 12 state flags and the held button of each player; dual mode; time warp";
    e.routeCoverage = "player-state transitions only: mode (the mode each player starts in is listed first), gravity side, direction, mirror, speed, dual mode, time warp (no orb, pad, portal-object or trigger hooks)";
    e.reportsPhysics = true;
    e.reportsMode = true;
    e.tps = 240;
    e.tpsOk = m_probe.tpsOk;
    {
        auto li = captureLevel(m_pl);
        e.levelId = li.levelId;
        e.levelHash = li.dataHash;
    }
    e.randomTriggers = int(randomTriggerXs(m_pl).size());
    if (!m_probe.moved)
        e.refusal = "The silent simulation does not make the player move in any way of stepping the game (" + m_probe.text + "). Nothing can be measured.";
    else if (m_probe.died)
        e.refusal = "The player dies in the start-up check of the silent simulation, before any input is applied (" + m_probe.text + "). Nothing can be measured.";
    m_env = e;
    m_envReady = true;
    return m_env;
}

<<<<<<< HEAD
void RealEngineSimulator::startRun(gdfwr::fw::TrialRequest const& rq) {
=======
// v0.4.17: a checkpoint can stand in for the start of the level only where nothing has to happen at a restart that a Practice Mode reset would not do.
bool RealEngineSimulator::canSnapshot() const {
    auto const& S = State::get();
    return m_pl && m_pl->m_isPracticeMode && m_pl->m_checkpointArray && !framed() && S.cfg.warmup == 0 && !S.cfg.rebuildSections && S.cfg.preAdvance == 0 && S.cfg.frameClock == 0;
}

bool RealEngineSimulator::startRun(gdfwr::fw::TrialRequest const& rq) {
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    auto& S = State::get();
    m_a = Active{};
    m_a.on = true;
    m_a.id = rq.id;
    S.stepStats = StepStats{};
    S.simCalls = SimCallStats{};
    // exactly what the old silent run did to start from the level start
    m_pl->removeAllCheckpoints();
<<<<<<< HEAD
    restartForSim(m_pl);                      // level from the start; S.sim and the "level ended" flags are cleared
    syncHold(m_pl, Hold{0, 0});
    m_a.prev = routeSnapshot(m_pl);
    m_a.lastPost = m_a.prev;
    // v0.4.17: a run from a snapshot. The inputs before it are part of the snapshot; the route before it is the baseline's and is not repeated here.
    if (rq.startTick > 0) {
        auto it = m_snapshots.find(rq.startTick);
        S.feed = SimFeed{};
        if (framed() || it == m_snapshots.end() || !loadSnapshotForSim(m_pl, it->second.data(), rq.startTick)) {
            m_a.rep.end = gdfwr::fw::Termination::Invalid;
            m_a.rep.invalidTick = rq.startTick;
            m_a.rep.invalidWhy = "the checkpoint at tick " + std::to_string(rq.startTick) + " could not be loaded";
            return;
        }
        m_a.t = rq.startTick;
        while (m_a.next < rq.inputs->size() && (*rq.inputs)[m_a.next].tick < rq.startTick) m_a.next++;
        m_a.prev = routeSnapshot(m_pl);
        m_a.lastPost = m_a.prev;
        return;
    }
=======
    if (!rq.captureTicks.empty()) m_snaps.clear();
    if (rq.startTick > 0) {
        auto it = m_snaps.find(rq.startTick);
        if (!canSnapshot() || it == m_snaps.end() || !loadSnapshotForSim(m_pl, it->second.data(), rq.startTick)) { m_a = Active{}; return false; }
        m_a.t = rq.startTick;
        while (m_a.next < rq.inputs->size() && (*rq.inputs)[m_a.next].tick < rq.startTick) m_a.next++;   // they are part of the snapshot's state
    } else {
        restartForSim(m_pl);                  // level from the start; S.sim and the "level ended" flags are cleared
        syncHold(m_pl, Hold{0, 0});
    }
    m_a.prev = routeSnapshot(m_pl);
    m_a.lastPost = m_a.prev;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    // v0.4.9: in the display-frame mode the inputs are applied from INSIDE the game's loop (the processCommands hook), as a real playback does
    S.feed = SimFeed{};
    m_a.framed = framed();
    if (m_a.framed) {
        S.feed.on = true;
        for (auto const& e : *rq.inputs) S.feed.events.push_back({int(e.tick), e.edge == gdfwr::fw::Edge::Press, int(e.player)});
    }
    // The route begins with the mode each player STARTS in (tick -1). Without it the mode of an input that comes before the first portal could not be told: a level can
    // start in any mode, and a cube must never be assumed. Every run of a level starts the same way, so the line is the same in all of them.
    for (int i = 0; i < 2; i++) {
<<<<<<< HEAD
        if (!m_a.prev.p[i].present) continue;
=======
        if (rq.startTick > 0 || !m_a.prev.p[i].present) continue;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        gdfwr::fw::RouteEvent ev;
        ev.player = uint8_t(i);
        ev.kind = gdfwr::fw::RouteKind::Mode;
        ev.value = m_a.prev.p[i].mode;
        ev.tick = -1;
        m_a.rep.route.push_back(ev);
    }
<<<<<<< HEAD
=======
    return true;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
}

// Route events = the CHANGES between the snapshot before this tick and the one after it, in a fixed order, so the order is comparable between runs.
void RealEngineSimulator::noteRoute(int tick, RouteSnapshot const& cur) {
    auto& route = m_a.rep.route;
    auto add = [&](uint8_t player, uint16_t kind, int value) {
        gdfwr::fw::RouteEvent ev;
        ev.player = player;
        ev.kind = kind;
        ev.value = value;
        ev.tick = tick;
        route.push_back(ev);
    };
    RouteSnapshot const& old = m_a.prev;
    for (int i = 0; i < 2; i++) {
        auto const& a = old.p[i];
        auto const& b = cur.p[i];
        if (!a.present && b.present) { add(uint8_t(i), gdfwr::fw::RouteKind::Mode, b.mode); continue; }   // a player that appears (dual mode): its mode is listed, so its inputs can be told
        if (!a.present || !b.present) continue;           // a player that disappears is the dual-mode event below
        if (a.mode != b.mode) add(uint8_t(i), gdfwr::fw::RouteKind::Mode, b.mode);
        if (a.upsideDown != b.upsideDown) add(uint8_t(i), gdfwr::fw::RouteKind::Gravity, b.upsideDown ? 1 : 0);
        if (a.goingLeft != b.goingLeft) add(uint8_t(i), gdfwr::fw::RouteKind::Direction, b.goingLeft ? 1 : 0);
        if (a.sideways != b.sideways) add(uint8_t(i), gdfwr::fw::RouteKind::Mirror, b.sideways ? 1 : 0);
        if (a.speedMilli != b.speedMilli) add(uint8_t(i), gdfwr::fw::RouteKind::Speed, b.speedMilli);
    }
    if (old.dual != cur.dual) add(0, gdfwr::fw::RouteKind::Dual, cur.dual ? 1 : 0);
    if (old.timeWarpMilli != cur.timeWarpMilli) add(0, gdfwr::fw::RouteKind::TimeWarp, cur.timeWarpMilli);
    m_a.prev = cur;
}

gdfwr::fw::TrialReport RealEngineSimulator::finish(gdfwr::fw::TrialRequest const& rq) {
    auto& S = State::get();
    // A run that ended inside its unchanged prefix (it should not: the baseline lived through it) still reports the route of the ticks it did run.
    if (m_a.prefix > 0 && !m_a.prefixDone && rq.prefixRoute)
        for (auto const& ev : *rq.prefixRoute) if (ev.tick >= 0 && ev.tick < m_a.prefix && ev.tick <= m_a.rep.endTick) m_a.rep.route.push_back(ev);
<<<<<<< HEAD
    if (rq.wantEndState && m_a.rep.end != gdfwr::fw::Termination::Invalid) m_a.rep.endState = endStateHash();
    gdfwr::fw::TrialReport r = std::move(m_a.rep);
    m_a = Active{};
    S.feed = SimFeed{};   // v0.4.9
    // a run that kept a full trace (a baseline replay or a canary) is the one the comparison with the real playback is about
    if (rq.wantTrace && rq.toCompletion) {
=======
    gdfwr::fw::TrialReport r = std::move(m_a.rep);
    if (rq.wantEndState) r.endState = stateHash(m_pl);
    m_a = Active{};
    S.feed = SimFeed{};   // v0.4.9
    // a run that kept a full trace (a baseline replay or a canary) is the one the comparison with the real playback is about
    if (rq.wantTrace && rq.toCompletion && rq.startTick == 0) {
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        m_facts.samples = r.samples;
        m_facts.died = r.end == gdfwr::fw::Termination::Died;
        m_facts.deathTick = r.deathTick;
        m_facts.hasDeathSample = m_facts.died && !r.samples.empty();
        if (m_facts.hasDeathSample) m_facts.deathSample = r.samples.back();
        m_facts.killer = r.killer;
        m_facts.endTick = r.end == gdfwr::fw::Termination::LevelEnd ? r.endTick : -1;
        m_facts.stepStats = S.stepStats;
        m_facts.simCalls = S.simCalls;
        m_facts.setup = m_env.setup;
    }
    return r;
}

<<<<<<< HEAD
// v0.4.17: what two runs that are the same must agree on after their last step: the state hash and what the hash does not cover (rotation, hit box, vehicle).
uint64_t RealEngineSimulator::endStateHash() const {
    const auto s = sampleOf(m_pl, false);
    uint64_t h = stateHash(m_pl);
    for (float v : {s.x1, s.y1, s.vy1, s.x2, s.y2, s.vy2, s.rot1, s.rw1, s.rh1}) h = gdfwr::hashPod(h, v);
    return gdfwr::hashPod(h, s.mode1);
}

// v0.4.17 [BINDING] PlayLayer::createCheckpoint. Only in Practice Mode: without it the game cannot load what is made here.
void RealEngineSimulator::captureSnapshot(int tick) {
    if (!m_pl->m_isPracticeMode) return;
    if (auto* cp = m_pl->createCheckpoint()) {
        m_snapshots[tick] = cp;
        m_a.rep.capturedTicks.push_back(tick);
    }
}

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
bool RealEngineSimulator::canFrame() const {
    auto& S = State::get();
    return !S.frameShape.empty() && S.stepMode == StepMode::Update && S.stepOwnClock && m_probe.moved;
}

void RealEngineSimulator::applyGameClock() {
    if (m_gameClock) State::get().cfg.frameClock = framed() ? 2 : 0;
}

void RealEngineSimulator::useFrameShape(bool on, bool gameClock) {
    m_wantFrames = on;
    m_gameClock = gameClock;
    if (m_envReady) {
        State::get().frameMode = framed();
        applyGameClock();
        m_env.setup = describeSetup();
    }
}

namespace {
std::string frameInexactText(int tick, int n, int steps, double adv) {
    char b[520];
    std::snprintf(b, sizeof b,
                  "In the display frame that starts at tick %d the game took %d physics step(s) and moved the level clock by %.3f ticks instead of %d steps of exactly 1 tick (1/240 s). This mod only "
                  "measures 240 TPS physics, so the run is not used. Turn off TPS / physics bypass and anything that changes the game speed, then run Analyze again.", tick, steps, adv, n);
    return b;
}
}  // namespace

// v0.4.9. One display frame of a run: the game takes all the steps of the next group in ONE update() call; the hooks record each step (Bridge.cpp FrameRun). The ticks are read one
// by one by runTrial afterwards. false = the frame is not usable (a step that was not one 1/240 s physics step): rep is filled and the run is over.
bool RealEngineSimulator::stepNextFrame(gdfwr::fw::TrialRequest const& rq, int t) {
    auto& S = State::get();
    Active& A = m_a;
    FrameRun& fr = A.fr;
    fr.first = t;
    fr.n = A.shapeIdx < S.frameShape.size() ? int(S.frameShape[A.shapeIdx]) : S.frameDefault;
    A.shapeIdx++;
    fr.n = std::clamp(fr.n, 1, gdfwr::kMaxFrameTicks);
    fr.wantSample = rq.wantTrace;
    fr.wantExt = rq.wantTrace && State::get().hiddenOn;   // v0.4.12: the hidden values of the game are recorded next to the position (report only)
    fr.hashFrom = rq.wantTrace ? 0 : (!rq.toCompletion && rq.baselineHashes && rq.rejoinAfterTick >= 0) ? rq.rejoinAfterTick : INT_MAX;
    fr.physFrom = rq.physFrom;
    fr.physTo = rq.physTo;
    const float warpBefore = m_pl->m_gameState.m_timeWarp;
    stepFrame(m_pl, fr);
    A.frameEnd = t + fr.n;
    S.stepStats.steps += uint64_t(fr.n);
    // A frame in which the player died or the level ended is not judged (the game may stop its loop there); every other frame must be n whole steps.
    const bool over = S.sim.dead || S.sim.done || m_pl->m_levelEndAnimationStarted;
    if (over) return true;
    bool whole = fr.steps == fr.n && fr.missed == 0;
    for (auto const& ft : fr.ticks) if (!ft.pre || !ft.post) whole = false;
    const double adv = (fr.clockAfter - fr.clockBefore) * double(gdfwr::kTps);
    const bool clockBad = std::fabs(warpBefore - 1.f) < 1e-4f && std::fabs(adv - double(fr.n)) > 2e-3 * double(fr.n);
    if (whole && !clockBad) return true;
    A.rep.end = gdfwr::fw::Termination::Invalid;
    A.rep.invalidTick = t;
    A.rep.invalidWhy = frameInexactText(t, fr.n, fr.steps, adv);
    return false;
}

gdfwr::fw::TrialReport RealEngineSimulator::runTrial(gdfwr::fw::TrialRequest const& rq) {
    using gdfwr::fw::Termination;
    auto& S = State::get();
    if (!m_a.on || m_a.id != rq.id) {                  // a new request (an abandoned run is simply forgotten)
<<<<<<< HEAD
        if (rq.startTick < 0 || !rq.inputs) {
            gdfwr::fw::TrialReport bad;
            bad.end = Termination::Invalid;
            bad.invalidWhy = "the request has no inputs or a negative start tick";
            return bad;
        }
        if (!rq.captureTicks.empty()) m_snapshots.clear();   // a new set replaces the old one
        startRun(rq);
        if (m_a.rep.end == Termination::Invalid) {
            gdfwr::fw::TrialReport bad = std::move(m_a.rep);
            m_a = Active{};
            return bad;
        }
        // v0.4.7: a hint is only used when the baseline's route is there to take over; the hint is never trusted beyond what the request carries
        if (rq.prefixRoute && rq.prefixSafeUntilTick > 0) m_a.prefix = rq.prefixSafeUntilTick;
=======
        if (!rq.inputs || !startRun(rq)) {
            gdfwr::fw::TrialReport bad;
            bad.end = Termination::Invalid;
            bad.invalidWhy = rq.inputs ? "the checkpoint at tick " + std::to_string(rq.startTick) + " could not be loaded" : std::string("the request has no inputs");
            return bad;
        }
        // v0.4.7: a hint is only used when the baseline's route is there to take over; the hint is never trusted beyond what the request carries
        if (rq.startTick == 0 && rq.prefixRoute && rq.prefixSafeUntilTick > 0) m_a.prefix = rq.prefixSafeUntilTick;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    }
    Active& A = m_a;
    gdfwr::fw::TrialReport& rep = A.rep;
    auto const& in = *rq.inputs;
    int sinceCheck = 0;
    for (;; A.t++) {
        const int t = A.t;
        // out of time for this frame? Never before 16 ticks of progress, so that every call moves the run on. The clock is read every 64 ticks (v0.4.7: it used to be read on
        // every tick after the 16th); a run can therefore overshoot its slice by up to 63 ticks, about a millisecond.
        ++sinceCheck;
        if (sinceCheck >= 16) {
            bool out = m_sliceTicks > 0 && sinceCheck >= m_sliceTicks;
            if (!out && m_deadlineMs > 0.0 && (sinceCheck & 63) == 0) out = nowMs() > m_deadlineMs;
            if (out) {
                gdfwr::fw::TrialReport p;
                p.pending = true;
                return p;
            }
        }
        // v0.4.9: the display-frame mode takes all the steps of a frame at once; the ticks of the frame are then read one by one below, exactly as a single step is
        if (A.framed && t >= A.frameEnd && !stepNextFrame(rq, t)) return finish(rq);
        const FrameTick* ft = A.framed ? &A.fr.ticks[size_t(t - A.fr.first)] : nullptr;
        if (ft && !(ft->pre && ft->post)) {   // the game did not take this tick's step in the frame (it can only be after the frame's end was judged: a death / end frame)
            rep.end = Termination::Invalid;
            rep.invalidTick = t;
            rep.invalidWhy = frameInexactText(A.fr.first, A.fr.n, A.fr.steps, (A.fr.clockAfter - A.fr.clockBefore) * double(gdfwr::kTps));
            return finish(rq);
        }
        // The end of the unchanged prefix: the state now is the baseline's state at the start of tick `prefix`. The route of the prefix is the baseline's (taken over here, only
        // for the ticks this run really reached), and the snapshot the next change is measured against is the real one.
        if (A.prefix > 0 && !A.prefixDone && t >= A.prefix) {
            A.prefixDone = true;
            for (auto const& ev : *rq.prefixRoute) if (ev.tick >= 0 && ev.tick < A.prefix) rep.route.push_back(ev);
            A.prev = ft ? A.lastPost : routeSnapshot(m_pl);
        }
        if (t > rq.hardLimitTick) {
            rep.end = rq.toCompletion ? Termination::Invalid : Termination::Horizon;
            rep.invalidWhy = "the level did not end within " + std::to_string(rq.hardLimitTick) + " ticks";
            rep.invalidTick = t;
            return finish(rq);
        }
        if (!rq.toCompletion && t > rq.horizonTick) { rep.end = Termination::Horizon; return finish(rq); }

        // ---- the state at the START of tick t (before the inputs of the tick) ----
        const bool needHash = rq.wantTrace || (!rq.toCompletion && rq.baselineHashes && rq.rejoinAfterTick >= 0 && t >= rq.rejoinAfterTick);
        uint64_t h = 0;
        if (needHash) h = ft ? ft->hash : stateHash(m_pl);
        rep.finalHash = h;
        if (rq.wantTrace) { rep.hashes.push_back(h); rep.samples.push_back(ft ? ft->sample : sampleOf(m_pl, hiddenWanted(t))); }
        if (rq.physFrom >= 0 && t >= rq.physFrom && t <= rq.physTo) {
            if (rep.physFrom < 0) rep.physFrom = t;
            rep.physHashes.push_back(ft ? ft->physHash : physicsHash(m_pl));
        }
        if (!rq.toCompletion && rq.baselineHashes && rq.rejoinAfterTick >= 0 && t >= rq.rejoinAfterTick && size_t(t) < rq.baselineHashes->size()) {
            if (h == (*rq.baselineHashes)[size_t(t)]) { if (++A.equalRun == 1) A.equalStart = t; } else A.equalRun = 0;
            if (A.equalRun >= rq.rejoinTicks) { rep.end = Termination::Rejoined; rep.rejoinStart = A.equalStart; return finish(rq); }
        }

<<<<<<< HEAD
        if (!A.framed && std::find(rq.captureTicks.begin(), rq.captureTicks.end(), t) != rq.captureTicks.end()) captureSnapshot(t);   // before the inputs of the tick

        // ---- the inputs of tick t, through the call the real playback uses, then exactly one physics step ----
        if (!A.framed) {   // (display-frame mode: the hook applied them inside the frame, before the step of this tick)
=======
        // ---- the inputs of tick t, through the call the real playback uses, then exactly one physics step ----
        if (!A.framed) {   // (display-frame mode: the hook applied them inside the frame, before the step of this tick)
            // v0.4.17: a snapshot of the state at the START of this tick, before its inputs
            if (std::find(rq.captureTicks.begin(), rq.captureTicks.end(), t) != rq.captureTicks.end() && canSnapshot()) {
                if (auto* cp = m_pl->createCheckpoint()) {
                    m_snaps[t] = cp;
                    rep.capturedTicks.push_back(t);
                }
            }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
            while (A.next < in.size() && in[A.next].tick <= t) {
                auto const& e = in[A.next++];
                OwnButton own;   // v0.4.5: the macro's own input: the handleButton hook lets it through and drops every other button change while the game is ours
                m_pl->handleButton(e.edge == gdfwr::fw::Edge::Press, gdfwr::kJump, e.player == 0);   // [BINDING] as in feedReplay
            }
            stepTick(m_pl);
        }
        rep.endTick = t;
        rep.ticksSimulated++;
        const bool inPrefix = A.prefix > 0 && t < A.prefix;      // v0.4.7: nothing that the baseline has not already shown can happen here; every tick is still stepped
        if (!inPrefix) noteRoute(t, ft ? ft->route : routeSnapshot(m_pl));
        if (ft) A.lastPost = ft->route;

        if (ft ? ft->dead : S.sim.dead) {
            rep.end = Termination::Died;
            rep.deathTick = t;
            rep.diedMask = S.sim.diedMask;
            rep.killer = killerText();
            return finish(rq);
        }
        // This mod measures 240 TPS physics and nothing else: a tick in which the game did not take exactly one 1/240 s step is not a tick of that physics.
        // The run says nothing about the macro and is never counted.
        if (!A.framed && stepWasInexact()) {
            rep.end = Termination::Invalid;
            rep.invalidTick = t;
            rep.invalidWhy = inexactText(t, S.lastStep);
            return finish(rq);
        }
        // The end of the level. The hooks of playEndAnimationToPos / levelComplete set sim.done and the game's own end flag is read by levelEndReason: both
        // are the GAME saying so. The end-portal position rule is the safety net; the result says when it was the one that ended the run (endVia).
        // (display-frame mode: the game tests the end after the LAST step of a frame, so only the last tick of a frame can be the end)
        const bool endHere = !A.framed || t == A.frameEnd - 1;
        if (char const* how = !endHere ? nullptr : S.sim.done ? "game end hook" : inPrefix ? nullptr : levelEndReason(m_pl, m_startX)) {
            rep.end = Termination::LevelEnd;
            rep.endVia = how;
            return finish(rq);
        }
    }
}

}  // namespace gdfwr::game
