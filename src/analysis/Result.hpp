// What the analysis produces, and everything needed to understand it later without re-running the game: one WindowRecord per input, plus a header
// with the environment, the settings, and what the baseline was proven against.
#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Baseline.hpp"
#include "Interval.hpp"
#include "Judge.hpp"

namespace gdfwr::fw {

// How the raw window (presses that act immediately) was obtained.
enum class RawBasis : uint8_t {
    NotApplicable = 0,   // releases have no buffer: raw == effective
    Counterfactual,      // a press is "immediate" when the physical state one tick after it differs from the same run WITHOUT that click
    Unresolved,          // could not be told (the simulator reports no physics hash, or the comparison run did not reach far enough): `raw` is empty and NOT a measurement
};
const char* rawBasisName(RawBasis b);

namespace SampleFlag { inline constexpr uint8_t Confirmed = 1, ScreenFalsePass = 2, Repeated = 4; }
// v0.4.6: `SampleRec::partnerTau` when the partner moved by the same offset as the click itself (every sample of every older result, and every sample of a click
// that the wave rule does not touch).
inline constexpr int16_t kPartnerAsTau = INT16_MIN;
struct SampleRec {                // one tested offset
    int16_t tau = 0;
    Verdict verdict = Verdict::Invalid;
    PassProof proof = PassProof::None;
    int32_t deathTick = -1;       // Death
    int32_t routeIndex = -1;      // Diverged: the first differing route event
    uint8_t flags = 0;
    // v0.4.6 (the wave rule, Search.hpp): how far the PARTNER click moved in the run that decided this sample. kPartnerAsTau = by `tau`, as in every older result.
    int16_t partnerTau = kPartnerAsTau;
    int partnerShift() const { return partnerTau == kPartnerAsTau ? int(tau) : int(partnerTau); }
};

// A death MORE than this many ticks after the last moved input acts (half a second; one cube jump lasts about 90 ticks) is taken to have come from a LATER part of
// the level, not from the click: the run had left the click far behind. This is a hint for the reader (the result screen does not call such a window "frame
// perfect"); it is not part of the measurement, and the exports give the death tick itself.
inline constexpr int kLaterLimitTicks = 120;

struct EdgeBlocker {              // how one side of a window ends: the first offset outside it, and what happened there
    bool tested = false;          // that offset was tested
    int tau = 0;                  // the offset, counted from the recorded tick
    Verdict verdict = Verdict::Invalid;
    int deathTick = -1;           // Death: the tick at which the run died
    int ticksAfter = 0;           // Death: deathTick minus the tick at which the last moved input acts in that run
    bool later = false;           // Death more than kLaterLimitTicks after the last moved input: a LATER part of the level ends the window, not the click itself
};

struct WindowRecord {
    uint32_t input = 0;           // index of the input in the macro order (all inputs of all players)
    uint8_t player = 0;
    Edge edge = Edge::Press;
    int32_t tick = 0;
    uint32_t seq = 0;
    float progress = 0;           // tick / level end tick
    Status status = Status::Unknown;
    Limit limitEarly = Limit::None, limitLate = Limit::None;   // why the primary window stops on each side
    bool totalExact = true;       // no piece of the window touches a limit (the total passing time is exact)
    IntervalSet effective;        // all passing offsets from the recorded tick, including early presses that wait in the buffer
    IntervalSet raw;              // passing offsets counted from the action time (`rawOrigin`): only presses that act immediately
    RawBasis rawBasis = RawBasis::NotApplicable;
    int rawOrigin = 0;            // the offset at which the recorded press ACTS (0 unless the recorded press is itself buffered)
    int rangeLo = 0, rangeHi = 0; // the offsets that were tested: nothing is claimed outside this range
    int resolution = 1;           // ticks between samples
    bool toCompletion = false;    // the edges of the window were confirmed by runs to the end of the level
    int screenHorizon = 0;        // ticks past the last changed input that screening runs were followed (0 = to the end)
    uint32_t trials = 0;
    uint32_t screenFalsePasses = 0;   // offsets that screening called a pass and the run to the end of the level did not
    bool linked = false;          // the next input of the same player moved along with this one (WindowModel::Linked and the input had a partner); false: it moved alone
    int32_t partnerTick = -1;     // the recorded tick of that partner (-1 = none)
    std::string note;             // short reason for Unknown / Unstable / Dead
    std::vector<SampleRec> samples;

    std::optional<Interval> primaryEffective() const { return effective.pieceContaining(0); }
    std::optional<Interval> primaryRaw() const { return raw.pieceContaining(0); }
    // The headline width: the raw primary window; when the raw window could not be resolved the effective one is NOT substituted silently
    // (headlineIsRaw() tells which one the number is).
    bool rawResolved() const { return rawBasis == RawBasis::NotApplicable || rawBasis == RawBasis::Counterfactual; }
    int headlineTicks() const;    // 0 when nothing can be claimed (Unknown / Unstable / Dead / raw unresolved)
    int effectiveTicks() const;
    bool headlineAtLeast() const { return status == Status::AtLeast; }
    // What ended the window on each side. blockerAt(): the sample at one offset. headlineBlockers(): the first offsets outside the HEADLINE window (the raw primary
    // piece, or the effective one when the raw window could not be resolved); nothing tested = `tested` false.
    EdgeBlocker blockerAt(int tau) const;
    EdgeBlocker headlineBlockerEarly() const;
    EdgeBlocker headlineBlockerLate() const;
};

struct OptionsSnapshot {          // every setting that can change a result
    int scanRange = 12, extendMax = 60, screenHorizon = 480, rejoinTicks = 60, confirmSmall = 4, repeats = 1;
    int horizonPolicy = 1;        // 0 screen, 1 confirm edges, 2 thorough
    int windowModel = 0;          // 0 strict (one input moves, the rest stays), 1 linked (an input and the next input of the same player move together). Files of format 1 are strict.
    bool tapRule = false;         // the tap rule was asked for (see Search.hpp): in a tap mode only the press is measured, and it moves alone. Files of format 1 and 2 were made without it.
    bool waveRule = false;        // the wave rule was asked for (see Search.hpp): in the wave the partner click moves by what keeps the height. Files of format 1 to 3 were made without it.
    bool waveLocal = false;       // the leftover half tick of the wave rule was judged until the next click (v0.4.8, Search.hpp). Files of format 1 to 4 were made without it.
    int baselineReplays = 2, canaryEvery = 40;
    bool pruneDead = true, requireRealPlayback = false;
    uint64_t maxTrials = 0;
    bool operator==(const OptionsSnapshot&) const = default;
};

struct ResultHeader {
    std::string spec = "fw-1";
    std::string gameVersion, loaderVersion, modVersion;
    int64_t levelId = 0;
    std::string levelName;
    uint64_t levelHash = 0, macroHash = 0;
    int tps = kTps;
    std::string inputModel = "ticks240";
    std::string stepMode, setup, hashCoverage, routeCoverage, snapshotTier = "L0";
    int randomTriggers = 0;
    // the baseline this result was measured against
    int baselineReplays = 0, baselineEndTick = -1;
    uint64_t baselineDigest = 0;
    std::string originalCheck = "none";   // none | end-bound | real-playback
    int originalTicksCompared = 0;
    std::string levelEndVia;
    OptionsSnapshot options;
    int64_t startedUtc = 0, finishedUtc = 0;
    uint64_t trials = 0, ticksSimulated = 0;
    int canaries = 0;
};

struct ResultStore {
    ResultHeader header;
    std::vector<InputEvent> inputs;
    std::vector<WindowRecord> records;    // in input order; an input that was not analysed has no record
    // The inputs (by seq, ascending) that were applied in a TAP mode (cube, ufo, ball, spider, swing) when the tap rule was on. A press among them was measured with
    // the press moving alone; a release among them was NOT measured (it has no record): in a tap mode the release is not part of what a click needs.
    std::vector<uint32_t> tapSeqs;
    bool isTap(uint32_t seq) const { return std::binary_search(tapSeqs.begin(), tapSeqs.end(), seq); }
    bool complete = false;                // every requested input was analysed to the end of its search
    bool stale = false;                   // set on load when the macro or level it belongs to has changed
    std::string abortCode, abortMessage;  // why the run stopped early (empty = it did not)
    std::vector<std::string> notes;       // warnings, in words
    const WindowRecord* find(uint32_t input) const;
    int count(Status s) const;
};

}  // namespace gdfwr::fw
