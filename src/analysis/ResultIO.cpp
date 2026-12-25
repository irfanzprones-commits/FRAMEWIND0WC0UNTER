#include "ResultIO.hpp"
#include "Search.hpp"   // nextActingInput

#include <charconv>
#include <cstdio>

#include "core/Util.hpp"

namespace gdfwr::fw {

namespace { constexpr int32_t kMaxPartnerShift = 10000; }   // far beyond anything the search can ask for (extendMax is at most 120, times the largest ratio)

// ---- binary ----------------------------------------------------------------------------------------------------------------------------------
namespace {

void putSet(gdfwr::ByteWriter& w, const IntervalSet& s) {
    w.u32(uint32_t(s.pieces().size()));
    for (const auto& p : s.pieces()) { w.i32(p.lo); w.i32(p.hi); }
}
bool getSet(gdfwr::ByteReader& r, IntervalSet& s) {
    const uint32_t n = r.count(8);
    std::vector<Interval> v;
    v.reserve(n);
    for (uint32_t i = 0; i < n; i++) {
        Interval p;
        p.lo = r.i32();
        p.hi = r.i32();
        if (!r.ok() || p.hi < p.lo) return false;
        if (!v.empty() && p.lo <= v.back().hi + 1) return false;   // pieces must be sorted, disjoint and not touching (that is what a canonical set is)
        v.push_back(p);
    }
    s = IntervalSet::fromPieces(std::move(v));
    return r.ok();
}
void putOptions(gdfwr::ByteWriter& w, const OptionsSnapshot& o, uint16_t format) {
    for (int v : {o.scanRange, o.extendMax, o.screenHorizon, o.rejoinTicks, o.confirmSmall, o.repeats, o.horizonPolicy, o.baselineReplays, o.canaryEvery}) w.i32(v);
    w.u8(o.pruneDead); w.u8(o.requireRealPlayback); w.u64(o.maxTrials);
    if (format >= 2) w.i32(o.windowModel);
    if (format >= 3) w.u8(o.tapRule);
    if (format >= 4) w.u8(o.waveRule);
    if (format >= 5) w.u8(o.waveLocal);
    if (format >= 6) w.u8(o.waveSize);
    if (format >= 7) { w.u8(o.desyncRule); w.i32(o.desyncRange); }
}
void getOptions(gdfwr::ByteReader& r, OptionsSnapshot& o, uint16_t format) {
    for (int* v : {&o.scanRange, &o.extendMax, &o.screenHorizon, &o.rejoinTicks, &o.confirmSmall, &o.repeats, &o.horizonPolicy, &o.baselineReplays, &o.canaryEvery}) *v = r.i32();
    o.pruneDead = r.u8() != 0; o.requireRealPlayback = r.u8() != 0; o.maxTrials = r.u64();
    o.windowModel = format >= 2 ? r.i32() : int(WindowModel::Strict);
    o.tapRule = format >= 3 && r.u8() != 0;
    o.waveRule = format >= 4 && r.u8() != 0;
    o.waveLocal = format >= 5 && r.u8() != 0;
    o.waveSize = format >= 6 && r.u8() != 0;
    if (format >= 7) { o.desyncRule = r.u8() != 0; o.desyncRange = r.i32(); }
}

}  // namespace

std::vector<uint8_t> serializeResult(const ResultStore& s, uint16_t format) {
    if (format < 1 || format > kResultFormat) format = kResultFormat;   // only the seven known layouts exist
    gdfwr::ByteWriter w;
    w.u16(format);
    const ResultHeader& h = s.header;
    for (const std::string* t : {&h.spec, &h.gameVersion, &h.loaderVersion, &h.modVersion}) w.str(*t);
    w.i64(h.levelId); w.str(h.levelName); w.u64(h.levelHash); w.u64(h.macroHash);
    w.i32(h.tps);
    for (const std::string* t : {&h.inputModel, &h.stepMode, &h.setup, &h.hashCoverage, &h.routeCoverage, &h.snapshotTier}) w.str(*t);
    w.i32(h.randomTriggers);
    w.i32(h.baselineReplays); w.i32(h.baselineEndTick); w.u64(h.baselineDigest); w.str(h.originalCheck); w.i32(h.originalTicksCompared); w.str(h.levelEndVia);
    putOptions(w, h.options, format);
    w.i64(h.startedUtc); w.i64(h.finishedUtc); w.u64(h.trials); w.u64(h.ticksSimulated); w.i32(h.canaries);

    w.u8(s.complete);
    w.str(s.abortCode); w.str(s.abortMessage);
    w.u32(uint32_t(s.notes.size()));
    for (const auto& n : s.notes) w.str(n);
    w.u32(uint32_t(s.inputs.size()));
    for (const auto& e : s.inputs) { w.i32(e.tick); w.u8(e.player); w.u8(uint8_t(e.edge)); w.u32(e.seq); }
    if (format >= 3) { w.u32(uint32_t(s.tapSeqs.size())); for (uint32_t q : s.tapSeqs) w.u32(q); }
    w.u32(uint32_t(s.records.size()));
    for (const auto& r : s.records) {
        w.u32(r.input); w.u8(r.player); w.u8(uint8_t(r.edge)); w.i32(r.tick); w.u32(r.seq); w.f32(r.progress);
        w.u8(uint8_t(r.status)); w.u8(uint8_t(r.limitEarly)); w.u8(uint8_t(r.limitLate)); w.u8(r.totalExact);
        putSet(w, r.effective);
        putSet(w, r.raw);
        w.u8(uint8_t(r.rawBasis)); w.i32(r.rawOrigin); w.i32(r.rangeLo); w.i32(r.rangeHi); w.i32(r.resolution);
        w.u8(r.toCompletion); w.i32(r.screenHorizon); w.u32(r.trials); w.u32(r.screenFalsePasses);
        if (format >= 2) { w.u8(r.linked); w.i32(r.partnerTick); }
        if (format >= 7) w.i32(r.desyncNextTick);
        w.str(r.note);
        w.u32(uint32_t(r.samples.size()));
        for (const auto& m : r.samples) {
            w.i32(m.tau); w.u8(uint8_t(m.verdict)); w.u8(uint8_t(m.proof)); w.i32(m.deathTick); w.i32(m.routeIndex); w.u8(m.flags);
            if (format >= 4) w.i32(m.partnerTau);
        }
        if (format >= 6) {
            w.u32(uint32_t(r.runs.size()));
            for (const auto& m : r.runs) { w.i32(m.tau); w.i32(m.partnerShift); w.u8(uint8_t(m.kind)); w.u8(uint8_t(m.verdict)); w.u8(uint8_t(m.proof)); w.i32(m.deathTick); }
        }
    }
    if (format >= 6) {
        const GridResult& g = s.grid;
        w.u32(uint32_t(g.inputs.size()));
        for (uint32_t i : g.inputs) w.u32(i);
        w.i32(g.range); w.u8(g.complete); w.str(g.note);
        w.u32(uint32_t(g.rows.size()));
        for (const auto& row : g.rows) { w.u8(row.skipped); w.u8(uint8_t(row.verdict)); w.i32(row.deathTick); }
    }
    return std::move(w.buf);
}

bool parseResult(const uint8_t* data, size_t size, ResultStore& out, std::string& err) {
    gdfwr::ByteReader r(data, size);
    auto bad = [&](const char* why) { err = why; return false; };
    const uint16_t format = r.u16();
    if (format < 1 || format > kResultFormat) return bad("unknown analysis format");
    ResultStore s;
    ResultHeader& h = s.header;
    for (std::string* t : {&h.spec, &h.gameVersion, &h.loaderVersion, &h.modVersion}) *t = r.str();
    h.levelId = r.i64(); h.levelName = r.str(); h.levelHash = r.u64(); h.macroHash = r.u64();
    h.tps = r.i32();
    for (std::string* t : {&h.inputModel, &h.stepMode, &h.setup, &h.hashCoverage, &h.routeCoverage, &h.snapshotTier}) *t = r.str();
    h.randomTriggers = r.i32();
    h.baselineReplays = r.i32(); h.baselineEndTick = r.i32(); h.baselineDigest = r.u64(); h.originalCheck = r.str(); h.originalTicksCompared = r.i32(); h.levelEndVia = r.str();
    getOptions(r, h.options, format);
    if (h.options.windowModel != int(WindowModel::Strict) && h.options.windowModel != int(WindowModel::Linked)) return bad("the analysis header has an impossible window model");
    h.startedUtc = r.i64(); h.finishedUtc = r.i64(); h.trials = r.u64(); h.ticksSimulated = r.u64(); h.canaries = r.i32();
    if (!r.ok()) return bad("the analysis header is truncated");

    s.complete = r.u8() != 0;
    s.abortCode = r.str(); s.abortMessage = r.str();
    const uint32_t nn = r.count(4);
    for (uint32_t i = 0; i < nn && r.ok(); i++) s.notes.push_back(r.str());
    const uint32_t ni = r.count(10);
    s.inputs.reserve(ni);
    for (uint32_t i = 0; i < ni && r.ok(); i++) {
        InputEvent e;
        e.tick = r.i32(); e.player = r.u8(); e.edge = Edge(r.u8()); e.seq = r.u32();
        if (e.player > 1 || (e.edge != Edge::Press && e.edge != Edge::Release)) return bad("an input has an impossible value");
        s.inputs.push_back(e);
    }
    if (format >= 3) {
        const uint32_t nt = r.count(4);
        for (uint32_t i = 0; i < nt && r.ok(); i++) {
            const uint32_t q = r.u32();
            const bool exists = std::any_of(s.inputs.begin(), s.inputs.end(), [q](const InputEvent& e) { return e.seq == q; });
            if (!exists || (!s.tapSeqs.empty() && q <= s.tapSeqs.back())) return bad("the list of tap inputs is not valid");   // ascending, no repeats, every one an input of the macro
            s.tapSeqs.push_back(q);
        }
        if (h.options.tapRule == false && !s.tapSeqs.empty()) return bad("tap inputs are listed although the tap rule was off");
    }
    if (h.options.waveRule && h.options.windowModel != int(WindowModel::Linked)) return bad("the wave rule is on although the window model is not linked");
    if (h.options.waveLocal && !h.options.waveRule) return bad("the local half tick is on although the wave rule is not");
    if (h.options.waveSize && !h.options.waveRule) return bad("the wave size is on although the wave rule is not");
    const uint32_t nr = r.count(60);
    s.records.reserve(nr);
    for (uint32_t i = 0; i < nr && r.ok(); i++) {
        WindowRecord w;
        w.input = r.u32(); w.player = r.u8(); w.edge = Edge(r.u8()); w.tick = r.i32(); w.seq = r.u32(); w.progress = r.f32();
        const uint8_t st = r.u8(), le = r.u8(), ll = r.u8();
        w.totalExact = r.u8() != 0;
        if (st > uint8_t(Status::Dead) || le > uint8_t(Limit::LevelEnd) || ll > uint8_t(Limit::LevelEnd)) return bad("a window has an impossible status");
        w.status = Status(st); w.limitEarly = Limit(le); w.limitLate = Limit(ll);
        if (!getSet(r, w.effective) || !getSet(r, w.raw)) return bad("a window is not a valid set of intervals");
        const uint8_t rb = r.u8();
        if (rb > uint8_t(RawBasis::Unresolved)) return bad("a window has an impossible raw basis");
        w.rawBasis = RawBasis(rb); w.rawOrigin = r.i32(); w.rangeLo = r.i32(); w.rangeHi = r.i32(); w.resolution = r.i32();
        w.toCompletion = r.u8() != 0; w.screenHorizon = r.i32(); w.trials = r.u32(); w.screenFalsePasses = r.u32();
        if (format >= 2) {
            w.linked = r.u8() != 0; w.partnerTick = r.i32();
            if (w.partnerTick < -1 || w.linked != (w.partnerTick >= 0)) return bad("a window has an impossible partner input");
        }
        if (format >= 7) {
            w.desyncNextTick = r.i32();
            if (w.desyncNextTick < -1) return bad("a window has an impossible desync input");
        }
        w.note = r.str();
        const uint32_t nm = r.count(15);
        w.samples.reserve(nm);
        for (uint32_t k = 0; k < nm && r.ok(); k++) {
            SampleRec m;
            m.tau = int16_t(r.i32());
            const uint8_t v = r.u8(), pf = r.u8();
            m.deathTick = r.i32(); m.routeIndex = r.i32(); m.flags = r.u8();
            if (format >= 4) {
                const int32_t pt = r.i32();
                if (pt != int32_t(kPartnerAsTau) && (pt < -kMaxPartnerShift || pt > kMaxPartnerShift)) return bad("a sample has an impossible partner offset");
                if (pt != int32_t(kPartnerAsTau) && pt == m.tau) return bad("a sample has an impossible partner offset");   // canonical: "the same as tau" has one spelling
                m.partnerTau = int16_t(pt);
            }
            if (v > uint8_t(Verdict::Invalid) || pf > uint8_t(PassProof::Completed)) return bad("a sample has an impossible value");
            m.verdict = Verdict(v); m.proof = PassProof(pf);
            w.samples.push_back(m);
        }
        if (format >= 6) {
            const uint32_t runs = r.count(15);
            w.runs.reserve(runs);
            for (uint32_t k = 0; k < runs && r.ok(); k++) {
                RunRec m;
                m.tau = r.i32(); m.partnerShift = r.i32();
                const uint8_t kind = r.u8(), v = r.u8(), pf = r.u8();
                m.deathTick = r.i32();
                if (kind > uint8_t(RunKind::Desync) || v > uint8_t(Verdict::Invalid) || pf > uint8_t(PassProof::Completed)) return bad("a run has an impossible value");
                if (m.tau < -kMaxPartnerShift || m.tau > kMaxPartnerShift || (m.partnerShift != kPartnerStayed && (m.partnerShift < -kMaxPartnerShift || m.partnerShift > kMaxPartnerShift)))
                    return bad("a run has an impossible offset");
                m.kind = RunKind(kind); m.verdict = Verdict(v); m.proof = PassProof(pf);
                w.runs.push_back(m);
            }
        }
        if (w.input >= s.inputs.size()) return bad("a window refers to an input that does not exist");
        s.records.push_back(std::move(w));
    }
    if (format >= 6) {
        GridResult& g = s.grid;
        const uint32_t clicks = r.count(4);
        if (clicks > uint32_t(kGridMaxInputs)) return bad("the grid test has too many clicks");
        for (uint32_t i = 0; i < clicks && r.ok(); i++) {
            const uint32_t x = r.u32();
            if (x >= s.inputs.size() || (!g.inputs.empty() && x <= g.inputs.back())) return bad("the clicks of the grid test are not valid");
            g.inputs.push_back(x);
        }
        g.range = r.i32(); g.complete = r.u8() != 0; g.note = r.str();
        if (g.range < 0 || g.range > kGridMaxRange) return bad("the grid test has an impossible range");
        const uint32_t rows = r.count(6);
        if (rows > g.planned()) return bad("the grid test has more rows than combinations");
        g.rows.reserve(rows);
        for (uint32_t i = 0; i < rows && r.ok(); i++) {
            GridRun row;
            row.skipped = r.u8() != 0;
            const uint8_t v = r.u8();
            row.deathTick = r.i32();
            if (v > uint8_t(Verdict::Invalid)) return bad("the grid test has an impossible value");
            row.verdict = Verdict(v);
            g.rows.push_back(row);
        }
    }
    if (!r.ok()) return bad("the analysis data is truncated");
    if (!r.atEnd()) return bad("there is unexpected data after the analysis");
    out = std::move(s);
    return true;
}

// ---- JSON / CSV -------------------------------------------------------------------------------------------------------------------------------
namespace {

std::string esc(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 2);
    o += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += char(c);
        }
    }
    o += '"';
    return o;
}
std::string hex(uint64_t v) { char b[24]; std::snprintf(b, sizeof b, "\"0x%016llx\"", (unsigned long long)v); return b; }
std::string num(double v) {   // locale independent, fixed 4 decimals
    char b[48];
    auto res = std::to_chars(b, b + sizeof b, v, std::chars_format::fixed, 4);
    return std::string(b, res.ptr);
}
std::string sets(const IntervalSet& s) {
    std::string o = "[";
    for (size_t i = 0; i < s.pieces().size(); i++) { if (i) o += ","; o += "[" + std::to_string(s.pieces()[i].lo) + "," + std::to_string(s.pieces()[i].hi) + "]"; }
    return o + "]";
}
const char* edgeName(Edge e) { return e == Edge::Press ? "press" : "release"; }
// How one side of a window ends: the first offset outside it and, for a death, when and how far after the moved input(s) it happened.
std::string blockerJson(const EdgeBlocker& b) {
    if (!b.tested) return "{\"tested\": false}";
    std::string o = "{\"tested\": true, \"tau\": " + std::to_string(b.tau) + ", \"verdict\": " + esc(verdictName(b.verdict));
    if (b.verdict == Verdict::Death && b.deathTick >= 0)
        o += ", \"deathTick\": " + std::to_string(b.deathTick) + ", \"ticksAfter\": " + std::to_string(b.ticksAfter) + ", \"later\": " + (b.later ? "true" : "false");
    return o + "}";
}
// CSV: three columns (verdict, death tick, ticks after the moved input(s)), each preceded by its comma; empty where it does not apply
std::string blockerCsv(const EdgeBlocker& b) {
    if (!b.tested) return ",,,";
    std::string o = std::string(",") + verdictName(b.verdict);
    if (b.verdict == Verdict::Death && b.deathTick >= 0) o += "," + std::to_string(b.deathTick) + "," + std::to_string(b.ticksAfter);
    else o += ",,";
    return o;
}

}  // namespace

std::string toJson(const ResultStore& s) {
    const ResultHeader& h = s.header;
    std::string o = "{\n";
    o += "  \"format\": " + esc(h.spec) + ",\n";
    o += "  \"game\": {\"version\": " + esc(h.gameVersion) + ", \"loader\": " + esc(h.loaderVersion) + ", \"mod\": " + esc(h.modVersion) + "},\n";
    o += "  \"level\": {\"id\": " + std::to_string(h.levelId) + ", \"name\": " + esc(h.levelName) + ", \"hash\": " + hex(h.levelHash) + ", \"macroHash\": " + hex(h.macroHash) + "},\n";
    o += "  \"tps\": " + std::to_string(h.tps) + ", \"inputModel\": " + esc(h.inputModel) + ", \"msAssume\": \"time warp 1\",\n";
    o += "  \"environment\": {\"stepMode\": " + esc(h.stepMode) + ", \"setup\": " + esc(h.setup) + ", \"hashCoverage\": " + esc(h.hashCoverage) +
         ", \"routeCoverage\": " + esc(h.routeCoverage) + ", \"snapshotTier\": " + esc(h.snapshotTier) + ", \"randomTriggers\": " + std::to_string(h.randomTriggers) + "},\n";
    o += "  \"baseline\": {\"replays\": " + std::to_string(h.baselineReplays) + ", \"endTick\": " + std::to_string(h.baselineEndTick) + ", \"digest\": " + hex(h.baselineDigest) +
         ", \"originalCheck\": " + esc(h.originalCheck) + ", \"ticksCompared\": " + std::to_string(h.originalTicksCompared) + ", \"levelEndVia\": " + esc(h.levelEndVia) + "},\n";
    const OptionsSnapshot& p = h.options;
    o += "  \"options\": {\"scanRange\": " + std::to_string(p.scanRange) + ", \"extendMax\": " + std::to_string(p.extendMax) + ", \"screenHorizon\": " + std::to_string(p.screenHorizon) +
         ", \"rejoinTicks\": " + std::to_string(p.rejoinTicks) + ", \"confirmSmall\": " + std::to_string(p.confirmSmall) + ", \"repeats\": " + std::to_string(p.repeats) +
         ", \"horizonPolicy\": " + std::to_string(p.horizonPolicy) + ", \"baselineReplays\": " + std::to_string(p.baselineReplays) + ", \"canaryEvery\": " + std::to_string(p.canaryEvery) +
         ", \"pruneDead\": " + (p.pruneDead ? "true" : "false") + ", \"requireRealPlayback\": " + (p.requireRealPlayback ? "true" : "false") + ", \"maxTrials\": " + std::to_string(p.maxTrials) +
         ", \"windowModel\": " + esc(windowModelName(WindowModel(p.windowModel))) + ", \"tapRule\": " + (p.tapRule ? "true" : "false") + ", \"waveRule\": " + (p.waveRule ? "true" : "false") + ", \"waveLocal\": " + (p.waveLocal ? "true" : "false") + ", \"waveSize\": " + (p.waveSize ? "true" : "false") + ", \"desyncRule\": " + (p.desyncRule ? "true" : "false") + ", \"desyncRange\": " + std::to_string(p.desyncRange) + "},\n";
    o += "  \"run\": {\"startedUtc\": " + std::to_string(h.startedUtc) + ", \"finishedUtc\": " + std::to_string(h.finishedUtc) + ", \"trials\": " + std::to_string(h.trials) +
         ", \"ticksSimulated\": " + std::to_string(h.ticksSimulated) + ", \"canaries\": " + std::to_string(h.canaries) + ", \"complete\": " + (s.complete ? "true" : "false") +
         ", \"abortCode\": " + esc(s.abortCode) + ", \"abortMessage\": " + esc(s.abortMessage) + "},\n";
    o += "  \"notes\": [";
    for (size_t i = 0; i < s.notes.size(); i++) { if (i) o += ", "; o += esc(s.notes[i]); }
    o += "],\n  \"inputs\": [\n";
    for (size_t i = 0; i < s.inputs.size(); i++) {
        const auto& e = s.inputs[i];
        o += "    {\"i\": " + std::to_string(i) + ", \"tick\": " + std::to_string(e.tick) + ", \"player\": " + std::to_string(e.player + 1) + ", \"edge\": \"" + edgeName(e.edge) + "\", \"seq\": " + std::to_string(e.seq) + (p.tapRule ? std::string(", \"tap\": ") + (s.isTap(e.seq) ? "true" : "false") : std::string()) + "}";
        o += i + 1 < s.inputs.size() ? ",\n" : "\n";
    }
    o += "  ],\n";
    if (p.tapRule) {   // the releases that were not measured, because the mode they were applied in ignores them
        o += "  \"notMeasured\": [";
        bool first = true;
        for (size_t i = 0; i < s.inputs.size(); i++) {
            const auto& e = s.inputs[i];
            if (e.edge != Edge::Release || !s.isTap(e.seq)) continue;
            if (std::any_of(s.records.begin(), s.records.end(), [i](const WindowRecord& w) { return w.input == i; })) continue;
            o += std::string(first ? "\n    " : ",\n    ") + "{\"input\": " + std::to_string(i) + ", \"tick\": " + std::to_string(e.tick) + ", \"player\": " + std::to_string(e.player + 1) +
                 ", \"edge\": \"release\", \"why\": \"tap mode: the release does nothing, so it is not measured\"}";
            first = false;
        }
        o += first ? "],\n" : "\n  ],\n";
    }
    o += "  \"windows\": [\n";
    for (size_t i = 0; i < s.records.size(); i++) {
        const WindowRecord& w = s.records[i];
        o += "    {\"input\": " + std::to_string(w.input) + ", \"tick\": " + std::to_string(w.tick) + ", \"player\": " + std::to_string(w.player + 1) + ", \"edge\": \"" + edgeName(w.edge) +
             "\", \"status\": " + esc(statusName(w.status)) + (p.tapRule ? std::string(", \"tap\": ") + (s.isTap(w.seq) ? "true" : "false") : std::string()) + ", \"limits\": {\"early\": " + esc(limitName(w.limitEarly)) + ", \"late\": " + esc(limitName(w.limitLate)) +
             "}, \"totalExact\": " + (w.totalExact ? "true" : "false") + ",\n";
        const int rawTicks = w.primaryRaw() ? w.primaryRaw()->ticks() : 0, effTicks = w.primaryEffective() ? w.primaryEffective()->ticks() : 0;
        o += "     \"raw\": {\"basis\": " + esc(rawBasisName(w.rawBasis)) + ", \"origin\": " + std::to_string(w.rawOrigin) + ", \"intervals\": " + sets(w.raw) + ", \"primaryTicks\": " + std::to_string(rawTicks) +
             ", \"primaryMs\": " + num(ticksToMs(rawTicks)) + ", \"totalTicks\": " + std::to_string(w.raw.totalTicks()) + "},\n";
        o += "     \"effective\": {\"intervals\": " + sets(w.effective) + ", \"primaryTicks\": " + std::to_string(effTicks) + ", \"primaryMs\": " + num(ticksToMs(effTicks)) +
             ", \"totalTicks\": " + std::to_string(w.effective.totalTicks()) + ", \"pieces\": " + std::to_string(w.effective.pieceCount()) + "},\n";
        o += std::string("     \"linked\": ") + (w.linked ? "true" : "false") + ", \"partnerTick\": " + std::to_string(w.partnerTick) + ", \"ends\": {\"early\": " +
             blockerJson(w.headlineBlockerEarly()) + ", \"late\": " + blockerJson(w.headlineBlockerLate()) + "},\n";
        o += "     \"headlineTicks\": " + std::to_string(w.headlineTicks()) + ", \"desyncTicks\": " + std::to_string(w.desyncTicks()) + ", \"desyncNextTick\": " + std::to_string(w.desyncNextTick) + ", \"range\": [" + std::to_string(w.rangeLo) + "," + std::to_string(w.rangeHi) + "], \"resolution\": " + std::to_string(w.resolution) +
             ", \"horizon\": " + esc(w.toCompletion ? "completion" : "screen:" + std::to_string(w.screenHorizon)) + ", \"trials\": " + std::to_string(w.trials) +
             ", \"screenFalsePasses\": " + std::to_string(w.screenFalsePasses) + ", \"note\": " + esc(w.note) + ",\n     \"samples\": [";
        for (size_t k = 0; k < w.samples.size(); k++) {
            const SampleRec& m = w.samples[k];
            if (k) o += ",";
            o += "{\"tau\":" + std::to_string(m.tau) + ",\"verdict\":\"" + verdictName(m.verdict) + "\"";
            if (m.verdict == Verdict::Pass) o += std::string(",\"proof\":\"") + proofName(m.proof) + "\"";
            if (m.verdict == Verdict::Death) o += ",\"deathTick\":" + std::to_string(m.deathTick);
            if (m.verdict == Verdict::Diverged) o += ",\"routeIndex\":" + std::to_string(m.routeIndex);
            if (m.partnerTau != kPartnerAsTau) o += ",\"partnerTau\":" + std::to_string(m.partnerTau);   // the wave rule moved the partner by its own offset
            if (m.flags & SampleFlag::ScreenFalsePass) o += ",\"screenFalsePass\":true";
            if (m.flags & SampleFlag::Desync) o += ",\"desync\":true";
            o += "}";
        }
        o += "],\n     \"runs\": [";
        for (size_t k = 0; k < w.runs.size(); k++) {
            const RunRec& m = w.runs[k];
            if (k) o += ",";
            o += "{\"tau\":" + std::to_string(m.tau) + ",\"partnerShift\":" + (m.partnerShift == kPartnerStayed ? std::string("null") : std::to_string(m.partnerShift)) +
                 ",\"kind\":\"" + runKindName(m.kind) + "\",\"verdict\":\"" + verdictName(m.verdict) + "\"";
            if (m.verdict == Verdict::Death) o += ",\"deathTick\":" + std::to_string(m.deathTick);
            o += "}";
        }
        o += "]}";
        o += i + 1 < s.records.size() ? ",\n" : "\n";
    }
    o += "  ]";
    if (s.grid.asked()) {
        const GridResult& g = s.grid;
        o += ",\n  \"grid\": {\"inputs\": [";
        for (size_t k = 0; k < g.inputs.size(); k++) o += (k ? "," : "") + std::to_string(g.inputs[k]);
        o += "], \"range\": " + std::to_string(g.range) + ", \"planned\": " + std::to_string(g.planned()) + ", \"done\": " + std::to_string(g.rows.size()) +
             ", \"complete\": " + (g.complete ? "true" : "false") + ", \"note\": " + esc(g.note) + "}";
    }
    o += "\n}\n";
    return o;
}

// v0.4.15: one row per run: the tick the click was moved to, the tick its partner was moved to, and what happened
std::string toRunsCsv(const ResultStore& s) {
    std::string o = "input,edge,tick,run_tick,partner_tick,partner_run_tick,kind,verdict,proof,death_tick\n";
    for (const auto& w : s.records) {
        int32_t partnerTick = -1;                       // the next input of the same player (also for a tap press, whose release only moves along once the press would pass it)
        const size_t acting = nextActingInput(s.inputs, w.input, s.tapSeqs);
        for (size_t j = size_t(w.input) + 1; j < s.inputs.size(); j++)
            if (s.inputs[j].player == w.player) { partnerTick = s.inputs[j].tick; break; }
        for (const auto& m : w.runs) {
            // a downstream survival check moves the next input that does something, which in a tap mode is not the next one in the list
            const bool desync = m.kind == RunKind::Desync || (m.kind == RunKind::Repeat && w.desyncNextTick >= 0 && std::any_of(w.samples.begin(), w.samples.end(), [&](const SampleRec& x) { return x.tau == m.tau && (x.flags & SampleFlag::Desync); }));
            const int32_t pt = !desync ? partnerTick : w.desyncNextTick >= 0 ? w.desyncNextTick : acting != kNoInput ? s.inputs[acting].tick : -1;
            const bool moved = m.partnerShift != kPartnerStayed && pt >= 0;
            o += std::to_string(w.input) + "," + edgeName(w.edge) + "," + std::to_string(w.tick) + "," + std::to_string(w.tick + m.tau) + "," +
                 (moved ? std::to_string(pt) + "," + std::to_string(pt + m.partnerShift) : std::string(",")) + "," + runKindName(m.kind) + "," + verdictName(m.verdict) + "," +
                 (m.verdict == Verdict::Pass ? proofName(m.proof) : "") + "," + (m.verdict == Verdict::Death ? std::to_string(m.deathTick) : std::string()) + "\n";
        }
    }
    return o;
}

std::string toGridCsv(const ResultStore& s) {
    const GridResult& g = s.grid;
    std::string o = "combination";
    for (uint32_t i : g.inputs) o += ",click_at_" + std::to_string(s.inputs[i].tick);
    o += ",verdict,death_tick\n";
    for (size_t k = 0; k < g.rows.size(); k++) {
        const GridRun& row = g.rows[k];
        const std::vector<int> off = gridOffsets(k, g.inputs.size(), g.range);
        o += std::to_string(k + 1);
        for (size_t j = 0; j < g.inputs.size(); j++) o += "," + std::to_string(s.inputs[g.inputs[j]].tick + off[j]);
        o += std::string(",") + (row.skipped ? "not-run" : verdictName(row.verdict)) + "," + (!row.skipped && row.verdict == Verdict::Death ? std::to_string(row.deathTick) : std::string()) + "\n";
    }
    return o;
}

static std::string csvField(const std::string& s) {
    if (s.find_first_of(",\"\n\r") == std::string::npos) return s;
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += "\"\""; else o += c; }
    return o + "\"";
}

std::string toCsv(const ResultStore& s) {
    std::string o = "input,tick,player,edge,status,headline_ticks,raw_basis,raw_origin,effective_ticks,pieces,limit_early,limit_late,range_lo,range_hi,horizon,trials,screen_false_passes,"
                    "linked,partner_tick,early_end,early_death_tick,early_ticks_after,late_end,late_death_tick,late_ticks_after,later_limit,tap,note,desync_ticks\n";
    size_t next = 0;                                   // the records are in input order: the releases that were not measured are put between them, so that every input has a row
    auto notMeasuredRows = [&](size_t upTo) {
        for (; next < upTo && next < s.inputs.size(); next++) {
            const auto& e = s.inputs[next];
            if (e.edge != Edge::Release || !s.isTap(e.seq)) continue;
            if (std::any_of(s.records.begin(), s.records.end(), [&](const WindowRecord& w) { return w.input == next; })) continue;
            o += std::to_string(next) + "," + std::to_string(e.tick) + "," + std::to_string(e.player + 1) + ",release,not-measured" + std::string(22, ',') + "1,tap mode: the release does nothing,0\n";
        }
    };
    for (const auto& w : s.records) {
        notMeasuredRows(w.input);
        next = std::max(next, size_t(w.input) + 1);
        const EdgeBlocker be = w.headlineBlockerEarly(), bl = w.headlineBlockerLate();
        o += std::to_string(w.input) + "," + std::to_string(w.tick) + "," + std::to_string(w.player + 1) + "," + edgeName(w.edge) + "," + statusName(w.status) + "," +
             std::to_string(w.headlineTicks()) + "," + rawBasisName(w.rawBasis) + "," + std::to_string(w.rawOrigin) + "," + std::to_string(w.effectiveTicks()) + "," +
             std::to_string(w.effective.pieceCount()) + "," + limitName(w.limitEarly) + "," + limitName(w.limitLate) + "," + std::to_string(w.rangeLo) + "," + std::to_string(w.rangeHi) + "," +
             (w.toCompletion ? "completion" : "screen") + "," + std::to_string(w.trials) + "," + std::to_string(w.screenFalsePasses) + "," +
             (w.linked ? "1" : "0") + "," + std::to_string(w.partnerTick) + blockerCsv(be) + blockerCsv(bl) + "," + ((be.later || bl.later) ? "1" : "0") + "," + (s.isTap(w.seq) ? "1" : "0") + "," + csvField(w.note) + "," + std::to_string(w.desyncTicks()) + "\n";
    }
    notMeasuredRows(s.inputs.size());
    return o;
}

}  // namespace gdfwr::fw
