// The ONLY place that reads game internals. If a binding differs on your SDK, fix it here.
// Every line marked [BINDING] depends on a Geode / GD 2.2081 member or function name.
#pragma once
#include <climits>
#include "State.hpp"
#include "core/Analysis.hpp"

namespace gdfwr::game {

int tickOf(GJBaseGameLayer* l);                 // [BINDING] m_gameState.m_levelTime
bool holding(PlayerObject* p);                  // [BINDING] m_holdingButtons
bool holdMode(PlayerObject* p);                 // v0.4.8 [BINDING] m_isShip / m_isDart: a mode in which the button is a HOLD (what a pause released must be pressed again)
bool isTwoPlayer(GJBaseGameLayer* l);           // [BINDING] m_levelSettings->m_twoPlayerMode
Hold holdState(GJBaseGameLayer* l, Hold implied);
std::string unsupportedReason(PlayLayer* pl);   // empty = this level can be recorded (Part 1, 2.1)
gdfwr::LevelInfo captureLevel(PlayLayer* pl);
uint64_t levelHash(GJGameLevel* level);
std::vector<float> randomTriggerXs(PlayLayer* pl);
uint64_t stateHash(PlayLayer* pl);              // state at the START of a tick (Part 3 / 4.10)
// withExt (v0.4.12): the sample also carries the hidden values of the game (Hidden.hpp, analysis/Ext.hpp); only the traces that are compared in the report ask for it.
gdfwr::Sample sampleOf(PlayLayer* pl, bool withExt = false);
// v0.4.11: the vehicle of a player as one number: 0 cube, 1 ship, 2 ufo, 3 ball, 4 wave, 5 robot, 6 spider, 7 swing; +8 when it is upside down, +16 when it is sideways
// (the same numbers as routeSnapshot's modes). A DIAGNOSTIC value of the trace (Sample::mode1): shown in the report, never compared, never decides anything.
int vehicleCode(PlayerObject* p);
// v0.4.0: the state at the start of a tick without the tick and without the held-button flags (the PHYSICS hash).
uint64_t physicsHash(PlayLayer* pl);
// v0.4.0: the facts the route signature can see without any object hook (mode, gravity side, direction, mirror, speed, dual, time warp).
struct RouteSnapshot {
    struct P { bool present = false; int mode = 0; bool upsideDown = false, sideways = false, goingLeft = false; int speedMilli = 0; };
    P p[2];
    bool dual = false;
    int timeWarpMilli = 0;
};
RouteSnapshot routeSnapshot(PlayLayer* pl);
void syncHold(PlayLayer* pl, Hold want);
// Advance the physics by exactly one tick without rendering (Part 5, step 1: "step the physics loop directly").
void stepTick(PlayLayer* pl);            // [BINDING] processCommands + checkForEnd, or update(), see State::stepMode
// v0.4.4 (probe only): `steps` physics steps in ONE update() call (a display frame at 60 FPS takes 4), with the inputs applied by the processCommands hook (simPre).
void stepFed(PlayLayer* pl, int steps);
// v0.4.9: ONE display frame of a silent run: `n` physics steps in ONE update() call, as the real game runs a frame at 60 FPS (4 steps). The hooks of the game's own loop
// (simPre before every step, simPost after it) fill one FrameTick per step, taken at exactly the moments at which the real playback's trace takes its samples; the inputs are
// applied from inside the loop (State::feed). Nothing here decides anything: the adapter reads the ticks one by one afterwards, as it reads a single step.
struct FrameTick {
    int tick = -1;
    bool pre = false, post = false;    // the hook saw the start / the end of this tick's step
    gdfwr::Sample sample;              // the state at the START of the tick, before its inputs (only when FrameRun::wantSample)
    uint64_t hash = 0, physHash = 0;   // stateHash / physicsHash at the start (only where FrameRun asks)
    RouteSnapshot route;               // after the step
    bool dead = false;                 // State::sim.dead when the step ended
};
struct FrameRun {
    int first = 0, n = 0;              // the ticks [first, first + n)
    bool wantSample = false;
    bool wantExt = false;              // v0.4.12: the samples also carry the hidden values (for the ticks below kExtMaxCalls)
    int hashFrom = INT_MAX;            // stateHash from this tick on
    int physFrom = -1, physTo = -1;    // physicsHash in this range of ticks
    std::vector<FrameTick> ticks;      // n entries
    int steps = 0, missed = 0;         // steps the hook saw / steps whose tick lay outside [first, first + n)
    double clockBefore = 0, clockAfter = 0;   // the level clock (seconds) around the update() call
};
void stepFrame(PlayLayer* pl, FrameRun& fr);
// v0.4.13. THE GAME'S ACTIONS WAIT BETWEEN TWO SLICES OF AN ANALYSIS. An analysis simulates for some milliseconds, gives the frame back to the game, and goes on in the next one. The
// director moves every running cocos action once per REAL frame, so those frames turned the cube's icon in the middle of a silent run, by as much time as the frame took. That rotation
// becomes the cube's rotation when it leaves a slope, which turns its hit box and decides on which tick a rotated portal is touched (Wave challenge 11: the icon turned 4 degrees in
// every tick and 52.5 in the one in which a real frame fell; the same macro passed or was refused by chance). holdGameActions pauses the actions of the level's nodes,
// releaseGameActions lets them run again. Inside a slice the director does not run, so only the mod's own clock moves them.
void holdGameActions(PlayLayer* pl);
void releaseGameActions();
// The processCommands hook calls this after the game's own step of OUR OWN run (the counterpart of simPre): it completes the FrameTick of the step that just ran.
void simPost(PlayLayer* pl);
// v0.3.7: did the last stepTick() NOT take exactly one 1/240 s physics step? Only decided where the game's level clock proves it (State::stepClockOk): a
// call that moved the clock by something other than one tick, or no call moved it and the mod had to. False when that cannot be told.
bool stepWasInexact();

// ---- making sure the silent simulation really runs ----
// Result of the start-up check of the stepper: does the player move, and by which way of stepping.
struct StepProbe {
    bool moved = false;
    StepMode mode = StepMode::Direct;
    bool kick = false;
    bool died = false;       // v0.2.1: the player died inside the probe even in the way that was chosen (no click was applied)
    int deathTick = -1;
    int anomalies = 0;       // v0.3.3: ticks of the chosen probe in which the player moved less than half / more than one and a half of the usual x step
    int redone = 0;          // v0.3.3: ticks of the chosen probe in which the step was only taken on a repeated update() call
    bool ownClock = false;   // v0.3.3: the game moves the level clock itself in the chosen way (a call that does not is a lost step and is repeated)
    // v0.3.7: 240 TPS. clockOk = the game's level clock moved by exactly one tick (1/240 s) in EVERY step of the chosen probe. tpsOk = false when the clock
    // moved by something else in at least one step (a TPS / physics bypass changes the step length): nothing can be measured on such a game.
    bool clockOk = false;
    bool tpsOk = true;
    int badSteps = 0;
    double advMin = 0, advMax = 0;   // how far (in ticks) one step moved the level clock, over the probe
    std::string text;
};
// Restarts the level from the start and finds the way of stepping (and the start-up kick) that makes the player move. The choice is
// stored in State (stepMode / stepKick / stepText). Leaves the level restarted at tick 0 with the simulation flags cleared.
StepProbe calibrateStepper(PlayLayer* pl);
// Restart for a simulation run: level from the start, end flags cleared, the start-up kick applied when calibrateStepper needed it.
// v0.4.6: it does NOT count as an attempt (see resetLevelNoAttempt).
void restartForSim(PlayLayer* pl);

<<<<<<< HEAD
=======
// v0.4.17 (Use Practice Mode): restart for a simulation run from a snapshot (a CheckpointObject made in an earlier silent run at the start of `tick`): a full
// restart as in restartForSim, then the game's own Practice Mode reset loads the snapshot. The level must be in Practice Mode. m_checkpointArray must be the
// analysis's own empty one (the person's is set aside, see FwJob.hpp CheckpointShelf); it is empty again afterwards. false = the game is not at `tick` now.
bool loadSnapshotForSim(PlayLayer* pl, CheckpointObject* cp, int tick);

>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
// v0.4.6: THE ATTEMPT COUNTERS. The game counts an attempt for every restart of the level. The silent replay restarts the level once per trial (restartForSim) and an
// analysis ends with one more restart (GameLock::release), so an Analyze of 300 trials added 300 attempts: the "Attempt N" of the level and the total that is saved.
// [BINDING, optional] PlayLayer::m_attempts and GJGameLevel::m_attempts. An SDK without them (or with a type that cannot be read / written) compiles to "nothing to keep".
struct AttemptCounters {
    bool havePlayLayer = false, haveLevel = false;
    int playLayer = 0, level = 0;
};
AttemptCounters readAttempts(PlayLayer* pl);
void writeAttempts(PlayLayer* pl, const AttemptCounters& c);   // writes the counters that exist (the ones `c` has)
// Restarts the level from the start WITHOUT it counting as an attempt: afterwards the counters are what they were before. `leaveReady` is for the last restart of an analysis,
// the one that shows the level to the user: the counters are first set one restart below, so the game's own count lands on the old number and the level's "Attempt N"
// text reads N, as it did before the analysis. (How much one restart adds is measured on the restarts before it; when it is not known the text may read N + 1.)
void resetLevelNoAttempt(PlayLayer* pl, bool leaveReady = false);
<<<<<<< HEAD
// v0.4.17: a restart from the game's checkpoint `cp`, which was made at the start of `tick`. Needs Practice Mode. It does not count as an attempt and leaves the
// game's checkpoint list empty. false = there is no such list, Practice Mode is off, or the level clock is not at `tick` afterwards.
bool loadSnapshotForSim(PlayLayer* pl, CheckpointObject* cp, int tick);
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
// v0.3.7: puts Practice Mode into the state that State::cfg asks for during the silent replay (see SilentCfg::practiceOff). The level must be restarted after it.
void applySilentPractice(PlayLayer* pl);
// One line of facts about the simulated game, for the failure report: "x 0 -> 44, end portal x 4000, started 1, paused 0 ...".
std::string simDiagnostics(PlayLayer* pl, float startX);
std::string describeSetup();   // the complete set-up of the silent replay, in words

// ---- what killed the player in OUR OWN run (v0.2.1: for the failure report and the log) ----
// [BINDING, optional] true when `obj` is the game's own anti-cheat spike (PlayLayer::m_anticheatSpike). It is not a hazard of the level
// (noclip mods let it through on purpose). Always false on an SDK that has no such member: the code then simply compiles without it.
bool isAnticheatSpike(PlayLayer* pl, GameObject* obj);
// v0.4.5 [BINDING, optional] PlayLayer::m_damageVerified = true: what the game's own destroyPlayer records for a call made with the anti-cheat spike (see SilentCfg::verifyAnticheat).
// Returns whether the SDK has the member (false = nothing was done).
bool markDamageVerified(PlayLayer* pl);
// What the destroyPlayer hook does in OUR OWN run (Hooks.cpp calls it; tests/verify_sim_test.cpp calls it too): a call made with the anti-cheat
// spike is not a death (it is not a hazard of the level; v0.4.5: it also marks the game's anti-cheat check as passed, as the game does in a real playback); any
// other call is a death: State::sim.dead is set and the facts are recorded.
void simDestroyPlayer(PlayLayer* pl, PlayerObject* player, GameObject* obj);
// "Killed by: object id 8 at (x, y); player at (x, y)." Empty when the hook saw no call.
std::string killerText();
// v0.4.4: the processCommands hook calls this before every step of OUR OWN run. It records the tick (State::sim.curTick) and, for a run whose inputs are applied
// from inside the game's loop (State::feed), applies the inputs that are due, as a real playback does.
void simPre(PlayLayer* pl, int tick);
std::string describeKill(PlayerObject* player, GameObject* obj);   // v0.4.3: the same words for a death in a REAL playback (measurement only)

// ---- end of the level, for OUR OWN simulation (verification / analysis) ----
// The game ends a level with an animation and a DELAYED levelComplete() (a timed action on the PlayLayer). Our stepping is
// much faster than real time, so waiting for levelComplete() never works. The end is detected from the tick-driven facts instead.
float playerX(PlayLayer* pl);                   // x of player 1 (0 when there is no player)
float endPortalX(PlayLayer* pl);                // [BINDING] m_endPortal x (else the end portal found among the objects); 0 when there is none
void clearEndFlags(PlayLayer* pl);              // [BINDING] m_levelEndAnimationStarted = false (a stale flag would end the run at tick 0)
// nullptr = the level has not ended. Otherwise a short reason: "end animation" / "end portal".
// startX = x of the player at tick 0 (guards the position rule against a portal that is not placed yet).
char const* levelEndReason(PlayLayer* pl, float startX);
int clickResolution(float fps, bool* cbf);
void closePauseMenu();
// v0.4.5 [BINDING, optional] GJBaseGameLayer::m_queuedButtons.clear(): the game keeps the clicks that were made since the last step in a queue and applies them at the
// next step. A click of the user that is still in it when a playback / an analysis starts (or when the game is resumed) must not be applied. Does nothing where the
// SDK has no such member (the handleButton hook drops those clicks anyway).
void clearQueuedButtons(PlayLayer* pl);

}  // namespace gdfwr::game
