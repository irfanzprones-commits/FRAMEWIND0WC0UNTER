// Helpers shared by the analysis tests: build a baseline against a simulator, drive one InputSearch synchronously, and the exhaustive ORACLE.
#pragma once
#include "ToyGame.hpp"
#include "analysis/Baseline.hpp"
#include "analysis/Judge.hpp"
#include "analysis/Search.hpp"

namespace th {
using namespace gdfwr::fw;
using toy::press;
using toy::release;

struct Built { bool ok = false; BaselineRecord rec; BaselineFailure fail; };
inline Built buildBaseline(ISimulator& g, std::vector<InputEvent> in, BaselineOptions opt = {}) {
    BaselineBuilder b(std::move(in), opt, g.environment());
    uint64_t id = 1;
    for (;;) {
        auto rq = b.nextRequest(id++);
        TrialReport r;
        do { r = g.runTrial(rq); } while (r.pending);
        auto st = b.feed(std::move(r));
        if (st == BaselineBuilder::State::NeedMore) continue;
        Built out;
        out.ok = st == BaselineBuilder::State::Done;
        if (out.ok) out.rec = b.takeRecord(); else out.fail = b.failure();
        return out;
    }
}

// One window, searched synchronously against `sim`.
inline WindowRecord runSearch(ISimulator& sim, const BaselineRecord& base, const std::vector<InputEvent>& inputs, size_t idx, SearchOptions so, uint64_t& ids) {
    so.physics = sim.environment().reportsPhysics;
    InputSearch s(base, inputs, idx, so);
    while (auto q = s.next()) {
        auto list = s.trialInputs(*q);
        TrialRequest rq;
        rq.id = ids++;
        s.fillRequest(rq, *q, list);
        TrialReport rep;
        do { rep = sim.runTrial(rq); } while (rep.pending);
        if (q->remove) s.feedRemoval(rep);
        else s.feed(*q, judge(s.context(*q), rep));
    }
    return s.record();
}

// The ORACLE: an exhaustive run of the toy to the end of the level. A trial passes iff the player survives and the route equals the baseline's.
inline bool oraclePass(const toy::Game& g, const BaselineRecord& base, const std::vector<InputEvent>& inputs, size_t idx, int tau) {
    auto f = g.runFull(movedInputs(inputs, idx, tau));
    return !f.died && f.endTick >= 0 && compareRoutes(base.route, f.route, RouteCheck::Complete).equal;
}
// The oracle's window over [lo, hi] as an IntervalSet (positions the macro does not allow are skipped by the caller).
inline IntervalSet oracleSet(const toy::Game& g, const BaselineRecord& base, const std::vector<InputEvent>& inputs, size_t idx, int lo, int hi) {
    IntervalSet s;
    for (int t = lo; t <= hi; t++) if (oraclePass(g, base, inputs, idx, t)) s.add(t);
    return s;
}
inline toy::Level spikeLevel() { toy::Level l; l.endX = 300; l.spikes = {{150, 2, 30}}; return l; }
inline std::vector<InputEvent> oneJump(int p = 142, int r = 150) { return {press(p, 0), release(r, 1)}; }
// What a layout older than format 6 can hold of a result: no run list, no grid test (and no wave size, which only a wave-rule result carries).
inline ResultStore beforeFormat6(ResultStore r) {
    for (auto& w : r.records) w.runs.clear();
    r.grid = {};
    r.header.options.waveSize = false;
    return r;
}
// Deep equality of two results (every field the file format stores; the run lists and the grid test are compared by newFieldsEqual).
inline bool sameStore(const ResultStore& a, const ResultStore& b) {
    const auto &x = a.header, &y = b.header;
    if (x.spec != y.spec || x.gameVersion != y.gameVersion || x.loaderVersion != y.loaderVersion || x.modVersion != y.modVersion || x.levelId != y.levelId || x.levelName != y.levelName ||
        x.levelHash != y.levelHash || x.macroHash != y.macroHash || x.tps != y.tps || x.inputModel != y.inputModel || x.stepMode != y.stepMode || x.setup != y.setup ||
        x.hashCoverage != y.hashCoverage || x.routeCoverage != y.routeCoverage || x.snapshotTier != y.snapshotTier || x.randomTriggers != y.randomTriggers ||
        x.baselineReplays != y.baselineReplays || x.baselineEndTick != y.baselineEndTick || x.baselineDigest != y.baselineDigest || x.originalCheck != y.originalCheck ||
        x.originalTicksCompared != y.originalTicksCompared || x.levelEndVia != y.levelEndVia || !(x.options == y.options) || x.startedUtc != y.startedUtc ||
        x.finishedUtc != y.finishedUtc || x.trials != y.trials || x.ticksSimulated != y.ticksSimulated || x.canaries != y.canaries) return false;
    if (a.complete != b.complete || a.abortCode != b.abortCode || a.abortMessage != b.abortMessage || a.notes != b.notes || !(a.inputs == b.inputs) || a.tapSeqs != b.tapSeqs ||
        a.records.size() != b.records.size()) return false;
    for (size_t i = 0; i < a.records.size(); i++) {
        const auto &p = a.records[i], &q = b.records[i];
        if (p.input != q.input || p.player != q.player || p.edge != q.edge || p.tick != q.tick || p.seq != q.seq || p.progress != q.progress || p.status != q.status ||
            p.limitEarly != q.limitEarly || p.limitLate != q.limitLate || p.totalExact != q.totalExact || !(p.effective == q.effective) || !(p.raw == q.raw) || p.rawBasis != q.rawBasis ||
            p.rawOrigin != q.rawOrigin || p.rangeLo != q.rangeLo || p.rangeHi != q.rangeHi || p.resolution != q.resolution || p.toCompletion != q.toCompletion ||
            p.screenHorizon != q.screenHorizon || p.trials != q.trials || p.screenFalsePasses != q.screenFalsePasses || p.linked != q.linked || p.partnerTick != q.partnerTick ||
            p.note != q.note || p.samples.size() != q.samples.size()) return false;
        for (size_t k = 0; k < p.samples.size(); k++) {
            const auto &m = p.samples[k], &n = q.samples[k];
            if (m.tau != n.tau || m.verdict != n.verdict || m.proof != n.proof || m.deathTick != n.deathTick || m.routeIndex != n.routeIndex || m.flags != n.flags || m.partnerTau != n.partnerTau) return false;
        }
    }
    return true;
}

inline bool newFieldsEqual(const ResultStore& a, const ResultStore& b) {
    if (a.records.size() != b.records.size() || !(a.grid == b.grid)) return false;
    for (size_t i = 0; i < a.records.size(); i++) if (!(a.records[i].runs == b.records[i].runs)) return false;
    return true;
}
}  // namespace th
