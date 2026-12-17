// One per-tick sample of the players. Lives in the analysis library so that both the analysis and the recording model can use it.
#pragma once
namespace gdfwr {
struct Sample { float x1 = 0, y1 = 0, vy1 = 0, x2 = 0, y2 = 0, vy2 = 0; };
}  // namespace gdfwr
