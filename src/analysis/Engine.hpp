// The orchestrator. It owns the order of work and nothing else; every verdict comes from the ISimulator and every decision about a window from
// InputSearch / DeadProbe / Judge. It is a state machine driven ONE TRIAL AT A TIME (`step()`), so a UI can run it in slices and cancel it.
//
//   Baseline   N replays of the unchanged macro must agree tick for tick and agree with what is known about the original run (Baseline.hpp).
//              If not, NOTHING is measured and the first difference is reported.
//   Dead       every click is removed alone, cumulatively (Dead.hpp).
//   Search     one InputSearch per input, in order.
//   Canary     every `canaryEvery` trials, and once at the end, the baseline is replayed again. If it no longer replays identically, something leaked
//              from one trial into the next: the run stops, and every window measured since the last good canary is marked Unstable.
#pragma once
#include <memory>
#include <set>

#include "Dead.hpp"

namespace gdfwr::fw {

struct EngineOptions {
    SearchOptions search;
    BaselineOptions baseline;
<<<<<<< HEAD
    bool baselineOnly = false;       // v0.5.0 (Verify): stop once the baseline gate has passed or refused; nothing is measured
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    bool pruneDead = true;
    int canaryEvery = 40;            // 0 = never
    uint64_t maxTrials = 0;          // 0 = unlimited. When reached, the run stops and says so; the unfinished window is Unknown.
    int firstInput = 0;              // analyse the inputs [firstInput, lastInput] (lastInput < 0 = to the end)
    int lastInput = -1;
    std::set<uint32_t> skipSeqs;     // inputs that are replayed but not measured (e.g. the synthetic last release of a macro that ends while holding)
    // The TAP RULE (see Search.hpp). After the baseline the mode of every input is read from the route: in a tap mode (cube, ufo, ball, spider, swing) a press is measured
    // alone and its release is not measured at all. Needs a simulator that reports the mode (EnvironmentInfo::reportsMode); without one the rule is not applied and the
    // result says so. Off = every input is measured, as before.
    bool tapRule = false;
    // The WAVE RULE (see Search.hpp; only with the Linked model). After the baseline the mode of every input is read from the route: a pair of clicks that is applied in the
    // wave moves its partner by what keeps the height of the wave, not by the same number of ticks. Needs a simulator that reports the mode; without one the rule is not
    // applied and the result says so. Off = the plain linked move, as in 0.4.5.
    bool waveRule = false;
    // v0.4.8 (see THE LEFTOVER HALF TICK in Search.hpp; only with the wave rule applied). A click whose partner cannot keep the height exactly (an odd offset of a flat turn) is
    // judged until the next click of the player instead of to the end of the level, so it reads what the click itself allows, not the tightest place far later in the level.
    // Off = the wave rule of 0.4.6 and 0.4.7 (every pass a real run to the end).
    bool waveLocal = false;
    // v0.4.16 (THE DESYNC RULE in Search.hpp): the downstream survival check, in every mode. An offset whose click survives but whose later recorded ticks do not is counted
    // and marked as a desync tick. It takes the place of waveLocal. Needs no mode; with a simulator that reports it, the release of a tap is skipped as a downstream input.
    bool desyncRule = false;
    int desyncRange = 3;             // 1 .. 12: how far the check may move the next input, either way
    // v0.4.7. The REPEAT phase runs both samples of every edge once more to catch a game that answers the same trial differently. The baseline gate already replays the unchanged
    // macro `baseline.replays` times and the canaries re-run it between inputs, so for a level WITHOUT random triggers a repeat of a trial only repeats what the engine does by
    // construction. With this on, `search.repeats` is set to 0 when the level has no random trigger (the result's options say repeats = 0, so nobody reads it as checked).
    // Off (the library default, and what every older result means) = `search.repeats` is used as given.
    bool repeatsOnlyWithRandom = false;
    // v0.4.15, the grid test (Result.hpp): after the windows, every combination of the clicks at these recorded ticks, each moved by up to `gridRange`. Empty = no grid.
    // It is not part of OptionsSnapshot: it changes no window.
    std::vector<int> gridTicks;
    int gridRange = 3;
    std::string gridError;           // the list of ticks could not be read: the grid is not run and the result says why
};
// "581, 620, 671" -> {581, 620, 671}. Anything that is not a number, a comma, a semicolon or a space sets `error` and returns nothing.
std::vector<int> parseTickList(const std::string& text, std::string& error);
// The grid test in words, for the result screen and the log: counts, then up to `maxPasses` passing combinations. Empty when no grid was asked for.
std::vector<std::string> gridSummaryLines(const ResultStore& r, size_t maxPasses = 30);
OptionsSnapshot snapshotOf(const EngineOptions& o);

enum class Phase : uint8_t { Baseline, Dead, Search, Grid, Finished };
const char* phaseName(Phase p);

struct Progress {
    Phase phase = Phase::Baseline;
    size_t done = 0, total = 0;      // inside the phase: replays / clicks / inputs
    int currentInput = -1;
    uint64_t trials = 0, ticksSimulated = 0;
    std::string text;                // one line for a progress bar
};

class Engine {
public:
    // `inputs` must be in application order (ticks ascending), start with a press and alternate per player.
    Engine(ISimulator& sim, std::vector<InputEvent> inputs, EngineOptions opt, ResultHeader headerSeed);
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Earlier results of the SAME macro against the SAME baseline with the SAME settings are kept and not measured again (checked after the baseline).
    void resumeFrom(ResultStore previous);
<<<<<<< HEAD
    // v0.4.17: the windows of an earlier result for inputs OUTSIDE [firstInput, lastInput] stay in this result, when it is of the same measurement (checked like resumeFrom).
    void keepOutsideRange(ResultStore previous) { outside_ = std::move(previous); }
=======
    // v0.4.17: the windows of an earlier result of the same measurement for inputs OUTSIDE [firstInput, lastInput] stay in this one, so that measuring a
    // section does not throw the rest of a result away.
    void keepOutsideRange(ResultStore previous);
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

    bool step();                      // at most one runTrial() call; true while there is more to do
    void run() { while (step()) {} }
    void cancel() { cancelled_ = true; }

    bool finished() const { return phase_ == Phase::Finished; }
    const BaselineFailure* baselineFailure() const { return baselineFailure_ ? &*baselineFailure_ : nullptr; }
    const BaselineRecord* baseline() const { return baseline_ ? &*baseline_ : nullptr; }
    const ResultStore& result() const { return store_; }
    Progress progress() const;
    uint64_t trials() const { return trials_; }

private:
    enum class Role : uint8_t { Baseline, Canary, DeadProbe, Search, Grid };
    struct Pending {
        bool has = false;
        Role role = Role::Baseline;
        TrialRequest rq;
        std::vector<InputEvent> inputs;   // owned list for Search / Canary requests (Baseline and Dead requests point into their owners)
        Query q;
    };
    bool plan();
    bool planBaseline();
    bool planDead();
    bool planSearch();
    bool planGrid();
    bool planCanary();
    bool gridRequested() const { return !opt_.gridTicks.empty() || !opt_.gridError.empty(); }
    void startGridPhase();
    void stopGrid(const std::string& why);
    void dispatch(TrialReport rep);
    void startSearchPhase();
    void prepareSearch();
    void pushRecord(WindowRecord w);
    void stopRun(const std::string& code, const std::string& message);
    void finishRun();
    void finalizeHeader();
    bool inRange(size_t index) const { return int(index) >= opt_.firstInput && (opt_.lastInput < 0 || int(index) <= opt_.lastInput); }
    uint64_t nextId() { return ++idCounter_; }
    std::string validateInputs() const;
<<<<<<< HEAD
    bool sameMeasurement(const ResultStore& other) const;
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

    ISimulator& sim_;
    std::vector<InputEvent> inputs_;
    EngineOptions opt_;
    ResultStore store_;
    Phase phase_ = Phase::Baseline;
    EnvironmentInfo env_;
    std::unique_ptr<BaselineBuilder> builder_;
    std::optional<BaselineRecord> baseline_;
    std::optional<BaselineFailure> baselineFailure_;
    Pending pending_;
    uint64_t idCounter_ = 0, trials_ = 0, ticks_ = 0;

    std::vector<Click> clicks_;
    std::vector<InputEvent> current_;           // the macro without the clicks found dead so far
    size_t deadIdx_ = 0;
    std::unique_ptr<DeadProbe> probe_;
    std::set<uint32_t> deadSeqs_;
    std::map<uint32_t, std::string> deadNote_;  // by the seq of the press

    bool searchPrepared_ = false;
    std::vector<size_t> todo_;
    size_t searchPos_ = 0;
    std::unique_ptr<InputSearch> search_;
    std::set<size_t> resumedInputs_;
<<<<<<< HEAD
    std::optional<ResultStore> resume_;
    std::optional<ResultStore> outside_;       // keepOutsideRange
=======
    std::optional<ResultStore> resume_, carry_;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

    size_t gridVerified_ = 0;                   // grid rows made before the last good canary
    int gridLastChanged_ = 0;
    bool finalGridCanaryDone_ = false;
    int trialsSinceCanary_ = 0, canaries_ = 0, invalidRun_ = 0;
    std::vector<size_t> unverified_;            // indices into store_.records measured since the last good canary
    bool cancelled_ = false, started_ = false, finalCanaryDone_ = false;
};

}  // namespace gdfwr::fw
