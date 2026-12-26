#include "FwJob.hpp"
#include "Overlay.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>

#include "core/FileIO.hpp"   // writeResultFiles

using namespace geode::prelude;

namespace gdfwr::game {
namespace {
double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
}  // namespace

FwSettings readFwSettings() {
    auto* m = Mod::get();
    auto clampInt = [](int64_t v, int64_t lo, int64_t hi) { return int(std::clamp(v, lo, hi)); };
    FwSettings s;
    auto& o = s.engine;
    o.search.scanRange = clampInt(m->getSettingValue<int64_t>("fw-scan-range"), 4, 30);
    o.search.extendMax = std::max(o.search.scanRange, clampInt(m->getSettingValue<int64_t>("fw-extend-max"), 12, 120));
    o.search.screenHorizon = clampInt(m->getSettingValue<int64_t>("fw-screen-ticks"), 120, 2400);
    o.search.rejoinTicks = clampInt(m->getSettingValue<int64_t>("fw-rejoin-ticks"), 8, 240);
    // repeats: "auto" = once, but only in a level with random triggers (the engine decides after the level is known); "never" = none
    {
        auto const rp = m->getSettingValue<std::string>("fw-repeats");
        o.search.repeats = rp == "never" ? 0 : 1;
        o.repeatsOnlyWithRandom = rp == "auto";
    }
    s.minSliceMs = double(clampInt(m->getSettingValue<int64_t>("fw-min-slice-ms"), 4, 40));
    s.hideWorld = m->getSettingValue<bool>("fw-hide-world");
    // which clicks move together (see analysis/Search.hpp): linked unless the user asked for the strict rule of 0.4.0
    o.search.model = m->getSettingValue<std::string>("fw-window-model") == "strict" ? gdfwr::fw::WindowModel::Strict : gdfwr::fw::WindowModel::Linked;
    o.tapRule = m->getSettingValue<bool>("fw-tap-rule");   // cube, ufo, ball, spider, swing: only presses are measured, each moving alone
    o.waveRule = m->getSettingValue<bool>("fw-wave-rule"); // wave: the partner click moves by what keeps the height of the wave (analysis/Search.hpp)
    o.waveLocal = m->getSettingValue<bool>("fw-wave-local"); // wave: the half tick that no whole tick pays back is judged until the next click (analysis/Search.hpp)
    o.desyncRule = m->getSettingValue<bool>("fw-desync-rule");   // every mode: count a tick whose click survives although the later recorded ticks do not (analysis/Search.hpp)
    o.desyncRange = clampInt(m->getSettingValue<int64_t>("fw-desync-range"), 1, 12);
    auto h = m->getSettingValue<std::string>("fw-horizon");
    o.search.horizon = h == "screen" ? gdfwr::fw::HorizonPolicy::Screen : h == "thorough" ? gdfwr::fw::HorizonPolicy::Thorough : gdfwr::fw::HorizonPolicy::ConfirmEdges;
    // v0.4.15: the grid test (analysis/Engine.hpp): every combination of a few chosen clicks, after the windows
    o.gridTicks = gdfwr::fw::parseTickList(m->getSettingValue<std::string>("fw-grid-ticks"), o.gridError);
    o.gridRange = clampInt(m->getSettingValue<int64_t>("fw-grid-range"), 1, gdfwr::fw::kGridMaxRange);
    o.canaryEvery = clampInt(m->getSettingValue<int64_t>("fw-canary-every"), 0, 500);
    o.pruneDead = m->getSettingValue<bool>("fw-prune-dead");
    o.maxTrials = uint64_t(std::max<int64_t>(0, m->getSettingValue<int64_t>("fw-max-trials")));
    o.baseline.replays = clampInt(m->getSettingValue<int64_t>("fw-baseline-replays"), 2, 5);
    s.realPlaybackRequired = m->getSettingValue<std::string>("fw-proof") != "self-consistent";
    s.tracePlayback = m->getSettingValue<bool>("trace-playback");
    s.acceptTransient = m->getSettingValue<bool>("fw-accept-transient");
    s.frameShape = m->getSettingValue<std::string>("silent-frame-shape");   // v0.4.9: auto | always | off
    if (s.frameShape != "always" && s.frameShape != "off") s.frameShape = "auto";
    o.baseline.requireRealPlayback = s.realPlaybackRequired;
    return s;
}

// v0.4.17 [BINDING] PlayLayer::m_checkpointArray, CheckpointObject::m_gameState / m_player1Checkpoint->m_position
PracticeStart readPracticeStart(PlayLayer* pl) {
    PracticeStart p;
    p.wanted = Mod::get()->getSettingValue<bool>("use-practice-mode");
    if (!p.wanted || !pl) return p;
    if (!pl->m_isPracticeMode) { p.why = "Practice Mode is off"; return p; }   // no checkpoint of the person's: every click is measured
    auto* list = pl->m_checkpointArray;
    if (!list || list->count() == 0) { p.why = "no checkpoint is placed"; return p; }
    auto* cp = static_cast<CheckpointObject*>(list->lastObject());
    p.tick = int(std::llround(cp->m_gameState.m_levelTime * double(gdfwr::kTps)));
    if (cp->m_player1Checkpoint) p.x = cp->m_player1Checkpoint->m_position.x;
    if (p.tick < gdfwr::fw::kPracticeMinTick) { p.why = "the latest checkpoint is in the first second of the level"; return p; }
    p.active = true;
    return p;
}

void CheckpointShelf::take(PlayLayer* pl) {
    if (m_theirs || !pl || !pl->m_checkpointArray) return;
    auto* own = cocos2d::CCArray::create();
    own->retain();
    m_pl = pl;
    m_theirs = pl->m_checkpointArray;   // the layer's reference to it is now ours
    pl->m_checkpointArray = own;
}
void CheckpointShelf::putBack() {
    if (!m_theirs) return;
    if (PlayLayer::get() == m_pl) {
        m_pl->m_checkpointArray->release();
        m_pl->m_checkpointArray = m_theirs;
    } else {
        m_theirs->release();   // the level is gone, and it released the list that stood in for this one
    }
    m_theirs = nullptr;
}

FwAnalysisJob::FwAnalysisJob(PlayLayer* pl, gdfwr::GdfwrFile file, FwSettings settings) : m_pl(pl), m_file(std::move(file)), m_set(std::move(settings)) {
    m_practice = readPracticeStart(pl);               // v0.4.17: before anything touches the checkpoints
    // Use Practice Mode: the silent replay runs in Practice Mode whatever "silent-practice-off" says (without it the game has no checkpoints to load)
<<<<<<< HEAD
    if (m_practice.wanted) m_shelf.take(pl);
    // Verify (v0.5.0) is the baseline gate only, and that runs from 0%: it sets the person's checkpoints aside as above but does not use Practice Mode
    if (m_set.engine.baselineOnly) m_practice = {};
    else if (m_practice.wanted) State::get().practiceForced = true;
=======
    if (m_practice.wanted) { m_shelf.take(pl); State::get().practiceForced = true; }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    m_lock = std::make_unique<GameLock>(pl);          // also closes the pause menu: a paused game does not run
    if (m_set.hideWorld) hideWorld();
    m_sim = std::make_unique<RealEngineSimulator>(pl);
    m_actions = gdfwr::makeActions(gdfwr::finalRunEvents(m_file.macro));
    m_macroHash = gdfwr::computeMacroHash(m_file.macro);
    auto inputs = gdfwr::inputsFromActions(m_actions);
    m_inputs = inputs;

    gdfwr::fw::EngineOptions opt = m_set.engine;
    // a macro that ends while holding has a synthetic last release: it is replayed (the real playback applies it too) but it is not a window to measure
    for (int p = 0; p < 2; p++) {
        int last = -1;
        for (size_t i = 0; i < m_actions.size(); i++) if ((m_actions[i].player & 1) == p) last = int(i);
        if (last >= 0 && !m_actions[size_t(last)].press && m_actions[size_t(last)].synthetic) opt.skipSeqs.insert(m_actions[size_t(last)].seq);
    }
    // v0.4.17 (Use Practice Mode): with a checkpoint of the person's only the clicks from there on are measured
    if (m_practice.active) {
        size_t first = gdfwr::fw::firstInputAtOrAfter(inputs, m_practice.tick);
        while (first < inputs.size() && opt.skipSeqs.count(inputs[first].seq)) first++;
        if (first >= inputs.size()) {
            m_practice.active = false;
            m_practice.why = "the macro has no click after the checkpoint";
        } else {
            opt.firstInput = int(first);
        }
    }
    // ... and in every case the trials may start from automatic checkpoints shortly before the clicks (analysis/PracticeStart.hpp)
    if (m_practice.wanted) m_captureTicks = gdfwr::fw::practiceSnapshotTicks(inputs, size_t(opt.firstInput), opt.search.scanRange + 2);
    // what is known about the original run: the tick at which the recorded run completed the level (a bound), and - the strongest evidence - the real playback
    if (m_file.header.origin == gdfwr::Origin::Recorded && m_file.level.endTick > 0) opt.baseline.recordedEndTick = m_file.level.endTick;
    // A replay that never reaches the end of the level must not run for ever: the recorded run completed at recordedEndTick (the replay ends no later, plus a
    // second of slack); an import without that is given three minutes after its last input.
    {
        const long long lastInput = inputs.empty() ? 0 : inputs.back().tick;
        const long long limit = opt.baseline.recordedEndTick > 0 ? (long long)opt.baseline.recordedEndTick + 240 : lastInput + 240LL * 180;
        opt.baseline.hardLimitTick = int(std::min<long long>(limit, INT_MAX / 2));
    }
    const int64_t levelId = m_file.level.levelId;
    const uint64_t macroHash = m_macroHash;
    const bool trace = m_set.tracePlayback;
    const bool acceptTransient = m_set.acceptTransient;
    opt.baseline.original = [trace, macroHash, levelId, acceptTransient](gdfwr::fw::BaselineRecord const& b) {
        if (!trace) return gdfwr::fw::OriginalCheck{};
        return gdfwr::compareWithRealPlayback(b, &State::get().trace, macroHash, levelId, acceptTransient);
    };

    gdfwr::fw::ResultHeader h;
    h.modVersion = GDFWR_VERSION;
    h.levelName = m_file.level.name;
    h.levelId = m_file.level.levelId;
    h.levelHash = m_file.level.dataHash;
    h.macroHash = m_file.macro.macroHash;
    m_opt = std::move(opt);
    m_header = std::move(h);
<<<<<<< HEAD
    m_verifyStop = m_opt.baseline.stopTick;
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    planFrames();   // v0.4.9
    m_engine = makeEngine();
}

std::unique_ptr<gdfwr::fw::Engine> FwAnalysisJob::makeEngine() {
    m_engine.reset();   // it may refer to the simulator that is replaced below
    gdfwr::fw::ISimulator* sim = m_sim.get();
    m_tier.reset();
    if (m_practice.wanted && !m_practiceDropped) {
        m_tier = std::make_unique<gdfwr::fw::CheckpointSimulator>(*m_sim, m_captureTicks);
        sim = m_tier.get();
    }
    auto e = std::make_unique<gdfwr::fw::Engine>(*sim, m_inputs, m_opt, m_header);
    if (m_practice.active && m_file.fw) e->keepOutsideRange(*m_file.fw);   // the windows before the checkpoint stay, where they are of the same measurement
    // v0.4.8 (save point): an earlier run of this macro that was stopped (Save point, Cancel, a budget) is where this one starts. The engine takes over the windows it finished
    // when the measurement is the same (same inputs, same baseline, same options) and measures everything else again; a complete result is never continued, it is replaced.
<<<<<<< HEAD
    if (!m_opt.baselineOnly && m_file.fw && !m_file.fw->complete) {
=======
    if (m_file.fw && !m_file.fw->complete) {
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        m_resumedWindows = 0;
        for (auto const& r : m_file.fw->records)
            if (r.status == gdfwr::fw::Status::Exact || r.status == gdfwr::fw::Status::AtLeast) m_resumedWindows++;
        if (m_resumedWindows > 0) e->resumeFrom(*m_file.fw);
    }
    return e;
}

// v0.4.9. The real playback ran its ticks in display frames (Wave challenge 11: 4 per frame); the silent replay used to take one update() call per tick. The game keeps part of its
// bookkeeping per update() call, so a wave portal took effect 3 ticks later in the real run and the baseline gate refused. The shape of the groups is read from the real
// playback's trace; whether a silent replay in those groups equals the real playback is still decided by the gate, nothing is adjusted to make it agree.
void FwAnalysisJob::planFrames() {
    auto& S = State::get();
    S.frameShape.clear();
    S.frameDefault = 1;
    S.frameMode = false;
    if (m_set.frameShape == "off" || !m_set.tracePlayback) return;
    if (!gdfwr::realPlaybackProblem(&S.trace, m_macroHash, m_file.level.levelId).empty()) return;   // no usable real playback of THIS macro: nothing to copy
<<<<<<< HEAD
    // a real death is handled by the probe, not by this (v0.5.0: a Verify compares only up to its stop tick, so a death behind it does not matter)
    if (S.trace.end == gdfwr::TraceEnd::Died && !(m_opt.baselineOnly && gdfwr::realDeathTick(S.trace) > m_opt.baseline.stopTick)) return;
=======
    if (S.trace.end == gdfwr::TraceEnd::Died) return;                                              // a real death is handled by the probe, not by this
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    S.frameShape = gdfwr::frameShapeOf(S.trace);
    S.frameDefault = gdfwr::frameShapeDefault(S.frameShape);
    m_sim->useFrameShape(m_set.frameShape == "always", true);
}

// v0.4.10: which refusals of the baseline mean "the silent replay left the path of the real playback". 0.4.9 only knew the first one; the report that came back (Wave challenge 11,
// log line "analysis refused: BASELINE_DIED - The unchanged macro dies at tick 781 in the silent replay") was the second one: the same early mode change, after which the silent replay
// hit an object that the real playback (which finished the level) passed, so the retry never ran. planFrames() has already made sure that a real playback of THIS macro exists and did
// NOT die, so a death in the silent replay is a difference from it, exactly as a mismatch is. (BASELINE_NO_END is how a simulator would say that the replay did not reach the end;
// this game adapter reports such a replay as BASELINE_INVALID instead, so for it that case is NOT retried: only the first two codes happen here.)
static bool leftThePathOfTheRealPlayback(std::string const& code) {
    return code == "BASELINE_ORIGINAL_MISMATCH" || code == "BASELINE_DIED" || code == "BASELINE_NO_END";
}

bool FwAnalysisJob::retryWithoutPractice() {
    auto& S = State::get();
    if (!S.practiceForced || m_cancelled || !m_engine || !m_engine->baselineFailure()) return false;
    if (S.practiceWas && !S.cfg.practiceOff) return false;   // it would be in Practice Mode without the option as well: nothing to change
    log::info("GDFWR: the baseline did not pass with Practice Mode on ({}). Trying again without it and without checkpoints.", m_engine->baselineFailure()->code);
    S.practiceForced = false;
    m_practiceDropped = true;
    applySilentPractice(m_pl);
    m_engine.reset();                 // they refer to the simulator, which is made new: its start-up check ran in Practice Mode
    m_tier.reset();
    m_sim = std::make_unique<RealEngineSimulator>(m_pl);
    m_framesTried = false;
    planFrames();
    m_engine = makeEngine();
    return true;
}

bool FwAnalysisJob::retryWithFrames() {
    if (m_framesTried || m_cancelled || !m_engine || m_set.frameShape == "off") return false;
    auto const* f = m_engine->baselineFailure();
    if (!f || !leftThePathOfTheRealPlayback(f->code)) return false;
    if (m_sim->framed() || !m_sim->canFrame()) return false;   // already in display frames, or no shape to copy / not stepped with update()
    m_framesTried = true;
    m_singleStepFailure = f->message;
    m_singleStepCode = f->code;
    m_firstRun = m_sim->lastFullRun();   // the single-step run: its comparison with the real playback is written too (the frames' run replaces it in the simulator)
    m_haveFirstRun = !m_firstRun.samples.empty();
    log::info("GDFWR: the silent replay (one update() call per tick) does not follow the real playback ({}: {}). Trying again in the display frames of the real playback ({} ticks per update() call).",
              f->code, f->message, State::get().frameDefault);
    m_sim->useFrameShape(true, true);
    m_engine = makeEngine();
    return true;
}

// v0.4.7. The analysis is stepped by hand; drawing the level behind the progress window every frame only costs time. The objects layer is switched off while the job runs.
// Visibility is not read by the physics step (the simulation never looks at it), and the layer is switched on again before the level is shown to the person.
void FwAnalysisJob::hideWorld() {
    if (m_hiddenLayer || !m_pl || !m_pl->m_objectLayer || !m_pl->m_objectLayer->isVisible()) return;   // already hidden, or hidden by someone else: not ours to undo
    m_hiddenLayer = m_pl->m_objectLayer;
    m_hiddenLayer->retain();
    m_hiddenLayer->setVisible(false);
}
void FwAnalysisJob::showWorld() {
    if (!m_hiddenLayer) return;
    m_hiddenLayer->setVisible(true);
    m_hiddenLayer->release();
    m_hiddenLayer = nullptr;
}
FwAnalysisJob::~FwAnalysisJob() {
    releaseGameActions();
    showWorld();
}

bool FwAnalysisJob::pump(double budgetMs) {
    if (m_finished) return true;
    releaseGameActions();   // v0.4.13: they were held while real frames went by
    // v0.4.7: at least `minSliceMs` of the frame, however little the caller offers (the old floor was 1 ms; the progress window asks for 8 to 40 ms)
    const double until = nowMs() + std::max(m_set.minSliceMs, budgetMs);
    m_sim->setSliceDeadline(until);                   // a run that has used up this frame answers `pending` and goes on in the next one
    for (;;) {
        if (!m_engine->step()) {
            if (retryWithoutPractice()) { m_sim->setSliceDeadline(until); if (nowMs() >= until) break; continue; }   // the new simulator has no time limit of its own yet
<<<<<<< HEAD
            if (retryUnsettled() || retryWithFrames()) { if (nowMs() >= until) break; continue; }   // v0.4.9
=======
            if (retryWithFrames()) { if (nowMs() >= until) break; continue; }   // v0.4.9
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
            finalize();
            return true;
        }
        if (nowMs() >= until) break;
    }
    holdGameActions(m_pl);   // v0.4.13: the frame goes back to the game; its actions must not move until the next slice
    return false;
}

<<<<<<< HEAD
// v0.5.0. The settling rule of the real-playback check (core/Original.hpp) wants to see the two runs equal again for a while after a difference. A Verify that
// stops at the next click may not have that many ticks left; it then runs that much further, ONCE, under the same rule. Analyze, which runs to the end, has them.
bool FwAnalysisJob::retryUnsettled() {
    if (!m_opt.baselineOnly || m_extended || m_cancelled || !m_engine || m_opt.baseline.stopTick == INT_MAX) return false;
    auto const* f = m_engine->baselineFailure();
    if (!f || !f->unsettled) return false;
    m_extended = true;
    m_opt.baseline.stopTick += gdfwr::kTransientReconverge + gdfwr::kTransientMaxSpan;
    m_engine = makeEngine();
    return true;
}

void FwAnalysisJob::finishVerify() {
    const bool usable = m_set.tracePlayback && gdfwr::realPlaybackProblem(&State::get().trace, m_macroHash, m_file.level.levelId).empty();
    m_verify = gdfwr::verifyReport(m_engine->baseline(), m_engine->baselineFailure(), m_engine->result().abortMessage, usable ? &State::get().trace : nullptr, m_verifyStop);
    log::info("GDFWR-VERIFY {} {}", m_verify.title, m_verify.text);
}

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
void FwAnalysisJob::cancel() {
    m_cancelled = true;
    if (m_engine) m_engine->cancel();
}

void FwAnalysisJob::savePoint() {
    m_savePoint = true;
    this->cancel();
}

int FwAnalysisJob::windowsMeasured() const { return measuredInRange(); }

int FwAnalysisJob::measuredInRange() const {
    int n = 0;
    if (m_engine)
        for (auto const& r : m_engine->result().records)
            if (int(r.input) >= m_opt.firstInput && (r.status == gdfwr::fw::Status::Exact || r.status == gdfwr::fw::Status::AtLeast)) n++;
    return n;
}

std::string FwAnalysisJob::practiceNotice() const {
    if (!m_practice.wanted) return {};
    if (!m_practice.active) return "Use Practice Mode: placing checkpoints automatically, so trials start shortly before each click.";
    return "Use Practice Mode: measuring the clicks from your checkpoint (tick " + std::to_string(m_practice.tick) + ") on.";
}

std::vector<std::string> FwAnalysisJob::practiceLines(int endTick) const {
    std::vector<std::string> out;
    if (!m_practice.wanted) return out;
    if (m_practice.active) {
        char b[240];
        std::snprintf(b, sizeof b, "Practice start: your checkpoint is at tick %d (%.1f%% of the run). Clicks before it were not measured by this run.", m_practice.tick,
                      endTick > 0 ? 100.0 * double(m_practice.tick) / double(endTick) : 0.0);
        out.push_back(b);
    }
    if (m_practiceDropped) {
        out.push_back("Use Practice Mode: the baseline did not pass with Practice Mode on, so every trial started at 0%.");
        return out;
    }
    if (!m_tier) return out;
    if (m_tier->everUsed())
        out.push_back("Automatic checkpoints: " + std::to_string(m_tier->snapshotsMade()) + " placed, " + std::to_string(m_tier->snapshotsPassed()) +
                      " passed the tick-for-tick check, " + std::to_string(m_tier->snapshotsFailed()) + " failed it. " +
                      std::to_string(m_tier->runsFromCheckpoint()) + " runs started from a checkpoint instead of 0%.");
    const std::string why = !m_tier->whyOff().empty() ? m_tier->whyOff() : m_tier->firstFailure();
    if (!m_tier->everUsed())
        out.push_back("Use Practice Mode: every trial still started at 0% (" + (why.empty() ? std::string("no click is late enough to start from a checkpoint") : why) + ").");
    else if (!m_tier->whyOff().empty())
        out.push_back("Trials went back to starting at 0% partway: " + why + ".");
    if (m_tier->suspect())
        out.push_back("WARNING: runs from a checkpoint had already been used when that difference was found. Analyze again with Use Practice Mode off to confirm the windows.");
    return out;
}

float FwAnalysisJob::progress() const {
    auto p = m_engine->progress();
    const float frac = p.total ? std::min(1.f, float(p.done) / float(p.total)) : 0.f;
    switch (p.phase) {
<<<<<<< HEAD
        case gdfwr::fw::Phase::Baseline: return (m_opt.baselineOnly ? 1.f : 0.05f) * frac;
=======
        case gdfwr::fw::Phase::Baseline: return 0.05f * frac;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        case gdfwr::fw::Phase::Dead: return 0.05f + 0.10f * frac;
        case gdfwr::fw::Phase::Search: return 0.15f + (m_opt.gridTicks.empty() ? 0.85f : 0.35f) * frac;   // v0.4.15: with a grid test the second half of the bar is the grid's
        case gdfwr::fw::Phase::Grid: return 0.5f + 0.5f * frac;
        case gdfwr::fw::Phase::Finished: return 1.f;
    }
    return 0.f;
}

std::string FwAnalysisJob::statusText() const {
    auto p = m_engine->progress();
    char b[200];
    std::snprintf(b, sizeof b, "\n%llu runs of the game, %.1f million ticks simulated", (unsigned long long)p.trials, double(p.ticksSimulated) / 1e6);
    std::string t = p.text + b;
    if (m_tier && m_tier->active() && m_tier->lastStartTick() >= 0) t += "\nlast run started from the checkpoint at tick " + std::to_string(m_tier->lastStartTick());
    if (p.phase == gdfwr::fw::Phase::Search) {
        auto const& r = m_engine->result();
        std::snprintf(b, sizeof b, "\nexact %d   at least %d   dead %d   unknown %d   unstable %d", r.count(gdfwr::fw::Status::Exact), r.count(gdfwr::fw::Status::AtLeast),
                      r.count(gdfwr::fw::Status::Dead), r.count(gdfwr::fw::Status::Unknown), r.count(gdfwr::fw::Status::Unstable));
        t += b;
    }
    return t;
}

// v0.4.4. The silent replay of this macro in several set-ups next to what the REAL game did with it (the last Replay). Reads the game, writes a text file, and - only
// when a set-up made the silent replay die exactly where a real playback died - remembers that set-up for this level (it is shown in the result's set-up text, and
// the setting "silent-use-adopted" turns it off). Runs while the game is still ours (the lock), after every measurement of this analysis is finished.
void FwAnalysisJob::runProbeStep() {
    if (m_cancelled || !Mod::get()->getSettingValue<bool>("probe-enabled")) return;
    if (!m_sim || !m_sim->probe().moved || m_sim->probe().died || m_inputs.empty()) return;   // the silent game did not even run: there is nothing to compare
    if (State::get().practiceForced) { State::get().practiceForced = false; applySilentPractice(m_pl); }   // the probe's set-ups choose Practice Mode themselves
    m_sim->setSliceDeadline(0.0);
    auto& S = State::get();
    // v0.4.10: the baseline was refused because the silent replay left the path of a real playback that finished the level: the probe then compares the macro with that playback in
    // every set-up, tick by tick, and the next recording of a playback is taken around the tick at which the last silent run first differed (State::probe.autoFocus).
    bool compareTrace = false;
    if (auto const* f = m_engine ? m_engine->baselineFailure() : nullptr) {
        compareTrace = m_set.tracePlayback && leftThePathOfTheRealPlayback(f->code);
        if (compareTrace) {
            auto const& run = m_sim->lastFullRun();
            int at = -1;
            if (!run.samples.empty()) {
                auto const realSeries = gdfwr::tickSeries(S.trace);
                auto const cmp = gdfwr::compareSamples(run.samples, realSeries);
                if (cmp.ok) {
                    at = cmp.firstOver;
                    // v0.4.12: the EARLIEST visible difference (rotation, hit box, vehicle as well as position and speed) is where the cause is, not where the gate's values first differ
                    const int vis = gdfwr::earliestVisibleDifference(cmp, gdfwr::compareDiagnostics(run.samples, realSeries));
                    if (vis >= 0 && (at < 0 || vis < at)) at = vis;
                }
            }
            if (at < 0 && run.died) at = run.deathTick;
            if (at >= 0) {
                S.probe.autoFocus = at;
                probeSetFocus(m_file.level.levelId, at);   // v0.4.11: remembered for this level, also after the game is restarted
                log::info("GDFWR: the silent replay first leaves the real playback at tick {}. The next Replay is recorded around that tick (remembered for this level; or set \"Probe: also record around tick\").", at);
            }
        }
    }
    try {
        m_probe = runProbe(m_pl, m_inputs, m_file, S.cfgBase, describeSetup(), compareTrace);
    } catch (std::exception const& e) {
        log::warn("GDFWR: the probe failed: {}", e.what());
        return;
    }
    for (auto const& l : m_probe.lines) log::info("GDFWR-PROBE {}", l);
}

void FwAnalysisJob::finalize() {
    m_finished = true;
    showWorld();
    auto const& res = m_engine->result();
    m_code = res.abortCode;
<<<<<<< HEAD
    if (m_opt.baselineOnly) return finishVerify();   // v0.5.0: no probe, no csv files, no change of the file
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    runProbeStep();
    if (auto const* f = m_engine->baselineFailure()) { m_nothing = true; explainRefusal(*f); return; }
    if (!m_engine->baseline()) {                       // stopped before the baseline was proven (cancelled, invalid macro)
        m_nothing = true;
        m_message = res.abortMessage.empty() ? std::string("The analysis stopped before the macro was replayed completely.") : res.abortMessage;
        return;
    }
    // v0.4.11: the baseline passed: the tick that a refusal left for the next Replay is not needed any more
    if (probeFocusFor(m_file.level.levelId) > 0) probeSetFocus(m_file.level.levelId, 0);
    State::get().probe.autoFocus = -1;
    if (!res.complete) {
        int measured = 0;   // windows that say something (a stopped run that measured nothing must not replace the result the file already has)
        for (auto const& r : res.records)
            if (int(r.input) >= m_opt.firstInput &&
                (r.status == gdfwr::fw::Status::Exact || r.status == gdfwr::fw::Status::AtLeast || r.status == gdfwr::fw::Status::Dead)) measured++;
        if (measured == 0) {
            m_nothing = true;
            m_message = res.abortMessage + " No window was finished, so nothing was changed.";
            return;
        }
        m_stoppedEarly = true;
        m_message = res.abortMessage;
        if (m_savePoint) {   // v0.4.8: said as what it is, not as a failure
            const int total = int(m_engine->progress().total);
            m_message = "Save point: " + std::to_string(measured) + " of " + std::to_string(total) + " clicks are measured; the rest is marked not measured. Press Analyze again to continue from here: " +
                        "the finished windows are kept while the macro, the level and the settings stay the same.";
        }
    }
    // v0.4.15: a save point pressed during the grid test keeps the result the same way (the windows are finished, so the engine calls the result complete)
    if (m_savePoint && res.complete && res.grid.asked() && !res.grid.complete) {
        m_stoppedEarly = true;
        m_message = "Save point: every window is measured; the grid test was stopped: " + res.grid.note + ". Press Analyze again to run it (the windows are measured again first).";
    }
    if (m_tier && m_tier->everUsed() && m_code == "DESYNC_DURING_ANALYSIS")
        m_message += " This analysis started runs from checkpoints: turn \"Use Practice Mode\" off and analyze again.";
    buildFile();
}

void FwAnalysisJob::explainRefusal(gdfwr::fw::BaselineFailure const& f) {
    m_message = f.message;
    if (m_framesTried)   // v0.4.9: both ways of stepping were tried against the real playback
        m_message = "The silent replay was tried in two ways and neither follows the real playback.\nOne update() call per tick: " + m_singleStepFailure +
                    "\nIn the display frames of the real playback: " + f.message;
    if (f.code == "BASELINE_NO_REAL_PLAYBACK" && !m_set.tracePlayback)
        m_message += "\nThe setting \"Record the real playback and compare it\" is off, so no playback is recorded. Turn it on, or set the baseline proof to \"self-consistent\".";
    log::info("GDFWR: analysis refused: {} - {}", f.code, f.message);
    // The comparison with the real playback explains these refusals (where the silent replay left the game's path).
    const bool explainable = f.code == "BASELINE_ORIGINAL_MISMATCH" || f.code == "BASELINE_DESYNC" || f.code == "BASELINE_DIED";
    if (!explainable || !m_set.tracePlayback) return;
    m_report = makeTraceReport(m_file, m_sim->lastFullRun());
    m_haveReport = true;
    // v0.4.12: the silent replay is not the real playback: both paths are drawn on screen, green = real playback, red = silent replay (setting "show-diff-overlay")
    if (m_report.compared) {
        auto const& run = m_sim->lastFullRun();
        auto const real = gdfwr::tickSeries(State::get().trace);
        const auto vc = gdfwr::compareVariables(run.samples, real);
        const auto model = gdfwr::buildTrails(run.samples, real, m_report.visibleFirst, gdfwr::earliestVariableTick(vc));
        if (gdfwr::trailsNeeded(model)) {
            m_report.trailsSvg = gdfwr::trailsSvg(model);   // _trails.svg next to the recordings: the same picture outside the game
            if (m_pl && Mod::get()->getSettingValue<bool>("show-diff-overlay")) overlayShow(m_pl, model);
            log::info("GDFWR-TRACE the trails of the real playback (green) and the silent replay (red): first position difference at tick {}, earliest visible difference at tick {}, earliest hidden difference at tick {}, drawn to tick {}.",
                      model.firstDiff, model.firstVisible, model.firstHidden, model.lastTick);
        }
    }
    std::string err;
    auto files = writeTraceFiles(m_report, m_file.level.name, recordingsDir(), err);
    std::vector<std::string> extra;
    // v0.4.10: the first try (one update() call per tick) is compared with the real playback too: its comparison goes next to the one of the display frames
    if (m_framesTried && m_haveFirstRun) {
        auto first = makeTraceReport(m_file, m_firstRun);
        if (first.compared) {
            std::string err1;
            auto files1 = writeTraceFiles(first, m_file.level.name, recordingsDir(), err1, "-1step");
            for (auto const& p : files1) files.push_back(p);
            if (!err1.empty()) err += (err.empty() ? "" : "; ") + err1;
            if (!first.headline.empty()) {
                extra.push_back("With one update() call per tick: " + first.headline);
                log::info("GDFWR-TRACE (one update() call per tick) {}", first.headline);
            }
        }
    }
    if (!files.empty()) {
        std::string line = "The numbers are saved as csv files (open them in a spreadsheet): ";
        for (size_t i = 0; i < files.size(); i++) line += std::string(i ? ", " : "") + files[i].filename().string();
        extra.push_back(line);
        extra.push_back("Folder: " + recordingsDir().string());
    }
    if (!err.empty()) extra.push_back("The csv files could not be written: " + err);
    for (auto const& l : extra) { m_report.popup.push_back(l); m_report.result.push_back(l); m_report.log.push_back(l); }
    logTraceLines(m_report.log);
}

void FwAnalysisJob::buildFile() {
    auto const& res = m_engine->result();
    auto const& base = *m_engine->baseline();
    // the baseline the rings and the next trace comparison use
    gdfwr::Baseline lb;
    lb.macroHash = m_macroHash;
    lb.epsilon = 0;
    lb.hashes = base.hashes;
    lb.samples = base.samples;
    m_file.baseline = std::move(lb);
    // the measurement itself
    gdfwr::fw::ResultStore store = res;
    store.header.macroHash = m_macroHash;
    store.stale = false;
    const std::vector<std::string> practice = practiceLines(base.endTick);   // v0.4.17
    for (auto const& l : practice) store.notes.push_back(l);
    if (m_practice.active && m_practice.x > 0.f && size_t(m_practice.tick) < base.samples.size() && std::fabs(base.samples[size_t(m_practice.tick)].x1 - m_practice.x) > 60.f)
        store.notes.push_back("Your checkpoint was not on the macro's path: at its tick the checkpoint is at x " + std::to_string(int(m_practice.x)) + " and the macro at x " +
                              std::to_string(int(base.samples[size_t(m_practice.tick)].x1)) + ".");
    if (m_tier && m_tier->everUsed()) store.header.snapshotTier = "practice-checkpoint";
    m_file.fw = std::move(store);
    // its per-click view
    gdfwr::ViewOptions vo;
    vo.modVersion = GDFWR_VERSION;
    vo.macroHash = m_macroHash;
    vo.globalFlags = m_file.header.edit == gdfwr::EditStatus::Edited ? gdfwr::ClickFlag::Edited : 0;
    std::vector<float> xs = randomTriggerXs(m_pl);
    auto const& smp = base.samples;
    vo.randomAfter = [&xs, &smp](int tick, int player) {   // a random trigger at or after the player's position at this tick: the window depends on the random state
        if (xs.empty() || tick < 0 || size_t(tick) >= smp.size()) return false;
        const float x = (player == 1 && smp[size_t(tick)].x2 > 0.f) ? smp[size_t(tick)].x2 : smp[size_t(tick)].x1;
        return std::any_of(xs.begin(), xs.end(), [x](float rx) { return rx >= x; });
    };
    m_file.analysis = gdfwr::makeLegacyView(*m_file.fw, m_actions, vo);
    // the document
    m_file.header.verify = gdfwr::VerifyStatus::Verified;
    m_file.header.verifyFailTick = -1;
    if (m_file.header.origin != gdfwr::Origin::Recorded) {   // an import becomes COMPLETED here: the game said so
        m_file.header.rec = gdfwr::RecStatus::Completed;
        if (m_file.level.endTick <= 0) m_file.level.endTick = base.endTick;
    }
    // warnings of THIS result: what its evidence is, and what it does not cover
    auto& w = m_file.analysis->warnings;
    for (auto const& hw : m_file.header.warnings) w.push_back(hw);   // COARSE_INPUT, RANDOM_UNCAPTURED ...
    w.push_back({std::string(gdfwr::code::FwRouteCoverage), res.header.routeCoverage});
    if (base.original.kind != gdfwr::fw::OriginalCheck::Kind::RealPlayback) w.push_back({std::string(gdfwr::code::FwSelfConsistent), gdfwr::describeOriginalCheck(base.original)});
    if (base.original.kind == gdfwr::fw::OriginalCheck::Kind::RealPlayback && base.original.ok && base.original.transientTicks > 0) {   // v0.4.5
        char tb[200];
        std::snprintf(tb, sizeof tb, "%d tick(s) between tick %d and %d differ from the real playback (settling on a surface); equal everywhere else", base.original.transientTicks,
                      base.original.transientFirst, base.original.transientLast);
        w.push_back({std::string(gdfwr::code::FwSettlingDiff), tb});
    }
    if (base.endVia == "end portal") w.push_back({std::string(gdfwr::code::FwEndInferred), "level end recognised by the end portal position"});
    if (!m_set.engine.pruneDead) w.push_back({std::string(gdfwr::code::FwNoDeadCheck), "setting off"});
    log::info("GDFWR-ANALYSIS spec {} runs {} ticks {} canaries {} | exact {} at-least {} dead {} unknown {} unstable {} | baseline {} replays, end tick {} via {}, original: {} | setup: {} | hash: {}",
              gdfwr::kAnalysisSpec, res.header.trials, res.header.ticksSimulated, res.header.canaries, res.count(gdfwr::fw::Status::Exact), res.count(gdfwr::fw::Status::AtLeast),
              res.count(gdfwr::fw::Status::Dead), res.count(gdfwr::fw::Status::Unknown), res.count(gdfwr::fw::Status::Unstable), base.replays, base.endTick, base.endVia,
              gdfwr::describeOriginalCheck(base.original), res.header.setup, res.header.hashCoverage);
    for (auto const& l : gdfwr::fw::gridSummaryLines(*m_file.fw)) {   // v0.4.15: first on the result screen, it was asked for
        m_proof.push_back(l);
        log::info("GDFWR-GRID {}", l);
    }
    // what the baseline was proven against (for the result screen)
    char b[260];
    std::snprintf(b, sizeof b, "The unchanged macro was replayed %d times by the game and every tick was identical (%d ticks to the level end, %s).", base.replays, base.endTick,
                  base.endVia.empty() ? "end of level" : base.endVia.c_str());
    m_proof.push_back(b);
    m_proof.push_back("Compared with the original run: " + gdfwr::describeOriginalCheck(base.original) + ".");
    if (m_framesTried)   // v0.4.9
        m_proof.push_back("With one update() call per tick the silent replay did not equal the real playback (" + m_singleStepFailure + "). It does when it steps in the display frames of the real playback, "
                          "so every run of this analysis was made that way.");
    if (State::get().blockedButtons > 0)   // v0.4.5
        m_proof.push_back(std::to_string(State::get().blockedButtons) + " button change(s) that were not the macro's (your clicks) came in during the analysis and were ignored.");
    std::snprintf(b, sizeof b, "%llu runs of the game, %.1f million ticks simulated, %d baseline re-checks passed.", (unsigned long long)res.header.trials,
                  double(res.header.ticksSimulated) / 1e6, res.header.canaries);
    m_proof.push_back(b);
    m_proof.push_back("Set-up: " + res.header.setup + ".");
    for (auto const& l : practice) {
        m_proof.push_back(l);
        log::info("GDFWR-PRACTICE {}", l);
    }
    if (!m_probe.lines.empty()) {   // v0.4.4: the silent replay next to the real game's last playback (the same lines are in the probe file)
        m_proof.push_back("Probe (silent replay against the real game):");
        for (auto const& l : m_probe.lines) m_proof.push_back("  " + l);
    }
    // the numbers of every window as files (JSON and CSV): what ended each side of each window is in there, and nowhere else. Failing to write them changes nothing.
    {
        std::string err;
        auto files = gdfwr::writeResultFiles(*m_file.fw, m_file.level.name, localTime(), recordingsDir(), err);
        if (!files.empty()) {
            std::string line = "Every window is also saved as files (open the .csv in a spreadsheet): ";
            for (size_t i = 0; i < files.size(); i++) line += std::string(i ? ", " : "") + files[i].filename().string();
            m_proof.push_back(line);
            m_proof.push_back("Folder: " + recordingsDir().string());
        }
        if (!err.empty()) {
            m_proof.push_back("The window files could not be written: " + err);
            log::warn("GDFWR: the window files could not be written: {}", err);
        }
    }
}

}  // namespace gdfwr::game
