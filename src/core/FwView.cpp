#include "FwView.hpp"

#include <algorithm>

namespace gdfwr {

std::vector<fw::InputEvent> inputsFromActions(const std::vector<Action>& a) {
    std::vector<fw::InputEvent> v;
    v.reserve(a.size());
    for (const auto& x : a) v.push_back(fw::InputEvent{x.tick, x.player, x.press ? fw::Edge::Press : fw::Edge::Release, x.seq});
    return v;
}

namespace {

StopReason stopOf(fw::Limit l) {
    switch (l) {
        case fw::Limit::None: return StopReason::Death;
        case fw::Limit::RangeCap: return StopReason::Cap;
        default: return StopReason::Clamp;       // a neighbouring input, the start or the end of the level
    }
}

// The headline window (RAW, counted from the action time) of one record.
void fillWindow(WindowResult& w, const fw::WindowRecord& rec, bool isRelease) {
    w = WindowResult{};
    w.fwStatus = uint8_t(rec.status);
    w.pieces = rec.effective.pieceCount();
    w.effTicks = rec.effectiveTicks();
    if (rec.status == fw::Status::Unknown || rec.status == fw::Status::Unstable || rec.status == fw::Status::Dead) return;   // no number: the click carries the flag
    if (!rec.rawResolved()) return;
    const auto pr = rec.primaryRaw();
    if (!pr) return;
    w.analysed = true;
    w.early = -pr->lo;
    w.late = pr->hi;
    w.edgeEarlyLo = w.early; w.edgeEarlyHi = w.early + 1;
    w.edgeLateLo = w.late; w.edgeLateHi = w.late + 1;
    // Is the edge of the raw window an edge that was FOUND (a tested offset beyond it fails or acts later), or a limit of the search?
    // A found edge that is a death far later in the level (fw::kLaterLimitTicks after the last moved click acts) was not caused by this click: the window is
    // then "at least" that wide on that side (Cap, shown as N+), not an edge of the click.
    auto tested = [&](int tau) { return std::any_of(rec.samples.begin(), rec.samples.end(), [&](const fw::SampleRec& s) { return s.tau == tau; }); };
    const int tauEarly = pr->lo - 1 + rec.rawOrigin, tauLate = pr->hi + 1 + rec.rawOrigin;
    const fw::EdgeBlocker blockEarly = rec.blockerAt(tauEarly), blockLate = rec.blockerAt(tauLate);
    w.stopEarly = tested(tauEarly) ? (blockEarly.later ? StopReason::Cap : StopReason::Death)
                                   : stopOf(rec.limitEarly == fw::Limit::None ? fw::Limit::RangeCap : rec.limitEarly);
    w.stopLate = tested(tauLate) ? (blockLate.later ? StopReason::Cap : StopReason::Death)
                                 : stopOf(rec.limitLate == fw::Limit::None ? fw::Limit::RangeCap : rec.limitLate);
    w.extended = rec.rangeLo < -kOffsetCap || rec.rangeHi > kOffsetCap;
    // the pass map of the EFFECTIVE window around the recorded edge (what was tested, tick by tick)
    auto cell = [&](int tau) -> char {
        if (rec.effective.contains(tau)) return 'P';
        for (const auto& s : rec.samples) if (s.tau == tau) return s.verdict == fw::Verdict::Invalid ? '?' : 'X';
        return '-';   // never tested: a neighbour or the search limit was in the way
    };
    w.mapEarly.assign(size_t(kOffsetCap), '-');   // size the maps BEFORE indexing them
    w.mapLate.assign(size_t(kOffsetCap), '-');
    for (int i = 0; i < kOffsetCap; i++) { w.mapEarly[size_t(i)] = cell(-kOffsetCap + i); w.mapLate[size_t(i)] = cell(1 + i); }
    w.fullScan = rec.effective.pieceCount() > 1;       // a window with gaps shows its map
    w.holes = std::max(0, rec.effective.pieceCount() - 1);
    // a release that nothing it can do changes (both sides run into a limit) is not a window to count
    w.releaseInsensitive = isRelease && rec.status == fw::Status::AtLeast && rec.limitEarly != fw::Limit::None && rec.limitLate != fw::Limit::None;
}

}  // namespace

AnalysisData makeLegacyView(const fw::ResultStore& r, const std::vector<Action>& actions, const ViewOptions& opt) {
    AnalysisData d;
    d.specVersion = std::string(kAnalysisSpec);
    d.modVersion = opt.modVersion.empty() ? r.header.modVersion : opt.modVersion;
    d.cap = kOffsetCap;
    d.fullScanTop = 0;
    d.epsilon = 0;
    d.tps = r.header.tps;
    d.reach = std::max(kOffsetCap, r.header.options.extendMax);
    d.wholeClick = false;
    d.subTickMode = false;
    d.macroHash = opt.macroHash;
    d.stale = false;
    d.incomplete = !r.complete;

    std::vector<const fw::WindowRecord*> byInput(actions.size(), nullptr);
    for (const auto& rec : r.records) if (rec.input < actions.size()) byInput[rec.input] = &rec;

    std::vector<std::vector<int>> stream(2);
    for (size_t i = 0; i < actions.size(); i++) stream[actions[i].player & 1].push_back(int(i));
    for (int p = 0; p < 2; p++) {
        const auto& s = stream[size_t(p)];
        if (s.empty() || !actions[size_t(s[0])].press) continue;
        for (size_t k = 0; k < s.size(); k += 2) {
            ClickResult c;
            c.index = uint32_t(k / 2);
            c.player = uint8_t(p);
            const int pressIdx = s[k];
            int relIdx = k + 1 < s.size() ? s[k + 1] : -1;
            if (relIdx >= 0 && k + 2 == s.size() && actions[size_t(relIdx)].synthetic) relIdx = -1;   // "the run ends while holding"
            c.press = actions[size_t(pressIdx)].tick;
            c.release = relIdx >= 0 ? actions[size_t(relIdx)].tick : -1;
            const fw::WindowRecord* rin = byInput[size_t(pressIdx)];
            const fw::WindowRecord* rout = relIdx >= 0 ? byInput[size_t(relIdx)] : nullptr;
            // the tap rule: in a tap mode the press was measured alone and the release was not measured at all (the result lists it as a tap input)
            auto tapAt = [&](int idx) { return idx >= 0 && size_t(idx) < r.inputs.size() && r.isTap(r.inputs[size_t(idx)].seq); };
            const bool pressTap = tapAt(pressIdx), relTap = tapAt(relIdx) && !rout;
            if (rin) fillWindow(c.in, *rin, false);
            if (rout) fillWindow(c.out, *rout, true);
            if (relIdx < 0) { c.out.analysed = true; c.out.na = true; }     // undefined: the run ends while holding
            else if (relTap) { c.out.analysed = true; c.out.releaseInsensitive = true; c.out.notMeasured = true; }   // not measured: no ring, no count, no number

            uint32_t f = opt.globalFlags;
            auto status = [](const fw::WindowRecord* x) { return x ? int(x->status) : -1; };
            if (!rin) f |= ClickFlag::NotAnalysed;
            else if (rin->status == fw::Status::Unknown) f |= ClickFlag::NotAnalysed;
            if (rin && rin->status == fw::Status::Dead) f |= ClickFlag::Dead;
            if (status(rin) == int(fw::Status::Unstable) || status(rout) == int(fw::Status::Unstable)) f |= ClickFlag::Unstable;
            if (rin && (rin->status == fw::Status::Exact || rin->status == fw::Status::AtLeast) && !rin->rawResolved()) f |= ClickFlag::RawUnresolved;
            if (rout && rout->status == fw::Status::Unknown && !(f & ClickFlag::NotAnalysed)) f |= ClickFlag::NotAnalysed;
            if (c.in.clamped() || c.out.clamped()) f |= ClickFlag::Clamp;
            // "frame perfect": a window of one tick whose two ends were both FOUND by a failure (a window that ends at a death far later in the level is not one:
            // its stop reason is Cap, so it is never frame perfect; the flag says why)
            auto fp = [](const WindowResult& w) { return w.analysed && !w.na && w.early == 0 && w.late == 0 && w.stopEarly == StopReason::Death && w.stopLate == StopReason::Death; };
            if (fp(c.in) || fp(c.out)) f |= ClickFlag::FramePerfect;
            auto laterEnd = [](const fw::WindowRecord* x) {
                if (!x || x->status == fw::Status::Unknown || x->status == fw::Status::Unstable || x->status == fw::Status::Dead || !x->rawResolved()) return false;
                return x->headlineBlockerEarly().later || x->headlineBlockerLate().later;
            };
            if (laterEnd(rin) || laterEnd(rout)) f |= ClickFlag::LaterLimit;
            if (c.out.releaseInsensitive && !relTap) f |= ClickFlag::ReleaseInsensitive;
            if (pressTap) f |= ClickFlag::TapMode;
            if ((rin && rin->desyncTicks()) || (rout && rout->desyncTicks())) f |= ClickFlag::Desync;
            if (opt.randomAfter && opt.randomAfter(c.press, p)) f |= ClickFlag::Random;
            c.flags = f;
            d.clicks.push_back(std::move(c));
        }
    }
    d.counters = countWindows(d);
    computeSummary(d);
    for (const auto& n : r.notes) d.warnings.push_back({"FW_NOTE", n});
    if (!r.complete && !r.abortCode.empty()) d.warnings.push_back({r.abortCode, r.abortMessage});
    return d;
}

std::vector<std::string> explainLines(const fw::ResultStore* r) {
    std::vector<std::string> out;
    out.push_back("Every window was measured by running the game itself with the click moved (240 TPS physics, 1 tick = 4.17 ms). The headline number is the RAW window: how many "
                  "ticks the click can sit at and still pass, counting only presses that act at once. 'eff' is the EFFECTIVE window, which also counts early presses that wait in the "
                  "input buffer. A '+' means the number is a lower bound: the search ran into a limit (a neighbouring click, the start or end of the level, or the search range), or the "
                  "window only ends at a death far later in the level (flag LATER-LIMIT: the click itself did not end it). 'gaps' means the passing ticks are not one block.");
    if (!r) return out;
    switch (r->header.options.windowModel) {
        case int(fw::WindowModel::Linked):
            out.push_back("RULE: LINKED. To measure a click, that click AND the next click of the same player (the release of a press, or the next press after a release) are moved by the "
                          "same number of ticks, so the time between them stays the same and the later clicks are not disturbed. In a mode where the position adds up over time (wave, "
                          "ship) the window is then what the click itself allows. The last click of a player, and a press that waits in the input buffer, are moved alone. A click "
                          "that is close to the next one cannot move far, so its window is short (and marked '+' where the neighbour stopped it). The setting 'Which clicks move' "
                          "switches to the strict rule of version 0.4.0.");
            break;
        case int(fw::WindowModel::Strict):
            out.push_back("RULE: STRICT (the rule of version 0.4.0). Only the one click moves; every other click stays at the tick it was recorded at. In a wave or a ship, where the "
                          "position adds up over time, a click that is a little late leaves the player off the recorded line until the end of the level, so the window can be set by the "
                          "tightest place far later in the level and read much smaller than the room of the click itself. Such an end is marked LATER-LIMIT and counted as N+. The "
                          "setting 'Which clicks move' switches to the linked rule, which measures what each click allows.");
            break;
        default: break;
    }
    if (r->header.options.waveRule && r->header.options.windowModel == int(fw::WindowModel::Linked))
        out.push_back("WAVE RULE: the wave's height is the sum of its clicks, and a turn off FLAT ground (the first press of a level, a press that leaves a floor or ceiling) changes the "
                      "height only half as much as a turn between two slopes. The partner of such a press is therefore moved by half the offset (both roundings are tried, then the "
                      "equal move), which keeps the wave on its recorded path; the window is what the click itself allows, whichever tick the macro was recorded at. Clicks between "
                      "two slopes move together by the same number of ticks, as above. The setting 'Wave: keep the height when a click moves' turns this off.");
    if (r->header.options.waveRule && r->header.options.waveLocal)
        out.push_back("WAVE, LEFTOVER HALF TICK: an odd offset of such a press cannot keep the height with whole ticks (the partner would have to move half a tick), which leaves the wave one slope "
                      "off for the rest of the level. Such an offset is judged until the NEXT click of the same player has acted (marked 'local' in the exports and listed in the note of the window), "
                      "not to the end of the level, so the window is what the click itself allows and does not shrink to the tightest place far later in the level. Every other offset is a run to "
                      "the end. The setting 'Wave: judge the leftover half tick until the next click' turns this off.");
    if (r->header.options.desyncRule)
        out.push_back("DESYNC TICKS: a moved click can survive while LATER recorded ticks stop working. Such a tick is counted when the run survives this click and the next one (the "
                      "next click where it was recorded, or moved by a few ticks), in every mode. The click is flagged DESYNC and the note of its window lists the ticks. A desync tick "
                      "does not mean that the rest of the recording still works. The setting 'Count desync ticks' turns this off.");
    if (r->header.options.tapRule && !r->tapSeqs.empty())   // asked for and applied to at least one input (a game that cannot report the mode applies it to none)
        out.push_back("TAP RULE: in the cube, UFO, ball, spider and swing modes a click answers one press with one action and the release does nothing, so only the PRESS is measured, "
                      "with the press moving alone (every other click stays where it was recorded), and the release gets no window, no ring and no count. A press cannot pass its own "
                      "release: when it would, the release moves along with it. Clicks in the ship, wave and robot modes keep the rule above. The setting 'Taps: count presses only' "
                      "turns this off.");
    return out;
}

}  // namespace gdfwr
