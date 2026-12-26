// The game lock, the real playback (Replay) and the report that compares the silent replay with it. Pure glue around the game.
// The ANALYSIS (what a window is, how it is measured, when a result is trusted) is not here: it is src/analysis, driven by FwJob.hpp, with the real game
// engine behind RealEngineSimulator (FwAdapter.hpp). The old verification / analysis jobs of this file were removed with the rebuild
// (docs/ANALYSIS_AUDIT.md): they tuned their own set-up until it agreed with the real playback, and could move the user's clicks.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Bridge.hpp"
#include "core/Trace.hpp"

namespace gdfwr::game {

// Takes the game over for a job (one lock per analysis): stops its own update loop, marks our hooks as "simulation", restores everything at the end.
class GameLock {
public:
    explicit GameLock(PlayLayer* pl);
    ~GameLock() { release(false); }
    void release(bool resetLevel);
private:
    PlayLayer* m_pl;
    bool m_wasPaused = false, m_prevPractice = false, m_held = false, m_wasGamePaused = false;
};

// ---- Replay (Part 9) ----
bool startReplay(PlayLayer* pl, std::string& err);
void feedReplay(PlayLayer* pl, int tick);       // called from the processCommands hook, before the original
// why = nullptr: silent. `end` is only for the trace of the playback (v0.3.2): how the playback ended.
void onTpsViolation(PlayLayer* pl);   // v0.3.7: see Jobs.cpp
void stopReplay(char const* why, gdfwr::TraceEnd end = gdfwr::TraceEnd::Died);
// v0.4.7: takes the ring display (ReplayHud) off the screen: the one State holds and any orphan with its id. Safe to call when there is none.
inline constexpr char const* kReplayHudId = "gdfwr-replay-hud";
void dropReplayHud();
// v0.4.5: the game was resumed while a playback runs (Hooks.cpp resume): the held buttons are put back as the macro expects and the input queue is emptied.
void replayResync(PlayLayer* pl);
// v0.4.7: a playback starts at the first call whose tick is at most this (a restart from the middle of a run can show the old clock for a call or two).
inline constexpr int kReplayStartSlack = 2;

// ---- the real playback is recorded (State::trace) so that the analysis can be PROVEN against it (core/Original.hpp) ----
// While Replay plays the macro in the level, every processCommands call of the real game is noted. The hook does:
//     idx = replayPre(...)        first thing in the call: replayBegin (the sample of this tick, taken BEFORE the inputs of the tick are applied),
//                                 then feedReplay (the inputs of this tick, as before)
//     <the game's own processCommands>
//     replayEnd(idx)              did the game's own call move the level clock?
// replayPre / replayBegin return -1 when no trace is being recorded. Nothing here applies an input that was not applied before.
int replayPre(PlayLayer* pl, int tick, float dt, bool isHalfTick, bool isLastTick);
int replayBegin(PlayLayer* pl, int tick, float dt, bool isHalfTick, bool isLastTick);
void replayEnd(PlayLayer* pl, int callIdx);

// The facts of a finished silent replay of the whole macro, for the report below. Filled by RealEngineSimulator; nothing decides on them.
struct SilentRunFacts {
    std::vector<gdfwr::Sample> samples;
    bool died = false;
    int deathTick = -1;
    bool hasDeathSample = false;
    gdfwr::Sample deathSample;
    std::string killer;
    int endTick = -1;
    StepStats stepStats;
    SimCallStats simCalls;
    std::string setup;   // the set-up of the silent replay, in words
};
// The comparison of a silent replay with the last real playback. The text is in core/Trace.cpp; this only collects the facts.
gdfwr::TraceReport makeTraceReport(gdfwr::GdfwrFile const& file, SilentRunFacts const& run);
// Writes the two .csv files of a report that compared something into `dir`. Returns the files written; `error` says what failed.
// v0.4.10: with a `tag` ("-1step") only the comparison is written, as "..._trace-compare-1step.csv" (the real playback's calls are the same in every report).
std::vector<std::filesystem::path> writeTraceFiles(gdfwr::TraceReport const& r, std::string const& levelName, std::filesystem::path const& dir,
                                                   std::string& error, char const* tag = "");
// One Geode log line per line, each starting with "GDFWR-TRACE ".
void logTraceLines(std::vector<std::string> const& lines);

}  // namespace gdfwr::game
