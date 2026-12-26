#include "Verify.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>

#include "Metrics.hpp"
#include "Original.hpp"
#include "Session.hpp"

namespace gdfwr {
namespace {

// The events of the click that `seq` belongs to. A removed click is found by its partner (removeClick sets it), any other by its place in the player's stream.
std::vector<Event> clickEvents(const Macro& m, uint32_t seq) {
    const Event* e = findEvent(m, seq);
    if (!e) return {};
    if (e->flags & EventFlag::Removed) {
        std::vector<Event> out{*e};
        if (e->partner >= 0)
            if (const Event* o = findEvent(m, uint32_t(e->partner)); o && (o->flags & EventFlag::Removed)) out.push_back(*o);
        return out;
    }
    std::vector<Event> mine;
    size_t pos = SIZE_MAX;
    for (const auto& x : finalRunEvents(m)) {
        if (x.player != e->player) continue;
        if (x.seq == seq) pos = mine.size();
        mine.push_back(x);
    }
    if (pos == SIZE_MAX) return {};
    const size_t press = pos - pos % 2;
    std::vector<Event> out{mine[press]};
    if (press + 1 < mine.size()) out.push_back(mine[press + 1]);
    return out;
}

}  // namespace

std::vector<EditRow> editRows(const GdfwrFile& f) {
    const ReplayPlan plan = buildReplayPlan(f);   // one ring per event of the final run (removed ones are not part of it)
    std::vector<EditRow> rows;
    int presses[2] = {0, 0};
    std::map<uint32_t, int> clickOfSeq;
    size_t ring = 0;
    for (const auto& e : editableEvents(f.macro)) {
        EditRow r;
        r.seq = e.seq;
        r.player = e.player;
        r.press = e.type == EventType::Press;
        r.tick = e.editedTick;
        r.recorded = e.tick;
        r.removed = e.flags & EventFlag::Removed;
        r.edited = e.flags & EventFlag::Edited;
        r.added = e.flags & EventFlag::Synthetic;
        const auto partner = e.partner >= 0 ? clickOfSeq.find(uint32_t(e.partner)) : clickOfSeq.end();
        if (r.press) r.click = ++presses[e.player & 1];
        else r.click = partner != clickOfSeq.end() ? partner->second : presses[e.player & 1];
        clickOfSeq[e.seq] = r.click;
        if (!r.removed) {
            if (ring < plan.rings.size()) r.ring = ringLabel(plan.rings[ring]);
            ring++;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

bool clickIsEdited(const Macro& m, uint32_t seq) {
    const auto ev = clickEvents(m, seq);
    return std::any_of(ev.begin(), ev.end(), [](const Event& e) { return e.flags & (EventFlag::Edited | EventFlag::Removed); });
}

int verifyStopTick(const Macro& m, uint32_t seq) {
    int end = -1;
    for (const auto& e : clickEvents(m, seq)) end = std::max(end, int(e.editedTick));
    if (end < 0) return INT_MAX;
    int next = INT_MAX;
    for (const auto& e : finalRunEvents(m))
        if (e.type == EventType::Press && e.editedTick > end) next = std::min(next, int(e.editedTick));
    return next == INT_MAX ? INT_MAX : next - 1;
}

VerifyReport verifyReport(const fw::BaselineRecord* base, const fw::BaselineFailure* failure, const std::string& abort, const RealTrace* real, int stopTick) {
    VerifyReport v;
    auto tick = [](int t) { return std::to_string(t); };
    const std::string scope = stopTick == INT_MAX ? std::string() : "\nNothing after tick " + tick(stopTick) + " (the next click) was checked.";
    if (base && !failure) {
        v.kind = VerifyReport::Kind::Pass;
        v.title = "Verify: PASS";
        v.text = base->stoppedAtTick ? "The edited macro survives up to tick " + tick(stopTick) + ", just before the next click." + scope
                                     : "The edited macro reaches the end of the level at tick " + tick(base->endTick) + ".";
        v.text += "\nProof: " + describeOriginalCheck(base->original) + ".";
        return v;
    }
    if (failure && failure->code == "BASELINE_DIED" && failure->tick <= stopTick) {
        // A death is only a FAIL when the real game does not contradict it.
        if (real && !(real->end == TraceEnd::Died && std::abs(realDeathTick(*real) - failure->tick) <= 2)) {
            v.title = "Verify: not verified";
            v.text = "The silent replay dies at tick " + tick(failure->tick) + ", but your Replay of this macro " +
                     (real->end == TraceEnd::Died ? "died at tick " + tick(realDeathTick(*real)) : std::string("got past it")) +
                     ". The two do not agree, so there is no verdict.";
            return v;
        }
        v.kind = VerifyReport::Kind::Fail;
        v.title = "Verify: FAIL";
        v.text = failure->message;
        return v;
    }
    v.title = "Verify: not verified";
    if (failure && failure->code == "BASELINE_DIED")
        v.text = "To compare with your Replay the run had to go a little past the next click, and it dies there at tick " + tick(failure->tick) + ". No verdict.";
    else if (failure) v.text = failure->message;
    else v.text = abort.empty() ? std::string("The macro was not replayed completely.") : abort;
    return v;
}

}  // namespace gdfwr
