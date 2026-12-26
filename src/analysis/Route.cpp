#include "Route.hpp"

#include <cstdio>

#include "core/Util.hpp"

namespace gdfwr::fw {

uint64_t routeHash(const Route& r) {
    uint64_t h = 1469598103934665603ull;
    for (const auto& e : r) {
        h = gdfwr::hashPod(h, e.player);
        h = gdfwr::hashPod(h, e.kind);
        h = gdfwr::hashPod(h, e.value);
        h = gdfwr::hashPod(h, e.object);
    }
    return gdfwr::hashPod(h, uint64_t(r.size()));
}

RouteDiff compareRoutes(const Route& base, const Route& trial, RouteCheck mode, int mustHaveTick) {
    RouteDiff d;
    const size_t common = std::min(base.size(), trial.size());
    for (size_t i = 0; i < common; i++) {
        if (!base[i].sameAs(trial[i])) { d.equal = false; d.index = i; d.expected = base[i]; d.got = trial[i]; return d; }
    }
    if (trial.size() > base.size()) { d.equal = false; d.index = base.size(); d.extra = true; d.got = trial[base.size()]; return d; }
    size_t need = 0;   // how many baseline events the trial has to have
    if (mode == RouteCheck::Complete) need = base.size();
    else if (mustHaveTick >= 0) {
        for (size_t i = 0; i < base.size(); i++) if (base[i].tick >= 0 && base[i].tick <= mustHaveTick) need = i + 1;
    }
    if (trial.size() < need) { d.equal = false; d.index = trial.size(); d.missing = true; d.expected = base[trial.size()]; return d; }
    return d;
}

std::vector<int> modesOfInputs(const std::vector<InputEvent>& inputs, const Route& route) {
    std::vector<int> out(inputs.size(), kModeUnknown);
    for (size_t i = 0; i < inputs.size(); i++) {
        for (const auto& e : route) {
            if (e.kind != RouteKind::Mode || e.player != inputs[i].player) continue;
            if (e.tick >= inputs[i].tick) continue;          // at or after the input: the input was applied before it
            out[i] = e.value;                                // the route is in the order things happened: the last one that counts wins
        }
    }
    return out;
}

static const char* kindName(uint16_t k) {
    switch (k) {
        case RouteKind::Mode: return "mode";
        case RouteKind::Gravity: return "gravity";
        case RouteKind::Direction: return "direction";
        case RouteKind::Mirror: return "mirror";
        case RouteKind::Speed: return "speed";
        case RouteKind::Dual: return "dual";
        case RouteKind::TimeWarp: return "timewarp";
        case RouteKind::Orb: return "orb";
        case RouteKind::Pad: return "pad";
        case RouteKind::Portal: return "portal";
        case RouteKind::Teleport: return "teleport";
        case RouteKind::Trigger: return "trigger";
    }
    return "event";
}

std::string describeRouteEvent(const RouteEvent& e) {
    char b[120];
    if (e.object) std::snprintf(b, sizeof b, "P%d %s %d (object %u)", e.player + 1, kindName(e.kind), e.value, e.object);
    else std::snprintf(b, sizeof b, "P%d %s %d", e.player + 1, kindName(e.kind), e.value);
    return b;
}

std::string describeRouteDiff(const RouteDiff& d) {
    if (d.equal) return "same route";
    char b[320];
    if (d.missing) std::snprintf(b, sizeof b, "route event #%zu is missing: the baseline has %s%s", d.index + 1, describeRouteEvent(d.expected).c_str(),
                                 d.expected.tick >= 0 ? (" at tick " + std::to_string(d.expected.tick)).c_str() : "");
    else if (d.extra) std::snprintf(b, sizeof b, "route event #%zu is extra: the trial has %s, the baseline has no more events", d.index + 1, describeRouteEvent(d.got).c_str());
    else std::snprintf(b, sizeof b, "route event #%zu differs: the baseline has %s, the trial has %s", d.index + 1, describeRouteEvent(d.expected).c_str(), describeRouteEvent(d.got).c_str());
    return b;
}

}  // namespace gdfwr::fw
