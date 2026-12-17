#include "Probe.hpp"

#include <cmath>
#include <cstdio>

namespace gdfwr {
namespace {
std::string fmt(char const* f, int a) { char b[200]; std::snprintf(b, sizeof b, f, a); return b; }
std::string fmt2(char const* f, int a, int b2) { char b[240]; std::snprintf(b, sizeof b, f, a, b2); return b; }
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
    if (in.adoptedId > 0) {
        std::string nm;
        for (auto const& r : in.rows) if (r.id == in.adoptedId) nm = r.name;
        out.push_back("Set-up \"" + nm + "\" reproduces the real death. It is now used for the silent replay (saved; setting \"Use the silent set-up that matched the real game\"). Put the macro back and press Analyze again.");
    } else if (in.real.available && in.real.died && !in.rows.empty() && !probeMatchesReal(in.rows[0].macro, in.real)) {
        out.push_back("None of the " + fmt("%d", int(in.rows.size()) - 1) + " other set-ups that were tried reproduces the real death. Nothing was changed.");
    }
    if (!fileName.empty()) out.push_back("Everything the probe saw is in the file " + fileName + " (please send it).");
    return out;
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
    if (in.adoptedId > 0) {
        std::string nm;
        for (auto const& r : in.rows) if (r.id == in.adoptedId) nm = r.name;
        line(o, fmt("ADOPTED: set-up [%d] \"", in.adoptedId) + nm + "\" reproduces the real death and the set-up Analyze used does not. It is saved and used from the next analysis on.");
    } else if (in.real.available && in.real.died) {
        line(o, "Nothing adopted: " + std::string(!in.rows.empty() && probeMatchesReal(in.rows[0].macro, in.real) ? "the set-up Analyze uses already reproduces the real death." : "no set-up reproduced the real death."));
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
    return o;
}

}  // namespace gdfwr
