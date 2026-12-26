// The ONLY source of verdicts of the analysis: it restarts the level and steps the REAL game engine tick by tick, applying the trial's inputs through the
// same call the real playback uses (GJBaseGameLayer::handleButton, immediately before the step), and REPORTS FACTS. It decides nothing about windows: how a
// trial is judged (death / route / rejoin / horizon) is src/analysis/Judge.hpp, so it can be tested without a game.
//
// What this adapter does NOT do, on purpose (docs/ANALYSIS_STATUS.md):
<<<<<<< HEAD
//  - no snapshot tier of its own accord: a trial starts from the level start (tier L0, the reference) unless the request names a snapshot (v0.4.17). This adapter only
//    makes and loads the game's Practice Mode checkpoints; whether one is equal to tier L0 is proven by analysis/PracticeStart.hpp.
=======
//  - no snapshot / checkpoint tier of its own accord: a run starts from the level start (tier L0, the reference) unless the request asks for a snapshot
//    (TrialRequest::startTick, v0.4.17 Use Practice Mode). Proving such a run equal to tier L0 before it is believed is analysis/PracticeStart.hpp's job.
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
//  - no fake or estimated verdict of any kind: a trial that cannot be run exactly (a step that was not one 1/240 s physics step) is reported INVALID.
//  - no hooks that are not already in the mod: the route signature sees the player-state transitions only (see EnvironmentInfo::routeCoverage).
#pragma once
#include <map>

#include "Bridge.hpp"
#include "Jobs.hpp"
#include "analysis/Simulator.hpp"

namespace gdfwr::game {

class RealEngineSimulator final : public gdfwr::fw::ISimulator {
public:
    explicit RealEngineSimulator(PlayLayer* pl);

    // Probes how the game has to be stepped (calibrateStepper: only a probe of the stepping and of the TPS, nothing is tuned to agree with anything) and
    // describes the environment. Restarts the level. Called once by the engine before the baseline.
    gdfwr::fw::EnvironmentInfo environment() override;
    gdfwr::fw::TrialReport runTrial(gdfwr::fw::TrialRequest const& rq) override;

    // While a job pumps, a run that has used up the time of this frame answers `pending` and goes on in the next frame (0 = no limit).
    void setSliceDeadline(double untilMs) { m_deadlineMs = untilMs; }
    void setSliceTicks(int n) { m_sliceTicks = n; }   // tests: cut every run after about this many ticks

    StepProbe const& probe() const { return m_probe; }
    // The last run that kept a full trace (the baseline replays and the canaries): for the report that compares the silent replay with the real playback.
    SilentRunFacts const& lastFullRun() const { return m_facts; }
    float startX() const { return m_startX; }

    // v0.4.9: step in the display frames of the last real playback (State::frameShape: one update() call per group of ticks) instead of one update() call per tick. The real game
    // keeps part of its bookkeeping per update() call, so the two differ where that matters (Wave challenge 11: a wave portal 3 ticks apart); the baseline gate still decides whether
    // this replay equals the real playback. canFrame() = there is a shape to copy and the game is stepped with update(); useFrameShape() asks for it (it takes effect where canFrame()).
    bool canFrame() const;
    // v0.4.13: gameClock = a run in display frames also gives the director's action manager the recorded dt of each real frame before the frame's steps, as the real game does
    // (SilentCfg::frameClock 2). Without it nothing moved the game's actions in display frames, so the cube left a slope with another rotation than in the real playback.
    void useFrameShape(bool on, bool gameClock = false);
    bool framed() const { return m_wantFrames && canFrame(); }

private:
    struct Active {
        bool on = false;
        uint64_t id = 0;
        int t = 0;
        size_t next = 0;
        int equalRun = 0, equalStart = -1;
        int prefix = 0;                  // v0.4.7: ticks before this one run the baseline's inputs (TrialRequest::prefixSafeUntilTick); 0 = no hint
        bool prefixDone = false;         // the route of the prefix has been taken over
        RouteSnapshot prev;
        gdfwr::fw::TrialReport rep;
        // v0.4.9: the display-frame mode (see useFrameShape)
        bool framed = false;
        FrameRun fr;                     // the display frame that was stepped last: its ticks are read one by one
        int frameEnd = 0;                // the first tick that is not in `fr`
        size_t shapeIdx = 0;             // the next group of State::frameShape
        RouteSnapshot lastPost;          // the route snapshot after the last tick that was read
    };
<<<<<<< HEAD
    void startRun(gdfwr::fw::TrialRequest const& rq);
    gdfwr::fw::TrialReport finish(gdfwr::fw::TrialRequest const& rq);
    uint64_t endStateHash() const;                   // v0.4.17: TrialReport::endState
    void captureSnapshot(int tick);                  // v0.4.17
=======
    bool startRun(gdfwr::fw::TrialRequest const& rq);   // false = the snapshot the request starts from could not be loaded
    bool canSnapshot() const;
    gdfwr::fw::TrialReport finish(gdfwr::fw::TrialRequest const& rq);
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    void noteRoute(int tick, RouteSnapshot const& cur);
    void applyGameClock();   // v0.4.13
    bool stepNextFrame(gdfwr::fw::TrialRequest const& rq, int t);   // v0.4.9: false = the run is over (rep filled: Invalid)

    PlayLayer* m_pl;
    Active m_a;
    StepProbe m_probe;
    bool m_envReady = false;
    gdfwr::fw::EnvironmentInfo m_env;
    float m_startX = 0.f, m_portalX = 0.f;
    double m_deadlineMs = 0.0;
    int m_sliceTicks = 0;
    SilentRunFacts m_facts;
<<<<<<< HEAD
    std::map<int, geode::Ref<CheckpointObject>> m_snapshots;   // v0.4.17: by tick; Ref keeps them alive across frames
    bool m_wantFrames = false;   // v0.4.9
    bool m_gameClock = false;    // v0.4.13
=======
    bool m_wantFrames = false;   // v0.4.9
    bool m_gameClock = false;    // v0.4.13
    std::map<int, geode::Ref<CheckpointObject>> m_snaps;   // v0.4.17: by the tick at whose start they were made
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
};

}  // namespace gdfwr::game
