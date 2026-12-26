#include "Baseline.hpp"

#include <algorithm>
#include <cstdio>

#include "core/Util.hpp"

namespace gdfwr::fw {

const char* originalKindName(OriginalCheck::Kind k) {
    switch (k) {
        case OriginalCheck::Kind::None: return "none";
        case OriginalCheck::Kind::EndBound: return "end-bound";
        case OriginalCheck::Kind::RealPlayback: return "real-playback";
    }
    return "?";
}

uint64_t BaselineRecord::digest() const {
    uint64_t h = 1469598103934665603ull;
    h = gdfwr::hashPod(h, int32_t(endTick));
    for (uint64_t x : hashes) h = gdfwr::hashPod(h, x);
    h = gdfwr::hashPod(h, routeHash(route));
    return h;
}

static std::string hex(uint64_t v) { char b[24]; std::snprintf(b, sizeof b, "%016llx", (unsigned long long)v); return b; }

std::optional<Mismatch> firstMismatch(const TrialReport& a, const TrialReport& b) {
    std::optional<Mismatch> best;
    auto consider = [&](Mismatch m) { if (!best || m.tick < best->tick) best = std::move(m); };
    // state hash
    const size_t n = std::min(a.hashes.size(), b.hashes.size());
    for (size_t i = 0; i < n; i++) {
        if (a.hashes[i] != b.hashes[i]) {
            Mismatch m;
            m.field = "state-hash";
            m.tick = int(i);
            m.detail = "the state at the start of tick " + std::to_string(i) + " differs (" + hex(a.hashes[i]) + " against " + hex(b.hashes[i]) + ")";
            if (i < a.samples.size() && i < b.samples.size()) {
                char s[220];
                std::snprintf(s, sizeof s, "; player 1 at x %.4f y %.4f yVel %.4f against x %.4f y %.4f yVel %.4f", a.samples[i].x1, a.samples[i].y1, a.samples[i].vy1,
                              b.samples[i].x1, b.samples[i].y1, b.samples[i].vy1);
                m.detail += s;
            }
            consider(std::move(m));
            break;
        }
    }
    // route
    RouteDiff d = compareRoutes(a.route, b.route, RouteCheck::Complete);
    if (!d.equal) {
        Mismatch m;
        m.field = "route";
        int tk = d.missing ? d.expected.tick : (d.extra ? d.got.tick : std::min(d.expected.tick, d.got.tick));
        m.tick = tk >= 0 ? tk : 0;
        m.detail = describeRouteDiff(d);
        consider(std::move(m));
    }
    // termination / end tick
    if (a.end != b.end) {
        Mismatch m;
        m.field = "termination";
        m.tick = std::min(a.endTick, b.endTick);
        m.detail = std::string("the first run ended with ") + terminationName(a.end) + " at tick " + std::to_string(a.endTick) + ", the other with " + terminationName(b.end) +
                   " at tick " + std::to_string(b.endTick);
        consider(std::move(m));
    } else if (a.endTick != b.endTick) {
        Mismatch m;
        m.field = "end-tick";
        m.tick = std::min(a.endTick, b.endTick);
        m.detail = "the level ended at tick " + std::to_string(a.endTick) + " in the first run and at tick " + std::to_string(b.endTick) + " in the other";
        consider(std::move(m));
    }
    return best;
}

std::string describeMismatch(const Mismatch& m) { return m.field + " at tick " + std::to_string(m.tick) + ": " + m.detail; }

BaselineBuilder::BaselineBuilder(std::vector<InputEvent> inputs, BaselineOptions opt, EnvironmentInfo env) : opt_(std::move(opt)) {
    opt_.replays = std::max(2, opt_.replays);
    rec_.inputs = std::move(inputs);
    rec_.env = std::move(env);
}

TrialRequest BaselineBuilder::nextRequest(uint64_t id) const {
    TrialRequest rq;
    rq.id = id;
    rq.inputs = &rec_.inputs;
<<<<<<< HEAD
    rq.toCompletion = opt_.stopTick == INT_MAX;
    if (!rq.toCompletion) rq.horizonTick = opt_.stopTick;
=======
    rq.toCompletion = true;
    rq.fromLevelStart = true;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    rq.wantTrace = true;
    rq.physFrom = 0;
    rq.physTo = INT_MAX;
    rq.hardLimitTick = opt_.hardLimitTick;
<<<<<<< HEAD
    rq.fromLevelStart = true;
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    rq.tag = "baseline replay " + std::to_string(done_ + 1) + " of " + std::to_string(opt_.replays);
    return rq;
}

BaselineBuilder::State BaselineBuilder::fail(std::string code, int tick, std::string msg, std::optional<Mismatch> m) {
    failure_ = BaselineFailure{std::move(code), tick, std::move(msg), std::move(m)};
    return State::Failed;
}

BaselineBuilder::State BaselineBuilder::feed(TrialReport r) {
    if (failure_) return State::Failed;
    const std::string which = "replay " + std::to_string(done_ + 1) + " of " + std::to_string(opt_.replays);
    switch (r.end) {
        case Termination::LevelEnd: break;
<<<<<<< HEAD
        case Termination::Horizon:
            if (opt_.stopTick != INT_MAX && r.endTick == opt_.stopTick) break;   // the run was asked to stop here
            return fail("BASELINE_NO_END", r.endTick, "The macro played without dying, but the game never reported the end of the level (the replay stopped at tick " + std::to_string(r.endTick) + ").");
        case Termination::Died:
            if (done_ == 0)
                return fail("BASELINE_DIED", r.deathTick, "The " + opt_.subject + " dies at tick " + std::to_string(r.deathTick) + " in the silent replay" + (r.killer.empty() ? "" : " (" + r.killer + ")") +
=======
        case Termination::Died:
            if (done_ == 0)
                return fail("BASELINE_DIED", r.deathTick, "The unchanged macro dies at tick " + std::to_string(r.deathTick) + " in the silent replay" + (r.killer.empty() ? "" : " (" + r.killer + ")") +
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
                                                              ". Nothing was measured: a window only means something for a macro that passes.");
            return fail("BASELINE_DESYNC", r.deathTick,
                        "The first replay reached the end of the level, but " + which + " died at tick " + std::to_string(r.deathTick) + ": the game does not reproduce the run.",
                        Mismatch{"termination", r.deathTick, "died although the first replay survived"});
        case Termination::Invalid:
            return fail("BASELINE_INVALID", r.invalidTick, "The replay cannot be used: " + (r.invalidWhy.empty() ? std::string("the simulator reported an invalid run") : r.invalidWhy));
        default:
            return fail("BASELINE_NO_END", r.endTick, "The macro played without dying, but the game never reported the end of the level (the replay stopped at tick " + std::to_string(r.endTick) + ").");
    }
    if (r.endTick < 0 || r.hashes.size() != size_t(r.endTick) + 1)
        return fail("BASELINE_INVALID", r.endTick, "The simulator did not report one state hash per tick (" + std::to_string(r.hashes.size()) + " hashes for " + std::to_string(r.endTick + 1) + " ticks).");
    if (rec_.env.reportsPhysics && (r.physFrom != 0 || r.physHashes.size() != r.hashes.size()))
        return fail("BASELINE_INVALID", r.endTick, "The simulator says it reports the physics hash but did not report one per tick.");
    if (done_ == 0) {
        ref_ = std::move(r);
        done_ = 1;
    } else {
        if (auto m = firstMismatch(ref_, r))
<<<<<<< HEAD
            return fail("BASELINE_DESYNC", m->tick, "The " + opt_.subject + " does not replay identically: " + which + " differs from the first replay in " + describeMismatch(*m) + ".", m);
=======
            return fail("BASELINE_DESYNC", m->tick, "The unchanged macro does not replay identically: " + which + " differs from the first replay in " + describeMismatch(*m) + ".", m);
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        done_++;
    }
    if (done_ < opt_.replays) return State::NeedMore;

    // every replay agreed with the first one: this is the baseline
    rec_.endTick = ref_.endTick;
    rec_.hashes = ref_.hashes;
    rec_.samples = ref_.samples;
    rec_.route = ref_.route;
    rec_.physHashes = ref_.physFrom == 0 ? ref_.physHashes : std::vector<uint64_t>{};
    rec_.finalHash = ref_.finalHash;
    rec_.endVia = ref_.endVia;
    rec_.replays = done_;
<<<<<<< HEAD
    rec_.stoppedAtTick = ref_.end == Termination::Horizon;

    // ---- the original run ----
    OriginalCheck oc;
    if (opt_.recordedEndTick > 0 && !rec_.stoppedAtTick) {   // a run that stopped at a tick says nothing about where the level ends
=======

    // ---- the original run ----
    OriginalCheck oc;
    if (opt_.recordedEndTick > 0) {
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        oc.kind = OriginalCheck::Kind::EndBound;
        oc.ok = rec_.endTick <= opt_.recordedEndTick;
        oc.ticksCompared = rec_.endTick;
        oc.detail = "the replay reports the level end at tick " + std::to_string(rec_.endTick) + "; the original run completed the level at tick " + std::to_string(opt_.recordedEndTick);
        if (!oc.ok) { oc.firstMismatchTick = opt_.recordedEndTick; }
    }
    if (opt_.original) {
        OriginalCheck rc = opt_.original(rec_);
        if (rc.kind == OriginalCheck::Kind::RealPlayback) oc = rc;   // the strongest evidence replaces the weaker one
    }
    rec_.original = oc;
<<<<<<< HEAD
    if (oc.kind != OriginalCheck::Kind::None && !oc.ok) {
        const State st = fail("BASELINE_ORIGINAL_MISMATCH", oc.firstMismatchTick,
                              std::string("The replay does not reproduce the original run (") + originalKindName(oc.kind) + " check): " + oc.detail + ".");
        failure_->unsettled = oc.unsettled;
        return st;
    }
=======
    if (oc.kind != OriginalCheck::Kind::None && !oc.ok)
        return fail("BASELINE_ORIGINAL_MISMATCH", oc.firstMismatchTick,
                    std::string("The replay does not reproduce the original run (") + originalKindName(oc.kind) + " check): " + oc.detail + ".");
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    if (opt_.requireRealPlayback && oc.kind != OriginalCheck::Kind::RealPlayback)
        return fail("BASELINE_NO_REAL_PLAYBACK",  -1,
                    "The replay was not compared with a real playback of this macro, and the settings require that. Play the macro with Replay until the level is completed, then analyze again.");
    return State::Done;
}

}  // namespace gdfwr::fw
