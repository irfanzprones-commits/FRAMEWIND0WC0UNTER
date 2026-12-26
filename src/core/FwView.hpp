// Turns an analysis result (fw::ResultStore) into the per-click view the rest of the mod already knows (AnalysisData): the rings of the replay, the
// counters, the file panel. The view only RE-EXPRESSES what the result says; it adds no measurement. Whatever the result does not claim stays unclaimed:
//   Unknown / Unstable / Dead / raw unresolved  -> the click is flagged and is NOT counted (grey ring, no number)
//   At least                                    -> the window is a lower bound ("N+")
//   an end that is a death far later in the level -> a lower bound as well, flagged LATER-LIMIT, never FRAME-PERFECT (fw::kLaterLimitTicks)
//   the headline number is the RAW window; the effective window is kept beside it (WindowResult::effTicks)
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "Analysis.hpp"

namespace gdfwr {

struct ViewOptions {
    uint32_t globalFlags = 0;                                  // e.g. ClickFlag::Edited
    std::function<bool(int tick, int player)> randomAfter;     // is there a random trigger at or after the position of this player at this tick?
    std::string modVersion;
    uint64_t macroHash = 0;
};

// The inputs of the analysis are the actions of the final run, in order; the input index == the action index.
std::vector<fw::InputEvent> inputsFromActions(const std::vector<Action>& actions);
AnalysisData makeLegacyView(const fw::ResultStore& r, const std::vector<Action>& actions, const ViewOptions& opt);

// What the numbers of a result mean, for the result screen: what was measured, which rule moved the clicks (the one the result records), and what the marks
// (+, eff, gaps, LATER-LIMIT) say. One string per paragraph. `r` may be null (a file without the measurement itself): only the general part is given.
std::vector<std::string> explainLines(const fw::ResultStore* r);

}  // namespace gdfwr
