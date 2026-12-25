// Phase I tests (v0.4.15): the wave's SIZE in the wave rule, the list of every run of a window, and the GRID TEST. Every verdict is compared with an exhaustive run of the
// toy game (which does not use the library). The toy is not Geometry Dash.
#include <algorithm>
#include <cmath>
#include <random>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"

using namespace gdfwr::fw;
using namespace th;

namespace {

constexpr int kEnd = 200, kMini = 80;
std::vector<InputEvent> miniMacro() { return {press(20, 0), release(60, 1), press(100, 2), release(120, 3), press(140, 4), release(160, 5)}; }
// A corridor around the recorded path: wide up to tick 101, then `tight` units either side. The height is computed here by hand, not through the toy.
toy::Level miniLevel(int tight = 2, int miniFrom = kMini) {
    const auto in = miniMacro();
    toy::Level l;
    l.wave = true;
    l.endX = kEnd;
    l.miniFrom = miniFrom;
    l.corridor.resize(kEnd + 2);
    int y = 0, dir = -1;
    size_t j = 0;
    for (int t = 0; t <= kEnd; t++) {
        l.corridor[size_t(t)] = {y - (t > 101 ? tight : 40), y + (t > 101 ? tight : 40)};
        while (j < in.size() && in[j].tick <= t) { dir = in[j].edge == Edge::Press ? 1 : -1; j++; }
        y += dir * (t >= miniFrom ? 2 : 1);
    }
    l.corridor[kEnd + 1] = {y - 40, y + 40};
    return l;
}
toy::Game miniGame(int tight = 2) { toy::Game g; g.lvl = miniLevel(tight); g.lvl.startMode = 4; g.reportsMode = true; return g; }
ResultHeader hdr() { ResultHeader h; h.modVersion = "test"; h.macroHash = 21; return h; }
EngineOptions waveOptions() {
    EngineOptions o;
    o.canaryEvery = 0;
    o.search.model = WindowModel::Linked;
    o.search.scanRange = 5;
    o.waveRule = true;
    o.waveLocal = true;
    return o;
}
ResultStore measure(toy::Game& g, const EngineOptions& o, std::vector<InputEvent> in = miniMacro()) {
    Engine e(g, std::move(in), o, hdr());
    e.run();
    return e.result();
}
// The inputs of one run of a window: the click moved by tau, its partner (the next input) by partnerShift.
std::vector<InputEvent> runInputs(std::vector<InputEvent> in, size_t i, const RunRec& m) {
    in[i].tick += m.tau;
    if (m.partnerShift != kPartnerStayed) in[i + 1].tick += m.partnerShift;
    std::stable_sort(in.begin(), in.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
    return in;
}
// Samples built by hand: straight pieces, each with a recorded speed and the movement per tick.
struct Piece { int ticks; float vy, move; };
BaselineRecord samplesOf(const std::vector<Piece>& pieces, int mode = 4, bool sideways = false) {
    BaselineRecord b;
    float pos = 100.f, vy = pieces.front().vy;
    auto add = [&]() {
        gdfwr::Sample s;
        (sideways ? s.x1 : s.y1) = pos;
        s.vy1 = vy;
        s.mode1 = mode + (sideways ? 16 : 0);
        b.samples.push_back(s);
    };
    add();
    for (const auto& p : pieces)
        for (int i = 0; i < p.ticks; i++) { pos += p.move; vy = p.vy; add(); }
    return b;
}

}  // namespace

// ---- the wave's size -----------------------------------------------------------------------------------------------------------------------------
TEST(a_turn_in_a_mini_wave_is_twice_as_large_as_its_recorded_speed_says) {
    // the numbers of the level "wave": a release in the normal wave at 2x (yv 6.456, 1.614 a tick), then a press in the mini wave at 3x (yv 7.8, 3.9 a tick)
    const auto b = samplesOf({{10, 6.456f, 1.614f}, {10, -6.456f, -1.614f}, {10, -7.8f, -3.9f}, {10, 7.8f, 3.9f}});
    const std::vector<InputEvent> in = {release(10, 1), press(30, 2)};
    const double r = wavePartnerRatio(b, in, 0, 1);
    CHECK_MSG(std::fabs(r - (6.456 / 7.8) * 0.5) < 1e-3, std::to_string(r));   // 0.414; 0.828 without the size
    CHECK(std::fabs(wavePartnerRatio(b, in, 1, 0) - 1.0 / r) < 1e-3);
    // the same speeds with the same size: the ratio of the speeds, as before
    const auto same = samplesOf({{10, 6.456f, 1.614f}, {10, -6.456f, -1.614f}, {10, -7.8f, -1.95f}, {10, 7.8f, 1.95f}});
    CHECK(std::fabs(wavePartnerRatio(same, in, 0, 1) - 6.456 / 7.8) < 1e-3);
    // a sideways wave moves along x
    const auto side = samplesOf({{10, 6.456f, 1.614f}, {10, -6.456f, -1.614f}, {10, -7.8f, -3.9f}, {10, 7.8f, 3.9f}}, 4, true);
    CHECK(std::fabs(wavePartnerRatio(side, in, 0, 1) - r) < 1e-3);
}

TEST(a_step_cut_short_by_a_surface_does_not_change_the_size) {
    // the step before the second click is cut to half (the wave reaches a floor): the other step beside the click still says "normal"
    const auto b = samplesOf({{10, 1.f, 1.f}, {19, -1.f, -1.f}, {1, -1.f, -0.5f}, {10, 1.f, 1.f}});
    CHECK_EQ(wavePartnerRatio(b, {release(10, 1), press(30, 2)}, 0, 1), 1.0);
    // a movement that is neither the same nor double (a slope, a step cut short on both sides) applies no size factor
    const auto odd = samplesOf({{10, 1.f, 1.f}, {20, -1.f, -1.f}, {10, 1.f, 1.45f}});
    CHECK_EQ(wavePartnerRatio(odd, {release(10, 1), press(31, 2)}, 0, 1), 1.0);
}

TEST(the_toy_mini_section_halves_the_partner_offset) {
    auto g = miniGame();
    const auto b = buildBaseline(g, miniMacro());
    CHECK(b.ok);
    if (!b.ok) return;
    CHECK_EQ(wavePartnerRatio(b.rec, miniMacro(), 1, 2), 0.5);       // normal release, mini press
    CHECK_EQ(wavePartnerRatio(b.rec, miniMacro(), 2, 3), 1.0);       // both mini
    // the first press leaves the toy's starting fall (speed -1 already): two slopes, like its release
    CHECK_EQ(wavePartnerRatio(b.rec, miniMacro(), 0, 1), 1.0);
}

TEST(the_window_of_a_click_before_a_size_change_keeps_the_height_and_equals_the_exhaustive_truth) {
    auto g = miniGame(2);
    const auto r = measure(g, waveOptions());
    CHECK(r.complete && r.header.options.waveSize);
    const WindowRecord* w = r.find(1);                                 // the release at 60, partner: the press at 100 in the mini wave
    CHECK(w != nullptr);
    if (!w) return;
    CHECK(w->effective.contains(2) && w->effective.contains(-2));
    // every offset of the window passes with SOME partner move, and every offset next to it fails with every partner move (the exhaustive toy)
    const auto p = w->primaryEffective();
    CHECK(p.has_value());
    auto some = [&](int tau) {
        for (int s = -30; s <= 19; s++) {
            RunRec m; m.tau = tau; m.partnerShift = s;
            const auto f = g.runFull(runInputs(miniMacro(), 1, m));
            if (!f.died && f.endTick >= 0) return true;
        }
        return false;
    };
    if (p) for (int tau = p->lo; tau <= p->hi; tau++) CHECK_MSG(some(tau), std::to_string(tau));
    // with the equal move only (ratio 1, what 0.4.14 did across a size change) an offset of 2 leaves the wave 4 units off and dies
    RunRec equal; equal.tau = 2; equal.partnerShift = 2;
    CHECK(g.runFull(runInputs(miniMacro(), 1, equal)).died);
    RunRec half; half.tau = 2; half.partnerShift = 1;
    CHECK(!g.runFull(runInputs(miniMacro(), 1, half)).died);
}

// ---- every run of a window -----------------------------------------------------------------------------------------------------------------------
TEST(every_run_of_a_window_is_kept_with_what_the_exhaustive_toy_says_about_it) {
    auto g = miniGame(1);                                               // tight enough that some first partner moves fail and another one is tried
    const auto r = measure(g, waveOptions());
    size_t variants = 0, deaths = 0;
    for (const auto& w : r.records) {
        const size_t removal = w.edge == Edge::Press ? 1 : 0;           // the comparison run without the click is not a run of a moved click
        CHECK_EQ(w.runs.size() + removal, size_t(w.trials));
        for (const auto& s : w.samples) {
            if (s.tau == 0) continue;                                   // the recorded macro: proven by the baseline, not run again
            const auto n = std::count_if(w.runs.begin(), w.runs.end(), [&](const RunRec& m) { return m.tau == s.tau && m.kind == RunKind::Search; });
            CHECK(n >= 1);
            if (n > 1) variants++;
        }
        for (const auto& m : w.runs) {
            const auto f = g.runFull(runInputs(miniMacro(), w.input, m));
            if (m.verdict == Verdict::Death) { deaths++; CHECK(f.died); CHECK_EQ(f.deathTick, int(m.deathTick)); }
            else if (m.verdict == Verdict::Pass && m.proof == PassProof::Completed) CHECK(!f.died && f.endTick >= 0);
            else if (m.verdict == Verdict::Pass) CHECK(m.proof == PassProof::Local || m.proof == PassProof::Rejoined);
        }
    }
    CHECK(variants > 0 && deaths > 0);
}

// ---- the grid test -------------------------------------------------------------------------------------------------------------------------------
namespace {
EngineOptions gridOptions(std::vector<int> ticks, int range = 3, int canaryEvery = 10) {
    auto o = waveOptions();
    o.canaryEvery = canaryEvery;
    o.gridTicks = std::move(ticks);
    o.gridRange = range;
    return o;
}
// every row against the toy, run on its own: verdict, death tick, and which combinations may not be run at all
void checkAgainstToy(const toy::Game& g, const ResultStore& r) {
    const auto& gr = r.grid;
    for (size_t k = 0; k < gr.rows.size(); k++) {
        const auto off = gridOffsets(k, gr.inputs.size(), gr.range);
        auto in = r.inputs;
        for (size_t j = 0; j < off.size(); j++) in[gr.inputs[j]].tick += off[j];
        bool ordered = true;
        for (size_t i = 1; i < in.size(); i++) ordered = ordered && in[i].tick > in[i - 1].tick;
        CHECK_EQ(gr.rows[k].skipped, !ordered);
        if (gr.rows[k].skipped) continue;
        const auto f = g.runFull(in);
        CHECK_EQ(gr.rows[k].verdict == Verdict::Pass, !f.died && f.endTick >= 0);
        CHECK_EQ(int(gr.rows[k].deathTick), f.died ? f.deathTick : -1);
    }
}
}  // namespace

TEST(the_grid_runs_every_combination_and_agrees_with_the_toy) {
    auto g = miniGame(3);
    const auto r = measure(g, gridOptions({60, 100, 120}));
    CHECK(r.complete && r.grid.complete && r.grid.note.empty());
    CHECK(r.grid.inputs == std::vector<uint32_t>({1, 2, 3}));
    CHECK_EQ(r.grid.planned(), uint64_t(343));
    CHECK_EQ(r.grid.rows.size(), size_t(343));
    checkAgainstToy(g, r);
    CHECK(r.grid.rows[171].verdict == Verdict::Pass);                  // the middle row is the recorded macro
    CHECK(gridOffsets(171, 3, 3) == std::vector<int>({0, 0, 0}));
    CHECK(gridOffsets(1, 3, 3) == std::vector<int>({-3, -3, -2}));      // the last click changes fastest
    CHECK(r.header.canaries >= 343 / 10);
    // the grid changes no window
    auto g2 = miniGame(3);
    auto o = waveOptions(); o.canaryEvery = 10;
    const auto plain = measure(g2, o);
    CHECK(!plain.grid.asked());
    CHECK_EQ(plain.records.size(), r.records.size());
    for (size_t i = 0; i < plain.records.size() && i < r.records.size(); i++) CHECK(plain.records[i].effective == r.records[i].effective && plain.records[i].runs == r.records[i].runs);
}

TEST(combinations_that_would_reorder_clicks_are_listed_as_not_run) {
    auto g = miniGame(3);
    g.lvl.corridor.clear();                                             // no walls: this macro has its own path, and only the order rule is tested
    const auto in = std::vector<InputEvent>{press(20, 0), release(60, 1), press(100, 2), release(103, 3), press(140, 4), release(160, 5)};
    const auto r = measure(g, gridOptions({100, 103}, 3, 0), in);
    CHECK(r.grid.asked());
    if (!r.complete || r.grid.rows.empty()) { CHECK_MSG(false, r.abortMessage + r.grid.note); return; }
    size_t skipped = 0;
    for (const auto& row : r.grid.rows) skipped += row.skipped;
    CHECK_EQ(r.grid.rows.size(), size_t(49));
    CHECK_EQ(skipped, size_t(10));                                     // offsets (a, b) with b - a <= -3: 4 + 3 + 2 + 1
    checkAgainstToy(g, r);
}

TEST(a_grid_that_cannot_be_run_says_why_and_the_windows_are_still_complete) {
    auto g = miniGame(3);
    const auto missing = measure(g, gridOptions({60, 61}));
    CHECK(missing.complete && !missing.grid.complete && missing.grid.rows.empty());
    CHECK(missing.grid.note.find("no click at tick 61") != std::string::npos);
    const auto many = measure(g, gridOptions({20, 60, 100, 120, 140}));
    CHECK(many.complete && many.grid.rows.empty() && many.grid.note.find("at most 4") != std::string::npos);
    auto o = gridOptions({});
    o.gridError = "bad list";
    const auto bad = measure(g, o);
    CHECK(bad.complete && bad.grid.note == "bad list");
    CHECK(gridSummaryLines(bad).size() == size_t(1) && gridSummaryLines(bad)[0] == "Grid test not run: bad list.");
}

TEST(the_list_of_ticks_is_read_strictly) {
    std::string err;
    CHECK(parseTickList("581, 620, 671", err) == std::vector<int>({581, 620, 671}) && err.empty());
    CHECK(parseTickList("  581;620\t671 ", err) == std::vector<int>({581, 620, 671}) && err.empty());
    CHECK(parseTickList("", err).empty() && err.empty());
    CHECK(parseTickList("-3", err).empty() && !err.empty());
    err.clear();
    CHECK(parseTickList("581,abc", err).empty() && !err.empty());
    err.clear();
    CHECK(parseTickList("99999999999999999999", err).empty() && !err.empty());
}

TEST(cancelling_or_running_out_of_budget_during_the_grid_keeps_the_windows) {
    auto g = miniGame(3);
    Engine e(g, miniMacro(), gridOptions({60, 100, 120}), hdr());
    while (e.step() && !(e.progress().phase == Phase::Grid && e.progress().done >= 40)) {}
    CHECK_EQ(e.progress().total, size_t(343));
    e.cancel();
    e.run();
    const auto& r = e.result();
    CHECK(r.complete && r.abortCode.empty());
    CHECK(!r.grid.complete && r.grid.rows.size() >= 40 && r.grid.rows.size() < 343);
    CHECK(r.grid.note.find("cancelled") != std::string::npos);
    for (const auto& w : r.records) CHECK(w.status == Status::Exact || w.status == Status::AtLeast);
    checkAgainstToy(g, r);
    // the budget: enough for every window, not for the grid
    auto g2 = miniGame(3);
    const auto whole = measure(g2, gridOptions({60}, 3, 0));
    auto o = gridOptions({60, 100, 120}, 3, 0);
    o.maxTrials = whole.header.trials + 5;
    const auto b = measure(g2, o);
    CHECK(b.complete && !b.grid.complete && b.grid.note.find("budget") != std::string::npos && !b.grid.rows.empty());
    // ... not even for the windows: the grid says it was not reached
    o.maxTrials = 10;
    const auto early = measure(g2, o);
    CHECK(!early.complete && early.abortCode == "TRIAL_BUDGET" && early.grid.note.find("before the grid test") != std::string::npos);
}

TEST(a_game_that_stops_repeating_itself_during_the_grid_throws_away_the_unchecked_combinations) {
    auto g = miniGame(3);
    const auto clean = measure(g, gridOptions({60}, 1, 10));
    const long long windowRuns = (long long)clean.header.trials - 3 - 1;   // all runs up to the first grid combination (3 combinations and the last check follow)
    auto bad = miniGame(3);
    long long seen = 0;
    size_t gridRuns = 0, checkedRuns = 0;   // grid runs made, and how many of them a later good check covers
    bad.tamper = [&](TrialReport& rep, const TrialRequest& rq, long long) {
        seen++;
        if (rq.tag.rfind("grid test", 0) == 0) gridRuns++;
        if (!rq.wantTrace || rep.hashes.empty()) return;
        if (seen > windowRuns + 100) rep.hashes[rep.hashes.size() / 2] ^= 1;   // from then on every check fails
        else checkedRuns = gridRuns;
    };
    const auto r = measure(bad, gridOptions({60, 100, 120}, 3, 10));
    CHECK(r.complete);
    CHECK(!r.grid.complete && r.grid.note.find("thrown away") != std::string::npos);
    CHECK(r.grid.rows.size() > 0 && r.grid.rows.size() < 343);
    size_t kept = 0;
    for (const auto& row : r.grid.rows) kept += !row.skipped;
    CHECK(checkedRuns > 0 && checkedRuns < gridRuns);
    CHECK_EQ(kept, checkedRuns);   // nothing that was run after the last good check is kept
    for (const auto& w : r.records) CHECK(w.status != Status::Unstable);
}

TEST(the_grid_is_the_same_when_the_game_answers_in_slices) {
    auto a = miniGame(3), b = miniGame(3);
    b.sliceTicks = 17;
    CHECK(measure(a, gridOptions({60, 100}, 2)).grid == measure(b, gridOptions({60, 100}, 2)).grid);
}

// ---- files ---------------------------------------------------------------------------------------------------------------------------------------
TEST(format_6_keeps_the_runs_and_the_grid_and_older_layouts_leave_them_out) {
    auto g = miniGame(3);
    const auto r = measure(g, gridOptions({60, 100}, 2));
    const auto bytes = serializeResult(r);
    CHECK_EQ(int(bytes[0]), 7);
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(r, back) && newFieldsEqual(r, back) && back.header.options.waveSize);
    CHECK(serializeResult(back) == bytes);
    for (size_t n = 0; n < bytes.size(); n += (n < 300 ? 1 : 7)) CHECK_MSG(!parseResult(bytes.data(), n, back, err), "length " + std::to_string(n));
    std::mt19937 rng(7);
    int rejected = 0;
    for (int i = 0; i < 4000; i++) {
        auto m = bytes;
        for (int k = 0, flips = 1 + int(rng() % 3); k < flips; k++) m[rng() % m.size()] ^= uint8_t(1u << (rng() % 8));
        ResultStore out; std::string e2;
        if (parseResult(m.data(), m.size(), out, e2)) {
            CHECK(out.grid.rows.size() <= out.grid.planned());
            for (uint32_t x : out.grid.inputs) CHECK(x < out.inputs.size());
            if (out.grid.asked() && !out.grid.inputs.empty()) { (void)toGridCsv(out); (void)gridSummaryLines(out); }
            (void)toRunsCsv(out);
        } else rejected++;
    }
    CHECK(rejected > 500);
    const auto old = serializeResult(r, 5);
    CHECK_EQ(int(old[0]), 5);
    CHECK_MSG(parseResult(old.data(), old.size(), back, err), err);
    CHECK(!back.grid.asked() && !back.header.options.waveSize);
    for (const auto& w : back.records) CHECK(w.runs.empty());
}

TEST(a_stopped_result_made_without_the_wave_size_is_not_taken_over) {
    auto g = miniGame(3);
    const auto r = measure(g, waveOptions());
    auto old = r;
    old.complete = false;
    old.header.options.waveSize = false;                               // as a 0.4.14 save point reads
    Engine a(g, miniMacro(), waveOptions(), hdr());
    a.resumeFrom(old);
    a.run();
    CHECK(a.trials() == uint64_t(r.header.trials));
    auto same = r;
    same.complete = false;
    Engine b(g, miniMacro(), waveOptions(), hdr());
    b.resumeFrom(same);
    b.run();
    CHECK(b.trials() < uint64_t(r.header.trials) / 3);
    CHECK(newFieldsEqual(b.result(), r));                              // the runs of a taken-over window come with it
}

TEST(the_exports_name_every_tick_that_was_run) {
    auto g = miniGame(3);
    const auto r = measure(g, gridOptions({60, 100}, 2));
    const std::string runs = toRunsCsv(r), grid = toGridCsv(r), json = toJson(r);
    size_t total = 0;
    for (const auto& w : r.records) total += w.runs.size();
    CHECK_EQ(size_t(std::count(runs.begin(), runs.end(), '\n')), total + 1);
    CHECK(runs.rfind("input,edge,tick,run_tick,partner_tick,partner_run_tick,kind,verdict,proof,death_tick\n", 0) == 0);
    CHECK(runs.find("\n1,release,60,62,100,101,search,") != std::string::npos);    // offset +2 of the release at 60 with its half-size partner move
    CHECK_EQ(size_t(std::count(grid.begin(), grid.end(), '\n')), size_t(26));
    CHECK(grid.rfind("combination,click_at_60,click_at_100,verdict,death_tick\n1,58,98,", 0) == 0);
    CHECK(json.find("\"runs\": [{\"tau\":") != std::string::npos && json.find("\"grid\": {\"inputs\": [1,2]") != std::string::npos && json.find("\"waveSize\": true") != std::string::npos);
    const auto lines = gridSummaryLines(r, 2);
    CHECK(lines.size() >= size_t(3));
    CHECK(lines[0].find("Grid test of the clicks at ticks 60, 100") == 0);
    CHECK(lines[1].rfind("passes: ", 0) == 0);
}
