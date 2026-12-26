#include "RecordingsPopup.hpp"

#include <Geode/Geode.hpp>

#include <algorithm>
#include <array>
#include <ctime>
#include <mutex>
#include <thread>

#include "Cursor.hpp"
#include "Skin.hpp"
#include "core/Recordings.hpp"
#include "game/Bridge.hpp"

using namespace geode::prelude;
namespace G = gdfwr::game;

namespace gdfwr::ui {
namespace {

// The last list, and the scan that may be running. Never destroyed: a scan can still be busy when the game exits.
struct ScanState {
    std::mutex lock;
    std::vector<RecordingInfo> files;
    bool running = false, scanned = false;
    uint64_t generation = 0;
};
ScanState& scanState() {
    static auto* s = new ScanState;
    return *s;
}

// Reads the folder on a background thread (only new and changed files are opened). Nothing of the game is touched from there.
void startScan(std::filesystem::path dir) {
    auto& s = scanState();
    std::vector<RecordingInfo> previous;
    {
        std::lock_guard g(s.lock);
        if (s.running) return;
        s.running = true;
        previous = s.files;
    }
    std::thread([&s, dir = std::move(dir), previous = std::move(previous)] {
        std::vector<RecordingInfo> found;
        bool ok = true;
        try { found = scanRecordings(dir, previous); }
        catch (...) { ok = false; }
        std::lock_guard g(s.lock);
        if (ok) s.files = std::move(found);
        s.running = false;
        s.scanned = true;
        ++s.generation;
    }).detach();
}

std::string dateText(int64_t utc) {
    if (utc <= 0) return "-";
    std::time_t t = std::time_t(utc);
    std::tm tm{};
#ifdef _WIN32
    if (localtime_s(&tm, &t) != 0) return "-";
#else
    if (!localtime_r(&t, &tm)) return "-";
#endif
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm);
    return b;
}

class RecordingsPopup : public Popup {
public:
    static RecordingsPopup* create(std::function<void(std::filesystem::path)> load) {
        auto r = new RecordingsPopup();
        if (r->init(std::move(load))) { r->autorelease(); return r; }
        delete r;
        return nullptr;
    }

protected:
    static constexpr int kRows = 8;
    struct Row {
        CCLabelBMFont *letter = nullptr, *name = nullptr, *date = nullptr, *count = nullptr;
        CCMenuItemSpriteExtra* load = nullptr;
        std::filesystem::path path;
    };

    bool init(std::function<void(std::filesystem::path)> load) {
        auto win = CCDirector::get()->getWinSize();
        float w = win.width, h = win.height;
        auto bg = skin::panelBg();
        if (!Popup::init(w, h, bg.file)) return false;
        skin::finishBg(m_bgSprite, bg);
        m_load = std::move(load);
        this->setCloseButtonSpr(skin::iconButton("close", skin::Look::Normal, 22.f), 1.f);
        m_closeBtn->setPosition({skin::kPadL + 14.f, h - skin::kPadT - 14.f});
        this->setTitle("Recordings");
        auto label = [&](char const* font, float scale, float fx, float fy, float anchorX) {
            auto l = CCLabelBMFont::create("", font);
            l->setScale(scale);
            l->setAnchorPoint({anchorX, 0.5f});
            m_mainLayer->addChildAtPosition(l, Anchor::BottomLeft, {w * fx, h * fy}, false);
            return l;
        };
        label("goldFont.fnt", 0.5f, 0.07f, 0.83f, 0.f)->setString("Name");
        label("goldFont.fnt", 0.5f, 0.50f, 0.83f, 0.f)->setString("Date");
        label("goldFont.fnt", 0.5f, 0.74f, 0.83f, 0.5f)->setString("Windows");
        label("goldFont.fnt", 0.5f, 0.88f, 0.83f, 0.5f)->setString("Load");
        for (int i = 0; i < kRows; i++) {
            auto& r = m_rows[size_t(i)];
            const float fy = 0.755f - 0.075f * float(i);
            r.letter = label("goldFont.fnt", 0.55f, 0.05f, fy, 0.f);
            r.name = label("chatFont.fnt", 0.6f, 0.07f, fy, 0.f);
            r.date = label("chatFont.fnt", 0.55f, 0.50f, fy, 0.f);
            r.count = label("chatFont.fnt", 0.6f, 0.74f, fy, 0.5f);
            r.load = CCMenuItemSpriteExtra::create(skin::iconButton("load", skin::Look::Normal, h * 0.062f), this, menu_selector(RecordingsPopup::onLoad));
            r.load->setTag(i);
            m_buttonMenu->addChildAtPosition(r.load, Anchor::BottomLeft, {w * 0.88f, h * fy});
        }
        auto page = [&](int tag, char const* icon, float fx) {
            auto b = CCMenuItemSpriteExtra::create(skin::iconButton(icon, skin::Look::Normal, h * 0.075f), this, menu_selector(RecordingsPopup::onPage));
            b->setTag(tag);
            m_buttonMenu->addChildAtPosition(b, Anchor::BottomLeft, {w * fx, h * 0.10f});
        };
        page(-1, "chevron_left", 0.36f);
        page(1, "chevron_right", 0.64f);
        m_pageLabel = label("chatFont.fnt", 0.6f, 0.50f, 0.10f, 0.5f);
        m_status = label("chatFont.fnt", 0.6f, 0.50f, 0.48f, 0.5f);
        m_width = w;
        startScan(G::recordingsDir());   // refreshed every time the panel opens; the last list is shown until the new one is there
        this->take();
        this->scheduleUpdate();
        return true;
    }

    void update(float) override {
        uint64_t now;
        {
            std::lock_guard g(scanState().lock);
            now = scanState().generation;
        }
        if (now != m_seen) this->take();
    }

    void take() {
        auto& s = scanState();
        std::vector<RecordingInfo> files;
        {
            std::lock_guard g(s.lock);
            m_seen = s.generation;
            m_scanned = s.scanned;
            files = s.files;
        }
        m_groups = groupRecordings(std::move(files));
        m_pages = pageRecordings(m_groups, kRows);
        this->show1();
    }

    void show1() {
        m_page = std::clamp(m_page, 0, std::max(0, int(m_pages.size()) - 1));
        for (int i = 0; i < kRows; i++) {
            auto& r = m_rows[size_t(i)];
            r.letter->setString("");
            r.name->setString("");
            r.date->setString("");
            r.count->setString("");
            r.load->setVisible(false);
            r.load->setEnabled(false);
            r.path.clear();
            if (m_pages.empty() || i >= int(m_pages[size_t(m_page)].size())) continue;
            auto const& row = m_pages[size_t(m_page)][size_t(i)];
            if (row.item < 0) {
                r.letter->setString(std::string(1, row.letter).c_str());
                continue;
            }
            for (auto const& g : m_groups) {
                if (g.letter != row.letter) continue;
                auto const& f = g.items[size_t(row.item)];
                r.name->setString(f.name.c_str());
                r.name->limitLabelWidth(m_width * 0.41f, 0.6f, 0.2f);
                r.date->setString(dateText(f.createdUtc).c_str());
                r.date->limitLabelWidth(m_width * 0.18f, 0.55f, 0.2f);
                const std::string n = !f.readable ? "?" : f.windows < 0 ? "-" : std::to_string(f.windows) + (f.stale ? " (stale)" : "");
                r.count->setString(n.c_str());
                r.load->setVisible(true);
                r.load->setEnabled(true);
                r.path = f.path;
            }
        }
        m_status->setString(!m_pages.empty() ? "" : m_scanned ? "No .gdfwr files in the save folder." : "Scanning...");
        m_pageLabel->setString(m_pages.empty() ? "" : ("Page " + std::to_string(m_page + 1) + " of " + std::to_string(m_pages.size())).c_str());
    }

    void onPage(CCObject* s) {
        m_page += static_cast<CCNode*>(s)->getTag();
        this->show1();
    }

    void onLoad(CCObject* s) {
        auto const path = m_rows[size_t(static_cast<CCNode*>(s)->getTag())].path;
        if (path.empty()) return;
        auto load = m_load;
        this->onClose(nullptr);
        if (load) load(path);
    }

    CursorLease m_cursor;
    std::function<void(std::filesystem::path)> m_load;
    std::array<Row, kRows> m_rows{};
    std::vector<RecordingGroup> m_groups;
    std::vector<std::vector<RecordingRow>> m_pages;
    CCLabelBMFont *m_pageLabel = nullptr, *m_status = nullptr;
    int m_page = 0;
    uint64_t m_seen = 0;
    bool m_scanned = false;
    float m_width = 0.f;
};

}  // namespace

void openRecordings(std::function<void(std::filesystem::path)> load) {
    if (auto* p = RecordingsPopup::create(std::move(load))) p->show();
}

}  // namespace gdfwr::ui
