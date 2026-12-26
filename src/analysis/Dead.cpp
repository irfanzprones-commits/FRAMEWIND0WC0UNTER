#include "Dead.hpp"

#include <algorithm>

namespace gdfwr::fw {

std::vector<Click> listClicks(const std::vector<InputEvent>& in) {
    std::vector<Click> v;
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i].edge != Edge::Press) continue;
        v.push_back(Click{i, pairedRelease(in, i)});
    }
    return v;
}

std::vector<InputEvent> withoutSeqs(const std::vector<InputEvent>& list, uint32_t a, uint32_t b) {
    std::vector<InputEvent> v;
    v.reserve(list.size());
    for (const auto& e : list) if (e.seq != a && e.seq != b) v.push_back(e);
    return v;
}

DeadProbe::DeadProbe(const BaselineRecord& base, std::vector<InputEvent> without, int firstChanged, int lastChanged, SearchOptions opt)
    : base_(base), without_(std::move(without)), first_(firstChanged), last_(lastChanged), opt_(opt) {}

JudgeContext DeadProbe::context() const {
    JudgeContext cx;
    cx.base = &base_;
    cx.lastChangedTick = last_;
    return cx;
}

void DeadProbe::fillRequest(TrialRequest& rq) const {
    rq.inputs = &without_;
    rq.startTick = 0;
    rq.hardLimitTick = opt_.hardLimitTick;
    rq.physFrom = rq.physTo = -1;
    if (stage_ == Stage::Confirm) {
        rq.toCompletion = true;
        rq.horizonTick = INT_MAX;
        rq.wantTrace = true;
        rq.rejoinAfterTick = -1;
        rq.baselineHashes = nullptr;
        rq.tag = "dead click, run to the end";
    } else {
        rq.toCompletion = false;
        rq.wantTrace = false;
        rq.horizonTick = int(std::min<long long>((long long)last_ + opt_.screenHorizon, opt_.hardLimitTick));
        rq.rejoinAfterTick = last_ + 1;
        rq.rejoinTicks = opt_.rejoinTicks;
        rq.baselineHashes = &base_.hashes;
        rq.tag = "dead click, screening";
    }
}

void DeadProbe::feed(const TrialReport& rep) {
    trials_++;
    if (stage_ == Stage::Screen) {
        const Outcome o = judge(context(), rep);
        if (o.verdict == Verdict::Pass && o.proof == PassProof::Rejoined) { stage_ = Stage::Confirm; return; }
        stage_ = Stage::Done;
        dead_ = false;
        note_ = o.verdict == Verdict::Pass ? "the run without the click did not return to the baseline's state" : std::string("without the click: ") + verdictName(o.verdict);
        return;
    }
    // Stage::Confirm: a complete trace, compared tick for tick with the baseline from the first tick after the last removed input
    stage_ = Stage::Done;
    dead_ = false;
    if (rep.end != Termination::LevelEnd) { note_ = std::string("the run without the click ended with ") + terminationName(rep.end); return; }
    if (rep.endTick != base_.endTick) { note_ = "the level ended at a different tick without the click"; return; }
    if (!compareRoutes(base_.route, rep.route, RouteCheck::Complete).equal) { note_ = "the route is different without the click"; return; }
    if (rep.hashes.size() != base_.hashes.size()) { note_ = "the trace has a different length"; return; }
    for (size_t t = size_t(std::max(0, last_ + 1)); t < rep.hashes.size(); t++)
        if (rep.hashes[t] != base_.hashes[t]) { note_ = "the state differs at tick " + std::to_string(t) + " without the click"; return; }
    dead_ = true;
    note_ = "removing the click changes nothing after tick " + std::to_string(last_);
}

}  // namespace gdfwr::fw
