// v0.4.12: the trails of the real playback (green) and the silent replay (red) on screen. Shown automatically when Analyze finds that the silent replay does not equal the real
// playback (setting "show-diff-overlay"). Drawing only: it reads the model of core/Overlay.hpp and changes nothing in the game.
#pragma once
#include <Geode/Geode.hpp>

#include "core/Overlay.hpp"

namespace gdfwr::game {

// Draws the trails: a panel on the screen (the whole run on the left, the first difference enlarged on the right, the legend below) and the same two lines in the level itself.
// Replaces what an earlier call drew.
void overlayShow(PlayLayer* pl, gdfwr::TrailModel const& m);

// Removes whatever overlayShow drew (the next Replay or Analyze, and a level that is left, do it).
void overlayClear();

// Is something drawn now?
bool overlayShown();

}  // namespace gdfwr::game
