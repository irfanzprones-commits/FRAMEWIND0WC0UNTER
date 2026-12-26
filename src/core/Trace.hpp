// v0.3.2 (Phase 2): WHERE does the silent replay (RealEngineSimulator) differ from the real game? MEASUREMENT ONLY: nothing in this file
// moves a click or changes how anything is stepped.
//
// Pure C++, no Geode. The game side (Hooks.cpp / Jobs.cpp) only feeds facts in; every decision and every line of text is made here, so it can be
// tested with plain numbers (tests/test_core.cpp) and against the fake game (tests/verify_sim_test.cpp).
//
// TICK CONVENTION, the same in both runs: the sample of tick t is the state at the START of tick t, BEFORE the inputs of tick t are applied.
//  - silent replay: RealEngineSimulator::runTrial records samples[t] first, then applies the inputs with editedTick <= t, then steps.
//  - real playback: the processCommands hook (Hooks.cpp) takes the sample at the top of the call, before feedReplay applies the inputs.
// "Shift k" means silent[t] is compared with real[t + k]: k > 0 = the silent replay is AHEAD of the real game (its tick t already shows
// what the real game shows at tick t + k), k < 0 = it is BEHIND.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "Model.hpp"

namespace gdfwr {

inline constexpr float kTraceEpsilon = 1e-3f;               // two values "differ" when |a - b| is larger than this (x, y, yVel of both players)
inline constexpr int kTraceMaxShift = 3;                    // shift test: k = -3 .. +3
inline constexpr size_t kTraceMaxCalls = 240 * 60 * 12;     // 12 minutes of level time; a longer playback keeps its first part and says so
inline constexpr int kTraceMaxTick = 240 * 3600;            // a call that claims a tick beyond one hour of level time is not used
inline constexpr int kTraceNearClicks = 5;                  // clicks nearest the death that get their own facts in the log
inline constexpr int kTraceEdgeBefore = 3, kTraceEdgeAfter = 12;   // window around a click edge: edge - 3 .. edge + 12
inline constexpr int kTraceTailMin = 4;                     // ticks after the first difference needed before a shift can be judged
inline constexpr int kTraceBlipMax = 3;                   // at most this many differing ticks (and equal ticks after them) = a one-off difference, not a divergence
inline constexpr double kTraceShiftWholeFrac = 0.98;        // a shift explains the whole run when this share of the ticks is equal
inline constexpr double kTraceShiftTailFrac = 0.90;         // ... or the part after the first difference

// ---- the real playback, one entry per processCommands call (Hooks.cpp -> Jobs.cpp replayBegin / replayEnd) ----------------------------------
namespace TraceFlag { inline constexpr uint8_t HalfTick = 1, LastTick = 2; }   // the isHalfTick / isLastTick arguments the game passed
struct TraceCall {
    int32_t tick = 0;          // tickOf(): llround(m_levelTime * 240) at the START of the call
    double clock = 0;          // m_levelTime * 240 at the start, not rounded (a whole number = a whole tick)
    double clockAfter = 0;     // the same after the game's own processCommands returned: did IT move the level clock?
    float dt = 0;              // the dt argument of the call
    float timeWarp = 1;        // m_gameState.m_timeWarp
    uint32_t frame = 0;        // display frames seen since the trace began (RecHud::update): calls with the same number ran in one frame
    int32_t fedFirst = -1;     // index in the replay's event list of the first input applied at the start of this call (-1 = none)
    uint16_t fedCount = 0;     // how many inputs were applied at the start of this call
    uint8_t flags = 0;         // TraceFlag
    Sample s;                  // x / y / yVel of both players at the start of the call, BEFORE the inputs of this tick
};
enum class TraceEnd : uint8_t { Running = 0, Completed, Died, Left, Analyze };
const char* traceEndText(TraceEnd e);   // "the level was completed" ...

struct RealTrace {
    bool recording = false;            // calls are being added (a replay is running and the setting is on)
    bool truncated = false;            // kTraceMaxCalls reached: the rest of the playback is not in the trace
    TraceEnd end = TraceEnd::Running;
    uint64_t macroHash = 0;            // computeMacroHash of the macro that was played
    int64_t levelId = 0;
    std::string levelName;
    size_t events = 0;                 // inputs in the replay's event list
    uint32_t frame = 0;                // display frames since the trace began
    std::vector<float> frameDt;        // seconds of each display frame
    std::vector<TraceCall> calls;
    // v0.3.7: button changes that the game applied DURING the playback and that the mod did not feed (tick, down). Only the first kForeignKeep are kept.
    static constexpr size_t kForeignKeep = 16;
    std::vector<std::pair<int32_t, bool>> foreign;
    uint32_t foreignTotal = 0;
    void noteForeign(int tick, bool down) { foreignTotal++; if (foreign.size() < kForeignKeep) foreign.push_back({int32_t(tick), down}); }
    // v0.4.3 (measurement only): what killed the player when the real playback ended in a death (the first death only), as text; killTick is the tick the game was in.
    int killTick = -1;
    std::string killer;
    void noteKill(int tick, std::string text) { if (recording && killer.empty()) { killTick = tick; killer = std::move(text); } }
    // v0.4.4: the same death as numbers (the probe compares a silent run with it: the object and where it was). killHasObject = destroyPlayer got an object.
    bool killHasObject = false;
    int killId = 0;
    float killX = 0.f, killY = 0.f;
    void noteKillObject(bool hasObject, int id, float x, float y) { if (recording && killer.empty()) { killHasObject = hasObject; killId = id; killX = x; killY = y; } }

    void begin(uint64_t hash, int64_t level, std::string name, size_t eventCount);   // clears everything and starts recording
    void finish(TraceEnd why) { if (recording) { recording = false; end = why; } }
    bool any() const { return !calls.empty(); }
    // Adds a call; returns its index, or -1 (not recording / full). The sample must be taken BEFORE the inputs of the tick are applied.
    int beginCall(int tick, double clock, float dt, float timeWarp, uint8_t flags, Sample const& s);
    void noteFed(int idx, int first, int count);
    void endCall(int idx, double clockAfter);
    void noteFrame(float dt);          // once per display frame (RecHud::update)
};

// ---- the real trace as ONE sample per tick (the first call that saw the tick = the state at the start of that tick) -------------------------
struct TickSeries {
    std::vector<Sample> s;
    std::vector<uint8_t> have;         // 0 = no call saw this tick
    std::vector<int32_t> call;         // index into RealTrace::calls of the first call of the tick, -1 = none
    std::vector<uint16_t> count;       // how many calls saw this tick (2 or more: a half tick, or a clock that did not move)
    int size() const { return int(s.size()); }
    bool has(int t) const { return t >= 0 && t < size() && have[size_t(t)] != 0; }
    int ticksWithData() const;
};
TickSeries tickSeries(RealTrace const& tr);

// v0.4.9. HOW THE REAL PLAYBACK GROUPED ITS TICKS INTO DISPLAY FRAMES: the number of physics steps of each update() call, read from the isLastTick flag of the calls
// (a group ends at the call that carries it). Reported on "Wave challenge 11": the real game ran 4 steps per frame (60 FPS), the silent replay 1 step per update() call, and the
// game keeps part of its bookkeeping (camera, active-object list) per update() call, so a wave portal took effect 3 ticks later in the real run and the baseline gate refused
// (tick 667). A silent replay that steps in the same groups sees the same bookkeeping.
// Empty = the trace cannot say, or there is nothing to copy: no calls, a call whose tick is not the one before + 1 (a pause, a skipped tick), a group of more than kMaxFrameTicks
// ticks, or every group has ONE tick (the silent replay's own way). The last group may be open (the playback ended inside a frame); it is kept as it was seen.
inline constexpr int kMaxFrameTicks = 16;
std::vector<uint8_t> frameShapeOf(RealTrace const& tr);
// The group size to use after the shape has run out (the silent replay may run longer than the playback): the most common size in the shape, 1 for an empty one.
int frameShapeDefault(std::vector<uint8_t> const& shape);
// v0.4.12: the display frame (RealTrace::frame) in which each group of frameShapeOf() ran: the frame of the group's first call. Same length as frameShapeOf(tr), empty when that is empty.
// Frames in between that ran no step (and the frames before the first step) are not in the list: their time is the difference of two consecutive entries.
std::vector<uint32_t> frameOfGroups(RealTrace const& tr);

// Facts about HOW the real game called processCommands (the "frame structure").
struct TraceStats {
    size_t calls = 0, halfCalls = 0, lastCalls = 0, fractional = 0;   // fractional: the clock was not a whole number of ticks at the start
    int firstTick = 0, lastTick = 0, ticksSeen = 0, skippedTicks = 0, repeatedCalls = 0, backwards = 0, wild = 0;
    size_t frames = 0;                 // display frames that contain calls (and have a dt)
    double fpsAvg = 0, fpsMin = 0;     // display frames per second while calls were running
    std::vector<std::pair<int, int>> stepsPerFrame;   // (calls in one frame, number of such frames), the partial first and last frame left out
    size_t clockInside1 = 0, clockInsideHalf = 0, clockInsideNone = 0, clockInsideOther = 0;   // did the game's own call move the clock by 1 tick, 0.5, 0, other
    double stepMedian = 0, stepMin = 0, stepMax = 0;  // clock distance between two consecutive calls, in ticks (1 = 240 TPS)
    size_t stepPairs = 0, stepNormal = 0;             // pairs, and those within 0.2 % of 1 tick
    double tps = 0;                    // 240 / stepMedian
    float dtMin = 0, dtMax = 0, twMin = 1, twMax = 1;
};
TraceStats traceStats(RealTrace const& tr);

// ---- the tick-by-tick comparison -----------------------------------------------------------------------------------------------------------------
struct ShiftStat {
    int k = 0;
    int compared = 0, matched = 0;     // ticks of the silent replay that have a real tick at t + k, and those that are equal within epsilon
    int firstMismatch = -1;            // first silent tick that is not equal at this shift
    int runStart = -1, runLen = 0;     // the longest run of consecutive equal ticks (silent ticks)
    int tailCompared = 0, tailMatched = 0;   // the same, only from the first difference at k = 0 on
};
enum class TraceVerdict : uint8_t { NoData, Identical, ShiftedWhole, ShiftedFromFirstDiff, TooShortToTell, NotAShift };

struct TraceCompare {
    bool ok = false;                   // a comparison was possible
    std::string why;                   // when !ok
    float eps = kTraceEpsilon;
    int simTicks = 0;                  // samples of the silent replay (ticks 0 .. simTicks-1)
    int realTicks = 0;                 // size of the real series (ticks 0 .. realTicks-1; some may have no data)
    int compared = 0;                  // ticks compared at k = 0
    int missingReal = 0;               // silent ticks inside the real range that the real run never saw
    int simBeyondReal = 0;             // silent ticks after the end of the real trace
    int firstAny = -1;                 // first tick where a value is not exactly equal (any size)
    int firstOver = -1;                // first tick where a value differs by MORE than epsilon
    Sample simAt, realAt;              // the values at firstOver
    int overCount = 0;                 // ticks (of those compared) that differ by more than epsilon
    std::vector<ShiftStat> shifts;     // k = -3 .. +3, in that order
    TraceVerdict verdict = TraceVerdict::NoData;
    int verdictK = 0;                  // the shift of ShiftedWhole / ShiftedFromFirstDiff
    int bestK = 0;                     // the shift with the most equal ticks (ties: the smaller |k|, then the positive one)
    // The same shift test on the VERTICAL movement only (y and yVel of both players; x is ignored). A click that reaches the player k ticks earlier in one
    // run than in the other leaves x in step and shifts the jump: the whole-state test above cannot see that, this one can.
    std::vector<ShiftStat> vshifts;    // k = -3 .. +3
    int vFirstOver = -1;               // first tick where y / yVel differ by more than epsilon (k = 0)
    int xFirstOver = -1;               // first tick where x of either player differs by more than epsilon (k = 0)
    int vbestK = 0;
    TraceVerdict vverdict = TraceVerdict::NoData;   // Identical = y / yVel never differ at k = 0
    int vverdictK = 0;
    // the silent replay died during tick deathTick: its state right after that step against the real state at the start of the next tick
    bool deathKnown = false;
    int deathTick = -1;
    Sample deathSim, deathReal;
    bool deathRealHave = false, deathEqual = false;
    bool realContinued = false;        // the real run has a tick after deathTick (it survived that step)
};
// sim[t] = state at the start of tick t of the silent replay. deathTick < 0: the silent replay did not die.
TraceCompare compareSamples(std::vector<Sample> const& sim, TickSeries const& real, float eps = kTraceEpsilon, int deathTick = -1,
                            Sample const* deathAfter = nullptr);
bool sampleDiffers(Sample const& a, Sample const& b, float eps);
bool verticalDiffers(Sample const& a, Sample const& b, float eps);   // y and yVel of both players only (x is ignored)

// ---- facts around the clicks nearest a tick (the death) ---------------------------------------------------------------------------------------
struct LocalCompare {                  // the silent replay against the real trace inside a window of ticks
    int lo = 0, hi = -1;
    int compared = 0;
    int firstOver = -1;                // k = 0
    Sample simAt, realAt;
    int bestK = 0, bestMatched = 0;
    std::vector<int> matchedPerShift;  // k = -3 .. +3
    int vBestK = 0, vBestMatched = 0;  // the same for the vertical movement only (y, yVel; x ignored)
    std::vector<int> vMatchedPerShift; // k = -3 .. +3
};
struct EdgeFacts {
    bool press = true;
    int tick = 0;                      // the macro tick; the silent replay applies the input at this tick (stepOne: editedTick <= t)
    bool realApplied = false;          // the real playback applied it
    int realTick = -1;                 // tick of the real call that applied it
    uint8_t realFlags = 0;
    int realCall = -1;
    LocalCompare local;
    std::string callsAround;           // the real calls at tick - 1 .. tick + 1 in short form: "2394(L f612) 2395(L f613 +1)"
};
struct ClickFacts {
    int player = 0, number = 0;        // number: 1-based, inside the player's stream
    int pressTick = 0, releaseTick = -1;
    int distance = 0;                  // to the reference tick: 0 = the player was holding it
    EdgeFacts press, release;
    bool hasRelease = false;
};
std::vector<ClickFacts> nearestClickFacts(Macro const& macro, std::vector<Sample> const& sim, TickSeries const& real, RealTrace const& tr,
                                          int refTick, int n = kTraceNearClicks, float eps = kTraceEpsilon);

// ---- the report --------------------------------------------------------------------------------------------------------------------------------------
struct SimRun {                        // what the silent replay did
    std::vector<Sample> samples;       // Baseline::samples (index = tick)
    uint64_t macroHash = 0;
    bool died = false;
    int deathTick = -1;
    bool hasDeathSample = false;
    Sample deathSample;                // its state right after the dying step
    std::string killer;                // "Killed by: ..."
    int endTick = -1;                  // reached the end of the level at this tick (-1 = did not)
    std::string stepMode;              // "Direct" / "Update"
    bool stepKick = false;
    std::string stepProbe;             // "direct +60.0, update +60.0"
    uint64_t steps = 0, clockForced = 0;           // stepTick: steps, and steps where the MOD had to move the level clock itself
    double clockAdvMin = 0, clockAdvMax = 0;       // how far (ticks) the game's own call moved the clock inside one step
    uint64_t calls = 0, halfCalls = 0, lastCalls = 0;   // processCommands calls the hook saw while the silent replay ran
    float dtMin = 0, dtMax = 0;        // the dt those calls got
    // v0.3.3 (Phase 3): the steps the game did not take in the silent replay
    bool haveFixInfo = false;          // false: nothing below was measured (the lines are left out of the report)
    bool fixOn = false;                // the setting "silent-step-fix"
    bool ownClock = false;             // the game moves the level clock itself in this way of stepping (so a call that does not took no step)
    uint64_t redone = 0, redoCalls = 0;   // ticks whose FIRST call took no step and a repeated call did, and the repeated calls
    uint64_t xStalls = 0, xJumps = 0, startStalls = 0;   // ticks in which the player's x stood still / moved far more; ticks before it moved at all (diagnostics)
    std::vector<int> redoTicks, forcedTicks, stallTicks;  // the first few ticks of each kind
    std::vector<int> sliceTicks;       // the ticks at which the first time slices (one per frame) of the silent replay ended (to see whether lost steps line up with them)
};
// The lines about those steps (popup + result + log). Empty when nothing was measured.
std::vector<std::string> lostStepLines(SimRun const& S);
struct FileFacts {
    std::string levelName;
    int64_t levelId = 0;
    bool twoPlayer = false;
    int clickResolution = 1;           // what the file says (ticks); 1 = exact
    bool cbf = false;                  // the file was recorded with click-between-steps
    int tps = 240;
    float fpsAvg = 0, fpsMin = 0;      // while recording
    int inputs = 0;
};
struct TraceInput {
    RealTrace const* real = nullptr;   // nullptr: no trace exists
    std::string unavailable;           // not empty: why no comparison is made (setting off, other macro ...)
    SimRun sim;
    Macro const* macro = nullptr;
    FileFacts file;
    bool clickBetweenSteps = false;    // the mod setting "Clicks are exact to 1 tick"
    std::string modVersion;
    float eps = kTraceEpsilon;
    std::vector<std::string> chunkNames;   // v0.4.12: the members of the SDK's player class in each 32-byte chunk (the game fills it; empty = unknown)
};
struct TraceReport {
    bool compared = false;
    TraceCompare cmp;
    TraceStats stats;
    std::vector<std::string> popup;    // short, for the "Silent replay failed" popup
    std::vector<std::string> result;   // for the result screen
    std::vector<std::string> log;      // everything, one Geode log line each
    std::string callsCsv, compareCsv;  // the numbers (empty unless compared)
    std::string trailsSvg;   // v0.4.12: filled by the game side (core/Overlay.hpp trailsSvg) when trails exist; written as _trails.svg
    std::string variablesCsv, framesCsv;   // v0.4.12: the hidden values that differ (empty when none), and the display frames of the real playback
    int visibleFirst = -1;             // v0.4.12: earliestVisibleDifference() (-1 = none, or no comparison)
    std::string headline;              // one line
};
TraceReport buildTraceReport(TraceInput const& in);

// Short, one-line summary of the real trace, for the log when a playback ends: "GDFWR-TRACE real playback: ..."
std::vector<std::string> describeRealTrace(RealTrace const& tr);

// Text helpers
std::vector<std::string> wrapLines(std::string const& text, size_t width, std::string const& indent = "   ");   // keeps '\n', wraps at spaces
std::string sampleText(Sample const& s, int player, bool withNames = true);   // "x 3141.5900  y 105.0000  yVel -3.2000"
std::string stepsPerFrameText(std::vector<std::pair<int, int>> const& v, size_t maxItems = 6);

// ---- v0.4.11: values that are NOT compared ---------------------------------------------------------------------------------------------------------------
// The game fills Sample::rot1 / rw1 / rh1 / mode1 for player 1 (analysis/Sample.hpp). They are no part of the comparison and the baseline gate never looks at them. The report shows
// where the two runs differ in them, because on "Wave challenge 11" the positions and speeds were equal for 668 ticks and the silent replay then took a portal one step before the
// real game did: a difference in the tilt of the sprite, the hit box or the vehicle that is already there BEFORE the first difference of x, y, yVel points at the cause.
std::string vehicleName(int code);   // "cube" "ship" "ufo" "ball" "wave" "robot" "spider" "swing", then "^" (upside down) and "<" (sideways)
inline constexpr float kDiagEps = 0.01f;   // degrees / units
struct DiagDiff {
    int first = -1;                    // first tick at which the two runs differ in this value (-1 = never)
    float sim = 0, real = 0;           // the value there (the hit box: its width)
    float sim2 = 0, real2 = 0;         // the hit box: its height
    int count = 0, compared = 0;       // ticks that differ, ticks that were compared (both sides have the tick)
};
struct DiagCompare {
    bool filled = false;               // the game gave at least one of the values, on either side (all zero everywhere = they were not read)
    DiagDiff rot, box, vehicle;
};
// upTo: only the ticks 0..upTo take part (the probe compares up to its horizon).
DiagCompare compareDiagnostics(std::vector<Sample> const& sim, TickSeries const& real, int upTo = 1 << 30);
// One sentence for a table row: "rotation first differs at tick 640 (silent 12.300, real 9.100); hit box equal; vehicle equal" ("" when the game gave no such values).
std::string diagCompareText(DiagCompare const& d);
// The lines for the log and the result screen: where the values first differ, and a table of the ticks around `at` (-1 = none) with both sides' rotation, hit box and vehicle.
// Empty when the game did not give the values.
std::vector<std::string> diagnosticLines(std::vector<Sample> const& sim, TickSeries const& real, int at, int before = 8, int after = 4);

// ---- v0.4.12: the hidden state of the game, tick by tick (analysis/Ext.hpp) --------------------------------------------------------------------------------------------
// Sample::ext holds about 115 named values of the player, the layer and the scheduler, and a hash of every 32 bytes of the player object's memory. Nothing here decides anything.
// The report shows the values that differ between the two runs EARLIEST: a difference that starts before the first visible one is the cause or a witness of it, the visible one a symptom.
char const* extName(int id);                          // "SlopeRotation" (the short name: csv column, report)
char const* extText(int id);                          // "PlayerObject::m_slopeRotation"
ExtKind extKind(int id);
bool extDiffers(int id, float a, float b);            // false when either side is NaN (not read)
std::string extValueText(int id, float v);            // "n/a" for NaN; a whole number for flags and counts

struct RunList {                                      // the first few runs of consecutive differing ticks: [a, b]
    std::vector<std::pair<int, int>> runs;
    bool more = false;                                // there were more runs than are kept
    void add(int tick);                               // ticks must be added in increasing order
    std::string text(size_t maxRuns = 6) const;       // "569-668, 700, 712-713"
};
struct VarDiff {
    int id = -1;
    int first = -1;                                   // first compared tick at which the two sides differ (-1 = never)
    float sim = 0, real = 0;                          // the values there
    int count = 0, compared = 0;                      // ticks that differ, ticks compared (both sides had the value)
    bool fromStart = false;                           // differs at the very first compared tick: a constant offset or a different history, not an event
    RunList runs;
};
struct ChunkDiff {
    int chunk = 0;                                    // bytes [chunk * 32, chunk * 32 + 32) of the player object
    int first = -1;
    int count = 0, compared = 0;
    bool fromStart = false;
    uint16_t sim = 0, real = 0;                       // the hashes at the first difference
    RunList runs;
};
struct VarCompare {
    bool haveVars = false, haveChunks = false;        // anything was compared at all
    int compared = 0;                                 // ticks with Ext on both sides
    int firstTick = -1, lastTick = -1;                // the first and the last of them
    std::vector<VarDiff> vars;                        // only those that differ: events first (earliest first), then the ones that differ from the first tick on
    std::vector<ChunkDiff> chunks;                    // the same for the memory chunks
};
// upTo: only the ticks 0..upTo take part.
VarCompare compareVariables(std::vector<Sample> const& sim, TickSeries const& real, int upTo = 1 << 30);
// The lines for the log and the result screen. chunkNames[k] = the members of the SDK's class that lie in chunk k, as text ("" = none known); it may be empty or shorter.
std::vector<std::string> variableLines(VarCompare const& c, std::vector<std::string> const& chunkNames, size_t maxVars = 30, size_t maxChunks = 20);
// Names of the two kinds of differences for the one-line summary: "tick 569: SlopeRotation (silent 0.000, real 45.070)" ("" when no named value differs as an event).
std::string earliestVariableText(VarCompare const& c);
// The tick of that earliest difference (-1 = none).
int earliestVariableTick(VarCompare const& c);
// The numbers: tick, then silent/real of the values that differ (events first, at most maxCols columns), then silent/real of the chunk hashes (hex). Empty when nothing differs.
std::string variablesCsvOf(std::vector<Sample> const& sim, TickSeries const& real, VarCompare const& c, size_t maxCols = 48, size_t maxChunkCols = 12);
// The earliest tick at which the two runs differ in something the game decides with or draws: a position or speed (the gate's values), the rotation, the hit box or the vehicle.
// -1 when there is no such tick. (The hidden values are not in it: many differ early for reasons that decide nothing.)
int earliestVisibleDifference(TraceCompare const& cmp, DiagCompare const& d);

// ---- v0.4.12: the display frames of the real playback ------------------------------------------------------------------------------------------------------------------------
struct FrameTimeStats {
    size_t frames = 0;                                // display frames with a dt
    double sum = 0, minDt = 0, maxDt = 0, meanDt = 0, medianDt = 0, stdDt = 0;
    size_t off = 0;                                   // frames whose dt is more than 0.5 ms away from the median
};
FrameTimeStats frameTimeStats(RealTrace const& tr);
std::string framesCsvOf(RealTrace const& tr);         // frame,dt,time_start,steps,first_tick,last_tick
std::vector<std::string> frameTimeLines(RealTrace const& tr);

// ---- v0.4.12: the real playback against the real playback before it ---------------------------------------------------------------------------------------------------------
// If two real playbacks of the same macro on the same level differ, the game itself is not reproducible and no silent replay can be expected to equal both. The lines say so, or that
// the two are equal. `earlier` is tickSeries() of the earlier playback, `now` the new one; the frame dts are RealTrace::frameDt of each (they may be empty).
// Empty when one of the two series has no data.
std::vector<std::string> realVsRealLines(TickSeries const& earlier, TickSeries const& now, std::vector<float> const& earlierFrameDt, std::vector<float> const& nowFrameDt,
                                         std::vector<std::string> const& chunkNames);

}  // namespace gdfwr
