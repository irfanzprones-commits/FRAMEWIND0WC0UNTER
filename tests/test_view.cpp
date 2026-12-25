#include <limits>
// Integration tests: the results of the engine meet the rest of the mod - the real-playback gate, the per-click view (counters, rings), the file format.
// The engine runs against the toy game (tests/ToyGame.hpp); what is tested is the plumbing and its honesty, not Geometry Dash.
#include <filesystem>
#include <fstream>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"
#include "core/Analysis.hpp"
#include "core/FileIO.hpp"
#include "core/FwView.hpp"
#include "core/Metrics.hpp"
#include "core/Original.hpp"
#include "core/Session.hpp"
#include "wave_scenario.hpp"

using namespace gdfwr;

static GdfwrFile fileFromInputs(const std::vector<fw::InputEvent>& in, int endTick) {
    GdfwrFile f;
    f.header.rec = RecStatus::Completed;
    f.header.verify = VerifyStatus::Verified;
    f.header.modVersion = "test";
    f.level.levelId = 4242; f.level.name = "Test Level"; f.level.dataHash = 777; f.level.endTick = endTick;
    Segment s; s.id = 0; s.endTick = endTick; s.endReason = EndReason::Completion;
    f.macro.segments.push_back(s);
    for (const auto& i : in) {
        Event e; e.seq = i.seq; e.tick = e.editedTick = i.tick; e.player = i.player;
        e.type = i.edge == fw::Edge::Press ? EventType::Press : EventType::Release; e.source = "keyboard";
        f.macro.events.push_back(e);
    }
    f.macro.finalRun.exists = true;
    f.macro.finalRun.spans.push_back({0, 0, endTick});
    f.macro.macroHash = computeMacroHash(f.macro);
    return f;
}
static fw::EngineOptions quick() { fw::EngineOptions o; o.canaryEvery = 0; o.search.screenHorizon = 120; return o; }

struct Measured { GdfwrFile file; fw::ResultStore res; std::vector<Action> actions; };
static Measured measure(toy::Game& g, const std::vector<fw::InputEvent>& in, int endTick, fw::EngineOptions o = quick(), ViewOptions vo = {}) {
    Measured m;
    m.file = fileFromInputs(in, endTick);
    m.actions = makeActions(finalRunEvents(m.file.macro));
    fw::ResultHeader h; h.macroHash = m.file.macro.macroHash; h.modVersion = "test";
    fw::Engine e(g, inputsFromActions(m.actions), o, h);
    e.run();
    m.res = e.result();
    vo.macroHash = m.file.macro.macroHash;
    vo.modVersion = "test";
    m.file.fw = m.res;
    m.file.analysis = makeLegacyView(m.res, m.actions, vo);
    return m;
}
static toy::Level threeSpikes() { toy::Level l; l.endX = 450; l.spikes = {{150, 2, 30}, {250, 2, 30}, {350, 2, 30}}; return l; }
static std::vector<fw::InputEvent> threeJumps() { return {th::press(142, 0), th::release(150, 1), th::press(242, 2), th::release(250, 3), th::press(342, 4), th::release(350, 5)}; }
static std::string mapText(const std::string& m) { return m; }

// ---- the real-playback gate -------------------------------------------------------------------------------------------------------------------
static RealTrace traceFrom(const std::vector<Sample>& samples, uint64_t macroHash, int64_t level, TraceEnd end, size_t extra = 30, int shift = 0) {
    RealTrace t;
    t.begin(macroHash, level, "L", 0);
    const size_t n = samples.size() + extra;
    for (size_t i = 0; i < n; i++) {
        size_t src = size_t(std::clamp<long long>((long long)i + shift, 0, (long long)samples.size() - 1));
        Sample s = samples[src];
        if (i >= samples.size()) s.x1 += float(i - samples.size() + 1);   // the end animation goes on after the level end
        int idx = t.beginCall(int(i), double(i) / 240.0, 1.0f / 240.0f, 1.0f, 0, s);
        t.endCall(idx, double(i + 1) / 240.0);
    }
    t.finish(end);
    return t;
}
static fw::BaselineRecord toyBase(toy::Game& g, const std::vector<fw::InputEvent>& in) { auto b = th::buildBaseline(g, in); CHECK(b.ok); return b.rec; }

TEST(real_playback_gate_accepts_an_identical_run) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());
    auto tr = traceFrom(base.samples, 11, 4242, TraceEnd::Completed);
    auto c = compareWithRealPlayback(base, &tr, 11, 4242);
    CHECK(c.kind == fw::OriginalCheck::Kind::RealPlayback && c.ok);
    CHECK_EQ(c.ticksCompared, int(base.samples.size()));
    CHECK(describeOriginalCheck(c).find("equal to the real playback") != std::string::npos);
}
TEST(real_playback_gate_names_the_first_difference) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());
    auto samples = base.samples;
    samples[157].y1 += 0.5f;                                    // the real game was half a unit higher at tick 157 (and stays so)
    auto tr = traceFrom(samples, 11, 4242, TraceEnd::Completed);
    auto c = compareWithRealPlayback(base, &tr, 11, 4242);
    CHECK(c.kind == fw::OriginalCheck::Kind::RealPlayback && !c.ok && c.firstMismatchTick == 157);
    CHECK(c.detail.find("tick 157") != std::string::npos);
    auto t2 = traceFrom(base.samples, 11, 4242, TraceEnd::Completed, 30, 1);   // the real game is one tick ahead of the silent replay
    auto c2 = compareWithRealPlayback(base, &t2, 11, 4242);
    CHECK(!c2.ok && c2.firstMismatchTick >= 0 && !c2.detail.empty());
}
TEST(real_playback_that_died_contradicts_a_passing_silent_replay) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());
    auto tr = traceFrom(base.samples, 11, 4242, TraceEnd::Died, 0);
    auto c = compareWithRealPlayback(base, &tr, 11, 4242);
    CHECK(c.kind == fw::OriginalCheck::Kind::RealPlayback && !c.ok && c.detail.find("DIED") != std::string::npos);
}
TEST(real_playback_that_died_names_what_killed_the_player_in_the_refusal) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());
    auto tr = traceFrom(base.samples, 11, 4242, TraceEnd::Died, 0);
    tr.killer = "Killed by: object id 8 at (400, 105); player at (395, 130).";
    auto c = compareWithRealPlayback(base, &tr, 11, 4242);
    CHECK(!c.ok && c.detail.find("DIED at tick") != std::string::npos && c.detail.find("(Killed by: object id 8 at (400, 105); player at (395, 130).) while the silent replay reaches the end") != std::string::npos);
    tr.killer.clear();                                                          // no killer known: the text is the old one
    auto c2 = compareWithRealPlayback(base, &tr, 11, 4242);
    CHECK(c2.detail.find("Killed by") == std::string::npos && c2.detail.find("while the silent replay reaches the end of the level") != std::string::npos);
}
TEST(a_trace_that_is_not_evidence_is_not_used) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());
    const auto none = fw::OriginalCheck::Kind::None;
    CHECK(compareWithRealPlayback(base, nullptr, 11, 4242).kind == none);
    RealTrace empty; CHECK(compareWithRealPlayback(base, &empty, 11, 4242).kind == none);
    auto tr = traceFrom(base.samples, 11, 4242, TraceEnd::Completed);
    CHECK(compareWithRealPlayback(base, &tr, 12, 4242).kind == none);        // another macro
    CHECK(compareWithRealPlayback(base, &tr, 11, 9999).kind == none);        // another level
    for (TraceEnd e : {TraceEnd::Left, TraceEnd::Analyze, TraceEnd::Running}) { auto t = traceFrom(base.samples, 11, 4242, e); CHECK(compareWithRealPlayback(base, &t, 11, 4242).kind == none); }
    auto trunc = traceFrom(base.samples, 11, 4242, TraceEnd::Completed); trunc.truncated = true;
    CHECK(compareWithRealPlayback(base, &trunc, 11, 4242).kind == none);
    std::vector<Sample> half(base.samples.begin(), base.samples.begin() + base.samples.size() / 2);
    auto few = traceFrom(half, 11, 4242, TraceEnd::Completed, 0);              // saw only half of the ticks
    auto cf = compareWithRealPlayback(base, &few, 11, 4242);
    CHECK(cf.kind == none && cf.detail.find("saw only") != std::string::npos);
}
TEST(a_silent_replay_that_outlasts_the_real_playback_is_a_mismatch) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());
    std::vector<Sample> shorter(base.samples.begin(), base.samples.end() - 10);   // the real playback ends 10 ticks before the silent one (>= 95 % is still covered)
    auto tr = traceFrom(shorter, 11, 4242, TraceEnd::Completed, 0);
    auto c = compareWithRealPlayback(base, &tr, 11, 4242);
    CHECK(c.kind == fw::OriginalCheck::Kind::RealPlayback && !c.ok && c.detail.find("after the real playback ended") != std::string::npos);
}
TEST(the_engine_uses_the_real_playback_as_a_gate_end_to_end) {
    toy::Game g; g.lvl = threeSpikes();
    auto in = threeJumps();
    auto base = toyBase(g, in);
    auto good = traceFrom(base.samples, 11, 4242, TraceEnd::Completed);
    auto bad = base.samples; for (int t = 300; t < 400; t++) bad[size_t(t)].vy1 += 1;   // a DIFFERENT RUN from tick 300 on (v0.4.5: one short tick of it would be a settling difference)
    auto badTrace = traceFrom(bad, 11, 4242, TraceEnd::Completed);
    for (int round = 0; round < 2; round++) {
        toy::Game g2; g2.lvl = threeSpikes();
        fw::EngineOptions o = quick();
        o.baseline.requireRealPlayback = true;
        const RealTrace* tr = round == 0 ? &good : &badTrace;
        o.baseline.original = [tr](const fw::BaselineRecord& b) { return compareWithRealPlayback(b, tr, 11, 4242); };
        fw::Engine e(g2, in, o, fw::ResultHeader{});
        e.run();
        if (round == 0) CHECK(e.result().complete && e.result().header.originalCheck == "real-playback" && e.result().header.originalTicksCompared == 450);
        else CHECK(e.baselineFailure() && e.baselineFailure()->code == "BASELINE_ORIGINAL_MISMATCH" && e.baselineFailure()->tick == 300 && e.result().records.empty());
    }
}

// ---- v0.4.5: short settling differences (KOCMOC unleashed lay: 7 to 10 ticks of 2511 differ right after a landing, equal again afterwards) -------------------------
// The trace of a real playback whose samples differ from the silent replay's at the ticks in `at`: y is `dy` lower, the vertical speed is `dvy` higher.
static RealTrace settlingTrace(const std::vector<Sample>& base, const std::vector<int>& at, float dy, float dvy) {
    auto s = base;
    for (int t : at) { s[size_t(t)].y1 -= dy; s[size_t(t)].vy1 += dvy; }
    return traceFrom(s, 11, 4242, TraceEnd::Completed);
}
TEST(a_short_settling_difference_that_heals_is_accepted_and_said) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());                       // clicks at 142 .. 350, the level is 450 ticks long
    auto tr = settlingTrace(base.samples, {200, 202, 203, 205, 206}, 0.4655f, 5.827f);   // like KOCMOC: y 0.47 off, the vertical speed off by 5.8, nobody near
    auto c = compareWithRealPlayback(base, &tr, 11, 4242);
    CHECK(c.kind == fw::OriginalCheck::Kind::RealPlayback && c.ok);
    CHECK(c.transientTicks == 5 && c.transientFirst == 200 && c.transientLast == 206);
    CHECK(c.detail.find("5 of the") != std::string::npos && c.detail.find("settling") != std::string::npos);
    CHECK(describeOriginalCheck(c).find("equal to the real playback") != std::string::npos);
    auto strict = compareWithRealPlayback(base, &tr, 11, 4242, false);   // the setting is off: every difference refuses, as in 0.4.4
    CHECK(strict.kind == fw::OriginalCheck::Kind::RealPlayback && !strict.ok && strict.firstMismatchTick == 200 && strict.transientTicks == 0);
}
TEST(a_difference_is_not_a_settling_one_when_it_does_not_heal_moves_x_or_touches_a_click) {
    toy::Game g; g.lvl = threeSpikes();
    auto base = toyBase(g, threeJumps());
    auto refuses = [&](RealTrace const& tr) { auto c = compareWithRealPlayback(base, &tr, 11, 4242); return c.kind == fw::OriginalCheck::Kind::RealPlayback && !c.ok; };
    CHECK(refuses(settlingTrace(base.samples, {200, 202}, 1.5f, 5.f)));                           // y is off by more than one unit
    CHECK(refuses(settlingTrace(base.samples, {440, 441}, 0.4f, 5.f)));                           // too close to the end: it did not heal (the last 60 ticks are not equal)
    CHECK(refuses(settlingTrace(base.samples, {151, 152}, 0.4f, 5.f)));                           // next to the release at tick 150
    CHECK(refuses(settlingTrace(base.samples, {140, 141}, 0.4f, 5.f)));                           // right before the press at tick 142 (within 2 ticks of it)
    CHECK(!refuses(settlingTrace(base.samples, {120, 121}, 0.4f, 5.f)));                          // 20 ticks before that press: not next to any click, heals: accepted
    std::vector<int> many; for (int t = 200; t < 260; t++) many.push_back(t);
    CHECK(refuses(settlingTrace(base.samples, many, 0.4f, 5.f)));                                 // 60 ticks: a different run, not a settling
    CHECK(refuses(settlingTrace(base.samples, {200, 230, 260, 290}, 0.4f, 5.f)));                 // four separate episodes
    auto xs = base.samples; xs[200].x1 += 0.01f;                                                   // x differs: never a settling difference
    CHECK(refuses(traceFrom(xs, 11, 4242, TraceEnd::Completed)));
    auto ys = base.samples; ys[200].y1 = std::numeric_limits<float>::quiet_NaN();                                            // a NaN is never the same
    CHECK(refuses(traceFrom(ys, 11, 4242, TraceEnd::Completed)));
    auto td = classifyDifferences(base.samples, tickSeries(settlingTrace(base.samples, {151, 152}, 0.4f, 5.f)), base.inputs);
    CHECK(!td.only && td.why.find("click of the macro") != std::string::npos);
    auto tx = classifyDifferences(base.samples, tickSeries(traceFrom(xs, 11, 4242, TraceEnd::Completed)), base.inputs);
    CHECK(!tx.only && tx.why.find("x differs at tick 200") != std::string::npos);
    auto none = classifyDifferences(base.samples, tickSeries(traceFrom(base.samples, 11, 4242, TraceEnd::Completed)), base.inputs);
    CHECK(!none.only && none.ticks == 0 && none.why.empty());                                       // nothing differs: nothing to accept
}
TEST(the_engine_goes_on_after_a_settling_difference_and_the_result_says_so) {
    toy::Game g; g.lvl = threeSpikes();
    auto in = threeJumps();
    auto base = toyBase(g, in);
    auto tr = settlingTrace(base.samples, {200, 202, 203, 205}, 0.4655f, 5.827f);
    for (int round = 0; round < 2; round++) {
        toy::Game g2; g2.lvl = threeSpikes();
        fw::EngineOptions o = quick();
        o.baseline.requireRealPlayback = true;
        const bool accept = round == 0;
        o.baseline.original = [&tr, accept](const fw::BaselineRecord& b) { return compareWithRealPlayback(b, &tr, 11, 4242, accept); };
        fw::Engine e(g2, in, o, fw::ResultHeader{});
        e.run();
        if (accept) CHECK(e.result().complete && !e.baselineFailure() && e.result().header.originalCheck == "real-playback" && !e.result().records.empty());
        else CHECK(e.baselineFailure() && e.baselineFailure()->code == "BASELINE_ORIGINAL_MISMATCH" && e.baselineFailure()->tick == 200);
    }
}

// ---- the view ----------------------------------------------------------------------------------------------------------------------------------
TEST(view_re_expresses_windows_and_never_adds_a_claim) {
    toy::Game g; g.lvl = threeSpikes();
    auto m = measure(g, threeJumps(), 450);
    const auto& v = *m.file.analysis;
    CHECK_EQ(v.clicks.size(), size_t(3));
    CHECK(v.specVersion == kAnalysisSpec && !v.stale && !v.incomplete);
    for (const auto& c : v.clicks) {
        CHECK(c.in.analysed && c.in.early == 5 && c.in.late == 4 && c.in.window() == 10);
        CHECK(c.in.stopEarly == StopReason::Death && c.in.stopLate == StopReason::Death && !c.in.lowerBound());
        CHECK(c.in.fwStatus == uint8_t(fw::Status::Exact) && c.in.effTicks == 10 && c.in.pieces == 1);
        CHECK(c.out.releaseInsensitive && (c.flags & ClickFlag::ReleaseInsensitive));          // nothing the release can do changes the jump: not a window
        CHECK(c.out.lowerBound());                                                               // and what is known about it is only a bound
    }
    CHECK_EQ(v.counters.b7_10, 3);                                                              // three presses of 10 ticks; the releases are not counted
    CHECK(v.counters.nPlus == 0 && v.counters.unreliable == 0 && v.counters.dead == 0);
    CHECK_EQ(v.summary.reliableClicks, 3);
    CHECK_EQ(v.summary.tightestInput.size(), size_t(3));
    // the plan of the replay rings follows
    auto plan = buildReplayPlan(m.file);
    CHECK(plan.ok && plan.numbers);
    int known = 0, insensitive = 0;
    for (const auto& r : plan.rings) { if (r.known) { known++; CHECK(r.press && r.window == 10 && !r.plus); } if (r.insensitive) { insensitive++; CHECK(!r.press); } }
    CHECK_EQ(known, 3); CHECK_EQ(insensitive, 3);
}
TEST(view_headline_is_the_raw_window_and_keeps_the_effective_one_beside_it) {
    toy::Game g; g.lvl.endX = 300; g.lvl.spikes = {{128, 2, 30}};
    auto m = measure(g, {th::press(100, 0), th::release(108, 1), th::press(115, 2), th::release(130, 3)}, 300);
    const auto& b = m.file.analysis->clicks[1];                                  // the buffered click
    CHECK(b.in.analysed && b.in.early == 0 && b.in.late == 5 && b.in.window() == 6);   // raw: 6 presses act at their own tick
    CHECK_EQ(b.in.effTicks, 16);                                                    // effective: 16 presses pass
    CHECK(b.in.fwStatus == uint8_t(fw::Status::AtLeast));                           // effective is limited by the release of the previous click ...
    CHECK(!b.in.lowerBound());                                                      // ... but the RAW window has both edges: an earlier press is buffered, a later one dies
    CHECK(m.file.analysis->counters.b5_6 >= 1);
}
TEST(view_shows_gaps_in_a_window) {
    toy::Game g; g.lvl.endX = 300; g.lvl.jumpV = 5; g.lvl.spikes = {{150, 0, 8}};
    auto m = measure(g, {th::press(146, 0), th::release(175, 1)}, 300);
    const auto& c = m.file.analysis->clicks[0];
    CHECK(c.in.analysed && c.in.early == 2 && c.in.late == 1);                      // the primary piece [-2, +1]
    CHECK(c.in.fullScan && c.in.holes == 1 && c.in.pieces == 2);
    CHECK_EQ(mapText(c.in.mapEarly), std::string("XPPPPXXXXXPP"));                   // offsets -12..-1: the island [-11,-8] and the primary piece
    CHECK_EQ(mapText(c.in.mapLate), std::string("PXXXXXXXXXXX"));                    // offsets +1..+12
}
TEST(view_never_counts_what_is_not_a_measurement) {
    // dead clicks
    {
        toy::Game g; g.lvl = th::spikeLevel();
        auto m = measure(g, {th::press(142, 0), th::release(144, 1), th::press(148, 2), th::release(150, 3), th::press(152, 4), th::release(154, 5)}, 300);
        const auto& v = *m.file.analysis;
        CHECK(v.clicks[1].flags & ClickFlag::Dead); CHECK(v.clicks[2].flags & ClickFlag::Dead);
        CHECK_EQ(v.counters.dead, 4);                                                  // both windows of both dead clicks
        auto plan = buildReplayPlan(m.file);
        int ins = 0, insDead = 0;
        for (const auto& r : plan.rings) if (r.insensitive) { ins++; if (r.tick >= 148) insDead++; }
        CHECK_EQ(insDead, 4);                                                          // all four events of the dead clicks
        CHECK_EQ(ins, 5);                                                              // plus the release of the live click (both sides run into a neighbour: nothing to measure)
        for (const auto& r : plan.rings) if (r.tick >= 148) CHECK(!r.known);
    }
    // a window that is unstable / unknown / raw-unresolved is flagged, not counted, shown grey
    {
        toy::Game g; g.lvl = threeSpikes();
        auto m = measure(g, threeJumps(), 450);
        m.res.records[0].status = fw::Status::Unstable;
        m.res.records[2].status = fw::Status::Unknown;
        m.res.records[4].rawBasis = fw::RawBasis::Unresolved;
        auto view = makeLegacyView(m.res, m.actions, ViewOptions{});
        CHECK(view.clicks[0].flags & ClickFlag::Unstable);
        CHECK(view.clicks[1].flags & ClickFlag::NotAnalysed);
        CHECK(view.clicks[2].flags & ClickFlag::RawUnresolved);
        CHECK(!view.clicks[0].in.analysed && !view.clicks[1].in.analysed && !view.clicks[2].in.analysed);
        CHECK(view.counters.b7_10 == 0 && view.counters.unreliable >= 1 && view.counters.notAnalysed >= 2);
        CHECK_EQ(view.summary.reliableClicks, 0);
        m.file.analysis = view;
        for (const auto& r : buildReplayPlan(m.file).rings) if (r.press) CHECK(!r.known);
    }
    // a simulator without the physics hash: the effective window is measured, the raw one is not, and nothing is invented
    {
        toy::Game g; g.lvl = threeSpikes(); g.reportsPhysics = false;
        auto m = measure(g, threeJumps(), 450);
        for (const auto& c : m.file.analysis->clicks) { CHECK(c.flags & ClickFlag::RawUnresolved); CHECK(!c.in.analysed && c.in.effTicks == 10); }
        CHECK_EQ(m.file.analysis->counters.b7_10, 0);
    }
    // inputs that were not analysed (a range of the macro)
    {
        toy::Game g; g.lvl = threeSpikes();
        fw::EngineOptions o = quick(); o.firstInput = 2; o.lastInput = 3;
        auto m = measure(g, threeJumps(), 450, o);
        CHECK(m.file.analysis->incomplete == false);
        CHECK((m.file.analysis->clicks[0].flags & ClickFlag::NotAnalysed) && !(m.file.analysis->clicks[1].flags & ClickFlag::NotAnalysed) && (m.file.analysis->clicks[2].flags & ClickFlag::NotAnalysed));
    }
}
// v0.4.14 (save point): the run stops between a press and its release (no record for it) or in the middle of the release (an Unknown record). The press is finished: its ring keeps the number.
TEST(view_a_finished_press_keeps_its_number_when_its_release_is_not_measured) {
    for (bool cutOffRecord : {false, true}) {
        toy::Game g; g.lvl = threeSpikes();
        auto m = measure(g, threeJumps(), 450);
        auto res = m.res;
        res.complete = false;
        res.records.resize(cutOffRecord ? 4 : 3);                          // inputs 0..2 finished
        if (cutOffRecord) res.records[3].status = fw::Status::Unknown;     // input 3, the release of the second click, was cut off
        m.file.analysis = makeLegacyView(res, m.actions, ViewOptions{});
        const auto plan = buildReplayPlan(m.file);
        CHECK(plan.numbers && plan.rings.size() == 6);
        CHECK(plan.rings[0].known);
        CHECK(plan.rings[2].known);                                        // the finished press of the half measured click
        CHECK(!plan.rings[3].known && !plan.rings[4].known && !plan.rings[5].known);
        CHECK_EQ(m.file.analysis->counters.b7_10, 2);                      // the two finished presses (these releases are not counted windows)
    }
}
TEST(view_treats_a_synthetic_last_release_as_the_run_ending_while_holding) {
    toy::Game g; g.lvl = th::spikeLevel();
    auto in = std::vector<fw::InputEvent>{th::press(142, 0), th::release(150, 1)};
    auto file = fileFromInputs(in, 300);
    file.macro.events[1].flags |= EventFlag::Synthetic;
    auto acts = makeActions(finalRunEvents(file.macro));
    fw::EngineOptions o = quick(); o.skipSeqs = {1};                              // replayed, but not measured
    fw::ResultHeader h;
    fw::Engine e(g, inputsFromActions(acts), o, h);
    e.run();
    CHECK(e.result().complete && e.result().records.size() == 1);                  // only the press has a record
    auto v = makeLegacyView(e.result(), acts, ViewOptions{});
    CHECK(v.clicks.size() == 1 && v.clicks[0].release == -1 && v.clicks[0].out.na && v.clicks[0].in.analysed);
}
TEST(view_flags_come_from_the_caller) {
    toy::Game g; g.lvl = threeSpikes();
    ViewOptions vo; vo.globalFlags = ClickFlag::Edited; vo.randomAfter = [](int tick, int) { return tick >= 200; };
    auto m = measure(g, threeJumps(), 450, quick(), vo);
    const auto& v = *m.file.analysis;
    CHECK((v.clicks[0].flags & ClickFlag::Edited) && !(v.clicks[0].flags & ClickFlag::Random));
    CHECK((v.clicks[1].flags & ClickFlag::Random) && (v.clicks[2].flags & ClickFlag::Random));
    CHECK(v.counters.random >= 2 && v.counters.b7_10 == 1);
}
TEST(view_is_marked_incomplete_when_the_run_stopped) {
    toy::Game g; g.lvl = threeSpikes();
    fw::EngineOptions o = quick(); o.maxTrials = 70;
    auto m = measure(g, threeJumps(), 450, o);
    CHECK(m.file.analysis->incomplete);
    bool warned = false; for (const auto& w : m.file.analysis->warnings) if (w.code == "TRIAL_BUDGET") warned = true;
    CHECK(warned);
}

// ---- the file ----------------------------------------------------------------------------------------------------------------------------------
static size_t findSection(const std::vector<uint8_t>& b, const char* id) {   // offset of a section header in a serialised file (after the 8-byte file header)
    for (size_t i = 0; i + 4 <= b.size(); i++) if (b[i] == uint8_t(id[0]) && b[i + 1] == uint8_t(id[1]) && b[i + 2] == uint8_t(id[2]) && b[i + 3] == uint8_t(id[3])) return i;
    return size_t(-1);
}
TEST(file_keeps_the_measurement_and_the_view_across_a_save) {
    toy::Game g; g.lvl = threeSpikes();
    auto m = measure(g, threeJumps(), 450);
    auto bytes = serialize(m.file);
    auto r = parse(bytes.data(), bytes.size());
    CHECK(r.ok && r.file.fw.has_value() && r.file.analysis.has_value());
    CHECK(th::sameStore(*r.file.fw, m.res) && !r.file.fw->stale && !r.file.analysis->stale);
    CHECK_EQ(r.file.analysis->clicks.size(), m.file.analysis->clicks.size());
    CHECK(serialize(r.file) == bytes);                                              // canonical: saving what was loaded gives the same file
    // a file from a mod without the new section still loads, and has no measurement
    GdfwrFile plain = m.file; plain.fw.reset();
    auto pb = serialize(plain); auto pr = parse(pb.data(), pb.size());
    CHECK(pr.ok && !pr.file.fw.has_value() && pr.file.analysis.has_value());
}
TEST(file_marks_the_measurement_stale_when_the_macro_or_level_changed) {
    toy::Game g; g.lvl = threeSpikes();
    auto m = measure(g, threeJumps(), 450);
    {   // the macro was edited after the analysis (hash differs on load)
        GdfwrFile f = m.file; f.macro.events[0].editedTick += 1; f.macro.macroHash = computeMacroHash(f.macro);
        auto b = serialize(f); auto r = parse(b.data(), b.size());
        CHECK(r.ok && r.file.fw->stale && r.file.analysis->stale);
        CHECK(buildReplayPlan(r.file).note.find("STALE") != std::string::npos);
    }
    {   // the level data changed
        GdfwrFile f = m.file; std::vector<Warning> w;
        applyLevelMatch(f, LevelMatch::Changed, w);
        CHECK(f.fw->stale && f.analysis->stale && !w.empty());
    }
}
TEST(file_damaged_measurement_is_dropped_and_the_view_survives) {
    toy::Game g; g.lvl = threeSpikes();
    auto m = measure(g, threeJumps(), 450);
    auto bytes = serialize(m.file);
    size_t at = findSection(bytes, "FWAN"); CHECK(at != size_t(-1));
    bytes[at + 10 + 40] ^= 0x5A;                                                    // a byte inside the FWAN payload
    auto r = parse(bytes.data(), bytes.size());
    CHECK(r.ok && !r.file.fw.has_value() && r.file.analysis.has_value());
    bool warned = false; for (const auto& w : r.loadWarnings) if (w.code == code::DerivedDropped) warned = true;
    CHECK(warned);
}
TEST(file_damaged_view_is_rebuilt_from_the_measurement) {
    toy::Game g; g.lvl = threeSpikes();
    auto m = measure(g, threeJumps(), 450);
    auto bytes = serialize(m.file);
    size_t at = findSection(bytes, "ANAL"); CHECK(at != size_t(-1));
    bytes[at + 10 + 20] ^= 0x5A;
    auto r = parse(bytes.data(), bytes.size());
    CHECK(r.ok && r.file.fw.has_value() && r.file.analysis.has_value());
    CHECK_EQ(r.file.analysis->clicks.size(), size_t(3));
    CHECK(r.file.analysis->clicks[0].in.window() == 10 && !r.file.analysis->stale);
    bool rebuilt = false; for (const auto& w : r.loadWarnings) if (w.code == code::FwViewRebuilt) rebuilt = true;
    CHECK(rebuilt);
}
TEST(editing_the_macro_makes_both_the_view_and_the_measurement_stale) {
    toy::Game g; g.lvl = threeSpikes();
    auto m = measure(g, threeJumps(), 450);
    GdfwrFile f = m.file;
    applyEditSideEffects(f);
    CHECK(f.fw->stale && f.analysis->stale && !f.baseline.has_value());
}

int main() { return runAllTests(); }

// ---- the rule that moved the clicks, and ends that are far away ---------------------------------------------------------------------------------
static fw::EngineOptions waveOptions(fw::WindowModel m) { fw::EngineOptions o; o.canaryEvery = 0; o.search.model = m; return o; }   // the whole level is followed

TEST(view_an_end_that_is_a_death_far_later_is_a_lower_bound_never_frame_perfect_and_says_so) {
    const auto in = wavescn::waveMacro();
    int laterClicks[2] = {0, 0}, perfectClicks[2] = {0, 0};
    for (int li = 0; li < 2; li++) {
        const fw::WindowModel model = li ? fw::WindowModel::Linked : fw::WindowModel::Strict;
        const bool linked = li == 1;
        const int (*expect)[2] = linked ? wavescn::kLinkedExpect : wavescn::kStrictExpect;
        toy::Game g; g.lvl = wavescn::waveLevel();
        auto m = measure(g, in, wavescn::kEnd - 1, waveOptions(model));
        const auto& v = *m.file.analysis;
        CHECK_EQ(m.res.header.options.windowModel, int(model));
        CHECK_EQ(v.clicks.size(), size_t(20));                     // 39 edges: 19 clicks with a release and the last press (the run ends while holding)
        // by an exhaustive run: does a death far after the click end the window on this side?
        auto laterSide = [&](size_t i, int tau) {
            const bool partner = linked && i + 1 < in.size();
            const auto f = g.runFull(wavescn::shifted(in, i, partner, tau));
            const int lastActs = (partner ? in[i + 1].tick : in[i].tick) + tau;
            return f.died && f.deathTick - lastActs > fw::kLaterLimitTicks;
        };
        auto laterEdge = [&](size_t i) { return laterSide(i, -expect[i][0] - 1) || laterSide(i, expect[i][1] + 1); };
        for (size_t c = 0; c < v.clicks.size(); c++) {
            const size_t pi = 2 * c, ri = 2 * c + 1;
            const bool hasRelease = ri < in.size();
            const bool expLater = laterEdge(pi) || (hasRelease && laterEdge(ri));
            auto perfect = [&](size_t i) { return expect[i][0] == 0 && expect[i][1] == 0 && !laterEdge(i); };
            const bool expPerfect = perfect(pi) || (hasRelease && perfect(ri));
            const uint32_t fl = v.clicks[c].flags;
            const std::string what = std::string(fw::windowModelName(model)) + " click " + std::to_string(c + 1);
            CHECK_MSG(bool(fl & ClickFlag::LaterLimit) == expLater, what + " LATER-LIMIT flag");
            CHECK_MSG(bool(fl & ClickFlag::FramePerfect) == expPerfect, what + " FRAME-PERFECT flag");
            if (expLater) { CHECK_MSG(!(fl & ClickFlag::FramePerfect) || (hasRelease && perfect(ri)) || perfect(pi), what + " perfect only through an end that is near"); }
            // the press window: a far end is "at least" (Cap), a near end was found (Death)
            const auto& w = v.clicks[c].in;
            CHECK_MSG(w.analysed && w.early == expect[pi][0] && w.late == expect[pi][1], what + " press window");
            CHECK_MSG((w.stopEarly == StopReason::Cap) == laterSide(pi, -expect[pi][0] - 1), what + " press early end");
            CHECK_MSG((w.stopLate == StopReason::Cap) == laterSide(pi, expect[pi][1] + 1), what + " press late end");
            if (expLater) laterClicks[li]++;
            if (expPerfect) perfectClicks[li]++;
        }
        // anchors, written out
        const auto& first = v.clicks[0];
        if (!linked) {
            CHECK(first.flags & ClickFlag::LaterLimit);                                  // 265 ticks before the tight place: the click did not end this window
            CHECK(!(first.flags & ClickFlag::FramePerfect));
            CHECK(first.in.window() == 1 && first.in.lowerBound() && first.in.stopEarly == StopReason::Cap && first.in.stopLate == StopReason::Cap);
            // the death after a move of one tick is at tick 279 for every edge before the tight section; it is "far" (more than 120 ticks after the click) for the 11
            // edges up to tick 154. Those are N+ and are not counted as windows of one tick; the 16 edges from tick 168 to 378 are the windows of one tick.
            CHECK_EQ(v.counters.nPlus, 11);
            CHECK_EQ(v.counters.b1, 16);
            auto plan = buildReplayPlan(m.file);
            CHECK(plan.ok && plan.numbers && plan.rings[0].known && plan.rings[0].plus && plan.rings[0].window == 1);   // the ring says "1+"
        } else {
            CHECK(!(first.flags & ClickFlag::LaterLimit) && !(first.flags & ClickFlag::FramePerfect));
            CHECK(first.in.window() == 5 && !first.in.lowerBound());                      // what the click itself allows
            CHECK_EQ(v.counters.nPlus, 0);
            CHECK_EQ(v.counters.b1, 8);                                                    // the 8 edges inside the tight section (ticks 280 to 378)
            auto plan = buildReplayPlan(m.file);
            CHECK(plan.rings[0].known && !plan.rings[0].plus && plan.rings[0].window == 5);
        }
        // a click inside the tight section is frame perfect in both models, and its ends are near
        CHECK(v.clicks[11].flags & ClickFlag::FramePerfect);
        CHECK(!(v.clicks[11].flags & ClickFlag::LaterLimit));
    }
    CHECK(laterClicks[0] >= 5 && perfectClicks[0] >= 5);          // strict: the clicks before the tight section are LATER-LIMIT, the ones in it are frame perfect
    CHECK(laterClicks[1] == 0 && perfectClicks[1] >= 5);          // linked: nothing is limited from far away
}

TEST(the_explanation_names_the_rule_the_result_was_measured_with) {
    const auto general = explainLines(nullptr);
    CHECK_EQ(general.size(), size_t(1));
    CHECK(general[0].find("RAW window") != std::string::npos && general[0].find("LATER-LIMIT") != std::string::npos);
    fw::ResultStore r;
    r.header.options.windowModel = int(fw::WindowModel::Linked);
    const auto linked = explainLines(&r);
    CHECK_EQ(linked.size(), size_t(2));
    CHECK(linked.size() == 2 && linked[0] == general[0] && linked[1].rfind("RULE: LINKED", 0) == 0 && linked[1].find("moved alone") != std::string::npos);
    r.header.options.windowModel = int(fw::WindowModel::Strict);
    const auto strict = explainLines(&r);
    CHECK_EQ(strict.size(), size_t(2));
    CHECK(strict.size() == 2 && strict[1].rfind("RULE: STRICT", 0) == 0 && strict[1].find("LATER-LIMIT") != std::string::npos && strict[1].find("0.4.0") != std::string::npos);
    r.header.options.windowModel = 9;                                                   // a model this version does not know: it says nothing about it
    CHECK_EQ(explainLines(&r).size(), size_t(1));
}

TEST(the_window_files_are_written_next_to_the_recording_and_a_failure_changes_nothing) {
    namespace fs = std::filesystem;
    toy::Game g; g.lvl = threeSpikes();
    auto m = measure(g, threeJumps(), 449);
    const fs::path root = fs::temp_directory_path() / "gdfwr_window_files";
    fs::remove_all(root);
    std::tm when{};
    when.tm_year = 126; when.tm_mon = 11; when.tm_mday = 8; when.tm_hour = 9; when.tm_min = 5;
    std::string err;
    const auto files = writeResultFiles(m.res, "Test Level", when, root / "gdfwr", err);
    CHECK(err.empty());
    CHECK_EQ(files.size(), size_t(3));                                   // v0.4.15: the run list is the third file
    if (files.size() == 3) {
        CHECK_EQ(files[2].filename().string(), std::string("Test Level_2026-12-08_0905_runs.csv"));
        CHECK_EQ(files[0].filename().string(), std::string("Test Level_2026-12-08_0905_windows.json"));
        CHECK_EQ(files[1].filename().string(), std::string("Test Level_2026-12-08_0905_windows.csv"));
        std::vector<uint8_t> a, b;
        CHECK(readWholeFile(files[0], a) && readWholeFile(files[1], b));
        CHECK(std::string(a.begin(), a.end()) == fw::toJson(m.res) && std::string(b.begin(), b.end()) == fw::toCsv(m.res));
        CHECK(!fs::exists(files[0].string() + ".tmp") && !fs::exists(files[1].string() + ".tmp"));
    }
    // writing again (the same minute) replaces the files and keeps no backup
    err.clear();
    CHECK_EQ(writeResultFiles(m.res, "Test Level", when, root / "gdfwr", err).size(), size_t(3));
    CHECK(err.empty() && !fs::exists(root / "gdfwr" / "Test Level_2026-12-08_0905_windows.json.bak"));
    // a folder that cannot be made: nothing is written, the reason is given, nothing throws
    { std::ofstream blocker(root / "blocker"); blocker << "x"; }
    err.clear();
    const auto none = writeResultFiles(m.res, "Test Level", when, root / "blocker" / "sub", err);
    CHECK(none.empty() && !err.empty() && err.find("_windows.json") != std::string::npos && err.find("_windows.csv") != std::string::npos);
    fs::remove_all(root);
}

// A press that waits in the buffer: the ends of its raw window lie at offsets counted from the tick at which it ACTS. Hand-built, so every number is known.
TEST(view_the_ends_of_a_press_that_waits_are_read_at_the_offsets_where_they_happened) {
    auto sample = [](int tau, fw::Verdict v, int death) { fw::SampleRec s; s.tau = int16_t(tau); s.verdict = v; s.deathTick = death; if (v == fw::Verdict::Pass) s.proof = fw::PassProof::Completed; return s; };
    fw::ResultStore r;
    r.header.modVersion = "test";
    r.complete = true;
    fw::WindowRecord p;   // the press at tick 100 acts at 104; offsets -8..+5 pass, the raw window (offsets +4..+5 from the action time) is 0..1
    p.input = 0; p.tick = 100; p.seq = 0; p.edge = fw::Edge::Press; p.status = fw::Status::Exact;
    p.effective = fw::IntervalSet::fromPieces(std::vector<fw::Interval>{fw::Interval{-8, 5}});
    p.raw = fw::IntervalSet::fromPieces(std::vector<fw::Interval>{fw::Interval{0, 1}});
    p.rawBasis = fw::RawBasis::Counterfactual; p.rawOrigin = 4; p.rangeLo = -9; p.rangeHi = 6;
    for (int tau = -8; tau <= 5; tau++) p.samples.push_back(sample(tau, fw::Verdict::Pass, -1));
    p.samples.push_back(sample(-9, fw::Verdict::Death, 150));
    p.samples.push_back(sample(6, fw::Verdict::Death, 500));          // 394 ticks after the press moved there acts: a later part of the level ends this side
    fw::WindowRecord q;   // the release at 130: a window of -1..+2 with deaths close to it on both sides
    q.input = 1; q.tick = 130; q.seq = 1; q.edge = fw::Edge::Release; q.status = fw::Status::Exact;
    q.effective = q.raw = fw::IntervalSet::fromPieces(std::vector<fw::Interval>{fw::Interval{-1, 2}});
    q.rawBasis = fw::RawBasis::NotApplicable; q.rangeLo = -2; q.rangeHi = 3;
    q.samples.push_back(sample(-2, fw::Verdict::Death, 131));
    q.samples.push_back(sample(3, fw::Verdict::Death, 140));
    r.records = {p, q};
    std::vector<Action> actions(2);
    actions[0].tick = 100; actions[0].press = true; actions[0].seq = 0;
    actions[1].tick = 130; actions[1].press = false; actions[1].seq = 1;
    const AnalysisData v = makeLegacyView(r, actions, ViewOptions{});
    CHECK_EQ(v.clicks.size(), size_t(1));
    if (v.clicks.size() != 1) return;
    const auto& c = v.clicks[0];
    CHECK(c.in.analysed && c.in.early == 0 && c.in.late == 1);                // the raw window, from the action time
    CHECK(c.in.stopEarly == StopReason::Death);                               // where an earlier press starts to wait: a found end, not a limit of the search
    CHECK(c.in.stopLate == StopReason::Cap);                                  // a death far after the press: "at least"
    CHECK(c.flags & ClickFlag::LaterLimit);
    CHECK(c.out.analysed && c.out.early == 1 && c.out.late == 2 && c.out.stopEarly == StopReason::Death && c.out.stopLate == StopReason::Death);
}

// ---- the tap rule in the view ------------------------------------------------------------------------------------------------------------------------
// In a tap mode (cube, ufo, ball, spider, swing) a click is its press: the release has no window, no ring, no sound and no place in any count.
static fw::EngineOptions tapQuick() { fw::EngineOptions o = quick(); o.tapRule = true; o.search.model = fw::WindowModel::Linked; return o; }

TEST(view_with_the_tap_rule_counts_presses_only_and_does_not_draw_the_releases) {
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    auto m = measure(g, threeJumps(), 450, tapQuick());
    const auto& v = *m.file.analysis;
    CHECK_EQ(v.clicks.size(), size_t(3));
    for (const auto& c : v.clicks) {
        CHECK(c.in.analysed && c.in.early == 5 && c.in.late == 4 && c.in.window() == 10 && !c.in.notMeasured);
        CHECK(c.flags & ClickFlag::TapMode);                                                    // the click says it was measured as a tap
        CHECK(!(c.flags & ClickFlag::ReleaseInsensitive));                                      // not "the release never mattered": it was not measured at all
        CHECK(c.out.notMeasured && c.out.releaseInsensitive && c.out.analysed && !c.out.na);
    }
    const auto& k = v.counters;
    CHECK_EQ(k.b7_10, 3);                                                                       // three presses of 10 ticks
    CHECK(k.b1 == 0 && k.b2 == 0 && k.b3 == 0 && k.b4 == 0 && k.b5_6 == 0 && k.b11_24 == 0 && k.b25p == 0 && k.nPlus == 0 && k.clamp == 0);
    CHECK(k.unreliable == 0 && k.random == 0 && k.notAnalysed == 0 && k.dead == 0);
    CHECK_EQ(v.summary.reliableClicks, 3);
    CHECK_EQ(v.summary.tightestInput.size(), size_t(3));
    CHECK(v.summary.tightestOutput.empty());                                                    // there is no release window to rank
    CHECK_EQ(v.summary.avgOutput, 0.0);
    CHECK(v.summary.avgInput > 9.99 && v.summary.avgInput < 10.01);
    auto plan = buildReplayPlan(m.file);
    CHECK(plan.ok && plan.numbers);
    int known = 0, insensitive = 0;
    for (const auto& r : plan.rings) {
        if (r.known) { known++; CHECK(r.press && r.window == 10 && !r.plus); }
        if (r.insensitive) { insensitive++; CHECK(!r.press); }
        const RingLook look = ringLook(r);
        CHECK_MSG(look.visible == r.press && look.sound == r.press && look.counted == r.press, std::string(r.press ? "press" : "release") + " ring at " + std::to_string(r.tick));
    }
    CHECK_EQ(known, 3); CHECK_EQ(insensitive, 3);
    CHECK_EQ(plan.rings.size(), size_t(6));
    // the same macro without the rule: the releases are measured (and found insensitive, as before), and carry no TAP mark
    toy::Game g2; g2.lvl = threeSpikes(); g2.reportsMode = true;
    auto m2 = measure(g2, threeJumps(), 450);
    for (const auto& c : m2.file.analysis->clicks) CHECK(!(c.flags & ClickFlag::TapMode) && !c.out.notMeasured && (c.flags & ClickFlag::ReleaseInsensitive));
}

TEST(view_the_release_of_a_tap_is_never_counted_as_dead_or_unreliable_either) {
    // a click pressed in the air (nothing to do for it) is dead: with the tap rule it counts once (the press); the release was not measured
    const std::vector<fw::InputEvent> in = {th::press(142, 0), th::release(150, 1), th::press(152, 2), th::release(156, 3), th::press(242, 4), th::release(250, 5), th::press(342, 6), th::release(350, 7)};
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    auto m = measure(g, in, 450, tapQuick());
    const auto& v = *m.file.analysis;
    CHECK_EQ(v.clicks.size(), size_t(4));
    if (v.clicks.size() != 4) return;
    CHECK((v.clicks[1].flags & ClickFlag::Dead) && v.clicks[1].out.notMeasured);
    CHECK_EQ(v.counters.dead, 1);
    toy::Game g2; g2.lvl = threeSpikes(); g2.reportsMode = true;
    auto m2 = measure(g2, in, 450);
    CHECK_EQ(m2.file.analysis->counters.dead, 2);                                                // without the rule: both windows of the dead click
    // an unstable / unreliable / not analysed click: its press is counted as such, its tap release is not counted at all
    auto res = m.res;
    CHECK_EQ(res.records.size(), size_t(4));
    res.records[0].status = fw::Status::Unstable;                                                // click 1
    res.records[2].status = fw::Status::Unknown;                                                 // click 3
    auto view = makeLegacyView(res, m.actions, ViewOptions{});
    CHECK(view.clicks.size() == 4 && (view.clicks[0].flags & ClickFlag::Unstable) && (view.clicks[2].flags & ClickFlag::NotAnalysed));
    CHECK_EQ(view.counters.unreliable, 1);                                                       // the press of click 1 (not its release too)
    CHECK_EQ(view.counters.notAnalysed, 1);                                                      // the press of click 3
    CHECK_EQ(view.counters.dead, 1);
    CHECK_EQ(view.counters.b7_10, 1);                                                            // click 4
    m.file.analysis = view;
    int visible = 0, silent = 0;
    for (const auto& r : buildReplayPlan(m.file).rings) {
        const RingLook look = ringLook(r);
        if (!r.press) CHECK_MSG(!look.visible && !look.sound && !look.counted, "release ring at " + std::to_string(r.tick) + " must be invisible");
        if (r.press && look.visible) visible++;
        if (r.press && !look.sound) silent++;
    }
    CHECK_EQ(visible, 3);                                                                        // the grey "?" of click 1 and of click 3, and the number of click 4 (the dead click is not drawn)
    CHECK_EQ(silent, 3);                                                                         // clicks 1, 2 (dead) and 3 make no sound; click 4 does
}

TEST(view_a_release_is_judged_by_the_mode_it_was_applied_in) {
    // A cube press that is released as a ship: the click is a tap press, but its release is a real one and is measured and counted
    {
        toy::Level lvl = th::spikeLevel(); lvl.portals = {5000, 146};                          // portal 1 -> ship at tick 145; portal 0 is never reached
        toy::Game g; g.lvl = lvl; g.reportsMode = true;
        auto m = measure(g, {th::press(142, 0), th::release(150, 1)}, 300, tapQuick());
        const auto& v = *m.file.analysis;
        CHECK_EQ(v.clicks.size(), size_t(1));
        if (v.clicks.size() == 1) {
            const auto& c = v.clicks[0];
            CHECK(c.flags & ClickFlag::TapMode);                                                // its press was a tap
            CHECK(c.out.analysed && !c.out.notMeasured);                                        // its release was measured: it was applied to a ship
            CHECK(c.out.early + 1 + c.out.late >= 1 && c.in.analysed && !c.in.notMeasured);
        }
    }
    // A ship press that is released as a cube: the press is measured by the window model, the release is a tap release and is not measured (and the click is not marked TAP)
    {
        toy::Level lvl = th::spikeLevel(); lvl.startMode = 1; lvl.portals = {146};            // portal 0 -> cube at tick 145
        toy::Game g; g.lvl = lvl; g.reportsMode = true;
        auto m = measure(g, {th::press(142, 0), th::release(150, 1)}, 300, tapQuick());
        const auto& v = *m.file.analysis;
        CHECK_EQ(v.clicks.size(), size_t(1));
        if (v.clicks.size() == 1) {
            const auto& c = v.clicks[0];
            CHECK(!(c.flags & ClickFlag::TapMode));
            CHECK(c.out.notMeasured && c.out.analysed && c.in.analysed && !c.in.notMeasured);
        }
        CHECK(v.counters.b1 + v.counters.b2 + v.counters.b3 + v.counters.b4 + v.counters.b5_6 + v.counters.b7_10 + v.counters.b11_24 + v.counters.b25p + v.counters.nPlus + v.counters.clamp == 1);   // the press only
    }
}

TEST(view_a_release_that_has_a_record_is_shown_even_when_it_is_listed_as_a_tap) {
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    auto m = measure(g, threeJumps(), 450);                                                     // the rule off: every input has a record
    auto res = m.res;
    res.header.options.tapRule = true;
    res.tapSeqs = {1};                                                                          // the release of click 1 is listed as a tap, but it was measured: the record wins
    auto view = makeLegacyView(res, m.actions, ViewOptions{});
    CHECK_EQ(view.clicks.size(), size_t(3));
    if (view.clicks.size() != 3) return;
    CHECK(view.clicks[0].out.analysed && !view.clicks[0].out.notMeasured);
    CHECK((view.clicks[0].flags & ClickFlag::ReleaseInsensitive) && !(view.clicks[0].flags & ClickFlag::TapMode));
    CHECK(!view.clicks[1].out.notMeasured && !view.clicks[2].out.notMeasured);
}

TEST(file_keeps_what_was_not_measured_and_the_tap_flag_across_a_save) {
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    auto m = measure(g, threeJumps(), 450, tapQuick());
    auto bytes = serialize(m.file);
    auto r = parse(bytes.data(), bytes.size());
    CHECK(r.ok && r.file.fw.has_value() && r.file.analysis.has_value());
    if (!r.ok || !r.file.fw || !r.file.analysis) return;
    CHECK(th::sameStore(*r.file.fw, m.res));
    CHECK(r.file.fw->header.options.tapRule && r.file.fw->tapSeqs == m.res.tapSeqs && !r.file.fw->stale);
    CHECK_EQ(r.file.analysis->clicks.size(), size_t(3));
    for (const auto& c : r.file.analysis->clicks) {
        CHECK(c.flags & ClickFlag::TapMode);
        CHECK(c.out.notMeasured && c.out.releaseInsensitive && c.out.analysed);
        CHECK(!c.in.notMeasured && c.in.window() == 10);
    }
    CHECK(serialize(r.file) == bytes);                                                          // canonical
    // the counters and the ring plan of the loaded file are the ones of the measured one
    CHECK_EQ(r.file.analysis->counters.b7_10, 3);
    CHECK_EQ(buildReplayPlan(r.file).rings.size(), size_t(6));
    // a damaged view is rebuilt from the measurement and has the same marks
    size_t at = findSection(bytes, "ANAL"); CHECK(at != size_t(-1));
    bytes[at + 10 + 20] ^= 0x5A;
    auto r2 = parse(bytes.data(), bytes.size());
    CHECK(r2.ok && r2.file.analysis.has_value());
    if (r2.ok && r2.file.analysis && r2.file.analysis->clicks.size() == 3) {
        for (const auto& c : r2.file.analysis->clicks) CHECK((c.flags & ClickFlag::TapMode) && c.out.notMeasured);
    }
}

TEST(the_explanation_names_the_wave_rule_only_when_it_was_asked_for_with_the_linked_model) {
    fw::ResultStore r;
    r.header.options.windowModel = int(fw::WindowModel::Linked);
    CHECK_EQ(explainLines(&r).size(), size_t(2));                                       // not asked for: nothing about it
    r.header.options.waveRule = true;
    const auto on = explainLines(&r);
    CHECK_EQ(on.size(), size_t(3));
    int waveLines = 0;
    for (const auto& l : on) if (l.find("WAVE RULE") != std::string::npos) {
        waveLines++;
        CHECK(l.find("FLAT") != std::string::npos && l.find("half") != std::string::npos && l.find("Wave: keep the height when a click moves") != std::string::npos);
    }
    CHECK_EQ(waveLines, 1);
    r.header.options.windowModel = int(fw::WindowModel::Strict);                       // (not a valid result: the strict model has no partner to move; the text follows the model)
    for (const auto& l : explainLines(&r)) CHECK(l.find("WAVE RULE") == std::string::npos);
    r.header.options.windowModel = int(fw::WindowModel::Linked);
    r.header.options.tapRule = true;
    r.tapSeqs = {0};
    CHECK_EQ(explainLines(&r).size(), size_t(4));                                       // both rules: both are named
}

TEST(the_explanation_names_the_leftover_half_tick_only_with_the_wave_rule_and_the_option) {
    fw::ResultStore r;
    r.header.options.windowModel = int(fw::WindowModel::Linked);
    r.header.options.waveRule = true;
    CHECK_EQ(explainLines(&r).size(), size_t(3));                                       // the wave rule alone: as before
    r.header.options.waveLocal = true;
    const auto on = explainLines(&r);
    CHECK_EQ(on.size(), size_t(4));
    int lines = 0;
    for (const auto& l : on) if (l.find("LEFTOVER HALF TICK") != std::string::npos) {
        lines++;
        CHECK(l.find("NEXT click") != std::string::npos && l.find("local") != std::string::npos && l.find("Wave: judge the leftover half tick until the next click") != std::string::npos);
    }
    CHECK_EQ(lines, 1);
    r.header.options.waveRule = false;                                                   // (not a valid result: the option belongs to the rule)
    for (const auto& l : explainLines(&r)) CHECK(l.find("LEFTOVER HALF TICK") == std::string::npos);
}

TEST(the_explanation_names_the_tap_rule_only_when_it_was_used) {
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    auto m = measure(g, threeJumps(), 450, tapQuick());
    const auto on = explainLines(&m.res);
    int tapLines = 0;
    for (const auto& l : on) if (l.find("TAP RULE") != std::string::npos) {
        tapLines++;
        CHECK(l.find("cube") != std::string::npos && l.find("press") != std::string::npos && l.find("release") != std::string::npos && l.find("Taps: count presses only") != std::string::npos);
    }
    CHECK_EQ(tapLines, 1);
    toy::Game g2; g2.lvl = threeSpikes(); g2.reportsMode = true;
    auto m2 = measure(g2, threeJumps(), 450);
    for (const auto& l : explainLines(&m2.res)) CHECK(l.find("TAP RULE") == std::string::npos);
    // a result that asked for the rule but where it was applied to no input (the game could not say the mode) says nothing about taps
    fw::ResultStore r;
    r.header.options.windowModel = int(fw::WindowModel::Linked);
    r.header.options.tapRule = false;
    CHECK_EQ(explainLines(&r).size(), size_t(2));
    r.header.options.tapRule = true;
    CHECK_EQ(explainLines(&r).size(), size_t(2));
    r.tapSeqs = {0};
    CHECK_EQ(explainLines(&r).size(), size_t(3));
    r.header.options.tapRule = false;                                                           // (a list without the rule is not a valid result, but the text follows the rule)
    CHECK_EQ(explainLines(&r).size(), size_t(2));
}
