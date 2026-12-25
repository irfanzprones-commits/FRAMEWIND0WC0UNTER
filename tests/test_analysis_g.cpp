// Phase G tests (v0.4.6): the WAVE RULE (analysis/Search.hpp). In the wave the height is the integral of the clicks; the first press from flat ground turns the wave by ONE
// slope and its release by TWO, so moving both by the same number of ticks (the linked model of 0.4.1) leaves the wave off its recorded path for the rest of the level and the
// window of the press reads as narrow as the tightest place later in the level. It also changed with the tick the macro was recorded at (1 for a press at tick 37, 2 for one at
// tick 36, 3 in truth: the report on the level "unnamed 69").
//
// The scenario (tests/ground_wave_scenario.hpp) is a toy wave that starts flat on a floor, in a corridor that is wide near the start and then leaves ONE unit of room. Every
// window is compared with an EXHAUSTIVE run of the toy over every (press, release) pair, which is written in the scenario header and does not use the library.
#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "check.hpp"
#include "ground_wave_scenario.hpp"

using namespace gdfwr::fw;
using namespace th;
using namespace groundwave;

static ResultHeader hdr() { ResultHeader h; h.modVersion = "test"; h.macroHash = 11; return h; }

namespace {

struct Measured { ResultStore store; uint64_t trials = 0; };
Measured measure(int firstPress, bool waveRule, bool reportsMode = true, int startMode = 4, WindowModel model = WindowModel::Linked) {
    toy::Game g;
    g.lvl = level();
    g.lvl.startMode = startMode;
    g.reportsMode = reportsMode;
    EngineOptions o;
    o.canaryEvery = 0;
    o.search.model = model;
    o.waveRule = waveRule;
    Engine e(g, macro(firstPress), o, hdr());
    e.run();
    return {e.result(), e.trials()};
}

// the ticks of the primary effective window of a record, as ABSOLUTE ticks (the window is stored relative to the recorded tick)
std::set<int> absolute(const WindowRecord& w, int recordedTick) {
    std::set<int> s;
    if (const auto p = w.primaryEffective()) for (int t = p->lo; t <= p->hi; t++) s.insert(recordedTick + t);
    return s;
}
// The truth: the presses at which SOME release lets the macro finish (an exhaustive run of the toy over every pair).
std::set<int> projection(const toy::Game& g, int lo, int hi) {
    std::set<int> s;
    for (int p = lo; p <= hi; p++)
        for (int r = p + 1; r <= 110; r++) if (finishes(g, p, r)) { s.insert(p); break; }
    return s;
}
std::set<int> within(const std::set<int>& s, int lo, int hi) {
    std::set<int> o;
    for (int v : s) if (v >= lo && v <= hi) o.insert(v);
    return o;
}
bool sameRecord(const WindowRecord& a, const WindowRecord& b) {
    if (a.input != b.input || a.status != b.status || a.limitEarly != b.limitEarly || a.limitLate != b.limitLate || !(a.effective == b.effective) || !(a.raw == b.raw) ||
        a.trials != b.trials || a.linked != b.linked || a.partnerTick != b.partnerTick || a.note != b.note || a.samples.size() != b.samples.size()) return false;
    for (size_t k = 0; k < a.samples.size(); k++) {
        const auto &m = a.samples[k], &n = b.samples[k];
        if (m.tau != n.tau || m.verdict != n.verdict || m.proof != n.proof || m.deathTick != n.deathTick || m.partnerTau != n.partnerTau) return false;
    }
    return true;
}
std::vector<uint32_t> allSeqs(const std::vector<InputEvent>& in) {
    std::vector<uint32_t> v;
    for (const auto& e : in) v.push_back(e.seq);
    return v;
}
SearchOptions searchOptions(const std::vector<InputEvent>& in, bool waveRule) {
    SearchOptions so;
    so.model = WindowModel::Linked;
    so.physics = true;
    if (waveRule) so.waveInputs = allSeqs(in);
    return so;
}

}  // namespace

TEST(the_first_press_from_flat_ground_is_a_turn_of_one_slope_and_its_release_a_turn_of_two) {
    toy::Game g; g.lvl = level();
    const auto in = macro();
    const auto b = buildBaseline(g, in);
    CHECK(b.ok);
    if (!b.ok) return;
    CHECK_EQ(wavePartnerRatio(b.rec, in, 0, 1), 0.5);                     // press: 0 -> 1 slope; release: 1 -> -1 slope (2): half
    for (size_t i = 1; i + 1 < in.size(); i++) CHECK_MSG(wavePartnerRatio(b.rec, in, i, i + 1) == 1.0, "input " + std::to_string(i));   // every turn between two slopes
    CHECK_EQ(wavePartnerRatio(b.rec, in, 1, 0), 2.0);                     // the ratio of the two turns, whichever is asked first: the release is twice the press
    BaselineRecord none = b.rec;                                          // a game that reports no samples: nothing to read the speed from
    none.samples.clear();
    CHECK_EQ(wavePartnerRatio(none, in, 0, 1), 1.0);
    // the same macro recorded one tick earlier is the same turn
    const auto in2 = macro(39);
    const auto b2 = buildBaseline(g, in2);
    CHECK(b2.ok && wavePartnerRatio(b2.rec, in2, 0, 1) == 0.5);
}

TEST(the_partner_offsets_that_are_tried_keep_the_height_both_roundings_then_the_equal_move) {
    toy::Game g; g.lvl = level();
    const auto in = macro();
    const auto b = buildBaseline(g, in);
    CHECK(b.ok);
    if (!b.ok) return;
    InputSearch on(b.rec, in, 0, searchOptions(in, true));
    CHECK_EQ(on.waveRatio(), 0.5);
    using V = std::vector<int>;
    CHECK(on.partnerChoices(0) == V({0}));
    CHECK(on.partnerChoices(2) == V({1, 2}));                            // exactly half: that, then the equal move
    CHECK(on.partnerChoices(-2) == V({-1, -2}));
    CHECK(on.partnerChoices(1) == V({0, 1}));                            // half a tick: both roundings (the one nearer to the recorded tick first); the equal move is one of them
    CHECK(on.partnerChoices(-1) == V({0, -1}));
    CHECK(on.partnerChoices(3) == V({1, 2, 3}));
    CHECK(on.partnerChoices(-3) == V({-1, -2, -3}));
    CHECK(on.partnerChoices(12) == V({6, 12}));
    // a release (with the next press) is a turn between two slopes: ratio 1, one choice
    InputSearch rel(b.rec, in, 1, searchOptions(in, true));
    CHECK_EQ(rel.waveRatio(), 1.0);
    for (int tau = -4; tau <= 4; tau++) CHECK(rel.partnerChoices(tau) == V({tau}));
    // the rule off (no input is listed as a wave input): the plain linked move
    InputSearch off(b.rec, in, 0, searchOptions(in, false));
    CHECK_EQ(off.waveRatio(), 1.0);
    for (int tau = -4; tau <= 4; tau++) CHECK(off.partnerChoices(tau) == V({tau}));
    // the strict model has no partner at all
    SearchOptions strict = searchOptions(in, true);
    strict.model = WindowModel::Strict;
    InputSearch st(b.rec, in, 0, strict);
    CHECK(st.partner() == kNoInput && st.waveRatio() == 1.0 && st.partnerChoices(2) == V({2}));
    // only the click that is in the list AND whose partner is in the list takes part
    SearchOptions one = searchOptions(in, false);
    one.waveInputs = {in[0].seq};                                        // the partner is not a wave input
    InputSearch half(b.rec, in, 0, one);
    CHECK_EQ(half.waveRatio(), 1.0);
}

TEST(a_partner_offset_that_would_pass_the_click_or_run_into_the_next_one_is_not_tried) {
    // a corridor that never kills, so that any macro of the shapes below is a valid baseline (this test is about which offsets are TRIED, not about what they do)
    toy::Level l; l.wave = true; l.waveFloor = true; l.startMode = 4; l.endX = 120;
    l.corridor.assign(size_t(l.endX) + 2, toy::Wall{-1000, 1000});
    toy::Game g; g.lvl = l;
    using V = std::vector<int>;
    {   // a hold of ONE tick (press 40, release 41, next press 44): half of a later press would put the release on or before the press: only offsets that keep it behind are tried
        const std::vector<InputEvent> in = {press(40, 0), release(41, 1), press(44, 2), release(60, 3)};
        const auto b = buildBaseline(g, in);
        CHECK(b.ok);
        if (!b.ok) return;
        InputSearch s(b.rec, in, 0, searchOptions(in, true));
        CHECK_EQ(s.waveRatio(), 0.5);
        CHECK(s.partnerChoices(1) == V({1}));            // half = 0 or 1; 0 would put the release ON the press (41 + 0 = 40 + 1): not tried, the equal move stays
        CHECK(s.partnerChoices(2) == V({2}));            // 1 would put it on the press (42 = 42)
        CHECK(s.partnerChoices(3) == V({3}));            // 1 and 2 would put it before the press
        CHECK(s.partnerChoices(-1) == V({0, -1}));       // earlier: nothing in the way
        CHECK(s.partnerChoices(-2) == V({-1, -2}));
        for (int tau = -6; tau <= 6; tau++)
            for (int sigma : s.partnerChoices(tau)) CHECK_MSG(in[1].tick + sigma > in[0].tick + tau, "tau " + std::to_string(tau) + " partner " + std::to_string(sigma));
    }
    {   // a hold of ten ticks with the next press two ticks behind its release (50, then 52): the partner may be at tick 51 at the latest
        const std::vector<InputEvent> in = {press(40, 0), release(50, 1), press(52, 2), release(70, 3)};
        const auto b = buildBaseline(g, in);
        CHECK(b.ok);
        if (!b.ok) return;
        InputSearch s(b.rec, in, 0, searchOptions(in, true));
        CHECK_EQ(s.waveRatio(), 0.5);
        auto has = [&](int tau, int sigma) { const auto c = s.partnerChoices(tau); return std::find(c.begin(), c.end(), sigma) != c.end(); };
        CHECK(s.partnerChoices(1) == V({0, 1}));         // 50 + 0 and 50 + 1: both before the press at 52
        CHECK(has(3, 1) && !has(3, 2));                  // 50 + 1 = 51 is before the next press, 50 + 2 = 52 would be ON it: not tried
        CHECK(!has(4, 2));                               // (the equal move of an offset beyond the reach of the pair is listed all the same: the reach never asks for it)
        CHECK(!has(6, 3));                               // 50 + 3 = 53: past it
        for (int tau = -6; tau <= 1; tau++)              // the offsets the pair can really have (the next press is 2 ticks behind the release: at most +1)
            for (int sigma : s.partnerChoices(tau)) {
                CHECK_MSG(in[1].tick + sigma > in[0].tick + tau, "tau " + std::to_string(tau) + " partner " + std::to_string(sigma));
                CHECK_MSG(in[1].tick + sigma < in[2].tick, "tau " + std::to_string(tau) + " partner " + std::to_string(sigma));
            }
    }
}

TEST(a_press_from_flat_ground_gets_the_window_it_has_whatever_tick_it_was_recorded_at) {
    toy::Game g; g.lvl = level();
    const std::set<int> truth = projection(g, 0, 80);
    CHECK_EQ(truth.size(), size_t(17));                                  // the design: 8 units of room before the tight section, in both directions: ticks 32..48
    CHECK(!truth.empty() && *truth.begin() == 32 && *truth.rbegin() == 48);
    std::vector<std::set<int>> oldRule;
    for (int fp : {39, 40, 41}) {
        const auto on = measure(fp, true);
        CHECK_MSG(on.store.complete && on.store.records.size() == macro(fp).size(), "complete " + std::to_string(fp));
        const WindowRecord& w = on.store.records[0];
        const auto got = absolute(w, fp);
        // the whole window equals the exhaustive truth over the range that was tested
        CHECK_MSG(got == within(truth, fp + w.rangeLo, fp + w.rangeHi), "wave rule, recorded at " + std::to_string(fp));
        CHECK_MSG(got == truth, "the window does not depend on the recorded tick, " + std::to_string(fp));
        CHECK_EQ(w.headlineTicks(), 17);
        CHECK(w.status == Status::Exact && w.linked && !w.note.empty() && w.note.find("wave rule") != std::string::npos);
        // the old rule: 3 ticks, but a different 3 for every recorded tick (the number of the report depended on where the macro had been recorded)
        const auto off = measure(fp, false);
        const auto old = absolute(off.store.records[0], fp);
        CHECK_EQ(old.size(), size_t(3));
        CHECK(off.store.records[0].note.empty());
        oldRule.push_back(old);
    }
    CHECK(oldRule[0] != oldRule[1] && oldRule[1] != oldRule[2] && oldRule[0] != oldRule[2]);
}

TEST(every_pass_and_every_failure_of_the_wave_rule_is_a_real_run_of_the_recorded_partner_offset) {
    toy::Game g; g.lvl = level();
    for (int fp : {39, 40}) {
        const auto m = measure(fp, true);
        const WindowRecord& w = m.store.records[0];
        int moved = 0;
        for (const auto& s : w.samples) {
            const int p = fp + s.tau, r = kFirstRelease + s.partnerShift();
            if (s.partnerTau != kPartnerAsTau) { moved++; CHECK(s.partnerTau != s.tau); }   // only a partner that moved by its own offset is written down
            if (s.verdict == Verdict::Pass) CHECK_MSG(finishes(g, p, r), "pass at tau " + std::to_string(s.tau) + " partner " + std::to_string(s.partnerShift()));
            if (s.verdict == Verdict::Death) CHECK_MSG(!finishes(g, p, r), "failure at tau " + std::to_string(s.tau) + " partner " + std::to_string(s.partnerShift()));
        }
        CHECK(moved > 0);                                                // the rule really moved the partner by its own offset in some runs
        // and no offset that passes with ANY release is missing from the window (inside the tested range)
        for (int tau = w.rangeLo; tau <= w.rangeHi; tau++) {
            bool any = false;
            for (int r = fp + tau + 1; r <= 110 && !any; r++) any = finishes(g, fp + tau, r);
            CHECK_MSG(w.effective.contains(tau) == any, "baseline " + std::to_string(fp) + " tau " + std::to_string(tau));
        }
    }
}

TEST(every_click_between_two_slopes_is_measured_exactly_as_without_the_rule) {
    for (int fp : {40, 39}) {
        const auto on = measure(fp, true), off = measure(fp, false);
        CHECK(on.store.complete && off.store.complete && on.store.records.size() == off.store.records.size());
        for (size_t i = 1; i < on.store.records.size() && i < off.store.records.size(); i++)
            CHECK_MSG(sameRecord(on.store.records[i], off.store.records[i]), "baseline " + std::to_string(fp) + " input " + std::to_string(i));
        CHECK(!sameRecord(on.store.records[0], off.store.records[0]));   // the first press is the one that differs
    }
}

TEST(the_rule_costs_a_few_runs_only_a_run_that_died_before_the_partner_is_not_followed_by_the_others) {
    toy::Game g; g.lvl = level();
    for (int fp : {40, 39}) {
        const auto in = macro(fp);
        const auto b = buildBaseline(g, in);
        CHECK(b.ok);
        if (!b.ok) continue;
        InputSearch s(b.rec, in, 0, searchOptions(in, true));
        struct Seen { int tau, partner; bool screening; Verdict v; int death; };
        std::vector<Seen> seen;
        uint64_t ids = 1;
        while (auto q = s.next()) {
            auto list = s.trialInputs(*q);
            TrialRequest rq; rq.id = ids++;
            s.fillRequest(rq, *q, list);
            TrialReport rep;
            do { rep = g.runTrial(rq); } while (rep.pending);
            if (q->remove) { s.feedRemoval(rep); continue; }
            const Outcome o = judge(s.context(*q), rep);
            seen.push_back({q->tau, q->partnerTau == kPartnerSameAsTau ? q->tau : q->partnerTau, !q->confirm && !q->repeat, o.verdict, o.deathTick});
            s.feed(*q, o);
        }
        int offsets = 0, withMore = 0;
        std::map<int, int> perTau;
        for (size_t k = 0; k < seen.size(); k++) {
            if (!seen[k].screening) continue;
            perTau[seen[k].tau]++;
            if (k == 0 || !seen[k - 1].screening || seen[k - 1].tau != seen[k].tau) continue;
            // a second run of the same offset: the one before it must not have died before both partner clicks (it would have died the same way)
            const Seen& a = seen[k - 1];
            CHECK_MSG(!(a.v == Verdict::Death && in[1].tick + a.partner > a.death && in[1].tick + seen[k].partner > a.death), "tau " + std::to_string(a.tau));
        }
        for (const auto& [tau, n] : perTau) { offsets++; if (n > 1) withMore++; }
        CHECK(offsets >= 24);                                            // every offset of the scan range was looked at
        CHECK_MSG(withMore <= 6, "offsets with more than one run: " + std::to_string(withMore));   // only the few at the edge of the window need the second rounding
        // the window is found with about as many runs as before
        InputSearch plain(b.rec, in, 0, searchOptions(in, false));
        ids = 1000;
        uint32_t offTrials = 0;
        while (auto q = plain.next()) {
            auto list = plain.trialInputs(*q);
            TrialRequest rq; rq.id = ids++;
            plain.fillRequest(rq, *q, list);
            TrialReport rep;
            do { rep = g.runTrial(rq); } while (rep.pending);
            if (q->remove) { plain.feedRemoval(rep); continue; }
            plain.feed(*q, judge(plain.context(*q), rep));
            offTrials++;
        }
        CHECK_MSG(s.trials() <= plain.trials() + 14, "runs with the rule " + std::to_string(s.trials()) + ", without " + std::to_string(plain.trials()));
    }
}

TEST(a_game_that_cannot_say_the_mode_gets_no_wave_rule_and_the_result_says_so) {
    const auto m = measure(40, true, /*reportsMode=*/false);
    const auto& r = m.store;
    CHECK(r.complete && r.header.options.waveRule);                      // the setting that was asked for is what the options say
    bool said = false;
    for (const auto& n : r.notes) if (n.find("wave rule was not applied") != std::string::npos && n.find("mode") != std::string::npos) said = true;
    CHECK(said);
    const auto off = measure(40, false, false);
    CHECK_EQ(r.records.size(), off.store.records.size());
    for (size_t i = 0; i < r.records.size() && i < off.store.records.size(); i++) CHECK_MSG(sameRecord(r.records[i], off.store.records[i]), "input " + std::to_string(i));
}

TEST(a_click_in_a_mode_that_is_not_the_wave_is_not_touched_by_the_rule) {
    // the toy's physics is the same in every mode; the mode is only what the game REPORTS. In the ship (1) the rule must not apply.
    const auto ship = measure(40, true, true, /*startMode=*/1);
    const auto off = measure(40, false, true, 1);
    CHECK(ship.store.complete && off.store.complete);
    CHECK_EQ(ship.store.records.size(), off.store.records.size());
    for (size_t i = 0; i < ship.store.records.size() && i < off.store.records.size(); i++) CHECK_MSG(sameRecord(ship.store.records[i], off.store.records[i]), "input " + std::to_string(i));
    CHECK(ship.store.notes.empty());
}

TEST(the_strict_model_has_no_partner_to_move_so_the_option_is_recorded_as_off) {
    const auto strictOn = measure(40, true, true, 4, WindowModel::Strict);
    const auto strictOff = measure(40, false, true, 4, WindowModel::Strict);
    CHECK(strictOn.store.complete && !strictOn.store.header.options.waveRule);
    CHECK(strictOn.store.header.options == strictOff.store.header.options);
    for (size_t i = 0; i < strictOn.store.records.size() && i < strictOff.store.records.size(); i++) CHECK(sameRecord(strictOn.store.records[i], strictOff.store.records[i]));
    CHECK(measure(40, true).store.header.options.waveRule);              // linked + asked for: on
}

TEST(a_result_of_the_other_wave_setting_is_not_taken_over_when_resuming) {
    toy::Game g; g.lvl = level(); g.reportsMode = true;
    EngineOptions on; on.canaryEvery = 0; on.search.model = WindowModel::Linked; on.waveRule = true;
    EngineOptions off = on; off.waveRule = false;
    Engine first(g, macro(), on, hdr());
    first.run();
    CHECK(first.result().complete);
    {   // the same rule: finished windows are kept
        toy::Game g2; g2.lvl = level(); g2.reportsMode = true;
        Engine again(g2, macro(), on, hdr());
        again.resumeFrom(first.result());
        again.run();
        CHECK(again.result().complete && !again.result().notes.empty() && again.trials() < first.trials() / 3);
    }
    toy::Game g3; g3.lvl = level(); g3.reportsMode = true;
    Engine other(g3, macro(), off, hdr());
    other.resumeFrom(first.result());                                    // another measurement: nothing may be taken over
    other.run();
    CHECK(other.result().complete && other.result().notes.empty());
    CHECK(other.trials() > first.trials() / 3);
    CHECK(other.result().records[0].headlineTicks() == 3 && first.result().records[0].headlineTicks() == 17);
}

TEST(a_result_with_the_wave_rule_round_trips_is_canonical_and_old_files_are_read_unchanged) {
    const auto on = measure(39, true).store;
    bool anyPartner = false;
    for (const auto& w : on.records) for (const auto& s : w.samples) if (s.partnerTau != kPartnerAsTau) anyPartner = true;
    CHECK(anyPartner && on.header.options.waveRule);
    const auto bytes = serializeResult(on);
    CHECK_EQ(int(bytes[0]), int(kResultFormat));
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(on, back) && newFieldsEqual(on, back));                                          // every field, including the partner offset of every sample
    CHECK(back.header.options.waveRule);
    CHECK(serializeResult(back) == bytes);                               // canonical
    for (size_t n = 0; n < bytes.size(); n += (n < 300 ? 1 : 13)) CHECK_MSG(!parseResult(bytes.data(), n, back, err), "length " + std::to_string(n));
    // a file of format 3 (made without the rule) says nothing about it, which means: off, and every partner moved by the offset of its click
    const auto plain = measure(40, false).store;
    const auto old = serializeResult(plain, 3), cur = serializeResult(plain);
    CHECK(old[0] == 3 && old.size() < cur.size());
    CHECK_MSG(parseResult(old.data(), old.size(), back, err), err);
    CHECK(sameStore(plain, back) && !back.header.options.waveRule);
    CHECK(serializeResult(back) == serializeResult(beforeFormat6(plain)));   // written again: the current format
    // what cannot be true is rejected
    auto rejects = [&](ResultStore x, const char* what, const char* word) {
        const auto b = serializeResult(x);
        const bool bad = !parseResult(b.data(), b.size(), back, err);
        CHECK_MSG(bad && err.find(word) != std::string::npos, std::string(what) + " [" + err + "]");
    };
    size_t wr = 0, sr = 0;
    for (size_t i = 0; i < on.records.size() && !anyPartner; i++) (void)i;
    for (size_t i = 0; i < on.records.size(); i++)
        for (size_t k = 0; k < on.records[i].samples.size(); k++)
            if (on.records[i].samples[k].partnerTau != kPartnerAsTau) { wr = i; sr = k; i = on.records.size(); break; }
    { auto x = on; x.records[wr].samples[sr].partnerTau = x.records[wr].samples[sr].tau; rejects(x, "a partner offset spelled like \"the same\"", "partner offset"); }
    { auto x = on; x.records[wr].samples[sr].partnerTau = 20000; rejects(x, "an absurd partner offset", "partner offset"); }
    { auto x = on; x.header.options.windowModel = int(WindowModel::Strict); rejects(x, "the wave rule with the strict model", "wave rule"); }
}

TEST(the_exports_and_the_explanation_say_which_runs_moved_the_partner_by_its_own_offset) {
    const auto on = measure(40, true).store;
    const auto js = toJson(on);
    CHECK(js.find("\"waveRule\": true") != std::string::npos);
    CHECK(js.find("\"partnerTau\":") != std::string::npos);
    CHECK(js.find("wave rule: this turn is") != std::string::npos);      // the note of the window
    const auto plain = toJson(measure(40, false).store);
    CHECK(plain.find("\"waveRule\": false") != std::string::npos && plain.find("partnerTau") == std::string::npos);
    // ticksAfter of a failing run is counted from the partner click where it REALLY was (not from where an equal move would have put it)
    const auto m = measure(39, true);
    for (const auto& s : m.store.records[0].samples) {
        if (s.verdict != Verdict::Death || s.partnerTau == kPartnerAsTau) continue;
        const auto e = m.store.records[0].blockerAt(s.tau);
        CHECK_MSG(e.ticksAfter == s.deathTick - (kFirstRelease + s.partnerTau), "tau " + std::to_string(s.tau));
    }
}

// ---- the report itself -----------------------------------------------------------------------------------------------------------------------------------------------
// The level "unnamed 69", the first press (probe + windows of the two runs of the report). A toy wave that starts flat on a floor, with a corridor built from what the two
// runs showed about the first press and its release (heights in ticks of travel; the real wave climbs 4.8 units per tick):
//   * no press by tick 37: the wave runs into the first block and dies at tick 37 (the first run: every offset from +1 died at tick 37);
//   * a ceiling at height 29 that a press at tick 34 or earlier runs into (it died at tick 62-63 in every run);
//   * the apex: a release at tick 77 or later is a tick too late, a press at 35 needs the release at 75, a press at 36 or 37 the release at 76 (the run with +1: died at tick 76);
//   * the valley before the press at tick 101: a path ONE tick lower than the recorded one dies at tick 100 (the first run's -1 and -2).
// The three macros the two runs showed to finish are (37, 76), (36, 76) and (35, 75); (36, 75), (35, 74), (37, 77) and every other press died.
namespace report69 {
inline toy::Level level() {
    toy::Level l;
    l.wave = true; l.waveFloor = true; l.startMode = 4; l.endX = 256;
    l.corridor.assign(258, toy::Wall{-100, 100});
    l.corridor[38].lo = 1;
    for (int x = 30; x <= 64; x++) l.corridor[size_t(x)].hi = 29;
    for (int x = 65; x <= 76; x++) l.corridor[size_t(x)].hi = std::min(x - 35, 40);
    l.corridor[77].hi = 39;
    l.corridor[101].lo = 14;
    return l;
}
inline std::vector<InputEvent> macro(int firstPress) {
    return {press(firstPress, 0), release(76, 1), press(101, 2), release(126, 3), press(140, 4), release(154, 5), press(170, 6), release(192, 7)};
}
inline Measured run(int firstPress, bool waveRule) {
    toy::Game g;
    g.lvl = level();
    g.reportsMode = true;
    EngineOptions o;
    o.canaryEvery = 0;
    o.search.model = WindowModel::Linked;
    o.waveRule = waveRule;
    Engine e(g, macro(firstPress), o, hdr());
    e.run();
    return {e.result(), e.trials()};
}
}  // namespace report69

TEST(the_first_press_of_the_report_reads_1_from_tick_37_and_2_from_tick_36_with_the_old_rule_and_3_from_both_with_the_wave_rule) {
    // the toy reproduces what was measured: these are the finishing and the dying macros of the two runs
    toy::Game g; g.lvl = report69::level();
    auto finishes69 = [&](int p, int r) { auto in = report69::macro(p); in[1].tick = r; auto f = g.runFull(in); return !f.died && f.endTick >= 0; };
    for (auto pr : {std::pair{37, 76}, std::pair{36, 76}, std::pair{35, 75}}) CHECK_MSG(finishes69(pr.first, pr.second), "finishes " + std::to_string(pr.first));
    for (auto pr : {std::pair{36, 75}, std::pair{35, 74}, std::pair{34, 73}, std::pair{34, 74}, std::pair{33, 73}, std::pair{37, 77}, std::pair{38, 77}, std::pair{38, 78}})
        CHECK_MSG(!finishes69(pr.first, pr.second), "dies " + std::to_string(pr.first) + "," + std::to_string(pr.second));
    {   // the press at 37 dies at tick 100 when it is one tick early with an equal move, at tick 37 when it is late, at 76 when its release is late, at 63 / 62 when it is early
        auto f = [&](int p, int r) { auto in = report69::macro(p); in[1].tick = r; return g.runFull(in).deathTick; };
        CHECK_EQ(f(36, 75), 100); CHECK_EQ(f(35, 74), 100); CHECK_EQ(f(38, 77), 37); CHECK_EQ(f(37, 77), 76); CHECK_EQ(f(34, 74), 63); CHECK_EQ(f(33, 73), 62);
    }
    // the plain linked rule (0.4.5): 1 from tick 37, 2 from tick 36
    const auto a0 = report69::run(37, false), b0 = report69::run(36, false);
    CHECK(a0.store.complete && b0.store.complete);
    CHECK_EQ(a0.store.records[0].headlineTicks(), 1);
    CHECK_EQ(b0.store.records[0].headlineTicks(), 2);
    CHECK((absolute(a0.store.records[0], 37) == std::set<int>{37}));
    CHECK((absolute(b0.store.records[0], 36) == std::set<int>{35, 36}));
    // the wave rule: 3 from both, and the same three ticks
    const auto a1 = report69::run(37, true), b1 = report69::run(36, true);
    CHECK(a1.store.complete && b1.store.complete);
    CHECK_EQ(a1.store.records[0].headlineTicks(), 3);
    CHECK_EQ(b1.store.records[0].headlineTicks(), 3);
    CHECK((absolute(a1.store.records[0], 37) == std::set<int>{35, 36, 37}));
    CHECK((absolute(b1.store.records[0], 36) == std::set<int>{35, 36, 37}));
    CHECK(a1.store.records[0].status == Status::Exact && b1.store.records[0].status == Status::Exact);
    // the later clicks are between two slopes: measured as before
    for (size_t i = 1; i < a1.store.records.size(); i++) CHECK_MSG(sameRecord(a1.store.records[i], a0.store.records[i]), "input " + std::to_string(i));
}
