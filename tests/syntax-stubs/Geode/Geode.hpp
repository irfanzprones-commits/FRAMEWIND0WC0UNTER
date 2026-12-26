// SYNTAX-CHECK STUB. Mirrors only the part of the Geode 6 / GD 2.2091 API that the GDFWR glue code uses, to catch typos and
// type errors in OUR code. It is NOT the real SDK and proves nothing about binding names.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <asp/fs/Path.hpp>

namespace cocos2d {
struct CCPoint { float x = 0, y = 0; CCPoint() = default; CCPoint(float a, float b) : x(a), y(b) {} };
struct CCSize { float width = 0, height = 0; CCSize() = default; CCSize(float a, float b) : width(a), height(b) {} };
struct CCRect { CCPoint origin; CCSize size; CCRect() = default; CCRect(float x, float y, float w, float h) : origin(x, y), size(w, h) {} CCRect(CCPoint o, CCSize z) : origin(o), size(z) {} };
struct ccColor3B { uint8_t r, g, b; };
struct ccColor4B { uint8_t r, g, b, a; };
struct ccColor4F { float r, g, b, a; };
class CCObject { public: virtual ~CCObject() = default; CCObject* autorelease() { return this; } void retain() {} void release() {} };
class CCArray : public CCObject {
public:
    static CCArray* create() { return new CCArray; }
    unsigned count() { return unsigned(m_items.size()); }
<<<<<<< HEAD
    void addObject(CCObject* o) { m_items.push_back(o); }
    void removeAllObjects() { m_items.clear(); }
    CCObject* lastObject() { return m_items.empty() ? nullptr : m_items.back(); }
=======
    CCObject* lastObject() { return m_items.empty() ? nullptr : m_items.back(); }
    void addObject(CCObject* o) { m_items.push_back(o); }
    void removeAllObjects() { m_items.clear(); }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    std::vector<CCObject*> m_items;
};
class CCInteger : public CCObject { public: explicit CCInteger(int v = 0) : m_v(v) {} int getValue() const { return m_v; } int m_v; };
class CCAction : public CCObject { public: int getTag() { return m_tag; } virtual bool isDone() { return false; } int m_tag = 0; };
class CCActionInterval : public CCAction { public: float getElapsed() { return m_elapsed; } virtual float getDuration() { return m_duration; } float m_elapsed = 0, m_duration = 0; };
using SEL_MenuHandler = void (CCObject::*)(CCObject*);
#define menu_selector(f) (static_cast<cocos2d::SEL_MenuHandler>(reinterpret_cast<void (cocos2d::CCObject::*)(cocos2d::CCObject*)>(&f)))
#define schedule_selector(f) (&f)
class CCNode : public CCObject {
public:
    virtual bool init() { return true; }
    virtual void update(float) {}
    void scheduleUpdate() {}
    template <class F> void schedule(F, float = 0) {}
    template <class F> void unschedule(F) {}
    void addChild(CCNode*, int = 0) {}
    void removeFromParent() {}
    float m_px = 0, m_py = 0, m_scale = 1.f; // stored so that tests/verify_sim_test.cpp can build a fake game
    void setPosition(CCPoint p) { m_px = p.x; m_py = p.y; }
    void setPositionX(float v) { m_px = v; }
    void setPositionY(float v) { m_py = v; }
    CCPoint getPosition() { return {m_px, m_py}; }
    CCNode* getParent() { return nullptr; }
    bool m_actionsPaused = false;   // v0.4.13: CCActionManager::pauseTarget / resumeTarget
    double m_actionElapsed = 0;     // v0.4.13: how far the manager has moved this node's actions (only for nodes a test registers)
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS
    CCArray* getChildren() { return m_children.m_items.empty() ? nullptr : &m_children; }   // v0.4.12 (optional): the census of the player's nodes
    unsigned numberOfRunningActions() { return m_runningActions; }
    CCArray m_children;
    unsigned m_runningActions = 0;
#endif
    CCPoint convertToWorldSpace(CCPoint const& p) { return p; }   // the real ones: cocos2d-x CCNode
    CCPoint convertToNodeSpace(CCPoint const& p) { return p; }
    float getPositionX() { return m_px; }
    float getPositionY() { return m_py; }
    float getRotation() { return m_nodeRotation; }
    void setRotation(float r) { m_nodeRotation = r; }
    float m_nodeRotation = 0;
    void setScale(float v) { m_scale = v; }
    float getScale() const { return m_scale; }
    float getScaleX() const { return m_scale; }
    float getScaleY() const { return m_scale; }
    void setAnchorPoint(CCPoint) {}
    void ignoreAnchorPointForPosition(bool) {}
    void setVisible(bool v) { m_vis = v; }
    bool isVisible() const { return m_vis; }
    bool m_vis = true;
    void setTag(int) {}
    int getTag() { return 0; }
    CCSize getContentSize() { return {}; }
    void setContentSize(CCSize) {}
    CCNode* getChildByID(char const*) { return nullptr; }
    template <class T> T* getChildByType(int) { return nullptr; }
    void updateLayout() {}
    void setID(std::string const&) {}
    template <class A> void addChildAtPosition(CCNode*, A, CCPoint = CCPoint(), bool = true) {}
    static CCNode* create() { return new CCNode; }
};
class CCLayer : public CCNode {};
class CCLayerColor : public CCLayer { public: static CCLayerColor* create(ccColor4B, float, float) { return new CCLayerColor; } };
class CCSprite : public CCNode { public: static CCSprite* create(char const* = nullptr) { return new CCSprite; } void setColor(ccColor3B) {} void setOpacity(uint8_t) {} };
class CCMenu : public CCLayer { public: static CCMenu* create() { return new CCMenu; } };
class CCLabelBMFont : public CCSprite {
public:
    static CCLabelBMFont* create(char const*, char const*) { return new CCLabelBMFont; }
    void setString(char const*) {}
    void setColor(ccColor3B) {}
    void setOpacity(uint8_t) {}
    void limitLabelWidth(float, float, float) {}
};
class CCDrawNode : public CCNode {
public:
    static CCDrawNode* create() { return new CCDrawNode; }
    void drawPolygon(CCPoint*, unsigned, ccColor4F const&, float, ccColor4F const&) {}
    void drawSegment(CCPoint const&, CCPoint const&, float, ccColor4F const&) {}
    void drawDot(CCPoint const&, float, ccColor4F const&) {}
    void clear() {}
};
class CCTexture2D : public CCObject {};
class CCTextureCache { public: static CCTextureCache* get() { static CCTextureCache c; return &c; } CCTexture2D* addImage(char const*, bool skipSuffix) { (void)skipSuffix; return nullptr; } };
class CCMenuItem : public CCNode { public: virtual void setEnabled(bool) {} };   // cocos2d::CCMenuItem::setEnabled (v0.4.8: the Save point button)
class CCMenuItemSprite : public CCMenuItem { public: void setNormalImage(CCNode*) {} };
// (CCArray: defined before CCNode)
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS
class CCDictionary : public CCObject {   // v0.4.12 (optional): the player's internal actions are a dictionary keyed by int
public:
    unsigned count() { return unsigned(m_items.size()); }
    CCArray* allKeys() { m_keys.m_items.clear(); for (auto& kv : m_items) m_keys.m_items.push_back(new CCInteger(kv.first)); return &m_keys; }
    CCObject* objectForKey(intptr_t k) { auto it = m_items.find(int(k)); return it == m_items.end() ? nullptr : it->second; }
    std::map<int, CCObject*> m_items;
    CCArray m_keys;
};
// the scheduler's action manager keeps its running actions in a hash table (uthash): one element per target
struct _ccArray { unsigned int num = 0, max = 0; CCObject** arr = nullptr; };
struct UT_hash_handle { void* next = nullptr; };
struct _hashElement { _ccArray* actions = nullptr; CCObject* target = nullptr; unsigned actionIndex = 0; UT_hash_handle hh; };
#endif   // v0.4.4: tests put objects into it (CCArrayExt below returns them)
class CCScheduler { public: bool isTargetPaused(CCObject*) { return false; } void pauseTarget(CCObject*) {} void resumeTarget(CCObject*) {} };
class CCScene : public CCNode {};
class CCActionManager {
public:
    virtual ~CCActionManager() = default;
    virtual void update(float dt) {
        updates()++; time() += double(dt);
        for (auto* n : animated()) if (!n->m_actionsPaused) n->m_actionElapsed += double(dt);
    }
    static std::vector<CCNode*>& animated() { static std::vector<CCNode*> v; return v; }   // v0.4.13: the nodes with an action that a test watches
    void pauseTarget(CCObject* t) { static_cast<CCNode*>(t)->m_actionsPaused = true; }
    void resumeTarget(CCObject* t) { static_cast<CCNode*>(t)->m_actionsPaused = false; }
    static long& updates() { static long n = 0; return n; }
    static double& time() { static double t = 0; return t; }   // v0.4.12: the seconds the manager was moved by (tests)
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS
protected:
    _hashElement* m_pTargets = nullptr;   // v0.4.12 (optional): protected, as in cocos2d-x
#endif
};   // v0.3.7: counts the calls, so a fake game can depend on "game time" that the action manager measures
class CCDirector { public: static CCDirector* get() { static CCDirector d; return &d; } CCSize getWinSize() { return {569, 320}; } CCScene* getRunningScene() { return nullptr; } CCScheduler* getScheduler() { static CCScheduler s; return &s; } CCActionManager* getActionManager() { static CCActionManager a; return &a; }
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS
    float getDeltaTime() { return 1.f / 60.f; } unsigned getTotalFrames() { return 7; }   // v0.4.12 (optional)
#endif
};
}  // namespace cocos2d

namespace geode {
enum class Anchor { Center, TopLeft, Top, TopRight, Right, BottomRight, Bottom, BottomLeft, Left };
template <class T> struct Ref {
    T* p = nullptr;
    Ref() = default;
    Ref(T* x) : p(x) {}
    Ref& operator=(T* x) { p = x; return *this; }
    T* operator->() const { return p; }
    T* data() const { return p; }
    explicit operator bool() const { return p; }
};
template <class T> struct Result {
    bool isErr() const { return false; }
    T unwrap() { return {}; }
};
struct Keybind {};
enum class NotificationIcon { Success, Error };
class Notification { public: static Notification* create(std::string const&, NotificationIcon) { return new Notification; } void show() {} };
#ifndef GDFWR_STUB_NO_MODLIST_MEMBERS
struct VersionInfo { std::string toVString() const { return "v1.0.0"; } };
struct Hook { std::string name; bool enabled = true; std::string getDisplayName() const { return name; } bool isEnabled() const { return enabled; } };
#endif
class Mod {
public:
    static Mod* get() { static Mod m; return &m; }
    // Tests can change a number setting through stubInts(); the defaults are the ones of mod.json.
    static std::map<std::string, int64_t>& stubInts() {
        static std::map<std::string, int64_t> m{{"max-checkpoints", 3000}, {"search-reach", 12}, {"repair-max-shift", 10}, {"full-scan-top", 0}, {"probe-focus-tick", 0}};
        return m;
    }
    static std::map<std::string, bool>& stubBools() {   // v0.3.0: the defaults of mod.json (a setting that is not listed is false)
        static std::map<std::string, bool> m{{"count-untrusted-recording", true}, {"fast-converge", true}, {"trace-playback", true}, {"silent-step-fix", true}, {"ask-before-reanalyze", true}, {"probe-enabled", true}, {"silent-use-adopted", true}, {"silent-anticheat-verify", true}, {"fw-accept-transient", true}};
        return m;
    }
    static std::map<std::string, std::string>& stubStrings() {   // v0.3.3: string settings (a setting that is not listed is "")
        static std::map<std::string, std::string> m{{"silent-step-mode", "auto"}, {"ring-style", "tinted"}};
        return m;
    }
    static std::map<std::string, double>& stubDoubles() {
        static std::map<std::string, double> m{{"ring-hold", 1.0}, {"ring-fade", 2.0}};
        return m;
    }
<<<<<<< HEAD
=======
    template <class T> void setSettingValue(std::string const& key, T v) {
        if constexpr (std::is_same_v<T, bool>) stubBools()[key] = v;
    }
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    template <class T> T getSettingValue(std::string const& key) {
        if constexpr (std::is_same_v<T, int64_t>) { auto it = stubInts().find(key); return it != stubInts().end() ? it->second : 3000; }
        else if constexpr (std::is_same_v<T, bool>) { auto it = stubBools().find(key); return it != stubBools().end() ? it->second : false; }
        else if constexpr (std::is_same_v<T, double>) { auto it = stubDoubles().find(key); return it != stubDoubles().end() ? it->second : 0.0; }
        else if constexpr (std::is_same_v<T, std::string>) { auto it = stubStrings().find(key); return it != stubStrings().end() ? it->second : std::string(); }
        else return T{};
    }
    std::string expandSpriteName(std::string_view name) { return "clirfan.gdfwr/" + std::string(name); }
#ifndef GDFWR_STUB_NO_MODLIST_MEMBERS   // v0.4.11: the list of loaded mods and their hooks (OPTIONAL bindings: src/game/Probe.cpp probeModsText compiles with and without them)
    std::string stubId = "clirfan.gdfwr";
    mutable std::vector<Hook> stubHooks;   // a test fills them in
    std::string getID() const { return stubId; }
    VersionInfo getVersion() const { return {}; }
    bool isEnabled() const { return true; }
    std::vector<Hook*> getHooks() const { std::vector<Hook*> v; for (auto& h : stubHooks) v.push_back(&h); return v; }
    // a second mod of the game, with hooks, for the list of mods (the first one in the list is this mod)
    static Mod* stubOther() {
        static Mod* m = [] { auto* x = new Mod; x->stubId = "other.mod"; x->stubHooks = {{"PlayerObject::collidedWithObject", true}, {"MenuLayer::init", true}, {"GJBaseGameLayer::processCommands", false}}; return x; }();
        return m;
    }
#endif
    asp::fs::Path getSaveDir() { return {}; }
    static std::map<std::string, int64_t>& stubSaved() { static std::map<std::string, int64_t> m; return m; }   // v0.4.4: integers are kept (the probe saves the adopted silent set-up)
    template <class T> T getSavedValue(std::string const& k, T fallback) {
        if constexpr (std::is_integral_v<T>) { auto it = stubSaved().find(k); return it != stubSaved().end() ? T(it->second) : fallback; }
        else return fallback;
    }
<<<<<<< HEAD
    template <class T> void setSettingValue(std::string const& key, T const& v) { if constexpr (std::is_same_v<T, bool>) stubBools()[key] = v; }
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    template <class T> void setSavedValue(std::string const& k, T const& v) { if constexpr (std::is_integral_v<T>) stubSaved()[k] = int64_t(v); }
};
class Loader {
public:
    static Loader* get() { static Loader l; return &l; }
    std::string getGameVersion() { return "2.2091"; }
    bool isModLoaded(std::string const&) { return false; }
#ifndef GDFWR_STUB_NO_MODLIST_MEMBERS
    std::vector<Mod*> getAllMods() { return {Mod::get(), Mod::stubOther()}; }
#endif
};
template <class C> void listenForKeybindSettingPresses(std::string, C&&) {}
namespace file {
enum class PickMode { OpenFile, SaveFile };
struct FilePickOptions {
    struct Filter { std::string description; std::unordered_set<std::string> files; };
    std::optional<asp::fs::Path> defaultPath;
    std::vector<Filter> filters;
};
struct PickFuture {};
inline PickFuture pick(PickMode, FilePickOptions const&) { return {}; }
}  // namespace file
namespace async { template <class F, class C> void spawn(F, C&&) {} }
namespace utils::clipboard { inline bool write(std::string const&) { return true; } }
namespace log {
template <class... A> void debug(char const*, A&&...) {}
template <class... A> void info(char const*, A&&...) {}
template <class... A> void warn(char const*, A&&...) {}
template <class... A> void error(char const*, A&&...) {}
}  // namespace log
}  // namespace geode

// ---- Geometry Dash classes (members used by the glue) ----
struct gd { };
#define GEODE_IS_WINDOWS
struct PlatformToolbox { static void showCursor() {} static void hideCursor() {} };   // optional bindings: src/ui/Cursor.cpp compiles without them
class FLAlertLayer : public cocos2d::CCNode {
public:
    static FLAlertLayer* create(char const*, std::string, char const*) { return new FLAlertLayer; }
    void show() {}
};
inline void createQuickPopup(char const*, std::string const&, char const*, char const*, std::function<void(FLAlertLayer*, bool)>) {}
namespace geode {
// Geode 6: geode::NineSlice (CCNodeRGBA). Insets are {top, right, bottom, left} in points; create(file, rect, insets).
class NineSlice : public cocos2d::CCNode {
public:
    struct Insets { float top, right, bottom, left; };
    static NineSlice* create(std::string const&, cocos2d::CCRect const& = {}, Insets const& = {0, 0, 0, 0}) { return new NineSlice; }
    void setInsets(Insets const&) {}
    void setOpacity(uint8_t) {}
    void setColor(cocos2d::ccColor3B) {}
};
class Popup : public FLAlertLayer {
public:
    bool init(float, float, std::string const& = "GJ_square01.png", cocos2d::CCRect = {}) { return true; }   // Geode 6: init(width, height, bg, bgRect)
    void setTitle(std::string const&) {}
    virtual void onClose(cocos2d::CCObject*) {}
protected:
    cocos2d::CCLayer* m_mainLayer = nullptr;
    cocos2d::CCMenu* m_buttonMenu = nullptr;
    NineSlice* m_bgSprite = nullptr;
    cocos2d::CCNode* m_closeBtn = nullptr;
    void setCloseButtonSpr(cocos2d::CCNode*, float = 1.f) {}
};
class ScrollLayer : public cocos2d::CCLayer {
public:
    static ScrollLayer* create(cocos2d::CCSize) { return new ScrollLayer; }
    void moveToTop() {}
    cocos2d::CCLayer* m_contentLayer = nullptr;
};
}  // namespace geode
class ButtonSprite : public cocos2d::CCSprite {
public:
    static ButtonSprite* create(char const*) { return new ButtonSprite; }
    static ButtonSprite* create(char const*, char const*, char const*, float) { return new ButtonSprite; }
};
enum class CircleBaseColor { Green, Pink, Blue, Cyan, Gray };
enum class CircleBaseSize { Tiny, Small, Medium, MediumAlt, Big };
class CircleButtonSprite : public cocos2d::CCSprite {
public:
    static CircleButtonSprite* create(cocos2d::CCNode*, CircleBaseColor = CircleBaseColor::Green, CircleBaseSize = CircleBaseSize::Medium) { return new CircleButtonSprite; }
};
inline std::string operator""_spr(char const* s, size_t n) { return "clirfan.gdfwr/" + std::string(s, n); }
class CCMenuItemSpriteExtra : public cocos2d::CCMenuItemSprite {
public:
    static CCMenuItemSpriteExtra* create(cocos2d::CCNode*, cocos2d::CCObject*, cocos2d::SEL_MenuHandler) { return new CCMenuItemSpriteExtra; }
};
enum class PlayerButton { Jump = 1, Left = 2, Right = 3 };
class FMODAudioEngine {
public:
    static FMODAudioEngine* sharedEngine() { static FMODAudioEngine e; return &e; }
    void playEffect(std::string const&, float, float, float) {}
};
struct SeedValueRSV { int v = 0; int value() const { return v; } SeedValueRSV& operator=(int x) { v = x; return *this; } };   // v0.4.6: holds a value (the attempt counters are written back)
struct GJGameLevel {
    std::string m_levelString, m_levelName;
    SeedValueRSV m_levelID;
    int m_levelVersion = 0;
#ifndef GDFWR_STUB_NO_ATTEMPT_MEMBERS
    SeedValueRSV m_attempts;                   // v0.4.6 (optional binding): the level's total attempts. Bridge.cpp resetLevelNoAttempt compiles with and without it
#endif
    bool isPlatformer() { return false; }
};
#ifndef GDFWR_STUB_NO_PROBE_MEMBERS   // v0.4.4: the members of the GD 2.2 bindings (docs.geode-sdk.org) that the probe reads; all OPTIONAL: src/game/Probe.cpp must also compile without them
enum class GameObjectType { Solid = 0, Hazard = 2, Decoration = 7 };
// v0.4.11: the oriented box of a rotated object; the member names are the ones this code TRIES (the real OBB2D may differ: the dump then writes the raw numbers only)
struct OBB2D : cocos2d::CCNode { cocos2d::CCPoint m_center, m_p1, m_p2, m_p3, m_p4; float m_rotation = 0, m_width = 0, m_height = 0, m_extra[3] = {0, 0, 0}; };
struct GameObject : cocos2d::CCNode {
    int m_objectID = 0;
    GameObjectType m_objectType = GameObjectType::Solid;
    cocos2d::CCRect m_objectRect;
    OBB2D* m_orientedBox = nullptr;
    bool m_isObjectRectDirty = false, m_isActivated = false, m_isDisabled = false, m_isDisabled2 = false, m_isGroupDisabled = false, m_isNoTouch = false, m_isHide = false,
         m_isInvisible = false, m_isPassable = false, m_shouldDeactivate = false, m_skipVisibilityCulling = false, m_useObjectRect = false, m_hasExtendedCollision = false;
    int m_innerSectionIndex = 0, m_middleSectionIndex = 0, m_outerSectionIndex = 0, m_enabledGroupsCounter = 0;
};
#else
struct GameObject : cocos2d::CCNode { int m_objectID = 0; };
#endif
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS
struct GJActionManager : cocos2d::CCNode { cocos2d::CCDictionary* m_internalActions = nullptr; };   // v0.4.12 (optional)
#endif
struct PlayerObject : GameObject {      // v0.4.11: like the real class, a GameObject (m_objectRect, m_orientedBox ... for the probe)
    std::map<int, bool> m_holdingButtons;  // 2.2091 a map keyed by PlayerButton, not an array
#ifndef GDFWR_STUB_NO_PROBE_MEMBERS
    GameObject* m_lastActivatedPortal = nullptr;   // v0.4.11 probe (optional)
#endif
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS   // v0.4.12: the members that src/game/Hidden.cpp reads (all OPTIONAL: it must also compile without a single one of them)
    double m_slopeRotation = 0, m_slideSlopeAngle = 0, m_totalTime = 0, m_slopeStartTime = 0, m_slopeEndTime = 0, m_lastLandTime = 0, m_lastJumpTime = 0, m_slopeCenterOffset = 0;
    float m_slopeAngle = 0, m_slopeAngleRadians = 0, m_rotationSpeed = 0, m_rotateSpeed = 0, m_lastRotation = 0, m_lastMovedTime = 0;
    bool m_isRotating = false, m_isOnSlope = false, m_wasOnSlope = false, m_isCollidingWithSlope = false, m_slopeIsDownhill = false;
    int m_slopeJumpCount = 0, m_stateOnGround = 0, m_collidingWithSlopeId = 0;
    GameObject* m_currentSlope = nullptr;
    std::unordered_map<int, GameObject*> m_potentialSlopeMap;
    cocos2d::CCNode* m_mainLayer = nullptr;
    cocos2d::CCSprite* m_iconSprite = nullptr;
    GJActionManager* m_actionManager = nullptr;
#endif
    double m_yVelocity = 0;
    float m_playerSpeed = 0, m_gravityMod = 1;
    bool m_isUpsideDown = false, m_isSideways = false, m_isShip = false, m_isBird = false, m_isBall = false, m_isDart = false, m_isRobot = false,
        m_isSpider = false, m_isSwing = false, m_isOnGround = false, m_isDashing = false, m_isGoingLeft = false, m_isDead = false;   // initialised: the state hash reads them
};
struct GJGameState {
    double m_levelTime = 0; float m_timeWarp = 1; bool m_isDualMode = false;
#ifndef GDFWR_STUB_NO_HIDDEN_MEMBERS   // v0.4.12 (optional, read by src/game/Hidden.cpp)
    double m_totalTime = 0; unsigned m_commandIndex = 0, m_pauseCounter = 0; std::unordered_map<int, int> m_tweenActions; std::vector<int> m_dynamicMoveActions; cocos2d::CCPoint m_cameraPosition;
#endif
};
<<<<<<< HEAD
struct PlayerCheckpoint : cocos2d::CCObject { cocos2d::CCPoint m_position; };            // 2.2091
=======
struct PlayerCheckpoint : cocos2d::CCObject { cocos2d::CCPoint m_position; };
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
struct CheckpointObject : cocos2d::CCObject { GJGameState m_gameState; PlayerCheckpoint* m_player1Checkpoint = nullptr; };
struct LevelSettingsObject { bool m_twoPlayerMode = false, m_startDual = false; };
struct EndPortalObject : GameObject {};
namespace geode { template <class T, class U> T typeinfo_cast(U* p) { return dynamic_cast<T>(p); } }
template <class T> struct CCArrayExtImpl { std::vector<T> v; auto begin() { return v.begin(); } auto end() { return v.end(); } };
template <class T> CCArrayExtImpl<T> CCArrayExt(cocos2d::CCArray* a) { CCArrayExtImpl<T> r; if (a) for (auto* p : a->m_items) r.v.push_back(static_cast<T>(p)); return r; }
class GJBaseGameLayer : public cocos2d::CCLayer {
public:
    PlayerObject* m_player1 = nullptr; PlayerObject* m_player2 = nullptr;
    GJGameState m_gameState; LevelSettingsObject* m_levelSettings = nullptr;
    cocos2d::CCArray* m_objects = nullptr; cocos2d::CCNode* m_objectLayer = nullptr;
    bool m_isPracticeMode = false; cocos2d::CCArray* m_checkpointArray = nullptr;
    GJGameLevel* m_level = nullptr; cocos2d::CCNode* m_uiLayer = nullptr;
    bool m_isPlatformer = false;
    bool m_levelEndAnimationStarted = false;   // 2.2091 GJBaseGameLayer
    EndPortalObject* m_endPortal = nullptr;    // 2.2091 GJBaseGameLayer
    virtual void handleButton(bool, int, bool) {}
    virtual void processCommands(float, bool, bool) {}  // 2.2091 (dt, isHalfTick, isLastTick)
    bool m_started = false;                    // 2.2091 GJBaseGameLayer
#ifndef GDFWR_STUB_NO_PROBE_MEMBERS
    // v0.4.4 probe: the documented member names and types of GJBaseGameLayer (docs.geode-sdk.org, 2.2081); the probe reads them through `requires`
    bool m_ignoreDamage = false, m_resetActiveObjects = false, m_objectsDeactivated = false, m_isBetweenSteps = false, m_startOptimization = false, m_freezeStartCamera = false;
    int m_leftSectionIndex = 0, m_rightSectionIndex = 0, m_bottomSectionIndex = 0, m_topSectionIndex = 0;
    std::vector<GameObject*> m_activeObjects, m_hazardCollisionObjects, m_solidCollisionObjects, m_disabledObjects;
    int m_activeObjectsCount = 0, m_activeObjectsIndex = 0, m_hazardCollisionObjectsCount = 0, m_hazardCollisionObjectsIndex = 0, m_solidCollisionObjectsCount = 0,
        m_solidCollisionObjectsIndex = 0, m_disabledObjectsCount = 0, m_currentStep = 0, m_tickIndex = 0, m_clickIndex = 0;
    double m_timePlayed = 0, m_timestamp = 0;
    float m_cameraUnzoomedX = 0, m_cameraWidth = 0, m_halfCameraWidth = 0, m_sectionXFactor = 0, m_sectionYFactor = 0;
    std::vector<std::vector<std::vector<GameObject*>*>*> m_sections, m_nonEffectObjects;
    std::vector<std::vector<int>*> m_sectionSizes, m_nonEffectObjectsSizes;
    int updateAllObjectSectionCalls = 0, preUpdateVisibilityCalls = 0, updateVisibilityCalls = 0;
    void updateAllObjectSection() { updateAllObjectSectionCalls++; }
    void preUpdateVisibility(float) { preUpdateVisibilityCalls++; }
    virtual void updateVisibility(float) { updateVisibilityCalls++; }
#endif
#ifndef GDFWR_STUB_NO_UPDATE_MEMBERS             // tests/syntax_check.sh also compiles Bridge.cpp with this defined: the two members are OPTIONAL
    float m_extraDelta = 0.f;                  // v0.3.3: OPTIONAL bindings (Bridge.cpp normaliseUpdateState compiles with and without them): the leftover frame time ...
    int m_resumeTimer = 0;                     // ... and the resume timer of update()
#endif
    void update(float) override {}             // 2.2091 GJBaseGameLayer::update
};
class PlayLayer : public GJBaseGameLayer {
public:
    static PlayLayer*& current() { static PlayLayer* p = nullptr; return p; }   // tests/verify_sim_test.cpp sets this
    static PlayLayer* get() { return current(); }
    virtual void setupHasCompleted() {}
    virtual void resetLevel() {}
    virtual void resetLevelFromStart() {}
    virtual void levelComplete() {}
    virtual void destroyPlayer(PlayerObject*, GameObject*) {}
    virtual void storeCheckpoint(CheckpointObject*) {}
    virtual void removeCheckpoint(bool) {}
    virtual void removeAllCheckpoints() {}
    virtual void pauseGame(bool) {}
    virtual void resume() {}
    virtual void onQuit() {}
    virtual void checkForEnd() {}
    bool m_isPaused = false;                   // 2.2091 PlayLayer
#ifndef GDFWR_STUB_NO_ATTEMPT_MEMBERS
    int m_attempts = 0;                        // v0.4.6 (optional binding): the attempt counter of the play layer
#endif
#ifndef GDFWR_STUB_NO_PROBE_MEMBERS
    bool m_damageVerified = false, m_passedIntegrity = false, m_isIgnoreDamageEnabled = false, m_inResetDelay = false;   // v0.4.4 probe (optional)
#endif
    GameObject* m_anticheatSpike = nullptr;    // OPTIONAL binding: Bridge.cpp isAnticheatSpike compiles with and without it (see tests/verify_sim.sh)
    virtual void startGame() {}
    void playEndAnimationToPos(cocos2d::CCPoint) {}
    virtual void togglePracticeMode(bool on) { m_isPracticeMode = on; }   // v0.3.7: virtual so that a fake game can react to the mode
    virtual CheckpointObject* createCheckpoint() { return nullptr; }
    virtual void loadFromCheckpoint(CheckpointObject*) {}
};
class PauseLayer : public cocos2d::CCLayer {
public:
    virtual void customSetup() {}
    virtual void onQuit(cocos2d::CCObject*) {}
    void onResume(cocos2d::CCObject*) {}
};
#define $modify(Name, Base) Name : public Base
#define $on_game(x) static void on_game_##x()
namespace geode { namespace prelude {
using namespace cocos2d;
using namespace geode;
} }
