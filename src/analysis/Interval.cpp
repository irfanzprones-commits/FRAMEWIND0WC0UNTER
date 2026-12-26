#include "Interval.hpp"

namespace gdfwr::fw {

IntervalSet IntervalSet::fromPieces(std::vector<Interval> v) {
    v.erase(std::remove_if(v.begin(), v.end(), [](const Interval& i) { return i.hi < i.lo; }), v.end());
    std::sort(v.begin(), v.end(), [](const Interval& a, const Interval& b) { return a.lo < b.lo; });
    IntervalSet s;
    for (const auto& i : v) {
        if (!s.p_.empty() && i.lo <= s.p_.back().hi + 1) s.p_.back().hi = std::max(s.p_.back().hi, i.hi);
        else s.p_.push_back(i);
    }
    return s;
}

void IntervalSet::add(int t) {
    // first piece whose hi >= t - 1 (it either contains t, touches it, or lies after it)
    auto it = std::lower_bound(p_.begin(), p_.end(), t - 1, [](const Interval& i, int v) { return i.hi < v; });
    if (it != p_.end() && it->lo <= t + 1) {          // contains or touches: extend
        it->lo = std::min(it->lo, t);
        it->hi = std::max(it->hi, t);
        auto next = it + 1;                            // the extension may now touch the following piece
        if (next != p_.end() && next->lo <= it->hi + 1) { it->hi = std::max(it->hi, next->hi); p_.erase(next); }
        return;
    }
    p_.insert(it, Interval{t, t});
}

void IntervalSet::remove(int t) {
    auto it = std::lower_bound(p_.begin(), p_.end(), t, [](const Interval& i, int v) { return i.hi < v; });
    if (it == p_.end() || it->lo > t) return;
    if (it->lo == it->hi) { p_.erase(it); return; }
    if (t == it->lo) { it->lo++; return; }
    if (t == it->hi) { it->hi--; return; }
    Interval right{t + 1, it->hi};
    it->hi = t - 1;
    p_.insert(it + 1, right);
}

bool IntervalSet::contains(int t) const { return pieceContaining(t).has_value(); }

int IntervalSet::totalTicks() const {
    int n = 0;
    for (const auto& i : p_) n += i.ticks();
    return n;
}

std::optional<Interval> IntervalSet::pieceContaining(int t) const {
    auto it = std::lower_bound(p_.begin(), p_.end(), t, [](const Interval& i, int v) { return i.hi < v; });
    if (it != p_.end() && it->lo <= t) return *it;
    return std::nullopt;
}

IntervalSet IntervalSet::shifted(int d) const {
    IntervalSet s;
    for (const auto& i : p_) s.p_.push_back({i.lo + d, i.hi + d});
    return s;
}

}  // namespace gdfwr::fw
