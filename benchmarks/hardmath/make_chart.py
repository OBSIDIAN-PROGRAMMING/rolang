#!/usr/bin/env python3
"""Render results.svg (median wall times + per-race dots) from the
hardest completed round's races_r{N}.json."""
import json
import os
import statistics

HERE = os.path.dirname(os.path.abspath(__file__))
path = None
for rnd in (3, 2, 1):
    cand = os.path.join(HERE, f"races_r{rnd}.json")
    if os.path.exists(cand):
        path = cand
        break
data = json.load(open(path))
races = data["races"]
langs = data.get("languages", ["RoLang", "Go", "C", "C++", "Python", "Rust"])
colors = {"RoLang": "#0f766e", "Rust": "#b45309", "Python": "#a16207",
          "Go": "#2563eb", "C++": "#475569", "C": "#334155"}
medians = {lang: statistics.median([r[lang] for r in races]) for lang in langs}
langs = sorted(langs, key=lambda lang: medians[lang])
maxv = max(max(r[lang] for lang in langs) for r in races) * 1.15

X0, X1 = 90, 830
TOP = 78
ROW_H = 64
W, H = 920, TOP + len(langs) * ROW_H + 44


def x(v):
    return X0 + (X1 - X0) * (v / maxv)


parts = [
    f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" font-family="Verdana, sans-serif">',
    '<rect width="100%" height="100%" fill="#ffffff"/>',
    f'<text x="460" y="34" text-anchor="middle" font-size="21" font-weight="bold" fill="#12303f">HardMath race (round {data["round"]}) — median wall time per run</text>',
    f'<text x="460" y="56" text-anchor="middle" font-size="13" fill="#5b7183">fib + mandelbrot + integer n-body · median of {data["reps_per_race"]} fresh processes × {len(races)} races · lower is better</text>',
]
for i, lang in enumerate(langs):
    y = TOP + i * ROW_H
    med = medians[lang]
    parts.append(f'<text x="{X0 - 12}" y="{y + 22}" text-anchor="end" font-size="16" font-weight="bold" fill="#12303f">{lang}</text>')
    parts.append(f'<rect x="{X0}" y="{y}" width="{x(med) - X0:.1f}" height="26" rx="4" fill="{colors[lang]}"/>')
    for r in races:
        parts.append(f'<circle cx="{x(r[lang]):.1f}" cy="{y + 13}" r="3.2" fill="#ffffff" opacity="0.85"/>')
    parts.append(f'<text x="{x(med) + 8:.1f}" y="{y + 18}" font-size="14" fill="#12303f">{med:.2f}s median</text>')
    parts.append(f'<text x="{X0}" y="{y + 44}" font-size="11" fill="#5b7183">dots: each race median (min {min(r[lang] for r in races):.2f}s · max {max(r[lang] for r in races):.2f}s)</text>')
parts.append(f'<text x="460" y="{H - 18}" text-anchor="middle" font-size="15" font-weight="bold" fill="#0f766e">RoLang won {data["final_streak"]} consecutive races against Go, C, C++, Python and Rust</text>')
parts.append("</svg>")
open(os.path.join(HERE, "results.svg"), "w").write("\n".join(parts) + "\n")
print("wrote results.svg from", os.path.basename(path), ":", {k: round(v, 3) for k, v in medians.items()})
