// Runs the REAL adapter (src/game/FwAdapter.cpp, Bridge.cpp) and the REAL engine against a tiny fake game.
// It proves OUR logic: when inputs are applied, at which moment the state is sampled, how a trial ends, how a run is cut into time slices and
// abandoned, what the route and the physics hash report, and that the engine can measure a window through it.
// It does NOT prove anything about Geometry Dash: the fake game is ours too. Build + run: sh tests/fw_adapter.sh
#include <Geode/Geode.hpp>

#include <climits>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>

#include "analysis/Engine.hpp"
#include "analysis/PracticeStart.hpp"
#include "core/Probe.hpp"
#include "core/Session.hpp"
#include "core/Trace.hpp"
#include "game/FwAdapter.hpp"
#include "game/FwJob.hpp"
#include "game/Hidden.hpp"
#include "game/Probe.hpp"
#include "ui/Overlays.hpp"

// ---- link stubs for the UI pieces Jobs.cpp refers to (never used here) ----
namespace gdfwr::ui {
ReplayHud* ReplayHud::create(int) { return nullptr; }
void ReplayHud::onAction(PlayLayer*, gdfwr::ReplayRing const&, cocos2d::CCPoint) {}
}  // namespace gdfwr::ui

using namespace gdfwr;
namespace G = gdfwr::game;
namespace F = gdfwr::fw;

static int g_fail = 0, g_checks = 0;
#define CHECK_EQ(a, b) do { g_checks++; if (!((a) == (b))) { g_fail++; std::printf("  FAIL line %d: %s == %s\n", __LINE__, #a, #b); } } while (0)
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; std::printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// ---- the fake game: the player runs right 1 unit per tick; an obstacle kills it at `tick` unless a press was applied in [lo, hi] ----
struct Obstacle { int tick, lo, hi; };
// v0.4.17: what the fake game keeps in a checkpoint (the held button is not part of it, as in the real game)
struct FakeCheckpoint : CheckpointObject {
    float x = 0, y = 0, activeX = 0; int tick = 0, lastPress = 0; bool ship = false, flip = false, started = false;
    PlayerCheckpoint player;
};
struct FakeGame : PlayLayer {
    std::vector<Obstacle> obstacles;
    float portalX = 1000.f;
    float x = 0;
    int tick = 0;
    int lastPress = -1000;               // y = ticks since the last press, up to 20: a press leaves a trace that wears off after 20 ticks (so runs can rejoin)
    long resets = 0, stepsRun = 0;
    int shipAtTick = -1, flipAtTick = -1;   // route: the player turns into a ship / the gravity flips at these ticks
    int dualAtTick = -1;                    // route: dual mode starts at this tick and player 2 appears, as a ball
    float framePortalX = -1.f;              // v0.4.9: a ship portal that only takes effect once the game's PER-update() bookkeeping (activeX, set at the end of every update() call) has seen the
                                            // player at or beyond it: with one step per update() call that is the next step, in a display frame of 4 steps up to 4 steps later (Wave challenge 11)
    float activeX = 0;
    int spinPortalTick = -1;                // v0.4.13: a ship portal that the cube touches one tick LATER when its spinning icon has turned 200..260 degrees (a rotated hit box against a
    int spinStartTick = 40;                 // rotated portal). The icon spins from spinStartTick at 960 degrees per second of the game's ACTION MANAGER, not of the physics
    cocos2d::CCNode icon;
    int spinShipTick = -1;                  // the tick at which the portal was taken in this run
    int updateCalls = 0;
    std::vector<double> mgrAtUpdate;        // v0.4.12: the seconds the game's action manager had been moved by when each update() call began
    int killIfShipAtTick = -1;              // v0.4.10: the player dies in the step of this tick if it is a ship by then (one step per update() call: the portal came earlier, so it is; in display frames not yet)
    int liftUnlessRebuiltFrom = -1;         // v0.4.10: from this tick on the player is 30 units higher unless the game has rebuilt its active-object list (m_resetActiveObjects) at least once in this run:
                                            // a quirk that only the silent set-up "active list rebuilt in every step" cures, whatever the way of stepping
    bool listRebuilt = false;
    int clockChangeTick = -1;               // from this tick on a step moves the level clock by TWO ticks (a TPS bypass switched on mid-run)
    bool endFlag = false;                   // the game's own end-of-level flag is set when the portal is reached (instead of only the position rule)
    std::vector<std::pair<int, bool>> buttonLog;   // (world tick at the call, down)
    bool blind = false;                     // v0.4.4: an obstacle is only found when the game's active-object list is rebuilt before every step (m_resetActiveObjects): a stand-in for the mystery
    bool stepOnTinyDt = false;              // v0.4.4: an update() with a tiny dt still takes one step (a game whose warm-up frames are not free)
    bool antiCheat = false;                 // v0.4.5: the game's anti-cheat check as the probe of 0.4.4 saw it: until m_damageVerified is true, every step puts the spike on the player and
                                            // calls destroyPlayer with it, and the hazards behind the spike in the game's loop are not looked at in that step
    int antiCheatCalls = 0;
    std::vector<std::unique_ptr<GameObject>> objects;   // v0.4.4: the level's objects (m_objects), for the dump
    cocos2d::CCArray objArray;
    GJGameLevel level;
    EndPortalObject portal;
    PlayerObject p1, p2;
    GameObject killer, acSpike;
    FakeGame() {
        m_anticheatSpike = &acSpike; acSpike.m_objectID = 8;
        m_player1 = &p1;
        m_checkpointArray = &checkpoints;
        m_endPortal = &portal;
        m_level = &level; level.m_levelName = "Fake";
        portal.setPositionX(portalX);
        PlayLayer::current() = this;
        m_started = true;
    }
    ~FakeGame() { PlayLayer::current() = nullptr; }
    int labelShows = 0;                  // v0.4.6: the number the level's "Attempt N" text shows (the game writes it on every restart)
    void resetLevelFromStart() override {
        resets++;
#ifndef GDFWR_STUB_NO_ATTEMPT_MEMBERS
        m_attempts++; level.m_attempts = level.m_attempts.value() + 1; labelShows = m_attempts;   // v0.4.6: the game counts an attempt for EVERY restart
#endif
        x = 0; tick = 0; lastPress = -1000; activeX = 0; listRebuilt = false;
        icon.m_actionElapsed = 0; icon.m_runningActions = 0; spinShipTick = -1;
        m_damageVerified = false;                           // v0.4.5: the real game starts every run unverified
        m_gameState.m_levelTime = 0;
        m_started = true;
        m_levelEndAnimationStarted = false;
        p1.setPositionX(x); p1.setPositionY(20); p1.m_holdingButtons.clear(); p1.m_yVelocity = 0;
        p1.m_isShip = false; p1.m_isUpsideDown = false;
        m_gameState.m_isDualMode = false; m_player2 = nullptr; p2.m_isBall = false;   // a restart ends dual mode
        portal.setPositionX(portalX);
    }
    void startGame() override { m_started = true; }
    // v0.4.17: the game's checkpoints. A reset in Practice Mode loads the last one of the list.
    cocos2d::CCArray checkpoints;
    std::vector<std::unique_ptr<FakeCheckpoint>> made;
    long loads = 0;
    float restoreError = 0.f;            // how wrong a loaded checkpoint is about the height of the player
    int dieInPracticeAtTick = -1;        // a level in which the macro only survives outside Practice Mode
    CheckpointObject* createCheckpoint() override {
        auto c = std::make_unique<FakeCheckpoint>();
        c->x = x; c->y = p1.getPositionY(); c->activeX = activeX; c->tick = tick; c->lastPress = lastPress;
        c->ship = p1.m_isShip; c->flip = p1.m_isUpsideDown; c->started = m_started;
        c->m_gameState = m_gameState; c->player.m_position = {x, c->y}; c->m_player1Checkpoint = &c->player;
        made.push_back(std::move(c));
        return made.back().get();
    }
    void removeAllCheckpoints() override { if (m_checkpointArray) m_checkpointArray->removeAllObjects(); }
    void resetLevel() override {
        if (!m_isPracticeMode || !m_checkpointArray || m_checkpointArray->count() == 0) return resetLevelFromStart();
        auto* c = static_cast<FakeCheckpoint*>(m_checkpointArray->lastObject());
        resetLevelFromStart();
        loads++;
        x = c->x; tick = c->tick; lastPress = c->lastPress; activeX = c->activeX; m_started = c->started;
        m_gameState = c->m_gameState;
        p1.setPositionX(x); p1.setPositionY(c->y + restoreError); p1.m_isShip = c->ship; p1.m_isUpsideDown = c->flip;
    }
    int ownSeenMax = 0;                     // v0.4.5: the highest State::ownButtons that handleButton saw (the mod's own feeding raises it)
    void handleButton(bool down, int, bool) override {
        ownSeenMax = std::max(ownSeenMax, G::State::get().ownButtons);
        buttonLog.push_back({tick, down});
        p1.m_holdingButtons[1] = down;
        if (down) { lastPress = tick; p1.m_yVelocity = 10; }
    }
    void die() { killer.m_objectID = 8; killer.setPosition({x + 5.f, 105.f}); G::simDestroyPlayer(this, &p1, &killer); }
    void step() {
        if (!m_started) return;
        const bool seeActive = m_resetActiveObjects;
        if (blind || liftUnlessRebuiltFrom >= 0) m_resetActiveObjects = false;   // the game uses the flag once, as the real one does when it has rebuilt its list (v0.4.10: also for the lift quirk, or a set-up that
                                                                                 // set it would leave it standing for the runs after it)
        bool shadowed = false;
        if (antiCheat && !m_damageVerified) {                // the check is not done yet: the spike is on the player and the game asks destroyPlayer about it
            antiCheatCalls++;
            acSpike.setPosition({x, 105.f});
            G::simDestroyPlayer(this, &p1, &acSpike);        // what the destroyPlayer hook does in our own run
            shadowed = true;                                 // the real game does not go on to the hazards behind the spike in this step
        }
        if (seeActive) listRebuilt = true;
        if (killIfShipAtTick >= 0 && tick == killIfShipAtTick && p1.m_isShip && !shadowed) return die();   // v0.4.10
        if (m_isPracticeMode && tick == dieInPracticeAtTick) G::simDestroyPlayer(this, &p1, nullptr);
        for (auto const& o : obstacles) {
            if (o.tick != tick) continue;
            if (shadowed) continue;
            if (blind && !seeActive) continue;
            bool ok = lastPress >= o.lo && lastPress <= o.hi;
            if (!ok) return die();
        }
        x += 1; tick++; stepsRun++;
        if (tick == shipAtTick) p1.m_isShip = true;
        if (framePortalX >= 0.f && activeX >= framePortalX) p1.m_isShip = true;   // v0.4.9: seen by the bookkeeping of an earlier update() call
        if (tick == flipAtTick) p1.m_isUpsideDown = true;
        if (spinPortalTick >= 0 && tick == spinStartTick) { icon.m_runningActions = 1; icon.m_actionElapsed = 0; }
        if (spinPortalTick >= 0 && !p1.m_isShip && tick >= spinPortalTick) {
            const double turned = icon.m_actionElapsed * 960.0;
            if (tick > spinPortalTick || turned < 200.0 || turned > 260.0) { p1.m_isShip = true; spinShipTick = tick; }
        }
        if (tick == dualAtTick) { m_gameState.m_isDualMode = true; m_player2 = &p2; p2.m_isBall = true; p2.setPositionX(x); p2.setPositionY(20); }
        m_gameState.m_levelTime += (clockChangeTick >= 0 && tick >= clockChangeTick) ? 2.0 / 240.0 : 1.0 / 240.0;
        p1.setPositionX(x); p1.setPositionY(float(std::min(tick - lastPress, 20)) + (((framePortalX >= 0.f || spinPortalTick >= 0) && p1.m_isShip) ? 50.f : 0.f) + ((liftUnlessRebuiltFrom >= 0 && tick >= liftUnlessRebuiltFrom && !listRebuilt) ? 30.f : 0.f)); p1.m_yVelocity = 0;   // (v0.4.9: the ship portal of the display-frame tests lifts the player: the run differs in its samples, not only in its route)
        if (endFlag && x >= portalX) m_levelEndAnimationStarted = true;
    }
    void processCommands(float, bool, bool) override { G::simPre(this, tick); step(); G::simPost(this); }   // simPre / simPost: what the processCommands hook of the mod does
    void update(float dt) override {                                                              // as the real game: round(dt * 240) steps, each through processCommands
        int n = int(std::lround(double(dt) * 240.0));
        if (stepOnTinyDt && n < 1) n = 1;
        updateCalls++;
        mgrAtUpdate.push_back(cocos2d::CCActionManager::time());
        for (int i = 0; i < n; i++) {
            G::simPre(this, tick);
            step();
            G::simPost(this);
            if (G::State::get().sim.dead) break;
        }
        activeX = x;                                                                              // v0.4.9: the bookkeeping of the game, once per update() call
    }
    GameObject* addObject(int id, float ox, float oy, GameObjectType ty) {
        auto o = std::make_unique<GameObject>();
        o->m_objectID = id; o->setPosition({ox, oy}); o->m_objectType = ty;
        o->m_objectRect = cocos2d::CCRect{cocos2d::CCPoint(ox - 3.4f, oy - 6.f), cocos2d::CCSize(6.8f, 13.5f)};
        objArray.m_items.push_back(o.get());
        objects.push_back(std::move(o));
        m_objects = &objArray;
        return objects.back().get();
    }
};

struct Rig {
    FakeGame game;
    G::RealEngineSimulator sim{&game};
    Rig() { auto& S = G::State::get(); S.sim.begin(); S.stepMode = G::StepMode::Direct; S.stepKick = false; S.cfg = {}; S.cfgBase = {}; }
    ~Rig() { G::State::get().sim.end(); }
};

static std::vector<F::InputEvent> macro(std::initializer_list<std::array<int, 2>> ev) {   // {tick, press?}
    std::vector<F::InputEvent> v;
    uint32_t seq = 0;
    for (auto e : ev) v.push_back(F::InputEvent{e[0], 0, e[1] ? F::Edge::Press : F::Edge::Release, seq++});
    return v;
}
static F::TrialReport run(F::ISimulator& sim, std::vector<F::InputEvent> const& in, F::TrialRequest rq, uint64_t id) {
    rq.id = id;
    rq.inputs = &in;
    F::TrialReport r;
    for (int i = 0; i < 100000; i++) { r = sim.runTrial(rq); if (!r.pending) break; }
    return r;
}
static F::TrialRequest full() { F::TrialRequest rq; rq.toCompletion = true; rq.wantTrace = true; rq.physFrom = 0; rq.physTo = INT_MAX; return rq; }

static void testEnvironment() {
    Rig r;
    auto e = r.sim.environment();
    CHECK(e.refusal.empty() && e.tpsOk && e.reportsPhysics && e.tps == 240);
    CHECK(!e.stepMode.empty() && !e.setup.empty() && !e.hashCoverage.empty() && !e.routeCoverage.empty());
    CHECK_EQ(e.randomTriggers, 0);
    CHECK(e.routeCoverage.find("no orb") != std::string::npos);        // the route's limits are in every record, in words
    CHECK(e.reportsMode);                                               // the route lists the mode each player starts in: the tap rule may read the mode of an input from it
    long before = r.game.resets;
    r.sim.environment();                                                // cached: no second probe
    CHECK_EQ(r.game.resets, before);
}
static void testPlatformerIsRefusedBeforeAnyRestart() {
    Rig r;
    r.game.m_isPlatformer = true;
    auto e = r.sim.environment();
    CHECK(!e.refusal.empty() && e.refusal.find("Platformer") != std::string::npos);
    CHECK_EQ(r.game.resets, 0L);                                        // the probe (which restarts the level) did not run
}
static void testBaselineTraceConventions() {
    Rig r;
    r.sim.environment();
    auto in = macro({{5, 1}, {9, 0}});
    auto rep = run(r.sim, in, full(), 1);
    CHECK(rep.end == F::Termination::LevelEnd && rep.endTick == 999);
    CHECK_EQ(rep.hashes.size(), size_t(1000));
    CHECK_EQ(rep.samples.size(), size_t(1000));
    CHECK_EQ(rep.physHashes.size(), size_t(1000));
    CHECK(rep.physFrom == 0);
    // samples[t] is the state at the START of tick t, BEFORE its inputs: x equals t, and the press of tick 5 shows only from tick 6 on
    for (int t : {0, 1, 5, 6, 100, 999}) CHECK_EQ(rep.samples[size_t(t)].x1, float(t));
    CHECK_EQ(rep.samples[5].y1, 20.f);                                  // not pressed yet (before the inputs of tick 5)
    CHECK_EQ(rep.samples[6].y1, 1.f);                                   // 6 - 5
    // the inputs: applied at the tick they are for, before that tick's step, in list order, nothing else
    CHECK_EQ(r.game.buttonLog.size(), size_t(2));
    CHECK(r.game.buttonLog[0] == std::make_pair(5, true) && r.game.buttonLog[1] == std::make_pair(9, false));
    CHECK(rep.endVia == "end portal");
    CHECK_EQ(rep.route.size(), size_t(1));                              // nothing happens on the way, but the route says which mode the player STARTS in (a cube): tick -1
    CHECK(!rep.route.empty() && rep.route[0].kind == F::RouteKind::Mode && rep.route[0].value == 0 && rep.route[0].tick == -1 && rep.route[0].player == 0);
    CHECK(rep.ticksSimulated == 1000 && !rep.pending);
    // the run is the last full run, kept for the comparison with the real playback
    CHECK(r.sim.lastFullRun().samples.size() == 1000 && !r.sim.lastFullRun().died && r.sim.lastFullRun().endTick == 999 && !r.sim.lastFullRun().setup.empty());
}
static void testTheGamesOwnEndFlag() {
    Rig r;
    r.sim.environment();
    r.game.endFlag = true;
    r.game.portalX = 1000.f; r.game.portal.setPositionX(1000.f);
    auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
    CHECK(rep.end == F::Termination::LevelEnd);
    CHECK(rep.endVia == "end animation" || rep.endVia == "game end hook");   // the game said so: not the position rule
}
static void testDeath() {
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    r.sim.environment();
    auto in = macro({{100, 1}, {110, 0}});                              // jumps far too early
    auto rep = run(r.sim, in, full(), 1);
    CHECK(rep.end == F::Termination::Died && rep.deathTick == 230 && rep.diedMask == 1 && !rep.killer.empty());
    CHECK_EQ(rep.hashes.size(), size_t(231));                           // the state at the start of tick 230 was recorded before the fatal step
    CHECK(r.sim.lastFullRun().died && r.sim.lastFullRun().deathTick == 230);
}
static void testHorizonAndLimits() {
    Rig r;
    r.sim.environment();
    auto in = macro({{5, 1}, {9, 0}});
    F::TrialRequest rq; rq.horizonTick = 50;
    auto a = run(r.sim, in, rq, 1);
    CHECK(a.end == F::Termination::Horizon && a.endTick == 50 && a.ticksSimulated == 51);
    F::TrialRequest lim; lim.toCompletion = true; lim.hardLimitTick = 100;      // the level is longer than that
    auto b = run(r.sim, in, lim, 2);
    CHECK(b.end == F::Termination::Invalid && b.invalidWhy.find("did not end") != std::string::npos);
    F::TrialRequest snap; snap.startTick = 10;                                  // no snapshot was made at that tick: said, not faked
    auto c = run(r.sim, in, snap, 3);
    CHECK(c.end == F::Termination::Invalid && c.invalidWhy.find("could not be loaded") != std::string::npos);
}
static void testRejoin() {
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    r.sim.environment();
    auto base = macro({{165, 1}, {180, 0}});
    auto b = run(r.sim, base, full(), 1);
    CHECK(b.end == F::Termination::LevelEnd);
    auto moved = macro({{164, 1}, {180, 0}});                           // one tick earlier: a different trace for 20 ticks, then the same state
    F::TrialRequest rq;
    rq.horizonTick = 600;
    rq.baselineHashes = &b.hashes;
    rq.rejoinAfterTick = 166;                                           // last changed tick 165, +1
    rq.rejoinTicks = 10;
    auto t = run(r.sim, moved, rq, 2);
    CHECK(t.end == F::Termination::Rejoined && t.rejoinStart == 185);   // y = min(tick - lastPress, 20): equal from 185 (165 + 20)
    CHECK_EQ(t.ticksSimulated, 194);                                    // it stopped after 10 equal ticks, long before the horizon
    // a trial that does not come back never reports a rejoin
    auto late = macro({{170, 1}, {180, 0}});
    rq.rejoinAfterTick = 171;
    auto d = run(r.sim, late, rq, 3);
    CHECK(d.end == F::Termination::Died || d.end == F::Termination::Rejoined);   // 170 is inside [161, 170]: it passes, so it rejoins
    CHECK(d.end == F::Termination::Rejoined);
    // 171 is too late (the obstacle at tick 230 needs a press in [161, 170]). But the fake obstacle depends on `lastPress`, which the state hash does NOT
    // cover once the y trace has worn off (tick 191): the SCREENING run rejoins the baseline and calls it a pass. This is the narrow-hash weakness (audit P2)
    // made concrete, and the reason the edges of a window are confirmed by a run to the END of the level, which does not trust the hash:
    auto bad = macro({{171, 1}, {180, 0}});
    auto e = run(r.sim, bad, rq, 4);
    CHECK(e.end == F::Termination::Rejoined);
    F::TrialRequest toEnd; toEnd.toCompletion = true;
    auto f = run(r.sim, bad, toEnd, 5);
    CHECK(f.end == F::Termination::Died && f.deathTick == 230);
}
static void testPhysicsHashIsNotTheHeldFlag() {
    Rig r;
    r.sim.environment();
    r.game.resetLevelFromStart();
    uint64_t sHeld0 = G::stateHash(&r.game), pHeld0 = G::physicsHash(&r.game);
    r.game.p1.m_holdingButtons[1] = true;                               // only the held flag changes
    CHECK(G::stateHash(&r.game) != sHeld0);
    CHECK_EQ(G::physicsHash(&r.game), pHeld0);
    r.game.p1.setPositionY(r.game.p1.getPositionY() + 1.f);             // anything physical changes both
    CHECK(G::physicsHash(&r.game) != pHeld0);
}
static void testPhysicsWindow() {
    Rig r;
    r.sim.environment();
    auto in = macro({{5, 1}, {9, 0}});
    F::TrialRequest rq; rq.horizonTick = 100; rq.physFrom = 10; rq.physTo = 14;
    auto a = run(r.sim, in, rq, 1);
    CHECK(a.physFrom == 10 && a.physHashes.size() == 5);
    F::TrialRequest none; none.horizonTick = 100;
    auto b = run(r.sim, in, none, 2);
    CHECK(b.physFrom == -1 && b.physHashes.empty());
    F::TrialRequest wide; wide.horizonTick = 12; wide.physFrom = 10; wide.physTo = 14;   // the run ends inside the window: only what was reached
    auto c = run(r.sim, in, wide, 3);
    CHECK(c.physHashes.size() == 3);
}
static void testRouteEvents() {
    Rig r;
    r.game.shipAtTick = 40; r.game.flipAtTick = 60;
    r.sim.environment();
    auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
    CHECK_EQ(rep.route.size(), size_t(3));
    CHECK(rep.route.size() >= 1 && rep.route[0].kind == F::RouteKind::Mode && rep.route[0].value == 0 && rep.route[0].tick == -1 && rep.route[0].player == 0);   // the starting mode comes first: a cube
    CHECK(rep.route.size() >= 2 && rep.route[1].kind == F::RouteKind::Mode && rep.route[1].value == 1 && rep.route[1].tick == 39 && rep.route[1].player == 0);   // tick 39's step makes the ship
    CHECK(rep.route.size() >= 3 && rep.route[2].kind == F::RouteKind::Gravity && rep.route[2].value == 1 && rep.route[2].tick == 59);
    // the mode of an input is what the route says: before tick 40 a cube, after it a ship (an input at tick 39 is applied BEFORE that step: still a cube)
    {
        const auto in = macro({{5, 1}, {9, 0}, {39, 1}, {45, 0}});
        const auto modes = F::modesOfInputs(in, rep.route);
        CHECK_EQ(modes.size(), size_t(4));
        CHECK(modes[0] == 0 && modes[1] == 0 && modes[2] == 0 && modes[3] == 1);
        CHECK(F::isTapMode(modes[2]) && !F::isTapMode(modes[3]));
    }
    auto again = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 2);
    CHECK(F::routeHash(rep.route) == F::routeHash(again.route));          // the same run gives the same signature
}
static void testASecondPlayerThatAppearsGetsItsModeInTheRoute() {
    Rig r;
    r.game.dualAtTick = 30;
    r.sim.environment();
    auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
    int p2modes = 0, duals = 0, p1modes = 0;
    for (const auto& e : rep.route) {
        if (e.kind == F::RouteKind::Mode && e.player == 1) { p2modes++; CHECK(e.value == 3 && e.tick == 29); }          // player 2 appears as a ball in the step of tick 29
        if (e.kind == F::RouteKind::Mode && e.player == 0) p1modes++;
        if (e.kind == F::RouteKind::Dual) { duals++; CHECK(e.value == 1 && e.tick == 29); }
    }
    CHECK_EQ(p2modes, 1); CHECK_EQ(duals, 1); CHECK_EQ(p1modes, 1);                                                    // player 1 only has its starting mode
    // an input of player 2 is judged by the mode the route gives it: unknown before it appeared, a ball after
    std::vector<F::InputEvent> in = {F::InputEvent{10, 1, F::Edge::Press, 0}, F::InputEvent{29, 1, F::Edge::Release, 1}, F::InputEvent{30, 1, F::Edge::Press, 2}, F::InputEvent{40, 0, F::Edge::Press, 3}};
    const auto modes = F::modesOfInputs(in, rep.route);
    CHECK_EQ(modes.size(), size_t(4));
    CHECK(modes[0] == F::kModeUnknown && modes[1] == F::kModeUnknown && modes[2] == 3 && modes[3] == 0);
    CHECK(!F::isTapMode(modes[0]) && F::isTapMode(modes[2]) && F::isTapMode(modes[3]));
    // a second run starts alone again (a restart ends dual mode) and gives the same route
    auto again = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 2);
    CHECK(F::routeHash(rep.route) == F::routeHash(again.route));
}
static void testSlicingGivesTheSameReport() {
    Rig r;
    r.game.shipAtTick = 40;
    r.game.obstacles = {{230, 161, 170}};
    r.sim.environment();
    auto in = macro({{165, 1}, {180, 0}});
    auto whole = run(r.sim, in, full(), 1);
    r.sim.setSliceTicks(20);
    F::TrialRequest rq = full(); rq.id = 2; rq.inputs = &in;
    int calls = 0; F::TrialReport sliced;
    for (; calls < 100000; calls++) { sliced = r.sim.runTrial(rq); if (!sliced.pending) break; }
    CHECK(calls > 10);                                                   // it really answered `pending` many times
    CHECK(sliced.end == whole.end && sliced.endTick == whole.endTick && sliced.hashes == whole.hashes && sliced.physHashes == whole.physHashes &&
          F::routeHash(sliced.route) == F::routeHash(whole.route));
    CHECK_EQ(r.game.buttonLog.size(), size_t(4));                       // 2 runs x 2 inputs: slicing did not apply anything twice
}
static void testAnAbandonedRunLeavesNothingBehind() {
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    r.sim.environment();
    auto in = macro({{165, 1}, {180, 0}});
    auto clean = run(r.sim, in, full(), 1);
    r.sim.setSliceTicks(20);
    F::TrialRequest rq = full(); rq.id = 2; rq.inputs = &in;
    CHECK(r.sim.runTrial(rq).pending);                                   // a run is under way ...
    auto other = macro({{100, 1}, {110, 0}});
    rq.id = 3; rq.inputs = &other;                                       // ... and is abandoned for another request
    r.sim.setSliceTicks(0);
    auto died = run(r.sim, other, full(), 3);
    CHECK(died.end == F::Termination::Died);
    auto again = run(r.sim, in, full(), 4);
    CHECK(again.end == F::Termination::LevelEnd && again.hashes == clean.hashes);   // as if the abandoned run had never happened
}
static void testAnInexactStepIsInvalidAndSaysWhy() {
    Rig r;
    r.sim.environment();
    r.game.clockChangeTick = 30;                                         // from tick 30 on the game takes steps of 2/240 s
    auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
    CHECK(rep.end == F::Termination::Invalid && rep.invalidTick >= 29 && rep.invalidWhy.find("240 TPS") != std::string::npos);
    CHECK(!r.sim.lastFullRun().died);
}
// v0.4.9: the display-frame mode. A ship portal takes effect at the first step AFTER the game's per-update() bookkeeping has seen the player past it: one step later with one step per
// update() call, up to a whole frame later in frames of 4 (the real game at 60 FPS). The silent replay must show both, and must say which one it used.
static void useUpdateStepping(Rig& r) {
    r.sim.environment();
    auto& S = G::State::get();
    S.stepMode = G::StepMode::Update;                       // the fake game steps through update() and moves the clock itself; the display-frame mode needs exactly that
    S.stepOwnClock = true;
    r.game.updateCalls = 0;                                 // (the start-up probe stepped the game too)
}
static std::vector<int> shipTicks(F::TrialReport const& rep) {
    std::vector<int> v;
    for (auto const& e : rep.route) if (e.kind == F::RouteKind::Mode && e.value == 1 && e.tick >= 0) v.push_back(e.tick);
    return v;
}
static void testDisplayFrameSteppingSeesThePerFrameBookkeepingOfTheRealGame() {
    auto& S = G::State::get();
    auto in = macro({{5, 1}, {9, 0}});
    int singleShip = -1, framedShip = -1;
    {   // one step per update() call (what 0.4.8 always did)
        Rig r; r.game.framePortalX = 100.f;
        useUpdateStepping(r);
        S.frameShape.clear(); S.frameDefault = 1; r.sim.useFrameShape(false);
        CHECK(!r.sim.framed());
        auto rep = run(r.sim, in, full(), 1);
        CHECK(rep.end == F::Termination::LevelEnd && rep.endTick == 999);
        auto ships = shipTicks(rep);
        CHECK_EQ(ships.size(), size_t(1));
        if (!ships.empty()) singleShip = ships[0];
        CHECK_EQ(r.game.updateCalls, 1000);
    }
    {   // frames of 3, then 4 (the real playback's shape)
        Rig r; r.game.framePortalX = 100.f;
        useUpdateStepping(r);
        S.frameShape.assign(2, 3); S.frameShape[1] = 4; S.frameShape.insert(S.frameShape.end(), 300, 4); S.frameDefault = 4;
        CHECK(r.sim.canFrame());
        r.sim.useFrameShape(true);
        CHECK(r.sim.framed());
        auto rep = run(r.sim, in, full(), 1);
        // the game tests the end after the LAST step of a frame: the player is at the portal after tick 999, the frame [999, 1002] ends at tick 1002
        CHECK(rep.end == F::Termination::LevelEnd && rep.endVia == "end portal" && rep.endTick == 1002);
        CHECK_EQ(rep.samples.size(), size_t(1003));
        CHECK_EQ(rep.hashes.size(), size_t(1003));
        CHECK_EQ(rep.physHashes.size(), size_t(1003));
        for (int t : {0, 1, 5, 6, 100, 999}) CHECK_EQ(rep.samples[size_t(t)].x1, float(t));          // the state at the START of tick t, as in the single-step run
        CHECK_EQ(rep.samples[5].y1, 20.f);                                                          // before the inputs of tick 5
        CHECK_EQ(rep.samples[6].y1, 1.f);
        CHECK(r.game.buttonLog.size() == 2 && r.game.buttonLog[0] == std::make_pair(5, true) && r.game.buttonLog[1] == std::make_pair(9, false));   // the inputs came from inside the loop, once each
        auto ships = shipTicks(rep);
        CHECK_EQ(ships.size(), size_t(1));
        if (!ships.empty()) framedShip = ships[0];
        CHECK_EQ(r.game.updateCalls, 251);                                                          // one frame of 3 ticks and 250 of 4: ticks 0 to 1002, far fewer calls than ticks
        CHECK(r.sim.lastFullRun().setup.find("display-frame stepping: 4 ticks per update() call") != std::string::npos);
        CHECK(!S.feed.on);                                                                          // the feed is switched off when the run is over
    }
    // the portal at x = 100: one step after the player reached it with one step per update() call; at the next frame start in frames (frames start at ticks 3, 7, ..., 99, 103: tick 103)
    CHECK_EQ(singleShip, 100);
    CHECK_EQ(framedShip, 103);
    CHECK(framedShip > singleShip);                                                                 // the same level, two frame structures, two different runs: the gate has to tell them apart
    S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
}
static void testDisplayFrameSteppingKeepsDeathsInputsAndSlicing() {
    auto& S = G::State::get();
    S.frameShape.assign(2, 3); S.frameShape[1] = 4; S.frameShape.insert(S.frameShape.end(), 300, 4); S.frameDefault = 4;
    auto in = macro({{165, 1}, {180, 0}});
    for (int slice : {0, 20}) {                                                                     // the run may be cut into slices: the report must not change
        Rig r; r.game.obstacles = {{230, 161, 170}};
        useUpdateStepping(r);
        r.sim.useFrameShape(true);
        r.sim.setSliceTicks(slice);
        auto pass = run(r.sim, in, full(), 1);
        CHECK(pass.end == F::Termination::LevelEnd);
        auto early = run(r.sim, macro({{150, 1}, {180, 0}}), full(), 2);                            // pressed too early: dies at the obstacle, in tick 230
        CHECK(early.end == F::Termination::Died && early.deathTick == 230);
        CHECK_EQ(early.samples.size(), size_t(231));                                                // the ticks up to the death, and none after it
        // not a single tick after the death is read although the frame went on
        CHECK(!G::State::get().feed.on);
    }
    S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
}
static void testDisplayFrameSteppingIsOnlyUsedWhereItCanBe() {
    auto& S = G::State::get();
    Rig r;
    r.sim.environment();
    S.stepMode = G::StepMode::Update; S.stepOwnClock = true;
    S.frameShape.clear();
    r.sim.useFrameShape(true);
    CHECK(!r.sim.canFrame() && !r.sim.framed());                                                    // no shape: nothing to copy
    S.frameShape.assign(10, 4); S.frameDefault = 4;
    S.stepMode = G::StepMode::Direct;
    CHECK(!r.sim.canFrame());                                                                       // processCommands() stepping has no frames
    S.stepMode = G::StepMode::Update; S.stepOwnClock = false;
    CHECK(!r.sim.canFrame());                                                                       // a game whose update() does not move the level clock cannot be read tick by tick
    S.stepOwnClock = true;
    CHECK(r.sim.canFrame() && r.sim.framed());
    r.sim.useFrameShape(false);
    CHECK(!r.sim.framed() && !S.frameMode);
    S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
}
static void testEngineBaselineInDisplayFramesGivesTheSameWindowsOnAFrameIndependentGame() {
    auto& S = G::State::get();
    S.frameShape.assign(2, 3); S.frameShape[1] = 4; S.frameShape.insert(S.frameShape.end(), 300, 4); S.frameDefault = 4;
    auto in = macro({{165, 1}, {180, 0}});
    F::WindowRecord single, framed;
    for (int pass = 0; pass < 2; pass++) {
        Rig r; r.game.obstacles = {{230, 161, 170}};
        useUpdateStepping(r);
        r.sim.useFrameShape(pass == 1);
        F::EngineOptions o; o.canaryEvery = 25;
        F::ResultHeader h; h.macroHash = 5;
        F::Engine e(r.sim, in, o, h);
        e.run();
        auto const& res = e.result();
        CHECK(res.complete && e.baseline() != nullptr && e.baseline()->endTick == (pass == 1 ? 1002 : 999));   // in frames the end is seen at the end of the frame
        CHECK_EQ(res.records.size(), size_t(2));
        CHECK(!res.records.empty() && (res.records[0].effective == F::IntervalSet::fromPieces({{-4, 5}})));   // the toy game does not care how the steps are grouped: the window is the same
        CHECK((res.header.setup.find("display-frame stepping") != std::string::npos) == (pass == 1));
        if (!res.records.empty()) (pass == 0 ? single : framed) = res.records[0];
    }
    CHECK(single.effective == framed.effective);
    S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
}
// v0.4.9: the analysis job. The real playback ran in frames of 4; one update() call per tick gives another run (the portal comes 3 ticks early); the job notices that the baseline does not
// equal the real playback, tries it again in the display frames of the real playback, and then the baseline equals it. With the setting off it refuses, as 0.4.8 did.
static std::filesystem::path scratchDir(char const* name);
static GdfwrFile jobFile(int endTick) {
    GdfwrFile f;
    f.header.rec = RecStatus::Completed; f.header.verify = VerifyStatus::Verified; f.header.modVersion = "test";
    f.level.levelId = 4242; f.level.name = "Fake"; f.level.dataHash = 777; f.level.endTick = endTick;
    Segment sg; sg.id = 0; sg.endTick = endTick; sg.endReason = EndReason::Completion;
    f.macro.segments.push_back(sg);
    for (auto a : std::vector<std::array<int, 3>>{{5, 0, 1}, {9, 0, 0}}) {
        Event e; e.seq = uint32_t(f.macro.events.size()); e.tick = e.editedTick = a[0]; e.player = uint8_t(a[1]);
        e.type = a[2] ? EventType::Press : EventType::Release; e.source = "keyboard";
        f.macro.events.push_back(e);
    }
    f.macro.finalRun.exists = true;
    f.macro.finalRun.spans.push_back({0, 0, endTick});
    f.macro.macroHash = computeMacroHash(f.macro);
    return f;
}
static void testTheJobTriesDisplayFramesWhenOneStepPerCallDoesNotEqualTheRealPlayback() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_frames_job_test");
    geode::Mod::stubStrings()["silent-step-mode"] = "update";
    geode::Mod::stubBools()["probe-enabled"] = false;
    const auto file = jobFile(1100);
    // the "real playback": the fake game run in frames of 3, then 4, recorded the way the hook records a real one (one call per tick, isLastTick on the last call of a frame)
    std::vector<uint8_t> shape(1, 3); shape.insert(shape.end(), 300, 4);
    RealTrace real;
    {
        Rig r; r.game.framePortalX = 100.f;
        useUpdateStepping(r);
        S.frameShape = shape; S.frameDefault = 4;
        r.sim.useFrameShape(true);
        auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
        CHECK(rep.end == F::Termination::LevelEnd);
        real.begin(file.macro.macroHash, file.level.levelId, file.level.name, 2);
        size_t g = 0; int left = shape[0];
        for (int t = 0; t <= rep.endTick; t++) {
            const bool last = --left == 0;
            int idx = real.beginCall(t, double(t), 1.f / 240.f, 1.f, last ? TraceFlag::LastTick : uint8_t(0), rep.samples[size_t(t)]);
            real.endCall(idx, double(t));
            if (last && g + 1 < shape.size()) left = shape[++g];
        }
        real.finish(TraceEnd::Completed);
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    }
    // the same level and macro, analysed by the job: 0.4.8's way (setting off) refuses, the default (auto) tries the frames and measures
    for (std::string mode : {"off", "auto", "always"}) {
        geode::Mod::stubStrings()["silent-frame-shape"] = mode;
        FakeGame game; game.framePortalX = 100.f;
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        S.trace = real;
        G::FwSettings st = G::readFwSettings();
        CHECK(st.frameShape == mode);
        st.minSliceMs = 1000.0;
        {
            G::FwAnalysisJob job(&game, file, st);
            for (int i = 0; i < 100000 && !job.pump(1000.0); i++) {}
            CHECK(job.finished());
            if (mode == "off") {
                CHECK(job.nothingMeasured() && job.code() != "x");
                CHECK(job.message().find("silent replay") != std::string::npos);
                CHECK(job.message().find("tried in two ways") == std::string::npos);
            } else {
                CHECK(!job.nothingMeasured());
                bool proof = false, framesLine = false;
                for (auto const& l : job.proofLines()) { if (l.find("equal to the real playback") != std::string::npos || l.find("equal the real playback") != std::string::npos) proof = true; if (l.find("display frames of the real playback") != std::string::npos) framesLine = true; }
                CHECK(proof);
                CHECK(framesLine == (mode == "auto"));                                              // only the retry says it was needed
                CHECK(job.fileRef().fw && job.fileRef().fw->header.setup.find("display-frame stepping") != std::string::npos);
            }
        }
        S.sim.end();
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    }
    // no real playback of this macro: nothing to copy, nothing is tried
    {
        geode::Mod::stubStrings()["silent-frame-shape"] = "auto";
        FakeGame game; game.framePortalX = 100.f;
        S.sim.begin(); S.stepMode = G::StepMode::Direct;
        S.trace = RealTrace{};
        G::FwSettings st = G::readFwSettings();
        G::FwAnalysisJob job(&game, file, st);
        CHECK(S.frameShape.empty());
        S.sim.end();
    }
    geode::Mod::stubStrings()["silent-step-mode"] = "auto";
    geode::Mod::stubStrings()["silent-frame-shape"] = "";
    geode::Mod::stubBools()["probe-enabled"] = true;
    S.trace = RealTrace{};
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}
static void testEngineMeasuresAWindowThroughTheRealAdapter() {
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    auto in = macro({{165, 1}, {180, 0}});
    r.sim.environment();                                                 // the start-up probe restarts the level a few times; measured apart from the trials
    const long probeResets = r.game.resets;
    F::EngineOptions o;
    o.canaryEvery = 25;
    F::ResultHeader h; h.macroHash = 5;
    F::Engine e(r.sim, in, o, h);
    e.run();
    auto const& res = e.result();
    CHECK(res.complete && e.baseline() != nullptr && e.baseline()->replays == 2 && e.baseline()->endTick == 999);
    CHECK(res.header.stepMode.size() > 0 && res.header.setup.size() > 0 && res.header.levelEndVia == "end portal");
    CHECK_EQ(res.records.size(), size_t(2));
    auto const& press = res.records[0];
    // the press survives iff it lands in [161, 170]: offsets [-4, +5] around tick 165
    CHECK((press.effective == F::IntervalSet::fromPieces({{-4, 5}})));
    CHECK(press.status == F::Status::Exact && press.rawBasis == F::RawBasis::Counterfactual && press.raw == press.effective);
    CHECK_EQ(press.headlineTicks(), 10);
    CHECK(res.records[1].edge == F::Edge::Release && res.records[1].status == F::Status::AtLeast);   // nothing the release can do matters
    CHECK(res.header.canaries >= 1);
    // every trial the engine counted restarted the level exactly once: nothing ran that the record does not account for
    CHECK_EQ(r.game.resets - probeResets, long(e.trials()));
    CHECK_EQ(res.records[0].screenFalsePasses, 0u);                      // with 60 equal ticks required, the hash-blind rejoin cannot complete before the obstacle kills the run
}
static void testConfirmationProtectsAgainstAHashThatMissesState() {
    // The same measurement, but screening believes a rejoin after only 10 equal ticks. The hash does not cover `lastPress`, so every press that is too
    // late "rejoins" and passes screening; only the runs to the END of the level know better. The window must still be exactly right.
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    auto in = macro({{165, 1}, {180, 0}});
    F::EngineOptions o;
    o.canaryEvery = 0;
    o.search.rejoinTicks = 10;
    F::Engine e(r.sim, in, o, F::ResultHeader{});
    e.run();
    auto const& press = e.result().records[0];
    CHECK((press.effective == F::IntervalSet::fromPieces({{-4, 5}})) && press.status == F::Status::Exact);
    CHECK(press.screenFalsePasses >= 1);                                 // screening WAS fooled ...
    CHECK(press.toCompletion);                                           // ... and the runs to the end of the level caught it
    bool demoted = false;
    for (auto const& m : press.samples) if (m.flags & F::SampleFlag::ScreenFalsePass) demoted = true;
    CHECK(demoted);
}


// ---- v0.4.7: the unchanged prefix, the clock poll and the repeats option ---------------------------------------------------------------------------------------------------
// What these prove: a run that is told its prefix is the baseline's (TrialRequest::prefixSafeUntilTick) reports EXACTLY what the same run reports without the hint (end, ticks,
// hashes, route with its ticks, final hash, cost); the engine's measurement is the same with and without the hints; and the options that cut work say so in the result.
// What they cannot prove: that the real game is as deterministic as the fake one (that is what the baseline replays and the canaries are for).
static bool sameRoute(F::Route const& a, F::Route const& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (!a[i].sameAs(b[i]) || a[i].tick != b[i].tick) return false;
    return true;
}
static bool sameReport(F::TrialReport const& a, F::TrialReport const& b) {
    return a.pending == b.pending && a.end == b.end && a.endTick == b.endTick && a.deathTick == b.deathTick && a.diedMask == b.diedMask && a.rejoinStart == b.rejoinStart &&
           a.finalHash == b.finalHash && a.ticksSimulated == b.ticksSimulated && a.hashes == b.hashes && a.physHashes == b.physHashes && a.physFrom == b.physFrom &&
           a.samples.size() == b.samples.size() && sameRoute(a.route, b.route) && a.endVia == b.endVia;
}
static void prepareHintLevel(FakeGame& g) {
    g.shipAtTick = 40;           // a route event inside every prefix
    g.flipAtTick = 200;          // a route event after the first click, before the second
    g.obstacles = {{230, 161, 170}, {330, 291, 300}};
}
static void testAnUnchangedPrefixGivesTheSameReportWithOrWithoutTheHint() {
    Rig r;
    prepareHintLevel(r.game);
    r.sim.environment();
    const auto base = macro({{165, 1}, {180, 0}, {300, 1}, {310, 0}});
    const auto baseRep = run(r.sim, base, full(), 1);
    CHECK(baseRep.end == F::Termination::LevelEnd && baseRep.route.size() == 3);   // start mode, ship at 40, gravity at 200
    uint64_t id = 10;
    int compared = 0;
    for (size_t index : {size_t(0), size_t(1), size_t(2), size_t(3)}) {
        std::vector<int> taus = {-7, -1, 1, 3, 9};
        if (index == 2) taus.insert(taus.end(), {-102, -101, -100});       // the first changed tick becomes 198, 199, 200: right at the route event of tick 199
        for (int tau : taus) {
            auto in = base;
            in[index].tick += tau;
            std::stable_sort(in.begin(), in.end(), [](F::InputEvent const& a, F::InputEvent const& b) { return a.tick < b.tick; });
            const int first = std::min(base[index].tick, in[index].tick);
            for (int variant = 0; variant < 3; variant++) {
                F::TrialRequest plain;                                        // 0: a screening run with an early stop, 1: a run to the end with the full trace, 2: the same in time slices
                if (variant == 0) { plain.horizonTick = in[index].tick + 480; plain.rejoinAfterTick = std::max(base[index].tick, in[index].tick) + 1; plain.rejoinTicks = 60; plain.baselineHashes = &baseRep.hashes; }
                else plain = full();
                F::TrialRequest hinted = plain;
                hinted.prefixSafeUntilTick = first;
                hinted.prefixRoute = &baseRep.route;
                if (variant == 2) r.sim.setSliceTicks(37);
                const auto a = run(r.sim, in, plain, id++);
                const auto b = run(r.sim, in, hinted, id++);
                r.sim.setSliceTicks(0);
                CHECK(sameReport(a, b));
                compared++;
            }
        }
    }
    CHECK_EQ(compared, 69);
    // a hint that reaches past the end of a run that dies inside it must not invent route events of ticks that were never run
    {
        r.game.obstacles = {{100, 1, 2}};                                       // the player dies at tick 100 whatever it does
        auto in = base;
        F::TrialRequest plain = full(), hinted = full();
        hinted.prefixSafeUntilTick = 300; hinted.prefixRoute = &baseRep.route;   // a (wrong) hint: the run does not even reach the prefix
        const auto a = run(r.sim, in, plain, id++);
        const auto b = run(r.sim, in, hinted, id++);
        CHECK(a.end == F::Termination::Died && b.end == F::Termination::Died && sameRoute(a.route, b.route) && a.deathTick == 100);
    }
}
struct HintRecorder final : F::ISimulator {
    F::ISimulator& inner;
    bool strip = false;
    int randomTriggers = -1;
    int runs = 0, hinted = 0, maxHint = 0, tooLate = 0;
    std::vector<F::InputEvent> baseInputs;      // when set: a hint later than the first tick at which a request differs from these is counted in `tooLate`
    uint64_t lastId = ~uint64_t(0);
    explicit HintRecorder(F::ISimulator& s) : inner(s) {}
    F::EnvironmentInfo environment() override { auto e = inner.environment(); if (randomTriggers >= 0) e.randomTriggers = randomTriggers; return e; }
    F::TrialReport runTrial(F::TrialRequest const& rq) override {
        F::TrialRequest q = rq;
        if (rq.id != lastId) { lastId = rq.id; runs++; if (!strip && rq.prefixSafeUntilTick > 0) {
                hinted++; maxHint = std::max(maxHint, rq.prefixSafeUntilTick);
                if (!baseInputs.empty() && rq.inputs) {
                    auto const& a = baseInputs; auto const& b = *rq.inputs;
                    size_t i = 0;
                    while (i < a.size() && i < b.size() && a[i] == b[i]) i++;
                    int first = INT_MAX;
                    if (i < a.size()) first = std::min(first, a[i].tick);
                    if (i < b.size()) first = std::min(first, b[i].tick);
                    if (rq.prefixSafeUntilTick > first) tooLate++;
                }
            } }
        if (strip) { q.prefixSafeUntilTick = 0; q.prefixRoute = nullptr; }
        return inner.runTrial(q);
    }
};
static void testTheEngineMeasuresTheSameWithAndWithoutPrefixHints() {
    int tooLate = 0;
    auto measure = [&tooLate](bool strip, int* hinted, int* runs, int* maxHint, uint64_t* ticks) {
        Rig r;
        prepareHintLevel(r.game);
        r.sim.environment();
        HintRecorder rec(r.sim);
        rec.strip = strip;
        rec.baseInputs = macro({{165, 1}, {180, 0}, {300, 1}, {310, 0}});
        F::EngineOptions o;
        o.canaryEvery = 30;
        F::Engine e(rec, macro({{165, 1}, {180, 0}, {300, 1}, {310, 0}}), o, F::ResultHeader{});
        e.run();
        tooLate += rec.tooLate;
        *hinted = rec.hinted; *runs = rec.runs; *maxHint = rec.maxHint; *ticks = e.result().header.ticksSimulated;
        return e.result();
    };
    int h1, n1, m1, h2, n2, m2; uint64_t t1, t2;
    const auto with = measure(false, &h1, &n1, &m1, &t1);
    const auto without = measure(true, &h2, &n2, &m2, &t2);
    CHECK(with.complete && without.complete && with.records.size() == without.records.size() && with.records.size() == 4);
    for (size_t i = 0; i < with.records.size() && i < without.records.size(); i++) {
        auto const &a = with.records[i], &b = without.records[i];
        CHECK(a.status == b.status && a.effective == b.effective && a.raw == b.raw && a.trials == b.trials && a.samples.size() == b.samples.size() && a.note == b.note &&
              a.screenFalsePasses == b.screenFalsePasses && a.limitEarly == b.limitEarly && a.limitLate == b.limitLate);
    }
    CHECK((with.records[0].effective == F::IntervalSet::fromPieces({{-4, 5}})));
    CHECK((with.records[2].effective == F::IntervalSet::fromPieces({{-9, 0}})));
    CHECK_EQ(n1, n2);                                                     // the same runs ...
    CHECK_EQ(t1, t2);                                                     // ... at the same cost in ticks (the prefix is still stepped: this is not a snapshot tier)
    CHECK(h1 > 0 && h1 < n1);                                             // the baseline replays, the dead-click probe and the canaries carry no hint ...
    CHECK(m1 > 0 && m1 <= 999);                                           // ... every hint is inside the run
    CHECK_EQ(h2, 0);                                                      // stripped: none arrived
    CHECK_EQ(tooLate, 0);                                                 // no hint ever named a tick later than the first one at which the request differs from the baseline
}
static void testTheClockIsReadEvery64TicksAndEveryCallMovesTheRunOn() {
    Rig r;
    r.sim.environment();
    const auto in = macro({{165, 1}, {180, 0}});
    F::TrialRequest rq = full(); rq.id = 77; rq.inputs = &in;
    r.sim.setSliceDeadline(1.0);                                          // a deadline long past: the first poll ends the slice
    const auto p = r.sim.runTrial(rq);                                    // the run starts from the level start: the game's clock is the number of ticks this call ran
    CHECK(p.pending);
    CHECK_EQ(r.game.tick, 63);
    r.sim.setSliceDeadline(0.0);
    F::TrialReport fin;
    for (int i = 0; i < 100 && (fin = r.sim.runTrial(rq), fin.pending); i++) {}
    CHECK(!fin.pending && fin.end == F::Termination::LevelEnd && fin.endTick == 999);
}
static void testRepeatsAreOnlyDroppedWhenTheOptionIsOnAndTheLevelHasNoRandomTrigger() {
    auto measure = [](bool onlyRandom, int randomTriggers, uint32_t* trials, int* optRepeats) {
        Rig r;
        r.game.obstacles = {{230, 161, 170}};
        r.sim.environment();
        HintRecorder rec(r.sim);
        rec.randomTriggers = randomTriggers;
        F::EngineOptions o;
        o.canaryEvery = 0;
        o.search.repeats = 1;
        o.repeatsOnlyWithRandom = onlyRandom;
        F::Engine e(rec, macro({{165, 1}, {180, 0}}), o, F::ResultHeader{});
        e.run();
        *trials = e.result().records[0].trials;
        *optRepeats = e.result().header.options.repeats;
        return e.result().records[0].effective;
    };
    uint32_t tOff, tOn, tRandom, tNever; int rOff, rOn, rRandom, rNever;
    const auto wOff = measure(false, 0, &tOff, &rOff);
    const auto wOn = measure(true, 0, &tOn, &rOn);
    const auto wRandom = measure(true, 3, &tRandom, &rRandom);
    CHECK(wOff == wOn && wOff == wRandom && wOff == F::IntervalSet::fromPieces({{-4, 5}}));   // the window is the same
    CHECK_EQ(rOff, 1); CHECK_EQ(rOn, 0); CHECK_EQ(rRandom, 1);            // the result says what was used
    CHECK(tOn < tOff);                                                    // fewer runs without repeats ...
    CHECK_EQ(tRandom, tOff);                                              // ... but a level with random triggers keeps them
    (void)tNever; (void)rNever;
}

// ---- v0.4.4: the probe (game side) against the fake game ------------------------------------------------------------------------------------------------------------------
// What these tests prove: the text of a dump has what it must have and leaves out what it must leave out; the real-playback recorder keeps its window and the
// ticks before a death; the probe runs every set-up, compares with the real death with the core's rules, adopts the right one, saves it, puts everything back,
// and writes the file. What they cannot prove: that the game's members mean what their names say (the dump shows them; nothing decides on them).
static std::string slurp(std::filesystem::path const& p) { std::ifstream f(p, std::ios::binary); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }
static bool has(std::string const& t, char const* x) { return t.find(x) != std::string::npos; }

static void testProbeDumpHasTheCollisionMachineryAndLeavesOutTheRest() {
    Rig r;
    r.sim.environment();
    FakeGame& g = r.game;
    g.resetLevelFromStart();
    GameObject* spike = g.addObject(8, 30.f, 22.f, GameObjectType::Hazard);         // near, a hazard
    GameObject* block = g.addObject(1, 20.f, 22.f, GameObjectType::Solid);          // near, a solid
    g.addObject(99, 25.f, 22.f, GameObjectType::Decoration);                         // near, decoration: left out
    g.addObject(8, 500.f, 22.f, GameObjectType::Hazard);                             // far: left out
    g.addObject(8, 30.f, 400.f, GameObjectType::Hazard);                             // far above: left out
    g.m_hazardCollisionObjects = {spike}; g.m_hazardCollisionObjectsCount = 1;
    g.m_activeObjects = {spike, block}; g.m_activeObjectsCount = 2;
    g.m_solidCollisionObjects = {block, spike, spike}; g.m_solidCollisionObjectsCount = 1;   // only the first <count> entries are valid
    auto* cell = new std::vector<GameObject*>{spike};                                // the section grid: the spike is in cell (2,1)
    g.m_sections.resize(3);
    g.m_sections[2] = new std::vector<std::vector<GameObject*>*>{nullptr, cell};
    g.m_sectionSizes.resize(3);
    g.m_sectionSizes[2] = new std::vector<int>{0, 1};
    g.m_ignoreDamage = true; g.m_resetActiveObjects = true; g.m_leftSectionIndex = 4;
    g.m_damageVerified = true;
    std::string d;
    G::probeDumpTick(&g, 7, "TEST", false, true, d);
    CHECK(d.rfind("T7 TEST clk=0.000 half=0 last=1 p1=(0.0000,20.0000)", 0) == 0);
    CHECK(has(d, " ignoreDamage=1") && has(d, " resetActiveObjects=1") && has(d, " leftSectionIndex=4") && has(d, " damageVerified=1"));
    CHECK(has(d, " hz[n=1 x=30..30]") && has(d, " ac[n=2 x=20..30]") && has(d, " so[n=1 x=20..20]"));   // so: the count (1) limits the list
    CHECK(has(d, "  o id=8 ty=2 pos=(30.000,22.000) rect=(26.600,16.000,6.800,13.500)"));
    CHECK(has(d, " hz=1 ac=1 so=0 sec=(2,1) ne=none"));                                // the hazard: in the hazard list, the active list, not the solid list (beyond the count), in grid cell (2,1)
    CHECK(has(d, "  o id=1 ty=0 pos=(20.000,22.000)") && has(d, " hz=0 ac=1 so=1 sec=none ne=none"));
    CHECK(d.find("id=8 ") < d.find("id=1 "));                                          // hazards first
    CHECK(!has(d, "id=99") && !has(d, "pos=(500") && !has(d, "pos=(30.000,400"));      // decoration, far, high: left out
    CHECK(!has(d, "KILLER"));
    // the death: the object that killed is listed first, even when it is decoration or far
    std::string dd;
    GameObject* far = g.addObject(8, 700.f, 22.f, GameObjectType::Hazard);
    G::probeDumpDeath(&g, &g.p1, far, 7, "TEST", dd);
    CHECK(dd.rfind("DEATH TEST at tick 7: destroyPlayer was called with this object (listed first, KILLER); player at (0.0000, 20.0000)\n", 0) == 0);
    CHECK(has(dd, "  o id=8 KILLER ty=2 pos=(700.000,22.000)"));
    std::string d0;
    G::probeDumpDeath(&g, &g.p1, nullptr, 7, "TEST", d0);
    CHECK(has(d0, "destroyPlayer was called with no object"));
    // the members line says which members this build has (all of them in the stub)
    auto m = G::probeMembersLine();
    CHECK(has(m, "m_hazardCollisionObjects=yes") && has(m, "m_sections=yes") && has(m, "m_objectRect=yes") && has(m, "m_anticheatSpike=yes") && !has(m, "=NO"));
    CHECK(has(m, "| OBB2D: m_center=yes m_rotation=yes m_width=yes m_height=yes m_p1=yes m_p4=yes bytes_behind_CCNode=") && has(m, "| PlayerObject: m_lastActivatedPortal=yes"));   // v0.4.11
    // v0.4.11: the rotation and the vehicle of the player, the portal it touched last and its oriented box; the rotation and scale of every object, the oriented box of the ones that are
    // neither blocks nor decoration in the wide form (the focus window) only
    CHECK(has(d, " rot=0.000 mode=cube lastPortal=none obb=null"));
    CHECK(has(d, " rot=0.000 sc=(1.000,1.000)"));
    CHECK(!has(d, "obb=set"));                                                           // the narrow form: no oriented box of an object
    g.p1.m_isShip = true; g.p1.m_isUpsideDown = true; g.p1.setRotation(33.5f);
    GameObject portalOb; portalOb.m_objectID = 660; g.p1.m_lastActivatedPortal = &portalOb;
    auto* obb = new OBB2D;
    obb->m_center = {30.f, 22.f}; obb->m_rotation = 48.f; obb->m_width = 34.f; obb->m_height = 86.f;
    obb->m_p1 = {1.f, 2.f}; obb->m_p2 = {3.f, 4.f}; obb->m_p3 = {5.f, 6.f}; obb->m_p4 = {7.f, 8.f};
    spike->m_orientedBox = obb;
    spike->setRotation(48.f); spike->setScale(1.f);
    std::string w;
    G::probeDumpTick(&g, 8, "TEST", false, true, w, true);                              // the wide form
    CHECK(has(w, " rot=33.500 mode=ship^ lastPortal=660 obb=null"));
    CHECK(has(w, " rot=48.000 sc=(1.000,1.000) obb=set obb.c=(30.000,22.000) obb.rot=48.000 obb.size=(34.000,86.000) obb.p=(1.000,2.000)(3.000,4.000)(5.000,6.000)(7.000,8.000) obb.raw=["));
    std::string nw;
    G::probeDumpTick(&g, 8, "TEST", false, true, nw, false);                            // the narrow form: the rotation yes, the box no
    CHECK(has(nw, " rot=48.000 sc=(1.000,1.000)") && !has(nw, "obb=set"));
    {   // the block (a plain solid) has no oriented box in the dump, even in the wide form; the hazard before it has
        const size_t blockAt = w.find("  o id=1 ty=0");
        CHECK(blockAt != std::string::npos && w.find("obb=", blockAt) == std::string::npos);
    }
    spike->m_orientedBox = nullptr; delete obb;
    g.p1.m_isShip = false; g.p1.m_isUpsideDown = false; g.p1.setRotation(0.f); g.p1.m_lastActivatedPortal = nullptr;
    for (auto* c : g.m_sections) if (c) { for (auto* y : *c) delete y; delete c; }
    for (auto* c : g.m_sectionSizes) delete c;
}

// v0.4.11: the mods of the game and the hooks of the other ones on the classes that decide collision, physics and timing
static void testProbeModsTextListsTheModsAndTheHooksOfTheOtherOnes() {
    const std::string t = G::probeModsText();
    CHECK(has(t, "Loaded mods: 2 (2 enabled)."));
    CHECK(has(t, "\n  clirfan.gdfwr v1.0.0 (this mod)\n"));                                          // this mod: listed, its own hooks are not
    CHECK(has(t, "\n  other.mod v1.0.0\n    hook PlayerObject::collidedWithObject\n    hook GJBaseGameLayer::processCommands (hook disabled)\n"));
    CHECK(!has(t, "MenuLayer::init"));                                                            // not one of the classes that matter
    // the report of the probe carries it in its own section
    gdfwr::ProbeReportInput in;
    in.modsText = t;
    const std::string r = gdfwr::renderProbeReport(in);
    CHECK(has(r, "== Mods in this game ==\nLoaded mods: 2 (2 enabled)."));
    // many hooks: at most 25 per mod are listed, and it says so
    auto* other = geode::Mod::stubOther();
    other->stubHooks.clear();
    for (int i = 0; i < 40; i++) other->stubHooks.push_back({"PlayerObject::hook" + std::to_string(i), true});
    const std::string many = G::probeModsText();
    int n = 0;
    for (size_t p = many.find("    hook "); p != std::string::npos; p = many.find("    hook ", p + 1)) n++;
    CHECK_EQ(n, 25); CHECK(has(many, "    (more hooks are not listed)\n"));
    other->stubHooks = {{"PlayerObject::collidedWithObject", true}, {"MenuLayer::init", true}, {"GJBaseGameLayer::processCommands", false}};
}

static void testProbeRealRecorderKeepsItsWindowAndTheTicksBeforeADeath() {
    auto& S = G::State::get();
    FakeGame g;
    g.addObject(8, 30.f, 22.f, GameObjectType::Hazard);                     // an object near the player: the window lists it, the ticks outside the window do not
    S.probe.reset();
    G::probeRealTick(&g, 5, false, true);                                   // not armed: nothing
    CHECK(S.probe.text.empty() && S.probe.ring.empty());
    S.probe.armed = true; S.probe.from = 3; S.probe.to = 5;
    for (int t = 0; t < 12; t++) G::probeRealTick(&g, t, false, true);
    CHECK(!has(S.probe.text, "T2 REAL") && has(S.probe.text, "T3 REAL") && has(S.probe.text, "T5 REAL") && !has(S.probe.text, "T6 REAL"));   // the window only
    CHECK(has(S.probe.text, "  o id=8 ty=2 pos=(30.000,22.000)"));        // inside the window: with the objects near the player
    CHECK(!has(S.probe.ring.back().second, "  o id=") && has(S.probe.ring.back().second, "T11 REAL"));   // outside it: the cheap form (the ring keeps the last ticks of ANY playback)
    CHECK_EQ(S.probe.ring.size(), size_t(9));                               // ticks 3..11 (before `from` nothing is taken)
    for (int t = 12; t < 40; t++) G::probeRealTick(&g, t, t % 2 == 1, true);
    CHECK_EQ(S.probe.ring.size(), size_t(16));                              // the last 16
    CHECK(has(S.probe.ring.back().second, "T39 REAL clk=0.000 half=1 last=1"));
    G::probeRealDeath(&g, &g.p1, &g.killer);
    CHECK(S.probe.deathDone && S.probe.ring.empty());
    CHECK(has(S.probe.text, "the REAL playback DIED") && has(S.probe.text, "T24 REAL") && has(S.probe.text, "T39 REAL") && !has(S.probe.text, "T23 REAL"));
    CHECK(has(S.probe.text, "DEATH REAL at tick 0: destroyPlayer was called with this object"));
    const size_t n = S.probe.text.size();
    G::probeRealDeath(&g, &g.p1, &g.killer);                                // only the first death of a playback
    CHECK_EQ(S.probe.text.size(), n);
    G::probeRealTick(&g, 50, false, true);                                  // nothing more after the death
    CHECK_EQ(S.probe.text.size(), n);
    G::probeRealDisarm();
    CHECK(!S.probe.armed && S.probe.text.size() == n);                      // the text stays
    S.probe.reset();
    // arming: needs a document, obeys the setting "probe-enabled", and takes its window from the first input of the macro that is played
    S.file.reset();
    S.replay.events.clear();
    G::probeRealArm();
    CHECK(!S.probe.armed);                                                  // no document
    GdfwrFile doc;
    doc.level.levelId = 77;
    S.file = doc;
    geode::Mod::stubBools()["probe-enabled"] = false;
    G::probeRealArm();
    CHECK(!S.probe.armed && S.probe.text.empty());                          // the setting is off: nothing is recorded
    geode::Mod::stubBools()["probe-enabled"] = true;
    gdfwr::Event ev;
    ev.editedTick = 100;
    S.replay.events = {ev};
    G::probeRealArm();
    CHECK(S.probe.armed && S.probe.firstInput == 100 && S.probe.from == 96 && S.probe.to == 145 && S.probe.levelId == 77);
    CHECK(has(S.probe.text, "first input at tick 100, window of ticks 96 to 145"));
    S.probe.adopted = 6;
    G::probeRealArm();                                                      // re-arming starts the text again, but the adopted silent set-up is not about this playback
    CHECK(S.probe.armed && S.probe.adopted == 6 && S.probe.deathDone == false);
    S.probe.adopted = 0;
    S.probe.reset();
    S.replay.events.clear();
    S.file.reset();
}

static GdfwrFile probeFile() { GdfwrFile f; f.level.name = "Fake"; f.level.levelId = 0; return f; }
static void realDied(GdfwrFile const& f, int tick, int id, float x, float y) {
    auto& tr = G::State::get().trace;
    tr = RealTrace{};
    tr.begin(computeMacroHash(f.macro), f.level.levelId, f.level.name, 2);
    tr.beginCall(0, 0.0, 1.f / 240.f, 1.f, 0, Sample{});
    tr.noteKillObject(true, id, x, y);
    tr.noteKill(tick, "Killed by: object id " + std::to_string(id) + " at (" + std::to_string(int(x)) + ", " + std::to_string(int(y)) + "); player at (230, 20).");
    tr.finish(TraceEnd::Died);
}
static std::filesystem::path scratchDir(char const* name) {
    auto d = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(d);
    std::filesystem::create_directories(d);
    std::filesystem::current_path(d);                                        // the probe file goes to recordingsDir() = "gdfwr" relative to here (the stub's save dir is empty)
    return d;
}

static void testProbeFindsTheSetUpThatReproducesARealDeath() {
    auto dir = scratchDir("gdfwr_probe_test_a");
    G::probeSetAdopted(0, 0);
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    r.game.blind = true;                                                     // the silent game does not see the obstacle unless the active list is rebuilt before every step
    r.sim.environment();
    auto in = macro({{100, 1}, {110, 0}});                                   // far too early: the real game dies at tick 230 on the obstacle
    auto file = probeFile();
    realDied(file, 230, 8, 235.f, 105.f);                                    // what FakeGame::die() reports: object id 8 at (x + 5, 105) with x = 230
    auto& S = G::State::get();
    const G::SilentCfg usedBefore = S.cfg;
    auto res = G::runProbe(&r.game, in, file, S.cfgBase, "test set-up");
    CHECK(res.ran && res.whyNot.empty());
    auto const& rows = res.report.rows;
    CHECK_EQ(rows.size(), size_t(G::kProbeVariantCount));
    CHECK(rows.size() == size_t(G::kProbeVariantCount) && rows[0].id == 0 && !rows[0].macro.died && rows[0].macro.ticks == 271);       // as set: blind, no death up to the horizon (death tick 230 + 40)
    CHECK(res.report.real.available && res.report.real.died && res.report.real.deathTick == 230 && res.report.real.killerId == 8);
    for (auto const& row : rows) {
        const bool resetsActive = row.id == 6 || row.id == 11;
        CHECK(row.macro.ran && row.noClick.ran);
        CHECK_EQ(row.macro.died, resetsActive);                               // only the set-ups that rebuild the active list see the obstacle
        CHECK_EQ(row.noClick.died, resetsActive);
        if (resetsActive) CHECK(row.macro.deathTick == 230 && row.macro.hasKiller && row.macro.killerId == 8 && std::fabs(row.macro.killerX - 235.f) < 0.01f);
        CHECK_EQ(row.adoptable, row.id >= 1 && row.id <= 11);
    }
    CHECK_EQ(res.adoptedId, 6);                                               // the first adoptable one that reproduces it (11 would too, later)
    CHECK_EQ(G::probeAdoptedFor(0), 6);                                       // saved for this level
    CHECK_EQ(S.probe.adopted, 6);
    CHECK(S.cfg == usedBefore && !S.feed.on);                                 // everything is put back as Analyze had it
    CHECK(!res.report.silentDump.empty() && has(res.report.silentDump, "T96 SILENT") && has(res.report.silentDump, "T145 SILENT") && !has(res.report.silentDump, "T146 SILENT"));   // window [first - 4, first + 45]
    CHECK(res.report.realDump.empty());                                       // no recording of a real playback was made in this test
    CHECK(res.fileName.size() > 10 && has(res.fileName, "_probe.txt") && res.fileError.empty());
    const std::string text = slurp(std::filesystem::path("gdfwr") / res.fileName);
    CHECK(has(text, "GDFWR probe report") && has(text, "[6] the active-object list rebuilt in every step") && has(text, "-> REPRODUCES the real death") && has(text, "ADOPTED: set-up [6]"));
    CHECK(has(text, "Members of this game / SDK") && has(text, "press 100, release 110"));
    bool says = false;
    for (auto const& l : res.lines) if (l.find("reproduces the real death. It is now used") != std::string::npos) says = true;
    CHECK(says);
    // a second probe with the adopted set-up already in use: row 0 reproduces, so nothing new is adopted and the saved one stays
    S.cfg = G::probeVariantCfg(6, S.cfgBase);
    auto again = G::runProbe(&r.game, in, file, S.cfgBase, "test set-up");
    CHECK(again.report.rows[0].macro.died && again.report.rows[0].macro.deathTick == 230);
    CHECK_EQ(again.adoptedId, 0);
    CHECK_EQ(G::probeAdoptedFor(0), 6);
    CHECK(S.cfg.resetActive);                                                 // still the adopted set-up: the probe puts back what it found
    // the other set-ups are made from the user's settings (cfgBase), never stacked on the adopted one: with the adopted set-up underneath they would ALL see the obstacle
    for (auto const& row : again.report.rows) CHECK_EQ(row.macro.died, row.id == 0 || row.id == 6 || row.id == 11);
    G::probeSetAdopted(0, 0);
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

static void testProbeAdoptionRespectsItsSettingAndNeverAdoptsWithoutARealDeath() {
    auto dir = scratchDir("gdfwr_probe_test_b");
    G::probeSetAdopted(0, 0);
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    r.game.blind = true;
    r.sim.environment();
    auto in = macro({{100, 1}, {110, 0}});
    auto file = probeFile();
    auto& S = G::State::get();
    // 1. the setting is off: the set-up that matched is reported, not saved
    geode::Mod::stubBools()["silent-use-adopted"] = false;
    realDied(file, 230, 8, 235.f, 105.f);
    auto a = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK_EQ(a.adoptedId, 6);                                                 // found ...
    CHECK_EQ(G::probeAdoptedFor(0), 0);                                       // ... but not saved, and not used
    CHECK(has(slurp(std::filesystem::path("gdfwr") / a.fileName), "was NOT saved"));
    geode::Mod::stubBools()["silent-use-adopted"] = true;
    // 2. the real playback did not die: nothing to compare with, nothing adopted; the no-input runs are still made
    auto& tr = S.trace;
    tr = RealTrace{};
    tr.begin(computeMacroHash(file.macro), 0, "Fake", 2);
    tr.beginCall(0, 0.0, 1.f / 240.f, 1.f, 0, Sample{});
    tr.finish(TraceEnd::Completed);
    auto b = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK_EQ(b.adoptedId, 0);
    CHECK(b.report.real.available && !b.report.real.died);
    CHECK(!b.report.rows[1].macro.ran && b.report.rows[1].macro.whyNot.find("did not die") != std::string::npos);   // the macro is only run when there is a real death to compare with
    CHECK(b.report.rows[0].macro.ran);                                        // except as set (it gives the silent dump)
    CHECK(b.report.rows[6].noClick.ran && b.report.rows[6].noClick.died && !b.report.rows[0].noClick.died);          // the no-input runs show which set-up sees the obstacle
    CHECK_EQ(G::probeAdoptedFor(0), 0);
    // 3. no real playback at all (another macro): same
    tr = RealTrace{};
    auto c = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK_EQ(c.adoptedId, 0);
    CHECK(!c.report.real.available && has(c.report.real.note, "no usable real playback"));
    // 4. a game where nothing is wrong: the set-up Analyze uses reproduces the death, nothing is adopted
    r.game.blind = false;
    realDied(file, 230, 8, 235.f, 105.f);
    auto d = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK(d.report.rows[0].macro.died && d.report.rows[0].macro.deathTick == 230);
    CHECK_EQ(d.adoptedId, 0);
    for (auto const& row : d.report.rows) CHECK(row.macro.ran && row.macro.died && row.macro.deathTick == 230);   // all 14, the hook-fed ones too (1 step and 4 steps per update())
    // 5. a real death at another tick than any silent run: none matches
    realDied(file, 229, 8, 235.f, 105.f);
    auto e = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK_EQ(e.adoptedId, 0);
    CHECK(has(slurp(std::filesystem::path("gdfwr") / e.fileName), "Nothing adopted: no set-up reproduced the real death."));
    G::probeSetAdopted(0, 0);
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

static void testProbeUsesTheRecordingOfTheRealPlaybackOnlyForTheSameMacro() {
    auto dir = scratchDir("gdfwr_probe_test_c");
    Rig r;
    r.game.obstacles = {{230, 161, 170}};
    r.sim.environment();
    auto in = macro({{100, 1}, {110, 0}});
    auto file = probeFile();
    auto& S = G::State::get();
    realDied(file, 230, 8, 235.f, 105.f);
    S.probe.reset();
    S.probe.text = "REAL RECORDING\n"; S.probe.macroHash = computeMacroHash(file.macro); S.probe.levelId = 0;
    auto a = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK_EQ(a.report.realDump, std::string("REAL RECORDING\n"));
    CHECK(has(slurp(std::filesystem::path("gdfwr") / a.fileName), "---- REAL playback ----\nREAL RECORDING"));
    S.probe.macroHash ^= 1;                                                   // a recording of another macro
    auto b = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK(b.report.realDump.empty());
    bool noted = false;
    for (auto const& n : b.report.notes) if (n.find("another macro or level") != std::string::npos) noted = true;
    CHECK(noted);
    S.probe.reset();
    // a game that is not held by the analysis is never probed
    S.sim.end();
    auto c = G::runProbe(&r.game, in, file, S.cfgBase, "x");
    CHECK(!c.ran && !c.whyNot.empty());
    S.sim.begin();
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

static void testProbeKnobsAreAppliedAndAWarmUpThatMovesTheLevelIsRefused() {
    Rig r;
    r.sim.environment();
    auto& S = G::State::get();
    FakeGame& g = r.game;
    // a default set-up calls nothing of it
    S.cfg = {};
    long uas = g.updateAllObjectSectionCalls; int pv = g.preUpdateVisibilityCalls;
    G::restartForSim(&g);
    for (int i = 0; i < 3; i++) G::stepTick(&g);
    CHECK(g.updateAllObjectSectionCalls == uas && g.preUpdateVisibilityCalls == pv && !S.warmupBad);
    // the sections are rebuilt once per restart
    S.cfg = {}; S.cfg.rebuildSections = true;
    uas = g.updateAllObjectSectionCalls;
    G::restartForSim(&g);
    CHECK_EQ(g.updateAllObjectSectionCalls - uas, 1);
    // visibility is updated before every step
    S.cfg = {}; S.cfg.visEachTick = true;
    G::restartForSim(&g);
    pv = g.preUpdateVisibilityCalls; int uv = g.updateVisibilityCalls;
    for (int i = 0; i < 5; i++) G::stepTick(&g);
    CHECK_EQ(g.preUpdateVisibilityCalls - pv, 5);
    CHECK_EQ(g.updateVisibilityCalls - uv, 5);
    // the active list is flagged for a rebuild, and ignore-damage is forced off, before every step
    S.cfg = {}; S.cfg.resetActive = true; S.cfg.forceDamage = true;
    g.m_resetActiveObjects = false; g.m_ignoreDamage = true;
    G::stepTick(&g);
    CHECK(g.m_resetActiveObjects && !g.m_ignoreDamage);
    // warm-up frames: they take no physics step in a game that rounds a tiny dt to nothing ...
    S.cfg = {}; S.cfg.warmup = 4;
    G::restartForSim(&g);
    CHECK(!S.warmupBad && g.tick == 0 && g.x == 0.f);
    // ... and a game that does take a step on them is detected, and a probe run in that set-up is not made
    g.stepOnTinyDt = true;
    G::restartForSim(&g);
    CHECK(S.warmupBad);
    auto dir = scratchDir("gdfwr_probe_test_d");
    auto file = probeFile();
    realDied(file, 230, 8, 235.f, 105.f);
    auto in = macro({{100, 1}, {110, 0}});
    S.cfg = {};
    auto res = G::runProbe(&g, in, file, S.cfgBase, "x");
    CHECK(res.report.rows[8].macro.ran == false && res.report.rows[8].macro.whyNot.find("warm-up frame took a physics step") != std::string::npos);
    CHECK(!res.report.rows[0].macro.whyNot.size());                           // the others ran
    g.stepOnTinyDt = false;
    S.cfg = {};
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

// v0.4.6: the game counts an attempt for every restart of the level. The silent replay restarts the level once per trial, so an Analyze of 300 trials added 300
// attempts to the level. A simulated run is not an attempt: the counters (and the level's text) end where they were.
static void testSimulatedRestartsAndTheFinalRestartAreNotAttempts() {
#ifndef GDFWR_STUB_NO_ATTEMPT_MEMBERS
    Rig r;
    r.sim.environment();                                                // the probe restarts the level a few times
    r.game.m_attempts = 100; r.game.level.m_attempts = 100; r.game.labelShows = 100;
    r.game.resetLevelFromStart();                                       // a restart of the game itself IS counted (this is what the guard has to undo)
    CHECK_EQ(r.game.m_attempts, 101);
    CHECK_EQ(r.game.level.m_attempts.value(), 101);
    r.game.m_attempts = 100; r.game.level.m_attempts = 100;
    const long before = r.game.resets;
    auto in = macro({{5, 1}, {9, 0}});
    for (int i = 0; i < 7; i++) run(r.sim, in, full(), uint64_t(10 + i));
    CHECK(r.game.resets - before >= 7);                                 // the game really was restarted for every run
    CHECK_EQ(r.game.m_attempts, 100);                                   // ... and not one of the restarts was counted
    CHECK_EQ(r.game.level.m_attempts.value(), 100);
    // the analysis ends with one restart that shows the level again (GameLock::release): not counted either, and the level's text reads what it read before
    r.game.labelShows = 100;
    {
        G::GameLock lock(&r.game);
        run(r.sim, in, full(), 99);
        CHECK_EQ(r.game.m_attempts, 100);
        lock.release(true);
    }
    CHECK_EQ(r.game.m_attempts, 100);
    CHECK_EQ(r.game.level.m_attempts.value(), 100);
    CHECK_EQ(r.game.labelShows, 100);
    // readAttempts / writeAttempts see exactly the two counters
    auto c = G::readAttempts(&r.game);
    CHECK(c.havePlayLayer && c.haveLevel && c.playLayer == 100 && c.level == 100);
    c.playLayer = 7; c.level = 9;
    G::writeAttempts(&r.game, c);
    CHECK_EQ(r.game.m_attempts, 7);
    CHECK_EQ(r.game.level.m_attempts.value(), 9);
#else
    // a game whose bindings have no attempt counters: nothing to keep, and nothing breaks
    Rig r;
    r.sim.environment();
    auto in = macro({{5, 1}, {9, 0}});
    run(r.sim, in, full(), 1);
    const auto c = G::readAttempts(&r.game);
    CHECK(!c.havePlayLayer && !c.haveLevel);
#endif
}
static void testTheGameLockAppliesAnAdoptedSetUpAndTheSetUpTextSaysSo() {
    G::probeSetAdopted(0, 0);
    auto& S = G::State::get();
    {
        FakeGame g;
        G::GameLock lock(&g);
        CHECK_EQ(S.probe.adopted, 0);
        CHECK(!S.cfg.resetActive);
        CHECK(G::describeSetup().find("ADOPTED") == std::string::npos);
    }
    G::probeSetAdopted(0, 6);
    {
        FakeGame g;
        G::GameLock lock(&g);
        CHECK_EQ(S.probe.adopted, 6);
        CHECK(S.cfg.resetActive && !S.cfgBase.resetActive);                    // the set-up in use has it, the user's own does not
        const std::string t = G::describeSetup();
        CHECK(has(t, "ADOPTED silent set-up 6") && has(t, "active-object list"));
    }
    CHECK_EQ(S.probe.adopted, 0);                                              // gone with the lock
    CHECK(!S.cfg.resetActive);
    geode::Mod::stubBools()["silent-use-adopted"] = false;                            // the setting turns it off
    {
        FakeGame g;
        G::GameLock lock(&g);
        CHECK_EQ(S.probe.adopted, 0);
        CHECK(!S.cfg.resetActive);
    }
    geode::Mod::stubBools()["silent-use-adopted"] = true;
    G::probeSetAdopted(0, 12);                                                 // a measurement-only variant is never adopted, whatever was saved
    {
        FakeGame g;
        G::GameLock lock(&g);
        CHECK_EQ(S.probe.adopted, 0);
    }
    G::probeSetAdopted(0, 0);
}

static void testProbeVariantTable() {
    CHECK(std::string(G::probeVariantName(0)).find("as set") == 0);
    for (int i = 0; i < G::kProbeVariantCount; i++) CHECK(std::string(G::probeVariantName(i)) != "?");
    // v0.4.10: 14 and 15 (the display frames of the real playback) exist only in the comparison with a real playback that finished the level
    for (int i = G::kProbeVariantCount; i < gdfwr::kProbeTraceVariantCount; i++) CHECK(std::string(G::probeVariantName(i)) != "?");
    CHECK(std::string(G::probeVariantName(gdfwr::kProbeTraceVariantCount)) == "?");
    CHECK(!G::probeVariantAdoptable(14) && !G::probeVariantAdoptable(15));
    G::SilentCfg base;
    CHECK(G::probeVariantCfg(0, base) == base && G::probeVariantCfg(12, base) == base && G::probeVariantCfg(13, base) == base && G::probeVariantCfg(14, base) == base);
    CHECK(G::probeVariantCfg(15, base).rebuildSections && G::probeVariantCfg(15, base).resetActive && G::probeVariantCfg(15, base).visEachTick);
    for (int i = 1; i <= 11; i++) CHECK(!(G::probeVariantCfg(i, base) == base));            // every adoptable variant changes something
    CHECK(G::probeVariantCfg(2, base).practiceOff == !base.practiceOff && G::probeVariantCfg(1, base).actionClock == !base.actionClock);
    CHECK(G::probeVariantCfg(8, base).warmup == 4 && G::probeVariantCfg(9, base).warmup == 64);
    auto v11 = G::probeVariantCfg(11, base);
    CHECK(v11.rebuildSections && v11.resetActive && v11.visEachTick && !v11.forceDamage);
    // a variant is made from the user's own settings, never on top of another variant
    G::SilentCfg mine; mine.syncHold = true;
    CHECK(G::probeVariantCfg(5, mine).syncHold && G::probeVariantCfg(5, mine).rebuildSections);
    for (int i = 0; i < G::kProbeVariantCount; i++) CHECK_EQ(G::probeVariantAdoptable(i), i >= 1 && i <= 11);
}

// ---- v0.4.12: WHEN the game's own clock (the director's action manager) moves relative to the physics ----------------------------------------------------------------------------
// The real game's scheduler moves the manager once per display frame, with that frame's dt, BEFORE the layer's update() takes its steps. The set-ups copy that order; the fake game notes
// the manager's time at the start of every update() call, so the order and the amounts are visible.
static RealTrace framesTrace(std::vector<float> const& dts) {
    RealTrace tr;
    tr.begin(0x1234, 77, "Fake", 2);
    for (size_t g = 0; g < dts.size(); g++) {
        for (int k = 0; k < 4; k++) {
            const int t = int(g) * 4 + k;
            int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, k == 3 ? TraceFlag::LastTick : uint8_t(0), Sample{});
            tr.endCall(idx, double(t));
        }
        tr.noteFrame(dts[g]);
    }
    tr.finish(TraceEnd::Completed);
    return tr;
}
static void testTheGameClockSetUpsMoveTheManagerInTheRealOrder() {
    auto& S = G::State::get();
    auto mgr = [] { return cocos2d::CCActionManager::time(); };
    const double kStepS = 1.0 / 240.0;
    {   // one update() call per tick
        Rig r; useUpdateStepping(r);
        S.cfg = {};
        G::restartForSim(&r.game);
        r.game.mgrAtUpdate.clear();
        double t0 = mgr();
        for (int i = 0; i < 8; i++) G::stepTick(&r.game);
        CHECK(std::fabs(mgr() - t0) < 1e-9);                                                      // the default: the manager never moves
        S.cfg = {}; S.cfg.actionClock = true;
        G::restartForSim(&r.game); r.game.mgrAtUpdate.clear(); t0 = mgr();
        for (int i = 0; i < 5; i++) G::stepTick(&r.game);
        for (int i = 0; i < 5; i++) CHECK(std::fabs(r.game.mgrAtUpdate[size_t(i)] - t0 - double(i) * kStepS) < 1e-7);   // after the step: the step i sees i ticks
        S.cfg = {}; S.cfg.clockBefore = true;
        G::restartForSim(&r.game); r.game.mgrAtUpdate.clear(); t0 = mgr();
        for (int i = 0; i < 5; i++) G::stepTick(&r.game);
        for (int i = 0; i < 5; i++) CHECK(std::fabs(r.game.mgrAtUpdate[size_t(i)] - t0 - double(i + 1) * kStepS) < 1e-7);   // before the step: the step i sees i + 1 ticks
        CHECK(std::fabs(mgr() - t0 - 5.0 * kStepS) < 1e-7);
        S.cfg = {}; S.cfg.actionClock = true; S.cfg.preAdvance = 3;
        t0 = mgr();
        G::restartForSim(&r.game);
        CHECK(std::fabs(mgr() - t0 - 3.0 * kStepS) < 1e-7);                                       // after every restart, ticks of manager time that were already gone
        r.game.mgrAtUpdate.clear();
        G::stepTick(&r.game);
        CHECK(std::fabs(r.game.mgrAtUpdate[0] - t0 - 3.0 * kStepS) < 1e-7);
        S.cfg = {};
    }
    {   // display frames: the recorded dt of each frame goes to the manager before / after the frame's steps, or 1/60 s per frame
        std::vector<float> dts;
        for (int g = 0; g < 300; g++) dts.push_back(1.f / 60.f + 0.0001f * float(g % 5));
        for (int mode = 0; mode <= 3; mode++) {
            Rig r; useUpdateStepping(r);
            S.trace = framesTrace(dts);
            S.frameShape = gdfwr::frameShapeOf(S.trace); S.frameDefault = 4;
            CHECK_EQ(S.frameShape.size(), size_t(300));
            S.cfg = {}; S.cfg.frameClock = mode;
            r.sim.useFrameShape(true);
            CHECK(r.sim.framed());
            r.game.mgrAtUpdate.clear();                                                               // (the start-up probe of the stepper called update() as well)
            const double t0 = mgr();
            auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
            CHECK(rep.end == F::Termination::LevelEnd);
            CHECK(r.game.mgrAtUpdate.size() >= 12);
            double cum = 0;
            for (size_t g = 0; g < 12 && g < r.game.mgrAtUpdate.size(); g++) {
                const double seen = r.game.mgrAtUpdate[g] - t0;
                double want = 0;
                if (mode == 1) want = double(g + 1) / 60.0;
                if (mode == 2) want = cum + double(dts[g]);
                if (mode == 3) want = cum;
                    CHECK(std::fabs(seen - want) < 1e-6);
                cum += double(dts[g]);
            }
            CHECK(r.sim.lastFullRun().setup.find("display-frame stepping") != std::string::npos);
            S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false; S.trace = RealTrace{}; S.cfg = {};
        }
    }
    // the words of the set-ups
    G::SilentCfg c, base;
    c.clockBefore = true; CHECK(G::describeCfg(c, base).find("BEFORE every tick") != std::string::npos);
    c = base; c.frameClock = 2; CHECK(G::describeCfg(c, base).find("recorded dt of each real display frame, before") != std::string::npos);
    c = base; c.frameClock = 3; CHECK(G::describeCfg(c, base).find("after the frame's steps") != std::string::npos);
    c = base; c.preAdvance = 4; CHECK(G::describeCfg(c, base).find("4 tick(s) of game clock added after every restart") != std::string::npos);
    c = base; c.frameClock = 1; CHECK(!(c == base)); c = base; c.clockBefore = true; CHECK(!(c == base)); c = base; c.preAdvance = 1; CHECK(!(c == base));
    // the probe rows for them exist, are measurements only and are made from the user's settings
    for (int id = 16; id <= 25; id++) { CHECK(std::string(G::probeVariantName(id)) != "?"); CHECK(!G::probeVariantAdoptable(id)); }
    CHECK(G::probeVariantCfg(16, base).clockBefore && !G::probeVariantCfg(16, base).actionClock);
    CHECK_EQ(G::probeVariantCfg(17, base).frameClock, 1); CHECK_EQ(G::probeVariantCfg(18, base).frameClock, 2); CHECK_EQ(G::probeVariantCfg(19, base).frameClock, 3);
    CHECK(G::probeVariantCfg(20, base) == base && G::probeVariantCfg(21, base) == base);
    for (int id = 22; id <= 25; id++) CHECK(G::probeVariantCfg(id, base).actionClock && G::probeVariantCfg(id, base).preAdvance == (1 << (id - 22)));
}

// ---- v0.4.12: the hidden state of the game -----------------------------------------------------------------------------------------------------------------------------------
static void testTheHiddenStateIsReadAndNeverComparedByTheGate() {
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS
    auto& S = G::State::get();
    Rig r;
    r.sim.environment();
    FakeGame& g = r.game;
    g.p1.m_slopeRotation = 12.5; g.p1.m_isOnSlope = true; g.p1.m_slopeJumpCount = 3;
    auto s0 = G::sampleOf(&g);
    CHECK(s0.ext == nullptr);                                                                    // asked for nothing: no values
    auto s1 = G::sampleOf(&g, true);
    CHECK(s1.ext != nullptr);
    if (s1.ext) {
        CHECK(std::fabs(s1.ext->v[gdfwr::E_SlopeRotation] - 12.5f) < 1e-6f);
        CHECK(s1.ext->v[gdfwr::E_IsOnSlope] == 1.f);
        CHECK(s1.ext->v[gdfwr::E_SlopeJumpCount] == 3.f);
        CHECK(s1.ext->chunkCount > 0);
    }
    // a value the game does not have is "not read" (NaN), never 0
    CHECK(s1.ext && (std::isnan(s1.ext->v[gdfwr::E_ActIcon]) || s1.ext->v[gdfwr::E_ActIcon] == 0.f));   // the fake player has no icon node: not read (NaN) or no action, never garbage
    // the gate does not look at them: two samples that differ only in the hidden values are equal
    auto s2 = G::sampleOf(&g, true);
    g.p1.m_slopeRotation = 99.0;
    auto s3 = G::sampleOf(&g, true);
    CHECK(!gdfwr::sampleDiffers(s2, s3, 0.f));
    CHECK(gdfwr::extDiffers(gdfwr::E_SlopeRotation, s2.ext->v[gdfwr::E_SlopeRotation], s3.ext->v[gdfwr::E_SlopeRotation]));
    // the setting, and the cap on the number of ticks that carry them
    S.hiddenOn = true;
    CHECK(G::hiddenWanted(0) && G::hiddenWanted(int(gdfwr::kExtMaxCalls) - 1) && !G::hiddenWanted(int(gdfwr::kExtMaxCalls)) && !G::hiddenWanted(-1));
    S.hiddenOn = false;
    CHECK(!G::hiddenWanted(0));
    S.hiddenOn = true;
    // names of the memory chunks: the member the chunk holds is named
    auto names = G::hiddenChunkNames(&g);
    CHECK(!names.empty());
    bool named = false;
    for (auto const& n : names) if (n.find("m_slopeRotation") != std::string::npos) named = true;
    CHECK(named);
    // the raw words: the first call lists every non-zero word, the next one only what changed, with the name of the member
    std::vector<uint32_t> prev;
    auto first = G::rawWordsText(&g.p1, &prev);
    CHECK(!first.empty() && !prev.empty());
    g.p1.m_slopeJumpCount = 7;
    auto second = G::rawWordsText(&g.p1, &prev);
    CHECK(second.find("m_slopeJumpCount") != std::string::npos);
    auto third = G::rawWordsText(&g.p1, &prev);
    CHECK(third.find("m_slopeJumpCount") == std::string::npos);                                  // nothing changed since
    CHECK(!G::actionsText(&g).empty() && G::actionsText(&g).back() == '\n');
    // a trial with wantTrace carries them in the samples of the first kExtMaxCalls ticks; the run itself is the same with and without
    S.cfg = {};
    auto rq = full();
    auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), rq, 1);
    CHECK(rep.samples.size() > 10);
    int withExt = 0;
    for (auto const& smp : rep.samples) if (smp.ext) withExt++;
    CHECK_EQ(withExt, int(std::min<size_t>(rep.samples.size(), gdfwr::kExtMaxCalls)));
    S.hiddenOn = false;
    auto rep2 = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 2);
    int withExt2 = 0;
    for (auto const& smp : rep2.samples) if (smp.ext) withExt2++;
    CHECK_EQ(withExt2, 0);
    CHECK(rep.hashes == rep2.hashes);                                                            // reading the game changes nothing in it
    CHECK_EQ(rep.endTick, rep2.endTick);
    S.hiddenOn = true;
#endif
}

// ---- v0.4.10: the real playback FINISHED the level, and the silent replay of the first try does not follow it -------------------------------------------------------------------
// The fake game run in the display frames of `shape` (with the quirks `quirks` gives it) and recorded the way the hook records a real playback of `file`: one call per tick, isLastTick on the
// last call of a frame. The macro is the one of jobFile().
static RealTrace recordRealPlayback(GdfwrFile const& file, std::vector<uint8_t> const& shape, std::function<void(FakeGame&)> const& quirks) {
    auto& S = G::State::get();
    RealTrace real;
    Rig r;
    quirks(r.game);
    useUpdateStepping(r);
    S.frameShape = shape; S.frameDefault = 4;
    r.sim.useFrameShape(true);
    auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
    CHECK(rep.end == F::Termination::LevelEnd);
    real.begin(file.macro.macroHash, file.level.levelId, file.level.name, 2);
    size_t g = 0; int left = shape[0];
    for (int t = 0; t <= rep.endTick; t++) {
        const bool last = --left == 0;
        int idx = real.beginCall(t, double(t), 1.f / 240.f, 1.f, last ? TraceFlag::LastTick : uint8_t(0), rep.samples[size_t(t)]);
        real.endCall(idx, double(t));
        if (last && g + 1 < shape.size()) left = shape[++g];
    }
    real.finish(TraceEnd::Completed);
    S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    return real;
}
static std::vector<uint8_t> frameShape34() { std::vector<uint8_t> s(1, 3); s.insert(s.end(), 300, 4); return s; }
static void pumpJob(G::FwAnalysisJob& job) { for (int i = 0; i < 100000 && !job.pump(1000.0); i++) {} }

// 0.4.9 retried only a baseline that did not EQUAL the real playback (BASELINE_ORIGINAL_MISMATCH). The real game of 2026-12-19 refused with BASELINE_DIED (the silent replay died at tick 781 where the real
// playback did not), so the display frames were never tried. Here: one update() call per tick brings the ship portal 3 ticks early and the ship dies on a trap at tick 101; in the display frames of the
// real playback it is not a ship yet and nothing happens.
static void testTheJobTriesDisplayFramesWhenTheFirstTryDiesAndSaysSoWhenBothWaysFail() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_frames_job_test_b");
    geode::Mod::stubStrings()["silent-step-mode"] = "update";
    geode::Mod::stubBools()["probe-enabled"] = false;
    const auto file = jobFile(1100);
    const auto shape = frameShape34();
    const RealTrace real = recordRealPlayback(file, shape, [](FakeGame& g) { g.framePortalX = 100.f; g.killIfShipAtTick = 101; });
    CHECK(real.end == TraceEnd::Completed);
    for (std::string mode : {"off", "auto", "always"}) {
        geode::Mod::stubStrings()["silent-frame-shape"] = mode;
        FakeGame game; game.framePortalX = 100.f; game.killIfShipAtTick = 101;
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        S.trace = real;
        G::FwSettings st = G::readFwSettings();
        st.minSliceMs = 1000.0;
        {
            G::FwAnalysisJob job(&game, file, st);
            pumpJob(job);
            CHECK(job.finished());
            if (mode == "off") {                                                                           // the death of the first try is the end of it, as in 0.4.8 and 0.4.9
                CHECK(job.nothingMeasured());
                CHECK(has(job.message(), "dies at tick 101") && !has(job.message(), "tried in two ways"));
            } else {
                CHECK(!job.nothingMeasured());
                bool framesLine = false;
                for (auto const& l : job.proofLines()) if (has(l, "display frames of the real playback")) framesLine = true;
                CHECK(framesLine == (mode == "auto"));                                                       // only the retry says it was needed
            }
        }
        S.sim.end();
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    }
    // neither way follows the real playback (it had no ship portal at all): one update() call per tick dies at tick 101, the display frames do not die but the ship lifts the player from tick 104 on
    {
        const RealTrace plain = recordRealPlayback(file, shape, [](FakeGame&) {});
        geode::Mod::stubStrings()["silent-frame-shape"] = "auto";
        FakeGame game; game.framePortalX = 100.f; game.killIfShipAtTick = 101;
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        S.trace = plain;
        G::FwSettings st = G::readFwSettings();
        st.minSliceMs = 1000.0;
        {
            G::FwAnalysisJob job(&game, file, st);
            pumpJob(job);
            CHECK(job.finished() && job.nothingMeasured());
            CHECK(has(job.message(), "tried in two ways and neither follows the real playback"));
            CHECK(has(job.message(), "One update() call per tick: The unchanged macro dies at tick 101"));
            CHECK(has(job.message(), "In the display frames of the real playback: "));
            bool first = false;
            for (auto const& l : job.report().result) if (l.rfind("With one update() call per tick: ", 0) == 0) first = true;
            CHECK(job.haveReport() && first);
            int cmp = 0, cmpFirst = 0, playback = 0;                                                         // the numbers of both tries are written: the first one's comparison next to the second one's
            for (auto const& e : std::filesystem::directory_iterator("gdfwr")) {
                const std::string n = e.path().filename().string();
                if (has(n, "_trace-compare-1step.csv")) cmpFirst++;
                else if (has(n, "_trace-compare.csv")) cmp++;
                else if (has(n, "_trace-real-playback.csv")) playback++;
            }
            CHECK(cmp == 1 && cmpFirst == 1 && playback == 1);
        }
        S.sim.end();
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    }
    geode::Mod::stubStrings()["silent-step-mode"] = "auto";
    geode::Mod::stubStrings()["silent-frame-shape"] = "";
    geode::Mod::stubBools()["probe-enabled"] = true;
    S.trace = RealTrace{};
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

// v0.4.14: Save point. savePoint() only asks the job to stop; the finished windows reach the file in the pump() after it. (0.4.8 to 0.4.13 took the file without that pump.)
static void testASavePointKeepsTheFinishedWindowsAfterOneMorePump() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_save_point_test");
    geode::Mod::stubBools()["probe-enabled"] = false;
    const auto file = jobFile(1100);
    FakeGame game;
    S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
    G::FwSettings st = G::readFwSettings();
    st.minSliceMs = 0.0;
    st.tracePlayback = false;
    st.engine.baseline.requireRealPlayback = false;
    {
        G::FwAnalysisJob job(&game, file, st);
        for (int i = 0; i < 100000 && job.windowsMeasured() == 0 && !job.pump(0.0); i++) {}
        const int measured = job.windowsMeasured();
        CHECK(measured > 0 && !job.finished());
        job.savePoint();
        CHECK(!job.finished());                       // nothing is in the file yet
        CHECK(job.pump(0.0));                         // ... one pump is enough
        CHECK(job.finished() && job.stoppedEarly() && !job.nothingMeasured());
        const auto saved = job.takeFile();
        CHECK(saved.fw && saved.analysis && saved.analysis->incomplete);
        int known = 0;
        if (saved.analysis) for (auto const& r : buildReplayPlan(saved).rings) if (r.known) known++;
        CHECK(known > 0);
    }
    S.sim.end();
    geode::Mod::stubBools()["probe-enabled"] = true;
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

// v0.4.15: the grid settings reach the engine, the grid runs after the windows through the real adapter, the result screen says what it found and the files hold the runs.
// A save point pressed during the grid keeps the finished windows and is reported as a save point.
static void testTheJobRunsTheGridTestFromItsSettings() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_grid_test");
    geode::Mod::stubBools()["probe-enabled"] = false;
    const auto file = jobFile(1100);
    const auto events = gdfwr::finalRunEvents(file.macro);
    CHECK(!events.empty());
    const auto inputs = gdfwr::inputsFromActions(gdfwr::makeActions(events));
    geode::Mod::stubStrings()["fw-grid-ticks"] = std::to_string(inputs.at(0).tick);
    geode::Mod::stubInts()["fw-grid-range"] = 2;
    G::FwSettings st = G::readFwSettings();
    CHECK(st.engine.gridTicks == std::vector<int>({inputs.at(0).tick}) && st.engine.gridRange == 2 && st.engine.gridError.empty());
    st.minSliceMs = 0.0;
    st.tracePlayback = false;
    st.engine.baseline.requireRealPlayback = false;
    for (const bool stop : {false, true}) {
        FakeGame game;
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        G::FwAnalysisJob job(&game, file, st);
        for (int i = 0; i < 100000 && !job.pump(0.0); i++)
            if (stop && !job.finished() && job.statusText().rfind("Grid test", 0) == 0) job.savePoint();
        CHECK(job.finished() && !job.nothingMeasured());
        CHECK_EQ(job.stoppedEarly(), stop);
        const auto proof = job.proofLines();
        const auto saved = job.takeFile();
        CHECK(saved.fw && saved.fw->complete && saved.fw->grid.asked());
        if (saved.fw) {
            CHECK_EQ(saved.fw->grid.complete, !stop);
            if (!stop) CHECK_EQ(saved.fw->grid.rows.size(), size_t(5));
            for (auto const& w : saved.fw->records) CHECK(!w.runs.empty());
        }
        CHECK(!proof.empty() && proof.front().rfind("Grid test of the clicks at ticks", 0) == 0);
        if (stop) CHECK(job.message().rfind("Save point:", 0) == 0);
        S.sim.end();
    }
    geode::Mod::stubStrings()["fw-grid-ticks"] = "";
    geode::Mod::stubInts().erase("fw-grid-range");
    geode::Mod::stubBools()["probe-enabled"] = true;
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

// Both ways of the job fail against a real playback that finished the level, so the probe lays the macro in every set-up next to it, tick by tick. In this game only a rebuilt active-object list (from tick
// 150 on the player is higher without one) follows the real playback; the probe finds that, saves it for the level, and the next analysis of the macro uses it.
static void testTheProbeComparesWithTheRealPlaybackThatFinishedTheLevelAndAdoptsTheSetUpThatEqualsIt() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_trace_probe_test");
    G::probeSetAdopted(4242, 0);
    G::probeSetFocus(4242, 0);
    S.probe.autoFocus = -1;
    geode::Mod::stubStrings()["silent-step-mode"] = "update";
    geode::Mod::stubStrings()["silent-frame-shape"] = "auto";
    geode::Mod::stubBools()["probe-enabled"] = true;
    geode::Mod::stubBools()["silent-use-adopted"] = true;
    const auto file = jobFile(1100);
    const RealTrace real = recordRealPlayback(file, frameShape34(), [](FakeGame&) {});            // the real game always sees its active objects
    CHECK(real.end == TraceEnd::Completed);
    std::string text;
    {
        FakeGame game; game.liftUnlessRebuiltFrom = 150; game.level.m_levelID = 4242;
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        S.trace = real;
        G::FwSettings st = G::readFwSettings();
        st.minSliceMs = 1000.0;
        {
            G::FwAnalysisJob job(&game, file, st);
            pumpJob(job);
            CHECK(job.finished() && job.nothingMeasured());
            CHECK(has(job.message(), "tried in two ways and neither follows the real playback"));
            CHECK_EQ(S.probe.autoFocus, 150);                                                          // where the silent replay first differed: the next recording of the real playback looks there
            CHECK_EQ(G::probeFocusFor(4242), 150);                                                     // v0.4.11: and the tick is saved for this level (a restart of the game keeps it)
            CHECK(!job.probeFileName().empty());
            if (!job.probeFileName().empty()) text = slurp(std::filesystem::path("gdfwr") / job.probeFileName());
            bool adopted = false, firstDiff = false, equalLine = false;
            for (auto const& l : job.probeLines()) {
                if (has(l, "equals the real playback at every tick up to 210, the set-up Analyze used does not. It is now used")) adopted = true;
                if (has(l, "first differs at tick 150 (y 50.0000 (real 20.0000))")) firstDiff = true;
                if (has(l, "Equal to the real playback at every tick up to 210: [6] the active-object list rebuilt in every step; [11] ")) equalLine = true;
            }
            CHECK(adopted && firstDiff && equalLine);
        }
        S.sim.end();
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    }
    CHECK(has(text, "== The silent replay against the real playback, tick by tick =="));
    CHECK(has(text, "[0] as set (what Analyze uses)\n    first difference at tick 150: y 50.0000 (real 20.0000)"));
    CHECK(has(text, "Its display frames: 4 ticks per frame ("));
    CHECK(has(text, "[1] game action clock advanced one tick per tick\n    first difference at tick 150"));
    CHECK(has(text, "[6] the active-object list rebuilt in every step\n    no difference at any of the 211 compared ticks  -> EQUAL to the real playback at every tick up to 210"));
    CHECK(has(text, "[11] sections rebuilt + active list rebuilt + visibility updated\n    no difference at any of the 211 compared ticks"));
    CHECK(has(text, "(measurement only)\n    first difference at tick 150"));                                        // [14] the display frames alone: the same difference
    CHECK(has(text, "[15] display frames of the real playback + sections / active list / visibility  (measurement only)\n    no difference at any of the 211 compared ticks"));
    CHECK(has(text, "ADOPTED: set-up [6] \"the active-object list rebuilt in every step\" equals the real playback at every tick up to 210 and the set-up Analyze used does not."));
    CHECK(!has(text, "Nothing adopted"));
    CHECK(has(text, "---- SILENT replay, one update() call per tick, around tick 150 (the first difference from the real playback) ----"));
    CHECK(has(text, "T145 SILENT") && has(text, "T156 SILENT") && !has(text, "T157 SILENT"));
    CHECK(has(text, "---- SILENT replay, display frames of the real playback: the state at the START of each frame, around tick 150 (the first difference of that run) ----"));
    CHECK(has(text, "T143 SILENT-F") && has(text, "T155 SILENT-F") && !has(text, "T159 SILENT-F"));               // the frames that start at 3 + 4k and hold ticks 145..156
    CHECK(has(text, "The real playback was NOT recorded around those ticks."));                                  // this test recorded nothing of the real playback
    CHECK_EQ(G::probeAdoptedFor(4242), 6);                                                                        // saved for this level
    // the next analysis of this macro in this game: the adopted set-up is applied by the game lock, and the baseline equals the real playback
    {
        FakeGame game; game.liftUnlessRebuiltFrom = 150; game.level.m_levelID = 4242;
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        S.trace = real;
        G::FwSettings st = G::readFwSettings();
        st.minSliceMs = 1000.0;
        {
            G::FwAnalysisJob job(&game, file, st);
            pumpJob(job);
            CHECK(job.finished() && !job.nothingMeasured());
            CHECK(job.fileRef().fw && job.fileRef().fw->header.setup.find("ADOPTED silent set-up 6") != std::string::npos);
            CHECK_EQ(G::probeFocusFor(4242), 0);                                                       // v0.4.11: the baseline passed: the tick of the refusal is not needed any more
            CHECK_EQ(S.probe.autoFocus, -1);
        }
        S.sim.end();
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    }
    G::probeSetAdopted(4242, 0);
    S.probe.autoFocus = -1;
    geode::Mod::stubStrings()["silent-step-mode"] = "auto";
    geode::Mod::stubStrings()["silent-frame-shape"] = "";
    S.trace = RealTrace{};
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

// the "  o id=" lines of the dump of `tick` in the text of the real recorder (-1: that tick is not in the text)
static int objectLinesOf(std::string const& text, int tick) {
    const std::string head = "T" + std::to_string(tick) + " REAL";
    const size_t a = text.find(head);
    if (a == std::string::npos) return -1;
    const size_t b = text.find("\nT", a + 1);
    const std::string block = text.substr(a, b == std::string::npos ? std::string::npos : b - a);
    int n = 0;
    for (size_t p = block.find("\n  o id="); p != std::string::npos; p = block.find("\n  o id=", p + 1)) n++;
    return n;
}
static void testTheRealRecorderTakesASecondWindowAroundOneTick() {
    auto& S = G::State::get();
    FakeGame g;
    for (int i = 0; i < 30; i++) g.addObject(8, 20.f + float(i), 22.f, GameObjectType::Hazard);   // 30 hazards near the player
    GdfwrFile doc; doc.level.levelId = 77;
    S.probe.reset(); S.probe.autoFocus = -1;
    S.file = doc;
    gdfwr::Event ev; ev.editedTick = 100;
    S.replay.events = {ev};
    geode::Mod::stubBools()["probe-enabled"] = true;
    geode::Mod::stubInts()["probe-focus-tick"] = 0;
    G::probeRealArm();                                                                           // no second window unless one is asked for
    CHECK(S.probe.armed && S.probe.focus == -1 && S.probe.from == 96 && S.probe.to == 145);
    CHECK(!has(S.probe.text, "Second window"));
    geode::Mod::stubInts()["probe-focus-tick"] = 400;                                            // the setting
    G::probeRealArm();
    CHECK(S.probe.armed && S.probe.focus == 400 && S.probe.ffrom == 395 && S.probe.fto == 406);
    CHECK(has(S.probe.text, "Second window (focus) of ticks 395 to 406 around tick 400 (setting \"Probe: also record around tick\"), with up to 24 objects per tick."));
    for (int t = 0; t < 450; t++) G::probeRealTick(&g, t, false, true);
    std::string const& T = S.probe.text;
    CHECK(!has(T, "T95 REAL") && has(T, "T96 REAL") && has(T, "T145 REAL") && !has(T, "T146 REAL"));      // the normal window as before
    CHECK(!has(T, "T394 REAL") && has(T, "T395 REAL") && has(T, "T406 REAL") && !has(T, "T407 REAL"));    // and the second one
    CHECK(!has(T, "T300 REAL"));                                                                  // in neither: not in the text (the ring keeps the last ticks only)
    size_t marks = 0;
    for (size_t p = T.find("---- focus window: ticks 395 to 406 around tick 400 ----"); p != std::string::npos; p = T.find("---- focus window: ticks 395 to 406 around tick 400 ----", p + 1)) marks++;
    CHECK_EQ(marks, size_t(1));                                                                   // said once, before the first tick of the window
    CHECK(T.find("---- focus window") < T.find("T395 REAL"));
    CHECK_EQ(objectLinesOf(T, 100), 14);                                                          // the normal window lists up to 14 objects ...
    CHECK_EQ(objectLinesOf(T, 400), 24);                                                          // ... the second one up to 24
    // the tick at which the silent replay first differed in the last refused analysis is used when the setting is 0, and the setting wins over it
    geode::Mod::stubInts()["probe-focus-tick"] = 0;
    S.probe.autoFocus = 650;
    G::probeRealArm();
    CHECK(S.probe.focus == 650 && S.probe.ffrom == 645 && S.probe.fto == 656);
    CHECK(has(S.probe.text, "Second window (focus) of ticks 645 to 656 around tick 650 (the tick at which the silent replay first differed from the real playback in the last refused analysis)"));
    geode::Mod::stubInts()["probe-focus-tick"] = 400;
    G::probeRealArm();
    CHECK_EQ(S.probe.focus, 400);
    // v0.4.11: the tick of a refused analysis of THIS level is remembered (it is saved: it survives a restart of the game, S.probe.autoFocus does not); the setting and the one in memory win
    S.probe.autoFocus = -1;
    geode::Mod::stubInts()["probe-focus-tick"] = 0;
    G::probeSetFocus(77, 520);
    CHECK_EQ(G::probeFocusFor(77), 520); CHECK_EQ(G::probeFocusFor(78), 0);                       // per level
    G::probeRealArm();
    CHECK(S.probe.focus == 520 && S.probe.ffrom == 515 && S.probe.fto == 526);
    CHECK(has(S.probe.text, "Second window (focus) of ticks 515 to 526 around tick 520 (the tick at which the silent replay first differed from the real playback in a refused analysis of this level (remembered))"));
    S.probe.autoFocus = 650; G::probeRealArm(); CHECK_EQ(S.probe.focus, 650);
    geode::Mod::stubInts()["probe-focus-tick"] = 400; G::probeRealArm(); CHECK_EQ(S.probe.focus, 400);
    geode::Mod::stubInts()["probe-focus-tick"] = 0; S.probe.autoFocus = -1;
    G::probeSetFocus(77, 0);                                                                     // cleared: no second window again
    CHECK_EQ(G::probeFocusFor(77), 0);
    G::probeRealArm();
    CHECK(S.probe.armed && S.probe.focus == -1);
    G::probeSetFocus(77, -5); CHECK_EQ(G::probeFocusFor(77), 0);                                 // a negative tick is no tick
    geode::Mod::stubInts()["probe-focus-tick"] = 3;                                               // near the start the window does not go below tick 0
    G::probeRealArm();
    CHECK(S.probe.focus == 3 && S.probe.ffrom == 0 && S.probe.fto == 9);
    // a probe that is switched off records nothing, focus or not
    geode::Mod::stubBools()["probe-enabled"] = false;
    G::probeRealArm();
    CHECK(!S.probe.armed && S.probe.focus == -1 && S.probe.text.empty());
    geode::Mod::stubBools()["probe-enabled"] = true;
    geode::Mod::stubInts()["probe-focus-tick"] = 0;
    S.probe.autoFocus = -1;
    S.probe.reset();
    S.replay.events.clear();
    S.file.reset();
}

// ---- v0.4.5: the anti-cheat spike ---------------------------------------------------------------------------------------------------------
static void testTheAntiCheatCheckIsMarkedAsPassedAndNoHazardStaysHidden() {
    auto& S = G::State::get();
    // an obstacle at tick 100 that kills the player unless a press was applied 5..20 ticks before it; the macro never presses before it: the real game dies at tick 100
    auto runIt = [&](bool verify, int* calls, int* ignored) {
        Rig r;
        r.sim.environment();
        r.game.antiCheat = true;
        r.game.obstacles = {{100, 5, 20}};
        S.cfg.verifyAnticheat = verify;
        auto rep = run(r.sim, macro({{200, 1}, {205, 0}}), full(), 1);
        if (calls) *calls = r.game.antiCheatCalls;
        if (ignored) *ignored = S.sim.ignoredAnticheat;
        S.cfg = {};
        return rep;
    };
    int calls = 0, ignored = 0;
    auto good = runIt(true, &calls, &ignored);
    CHECK(good.end == F::Termination::Died && good.deathTick == 100);   // the first call marks the check as passed: the obstacle is seen at its tick, as in the real game
    CHECK_EQ(calls, 1);
    CHECK_EQ(ignored, 1);
    auto old = runIt(false, &calls, &ignored);                           // the 0.4.4 rule: the call is swallowed, the game asks again in every step and the obstacle stays hidden
    CHECK(old.end != F::Termination::Died);
    CHECK(calls >= 100 && ignored >= 100);
}
static void testTheAntiCheatKnobIsReadFromTheSettingAndNamedInTheSetUp() {
    auto& S = G::State::get();
    {
        FakeGame g;
        G::GameLock lock(&g);
        CHECK(S.cfgBase.verifyAnticheat && S.cfg.verifyAnticheat);                    // default on
        CHECK(has(G::describeSetup(), "anti-cheat check marked as passed"));
    }
    geode::Mod::stubBools()["silent-anticheat-verify"] = false;
    {
        FakeGame g;
        G::GameLock lock(&g);
        CHECK(!S.cfgBase.verifyAnticheat && !S.cfg.verifyAnticheat);
        CHECK(has(G::describeSetup(), "the 0.4.4 rule"));
        CHECK(has(G::describeCfg(S.cfg, G::SilentCfg{}), "the 0.4.4 rule"));        // against a base with the default, it is the knob that differs
    }
    geode::Mod::stubBools()["silent-anticheat-verify"] = true;
    CHECK(G::describeCfg(G::SilentCfg{}, G::SilentCfg{}) == "as set");
    CHECK(!(G::SilentCfg{} == [] { G::SilentCfg c; c.verifyAnticheat = false; return c; }()));
}

// ---- v0.4.5: a playback and an analysis belong to the macro alone ---------------------------------------------------------------------------
static void testForeignButtonChangesAreDroppedWhileTheGameIsOurs() {
    auto& S = G::State::get();
    S.replay = G::ReplayState{};
    S.sim.end();
    CHECK(!G::foreignButtonChange());                          // nothing runs: the game's own clicks are the player's
    S.replay.active = true;
    CHECK(G::foreignButtonChange());                           // a playback runs: a click of the user is not the macro's
    {
        G::OwnButton own;
        CHECK(!G::foreignButtonChange());                      // the mod's own feeding goes through
        { G::OwnButton again; CHECK(!G::foreignButtonChange()); }
        CHECK(!G::foreignButtonChange());                      // nesting does not end it early
    }
    CHECK(G::foreignButtonChange() && S.ownButtons == 0);
    S.replay.active = false;
    S.sim.begin();
    CHECK(G::foreignButtonChange());                           // an analysis runs
    S.sim.end();
    CHECK(!G::foreignButtonChange());
    S.replay = G::ReplayState{};
}
static void testTheAnalysisFeedsItsInputsAsOwnButtonsAndTheGameLockCountsTheDroppedOnes() {
    Rig r;
    r.sim.environment();
    auto& S = G::State::get();
    S.blockedButtons = 7;
    r.game.buttonLog.clear();
    r.game.ownSeenMax = 0;
    auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
    CHECK(rep.end == F::Termination::LevelEnd);
    CHECK_EQ(r.game.buttonLog.size(), size_t(2));
    CHECK_EQ(r.game.ownSeenMax, 1);                            // while the game applied the macro's inputs, they were the mod's own ...
    CHECK_EQ(S.ownButtons, 0);                                 // ... and it is down again afterwards
    {
        FakeGame g;
        G::GameLock lock(&g);
        CHECK_EQ(S.blockedButtons, uint64_t(0));               // a new analysis counts the dropped changes from zero
    }
}
static void testResumingDuringAPlaybackPutsTheMacrosHoldBack() {
    auto& S = G::State::get();
    FakeGame g;
    S.replay = G::ReplayState{};
    S.replay.active = true;
    auto ev = [](int tick, bool press, int player) { gdfwr::Event e; e.tick = e.editedTick = tick; e.type = press ? gdfwr::EventType::Press : gdfwr::EventType::Release; e.player = uint8_t(player); return e; };
    S.replay.events = {ev(5, true, 0), ev(9, false, 0), ev(20, true, 0), ev(40, false, 0)};
    S.replay.next = 3;                                         // the press at 20 was fed, its release was not: the macro holds
    g.p1.m_holdingButtons[1] = false;                          // the pause released it
    G::replayResync(&g);
    CHECK(G::holding(&g.p1));
    S.replay.next = 4;                                         // after the release the macro does not hold
    g.p1.m_holdingButtons[1] = true;                           // (a stale hold)
    G::replayResync(&g);
    CHECK(!G::holding(&g.p1));
    S.replay.next = 0;                                         // nothing fed yet
    g.p1.m_holdingButtons[1] = true;
    G::replayResync(&g);
    CHECK(!G::holding(&g.p1));
    S.replay.active = false;
    g.p1.m_holdingButtons[1] = true;
    G::replayResync(&g);                                       // no playback: nothing is touched
    CHECK(G::holding(&g.p1));
    S.replay = G::ReplayState{};
}

// ---- v0.4.13: the game's own actions and the real frames that pass while an analysis is under way ------------------------------------------------------------------------------
static void testTheLevelsActionsAreHeldBetweenSlicesAndOnlyThose() {
    FakeGame g;
    cocos2d::CCNode layer, deep, still, outside;
    for (auto* n : {&deep, &outside, &g.icon}) n->m_runningActions = 1;
    layer.m_children.m_items = {&deep, &still};
    g.m_children.m_items = {&layer};
    g.p1.m_children.m_items = {&g.icon};
    G::holdGameActions(&g);
    CHECK(deep.m_actionsPaused && g.icon.m_actionsPaused);        // below the level, and below the player
    CHECK(!still.m_actionsPaused && !outside.m_actionsPaused);    // nothing running / not part of the level (the progress window lives in the scene)
    G::holdGameActions(&g);                                       // twice in a row does no harm
    CHECK(deep.m_actionsPaused);
    G::releaseGameActions();
    CHECK(!deep.m_actionsPaused && !g.icon.m_actionsPaused);
    G::releaseGameActions();
}

// Wave challenge 11, 2026-12-25: the same macro passed in the real game and was refused by Analyze, or not, depending on where the analysis happened to give a frame back. Here a
// real frame of 50 ms (48 degrees of the icon) passes between two slices, as the director runs it. The real playback steps in frames and the manager moves before each.
static void testRealFramesBetweenSlicesDoNotChangeTheSilentReplay() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_hold_job_test");
    auto* am = cocos2d::CCDirector::get()->getActionManager();
    geode::Mod::stubStrings()["silent-step-mode"] = "update";
    geode::Mod::stubBools()["probe-enabled"] = false;
    const auto file = jobFile(1100);
    const auto shape = frameShape34();
    RealTrace real;
    {
        Rig r; r.game.spinPortalTick = 100;
        cocos2d::CCActionManager::animated() = {&r.game.icon};
        useUpdateStepping(r);
        S.trace = RealTrace{};
        S.frameShape = shape; S.frameDefault = 4;
        r.sim.useFrameShape(true);
        S.cfg.frameClock = 2;                                  // the real game: the manager moves once per display frame, before its steps
        auto rep = run(r.sim, macro({{5, 1}, {9, 0}}), full(), 1);
        CHECK(rep.end == F::Termination::LevelEnd);
        CHECK_EQ(r.game.spinShipTick, 101);                    // the portal is one tick late, because the icon has turned
        real.begin(file.macro.macroHash, file.level.levelId, file.level.name, 2);
        size_t g = 0; int left = shape[0];
        for (int t = 0; t <= rep.endTick; t++) {
            const bool last = --left == 0;
            int idx = real.beginCall(t, double(t), 1.f / 240.f, 1.f, last ? TraceFlag::LastTick : uint8_t(0), rep.samples[size_t(t)]);
            real.endCall(idx, double(t));
            if (last && g + 1 < shape.size()) left = shape[++g];
        }
        real.finish(TraceEnd::Completed);
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false; S.cfg = {};
    }
    struct Case { char const* name; bool perTickClock; char const* frames; bool wantRetry; };
    const Case cases[] = {
        {"one update() per tick, game clock per tick (an adopted set-up 1)", true, "off", false},
        {"default settings: the first try fails, the display frames with the recorded frame clock pass", false, "auto", true},
        {"display frames from the start", false, "always", false},
    };
    for (auto const& c : cases) {
        geode::Mod::stubStrings()["silent-frame-shape"] = c.frames;
        geode::Mod::stubBools()["silent-action-clock"] = c.perTickClock;
        FakeGame game; game.spinPortalTick = 100;
        cocos2d::CCActionManager::animated() = {&game.icon};
        game.p1.m_children.m_items = {&game.icon};
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        S.trace = real;
        G::FwSettings st = G::readFwSettings();
        st.minSliceMs = 0.0;                                   // every frame's budget is used up at once: the runs are cut into many slices
        int realFrames = 0;
        {
            G::FwAnalysisJob job(&game, file, st);
            while (!job.pump(0.0) && realFrames < 2000000) { am->update(0.05f); realFrames++; }
            CHECK(job.finished());
            CHECK(realFrames > 20);
            if (job.nothingMeasured()) std::printf("  refused (%s): %s\n", c.name, job.message().c_str());
            CHECK(!job.nothingMeasured());
            bool retried = false;
            for (auto const& l : job.proofLines()) if (l.find("With one update() call per tick the silent replay did not equal") != std::string::npos) retried = true;
            CHECK(retried == c.wantRetry);
        }
        CHECK(!game.icon.m_actionsPaused);                     // nothing stays frozen when the job is gone
        S.sim.end();
        S.frameShape.clear(); S.frameDefault = 1; S.frameMode = false;
    }
    cocos2d::CCActionManager::animated().clear();
    geode::Mod::stubStrings()["silent-step-mode"] = "auto";
    geode::Mod::stubStrings()["silent-frame-shape"] = "";
    geode::Mod::stubBools()["silent-action-clock"] = false;
    geode::Mod::stubBools()["probe-enabled"] = true;
    S.trace = RealTrace{};
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

// v0.4.17, Use Practice Mode: the snapshot is made and loaded by the real adapter (and Bridge.cpp loadSnapshotForSim).
static void testARunFromASnapshotIsTheSameAsTheRunFromTheStart() {
    Rig r;
    r.game.m_isPracticeMode = true;
    r.game.obstacles = {{700, 601, 700}};
    r.sim.environment();
    auto in = macro({{300, 1}, {310, 0}, {650, 1}, {660, 0}});
    auto a = full();
    a.captureTicks = {500};
    const auto base = run(r.sim, in, a, 1);
    CHECK(base.end == F::Termination::LevelEnd);
    CHECK(base.capturedTicks == std::vector<int>({500}));
    const long stepsBefore = r.game.stepsRun;
    auto b = full();
    b.startTick = 500;
    b.wantEndState = true;
    const auto from = run(r.sim, in, b, 2);
    CHECK(from.end == F::Termination::LevelEnd && from.endTick == base.endTick);
    CHECK_EQ(r.game.loads, 1L);
    CHECK_EQ(r.game.stepsRun - stepsBefore, long(base.endTick + 1 - 500));      // nothing before the snapshot is simulated
    CHECK_EQ(from.ticksSimulated, base.endTick + 1 - 500);
    CHECK(from.hashes == std::vector<uint64_t>(base.hashes.begin() + 500, base.hashes.end()));
    CHECK(from.endState != 0);
    CHECK_EQ(r.game.checkpoints.count(), 0u);                                    // the list is left empty
    // without Practice Mode there is no snapshot to make and none to load
    r.game.m_isPracticeMode = false;
    CHECK(run(r.sim, in, a, 3).capturedTicks.empty());
    CHECK(run(r.sim, in, b, 4).end == F::Termination::Invalid);
}

static void testTheJobStartsFromThePersonsCheckpointAndPutsItBack() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_practice_job_test");
    geode::Mod::stubBools()["probe-enabled"] = false;
    auto file = jobFile(1100);
    for (auto a : std::vector<std::array<int, 2>>{{600, 1}, {610, 0}, {800, 1}, {810, 0}}) {
        Event e; e.seq = uint32_t(file.macro.events.size()); e.tick = e.editedTick = a[0]; e.player = 0;
        e.type = a[1] ? EventType::Press : EventType::Release; e.source = "keyboard";
        file.macro.events.push_back(e);
    }
    file.macro.macroHash = computeMacroHash(file.macro);
    auto settings = [] {
        G::FwSettings st = G::readFwSettings();
        st.minSliceMs = 1000.0;
        st.tracePlayback = false;
        st.engine.baseline.requireRealPlayback = false;
        return st;
    };
    struct Result { long steps = 0, loads = 0; std::vector<F::WindowRecord> records; std::vector<std::string> proof; std::string tier, notice; };
    auto analyze = [&](bool toggle, bool practice, bool placed, float restoreError, int dieInPractice = -1) {
        geode::Mod::stubBools()["use-practice-mode"] = toggle;
        FakeGame game;
        game.m_isPracticeMode = practice;
        game.restoreError = restoreError;
        game.dieInPracticeAtTick = dieInPractice;
        FakeCheckpoint theirs;                                                  // placed by hand at tick 500
        theirs.m_gameState.m_levelTime = 500.0 / 240.0;
        theirs.player.m_position = {500.f, 20.f};
        theirs.m_player1Checkpoint = &theirs.player;
        if (placed) game.checkpoints.addObject(&theirs);
        S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
        Result out;
        {
            G::FwAnalysisJob job(&game, file, settings());
            out.notice = job.practiceNotice();
            pumpJob(job);
            CHECK(job.finished() && !job.nothingMeasured());
            out.proof = job.proofLines();
            job.releaseGame(true);
            const auto saved = job.takeFile();
            CHECK(saved.fw && saved.fw->complete);
            if (saved.fw) { out.records = saved.fw->records; out.tier = saved.fw->header.snapshotTier; }
        }
        // the person's list is the game's list again, with their checkpoint in it
        CHECK(game.m_checkpointArray == &game.checkpoints);
        if (placed && toggle && practice) CHECK(game.checkpoints.count() == 1u && game.checkpoints.lastObject() == &theirs);
        CHECK_EQ(game.m_isPracticeMode, practice);
        out.steps = game.stepsRun;
        out.loads = game.loads;
        S.sim.end();
        return out;
    };
    auto says = [](std::vector<std::string> const& lines, char const* what) {
        for (auto const& l : lines) if (l.find(what) != std::string::npos) return true;
        return false;
    };

    const Result off = analyze(false, true, true, 0.f);
    CHECK(off.notice.empty() && off.loads == 0 && off.tier == "L0" && !says(off.proof, "Practice start") && !says(off.proof, "Use Practice Mode"));
    const Result on = analyze(true, true, true, 0.f);
    CHECK(on.loads > 0 && on.tier == "practice-checkpoint");
    CHECK(says(on.proof, "Automatic checkpoints:"));
    CHECK(on.steps < off.steps);
    CHECK(off.records.size() > on.records.size() && !on.records.empty());
    for (auto const& w : on.records) {
        CHECK(w.tick >= 500);
        bool same = false;
        for (auto const& v : off.records)
            if (v.input == w.input) same = v.status == w.status && v.effective == w.effective && v.raw == w.raw && v.progress == w.progress && v.tick == w.tick;
        CHECK(same);
    }
    // a restore that is off by one unit is noticed, the trials start at 0% and the windows are the same
    const Result bad = analyze(true, true, true, 1.f);
    CHECK(bad.tier == "L0" && says(bad.proof, "still started at 0%"));
    CHECK_EQ(bad.records.size(), on.records.size());
    for (size_t i = 0; i < bad.records.size() && i < on.records.size(); i++) CHECK(bad.records[i].effective == on.records[i].effective);
    // Practice Mode off, or no checkpoint of the person's: the whole level, from automatic checkpoints
    for (const bool practice : {false, true}) {
        const Result none = analyze(true, practice, !practice, 0.f);
        CHECK(none.loads > 0 && none.tier == "practice-checkpoint");
        CHECK_EQ(none.records.size(), off.records.size());
        CHECK(none.steps < off.steps);
        CHECK(none.notice.find("automatically") != std::string::npos);
    }
    // the mod's real default, "leave Practice Mode" on: the option still gets its checkpoints
    geode::Mod::stubBools()["silent-practice-off"] = true;
    const Result def = analyze(true, false, false, 0.f);
    CHECK(def.loads > 0 && def.tier == "practice-checkpoint");
    CHECK(!S.practiceForced);
    // the baseline does not pass in Practice Mode: measured without it, from 0%, and said
    const Result dropped = analyze(true, false, false, 0.f, 700);
    CHECK_EQ(dropped.loads, 0L);
    CHECK(dropped.tier == "L0" && says(dropped.proof, "did not pass with Practice Mode on"));
    CHECK_EQ(dropped.records.size(), off.records.size());
    geode::Mod::stubBools()["silent-practice-off"] = false;
    geode::Mod::stubBools()["use-practice-mode"] = false;
    geode::Mod::stubBools()["probe-enabled"] = true;
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

<<<<<<< HEAD
// Merge of 0.4.17 into 0.5.0: Verify is the baseline gate only. With Use Practice Mode on it loads no checkpoint and the person's own list is untouched.
static void testVerifyDoesNotUsePracticeModeAndKeepsTheCheckpoints() {
    auto& S = G::State::get();
    auto dir = scratchDir("gdfwr_practice_verify_test");
    geode::Mod::stubBools()["probe-enabled"] = false;
    geode::Mod::stubBools()["use-practice-mode"] = true;
    FakeGame game;
    game.m_isPracticeMode = true;
    FakeCheckpoint theirs;
    theirs.m_gameState.m_levelTime = 500.0 / 240.0;
    theirs.player.m_position = {500.f, 20.f};
    theirs.m_player1Checkpoint = &theirs.player;
    game.checkpoints.addObject(&theirs);
    S.sim.begin(); S.stepMode = G::StepMode::Direct; S.cfg = {}; S.cfgBase = {};
    {
        G::FwSettings st = G::readFwSettings();
        st.minSliceMs = 1000.0;
        st.tracePlayback = false;
        st.engine.baseline.requireRealPlayback = false;
        st.engine.baselineOnly = true;
        G::FwAnalysisJob job(&game, jobFile(1100), st);
        CHECK(job.practiceNotice().empty());
        CHECK(!S.practiceForced);
        pumpJob(job);
        CHECK(job.finished());
        job.releaseGame(true);
    }
    CHECK_EQ(game.loads, 0L);
    CHECK(game.m_checkpointArray == &game.checkpoints);
    CHECK(game.checkpoints.count() == 1u && game.checkpoints.lastObject() == &theirs);
    S.sim.end();
    geode::Mod::stubBools()["use-practice-mode"] = false;
    geode::Mod::stubBools()["probe-enabled"] = true;
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(dir);
}

int main() {
    testVerifyDoesNotUsePracticeModeAndKeepsTheCheckpoints();
=======
int main() {
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    testARunFromASnapshotIsTheSameAsTheRunFromTheStart();
    testTheJobStartsFromThePersonsCheckpointAndPutsItBack();
    testEnvironment();
    testPlatformerIsRefusedBeforeAnyRestart();
    testBaselineTraceConventions();
    testTheGamesOwnEndFlag();
    testDeath();
    testHorizonAndLimits();
    testRejoin();
    testPhysicsHashIsNotTheHeldFlag();
    testPhysicsWindow();
    testRouteEvents();
    testASecondPlayerThatAppearsGetsItsModeInTheRoute();
    testSlicingGivesTheSameReport();
    testAnAbandonedRunLeavesNothingBehind();
    testAnInexactStepIsInvalidAndSaysWhy();
    testDisplayFrameSteppingSeesThePerFrameBookkeepingOfTheRealGame();
    testDisplayFrameSteppingKeepsDeathsInputsAndSlicing();
    testDisplayFrameSteppingIsOnlyUsedWhereItCanBe();
    testEngineBaselineInDisplayFramesGivesTheSameWindowsOnAFrameIndependentGame();
    testTheJobTriesDisplayFramesWhenOneStepPerCallDoesNotEqualTheRealPlayback();
    testEngineMeasuresAWindowThroughTheRealAdapter();
    testConfirmationProtectsAgainstAHashThatMissesState();
    testAnUnchangedPrefixGivesTheSameReportWithOrWithoutTheHint();
    testTheEngineMeasuresTheSameWithAndWithoutPrefixHints();
    testTheClockIsReadEvery64TicksAndEveryCallMovesTheRunOn();
    testRepeatsAreOnlyDroppedWhenTheOptionIsOnAndTheLevelHasNoRandomTrigger();
    testProbeDumpHasTheCollisionMachineryAndLeavesOutTheRest();
    testProbeModsTextListsTheModsAndTheHooksOfTheOtherOnes();
    testProbeRealRecorderKeepsItsWindowAndTheTicksBeforeADeath();
    testProbeFindsTheSetUpThatReproducesARealDeath();
    testProbeAdoptionRespectsItsSettingAndNeverAdoptsWithoutARealDeath();
    testProbeUsesTheRecordingOfTheRealPlaybackOnlyForTheSameMacro();
    testProbeKnobsAreAppliedAndAWarmUpThatMovesTheLevelIsRefused();
    testSimulatedRestartsAndTheFinalRestartAreNotAttempts();
    testTheGameLockAppliesAnAdoptedSetUpAndTheSetUpTextSaysSo();
    testProbeVariantTable();
    testTheGameClockSetUpsMoveTheManagerInTheRealOrder();
    testTheHiddenStateIsReadAndNeverComparedByTheGate();
    testTheJobTriesDisplayFramesWhenTheFirstTryDiesAndSaysSoWhenBothWaysFail();
    testTheProbeComparesWithTheRealPlaybackThatFinishedTheLevelAndAdoptsTheSetUpThatEqualsIt();
    testTheRealRecorderTakesASecondWindowAroundOneTick();
    testASavePointKeepsTheFinishedWindowsAfterOneMorePump();
    testTheJobRunsTheGridTestFromItsSettings();
    testTheAntiCheatCheckIsMarkedAsPassedAndNoHazardStaysHidden();
    testTheAntiCheatKnobIsReadFromTheSettingAndNamedInTheSetUp();
    testForeignButtonChangesAreDroppedWhileTheGameIsOurs();
    testTheAnalysisFeedsItsInputsAsOwnButtonsAndTheGameLockCountsTheDroppedOnes();
    testResumingDuringAPlaybackPutsTheMacrosHoldBack();
    testTheLevelsActionsAreHeldBetweenSlicesAndOnlyThose();
    testRealFramesBetweenSlicesDoNotChangeTheSilentReplay();
    std::printf("\n%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
