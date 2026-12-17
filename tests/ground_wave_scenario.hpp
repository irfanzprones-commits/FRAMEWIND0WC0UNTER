// The GROUND WAVE scenario of the wave rule (tests/test_analysis_g.cpp): a toy wave that starts FLAT on a floor.
//
// The player slides along the floor (vertical speed 0) until the first press, which turns it up (a turn of ONE slope); every later click turns it from one slope to the
// other (TWO slopes). The first hold is longer than the others, so after the first release the wave zigzags between two heights and never touches the floor again.
// The level is a corridor around the DESIGN macro with three sections of room: wide while the wave leaves the floor, then ONE unit of room (a tight section: it makes a
// click that leaves the wave one tick of height off fail), then wide again. This is the situation of the report on the level "unnamed 69": the first press read 1 or 2
// depending on the tick it was recorded at, and 3 in truth.
#pragma once
#include <algorithm>
#include <vector>

#include "analysis_helpers.hpp"

namespace groundwave {
using namespace gdfwr::fw;
using namespace th;

inline constexpr int kEnd = 300;         // the level ends here (x)
inline constexpr int kFirstPress = 40;   // the design macro: the first press (the wave leaves the floor)
inline constexpr int kFirstRelease = 60; // ... its release (a hold of 20 ticks)
inline constexpr int kHalf = 14;         // ticks between two later edges
struct Section { int x0, x1, below, above; };
inline constexpr Section kSections[] = {{0, 70, 8, 8}, {70, 160, 1, 1}, {160, 1 << 20, 8, 8}};

// the design macro with the first press at `firstPress` (the release stays at 60): press 40, release 60, press 74, release 88, press 102, ...
inline std::vector<InputEvent> macro(int firstPress = kFirstPress) {
    std::vector<InputEvent> in;
    in.push_back(press(firstPress, 0));
    in.push_back(release(kFirstRelease, 1));
    uint32_t seq = 2;
    for (int t = kFirstRelease + kHalf; t < kEnd - kHalf; t += kHalf, seq++) in.push_back(seq % 2 == 0 ? press(t, seq) : release(t, seq));
    return in;
}
// The corridor is built from the DESIGN macro (the first press at kFirstPress), with the plain rule "flat on the floor, up while held, down otherwise" (not through the toy).
inline toy::Level level() {
    const auto in = macro();
    std::vector<int> y(size_t(kEnd) + 2);
    int cur = 0, dir = 0;
    size_t j = 0;
    for (int t = 0; t <= kEnd + 1; t++) {
        y[size_t(t)] = cur;                                          // the height at the START of tick t
        while (j < in.size() && in[j].tick <= t) { dir = in[j].edge == Edge::Press ? 1 : -1; j++; }
        if (dir < 0 && cur <= 0) cur = 0; else cur += dir;           // the floor: flat while the button is up and the wave is on it
    }
    toy::Level l;
    l.wave = true;
    l.waveFloor = true;
    l.startMode = 4;                                                 // the game says: a wave
    l.endX = kEnd;
    l.corridor.resize(size_t(kEnd) + 2);
    for (int x = 0; x <= kEnd + 1; x++) {
        int below = 8, above = 8;
        for (const auto& s : kSections) if (x >= s.x0 && x < s.x1) { below = s.below; above = s.above; break; }
        l.corridor[size_t(x)] = {y[size_t(x)] - below, y[size_t(x)] + above};
    }
    return l;
}
// Does the macro with the first press at `p` and the release at `r` (everything else as recorded) finish the level? An EXHAUSTIVE run of the toy.
inline bool finishes(const toy::Game& g, int p, int r) {
    auto in = macro();
    in[0].tick = p;
    in[1].tick = r;
    if (r < p + 1) return false;                                     // a release cannot come before its press (that would be another macro)
    auto f = g.runFull(in);
    return !f.died && f.endTick >= 0;
}

}  // namespace groundwave
