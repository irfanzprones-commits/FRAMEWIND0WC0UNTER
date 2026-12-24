// v0.4.4 (measurement + one calibration): WHY does the silent replay not die where the real game does?
//
// Pure C++, no Geode. The game side (src/game/Probe.cpp) runs the silent replay in several set-ups and records what the game's own collision machinery
// looks like at the ticks of interest; everything that DECIDES something (does a silent run reproduce what the real game did? which set-up is adopted?)
// and every line of the report is made here, so it can be tested with plain numbers (tests/test_core.cpp).
//
// The oracle is the REAL game: a real playback (Replay) of the macro that ended in a death says at which tick and on which object the player died. A silent
// replay of the SAME macro that does not die there is not following the real game, whatever its other numbers say. That is the only fact this file adopts
// anything on: it never tunes anything to agree with the silent replay itself (docs/ANALYSIS_AUDIT.md, the reason the calibration of 0.3.7 was removed).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "Trace.hpp"   // v0.4.10: TickSeries, Sample

namespace gdfwr {

// What the real game did with this macro (the last Replay of it), when that is known.
struct ProbeOracle {
    bool available = false;      // a real playback of THIS macro on THIS level was recorded
    bool died = false;           // it ended in a death (the only case that can be used)
    int deathTick = -1;          // the tick the game was in when destroyPlayer was called
    bool hasKiller = false;
    int killerId = 0;
    float killerX = 0.f, killerY = 0.f;
    std::string killerText;      // "Killed by: object id 8 at (203, 111); player at (202, 132)."
    std::string note;            // why there is no usable oracle ("the playback completed the level", "no playback of this macro" ...)
};

// One silent run of the macro (or of the empty macro) in one set-up.
struct ProbeRunResult {
    bool ran = false;            // false: the set-up could not run (see whyNot)
    std::string whyNot;
    bool died = false;
    int deathTick = -1;          // the tick the game was in when destroyPlayer was called (the SAME quantity the real playback records: comparable)
    int loopTick = -1;           // the tick of the silent loop whose step it was (information only; it can differ from deathTick by one)
    bool hasKiller = false;
    int killerId = 0;
    float killerX = 0.f, killerY = 0.f;
    std::string killerText;
    int ticks = 0;               // ticks simulated
    bool reachedEnd = false;     // the level ended before the horizon
    int ignoredAnticheat = 0;    // destroyPlayer calls made with the game's own anti-cheat spike (ignored, as in every silent run)
};

struct ProbeVariantRow {
    int id = 0;                  // 0 = "as set": the set-up Analyze really uses
    std::string name;
    bool adoptable = true;       // a set-up that the normal trial loop can run (the hook-fed ones are measurements only)
    ProbeRunResult macro;        // the macro as it is in the panel
    ProbeRunResult noClick;      // no input at all
};

// "The silent run reproduces the real death": died at the same tick and, when both name the object, the same object id within 1.5 units of position.
bool probeMatchesReal(ProbeRunResult const& silent, ProbeOracle const& real);

// 0 = nothing to adopt. Otherwise the id of the first adoptable row (not row 0) that reproduces the real death while row 0 (the set-up Analyze really uses)
// does not. Only with a usable oracle (the real playback DIED).
int chooseAdoptedVariant(std::vector<ProbeVariantRow> const& rows, ProbeOracle const& real);

// ---- v0.4.10: the silent replay of the macro in every set-up against the REAL playback, tick by tick ----------------------------------------------------------------
// A real playback that FINISHED the level is an oracle as well: the baseline gate demands that the silent replay equals it at every tick, and when the gate refused ("the silent
// replay differs at tick 673" / "the unchanged macro dies at tick 781") the question is in which set-up of the silent replay it does. Reported on "Wave challenge 11": one update()
// call per tick put a wave portal 2 ticks earlier than the real playback, which ran 4 ticks per update() call. Nothing here tunes anything: a set-up is only ADOPTED (ids 1-11,
// the set-ups the normal trial loop can run) when it equals the real playback through the horizon and the set-up Analyze used does not; the gate still checks the whole macro.
inline constexpr int kProbeTraceVariantCount = 26;   // 0..13 as the rows above, 14 = the display frames of the real playback, 15 = display frames + sections / active list / visibility,
                                                     // v0.4.12: 16 = game clock one tick BEFORE every tick, 17-19 = display frames + the game clock in the real order (1/60 s per frame, recorded dt before / after),
                                                     // 20 and 21 = rows 0 and 14 run a second time (does the order of the runs matter?), 22-25 = per-tick game clock + 1, 2, 4, 8 ticks added after every restart

struct ProbeTraceRow {
    int id = 0;
    std::string name;
    bool adoptable = false;
    bool ran = false;
    std::string whyNot;          // when !ran
    int ticks = 0;               // samples of the silent run (ticks 0 .. ticks-1)
    bool died = false;
    int deathTick = -1;
    bool ended = false;          // the level ended in the silent run
    std::string killerText;
    std::string stopNote;        // the run stopped for another reason (a frame that did not take its steps)
    int compared = 0;            // ticks that were compared with the real playback (up to the horizon)
    int firstOver = -1;          // the first tick at which a value differs by more than epsilon (-1 = none)
    int overCount = 0;           // compared ticks that differ
    std::string diff;            // what differs at firstOver, e.g. "yVel -3.5940 (real -7.1880)"
    std::string diagText;        // v0.4.11: the values that are NOT compared (rotation of the player's sprite, hit box, vehicle) against the real playback up to the horizon; "" = the game gave none
};

struct ProbeTraceInfo {
    bool done = false;           // a comparison was made
    std::string why;             // when !done
    int realTicks = 0;           // ticks of the real playback that have data
    int realLast = -1;           // the last of them
    int rowZeroCap = 0;          // the set-up Analyze uses was run (and compared) up to this tick
    int horizon = 0;             // the other set-ups were run (and compared) up to this tick
    int baseFirstOver = -1;      // the first difference of row 0 (-1 = none)
    std::string shapeText;       // the display frames of the real playback in words ("4 ticks per frame (488 frames)")
    std::vector<ProbeTraceRow> rows;   // by id; a row that was not run says why
};

// Compares one silent run (sim[t] = the state at the START of tick t) with the real playback up to `horizon` and fills the comparison fields of `row` (ticks, compared, firstOver, overCount, diff).
void probeTraceFill(ProbeTraceRow& row, std::vector<Sample> const& sim, TickSeries const& real, int horizon);
// The silent run equals the real playback at every tick up to the horizon: it ran, did not die, differs nowhere and reached the horizon.
bool probeTraceEqual(ProbeTraceRow const& row, int horizon);
// 0 = nothing to adopt. Otherwise the id of the first ADOPTABLE row (1..11, never row 0) that equals the real playback through the horizon, while row 0 (the set-up Analyze used) has a difference.
int chooseAdoptedByTrace(ProbeTraceInfo const& t);
// One row in words (the report and the tests use it).
std::string probeTraceRowText(ProbeTraceRow const& r, int horizon);
// "4 ticks per frame (488 frames)" / "3, 4, 4, 4, ..." for the report: what the real playback's display frames were like.
std::string probeShapeText(std::vector<uint8_t> const& shape);

struct ProbeReportInput {
    std::string modVersion, gameVersion, levelName;
    int64_t levelId = 0;
    std::string macroText;                  // the inputs of the macro ("press 162, release 181, ...")
    std::string setup;                      // describeSetup()
    int firstInputTick = -1;
    int windowFrom = 0, windowTo = 0;       // the ticks of the per-tick dumps
    int horizon = 0;                        // the last tick of the silent runs
    ProbeOracle real;
    std::vector<ProbeVariantRow> rows;
    int adoptedId = 0;                      // the variant chosen now (0 = none)
    int alreadyAdoptedId = 0;               // the variant that was already in use when this analysis began (0 = none)
    std::string silentDump;                 // the per-tick dump of the silent run in the set-up Analyze uses
    std::string realDump;                   // the per-tick dump recorded during the real playback (empty: none was recorded)
    std::vector<std::string> notes;
    // v0.4.10
    ProbeTraceInfo trace;                   // the comparison with a real playback that finished the level
    bool adoptedByTrace = false;            // adoptedId was chosen by that comparison, not by a real death
    std::string silentFocusDump;            // one update() call per tick, the ticks around the first difference (the state at the start of each tick)
    std::string silentFrameDump;            // display frames, the state at the START of each frame around the first difference of that run
    int silentFocusTick = -1, silentFrameTick = -1;   // the first differences those two dumps are about
    int realFocusFrom = 0, realFocusTo = -1;   // the ticks of the focus window of the real recording (-1: none was asked for)
    // v0.4.11
    std::string modsText;                   // the mods that are loaded in this game and the hooks of the other ones that touch the game's own classes (empty: not read)
};

// v0.4.11: what to do next when the first difference from the real playback is at a tick the real recording does not hold: one sentence, "" when the recording has that tick (or there
// is no tick). realFrom..realTo = the focus window of the last real recording (realTo < realFrom: it has none).
std::string probeNextStepLine(int at, int realFrom, int realTo);

std::string renderProbeReport(ProbeReportInput const& in);

// The lines that go into the popup / the result screen: what was found, in words (no dumps).
std::vector<std::string> probeSummaryLines(ProbeReportInput const& in, std::string const& fileName);

// Text helpers shared with the game side (so that both write the same words).
std::string probeRunText(ProbeRunResult const& r);   // "died at tick 192 (Killed by: ...)" / "no death up to tick 590" / "not run: ..."

}  // namespace gdfwr
