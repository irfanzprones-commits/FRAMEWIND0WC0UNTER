#include "Engine.hpp"

#include <algorithm>
#include <ctime>

namespace gdfwr::fw {

const char* phaseName(Phase p) {
    switch (p) {
        case Phase::Baseline: return "baseline";
        case Phase::Dead: return "dead clicks";
        case Phase::Search: return "windows";
        case Phase::Finished: return "finished";
    }
    return "?";
}

OptionsSnapshot snapshotOf(const EngineOptions& o) {
    OptionsSnapshot s;
    s.scanRange = o.search.scanRange;
    s.extendMax = o.search.extendMax;
    s.screenHorizon = o.search.screenHorizon;
    s.rejoinTicks = o.search.rejoinTicks;
    s.confirmSmall = o.search.confirmSmall;
    s.repeats = o.search.repeats;
    s.horizonPolicy = int(o.search.horizon);
    s.windowModel = int(o.search.model);
    s.tapRule = o.tapRule;
    s.waveRule = o.waveRule && o.search.model == WindowModel::Linked;   // the rule moves a LINKED partner: with the strict model there is nothing to move
    s.waveLocal = s.waveRule && o.waveLocal;                            // the half tick is only left over by the wave rule
    s.baselineReplays = std::max(2, o.baseline.replays);
    s.canaryEvery = o.canaryEvery;
    s.pruneDead = o.pruneDead;
    s.requireRealPlayback = o.baseline.requireRealPlayback;
    s.maxTrials = o.maxTrials;
    return s;
}

Engine::Engine(ISimulator& sim, std::vector<InputEvent> inputs, EngineOptions opt, ResultHeader headerSeed)
    : sim_(sim), inputs_(std::move(inputs)), opt_(std::move(opt)) {
    // an input that is replayed but not measured (the synthetic last release) is not a partner either: it would only drag the real click's late side into the end of the level
    for (uint32_t q : opt_.skipSeqs)
        if (std::find(opt_.search.noPartner.begin(), opt_.search.noPartner.end(), q) == opt_.search.noPartner.end()) opt_.search.noPartner.push_back(q);
    store_.header = std::move(headerSeed);
    store_.inputs = inputs_;
    store_.header.options = snapshotOf(opt_);
    store_.header.startedUtc = int64_t(std::time(nullptr));
    current_ = inputs_;
}

void Engine::resumeFrom(ResultStore previous) { resume_ = std::move(previous); }

std::string Engine::validateInputs() const {
    bool held[2] = {false, false};
    std::set<uint32_t> seqs;
    for (size_t i = 0; i < inputs_.size(); i++) {
        const auto& e = inputs_[i];
        if (e.player > 1) return "input " + std::to_string(i) + " has an unknown player";
        if (i && e.tick < inputs_[i - 1].tick) return "the inputs are not in tick order (input " + std::to_string(i) + ")";
        if (e.tick < 0) return "input " + std::to_string(i) + " has a negative tick";
        if (!seqs.insert(e.seq).second) return "two inputs share the identity " + std::to_string(e.seq);
        if (e.edge == Edge::Press) { if (held[e.player]) return "player " + std::to_string(e.player + 1) + " presses twice in a row (input " + std::to_string(i) + ")"; held[e.player] = true; }
        else { if (!held[e.player]) return "player " + std::to_string(e.player + 1) + " releases without a press (input " + std::to_string(i) + ")"; held[e.player] = false; }
    }
    return {};
}

// ---- driving ---------------------------------------------------------------------------------------------------------------------------------
bool Engine::step() {
    if (phase_ == Phase::Finished) return false;
    if (cancelled_) pending_.has = false;            // a trial in flight is abandoned; the simulator starts afresh when the next request has another id
    if (!pending_.has && !plan()) return phase_ != Phase::Finished;
    TrialReport rep = sim_.runTrial(pending_.rq);
    if (rep.pending) return true;                    // the simulator ran out of its time slice: call again with the same request
    trials_++;
    ticks_ += uint64_t(std::max(0, rep.ticksSimulated));
    pending_.has = false;
    dispatch(std::move(rep));
    return phase_ != Phase::Finished;
}

bool Engine::plan() {
    for (;;) {
        if (phase_ == Phase::Finished) return false;
        if (!started_) {
            started_ = true;
            const std::string bad = validateInputs();
            if (!bad.empty()) { stopRun("INVALID_INPUTS", "The macro cannot be analysed: " + bad + "."); return false; }
        }
        if (cancelled_) { stopRun("CANCELLED", "The analysis was cancelled. Windows that were finished are kept."); return false; }
        if (opt_.maxTrials && trials_ >= opt_.maxTrials) { stopRun("TRIAL_BUDGET", "The trial budget (" + std::to_string(opt_.maxTrials) + " trials) ran out. Windows that were finished are kept."); return false; }
        if ((phase_ == Phase::Dead || phase_ == Phase::Search) && planCanary()) return true;
        bool got = false;
        switch (phase_) {
            case Phase::Baseline: got = planBaseline(); break;
            case Phase::Dead: got = planDead(); break;
            case Phase::Search: got = planSearch(); break;
            default: return false;
        }
        if (got) return true;
    }
}

bool Engine::planBaseline() {
    if (!builder_) {
        env_ = sim_.environment();
        store_.header.gameVersion = env_.gameVersion;
        store_.header.loaderVersion = env_.loaderVersion;
        if (!env_.modVersion.empty()) store_.header.modVersion = env_.modVersion;
        store_.header.stepMode = env_.stepMode;
        store_.header.setup = env_.setup;
        store_.header.hashCoverage = env_.hashCoverage;
        store_.header.routeCoverage = env_.routeCoverage;
        store_.header.tps = env_.tps;
        store_.header.randomTriggers = env_.randomTriggers;
        if (env_.levelId) store_.header.levelId = env_.levelId;
        if (env_.levelHash) store_.header.levelHash = env_.levelHash;
        if (!env_.refusal.empty()) {
            baselineFailure_ = BaselineFailure{"BASELINE_REFUSED", -1, env_.refusal, std::nullopt};
            stopRun("BASELINE_REFUSED", env_.refusal);
            return false;
        }
        if (!env_.tpsOk) {
            baselineFailure_ = BaselineFailure{"BASELINE_REFUSED", -1, "The game does not run at 240 ticks per second, so ticks are not what this analysis assumes.", std::nullopt};
            stopRun("BASELINE_REFUSED", baselineFailure_->message);
            return false;
        }
        if (inputs_.empty()) { finishRun(); return false; }
        opt_.search.physics = env_.reportsPhysics;
        if (opt_.repeatsOnlyWithRandom && env_.randomTriggers == 0 && opt_.search.repeats != 0) {   // v0.4.7
            opt_.search.repeats = 0;
            store_.header.options.repeats = 0;
        }
        builder_ = std::make_unique<BaselineBuilder>(inputs_, opt_.baseline, env_);
    }
    pending_.rq = builder_->nextRequest(nextId());
    pending_.role = Role::Baseline;
    pending_.has = true;
    return true;
}

bool Engine::planDead() {
    if (!opt_.pruneDead) { startSearchPhase(); return false; }
    if (!probe_) {
        while (deadIdx_ < clicks_.size() && !inRange(clicks_[deadIdx_].press)) deadIdx_++;
        if (deadIdx_ >= clicks_.size()) { startSearchPhase(); return false; }
        const Click& c = clicks_[deadIdx_];
        const uint32_t pseq = inputs_[c.press].seq;
        const uint32_t rseq = c.release == kNoInput ? pseq : inputs_[c.release].seq;
        const int first = inputs_[c.press].tick;
        const int last = c.release == kNoInput ? first : inputs_[c.release].tick;
        probe_ = std::make_unique<DeadProbe>(*baseline_, withoutSeqs(current_, pseq, rseq), first, last, opt_.search);
    }
    probe_->fillRequest(pending_.rq);
    pending_.rq.id = nextId();
    pending_.role = Role::DeadProbe;
    pending_.has = true;
    return true;
}

void Engine::startSearchPhase() { phase_ = Phase::Search; }

void Engine::prepareSearch() {
    searchPrepared_ = true;
    // The wave rule: which inputs are applied in the wave (the route of the baseline says so). A pair of them moves its partner by what keeps the height (Search.hpp).
    if (opt_.waveRule && opt_.search.model == WindowModel::Linked) {
        if (!env_.reportsMode) {
            store_.notes.push_back("The wave rule was not applied: the game does not report which mode the player is in, so the mode of a click cannot be told. The clicks of a wave moved with the plain linked rule.");
        } else {
            const std::vector<int> modes = modesOfInputs(inputs_, baseline_->route);
            for (size_t i = 0; i < inputs_.size(); i++)
                if (isWaveMode(modes[i])) opt_.search.waveInputs.push_back(inputs_[i].seq);
            opt_.search.waveLocal = opt_.waveLocal;
        }
    }
    // The tap rule: which inputs are applied in a tap mode (the route of the baseline says so). A release among them is not measured; a press among them is measured alone.
    if (opt_.tapRule) {
        if (!env_.reportsMode) {
            store_.notes.push_back("The tap rule was not applied: the game does not report which mode the player is in, so the mode of a click cannot be told. Every click was measured.");
        } else {
            const std::vector<int> modes = modesOfInputs(inputs_, baseline_->route);
            for (size_t i = 0; i < inputs_.size(); i++) {
                if (!isTapMode(modes[i])) continue;
                store_.tapSeqs.push_back(inputs_[i].seq);
                if (inputs_[i].edge == Edge::Press) opt_.search.tapPresses.push_back(inputs_[i].seq);
            }
            std::sort(store_.tapSeqs.begin(), store_.tapSeqs.end());
        }
    }
    for (size_t i = 0; i < inputs_.size(); i++) {
        if (!inRange(i) || opt_.skipSeqs.count(inputs_[i].seq)) continue;
        if (inputs_[i].edge == Edge::Release && store_.isTap(inputs_[i].seq)) continue;      // the release of a tap does nothing: it is not measured
        todo_.push_back(i);
    }
    // earlier results of the same measurement are kept
    if (resume_ && resume_->inputs == inputs_ && resume_->header.baselineDigest == baseline_->digest() && resume_->header.options == store_.header.options) {
        int kept = 0;
        for (const auto& r : resume_->records) {
            if (r.input >= inputs_.size() || !inRange(r.input)) continue;
            if (r.status != Status::Exact && r.status != Status::AtLeast) continue;     // Dead is found again by the dead phase; Unknown / Unstable are measured again
            store_.records.push_back(r);
            resumedInputs_.insert(r.input);
            kept++;
        }
        if (kept) store_.notes.push_back(std::to_string(kept) + " windows were taken over from an earlier run of the same measurement.");
    }
    // dead clicks need no search
    for (size_t i : todo_) {
        if (!deadSeqs_.count(inputs_[i].seq)) continue;
        WindowRecord w;
        const InputEvent& e = inputs_[i];
        w.input = uint32_t(i); w.player = e.player; w.edge = e.edge; w.tick = e.tick; w.seq = e.seq;
        w.progress = baseline_->endTick > 0 ? float(double(e.tick) / double(baseline_->endTick)) : 0.f;
        w.status = Status::Dead;
        // a release shares the verdict of its press
        uint32_t pseq = e.seq;
        if (e.edge == Edge::Release) for (const auto& c : clicks_) if (c.release != kNoInput && inputs_[c.release].seq == e.seq) pseq = inputs_[c.press].seq;
        w.note = deadNote_.count(pseq) ? deadNote_[pseq] : "removing the click changes nothing downstream";
        w.rawBasis = RawBasis::NotApplicable;
        store_.records.push_back(std::move(w));
    }
}

bool Engine::planSearch() {
    if (!searchPrepared_) prepareSearch();
    for (;;) {
        if (!search_) {
            while (searchPos_ < todo_.size() && (deadSeqs_.count(inputs_[todo_[searchPos_]].seq) || resumedInputs_.count(todo_[searchPos_]))) searchPos_++;
            if (searchPos_ >= todo_.size()) {
                if (opt_.canaryEvery > 0 && trialsSinceCanary_ > 0 && !finalCanaryDone_) {
                    // the last windows are only trusted after one more canary
                    finalCanaryDone_ = true;
                    trialsSinceCanary_ = opt_.canaryEvery;
                    if (planCanary()) return true;
                }
                finishRun();
                return false;
            }
            search_ = std::make_unique<InputSearch>(*baseline_, inputs_, todo_[searchPos_], opt_.search);
        }
        auto q = search_->next();
        if (!q) {
            pushRecord(search_->record());
            search_.reset();
            searchPos_++;
            continue;
        }
        pending_.q = *q;
        pending_.inputs = search_->trialInputs(*q);
        search_->fillRequest(pending_.rq, *q, pending_.inputs);
        pending_.rq.id = nextId();
        pending_.role = Role::Search;
        pending_.has = true;
        return true;
    }
}

bool Engine::planCanary() {
    if (opt_.canaryEvery <= 0 || trialsSinceCanary_ < opt_.canaryEvery) return false;
    pending_.inputs = inputs_;
    TrialRequest rq;
    rq.id = nextId();
    rq.inputs = &pending_.inputs;
    rq.toCompletion = true;
    rq.wantTrace = true;
    rq.physFrom = 0;
    rq.physTo = INT_MAX;
    rq.hardLimitTick = opt_.search.hardLimitTick;
    rq.tag = "canary (the unchanged macro again)";
    pending_.rq = rq;
    pending_.role = Role::Canary;
    pending_.has = true;
    return true;
}

void Engine::pushRecord(WindowRecord w) {
    store_.records.push_back(std::move(w));
    unverified_.push_back(store_.records.size() - 1);
}

void Engine::dispatch(TrialReport rep) {
    trialsSinceCanary_ += pending_.role == Role::Canary ? 0 : 1;
    switch (pending_.role) {
        case Role::Baseline: {
            const auto st = builder_->feed(std::move(rep));
            if (st == BaselineBuilder::State::NeedMore) return;
            if (st == BaselineBuilder::State::Failed) {
                baselineFailure_ = builder_->failure();
                stopRun(baselineFailure_->code, baselineFailure_->message);
                return;
            }
            baseline_ = builder_->record();
            auto& h = store_.header;
            h.baselineReplays = baseline_->replays;
            h.baselineEndTick = baseline_->endTick;
            h.baselineDigest = baseline_->digest();
            h.originalCheck = originalKindName(baseline_->original.kind);
            h.originalTicksCompared = baseline_->original.ticksCompared;
            h.levelEndVia = baseline_->endVia;
            // nothing may run for long past the level end: the level ends where it ends, shifted inputs move it by a few ticks at most
            opt_.search.hardLimitTick = baseline_->endTick + 2 * kTps;
            opt_.baseline.hardLimitTick = opt_.search.hardLimitTick;
            clicks_ = listClicks(inputs_);
            phase_ = Phase::Dead;
            trialsSinceCanary_ = 0;
            return;
        }
        case Role::Canary: {
            TrialReport ref;
            ref.end = Termination::LevelEnd;
            ref.endTick = baseline_->endTick;
            ref.hashes = baseline_->hashes;
            ref.samples = baseline_->samples;
            ref.route = baseline_->route;
            if (auto m = firstMismatch(ref, rep)) {
                for (size_t i : unverified_) {
                    auto& w = store_.records[i];
                    w.status = Status::Unstable;
                    w.note = "the game stopped replaying the macro identically after this window was measured (" + describeMismatch(*m) + ")";
                }
                unverified_.clear();
                if (search_) { pushRecord(search_->record("the analysis stopped while this window was being measured")); search_.reset(); }
                stopRun("DESYNC_DURING_ANALYSIS", "The unchanged macro no longer replays identically (" + describeMismatch(*m) + "). Something from the trials leaked into the game; windows measured since the last check are marked unstable.");
                return;
            }
            canaries_++;
            trialsSinceCanary_ = 0;
            unverified_.clear();
            return;
        }
        case Role::DeadProbe: {
            probe_->feed(rep);
            if (!probe_->done()) return;
            if (probe_->dead()) {
                const Click& c = clicks_[deadIdx_];
                const uint32_t pseq = inputs_[c.press].seq;
                deadSeqs_.insert(pseq);
                if (c.release != kNoInput) deadSeqs_.insert(inputs_[c.release].seq);
                deadNote_[pseq] = probe_->note();
                current_ = probe_->inputs();                 // later tests are made without this click
            }
            probe_.reset();
            deadIdx_++;
            return;
        }
        case Role::Search: {
            Outcome o;
            if (pending_.q.remove) search_->feedRemoval(rep);
            else {
                o = judge(search_->context(pending_.q), rep);
                search_->feed(pending_.q, o);
            }
            // a simulator that cannot judge anything is broken, not a hard level
            const bool invalid = !pending_.q.remove && o.verdict == Verdict::Invalid;
            invalidRun_ = invalid ? invalidRun_ + 1 : 0;
            if (invalidRun_ >= 20) {
                pushRecord(search_->record("too many runs in a row could not be judged"));
                search_.reset();
                stopRun("TOO_MANY_INVALID", "Twenty runs in a row could not be judged (" + o.note + "). The analysis stopped.");
            }
            return;
        }
    }
}

void Engine::stopRun(const std::string& code, const std::string& message) {
    if (search_) {
        pushRecord(search_->record(code == "CANCELLED" ? "the analysis was cancelled while this window was being measured" : "the analysis stopped while this window was being measured"));
        search_.reset();
    }
    store_.abortCode = code;
    store_.abortMessage = message;
    store_.complete = false;
    finalizeHeader();
    phase_ = Phase::Finished;
}

void Engine::finishRun() {
    store_.complete = true;
    finalizeHeader();
    phase_ = Phase::Finished;
}

void Engine::finalizeHeader() {
    std::stable_sort(store_.records.begin(), store_.records.end(), [](const WindowRecord& a, const WindowRecord& b) { return a.input < b.input; });
    store_.header.finishedUtc = int64_t(std::time(nullptr));
    store_.header.trials = trials_;
    store_.header.ticksSimulated = ticks_;
    store_.header.canaries = canaries_;
}

Progress Engine::progress() const {
    Progress p;
    p.phase = phase_;
    p.trials = trials_;
    p.ticksSimulated = ticks_;
    switch (phase_) {
        case Phase::Baseline:
            p.done = builder_ ? size_t(builder_->replaysDone()) : 0;
            p.total = size_t(std::max(2, opt_.baseline.replays));
            p.text = "Replaying the unchanged macro (" + std::to_string(std::min(p.done + 1, p.total)) + " of " + std::to_string(p.total) + ")";
            break;
        case Phase::Dead:
            p.done = deadIdx_;
            p.total = clicks_.size();
            p.text = "Looking for dead clicks: " + std::to_string(deadIdx_) + " of " + std::to_string(clicks_.size());
            break;
        case Phase::Search:
            p.done = searchPos_;
            p.total = todo_.size();
            p.currentInput = search_ ? int(search_->index()) : -1;
            p.text = "Measuring windows: " + std::to_string(searchPos_) + " of " + std::to_string(todo_.size());
            if (search_) p.text += " (input " + std::to_string(search_->index() + 1) + ", " + std::to_string(search_->trials()) + " trials)";
            break;
        case Phase::Finished:
            p.done = p.total = todo_.size();
            p.text = store_.complete ? "Finished" : "Stopped";
            break;
    }
    return p;
}

}  // namespace gdfwr::fw
