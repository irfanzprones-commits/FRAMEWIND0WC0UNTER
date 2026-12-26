// v0.4.12: the model of the two trails that are drawn on screen when the silent replay does not equal the real playback (green = real playback, red = silent replay).
// Pure data and arithmetic (no game types): the drawing is src/game/Overlay.cpp. Nothing here decides anything; it only turns the two traces the report compares into points.
#pragma once
#include <string>
#include <vector>

#include "Trace.hpp"

namespace gdfwr {

struct TrailPoint {
    int tick = 0;
    float x = 0, y = 0;
};

inline constexpr int kTrailAfter = 240;          // ticks drawn after the first difference of a position (one second: "until the divergence is obvious")
inline constexpr size_t kTrailMaxPoints = 4000;  // points kept per trail (the ticks near the first difference are always all kept)

struct TrailModel {
    bool valid = false;                 // both trails have at least two points
    std::vector<TrailPoint> real, silent;   // player 1, every tick from 0 on (thinned only far before the first difference)
    int firstDiff = -1;                 // the first tick at which x or y differ by more than kTraceEpsilon (-1 = never in the drawn part)
    int firstVisible = -1;              // earliestVisibleDifference (position, speed, rotation, hit box, vehicle), as given
    int firstHidden = -1;               // the tick of the earliest named hidden value that differs, as given (-1 = none / not recorded)
    int lastTick = -1;                  // the last tick that is drawn
    bool cutAtDivergence = false;       // lastTick is firstDiff + kTrailAfter, not the end of the runs
    int realEnd = -1, silentEnd = -1;   // the last tick of each trail's data
    float gapAtFirst = 0, gapAtLast = 0, gapMax = 0;   // distance between the two positions at firstDiff, at the last tick both trails have (gapLastTick) and the largest in the drawn part
    int gapLastTick = -1;
    float minX = 0, maxX = 0, minY = 0, maxY = 0;      // of all points of both trails
};

// sim[t] = the silent replay at the START of tick t (as everywhere in the report), real = the real playback. `after` = ticks drawn after the first position difference (<= 0: to the end).
TrailModel buildTrails(std::vector<Sample> const& sim, TickSeries const& real, int firstVisible, int firstHidden, int after = kTrailAfter);

// Should the trails appear? The two runs differ in something that is compared or shown (a position, the rotation, the hit box, the vehicle, a hidden value) in the part that was compared.
bool trailsNeeded(TrailModel const& m);

// A window on the level: screen = (level - centre) * scale, the centre of the box (w x h) being the origin.
struct TrailView {
    float cx = 0, cy = 0, scale = 1;
};
// The whole drawn trail in a box of w x h (the margin on every side in pixels).
TrailView trailFitAll(TrailModel const& m, float w, float h, float margin);
// The ticks [from, to] only (both trails), at least `minExtent` level units wide and high so that a tiny gap is still enlarged.
TrailView trailFitTicks(TrailModel const& m, int from, int to, float w, float h, float margin, float minExtent = 90.f);

// The lines of the legend ("GREEN = real playback ...") and the one line about the divergence.
std::vector<std::string> trailLegend(TrailModel const& m);

// The same two views and the legend as ONE SVG picture (open it in any browser): written next to the recordings as _trails.svg, so nothing has to be photographed in the game.
std::string trailsSvg(TrailModel const& m);

}  // namespace gdfwr
