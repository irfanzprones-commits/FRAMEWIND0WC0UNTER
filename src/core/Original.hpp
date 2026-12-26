// Evidence about the ORIGINAL run for the baseline gate (analysis/Baseline.hpp). The strongest evidence the mod can have is a REAL playback of the same
// macro: the real game, running the real loop, with the real inputs. Its trace (core/Trace.hpp) is compared with the baseline of the silent replay
// tick for tick. This is a GATE, not a diagnostic: the silent replay is never adjusted to agree with the real playback; if they differ, nothing is
// measured and the first difference is reported.
#pragma once
#include <string>

#include "Trace.hpp"
#include "analysis/Baseline.hpp"

namespace gdfwr {

inline constexpr int kOriginalMinCoveragePercent = 95;   // the real trace must have seen at least this share of the ticks of the silent replay

// v0.4.5: SHORT SETTLING DIFFERENCES. Reported on a long level (KOCMOC unleashed lay, 2511 ticks): the real playback and the silent replay were equal at every tick but 7 to 10,
// all within 10 ticks of each other, right after the player landed on a surface: x equal, y within 0.5 of the surface, the vertical speed jumping between +-5.8 and 0 for a few
// ticks, and equal again from then on to the end of the level. The two runs call the game with another frame structure (the real game 2 ticks per frame, the silent replay 1),
// and how the game settles a landing player is the one thing that depends on it. A difference that is only that is no evidence that the silent replay plays another level,
// and refusing to measure for it made Analyze useless on that level. It is accepted - and said, in the result - only when ALL of this holds:
//  - x of both players is equal at every tick (a horizontal difference is never a settling);
//  - y differs by at most kTransientMaxDy at every differing tick;
//  - the differing ticks are at most kTransientMaxTicks, in at most kTransientMaxEpisodes episodes (separated by kTransientGap equal ticks) of at most kTransientMaxSpan ticks;
//  - the two runs are equal again for the last kTransientReconverge ticks that were compared (the difference healed, it did not start a different run);
//  - no input of the macro lies from kTransientInputBefore ticks before an episode to kTransientInputAfter ticks after it (a difference next to a click is about the click).
// The setting "Accept short settling differences" (fw-accept-transient, default on) turns it off: then every difference refuses, as in 0.4.4.
inline constexpr float kTransientMaxDy = 1.0f;
inline constexpr int kTransientMaxTicks = 48, kTransientMaxEpisodes = 3, kTransientMaxSpan = 16, kTransientGap = 8, kTransientReconverge = 60;
inline constexpr int kTransientInputBefore = 8, kTransientInputAfter = 2;

struct TransientDiff {
    bool only = false;                 // every difference found is a short settling difference (and there is at least one)
<<<<<<< HEAD
    bool unsettled = false;            // every rule holds except that the compared part ends too soon after the last difference
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    int ticks = 0, episodes = 0, first = -1, last = -1;
    float maxDy = 0.f, maxDvy = 0.f;
    std::string why;                   // when !only and there are differences: the first rule that was broken, in words
};
// `sim` = the silent replay's samples, `real` = the real playback as one sample per tick, `inputs` = the macro's inputs (may be empty).
TransientDiff classifyDifferences(std::vector<Sample> const& sim, TickSeries const& real, std::vector<fw::InputEvent> const& inputs, float eps = kTraceEpsilon);

<<<<<<< HEAD
// The tick at which a playback that ended as Died did so.
int realDeathTick(const RealTrace& real);

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
// Why a real playback is not usable as evidence for THIS macro on THIS level ("" = it is usable). A playback that DIED is usable (it contradicts the silent replay).
std::string realPlaybackProblem(const RealTrace* real, uint64_t macroHash, int64_t levelId);

// kind None  : there is no usable real playback of THIS macro on THIS level (none, of another macro, unfinished, truncated, too few ticks) - not evidence.
// kind RealPlayback, ok = true : the real playback completed the level and every tick of the silent replay equals it (within kTraceEpsilon).
// kind RealPlayback, ok = false: it does not; firstMismatchTick and detail say where and how.
// acceptTransient (v0.4.5, setting fw-accept-transient): see classifyDifferences above.
fw::OriginalCheck compareWithRealPlayback(const fw::BaselineRecord& base, const RealTrace* real, uint64_t macroHash, int64_t levelId, bool acceptTransient = true);

// One line of what the evidence is (for the result popup and the log).
std::string describeOriginalCheck(const fw::OriginalCheck& c);

}  // namespace gdfwr
