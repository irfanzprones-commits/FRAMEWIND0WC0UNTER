#include "Overlays.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

#include "core/FwView.hpp"   // explainLines
#include "core/Trace.hpp"
#include "PitchPopup.hpp"
#include "Skin.hpp"
#include "game/RingSound.hpp"
#include "game/State.hpp"

using namespace geode::prelude;

namespace gdfwr::ui {
namespace {
ccColor3B rgb(uint32_t c) { return ccColor3B{uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; }
CCLabelBMFont* label(char const* txt, char const* font, float scale, CCPoint anchor) {
    auto l = CCLabelBMFont::create(txt, font);
    l->setScale(scale);
    l->setAnchorPoint(anchor);
    return l;
}

// v0.3.6: how many characters of chatFont fit into `width` units at `scale`. Measured once from a sample text (the font is proportional), so the wrap
// width follows the font instead of a fixed number of characters (v0.3.5 wrapped at 150 / 135 characters, which is wider than a list on a small window).
size_t charsThatFit(float width, float scale) {
    static float perChar = 0.f;   // units per character at scale 1
    if (perChar <= 0.f) {
        constexpr char sample[] = "The silent replay died at tick 4318 (player x 1234.56, y 98.76) | click 12 press 14 (5/8) RELEASE 3";
        if (auto probe = CCLabelBMFont::create(sample, "chatFont.fnt")) perChar = probe->getContentSize().width / float(sizeof sample - 1);
        if (!(perChar > 1.f)) perChar = 5.5f;   // also the fallback when the font cannot be measured
    }
    return size_t(std::clamp(width / (perChar * scale * 1.08f), 20.f, 400.f));   // 8 % spare: a row of wide letters must not touch the edge
}

// v0.3.6: a list of text rows that scrolls, with its bottom-left corner at `corner` of `parent`.
// Geode 6 reworked ScrollLayer: the position of the list is now its CENTRE (anchor 0.5, 0.5), not its corner. v0.3.5 put the list at a corner offset
// and showed only the upper right quarter of it (the result and the failure log were cut at the left edge of the screen and ended halfway down).
// Setting the anchor point explicitly says which point of the list the position is, whatever an SDK version does by default.
ScrollLayer* addRowList(CCNode* parent, std::vector<std::string> const& rows, CCPoint corner, CCSize size, float rowH, float scale) {
    auto scroll = ScrollLayer::create(size);
    scroll->ignoreAnchorPointForPosition(false);
    scroll->setAnchorPoint({0.f, 0.f});
    scroll->setPosition(corner);
    constexpr float pad = 4.f;
    float total = std::max(size.height, rowH * float(rows.size()) + 6.f);
    scroll->m_contentLayer->setContentSize({size.width, total});
    for (size_t i = 0; i < rows.size(); i++) {
        auto l = label(rows[i].c_str(), "chatFont.fnt", scale, {0.f, 0.5f});
        float maxW = size.width - 2.f * pad;
        if (l->getContentSize().width * scale > maxW) l->limitLabelWidth(maxW, scale, 0.25f);   // a row is never wider than the list, whatever the wrap did
        l->setPosition({pad, total - rowH * (float(i) + 0.5f)});
        scroll->m_contentLayer->addChild(l);
    }
    scroll->moveToTop();
    parent->addChild(scroll);
    return scroll;
}

std::string joinRows(std::string const& title, std::vector<std::string> const& rows) {
    std::string t = title + "\n";
    for (auto const& r : rows) t += r + "\n";
    return t;
}

constexpr float kRingDiameter = 40.f;   // v0.3.6: the replay ring (the outer edge of its dark outline) in level units; the old thin circle was 30
}  // namespace

// ---- recording HUD ---------------------------------------------------------------------------------------------
RecHud* RecHud::create() {
    auto r = new RecHud();
    if (r->init()) { r->autorelease(); return r; }
    delete r;
    return nullptr;
}
bool RecHud::init() {
    if (!CCNode::init()) return false;
    auto win = CCDirector::get()->getWinSize();
    // v0.4.4: the text sits on a pill (hud_rec_pill) with a dot, top left. Both are decoration: without the textures the text is drawn as before.
    m_pill = skin::nineSlice("hud_rec_pill", skin::kRecPill, {win.height * 0.2f, win.height * 0.065f});
    if (m_pill) {
        m_pill->setAnchorPoint({0.f, 1.f});
        m_pill->setPosition({win.width * 0.008f, win.height * 0.992f});
        m_pill->setOpacity(190);
        m_pill->setVisible(false);
        this->addChild(m_pill, 0);
    }
    m_dot = skin::dot(ccColor3B{255, 110, 110}, win.height * 0.03f);
    if (m_dot) {
        m_dot->setPosition({win.width * 0.008f + win.height * 0.0325f, win.height * 0.992f - win.height * 0.0325f});
        m_dot->setVisible(false);
        this->addChild(m_dot, 1);
    }
    m_label = label("", "bigFont.fnt", 0.32f, m_pill ? CCPoint(0.f, 0.5f) : CCPoint(0.f, 1.f));
    if (m_pill) m_label->setPosition({win.width * 0.008f + win.height * 0.062f, win.height * 0.992f - win.height * 0.0325f});
    else m_label->setPosition({win.width * 0.012f, win.height * 0.985f});
    m_label->setOpacity(190);
    this->addChild(m_label, 2);
    this->scheduleUpdate();
    return true;
}
void RecHud::update(float dt) {
    auto& S = game::State::get();
    if (dt > 0.f && !S.sim.active) {  // frame-rate statistics for the timing section (Part 2, 2.5)
        float fps = 1.f / dt;
        S.fpsAvg = S.fpsAvg * 0.98f + fps * 0.02f;
        S.fpsMin = std::min(S.fpsMin, fps);
    }
    if (S.trace.recording && !S.sim.active) S.trace.noteFrame(dt);   // v0.3.2: counts the display frames, so the trace can say how many steps ran in each
    using St = gdfwr::SessionModel::State;
    std::string t;
    ccColor3B col{255, 255, 255};
    switch (S.session.state()) {
        case St::Active: {
            char b[64];
            std::snprintf(b, sizeof b, "REC  %d actions", S.session.liveActionCount());
            t = b;
            col = {255, 110, 110};
            int id = S.session.currentSegment();
            if (id >= 0 && S.session.macro().segments[size_t(id)].flags) t += "  [check]";
            break;
        }
        case St::Suspended: t = "REC PAUSED - nothing is captured"; col = {255, 220, 120}; break;
        case St::Armed: t = "REC ARMED - restart the level to continue"; col = {255, 220, 120}; break;
        default: break;
    }
    if (!Mod::get()->getSettingValue<bool>("show-hud")) t.clear();
    m_label->setString(t.c_str());
    m_label->setColor(col);
    if (m_pill) {   // the pill is as wide as the text; it is not there when there is no text
        auto win = CCDirector::get()->getWinSize();
        float H = win.height * 0.065f;
        float textW = m_label->getContentSize().width * m_label->getScale();
        float W = H * 0.95f + textW + H * 0.5f;
        if (W != m_pillW) { m_pillW = W; skin::fit(m_pill, skin::kRecPill, {W, H}); }
        m_pill->setVisible(!t.empty());
    }
    if (m_dot) { m_dot->setVisible(!t.empty()); m_dot->setColor(col); }
}

// ---- replay HUD --------------------------------------------------------------------------------------------------
ReplayHud* ReplayHud::create(int levelTicks) {
    auto r = new ReplayHud();
    if (r->init(levelTicks)) { r->autorelease(); return r; }
    delete r;
    return nullptr;
}
bool ReplayHud::init(int levelTicks) {
    if (!CCNode::init()) return false;
    m_levelTicks = levelTicks;
    auto win = CCDirector::get()->getWinSize();
    for (int i = 0; i < gdfwr::kReplayBucketCount; i++) {  // 25+ on top ... 1 at the bottom (9.4, v2: nine buckets)
        auto l = label("", "bigFont.fnt", 0.42f, {0.f, 0.5f});
        auto colour = rgb(gdfwr::replayBucketColor(gdfwr::ReplayBucket(i)));
        l->setColor(colour);
        this->addChild(l, 2);
        m_lines[size_t(i)] = l;
        // v0.4.4: every counter sits on a chip with a dot in its colour (chip and dot are decoration: without the textures the text stands alone, as before)
        if (auto chip = skin::nineSlice("hud_chip", skin::kChip, {win.height * 0.2f, win.height * 0.052f})) {
            chip->setAnchorPoint({0.f, 0.5f});
            chip->setOpacity(215);
            this->addChild(chip, 0);
            m_chips[size_t(i)] = chip;
        }
        if (auto d = skin::dot(colour, win.height * 0.03f)) {
            this->addChild(d, 1);
            m_dots[size_t(i)] = d;
        }
    }
    m_precision = label("", "bigFont.fnt", 0.34f, {0.f, 0.f});
    m_precision->setPosition({win.width * 0.015f, win.height * 0.03f});
    m_precision->setColor({255, 255, 255});
    this->addChild(m_precision);
    // v0.3.1: the blue ring above the "25+" line opens the pitch popup. The menu only catches touches on the icon.
    auto menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    auto pitch = CCMenuItemSpriteExtra::create(makeRingIcon(win.height * 0.075f), this, menu_selector(ReplayHud::onPitch));   // v0.4.4: the speaker button (btn_pitch)
    pitch->setPosition({win.width * 0.035f, win.height * 0.915f});
    menu->addChild(pitch);
    this->addChild(menu, 20);
    this->refreshText();
    this->scheduleUpdate();
    return true;
}
void ReplayHud::refreshText() {
    for (int i = 0; i < gdfwr::kReplayBucketCount; i++) {
        char b[48];
        std::snprintf(b, sizeof b, "%s : %d", gdfwr::replayBucketLabel(gdfwr::ReplayBucket(i)), m_count[size_t(i)]);
        m_lines[size_t(i)]->setString(b);
        this->layoutLine(i);
    }
    if (!Mod::get()->getSettingValue<bool>("precision-readout")) { m_precision->setString(""); return; }
    // PROVISIONAL model (Appendix A item 5): the label is the one of the reference, the model is not confirmed yet.
    double v = gdfwr::rawPrecision24h(m_windows, m_levelTicks);
    std::string t = "Raw Precision (24h) in sigma/s\n" + gdfwr::formatPrecision(v) + " sigma/s";
    m_precision->setString(t.c_str());
}
void ReplayHud::onPitch(CCObject*) { openPitchPopup(); }
// The text keeps the place it always had (left, one line every 5.5 % of the height); the chip is as wide as the text and the dot is in its left end.
void ReplayHud::layoutLine(int i) {
    auto win = CCDirector::get()->getWinSize();
    float H = win.height * 0.052f, x0 = win.width * 0.010f, y = win.height * (0.84f - 0.055f * float(i));
    auto* l = m_lines[size_t(i)];
    float textW = l->getContentSize().width * l->getScale();
    auto* chip = m_chips[size_t(i)];
    l->setPosition({chip ? x0 + H * 1.05f : win.width * 0.015f, y});
    if (chip) {
        skin::fit(chip, skin::kChip, {H * 1.05f + textW + H * 0.45f, H});
        chip->setPosition({x0, y - skin::kChipLift * H});
    }
    if (auto* d = m_dots[size_t(i)]) d->setPosition({x0 + H * 0.55f, y});
}

void ReplayHud::onAction(PlayLayer* pl, gdfwr::ReplayRing const& ring, CCPoint where) {
    auto look = gdfwr::ringLook(ring);
    if (look.counted) {
        m_count[size_t(ring.bucket)]++;
        m_windows.push_back(ring.width);
        this->refreshText();
    }
    // v0.3.1: a release-insensitive action (the old grey "any") is not shown and makes no sound.
    if (!look.visible) return;

    auto* mod = Mod::get();
    m_hold = std::max(0.f, float(mod->getSettingValue<double>("ring-hold")));
    m_fade = std::max(0.05f, float(mod->getSettingValue<double>("ring-fade")));
    m_pl = pl;

    Ring r;
    r.colour = ring.known ? gdfwr::replayBucketColor(ring.bucket) : 0x888888;
<<<<<<< HEAD
    std::string txt = gdfwr::ringLabel(ring);
=======
    std::string txt = ring.known ? std::to_string(ring.window) + (ring.plus ? "+" : "") : "?";
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    r.level = where;
    r.follow = mod->getSettingValue<bool>("ring-follow-level");
    r.node = CCNode::create();
    this->placeRing(r);
    this->makeRingGraphic(r);
    r.text = label(txt.c_str(), "bigFont.fnt", 0.36f, {0.5f, 0.5f});
    r.text->limitLabelWidth(kRingDiameter * 0.50f, 0.36f, 0.12f);   // the number sits in the hole of the ring: a long one ("13+", "100") is made smaller to fit
    r.text->setColor(rgb(r.colour));
    r.node->addChild(r.text, 1);
    this->addChild(r.node.data(), 10);
    this->paintRing(r, 1.f);
    m_rings.push_back(std::move(r));

    // Only measured rings make a sound; the grey "?" is silent.
    if (look.sound && mod->getSettingValue<bool>("ring-sound")) game::playRingSound(ring.bucket);
}

// Map the saved level-space point to the current screen position. Keep the ring under this HUD, never in the level tree.
void ReplayHud::placeRing(Ring& r) {
    if (!m_pl || m_pl != PlayLayer::get() || !m_pl->m_objectLayer) return;
    r.node->setPosition(this->convertToNodeSpace(m_pl->m_objectLayer->convertToWorldSpace(r.level)));
}
// v0.3.6: the ring is the PICTURE of the ring (the one of resources/ring-button.png: dark outline, bright band, dark inner outline, light middle), not a thin
// circle. "ring-style" = tinted (default): resources/ring-tint.png, the same ring with a neutral band, tinted with the colour of the window (the colours of the
// counters on the left); blue: ring-button.png as it is. If the picture cannot be loaded the old thin circle is drawn instead, so a ring is never invisible.
void ReplayHud::makeRingGraphic(Ring& r) {
    bool blue = Mod::get()->getSettingValue<std::string>("ring-style") == "blue";
    // Through std::string, one literal per branch, so it compiles whatever type "_spr" returns (two literals of different lengths may not share one type).
    std::string path = blue ? std::string("ring-button.png"_spr) : std::string("ring-tint.png"_spr);
    auto spr = CCSprite::create(path.c_str());
    if (!spr) return;
    float cw = spr->getContentSize().width;
    float fill = blue ? 0.84f : 0.98f;   // the part of the picture that the dark outer outline fills (ring-button.png has a glow around the ring)
    if (cw > 0.f) spr->setScale(kRingDiameter / (cw * fill));
    if (!blue) spr->setColor(rgb(r.colour));
    r.sprite = spr;
    r.node->addChild(spr, 0);
}
// The picture only needs its opacity. The thin circle (fallback) is drawn again with the opacity it has now (a CCDrawNode has no opacity of its own).
void ReplayHud::paintRing(Ring& r, float opacity) {
    float a = std::clamp(opacity, 0.f, 1.f);
    if (r.sprite) {
        r.sprite->setOpacity(uint8_t(a * 255.f));
    } else {
        if (r.draw) r.draw->removeFromParent();
        r.draw = CCDrawNode::create();
        constexpr int N = 28;
        CCPoint v[N];
        for (int i = 0; i < N; i++) {
            float t = float(i) * 6.2831853f / float(N);
            v[i] = CCPoint(std::cos(t) * 15.f, std::sin(t) * 15.f);   // not {..}: CCPoint::operator= is ambiguous with CCSize
        }
        float cr = float(r.colour >> 16 & 255) / 255.f, cg = float(r.colour >> 8 & 255) / 255.f, cb = float(r.colour & 255) / 255.f;
        // the colour is premultiplied by the opacity: that is how the draw node blends
        r.draw->drawPolygon(v, N, ccColor4F{0.f, 0.f, 0.f, 0.f}, 1.6f, ccColor4F{cr * a, cg * a, cb * a, a});
        r.node->addChild(r.draw, 0);
    }
    r.text->setOpacity(uint8_t(a * 255.f));
    r.shown = a;
}
void ReplayHud::clear() {
    for (auto& r : m_rings) if (r.node) r.node->removeFromParent();
    m_rings.clear();
}
// v0.4.8: the display goes back to the start of a playback: no ring, every counter at 0, no precision.
void ReplayHud::resetAll() {
    this->clear();
    m_count.fill(0);
    m_windows.clear();
    this->refreshText();
}
// No growing, no sudden end: full strength at once, a steady hold, then a slow fade (ringOpacity in core/Metrics).
void ReplayHud::update(float dt) {
    // v0.4.7: a HUD that the playback state no longer holds belongs to a playback that is over (it was replaced or stopped without this node being removed): it must not
    // go on drawing its rings in the next attempt.
    // v0.4.8: also when no playback is active any more, when the play layer is another one, and (below) when the level clock went back: a restart of the level (death,
    // the game's Restart, a checkpoint, Replay pressed again) ends what this display was showing, whichever way the playback state was left.
    auto& st = game::State::get();
    auto* pl = PlayLayer::get();
    if (st.replay.hud.data() != static_cast<CCNode*>(this) || !st.replay.active || !pl || (m_pl && m_pl != pl)) { this->clear(); this->removeFromParent(); return; }
    const double clock = pl->m_gameState.m_levelTime;
    if (m_clock >= 0.0 && clock + 0.001 < m_clock) this->resetAll();
    m_clock = clock;
    for (auto& r : m_rings) {
        r.age += dt;
        if (r.follow) this->placeRing(r);
        float a = gdfwr::ringOpacity(r.age, m_hold, m_fade);
        if (a != r.shown) this->paintRing(r, a);
    }
    std::erase_if(m_rings, [&](Ring& r) {
        if (gdfwr::ringOpacity(r.age, m_hold, m_fade) > 0.f) return false;
        r.node->removeFromParent();
        return true;
    });
}

// ---- progress popup ----------------------------------------------------------------------------------------------
ProgressPopup* ProgressPopup::create(std::string const& title, Hooks h) {
    auto r = new ProgressPopup();
    if (r->init(title, std::move(h))) { r->autorelease(); return r; }
    delete r;
    return nullptr;
}
bool ProgressPopup::init(std::string const& title, Hooks h) {
    auto win = CCDirector::get()->getWinSize();
    float w = win.width * 0.82f, hgt = win.height * 0.72f;
    auto bg = skin::smallPanelBg();
    if (!Popup::init(w, hgt, bg.file)) return false;
    skin::finishBg(m_bgSprite, bg);
    this->setCloseButtonSpr(skin::iconButton("close", skin::Look::Normal, 22.f), 1.f);
    m_closeBtn->setPosition({skin::kPadL + 14.f, hgt - skin::kPadT - 14.f});   // inside the border (the popup puts it on the corner, half outside)
    m_h = std::move(h);
    this->setTitle(title);
    m_barW = w * 0.8f;
    m_barH = hgt * 0.075f;
    auto track = skin::nineSlice("hud_progress_track", skin::kProgress, {m_barW, m_barH});
    m_fill = track ? skin::nineSlice("hud_progress_fill", skin::kProgress, {1.f, m_barH}) : nullptr;
    if (track && m_fill) {   // both pieces anchored at their bottom-left corner, like the flat bar they replace
        track->setAnchorPoint({0.f, 0.f});
        m_fill->setAnchorPoint({0.f, 0.f});
        m_mainLayer->addChildAtPosition(track, Anchor::BottomLeft, {w * 0.1f, hgt * 0.62f}, false);
        m_mainLayer->addChildAtPosition(m_fill, Anchor::BottomLeft, {w * 0.1f, hgt * 0.62f}, false);
    } else {                 // a texture is missing: the flat bar of the earlier versions
        m_fill = nullptr;
        auto back = CCLayerColor::create({0, 0, 0, 120}, m_barW, m_barH);
        m_mainLayer->addChildAtPosition(back, Anchor::BottomLeft, {w * 0.1f, hgt * 0.62f}, false);
        m_bar = CCLayerColor::create({120, 220, 140, 255}, 1.f, m_barH);
        m_mainLayer->addChildAtPosition(m_bar, Anchor::BottomLeft, {w * 0.1f, hgt * 0.62f}, false);
    }
    m_info = label("", "chatFont.fnt", 0.6f, {0.f, 1.f});
    m_mainLayer->addChildAtPosition(m_info, Anchor::BottomLeft, {w * 0.1f, hgt * 0.55f}, false);
    auto btn = CCMenuItemSpriteExtra::create(skin::textButton("Cancel"), this, menu_selector(ProgressPopup::onClose));
    if (m_h.savePoint) {   // v0.4.8: Save point stops like Cancel but KEEPS what is measured and shows it; Analyze then continues from there
        m_buttonMenu->addChildAtPosition(btn, Anchor::Bottom, {w * 0.15f, hgt * 0.1f});
        m_saveBtn = CCMenuItemSpriteExtra::create(skin::textButton("Save point", skin::Look::Off), this, menu_selector(ProgressPopup::onSavePoint));
        m_saveBtn->setEnabled(false);
        m_buttonMenu->addChildAtPosition(m_saveBtn, Anchor::Bottom, {-w * 0.15f, hgt * 0.1f});
    } else {
        m_buttonMenu->addChildAtPosition(btn, Anchor::Bottom, {0.f, hgt * 0.1f});
    }
    this->schedule(schedule_selector(ProgressPopup::tick), 0.f);
    return true;
}
void ProgressPopup::onSavePoint(CCObject*) {
    if (m_finished || !m_h.savePoint) return;
    if (m_h.canSavePoint && !m_h.canSavePoint()) return;   // nothing is measured yet: there is nothing to keep (the button is grey)
    m_h.savePoint();
    // v0.4.14: NOT finish() here. savePoint() only asks the job to stop; the job writes the finished windows into the file in its next pump(). finish() handed the file over
    // before that pump, so nothing was saved and every ring stayed "?". tick() pumps once more and finishes when the job says it is done.
}
void ProgressPopup::tick(float dt) {
    if (m_finished) return;
    m_elapsed += dt;
    m_cursorTimer += dt;
    if (m_cursorTimer >= 0.25f) {   // v0.3.6: the analysis restarts the level a lot and the game may hide the cursor on a restart
        m_cursorTimer = 0.f;
        CursorLease::keepVisible();
    }
    // v0.3.0: about half of the last frame, between 8 and 40 ms. A fixed 8 ms left the analysis a tenth of the time at 14 FPS (70 ms per
    // frame); the bar and the text still update every frame, and the game stays as responsive as it is at that frame rate.
    double budget = std::clamp(double(dt) * 500.0, 8.0, 40.0);
    bool fin = m_h.pump(budget);
    if (m_saveBtn) {   // v0.4.8: the button lights up as soon as one window is measured
        const bool can = m_h.canSavePoint && m_h.canSavePoint();
        if (can != m_saveOn) {
            m_saveOn = can;
            m_saveBtn->setEnabled(can);
            m_saveBtn->setNormalImage(skin::textButton("Save point", can ? skin::Look::Normal : skin::Look::Off));
        }
    }
    float p = std::clamp(m_h.progress ? m_h.progress() : 0.f, 0.f, 1.f);
    float fw = std::max(1.f, m_barW * p);
    if (m_fill) skin::fit(m_fill, skin::kProgress, {fw, m_barH});
    else m_bar->setContentSize({fw, m_barH});
    std::string s = m_h.status ? m_h.status() : "";
    if (p > 0.02f && !fin) {  // time left (Part 5, step 4)
        char b[64];
        std::snprintf(b, sizeof b, "\n%d%%  -  about %d s left", int(p * 100), int(m_elapsed * (1.f - p) / p));
        s += b;
    }
    m_info->setString(s.c_str());
    if (fin) this->finish();
}
void ProgressPopup::finish() {
    if (m_finished) return;
    m_finished = true;
    this->unschedule(schedule_selector(ProgressPopup::tick));
    auto done = m_h.done;
    Popup::onClose(nullptr);
    if (done) done();
}
void ProgressPopup::onClose(CCObject*) {
    if (m_finished) return;
    if (m_h.cancel) m_h.cancel();  // Cancel keeps partial results where the job has some (Part 5, step 4)
    this->finish();
}

// ---- result view -------------------------------------------------------------------------------------------------
std::string windowText(gdfwr::WindowResult const& w) {
    if (w.na) return "N/A";
    if (w.notMeasured) return "not measured (tap)";   // the release of a tap click: it does nothing, so it has no window
    char b[64];
    if (!w.analysed) {   // no headline number; the effective window may still be known (raw unresolved)
        if (w.effTicks > 0) { std::snprintf(b, sizeof b, "- (eff %d)", w.effTicks); return b; }
        return "-";
    }
    std::snprintf(b, sizeof b, "%d%s (%d%s/%d%s)", w.window(), w.lowerBound() ? "+" : "", w.early,
                  w.stopEarly == gdfwr::StopReason::Death ? "" : "+", w.late, w.stopLate == gdfwr::StopReason::Death ? "" : "+");
    std::string t = b;
    // the secondary measurement: the effective window (early presses that wait in the buffer included), only where it differs from the headline
    if (w.effTicks > 0 && w.effTicks != w.window()) t += " eff " + std::to_string(w.effTicks);
    if (w.pieces > 1) t += " gaps";
    if (w.extended) t += " long";
    return t;
}
std::string flagsText(uint32_t f) {
    std::string s;
    using namespace gdfwr::ClickFlag;
    if (f & Unreliable) s += " UNRELIABLE";
    if (f & Random) s += " RANDOM";
    if (f & NotAnalysed) s += " NOT_ANALYSED";
    if (f & Clamp) s += " CLAMP";
    if (f & Cluster) s += " CLUSTER";
    if (f & Drift) s += " DRIFT";
    if (f & FramePerfect) s += " FRAME-PERFECT";
    if (f & ReleaseInsensitive) s += " RELEASE-INSENSITIVE";
    if (f & Edited) s += " EDITED";
    if (f & Dead) s += " DEAD";
    if (f & Unstable) s += " UNSTABLE";
    if (f & RawUnresolved) s += " RAW-UNRESOLVED";
    if (f & LaterLimit) s += " LATER-LIMIT";
    if (f & Desync) s += " DESYNC";   // some counted ticks survive the click itself, but not with the rest of the recording
    if (f & TapMode) s += " TAP";     // a tap mode (cube, ufo, ball, spider, swing): the press was measured alone, the release was not measured
    return s;
}

ResultPopup* ResultPopup::create(gdfwr::GdfwrFile const& f, std::vector<std::string> const& extraRows) {
    auto r = new ResultPopup();
    if (r->init(f, extraRows)) { r->autorelease(); return r; }
    delete r;
    return nullptr;
}
bool ResultPopup::init(gdfwr::GdfwrFile const& f, std::vector<std::string> const& extraRows) {
    auto win = CCDirector::get()->getWinSize();
    float w = win.width * 0.90f, h = win.height * 0.88f;  // v0.3.6: a little smaller than the screen (v0.3.5 filled all of it, Part 10)
    auto bg = skin::panelBg();
    if (!Popup::init(w, h, bg.file)) return false;
    skin::finishBg(m_bgSprite, bg);
    this->setCloseButtonSpr(skin::iconButton("close", skin::Look::Normal, 22.f), 1.f);
    m_closeBtn->setPosition({skin::kPadL + 14.f, h - skin::kPadT - 14.f});   // inside the border (the popup puts it on the corner, half outside)
    std::string title = f.analysis && f.analysis->incomplete ? "Analysis result (INCOMPLETE)" : "Analysis result";
    this->setTitle(title);
    auto const& a = *f.analysis;
    std::vector<std::string> rows;
    // v0.3.6: the rows are wrapped to what fits into the list (measured), not to a fixed number of characters
    const size_t cap = charsThatFit(w * 0.94f - 8.f, 0.5f);
    // v0.3.2: the silent replay against the real playback comes first (what was measured, not what the analysis concluded from it)
    if (!extraRows.empty()) {
        for (auto const& l : extraRows) for (auto const& wl : gdfwr::wrapLines(l, cap)) rows.push_back(wl);
        rows.push_back("");
    }
    auto ids = [&](std::vector<uint32_t> const& v, bool cluster) {
        std::string s;
        for (auto i : v) s += " #" + std::to_string(i + 1) + (cluster ? "" : "");
        return v.empty() ? std::string(" none") : s;
    };
    char b[220];
    // a long explanation goes on several rows instead of running off the screen
    auto addWrapped = [&](std::string s, size_t width = 0) {
        if (width == 0) width = cap;
        while (s.size() > width) {
            size_t cut = s.rfind(' ', width);
            if (cut == std::string::npos || cut < width / 2) cut = width;
            rows.push_back(s.substr(0, cut));
            s = "   " + s.substr(cut + (s[cut] == ' ' ? 1 : 0));
        }
        rows.push_back(s);
    };
    // what the numbers are. The proof that the replay is the real run came first (extraRows).
    for (auto const& para : gdfwr::explainLines(f.fw ? &*f.fw : nullptr)) addWrapped(para);
    if (a.stale) addWrapped("This result is STALE: the macro or the level changed after it was measured. Run Analyze again.");
    // v0.3.0: the recorded ticks next to the ticks the clicks have now (the replay fits a click that does not pass to the game's own timing).
    // key: {player, click index inside the player's stream} -> {recorded press, press, recorded release, release}
    std::map<std::pair<int, int>, std::array<int, 4>> ticks;
    {
        auto evs = gdfwr::finalRunEvents(f.macro);
        std::map<uint32_t, gdfwr::Event const*> bySeq;
        for (auto const& e : evs) bySeq[e.seq] = &e;
        int idx[2] = {0, 0};
        for (auto const& e : evs) {
            if (e.type != gdfwr::EventType::Press) continue;
            int p = e.player ? 1 : 0;
            auto rel = bySeq.find(uint32_t(e.partner));
            int recRel = -1, rel2 = -1;
            if (e.partner >= 0 && rel != bySeq.end()) { recRel = rel->second->tick; rel2 = rel->second->editedTick; }
            ticks[{p, idx[p]++}] = {e.tick, e.editedTick, recRel, rel2};
        }
    }
    // clicks that are not at the tick they were recorded at (edited by you): the windows belong to the ticks they have now. The analysis never moves a click.
    {
        int movedClicks = 0;
        for (auto const& kv : ticks) {
            auto const& t = kv.second;
            if (t[0] != t[1] || t[2] != t[3]) movedClicks++;
        }
        if (movedClicks > 0) {
            addWrapped("NOTE: " + std::to_string(movedClicks) + " click(s) of this macro are not at the tick they were recorded at (you edited them). The windows below belong to the ticks the clicks have now.");
            rows.push_back("");
        }
    }
    auto tightest = [&](std::vector<uint32_t> const& v, bool inWin, bool cl) {
        if (v.empty()) return std::string("none");
        auto const& w0 = cl ? a.clusters[v[0]].win : (inWin ? a.clicks[v[0]].in : a.clicks[v[0]].out);
        return std::to_string(w0.window()) + (w0.lowerBound() ? "+" : "") + " ticks:" + ids(v, cl);   // "5+": at least 5 (the search stopped, the window did not end)
    };
    // v2: every action has its own window. v1 files (wholeClick) measured the whole click moved as one piece.
    const char* inName = a.wholeClick ? "click" : "press";
    rows.push_back(std::string("Tightest ") + inName + " window: " + tightest(a.summary.tightestInput, true, false));
    rows.push_back("Tightest release window: " + tightest(a.summary.tightestOutput, false, false));
    rows.push_back("Tightest cluster: " + tightest(a.summary.tightestCluster, true, true));
    std::snprintf(b, sizeof b, "Average %s window: %.1f%s   release window: %.1f%s   (%d reliable clicks)", inName, a.summary.avgInput,
                  a.summary.avgInputLower ? "+" : "", a.summary.avgOutput, a.summary.avgOutputLower ? "+" : "", a.summary.reliableClicks);
    rows.push_back(b);
    auto const& k = a.counters;
    std::snprintf(b, sizeof b, "1:%d  2:%d  3:%d  4:%d  5-6:%d  7-10:%d  11-24:%d  25+:%d  N+:%d  CLAMP:%d  DEAD:%d  UNRELIABLE:%d  RANDOM:%d  NOT_ANALYSED:%d",
                  k.b1, k.b2, k.b3, k.b4, k.b5_6, k.b7_10, k.b11_24, k.b25p, k.nPlus, k.clamp, k.dead, k.unreliable, k.random, k.notAnalysed);
    rows.push_back(b);
    if (f.fw) {   // what the measurement claims, window by window
        auto const& r = *f.fw;
        std::snprintf(b, sizeof b, "Windows: exact %d   at least %d   dead %d   unknown %d   unstable %d   (%llu runs of the game)", r.count(gdfwr::fw::Status::Exact),
                      r.count(gdfwr::fw::Status::AtLeast), r.count(gdfwr::fw::Status::Dead), r.count(gdfwr::fw::Status::Unknown), r.count(gdfwr::fw::Status::Unstable),
                      (unsigned long long)r.header.trials);
        rows.push_back(b);
    }
    if (a.summary.reliableClicks == 0 && !a.clicks.empty())
        addWrapped("NOTHING WAS COUNTED: clicks marked DEAD, UNSTABLE, UNRELIABLE, RANDOM, RAW-UNRESOLVED or NOT_ANALYSED are never counted (flags at the end of each click below).");
    else if (k.unreliable + k.random + k.notAnalysed + k.dead > 0) {
        std::snprintf(b, sizeof b, "%d of %zu clicks were counted; the rest are marked DEAD / UNSTABLE / UNRELIABLE / RANDOM / NOT_ANALYSED (flags at the end of each click below).",
                      a.summary.reliableClicks, a.clicks.size());
        addWrapped(b);
    }
    for (auto const& wr : a.warnings) {
        if (wr.code == "FW_NOTE") { addWrapped("! " + wr.detail); continue; }
        const bool detailed = wr.code == "FW_SELF_CONSISTENT" || wr.code == "FW_SETTLING_DIFF" || wr.code == "TRIAL_BUDGET" || wr.code == "CANCELLED" || wr.code == "DESYNC_DURING_ANALYSIS";
        addWrapped("! " + game::describeCode(wr.code) + (detailed && !wr.detail.empty() ? " (" + wr.detail + ")" : std::string()));
    }
    {   // the clicks the fit moved
        std::vector<std::string> moved;
        for (auto const& c : a.clicks) {
            auto it = ticks.find({int(c.player), int(c.index)});
            if (it == ticks.end() || (it->second[0] == it->second[1] && it->second[2] == it->second[3])) continue;
            auto const& t = it->second;
            std::snprintf(b, sizeof b, "   #%u  P%d  press %d -> %d (%+d)", c.index + 1, c.player + 1, t[0], t[1], t[1] - t[0]);
            std::string s = b;
            if (t[2] >= 0 && t[2] != t[3]) { std::snprintf(b, sizeof b, "   release %d -> %d (%+d)", t[2], t[3], t[3] - t[2]); s += b; }
            moved.push_back(s);
        }
        if (!moved.empty()) {
            addWrapped("The clicks that are not at their recorded tick (edited by you):");
            for (auto& m : moved) rows.push_back(m);
            addWrapped("   Edit clicks > Restore all brings the recorded ticks back. The windows below are around the ticks the clicks have NOW.");
        }
    }
    if (f.timing.clickResolution > 1) {
        std::snprintf(b, sizeof b, "This recording is only exact to %d ticks per click (one frame at about %d FPS, no click-between-frames), so a recorded tick can be up to that far from the tick the game used.",
                      int(f.timing.clickResolution), int(std::lround(240.0 / double(f.timing.clickResolution))));
        addWrapped(b);
    }
    if (!a.warnings.empty() && a.summary.reliableClicks > 0)
        addWrapped("The recording warnings above do not change these numbers: every window was measured by replaying the level.");
    rows.push_back("");
    for (size_t i = 0; i < a.clicks.size(); i++) {
        auto const& c = a.clicks[i];
        std::string rec;
        if (auto it = ticks.find({int(c.player), int(c.index)}); it != ticks.end() && (it->second[0] != c.press || (it->second[2] >= 0 && it->second[2] != c.release))) {
            std::snprintf(b, sizeof b, " (recorded %d-%d)", it->second[0], it->second[2]);
            rec = b;
        }
        std::snprintf(b, sizeof b, "#%zu  P%d  ticks %d-%d%s   %s %s   RELEASE %s%s", i + 1, c.player + 1, c.press, c.release, rec.c_str(),
                      a.wholeClick ? "CLICK" : "PRESS", windowText(c.in).c_str(), windowText(c.out).c_str(), flagsText(c.flags).c_str());
        rows.push_back(b);
        for (auto const* wr : {&c.in, &c.out})
            if (wr->fullScan) {
                std::snprintf(b, sizeof b, "      %s pass map: %s | %s   gaps %d", wr == &c.in ? (a.wholeClick ? "click  " : "press  ") : "release", wr->mapEarly.c_str(), wr->mapLate.c_str(), wr->holes);
                rows.push_back(b);
            }
    }
    // v0.3.6: the list sits between the title and a row of buttons; the row height is the same number of units as before (it does not depend on the popup)
    // v0.4.4: the buttons are 28 high and must stay inside the border of the panel (6.75 below them), so the row of buttons is a little higher and the list a little shorter
    float btnY = skin::kPadB + skin::kTextBtnH * 0.5f + 2.5f;
    float listW = w * 0.94f, listH = h * 0.70f, rowH = win.height * 0.034f;
    addRowList(m_mainLayer, rows, {w * 0.03f, h * 0.145f}, {listW, listH}, rowH, 0.5f);
    m_copyText = joinRows(title, rows);
    auto copyBtn = CCMenuItemSpriteExtra::create(skin::textButton("Copy log"), this, menu_selector(ResultPopup::onCopy));
    m_buttonMenu->addChildAtPosition(copyBtn, Anchor::Bottom, {-w * 0.12f, btnY});
    auto closeBtn = CCMenuItemSpriteExtra::create(skin::textButton("Close"), this, menu_selector(ResultPopup::onClose));
    m_buttonMenu->addChildAtPosition(closeBtn, Anchor::Bottom, {w * 0.12f, btnY});
    return true;
}
void ResultPopup::onCopy(CCObject*) {
    utils::clipboard::write(m_copyText);
    game::notify("The result was copied to the clipboard.");
}

// ---- a scrolling text popup with two buttons (v0.3.2) -----------------------------------------------------------------------------------
ChoicePopup* ChoicePopup::create(std::string const& title, std::vector<std::string> const& rows, std::string const& noText, std::string const& yesText,
                                 std::function<void(bool)> answer) {
    auto r = new ChoicePopup();
    if (r->init(title, rows, noText, yesText, std::move(answer))) { r->autorelease(); return r; }
    delete r;
    return nullptr;
}
bool ChoicePopup::init(std::string const& title, std::vector<std::string> const& rows, std::string const& noText, std::string const& yesText,
                       std::function<void(bool)> answer) {
    auto win = CCDirector::get()->getWinSize();
    float w = win.width * 0.90f, h = win.height * 0.88f;  // v0.3.6: a little smaller than the screen (v0.3.5 filled all of it, Part 10)
    auto bg = skin::panelBg();
    if (!Popup::init(w, h, bg.file)) return false;
    skin::finishBg(m_bgSprite, bg);
    this->setCloseButtonSpr(skin::iconButton("close", skin::Look::Normal, 22.f), 1.f);
    m_closeBtn->setPosition({skin::kPadL + 14.f, h - skin::kPadT - 14.f});   // inside the border (the popup puts it on the corner, half outside)
    m_answer = std::move(answer);
    this->setTitle(title);
    // every row is wrapped to what fits into the list (measured), so that nothing runs off the screen; the list scrolls, the buttons stay at the bottom
    const size_t cap = charsThatFit(w * 0.94f - 8.f, 0.5f);
    std::vector<std::string> lines;
    for (auto const& r : rows) for (auto const& l : gdfwr::wrapLines(r, cap)) lines.push_back(l);
    float listW = w * 0.94f, listH = h * 0.64f, rowH = win.height * 0.034f;
    addRowList(m_mainLayer, lines, {w * 0.03f, h * 0.20f}, {listW, listH}, rowH, 0.5f);
    m_copyText = joinRows(title, lines);
    auto no = CCMenuItemSpriteExtra::create(skin::textButton(noText), this, menu_selector(ChoicePopup::onNo));
    auto copyBtn = CCMenuItemSpriteExtra::create(skin::textButton("Copy log"), this, menu_selector(ChoicePopup::onCopy));
    auto yes = CCMenuItemSpriteExtra::create(skin::textButton(yesText), this, menu_selector(ChoicePopup::onYes));
    m_buttonMenu->addChildAtPosition(no, Anchor::Bottom, {-w * 0.27f, h * 0.10f});
    m_buttonMenu->addChildAtPosition(copyBtn, Anchor::Bottom, {0.f, h * 0.10f});
    m_buttonMenu->addChildAtPosition(yes, Anchor::Bottom, {w * 0.27f, h * 0.10f});
    return true;
}
void ChoicePopup::onCopy(CCObject*) {
    utils::clipboard::write(m_copyText);
    game::notify("The log was copied to the clipboard.");
}
// Whatever closes the popup (a button, the back key, the close button of the base class) answers once; the answer of the callback never runs twice.
void ChoicePopup::answerOnce(bool yes) {
    if (m_answered) return;
    m_answered = true;
    auto answer = std::move(m_answer);
    Popup::onClose(nullptr);
    if (answer) answer(yes);
}
void ChoicePopup::onNo(CCObject*) { this->answerOnce(false); }
void ChoicePopup::onYes(CCObject*) { this->answerOnce(true); }
void ChoicePopup::onClose(CCObject*) { this->answerOnce(false); }

}  // namespace gdfwr::ui
