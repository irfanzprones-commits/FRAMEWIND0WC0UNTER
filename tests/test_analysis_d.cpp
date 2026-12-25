// Phase C tests: saving, loading and exporting results.
#include <random>

#include "analysis/Engine.hpp"
#include "analysis/ResultIO.hpp"
#include "analysis_helpers.hpp"
#include "check.hpp"

using namespace gdfwr::fw;
using namespace th;
using th::sameStore;

// A result with everything in it: windows with islands, a buffered press, dead clicks, limits, a note with awkward characters.
static ResultStore richResult(WindowModel model = WindowModel::Strict) {
    toy::Game g; g.lvl.endX = 300; g.lvl.spikes = {{128, 2, 30}};
    std::vector<InputEvent> in = {press(100, 0), release(108, 1), press(115, 2), release(130, 3), press(132, 4), release(135, 5)};   // the last click is pressed in the air with no orb: dead
    EngineOptions o;
    o.canaryEvery = 9;
    o.search.screenHorizon = 120;
    o.search.model = model;
    ResultHeader h; h.modVersion = "0.4.0-test"; h.gameVersion = "2.2091"; h.loaderVersion = "6.1.0"; h.levelId = 1234567; h.levelName = "Quote \" Back\\slash\nNew\tTab \x01 ünï"; h.levelHash = 0xDEADBEEFCAFEull; h.macroHash = 0x0123456789ABCDEFull;
    Engine e(g, in, o, h);
    e.run();
    ResultStore r = e.result();
    r.notes.push_back("a note, with \"quotes\"");
    return r;
}
TEST(the_rich_result_really_contains_what_the_tests_below_need) {
    auto r = richResult();
    CHECK(r.complete && r.records.size() == 6);
    CHECK(r.count(Status::Dead) == 2);                                   // the last click
    bool buffered = false, limited = false;
    for (const auto& w : r.records) { if (w.rawBasis == RawBasis::Counterfactual && w.rawOrigin > 0) buffered = true; if (w.status == Status::AtLeast) limited = true; }
    CHECK(buffered && limited);
    CHECK(r.header.canaries > 0 && !r.header.levelName.empty());
}
TEST(a_result_survives_binary_round_trip_exactly) {
    auto r = richResult();
    auto bytes = serializeResult(r);
    CHECK(bytes.size() > 500);
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(r, back));
    CHECK(serializeResult(back) == bytes);                               // and it is canonical: writing it again gives the same bytes
}
TEST(an_empty_result_round_trips) {
    ResultStore r;
    auto bytes = serializeResult(r);
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(r, back));
}
TEST(truncated_data_is_always_rejected_never_a_crash) {
    auto bytes = serializeResult(richResult());
    ResultStore back; std::string err;
    for (size_t n = 0; n < bytes.size(); n += (n < 300 ? 1 : 7)) CHECK_MSG(!parseResult(bytes.data(), n, back, err), "length " + std::to_string(n));
    CHECK(!parseResult(bytes.data(), bytes.size() - 1, back, err));
    auto extra = bytes; extra.push_back(0);
    CHECK(!parseResult(extra.data(), extra.size(), back, err) && err.find("unexpected") != std::string::npos);
}
TEST(corrupt_data_never_crashes_and_is_rejected_or_valid) {
    auto bytes = serializeResult(richResult());
    std::mt19937 rng(4242);
    int rejected = 0, accepted = 0;
    for (int i = 0; i < 6000; i++) {
        auto m = bytes;
        const int flips = 1 + int(rng() % 4);
        for (int k = 0; k < flips; k++) m[rng() % m.size()] ^= uint8_t(1u << (rng() % 8));
        ResultStore out; std::string err;
        if (parseResult(m.data(), m.size(), out, err)) {
            accepted++;
            // whatever was accepted must be internally sane: every record refers to a real input and holds canonical sets
            for (const auto& w : out.records) { CHECK(w.input < out.inputs.size()); for (const auto& p : w.effective.pieces()) CHECK(p.lo <= p.hi); }
        } else { rejected++; CHECK(!err.empty()); }
    }
    CHECK(rejected > 1000);                                              // most corruption is noticed (the rest only changed free-form text or numbers)
}
TEST(semantic_garbage_is_rejected_with_a_reason) {
    auto r = richResult();
    ResultStore back; std::string err;
    { auto x = r; x.records[0].input = 999; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("input that does not exist") != std::string::npos); }
    { auto x = r; x.inputs[0].player = 5; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("impossible") != std::string::npos); }
    { auto x = r; x.records[0].status = Status(77); auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("status") != std::string::npos); }
    { auto b = serializeResult(r); b[0] = 99; CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("format") != std::string::npos); }
    { // a window that is not a canonical set (two touching pieces) is not accepted
        auto x = r;
        gdfwr::ByteWriter w; (void)w;
        auto b = serializeResult(x);
        // find the first interval count of the first record by re-serialising a record with a hand-made bad set is not possible through IntervalSet, so patch bytes:
        // locate the byte pattern of record 0's effective set: count=1 followed by lo,hi of its first piece
        const auto& e0 = x.records[0].effective;
        if (e0.pieceCount() >= 1) {
            std::vector<uint8_t> pat;
            auto push32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) pat.push_back(uint8_t(v >> (8 * i))); };
            push32(uint32_t(e0.pieceCount()));
            push32(uint32_t(e0.pieces()[0].lo)); push32(uint32_t(e0.pieces()[0].hi));
            auto it = std::search(b.begin(), b.end(), pat.begin(), pat.end());
            CHECK(it != b.end());
            if (it != b.end()) { *it = uint8_t(e0.pieceCount() + 1); for (int k = 0; k < 8; k++) it[4 + k] = it[4 + k]; /* count says one more piece than there is: the data then runs short or misaligned */ }
            CHECK(!parseResult(b.data(), b.size(), back, err));
        }
    }
}

// ---- a strict, independent JSON checker (so the export is validated by something that is not the exporter) -------------------------------------
namespace {
struct Json {
    const std::string& s; size_t i = 0; int depth = 0; int values = 0;
    explicit Json(const std::string& str) : s(str) {}
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++; }
    bool lit(const char* t) { size_t n = std::string(t).size(); if (s.compare(i, n, t) == 0) { i += n; return true; } return false; }
    bool str() {
        if (i >= s.size() || s[i] != '"') return false;
        i++;
        while (i < s.size()) {
            unsigned char c = (unsigned char)s[i];
            if (c == '"') { i++; return true; }
            if (c < 0x20) return false;                              // raw control characters are not allowed inside a JSON string
            if (c == '\\') {
                i++;
                if (i >= s.size()) return false;
                if (s[i] == 'u') { for (int k = 1; k <= 4; k++) if (i + k >= s.size() || !std::isxdigit((unsigned char)s[i + k])) return false; i += 4; }
                else if (std::string("\"\\/bfnrt").find(s[i]) == std::string::npos) return false;
            }
            i++;
        }
        return false;
    }
    bool num() {
        size_t st = i;
        if (i < s.size() && s[i] == '-') i++;
        if (i >= s.size() || !std::isdigit((unsigned char)s[i])) return false;
        if (s[i] == '0') i++; else while (i < s.size() && std::isdigit((unsigned char)s[i])) i++;
        if (i < s.size() && s[i] == '.') { i++; if (i >= s.size() || !std::isdigit((unsigned char)s[i])) return false; while (i < s.size() && std::isdigit((unsigned char)s[i])) i++; }
        return i > st;
    }
    bool val() {
        if (++depth > 64) return false;
        ws(); values++;
        bool ok = false;
        if (i >= s.size()) ok = false;
        else if (s[i] == '{') {
            i++; ws();
            if (i < s.size() && s[i] == '}') { i++; ok = true; }
            else for (;;) { ws(); if (!str()) break; ws(); if (i >= s.size() || s[i++] != ':') break; if (!val()) break; ws(); if (i < s.size() && s[i] == ',') { i++; continue; } if (i < s.size() && s[i] == '}') { i++; ok = true; } break; }
        } else if (s[i] == '[') {
            i++; ws();
            if (i < s.size() && s[i] == ']') { i++; ok = true; }
            else for (;;) { if (!val()) break; ws(); if (i < s.size() && s[i] == ',') { i++; continue; } if (i < s.size() && s[i] == ']') { i++; ok = true; } break; }
        } else if (s[i] == '"') ok = str();
        else if (s[i] == 't') ok = lit("true");
        else if (s[i] == 'f') ok = lit("false");
        else if (s[i] == 'n') ok = lit("null");
        else ok = num();
        depth--;
        return ok;
    }
    bool document() { bool ok = val(); ws(); return ok && i == s.size(); }
};
}  // namespace

TEST(the_json_checker_itself_is_strict) {
    for (const char* good : {"{}", "[]", "{\"a\":[1,2.5,-3],\"b\":\"x\\n\\u00e9\",\"c\":true,\"d\":null}", " [ 1 , 2 ] "}) { std::string t = good; Json j(t); CHECK_MSG(j.document(), good); }
    for (const char* bad : {"{", "{\"a\":}", "[1,]", "{\"a\":1,}", "\"unterminated", "{'a':1}", "[01]", "{\"a\":\"\x01\"}", "[1] x", "{\"a\" 1}", "[\"\\q\"]", ""}) { std::string t = bad; Json j(t); CHECK_MSG(!j.document(), bad); }
}
TEST(the_json_export_is_valid_and_says_everything) {
    auto r = richResult();
    auto js = toJson(r);
    Json j(js);
    CHECK_MSG(j.document(), "invalid JSON near offset " + std::to_string(j.i) + ": " + js.substr(j.i > 40 ? j.i - 40 : 0, 80));
    CHECK(j.values > 200);
    for (const char* key : {"\"format\": \"fw-1\"", "\"hashCoverage\"", "\"originalCheck\"", "\"baseline\"", "\"snapshotTier\": \"L0\"", "\"abortCode\"", "\"windows\"", "\"inputs\"", "\"status\": \"exact\"",
                            "\"status\": \"at-least\"", "\"status\": \"dead\"", "\"horizon\": \"completion\"", "\"basis\": \"counterfactual\"", "\"samples\"", "\"verdict\":\"death\"", "\"primaryMs\"", "\"0x0123456789abcdef\""})
        CHECK_MSG(js.find(key) != std::string::npos, key);
    CHECK(js.find("\\n") != std::string::npos && js.find("\\u0001") != std::string::npos);   // the awkward characters of the level name were escaped
    CHECK(js.find("\"primaryMs\": 25.0000") != std::string::npos);                          // raw 6 ticks x 4.1667 ms, written with a dot whatever the locale
    CHECK(js.find("\"primaryMs\": 66.6667") != std::string::npos);                          // effective 16 ticks
    ResultStore empty; auto je = toJson(empty); Json j2(je); CHECK(j2.document());
}
TEST(the_csv_export_has_one_row_per_window_and_escapes) {
    auto r = richResult();
    r.records[0].note = "has, comma and \"quote\"";
    auto csv = toCsv(r);
    size_t lines = 0; for (char c : csv) if (c == '\n') lines++;
    CHECK_EQ(lines, r.records.size() + 1);
    CHECK(csv.find("\"has, comma and \"\"quote\"\"\"") != std::string::npos);
    CHECK(csv.rfind("input,tick,player,edge,status", 0) == 0);
}

// ---- the window model: saved, loaded, exported -------------------------------------------------------------------------------------------------
TEST(a_linked_result_round_trips_and_marks_the_windows_that_moved_a_partner) {
    auto r = richResult(WindowModel::Linked);
    CHECK(r.complete && r.records.size() == 6);
    CHECK_EQ(r.header.options.windowModel, int(WindowModel::Linked));
    int linked = 0, alone = 0;
    for (const auto& w : r.records) {
        if (w.linked) { linked++; CHECK(w.partnerTick > w.tick); } else { alone++; CHECK_EQ(w.partnerTick, -1); }
    }
    CHECK(linked >= 3 && alone >= 3);                                    // three windows moved a partner; the buffered press and the two dead clicks did not
    auto bytes = serializeResult(r);
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(r, back));
    CHECK_EQ(back.header.options.windowModel, int(WindowModel::Linked));
    CHECK(serializeResult(back) == bytes);                               // canonical
    // damaged files are never taken for good ones
    for (size_t n = 0; n < bytes.size(); n += (n < 300 ? 1 : 7)) CHECK_MSG(!parseResult(bytes.data(), n, back, err), "length " + std::to_string(n));
    std::mt19937 rng(777);
    int rejected = 0;
    for (int i = 0; i < 3000; i++) {
        auto m = bytes;
        for (int k = 0, flips = 1 + int(rng() % 3); k < flips; k++) m[rng() % m.size()] ^= uint8_t(1u << (rng() % 8));
        ResultStore out; std::string e2;
        if (parseResult(m.data(), m.size(), out, e2)) {
            for (const auto& w : out.records) CHECK(w.input < out.inputs.size() && w.linked == (w.partnerTick >= 0));   // what is accepted is consistent
        } else { rejected++; CHECK(!e2.empty()); }
    }
    CHECK(rejected > 500);
}

TEST(a_file_of_format_1_is_read_as_the_strict_model_and_a_strict_run_resumes_from_it) {
    auto r = richResult();                                               // strict
    const auto old = serializeResult(r, 1), cur = serializeResult(r);
    CHECK(old.size() < cur.size() && old[0] != cur[0]);
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(old.data(), old.size(), back, err), err);
    CHECK(sameStore(r, back));                                           // every field the old format stored is the same, the new ones are "strict, no partner"
    CHECK_EQ(back.header.options.windowModel, int(WindowModel::Strict));
    for (const auto& w : back.records) CHECK(!w.linked && w.partnerTick == -1);
    CHECK(serializeResult(back) == serializeResult(beforeFormat6(r)));    // writing it again gives the current format
    for (size_t n = 0; n < old.size(); n += (n < 300 ? 1 : 11)) CHECK_MSG(!parseResult(old.data(), n, back, err), "length " + std::to_string(n));
    // a result that was measured by 0.4.0 is still a valid starting point for a strict run of the same macro ...
    toy::Game g; g.lvl.endX = 300; g.lvl.spikes = {{128, 2, 30}};
    std::vector<InputEvent> in = {press(100, 0), release(108, 1), press(115, 2), release(130, 3), press(132, 4), release(135, 5)};
    EngineOptions strictOpt; strictOpt.canaryEvery = 9; strictOpt.search.screenHorizon = 120;
    ResultHeader h; h.modVersion = "0.4.0-test"; h.gameVersion = "2.2091"; h.loaderVersion = "6.1.0"; h.levelId = 1234567; h.levelHash = 0xDEADBEEFCAFEull; h.macroHash = 0x0123456789ABCDEFull;
    Engine same(g, in, strictOpt, h);
    same.resumeFrom(back);
    same.run();
    CHECK(same.result().complete && !same.result().notes.empty());       // windows were taken over
    // ... and is never mixed into a linked one
    toy::Game g2; g2.lvl = g.lvl;
    EngineOptions linkedOpt = strictOpt; linkedOpt.search.model = WindowModel::Linked;
    Engine other(g2, in, linkedOpt, h);
    other.resumeFrom(back);
    other.run();
    CHECK(other.result().complete && other.result().notes.empty());
}

TEST(a_partner_or_window_model_that_cannot_exist_is_rejected) {
    auto r = richResult(WindowModel::Linked);
    ResultStore back; std::string err;
    { auto x = r; x.header.options.windowModel = 7; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("window model") != std::string::npos); }
    { auto x = r; x.header.options.windowModel = -1; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("window model") != std::string::npos); }
    size_t withPartner = r.records.size(), without = r.records.size();
    for (size_t i = 0; i < r.records.size(); i++) { if (r.records[i].linked && withPartner == r.records.size()) withPartner = i; if (!r.records[i].linked && without == r.records.size()) without = i; }
    CHECK(withPartner < r.records.size() && without < r.records.size());
    if (withPartner < r.records.size()) { auto x = r; x.records[withPartner].partnerTick = -1; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("partner") != std::string::npos); }
    if (without < r.records.size()) { auto x = r; x.records[without].partnerTick = 5; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("partner") != std::string::npos); }
    if (without < r.records.size()) { auto x = r; x.records[without].partnerTick = -2; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("partner") != std::string::npos); }
    if (without < r.records.size()) { auto x = r; x.records[without].linked = true; auto b = serializeResult(x); CHECK(!parseResult(b.data(), b.size(), back, err) && err.find("partner") != std::string::npos); }
}

namespace {
// splits one CSV record; a quoted field may hold commas and doubled quotes
std::vector<std::string> csvRow(const std::string& line) {
    std::vector<std::string> f;
    std::string cur;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (quoted) { if (c == '"') { if (i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; i++; } else quoted = false; } else cur += c; }
        else if (c == '"') quoted = true;
        else if (c == ',') { f.push_back(cur); cur.clear(); }
        else cur += c;
    }
    f.push_back(cur);
    return f;
}
size_t countOf(const std::string& hay, const std::string& needle) {
    size_t n = 0;
    for (size_t p = hay.find(needle); p != std::string::npos; p = hay.find(needle, p + needle.size())) n++;
    return n;
}
}  // namespace

TEST(the_exports_say_which_model_was_used_and_how_each_window_ended) {
    for (WindowModel model : {WindowModel::Strict, WindowModel::Linked}) {
        const bool linkedModel = model == WindowModel::Linked;
        auto r = richResult(model);
        const std::string name = windowModelName(model);
        // JSON: valid, names the model, and each window says whether it moved a partner and how both of its ends came about
        const auto js = toJson(r);
        Json j(js);
        CHECK_MSG(j.document(), name + " invalid JSON near offset " + std::to_string(j.i));
        CHECK(js.find("\"windowModel\": \"" + name + "\"") != std::string::npos);
        CHECK_EQ(countOf(js, "\"ends\": {\"early\": {"), r.records.size());
        CHECK_EQ(countOf(js, "\"partnerTick\": "), r.records.size());
        CHECK_EQ(countOf(js, "\"linked\": true"), size_t(std::count_if(r.records.begin(), r.records.end(), [](const WindowRecord& w) { return w.linked; })));
        if (linkedModel) { CHECK(js.find("\"partnerTick\": 108") != std::string::npos && js.find("\"partnerTick\": 115") != std::string::npos); }
        else CHECK(js.find("\"linked\": true") == std::string::npos);
        CHECK(js.find("\"verdict\": \"death\"") != std::string::npos && js.find("\"ticksAfter\": ") != std::string::npos && js.find("\"later\": false") != std::string::npos);
        CHECK(js.find("\"tested\": false") != std::string::npos);                       // an end that was not reached (a neighbour or the cap came first)
        // CSV: one fixed set of columns, whatever a row says
        const auto csv = toCsv(r);
        std::vector<std::string> lines;
        for (size_t a = 0; a < csv.size();) { size_t b = csv.find('\n', a); if (b == std::string::npos) b = csv.size(); lines.push_back(csv.substr(a, b - a)); a = b + 1; }
        CHECK_EQ(lines.size(), r.records.size() + 1);
        const auto head = csvRow(lines[0]);
        CHECK_EQ(head.size(), size_t(29));
        auto col = [&](const char* n) { for (size_t k = 0; k < head.size(); k++) if (head[k] == n) return int(k); return -1; };
        const int cLinked = col("linked"), cPartner = col("partner_tick"), cEarly = col("early_end"), cLate = col("late_end"), cLater = col("later_limit"), cTap = col("tap"), cNote = col("note");
        CHECK(cLinked == 17 && cPartner == 18 && cEarly == 19 && cLate == 22 && cLater == 25 && cTap == 26 && cNote == 27);
        for (size_t i = 0; i < r.records.size() && i + 1 < lines.size(); i++) {
            const auto f = csvRow(lines[i + 1]);
            const auto& w = r.records[i];
            CHECK_MSG(f.size() == head.size(), name + " row " + std::to_string(i) + " has " + std::to_string(f.size()) + " fields");
            if (f.size() != head.size()) continue;
            CHECK_EQ(f[size_t(cLinked)], std::string(w.linked ? "1" : "0"));
            CHECK_EQ(f[size_t(cPartner)], std::to_string(w.partnerTick));
            CHECK_EQ(f[size_t(cNote)], w.note);                                          // quoted fields come back as they were
            CHECK_EQ(f[size_t(cTap)], std::string("0"));                                 // this result was made without the tap rule
            const auto be = w.headlineBlockerEarly();
            CHECK_EQ(f[size_t(cEarly)], be.tested ? std::string(verdictName(be.verdict)) : std::string());
            CHECK(f[size_t(cLater)] == "0" || f[size_t(cLater)] == "1");
            if (!be.tested) CHECK(f[size_t(cEarly) + 1].empty() && f[size_t(cEarly) + 2].empty());
        }
    }
    // the note of a press that was measured on its own has commas and must survive
    auto r = richResult(WindowModel::Linked);
    bool sawNote = false;
    for (const auto& w : r.records) if (w.note.find("waits") != std::string::npos) sawNote = true;
    CHECK(sawNote);
}

// A hand-built result, so that the "far later" flag has a known value in every row of both exports.
TEST(the_exports_flag_an_end_that_is_a_death_far_after_the_click) {
    auto sample = [](int tau, Verdict v, int death) { SampleRec s; s.tau = int16_t(tau); s.verdict = v; s.deathTick = death; return s; };
    ResultStore r;
    r.header.modVersion = "test";
    r.header.options.windowModel = int(WindowModel::Linked);
    r.complete = true;
    WindowRecord a;       // a press at 100 and its release at 130 move together; the early end is a death 4 ticks after the release acts, the late end one 466 ticks after it
    a.input = 0; a.tick = 100; a.seq = 0; a.edge = Edge::Press; a.status = Status::Exact; a.linked = true; a.partnerTick = 130;
    a.effective = a.raw = IntervalSet::fromPieces(std::vector<Interval>{Interval{-2, 3}});
    a.rawBasis = RawBasis::Counterfactual; a.rangeLo = -3; a.rangeHi = 4;
    a.samples.push_back(sample(-3, Verdict::Death, 131));
    a.samples.push_back(sample(4, Verdict::Death, 600));
    WindowRecord b;       // a release that moved alone; both ends are deaths close to it
    b.input = 1; b.tick = 200; b.seq = 1; b.edge = Edge::Release; b.status = Status::Exact;
    b.effective = b.raw = IntervalSet::fromPieces(std::vector<Interval>{Interval{0, 1}});
    b.rawBasis = RawBasis::NotApplicable; b.rangeLo = -1; b.rangeHi = 2;
    b.samples.push_back(sample(-1, Verdict::Death, 203));
    b.samples.push_back(sample(2, Verdict::Death, 210));
    r.records = {a, b};
    CHECK(a.headlineBlockerLate().later && !a.headlineBlockerEarly().later && !b.headlineBlockerEarly().later && !b.headlineBlockerLate().later);

    const auto csv = toCsv(r);
    std::vector<std::string> lines;
    for (size_t p = 0; p < csv.size();) { size_t q = csv.find('\n', p); if (q == std::string::npos) q = csv.size(); lines.push_back(csv.substr(p, q - p)); p = q + 1; }
    CHECK_EQ(lines.size(), size_t(3));
    if (lines.size() == 3) {
        const auto ra = csvRow(lines[1]), rb = csvRow(lines[2]);
        CHECK_EQ(ra.size(), size_t(29));
        CHECK_EQ(rb.size(), size_t(29));
        if (ra.size() == 28 && rb.size() == 28) {
            // columns 19..25: early_end, early_death_tick, early_ticks_after, late_end, late_death_tick, late_ticks_after, later_limit
            const std::vector<std::string> wantA = {"death", "131", "4", "death", "600", "466", "1"};
            const std::vector<std::string> wantB = {"death", "203", "4", "death", "210", "8", "0"};
            for (size_t k = 0; k < 7; k++) {
                CHECK_MSG(ra[19 + k] == wantA[k], "row a column " + std::to_string(19 + k) + " = " + ra[19 + k]);
                CHECK_MSG(rb[19 + k] == wantB[k], "row b column " + std::to_string(19 + k) + " = " + rb[19 + k]);
            }
        }
    }
    const auto js = toJson(r);
    Json j(js);
    CHECK_MSG(j.document(), "invalid JSON near offset " + std::to_string(j.i));
    CHECK_EQ(countOf(js, "\"later\": true"), size_t(1));
    CHECK_EQ(countOf(js, "\"later\": false"), size_t(3));
    CHECK(js.find("\"deathTick\": 600, \"ticksAfter\": 466, \"later\": true") != std::string::npos);
}

// ---- the tap rule: saved, loaded, exported -----------------------------------------------------------------------------------------------------
// Two cube jumps and a ship click: a portal at x = 300 (tick 299) makes the player a ship. The cube presses are measured alone, the cube releases are listed as taps and
// have no record; the ship press and release are measured by the window model.
static ResultStore tapResult(bool tapRule = true) {
    toy::Game g; g.lvl.endX = 450; g.lvl.spikes = {{150, 2, 30}, {250, 2, 30}, {350, 2, 30}}; g.lvl.portals = {5000, 300}; g.reportsMode = true;
    const std::vector<InputEvent> in = {press(142, 0), release(150, 1), press(242, 2), release(250, 3), press(342, 4), release(350, 5)};
    EngineOptions o;
    o.canaryEvery = 9; o.search.screenHorizon = 120; o.search.model = WindowModel::Linked; o.pruneDead = false; o.tapRule = tapRule;
    ResultHeader h; h.modVersion = "0.4.2-test"; h.gameVersion = "2.2091"; h.levelId = 77; h.levelName = "Tap, \"level\""; h.macroHash = 0xABCDEFull;
    Engine e(g, in, o, h);
    e.run();
    return e.result();
}
TEST(the_tap_result_really_contains_what_the_tests_below_need) {
    const auto r = tapResult();
    CHECK(r.complete && r.header.options.tapRule && r.header.options.windowModel == int(WindowModel::Linked));
    CHECK(r.tapSeqs == std::vector<uint32_t>({0, 1, 2, 3}));
    CHECK_EQ(r.records.size(), size_t(4));
    CHECK(r.find(0) && r.find(2) && r.find(4) && r.find(5) && !r.find(1) && !r.find(3));
    if (r.find(0) && r.find(4) && r.find(5)) CHECK(!r.find(0)->linked && r.find(4)->linked && !r.find(5)->linked);
    const auto plain = tapResult(false);
    CHECK(plain.complete && plain.tapSeqs.empty() && plain.records.size() == size_t(6) && !plain.header.options.tapRule);
}
TEST(a_result_with_the_tap_rule_round_trips_and_is_canonical) {
    const auto r = tapResult();
    const auto bytes = serializeResult(r);
    CHECK_EQ(int(bytes[0]), int(kResultFormat));                         // the current format
    CHECK_EQ(int(kResultFormat), 7);                                     // v0.4.15: every run, the grid test, the wave size; v0.4.8: the local half tick of the wave rule (v0.4.6: the wave rule and the partner offset of a sample)
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(bytes.data(), bytes.size(), back, err), err);
    CHECK(sameStore(r, back) && newFieldsEqual(r, back));
    CHECK(back.tapSeqs == r.tapSeqs && back.header.options.tapRule);
    CHECK(back.isTap(0) && back.isTap(3) && !back.isTap(4) && !back.isTap(5));
    CHECK(serializeResult(back) == bytes);
    for (size_t n = 0; n < bytes.size(); n += (n < 300 ? 1 : 9)) CHECK_MSG(!parseResult(bytes.data(), n, back, err), "length " + std::to_string(n));
    std::mt19937 rng(31337);
    int rejected = 0;
    for (int i = 0; i < 3000; i++) {
        auto m = bytes;
        for (int k = 0, flips = 1 + int(rng() % 3); k < flips; k++) m[rng() % m.size()] ^= uint8_t(1u << (rng() % 8));
        ResultStore out; std::string e2;
        if (parseResult(m.data(), m.size(), out, e2)) {
            // what is accepted is consistent: the tap inputs are ascending, real inputs, and only listed when the rule was on
            CHECK(out.header.options.tapRule || out.tapSeqs.empty());
            for (size_t k = 0; k < out.tapSeqs.size(); k++) {
                CHECK(k == 0 || out.tapSeqs[k] > out.tapSeqs[k - 1]);
                CHECK(std::any_of(out.inputs.begin(), out.inputs.end(), [&](const InputEvent& e) { return e.seq == out.tapSeqs[k]; }));
            }
        } else { rejected++; CHECK(!e2.empty()); }
    }
    CHECK(rejected > 500);
}
TEST(a_file_of_format_2_has_no_tap_rule_and_is_read_unchanged) {
    auto r = richResult(WindowModel::Linked);                            // measured without the tap rule
    const auto old = serializeResult(r, 2), cur = serializeResult(r);
    CHECK(old.size() < cur.size() && old[0] == 2 && cur[0] == kResultFormat);
    ResultStore back; std::string err;
    CHECK_MSG(parseResult(old.data(), old.size(), back, err), err);
    CHECK(sameStore(r, back));
    CHECK(!back.header.options.tapRule && back.tapSeqs.empty());
    CHECK_EQ(back.header.options.windowModel, int(WindowModel::Linked));   // the window model is in format 2
    CHECK(serializeResult(back) == serializeResult(beforeFormat6(r)));    // written again: the current format
    for (size_t n = 0; n < old.size(); n += (n < 300 ? 1 : 11)) CHECK_MSG(!parseResult(old.data(), n, back, err), "length " + std::to_string(n));
    CHECK(serializeResult(r, 99) == cur && serializeResult(r, 0) == cur && serializeResult(r, 7) == cur);   // only 1 to 6 are layouts
    CHECK(serializeResult(r, 5)[0] == 5 && serializeResult(r, 5).size() < cur.size());                       // format 5 is an older layout now
    CHECK(serializeResult(r, 3)[0] == 3 && serializeResult(r, 3).size() < cur.size());                       // format 3 is an older layout now
    CHECK(serializeResult(r, 4)[0] == 4 && serializeResult(r, 4).size() < cur.size());                       // so is format 4 (no local half tick)
}
TEST(a_list_of_tap_inputs_that_cannot_exist_is_rejected) {
    const auto r = tapResult();
    ResultStore back; std::string err;
    auto rejects = [&](ResultStore x, const char* what, const char* word) {
        const auto b = serializeResult(x);
        const bool bad = !parseResult(b.data(), b.size(), back, err);
        CHECK_MSG(bad && err.find(word) != std::string::npos, std::string(what) + " [" + err + "]");
    };
    { auto x = r; x.tapSeqs.push_back(999); rejects(x, "a seq that is not an input", "tap"); }
    { auto x = r; x.tapSeqs = {1, 0, 2, 3}; rejects(x, "not ascending", "tap"); }
    { auto x = r; x.tapSeqs = {0, 1, 1, 2}; rejects(x, "a repeated seq", "tap"); }
    { auto x = r; x.header.options.tapRule = false; rejects(x, "listed although the rule was off", "tap rule was off"); }
    { auto x = r; x.tapSeqs.clear(); const auto b = serializeResult(x); CHECK(parseResult(b.data(), b.size(), back, err)); }   // the rule on and nothing listed is valid (no mode was known)
    { auto x = r; x.header.options.tapRule = false; x.tapSeqs.clear(); const auto b = serializeResult(x); CHECK(parseResult(b.data(), b.size(), back, err) && !back.header.options.tapRule); }
}
TEST(the_json_export_says_which_inputs_were_taps_and_which_releases_were_not_measured) {
    const auto r = tapResult();
    const auto js = toJson(r);
    Json j(js);
    CHECK_MSG(j.document(), "invalid JSON near offset " + std::to_string(j.i));
    CHECK(js.find("\"tapRule\": true") != std::string::npos);
    CHECK_EQ(countOf(js, "\"tap\": true"), size_t(6));                   // inputs 0..3 in the list of inputs, windows 0 and 2
    CHECK_EQ(countOf(js, "\"tap\": false"), size_t(4));                  // inputs 4 and 5, windows 4 and 5
    CHECK(js.find("\"notMeasured\": [") != std::string::npos);
    CHECK_EQ(countOf(js, "\"edge\": \"release\", \"why\": \"tap mode: the release does nothing, so it is not measured\""), size_t(2));
    CHECK(js.find("{\"input\": 1, \"tick\": 150, \"player\": 1, \"edge\": \"release\", \"why\"") != std::string::npos);
    CHECK(js.find("{\"input\": 3, \"tick\": 250, \"player\": 1, \"edge\": \"release\", \"why\"") != std::string::npos);
    CHECK_EQ(countOf(js, "\"ends\": {\"early\": {"), r.records.size());   // the windows that exist have their ends as before
    // the rule off: nothing about taps in the export
    const auto plain = tapResult(false);
    const auto js2 = toJson(plain);
    Json j2(js2);
    CHECK_MSG(j2.document(), "invalid JSON near offset " + std::to_string(j2.i));
    CHECK(js2.find("\"tapRule\": false") != std::string::npos && js2.find("\"tap\":") == std::string::npos && js2.find("notMeasured") == std::string::npos);
    // the rule on but no mode known: nothing is a tap, the list of unmeasured releases is empty and says so
    auto none = r; none.tapSeqs.clear(); none.records = plain.records;
    const auto js3 = toJson(none);
    Json j3(js3);
    CHECK_MSG(j3.document(), "invalid JSON near offset " + std::to_string(j3.i));
    CHECK(js3.find("\"notMeasured\": [],") != std::string::npos && countOf(js3, "\"tap\": true") == 0);
}
TEST(the_csv_export_has_a_row_for_every_input_and_marks_the_releases_that_were_not_measured) {
    const auto r = tapResult();
    const auto csv = toCsv(r);
    std::vector<std::string> lines;
    for (size_t a = 0; a < csv.size();) { size_t b = csv.find('\n', a); if (b == std::string::npos) b = csv.size(); lines.push_back(csv.substr(a, b - a)); a = b + 1; }
    CHECK_EQ(lines.size(), r.inputs.size() + 1);                         // the header, and one row for every input: the unmeasured releases have one too
    if (lines.size() != r.inputs.size() + 1) return;
    const auto head = csvRow(lines[0]);
    CHECK_EQ(head.size(), size_t(29));
    auto col = [&](const char* n) { for (size_t k = 0; k < head.size(); k++) if (head[k] == n) return int(k); return -1; };
    const int cInput = col("input"), cTick = col("tick"), cEdge = col("edge"), cStatus = col("status"), cTap = col("tap"), cNote = col("note"), cHead = col("headline_ticks");
    CHECK(cInput == 0 && cTick == 1 && cEdge == 3 && cStatus == 4 && cHead == 5 && cTap == 26 && cNote == 27);
    for (size_t i = 0; i < r.inputs.size(); i++) {
        const auto f = csvRow(lines[i + 1]);
        const std::string what = "row of input " + std::to_string(i);
        CHECK_MSG(f.size() == size_t(29), what + " has " + std::to_string(f.size()) + " fields");
        if (f.size() != size_t(29)) continue;
        CHECK_MSG(f[size_t(cInput)] == std::to_string(i) && f[size_t(cTick)] == std::to_string(r.inputs[i].tick), what + " input / tick");
        CHECK_MSG(f[size_t(cEdge)] == (r.inputs[i].edge == Edge::Press ? "press" : "release"), what + " edge");
        CHECK_MSG(f[size_t(cTap)] == (r.isTap(r.inputs[i].seq) ? "1" : "0"), what + " tap column");
        const bool measured = r.find(uint32_t(i)) != nullptr;
        CHECK_MSG((f[size_t(cStatus)] == "not-measured") == !measured, what + " status " + f[size_t(cStatus)]);
        if (!measured) {
            CHECK_MSG(f[size_t(cNote)] == "tap mode: the release does nothing" && f[size_t(cHead)].empty(), what + " note / headline");
            for (int k = cHead; k < cTap; k++) CHECK_MSG(f[size_t(k)].empty(), what + " column " + std::to_string(k) + " should be empty");
        } else {
            CHECK_MSG(!f[size_t(cHead)].empty(), what + " headline");
        }
    }
    // the rule off: every input has its own record, the tap column is 0, and no row says not-measured
    const auto csv2 = toCsv(tapResult(false));
    CHECK(csv2.find("not-measured") == std::string::npos && countOf(csv2, "\n") == size_t(7));
    // a result with records but without an input list (hand-built) still exports: there is nothing to look up
    ResultStore bare;
    WindowRecord w; w.input = 3; w.tick = 10; w.seq = 7; w.status = Status::Exact; w.effective = w.raw = IntervalSet::fromPieces(std::vector<Interval>{Interval{0, 2}});
    bare.records.push_back(w);
    const auto csv3 = toCsv(bare);
    CHECK_EQ(countOf(csv3, "\n"), size_t(2));
}
