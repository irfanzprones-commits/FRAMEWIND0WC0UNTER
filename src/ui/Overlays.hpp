// Small overlays and result views. All positions are fractions of the window size, so every element scales with the
// screen (Part 10: "if the GD screen becomes smaller, every box, button and element becomes smaller too").
#pragma once
#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/NineSlice.hpp>
#include <Geode/ui/ScrollLayer.hpp>

#include <functional>

#include "Cursor.hpp"
#include "core/Analysis.hpp"
#include "core/Metrics.hpp"

namespace gdfwr::ui {

// Recording HUD (Part 1, section 6). Never takes touches, so it can never swallow a game click (section 7).
class RecHud : public cocos2d::CCNode {
public:
    static RecHud* create();
    bool init() override;
    void update(float dt) override;
private:
    cocos2d::CCLabelBMFont* m_label = nullptr;
    geode::NineSlice* m_pill = nullptr;     // v0.4.4: hud_rec_pill behind the text, as wide as the text (null when the texture is missing)
    cocos2d::CCSprite* m_dot = nullptr;     // the dot at the left end of the pill, in the colour of the text
    float m_pillW = 0.f;
};

// Replay HUD (Part 9): bucket counters on the LEFT, precision readout BOTTOM LEFT, a ring at every action.
class ReplayHud : public cocos2d::CCNode {
public:
    static ReplayHud* create(int levelTicks);
    bool init(int levelTicks);
    void onAction(PlayLayer* pl, gdfwr::ReplayRing const& ring, cocos2d::CCPoint where);
    void clear();                // every ring that is on screen goes
    void resetAll();             // v0.4.8: the rings, the counters and the precision readout go back to the start of a playback
    void update(float dt) override;
private:
    // Rings are children of this HUD, but remember their position in the level so they can follow scrolling.
    struct Ring {
        geode::Ref<cocos2d::CCNode> node;
        cocos2d::CCSprite* sprite = nullptr;      // v0.3.6: the picture of the ring (resources/ring-tint.png in the colour of the window, or ring-button.png)
        cocos2d::CCDrawNode* draw = nullptr;      // only when the picture could not be loaded: the old thin circle, drawn again for every opacity
        cocos2d::CCLabelBMFont* text = nullptr;
        cocos2d::CCPoint level;
        bool follow = true;
        uint32_t colour = 0;
        float age = 0.f;
        float shown = -1.f;   // the opacity it was last drawn with
    };
    void refreshText();
    void layoutLine(int i);   // v0.4.4: puts the counter i (chip, dot, text) in place; the chip is as wide as its text
    void placeRing(Ring& r);
    void makeRingGraphic(Ring& r);
    void paintRing(Ring& r, float opacity);
    void onPitch(cocos2d::CCObject*);
    std::array<cocos2d::CCLabelBMFont*, gdfwr::kReplayBucketCount> m_lines{};
    std::array<geode::NineSlice*, gdfwr::kReplayBucketCount> m_chips{};   // v0.4.4: hud_chip behind each counter (null entries when the texture is missing)
    std::array<cocos2d::CCSprite*, gdfwr::kReplayBucketCount> m_dots{};   // hud_dot in the colour of the counter
    std::array<int, gdfwr::kReplayBucketCount> m_count{};
    std::vector<Ring> m_rings;
    float m_hold = gdfwr::kRingHoldDefault, m_fade = gdfwr::kRingFadeDefault;
    std::vector<double> m_windows;   // continuous widths (ticks) of the counted actions
    cocos2d::CCLabelBMFont* m_precision = nullptr;
    int m_levelTicks = 0;
    PlayLayer* m_pl = nullptr;
    double m_clock = -1.0;   // v0.4.8: the level clock at the last frame; when it goes BACK the level was restarted and this display belongs to the run before
};

// Progress and analysis overlay (Part 5, steps 1 and 4-5). Drives a job by calling pump() every frame.
class ProgressPopup : public geode::Popup {
public:
    struct Hooks {
        std::function<bool(double)> pump;      // runs for ~ms; true when the job is finished
        std::function<std::string()> status;   // text under the bar
        std::function<float()> progress;       // 0..1
        std::function<void()> cancel;          // the user pressed Cancel
        std::function<void()> done;            // finished OR cancelled (called once)
        std::function<void()> savePoint;       // v0.4.8: the user pressed Save point: stop now, keep what is measured and show it (the job decides how). No function = no button.
        std::function<bool()> canSavePoint;    // v0.4.8: true once there is something to keep; the button is grey until then
    };
    static ProgressPopup* create(std::string const& title, Hooks h);
protected:
    bool init(std::string const& title, Hooks h);
    void tick(float dt);
    void onClose(cocos2d::CCObject*) override;
    void onSavePoint(cocos2d::CCObject*);
private:
    void finish();
    CCMenuItemSpriteExtra* m_saveBtn = nullptr;   // v0.4.8
    bool m_saveOn = false;
    CursorLease m_cursor;   // v0.3.6: the pause menu is closed while this runs, so the game has hidden the cursor
    Hooks m_h;
    cocos2d::CCLabelBMFont* m_info = nullptr;
    cocos2d::CCLayerColor* m_bar = nullptr;   // only when the progress textures are missing: the old flat bar
    geode::NineSlice* m_fill = nullptr;       // v0.4.4: hud_progress_fill, resized to the progress (width)
    float m_barW = 0, m_barH = 0, m_elapsed = 0, m_cursorTimer = 0;
    bool m_finished = false;
};

// Result view (Part 5, step 6): summary on top, one row per click below. v0.3.2: `extraRows` (the comparison of the silent replay with the real
// playback, see core/Trace) are put in front of the summary.
class ResultPopup : public geode::Popup {
public:
    static ResultPopup* create(gdfwr::GdfwrFile const& f, std::vector<std::string> const& extraRows = {});
protected:
    bool init(gdfwr::GdfwrFile const& f, std::vector<std::string> const& extraRows);
    void onCopy(cocos2d::CCObject*);   // v0.3.6: the whole text to the clipboard, to paste it into a message
private:
    CursorLease m_cursor;
    std::string m_copyText;
};

// v0.3.2: a text popup that SCROLLS, with two buttons, for a long message (createQuickPopup cannot scroll: a long text pushes its buttons off the
// screen). The callback is called exactly once: true = the right button, false = the left button or any other way of closing the popup.
class ChoicePopup : public geode::Popup {
public:
    static ChoicePopup* create(std::string const& title, std::vector<std::string> const& rows, std::string const& noText, std::string const& yesText,
                               std::function<void(bool)> answer);
protected:
    bool init(std::string const& title, std::vector<std::string> const& rows, std::string const& noText, std::string const& yesText,
              std::function<void(bool)> answer);
    void onNo(cocos2d::CCObject*);
    void onYes(cocos2d::CCObject*);
    void onClose(cocos2d::CCObject*) override;
    void onCopy(cocos2d::CCObject*);
private:
    void answerOnce(bool yes);
    CursorLease m_cursor;   // v0.3.6: this question is asked while the analysis still holds the game, on a level that runs: no cursor without it
    std::function<void(bool)> m_answer;
    std::string m_copyText;
    bool m_answered = false;
};

std::string windowText(gdfwr::WindowResult const& w);  // "14 (5/8)" , "16+ (3/12+)" , "N/A"
std::string flagsText(uint32_t flags);

}  // namespace gdfwr::ui
