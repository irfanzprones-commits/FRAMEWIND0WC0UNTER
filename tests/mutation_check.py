#!/usr/bin/env python3
"""Mutation check of the test suites.

Each mutant breaks the code in ONE specific way that corresponds to a flaw of the old engine (docs/ANALYSIS_AUDIT.md), to the linked window rule of version
0.4.1 (see Search.hpp), to the tap rule of version 0.4.2 (a press of a tap mode is measured alone, its release is not measured), to the killer notes of version 0.4.3, to the probe of version 0.4.4
(when does a silent run "reproduce" the real death, which set-up is adopted, what the recorder keeps) or to a safety property the
design relies on. The suite must FAIL for every mutant; a surviving mutant means a behaviour that nothing tests. A mutant that does not compile tests nothing
and is reported as BROKEN, not as killed. The suite named by the last field of a mutant is "analysis" (tests/run_analysis.sh), "view" (tests/run_view.sh) or
"adapter" (tests/fw_adapter.sh, the game adapter against a fake game) or "core" (tests/run_core.sh).

Usage:  python3 tests/mutation_check.py [START:END] [--check] [-jN]
        START:END  run only that slice of the list (all mutants take about 35 minutes with -j2, so a slice can be given)
        --check    only verify that every pattern still occurs exactly once in the source (fast; run it after editing the code)
        -jN        run N mutants in parallel (default 2)
Needs a C++23 compiler. Works on copies, never touches the tree.
"""
import concurrent.futures, os, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = "src/analysis/Search.cpp"
R = "src/analysis/Result.cpp"
IO = "src/analysis/ResultIO.cpp"
EN = "src/analysis/Engine.cpp"
VW = "src/core/FwView.cpp"
RT_H = "src/analysis/Route.hpp"
RT_C = "src/analysis/Route.cpp"
AN = "src/core/Analysis.cpp"
MT = "src/core/Metrics.cpp"
FI = "src/core/FileIO.cpp"
AD = "src/game/FwAdapter.cpp"
JG = "src/analysis/Judge.cpp"
TH = "src/core/Trace.hpp"
TC = "src/core/Trace.cpp"
OG = "src/core/Original.cpp"
PC = "src/core/Probe.cpp"
PG = "src/game/Probe.cpp"
TAPSET = "mode == 0 || mode == 2 || mode == 3 || mode == 6 || mode == 7"

# (name, file, old text (must occur exactly once), new text, test program that has to fail: "analysis" or "view")
MUTANTS = [
    # ---- the flaws of the old engine ----
    ("scan stops a side at its first failure (the old default; misses gaps)", S,
     "                if (scanPos_ < scanQueue_.size()) { pending_ = screenQuery(scanQueue_[scanPos_++]); return pending_; }",
     """                while (scanPos_ < scanQueue_.size()) {
                    const int t = scanQueue_[scanPos_++];
                    bool blocked = false;
                    for (const auto& [k, sm] : samples_) if (k != 0 && ((k < 0) == (t < 0)) && std::abs(k) < std::abs(t) && sm.verdict != Verdict::Pass) blocked = true;
                    if (!blocked) { pending_ = screenQuery(t); return pending_; }
                }""", "analysis"),
    ("a route difference counts as a pass", "src/analysis/Judge.cpp", "    if (!d.equal) {\n        o.verdict = Verdict::Diverged;", "    if (false && !d.equal) {\n        o.verdict = Verdict::Diverged;", "analysis"),
    ("confirmation never demotes a screening pass", S, "            pass_.remove(q.tau);\n            demoted_.insert(q.tau);", "            demoted_.insert(q.tau);", "analysis"),
    ("the baseline compares the first replay with itself (determinism never checked)", "src/analysis/Baseline.cpp", "        if (auto m = firstMismatch(ref_, r))", "        if (auto m = firstMismatch(ref_, ref_))", "analysis"),
    ("raw window = effective window (buffering ignored)", S, "            if (immediate) raw.add(tau - origin);", "            raw.add(tau - origin);", "analysis"),
    ("the dead-click test ignores the state trace", "src/analysis/Dead.cpp", "        if (rep.hashes[t] != base_.hashes[t]) {", "        if (false) {", "analysis"),
    ("repeats are not compared (instability undetected)", S, "        if (!before.sameAs(o)) unstable_ = true;", "        (void)before;", "analysis"),
    ("a rejoin before the last changed input is believed", "src/analysis/Judge.cpp", "if (rep.rejoinStart <= cx.lastChangedTick) {", "if (false) {", "analysis"),
    ("a canary mismatch is ignored", EN, "            if (auto m = firstMismatch(ref, rep)) {", "            if (auto m = firstMismatch(ref, ref)) {", "analysis"),
    ("single-tick windows: the late neighbour is never repeated", S,
     "std::pair<int, int>{p.hi, p.hi + 1}}) {", "std::pair<int, int>{p.lo, p.lo - 1}}) {", "analysis"),
    ("inputs may move before tick 0", S, "    const int loTick = havePrev ? prevTick + 1 : 0;", "    const int loTick = havePrev ? prevTick + 1 : -1000;", "analysis"),
    ("a baseline that dies in a later replay is not a desync", "src/analysis/Baseline.cpp", "            return fail(\"BASELINE_DESYNC\", r.deathTick,", "            return fail(\"BASELINE_DIED\", r.deathTick,", "analysis"),
    ("a real-playback mismatch is not an error", "src/analysis/Baseline.cpp", "    if (oc.kind != OriginalCheck::Kind::None && !oc.ok)", "    if (false)", "analysis"),

    # ---- the reach of a move: neighbours of the SAME player limit it, both models ----
    ("neighbours of ANOTHER player limit a move (late side)", S,
     "for (size_t j = block + 1; j < inputs_.size(); j++) if (inputs_[j].player == inputs_[index_].player) {",
     "for (size_t j = block + 1; j < inputs_.size(); j++) if (true) {", "analysis"),
    ("neighbours of ANOTHER player limit a move (early side)", S,
     "for (size_t j = 0; j < index_; j++) if (inputs_[j].player == inputs_[index_].player) {",
     "for (size_t j = 0; j < index_; j++) if (true) {", "analysis"),
    ("the late neighbour of a linked pair is searched after its first input (the partner itself limits it)", S,
     "for (size_t j = block + 1; j < inputs_.size(); j++) if (inputs_[j].player == inputs_[index_].player) { nextTick = inputs_[j].tick;",
     "for (size_t j = index_ + 1; j < inputs_.size(); j++) if (inputs_[j].player == inputs_[index_].player) { nextTick = inputs_[j].tick;", "analysis"),
    ("the late reach of a linked pair is counted from its first input", S,
     "    const int tauMax = std::max(0, hiTick - inputs_[block].tick);", "    const int tauMax = std::max(0, hiTick - inputs_[index_].tick);", "analysis"),

    # ---- the linked window model ----
    ("linked: the partner is looked for among all players", S, "        if (base[j].player != base[index].player) continue;", "        if (false) continue;", "analysis"),
    ("linked: only one edge moves (the partner stays)", S, "    v[partner].tick += partnerTau;\n", "", "analysis"),
    ("linked: the partner moves one tick too far", S, "    v[partner].tick += partnerTau;", "    v[partner].tick += partnerTau + 1;", "analysis"),
    ("linked: the rejoin check ignores the partner's tick", S,
     "    return std::max(lastChangedTick(base, index, tau), lastChangedTick(base, partner, partnerTau));", "    return lastChangedTick(base, index, tau);", "analysis"),
    ("linked: a synthetic last release is moved along (noPartner ignored)", S,
     "        if (std::find(noPartner.begin(), noPartner.end(), base[j].seq) != noPartner.end()) return kNoInput;", "        if (false) return kNoInput;", "analysis"),
    ("the window model setting is ignored (never linked)", S,
     "    partner_ = opt_.model == WindowModel::Linked ? linkedPartner(inputs_, index_, opt_.noPartner) : kNoInput;", "    partner_ = kNoInput;", "analysis"),
    ("the strict model links as well", S,
     "    partner_ = opt_.model == WindowModel::Linked ? linkedPartner(inputs_, index_, opt_.noPartner) : kNoInput;",
     "    partner_ = linkedPartner(inputs_, index_, opt_.noPartner);", "analysis"),
    ("linked: a press that waits in the buffer is not measured alone", S,
     "    if (partner_ == kNoInput || !isPress_ || !opt_.physics || !removal_.valid) return;", "    if (true) return;", "analysis"),
    ("linked: the comparison run is too short to see when a waiting press acts", S,
     "    rq.physTo = tick_ + std::max(reachLate_, strictReachLate_) + 1;", "    rq.physTo = tick_ + reachLate_ + 1;", "analysis"),
    ("linked: the action time of a press is searched only within the linked reach", S,
     "    const int origin = actionOffset(strictReachLate_, why);", "    const int origin = actionOffset(reachLate_, why);", "analysis"),
    ("linked: a press measured alone keeps the limits of the pair", S,
     "    bufferedOrigin_ = origin;\n    setupLimits();", "    bufferedOrigin_ = origin;", "analysis"),
    ("linked: the note about a press measured alone is not written", S, "    if (bufferedOrigin_ > 0) {", "    if (false) {", "analysis"),
    ("the record does not say that the window is linked", S, "    w.linked = partner_ != kNoInput && !tapPress_;", "    w.linked = false;", "analysis"),
    ("the record does not keep the partner's tick", S, "    w.partnerTick = w.linked ? inputs_[partner_].tick : -1;", "    w.partnerTick = -1;", "analysis"),

    # ---- what ends a window: the blocker of an edge ----
    ("a death far later in the level is never recognised", R, "            b.later = b.ticksAfter > kLaterLimitTicks;", "            b.later = false;", "analysis"),
    ("a death far later is counted from the first moved input, not from the last", R,
     "            const int lastActs = linked && partnerTick >= 0 ? partnerTick + m.partnerShift() : tick + tau;", "            const int lastActs = tick + tau;", "analysis"),
    ("a death exactly at the limit counts as far later (off by one)", R, "b.later = b.ticksAfter > kLaterLimitTicks;", "b.later = b.ticksAfter >= kLaterLimitTicks;", "analysis"),
    ("the early end of the headline window ignores the action time of the press", R,
     "    return blockerAt(p->lo - 1 + (useRaw ? rawOrigin : 0));", "    return blockerAt(p->lo - 1);", "analysis"),
    ("the late end of the headline window ignores the action time of the press", R,
     "    return blockerAt(p->hi + 1 + (useRaw ? rawOrigin : 0));", "    return blockerAt(p->hi + 1);", "analysis"),

    # ---- the result file and the exports ----
    ("the engine does not record which window model it used", EN, "    s.windowModel = int(o.search.model);", "    s.windowModel = 0;", "analysis"),
    ("the skipped inputs are not passed on as inputs without a partner", EN, "    for (uint32_t q : opt_.skipSeqs)", "    for (uint32_t q : std::set<uint32_t>{})", "analysis"),
    ("a result file of format 1 is read as linked", IO, "    o.windowModel = format >= 2 ? r.i32() : int(WindowModel::Strict);", "    o.windowModel = format >= 2 ? r.i32() : int(WindowModel::Linked);", "analysis"),
    ("the partner's tick is written as -1", IO, "if (format >= 2) { w.u8(r.linked); w.i32(r.partnerTick); }", "if (format >= 2) { w.u8(r.linked); w.i32(-1); }", "analysis"),
    ("an impossible partner is accepted when reading", IO, "if (w.partnerTick < -1 || w.linked != (w.partnerTick >= 0)) return bad(", "if (false) return bad(", "analysis"),
    ("an impossible window model is accepted when reading", IO,
     "if (h.options.windowModel != int(WindowModel::Strict) && h.options.windowModel != int(WindowModel::Linked)) return bad(", "if (false) return bad(", "analysis"),
    ("serializeResult always writes the newest layout", IO, "    if (format < 1 || format > kResultFormat) format = kResultFormat;", "    format = kResultFormat;", "analysis"),
    ("CSV: an untested end has too few columns", IO, '    if (!b.tested) return ",,,";', '    if (!b.tested) return ",,";', "analysis"),
    ("CSV: the linked column is always 0", IO, '(w.linked ? "1" : "0") + "," + std::to_string(w.partnerTick)', 'std::string("0") + "," + std::to_string(w.partnerTick)', "analysis"),
    ("CSV: the far-later column is always 0", IO, '((be.later || bl.later) ? "1" : "0")', '"0"', "analysis"),
    ("JSON: the far-later flag is always false", IO, '(b.later ? "true" : "false")', '"false"', "analysis"),

    # ---- the legacy view (tests/test_view.cpp) ----
    ("view: a far-later early end is shown as a found edge", VW, "(blockEarly.later ? StopReason::Cap : StopReason::Death)", "StopReason::Death", "view"),
    ("view: a far-later late end is shown as a found edge", VW, "(blockLate.later ? StopReason::Cap : StopReason::Death)", "StopReason::Death", "view"),
    ("view: the LATER-LIMIT flag is never set", VW, "            if (laterEnd(rin) || laterEnd(rout)) f |= ClickFlag::LaterLimit;",
     "            if (false && (laterEnd(rin) || laterEnd(rout))) f |= ClickFlag::LaterLimit;", "view"),
    ("view: frame perfect ignores how the ends were found", VW,
     "w.early == 0 && w.late == 0 && w.stopEarly == StopReason::Death && w.stopLate == StopReason::Death;", "w.early == 0 && w.late == 0;", "view"),
    ("view: the stop reason of a waiting press is taken at the wrong tick", VW,
     "const int tauEarly = pr->lo - 1 + rec.rawOrigin, tauLate = pr->hi + 1 + rec.rawOrigin;", "const int tauEarly = pr->lo - 1, tauLate = pr->hi + 1;", "view"),
    # ---- the tap rule (version 0.4.2): in a tap mode only the press is measured, alone; the release is not measured ----
    ("tap modes: the cube is not one", RT_H, "return " + TAPSET + "; }", "return mode == 2 || mode == 3 || mode == 6 || mode == 7; }", "analysis"),
    ("tap modes: the ufo is not one", RT_H, "return " + TAPSET + "; }", "return mode == 0 || mode == 3 || mode == 6 || mode == 7; }", "analysis"),
    ("tap modes: the ball is not one", RT_H, "return " + TAPSET + "; }", "return mode == 0 || mode == 2 || mode == 6 || mode == 7; }", "analysis"),
    ("tap modes: the spider is not one", RT_H, "return " + TAPSET + "; }", "return mode == 0 || mode == 2 || mode == 3 || mode == 7; }", "analysis"),
    ("tap modes: the swing is not one", RT_H, "return " + TAPSET + "; }", "return mode == 0 || mode == 2 || mode == 3 || mode == 6; }", "analysis"),
    ("tap modes: the ship is one", RT_H, "return " + TAPSET + "; }", "return " + TAPSET + " || mode == 1; }", "analysis"),
    ("tap modes: the wave is one", RT_H, "return " + TAPSET + "; }", "return " + TAPSET + " || mode == 4; }", "analysis"),
    ("tap modes: the robot is one", RT_H, "return " + TAPSET + "; }", "return " + TAPSET + " || mode == 5; }", "analysis"),
    ("tap modes: an unknown mode is one", RT_H, "return mode == 0 || mode == 2", "return mode <= 0 || mode == 2", "analysis"),
    ("mode of an input: an event at the tick of the input already counts", RT_C, "if (e.tick >= inputs[i].tick) continue;", "if (e.tick > inputs[i].tick) continue;", "analysis"),
    ("mode of an input: the events of the other player count", RT_C,
     "if (e.kind != RouteKind::Mode || e.player != inputs[i].player) continue;", "if (e.kind != RouteKind::Mode) continue;", "analysis"),
    ("mode of an input: an event of any kind gives a mode", RT_C,
     "if (e.kind != RouteKind::Mode || e.player != inputs[i].player) continue;", "if (e.player != inputs[i].player) continue;", "analysis"),
    ("mode of an input: the first event wins, not the last", RT_C, "            out[i] = e.value;", "            if (out[i] == kModeUnknown) out[i] = e.value;", "analysis"),
    ("tap rule: applied although the game cannot report the mode", EN, "    if (opt_.tapRule) {\n        if (!env_.reportsMode) {", "    if (opt_.tapRule) {\n        if (false) {", "analysis"),
    ("tap rule: no note when it cannot be applied", EN, '            store_.notes.push_back("The tap rule was not applied:', '            (void)("The tap rule was not applied:', "analysis"),
    ("tap rule: the releases of taps are measured", EN, "        if (inputs_[i].edge == Edge::Release && store_.isTap(inputs_[i].seq)) continue;", "        if (false) continue;", "analysis"),
    ("tap rule: the presses of taps are skipped instead of the releases", EN,
     "        if (inputs_[i].edge == Edge::Release && store_.isTap(inputs_[i].seq)) continue;", "        if (inputs_[i].edge == Edge::Press && store_.isTap(inputs_[i].seq)) continue;", "analysis"),
    ("tap rule: the tap presses are not told to the search", EN,
     "                if (inputs_[i].edge == Edge::Press) opt_.search.tapPresses.push_back(inputs_[i].seq);", "                (void)0;", "analysis"),
    ("tap rule: the list of taps is not sorted", EN, "            std::sort(store_.tapSeqs.begin(), store_.tapSeqs.end());", "            (void)0;", "analysis"),
    ("tap rule: every input is a tap", EN, "                if (!isTapMode(modes[i])) continue;", "                if (false) continue;", "analysis"),
    ("tap rule: the modes are read from an empty route", EN,
     "            const std::vector<int> modes = modesOfInputs(inputs_, baseline_->route);\n            for (size_t i = 0; i < inputs_.size(); i++) {", "            const std::vector<int> modes = modesOfInputs(inputs_, Route{});\n            for (size_t i = 0; i < inputs_.size(); i++) {", "analysis"),
    ("tap rule: the options do not say that the rule was on", EN, "    s.tapRule = o.tapRule;", "    s.tapRule = false;", "analysis"),
    ("tap: a press takes its release along one offset too late", S, "partner_ != kNoInput && (!tapPress_ || tau >= holdTicks_)", "partner_ != kNoInput && (!tapPress_ || tau > holdTicks_)", "analysis"),
    ("tap: a press never takes its release along", S, "partner_ != kNoInput && (!tapPress_ || tau >= holdTicks_)", "partner_ != kNoInput && (!tapPress_)", "analysis"),
    ("tap: a press always takes its release along (the linked rule)", S, "partner_ != kNoInput && (!tapPress_ || tau >= holdTicks_)", "partner_ != kNoInput", "analysis"),
    ("tap: the hold is one tick too long", S, "std::max(0, inputs_[partner_].tick - tick_)", "std::max(0, inputs_[partner_].tick - tick_ + 1)", "analysis"),
    ("tap: a press whose pair cannot move far is not allowed to move alone up to its release", S,
     "    if (tapPress_ && partner_ != kNoInput && hi.tau < holdTicks_) hi = lateReach(index_);", "", "analysis"),
    ("tap: the pair's reach is dropped when it equals the hold (off by one)", S, "hi.tau < holdTicks_) hi = lateReach(index_);", "hi.tau <= holdTicks_) hi = lateReach(index_);", "analysis"),
    ("tap: the record of a tap press says that it is linked", S, "    w.linked = partner_ != kNoInput && !tapPress_;", "    w.linked = partner_ != kNoInput;", "analysis"),
    ("tap: a release can be a tap press", S, "    tapPress_ = isPress_ && std::find(", "    tapPress_ = std::find(", "analysis"),
    ("tap: a tap press does not know its release", S,
     "        partner_ = linkedPartner(inputs_, index_, opt_.noPartner);\n        holdTicks_ =", "        partner_ = kNoInput;\n        holdTicks_ =", "analysis"),
    ("result file: the tap rule is not written", IO, "    if (format >= 3) w.u8(o.tapRule);", "    if (format >= 3) w.u8(0);", "analysis"),
    ("result file: the tap rule is read inverted", IO, "    o.tapRule = format >= 3 && r.u8() != 0;", "    o.tapRule = format >= 3 && r.u8() == 0;", "analysis"),
    ("result file: the list of tap inputs is written empty", IO,
     "if (format >= 3) { w.u32(uint32_t(s.tapSeqs.size())); for (uint32_t q : s.tapSeqs) w.u32(q); }", "if (format >= 3) { w.u32(0); }", "analysis"),
    ("result file: a tap input that is no input of the macro is accepted", IO,
     "if (!exists || (!s.tapSeqs.empty() && q <= s.tapSeqs.back())) return bad(", "if ((!s.tapSeqs.empty() && q <= s.tapSeqs.back())) return bad(", "analysis"),
    ("result file: a list of tap inputs that is not ascending is accepted", IO,
     "if (!exists || (!s.tapSeqs.empty() && q <= s.tapSeqs.back())) return bad(", "if (!exists) return bad(", "analysis"),
    ("result file: a repeated tap input is accepted", IO,
     "if (!exists || (!s.tapSeqs.empty() && q <= s.tapSeqs.back())) return bad(", "if (!exists || (!s.tapSeqs.empty() && q < s.tapSeqs.back())) return bad(", "analysis"),
    ("result file: tap inputs listed although the rule was off are accepted", IO, "        if (h.options.tapRule == false && !s.tapSeqs.empty()) return bad(", "        if (false) return bad(", "analysis"),
    ("JSON: the tap rule is always false", IO, r'", \"tapRule\": " + (p.tapRule ? "true" : "false")', r'", \"tapRule\": " + (false ? "true" : "false")', "analysis"),
    ("JSON: the releases that were not measured are not listed", IO,
     "            if (e.edge != Edge::Release || !s.isTap(e.seq)) continue;\n            if (std::any_of(s.records.begin(), s.records.end(), [i]",
     "            if (true) continue;\n            if (std::any_of(s.records.begin(), s.records.end(), [i]", "analysis"),
    ("JSON: the tap flag of a window is always false", IO, '(s.isTap(w.seq) ? "true" : "false")', '"false"', "analysis"),
    ("CSV: the rows of the releases that were not measured are missing", IO,
     "            if (e.edge != Edge::Release || !s.isTap(e.seq)) continue;\n            if (std::any_of(s.records.begin(), s.records.end(), [&]",
     "            if (true) continue;\n            if (std::any_of(s.records.begin(), s.records.end(), [&]", "analysis"),
    ("CSV: the row of a release that was not measured has a column too few", IO, "std::string(22, ',')", "std::string(21, ',')", "analysis"),
    ("CSV: the tap column is always 0", IO, '(s.isTap(w.seq) ? "1" : "0")', '"0"', "analysis"),
    ("view: the click does not say that it was measured as a tap", VW, "if (pressTap) f |= ClickFlag::TapMode;", "if (false) f |= ClickFlag::TapMode;", "view"),
    ("view: the release of a tap is not marked as not measured", VW, "c.out.releaseInsensitive = true; c.out.notMeasured = true; }", "c.out.releaseInsensitive = true; }", "view"),
    ("view: the release of a tap carries the flag 'never mattered'", VW,
     "if (c.out.releaseInsensitive && !relTap) f |= ClickFlag::ReleaseInsensitive;", "if (c.out.releaseInsensitive) f |= ClickFlag::ReleaseInsensitive;", "view"),
    ("view: a release that has a record is treated as a tap release", VW, "relTap = tapAt(relIdx) && !rout;", "relTap = tapAt(relIdx);", "view"),
    ("view: no input is a tap", VW, "r.isTap(r.inputs[size_t(idx)].seq)", "false", "view"),
    ("view: the explanation names the tap rule although it was applied to nothing", VW,
     "if (r->header.options.tapRule && !r->tapSeqs.empty())", "if (r->header.options.tapRule)", "view"),
    ("counters: the release of a tap is counted (as dead, unreliable, ...)", AN, "        if (w.notMeasured) return;", "        if (false) return;", "view"),
    ("rings: the release of a tap is drawn when its click is unreliable", MT, "else if (w.notMeasured) r.insensitive = true;", "else if (false) r.insensitive = true;", "view"),
    ("file: 'not measured' is not saved", FI, " | (x.notMeasured << 5)", "", "view"),
    ("file: 'not measured' is not read", FI, " x.notMeasured = b & 32;", "", "view"),
    # ---- v0.4.7: the unchanged prefix, the clock poll, the repeats option ----
    ("prefix: the route of the prefix is taken over one tick too far", AD, "if (ev.tick >= 0 && ev.tick < A.prefix) rep.route.push_back(ev);\n            A.prev", "if (ev.tick >= 0 && ev.tick <= A.prefix) rep.route.push_back(ev);\n            A.prev", "adapter"),
    ("prefix: the route snapshot is not taken at the end of the prefix", AD, "            A.prev = routeSnapshot(m_pl);\n        }", "        }", "adapter"),
    ("prefix: the hint names the later of the two ticks (a moved input that goes earlier is not covered)", S, "    if (i < list.size()) first = std::min<long long>(first, list[i].tick);\n", "", "adapter"),
    ("clock: polled on every tick again is not what is tested, but never polled is", AD, "if (!out && m_deadlineMs > 0.0 && (sinceCheck & 63) == 0) out = nowMs() > m_deadlineMs;", "if (!out && m_deadlineMs > 0.0 && (sinceCheck & 63) == 0) out = false;", "adapter"),
    ("clock: polled in the 16th iteration, not the 64th", AD, "(sinceCheck & 63) == 0) out", "(sinceCheck & 15) == 0) out", "adapter"),
    ("repeats are dropped in a level with random triggers too", EN, "env_.randomTriggers == 0 && opt_.search.repeats != 0", "opt_.search.repeats != 0", "adapter"),
    ("repeats dropped but the result still says repeats = 1", EN, "            store_.header.options.repeats = 0;\n", "", "adapter"),
    ("adapter: the game is said not to report the mode of a player", AD, "    e.reportsMode = true;", "    e.reportsMode = false;", "adapter"),
    ("adapter: the route does not begin with the starting mode", AD, "        ev.tick = -1;\n        m_a.rep.route.push_back(ev);", "        ev.tick = -1;", "adapter"),
    ("adapter: a player that appears has no mode in the route", AD,
     "if (!a.present && b.present) { add(uint8_t(i), gdfwr::fw::RouteKind::Mode, b.mode); continue; }", "if (!a.present && b.present) { continue; }", "adapter"),
    # ---- what killed the player (version 0.4.3): the note of a window and the real playback's death ----
    ("killer: the judge does not keep what killed the player", JG, "        o.killer = rep.killer;", "        (void)rep.killer;", "analysis"),
    ("killer: the early edge is described with the late edge's killer", S,
     'said(primary->lo - 1, "early"), said(primary->hi + 1, "late")', 'said(primary->hi + 1, "early"), said(primary->hi + 1, "late")', "analysis"),
    ("killer: the real trace keeps the LAST killer, not the first", TH, "void noteKill(int tick, std::string text) { if (recording && killer.empty()) {", "void noteKill(int tick, std::string text) { if (recording) {", "core"),
    ("killer: the real trace keeps a killer while it is not recording", TH, "void noteKill(int tick, std::string text) { if (recording && killer.empty()) {", "void noteKill(int tick, std::string text) { if (killer.empty()) {", "core"),
    ("killer: the trace report does not say the real playback died", TC,
     '        head.push_back(sf("The REAL playback ended with a death (or a restart of the level) at tick %d", st.lastTick)', '        head.push_back(sf("The REAL playback ended at tick %d", st.lastTick)', "core"),
    ("killer: the refusal does not name what killed the player", OG,
     '(real->killer.empty() ? std::string() : " (" + real->killer + ")")', 'std::string()', "view"),
    # ---- the probe (version 0.4.4): what counts as "the silent replay reproduces the real death", what is adopted, what the recorders keep ----
    ("probe: a silent death on ANOTHER tick counts as reproducing the real death", PC, "    if (s.deathTick != real.deathTick) return false;\n", "", "core"),
    ("probe: the object that killed is not compared", PC, "        if (s.killerId != real.killerId) return false;\n", "", "core"),
    ("probe: the position of the killer is not compared", PC,
     "        if (std::fabs(s.killerX - real.killerX) > 1.5f || std::fabs(s.killerY - real.killerY) > 1.5f) return false;\n", "", "core"),
    ("probe: a set-up is adopted although the one Analyze uses already reproduces the real death", PC,
     "    if (probeMatchesReal(rows[0].macro, real)) return 0;            // the set-up Analyze uses already reproduces the real death: nothing to change\n", "", "core"),
    ("probe: a set-up that is only a measurement (not adoptable) can be adopted", PC, "        if (!rows[i].adoptable || rows[i].id <= 0) continue;", "        if (rows[i].id <= 0) continue;", "core"),
    ("probe: the LAST matching set-up is adopted, not the first", PC, "    for (size_t i = 1; i < rows.size(); i++) {\n        if (!rows[i].adoptable", "    for (size_t i = rows.size(); i-- > 1;) {\n        if (!rows[i].adoptable", "core"),
    ("probe: the summary always says the silent replay reproduces the real death", PC,
     'out.push_back(probeMatchesReal(in.rows[0].macro, in.real) ? "It REPRODUCES the real death."', 'out.push_back(true ? "It REPRODUCES the real death."', "core"),
    ("probe: the real trace keeps the LAST killer object, not the first", TH,
     "void noteKillObject(bool hasObject, int id, float x, float y) { if (recording && killer.empty()) {", "void noteKillObject(bool hasObject, int id, float x, float y) { if (recording) {", "core"),
    ("probe: the real trace keeps a killer object while it is not recording", TH,
     "void noteKillObject(bool hasObject, int id, float x, float y) { if (recording && killer.empty()) {", "void noteKillObject(bool hasObject, int id, float x, float y) { if (killer.empty()) {", "core"),
    ("probe glue: the settings Analyze used are not put back after the probe", PG, "    S.cfg = usedCfg;\n    S.stepFix = usedStepFix;\n", "    S.stepFix = usedStepFix;\n", "adapter"),
    ("probe glue: the set-ups are stacked on an adopted set-up instead of made from the user's settings", PG,
     "const SilentCfg cfg = id == 0 ? usedCfg : probeVariantCfg(id, baseCfg);", "const SilentCfg cfg = id == 0 ? usedCfg : probeVariantCfg(id, usedCfg);", "adapter"),
    ("probe glue: a matching set-up is saved although the setting says not to use adopted set-ups", PG,
     '        if (Mod::get()->getSettingValue<bool>("silent-use-adopted")) {\n            probeSetAdopted', '        if (true) {\n            probeSetAdopted', "adapter"),
    ("probe glue: the macro is simulated although the real playback did not die", PG, "        if (rep.real.died || id == 0) {", "        if (true) {", "adapter"),
    ("probe glue: a run whose warm-up frame took a physics step is not refused", PG,
     '    if (S.warmupBad) { r.whyNot = "a warm-up frame took a physics step', '    if (false) { r.whyNot = "a warm-up frame took a physics step', "adapter"),
    ("probe glue: a silent death is dated by the loop, not by the tick the game was in", PG,
     "r.deathTick = S.sim.hookTick >= 0 ? S.sim.hookTick : r.loopTick;", "r.deathTick = r.loopTick;", "adapter"),
    ("probe glue: the real recorder keeps writing after its window", PG, "    if (inWindow) {", "    if (!P.full) {", "adapter"),
    ("probe glue: the last ticks before the real death are not flushed into the file", PG, "        if (e.first > P.lastWritten) P.text += e.second;", "        (void)e;", "adapter"),
    ("probe glue: a second death overwrites the first one in the real recording", PG,
     "    if (!P.armed || P.deathDone || !pl) return;\n    P.deathDone = true;", "    if (!P.armed || !pl) return;\n    P.deathDone = true;", "adapter"),
    ("probe glue: the real recorder scans the level's objects on every tick, not only inside its window", PG,
     'dumpState(pl, tick, "REAL", half, last, nullptr, d, inWindow);', 'dumpState(pl, tick, "REAL", half, last, nullptr, d, true);', "adapter"),
    ("probe glue: the real recorder is armed although the probe is switched off", PG,
     '    if (!S.file || !Mod::get()->getSettingValue<bool>("probe-enabled")) return;', "    if (!S.file) return;", "adapter"),
    # ---- the wave rule of 0.4.6 (the partner moves by what keeps the height), the ring cap and the attempt counters ----
    ("wave rule: the ratio is ignored (the partner always moves by the same offset)", S, "    if (waveRatio_ == 1.0 || partner_ == kNoInput || tapPress_ || tau == 0) return {tau};", "    if (true || partner_ == kNoInput || tapPress_ || tau == 0) return {tau};", "analysis"),
    ("wave rule: only one rounding is tried", S, "    else { c.push_back(int(std::floor(s))); c.push_back(int(std::ceil(s))); }", "    else { c.push_back(int(std::floor(s))); }", "analysis"),
    ("wave rule: the equal move of the plain linked model is not kept as a candidate", S, "    if (std::find(out.begin(), out.end(), tau) == out.end()) out.push_back(tau);", "    (void)0;", "analysis"),
    ("wave rule: the ratio of the two turns is upside down", S, "    const double r = std::fabs(di / dp) * size;", "    const double r = std::fabs(dp / di) * size;", "analysis"),
    ("wave rule: the size of the wave is left out of the ratio", S, "    const double r = std::fabs(di / dp) * size;", "    const double r = std::fabs(di / dp);", "analysis"),
    ("runs: only the samples are kept, not every run", S, "    w.runs = runs_;", "", "analysis"),
    ("grid: rows made since the last good check survive a desync", EN, "                    store_.grid.rows.resize(gridVerified_);", "", "analysis"),
    ("wave rule: a run that died before the partner is followed by the other partner offsets", S,
     "if (o.verdict == Verdict::Death && o.deathTick >= 0 && pt + tried > o.deathTick && pt + *it > o.deathTick) continue;", "if (false) continue;", "analysis"),
    ("wave rule: a confirm / repeat run does not use the partner offset that passed", S, "    if (it != chosen_.end()) q.partnerTau = it->second;", "    (void)it;", "analysis"),
    ("wave rule: the sample does not say how far the partner moved", S, "    s.partnerTau = shift == tau ? kPartnerAsTau : int16_t(shift);", "    s.partnerTau = kPartnerAsTau;", "analysis"),
    ("wave rule: never switched on in the search", S, "    if (partner_ != kNoInput && !tapPress_ && opt_.model == WindowModel::Linked) {", "    if (false) {", "analysis"),
    ("wave rule: a partner may pass its own click", S, "    if ((pt + partnerTau) - (tick_ + tau) < std::min(gap, 1)) return false;", "    if (false) return false;", "analysis"),
    ("wave rule: a partner may run into the next click", S, "    return pt + partnerTau <= partnerHiTick_;", "    return true;", "analysis"),
    ("wave rule: the engine lists no wave input", EN, "                if (isWaveMode(modes[i])) opt_.search.waveInputs.push_back(inputs_[i].seq);", "                (void)0;", "analysis"),
    ("wave rule: every mode counts as the wave", EN, "                if (isWaveMode(modes[i])) opt_.search.waveInputs.push_back(inputs_[i].seq);", "                if (true) opt_.search.waveInputs.push_back(inputs_[i].seq);", "analysis"),
    ("wave rule: the options do not say that the rule was on", EN, "    s.waveRule = o.waveRule && o.search.model == WindowModel::Linked;", "    s.waveRule = false;", "analysis"),
    ("wave rule: no note when it cannot be applied", EN, '            store_.notes.push_back("The wave rule was not applied:', '            (void)("The wave rule was not applied:', "analysis"),
    ("wave rule: the partner offset of a sample is not written in the file", IO, "            if (format >= 4) w.i32(m.partnerTau);", "            (void)0;", "analysis"),
    ("wave rule: the rule with the strict model is accepted when reading", IO, "    if (h.options.waveRule && h.options.windowModel != int(WindowModel::Linked)) return bad(", "    if (false) return bad(", "analysis"),
    ("wave rule: a partner offset that is spelled like \"the same as tau\" is accepted when reading", IO, "if (pt != int32_t(kPartnerAsTau) && pt == m.tau) return bad(", "if (false) return bad(", "analysis"),
    ("wave rule: the explanation never names the rule", VW, "    if (r->header.options.waveRule && r->header.options.windowModel == int(fw::WindowModel::Linked))", "    if (false)", "view"),
    ("ring cap: a window of exactly 24 ticks gets no ring", MT, "r.window > kRingMaxWindow) look.visible = look.sound = false;", "r.window >= kRingMaxWindow) look.visible = look.sound = false;", "core"),
    ("ring cap: a window of 25 ticks still gets a ring", MT, "r.window > kRingMaxWindow) look.visible = look.sound = false;", "r.window > kRingMaxWindow + 1) look.visible = look.sound = false;", "core"),
    ("ring cap: a click without a ring is not counted any more", MT, "r.window > kRingMaxWindow) look.visible = look.sound = false;", "r.window > kRingMaxWindow) look.counted = look.visible = look.sound = false;", "core"),
    ("attempts: a simulated restart is counted", "src/game/Bridge.cpp", "    resetLevelNoAttempt(pl);       // v0.4.6", "    pl->resetLevelFromStart();       // v0.4.6", "adapter"),
    ("attempts: the counters are not put back after a restart", "src/game/Bridge.cpp", "    writeAttempts(pl, before);   // whatever the restart did to the counters, they end where they were", "    (void)0;", "adapter"),
    ("attempts: the last restart of an analysis does not aim at the old number", "src/game/Bridge.cpp", "    const bool aim = leaveReady && s_attStep.known;", "    const bool aim = false;", "adapter"),
    ("attempts: the restart that ends an analysis is counted", "src/game/Jobs.cpp", "        resetLevelNoAttempt(m_pl, true);", "        m_pl->resetLevelFromStart();", "adapter"),
    # ---- the leftover half tick of the wave rule (0.4.8): an odd offset is judged until the next click of the player ----
    ("local half tick: asked for, never applied", S, "    if (!opt_.waveLocal || localHorizonTick_ < 0 || q.remove ||", "    if (true || localHorizonTick_ < 0 || q.remove ||", "analysis"),
    ("local half tick: applied although the option is off", S, "    if (!opt_.waveLocal || localHorizonTick_ < 0 || q.remove ||", "    if (false || localHorizonTick_ < 0 || q.remove ||", "analysis"),
    ("local half tick: an offset more than half a tick off is local too", S, "    return off > 1e-6 && off <= 0.5 + 1e-6;", "    return off > 1e-6;", "analysis"),
    ("local half tick: the local run goes to the end of the level", S, "const long long h = std::max<long long>((long long)localHorizonTick_, std::max<long long>((long long)last + 1, (long long)rq.physTo + 1));", "const long long h = INT_MAX;", "analysis"),
    ("local half tick: the local run stops right after the partner", S, "const long long h = std::max<long long>((long long)localHorizonTick_, std::max<long long>((long long)last + 1, (long long)rq.physTo + 1));", "const long long h = std::max<long long>((long long)last + 1, (long long)rq.physTo + 1);", "analysis"),
    ("local half tick: a local pass is confirmed to the end of the level anyway", S, "    if (residualLocal(q) && o.pass()) { localTaus_.insert(q.tau); confirm_[q.tau] = o; confirmed_.insert(q.tau); }", "    if (residualLocal(q) && o.pass()) { localTaus_.insert(q.tau); }", "analysis"),
    ("local half tick: the window does not say which offsets were local", S, "        if (!ts.empty()) {\n            const std::string why = \"wave rule: the offsets \"", "        if (false) {\n            const std::string why = \"wave rule: the offsets \"", "analysis"),
    ("local half tick: a local edge still claims the end of the level", S, "            w.toCompletion = false;\n            w.screenHorizon = std::max(0, localHorizonTick_ - inputs_[partner_].tick);", "            w.screenHorizon = std::max(0, localHorizonTick_ - inputs_[partner_].tick);", "analysis"),
    ("local half tick: the next click is not looked for (nothing is local)", S, "partnerHiTick_ = inputs_[j].tick - 1; localHorizonTick_ = inputs_[j].tick; break; }", "partnerHiTick_ = inputs_[j].tick - 1; break; }", "analysis"),
    ("local half tick: the result does not say it was on", EN, "    s.waveLocal = s.waveRule && o.waveLocal;", "    s.waveLocal = false;", "analysis"),
    ("local half tick: the engine does not pass the option to the search", EN, "            opt_.search.waveLocal = opt_.waveLocal;\n", "", "analysis"),
    ("local half tick: not written to the file", IO, "    if (format >= 5) w.u8(o.waveLocal);\n", "", "analysis"),
    ("local half tick: a file may say it without the wave rule", IO, "    if (h.options.waveLocal && !h.options.waveRule) return bad(", "    if (false) return bad(", "analysis"),
    ("local half tick: the view never explains it", VW, "    if (r->header.options.waveRule && r->header.options.waveLocal)", "    if (false)", "view"),
]

SUITES = {"analysis": "run_analysis.sh", "view": "run_view.sh", "adapter": "fw_adapter.sh", "core": "run_core.sh"}


def check_patterns(sel):
    bad = 0
    for name, path, old, new, suite in sel:
        n = open(os.path.join(ROOT, path)).read().count(old)
        if n != 1:
            print("?? pattern occurs %d times (the source changed; update this script): %s" % (n, name))
            bad += 1
        if old == new:
            print("?? the mutant changes nothing:", name)
            bad += 1
    return bad


def run_one(m):
    name, path, old, new, suite = m
    tmp = tempfile.mkdtemp(prefix="gdfwr_mut_")
    try:
        shutil.copytree(ROOT, os.path.join(tmp, "t"), ignore=shutil.ignore_patterns(".git", "build*"))
        f = os.path.join(tmp, "t", path)
        s = open(f).read()
        n = s.count(old)
        if n != 1:
            return "BAD", name, "pattern occurs %d times (the source changed; update this script)" % n
        open(f, "w").write(s.replace(old, new, 1))
        r = subprocess.run(["sh", os.path.join(tmp, "t", "tests", SUITES[suite])], capture_output=True, text=True, env=dict(os.environ, TMPDIR=tmp))
        out = r.stdout + r.stderr
        if r.returncode == 0:
            return "SURVIVED", name, ""
        ran = "[ ok ]" in out or "[FAIL]" in out or " checks, " in out
        if not ran:
            err = [l for l in out.splitlines() if "error" in l or "ld returned" in l][:1]
            if err:
                return "BROKEN", name, "does not compile: " + err[0][-110:]
            return "KILLED", name, "(the test program crashed or was stopped: it did not finish)"
        names = [l[7:] for l in out.splitlines() if l.startswith("[FAIL]")] or [l.strip()[:60] for l in out.splitlines() if l.startswith("  FAIL")][:1]
        return "KILLED", name, (", ".join(names)[:90] or "(the test program stopped)")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    args = [a for a in sys.argv[1:]]
    only_check = "--check" in args
    jobs = 2
    sel = MUTANTS
    for a in args:
        if a.startswith("-j"):
            jobs = max(1, int(a[2:]))
        elif ":" in a:
            lo, _, hi = a.partition(":")
            sel = MUTANTS[int(lo or 0):int(hi) if hi else None]
    bad = check_patterns(sel)
    if only_check:
        print("%d mutants, %d problems" % (len(sel), bad))
        sys.exit(1 if bad else 0)
    if bad:
        sys.exit(1)
    killed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        for status, name, info in ex.map(run_one, sel):
            if status == "KILLED":
                killed += 1
                print("KILLED   %-100s %s" % (name, info), flush=True)
            else:
                print("%-8s %s %s" % (status, name, info), flush=True)
    print("\n%d/%d mutants killed" % (killed, len(sel)))
    sys.exit(0 if killed == len(sel) else 1)


main()
