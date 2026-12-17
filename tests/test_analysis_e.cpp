// Phase E tests: the LINKED window model (an input and the next input of the same player move together) against the STRICT one of 0.4.0 (one input moves).
//
// The scenario is a toy WAVE: no ground, no jump; the player's height is the integral of the inputs (up one unit per tick while held, down one unit per tick
// otherwise). The level is a corridor around the recorded path, with sections that leave 5, 6, 1 and 8 units of room. This is the situation of the report that
// started the change: the clicks before a tight section all read 1 under the strict rule, because every later input stays where it was recorded.
//
// Where the numbers come from: kStrictExpect / kLinkedExpect below were produced by an independent re-implementation of the toy and of both rules
// (a Python script written before the library was run on this scenario), NOT by the library. The tests also compare every window with an exhaustive run.
#include <algorithm>
#include <map>
#include <random>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"
#include "wave_scenario.hpp"

using namespace gdfwr::fw;
using namespace th;
using namespace wavescn;

static IntervalSet P(std::vector<Interval> v) { return IntervalSet::fromPieces(std::move(v)); }
static ResultHeader hdr() { ResultHeader h; h.modVersion = "test"; h.macroHash = 7; return h; }

namespace {

bool survives(const toy::Game& g, const std::vector<InputEvent>& in) {
    auto f = g.runFull(in);
    return !f.died && f.endTick >= 0;
}

EngineOptions engineOptions(WindowModel m) {
    EngineOptions o;
    o.canaryEvery = 0;
    o.search.model = m;
    return o;
}

// Every window of the wave level, measured by the engine with the given model, against (1) an exhaustive run and (2) the independent tables.
void checkWave(WindowModel model, const int (*expect)[2]) {
    toy::Game g; g.lvl = waveLevel();
    const auto in = waveMacro();
    Engine e(g, in, engineOptions(model), hdr());
    e.run();
    const auto& r = e.result();
    CHECK(e.finished() && r.complete && r.abortCode.empty());
    CHECK_EQ(r.header.options.windowModel, int(model));
    CHECK_EQ(r.records.size(), in.size());
    CHECK_EQ(r.count(Status::Dead), 0);
    const bool linked = model == WindowModel::Linked;
    for (size_t i = 0; i < r.records.size() && i < in.size(); i++) {
        const WindowRecord& w = r.records[i];
        const std::string what = std::string(windowModelName(model)) + " edge " + std::to_string(i + 1) + " (tick " + std::to_string(in[i].tick) + ")";
        CHECK_MSG(w.status == Status::Exact || w.status == Status::AtLeast, what + " status " + statusName(w.status));
        CHECK_MSG(w.linked == (linked && i + 1 < in.size()), what + " linked flag");
        CHECK_MSG(w.partnerTick == (w.linked ? in[i + 1].tick : -1), what + " partner tick");
        // (1) the whole pass set equals an exhaustive run of the toy over the range that was tested
        IntervalSet truth;
        for (int tau = w.rangeLo; tau <= w.rangeHi; tau++) if (survives(g, shifted(in, i, linked && i + 1 < in.size(), tau))) truth.add(tau);
        CHECK_MSG(w.effective == truth, what + " pass set differs from the exhaustive run");
        // (2) the primary piece equals the independent model
        const auto pe = w.primaryEffective();
        CHECK_MSG(pe.has_value() && -pe->lo == expect[i][0] && pe->hi == expect[i][1], what + " primary piece");
        CHECK_MSG(w.headlineTicks() == 1 + expect[i][0] + expect[i][1], what + " headline " + std::to_string(w.headlineTicks()));
    }
}

}  // namespace

TEST(the_wave_toy_adds_up_the_inputs_so_one_late_click_leaves_an_offset) {
    toy::Game g; g.lvl = waveLevel();
    const auto in = waveMacro();
    th::Built b = buildBaseline(g, in);
    CHECK(b.ok);
    CHECK(b.ok && b.rec.endTick == kEnd - 1);
    const size_t edge = 3;                                           // the 4th edge: a release at tick 56, in the open (5 units of room)
    // ONE moved edge: the path is off by 2 * tau from then on and every later input stays where it was, so the run is fine here but dies on entering the tight
    // section (x = 280 .. 391, room 1 below and 0 above: the step of tick 279 lands on x = 280) about 220 ticks later: that is the whole reason a strict window
    // reads 1 in front of a tight section
    for (int tau : {-2, -1, 1, 2}) {
        auto f = g.runFull(shifted(in, edge, false, tau));
        CHECK_MSG(f.died && f.deathTick == 279, "strict tau " + std::to_string(tau) + " died at " + std::to_string(f.deathTick));
        CHECK_MSG(f.hashes.size() == 280 && f.hashes[279] != b.rec.hashes[279], "the state is still off just before the tight section");
    }
    // the edge AND the next edge: the path returns to the recorded one after the second of them
    for (int tau : {-2, -1, 1, 2}) {
        auto f = g.runFull(shifted(in, edge, true, tau));
        CHECK(!f.died && f.endTick == kEnd - 1);
        const int last = lastChangedTickLinked(in, edge, edge + 1, tau);
        CHECK_EQ(last, in[edge + 1].tick + std::max(0, tau));
        bool same = f.hashes.size() == b.rec.hashes.size();
        for (int t = last + 1; same && t < int(f.hashes.size()); t++) same = f.hashes[size_t(t)] == b.rec.hashes[size_t(t)];
        CHECK_MSG(same, "linked tau " + std::to_string(tau) + ": the state is the baseline's again after tick " + std::to_string(last));
        bool differs = false;                                        // ... and between the two moved edges it really was different
        for (int t = std::min(in[edge].tick, in[edge].tick + tau) + 1; t <= last && t < int(f.hashes.size()); t++) differs = differs || f.hashes[size_t(t)] != b.rec.hashes[size_t(t)];
        CHECK_MSG(differs, "linked tau " + std::to_string(tau) + " changed nothing");
    }
}

TEST(strict_reads_the_tightest_place_later_in_the_level_linked_reads_the_room_of_the_click) {
    checkWave(WindowModel::Strict, kStrictExpect);
    checkWave(WindowModel::Linked, kLinkedExpect);
}

TEST(the_strict_numbers_of_the_report_are_a_staircase_that_the_linked_rule_does_not_have) {
    toy::Game g; g.lvl = waveLevel();
    const auto in = waveMacro();
    Engine es(g, in, engineOptions(WindowModel::Strict), hdr());
    es.run();
    toy::Game g2; g2.lvl = waveLevel();
    Engine el(g2, in, engineOptions(WindowModel::Linked), hdr());
    el.run();
    int strictOnes = 0;
    for (size_t i = 0; i < 27; i++) {                                // every edge before the tight section (the last of them, edge 27, is inside it)
        CHECK_EQ(es.result().records[i].headlineTicks(), 1);
        strictOnes++;
        if (i < 19) CHECK(el.result().records[i].headlineTicks() >= 4);   // in the open the linked rule reads what the click has: 5 or 7 (edge 19 touches the tight section)
    }
    CHECK_EQ(strictOnes, 27);
    CHECK_EQ(el.result().records[0].headlineTicks(), 5);
    CHECK_EQ(el.result().records[11].headlineTicks(), 7);
    // inside the tight section both rules read 1: the click really is frame perfect there
    for (size_t i = 19; i < 27; i++) { CHECK_EQ(el.result().records[i].headlineTicks(), 1); CHECK_EQ(es.result().records[i].headlineTicks(), 1); }
    // the last input has no partner: both rules measure it the same way
    CHECK_EQ(el.result().records[38].headlineTicks(), es.result().records[38].headlineTicks());
    CHECK(!el.result().records[38].linked && el.result().records[37].linked);
}

// ---- who moves along with whom ------------------------------------------------------------------------------------------------------------------
namespace {
// two players, interleaved: player 1 presses at 100 / 130 and releases at 110 / 140, player 2 presses at 105 / 135 and releases at 112 (seq = position)
std::vector<InputEvent> twoPlayers() {
    return {InputEvent{100, 0, Edge::Press, 0}, InputEvent{105, 1, Edge::Press, 1},   InputEvent{110, 0, Edge::Release, 2}, InputEvent{112, 1, Edge::Release, 3},
            InputEvent{130, 0, Edge::Press, 4}, InputEvent{135, 1, Edge::Press, 5},   InputEvent{140, 0, Edge::Release, 6}};
}
// The offsets at which input i and its partner p may move together without crossing a neighbour of the same player or the start of the level
// (written here, independently of the library).
std::pair<int, int> allowedRange(const std::vector<InputEvent>& in, size_t i, size_t p) {
    int lo = -in[i].tick, hi = 1 << 20;
    for (size_t j = 0; j < in.size(); j++) {
        if (in[j].player != in[i].player || j == i || j == p) continue;
        if (j < i) lo = std::max(lo, in[j].tick + 1 - in[i].tick);
        if (j > p) hi = std::min(hi, in[j].tick - 1 - in[p].tick);
    }
    return {lo, hi};
}
}  // namespace

TEST(the_partner_of_an_input_is_the_next_input_of_the_same_player) {
    const auto in = twoPlayers();
    const size_t expect[7] = {2, 3, 4, 5, 6, kNoInput, kNoInput};     // the other player's inputs in between do not matter
    for (size_t i = 0; i < in.size(); i++) CHECK_EQ(linkedPartner(in, i), expect[i]);
    // an input that never moves along (the synthetic last release of a macro that ends while holding) is no partner, and only that one is affected
    CHECK_EQ(linkedPartner(in, 4, {6}), kNoInput);
    CHECK_EQ(linkedPartner(in, 0, {6}), size_t(2));
    CHECK_EQ(linkedPartner(in, 0, {2}), kNoInput);
    CHECK_EQ(linkedPartner(in, 1, {2}), size_t(3));
}

TEST(a_linked_move_shifts_exactly_the_two_inputs_and_keeps_the_order_of_every_player) {
    const auto in = twoPlayers();
    int moves = 0;
    for (size_t i = 0; i < in.size(); i++) {
        const size_t p = linkedPartner(in, i);
        if (p == kNoInput) continue;
        CHECK(movedLinkedInputs(in, i, p, 0) == in);
        const auto [lo, hi] = allowedRange(in, i, p);
        for (int tau = std::max(lo, -12); tau <= std::min(hi, 12); tau++) {
            const auto m = movedLinkedInputs(in, i, p, tau);
            moves++;
            CHECK_EQ(m.size(), in.size());
            for (size_t k = 1; k < m.size(); k++) CHECK(m[k - 1].tick <= m[k].tick);
            std::map<uint32_t, int> tickOf;                                    // every input is there once, only the two moved ones changed, by exactly tau
            for (const auto& e : m) tickOf[e.seq] = e.tick;
            CHECK_EQ(tickOf.size(), in.size());
            for (const auto& e : in) CHECK_MSG(tickOf[e.seq] == e.tick + ((e.seq == in[i].seq || e.seq == in[p].seq) ? tau : 0), "input " + std::to_string(e.seq) + " tau " + std::to_string(tau));
            for (uint8_t pl = 0; pl < 2; pl++) {                               // each player's own order is the recorded one, strictly later each time
                std::vector<uint32_t> before, after;
                for (const auto& e : in) if (e.player == pl) before.push_back(e.seq);
                int prev = -1;
                for (const auto& e : m) if (e.player == pl) { after.push_back(e.seq); CHECK(e.tick > prev); prev = e.tick; }
                CHECK(before == after);
            }
            CHECK_EQ(lastChangedTickLinked(in, i, p, tau), in[p].tick + std::max(0, tau));   // after the later of the two old / new ticks of the pair the list is the recorded one again
        }
    }
    CHECK(moves > 100);
}

// ---- limits -----------------------------------------------------------------------------------------------------------------------------------
namespace {
struct CubeRow {
    size_t input;
    int sLo, sHi; Limit sEarly, sLate;                 // strict: the whole window (nothing blocks anything on this level) and why it stops
    int lLo, lHi; Limit lEarly, lLate;                 // linked
    bool linked; int partnerTick;
};
}  // namespace

TEST(linked_limits_come_from_the_neighbours_of_the_pair_not_of_the_click) {
    toy::Game g; g.lvl.endX = 500;                     // no obstacle at all: every offset passes, so a window is exactly the room between the neighbours
    const std::vector<InputEvent> in = {press(100, 0), release(110, 1), press(130, 2), release(140, 3), press(170, 4), release(180, 5)};
    auto b = buildBaseline(g, in);
    CHECK(b.ok && b.rec.endTick == 499);
    const CubeRow rows[] = {
        //  in  strict window       strict limits                    linked window           linked limits                     linked, partner
        {0, -60,  9, Limit::RangeCap,  Limit::Neighbour,  -60, 19, Limit::RangeCap,  Limit::Neighbour, true, 110},
        {1,  -9, 19, Limit::Neighbour, Limit::Neighbour,   -9,  9, Limit::Neighbour, Limit::Neighbour, true, 130},
        {2, -19,  9, Limit::Neighbour, Limit::Neighbour,  -19, 29, Limit::Neighbour, Limit::Neighbour, true, 140},
        {3,  -9, 29, Limit::Neighbour, Limit::Neighbour,   -9,  9, Limit::Neighbour, Limit::Neighbour, true, 170},
        {4, -29,  9, Limit::Neighbour, Limit::Neighbour,  -29, 60, Limit::Neighbour, Limit::RangeCap,  true, 180},
        {5,  -9, 60, Limit::Neighbour, Limit::RangeCap,    -9, 60, Limit::Neighbour, Limit::RangeCap,  false, -1},   // the last input has no partner: measured strictly in both models
    };
    uint64_t ids = 1;
    for (const auto& row : rows) {
        for (int linkedModel = 0; linkedModel < 2; linkedModel++) {
            SearchOptions so;
            so.model = linkedModel ? WindowModel::Linked : WindowModel::Strict;
            const std::string what = std::string(windowModelName(so.model)) + " input " + std::to_string(row.input);
            const auto w = runSearch(g, b.rec, in, row.input, so, ids);
            const int lo = linkedModel ? row.lLo : row.sLo, hi = linkedModel ? row.lHi : row.sHi;
            const Limit early = linkedModel ? row.lEarly : row.sEarly, late = linkedModel ? row.lLate : row.sLate;
            CHECK_MSG(w.effective == P({{lo, hi}}), what + " window");
            CHECK_MSG(w.limitEarly == early && w.limitLate == late, what + " limits " + limitName(w.limitEarly) + " / " + limitName(w.limitLate));
            CHECK_MSG(w.status == Status::AtLeast, what + " status");
            CHECK_MSG(w.rangeLo == lo && w.rangeHi == hi, what + " tested range");
            const bool linked = linkedModel && row.linked;
            CHECK_MSG(w.linked == linked && w.partnerTick == (linked ? row.partnerTick : -1), what + " partner");
            // the same windows by exhaustive runs (all of them pass: nothing can kill the player here)
            IntervalSet all;
            for (int tau = lo; tau <= hi; tau++) if (survives(g, shifted(in, row.input, linked, tau))) all.add(tau);
            CHECK_MSG(all == w.effective, what + " exhaustive run");
        }
    }
    // an end that was never tested says so: the offset beyond a neighbour is not a failure that was seen
    SearchOptions linkedOpt; linkedOpt.model = WindowModel::Linked;
    const auto w2 = runSearch(g, b.rec, in, 2, linkedOpt, ids);
    CHECK(!w2.blockerAt(30).tested && !w2.blockerAt(-20).tested);
    CHECK(w2.blockerAt(29).tested && w2.blockerAt(29).verdict == Verdict::Pass);
}

TEST(the_pair_of_a_player_is_limited_by_that_players_neighbours_only) {
    toy::Game g; g.lvl = spikeLevel();
    auto base = buildBaseline(g, oneJump()); CHECK(base.ok && base.rec.endTick == 299);   // the baseline only supplies the end of the level here
    const std::vector<InputEvent> in = {InputEvent{100, 0, Edge::Press, 0},   InputEvent{101, 1, Edge::Press, 1},   InputEvent{140, 0, Edge::Release, 2}, InputEvent{152, 1, Edge::Release, 3},
                                        InputEvent{200, 0, Edge::Press, 4},   InputEvent{205, 1, Edge::Press, 5},   InputEvent{230, 0, Edge::Release, 6}, InputEvent{240, 1, Edge::Release, 7}};
    struct Row { size_t input, partner; int sEarly, sLate, lEarly, lLate; };
    const Row rows[] = {
        // strict reach  linked reach (the pair moves; the partner of the press at 100 is its own release at 140, not the other player's press at 101)
        {0, 2,          -60, 39,      -60, 59},
        {1, 3,          -60, 50,      -60, 52},
        {2, 4,          -39, 59,      -39, 29},
        {3, 5,          -50, 52,      -50, 34},
        {4, 6,          -59, 29,      -59, 60},
        {5, 7,          -52, 34,      -52, 59},
        {6, kNoInput,   -29, 60,      -29, 60},        // the last input of a player: no partner, the same in both models
        {7, kNoInput,   -34, 59,      -34, 59},
    };
    for (const auto& r : rows) {
        SearchOptions strict, linked; linked.model = WindowModel::Linked;
        InputSearch s(base.rec, in, r.input, strict), l(base.rec, in, r.input, linked);
        const std::string what = "input " + std::to_string(r.input);
        CHECK_MSG(s.partner() == kNoInput, what + " strict has no partner");
        CHECK_MSG(l.partner() == r.partner, what + " linked partner");
        CHECK_MSG(s.reachEarly() == r.sEarly && s.reachLate() == r.sLate, what + " strict reach " + std::to_string(s.reachEarly()) + " / " + std::to_string(s.reachLate()));
        CHECK_MSG(l.reachEarly() == r.lEarly && l.reachLate() == r.lLate, what + " linked reach " + std::to_string(l.reachEarly()) + " / " + std::to_string(l.reachLate()));
    }
}

TEST(an_input_that_is_replayed_but_not_measured_is_never_a_partner) {
    const std::vector<InputEvent> in = {press(100, 0), release(110, 1), press(200, 2), release(210, 3)};   // seq 3 plays the synthetic last release
    for (int skip = 0; skip < 2; skip++) {
        toy::Game g; g.lvl.endX = 400;
        EngineOptions o = engineOptions(WindowModel::Linked);
        o.pruneDead = false;                                              // nothing can kill the player here: every click would be "dead"
        if (skip) o.skipSeqs = {3};
        Engine e(g, in, o, hdr());
        e.run();
        const auto& r = e.result();
        CHECK(e.finished() && r.complete && r.abortCode.empty());
        CHECK_EQ(r.records.size(), skip ? size_t(3) : size_t(4));
        const WindowRecord* rel = r.find(1);
        CHECK(rel != nullptr && rel->linked && rel->partnerTick == 200);  // the release before the last press moves with that press in both cases
        const WindowRecord* press3 = r.find(2);
        CHECK(press3 != nullptr);
        if (press3) {
            CHECK_EQ(press3->linked, !skip);
            CHECK_EQ(press3->partnerTick, skip ? -1 : 210);
            // without a partner the press still may not cross the (replayed) release after it; with it, the pair has the whole rest of the level up to the cap
            CHECK_EQ(press3->rangeHi, skip ? 9 : 60);
            CHECK(press3->limitLate == (skip ? Limit::Neighbour : Limit::RangeCap));
        }
    }
}

// ---- two clicks that were too close to move apart, and what the exhaustive run says on random levels ------------------------------------------
namespace {
struct RandomCase { toy::Level lvl; std::vector<InputEvent> in; };

// Deterministic pseudo-random cube levels (spikes, sometimes an orb and a pad) with a macro of two or three jumps that survives them.
std::vector<RandomCase> randomCases(int want) {
    std::mt19937 rng(20261207);
    auto pick = [&](int lo, int hi) { return lo + int(rng() % unsigned(hi - lo + 1)); };
    std::vector<RandomCase> out;
    for (int attempt = 0; attempt < 5000 && int(out.size()) < want; attempt++) {
        RandomCase c;
        c.lvl.endX = 330;
        int x = pick(60, 90);
        uint32_t seq = 0;
        const int n = pick(2, 3);
        for (int k = 0; k < n; k++) {
            c.lvl.spikes.push_back({x, pick(0, 2), pick(8, 30)});
            const int p = x - 8 + pick(-2, 2), dur = pick(3, 26);          // a hold longer than the jump re-jumps on landing: releases matter too
            c.in.push_back(press(p, seq++));
            c.in.push_back(release(p + dur, seq++));
            x += pick(45, 75);
        }
        if (pick(0, 2) == 0) c.lvl.orbs.push_back({pick(90, 250), pick(2, 9)});
        if (pick(0, 4) == 0) c.lvl.pads.push_back({pick(200, 280), pick(2, 6)});
        toy::Game g; g.lvl = c.lvl;
        if (!buildBaseline(g, c.in).ok) continue;                           // keep only macros whose recorded run is alive to the end
        out.push_back(std::move(c));
    }
    return out;
}
// The pass set over [lo, hi] by exhaustive runs of the toy: alive at the end and the same route events as the baseline.
IntervalSet truthOver(const toy::Game& g, const BaselineRecord& base, const std::vector<InputEvent>& in, size_t i, bool linked, int lo, int hi) {
    IntervalSet s;
    for (int tau = lo; tau <= hi; tau++) {
        const auto f = g.runFull(shifted(in, i, linked, tau));
        if (!f.died && f.endTick >= 0 && compareRoutes(base.route, f.route, RouteCheck::Complete).equal) s.add(tau);
    }
    return s;
}
}  // namespace

TEST(both_models_equal_an_exhaustive_run_on_random_levels) {
    const auto cases = randomCases(14);
    CHECK(cases.size() >= 12);
    int compared = 0, limited = 0, withIslands = 0, different = 0;
    for (size_t ci = 0; ci < cases.size(); ci++) {
        const auto& c = cases[ci];
        std::vector<IntervalSet> strictSets(c.in.size());
        for (WindowModel model : {WindowModel::Strict, WindowModel::Linked}) {
            toy::Game g; g.lvl = c.lvl;
            EngineOptions o = engineOptions(model);
            o.pruneDead = false;                                            // measure every click, also those the level does not need
            Engine e(g, c.in, o, hdr());
            e.run();
            const auto& r = e.result();
            const std::string cname = "case " + std::to_string(ci) + " " + windowModelName(model);
            CHECK_MSG(e.finished() && r.complete && r.abortCode.empty() && e.baseline() != nullptr, cname + " did not finish: " + r.abortCode);
            if (!e.baseline()) continue;
            CHECK_EQ(r.records.size(), c.in.size());
            const bool linked = model == WindowModel::Linked;
            for (const auto& w : r.records) {
                const std::string what = cname + " input " + std::to_string(w.input) + " (tick " + std::to_string(w.tick) + ")";
                CHECK_MSG(w.status == Status::Exact || w.status == Status::AtLeast, what + " status " + statusName(w.status));
                if (w.status != Status::Exact && w.status != Status::AtLeast) continue;
                const bool hasPartner = linked && size_t(w.input) + 1 < c.in.size();
                CHECK_MSG(w.linked == hasPartner && w.partnerTick == (hasPartner ? c.in[size_t(w.input) + 1].tick : -1), what + " partner");
                const IntervalSet truth = truthOver(g, *e.baseline(), c.in, w.input, hasPartner, w.rangeLo, w.rangeHi);
                CHECK_MSG(w.effective == truth, what + " pass set differs from the exhaustive run");
                compared++;
                if (w.status == Status::AtLeast) limited++;
                if (w.effective.pieceCount() > 1) withIslands++;
                if (!linked) strictSets[w.input] = w.effective;
                else if (!(w.effective == strictSets[w.input])) different++;
            }
        }
    }
    // the numbers below belong to the fixed seed of randomCases(); they only make sure the comparison above was not empty and met the interesting situations
    CHECK(compared >= 120);
    CHECK(limited > 10 && limited < compared);                              // some windows touch a limit, many do not
    CHECK(withIslands >= 5);                                                // windows with islands (a pass, a failure, a pass again)
    CHECK(different >= 20);                                                 // the two models really measure different things on many clicks
}

// ---- what ended a window -----------------------------------------------------------------------------------------------------------------------
TEST(a_window_that_ends_at_a_death_far_ahead_says_so_and_one_that_ends_at_the_click_does_not) {
    const auto in = waveMacro();
    for (WindowModel model : {WindowModel::Strict, WindowModel::Linked}) {
        toy::Game g; g.lvl = waveLevel();
        Engine e(g, in, engineOptions(model), hdr());
        e.run();
        CHECK(e.result().complete);
        const bool linked = model == WindowModel::Linked;
        const int (*expect)[2] = linked ? kLinkedExpect : kStrictExpect;
        int ends = 0;
        for (size_t i = 0; i < in.size(); i++) {
            const WindowRecord& w = e.result().records[i];
            const bool partner = linked && i + 1 < in.size();
            for (int side = 0; side < 2; side++) {
                const EdgeBlocker b = side == 0 ? w.headlineBlockerEarly() : w.headlineBlockerLate();
                const std::string what = std::string(windowModelName(model)) + " edge " + std::to_string(i + 1) + (side == 0 ? " early" : " late");
                CHECK_MSG(b.tested, what + " end was tested");
                if (!b.tested) continue;
                CHECK_MSG(b.tau == (side == 0 ? -expect[i][0] - 1 : expect[i][1] + 1), what + " offset " + std::to_string(b.tau));   // the first offset outside the window
                const auto f = g.runFull(shifted(in, i, partner, b.tau));                        // what really happens there
                CHECK_MSG(f.died && b.verdict == Verdict::Death && b.deathTick == f.deathTick, what + " death tick " + std::to_string(b.deathTick) + " vs " + std::to_string(f.deathTick));
                const int lastActs = (partner ? in[i + 1].tick : in[i].tick) + b.tau;            // when the last moved input acts in that run
                CHECK_MSG(b.ticksAfter == f.deathTick - lastActs, what + " ticks after " + std::to_string(b.ticksAfter));
                CHECK_MSG(b.later == (b.ticksAfter > kLaterLimitTicks), what + " later flag");
                ends++;
            }
        }
        CHECK_EQ(ends, int(2 * in.size()));
    }
    // the first click, in the open: strict ends at the tight place 265 ticks ahead on both sides, linked ends where the click itself pushes the player into the wall
    toy::Game g1; g1.lvl = waveLevel();
    Engine es(g1, in, engineOptions(WindowModel::Strict), hdr());
    es.run();
    CHECK(es.result().records[0].headlineBlockerEarly().later && es.result().records[0].headlineBlockerLate().later);
    CHECK_EQ(es.result().records[0].headlineBlockerEarly().deathTick, 279);
    toy::Game g2; g2.lvl = waveLevel();
    Engine el(g2, in, engineOptions(WindowModel::Linked), hdr());
    el.run();
    CHECK(!el.result().records[0].headlineBlockerEarly().later && !el.result().records[0].headlineBlockerLate().later);
    CHECK(el.result().records[0].headlineBlockerEarly().ticksAfter < 0 && el.result().records[0].headlineBlockerLate().ticksAfter < 0);   // before the partner acts
    // a click that is frame perfect because the level is tight right there ends at a death close to it, in both models
    for (const Engine* x : {&es, &el}) {
        const WindowRecord& w = x->result().records[22];                                      // an edge inside the tight section
        CHECK(!w.headlineBlockerEarly().later && !w.headlineBlockerLate().later);
    }
}

TEST(a_result_of_the_other_window_model_is_not_taken_over_when_resuming) {
    const auto in = waveMacro();
    toy::Game g; g.lvl = waveLevel();
    Engine strict(g, in, engineOptions(WindowModel::Strict), hdr());
    strict.run();
    CHECK(strict.result().complete);
    {   // the same model: the finished windows are kept
        toy::Game g2; g2.lvl = waveLevel();
        Engine again(g2, in, engineOptions(WindowModel::Strict), hdr());
        again.resumeFrom(strict.result());
        again.run();
        CHECK(again.result().complete && !again.result().notes.empty());
        CHECK(again.trials() < strict.trials() / 3);
        for (size_t i = 0; i < in.size(); i++) CHECK(again.result().records[i].effective == strict.result().records[i].effective);
    }
    {   // the other model is another measurement: nothing is taken over, and the numbers are the linked ones
        toy::Game g3; g3.lvl = waveLevel();
        Engine other(g3, in, engineOptions(WindowModel::Linked), hdr());
        other.resumeFrom(strict.result());
        other.run();
        CHECK(other.result().complete && other.result().notes.empty());
        CHECK_EQ(other.result().header.options.windowModel, int(WindowModel::Linked));
        CHECK_EQ(other.result().records[0].headlineTicks(), 5);               // strict said 1
        CHECK_EQ(strict.result().records[0].headlineTicks(), 1);
        for (size_t i = 0; i + 1 < in.size(); i++) CHECK(other.result().records[i].linked);
    }
}

// ---- a press that waits in the buffer ----------------------------------------------------------------------------------------------------------
TEST(a_press_that_waits_in_the_buffer_is_measured_on_its_own_even_when_the_model_is_linked) {
    // A cube that holds through the landing: the press at 115 is made in the air, waits, and acts when the player lands (tick 119). Its release is at 130 and
    // the next press at 132, so the pair (press, release) could be moved by one tick at most - far less than the 4 ticks to the place where the press acts.
    toy::Game g0; g0.lvl.endX = 300; g0.lvl.spikes = {{128, 2, 30}};
    const std::vector<InputEvent> in = {press(100, 0), release(108, 1), press(115, 2), release(130, 3), press(132, 4), release(135, 5)};
    auto base = buildBaseline(g0, in);
    CHECK(base.ok);

    uint64_t ids = 1;
    SearchOptions strictOpt, linkedOpt;
    strictOpt.physics = linkedOpt.physics = true;
    linkedOpt.model = WindowModel::Linked;
    const WindowRecord s = runSearch(g0, base.rec, in, 2, strictOpt, ids);
    const WindowRecord l = runSearch(g0, base.rec, in, 2, linkedOpt, ids);
    CHECK(s.status == Status::AtLeast && s.rawBasis == RawBasis::Counterfactual && s.rawOrigin == 4);
    CHECK_EQ(s.headlineTicks(), 6);
    CHECK(s.note.empty() && !s.linked);
    // the same measurement as the strict one, and the record says that this press was not moved together with its release
    CHECK(!l.linked && l.partnerTick == -1);
    CHECK(l.effective == s.effective && l.raw == s.raw && l.rawOrigin == 4 && l.rawBasis == RawBasis::Counterfactual);
    CHECK_EQ(l.headlineTicks(), 6);
    CHECK(l.limitEarly == s.limitEarly && l.limitLate == s.limitLate && l.rangeLo == s.rangeLo && l.rangeHi == s.rangeHi);
    CHECK_MSG(l.note.find("waits 4 ticks in the buffer") != std::string::npos && l.note.find("on its own") != std::string::npos, l.note);
    CHECK(l.effective == truthOver(g0, base.rec, in, 2, false, l.rangeLo, l.rangeHi));

    // the search object itself: the partner is there until the comparison run has been looked at
    {
        InputSearch sr(base.rec, in, 2, linkedOpt);
        CHECK_EQ(sr.partner(), size_t(3));
        CHECK_EQ(sr.reachLate(), 1);                                      // the pair may move one tick later: the press at 132 is in the way
        const auto q = sr.next();
        CHECK(q && q->remove);
        auto list = sr.trialInputs(*q);
        TrialRequest rq; rq.id = ids++;
        sr.fillRequest(rq, *q, list);
        TrialReport rep;
        do { rep = g0.runTrial(rq); } while (rep.pending);
        CHECK(rq.physTo >= 115 + 9 + 1);                                  // the comparison run covers the place where the press acts and the whole reach of the press alone
        sr.feedRemoval(rep);
        CHECK_EQ(sr.partner(), kNoInput);
        CHECK_EQ(sr.reachLate(), 14);                                     // alone it may move up to the tick before its release
    }

    // presses that act at once and releases stay linked; the release before the buffered press moves along with it
    for (WindowModel model : {WindowModel::Strict, WindowModel::Linked}) {
        toy::Game g; g.lvl = g0.lvl;
        EngineOptions o = engineOptions(model);
        Engine e(g, in, o, hdr());
        e.run();
        const auto& r = e.result();
        CHECK(r.complete && r.records.size() == 6);
        if (!r.complete || r.records.size() != 6) continue;
        const bool linked = model == WindowModel::Linked;
        CHECK_EQ(r.records[0].linked, linked);                            // the first press acts at once
        CHECK_EQ(r.records[1].linked, linked);
        CHECK_EQ(r.records[1].partnerTick, linked ? 115 : -1);
        CHECK(!r.records[2].linked);                                      // the buffered one: never linked
        CHECK_EQ(r.records[2].headlineTicks(), 6);                        // ... and it keeps its number in both models
        CHECK_EQ(r.records[3].linked, linked);
        CHECK_EQ(r.records[3].partnerTick, linked ? 132 : -1);
    }
}

// ---- how the end of a window is described: hand-built records, so that every number is known in advance --------------------------------------------------
static SampleRec handSample(int tau, Verdict v, int death = -1) {
    SampleRec s;
    s.tau = int16_t(tau);
    s.verdict = v;
    s.deathTick = death;
    if (v == Verdict::Pass) s.proof = PassProof::Completed;
    return s;
}

TEST(a_death_ends_a_window_far_later_only_beyond_the_limit_counted_from_the_last_moved_input) {
    WindowRecord w;                                     // a press at tick 100 whose partner (its release) is at tick 130
    w.tick = 100; w.linked = true; w.partnerTick = 130;
    w.samples.push_back(handSample(3, Verdict::Death, 133 + kLaterLimitTicks));         // the partner acts at 133: a death exactly kLaterLimitTicks later is still near
    w.samples.push_back(handSample(4, Verdict::Death, 134 + kLaterLimitTicks + 1));     // one tick more is far
    w.samples.push_back(handSample(-2, Verdict::Death, 128 + 5));                       // the partner acts at 128
    w.samples.push_back(handSample(-3, Verdict::Pass));
    const EdgeBlocker a = w.blockerAt(3), b = w.blockerAt(4), c = w.blockerAt(-2), d = w.blockerAt(-3);
    CHECK(a.tested && a.verdict == Verdict::Death && a.tau == 3 && a.deathTick == 133 + kLaterLimitTicks);
    CHECK_EQ(a.ticksAfter, kLaterLimitTicks);
    CHECK(!a.later);
    CHECK_EQ(b.ticksAfter, kLaterLimitTicks + 1);
    CHECK(b.later);
    CHECK_EQ(c.ticksAfter, 5);
    CHECK(!c.later);
    CHECK(d.tested && d.verdict == Verdict::Pass && d.deathTick == -1 && !d.later);
    CHECK(!w.blockerAt(9).tested && !w.blockerAt(9).later);
    // the same samples for an input that moved alone: counted from the input itself (tick 100), not from a partner
    w.linked = false; w.partnerTick = -1;
    CHECK_EQ(w.blockerAt(3).ticksAfter, 133 + kLaterLimitTicks - 103);
    CHECK(w.blockerAt(3).later);
    CHECK_EQ(w.blockerAt(-2).ticksAfter, 133 - 98);
    CHECK(!w.blockerAt(-2).later);
}

TEST(the_ends_of_the_headline_window_of_a_press_that_waits_are_counted_from_its_action_time) {
    // the recorded press (tick 100) acts at tick 104: offsets up to +4 all act at 104 (they wait in the buffer), later ones act at once.
    // Effective window -8..+5; raw window 0..1, counted from the action time (offsets +4..+5).
    WindowRecord w;
    w.tick = 100; w.status = Status::Exact;
    w.effective = P({{-8, 5}});
    w.raw = P({{0, 1}});
    w.rawBasis = RawBasis::Counterfactual; w.rawOrigin = 4;
    for (int tau = -8; tau <= 5; tau++) w.samples.push_back(handSample(tau, Verdict::Pass));
    w.samples.push_back(handSample(-9, Verdict::Death, 150));
    w.samples.push_back(handSample(6, Verdict::Death, 500));
    const EdgeBlocker late = w.headlineBlockerLate(), early = w.headlineBlockerEarly();
    CHECK(late.tested && late.tau == 6 && late.verdict == Verdict::Death && late.deathTick == 500);
    CHECK_EQ(late.ticksAfter, 500 - 106);
    CHECK(late.later);
    CHECK(early.tested && early.tau == 3 && early.verdict == Verdict::Pass);        // the early end of the raw window is where an earlier press starts to wait: nothing failed there
    CHECK_EQ(w.headlineTicks(), 2);
    // when the raw window could not be resolved the effective window is used, counted from the recorded tick
    WindowRecord u = w;
    u.rawBasis = RawBasis::Unresolved; u.raw = IntervalSet{};
    CHECK(u.headlineBlockerEarly().tau == -9 && u.headlineBlockerEarly().verdict == Verdict::Death && !u.headlineBlockerEarly().later);
    CHECK_EQ(u.headlineBlockerEarly().ticksAfter, 150 - (100 - 9));
    CHECK(u.headlineBlockerLate().tau == 6 && u.headlineBlockerLate().later);
}
