// Phase A tests: interval sets, the pass/fail rules, the route signature and the baseline gate. See test_analysis_main.cpp for how they are built.
#include <random>
#include <set>

#include "ToyGame.hpp"
#include "analysis_helpers.hpp"
#include "analysis/Baseline.hpp"
#include "analysis/Interval.hpp"
#include "analysis/Judge.hpp"
#include "check.hpp"

using namespace gdfwr::fw;
using toy::press;
using toy::release;

// ---- IntervalSet -----------------------------------------------------------------------------------------------------------------------------
TEST(interval_basic) {
    IntervalSet s;
    CHECK(s.empty());
    for (int t : {5, 3, 4, 10, 8, 9}) s.add(t);
    CHECK_EQ(s.pieceCount(), 2);                          // {3..5} {8..10}
    CHECK_EQ(s.totalTicks(), 6);
    CHECK((s.pieces()[0] == Interval{3, 5}));
    CHECK((s.pieces()[1] == Interval{8, 10}));
    s.add(6); s.add(7);
    CHECK_EQ(s.pieceCount(), 1);                          // the two pieces touch now
    CHECK((s.pieceContaining(7).value() == Interval{3, 10}));
    CHECK(!s.pieceContaining(2).has_value());
    s.remove(6);
    CHECK_EQ(s.pieceCount(), 2);                          // a hole splits the piece
    s.remove(3); s.remove(10);
    CHECK((s.pieces()[0] == Interval{4, 5}));
    CHECK((s.pieces()[1] == Interval{7, 9}));
    s.remove(100);                                        // removing what is not there changes nothing
    CHECK_EQ(s.totalTicks(), 5);
    CHECK((s.shifted(-4).pieces()[0] == Interval{0, 1}));
    auto m = IntervalSet::fromPieces({{5, 7}, {1, 2}, {3, 4}, {10, 9}, {6, 12}});
    CHECK_EQ(m.pieceCount(), 1);                          // 1-2, 3-4 touch; 5-7 and 6-12 overlap; the inverted piece is dropped
    CHECK((m.pieces()[0] == Interval{1, 12}));
}
TEST(interval_fuzz_against_std_set) {
    std::mt19937 rng(12345);
    for (int round = 0; round < 200; round++) {
        IntervalSet s;
        std::set<int> ref;
        for (int i = 0; i < 120; i++) {
            int v = int(rng() % 40) - 20;
            if (rng() % 3 == 0) { s.remove(v); ref.erase(v); } else { s.add(v); ref.insert(v); }
        }
        std::vector<int> got;
        for (const auto& p : s.pieces()) for (int t = p.lo; t <= p.hi; t++) got.push_back(t);
        CHECK(got == std::vector<int>(ref.begin(), ref.end()));
        int gaps = 0;                                     // pieces are disjoint and never adjacent
        for (size_t i = 1; i < s.pieces().size(); i++) { CHECK(s.pieces()[i].lo > s.pieces()[i - 1].hi + 1); gaps++; }
        CHECK_EQ(s.totalTicks(), int(ref.size()));
        for (int v = -22; v <= 22; v++) CHECK_EQ(s.contains(v), ref.count(v) != 0);
    }
}
TEST(ticks_to_ms) {
    CHECK(std::abs(ticksToMs(1) - 4.1667) < 1e-3);
    CHECK(std::abs(ticksToMs(4) - 16.6667) < 1e-3);
    CHECK(std::abs(ticksToMs(8, 2.0) - 16.6667) < 1e-3);  // a time warp above 1 shortens a tick
    CHECK(std::abs(ticksToMs(8, 0.5) - 33.3333) < 1e-3);  // at or below 1x a tick stays 4.17 ms (design plan)
}

// ---- route -----------------------------------------------------------------------------------------------------------------------------------
static RouteEvent ev(uint16_t kind, int value, uint32_t obj = 0, int tick = -1, uint8_t player = 0) { RouteEvent e; e.player = player; e.kind = kind; e.value = value; e.object = obj; e.tick = tick; return e; }
TEST(route_hash_ignores_ticks_but_not_order_or_identity) {
    Route a{ev(RouteKind::Mode, 1, 0, 10), ev(RouteKind::Orb, 0, 7, 20)};
    Route b{ev(RouteKind::Mode, 1, 0, 99), ev(RouteKind::Orb, 0, 7, 120)};
    CHECK_EQ(routeHash(a), routeHash(b));
    Route swapped{a[1], a[0]};
    CHECK(routeHash(a) != routeHash(swapped));
    Route other{a[0], ev(RouteKind::Orb, 0, 8, 20)};   // a different orb instance of the same type is a different route
    CHECK(routeHash(a) != routeHash(other));
}
TEST(route_compare) {
    Route base{ev(RouteKind::Mode, 1, 0, 10), ev(RouteKind::Orb, 0, 7, 50), ev(RouteKind::Pad, 0, 3, 90)};
    CHECK(compareRoutes(base, base, RouteCheck::Complete).equal);
    Route pre(base.begin(), base.begin() + 2);
    CHECK(compareRoutes(base, pre, RouteCheck::Prefix).equal);            // a run that stopped early is a prefix
    auto miss = compareRoutes(base, pre, RouteCheck::Complete);
    CHECK(!miss.equal && miss.missing && miss.index == 2);                // a complete run must have every event
    auto must = compareRoutes(base, pre, RouteCheck::Prefix, 90);
    CHECK(!must.equal && must.missing);                                   // ... and a short run must have every event up to mustHaveTick
    CHECK(compareRoutes(base, pre, RouteCheck::Prefix, 60).equal);
    Route skipped{base[0], base[2]};                                      // skipped the orb
    auto d = compareRoutes(base, skipped, RouteCheck::Prefix);
    CHECK(!d.equal && d.index == 1 && !d.missing && !d.extra);
    Route longer = base; longer.push_back(ev(RouteKind::Portal, 1, 9, 120));
    auto x = compareRoutes(base, longer, RouteCheck::Prefix);
    CHECK(!x.equal && x.extra && x.index == 3);
    CHECK(!describeRouteDiff(d).empty());
}

// ---- helpers: a standard scenario ----------------------------------------------------------------------------------------------------------------
// One spike that needs a jump: with the press at tick t0 the jump clears it iff t0 in [137, 146] (worked out by hand in the comments of ToyGame.hpp).
using th::Built;
using th::buildBaseline;
using th::oneJump;
using th::spikeLevel;

TEST(toy_game_hand_checked) {   // the toy itself: the window really is 10 ticks, [137, 146]
    toy::Game g; g.lvl = spikeLevel();
    for (int t0 = 130; t0 <= 150; t0++) {
        auto f = g.runFull({press(t0, 0), release(t0 + 8, 1)});
        bool expectSurvive = t0 >= 137 && t0 <= 146;
        CHECK_MSG(f.died == !expectSurvive, "t0=" + std::to_string(t0));
    }
}

// ---- judge -----------------------------------------------------------------------------------------------------------------------------------
static BaselineRecord toyBaseline(toy::Game& g, std::vector<InputEvent> in) { auto b = buildBaseline(g, std::move(in)); CHECK(b.ok); return b.rec; }

TEST(judge_order_death_route_rejoin_completed_local_invalid) {
    toy::Game g; g.lvl = spikeLevel();
    g.lvl.pads = {{60, 5}};                     // a pad on the route: standing on the ground in [60,65) is part of the intended run
    auto base = toyBaseline(g, oneJump());
    CHECK_EQ(base.route.size(), size_t(1));      // exactly one pad event
    JudgeContext cx; cx.base = &base; cx.lastChangedTick = 150;
    TrialReport r;
    r.end = Termination::Died; r.deathTick = 151; r.route = {};                 // died with a route that is ALSO wrong: death wins (rule 1 before rule 2)
    auto o = judge(cx, r);
    CHECK(o.verdict == Verdict::Death && o.deathTick == 151);
    r = TrialReport{}; r.end = Termination::LevelEnd; r.endTick = 299; r.route = {};      // alive, completed, but missed the pad
    o = judge(cx, r);
    CHECK(o.verdict == Verdict::Diverged && o.routeIndex == 0);
    r.route = base.route;
    o = judge(cx, r);
    CHECK(o.verdict == Verdict::Pass && o.proof == PassProof::Completed);
    r = TrialReport{}; r.end = Termination::Horizon; r.endTick = 400; r.route = base.route;
    o = judge(cx, r);
    CHECK(o.verdict == Verdict::Pass && o.proof == PassProof::Local);
    r = TrialReport{}; r.end = Termination::Rejoined; r.rejoinStart = 170; r.endTick = 230; r.route = base.route;
    o = judge(cx, r);
    CHECK(o.verdict == Verdict::Pass && o.proof == PassProof::Rejoined);
    r.rejoinStart = 150;                                                         // "rejoined" before the last changed input was applied: not believed
    o = judge(cx, r);
    CHECK(o.verdict == Verdict::Invalid);
    r = TrialReport{}; r.end = Termination::Invalid; r.invalidWhy = "step was not 1/240 s";
    o = judge(cx, r);
    CHECK(o.verdict == Verdict::Invalid && !o.note.empty());
    // a rejoin may not have skipped a route event that happened before it
    r = TrialReport{}; r.end = Termination::Rejoined; r.rejoinStart = 170; r.route = {};
    o = judge(cx, r);
    CHECK(o.verdict == Verdict::Diverged);
}
TEST(judge_extracts_the_physics_hash_at_the_requested_tick) {
    toy::Game g; g.lvl = spikeLevel();
    auto base = toyBaseline(g, oneJump());
    JudgeContext cx; cx.base = &base; cx.lastChangedTick = 150; cx.physAt = 201;
    TrialReport r; r.end = Termination::LevelEnd; r.route = base.route; r.physFrom = 200; r.physHashes = {11, 22, 33};
    auto o = judge(cx, r);
    CHECK(o.havePhys && o.phys == 22);                      // index 201 - 200
    cx.physAt = 203;                                        // the run did not report that tick
    CHECK(!judge(cx, r).havePhys);
    cx.physAt = -1;
    CHECK(!judge(cx, r).havePhys);
}
TEST(outcome_sameAs_compares_what_is_reproducible) {
    Outcome a, b;
    a.verdict = b.verdict = Verdict::Death; a.deathTick = b.deathTick = 100;
    CHECK(a.sameAs(b));
    b.deathTick = 101;
    CHECK(!a.sameAs(b));
    b = a; b.note = "different text";
    CHECK(a.sameAs(b));                                   // text is not part of the identity
    b.havePhys = true; b.phys = 1;
    CHECK(!a.sameAs(b));
}

// ---- baseline gate ---------------------------------------------------------------------------------------------------------------------------
TEST(baseline_builds_from_identical_replays) {
    toy::Game g; g.lvl = spikeLevel();
    auto b = buildBaseline(g, oneJump());
    CHECK(b.ok);
    CHECK_EQ(b.rec.replays, 2);
    CHECK_EQ(b.rec.endTick, 299);
    CHECK_EQ(b.rec.hashes.size(), size_t(300));
    CHECK_EQ(b.rec.physHashes.size(), size_t(300));         // the physics hash of every tick is kept with the baseline
    CHECK(b.rec.physHashes[100] == b.rec.physHashes[101]);  // standing on the ground: nothing changes
    CHECK(b.rec.physHashes[143] != b.rec.physHashes[142]);  // the jump started at tick 142
    CHECK(b.rec.digest() != 0);
    CHECK(b.rec.original.kind == OriginalCheck::Kind::None);
    toy::Game g3; g3.lvl = spikeLevel();
    BaselineOptions o; o.replays = 3;
    auto b3 = buildBaseline(g3, oneJump(), o);
    CHECK(b3.ok && b3.rec.replays == 3 && g3.trials == 3);
    BaselineOptions one; one.replays = 1;                  // one replay can not prove repeatability: it is raised to 2
    toy::Game g1; g1.lvl = spikeLevel();
    auto b1 = buildBaseline(g1, oneJump(), one);
    CHECK(b1.ok && g1.trials == 2);
}
TEST(baseline_refuses_a_macro_that_dies) {
    toy::Game g; g.lvl = spikeLevel();
    auto b = buildBaseline(g, oneJump(100, 108));         // jumps too early: dies at the spike
    CHECK(!b.ok && b.fail.code == "BASELINE_DIED" && b.fail.tick == 149);
}
TEST(baseline_refuses_when_the_level_never_ends) {
    toy::Game g; g.lvl = spikeLevel();
    BaselineOptions o; o.hardLimitTick = 100;             // the run is cut at tick 100 before the level end
    auto b = buildBaseline(g, oneJump(), o);
    CHECK(!b.ok && b.fail.code == "BASELINE_INVALID");
}
TEST(baseline_detects_a_replay_that_differs_and_names_the_first_difference) {
    toy::Game g; g.lvl = spikeLevel();
    g.tamper = [](TrialReport& r, const TrialRequest&, long long idx) {
        if (idx == 2 && r.end == Termination::LevelEnd) r.hashes[57] ^= 0x1234;        // the second replay deviates at tick 57
    };
    auto b = buildBaseline(g, oneJump());
    CHECK(!b.ok && b.fail.code == "BASELINE_DESYNC");
    CHECK(b.fail.mismatch.has_value() && b.fail.mismatch->field == "state-hash" && b.fail.mismatch->tick == 57);
    CHECK(b.fail.message.find("tick 57") != std::string::npos);
}
TEST(baseline_first_mismatch_is_the_earliest_of_hash_route_and_end) {
    toy::Game g; g.lvl = spikeLevel(); g.lvl.pads = {{60, 5}};
    auto in = oneJump();
    TrialReport a; a = g.runTrial([&] { static std::vector<InputEvent> keep; keep = in; TrialRequest rq; rq.id = 1; rq.inputs = &keep; rq.toCompletion = true; rq.wantTrace = true; return rq; }());
    TrialReport b = a;
    CHECK(!firstMismatch(a, b).has_value());
    b.hashes[120] ^= 1;
    b.route[0].value = 5;                                  // the route differs at tick 60, earlier than the hash at 120
    auto m = firstMismatch(a, b);
    CHECK(m.has_value() && m->field == "route" && m->tick == 60);
    b = a; b.endTick = a.endTick + 1; b.hashes.push_back(7);
    m = firstMismatch(a, b);
    CHECK(m.has_value() && m->field == "end-tick");
    b = a; b.end = Termination::Horizon;
    m = firstMismatch(a, b);
    CHECK(m.has_value() && m->field == "termination");
}
TEST(baseline_death_in_a_later_replay_is_a_desync_not_a_death) {
    toy::Game g; g.lvl = spikeLevel();
    g.tamper = [](TrialReport& r, const TrialRequest&, long long idx) { if (idx == 2) { r.end = Termination::Died; r.deathTick = 150; } };
    auto b = buildBaseline(g, oneJump());
    CHECK(!b.ok && b.fail.code == "BASELINE_DESYNC");
}
TEST(baseline_original_run_checks) {
    {   // the level end of the replay must not come after the original run's completion
        toy::Game g; g.lvl = spikeLevel();
        BaselineOptions o; o.recordedEndTick = 250;
        auto b = buildBaseline(g, oneJump(), o);
        CHECK(!b.ok && b.fail.code == "BASELINE_ORIGINAL_MISMATCH");
        toy::Game g2; g2.lvl = spikeLevel();
        o.recordedEndTick = 400;
        auto b2 = buildBaseline(g2, oneJump(), o);
        CHECK(b2.ok && b2.rec.original.kind == OriginalCheck::Kind::EndBound && b2.rec.original.ok);
    }
    {   // a real playback comparison replaces the weak check and its first mismatch is reported
        toy::Game g; g.lvl = spikeLevel();
        BaselineOptions o; o.recordedEndTick = 400;
        o.original = [](const BaselineRecord& r) { OriginalCheck c; c.kind = OriginalCheck::Kind::RealPlayback; c.ok = false; c.firstMismatchTick = 88; c.ticksCompared = int(r.hashes.size()); c.detail = "x differs at tick 88"; return c; };
        auto b = buildBaseline(g, oneJump(), o);
        CHECK(!b.ok && b.fail.code == "BASELINE_ORIGINAL_MISMATCH" && b.fail.tick == 88);
        o.original = [](const BaselineRecord& r) { OriginalCheck c; c.kind = OriginalCheck::Kind::RealPlayback; c.ok = true; c.ticksCompared = int(r.hashes.size()); return c; };
        toy::Game g2; g2.lvl = spikeLevel();
        auto b2 = buildBaseline(g2, oneJump(), o);
        CHECK(b2.ok && b2.rec.original.kind == OriginalCheck::Kind::RealPlayback);
    }
    {   // strict policy: no real playback available = no result
        toy::Game g; g.lvl = spikeLevel();
        BaselineOptions o; o.requireRealPlayback = true; o.recordedEndTick = 400;
        o.original = [](const BaselineRecord&) { return OriginalCheck{}; };
        auto b = buildBaseline(g, oneJump(), o);
        CHECK(!b.ok && b.fail.code == "BASELINE_NO_REAL_PLAYBACK");
    }
}
