#include "Result.hpp"

namespace gdfwr::fw {

const char* rawBasisName(RawBasis b) {
    switch (b) {
        case RawBasis::NotApplicable: return "n/a";
        case RawBasis::Counterfactual: return "counterfactual";
        case RawBasis::Unresolved: return "unresolved";
    }
    return "?";
}

int WindowRecord::headlineTicks() const {
    if (status == Status::Unknown || status == Status::Unstable || status == Status::Dead) return 0;
    if (!rawResolved()) return 0;
    auto p = primaryRaw();
    return p ? p->ticks() : 0;
}
int WindowRecord::effectiveTicks() const {
    if (status == Status::Unknown || status == Status::Unstable || status == Status::Dead) return 0;
    auto p = primaryEffective();
    return p ? p->ticks() : 0;
}

int WindowRecord::desyncTicks() const {
    if (headlineTicks() == 0) return 0;
    const Interval p = *primaryRaw();
    int n = 0;
    for (const auto& m : samples)
        if ((m.flags & SampleFlag::Desync) && p.contains(int(m.tau) - rawOrigin)) n++;
    return n;
}

EdgeBlocker WindowRecord::blockerAt(int tau) const {
    EdgeBlocker b;
    b.tau = tau;
    for (const auto& m : samples) {
        if (m.tau != tau) continue;
        b.tested = true;
        b.verdict = m.verdict;
        if (m.verdict == Verdict::Death && m.deathTick >= 0) {
            b.deathTick = m.deathTick;
            // the last moved input acts at its recorded tick plus the offset: the partner's when one moved along, else this input's own
            // (v0.4.6: the wave rule moves the partner by its own offset, which the sample remembers)
            const int lastActs = linked && partnerTick >= 0 ? partnerTick + m.partnerShift() : tick + tau;
            b.ticksAfter = m.deathTick - lastActs;
            b.later = b.ticksAfter > kLaterLimitTicks;
        }
        break;
    }
    return b;
}
EdgeBlocker WindowRecord::headlineBlockerEarly() const {
    const bool useRaw = rawResolved() && primaryRaw().has_value();
    const auto p = useRaw ? primaryRaw() : primaryEffective();
    if (!p) return EdgeBlocker{};
    return blockerAt(p->lo - 1 + (useRaw ? rawOrigin : 0));
}
EdgeBlocker WindowRecord::headlineBlockerLate() const {
    const bool useRaw = rawResolved() && primaryRaw().has_value();
    const auto p = useRaw ? primaryRaw() : primaryEffective();
    if (!p) return EdgeBlocker{};
    return blockerAt(p->hi + 1 + (useRaw ? rawOrigin : 0));
}

const WindowRecord* ResultStore::find(uint32_t input) const {
    for (const auto& r : records) if (r.input == input) return &r;
    return nullptr;
}
int ResultStore::count(Status s) const {
    int n = 0;
    for (const auto& r : records) if (r.status == s) n++;
    return n;
}

const char* runKindName(RunKind k) {
    switch (k) {
        case RunKind::Search: return "search";
        case RunKind::Confirm: return "confirm";
        case RunKind::Repeat: return "repeat";
        case RunKind::Desync: return "desync";
    }
    return "?";
}

uint64_t GridResult::planned() const {
    if (inputs.empty()) return 0;
    uint64_t n = 1;
    for (size_t i = 0; i < inputs.size(); i++) n *= uint64_t(2 * range + 1);
    return n;
}

std::vector<int> gridOffsets(uint64_t row, size_t clicks, int range) {
    std::vector<int> off(clicks, 0);
    const uint64_t side = uint64_t(2 * range + 1);
    for (size_t i = clicks; i-- > 0;) { off[i] = int(row % side) - range; row /= side; }
    return off;
}

}  // namespace gdfwr::fw
