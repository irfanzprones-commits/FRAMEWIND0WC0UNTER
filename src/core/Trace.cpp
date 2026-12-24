#include "Trace.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "Session.hpp"

namespace gdfwr {

namespace {

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 1, 2)))
#endif
std::string sf(const char* f, ...) {
    char buf[512];
    va_list a;
    va_start(a, f);
    int n = std::vsnprintf(buf, sizeof buf, f, a);
    va_end(a);
    if (n < 0) return {};
    if (size_t(n) < sizeof buf) return std::string(buf, size_t(n));
    std::string s(size_t(n) + 1, '\0');
    va_start(a, f);
    std::vsnprintf(s.data(), s.size(), f, a);
    va_end(a);
    s.resize(size_t(n));
    return s;
}

bool sameVal(float a, float b, float eps) { return std::fabs(a - b) <= eps; }   // a NaN is never "the same"

std::string flagLetters(uint8_t f) {
    std::string s;
    if (f & TraceFlag::HalfTick) s += 'H';
    if (f & TraceFlag::LastTick) s += 'L';
    return s.empty() ? "-" : s;
}

}  // namespace

const char* traceEndText(TraceEnd e) {
    switch (e) {
        case TraceEnd::Running: return "the replay was still running";
        case TraceEnd::Completed: return "the level was completed";
        case TraceEnd::Died: return "the player died or the level was restarted";
        case TraceEnd::Left: return "the level was left";
        case TraceEnd::Analyze: return "Analyze was started (the replay was stopped)";
    }
    return "?";
}

// ---- RealTrace -------------------------------------------------------------------------------------------------------------------------
void RealTrace::begin(uint64_t hash, int64_t level, std::string name, size_t eventCount) {
    *this = RealTrace{};
    recording = true;
    macroHash = hash;
    levelId = level;
    levelName = std::move(name);
    events = eventCount;
    calls.reserve(30000);
}

int RealTrace::beginCall(int tick, double clock, float dt, float timeWarp, uint8_t flags, Sample const& s) {
    if (!recording) return -1;
    if (calls.size() >= kTraceMaxCalls) { truncated = true; return -1; }
    TraceCall c;
    c.tick = int32_t(tick);
    c.clock = clock;
    c.clockAfter = clock;
    c.dt = dt;
    c.timeWarp = timeWarp;
    c.frame = frame;
    c.flags = flags;
    c.s = s;
    calls.push_back(c);
    return int(calls.size()) - 1;
}

void RealTrace::noteFed(int idx, int first, int count) {
    if (idx < 0 || size_t(idx) >= calls.size() || count <= 0) return;
    calls[size_t(idx)].fedFirst = int32_t(first);
    calls[size_t(idx)].fedCount = uint16_t(std::min(count, 65535));
}

void RealTrace::endCall(int idx, double clockAfter) {
    if (idx < 0 || size_t(idx) >= calls.size()) return;
    calls[size_t(idx)].clockAfter = clockAfter;
}

void RealTrace::noteFrame(float dt) {
    if (!recording) return;
    frameDt.push_back(dt);   // calls with frame == i ran in the display frame whose dt is frameDt[i] (RecHud::update runs after the PlayLayer's update)
    frame++;
}

// ---- the real trace as one sample per tick -----------------------------------------------------------------------------------------------
int TickSeries::ticksWithData() const {
    int n = 0;
    for (auto h : have) n += h ? 1 : 0;
    return n;
}

TickSeries tickSeries(RealTrace const& tr) {
    TickSeries ts;
    int maxTick = -1;
    for (auto const& c : tr.calls) if (c.tick >= 0 && c.tick <= kTraceMaxTick) maxTick = std::max(maxTick, int(c.tick));
    if (maxTick < 0) return ts;
    size_t n = size_t(maxTick) + 1;
    ts.s.assign(n, Sample{});
    ts.have.assign(n, 0);
    ts.call.assign(n, -1);
    ts.count.assign(n, 0);
    for (size_t i = 0; i < tr.calls.size(); i++) {
        auto const& c = tr.calls[i];
        if (c.tick < 0 || c.tick > kTraceMaxTick) continue;
        size_t t = size_t(c.tick);
        if (!ts.have[t]) { ts.have[t] = 1; ts.s[t] = c.s; ts.call[t] = int32_t(i); }   // the FIRST call of a tick = the state at the start of it
        if (ts.count[t] < 65535) ts.count[t]++;
    }
    return ts;
}

std::vector<uint8_t> frameShapeOf(RealTrace const& tr) {
    std::vector<uint8_t> shape;
    if (tr.calls.empty() || tr.calls.front().tick != 0) return {};
    int n = 0, prevTick = -1;
    bool anyMany = false;
    for (auto const& c : tr.calls) {
        if (int(c.tick) != prevTick + 1) return {};              // a gap, a repeat or a call that went back: the grouping cannot be read
        prevTick = int(c.tick);
        if (++n > kMaxFrameTicks) return {};
        if (c.flags & TraceFlag::LastTick) {
            shape.push_back(uint8_t(n));
            if (n > 1) anyMany = true;
            n = 0;
        }
    }
    if (n > 0) { shape.push_back(uint8_t(n)); if (n > 1) anyMany = true; }   // the playback ended inside a frame
    if (!anyMany) return {};
    return shape;
}

int frameShapeDefault(std::vector<uint8_t> const& shape) {
    int count[kMaxFrameTicks + 1] = {};
    for (uint8_t g : shape) if (g >= 1 && g <= kMaxFrameTicks) count[g]++;
    int best = 1;
    for (int g = 1; g <= kMaxFrameTicks; g++) if (count[g] > count[best]) best = g;
    return best;
}

TraceStats traceStats(RealTrace const& tr) {
    TraceStats st;
    st.calls = tr.calls.size();
    if (tr.calls.empty()) return st;
    auto ts = tickSeries(tr);
    int first = -1, last = -1;
    for (int t = 0; t < ts.size(); t++) if (ts.have[size_t(t)]) { if (first < 0) first = t; last = t; }
    st.firstTick = std::max(first, 0);
    st.lastTick = std::max(last, 0);
    st.ticksSeen = ts.ticksWithData();
    st.skippedTicks = first < 0 ? 0 : (last - first + 1) - st.ticksSeen;
    st.dtMin = st.dtMax = tr.calls.front().dt;
    st.twMin = st.twMax = tr.calls.front().timeWarp;
    std::vector<double> steps;
    steps.reserve(tr.calls.size());
    std::vector<std::pair<uint32_t, int>> groups;   // (frame id, calls)
    bool havePrev = false;
    int prevTick = 0;
    double prevClock = 0;
    for (size_t i = 0; i < tr.calls.size(); i++) {
        auto const& c = tr.calls[i];
        if (c.flags & TraceFlag::HalfTick) st.halfCalls++;
        if (c.flags & TraceFlag::LastTick) st.lastCalls++;
        if (std::fabs(c.clock - double(std::llround(c.clock))) > 1e-3) st.fractional++;
        bool wild = c.tick < 0 || c.tick > kTraceMaxTick;   // a call that claims an impossible tick is counted once and is not part of the tick / step statistics
        if (wild) st.wild++;
        st.dtMin = std::min(st.dtMin, c.dt);
        st.dtMax = std::max(st.dtMax, c.dt);
        st.twMin = std::min(st.twMin, c.timeWarp);
        st.twMax = std::max(st.twMax, c.timeWarp);
        double adv = c.clockAfter - c.clock;
        if (std::fabs(adv - 1.0) <= 2e-3) st.clockInside1++;
        else if (std::fabs(adv - 0.5) <= 2e-3) st.clockInsideHalf++;
        else if (std::fabs(adv) <= 1e-6) st.clockInsideNone++;
        else st.clockInsideOther++;
        if (!wild) {
            if (havePrev) {
                if (c.tick == prevTick) st.repeatedCalls++;
                else if (c.tick < prevTick) st.backwards++;
                steps.push_back(c.clock - prevClock);
            }
            havePrev = true;
            prevTick = c.tick;
            prevClock = c.clock;
        }
        if (groups.empty() || groups.back().first != c.frame) groups.push_back({c.frame, 0});
        groups.back().second++;
    }
    if (!steps.empty()) {
        st.stepPairs = steps.size();
        for (double d : steps) if (std::fabs(d - 1.0) <= 2e-3) st.stepNormal++;
        std::vector<double> tmp = steps;
        std::nth_element(tmp.begin(), tmp.begin() + std::ptrdiff_t(tmp.size() / 2), tmp.end());
        st.stepMedian = tmp[tmp.size() / 2];
        st.stepMin = *std::min_element(steps.begin(), steps.end());
        st.stepMax = *std::max_element(steps.begin(), steps.end());
        st.tps = st.stepMedian > 1e-9 ? double(kTps) / st.stepMedian : 0.0;
    }
    // display frames: FPS from the frame times, steps per frame from the call counts
    double sumDt = 0, minFps = 1e18;
    for (auto const& g : groups) {
        if (size_t(g.first) >= tr.frameDt.size()) continue;
        double dt = double(tr.frameDt[size_t(g.first)]);
        if (dt <= 0) continue;
        st.frames++;
        sumDt += dt;
        minFps = std::min(minFps, 1.0 / dt);
    }
    if (st.frames > 0 && sumDt > 0) { st.fpsAvg = double(st.frames) / sumDt; st.fpsMin = minFps; }
    std::map<int, int> hist;
    size_t from = groups.size() >= 3 ? 1 : 0, to = groups.size() >= 3 ? groups.size() - 1 : groups.size();   // the first and the last frame are partial
    for (size_t i = from; i < to; i++) hist[groups[i].second]++;
    for (auto const& kv : hist) st.stepsPerFrame.push_back(kv);
    return st;
}

// ---- comparison ------------------------------------------------------------------------------------------------------------------------------
bool sampleDiffers(Sample const& a, Sample const& b, float eps) {
    return !(sameVal(a.x1, b.x1, eps) && sameVal(a.y1, b.y1, eps) && sameVal(a.vy1, b.vy1, eps) && sameVal(a.x2, b.x2, eps) &&
             sameVal(a.y2, b.y2, eps) && sameVal(a.vy2, b.vy2, eps));
}

bool verticalDiffers(Sample const& a, Sample const& b, float eps) {
    return !(sameVal(a.y1, b.y1, eps) && sameVal(a.vy1, b.vy1, eps) && sameVal(a.y2, b.y2, eps) && sameVal(a.vy2, b.vy2, eps));
}

namespace {
// The shift test and its verdict: silent[t] against real[t + k], k = -3..+3, on the whole state (x, y, yVel of both players) or on the vertical
// movement only (y, yVel). The verdict rules are the same for both.
struct ShiftAnalysis {
    std::vector<ShiftStat> shifts;     // k = -3 .. +3, in that order
    int firstOver = -1;                // first tick that differs by more than epsilon at k = 0
    int bestK = 0;                     // most equal ticks (ties: the smaller |k|, then the positive one)
    TraceVerdict verdict = TraceVerdict::NoData;
    int verdictK = 0;
};

ShiftAnalysis analyseShifts(std::vector<Sample> const& sim, TickSeries const& real, float eps, bool vertical) {
    ShiftAnalysis A;
    auto differs = [&](Sample const& a, Sample const& b) { return vertical ? verticalDiffers(a, b, eps) : sampleDiffers(a, b, eps); };
    const int nShift = 2 * kTraceMaxShift + 1;
    A.shifts.resize(size_t(nShift));
    for (int i = 0; i < nShift; i++) A.shifts[size_t(i)].k = i - kTraceMaxShift;
    const int simTicks = int(sim.size());
    const int overlap = std::min(simTicks, real.size());
    for (int t = 0; t < overlap; t++) {
        if (real.has(t) && differs(sim[size_t(t)], real.s[size_t(t)])) { A.firstOver = t; break; }
    }
    for (auto& sh : A.shifts) {
        int run = 0;
        for (int t = 0; t < simTicks; t++) {
            int u = t + sh.k;
            if (!real.has(u)) { run = 0; continue; }
            sh.compared++;
            bool tail = A.firstOver >= 0 && t >= A.firstOver;
            if (tail) sh.tailCompared++;
            if (!differs(sim[size_t(t)], real.s[size_t(u)])) {
                sh.matched++;
                if (tail) sh.tailMatched++;
                run++;
                if (run > sh.runLen) { sh.runLen = run; sh.runStart = t - run + 1; }
            } else {
                run = 0;
                if (sh.firstMismatch < 0) sh.firstMismatch = t;
            }
        }
    }
    // the shift with the most equal ticks (ties: the smaller |k|, then the positive one)
    size_t best = size_t(kTraceMaxShift);
    for (size_t i = 0; i < A.shifts.size(); i++) {
        auto const& a = A.shifts[i];
        auto const& b = A.shifts[best];
        if (a.matched > b.matched || (a.matched == b.matched && (std::abs(a.k) < std::abs(b.k) || (std::abs(a.k) == std::abs(b.k) && a.k > b.k)))) best = i;
    }
    A.bestK = A.shifts[best].k;
    // the verdict
    if (A.firstOver < 0) {
        A.verdict = TraceVerdict::Identical;
        return A;
    }
    int wholeK = 0;
    double wholeFrac = 0;
    for (auto const& sh : A.shifts) {
        if (sh.k == 0 || sh.compared < 8) continue;
        double f = double(sh.matched) / double(sh.compared);
        if (f > wholeFrac + 1e-12 || (std::fabs(f - wholeFrac) <= 1e-12 && std::abs(sh.k) < std::abs(wholeK))) { wholeFrac = f; wholeK = sh.k; }
    }
    ShiftStat const& s0 = A.shifts[size_t(kTraceMaxShift)];
    if (wholeK != 0 && wholeFrac >= kTraceShiftWholeFrac) {
        A.verdict = TraceVerdict::ShiftedWhole;
        A.verdictK = wholeK;
    } else if (s0.tailCompared < kTraceTailMin) {
        A.verdict = TraceVerdict::TooShortToTell;
    } else {
        int tailK = 0;
        double tailFrac = 0;
        for (auto const& sh : A.shifts) {
            if (sh.k == 0 || sh.tailCompared < kTraceTailMin) continue;
            double f = double(sh.tailMatched) / double(sh.tailCompared);
            if (f > tailFrac + 1e-12 || (std::fabs(f - tailFrac) <= 1e-12 && std::abs(sh.k) < std::abs(tailK))) { tailFrac = f; tailK = sh.k; }
        }
        if (tailK != 0 && tailFrac >= kTraceShiftTailFrac && A.shifts[size_t(tailK + kTraceMaxShift)].tailMatched > s0.tailMatched) {
            A.verdict = TraceVerdict::ShiftedFromFirstDiff;
            A.verdictK = tailK;
        } else {
            A.verdict = TraceVerdict::NotAShift;
        }
    }
    return A;
}
}  // namespace

TraceCompare compareSamples(std::vector<Sample> const& sim, TickSeries const& real, float eps, int deathTick, Sample const* deathAfter) {
    TraceCompare c;
    c.eps = eps;
    c.simTicks = int(sim.size());
    c.realTicks = real.size();
    const int nShift = 2 * kTraceMaxShift + 1;
    c.shifts.resize(size_t(nShift));
    for (int i = 0; i < nShift; i++) c.shifts[size_t(i)].k = i - kTraceMaxShift;
    c.vshifts = c.shifts;
    if (sim.empty()) { c.why = "the silent replay recorded no samples"; return c; }
    if (real.ticksWithData() == 0) { c.why = "the real playback trace has no ticks"; return c; }
    int overlap = std::min(c.simTicks, c.realTicks);
    c.simBeyondReal = c.simTicks - overlap;
    for (int t = 0; t < overlap; t++) {
        if (!real.has(t)) { c.missingReal++; continue; }
        c.compared++;
        Sample const& a = sim[size_t(t)];
        Sample const& b = real.s[size_t(t)];
        if (c.firstAny < 0 && sampleDiffers(a, b, 0.f)) c.firstAny = t;
        if (c.xFirstOver < 0 && !(sameVal(a.x1, b.x1, eps) && sameVal(a.x2, b.x2, eps))) c.xFirstOver = t;
        if (sampleDiffers(a, b, eps)) {
            c.overCount++;
            if (c.firstOver < 0) { c.firstOver = t; c.simAt = a; c.realAt = b; }
        }
    }
    if (c.compared == 0) { c.why = "no tick of the silent replay is also a tick of the real trace"; return c; }
    c.ok = true;
    {
        ShiftAnalysis whole = analyseShifts(sim, real, eps, false);   // x, y, yVel of both players
        c.shifts = std::move(whole.shifts);
        c.bestK = whole.bestK;
        c.verdict = whole.verdict;
        c.verdictK = whole.verdictK;
        ShiftAnalysis vert = analyseShifts(sim, real, eps, true);     // y, yVel only
        c.vshifts = std::move(vert.shifts);
        c.vFirstOver = vert.firstOver;
        c.vbestK = vert.bestK;
        c.vverdict = vert.verdict;
        c.vverdictK = vert.verdictK;
    }
    if (deathTick >= 0 && deathAfter) {
        c.deathKnown = true;
        c.deathTick = deathTick;
        c.deathSim = *deathAfter;
        if (real.has(deathTick + 1)) {
            c.deathRealHave = true;
            c.realContinued = true;
            c.deathReal = real.s[size_t(deathTick + 1)];
            c.deathEqual = !sampleDiffers(*deathAfter, c.deathReal, eps);
        }
    }
    return c;
}

// ---- clicks nearest the death -------------------------------------------------------------------------------------------------------------
namespace {

// the index of the most equal ticks in a per-shift count (ties: the smaller |k|, then the positive one)
size_t bestShiftIndex(std::vector<int> const& matched) {
    size_t best = size_t(kTraceMaxShift);
    for (size_t i = 0; i < matched.size(); i++) {
        int ki = int(i) - kTraceMaxShift, kb = int(best) - kTraceMaxShift;
        if (matched[i] > matched[best] || (matched[i] == matched[best] && (std::abs(ki) < std::abs(kb) || (std::abs(ki) == std::abs(kb) && ki > kb)))) best = i;
    }
    return best;
}

// The paragraph about the VERTICAL movement (y, yVel; x ignored) that follows a "NOT a tick shift" result. What the whole-state test cannot see: a click that takes
// effect k ticks earlier in one run than in the other, while the horizontal movement stays in step.
std::string verticalVerdictText(TraceCompare const& C) {
    std::string xs = C.xFirstOver < 0 ? "x is equal at every compared tick" : sf("x first differs at tick %d", C.xFirstOver);
    auto whenText = [](int k) { return k > 0 ? std::string("EARLIER in the silent replay than in the real playback") : std::string("LATER in the silent replay than in the real playback"); };
    switch (C.vverdict) {
        case TraceVerdict::Identical:
            return sf("VERTICAL ONLY (y and yVel; x ignored): no difference at any compared tick - only x differs (first at tick %d). That points at the horizontal movement, not at when a click counts (suspected, not proven).",
                      C.xFirstOver);
        case TraceVerdict::ShiftedWhole:
            return sf("VERTICAL ONLY (y and yVel; x ignored): the vertical movement of the silent replay equals the real one SHIFTED by k=%+d (silent[t] == real[t%+d]) over the whole run; %s. "
                      "The vertical change comes %d tick(s) %s. %s",
                      C.vverdictK, C.vverdictK, xs.c_str(), std::abs(C.vverdictK), whenText(C.vverdictK).c_str(),
                      C.xFirstOver < 0 ? "That is the pattern of an input that takes effect that many ticks apart in the two runs while the horizontal movement stays in step (suspected, not proven)."
                                       : "x differs as well, so this explains only part of the difference (suspected, not proven).");
        case TraceVerdict::ShiftedFromFirstDiff:
            return sf("VERTICAL ONLY (y and yVel; x ignored): equal until tick %d; from tick %d on the vertical movement of the silent replay equals the real one SHIFTED by k=%+d (silent[t] == real[t%+d]); %s. "
                      "The vertical change comes %d tick(s) %s. %s",
                      C.vFirstOver - 1, C.vFirstOver, C.vverdictK, C.vverdictK, xs.c_str(), std::abs(C.vverdictK), whenText(C.vverdictK).c_str(),
                      C.xFirstOver < 0 ? "That is the pattern of an input that takes effect that many ticks apart in the two runs while the horizontal movement stays in step (suspected, not proven)."
                                       : "x differs as well, so this explains only part of the difference (suspected, not proven).");
        case TraceVerdict::TooShortToTell:
            return sf("Vertical only (y and yVel; x ignored): they first differ at tick %d, but too few ticks follow it to tell a shift from different physics.", C.vFirstOver);
        default:
            return sf("Vertical only (y and yVel; x ignored): no shift in -%d..+%d explains it either (%s). The two runs differ in more than timing: a different frame structure or different physics at that point (suspected, not proven).",
                      kTraceMaxShift, kTraceMaxShift, xs.c_str());
    }
}

LocalCompare localCompare(std::vector<Sample> const& sim, TickSeries const& real, int lo, int hi, float eps) {
    LocalCompare lc;
    const int nShift = 2 * kTraceMaxShift + 1;
    lc.matchedPerShift.assign(size_t(nShift), 0);
    lc.vMatchedPerShift.assign(size_t(nShift), 0);
    lo = std::max(lo, 0);
    hi = std::min(hi, int(sim.size()) - 1);
    lc.lo = lo;
    lc.hi = hi;
    for (int t = lo; t <= hi; t++) {
        Sample const& a = sim[size_t(t)];
        if (real.has(t)) {
            lc.compared++;
            if (lc.firstOver < 0 && sampleDiffers(a, real.s[size_t(t)], eps)) { lc.firstOver = t; lc.simAt = a; lc.realAt = real.s[size_t(t)]; }
        }
        for (int i = 0; i < nShift; i++) {
            int u = t + i - kTraceMaxShift;
            if (!real.has(u)) continue;
            if (!sampleDiffers(a, real.s[size_t(u)], eps)) lc.matchedPerShift[size_t(i)]++;
            if (!verticalDiffers(a, real.s[size_t(u)], eps)) lc.vMatchedPerShift[size_t(i)]++;
        }
    }
    size_t best = bestShiftIndex(lc.matchedPerShift);
    lc.bestK = int(best) - kTraceMaxShift;
    lc.bestMatched = lc.matchedPerShift[best];
    size_t vbest = bestShiftIndex(lc.vMatchedPerShift);
    lc.vBestK = int(vbest) - kTraceMaxShift;
    lc.vBestMatched = lc.vMatchedPerShift[vbest];
    return lc;
}

// "2394(L f612) 2395(L f613 +1)": the real calls around a tick (the clock is added when it is not a whole tick)
std::string callsAround(RealTrace const& tr, TickSeries const& real, int tick) {
    int firstCall = -1;
    for (int t = std::max(0, tick - 1); t <= tick + 1 && firstCall < 0; t++) if (real.has(t)) firstCall = real.call[size_t(t)];
    if (firstCall < 0) return "(no real call near this tick)";
    std::string s;
    int shown = 0;
    for (size_t i = size_t(firstCall); i < tr.calls.size() && shown < 8; i++) {
        auto const& c = tr.calls[i];
        if (c.tick > tick + 1) break;
        if (c.tick < tick - 1) continue;
        if (!s.empty()) s += " ";
        s += std::to_string(c.tick);
        if (std::fabs(c.clock - double(std::llround(c.clock))) > 1e-3) s += sf("@%.3f", c.clock);
        s += "(" + flagLetters(c.flags) + sf(" f%u", unsigned(c.frame));
        if (c.fedCount) s += sf(" +%u", unsigned(c.fedCount));
        s += ")";
        shown++;
    }
    return s;
}

}  // namespace

std::vector<ClickFacts> nearestClickFacts(Macro const& macro, std::vector<Sample> const& sim, TickSeries const& real, RealTrace const& tr, int refTick,
                                          int n, float eps) {
    std::vector<ClickFacts> out;
    auto ev = finalRunEvents(macro);
    struct Ck { int player, number, pressIdx, releaseIdx, dist; };
    std::vector<Ck> cks;
    int num[2] = {0, 0};
    for (size_t i = 0; i < ev.size(); i++) {
        if (ev[i].type != EventType::Press) continue;
        int p = ev[i].player ? 1 : 0;
        Ck c{p, ++num[p], int(i), -1, 0};
        for (size_t j = i + 1; j < ev.size(); j++) {
            if ((ev[j].player ? 1 : 0) != p) continue;
            if (ev[j].type == EventType::Release) c.releaseIdx = int(j);
            break;   // the next event of this player is the release (or, for a broken macro, another press)
        }
        int pt = ev[i].editedTick;
        int rt = c.releaseIdx >= 0 ? ev[size_t(c.releaseIdx)].editedTick : -1;
        c.dist = refTick < pt ? pt - refTick : (rt >= 0 && refTick > rt ? refTick - rt : 0);
        cks.push_back(c);
    }
    std::stable_sort(cks.begin(), cks.end(), [](Ck const& a, Ck const& b) { return a.dist < b.dist; });
    if (int(cks.size()) > n) cks.resize(size_t(std::max(n, 0)));
    // which real call applied which input
    std::vector<int> eventCall(ev.size(), -1);
    for (size_t i = 0; i < tr.calls.size(); i++) {
        auto const& c = tr.calls[i];
        for (int k = 0; k < int(c.fedCount); k++) {
            int idx = int(c.fedFirst) + k;
            if (c.fedFirst >= 0 && idx >= 0 && size_t(idx) < eventCall.size() && eventCall[size_t(idx)] < 0) eventCall[size_t(idx)] = int(i);
        }
    }
    auto edge = [&](int idx, bool press) {
        EdgeFacts e;
        e.press = press;
        e.tick = ev[size_t(idx)].editedTick;
        int call = eventCall[size_t(idx)];
        if (call >= 0) {
            e.realApplied = true;
            e.realCall = call;
            e.realTick = int(tr.calls[size_t(call)].tick);
            e.realFlags = tr.calls[size_t(call)].flags;
        }
        e.local = localCompare(sim, real, e.tick - kTraceEdgeBefore, e.tick + kTraceEdgeAfter, eps);
        e.callsAround = callsAround(tr, real, e.tick);
        return e;
    };
    for (auto const& c : cks) {
        ClickFacts f;
        f.player = c.player;
        f.number = c.number;
        f.pressTick = ev[size_t(c.pressIdx)].editedTick;
        f.distance = c.dist;
        f.press = edge(c.pressIdx, true);
        if (c.releaseIdx >= 0) {
            f.hasRelease = true;
            f.releaseTick = ev[size_t(c.releaseIdx)].editedTick;
            f.release = edge(c.releaseIdx, false);
        }
        out.push_back(std::move(f));
    }
    return out;
}

// ---- text -------------------------------------------------------------------------------------------------------------------------------------
std::string sampleText(Sample const& s, int player, bool withNames) {
    float x = player ? s.x2 : s.x1, y = player ? s.y2 : s.y1, v = player ? s.vy2 : s.vy1;
    return withNames ? sf("x %.4f  y %.4f  yVel %.4f", double(x), double(y), double(v)) : sf("%.4f, %.4f, %.4f", double(x), double(y), double(v));
}

// ---- v0.4.11: values that are not compared (see Trace.hpp) -----------------------------------------------------------------------------------------------------
std::string vehicleName(int code) {
    static char const* const names[8] = {"cube", "ship", "ufo", "ball", "wave", "robot", "spider", "swing"};
    const int c = std::max(0, code);
    std::string s = names[c & 7];
    if (c & 8) s += "^";
    if (c & 16) s += "<";
    return s;
}

namespace {
bool angleDiffers(float a, float b) { return std::fabs(std::remainder(double(a) - double(b), 360.0)) > double(kDiagEps); }
bool valueDiffers(float a, float b) { return std::fabs(double(a) - double(b)) > double(kDiagEps); }
bool diagFilled(Sample const& s) { return s.rot1 != 0.f || s.rw1 != 0.f || s.rh1 != 0.f || s.mode1 != 0; }
}  // namespace

DiagCompare compareDiagnostics(std::vector<Sample> const& sim, TickSeries const& real, int upTo) {
    DiagCompare d;
    const int n = std::min(std::min(int(sim.size()), real.size()), upTo < 0 ? 0 : (upTo == (1 << 30) ? upTo : upTo + 1));
    for (int t = 0; t < n; t++) {
        if (!real.has(t)) continue;
        Sample const& a = sim[size_t(t)];
        Sample const& b = real.s[size_t(t)];
        if (diagFilled(a) || diagFilled(b)) d.filled = true;
        auto note = [&](DiagDiff& dd, bool differs, float x, float y, float x2, float y2) {
            dd.compared++;
            if (!differs) return;
            if (dd.first < 0) { dd.first = t; dd.sim = x; dd.real = y; dd.sim2 = x2; dd.real2 = y2; }
            dd.count++;
        };
        note(d.rot, angleDiffers(a.rot1, b.rot1), a.rot1, b.rot1, 0.f, 0.f);
        note(d.box, valueDiffers(a.rw1, b.rw1) || valueDiffers(a.rh1, b.rh1), a.rw1, b.rw1, a.rh1, b.rh1);
        note(d.vehicle, a.mode1 != b.mode1, float(a.mode1), float(b.mode1), 0.f, 0.f);
    }
    return d;
}

std::string diagCompareText(DiagCompare const& d) {
    if (!d.filled) return {};
    std::string t;
    if (d.rot.first < 0) t = "rotation equal";
    else t = sf("rotation first differs at tick %d (silent %.3f, real %.3f)", d.rot.first, double(d.rot.sim), double(d.rot.real));
    if (d.box.first < 0) t += "; hit box equal";
    else t += sf("; hit box first differs at tick %d (silent %.2f x %.2f, real %.2f x %.2f)", d.box.first, double(d.box.sim), double(d.box.sim2), double(d.box.real), double(d.box.real2));
    if (d.vehicle.first < 0) t += "; vehicle equal";
    else t += sf("; vehicle first differs at tick %d (silent %s, real %s)", d.vehicle.first, vehicleName(int(d.vehicle.sim)).c_str(), vehicleName(int(d.vehicle.real)).c_str());
    return t;
}

std::vector<std::string> diagnosticLines(std::vector<Sample> const& sim, TickSeries const& real, int at, int before, int after) {
    std::vector<std::string> v;
    const DiagCompare d = compareDiagnostics(sim, real);
    if (!d.filled) return v;
    v.push_back("Values that are NOT compared (they decide nothing; they are shown to find a cause): the rotation of the player's sprite in degrees, the size of its hit box, its vehicle "
                "(^ = upside down, < = sideways).");
    if (d.rot.first < 0) v.push_back(sf("  rotation: equal (within %.2f degrees) at all %d compared ticks", double(kDiagEps), d.rot.compared));
    else v.push_back(sf("  rotation: FIRST DIFFERENCE at tick %d: silent %.3f, real %.3f; %d of %d compared ticks differ", d.rot.first, double(d.rot.sim), double(d.rot.real), d.rot.count, d.rot.compared));
    if (d.box.first < 0) v.push_back(sf("  hit box: equal (within %.2f) at all %d compared ticks", double(kDiagEps), d.box.compared));
    else v.push_back(sf("  hit box: FIRST DIFFERENCE at tick %d: silent %.2f x %.2f, real %.2f x %.2f; %d of %d compared ticks differ", d.box.first, double(d.box.sim), double(d.box.sim2),
                        double(d.box.real), double(d.box.real2), d.box.count, d.box.compared));
    if (d.vehicle.first < 0) v.push_back(sf("  vehicle: equal at all %d compared ticks", d.vehicle.compared));
    else v.push_back(sf("  vehicle: FIRST DIFFERENCE at tick %d: silent %s, real %s; %d of %d compared ticks differ", d.vehicle.first, vehicleName(int(d.vehicle.sim)).c_str(),
                        vehicleName(int(d.vehicle.real)).c_str(), d.vehicle.count, d.vehicle.compared));
    if (at >= 0 && at < int(sim.size())) {
        v.push_back(sf("  around tick %d (rotation, hit box, vehicle):", at));
        const int hi = std::min(at + std::max(0, after), int(sim.size()) - 1);
        for (int t = std::max(0, at - std::max(0, before)); t <= hi; t++) {
            Sample const& a = sim[size_t(t)];
            if (!real.has(t)) { v.push_back(sf("    tick %d: silent %.3f  %.1fx%.1f  %s   real: no data", t, double(a.rot1), double(a.rw1), double(a.rh1), vehicleName(a.mode1).c_str())); continue; }
            Sample const& b = real.s[size_t(t)];
            const bool differs = angleDiffers(a.rot1, b.rot1) || valueDiffers(a.rw1, b.rw1) || valueDiffers(a.rh1, b.rh1) || a.mode1 != b.mode1;
            v.push_back(sf("    tick %d: silent %9.3f  %.1fx%.1f  %-7s  real %9.3f  %.1fx%.1f  %-7s  %s", t, double(a.rot1), double(a.rw1), double(a.rh1), vehicleName(a.mode1).c_str(),
                           double(b.rot1), double(b.rw1), double(b.rh1), vehicleName(b.mode1).c_str(), differs ? "DIFFERENT" : "equal"));
        }
    }
    return v;
}

// ---- v0.4.12: the hidden state of the game (see Trace.hpp, analysis/Ext.hpp) ------------------------------------------------------------------------------------------------------
namespace {
struct ExtInfo { char const* name; char const* text; ExtKind kind; };
constexpr ExtInfo kExtInfo[] = {
#define GDFWR_X(id, kind, text) {#id, text, ExtKind::kind},
    GDFWR_EXT_VARS(GDFWR_X)
#undef GDFWR_X
};
static_assert(sizeof(kExtInfo) / sizeof(kExtInfo[0]) == size_t(kExtCount), "the table of hidden values does not match its enum");

// The two scheduler values that cannot be equal: the real game runs display frames, the silent replay has none. They are listed apart so that they do not look like a cause.
bool isContextVar(int id) { return id == E_DirDelta || id == E_DirFrames; }
constexpr size_t kRunKeep = 12;   // runs of consecutive differing ticks kept per value
}  // namespace

char const* extName(int id) { return id >= 0 && id < int(kExtCount) ? kExtInfo[id].name : "?"; }
char const* extText(int id) { return id >= 0 && id < int(kExtCount) ? kExtInfo[id].text : "?"; }
ExtKind extKind(int id) { return id >= 0 && id < int(kExtCount) ? kExtInfo[id].kind : ExtKind::Value; }

bool extDiffers(int id, float a, float b) {
    if (std::isnan(a) || std::isnan(b)) return false;
    const double x = double(a), y = double(b);
    switch (extKind(id)) {
        case ExtKind::Angle: return std::fabs(std::remainder(x - y, 360.0)) > 1e-3;
        case ExtKind::Flag:
        case ExtKind::Count: return a != b;
        case ExtKind::Time: return std::fabs(x - y) > 2e-4;
        case ExtKind::Value: break;
    }
    const double d = std::fabs(x - y), m = std::max(std::fabs(x), std::fabs(y));
    return d > std::max(1e-3, 1e-6 * m);
}

std::string extValueText(int id, float v) {
    if (std::isnan(v)) return "n/a";
    switch (extKind(id)) {
        case ExtKind::Flag:
        case ExtKind::Count: return sf("%.0f", double(v));
        case ExtKind::Angle: return sf("%.3f", double(v));
        case ExtKind::Time: return sf("%.5f", double(v));
        case ExtKind::Value: break;
    }
    return sf("%.6g", double(v));
}

void RunList::add(int tick) {
    if (!runs.empty() && tick <= runs.back().second) return;
    if (!runs.empty() && tick == runs.back().second + 1) { runs.back().second = tick; return; }
    if (runs.size() >= kRunKeep) { more = true; return; }
    runs.push_back({tick, tick});
}

std::string RunList::text(size_t maxRuns) const {
    std::string s;
    const size_t n = std::min(maxRuns, runs.size());
    for (size_t i = 0; i < n; i++) {
        if (i) s += ", ";
        s += runs[i].first == runs[i].second ? std::to_string(runs[i].first) : sf("%d-%d", runs[i].first, runs[i].second);
    }
    if (runs.size() > n || more) s += s.empty() ? "..." : ", ...";
    return s;
}

VarCompare compareVariables(std::vector<Sample> const& sim, TickSeries const& real, int upTo) {
    VarCompare c;
    const int n = std::min(std::min(int(sim.size()), real.size()), upTo < 0 ? 0 : (upTo == (1 << 30) ? upTo : upTo + 1));
    std::vector<VarDiff> vd(static_cast<size_t>(kExtCount));
    for (int i = 0; i < int(kExtCount); i++) vd[size_t(i)].id = i;
    std::vector<ChunkDiff> cd(static_cast<size_t>(kChunkMax));
    for (int i = 0; i < kChunkMax; i++) cd[size_t(i)].chunk = i;
    for (int t = 0; t < n; t++) {
        if (!real.has(t)) continue;
        Ext const* a = sim[size_t(t)].ext.get();
        Ext const* b = real.s[size_t(t)].ext.get();
        if (!a || !b) continue;
        c.compared++;
        if (c.firstTick < 0) c.firstTick = t;
        c.lastTick = t;
        for (int i = 0; i < int(kExtCount); i++) {
            const float x = a->v[i], y = b->v[i];
            if (std::isnan(x) || std::isnan(y)) continue;
            VarDiff& d = vd[size_t(i)];
            c.haveVars = true;
            d.compared++;
            if (!extDiffers(i, x, y)) continue;
            if (d.first < 0) { d.first = t; d.sim = x; d.real = y; d.fromStart = d.compared == 1; }
            d.count++;
            d.runs.add(t);
        }
        const int nc = std::min(std::min(int(a->chunkCount), int(b->chunkCount)), kChunkMax);
        for (int k = 0; k < nc; k++) {
            ChunkDiff& d = cd[size_t(k)];
            c.haveChunks = true;
            d.compared++;
            if (a->chunk[k] == b->chunk[k]) continue;
            if (d.first < 0) { d.first = t; d.sim = a->chunk[k]; d.real = b->chunk[k]; d.fromStart = d.compared == 1; }
            d.count++;
            d.runs.add(t);
        }
    }
    for (auto& d : vd) if (d.first >= 0) c.vars.push_back(std::move(d));
    for (auto& d : cd) if (d.first >= 0) c.chunks.push_back(std::move(d));
    // events first (earliest first), then the values that differ from the first compared tick on, then the two scheduler values that cannot be equal
    std::stable_sort(c.vars.begin(), c.vars.end(), [](VarDiff const& p, VarDiff const& q) {
        const int rp = isContextVar(p.id) ? 2 : (p.fromStart ? 1 : 0), rq = isContextVar(q.id) ? 2 : (q.fromStart ? 1 : 0);
        if (rp != rq) return rp < rq;
        if (rp == 0 && p.first != q.first) return p.first < q.first;
        return p.id < q.id;
    });
    std::stable_sort(c.chunks.begin(), c.chunks.end(), [](ChunkDiff const& p, ChunkDiff const& q) {
        if (p.fromStart != q.fromStart) return !p.fromStart;
        if (!p.fromStart && p.first != q.first) return p.first < q.first;
        return p.chunk < q.chunk;
    });
    return c;
}

std::string earliestVariableText(VarCompare const& c) {
    for (auto const& d : c.vars) {
        if (d.fromStart || isContextVar(d.id)) continue;
        std::string s = sf("tick %d: %s (silent %s, real %s)", d.first, extName(d.id), extValueText(d.id, d.sim).c_str(), extValueText(d.id, d.real).c_str());
        int same = 0;
        for (auto const& e : c.vars) if (&e != &d && !e.fromStart && !isContextVar(e.id) && e.first == d.first) same++;
        if (same > 0) s += sf(" and %d more at the same tick", same);
        return s;
    }
    return {};
}

int earliestVariableTick(VarCompare const& c) {
    for (auto const& d : c.vars)
        if (!d.fromStart && !isContextVar(d.id)) return d.first;
    return -1;
}

std::vector<std::string> variableLines(VarCompare const& c, std::vector<std::string> const& chunkNames, size_t maxVars, size_t maxChunks) {
    std::vector<std::string> v;
    if (!c.haveVars && !c.haveChunks) return v;
    v.push_back(sf("HIDDEN STATE of the game (measured at every tick of both runs, never used by any decision): %d ticks (%d..%d) have it on both sides; %d named values (slope and rotation "
                   "state, timers, flags, running actions, the layer's counters) and a hash of every %d bytes of the player object's memory. A value is listed when it differs; "
                   "a value that is not listed was equal at every compared tick.",
                   c.compared, c.firstTick, c.lastTick, int(kExtCount), kChunkBytes));
    std::vector<VarDiff const*> events, offsets, context;
    for (auto const& d : c.vars) (isContextVar(d.id) ? context : (d.fromStart ? offsets : events)).push_back(&d);
    auto valueLine = [&](VarDiff const& d) {
        return sf("    tick %d  %s (%s): silent %s, real %s; differs at %d of %d compared ticks (%s)", d.first, extName(d.id), extText(d.id), extValueText(d.id, d.sim).c_str(),
                  extValueText(d.id, d.real).c_str(), d.count, d.compared, d.runs.text().c_str());
    };
    const bool allEqual = events.empty() && offsets.empty() && c.chunks.empty();
    if (allEqual) {
        v.push_back("  every named value and every memory chunk that was compared is EQUAL at all compared ticks.");
    } else {
        if (!events.empty()) {
            v.push_back(sf("  EARLIEST DIFFERENCE of any named value: %s", earliestVariableText(c).c_str()));
            v.push_back(sf("  %zu named value(s) become different at some tick (earliest first; the first tick is the first tick at which the two sides differ):", events.size()));
            for (size_t i = 0; i < events.size() && i < maxVars; i++) v.push_back(valueLine(*events[i]));
            if (events.size() > maxVars) v.push_back(sf("    ... and %zu more (they are all in the csv file with the hidden values)", events.size() - maxVars));
        } else if (c.haveVars) {
            v.push_back("  no named value becomes different at some tick (each one is either equal throughout or different from the first compared tick on).");
        }
        if (!offsets.empty()) {
            v.push_back(sf("  %zu named value(s) already differ at the FIRST compared tick (a constant offset or a different history, not an event):", offsets.size()));
            for (size_t i = 0; i < offsets.size() && i < maxVars; i++) v.push_back(valueLine(*offsets[i]));
            if (offsets.size() > maxVars) v.push_back(sf("    ... and %zu more", offsets.size() - maxVars));
        }
    }
    if (!context.empty()) {
        std::string s = "  scheduler values that cannot be equal (the real game runs display frames, the silent replay has none):";
        for (auto const* d : context) s += sf(" %s (first tick %d: silent %s, real %s);", extName(d->id), d->first, extValueText(d->id, d->sim).c_str(), extValueText(d->id, d->real).c_str());
        v.push_back(s);
    }
    if (c.haveChunks && !c.chunks.empty()) {
        size_t ev = 0;
        for (auto const& d : c.chunks) if (!d.fromStart) ev++;
        v.push_back(sf("  memory of the player object: %zu chunk(s) of %d bytes differ at some tick (%zu become different at a tick, %zu differ from the first tick on). A chunk can also differ "
                       "because it holds a pointer: heap addresses are not the same in two runs.", c.chunks.size(), kChunkBytes, ev, c.chunks.size() - ev));
        for (size_t i = 0; i < c.chunks.size() && i < maxChunks; i++) {
            auto const& d = c.chunks[i];
            std::string names = size_t(d.chunk) < chunkNames.size() && !chunkNames[size_t(d.chunk)].empty() ? " [" + chunkNames[size_t(d.chunk)] + "]" : std::string();
            v.push_back(sf("    %s bytes %d-%d%s: hash silent 0x%04x, real 0x%04x; differs at %d of %d compared ticks (%s)", d.fromStart ? "from the first tick:" : sf("tick %d:", d.first).c_str(),
                           d.chunk * kChunkBytes, d.chunk * kChunkBytes + kChunkBytes - 1, names.c_str(), unsigned(d.sim), unsigned(d.real), d.count, d.compared, d.runs.text().c_str()));
        }
        if (c.chunks.size() > maxChunks) v.push_back(sf("    ... and %zu more chunk(s)", c.chunks.size() - maxChunks));
    }
    return v;
}

std::string variablesCsvOf(std::vector<Sample> const& sim, TickSeries const& real, VarCompare const& c, size_t maxCols, size_t maxChunkCols) {
    std::vector<int> vars, chunks;
    for (auto const& d : c.vars) { if (vars.size() >= maxCols) break; vars.push_back(d.id); }
    for (auto const& d : c.chunks) { if (chunks.size() >= maxChunkCols) break; chunks.push_back(d.chunk); }
    if (vars.empty() && chunks.empty()) return {};
    // the rows: from 60 ticks before the earliest tick at which something BECOMES different (or the first compared tick when everything differs from the start), at most 2400 of them
    int lo = c.firstTick;
    int earliest = -1;
    for (auto const& d : c.vars) if (!d.fromStart && !isContextVar(d.id) && (earliest < 0 || d.first < earliest)) earliest = d.first;
    for (auto const& d : c.chunks) if (!d.fromStart && (earliest < 0 || d.first < earliest)) earliest = d.first;
    if (earliest >= 0) lo = std::max(c.firstTick, earliest - 60);
    const int hi = std::min(c.lastTick, lo + 2399);
    std::string s = "tick";
    for (int id : vars) s += sf(",silent_%s,real_%s", extName(id), extName(id));
    for (int k : chunks) s += sf(",silent_chunk%d,real_chunk%d", k, k);
    s += "\n";
    for (int t = lo; t <= hi && t >= 0; t++) {
        Ext const* a = t < int(sim.size()) ? sim[size_t(t)].ext.get() : nullptr;
        Ext const* b = real.has(t) ? real.s[size_t(t)].ext.get() : nullptr;
        if (!a && !b) continue;
        s += std::to_string(t);
        for (int id : vars) {
            s += ",";
            if (a && !std::isnan(a->v[id])) s += sf("%.9g", double(a->v[id]));
            s += ",";
            if (b && !std::isnan(b->v[id])) s += sf("%.9g", double(b->v[id]));
        }
        for (int k : chunks) {
            s += ",";
            if (a && k < int(a->chunkCount)) s += sf("%04x", unsigned(a->chunk[k]));
            s += ",";
            if (b && k < int(b->chunkCount)) s += sf("%04x", unsigned(b->chunk[k]));
        }
        s += "\n";
    }
    return s;
}

int earliestVisibleDifference(TraceCompare const& cmp, DiagCompare const& d) {
    int best = -1;
    auto take = [&](int t) { if (t >= 0 && (best < 0 || t < best)) best = t; };
    if (cmp.ok) take(cmp.firstOver);
    if (d.filled) { take(d.rot.first); take(d.box.first); take(d.vehicle.first); }
    return best;
}

// ---- v0.4.12: the display frames of the real playback ---------------------------------------------------------------------------------------------------------------------------
std::vector<uint32_t> frameOfGroups(RealTrace const& tr) {
    std::vector<uint32_t> out;
    if (frameShapeOf(tr).empty()) return out;
    bool start = true;
    for (auto const& c : tr.calls) {
        if (start) { out.push_back(c.frame); start = false; }
        if (c.flags & TraceFlag::LastTick) start = true;
    }
    return out;
}

FrameTimeStats frameTimeStats(RealTrace const& tr) {
    FrameTimeStats f;
    f.frames = tr.frameDt.size();
    if (f.frames == 0) return f;
    std::vector<double> v;
    v.reserve(f.frames);
    for (float d : tr.frameDt) v.push_back(double(d));
    f.minDt = f.maxDt = v[0];
    for (double d : v) { f.sum += d; f.minDt = std::min(f.minDt, d); f.maxDt = std::max(f.maxDt, d); }
    f.meanDt = f.sum / double(v.size());
    std::vector<double> sorted = v;
    std::sort(sorted.begin(), sorted.end());
    f.medianDt = sorted.size() % 2 ? sorted[sorted.size() / 2] : 0.5 * (sorted[sorted.size() / 2 - 1] + sorted[sorted.size() / 2]);
    double var = 0;
    for (double d : v) { var += (d - f.meanDt) * (d - f.meanDt); if (std::fabs(d - f.medianDt) > 5e-4) f.off++; }
    f.stdDt = std::sqrt(var / double(v.size()));
    return f;
}

std::string framesCsvOf(RealTrace const& tr) {
    const size_t nf = tr.frameDt.size();
    uint32_t maxFrame = 0;
    for (auto const& c : tr.calls) maxFrame = std::max(maxFrame, c.frame);
    const size_t rows = std::max(nf, tr.calls.empty() ? size_t(0) : size_t(maxFrame) + 1);
    std::vector<int> steps(rows, 0), first(rows, -1), last(rows, -1);
    for (auto const& c : tr.calls) {
        const size_t f = c.frame;
        if (f >= rows) continue;
        steps[f]++;
        if (first[f] < 0) first[f] = int(c.tick);
        last[f] = int(c.tick);
    }
    // dt = the time of the display frame (what CCScheduler::update got); time_start = the sum of the dts before it; steps = processCommands calls that ran in it
    std::string s = "frame,dt,time_start,steps,first_tick,last_tick\n";
    s.reserve(rows * 44 + 60);
    double t0 = 0;
    for (size_t i = 0; i < rows; i++) {
        if (i < nf) s += sf("%zu,%.9g,%.6f,%d,", i, double(tr.frameDt[i]), t0, steps[i]);
        else s += sf("%zu,,,%d,", i, steps[i]);
        s += first[i] >= 0 ? sf("%d,%d\n", first[i], last[i]) : std::string(",\n");
        if (i < nf) t0 += double(tr.frameDt[i]);
    }
    return s;
}

std::vector<std::string> frameTimeLines(RealTrace const& tr) {
    std::vector<std::string> v;
    const FrameTimeStats f = frameTimeStats(tr);
    if (f.frames == 0) return v;
    v.push_back(sf("Display frames of the REAL playback: %zu frames, %.3f s in all; time of a frame: median %.4f ms (%.2f FPS), mean %.4f ms, min %.4f, max %.4f, standard deviation %.4f ms; "
                   "%zu frame(s) are more than 0.5 ms away from the median. (The game moves its action manager by the time of the display frame before it takes the physics steps; "
                   "the silent replay has no display frames.)",
                   f.frames, f.sum, f.medianDt * 1e3, f.medianDt > 0 ? 1.0 / f.medianDt : 0.0, f.meanDt * 1e3, f.minDt * 1e3, f.maxDt * 1e3, f.stdDt * 1e3, f.off));
    return v;
}

// ---- v0.4.12: the real playback against the real playback before it --------------------------------------------------------------------------------------------------------------
std::vector<std::string> realVsRealLines(TickSeries const& earlier, TickSeries const& now, std::vector<float> const& dtA, std::vector<float> const& dtB,
                                         std::vector<std::string> const& chunkNames) {
    std::vector<std::string> v;
    const int n = std::min(earlier.size(), now.size());
    int compared = 0, firstAny = -1, first = -1, over = 0, lastBoth = -1;
    Sample fa, fb;
    for (int t = 0; t < n; t++) {
        if (!earlier.has(t) || !now.has(t)) continue;
        compared++;
        lastBoth = t;
        Sample const& a = earlier.s[size_t(t)];
        Sample const& b = now.s[size_t(t)];
        if (firstAny < 0 && sampleDiffers(a, b, 0.f)) firstAny = t;
        if (sampleDiffers(a, b, kTraceEpsilon)) { over++; if (first < 0) { first = t; fa = a; fb = b; } }
    }
    if (compared == 0) return v;
    v.push_back("REAL PLAYBACK against the REAL PLAYBACK BEFORE IT (the same macro on the same level, both recorded by this mod). This is the question whether the game is reproducible "
                "against itself: if two real playbacks differ, no silent replay can be expected to equal both.");
    v.push_back(sf("  %d ticks (0..%d) have data in both; the earlier playback ran to tick %d, this one to tick %d", compared, lastBoth, earlier.size() - 1, now.size() - 1));
    if (first < 0)
        v.push_back(firstAny < 0 ? "  positions and speeds (x, y, yVel of both players): BIT-IDENTICAL at every compared tick"
                                 : sf("  positions and speeds: equal within %g at every compared tick (not bit-identical from tick %d on)", double(kTraceEpsilon), firstAny));
    else
        v.push_back(sf("  positions and speeds: FIRST DIFFERENCE at tick %d: earlier (%s), now (%s); %d of %d compared ticks differ by more than %g", first, sampleText(fa, 0, false).c_str(),
                       sampleText(fb, 0, false).c_str(), over, compared, double(kTraceEpsilon)));
    const DiagCompare d = compareDiagnostics(earlier.s, now);
    if (d.filled) v.push_back("  " + diagCompareText(d) + "   (earlier = silent in that sentence, now = real)");
    // the display frames of the two playbacks
    if (!dtA.empty() && !dtB.empty()) {
        const size_t m = std::min(dtA.size(), dtB.size());
        double maxDiff = 0, sumA = 0, sumB = 0;
        size_t off = 0;
        for (size_t i = 0; i < m; i++) {
            const double diff = std::fabs(double(dtA[i]) - double(dtB[i]));
            maxDiff = std::max(maxDiff, diff);
            if (diff > 5e-4) off++;
            sumA += double(dtA[i]);
            sumB += double(dtB[i]);
        }
        v.push_back(sf("  display frame times: %zu and %zu frames; over the first %zu: the biggest difference between frame i of the two is %.4f ms, %zu frame(s) differ by more than 0.5 ms, "
                       "total time %.4f s and %.4f s", dtA.size(), dtB.size(), m, maxDiff * 1e3, off, sumA, sumB));
    }
    const VarCompare c = compareVariables(earlier.s, now);
    if (c.haveVars || c.haveChunks) {
        v.push_back("  (in the lines about the hidden values below, \"silent\" stands for the EARLIER real playback and \"real\" for THIS one)");
        for (auto const& l : variableLines(c, chunkNames, 12, 10)) v.push_back("  " + l);
    }
    bool hiddenDiffers = !c.chunks.empty();
    for (auto const& e : c.vars) if (!isContextVar(e.id)) hiddenDiffers = true;
    const bool visibleDiffers = d.rot.first >= 0 || d.box.first >= 0 || d.vehicle.first >= 0;
    if (first >= 0)
        v.push_back("  => the game is NOT reproducible against itself on this macro: the two real playbacks differ. What the two had different (frame times, the values above) is what the silent "
                    "replay must be given for it to be able to follow either.");
    else if (firstAny >= 0)
        v.push_back("  => the two real playbacks are equal within the limit but not bit-identical: the game is not exactly reproducible against itself.");
    else if (visibleDiffers)
        v.push_back("  => the two real playbacks agree on positions and speeds but differ in the rotation, the hit box or the vehicle (see above).");
    else if (hiddenDiffers)
        v.push_back("  => the two real playbacks agree on everything visible; the hidden values listed above differ between them (a memory chunk can differ because it holds a pointer).");
    else
        v.push_back("  => the two real playbacks are equal in everything that is compared: the game IS reproducible against itself here, so a silent replay can be expected to be able to equal it.");
    return v;
}

std::string stepsPerFrameText(std::vector<std::pair<int, int>> const& v, size_t maxItems) {
    if (v.empty()) return "n/a";
    std::vector<std::pair<int, int>> byCount = v;
    std::stable_sort(byCount.begin(), byCount.end(), [](auto const& a, auto const& b) { return a.second > b.second; });
    if (byCount.size() > maxItems) byCount.resize(maxItems);
    std::sort(byCount.begin(), byCount.end());
    std::string s;
    for (auto const& kv : byCount) { if (!s.empty()) s += ", "; s += sf("%d x %d", kv.first, kv.second); }
    if (v.size() > byCount.size()) s += sf(", ... (%zu different sizes: %d..%d)", v.size(), v.front().first, v.back().first);
    return s;
}

std::vector<std::string> wrapLines(std::string const& text, size_t width, std::string const& indent) {
    std::vector<std::string> out;
    if (width < indent.size() + 2) width = indent.size() + 2;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        while (line.size() > width) {
            size_t cut = line.rfind(' ', width);
            if (cut == std::string::npos || cut < width / 2) cut = width;
            out.push_back(line.substr(0, cut));
            size_t next = cut;
            while (next < line.size() && line[next] == ' ') next++;
            line = indent + line.substr(next);
        }
        out.push_back(line);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

std::vector<std::string> describeRealTrace(RealTrace const& tr) {
    std::vector<std::string> v;
    if (tr.calls.empty()) { v.push_back("real playback: no processCommands call was recorded"); return v; }
    auto st = traceStats(tr);
    v.push_back(sf("real playback recorded: %zu calls, ticks %d..%d (%d different ticks), ended: %s%s", st.calls, st.firstTick, st.lastTick, st.ticksSeen,
                   traceEndText(tr.end), tr.truncated ? sf(" (TRACE CUT at %zu calls: the rest of the playback is not in it)", kTraceMaxCalls).c_str() : ""));
    if (!tr.killer.empty()) v.push_back(sf("  the real playback died during tick %d: ", tr.killTick) + tr.killer);
    v.push_back(sf("  frame structure: %zu display frames with steps; steps per frame: %s; half-tick calls %zu, last-tick calls %zu, calls on a fractional clock %zu",
                   st.frames, stepsPerFrameText(st.stepsPerFrame).c_str(), st.halfCalls, st.lastCalls, st.fractional));
    v.push_back(sf("  tick counter: skipped ticks %d, calls on the same tick as the call before %d, calls that went back %d, calls out of range %d", st.skippedTicks,
                   st.repeatedCalls, st.backwards, st.wild));
    v.push_back(sf("  level clock: the game's own processCommands moved it by 1 tick in %zu of %zu calls (by 0.5 tick in %zu, not at all in %zu, other %zu)",
                   st.clockInside1, st.calls, st.clockInsideHalf, st.clockInsideNone, st.clockInsideOther));
    if (st.stepPairs > 0)
        v.push_back(sf("  step length: consecutive calls are %.4f ticks apart (median; min %.4f, max %.4f; %zu of %zu within 0.2 %% of 1.0) = %.1f TPS", st.stepMedian,
                       st.stepMin, st.stepMax, st.stepNormal, st.stepPairs, st.tps));
    v.push_back(sf("  FPS (display frames that ran steps): avg %.1f, min %.1f; dt of the calls %.8f .. %.8f (1/240 = %.8f); time warp %.3f .. %.3f", st.fpsAvg, st.fpsMin,
                   double(st.dtMin), double(st.dtMax), 1.0 / 240.0, double(st.twMin), double(st.twMax)));
    return v;
}

namespace {

std::string num9(float v) { return sf("%.9g", double(v)); }

std::string callsCsvOf(RealTrace const& tr) {
    // v0.4.11: the last four columns (rot1 ... vehicle1) are values that are NOT compared (see Trace.hpp, compareDiagnostics); 0 = the game did not give them
    std::string s = "call,tick,clock,clock_after,dt,time_warp,frame,flags,fed_first,fed_count,x1,y1,yvel1,x2,y2,yvel2,rot1,box_w1,box_h1,vehicle1\n";
    s.reserve(tr.calls.size() * 140 + 100);
    for (size_t i = 0; i < tr.calls.size(); i++) {
        auto const& c = tr.calls[i];
        s += sf("%zu,%d,%.6f,%.6f,%.9g,%.9g,%u,%s,%d,%u,", i, int(c.tick), c.clock, c.clockAfter, double(c.dt), double(c.timeWarp), unsigned(c.frame),
                flagLetters(c.flags).c_str(), int(c.fedFirst), unsigned(c.fedCount));
        s += num9(c.s.x1) + "," + num9(c.s.y1) + "," + num9(c.s.vy1) + "," + num9(c.s.x2) + "," + num9(c.s.y2) + "," + num9(c.s.vy2);
        s += sf(",%.4f,%.4f,%.4f,%d\n", double(c.s.rot1), double(c.s.rw1), double(c.s.rh1), c.s.mode1);
    }
    return s;
}

std::string compareCsvOf(std::vector<Sample> const& sim, TickSeries const& real, RealTrace const& tr, float eps) {
    std::string s =
        "tick,silent_x1,silent_y1,silent_yvel1,real_x1,real_y1,real_yvel1,diff_x1,diff_y1,diff_yvel1,differs,real_calls,real_flags,real_frame,real_fed,"
        "silent_x2,silent_y2,silent_yvel2,real_x2,real_y2,real_yvel2,"
        // v0.4.11: values that are NOT compared (the gate ignores them): the rotation of the sprite, the hit box, the vehicle; blank = no data on that side
        "silent_rot1,real_rot1,silent_box_w1,real_box_w1,silent_box_h1,real_box_h1,silent_vehicle1,real_vehicle1\n";
    int n = std::max(int(sim.size()), real.size());
    s.reserve(size_t(n) * 200 + 200);
    for (int t = 0; t < n; t++) {
        bool hs = t < int(sim.size()), hr = real.has(t);
        s += std::to_string(t) + ",";
        if (hs) s += num9(sim[size_t(t)].x1) + "," + num9(sim[size_t(t)].y1) + "," + num9(sim[size_t(t)].vy1) + ","; else s += ",,,";
        if (hr) s += num9(real.s[size_t(t)].x1) + "," + num9(real.s[size_t(t)].y1) + "," + num9(real.s[size_t(t)].vy1) + ","; else s += ",,,";
        if (hs && hr) {
            auto const& a = sim[size_t(t)];
            auto const& b = real.s[size_t(t)];
            s += num9(a.x1 - b.x1) + "," + num9(a.y1 - b.y1) + "," + num9(a.vy1 - b.vy1) + "," + (sampleDiffers(a, b, eps) ? "1" : "0") + ",";
        } else {
            s += ",,,,";
        }
        if (hr) {
            auto const& c = tr.calls[size_t(real.call[size_t(t)])];
            s += sf("%u,%s,%u,%u,", unsigned(real.count[size_t(t)]), flagLetters(c.flags).c_str(), unsigned(c.frame), unsigned(c.fedCount));
        } else {
            s += ",,,,";
        }
        if (hs) s += num9(sim[size_t(t)].x2) + "," + num9(sim[size_t(t)].y2) + "," + num9(sim[size_t(t)].vy2) + ","; else s += ",,,";
        if (hr) s += num9(real.s[size_t(t)].x2) + "," + num9(real.s[size_t(t)].y2) + "," + num9(real.s[size_t(t)].vy2); else s += ",,";
        // v0.4.11: the values that are not compared, silent then real for each of the four
        auto pair = [&](float a, float b, char const* fmt) {
            s += ",";
            if (hs) s += sf(fmt, double(a));
            s += ",";
            if (hr) s += sf(fmt, double(b));
        };
        Sample const* sa = hs ? &sim[size_t(t)] : nullptr;
        Sample const* sb = hr ? &real.s[size_t(t)] : nullptr;
        pair(sa ? sa->rot1 : 0.f, sb ? sb->rot1 : 0.f, "%.4f");
        pair(sa ? sa->rw1 : 0.f, sb ? sb->rw1 : 0.f, "%.4f");
        pair(sa ? sa->rh1 : 0.f, sb ? sb->rh1 : 0.f, "%.4f");
        pair(sa ? float(sa->mode1) : 0.f, sb ? float(sb->mode1) : 0.f, "%.0f");
        s += "\n";
    }
    return s;
}

}  // namespace

// ---- the steps the game did not take (v0.3.3) -------------------------------------------------------------------------------------------------------
namespace {
std::string tickListText(std::vector<int> const& v, uint64_t total) {
    std::string s;
    for (size_t i = 0; i < v.size(); i++) s += (i ? ", " : "") + std::to_string(v[i]);
    if (total > v.size()) s += ", ...";
    return s;
}
}  // namespace

std::vector<std::string> lostStepLines(SimRun const& S) {
    std::vector<std::string> out;
    if (!S.haveFixInfo) return out;
    auto ull = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    if (S.fixOn && S.ownClock) {
        if (S.redone == 0 && S.clockForced == 0)
            out.push_back(sf("Lost steps (v0.3.3): none. In all %llu ticks the game's update() took its step on the first call: every tick of the silent replay was one real step.", ull(S.steps)));
        else
            out.push_back(sf("Lost steps (v0.3.3): in %llu of %llu ticks the game's update() took NO step on the first call (first at tick %s). The mod called it again (%llu repeated calls), "
                             "so the tick and the physics stayed together. Ticks that no repeat could fix: %llu%s.",
                             ull(S.redone), ull(S.steps), tickListText(S.redoTicks, S.redone).c_str(), ull(S.redoCalls), ull(S.clockForced),
                             S.clockForced > 0 ? sf(" (at tick %s: there the mod moved the clock itself, the physics did not move)", tickListText(S.forcedTicks, S.clockForced).c_str()).c_str() : ""));
    } else if (S.fixOn) {
        out.push_back(sf("Lost-step fix (v0.3.3): not used in this way of stepping: the game does not move the level clock itself, so a step that was not taken cannot be seen from the clock. "
                         "The mod moved the clock in %llu of %llu ticks.", ull(S.clockForced), ull(S.steps)));
    } else {
        out.push_back(sf("Lost-step fix (v0.3.3): OFF in the settings (the v0.3.2 behaviour: when the game does not move the clock the mod does, and the step that was not taken is NOT made up). "
                         "The game did not move the clock in %llu of %llu ticks%s.", ull(S.clockForced), ull(S.steps),
                         S.clockForced > 0 ? sf(" (first at tick %s)", tickListText(S.forcedTicks, S.clockForced).c_str()).c_str() : ""));
    }
    if (S.startStalls > 0 || S.xStalls > 0 || S.xJumps > 0) {
        std::string m = "Player x (diagnostics):";
        if (S.startStalls > 0) m += sf(" it did not move in the first %llu tick(s);", ull(S.startStalls));
        if (S.xStalls > 0) m += sf(" %llu tick(s) in which it moved less than half of the step before (first at tick %s);", ull(S.xStalls), tickListText(S.stallTicks, S.xStalls).c_str());
        if (S.xJumps > 0) m += sf(" %llu tick(s) in which it moved more than one and a half steps;", ull(S.xJumps));
        m.back() = '.';
        out.push_back(m);
    }
    bool anything = S.redone > 0 || S.clockForced > 0 || S.xStalls > 0 || S.startStalls > 0;
    if (anything && !S.sliceTicks.empty())
        out.push_back("The silent replay ran in time slices (one per frame); the first ones ended at ticks " + tickListText(S.sliceTicks, S.sliceTicks.size()) +
                      ". If the lost steps above line up with these, the slicing is the cause.");
    return out;
}

// ---- the report ----------------------------------------------------------------------------------------------------------------------------------
TraceReport buildTraceReport(TraceInput const& in) {
    TraceReport R;
    SimRun const& S = in.sim;
    auto both = [&](std::string const& s) { R.result.push_back(s); R.log.push_back(s); };   // result screen + log
    auto all = [&](std::string const& s) { R.popup.push_back(s); R.result.push_back(s); R.log.push_back(s); };

    // ---- what the two sides did ------------------------------------------------------------------------------------------------------------
    std::string simEnd = S.died ? sf("died during tick %d", S.deathTick) : (S.endTick >= 0 ? sf("reached the end of the level at tick %d", S.endTick) : std::string("ended without dying and without reaching the end"));
    std::string simLine = sf("Silent replay: %zu ticks (0..%d), %s%s", S.samples.size(), int(S.samples.size()) - 1, simEnd.c_str(),
                             S.died && !S.killer.empty() ? (" - " + S.killer).c_str() : "");
    std::vector<std::string> fixLines;   // v0.3.3: the steps the game did not take in the silent replay (shown in every path of the report)
    for (auto const& l : lostStepLines(S)) for (auto const& w : wrapLines(l, 120)) fixLines.push_back(w);
    bool haveReal = in.real && in.unavailable.empty() && in.real->any();
    TraceStats st;
    TickSeries series;
    if (haveReal) { st = traceStats(*in.real); series = tickSeries(*in.real); }
    R.stats = st;

    R.log.push_back(sf("===== silent replay vs real playback (GDFWR %s) =====", in.modVersion.c_str()));
    R.log.push_back(sf("level: %s [%lld], %d inputs in the macro, two-player %s; tick t = the state at the START of tick t, before its inputs are applied (both sides)",
                       in.file.levelName.c_str(), static_cast<long long>(in.file.levelId), in.file.inputs, in.file.twoPlayer ? "yes" : "no"));
    R.log.push_back(simLine);
    if (haveReal) {
        R.log.push_back(sf("Real playback: %zu calls, ticks %d..%d, ended: %s%s", st.calls, st.firstTick, st.lastTick, traceEndText(in.real->end),
                           in.real->truncated ? " (trace cut: the playback was longer than the trace limit)" : ""));
    }

    // ---- no comparison -------------------------------------------------------------------------------------------------------------------------
    std::string settings1, settings2, settings3, settings4;   // filled below, used by every path
    auto stepModeText = [&] { return (S.stepMode.empty() ? std::string("?") : S.stepMode) + (S.stepKick ? " + start kick" : ""); };
    auto fpsReal = [&] { return haveReal && st.frames > 0 ? sf("real playback avg %.1f, min %.1f", st.fpsAvg, st.fpsMin) : std::string("real playback: no data"); };
    auto tpsReal = [&] { return haveReal && st.tps > 0 ? sf("real playback %.1f", st.tps) : std::string("real playback: no data"); };
    std::string recFps = in.file.fpsAvg > 0 ? sf("; the recording was made at avg %.1f, min %.1f FPS", double(in.file.fpsAvg), double(in.file.fpsMin)) : std::string();
    std::string cbsFile = in.file.clickResolution > 1 ? sf("the file says clicks are exact to %d ticks only (COARSE_INPUT)", in.file.clickResolution) : std::string("the file says clicks are exact to 1 tick");
    if (in.file.cbf) cbsFile += ", recorded with click-between-steps";
    settings1 = "Step mode of the silent replay: " + stepModeText() + (S.stepProbe.empty() ? std::string() : " (start-up check: " + S.stepProbe + ")");
    settings2 = "FPS: " + fpsReal() + recFps;
    settings3 = sf("TPS: %s; silent replay 240 (every step is 1/240 s); the file says %d", tpsReal().c_str(), in.file.tps);
    settings4 = std::string("Click between steps (setting \"Clicks are exact to 1 tick\"): ") + (in.clickBetweenSteps ? "ON" : "OFF") + "; " + cbsFile;
    std::string settingsShort = "Step mode: " + stepModeText() + "   FPS (" + fpsReal() + ")   TPS (" + tpsReal() + ")   click-between-steps: " + (in.clickBetweenSteps ? "ON" : "OFF") +
                                (in.file.clickResolution > 1 ? sf(" (file: clicks exact to %d ticks)", in.file.clickResolution) : std::string());

    if (!haveReal) {
        std::string why = !in.unavailable.empty() ? in.unavailable : "No real playback was recorded for this macro in this session.";
        R.headline = "no comparison: " + why;
        std::string head = "REAL PLAYBACK vs SILENT REPLAY: no comparison. " + why;
        for (auto const& l : wrapLines(head, 120)) all(l);
        all("To measure it: press Replay in the GDFWR panel, let the macro play (to the end of the level, or at least past the jump that fails), then press Analyze.");
        for (auto const& l : fixLines) all(l);
        for (auto const* s : {&settings1, &settings3, &settings4}) both(*s);
        R.popup.push_back(settingsShort);
        return R;
    }

    for (auto const& l : describeRealTrace(*in.real)) R.log.push_back(l);

    // ---- the comparison ---------------------------------------------------------------------------------------------------------------------
    R.cmp = compareSamples(S.samples, series, in.eps, S.died ? S.deathTick : -1, S.hasDeathSample ? &S.deathSample : nullptr);
    TraceCompare const& C = R.cmp;
    if (!C.ok) {
        R.headline = "no comparison: " + C.why;
        for (auto const& l : wrapLines("REAL PLAYBACK vs SILENT REPLAY: no comparison - " + C.why + ".", 120)) all(l);
        both(simLine);
        for (auto const& l : fixLines) all(l);
        both(settings1);
        R.popup.push_back(settingsShort);
        return R;
    }
    R.compared = true;
    bool twoP = in.file.twoPlayer || C.simAt.x2 != 0 || C.realAt.x2 != 0 || C.simAt.y2 != 0 || C.realAt.y2 != 0;

    std::vector<std::string> head;   // the short block (popup + result + log)
    head.push_back(sf("REAL PLAYBACK vs SILENT REPLAY (same macro, both from the level start, tick = start of the tick before its inputs; values differ when |a - b| > %g)", double(C.eps)));
    head.push_back(sf("compared %d ticks (0..%d) of the silent replay (%d ticks); the real playback ran to tick %d%s", C.compared, std::min(C.simTicks, C.realTicks) - 1,
                      C.simTicks, st.lastTick, C.missingReal ? sf("; %d silent tick(s) have no real data", C.missingReal).c_str() : ""));
    if (in.real->end == TraceEnd::Died) {   // v0.4.3: the playback ended where the player died (or the level was restarted); say what the silent replay did there
        head.push_back(sf("The REAL playback ended with a death (or a restart of the level) at tick %d", st.lastTick) + (in.real->killer.empty() ? std::string(".") : ": " + in.real->killer));
        if (C.simBeyondReal > 0)
            head.push_back(sf("The silent replay went on for %d more tick(s) after that (%s): it did NOT die where the real game did.", C.simBeyondReal,
                              S.died ? sf("it died during tick %d", S.deathTick).c_str() : (S.endTick >= 0 ? sf("it reached the end of the level at tick %d", S.endTick).c_str() : "it did not reach the end")));
    }
    if (C.firstOver >= 0) {
        R.headline = sf("first difference at tick %d", C.firstOver);
        head.push_back(sf("FIRST TICK WHERE THEY DIFFER: tick %d%s", C.firstOver,
                          C.firstAny >= 0 && C.firstAny < C.firstOver ? sf("   (a difference of any size, below the limit, starts at tick %d)", C.firstAny).c_str() : ""));
        for (int p = 0; p < (twoP ? 2 : 1); p++) {
            head.push_back(sf("  silent replay%s: %s", twoP ? (p ? " P2" : " P1") : "", sampleText(C.simAt, p).c_str()));
            head.push_back(sf("  real playback%s: %s", twoP ? (p ? " P2" : " P1") : "", sampleText(C.realAt, p).c_str()));
            float dx = (p ? C.simAt.x2 - C.realAt.x2 : C.simAt.x1 - C.realAt.x1), dy = (p ? C.simAt.y2 - C.realAt.y2 : C.simAt.y1 - C.realAt.y1),
                  dv = (p ? C.simAt.vy2 - C.realAt.vy2 : C.simAt.vy1 - C.realAt.vy1);
            head.push_back(sf("  difference (silent - real): dx %+.4f  dy %+.4f  dyVel %+.4f", double(dx), double(dy), double(dv)));
        }
        head.push_back(sf("  %d of the %d compared ticks differ by more than the limit", C.overCount, C.compared));
    } else {
        R.headline = "identical at every compared tick";
        head.push_back(sf("NO DIFFERENCE: the two traces are equal (within %g) at all %d compared ticks%s.", double(C.eps), C.compared,
                          C.firstAny >= 0 ? sf(" (not bit-identical from tick %d on, below the limit)", C.firstAny).c_str() : " (bit-identical)"));
    }
    if (C.deathKnown) {
        head.push_back(sf("The silent replay DIED during tick %d%s.", C.deathTick,
                          C.realContinued ? sf("; the real playback went on (it has tick %d)", C.deathTick + 1).c_str() : "; the real playback has no later tick"));
        if (C.deathRealHave) {
            head.push_back("  silent replay right after the dying step: " + sampleText(C.deathSim, 0));
            head.push_back("  real playback at the start of tick " + std::to_string(C.deathTick + 1) + ":   " + sampleText(C.deathReal, 0) +
                           (C.deathEqual ? "   -> EQUAL: the movement of that step is the same, only the decision to die differs" : "   -> DIFFERENT: the movement of that step already differs"));
        }
        if (C.verdict == TraceVerdict::Identical && C.realContinued)
            head.push_back("The states at the start of every tick are equal, so the difference is INSIDE the step (what is hit, or when an input counts), not a different clock.");
    }
    // the shift test, on the whole state and on the vertical movement only
    std::vector<std::string> shiftLines;
    auto shiftLine = [&](ShiftStat const& sh, int firstOver) {
        std::string line = sf("  k=%+d: %d of %d ticks equal", sh.k, sh.matched, sh.compared);
        line += sh.firstMismatch >= 0 ? sf(", first unequal tick %d", sh.firstMismatch) : std::string(", none unequal");
        if (sh.runLen > 0) line += sf(", longest equal run %d ticks (%d..%d)", sh.runLen, sh.runStart, sh.runStart + sh.runLen - 1);
        if (firstOver >= 0) line += sf("; from tick %d on: %d of %d", firstOver, sh.tailMatched, sh.tailCompared);
        return line;
    };
    shiftLines.push_back(sf("Shift test: silent[t] against real[t + k], k = -%d..+%d (k > 0: the silent replay is AHEAD of the real game, k < 0: BEHIND)", kTraceMaxShift, kTraceMaxShift));
    for (auto const& sh : C.shifts) shiftLines.push_back(shiftLine(sh, C.firstOver));
    shiftLines.push_back(sf("Vertical-only shift test (y and yVel; x ignored), the same k: silent[t] against real[t + k] (k > 0: the silent replay's vertical movement comes EARLIER than the real one)"));
    for (auto const& sh : C.vshifts) shiftLines.push_back(shiftLine(sh, C.vFirstOver));
    std::string verdict;
    switch (C.verdict) {
        case TraceVerdict::Identical:
            verdict = "RESULT: no shift and no difference at the start of any tick.";
            break;
        case TraceVerdict::ShiftedWhole:
            verdict = sf("RESULT: the silent replay equals the real trace SHIFTED by k=%+d (silent[t] == real[t%+d]) over the whole run: it is %d tick(s) %s the real game. "
                         "A constant shift like this points at a clock or start offset (suspected, not proven).",
                         C.verdictK, C.verdictK, std::abs(C.verdictK), C.verdictK > 0 ? "AHEAD of" : "BEHIND");
            break;
        case TraceVerdict::ShiftedFromFirstDiff:
            verdict = sf("RESULT: equal until tick %d; from tick %d on the silent replay equals the real trace SHIFTED by k=%+d (it is %d tick(s) %s the real game): "
                         "it lost or gained a tick there (suspected cause: a step that one side takes and the other does not).",
                         C.firstOver - 1, C.firstOver, C.verdictK, std::abs(C.verdictK), C.verdictK > 0 ? "AHEAD of" : "BEHIND");
            break;
        case TraceVerdict::TooShortToTell:
            verdict = sf("RESULT: they differ from tick %d, but only %d tick(s) follow it (the silent replay ended there): too few to tell a shifted clock from different physics.",
                         C.firstOver, C.shifts[size_t(kTraceMaxShift)].tailCompared);
            break;
        case TraceVerdict::NotAShift:
            if (C.overCount <= kTraceBlipMax) {
                verdict = sf("RESULT: only %d tick(s) differ (the first is tick %d); before and after them the two runs are equal again. That is a one-off difference, not a shifted clock.",
                             C.overCount, C.firstOver);
                break;
            }
            verdict = sf("RESULT: NOT a tick shift: no k in -%d..+%d makes the whole state (x, y, yVel) equal after tick %d (the best over the whole run is k=%+d with %d of %d ticks equal).",
                         kTraceMaxShift, kTraceMaxShift, C.firstOver, C.bestK, C.shifts[size_t(C.bestK + kTraceMaxShift)].matched, C.shifts[size_t(C.bestK + kTraceMaxShift)].compared);
            verdict += "\n" + verticalVerdictText(C);
            break;
        case TraceVerdict::NoData:
            verdict = "RESULT: nothing to compare.";
            break;
    }

    // v0.4.12: the earliest difference of a visible value and of a hidden value (the hidden ones are the cause or a witness of it when they come first)
    const DiagCompare diagC = compareDiagnostics(S.samples, series);
    R.visibleFirst = earliestVisibleDifference(C, diagC);
    const VarCompare varC = compareVariables(S.samples, series);
    std::string earliestLine;
    {
        const std::string early = earliestVariableText(varC);
        if (R.visibleFirst >= 0 || !early.empty()) {
            earliestLine = R.visibleFirst >= 0 ? sf("EARLIEST DIFFERENCE OF A VISIBLE VALUE (position, speed, rotation, hit box, vehicle): tick %d", R.visibleFirst)
                                               : std::string("No visible value differs");
            earliestLine += early.empty() ? std::string(".") : "; EARLIEST DIFFERENCE OF A HIDDEN VALUE (see the log): " + early + ".";
        }
    }

    // popup: short
    for (auto const& l : head) { R.popup.push_back(l); }
    for (auto const& l : wrapLines(verdict, 120)) R.popup.push_back(l);
    for (auto const& l : fixLines) R.popup.push_back(l);
    if (!earliestLine.empty()) for (auto const& l : wrapLines(earliestLine, 120)) R.popup.push_back(l);
    R.popup.push_back(settingsShort);
    R.popup.push_back("The full report is in the Geode log (lines starting with GDFWR-TRACE) and on the result screen; the numbers are in .csv files next to your recordings.");
    // result screen + log: everything but the per-click block
    for (auto const& l : head) { R.result.push_back(l); R.log.push_back(l); }
    for (auto const& l : shiftLines) { R.result.push_back(l); R.log.push_back(l); }
    for (auto const& l : wrapLines(verdict, 120)) { R.result.push_back(l); R.log.push_back(l); }
    for (auto const& l : fixLines) { R.result.push_back(l); R.log.push_back(l); }

    // context table around the first difference (log only)
    if (C.firstOver >= 0) {
        R.log.push_back(sf("context around tick %d (k = 0; P1 x, y, yVel):", C.firstOver));
        for (int t = std::max(0, C.firstOver - 3); t <= C.firstOver + 3 && t < C.simTicks; t++) {
            if (!series.has(t)) { R.log.push_back(sf("  tick %d: silent (%s)   real: no data", t, sampleText(S.samples[size_t(t)], 0, false).c_str())); continue; }
            bool d = sampleDiffers(S.samples[size_t(t)], series.s[size_t(t)], C.eps);
            R.log.push_back(sf("  tick %d: silent (%s)   real (%s)   %s", t, sampleText(S.samples[size_t(t)], 0, false).c_str(), sampleText(series.s[size_t(t)], 0, false).c_str(),
                               d ? (t == C.firstOver ? "DIFFERENT  <-- first" : "DIFFERENT") : "equal"));
        }
    }

    // v0.4.11: values that are not compared (rotation of the sprite, hit box, vehicle): where the two sides differ in them (result screen + log; nothing when the game did not give them)
    for (auto const& l : diagnosticLines(S.samples, series, C.firstOver)) for (auto const& w : wrapLines(l, 120)) { R.result.push_back(w); R.log.push_back(w); }

    // v0.4.12: the first value of ANY kind that becomes different (not the first one that can be seen): the hidden state of the game, the display frames of the real playback
    if (!earliestLine.empty()) for (auto const& w : wrapLines(earliestLine, 120)) { R.result.push_back(w); R.log.push_back(w); }
    for (auto const& l : variableLines(varC, in.chunkNames, 8, 4)) for (auto const& w : wrapLines(l, 120)) R.result.push_back(w);
    for (auto const& l : variableLines(varC, in.chunkNames)) for (auto const& w : wrapLines(l, 120)) R.log.push_back(w);
    for (auto const& l : frameTimeLines(*in.real)) for (auto const& w : wrapLines(l, 120)) { R.result.push_back(w); R.log.push_back(w); }

    // frame structure, both sides (result screen + log)
    std::vector<std::string> structure;
    structure.push_back(sf("Frame structure, REAL playback: %zu calls in %zu display frames; steps per frame: %s; half-tick calls %zu, last-tick calls %zu; calls on a fractional clock %zu; "
                           "skipped ticks %d; calls on an already seen tick %d",
                           st.calls, st.frames, stepsPerFrameText(st.stepsPerFrame).c_str(), st.halfCalls, st.lastCalls, st.fractional, st.skippedTicks, st.repeatedCalls));
    structure.push_back(sf("  the game's own processCommands moved the level clock by 1 tick in %zu of %zu calls (0.5 tick: %zu, not at all: %zu, other: %zu); dt of the calls %.8f..%.8f; time warp %.3f..%.3f",
                           st.clockInside1, st.calls, st.clockInsideHalf, st.clockInsideNone, st.clockInsideOther, double(st.dtMin), double(st.dtMax), double(st.twMin), double(st.twMax)));
    std::string simFs = S.stepMode == "Update" ? "Frame structure, SILENT replay: GJBaseGameLayer::update(1/240) once per tick" : "Frame structure, SILENT replay: processCommands(1/240, half-tick false, last-tick true) once per tick";
    structure.push_back(sf("%s: %llu steps; the hook saw %llu processCommands calls (half-tick %llu, last-tick %llu; dt %.8f..%.8f); the level clock was moved by the game itself in %llu of %llu "
                           "steps and by the mod in %llu (the game's own move: %.3f..%.3f ticks)",
                           simFs.c_str(), static_cast<unsigned long long>(S.steps), static_cast<unsigned long long>(S.calls), static_cast<unsigned long long>(S.halfCalls),
                           static_cast<unsigned long long>(S.lastCalls), double(S.dtMin), double(S.dtMax), static_cast<unsigned long long>(S.steps - std::min(S.steps, S.clockForced)),
                           static_cast<unsigned long long>(S.steps), static_cast<unsigned long long>(S.clockForced), S.clockAdvMin, S.clockAdvMax));
    for (auto const& l : structure) for (auto const& w : wrapLines(l, 120)) { R.result.push_back(w); R.log.push_back(w); }
    for (auto const* s : {&settings1, &settings2, &settings3, &settings4}) for (auto const& w : wrapLines(*s, 120)) { R.result.push_back(w); R.log.push_back(w); }

    // ---- the clicks nearest the death (log only) --------------------------------------------------------------------------------------------
    int ref = S.died ? S.deathTick : C.firstOver;
    if (ref >= 0 && in.macro) {
        auto clicks = nearestClickFacts(*in.macro, S.samples, series, *in.real, ref, kTraceNearClicks, in.eps);
        R.log.push_back(sf("clicks nearest tick %d (%s): the same facts around each edge (window edge-%d .. edge+%d, k = 0 unless said)", ref, S.died ? "the death of the silent replay" : "the first difference",
                           kTraceEdgeBefore, kTraceEdgeAfter));
        for (auto const* s : {&settings1, &settings2, &settings3, &settings4}) R.log.push_back("  " + *s);
        for (auto const& c : clicks) {
            std::string where = c.distance == 0 ? "the player was holding it at that tick" : (ref < c.pressTick ? sf("%d tick(s) before the press", c.distance) : sf("%d tick(s) after the release", c.distance));
            R.log.push_back(sf("  click #%d (P%d): press %d, %s - %s", c.number, c.player + 1, c.pressTick, c.hasRelease ? sf("release %d", c.releaseTick).c_str() : "no release", where.c_str()));
            for (EdgeFacts const* e : {&c.press, c.hasRelease ? &c.release : nullptr}) {
                if (!e) continue;
                std::string applied = e->realApplied ? sf("real playback applied it in the call at tick %d (%s call)%s", e->realTick, flagLetters(e->realFlags).c_str(),
                                                          e->realTick != e->tick ? sf("  <-- NOT the macro tick (%+d)", e->realTick - e->tick).c_str() : "")
                                                     : std::string("real playback: not applied in the trace");
                R.log.push_back(sf("    %s %d: %s; silent replay applies it at tick %d", e->press ? "press" : "release", e->tick, applied.c_str(), e->tick));
                R.log.push_back("      real calls around it (tick(flags frame +inputs)): " + e->callsAround);
                auto const& lc = e->local;
                if (lc.hi < lc.lo) {   // the silent replay ended (it died) before this edge: there is no silent state to compare
                    R.log.push_back(sf("      the silent replay ended at tick %d, before this tick: nothing to compare here", lc.hi));
                    continue;
                }
                std::string diff;
                if (lc.compared == 0) diff = "no real data in the window";
                else if (lc.firstOver < 0) diff = sf("equal at all %d compared ticks", lc.compared);
                else diff = sf("first difference at tick %d: silent (%s) real (%s)", lc.firstOver, sampleText(lc.simAt, 0, false).c_str(), sampleText(lc.realAt, 0, false).c_str());
                R.log.push_back(sf("      ticks %d..%d: %s; best shift in this window k=%+d (%d of %d ticks equal; k=0: %d)", lc.lo, lc.hi, diff.c_str(), lc.bestK, lc.bestMatched,
                                   lc.hi - lc.lo + 1, lc.matchedPerShift.empty() ? 0 : lc.matchedPerShift[size_t(kTraceMaxShift)]));
                R.log.push_back(sf("      vertical only (y, yVel; x ignored): best shift in this window k=%+d (%d of %d ticks equal; k=0: %d)", lc.vBestK, lc.vBestMatched,
                                   lc.hi - lc.lo + 1, lc.vMatchedPerShift.empty() ? 0 : lc.vMatchedPerShift[size_t(kTraceMaxShift)]));
            }
        }
    }
    R.callsCsv = callsCsvOf(*in.real);
    R.compareCsv = compareCsvOf(S.samples, series, *in.real, in.eps);
    R.variablesCsv = variablesCsvOf(S.samples, series, varC);
    R.framesCsv = framesCsvOf(*in.real);
    return R;
}

}  // namespace gdfwr
