#!/usr/bin/env python3
"""Generate the diagrams used by the RoLang book (documentation/images).

Run from the repo root:  python3 documentation/tools/make_pictures.py
The SVGs are hand-laid-out boxes/arrows so they render identically
everywhere (GitHub, browsers, print) with no external assets.
"""
import math
import os

OUT = os.path.join(os.path.dirname(__file__), "..", "images")
os.makedirs(OUT, exist_ok=True)

INK = "#17323f"
TEAL = "#0e7c7b"
TEAL_LT = "#d9efee"
AMBER = "#e8a33d"
AMBER_LT = "#fdeed3"
SLATE_LT = "#e8eef2"
WHITE = "#ffffff"
GREY = "#5b7183"


def svg_begin(w, h, title):
    return [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" '
        f'viewBox="0 0 {w} {h}" role="img">',
        f"<title>{title}</title>",
        f'<rect width="{w}" height="{h}" fill="{WHITE}"/>',
        '<defs><marker id="arr" viewBox="0 0 10 10" refX="9" refY="5" '
        'markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
        f'<path d="M0,0 L10,5 L0,10 z" fill="{INK}"/></marker></defs>',
        f'<text x="{w//2}" y="34" text-anchor="middle" font-family="Verdana, sans-serif" '
        f'font-size="22" font-weight="bold" fill="{INK}">{title}</text>',
    ]


def box(parts, x, y, w, h, title, sub="", fill=SLATE_LT, stroke=TEAL, tsize=15):
    parts.append(
        f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="10" fill="{fill}" '
        f'stroke="{stroke}" stroke-width="2"/>')
    parts.append(
        f'<text x="{x + w/2}" y="{y + h/2 - (6 if sub else -5)}" text-anchor="middle" '
        f'font-family="Verdana, sans-serif" font-size="{tsize}" font-weight="bold" '
        f'fill="{INK}">{title}</text>')
    if sub:
        parts.append(
            f'<text x="{x + w/2}" y="{y + h/2 + 16}" text-anchor="middle" '
            f'font-family="Verdana, sans-serif" font-size="12" fill="{GREY}">{sub}</text>')


def arrow(parts, x1, y1, x2, y2):
    parts.append(
        f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{INK}" '
        f'stroke-width="2" marker-end="url(#arr)"/>')


def save(name, parts, w, h):
    path = os.path.join(OUT, name)
    with open(path, "w") as f:
        f.write("\n".join(parts) + "\n</svg>\n")
    print("wrote", path)


def language_map():
    w, h = 1060, 520
    p = svg_begin(w, h, "RoLang at a glance: core, imports, mods")
    box(p, 330, 60, 400, 74, "RoLang core", "build->  stack->main()  let  classes  enums  generics",
        fill=AMBER_LT, stroke=AMBER)
    cols = [
        ("Print, errors &amp; I/O", "quickprt · errors · io\nfilesys · linux", TEAL_LT),
        ("Data &amp; systems", "json · hashit · sql · wifi\nsocket · systemproc · blues", TEAL_LT),
        ("Apps &amp; intelligence", "CLI · GUI · ai\nthread/multiproc/asyncio · time", TEAL_LT),
    ]
    x = 30
    for title, sub, fill in cols:
        box(p, x, 190, 320, 96, title, "", fill=fill)
        yy = 190
        for line in sub.split("\n"):
            yy += 34
            p.append(
                f'<text x="{x + 160}" y="{yy + 12}" text-anchor="middle" '
                f'font-family="Verdana, sans-serif" font-size="14" fill="{INK}">{line}</text>')
        arrow(p, x + 160, 134, x + 160, 186)
        x += 350
    mods = [
        ("esp32", "pins · sensors"),
        ("arduino", "setup / loop"),
        ("raspberrypi", "GPIO · camera"),
        ("code", "Python · C · Go…"),
        ("flipper", "radio · NFC · RFID"),
        ("colorgirl", "ANSI colors"),
        ("web_dev", "live web pages"),
    ]
    x = 15
    for name, sub in mods:
        box(p, x, 330, 140, 76, f"mod::{name}", sub, fill=AMBER_LT, stroke=AMBER)
        arrow(p, x + 70, 286, x + 70, 326)
        x += 148
    box(p, 180, 440, 700, 56, "One program, two engines",
        "rolang run  (interpreter)      rolang compile  (native C binary)",
        fill=WHITE, stroke=INK)
    arrow(p, 530, 406, 530, 436)
    save("language-map.svg", p, w, h)


def pipeline():
    w, h = 1060, 330
    p = svg_begin(w, h, "From source to running program — one checker, two engines")
    steps = [
        ("source .ro", "lexer + parser"),
        ("static checker", "types · imports · errors"),
        ("interpreter", "rolang run"),
        ("C emitter", "rolang compile"),
        ("native binary", "cc -O3"),
    ]
    x = 25
    for i, (t, s) in enumerate(steps):
        fill = AMBER_LT if i == 1 else (TEAL_LT if i in (2, 3) else SLATE_LT)
        stroke = AMBER if i == 1 else TEAL
        box(p, x, 110, 180, 84, t, s, fill=fill, stroke=stroke)
        if i < len(steps) - 1:
            arrow(p, x + 180, 152, x + 205, 152)
        x += 205
    box(p, 255, 240, 550, 58, "parity gate",
        "same stdout · same stderr · same exit code — 242 suite tests + fuzz + ten-each tours",
        fill=WHITE, stroke=INK)
    arrow(p, 530, 194, 530, 236)
    p.append(
        f'<text x="530" y="322" text-anchor="middle" font-family="Verdana, sans-serif" '
        f'font-size="13" fill="{GREY}">The checker runs before both engines, so a program that checks cannot drift apart.</text>')
    save("pipeline.svg", p, w, h)


def concurrency():
    w, h = 1060, 470
    p = svg_begin(w, h, "Jobs: threads, processes and async tasks")
    box(p, 380, 55, 300, 70, "main", "start … as job;  wait / await / result of",
        fill=AMBER_LT, stroke=AMBER)
    box(p, 40, 180, 300, 84, "thread", "real pthread · shared memory", fill=TEAL_LT)
    box(p, 380, 180, 300, 84, "process", "fork() + pipe · own memory", fill=TEAL_LT)
    box(p, 720, 180, 300, 84, "async task", "cooperative cancel · await", fill=TEAL_LT)
    for cx in (190, 530, 870):
        arrow(p, 530, 125, cx, 176)
    box(p, 40, 320, 300, 80, "shared counter", "increase total by 1;", fill=WHITE, stroke=INK)
    box(p, 380, 320, 300, 80, "queue · lock · event", "put 7 into jobs;  take from jobs as x;", fill=WHITE, stroke=INK)
    box(p, 720, 320, 300, 80, "gather + parallel over", "run f in parallel process over xs as ys;", fill=WHITE, stroke=INK)
    for cx in (190, 530, 870):
        arrow(p, cx, 264, cx, 316)
    save("concurrency.svg", p, w, h)


def megaproject():
    w, h = 1060, 500
    p = svg_begin(w, h, "The megaproject: every import and mod in one program")
    box(p, 330, 55, 400, 70, "examples/megaproject/main.ro", "status command · sections in order",
        fill=AMBER_LT, stroke=AMBER)
    groups = [
        ("data path", "json + filesys + io\nhashit + linux scripts", 30),
        ("services", "sql :memory: · ai (sim)\nsocket loopback", 365),
        ("compute", "threads · processes · tasks\nshared counters + queues", 700),
    ]
    for title, sub, x in groups:
        box(p, x, 180, 300, 92, title, "", fill=TEAL_LT)
        yy = 180
        for line in sub.split("\n"):
            yy += 34
            p.append(
                f'<text x="{x + 150}" y="{yy + 12}" text-anchor="middle" '
                f'font-family="Verdana, sans-serif" font-size="14" fill="{INK}">{line}</text>')
        arrow(p, 530, 125, x + 150, 176)
    box(p, 30, 325, 300, 80, "devices", "esp32 · arduino · raspberrypi blocks", fill=WHITE, stroke=INK)
    box(p, 365, 325, 300, 80, "foreign code", "code mod: Python + C snippets", fill=WHITE, stroke=INK)
    box(p, 700, 325, 300, 80, "apps", "CLI status · GUI window · time", fill=WHITE, stroke=INK)
    for cx in (180, 515, 850):
        arrow(p, cx, 272, cx, 321)
    box(p, 230, 440, 600, 48, "deterministic check",
        "headless GUI + simulated AI  ⇒  byte-identical interp/native output", fill=SLATE_LT, stroke=INK)
    save("megaproject.svg", p, w, h)


def benchmark_chart():
    data = [
        ("C", 63.03), ("C++", 62.42), ("RoLang", 63.14), ("Rust", 65.78),
        ("Go", 75.25), ("C#", 112.06), ("Java", 157.70), ("JavaScript", 151.98),
        ("Python", 2462.80),
    ]
    w, h = 1060, 520
    p = svg_begin(w, h, "Speed test: median-of-medians (log scale, lower is faster)")
    x0, x1 = 210, 900
    lo, hi = math.log10(10), math.log10(10000)
    top = 80
    row_h = 44
    for i, (name, v) in enumerate(data):
        y = top + i * row_h
        frac = (math.log10(v) - lo) / (hi - lo)
        bw = max(4, frac * (x1 - x0))
        is_ro = name == "RoLang"
        fill = AMBER if is_ro else TEAL
        p.append(
            f'<text x="{x0 - 14}" y="{y + 22}" text-anchor="end" '
            f'font-family="Verdana, sans-serif" font-size="16" '
            f'font-weight="{"bold" if is_ro else "normal"}" fill="{INK}">{name}</text>')
        p.append(
            f'<rect x="{x0}" y="{y + 4}" width="{bw:.1f}" height="26" rx="6" '
            f'fill="{fill}" opacity="0.9"/>')
        p.append(
            f'<text x="{x0 + bw + 10:.1f}" y="{y + 22}" font-family="Verdana, sans-serif" '
            f'font-size="15" fill="{INK}">{v:.1f} ms</text>')
    for tick, lab in [(10, "10 ms"), (100, "100 ms"), (1000, "1 s"), (10000, "10 s")]:
        frac = (math.log10(tick) - lo) / (hi - lo)
        x = x0 + frac * (x1 - x0)
        p.append(
            f'<line x1="{x}" y1="{top - 8}" x2="{x}" y2="{top + len(data) * row_h - 10}" '
            f'stroke="{GREY}" stroke-width="1" stroke-dasharray="4 4"/>')
        p.append(
            f'<text x="{x}" y="{top + len(data) * row_h + 14}" text-anchor="middle" '
            f'font-family="Verdana, sans-serif" font-size="12" fill="{GREY}">{lab}</text>')
    p.append(
        f'<text x="530" y="{top + len(data) * row_h + 52}" text-anchor="middle" '
        f'font-family="Verdana, sans-serif" font-size="13" fill="{GREY}">'
        'Workload: fib(32) + sieve(5,000,000) + 600×600 Mandelbrot · 3 rounds × 11 processes · RoLang ranked #3, #3, #1</text>')
    save("benchmark.svg", p, w, h)


language_map()
pipeline()
concurrency()
megaproject()
benchmark_chart()
print("done")
