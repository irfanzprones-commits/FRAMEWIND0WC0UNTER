#include "Probe.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gdfwr {
namespace {
std::string fmt(char const* f, int a) { char b[200]; std::snprintf(b, sizeof b, f, a); return b; }
std::string fmt2(char const* f, int a, int b2) { char b[240]; std::snprintf(b, sizeof b, f, a, b2); return b; }
// the fields of two samples that differ by more than eps, in the order x, y, yVel: "y 145.2000 (real 146.4800), yVel -3.5940 (real -7.1880)"
std::string diffText(Sample const& a, Sample const& b, float eps) {
    std::string t;
    auto add = [&](char const* name, float x, float y) {
        if (!(std::fabs(x - y) <= eps)) {
            char buf[120];
            std::snprintf(buf, sizeof buf, "%s%s %.4f (real %.4f)", t.empty() ? "" : ", ", name, double(x), double(y));
            t += buf;
        }
    };
    add("x", a.x1, b.x1); add("y", a.y1, b.y1); add("yVel", a.vy1, b.vy1);
    add("x of player 2", a.x2, b.x2); add("y of player 2", a.y2, b.y2); add("yVel of player 2", a.vy2, b.vy2);
    return t;
}
}  // namespace

std::string probeRunText(ProbeRunResult const& r) {
    if (!r.ran) return "not run: " + (r.whyNot.empty() ? std::string("no reason given") : r.whyNot);
    std::string t;
    if (r.died) {
        t = fmt("died at tick %d", r.deathTick);
        if (r.loopTick >= 0 && r.loopTick != r.deathTick) t += fmt(" (step %d of the loop)", r.loopTick);
        if (!r.killerText.empty()) t += " (" + r.killerText + ")";
    } else {
        t = fmt("no death in %d ticks", r.ticks);
        if (r.reachedEnd) t += " (the level ended)";
    }
    if (r.ignoredAnticheat > 0) t += fmt(" [%d call(s) of the anti-cheat spike ignored]", r.ignoredAnticheat);
    return t;
}

bool probeMatchesReal(ProbeRunResult const& s, ProbeOracle const& real) {
    if (!real.available || !real.died) return false;
    if (!s.ran || !s.died) return false;
    if (s.deathTick != real.deathTick) return false;
    if (s.hasKiller && real.hasKiller) {
        if (s.killerId != real.killerId) return false;
        if (std::fabs(s.killerX - real.killerX) > 1.5f || std::fabs(s.killerY - real.killerY) > 1.5f) return false;
    }
    return true;
}

int chooseAdoptedVariant(std::vector<ProbeVariantRow> const& rows, ProbeOracle const& real) {
    if (!real.available || !real.died || rows.empty()) return 0;
    if (probeMatchesReal(rows[0].macro, real)) return 0;            // the set-up Analyze uses already reproduces the real death: nothing to change
    for (size_t i = 1; i < rows.size(); i++) {
        if (!rows[i].adoptable || rows[i].id <= 0) continue;
        if (probeMatchesReal(rows[i].macro, real)) return rows[i].id;
    }
    return 0;
}

// ---- v0.4.10: against the real playback, tick by tick ---------------------------------------------------------------------------------------------------
void probeTraceFill(ProbeTraceRow& row, std::vector<Sample> const& sim, TickSeries const& real, int horizon) {
    row.ticks = int(sim.size());
    row.compared = 0;
    row.firstOver = -1;
    row.overCount = 0;
    row.diff.clear();
    row.diagText.clear();
    if (sim.empty() || horizon < 0) return;
    row.diagText = diagCompareText(compareDiagnostics(sim, real, horizon));   // v0.4.11: not compared, only shown
    const size_t n = std::min(sim.size(), size_t(horizon) + 1);   // only the ticks up to the horizon take part
    std::vector<Sample> part(sim.begin(), sim.begin() + std::ptrdiff_t(n));
    TraceCompare c = compareSamples(part, real, kTraceEpsilon);
    if (!c.ok) return;
    row.compared = c.compared;
    row.firstOver = c.firstOver;
    row.overCount = c.overCount;
    if (c.firstOver >= 0) row.diff = diffText(c.simAt, c.realAt, kTraceEpsilon);
}

bool probeTraceEqual(ProbeTraceRow const& row, int horizon) {
    return row.ran && !row.died && row.compared > 0 && row.firstOver < 0 && row.ticks > horizon;
}

int chooseAdoptedByTrace(ProbeTraceInfo const& t) {
    if (!t.done || t.rows.empty() || t.baseFirstOver < 0) return 0;   // nothing was compared, or the set-up Analyze used has no difference: nothing to change
    for (size_t i = 1; i < t.rows.size(); i++) {
        auto const& r = t.rows[i];
        if (!r.adoptable || r.id <= 0) continue;
        if (probeTraceEqual(r, t.horizon)) return r.id;
    }
    return 0;
}

std::string probeTraceRowText(ProbeTraceRow const& r, int horizon) {
    if (!r.ran) return "not run: " + (r.whyNot.empty() ? std::string("no reason given") : r.whyNot);
    std::string t;
    if (r.compared <= 0) {
        t = "no tick could be compared";
    } else if (r.firstOver >= 0) {
        t = fmt("first difference at tick %d", r.firstOver);
        if (!r.diff.empty()) t += ": " + r.diff;
        t += fmt2("; %d of %d compared ticks differ", r.overCount, r.compared);
    } else {
        t = fmt("no difference at any of the %d compared ticks", r.compared);
    }
    if (r.died) {
        t += fmt(". The silent run DIED at tick %d", r.deathTick);
        if (!r.killerText.empty()) t += " (" + r.killerText + ")";
    } else if (r.ended) {
        t += fmt(". The level ended in the silent run (%d ticks)", r.ticks);
    }
    if (!r.stopNote.empty()) t += ". " + r.stopNote;
    if (probeTraceEqual(r, horizon)) t += fmt("  -> EQUAL to the real playback at every tick up to %d", horizon);
    if (!r.diagText.empty()) t += ".\n    not compared (shown to find a cause): " + r.diagText;   // v0.4.11
    return t;
}

std::string probeShapeText(std::vector<uint8_t> const& shape) {
    if (shape.empty()) return "one update() call per tick (no display frames of more than one tick were recorded)";
    int count[kMaxFrameTicks + 1] = {};
    for (uint8_t g : shape) if (g >= 1 && g <= kMaxFrameTicks) count[g]++;
    std::string t;
    int best = 1;
    for (int g = 1; g <= kMaxFrameTicks; g++) if (count[g] > count[best]) best = g;
    t = fmt2("%d ticks per frame (%d frames)", best, count[best]);
    std::string other;
    for (int g = 1; g <= kMaxFrameTicks; g++)
        if (g != best && count[g] > 0) other += (other.empty() ? "" : ", ") + fmt2("%d x %d", count[g], g);
    if (!other.empty()) t += "; other frames: " + other + " ticks";
    return t;
}

namespace {
void line(std::string& o, std::string const& s) { o += s; o += '\n'; }
}  // namespace

std::vector<std::string> probeSummaryLines(ProbeReportInput const& in, std::string const& fileName) {
    std::vector<std::string> out;
    if (in.real.available && in.real.died) {
        out.push_back(fmt("The REAL game: your last Replay of this macro died at tick %d.", in.real.deathTick) + (in.real.killerText.empty() ? std::string() : " " + in.real.killerText));
    } else if (in.real.available) {
        out.push_back("The real game: " + (in.real.note.empty() ? std::string("the last Replay of this macro did not end in a death") : in.real.note) + ".");
    } else {
        out.push_back("The real game: " + (in.real.note.empty() ? std::string("no Replay of this macro was recorded") : in.real.note) + ".");
    }
    if (!in.rows.empty()) {
        out.push_back("The silent replay of the same macro, set-up \"" + in.rows[0].name + "\": " + probeRunText(in.rows[0].macro) + ".");
        if (in.real.available && in.real.died) {
            out.push_back(probeMatchesReal(in.rows[0].macro, in.real) ? "It REPRODUCES the real death." : "It does NOT reproduce the real death: the silent replay is not following the real game here.");
        }
    }
    if (in.adoptedId > 0 && in.adoptedByTrace) {
        std::string nm;
        for (auto const& r : in.trace.rows) if (r.id == in.adoptedId) nm = r.name;
        out.push_back("Set-up \"" + nm + "\" equals the real playback at every tick up to " + std::to_string(in.trace.horizon) +
                      ", the set-up Analyze used does not. It is now used for the silent replay (saved; setting \"Use the silent set-up that matched the real game\"). Press Analyze again: the baseline check still compares the whole macro.");
    } else if (in.adoptedId > 0) {
        std::string nm;
        for (auto const& r : in.rows) if (r.id == in.adoptedId) nm = r.name;
        out.push_back("Set-up \"" + nm + "\" reproduces the real death. It is now used for the silent replay (saved; setting \"Use the silent set-up that matched the real game\"). Put the macro back and press Analyze again.");
    } else if (in.real.available && in.real.died && !in.rows.empty() && !probeMatchesReal(in.rows[0].macro, in.real)) {
        out.push_back("None of the " + fmt("%d", int(in.rows.size()) - 1) + " other set-ups that were tried reproduces the real death. Nothing was changed.");
    }
    // v0.4.10: against a real playback that finished the level
    if (in.trace.done && !in.trace.rows.empty()) {
        auto const& T = in.trace;
        auto const& r0 = T.rows[0];
        if (!r0.ran) {
            out.push_back("Tick by tick against the real playback: the set-up Analyze uses could not be run (" + r0.whyNot + ").");
        } else if (r0.firstOver < 0) {
            out.push_back("Tick by tick against the real playback (it finished the level): the silent replay of the first try (one update() call per tick) is equal at every one of the " + std::to_string(r0.compared) + " compared ticks.");
        } else {
            out.push_back("Tick by tick against the real playback (it finished the level): the silent replay of the first try (one update() call per tick) first differs at tick " + std::to_string(r0.firstOver) +
                          (r0.diff.empty() ? std::string() : " (" + r0.diff + ")") + ".");
            std::string eq;
            int tried = 0;
            for (size_t i = 1; i < T.rows.size(); i++) {
                if (!T.rows[i].ran) continue;
                tried++;
                if (probeTraceEqual(T.rows[i], T.horizon)) eq += (eq.empty() ? "" : "; ") + std::string("[") + std::to_string(T.rows[i].id) + "] " + T.rows[i].name;
            }
            if (!eq.empty()) out.push_back("Equal to the real playback at every tick up to " + std::to_string(T.horizon) + ": " + eq + ".");
            else out.push_back("None of the " + std::to_string(tried) + " other set-ups that were run equals the real playback at every tick up to " + std::to_string(T.horizon) + ".");
        }
    } else if (!in.trace.done && !in.trace.why.empty()) {
        out.push_back("Not compared tick by tick with the real playback: " + in.trace.why + ".");
    }
    if (in.trace.done) {   // v0.4.11: the real recording has to hold the tick of the first difference to say what the real game does there
        const std::string next = probeNextStepLine(in.trace.baseFirstOver, in.realFocusFrom, in.realFocusTo);
        if (!next.empty()) out.push_back(next);
    }
    if (!fileName.empty()) out.push_back("Everything the probe saw is in the file " + fileName + " (please send it).");
    return out;
}

std::string probeNextStepLine(int at, int realFrom, int realTo) {
    if (at < 0) return {};
    if (realTo >= realFrom && realTo >= 0 && at >= realFrom && at <= realTo) return {};
    return "To see what the REAL game does at tick " + std::to_string(at) + ": press Replay once (it is recorded around that tick; the tick is remembered for this level), then press Analyze again and send the new files.";
}

std::string renderProbeReport(ProbeReportInput const& in) {
    std::string o;
    line(o, "GDFWR probe report");
    line(o, "mod " + in.modVersion + ", game " + in.gameVersion + ", level \"" + in.levelName + "\" (id " + std::to_string(in.levelId) + ")");
    line(o, "This file is a MEASUREMENT. It does not change any number of a result by itself.");
    line(o, "");
    line(o, "== The macro ==");
    line(o, in.macroText.empty() ? std::string("(no inputs)") : in.macroText);
    if (in.firstInputTick >= 0) line(o, fmt("First input at tick %d.", in.firstInputTick));
    line(o, "Silent set-up used by Analyze: " + in.setup);
    if (in.alreadyAdoptedId > 0) line(o, fmt("A silent set-up adopted earlier (variant %d) was in use for this analysis.", in.alreadyAdoptedId));
    line(o, "");
    line(o, "== What the real game did ==");
    if (in.real.available && in.real.died) {
        line(o, fmt("The last Replay of this macro DIED at tick %d.", in.real.deathTick));
        if (!in.real.killerText.empty()) line(o, in.real.killerText);
    } else {
        line(o, in.real.note.empty() ? std::string("No usable real playback of this macro (it has to end in a death to be an oracle).") : in.real.note);
    }
    if (!in.modsText.empty()) {   // v0.4.11
        std::string m = in.modsText;
        while (!m.empty() && (m.back() == '\n' || m.back() == '\r')) m.pop_back();
        line(o, "");
        line(o, "== Mods in this game ==");
        line(o, m);
    }
    line(o, "");
    line(o, "== The silent replay in different set-ups (the same macro, and no input at all) ==");
    line(o, fmt("Each run goes up to tick %d.", in.horizon));
    line(o, "A set-up \"reproduces\" the real death when it dies at the same tick (the tick the game is in when destroyPlayer is called) on the same object.");
    for (auto const& r : in.rows) {
        line(o, "");
        line(o, fmt("[%d] ", r.id) + r.name + (r.adoptable ? "" : "  (measurement only)"));
        line(o, "    macro:    " + probeRunText(r.macro));
        if (in.real.available && in.real.died) line(o, std::string("              -> ") + (probeMatchesReal(r.macro, in.real) ? "REPRODUCES the real death" : "does not reproduce the real death"));
        line(o, "    no input: " + probeRunText(r.noClick));
    }
    line(o, "");
    if (in.adoptedId > 0 && !in.adoptedByTrace) {
        std::string nm;
        for (auto const& r : in.rows) if (r.id == in.adoptedId) nm = r.name;
        line(o, fmt("ADOPTED: set-up [%d] \"", in.adoptedId) + nm + "\" reproduces the real death and the set-up Analyze used does not. It is saved and used from the next analysis on.");
    } else if (in.real.available && in.real.died) {
        line(o, "Nothing adopted: " + std::string(!in.rows.empty() && probeMatchesReal(in.rows[0].macro, in.real) ? "the set-up Analyze uses already reproduces the real death." : "no set-up reproduced the real death."));
    }
    // v0.4.10: the same macro, tick by tick, against a real playback that finished the level
    if (in.trace.done || !in.trace.why.empty()) {
        auto const& T = in.trace;
        line(o, "");
        line(o, "== The silent replay against the real playback, tick by tick ==");
        if (!T.done) {
            line(o, "Not made: " + T.why + ".");
        } else {
            line(o, fmt2("The last Replay of this macro FINISHED the level: %d ticks with data, the last is tick %d.", T.realTicks, T.realLast) + " Its display frames: " + T.shapeText + ".");
            line(o, "Each run below is the macro in one set-up, compared with that playback at every tick (x, y and yVel of both players must agree within 0.001; the state at the START of the tick, before its input).");
            line(o, fmt("[0] was run up to tick %d, ", T.rowZeroCap) + fmt("the others up to tick %d (60 ticks after the first difference of [0], or the end of the playback).", T.horizon));
            line(o, "[14], [15], [17], [18], [19] and [21] step in the display frames of the real playback (one update() call per group of ticks, the inputs applied from inside the game's loop): that is what Analyze does when it tries the baseline a second time.");
            for (auto const& r : T.rows) {
                line(o, "");
                line(o, fmt("[%d] ", r.id) + r.name + (r.adoptable || r.id == 0 ? "" : "  (measurement only)"));   // [0] is the set-up Analyze used: neither adopted nor a measurement
                line(o, "    " + probeTraceRowText(r, r.id == 0 ? T.rowZeroCap : T.horizon));
            }
            line(o, "");
            if (in.adoptedId > 0 && in.adoptedByTrace) {
                std::string nm;
                for (auto const& r : T.rows) if (r.id == in.adoptedId) nm = r.name;
                line(o, fmt("ADOPTED: set-up [%d] \"", in.adoptedId) + nm + "\" equals the real playback at every tick up to " + std::to_string(T.horizon) + " and the set-up Analyze used does not. It is saved and used from the next analysis on (the baseline check still compares the whole macro).");
            } else if (!T.rows.empty() && T.rows[0].ran && T.rows[0].firstOver >= 0) {
                line(o, "Nothing adopted: no set-up of the replay with one update() call per tick (1-11) equals the real playback up to the horizon. (14 and 15 are measurements: display frames are not a set-up that is saved.)");
            }
        }
    }
    for (auto const& n : in.notes) line(o, n);
    line(o, "");
    line(o, fmt2("== Per-tick dump, ticks %d to %d ==", in.windowFrom, in.windowTo));
    line(o, "How to read it. A \"T<n>\" line is the state at the START of tick n (before its input and its step): clk = the game's level clock in ticks, half / last = how the game");
    line(o, "called processCommands (REAL only), p1 = the player's position, yv = its vertical speed, gnd / dead, rect = the player's hit box; then the layer's flags and counters");
    line(o, "(the game's names without \"m_\"; \"x.n\" = the size of a list) and the game's three object lists: hz = hazard collision list, ac = active objects, so = solid collision");
    line(o, "list (n = how many entries, x = the range of their x). The lists hold what the game's collision code will look at in this tick: they were filled by the step before.");
    line(o, "Every \"o\" line under it is an object near the player, hazards first: id, ty = type (2 = hazard), pos, rect = its hit box as the game holds it, the section indices,");
    line(o, "fl = flags (A activated, D / d disabled, G group-disabled, N no-touch, H hidden, I invisible, P passable, S should-deactivate, K skip-culling, U uses its object rect,");
    line(o, "X extended collision, R rect dirty), hz / ac / so = 1 when that list holds the object, sec / ne = the cell (x,y) of the game's section grids that holds it (none = no cell).");
    line(o, "What to compare between REAL and SILENT: the line of the spike that kills (the one marked KILLER in the death block): is it in hz at the same ticks, with the same rect and flags?");
    line(o, "");
    line(o, "---- REAL playback ----");
    line(o, in.realDump.empty() ? std::string("(nothing was recorded: play this macro with Replay, with this build, and press Analyze again)") : in.realDump);
    line(o, "---- SILENT replay (the set-up Analyze uses) ----");
    line(o, in.silentDump.empty() ? std::string("(nothing was recorded)") : in.silentDump);
    // v0.4.10: around the first difference from the real playback
    if (!in.silentFocusDump.empty() || !in.silentFrameDump.empty()) {
        line(o, "");
        if (in.realFocusTo >= in.realFocusFrom && in.realFocusTo >= 0) line(o, fmt2("The real recording has a second window, ticks %d to %d (look for it in the REAL block above: \"focus window\").", in.realFocusFrom, in.realFocusTo));
        else line(o, "The real playback was NOT recorded around those ticks. To compare, set \"Probe: also record around tick\" to the tick below (or press Replay once more: the next recording takes the tick of this refusal by itself) and press Analyze again.");
    }
    if (!in.silentFocusDump.empty()) {
        line(o, fmt("---- SILENT replay, one update() call per tick, around tick %d (the first difference from the real playback) ----", in.silentFocusTick));
        line(o, in.silentFocusDump);
    }
    if (!in.silentFrameDump.empty()) {
        line(o, fmt("---- SILENT replay, display frames of the real playback: the state at the START of each frame, around tick %d (the first difference of that run) ----", in.silentFrameTick));
        line(o, in.silentFrameDump);
    }
    return o;
}

}  // namespace gdfwr
