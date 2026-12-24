#include "Overlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace gdfwr {
namespace {
std::string sf(char const* f, ...) __attribute__((format(printf, 1, 2)));
std::string sf(char const* f, ...) {
    va_list a, a2;
    va_start(a, f);
    va_copy(a2, a);
    const int n = std::vsnprintf(nullptr, 0, f, a);   // the length first: a polyline holds thousands of characters
    va_end(a);
    std::string out(n > 0 ? size_t(n) : 0, '\0');
    if (n > 0) std::vsnprintf(out.data(), out.size() + 1, f, a2);
    va_end(a2);
    return out;
}

float dist(TrailPoint const& a, TrailPoint const& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Keeps at most about `maxPoints` points: every k-th point before `keepFrom`, every point from there on.
void thin(std::vector<TrailPoint>& v, size_t maxPoints, int keepFrom) {
    if (v.size() <= maxPoints) return;
    size_t tail = 0;
    for (auto const& p : v) if (p.tick >= keepFrom) tail++;
    const size_t head = v.size() - tail;
    const size_t room = maxPoints > tail ? maxPoints - tail : 1;
    const size_t k = std::max<size_t>(1, (head + room - 1) / room);
    std::vector<TrailPoint> out;
    out.reserve(maxPoints + 2);
    for (size_t i = 0; i < v.size(); i++) {
        const bool keep = v[i].tick >= keepFrom || i % k == 0 || i + 1 == v.size();
        if (keep) out.push_back(v[i]);
    }
    v = std::move(out);
}
}  // namespace

TrailModel buildTrails(std::vector<Sample> const& sim, TickSeries const& real, int firstVisible, int firstHidden, int after) {
    TrailModel m;
    m.firstVisible = firstVisible;
    m.firstHidden = firstHidden;
    int realEnd = -1;
    for (int t = real.size() - 1; t >= 0; t--) if (real.has(t)) { realEnd = t; break; }
    const int simEnd = int(sim.size()) - 1;
    m.realEnd = realEnd;
    m.silentEnd = simEnd;
    if (realEnd < 1 || simEnd < 1) return m;
    // the first tick at which the positions differ by more than the gate's limit
    const int both = std::min(realEnd, simEnd);
    for (int t = 0; t <= both && m.firstDiff < 0; t++) {
        if (!real.has(t)) continue;
        Sample const& a = sim[size_t(t)];
        Sample const& b = real.s[size_t(t)];
        if (std::fabs(a.x1 - b.x1) > kTraceEpsilon || std::fabs(a.y1 - b.y1) > kTraceEpsilon) m.firstDiff = t;
    }
    int last = std::max(realEnd, simEnd);
    if (m.firstDiff >= 0 && after > 0 && m.firstDiff + after < last) { last = m.firstDiff + after; m.cutAtDivergence = true; }
    m.lastTick = last;
    for (int t = 0; t <= std::min(last, realEnd); t++)
        if (real.has(t)) m.real.push_back({t, real.s[size_t(t)].x1, real.s[size_t(t)].y1});
    for (int t = 0; t <= std::min(last, simEnd); t++) m.silent.push_back({t, sim[size_t(t)].x1, sim[size_t(t)].y1});
    if (m.real.size() < 2 || m.silent.size() < 2) { m = TrailModel{}; return m; }
    // the distances (before thinning, so that the numbers are exact)
    {
        size_t j = 0;
        for (auto const& p : m.real) {
            while (j + 1 < m.silent.size() && m.silent[j].tick < p.tick) j++;
            if (m.silent[j].tick != p.tick) continue;
            const float d = dist(p, m.silent[j]);
            m.gapMax = std::max(m.gapMax, d);
            if (p.tick == m.firstDiff) m.gapAtFirst = d;
            if (p.tick <= last) { m.gapAtLast = d; m.gapLastTick = p.tick; }
        }
    }
    const int keepFrom = m.firstDiff >= 0 ? std::max(0, m.firstDiff - 120) : (firstVisible >= 0 ? std::max(0, firstVisible - 120) : (1 << 30));
    thin(m.real, kTrailMaxPoints, keepFrom);
    thin(m.silent, kTrailMaxPoints, keepFrom);
    m.minX = m.maxX = m.real[0].x;
    m.minY = m.maxY = m.real[0].y;
    for (auto const* v : {&m.real, &m.silent})
        for (auto const& p : *v) { m.minX = std::min(m.minX, p.x); m.maxX = std::max(m.maxX, p.x); m.minY = std::min(m.minY, p.y); m.maxY = std::max(m.maxY, p.y); }
    m.valid = true;
    return m;
}

bool trailsNeeded(TrailModel const& m) { return m.valid && (m.firstDiff >= 0 || m.firstVisible >= 0 || m.firstHidden >= 0); }

static TrailView fitBox(float x0, float x1, float y0, float y1, float w, float h, float margin, float minExtent) {
    TrailView v;
    float ex = std::max(x1 - x0, minExtent), ey = std::max(y1 - y0, minExtent);
    v.cx = 0.5f * (x0 + x1);
    v.cy = 0.5f * (y0 + y1);
    const float aw = std::max(1.f, w - 2.f * margin), ah = std::max(1.f, h - 2.f * margin);
    v.scale = std::min(aw / ex, ah / ey);
    return v;
}

TrailView trailFitAll(TrailModel const& m, float w, float h, float margin) { return fitBox(m.minX, m.maxX, m.minY, m.maxY, w, h, margin, 1.f); }

TrailView trailFitTicks(TrailModel const& m, int from, int to, float w, float h, float margin, float minExtent) {
    bool any = false;
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    for (auto const* v : {&m.real, &m.silent})
        for (auto const& p : *v) {
            if (p.tick < from || p.tick > to) continue;
            if (!any) { x0 = x1 = p.x; y0 = y1 = p.y; any = true; }
            x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
        }
    if (!any) return trailFitAll(m, w, h, margin);
    return fitBox(x0, x1, y0, y1, w, h, margin, minExtent);
}

std::vector<std::string> trailLegend(TrailModel const& m) {
    std::vector<std::string> v;
    v.push_back("GREEN = real playback    RED = silent replay (player 1, one point per tick)");
    if (m.firstDiff >= 0)
        v.push_back(sf("They first differ at tick %d (yellow dot); there they are %.4f units apart, %.2f at tick %d, at most %.2f. Drawn to tick %d%s.", m.firstDiff, double(m.gapAtFirst),
                       double(m.gapAtLast), m.gapLastTick, double(m.gapMax), m.lastTick, m.cutAtDivergence ? " (one second after the first difference)" : ""));
    else
        v.push_back(sf("The positions are equal at every drawn tick (to tick %d); the runs differ in something else (see the report).", m.lastTick));
    if (m.firstVisible >= 0 && m.firstVisible != m.firstDiff) v.push_back(sf("Earliest visible difference (rotation, hit box, vehicle or position): tick %d (white dot).", m.firstVisible));
    if (m.firstHidden >= 0) v.push_back(sf("Earliest named hidden value that differs: tick %d (cyan dot).", m.firstHidden));
    if (m.silentEnd < m.realEnd && m.silentEnd <= m.lastTick) v.push_back(sf("The red trail ends at tick %d (the silent replay ended or died there), the green one at tick %d.", m.silentEnd, m.realEnd));
    return v;
}

static std::string xmlEscape(std::string const& t) {
    std::string o;
    for (char c : t) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else o += c;
    }
    return o;
}

static void svgView(std::string& o, TrailModel const& m, TrailView v, int from, int to, float x0, float y0, float w, float h, char const* title) {
    o += sf("<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" fill=\"#111\" stroke=\"#888\"/>\n", double(x0), double(y0), double(w), double(h));
    o += sf("<text x=\"%.1f\" y=\"%.1f\" fill=\"#fff\" font-size=\"14\">%s</text>\n", double(x0), double(y0 - 6.f), title);
    auto X = [&](TrailPoint const& p) { return x0 + w * 0.5f + (p.x - v.cx) * v.scale; };
    auto Y = [&](TrailPoint const& p) { return y0 + h * 0.5f - (p.y - v.cy) * v.scale; };   // the level's y goes up, the picture's down
    auto line = [&](std::vector<TrailPoint> const& pts, char const* color, double width) {
        std::string pl;
        for (auto const& p : pts) if (p.tick >= from && p.tick <= to) pl += sf("%.2f,%.2f ", double(X(p)), double(Y(p)));
        if (!pl.empty()) o += sf("<polyline fill=\"none\" stroke=\"%s\" stroke-width=\"%.1f\" points=\"%s\"/>\n", color, width, pl.c_str());
    };
    line(m.real, "#26f23c", 3.0);
    line(m.silent, "#ff2626", 1.4);
    auto dot = [&](std::vector<TrailPoint> const& pts, int tick, char const* color, double r) {
        if (tick < from || tick > to) return;
        for (auto const& p : pts)
            if (p.tick == tick) { o += sf("<circle cx=\"%.2f\" cy=\"%.2f\" r=\"%.1f\" fill=\"%s\"/>\n", double(X(p)), double(Y(p)), r, color); return; }
    };
    if (m.firstHidden >= 0) dot(m.real, m.firstHidden, "#1ae6ff", 6);
    if (m.firstVisible >= 0 && m.firstVisible != m.firstDiff) dot(m.real, m.firstVisible, "#ffffff", 5);
    if (m.firstDiff >= 0) dot(m.silent, m.firstDiff, "#ffe619", 6);
}

std::string trailsSvg(TrailModel const& m) {
    if (!m.valid) return {};
    const float W = 1200, VW = 570, VH = 430, top = 30;
    auto const legend = trailLegend(m);
    const float H = top + VH + 20.f + 20.f * float(legend.size() + 2);
    std::string o = sf("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.0f\" height=\"%.0f\" viewBox=\"0 0 %.0f %.0f\" font-family=\"monospace\">\n<rect width=\"100%%\" height=\"100%%\" fill=\"#222\"/>\n",
                       double(W), double(H), double(W), double(H));
    const int anchor = m.firstDiff >= 0 ? m.firstDiff : (m.firstVisible >= 0 ? m.firstVisible : (m.firstHidden >= 0 ? m.firstHidden : m.lastTick));
    const int zoomFrom = std::max(0, anchor - 60);
    svgView(o, m, trailFitAll(m, VW, VH, 12.f), 0, m.lastTick, 10, top, VW, VH, sf("Real playback vs silent replay: ticks 0 to %d", m.lastTick).c_str());
    svgView(o, m, trailFitTicks(m, zoomFrom, m.lastTick, VW, VH, 12.f), zoomFrom, m.lastTick, 20 + VW, top, VW, VH, sf("Enlarged: ticks %d to %d", zoomFrom, m.lastTick).c_str());
    float y = top + VH + 24.f;
    for (auto const& l : legend) { o += sf("<text x=\"10\" y=\"%.0f\" fill=\"#ddd\" font-size=\"13\">%s</text>\n", double(y), xmlEscape(l).c_str()); y += 20.f; }
    o += sf("<text x=\"10\" y=\"%.0f\" fill=\"#aaa\" font-size=\"12\">green = real playback, red = silent replay (red on green = they agree). yellow = first position difference, white = first visible difference, cyan = first hidden value that differs.</text>\n</svg>\n", double(y));
    return o;
}

}  // namespace gdfwr
