#include "Engine.hpp"

#include <algorithm>
#include <ctime>

namespace gdfwr::fw {

const char* phaseName(Phase p) {
    switch (p) {
        case Phase::Baseline: return "baseline";
        case Phase::Dead: return "dead clicks";
        case Phase::Search: return "windows";
        case Phase::Grid: return "grid test";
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
    s.waveLocal = s.waveRule && o.waveLocal && !o.desyncRule;           // the half tick is only left over by the wave rule; the desync rule checks it in its own way
    s.desyncRule = o.desyncRule;
    s.desyncRange = o.desyncRule ? std::clamp(o.desyncRange, 1, 12) : 0;
    s.waveSize = s.waveRule;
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
    opt_.search.desync = opt_.desyncRule;
    opt_.search.desyncRange = std::clamp(opt_.desyncRange, 1, 12);
    store_.header = std::move(headerSeed);
    store_.inputs = inputs_;
    store_.header.options = snapshotOf(opt_);
    store_.header.startedUtc = int64_t(std::time(nullptr));
    current_ = inputs_;
}

void Engine::resumeFrom(ResultStore previous) { resume_ = std::move(previous); }
<<<<<<< HEAD
=======
void Engine::keepOutsideRange(ResultStore previous) { carry_ = std::move(previous); }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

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
        if ((phase_ == Phase::Dead || phase_ == Phase::Search || phase_ == Phase::Grid) && planCanary()) return true;
        bool got = false;
        switch (phase_) {
            case Phase::Baseline: got = planBaseline(); break;
            case Phase::Dead: got = planDead(); break;
            case Phase::Search: got = planSearch(); break;
            case Phase::Grid: got = planGrid(); break;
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
<<<<<<< HEAD
        probe_ = std::make_unique<DeadProbe>(*baseline_, withoutSeqs(current_, pseq, rseq), first, last, opt_.search);
    }
    probe_->fillRequest(pending_.rq);
    pending_.rq.fromLevelStart = false;           // the request object is reused: the baseline set it
=======
        pending_.rq = TrialRequest{};
        probe_ = std::make_unique<DeadProbe>(*baseline_, withoutSeqs(current_, pseq, rseq), first, last, opt_.search);
    }
    probe_->fillRequest(pending_.rq);
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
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
            opt_.search.waveLocal = opt_.waveLocal && !opt_.desyncRule;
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
    // The desync rule looks past releases that do nothing, whether or not the tap rule is on
    if (opt_.desyncRule && env_.reportsMode) {
        const std::vector<int> modes = modesOfInputs(inputs_, baseline_->route);
        for (size_t i = 0; i < inputs_.size(); i++)
            if (inputs_[i].edge == Edge::Press && isTapMode(modes[i])) opt_.search.idlePresses.push_back(inputs_[i].seq);
    }
    for (size_t i = 0; i < inputs_.size(); i++) {
        if (!inRange(i) || opt_.skipSeqs.count(inputs_[i].seq)) continue;
        if (inputs_[i].edge == Edge::Release && store_.isTap(inputs_[i].seq)) continue;      // the release of a tap does nothing: it is not measured
        todo_.push_back(i);
    }
    // earlier results of the same measurement are kept
<<<<<<< HEAD
    if (resume_ && sameMeasurement(*resume_)) {
=======
    if (resume_ && resume_->inputs == inputs_ && resume_->header.baselineDigest == baseline_->digest() && resume_->header.options == store_.header.options) {
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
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
<<<<<<< HEAD
    // v0.4.17: what an earlier result of the same measurement says about the inputs this run does not look at
    if (outside_ && sameMeasurement(*outside_))
        for (const auto& r : outside_->records)
            if (r.input < inputs_.size() && !inRange(r.input)) store_.records.push_back(r);
=======
    if (carry_ && carry_->inputs == inputs_ && carry_->header.baselineDigest == baseline_->digest() && carry_->header.options == store_.header.options) {
        int kept = 0;
        for (const auto& r : carry_->records) {
            if (r.input >= inputs_.size() || inRange(r.input)) continue;
            store_.records.push_back(r);
            kept++;
        }
        if (kept) store_.notes.push_back(std::to_string(kept) + " windows outside the measured section were kept from the earlier result.");
    }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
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

<<<<<<< HEAD
bool Engine::sameMeasurement(const ResultStore& other) const {
    return other.inputs == inputs_ && other.header.baselineDigest == baseline_->digest() && other.header.options == store_.header.options;
}

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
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
                if (gridRequested()) { startGridPhase(); return false; }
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
<<<<<<< HEAD
        search_->fillRequest(pending_.rq, *q, pending_.inputs);
        pending_.rq.fromLevelStart = false;       // the request object is reused: the baseline set it
=======
        pending_.rq = TrialRequest{};
        search_->fillRequest(pending_.rq, *q, pending_.inputs);
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        pending_.rq.id = nextId();
        pending_.role = Role::Search;
        pending_.has = true;
        return true;
    }
}

// ---- the grid test (v0.4.15) -----------------------------------------------------------------------------------------------------------------
void Engine::startGridPhase() {
    phase_ = Phase::Grid;
    invalidRun_ = 0;
    GridResult& g = store_.grid;
    g = {};
    g.range = std::clamp(opt_.gridRange, 1, kGridMaxRange);
    if (!opt_.gridError.empty()) { g.note = opt_.gridError; return; }
    std::set<uint32_t> chosen;
    for (int tick : opt_.gridTicks) {
        bool found = false;
        for (size_t i = 0; i < inputs_.size(); i++)
            if (inputs_[i].tick == tick && !opt_.skipSeqs.count(inputs_[i].seq)) { chosen.insert(uint32_t(i)); found = true; }
        if (!found) { g.note = "the macro has no click at tick " + std::to_string(tick); return; }
    }
    if (chosen.size() > size_t(kGridMaxInputs)) { g.note = "at most " + std::to_string(kGridMaxInputs) + " clicks can be tested together, " + std::to_string(chosen.size()) + " were given"; return; }
    g.inputs.assign(chosen.begin(), chosen.end());
    gridVerified_ = 0;
}

bool Engine::planGrid() {
    GridResult& g = store_.grid;
    while (g.note.empty() && g.rows.size() < g.planned()) {
        const std::vector<int> off = gridOffsets(g.rows.size(), g.inputs.size(), g.range);
        std::vector<InputEvent> list = inputs_;
        int first = INT_MAX, last = 0;
        bool fits = true;
        for (size_t k = 0; k < g.inputs.size(); k++) {
            if (!off[k]) continue;
            InputEvent& e = list[g.inputs[k]];
            first = std::min({first, e.tick, e.tick + off[k]});
            e.tick += off[k];
            last = std::max({last, e.tick, e.tick - off[k]});
            if (e.tick < 0 || e.tick > baseline_->endTick) fits = false;
        }
        // the clicks of one player keep their order (a press and its release on one tick only where the macro already has that)
        int prev[2] = {-1, -1};
        for (size_t i = 0; fits && i < list.size(); i++) {
            const int p = list[i].player;
            if (prev[p] >= 0 && list[i].tick - list[size_t(prev[p])].tick < std::min(1, inputs_[i].tick - inputs_[size_t(prev[p])].tick)) fits = false;
            prev[p] = int(i);
        }
        if (!fits) {
            GridRun skipped;
            skipped.skipped = true;
            g.rows.push_back(skipped);
            continue;
        }
        std::stable_sort(list.begin(), list.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
        pending_.inputs = std::move(list);
        gridLastChanged_ = last;
        TrialRequest rq;
        rq.id = nextId();
        rq.inputs = &pending_.inputs;
        rq.toCompletion = true;
        rq.hardLimitTick = opt_.search.hardLimitTick;
        if (first != INT_MAX && !baseline_->route.empty() && inputs_ == baseline_->inputs) {
            rq.prefixSafeUntilTick = std::min(first, baseline_->endTick);
            rq.prefixRoute = rq.prefixSafeUntilTick > 0 ? &baseline_->route : nullptr;
        }
        rq.tag = "grid test, combination " + std::to_string(g.rows.size() + 1);
        pending_.rq = rq;
        pending_.role = Role::Grid;
        pending_.has = true;
        return true;
    }
    // the last rows are only trusted after one more canary
    if (opt_.canaryEvery > 0 && trialsSinceCanary_ > 0 && !finalGridCanaryDone_) {
        finalGridCanaryDone_ = true;
        trialsSinceCanary_ = opt_.canaryEvery;
        if (planCanary()) return true;
    }
    g.complete = g.note.empty();
    finishRun();
    return false;
}

// The windows are finished and checked: whatever stops the grid does not take them with it.
void Engine::stopGrid(const std::string& why) {
    GridResult& g = store_.grid;
    g.note = why + " (" + std::to_string(g.rows.size()) + " of " + std::to_string(g.planned()) + " combinations done)";
    g.complete = false;
    pending_.has = false;
    finishRun();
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
<<<<<<< HEAD
            if (opt_.baselineOnly) { finishRun(); return; }
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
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
                if (phase_ == Phase::Grid) {
                    store_.grid.rows.resize(gridVerified_);   // the rows since the last good check cannot be trusted
                    stopGrid("the game stopped replaying the macro identically during the grid test; the combinations since the last check were thrown away");
                    return;
                }
                stopRun("DESYNC_DURING_ANALYSIS", "The unchanged macro no longer replays identically (" + describeMismatch(*m) + "). Something from the trials leaked into the game; windows measured since the last check are marked unstable.");
                return;
            }
            canaries_++;
            trialsSinceCanary_ = 0;
            unverified_.clear();
            gridVerified_ = store_.grid.rows.size();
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
        case Role::Grid: {
            JudgeContext cx;
            cx.base = &*baseline_;
            cx.lastChangedTick = gridLastChanged_;
            const Outcome o = judge(cx, rep);
            GridRun row;
            row.verdict = o.verdict;
            if (o.verdict == Verdict::Death) row.deathTick = o.deathTick;
            store_.grid.rows.push_back(row);
            invalidRun_ = o.verdict == Verdict::Invalid ? invalidRun_ + 1 : 0;
            if (invalidRun_ >= 20) stopGrid("twenty runs in a row could not be judged");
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
    if (phase_ == Phase::Grid) {
        stopGrid(code == "CANCELLED" ? std::string("the grid test was cancelled") : "the trial budget ran out during the grid test");
        return;
    }
    if (gridRequested() && !store_.grid.asked()) store_.grid.note = "the analysis stopped before the grid test";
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
    // the desync ticks in words, so that they are seen without opening an export
    int ticks = 0, windows = 0;
    std::string list;
    for (const auto& w : store_.records) {
        const int n = w.desyncTicks();
        if (!n) continue;
        ticks += n;
        if (++windows <= 8) list += (list.empty() ? "" : ", ") + std::string("tick ") + std::to_string(w.tick) + ": " + std::to_string(n) + " of " + std::to_string(w.headlineTicks());
    }
    if (ticks)
        store_.notes.push_back("Desync: " + std::to_string(ticks) + " counted tick(s) in " + std::to_string(windows) + " window(s) survive their own click and the next one, but the recording does not hold after them (" +
                               list + (windows > 8 ? ", ..." : "") + ").");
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
<<<<<<< HEAD
            p.text = "Replaying the " + opt_.baseline.subject + " (" + std::to_string(std::min(p.done + 1, p.total)) + " of " + std::to_string(p.total) + ")";
=======
            p.text = "Replaying the unchanged macro (" + std::to_string(std::min(p.done + 1, p.total)) + " of " + std::to_string(p.total) + ")";
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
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
        case Phase::Grid:
            p.done = store_.grid.rows.size();
            p.total = size_t(store_.grid.planned());
            p.text = "Grid test: " + std::to_string(p.done) + " of " + std::to_string(p.total) + " combinations";
            break;
        case Phase::Finished:
            p.done = p.total = todo_.size();
            p.text = store_.complete ? "Finished" : "Stopped";
            break;
    }
    return p;
}

std::vector<int> parseTickList(const std::string& text, std::string& error) {
    std::vector<int> out;
    long long cur = -1;
    for (size_t i = 0; i <= text.size(); i++) {
        const char c = i < text.size() ? text[i] : ' ';
        if (c >= '0' && c <= '9') {
            cur = (cur < 0 ? 0 : cur * 10) + (c - '0');
            if (cur > 100000000) { error = "the list of grid ticks holds a number that is too large"; return {}; }
        } else if (c == ',' || c == ';' || c == ' ' || c == '\t') {
            if (cur >= 0) out.push_back(int(cur));
            cur = -1;
        } else {
            error = "the list of grid ticks can only hold tick numbers, commas and spaces";
            return {};
        }
    }
    return out;
}

std::vector<std::string> gridSummaryLines(const ResultStore& r, size_t maxPasses) {
    const GridResult& g = r.grid;
    if (!g.asked()) return {};
    if (g.inputs.empty()) return {"Grid test not run: " + g.note + "."};
    std::string ticks;
    for (uint32_t i : g.inputs) ticks += (ticks.empty() ? "" : ", ") + std::to_string(r.inputs[i].tick);
    size_t passed = 0, failed = 0, skipped = 0, unknown = 0;
    std::vector<std::string> passes;
    for (size_t k = 0; k < g.rows.size(); k++) {
        const GridRun& row = g.rows[k];
        if (row.skipped) { skipped++; continue; }
        if (row.verdict == Verdict::Invalid) { unknown++; continue; }
        if (row.verdict != Verdict::Pass) { failed++; continue; }
        passed++;
        if (passes.size() >= maxPasses) continue;
        const std::vector<int> off = gridOffsets(k, g.inputs.size(), g.range);
        std::string line = "passes: ";
        for (size_t j = 0; j < g.inputs.size(); j++) line += (j ? " / " : "") + std::to_string(r.inputs[g.inputs[j]].tick + off[j]);
        passes.push_back(line);
    }
    std::vector<std::string> out;
    out.push_back("Grid test of the clicks at ticks " + ticks + " (each up to " + std::to_string(g.range) + " ticks either way): " + std::to_string(passed) + " combinations pass, " +
                  std::to_string(failed) + " fail, " + std::to_string(skipped) + " were not run (clicks would cross)" + (unknown ? ", " + std::to_string(unknown) + " could not be judged" : std::string()) + ".");
    if (!g.complete) out.push_back("The grid test is NOT complete: " + g.note + ".");
    out.insert(out.end(), passes.begin(), passes.end());
    if (passed > passes.size()) out.push_back("(" + std::to_string(passed - passes.size()) + " more are in the _grid.csv file)");
    return out;
}

}  // namespace gdfwr::fw
