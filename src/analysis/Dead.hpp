// Dead inputs (design plan, "Dead inputs"). A click is DEAD when removing it (the press and its release) changes nothing downstream: with the
// click removed, the run reaches the end of the level on the same route, at the same tick, and its full state hash equals the baseline's at EVERY
// tick after the last removed input. The probe is two runs: a cheap screening run that must rejoin the baseline, and, only for candidates, a run to the
// end of the level with a full trace that is compared tick for tick.
// Dead clicks are removed ONE AT A TIME and every later test is made on the macro without the clicks already found dead, because two redundant
// clicks may each be removable alone but not together.
#pragma once
#include <vector>

#include "Search.hpp"

namespace gdfwr::fw {

struct Click { size_t press = 0; size_t release = kNoInput; };   // indices into the baseline input list; a macro may end while holding (no release)
std::vector<Click> listClicks(const std::vector<InputEvent>& inputs);    // per player, in input order
// `list` without the inputs with these seqs (the identity of an input).
std::vector<InputEvent> withoutSeqs(const std::vector<InputEvent>& list, uint32_t a, uint32_t b);

class DeadProbe {
public:
    // `without`: the CURRENT macro (earlier dead clicks already removed) minus this click. firstChanged/lastChanged: its press and release ticks.
    DeadProbe(const BaselineRecord& base, std::vector<InputEvent> without, int firstChanged, int lastChanged, SearchOptions opt);
    bool done() const { return stage_ == Stage::Done; }
    bool dead() const { return dead_; }
    bool confirming() const { return stage_ == Stage::Confirm; }
    const std::string& note() const { return note_; }
    const std::vector<InputEvent>& inputs() const { return without_; }
    void fillRequest(TrialRequest& rq) const;     // for the current stage; rq.inputs points at inputs()
    JudgeContext context() const;
    void feed(const TrialReport& rep);
    int trials() const { return trials_; }
private:
    enum class Stage : uint8_t { Screen, Confirm, Done };
    const BaselineRecord& base_;
    std::vector<InputEvent> without_;
    int first_, last_;
    SearchOptions opt_;
    Stage stage_ = Stage::Screen;
    bool dead_ = false;
    std::string note_;
    int trials_ = 0;
};

}  // namespace gdfwr::fw
