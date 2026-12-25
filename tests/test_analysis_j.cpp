// Phase J tests (v0.4.16): the DESYNC RULE, the downstream survival check. Verdicts are compared with exhaustive runs of the toy game (which does not use the library).
// The toy is not Geometry Dash.
#include <algorithm>
#include <random>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"

using namespace gdfwr::fw;
using namespace th;

namespace {

// The reported situation: a release at normal size (tick 50), the next press at mini size (tick 80). Releasing one tick early works only with the press one tick early,
// and that pair leaves the wave a little off the recorded path, which kills it AFTER the release at 110.
std::vector<InputEvent> deskMacro() { return {press(20, 0), release(50, 1), press(80, 2), release(110, 3), press(140, 4), release(170, 5)}; }
toy::Game deskGame() {
    toy::Game g;
    toy::Level& l = g.lvl;
    l.wave = true;
    l.endX = 220;
    l.miniFrom = 65;
    l.startMode = 4;
    g.reportsMode = true;
    const auto in = deskMacro();
    l.corridor.resize(size_t(l.endX) + 2);
    int y = 0, dir = -1;
    size_t j = 0;
    for (int x = 0; x <= l.endX + 1; x++) {
        int below = 40, above = 40;
        if (x >= 51 && x <= 79) { below = 3; above = 1; }      // releasing late, or two ticks early, dies before the next press
        if (x == 80) below = 3;
        if (x >= 81 && x <= 115) below = 1;                    // the early release with the press as recorded dies here
        if (x >= 116) above = 1;                               // the early release with the early press dies here, after the release at 110
        l.corridor[size_t(x)] = {y - below, y + above};
        while (j < in.size() && in[j].tick <= x) { dir = in[j].edge == Edge::Press ? 1 : -1; j++; }
        y += dir * (x >= l.miniFrom ? 2 : 1);
    }
    return g;
}
EngineOptions deskOptions(bool desync) {
    EngineOptions o;
    o.canaryEvery = 0;
    o.search.model = WindowModel::Linked;
    o.search.scanRange = 5;
    o.waveRule = true;
    o.desyncRule = desync;
    return o;
}
ResultStore run(toy::Game& g, const EngineOptions& o, std::vector<InputEvent> in) {
    ResultHeader h;
    h.modVersion = "test";
    Engine e(g, std::move(in), o, h);
    e.run();
    return e.result();
}
const SampleRec* sampleAt(const WindowRecord& w, int tau) {
    for (const auto& s : w.samples) if (s.tau == tau) return &s;
    return nullptr;
}

}  // namespace

TEST(desync_the_toy_reproduces_the_report) {
    const auto g = deskGame();
    const auto in = deskMacro();
    const auto base = g.runFull(in);
    CHECK(!base.died && base.endTick >= 0);
    const auto recordedPress = g.runFull(movedLinkedInputs(in, 1, 2, -1, 0));
    CHECK(recordedPress.died && recordedPress.deathTick <= 110);          // press as recorded: dies before the next release
    const auto earlyPress = g.runFull(movedLinkedInputs(in, 1, 2, -1, -1));
    CHECK(earlyPress.died && earlyPress.deathTick > 110);                 // press one early: survives it, dies later
}

TEST(desync_counts_the_release_that_only_the_rest_of_the_recording_rejects) {
    auto g = deskGame();
    const auto off = run(g, deskOptions(false), deskMacro());
    const auto on = run(g, deskOptions(true), deskMacro());
    const WindowRecord *a = off.find(1), *b = on.find(1);
    CHECK(a && b);
    if (!a || !b) return;
    CHECK_EQ(a->headlineTicks(), 1);
    CHECK_EQ(a->desyncTicks(), 0);
    CHECK_EQ(b->headlineTicks(), 2);
    CHECK_EQ(b->desyncTicks(), 1);
    CHECK_EQ(b->desyncNextTick, 80);
    CHECK(!b->toCompletion);
    const SampleRec* s = sampleAt(*b, -1);
    CHECK(s && s->verdict == Verdict::Pass && (s->flags & SampleFlag::Desync) && s->partnerShift() == -1);
    CHECK(b->note.find("desync ticks, counted: 49") != std::string::npos);
    CHECK(std::any_of(on.notes.begin(), on.notes.end(), [](const std::string& n) { return n.rfind("Desync:", 0) == 0; }));
    CHECK(on.header.options.desyncRule && on.header.options.desyncRange == 3 && !on.header.options.waveLocal);
    CHECK(!off.header.options.desyncRule && off.header.options.desyncRange == 0);
    CHECK(toJson(on).find("\"desync\":true") != std::string::npos);
    CHECK(toRunsCsv(on).find(",80,79,desync,pass,") != std::string::npos);
}

// The two other ways an offset gets to the check: screening passes and the run to the end fails (short horizon); the offset is the outermost of the scan (extension).
TEST(desync_is_found_after_a_screening_false_pass_and_at_the_edge_of_the_scan) {
    for (const bool shortHorizon : {true, false}) {
        auto g = deskGame();
        auto o = deskOptions(true);
        if (shortHorizon) o.search.screenHorizon = 30; else o.search.scanRange = 1;
        const auto r = run(g, o, deskMacro());
        const WindowRecord* w = r.find(1);
        CHECK(w);
        if (!w) continue;
        CHECK_EQ(w->headlineTicks(), 2);
        CHECK_EQ(w->desyncTicks(), 1);
        if (shortHorizon) CHECK(w->screenFalsePasses >= 1);
        else CHECK(sampleAt(*w, -2) != nullptr);
    }
}

TEST(desync_results_round_trip_and_older_layouts_have_no_rule) {
    auto g = deskGame();
    const auto on = run(g, deskOptions(true), deskMacro());
    const auto bytes = serializeResult(on);
    ResultStore back;
    std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(on, back) && newFieldsEqual(on, back));
    CHECK(back.find(1) && back.find(1)->desyncNextTick == 80 && back.find(1)->desyncTicks() == 1);
    CHECK(serializeResult(back) == bytes);
}

// Random levels and macros, in a tap mode, a hold mode and both window models. The oracle is the toy run to the end:
//   a clean pass survives the whole level; a desync pass survives up to and including the tick of the input after the next one;
//   a failed offset has NO move of the next input, within the range, that survives that far.
TEST(desync_agrees_with_exhaustive_runs_in_every_mode) {
    std::mt19937 rng(416);
    auto pick = [&](int lo, int hi) { return lo + int(rng() % unsigned(hi - lo + 1)); };
    int levels = 0, desyncSeen = 0, failedSeen = 0;
    for (int attempt = 0; attempt < 6000 && levels < 160; attempt++) {
        toy::Game g;
        g.lvl.endX = 300;
        g.lvl.startMode = (attempt / 2) % 2 == 0 ? (attempt % 3 == 0 ? 2 : 0) : (attempt % 3 == 0 ? 1 : 5);   // ufo / cube, ship / robot
        g.reportsMode = true;
        std::vector<InputEvent> in;
        int t = pick(5, 30);
        for (uint32_t q = 0; q < 8 && t < 270; q++) {
            in.push_back(q % 2 == 0 ? press(t, q) : release(t, q));
            t += q % 2 == 0 ? pick(2, 14) : pick(8, 36);
        }
        // spikes are added one at a time, and only where the recorded run still gets past them: they crowd the path without blocking it
        for (int k = 0; k < 60 && g.lvl.spikes.size() < 6; k++) {
            g.lvl.spikes.push_back({pick(30, 280), pick(1, 4), pick(8, 60)});
            if (g.runFull(in).died) g.lvl.spikes.pop_back();
        }
        const auto base = g.runFull(in);
        if (base.died || base.endTick < 0) continue;
        levels++;
        EngineOptions o;
        o.canaryEvery = 0;
        o.pruneDead = false;
        o.search.model = attempt % 2 == 0 ? WindowModel::Linked : WindowModel::Strict;
        o.search.scanRange = 6;
        o.tapRule = true;
        o.desyncRule = true;
        const auto r = run(g, o, in);
        const bool tapMode = isTapMode(g.lvl.startMode);
        for (const auto& w : r.records) {
            const size_t i = w.input;
            size_t next = i + 1;
            if (tapMode && in[i].edge == Edge::Press) next = i + 2;      // the release of a tap is not a downstream input
            const bool haveNext = next < in.size();
            const size_t after = next + (tapMode ? 2 : 1);
            const int horizon = haveNext && after < in.size() ? in[after].tick : INT_MAX;
            const bool tapPress = tapMode && in[i].edge == Edge::Press;
            // the list with the click at tau and the next input moved by `shift`; empty when the order of the inputs would change
            auto moved = [&](int tau, int shift) {
                auto v = in;
                v[i].tick += tau;
                if (tapPress && i + 1 < in.size() && tau >= in[i + 1].tick - in[i].tick) v[i + 1].tick += tau;
                v[next].tick += shift;
                if (tapMode && v[next].edge == Edge::Press && next + 1 < in.size() && shift >= in[next + 1].tick - in[next].tick) v[next + 1].tick += shift;
                for (size_t k = 1; k < v.size(); k++)
                    if (v[k].tick - v[k - 1].tick < std::min(in[k].tick - in[k - 1].tick, 1)) return std::vector<InputEvent>{};
                for (size_t k = 0; k < v.size(); k++)
                    if (v[k].tick != in[k].tick && (v[k].tick < 0 || v[k].tick > base.endTick)) return std::vector<InputEvent>{};
                return v;
            };
            auto survives = [&](const std::vector<InputEvent>& v) {
                const auto f = g.runFull(v);
                return f.died ? f.deathTick > horizon : f.endTick >= 0;
            };
            for (const auto& s : w.samples) {
                if (s.tau == 0) continue;
                const std::string where = "attempt " + std::to_string(attempt) + " input " + std::to_string(i) + " tau " + std::to_string(s.tau);
                if (s.flags & SampleFlag::Desync) {
                    desyncSeen++;
                    CHECK_MSG(haveNext && !moved(s.tau, s.partnerShift()).empty() && survives(moved(s.tau, s.partnerShift())), where);
                } else if (s.verdict == Verdict::Pass) {
                    auto v = in;
                    v[i].tick += s.tau;
                    if (w.linked || (tapPress && i + 1 < in.size() && s.tau >= in[i + 1].tick - in[i].tick)) v[i + 1].tick += s.tau;
                    std::stable_sort(v.begin(), v.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
                    const auto f = g.runFull(v);
                    CHECK_MSG(!f.died && f.endTick >= 0, where);
                } else if (haveNext) {
                    failedSeen++;
                    for (int shift = -3; shift <= 3; shift++) {
                        const auto v = moved(s.tau, shift);
                        if (!v.empty()) CHECK_MSG(!survives(v), where + " shift " + std::to_string(shift));
                    }
                }
            }
        }
    }
    std::printf("  (%d levels, %d desync samples, %d failed samples checked)\n", levels, desyncSeen, failedSeen);
    CHECK(levels >= 100 && desyncSeen > 20 && failedSeen > 100);
}
