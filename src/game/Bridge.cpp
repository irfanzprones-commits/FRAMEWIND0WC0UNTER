// The ONLY place that reads game internals (implementation of Bridge.hpp).
// If a binding differs on your SDK, fix it here. Every line marked [BINDING] depends on a Geode / GD 2.2081 member or
// function name. Checked against geode-sdk/bindings (2.2081) and Geode v5.11.2.
//
// NOTE: the hook classes ($modify) live in Hooks.cpp. This file must NOT contain them (an earlier copy of Hooks.cpp was
// saved here by mistake, which left every function below undefined and broke the link step).
#include "Bridge.hpp"

#include <Geode/Geode.hpp>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <vector>

#include "Hidden.hpp"
#include "core/Util.hpp"

using namespace geode::prelude;

namespace gdfwr::game {
namespace {

// Random trigger (1912) and Advanced random trigger (2068). [BINDING] object ids
constexpr int kRandomTriggerId = 1912;
constexpr int kAdvancedRandomTriggerId = 2068;

// 2.2081: PlayerObject::m_holdingButtons is a map<int, bool> keyed by PlayerButton (Jump = 1), NOT an array. [BINDING]
bool heldIn(PlayerObject* p, int button) {
    if (!p) return false;
    auto it = p->m_holdingButtons.find(button);
    return it != p->m_holdingButtons.end() && it->second;
}

// Player 2 only takes part in 2-player levels and in dual mode; otherwise it is ignored everywhere (hash, sample, hold).
bool player2Active(GJBaseGameLayer* l) { return isTwoPlayer(l) || l->m_gameState.m_isDualMode; }

template <class T>
uint64_t mix(uint64_t h, T v) { return gdfwr::hashPod(h, v); }
uint64_t mixReal(uint64_t h, double v) {
    if (v == 0.0) v = 0.0;  // -0.0 and +0.0 are the same state
    return gdfwr::hashPod(h, v);
}

// withHeld = false: the PHYSICS hash (everything of the player except the held-button flag). A press that has not acted yet changes the held flag and nothing
// else, so the physics hash is what tells when a press first changes the player (analysis/Search.hpp, raw windows). The 12 other flags keep their bits.
uint64_t hashPlayer(uint64_t h, PlayerObject* p, bool withHeld = true) {
    if (!p) return mix(h, uint8_t(0));
    h = mix(h, uint8_t(1));
    h = mixReal(h, p->getPositionX());
    h = mixReal(h, p->getPositionY());
    h = mixReal(h, p->m_yVelocity);
    h = mixReal(h, p->m_playerSpeed);
    h = mixReal(h, p->m_gravityMod);
    uint32_t f = 0;
    int bit = 0;
    for (bool b : {p->m_isUpsideDown, p->m_isSideways, p->m_isShip, p->m_isBird, p->m_isBall, p->m_isDart, p->m_isRobot,
                   p->m_isSpider, p->m_isSwing, p->m_isOnGround, p->m_isDashing, p->m_isGoingLeft}) {
        if (b) f |= 1u << bit;
        bit++;
    }
    if (withHeld && heldIn(p, kJump)) f |= 1u << bit;
    return mix(h, f);
}

void setHeld(PlayerObject* p, bool on) {
    if (p) p->m_holdingButtons[kJump] = on;
}

}  // namespace

// ---- tick / input ------------------------------------------------------------------------------------------------------------

// [BINDING] m_gameState.m_levelTime: seconds of level time. One tick = 1/240 s (Part 1, 2.4).
int tickOf(GJBaseGameLayer* l) {
    if (!l) return 0;
    return int(std::llround(l->m_gameState.m_levelTime * double(gdfwr::kTps)));
}

// [BINDING] PlayerObject::m_holdingButtons[Jump]
bool holding(PlayerObject* p) { return heldIn(p, kJump); }

// v0.4.8 [BINDING] PlayerObject::m_isShip, m_isDart (the wave). In these modes the player is steered by the button being DOWN, so the state that a pause released is more than a
// flag: the mode keeps its own idea of "holding". The tap modes (cube, ball, ufo, robot, spider, swing) act on the press itself and are not touched.
bool holdMode(PlayerObject* p) { return p && (p->m_isShip || p->m_isDart); }

// [BINDING] GJBaseGameLayer::m_levelSettings->m_twoPlayerMode
bool isTwoPlayer(GJBaseGameLayer* l) { return l && l->m_levelSettings && l->m_levelSettings->m_twoPlayerMode; }

// What the game really holds right now. In a 1-player level player 2 is not observed: `implied` is passed through, so
// the session never reports a missed event for a player that cannot receive input.
Hold holdState(GJBaseGameLayer* l, Hold implied) {
    Hold h = implied;
    if (!l) return h;
    h[0] = holding(l->m_player1) ? 1 : 0;
    if (isTwoPlayer(l)) h[1] = holding(l->m_player2) ? 1 : 0;
    return h;
}

// Makes the held state equal to `want` WITHOUT pushing a new press (a checkpoint load does not restore it). [BINDING]
void syncHold(PlayLayer* pl, Hold want) {
    if (!pl) return;
    setHeld(pl->m_player1, want[0] != 0);
    if (isTwoPlayer(pl)) setHeld(pl->m_player2, want[1] != 0);
}

// Part 5, step 1: "step the physics loop directly". One call = one tick, no rendering. How the game is advanced depends on
// State::stepMode, which calibrateStepper picks at the start of every verification (see below).
// [BINDING] processCommands(dt, isHalfTick, isLastTick) + PlayLayer::checkForEnd(), or GJBaseGameLayer::update(dt)
//
// v0.3.3 (Phase 3). The report on a 120-frame-perfect jump showed that the silent replay's player was ONE step behind from the first tick
// (x 0 where the real game had 1.0465) and TWO steps behind by tick 247, while its height (y, yVel) was equal at every tick. Inputs are applied by
// tick index, so a step that the game did not take is invisible vertically, but it shifts the whole jump against the spike: the macro that passes in
// normal playback died at the spike in the silent replay. The old rule below hid exactly that: when a call of update() did not move the level clock
// (a call that takes no step does not), the mod moved the clock itself, so the tick counter went on while the physics did not. Now:
//  1. before every update() call the two leftovers that can make it take no step are cleared (OPTIONAL bindings, see normaliseUpdateState);
//  2. a call that moved neither the level clock nor the player took no step: it is made AGAIN (at most kStepRetries times), so one tick is one
//     real step. A call that moved the player is never repeated (the step WAS taken; this build keeps its clock somewhere else);
//  3. only when nothing helps the mod moves the clock itself, as before, and the tick is counted as "forced" in the report.
// Setting "silent-step-fix" off = the v0.3.2 behaviour (no clearing, no repeat).
namespace {
constexpr int kStepRetries = 4;
constexpr float kWarmupDt = 0.0005f;   // v0.4.4: 0.12 of a step: update() rounds it to no step (the clock and the player are checked afterwards)

// [BINDING, optional] GJBaseGameLayer::m_extraDelta (the leftover of the quantised frame time that update() carries to the next call) and
// m_resumeTimer (the game waits that long after a resume / restart before it advances). With dt = exactly one step a leftover of more than half a
// step, or a timer above zero, makes update() run NO step (dt 0). The generic lambda makes both members optional: an SDK without them (or with them
// private) compiles to nothing, with no error.
void normaliseUpdateState(PlayLayer* pl) {
    [&](auto* l) {
        if constexpr (requires { l->m_extraDelta = 0; }) l->m_extraDelta = 0;
        if constexpr (requires { l->m_resumeTimer = 0; }) l->m_resumeTimer = 0;
    }(pl);
}

// v0.4.4: the set-ups of SilentCfg that act before a step. Each is an OPTIONAL binding (a member / function that the SDK does not have compiles to nothing).
// Only the probe (Probe.cpp) switches them on, and only a set-up that made the silent replay die where a REAL playback died is ever kept (FwJob.cpp).
void applyStepKnobs(PlayLayer* pl, float dt) {
    auto const& c = State::get().cfg;
    if (c.forceDamage) [&](auto* l) { if constexpr (requires { l->m_ignoreDamage = false; }) l->m_ignoreDamage = false; }(pl);
    if (c.resetActive) [&](auto* l) { if constexpr (requires { l->m_resetActiveObjects = true; }) l->m_resetActiveObjects = true; }(pl);
    if (c.visEachTick) [&](auto* l) {
        if constexpr (requires { l->preUpdateVisibility(dt); l->updateVisibility(dt); }) { l->preUpdateVisibility(dt); l->updateVisibility(dt); }
    }(pl);
}
}  // namespace

// v0.3.7 (silent replay set-up "actionClock"). The real playback runs in REAL time: one tick is 1/240 s of wall-clock time, so everything in the game that
// is driven by the clock of the game loop (delayed callbacks, tweens such as the size change of a player, timed fades) happens at the tick that matches its
// duration. The silent replay runs thousands of ticks per display frame, so none of that advances between two ticks. This advances the game's action manager
// (the one that runs those actions) by exactly one tick of time after every simulated tick. It is only done while a calibration asks for it (State::cfg).
struct ActionManagerAccess : cocos2d::CCActionManager {
    static void tick(cocos2d::CCActionManager* am, float dt) {
        auto fn = &ActionManagerAccess::update;
        (am->*fn)(dt);
    }
};

// v0.4.13 (see Bridge.hpp). Only the public calls of cocos2d-x are used: the manager's table of targets cannot be read in the real SDK (the probe file of 2026-12-25 says so).
namespace {
std::vector<geode::Ref<cocos2d::CCNode>> s_heldActions;   // the nodes that holdGameActions paused; the Ref keeps one that leaves the level alive until it is released
}

void releaseGameActions() {
    auto* dir = CCDirector::get();
    auto* am = dir ? dir->getActionManager() : nullptr;
    if (am)
        for (auto& n : s_heldActions) am->resumeTarget(n.data());
    s_heldActions.clear();
}

void holdGameActions(PlayLayer* pl) {
    releaseGameActions();
    auto* dir = CCDirector::get();
    auto* am = dir ? dir->getActionManager() : nullptr;
    if (!am || !pl) return;
    // the whole level, and the players by name as well (pausing a node twice does no harm)
    std::vector<cocos2d::CCNode*> stack{pl, pl->m_player1, pl->m_player2};
    while (!stack.empty()) {
        cocos2d::CCNode* node = stack.back();
        stack.pop_back();
        if (!node) continue;
        [&](auto* n) {
            bool running = true;
            if constexpr (requires { n->numberOfRunningActions(); }) running = n->numberOfRunningActions() > 0;
            if (running) {
                am->pauseTarget(n);
                s_heldActions.emplace_back(n);
            }
            if constexpr (requires { n->getChildren(); }) {
                if (auto* children = n->getChildren())
                    for (auto* c : CCArrayExt<cocos2d::CCNode*>(children)) stack.push_back(c);
            }
        }(node);
    }
}

// v0.4.12: moves the director's action manager by `dt` seconds (the scheduler does this once per display frame, before the layer's update)
static void advanceManager(double dt) {
    auto& S = State::get();
    if (!(dt > 0.0)) return;
    S.actionTime += dt;
    auto* dir = CCDirector::get();
    if (!dir) return;
    if (auto* am = dir->getActionManager()) ActionManagerAccess::tick(am, float(dt));
}
static void advanceActionClock() {
    State::get().actionTicks++;
    advanceManager(kStep);
}
// v0.4.12: the real playback's display frames, copied from its trace when a frame-clock set-up needs them (only when the trace changed).
static void frameClockPrepare() {
    auto& S = State::get();
    const size_t key = S.trace.calls.size() * 1000003u + S.trace.frameDt.size() + size_t(S.trace.macroHash);
    if (key == S.frameClockKey && S.frameClockKey != 0) return;
    S.frameClockKey = key;
    S.frameDts = S.trace.frameDt;
    S.groupFrame = gdfwr::frameOfGroups(S.trace);
}
// The time that the real game gave the manager up to and including the display frame of this group: the dt of every frame since the last group, this one included.
// mode 1: 1/60 s per frame, 2 and 3: the recorded dt. Frames beyond the recorded ones count as the last recorded dt (1/60 s without any).
static double frameClockTime(int mode, size_t group) {
    auto& S = State::get();
    uint32_t to = group < S.groupFrame.size() ? S.groupFrame[group] : S.framePos;
    if (to < S.framePos) to = S.framePos;
    double t = 0;
    for (uint32_t f = S.framePos; f <= to; f++) {
        double d = 1.0 / 60.0;
        if (mode != 1 && !S.frameDts.empty()) d = double(S.frameDts[std::min<size_t>(f, S.frameDts.size() - 1)]);
        t += d;
    }
    S.framePos = to + 1;
    return t;
}
void stepTick(PlayLayer* pl) {
    if (!pl) return;
    auto& S = State::get();
    double before = pl->m_gameState.m_levelTime;
    float x0 = playerX(pl);
    const float warpBefore = pl->m_gameState.m_timeWarp;   // v0.3.7: for the length-of-step check below (a time warp trigger changes the length of a step)
    int calls = 0;
    if (S.cfg.clockBefore && !S.sim.dead && !S.sim.done) advanceActionClock();   // v0.4.12: the manager moves BEFORE the step, as the scheduler does it before the layer's update()
    if (S.stepMode == StepMode::Update) {
        // update(dt) runs round(dt * 60 * 4 / min(timeWarp, 1)) physics steps: with dt = 1/240 that is exactly one (timeWarp >= 1).
        float tw = pl->m_gameState.m_timeWarp;
        float dt = float(kStep) * (tw > 0.f && tw < 1.f ? tw : 1.f);
        // A repeat is only decided where the clock test is reliable: the game moves the clock itself in this way of stepping (calibrateStepper) and the
        // time warp is 1 (at another time warp one step moves the clock by a fraction of a step).
        int maxCalls = (S.stepFix && S.stepOwnClock && std::fabs(tw - 1.f) < 1e-4f) ? 1 + kStepRetries : 1;
        while (true) {
            if (S.stepFix) normaliseUpdateState(pl);
            applyStepKnobs(pl, dt);
            pl->update(dt);
            calls++;
            if (pl->m_gameState.m_levelTime >= before + kStep * 0.5) break;                          // the game took its step and moved the clock
            if (calls >= maxCalls || S.sim.dead || S.sim.done || pl->m_levelEndAnimationStarted) break;
            if (std::fabs(playerX(pl) - x0) > 1e-6f) { S.stepOwnClock = false; break; }              // it MOVED the player: the step was taken, the clock is kept elsewhere
        }
    } else {
        applyStepKnobs(pl, float(kStep));
        pl->processCommands(float(kStep), false, true);
        calls = 1;
    }
    // The tick counter is the game's level time. If no call moved it (this build advances it somewhere else, or every repeat failed),
    // advance it here so that tickOf() still goes up by exactly one per step. Such a tick is reported as "forced": it is only as exact as the game's
    // own step was.
    bool forced = pl->m_gameState.m_levelTime < before + kStep * 0.5;
    StepInfo& info = S.lastStep;
    info.advTicks = (pl->m_gameState.m_levelTime - before) * double(gdfwr::kTps);
    info.calls = calls;
    info.forced = forced && !S.sim.dead && !S.sim.done;   // the step in which the player dies / the level ends is not a lost step, whatever the clock did
    // v0.3.7: a call that moved the clock by something else than ONE tick took a step that was not 1/240 s long (a TPS / physics bypass, or two steps in one
    // call). Only judged at time warp 1, where one step is exactly one tick; the step in which the player dies / the level ends is not judged.
    info.clockBad = !forced && !S.sim.dead && !S.sim.done && std::fabs(warpBefore - 1.f) < 1e-4f && std::fabs(info.advTicks - 1.0) > 2e-3;
    if (forced) pl->m_gameState.m_levelTime = before + kStep;
    info.dx = playerX(pl) - x0;
    S.stepStats.note(int(std::llround(before * double(gdfwr::kTps))), info);
    if (S.cfg.actionClock && !S.sim.dead && !S.sim.done) advanceActionClock();   // v0.3.7
    if (S.sim.dead) return;                              // a death in this tick wins over the end of the level
    if (S.stepMode == StepMode::Direct) pl->checkForEnd();  // the end test normally lives in postUpdate, which Direct does not run
}

// v0.4.4 (probe only). Not used by any analysis: it is one of the probe's measurements (the inputs come from inside the game's loop, as in a real playback).
void stepFed(PlayLayer* pl, int steps) {
    if (!pl || steps < 1) return;
    normaliseUpdateState(pl);
    const float tw = pl->m_gameState.m_timeWarp;
    const float dt = float(kStep) * float(steps) * (tw > 0.f && tw < 1.f ? tw : 1.f);
    applyStepKnobs(pl, dt);
    pl->update(dt);
}

// v0.4.9. The display frame that is running now (null = none): the hooks fill it (simPre / simPost).
namespace {
FrameRun* s_frame = nullptr;
}

// One display frame of the silent run: `fr.n` steps in ONE update() call, with the same preparations as stepTick (leftovers cleared, set-up knobs). The hooks record each step.
void stepFrame(PlayLayer* pl, FrameRun& fr) {
    if (!pl || fr.n < 1) return;
    auto& S = State::get();
    fr.ticks.assign(size_t(fr.n), FrameTick{});
    fr.steps = 0;
    fr.missed = 0;
    fr.clockBefore = pl->m_gameState.m_levelTime;
    const float tw = pl->m_gameState.m_timeWarp;
    const float dt = float(kStep) * float(fr.n) * (tw > 0.f && tw < 1.f ? tw : 1.f);   // as stepTick / stepFed: update(dt) runs round(dt * 240 / min(timeWarp, 1)) steps
    normaliseUpdateState(pl);
    applyStepKnobs(pl, dt);
    // v0.4.12: the game's clock in the real order: the display frame's dt goes to the action manager BEFORE the layer's update() (mode 1, 2), or after it (mode 3, a control)
    const int fc = S.cfg.frameClock;
    const size_t group = S.frameGroupIdx++;
    if (fc != 0) frameClockPrepare();
    if (fc == 1 || fc == 2) advanceManager(frameClockTime(fc, group));
    s_frame = &fr;
    pl->update(dt);
    s_frame = nullptr;
    if (fc == 3) advanceManager(frameClockTime(fc, group));
    fr.clockAfter = pl->m_gameState.m_levelTime;
}

void simPost(PlayLayer* pl) {
    if (!s_frame || !pl) return;
    auto& S = State::get();
    FrameRun& fr = *s_frame;
    const int i = S.sim.curTick - fr.first;
    if (i < 0 || i >= fr.n) return;
    FrameTick& ft = fr.ticks[size_t(i)];
    ft.post = true;
    ft.route = routeSnapshot(pl);
    ft.dead = S.sim.dead;
}

bool stepWasInexact() {
    auto& S = State::get();
    return S.stepClockOk && (S.lastStep.forced || S.lastStep.clockBad);
}

// ---- end of the level (our own simulation) ------------------------------------------------------------------------------------

float playerX(PlayLayer* pl) { return pl && pl->m_player1 ? pl->m_player1->getPositionX() : 0.f; }

// [BINDING] GJBaseGameLayer::m_endPortal (EndPortalObject*). Every 2.2 level has one; if the member is empty the portal is looked
// for among the level objects once per run. 0 = not available.
namespace {
PlayLayer* s_portalFor = nullptr;
bool s_portalScanned = false;
float s_portalX = 0.f;
}
float endPortalX(PlayLayer* pl) {
    if (!pl) return 0.f;
    if (pl->m_endPortal) return pl->m_endPortal->getPositionX();
    if (s_portalFor != pl) { s_portalFor = pl; s_portalScanned = false; }
    if (!s_portalScanned) {
        s_portalScanned = true;
        s_portalX = 0.f;
        if (pl->m_objects) {
            for (auto* obj : CCArrayExt<GameObject*>(pl->m_objects)) {
                if (obj && typeinfo_cast<EndPortalObject*>(obj)) { s_portalX = obj->getPositionX(); break; }
            }
        }
    }
    return s_portalX;
}

// [BINDING] GJBaseGameLayer::m_levelEndAnimationStarted. The game sets it when the end animation starts.
void clearEndFlags(PlayLayer* pl) {
    if (pl) pl->m_levelEndAnimationStarted = false;
}

// Three tick-driven signs that the player has reached the end of the level alive. The first one that shows up wins; the same
// rule is used by the verification pass and by every shifted run, so both always agree on where the level ends.
//  1. State::sim.done: our hook of PlayLayer::playEndAnimationToPos / levelComplete saw the end (set by the caller, not here).
//  2. The game's own "end animation started" flag.
//  3. Position: the player is at or beyond the end portal. Only trusted when the portal really lies ahead of the start
//     (a portal that is not placed yet sits at x = 0 and must never end a run at tick 0).
char const* levelEndReason(PlayLayer* pl, float startX) {
    if (!pl) return nullptr;
    if (pl->m_levelEndAnimationStarted) return "end animation";
    float ex = endPortalX(pl);
    if (ex > startX + 120.f && playerX(pl) >= ex) return "end portal";
    return nullptr;
}

// ---- what killed the player in our own run (v0.2.1) -----------------------------------------------------------------------------
// [BINDING, optional] PlayLayer::m_anticheatSpike. The generic lambda makes the member optional: where the SDK has no such member (or it
// cannot be compared with a GameObject*) the requires-expression is false and the answer is simply "no", with no compile error.
bool isAnticheatSpike(PlayLayer* pl, GameObject* obj) {
    return [&](auto* l) -> bool {
        if constexpr (requires { l->m_anticheatSpike == obj; }) return l && obj && l->m_anticheatSpike == obj;
        else return false;
    }(pl);
}

// v0.4.5 [BINDING, optional] PlayLayer::m_damageVerified. The game's anti-cheat check: until it is true the game puts m_anticheatSpike on the player in every tick and
// calls destroyPlayer with it; the game's own destroyPlayer answers that call by recording that the damage works (it does NOT kill) and from then on the spike is left
// where it was. The probe of 0.4.4 showed exactly that difference: a real playback has damageVerified = 1 and the spike parked at x = 0, the silent replay (which swallowed
// the call) had damageVerified = 0 for the whole run and the spike on the player in every tick. Returns whether the member exists (and was set).
bool markDamageVerified(PlayLayer* pl) {
    return [&](auto* l) -> bool {
        if constexpr (requires { l->m_damageVerified = true; }) {
            if (!l) return false;
            l->m_damageVerified = true;
            return true;
        } else {
            return false;
        }
    }(pl);
}

namespace {
void noteKiller(PlayerObject* player, GameObject* obj) {
    auto& k = State::get().sim;
    k.killerSeen = true;
    k.killerHasObject = obj != nullptr;
    k.killerId = obj ? int(obj->m_objectID) : 0;
    k.killerX = obj ? obj->getPositionX() : 0.f;
    k.killerY = obj ? obj->getPositionY() : 0.f;
    k.killedX = player ? player->getPositionX() : 0.f;
    k.killedY = player ? player->getPositionY() : 0.f;
}

void noteIgnoredAnticheat(PlayLayer* pl, bool marked) {
    static int s_logged = 0;
    if (s_logged++ >= 5) return;   // the first few are enough for the log
    log::info("GDFWR: no death for a destroyPlayer call made with the game's anti-cheat spike (tick {}, player x {:.0f}, check marked as passed: {})", tickOf(pl), playerX(pl),
              marked ? "yes" : "no");
}

// More calls than a real playback ever makes (the spike that is parked at the start touches the player for a few ticks, no more): the spike is still on the player
// although the check was marked as passed. Then it can hide real hazards from the silent replay, and the person must be told once.
constexpr int kAnticheatCallsTooMany = 64;
void noteAnticheatStillActive(int calls) {
    static bool s_warned = false;
    if (s_warned) return;
    s_warned = true;
    log::warn("GDFWR: the game's anti-cheat spike was hit {} times in one silent run although the check was marked as passed: it is still on the player in every tick and can hide "
              "real spikes (windows too wide). Please send the probe file (setting \"Probe\") of this level.", calls);
}
}  // namespace

void simDestroyPlayer(PlayLayer* pl, PlayerObject* player, GameObject* obj) {
    auto& S = State::get();
    if (isAnticheatSpike(pl, obj)) {
        S.sim.ignoredAnticheat++;
        // v0.4.5: what the game's own destroyPlayer does with this call in a real playback: it records that the damage works (no death). Without that the game asks again in
        // every tick and the spike on the player hides the hazards behind it (see SilentCfg::verifyAnticheat).
        const bool marked = S.cfg.verifyAnticheat && markDamageVerified(pl);
        noteIgnoredAnticheat(pl, marked);
        if (S.cfg.verifyAnticheat && S.sim.ignoredAnticheat == kAnticheatCallsTooMany) noteAnticheatStillActive(S.sim.ignoredAnticheat);
        return;
    }
    if (!S.sim.dead) { noteKiller(player, obj); S.sim.hookTick = tickOf(pl); }   // the FIRST call of the tick is the one that is reported
    S.sim.dead = true;
    S.sim.diedMask |= (pl && player == pl->m_player2 && player != pl->m_player1) ? 2 : 1;
}

// v0.4.3 (measurement only): the same words for a death during a REAL playback, taken from the arguments of the game's own destroyPlayer call.
std::string describeKill(PlayerObject* player, GameObject* obj) {
    char b[240];
    const float px = player ? player->getPositionX() : 0.f, py = player ? player->getPositionY() : 0.f;
    if (!obj) std::snprintf(b, sizeof b, "Killed by: no object at all (destroyPlayer was called without one); player at (%.0f, %.0f).", px, py);
    else std::snprintf(b, sizeof b, "Killed by: object id %d at (%.0f, %.0f); player at (%.0f, %.0f).", int(obj->m_objectID), obj->getPositionX(), obj->getPositionY(), px, py);
    return b;
}

void simPre(PlayLayer* pl, int tick) {
    auto& S = State::get();
    S.sim.curTick = tick;
    if (s_frame && pl) {   // v0.4.9: a silent display frame: the state at the START of this tick, before its inputs (the moment at which the real playback's trace is taken)
        FrameRun& fr = *s_frame;
        fr.steps++;
        const int i = tick - fr.first;
        if (i >= 0 && i < fr.n) {
            FrameTick& ft = fr.ticks[size_t(i)];
            ft.tick = tick;
            ft.pre = true;
            if (fr.wantSample) ft.sample = sampleOf(pl, fr.wantExt && hiddenWanted(tick));
            if (tick >= fr.hashFrom) ft.hash = stateHash(pl);
            if (fr.physFrom >= 0 && tick >= fr.physFrom && tick <= fr.physTo) ft.physHash = physicsHash(pl);
        } else {
            fr.missed++;
        }
    }
    if (!S.feed.on || !pl) return;
    auto& F = S.feed;
    while (F.next < F.events.size() && F.events[F.next].tick <= tick) {
        auto const& e = F.events[F.next++];
        OwnButton own;   // v0.4.5: the macro's own input: the handleButton hook lets it through
        pl->handleButton(e.press, gdfwr::kJump, e.player == 0);   // [BINDING] as in feedReplay
    }
}

std::string killerText() {
    auto const& k = State::get().sim;
    if (!k.killerSeen) return {};
    char b[240];
    if (!k.killerHasObject)
        std::snprintf(b, sizeof b, "Killed by: no object at all (destroyPlayer was called without one); player at (%.0f, %.0f).", k.killedX, k.killedY);
    else
        std::snprintf(b, sizeof b, "Killed by: object id %d at (%.0f, %.0f); player at (%.0f, %.0f).", k.killerId, k.killerX, k.killerY, k.killedX, k.killedY);
    return b;
}

// ---- is the silent simulation really running? ----------------------------------------------------------------------------------
// The most damaging failure of all: the simulated player does not move (or does not move like in the real game), so the run
// neither dies nor ends and every verification says "did not reach the end". Before a verification the level is restarted and
// run for a while WITHOUT clicks in each way of stepping; the way that moves the player is used. Direct and Update are both
// the game's own code. v0.3.3: the probe also measures HOW EXACTLY a way of stepping steps: every tick must move the player by the same
// x step. A tick in which it hardly moved is a step that was lost (the symptom of the report on a 120-frame-perfect jump), a tick in
// which it moved twice as far a step too many. The way with fewer of them wins.
namespace {
constexpr int kProbeTicks = 150;       // v0.3.3: was 60. Long enough to see a step that is lost some 80 ticks after the start
constexpr int kStartupDeathTicks = 30; // a death earlier than this with no click applied is a start-up problem of that way of stepping; a later one is the level

// What one probe run saw. v0.2.1: a run in which the player moved a little and then DIED is not a run that works.
struct ProbeRun {
    float dist = 0.f;
    bool died = false;
    int deathTick = -1;
    int steps = 0;
    int redone = 0;          // v0.3.3: ticks in which the first update() call took no step and a repeated call did
    int forced = 0;          // v0.3.3: ticks in which no call moved the clock (the mod moved it)
    int lost = 0, extra = 0; // v0.3.3: ticks in which the player moved less than half / more than one and a half of the usual x step
    int firstLost = -1;
    int badSteps = 0;        // v0.3.7: ticks in which the game moved the level clock by something else than one tick (the step was not 1/240 s long)
    double advMin = 0, advMax = 0;   // v0.3.7: the clock move of the probe's ticks (ticks), the forced ones left out
    float dx = 0.f;          // the usual x step (the median of the ticks in which the player moved)
    bool startupDeath() const { return died && deathTick < kStartupDeathTicks; }
    int anomalies() const { return lost + extra; }
    // v0.3.7: a way of stepping whose steps are not 1/240 s long (a TPS / physics bypass changes what update() does, not what processCommands(1/240) does)
    // loses against one whose steps are: it is not "exact" even when the player moved the right distance
    int unexact() const { return lost + extra + badSteps; }
    int score() const { return (startupDeath() ? 1000 : 0) + unexact(); }   // lower is better
};

constexpr int kProbeSettleTicks = 3;   // v0.3.7: probe ticks that are not judged for the length of a step

void kickStart(PlayLayer* pl) {
    if (!pl || pl->m_started) return;
    pl->startGame();                       // [BINDING] the game does this a moment AFTER a restart, in real time
    if (!pl->m_started) pl->m_started = true;
}

ProbeRun probeRun(PlayLayer* pl, StepMode mode, bool kick) {
    auto& S = State::get();
    pl->resetLevelFromStart();
    clearEndFlags(pl);
    S.sim.clear();
    if (kick) kickStart(pl);
    S.stepMode = mode;
    S.stepOwnClock = true;               // for the probe a call that moves nothing is repeated; what that showed decides afterwards (calibrateStepper)
    float x0 = playerX(pl);
    ProbeRun r;
    std::vector<float> dxs;
    for (int i = 0; i < kProbeTicks; i++) {
        stepTick(pl);
        r.steps++;
        dxs.push_back(S.lastStep.dx);
        if (S.lastStep.forced) r.forced++;
        else {
            if (S.lastStep.calls > 1) r.redone++;
            // v0.3.7: the first ticks after a restart are not judged (the level clock may still be settling); a TPS bypass is wrong in EVERY step
            if (r.steps > kProbeSettleTicks && S.lastStep.clockBad) r.badSteps++;
            if (r.steps > kProbeSettleTicks && !S.sim.dead && !S.sim.done) {
                double adv = S.lastStep.advTicks;
                if (r.steps == kProbeSettleTicks + 1 || (r.advMin == 0 && r.advMax == 0)) r.advMin = r.advMax = adv;
                else { r.advMin = std::min(r.advMin, adv); r.advMax = std::max(r.advMax, adv); }
            }
        }
        if (S.sim.dead) {
            r.died = true;
            r.deathTick = i;
            log::info("GDFWR: stepper probe ({}{}): the player died at tick {} with no click applied. {}", mode == StepMode::Direct ? "direct" : "update",
                      kick ? ", start kick" : "", i, killerText());
            break;
        }
        if (S.sim.done) break;
    }
    r.dist = playerX(pl) - x0;
    // the x step of every tick (the dying tick is left out: it can end anywhere)
    if (r.died && !dxs.empty()) dxs.pop_back();
    std::vector<float> moving;
    for (float d : dxs) if (d > 0.f) moving.push_back(d);
    if (!moving.empty()) {
        std::sort(moving.begin(), moving.end());
        r.dx = moving[moving.size() / 2];
        for (size_t i = 0; i < dxs.size(); i++) {
            if (dxs[i] < 0.5f * r.dx) { r.lost++; if (r.firstLost < 0) r.firstLost = int(i); }
            else if (dxs[i] > 1.5f * r.dx) r.extra++;
        }
    }
    return r;
}

std::string probeText(ProbeRun const& p) {
    char b[160];
    int n = std::snprintf(b, sizeof b, "%+.1f", p.dist);
    if (p.died) n += std::snprintf(b + n, sizeof b - size_t(n), " (died at tick %d)", p.deathTick);
    if (p.anomalies() > 0) n += std::snprintf(b + n, sizeof b - size_t(n), " [%d lost step(s), first at tick %d; %d too many]", p.lost, p.firstLost, p.extra);
    if (p.redone > 0) n += std::snprintf(b + n, sizeof b - size_t(n), " [%d step(s) taken on a repeated call]", p.redone);
    if (p.badSteps > 0) n += std::snprintf(b + n, sizeof b - size_t(n), " [%d step(s) NOT 1/240 s: the level clock moved %.3f..%.3f ticks per step]", p.badSteps, p.advMin, p.advMax);
    return b;
}

// Which way of stepping to use. Moving is not enough: a way in which the player dies within the first ticks (no click was applied) does
// not work, even though the player moved a little before it died. Before v0.2.1 only the distance counted: with "direct +60, update +2"
// (update killed the player at tick 2) the rule below picked update, because the two distances differ.
// v0.3.3: when both ways work, the one with fewer lost / extra steps wins (the old rule compared the distances, which made the way that had lost one
// step the winner: 1.0 more than 0.5 apart = "update"). With nothing to tell them apart it is UPDATE, the game's own per-frame function, the way the
// real playback and the verified recordings were compared in (the old tie went to the faster Direct, which nobody had compared with the real game).
StepMode pickMode(ProbeRun const& A, ProbeRun const& B, float moved) {
    bool a = A.dist > moved, u = B.dist > moved;           // moved at all
    bool aAlive = a && !A.startupDeath(), uAlive = u && !B.startupDeath();   // moved and did not die at start-up
    if (aAlive != uAlive) return aAlive ? StepMode::Direct : StepMode::Update;                       // only one of them works
    if (A.startupDeath() && B.startupDeath() && A.deathTick != B.deathTick) return A.deathTick > B.deathTick ? StepMode::Direct : StepMode::Update;  // both die: the later death
    if (a && u && A.unexact() != B.unexact()) return A.unexact() < B.unexact() ? StepMode::Direct : StepMode::Update;   // the exacter one
    return (a && !u) ? StepMode::Direct : StepMode::Update;
}
}  // namespace

StepProbe calibrateStepper(PlayLayer* pl) {
    StepProbe r;
    auto& S = State::get();
    S.stepMode = StepMode::Direct;
    S.stepKick = false;
    S.stepOwnClock = false;
    S.stepFix = Mod::get()->getSettingValue<bool>("silent-step-fix") && !S.cfg.noStepFix;   // v0.3.7: the calibration can switch the fix off for one run
    S.stepText.clear();
    if (!pl) return r;
    std::string forced = Mod::get()->getSettingValue<std::string>("silent-step-mode");   // "auto" (or empty) / "update" / "direct"
    if (S.cfg.direct) forced = "direct";                                                  // v0.3.7: ... or ask for processCommands()
    constexpr float kMoved = 1.f;
    int bestScore = INT_MAX;
    ProbeRun best;
    std::string forcedNote;
    for (int pass = 0; pass < 2; pass++) {
        bool kick = pass == 1;
        if (kick) {
            if (r.moved && bestScore == 0) break;   // the first pass is exact: nothing to improve
            pl->resetLevelFromStart();
            if (pl->m_started) continue;   // nothing to kick: the game had already started on its own
        }
        ProbeRun A = probeRun(pl, StepMode::Direct, kick);
        ProbeRun B = probeRun(pl, StepMode::Update, kick);
        std::string line = std::string(kick ? "after start kick: " : "") + "direct " + probeText(A) + ", update " + probeText(B);
        if (!S.stepText.empty()) S.stepText += "; ";
        S.stepText += line;
        bool a = A.dist > kMoved, u = B.dist > kMoved;
        if (!a && !u) continue;
        StepMode m = pickMode(A, B, kMoved);
        if (forced == "update" || forced == "direct") {          // the setting "Way of stepping" (for finding out which way matches the real game)
            bool want = forced == "update";
            if ((want && u) || (!want && a)) { m = want ? StepMode::Update : StepMode::Direct; forcedNote = " (chosen by the setting)"; }
            else forcedNote = std::string(" (the setting asks for ") + forced + " but the player did not move that way: automatic)";
        }
        ProbeRun const& chosen = m == StepMode::Direct ? A : B;
        if (r.moved && chosen.score() >= bestScore) continue;   // the pass with the start kick is only used when it is better
        r.moved = true;
        r.kick = kick;
        r.mode = m;
        best = chosen;
        bestScore = chosen.score();
        r.died = chosen.startupDeath();
        r.deathTick = chosen.deathTick;
    }
    S.stepMode = r.mode;
    S.stepKick = r.kick;
    // Does the game move the level clock itself in this way of stepping? Then a call that does not is a lost step and is repeated (stepTick).
    // Only Update repeats; Direct is one processCommands call per tick by construction.
    S.stepOwnClock = r.moved && r.mode == StepMode::Update && best.forced * 2 <= std::max(1, best.steps);
    // v0.3.7: 240 TPS. The level clock is a witness of the step only where the game itself moves it in every step of the chosen way. Then every probe
    // step must have moved it by exactly one tick: if some did not, the step length is not 1/240 s (TPS / physics bypass) and nothing can be measured.
    S.stepClockOk = r.moved && best.steps >= 30 && best.forced == 0 && best.badSteps == 0;
    r.clockOk = S.stepClockOk;
    r.badSteps = best.badSteps;
    r.advMin = best.advMin;
    r.advMax = best.advMax;
    // Refused only when MOST of the judged steps were not 1/240 s long (a bypass changes every step). A few odd steps do not refuse the game: they only
    // switch the per-step check off (clockOk above is strict), and they are in the log line and in the stepper text.
    const int judged = std::max(0, best.steps - kProbeSettleTicks);
    r.tpsOk = !(r.moved && judged >= 20 && best.badSteps * 2 > judged);
    r.anomalies = best.anomalies();
    r.redone = best.redone;
    r.ownClock = S.stepOwnClock;
    S.stepText += forcedNote;
    r.text = S.stepText;
    log::info("GDFWR: 240 TPS check: {} ({} probe steps, the level clock moved {:.3f}..{:.3f} ticks per step, {} step(s) of another length)",
              r.clockOk ? "the level clock confirms 1/240 s per step" : (r.tpsOk ? "the clock cannot confirm it in this way of stepping (the call passes 1/240 s itself)" : "NOT 240 TPS"),
              best.steps, r.advMin, r.advMax, r.badSteps);
    log::info("GDFWR: stepper check: {} -> {}{}{}; fix {}, the game moves the level clock itself: {}, {} lost step(s) left in the probe", r.text,
              r.moved ? (r.mode == StepMode::Direct ? "direct" : "update") : "the player did not move", r.kick ? " (with start kick)" : "",
              r.died ? " (the player still dies at tick " + std::to_string(r.deathTick) + " in the probe in this way)" : "", S.stepFix ? "on" : "off",
              S.stepOwnClock ? "yes" : "no", r.anomalies);
    restartForSim(pl);
    return r;
}

void clearQueuedButtons(PlayLayer* pl) {
    [&](auto* l) {
        if constexpr (requires { l->m_queuedButtons.clear(); }) { if (l) l->m_queuedButtons.clear(); }
    }(pl);
}

namespace {
// A counter is either a plain int (PlayLayer) or the game's SeedValueRSV (GJGameLevel: value() to read, assignment to write); anything else is left alone.
template <class C>
bool readCounter(C& c, int& out) {
    if constexpr (requires { out = int(c.value()); }) { out = int(c.value()); return true; }
    else if constexpr (requires { out = int(c); }) { out = int(c); return true; }
    else return false;
}
template <class C>
bool writeCounter(C& c, int v) {
    if constexpr (requires { c = v; }) { c = v; return true; }
    else return false;
}
// What ONE restart of the game adds to each counter, measured on a restart (nothing is assumed about the game).
struct AttemptStep { bool known = false; int playLayer = 0, level = 0; };
AttemptStep s_attStep;
bool s_attLogged = false;
}  // namespace

AttemptCounters readAttempts(PlayLayer* pl) {
    AttemptCounters c;
    if (!pl) return c;
    [&](auto* l) {
        if constexpr (requires { l->m_attempts; }) c.havePlayLayer = readCounter(l->m_attempts, c.playLayer);
        if constexpr (requires { l->m_level->m_attempts; }) { if (l->m_level) c.haveLevel = readCounter(l->m_level->m_attempts, c.level); }
    }(pl);
    return c;
}
void writeAttempts(PlayLayer* pl, const AttemptCounters& c) {
    if (!pl) return;
    [&](auto* l) {
        if constexpr (requires { l->m_attempts; }) { if (c.havePlayLayer) writeCounter(l->m_attempts, c.playLayer); }
        if constexpr (requires { l->m_level->m_attempts; }) { if (c.haveLevel && l->m_level) writeCounter(l->m_level->m_attempts, c.level); }
    }(pl);
}

void resetLevelNoAttempt(PlayLayer* pl, bool leaveReady) {
    if (!pl) return;
    const AttemptCounters before = readAttempts(pl);
    const bool aim = leaveReady && s_attStep.known;
    if (aim) {   // the restart counts once: start one restart below, so the game's own count ends on the old number (and writes that number into the level's text)
        AttemptCounters pre = before;
        pre.playLayer -= s_attStep.playLayer;
        pre.level -= s_attStep.level;
        writeAttempts(pl, pre);
    }
    pl->resetLevelFromStart();
    if (!aim) {
        const AttemptCounters after = readAttempts(pl);
        const int dp = after.playLayer - before.playLayer, dl = after.level - before.level;
        // only a plausible step is believed (a restart adds 0 or 1)
        if ((before.havePlayLayer || before.haveLevel) && (dp == 0 || dp == 1) && (dl == 0 || dl == 1)) { s_attStep.known = true; s_attStep.playLayer = dp; s_attStep.level = dl; }
        if (!s_attLogged) {
            s_attLogged = true;
            log::info("GDFWR: attempt counters kept during the analysis (play layer: {}, level: {}; one restart adds {} / {})", before.havePlayLayer ? "yes" : "not in this SDK",
                      before.haveLevel ? "yes" : "not in this SDK", dp, dl);
        }
    }
    writeAttempts(pl, before);   // whatever the restart did to the counters, they end where they were
}

void restartForSim(PlayLayer* pl) {
    if (!pl) return;
    auto& S = State::get();
    resetLevelNoAttempt(pl);       // v0.4.6: a simulated run is not an attempt
    clearEndFlags(pl);
    clearQueuedButtons(pl);   // v0.4.5: a click of the user made just before the restart is not part of the level
    S.sim.clear();
    S.actionTime = 0;       // v0.4.12: a new run: the frame clock starts again (State::framePos / frameGroupIdx)
    S.framePos = 0;
    S.frameGroupIdx = 0;
    if (S.cfg.frameClock != 0) { S.frameClockKey = 0; frameClockPrepare(); }   // the dts of the LAST playback, also when its call counts equal those of the one before
    s_portalScanned = false;
    if (S.stepKick) kickStart(pl);
    if (S.cfg.syncHold) syncHold(pl, Hold{0, 0});   // v0.3.7: a button that is still held from before the restart is not part of the level
    // v0.4.4 (probe set-ups, off unless the probe asks): the game's own sorting of the objects into its sections, and frames of the game loop that run before the first step
    if (S.cfg.rebuildSections) [&](auto* l) { if constexpr (requires { l->updateAllObjectSection(); }) l->updateAllObjectSection(); }(pl);
    S.warmupBad = false;
    if (S.cfg.warmup > 0) {
        const double t0 = pl->m_gameState.m_levelTime;
        const float x0 = playerX(pl);
        for (int i = 0; i < S.cfg.warmup; i++) {
            normaliseUpdateState(pl);   // always: a left-over of 0.0005 s per call would add up to whole steps over many calls
            pl->update(kWarmupDt);      // far below half a step: the game rounds it to no physics step at all
            if (S.sim.dead || S.sim.done) break;
        }
        normaliseUpdateState(pl);
        // a warm-up call that DID step the physics is not a warm-up: the run is not the same macro from the same start
        if (std::fabs(pl->m_gameState.m_levelTime - t0) > kStep * 0.25 || std::fabs(playerX(pl) - x0) > 1e-6f) S.warmupBad = true;
    }
    if (S.cfg.preAdvance > 0) advanceManager(kStep * double(S.cfg.preAdvance));   // v0.4.12: manager time that was already gone when the real playback's first step ran
}

// v0.4.17. [BINDING] PlayLayer::m_checkpointArray, PlayLayer::resetLevel (in Practice Mode it loads the last checkpoint of that array).
bool loadSnapshotForSim(PlayLayer* pl, CheckpointObject* cp, int tick) {
    if (!pl || !cp || !pl->m_isPracticeMode || !pl->m_checkpointArray) return false;
    auto& S = State::get();
    restartForSim(pl);   // whatever the last trial left behind goes first, exactly as before any other run
    const AttemptCounters before = readAttempts(pl);
    pl->m_checkpointArray->addObject(cp);
    pl->resetLevel();
    pl->m_checkpointArray->removeAllObjects();
    writeAttempts(pl, before);
    clearEndFlags(pl);
    clearQueuedButtons(pl);
    S.sim.clear();
    if (S.stepKick) kickStart(pl);
    syncHold(pl, Hold{0, 0});   // the snapshot ticks are chosen where nothing is held (analysis/PracticeStart.hpp)
    if (S.cfg.verifyAnticheat) markDamageVerified(pl);   // a run from 0% has passed this check long before this tick
    return tickOf(pl) == tick;
}

// v0.3.7: Practice Mode during the silent replay: on only when the level was in Practice Mode when the analysis began AND the set-up does not ask for it off.
void applySilentPractice(PlayLayer* pl) {
    if (!pl) return;
    auto& S = State::get();
    bool wantOn = S.practiceForced || (S.practiceWas && !S.cfg.practiceOff);
    if (pl->m_isPracticeMode != wantOn) pl->togglePracticeMode(wantOn);
}

std::string describeKnob(int i, bool nowOn) {
    switch (i) {
        case 0: return nowOn ? "Practice Mode off during the silent replay" : "Practice Mode on during the silent replay";
        case 1: return nowOn ? "game action clock advanced one tick per tick" : "game action clock not advanced";
        case 2: return nowOn ? "jump button cleared after every restart" : "jump button not cleared after a restart";
        case 3: return nowOn ? "no extra-delta / resume-timer clearing, no repeated update() call" : "extra-delta / resume-timer clearing and repeated update() call";
        case 4: return nowOn ? "processCommands() stepping" : "update() stepping";
        case 5: return nowOn ? "anti-cheat check marked as passed on its first call, as in a real playback" : "anti-cheat spike calls ignored, check never marked (the 0.4.4 rule)";
        default: return "?";
    }
}

namespace {
bool knobValue(SilentCfg const& x, int i) {
    switch (i) {
        case 0: return x.practiceOff;
        case 1: return x.actionClock;
        case 2: return x.syncHold;
        case 3: return x.noStepFix;
        case 5: return x.verifyAnticheat;
        default: return x.direct;
    }
}
}  // namespace

// v0.4.4: the set-ups of the probe that are ON in `c` (and not in `base`, when there is one), in words. Empty when none.
std::string describeProbeKnobs(SilentCfg const& c, SilentCfg const* base) {
    std::string t;
    auto add = [&](bool on, bool baseOn, std::string const& what) { if (on && (!base || !baseOn)) t += (t.empty() ? "" : " + ") + what; };
    add(c.rebuildSections, base && base->rebuildSections, "the game's sections rebuilt after every restart");
    add(c.resetActive, base && base->resetActive, "the active-object list rebuilt in every step");
    add(c.visEachTick, base && base->visEachTick, "visibility updated before every step");
    add(c.forceDamage, base && base->forceDamage, "ignore-damage forced off");
    if (c.warmup > 0 && (!base || base->warmup != c.warmup)) t += (t.empty() ? "" : " + ") + std::to_string(c.warmup) + " warm-up frame(s) after every restart";
    add(c.clockBefore, base && base->clockBefore, "game action clock advanced one tick BEFORE every tick");
    if (c.frameClock != 0 && (!base || base->frameClock != c.frameClock))
        t += (t.empty() ? "" : " + ") + std::string(c.frameClock == 1 ? "game action clock advanced 1/60 s per real display frame, before the frame's steps"
                                                   : c.frameClock == 2 ? "game action clock advanced by the recorded dt of each real display frame, before the frame's steps"
                                                                       : "game action clock advanced by the recorded dt of each real display frame, after the frame's steps");
    if (c.preAdvance > 0 && (!base || base->preAdvance != c.preAdvance)) t += (t.empty() ? "" : " + ") + std::to_string(c.preAdvance) + " tick(s) of game clock added after every restart";
    return t;
}

// The knobs whose value in `c` is not their value in `base`, in words ("as set" when there are none).
std::string describeCfg(SilentCfg const& c, SilentCfg const& base) {
    std::string t;
    for (int i = 0; i < 6; i++)
        if (knobValue(c, i) != knobValue(base, i)) t += (t.empty() ? "" : " + ") + describeKnob(i, knobValue(c, i));
    if (auto p = describeProbeKnobs(c, &base); !p.empty()) t += (t.empty() ? "" : " + ") + p;
    return t.empty() ? std::string("as set") : t;
}

// The complete set-up of the silent replay, in words (recorded with every result).
std::string describeSetup() {
    auto& S = State::get();
    std::string t = std::string(S.stepMode == StepMode::Update ? "update() stepping" : "processCommands() stepping") + (S.stepKick ? " + start kick" : "");
    for (int i : {0, 1, 2, 3, 5}) {
        if (i == 1 && S.frameMode && S.cfg.frameClock != 0) continue;   // v0.4.13: in display frames the recorded frame times move the clock (said below), not the per-tick knob
        t += "; " + describeKnob(i, i == 0 && S.practiceForced ? false : knobValue(S.cfg, i));   // knob 0 is "Practice Mode off"
    }
    if (auto p = describeProbeKnobs(S.cfg, nullptr); !p.empty()) t += "; " + p;   // v0.4.4: only when a set-up of the probe is in use (an adopted one)
    if (S.frameMode) {   // v0.4.9
        const int first = S.frameShape.empty() ? 1 : int(S.frameShape.front());
        t += "; display-frame stepping: " + std::to_string(S.frameDefault) + " ticks per update() call as in the real playback" + (first != S.frameDefault ? " (the first frame " + std::to_string(first) + ")" : std::string());
    }
    if (S.probe.adopted > 0) t += "; ADOPTED silent set-up " + std::to_string(S.probe.adopted) + " (it reproduced a real death, see the probe file)";
    return t;
}

std::string simDiagnostics(PlayLayer* pl, float startX) {
    if (!pl) return {};
    auto& S = State::get();
    char b[300];
    std::snprintf(b, sizeof b, "player x %.0f to %.0f, end portal x %.0f, level time %.2f s\nstarted %d, paused %d, end animation %d, GDFWR %s", startX, playerX(pl),
                  endPortalX(pl), pl->m_gameState.m_levelTime, pl->m_started ? 1 : 0, pl->m_isPaused ? 1 : 0, pl->m_levelEndAnimationStarted ? 1 : 0, GDFWR_VERSION);
    std::string t = std::string("stepper: ") + (S.stepMode == StepMode::Direct ? "direct" : "update") + (S.stepKick ? " + start kick" : "") + " (" + S.stepText + ")\n";
    t += std::string("lost-step fix: ") + (S.stepFix ? "on" : "off") + ", the game moves the level clock itself: " + (S.stepOwnClock ? "yes" : "no") + "\n";
    return t + b;
}

// ---- level identity ----------------------------------------------------------------------------------------------------------

// [BINDING] GJGameLevel::m_levelString (compressed level data, stable for a given level version). FNV-1a 64.
uint64_t levelHash(GJGameLevel* level) {
    if (!level) return 0;
    uint64_t h = gdfwr::fnv1a64(level->m_levelString.c_str(), level->m_levelString.size());
    if (level->m_levelString.size() == 0) {  // data not loaded: never return the same constant for different levels
        h = mix(h, int32_t(level->m_levelID.value()));
        h = mix(h, int32_t(level->m_levelVersion));
    }
    return h;
}

// [BINDING] m_levelID.value(), m_levelName, m_levelVersion, isPlatformer(), m_levelSettings->m_startDual
gdfwr::LevelInfo captureLevel(PlayLayer* pl) {
    gdfwr::LevelInfo li;
    li.gameVersion = Loader::get()->getGameVersion();
    if (!pl || !pl->m_level) return li;
    auto* lv = pl->m_level;
    li.levelId = lv->m_levelID.value();
    li.name = std::string(lv->m_levelName);
    li.version = lv->m_levelVersion;
    li.dataHash = levelHash(lv);
    li.platformer = pl->m_isPlatformer || lv->isPlatformer();
    li.twoPlayer = isTwoPlayer(pl);
    li.dual = pl->m_levelSettings && pl->m_levelSettings->m_startDual;
    li.endTick = 0;  // filled in when the level is completed
    li.hasSeed = false;  // seeds are not captured in v1 (Part 1, 2.6)
    return li;
}

// Empty = this level can be recorded (Part 1, 2.1). v1: classic levels at 240 TPS only.
std::string unsupportedReason(PlayLayer* pl) {
    if (!pl || !pl->m_level) return "Open a level first.";
    if (pl->m_isPlatformer || pl->m_level->isPlatformer()) return "Platformer levels are not supported yet.";
    return {};
}

// x positions of Random / Advanced Random triggers, ascending. Used for the RANDOM flag (Part 1, 2.6). [BINDING] object ids
std::vector<float> randomTriggerXs(PlayLayer* pl) {
    std::vector<float> xs;
    if (!pl || !pl->m_objects) return xs;
    for (auto* obj : CCArrayExt<GameObject*>(pl->m_objects)) {
        if (!obj) continue;
        int id = obj->m_objectID;
        if (id == kRandomTriggerId || id == kAdvancedRandomTriggerId) xs.push_back(obj->getPositionX());
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    return xs;
}

// ---- state for verification / analysis ---------------------------------------------------------------------------------------

// State at the START of a tick: the fields that the practice checkpoint restores (position, y velocity, mode flags,
// speed, gravity, ground, held jump) plus the tick itself. If clicks come out UNRELIABLE, a field is missing in the
// checkpoint restore: extend RealEngineSimulator::runTrial (FwAdapter.cpp) and prove the new tier equal to tier L0 first (docs/ANALYSIS_STATUS.md), not the engine.
uint64_t stateHash(PlayLayer* pl) {
    uint64_t h = 1469598103934665603ull;
    if (!pl) return h;
    h = mix(h, int32_t(tickOf(pl)));
    h = mix(h, uint8_t(pl->m_gameState.m_isDualMode ? 1 : 0));
    h = mixReal(h, pl->m_gameState.m_timeWarp);
    h = hashPlayer(h, pl->m_player1);
    if (player2Active(pl)) h = hashPlayer(h, pl->m_player2);
    return h;
}

// v0.4.0: the state at the START of a tick WITHOUT the tick and without the held-button flags (see hashPlayer).
uint64_t physicsHash(PlayLayer* pl) {
    uint64_t h = 1469598103934665603ull;
    if (!pl) return h;
    h = mix(h, uint8_t(pl->m_gameState.m_isDualMode ? 1 : 0));
    h = mixReal(h, pl->m_gameState.m_timeWarp);
    h = hashPlayer(h, pl->m_player1, false);
    if (player2Active(pl)) h = hashPlayer(h, pl->m_player2, false);
    return h;
}

// v0.4.0: what the route signature can see WITHOUT any object hook: the mode, gravity side, direction, mirror and speed of each player, dual mode and
// the time warp. A portal that changes none of these is invisible to it; orbs, pads and triggers are not seen at all (docs/ANALYSIS_STATUS.md).
namespace {
int vehicleMode(PlayerObject* p) {   // 0 cube, 1 ship, 2 ufo, 3 ball, 4 wave, 5 robot, 6 spider, 7 swing
    return p->m_isShip ? 1 : p->m_isBird ? 2 : p->m_isBall ? 3 : p->m_isDart ? 4 : p->m_isRobot ? 5 : p->m_isSpider ? 6 : p->m_isSwing ? 7 : 0;
}
}  // namespace

int vehicleCode(PlayerObject* p) {
    if (!p) return 0;
    return vehicleMode(p) + (p->m_isUpsideDown ? 8 : 0) + (p->m_isSideways ? 16 : 0);
}

RouteSnapshot routeSnapshot(PlayLayer* pl) {
    RouteSnapshot r;
    if (!pl) return r;
    r.dual = pl->m_gameState.m_isDualMode;
    r.timeWarpMilli = int(std::llround(double(pl->m_gameState.m_timeWarp) * 1000.0));
    auto fill = [&](RouteSnapshot::P& o, PlayerObject* p) {
        if (!p) return;
        o.present = true;
        o.mode = vehicleMode(p);
        o.upsideDown = p->m_isUpsideDown;
        o.sideways = p->m_isSideways;
        o.goingLeft = p->m_isGoingLeft;
        o.speedMilli = int(std::llround(double(p->m_playerSpeed) * 1000.0));
    };
    fill(r.p[0], pl->m_player1);
    if (player2Active(pl)) fill(r.p[1], pl->m_player2);
    return r;
}

// Position / velocity of both players (Part 3). Player 2 is zero in a 1-player, non-dual level.
gdfwr::Sample sampleOf(PlayLayer* pl, bool withExt) {
    gdfwr::Sample s;
    if (!pl) return s;
    if (auto* p = pl->m_player1) {
        s.x1 = p->getPositionX();
        s.y1 = p->getPositionY();
        s.vy1 = float(p->m_yVelocity);
        // v0.4.11: DIAGNOSTIC values of player 1 (the report shows where the silent replay and the real playback differ in them; nothing compares or decides on them):
        // the rotation of the player's node, the size of its hit box as the game holds it (0 x 0 = this SDK has no m_objectRect), its vehicle.
        s.rot1 = p->getRotation();
        [&](auto* g) {   // a generic lambda: an SDK without m_objectRect compiles to "not readable" (0 x 0) instead of an error
            if constexpr (requires { g->m_objectRect.size.width; g->m_objectRect.size.height; }) {
                s.rw1 = float(g->m_objectRect.size.width);
                s.rh1 = float(g->m_objectRect.size.height);
            }
        }(p);
        s.mode1 = vehicleCode(p);
    }
    if (auto* p = pl->m_player2; p && player2Active(pl)) {
        s.x2 = p->getPositionX();
        s.y2 = p->getPositionY();
        s.vy2 = float(p->m_yVelocity);
    }
    if (withExt) s.ext = readHidden(pl);   // v0.4.12: read only, never compared by the gate
    return s;
}

// ---- settings / UI -----------------------------------------------------------------------------------------------------------

// A click is only exact to one frame = 240 / FPS ticks, unless the player uses click-between-steps (Part 1, 2.3).
int clickResolution(float fps, bool* cbf) {
    bool exact = Mod::get()->getSettingValue<bool>("click-between-steps");
    if (cbf) *cbf = exact;
    if (exact) return 1;
    if (!(fps > 0.f)) fps = 60.f;
    int k = int(std::ceil(double(gdfwr::kTps) / double(fps)));
    return std::clamp(k, 1, gdfwr::kTps);
}

// Closes the pause menu (if open) the way the Resume button does. [BINDING] PauseLayer::onResume
void closePauseMenu() {
    auto* scene = CCDirector::get()->getRunningScene();
    if (!scene) return;
    if (auto* pause = scene->getChildByType<PauseLayer>(0)) pause->onResume(nullptr);
}

}  // namespace gdfwr::game
