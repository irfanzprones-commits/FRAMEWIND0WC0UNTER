// v0.4.4 (probe), game side. See Probe.hpp. Everything that decides something is in core/Probe.cpp (plain C++, tested); this file only reads the game, runs the
// silent replay in the probe's set-ups and writes text.
//
// EVERY member of the game that is read here is optional: it is reached through a generic lambda and `requires`, so a game / SDK without it compiles to "not
// available" (the dump says so, see probeMembersLine) and never to an error. A member that exists but means something else than it is named after shows up in the
// dump as a number that makes no sense; nothing decides on those numbers.
#include "Probe.hpp"
#include "Hidden.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <type_traits>
#include <vector>

#include "Bridge.hpp"
#include "core/FileIO.hpp"
#include "core/Original.hpp"
#include "core/Util.hpp"

using namespace geode::prelude;

namespace gdfwr::game {
namespace {

constexpr long kMaxList = 20000;          // never read more entries than this from one list of the game
constexpr long kMaxGridVisits = 600000;   // nor more than this many objects of the section grids in one dump
constexpr size_t kMaxText = 600000;       // the real playback's recorder stops writing its window at this size (the death block is always written); v0.4.10: 230000 -> 300000 for the focus window
constexpr size_t kRingSize = 16;          // dumps kept for a death that is outside the window
constexpr int kMaxObjLines = 14;          // objects listed per dump
constexpr int kFocusLines = 24;           // v0.4.10: ... in the focus window (portals, pads and rings come before the plain blocks there, see dumpState)
constexpr int kFocusBefore = 5, kFocusAfter = 6;   // v0.4.10: the focus window is the ticks tick - 5 .. tick + 6
constexpr float kNearX = 45.f, kNearY = 60.f;
constexpr int kTypeSolid = 0, kTypeHazard = 2, kTypeDecoration = 7;   // GameObjectType::Hazard / ::Decoration (numbers: the enum itself is not needed)

#define PR_APPEND(o, ...) do { char b_[420]; std::snprintf(b_, sizeof b_, __VA_ARGS__); (o) += b_; } while (0)

// " name=value" for any value a member can have: bool, number, enum, pointer (set / null), or a container (its size).
template <class T>
void putVal(std::string& o, char const* name, T const& v) {
    char b[120];
    if constexpr (std::is_same_v<std::remove_cv_t<T>, bool>) std::snprintf(b, sizeof b, " %s=%d", name, v ? 1 : 0);
    else if constexpr (std::is_enum_v<T>) std::snprintf(b, sizeof b, " %s=%lld", name, static_cast<long long>(v));
    else if constexpr (std::is_integral_v<T>) std::snprintf(b, sizeof b, " %s=%lld", name, static_cast<long long>(v));
    else if constexpr (std::is_floating_point_v<T>) std::snprintf(b, sizeof b, " %s=%.4f", name, static_cast<double>(v));
    else if constexpr (std::is_pointer_v<T>) std::snprintf(b, sizeof b, " %s=%s", name, v ? "set" : "null");
    else if constexpr (requires { v.size(); }) std::snprintf(b, sizeof b, " %s.n=%lld", name, static_cast<long long>(v.size()));
    else std::snprintf(b, sizeof b, " %s=?", name);
    o += b;
}
// An optional member: written when the game has it, nothing when it does not. `member` is the full name (m_xxx); the dump shows it without the m_.
#define PR_OPT(o, l, member) do { if constexpr (requires { (l)->member; }) putVal(o, #member + 2, (l)->member); } while (0)
// An optional flag: its letter goes into the string when the member exists and is set.
#define PR_FLAG(f, g, member, ch) do { if constexpr (requires { (g)->member; }) { if ((g)->member) (f) += (ch); } } while (0)

// ---- the game's lists --------------------------------------------------------------------------------------------------------------------
// Copies the entries of one of the game's object lists (a vector, with the count the game keeps beside it when it has one). false = this list is not readable.
template <class L>
bool gatherList(std::vector<GameObject*>& out, L const& list, long cnt) {
    if constexpr (requires { static_cast<GameObject*>(list[0]); }) {
        long n = cnt;
        if constexpr (requires { list.size(); }) n = n < 0 ? static_cast<long>(list.size()) : std::min<long>(n, static_cast<long>(list.size()));
        if (n < 0) return false;                      // an array of unknown length is never read
        n = std::min(n, kMaxList);
        out.reserve(static_cast<size_t>(n));
        for (long i = 0; i < n; i++)
            if (auto* o = static_cast<GameObject*>(list[static_cast<size_t>(i)])) out.push_back(o);
        return true;
    } else {
        return false;
    }
}

struct LayerLists {
    bool haveHz = false, haveSo = false, haveAc = false;
    std::vector<GameObject*> hz, so, ac;   // hazard collision list, solid collision list, active objects (the first <count> entries of each)
};

LayerLists gatherLayer(PlayLayer* pl) {
    LayerLists L;
    [&](auto* l) {
        if constexpr (requires { l->m_hazardCollisionObjects; }) {
            long cnt = -1;
            if constexpr (requires { static_cast<long>(l->m_hazardCollisionObjectsCount); }) cnt = static_cast<long>(l->m_hazardCollisionObjectsCount);
            L.haveHz = gatherList(L.hz, l->m_hazardCollisionObjects, cnt);
        }
        if constexpr (requires { l->m_solidCollisionObjects; }) {
            long cnt = -1;
            if constexpr (requires { static_cast<long>(l->m_solidCollisionObjectsCount); }) cnt = static_cast<long>(l->m_solidCollisionObjectsCount);
            L.haveSo = gatherList(L.so, l->m_solidCollisionObjects, cnt);
        }
        if constexpr (requires { l->m_activeObjects; }) {
            long cnt = -1;
            if constexpr (requires { static_cast<long>(l->m_activeObjectsCount); }) cnt = static_cast<long>(l->m_activeObjectsCount);
            L.haveAc = gatherList(L.ac, l->m_activeObjects, cnt);
        }
    }(pl);
    return L;
}

// A section grid of the game: grid[x][y] is a list of objects (m_sections, m_nonEffectObjects), with the number of valid entries of every list in `sizes`.
struct Cell { GameObject* o; int x, y; };

template <class G, class Z>
bool scanGrid(std::vector<Cell>& out, G const& grid, Z const& sizes, std::vector<GameObject*> const& want) {
    if constexpr (requires { grid.size(); grid[0]->size(); (*grid[0])[0]->size(); static_cast<GameObject*>((*(*grid[0])[0])[0]); }) {
        long visits = 0;
        for (size_t x = 0; x < grid.size(); x++) {
            auto* col = grid[x];
            if (!col) continue;
            for (size_t y = 0; y < col->size(); y++) {
                auto* cell = (*col)[y];
                if (!cell) continue;
                long n = static_cast<long>(cell->size());
                if constexpr (requires { sizes.size(); sizes[0]->size(); static_cast<long>((*sizes[0])[0]); }) {
                    if (x < sizes.size() && sizes[x] && y < sizes[x]->size()) n = std::min<long>(n, static_cast<long>((*sizes[x])[y]));
                }
                for (long i = 0; i < n; i++) {
                    if (++visits > kMaxGridVisits) return true;
                    GameObject* o = static_cast<GameObject*>((*cell)[static_cast<size_t>(i)]);
                    if (o && std::find(want.begin(), want.end(), o) != want.end()) out.push_back({o, int(x), int(y)});
                }
            }
        }
        return true;
    } else {
        return false;
    }
}

struct Grids {
    bool haveSec = false, haveNe = false;
    std::vector<Cell> sec, ne;   // where the listed objects sit in m_sections / m_nonEffectObjects
};

Grids scanGrids(PlayLayer* pl, std::vector<GameObject*> const& want) {
    Grids G;
    if (want.empty()) return G;
    [&](auto* l) {
        if constexpr (requires { l->m_sections; }) {
            if constexpr (requires { l->m_sectionSizes; }) G.haveSec = scanGrid(G.sec, l->m_sections, l->m_sectionSizes, want);
            else G.haveSec = scanGrid(G.sec, l->m_sections, 0, want);
        }
        if constexpr (requires { l->m_nonEffectObjects; }) {
            if constexpr (requires { l->m_nonEffectObjectsSizes; }) G.haveNe = scanGrid(G.ne, l->m_nonEffectObjects, l->m_nonEffectObjectsSizes, want);
            else G.haveNe = scanGrid(G.ne, l->m_nonEffectObjects, 0, want);
        }
    }(pl);
    return G;
}

void listSummary(std::string& o, char const* name, bool have, std::vector<GameObject*> const& v) {
    if (!have) { PR_APPEND(o, " %s=n/a", name); return; }
    float lo = 0.f, hi = 0.f;
    bool first = true;
    for (auto* g : v) {
        const float x = g->getPositionX();
        if (first) { lo = hi = x; first = false; } else { lo = std::min(lo, x); hi = std::max(hi, x); }
    }
    if (v.empty()) PR_APPEND(o, " %s[n=0]", name);
    else PR_APPEND(o, " %s[n=%d x=%.0f..%.0f]", name, int(v.size()), double(lo), double(hi));
}

bool listHas(std::vector<GameObject*> const& v, GameObject* g) { return std::find(v.begin(), v.end(), g) != v.end(); }

// The flags and counters of the layer. All optional.
void layerFields(std::string& o, PlayLayer* pl) {
    [&](auto* l) {
        PR_OPT(o, l, m_ignoreDamage);
        PR_OPT(o, l, m_resetActiveObjects);
        PR_OPT(o, l, m_objectsDeactivated);
        PR_OPT(o, l, m_leftSectionIndex);
        PR_OPT(o, l, m_rightSectionIndex);
        PR_OPT(o, l, m_bottomSectionIndex);
        PR_OPT(o, l, m_topSectionIndex);
        PR_OPT(o, l, m_activeObjectsCount);
        PR_OPT(o, l, m_activeObjectsIndex);
        PR_OPT(o, l, m_hazardCollisionObjectsCount);
        PR_OPT(o, l, m_hazardCollisionObjectsIndex);
        PR_OPT(o, l, m_solidCollisionObjectsCount);
        PR_OPT(o, l, m_solidCollisionObjectsIndex);
        PR_OPT(o, l, m_disabledObjectsCount);
        PR_OPT(o, l, m_extraDelta);
        PR_OPT(o, l, m_resumeTimer);
        PR_OPT(o, l, m_currentStep);
        PR_OPT(o, l, m_timePlayed);
        PR_OPT(o, l, m_tickIndex);
        PR_OPT(o, l, m_clickIndex);
        PR_OPT(o, l, m_timestamp);
        PR_OPT(o, l, m_isBetweenSteps);
        PR_OPT(o, l, m_startOptimization);
        PR_OPT(o, l, m_freezeStartCamera);
        PR_OPT(o, l, m_started);
        PR_OPT(o, l, m_cameraUnzoomedX);
        PR_OPT(o, l, m_cameraWidth);
        PR_OPT(o, l, m_halfCameraWidth);
        PR_OPT(o, l, m_sectionXFactor);
        PR_OPT(o, l, m_sectionYFactor);
        PR_OPT(o, l, m_sections);
        PR_OPT(o, l, m_nonEffectObjects);
        // PlayLayer's own
        PR_OPT(o, l, m_damageVerified);
        PR_OPT(o, l, m_passedIntegrity);
        PR_OPT(o, l, m_isIgnoreDamageEnabled);
        PR_OPT(o, l, m_inResetDelay);
        PR_OPT(o, l, m_isPracticeMode);
    }(pl);
}

// v0.4.11: what the game's oriented box (the OBB2D that rotated objects and the player collide with) holds. The code does not know the members of OBB2D on this SDK, so: every
// member that exists under one of the names that are tried is written (centre, rotation, size, the four corners), and - `raw` - the numbers behind the CCNode part of the object as
// floats ("~" = not a plain number), in which the centre, the corners, the extents and the angle show up as numbers near the object's position and size. Read only; nothing decides on it.
template <class B>
void obbFields(std::string& o, B* b, bool raw) {
    if (!b) { o += " obb=null"; return; }
    o += " obb=set";
    if constexpr (requires { b->m_center.x; b->m_center.y; }) PR_APPEND(o, " obb.c=(%.3f,%.3f)", double(b->m_center.x), double(b->m_center.y));
    if constexpr (requires { b->m_rotation; }) PR_APPEND(o, " obb.rot=%.3f", double(b->m_rotation));
    if constexpr (requires { b->m_width; b->m_height; }) PR_APPEND(o, " obb.size=(%.3f,%.3f)", double(b->m_width), double(b->m_height));
    if constexpr (requires { b->m_p1.x; b->m_p1.y; b->m_p2.x; b->m_p2.y; b->m_p3.x; b->m_p3.y; b->m_p4.x; b->m_p4.y; })
        PR_APPEND(o, " obb.p=(%.3f,%.3f)(%.3f,%.3f)(%.3f,%.3f)(%.3f,%.3f)", double(b->m_p1.x), double(b->m_p1.y), double(b->m_p2.x), double(b->m_p2.y), double(b->m_p3.x), double(b->m_p3.y),
                  double(b->m_p4.x), double(b->m_p4.y));
    if (!raw) return;
    if constexpr (std::is_class_v<B>) {
        if constexpr (requires { sizeof(B); }) {
            constexpr size_t base = sizeof(cocos2d::CCNode);
            if constexpr (sizeof(B) > base) {
                const size_t n = std::min<size_t>((sizeof(B) - base) / sizeof(float), 24);
                std::string r = " obb.raw=[";
                for (size_t i = 0; i < n; i++) {
                    float f = 0.f;
                    std::memcpy(&f, reinterpret_cast<unsigned char const*>(b) + base + i * sizeof(float), sizeof f);
                    char t[32];
                    if (std::isfinite(f) && std::fabs(f) < 1.0e6f) std::snprintf(t, sizeof t, "%s%.3f", i ? " " : "", double(f));
                    else std::snprintf(t, sizeof t, "%s~", i ? " " : "");
                    r += t;
                }
                o += r + "]";
            }
        }
    }
}

// The player's own fields (its hit box and whether it is stale).
void playerFields(std::string& o, PlayerObject* p) {
    [&](auto* g) {
        if constexpr (requires { g->m_objectRect.origin.x; g->m_objectRect.origin.y; g->m_objectRect.size.width; g->m_objectRect.size.height; })
            PR_APPEND(o, " rect=(%.3f,%.3f,%.3f,%.3f)", double(g->m_objectRect.origin.x), double(g->m_objectRect.origin.y), double(g->m_objectRect.size.width),
                      double(g->m_objectRect.size.height));
        PR_OPT(o, g, m_isObjectRectDirty);
        PR_OPT(o, g, m_vehicleSize);
        PR_OPT(o, g, m_playerSpeed);
        // v0.4.11: the rotation of the player's node, its vehicle, the portal it touched last, and the oriented box (with the raw numbers)
        if constexpr (requires { g->getRotation(); }) PR_APPEND(o, " rot=%.3f", double(g->getRotation()));
        PR_APPEND(o, " mode=%s", gdfwr::vehicleName(vehicleCode(p)).c_str());
        if constexpr (requires { g->m_lastActivatedPortal->m_objectID; }) {
            if (g->m_lastActivatedPortal) PR_APPEND(o, " lastPortal=%d", int(g->m_lastActivatedPortal->m_objectID));
            else o += " lastPortal=none";
        }
        if constexpr (requires { g->m_orientedBox; }) obbFields(o, g->m_orientedBox, true);
    }(p);
}

int objectTypeOf(GameObject* ob) {
    int t = -1;
    [&](auto* g) {
        if constexpr (requires { static_cast<int>(g->m_objectType); }) t = static_cast<int>(g->m_objectType);
    }(ob);
    return t;
}

void objectLine(std::string& o, GameObject* ob, LayerLists const& L, Grids const& G, bool killer, bool obb = false) {
    PR_APPEND(o, "  o id=%d%s", int(ob->m_objectID), killer ? " KILLER" : "");
    const int ty = objectTypeOf(ob);
    if (ty >= 0) PR_APPEND(o, " ty=%d", ty);
    PR_APPEND(o, " pos=(%.3f,%.3f)", double(ob->getPositionX()), double(ob->getPositionY()));
    [&](auto* g) {
        if constexpr (requires { g->m_objectRect.origin.x; g->m_objectRect.origin.y; g->m_objectRect.size.width; g->m_objectRect.size.height; })
            PR_APPEND(o, " rect=(%.3f,%.3f,%.3f,%.3f)", double(g->m_objectRect.origin.x), double(g->m_objectRect.origin.y), double(g->m_objectRect.size.width),
                      double(g->m_objectRect.size.height));
        PR_OPT(o, g, m_innerSectionIndex);
        PR_OPT(o, g, m_middleSectionIndex);
        PR_OPT(o, g, m_outerSectionIndex);
        PR_OPT(o, g, m_enabledGroupsCounter);
        std::string f;
        PR_FLAG(f, g, m_isActivated, 'A');
        PR_FLAG(f, g, m_isDisabled, 'D');
        PR_FLAG(f, g, m_isDisabled2, 'd');
        PR_FLAG(f, g, m_isGroupDisabled, 'G');
        PR_FLAG(f, g, m_isNoTouch, 'N');
        PR_FLAG(f, g, m_isHide, 'H');
        PR_FLAG(f, g, m_isInvisible, 'I');
        PR_FLAG(f, g, m_isPassable, 'P');
        PR_FLAG(f, g, m_shouldDeactivate, 'S');
        PR_FLAG(f, g, m_skipVisibilityCulling, 'K');
        PR_FLAG(f, g, m_useObjectRect, 'U');
        PR_FLAG(f, g, m_hasExtendedCollision, 'X');
        PR_FLAG(f, g, m_isObjectRectDirty, 'R');
        PR_APPEND(o, " fl=%s", f.empty() ? "-" : f.c_str());
        // v0.4.11: the rotation and scale of the object, and - for the ones that are neither plain blocks nor decoration (hazards, portals, pads, rings, triggers), `obb` - its oriented box
        if constexpr (requires { g->getRotation(); g->getScaleX(); g->getScaleY(); })
            PR_APPEND(o, " rot=%.3f sc=(%.3f,%.3f)", double(g->getRotation()), double(g->getScaleX()), double(g->getScaleY()));
        if constexpr (requires { g->m_orientedBox; }) { if (obb) obbFields(o, g->m_orientedBox, true); }
    }(ob);
    // where the game keeps it
    if (L.haveHz) PR_APPEND(o, " hz=%d", listHas(L.hz, ob) ? 1 : 0);
    if (L.haveAc) PR_APPEND(o, " ac=%d", listHas(L.ac, ob) ? 1 : 0);
    if (L.haveSo) PR_APPEND(o, " so=%d", listHas(L.so, ob) ? 1 : 0);
    auto cells = [&](char const* name, bool have, std::vector<Cell> const& cs) {
        if (!have) return;
        std::string s;
        for (auto const& c : cs) if (c.o == ob) { char b[40]; std::snprintf(b, sizeof b, "%s(%d,%d)", s.empty() ? "" : ";", c.x, c.y); s += b; }
        PR_APPEND(o, " %s=%s", name, s.empty() ? "none" : s.c_str());
    };
    cells("sec", G.haveSec, G.sec);
    cells("ne", G.haveNe, G.ne);
    o += '\n';
}

// One block of text: the state of the player, the layer and the objects near the player. withObjects = false is the cheap form (the player, the layer and the three lists only):
// the real recorder uses it for every tick outside its window, because it keeps the last ticks before ANY death and a level can have tens of thousands of objects.
void dumpState(PlayLayer* pl, int tick, char const* tag, bool half, bool last, GameObject* force, std::string& out, bool withObjects = true, int maxLines = kMaxObjLines) {
    if (!pl) return;
    auto* p1 = pl->m_player1;
    const float px = p1 ? p1->getPositionX() : 0.f, py = p1 ? p1->getPositionY() : 0.f;
    PR_APPEND(out, "T%d %s clk=%.3f half=%d last=%d", tick, tag, pl->m_gameState.m_levelTime * double(gdfwr::kTps), half ? 1 : 0, last ? 1 : 0);
    if (p1) {
        PR_APPEND(out, " p1=(%.4f,%.4f) yv=%.4f gnd=%d dead=%d", double(px), double(py), double(p1->m_yVelocity), p1->m_isOnGround ? 1 : 0, p1->m_isDead ? 1 : 0);
        playerFields(out, p1);
    }
    layerFields(out, pl);
    LayerLists L = gatherLayer(pl);
    listSummary(out, "hz", L.haveHz, L.hz);
    listSummary(out, "ac", L.haveAc, L.ac);
    listSummary(out, "so", L.haveSo, L.so);
    out += '\n';
    if (!withObjects) return;
    // v0.4.12: in the focus window (the wide form) the hidden state as well: the actions that run on the player's nodes and in its own action manager, and the words of the player object's memory
    // that changed since the tick before (every non-zero word at the first tick of a window). The previous words are forgotten when the tag changes or the tick does not go up (a new window / run).
    if (maxLines > kMaxObjLines && p1) {
        static std::vector<uint32_t> s_prevWords;
        static std::string s_prevTag;
        static int s_prevTick = -1;
        if (s_prevTag != tag || tick <= s_prevTick) s_prevWords.clear();
        s_prevTag = tag;
        s_prevTick = tick;
        out += "  actions: " + actionsText(pl);
        out += "  memory of the player object (4-byte words): " + rawWordsText(p1, &s_prevWords);
    }

    // the objects near the player: hazards first, then by distance
    struct Cand { GameObject* o; int ty; float dx; };
    std::vector<Cand> cands;
    if (pl->m_objects) {
        for (auto* ob : CCArrayExt<GameObject*>(pl->m_objects)) {
            if (!ob) continue;
            const float dx = ob->getPositionX() - px, dy = ob->getPositionY() - py;
            if (std::fabs(dx) > kNearX || std::fabs(dy) > kNearY) continue;
            const int ty = objectTypeOf(ob);
            if (ty == kTypeDecoration && ob != force) continue;
            cands.push_back({ob, ty, std::fabs(dx)});
        }
    }
    // v0.4.10: in the wide form (the focus window) the objects that are neither hazards nor plain blocks (portals, pads, rings, triggers) come before the blocks, so that they are listed
    // in a crowded place; the normal form is as before (hazards first, then by distance).
    const bool wide = maxLines > kMaxObjLines;
    std::stable_sort(cands.begin(), cands.end(), [wide](Cand const& a, Cand const& b) {
        auto rank = [wide](Cand const& c) { return c.ty == kTypeHazard ? 0 : (wide && c.ty == kTypeSolid ? 2 : 1); };
        const int ha = rank(a), hb = rank(b);
        return ha != hb ? ha < hb : a.dx < b.dx;
    });
    if (int(cands.size()) > maxLines) cands.resize(size_t(maxLines));
    std::vector<GameObject*> want;
    for (auto const& c : cands) want.push_back(c.o);
    if (force && std::find(want.begin(), want.end(), force) == want.end()) want.push_back(force);
    Grids G = scanGrids(pl, want);
    if (force) objectLine(out, force, L, G, true, true);
    // v0.4.11: in the focus window the oriented box of every object that is not a plain block or decoration is written as well (a portal is the object of interest there)
    for (auto const& c : cands) if (c.o != force) objectLine(out, c.o, L, G, false, wide && c.ty != kTypeSolid && c.ty != kTypeDecoration);
}

}  // namespace

void probeDumpTick(PlayLayer* pl, int tick, char const* tag, bool half, bool last, std::string& out, bool wide) {
    dumpState(pl, tick, tag, half, last, nullptr, out, true, wide ? kFocusLines : kMaxObjLines);
}

void probeDumpDeath(PlayLayer* pl, PlayerObject* player, GameObject* obj, int tick, char const* tag, std::string& out) {
    if (!pl) return;
    const float px = player ? player->getPositionX() : 0.f, py = player ? player->getPositionY() : 0.f;
    PR_APPEND(out, "DEATH %s at tick %d: destroyPlayer was called with %s; player at (%.4f, %.4f)\n", tag, tick, obj ? "this object (listed first, KILLER)" : "no object", double(px),
              double(py));
    dumpState(pl, tick, tag, false, false, obj, out);
}

std::string probeMembersLine() {
    std::string s = "Members of this game / SDK that the dump could read (NO = it does not exist here, its fields are missing from the dump):";
#define PR_HAS(l, member) s += (requires { (l)->member; }) ? " " #member "=yes" : " " #member "=NO"
#define PR_HAS_CALL(l, name, call) s += (requires { (l)->call; }) ? " " #name "()=yes" : " " #name "()=NO"
    [&](auto* l) {
        PR_HAS(l, m_ignoreDamage);
        PR_HAS(l, m_resetActiveObjects);
        PR_HAS(l, m_hazardCollisionObjects);
        PR_HAS(l, m_hazardCollisionObjectsCount);
        PR_HAS(l, m_solidCollisionObjects);
        PR_HAS(l, m_activeObjects);
        PR_HAS(l, m_activeObjectsCount);
        PR_HAS(l, m_sections);
        PR_HAS(l, m_sectionSizes);
        PR_HAS(l, m_nonEffectObjects);
        PR_HAS(l, m_nonEffectObjectsSizes);
        PR_HAS(l, m_leftSectionIndex);
        PR_HAS(l, m_extraDelta);
        PR_HAS(l, m_damageVerified);
        PR_HAS(l, m_inResetDelay);
        PR_HAS(l, m_anticheatSpike);
        PR_HAS_CALL(l, updateAllObjectSection, updateAllObjectSection());
        PR_HAS_CALL(l, preUpdateVisibility, preUpdateVisibility(0.f));
        PR_HAS_CALL(l, updateVisibility, updateVisibility(0.f));
    }(static_cast<PlayLayer*>(nullptr));
    [&](auto* g) {
        PR_HAS(g, m_objectRect);
        PR_HAS(g, m_isObjectRectDirty);
        PR_HAS(g, m_objectType);
        PR_HAS(g, m_innerSectionIndex);
        PR_HAS(g, m_isActivated);
        PR_HAS(g, m_isDisabled);
        PR_HAS(g, m_isGroupDisabled);
        PR_HAS(g, m_isNoTouch);
        PR_HAS(g, m_isPassable);
        PR_HAS(g, m_orientedBox);
        // v0.4.11: the members of the oriented box that the dump tries (the type is taken from the member itself: this code does not name it) and how many bytes it has behind CCNode
        if constexpr (requires { g->m_orientedBox; }) {
            [&](auto* b) {
                s += " | OBB2D:";
                PR_HAS(b, m_center);
                PR_HAS(b, m_rotation);
                PR_HAS(b, m_width);
                PR_HAS(b, m_height);
                PR_HAS(b, m_p1);
                PR_HAS(b, m_p4);
                if constexpr (std::is_class_v<std::remove_pointer_t<decltype(b)>>) {
                    if constexpr (requires { sizeof(std::remove_pointer_t<decltype(b)>); })
                        s += " bytes_behind_CCNode=" + std::to_string(long(sizeof(std::remove_pointer_t<decltype(b)>)) - long(sizeof(cocos2d::CCNode)));
                    else s += " type_is_incomplete";
                }
            }(static_cast<std::remove_cvref_t<decltype(g->m_orientedBox)>>(nullptr));
        }
    }(static_cast<GameObject*>(nullptr));
    [&](auto* g) {
        s += " | PlayerObject:";
        PR_HAS(g, m_lastActivatedPortal);
        PR_HAS_CALL(g, getRotation, getRotation());
    }(static_cast<PlayerObject*>(nullptr));
#undef PR_HAS
#undef PR_HAS_CALL
    return s;
}

// v0.4.11: the mods that are loaded in this game, and the hooks of the OTHER ones on the classes that decide collision, physics and timing. A mod that changes how the game collides
// or steps, and acts in a real playback only (or only while something is drawn), could be what the silent replay does not see. Everything is optional (`requires`): an SDK without
// the list gives one line that says so. Nothing decides on it.
std::string probeModsText() {
    std::string o;
    [&](auto* ld, auto* me) {   // generic: a member that this SDK lacks compiles to the "not available" line below, not to an error
        if constexpr (requires { ld->getAllMods(); me->getID(); }) {
            auto mods = ld->getAllMods();
            const std::string self = std::string(me->getID());
            size_t enabled = 0;
            for (auto* m : mods) {
                if (!m) continue;
                if constexpr (requires { m->isEnabled(); }) { if (m->isEnabled()) enabled++; }
            }
            o += "Loaded mods: " + std::to_string(mods.size()) + " (" + std::to_string(enabled) + " enabled).";
            if constexpr (requires { me->getHooks(); }) o += " The hooks of the other mods on the game's own classes (collision, physics, timing, drawing) are listed under their mod.\n";
            else o += " (This SDK does not give the hooks of a mod: only the mods are listed.)\n";
            auto interesting = [](std::string const& n) {
                static char const* const keys[] = {"PlayerObject", "GameObject", "GJBaseGameLayer", "PlayLayer", "OBB2D", "CCScheduler", "CCDirector", "CCActionManager", "EffectManager",
                                                   "CCNode::visit", "CCNode::update"};
                for (auto const* k : keys) if (n.find(k) != std::string::npos) return true;
                return false;
            };
            int total = 0;
            for (auto* m : mods) {
                if (!m) continue;
                std::string line = "  " + std::string(m->getID());
                if constexpr (requires { m->getVersion().toVString(); }) line += " " + std::string(m->getVersion().toVString());
                else if constexpr (requires { m->getVersion().toString(); }) line += " " + std::string(m->getVersion().toString());
                if constexpr (requires { m->isEnabled(); }) { if (!m->isEnabled()) line += " (disabled)"; }
                if (std::string(m->getID()) == self) line += " (this mod)";
                o += line + "\n";
                if constexpr (requires { m->getHooks(); }) {
                    if (std::string(m->getID()) == self) continue;
                    int mine = 0;
                    for (auto* h : m->getHooks()) {
                        if (!h) continue;
                        std::string name;
                        if constexpr (requires { h->getDisplayName(); }) name = std::string(h->getDisplayName());
                        else continue;
                        if (!interesting(name)) continue;
                        if (mine >= 25 || total >= 150) { if (mine == 25 || total == 150) o += "    (more hooks are not listed)\n"; mine++; total++; continue; }
                        std::string st;
                        if constexpr (requires { h->isEnabled(); }) { if (!h->isEnabled()) st = " (hook disabled)"; }
                        o += "    hook " + name + st + "\n";
                        mine++; total++;
                    }
                }
            }
        } else {
            o = "(this SDK does not give the list of the loaded mods)";
        }
    }(Loader::get(), Mod::get());
    return o;
}

// ---- the recorder of the REAL playback ---------------------------------------------------------------------------------------------------
namespace {
void probeWindow(int firstInput, int& from, int& to) {
    from = std::max(0, firstInput - 4);
    to = std::max(0, firstInput) + 45;
}
void focusWindow(int tick, int& from, int& to) {   // v0.4.10
    from = std::max(0, tick - kFocusBefore);
    to = std::max(0, tick) + kFocusAfter;
}
}  // namespace

void probeRealArm() {
    auto& S = State::get();
    const int adopted = S.probe.adopted;   // that is about the silent set-up, not about this playback
    S.probe.reset();
    S.probe.adopted = adopted;
    if (!S.file || !Mod::get()->getSettingValue<bool>("probe-enabled")) return;
    int first = 0;
    if (!S.replay.events.empty()) {
        first = S.replay.events.front().editedTick;
        for (auto const& e : S.replay.events) first = std::min(first, int(e.editedTick));
    }
    S.probe.armed = true;
    S.probe.macroHash = gdfwr::computeMacroHash(S.file->macro);
    S.probe.levelId = S.file->level.levelId;
    S.probe.firstInput = first;
    probeWindow(first, S.probe.from, S.probe.to);
    PR_APPEND(S.probe.text, "Recorder of the REAL playback: first input at tick %d, window of ticks %d to %d (the ticks before a death are kept as well).\n", first, S.probe.from, S.probe.to);
    // v0.4.10: a second window around one tick: the setting, or the tick at which the silent replay first differed in the last refused analysis
    int focus = int(Mod::get()->getSettingValue<int64_t>("probe-focus-tick"));
    char const* why = "setting \"Probe: also record around tick\"";
    if (focus <= 0 && S.probe.autoFocus > 0) { focus = S.probe.autoFocus; why = "the tick at which the silent replay first differed from the real playback in the last refused analysis"; }
    if (focus <= 0) {   // v0.4.11: remembered for this level (it survives a restart of the game)
        const int saved = probeFocusFor(S.probe.levelId);
        if (saved > 0) { focus = saved; why = "the tick at which the silent replay first differed from the real playback in a refused analysis of this level (remembered)"; }
    }
    if (focus > 0) {
        S.probe.focus = focus;
        focusWindow(focus, S.probe.ffrom, S.probe.fto);
        PR_APPEND(S.probe.text, "Second window (focus) of ticks %d to %d around tick %d (%s), with up to %d objects per tick.\n", S.probe.ffrom, S.probe.fto, focus, why, kFocusLines);
    }
}

void probeRealTick(PlayLayer* pl, int tick, bool half, bool last) {
    auto& P = State::get().probe;
    if (!P.armed || P.deathDone || !pl) return;
    const bool hasFocus = P.focus > 0 && P.fto >= P.ffrom;
    if (tick < (hasFocus ? std::min(P.from, P.ffrom) : P.from)) return;   // before the window nothing is recorded: a playback is thousands of ticks long
    std::string d;
    const bool inFocus = hasFocus && tick >= P.ffrom && tick <= P.fto;
    const bool inWindow = (inFocus || (tick >= P.from && tick <= P.to)) && !P.full;
    dumpState(pl, tick, "REAL", half, last, nullptr, d, inWindow, inFocus ? kFocusLines : kMaxObjLines);   // outside the window: the cheap form (see dumpState)
    P.seq++;
    if (inWindow) {
        std::string head;
        if (inFocus && !P.focusMarked) {
            P.focusMarked = true;
            PR_APPEND(head, "---- focus window: ticks %d to %d around tick %d ----\n", P.ffrom, P.fto, P.focus);
        }
        if (P.text.size() + head.size() + d.size() > kMaxText) {
            P.full = true;
            P.text += "(size limit reached: the rest of the window is not in this file)\n";
        } else {
            P.text += head;
            P.text += d;
            P.lastWritten = P.seq;
        }
    }
    P.ring.emplace_back(P.seq, std::move(d));
    if (P.ring.size() > kRingSize) P.ring.pop_front();
}

void probeRealDeath(PlayLayer* pl, PlayerObject* player, GameObject* obj) {
    auto& P = State::get().probe;
    if (!P.armed || P.deathDone || !pl) return;
    P.deathDone = true;
    P.text += "---- the REAL playback DIED: the last ticks before it that are not shown above, then the state at the destroyPlayer call ----\n";
    for (auto const& e : P.ring)
        if (e.first > P.lastWritten) P.text += e.second;
    probeDumpDeath(pl, player, obj, tickOf(pl), "REAL", P.text);
    P.ring.clear();
}

void probeRealDisarm() { State::get().probe.armed = false; }

// ---- the set-ups that are tried ---------------------------------------------------------------------------------------------------------
char const* probeVariantName(int id) {
    switch (id) {
        case 0: return "as set (what Analyze uses)";
        case 1: return "game action clock advanced one tick per tick";
        case 2: return "Practice Mode the other way round";
        case 3: return "jump button cleared after every restart";
        case 4: return "the 0.3.2 stepping (no clearing of the leftovers, no repeated call)";
        case 5: return "the game's sections rebuilt after every restart";
        case 6: return "the active-object list rebuilt in every step";
        case 7: return "visibility updated before every step";
        case 8: return "4 warm-up frames of the game loop after every restart";
        case 9: return "64 warm-up frames of the game loop after every restart";
        case 10: return "ignore-damage forced off before every step";
        case 11: return "sections rebuilt + active list rebuilt + visibility updated";
        case 12: return "inputs applied by the game's own loop, 1 step per update() call";
        case 13: return "inputs applied by the game's own loop, 4 steps per update() call (60 FPS)";
        case 14: return "display frames of the real playback (one update() call per group of ticks, as in its trace)";
        case 15: return "display frames of the real playback + sections / active list / visibility";
        case 16: return "game action clock advanced one tick BEFORE every tick (one update() call per tick)";
        case 17: return "display frames of the real playback + game action clock 1/60 s per frame before its steps";
        case 18: return "display frames of the real playback + game action clock by the recorded dt of each frame, before its steps";
        case 19: return "display frames of the real playback + game action clock by the recorded dt of each frame, after its steps";
        case 20: return "as set (what Analyze uses), run a second time (does the order of the runs matter?)";
        case 21: return "display frames of the real playback, run a second time";
        case 22: return "game action clock per tick + 1 tick of clock added after every restart";
        case 23: return "game action clock per tick + 2 ticks of clock added after every restart";
        case 24: return "game action clock per tick + 4 ticks of clock added after every restart";
        case 25: return "game action clock per tick + 8 ticks of clock added after every restart";
        default: return "?";
    }
}

bool probeVariantAdoptable(int id) { return id >= 1 && id <= 11; }

SilentCfg probeVariantCfg(int id, SilentCfg const& base) {
    SilentCfg c = base;
    switch (id) {
        case 1: c.actionClock = !base.actionClock; break;
        case 2: c.practiceOff = !base.practiceOff; break;
        case 3: c.syncHold = true; break;
        case 4: c.noStepFix = true; break;
        case 5: c.rebuildSections = true; break;
        case 6: c.resetActive = true; break;
        case 7: c.visEachTick = true; break;
        case 8: c.warmup = 4; break;
        case 9: c.warmup = 64; break;
        case 10: c.forceDamage = true; break;
        case 11: case 15: c.rebuildSections = c.resetActive = c.visEachTick = true; break;
        case 16: c.actionClock = false; c.clockBefore = true; break;   // v0.4.12: from the user's set-up, the clock moves before every tick instead of after it
        case 17: c.frameClock = 1; break;
        case 18: c.frameClock = 2; break;
        case 19: c.frameClock = 3; break;
        case 22: c.actionClock = true; c.preAdvance = 1; break;
        case 23: c.actionClock = true; c.preAdvance = 2; break;
        case 24: c.actionClock = true; c.preAdvance = 4; break;
        case 25: c.actionClock = true; c.preAdvance = 8; break;
        default: break;   // 0, 12, 13, 14: the set-up as it is (12, 13 and 14 differ in HOW the loop runs)
    }
    return c;
}

// v0.4.11: the tick at which the silent replay first left the real playback in a refused analysis of this level (0 = none), so that the recording of a later Replay holds what the real game
// has there even after the game was restarted. Cleared when an analysis of the level passes the baseline.
int probeFocusFor(int64_t levelId) { return std::max(0, Mod::get()->getSavedValue<int>("probe-focus-" + std::to_string(levelId), 0)); }
void probeSetFocus(int64_t levelId, int tick) { Mod::get()->setSavedValue<int>("probe-focus-" + std::to_string(levelId), std::max(0, tick)); }

int probeAdoptedFor(int64_t levelId) {
    if (!Mod::get()->getSettingValue<bool>("silent-use-adopted")) return 0;
    const int id = Mod::get()->getSavedValue<int>("silent-adopted-" + std::to_string(levelId), 0);
    return probeVariantAdoptable(id) ? id : 0;
}

void probeSetAdopted(int64_t levelId, int id) { Mod::get()->setSavedValue<int>("silent-adopted-" + std::to_string(levelId), id); }

// ---- one silent run ---------------------------------------------------------------------------------------------------------------------------
namespace {
struct RunSpec {
    bool noInput = false;
    int horizon = 0;                 // the last tick to simulate
    int dumpFrom = 0, dumpTo = -1;   // the ticks that are written to *dump (the state at the start of the tick)
    std::string* dump = nullptr;
};

gdfwr::ProbeRunResult runOne(PlayLayer* pl, std::vector<gdfwr::fw::InputEvent> const& inputs, SilentCfg const& cfg, int fedSteps, RunSpec const& rs) {
    auto& S = State::get();
    gdfwr::ProbeRunResult r;
    S.cfg = cfg;
    S.stepFix = Mod::get()->getSettingValue<bool>("silent-step-fix") && !cfg.noStepFix;
    applySilentPractice(pl);
    S.feed = SimFeed{};
    pl->removeAllCheckpoints();
    restartForSim(pl);                 // exactly what every run of the analysis does to start from the level start (RealEngineSimulator::startRun)
    syncHold(pl, Hold{0, 0});
    if (S.warmupBad) { r.whyNot = "a warm-up frame took a physics step, so the run would not be the same macro from the same start"; return r; }
    const float startX = playerX(pl);
    r.ran = true;
    if (fedSteps > 0) {
        S.feed.on = true;
        if (!rs.noInput)
            for (auto const& e : inputs) S.feed.events.push_back({int(e.tick), e.edge == gdfwr::fw::Edge::Press, int(e.player)});
        int t = 0;
        while (t <= rs.horizon) {
            stepFed(pl, fedSteps);
            const int now = tickOf(pl);
            r.ticks = now;
            if (S.sim.dead || S.sim.done || levelEndReason(pl, startX)) break;
            if (now <= t) { r.ran = false; r.whyNot = "the game's update() did not move the level clock"; break; }
            t = now;
        }
        r.loopTick = t;
        S.feed = SimFeed{};
    } else {
        size_t next = 0;
        for (int t = 0; t <= rs.horizon; t++) {
            if (rs.dump && t >= rs.dumpFrom && t <= rs.dumpTo) probeDumpTick(pl, t, "SILENT", false, true, *rs.dump);
            if (!rs.noInput) {
                while (next < inputs.size() && inputs[next].tick <= t) {
                    auto const& e = inputs[next++];
                    OwnButton own;   // v0.4.5: the probe's own input (see State::ownButtons)
                    pl->handleButton(e.edge == gdfwr::fw::Edge::Press, gdfwr::kJump, e.player == 0);   // [BINDING] as in RealEngineSimulator::runTrial
                }
            }
            stepTick(pl);
            r.ticks = t + 1;
            r.loopTick = t;
            if (S.sim.dead || S.sim.done || levelEndReason(pl, startX)) break;
        }
    }
    if (r.ran && S.sim.dead) {
        r.died = true;
        r.deathTick = S.sim.hookTick >= 0 ? S.sim.hookTick : r.loopTick;
        r.hasKiller = S.sim.killerHasObject;
        r.killerId = S.sim.killerId;
        r.killerX = S.sim.killerX;
        r.killerY = S.sim.killerY;
        r.killerText = killerText();
    } else if (r.ran && (S.sim.done || levelEndReason(pl, startX))) {
        r.reachedEnd = true;
    }
    r.ignoredAnticheat = S.sim.ignoredAnticheat;
    return r;
}

// ---- v0.4.10: a silent run that keeps the state at the start of every tick (to compare it with the real playback) -----------------------------------------------------
struct SampledSpec {
    int horizon = 0;                               // the last tick to simulate
    int frameFixed = 0;                            // > 0: that many steps per update() call (the inputs are applied by the game's own loop)
    std::vector<uint8_t> const* shape = nullptr;   // != null: the display frames of the real playback (one update() call per group of ticks)
    int shapeDefault = 1;                          // the group size after the shape has run out
    int dumpFrom = 0, dumpTo = -1;                 // the ticks that are written to *dump (one update() call per tick: every tick; frames: the START of each frame that holds one)
    std::string* dump = nullptr;
    char const* dumpTag = "SILENT";
};
struct SampledRun {
    bool ran = false;
    std::string whyNot;
    std::vector<gdfwr::Sample> samples;            // samples[t] = the state at the START of tick t, before its inputs (what the real playback's trace holds)
    bool died = false, ended = false;
    int deathTick = -1;
    std::string killerText, stopNote;
};

SampledRun runSampled(PlayLayer* pl, std::vector<gdfwr::fw::InputEvent> const& inputs, SilentCfg const& cfg, SampledSpec const& sp) {
    auto& S = State::get();
    SampledRun r;
    S.cfg = cfg;
    S.stepFix = Mod::get()->getSettingValue<bool>("silent-step-fix") && !cfg.noStepFix;
    applySilentPractice(pl);
    S.feed = SimFeed{};
    pl->removeAllCheckpoints();
    restartForSim(pl);                 // exactly what every run of the analysis does to start from the level start (RealEngineSimulator::startRun)
    syncHold(pl, Hold{0, 0});
    if (S.warmupBad) { r.whyNot = "a warm-up frame took a physics step, so the run would not be the same macro from the same start"; return r; }
    const float startX = playerX(pl);
    r.ran = true;
    r.samples.reserve(size_t(std::max(0, sp.horizon)) + 2);
    int loopTick = 0;
    if (sp.shape || sp.frameFixed > 0) {
        S.feed.on = true;
        for (auto const& e : inputs) S.feed.events.push_back({int(e.tick), e.edge == gdfwr::fw::Edge::Press, int(e.player)});
        FrameRun fr;
        size_t group = 0;
        int t = 0;
        while (t <= sp.horizon) {
            int n = sp.frameFixed;
            if (sp.shape) n = group < sp.shape->size() ? int((*sp.shape)[group]) : sp.shapeDefault;
            group++;
            n = std::clamp(n, 1, gdfwr::kMaxFrameTicks);
            if (sp.dump && t + n > sp.dumpFrom && t <= sp.dumpTo) probeDumpTick(pl, t, sp.dumpTag, false, false, *sp.dump, true);   // the state at the start of the frame
            fr.first = t;
            fr.n = n;
            fr.wantSample = true;
            fr.hashFrom = INT_MAX;
            fr.physFrom = fr.physTo = -1;
            stepFrame(pl, fr);
            int got = 0;
            for (auto const& ft : fr.ticks) {
                if (!ft.pre) break;
                r.samples.push_back(ft.sample);
                got++;
            }
            loopTick = t + std::max(0, got - 1);
            if (S.sim.dead || S.sim.done || levelEndReason(pl, startX)) break;
            if (got < n) { r.stopNote = "The run stopped at tick " + std::to_string(t + got) + ": the frame that starts at tick " + std::to_string(t) + " took " + std::to_string(got) + " of its " + std::to_string(n) + " steps."; break; }
            t += n;
        }
        S.feed = SimFeed{};
    } else {
        size_t next = 0;
        for (int t = 0; t <= sp.horizon; t++) {
            if (sp.dump && t >= sp.dumpFrom && t <= sp.dumpTo) probeDumpTick(pl, t, sp.dumpTag, false, true, *sp.dump, true);
            r.samples.push_back(sampleOf(pl));
            while (next < inputs.size() && inputs[next].tick <= t) {
                auto const& e = inputs[next++];
                OwnButton own;   // v0.4.5: the probe's own input (see State::ownButtons)
                pl->handleButton(e.edge == gdfwr::fw::Edge::Press, gdfwr::kJump, e.player == 0);   // [BINDING] as in RealEngineSimulator::runTrial
            }
            stepTick(pl);
            loopTick = t;
            if (S.sim.dead || S.sim.done || levelEndReason(pl, startX)) break;
        }
    }
    if (S.sim.dead) {
        r.died = true;
        r.deathTick = S.sim.hookTick >= 0 ? S.sim.hookTick : loopTick;
        r.killerText = killerText();
    } else if (S.sim.done || levelEndReason(pl, startX)) {
        r.ended = true;
    }
    return r;
}

void fillTraceRow(gdfwr::ProbeTraceRow& row, SampledRun const& r, gdfwr::TickSeries const& real, int horizon) {
    row.ran = r.ran;
    row.whyNot = r.whyNot;
    row.died = r.died;
    row.deathTick = r.deathTick;
    row.ended = r.ended;
    row.killerText = r.killerText;
    row.stopNote = r.stopNote;
    if (r.ran) gdfwr::probeTraceFill(row, r.samples, real, horizon);
}

constexpr int kTraceRowZeroCap = 6000;        // the set-up Analyze uses is run (and compared) up to this tick at most
constexpr int kTraceAfterFirst = 60;          // the other set-ups are run this many ticks after the first difference of the first
constexpr double kTraceBudgetSeconds = 12.0;  // the whole probe, counted from its start
constexpr long kTraceBudgetTicks = 60000;

// Runs the macro in every set-up and compares each with the REAL playback (a playback that finished the level). Fills rep.trace and the focus dumps. The caller puts the settings back.
void runTraceComparison(PlayLayer* pl, std::vector<gdfwr::fw::InputEvent> const& inputs, SilentCfg const& usedCfg, SilentCfg const& baseCfg, gdfwr::ProbeReportInput& rep,
                        std::chrono::steady_clock::time_point t0, int& budgetTicks) {
    using clock = std::chrono::steady_clock;
    auto& S = State::get();
    auto& T = rep.trace;
    auto elapsed = [&] { return std::chrono::duration<double>(clock::now() - t0).count(); };
    const gdfwr::TickSeries real = gdfwr::tickSeries(S.trace);
    T.realTicks = real.ticksWithData();
    for (int t = real.size() - 1; t >= 0 && T.realLast < 0; t--) if (real.has(t)) T.realLast = t;
    if (T.realTicks < 16) { T.why = "the real playback has too few ticks to compare (" + std::to_string(T.realTicks) + ")"; return; }
    const std::vector<uint8_t> shape = gdfwr::frameShapeOf(S.trace);
    const int shapeDefault = gdfwr::frameShapeDefault(shape);
    T.shapeText = gdfwr::probeShapeText(shape);
    T.rows.assign(size_t(gdfwr::kProbeTraceVariantCount), gdfwr::ProbeTraceRow{});
    for (int id = 0; id < gdfwr::kProbeTraceVariantCount; id++) {
        auto& row = T.rows[size_t(id)];
        row.id = id;
        row.name = probeVariantName(id);
        row.adoptable = probeVariantAdoptable(id);
        row.whyNot = "not run";
    }
    // [0]: the set-up Analyze used, one update() call per tick, over the whole macro (up to a cap): where is the first difference?
    {
        SampledSpec sp;
        sp.horizon = std::min(T.realLast, kTraceRowZeroCap);
        SampledRun r = runSampled(pl, inputs, usedCfg, sp);
        budgetTicks += int(r.samples.size());
        T.rowZeroCap = sp.horizon;
        fillTraceRow(T.rows[0], r, real, sp.horizon);
        T.baseFirstOver = T.rows[0].ran ? T.rows[0].firstOver : -1;
    }
    if (!T.rows[0].ran) { T.why = "the set-up Analyze uses could not be run (" + T.rows[0].whyNot + ")"; T.rows.clear(); return; }
    T.done = true;
    if (T.baseFirstOver < 0) {
        for (size_t i = 1; i < T.rows.size(); i++) T.rows[i].whyNot = "not run: the set-up Analyze uses has no difference from the real playback in the ticks that were compared";
        return;
    }
    T.horizon = std::min(T.realLast, T.baseFirstOver + kTraceAfterFirst);
    const bool canFrames = !shape.empty() && S.stepMode == StepMode::Update;
    // the others, the ones that are most likely to matter first (the time budget can cut the rest)
    static constexpr int kOrder[] = {14, 17, 18, 16, 19, 20, 21, 15, 22, 23, 24, 25, 6, 11, 7, 5, 1, 2, 3, 4, 8, 9, 10, 12, 13};
    for (int id : kOrder) {
        auto& row = T.rows[size_t(id)];
        if (elapsed() > kTraceBudgetSeconds || budgetTicks > kTraceBudgetTicks) { row.whyNot = "time budget of the probe used up"; continue; }
        SampledSpec sp;
        sp.horizon = T.horizon;
        SilentCfg cfg = probeVariantCfg(id, baseCfg);   // made from the user's settings, never stacked on an adopted set-up
        const bool frameRow = id == 14 || id == 15 || (id >= 17 && id <= 19) || id == 21;
        if (id == 20) cfg = usedCfg;   // the row-0 set-up once more: a difference from row 0 would be history (something left behind by the runs before it)
        if (frameRow) {
            if (!canFrames) { row.whyNot = shape.empty() ? "the real playback has no display frame of more than one tick (its trace is one tick per update() call)" : "the game is not stepped with update(): there is no call to group"; continue; }
            sp.shape = &shape;
            sp.shapeDefault = shapeDefault;
        } else if (id == 12) {
            sp.frameFixed = 1;
        } else if (id == 13) {
            sp.frameFixed = 4;
        }
        if ((id == 12 || id == 13) && S.stepMode != StepMode::Update) { row.whyNot = "the game is not stepped with update()"; continue; }
        SampledRun r = runSampled(pl, inputs, cfg, sp);
        budgetTicks += int(r.samples.size());
        fillTraceRow(row, r, real, T.horizon);
    }
    // the state of the game around the first difference: one update() call per tick (the set-up Analyze used) and, if it differs too, the display frames
    auto focusDump = [&](SilentCfg const& cfg, SampledSpec sp, int at, std::string& dst, int& atOut) {
        if (elapsed() > kTraceBudgetSeconds + 2.0 || at < 0) return;
        sp.horizon = at + kFocusAfter + 2;
        sp.dumpFrom = std::max(0, at - kFocusBefore);
        sp.dumpTo = at + kFocusAfter;
        sp.dump = &dst;
        SampledRun r = runSampled(pl, inputs, cfg, sp);
        budgetTicks += int(r.samples.size());
        atOut = at;
    };
    {
        SampledSpec sp;
        focusDump(usedCfg, sp, T.baseFirstOver, rep.silentFocusDump, rep.silentFocusTick);
    }
    if (T.rows[14].ran && T.rows[14].firstOver >= 0) {
        SampledSpec sp;
        sp.shape = &shape;
        sp.shapeDefault = shapeDefault;
        sp.dumpTag = "SILENT-F";
        focusDump(probeVariantCfg(14, baseCfg), sp, T.rows[14].firstOver, rep.silentFrameDump, rep.silentFrameTick);
    }
}

std::string macroTextOf(std::vector<gdfwr::fw::InputEvent> const& in) {
    std::string t;
    size_t n = 0;
    for (auto const& e : in) {
        if (n++ >= 16) { t += ", ..."; break; }
        char b[64];
        std::snprintf(b, sizeof b, "%s%s %d%s", n > 1 ? ", " : "", e.edge == gdfwr::fw::Edge::Press ? "press" : "release", int(e.tick), e.player ? " (player 2)" : "");
        t += b;
    }
    return t;
}

gdfwr::ProbeOracle makeOracle(gdfwr::GdfwrFile const& file) {
    auto const& tr = State::get().trace;
    gdfwr::ProbeOracle o;
    const std::string why = gdfwr::realPlaybackProblem(&tr, gdfwr::computeMacroHash(file.macro), file.level.levelId);
    if (!why.empty()) { o.note = "no usable real playback of this macro (" + why + ")"; return o; }
    o.available = true;
    if (tr.end != gdfwr::TraceEnd::Died) { o.note = "the last real playback of this macro did not end in a death"; return o; }
    o.died = true;
    o.deathTick = tr.killTick >= 0 ? tr.killTick : (tr.calls.empty() ? -1 : tr.calls.back().tick);
    if (!tr.killer.empty()) {
        o.killerText = tr.killer;
        o.hasKiller = tr.killHasObject;
        o.killerId = tr.killId;
        o.killerX = tr.killX;
        o.killerY = tr.killY;
    }
    return o;
}
}  // namespace

ProbeResult runProbe(PlayLayer* pl, std::vector<gdfwr::fw::InputEvent> const& inputs, gdfwr::GdfwrFile const& file, SilentCfg const& baseCfg, std::string const& setupText, bool compareTrace) {
    using clock = std::chrono::steady_clock;
    auto& S = State::get();
    ProbeResult R;
    if (!pl || !S.sim.active) { R.whyNot = "the game is not held by the analysis"; return R; }
    const auto t0 = clock::now();
    const SilentCfg usedCfg = S.cfg;          // what Analyze really used (the user's settings, plus an adopted set-up)
    const bool usedStepFix = S.stepFix;
    auto& rep = R.report;
    rep.modVersion = GDFWR_VERSION;
    rep.gameVersion = Loader::get()->getGameVersion();
    rep.levelName = file.level.name;
    rep.levelId = file.level.levelId;
    rep.macroText = macroTextOf(inputs);
    rep.setup = setupText;
    rep.alreadyAdoptedId = S.probe.adopted;
    int first = -1;
    for (auto const& e : inputs) first = first < 0 ? int(e.tick) : std::min(first, int(e.tick));
    rep.firstInputTick = first;
    probeWindow(std::max(0, first), rep.windowFrom, rep.windowTo);
    rep.real = makeOracle(file);
    const int horizonMacro = rep.real.died ? std::max(rep.real.deathTick, 0) + 40 : std::max(0, first) + 100;
    const int horizonNoInput = std::max(horizonMacro, std::max(0, first) + 240);
    rep.horizon = horizonMacro;
    const bool skipNoClick = compareTrace && rep.real.available && !rep.real.died;   // v0.4.10: against a finished playback the no-input runs say nothing

    std::string silentDump;
    int budgetTicks = 0;
    for (int id = 0; id < kProbeVariantCount; id++) {
        gdfwr::ProbeVariantRow row;
        row.id = id;
        row.name = probeVariantName(id);
        row.adoptable = probeVariantAdoptable(id);
        const SilentCfg cfg = id == 0 ? usedCfg : probeVariantCfg(id, baseCfg);   // the variants are made from the user's settings, never stacked on an adopted set-up
        const int fed = id == 12 ? 1 : id == 13 ? 4 : 0;
        const double elapsed = std::chrono::duration<double>(clock::now() - t0).count();
        if (elapsed > 8.0 || budgetTicks > 40000) {
            row.macro.whyNot = row.noClick.whyNot = "time budget of the probe used up";
            rep.rows.push_back(row);
            continue;
        }
        if (rep.real.died || id == 0) {
            RunSpec rs;
            rs.horizon = horizonMacro;
            if (id == 0) { rs.dump = &silentDump; rs.dumpFrom = rep.windowFrom; rs.dumpTo = rep.windowTo; }
            row.macro = runOne(pl, inputs, cfg, fed, rs);
            budgetTicks += row.macro.ticks;
        } else {
            row.macro.whyNot = "not run: the last real playback did not die, so there is no real death to compare with";
        }
        if (skipNoClick) {
            row.noClick.whyNot = "not run: the silent replay is compared with the real playback instead (below)";
        } else {
            RunSpec rn;
            rn.noInput = true;
            rn.horizon = horizonNoInput;
            row.noClick = runOne(pl, inputs, cfg, fed, rn);
            budgetTicks += row.noClick.ticks;
        }
        rep.rows.push_back(row);
    }
    // v0.4.10: the baseline was refused against a real playback that FINISHED the level: the macro in every set-up, tick by tick, next to it
    if (compareTrace && rep.real.available && !rep.real.died) {
        try {
            runTraceComparison(pl, inputs, usedCfg, baseCfg, rep, t0, budgetTicks);
        } catch (std::exception const& e) {
            rep.trace.why = std::string("the comparison failed: ") + e.what();
        }
    } else if (compareTrace) {
        rep.trace.why = rep.real.available ? "the last real playback of this macro ended in a death (the comparison above is the one that applies)" : (rep.real.note.empty() ? std::string("no real playback of this macro") : rep.real.note);
    }
    // put everything back as Analyze had it
    S.cfg = usedCfg;
    S.stepFix = usedStepFix;
    S.feed = SimFeed{};
    applySilentPractice(pl);

    rep.silentDump = silentDump;
    if (S.probe.macroHash == gdfwr::computeMacroHash(file.macro) && S.probe.levelId == file.level.levelId && !S.probe.text.empty()) rep.realDump = S.probe.text;
    else if (!S.probe.text.empty()) rep.notes.push_back("A recording of the real playback exists, but it is of another macro or level: it is not used.");
    rep.adoptedId = gdfwr::chooseAdoptedVariant(rep.rows, rep.real);
    if (rep.adoptedId == 0 && rep.trace.done) {   // v0.4.10: a real playback that finished the level: the set-up that equals it
        rep.adoptedId = gdfwr::chooseAdoptedByTrace(rep.trace);
        rep.adoptedByTrace = rep.adoptedId > 0;
    }
    rep.realFocusFrom = S.probe.focus > 0 ? S.probe.ffrom : 0;
    rep.realFocusTo = S.probe.focus > 0 ? S.probe.fto : -1;
    if (rep.adoptedId > 0) {
        if (Mod::get()->getSettingValue<bool>("silent-use-adopted")) {
            probeSetAdopted(file.level.levelId, rep.adoptedId);
            S.probe.adopted = rep.adoptedId;
        } else {
            rep.notes.push_back("The setting \"Use the silent set-up that matched the real game\" is off: the set-up that matched was NOT saved.");
        }
    }
    rep.modsText = probeModsText();   // v0.4.11
    for (auto const& l : S.realVsReal) rep.notes.push_back(l);   // v0.4.12: the last real playback against the one before it
    rep.notes.push_back(probeMembersLine());
    rep.notes.push_back(std::string("The probe took ") + std::to_string(int(std::chrono::duration<double>(clock::now() - t0).count() * 1000.0)) + " ms and simulated " +
                        std::to_string(budgetTicks) + " ticks.");

    // the file
    std::string text = gdfwr::renderProbeReport(rep);
    const std::string base = gdfwr::defaultFileName(file.level.name, localTime(), true, "") + "_probe.txt";
    const auto path = recordingsDir() / base;
    std::vector<uint8_t> bytes(text.begin(), text.end());
    std::string err;
    if (gdfwr::writeAtomicBytes(path, bytes, false, &err)) R.fileName = base;
    else R.fileError = err;
    R.lines = gdfwr::probeSummaryLines(rep, R.fileName);
    if (!R.fileError.empty()) R.lines.push_back("The probe file could not be written: " + R.fileError);
    R.adoptedId = rep.adoptedId;
    R.ran = true;
    return R;
}

}  // namespace gdfwr::game
