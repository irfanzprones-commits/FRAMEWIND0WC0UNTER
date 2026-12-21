// v0.4.4 (probe), game side. WHY does the silent replay not die where the real game does?
//
// Everything here is MEASUREMENT: it reads the game, it writes text, and it never changes what a result says. The one thing it can change is the SET-UP of the
// silent replay (State::cfg), and only when a set-up made the silent replay die where a REAL playback of the same macro died (core/Probe.hpp decides that, with
// plain numbers, in tests). Every member of the game that is read here is an OPTIONAL binding (a generic lambda + `requires`): an SDK that lacks one compiles
// to "not available", never to an error, and the report says which members it could read (probeMembersLine).
#pragma once
#include <string>
#include <vector>

#include "State.hpp"
#include "analysis/Types.hpp"
#include "core/Probe.hpp"

namespace gdfwr::game {

// ---- the text of one state of the game's collision machinery -------------------------------------------------------------------------------
// One block: a header line (tick, tag, the player, the flags and counters of the layer) and one line per object near the player (hazards first).
// `half` / `last` are the flags of the processCommands call the block belongs to.
// `wide` (v0.4.10): the focus form, up to 24 objects, portals / pads / rings before plain blocks.
void probeDumpTick(PlayLayer* pl, int tick, char const* tag, bool half, bool last, std::string& out, bool wide = false);
// The same, at the moment destroyPlayer is called; the object that was passed to it is always listed.
void probeDumpDeath(PlayLayer* pl, PlayerObject* player, GameObject* obj, int tick, char const* tag, std::string& out);
// Which of the optional members this game / SDK has (one line), so the report says what it could NOT read.
std::string probeMembersLine();
// v0.4.11: the mods loaded in this game, and the hooks of the other ones on the game's own classes (text for the report; "" never: one line at least).
std::string probeModsText();

// ---- the recorder of the REAL playback (Jobs.cpp / Hooks.cpp) --------------------------------------------------------------------------------
void probeRealArm();                                                         // startReplay: arm it (setting "probe-enabled") for the macro that is played
void probeRealTick(PlayLayer* pl, int tick, bool half, bool last);           // replayPre: the state at the START of a tick, before its inputs
void probeRealDeath(PlayLayer* pl, PlayerObject* player, GameObject* obj);   // the destroyPlayer hook, real playback only (the anti-cheat spike is not a death)
void probeRealDisarm();                                                      // stopReplay: the text stays

// ---- Analyze's probe ----------------------------------------------------------------------------------------------------------------------
// The silent set-ups that are tried. Id 0 is the set-up Analyze really uses. Ids 12 and 13 are measurements only (the inputs are applied by the game's own loop).
// v0.4.10: ids 14 and 15 (display frames of the real playback, without / with sections + active list + visibility) exist only in the comparison with a real playback that finished the
// level (gdfwr::kProbeTraceVariantCount ids in all); they are measurements as well and never adopted.
inline constexpr int kProbeVariantCount = 14;
char const* probeVariantName(int id);
bool probeVariantAdoptable(int id);
SilentCfg probeVariantCfg(int id, SilentCfg const& base);   // the set-up of a variant (the base with the variant's switches)

// The silent set-up that earlier probes adopted for this level (0 = none). Applied by GameLock; reversible by the setting "silent-use-adopted".
int probeAdoptedFor(int64_t levelId);
void probeSetAdopted(int64_t levelId, int id);
// v0.4.11: the tick at which the silent replay first left the real playback in a refused analysis of this level (0 = none): the next Replay records a window around it, also after a restart.
int probeFocusFor(int64_t levelId);
void probeSetFocus(int64_t levelId, int tick);

struct ProbeResult {
    bool ran = false;
    std::string whyNot;                       // when !ran
    gdfwr::ProbeReportInput report;
    std::string fileName;                     // the report file ("" = it could not be written; see fileError)
    std::string fileError;
    std::vector<std::string> lines;           // for the popup / the result screen
    int adoptedId = 0;                        // chosen now (0 = none)
};
// Runs the silent replay of `inputs` (and of no input at all) in every set-up, compares with the last real playback (State::trace) and writes the report file.
// The game lock must be held (State::sim.active). `baseCfg` is the set-up of this analysis; it is put back before the function returns.
// v0.4.10: compareTrace = the baseline was refused against a real playback that FINISHED the level: the macro is then also run in every set-up (and in the display frames of that
// playback) and compared with it tick by tick (core/Probe.hpp ProbeTraceInfo); the no-input runs are left out in that case.
ProbeResult runProbe(PlayLayer* pl, std::vector<gdfwr::fw::InputEvent> const& inputs, gdfwr::GdfwrFile const& file, SilentCfg const& baseCfg, std::string const& setupText,
                     bool compareTrace = false);

}  // namespace gdfwr::game
