#include "Overlay.hpp"

#include <algorithm>
#include <cmath>
#include <string>


using namespace geode::prelude;

namespace gdfwr::game {
namespace {
constexpr char kPanelId[] = "gdfwr-trails-panel";
constexpr char kLevelId[] = "gdfwr-trails-level";
geode::Ref<cocos2d::CCNode> s_panel;
geode::Ref<cocos2d::CCNode> s_level;

constexpr ccColor4F kGreen{0.15f, 0.95f, 0.25f, 1.f};
constexpr ccColor4F kRed{1.f, 0.15f, 0.15f, 1.f};
constexpr ccColor4F kYellow{1.f, 0.9f, 0.1f, 1.f};
constexpr ccColor4F kCyan{0.1f, 0.9f, 1.f, 1.f};
constexpr ccColor4F kWhite{1.f, 1.f, 1.f, 1.f};
constexpr ccColor4F kBack{0.f, 0.f, 0.f, 0.72f};
constexpr ccColor4F kFrame{0.6f, 0.6f, 0.6f, 1.f};

// The point of a trail at `tick` (the nearest one that is kept), or false.
bool pointAt(std::vector<gdfwr::TrailPoint> const& v, int tick, gdfwr::TrailPoint& out) {
    if (v.empty()) return false;
    size_t best = 0;
    int bd = 1 << 30;
    for (size_t i = 0; i < v.size(); i++) {
        const int d = std::abs(v[i].tick - tick);
        if (d < bd) { bd = d; best = i; }
    }
    out = v[best];
    return true;
}

// A polyline: one segment between two points of consecutive kept ticks. `map` turns a level position into the position of the node; points outside [from, to] are left out.
template <class Map>
void drawLine(CCDrawNode* d, std::vector<gdfwr::TrailPoint> const& pts, int from, int to, float radius, ccColor4F color, Map map) {
    for (size_t i = 1; i < pts.size(); i++) {
        if (pts[i].tick < from || pts[i - 1].tick > to) continue;
        d->drawSegment(map(pts[i - 1]), map(pts[i]), radius, color);
    }
}

template <class Map>
void drawMarks(CCDrawNode* d, gdfwr::TrailModel const& m, float r, Map map) {
    gdfwr::TrailPoint p;
    if (m.firstHidden >= 0 && pointAt(m.real, m.firstHidden, p)) d->drawDot(map(p), r * 1.15f, kCyan);
    if (m.firstVisible >= 0 && m.firstVisible != m.firstDiff && pointAt(m.real, m.firstVisible, p)) d->drawDot(map(p), r, kWhite);
    if (m.firstDiff >= 0 && pointAt(m.silent, m.firstDiff, p)) d->drawDot(map(p), r * 1.3f, kYellow);
}

CCLabelBMFont* text(std::string const& s, float scale, ccColor3B color, float maxWidth) {
    auto l = CCLabelBMFont::create(s.c_str(), "chatFont.fnt");
    l->setAnchorPoint(CCPoint(0.f, 1.f));
    l->setScale(scale);
    l->setColor(color);
    if (l->getContentSize().width * scale > maxWidth) l->limitLabelWidth(maxWidth, scale, 0.15f);
    return l;
}

void rectangle(CCDrawNode* d, float x0, float y0, float x1, float y1, ccColor4F fill, ccColor4F line) {
    CCPoint v[4] = {CCPoint(x0, y0), CCPoint(x1, y0), CCPoint(x1, y1), CCPoint(x0, y1)};
    d->drawPolygon(v, 4, fill, 1.f, line);
}

// One view box (w x h, lower left corner at `corner`): the frame and the two lines of the ticks [from, to].
void drawView(CCDrawNode* d, gdfwr::TrailModel const& m, gdfwr::TrailView v, int from, int to, CCPoint corner, float w, float h, float lineR) {
    rectangle(d, corner.x, corner.y, corner.x + w, corner.y + h, ccColor4F{0.f, 0.f, 0.f, 0.f}, kFrame);
    const CCPoint mid(corner.x + w * 0.5f, corner.y + h * 0.5f);
    auto map = [&](gdfwr::TrailPoint const& p) { return CCPoint(mid.x + (p.x - v.cx) * v.scale, mid.y + (p.y - v.cy) * v.scale); };
    drawLine(d, m.real, from, to, lineR * 1.9f, kGreen, map);      // the real playback first and thicker: where the two agree the red line lies on it, where they differ both show
    drawLine(d, m.silent, from, to, lineR, kRed, map);
    drawMarks(d, m, lineR * 3.f, map);
}
// The Close button of the panel (its target must outlive the panel: one object for the whole session)
struct CloseTarget : cocos2d::CCObject {
    void onClose(cocos2d::CCObject*) { overlayClear(); }
};
CloseTarget* closeTarget() {
    static CloseTarget* t = [] { auto* o = new CloseTarget; o->retain(); return o; }();
    return t;
}
}  // namespace

void overlayClear() {
    if (s_panel) s_panel->removeFromParent();
    if (s_level) s_level->removeFromParent();
    s_panel = nullptr;
    s_level = nullptr;
}

bool overlayShown() { return bool(s_panel) || bool(s_level); }

void overlayShow(PlayLayer* pl, gdfwr::TrailModel const& m) {
    overlayClear();
    if (!pl || !m.valid) return;
    // ---- the screen panel (it does not scroll with the level and takes no touches) ----
    if (pl->m_uiLayer) {
        const CCSize win = CCDirector::get()->getWinSize();
        auto panel = CCNode::create();
        panel->setID(kPanelId);
        auto d = CCDrawNode::create();
        panel->addChild(d, 0);
        const float margin = 8.f;
        const float viewW = (win.width - 3.f * margin) * 0.5f;
        const float viewH = std::min(win.height * 0.42f, viewW * 0.6f);
        const float lineH = 9.5f;
        auto const legend = gdfwr::trailLegend(m);
        const float panelH = 12.f + viewH + 6.f + lineH * float(legend.size() + 1) + 6.f;
        const float top = win.height - margin;
        const float bottom = top - panelH;
        rectangle(d, margin * 0.5f, bottom, win.width - margin * 0.5f, top, kBack, kFrame);
        const float viewTop = top - 14.f;
        const CCPoint cornerA(margin, viewTop - viewH), cornerB(2.f * margin + viewW, viewTop - viewH);
        // left: the whole run; right: the first difference enlarged
        const int anchor = m.firstDiff >= 0 ? m.firstDiff : (m.firstVisible >= 0 ? m.firstVisible : (m.firstHidden >= 0 ? m.firstHidden : m.lastTick));
        const int zoomFrom = std::max(0, std::min(anchor, m.firstVisible >= 0 ? m.firstVisible : anchor) - 60), zoomTo = m.lastTick;
        drawView(d, m, gdfwr::trailFitAll(m, viewW, viewH, 6.f), 0, m.lastTick, cornerA, viewW, viewH, 0.6f);
        drawView(d, m, gdfwr::trailFitTicks(m, zoomFrom, zoomTo, viewW, viewH, 6.f), zoomFrom, zoomTo, cornerB, viewW, viewH, 0.6f);
        auto t1 = text("Real playback vs silent replay: ticks 0 to " + std::to_string(m.lastTick), 0.42f, ccColor3B{255, 255, 255}, viewW);
        t1->setPosition(CCPoint(margin, top - 3.f));
        panel->addChild(t1, 1);
        auto t2 = text("Enlarged: ticks " + std::to_string(zoomFrom) + " to " + std::to_string(zoomTo), 0.42f, ccColor3B{255, 255, 255}, viewW);
        t2->setPosition(CCPoint(2.f * margin + viewW, top - 3.f));
        panel->addChild(t2, 1);
        float y = viewTop - viewH - 5.f;
        for (size_t i = 0; i < legend.size(); i++) {
            ccColor3B c = i == 0 ? ccColor3B{150, 255, 150} : ccColor3B{230, 230, 230};
            auto l = text(legend[i], 0.34f, c, win.width - 2.f * margin);
            l->setPosition(CCPoint(margin, y));
            panel->addChild(l, 1);
            y -= lineH;
        }
        auto note = text("Red on green = the two agree. Dots: yellow = first position difference, white = first visible difference, cyan = first hidden value that differs. Close button, the pause screen or the next Replay / Analyze removes it; the same picture is in _trails.svg.", 0.3f,
                         ccColor3B{170, 170, 170}, win.width - 2.f * margin);
        note->setPosition(CCPoint(margin, y));
        panel->addChild(note, 1);
        // a Close button at the top right (it is also gone when the pause screen opens or the level is left)
        auto menu = CCMenu::create();
        menu->setPosition(CCPoint(0.f, 0.f));
        auto close = CCMenuItemSpriteExtra::create(ButtonSprite::create("Close"), closeTarget(), menu_selector(CloseTarget::onClose));
        close->setPosition(CCPoint(win.width - margin - 28.f, bottom + 14.f));
        menu->addChild(close);
        panel->addChild(menu, 5);
        pl->m_uiLayer->addChild(panel, 98);   // under the replay HUD (99)
        s_panel = panel;
    }
    // ---- the same two lines in the level itself (level units; an SDK without the object layer simply has none) ----
    [&](auto* l) {
        if constexpr (requires { l->m_objectLayer->addChild(static_cast<CCNode*>(nullptr), 0); }) {
            if (!l->m_objectLayer) return;
            auto node = CCNode::create();
            node->setID(kLevelId);
            auto d = CCDrawNode::create();
            node->addChild(d);
            auto map = [](gdfwr::TrailPoint const& p) { return CCPoint(p.x, p.y); };
            drawLine(d, m.real, 0, m.lastTick, 1.6f, kGreen, map);
            drawLine(d, m.silent, 0, m.lastTick, 0.8f, kRed, map);
            drawMarks(d, m, 3.f, map);
            l->m_objectLayer->addChild(node, 1000);
            s_level = node;
        }
    }(pl);
}

}  // namespace gdfwr::game
