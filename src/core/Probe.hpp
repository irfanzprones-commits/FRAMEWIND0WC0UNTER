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
};

std::string renderProbeReport(ProbeReportInput const& in);

// The lines that go into the popup / the result screen: what was found, in words (no dumps).
std::vector<std::string> probeSummaryLines(ProbeReportInput const& in, std::string const& fileName);

// Text helpers shared with the game side (so that both write the same words).
std::string probeRunText(ProbeRunResult const& r);   // "died at tick 192 (Killed by: ...)" / "no death up to tick 590" / "not run: ..."

}  // namespace gdfwr
