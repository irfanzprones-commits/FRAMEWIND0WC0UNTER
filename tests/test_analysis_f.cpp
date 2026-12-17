// Phase F tests: the TAP RULE. In a tap mode (cube, ufo, ball, spider, swing) a click is one action: the press. Only the press is measured, with the press moving alone;
// the release is not measured at all. Ship, wave and robot keep the rule of the window model.
//
// The scenarios run against the toy game. Its physics is the same in every mode; what changes is the mode it REPORTS (Game::reportsMode, Level::startMode and the
// portals), which is all the rule looks at. Every window is compared with an exhaustive run of the toy, and the oracle that moves a tap press is written HERE
// (tapShifted), not taken from the library.
#include <algorithm>
#include <random>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"
#include "wave_scenario.hpp"

using namespace gdfwr::fw;
using namespace th;

static IntervalSet P(std::vector<Interval> v) { return IntervalSet::fromPieces(std::move(v)); }
static ResultHeader hdr() { ResultHeader h; h.modVersion = "test"; h.macroHash = 7; return h; }
static EngineOptions tapOptions(bool tapRule, WindowModel m = WindowModel::Linked) {
    EngineOptions o;
    o.canaryEvery = 0;
    o.pruneDead = false;                    // measure every click, also those the level does not need
    o.tapRule = tapRule;
    o.search.model = m;
    return o;
}
static toy::Level cubeSpike() { toy::Level l; l.endX = 300; l.spikes = {{150, 2, 30}}; return l; }   // a jump over a spike: the press at 142 clears it with 10 ticks to spare
static toy::Level threeSpikes() { toy::Level l; l.endX = 450; l.spikes = {{150, 2, 30}, {250, 2, 30}, {350, 2, 30}}; return l; }
static std::vector<InputEvent> threeJumps() { return {press(142, 0), release(150, 1), press(242, 2), release(250, 3), press(342, 4), release(350, 5)}; }

namespace {

// The oracle's way to move the press of a tap click: alone while it stays before its release, together with the release once it would not. Written here.
std::vector<InputEvent> tapShifted(std::vector<InputEvent> in, size_t i, int tau) {
    const int hold = in[i + 1].tick - in[i].tick;
    in[i].tick += tau;
    if (tau >= hold) in[i + 1].tick += tau;
    std::stable_sort(in.begin(), in.end(), [](const InputEvent& a, const InputEvent& b) { return a.tick < b.tick; });
    return in;
}
IntervalSet tapTruth(const toy::Game& g, const BaselineRecord& base, const std::vector<InputEvent>& in, size_t i, int lo, int hi) {
    IntervalSet s;
    for (int tau = lo; tau <= hi; tau++) {
        const auto f = g.runFull(tapShifted(in, i, tau));
        if (!f.died && f.endTick >= 0 && compareRoutes(base.route, f.route, RouteCheck::Complete).equal) s.add(tau);
    }
    return s;
}
bool sameWindow(const WindowRecord& a, const WindowRecord& b) {
    return a.input == b.input && a.edge == b.edge && a.tick == b.tick && a.status == b.status && a.effective == b.effective && a.raw == b.raw && a.rawBasis == b.rawBasis &&
           a.rawOrigin == b.rawOrigin && a.rangeLo == b.rangeLo && a.rangeHi == b.rangeHi && a.limitEarly == b.limitEarly && a.limitLate == b.limitLate && a.linked == b.linked &&
           a.partnerTick == b.partnerTick && a.trials == b.trials && a.note == b.note;
}
RouteEvent modeEvent(int tick, int value, int player = 0) {
    RouteEvent e; e.kind = RouteKind::Mode; e.value = value; e.tick = tick; e.player = uint8_t(player); return e;
}

}  // namespace

// ---- which mode a click is in -------------------------------------------------------------------------------------------------------------------
TEST(only_the_modes_that_answer_a_press_with_one_action_are_tap_modes) {
    for (int m : {0, 2, 3, 6, 7}) CHECK_MSG(isTapMode(m), "mode " + std::to_string(m));            // cube, ufo, ball, spider, swing
    for (int m : {1, 4, 5}) CHECK_MSG(!isTapMode(m), "mode " + std::to_string(m));                 // ship, wave, robot keep reacting while the button is down
    for (int m : {kModeUnknown, -2, 8, 9, 100, 1000}) CHECK_MSG(!isTapMode(m), "mode " + std::to_string(m));
    CHECK_EQ(kModeUnknown, -1);
}

TEST(the_mode_of_an_input_is_the_last_mode_event_of_its_player_before_the_input) {
    Route route;
    route.push_back(modeEvent(-1, 0));                         // the start
    route.push_back(modeEvent(100, 1));                        // ship, changed in the step of tick 100
    RouteEvent gravity; gravity.kind = RouteKind::Gravity; gravity.value = 1; gravity.tick = 120; route.push_back(gravity);   // not a mode
    route.push_back(modeEvent(200, 4));
    route.push_back(modeEvent(-1, 3, 1));                      // player 2 starts as a ball
    route.push_back(modeEvent(120, 6, 1));
    auto in = [](int tick, int player, uint32_t seq) { return InputEvent{tick, uint8_t(player), Edge::Press, seq}; };
    const std::vector<InputEvent> inputs = {in(0, 0, 0), in(50, 0, 1), in(100, 0, 2), in(101, 0, 3), in(150, 0, 4), in(200, 0, 5), in(201, 0, 6), in(10, 1, 7), in(120, 1, 8), in(121, 1, 9)};
    const auto m = modesOfInputs(inputs, route);
    CHECK_EQ(m.size(), inputs.size());
    const std::vector<int> want = {0, 0, 0, 1, 1, 1, 4, 3, 3, 6};
    // tick 0: the start event (tick -1) is before it. tick 100: an input of the tick of the change was applied BEFORE the step that changed the mode: still the old mode.
    // tick 101: the new one. Player 2 has its own events. A gravity event is not a mode.
    for (size_t i = 0; i < want.size() && i < m.size(); i++) CHECK_MSG(m[i] == want[i], "input " + std::to_string(i) + " mode " + std::to_string(m[i]) + " want " + std::to_string(want[i]));
}

TEST(an_input_with_no_mode_event_before_it_has_an_unknown_mode) {
    auto in = [](int tick, int player, uint32_t seq) { return InputEvent{tick, uint8_t(player), Edge::Press, seq}; };
    const std::vector<InputEvent> inputs = {in(5, 0, 0), in(50, 0, 1), in(5, 1, 2)};
    {   // nothing in the route
        for (int m : modesOfInputs(inputs, Route{})) CHECK_EQ(m, kModeUnknown);
    }
    {   // the first change is after the first input; player 2 has no mode event at all
        const Route route = {modeEvent(20, 1, 0)};
        const auto m = modesOfInputs(inputs, route);
        CHECK(m[0] == kModeUnknown && m[1] == 1 && m[2] == kModeUnknown);
    }
    {   // events of another kind never give a mode
        RouteEvent orb; orb.kind = RouteKind::Orb; orb.value = 0; orb.tick = 1; orb.object = 3;
        RouteEvent speed; speed.kind = RouteKind::Speed; speed.value = 1000; speed.tick = 2;
        for (int m : modesOfInputs(inputs, Route{orb, speed})) CHECK_EQ(m, kModeUnknown);
    }
    CHECK(modesOfInputs({}, Route{modeEvent(0, 1)}).empty());
}

// ---- the search: what moves ---------------------------------------------------------------------------------------------------------------------
TEST(a_tap_press_moves_alone_until_it_would_pass_its_release) {
    toy::Game g; g.lvl = cubeSpike();
    const auto in = oneJump(142, 150);                                        // a hold of 8 ticks
    auto base = buildBaseline(g, in);
    CHECK(base.ok);
    for (WindowModel model : {WindowModel::Strict, WindowModel::Linked}) {
        SearchOptions so; so.physics = true; so.model = model; so.tapPresses = {0};
        InputSearch s(base.rec, in, 0, so);
        CHECK(s.tapPress());
        CHECK_EQ(s.holdTicks(), 8);
        CHECK(s.partner() == 1);                                              // the release, whichever model is set
        for (int tau = -12; tau <= 12; tau++) {
            Query q; q.tau = tau;
            const auto list = s.trialInputs(q);
            CHECK_EQ(list.size(), size_t(2));
            if (list.size() != 2) continue;
            const bool together = tau >= 8;
            CHECK_MSG(s.moveWithPartner(tau) == together, "tau " + std::to_string(tau));
            CHECK_MSG(list[0].edge == Edge::Press && list[0].tick == 142 + tau, "press at tau " + std::to_string(tau));
            CHECK_MSG(list[1].edge == Edge::Release && list[1].tick == (together ? 150 + tau : 150), "release at tau " + std::to_string(tau));
            CHECK_MSG(s.lastChanged(tau) == (together ? 150 + tau : std::max(142, 142 + tau)), "last changed tick at tau " + std::to_string(tau));
        }
    }
    {   // a press that is not in the list of tap presses is a normal one: strict moves it alone at every offset, linked moves its release along at every offset
        SearchOptions so; so.physics = true; so.model = WindowModel::Strict;
        InputSearch strict(base.rec, in, 0, so);
        CHECK(!strict.tapPress() && strict.partner() == kNoInput && !strict.moveWithPartner(9));
        so.model = WindowModel::Linked;
        InputSearch linked(base.rec, in, 0, so);
        CHECK(!linked.tapPress() && linked.partner() == 1 && linked.moveWithPartner(-5) && linked.moveWithPartner(0) && linked.moveWithPartner(9));
        so.tapPresses = {1};                                                  // the seq of a RELEASE in the list changes nothing: only presses are tap presses
        InputSearch release(base.rec, in, 1, so);
        CHECK(!release.tapPress());
    }
}

TEST(a_tap_press_that_cannot_take_its_release_along_still_moves_up_to_the_release) {
    // press 100, release 110, next press 115: the pair (press, release) could move 4 ticks at most (to 114), but the press ALONE can move 9 (to 109, just before its release)
    toy::Game g; g.lvl.endX = 200;
    const std::vector<InputEvent> in = {press(100, 0), release(110, 1), press(115, 2), release(120, 3)};
    auto base = buildBaseline(g, in);
    CHECK(base.ok);
    uint64_t ids = 1;
    SearchOptions linked; linked.model = WindowModel::Linked; linked.physics = true;
    SearchOptions tap = linked; tap.tapPresses = {0, 2};
    {
        InputSearch s(base.rec, in, 0, linked);                               // the linked rule: the pair is stopped by the next press
        CHECK_EQ(s.reachLate(), 4);
        const auto w = runSearch(g, base.rec, in, 0, linked, ids);
        CHECK(w.linked && w.effective == P({{-60, 4}}));
    }
    {
        InputSearch s(base.rec, in, 0, tap);
        CHECK(s.tapPress() && s.holdTicks() == 10);
        CHECK_EQ(s.reachLate(), 9);                                           // just before its own release
        const auto w = runSearch(g, base.rec, in, 0, tap, ids);
        CHECK(!w.linked && w.partnerTick == -1);
        CHECK(w.effective == P({{-60, 9}}));
        CHECK(w.limitLate == Limit::Neighbour && w.limitEarly == Limit::RangeCap);
        CHECK(w.effective == tapTruth(g, base.rec, in, 0, w.rangeLo, w.rangeHi));
    }
    {   // the pair can move exactly as far as the hold (10): that is enough for the press to reach its release, so the reach of the pair is kept (10, not 9)
        const std::vector<InputEvent> in2 = {press(100, 0), release(110, 1), press(121, 2), release(126, 3)};
        auto base2 = buildBaseline(g, in2);
        CHECK(base2.ok);
        InputSearch s(base2.rec, in2, 0, tap);
        CHECK(s.tapPress() && s.holdTicks() == 10);
        CHECK_EQ(s.reachLate(), 10);
    }
}

TEST(a_tap_press_with_room_behind_its_release_may_pass_it_and_takes_the_release_along) {
    // the last click of the macro: press 150, release 155 (a hold of 5), nothing after it. The first jump has landed (tick 118), so the press acts at once.
    toy::Game g; g.lvl.endX = 200;
    const std::vector<InputEvent> in = {press(100, 0), release(110, 1), press(150, 2), release(155, 3)};
    auto base = buildBaseline(g, in);
    CHECK(base.ok);
    uint64_t ids = 1;
    SearchOptions tap; tap.model = WindowModel::Linked; tap.physics = true; tap.tapPresses = {0, 2};
    InputSearch s(base.rec, in, 2, tap);
    CHECK(s.tapPress() && s.holdTicks() == 5 && s.partner() == 3);
    CHECK_EQ(s.reachLate(), 44);                                              // the pair can move until the release is at the last tick of the level (199)
    CHECK_EQ(s.reachEarly(), -39);                                            // not before the release of the click in front (110) + 1
    const auto w = runSearch(g, base.rec, in, 2, tap, ids);
    CHECK(!w.linked && w.partnerTick == -1);
    CHECK(w.limitLate == Limit::LevelEnd && w.limitEarly == Limit::Neighbour);
    CHECK(w.effective.contains(4) && w.effective.contains(5) && w.effective.contains(6) && w.effective.contains(44));   // 5 = the first offset at which the pair moves
    CHECK(w.effective == tapTruth(g, base.rec, in, 2, w.rangeLo, w.rangeHi));
    CHECK(w.rangeHi == 44 && w.rangeLo == -39);
}

TEST(a_plain_jump_has_the_same_window_for_the_tap_rule_as_for_the_linked_rule_but_no_release_window) {
    // The cube release does nothing here, so moving it along or not does not change what the press needs: all three rules (strict, linked, tap) read the same ticks. The jump from tick 142
    // clears the spike (ticks 149..151, height below 30 kills) for a press from 137 to 146: 10 ticks, worked out by hand from the toy's physics.
    const auto in = oneJump(142, 150);
    toy::Game g; g.lvl = cubeSpike(); g.reportsMode = true;
    Engine linked(g, in, tapOptions(false), hdr());
    linked.run();
    toy::Game g2; g2.lvl = cubeSpike(); g2.reportsMode = true;
    Engine tap(g2, in, tapOptions(true), hdr());
    tap.run();
    CHECK(linked.finished() && linked.result().complete && tap.finished() && tap.result().complete);
    const auto& lr = linked.result();
    const auto& tr = tap.result();
    CHECK_EQ(lr.records.size(), size_t(2));                                   // the press and its release
    CHECK_EQ(tr.records.size(), size_t(1));                                   // the press only
    const WindowRecord* lp = lr.find(0);
    const WindowRecord* tp = tr.find(0);
    CHECK(lp != nullptr && tp != nullptr && tr.find(1) == nullptr);
    if (!lp || !tp) return;
    CHECK(lp->effective == P({{-5, 4}}) && tp->effective == P({{-5, 4}}));
    {   // the strict rule moves the press alone as well, and the window ends before the release (hold 8, late end 4), so it reads the same
        toy::Game g3; g3.lvl = cubeSpike(); g3.reportsMode = true;
        Engine strict(g3, in, tapOptions(false, WindowModel::Strict), hdr());
        strict.run();
        const WindowRecord* sp = strict.result().find(0);
        CHECK(strict.finished() && sp != nullptr);
        if (sp) CHECK(sp->effective == P({{-5, 4}}) && !sp->linked);
    }
    CHECK_EQ(lp->headlineTicks(), 10);
    CHECK_EQ(tp->headlineTicks(), 10);
    CHECK(tp->status == Status::Exact && tp->raw == tp->effective && tp->rawBasis == RawBasis::Counterfactual);
    CHECK(lp->linked && !tp->linked && tp->partnerTick == -1);
    CHECK(tr.tapSeqs == std::vector<uint32_t>({0, 1}));
    CHECK(lr.tapSeqs.empty());
    CHECK(tr.header.options.tapRule && !lr.header.options.tapRule);
    CHECK(tr.notes.empty());
    // the oracle agrees with the hand-worked window
    auto base = buildBaseline(g, in);
    CHECK(base.ok);
    CHECK(tapTruth(g, base.rec, in, 0, -12, 12) == P({{-5, 4}}));
}

// ---- the whole measurement ----------------------------------------------------------------------------------------------------------------------
TEST(with_the_tap_rule_only_presses_are_measured_and_every_input_of_a_tap_mode_is_listed) {
    for (WindowModel model : {WindowModel::Strict, WindowModel::Linked}) {
        toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
        Engine e(g, threeJumps(), tapOptions(true, model), hdr());
        e.run();
        const auto& r = e.result();
        CHECK(e.finished() && r.complete && r.abortCode.empty() && r.notes.empty());
        CHECK_EQ(r.records.size(), size_t(3));
        CHECK(r.tapSeqs == std::vector<uint32_t>({0, 1, 2, 3, 4, 5}));
        for (const auto& w : r.records) {
            CHECK(w.edge == Edge::Press && !w.linked && w.partnerTick == -1 && (w.status == Status::Exact || w.status == Status::AtLeast));
            CHECK_EQ(w.headlineTicks(), 10);                                  // three identical jumps over a spike
            CHECK(r.isTap(w.seq));
        }
        for (uint32_t rel : {1u, 3u, 5u}) CHECK(r.find(rel) == nullptr);
        CHECK(!r.header.options.pruneDead);
        CHECK(r.header.options.tapRule);
        CHECK_EQ(r.header.options.windowModel, int(model));
    }
    // the rule off: every input is measured and nothing is listed as a tap
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    Engine off(g, threeJumps(), tapOptions(false), hdr());
    off.run();
    CHECK(off.result().complete && off.result().records.size() == size_t(6) && off.result().tapSeqs.empty() && !off.result().header.options.tapRule);
}

TEST(a_click_in_the_ship_wave_or_robot_mode_is_measured_exactly_as_without_the_rule) {
    for (int mode : {1, 4, 5}) {
        toy::Level lvl = threeSpikes(); lvl.startMode = mode;
        toy::Game g1; g1.lvl = lvl; g1.reportsMode = true;
        Engine off(g1, threeJumps(), tapOptions(false), hdr());
        off.run();
        toy::Game g2; g2.lvl = lvl; g2.reportsMode = true;
        Engine on(g2, threeJumps(), tapOptions(true), hdr());
        on.run();
        const std::string what = "mode " + std::to_string(mode);
        CHECK_MSG(off.result().complete && on.result().complete, what);
        CHECK_MSG(on.result().tapSeqs.empty(), what);
        CHECK_MSG(on.result().records.size() == size_t(6) && off.result().records.size() == size_t(6), what);
        for (size_t i = 0; i < 6 && i < on.result().records.size() && i < off.result().records.size(); i++)
            CHECK_MSG(sameWindow(on.result().records[i], off.result().records[i]), what + " input " + std::to_string(i));
        CHECK_MSG(on.result().notes.empty(), what);
    }
}

TEST(the_wave_windows_do_not_change_when_the_tap_rule_is_on) {
    // The scenario of the report that started 0.4.1: the wave. The linked numbers (kLinkedExpect) must be exactly the same with the rule on, because a wave is not a tap mode.
    const auto in = wavescn::waveMacro();
    toy::Level lvl = wavescn::waveLevel(); lvl.startMode = 4;
    toy::Game g1; g1.lvl = lvl; g1.reportsMode = true;
    Engine off(g1, in, tapOptions(false), hdr());
    off.run();
    toy::Game g2; g2.lvl = lvl; g2.reportsMode = true;
    Engine on(g2, in, tapOptions(true), hdr());
    on.run();
    CHECK(off.result().complete && on.result().complete && on.result().tapSeqs.empty());
    CHECK_EQ(on.result().records.size(), in.size());
    for (size_t i = 0; i < in.size() && i < on.result().records.size() && i < off.result().records.size(); i++) {
        const auto& w = on.result().records[i];
        CHECK_MSG(sameWindow(w, off.result().records[i]), "edge " + std::to_string(i + 1));
        const auto p = w.primaryEffective();
        CHECK_MSG(p && -p->lo == wavescn::kLinkedExpect[i][0] && p->hi == wavescn::kLinkedExpect[i][1], "edge " + std::to_string(i + 1) + " against the independent table");
    }
}

TEST(a_game_that_cannot_say_the_mode_gets_no_tap_rule_and_the_result_says_so) {
    toy::Game g; g.lvl = threeSpikes();                                      // reportsMode is false: the route has no mode in it
    Engine e(g, threeJumps(), tapOptions(true), hdr());
    e.run();
    const auto& r = e.result();
    CHECK(e.finished() && r.complete);
    CHECK_EQ(r.records.size(), size_t(6));                                    // every input was measured
    CHECK(r.tapSeqs.empty());
    CHECK(r.header.options.tapRule);                                          // the setting that was asked for is what the options say
    bool said = false;
    for (const auto& n : r.notes) if (n.find("tap rule was not applied") != std::string::npos && n.find("mode") != std::string::npos) said = true;
    CHECK(said);
    // and the windows are the ones of a run without the rule
    toy::Game g2; g2.lvl = threeSpikes();
    Engine off(g2, threeJumps(), tapOptions(false), hdr());
    off.run();
    for (size_t i = 0; i < 6; i++) CHECK(sameWindow(r.records[i], off.result().records[i]));
}

TEST(an_input_is_judged_by_the_mode_it_is_applied_in_not_by_the_mode_of_its_click) {
    // The level starts as a cube and a portal makes the player a ship at x = 146 (tick 145). The press at 142 is a cube press. The release at 150 is applied to a ship.
    {
        toy::Level lvl = cubeSpike(); lvl.portals = {5000, 146};              // portal 1 -> mode 1; portal 0 is never reached
        const std::vector<InputEvent> in = {press(142, 0), release(150, 1), press(200, 2), release(210, 3)};
        toy::Game g; g.lvl = lvl; g.reportsMode = true;
        Engine e(g, in, tapOptions(true), hdr());
        e.run();
        const auto& r = e.result();
        CHECK(e.finished() && r.complete);
        CHECK(r.tapSeqs == std::vector<uint32_t>({0}));
        CHECK_EQ(r.records.size(), size_t(4));                                // the cube press, and everything after the portal
        const WindowRecord* press = r.find(0);
        const WindowRecord* rel = r.find(1);
        CHECK(press && rel);
        if (press && rel) {
            CHECK(!press->linked && press->partnerTick == -1);                // alone
            CHECK(rel->linked && rel->partnerTick == 200);                    // a ship release moves with the next press (the linked rule), as without the tap rule
        }
    }
    // The other way round: a ship press whose release comes after the portal that makes the player a cube
    {
        toy::Level lvl = cubeSpike(); lvl.startMode = 1; lvl.portals = {146};  // portal 0 -> mode 0 (cube) at tick 145
        const std::vector<InputEvent> in = {press(142, 0), release(150, 1), press(200, 2), release(210, 3)};
        toy::Game g; g.lvl = lvl; g.reportsMode = true;
        Engine e(g, in, tapOptions(true), hdr());
        e.run();
        const auto& r = e.result();
        CHECK(e.finished() && r.complete);
        CHECK(r.tapSeqs == std::vector<uint32_t>({1, 2, 3}));                 // the release at 150 and everything after it is a cube
        CHECK_EQ(r.records.size(), size_t(2));                                // the ship press, and the press at 200 (a cube press)
        const WindowRecord* ship = r.find(0);
        CHECK(ship != nullptr && ship->linked && ship->partnerTick == 150);   // the ship press keeps the linked rule
        CHECK(r.find(1) == nullptr && r.find(3) == nullptr && r.find(2) != nullptr);
        if (r.find(2)) CHECK(!r.find(2)->linked);
    }
}

TEST(a_mode_that_the_route_does_not_tell_is_never_a_tap) {
    // The game reports modes only when they change: the mode before the first change is unknown. The press at 142 comes before it, the release at 150 after it.
    toy::Level lvl = cubeSpike(); lvl.portals = {146};                        // portal 0 -> cube at tick 145
    const std::vector<InputEvent> in = {press(142, 0), release(150, 1), press(200, 2), release(210, 3)};
    toy::Game g; g.lvl = lvl; g.reportsMode = true; g.startModeEvent = false;
    Engine e(g, in, tapOptions(true), hdr());
    e.run();
    const auto& r = e.result();
    CHECK(e.finished() && r.complete && r.notes.empty());                     // the game does report modes, so there is nothing to apologise for
    CHECK(r.tapSeqs == std::vector<uint32_t>({1, 2, 3}));
    const WindowRecord* first = r.find(0);
    CHECK(first != nullptr && first->linked && first->partnerTick == 150);    // an unknown mode is measured by the window model, as before
    CHECK_EQ(r.records.size(), size_t(2));
    // no mode event at all: nothing is a tap, and every input is measured
    toy::Game g2; g2.lvl = cubeSpike(); g2.reportsMode = true; g2.startModeEvent = false;
    Engine none(g2, oneJump(), tapOptions(true), hdr());
    none.run();
    CHECK(none.result().complete && none.result().tapSeqs.empty() && none.result().records.size() == size_t(2) && none.result().notes.empty());
}

TEST(the_tap_list_is_ascending_even_when_the_seq_numbers_are_not_in_tick_order) {
    // seq numbers come from the order of recording; an edited macro can have inputs whose numbers are not in tick order. The list is searched by seq, so it must be ascending.
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    const std::vector<InputEvent> in = {press(142, 40), release(150, 31), press(242, 22), release(250, 13), press(342, 4), release(350, 5)};
    Engine e(g, in, tapOptions(true), hdr());
    e.run();
    const auto& r = e.result();
    CHECK(e.finished() && r.complete);
    CHECK(r.tapSeqs == std::vector<uint32_t>({4, 5, 13, 22, 31, 40}));
    CHECK_EQ(r.records.size(), size_t(3));
    for (const auto& w : r.records) CHECK(r.isTap(w.seq) && w.edge == Edge::Press);
    for (uint32_t i : {1u, 3u, 5u}) CHECK(r.find(i) == nullptr);
    const auto bytes = serializeResult(r);                                    // a list that is not ascending would not be accepted when the file is read
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(r, back));
}

TEST(a_tap_press_that_waits_in_the_buffer_is_measured_alone_and_stays_before_its_release) {
    // A cube that holds through the landing: the press at 115 is made in the air, waits, and acts when the player lands. The window is exactly what an exhaustive run says.
    toy::Game g; g.lvl.endX = 300; g.lvl.spikes = {{128, 2, 30}}; g.reportsMode = true;
    const std::vector<InputEvent> in = {press(100, 0), release(108, 1), press(115, 2), release(130, 3), press(132, 4), release(135, 5)};
    Engine e(g, in, tapOptions(true), hdr());
    e.run();
    const auto& r = e.result();
    CHECK(e.finished() && r.complete && e.baseline() != nullptr);
    if (!e.baseline()) return;
    CHECK_EQ(r.tapSeqs.size(), size_t(6));
    int compared = 0;
    for (const auto& w : r.records) {
        CHECK(w.edge == Edge::Press && !w.linked);
        if (w.status != Status::Exact && w.status != Status::AtLeast) continue;
        CHECK_MSG(w.effective == tapTruth(g, *e.baseline(), in, w.input, w.rangeLo, w.rangeHi), "input " + std::to_string(w.input));
        compared++;
    }
    CHECK(compared >= 2);
    const WindowRecord* waits = r.find(2);
    CHECK(waits != nullptr && waits->rawBasis == RawBasis::Counterfactual && waits->rawOrigin > 0);   // it really waited in the buffer
    if (waits) CHECK(waits->rangeHi <= 14);                                                           // never past its own release (at 130, 15 ticks later)
}

// ---- a result of another measurement is not taken over -------------------------------------------------------------------------------------------
TEST(a_result_measured_without_the_tap_rule_is_not_taken_over_when_the_rule_is_on_and_the_other_way_round) {
    toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
    Engine off(g, threeJumps(), tapOptions(false), hdr());
    off.run();
    CHECK(off.result().complete);
    {   // the same rule: finished windows are kept
        toy::Game g2; g2.lvl = threeSpikes(); g2.reportsMode = true;
        Engine again(g2, threeJumps(), tapOptions(false), hdr());
        again.resumeFrom(off.result());
        again.run();
        CHECK(again.result().complete && !again.result().notes.empty() && again.trials() < off.trials() / 3);
    }
    toy::Game g3; g3.lvl = threeSpikes(); g3.reportsMode = true;
    Engine on(g3, threeJumps(), tapOptions(true), hdr());
    on.resumeFrom(off.result());                                              // another measurement: nothing may be taken over
    on.run();
    CHECK(on.result().complete && on.result().notes.empty());
    CHECK_EQ(on.result().records.size(), size_t(3));
    CHECK(on.trials() > off.trials() / 3);
    {   // and a tap result is taken over by a run with the same rule
        toy::Game g4; g4.lvl = threeSpikes(); g4.reportsMode = true;
        Engine again(g4, threeJumps(), tapOptions(true), hdr());
        again.resumeFrom(on.result());
        again.run();
        CHECK(again.result().complete && !again.result().notes.empty() && again.trials() < on.trials() / 2);
        CHECK(again.result().tapSeqs == on.result().tapSeqs && again.result().records.size() == size_t(3));
        // the other way round: a result with the rule is not used by a run without it
        toy::Game g5; g5.lvl = threeSpikes(); g5.reportsMode = true;
        Engine plain(g5, threeJumps(), tapOptions(false), hdr());
        plain.resumeFrom(on.result());
        plain.run();
        CHECK(plain.result().complete && plain.result().notes.empty() && plain.result().records.size() == size_t(6) && plain.result().tapSeqs.empty());
    }
}

// ---- a range of inputs, dead clicks ------------------------------------------------------------------------------------------------------------
TEST(a_range_of_inputs_and_dead_clicks_work_with_the_tap_rule) {
    {   // only the third click is measured: the others are replayed
        toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
        EngineOptions o = tapOptions(true);
        o.firstInput = 4;
        Engine e(g, threeJumps(), o, hdr());
        e.run();
        const auto& r = e.result();
        CHECK(e.finished() && r.complete);
        CHECK_EQ(r.records.size(), size_t(1));
        CHECK(r.find(4) != nullptr && r.find(5) == nullptr);
        CHECK(r.tapSeqs.size() == size_t(6));                                 // the mode of every input is known, measured or not
    }
    {   // a click pressed IN THE AIR with no orb changes nothing: it is found dead and has no window; its release has no record at all
        toy::Game g; g.lvl = threeSpikes(); g.reportsMode = true;
        const std::vector<InputEvent> in = {press(142, 0), release(150, 1), press(152, 2), release(156, 3), press(242, 4), release(250, 5), press(342, 6), release(350, 7)};
        EngineOptions o = tapOptions(true);
        o.pruneDead = true;
        Engine e(g, in, o, hdr());
        e.run();
        const auto& r = e.result();
        CHECK(e.finished() && r.complete);
        const WindowRecord* dead = r.find(2);
        CHECK(dead != nullptr && dead->status == Status::Dead && !dead->note.empty());
        CHECK(r.find(3) == nullptr);                                          // the tap release has no record at all
        CHECK_EQ(r.count(Status::Dead), 1);
        CHECK_EQ(r.records.size(), size_t(4));                                // the three jumps and the dead press
        CHECK(r.tapSeqs.size() == in.size());
        const WindowRecord* first = r.find(0);
        CHECK(first != nullptr && first->status != Status::Dead && !first->linked);
        // the dead click stays a neighbour: the release at 150 is followed by a press at 152, so the pair could move 1 tick, but the press alone is tested up to its release
        // (7 ticks: the window itself ends at +4 by a death, so no limit is the reason)
        if (first) CHECK(first->rangeHi == 7 && first->effective == P({{-5, 4}}));
    }
}

// ---- the exhaustive comparison on random levels ------------------------------------------------------------------------------------------------
namespace {
struct TapCase { toy::Level lvl; std::vector<InputEvent> in; };
std::vector<TapCase> tapCases(int want) {
    std::mt19937 rng(20261210);
    auto pick = [&](int lo, int hi) { return lo + int(rng() % unsigned(hi - lo + 1)); };
    std::vector<TapCase> out;
    for (int attempt = 0; attempt < 5000 && int(out.size()) < want; attempt++) {
        TapCase c;
        c.lvl.endX = 330;
        int x = pick(60, 90);
        uint32_t seq = 0;
        const int n = pick(2, 3);
        for (int k = 0; k < n; k++) {
            c.lvl.spikes.push_back({x, pick(0, 2), pick(8, 30)});
            const int p = x - 8 + pick(-2, 2), dur = pick(3, 26);          // a hold longer than the jump re-jumps on landing; a hold of up to 12 ticks lets the press pass it
            c.in.push_back(press(p, seq++));
            c.in.push_back(release(p + dur, seq++));
            x += pick(45, 75);
        }
        if (pick(0, 2) == 0) c.lvl.orbs.push_back({pick(90, 250), pick(2, 9)});
        if (pick(0, 4) == 0) c.lvl.pads.push_back({pick(200, 280), pick(2, 6)});
        toy::Game g; g.lvl = c.lvl; g.reportsMode = true;
        if (!buildBaseline(g, c.in).ok) continue;                           // keep only macros whose recorded run is alive to the end
        out.push_back(std::move(c));
    }
    return out;
}
}  // namespace

TEST(a_tap_press_window_equals_an_exhaustive_run_on_random_levels) {
    const auto cases = tapCases(16);
    CHECK(cases.size() >= 14);
    int compared = 0, limited = 0, withIslands = 0, differFromLinked = 0, passedItsRelease = 0;
    for (size_t ci = 0; ci < cases.size(); ci++) {
        const auto& c = cases[ci];
        std::vector<IntervalSet> bySet(c.in.size());
        std::vector<bool> have(c.in.size(), false);
        for (WindowModel model : {WindowModel::Strict, WindowModel::Linked}) {
            toy::Game g; g.lvl = c.lvl; g.reportsMode = true;
            Engine e(g, c.in, tapOptions(true, model), hdr());
            e.run();
            const auto& r = e.result();
            const std::string cname = "case " + std::to_string(ci) + " " + windowModelName(model);
            CHECK_MSG(e.finished() && r.complete && r.abortCode.empty() && e.baseline() != nullptr, cname + " did not finish: " + r.abortCode);
            if (!e.baseline()) continue;
            CHECK_MSG(r.records.size() == c.in.size() / 2 && r.tapSeqs.size() == c.in.size(), cname + " records / tap list");
            for (const auto& w : r.records) {
                const std::string what = cname + " input " + std::to_string(w.input) + " (tick " + std::to_string(w.tick) + ")";
                CHECK_MSG(w.edge == Edge::Press && !w.linked && w.partnerTick == -1, what + " is not a press measured alone");
                CHECK_MSG(w.status == Status::Exact || w.status == Status::AtLeast, what + " status " + statusName(w.status));
                if (w.status != Status::Exact && w.status != Status::AtLeast) continue;
                const IntervalSet truth = tapTruth(g, *e.baseline(), c.in, w.input, w.rangeLo, w.rangeHi);
                CHECK_MSG(w.effective == truth, what + " pass set differs from the exhaustive run");
                compared++;
                if (w.status == Status::AtLeast) limited++;
                if (w.effective.pieceCount() > 1) withIslands++;
                const int hold = c.in[w.input + 1].tick - c.in[w.input].tick;
                if (w.rangeHi >= hold) passedItsRelease++;
                if (!have[w.input]) { bySet[w.input] = w.effective; have[w.input] = true; }
                else CHECK_MSG(w.effective == bySet[w.input], what + " the window model changed a tap press");
            }
        }
        {   // the same click measured by the linked rule without the tap rule: how often the two differ
            toy::Game g; g.lvl = c.lvl; g.reportsMode = true;
            Engine e(g, c.in, tapOptions(false, WindowModel::Linked), hdr());
            e.run();
            for (const auto& w : e.result().records) if (w.edge == Edge::Press && w.input < c.in.size() && have[w.input] && !(w.effective == bySet[w.input])) differFromLinked++;
        }
    }
    // the numbers belong to the fixed seed of tapCases(); they only make sure the comparison above was not empty and met the interesting situations
    CHECK(compared >= 60);
    CHECK(limited > 0 && limited < compared);   // some windows touch a limit, most do not
    CHECK(withIslands >= 1);                    // a window with an island (a pass, a failure, a pass again)
    CHECK(passedItsRelease >= 10);              // many presses move past a short hold: the pair then moves together
    CHECK(differFromLinked >= 2);               // and now and then the tap rule reads another window than the linked rule (a release that is part of a hold-to-rejump)
}

// ---- what killed the player at the two edges of a window (0.4.3, a diagnostic: the numbers do not change) --------------------------------------------------------------

TEST(the_note_of_a_window_says_what_killed_the_player_at_each_edge_when_the_game_says) {
    const auto in = oneJump(142, 150);
    toy::Game g; g.lvl = cubeSpike(); g.reportsMode = true; g.reportsKiller = true;
    Engine e(g, in, tapOptions(true), hdr());
    e.run();
    CHECK(e.finished() && e.result().complete);
    const WindowRecord* w = e.result().find(0);
    CHECK(w != nullptr);
    if (!w) return;
    CHECK(w->effective == P({{-5, 4}}));                                      // the same window as without the report of the killer
    const EdgeBlocker early = w->blockerAt(-6), late = w->blockerAt(5);
    CHECK(early.tested && early.verdict == Verdict::Death && late.tested && late.verdict == Verdict::Death);
    const std::string want1 = "early edge (offset -6): Killed by: toy hazard at tick " + std::to_string(early.deathTick) + ".";
    const std::string want2 = "late edge (offset +5): Killed by: toy hazard at tick " + std::to_string(late.deathTick) + ".";
    CHECK_MSG(w->note == want1 + "; " + want2, "note: " + w->note);
    // the exports carry the note
    const std::string json = toJson(e.result());
    CHECK(json.find("Killed by: toy hazard at tick " + std::to_string(late.deathTick)) != std::string::npos);
    const std::string csv = toCsv(e.result());
    CHECK(csv.find("late edge (offset +5)") != std::string::npos);
    // and it survives the file
    ResultStore back;
    std::string err;
    const auto bytes = serializeResult(e.result());
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    const WindowRecord* wb = back.find(0);
    CHECK(wb != nullptr && wb->note == w->note);
}

TEST(a_game_that_does_not_say_what_killed_the_player_leaves_the_note_alone) {
    const auto in = oneJump(142, 150);
    toy::Game g; g.lvl = cubeSpike(); g.reportsMode = true;                  // reportsKiller stays off
    Engine e(g, in, tapOptions(true), hdr());
    e.run();
    const WindowRecord* w = e.result().find(0);
    CHECK(w != nullptr && w->note.empty() && w->effective == P({{-5, 4}}));
}
