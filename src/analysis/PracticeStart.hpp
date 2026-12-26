// USE PRACTICE MODE (v0.4.17): start each trial from a checkpoint shortly before the click it moves, instead of from 0%.
//
// The engine keeps asking for runs in ABSOLUTE ticks from the level start and gets reports in the same form: nothing about windows, ticks or percentages
// changes. CheckpointSimulator sits between the engine and the simulator and only changes HOW a run is produced: a run whose inputs equal the baseline's
// before a snapshot is started from the latest such snapshot, and the part before it is filled in from the baseline (the game is deterministic, so that
// part is what a run from 0% would have reported).
//
// The snapshots are placed automatically, one shortly before each measured click (at most about kPracticeMaxSnapshots of them), in the macro's OWN run.
// One is used only after it has been shown to be equal to a run from 0%:
//   1. Capture   one more run from 0% that makes all the snapshots; it must repeat the baseline tick for tick.
//   2. Verify    before a snapshot is first used: the unchanged macro from it to the end of the level must equal the baseline tick for tick
//                (state, route, end, hit box). A snapshot that fails is never used; the next earlier one is taken instead.
//   3. Spot      some CHANGED runs are run both ways and compared; the run from 0% is the answer that is used. A difference switches all snapshots off.
// The engine's canaries take turns between the verified snapshots and 0%. Whenever no snapshot can be used, a run starts at 0%.
#pragma once
#include <string>
#include <vector>

#include "Simulator.hpp"

namespace gdfwr::fw {

inline constexpr int kPracticeMinTick = 240;        // a checkpoint earlier than one second saves nothing worth proving
inline constexpr int kPracticeMaxSnapshots = 100;   // about one for every 1% of the level: each is a game checkpoint held in memory
inline constexpr int kPracticeMinSpacing = 120;     // ticks between two of them at least (half a second)
inline constexpr int kPracticeSpotChecks = 4;       // changed runs compared both ways at the start ...
inline constexpr int kPracticeSpotEvery = 8;        // ... and one more for every this many further snapshots that pass
inline constexpr int kPracticeMaxFails = 4;         // after this many failed snapshots in a row no further one is tried

// The first input at or after `tick` (inputs are in tick order); inputs.size() = none.
size_t firstInputAtOrAfter(const std::vector<InputEvent>& inputs, int tick);
// The first tick at which two input lists differ (INT_MAX = they are the same).
int firstDifferentTick(const std::vector<InputEvent>& a, const std::vector<InputEvent>& b);
// Ticks at which snapshots are taken (ascending): for each click from `firstInput` on, the latest tick at least `margin` ticks before it (so that the click
// can be moved earlier) at which no button is held and none was released in the tick before: the game's checkpoint does not restore a held button.
// Ticks closer together than kPracticeMinSpacing (or 1/kPracticeMaxSnapshots of the macro, if that is more) share one snapshot.
std::vector<int> practiceSnapshotTicks(const std::vector<InputEvent>& inputs, size_t firstInput, int margin);

class CheckpointSimulator final : public ISimulator {
public:
    CheckpointSimulator(ISimulator& inner, std::vector<int> captureTicks, int spotChecks = kPracticeSpotChecks);

    EnvironmentInfo environment() override { return inner_.environment(); }
    TrialReport runTrial(const TrialRequest& rq) override;

    bool active() const { return phase_ == Phase::Active; }
    int snapshotsMade() const { return int(snaps_.size()); }
    int snapshotsPassed() const { return passed_; }
    int snapshotsFailed() const { return failed_; }
    int lastStartTick() const { return lastStart_; }              // where the latest accepted run from a snapshot began (-1 = none yet)
    bool everUsed() const { return used_ > 0; }
    uint64_t runsFromCheckpoint() const { return used_; }
    bool suspect() const { return suspect_; }                     // a spot check failed AFTER runs from a snapshot had been accepted
    const std::string& whyOff() const { return why_; }           // why ALL snapshots are off (empty while they are not)
    const std::string& firstFailure() const { return failure_; }  // why the first snapshot that failed did

private:
    enum class Phase : uint8_t { Capture, Active, Off };
    enum class Check : uint8_t { Untested, Passed, Failed };
    struct Snap { int tick = 0; Check check = Check::Untested; };
    TrialRequest wholeRun() const;                                // the unchanged macro, to the end, with a full trace
    void off(std::string why);
    void splice(TrialReport& r, const TrialRequest& rq, int start) const;   // fills in the part before `start` from the baseline
    int choose(const TrialRequest& rq);                           // the snapshot this run starts from (-1 = 0%)
    void verify(size_t k, const TrialReport& r);

    ISimulator& inner_;
    std::vector<int> wanted_;
    std::vector<Snap> snaps_;                                     // ascending
    Phase phase_ = Phase::Capture;
    std::string why_, failure_;
    bool haveRef_ = false, suspect_ = false;
    TrialReport ref_;
    std::vector<InputEvent> refInputs_;
    int hardLimit_ = INT_MAX;
    int checksLeft_ = 0;
    int passed_ = 0, failed_ = 0, failsInRow_ = 0, lastStart_ = -1;
    uint64_t used_ = 0, ids_ = 0, canaries_ = 0;
    uint64_t prepId_ = 0;                                         // id of the capture / verify run in flight (0 = none)
    struct Job { bool live = false, checking = false; int snap = -1; uint64_t outer = 0, fastId = 0, fullId = 0; TrialReport fast; } job_;
};

}  // namespace gdfwr::fw
