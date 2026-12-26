// The per-click VIEW of an analysis and its summary numbers (rings, counters, file panel). Pure C++23.
// The MEASURING engine is not here: it is src/analysis (see docs/ANALYSIS_AUDIT.md). The engine that used to live in this file (walks, chunks,
// calibration-dependent horizons) was removed with the rebuild; only the helpers every consumer of a result still needs were kept.
#pragma once
#include <cstdint>
#include <vector>

#include "Model.hpp"

namespace gdfwr {

struct Action {
    int tick = 0;
    uint8_t player = 0;
    bool press = true;
    uint32_t seq = 0;
    bool synthetic = false;  // added by the mod (not by the player)
};
std::vector<Action> makeActions(const std::vector<Event>& finalEvents);

struct ClickEdges { int player = 0, index = 0, press = 0, release = -1; };   // release -1: the run ends while holding
std::vector<ClickEdges> listClicks(const std::vector<Action>& actions);

void computeSummary(AnalysisData& d);        // tightest windows, averages
Counters countWindows(const AnalysisData& a);

}  // namespace gdfwr
