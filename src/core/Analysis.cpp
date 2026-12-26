#include "Analysis.hpp"

#include <algorithm>
#include <climits>

namespace gdfwr {

std::vector<Action> makeActions(const std::vector<Event>& ev) {
    std::vector<Action> a;
    a.reserve(ev.size());
    for (const auto& e : ev) a.push_back({e.editedTick, e.player, e.type == EventType::Press, e.seq, bool(e.flags & EventFlag::Synthetic) && !(e.flags & EventFlag::Junction)});
    return a;
}

std::vector<ClickEdges> listClicks(const std::vector<Action>& a) {
    std::vector<std::vector<int>> stream(2);
    for (size_t i = 0; i < a.size(); i++) stream[a[i].player & 1].push_back(int(i));
    std::vector<ClickEdges> out;
    for (int p = 0; p < 2; p++) {
        const auto& s = stream[size_t(p)];
        if (s.empty() || !a[size_t(s[0])].press) continue;   // invalid streams are refused by the gate
        for (size_t k = 0; k < s.size(); k += 2) {
            int rel = k + 1 < s.size() ? s[k + 1] : -1;
            if (rel >= 0 && k + 2 == s.size() && a[size_t(rel)].synthetic) rel = -1;   // a synthetic last release = "ends while holding"
            out.push_back({p, int(k / 2), a[size_t(s[k])].tick, rel >= 0 ? a[size_t(rel)].tick : -1});
        }
    }
    return out;
}

// A click that is not a measurement: nothing is counted for it.
static constexpr uint32_t kNoWindow = ClickFlag::Dead | ClickFlag::RawUnresolved;
static constexpr uint32_t kNotReliable = ClickFlag::Unreliable | ClickFlag::Unstable | ClickFlag::Random | ClickFlag::NotAnalysed | kNoWindow;

Counters countWindows(const AnalysisData& a) {
    Counters k;
    auto add = [&](const ClickResult& c, const WindowResult& w) {
        if (w.notMeasured) return;                               // the release of a tap was not measured: it is not a window, not even a dead or an unreliable one
        if ((c.flags & ClickFlag::RawUnresolved) || ((c.flags & ClickFlag::NotAnalysed) && !w.analysed)) { k.notAnalysed++; return; }   // v0.4.14: a finished edge is counted although the other edge of its click is not measured   // an unresolved raw window is not a number to count
        if (c.flags & (ClickFlag::Unreliable | ClickFlag::Unstable)) { k.unreliable++; return; }
        if (c.flags & ClickFlag::Dead) { k.dead++; return; }
        if (!w.analysed || w.na) return;
        if (c.flags & ClickFlag::Random) { k.random++; return; }
        if (w.releaseInsensitive) return;
        if (w.clamped()) { k.clamp++; return; }
        if (w.lowerBound()) { k.nPlus++; return; }
        int v = w.window();
        if (v <= 1) k.b1++; else if (v == 2) k.b2++; else if (v == 3) k.b3++; else if (v == 4) k.b4++;
        else if (v <= 6) k.b5_6++; else if (v <= 10) k.b7_10++; else if (v <= 24) k.b11_24++; else k.b25p++;
    };
    for (const auto& c : a.clicks) { add(c, c.in); add(c, c.out); }
    return k;
}

void computeSummary(AnalysisData& d) {
    Summary s;
    auto reliable = [](const ClickResult& c) { return !(c.flags & kNotReliable); };
    auto tightest = [&](auto eligible, auto windowOf, std::vector<uint32_t>& out) {
        int best = INT_MAX;
        for (size_t i = 0; i < d.clicks.size(); i++) if (eligible(d.clicks[i])) best = std::min(best, windowOf(d.clicks[i]));
        for (size_t i = 0; i < d.clicks.size(); i++) if (eligible(d.clicks[i]) && windowOf(d.clicks[i]) == best) out.push_back(uint32_t(i));
    };
    tightest([&](const ClickResult& c) { return reliable(c) && c.in.analysed && !c.in.clamped(); },
             [](const ClickResult& c) { return c.in.window(); }, s.tightestInput);
    tightest([&](const ClickResult& c) { return reliable(c) && c.out.analysed && !c.out.na && !c.out.releaseInsensitive && !c.out.clamped(); },
             [](const ClickResult& c) { return c.out.window(); }, s.tightestOutput);
    {   // cluster ranking is separate and never replaces a clamped click's window (the fw-1 analysis does not measure clusters; kept for old files)
        int best = INT_MAX;
        for (const auto& c : d.clusters) if (c.win.analysed && !c.win.clamped()) best = std::min(best, c.win.window());
        for (size_t i = 0; i < d.clusters.size(); i++)
            if (d.clusters[i].win.analysed && !d.clusters[i].win.clamped() && d.clusters[i].win.window() == best) s.tightestCluster.push_back(uint32_t(i));
    }
    double sumIn = 0, sumOut = 0;
    int nIn = 0, nOut = 0;
    for (const auto& c : d.clicks) {
        if (!reliable(c)) continue;
        if (c.in.analysed) { sumIn += c.in.window(); nIn++; s.avgInputLower |= c.in.lowerBound(); }
        if (c.out.analysed && !c.out.na && !c.out.releaseInsensitive) { sumOut += c.out.window(); nOut++; s.avgOutputLower |= c.out.lowerBound(); }
        s.reliableClicks++;
    }
    s.avgInput = nIn ? sumIn / nIn : 0;
    s.avgOutput = nOut ? sumOut / nOut : 0;
    d.summary = s;
}

}  // namespace gdfwr
