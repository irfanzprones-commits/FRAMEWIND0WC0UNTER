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

std::vector<int> practiceSnapshotTicks(const std::vector<InputEvent>& inputs, size_t firstInput, int margin) {
    // the ticks at which no snapshot may be taken, as intervals (from, to]: after a press until one tick after the release
    std::vector<std::pair<int, int>> blocked;
    bool held[2] = {false, false};
    for (const auto& e : inputs) {
        const bool before = held[0] || held[1];
        held[e.player & 1] = e.edge == Edge::Press;
        const bool now = held[0] || held[1];
        if (!before && now) {
            if (blocked.empty() || e.tick > blocked.back().second) blocked.push_back({e.tick, INT_MAX});
            else blocked.back().second = INT_MAX;
        } else if (before && !now) blocked.back().second = e.tick + 1;
    }
    std::vector<int> out;
    if (inputs.empty()) return out;
    const int spacing = std::max(kPracticeMinSpacing, inputs.back().tick / kPracticeMaxSnapshots + 1);
    size_t b = 0;                                                  // the number of intervals that begin before t
    for (size_t i = firstInput; i < inputs.size(); i++) {
        int t = inputs[i].tick - std::max(0, margin);
        while (b < blocked.size() && blocked[b].first < t) b++;
        while (b > 0 && blocked[b - 1].first >= t) b--;
        if (b > 0 && t <= blocked[b - 1].second) t = blocked[b - 1].first;
        if (t >= kPracticeMinTick && (out.empty() || t - out.back() >= spacing)) out.push_back(t);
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

// The latest snapshot that is not known to be wrong and lies before everything this run does differently or has to look at.
int CheckpointSimulator::choose(const TrialRequest& rq) {
    if (!rq.inputs) return -1;
    const int firstDiff = firstDifferentTick(refInputs_, *rq.inputs);
    int bound = firstDiff;
    if (!rq.toCompletion) bound = std::min(bound, rq.horizonTick);
    if (rq.rejoinAfterTick >= 0) bound = std::min(bound, rq.rejoinAfterTick);
    // A canary (the unchanged macro, to the end, traced) takes turns between the snapshots that passed and 0%: a leak of the game's state can show in either.
    if (firstDiff == INT_MAX && rq.toCompletion && rq.wantTrace && passed_ > 0) {
        int turn = int(canaries_++ % uint64_t(passed_ + 1));
        for (size_t k = 0; k < snaps_.size(); k++)
            if (snaps_[k].check == Check::Passed && turn-- == 0) return int(k);
        return -1;
    }
    for (int k = int(snaps_.size()) - 1; k >= 0; k--) {
        const Snap& s = snaps_[size_t(k)];
        if (s.tick > bound || s.check == Check::Failed) continue;
        if (s.check == Check::Untested && failsInRow_ >= kPracticeMaxFails) continue;
        return k;
    }
    return -1;
}

void CheckpointSimulator::verify(size_t k, const TrialReport& report) {
    TrialReport r = report;
    std::string d;
    if (r.end == Termination::Invalid) d = r.invalidWhy.empty() ? std::string("the run could not be used") : r.invalidWhy;
    else {
        splice(r, wholeRun(), snaps_[k].tick);
        d = runDifference(ref_, r);
    }
    if (d.empty()) {
        snaps_[k].check = Check::Passed;
        failsInRow_ = 0;
        if (++passed_ % kPracticeSpotEvery == 0) checksLeft_++;
        return;
    }
    snaps_[k].check = Check::Failed;
    failed_++;
    failsInRow_++;
    if (failure_.empty()) failure_ = "a run from the checkpoint at tick " + std::to_string(snaps_[k].tick) + " is not equal to the run from 0% (" + d + ")";
    if (passed_ == 0 && (failsInRow_ >= kPracticeMaxFails || failed_ == int(snaps_.size()))) off(failure_);
}

void CheckpointSimulator::splice(TrialReport& r, const TrialRequest& rq, int start) const {
    const size_t c = size_t(start);
    if (rq.wantTrace) {
        r.hashes.insert(r.hashes.begin(), ref_.hashes.begin(), ref_.hashes.begin() + ptrdiff_t(c));
        r.samples.insert(r.samples.begin(), ref_.samples.begin(), ref_.samples.begin() + ptrdiff_t(c));
    }
    Route route;
    for (const auto& ev : ref_.route) if (ev.tick < start) route.push_back(ev);
    route.insert(route.end(), r.route.begin(), r.route.end());
    r.route = std::move(route);
    if (rq.physFrom >= 0 && rq.physFrom < start && !ref_.physHashes.empty()) {
        const size_t from = size_t(rq.physFrom);
        const size_t to = size_t(std::min(rq.physTo, start - 1)) + 1;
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
        if (own.captureTicks.empty()) { off("there is no tick before a click at which a checkpoint could be placed"); return inner_.runTrial(rq); }
        if (!prepId_) prepId_ = kOwnId | ++ids_;
        own.id = prepId_;
        TrialReport r = inner_.runTrial(own);
        if (r.pending) return pending;
        prepId_ = 0;
        if (const std::string d = runDifference(ref_, r); !d.empty()) off("the run that made the checkpoints did not repeat the baseline (" + d + ")");
        else if (r.capturedTicks.empty()) off("the game could not make a checkpoint in the silent replay (display-frame stepping, Practice Mode switched off for the replay, or no checkpoint support)");
        else {
            std::sort(r.capturedTicks.begin(), r.capturedTicks.end());
            for (int t : r.capturedTicks) snaps_.push_back({t, Check::Untested});
            phase_ = Phase::Active;
        }
        return pending;
    }

    if (!job_.live || job_.outer != rq.id) {
        job_ = {};
        job_.live = true;
        job_.outer = rq.id;
        job_.snap = choose(rq);
        job_.fastId = kOwnId | ++ids_;
        job_.fullId = kOwnId | ++ids_;
    }
    if (job_.snap < 0) {
        TrialReport r = inner_.runTrial(rq);
        if (!r.pending) job_.live = false;
        return r;
    }
    const size_t k = size_t(job_.snap);
    const int start = snaps_[k].tick;

    if (snaps_[k].check == Check::Untested) {
        TrialRequest own = wholeRun();
        own.startTick = start;
        if (!prepId_) prepId_ = kOwnId | ++ids_;
        own.id = prepId_;
        TrialReport r = inner_.runTrial(own);
        if (r.pending) return pending;
        prepId_ = 0;
        verify(k, r);
        job_.live = false;                        // choose again: this one passed, or an earlier one is taken
        return pending;
    }

    const bool changed = firstDifferentTick(refInputs_, *rq.inputs) != INT_MAX;
    const bool check = checksLeft_ > 0 && changed;

    if (!job_.checking) {
        TrialRequest own = rq;
        own.id = job_.fastId;
        own.startTick = start;
        own.prefixSafeUntilTick = 0;
        own.prefixRoute = nullptr;
        own.wantEndState = check;
        TrialReport r = inner_.runTrial(own);
        if (r.pending) return pending;
        const bool unusable = r.end == Termination::Invalid;
        if (!unusable) splice(r, rq, start);
        if (!unusable && !check) { used_++; lastStart_ = start; job_.live = false; return r; }
        job_.fast = std::move(r);
        job_.checking = true;
        return pending;
    }

    TrialRequest own = rq;                       // from 0%
    own.id = job_.fullId;
    own.wantEndState = true;
    TrialReport full = inner_.runTrial(own);
    if (full.pending) return pending;
    if (check && full.end != Termination::Invalid && job_.fast.end != Termination::Invalid) {
        checksLeft_--;
        if (sameOutcome(full, job_.fast)) { used_++; lastStart_ = start; }
        else {
            suspect_ = used_ > 0;
            off("a changed run from the checkpoint at tick " + std::to_string(start) + " ended differently from the same run from 0%");
        }
    }
    job_.live = false;
    return full;
}

}  // namespace gdfwr::fw
