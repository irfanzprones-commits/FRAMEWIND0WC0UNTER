#include "State.hpp"

#include <Geode/ui/Notification.hpp>

#include <ctime>
#include <asp/fs/Path.hpp>
#include <asp/fs/std.hpp>

#include "Bridge.hpp"
#include "core/FileIO.hpp"

using namespace geode::prelude;

namespace gdfwr::game {

std::filesystem::path recordingsDir() { return (Mod::get()->getSaveDir() / "gdfwr").toStdPath().unwrapOrDefault(); }

std::tm localTime() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return tm;
}

void notify(std::string const& text, bool good) {
    Notification::create(text, good ? NotificationIcon::Success : NotificationIcon::Error)->show();
}

void alertBox(std::string const& title, std::string const& text) {
    FLAlertLayer::create(title.c_str(), text, "OK")->show();
}

std::string describeCode(std::string const& c) {
    static const std::pair<const char*, const char*> t[] = {
        {"COARSE_INPUT", "Click timing is only exact to a few ticks (no click-between-frames)."},
        {"SYNTHETIC_EVENTS", "The mod added press/release events to keep the pairs correct."},
        {"RANDOM_UNCAPTURED", "The level has random triggers that could not be captured."},
        {"LEVEL_MISMATCH", "This file belongs to a different level."},
        {"LEVEL_CHANGED", "The level data changed since the file was made. Analyze again."},
        {"DERIVED_DROPPED", "A damaged derived section (baseline or analysis) was dropped."},
        {"TPS_CHANGED", "The game's physics was not running at 240 TPS while this was recorded (TPS bypass / physics bypass?). The recording was stopped there. This mod only works at 240 TPS: turn the bypass off and record again. (Analyze still runs on what there is: its silent replay is always 240 TPS, and it says if the macro does not pass in it.)"},
        {"STEP_NOT_EXACT", "Some runs could not be taken at exactly one 1/240 s physics step per tick, so they were not counted (the clicks they belong to are UNRELIABLE). This mod only measures 240 TPS physics."},
        {"FW_ROUTE_COVERAGE", "A trial counts as the same route when the players' mode, gravity side, direction, mirror, speed, dual mode and time warp changed in the same order. Orbs, pads and triggers are not checked (no hooks for them in this version), so a shifted click that skips one but still survives is not detected as a route change."},
        {"FW_SELF_CONSISTENT", "The silent replay was proven to repeat itself, but it was NOT compared with a real playback of this macro. Play the macro with Replay until the level is completed, then analyze again for the strongest check."},
        {"FW_SETTLING_DIFF", "The silent replay differed from the real playback at a few ticks, only as a short settling of the player on a surface (x equal, y within one unit, equal again afterwards), so it was accepted. The ticks are in the result and in the _trace-compare.csv file. Setting \"Accept short settling differences\" turns this off."},
        {"FW_END_INFERRED", "The end of the level was recognised from the end portal position, not from the game's own end-of-level signal."},
        {"FW_NO_DEAD_CHECK", "Dead clicks were not looked for (setting off): clicks that change nothing are measured like any other."},
        {"BASELINE_DIED", "The unchanged macro dies in the silent replay: nothing was measured."},
        {"BASELINE_DESYNC", "The unchanged macro did not replay identically: nothing was measured."},
        {"BASELINE_ORIGINAL_MISMATCH", "The silent replay does not reproduce the original run: nothing was measured."},
        {"BASELINE_NO_REAL_PLAYBACK", "The settings require a comparison with a real playback of this macro, and there was none."},
        {"DESYNC_DURING_ANALYSIS", "The game stopped replaying the unchanged macro identically while windows were being measured: the windows since the last check are marked unstable."},
        {"TRIAL_BUDGET", "The trial budget ran out: windows that were finished are kept, the rest were not measured."},
        {"CANCELLED", "The analysis was cancelled: windows that were finished are kept."},
        {"PARTIAL_HORIZON", "The macro was only verified up to part of the level, so a moved click only had to survive to that point (not to the end of the level)."},
        {"RESTORE_REPLAYED", "The game did not restore some saved states exactly, so the clicks that start there were measured by replaying the level from the start (slower, still exact)."},
        {"MEASURED_FROM_START", "Every window was measured by replaying the level from its start, never from a saved state (setting \"Measure from the level start\"). Slower, and a state that the game restores only almost exactly cannot make a window wrong."},
        {"SILENT_CALIBRATED", "The silent replay of Analyze died where your Replay completed the level, so it was run in a different set-up (found by comparing it with that Replay tick by tick) before the clicks were measured."},
        {"START_REPLAY_DIFFERS", "Replaying the whole level from its start did not reproduce the checked run, so the windows were measured from saved states instead."},
        {"UNRELIABLE_INPUT", "An input event may have been missed in a segment."},
        {"UNRELIABLE_TICK", "The tick counter was not trustworthy in a segment."},
        {"INVALID_SEQUENCE", "Press and release do not alternate. Fix it first."},
        {"IMPORT_UNKNOWN_FORMAT", "The file format is not recognised."},
        {"IMPORT_FILE_DAMAGED", "The file is damaged or cannot be read."},
        {"IMPORT_FPS_NOT_DIVISOR", "The macro's frame rate does not divide 240. It is refused, not rounded."},
        {"IMPORT_PLATFORMER", "Platformer macros are not supported."},
        {"IMPORT_NOT_FROM_START", "The macro does not start at the beginning of the level."},
        {"IMPORT_BAD_SEQUENCE", "The macro has an impossible event order."},
        {"IMPORT_PLAYER_MISMATCH", "The macro has player 2 inputs but the level is not 2-player."},
        {"IMPORT_DUPLICATE_DROPPED", "Duplicate press/release events were dropped."},
        {"IMPORT_ORPHAN_RELEASE", "A release without a press was dropped."},
        {"IMPORT_SYNTHETIC_RELEASE", "A release was added after the last press."},
        {"IMPORT_LEVEL_UNCHECKED", "The level could not be checked against the macro."},
        {"LOAD_NEEDS_NEWER_MOD", "This file needs a newer version of the mod."},
        {"LOAD_FILE_DAMAGED", "The file is damaged."},
        {"SAVE_WRITE_FAILED", "The file could not be written."},
    };
    for (auto const& [k, v] : t) if (c == k) return v;
    return c;
}

void resetTpsWatch() {
    auto& S = State::get();
    S.tpsWatch.reset();
    S.tpsTripped = false;
    S.tpsTripText.clear();
}

void beginSession(PlayLayer* pl) {
    auto& S = State::get();
    gdfwr::SessionConfig cfg;
    cfg.level = captureLevel(pl);
    cfg.timing.tps = gdfwr::kTps;
    cfg.timing.clickResolution = clickResolution(S.fpsAvg, &cfg.timing.cbf);
    cfg.modVersion = GDFWR_VERSION;
    cfg.createdUtc = std::time(nullptr);
    cfg.randomUncaptured = !randomTriggerXs(pl).empty();  // seeds / branches are not captured in v1 (Part 1, 2.6)
    resetTpsWatch();
    S.lastTick = -1;
    S.resumable.reset();   // v0.3.6: a new recording; a stopped one can no longer be continued
    S.session.begin(cfg, tickOf(pl), holdState(pl, {0, 0}));
}

void finishRecording(PlayLayer* pl, gdfwr::EndReason why) {
    auto& S = State::get();
    using St = gdfwr::SessionModel::State;
    if (S.session.state() == St::Idle) return;
    S.session.noteFps(S.fpsAvg, S.fpsMin);
    if (S.session.unfinished()) S.session.stop(pl ? tickOf(pl) : S.lastTick, why);
    gdfwr::GdfwrFile f = S.session.finish(Loader::get()->getGameVersion());
    // v0.3.6: a recording that the USER stopped can be continued (panel: Continue Rec). The copy is taken before abandon() forgets everything; it
    // is only valid together with the document that is made below (same macro hash), so editing or replacing that document ends the option.
    S.resumable.reset();
    if (why == gdfwr::EndReason::Stopped && S.session.canReopen()) {
        S.resumable = S.session;
        S.resumableHash = f.macro.macroHash;
        S.resumableLevelId = int64_t(f.level.levelId);
    }
    S.session.abandon();
    S.file = std::move(f);
    S.path.clear();
    S.dirty = true;
    bool done = S.file->header.rec == gdfwr::RecStatus::Completed;
    std::string cont = S.resumable ? "  Continue Rec (panel) goes on with it." : "";   // v0.3.6
    if (Mod::get()->getSettingValue<bool>("auto-save")) {
        auto p = recordingsDir() / gdfwr::defaultFileName(S.file->level.name, localTime(), true, ".gdfwr");
        auto r = gdfwr::saveAtomic(p, *S.file);
        if (r.ok) {
            S.path = p;
            S.dirty = false;
            notify(std::string(done ? "Recording saved: " : "Partial recording saved: ") + p.filename().string() + cont);
        } else {
            alertBox("Could not save", r.errorText);
        }
    } else {
        notify(done ? "Recording finished (not saved yet). Open the GDFWR panel to save it." : "Partial recording kept (not saved yet)." + cont);
    }
}

}  // namespace gdfwr::game
