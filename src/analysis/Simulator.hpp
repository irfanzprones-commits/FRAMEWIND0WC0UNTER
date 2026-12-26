// The ONLY interface between the analysis library and the game. A production ISimulator answers every question by running the real game engine;
// there is no other source of verdicts. (Test code may implement it with a toy game to test the LOGIC of the library; that never ships.)
//
// TICK CONVENTION (identical for the baseline and for every trial, and identical to the convention of core/Trace.hpp):
//   tick t = the t-th physics step of the level, counted from 0. The "state at the start of tick t" is the state BEFORE the inputs of tick t are
//   applied. Before the step of tick t the simulator applies, in list order, every input of the request whose tick is <= t and that has not been
//   applied yet; then it takes exactly one physics step. A death that happens in that step is reported with deathTick = t. The end of the level
//   that the game reports after that step is reported with endTick = t.
//   hashes[t] / samples[t] = the state at the start of tick t, so a Died / LevelEnd trial has endTick + 1 entries.
#pragma once
#include <climits>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Route.hpp"
#include "Sample.hpp"
#include "Types.hpp"

namespace gdfwr::fw {

struct EnvironmentInfo {
    std::string gameVersion, loaderVersion, modVersion;
    std::string stepMode;          // how the real engine is stepped, in words ("update", "direct", ...)
    std::string setup;             // the rest of the set-up of the silent run, in words (recorded with every result)
    std::string hashCoverage;      // what the state hash covers: a label. The library never claims a proof stronger than this.
    std::string routeCoverage;     // which events the route signature contains
    bool reportsPhysics = false;       // the simulator can report the PHYSICS hash (the state hash without the held-button flags): needed to tell raw from buffered presses
    bool reportsMode = false;          // the route starts with one Mode event (tick -1) for every player that exists and then lists every change of the mode: the mode each input is
                                       // applied in can be told (needed for the tap rule, see Search.hpp). A simulator that does not say so is never assumed to be in the cube.
    int tps = 240;
    bool tpsOk = true;
    int64_t levelId = 0;
    uint64_t levelHash = 0;
    int randomTriggers = 0;        // random triggers in the level: what happens after the first one depends on the random state
    std::string refusal;           // non-empty: this game / level cannot be analysed, and why
};

struct TrialRequest {
    uint64_t id = 0;                                   // the same id on every call that continues a run that answered `pending`
    const std::vector<InputEvent>* inputs = nullptr;   // the COMPLETE input list of this trial, in application order
<<<<<<< HEAD
    // Snapshot tier (v0.4.17, PracticeStart.hpp). 0 = from the level start (tier L0, the reference). > 0 = from the snapshot an earlier run of the same simulator made at that
    // tick: the report then covers the ticks from startTick on only (route events included), and ticksSimulated counts those only. No such snapshot = Invalid.
    int startTick = 0;
    std::vector<int> captureTicks;                     // make a snapshot of the state at the start of each of these ticks (those made are listed in capturedTicks)
    bool fromLevelStart = false;                       // this run is a reference (the baseline): a tier must pass it through unchanged
    bool wantEndState = false;                         // also report TrialReport::endState
=======
    int startTick = 0;                                 // 0 = from the level start (tier L0). > 0: from the snapshot that an earlier run made at this tick
                                                       // (PracticeStart.hpp); hashes, samples, route and physics hashes then begin at this tick
    // v0.4.17 (Use Practice Mode, PracticeStart.hpp):
    std::vector<int> captureTicks;                     // make a snapshot at the START of each of these ticks (TrialReport::capturedTicks says which were made)
    bool fromLevelStart = false;                       // this run must be a run from 0% whatever else is possible (the baseline)
    bool wantEndState = false;                         // report the state hash after the last step (TrialReport::endState)
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    // v0.4.7, the unchanged prefix. Every tick BEFORE `prefixSafeUntilTick` gets exactly the inputs of the baseline, so the run is the baseline's up to there (the game is
    // deterministic and the baseline was proven to repeat itself). The simulator may then skip the checks that can only have the baseline's answer (the level end, the route
    // snapshot) for those ticks, and take the route events of the prefix from `prefixRoute` (the baseline's route). It still steps every tick: this is NOT a snapshot tier.
    // 0 / nullptr = no hint (every check is made on every tick, as before). Hints are only given for a request whose inputs differ from the baseline's from that tick on.
    int prefixSafeUntilTick = 0;
    const Route* prefixRoute = nullptr;
    int horizonTick = INT_MAX;                         // last tick to simulate (inclusive), unless toCompletion
    bool toCompletion = false;                         // run until the game reports the end of the level or the player dies; horizon and rejoin are ignored
    int hardLimitTick = INT_MAX;                       // never simulate past this tick; a toCompletion run that gets there is Invalid
    // Early stop. From `rejoinAfterTick` on (>= 0), stop as soon as the state hash equals baselineHashes[t] for `rejoinTicks` ticks in a row.
    int rejoinAfterTick = -1;
    int rejoinTicks = 60;
    const std::vector<uint64_t>* baselineHashes = nullptr;
    // Report the PHYSICS hash (the state hash WITHOUT the held-button flags) at the start of every tick in [physFrom, physTo] that the run reaches.
    // Used to find out when a press first changes the player: by comparing a run with the same run without that click.
    int physFrom = -1, physTo = -1;
    bool wantTrace = false;                            // report the hash and the sample of every tick (and the physics hash of every tick)
    std::string tag;                                   // for logs only
};

struct TrialReport {
    bool pending = false;
    Termination end = Termination::Aborted;
    int endTick = -1;
    int deathTick = -1;
    uint8_t diedMask = 0;                              // bit0 = player 1, bit1 = player 2
    std::string killer;                                // what killed the player (log text)
    int rejoinStart = -1;                              // Rejoined: the first tick of the equal run
    Route route;                                       // everything the route signature observed, from tick 0
    std::vector<uint64_t> hashes;                      // wantTrace
    std::vector<Sample> samples;                       // wantTrace
    int physFrom = -1;                                 // the first tick of physHashes
    std::vector<uint64_t> physHashes;                  // physHashes[t - physFrom] for the requested ticks the run reached
    uint64_t finalHash = 0;                            // state hash at the start of the last simulated tick
<<<<<<< HEAD
    uint64_t endState = 0;                             // wantEndState: a hash of the state AFTER the last step
    std::vector<int> capturedTicks;                    // the ticks of captureTicks at which a snapshot was made
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    std::string endVia;                                // how the end of the level was recognised (log text)
    std::string invalidWhy;
    int invalidTick = -1;
    int ticksSimulated = 0;                            // cost accounting
<<<<<<< HEAD
=======
    std::vector<int> capturedTicks;                    // TrialRequest::captureTicks: the snapshots that were made
    uint64_t endState = 0;                             // TrialRequest::wantEndState
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
};

class ISimulator {
public:
    virtual ~ISimulator() = default;
    virtual EnvironmentInfo environment() = 0;
    virtual TrialReport runTrial(const TrialRequest& rq) = 0;
};

}  // namespace gdfwr::fw
