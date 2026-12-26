// The route signature: the ordered list of things that happened to the players that define "the same run" (design plan, "Route signature").
// Order must match; exact timing need not. The adapter decides WHICH events it can observe (see EnvironmentInfo::routeCoverage); this file only
// compares what it reports. A route can only prove "different"; it never proves "the same" beyond the coverage it was recorded with.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "Types.hpp"

namespace gdfwr::fw {

namespace RouteKind {
// player-state transitions (observable without any object hook)
inline constexpr uint16_t Mode = 1;        // value: 0 cube 1 ship 2 ufo 3 ball 4 wave 5 robot 6 spider 7 swing
inline constexpr uint16_t Gravity = 2;     // value: 1 = upside down
inline constexpr uint16_t Direction = 3;   // value: 1 = going left
inline constexpr uint16_t Mirror = 4;      // value: 1 = sideways
inline constexpr uint16_t Speed = 5;       // value: speed * 1000, rounded
inline constexpr uint16_t Dual = 6;        // value: 1 = dual mode
inline constexpr uint16_t TimeWarp = 7;    // value: time warp * 1000, rounded
// object interactions (need hooks the adapter may not have; `object` is then the unique instance id)
inline constexpr uint16_t Orb = 100;
inline constexpr uint16_t Pad = 101;
inline constexpr uint16_t Portal = 102;
inline constexpr uint16_t Teleport = 103;
inline constexpr uint16_t Trigger = 104;
}  // namespace RouteKind

struct RouteEvent {
    uint8_t player = 0;
    uint16_t kind = 0;
    int32_t value = 0;
    uint32_t object = 0;   // unique instance id of the object, 0 when the adapter cannot tell
    int32_t tick = -1;     // when it happened: diagnostics only, NOT part of the signature
    bool sameAs(const RouteEvent& o) const { return player == o.player && kind == o.kind && value == o.value && object == o.object; }
};
using Route = std::vector<RouteEvent>;

uint64_t routeHash(const Route& r);   // over (player, kind, value, object) in order; ticks are not hashed

enum class RouteCheck : uint8_t {
    Prefix,     // the trial must equal the first trial.size() events of the baseline (the trial stopped early)
    Complete,   // the trial must equal the whole baseline route
};
struct RouteDiff {
    bool equal = true;
    size_t index = 0;          // first differing position
    bool missing = false;      // the trial lacks an event the baseline has
    bool extra = false;        // the trial has an event the baseline lacks
    RouteEvent expected, got;  // baseline's and trial's event at `index` (the missing/extra side is default)
};
// `mustHaveTick` >= 0: every baseline event with tick <= mustHaveTick must be present in the trial even in Prefix mode (a trial that skipped an event
// is found even when it stopped early).
RouteDiff compareRoutes(const Route& baseline, const Route& trial, RouteCheck mode, int mustHaveTick = -1);

std::string describeRouteEvent(const RouteEvent& e);
std::string describeRouteDiff(const RouteDiff& d);

// ---- the mode an input is applied in ----------------------------------------------------------------------------------------------------------
constexpr int kModeUnknown = -1;
// A TAP mode answers a press with one action (a jump, a hop, a flip, a teleport) and does nothing when the button is let go again: cube, ufo, ball, spider, swing.
// Ship, wave and robot keep reacting while the button is down, so for them the release is part of the control. (The one place where a release can matter in a tap mode
// is a cube that is still held when it lands: it jumps again. Such a release is part of what the press allows, and it stays in every trial; it is only not measured.)
constexpr bool isTapMode(int mode) { return mode == 0 || mode == 2 || mode == 3 || mode == 6 || mode == 7; }
// The WAVE (mode 4): its height is the integral of the clicks (it climbs while the button is down and falls while it is up, at a fixed slope), see the wave rule in Search.hpp.
constexpr bool isWaveMode(int mode) { return mode == 4; }
// The mode each input of the macro is applied in: the value of the LAST Mode event of the input's player that happened BEFORE the input's tick (an event carries
// the tick of the step in which the game changed the mode; the inputs of that tick were applied before that step, so they were still in the old mode).
// kModeUnknown when the route has no Mode event of that player before the input: the route then does not say, and nothing may be assumed.
std::vector<int> modesOfInputs(const std::vector<InputEvent>& inputs, const Route& route);

}  // namespace gdfwr::fw
