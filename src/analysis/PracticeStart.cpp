#include "PracticeStart.hpp"

#include <algorithm>
#include <cmath>

#include "Baseline.hpp"

namespace gdfwr::fw {
namespace {
constexpr uint64_t kOwnId = uint64_t(1) << 63;   // ids of the runs this class makes itself never meet the engine's

// Everything the baseline gate compares, plus the facts about player 1 that a checkpoint could get wrong without changing the state hash at once.
std::string runDifference(const TrialReport& a, const TrialReport& b) {
    if (auto m = firstMismatch(a, b)) return describeMismatch(*m);
    if (a.hashes.size() != b.hashes.size() || a.samples.size() != b.samples.size()) return "the two traces have a different length";
    for (size_t t = 0; t < a.samples.size(); t++) {
        const auto &p = a.samples[t], &q = b.samples[t];
        const double turn = std::fabs(std::remainder(double(p.rot1) - double(q.rot1), 360.0));
        if (turn > 0.5 || p.rw1 != q.rw1 || p.rh1 != q.rh1 || p.mode1 != q.mode1)
            return "the player's rotation, hit box or vehicle differs at tick " + std::to_string(t);
    }
    if (!a.physHashes.empty() && !b.physHashes.empty() && (a.physFrom != b.physFrom || a.physHashes != b.physHashes)) return "the physics state differs";
    return {};
}

bool sameOutcome(const TrialReport& a, const TrialReport& b) {
    return a.end == b.end && a.endTick == b.endTick && a.deathTick == b.deathTick && a.diedMask == b.diedMask && a.rejoinStart == b.rejoinStart &&
           a.finalHash == b.finalHash && a.endState == b.endState && compareRoutes(a.route, b.route, RouteCheck::Complete).equal && a.hashes == b.hashes &&
           a.physFrom == b.physFrom && a.physHashes == b.physHashes;
}
}  // namespace

size_t firstInputAtOrAfter(const std::vector<InputEvent>& inputs, int tick) {
    size_t i = 0;
    while (i < inputs.size() && inputs[i].tick < tick) i++;
    return i;
}

int firstDifferentTick(const std::vector<InputEvent>& a, const std::vector<InputEvent>& b) {
    size_t i = 0;
    while (i < a.size() && i < b.size() && a[i].tick == b[i].tick && a[i].player == b[i].player && a[i].edge == b[i].edge) i++;
    int first = INT_MAX;
    if (i < a.size()) first = std::min(first, a[i].tick);
    if (i < b.size()) first = std::min(first, b[i].tick);
    return first;
}

std::vector<int> practiceCaptureTicks(const std::vector<InputEvent>& inputs, int checkpointTick, int margin) {
    std::vector<int> out;
    for (int t = checkpointTick - std::max(0, margin); t >= kPracticeMinTick && int(out.size()) < kPracticeCandidates; t--) {
        bool held[2] = {false, false};
        int released = INT_MIN / 2;
        for (size_t i = 0; i < inputs.size() && inputs[i].tick < t; i++) {
            held[inputs[i].player & 1] = inputs[i].edge == Edge::Press;
            if (inputs[i].edge == Edge::Release) released = inputs[i].tick;
        }
        if (held[0] || held[1] || released > t - 2) continue;
        out.push_back(t);
        t -= kPracticeSpacing - 1;
    }
    return out;
}

CheckpointSimulator::CheckpointSimulator(ISimulator& inner, std::vector<int> captureTicks, int spotChecks)
    : inner_(inner), wanted_(std::move(captureTicks)), checksLeft_(spotChecks) {}

void CheckpointSimulator::off(std::string why) {
    phase_ = Phase::Off;
    if (why_.empty()) why_ = std::move(why);
}

TrialRequest CheckpointSimulator::wholeRun() const {
    TrialRequest rq;
    rq.inputs = &refInputs_;
    rq.toCompletion = true;
    rq.wantTrace = true;
    rq.physFrom = 0;
    rq.physTo = INT_MAX;
    rq.hardLimitTick = hardLimit_;
    return rq;
}

bool CheckpointSimulator::eligible(const TrialRequest& rq) const {
    if (!rq.inputs || firstDifferentTick(refInputs_, *rq.inputs) < start_) return false;
    if (!rq.toCompletion && rq.horizonTick < start_) return false;
    return rq.rejoinAfterTick < 0 || rq.rejoinAfterTick >= start_;
}

void CheckpointSimulator::splice(TrialReport& r, const TrialRequest& rq) const {
    const size_t c = size_t(start_);
    if (rq.wantTrace) {
        r.hashes.insert(r.hashes.begin(), ref_.hashes.begin(), ref_.hashes.begin() + ptrdiff_t(c));
        r.samples.insert(r.samples.begin(), ref_.samples.begin(), ref_.samples.begin() + ptrdiff_t(c));
    }
    Route route;
    for (const auto& ev : ref_.route) if (ev.tick < start_) route.push_back(ev);
    route.insert(route.end(), r.route.begin(), r.route.end());
    r.route = std::move(route);
    if (rq.physFrom >= 0 && rq.physFrom < start_ && !ref_.physHashes.empty()) {
        const size_t from = size_t(rq.physFrom);
        const size_t to = size_t(std::min(rq.physTo, start_ - 1)) + 1;
        r.physHashes.insert(r.physHashes.begin(), ref_.physHashes.begin() + ptrdiff_t(from), ref_.physHashes.begin() + ptrdiff_t(to));
        r.physFrom = rq.physFrom;
    }
}

TrialReport CheckpointSimulator::runTrial(const TrialRequest& rq) {
    TrialReport pending;
    pending.pending = true;

    // the baseline is always a run from 0%; its first complete trace is what everything else is compared with
    if (rq.fromLevelStart) {
        TrialReport r = inner_.runTrial(rq);
        if (!r.pending && !haveRef_ && rq.inputs && rq.toCompletion && rq.wantTrace && r.end == Termination::LevelEnd) {
            ref_ = r;
            refInputs_ = *rq.inputs;
            hardLimit_ = rq.hardLimitTick;
            haveRef_ = true;
        }
        return r;
    }
    if (phase_ == Phase::Off || !haveRef_) return inner_.runTrial(rq);

    if (phase_ == Phase::Capture) {
        TrialRequest own = wholeRun();
        for (int t : wanted_) if (t > 0 && t < ref_.endTick) own.captureTicks.push_back(t);
        if (own.captureTicks.empty()) { off("there is no tick before the checkpoint at which the analysis could start"); return inner_.runTrial(rq); }
        if (!prepId_) prepId_ = kOwnId | ++ids_;
        own.id = prepId_;
        TrialReport r = inner_.runTrial(own);
        if (r.pending) return pending;
        prepId_ = 0;
        if (const std::string d = runDifference(ref_, r); !d.empty()) off("the run that made the checkpoint did not repeat the baseline (" + d + ")");
        else if (r.capturedTicks.empty()) off("the game could not make a checkpoint in the silent replay (display-frame stepping, Practice Mode switched off for the replay, or no checkpoint support)");
        else {
            captured_ = r.capturedTicks;
            std::sort(captured_.rbegin(), captured_.rend());
            start_ = captured_.front();
            phase_ = Phase::Verify;
        }
        return pending;
    }

    if (phase_ == Phase::Verify) {
        TrialRequest own = wholeRun();
        start_ = captured_[candidate_];
        own.startTick = start_;
        if (!prepId_) prepId_ = kOwnId | ++ids_;
        own.id = prepId_;
        TrialReport r = inner_.runTrial(own);
        if (r.pending) return pending;
        prepId_ = 0;
        std::string d;
        if (r.end == Termination::Invalid) d = r.invalidWhy.empty() ? std::string("the run could not be used") : r.invalidWhy;
        else {
            splice(r, own);
            d = runDifference(ref_, r);
        }
        if (d.empty()) phase_ = Phase::Active;
        else if (++candidate_ >= captured_.size()) off("a run from the checkpoint is not equal to the run from 0% (" + d + ")");
        return pending;
    }

    if (job_.outer != rq.id) {
        if (!eligible(rq)) return inner_.runTrial(rq);
        job_ = {};
        job_.outer = rq.id;
        job_.fastId = kOwnId | ++ids_;
        job_.fullId = kOwnId | ++ids_;
    }
    const bool changed = firstDifferentTick(refInputs_, *rq.inputs) != INT_MAX;
    const bool check = checksLeft_ > 0 && changed;

    if (!job_.checking) {
        TrialRequest own = rq;
        own.id = job_.fastId;
        own.startTick = start_;
        own.prefixSafeUntilTick = 0;
        own.prefixRoute = nullptr;
        own.wantEndState = check;
        TrialReport r = inner_.runTrial(own);
        if (r.pending) return pending;
        const bool unusable = r.end == Termination::Invalid;
        if (!unusable) splice(r, rq);
        if (!unusable && !check) { used_++; job_ = {}; return r; }
        job_.fast = std::move(r);
        job_.checking = true;
        return pending;
    }

    TrialRequest own = rq;                       // from 0%
    own.id = job_.fullId;
    own.wantEndState = true;
    TrialReport full = inner_.runTrial(own);
    if (full.pending) return pending;
    if (full.end != Termination::Invalid && job_.fast.end != Termination::Invalid) {
        checksLeft_--;
        if (sameOutcome(full, job_.fast)) used_++;
        else off("a changed run from the checkpoint ended differently from the same run from 0%");
    }
    job_ = {};
    return full;
}

}  // namespace gdfwr::fw
