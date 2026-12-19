// The ONLY source of verdicts of the analysis: it restarts the level and steps the REAL game engine tick by tick, applying the trial's inputs through the
// same call the real playback uses (GJBaseGameLayer::handleButton, immediately before the step), and REPORTS FACTS. It decides nothing about windows: how a
// trial is judged (death / route / rejoin / horizon) is src/analysis/Judge.hpp, so it can be tested without a game.
//
// What this adapter does NOT do, on purpose (docs/ANALYSIS_STATUS.md):
//  - no snapshot / checkpoint tier: every trial starts from the level start (tier L0, the reference). A faster tier has to be PROVEN equal to this one first.
//  - no fake or estimated verdict of any kind: a trial that cannot be run exactly (a step that was not one 1/240 s physics step) is reported INVALID.
//  - no hooks that are not already in the mod: the route signature sees the player-state transitions only (see EnvironmentInfo::routeCoverage).
#pragma once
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
    };
    void startRun(gdfwr::fw::TrialRequest const& rq);
    gdfwr::fw::TrialReport finish(gdfwr::fw::TrialRequest const& rq);
    void noteRoute(int tick, RouteSnapshot const& cur);

    PlayLayer* m_pl;
    Active m_a;
    StepProbe m_probe;
    bool m_envReady = false;
    gdfwr::fw::EnvironmentInfo m_env;
    float m_startX = 0.f, m_portalX = 0.f;
    double m_deadlineMs = 0.0;
    int m_sliceTicks = 0;
    SilentRunFacts m_facts;
};

}  // namespace gdfwr::game
