// Phase B tests: the engine (baseline -> dead clicks -> windows, canaries, budgets, cancel, resume, slicing).
#include <set>

#include "analysis/Engine.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"

using namespace gdfwr::fw;
using namespace th;

static IntervalSet P(std::vector<Interval> v) { return IntervalSet::fromPieces(std::move(v)); }

// Three required jumps, one per spike. Each press has the window [-5,+4] (a release 8 ticks after the press is a neighbour at +7).
static toy::Level threeSpikes() { toy::Level l; l.endX = 450; l.spikes = {{150, 2, 30}, {250, 2, 30}, {350, 2, 30}}; return l; }
static std::vector<InputEvent> threeJumps() {
    return {press(142, 0), release(150, 1), press(242, 2), release(250, 3), press(342, 4), release(350, 5)};
}
static EngineOptions quick() {
    EngineOptions o;
    o.canaryEvery = 0;                       // the engine tests that need canaries switch them on
    o.search.screenHorizon = 120;
    return o;
}
static ResultHeader hdr() { ResultHeader h; h.modVersion = "test"; h.macroHash = 7; return h; }

TEST(engine_measures_every_input_and_matches_the_oracle) {
    toy::Game g; g.lvl = threeSpikes();
    auto in = threeJumps();
    Engine e(g, in, quick(), hdr());
    e.run();
    const auto& r = e.result();
    CHECK(e.finished() && r.complete && r.abortCode.empty());
    CHECK(e.baseline() != nullptr && e.baseline()->replays == 2 && e.baseline()->endTick == 449);
    CHECK_EQ(r.header.baselineReplays, 2);
    CHECK_EQ(r.header.baselineEndTick, 449);
    CHECK_EQ(r.header.baselineDigest, e.baseline()->digest());
    CHECK_EQ(r.header.trials, e.trials());
    CHECK(r.header.ticksSimulated > 0 && r.header.stepMode == "toy" && r.header.hashCoverage == "toy-full");
    CHECK_EQ(r.records.size(), in.size());
    th::Built b = buildBaseline(g, in); CHECK(b.ok);
    for (size_t i = 0; i < in.size(); i++) {
        const WindowRecord& w = r.records[i];
        CHECK_EQ(w.input, uint32_t(i));
        CHECK(w.player == 0 && w.tick == in[i].tick && w.seq == in[i].seq);
        if (in[i].edge == Edge::Press) {
            // oracle over the range the neighbour rule allows: the press may move to the tick before its own release (+7)
            CHECK_MSG(w.effective == oracleSet(g, b.rec, in, i, -12, 7), "press " + std::to_string(i));
            CHECK(w.effective == P({{-5, 4}}) && w.status == Status::Exact && w.headlineTicks() == 10);
        } else {
            // a release: the window is the whole range between its neighbours (nothing it can do changes the jump), so it is a lower bound
            CHECK(w.status == Status::AtLeast && w.rawBasis == RawBasis::NotApplicable);
            CHECK(w.effective.contains(0) && w.effective.totalTicks() > 20);
        }
    }
    CHECK_EQ(r.count(Status::Dead), 0);
}
TEST(engine_reports_progress) {
    toy::Game g; g.lvl = threeSpikes();
    Engine e(g, threeJumps(), quick(), hdr());
    CHECK(e.progress().phase == Phase::Baseline);
    int phases = 0;
    Phase last = Phase::Baseline;
    while (e.step()) { auto p = e.progress(); if (p.phase != last) { phases++; last = p.phase; } CHECK(!p.text.empty()); }
    CHECK(phases >= 2);                                       // it went through dead clicks and windows
    CHECK(e.progress().phase == Phase::Finished);
}

// ---- the gate --------------------------------------------------------------------------------------------------------------------------------
TEST(engine_measures_nothing_when_the_game_does_not_replay_identically) {
    toy::Game g; g.lvl = threeSpikes();
    g.tamper = [](TrialReport& r, const TrialRequest&, long long idx) { if (idx == 2 && r.end == Termination::LevelEnd) r.hashes[300] ^= 1; };
    Engine e(g, threeJumps(), quick(), hdr());
    e.run();
    CHECK(e.finished() && !e.result().complete && e.result().records.empty());
    CHECK(e.baselineFailure() != nullptr && e.baselineFailure()->code == "BASELINE_DESYNC" && e.baselineFailure()->mismatch->tick == 300);
    CHECK(e.result().abortCode == "BASELINE_DESYNC" && !e.result().abortMessage.empty());
    CHECK_EQ(e.trials(), uint64_t(2));                         // nothing but the two baseline replays was run
}
TEST(engine_measures_nothing_for_a_macro_that_dies) {
    toy::Game g; g.lvl = threeSpikes();
    Engine e(g, {press(100, 0), release(108, 1)}, quick(), hdr());   // never jumps over the spikes
    e.run();
    CHECK(e.baselineFailure() && e.baselineFailure()->code == "BASELINE_DIED" && e.result().records.empty());
}
TEST(engine_refuses_what_the_adapter_refuses) {
    toy::Game g; g.lvl = threeSpikes(); g.refusal = "Platformer levels are not supported in this release.";
    Engine e(g, threeJumps(), quick(), hdr());
    e.run();
    CHECK(e.result().abortCode == "BASELINE_REFUSED" && e.result().abortMessage.find("Platformer") != std::string::npos && e.trials() == 0);
}
TEST(engine_rejects_a_macro_that_is_not_a_valid_input_list) {
    toy::Game g; g.lvl = threeSpikes();
    { Engine e(g, {press(10, 0), press(20, 1)}, quick(), hdr()); e.run(); CHECK(e.result().abortCode == "INVALID_INPUTS" && e.trials() == 0); }
    { Engine e(g, {release(10, 0)}, quick(), hdr()); e.run(); CHECK(e.result().abortCode == "INVALID_INPUTS"); }
    { Engine e(g, {press(30, 0), release(20, 1)}, quick(), hdr()); e.run(); CHECK(e.result().abortCode == "INVALID_INPUTS"); }
    { Engine e(g, {press(10, 0), release(20, 0)}, quick(), hdr()); e.run(); CHECK(e.result().abortCode == "INVALID_INPUTS"); }   // same identity twice
}
TEST(engine_strict_policy_needs_a_real_playback) {
    toy::Game g; g.lvl = threeSpikes();
    EngineOptions o = quick();
    o.baseline.requireRealPlayback = true;
    o.baseline.original = [](const BaselineRecord&) { return OriginalCheck{}; };   // there is no real playback of this macro
    Engine e(g, threeJumps(), o, hdr());
    e.run();
    CHECK(e.baselineFailure() && e.baselineFailure()->code == "BASELINE_NO_REAL_PLAYBACK" && e.result().records.empty());
    toy::Game g2; g2.lvl = threeSpikes();
    o.baseline.original = [](const BaselineRecord& r) { OriginalCheck c; c.kind = OriginalCheck::Kind::RealPlayback; c.ok = true; c.ticksCompared = int(r.hashes.size()); return c; };
    Engine e2(g2, threeJumps(), o, hdr());
    e2.run();
    CHECK(e2.result().complete && e2.result().header.originalCheck == "real-playback" && e2.result().header.originalTicksCompared == 450);
}

// ---- dead clicks -----------------------------------------------------------------------------------------------------------------------------
// The jump (142..144) carries the player over the spike. D1 (148..150) and D2 (152..154) are pressed IN THE AIR with no orb anywhere: they change nothing.
static std::vector<InputEvent> withDeadClicks() {
    return {press(142, 0), release(144, 1), press(148, 2), release(150, 3), press(152, 4), release(154, 5)};
}
TEST(engine_finds_dead_clicks_and_keeps_the_neighbour_rule) {
    toy::Game g; g.lvl = spikeLevel();
    auto in = withDeadClicks();
    Engine e(g, in, quick(), hdr());
    e.run();
    const auto& r = e.result();
    CHECK(r.complete);
    CHECK_EQ(r.records.size(), in.size());
    CHECK(r.records[0].status != Status::Dead && r.records[1].status != Status::Dead);   // the jump is needed: removing it kills the player
    for (size_t i = 2; i < 6; i++) CHECK_MSG(r.records[i].status == Status::Dead && !r.records[i].note.empty(), "input " + std::to_string(i));
    CHECK_EQ(r.count(Status::Dead), 4);
    CHECK(r.records[2].headlineTicks() == 0 && r.records[2].effective.empty());            // a dead click has no window to report
    // the live jump is still measured against the macro as it was recorded: the dead clicks are neighbours, not removed
    CHECK(r.records[1].limitLate == Limit::Neighbour);
}
// a recording wrapper to see exactly what the engine asks the game
struct Recorder : ISimulator {
    toy::Game& g;
    std::vector<std::vector<InputEvent>> lists;
    std::vector<std::string> tags;
    explicit Recorder(toy::Game& game) : g(game) {}
    EnvironmentInfo environment() override { return g.environment(); }
    TrialReport runTrial(const TrialRequest& rq) override {
        if (lists.empty() || tags.back() != rq.tag || rq.id != lastId) { lists.push_back(*rq.inputs); tags.push_back(rq.tag); lastId = rq.id; }
        return g.runTrial(rq);
    }
    uint64_t lastId = 0;
};
TEST(engine_removes_dead_clicks_one_at_a_time) {
    toy::Game g; g.lvl = spikeLevel();
    Recorder rec(g);
    auto in = withDeadClicks();
    EngineOptions o = quick();
    o.firstInput = 0;
    Engine e(rec, in, o, hdr());
    e.run();
    // the dead-click screening runs are the ones tagged "dead click, screening"; click 2 (D2) must be tested on the macro WITHOUT D1
    std::vector<std::vector<InputEvent>> screens;
    for (size_t i = 0; i < rec.tags.size(); i++) if (rec.tags[i] == "dead click, screening") screens.push_back(rec.lists[i]);
    CHECK_EQ(screens.size(), size_t(3));                       // one per click
    auto has = [](const std::vector<InputEvent>& l, uint32_t seq) { for (auto& x : l) if (x.seq == seq) return true; return false; };
    CHECK(!has(screens[0], 0) && has(screens[0], 2));          // test of click 1: its own press/release (seq 0,1) removed, D1 and D2 still there
    CHECK(!has(screens[1], 2) && has(screens[1], 4) && has(screens[1], 0));   // test of D1: D1 removed
    CHECK(!has(screens[2], 4) && !has(screens[2], 2));         // test of D2: D1 is ALREADY removed (it was dead), D2 removed now
    // and the macro without both dead clicks really does replay the baseline from the tick after the last removed input
    std::vector<InputEvent> reduced = {press(142, 0), release(144, 1)};
    auto base = buildBaseline(g, in); CHECK(base.ok);
    auto f = g.runFull(reduced);
    for (size_t t = 155; t < base.rec.hashes.size(); t++) CHECK(f.hashes[t] == base.rec.hashes[t]);
}
TEST(engine_does_not_call_a_click_dead_when_it_only_looks_unimportant) {
    // a click on the ground makes a jump that lands again before the next hazard; removing it changes the states in between, so it is NOT dead
    toy::Game g; g.lvl = spikeLevel();
    std::vector<InputEvent> in = {press(40, 0), release(42, 1), press(142, 2), release(150, 3)};
    Engine e(g, in, quick(), hdr());
    e.run();
    CHECK(e.result().count(Status::Dead) == 0);
}
TEST(engine_can_skip_dead_click_detection) {
    toy::Game g; g.lvl = spikeLevel();
    EngineOptions o = quick(); o.pruneDead = false;
    Engine e(g, withDeadClicks(), o, hdr());
    e.run();
    CHECK(e.result().count(Status::Dead) == 0 && e.result().complete);
}

// ---- canaries ---------------------------------------------------------------------------------------------------------------------------------
TEST(a_canary_catches_state_that_leaks_between_trials) {
    toy::Game g; g.lvl = threeSpikes();
    g.tamper = [](TrialReport& r, const TrialRequest& rq, long long idx) {   // from the 40th run on, full traces of the unchanged macro are wrong
        if (idx >= 40 && rq.wantTrace && r.end == Termination::LevelEnd) r.hashes[200] ^= 1;
    };
    EngineOptions o = quick(); o.canaryEvery = 12; o.pruneDead = false;
    Engine e(g, threeJumps(), o, hdr());
    e.run();
    const auto& r = e.result();
    CHECK(r.abortCode == "DESYNC_DURING_ANALYSIS" && !r.complete);
    CHECK(r.header.canaries >= 1);                                          // the first canaries passed
    int unstable = 0, fine = 0;
    for (const auto& w : r.records) { if (w.status == Status::Unstable) unstable++; else fine++; }
    CHECK(unstable >= 1);                                                   // what was measured since the last good canary is not trusted ...
    CHECK(fine >= 1);                                                       // ... and what was verified before it is kept
    for (const auto& w : r.records) if (w.status == Status::Unstable) CHECK(w.note.find("stopped replaying") != std::string::npos || w.note.find("stopped while") != std::string::npos);
}
TEST(canaries_that_pass_do_not_change_the_result) {
    toy::Game g1; g1.lvl = threeSpikes();
    toy::Game g2; g2.lvl = threeSpikes();
    EngineOptions a = quick(); a.canaryEvery = 0;
    EngineOptions b = quick(); b.canaryEvery = 7;
    Engine e1(g1, threeJumps(), a, hdr()), e2(g2, threeJumps(), b, hdr());
    e1.run(); e2.run();
    CHECK(e2.result().complete && e2.result().header.canaries > 3);
    CHECK_EQ(e1.result().records.size(), e2.result().records.size());
    for (size_t i = 0; i < e1.result().records.size(); i++) CHECK(e1.result().records[i].effective == e2.result().records[i].effective && e1.result().records[i].status == e2.result().records[i].status);
}

// ---- budget, cancel, slicing, resume --------------------------------------------------------------------------------------------------------
TEST(a_trial_budget_stops_the_run_and_says_so) {
    toy::Game g; g.lvl = threeSpikes();
    EngineOptions o = quick(); o.maxTrials = 60;
    Engine e(g, threeJumps(), o, hdr());
    e.run();
    const auto& r = e.result();
    CHECK(r.abortCode == "TRIAL_BUDGET" && !r.complete && e.trials() == 60);
    CHECK(!r.records.empty() && r.records.size() < 6);
    CHECK(r.records.front().status == Status::Exact);                       // finished windows are kept
    CHECK(r.records.back().status == Status::Unknown && r.records.back().note.find("stopped") != std::string::npos);   // the one in progress claims nothing
}
TEST(cancel_stops_after_the_trial_in_flight_and_keeps_finished_windows) {
    toy::Game g; g.lvl = threeSpikes();
    Engine e(g, threeJumps(), quick(), hdr());
    int steps = 0;
    while (e.step()) { if (++steps == 90) e.cancel(); }
    CHECK(e.result().abortCode == "CANCELLED" && !e.result().complete && !e.result().records.empty());
    CHECK(!e.step());                                                      // finished means finished
}
TEST(sliced_runs_give_the_same_windows) {
    toy::Game g1; g1.lvl = threeSpikes();
    toy::Game g2; g2.lvl = threeSpikes(); g2.sliceTicks = 37;             // every trial is answered "pending" many times
    Engine e1(g1, threeJumps(), quick(), hdr()), e2(g2, threeJumps(), quick(), hdr());
    e1.run();
    size_t steps = 0;
    while (e2.step()) steps++;
    CHECK(steps > e1.trials() * 3);
    CHECK(e2.result().complete && e2.trials() == e1.trials());
    CHECK_EQ(e1.result().records.size(), e2.result().records.size());
    for (size_t i = 0; i < e1.result().records.size(); i++) {
        CHECK(e1.result().records[i].effective == e2.result().records[i].effective && e1.result().records[i].raw == e2.result().records[i].raw);
        CHECK(e1.result().records[i].status == e2.result().records[i].status && e1.result().records[i].trials == e2.result().records[i].trials);
    }
}
TEST(cancel_abandons_a_trial_in_flight) {
    toy::Game g; g.lvl = threeSpikes(); g.sliceTicks = 20;
    Engine e(g, threeJumps(), quick(), hdr());
    for (int i = 0; i < 5; i++) e.step();                                   // somewhere inside the first baseline replay
    e.cancel();
    CHECK(!e.step());
    CHECK(e.result().abortCode == "CANCELLED");
}
TEST(resume_keeps_finished_windows_of_the_same_measurement) {
    toy::Game g; g.lvl = threeSpikes();
    Engine first(g, threeJumps(), quick(), hdr());
    first.run();
    toy::Game g2; g2.lvl = threeSpikes();
    Engine again(g2, threeJumps(), quick(), hdr());
    again.resumeFrom(first.result());
    again.run();
    CHECK(again.result().complete && again.result().records.size() == 6);
    CHECK(again.trials() < first.trials() / 3);                             // baseline + dead clicks only, no window was measured again
    for (size_t i = 0; i < 6; i++) CHECK(again.result().records[i].effective == first.result().records[i].effective);
    CHECK(!again.result().notes.empty());
    // other settings = another measurement: nothing is taken over
    toy::Game g3; g3.lvl = threeSpikes();
    EngineOptions o = quick(); o.search.scanRange = 9;
    Engine other(g3, threeJumps(), o, hdr());
    other.resumeFrom(first.result());
    other.run();
    CHECK(other.trials() > first.trials() / 2 && other.result().notes.empty());
    // a different macro: nothing is taken over either
    toy::Game g4; g4.lvl = threeSpikes();
    auto changed = threeJumps(); changed[0].tick = 141;
    Engine diff(g4, changed, quick(), hdr());
    diff.resumeFrom(first.result());
    diff.run();
    CHECK(diff.result().notes.empty());
}
TEST(only_a_range_of_inputs_is_analysed_on_request) {
    toy::Game g; g.lvl = threeSpikes();
    EngineOptions o = quick(); o.firstInput = 2; o.lastInput = 3;
    Engine e(g, threeJumps(), o, hdr());
    e.run();
    CHECK(e.result().complete && e.result().records.size() == 2 && e.result().records[0].input == 2 && e.result().records[1].input == 3);
}
TEST(too_many_unjudgeable_runs_in_a_row_stop_the_analysis) {
    toy::Game g; g.lvl = threeSpikes();
    g.tamper = [](TrialReport& r, const TrialRequest& rq, long long idx) { if (idx > 4 && !rq.wantTrace && !rq.toCompletion) { r.end = Termination::Invalid; r.invalidWhy = "the step was not 1/240 s"; } };
    EngineOptions o = quick(); o.pruneDead = false;
    Engine e(g, threeJumps(), o, hdr());
    e.run();
    CHECK(e.result().abortCode == "TOO_MANY_INVALID" && !e.result().complete);
    CHECK(!e.result().records.empty() && e.result().records.back().status == Status::Unknown);
}

// ---- neighbours are per player ---------------------------------------------------------------------------------------------------------------
TEST(a_press_is_limited_by_the_next_input_of_the_SAME_player_only) {
    toy::Game g; g.lvl = spikeLevel();
    auto base = buildBaseline(g, oneJump()); CHECK(base.ok);
    std::vector<InputEvent> in = {press(100, 0), InputEvent{101, 1, Edge::Press, 1}, release(150, 2), InputEvent{152, 1, Edge::Release, 3}};
    SearchOptions so;
    InputSearch p1(base.rec, in, 0, so);                                    // player 1's press: its release is at 150, the other player's press at 101 is irrelevant
    CHECK_EQ(p1.reachLate(), 49);
    CHECK_EQ(p1.reachEarly(), -60);                                         // nothing before it, capped by the extension limit (100 > 60 ticks of room)
    InputSearch p2(base.rec, in, 1, so);                                    // player 2's press: its own release is at 152 (offset 51), no earlier input of player 2
    CHECK_EQ(p2.reachLate(), 50);
    CHECK_EQ(p2.reachEarly(), -60);
}
