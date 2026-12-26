#include "Original.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gdfwr {

static std::string sampleText(const Sample& s) {
    char b[200];
    std::snprintf(b, sizeof b, "P1 x %.4f y %.4f yVel %.4f, P2 x %.4f y %.4f yVel %.4f", s.x1, s.y1, s.vy1, s.x2, s.y2, s.vy2);
    return b;
}

<<<<<<< HEAD
int realDeathTick(const RealTrace& real) {
    if (real.killTick >= 0) return real.killTick;
    return real.calls.empty() ? -1 : real.calls.back().tick;   // a restart by hand: no killer was noted
}

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
std::string realPlaybackProblem(const RealTrace* real, uint64_t macroHash, int64_t levelId) {
    if (!real || !real->any()) return "no real playback of this macro was recorded";
    if (real->macroHash != macroHash || real->levelId != levelId) return "the last real playback was of another macro or level";
    if (real->truncated) return "the real playback was too long to keep completely";
    if (real->end == TraceEnd::Running || real->end == TraceEnd::Left || real->end == TraceEnd::Analyze) return "the real playback was not finished";
    return {};
}

TransientDiff classifyDifferences(std::vector<Sample> const& sim, TickSeries const& real, std::vector<fw::InputEvent> const& inputs, float eps) {
    TransientDiff d;
    auto same = [eps](float a, float b) { return std::fabs(a - b) <= eps; };   // a NaN is never the same
    const int overlap = int(std::min<size_t>(sim.size(), size_t(real.size())));
    std::vector<int> diff;
    int lastCompared = -1;
    for (int t = 0; t < overlap; t++) {
        if (!real.has(t)) continue;
        lastCompared = t;
        Sample const& a = sim[size_t(t)];
        Sample const& b = real.s[size_t(t)];
        const bool xSame = same(a.x1, b.x1) && same(a.x2, b.x2);
        const bool vSame = same(a.y1, b.y1) && same(a.vy1, b.vy1) && same(a.y2, b.y2) && same(a.vy2, b.vy2);
        if (xSame && vSame) continue;
        if (!xSame) { d.why = "x differs at tick " + std::to_string(t); return d; }
        const float dy = std::max(std::fabs(a.y1 - b.y1), std::fabs(a.y2 - b.y2));
        if (!(dy <= kTransientMaxDy)) {   // also true for a NaN
            char b2[120];
            std::snprintf(b2, sizeof b2, "y differs by %.3f at tick %d (more than %.1f)", double(dy), t, double(kTransientMaxDy));
            d.why = b2;
            return d;
        }
        d.maxDy = std::max(d.maxDy, dy);
        d.maxDvy = std::max(d.maxDvy, std::max(std::fabs(a.vy1 - b.vy1), std::fabs(a.vy2 - b.vy2)));
        diff.push_back(t);
    }
    if (diff.empty()) return d;
    d.ticks = int(diff.size());
    d.first = diff.front();
    d.last = diff.back();
    if (d.ticks > kTransientMaxTicks) { d.why = std::to_string(d.ticks) + " ticks differ (more than " + std::to_string(kTransientMaxTicks) + ")"; return d; }
    // episodes: runs of differing ticks that are less than kTransientGap equal ticks apart
    std::vector<std::pair<int, int>> eps2;
    for (int t : diff) {
        if (!eps2.empty() && t - eps2.back().second <= kTransientGap) eps2.back().second = t;
        else eps2.push_back({t, t});
    }
    d.episodes = int(eps2.size());
    if (d.episodes > kTransientMaxEpisodes) { d.why = "the differences come in " + std::to_string(d.episodes) + " separate episodes"; return d; }
    for (auto const& e : eps2) {
        if (e.second - e.first + 1 > kTransientMaxSpan) { d.why = "the differences from tick " + std::to_string(e.first) + " to " + std::to_string(e.second) + " last longer than " + std::to_string(kTransientMaxSpan) + " ticks"; return d; }
        for (auto const& in : inputs)
            if (in.tick >= e.first - kTransientInputBefore && in.tick <= e.second + kTransientInputAfter) {
                d.why = "a click of the macro (tick " + std::to_string(in.tick) + ") lies next to the difference at ticks " + std::to_string(e.first) + ".." + std::to_string(e.second);
                return d;
            }
    }
<<<<<<< HEAD
    if (lastCompared - d.last < kTransientReconverge) { d.unsettled = true; d.why = "the runs are not equal again for the last " + std::to_string(kTransientReconverge) + " ticks (the last difference is at tick " + std::to_string(d.last) + ")"; return d; }
=======
    if (lastCompared - d.last < kTransientReconverge) { d.why = "the runs are not equal again for the last " + std::to_string(kTransientReconverge) + " ticks (the last difference is at tick " + std::to_string(d.last) + ")"; return d; }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    d.only = true;
    return d;
}

fw::OriginalCheck compareWithRealPlayback(const fw::BaselineRecord& base, const RealTrace* real, uint64_t macroHash, int64_t levelId, bool acceptTransient) {
    fw::OriginalCheck c;   // kind None
    auto none = [&](std::string why) { c.kind = fw::OriginalCheck::Kind::None; c.ok = true; c.detail = std::move(why); return c; };
    if (std::string why = realPlaybackProblem(real, macroHash, levelId); !why.empty()) return none(why);

    c.kind = fw::OriginalCheck::Kind::RealPlayback;
<<<<<<< HEAD
    // v0.5.0: a baseline that stopped at a tick is compared up to that tick only; a playback that died LATER says nothing against it
    const bool diedLater = base.stoppedAtTick && real->end == TraceEnd::Died && realDeathTick(*real) > base.endTick;
    if (real->end == TraceEnd::Died && !diedLater) {
        c.ok = false;
        c.firstMismatchTick = base.stoppedAtTick ? realDeathTick(*real) : real->calls.empty() ? -1 : real->calls.back().tick;
        c.detail = "the real playback of this macro DIED at tick " + std::to_string(c.firstMismatchTick) + (real->killer.empty() ? std::string() : " (" + real->killer + ")") +
                   (base.stoppedAtTick ? " while the silent replay gets past that tick" : " while the silent replay reaches the end of the level");
=======
    if (real->end == TraceEnd::Died) {
        c.ok = false;
        c.firstMismatchTick = real->calls.empty() ? -1 : real->calls.back().tick;
        c.detail = "the real playback of this macro DIED at tick " + std::to_string(c.firstMismatchTick) + (real->killer.empty() ? std::string() : " (" + real->killer + ")") +
                   " while the silent replay reaches the end of the level";
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        return c;
    }
    const TickSeries ts = tickSeries(*real);
    const TraceCompare cmp = compareSamples(base.samples, ts, kTraceEpsilon);
    if (!cmp.ok) return none("the traces cannot be compared (" + cmp.why + ")");
    c.ticksCompared = cmp.compared;
    if (cmp.compared * 100 < int(base.samples.size()) * kOriginalMinCoveragePercent) {
        char b[160];
        std::snprintf(b, sizeof b, "the real playback saw only %d of the %zu ticks of the silent replay", cmp.compared, base.samples.size());
        return none(b);
    }
    if (cmp.firstOver >= 0) {
        if (acceptTransient && cmp.simBeyondReal == 0) {
            const TransientDiff td = classifyDifferences(base.samples, ts, base.inputs, kTraceEpsilon);
            if (td.only) {
                c.ok = true;
                c.transientTicks = td.ticks;
                c.transientFirst = td.first;
                c.transientLast = td.last;
                char b[420];
                std::snprintf(b, sizeof b,
                              "%d of the %d compared ticks differ from the real playback (ticks %d to %d, %d episode(s): x equal, y within %.3f, vertical speed up to %.3f) and the two are equal again "
                              "from tick %d to the end - accepted as a short settling difference",
                              td.ticks, cmp.compared, td.first, td.last, td.episodes, double(td.maxDy), double(td.maxDvy), td.last + 1);
                c.detail = b;
                return c;
            }
<<<<<<< HEAD
            c.unsettled = base.stoppedAtTick && td.unsettled;
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        }
        c.ok = false;
        c.firstMismatchTick = cmp.firstOver;
        c.detail = "at tick " + std::to_string(cmp.firstOver) + " the silent replay has {" + sampleText(cmp.simAt) + "} and the real playback {" + sampleText(cmp.realAt) + "}";
        if (cmp.verdict == TraceVerdict::ShiftedWhole || cmp.verdict == TraceVerdict::ShiftedFromFirstDiff)
            c.detail += std::string("; the silent replay is ") + (cmp.verdictK > 0 ? "ahead of" : "behind") + " the real game by " + std::to_string(cmp.verdictK > 0 ? cmp.verdictK : -cmp.verdictK) + " tick(s)";
        return c;
    }
    if (cmp.simBeyondReal > 0) {
        c.ok = false;
        c.firstMismatchTick = int(ts.size());
        c.detail = "the silent replay goes on for " + std::to_string(cmp.simBeyondReal) + " tick(s) after the real playback ended";
        return c;
    }
    c.ok = true;
    c.detail = "all " + std::to_string(cmp.compared) + " compared ticks equal the real playback";
    return c;
}

std::string describeOriginalCheck(const fw::OriginalCheck& c) {
    switch (c.kind) {
        case fw::OriginalCheck::Kind::None: return "not compared with a real playback" + (c.detail.empty() ? std::string() : " (" + c.detail + ")");
        case fw::OriginalCheck::Kind::EndBound: return c.ok ? "level end is not later than the original run's: " + c.detail : "does not match the original run: " + c.detail;
        case fw::OriginalCheck::Kind::RealPlayback: return c.ok ? "equal to the real playback: " + c.detail : "DIFFERENT from the real playback: " + c.detail;
    }
    return {};
}

}  // namespace gdfwr
