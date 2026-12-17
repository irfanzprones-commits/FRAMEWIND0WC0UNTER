// Phase B tests: the window search. Every expectation is either derived by hand from the physics of the toy (documented next to it) or computed by an
// exhaustive oracle that runs the toy for every offset; none of them is copied out of the code under test.
#include <map>

#include "analysis_helpers.hpp"
#include "check.hpp"

using namespace gdfwr::fw;
using namespace th;

static IntervalSet P(std::vector<Interval> v) { return IntervalSet::fromPieces(std::move(v)); }
static const SampleRec* sample(const WindowRecord& w, int tau) { for (const auto& s : w.samples) if (s.tau == tau) return &s; return nullptr; }

// ---- the plain case --------------------------------------------------------------------------------------------------------------------------
TEST(search_matches_the_oracle_on_a_simple_jump) {
    toy::Game g; g.lvl = spikeLevel();
    auto in = oneJump();                                   // press 142, release 150; the spike at x=150 needs a press in [137, 146] -> offsets [-5, +4]
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1000;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(oracleSet(g, b.rec, in, 0, -12, 12) == P({{-5, 4}}));    // the hand derivation and the toy agree
    CHECK(w.effective == oracleSet(g, b.rec, in, 0, -12, 12));
    CHECK(w.status == Status::Exact && w.limitEarly == Limit::None && w.limitLate == Limit::None && w.totalExact);
    CHECK(w.rawBasis == RawBasis::Counterfactual && w.rawOrigin == 0 && w.raw == w.effective);   // nothing waits: every press acts at once
    CHECK_EQ(w.headlineTicks(), 10);
    CHECK_EQ(w.effectiveTicks(), 10);
    // The release at tick 150 is a neighbour: the press may move to tick 149 at the latest (+7), never across the release.
    for (int t = -12; t <= 7; t++) CHECK_MSG(sample(w, t) != nullptr, "tau " + std::to_string(t));   // every allowed tick of the range was tested, none skipped
    CHECK(sample(w, 8) == nullptr);
    CHECK(sample(w, -5)->flags & SampleFlag::Confirmed);   // the outermost passes were re-run to the end of the level
    CHECK(sample(w, 4)->flags & SampleFlag::Confirmed);
    CHECK(sample(w, -6)->verdict == Verdict::Death && sample(w, 5)->verdict == Verdict::Death);
    CHECK(w.toCompletion);
    // trial economy: 1 comparison run + 19 scan (offsets -12..-1 and +1..+7) + 2 edge confirmations + 4 repeats (both samples of both edges) = 26
    CHECK_EQ(w.trials, 26u);
    CHECK_EQ(g.trials, 2 + 26);                            // plus the two baseline replays; nothing was run that the record does not account for
}
TEST(search_extends_a_side_whose_outermost_sample_passes) {
    toy::Game g; g.lvl = spikeLevel();
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    SearchOptions so; so.scanRange = 3;                     // narrower than the window: both sides have to be extended
    uint64_t ids = 1000;
    auto w = runSearch(g, b.rec, in, 0, so, ids);
    CHECK(w.effective == P({{-5, 4}}));
    CHECK(w.status == Status::Exact);
    CHECK_EQ(w.rangeLo, -6);                                // extended until the first failure on each side
    CHECK_EQ(w.rangeHi, 5);
}
TEST(search_is_deterministic) {
    toy::Game g; g.lvl = spikeLevel();
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t i1 = 1, i2 = 5000;
    auto a = runSearch(g, b.rec, in, 0, {}, i1);
    auto c = runSearch(g, b.rec, in, 0, {}, i2);
    CHECK(a.effective == c.effective && a.raw == c.raw && a.status == c.status && a.trials == c.trials && a.samples.size() == c.samples.size());
    for (size_t i = 0; i < a.samples.size(); i++) CHECK(a.samples[i].tau == c.samples[i].tau && a.samples[i].verdict == c.samples[i].verdict && a.samples[i].deathTick == c.samples[i].deathTick);
}

// ---- disjoint windows ------------------------------------------------------------------------------------------------------------------------
// A cube that HOLDS re-jumps every 9 ticks (jumpV 5). With a spike at x=150 (h 8) that is cleared only by an arc that is up at that moment, a press at
// tick 146+tau passes for tau in [-2,1] (the first jump), and again for [-11,-8], [-20,-17], ... (the second, third jump of the same hold).
static toy::Level hopLevel() { toy::Level l; l.endX = 300; l.jumpV = 5; l.spikes = {{150, 0, 8}}; return l; }
static std::vector<InputEvent> hopMacro() { return {press(146, 0), release(175, 1)}; }

TEST(search_never_stops_at_the_first_failure_and_finds_islands) {
    toy::Game g; g.lvl = hopLevel();
    auto in = hopMacro();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    const IntervalSet truth = oracleSet(g, b.rec, in, 0, -12, 12);
    CHECK(truth == P({{-11, -8}, {-2, 1}}));                // hand derivation == exhaustive enumeration
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == truth);
    CHECK_EQ(w.effective.pieceCount(), 2);
    CHECK((w.primaryEffective().value() == Interval{-2, 1}));
    CHECK(w.status == Status::Exact && w.totalExact);
    // what the old default scan (outwards from 0, stop at the first failure) would have reported
    IntervalSet naive;
    for (int t = 0; t >= -12 && oraclePass(g, b.rec, in, 0, t); t--) naive.add(t);
    for (int t = 1; t <= 12 && oraclePass(g, b.rec, in, 0, t); t++) naive.add(t);
    CHECK_EQ(naive.totalTicks(), 4);
    CHECK(w.effective.totalTicks() > naive.totalTicks());   // the island of 4 ticks was invisible to it
    // every one of these presses acts at once (the player is on the ground), so raw == effective, including the island
    CHECK(w.rawBasis == RawBasis::Counterfactual && w.raw == w.effective && w.rawOrigin == 0);
}
TEST(raw_is_not_fooled_by_runs_that_merge_later) {
    // tau=-8 (jump at 138, re-jump at 147) and tau=+1 (jump at 147) end up in exactly the same state from tick 148 on. Comparing runs with each other
    // would call tau=-8 a "buffered" press. It acted at once; only a comparison with the run WITHOUT the click says so.
    toy::Game g; g.lvl = hopLevel();
    auto in = hopMacro();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    auto a = g.runFull(movedInputs(in, 0, -8)), c = g.runFull(movedInputs(in, 0, 1));
    CHECK(a.hashes.size() == c.hashes.size() && a.hashes[200] == c.hashes[200]);   // really the same state later on
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.raw.contains(-8) && w.raw.contains(1));
}
TEST(an_island_beyond_the_searched_range_is_not_claimed) {
    toy::Game g; g.lvl = hopLevel();
    auto in = hopMacro();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    CHECK(oraclePass(g, b.rec, in, 0, -20) && oraclePass(g, b.rec, in, 0, -17));   // it exists ...
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(!w.effective.contains(-20) && !w.effective.contains(-17));               // ... but is outside the range, and the record says what range it covers
    CHECK_EQ(w.rangeLo, -12);
    SearchOptions wide; wide.scanRange = 24;
    auto w2 = runSearch(g, b.rec, in, 0, wide, ids);
    CHECK(w2.effective.contains(-20) && w2.effective.contains(-17) && w2.effective.pieceCount() == 3);
    CHECK_EQ(w2.rangeLo, -24);
}

// ---- limits ----------------------------------------------------------------------------------------------------------------------------------
TEST(search_never_crosses_a_neighbour_and_says_at_least) {
    toy::Game g; g.lvl = spikeLevel();
    std::vector<InputEvent> in = {press(142, 0), release(145, 1)};   // the release at 145 is in the way of a late press
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == P({{-5, 2}}));                              // the late side stops at the release (offset +2 = tick 144)
    CHECK(w.status == Status::AtLeast && w.limitLate == Limit::Neighbour && w.limitEarly == Limit::None);
    CHECK(sample(w, 3) == nullptr);                                  // it was never tested: it would cross the release
    CHECK(!w.totalExact);
}
TEST(search_never_goes_before_the_start_of_the_level) {
    toy::Game g; g.lvl = spikeLevel();
    std::vector<InputEvent> in = {press(3, 0), release(10, 1), press(142, 2), release(150, 3)};
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == P({{-3, 6}}));
    CHECK(w.limitEarly == Limit::LevelStart && w.limitLate == Limit::Neighbour && w.status == Status::AtLeast);
    for (const auto& s : w.samples) CHECK(3 + s.tau >= 0);
    // a release: neighbours on the early side, the extension cap on the late side
    auto r = runSearch(g, b.rec, in, 1, {}, ids);
    CHECK(r.effective == P({{-6, 60}}));
    CHECK(r.limitEarly == Limit::Neighbour && r.limitLate == Limit::RangeCap && r.status == Status::AtLeast);
    CHECK(r.rawBasis == RawBasis::NotApplicable && r.raw == r.effective);   // releases have no buffer
}

// ---- verdict kinds and honesty ---------------------------------------------------------------------------------------------------------------
TEST(a_route_difference_is_an_edge_but_never_a_pass) {
    toy::Game g; g.lvl = spikeLevel();
    g.tamper = [](TrialReport& r, const TrialRequest& rq, long long) {   // offsets -3 and -2 "survive" but with a different route
        if (rq.inputs->empty() || r.end == Termination::Died) return;
        const int tau = (*rq.inputs)[0].tick - 142;
        if (tau == -3 || tau == -2) { RouteEvent e; e.kind = RouteKind::Orb; e.object = 9; r.route.insert(r.route.begin(), e); }
    };
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == P({{-5, -4}, {-1, 4}}));
    CHECK(sample(w, -2)->verdict == Verdict::Diverged && sample(w, -2)->routeIndex == 0);
    CHECK((w.primaryEffective().value() == Interval{-1, 4}));
    CHECK(w.status == Status::Exact);
}
TEST(confirmation_demotes_a_screening_pass_that_fails_later) {
    toy::Game g; g.lvl = spikeLevel();
    g.tamper = [](TrialReport& r, const TrialRequest& rq, long long) {   // offset +4 passes the short screening run but dies at tick 250 in a run to the end
        if (rq.toCompletion && !rq.inputs->empty() && (*rq.inputs)[0].tick == 146) { r.end = Termination::Died; r.deathTick = 250; }
    };
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == P({{-5, 3}}));
    CHECK_EQ(w.screenFalsePasses, 1u);
    CHECK(sample(w, 4)->verdict == Verdict::Death && sample(w, 4)->deathTick == 250 && (sample(w, 4)->flags & SampleFlag::ScreenFalsePass));
    CHECK(sample(w, 3)->flags & SampleFlag::Confirmed);              // the new edge was confirmed in its turn
    CHECK(w.status == Status::Exact);                                // the repeat of the demoted edge (also a run to the end) agreed
}
TEST(repeating_an_edge_and_getting_another_answer_is_unstable) {
    toy::Game g; g.lvl = spikeLevel();
    std::map<int, int> calls;
    g.tamper = [&](TrialReport& r, const TrialRequest& rq, long long) {   // the second SCREENING run of offset +4 dies
        if (rq.toCompletion || rq.inputs->empty() || (*rq.inputs)[0].tick != 146) return;
        if (++calls[4] == 2) { r.end = Termination::Died; r.deathTick = 200; }
    };
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.status == Status::Unstable && !w.note.empty());
    CHECK_EQ(w.headlineTicks(), 0);                                  // nothing is claimed for an unstable window
}
TEST(a_trial_that_cannot_be_judged_makes_the_window_unknown) {
    toy::Game g; g.lvl = spikeLevel();
    g.tamper = [](TrialReport& r, const TrialRequest& rq, long long) {
        if (!rq.inputs->empty() && (*rq.inputs)[0].tick == 144 && !rq.toCompletion) { r.end = Termination::Invalid; r.invalidWhy = "the step was not 1/240 s"; }
    };
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.status == Status::Unknown);
    CHECK(w.note.find("could not be judged") != std::string::npos);
    CHECK(sample(w, 2)->verdict == Verdict::Invalid);
    CHECK_EQ(w.headlineTicks(), 0);
}
TEST(a_search_that_is_cut_off_claims_nothing) {
    toy::Game g; g.lvl = spikeLevel();
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    SearchOptions so; so.physics = true;
    InputSearch s(b.rec, in, 0, so);
    for (int i = 0; i < 5; i++) {                                    // run only a few trials
        auto q = s.next(); CHECK(q.has_value());
        auto list = s.trialInputs(*q);
        TrialRequest rq; rq.id = 50 + i; s.fillRequest(rq, *q, list);
        auto rep = g.runTrial(rq);
        if (q->remove) s.feedRemoval(rep); else s.feed(*q, judge(s.context(*q), rep));
    }
    auto w = s.record("the trial budget ran out");
    CHECK(w.status == Status::Unknown && w.note == "the trial budget ran out" && !w.totalExact);
    CHECK_EQ(w.headlineTicks(), 0);
}
TEST(horizon_policies_decide_which_runs_go_to_the_end_of_the_level) {
    toy::Game g; g.lvl = spikeLevel();
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    SearchOptions so;
    so.horizon = HorizonPolicy::Screen;                              // 1 comparison + 19 scan + 4 repeats, no confirmation
    auto s = runSearch(g, b.rec, in, 0, so, ids);
    CHECK_EQ(s.trials, 24u); CHECK(!s.toCompletion); CHECK(s.effective == P({{-5, 4}}));
    so.horizon = HorizonPolicy::Thorough;                            // every passing offset (9, the baseline needs none) is confirmed
    auto t = runSearch(g, b.rec, in, 0, so, ids);
    CHECK_EQ(t.trials, 1u + 19u + 9u + 4u);
    for (int tau = -5; tau <= 4; tau++) CHECK(sample(t, tau)->flags & SampleFlag::Confirmed);
}
TEST(small_windows_are_confirmed_in_full) {
    toy::Game g; g.lvl.endX = 300; g.lvl.spikes = {{150, 2, 40}};   // band y >= 40 is only 6 ticks long: press window [140,143]
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == P({{-2, 1}}));
    CHECK_EQ(w.trials, 1u + 19u + 3u + 4u);                          // a window of 4 ticks (<= confirmSmall): all 3 non-baseline samples are confirmed
    for (int tau = -2; tau <= 1; tau++) CHECK(sample(w, tau)->flags & SampleFlag::Confirmed);
}
TEST(a_window_of_one_tick_is_found_and_the_baseline_is_not_repeated) {
    toy::Game g; g.lvl.endX = 300; g.lvl.spikes = {{150, 1, 45}};   // only a press at 141 reaches y >= 45 on both x = 150 and 151
    std::vector<InputEvent> in = {press(141, 0), release(150, 1)};
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == P({{0, 0}}));
    CHECK(w.status == Status::Exact);
    CHECK_EQ(w.headlineTicks(), 1);
    CHECK_EQ(w.trials, 1u + 20u + 2u);                               // 1 comparison + 20 scan (-12..-1, +1..+8: release at 150) + repeats of the two failing neighbours only (the baseline is not repeated)
}

// ---- raw versus effective: input buffering --------------------------------------------------------------------------------------------------
// Click A jumps at 100 (lands at 118). Click B is pressed at 115 and held to 130: while the player is still in the air the press WAITS in the buffer and
// the jump happens at the landing, tick 119. A spike at x=128 (h 30) needs a jump that starts in [115,124].
//   presses in [109,118] are buffered and all jump at 119          -> 10 ticks that pass without acting at once
//   presses in [119,124] act at their own tick                     ->  6 ticks that pass and act at once
//   a press at 125 or later is too late                            -> dies
// The recorded press (115) is itself buffered: it ACTS at 119, so raw offsets are counted from 119 (rawOrigin = +4).
static toy::Level bufferLevel() { toy::Level l; l.endX = 300; l.spikes = {{128, 2, 30}}; return l; }
static std::vector<InputEvent> bufferMacro() { return {press(100, 0), release(108, 1), press(115, 2), release(130, 3)}; }

TEST(raw_and_effective_windows_differ_exactly_by_the_buffer) {
    toy::Game g; g.lvl = bufferLevel();
    auto in = bufferMacro();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    CHECK(oracleSet(g, b.rec, in, 2, -6, 14) == P({{-6, 9}}));      // the hand derivation: presses at ticks 109..124
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 2, {}, ids);
    CHECK(w.effective == P({{-6, 9}}));
    CHECK_EQ(w.effectiveTicks(), 16);
    CHECK(w.rawBasis == RawBasis::Counterfactual);
    CHECK_EQ(w.rawOrigin, 4);                                        // the recorded press acts 4 ticks after it was pressed
    CHECK(w.raw == P({{0, 5}}));                                     // 6 presses act at their own tick: tick 119..124, counted from the action time
    CHECK_EQ(w.headlineTicks(), 6);
    CHECK(w.limitEarly == Limit::Neighbour && w.limitLate == Limit::None && w.status == Status::AtLeast);   // the release of click A is in the way of an earlier press
    // raw is always inside effective
    for (const auto& p : w.raw.pieces()) for (int t = p.lo; t <= p.hi; t++) CHECK(w.effective.contains(t + w.rawOrigin));
}
TEST(raw_cannot_be_resolved_without_the_physics_hash) {
    toy::Game g; g.lvl = spikeLevel(); g.reportsPhysics = false;
    auto in = oneJump();
    auto b = buildBaseline(g, in); CHECK(b.ok);
    uint64_t ids = 1;
    auto w = runSearch(g, b.rec, in, 0, {}, ids);
    CHECK(w.effective == P({{-5, 4}}) && w.status == Status::Exact);    // the effective window is still measured ...
    CHECK(w.rawBasis == RawBasis::Unresolved && w.raw.empty() && !w.note.empty());   // ... and the raw one is NOT guessed
    CHECK_EQ(w.headlineTicks(), 0);                                      // and the headline does not silently fall back to the effective width
    CHECK_EQ(w.effectiveTicks(), 10);
}
