// The ordered pass/fail rules of a trial (design plan, "When a trial passes"). The simulator only reports FACTS (how the run ended, what route it
// saw, hashes); every decision about what that means is made here, in one place, so it can be tested without a game.
//
//   1. the player dies                                  -> Death
//   2. the route differs from the baseline's            -> Diverged (reported separately from a death, never counted as a pass)
//   3. the state became the baseline's again            -> Pass, proof Rejoined   (strength limited by what the state hash covers)
//   4. the level end was reached alive and on route     -> Pass, proof Completed
//   5. the horizon was reached alive and on route       -> Pass, proof Local
// A run that could not be judged (a step was not exactly one 1/240 s step, the level did not end in time, ...) is Invalid and counts for nothing.
#pragma once
#include <optional>
#include <string>

#include "Baseline.hpp"

namespace gdfwr::fw {

struct Outcome {
    Verdict verdict = Verdict::Invalid;
    PassProof proof = PassProof::None;
    Termination end = Termination::Aborted;
    int deathTick = -1;
    int endTick = -1;
    int routeIndex = -1;                 // Diverged: the first differing route event
    bool havePhys = false;               // the physics hash at JudgeContext::physAt was reported
    uint64_t phys = 0;
    std::string note;                    // human text: why Invalid / the route difference
    std::string killer;                  // Death: what killed the player, in the simulator's words (empty when it does not say). Not part of sameAs.
    bool pass() const { return verdict == Verdict::Pass; }
    // Do two runs of the SAME trial agree (used to detect an unstable measurement)? Compares what is reproducible: verdict, proof, how it ended,
    // the death tick, the route index and the physics hash.
    bool sameAs(const Outcome& o) const;
};

struct JudgeContext {
    const BaselineRecord* base = nullptr;
    int lastChangedTick = 0;             // the last tick at which this trial's inputs can differ from the baseline's (the old AND the new tick of a moved input)
    int physAt = -1;                     // extract the physics hash at the start of this tick from the report (-1 = none)
};
Outcome judge(const JudgeContext& cx, const TrialReport& rep);

}  // namespace gdfwr::fw
