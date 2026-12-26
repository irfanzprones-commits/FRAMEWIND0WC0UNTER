#include "Skin.hpp"

#include <algorithm>
#include <map>

using namespace geode::prelude;

namespace gdfwr::ui::skin {
namespace {

// btn_<name>_on.png exists for these only (texture README); every other button has the normal and the _off picture.
bool hasOn(std::string const& n) {
    static char const* k[] = {"analyze", "eye", "pause", "pitch", "play", "record", "replay", "settings"};
    for (auto s : k) if (n == s) return true;
    return false;
}

ccColor3B labelColour(Look l) {
    switch (l) {
        case Look::Off: return ccColor3B{196, 206, 206};
        case Look::On: return ccColor3B{150, 255, 230};
        default: return ccColor3B{255, 255, 255};
    }
}

NineSlice::Insets insetsOf(Slice const& s) { return NineSlice::Insets{s.t / kUhd, s.r / kUhd, s.b / kUhd, s.l / kUhd}; }

// The picture is 256 px wide and the circle is 228 px of it: 1 / 0.89.
constexpr float kCanvasPerBody = 256.f / 228.f;
// The circle sits 6.5 px above the middle of its 256 px picture (the shadow takes the bottom).
constexpr float kBodyLift = 6.5f / 256.f;

}  // namespace

std::string tex(std::string const& base) { return Mod::get()->expandSpriteName(base + ".png"); }

bool available(std::string const& base) {
    static std::map<std::string, bool> seen;   // a file does not appear or disappear while the game runs
    auto it = seen.find(base);
    if (it != seen.end()) return it->second;
    bool ok = CCTextureCache::get()->addImage(tex(base).c_str(), false) != nullptr;   // false: do not skip the -hd / -uhd suffix
    seen[base] = ok;
    return ok;
}

void fit(NineSlice* n, Slice const& s, CCSize target) {
    float minW = (s.l + s.r) / kUhd, minH = (s.t + s.b) / kUhd;
    float k = std::min({1.f, target.width / minW, target.height / minH});
    k = std::max(k, 0.05f);
    n->setScale(k);
    n->setContentSize(CCSize(target.width / k, target.height / k));
}

NineSlice* nineSlice(std::string const& base, Slice const& s, CCSize target) {
    if (!available(base)) return nullptr;
    auto n = NineSlice::create(tex(base), CCRect(), insetsOf(s));
    if (!n) return nullptr;
    n->setAnchorPoint({0.5f, 0.5f});
    fit(n, s, target);
    return n;
}

Bg panelBg() {
    if (available("hud_panel")) return {tex("hud_panel"), &kPanel};
    return {"GJ_square01.png", nullptr};
}
Bg smallPanelBg() {
    if (available("hud_panel_small")) return {tex("hud_panel_small"), &kPanelSmall};
    return {"GJ_square01.png", nullptr};
}
void finishBg(NineSlice* bgSprite, Bg const& bg) {
    if (bgSprite && bg.slice) bgSprite->setInsets(insetsOf(*bg.slice));
}

CCNode* iconButton(std::string const& icon, Look look, float bodyPt) {
    std::string base = look == Look::Off ? "btn_" + icon + "_off" : (look == Look::On && hasOn(icon)) ? "btn_" + icon + "_on" : "btn_" + icon;
    float canvas = bodyPt * kCanvasPerBody;
    auto box = CCNode::create();
    box->setContentSize(CCSize(canvas, canvas));
    box->setAnchorPoint({0.5f, 0.5f});
    CCNode* pic = nullptr;
    if (available(base)) pic = CCSprite::create(tex(base).c_str());
    if (!pic) {   // the picture cannot be loaded: the game's own round button with the name of the icon, so the button is never missing
        auto text = CCLabelBMFont::create(icon.c_str(), "bigFont.fnt");
        text->limitLabelWidth(24.f, 0.6f, 0.1f);
        pic = CircleButtonSprite::create(text, look == Look::Off ? CircleBaseColor::Gray : CircleBaseColor::Green, CircleBaseSize::Medium);
    }
    float w = pic->getContentSize().width;
    if (w > 0.f) pic->setScale(canvas / w);
    pic->setPosition({canvas * 0.5f, canvas * (0.5f - kBodyLift)});   // the circle (not the picture) is what sits in the middle of the box
    box->addChild(pic);
    return box;
}

CCNode* textButton(std::string const& text, Look look, float height) {
    float scale = height * 0.0185f;
    auto label = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");
    label->setScale(scale);
    float textW = label->getContentSize().width * scale;
    float w = std::max(textW + height * 1.1f, height * 2.2f);
    char const* base = look == Look::On ? "btn_wide_on" : look == Look::Off ? "btn_wide_off" : "btn_wide";
    auto bg = nineSlice(base, kBtnWide, CCSize(w, height));
    if (!bg) return ButtonSprite::create(text.c_str(), "bigFont.fnt", look == Look::Off ? "GJ_button_04.png" : "GJ_button_01.png", .7f);
    auto box = CCNode::create();
    box->setContentSize(CCSize(w, height));
    box->setAnchorPoint({0.5f, 0.5f});
    bg->setPosition({w * 0.5f, height * 0.5f});
    box->addChild(bg, 0);
    // the button body is 5.5 px above the middle of its 128 px picture
    label->setPosition({w * 0.5f, height * (0.5f + 5.5f / 128.f)});
    if (look == Look::On) label->setColor(ccColor3B{8, 52, 58});   // btn_wide_on is almost white: dark text
    else label->setColor(labelColour(look));
    label->limitLabelWidth(w - height * 0.8f, scale, 0.1f);
    box->addChild(label, 1);
    return box;
}

CCNode* chipButton(std::string const& icon, std::string const& caption, Look look, float width, float height) {
    auto chip = nineSlice(look == Look::On ? "hud_chip_active" : "hud_chip", kChip, CCSize(width, height));
    if (!chip) return ButtonSprite::create(caption.c_str(), "bigFont.fnt", look == Look::Off ? "GJ_button_04.png" : "GJ_button_01.png", .7f);
    auto box = CCNode::create();
    box->setContentSize(CCSize(width, height));
    box->setAnchorPoint({0.5f, 0.5f});
    chip->setPosition({width * 0.5f, height * (0.5f - kChipLift)});
    box->addChild(chip, 0);
    auto ic = iconButton(icon, look, height * 0.80f);
    ic->setPosition({height * 0.55f, height * 0.5f});
    box->addChild(ic, 1);
    float scale = height * 0.0150f;
    auto label = CCLabelBMFont::create(caption.c_str(), "bigFont.fnt");
    label->setAnchorPoint({0.f, 0.5f});
    label->setScale(scale);
    label->setColor(labelColour(look));
    label->setPosition({height * 1.12f, height * 0.5f});
    label->limitLabelWidth(width - height * 1.12f - height * 0.35f, scale, 0.1f);
    box->addChild(label, 1);
    return box;
}

CCSprite* dot(ccColor3B colour, float diameterPt) {
    if (!available("hud_dot")) return nullptr;
    auto d = CCSprite::create(tex("hud_dot").c_str());
    if (!d) return nullptr;
    d->setColor(colour);
    float w = d->getContentSize().width;
    if (w > 0.f) d->setScale(diameterPt / w);
    return d;
}

}  // namespace gdfwr::ui::skin
