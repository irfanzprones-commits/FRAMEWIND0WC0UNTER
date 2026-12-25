// v0.4.17, Use Practice Mode (analysis/PracticeStart.hpp): starting the trials from a snapshot must change the COST of an analysis and nothing else.
// Every test compares with the same analysis run from the level start. The toy game is not Geometry Dash: these prove the logic, not the game's checkpoints.
#include <cmath>

#include "ToyGame.hpp"
#include "analysis_helpers.hpp"
#include "analysis/Engine.hpp"
#include "analysis/PracticeStart.hpp"
#include "check.hpp"

using namespace gdfwr::fw;
using toy::press;
using toy::release;

namespace {
// Jumps over spikes, spread over a long level: inputs at 190, 490, 790, 1090 (+8 each release). The checkpoint in these tests is at tick 700.
toy::Level longLevel() {
    toy::Level l;
    l.endX = 1300;
    for (int x : {200, 500, 800, 1100}) l.spikes.push_back({x, 2, 30});
    return l;
}
std::vector<InputEvent> fourJumps() {
    std::vector<InputEvent> in;
    uint32_t q = 0;
    for (int t : {190, 490, 790, 1090}) { in.push_back(press(t, q++)); in.push_back(release(t + 8, q++)); }
    return in;
}
constexpr int kCheckpoint = 700;

struct Out {
    ResultStore store;
    long long ticks = 0, restores = 0;
    bool active = false;
    int start = -1;
    std::string why;
};

EngineOptions options(const std::vector<InputEvent>& in, int checkpoint) {
    EngineOptions o;
    if (checkpoint > 0) o.firstInput = int(firstInputAtOrAfter(in, checkpoint));
    return o;
}

Out analyze(toy::Game g, const std::vector<InputEvent>& in, int checkpoint, bool tier, EngineOptions o, const ResultStore* keep = nullptr) {
    std::unique_ptr<CheckpointSimulator> t;
    ISimulator* sim = &g;
    if (tier) {
        t = std::make_unique<CheckpointSimulator>(g, practiceCaptureTicks(in, checkpoint, o.search.scanRange + 2));
        sim = t.get();
    }
    Engine e(*sim, in, o, {});
    if (keep) e.keepOutsideRange(*keep);
    e.run();
    Out out;
    out.store = e.result();
    out.ticks = g.ticks;
    out.restores = g.restores;
    if (t) { out.active = t->active(); out.start = t->startTick(); out.why = t->whyOff(); }
    return out;
}
Out analyze(const toy::Game& g, const std::vector<InputEvent>& in, int checkpoint, bool tier) { return analyze(g, in, checkpoint, tier, options(in, checkpoint)); }

// Every record of both, field by field (not the header: the cost differs on purpose).
void sameWindows(const ResultStore& a, const ResultStore& b) {
    CHECK(a.complete && b.complete);
    CHECK_EQ(a.records.size(), b.records.size());
    if (a.records.size() != b.records.size()) return;
    ResultStore x = a, y = b;
    y.header = x.header;
    y.notes = x.notes;
    CHECK(th::sameStore(x, y));
    CHECK(th::newFieldsEqual(x, y));
}
toy::Game game(toy::Level l = longLevel()) { toy::Game g; g.lvl = std::move(l); return g; }
}  // namespace

TEST(practice_capture_ticks_avoid_held_buttons_and_fresh_releases) {
    const std::vector<InputEvent> in = {press(300, 0), release(400, 1), press(420, 2), release(500, 3)};
    CHECK(practiceCaptureTicks(in, 239, 0).empty());
    CHECK_EQ(practiceCaptureTicks(in, 402, 0).front(), 402);      // two ticks after the release
    CHECK_EQ(practiceCaptureTicks(in, 401, 0).front(), 300);      // one tick after it, and held before: back to the last free tick
    CHECK_EQ(practiceCaptureTicks(in, 350, 0).front(), 300);      // the press of tick 300 is applied AFTER the snapshot
    const auto many = practiceCaptureTicks(in, 700, 14);
    CHECK_EQ(many.size(), size_t(kPracticeCandidates));
    CHECK_EQ(many.front(), 686);
    for (size_t i = 1; i < many.size(); i++) CHECK(many[i - 1] - many[i] >= kPracticeSpacing);
    // two players: either one holding is enough
    std::vector<InputEvent> two = {InputEvent{300, 1, Edge::Press, 0}, InputEvent{600, 1, Edge::Release, 1}};
    CHECK_EQ(practiceCaptureTicks(two, 500, 0).front(), 300);
}

TEST(practice_first_difference_and_first_input) {
    const auto in = fourJumps();
    CHECK_EQ(firstDifferentTick(in, in), INT_MAX);
    CHECK_EQ(firstDifferentTick(in, movedInputs(in, 4, -3)), 787);
    CHECK_EQ(firstDifferentTick(in, movedInputs(in, 4, 3)), 790);
    CHECK_EQ(firstInputAtOrAfter(in, kCheckpoint), size_t(4));
    CHECK_EQ(firstInputAtOrAfter(in, 5000), in.size());
}

TEST(practice_start_gives_the_same_windows_for_far_less_work) {
    const auto in = fourJumps();
    const Out full = analyze(game(), in, kCheckpoint, false);
    const Out fast = analyze(game(), in, kCheckpoint, true);
    CHECK_MSG(fast.active, fast.why);
    CHECK(fast.restores > 0);
    CHECK_EQ(fast.start, kCheckpoint - 14);
    sameWindows(full.store, fast.store);
    CHECK_EQ(fast.store.records.size(), size_t(4));                // only the two jumps after the checkpoint
    for (const auto& r : fast.store.records) {
        CHECK(r.tick >= kCheckpoint);
        CHECK(std::fabs(r.progress - float(r.tick) / float(fast.store.header.baselineEndTick)) < 1e-6f);   // the true place in the level
    }
    CHECK_MSG(double(fast.ticks) < 0.75 * double(full.ticks), std::to_string(fast.ticks) + " vs " + std::to_string(full.ticks));
    // and the same windows as a whole-level analysis has for those clicks
    const Out whole = analyze(game(), in, 0, false);
    CHECK_EQ(whole.store.records.size(), in.size());
    for (size_t i = 0; i < fast.store.records.size(); i++) {
        CHECK(fast.store.records[i].effective == whole.store.records[i + 4].effective);
        CHECK(fast.store.records[i].raw == whole.store.records[i + 4].raw);
        CHECK_EQ(fast.store.records[i].tick, whole.store.records[i + 4].tick);
    }
}

TEST(practice_start_is_the_same_when_the_game_answers_in_slices) {
    const auto in = fourJumps();
    toy::Game g = game();
    g.sliceTicks = 37;
    const Out full = analyze(game(), in, kCheckpoint, false);
    const Out fast = analyze(g, in, kCheckpoint, true);
    CHECK_MSG(fast.active, fast.why);
    sameWindows(full.store, fast.store);
}

TEST(practice_start_with_linked_clicks_in_a_wave_and_a_click_right_at_the_checkpoint) {
    toy::Level l;
    l.wave = true;
    l.endX = 900;
    l.corridor.assign(901, toy::Wall{-1000, 1000});
    std::vector<InputEvent> in;
    for (uint32_t i = 0; i < 40; i++) in.push_back(i % 2 ? release(20 * int(i) + 30, i) : press(20 * int(i) + 30, i));
    // the recorded height at each x, then a corridor around it
    {
        int y = 0;
        bool held = false;
        size_t next = 0;
        for (int t = 0; t < 900; t++) {
            while (next < in.size() && in[next].tick <= t) held = in[next++].edge == Edge::Press;
            y += held ? 1 : -1;
            l.corridor[size_t(t) + 1] = {y - 5, y + 5};
        }
    }
    const int cp = 430;                                            // 430 is itself the tick of an input: moving it earlier needs a run from 0%
    const Out full = analyze(game(l), in, cp, false);
    const Out fast = analyze(game(l), in, cp, true);
    CHECK_MSG(fast.active, fast.why);
    sameWindows(full.store, fast.store);
    CHECK(fast.ticks < full.ticks);
}

TEST(practice_start_falls_back_when_the_restore_is_not_exact) {
    const auto in = fourJumps();
    toy::Game g = game();
    g.restoreError = 1;
    const Out full = analyze(game(), in, kCheckpoint, false);
    const Out fast = analyze(g, in, kCheckpoint, true);
    CHECK(!fast.active);
    CHECK(!fast.why.empty());
    sameWindows(full.store, fast.store);
}

TEST(practice_start_falls_back_when_the_game_makes_no_snapshot) {
    const auto in = fourJumps();
    toy::Game g = game();
    g.canSnapshot = false;
    const Out full = analyze(game(), in, kCheckpoint, false);
    const Out fast = analyze(g, in, kCheckpoint, true);
    CHECK(!fast.active);
    CHECK_EQ(fast.restores, 0);
    sameWindows(full.store, fast.store);
}

TEST(practice_start_spot_check_catches_a_snapshot_that_only_fails_on_changed_runs) {
    const auto in = fourJumps();
    toy::Game g = game();
    // the unchanged macro is right from the snapshot; a changed run from it "dies" where a run from 0% would not
    g.tamper = [in](TrialReport& r, const TrialRequest& rq, long long) {
        if (rq.startTick > 0 && firstDifferentTick(in, *rq.inputs) != INT_MAX) { r.end = Termination::Died; r.deathTick = r.endTick; }
    };
    const Out full = analyze(game(), in, kCheckpoint, false);
    const Out fast = analyze(g, in, kCheckpoint, true);
    CHECK(!fast.active);
    CHECK(!fast.why.empty());
    sameWindows(full.store, fast.store);
}

TEST(practice_start_keeps_the_windows_before_the_checkpoint_of_an_earlier_result) {
    const auto in = fourJumps();
    const Out whole = analyze(game(), in, 0, false);
    const Out again = analyze(game(), in, kCheckpoint, true, options(in, kCheckpoint), &whole.store);
    CHECK_EQ(again.store.records.size(), in.size());
    for (size_t i = 0; i < in.size(); i++) {
        CHECK_EQ(size_t(again.store.records[i].input), i);
        CHECK(again.store.records[i].effective == whole.store.records[i].effective);
    }
    // a result of another measurement is not mixed in
    EngineOptions other = options(in, kCheckpoint);
    other.search.scanRange = 6;
    const Out not_kept = analyze(game(), in, kCheckpoint, true, other, &whole.store);
    CHECK_EQ(not_kept.store.records.size(), size_t(4));
}

TEST(practice_start_canaries_go_through_the_snapshot_and_catch_a_leak) {
    const auto in = fourJumps();
    EngineOptions o = options(in, kCheckpoint);
    o.canaryEvery = 10;
    toy::Game g = game();
    int canaries = 0;
    g.tamper = [&canaries, in](TrialReport& r, const TrialRequest& rq, long long) {
        // the second canary that starts at the snapshot no longer repeats
        if (rq.startTick > 0 && rq.wantTrace && firstDifferentTick(in, *rq.inputs) == INT_MAX && ++canaries == 3 && !r.hashes.empty()) r.hashes.back() ^= 1;
    };
    const Out fast = analyze(g, in, kCheckpoint, true, o);
    CHECK(canaries >= 3);                                          // the verify run and two canaries
    CHECK_EQ(fast.store.abortCode, std::string("DESYNC_DURING_ANALYSIS"));
}
