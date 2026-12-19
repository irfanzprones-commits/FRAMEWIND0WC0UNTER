// Phase H tests (v0.4.8): THE LEFTOVER HALF TICK of the wave rule (analysis/Search.hpp). The report: the same first press of the same wave level read 3 when the level was cut
// right after the click's pair (tick 35 press, tick 75 release) and 1 in the full level, which goes on to a third click with about one slope of room.
//
// The cause (the result files of both runs agree with it): the first press leaves flat ground (a turn of ONE slope), its release is a turn of TWO. For an odd offset the partner
// would have to move HALF a tick; both roundings leave the wave one slope too high or too low for the rest of the level, and no later click of whole ticks can pay that back (every
// later turn is two slopes). Until 0.4.7 such a run still had to reach the end of the level, so the first press read as narrow as the tightest place far later in it. With
// waveLocal on the run is judged until the NEXT click of the player has acted.
//
// The scenario is the ground wave of tests/ground_wave_scenario.hpp with the tight stretch moved: wide room (8) while the wave leaves the floor and up to the next click, then ZERO
// room (a wave one slope off dies at once), then wide again. The cut level is the same macro stopped after the release, with room 8 everywhere (nothing after it needs precision).
#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "check.hpp"
#include "ground_wave_scenario.hpp"

using namespace gdfwr::fw;
using namespace th;

namespace leftover {

struct Sec { int x0, x1, below, above; };

// the corridor around the design path of `in` (the plain rule: flat on the floor, up while held, down otherwise), with the given sections of room
inline toy::Level levelOf(const std::vector<InputEvent>& in, const std::vector<Sec>& secs, int end = groundwave::kEnd) {
    std::vector<int> y(size_t(end) + 2);
    int cur = 0, dir = 0;
    size_t j = 0;
    for (int t = 0; t <= end + 1; t++) {
        y[size_t(t)] = cur;
        while (j < in.size() && in[j].tick <= t) { dir = in[j].edge == Edge::Press ? 1 : -1; j++; }
        if (dir < 0 && cur <= 0) cur = 0; else cur += dir;
    }
    toy::Level l;
    l.wave = true;
    l.waveFloor = true;
    l.startMode = 4;
    l.endX = end;
    l.corridor.resize(size_t(end) + 2);
    for (int x = 0; x <= end + 1; x++) {
        int below = 8, above = 8;
        for (const auto& s : secs) if (x >= s.x0 && x < s.x1) { below = s.below; above = s.above; break; }
        l.corridor[size_t(x)] = {y[size_t(x)] - below, y[size_t(x)] + above};
    }
    return l;
}
// the design macro: press 40, release 60, press 74, release 88, press 102, ... ; the next click of the player after the first pair acts at tick 74
inline std::vector<InputEvent> fullMacro(int firstPress = groundwave::kFirstPress) { return groundwave::macro(firstPress); }
inline std::vector<InputEvent> cutMacro(int firstPress = groundwave::kFirstPress) { auto m = groundwave::macro(firstPress); m.resize(2); return m; }
inline std::vector<Sec> tightAfterNextClick() { return {{0, 76, 8, 8}, {76, 160, 0, 0}, {160, 1 << 20, 8, 8}}; }   // the next click is at 74: the tight stretch starts after it
inline std::vector<Sec> tightBeforeNextClick() { return {{0, 66, 8, 8}, {66, 160, 0, 0}, {160, 1 << 20, 8, 8}}; }  // ... and here before it: the run dies before the next click

struct Run { ResultStore store; uint64_t trials = 0; };
inline Run run(const toy::Level& lvl, std::vector<InputEvent> in, bool local) {
    toy::Game g;
    g.lvl = lvl;
    g.reportsMode = true;
    EngineOptions o;
    o.canaryEvery = 0;
    o.search.model = WindowModel::Linked;
    o.waveRule = true;
    o.waveLocal = local;
    ResultHeader h;
    h.modVersion = "test";
    h.macroHash = 11;
    Engine e(g, std::move(in), o, h);
    e.run();
    return {e.result(), e.trials()};
}
inline std::set<int> absoluteTicks(const WindowRecord& w, int recordedTick) {
    std::set<int> s;
    if (const auto p = w.primaryEffective()) for (int t = p->lo; t <= p->hi; t++) s.insert(recordedTick + t);
    return s;
}
inline const SampleRec* sampleAt(const WindowRecord& w, int tau) {
    for (const auto& s : w.samples) if (s.tau == tau) return &s;
    return nullptr;
}
inline bool sameWindow(const WindowRecord& a, const WindowRecord& b) {
    if (a.status != b.status || !(a.effective == b.effective) || !(a.raw == b.raw) || a.trials != b.trials || a.note != b.note || a.samples.size() != b.samples.size()) return false;
    for (size_t k = 0; k < a.samples.size(); k++) {
        const auto &m = a.samples[k], &n = b.samples[k];
        if (m.tau != n.tau || m.verdict != n.verdict || m.proof != n.proof || m.deathTick != n.deathTick || m.partnerTau != n.partnerTau || m.flags != n.flags) return false;
    }
    return true;
}

}  // namespace leftover

using namespace leftover;

TEST(the_first_press_reads_the_same_in_the_full_level_and_in_the_level_cut_after_its_pair) {
    const auto cut = run(levelOf(cutMacro(), std::vector<Sec>{}), cutMacro(), true);
    CHECK(cut.store.complete && cut.store.records.size() == 2);
    const WindowRecord& c = cut.store.records[0];
    CHECK_EQ(c.headlineTicks(), 17);                                     // 8 units of room each way, nothing after the release needs precision
    // the full level, with the leftover half tick judged locally: the same 17 ticks
    const auto on = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), true);
    CHECK(on.store.complete && on.store.records.size() == fullMacro().size());
    const WindowRecord& w = on.store.records[0];
    CHECK_EQ(w.headlineTicks(), 17);
    CHECK(absoluteTicks(w, 40) == absoluteTicks(c, 40));
    CHECK(w.status == Status::Exact);
    // ... and without it, 0.4.7: the odd offsets die in the tight stretch (the wave is one slope off), so only the even ones are left: the first press reads 1
    const auto off = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), false);
    const WindowRecord& o = off.store.records[0];
    CHECK(off.store.complete);
    CHECK_EQ(o.headlineTicks(), 1);
    CHECK_EQ(o.effective.pieces().size(), size_t(9));                    // -8, -6, ..., +8: the exact partner offsets only
    for (int t = -8; t <= 8; t++) CHECK_MSG(o.effective.contains(t) == (t % 2 == 0), "off, offset " + std::to_string(t));
}

TEST(a_local_pass_is_marked_local_in_the_sample_the_note_and_the_horizon_of_the_window) {
    const auto on = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), true);
    const WindowRecord& w = on.store.records[0];
    for (int t : {-7, -5, -3, -1, 1, 3, 5, 7}) {
        const SampleRec* s = sampleAt(w, t);
        CHECK_MSG(s && s->verdict == Verdict::Pass && s->proof == PassProof::Local && !(s->flags & SampleFlag::Confirmed), "local sample " + std::to_string(t));
    }
    for (int t : {-8, 0, 8}) {                                           // the edges of the window keep their runs to the end of the level
        const SampleRec* s = sampleAt(w, t);
        CHECK_MSG(s && s->verdict == Verdict::Pass && s->proof == PassProof::Completed && (s->flags & SampleFlag::Confirmed), "confirmed sample " + std::to_string(t));
    }
    CHECK(w.toCompletion);                                               // both edges are exact offsets: runs to the end
    CHECK(w.note.find("judged until the next click of the player (tick 74)") != std::string::npos);
    CHECK(w.note.find("+1") != std::string::npos && w.note.find("-7") != std::string::npos);
    // the edge samples just outside the window died before anything local could matter: the first obstacle
    for (int t : {-9, 9}) { const SampleRec* s = sampleAt(w, t); CHECK_MSG(s && s->verdict == Verdict::Death, "outside " + std::to_string(t)); }
}

TEST(a_death_before_the_next_click_still_fails_an_odd_offset) {
    // the tight stretch starts BEFORE the next click: a run that is one slope off dies inside what a local run follows, so nothing changes
    const auto on = run(levelOf(fullMacro(), tightBeforeNextClick()), fullMacro(), true);
    const auto off = run(levelOf(fullMacro(), tightBeforeNextClick()), fullMacro(), false);
    CHECK(on.store.complete && off.store.complete);
    CHECK_EQ(on.store.records[0].headlineTicks(), 1);
    CHECK(on.store.records[0].effective == off.store.records[0].effective);
    for (int t : {-7, -5, -3, -1, 1, 3, 5, 7}) {
        const SampleRec* s = sampleAt(on.store.records[0], t);
        CHECK_MSG(s && s->verdict == Verdict::Death, "odd offset " + std::to_string(t) + " dies");
    }
}

TEST(the_window_does_not_depend_on_the_tick_the_macro_was_recorded_at) {
    // the corridor is built around the macro as recorded, so each of these is a level the macro finishes; the window must be the same 17 ticks around the recorded tick
    for (int fp : {39, 40, 41}) {
        const auto on = run(levelOf(fullMacro(fp), tightAfterNextClick()), fullMacro(fp), true);
        CHECK_MSG(on.store.complete && on.store.records.size() == fullMacro(fp).size(), "complete " + std::to_string(fp));
        if (on.store.records.empty()) continue;
        std::set<int> want;
        for (int t = fp - 8; t <= fp + 8; t++) want.insert(t);
        CHECK_MSG(absoluteTicks(on.store.records[0], fp) == want, "recorded at " + std::to_string(fp));
        CHECK_EQ(on.store.records[0].headlineTicks(), 17);
        const auto off = run(levelOf(fullMacro(fp), tightAfterNextClick()), fullMacro(fp), false);
        CHECK_MSG(!off.store.records.empty() && off.store.records[0].headlineTicks() == 1, "without the rule, recorded at " + std::to_string(fp));
    }
}

TEST(every_other_click_and_every_exact_offset_is_measured_as_before) {
    const auto on = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), true);
    const auto off = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), false);
    CHECK(on.store.records.size() == off.store.records.size());
    // clicks between two slopes have ratio 1: nothing is local for them
    for (size_t i = 1; i < on.store.records.size(); i++) CHECK_MSG(sameWindow(on.store.records[i], off.store.records[i]), "input " + std::to_string(i));
    // the even offsets of the first press are the same real runs with or without the rule
    for (int t = -8; t <= 8; t += 2) {
        const SampleRec *a = sampleAt(on.store.records[0], t), *b = sampleAt(off.store.records[0], t);
        CHECK_MSG(a && b && a->verdict == b->verdict && a->partnerTau == b->partnerTau && a->deathTick == b->deathTick, "even offset " + std::to_string(t));
    }
    // the local run is short: the rule costs no more trials than the other one
    CHECK(on.trials <= off.trials + 4);
}

TEST(a_click_with_no_next_click_of_its_player_is_judged_to_the_end_of_the_level) {
    // only the first pair: there is nothing to cut the run at, so the odd offsets are runs to the end (here all pass: the level after the release is wide)
    const auto on = run(levelOf(cutMacro(), std::vector<Sec>{}), cutMacro(), true);
    const auto off = run(levelOf(cutMacro(), std::vector<Sec>{}), cutMacro(), false);
    CHECK(sameWindow(on.store.records[0], off.store.records[0]));
    for (const auto& s : on.store.records[0].samples) CHECK(s.proof != PassProof::Local || !(s.flags & SampleFlag::Confirmed));
    CHECK(on.store.records[0].note.find("judged until the next click") == std::string::npos);
    // and a tight stretch AFTER the pair of a cut-off macro still decides, because the run goes to the end: the zero-room stretch is the end of the level here
    const auto tightEnd = run(levelOf(cutMacro(), std::vector<Sec>{{76, 160, 0, 0}}), cutMacro(), true);
    CHECK(tightEnd.store.complete);
    CHECK_EQ(tightEnd.store.records[0].headlineTicks(), 1);
}

TEST(the_local_half_tick_is_recorded_round_trips_and_old_files_say_off) {
    const auto on = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), true);
    CHECK(on.store.header.options.waveRule && on.store.header.options.waveLocal);
    const auto off = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), false);
    CHECK(off.store.header.options.waveRule && !off.store.header.options.waveLocal);
    CHECK_EQ(int(kResultFormat), 5);
    const auto bytes = serializeResult(on.store);
    CHECK_EQ(int(bytes[0]), 5);
    ResultStore back;
    std::string why;
    CHECK(parseResult(bytes.data(), bytes.size(), back, why));
    CHECK(back.header.options.waveLocal && back.header.options.waveRule);
    CHECK(serializeResult(back) == bytes);                               // canonical
    CHECK(sameWindow(back.records[0], on.store.records[0]));
    // format 4 has no such option: it loads as off, and a format 4 file of a result that was made with it is not written (only the newest layout carries it)
    const auto old = serializeResult(off.store, 4);
    CHECK_EQ(int(old[0]), 4);
    ResultStore oldBack;
    CHECK(parseResult(old.data(), old.size(), oldBack, why));
    CHECK(oldBack.header.options.waveRule && !oldBack.header.options.waveLocal);
    // the JSON says so
    const std::string json = toJson(on.store);
    CHECK(json.find("\"waveLocal\": true") != std::string::npos && json.find("\"proof\":\"local\"") != std::string::npos);
    CHECK(toJson(off.store).find("\"waveLocal\": false") != std::string::npos);
}

TEST(a_result_of_the_other_local_setting_is_not_taken_over_when_resuming) {
    const toy::Level lvl = levelOf(fullMacro(), tightAfterNextClick());
    toy::Game g; g.lvl = lvl; g.reportsMode = true;
    EngineOptions on; on.canaryEvery = 0; on.search.model = WindowModel::Linked; on.waveRule = true; on.waveLocal = true;
    EngineOptions off = on; off.waveLocal = false;
    ResultHeader h; h.modVersion = "test"; h.macroHash = 11;
    Engine first(g, fullMacro(), on, h);
    first.run();
    CHECK(first.result().complete);
    {   // the same setting: finished windows are kept
        toy::Game g2; g2.lvl = lvl; g2.reportsMode = true;
        Engine again(g2, fullMacro(), on, h);
        again.resumeFrom(first.result());
        again.run();
        CHECK(again.result().complete && again.trials() < first.trials() / 3);
    }
    toy::Game g3; g3.lvl = lvl; g3.reportsMode = true;
    Engine other(g3, fullMacro(), off, h);
    other.resumeFrom(first.result());                                    // another measurement: nothing may be taken over
    other.run();
    CHECK(other.result().complete);
    CHECK(other.trials() > first.trials() / 3);
    CHECK(other.result().records[0].headlineTicks() == 1 && first.result().records[0].headlineTicks() == 17);
}

TEST(the_local_rule_needs_the_wave_rule_and_the_linked_model) {
    toy::Game g; g.lvl = levelOf(fullMacro(), tightAfterNextClick()); g.reportsMode = true;
    EngineOptions o; o.canaryEvery = 0; o.search.model = WindowModel::Linked; o.waveRule = false; o.waveLocal = true;
    ResultHeader h; h.modVersion = "test"; h.macroHash = 11;
    Engine e(g, fullMacro(), o, h);
    e.run();
    CHECK(!e.result().header.options.waveLocal && !e.result().header.options.waveRule);   // asked for, not applied: the snapshot says so
    toy::Game g2; g2.lvl = levelOf(fullMacro(), tightAfterNextClick()); g2.reportsMode = false;   // a game that cannot say the mode: no wave inputs, nothing local
    EngineOptions o2; o2.canaryEvery = 0; o2.search.model = WindowModel::Linked; o2.waveRule = true; o2.waveLocal = true;
    Engine e2(g2, fullMacro(), o2, h);
    e2.run();
    CHECK(!e2.result().records[0].note.empty() ? e2.result().records[0].note.find("judged until the next click") == std::string::npos : true);
}

TEST(a_window_with_a_local_edge_does_not_claim_that_its_edges_ran_to_the_end_of_the_level) {
    // 7 units of room on one side: the edge of the window is an ODD offset (-7 or +7), decided by a local run
    for (int side = 0; side < 2; side++) {
        const std::vector<Sec> secs = side == 0 ? std::vector<Sec>{{0, 76, 7, 8}, {76, 160, 0, 0}, {160, 1 << 20, 8, 8}} : std::vector<Sec>{{0, 76, 8, 7}, {76, 160, 0, 0}, {160, 1 << 20, 8, 8}};
        const auto on = run(levelOf(fullMacro(), secs), fullMacro(), true);
        CHECK(on.store.complete);
        const WindowRecord& w = on.store.records[0];
        const auto p = w.primaryEffective();
        CHECK(p.has_value() && p->hi - p->lo + 1 == 16);
        CHECK(p && (std::abs(p->lo) == 7 || std::abs(p->hi) == 7));
        CHECK(!w.toCompletion);                                          // an edge that was decided until the next click is not "confirmed to the end of the level"
        // the odd edge itself: a pass that is proven until the next click and has no run to the end behind it (the run IS the decision, nothing confirms it again)
        const int oddEdge = std::abs(p->lo) == 7 ? p->lo : p->hi;
        const SampleRec* es = sampleAt(w, oddEdge);
        CHECK(es && es->verdict == Verdict::Pass && es->proof == PassProof::Local && !(es->flags & SampleFlag::Confirmed));
        CHECK_EQ(w.screenHorizon, 74 - 60);                              // the horizon it was followed to: the ticks from the partner (60) to the next click (74)
        CHECK(w.status == Status::Exact);
    }
}

TEST(the_trial_of_a_local_offset_ends_at_the_next_click_and_every_other_trial_is_requested_as_before) {
    toy::Game g; g.lvl = levelOf(fullMacro(), tightAfterNextClick()); g.reportsMode = true;
    const auto in = fullMacro();
    const auto built = buildBaseline(g, in);
    CHECK(built.ok);
    auto shape = [&](bool local, int tau, int partner, bool confirm) {
        SearchOptions so;
        so.model = WindowModel::Linked;
        so.physics = g.environment().reportsPhysics;
        for (const auto& e : in) so.waveInputs.push_back(e.seq);
        so.waveLocal = local;
        InputSearch s(built.rec, in, 0, so);
        Query q;
        q.tau = tau;
        q.confirm = confirm;
        q.partnerTau = partner == tau ? kPartnerSameAsTau : partner;
        const auto list = s.trialInputs(q);
        TrialRequest rq;
        s.fillRequest(rq, q, list);
        return rq;
    };
    for (bool confirm : {false, true}) {
        // an odd offset, either rounding of the partner: half a tick of height left over: ends at the next click (tick 74), no early stop
        for (auto [t, p] : {std::pair{1, 0}, std::pair{1, 1}, std::pair{-1, -1}, std::pair{-1, 0}, std::pair{3, 1}, std::pair{3, 2}, std::pair{-7, -4}, std::pair{7, 3}}) {
            const auto rq = shape(true, t, p, confirm);
            CHECK_MSG(!rq.toCompletion && rq.horizonTick == 74 && rq.rejoinAfterTick < 0 && rq.baselineHashes == nullptr, "local " + std::to_string(t) + "/" + std::to_string(p));
            // the rule off: the old request (a screening run past the pair, or a run to the end of the level for a confirm)
            const auto old = shape(false, t, p, confirm);
            CHECK_MSG(confirm ? old.toCompletion : (!old.toCompletion && old.baselineHashes != nullptr && old.rejoinAfterTick >= 0 && old.horizonTick > 74), "rule off " + std::to_string(t));
        }
        // an even offset with the partner that keeps the height exactly, and the equal move of an even offset (a whole tick off, more than half): not local
        for (auto [t, p] : {std::pair{2, 1}, std::pair{2, 2}, std::pair{4, 2}, std::pair{-2, -1}, std::pair{-4, -4}}) {
            const auto rq = shape(true, t, p, confirm);
            CHECK_MSG(confirm ? rq.toCompletion : (!rq.toCompletion && rq.baselineHashes != nullptr && rq.rejoinAfterTick >= 0), "not local " + std::to_string(t) + "/" + std::to_string(p));
        }
        // the baseline offset has nothing left over
        const auto zero = shape(true, 0, 0, confirm);
        CHECK(confirm ? zero.toCompletion : !zero.toCompletion);
    }
}

TEST(a_file_that_says_local_without_the_wave_rule_is_rejected) {
    const auto on = run(levelOf(fullMacro(), tightAfterNextClick()), fullMacro(), true);
    ResultStore bad = on.store;
    bad.header.options.waveRule = false;                                 // the local half tick belongs to the wave rule
    const auto bytes = serializeResult(bad);
    ResultStore back;
    std::string why;
    CHECK(!parseResult(bytes.data(), bytes.size(), back, why));
    CHECK(!why.empty());
}
