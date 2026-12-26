// Shared vocabulary of the analysis library (namespace gdfwr::fw). Pure C++23, no Geode.
#pragma once
#include <cstdint>
#include <string>

namespace gdfwr::fw {

enum class Edge : uint8_t { Release = 0, Press = 1 };   // same numbering as gdfwr::EventType

// One input of the macro. `seq` is the identity of the event: it stays with the event when its tick is changed, and it is the tie-break
// for the application order of inputs that land on the same tick.
struct InputEvent {
    int32_t tick = 0;
    uint8_t player = 0;   // 0 = P1, 1 = P2
    Edge edge = Edge::Press;
    uint32_t seq = 0;
    bool operator==(const InputEvent&) const = default;
};

// The status of a measured window (design plan, "What a window is").
enum class Status : uint8_t {
    Exact = 0,   // both edges of the primary window were found and the edge trials repeat
    AtLeast,     // the search hit its range limit, the start/end of the level, or a neighbouring input: the window is at least this wide
    Unknown,     // the trial budget / horizon ran out, or a trial could not be judged: nothing is claimed
    Unstable,    // repeating the same trial gave a different answer: the measurement is not reproducible
    Dead,        // removing the input changes nothing downstream
};
const char* statusName(Status s);
// How "bad" a status is for headline use; combining two sides takes the worse one. Dead is not comparable and is never produced by a search.
int statusSeverity(Status s);

// Why one side of a window stops.
enum class Limit : uint8_t {
    None = 0,     // an edge was found: the first failing tick is known
    Neighbour,    // the next input of the same player is in the way
    RangeCap,     // the extension limit was reached while the outermost sample still passed
    LevelStart,   // tick 0
    LevelEnd,     // the level ends
};
const char* limitName(Limit l);

// How a single trial ended (reported by the simulator).
enum class Termination : uint8_t {
    Died = 0,
    LevelEnd,    // the game reported the end of the level while the player was alive
    Horizon,     // the requested last tick was reached alive
    Rejoined,    // from `rejoinStart` on, the full state hash equalled the baseline's for the requested number of ticks
    Invalid,     // the run says nothing (a step was not exactly one 1/240 s step, the level did not end within the limit, ...)
    Aborted,     // the run was cancelled
};
const char* terminationName(Termination t);

// Which inputs move when one window is measured (see Search.hpp). The numbers are stored in result files: never renumber.
enum class WindowModel : uint8_t {
    Strict = 0,   // one input moves, every other input stays at its recorded tick (0.4.0)
    Linked = 1,   // the input and the next input of the same player move together by the same amount
};
const char* windowModelName(WindowModel m);

// What a trial means once it is judged (see Judge.hpp).
enum class Verdict : uint8_t { Pass = 0, Death, Diverged, Invalid };
const char* verdictName(Verdict v);

// How strongly a pass is proven. Order matters: a larger value is a stronger proof.
enum class PassProof : uint8_t {
    None = 0,
    Local,       // alive and on route at the end of a short horizon only
    Rejoined,    // the state became the baseline's again (strength is limited by how much the state hash covers)
    Completed,   // the run went on to the end of the level alive and on route
};
const char* proofName(PassProof p);

}  // namespace gdfwr::fw
