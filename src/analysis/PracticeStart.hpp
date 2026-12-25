// USE PRACTICE MODE (v0.4.17): start the trials from a checkpoint instead of from 0%.
//
// The engine keeps asking for runs in ABSOLUTE ticks from the level start and gets reports in the same form: nothing about windows, ticks or percentages
// changes. CheckpointSimulator sits between the engine and the simulator and only changes HOW a run is produced: a run whose inputs equal the baseline's
// before the checkpoint is started from a snapshot taken there, and the part before it is filled in from the baseline (the game is deterministic, so that
// part is what a run from 0% would have reported).
//
// The snapshot is taken in the macro's OWN run (never the hand-played state of the person's checkpoint, which only says WHERE to start), and it is used
// only after it has been shown to be equal to a run from 0%:
//   1. Capture   one more run from 0% that makes the snapshot(s); it must repeat the baseline tick for tick.
//   2. Verify    the unchanged macro from the snapshot to the end of the level must equal the baseline tick for tick (state, route, end, hit box).
//   3. Spot      the first few CHANGED runs are run both ways and compared; the run from 0% is the answer that is used.
// The engine's canaries then go through the snapshot too, for as long as the analysis runs. Whenever any of this fails, every further run starts at 0%.
#pragma once
#include <string>
#include <vector>

#include "Simulator.hpp"

namespace gdfwr::fw {

inline constexpr int kPracticeMinTick = 240;        // a checkpoint earlier than one second saves nothing worth proving
inline constexpr int kPracticeCandidates = 4;       // how many snapshot ticks are tried, the latest first
inline constexpr int kPracticeSpacing = 30;         // ticks between two of them at least
inline constexpr int kPracticeSpotChecks = 4;

// The first input at or after `tick` (inputs are in tick order); inputs.size() = none.
size_t firstInputAtOrAfter(const std::vector<InputEvent>& inputs, int tick);
// The first tick at which two input lists differ (INT_MAX = they are the same).
int firstDifferentTick(const std::vector<InputEvent>& a, const std::vector<InputEvent>& b);
// Ticks at which a snapshot may be taken for a checkpoint at `checkpointTick`, the latest first. A snapshot tick lies at least `margin` ticks before the
// checkpoint (so that clicks just after it can be moved earlier), and no button is held there, or was released in the two ticks before it: the game's
// checkpoint does not restore a held button.
std::vector<int> practiceCaptureTicks(const std::vector<InputEvent>& inputs, int checkpointTick, int margin);

class CheckpointSimulator final : public ISimulator {
public:
    CheckpointSimulator(ISimulator& inner, std::vector<int> captureTicks, int spotChecks = kPracticeSpotChecks);

    EnvironmentInfo environment() override { return inner_.environment(); }
    TrialReport runTrial(const TrialRequest& rq) override;

    bool active() const { return phase_ == Phase::Active; }
    int startTick() const { return active() ? start_ : -1; }     // the tick runs start from now (-1 = 0%)
    bool everUsed() const { return used_ > 0; }
    uint64_t runsFromCheckpoint() const { return used_; }
    const std::string& whyOff() const { return why_; }           // empty while nothing has failed

private:
    enum class Phase : uint8_t { Capture, Verify, Active, Off };
    TrialRequest wholeRun() const;                                // the unchanged macro, to the end, with a full trace
    void off(std::string why);
    void splice(TrialReport& r, const TrialRequest& rq) const;    // fills in the part before start_ from the baseline
    bool eligible(const TrialRequest& rq) const;

    ISimulator& inner_;
    std::vector<int> wanted_, captured_;
    Phase phase_ = Phase::Capture;
    std::string why_;
    bool haveRef_ = false;
    TrialReport ref_;
    std::vector<InputEvent> refInputs_;
    int hardLimit_ = INT_MAX;
    int start_ = 0;
    size_t candidate_ = 0;
    int checksLeft_ = 0;
    uint64_t used_ = 0, ids_ = 0;
    uint64_t prepId_ = 0;                                         // id of the capture / verify run in flight (0 = none)
    struct Job { uint64_t outer = 0, fastId = 0, fullId = 0; bool checking = false; TrialReport fast; } job_;
};

}  // namespace gdfwr::fw
