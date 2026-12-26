// A set of whole-tick offsets stored as sorted, disjoint, non-adjacent inclusive pieces. A timing window is exactly such a set: it may have gaps.
#pragma once
#include <algorithm>
#include <optional>
#include <vector>

namespace gdfwr::fw {

struct Interval {
    int lo = 0, hi = 0;   // inclusive
    int ticks() const { return hi - lo + 1; }
    bool contains(int t) const { return t >= lo && t <= hi; }
    bool operator==(const Interval&) const = default;
};

class IntervalSet {
public:
    IntervalSet() = default;
    // Any list of pieces; overlapping and touching pieces are merged, empty/inverted pieces are dropped.
    static IntervalSet fromPieces(std::vector<Interval> pieces);

    void add(int tau);
    void remove(int tau);
    bool contains(int tau) const;
    bool empty() const { return p_.empty(); }
    const std::vector<Interval>& pieces() const { return p_; }
    int pieceCount() const { return int(p_.size()); }
    int totalTicks() const;
    // The connected piece that contains tau (the "primary window" when tau = 0).
    std::optional<Interval> pieceContaining(int tau) const;
    IntervalSet shifted(int delta) const;
    bool operator==(const IntervalSet&) const = default;

private:
    std::vector<Interval> p_;
};

inline constexpr int kTps = 240;
// Real time of `ticks` ticks. One tick lasts (1/240)/max(1, timeWarp) seconds: speed portals change distance per tick, not tick duration,
// and a time warp above 1 shortens a tick (the design plan's conversion rule).
inline double ticksToMs(double ticks, double timeWarp = 1.0) { return ticks * 1000.0 / double(kTps) / std::max(1.0, timeWarp); }

}  // namespace gdfwr::fw
