// The WAVE scenario shared by the window-model tests (tests/test_analysis_e.cpp and tests/test_view.cpp).
//
// A toy wave: no ground, no jump; the player's height is the integral of the inputs (up one unit per tick while held, down one unit per tick otherwise). The level
// is a corridor around the recorded path, with sections that leave 5, 6, 1 and 8 units of room. This is the situation of the report that started the change: the
// clicks before a tight section all read 1 under the strict rule, because every later input stays where it was recorded.
//
// kStrictExpect / kLinkedExpect were produced by an independent re-implementation of the toy and of both rules (a Python script written before the library was run
// on this scenario), NOT by the library.
#pragma once
#include <algorithm>
#include <vector>

#include "analysis/Types.hpp"
#include "analysis_helpers.hpp"

namespace wavescn {
using namespace gdfwr::fw;
using namespace th;

inline constexpr int kHalf = 14;      // ticks between two edges of the zigzag
inline constexpr int kEnd = 560;      // the level ends here (x)
struct Section { int x0, x1, below, above; };   // room (in units = ticks of travel) the corridor leaves below / above the recorded path
inline constexpr Section kSections[] = {{0, 168, 5, 5}, {168, 280, 6, 6}, {280, 392, 1, 0}, {392, 1 << 20, 8, 8}};

// press at 14 (the wave turns up), release at 28 (turns down), ... : 39 edges, alternating
inline std::vector<InputEvent> waveMacro() {
    std::vector<InputEvent> in;
    for (int k = 1; k < kEnd / kHalf; k++) in.push_back(k % 2 == 1 ? press(kHalf * k, uint32_t(k - 1)) : release(kHalf * k, uint32_t(k - 1)));
    return in;
}
// The corridor is built from the recorded path, computed here with the plain rule "up while held, down otherwise" (not through the toy).
inline toy::Level waveLevel() {
    const auto in = waveMacro();
    std::vector<int> y(size_t(kEnd) + 2);
    int cur = 0, dir = -1;
    size_t j = 0;
    for (int t = 0; t <= kEnd + 1; t++) {
        y[size_t(t)] = cur;                                          // the height at the START of tick t
        while (j < in.size() && in[j].tick <= t) { dir = in[j].edge == Edge::Press ? 1 : -1; j++; }
        cur += dir;
    }
    toy::Level l;
    l.wave = true;
    l.endX = kEnd;
    l.corridor.resize(size_t(kEnd) + 2);
    for (int x = 0; x <= kEnd + 1; x++) {
        int below = 8, above = 8;
        for (const auto& s : kSections) if (x >= s.x0 && x < s.x1) { below = s.below; above = s.above; break; }
        l.corridor[size_t(x)] = {y[size_t(x)] - below, y[size_t(x)] + above};
    }
    return l;
}

// (early, late) of the primary piece of every edge: from the independent model, see the comment at the top of this file
inline constexpr int kStrictExpect[39][2] = {
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {1, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4},
    {4, 4}, {4, 4}, {4, 4},
};
inline constexpr int kLinkedExpect[39][2] = {
    {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {2, 2}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3},
    {3, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {1, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4}, {4, 4},
    {4, 4}, {4, 4}, {4, 4},
};

// The oracle's way to move input i (and, for the linked rule, the input after it): written here, not taken from the library.
inline std::vector<InputEvent> shifted(std::vector<InputEvent> in, size_t i, bool linked, int tau) {
    in[i].tick += tau;
    if (linked && i + 1 < in.size()) in[i + 1].tick += tau;
    std::stable_sort(in.begin(), in.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
    return in;
}

}  // namespace wavescn
