#include "Panel.hpp"

#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <asp/fs/Path.hpp>
#include <asp/fs/std.hpp>

#include <algorithm>
#include <climits>
#include <ctime>
#include <map>
#include <unordered_set>

#include "Overlays.hpp"
#include "PitchPopup.hpp"
<<<<<<< HEAD
#include "RecordingsPopup.hpp"
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
#include "Skin.hpp"
#include "core/FileIO.hpp"
#include "core/Formats.hpp"
#include "core/Session.hpp"
<<<<<<< HEAD
#include "core/Verify.hpp"
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
#include "game/Bridge.hpp"
#include "core/Original.hpp"
#include "game/FwJob.hpp"
#include "game/Jobs.hpp"

using namespace geode::prelude;
namespace G = gdfwr::game;

namespace gdfwr::ui {
namespace {

G::State& S() { return G::State::get(); }
void refreshPanel();  // defined after the panel class

std::tm localNow() { return G::localTime(); }

// Part 8, 8.3: anything that would replace an unsaved document asks first.
void ensureSaved(std::function<void()> proceed) {
    if (!S().file || !S().dirty) return proceed();
    createQuickPopup("Unsaved recording", "The current recording has unsaved changes.\nCancel and use Save first, or discard it.",
                     "Cancel", "Discard", [proceed](FLAlertLayer*, bool discard) { if (discard) proceed(); });
}

void pickFile(file::PickMode mode, std::string const& desc, std::vector<std::string> const& exts,
              std::filesystem::path const& def, std::function<void(std::filesystem::path)> cb) {
    file::FilePickOptions o;
    o.defaultPath = asp::fs::Path::fromStdPath(def);
auto& filter = o.filters.emplace_back();
filter.description = desc;
for (auto const& e : exts) filter.files.insert("*" + e);
    async::spawn(file::pick(mode, o), [cb](Result<std::optional<asp::fs::Path>> r) {
        if (r.isErr()) return G::alertBox("File dialog", "The file dialog failed.");
        auto picked = r.unwrap();
        if (!picked) return;  // empty = the user cancelled: nothing happens
        auto nativePath = picked->toStdPath();
        if (nativePath.isErr()) return G::alertBox("File dialog", "The selected path could not be converted.");
        cb(nativePath.unwrap());
    });
}

// ---- document operations ------------------------------------------------------------------------------------------
void writeTo(std::filesystem::path const& p) {
    auto r = gdfwr::saveAtomic(p, *S().file);
    if (!r.ok) return G::alertBox("Could not save", r.errorText);  // SAVE_WRITE_FAILED: the old file is unchanged
    S().path = p;
    S().dirty = false;
    G::notify("Saved: " + p.filename().string());
    refreshPanel();
}
void doSave(bool asNew) {
    if (!S().file) return;
    if (!asNew && !S().path.empty()) return writeTo(S().path);
    auto def = G::recordingsDir() / gdfwr::defaultFileName(S().file->level.name, localNow(), true, ".gdfwr");
    pickFile(file::PickMode::SaveFile, "GDFWR recording", {".gdfwr"}, def, [](std::filesystem::path p) {
        if (p.extension() != ".gdfwr") p += ".gdfwr";
        writeTo(p);
    });
}

void loadFrom(std::filesystem::path const& p) {
    std::vector<uint8_t> bytes;
    if (!gdfwr::readWholeFile(p, bytes)) return G::alertBox("Load", "The file could not be read.");
    auto r = gdfwr::parse(bytes.data(), bytes.size());
    if (!r.ok) return G::alertBox("Load", G::describeCode(r.errorCode) + "\n" + r.errorText);
    std::vector<gdfwr::Warning> warn = r.loadWarnings;
    if (auto* pl = PlayLayer::get()) {  // Part 8, 8.5.1 step 6
        auto m = gdfwr::compareLevel(r.file.level, true, pl->m_level->m_levelID.value(), G::levelHash(pl->m_level));
        gdfwr::applyLevelMatch(r.file, m, warn);
    }
    S().file = std::move(r.file);
    S().path = p;
    S().dirty = false;  // Load never marks a file VERIFIED by itself
    if (!warn.empty()) {
        std::string t;
        for (auto const& w : warn) t += "- " + G::describeCode(w.code) + "\n";
        G::alertBox("Loaded with warnings", t);
    } else {
        G::notify("Loaded: " + p.filename().string());
    }
    refreshPanel();
}

void runAnalyze();  // defined below
void finishImport(gdfwr::ImportResult res, std::filesystem::path const& src) {
    if (!res.ok) return G::alertBox("Import refused", G::describeCode(res.errorCode) + "\n" + res.errorText);
    S().file = std::move(res.file);
    S().path.clear();
    S().dirty = true;  // an import is a new, unsaved document
    std::string t = "Imported " + std::to_string(S().file->macro.events.size()) + " events from " + src.filename().string() + ".\n";
    for (auto const& w : S().file->header.warnings) t += "- " + G::describeCode(w.code) + "\n";
    t += "\nThe file is NOT_VERIFIED. Analyze it now? Analyze checks the macro first, then measures every click.";
    refreshPanel();
    createQuickPopup("Import finished", t, "Later", "Analyze", [](FLAlertLayer*, bool yes) {
        if (yes) runAnalyze();  // 8.6.8: the verification is step 1 of Analyze, there is no separate Verify
    });
}
void importFrom(std::filesystem::path const& p) {
    auto* pl = PlayLayer::get();
    if (!pl) return G::alertBox("Import", "Open the level first.");
    std::vector<uint8_t> bytes;
    if (!gdfwr::readWholeFile(p, bytes)) return G::alertBox("Import", "The file could not be read.");
    auto const* reader = gdfwr::detectReader(bytes.data(), bytes.size(), p.extension().string());
    if (!reader) return G::alertBox("Import", G::describeCode("IMPORT_UNKNOWN_FORMAT"));  // content first, extension second
    auto parsed = reader->parse(bytes.data(), bytes.size());
    if (!parsed.ok) return G::alertBox("Import", G::describeCode(parsed.errorCode) + "\n" + parsed.errorText);
    gdfwr::ImportOptions o;
    o.haveLoadedLevel = true;
    o.levelId = pl->m_level->m_levelID.value();
    o.levelName = std::string(pl->m_level->m_levelName);
    o.levelHash = G::levelHash(pl->m_level);
    o.levelVersion = pl->m_level->m_levelVersion;
    o.levelTwoPlayer = G::isTwoPlayer(pl);
    o.gameVersion = Loader::get()->getGameVersion();
    o.modVersion = GDFWR_VERSION;
    o.sourceFileName = p.filename().string();
    o.nowUtc = std::time(nullptr);
    auto res = gdfwr::importMacro(parsed.macro, o);
    if (!res.ok && res.askLevelMismatch) {  // 8.6.6: ask again, then flag the file LEVEL_MISMATCH
        auto macro = parsed.macro;
        createQuickPopup("Different level", "This macro was recorded on a different level.\nImport it anyway?", "Cancel", "Import anyway",
                         [macro, o, p](FLAlertLayer*, bool yes) mutable {
                             if (!yes) return;
                             o.acceptLevelMismatch = true;
                             finishImport(gdfwr::importMacro(macro, o), p);
                         });
        return;
    }
    finishImport(std::move(res), p);
}

void doExport() {
    if (!S().file) return;
    bool mismatch = false;
    if (auto* pl = PlayLayer::get())
        mismatch = gdfwr::compareLevel(S().file->level, true, pl->m_level->m_levelID.value(), G::levelHash(pl->m_level)) == gdfwr::LevelMatch::Mismatch;
    std::string t = "GDR2 stores the final run only. Not written:\n";
    for (auto const& s : gdfwr::exportLossList(*S().file)) t += "- " + s + "\n";
    for (auto const& w : gdfwr::exportWarnings(*S().file, mismatch)) t += "! " + w.code + ": " + w.detail + "\n";
    createQuickPopup("Export to GDR2", t, "Cancel", "Export", [](FLAlertLayer*, bool yes) {
        if (!yes) return;
        std::string base = gdfwr::defaultFileName(S().file->level.name, localNow(), false, ".gdr2");
        pickFile(file::PickMode::SaveFile, "GDR2 macro", {".gdr2"}, G::recordingsDir() / base, [](std::filesystem::path p) {
            if (p.extension().empty()) p += ".gdr2";
            auto bytes = gdfwr::exportGdr2(*S().file, 0);  // frame offset: per format, from test I-5 (D9); 0 until measured
            std::string err;
            if (!gdfwr::writeAtomicBytes(p, bytes, true, &err)) return G::alertBox("Export failed", err);
            auto chk = gdfwr::exportCheck(*S().file, bytes);
            if (!chk.empty()) return G::alertBox("Export check failed", "EXPORT_CHECK_FAILED: the written file does not read back correctly.");
            G::notify("Exported: " + p.filename().string());
        });
    });
}

// ---- analyze flow ------------------------------------------------------------------------------------------------------------
// ONE job (game/FwJob.hpp): it replays the unchanged macro with the real game engine, proves that the replay repeats itself and agrees with the original run,
// and only then measures the windows. The macro is never changed (there is no Fit any more) and nothing is tuned until a check passes.
struct Flow {
    PlayLayer* pl = nullptr;
    std::unique_ptr<G::FwAnalysisJob> job;
};

void endFlow(std::shared_ptr<Flow> f) {
    if (!f->job) return;
    f->job->releaseGame(true);  // put the game back: level restarted, practice mode as before, own update loop resumed
    f->job.reset();
}

std::vector<std::string> splitLines(std::string const& msg) {
    std::vector<std::string> rows;
    size_t pos = 0;
    while (pos <= msg.size()) {
        size_t nl = msg.find('\n', pos);
        rows.push_back(msg.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return rows;
}

// The baseline gate refused: NOTHING was measured and the file was not touched. The message names the first difference; when the real playback explains
// it, the comparison with it follows (it needs a popup that scrolls and can be copied).
void showRefusal(std::shared_ptr<Flow> f) {
    std::string msg = f->job->message();
    bool haveReport = f->job->haveReport();
    bool haveProbe = !f->job->probeLines().empty();   // v0.4.4: the silent replay against the real game's last playback (see game/Probe.hpp)
    std::vector<std::string> rows = splitLines(msg);
    if (haveReport) {
        rows.push_back("");
        for (auto const& l : f->job->report().popup) rows.push_back(l);
    }
    if (haveProbe) {
        rows.push_back("");
        for (auto const& l : f->job->probeLines()) rows.push_back(l);
    }
    endFlow(f);
    if (!haveReport && !haveProbe) return G::alertBox("Nothing was measured", msg);
    ChoicePopup::create("Nothing was measured", rows, "Close", "OK", [](bool) {})->show();
}

// v0.4.8: a save point is a stopped analysis that the person asked to keep. The result is in the open file already; a file that is on disk is written now, so the save point
// survives leaving the level or the game. A file without a name is kept in memory (it stays marked unsaved) and the message says how to write it.
void keepSavePoint(std::string const& message) {
    if (!S().file) return;
    if (S().path.empty()) return G::notify(message + " It is kept in the open file: use Save to write it to disk.", false);
    auto r = gdfwr::saveAtomic(S().path, *S().file);
    if (!r.ok) return G::notify(message + " It could not be written to disk (" + r.errorText + "): use Save.", false);
    S().dirty = false;
    refreshPanel();
    G::notify(message + " Saved: " + S().path.filename().string(), false);
}

void onAnalyzeDone(std::shared_ptr<Flow> f) {
    auto& job = *f->job;
    if (job.nothingMeasured()) {
        if (job.cancelled() && !job.haveReport()) {
            endFlow(f);
            G::notify("Analysis cancelled: nothing was measured.");
            return;
        }
        return showRefusal(f);
    }
    bool early = job.stoppedEarly(), wasCancelled = job.cancelled(), savePoint = job.savePointRequested();
    std::string why = job.message();
    std::vector<std::string> extra = job.proofLines();
    if (savePoint && early) extra.insert(extra.begin(), why);   // v0.4.8: the result screen says what this is, first
    S().file = job.takeFile();
    S().dirty = true;
    endFlow(f);
    refreshPanel();
    if (S().file->analysis) ResultPopup::create(*S().file, extra)->show();
    if (savePoint && early) return keepSavePoint(why);          // v0.4.8: kept, shown and (with a file on disk) saved; not an error
    if (early) G::alertBox(wasCancelled ? "Analysis cancelled" : "Analysis stopped", why);
}

void startAnalyze(std::shared_ptr<Flow> f) {
    f->job = std::make_unique<G::FwAnalysisJob>(f->pl, *S().file, G::readFwSettings());
    if (auto note = f->job->practiceNotice(); !note.empty()) G::notify(note, false);   // v0.4.17
    ProgressPopup::Hooks h;
    h.pump = [f](double ms) { return f->job->pump(ms); };
    h.status = [f]() { return f->job->statusText(); };
    h.progress = [f]() { return f->job->progress(); };
    h.cancel = [f]() { f->job->cancel(); };
    h.savePoint = [f]() { f->job->savePoint(); };                      // v0.4.8: stop, keep what is measured, show it; Analyze continues from there
    h.canSavePoint = [f]() { return f->job->windowsMeasured() > 0; };
    h.done = [f]() { onAnalyzeDone(f); };
    if (f->job->windowsResumed() > 0)                                  // v0.4.8: the open file has a stopped analysis of this macro: this run starts from it
        G::notify("Continuing from the save point: " + std::to_string(f->job->windowsResumed()) + " finished window(s) are kept if the macro and the settings are unchanged.", false);
    ProgressPopup::create("Analyze: measuring the windows with the game", std::move(h))->show();
}

// The silent replay is compared with a real playback of this exact macro (setting "fw-proof"). Say so BEFORE the game is taken over for minutes, not after.
<<<<<<< HEAD
std::string proofPreflight(bool verify = false) {
=======
std::string proofPreflight() {
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    auto const& s = S();
    if (!s.file || !G::readFwSettings().realPlaybackRequired) return "";
    if (!Mod::get()->getSettingValue<bool>("trace-playback"))
        return "The settings ask for the silent replay to be compared with a real playback, but \"Record the real playback and compare it\" is off. Turn it on, or set the baseline proof to \"self-consistent\".";
    uint64_t hash = gdfwr::computeMacroHash(s.file->macro);
    std::string why = gdfwr::realPlaybackProblem(&s.trace, hash, s.file->level.levelId);
<<<<<<< HEAD
    if (!why.empty() && verify)
        return "Verify follows the rules of Analyze: the silent replay is compared with a real playback of this exact macro, and there is none (" + why +
               ").\n\nAn edit makes a new macro. Press Replay, let it run to the end of the level (or until it dies), then press Verify again.";
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    if (!why.empty())
        return "Analyze compares its silent replays with a real playback of this exact macro, and there is none (" + why + ").\n\nPlay the macro with Replay until the level is completed, then press Analyze again.";
    // v0.4.4: a real playback that DIED is not a reason to stop here. It is the strongest evidence there is about the silent replay (the real game died where the
    // silent replay may not), and refusing beforehand hid exactly that: Analyze now runs, compares, says where the two differ and writes the probe file.
    return "";
}

// Why Analyze is not possible right now (empty = it is). One place for the button state and for the "Analyze now?" after an import.
std::string analyzeReason() {
    auto& s = S();
    auto* pl = PlayLayer::get();
    if (s.session.unfinished()) return "Stop recording first.";
    if (s.sim.active) return "An analysis is running.";
    if (!s.file) return "No recording is open.";
    if (!s.file->macro.finalRun.exists) return "This recording has no final run.";
    if (!pl) return "Open the level first.";
    auto lm = gdfwr::compareLevel(s.file->level, true, pl->m_level->m_levelID.value(), G::levelHash(pl->m_level));
    if (lm == gdfwr::LevelMatch::Mismatch) return "The file belongs to a different level (LEVEL_MISMATCH).";
    return gdfwr::analysisGate(*s.file, true);
}

// v0.3.6: the result of the open file is up to date (it is not STALE after an edit and it was not cancelled half way). Analyze asks before it replaces
// such a result: it takes minutes, and pressing the button again by accident threw a good result away.
bool analysisIsCurrent() {
    auto const& s = S();
    return s.file && s.file->analysis && !s.file->analysis->stale && !s.file->analysis->incomplete;
}

// ---- Continue after Stop (v0.3.6) -----------------------------------------------------------------------------------------------
// Stop ends the session and makes the document; "Resume Rec" then said "Nothing is being recorded". The session of a recording that the USER stopped is
// kept (State::resumable), and Continue Rec puts it back: it is armed, like after a pause, and the next restart, death or checkpoint load starts a new
// segment that goes on with everything that was captured before. Empty = it can be continued; otherwise the reason why not.
std::string continueReason() {
    auto& s = S();
    auto* pl = PlayLayer::get();
    if (s.session.unfinished() || !s.resumable) return "Nothing is being recorded. Press Record to start a recording.";
    if (s.sim.active) return "An analysis is running.";
    if (!pl) return "Open the level first.";
    if (int64_t(pl->m_level->m_levelID.value()) != s.resumableLevelId) return "The stopped recording belongs to another level.";
    if (!s.file || s.file->macro.macroHash != s.resumableHash)
        return "The stopped recording was edited or replaced after Stop (edit, load or import), so it cannot be continued. Press Record to start a new one.";
    return "";
}
void continueRecording() {
    auto& s = S();
    if (!continueReason().empty()) return;
    s.session = *s.resumable;
    if (!s.session.reopen()) {
        s.session.abandon();
        s.resumable.reset();
        return G::alertBox("Continue recording", "This recording cannot be continued.");
    }
    s.resumable.reset();
    s.file.reset();   // the document of the Stop: the session holds everything and makes the document again at the next Stop
    s.path.clear();
    s.dirty = false;
    G::notify("Recording continued: restart the level (or load a checkpoint) to go on capturing.");
}

void requestAnalyze(bool closePanel);   // defined after the panel class

// Analyze is ONE process: the game replays the unchanged macro, the replay is proven (repeats itself, agrees with the original run), then every
<<<<<<< HEAD
// input is measured by running the game with that input moved. Analyze needs no separate verify step (the click editor's Verify runs only the first part, on an edit).
=======
// input is measured by running the game with that input moved. There is no separate Verify control.
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
void runAnalyze() {
    if (!PlayLayer::get() || !S().file || S().sim.active) return;
    if (auto why = analyzeReason(); !why.empty()) return G::alertBox("Analyze", why);
    // a playback that is still running ends here. Its trace is kept (it is the evidence the silent replay is compared with)
    if (S().replay.active) G::stopReplay("Replay stopped: Analyze was started.", gdfwr::TraceEnd::Analyze);
    if (auto why = proofPreflight(); !why.empty()) return G::alertBox("Analyze needs a real playback", why);
    auto* pl = PlayLayer::get();
    if (!pl || !S().file) return;
    if (S().trace.end == gdfwr::TraceEnd::Died && gdfwr::realPlaybackProblem(&S().trace, gdfwr::computeMacroHash(S().file->macro), S().file->level.levelId).empty())
        G::notify("Your last Replay of this macro died: Analyze compares the silent replay with that death, and measures nothing unless it agrees.", false);
    // v0.4.17: nothing to measure after the checkpoint: say so instead of quietly analysing the whole level
    if (auto start = G::readPracticeStart(pl); start.active) {
        auto const events = gdfwr::finalRunEvents(S().file->macro);
        if (std::none_of(events.begin(), events.end(), [&](gdfwr::Event const& e) { return int(e.tick) >= start.tick; }))
            return G::alertBox("Use Practice Mode", "The macro has no click after your latest checkpoint (tick " + std::to_string(start.tick) +
                                                        ").\n\nPlace the checkpoint earlier, or turn Use Practice Mode off.");
    }
    auto f = std::make_shared<Flow>();
    f->pl = pl;
    // a recording that is only exact to `res` ticks (no click-between-frames) is fine: the windows are measured by replaying the level
    int res = S().file->timing.clickResolution;
    if (res > 1) G::notify("Clicks are only exact to " + std::to_string(res) + " ticks: they are replayed as recorded, nothing is moved");
    startAnalyze(f);
}

<<<<<<< HEAD
// ---- Verify an edited click (v0.5.0) ---------------------------------------------------------------------------------------
// The job of Analyze with the baseline gate only: the same repeated replays, the same comparison with a real playback, the same settings. It ends before
// the next click and changes nothing in the file (an edited recording stays NOT_VERIFIED and its old result STALE).
void runVerify(uint32_t seq) {
    if (!PlayLayer::get() || !S().file || S().sim.active) return;
    if (auto why = analyzeReason(); !why.empty()) return G::alertBox("Verify", why);
    if (S().replay.active) G::stopReplay("Replay stopped: Verify was started.", gdfwr::TraceEnd::Analyze);
    if (auto why = proofPreflight(true); !why.empty()) return G::alertBox("Verify needs a real playback", why);
    auto* pl = PlayLayer::get();
    if (!pl || !S().file) return;
    auto set = G::readFwSettings();
    set.engine.baselineOnly = true;
    set.engine.baseline.stopTick = gdfwr::verifyStopTick(S().file->macro, seq);
    set.engine.baseline.subject = "edited macro";
    auto f = std::make_shared<Flow>();
    f->pl = pl;
    f->job = std::make_unique<G::FwAnalysisJob>(pl, *S().file, set);
    ProgressPopup::Hooks h;
    h.pump = [f](double ms) { return f->job->pump(ms); };
    h.status = [f]() { return f->job->statusText(); };
    h.progress = [f]() { return f->job->progress(); };
    h.cancel = [f]() { f->job->cancel(); };
    h.done = [f]() {
        const bool cancelled = f->job->cancelled();
        const gdfwr::VerifyReport report = f->job->verifyResult();
        endFlow(f);
        refreshPanel();
        if (cancelled) return G::notify("Verify cancelled.");
        ChoicePopup::create(report.title, splitLines(report.text), "Close", "OK", [](bool) {})->show();
    };
    ProgressPopup::create("Verify: replaying the edited macro", std::move(h))->show();
}

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
// ---- recording start / pause ---------------------------------------------------------------------------------------------
void startRecording() {
    auto* pl = PlayLayer::get();
    if (!pl) return;
    S().file.reset();  // the old document was saved or discarded by ensureSaved()
    S().path.clear();
    S().dirty = false;
    S().pendingStart = true;
    G::closePauseMenu();
    if (!pl->m_isPracticeMode) pl->togglePracticeMode(true);  // Part 1, 3.1: Record enables Practice Mode
    pl->removeAllCheckpoints();
    pl->resetLevelFromStart();  // the reset hook starts segment 0 at tick 0
    if (S().pendingStart) {
        S().pendingStart = false;
        G::alertBox("Record", "The level could not be restarted.");
    }
    refreshPanel();
}
void beginRecordingFlow() {
    auto* pl = PlayLayer::get();
    if (!pl) return G::alertBox("Record", "Open a level first.");
    auto why = G::unsupportedReason(pl);
    if (!why.empty()) return G::alertBox("Record", why);
    if (S().session.unfinished() || S().sim.active) return;
    ensureSaved([] { startRecording(); });
}

// ---- click editor (Part 1, 3.5) ---------------------------------------------------------------------------------------------
<<<<<<< HEAD
// v0.5.0: every press and release of the final run as a list (removed ones too), tick editing, Remove (the whole click) and Verify.
void requestVerify(uint32_t seq);   // defined below

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
class EditPopup : public Popup {
public:
    static EditPopup* create() {
        auto r = new EditPopup();
        if (r->init()) { r->autorelease(); return r; }
        delete r;
        return nullptr;
    }
protected:
<<<<<<< HEAD
    static constexpr int kRows = 7;
    enum { bPrev = 1, bNext, bM10, bM1, bP1, bP10, bRestore, bRestoreAll, bRemove, bVerify, bPrevFar, bNextFar };
    static constexpr float kColumn[6] = {0.03f, 0.14f, 0.24f, 0.40f, 0.55f, 0.68f};   // click, player, action, tick, ring, note

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    bool init() {
        auto win = CCDirector::get()->getWinSize();
        float w = win.width, h = win.height;
        auto bg = skin::panelBg();
        if (!Popup::init(w, h, bg.file)) return false;
        skin::finishBg(m_bgSprite, bg);
        this->setCloseButtonSpr(skin::iconButton("close", skin::Look::Normal, 22.f), 1.f);
        m_closeBtn->setPosition({skin::kPadL + 14.f, h - skin::kPadT - 14.f});   // inside the border (the popup puts it on the corner, half outside the screen)
        this->setTitle("Edit clicks");
<<<<<<< HEAD
        auto label = [&](char const* font, float scale, float x, float y, float anchorX) {
            auto l = CCLabelBMFont::create("", font);
            l->setScale(scale);
            l->setAnchorPoint({anchorX, 0.5f});
            m_mainLayer->addChildAtPosition(l, Anchor::BottomLeft, {x, y}, false);
            return l;
        };
        m_info = label("chatFont.fnt", 0.55f, w * 0.5f, h * 0.865f, 0.5f);
        m_rowW = w * 0.84f;
        m_rowH = h * 0.056f;
        static char const* const names[6] = {"Click", "Player", "Action", "Tick", "Ring", "Note"};
        for (int i = 0; i < 6; i++) label("goldFont.fnt", 0.45f, w * 0.08f + m_rowW * kColumn[i], h * 0.800f, 0.f)->setString(names[i]);
        for (int i = 0; i < kRows; i++) {
            auto item = CCMenuItemSpriteExtra::create(rowNode(nullptr), this, menu_selector(EditPopup::onRow));
            item->setTag(i);
            m_buttonMenu->addChildAtPosition(item, Anchor::BottomLeft, {w * 0.5f, h * (0.738f - 0.060f * float(i))});
            m_row[size_t(i)] = item;
        }
=======
        m_info = CCLabelBMFont::create("", "chatFont.fnt");
        m_info->setScale(0.7f);
        m_mainLayer->addChildAtPosition(m_info, Anchor::BottomLeft, {w * 0.5f, h * 0.62f}, false);
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        auto put = [&](int tag, CCNode* spr, float fx, float fy) {
            auto b = CCMenuItemSpriteExtra::create(spr, this, menu_selector(EditPopup::onBtn));
            b->setTag(tag);
            m_buttonMenu->addChildAtPosition(b, Anchor::BottomLeft, {w * fx, h * fy});
<<<<<<< HEAD
            return b;
        };
        const float pageY = 0.303f, tickY = 0.208f, actionY = 0.105f;
        // the positions are fractions of the width: on a narrower window than 16:9 the text buttons shrink so that they do not run into each other
        const float btnH = skin::kTextBtnH * std::min(1.f, w / 569.f);
        auto text = [&](char const* t) { return skin::textButton(t, skin::Look::Normal, btnH); };
        put(bPrevFar, text("-10 pages"), 0.17f, pageY);
        put(bPrev, skin::iconButton("chevron_left", skin::Look::Normal, h * 0.075f), 0.36f, pageY);
        put(bNext, skin::iconButton("chevron_right", skin::Look::Normal, h * 0.075f), 0.64f, pageY);
        put(bNextFar, text("+10 pages"), 0.83f, pageY);
        m_pageLabel = label("chatFont.fnt", 0.55f, w * 0.5f, h * pageY, 0.5f);
        put(bM10, text("-10"), 0.09f, tickY);
        put(bM1, text("-1"), 0.22f, tickY);
        put(bP1, text("+1"), 0.35f, tickY);
        put(bP10, text("+10"), 0.48f, tickY);
        put(bRestore, text("Restore"), 0.65f, tickY);
        put(bRestoreAll, text("Restore all"), 0.86f, tickY);
        m_remove = put(bRemove, actionSprite(bRemove, false), 0.28f, actionY);
        m_verify = put(bVerify, actionSprite(bVerify, false), 0.56f, actionY);
        auto close = CCMenuItemSpriteExtra::create(text("Close"), this, menu_selector(EditPopup::onClose));
        m_buttonMenu->addChildAtPosition(close, Anchor::BottomLeft, {w * 0.84f, h * actionY});
        this->reload();
        if (!m_rows.empty()) m_sel = m_rows.front().seq;
        this->show1("");
        return true;
    }

    CCNode* actionSprite(int tag, bool enabled) {
        auto win = CCDirector::get()->getWinSize();
        return skin::chipButton(tag == bRemove ? "trash" : "check", tag == bRemove ? "Remove" : "Verify", enabled ? skin::Look::Normal : skin::Look::Off,
                                win.width * 0.24f, win.height * 0.085f);
    }

    // One row of the list; nullptr = an empty box of the same size.
    CCNode* rowNode(gdfwr::EditRow const* r) {
        auto box = CCNode::create();
        box->setContentSize(CCSize(m_rowW, m_rowH));
        box->setAnchorPoint({0.5f, 0.5f});
        if (!r) return box;
        if (auto chip = skin::nineSlice(r->seq == m_sel ? "hud_chip_active" : "hud_chip", skin::kChip, CCSize(m_rowW, m_rowH))) {
            chip->setPosition({m_rowW * 0.5f, m_rowH * 0.5f});
            box->addChild(chip, 0);
        }
        auto cell = [&](int col, std::string const& t) {
            auto l = CCLabelBMFont::create(t.c_str(), "chatFont.fnt");
            l->setScale(0.55f);
            l->setAnchorPoint({0.f, 0.5f});
            l->setPosition({m_rowW * kColumn[col], m_rowH * 0.5f});
            l->limitLabelWidth(m_rowW * ((col < 5 ? kColumn[col + 1] : 1.f) - kColumn[col]) - 4.f, 0.55f, 0.2f);
            if (r->removed) l->setColor(ccColor3B{150, 150, 150});
            else if (r->seq == m_sel) l->setColor(ccColor3B{255, 230, 90});   // also without the textures
            box->addChild(l, 1);
        };
        std::string note = r->removed ? "removed" : r->tick != r->recorded ? "was " + std::to_string(r->recorded) : r->edited ? "edited" : "";
        if (r->added) note += note.empty() ? "added by the mod" : ", added by the mod";
        cell(0, "#" + std::to_string(r->click));
        cell(1, "P" + std::to_string(r->player + 1));
        cell(2, r->press ? "Press" : "Release");
        cell(3, std::to_string(r->tick));
        cell(4, r->ring);
        cell(5, note);
        return box;
    }

    void reload() { m_rows = gdfwr::editRows(*S().file); }

    int selectedIndex() const {
        for (size_t i = 0; i < m_rows.size(); i++)
            if (m_rows[i].seq == m_sel) return int(i);
        return 0;
    }
    int pages() const { return std::max(1, (int(m_rows.size()) + kRows - 1) / kRows); }

    void show1(std::string const& msg) {
        const int page = selectedIndex() / kRows;
        for (int i = 0; i < kRows; i++) {
            const size_t at = size_t(page * kRows + i);
            const bool used = at < m_rows.size();
            auto item = m_row[size_t(i)];
            item->setNormalImage(rowNode(used ? &m_rows[at] : nullptr));
            item->setVisible(used);
            item->setEnabled(used);
        }
        m_pageLabel->setString(("Page " + std::to_string(page + 1) + " of " + std::to_string(pages())).c_str());
        m_remove->setNormalImage(actionSprite(bRemove, reasonFor(bRemove).empty()));
        m_verify->setNormalImage(actionSprite(bVerify, reasonFor(bVerify).empty()));
        auto const& f = *S().file;
        std::string t = !msg.empty() ? msg
                        : (f.analysis && f.analysis->stale) ? "The result is STALE: the rings show ? until you Analyze again."
                                                            : "Tap a row, then move it, remove its click or verify it.";
        m_info->setString(t.c_str());
        m_info->limitLabelWidth(m_rowW, 0.55f, 0.2f);
    }

    gdfwr::EditRow const* selected() const {
        for (auto const& r : m_rows)
            if (r.seq == m_sel) return &r;
        return nullptr;
    }
    // why Remove / Verify cannot be pressed (empty = they can)
    std::string reasonFor(int tag) const {
        auto const* r = selected();
        if (!r) return "There is no click to select.";
        if (tag == bRemove) return r->removed ? "This click is already removed. Restore brings it back." : "";
        if (!gdfwr::clickIsEdited(S().file->macro, m_sel)) return "Verify checks an edited click: move it or remove it first.";
        return analyzeReason();
    }

    void onRow(CCObject* s) {
        const size_t at = size_t(selectedIndex() / kRows * kRows + static_cast<CCNode*>(s)->getTag());
        if (at >= m_rows.size()) return;
        m_sel = m_rows[at].seq;
        this->show1("");
    }

    void goPage(int delta) {
        if (m_rows.empty()) return;
        const int page = std::clamp(selectedIndex() / kRows + delta, 0, pages() - 1);
        m_sel = m_rows[size_t(page * kRows)].seq;
        this->show1("");
    }

    void onBtn(CCObject* s) {
        const int tag = static_cast<CCNode*>(s)->getTag();
        if (!S().file) return;
        auto& f = *S().file;
        if (tag == bPrev) return goPage(-1);
        if (tag == bNext) return goPage(1);
        if (tag == bPrevFar) return goPage(-10);
        if (tag == bNextFar) return goPage(10);
        auto const* r = selected();
        if (!r) return;
        if (tag == bVerify) {
            if (auto why = reasonFor(bVerify); !why.empty()) return G::alertBox("Verify", why);
            const uint32_t seq = m_sel;
            this->onClose(nullptr);
            return requestVerify(seq);
        }
        std::string msg;
        bool changed = false;
        auto apply = [&](gdfwr::EditOutcome const& o, char const* done) {
            changed = o.ok;
            msg = o.ok ? done : o.error;
        };
        if (tag >= bM10 && tag <= bP10) {
            static const int d[] = {-10, -1, 1, 10};
            if (r->removed) msg = "This click is removed: Restore it first.";
            else apply(gdfwr::moveEvent(f.macro, m_sel, r->tick + d[tag - bM10]), "Moved. The file is NOT_VERIFIED now and the old analysis is STALE.");
        } else if (tag == bRestore) {
            if (!r->edited && !r->removed) msg = "This event was not edited.";
            else apply(gdfwr::restoreEvent(f.macro, m_sel), "Restored.");
        } else if (tag == bRestoreAll) {
            gdfwr::restoreAll(f.macro);
            changed = true;
            msg = "Every click is as recorded.";
        } else if (tag == bRemove) {
            if (auto why = reasonFor(bRemove); !why.empty()) msg = why;
            else apply(gdfwr::removeClick(f.macro, m_sel), "Removed the press and its release. The file is NOT_VERIFIED and the old analysis is STALE.");
        }
        if (changed) {
            gdfwr::applyEditSideEffects(f);
            S().dirty = true;
            this->reload();
        }
=======
        };
        auto mk = [&](int tag, char const* txt, float fx, float fy) { put(tag, skin::textButton(txt), fx, fy); };
        put(1, skin::iconButton("chevron_left", skin::Look::Normal, h * 0.085f), 0.30f, 0.50f);
        put(2, skin::iconButton("chevron_right", skin::Look::Normal, h * 0.085f), 0.70f, 0.50f);
        mk(3, "-10", 0.22f, 0.38f); mk(4, "-1", 0.38f, 0.38f); mk(5, "+1", 0.62f, 0.38f); mk(6, "+10", 0.78f, 0.38f);
        mk(7, "Restore", 0.37f, 0.24f); mk(8, "Restore all", 0.64f, 0.24f);   // x moved apart a little: the text buttons are wider than the old ones
        auto close = CCMenuItemSpriteExtra::create(skin::textButton("Close"), this, menu_selector(EditPopup::onClose));
        m_buttonMenu->addChildAtPosition(close, Anchor::Bottom, {0.f, h * 0.075f});
        m_ev = gdfwr::finalRunEvents(S().file->macro);
        this->show1("Pick an event with < and >, move it with the tick buttons.");
        return true;
    }
    void show1(std::string const& msg) {
        std::string t = msg;
        if (!m_ev.empty()) {
            auto const& e = m_ev[size_t(m_sel)];
            auto const* real = gdfwr::findEvent(S().file->macro, e.seq);
            char b[200];
            std::snprintf(b, sizeof b, "Event %d of %zu:  P%d %s  tick %d  (recorded %d)%s", m_sel + 1, m_ev.size(), e.player + 1,
                          e.type == gdfwr::EventType::Press ? "PRESS" : "RELEASE", e.editedTick, real ? real->tick : e.tick,
                          (e.flags & gdfwr::EventFlag::Synthetic) ? "  [added by the mod]" : "");
            t = std::string(b) + "\n" + msg;
        }
        m_info->setString(t.c_str());
    }
    void onBtn(CCObject* s) {
        int tag = static_cast<CCNode*>(s)->getTag();
        auto& f = *S().file;
        if (m_ev.empty()) return;
        auto const seq = m_ev[size_t(m_sel)].seq;
        std::string msg;
        if (tag == 1) m_sel = std::max(0, m_sel - 1);
        else if (tag == 2) m_sel = std::min(int(m_ev.size()) - 1, m_sel + 1);
        else if (tag >= 3 && tag <= 6) {
            static const int d[] = {-10, -1, 1, 10};
            auto r = gdfwr::moveEvent(f.macro, seq, m_ev[size_t(m_sel)].editedTick + d[tag - 3]);
            if (!r.ok) msg = r.error;
            else { gdfwr::applyEditSideEffects(f); S().dirty = true; msg = "Moved. The file is NOT_VERIFIED now and the old analysis is STALE."; }
        } else if (tag == 7) {
            auto r = gdfwr::restoreEvent(f.macro, seq);
            if (!r.ok) msg = r.error;
            else { gdfwr::applyEditSideEffects(f); S().dirty = true; }
        } else if (tag == 8) {
            gdfwr::restoreAll(f.macro);
            gdfwr::applyEditSideEffects(f);
            S().dirty = true;
        }
        m_ev = gdfwr::finalRunEvents(f.macro);
        m_sel = std::clamp(m_sel, 0, std::max(0, int(m_ev.size()) - 1));
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        this->show1(msg);
        refreshPanel();
    }
    CursorLease m_cursor;   // v0.3.6
<<<<<<< HEAD
    std::vector<gdfwr::EditRow> m_rows;
    std::array<CCMenuItemSpriteExtra*, kRows> m_row{};
    CCMenuItemSpriteExtra *m_remove = nullptr, *m_verify = nullptr;
    CCLabelBMFont *m_info = nullptr, *m_pageLabel = nullptr;
    uint32_t m_sel = 0;
    float m_rowW = 0.f, m_rowH = 0.f;
};

// ---- the panel ------------------------------------------------------------------------------------------------------------------
enum Tag { tRecord = 1, tStop, tPause, tAnalyze, tReplay, tEdit, tPitch, tSave, tSaveAs, tLoad, tImport, tExport, tRecordings, tPathfinder, tPractice };
=======
    std::vector<gdfwr::Event> m_ev;
    int m_sel = 0;
    CCLabelBMFont* m_info = nullptr;
};

// ---- the panel ------------------------------------------------------------------------------------------------------------------
enum Tag { tRecord = 1, tStop, tPause, tAnalyze, tReplay, tEdit, tPitch, tSave, tSaveAs, tLoad, tImport, tExport, tPractice };
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
class GdfwrPanel;
GdfwrPanel* s_panel = nullptr;  // the open panel, cleared by its destructor

class GdfwrPanel : public Popup {
public:
    ~GdfwrPanel() override { if (s_panel == this) s_panel = nullptr; }
    void closePanel() { this->onClose(nullptr); }
    static GdfwrPanel* create() {
        auto r = new GdfwrPanel();
        if (r->init()) { r->autorelease(); s_panel = r; return r; }
        delete r;
        return nullptr;
    }
    void refresh() {
        auto& s = S();
        auto* pl = PlayLayer::get();
        bool rec = s.session.unfinished();
        std::array<std::string, 5> l;
        if (s.file) l[0] = "File: " + (s.path.empty() ? std::string("(not saved yet)") : s.path.filename().string()) + (s.dirty ? "    * unsaved changes" : "");
        else l[0] = "File: none";
        if (s.file) {
            l[1] = "Level: " + s.file->level.name + "  [" + std::to_string(s.file->level.levelId) + "]";
            if (pl) {
                auto m = gdfwr::compareLevel(s.file->level, true, pl->m_level->m_levelID.value(), G::levelHash(pl->m_level));
                if (m == gdfwr::LevelMatch::Mismatch) l[1] += "    LEVEL_MISMATCH";
                if (m == gdfwr::LevelMatch::Changed) l[1] += "    LEVEL_CHANGED";
            }
        } else if (pl) l[1] = "Level: " + std::string(pl->m_level->m_levelName);
        else l[1] = "Level: none loaded";
        if (rec) {
            l[2] = "Recording: ACTIVE";
            l[3] = std::to_string(s.session.liveActionCount()) + " actions so far";
        } else if (s.file) {
            auto const& h = s.file->header;
            char b[200];
            std::snprintf(b, sizeof b, "Recording: %s    Verification: %s%s    Edit: %s    Origin: %s", h.rec == gdfwr::RecStatus::Completed ? "COMPLETED" : "PARTIAL",
                          h.verify == gdfwr::VerifyStatus::Verified ? "VERIFIED" : h.verify == gdfwr::VerifyStatus::Failed ? "FAILED" : "NOT_VERIFIED",
                          h.verify == gdfwr::VerifyStatus::Failed ? (" (tick " + std::to_string(h.verifyFailTick) + ")").c_str() : "",
                          h.edit == gdfwr::EditStatus::Edited ? "EDITED" : "ORIGINAL", h.origin == gdfwr::Origin::Imported ? "IMPORTED" : "RECORDED");
            l[2] = b;
            l[3] = std::string("Analysis: ") + gdfwr::analysisStateName(*s.file) + "    Actions: " + std::to_string(gdfwr::countActions(s.file->macro));
        }
        if (s.file && !s.file->header.warnings.empty()) l[4] = "! " + G::describeCode(s.file->header.warnings[0].code) + (s.file->header.warnings.size() > 1 ? "  (+" + std::to_string(s.file->header.warnings.size() - 1) + " more)" : "");
        for (size_t i = 0; i < l.size(); i++) m_line[i]->setString(l[i].c_str());
        for (auto& [tag, btn] : m_btn) btn->setNormalImage(spriteFor(tag));
    }
protected:
    bool init() {
        auto win = CCDirector::get()->getWinSize();
        float w = win.width, h = win.height;
        auto bg = skin::panelBg();
        if (!Popup::init(w, h, bg.file)) return false;  // fills the whole screen (Part 10)
        skin::finishBg(m_bgSprite, bg);
        this->setCloseButtonSpr(skin::iconButton("close", skin::Look::Normal, 22.f), 1.f);
        m_closeBtn->setPosition({skin::kPadL + 14.f, h - skin::kPadT - 14.f});   // inside the border (the popup puts it on the corner, half outside the screen)
        this->setTitle(std::string("GDFWR - Frame Window Recorder  v") + GDFWR_VERSION);
        // the five status lines sit on a dark inset (added first, so it is behind them)
        if (auto inset = skin::nineSlice("hud_inset", skin::kInset, {w * 0.95f, h * 0.27f}))
            m_mainLayer->addChildAtPosition(inset, Anchor::BottomLeft, {w * 0.5f, h * 0.76f}, false);
        for (size_t i = 0; i < m_line.size(); i++) {
            m_line[i] = CCLabelBMFont::create("", "chatFont.fnt");
            m_line[i]->setScale(0.55f);
            m_line[i]->setAnchorPoint({0.f, 1.f});
            m_mainLayer->addChildAtPosition(m_line[i], Anchor::BottomLeft, {w * 0.04f, h * (0.87f - 0.05f * float(i))}, false);
        }
        struct Col { char const* title; float x; std::vector<int> tags; };
        std::vector<Col> cols = {{"Recorder", 0.17f, {tRecord, tStop, tPause}},
<<<<<<< HEAD
                                 {"Analysis", 0.50f, {tAnalyze, tReplay, tEdit, tPitch, tPractice, tPathfinder}},
                                 {"File", 0.83f, {tSave, tSaveAs, tLoad, tRecordings, tImport, tExport}}};
=======
                                 {"Analysis", 0.50f, {tAnalyze, tReplay, tEdit, tPitch, tPractice}},
                                 {"File", 0.83f, {tSave, tSaveAs, tLoad, tImport, tExport}}};
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        for (auto& c : cols) {
            auto t = CCLabelBMFont::create(c.title, "goldFont.fnt");
            t->setScale(0.6f);
            m_mainLayer->addChildAtPosition(t, Anchor::BottomLeft, {w * c.x, h * 0.60f}, false);
            for (size_t i = 0; i < c.tags.size(); i++) {
                int tag = c.tags[i];
                auto btn = CCMenuItemSpriteExtra::create(spriteFor(tag), this, menu_selector(GdfwrPanel::onBtn));
                btn->setTag(tag);
                m_buttonMenu->addChildAtPosition(btn, Anchor::BottomLeft, {w * c.x, h * (0.535f - 0.092f * float(i))});
                m_btn[tag] = btn;
            }
        }
        auto close = CCMenuItemSpriteExtra::create(skin::textButton("Close"), this, menu_selector(GdfwrPanel::onClose));
<<<<<<< HEAD
        m_buttonMenu->addChildAtPosition(close, Anchor::BottomLeft, {w * 0.17f, h * 0.075f});   // under "Recorder": the Analysis column reaches the bottom row
=======
        m_buttonMenu->addChildAtPosition(close, Anchor::Bottom, {0.f, h * 0.075f});
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        this->refresh();
        return true;
    }
    void onBtn(CCObject* sender) {
        int tag = static_cast<CCNode*>(sender)->getTag();
        if (auto why = reasonFor(tag); !why.empty()) return G::alertBox("Not available", why);  // disabled = grey, and tapping says why (8.3)
        switch (tag) {
            case tRecord: this->onClose(nullptr); beginRecordingFlow(); return;
            case tStop: G::finishRecording(PlayLayer::get(), gdfwr::EndReason::Stopped); break;
            case tPause: togglePauseRecording(); break;
            case tAnalyze: requestAnalyze(true); return;   // v0.3.6: asks first when the result is already up to date
            case tReplay: {
                std::string err;
                if (!G::startReplay(PlayLayer::get(), err)) return G::alertBox("Replay", err);
                this->onClose(nullptr);
                if (!S().replay.plan.numbers) G::notify(S().replay.plan.note, false);   // e.g. "No analysis yet: the replay shows the macro only."
                return;
            }
            case tEdit: EditPopup::create()->show(); return;
            case tPitch: openPitchPopup(); return;
<<<<<<< HEAD
            case tRecordings: openRecordings([](std::filesystem::path p) { ensureSaved([p] { loadFrom(p); }); }); return;
            case tPathfinder: return;   // v0.5.0: a placeholder, no logic yet
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
            case tPractice: {   // v0.4.17
                const bool on = !Mod::get()->getSettingValue<bool>("use-practice-mode");
                Mod::get()->setSettingValue<bool>("use-practice-mode", on);
                if (on) G::notify("Analyze now places checkpoints by itself, so trials start shortly before each click. A Practice Mode checkpoint of yours (placed after Replay) limits it to the clicks after it.", false);
                break;
            }
            case tSave: doSave(false); break;
            case tSaveAs: doSave(true); break;
            case tLoad: pickFile(file::PickMode::OpenFile, "GDFWR recording", {".gdfwr"}, G::recordingsDir(), [](std::filesystem::path p) { ensureSaved([p] { loadFrom(p); }); }); break;
            case tImport: pickFile(file::PickMode::OpenFile, "Macro files", {".gdr2", ".gdr", ".xd"}, {}, [](std::filesystem::path p) { ensureSaved([p] { importFrom(p); }); }); break;
            case tExport: doExport(); break;
        }
        this->refresh();
    }
private:
    std::string labelFor(int tag) {
        switch (tag) {
            case tRecord: return "Record";
            case tStop: return "Stop";
            case tPause: {
                if (S().session.state() == gdfwr::SessionModel::State::Active) return "Pause Rec";
                return !S().session.unfinished() && S().resumable ? "Continue Rec" : "Resume Rec";   // v0.3.6: a stopped recording can be continued
            }
            case tAnalyze: return analysisIsCurrent() ? "Analyze again" : "Analyze";
            case tReplay: return "Replay";
            case tEdit: return "Edit clicks";
            case tSave: return "Save";
            case tSaveAs: return "Save As";
            case tLoad: return "Load";
            case tImport: return "Import";
            case tPitch: return "Ring pitch";
<<<<<<< HEAD
            case tRecordings: return "Recordings";
            case tPathfinder: return "Pathfinder";
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
            case tPractice: return Mod::get()->getSettingValue<bool>("use-practice-mode") ? "Use Practice: On" : "Use Practice: Off";
            default: return "Export";
        }
    }
    // v0.4.4: one row = a chip with the round icon of the button and its caption (texture set of resources/). The chip is the touch area.
    char const* iconFor(int tag) {
        switch (tag) {
            case tRecord: return "record";
            case tStop: return "stop";
            case tPause: return S().session.state() == gdfwr::SessionModel::State::Active ? "pause" : "play";   // the picture shows what the button does
            case tAnalyze: return "analyze";
            case tReplay: return "replay";
            case tEdit: return "edit";
            case tPitch: return "pitch";
<<<<<<< HEAD
            case tRecordings: return "library";
            case tPathfinder: return "pathfinder";
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
            case tPractice: return "play";
            case tSave: return "save";
            case tSaveAs: return "save_as";
            case tLoad: return "load";
            case tImport: return "import";
            default: return "export";
        }
    }
    // On = the thing the button starts is going on right now (recording, paused, a replay, an analysis); Off = reasonFor() says why it cannot be pressed
    // (a tap on an Off button still explains why, see onBtn). On wins over Off: "Record" while recording is disabled, but it is the lit one.
    skin::Look lookFor(int tag) {
        auto& s = S();
        using St = gdfwr::SessionModel::State;
        bool active = false;
        switch (tag) {
            case tRecord: active = s.session.unfinished(); break;
            case tPause: active = s.session.state() == St::Suspended || s.session.state() == St::Armed; break;
            case tReplay: active = s.replay.active; break;
            case tAnalyze: active = s.sim.active; break;
            case tPractice: active = Mod::get()->getSettingValue<bool>("use-practice-mode"); break;
            default: break;
        }
        if (active) return skin::Look::On;
        return reasonFor(tag).empty() ? skin::Look::Normal : skin::Look::Off;
    }
    CCNode* spriteFor(int tag) {
        auto win = CCDirector::get()->getWinSize();
        return skin::chipButton(iconFor(tag), labelFor(tag), lookFor(tag), win.width * 0.27f, win.height * 0.082f);
    }
    // Part 8, 8.3: the reason why a button is off (empty = enabled)
    std::string reasonFor(int tag) {
        auto& s = S();
        auto* pl = PlayLayer::get();
        bool rec = s.session.unfinished(), has = s.file.has_value();
        bool final = has && s.file->macro.finalRun.exists;
        switch (tag) {
            case tRecord: return rec ? "Already recording." : s.sim.active ? "An analysis is running." : G::unsupportedReason(pl);
            case tStop: return rec ? "" : "Nothing is being recorded.";
            case tPause:
                if (!rec) return continueReason();   // v0.3.6: after Stop this is the reason why the recording cannot be continued ("" = it can)
                if (s.session.state() == gdfwr::SessionModel::State::Armed) return "Already armed: restart the level (or load a checkpoint) to go on capturing.";
                return "";
            case tAnalyze: return analyzeReason();
            case tReplay: {   // a replay only needs a macro: no analysis, no verification (so the user can watch whether it passes)
                if (rec || !pl) return rec ? "Stop recording first." : "Open the level first.";
                if (s.sim.active) return "An analysis is running.";
                if (!has) return "There is no macro. Record or load one first.";
                return gdfwr::buildReplayPlan(*s.file).reason;
            }
            case tEdit: return rec ? "Stop recording first." : final ? "" : "No final run to edit.";
            case tSave: case tSaveAs: case tExport: return rec ? "Stop recording first." : final ? "" : "No recording is open.";
<<<<<<< HEAD
            case tLoad: case tRecordings: return rec ? "Stop recording first." : "";
            case tImport: return rec ? "Stop recording first." : pl ? "" : "Open the level first.";
            case tPitch: return {};  // ring pitch is always configurable
            case tPractice: return s.sim.active ? "An analysis is running." : "";
            case tPathfinder: return "Pathfinder is not available yet.";   // always off
=======
            case tLoad: return rec ? "Stop recording first." : "";
            case tImport: return rec ? "Stop recording first." : pl ? "" : "Open the level first.";
            case tPitch: return {};  // ring pitch is always configurable
            case tPractice: return s.sim.active ? "An analysis is running." : "";
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
        }
        return {};
    }
    CursorLease m_cursor;   // v0.3.6: the panel can be opened with its hotkey on a level that runs, where the cursor is hidden
    std::map<int, CCMenuItemSpriteExtra*> m_btn;
    std::array<CCLabelBMFont*, 5> m_line{};
};

// v0.3.6: Analyze asks first when the result of this file is already up to date (setting "ask-before-reanalyze", on by default).
void requestAnalyze(bool closePanel) {
    auto go = [closePanel] {
        if (closePanel && s_panel) s_panel->closePanel();
        runAnalyze();
    };
    if (analysisIsCurrent() && Mod::get()->getSettingValue<bool>("ask-before-reanalyze")) {
        createQuickPopup("Analyze again?",
                         "This recording is already analyzed and the result is up to date.\nAnalyzing again takes a while and replaces that result.\n\nAnalyze it again?",
                         "No", "Analyze again", [go](FLAlertLayer*, bool yes) { if (yes) go(); });
        return;
    }
    go();
}

void refreshPanel() {
    if (s_panel) s_panel->refresh();
}

<<<<<<< HEAD
// The panel covers the level: it closes before the game is taken over (the editor has closed itself already).
void requestVerify(uint32_t seq) {
    if (s_panel) s_panel->closePanel();
    runVerify(seq);
}

=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
}  // namespace

void openPanel() {
    if (S().sim.active) return;
    if (s_panel) return;
    if (auto* p = GdfwrPanel::create()) p->show();
}
void toggleRecording() {
    if (S().sim.active) return;
    if (S().session.unfinished()) G::finishRecording(PlayLayer::get(), gdfwr::EndReason::Stopped);
    else beginRecordingFlow();
    refreshPanel();
}
void togglePauseRecording() {
    auto* pl = PlayLayer::get();
    using St = gdfwr::SessionModel::State;
    if (S().session.state() == St::Active) { S().session.suspend(pl ? G::tickOf(pl) : S().lastTick); G::notify("Recording paused: nothing is captured until you resume."); }
    else if (S().session.state() == St::Suspended) { S().session.arm(); G::notify("Recording armed: restart the level to continue capturing."); }
    else if (!S().session.unfinished() && S().resumable) continueRecording();   // v0.3.6: after Stop
    refreshPanel();
}

}  // namespace gdfwr::ui
