// A TOY game for testing the LOGIC of the analysis library. It is NOT Geometry Dash and it is never part of the mod: it lives under tests/ only.
// It has just enough physics to produce the situations the analyzer has to handle: death windows with gaps, buffered presses (hold-to-rejump and
// orb zones), pads that change the route, and runs that converge back onto the baseline. Integer arithmetic only, so every result is exact and a
// test can compare the library against an exhaustive enumeration (the "oracle") instead of against numbers typed in by hand.
#pragma once
#include <algorithm>
#include <climits>
#include <functional>
#include <map>
#include <vector>

#include "analysis/Simulator.hpp"
#include "core/Util.hpp"

namespace toy {
using namespace gdfwr::fw;

struct Spike { int x, w, h; };            // deadly when the player's x is in [x, x+w] and y < h
struct Zone { int x, w; };                // orb / pad zones (x in [x, x+w))
struct Wall { int lo, hi; };              // the corridor of a wave level at one x: the player must be inside [lo, hi]
struct Level {
    int endX = 400;
    std::vector<Spike> spikes;
    std::vector<Zone> orbs, pads;
    std::vector<int> portals;             // x where a route event (mode change) happens
    int jumpV = 10, orbV = 9, padV = 12, gravity = 1;
    // WAVE mode (tests of the linked window model): no ground, no jump. The player starts at y = 0 and moves one unit up per tick while the button is
    // held and one unit down per tick otherwise, so its position is the INTEGRAL of the inputs: a click that is a tick late leaves an offset of two units
    // for the rest of the level. After the step of tick t the player must be inside corridor[t + 1] (x = t + 1); spikes, orbs and pads do not exist.
    bool wave = false;
    // v0.4.6: a FLOOR for the wave. The wave cannot go below y = 0 and SLIDES along it (vertical speed 0) while the button is up, so it starts a level flat: the first press turns
    // it from flat to a slope (a turn of ONE slope), where every turn between two slopes is TWO. This is the situation of the wave rule (analysis/Search.hpp).
    bool waveFloor = false;
    // v0.4.15: a MINI section of the wave. From this tick on the wave moves TWO units per tick while its recorded vertical speed stays +-1, as measured in the real game.
    int miniFrom = INT_MAX;
    std::vector<Wall> corridor;
    // The mode the player is in at the start (0 cube, 1 ship, 2 ufo, 3 ball, 4 wave, 5 robot, 6 spider, 7 swing). The toy's physics is the same in every mode (the
    // mode is only what the game REPORTS, so that the tap rule can be tested on any physics); a portal k changes it to k % 8, as before.
    int startMode = 0;
};

struct State {
    int y = 0, vy = 0;
    bool held = false;
    uint32_t usedOrbs = 0;
};

// The PHYSICS hash: everything except the held-button flag (and the tick). The held flag is an input, not an effect.
inline uint64_t hashPhys(const State& s) {
    uint64_t h = 1469598103934665603ull;
    h = gdfwr::hashPod(h, int32_t(s.y));
    h = gdfwr::hashPod(h, int32_t(s.vy));
    return gdfwr::hashPod(h, s.usedOrbs);
}
inline uint64_t hashState(int t, const State& s) {
    uint64_t h = 1469598103934665603ull;
    h = gdfwr::hashPod(h, int32_t(t));
    h = gdfwr::hashPod(h, int32_t(s.y));
    h = gdfwr::hashPod(h, int32_t(s.vy));
    h = gdfwr::hashPod(h, uint8_t(s.held));
    h = gdfwr::hashPod(h, s.usedOrbs);
    return h;
}

class Game : public ISimulator {
public:
    Level lvl;
    bool reportsPhysics = true;
    // The game says which mode the player is in (EnvironmentInfo::reportsMode): every run's route then starts with a Mode event (tick -1) with `lvl.startMode`.
    // Off (the default, so that every older test is unchanged) the route only holds what happened during the run. `startModeEvent` off: modes are reported when they
    // CHANGE only, so the mode before the first change is unknown.
    bool reportsMode = false;
    bool startModeEvent = true;
    // The game says what killed the player (TrialReport::killer). Off by default, so that every older test is unchanged.
    bool reportsKiller = false;
    int sliceTicks = 0;                   // > 0: a run answers `pending` after this many ticks in one call
    // statistics
<<<<<<< HEAD
    long long trials = 0, ticks = 0, calls = 0, restores = 0;
    // v0.4.17: snapshots (TrialRequest::captureTicks / startTick). canSnapshot off = the game makes none; restoreError = how wrong a loaded snapshot is about y
    bool canSnapshot = true;
    int restoreError = 0;
    // tests may tamper with a finished report (nondeterminism, state leaks, ...). `trialIndex` counts trials started so far (1-based).
    std::function<void(TrialReport&, const TrialRequest&, long long trialIndex)> tamper;
    std::string refusal;
=======
    long long trials = 0, ticks = 0, calls = 0;
    // tests may tamper with a finished report (nondeterminism, state leaks, ...). `trialIndex` counts trials started so far (1-based).
    std::function<void(TrialReport&, const TrialRequest&, long long trialIndex)> tamper;
    std::string refusal;
    // v0.4.17, snapshots (TrialRequest::captureTicks / startTick). `canSnapshot` off = the game makes none. `restoreError` is what a loaded snapshot gets
    // wrong in the height of the player (0 = the restore is exact).
    bool canSnapshot = true;
    int restoreError = 0;
    long long restores = 0;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

    EnvironmentInfo environment() override {
        EnvironmentInfo e;
        e.gameVersion = "toy";
        e.stepMode = "toy";
        e.hashCoverage = "toy-full";
        e.routeCoverage = "toy-pads-orbs-portals";
        e.reportsPhysics = reportsPhysics;
        e.reportsMode = reportsMode;
        e.refusal = refusal;
        return e;
    }

    // ---- one run to the end, no limits: the ORACLE uses this directly ----
    struct Full { bool died = false; int deathTick = -1, endTick = -1; Route route; std::vector<uint64_t> hashes; };
    Full runFull(const std::vector<InputEvent>& in, int limit = 100000) const {
        Full f;
        State s;
        size_t next = 0;
        startRoute(f.route);
        for (int t = 0; t <= limit; t++) {
            f.hashes.push_back(hashState(t, s));
            apply(in, next, t, s);
            bool dead = false, end = false;
            step(t, s, f.route, dead, end);
            if (dead) { f.died = true; f.deathTick = t; return f; }
            if (end) { f.endTick = t; return f; }
        }
        return f;
    }

    TrialReport runTrial(const TrialRequest& rq) override {
        calls++;
        if (!act_.on || act_.id != rq.id) {
            act_ = Active{};
            act_.on = true;
            act_.id = rq.id;
            trials++;
            act_.trialIndex = trials;
<<<<<<< HEAD
            if (rq.startTick > 0) {
                auto it = snapshots_.find(rq.startTick);
                if (it == snapshots_.end()) {
                    act_ = Active{};
                    TrialReport bad;
                    bad.end = Termination::Invalid;
                    bad.invalidWhy = "no snapshot at that tick";
                    return bad;
                }
                restores++;
                act_.t = rq.startTick;
                act_.s = it->second;
=======
            if (!rq.captureTicks.empty()) snaps_.clear();
            if (rq.startTick > 0) {
                auto it = snaps_.find(rq.startTick);
                if (it == snaps_.end()) { act_ = Active{}; TrialReport bad; bad.end = Termination::Invalid; bad.invalidWhy = "no snapshot"; return bad; }
                restores++;
                act_.t = rq.startTick;
                act_.s = it->second;
                act_.s.held = false;                       // like the game's checkpoint: a held button is not part of it
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
                act_.s.y += restoreError;
                while (act_.next < rq.inputs->size() && (*rq.inputs)[act_.next].tick < rq.startTick) act_.next++;
            } else startRoute(act_.rep.route);
        }
        Active& A = act_;
        const auto& in = *rq.inputs;
        int budget = sliceTicks > 0 ? sliceTicks : INT_MAX;
        TrialReport& rep = A.rep;
        for (;; A.t++) {
            const int t = A.t;
            if (budget-- <= 0) { TrialReport p; p.pending = true; return p; }
            if (t > rq.hardLimitTick) { rep.end = rq.toCompletion ? Termination::Invalid : Termination::Horizon; rep.invalidWhy = "limit reached"; rep.invalidTick = t; return done(rq); }
            if (!rq.toCompletion && t > rq.horizonTick) { rep.end = Termination::Horizon; return done(rq); }
            uint64_t h = hashState(t, A.s);
            rep.finalHash = h;
            if (rq.wantTrace) { rep.hashes.push_back(h); rep.samples.push_back({float(t), float(A.s.y), float(A.s.vy), 0, 0, 0}); }
            if (reportsPhysics && rq.physFrom >= 0 && t >= rq.physFrom && t <= rq.physTo) {
                if (rep.physFrom < 0) rep.physFrom = t;
                rep.physHashes.push_back(hashPhys(A.s));
            }
            if (!rq.toCompletion && rq.baselineHashes && rq.rejoinAfterTick >= 0 && t >= rq.rejoinAfterTick && size_t(t) < rq.baselineHashes->size()) {
                if (h == (*rq.baselineHashes)[size_t(t)]) { if (++A.equal == 1) A.eqStart = t; } else A.equal = 0;
                if (A.equal >= rq.rejoinTicks) { rep.end = Termination::Rejoined; rep.rejoinStart = A.eqStart; return done(rq); }
            }
<<<<<<< HEAD
            if (canSnapshot && std::find(rq.captureTicks.begin(), rq.captureTicks.end(), t) != rq.captureTicks.end()) {
                snapshots_[t] = A.s;
                rep.capturedTicks.push_back(t);
            }
=======
            if (canSnapshot && std::find(rq.captureTicks.begin(), rq.captureTicks.end(), t) != rq.captureTicks.end()) { snaps_[t] = A.s; rep.capturedTicks.push_back(t); }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
            apply(in, A.next, t, A.s);
            bool dead = false, end = false;
            step(t, A.s, rep.route, dead, end);
            rep.endTick = t;
            ticks++;
            rep.ticksSimulated++;
            if (dead) {
                rep.end = Termination::Died; rep.deathTick = t; rep.diedMask = 1;
                if (reportsKiller) rep.killer = "Killed by: toy hazard at tick " + std::to_string(t) + ".";
                return done(rq);
            }
            if (end) { rep.end = Termination::LevelEnd; rep.endVia = "toy"; return done(rq); }
        }
    }

private:
    struct Active { bool on = false; uint64_t id = 0; int t = 0; State s; size_t next = 0; int equal = 0, eqStart = -1; long long trialIndex = 0; TrialReport rep; };
    Active act_;
<<<<<<< HEAD
    std::map<int, State> snapshots_;
=======
    std::map<int, State> snaps_;
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

    void startRoute(Route& route) const {
        if (!reportsMode || !startModeEvent) return;
        RouteEvent e; e.kind = RouteKind::Mode; e.value = lvl.startMode; e.object = 0; e.tick = -1;
        route.push_back(e);
    }

    TrialReport done(const TrialRequest& rq) {
        TrialReport r = std::move(act_.rep);
<<<<<<< HEAD
        if (rq.wantEndState) r.endState = hashState(r.endTick + 1, act_.s);
=======
        if (rq.wantEndState) r.endState = hashState(act_.t, act_.s);
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        long long idx = act_.trialIndex;
        act_ = Active{};
        if (tamper) tamper(r, rq, idx);
        return r;
    }

    static void apply(const std::vector<InputEvent>& in, size_t& next, int t, State& s) {
        while (next < in.size() && in[next].tick <= t) {
            const auto& e = in[next++];
            s.held = e.edge == Edge::Press;
        }
    }

    void step(int t, State& s, Route& route, bool& dead, bool& end) const {
        if (lvl.wave) {
            if (lvl.waveFloor && s.y <= 0 && !s.held) { s.vy = 0; s.y = 0; }      // sliding along the floor: flat
            else { s.vy = s.held ? 1 : -1; s.y += s.vy * (t >= lvl.miniFrom ? 2 : 1); }
            const int x = t + 1;
            if (x >= 0 && size_t(x) < lvl.corridor.size() && (s.y < lvl.corridor[size_t(x)].lo || s.y > lvl.corridor[size_t(x)].hi)) dead = true;
            if (x >= lvl.endX) end = true;
            return;
        }
        bool onGround = s.y == 0 && s.vy == 0;
        auto note = [&](uint16_t kind, int value, uint32_t object) { RouteEvent e; e.kind = kind; e.value = value; e.object = object; e.tick = t; route.push_back(e); };
        for (size_t k = 0; k < lvl.pads.size(); k++)
            if (onGround && t >= lvl.pads[k].x && t < lvl.pads[k].x + lvl.pads[k].w) { s.vy = lvl.padV; note(RouteKind::Pad, 0, uint32_t(k + 1)); onGround = false; }
        for (size_t k = 0; k < lvl.orbs.size(); k++)
            if (s.held && !(s.usedOrbs & (1u << k)) && t >= lvl.orbs[k].x && t < lvl.orbs[k].x + lvl.orbs[k].w) {
                s.vy = lvl.orbV; s.usedOrbs |= 1u << k; note(RouteKind::Orb, 0, uint32_t(k + 1)); onGround = false;
            }
        if (s.held && onGround) s.vy = lvl.jumpV;
        s.vy -= lvl.gravity;
        s.y += s.vy;
        if (s.y <= 0) { s.y = 0; s.vy = 0; }
        const int x = t + 1;
        for (size_t k = 0; k < lvl.portals.size(); k++) if (x == lvl.portals[k]) note(RouteKind::Mode, int(k % 8), 0);
        for (const auto& sp : lvl.spikes) if (x >= sp.x && x <= sp.x + sp.w && s.y < sp.h) dead = true;
        if (x >= lvl.endX) end = true;
    }
};

// helpers for building input lists
inline InputEvent press(int tick, uint32_t seq) { return InputEvent{tick, 0, Edge::Press, seq}; }
inline InputEvent release(int tick, uint32_t seq) { return InputEvent{tick, 0, Edge::Release, seq}; }
}  // namespace toy
