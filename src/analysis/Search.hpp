// The per-input window search. It is a pure state machine: it hands out the next trial to run (`next()`), is told how the trial was judged
// (`feed()`), and at the end produces a WindowRecord. It never runs the game and never decides a pass or a fail itself.
//
// What it does, in order (design plan, "Searching one window"):
//   0. REMOVE   (presses) one run WITHOUT this click records the physical state around the press: the "nothing happened" world.
//   1. SCAN     every whole tick in [-scanRange, +scanRange] that does not cross a neighbouring input is tested. It NEVER stops at the first
//               failure, so passing islands are found.
//   2. EXTEND   a side whose outermost sample passes is extended, tick by tick, until a failure, a neighbour, the level start/end or `extendMax`.
//   3. CONFIRM  the samples that decide the window (the outermost pass of every piece, and every sample of a piece of confirmSmall ticks or fewer;
//               all passes when thorough) are re-run to the END OF THE LEVEL with no early stop. A screening pass that fails here is demoted.
//   4. REPEAT   both samples of every edge are run again; a different answer makes the window Unstable.
// The raw window is then derived by a counterfactual: a press acts immediately iff the physical state one tick after it differs from the run
// without the click. Presses that wait (hold-to-rejump, orb buffering) do not; they widen the effective window only.
// Nothing outside the searched range is claimed: a passing island further out than the range can be missed, and the record says what range was tested.
//
// WHICH INPUTS MOVE (SearchOptions::model):
//   Strict  exactly ONE input moves by tau; every other input stays at its recorded tick. This is the rule of 0.4.0.
//   Linked  the input AND the next input of the same player move by the same tau (a press with its release, a release with the next press), so the
//           hold or the gap between the two keeps its length. Why: in a mode whose position is the integral of the inputs (the wave, the ship ...) a
//           single moved edge leaves a lasting offset of about 2 * tau for the rest of the level while every later input stays where it was recorded.
//           The window of a click then shrinks to what the TIGHTEST place later in the level allows (the "suffix minimum" of the 0.4.0 reports: 1, 1, 1,
//           ... 2, 5, 10, 12), however much room the click itself has. Moving the pair together restores the recorded path after the second input, so
//           the window is what THIS click allows. The last input of a player has no partner and is measured strictly.
//           Two exceptions, both recorded (WindowRecord::linked is false and the note says why): the last input of a player, and a PRESS THAT WAITS IN THE
//           BUFFER (it acts N > 0 ticks after its recorded tick: a jump held through the landing, an orb it has not reached yet). Moving such a press
//           together with its release would change how long the click is really held after it acts, and the position where it acts could lie beyond what
//           the pair may move (the next click is in the way), so its raw window could not be anchored. It is measured on its own, as in 0.4.0. That is
//           decided after the comparison run without the click, because only that run tells when the press acts.
// Neither rule is "the" window: each is a definition, and the result records which one was used.
//
// THE WAVE RULE (v0.4.6; SearchOptions::waveInputs, EngineOptions::waveRule; only with the Linked model). In the wave the height is the integral of the clicks: it climbs one
// slope while the button is down and falls one slope while it is up. A click that is moved by tau therefore leaves the wave tau * (the size of the turn it makes) too high or
// too low, until another click pays it back. The size of a turn is the change of the vertical speed at the click: from one slope to the other it is TWO slopes (up -> down,
// down -> up), but a turn that leaves or enters a FLAT stretch (the first press from the ground, a press that leaves a floor or ceiling, the release that ends in one) is ONE.
// The linked model moves the partner by the same tau, which pays the offset back exactly only when both turns have the same size. A press from flat ground (size 1) paired
// with its release (size 2) is not like that: moving both by 1 tick leaves the wave one tick of height away from the recorded path for the rest of the level, so every window
// of such a press was read as narrow as the tightest place later in the level (and it changed with the recorded tick: 1 for a press at tick 37, 2 for one at tick 36, 3 in
// truth). The wave rule moves the partner by tau * (this turn / the partner's turn) instead, which keeps the height. The sizes are read from the baseline (the vertical
// speed before and after each click). The ratio is rarely a whole number of ticks, so BOTH roundings are tried, and the equal move of the plain linked model is tried last:
// an offset passes when ANY of them passes, so the window can only grow. A pass is still a real run to the end of the level: the rule only chooses which runs to make.
// Turns of equal size (every click between two slopes) have ratio 1 and are measured exactly as before.
//
// v0.4.15: THE SIZE OF THE WAVE. The recorded vertical speed does not include the mini size (measured: a mini wave has the same speed value as a normal one and moves twice as
// far per tick). So the ratio also uses how far the wave really moved per unit of speed around each click, read from the baseline's positions; only a factor of two is applied.
//
// THE LEFTOVER HALF TICK (v0.4.8; SearchOptions::waveLocal, EngineOptions::waveLocal; with the wave rule). The ratio of a flat turn to a slope turn is one half, so for an ODD
// offset no whole number of ticks keeps the height: both roundings leave the wave exactly one slope too high or too low, and no later click made of whole ticks can pay that
// back either (every later turn is two slopes, so the error stays an odd number of slopes). Until 0.4.7 such a run still had to reach the end of the level, so the click read
// as narrow as the TIGHTEST place far later in the level: the same first press read 3 in a level cut after its release and 1 in the full level (it died at tick 101, at the third
// click, which has about one slope of room). That is the contamination the linked model was made to remove. With waveLocal on, a run whose partner offset is within HALF a tick
// of the partner offset that keeps the height exactly is judged until the NEXT input of the same player has acted (the click that follows the pair): it has to survive its own
// click, the stretch to the partner, and the stretch up to the next click; what happens from that click on is that click's window, measured at its own place. Such a pass has
// PassProof::Local and no confirming run (the run IS the decision); the window says which offsets were judged this way (WindowRecord::note) and does not claim that its edges
// were confirmed to the end of the level when one of them is such an offset. Offsets that keep the height exactly, the equal move (when it is further than half a tick
// off) and every click of equal turns are unchanged: they are real runs to the end. A click with no next input of its player is judged to the end of the level, as before.
//
// THE TAP RULE (SearchOptions::tapPresses; the Engine fills it from the route when EngineOptions::tapRule is on): a press that is applied in a TAP mode (cube, ufo, ball,
// spider, swing: isTapMode) is measured by moving THAT PRESS ALONE, whichever model is set. In a tap mode the release does not take part in what a click needs (it does
// nothing), so nothing is gained by moving it along, and in the linked model it would even tie the click to the NEXT press, whose tightness would then read as the window
// of this click. The release of a tap is not measured at all (the Engine leaves it out and the result lists it in ResultStore::tapSeqs). One thing is forced by the order of
// the inputs: a press cannot pass its own release (that would be another macro). From the offset at which it would (tau >= the hold) the release is moved along with it
// by the same amount, so the window is not cut off at the release. Everything else (the neighbours, the buffer exception, the confirmation runs) works as before.
//
// THE DESYNC RULE (v0.4.16; SearchOptions::desync, EngineOptions::desyncRule): the DOWNSTREAM SURVIVAL CHECK, in every mode. Moving a tick can leave the run a little off the
// recorded one, so that LATER recorded ticks stop working although the moved click itself survives. Such an offset is not a failure of this click. With the rule on, an offset
// that fails the normal search (or passes screening and fails the run to the end) is checked again:
//   NEXT   = the next input of the same player that does something (the release of a tap press does nothing and is skipped)
//   AFTER  = the one after NEXT
// The offset is a DESYNC TICK when, for NEXT as recorded or moved by a few ticks (the normal search's own moves, 0, the offset, and -desyncRange .. +desyncRange), the run is
// alive and on route up to and including the tick of AFTER (to the end of the level when there is no AFTER). It counts in the window like any passing offset, and its sample
// carries SampleFlag::Desync and the move of NEXT (partnerTau). A death before NEXT can matter fails the offset without further runs. What happens after AFTER belongs to
// later windows and is not looked at, so a desync tick does NOT say that the rest of the recording still works. This rule supersedes THE LEFTOVER HALF TICK: every offset is
// first run the normal way, and the local check is the same horizon for every mode. So that clean and desync ticks are told apart, every pass of a piece of up to
// kDesyncLabelTicks ticks is confirmed to the end of the level (unless HorizonPolicy::Screen).
#pragma once
#include <climits>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "Result.hpp"

namespace gdfwr::fw {

enum class HorizonPolicy : uint8_t { Screen = 0, ConfirmEdges = 1, Thorough = 2 };
const char* horizonPolicyName(HorizonPolicy p);


struct SearchOptions {
    int scanRange = 12;
    int extendMax = 60;
    int screenHorizon = 480;      // ticks past the last changed input for screening runs (2 s at 240 TPS)
    int rejoinTicks = 60;         // how long the state must equal the baseline's before a screening run may stop
    HorizonPolicy horizon = HorizonPolicy::ConfirmEdges;
    int confirmSmall = 4;         // every sample of a piece this small (or smaller) is confirmed to completion
    int repeats = 1;              // extra identical runs of both samples of every edge
    int hardLimitTick = INT_MAX;
    bool physics = false;         // the simulator reports the physics hash (raw windows can be resolved)
    // The library default is the rule of 0.4.0 (what every older test and result means); the mod asks for Linked through the setting "fw-window-model".
    WindowModel model = WindowModel::Strict;
    std::vector<uint32_t> noPartner;   // inputs (by seq) that never move along with another input: the synthetic last release of a macro that ends while holding
    std::vector<uint32_t> tapPresses;  // presses (by seq) that are applied in a tap mode: each is measured alone, its release only moves along once the press would pass it
    std::vector<uint32_t> waveInputs;  // inputs (by seq) that are applied in the wave: a pair of them is moved by the wave rule (see above). Empty = the rule is off.
    bool waveLocal = false;            // v0.4.8: with the wave rule, an offset that leaves only half a tick of height unpaid is judged until the next click of the player (see THE LEFTOVER HALF TICK)
    bool desync = false;               // v0.4.16: the desync rule (see above)
    int desyncRange = 3;               // how far the next input may be moved by the downstream survival check, either way
    std::vector<uint32_t> idlePresses; // desync rule: presses (by seq) in a tap mode, whose release does nothing downstream (tapPresses count too)
};

// Pieces of up to this many ticks have every pass confirmed when the desync rule is on (the same size up to which a ring is drawn).
inline constexpr int kDesyncLabelTicks = 24;

// Query::partnerTau when the partner moves by the same offset as the click (the linked model of 0.4.1; every query that the wave rule does not touch).
inline constexpr int kPartnerSameAsTau = INT_MIN;
struct Query {
    int tau = 0;
    bool confirm = false;         // run to the end of the level, no early stop
    bool repeat = false;          // an identical re-run (stability)
    bool remove = false;          // the comparison run without this click
    int partnerTau = kPartnerSameAsTau;   // linked model: how far the PARTNER moves in this trial (the wave rule moves it by its own offset)
    bool desync = false;          // a downstream survival check: the input moves by tau, the NEXT input by nextShift
    int nextShift = 0;
};

// The input list of a trial in which input `index` is moved by `tau` ticks. Order = tick order; inputs on the same tick keep the baseline's order.
std::vector<InputEvent> movedInputs(const std::vector<InputEvent>& base, size_t index, int tau);
// The input list with the click of `index` removed: that input and, for a press, the next input of the same player when it is a release.
std::vector<InputEvent> removedInputs(const std::vector<InputEvent>& base, size_t index);
// The last tick at which the moved list can differ from the baseline's: the old tick and the new tick of the moved input.
int lastChangedTick(const std::vector<InputEvent>& base, size_t index, int tau);
int lastChangedTickOfRemoval(const std::vector<InputEvent>& base, size_t index);
constexpr size_t kNoInput = size_t(-1);
// The next input of the same player after `index` that does something: the release of a press listed in `idlePresses` is skipped. kNoInput when there is none, or when it
// is listed in `noPartner` (the synthetic last release).
size_t nextActingInput(const std::vector<InputEvent>& base, size_t index, const std::vector<uint32_t>& idlePresses, const std::vector<uint32_t>& noPartner = {});
size_t pairedRelease(const std::vector<InputEvent>& base, size_t pressIndex);   // kNoInput when the press has no release
// The input that moves WITH `index` in the linked model: the next input of the same player after it (a press: its release; a release: the next press).
// kNoInput when there is none. An input listed in `noPartner` (by seq) is never a partner.
size_t linkedPartner(const std::vector<InputEvent>& base, size_t index, const std::vector<uint32_t>& noPartner = {});
// The input list of a linked trial: `index` and `partner` both move by `tau`. Order = tick order; inputs on the same tick keep the baseline's order.
std::vector<InputEvent> movedLinkedInputs(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau);
// The same with a partner that moves by its own offset (the wave rule).
std::vector<InputEvent> movedLinkedInputs(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau, int partnerTau);
// The last tick at which a linked list can differ from the baseline's: the old and the new tick of both moved inputs.
int lastChangedTickLinked(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau);
int lastChangedTickLinked(const std::vector<InputEvent>& base, size_t index, size_t partner, int tau, int partnerTau);
// The wave rule: how many ticks the partner has to move for every tick that `index` moves, so that the wave keeps its height after the pair (see above).
// = |change of the vertical speed at `index`| / |change of the vertical speed at `partner`|, read from the baseline's samples. 1 when the rule does not apply: a speed that
// does not change at a click, two turns that do not undo each other, a ratio outside 1/5 .. 5, or a ratio within 2 % of 1 (equal turns: the plain linked move is already exact).
double wavePartnerRatio(const BaselineRecord& base, const std::vector<InputEvent>& inputs, size_t index, size_t partner);

class InputSearch {
public:
    // `inputs` is the baseline's input list; `index` the input whose window is measured. Both must outlive the search.
    InputSearch(const BaselineRecord& base, const std::vector<InputEvent>& inputs, size_t index, SearchOptions opt);

    std::optional<Query> next();                  // nullopt = finished. The same query is returned until feed() / feedRemoval() is called.
    void feed(const Query& q, const Outcome& o);
    void feedRemoval(const TrialReport& rep);     // the finished comparison run (Query::remove)
    bool done() const { return phase_ == Phase::Done; }

    std::vector<InputEvent> trialInputs(const Query& q) const;
    void fillRequest(TrialRequest& rq, const Query& q, const std::vector<InputEvent>& list) const;
    JudgeContext context(const Query& q) const;
    // The input that moves along with this one (kNoInput: the window is measured strictly, either because the model is Strict, or because there is no
    // partner, or because the press waits in the buffer: that is only known after the comparison run (feedRemoval), so a press may lose its partner there).
    // For a tap press it is the release, which moves along only from the offset `holdTicks()` on (see moveWithPartner).
    size_t partner() const { return partner_; }
    // The wave rule: partner offset per tick of this input's offset (1 = not applied), and the partner offsets that are tried for the click offset `tau`, best guess first.
    // The list has one entry (tau itself) when the rule does not apply. The last entry is always the equal move of the plain linked model.
    double waveRatio() const { return waveRatio_; }
    std::vector<int> partnerChoices(int tau) const;
    bool tapPress() const { return tapPress_; }
    int holdTicks() const { return holdTicks_; }   // tap press: ticks from the press to its release (0 when it has none)
    // Does the partner move together with this input at this offset? Always for a linked input; for a tap press only once it would pass its release.
    bool moveWithPartner(int tau) const;
    // The last tick at which a (non-removal) trial with this offset can differ from the baseline's.
    int lastChanged(int tau) const;
    int lastChanged(const Query& q) const;        // the same for a query that may move the partner by its own offset

    // The result. When the search was cut off, pass the reason: the record then says Unknown and claims nothing.
    WindowRecord record(const char* cutOffReason = nullptr) const;
    uint32_t trials() const { return trials_; }
    size_t index() const { return index_; }
    int reachEarly() const { return reachEarly_; }
    int reachLate() const { return reachLate_; }

private:
    enum class Phase : uint8_t { Remove, Scan, Extend, Confirm, Repeat, Done };
    struct Ext { bool active = false; int next = 0; };
    struct Removal { bool done = false, valid = false; int from = -1; std::vector<uint64_t> hashes; Termination end = Termination::Aborted; int deathTick = -1; };
    enum class NoneState { Value, Dead, Unknown };
    NoneState noneAt(int tick, uint64_t& v) const;
    // The reach in both directions from the neighbours of the same player (and the level), for the block of inputs that ends with input `block`.
    struct Reach { int tau; Limit limit; };
    Reach earlyReach() const;
    Reach lateReach(size_t block) const;
    void setupLimits();                           // reach, limits and the scan queue, from partner_
    // The offset (from the recorded tick) at which the recorded press ACTS: the first tick after it at which the baseline's physics differs from the run without the
    // click, looked for up to `reachLate` ticks after it. -1 when it cannot be told (`why` says why).
    int actionOffset(int reachLate, std::string& why) const;
    void standAloneIfBuffered();                  // linked model: a press that waits in the buffer is measured on its own
    void recordScreen(const Query& q, const Outcome& o);
    int shiftOf(const Query& q) const { return q.partnerTau == kPartnerSameAsTau ? q.tau : q.partnerTau; }   // how far the partner moves in this query
    Query screenQuery(int tau) const;             // the first run of an offset: the best guess of the partner's move
    std::optional<Query> nextVariant(const Query& q, const Outcome& o) const;   // the same offset with the next partner move, when the run failed and the next one can differ
    Query chosenQuery(int tau, bool confirm, bool repeat) const;                // a confirm / repeat run of an offset: the partner's move of the run that decided it
    bool partnerFits(int tau, int partnerTau) const;
    // v0.4.8 (waveLocal): does this query leave only the half tick that whole ticks cannot pay back, and is there a next input of the player to judge it until?
    bool residualLocal(const Query& q) const;
    void advanceExtension(int tau, const Outcome& o);
    // the desync rule
    struct Failure { int shift; int deathTick; };                  // a failed run of one offset: the move of the NEXT input in it, and its death tick (-1: not a death)
    int desyncHorizon() const;                                     // the tick of AFTER; INT_MAX when there is none
    std::optional<std::vector<InputEvent>> desyncInputs(int tau, int shift) const;   // nullopt: the move would change the order of inputs or leave the level
    bool diesTheSame(int tau, int shift) const;                    // an earlier run already shows that this check cannot pass
    void noteFailure(const Query& q, const Outcome& o);
    bool beginDesyncCheck(int tau);                                // true: a check is now pending
    std::optional<Query> nextDesyncQuery();
    void acceptDesync(const Query& q, const Outcome& o);
    std::optional<int> nextConfirm() const;
    void buildRepeatQueue();
    void rawWindow(WindowRecord& w) const;
    int prefixSafeTick(const std::vector<InputEvent>& list) const;   // the first tick at which `list` can differ from the baseline's inputs (0 = unknown / not the baseline's list)

    const BaselineRecord& base_;
    const std::vector<InputEvent>& inputs_;
    size_t index_;
    SearchOptions opt_;
    bool sameAsBaselineInputs_ = false;           // inputs_ is exactly the list the baseline replayed (only then may a trial be told its prefix is the baseline's)
    size_t partner_ = kNoInput;                   // linked model: the input that moves along (see linkedPartner()); a tap press: its release
    double waveRatio_ = 1.0;                      // the wave rule: partner offset per tick of this input's offset (1 = the plain linked move)
    int partnerHiTick_ = INT_MAX;                 // the last tick the partner may be moved to (before the next input of the same player; the level end when there is none)
    int localHorizonTick_ = -1;                   // v0.4.8: the tick of the next input of the same player after the partner (the end of what a local run follows); -1 = there is none
    std::map<int, int> chosen_;                   // offset -> Query::partnerTau of the run that decided its sample
    size_t next_ = kNoInput, after_ = kNoInput;   // desync rule: NEXT and AFTER (see above); kNoInput while the rule is off
    bool nextIdleRelease_ = false;                // NEXT is a tap press: its release does nothing and only moves along once NEXT would pass it
    std::map<int, std::vector<Failure>> failures_;
    std::map<int, int> desyncShift_;              // offset -> move of NEXT in the check that accepted it
    std::vector<int> checkQueue_;                 // the moves of NEXT still to be tried for checkTau_
    size_t checkPos_ = 0;
    int checkTau_ = 0;
    bool tapPress_ = false;                       // the press is applied in a tap mode (SearchOptions::tapPresses)
    int holdTicks_ = 0;                           // tap press: ticks between the press and its release; from this offset on the release moves along
    int strictReachLate_ = 0;                     // how far this input alone could move later (the reach of the strict model)
    int bufferedOrigin_ = 0;                      // > 0: the press waits this many ticks in the buffer and is measured on its own (see standAloneIfBuffered)
    int tick_ = 0;
    bool isPress_ = true;
    int reachEarly_ = 0, reachLate_ = 0, scanLo_ = 0, scanHi_ = 0;
    Limit limitEarly_ = Limit::None, limitLate_ = Limit::None;

    Phase phase_ = Phase::Scan;
    std::vector<int> scanQueue_;
    size_t scanPos_ = 0;
    Ext ext_[2];                                  // [0] early, [1] late
    std::vector<Query> repeatQueue_;
    size_t repeatPos_ = 0;
    std::optional<Query> pending_;
    Removal removal_;

    IntervalSet pass_;                            // offsets that pass (after confirmation)
    std::map<int, Outcome> screen_, confirm_;
    std::map<int, SampleRec> samples_;
    std::vector<RunRec> runs_;                    // v0.4.15: every run, in order
    std::map<int, std::string> killers_;          // offset -> what killed the player there (only when the simulator says; it ends up in the note of the window)
    std::set<int> confirmed_;
    std::set<int> demoted_;                       // passed screening, failed the run to the end
    std::set<int> localTaus_;                     // v0.4.8: offsets whose deciding run was a local one (residualLocal): a pass among them is proven only until the next click
    uint32_t trials_ = 0, screenFalsePasses_ = 0;
    bool unstable_ = false, unknown_ = false;
    std::string unknownWhy_;
};

}  // namespace gdfwr::fw
