// The click editor's list and its Verify button (v0.5.0). Pure C++23: no game types.
// Verify has no verdict of its own. It runs the SAME baseline gate as Analyze (analysis/Baseline.hpp: repeated replays, the comparison with a real playback,
// the settings) on the edited macro, only ending just before the next click. What is here says which tick that is and puts the gate's answer into words.
#pragma once
#include <climits>
#include <string>
#include <vector>

#include "Model.hpp"
#include "Trace.hpp"
#include "analysis/Baseline.hpp"

namespace gdfwr {

struct EditRow {
    uint32_t seq = 0;
    int click = 0;                 // 1-based number of the click inside its player's stream
    uint8_t player = 0;
    bool press = true;
    int tick = 0, recorded = 0;    // the tick now / as recorded
    std::string ring;              // the text of the replay ring (core/Metrics.hpp ringLabel); empty for a removed event
    bool edited = false, removed = false, added = false;   // added = a synthetic event of the mod
};
// Every press and release of the final run in execution order, removed ones included.
std::vector<EditRow> editRows(const GdfwrFile& f);

// Was the click that `seq` belongs to moved or removed?
bool clickIsEdited(const Macro& m, uint32_t seq);

// The last tick Verify has to simulate for the click of `seq`: the tick before the next press (either player) after that click.
// INT_MAX = there is no later press, so the run goes to the end of the level.
int verifyStopTick(const Macro& m, uint32_t seq);

struct VerifyReport {
    enum class Kind { Pass, Fail, NotVerified };
    Kind kind = Kind::NotVerified;
    std::string title, text;
};
// base = the proven baseline (null when the gate did not pass), failure = why it did not, abort = why the run stopped otherwise,
// real = the usable real playback of THIS macro (null = none), stopTick = verifyStopTick() of the click.
VerifyReport verifyReport(const fw::BaselineRecord* base, const fw::BaselineFailure* failure, const std::string& abort, const RealTrace* real, int stopTick);

}  // namespace gdfwr
