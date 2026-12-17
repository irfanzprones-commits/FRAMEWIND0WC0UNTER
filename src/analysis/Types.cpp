#include "Types.hpp"

namespace gdfwr::fw {

const char* statusName(Status s) {
    switch (s) {
        case Status::Exact: return "exact";
        case Status::AtLeast: return "at-least";
        case Status::Unknown: return "unknown";
        case Status::Unstable: return "unstable";
        case Status::Dead: return "dead";
    }
    return "?";
}
int statusSeverity(Status s) {
    switch (s) {
        case Status::Exact: return 0;
        case Status::AtLeast: return 1;
        case Status::Unknown: return 2;
        case Status::Unstable: return 3;
        case Status::Dead: return 0;
    }
    return 3;
}
const char* limitName(Limit l) {
    switch (l) {
        case Limit::None: return "edge";
        case Limit::Neighbour: return "neighbour";
        case Limit::RangeCap: return "range-cap";
        case Limit::LevelStart: return "level-start";
        case Limit::LevelEnd: return "level-end";
    }
    return "?";
}
const char* windowModelName(WindowModel m) {
    switch (m) {
        case WindowModel::Strict: return "strict";
        case WindowModel::Linked: return "linked";
    }
    return "?";
}
const char* terminationName(Termination t) {
    switch (t) {
        case Termination::Died: return "died";
        case Termination::LevelEnd: return "level-end";
        case Termination::Horizon: return "horizon";
        case Termination::Rejoined: return "rejoined";
        case Termination::Invalid: return "invalid";
        case Termination::Aborted: return "aborted";
    }
    return "?";
}
const char* verdictName(Verdict v) {
    switch (v) {
        case Verdict::Pass: return "pass";
        case Verdict::Death: return "death";
        case Verdict::Diverged: return "route";
        case Verdict::Invalid: return "invalid";
    }
    return "?";
}
const char* proofName(PassProof p) {
    switch (p) {
        case PassProof::None: return "none";
        case PassProof::Local: return "local";
        case PassProof::Rejoined: return "rejoined";
        case PassProof::Completed: return "completed";
    }
    return "?";
}

}  // namespace gdfwr::fw
