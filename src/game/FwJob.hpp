// Drives one analysis (analysis/Engine.hpp) against the real game in time slices, and turns what it finds into the file: the measurement (FWAN), its
// per-click view (ANAL), the baseline. It owns the game lock for the whole analysis. No decision about windows is made here.
#pragma once
<<<<<<< HEAD
#include <climits>
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
#include <memory>
#include <string>

#include "FwAdapter.hpp"
#include "Jobs.hpp"
#include "Probe.hpp"
#include "analysis/Engine.hpp"
#include "analysis/PracticeStart.hpp"
#include "core/FwView.hpp"
#include "core/Original.hpp"
<<<<<<< HEAD
#include "core/Verify.hpp"
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820

namespace gdfwr::game {

// What an analysis was asked to do, read ONCE when it starts from the mod settings (clamped to sane ranges). All of it is recorded in the result.
struct FwSettings {
    gdfwr::fw::EngineOptions engine;
    bool realPlaybackRequired = true;   // setting "fw-proof": real-playback (default) or self-consistent
    bool tracePlayback = true;          // setting "trace-playback": the real playback is recorded at all
    double minSliceMs = 14.0;           // v0.4.7, setting "fw-min-slice-ms": the analysis gets at least this much of every frame
    bool hideWorld = true;              // v0.4.7, setting "fw-hide-world": the level is not drawn behind the progress window
    std::string frameShape = "auto";    // v0.4.9, setting "silent-frame-shape": auto = when the silent replay does not equal the real playback, try it again in the display frames of the real playback;
                                        // always = start with the display frames; off = never (0.4.8)
    bool acceptTransient = true;        // v0.4.5, setting "fw-accept-transient": short settling differences between the silent replay and the real playback do not refuse the measurement
};
FwSettings readFwSettings();

// v0.4.17, setting "use-practice-mode": where this analysis starts. Read from the game BEFORE the analysis takes it over.
struct PracticeStart {
    bool wanted = false;      // the setting is on
    bool active = false;      // ... and the person placed a checkpoint: only the clicks from there on are measured
    int tick = -1;            // the tick of the latest checkpoint
    float x = 0.f;            // and where player 1 was then (0 = not readable)
    std::string why;          // wanted && !active: why there is no checkpoint of the person's
};
PracticeStart readPracticeStart(PlayLayer* pl);

// v0.4.17: the person's checkpoints are set aside while the analysis runs. Every trial of the silent replay clears the game's list of checkpoints
// (removeAllCheckpoints, a restart from the start); it works on a list of its own, and theirs is put back untouched afterwards.
class CheckpointShelf {
public:
    CheckpointShelf() = default;
    CheckpointShelf(CheckpointShelf const&) = delete;
    CheckpointShelf& operator=(CheckpointShelf const&) = delete;
    ~CheckpointShelf() { putBack(); }
    void take(PlayLayer* pl);
    void putBack();           // safe to call any number of times
private:
    PlayLayer* m_pl = nullptr;
    cocos2d::CCArray* m_theirs = nullptr;
};

class FwAnalysisJob {
public:
    FwAnalysisJob(PlayLayer* pl, gdfwr::GdfwrFile file, FwSettings settings);
    ~FwAnalysisJob();

    bool pump(double budgetMs);   // runs for about budgetMs; true when finished (also when it failed or was cancelled)
    void cancel();
    // v0.4.8 (save point): stops like cancel() and says so. The windows that are finished are kept and shown; the result is incomplete, and the next Analyze of the same macro
    // continues from it (the engine takes over finished windows of an earlier run of the same measurement).
    void savePoint();
    bool savePointRequested() const { return m_savePoint; }
    int windowsMeasured() const;                 // windows that are finished so far (exact or at least), live
    int windowsResumed() const { return m_resumedWindows; }   // windows of an earlier, stopped run of this macro that this run starts from (an upper bound: the engine checks them)
    std::string statusText() const;
    float progress() const;

    bool finished() const { return m_finished; }
    // The baseline gate refused (or the run stopped before the baseline was proven): NOTHING was measured and the file was not touched.
    bool nothingMeasured() const { return m_nothing; }
    bool cancelled() const { return m_cancelled; }
    bool stoppedEarly() const { return m_stoppedEarly; }   // a result exists but it is incomplete (budget, cancel, desync): see message()
    std::string const& message() const { return m_message; }
    std::string const& code() const { return m_code; }
<<<<<<< HEAD
    // v0.5.0 (Verify = engine.baselineOnly): the answer. Nothing of the file is changed by such a job.
    gdfwr::VerifyReport const& verifyResult() const { return m_verify; }
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    // The comparison with the real playback (only when the gate refused for a reason that comparison can explain, and the setting is on).
    bool haveReport() const { return m_haveReport; }
    gdfwr::TraceReport const& report() const { return m_report; }
    // Lines for the result screen: what the baseline was proven against, in words.
    std::vector<std::string> const& proofLines() const { return m_proof; }
    // v0.4.4 (probe): what the silent replay did in different set-ups next to what the REAL game did (empty = the probe did not run). Also in the file named below.
    std::vector<std::string> const& probeLines() const { return m_probe.lines; }
    std::string const& probeFileName() const { return m_probe.fileName; }

    gdfwr::GdfwrFile takeFile() { return std::move(m_file); }   // valid when !nothingMeasured()
    gdfwr::GdfwrFile const& fileRef() const { return m_file; }
    void releaseGame(bool resetLevel) { showWorld(); if (m_lock) m_lock->release(resetLevel); m_shelf.putBack(); }
    // v0.4.17: one line for the start of the analysis ("" = Use Practice Mode is off)
    std::string practiceNotice() const;

private:
    void finalize();
    void buildFile();
    std::vector<std::string> practiceLines(int endTick) const;   // v0.4.17: what "Use Practice Mode" did, in words
    int measuredInRange() const;                                 // v0.4.17: finished windows of the section this run measures
    void explainRefusal(gdfwr::fw::BaselineFailure const& f);
    void runProbeStep();   // v0.4.4
    std::unique_ptr<gdfwr::fw::Engine> makeEngine();   // v0.4.9: the engine of this job (also the second one, when the baseline is tried again in display frames)
    void planFrames();                                 // v0.4.9: the frame shape of the last real playback, for the silent replay
    bool retryWithoutPractice();                       // Use Practice Mode: true = the baseline failed in Practice Mode and a new engine tries without it
<<<<<<< HEAD
    bool retryUnsettled();                             // v0.5.0 (Verify): follow the run a little further when a settling could not be seen to heal
    void finishVerify();
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    bool retryWithFrames();                            // v0.4.9: true = the baseline did not equal the real playback and a new engine now tries it in display frames
    void hideWorld();      // v0.4.7: stop drawing the level objects while the analysis runs (the simulation does not need them drawn)
    void showWorld();      // ... and draw them again; safe to call any number of times

    PlayLayer* m_pl;
    gdfwr::GdfwrFile m_file;
    FwSettings m_set;
    PracticeStart m_practice;                         // v0.4.17
    CheckpointShelf m_shelf;                          // v0.4.17: before the lock: destroyed after it
    std::unique_ptr<GameLock> m_lock;                 // before everything that uses the game: destroyed after it
    std::unique_ptr<RealEngineSimulator> m_sim;
    std::vector<int> m_captureTicks;                  // v0.4.17
    std::unique_ptr<gdfwr::fw::CheckpointSimulator> m_tier;   // v0.4.17: null unless Use Practice Mode is on
    bool m_practiceDropped = false;                   // the baseline failed in Practice Mode: this analysis runs without checkpoints
    std::vector<gdfwr::Action> m_actions;
    uint64_t m_macroHash = 0;
    std::unique_ptr<gdfwr::fw::Engine> m_engine;
    gdfwr::fw::EngineOptions m_opt;          // v0.4.9: what the engine was made from (a second engine is made from the same)
    gdfwr::fw::ResultHeader m_header;
    bool m_framesTried = false;              // v0.4.9: the baseline was tried again in display frames
    std::string m_singleStepFailure;         // ... and this is what the first try (one update() call per tick) said
    std::string m_singleStepCode;            // v0.4.10: ... and the code of that refusal
    SilentRunFacts m_firstRun;               // v0.4.10: the full silent run of the first try (its comparison with the real playback is written next to the second one's)
    bool m_haveFirstRun = false;
    bool m_finished = false, m_nothing = false, m_cancelled = false, m_stoppedEarly = false;
    bool m_savePoint = false;     // v0.4.8
    int m_resumedWindows = 0;     // v0.4.8
<<<<<<< HEAD
    int m_verifyStop = INT_MAX;   // v0.5.0: the tick Verify was asked to stop at
    bool m_extended = false;      // v0.5.0
    gdfwr::VerifyReport m_verify;
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    std::string m_message, m_code;
    gdfwr::TraceReport m_report;
    bool m_haveReport = false;
    std::vector<std::string> m_proof;
    std::vector<gdfwr::fw::InputEvent> m_inputs;   // v0.4.4: a copy of the macro's inputs as the baseline replays them (the engine takes its own)
    ProbeResult m_probe;                           // v0.4.4
    cocos2d::CCNode* m_hiddenLayer = nullptr;      // v0.4.7: the layer that was hidden (null = nothing hidden); kept alive with retain() while hidden
};

}  // namespace gdfwr::game
