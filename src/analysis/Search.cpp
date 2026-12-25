#include "Search.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gdfwr::fw {

const char* horizonPolicyName(HorizonPolicy p) {
    switch (p) {
        case HorizonPolicy::Screen: return "screen";
        case HorizonPolicy::ConfirmEdges: return "confirm-edges";
        case HorizonPolicy::Thorough: return "thorough";
    }
    return "?";
}

std::vector<InputEvent> movedInputs(const std::vector<InputEvent>& base, size_t index, int tau) {
    std::vector<InputEvent> v = base;
    v[index].tick += tau;
    std::stable_sort(v.begin(), v.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
    return v;
}
int lastChangedTick(const std::vector<InputEvent>& base, size_t index, int tau) {
    const int t = base[index].tick;
    return std::max(t, t + tau);
}
size_t pairedRelease(const std::vector<InputEvent>& base, size_t pressIndex) {
    for (size_t j = pressIndex + 1; j < base.size(); j++)
        if (base[j].player == base[pressIndex].player) return base[j].edge == Edge::Release ? j : kNoInput;
    return kNoInput;
}
size_t linkedPartner(const std::vector<InputEvent>& base, size_t index, const std::vector<uint32_t>& noPartner) {
    for (size_t j = index + 1; j < base.size(); j++) {
        if (base[j].player != base[index].player) continue;
        if (std::find(noPartner.begin(), noPartner.end(), base[j].seq) != noPartner.end()) return kNoInput;
        return j;
    }
    return kNoInput;
}
size_t nextActingInput(const std::vector<InputEvent>& base, size_t index, const std::vector<uint32_t>& idlePresses, const std::vector<uint32_t>& noPartner) {
    auto listed = [](const std::vector<uint32_t>& v, uint32_t s) { return std::find(v.begin(), v.end(), s) != v.end(); };
    bool idleRelease = base[index].edge == Edge::Press && listed(idlePresses, base[index].seq);
    for (size_t j = index + 1; j < base.size(); j++) {
        if (base[j].player != base[index].player) continue;
        if (listed(noPartner, base[j].seq)) return kNoInput;
        if (base[j].edge == Edge::Release && idleRelease) { idleRelease = false; continue; }
        return j;
    }
    return kNoInput;
}
std::vector<InputEvent> movedLinkedInputs(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau, int partnerTau) {
    std::vector<InputEvent> v = base;
    v[index].tick += tau;
    v[partner].tick += partnerTau;
    std::stable_sort(v.begin(), v.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
    return v;
}
std::vector<InputEvent> movedLinkedInputs(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau) {
    return movedLinkedInputs(base, index, partner, tau, tau);
}
int lastChangedTickLinked(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau, int partnerTau) {
    return std::max(lastChangedTick(base, index, tau), lastChangedTick(base, partner, partnerTau));
}
int lastChangedTickLinked(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau) {
    return lastChangedTickLinked(base, index, partner, tau, tau);
}

double wavePartnerRatio(const BaselineRecord& base, const std::vector<InputEvent>& in, size_t index, size_t partner) {
    // The change of the vertical speed that the input causes: the state at the start of the tick after it, minus the state at the start of its own tick (the inputs of a
    // tick are applied before its step, so the first state is the one that the click has not reached yet).
    auto turn = [&](size_t i, double& d) {
        const InputEvent& e = in[i];
        if (e.tick < 0 || size_t(e.tick) + 1 >= base.samples.size()) return false;
        const Sample& a = base.samples[size_t(e.tick)];
        const Sample& b = base.samples[size_t(e.tick) + 1];
        d = double(e.player == 0 ? b.vy1 - a.vy1 : b.vy2 - a.vy2);
        return true;
    };
    double di = 0, dp = 0;
    if (!turn(index, di) || !turn(partner, dp)) return 1.0;
    constexpr double kEps = 1e-3;
    if (std::fabs(di) < kEps || std::fabs(dp) < kEps) return 1.0;   // a click that does not change the vertical speed has no height to give back
    if (di * dp > 0) return 1.0;                                    // the two turns do not undo each other: nothing to balance
    // v0.4.15: the recorded vertical speed does not include the wave's SIZE (measured on "wave": a mini wave has yv 9.6 and moves 4.8 a tick, twice what a normal one moves
    // at the same yv). So how far the wave really moves per unit of yv is read from the baseline's positions around each click, and only a clear factor of two is applied.
    auto movePerSpeed = [&](size_t i) {
        const InputEvent& e = in[i];
        double best = 0;                                             // the larger of the two steps: a step cut short by a floor or ceiling only reads too small
        for (int s = e.tick - 1; s <= e.tick; s++) {
            if (s < 0 || size_t(s) + 1 >= base.samples.size()) continue;
            const Sample& a = base.samples[size_t(s)];
            const Sample& b = base.samples[size_t(s) + 1];
            const bool sideways = (b.mode1 & 16) != 0;
            const double move = e.player != 0 ? (sideways ? b.x2 - a.x2 : b.y2 - a.y2) : (sideways ? b.x1 - a.x1 : b.y1 - a.y1);
            const double v = e.player != 0 ? b.vy2 : b.vy1;
            if (std::fabs(v) > kEps) best = std::max(best, std::fabs(move / v));
        }
        return best;
    };
    const double ki = movePerSpeed(index), kp = movePerSpeed(partner);
    double size = 1.0;
    if (ki > kEps && kp > kEps) {
        const double q = ki / kp;
        if (q > 1.8 && q < 2.2) size = 2.0;
        else if (q > 0.45 && q < 0.55) size = 0.5;
    }
    const double r = std::fabs(di / dp) * size;
    if (r < 0.2 || r > 5.0) return 1.0;                             // not the pair of turns of a wave
    if (std::fabs(r - 1.0) < 0.02) return 1.0;                      // equal turns: the plain linked move already keeps the height
    return r;
}
std::vector<InputEvent> removedInputs(const std::vector<InputEvent>& base, size_t index) {
    const size_t rel = base[index].edge == Edge::Press ? pairedRelease(base, index) : kNoInput;
    std::vector<InputEvent> v;
    v.reserve(base.size());
    for (size_t i = 0; i < base.size(); i++) if (i != index && i != rel) v.push_back(base[i]);
    return v;
}
int lastChangedTickOfRemoval(const std::vector<InputEvent>& base, size_t index) {
    const size_t rel = base[index].edge == Edge::Press ? pairedRelease(base, index) : kNoInput;
    return rel == kNoInput ? base[index].tick : std::max(base[index].tick, base[rel].tick);
}

InputSearch::Reach InputSearch::earlyReach() const {
    // The moved input (or pair) may not cross the previous input of the SAME player (that would change the order of presses and releases, which is a
    // different macro), nor the start of the level.
    bool havePrev = false;
    int prevTick = 0;
    for (size_t j = 0; j < index_; j++) if (inputs_[j].player == inputs_[index_].player) { prevTick = inputs_[j].tick; havePrev = true; }
    const int loTick = havePrev ? prevTick + 1 : 0;
    const int tauMin = std::min(0, loTick - tick_);
    if (tauMin >= -opt_.extendMax) return {tauMin, havePrev ? Limit::Neighbour : Limit::LevelStart};
    return {-opt_.extendMax, Limit::RangeCap};
}
InputSearch::Reach InputSearch::lateReach(size_t block) const {
    // ... nor the next input of the same player after the block (a pair: after its second input). After the level end nothing can matter.
    bool haveNext = false;
    int nextTick = 0;
    for (size_t j = block + 1; j < inputs_.size(); j++) if (inputs_[j].player == inputs_[index_].player) { nextTick = inputs_[j].tick; haveNext = true; break; }
    const int hiTick = haveNext ? nextTick - 1 : base_.endTick;
    const int tauMax = std::max(0, hiTick - inputs_[block].tick);
    if (tauMax <= opt_.extendMax) return {tauMax, haveNext ? Limit::Neighbour : Limit::LevelEnd};
    return {opt_.extendMax, Limit::RangeCap};
}
void InputSearch::setupLimits() {
    const size_t block = partner_ != kNoInput ? partner_ : index_;    // the block that moves is [index_, block]
    const Reach lo = earlyReach();
    Reach hi = lateReach(block);
    // A tap press moves alone until it would pass its release; from there the pair moves. When the pair cannot move that far (the next click is too close behind the
    // release), the press alone still can, up to its release.
    if (tapPress_ && partner_ != kNoInput && hi.tau < holdTicks_) hi = lateReach(index_);
    reachEarly_ = lo.tau; limitEarly_ = lo.limit;
    reachLate_ = hi.tau; limitLate_ = hi.limit;
    scanLo_ = std::max(reachEarly_, -opt_.scanRange);
    scanHi_ = std::min(reachLate_, opt_.scanRange);
    scanQueue_.clear();
    scanPos_ = 0;
    for (int d = 1; d <= opt_.scanRange; d++) {            // nearest first, early before late
        if (-d >= scanLo_) scanQueue_.push_back(-d);
        if (d <= scanHi_) scanQueue_.push_back(d);
    }
}

InputSearch::InputSearch(const BaselineRecord& base, const std::vector<InputEvent>& inputs, size_t index, SearchOptions opt)
    : base_(base), inputs_(inputs), index_(index), opt_(opt) {
    const InputEvent& e = inputs_[index_];
    sameAsBaselineInputs_ = inputs_.size() == base_.inputs.size();
    for (size_t i = 0; sameAsBaselineInputs_ && i < inputs_.size(); i++) {
        const InputEvent& a = inputs_[i];
        const InputEvent& b = base_.inputs[i];
        sameAsBaselineInputs_ = a.tick == b.tick && a.player == b.player && a.edge == b.edge && a.seq == b.seq;
    }
    tick_ = e.tick;
    isPress_ = e.edge == Edge::Press;
    // Tap rule: a press applied in a tap mode moves alone (its release follows only once the press would pass it). Linked model: the next input of the same player moves along.
    tapPress_ = isPress_ && std::find(opt_.tapPresses.begin(), opt_.tapPresses.end(), e.seq) != opt_.tapPresses.end();
    if (tapPress_) {
        partner_ = linkedPartner(inputs_, index_, opt_.noPartner);
        holdTicks_ = partner_ != kNoInput ? std::max(0, inputs_[partner_].tick - tick_) : 0;
    } else {
        partner_ = opt_.model == WindowModel::Linked ? linkedPartner(inputs_, index_, opt_.noPartner) : kNoInput;
    }
    strictReachLate_ = lateReach(index_).tau;
    // The wave rule: both clicks must be applied in the wave, and the partner moves with this one (not a tap press: that one moves alone)
    if (partner_ != kNoInput && !tapPress_ && opt_.model == WindowModel::Linked) {
        auto inWave = [&](uint32_t seq) { return std::find(opt_.waveInputs.begin(), opt_.waveInputs.end(), seq) != opt_.waveInputs.end(); };
        if (inWave(e.seq) && inWave(inputs_[partner_].seq)) waveRatio_ = wavePartnerRatio(base_, inputs_, index_, partner_);
        partnerHiTick_ = base_.endTick;
        for (size_t j = partner_ + 1; j < inputs_.size(); j++)
            if (inputs_[j].player == e.player) { partnerHiTick_ = inputs_[j].tick - 1; localHorizonTick_ = inputs_[j].tick; break; }
    }
    if (opt_.desync) {
        std::vector<uint32_t> idle = opt_.idlePresses;
        idle.insert(idle.end(), opt_.tapPresses.begin(), opt_.tapPresses.end());
        next_ = nextActingInput(inputs_, index_, idle, opt_.noPartner);
        if (next_ != kNoInput) {
            after_ = nextActingInput(inputs_, next_, idle);
            nextIdleRelease_ = inputs_[next_].edge == Edge::Press && std::find(idle.begin(), idle.end(), inputs_[next_].seq) != idle.end();
        }
    }
    setupLimits();
    phase_ = (isPress_ && opt_.physics) ? Phase::Remove : Phase::Scan;
    // tau = 0 is the baseline itself: it was replayed to the end of the level, alive and on route, by the baseline gate
    pass_.add(0);
    SampleRec s0;
    s0.tau = 0; s0.verdict = Verdict::Pass; s0.proof = PassProof::Completed; s0.flags = SampleFlag::Confirmed;
    samples_[0] = s0;
    confirmed_.insert(0);
    Outcome o0;
    o0.verdict = Verdict::Pass; o0.proof = PassProof::Completed; o0.end = Termination::LevelEnd; o0.endTick = base_.endTick;
    if (size_t(tick_ + 1) < base_.physHashes.size()) { o0.havePhys = true; o0.phys = base_.physHashes[size_t(tick_ + 1)]; }
    screen_[0] = o0;
    confirm_[0] = o0;
}

bool InputSearch::moveWithPartner(int tau) const { return partner_ != kNoInput && (!tapPress_ || tau >= holdTicks_); }

// ---- the wave rule: which partner offsets are tried for one click offset ------------------------------------------------------------------------------
// May the partner be at its recorded tick + `partnerTau` when this click is at its recorded tick + `tau`? It cannot pass its own click (that would be another macro), and it
// stays before the next input of the same player (or the level end).
bool InputSearch::partnerFits(int tau, int partnerTau) const {
    const int pt = inputs_[partner_].tick;
    const int gap = pt - tick_;
    if ((pt + partnerTau) - (tick_ + tau) < std::min(gap, 1)) return false;
    return pt + partnerTau <= partnerHiTick_;
}

// v0.4.8. The partner offset that keeps the height exactly is tau * waveRatio_; a whole number of ticks is at least `half a tick` away from it when that is not itself a whole
// number. A query whose partner is within half a tick (both roundings of an odd offset at ratio 1/2, the nearer one of any other ratio) leaves a remainder that no whole tick
// can pay back: with waveLocal on it is judged until the next input of the player, not to the end of the level (THE LEFTOVER HALF TICK in the header).
bool InputSearch::residualLocal(const Query& q) const {
    if (!opt_.waveLocal || opt_.desync || localHorizonTick_ < 0 || q.remove || partner_ == kNoInput || tapPress_ || waveRatio_ == 1.0 || q.tau == 0) return false;
    if (!moveWithPartner(q.tau)) return false;
    const double off = std::fabs(double(shiftOf(q)) - double(q.tau) * waveRatio_);
    return off > 1e-6 && off <= 0.5 + 1e-6;
}

std::vector<int> InputSearch::partnerChoices(int tau) const {
    if (waveRatio_ == 1.0 || partner_ == kNoInput || tapPress_ || tau == 0) return {tau};
    const double s = double(tau) * waveRatio_;                // the partner offset that keeps the height exactly
    const double r = std::round(s);
    std::vector<int> c;
    if (std::fabs(s - r) < 1e-6) c.push_back(int(r));
    else { c.push_back(int(std::floor(s))); c.push_back(int(std::ceil(s))); }
    // the closer one first; at equal distance (a half tick) the one nearer to the recorded tick
    std::stable_sort(c.begin(), c.end(), [&](int a, int b) {
        const double da = std::fabs(double(a) - s), db = std::fabs(double(b) - s);
        if (da != db) return da < db;
        return std::abs(a) < std::abs(b);
    });
    std::vector<int> out;
    for (int v : c) if (partnerFits(tau, v)) out.push_back(v);
    if (std::find(out.begin(), out.end(), tau) == out.end()) out.push_back(tau);   // the equal move of the plain linked model: it is within the reach, and the window can only grow
    return out;
}

Query InputSearch::screenQuery(int tau) const {
    Query q;
    q.tau = tau;
    const int first = partnerChoices(tau).front();
    q.partnerTau = first == tau ? kPartnerSameAsTau : first;
    return q;
}

std::optional<Query> InputSearch::nextVariant(const Query& q, const Outcome& o) const {
    if (q.confirm || q.repeat || q.remove || partner_ == kNoInput) return std::nullopt;
    if (o.pass() || o.verdict == Verdict::Invalid) return std::nullopt;
    const std::vector<int> c = partnerChoices(q.tau);
    if (c.size() < 2) return std::nullopt;
    const int tried = shiftOf(q);
    const auto at = std::find(c.begin(), c.end(), tried);
    if (at == c.end()) return std::nullopt;
    const int pt = inputs_[partner_].tick;
    for (auto it = at + 1; it != c.end(); ++it) {
        // A run that died before either partner click was reached did not get as far as the difference between the two trials (their inputs are the same up to that tick):
        // the other one dies in the same step, so it is not run.
        if (o.verdict == Verdict::Death && o.deathTick >= 0 && pt + tried > o.deathTick && pt + *it > o.deathTick) continue;
        Query r = q;
        r.partnerTau = *it == q.tau ? kPartnerSameAsTau : *it;
        return r;
    }
    return std::nullopt;
}

Query InputSearch::chosenQuery(int tau, bool confirm, bool repeat) const {
    Query q;
    q.tau = tau;
    q.confirm = confirm;
    q.repeat = repeat;
    const auto it = chosen_.find(tau);
    if (it != chosen_.end()) q.partnerTau = it->second;
    if (const auto d = desyncShift_.find(tau); d != desyncShift_.end()) { q.desync = true; q.nextShift = d->second; q.partnerTau = kPartnerSameAsTau; }
    return q;
}

// ---- the desync rule: the downstream survival check ----------------------------------------------------------------------------------------------
int InputSearch::desyncHorizon() const { return after_ == kNoInput ? INT_MAX : inputs_[after_].tick; }

std::optional<std::vector<InputEvent>> InputSearch::desyncInputs(int tau, int shift) const {
    std::vector<InputEvent> v = inputs_;
    v[index_].tick += tau;
    if (tapPress_ && partner_ != kNoInput && tau >= holdTicks_) v[partner_].tick += tau;   // as in the normal trial: the release follows once the press would pass it
    v[next_].tick += shift;
    if (nextIdleRelease_) {
        const size_t rel = pairedRelease(inputs_, next_);
        if (rel != kNoInput && shift >= inputs_[rel].tick - inputs_[next_].tick) v[rel].tick += shift;
    }
    // the inputs of the player keep their order, and nothing that moved leaves the level
    size_t prev = kNoInput;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i].player != inputs_[index_].player) continue;
        if (prev != kNoInput && v[i].tick - v[prev].tick < std::min(inputs_[i].tick - inputs_[prev].tick, 1)) return std::nullopt;
        if (v[i].tick != inputs_[i].tick && (v[i].tick < 0 || v[i].tick > base_.endTick)) return std::nullopt;
        prev = i;
    }
    std::stable_sort(v.begin(), v.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
    return v;
}

// Two runs of one offset differ only from the earlier of the two ticks of NEXT on: a death before both (and not past AFTER) happens in the other run as well.
bool InputSearch::diesTheSame(int tau, int shift) const {
    const auto it = failures_.find(tau);
    if (it == failures_.end()) return false;
    const int nt = inputs_[next_].tick;
    for (const Failure& f : it->second) {
        if (f.deathTick < 0 || f.deathTick > desyncHorizon()) continue;
        if (f.shift == shift || (nt + f.shift > f.deathTick && nt + shift > f.deathTick)) return true;
    }
    return false;
}

void InputSearch::noteFailure(const Query& q, const Outcome& o) {
    if (next_ == kNoInput || o.pass() || o.verdict == Verdict::Invalid) return;
    const int shift = q.desync ? q.nextShift : (moveWithPartner(q.tau) && partner_ == next_ ? shiftOf(q) : 0);
    failures_[q.tau].push_back({shift, o.verdict == Verdict::Death ? o.deathTick : -1});
}

std::optional<Query> InputSearch::nextDesyncQuery() {
    while (checkPos_ < checkQueue_.size()) {
        const int shift = checkQueue_[checkPos_++];
        if (diesTheSame(checkTau_, shift) || !desyncInputs(checkTau_, shift)) continue;
        Query q;
        q.tau = checkTau_;
        q.desync = true;
        q.nextShift = shift;
        return q;
    }
    return std::nullopt;
}

bool InputSearch::beginDesyncCheck(int tau) {
    if (next_ == kNoInput || tau == 0) return false;
    checkTau_ = tau;
    checkPos_ = 0;
    checkQueue_.clear();
    auto add = [&](int s) { if (std::find(checkQueue_.begin(), checkQueue_.end(), s) == checkQueue_.end()) checkQueue_.push_back(s); };
    // a move whose run already got past AFTER goes first: the check will confirm it (it still runs, because a death says nothing about the route)
    if (const auto it = failures_.find(tau); it != failures_.end())
        for (const Failure& f : it->second) if (f.deathTick > desyncHorizon()) add(f.shift);
    if (partner_ == next_) for (int s : partnerChoices(tau)) add(s);
    add(0);
    add(tau);
    for (int k = 1; k <= opt_.desyncRange; k++) { add(-k); add(k); }
    const auto q = nextDesyncQuery();
    if (!q) return false;
    pending_ = *q;
    return true;
}

void InputSearch::acceptDesync(const Query& q, const Outcome& o) {
    SampleRec& s = samples_[q.tau];
    s.verdict = Verdict::Pass;
    s.proof = o.proof;
    s.deathTick = -1;
    s.routeIndex = -1;
    s.flags |= SampleFlag::Desync;
    s.partnerTau = q.nextShift == q.tau ? kPartnerAsTau : int16_t(q.nextShift);
    screen_[q.tau] = o;
    confirm_[q.tau] = o;
    confirmed_.insert(q.tau);
    demoted_.erase(q.tau);
    killers_.erase(q.tau);
    desyncShift_[q.tau] = q.nextShift;
    pass_.add(q.tau);
}

std::vector<InputEvent> InputSearch::trialInputs(const Query& q) const {
    if (q.remove) return removedInputs(inputs_, index_);
    if (q.desync) return *desyncInputs(q.tau, q.nextShift);        // only queries whose list is possible are made
    return moveWithPartner(q.tau) ? movedLinkedInputs(inputs_, index_, partner_, q.tau, shiftOf(q)) : movedInputs(inputs_, index_, q.tau);
}

int InputSearch::lastChanged(int tau) const {
    return moveWithPartner(tau) ? lastChangedTickLinked(inputs_, index_, partner_, tau) : lastChangedTick(inputs_, index_, tau);
}
int InputSearch::lastChanged(const Query& q) const {
    if (q.desync) {
        int last = lastChangedTick(inputs_, index_, q.tau);
        if (tapPress_ && partner_ != kNoInput && q.tau >= holdTicks_) last = std::max(last, lastChangedTick(inputs_, partner_, q.tau));
        if (q.nextShift) last = std::max(last, lastChangedTick(inputs_, next_, q.nextShift));
        return last;
    }
    return moveWithPartner(q.tau) ? lastChangedTickLinked(inputs_, index_, partner_, q.tau, shiftOf(q)) : lastChangedTick(inputs_, index_, q.tau);
}

JudgeContext InputSearch::context(const Query& q) const {
    JudgeContext cx;
    cx.base = &base_;
    cx.lastChangedTick = q.remove ? lastChangedTickOfRemoval(inputs_, index_) : lastChanged(q);
    cx.physAt = (!q.remove && isPress_ && opt_.physics) ? tick_ + q.tau + 1 : -1;
    return cx;
}

// The first tick at which a trial's input list can differ from the baseline's: walk both lists (both in tick order) to the first position where they differ; before the
// smaller of the two ticks there, both lists apply the same inputs. Capped at the end tick of the baseline (the end of the level is always looked for from there on).
int InputSearch::prefixSafeTick(const std::vector<InputEvent>& list) const {
    if (!sameAsBaselineInputs_ || base_.route.empty()) return 0;
    const std::vector<InputEvent>& b = inputs_;
    size_t i = 0;
    while (i < b.size() && i < list.size() && b[i].tick == list[i].tick && b[i].player == list[i].player && b[i].edge == list[i].edge && b[i].seq == list[i].seq) i++;
    long long first = INT_MAX;
    if (i < b.size()) first = std::min<long long>(first, b[i].tick);
    if (i < list.size()) first = std::min<long long>(first, list[i].tick);
    if (base_.endTick > 0) first = std::min<long long>(first, base_.endTick);
    return int(std::max<long long>(0, std::min<long long>(first, INT_MAX)));
}

void InputSearch::fillRequest(TrialRequest& rq, const Query& q, const std::vector<InputEvent>& list) const {
    rq.inputs = &list;
    rq.startTick = 0;
    rq.prefixSafeUntilTick = prefixSafeTick(list);
    rq.prefixRoute = rq.prefixSafeUntilTick > 0 ? &base_.route : nullptr;
    rq.hardLimitTick = opt_.hardLimitTick;
    rq.wantTrace = false;
    rq.physFrom = rq.physTo = -1;
    if (q.remove) {
        // The window must be completely simulated before any early stop: it covers the press at every tested offset and one tick after it.
        const int last = lastChangedTickOfRemoval(inputs_, index_);
        rq.physFrom = std::max(0, tick_ + reachEarly_);
        rq.physTo = tick_ + std::max(reachLate_, strictReachLate_) + 1;      // also far enough to tell when a press that waits in the buffer acts (it is then measured alone)
        rq.toCompletion = false;
        rq.horizonTick = int(std::min<long long>(std::max<long long>((long long)last + opt_.screenHorizon, (long long)rq.physTo + 1), opt_.hardLimitTick));
        rq.rejoinAfterTick = std::max(last + 1, rq.physTo + 1);
        rq.rejoinTicks = opt_.rejoinTicks;
        rq.baselineHashes = &base_.hashes;
        rq.tag = "input " + std::to_string(index_) + " without the click";
        return;
    }
    const int last = lastChanged(q);
    if (isPress_ && opt_.physics) rq.physFrom = rq.physTo = tick_ + q.tau + 1;
    if (q.desync && after_ != kNoInput) {
        rq.toCompletion = false;
        const long long h = std::max<long long>((long long)desyncHorizon(), std::max<long long>((long long)last + 1, (long long)rq.physTo + 1));
        rq.horizonTick = int(std::min<long long>(h, opt_.hardLimitTick));
        rq.rejoinAfterTick = -1;
        rq.baselineHashes = nullptr;
    } else if (q.desync) {
        rq.toCompletion = true;
        rq.horizonTick = INT_MAX;
        rq.rejoinAfterTick = -1;
        rq.baselineHashes = nullptr;
    } else if (residualLocal(q)) {
        // The run is the decision: follow it through its own click, the partner and the stretch up to the next click of the player, and no further (no early stop, no rejoin:
        // the state is never the baseline's again). It stays at least one tick past the last moved input and past the tick at which the press's physics is compared.
        rq.toCompletion = false;
        const long long h = std::max<long long>((long long)localHorizonTick_, std::max<long long>((long long)last + 1, (long long)rq.physTo + 1));
        rq.horizonTick = int(std::min<long long>(h, opt_.hardLimitTick));
        rq.rejoinAfterTick = -1;
        rq.baselineHashes = nullptr;
    } else if (q.confirm) {
        rq.toCompletion = true;
        rq.horizonTick = INT_MAX;
        rq.rejoinAfterTick = -1;
        rq.baselineHashes = nullptr;
    } else {
        rq.toCompletion = false;
        const long long h = (long long)last + opt_.screenHorizon;
        rq.horizonTick = int(std::min<long long>(h, opt_.hardLimitTick));
        rq.rejoinAfterTick = last + 1;
        rq.rejoinTicks = opt_.rejoinTicks;
        rq.baselineHashes = &base_.hashes;
    }
    rq.tag = "input " + std::to_string(index_) + " tau " + std::to_string(q.tau) + (q.partnerTau != kPartnerSameAsTau ? " partner " + std::to_string(q.partnerTau) : std::string()) +
             (q.desync ? " desync check, next " + std::to_string(q.nextShift) : std::string()) + (q.confirm ? " confirm" : q.repeat ? " repeat" : "");
}

// ---- driving -----------------------------------------------------------------------------------------------------------------------------------
std::optional<Query> InputSearch::next() {
    if (pending_) return pending_;
    for (;;) {
        switch (phase_) {
            case Phase::Remove:
                if (!removal_.done) { pending_ = Query{0, false, false, true}; return pending_; }
                phase_ = Phase::Scan;
                break;
            case Phase::Scan:
                if (scanPos_ < scanQueue_.size()) { pending_ = screenQuery(scanQueue_[scanPos_++]); return pending_; }
                // the scan is complete: decide which sides are extended
                for (int s = 0; s < 2; s++) {
                    const int outer = s == 0 ? scanLo_ : scanHi_;
                    const int step = s == 0 ? -1 : 1;
                    const int cand = outer + step;
                    const bool inReach = s == 0 ? cand >= reachEarly_ : cand <= reachLate_;
                    auto it = screen_.find(outer);
                    ext_[s].active = outer != 0 && inReach && it != screen_.end() && it->second.pass();
                    ext_[s].next = cand;
                }
                phase_ = Phase::Extend;
                break;
            case Phase::Extend:
                for (int s = 0; s < 2; s++)
                    if (ext_[s].active) { pending_ = screenQuery(ext_[s].next); return pending_; }
                phase_ = Phase::Confirm;
                break;
            case Phase::Confirm:
                if (opt_.horizon != HorizonPolicy::Screen)
                    if (auto t = nextConfirm()) { pending_ = chosenQuery(*t, true, false); return pending_; }
                buildRepeatQueue();
                phase_ = Phase::Repeat;
                break;
            case Phase::Repeat:
                if (repeatPos_ < repeatQueue_.size()) { pending_ = repeatQueue_[repeatPos_++]; return pending_; }
                phase_ = Phase::Done;
                break;
            case Phase::Done:
                return std::nullopt;
        }
    }
}

void InputSearch::recordScreen(const Query& q, const Outcome& o) {
    const int tau = q.tau;
    screen_[tau] = o;
    SampleRec s;
    s.tau = int16_t(tau);
    s.verdict = o.verdict;
    s.proof = o.proof;
    s.deathTick = o.deathTick;
    s.routeIndex = o.routeIndex;
    const int shift = shiftOf(q);
    s.partnerTau = shift == tau ? kPartnerAsTau : int16_t(shift);     // only a partner that moved by its own offset (the wave rule) is written down
    chosen_[tau] = q.partnerTau;
    samples_[tau] = s;
    // an earlier partner offset of the same click offset may have died where a later one passes: only the run that decided the sample says what killed it
    if (o.verdict == Verdict::Death && !o.killer.empty()) killers_[tau] = o.killer; else killers_.erase(tau);
    if (o.pass()) pass_.add(tau);
    else if (o.verdict == Verdict::Invalid) { unknown_ = true; if (unknownWhy_.empty()) unknownWhy_ = "a trial could not be judged: " + o.note; }
}

void InputSearch::advanceExtension(int tau, const Outcome& o) {
    const int s = tau < 0 ? 0 : 1;
    if (!ext_[s].active || ext_[s].next != tau) return;
    if (!o.pass()) { ext_[s].active = false; return; }
    const int cand = tau + (s == 0 ? -1 : 1);
    const bool inReach = s == 0 ? cand >= reachEarly_ : cand <= reachLate_;
    if (inReach) ext_[s].next = cand; else ext_[s].active = false;
}

void InputSearch::feedRemoval(const TrialReport& rep) {
    trials_++;
    pending_.reset();
    removal_.done = true;
    removal_.valid = rep.end != Termination::Invalid && rep.end != Termination::Aborted;
    removal_.from = rep.physFrom;
    removal_.hashes = rep.physHashes;
    removal_.end = rep.end;
    removal_.deathTick = rep.deathTick;
    standAloneIfBuffered();
}

void InputSearch::feed(const Query& q, const Outcome& o) {
    trials_++;
    pending_.reset();
    RunRec run;
    run.tau = q.tau;
    if (q.desync) run.partnerShift = q.nextShift;
    else if (moveWithPartner(q.tau)) run.partnerShift = shiftOf(q);
    run.kind = q.repeat ? RunKind::Repeat : q.desync ? RunKind::Desync : q.confirm ? RunKind::Confirm : RunKind::Search;
    run.verdict = o.verdict;
    run.proof = o.proof;
    if (o.verdict == Verdict::Death) run.deathTick = o.deathTick;
    runs_.push_back(run);
    if (q.repeat) {
        const Outcome& before = q.confirm ? confirm_[q.tau] : screen_[q.tau];
        if (!before.sameAs(o)) unstable_ = true;
        samples_[q.tau].flags |= SampleFlag::Repeated;
        return;
    }
    if (q.desync) {
        if (o.pass()) acceptDesync(q, o);
        else if (o.verdict == Verdict::Invalid) { unknown_ = true; if (unknownWhy_.empty()) unknownWhy_ = "a downstream survival check could not be judged: " + o.note; }
        else {
            noteFailure(q, o);
            if (const auto again = nextDesyncQuery()) { pending_ = *again; return; }
        }
        if (phase_ == Phase::Extend) advanceExtension(q.tau, screen_[q.tau]);
        return;
    }
    if (q.confirm) {
        confirm_[q.tau] = o;
        confirmed_.insert(q.tau);
        SampleRec& s = samples_[q.tau];
        if (o.pass()) { s.flags |= SampleFlag::Confirmed; s.proof = PassProof::Completed; }
        else if (o.verdict == Verdict::Invalid) { unknown_ = true; if (unknownWhy_.empty()) unknownWhy_ = "a confirming run could not be judged: " + o.note; }
        else {   // the screening run called it a pass, the run to the end of the level did not
            pass_.remove(q.tau);
            demoted_.insert(q.tau);
            screenFalsePasses_++;
            s.verdict = o.verdict; s.proof = PassProof::None; s.deathTick = o.deathTick; s.routeIndex = o.routeIndex;
            if (o.verdict == Verdict::Death && !o.killer.empty()) killers_[q.tau] = o.killer;
            s.flags |= SampleFlag::ScreenFalsePass;
            noteFailure(q, o);
            beginDesyncCheck(q.tau);       // the later ticks of the recording no longer work: does the click itself still survive?
        }
        return;
    }
    recordScreen(q, o);
    noteFailure(q, o);
    // v0.4.8: a local run IS the decision (it was made with the horizon it will be judged by), so a pass needs no confirming run to the end of the level
    if (residualLocal(q) && o.pass()) { localTaus_.insert(q.tau); confirm_[q.tau] = o; confirmed_.insert(q.tau); }
    // the wave rule: the same offset again with the partner's next move, until one passes or none can differ
    if (const auto again = nextVariant(q, o)) { pending_ = *again; return; }
    if (!o.pass() && o.verdict != Verdict::Invalid && beginDesyncCheck(q.tau)) return;
    if (phase_ == Phase::Extend) advanceExtension(q.tau, o);
}

std::optional<int> InputSearch::nextConfirm() const {
    std::set<int> cand;
    for (const auto& p : pass_.pieces()) {
        const bool all = opt_.horizon == HorizonPolicy::Thorough || p.ticks() <= opt_.confirmSmall || (next_ != kNoInput && p.ticks() <= kDesyncLabelTicks);
        if (all) for (int t = p.lo; t <= p.hi; t++) cand.insert(t);
        else { cand.insert(p.lo); cand.insert(p.hi); }
    }
    for (int t : cand) if (!confirmed_.count(t)) return t;
    return std::nullopt;
}

void InputSearch::buildRepeatQueue() {
    repeatQueue_.clear();
    repeatPos_ = 0;
    if (opt_.repeats <= 0) return;
    std::set<int> taus;
    for (const auto& p : pass_.pieces()) {
        // each edge pass with the sample just outside it (explicitly paired: for a piece of one tick lo == hi, so the side cannot be inferred from the value)
        for (const auto& [edge, outside] : {std::pair<int, int>{p.lo, p.lo - 1}, std::pair<int, int>{p.hi, p.hi + 1}}) {
            taus.insert(edge);
            auto it = samples_.find(outside);
            if (it != samples_.end() && !pass_.contains(outside) && it->second.verdict != Verdict::Invalid) taus.insert(outside);
        }
    }
    taus.erase(0);                                   // the baseline was replayed N times by the baseline gate
    for (int t : taus) {
        // repeat the kind of run that DECIDED this sample: a demoted sample was decided by a run to the end, everything else by a screening run
        const bool asConfirm = demoted_.count(t) != 0;
        for (int r = 0; r < opt_.repeats; r++) repeatQueue_.push_back(chosenQuery(t, asConfirm, true));
    }
}

// ---- the record --------------------------------------------------------------------------------------------------------------------------------
InputSearch::NoneState InputSearch::noneAt(int t, uint64_t& v) const {
    const int idx = t - removal_.from;
    if (removal_.from >= 0 && idx >= 0 && size_t(idx) < removal_.hashes.size()) { v = removal_.hashes[size_t(idx)]; return NoneState::Value; }
    // The run without the click died in tick t-1: a run that is still alive at the start of tick t has certainly been changed by the click.
    if (removal_.end == Termination::Died && t == removal_.deathTick + 1) return NoneState::Dead;
    return NoneState::Unknown;
}

// When does the recorded press act (see rawWindow)? -1 when it cannot be told, and `why` says why.
int InputSearch::actionOffset(int reachLate, std::string& why) const {
    for (int t = tick_ + 1; t <= tick_ + std::max(0, reachLate) + 1; t++) {
        uint64_t none = 0;
        const NoneState ns = noneAt(t, none);
        if (ns == NoneState::Unknown) { why = "the comparison run without this click did not reach tick " + std::to_string(t); return -1; }
        const bool differs = ns == NoneState::Dead || (size_t(t) < base_.physHashes.size() && base_.physHashes[size_t(t)] != none);
        if (differs) return t - 1 - tick_;
    }
    why = "the recorded press does not change the physics within the tested range, so its action time is unknown";
    return -1;
}

// Linked model: a press that WAITS in the buffer is measured on its own. The run without the click tells when the recorded press acts; when that is later than
// its recorded tick, moving the press together with its release would change how long it is held after it acts (and the place where it acts can lie beyond what
// the pair may move, with the next click in the way), so the raw window of such a press could not be anchored. Alone it is exactly the strict measurement.
void InputSearch::standAloneIfBuffered() {
    if (partner_ == kNoInput || !isPress_ || !opt_.physics || !removal_.valid) return;
    std::string why;
    const int origin = actionOffset(strictReachLate_, why);
    if (origin <= 0) return;                                       // acts at once (the usual case), or cannot be told: stays linked
    partner_ = kNoInput;
    bufferedOrigin_ = origin;
    setupLimits();
}

// The raw window: presses that ACT IMMEDIATELY, counted from the tick at which the recorded press acts.
//   A press at tick p acts at p iff the physical state at the start of tick p+1 differs from the same run with the click removed.
//   (Before p the two runs are identical. The held-button flag is not part of the physics hash, so merely holding does not count as an effect.)
//   A press that waits - hold-to-rejump, an orb zone it has not reached yet - has the same physics as the run without the click until it acts, so
//   it is not immediate: it widens the effective window but not the raw one. A press that acted and whose run only LATER merges with another
//   run is still immediate, which is why this is decided by a comparison with the click removed and not by comparing runs with each other.
void InputSearch::rawWindow(WindowRecord& w) const {
    if (!isPress_) { w.raw = w.effective; w.rawBasis = RawBasis::NotApplicable; w.rawOrigin = 0; return; }
    w.rawBasis = RawBasis::Unresolved;
    w.raw = IntervalSet{};
    w.rawOrigin = 0;
    if (!opt_.physics) { w.note = "the simulator does not report the physics hash, so presses that wait cannot be told from presses that act"; return; }
    if (!removal_.done || !removal_.valid) { w.note = "the comparison run without this click could not be used"; return; }

    // when does the recorded press act? the first tick after it at which the baseline's physics differs from the run without the click
    std::string why;
    const int origin = actionOffset(reachLate_, why);
    if (origin < 0) { w.note = why; return; }

    IntervalSet raw;
    for (const auto& piece : w.effective.pieces()) {
        for (int tau = piece.lo; tau <= piece.hi; tau++) {
            auto it = screen_.find(tau);
            const Outcome* o = it != screen_.end() ? &it->second : nullptr;
            if (!o || !o->havePhys) { w.note = "a passing run did not report its physics"; return; }
            uint64_t none = 0;
            const NoneState ns = noneAt(tick_ + tau + 1, none);
            if (ns == NoneState::Unknown) { w.note = "the comparison run without this click did not reach tick " + std::to_string(tick_ + tau + 1); return; }
            const bool immediate = ns == NoneState::Dead || o->phys != none;
            if (immediate) raw.add(tau - origin);
        }
    }
    if (!raw.contains(0)) { w.note = "the press at the action time (offset " + std::to_string(origin) + ") was not tested or did not pass"; return; }
    w.raw = raw;
    w.rawOrigin = origin;
    w.rawBasis = RawBasis::Counterfactual;
}

WindowRecord InputSearch::record(const char* cutOffReason) const {
    WindowRecord w;
    const InputEvent& e = inputs_[index_];
    w.input = uint32_t(index_);
    w.player = e.player;
    w.edge = e.edge;
    w.tick = e.tick;
    w.seq = e.seq;
    w.progress = base_.endTick > 0 ? float(double(e.tick) / double(base_.endTick)) : 0.f;
    // a tap press is measured alone (its release follows only once it would pass it): it is not "linked", the tap rule is what the result says about it
    w.linked = partner_ != kNoInput && !tapPress_;
    w.partnerTick = w.linked ? inputs_[partner_].tick : -1;
    w.effective = pass_;
    w.trials = trials_;
    w.screenFalsePasses = screenFalsePasses_;
    w.resolution = 1;
    w.toCompletion = opt_.horizon != HorizonPolicy::Screen;
    w.screenHorizon = opt_.screenHorizon;
    // v0.4.8: an edge of the window that was decided by a local run was not confirmed to the end of the level; the horizon it was followed to is the next click of the player
    for (const auto& p : pass_.pieces())
        if (localTaus_.count(p.lo) || localTaus_.count(p.hi)) {
            w.toCompletion = false;
            w.screenHorizon = std::max(0, localHorizonTick_ - inputs_[partner_].tick);
        }
    for (const auto& p : pass_.pieces())
        if (desyncShift_.count(p.lo) || desyncShift_.count(p.hi)) {
            w.toCompletion = false;
            if (after_ != kNoInput) w.screenHorizon = std::max(0, desyncHorizon() - inputs_[next_].tick);
        }
    if (!desyncShift_.empty()) w.desyncNextTick = inputs_[next_].tick;
    for (const auto& [t, s] : samples_) w.samples.push_back(s);
    w.runs = runs_;
    int lo = 0, hi = 0;
    for (const auto& [t, s] : samples_) { lo = std::min(lo, t); hi = std::max(hi, t); (void)s; }
    w.rangeLo = lo;
    w.rangeHi = hi;
    rawWindow(w);
    if (waveRatio_ != 1.0 && partner_ != kNoInput) {
        char b[160];
        std::snprintf(b, sizeof b, "wave rule: this turn is %.3g of the size of the next one, so the next click was moved by %.3g x the offset (both roundings, then the equal move)", waveRatio_, waveRatio_);
        w.note = w.note.empty() ? std::string(b) : w.note + "; " + b;
    }
    if (!localTaus_.empty()) {
        std::string ts;
        for (int t : localTaus_) if (pass_.contains(t)) ts += (ts.empty() ? "" : ", ") + std::string(t > 0 ? "+" : "") + std::to_string(t);
        if (!ts.empty()) {
            const std::string why = "wave rule: the offsets " + ts + " leave half a tick of height that no whole tick can pay back, so they were judged until the next click of the player (tick " +
                                    std::to_string(localHorizonTick_) + "), not to the end of the level";
            w.note = w.note.empty() ? why : w.note + "; " + why;
        }
    }
    if (!desyncShift_.empty()) {
        std::string ts;
        for (const auto& [t, shift] : desyncShift_) {
            const int nt = inputs_[next_].tick;
            ts += (ts.empty() ? "" : ", ") + std::to_string(tick_ + t) + (shift ? " (next click " + std::to_string(nt) + " -> " + std::to_string(nt + shift) + ")" : " (next click as recorded)");
        }
        const std::string why = "desync ticks, counted: " + ts + "; each survives this click and the next one, but the recording does not hold after it";
        w.note = w.note.empty() ? why : w.note + "; " + why;
    }
    if (bufferedOrigin_ > 0) {
        const std::string why = "the press waits " + std::to_string(bufferedOrigin_) + " ticks in the buffer (it acts at tick " + std::to_string(tick_ + bufferedOrigin_) +
                                "), so it was measured on its own, as in the strict model";
        w.note = w.note.empty() ? why : w.note + "; " + why;
    }

    // how each primary edge ends
    const auto primary = pass_.pieceContaining(0);
    auto sideEnd = [&](int beyond, Limit untestedLimit, bool& unresolved) -> Limit {
        auto it = samples_.find(beyond);
        if (it == samples_.end()) return untestedLimit;                       // never tested: the search stopped here for this reason
        if (it->second.verdict == Verdict::Invalid) { unresolved = true; return Limit::None; }
        return Limit::None;                                                   // tested and failed: an edge was found
    };
    bool unresolved = false;
    if (primary) {
        w.limitEarly = sideEnd(primary->lo - 1, limitEarly_, unresolved);
        w.limitLate = sideEnd(primary->hi + 1, limitLate_, unresolved);
    }
    // the total passing time is exact when no piece touches a limit
    w.totalExact = true;
    for (const auto& p : pass_.pieces()) {
        bool u = false;
        if (sideEnd(p.lo - 1, limitEarly_, u) != Limit::None || sideEnd(p.hi + 1, limitLate_, u) != Limit::None || u) w.totalExact = false;
    }

    if (cutOffReason) { w.status = Status::Unknown; w.note = cutOffReason; w.totalExact = false; return w; }
    if (unstable_) { w.status = Status::Unstable; w.note = "repeating the same trial gave a different answer"; return w; }
    if (unknown_ || unresolved) { w.status = Status::Unknown; w.note = unknownWhy_.empty() ? "an edge could not be judged" : unknownWhy_; return w; }
    w.status = (w.limitEarly != Limit::None || w.limitLate != Limit::None) ? Status::AtLeast : Status::Exact;
    // What ended the primary window on each side, when the simulator says what killed the player (the object and where): the one fact about an edge that the numbers
    // do not show, and the first thing to look at when the real game disagrees with an edge. It goes into the note, so every export carries it.
    if (primary && !killers_.empty()) {
        auto said = [&](int tau, const char* side) -> std::string {
            const auto it = killers_.find(tau);   // only a sample that died is in killers_, and a death is never overturned
            if (it == killers_.end()) return {};
            return std::string(side) + " edge (offset " + (tau > 0 ? "+" : "") + std::to_string(tau) + "): " + it->second;
        };
        for (const std::string& t : {said(primary->lo - 1, "early"), said(primary->hi + 1, "late")})
            if (!t.empty()) w.note += (w.note.empty() ? "" : "; ") + t;
    }
    return w;
}

}  // namespace gdfwr::fw
