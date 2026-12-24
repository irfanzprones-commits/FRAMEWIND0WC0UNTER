// Standalone tests for the Geode-free core. Build: see tests/run.sh (no Geode needed).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <set>

#include "core/Analysis.hpp"
#include "core/FileIO.hpp"
#include "core/Formats.hpp"
#include "core/Metrics.hpp"
#include "core/Overlay.hpp"
#include "core/Probe.hpp"
#include "core/Session.hpp"
#include "core/Trace.hpp"
#include "core/Util.hpp"

using namespace gdfwr;

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { g_checks++; auto _a = (a); auto _b = (b); if (!(_a == _b)) { g_fail++; std::printf("  FAIL %s:%d  %s == %s\n", __FILE__, __LINE__, #a, #b); } } while (0)
#define TEST(name) static void name(); struct R_##name { R_##name() { tests().push_back({#name, &name}); } } r_##name; static void name()
static std::vector<std::pair<const char*, void (*)()>>& tests() { static std::vector<std::pair<const char*, void (*)()>> t; return t; }

// ---- helpers -------------------------------------------------------------------------------
static GdfwrFile fileFromActions(const std::vector<std::array<int, 3>>& acts, int endTick) {  // {tick, player, press}
    GdfwrFile f;
    f.header.rec = RecStatus::Completed;
    f.header.verify = VerifyStatus::Verified;
    f.header.modVersion = "test";
    f.level.levelId = 4242; f.level.name = "Test Level"; f.level.dataHash = 777; f.level.endTick = endTick;
    Segment s; s.id = 0; s.endTick = endTick; s.endReason = EndReason::Completion;
    f.macro.segments.push_back(s);
    for (auto a : acts) {
        Event e; e.seq = uint32_t(f.macro.events.size()); e.tick = e.editedTick = a[0]; e.player = uint8_t(a[1]);
        e.type = a[2] ? EventType::Press : EventType::Release; e.source = "keyboard";
        f.macro.events.push_back(e);
    }
    f.macro.finalRun.exists = true;
    f.macro.finalRun.spans.push_back({0, 0, endTick});
    f.macro.macroHash = computeMacroHash(f.macro);
    return f;
}

// A hand-built per-click view (no engine): the file-format tests need analysis DATA, not an analysis.
static AnalysisData handBuilt(const GdfwrFile& f) {
    AnalysisData a;
    a.modVersion = "test"; a.macroHash = f.macro.macroHash;
    ClickResult c; c.index = 0; c.player = 0; c.press = 532; c.release = 673;
    c.in.analysed = true; c.in.early = 5; c.in.late = 8; c.in.edgeEarlyLo = 5; c.in.edgeEarlyHi = 6; c.in.edgeLateLo = 8; c.in.edgeLateHi = 9;
    c.in.stopEarly = StopReason::Death; c.in.stopLate = StopReason::Death; c.in.extended = true;
    c.out.analysed = true; c.out.early = 2; c.out.late = 3; c.out.stopEarly = StopReason::Death; c.out.stopLate = StopReason::Clamp;
    a.clicks.push_back(c);
    a.reach = 40;
    a.counters = countWindows(a); computeSummary(a);
    return a;
}

// ---- util ----------------------------------------------------------------------------------
TEST(crc_and_io) {
    const char* s = "123456789";
    CHECK_EQ(crc32(reinterpret_cast<const uint8_t*>(s), 9), 0xCBF43926u);
    ByteWriter w; w.u16(0xBEEF); w.i32(-5); w.str("hi"); w.f64(1.5);
    ByteReader r(w.buf.data(), w.buf.size());
    CHECK_EQ(r.u16(), 0xBEEF); CHECK_EQ(r.i32(), -5); CHECK_EQ(r.str(), "hi"); CHECK_EQ(r.f64(), 1.5); CHECK(r.ok());
    r.u32(); CHECK(!r.ok());  // reading past the end fails safely
    ByteReader bad(w.buf.data(), 3); CHECK_EQ(bad.count(1), 0u); CHECK(!bad.ok());
}

// ---- Part 1: recording rules ------------------------------------------------------------------
static SessionConfig cfg() { SessionConfig c; c.level.levelId = 99; c.level.name = "L"; c.modVersion = "t"; c.createdUtc = 1; return c; }

TEST(final_run_rule) {  // Part 1, 2.2: segment 1 dies at 500 after a checkpoint at 300; segment 2 loads it and completes
    SessionModel s; s.begin(cfg(), 0, {0, 0});
    s.onButton(0, true, 100, "keyboard"); s.onButton(0, false, 150, "keyboard");
    s.onButton(0, true, 250, "keyboard"); s.onButton(0, false, 280, "keyboard");
    s.onCheckpointCreated(1, 300, {0, 0}, 0, 0);
    s.onButton(0, true, 320, "keyboard"); s.onButton(0, false, 350, "keyboard");   // dead branch
    s.onDeath(500);
    s.onReset(500, 300, true, {0, 0}, 1);
    s.onButton(0, true, 310, "keyboard"); s.onButton(0, false, 400, "keyboard");
    s.onButton(0, true, 500, "keyboard"); s.onButton(0, false, 520, "keyboard");
    CHECK_EQ(s.liveActionCount(), 8);
    s.complete(750);
    GdfwrFile f = s.finish("2.2081");
    CHECK(f.header.rec == RecStatus::Completed);
    CHECK_EQ(f.macro.segments.size(), size_t(2));
    CHECK(f.macro.segments[0].endReason == EndReason::Death);
    CHECK(f.macro.segments[1].startKind == StartKind::CheckpointLoad);
    CHECK_EQ(f.macro.segments[1].parent, 0);
    auto ev = finalRunEvents(f.macro);
    std::vector<int> ticks; for (auto& e : ev) ticks.push_back(e.editedTick);
    CHECK((ticks == std::vector<int>{100, 150, 250, 280, 310, 400, 500, 520}));
    CHECK_EQ(f.macro.events.size(), size_t(10));
    CHECK(validateEvents(ev).ok);
    CHECK_EQ(f.macro.finalRun.spans.size(), size_t(2));
    CHECK_EQ(f.macro.finalRun.spans[0].toTick, 300);
}

TEST(junction_hold_rule) {  // Part 1, 2.2: held before the bookmark, released after -> synthetic release at the junction
    SessionModel s; s.begin(cfg(), 0, {0, 0});
    s.onButton(0, true, 280, "keyboard");
    s.onCheckpointCreated(1, 300, {1, 0}, 0, 0);
    s.onDeath(400);
    s.onReset(400, 300, true, {0, 0}, 1);
    s.onButton(0, true, 320, "keyboard"); s.onButton(0, false, 340, "keyboard");
    s.complete(500);
    GdfwrFile f = s.finish("2.2081");
    auto ev = finalRunEvents(f.macro);
    CHECK_EQ(ev.size(), size_t(4));
    CHECK_EQ(ev[1].editedTick, 300); CHECK(ev[1].type == EventType::Release); CHECK(ev[1].flags & EventFlag::Synthetic);
    CHECK(validateEvents(ev).ok);
    CHECK(hasWarning(f, code::SyntheticEvents));
    CHECK_EQ(f.macro.finalRun.syntheticSeqs.size(), size_t(1));
    // opposite case: released before, held after -> synthetic press
    SessionModel s2; s2.begin(cfg(), 0, {0, 0});
    s2.onCheckpointCreated(1, 300, {0, 0}, 0, 0);
    s2.onDeath(350);
    s2.onReset(350, 300, true, {1, 0}, 1);
    s2.onButton(0, false, 310, "keyboard");
    s2.complete(400);
    auto e2 = finalRunEvents(s2.finish("x").macro);
    CHECK_EQ(e2.size(), size_t(2)); CHECK(e2[0].type == EventType::Press); CHECK_EQ(e2[0].editedTick, 300);
}

TEST(session_states_and_flags) {
    SessionModel s; s.begin(cfg(), 0, {0, 0});
    CHECK(!s.onButton(0, false, 5, "keyboard"));               // not an effective change
    CHECK(s.onButton(0, true, 10, "keyboard"));
    CHECK(!s.onButton(0, true, 11, "keyboard"));               // already held
    s.checkHold({0, 0});                                       // the game does not hold: a missed event
    CHECK(s.macro().segments[0].flags & SegFlag::UnreliableInput);
    s.suspend(50); CHECK(s.state() == SessionModel::State::Suspended);
    CHECK(!s.onButton(0, false, 60, "keyboard"));              // nothing captured while suspended
    s.arm(); CHECK(s.state() == SessionModel::State::Armed);
    s.onReset(60, 0, true, {0, 0}, 0);                         // the next restart starts a new segment
    CHECK(s.state() == SessionModel::State::Active);
    CHECK_EQ(s.macro().segments.size(), size_t(2));
    s.stop(100);
    GdfwrFile f = s.finish("v");
    CHECK(f.header.rec == RecStatus::Partial);
    CHECK(hasWarning(f, code::UnreliableInput));
    // a checkpoint made while the recorder is suspended hides inputs
    { SessionModel q; q.begin(cfg(), 0, {0, 0}); q.suspend(10); q.onCheckpointCreated(1, 50, {0, 0}, 0, 0); q.arm(); q.onReset(60, 50, true, {0, 0}, 1);
      CHECK(q.macro().segments.back().flags & SegFlag::UnreliableInput); }
    // pause fix (2.5): the game released the button during a pause -> synthetic release at the resume tick
    SessionModel p; p.begin(cfg(), 0, {0, 0});
    p.onButton(0, true, 10, "mouse"); p.onGamePause(20); p.onGameResume(20, {0, 0});
    CHECK_EQ(p.macro().events.size(), size_t(2)); CHECK(p.macro().events[1].flags & EventFlag::Synthetic);
}

TEST(edit_rules) {
    GdfwrFile f = fileFromActions({{100, 0, 1}, {150, 0, 0}, {200, 0, 1}, {200, 0, 0}, {300, 0, 1}, {320, 0, 0}}, 400);
    uint64_t h0 = f.macro.macroHash;
    CHECK(moveEvent(f.macro, 0, 105).ok);
    CHECK(!moveEvent(f.macro, 0, 150).ok);                 // must stay 1 tick before the next event
    CHECK(!moveEvent(f.macro, 1, 105).ok);                 // 1 tick after the previous event
    CHECK(!moveEvent(f.macro, 0, -1).ok);
    CHECK(moveEvent(f.macro, 2, 210).ok);                  // same-tick pair (200/200) moves together
    CHECK_EQ(findEvent(f.macro, 3)->editedTick, 210);
    CHECK(validateEvents(finalRunEvents(f.macro)).ok);
    CHECK(f.macro.macroHash != h0);
    f.baseline = Baseline{}; f.baseline->macroHash = h0; f.analysis = AnalysisData{};
    applyEditSideEffects(f);
    CHECK(f.header.edit == EditStatus::Edited); CHECK(f.header.verify == VerifyStatus::NotVerified);
    CHECK(!f.baseline.has_value()); CHECK(f.analysis->stale);
    CHECK(restoreEvent(f.macro, 0).ok);
    restoreAll(f.macro); applyEditSideEffects(f);
    CHECK(f.header.edit == EditStatus::Original); CHECK_EQ(f.macro.macroHash, h0);
    auto bad = finalRunEvents(fileFromActions({{10, 0, 1}, {20, 0, 1}}, 30).macro);
    CHECK(!validateEvents(bad).ok);                         // INVALID_SEQUENCE
    CHECK(validateEvents(finalRunEvents(fileFromActions({{10, 0, 1}}, 30).macro)).ok);  // run ends while holding
}


// Regression: crash after finishing a recording (log 2026-11-12). abandon() emptied the segments but kept the "current
// segment" index, so the next level reset (noteFps) wrote into an empty vector at 0x40.
TEST(abandon_is_safe) {
    SessionModel s; s.begin(cfg(), 0, {0, 0});
    s.onButton(0, true, 10, "keyboard"); s.onButton(0, false, 20, "keyboard");
    s.onCheckpointCreated(1, 5, {0, 0}, 0, 0); s.onDeath(30); s.onReset(30, 5, true, {0, 0}, 1);   // two segments: cur_ == 1
    s.complete(100); (void)s.finish("v"); s.abandon();
    s.noteFps(90.f, 60.f); s.flagSegment(1); s.onTpsChange(5, 240.f, 120.f); s.onRandomBranch(1, 2, 3);
    s.onCheckpointCreated(2, 1, {0, 0}, 0, 0); s.onDeath(1); s.onGamePause(1); s.onGameResume(1, {0, 0});
    s.checkHold({1, 1}); s.suspend(1); s.arm(); s.stop(2); s.complete(3); s.onReset(1, 0, true, {0, 0}, 0);
    CHECK(s.state() == SessionModel::State::Idle); CHECK_EQ(s.currentSegment(), -1); CHECK_EQ(s.liveActionCount(), 0);
    s.begin(cfg(), 0, {0, 0});                                   // a second recording right after works normally
    CHECK(s.onButton(0, true, 5, "keyboard")); CHECK_EQ(s.liveActionCount(), 1);
}

TEST(session_continue_after_stop) {   // v0.3.6: Stop in the middle of the level, then Continue Rec: the stopped session is reopened (armed) and goes on
    SessionModel s; s.begin(cfg(), 0, {0, 0});
    s.onButton(0, true, 100, "keyboard"); s.onButton(0, false, 150, "keyboard");
    s.onCheckpointCreated(1, 200, {0, 0}, 0, 0);
    s.onButton(0, true, 250, "keyboard"); s.onButton(0, false, 270, "keyboard");
    s.stop(300);                                                   // the user pressed Stop
    CHECK(s.state() == SessionModel::State::Partial);
    CHECK(s.canReopen());
    SessionModel copy = s;                                         // what finishRecording keeps before abandon() forgets everything
    GdfwrFile stopped = s.finish("2.2081");
    s.abandon();
    CHECK(stopped.header.rec == RecStatus::Partial);
    CHECK(!s.canReopen());                                         // an abandoned session has nothing to continue
    CHECK(!s.reopen());

    CHECK(copy.reopen());
    CHECK(copy.state() == SessionModel::State::Armed);
    CHECK(copy.unfinished());
    copy.onReset(320, 200, true, {0, 0}, 1);                       // the player loads the checkpoint: a new segment starts there
    CHECK(copy.state() == SessionModel::State::Active);
    CHECK_EQ(copy.macro().segments.size(), size_t(2));
    CHECK_EQ(copy.macro().segments[1].parent, 0);
    CHECK(copy.macro().segments[1].startKind == StartKind::CheckpointLoad);
    CHECK(copy.macro().segments[0].endReason == EndReason::Stopped);   // the first segment keeps the reason it ended with
    CHECK(copy.onButton(0, true, 210, "keyboard")); CHECK(copy.onButton(0, false, 230, "keyboard"));
    copy.complete(400);
    GdfwrFile done = copy.finish("2.2081");
    CHECK(done.header.rec == RecStatus::Completed);
    auto ev = finalRunEvents(done.macro);
    std::vector<int> ticks; for (auto& e : ev) ticks.push_back(e.editedTick);
    CHECK((ticks == std::vector<int>{100, 150, 210, 230}));        // the first segment up to the checkpoint, then the continued one
    CHECK(validateEvents(ev).ok);

    // a restart (no checkpoint) after Continue starts a new run from the level start; the stopped part stays as a branch
    SessionModel r; r.begin(cfg(), 0, {0, 0});
    r.onButton(0, true, 40, "keyboard"); r.stop(60);
    SessionModel rc = r; CHECK(rc.reopen());
    rc.onReset(60, 0, false, {0, 0}, 0);
    CHECK(rc.state() == SessionModel::State::Active);
    CHECK_EQ(rc.macro().segments.size(), size_t(2));
    CHECK(rc.macro().segments[1].startKind == StartKind::LevelStart);

    // only a stopped session that has a segment can be reopened
    SessionModel idle; CHECK(!idle.reopen());
    SessionModel live; live.begin(cfg(), 0, {0, 0}); CHECK(!live.reopen());
    live.onButton(0, true, 5, "keyboard"); live.suspend(10); CHECK(!live.reopen());
    SessionModel ended; ended.begin(cfg(), 0, {0, 0}); ended.complete(50); CHECK(!ended.reopen());   // a finished level is not continued
}

// ---- Part 2: file format ----------------------------------------------------------------------
static GdfwrFile richFile() {
    GdfwrFile f = fileFromActions({{532, 0, 1}, {673, 0, 0}, {783, 0, 1}, {905, 0, 0}}, 1000);
    f.baseline = Baseline{}; f.baseline->macroHash = f.macro.macroHash; f.baseline->hashes = {1, 2, 3}; f.baseline->samples.assign(3, Sample{});
    f.analysis = handBuilt(f);
    f.header.warnings.push_back({"X", "detail"});
    return f;
}
TEST(file_roundtrip_and_damage) {
    GdfwrFile f = richFile();
    auto bytes = serialize(f);
    auto r = parse(bytes.data(), bytes.size());
    CHECK(r.ok); CHECK(r.loadWarnings.empty());
    CHECK(r.file.analysis.has_value()); CHECK(r.file.baseline.has_value());
    CHECK_EQ(serialize(r.file), bytes);                       // exact roundtrip
    CHECK(!r.file.analysis->stale);
    // find a section and flip one payload byte
    auto sectionAt = [&](const char* id) { for (size_t i = 0; i + 4 < bytes.size(); i++) if (std::equal(id, id + 4, bytes.begin() + long(i))) return i; return size_t(0); };
    { auto b = bytes; b[sectionAt("MACR") + 14] ^= 0x55; auto x = parse(b.data(), b.size());   // S-2
      CHECK(!x.ok); CHECK_EQ(x.errorCode, std::string(code::LoadFileDamaged)); }
    { auto b = bytes; b[sectionAt("ANAL") + 14] ^= 0x55; auto x = parse(b.data(), b.size());   // S-3
      CHECK(x.ok); CHECK(!x.file.analysis.has_value()); CHECK_EQ(x.loadWarnings.size(), size_t(1)); CHECK_EQ(x.loadWarnings[0].code, std::string(code::DerivedDropped)); }
    { auto b = bytes; b[10] = 9; auto x = parse(b.data(), b.size());                            // minReader = 9
      CHECK(!x.ok); CHECK_EQ(x.errorCode, std::string(code::LoadNeedsNewerMod)); }
    { auto b = bytes; b.resize(b.size() / 2); CHECK(!parse(b.data(), b.size()).ok); }          // truncated
    { std::vector<uint8_t> junk(64, 0x41); CHECK(!parse(junk.data(), junk.size()).ok); }
    // S-4: macro edited, derived data kept -> STALE (stale rule 2.9)
    GdfwrFile g = f; g.macro.events[0].editedTick += 1;
    auto gb = serialize(g); auto gr = parse(gb.data(), gb.size());
    CHECK(gr.ok); CHECK(gr.file.analysis->stale); CHECK(gr.file.baseline->stale);
}
TEST(level_compare_and_gate) {
    GdfwrFile f = richFile();
    CHECK(compareLevel(f.level, true, 4242, 777) == LevelMatch::Same);
    CHECK(compareLevel(f.level, true, 4242, 778) == LevelMatch::Changed);
    CHECK(compareLevel(f.level, true, 1, 777) == LevelMatch::Mismatch);
    CHECK(compareLevel(f.level, false, 0, 0) == LevelMatch::NoLevelLoaded);
    std::vector<Warning> w; applyLevelMatch(f, LevelMatch::Changed, w);
    CHECK(f.analysis->stale && f.baseline->stale); CHECK_EQ(w[0].code, std::string(code::LevelChanged));
    CHECK(analysisGate(richFile(), true).empty());
    CHECK(!analysisGate(richFile(), false).empty());
    GdfwrFile p = richFile(); p.header.rec = RecStatus::Partial; CHECK(!analysisGate(p, true).empty());   // recorded, never finished: refused
    GdfwrFile tw = richFile(); tw.header.warnings.push_back({std::string(code::TpsChanged), ""});
    CHECK(analysisGate(tw, true).empty());                                                               // a TPS warning no longer blocks Analyze: the check replays at 240 TPS and fails by itself if the recording was not
    GdfwrFile t2 = richFile(); t2.timing.tps = 360; CHECK(!analysisGate(t2, true).empty());                // but a file that says it was recorded at another TPS is still refused
    // There is no Verify button: the verification is step 1 of Analyze. So an IMPORTED file (PARTIAL until a verification reaches the
    // end of the level, D2) must pass the gate, otherwise nothing could ever verify it.
    GdfwrFile ip = richFile(); ip.header.rec = RecStatus::Partial; ip.header.origin = Origin::Imported;
    ip.header.verify = VerifyStatus::NotVerified; CHECK(analysisGate(ip, true).empty());
    ip.header.verify = VerifyStatus::Failed; CHECK(analysisGate(ip, true).empty());                        // a failed import can be tried again
    CHECK(!analysisGate(ip, false).empty());                                                               // ... but not on another level
    ip.level.platformer = true; CHECK(!analysisGate(ip, true).empty());                                    // ... and the other gate rules stay
    GdfwrFile pl = richFile(); pl.level.platformer = true; CHECK(!analysisGate(pl, true).empty());
    CHECK_EQ(std::string(analysisStateName(f)), "STALE");
}
TEST(atomic_save_and_names) {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "gdfwr_test";
    fs::remove_all(dir);
    fs::path p = dir / "a.gdfwr";
    GdfwrFile f = richFile();
    CHECK(saveAtomic(p, f).ok); CHECK(fs::exists(p)); CHECK(!fs::exists(p.string() + ".tmp"));
    CHECK(saveAtomic(p, f).ok); CHECK(fs::exists(p.string() + ".bak"));               // previous version kept
    std::vector<uint8_t> back; CHECK(readWholeFile(p, back)); CHECK(parse(back.data(), back.size()).ok);
    CHECK(!saveAtomic("/proc/nonexistent_dir/x.gdfwr", f).ok);                          // SAVE_WRITE_FAILED, nothing breaks
    std::tm t{}; t.tm_year = 126; t.tm_mon = 10; t.tm_mday = 10; t.tm_hour = 7; t.tm_min = 5;
    CHECK_EQ(defaultFileName("Bad:Name/<x>?", t, true, ".gdfwr"), std::string("Bad_Name__x___2026-11-10_0705.gdfwr"));
    CHECK_EQ(sanitizeFileName("..."), std::string("level"));
    fs::remove_all(dir);
}

// ---- Part 8: import / export --------------------------------------------------------------------
static ImportOptions impOpt() { ImportOptions o; o.haveLoadedLevel = true; o.levelId = 4242; o.levelName = "Test"; o.levelHash = 5; o.levelTwoPlayer = true; o.gameVersion = "2.2081"; o.modVersion = "t"; return o; }
static SourceMacro src(double fps, std::vector<SourceInput> in) { SourceMacro s; s.formatName = "GDR2"; s.fps = fps; s.inputs = std::move(in); return s; }

TEST(import_rules) {
    auto I = [](uint64_t f, bool down, bool p2 = false) { return SourceInput{f, kJump, p2, down}; };
    { auto r = importMacro(src(240, {I(10, true), I(20, false), I(30, true), I(40, false)}), impOpt());   // clean import
      CHECK(r.ok); CHECK(r.file.header.origin == Origin::Imported); CHECK(r.file.header.verify == VerifyStatus::NotVerified);
      CHECK(r.file.header.rec == RecStatus::Partial); CHECK_EQ(r.file.macro.events.size(), size_t(4));
      CHECK(validateEvents(finalRunEvents(r.file.macro)).ok); CHECK(!hasWarning(r.file, code::CoarseInput)); }
    { auto r = importMacro(src(60, {I(10, true), I(12, false)}), impOpt());                                // I-2: 60 FPS -> K = 4
      CHECK(r.ok); CHECK_EQ(r.file.macro.events[0].editedTick, 40); CHECK_EQ(r.file.macro.events[1].editedTick, 48);
      CHECK(hasWarning(r.file, code::CoarseInput)); CHECK(r.file.macro.events[0].flags & EventFlag::UncertainTick); CHECK_EQ(r.file.timing.clickResolution, 4); }
    { auto r = importMacro(src(144, {I(1, true), I(2, false)}), impOpt());                                 // I-3: refused, not rounded
      CHECK(!r.ok); CHECK_EQ(r.errorCode, std::string(code::ImportFpsNotDivisor)); }
    { auto r = importMacro(src(480, {I(1, true), I(2, false)}), impOpt()); CHECK(!r.ok); }
    { auto r = importMacro(src(240, {I(10, true), I(12, true), I(20, false), I(25, false)}), impOpt());    // I-4: duplicates dropped, reported
      CHECK(r.ok); CHECK_EQ(r.file.macro.events.size(), size_t(2)); CHECK(hasWarning(r.file, code::ImportDuplicateDropped)); }
    { auto r = importMacro(src(240, {I(5, false), I(10, true), I(20, false)}), impOpt()); CHECK(r.ok); CHECK(hasWarning(r.file, code::ImportOrphanRelease)); }
    { auto r = importMacro(src(240, {I(10, true), I(20, false), I(30, true)}), impOpt());                  // trailing press -> synthetic release
      CHECK(r.ok); CHECK_EQ(r.file.macro.events.size(), size_t(4)); CHECK(r.file.macro.events[3].flags & EventFlag::Synthetic);
      CHECK(hasWarning(r.file, code::ImportSyntheticRelease)); }
    { SourceMacro m = src(240, {I(10, true), I(20, false)}); m.platformer = true; CHECK_EQ(importMacro(m, impOpt()).errorCode, std::string(code::ImportPlatformer)); }
    { SourceMacro m = src(240, {I(10, true), I(20, false)}); m.startsFromCheckpoint = true; CHECK_EQ(importMacro(m, impOpt()).errorCode, std::string(code::ImportNotFromStart)); }
    { ImportOptions o = impOpt(); o.levelTwoPlayer = false; CHECK_EQ(importMacro(src(240, {I(10, true, true), I(20, false, true)}), o).errorCode, std::string(code::ImportPlayerMismatch)); }
    { SourceMacro m = src(240, {I(10, true), I(20, false)}); m.levelId = 7;                                // other level: ask first, then flag it
      auto r = importMacro(m, impOpt()); CHECK(!r.ok); CHECK(r.askLevelMismatch);
      ImportOptions o = impOpt(); o.acceptLevelMismatch = true; auto r2 = importMacro(m, o); CHECK(r2.ok); CHECK(hasWarning(r2.file, code::LevelMismatch)); }
    { ImportOptions o = impOpt(); o.haveLoadedLevel = false; CHECK(!importMacro(src(240, {I(10, true), I(20, false)}), o).ok); }
    { ImportOptions o = impOpt(); o.frameOffset = 3; auto r = importMacro(src(240, {I(10, true), I(20, false)}), o); CHECK_EQ(r.file.macro.events[0].editedTick, 13); }
}
TEST(gdr2_roundtrip_and_export) {
    auto I = [](uint64_t f, bool down, bool p2 = false) { return SourceInput{f, kJump, p2, down}; };
    // a long delta (> 63 frames) exercises the continuation bytes of the packed varint
    auto r = importMacro(src(240, {I(10, true), I(300, false), I(1000, true), I(1001, false), I(50, true, true), I(80, false, true)}), impOpt());
    CHECK(r.ok);
    auto bytes = exportGdr2(r.file, 0);
    const IFormatReader* rd = detectReader(bytes.data(), bytes.size(), ".gdr2");
    CHECK(rd != nullptr); CHECK_EQ(rd->info().name, std::string("GDR2"));
    auto p = rd->parse(bytes.data(), bytes.size());
    CHECK(p.ok); CHECK_EQ(p.macro.inputs.size(), size_t(6)); CHECK_EQ(p.macro.fps, 240.0);
    auto again = importMacro(p.macro, impOpt());
    CHECK(again.ok); CHECK_EQ(again.file.macro.macroHash, r.file.macro.macroHash);        // import -> export -> import is lossless
    CHECK(exportCheck(r.file, bytes).empty());
    CHECK(!exportCheck(r.file, std::vector<uint8_t>{'G', 'D', 'R', 9}).empty());
    // offset symmetry (8.6.4 / 8.7.2)
    ImportOptions o = impOpt(); o.frameOffset = 2;
    auto off = importMacro(p.macro, o); CHECK(off.ok);
    auto b2 = exportGdr2(off.file, 2); CHECK_EQ(rd->parse(b2.data(), b2.size()).macro.inputs[0].frame, p.macro.inputs[0].frame);
    CHECK(!exportLossList(r.file).empty());
    CHECK(!exportWarnings(r.file, true).empty());
    // damaged data never crashes the reader
    for (size_t cut = 0; cut < bytes.size(); cut++) rd->parse(bytes.data(), cut);
    auto h = bytes; h[0] = 'X'; CHECK(detectReader(h.data(), h.size(), ".bin") == nullptr);
    CHECK(detectReader(h.data(), h.size(), ".GDR2") != nullptr);                            // extension is the second choice
    CHECK(!allReaders()[1]->info().enabled);                                                // xdBot stays disabled until its layout is verified
}

// ---- Part 4: analysis ------------------------------------------------------------------------------

// ---- Part 9: replay -----------------------------------------------------------------------------------
TEST(replay_buckets_and_precision) {
    CHECK(replayBucket(1) == ReplayBucket::W1); CHECK(replayBucket(4) == ReplayBucket::W4); CHECK(replayBucket(5) == ReplayBucket::W5_6);
    CHECK(replayBucket(6) == ReplayBucket::W5_6); CHECK(replayBucket(7) == ReplayBucket::W7_8); CHECK(replayBucket(9) == ReplayBucket::W9_12);
    CHECK(replayBucket(12) == ReplayBucket::W9_12); CHECK(replayBucket(13) == ReplayBucket::W13_24); CHECK(replayBucket(24) == ReplayBucket::W13_24);
    CHECK(replayBucket(25) == ReplayBucket::W25P); CHECK(replayBucket(30) == ReplayBucket::W25P);               // v2: one scheme, 1 2 3 4 5-6 7-8 9-12 13-24 25+
    CHECK_EQ(std::string(replayBucketLabel(ReplayBucket::W25P)), "25+"); CHECK_EQ(kReplayBucketCount, 9);
    CHECK_EQ(std::string(replayBucketLabel(ReplayBucket::W1)), "1"); CHECK_EQ(replayBucketColor(ReplayBucket::W3), 0xFFF27Au);
    CHECK_EQ(replayBucketColor(ReplayBucket::W9_12), 0x7B7BFFu);
    GdfwrFile f = richFile();
    auto plan = buildReplayPlan(f);
    CHECK(plan.ok); CHECK_EQ(plan.rings.size(), size_t(4));
    CHECK(plan.rings[0].known && plan.rings[0].press && plan.rings[0].window == 14 && !plan.rings[0].plus);   // v1 file: whole-click press window = 14
    CHECK(plan.rings[0].bucket == ReplayBucket::W13_24); CHECK(std::abs(plan.rings[0].width - 14.0) < 1e-9);
    CHECK(plan.rings[1].known && !plan.rings[1].press && plan.rings[1].plus);                     // output window with a capped side: "N+"
    CHECK(plan.numbers && plan.note.empty());
    f.analysis->stale = true;                                                                     // v0.1.3: a STALE analysis no longer blocks the replay ...
    { auto q = buildReplayPlan(f); CHECK(q.ok); CHECK(!q.numbers); CHECK(!q.note.empty());        // ... it only removes the numbers
      CHECK_EQ(q.rings.size(), size_t(4)); for (auto& r : q.rings) CHECK(!r.known); }
    { GdfwrFile n = richFile(); n.analysis.reset(); n.header.verify = VerifyStatus::NotVerified;  // a macro with no analysis and no verification
      auto q = buildReplayPlan(n); CHECK(q.ok); CHECK(!q.numbers); CHECK_EQ(q.rings.size(), size_t(4)); CHECK(q.rings[0].press && q.rings[0].tick == 532); }
    { GdfwrFile n = richFile(); n.header.verify = VerifyStatus::Failed; CHECK(buildReplayPlan(n).ok); CHECK(!buildReplayPlan(n).numbers); }
    { GdfwrFile n = richFile(); n.macro.finalRun.exists = false; auto q = buildReplayPlan(n); CHECK(!q.ok); CHECK(!q.reason.empty()); }   // no macro: no replay
    { GdfwrFile n = fileFromActions({}, 100); CHECK(!buildReplayPlan(n).ok); }                                                              // empty macro: no replay
    GdfwrFile g = richFile(); g.analysis->clicks[0].flags |= ClickFlag::Unreliable;
    CHECK(!buildReplayPlan(g).rings[0].known);                                                    // grey ring, not counted
    { GdfwrFile n = richFile(); n.analysis->clicks[0].out.releaseInsensitive = true;              // v0.3.0: measured, but the release never mattered
      auto q = buildReplayPlan(n); CHECK(!q.rings[1].known); CHECK(q.rings[1].insensitive); CHECK(!q.rings[0].insensitive); CHECK(q.rings[0].known); }
    // ring life (v0.3.0): full strength at once (no growing), fully visible for `hold`, then a linear fade over `fade`, then gone
    CHECK(ringOpacity(0.f, 1.f, 2.f) == 1.f); CHECK(ringOpacity(1.f, 1.f, 2.f) == 1.f); CHECK(ringOpacity(-1.f, 1.f, 2.f) == 1.f);
    CHECK(std::abs(ringOpacity(2.f, 1.f, 2.f) - 0.5f) < 1e-6f); CHECK(ringOpacity(3.f, 1.f, 2.f) == 0.f); CHECK(ringOpacity(99.f, 1.f, 2.f) == 0.f);
    CHECK(ringOpacity(1.5f, 1.f, 0.f) == 0.f);
    { bool mono = true; for (float t = 0.f; t < 3.5f; t += 0.01f) mono = mono && ringOpacity(t, 1.f, 2.f) >= ringOpacity(t + 0.01f, 1.f, 2.f); CHECK(mono); }
    // v0.3.1: measured rings are counted/drawn/heard, unknown rings are grey+silent, and insensitive releases vanish.
    { ReplayRing r; auto look = ringLook(r); CHECK(!look.counted && look.visible && !look.sound);
      r.insensitive = true; look = ringLook(r); CHECK(!look.counted && !look.visible && !look.sound);
      r.known = true; look = ringLook(r); CHECK(look.counted && look.visible && look.sound); }
    // v0.4.6: a window of more than 24 ticks gets no ring and no sound (the report: a "70+" ring on a click with plenty of room), but it is still counted in the tally
    CHECK_EQ(kRingMaxWindow, 24);
    { ReplayRing r; r.known = true; r.window = 24; auto look = ringLook(r); CHECK(look.counted && look.visible && look.sound);   // 24 is the last window that gets a ring
      r.window = 25; look = ringLook(r); CHECK(look.counted && !look.visible && !look.sound);
      r.window = 70; r.plus = true; look = ringLook(r); CHECK(look.counted && !look.visible && !look.sound);                       // the "70+" of the report
      r.window = 24; r.plus = true; look = ringLook(r); CHECK(look.counted && look.visible && look.sound);                         // "24+" is a lower bound of 24: shown
      r.window = 1000; r.plus = false; r.insensitive = true; look = ringLook(r); CHECK(look.counted && !look.visible && !look.sound);
      ReplayRing u; u.window = 99; look = ringLook(u); CHECK(!look.counted && look.visible && !look.sound); }                     // an unknown ring is the grey "?" whatever its field holds
    // v0.3.1: pitch defaults follow the nine HUD labels and every stored/hand-edited value is clamped.
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W25P), 200);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W13_24), 180);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W9_12), 160);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W7_8), 140);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W5_6), 120);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W4), 100);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W3), 80);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W2), 60);
    CHECK_EQ(defaultRingPitchPercent(ReplayBucket::W1), 40);
    CHECK_EQ(clampPitchPercent(-50), kPitchMinPercent); CHECK_EQ(clampPitchPercent(401), kPitchMaxPercent);
    CHECK(std::abs(pitchSpeed(200) - 2.f) < 1e-6f); CHECK_EQ(ringPitchKey(ReplayBucket::W1), std::string("pitch-pct-8"));
    CHECK(kRingHoldDefault + kRingFadeDefault >= 5.f * 0.6f);                                      // the old ring was gone after 0.6 s
    std::vector<int> tight(100, 1), wide(100, 12);
    double a = rawPrecision24h(tight, 14400), b = rawPrecision24h(wide, 14400);
    CHECK(a > b); CHECK(b > 0); CHECK(rawPrecision24h(std::vector<int>{}, 100) == 0.0);
    CHECK(rawPrecision24h(std::vector<int>(10, 4), 14400) < rawPrecision24h(std::vector<int>(100, 4), 14400));   // more inputs need more precision
    CHECK_EQ(formatPrecision(114.756), std::string("114.76"));
}


// ---- v2: per-action windows, long search, sub-tick width, file v2 --------------------------------------------



TEST(v2_tick_step_test) {
    const double st = 1.0 / 240.0;
    CHECK(tickStepLooksNormal(st, 1.0)); CHECK(tickStepLooksNormal(st + 2e-9, 1.0)); CHECK(tickStepLooksNormal(float(st), 1.0));   // float noise
    CHECK(tickStepLooksNormal(st * 0.5, 0.5)); CHECK(tickStepLooksNormal(st * 2.0, 0.5));                                           // time warp scales the step
    CHECK(tickStepLooksNormal(st * 1.5, 1.5)); CHECK(tickStepLooksNormal(st / 1.5, 1.5));
    CHECK(!tickStepLooksNormal(st * 0.5, 1.0)); CHECK(!tickStepLooksNormal(1.0 / 480.0, 1.0)); CHECK(!tickStepLooksNormal(1.0 / 360.0, 1.0));   // a real 480 / 360 TPS
    CHECK(!tickStepLooksNormal(0.0, 1.0)); CHECK(!tickStepLooksNormal(-st, 1.0)); CHECK(!tickStepLooksNormal(st * 3.0, 1.0));
    CHECK(!tickStepLooksNormal(st * 0.5, 0.0));                                                                                      // an invalid time warp is never an excuse
}

// ---- v0.3.2 (Phase 2): real playback against silent replay (src/core/Trace.*). MEASUREMENT only: these tests check the comparison and the text, not the game ----
static Sample tsm(int t) {   // a made-up path of both players: x moves 5 per tick (two different ticks are never equal), y wobbles, yVel is some smooth number
    float f = float(t);
    Sample s;
    s.x1 = 100.f + 5.f * f;
    s.y1 = 105.f + 12.f * std::sin(0.07f * f);
    s.vy1 = 0.84f * std::cos(0.07f * f);
    s.x2 = 50.f + 5.f * f;
    s.y2 = 305.f + 9.f * std::cos(0.05f * f);
    s.vy2 = -0.45f * std::sin(0.05f * f);
    return s;
}
static std::vector<Sample> tsmRun(int n) { std::vector<Sample> v; for (int t = 0; t < n; t++) v.push_back(tsm(t)); return v; }
// The real game as the hook records it: one processCommands call per tick, `perFrame` calls per display frame (4 = a 60 FPS game at 240 TPS).
static RealTrace traceOf(const std::vector<Sample>& v, int firstTick = 0, int perFrame = 4) {
    RealTrace tr;
    tr.begin(99, 4242, "Test Level", 6);
    for (size_t i = 0; i < v.size(); i++) {
        int t = firstTick + int(i);
        int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, v[i]);
        tr.endCall(idx, double(t) + 1.0);
        if ((int(i) + 1) % perFrame == 0) tr.noteFrame(1.f / 60.f);
    }
    return tr;
}
static bool anyLineHas(const std::vector<std::string>& v, std::string_view needle) {
    for (const auto& l : v) if (l.find(needle) != std::string::npos) return true;
    return false;
}
// the report lines are wrapped at 120 columns, so a phrase can run over two lines: search the text with the line breaks and the continuation indent folded into one space
static bool textHas(const std::vector<std::string>& v, std::string_view needle) {
    std::string all;
    for (const auto& l : v) {
        size_t a = l.find_first_not_of(' ');
        if (!all.empty()) all += ' ';
        if (a != std::string::npos) all += l.substr(a);
    }
    return all.find(needle) != std::string::npos;
}

TEST(trace_recording_rules) {
    RealTrace tr;
    CHECK_EQ(tr.beginCall(0, 0, 1.f / 240.f, 1.f, 0, Sample{}), -1);        // not recording: nothing is added
    tr.noteFrame(0.016f);
    CHECK(tr.frameDt.empty()); CHECK(!tr.any());
    tr.begin(7, 1, "L", 3);
    CHECK(tr.recording);
    int a = tr.beginCall(5, 5.0, 1.f / 240.f, 1.f, TraceFlag::LastTick, tsm(5));
    CHECK_EQ(a, 0);
    tr.noteFed(a, 2, 3);
    tr.endCall(a, 6.0);
    CHECK_EQ(tr.calls[0].fedFirst, 2); CHECK_EQ(tr.calls[0].fedCount, uint16_t(3)); CHECK(tr.calls[0].clockAfter == 6.0);
    CHECK_EQ(tr.calls[0].flags, uint8_t(TraceFlag::LastTick));
    tr.noteFed(-1, 0, 1); tr.endCall(99, 1.0); tr.noteFed(a, 0, 0);          // bad index / nothing fed: ignored
    CHECK_EQ(tr.calls[0].fedCount, uint16_t(3));
    tr.finish(TraceEnd::Died);
    CHECK(!tr.recording); CHECK(tr.end == TraceEnd::Died);
    tr.finish(TraceEnd::Completed);
    CHECK(tr.end == TraceEnd::Died);                                          // the first reason stays
    CHECK_EQ(tr.beginCall(6, 6.0, 0.f, 1.f, 0, Sample{}), -1);                // finished: no more calls
    tr.begin(8, 2, "M", 0);                                                   // begin() starts from scratch
    CHECK(tr.calls.empty()); CHECK(tr.end == TraceEnd::Running); CHECK(tr.recording); CHECK_EQ(tr.macroHash, uint64_t(8)); CHECK(tr.levelName == "M");
    RealTrace big;                                                            // the cap: the first part is kept and the trace says it was cut
    big.begin(1, 1, "L", 0);
    for (size_t i = 0; i < kTraceMaxCalls + 5; i++) big.beginCall(int(i % 1000), double(i % 1000), 0.f, 1.f, 0, Sample{});
    CHECK_EQ(big.calls.size(), kTraceMaxCalls); CHECK(big.truncated);
    for (auto e : {TraceEnd::Running, TraceEnd::Completed, TraceEnd::Died, TraceEnd::Left, TraceEnd::Analyze}) CHECK(traceEndText(e)[0] != 0);
}

// v0.4.9: the frame shape of a real playback = the ticks per update() call, read from the isLastTick flags (Wave challenge 11: 3 ticks, then 4, 4, 4 ...)
static RealTrace shapedTrace(std::vector<int> const& groups, bool leaveLastOpen = false) {
    RealTrace tr;
    tr.begin(99, 4242, "Test Level", 0);
    int t = 0;
    for (size_t g = 0; g < groups.size(); g++)
        for (int i = 0; i < groups[g]; i++, t++) {
            const bool last = i == groups[g] - 1 && !(leaveLastOpen && g + 1 == groups.size());
            int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, last ? TraceFlag::LastTick : uint8_t(0), Sample{});
            tr.endCall(idx, double(t));
        }
    return tr;
}
TEST(trace_frame_shape) {
    auto a = frameShapeOf(shapedTrace({3, 4, 4, 4, 4}));
    CHECK_EQ(a.size(), size_t(5));
    CHECK(a.size() == 5 && a[0] == 3 && a[1] == 4 && a[4] == 4);
    CHECK_EQ(frameShapeDefault(a), 4);
    auto open = frameShapeOf(shapedTrace({4, 4, 2}, true));              // the playback ended inside a frame: the open group is kept as seen
    CHECK(open == (std::vector<uint8_t>{4, 4, 2}));
    CHECK(frameShapeOf(shapedTrace({1, 1, 1, 1})).empty());              // one tick per frame is the silent replay's own way: nothing to copy
    CHECK(frameShapeOf(RealTrace{}).empty());
    CHECK(frameShapeOf(shapedTrace({20, 4})).empty());                   // a group longer than kMaxFrameTicks is not a frame
    RealTrace gap = shapedTrace({4, 4});                                // a tick is missing (a pause): the grouping cannot be read
    gap.calls[5].tick = 6;
    CHECK(frameShapeOf(gap).empty());
    RealTrace late;                                                      // a trace that does not start at tick 0
    late.begin(1, 1, "L", 0);
    for (int t = 5; t < 13; t++) { int i = late.beginCall(t, double(t), 1.f / 240.f, 1.f, (t - 5) % 4 == 3 ? TraceFlag::LastTick : uint8_t(0), Sample{}); late.endCall(i, double(t)); }
    CHECK(frameShapeOf(late).empty());
    CHECK_EQ(frameShapeDefault({}), 1);
}

TEST(trace_tick_series_and_stats) {
    RealTrace tr;
    tr.begin(1, 1, "L", 0);
    struct C { int tick; double clock, after; uint8_t fl; };
    // ticks 0..9: tick 4 is called twice (the game's call did not move the clock the first time), tick 7 is never called, tick 9 is a half-tick call
    std::vector<C> cs = {{0, 0, 1, 0}, {1, 1, 2, 0}, {2, 2, 3, 0}, {3, 3, 4, 0}, {4, 4, 4, 0}, {4, 4, 5, TraceFlag::LastTick}, {5, 5, 6, 0},
                         {6, 6, 7, 0}, {8, 8, 9, 0}, {9, 9, 10, TraceFlag::HalfTick}};
    for (size_t i = 0; i < cs.size(); i++) {
        Sample s = tsm(cs[i].tick);
        if (i == 5) s.y1 += 50.f;                                             // the second call of tick 4 must not replace the first one
        int idx = tr.beginCall(cs[i].tick, cs[i].clock, 1.f / 240.f, 1.f, cs[i].fl, s);
        tr.endCall(idx, cs[i].after);
        if (i % 5 == 4) tr.noteFrame(1.f / 60.f);
    }
    auto ts = tickSeries(tr);
    CHECK_EQ(ts.size(), 10); CHECK(ts.has(4)); CHECK(!ts.has(7)); CHECK(!ts.has(10)); CHECK(!ts.has(-1));
    CHECK_EQ(ts.ticksWithData(), 9); CHECK_EQ(ts.count[4], uint16_t(2)); CHECK_EQ(ts.call[4], 4); CHECK_EQ(ts.call[8], 8);
    CHECK(!sampleDiffers(ts.s[4], tsm(4), 0.f));
    auto st = traceStats(tr);
    CHECK_EQ(st.calls, size_t(10)); CHECK_EQ(st.firstTick, 0); CHECK_EQ(st.lastTick, 9); CHECK_EQ(st.ticksSeen, 9); CHECK_EQ(st.skippedTicks, 1);
    CHECK_EQ(st.repeatedCalls, 1); CHECK_EQ(st.backwards, 0); CHECK_EQ(st.wild, 0); CHECK_EQ(st.halfCalls, size_t(1)); CHECK_EQ(st.lastCalls, size_t(1));
    CHECK_EQ(st.clockInside1, size_t(9)); CHECK_EQ(st.clockInsideNone, size_t(1)); CHECK_EQ(st.clockInsideHalf, size_t(0)); CHECK_EQ(st.clockInsideOther, size_t(0));
    CHECK_EQ(st.stepPairs, size_t(9)); CHECK_EQ(st.stepNormal, size_t(7)); CHECK(st.stepMedian == 1.0); CHECK(st.stepMin == 0.0); CHECK(st.stepMax == 2.0);
    CHECK(std::fabs(st.tps - 240.0) < 1e-9);
    CHECK_EQ(st.frames, size_t(2)); CHECK(std::fabs(st.fpsAvg - 60.0) < 1e-3); CHECK(std::fabs(st.fpsMin - 60.0) < 1e-3);
    CHECK_EQ(st.stepsPerFrame.size(), size_t(1)); CHECK_EQ(st.stepsPerFrame[0].first, 5); CHECK_EQ(st.stepsPerFrame[0].second, 2);
    // strange calls are counted and never become a tick of the series
    tr.beginCall(3, 3.0, 1.f / 240.f, 1.f, 0, tsm(3));                        // goes back
    tr.beginCall(kTraceMaxTick + 10, 1e9, 1.f / 240.f, 1.f, 0, tsm(3));       // out of range
    tr.beginCall(10, 10.4, 1.f / 240.f, 0.5f, 0, tsm(10));                    // a clock that is not on a whole tick, time warp 0.5
    auto ts2 = tickSeries(tr);
    CHECK_EQ(ts2.size(), 11); CHECK(ts2.has(10));
    auto st2 = traceStats(tr);
    CHECK_EQ(st2.backwards, 1); CHECK_EQ(st2.wild, 1);                         // the wild call is counted once: it is not the "tick before" the next call
    CHECK_EQ(st2.fractional, size_t(1)); CHECK(st2.twMin == 0.5f); CHECK(st2.twMax == 1.f);
    RealTrace none; none.begin(1, 1, "L", 0);
    CHECK_EQ(tickSeries(none).size(), 0); CHECK_EQ(traceStats(none).calls, size_t(0));
    // 4 calls per display frame, 120 ticks: the partial first and last frame are not counted in the histogram
    auto tr4 = traceOf(tsmRun(120));
    auto s4 = traceStats(tr4);
    CHECK_EQ(s4.stepsPerFrame.size(), size_t(1)); CHECK_EQ(s4.stepsPerFrame[0].first, 4); CHECK_EQ(s4.stepsPerFrame[0].second, 28);
    CHECK(std::fabs(s4.fpsAvg - 60.0) < 1e-3); CHECK(std::fabs(s4.tps - 240.0) < 1e-9);
    // one step per frame (a 240 FPS game) and a 30 FPS game (8 steps)
    CHECK_EQ(traceStats(traceOf(tsmRun(100), 0, 1)).stepsPerFrame[0].first, 1);
    CHECK_EQ(traceStats(traceOf(tsmRun(100), 0, 8)).stepsPerFrame[0].first, 8);
}

TEST(trace_compare_identical) {
    auto base = tsmRun(300);
    auto tr = traceOf(base);
    auto c = compareSamples(base, tickSeries(tr));
    CHECK(c.ok); CHECK(c.verdict == TraceVerdict::Identical);
    CHECK_EQ(c.compared, 300); CHECK_EQ(c.firstOver, -1); CHECK_EQ(c.firstAny, -1); CHECK_EQ(c.overCount, 0); CHECK_EQ(c.missingReal, 0);
    CHECK_EQ(c.shifts.size(), size_t(7)); CHECK_EQ(c.shifts[0].k, -3); CHECK_EQ(c.shifts[3].k, 0); CHECK_EQ(c.shifts[6].k, 3);
    CHECK_EQ(c.shifts[3].matched, 300); CHECK_EQ(c.shifts[3].runLen, 300); CHECK_EQ(c.shifts[3].runStart, 0); CHECK_EQ(c.shifts[3].firstMismatch, -1);
    CHECK_EQ(c.shifts[4].matched, 0);                                          // k=+1: nothing equal (x moves every tick)
    CHECK_EQ(c.bestK, 0); CHECK(!c.deathKnown);
    // below the limit: reported as "a difference of any size", but it is not a difference
    auto sim = base;
    sim[120].y1 += 5e-5f;
    auto c2 = compareSamples(sim, tickSeries(tr));
    CHECK(c2.verdict == TraceVerdict::Identical); CHECK_EQ(c2.firstAny, 120); CHECK_EQ(c2.firstOver, -1); CHECK_EQ(c2.overCount, 0);
    // every value counts: yVel of player 2 alone is enough
    sim = base;
    sim[77].vy2 += 0.01f;
    auto c3 = compareSamples(sim, tickSeries(tr));
    CHECK_EQ(c3.firstOver, 77); CHECK_EQ(c3.overCount, 1);
    CHECK(c3.simAt.vy2 == sim[77].vy2); CHECK(c3.realAt.vy2 == base[77].vy2);
    // a NaN is never "the same"
    sim = base;
    sim[10].x1 = std::nanf("");
    CHECK_EQ(compareSamples(sim, tickSeries(tr)).firstOver, 10);
    // a different epsilon
    sim = base;
    sim[30].y1 += 0.01f;
    CHECK_EQ(compareSamples(sim, tickSeries(tr), 0.1f).firstOver, -1); CHECK_EQ(compareSamples(sim, tickSeries(tr), 1e-3f).firstOver, 30);
}

TEST(trace_compare_first_difference) {
    auto base = tsmRun(400);
    auto tr = traceOf(base);
    auto sim = base;
    for (int t = 250; t < 400; t++) { sim[size_t(t)].y1 += 3.f + 0.1f * float(t - 250); sim[size_t(t)].vy1 -= 0.5f; }   // a different jump from tick 250 on
    sim[100].vy2 += 4e-4f;                                                     // noise below the limit
    auto c = compareSamples(sim, tickSeries(tr));
    CHECK(c.ok); CHECK_EQ(c.firstOver, 250); CHECK_EQ(c.firstAny, 100); CHECK_EQ(c.overCount, 150); CHECK_EQ(c.compared, 400);
    CHECK(c.simAt.y1 == sim[250].y1); CHECK(c.realAt.y1 == base[250].y1); CHECK(c.simAt.vy1 == sim[250].vy1);
    CHECK(c.verdict == TraceVerdict::NotAShift);                               // x moves 5 per tick: no k explains a different y
    CHECK_EQ(c.shifts[3].firstMismatch, 250); CHECK_EQ(c.shifts[3].matched, 250); CHECK_EQ(c.shifts[3].tailMatched, 0); CHECK_EQ(c.shifts[3].tailCompared, 150);
    CHECK_EQ(c.bestK, 0);
    // a single bad tick in the middle is a one-off, and is said to be one
    sim = base;
    sim[120].y1 += 0.01f;
    auto b = compareSamples(sim, tickSeries(tr));
    CHECK_EQ(b.firstOver, 120); CHECK_EQ(b.overCount, 1); CHECK(b.verdict == TraceVerdict::NotAShift);
    // too few ticks after the first difference to tell a shifted clock from different physics (the silent replay ended there)
    std::vector<Sample> shortSim(base.begin(), base.begin() + 203);
    for (int t = 200; t < 203; t++) shortSim[size_t(t)].y1 += 5.f;
    auto s3 = compareSamples(shortSim, tickSeries(tr));
    CHECK_EQ(s3.firstOver, 200); CHECK(s3.verdict == TraceVerdict::TooShortToTell); CHECK_EQ(s3.shifts[3].tailCompared, 3);
    shortSim = std::vector<Sample>(base.begin(), base.begin() + 204);
    for (int t = 200; t < 204; t++) shortSim[size_t(t)].y1 += 5.f;
    CHECK(compareSamples(shortSim, tickSeries(tr)).verdict == TraceVerdict::NotAShift);   // 4 ticks follow: enough to judge
    // the silent replay is longer than the real trace: the extra ticks are not compared
    auto longSim = tsmRun(500);
    auto lc = compareSamples(longSim, tickSeries(tr));
    CHECK(lc.ok); CHECK_EQ(lc.simBeyondReal, 100); CHECK_EQ(lc.compared, 400); CHECK(lc.verdict == TraceVerdict::Identical);
}

TEST(trace_compare_shifts) {
    auto base = tsmRun(420);
    auto tr = traceOf(base);
    // silent[t] == real[t + k] over the whole run: k > 0 = the silent replay is AHEAD of the real game
    for (int k : {1, 2, 3, -1, -2, -3}) {
        std::vector<Sample> sim;
        for (int t = 0; t < 400; t++) sim.push_back(base[size_t(std::max(0, t + k))]);
        auto c = compareSamples(sim, tickSeries(tr));
        CHECK(c.ok); CHECK(c.verdict == TraceVerdict::ShiftedWhole); CHECK_EQ(c.verdictK, k); CHECK_EQ(c.bestK, k);
        const auto& sh = c.shifts[size_t(k + kTraceMaxShift)];
        CHECK_EQ(sh.k, k); CHECK_EQ(sh.matched, sh.compared); CHECK(sh.compared >= 396); CHECK_EQ(sh.firstMismatch, -1);
        CHECK(c.firstOver >= 0 && c.firstOver <= 1);                           // different from the first ticks on
    }
    // equal until tick 200, then one tick LOST (the silent replay is one tick ahead from there on)
    std::vector<Sample> sim;
    for (int t = 0; t < 400; t++) sim.push_back(t < 200 ? base[size_t(t)] : base[size_t(t + 1)]);
    auto c = compareSamples(sim, tickSeries(tr));
    CHECK(c.verdict == TraceVerdict::ShiftedFromFirstDiff); CHECK_EQ(c.verdictK, 1); CHECK_EQ(c.firstOver, 200); CHECK_EQ(c.bestK, 0);
    CHECK_EQ(c.shifts[4].tailMatched, 200); CHECK_EQ(c.shifts[4].tailCompared, 200); CHECK_EQ(c.shifts[3].matched, 200);
    // equal until tick 200, then one tick GAINED (behind from there on)
    sim.clear();
    for (int t = 0; t < 400; t++) sim.push_back(t < 200 ? base[size_t(t)] : base[size_t(t - 1)]);
    c = compareSamples(sim, tickSeries(tr));
    CHECK(c.verdict == TraceVerdict::ShiftedFromFirstDiff); CHECK_EQ(c.verdictK, -1); CHECK_EQ(c.firstOver, 200);
    // a shift of 5 ticks is outside the test range: not a shift
    sim.clear();
    for (int t = 0; t < 400; t++) sim.push_back(base[size_t(t + 5)]);
    CHECK(compareSamples(sim, tickSeries(tr)).verdict == TraceVerdict::NotAShift);
}

// v0.3.2: a click that takes effect k ticks later in one run than in the other. x stays in step, only the jump is shifted: the whole-state test cannot
// find a k (x moves every tick), the vertical-only test (y, yVel; x ignored) can.
static std::vector<Sample> jumpRun(int n, const std::vector<int>& presses, int lag) {
    std::vector<Sample> v;
    for (int t = 0; t < n; t++) {
        Sample s;
        s.x1 = float(t);
        int last = -1000;
        for (int p : presses) if (p + lag < t) last = p + lag;                 // a press counts from the next tick on
        s.y1 = float(std::min(t - last, 20));
        s.vy1 = (t - last < 20) ? 1.f : 0.f;
        v.push_back(s);
    }
    return v;
}

TEST(trace_compare_vertical_shift) {
    // the real run takes every press 3 ticks later than the silent one: silent[t] == real[t + 3] for y and yVel, never for x
    auto sim = jumpRun(400, {50, 200}, 0);
    auto tr = traceOf(jumpRun(400, {50, 200}, 3));
    auto c = compareSamples(sim, tickSeries(tr));
    CHECK(c.ok); CHECK_EQ(c.firstOver, 51); CHECK_EQ(c.vFirstOver, 51); CHECK_EQ(c.xFirstOver, -1);       // x is equal at k = 0 at every tick
    CHECK(c.verdict == TraceVerdict::NotAShift);                                                            // the whole state: no k (x moves every tick)
    CHECK(c.vverdict == TraceVerdict::ShiftedWhole); CHECK_EQ(c.vverdictK, 3); CHECK_EQ(c.vbestK, 3);
    CHECK_EQ(c.vshifts.size(), size_t(7)); CHECK_EQ(c.vshifts[6].k, 3); CHECK_EQ(c.vshifts[6].matched, c.vshifts[6].compared); CHECK_EQ(c.vshifts[6].compared, 397);
    CHECK_EQ(c.shifts[6].matched, 0);                                                                        // the whole-state table is unchanged by the new test
    // the other direction: the silent run takes the presses 2 ticks later
    auto c2 = compareSamples(jumpRun(400, {50, 200}, 2), tickSeries(traceOf(jumpRun(400, {50, 200}, 0))));
    CHECK(c2.vverdict == TraceVerdict::ShiftedWhole); CHECK_EQ(c2.vverdictK, -2); CHECK(c2.verdict == TraceVerdict::NotAShift);
    // only the SECOND press is late (equal until tick 200): shifted from the first difference on, and the first jump is equal at k = 0
    auto c3 = compareSamples(jumpRun(400, {50, 200}, 0), tickSeries(traceOf(jumpRun(400, {50, 203}, 0))));
    CHECK_EQ(c3.firstOver, 201); CHECK_EQ(c3.vFirstOver, 201); CHECK(c3.vverdict == TraceVerdict::ShiftedFromFirstDiff); CHECK_EQ(c3.vverdictK, 3);
    CHECK(c3.verdict == TraceVerdict::NotAShift);
    // x differs, y and yVel never: "only x differs"
    auto simX = jumpRun(300, {50}, 0);
    auto realX = jumpRun(300, {50}, 0);
    for (int t = 100; t < 300; t++) realX[size_t(t)].x1 += 0.5f;               // (an offset of 2 would be a shift of 2 ticks: x moves 1 per tick)
    auto c4 = compareSamples(simX, tickSeries(traceOf(realX)));
    CHECK_EQ(c4.firstOver, 100); CHECK_EQ(c4.xFirstOver, 100); CHECK_EQ(c4.vFirstOver, -1); CHECK(c4.vverdict == TraceVerdict::Identical); CHECK(c4.verdict == TraceVerdict::NotAShift);
    // a different jump (not the same path, only later): no k explains it, in either test
    auto simD = jumpRun(300, {50}, 0);
    auto realD = jumpRun(300, {50}, 3);
    for (int t = 60; t < 120; t++) realD[size_t(t)].y1 += 7.f * float((t % 5) + 1);                         // the real jump is bumpy
    auto c5 = compareSamples(simD, tickSeries(traceOf(realD)));
    CHECK(c5.vverdict == TraceVerdict::NotAShift); CHECK(c5.verdict == TraceVerdict::NotAShift);
    // identical runs: nothing to explain, in both tests
    auto c6 = compareSamples(sim, tickSeries(traceOf(sim)));
    CHECK(c6.verdict == TraceVerdict::Identical); CHECK(c6.vverdict == TraceVerdict::Identical); CHECK_EQ(c6.vFirstOver, -1); CHECK_EQ(c6.xFirstOver, -1);
    // a whole-state shift is a vertical shift too, but the report only needs the whole-state explanation
    auto base = tsmRun(420);
    std::vector<Sample> simS;
    for (int t = 0; t < 400; t++) simS.push_back(base[size_t(t + 2)]);
    auto c7 = compareSamples(simS, tickSeries(traceOf(base)));
    CHECK(c7.verdict == TraceVerdict::ShiftedWhole); CHECK_EQ(c7.verdictK, 2);
    // with no comparison possible the vertical table is still 7 entries long, and empty
    auto c8 = compareSamples({}, tickSeries(RealTrace{}));
    CHECK(!c8.ok); CHECK_EQ(c8.vshifts.size(), size_t(7)); CHECK_EQ(c8.vshifts[0].compared, 0);
    // the helper itself: x is ignored, both players count
    Sample a{1.f, 2.f, 3.f, 4.f, 5.f, 6.f}, b = a;
    b.x1 += 9.f; b.x2 -= 9.f;
    CHECK(!verticalDiffers(a, b, 1e-3f)); CHECK(sampleDiffers(a, b, 1e-3f));
    b = a; b.vy2 += 0.5f;
    CHECK(verticalDiffers(a, b, 1e-3f));
    b = a; b.y1 = std::nanf("");
    CHECK(verticalDiffers(a, b, 1e-3f));
}

TEST(trace_report_vertical_shift) {
    GdfwrFile f = fileFromActions({{50, 0, 1}, {80, 0, 0}, {200, 0, 1}, {230, 0, 0}}, 400);
    auto ev = finalRunEvents(f.macro);
    auto sim = jumpRun(400, {50, 200}, 0);
    auto real = jumpRun(400, {50, 200}, 3);
    RealTrace tr;
    tr.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) {
        int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, TraceFlag::LastTick, real[size_t(t)]);
        tr.endCall(idx, double(t) + 1.0);
        if (t % 4 == 3) tr.noteFrame(1.f / 60.f);
    }
    tr.finish(TraceEnd::Completed);
    TraceInput in;
    in.real = &tr; in.macro = &f.macro; in.modVersion = "0.3.2";
    in.file.levelName = "Test Level"; in.file.levelId = 4242; in.file.inputs = 4; in.file.tps = 240;
    in.sim.samples = sim; in.sim.endTick = 399; in.sim.stepMode = "Direct";
    auto R = buildTraceReport(in);
    CHECK(R.compared); CHECK(R.cmp.verdict == TraceVerdict::NotAShift); CHECK(R.cmp.vverdict == TraceVerdict::ShiftedWhole);
    CHECK(anyLineHas(R.popup, "RESULT: NOT a tick shift")); CHECK(textHas(R.popup, "makes the whole state (x, y, yVel) equal"));
    CHECK(textHas(R.popup, "VERTICAL ONLY (y and yVel; x ignored)")); CHECK(textHas(R.popup, "SHIFTED by k=+3 (silent[t] == real[t+3]) over the whole run"));
    CHECK(textHas(R.popup, "x is equal at every compared tick")); CHECK(textHas(R.popup, "EARLIER in the silent replay than in the real playback"));
    CHECK(textHas(R.popup, "suspected, not proven"));
    CHECK(!textHas(R.popup, "differ in more than timing"));                 // the vertical shift explains it: that sentence would contradict it
    CHECK(anyLineHas(R.result, "Vertical-only shift test")); CHECK(anyLineHas(R.log, "Vertical-only shift test"));
    int vlines = 0;
    for (const auto& l : R.log) if (l.rfind("  k=+3: 397 of 397 ticks equal", 0) == 0) vlines++;
    CHECK_EQ(vlines, 1);                                                       // only the vertical table has a perfect row at k=+3
    CHECK(anyLineHas(R.log, "vertical only (y, yVel; x ignored): best shift in this window k=+3"));   // the per-click windows say it too
    CHECK(anyLineHas(R.log, "click #1 (P1): press 50"));
    // the real run takes the presses EARLIER (k < 0): "LATER in the silent replay"
    in.sim.samples = jumpRun(400, {50, 200}, 2);
    RealTrace tr2;
    tr2.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) { int idx = tr2.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, jumpRun(400, {50, 200}, 0)[size_t(t)]); tr2.endCall(idx, double(t) + 1.0); }
    in.real = &tr2;
    auto R2 = buildTraceReport(in);
    CHECK(R2.cmp.vverdict == TraceVerdict::ShiftedWhole); CHECK_EQ(R2.cmp.vverdictK, -2);
    CHECK(textHas(R2.popup, "SHIFTED by k=-2")); CHECK(textHas(R2.popup, "LATER in the silent replay than in the real playback"));
    // only the second press is late: "equal until tick 200"
    in.sim.samples = jumpRun(400, {50, 200}, 0);
    RealTrace tr3;
    tr3.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    auto r3 = jumpRun(400, {50, 203}, 0);
    for (int t = 0; t < 400; t++) { int idx = tr3.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, r3[size_t(t)]); tr3.endCall(idx, double(t) + 1.0); }
    in.real = &tr3;
    auto R3 = buildTraceReport(in);
    CHECK(R3.cmp.vverdict == TraceVerdict::ShiftedFromFirstDiff);
    CHECK(textHas(R3.popup, "equal until tick 200; from tick 201 on the vertical movement")); CHECK(textHas(R3.popup, "SHIFTED by k=+3"));
    // only x differs
    auto rx = jumpRun(400, {50, 200}, 0);
    for (int t = 100; t < 400; t++) rx[size_t(t)].x1 += 0.5f;
    RealTrace tr4;
    tr4.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) { int idx = tr4.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, rx[size_t(t)]); tr4.endCall(idx, double(t) + 1.0); }
    in.real = &tr4;
    auto R4 = buildTraceReport(in);
    CHECK(R4.cmp.vverdict == TraceVerdict::Identical); CHECK(textHas(R4.popup, "no difference at any compared tick - only x differs (first at tick 100)"));
    // nothing explains it in either test: the old sentence (different frame structure or physics) is back, and it is still marked as a suspicion
    auto rd = jumpRun(400, {50, 200}, 3);
    for (int t = 60; t < 120; t++) rd[size_t(t)].y1 += 7.f * float((t % 5) + 1);
    RealTrace tr5;
    tr5.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) { int idx = tr5.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, rd[size_t(t)]); tr5.endCall(idx, double(t) + 1.0); }
    in.real = &tr5;
    auto R5 = buildTraceReport(in);
    CHECK(R5.cmp.vverdict == TraceVerdict::NotAShift);
    CHECK(textHas(R5.popup, "no shift in -3..+3 explains it either")); CHECK(textHas(R5.popup, "differ in more than timing")); CHECK(textHas(R5.popup, "suspected, not proven"));
    // one-off differences and identical runs get no vertical paragraph
    in.real = &tr;
    in.sim.samples = real;
    auto R6 = buildTraceReport(in);
    CHECK(R6.cmp.verdict == TraceVerdict::Identical); CHECK(!anyLineHas(R6.popup, "VERTICAL ONLY")); CHECK(!anyLineHas(R6.popup, "Vertical only"));
}

TEST(trace_compare_death_inside_a_step) {
    auto base = tsmRun(400);
    auto tr = traceOf(base);
    std::vector<Sample> sim(base.begin(), base.begin() + 301);                 // ticks 0..300: the silent replay died DURING tick 300
    auto c = compareSamples(sim, tickSeries(tr), kTraceEpsilon, 300, &base[301]);
    CHECK(c.verdict == TraceVerdict::Identical);                               // every tick STARTS in the same state ...
    CHECK(c.deathKnown); CHECK_EQ(c.deathTick, 300); CHECK(c.deathRealHave); CHECK(c.realContinued); CHECK(c.deathEqual);   // ... and even the dying step moves the same
    Sample moved = base[301];
    moved.y1 += 2.f;
    c = compareSamples(sim, tickSeries(tr), kTraceEpsilon, 300, &moved);
    CHECK(c.deathKnown); CHECK(c.deathRealHave); CHECK(!c.deathEqual);        // the movement of that step already differs
    CHECK(c.deathReal.y1 == base[301].y1); CHECK(c.deathSim.y1 == moved.y1);
    auto shortTr = traceOf(std::vector<Sample>(base.begin(), base.begin() + 301));   // the real run has no tick 301 either
    c = compareSamples(sim, tickSeries(shortTr), kTraceEpsilon, 300, &base[301]);
    CHECK(c.deathKnown); CHECK(!c.deathRealHave); CHECK(!c.realContinued);
    c = compareSamples(sim, tickSeries(tr), kTraceEpsilon, 300, nullptr);      // no sample after the dying step: nothing to say
    CHECK(!c.deathKnown);
    c = compareSamples(sim, tickSeries(tr), kTraceEpsilon, -1, &base[301]);    // did not die
    CHECK(!c.deathKnown);
}

TEST(trace_compare_gaps_and_no_data) {
    auto base = tsmRun(200);
    RealTrace tr;
    tr.begin(1, 1, "L", 0);
    for (int t = 0; t < 200; t++) if (t != 50 && t != 51 && t != 120) tr.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, base[size_t(t)]);
    auto c = compareSamples(base, tickSeries(tr));
    CHECK(c.ok); CHECK_EQ(c.missingReal, 3); CHECK_EQ(c.compared, 197); CHECK(c.verdict == TraceVerdict::Identical);
    auto none = compareSamples(std::vector<Sample>{}, tickSeries(tr));
    CHECK(!none.ok); CHECK(!none.why.empty()); CHECK(none.verdict == TraceVerdict::NoData);
    RealTrace empty;
    empty.begin(1, 1, "L", 0);
    CHECK(!compareSamples(base, tickSeries(empty)).ok);
    auto late = traceOf(tsmRun(50), 500);                                      // the real trace starts at tick 500: no tick in common
    auto lc = compareSamples(base, tickSeries(late));
    CHECK(!lc.ok); CHECK(!lc.why.empty());
}

TEST(trace_click_facts) {
    GdfwrFile f = fileFromActions({{100, 0, 1}, {140, 0, 0}, {250, 1, 1}, {270, 1, 0}, {300, 0, 1}, {360, 0, 0}, {500, 0, 1}, {520, 0, 0}}, 700);
    auto ev = finalRunEvents(f.macro);
    CHECK_EQ(ev.size(), size_t(8));
    auto base = tsmRun(700);
    // the real playback feeds the inputs with editedTick <= tick (feedReplay). The call at tick 300 never happens, so the press of 300 is applied at 301.
    RealTrace tr;
    tr.begin(f.macro.macroHash, 1, "L", ev.size());
    size_t next = 0;
    for (int t = 0; t < 700; t++) {
        if (t == 300) continue;
        int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, t == 301 ? TraceFlag::LastTick : 0, base[size_t(t)]);
        int first = int(next), n = 0;
        while (next < ev.size() && ev[next].editedTick <= t) { next++; n++; }
        if (n) tr.noteFed(idx, first, n);
        tr.endCall(idx, double(t) + 1.0);
        if (t % 4 == 3) tr.noteFrame(1.f / 60.f);
    }
    auto series = tickSeries(tr);
    auto sim = base;
    for (int t = 302; t < 330; t++) sim[size_t(t)].y1 += 2.f;                  // the silent replay differs for a while after the late press
    auto facts = nearestClickFacts(f.macro, sim, series, tr, 310);
    CHECK_EQ(facts.size(), size_t(4));
    CHECK_EQ(facts[0].player, 0); CHECK_EQ(facts[0].number, 2); CHECK_EQ(facts[0].distance, 0);      // the player holds the second P1 click at tick 310
    CHECK_EQ(facts[1].player, 1); CHECK_EQ(facts[1].number, 1); CHECK_EQ(facts[1].distance, 40);     // P2 released at 270
    CHECK_EQ(facts[2].player, 0); CHECK_EQ(facts[2].number, 1); CHECK_EQ(facts[2].distance, 170);    // P1 released at 140
    CHECK_EQ(facts[3].player, 0); CHECK_EQ(facts[3].number, 3); CHECK_EQ(facts[3].distance, 190);    // P1 presses at 500
    const auto& p = facts[0].press;
    CHECK_EQ(facts[0].pressTick, 300); CHECK(facts[0].hasRelease); CHECK_EQ(facts[0].releaseTick, 360);
    CHECK_EQ(p.tick, 300); CHECK(p.press); CHECK(p.realApplied); CHECK_EQ(p.realTick, 301); CHECK_EQ(p.realFlags, uint8_t(TraceFlag::LastTick));   // one tick late
    CHECK(p.callsAround.find("301(L f75 +1)") != std::string::npos);
    CHECK(p.callsAround.find("299(") != std::string::npos);
    CHECK_EQ(p.local.lo, 297); CHECK_EQ(p.local.hi, 312); CHECK_EQ(p.local.firstOver, 302); CHECK(p.local.simAt.y1 == sim[302].y1); CHECK(p.local.realAt.y1 == base[302].y1);
    const auto& r = facts[0].release;
    CHECK(!r.press); CHECK_EQ(r.tick, 360); CHECK(r.realApplied); CHECK_EQ(r.realTick, 360);
    CHECK_EQ(r.local.firstOver, -1); CHECK_EQ(r.local.compared, 16); CHECK_EQ(r.local.bestK, 0);      // after tick 330 the two are equal again
    CHECK_EQ(facts[1].press.realTick, 250);
    // the limit, and a reference after the last click
    CHECK_EQ(nearestClickFacts(f.macro, sim, series, tr, 310, 2).size(), size_t(2));
    auto late = nearestClickFacts(f.macro, sim, series, tr, 690, 1);
    CHECK_EQ(late.size(), size_t(1)); CHECK_EQ(late[0].number, 3); CHECK_EQ(late[0].distance, 170);
    // an input that no call applied
    RealTrace tr2;
    tr2.begin(1, 1, "L", 8);
    for (int t = 0; t < 200; t++) tr2.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, base[size_t(t)]);
    auto f2 = nearestClickFacts(f.macro, base, tickSeries(tr2), tr2, 120, 1);
    CHECK_EQ(f2.size(), size_t(1)); CHECK(!f2[0].press.realApplied); CHECK_EQ(f2[0].press.realTick, -1);
}

TEST(trace_report_text) {
    GdfwrFile f = fileFromActions({{100, 0, 1}, {140, 0, 0}, {300, 0, 1}, {360, 0, 0}}, 700);
    auto ev = finalRunEvents(f.macro);
    auto base = tsmRun(700);
    RealTrace tr;
    tr.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    size_t next = 0;
    for (int t = 0; t < 700; t++) {
        if (t == 300) continue;                                                // the press of tick 300 is applied at 301 in the real playback
        int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, base[size_t(t)]);
        int first = int(next), n = 0;
        while (next < ev.size() && ev[next].editedTick <= t) { next++; n++; }
        if (n) tr.noteFed(idx, first, n);
        tr.endCall(idx, double(t) + 1.0);
        if (t % 4 == 3) tr.noteFrame(1.f / 60.f);
    }
    tr.finish(TraceEnd::Completed);
    TraceInput in;
    in.real = &tr;
    in.macro = &f.macro;
    in.modVersion = "0.3.2";
    in.file.levelName = "Test Level"; in.file.levelId = 4242; in.file.inputs = 4; in.file.twoPlayer = false; in.file.tps = 240; in.file.fpsAvg = 59.5f; in.file.fpsMin = 31.f;
    in.sim.samples = base;
    in.sim.samples.resize(331);                                                // the silent replay died during tick 330
    for (int t = 302; t <= 330; t++) in.sim.samples[size_t(t)].y1 += 2.f;
    in.sim.died = true; in.sim.deathTick = 330; in.sim.hasDeathSample = true; in.sim.deathSample = base[331]; in.sim.killer = "Killed by: Spike";
    in.sim.stepMode = "Direct"; in.sim.stepProbe = "direct +60.0, update +60.0"; in.sim.steps = 331; in.sim.calls = 331; in.sim.lastCalls = 331;
    in.sim.dtMin = in.sim.dtMax = 1.f / 240.f;
    auto R = buildTraceReport(in);
    CHECK(R.compared); CHECK(R.cmp.ok); CHECK_EQ(R.cmp.firstOver, 302); CHECK(R.headline == "first difference at tick 302");
    CHECK(R.cmp.verdict == TraceVerdict::NotAShift);
    CHECK(anyLineHas(R.popup, "FIRST TICK WHERE THEY DIFFER: tick 302"));
    CHECK(anyLineHas(R.popup, "silent replay P1: x ")); CHECK(anyLineHas(R.popup, "real playback P1: x ")); CHECK(anyLineHas(R.popup, "silent replay P2: x "));   // tsm() has a second player
    CHECK(anyLineHas(R.popup, "difference (silent - real): dx +0.0000  dy +2.0000"));
    CHECK(anyLineHas(R.popup, "DIED during tick 330")); CHECK(textHas(R.popup, "the real playback went on (it has tick 331)")); CHECK(!anyLineHas(R.popup, "tick ."));
    CHECK(anyLineHas(R.log, "the silent replay ended at tick 330, before this tick: nothing to compare here")); CHECK(!anyLineHas(R.log, " of -"));   // the click at 360 is after the death
    CHECK(textHas(R.popup, "Vertical only (y and yVel; x ignored): no shift in -3..+3 explains it either"));
    CHECK(anyLineHas(R.popup, "Step mode: Direct")); CHECK(anyLineHas(R.popup, "FPS")); CHECK(anyLineHas(R.popup, "TPS")); CHECK(anyLineHas(R.popup, "click-between-steps: OFF"));
    CHECK(anyLineHas(R.popup, "RESULT: NOT a tick shift"));
    CHECK(!anyLineHas(R.popup, "click #"));                                    // the per-click facts are for the log
    CHECK(anyLineHas(R.result, "Shift test")); CHECK(anyLineHas(R.result, "k=+1:")); CHECK(anyLineHas(R.result, "Frame structure, REAL")); CHECK(anyLineHas(R.result, "Frame structure, SILENT"));
    CHECK(anyLineHas(R.result, "Click between steps")); CHECK(anyLineHas(R.result, "(start-up check: direct +60.0, update +60.0)"));
    CHECK(anyLineHas(R.log, "click #2 (P1)"));                                 // the click being held at the death (tick 330): the second click
    CHECK(anyLineHas(R.log, "NOT the macro tick (+1)"));
    CHECK(anyLineHas(R.log, "real calls around it"));
    CHECK(anyLineHas(R.log, "context around tick 302"));
    CHECK(anyLineHas(R.log, "Killed by: Spike"));
    CHECK(anyLineHas(R.log, "steps per frame: 3 x 1, 4 x 172"));              // 4 calls per frame, but the frame with the missing call 300 has 3
    // two numbers per line of the csv header: one row per call, and one row per tick
    CHECK(R.callsCsv.rfind("call,tick,clock,", 0) == 0); CHECK(R.compareCsv.rfind("tick,silent_x1,", 0) == 0);
    CHECK_EQ(std::count(R.callsCsv.begin(), R.callsCsv.end(), '\n'), std::ptrdiff_t(tr.calls.size() + 1));
    CHECK_EQ(std::count(R.compareCsv.begin(), R.compareCsv.end(), '\n'), std::ptrdiff_t(701));
    // identical traces and a dying step that moves the same: the report says the difference is inside the step
    auto in2 = in;
    in2.sim.samples = std::vector<Sample>(base.begin(), base.begin() + 331);
    auto R2 = buildTraceReport(in2);
    CHECK(R2.compared); CHECK(R2.cmp.verdict == TraceVerdict::Identical); CHECK(R2.headline == "identical at every compared tick");
    CHECK(anyLineHas(R2.popup, "NO DIFFERENCE")); CHECK(anyLineHas(R2.popup, "INSIDE the step")); CHECK(anyLineHas(R2.popup, "EQUAL"));
    // a whole-run shift is described with its direction
    auto in3 = in;
    in3.sim.died = false; in3.sim.hasDeathSample = false; in3.sim.endTick = 395;
    in3.sim.samples.clear();
    for (int t = 0; t < 400; t++) in3.sim.samples.push_back(base[size_t(t + 2)]);
    auto R3 = buildTraceReport(in3);
    CHECK(R3.cmp.verdict == TraceVerdict::ShiftedWhole); CHECK_EQ(R3.cmp.verdictK, 2);
    CHECK(anyLineHas(R3.popup, "AHEAD of the real game")); CHECK(anyLineHas(R3.popup, "k=+2")); CHECK(textHas(R3.popup, "suspected, not proven"));
    // a one-player level: player 2 is all zero in both traces, so only player 1 is printed
    auto base1 = base;
    for (auto& s : base1) { s.x2 = s.y2 = s.vy2 = 0.f; }
    RealTrace tr1;
    tr1.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 700; t++) { int idx = tr1.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, base1[size_t(t)]); tr1.endCall(idx, double(t) + 1.0); }
    auto in1 = in;
    in1.real = &tr1;
    in1.sim.samples = base1;
    in1.sim.samples.resize(331);
    for (int t = 302; t <= 330; t++) in1.sim.samples[size_t(t)].y1 += 2.f;
    in1.sim.hasDeathSample = true; in1.sim.deathSample = base1[331];
    auto R1 = buildTraceReport(in1);
    CHECK(R1.compared); CHECK_EQ(R1.cmp.firstOver, 302);
    CHECK(anyLineHas(R1.popup, "silent replay: x ")); CHECK(anyLineHas(R1.popup, "real playback: x ")); CHECK(!anyLineHas(R1.popup, "P2"));
    // no comparison: no trace / another macro / the setting is off
    TraceInput in4 = in;
    in4.real = nullptr;
    auto R4 = buildTraceReport(in4);
    CHECK(!R4.compared); CHECK(R4.headline.rfind("no comparison:", 0) == 0); CHECK(anyLineHas(R4.popup, "no comparison")); CHECK(anyLineHas(R4.popup, "Replay")); CHECK(anyLineHas(R4.popup, "Analyze"));
    CHECK(R4.callsCsv.empty() && R4.compareCsv.empty());
    TraceInput in5 = in;
    in5.unavailable = "The macro was replaced after the last playback.";
    auto R5 = buildTraceReport(in5);
    CHECK(!R5.compared); CHECK(anyLineHas(R5.popup, "replaced after the last playback")); CHECK(anyLineHas(R5.log, "Step mode of the silent replay"));
    RealTrace emptyTr;
    emptyTr.begin(1, 1, "L", 0);
    TraceInput in6 = in;
    in6.real = &emptyTr;
    CHECK(!buildTraceReport(in6).compared);
    // the real trace is cut / the playback was left
    auto in7 = in;
    RealTrace cut = tr;
    cut.truncated = true; cut.end = TraceEnd::Left;
    in7.real = &cut;
    CHECK(anyLineHas(buildTraceReport(in7).log, "trace cut"));
    auto desc = describeRealTrace(tr);
    CHECK(desc.size() >= 5); CHECK(desc[0].find("700 calls") == std::string::npos);   // 699 calls: tick 300 is missing
    CHECK(desc[0].find("699 calls") != std::string::npos); CHECK(desc[0].find("the level was completed") != std::string::npos);
    CHECK(describeRealTrace(RealTrace{}).size() == 1);
}

// v0.3.3 (Phase 3): the lines about the steps that the game did not take in the silent replay
TEST(trace_lost_step_lines) {
    SimRun S;
    CHECK(lostStepLines(S).empty());                                           // nothing measured (an old caller): the lines are left out
    S.haveFixInfo = true; S.fixOn = true; S.ownClock = true; S.steps = 1000; S.sliceTicks = {500};
    auto L = lostStepLines(S);                                                 // the fix on and nothing lost (the slices are not mentioned then)
    CHECK_EQ(L.size(), size_t(1)); CHECK(L[0].find("Lost steps (v0.3.3): none. In all 1000 ticks") == 0);
    S.redone = 2; S.redoCalls = 2; S.redoTicks = {0, 86};                      // two steps were taken on a repeated call
    L = lostStepLines(S);
    CHECK_EQ(L.size(), size_t(2)); CHECK(L[1].find("the first ones ended at ticks 500.") != std::string::npos);   // something was lost: the slices are mentioned
    CHECK(L[0].find("in 2 of 1000 ticks the game's update() took NO step on the first call (first at tick 0, 86)") != std::string::npos);
    CHECK(L[0].find("(2 repeated calls)") != std::string::npos); CHECK(L[0].find("Ticks that no repeat could fix: 0.") != std::string::npos);
    S.clockForced = 1; S.forcedTicks = {500};                                  // one tick that no repeat could fix
    L = lostStepLines(S);
    CHECK(L[0].find("Ticks that no repeat could fix: 1 (at tick 500: there the mod moved the clock itself, the physics did not move).") != std::string::npos);
    S.redoTicks.assign(8, 7); S.redone = 20;                                   // more ticks than are kept: the list says so
    L = lostStepLines(S);
    CHECK(L[0].find("7, 7, 7, 7, 7, 7, 7, 7, ...)") != std::string::npos);
    S.ownClock = false;                                                        // the game does not move the clock itself: the fix cannot be used
    L = lostStepLines(S);
    CHECK(L[0].find("Lost-step fix (v0.3.3): not used in this way of stepping") == 0); CHECK(L[0].find("moved the clock in 1 of 1000 ticks") != std::string::npos);
    S.fixOn = false;                                                           // the fix switched off in the settings
    L = lostStepLines(S);
    CHECK(L[0].find("Lost-step fix (v0.3.3): OFF in the settings") == 0); CHECK(L[0].find("(first at tick 500)") != std::string::npos);
    S.startStalls = 1; S.xStalls = 3; S.stallTicks = {0, 86, 90}; S.xJumps = 2;   // diagnostics about the player's x
    L = lostStepLines(S);
    CHECK_EQ(L.size(), size_t(3));
    CHECK(L[1].find("Player x (diagnostics): it did not move in the first 1 tick(s); 3 tick(s) in which it moved less than half of the step before (first at tick 0, 86, 90); "
                    "2 tick(s) in which it moved more than one and a half steps.") == 0);
    S.sliceTicks = {86, 171};                                                  // the time slices of the run (only mentioned when something was lost)
    L = lostStepLines(S);
    CHECK_EQ(L.size(), size_t(3)); CHECK(L[2].find("the first ones ended at ticks 86, 171. If the lost steps above line up with these") != std::string::npos);
    // the lines reach every path of the report: no real playback to compare, so the report is the short one, and it still carries them
    TraceInput in;
    in.modVersion = "0.3.3";
    in.sim = S;
    in.unavailable = "No real playback was recorded since the game was started.";
    auto R = buildTraceReport(in);
    CHECK(!R.compared); CHECK(textHas(R.popup, "Lost-step fix (v0.3.3): OFF in the settings")); CHECK(textHas(R.result, "Lost-step fix (v0.3.3): OFF in the settings"));
    CHECK(textHas(R.log, "Player x (diagnostics)"));
}

TEST(trace_text_helpers) {
    auto w = wrapLines("aaa bbb ccc ddd", 7);
    CHECK_EQ(w.size(), size_t(3)); CHECK(w[0] == "aaa bbb"); CHECK(w[1] == "   ccc"); CHECK(w[2] == "   ddd");
    auto n = wrapLines("ab\ncd", 40);
    CHECK_EQ(n.size(), size_t(2)); CHECK(n[0] == "ab"); CHECK(n[1] == "cd");
    auto longWord = wrapLines("abcdefghijklmnopqrstuvwxyz", 8, "");
    for (const auto& l : longWord) CHECK(l.size() <= 8);
    std::string joined;
    for (const auto& l : longWord) joined += l;
    CHECK(joined == "abcdefghijklmnopqrstuvwxyz");                             // nothing lost
    auto empty = wrapLines("", 40);
    CHECK_EQ(empty.size(), size_t(1)); CHECK(empty[0].empty());
    auto tiny = wrapLines("x y z w v u t s r q", 1);                           // a silly width never loops forever
    CHECK(!tiny.empty());
    Sample s{1.5f, 2.25f, -3.f, 10.f, 20.f, 30.f};
    CHECK(sampleText(s, 0) == "x 1.5000  y 2.2500  yVel -3.0000"); CHECK(sampleText(s, 1) == "x 10.0000  y 20.0000  yVel 30.0000"); CHECK(sampleText(s, 0, false) == "1.5000, 2.2500, -3.0000");
    CHECK(stepsPerFrameText({}) == "n/a"); CHECK(stepsPerFrameText({{4, 100}}) == "4 x 100");
    CHECK(stepsPerFrameText({{3, 5}, {4, 100}, {5, 7}}) == "3 x 5, 4 x 100, 5 x 7");
    CHECK(stepsPerFrameText({{1, 1}, {2, 2}, {3, 3}, {4, 4}}, 2).find("(4 different sizes: 1..4)") != std::string::npos);
}


// ---- v0.3.4: what measuring every window from the level start would cost, and the tag of every run ------------------------------------

// ---- v0.3.7: calibration of the silent replay (core/Calibrate.hpp) ---------------------------------------------------------------------------------------
static TickSeries seriesOf(std::vector<Sample> const& v) {
    TickSeries ts;
    ts.s = v;
    ts.have.assign(v.size(), 1);
    ts.call.assign(v.size(), 0);
    ts.count.assign(v.size(), 1);
    return ts;
}
static std::vector<Sample> ramp(int n) {
    std::vector<Sample> v(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) { v[size_t(i)].x1 = float(i); v[size_t(i)].y1 = 20.f; v[size_t(i)].vy1 = 0.f; }
    return v;
}

// ---- v0.4.11: values that are NOT compared: the rotation of the player's sprite, the size of its hit box, its vehicle ------------------------------------
// They decide nothing (sampleDiffers and the baseline gate ignore them); the report shows where the silent replay and the real playback differ in them, to find a cause.
TEST(trace_diagnostic_values_are_never_compared_by_the_gate) {
    Sample a, b;
    a.x1 = b.x1 = 5.f; a.y1 = b.y1 = 6.f; a.vy1 = b.vy1 = 7.f;
    b.rot1 = 48.f; b.rw1 = 99.f; b.rh1 = 77.f; b.mode1 = 4 + 8 + 16;           // everything that is diagnostic differs
    CHECK(!sampleDiffers(a, b, kTraceEpsilon)); CHECK(!sampleDiffers(b, a, kTraceEpsilon));
    b.y1 += 0.5f;                                                              // a compared value differs: it is the compared values that decide
    CHECK(sampleDiffers(a, b, kTraceEpsilon));
}

TEST(trace_diagnostics_compare_and_lines) {
    CHECK(vehicleName(0) == "cube"); CHECK(vehicleName(1) == "ship"); CHECK(vehicleName(2) == "ufo"); CHECK(vehicleName(3) == "ball"); CHECK(vehicleName(4) == "wave");
    CHECK(vehicleName(5) == "robot"); CHECK(vehicleName(6) == "spider"); CHECK(vehicleName(7) == "swing");
    CHECK(vehicleName(4 + 8) == "wave^"); CHECK(vehicleName(1 + 16) == "ship<"); CHECK(vehicleName(2 + 8 + 16) == "ufo^<");
    CHECK(vehicleName(-5) == "cube"); CHECK(vehicleName(1000) == vehicleName(1000 & 31));   // a value that is no code is never an array index
    // the game gave nothing (every value 0 on both sides): nothing is shown
    auto sim = ramp(40);
    auto real = seriesOf(ramp(40));
    CHECK(!compareDiagnostics(sim, real).filled); CHECK(diagnosticLines(sim, real, 20).empty());
    // values given and equal at every tick: three "equal" lines; no reference tick = no table
    for (auto& s : sim) { s.rot1 = 10.f; s.rw1 = 30.f; s.rh1 = 30.f; s.mode1 = 1; }
    for (auto& s : real.s) { s.rot1 = 10.f; s.rw1 = 30.f; s.rh1 = 30.f; s.mode1 = 1; }
    auto eq = compareDiagnostics(sim, real);
    CHECK(eq.filled); CHECK_EQ(eq.rot.first, -1); CHECK_EQ(eq.box.first, -1); CHECK_EQ(eq.vehicle.first, -1); CHECK_EQ(eq.rot.compared, 40); CHECK_EQ(eq.rot.count, 0);
    CHECK(diagCompareText(eq) == "rotation equal; hit box equal; vehicle equal");
    auto eql = diagnosticLines(sim, real, -1);
    CHECK_EQ(eql.size(), size_t(4)); CHECK(anyLineHas(eql, "NOT compared")); CHECK(anyLineHas(eql, "rotation: equal")); CHECK(anyLineHas(eql, "hit box: equal")); CHECK(anyLineHas(eql, "vehicle: equal"));
    CHECK(!anyLineHas(eql, "around tick"));
    // a rotation is an angle: 359.995 and 0.004 are 0.009 degrees apart, +180 and -180 are the same; 359.5 and 0 are not
    sim[3].rot1 = 359.995f; real.s[3].rot1 = 0.004f; sim[4].rot1 = 180.f; real.s[4].rot1 = -180.f;
    CHECK_EQ(compareDiagnostics(sim, real).rot.first, -1);
    sim[5].rot1 = 359.5f; real.s[5].rot1 = 0.f;
    CHECK_EQ(compareDiagnostics(sim, real).rot.first, 5);
    sim[5].rot1 = 10.f; real.s[5].rot1 = 10.f; sim[3].rot1 = sim[4].rot1 = real.s[3].rot1 = real.s[4].rot1 = 10.f;
    // three different first differences
    for (int t = 20; t < 40; t++) real.s[size_t(t)].rot1 = 55.f;               // from tick 20 on: the rotation
    for (int t = 22; t < 24; t++) { real.s[size_t(t)].rw1 = 26.f; real.s[size_t(t)].rh1 = 26.f; }   // ticks 22 and 23: the hit box
    real.s[25].mode1 = 4 + 8;                                                  // tick 25 only: a wave, upside down
    auto d = compareDiagnostics(sim, real);
    CHECK(d.filled); CHECK_EQ(d.rot.first, 20); CHECK_EQ(d.rot.count, 20); CHECK(d.rot.sim == 10.f); CHECK(d.rot.real == 55.f);
    CHECK_EQ(d.box.first, 22); CHECK_EQ(d.box.count, 2); CHECK(d.box.sim == 30.f); CHECK(d.box.real == 26.f); CHECK(d.box.sim2 == 30.f); CHECK(d.box.real2 == 26.f);
    CHECK_EQ(d.vehicle.first, 25); CHECK_EQ(d.vehicle.count, 1); CHECK_EQ(int(d.vehicle.sim), 1); CHECK_EQ(int(d.vehicle.real), 12);
    auto L = diagnosticLines(sim, real, 22, 3, 2);
    CHECK(anyLineHas(L, "rotation: FIRST DIFFERENCE at tick 20: silent 10.000, real 55.000; 20 of 40 compared ticks differ"));
    CHECK(anyLineHas(L, "hit box: FIRST DIFFERENCE at tick 22: silent 30.00 x 30.00, real 26.00 x 26.00; 2 of 40 compared ticks differ"));
    CHECK(anyLineHas(L, "vehicle: FIRST DIFFERENCE at tick 25: silent ship, real wave^; 1 of 40 compared ticks differ"));
    CHECK(anyLineHas(L, "around tick 22 (rotation, hit box, vehicle):"));
    int rows = 0, differentRows = 0;
    for (const auto& l : L) if (l.rfind("    tick ", 0) == 0) { rows++; if (l.find("DIFFERENT") != std::string::npos) differentRows++; }
    CHECK_EQ(rows, 6); CHECK_EQ(differentRows, 5);                             // ticks 19..24: 19 is equal, 20..24 differ (the rotation)
    CHECK(anyLineHas(L, "tick 19: silent    10.000  30.0x30.0  ship")); CHECK(anyLineHas(L, "real    55.000  30.0x30.0  ship"));
    // a window that starts before tick 0, a reference tick outside the run, a tick the real playback never saw
    auto early = diagnosticLines(sim, real, 1, 8, 1);
    int earlyRows = 0;
    for (const auto& l : early) if (l.rfind("    tick ", 0) == 0) earlyRows++;
    CHECK_EQ(earlyRows, 3);                                                    // ticks 0, 1, 2
    CHECK(!anyLineHas(diagnosticLines(sim, real, 100), "around tick"));
    real.have[30] = 0;
    auto nodata = diagnosticLines(sim, real, 30, 0, 0);
    CHECK(anyLineHas(nodata, "tick 30: silent")); CHECK(anyLineHas(nodata, "real: no data"));
    CHECK_EQ(compareDiagnostics(sim, real).rot.compared, 39);
    // the two sides are not the same length: only the ticks both have are compared
    std::vector<Sample> shortSim(sim.begin(), sim.begin() + 25);
    CHECK_EQ(compareDiagnostics(shortSim, real).rot.compared, 25);
    // upTo: only the ticks 0..upTo take part
    CHECK_EQ(compareDiagnostics(sim, real, 19).rot.first, -1); CHECK_EQ(compareDiagnostics(sim, real, 19).rot.compared, 20);
    CHECK_EQ(compareDiagnostics(sim, real, 20).rot.first, 20); CHECK_EQ(compareDiagnostics(sim, real, -1).rot.compared, 0);
    // the sentence of a table row (nothing when the game gave no values)
    CHECK(diagCompareText(compareDiagnostics(sim, real)) == "rotation first differs at tick 20 (silent 10.000, real 55.000); hit box first differs at tick 22 (silent 30.00 x 30.00, real 26.00 x 26.00); "
                                                           "vehicle first differs at tick 25 (silent ship, real wave^)");
    CHECK(diagCompareText(compareDiagnostics(ramp(10), seriesOf(ramp(10)))).empty());
}

TEST(trace_report_and_csv_carry_the_diagnostic_values) {
    GdfwrFile f = fileFromActions({{50, 0, 1}, {80, 0, 0}, {200, 0, 1}, {230, 0, 0}}, 400);
    auto ev = finalRunEvents(f.macro);
    auto sim = jumpRun(400, {50, 200}, 0);
    auto real = jumpRun(400, {50, 200}, 3);
    for (int t = 0; t < 400; t++) {
        Sample& a = sim[size_t(t)]; Sample& b = real[size_t(t)];
        a.rot1 = b.rot1 = 10.f; a.rw1 = b.rw1 = 30.f; a.rh1 = b.rh1 = 30.f; a.mode1 = b.mode1 = 1;
        if (t >= 60) b.rot1 = 12.5f;                                           // the real sprite is rotated differently from tick 60 on
        if (t >= 70) b.mode1 = 4;                                              // and is a wave from tick 70 on
    }
    RealTrace tr;
    tr.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) {
        int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, TraceFlag::LastTick, real[size_t(t)]);
        tr.endCall(idx, double(t) + 1.0);
        if (t % 4 == 3) tr.noteFrame(1.f / 60.f);
    }
    tr.finish(TraceEnd::Completed);
    TraceInput in;
    in.real = &tr; in.macro = &f.macro; in.modVersion = "0.4.11";
    in.file.levelName = "Test Level"; in.file.levelId = 4242; in.file.inputs = 4; in.file.tps = 240;
    in.sim.samples = sim; in.sim.endTick = 399; in.sim.stepMode = "Update";
    auto R = buildTraceReport(in);
    CHECK(R.compared); CHECK(R.cmp.ok);
    // the values are for the result screen and the log; the pop-up stays what it was
    CHECK(textHas(R.result, "Values that are NOT compared")); CHECK(textHas(R.log, "Values that are NOT compared")); CHECK(!textHas(R.popup, "Values that are NOT compared"));
    CHECK(anyLineHas(R.log, "rotation: FIRST DIFFERENCE at tick 60: silent 10.000, real 12.500; 340 of 400 compared ticks differ"));
    CHECK(anyLineHas(R.log, "hit box: equal")); CHECK(anyLineHas(R.log, "vehicle: FIRST DIFFERENCE at tick 70: silent ship, real wave; 330 of 400 compared ticks differ"));
    CHECK(anyLineHas(R.log, "around tick " + std::to_string(R.cmp.firstOver) + " (rotation, hit box, vehicle):"));
    bool inDiag = false; int diagLines = 0;                                    // the long sentence of the block is wrapped at 120 like the other long sentences
    for (const auto& l : R.result) {
        if (l.find("Values that are NOT compared") != std::string::npos) inDiag = true;
        else if (inDiag && (l.empty() || l[0] != ' ')) inDiag = false;
        if (inDiag) { diagLines++; CHECK(l.size() <= 120); }
    }
    CHECK(diagLines >= 8);                                                     // the sentence (2 lines), the three values, the title of the table and its rows
    // csv: the compared columns come first and are the ones of 0.4.10; the diagnostic values are appended at the end of every row
    auto split = [](std::string const& row) { std::vector<std::string> c; std::string cur; for (char ch : row) { if (ch == ',') { c.push_back(cur); cur.clear(); } else cur += ch; } c.push_back(cur); return c; };
    auto lines = [](std::string const& text) { std::vector<std::string> v; size_t p = 0; while (p < text.size()) { size_t e = text.find('\n', p); if (e == std::string::npos) e = text.size(); v.push_back(text.substr(p, e - p)); p = e + 1; } return v; };
    auto callRows = lines(R.callsCsv);
    CHECK_EQ(callRows.size(), tr.calls.size() + 1);
    CHECK(callRows[0] == "call,tick,clock,clock_after,dt,time_warp,frame,flags,fed_first,fed_count,x1,y1,yvel1,x2,y2,yvel2,rot1,box_w1,box_h1,vehicle1");
    auto c0 = split(callRows[0]);
    for (size_t i = 1; i < callRows.size(); i++) CHECK_EQ(split(callRows[i]).size(), c0.size());
    auto r61 = split(callRows[61]);                                            // call 60 is at tick 60
    CHECK(r61[1] == "60"); CHECK(r61[16] == "12.5000"); CHECK(r61[17] == "30.0000"); CHECK(r61[18] == "30.0000"); CHECK(r61[19] == "1");
    CHECK(split(callRows[71])[19] == "4");
    auto cmpRows = lines(R.compareCsv);
    CHECK(cmpRows[0].rfind("tick,silent_x1,", 0) == 0);
    const std::string tail = ",silent_rot1,real_rot1,silent_box_w1,real_box_w1,silent_box_h1,real_box_h1,silent_vehicle1,real_vehicle1";
    CHECK(cmpRows[0].size() > tail.size() && cmpRows[0].compare(cmpRows[0].size() - tail.size(), tail.size(), tail) == 0);
    auto h = split(cmpRows[0]);
    for (size_t i = 1; i < cmpRows.size(); i++) CHECK_EQ(split(cmpRows[i]).size(), h.size());
    auto t60 = split(cmpRows[61]);
    const size_t base = h.size() - 8;
    CHECK(t60[0] == "60"); CHECK(t60[base + 0] == "10.0000"); CHECK(t60[base + 1] == "12.5000"); CHECK(t60[base + 2] == "30.0000"); CHECK(t60[base + 3] == "30.0000");
    CHECK(t60[base + 6] == "1"); CHECK(t60[base + 7] == "1");
    CHECK(split(cmpRows[71])[base + 7] == "4");
    // a tick only one side has: the other side's cells stay blank (the row keeps every column)
    auto sim2 = sim; sim2.resize(300);
    in.sim.samples = sim2; in.sim.endTick = 299;
    auto R2 = buildTraceReport(in);
    auto rows2 = lines(R2.compareCsv);
    auto h2 = split(rows2[0]);
    auto last = split(rows2.back());
    CHECK_EQ(last.size(), h2.size()); CHECK(last[0] == "399"); CHECK(last[h2.size() - 8].empty()); CHECK(!last[h2.size() - 7].empty()); CHECK(last[h2.size() - 2].empty()); CHECK(last[h2.size() - 1] == "4");
    // the game gave no values (all 0 on both sides, as with a game that does not offer them): no lines, only zeros in the csv
    for (auto& s : sim) { s.rot1 = 0.f; s.rw1 = 0.f; s.rh1 = 0.f; s.mode1 = 0; }
    RealTrace tr3;
    tr3.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) {
        Sample s = real[size_t(t)]; s.rot1 = 0.f; s.rw1 = 0.f; s.rh1 = 0.f; s.mode1 = 0;
        int idx = tr3.beginCall(t, double(t), 1.f / 240.f, 1.f, TraceFlag::LastTick, s);
        tr3.endCall(idx, double(t) + 1.0);
        if (t % 4 == 3) tr3.noteFrame(1.f / 60.f);
    }
    tr3.finish(TraceEnd::Completed);
    in.real = &tr3; in.sim.samples = sim; in.sim.endTick = 399;
    auto R3 = buildTraceReport(in);
    CHECK(R3.compared); CHECK(!textHas(R3.result, "Values that are NOT compared")); CHECK(!textHas(R3.log, "Values that are NOT compared"));
    CHECK(split(lines(R3.callsCsv)[61])[16] == "0.0000");
}


// A simulator that cannot take exactly one 1/240 s step per tick says so (SimResult::invalid): nothing it returned may count.

// A result that was measured with the old rule (v0.3.6 and before: a click only had to survive to the next click) is never CURRENT again.

// ---- v0.3.7: the TPS watch -----------------------------------------------------------------------------------------------------------
// The mod works at 240 TPS and nothing else. The old watch needed "the tick counter went up by one" to compare a step, and a game at a higher TPS
// moves that counter only every 2nd (480 TPS) or 4th (960 TPS) call: it never saw such a game.
static int tpsTripCall(double step, int calls, double warp = 1.0, int confirm = 12) {   // the index of the call that trips the watch, -1 = never
    TpsWatch w; double t = 0;
    for (int i = 0; i < calls; i++) { t += step; if (w.onCall(t, false, warp, confirm)) return i; }
    return -1;
}
static bool oldTpsWatchTrips(double step, int calls) {   // the watch of v0.3.6 and before, as it was
    int lastTick = -1, off = 0; double lastTime = -1, t = 0;
    for (int i = 0; i < calls; i++) {
        t += step;
        int tick = int(std::llround(t * 240.0));
        if (lastTick >= 0 && tick == lastTick + 1) {
            double d = t - lastTime;
            if (tickStepLooksNormal(d, 1.0)) off = 0; else if (++off >= 12) return true;
        } else off = 0;
        lastTick = tick; lastTime = t;
    }
    return false;
}
TEST(tps_watch_sees_a_game_that_is_not_240) {
    CHECK_EQ(tpsTripCall(1.0 / 240, 20000), -1);                       // 240 TPS: never
    CHECK_EQ(tpsTripCall(1.0 / 480, 100), 12);                         // 480 TPS: the 12th comparable step is wrong
    CHECK_EQ(tpsTripCall(1.0 / 960, 100), 12);
    CHECK_EQ(tpsTripCall(1.0 / 120, 100), 12);
    CHECK_EQ(tpsTripCall(1.0 / 241, 100), 12);                         // even a 0.4 % off step (a tolerance of 0.2 %)
    CHECK_EQ(tpsTripCall(1.0 / 240 * 1.001, 20000), -1);               // float noise / 0.1 % is not a change
    CHECK(!oldTpsWatchTrips(1.0 / 480, 5000)); CHECK(!oldTpsWatchTrips(1.0 / 960, 5000));   // the hole: the old watch never saw it
    CHECK(!oldTpsWatchTrips(1.0 / 240, 5000));
}
TEST(tps_watch_is_not_fooled_by_ordinary_things) {
    // time warp: a step of 0.5 / 240 s at time warp 0.5 is normal; at time warp 1 it is not
    CHECK_EQ(tpsTripCall(0.5 / 240, 5000, 0.5), -1);
    CHECK_EQ(tpsTripCall(2.0 / 240, 5000, 2.0), -1);
    CHECK_EQ(tpsTripCall(0.5 / 240, 100, 1.0), 12);
    // one odd step (a lag spike) and 11 odd steps in a row do not trip; 12 do
    for (int odd : {1, 11}) {
        TpsWatch w; double t = 0; bool tripped = false;
        for (int i = 0; i < 400; i++) {
            t += (i >= 100 && i < 100 + odd) ? 1.0 / 480 : 1.0 / 240;
            tripped |= w.onCall(t, false, 1.0, 12);
        }
        CHECK(!tripped);
    }
    { TpsWatch w; double t = 0; bool tripped = false;
      for (int i = 0; i < 400; i++) { t += (i >= 100 && i < 112) ? 1.0 / 480 : 1.0 / 240; tripped |= w.onCall(t, false, 1.0, 12); }
      CHECK(tripped); }
    // click between steps: every step is two calls (a half tick, then the whole one); the difference between two WHOLE calls then contains a half
    // tick and is not comparable: 240 TPS with half ticks never trips, and neither does it count the half-tick steps as wrong
    { TpsWatch w; double t = 0; bool tripped = false;
      for (int i = 0; i < 2000; i++) { t += 1.0 / 480; tripped |= w.onCall(t, (i % 2) == 0, 1.0, 12); }
      CHECK(!tripped); }
    // a pause, a checkpoint, a restart: a gap (or a reset) is not a step. 11 wrong steps, a gap, 11 wrong steps: no trip
    { TpsWatch w; double t = 0; bool tripped = false;
      for (int i = 0; i < 11; i++) { t += 1.0 / 480; tripped |= w.onCall(t, false, 1.0, 12); }
      t += 5.0; tripped |= w.onCall(t, false, 1.0, 12);
      for (int i = 0; i < 11; i++) { t += 1.0 / 480; tripped |= w.onCall(t, false, 1.0, 12); }
      CHECK(!tripped); }
    { TpsWatch w; double t = 0; bool tripped = false;
      for (int i = 0; i < 11; i++) { t += 1.0 / 480; tripped |= w.onCall(t, false, 1.0, 12); }
      w.reset(); t = 0;                                                  // the level was restarted
      for (int i = 0; i < 11; i++) { t += 1.0 / 480; tripped |= w.onCall(t, false, 1.0, 12); }
      CHECK(!tripped); }
    // it trips once, and says how long the step was
    { TpsWatch w; double t = 0; int trips = 0;
      for (int i = 0; i < 200; i++) { t += 1.0 / 480; trips += w.onCall(t, false, 1.0, 12); }
      CHECK_EQ(trips, 1); CHECK(std::fabs(w.lastDelta - 1.0 / 480) < 1e-12);
      w.reset(); t = 0; trips = 0;
      for (int i = 0; i < 200; i++) { t += 1.0 / 960; trips += w.onCall(t, false, 1.0, 12); }
      CHECK_EQ(trips, 1); CHECK(std::fabs(w.lastDelta - 1.0 / 960) < 1e-12); }
}

// The region flags (RANDOM) look as far as the runs of a click really looked: with the exact rule a run that survives goes on to the end of the level
// (past a random trigger that the quick rule never reached), so the click is flagged; with the quick rule it is not.

// ---- ported from the old engine tests: the parts that are about the FILE, not the engine -------------------------------
TEST(analysis_file_roundtrip_and_v1_compat_and_subtick) {
    GdfwrFile f = fileFromActions({{532, 0, 1}, {673, 0, 0}, {783, 0, 1}, {905, 0, 0}}, 1000);
    f.analysis = handBuilt(f);
    auto bytes = serialize(f); auto r = parse(bytes.data(), bytes.size());
    CHECK(r.ok); CHECK(r.file.analysis.has_value()); CHECK(!r.file.analysis->stale);
    const auto& a = *r.file.analysis; const auto& o = *f.analysis;
    CHECK_EQ(a.reach, 40); CHECK(!a.wholeClick); CHECK_EQ(a.clicks.size(), o.clicks.size());
    CHECK(a.clicks[0].in.edgeEarlyLo == o.clicks[0].in.edgeEarlyLo && a.clicks[0].in.edgeLateHi == o.clicks[0].in.edgeLateHi);
    CHECK_EQ(a.clicks[0].in.extended, o.clicks[0].in.extended); CHECK_EQ(a.clicks[0].in.window(), o.clicks[0].in.window());
    // the sub-tick fraction of an event survives a save and changes the macro hash only when it is set
    GdfwrFile s = fileFromActions({{100, 0, 1}, {150, 0, 0}}, 300);
    uint64_t plain = s.macro.macroHash; s.macro.events[0].sub = 0x8000; s.macro.macroHash = computeMacroHash(s.macro);
    CHECK(s.macro.macroHash != plain);
    auto sb = serialize(s); auto sr = parse(sb.data(), sb.size());
    CHECK(sr.ok); CHECK_EQ(sr.file.macro.events[0].sub, uint16_t(0x8000)); CHECK_EQ(sr.file.macro.macroHash, s.macro.macroHash);
    // a file written by v0.1.x (MACR v1, ANAL v1) still loads: whole-click windows, edges derived from the counts
    GdfwrFile g = fileFromActions({{532, 0, 1}, {673, 0, 0}, {783, 0, 1}, {905, 0, 0}}, 1000);
    g.analysis = handBuilt(g);
    auto old = serialize(g, 1, 1); auto lr = parse(old.data(), old.size());
    CHECK(lr.ok); CHECK(lr.file.analysis.has_value()); CHECK(!lr.file.analysis->stale);
    const auto& la = *lr.file.analysis;
    CHECK(la.wholeClick); CHECK_EQ(la.reach, la.cap);
    CHECK_EQ(la.clicks[0].in.early, 5); CHECK_EQ(la.clicks[0].in.late, 8);
    CHECK(la.clicks[0].in.edgeEarlyLo == 5.0 && la.clicks[0].in.edgeEarlyHi == 6.0 && la.clicks[0].in.edgeLateHi == 9.0);
    CHECK_EQ(lr.file.macro.events[0].sub, uint16_t(0));
}
TEST(a_result_of_the_old_engine_is_stale_on_load) {
    GdfwrFile f = fileFromActions({{532, 0, 1}, {673, 0, 0}}, 700);
    f.analysis = handBuilt(f);
    f.analysis->specVersion = "v3-exact-horizon";            // what 0.3.7 wrote
    auto bytes = serialize(f); auto r = parse(bytes.data(), bytes.size());
    CHECK(r.ok && r.file.analysis.has_value() && r.file.analysis->stale);
    CHECK(!analysisSpecIsCurrent("v3-exact-horizon") && !analysisSpecIsCurrent("v3-next-click") && analysisSpecIsCurrent(kAnalysisSpec));
}
TEST(clicks_listing_and_synthetic_last_release) {
    auto acts = makeActions(finalRunEvents(fileFromActions({{100, 0, 1}, {200, 0, 0}, {300, 0, 1}, {301, 0, 0}, {50, 1, 1}, {60, 1, 0}}, 400).macro));
    auto cl = listClicks(acts);
    CHECK_EQ(cl.size(), size_t(3));
    CHECK(cl[0].player == 0 && cl[0].index == 0 && cl[0].press == 100 && cl[0].release == 200);
    CHECK(cl[1].player == 0 && cl[1].index == 1 && cl[1].press == 300 && cl[1].release == 301);
    CHECK(cl[2].player == 1 && cl[2].press == 50 && cl[2].release == 60);
    GdfwrFile g = fileFromActions({{100, 0, 1}, {200, 0, 0}, {300, 0, 1}, {301, 0, 0}}, 400);
    g.macro.events[3].flags |= EventFlag::Synthetic;           // a synthetic LAST release means "the run ends while holding"
    auto cg = listClicks(makeActions(finalRunEvents(g.macro)));
    CHECK_EQ(cg[1].release, -1);
}

int main() {
    for (auto& [name, fn] : tests()) {
        int before = g_fail;
        fn();
        std::printf("[%s] %s\n", g_fail == before ? " ok " : "FAIL", name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}

// ---- v0.4.3: a real playback that ends in a death says what killed the player, and the report says what the silent replay did there --------------------------------

TEST(real_trace_keeps_the_first_killer_and_only_while_it_records) {
    RealTrace tr;
    tr.noteKill(10, "not recording");
    CHECK(tr.killer.empty() && tr.killTick == -1);
    tr.begin(1, 2, "L", 0);
    tr.noteKill(177, "Killed by: object id 8 at (400, 105); player at (395, 130).");
    tr.noteKill(178, "a later call of the same tick");
    CHECK_EQ(tr.killTick, 177); CHECK(tr.killer == "Killed by: object id 8 at (400, 105); player at (395, 130).");
    tr.begin(1, 2, "L", 0);                                                  // a new playback starts clean
    CHECK(tr.killer.empty() && tr.killTick == -1);
}

TEST(trace_report_names_the_death_of_the_real_playback_when_the_silent_replay_goes_on) {
    GdfwrFile f = fileFromActions({{100, 0, 1}, {140, 0, 0}, {300, 0, 1}, {360, 0, 0}}, 700);
    auto ev = finalRunEvents(f.macro);
    auto base = tsmRun(700);
    RealTrace tr;
    tr.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 178; t++) { int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, 0, base[size_t(t)]); tr.endCall(idx, double(t) + 1.0); if (t % 4 == 3) tr.noteFrame(1.f / 60.f); }
    tr.noteKill(177, "Killed by: object id 8 at (400, 105); player at (395, 130).");
    tr.finish(TraceEnd::Died);                                                 // the real player died during tick 177; the silent replay never does
    TraceInput in;
    in.real = &tr; in.macro = &f.macro; in.modVersion = "0.4.3";
    in.file.levelName = "Test Level"; in.file.levelId = 4242; in.file.inputs = 4; in.file.tps = 240;
    in.sim.samples = base; in.sim.endTick = 699; in.sim.stepMode = "Update";
    auto R = buildTraceReport(in);
    CHECK(R.compared); CHECK_EQ(R.cmp.firstOver, -1);                          // the states are equal at every tick that both have
    CHECK_EQ(R.cmp.simBeyondReal, 700 - 178);
    CHECK(anyLineHas(R.popup, "The REAL playback ended with a death (or a restart of the level) at tick 177: Killed by: object id 8 at (400, 105)"));
    CHECK(textHas(R.popup, "The silent replay went on for 522 more tick(s) after that (it reached the end of the level at tick 699): it did NOT die where the real game did."));
    CHECK(anyLineHas(R.log, "  the real playback died during tick 177: Killed by: object id 8"));
    // the silent replay died too, later: it is said as well
    in.sim.died = true; in.sim.deathTick = 250; in.sim.hasDeathSample = true; in.sim.deathSample = base[251];
    in.sim.samples.resize(251);
    auto R2 = buildTraceReport(in);
    CHECK(textHas(R2.popup, "The silent replay went on for 73 more tick(s) after that (it died during tick 250)"));
    // a real playback that did not end in a death says nothing of the kind
    RealTrace ok = traceOf(base);
    ok.finish(TraceEnd::Completed);
    in.real = &ok; in.sim.died = false; in.sim.samples = base;
    auto R3 = buildTraceReport(in);
    CHECK(!textHas(R3.popup, "The REAL playback ended with a death"));
}

// ---- v0.4.4: the probe's decisions and its report (plain numbers; the game side is in tests/fw_adapter_test.cpp) ---------------------------------------------------------

static ProbeOracle oracleDied(int tick, bool withObject = true) {
    ProbeOracle o; o.available = true; o.died = true; o.deathTick = tick;
    if (withObject) { o.hasKiller = true; o.killerId = 8; o.killerX = 203.f; o.killerY = 111.f; o.killerText = "Killed by: object id 8 at (203, 111); player at (202, 132)."; }
    return o;
}
static ProbeRunResult runDied(int tick, int id = 8, float x = 203.f, float y = 111.f, bool withObject = true) {
    ProbeRunResult r; r.ran = true; r.died = true; r.deathTick = tick; r.loopTick = tick; r.ticks = tick + 1;
    if (withObject) { r.hasKiller = true; r.killerId = id; r.killerX = x; r.killerY = y; r.killerText = "Killed by: object id 8 at (203, 111); player at (202, 132)."; }
    return r;
}
static ProbeRunResult runCompleted(int ticks) { ProbeRunResult r; r.ran = true; r.ticks = ticks; r.reachedEnd = true; return r; }
static ProbeVariantRow row(int id, char const* name, bool adoptable, ProbeRunResult macro) { ProbeVariantRow v; v.id = id; v.name = name; v.adoptable = adoptable; v.macro = macro; v.noClick = runDied(176); return v; }

TEST(probe_matches_the_real_death_only_on_the_same_tick_and_the_same_object) {
    ProbeOracle real = oracleDied(177);
    CHECK(probeMatchesReal(runDied(177, 8, 203.4f, 110.2f), real));              // within 1.5 units of the same object
    CHECK(!probeMatchesReal(runDied(178), real));                                  // one tick later is another death
    CHECK(!probeMatchesReal(runDied(176), real));
    CHECK(!probeMatchesReal(runDied(177, 9), real));                               // another object
    CHECK(!probeMatchesReal(runDied(177, 8, 205.f, 111.f), real));                 // the same id, another place (another spike)
    CHECK(!probeMatchesReal(runDied(177, 8, 203.f, 113.f), real));
    CHECK(probeMatchesReal(runDied(177, 0, 0.f, 0.f, false), real));              // the silent run names no object: the tick decides
    CHECK(probeMatchesReal(runDied(177), oracleDied(177, false)));                 // the real game named none either
    CHECK(!probeMatchesReal(runCompleted(590), real));                             // did not die
    ProbeRunResult notRun; notRun.ran = false; notRun.whyNot = "x";
    CHECK(!probeMatchesReal(notRun, real));
    ProbeOracle none;                                                              // nothing known about the real game
    CHECK(!probeMatchesReal(runDied(177), none));
    none.available = true;                                                         // a real playback that did not die is not an oracle for a death
    CHECK(!probeMatchesReal(runDied(177), none));
}

TEST(probe_adopts_only_what_reproduces_a_real_death_and_only_the_first) {
    ProbeOracle real = oracleDied(177);
    std::vector<ProbeVariantRow> rows;
    rows.push_back(row(0, "as set", false, runCompleted(590)));
    rows.push_back(row(1, "a", true, runDied(176)));                              // dies, but one tick early: no
    rows.push_back(row(2, "b", true, runCompleted(590)));
    rows.push_back(row(3, "measurement only", false, runDied(177)));              // matches, but it cannot be adopted
    rows.push_back(row(4, "c", true, runDied(177)));                              // the first that matches and can be adopted
    rows.push_back(row(5, "d", true, runDied(177)));
    CHECK_EQ(chooseAdoptedVariant(rows, real), 4);
    // the set-up Analyze uses already reproduces the real death: nothing to change, whatever the others do
    rows[0].macro = runDied(177);
    CHECK_EQ(chooseAdoptedVariant(rows, real), 0);
    rows[0].macro = runCompleted(590);
    // no oracle, or a real playback that did not die: nothing is ever adopted
    ProbeOracle none; CHECK_EQ(chooseAdoptedVariant(rows, none), 0);
    none.available = true; CHECK_EQ(chooseAdoptedVariant(rows, none), 0);
    CHECK_EQ(chooseAdoptedVariant({}, real), 0);
    // a row with a wrong id is ignored
    std::vector<ProbeVariantRow> odd; odd.push_back(row(0, "as set", false, runCompleted(10))); odd.push_back(row(-1, "x", true, runDied(177)));
    CHECK_EQ(chooseAdoptedVariant(odd, real), 0);
}

TEST(probe_run_text) {
    CHECK(probeRunText(runCompleted(590)) == "no death in 590 ticks (the level ended)");
    ProbeRunResult a = runDied(192); a.loopTick = 191;
    CHECK(probeRunText(a) == "died at tick 192 (step 191 of the loop) (Killed by: object id 8 at (203, 111); player at (202, 132).)");
    ProbeRunResult n; n.ran = false;
    CHECK(probeRunText(n) == "not run: no reason given");
    n.whyNot = "time budget"; CHECK(probeRunText(n) == "not run: time budget");
    ProbeRunResult c = runCompleted(100); c.ignoredAnticheat = 2;
    CHECK(probeRunText(c).find("[2 call(s) of the anti-cheat spike ignored]") != std::string::npos);
}

TEST(probe_report_and_summary_say_what_happened) {
    ProbeReportInput in;
    in.modVersion = "0.4.4"; in.gameVersion = "2.2091"; in.levelName = "120 fps jump"; in.levelId = 74738412;
    in.macroText = "press 164, release 186, press 392, release 413"; in.setup = "Update stepping; Practice Mode off";
    in.firstInputTick = 164; in.windowFrom = 160; in.windowTo = 209; in.horizon = 217;
    in.real = oracleDied(177);
    in.rows.push_back(row(0, "as set (what Analyze uses)", false, runCompleted(543)));
    in.rows.push_back(row(5, "the game's sections rebuilt after every restart", true, runDied(177)));
    in.rows.push_back(row(12, "inputs applied by the game's own loop", false, runCompleted(543)));
    in.rows.back().noClick = runCompleted(300);
    in.realDump = "T160 REAL ...\n"; in.silentDump = "T160 SILENT ...\n";
    in.notes.push_back("a note");
    // adopted
    in.adoptedId = 5;
    std::string t = renderProbeReport(in);
    auto has = [&](char const* x) { return t.find(x) != std::string::npos; };
    CHECK(has("GDFWR probe report") && has("mod 0.4.4, game 2.2091, level \"120 fps jump\" (id 74738412)"));
    CHECK(has("press 164, release 186, press 392, release 413") && has("First input at tick 164.") && has("Silent set-up used by Analyze: Update stepping; Practice Mode off"));
    CHECK(has("The last Replay of this macro DIED at tick 177.") && has("Killed by: object id 8 at (203, 111); player at (202, 132)."));
    CHECK(has("[0] as set (what Analyze uses)") && has("macro:    no death in 543 ticks (the level ended)") && has("-> does not reproduce the real death"));
    CHECK(has("[5] the game's sections rebuilt after every restart") && has("-> REPRODUCES the real death"));
    CHECK(has("[12] inputs applied by the game's own loop  (measurement only)"));
    CHECK(has("ADOPTED: set-up [5]") && has("a note"));
    CHECK(has("== Per-tick dump, ticks 160 to 209 ==") && has("---- REAL playback ----\nT160 REAL") && has("---- SILENT replay (the set-up Analyze uses) ----\nT160 SILENT"));
    auto L = probeSummaryLines(in, "Level_probe.txt");
    CHECK(!L.empty() && L[0].rfind("The REAL game: your last Replay of this macro died at tick 177. Killed by: object id 8", 0) == 0);
    bool dnr = false, adopted = false, file = false;
    for (auto const& l : L) {
        if (l.find("It does NOT reproduce the real death") != std::string::npos) dnr = true;
        if (l.find("reproduces the real death. It is now used") != std::string::npos && l.find("sections rebuilt") != std::string::npos) adopted = true;
        if (l.find("Level_probe.txt") != std::string::npos) file = true;
    }
    CHECK(dnr && adopted && file);
    // nothing adopted although the real game died
    in.adoptedId = 0; in.rows[1].macro = runCompleted(543);
    t = renderProbeReport(in);
    CHECK(has("Nothing adopted: no set-up reproduced the real death."));
    L = probeSummaryLines(in, "");
    bool none = false, anyFile = false;
    for (auto const& l : L) { if (l.find("None of the 2 other set-ups that were tried reproduces the real death. Nothing was changed.") != std::string::npos) none = true; if (l.find("probe") != std::string::npos && l.find("file") != std::string::npos) anyFile = true; }
    CHECK(none && !anyFile);
    // the real playback did not die: no claim about a death
    in.real = ProbeOracle{}; in.real.available = true; in.real.note = "the last Replay of this macro did not end in a death";
    L = probeSummaryLines(in, "");
    CHECK(!L.empty() && L[0] == "The real game: the last Replay of this macro did not end in a death.");
    for (auto const& l : L) CHECK(l.find("reproduce") == std::string::npos);
    // nothing recorded at all
    in.real = ProbeOracle{}; in.realDump.clear(); in.silentDump.clear();
    t = renderProbeReport(in);
    CHECK(has("(nothing was recorded: play this macro with Replay, with this build, and press Analyze again)") && has("(nothing was recorded)"));
    L = probeSummaryLines(in, "");
    CHECK(!L.empty() && L[0] == "The real game: no Replay of this macro was recorded.");
}

TEST(real_trace_keeps_the_killer_object_as_numbers_before_the_text_closes_the_door) {
    RealTrace tr;
    tr.noteKillObject(true, 8, 203.f, 111.f);                                       // not recording: nothing
    CHECK(!tr.killHasObject && tr.killId == 0);
    tr.begin(1, 2, "L", 0);
    tr.noteKillObject(true, 8, 203.f, 111.f);
    tr.noteKill(177, "Killed by: object id 8");
    tr.noteKillObject(true, 9, 1.f, 2.f);                                           // after the text: the first death stays
    CHECK(tr.killHasObject && tr.killId == 8 && tr.killX == 203.f && tr.killY == 111.f && tr.killTick == 177);
    tr.begin(1, 2, "L", 0);                                                         // a new playback starts clean
    CHECK(!tr.killHasObject && tr.killId == 0 && tr.killX == 0.f);
    tr.noteKillObject(false, 0, 0.f, 0.f);                                          // destroyPlayer was called without an object
    tr.noteKill(5, "no object");
    CHECK(!tr.killHasObject && tr.killTick == 5);
}

// ---- v0.4.10: the macro in every set-up against a real playback that FINISHED the level (the game side is in tests/fw_adapter_test.cpp) -------------------------------------------------
static ProbeTraceRow traceRowOf(int id, char const* name, bool adoptable, bool ran = true) { ProbeTraceRow r; r.id = id; r.name = name; r.adoptable = adoptable; r.ran = ran; if (!ran) r.whyNot = "not run"; return r; }
// the silent run of the "Wave challenge 11" kind: equal until `from`, then the vertical speed is off (the portal came earlier) and the player drifts
static std::vector<Sample> offFrom(std::vector<Sample> v, int from) {
    for (int t = from; t < int(v.size()); t++) { v[size_t(t)].vy1 -= 3.5f; v[size_t(t)].y1 -= 1.25f * float(t - from + 1) * 0.01f + 1.f; }
    return v;
}

TEST(probe_trace_fill_finds_the_first_difference_and_says_what_differs) {
    auto real = tsmRun(300);
    auto series = tickSeries(traceOf(real));
    ProbeTraceRow same = traceRowOf(1, "same", true);
    probeTraceFill(same, real, series, 200);
    CHECK_EQ(same.ticks, 300);
    CHECK_EQ(same.compared, 201);                                            // ticks 0 to 200 take part, and only those
    CHECK_EQ(same.firstOver, -1); CHECK_EQ(same.overCount, 0); CHECK(same.diff.empty());
    CHECK(probeTraceEqual(same, 200));
    CHECK(!probeTraceEqual(same, 300));                                      // the run has no tick 300: it did not reach that horizon
    ProbeTraceRow off = traceRowOf(2, "off", true);
    probeTraceFill(off, offFrom(real, 120), series, 200);
    CHECK_EQ(off.firstOver, 120);
    CHECK_EQ(off.overCount, 81);                                             // ticks 120 to 200
    CHECK(off.diff.find("yVel ") != std::string::npos && off.diff.find("(real ") != std::string::npos && off.diff.find("x ") == std::string::npos);   // x is equal: not listed
    CHECK(!probeTraceEqual(off, 200));
    // the horizon decides which ticks take part: judged only up to tick 100 the same run is equal
    ProbeTraceRow off100 = traceRowOf(2, "off", true);
    probeTraceFill(off100, offFrom(real, 120), series, 100);
    CHECK(off100.firstOver == -1 && off100.compared == 101 && probeTraceEqual(off100, 100));
    // a difference AFTER the horizon is not seen (the gate looks at the whole macro, the probe only up to its horizon)
    ProbeTraceRow late = traceRowOf(3, "late", true);
    probeTraceFill(late, offFrom(real, 250), series, 200);
    CHECK_EQ(late.firstOver, -1); CHECK(probeTraceEqual(late, 200));
    // a run that died, did not run, or stopped before the horizon is never "equal"
    ProbeTraceRow died = traceRowOf(4, "died", true); died.died = true; died.deathTick = 150;
    probeTraceFill(died, std::vector<Sample>(real.begin(), real.begin() + 151), series, 200);
    CHECK_EQ(died.firstOver, -1); CHECK(!probeTraceEqual(died, 200));
    ProbeTraceRow short1 = traceRowOf(5, "short", true);
    probeTraceFill(short1, std::vector<Sample>(real.begin(), real.begin() + 150), series, 200);
    CHECK(short1.compared == 150 && short1.firstOver == -1 && !probeTraceEqual(short1, 200));
    ProbeTraceRow none = traceRowOf(6, "none", true, false);
    CHECK(!probeTraceEqual(none, 200));
    // nothing to compare with: no tick compared, never equal
    ProbeTraceRow empty = traceRowOf(7, "empty", true);
    probeTraceFill(empty, {}, series, 200);
    CHECK(empty.compared == 0 && !probeTraceEqual(empty, 200));
}

TEST(probe_adopts_by_trace_only_an_adoptable_set_up_that_equals_the_real_playback_when_the_first_does_not) {
    auto real = tsmRun(300);
    auto series = tickSeries(traceOf(real));
    ProbeTraceInfo T;
    T.done = true; T.horizon = 200; T.realLast = 299; T.realTicks = 300; T.rowZeroCap = 299; T.baseFirstOver = 120;
    for (int id = 0; id < kProbeTraceVariantCount; id++) T.rows.push_back(traceRowOf(id, "v", id >= 1 && id <= 11, false));
    auto fill = [&](int id, std::vector<Sample> const& run) { T.rows[size_t(id)].ran = true; probeTraceFill(T.rows[size_t(id)], run, series, id == 0 ? 299 : 200); };
    fill(0, offFrom(real, 120));
    fill(1, offFrom(real, 150));                                              // differs later: no
    fill(3, real);
    T.rows[3].died = true; T.rows[3].deathTick = 100;                         // equal as far as it got, but it died: no
    fill(4, real);                                                            // the first one that equals: 4
    fill(6, real);
    fill(12, real);                                                           // equal, but a measurement only
    fill(14, real);
    CHECK_EQ(chooseAdoptedByTrace(T), 4);
    // measurements are never adopted, however equal they are
    T.rows[4] = traceRowOf(4, "v", true, false); T.rows[6] = traceRowOf(6, "v", true, false);
    CHECK_EQ(chooseAdoptedByTrace(T), 0);
    // the set-up Analyze used has no difference: nothing to change
    fill(4, real); T.baseFirstOver = -1;
    CHECK_EQ(chooseAdoptedByTrace(T), 0);
    T.baseFirstOver = 120; T.done = false;
    CHECK_EQ(chooseAdoptedByTrace(T), 0);                                     // nothing was compared
    T.done = true; T.rows.clear();
    CHECK_EQ(chooseAdoptedByTrace(T), 0);
}

TEST(probe_trace_texts) {
    ProbeTraceRow r = traceRowOf(2, "x", true);
    r.ticks = 782; r.compared = 782; r.firstOver = 673; r.overCount = 109; r.diff = "yVel -3.5940 (real -7.1880)"; r.died = true; r.deathTick = 781; r.killerText = "Killed by: object id 103";
    CHECK(probeTraceRowText(r, 793) == "first difference at tick 673: yVel -3.5940 (real -7.1880); 109 of 782 compared ticks differ. The silent run DIED at tick 781 (Killed by: object id 103)");
    ProbeTraceRow ok = traceRowOf(14, "y", false);
    ok.ticks = 794; ok.compared = 794; ok.firstOver = -1;
    CHECK(probeTraceRowText(ok, 793) == "no difference at any of the 794 compared ticks  -> EQUAL to the real playback at every tick up to 793");
    ok.ended = true;
    CHECK(probeTraceRowText(ok, 793).find("The level ended in the silent run (794 ticks)") != std::string::npos);
    ok.stopNote = "The run stopped at tick 9: the frame took 1 of its 4 steps.";
    CHECK(probeTraceRowText(ok, 793).find("The run stopped at tick 9") != std::string::npos);
    ProbeTraceRow nr = traceRowOf(3, "z", true, false); nr.whyNot = "time budget of the probe used up";
    CHECK(probeTraceRowText(nr, 793) == "not run: time budget of the probe used up");
    nr.whyNot.clear();
    CHECK(probeTraceRowText(nr, 793) == "not run: no reason given");
    ProbeTraceRow zero = traceRowOf(4, "w", true);
    CHECK(probeTraceRowText(zero, 10).find("no tick could be compared") == 0);
    // the display frames of the real playback in words
    std::vector<uint8_t> shape(1, 3); shape.insert(shape.end(), 488, 4);
    CHECK(probeShapeText(shape) == "4 ticks per frame (488 frames); other frames: 1 x 3 ticks");
    CHECK(probeShapeText(std::vector<uint8_t>(10, 4)) == "4 ticks per frame (10 frames)");
    CHECK(probeShapeText({}).find("one update() call per tick") == 0);
}

TEST(probe_report_and_summary_with_the_trace_comparison) {
    auto real = tsmRun(300);
    auto series = tickSeries(traceOf(real));
    ProbeReportInput in;
    in.modVersion = "0.4.10"; in.gameVersion = "2.2091"; in.levelName = "Wave challenge 11"; in.levelId = 153964055;
    in.macroText = "press 348, release 360"; in.setup = "Update stepping"; in.firstInputTick = 348; in.windowFrom = 344; in.windowTo = 393; in.horizon = 448;
    in.real.available = true; in.real.note = "the last Replay of this macro did not end in a death";
    in.rows.push_back(row(0, "as set (what Analyze uses)", false, runCompleted(543)));
    auto& T = in.trace;
    T.done = true; T.realTicks = 300; T.realLast = 299; T.rowZeroCap = 299; T.horizon = 200; T.baseFirstOver = 120; T.shapeText = "4 ticks per frame (75 frames)";
    for (int id = 0; id < kProbeTraceVariantCount; id++) T.rows.push_back(traceRowOf(id, id == 6 ? "the active-object list rebuilt in every step" : "set-up", id >= 1 && id <= 11, false));
    T.rows[0].ran = true; probeTraceFill(T.rows[0], offFrom(real, 120), series, 299);
    T.rows[6].ran = true; probeTraceFill(T.rows[6], real, series, 200);
    T.rows[14].ran = true; probeTraceFill(T.rows[14], offFrom(real, 160), series, 200);
    in.adoptedId = chooseAdoptedByTrace(T); in.adoptedByTrace = in.adoptedId > 0;
    CHECK_EQ(in.adoptedId, 6);
    std::string t = renderProbeReport(in);
    auto has = [&](std::string const& x) { return t.find(x) != std::string::npos; };
    CHECK(has("== The silent replay against the real playback, tick by tick =="));
    CHECK(has("FINISHED the level: 300 ticks with data, the last is tick 299. Its display frames: 4 ticks per frame (75 frames)."));
    CHECK(has("[0] was run up to tick 299, the others up to tick 200"));
    CHECK(has("[0] set-up\n    first difference at tick 120: y "));
    CHECK(has("[6] the active-object list rebuilt in every step\n    no difference at any of the 201 compared ticks  -> EQUAL to the real playback at every tick up to 200"));
    CHECK(has("[14] set-up  (measurement only)\n    first difference at tick 160"));
    CHECK(has("[3] set-up\n    not run: not run"));
    CHECK(has("ADOPTED: set-up [6] \"the active-object list rebuilt in every step\" equals the real playback at every tick up to 200 and the set-up Analyze used does not."));
    CHECK(!has("reproduces the real death and the set-up Analyze used does not"));
    auto L = probeSummaryLines(in, "");
    bool first = false, eq = false, adopted = false;
    for (auto const& l : L) {
        if (l.find("(it finished the level): the silent replay of the first try (one update() call per tick) first differs at tick 120 (y ") != std::string::npos) first = true;
        if (l.find("Equal to the real playback at every tick up to 200: [6] the active-object list rebuilt in every step.") != std::string::npos) eq = true;
        if (l.find("equals the real playback at every tick up to 200, the set-up Analyze used does not. It is now used") != std::string::npos) adopted = true;
        CHECK(l.find("reproduces the real death") == std::string::npos);
    }
    CHECK(first && eq && adopted);
    // nothing equals it
    in.adoptedId = 0; in.adoptedByTrace = false; T.rows[6] = traceRowOf(6, "x", true, false);
    t = renderProbeReport(in);
    CHECK(has("Nothing adopted: no set-up of the replay with one update() call per tick (1-11) equals the real playback up to the horizon."));
    L = probeSummaryLines(in, "");
    bool none = false;
    for (auto const& l : L) if (l.find("None of the 1 other set-ups that were run equals the real playback at every tick up to 200.") != std::string::npos) none = true;
    CHECK(none);
    // the comparison could not be made: the report and the summary say why, in the same words
    ProbeReportInput in2;
    in2.real.available = true; in2.real.died = true; in2.real.deathTick = 177;
    in2.trace.why = "the last real playback of this macro ended in a death";
    t = renderProbeReport(in2);
    CHECK(has("== The silent replay against the real playback, tick by tick ==") && has("Not made: the last real playback of this macro ended in a death."));
    L = probeSummaryLines(in2, "");
    bool why = false;
    for (auto const& l : L) if (l == "Not compared tick by tick with the real playback: the last real playback of this macro ended in a death.") why = true;
    CHECK(why);
    // no comparison asked for (a normal analysis): the report has no such section
    ProbeReportInput in3;
    t = renderProbeReport(in3);
    CHECK(!has("tick by tick"));
    // the focus dumps are in the report with the ticks they are about, and the report says whether the real recording has the same window
    in.silentFocusDump = "T118 SILENT x\n"; in.silentFocusTick = 120; in.silentFrameDump = "T116 SILENT-F y\n"; in.silentFrameTick = 160;
    in.realFocusFrom = 115; in.realFocusTo = 126;
    t = renderProbeReport(in);
    CHECK(has("---- SILENT replay, one update() call per tick, around tick 120 (the first difference from the real playback) ----\nT118 SILENT x"));
    CHECK(has("---- SILENT replay, display frames of the real playback: the state at the START of each frame, around tick 160 (the first difference of that run) ----\nT116 SILENT-F y"));
    CHECK(has("The real recording has a second window, ticks 115 to 126"));
    in.realFocusTo = -1;
    t = renderProbeReport(in);
    CHECK(has("The real playback was NOT recorded around those ticks.") && has("\"Probe: also record around tick\""));
}

// ---- v0.4.11: the mods of the game in the report, and what to do next --------------------------------------------------------------------------------------
TEST(probe_report_has_the_mods_section_and_names_the_next_step) {
    // the next step: only when the real recording does not hold the tick of the first difference
    CHECK(probeNextStepLine(-1, 0, -1).empty());                               // no such tick
    CHECK(probeNextStepLine(669, 664, 675).empty());                           // inside the focus window of the real recording ...
    CHECK(probeNextStepLine(664, 664, 675).empty()); CHECK(probeNextStepLine(675, 664, 675).empty());   // ... both ends included
    const std::string n1 = probeNextStepLine(669, 0, -1);                      // no focus window at all
    CHECK(n1.rfind("To see what the REAL game does at tick 669: press Replay once", 0) == 0); CHECK(n1.find("then press Analyze again and send the new files.") != std::string::npos);
    CHECK(!probeNextStepLine(676, 664, 675).empty()); CHECK(!probeNextStepLine(663, 664, 675).empty()); CHECK(!probeNextStepLine(100, 664, 675).empty());
    CHECK(!probeNextStepLine(0, 0, -1).empty());                               // tick 0 is a tick; "no window" is realTo < realFrom
    CHECK(probeNextStepLine(5, 0, 12).empty());                                // a window that starts at tick 0 holds tick 5
    // in the summary, just before the file name: with the comparison made and a first difference
    ProbeReportInput in;
    in.real.available = true; in.real.note = "the last Replay of this macro did not end in a death";
    in.trace.done = true; in.trace.baseFirstOver = 669; in.trace.rows.push_back(traceRowOf(0, "as set (what Analyze uses)", false, false));
    in.realFocusFrom = 0; in.realFocusTo = -1;
    auto L = probeSummaryLines(in, "x_probe.txt");
    int next = 0;
    for (auto const& l : L) if (l.rfind("To see what the REAL game does at tick 669: press Replay once", 0) == 0) next++;
    CHECK_EQ(next, 1); CHECK(L.size() >= 2); CHECK(L.back().find("x_probe.txt") != std::string::npos); CHECK(L[L.size() - 2].rfind("To see what the REAL game does", 0) == 0);
    in.realFocusFrom = 664; in.realFocusTo = 675;                              // the recording holds tick 669: nothing to ask for
    for (auto const& l : probeSummaryLines(in, "x_probe.txt")) CHECK(l.find("To see what the REAL game does") == std::string::npos);
    in.realFocusFrom = 0; in.realFocusTo = -1; in.trace.baseFirstOver = -1;    // the set-up Analyze used has no difference: nothing to look at
    for (auto const& l : probeSummaryLines(in, "x_probe.txt")) CHECK(l.find("To see what the REAL game does") == std::string::npos);
    in.trace.baseFirstOver = 669; in.trace.done = false; in.trace.why = "no real playback of this macro";   // no comparison was made
    for (auto const& l : probeSummaryLines(in, "x_probe.txt")) CHECK(l.find("To see what the REAL game does") == std::string::npos);
    // the mods section: after what the real game did, before the set-ups; trailing line breaks do not add blank lines; none when nothing was read
    ProbeReportInput m;
    m.modsText = "clirfan.gdfwr 0.4.11 (enabled)\nsomeone.mod 1.0.0 (enabled)\n  hook: PlayerObject::collidedWithObject\n\n";
    const std::string t = renderProbeReport(m);
    CHECK(t.find("== Mods in this game ==\nclirfan.gdfwr 0.4.11 (enabled)\n") != std::string::npos);
    CHECK(t.find("  hook: PlayerObject::collidedWithObject\n\n== The silent replay in different set-ups") != std::string::npos);
    CHECK(t.find("== What the real game did ==") < t.find("== Mods in this game ==")); CHECK(t.find("== Mods in this game ==") < t.find("== The silent replay in different set-ups"));
    ProbeReportInput none;
    CHECK(renderProbeReport(none).find("== Mods in this game ==") == std::string::npos);
}

TEST(probe_trace_rows_show_the_values_that_are_not_compared) {
    auto real = tsmRun(300);
    for (auto& r : real) { r.rot1 = 10.f; r.rw1 = 30.f; r.rh1 = 30.f; r.mode1 = 1; }
    auto series = tickSeries(traceOf(real));
    auto sim = real;                                                           // equal in every value; then the rotation of the silent run is off from tick 120 on
    for (int t = 120; t < 300; t++) sim[size_t(t)].rot1 = 4.f;
    ProbeTraceRow row = traceRowOf(0, "as set (what Analyze uses)", false, true);
    probeTraceFill(row, sim, series, 200);
    CHECK_EQ(row.firstOver, -1);                                               // x, y and yVel are equal: what the gate looks at shows nothing
    CHECK(row.diagText == "rotation first differs at tick 120 (silent 4.000, real 10.000); hit box equal; vehicle equal");
    std::string t = probeTraceRowText(row, 200);
    CHECK(t.find("no difference at any of the 201 compared ticks  -> EQUAL to the real playback at every tick up to 200") != std::string::npos);
    CHECK(t.find("\n    not compared (shown to find a cause): rotation first differs at tick 120") != std::string::npos);
    CHECK(probeTraceEqual(row, 200));                                          // and it decides nothing: the row is still "equal"
    // the horizon limits it: a rotation that differs only after the horizon is not mentioned as a difference
    probeTraceFill(row, sim, series, 100);
    CHECK(row.diagText == "rotation equal; hit box equal; vehicle equal");
    // the game gave no such values: no sentence at all, and the text of the row is the one of 0.4.10
    auto plain = tsmRun(300);
    auto s2 = tickSeries(traceOf(plain));
    ProbeTraceRow r2 = traceRowOf(0, "x", false, true);
    probeTraceFill(r2, plain, s2, 200);
    CHECK(r2.diagText.empty()); CHECK(probeTraceRowText(r2, 200).find("not compared") == std::string::npos);
}

// ---- v0.4.12: the HIDDEN STATE of the game, tick by tick (analysis/Ext.hpp, core/Trace.*) ---------------------------------------------------------------------------------------------------
// Measurement only: Sample::ext is never looked at by sampleDiffers or the gate. These tests check the comparison, the order of the lines, the csv files and the frame bookkeeping.
using ExtVals = std::vector<std::pair<int, float>>;
static std::shared_ptr<const Ext> mkExt(ExtVals const& vals, int chunks = 0, uint16_t chunkBase = 0, std::vector<std::pair<int, uint16_t>> const& chunkSet = {}) {
    auto e = std::make_shared<Ext>();
    for (auto const& kv : vals) e->v[kv.first] = kv.second;
    e->chunkCount = uint16_t(chunks);
    for (int k = 0; k < chunks; k++) e->chunk[k] = uint16_t(chunkBase + k);
    for (auto const& kv : chunkSet) e->chunk[kv.first] = kv.second;
    return e;
}
static std::vector<std::string> csvLines(std::string const& text) {
    std::vector<std::string> v;
    size_t p = 0;
    while (p < text.size()) { size_t e = text.find('\n', p); if (e == std::string::npos) e = text.size(); v.push_back(text.substr(p, e - p)); p = e + 1; }
    return v;
}
static std::vector<std::string> csvCells(std::string const& row) {
    std::vector<std::string> c;
    std::string cur;
    for (char ch : row) { if (ch == ',') { c.push_back(cur); cur.clear(); } else cur += ch; }
    c.push_back(cur);
    return c;
}

TEST(ext_table_names_kinds_and_tolerances) {
    CHECK(kExtCount > 100);                                                    // about 115 named values
    std::set<std::string> names;
    for (int i = 0; i < kExtCount; i++) {
        CHECK(std::string(extName(i)).size() > 0); CHECK(std::string(extText(i)).size() > 0); names.insert(extName(i));
    }
    CHECK_EQ(names.size(), size_t(kExtCount));                                 // no two share a name (the csv columns are named by it)
    CHECK(std::string(extName(E_SlopeRotation)) == "SlopeRotation"); CHECK(std::string(extText(E_SlopeRotation)) == "PlayerObject::m_slopeRotation");
    CHECK(std::string(extName(-1)) == "?"); CHECK(std::string(extName(kExtCount)) == "?"); CHECK(std::string(extText(9999)) == "?");
    CHECK(extKind(E_SlopeRotation) == ExtKind::Angle); CHECK(extKind(E_IsOnSlope) == ExtKind::Flag); CHECK(extKind(E_ActPlayer) == ExtKind::Count);
    CHECK(extKind(E_TotalTime) == ExtKind::Time); CHECK(extKind(E_GravityMod) == ExtKind::Value);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    // a value the game did not give never differs, from either side
    CHECK(!extDiffers(E_GravityMod, nan, 1.f)); CHECK(!extDiffers(E_GravityMod, 1.f, nan)); CHECK(!extDiffers(E_GravityMod, nan, nan));
    // numbers: 1e-3 absolute, 1e-6 relative for the big ones
    CHECK(!extDiffers(E_GravityMod, 1.f, 1.0005f)); CHECK(extDiffers(E_GravityMod, 1.f, 1.002f));
    CHECK(!extDiffers(E_CameraX, 30000.f, 30000.02f)); CHECK(extDiffers(E_CameraX, 30000.f, 30000.2f));
    // angles are modulo 360
    CHECK(!extDiffers(E_SlopeRotation, 359.9995f, 0.0003f)); CHECK(!extDiffers(E_SlopeRotation, 180.f, -180.f)); CHECK(extDiffers(E_SlopeRotation, 359.5f, 0.f));
    // flags and counts are exact; times to 0.2 ms
    CHECK(extDiffers(E_IsOnSlope, 0.f, 1.f)); CHECK(!extDiffers(E_IsOnSlope, 1.f, 1.f)); CHECK(extDiffers(E_ActPlayer, 2.f, 3.f)); CHECK(!extDiffers(E_ActPlayer, 3.f, 3.f));
    CHECK(!extDiffers(E_TotalTime, 12.0f, 12.0001f)); CHECK(extDiffers(E_TotalTime, 12.0f, 12.001f));
    CHECK(extValueText(E_GravityMod, nan) == "n/a"); CHECK(extValueText(E_IsOnSlope, 1.f) == "1"); CHECK(extValueText(E_ActPlayer, 3.f) == "3");
    CHECK(extValueText(E_SlopeRotation, 45.07f) == "45.070"); CHECK(extValueText(E_TotalTime, 1.25f) == "1.25000"); CHECK(extValueText(E_GravityMod, 0.5f) == "0.5");
    // a fresh Ext holds nothing: every value NaN, no chunk
    Ext e;
    CHECK_EQ(int(e.chunkCount), 0);
    for (int i = 0; i < kExtCount; i++) CHECK(std::isnan(e.v[i]));
}

TEST(run_list_keeps_the_first_runs_and_says_so) {
    RunList r;
    CHECK(r.text().empty());
    for (int t : {5, 6, 7, 9, 12, 13}) r.add(t);
    CHECK(r.text() == "5-7, 9, 12-13"); CHECK(!r.more);
    r.add(13); r.add(12);                                                      // the same tick again, or an earlier one, changes nothing
    CHECK(r.text() == "5-7, 9, 12-13");
    RunList many;
    for (int i = 0; i < 40; i++) many.add(i * 3);                              // 40 runs of one tick
    CHECK(many.more); CHECK_EQ(many.runs.size(), size_t(12));
    CHECK(many.text(3) == "0, 3, 6, ...");
    RunList last;
    for (int i = 0; i < 12; i++) last.add(i * 3);
    last.add(11 * 3 + 1);                                                      // contiguous with the last kept run: it grows
    CHECK(last.runs.back().second == 34); CHECK(!last.more);
    last.add(40);                                                              // a 13th run does not fit
    CHECK(last.more); CHECK_EQ(last.runs.size(), size_t(12));
}

// Two runs of 120 ticks with Ext. The "real" side differs from tick 30 on in the slope rotation (an event, for good), at ticks 50..59 in a flag (an event that ends), in the number of running
// actions from the very first tick (an offset), in the scheduler's two values (they cannot be equal), and in two memory chunks.
static void extRuns(std::vector<Sample>& sim, std::vector<Sample>& real) {
    sim = tsmRun(120); real = sim;
    for (int t = 0; t < 120; t++) {
        ExtVals sv = {{E_SlopeRotation, 45.07f}, {E_IsOnSlope, 1.f}, {E_ActPlayer, 0.f}, {E_TotalTime, float(t) / 240.f}, {E_DirDelta, 0.0042f}, {E_DirFrames, 1000.f + float(t)}, {E_GravityMod, 1.f}};
        ExtVals rv = sv;
        for (auto& kv : rv) {
            if (kv.first == E_SlopeRotation && t >= 30) kv.second = 255.9f;
            if (kv.first == E_IsOnSlope && t >= 50 && t < 60) kv.second = 0.f;
            if (kv.first == E_ActPlayer) kv.second = 2.f;
            if (kv.first == E_DirDelta && t >= 10) kv.second = 0.0166f;
            if (kv.first == E_DirFrames) kv.second = 5000.f + float(t) / 4.f;
        }
        sim[size_t(t)].ext = mkExt(sv, 8, 100);
        real[size_t(t)].ext = mkExt(rv, 8, 100, {{3, uint16_t(t >= 40 && t < 45 ? 7777 : 103)}, {6, uint16_t(t >= 20 ? 1 : 106)}});
    }
}

TEST(variables_compare_finds_the_earliest_and_separates_offsets_and_the_scheduler) {
    std::vector<Sample> sim, real;
    extRuns(sim, real);
    auto series = seriesOf(real);
    // nothing about the hidden values is part of the comparison the gate makes
    CHECK(!sampleDiffers(sim[40], real[40], kTraceEpsilon)); CHECK_EQ(compareSamples(sim, series).firstOver, -1);
    auto c = compareVariables(sim, series);
    CHECK(c.haveVars); CHECK(c.haveChunks); CHECK_EQ(c.compared, 120); CHECK_EQ(c.firstTick, 0); CHECK_EQ(c.lastTick, 119);
    // a value the game did not give (NaN) is not compared, whatever the other side holds
    for (auto const& d : c.vars) { CHECK(d.id != E_SlopeAngle); CHECK(d.id != E_CameraX); }
    // the order: events (earliest first), then the values that differ from the first tick on, then the two scheduler values
    CHECK_EQ(c.vars.size(), size_t(5));
    CHECK_EQ(c.vars[0].id, int(E_SlopeRotation)); CHECK_EQ(c.vars[0].first, 30); CHECK(!c.vars[0].fromStart); CHECK_EQ(c.vars[0].count, 90); CHECK_EQ(c.vars[0].compared, 120);
    CHECK(c.vars[0].sim == 45.07f); CHECK(c.vars[0].real == 255.9f); CHECK(c.vars[0].runs.text() == "30-119");
    CHECK_EQ(c.vars[1].id, int(E_IsOnSlope)); CHECK_EQ(c.vars[1].first, 50); CHECK_EQ(c.vars[1].count, 10); CHECK(c.vars[1].runs.text() == "50-59");
    CHECK_EQ(c.vars[2].id, int(E_ActPlayer)); CHECK(c.vars[2].fromStart); CHECK_EQ(c.vars[2].first, 0); CHECK_EQ(c.vars[2].count, 120);
    CHECK_EQ(c.vars[3].id, int(E_DirDelta)); CHECK_EQ(c.vars[4].id, int(E_DirFrames)); CHECK(c.vars[4].fromStart);
    // the memory chunks: chunk 6 differs from tick 20 on, chunk 3 at 40..44; earliest first
    CHECK_EQ(c.chunks.size(), size_t(2));
    CHECK_EQ(c.chunks[0].chunk, 6); CHECK_EQ(c.chunks[0].first, 20); CHECK_EQ(c.chunks[0].count, 100); CHECK_EQ(c.chunks[0].compared, 120); CHECK_EQ(int(c.chunks[0].sim), 106); CHECK_EQ(int(c.chunks[0].real), 1);
    CHECK_EQ(c.chunks[1].chunk, 3); CHECK_EQ(c.chunks[1].first, 40); CHECK_EQ(c.chunks[1].count, 5); CHECK(c.chunks[1].runs.text() == "40-44"); CHECK_EQ(int(c.chunks[1].sim), 103); CHECK_EQ(int(c.chunks[1].real), 7777);
    // the earliest difference is an event of a named value; the offset and the scheduler values never count as one
    CHECK(earliestVariableText(c) == "tick 30: SlopeRotation (silent 45.070, real 255.900)");
    // upTo cuts the comparison: before tick 30 only the offset and the scheduler differ, so there is no earliest event
    auto early = compareVariables(sim, series, 29);
    CHECK_EQ(early.compared, 30); CHECK(earliestVariableText(early).empty()); CHECK_EQ(early.vars.size(), size_t(3));
    CHECK(earliestVariableText(compareVariables(sim, series, 30)) == "tick 30: SlopeRotation (silent 45.070, real 255.900)");
    CHECK_EQ(compareVariables(sim, series, -1).compared, 0);
    // two events at the same tick are both counted
    auto both = sim;
    for (int t = 30; t < 120; t++) { auto e = std::make_shared<Ext>(*both[size_t(t)].ext); e->v[E_GravityMod] = 2.f; both[size_t(t)].ext = e; }
    CHECK(earliestVariableText(compareVariables(both, series)) == "tick 30: SlopeRotation (silent 45.070, real 255.900) and 1 more at the same tick");
    // a tick the real playback never saw, a tick one side has no Ext for: not compared
    auto real2 = series; real2.have[10] = 0; real2.s[11].ext = nullptr;
    CHECK_EQ(compareVariables(sim, real2).compared, 118);
    // nothing recorded at all: nothing is compared, no line is made, no file
    auto plainSim = tsmRun(50);
    auto plainReal = seriesOf(tsmRun(50));
    auto none = compareVariables(plainSim, plainReal);
    CHECK(!none.haveVars); CHECK(!none.haveChunks); CHECK_EQ(none.compared, 0); CHECK(variableLines(none, {}).empty()); CHECK(variablesCsvOf(plainSim, plainReal, none).empty());
    // identical runs: one line that says so, no file
    auto same = compareVariables(sim, seriesOf(sim));
    CHECK(same.vars.empty()); CHECK(same.chunks.empty()); CHECK(same.haveVars);
    auto sameLines = variableLines(same, {});
    CHECK_EQ(sameLines.size(), size_t(2)); CHECK(anyLineHas(sameLines, "EQUAL at all compared ticks")); CHECK(variablesCsvOf(sim, seriesOf(sim), same).empty());
}

TEST(variable_lines_name_the_earliest_the_offsets_the_scheduler_and_the_chunks) {
    std::vector<Sample> sim, real;
    extRuns(sim, real);
    auto c = compareVariables(sim, seriesOf(real));
    std::vector<std::string> names(8);
    names[3] = "m_slopeRotation, m_slopeAngle";
    auto L = variableLines(c, names);
    CHECK(L[0].rfind("HIDDEN STATE of the game", 0) == 0); CHECK(L[0].find("120 ticks (0..119)") != std::string::npos);
    CHECK(anyLineHas(L, "EARLIEST DIFFERENCE of any named value: tick 30: SlopeRotation (silent 45.070, real 255.900)"));
    CHECK(anyLineHas(L, "2 named value(s) become different at some tick"));
    CHECK(anyLineHas(L, "tick 30  SlopeRotation (PlayerObject::m_slopeRotation): silent 45.070, real 255.900; differs at 90 of 120 compared ticks (30-119)"));
    CHECK(anyLineHas(L, "tick 50  IsOnSlope (PlayerObject::m_isOnSlope): silent 1, real 0; differs at 10 of 120 compared ticks (50-59)"));
    CHECK(anyLineHas(L, "1 named value(s) already differ at the FIRST compared tick")); CHECK(anyLineHas(L, "tick 0  ActPlayer"));
    CHECK(anyLineHas(L, "scheduler values that cannot be equal")); CHECK(anyLineHas(L, "DirDelta (first tick 10: silent 0.0042, real 0.0166)")); CHECK(anyLineHas(L, "DirFrames (first tick 0: silent 1000, real 5000)"));
    // the scheduler values are not in the list of events
    for (auto const& l : L) CHECK(l.rfind("    tick 10  DirDelta", 0) != 0);
    CHECK(anyLineHas(L, "2 chunk(s) of 32 bytes differ at some tick (2 become different at a tick, 0 differ from the first tick on)"));
    CHECK(anyLineHas(L, "tick 20: bytes 192-223: hash silent 0x006a, real 0x0001; differs at 100 of 120 compared ticks (20-119)"));
    CHECK(anyLineHas(L, "tick 40: bytes 96-127 [m_slopeRotation, m_slopeAngle]: hash silent 0x0067, real 0x1e61; differs at 5 of 120 compared ticks (40-44)"));
    // the caps
    auto cut = variableLines(c, names, 1, 1);
    CHECK(anyLineHas(cut, "... and 1 more (they are all in the csv file with the hidden values)")); CHECK(anyLineHas(cut, "... and 1 more chunk(s)"));
    CHECK(!anyLineHas(cut, "tick 50  IsOnSlope"));
    // only a chunk differs: no sentence about events, and the offset header is left out
    auto onlyChunk = sim;
    auto realChunk = real;
    for (int t = 0; t < 120; t++) {
        auto e = std::make_shared<Ext>(*sim[size_t(t)].ext);
        realChunk[size_t(t)].ext = e;
        if (t >= 70) { auto e2 = std::make_shared<Ext>(*e); e2->chunk[2] = 9; realChunk[size_t(t)].ext = e2; }
    }
    auto L2 = variableLines(compareVariables(onlyChunk, seriesOf(realChunk)), {});
    CHECK(anyLineHas(L2, "no named value becomes different at some tick")); CHECK(!anyLineHas(L2, "EARLIEST DIFFERENCE of any named value")); CHECK(anyLineHas(L2, "tick 70: bytes 64-95: hash silent"));
}

TEST(variables_csv_has_the_differing_columns_and_a_window_of_rows) {
    std::vector<Sample> sim, real;
    extRuns(sim, real);
    auto series = seriesOf(real);
    auto c = compareVariables(sim, series);
    auto csv = variablesCsvOf(sim, series, c);
    auto rows = csvLines(csv);
    CHECK_EQ(rows.size(), size_t(121));                                        // header + the 120 ticks (the earliest event is at 20: 60 ticks before it is before the start)
    CHECK(rows[0] == "tick,silent_SlopeRotation,real_SlopeRotation,silent_IsOnSlope,real_IsOnSlope,silent_ActPlayer,real_ActPlayer,silent_DirDelta,real_DirDelta,silent_DirFrames,real_DirFrames,"
                     "silent_chunk6,real_chunk6,silent_chunk3,real_chunk3");
    auto h = csvCells(rows[0]);
    for (size_t i = 1; i < rows.size(); i++) CHECK_EQ(csvCells(rows[i]).size(), h.size());
    auto r30 = csvCells(rows[31]);
    CHECK(r30[0] == "30"); CHECK(std::fabs(std::stod(r30[1]) - 45.07) < 1e-4); CHECK(std::fabs(std::stod(r30[2]) - 255.9) < 1e-3); CHECK(r30[3] == "1"); CHECK(r30[4] == "1");
    CHECK(r30[5] == "0"); CHECK(r30[6] == "2"); CHECK(r30[11] == "0000" || r30[11] == "0069" || r30[11] == "006a"); CHECK(r30[12] == "0001"); CHECK(r30[14] == "0067");
    CHECK(csvCells(rows[41])[14] == "1e61");                                   // tick 40, chunk 3 of the real side
    // the number of columns is capped, the earliest first
    auto small = csvLines(variablesCsvOf(sim, series, c, 2, 1));
    CHECK(small[0] == "tick,silent_SlopeRotation,real_SlopeRotation,silent_IsOnSlope,real_IsOnSlope,silent_chunk6,real_chunk6");
    // a long run: the rows start 60 ticks before the earliest tick at which something BECOMES different and there are at most 2400 of them
    std::vector<Sample> bigSim = tsmRun(3000), bigReal = bigSim;
    for (int t = 0; t < 3000; t++) {
        bigSim[size_t(t)].ext = mkExt({{E_SlopeRotation, 1.f}});
        bigReal[size_t(t)].ext = mkExt({{E_SlopeRotation, t >= 500 ? 2.f : 1.f}});
    }
    auto bc = compareVariables(bigSim, seriesOf(bigReal));
    auto brows = csvLines(variablesCsvOf(bigSim, seriesOf(bigReal), bc));
    CHECK_EQ(brows.size(), size_t(2401)); CHECK(csvCells(brows[1])[0] == "440"); CHECK(csvCells(brows.back())[0] == "2839");
    // a value only one side has: the other cell stays empty
    auto half = sim;
    for (int t = 0; t < 120; t++) if (t == 33) half[size_t(t)].ext = nullptr;
    auto hrows = csvLines(variablesCsvOf(half, series, compareVariables(half, series)));
    CHECK_EQ(hrows.size(), size_t(121));                                       // tick 33 has no Ext on the silent side but the real side has one: the row stays, the silent cells are empty
    bool found = false;
    for (auto const& r : hrows) { auto cells = csvCells(r); if (cells[0] == "33") { found = true; CHECK(cells[1].empty()); CHECK(!cells[2].empty()); } }
    CHECK(found);
}

// a real trace with the shape of the game: `perFrame` calls per display frame (the last call of a frame carries LastTick), frame i has the time dts[i], and `skip` lists display frames that ran no step
static RealTrace frameTrace(int ticks, int perFrame, std::vector<float> const& dts, std::vector<int> const& skipBefore = {}) {
    RealTrace tr;
    tr.begin(99, 4242, "Test Level", 6);
    size_t fi = 0;
    for (int t = 0; t < ticks; t++) {
        const bool last = (t + 1) % perFrame == 0;
        int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, last ? TraceFlag::LastTick : uint8_t(0), tsm(t));
        tr.endCall(idx, double(t) + 1.0);
        if (last) {
            tr.noteFrame(fi < dts.size() ? dts[fi] : 1.f / 60.f); fi++;
            for (int s : skipBefore) if (s == int(fi)) { tr.noteFrame(1.f / 60.f); fi++; }   // a display frame that ran no step
        }
    }
    return tr;
}

TEST(frame_times_csv_statistics_and_groups) {
    const float a = 1.f / 60.f;
    auto tr = frameTrace(22, 4, {a, a, 0.02f, 0.0125f, a});                    // 5 whole frames, then 2 calls of an open sixth frame (no dt yet)
    auto st = frameTimeStats(tr);
    CHECK_EQ(st.frames, size_t(5)); CHECK(std::fabs(st.sum - (3.0 * double(a) + 0.02 + 0.0125)) < 1e-6); CHECK(std::fabs(st.minDt - 0.0125) < 1e-7); CHECK(std::fabs(st.maxDt - 0.02) < 1e-7);
    CHECK(std::fabs(st.medianDt - double(a)) < 1e-7); CHECK_EQ(st.off, size_t(2)); CHECK(st.stdDt > 0.002 && st.stdDt < 0.004);
    auto rows = csvLines(framesCsvOf(tr));
    CHECK(rows[0] == "frame,dt,time_start,steps,first_tick,last_tick"); CHECK_EQ(rows.size(), size_t(7));   // header + frames 0..5
    auto r0 = csvCells(rows[1]), r2 = csvCells(rows[3]), r5 = csvCells(rows[6]);
    CHECK(r0[0] == "0"); CHECK(std::fabs(std::stod(r0[1]) - double(a)) < 1e-8); CHECK(std::fabs(std::stod(r0[2])) < 1e-9); CHECK(r0[3] == "4"); CHECK(r0[4] == "0"); CHECK(r0[5] == "3");
    CHECK(r2[0] == "2"); CHECK(std::fabs(std::stod(r2[1]) - 0.02) < 1e-8); CHECK(std::fabs(std::stod(r2[2]) - 2.0 * double(a)) < 1e-6); CHECK(r2[4] == "8"); CHECK(r2[5] == "11");
    CHECK(r5[0] == "5"); CHECK(r5[1].empty()); CHECK(r5[2].empty()); CHECK(r5[3] == "2"); CHECK(r5[4] == "20"); CHECK(r5[5] == "21");   // the open frame: steps, but no time yet
    auto L = frameTimeLines(tr);
    CHECK_EQ(L.size(), size_t(1)); CHECK(L[0].find("5 frames") != std::string::npos); CHECK(L[0].find("2 frame(s) are more than 0.5 ms away from the median") != std::string::npos);
    CHECK(L[0].find("median 16.6667 ms (60.00 FPS)") != std::string::npos);
    // a trace with no display frames: nothing
    RealTrace nof; nof.begin(1, 2, "L", 0);
    CHECK(frameTimeLines(nof).empty()); CHECK_EQ(frameTimeStats(nof).frames, size_t(0)); CHECK(csvLines(framesCsvOf(nof)).size() == 1);
    // the display frame of each group, same length as the shape; display frames that ran no step are skipped over
    auto shape = frameShapeOf(tr);
    auto fog = frameOfGroups(tr);
    CHECK_EQ(shape.size(), size_t(6)); CHECK_EQ(fog.size(), shape.size());
    for (size_t i = 0; i < fog.size(); i++) CHECK_EQ(fog[i], uint32_t(i));
    auto skipped = frameTrace(24, 4, {a, a, a, a, a, a}, {2, 4});             // after frame 1 and after frame 3 a frame without steps
    auto fog2 = frameOfGroups(skipped);
    CHECK(fog2 == (std::vector<uint32_t>{0, 1, 3, 5, 6, 7}));
    CHECK_EQ(frameShapeOf(skipped).size(), fog2.size());
    // a trace the shape cannot be read from (one step per frame, a gap) has no groups either
    CHECK(frameOfGroups(frameTrace(20, 1, {})).empty());
    RealTrace gap = frameTrace(8, 4, {a, a});
    gap.calls[5].tick = 9;
    CHECK(frameShapeOf(gap).empty()); CHECK(frameOfGroups(gap).empty());
    CHECK(frameOfGroups(RealTrace{}).empty());
}

TEST(real_vs_real_says_whether_the_game_repeats_itself) {
    auto base = tsmRun(200);
    auto s1 = seriesOf(base);
    // nothing to compare
    CHECK(realVsRealLines(TickSeries{}, s1, {}, {}, {}).empty()); CHECK(realVsRealLines(s1, TickSeries{}, {}, {}, {}).empty());
    // identical: bit-identical, nothing else to say
    auto same = realVsRealLines(s1, seriesOf(base), {}, {}, {});
    CHECK(same[0].rfind("REAL PLAYBACK against the REAL PLAYBACK BEFORE IT", 0) == 0);
    CHECK(anyLineHas(same, "200 ticks (0..199) have data in both")); CHECK(anyLineHas(same, "BIT-IDENTICAL at every compared tick"));
    CHECK(anyLineHas(same, "the game IS reproducible against itself here")); CHECK(!anyLineHas(same, "display frame times"));
    // below the limit but not bit-identical
    auto tiny = base; tiny[100].y1 += 1e-5f;
    auto t1 = realVsRealLines(s1, seriesOf(tiny), {}, {}, {});
    CHECK(anyLineHas(t1, "equal within 0.001 at every compared tick (not bit-identical from tick 100 on)")); CHECK(anyLineHas(t1, "not bit-identical: the game is not exactly reproducible"));
    // a difference in position
    auto off = base;
    for (int t = 150; t < 200; t++) off[size_t(t)].vy1 += 0.5f;
    auto t2 = realVsRealLines(s1, seriesOf(off), {}, {}, {});
    CHECK(anyLineHas(t2, "positions and speeds: FIRST DIFFERENCE at tick 150: earlier (")); CHECK(anyLineHas(t2, "50 of 200 compared ticks differ by more than 0.001"));
    CHECK(anyLineHas(t2, "the game is NOT reproducible against itself on this macro"));
    // a difference only in the rotation
    auto rotA = base, rotB = base;
    for (int t = 0; t < 200; t++) { rotA[size_t(t)].rot1 = 10.f; rotB[size_t(t)].rot1 = t >= 120 ? 12.f : 10.f; }
    auto t3 = realVsRealLines(seriesOf(rotA), seriesOf(rotB), {}, {}, {});
    CHECK(anyLineHas(t3, "rotation first differs at tick 120 (silent 10.000, real 12.000)")); CHECK(anyLineHas(t3, "differ in the rotation, the hit box or the vehicle"));
    // a difference only in a hidden value; the scheduler values alone do not count
    std::vector<Sample> extA = base, extB = base;
    for (int t = 0; t < 200; t++) {
        extA[size_t(t)].ext = mkExt({{E_SlopeRotation, 1.f}, {E_DirFrames, 100.f + float(t)}});
        extB[size_t(t)].ext = mkExt({{E_SlopeRotation, t >= 90 ? 3.f : 1.f}, {E_DirFrames, 900.f + float(t)}});
    }
    auto t4 = realVsRealLines(seriesOf(extA), seriesOf(extB), {}, {}, {});
    CHECK(anyLineHas(t4, "\"silent\" stands for the EARLIER real playback")); CHECK(anyLineHas(t4, "EARLIEST DIFFERENCE of any named value: tick 90: SlopeRotation (silent 1.000, real 3.000)"));
    CHECK(anyLineHas(t4, "the hidden values listed above differ between them"));
    for (int t = 0; t < 200; t++) extB[size_t(t)].ext = mkExt({{E_SlopeRotation, 1.f}, {E_DirFrames, 900.f + float(t)}});
    auto t5 = realVsRealLines(seriesOf(extA), seriesOf(extB), {}, {}, {});
    CHECK(anyLineHas(t5, "scheduler values that cannot be equal")); CHECK(anyLineHas(t5, "the game IS reproducible against itself here"));
    // the display frames of the two playbacks
    std::vector<float> dtA(100, 1.f / 60.f), dtB = dtA;
    dtB[40] = 0.02f; dtB[41] = 0.0125f;
    auto t6 = realVsRealLines(s1, seriesOf(base), dtA, dtB, {});
    CHECK(anyLineHas(t6, "display frame times: 100 and 100 frames; over the first 100: the biggest difference between frame i of the two is 4.1667 ms, 2 frame(s) differ by more than 0.5 ms"));
    auto t7 = realVsRealLines(s1, seriesOf(base), dtA, std::vector<float>(60, 1.f / 60.f), {});
    CHECK(anyLineHas(t7, "display frame times: 100 and 60 frames; over the first 60")); CHECK(anyLineHas(t7, "0 frame(s) differ by more than 0.5 ms"));
}

TEST(trace_report_carries_the_hidden_values_the_earliest_difference_and_the_frame_files) {
    GdfwrFile f = fileFromActions({{50, 0, 1}, {80, 0, 0}, {200, 0, 1}, {230, 0, 0}}, 400);
    auto ev = finalRunEvents(f.macro);
    auto sim = tsmRun(400);
    auto real = sim;                                                           // the positions are equal at every tick
    for (int t = 0; t < 400; t++) {
        sim[size_t(t)].rot1 = real[size_t(t)].rot1 = 10.f;
        if (t >= 60) real[size_t(t)].rot1 = 12.5f;                             // the first VISIBLE difference: tick 60
        sim[size_t(t)].ext = mkExt({{E_SlopeRotation, 45.07f}, {E_ActPlayer, 1.f}, {E_DirFrames, float(t)}}, 4, 10);
        real[size_t(t)].ext = mkExt({{E_SlopeRotation, t >= 55 ? 100.f : 45.07f}, {E_ActPlayer, 1.f}, {E_DirFrames, 9000.f + float(t)}}, 4, 10, {{1, uint16_t(t >= 57 ? 5 : 11)}});
    }
    RealTrace tr;
    tr.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) {
        int idx = tr.beginCall(t, double(t), 1.f / 240.f, 1.f, t % 4 == 3 ? TraceFlag::LastTick : uint8_t(0), real[size_t(t)]);
        tr.endCall(idx, double(t) + 1.0);
        if (t % 4 == 3) tr.noteFrame(t < 100 ? 1.f / 60.f : 1.f / 59.f);
    }
    tr.finish(TraceEnd::Completed);
    TraceInput in;
    in.real = &tr; in.macro = &f.macro; in.modVersion = "0.4.12";
    in.file.levelName = "Test Level"; in.file.levelId = 4242; in.file.inputs = 4; in.file.tps = 240;
    in.sim.samples = sim; in.sim.endTick = 399; in.sim.stepMode = "Update";
    in.chunkNames = {"", "m_slopeRotation"};
    auto R = buildTraceReport(in);
    CHECK(R.compared); CHECK_EQ(R.visibleFirst, 60);                           // the rotation; the positions never differ
    CHECK(textHas(R.popup, "EARLIEST DIFFERENCE OF A VISIBLE VALUE (position, speed, rotation, hit box, vehicle): tick 60"));
    CHECK(textHas(R.popup, "tick 55: SlopeRotation (silent 45.070, real 100.000).")); CHECK(textHas(R.result, "tick 55: SlopeRotation (silent 45.070, real 100.000).")); CHECK(textHas(R.log, "tick 55: SlopeRotation (silent 45.070, real 100.000)."));
    // the popup keeps its last two lines: the settings, then the pointer to the log and the files
    CHECK(R.popup.back().find("the numbers are in .csv files next to your recordings") != std::string::npos);
    // the log has the table; the result screen a shorter one
    CHECK(textHas(R.log, "HIDDEN STATE of the game")); CHECK(textHas(R.result, "HIDDEN STATE of the game"));
    CHECK(textHas(R.log, "tick 55  SlopeRotation (PlayerObject::m_slopeRotation): silent 45.070, real 100.000; differs at 345 of 400 compared ticks (55-399)"));
    CHECK(textHas(R.log, "tick 57: bytes 32-63 [m_slopeRotation]: hash silent 0x000b, real 0x0005"));
    CHECK(textHas(R.log, "scheduler values that cannot be equal")); CHECK(textHas(R.log, "Display frames of the REAL playback: 100 frames"));
    CHECK(textHas(R.result, "Display frames of the REAL playback: 100 frames"));
    // the files
    auto vrows = csvLines(R.variablesCsv);
    CHECK(vrows[0] == "tick,silent_SlopeRotation,real_SlopeRotation,silent_DirFrames,real_DirFrames,silent_chunk1,real_chunk1");
    CHECK_EQ(vrows.size(), size_t(1 + 400 - 0));                               // from tick 0 (55 - 60 < 0) to 399
    auto frows = csvLines(R.framesCsv);
    CHECK(frows[0] == "frame,dt,time_start,steps,first_tick,last_tick"); CHECK_EQ(frows.size(), size_t(101));
    CHECK(csvCells(frows[1])[3] == "4"); CHECK(csvCells(frows[100])[5] == "399");
    // equal positions and equal hidden values: no earliest line, no hidden file; the frames file stays
    for (int t = 0; t < 400; t++) { real[size_t(t)].rot1 = 10.f; real[size_t(t)].ext = sim[size_t(t)].ext; }
    RealTrace tr2;
    tr2.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) { int idx = tr2.beginCall(t, double(t), 1.f / 240.f, 1.f, TraceFlag::LastTick, real[size_t(t)]); tr2.endCall(idx, double(t) + 1.0); if (t % 4 == 3) tr2.noteFrame(1.f / 60.f); }
    tr2.finish(TraceEnd::Completed);
    in.real = &tr2;
    auto R2 = buildTraceReport(in);
    CHECK(R2.compared); CHECK_EQ(R2.visibleFirst, -1); CHECK(!textHas(R2.popup, "EARLIEST DIFFERENCE")); CHECK(!textHas(R2.log, "EARLIEST DIFFERENCE"));
    CHECK(textHas(R2.log, "every named value and every memory chunk that was compared is EQUAL")); CHECK(R2.variablesCsv.empty()); CHECK(!R2.framesCsv.empty());
    // a game that gave no hidden values (an SDK without the members): nothing about them in the report, as in 0.4.11
    for (auto& s : sim) s.ext = nullptr;
    for (auto& s : real) s.ext = nullptr;
    RealTrace tr3;
    tr3.begin(f.macro.macroHash, 4242, "Test Level", ev.size());
    for (int t = 0; t < 400; t++) { int idx = tr3.beginCall(t, double(t), 1.f / 240.f, 1.f, TraceFlag::LastTick, real[size_t(t)]); tr3.endCall(idx, double(t) + 1.0); }
    tr3.finish(TraceEnd::Completed);
    in.real = &tr3; in.sim.samples = sim;
    auto R3 = buildTraceReport(in);
    CHECK(R3.compared); CHECK(!textHas(R3.log, "HIDDEN STATE")); CHECK(R3.variablesCsv.empty()); CHECK(!textHas(R3.log, "Display frames of the REAL playback"));
    CHECK_EQ(csvLines(R3.framesCsv).size(), size_t(2));                        // no display frame had a dt, but the calls ran in frame 0: the header and one row
    CHECK(csvCells(csvLines(R3.framesCsv)[1])[1].empty()); CHECK(csvCells(csvLines(R3.framesCsv)[1])[3] == "400");
}

// ---- v0.4.12: the trails of the real playback (green) and the silent replay (red) ------------------------------------------------------------------------------------------
namespace {
TickSeries trailRealSeries(int n) {
    TickSeries ts;
    ts.s.assign(size_t(n), Sample{});
    ts.have.assign(size_t(n), 1);
    ts.call.assign(size_t(n), 0);
    ts.count.assign(size_t(n), 1);
    for (int t = 0; t < n; t++) { ts.s[size_t(t)].x1 = 10.f + 1.f * float(t); ts.s[size_t(t)].y1 = 100.f + 0.25f * float(t % 40); }
    return ts;
}
}  // namespace

TEST(trails_equal_runs_have_no_difference_and_are_drawn_to_the_end) {
    auto real = trailRealSeries(500);
    std::vector<Sample> sim = real.s;
    auto m = buildTrails(sim, real, -1, -1);
    CHECK(m.valid); CHECK_EQ(m.firstDiff, -1); CHECK_EQ(m.lastTick, 499); CHECK(!m.cutAtDivergence);
    CHECK_EQ(m.real.size(), size_t(500)); CHECK_EQ(m.silent.size(), size_t(500));
    CHECK(!trailsNeeded(m));                                                   // nothing differs: no overlay
    CHECK(m.gapMax == 0.f);
    auto m2 = buildTrails(sim, real, 300, -1);                                 // positions equal, but a visible value (the rotation) differs at tick 300
    CHECK(trailsNeeded(m2)); CHECK_EQ(m2.firstDiff, -1); CHECK_EQ(m2.firstVisible, 300);
    auto m3 = buildTrails(sim, real, -1, 250);                                 // only a hidden value differs
    CHECK(trailsNeeded(m3)); CHECK_EQ(m3.firstHidden, 250);
}

TEST(trails_stop_one_second_after_the_first_position_difference) {
    auto real = trailRealSeries(2000);
    std::vector<Sample> sim = real.s;
    for (int t = 668; t < 2000; t++) sim[size_t(t)].y1 += 0.5f * float(t - 667);   // the silent replay leaves the real path at tick 668
    auto m = buildTrails(sim, real, 569, 569);
    CHECK(m.valid); CHECK(trailsNeeded(m)); CHECK_EQ(m.firstDiff, 668); CHECK(m.cutAtDivergence); CHECK_EQ(m.lastTick, 668 + kTrailAfter);
    CHECK_EQ(m.real.back().tick, 668 + kTrailAfter); CHECK_EQ(m.silent.back().tick, 668 + kTrailAfter);
    CHECK_EQ(m.real.front().tick, 0); CHECK_EQ(m.silent.front().tick, 0);
    CHECK(std::fabs(m.gapAtFirst - 0.5f) < 1e-4f); CHECK(m.gapMax > 100.f); CHECK(std::fabs(m.gapAtLast - 0.5f * 241.f) < 1e-2f); CHECK_EQ(m.gapLastTick, 668 + kTrailAfter);
    CHECK(m.maxY > m.minY); CHECK(m.maxX >= 10.f + 908.f);
    auto m0 = buildTrails(sim, real, 569, 569, 0);                             // after <= 0: to the end
    CHECK(!m0.cutAtDivergence); CHECK_EQ(m0.lastTick, 1999);
    auto L = trailLegend(m);
    CHECK(L.size() >= 3); CHECK(L[0].find("GREEN = real playback") != std::string::npos); CHECK(L[0].find("RED = silent replay") != std::string::npos);
    CHECK(L[1].find("tick 668") != std::string::npos); CHECK(L[2].find("569") != std::string::npos);
}

TEST(trails_of_a_run_that_ended_early_and_thinning) {
    auto real = trailRealSeries(30000);
    std::vector<Sample> sim(real.s.begin(), real.s.begin() + 9000);           // the silent replay died at tick 8999
    for (int t = 8000; t < 9000; t++) sim[size_t(t)].x1 -= 3.f;
    auto m = buildTrails(sim, real, -1, -1);
    CHECK(m.valid); CHECK_EQ(m.firstDiff, 8000); CHECK_EQ(m.lastTick, 8000 + kTrailAfter);
    CHECK(m.real.size() <= kTrailMaxPoints + 3); CHECK(m.silent.size() <= kTrailMaxPoints + 3);
    int near = 0;
    for (auto const& p : m.real) if (p.tick >= 8000 - 120) near++;
    CHECK_EQ(near, 120 + 1 + kTrailAfter);                                      // every tick near the first difference is kept
    CHECK_EQ(m.real.back().tick, m.lastTick);
    // the red trail ends where the silent run ended
    auto m2 = buildTrails(sim, real, -1, -1, 5000);
    CHECK_EQ(m2.silent.back().tick, 8999); CHECK_EQ(m2.real.back().tick, 13000); CHECK_EQ(m2.lastTick, 13000);
    auto L = trailLegend(m2);
    bool ends = false;
    for (auto const& l : L) if (l.find("The red trail ends at tick 8999") != std::string::npos) ends = true;
    CHECK(ends);
    // no data: nothing is built
    TickSeries none;
    CHECK(!buildTrails(sim, none, -1, -1).valid);
    CHECK(!buildTrails({}, real, -1, -1).valid);
}

TEST(trail_views_contain_the_points_and_enlarge_a_tiny_gap) {
    auto real = trailRealSeries(900);
    std::vector<Sample> sim = real.s;
    for (int t = 600; t < 900; t++) sim[size_t(t)].y1 += 0.01f * float(t - 599);
    auto m = buildTrails(sim, real, -1, -1);
    const float W = 360.f, H = 200.f, M = 10.f;
    auto all = trailFitAll(m, W, H, M);
    for (auto const& p : m.real) {
        const float sx = (p.x - all.cx) * all.scale, sy = (p.y - all.cy) * all.scale;
        CHECK(std::fabs(sx) <= W * 0.5f - M + 0.01f); CHECK(std::fabs(sy) <= H * 0.5f - M + 0.01f);
    }
    auto zoom = trailFitTicks(m, 540, m.lastTick, W, H, M);
    CHECK(zoom.scale > all.scale);                                              // the window on the divergence is bigger than the whole level view
    for (auto const& p : m.silent) {
        if (p.tick < 540 || p.tick > m.lastTick) continue;
        CHECK(std::fabs((p.x - zoom.cx) * zoom.scale) <= W * 0.5f - M + 0.01f); CHECK(std::fabs((p.y - zoom.cy) * zoom.scale) <= H * 0.5f - M + 0.01f);
    }
    auto flat = trailFitTicks(m, 0, 3, W, H, M, 90.f);                          // 4 points in a row: the minimum extent keeps the scale finite
    CHECK(flat.scale > 0.f && flat.scale <= (W - 2 * M) / 90.f + 1e-4f);
    auto nothing = trailFitTicks(m, 100000, 200000, W, H, M);                   // no point in the range: the whole view
    CHECK(std::fabs(nothing.scale - all.scale) < 1e-6f);
}

TEST(trails_svg_is_one_picture_with_both_paths_the_marks_and_the_legend) {
    auto real = trailRealSeries(1200);
    std::vector<Sample> sim = real.s;
    for (int t = 668; t < 1200; t++) sim[size_t(t)].y1 += 0.5f * float(t - 667);
    auto m = buildTrails(sim, real, 569, 569);
    auto svg = trailsSvg(m);
    CHECK(svg.rfind("<svg ", 0) == 0); CHECK(svg.find("</svg>") != std::string::npos);
    size_t lines = 0, pos = 0;
    while ((pos = svg.find("<polyline", pos)) != std::string::npos) { lines++; pos++; }
    CHECK_EQ(lines, size_t(4));                                                  // two views, a green and a red line in each
    CHECK(svg.find("#26f23c") != std::string::npos); CHECK(svg.find("#ff2626") != std::string::npos);
    CHECK(svg.find("#ffe619") != std::string::npos);                             // the first position difference
    CHECK(svg.find("GREEN = real playback") != std::string::npos); CHECK(svg.find("tick 668") != std::string::npos);
    CHECK(svg.find("&&") == std::string::npos);
    // well-formed: no '<' inside an attribute value (the first version cut the point lists at 512 characters and the file did not open)
    bool inTag = false, inQuote = false, bad = false;
    for (char c : svg) {
        if (!inTag) { if (c == '<') inTag = true; continue; }
        if (c == '"') inQuote = !inQuote;
        else if (c == '<' && inQuote) bad = true;
        else if (c == '>' && !inQuote) inTag = false;
    }
    CHECK(!bad); CHECK(!inTag);
    CHECK(svg.find("points=\"") != std::string::npos);
    size_t longest = 0, at = 0;
    while ((at = svg.find("points=\"", at)) != std::string::npos) { size_t e = svg.find('"', at + 8); longest = std::max(longest, e - at); at = e; }
    CHECK(longest > 3000);                                                       // a whole trail, not the first 512 characters
    CHECK(trailsSvg(TrailModel{}).empty());                                      // no trails, no picture
}
