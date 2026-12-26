// The baseline gate. No window is reported unless the UNCHANGED macro, replayed by the real engine, reproduces itself tick for tick (N replays,
// identical state hashes, route, end tick) AND agrees with what is known about the original run. A failure names the first thing that differs.
#pragma once
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Simulator.hpp"

namespace gdfwr::fw {

// What the baseline was compared with (the strongest evidence that was available).
struct OriginalCheck {
    enum class Kind : uint8_t { None = 0, EndBound, RealPlayback };
    Kind kind = Kind::None;
    bool ok = true;
    int firstMismatchTick = -1;
    int ticksCompared = 0;
    std::string detail;
    // v0.4.5: the real playback and the silent replay differed at a few ticks, but only as a short settling of the player on a surface that both runs recover from
    // (core/Original.hpp, classifyDifferences). `ok` is true then; these say what was accepted so that the result can say it too. 0 = nothing was accepted.
    int transientTicks = 0, transientFirst = -1, transientLast = -1;
<<<<<<< HEAD
    // v0.5.0: only for a baseline that stopped at a tick: the runs differ only in a short settling that could not be seen to heal before the stop.
    bool unsettled = false;
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
};
const char* originalKindName(OriginalCheck::Kind k);

struct BaselineRecord {
    std::vector<InputEvent> inputs;        // the inputs that were replayed
    int endTick = -1;
    std::vector<uint64_t> hashes;          // hashes[t], t = 0..endTick
    std::vector<Sample> samples;
    Route route;
    std::vector<uint64_t> physHashes;      // physHashes[t], t = 0..endTick (empty when the simulator does not report them)
    uint64_t finalHash = 0;
    std::string endVia;
    int replays = 0;                       // how many identical replays were proven
<<<<<<< HEAD
    bool stoppedAtTick = false;            // the replays ended at BaselineOptions::stopTick, not at the end of the level: endTick is that tick
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    OriginalCheck original;
    EnvironmentInfo env;
    uint64_t digest() const;               // over the hashes, the route and the end tick: ties a result file to the baseline it was measured against
};
using OriginalCheckFn = std::function<OriginalCheck(const BaselineRecord&)>;

struct Mismatch {
    std::string field;   // "state-hash" | "route" | "end-tick" | "termination"
    int tick = -1;
    std::string detail;
};
// Compares two full traces (both wantTrace). nullopt = identical on state hash, route, end tick and termination.
std::optional<Mismatch> firstMismatch(const TrialReport& reference, const TrialReport& other);

struct BaselineFailure {
    std::string code;    // BASELINE_DIED | BASELINE_NO_END | BASELINE_INVALID | BASELINE_DESYNC | BASELINE_ORIGINAL_MISMATCH | BASELINE_NO_REAL_PLAYBACK | BASELINE_REFUSED
    int tick = -1;
    std::string message;
    std::optional<Mismatch> mismatch;
<<<<<<< HEAD
    bool unsettled = false;   // OriginalCheck::unsettled
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
};

struct BaselineOptions {
    int replays = 2;                       // >= 2: one replay can only prove that the game did something, not that it repeats
    int hardLimitTick = INT_MAX;           // a replay that has not ended by then is Invalid
    int recordedEndTick = 0;               // the tick at which the ORIGINAL run's levelComplete() fired (0 = unknown). The level end of a replay must not be later.
    bool requireRealPlayback = false;      // the baseline must have been compared with a real playback of this macro
<<<<<<< HEAD
    int stopTick = INT_MAX;                // v0.5.0 (Verify): the replays end after this tick (inclusive). Every other check is the same. INT_MAX = to the end of the level.
    std::string subject = "unchanged macro";   // what the messages call the macro that is replayed
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    OriginalCheckFn original;              // compares the baseline with a real playback; may return kind None when there is none
};

// Stepwise builder (the engine drives it one trial at a time; tests can drive it directly).
class BaselineBuilder {
public:
    BaselineBuilder(std::vector<InputEvent> inputs, BaselineOptions opt, EnvironmentInfo env);
    TrialRequest nextRequest(uint64_t id) const;   // a toCompletion + wantTrace run of the unchanged inputs
    enum class State { NeedMore, Done, Failed };
    State feed(TrialReport report);                // the finished report of the latest request
    bool failed() const { return failure_.has_value(); }
    const BaselineFailure& failure() const { return *failure_; }
    const BaselineRecord& record() const { return rec_; }
    BaselineRecord takeRecord() { return std::move(rec_); }
    int replaysDone() const { return done_; }
private:
    State fail(std::string code, int tick, std::string msg, std::optional<Mismatch> m = std::nullopt);
    BaselineOptions opt_;
    BaselineRecord rec_;
    TrialReport ref_;
    int done_ = 0;
    std::optional<BaselineFailure> failure_;
};

// The check of the baseline against a re-run (used between inputs as a canary): same trace, same route, same end.
std::string describeMismatch(const Mismatch& m);

}  // namespace gdfwr::fw
