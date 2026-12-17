// The GDFWR look (v0.4.4): the textures of resources/ (btn_*, icon_*, base_*, hud_*) and the helpers that build the pieces of the UI from them.
//
// Units. Every texture is drawn at UHD (4x). Geode takes the file of resources/ as the UHD picture and makes the HD (2x) and the low (1x) one itself,
// so a texture is always (pixels / 4) POINTS big in the game, whatever quality the player runs. Every size and inset in this file is written in
// source PIXELS (the numbers of the texture README) and divided by kUhd where the game needs points.
//
// Nine-slice. Geode 6 does not use CCScale9Sprite for this: geode::NineSlice takes its insets as {top, right, bottom, left} in points and has no
// "centre rect". A slice that is asked to be smaller than its insets would crop its corners, so fit() makes the slice at least as big as its insets
// and scales the whole node down instead (corners never distort).
//
// Missing files. Nothing here may crash or vanish when a texture cannot be loaded: every builder says so by returning the old game-button look
// (ButtonSprite / CircleButtonSprite) or nullptr (decorations only).
#pragma once
#include <Geode/Geode.hpp>
#include <Geode/ui/NineSlice.hpp>

#include <string>

namespace gdfwr::ui::skin {

enum class Look { Normal, On, Off };   // Off = disabled (grey), On = toggled on / active

inline constexpr float kUhd = 4.f;

// A nine-slice texture: its size and its insets, all in source pixels, in the order of the README (left / top / right / bottom).
struct Slice { float w, h, l, t, r, b; };
inline constexpr Slice kPanel      {512, 320, 56, 56, 56, 64};   // the bottom inset is larger: it carries the hard drop shadow, which must not stretch
inline constexpr Slice kPanelSmall {256, 192, 44, 44, 44, 52};
inline constexpr Slice kInset      {512, 192, 40, 40, 40, 40};
inline constexpr Slice kChip       {256,  96, 40, 40, 40, 40};   // hud_chip, hud_chip_active
inline constexpr Slice kRecPill    {256,  96, 40, 40, 40, 40};
inline constexpr Slice kBtnWide    {384, 128, 56, 48, 56, 52};   // btn_wide, btn_wide_on, btn_wide_off
// The README says 20/20/20/20 for the 40 px bars and 12/12/12/12 for the 24 px track: a vertical centre of 0 px. A slice with no centre cannot
// grow taller and divides by zero when the node is resized, so the insets here leave a 2 px centre. Only the width stretches either way.
inline constexpr Slice kProgress   {256,  40, 20, 19, 20, 19};

// What the panel texture leaves free inside its border, in points (measured from hud_panel.png: border 19 / 22 / 19 / 26 px, the bottom one
// includes the shadow). Content must stay inside these.
inline constexpr float kPadL = 5.f, kPadT = 5.5f, kPadR = 5.f, kPadB = 6.75f;

inline constexpr float kTextBtnH = 28.f;   // a text button is this high (btn_wide needs 25 pt to keep its corners)

// "btn_play" -> "clirfan.gdfwr/btn_play.png"
std::string tex(std::string const& base);
// True when the texture loads (checked once per name).
bool available(std::string const& base);

// A nine-slice of `base` of exactly `target` points (see fit); nullptr when the texture cannot be loaded.
geode::NineSlice* nineSlice(std::string const& base, Slice const& s, cocos2d::CCSize target);
// Resizes a slice made by nineSlice(): target is the size on screen in points, the corners keep their proportions.
void fit(geode::NineSlice* n, Slice const& s, cocos2d::CCSize target);

// Background of a popup: the game's own square when the texture is missing, so Popup::init never gets a file that does not load.
struct Bg {
    std::string file;
    Slice const* slice = nullptr;   // null = the game's square, nothing to adjust
};
Bg panelBg();
Bg smallPanelBg();
// Call right after Popup::init(w, h, bg.file): gives the background its insets.
void finishBg(geode::NineSlice* bgSprite, Bg const& bg);

// Round button (btn_<icon>[_on|_off]) whose visible circle is `bodyPt` wide. The node is a square box: that is the touch area of the button.
cocos2d::CCNode* iconButton(std::string const& icon, Look look, float bodyPt);
// Text button on btn_wide: the width follows the text. `height` is the size on screen (>= kTextBtnH keeps the corners).
cocos2d::CCNode* textButton(std::string const& text, Look look = Look::Normal, float height = kTextBtnH);
// A row of the panel: a chip (hud_chip, hud_chip_active when On) with the round icon on the left and the caption next to it. The box is the touch area.
cocos2d::CCNode* chipButton(std::string const& icon, std::string const& caption, Look look, float width, float height);
// White dot (hud_dot) tinted with `colour`; nullptr when the texture is missing.
cocos2d::CCSprite* dot(cocos2d::ccColor3B colour, float diameterPt);

// The visible chip / pill sits a little above the middle of its picture (the shadow takes the bottom): this is that offset in units of the height.
inline constexpr float kChipLift = 0.036f;

}  // namespace gdfwr::ui::skin
