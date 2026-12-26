// v0.5.0: removing clicks, the editor's list, Verify (through the real engine against the toy game), the recordings list and the ring sound file.
#include <algorithm>
#include <climits>
#include <filesystem>
#include <fstream>

#include "analysis/Engine.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"
#include "core/Analysis.hpp"
#include "core/FileIO.hpp"
#include "core/Formats.hpp"
#include "core/FwView.hpp"
#include "core/Metrics.hpp"
#include "core/Original.hpp"
#include "core/Recordings.hpp"
#include "core/Session.hpp"
#include "core/SoundFile.hpp"
#include "core/Verify.hpp"

using namespace gdfwr;

namespace fs = std::filesystem;

static GdfwrFile fileFromInputs(const std::vector<fw::InputEvent>& in, int endTick) {
    GdfwrFile f;
    f.header.rec = RecStatus::Completed;
    f.level.levelId = 4242; f.level.name = "Test Level"; f.level.dataHash = 777; f.level.endTick = endTick;
    Segment s; s.id = 0; s.endTick = endTick; s.endReason = EndReason::Completion;
    f.macro.segments.push_back(s);
    for (const auto& i : in) {
        Event e; e.seq = i.seq; e.tick = e.editedTick = i.tick; e.player = i.player;
        e.type = i.edge == fw::Edge::Press ? EventType::Press : EventType::Release; e.source = "keyboard";
        f.macro.events.push_back(e);
    }
    f.macro.finalRun.exists = true;
    f.macro.finalRun.spans.push_back({0, 0, endTick});
    f.macro.macroHash = computeMacroHash(f.macro);
    return f;
}
static toy::Level threeSpikes() { toy::Level l; l.endX = 450; l.spikes = {{150, 2, 30}, {250, 2, 30}, {350, 2, 30}}; return l; }
static std::vector<fw::InputEvent> threeJumps() { return {th::press(142, 0), th::release(150, 1), th::press(242, 2), th::release(250, 3), th::press(342, 4), th::release(350, 5)}; }
static std::vector<int> ticksOf(const std::vector<Event>& ev) { std::vector<int> t; for (const auto& e : ev) t.push_back(e.editedTick); return t; }

// ---- removal ----------------------------------------------------------------------------------------------------------------------------------
TEST(remove_takes_the_press_and_its_release_and_restore_brings_both_back) {
    for (uint32_t which : {2u, 3u}) {   // naming the press or the release is the same
        auto f = fileFromInputs(threeJumps(), 450);
        const uint64_t before = f.macro.macroHash;
        CHECK(removeClick(f.macro, which).ok);
        CHECK(ticksOf(finalRunEvents(f.macro)) == (std::vector<int>{142, 150, 342, 350}));
        CHECK_EQ(editableEvents(f.macro).size(), size_t(6));
        CHECK(validateEvents(finalRunEvents(f.macro)).ok);
        CHECK(f.macro.macroHash != before);
        CHECK_EQ(f.macro.edits.size(), size_t(2));
        CHECK(!removeClick(f.macro, which).ok);              // twice
        CHECK(!moveEvent(f.macro, which, 245).ok);           // a removed event cannot be moved
        CHECK(restoreEvent(f.macro, which).ok);
        CHECK_EQ(f.macro.macroHash, before);
        CHECK(f.macro.edits.empty());
    }
}
TEST(removing_the_last_press_without_a_release_removes_it_alone) {
    auto in = threeJumps(); in.pop_back();
    auto f = fileFromInputs(in, 450);
    CHECK(removeClick(f.macro, 4).ok);
    CHECK_EQ(finalRunEvents(f.macro).size(), size_t(4));
}
TEST(removing_one_players_click_leaves_the_other_player_alone) {
    auto in = threeJumps();
    auto p2 = th::press(146, 6); p2.player = 1; auto r2 = th::release(155, 7); r2.player = 1;
    in.push_back(p2); in.push_back(r2);
    auto f = fileFromInputs(in, 450);
    CHECK(removeClick(f.macro, 0).ok);
    CHECK(ticksOf(finalRunEvents(f.macro)) == (std::vector<int>{146, 155, 242, 250, 342, 350}));
}
TEST(restore_is_refused_when_a_neighbour_was_moved_into_the_place) {
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK(removeClick(f.macro, 0).ok);
    CHECK(moveEvent(f.macro, 2, 145).ok);                    // the second press now lies inside the removed click (142..150)
    const auto kept = ticksOf(finalRunEvents(f.macro));
    CHECK(!restoreEvent(f.macro, 0).ok);
    CHECK(ticksOf(finalRunEvents(f.macro)) == kept);         // nothing half done
    restoreAll(f.macro);
    CHECK_EQ(finalRunEvents(f.macro).size(), size_t(6));
    CHECK(f.macro.edits.empty());
}
TEST(a_file_with_removed_clicks_round_trips_and_asks_for_a_newer_reader) {
    auto f = fileFromInputs(threeJumps(), 450);
    const auto plain = serialize(f);
    CHECK_EQ(int(plain[10]), 1);                             // minReader (little endian, after magic and format version)
    CHECK(removeClick(f.macro, 2).ok);
    applyEditSideEffects(f);
    const auto bytes = serialize(f);
    CHECK_EQ(int(bytes[10]), int(kRemovedReaderVersion));
    auto back = parse(bytes.data(), bytes.size());
    CHECK(back.ok);
    CHECK_EQ(finalRunEvents(back.file.macro).size(), size_t(4));
    CHECK_EQ(editableEvents(back.file.macro).size(), size_t(6));
    restoreAll(back.file.macro);
    CHECK_EQ(int(serialize(back.file)[10]), 1);              // nothing removed any more: older versions can read it again
}

// ---- the editor's list --------------------------------------------------------------------------------------------------------------------------
TEST(edit_rows_list_every_event_with_click_number_tick_and_ring) {
    auto f = fileFromInputs(threeJumps(), 450);
    auto rows = editRows(f);
    CHECK_EQ(rows.size(), size_t(6));
    CHECK(rows[0].press && rows[0].click == 1 && rows[1].click == 1 && rows[5].click == 3);
    for (const auto& r : rows) CHECK_EQ(r.ring, std::string("?"));   // no analysis
    CHECK(moveEvent(f.macro, 2, 240).ok);
    CHECK(removeClick(f.macro, 0).ok);
    rows = editRows(f);
    CHECK_EQ(rows.size(), size_t(6));
    CHECK(rows[0].removed && rows[1].removed && rows[0].ring.empty());
    CHECK(rows[2].tick == 240 && rows[2].recorded == 242 && rows[2].edited && rows[2].click == 2);
}
TEST(ring_label_texts) {
    ReplayRing r;
    CHECK_EQ(ringLabel(r), std::string("?"));
    r.insensitive = true; CHECK_EQ(ringLabel(r), std::string("-"));
    r.known = true; r.window = 3; CHECK_EQ(ringLabel(r), std::string("3"));
    r.plus = true; CHECK_EQ(ringLabel(r), std::string("3+"));
}

// ---- Verify ------------------------------------------------------------------------------------------------------------------------------------
TEST(verify_stops_before_the_next_click) {
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK_EQ(verifyStopTick(f.macro, 0), 241);
    CHECK_EQ(verifyStopTick(f.macro, 1), 241);               // the release of the same click
    CHECK_EQ(verifyStopTick(f.macro, 2), 341);
    CHECK_EQ(verifyStopTick(f.macro, 4), INT_MAX);           // no later click: to the end of the level
    CHECK(!clickIsEdited(f.macro, 2));
    CHECK(moveEvent(f.macro, 3, 252).ok);
    CHECK(clickIsEdited(f.macro, 2) && clickIsEdited(f.macro, 3) && !clickIsEdited(f.macro, 0));
    CHECK(removeClick(f.macro, 2).ok);
    CHECK(clickIsEdited(f.macro, 2));
    CHECK_EQ(verifyStopTick(f.macro, 2), 341);
}

struct Verified { VerifyReport report; std::unique_ptr<fw::BaselineRecord> base; std::unique_ptr<fw::BaselineFailure> fail; long long ticks = 0; };
static Verified verify(toy::Game& g, const GdfwrFile& f, uint32_t seq, const RealTrace* real = nullptr) {
    fw::EngineOptions o;
    o.baselineOnly = true;
    o.baseline.stopTick = verifyStopTick(f.macro, seq);
    o.baseline.subject = "edited macro";
    o.baseline.recordedEndTick = f.level.endTick;
    if (real) {
        const uint64_t hash = f.macro.macroHash;
        o.baseline.requireRealPlayback = true;
        o.baseline.original = [real, hash](const fw::BaselineRecord& b) { return compareWithRealPlayback(b, real, hash, 4242); };
    }
    fw::ResultHeader h; h.macroHash = f.macro.macroHash;
    fw::Engine e(g, inputsFromActions(makeActions(finalRunEvents(f.macro))), o, h);
    e.run();
    Verified v;
    v.report = verifyReport(e.baseline(), e.baselineFailure(), e.result().abortMessage, real, o.baseline.stopTick);
    if (e.baseline()) v.base = std::make_unique<fw::BaselineRecord>(*e.baseline());
    if (e.baselineFailure()) v.fail = std::make_unique<fw::BaselineFailure>(*e.baselineFailure());
    v.ticks = g.ticks;
    CHECK(e.result().records.empty());                       // nothing is ever measured
    return v;
}

TEST(verify_passes_a_good_edit_and_simulates_only_to_the_next_click) {
    toy::Game g; g.lvl = threeSpikes();
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK(moveEvent(f.macro, 0, 140).ok);
    auto v = verify(g, f, 0);
    CHECK(v.report.kind == VerifyReport::Kind::Pass);
    CHECK(v.base && v.base->stoppedAtTick && v.base->endTick == 241);
    CHECK_EQ(v.ticks, 2 * 242);                              // two replays, ticks 0..241
    CHECK(v.report.text.find("241") != std::string::npos);
}
TEST(verify_fails_an_edit_that_dies) {
    toy::Game g; g.lvl = threeSpikes();
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK(moveEvent(f.macro, 0, 100).ok && moveEvent(f.macro, 1, 108).ok);   // far too early: lands before the first spike
    auto v = verify(g, f, 0);
    CHECK(v.report.kind == VerifyReport::Kind::Fail);
    CHECK(v.fail && v.fail->code == "BASELINE_DIED");
    CHECK(v.report.text.find("edited macro") != std::string::npos);
}
TEST(verify_fails_when_a_removed_click_was_needed_and_looks_no_further_than_the_next_one) {
    toy::Game g; g.lvl = threeSpikes();
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK(removeClick(f.macro, 2).ok);
    CHECK(verify(g, f, 2).report.kind == VerifyReport::Kind::Fail);
    // a break behind the next click is not seen: the verdict says up to where it looked
    auto f2 = fileFromInputs(threeJumps(), 450);
    CHECK(moveEvent(f2.macro, 0, 140).ok);
    CHECK(removeClick(f2.macro, 4).ok);                      // the third jump is gone
    toy::Game g2; g2.lvl = threeSpikes();
    CHECK(verify(g2, f2, 0).report.kind == VerifyReport::Kind::Pass);
}

static RealTrace traceFrom(const std::vector<Sample>& samples, uint64_t macroHash, TraceEnd end) {
    RealTrace t;
    t.begin(macroHash, 4242, "L", 0);
    for (size_t i = 0; i < samples.size(); i++) {
        const int idx = t.beginCall(int(i), double(i) / 240.0, 1.0f / 240.0f, 1.0f, 0, samples[i]);
        t.endCall(idx, double(i + 1) / 240.0);
    }
    t.finish(end);
    return t;
}
// The states of the whole run of `f` in the toy, as a real playback would have recorded them (up to the death or the level end).
static RealTrace realOf(const GdfwrFile& f, int& deathTick) {
    toy::Game g; g.lvl = threeSpikes();
    fw::EngineOptions o; o.baselineOnly = true;
    fw::ResultHeader h;
    std::vector<Sample> samples;
    g.tamper = [&](fw::TrialReport& r, const fw::TrialRequest&, long long) { samples = r.samples; deathTick = r.end == fw::Termination::Died ? r.deathTick : -1; };
    fw::Engine e(g, inputsFromActions(makeActions(finalRunEvents(f.macro))), o, h);
    e.run();
    return traceFrom(samples, f.macro.macroHash, deathTick < 0 ? TraceEnd::Completed : TraceEnd::Died);
}
TEST(verify_uses_the_real_playback_like_analyze) {
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK(moveEvent(f.macro, 0, 140).ok);
    int dt = -1;
    const RealTrace real = realOf(f, dt);
    CHECK_EQ(dt, -1);
    toy::Game g; g.lvl = threeSpikes();
    auto v = verify(g, f, 0, &real);
    CHECK(v.report.kind == VerifyReport::Kind::Pass);
    CHECK(v.base && v.base->original.kind == fw::OriginalCheck::Kind::RealPlayback && v.base->original.ok);
    // no playback of this macro: the gate refuses, so there is no verdict
    RealTrace other = real; other.macroHash ^= 1;
    fw::EngineOptions o; o.baselineOnly = true; o.baseline.stopTick = 241; o.baseline.requireRealPlayback = true;
    const uint64_t hash = f.macro.macroHash;
    o.baseline.original = [&](const fw::BaselineRecord& b) { return compareWithRealPlayback(b, &other, hash, 4242); };
    toy::Game g3; g3.lvl = threeSpikes();
    fw::ResultHeader h;
    fw::Engine e(g3, inputsFromActions(makeActions(finalRunEvents(f.macro))), o, h);
    e.run();
    CHECK(e.baselineFailure() && e.baselineFailure()->code == "BASELINE_NO_REAL_PLAYBACK");
    CHECK(verifyReport(e.baseline(), e.baselineFailure(), "", nullptr, 241).kind == VerifyReport::Kind::NotVerified);
    // a playback that differs before the next click: not verified
    RealTrace off = real; for (size_t i = 100; i < 130; i++) off.calls[i].s.y1 += 3.f;
    toy::Game g4; g4.lvl = threeSpikes();
    CHECK(verify(g4, f, 0, &off).report.kind == VerifyReport::Kind::NotVerified);
    // a playback that differs only AFTER the next click says nothing against it
    RealTrace late = real; for (size_t i = 300; i < 330; i++) late.calls[i].s.y1 += 3.f;
    toy::Game g5; g5.lvl = threeSpikes();
    CHECK(verify(g5, f, 0, &late).report.kind == VerifyReport::Kind::Pass);
}
TEST(a_real_death_behind_the_stop_does_not_count_a_death_before_it_does) {
    // the third click removed: the real game dies at the third spike, long after the stop tick of click 1
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK(moveEvent(f.macro, 0, 140).ok);
    CHECK(removeClick(f.macro, 4).ok);
    int dt = -1;
    const RealTrace real = realOf(f, dt);
    CHECK(dt > 241);
    toy::Game g; g.lvl = threeSpikes();
    CHECK(verify(g, f, 0, &real).report.kind == VerifyReport::Kind::Pass);
    // an edit that dies for real and in the silent replay: FAIL
    auto f2 = fileFromInputs(threeJumps(), 450);
    CHECK(moveEvent(f2.macro, 0, 100).ok && moveEvent(f2.macro, 1, 108).ok);
    int dt2 = -1;
    const RealTrace dead = realOf(f2, dt2);
    CHECK(dt2 >= 0);
    toy::Game g2; g2.lvl = threeSpikes();
    CHECK(verify(g2, f2, 0, &dead).report.kind == VerifyReport::Kind::Fail);
    // the silent replay dies but the real game got past: the two disagree, no verdict
    RealTrace alive = dead; alive.end = TraceEnd::Completed;
    toy::Game g3; g3.lvl = threeSpikes();
    CHECK(verify(g3, f2, 0, &alive).report.kind == VerifyReport::Kind::NotVerified);
}
TEST(a_settling_too_close_to_the_stop_is_marked_unsettled) {
    auto f = fileFromInputs(threeJumps(), 450);
    CHECK(moveEvent(f.macro, 0, 140).ok);
    int dt = -1;
    RealTrace real = realOf(f, dt);
    for (int i : {200, 201, 202}) { real.calls[size_t(i)].s.y1 -= 0.4f; real.calls[size_t(i)].s.vy1 += 5.f; }   // 39 ticks before the stop: not enough to see it heal
    toy::Game g; g.lvl = threeSpikes();
    auto v = verify(g, f, 0, &real);
    CHECK(v.report.kind == VerifyReport::Kind::NotVerified);
    CHECK(v.fail && v.fail->unsettled);
    // followed a little further (what the job does once), the same difference is accepted under the same rule
    fw::EngineOptions o; o.baselineOnly = true; o.baseline.stopTick = 241 + kTransientReconverge + kTransientMaxSpan; o.baseline.requireRealPlayback = true;
    const uint64_t hash = f.macro.macroHash;
    o.baseline.original = [&](const fw::BaselineRecord& b) { return compareWithRealPlayback(b, &real, hash, 4242); };
    toy::Game g2; g2.lvl = threeSpikes();
    fw::ResultHeader h;
    fw::Engine e(g2, inputsFromActions(makeActions(finalRunEvents(f.macro))), o, h);
    e.run();
    CHECK(e.baseline() && e.baseline()->original.ok && e.baseline()->original.transientTicks == 3);
}

// ---- recordings list ------------------------------------------------------------------------------------------------------------------------------
static RecordingInfo rec(const char* name, int windows, int64_t date = 0) { RecordingInfo r; r.name = name; r.windows = windows; r.createdUtc = date; r.readable = true; return r; }
TEST(recordings_are_grouped_by_first_letter_and_sorted_by_most_windows) {
    auto g = groupRecordings({rec("beta", 2), rec("Alpha", 5), rec("123 go", 1), rec("apple", 40), rec("avocado", -1), rec("Bravo", 2), rec("_x", 9)});
    CHECK_EQ(g.size(), size_t(3));
    CHECK(g[0].letter == 'A' && g[1].letter == 'B' && g[2].letter == '#');
    CHECK(g[0].items[0].name == "apple" && g[0].items[1].name == "Alpha" && g[0].items[2].name == "avocado");   // no analysis last
    CHECK(g[1].items[0].name == "beta" && g[1].items[1].name == "Bravo");                                      // equal counts: by name, case ignored
    CHECK(g[2].items[0].name == "_x");
    CHECK(groupRecordings({}).empty());
}
TEST(recording_pages_never_end_with_a_heading) {
    std::vector<RecordingInfo> all;
    for (int i = 0; i < 6; i++) all.push_back(rec(("a" + std::to_string(i)).c_str(), i));
    all.push_back(rec("b", 1)); all.push_back(rec("c", 1));
    const auto groups = groupRecordings(all);
    for (int per = 2; per <= 10; per++) {
        int files = 0;
        for (const auto& p : pageRecordings(groups, per)) {
            CHECK(int(p.size()) <= per && p.size() >= 2);
            CHECK(p.front().item == -1 && p.back().item >= 0);
            for (const auto& r : p) if (r.item >= 0) files++;
        }
        CHECK_EQ(files, 8);
    }
}
static fs::path tempDir(const char* name) {
    auto d = fs::temp_directory_path() / name;
    fs::remove_all(d); fs::create_directories(d);
    return d;
}
static void writeBytes(const fs::path& p, const std::vector<uint8_t>& b) {
    std::ofstream o(p, std::ios::binary); o.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}
TEST(scan_reads_header_and_analysis_only) {
    const auto d = tempDir("gdfwr_scan_test");
    auto f = fileFromInputs(threeJumps(), 450);
    f.header.createdUtc = 1700000000;
    writeBytes(d / "plain.gdfwr", serialize(f));
    AnalysisData a; a.counters.b1 = 2; a.counters.b5_6 = 3; a.counters.nPlus = 1; a.counters.random = 7; a.stale = true;
    f.analysis = a;
    f.baseline = Baseline{};   // a section in front of ANAL: it must be skipped
    writeBytes(d / "measured.gdfwr", serialize(f));
    writeBytes(d / "junk.gdfwr", {1, 2, 3});
    writeBytes(d / "plain.gdfwr.bak", serialize(f));
    writeBytes(d / "notes.txt", {65});
    auto list = scanRecordings(d);
    CHECK_EQ(list.size(), size_t(3));
    for (const auto& r : list) {
        if (r.name == "plain") CHECK(r.readable && r.windows == -1 && r.createdUtc == 1700000000);
        if (r.name == "measured") CHECK(r.readable && r.windows == 6 && r.stale);
        if (r.name == "junk") CHECK(!r.readable);
    }
    // an unchanged file is taken from the last list, not read again
    for (auto& r : list) if (r.name == "measured") r.windows = 99;
    for (const auto& r : scanRecordings(d, list)) if (r.name == "measured") CHECK_EQ(r.windows, 99);
    CHECK(scanRecordings(d / "nothing here").empty());
    fs::remove_all(d);
}

// ---- ring sound file --------------------------------------------------------------------------------------------------------------------------------
TEST(sound_file_check) {
    const auto d = tempDir("gdfwr_sound_test");
    std::vector<uint8_t> wav = {'R','I','F','F', 38,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 1,0, 0x44,0xAC,0,0, 0x88,0x58,1,0, 2,0, 16,0, 'd','a','t','a', 2,0,0,0, 0,0};
    writeBytes(d / "a.wav", wav);
    writeBytes(d / "A.WAV", wav);
    writeBytes(d / "cut.wav", std::vector<uint8_t>(wav.begin(), wav.begin() + 36));   // no samples
    writeBytes(d / "a.ogg", {'O','g','g','S',0,2,0,0,0,0,0,0});
    writeBytes(d / "fake.ogg", wav);
    writeBytes(d / "a.mp3", {'I','D','3',3,0,0,0,0,0,0,0,0});
    writeBytes(d / "a.txt", wav);
    writeBytes(d / "empty.wav", {});
    CHECK(isPlayableSoundFile(d / "a.wav"));
    CHECK(isPlayableSoundFile(d / "A.WAV"));
    CHECK(isPlayableSoundFile(d / "a.ogg"));
    CHECK(isPlayableSoundFile(d / "a.mp3"));
    CHECK(!isPlayableSoundFile(d / "cut.wav"));
    CHECK(!isPlayableSoundFile(d / "fake.ogg"));
    CHECK(!isPlayableSoundFile(d / "a.txt"));
    CHECK(!isPlayableSoundFile(d / "empty.wav"));
    CHECK(!isPlayableSoundFile(d / "missing.wav"));
    CHECK(!isPlayableSoundFile(d));
    CHECK(!isPlayableSoundFile(fs::path()));
    CHECK(isPlayableSoundFile("resources/classic.wav"));   // the fallback itself (tests run from the project folder)
    fs::remove_all(d);
}

int main() { return runAllTests(); }
