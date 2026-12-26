#!/usr/bin/env python3
"""GDFWR UI textures: buttons, glyphs, HUD panel pieces and widgets.

Everything is plain vector geometry on a fixed grid (glyphs: 128 units, one stroke weight, one outline weight), rendered with cairosvg and
composited with Pillow. Nothing is generated or hand-painted, so every file can be rebuilt exactly:

    python3 gen_ui_textures.py [--out DIR]

Output (flat, so every file can be listed under "resources" in mod.json):
    base_*.png    empty button bases (circle / rounded square, normal / on / off)
    icon_*.png    the glyph alone (white, dark outline, hard shadow) - put it on any base
    btn_*.png     glyph already on the circle base; btn_*_off.png = disabled; btn_*_on.png = toggled on (a few)
    btn_wide*.png 9-slice base for text buttons
    hud_*.png     panel, header, inset, chips, divider, tooltip, progress, toggle, checkbox, slider, scrollbar, rec pill
    badge_*.png   round status badges
    README.txt    sizes and 9-slice insets
"""
import argparse
import math
import os

import cairosvg
from PIL import Image, ImageDraw, ImageFont

# ------------------------------------------------------------------ palette
OUT = "#04181d"          # outlines: near-black teal, the same on every asset
TEAL_RIM = ("#6bf5e2", "#0b7f7d")     # bevel ring top -> bottom
TEAL_FACE = ("#34ddc9", "#12a59f")    # face top -> bottom
EMERALD = "#25d07a"
HUD_FILL = "#07161b"

PALETTES = {
    "teal": dict(rim=("#6bf5e2", "#0b7f7d"), face=("#34ddc9", "#12a59f"), hi=0.42),
    "on": dict(rim=("#3fe6d2", "#0b8480"), face=("#ffffff", "#cfeeea"), hi=0.0),
    "off": dict(rim=("#a3adad", "#566363"), face=("#8e9a9a", "#6c7979"), hi=0.25),
    "green": dict(rim=("#8cf7a6", "#14803a"), face=("#3ad56f", "#1a9e4b"), hi=0.5),
    "amber": dict(rim=("#ffe98a", "#a8700a"), face=("#ffc83a", "#e08e0b"), hi=0.5),
    "red": dict(rim=("#ff9a9a", "#8f1c24"), face=("#ff5f64", "#d2303a"), hi=0.5),
}

# glyph paints: main gradient (top, bottom), mid, detail
GLYPH_MODES = {
    "white": dict(main=("#ffffff", "#c6efe9"), mid="#9bded5", detail="#0b4d52", red=("#ff8585", "#e23a45"), out=OUT, shadow=0.34),
    "off": dict(main=("#dfe6e6", "#b4bfbf"), mid="#a3afaf", detail="#566566", red=("#dfe6e6", "#b4bfbf"), out="#2a3738", shadow=0.18),
    "teal": dict(main=("#2fe0cc", "#0e9a95"), mid="#0a7f7d", detail="#ffffff", red=("#ff6b70", "#d2303a"), out=OUT, shadow=0.0),
}

O = 5   # glyph outline, per side, in 128-grid units
SW = 11  # the one stroke weight of every glyph


# ------------------------------------------------------------------ path helpers
def circle(cx, cy, r):
    return f"M{cx - r:.2f},{cy:.2f} a{r},{r} 0 1 0 {2 * r},0 a{r},{r} 0 1 0 {-2 * r},0Z"


def rrect(x, y, w, h, r):
    r = min(r, w / 2, h / 2)
    return (f"M{x + r:.2f},{y:.2f} H{x + w - r:.2f} A{r},{r} 0 0 1 {x + w:.2f},{y + r:.2f} V{y + h - r:.2f} A{r},{r} 0 0 1 {x + w - r:.2f},{y + h:.2f} "
            f"H{x + r:.2f} A{r},{r} 0 0 1 {x:.2f},{y + h - r:.2f} V{y + r:.2f} A{r},{r} 0 0 1 {x + r:.2f},{y:.2f}Z")


def poly(pts, close=True):
    d = "M" + " L".join(f"{x:.2f},{y:.2f}" for x, y in pts)
    return d + ("Z" if close else "")


def pol(cx, cy, r, a):
    return cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a))


def arc(cx, cy, r, a0, a1):
    """Open arc, angles in degrees (y down: 270 = top); a1 > a0 runs clockwise on screen."""
    x0, y0 = pol(cx, cy, r, a0)
    x1, y1 = pol(cx, cy, r, a1)
    large = 1 if abs(a1 - a0) > 180 else 0
    sweep = 1 if a1 > a0 else 0
    return f"M{x0:.2f},{y0:.2f} A{r},{r} 0 {large} {sweep} {x1:.2f},{y1:.2f}"


def head(tip, direction, length, half):
    """Arrow head triangle (tip, unit direction)."""
    dx, dy = direction
    n = math.hypot(dx, dy)
    dx, dy = dx / n, dy / n
    bx, by = tip[0] - dx * length, tip[1] - dy * length
    px, py = -dy, dx
    return [(tip[0], tip[1]), (bx + px * half, by + py * half), (bx - px * half, by - py * half)]


def rot(pts, ang, c=(64, 64)):
    a = math.radians(ang)
    out = []
    for x, y in pts:
        x -= c[0]
        y -= c[1]
        out.append((c[0] + x * math.cos(a) - y * math.sin(a), c[1] + x * math.sin(a) + y * math.cos(a)))
    return out


def gear(cx, cy, n, ro, ri, hole):
    pts = []
    step = 360.0 / n
    for i in range(n):
        a = i * step - 90
        for da, r in ((-0.30 * step, ri), (-0.17 * step, ro), (0.17 * step, ro), (0.30 * step, ri)):
            pts.append(pol(cx, cy, r, a + da))
    return poly(pts) + " " + circle(cx, cy, hole)


# ------------------------------------------------------------------ shape constructors
def F(d, rw=6, paint="main", cut=False, eo=False):
    return dict(k="f", d=d, rw=rw, paint=paint, cut=cut, eo=eo)


def S(d, w=SW, paint="main", cut=False):
    return dict(k="s", d=d, w=w, paint=paint, cut=cut)


def D(d, paint="detail", k="f", w=SW, eo=False):
    return dict(k="d", d=d, paint=paint, kind=k, w=w, eo=eo)


# ------------------------------------------------------------------ the glyph set (128 grid, centre 64,64, content inside 18..110)
def floppy(s=1.0, dx=0.0, dy=0.0):
    def X(x): return 64 + (x - 64) * s + dx
    def Y(y): return 64 + (y - 64) * s + dy
    body = f"M{X(30)},{Y(26)} H{X(86)} L{X(100)},{Y(40)} V{Y(98)} H{X(30)} Z"
    shutter = rrect(X(44), Y(26), 38 * s, 22 * s, 3)
    label = rrect(X(42), Y(66), 44 * s, 32 * s, 3)
    return [F(body, rw=6), D(shutter, "detail"), D(label, "mid")]


def glyphs():
    g = {}
    g["record"] = [F(circle(64, 64, 30), rw=0, paint="red")]
    g["stop"] = [F(poly([(42, 42), (86, 42), (86, 86), (42, 86)]), rw=10)]
    g["play"] = [F(poly([(48, 36), (48, 92), (96, 64)]), rw=9)]
    g["pause"] = [F(poly([(42, 38), (52, 38), (52, 90), (42, 90)]), rw=8), F(poly([(76, 38), (86, 38), (86, 90), (76, 90)]), rw=8)]
    g["step_forward"] = [F(poly([(34, 36), (34, 92), (78, 64)]), rw=8), F(poly([(88, 38), (96, 38), (96, 90), (88, 90)]), rw=8)]
    g["step_backward"] = [F(poly([(94, 36), (94, 92), (50, 64)]), rw=8), F(poly([(32, 38), (40, 38), (40, 90), (32, 90)]), rw=8)]
    g["fast_forward"] = [F(poly([(26, 38), (26, 90), (60, 64)]), rw=8), F(poly([(62, 38), (62, 90), (96, 64)]), rw=8)]
    g["rewind"] = [F(poly([(102, 38), (102, 90), (68, 64)]), rw=8), F(poly([(66, 38), (66, 90), (32, 64)]), rw=8)]
    # reset: clockwise arc (gap at the top) with a head at its end
    a0, a1 = -25, 235
    end = pol(64, 64, 31, a1)
    tang = (-math.sin(math.radians(a1)), math.cos(math.radians(a1)))
    tip = (end[0] + tang[0] * 12, end[1] + tang[1] * 12)
    g["reset"] = [S(arc(64, 64, 31, a0, a1)), F(poly(head(tip, tang, 24, 17)), rw=5)]
    g["settings"] = [F(gear(64, 64, 8, 42, 32, 13), rw=4, eo=True)]
    lens = "M14,64 C34,34 94,34 114,64 C94,94 34,94 14,64Z"
    g["eye"] = [F(lens, rw=4), D(circle(64, 64, 19), "detail"), D(circle(58, 58, 5.5), "hi")]
    g["eye_hidden"] = [F(lens, rw=4), D(circle(64, 64, 19), "detail"), D(circle(58, 58, 5.5), "hi"),
                    S("M28,104 L100,24", w=SW, cut=True)]
    g["chevron_up"] = [S("M34,78 L64,48 L94,78", w=14)]
    g["chevron_down"] = [S("M34,50 L64,80 L94,50", w=14)]
    g["chevron_left"] = [S("M78,34 L48,64 L78,94", w=14)]
    g["chevron_right"] = [S("M50,34 L80,64 L50,94", w=14)]
    g["close"] = [S("M40,40 L88,88", w=14), S("M88,40 L40,88", w=14)]
    g["check"] = [S("M32,66 L54,88 L96,42", w=14)]
    g["plus"] = [S("M64,32 V96", w=14), S("M32,64 H96", w=14)]
    g["minus"] = [S("M32,64 H96", w=14)]
    g["menu"] = [S("M30,38 H98", w=11), S("M30,64 H98", w=11), S("M30,90 H98", w=11)]
    g["analyze"] = [S(circle(54, 54, 26), w=SW), S("M74,74 L98,98", w=15)]
    g["replay"] = [S(circle(64, 64, 40), w=SW), F(poly([(54, 46), (54, 82), (84, 64)]), rw=6)]
    pencil = rot([(52, 14), (76, 14), (76, 78), (64, 104), (52, 78)], 45)
    g["edit"] = [F(poly(pencil), rw=5),
                 F(poly(rot([(52, 14), (76, 14), (76, 30), (52, 30)], 45)), rw=5, paint="mid", cut=True),
                 F(poly(rot([(52, 78), (76, 78), (64, 104)], 45)), rw=5, paint="mid", cut=True)]
    g["save"] = floppy()
    g["save_as"] = floppy(0.84, -6, -6) + [F(circle(90, 90, 22), rw=0, cut=True), D(poly([(90, 80), (90, 100)], False), "detail", "s", 7),
                                          D(poly([(80, 90), (100, 90)], False), "detail", "s", 7)]
    g["load"] = [F("M22,34 H52 L62,46 H100 V92 H22 Z", rw=6),
                 F("M26,98 L36,60 H112 L102,98 Z", rw=6, paint="mid", cut=True)]
    tray = "M28,72 V98 H100 V72"
    g["import"] = [S(tray), S("M64,22 V76"), S("M42,56 L64,78 L86,56")]
    g["export"] = [S(tray), S("M64,80 V26"), S("M42,46 L64,24 L86,46")]
    spk = poly([(24, 50), (42, 50), (66, 30), (66, 98), (42, 78), (24, 78)])
    g["pitch"] = [F(spk, rw=5), S(arc(66, 64, 20, -45, 45), w=9), S(arc(66, 64, 36, -45, 45), w=9)]
    g["frame"] = [S("M24,48 V28 H44", w=11), S("M84,28 H104 V48", w=11), S("M104,80 V100 H84", w=11), S("M44,100 H24 V80", w=11),
                  F(poly([(52, 52), (76, 52), (76, 76), (52, 76)]), rw=6)]
    g["target"] = [S(circle(64, 64, 38), w=SW), F(circle(64, 64, 14), rw=0)]
    g["trash"] = [S("M26,40 H102", w=11), S("M50,36 V26 H78 V36", w=9),
                  F(poly([(36, 52), (92, 52), (86, 104), (42, 104)]), rw=5),
                  D(poly([(54, 64), (54, 92)], False), "detail", "s", 6), D(poly([(74, 64), (74, 92)], False), "detail", "s", 6)]
<<<<<<< HEAD
    g["library"] = [F(poly([(22, 26), (44, 26), (44, 102), (22, 102)]), rw=5), F(poly([(54, 26), (76, 26), (76, 102), (54, 102)]), rw=5, paint="mid"),
                    F(poly([(84, 34), (102, 29), (118, 98), (100, 103)]), rw=5),
                    D(poly([(28, 42), (38, 42)], False), "detail", "s", 6), D(poly([(28, 86), (38, 86)], False), "detail", "s", 6)]
    g["pathfinder"] = [S("M34,94 C66,94 82,86 64,68 C46,50 58,36 88,34", w=10), F(circle(30, 94, 12), rw=0),
                       F(poly([(96, 16), (114, 34), (96, 52), (78, 34)]), rw=5, cut=True)]
=======
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
    g["copy"] = [F(poly([(30, 24), (78, 24), (78, 82), (30, 82)]), rw=6, paint="mid"),
                 F(poly([(50, 46), (98, 46), (98, 104), (50, 104)]), rw=6, cut=True)]
    g["info"] = [F(circle(64, 64, 42), rw=0), D(circle(64, 40, 6.5), "detail"), D(rrect(58, 54, 12, 38, 3), "detail")]
    g["warning"] = [F(poly([(64, 20), (112, 100), (16, 100)]), rw=9), D(rrect(58.5, 50, 11, 28, 4), "detail"), D(circle(64, 88, 6), "detail")]
    g["click"] = [F(poly([(38, 20), (38, 94), (56, 77), (70, 108), (84, 101), (70, 70), (96, 70)]), rw=5)]
    return g


# ------------------------------------------------------------------ glyph renderer
def glyph_svg(shapes, mode="white", size=256):
    m = GLYPH_MODES[mode]
    defs = (f'<linearGradient id="gm" gradientUnits="userSpaceOnUse" x1="0" y1="20" x2="0" y2="108"><stop offset="0" stop-color="{m["main"][0]}"/><stop offset="1" stop-color="{m["main"][1]}"/></linearGradient>'
            f'<linearGradient id="gr" gradientUnits="userSpaceOnUse" x1="0" y1="34" x2="0" y2="94"><stop offset="0" stop-color="{m["red"][0]}"/><stop offset="1" stop-color="{m["red"][1]}"/></linearGradient>')

    def paint(name):
        return {"main": "url(#gm)", "red": "url(#gr)", "mid": m["mid"], "detail": m["detail"], "hi": "#ffffff"}[name]

    def fill_el(s):
        p = paint(s["paint"])
        if s["k"] == "s":
            return f'<path d="{s["d"]}" fill="none" stroke="{p}" stroke-width="{s["w"]}" stroke-linecap="round" stroke-linejoin="round"/>'
        eo = ' fill-rule="evenodd"' if s.get("eo") else ""
        return f'<path d="{s["d"]}" fill="{p}"{eo} stroke="{p}" stroke-width="{s["rw"]}" stroke-linejoin="round"/>'

    def out_el(s, color):
        if s["k"] == "s":
            return f'<path d="{s["d"]}" fill="none" stroke="{color}" stroke-width="{s["w"] + 2 * O}" stroke-linecap="round" stroke-linejoin="round"/>'
        eo = ' fill-rule="evenodd"' if s.get("eo") else ""
        return f'<path d="{s["d"]}" fill="{color}"{eo} stroke="{color}" stroke-width="{s["rw"] + 2 * O}" stroke-linejoin="round"/>'

    body = []
    # hard shadow: the silhouette of everything that has an outline, moved down, one opacity for the whole group
    if m["shadow"] > 0:
        sh = "".join(out_el(s, "#000") for s in shapes if s["k"] != "d")
        body.append(f'<g transform="translate(0,4)" opacity="{m["shadow"]}">{sh}</g>')
    batch = []

    def flush():
        nonlocal batch
        if batch:
            body.append("".join(out_el(s, m["out"]) for s in batch))
            body.append("".join(fill_el(s) for s in batch))
            batch = []

    for s in shapes:
        if s["k"] == "d":
            flush()
            if s["kind"] == "s":
                body.append(f'<path d="{s["d"]}" fill="none" stroke="{paint(s["paint"])}" stroke-width="{s["w"]}" stroke-linecap="round"/>')
            else:
                body.append(f'<path d="{s["d"]}" fill="{paint(s["paint"])}"/>')
        elif s["cut"]:
            flush()
            body.append(out_el(s, m["out"]))
            body.append(fill_el(s))
        else:
            batch.append(s)
    flush()
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128" width="{size}" height="{size}"><defs>{defs}</defs>{"".join(body)}</svg>'


def render(svg, w, h=None):
    png = cairosvg.svg2png(bytestring=svg.encode(), output_width=w, output_height=h or w)
    from io import BytesIO
    return Image.open(BytesIO(png)).convert("RGBA")


# ------------------------------------------------------------------ button bases (256 canvas)
def base_circle_svg(pal):
    p = PALETTES[pal]
    cx, cy = 128, 122
    hi = ""
    if p["hi"] > 0:
        hi += f'<path d="{arc(cx, cy - 3, 80, 212, 328)}" fill="none" stroke="#fff" stroke-opacity="{p["hi"]}" stroke-width="6" stroke-linecap="round"/>'
        hi += f'<path d="{arc(cx, cy - 3, 80, 40, 140)}" fill="none" stroke="#000" stroke-opacity="0.14" stroke-width="6" stroke-linecap="round"/>'
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256"><defs>'
            f'<linearGradient id="rim" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{p["rim"][0]}"/><stop offset="1" stop-color="{p["rim"][1]}"/></linearGradient>'
            f'<linearGradient id="face" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{p["face"][0]}"/><stop offset="1" stop-color="{p["face"][1]}"/></linearGradient></defs>'
            f'<circle cx="{cx}" cy="{cy + 12}" r="114" fill="#000" fill-opacity="0.34"/>'
            f'<circle cx="{cx}" cy="{cy}" r="114" fill="{OUT}"/>'
            f'<circle cx="{cx}" cy="{cy}" r="104" fill="url(#rim)"/>'
            f'<circle cx="{cx}" cy="{cy - 3}" r="92" fill="url(#face)"/>{hi}</svg>')


def base_square_svg(pal):
    p = PALETTES[pal]
    hi = ""
    if p["hi"] > 0:
        hi = f'<path d="M62,36 H194" stroke="#fff" stroke-opacity="{p["hi"]}" stroke-width="6" stroke-linecap="round"/>'
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256"><defs>'
            f'<linearGradient id="rim" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{p["rim"][0]}"/><stop offset="1" stop-color="{p["rim"][1]}"/></linearGradient>'
            f'<linearGradient id="face" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{p["face"][0]}"/><stop offset="1" stop-color="{p["face"][1]}"/></linearGradient></defs>'
            f'<path d="{rrect(14, 20, 228, 228, 58)}" fill="#000" fill-opacity="0.34"/>'
            f'<path d="{rrect(14, 8, 228, 228, 58)}" fill="{OUT}"/>'
            f'<path d="{rrect(24, 18, 208, 208, 48)}" fill="url(#rim)"/>'
            f'<path d="{rrect(36, 27, 184, 184, 38)}" fill="url(#face)"/>{hi}</svg>')


def wide_svg(pal, w=384, h=128):
    p = PALETTES[pal]
    r = 44
    hi = ""
    if p["hi"] > 0:
        hi = f'<path d="M{r + 6},31 H{w - r - 6}" stroke="#fff" stroke-opacity="{p["hi"]}" stroke-width="5" stroke-linecap="round"/>'
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>'
            f'<linearGradient id="rim" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{p["rim"][0]}"/><stop offset="1" stop-color="{p["rim"][1]}"/></linearGradient>'
            f'<linearGradient id="face" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{p["face"][0]}"/><stop offset="1" stop-color="{p["face"][1]}"/></linearGradient></defs>'
            f'<path d="{rrect(4, 14, w - 8, h - 18, r)}" fill="#000" fill-opacity="0.34"/>'
            f'<path d="{rrect(4, 4, w - 8, h - 18, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(10, 10, w - 20, h - 30, r - 6)}" fill="url(#rim)"/>'
            f'<path d="{rrect(17, 15, w - 34, h - 38, r - 13)}" fill="url(#face)"/>{hi}</svg>')


# ------------------------------------------------------------------ HUD pieces
def grad_defs():
    return (f'<linearGradient id="rimh" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#2fe6d4"/><stop offset="1" stop-color="{EMERALD}"/></linearGradient>'
            f'<linearGradient id="rimh2" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#1fae9f"/><stop offset="1" stop-color="#1b9a5d"/></linearGradient>'
            f'<linearGradient id="sheen" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity="0.07"/><stop offset="1" stop-color="#fff" stop-opacity="0"/></linearGradient>'
            f'<linearGradient id="edge" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity="0.20"/><stop offset="0.5" stop-color="#fff" stop-opacity="0.02"/><stop offset="1" stop-color="#fff" stop-opacity="0.06"/></linearGradient>')


def ring(x, y, w, h, r, t):
    """Evenodd ring: the rounded rect (x,y,w,h,r) minus the same rect shrunk by t."""
    return rrect(x, y, w, h, r) + " " + rrect(x + t, y + t, w - 2 * t, h - 2 * t, max(r - t, 1))


def hud_panel_svg(w=512, h=320, r=46, rim=7, fill_alpha=0.86, header=False):
    x, y = 6, 4
    pw, ph = w - 12, h - 20
    inner_r = r - 3 - rim
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>{grad_defs()}'
            f'<clipPath id="ic"><path d="{rrect(x + 3 + rim, y + 3 + rim, pw - 6 - 2 * rim, ph - 6 - 2 * rim, inner_r)}"/></clipPath></defs>'
            f'<path d="{rrect(x, y + 8, pw, ph, r)}" fill="#000" fill-opacity="0.34"/>'                       # crisp drop shadow
            f'<path d="{ring(x, y, pw, ph, r, 3)}" fill="{OUT}" fill-opacity="0.95" fill-rule="evenodd"/>'    # outer outline
            f'<path d="{ring(x + 3, y + 3, pw - 6, ph - 6, r - 3, rim)}" fill="url(#rimh)" fill-rule="evenodd"/>'   # accent rim
            f'<path d="{rrect(x + 3 + rim, y + 3 + rim, pw - 6 - 2 * rim, ph - 6 - 2 * rim, inner_r)}" fill="{HUD_FILL}" fill-opacity="{fill_alpha}"/>'
            f'<g clip-path="url(#ic)"><rect x="0" y="{y + 3 + rim}" width="{w}" height="64" fill="url(#sheen)"/></g>'
            f'<path d="{rrect(x + 3 + rim + 1.5, y + 3 + rim + 1.5, pw - 6 - 2 * rim - 3, ph - 6 - 2 * rim - 3, inner_r - 1.5)}" fill="none" stroke="url(#edge)" stroke-width="3"/>'
            f'</svg>')


def hud_header_svg(w=512, h=88):
    """A strip for the top of the panel: it sits inside the rim, rounded at the top only, with a engraved line at the bottom."""
    r = 36
    d = f"M0,{h} V{r} A{r},{r} 0 0 1 {r},0 H{w - r} A{r},{r} 0 0 1 {w},{r} V{h} Z"
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>'
            f'<linearGradient id="hg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#103038"/><stop offset="1" stop-color="#0b2127"/></linearGradient></defs>'
            f'<path d="{d}" fill="url(#hg)" fill-opacity="0.95"/>'
            f'<rect x="0" y="{h - 6}" width="{w}" height="3" fill="#021015" fill-opacity="0.9"/>'
            f'<rect x="0" y="{h - 3}" width="{w}" height="3" fill="#2fe6d4" fill-opacity="0.35"/></svg>')


def hud_inset_svg(w=512, h=192, r=30):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>'
            f'<linearGradient id="in" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#020b0e" stop-opacity="0.78"/><stop offset="1" stop-color="#04151a" stop-opacity="0.68"/></linearGradient></defs>'
            f'<path d="{rrect(4, 6, w - 8, h - 10, r)}" fill="#fff" fill-opacity="0.10"/>'                      # lower lip catches light
            f'<path d="{rrect(4, 3, w - 8, h - 10, r)}" fill="{OUT}" fill-opacity="0.95"/>'
            f'<path d="{rrect(8, 7, w - 16, h - 18, r - 4)}" fill="url(#in)"/>'
            f'<path d="M{r + 4},9 H{w - r - 4}" stroke="#000" stroke-opacity="0.45" stroke-width="4" stroke-linecap="round"/></svg>')


def hud_chip_svg(active=False, w=256, h=96):
    r = h / 2 - 4
    edge = "url(#rimh)" if active else "#2c5a5f"
    fill = "#0d2a30" if active else "#0a1d22"
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>{grad_defs()}</defs>'
            f'<path d="{rrect(4, 10, w - 8, h - 14, r)}" fill="#000" fill-opacity="0.30"/>'
            f'<path d="{rrect(4, 4, w - 8, h - 14, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(7, 7, w - 14, h - 20, r - 3)}" fill="{edge}"/>'
            f'<path d="{rrect(11, 11, w - 22, h - 28, r - 7)}" fill="{fill}"/>'
            f'<path d="M{r + 6},{14} H{w - r - 6}" stroke="#fff" stroke-opacity="0.12" stroke-width="3" stroke-linecap="round"/></svg>')


def hud_dot_svg(s=64):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {s} {s}" width="{s}" height="{s}">'
            f'<circle cx="{s / 2}" cy="{s / 2 + 3}" r="{s / 2 - 4}" fill="#000" fill-opacity="0.34"/>'
            f'<circle cx="{s / 2}" cy="{s / 2}" r="{s / 2 - 4}" fill="{OUT}"/><circle cx="{s / 2}" cy="{s / 2}" r="{s / 2 - 10}" fill="#fff"/>'
            f'<path d="{arc(s / 2, s / 2, s / 2 - 15, 215, 325)}" fill="none" stroke="#000" stroke-opacity="0.12" stroke-width="3" stroke-linecap="round" transform="rotate(180 {s / 2} {s / 2})"/></svg>')


def hud_divider_svg(w=256, h=8):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}">'
            f'<rect x="0" y="1" width="{w}" height="3" fill="#000" fill-opacity="0.6"/><rect x="0" y="4" width="{w}" height="3" fill="#fff" fill-opacity="0.13"/></svg>')


def hud_tooltip_svg(w=192, h=96):
    r = 28
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>{grad_defs()}</defs>'
            f'<path d="{rrect(4, 10, w - 8, h - 14, r)}" fill="#000" fill-opacity="0.34"/>'
            f'<path d="{rrect(4, 4, w - 8, h - 14, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(7, 7, w - 14, h - 20, r - 3)}" fill="url(#rimh2)"/>'
            f'<path d="{rrect(11, 11, w - 22, h - 28, r - 7)}" fill="#08191e" fill-opacity="0.94"/></svg>')


def progress_track_svg(w=256, h=40):
    r = h / 2 - 3
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}">'
            f'<path d="{rrect(2, 5, w - 4, h - 7, r)}" fill="#fff" fill-opacity="0.10"/>'
            f'<path d="{rrect(2, 2, w - 4, h - 7, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(5, 5, w - 10, h - 13, r - 3)}" fill="#020b0e" fill-opacity="0.9"/></svg>')


def progress_fill_svg(w=256, h=40):
    r = h / 2 - 3
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>'
            f'<linearGradient id="pf" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#2fe6d4"/><stop offset="1" stop-color="{EMERALD}"/></linearGradient>'
            f'<linearGradient id="pfv" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity="0.35"/><stop offset="0.5" stop-color="#fff" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity="0.18"/></linearGradient></defs>'
            f'<path d="{rrect(2, 2, w - 4, h - 7, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(5, 5, w - 10, h - 13, r - 3)}" fill="url(#pf)"/>'
            f'<path d="{rrect(5, 5, w - 10, h - 13, r - 3)}" fill="url(#pfv)"/></svg>')


def toggle_svg(on, w=192, h=96):
    r = h / 2 - 4
    kx = w - 4 - r - 4 if on else 4 + r + 4
    track = "url(#pf)" if on else "#17292d"
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>'
            f'<linearGradient id="pf" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#2fe6d4"/><stop offset="1" stop-color="{EMERALD}"/></linearGradient>'
            f'<linearGradient id="kn" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff"/><stop offset="1" stop-color="#c6efe9"/></linearGradient></defs>'
            f'<path d="{rrect(4, 12, w - 8, h - 14, r)}" fill="#000" fill-opacity="0.30"/>'
            f'<path d="{rrect(4, 4, w - 8, h - 14, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(10, 10, w - 20, h - 26, r - 6)}" fill="{track}"/>'
            f'<circle cx="{kx}" cy="{h / 2 + 1}" r="{r - 8}" fill="#000" fill-opacity="0.30"/>'
            f'<circle cx="{kx}" cy="{h / 2 - 3}" r="{r - 8}" fill="{OUT}"/>'
            f'<circle cx="{kx}" cy="{h / 2 - 3}" r="{r - 14}" fill="{"url(#kn)" if on else "#8c9b9c"}"/></svg>')


def checkbox_svg(on, s=96):
    chk = (f'<path d="M26,50 L41,65 L71,31" fill="none" stroke="{OUT}" stroke-width="18" stroke-linecap="round" stroke-linejoin="round"/>'
           f'<path d="M26,50 L41,65 L71,31" fill="none" stroke="#fff" stroke-width="9" stroke-linecap="round" stroke-linejoin="round"/>') if on else ""
    face = ("url(#cf)" if on else "#0a1d22")
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {s} {s}" width="{s}" height="{s}"><defs>'
            f'<linearGradient id="cf" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#34ddc9"/><stop offset="1" stop-color="#12a59f"/></linearGradient></defs>'
            f'<path d="{rrect(6, 12, s - 12, s - 16, 20)}" fill="#000" fill-opacity="0.30"/>'
            f'<path d="{rrect(6, 6, s - 12, s - 16, 20)}" fill="{OUT}"/>'
            f'<path d="{rrect(12, 12, s - 24, s - 28, 14)}" fill="{"#2c5a5f" if not on else "#0b7f7d"}"/>'
            f'<path d="{rrect(15, 15, s - 30, s - 34, 11)}" fill="{face}"/>{chk}</svg>')


def slider_track_svg(w=256, h=24):
    r = h / 2 - 2
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}">'
            f'<path d="{rrect(2, 4, w - 4, h - 5, r)}" fill="#fff" fill-opacity="0.10"/>'
            f'<path d="{rrect(2, 2, w - 4, h - 5, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(5, 5, w - 10, h - 11, r - 3)}" fill="#0d2a30"/></svg>')


def slider_knob_svg(s=96):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {s} {s}" width="{s}" height="{s}"><defs>'
            f'<linearGradient id="kf" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#34ddc9"/><stop offset="1" stop-color="#12a59f"/></linearGradient></defs>'
            f'<circle cx="{s / 2}" cy="{s / 2 + 7}" r="{s / 2 - 8}" fill="#000" fill-opacity="0.32"/>'
            f'<circle cx="{s / 2}" cy="{s / 2}" r="{s / 2 - 8}" fill="{OUT}"/>'
            f'<circle cx="{s / 2}" cy="{s / 2}" r="{s / 2 - 14}" fill="url(#kf)"/>'
            f'<path d="{arc(s / 2, s / 2 - 1, s / 2 - 22, 215, 325)}" fill="none" stroke="#fff" stroke-opacity="0.55" stroke-width="4" stroke-linecap="round"/></svg>')


def scroll_track_svg(w=32, h=160):
    r = w / 2 - 2
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}">'
            f'<path d="{rrect(3, 4, w - 6, h - 6, r)}" fill="#fff" fill-opacity="0.10"/>'
            f'<path d="{rrect(3, 2, w - 6, h - 6, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(6, 5, w - 12, h - 12, r - 3)}" fill="#0d2a30"/></svg>')


def scroll_thumb_svg(w=32, h=96):
    r = w / 2 - 2
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>'
            f'<linearGradient id="tf" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#34ddc9"/><stop offset="1" stop-color="#12a59f"/></linearGradient></defs>'
            f'<path d="{rrect(3, 5, w - 6, h - 7, r)}" fill="#000" fill-opacity="0.3"/>'
            f'<path d="{rrect(3, 2, w - 6, h - 7, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(6, 5, w - 12, h - 13, r - 3)}" fill="url(#tf)"/></svg>')


def rec_pill_svg(w=256, h=96):
    r = h / 2 - 4
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs>'
            f'<linearGradient id="rd" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ff8585"/><stop offset="1" stop-color="#e23a45"/></linearGradient></defs>'
            f'<path d="{rrect(4, 10, w - 8, h - 14, r)}" fill="#000" fill-opacity="0.30"/>'
            f'<path d="{rrect(4, 4, w - 8, h - 14, r)}" fill="{OUT}"/>'
            f'<path d="{rrect(8, 8, w - 16, h - 22, r - 4)}" fill="#2a0f14" fill-opacity="0.96"/>'
            f'<circle cx="{r + 10}" cy="{(h - 10) / 2 + 4}" r="14" fill="{OUT}"/><circle cx="{r + 10}" cy="{(h - 10) / 2 + 4}" r="10" fill="url(#rd)"/></svg>')


# ------------------------------------------------------------------ composition
def compose_button(glyph_name, shapes, pal, mode, gscale=172):
    base = render(base_circle_svg(pal), 256)
    gl = render(glyph_svg(shapes, mode, gscale), gscale)
    base.alpha_composite(gl, (128 - gscale // 2, 119 - gscale // 2))
    return base


ON_SET = ["record", "play", "pause", "eye", "settings", "pitch", "replay", "analyze"]


def build(out):
    os.makedirs(out, exist_ok=True)
    files = {}

    def save(name, im):
        im.save(os.path.join(out, name))
        files[name] = im.size

    G = glyphs()
    for n, sh in G.items():
        save(f"icon_{n}.png", render(glyph_svg(sh, "white"), 256))
        save(f"btn_{n}.png", compose_button(n, sh, "teal", "white"))
        save(f"btn_{n}_off.png", compose_button(n, sh, "off", "off"))
        if n in ON_SET:
            save(f"btn_{n}_on.png", compose_button(n, sh, "on", "teal"))
    for pal in ("teal", "on", "off"):
        sfx = "" if pal == "teal" else f"_{pal}"
        save(f"base_circle{sfx}.png", render(base_circle_svg(pal), 256))
        save(f"base_square{sfx}.png", render(base_square_svg(pal), 256))
    save("btn_wide.png", render(wide_svg("teal"), 384, 128))
    save("btn_wide_on.png", render(wide_svg("on"), 384, 128))
    save("btn_wide_off.png", render(wide_svg("off"), 384, 128))

    save("hud_panel.png", render(hud_panel_svg(), 512, 320))
    save("hud_panel_small.png", render(hud_panel_svg(256, 192, 34, 6), 256, 192))
    save("hud_header.png", render(hud_header_svg(), 512, 88))
    save("hud_inset.png", render(hud_inset_svg(), 512, 192))
    save("hud_chip.png", render(hud_chip_svg(False), 256, 96))
    save("hud_chip_active.png", render(hud_chip_svg(True), 256, 96))
    save("hud_dot.png", render(hud_dot_svg(), 64, 64))
    save("hud_divider.png", render(hud_divider_svg(), 256, 8))
    save("hud_tooltip.png", render(hud_tooltip_svg(), 192, 96))
    save("hud_progress_track.png", render(progress_track_svg(), 256, 40))
    save("hud_progress_fill.png", render(progress_fill_svg(), 256, 40))
    save("hud_toggle_off.png", render(toggle_svg(False), 192, 96))
    save("hud_toggle_on.png", render(toggle_svg(True), 192, 96))
    save("hud_checkbox_off.png", render(checkbox_svg(False), 96, 96))
    save("hud_checkbox_on.png", render(checkbox_svg(True), 96, 96))
    save("hud_slider_track.png", render(slider_track_svg(), 256, 24))
    save("hud_slider_knob.png", render(slider_knob_svg(), 96, 96))
    save("hud_scroll_track.png", render(scroll_track_svg(), 32, 160))
    save("hud_scroll_thumb.png", render(scroll_thumb_svg(), 32, 96))
    save("hud_rec_pill.png", render(rec_pill_svg(), 256, 96))

    # status badges: a coloured base with a white glyph
    for name, pal, gl in (("ok", "green", "check"), ("warn", "amber", "warning"), ("error", "red", "close"), ("info", "teal", "info")):
        b = render(base_circle_svg(pal), 256)
        shapes = G[gl]
        if gl in ("info", "warning"):   # the glyph itself is a white disc/triangle: keep it, outline in the base's dark
            pass
        g = render(glyph_svg(shapes, "white", 150), 150)
        b.alpha_composite(g, (128 - 75, 119 - 75))
        save(f"badge_{name}.png", b.resize((128, 128), Image.LANCZOS))
    return files


README = """GDFWR UI textures
=================
All PNGs are transparent RGBA. Rebuild with:  python3 gen_ui_textures.py

Sizes
  icon_*.png, btn_*.png, base_*.png   256 x 256   (artwork is 228 px wide; the rest is the hard drop shadow)
  badge_*.png                         128 x 128
  btn_wide*.png                       384 x 128
  hud_*.png                           see preview sheet

Nine-slice (CCScale9Sprite) - insets in source pixels, left/top/right/bottom
  hud_panel.png          56 / 56 / 56 / 64      (bottom is larger: it carries the drop shadow)
  hud_panel_small.png    44 / 44 / 44 / 52
  hud_header.png         40 / 40 / 40 / 12
  hud_inset.png          40 / 40 / 40 / 40
  hud_chip(_active).png  40 / 40 / 40 / 40
  hud_tooltip.png        36 / 36 / 36 / 40
  hud_progress_*.png     20 / 20 / 20 / 20      (stretch the fill to the progress width)
  hud_slider_track.png   12 / 12 / 12 / 12
  hud_scroll_*.png       stretch vertically
  btn_wide*.png          56 / 48 / 56 / 52
  hud_divider.png        stretch horizontally

Tinting
  hud_dot.png is a white dot: setColor() it with a counter's colour.
  icon_*.png are white: they can be tinted, but the dark outline stays dark.

States
  btn_X.png normal, btn_X_off.png disabled (eye_hidden is the crossed-out eye glyph), btn_X_on.png toggled on (record, play, pause, eye, settings, pitch, replay, analyze).
  For another state of any icon: base_circle / base_circle_on / base_circle_off with icon_X.png on top.
"""

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="dist")
    a = ap.parse_args()
    f = build(a.out)
    open(os.path.join(a.out, "README.txt"), "w").write(README)
    print(len(f), "files")
