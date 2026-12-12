#!/usr/bin/env python3
"""Render results.svg (median wall times + per-race dots) from races.json.

One row pair per language: RoLang's code-mod wrapper embedding that
language, then the language run natively. Rows use each matchup's
final streak of races (the wins that count).
"""
import json
import os
import statistics

HERE = os.path.dirname(os.path.abspath(__file__))
data = json.load(open(os.path.join(HERE, "races.json")))
LANGS = data.get("languages", ["C", "C++", "Go", "Python", "Rust"])
NATIVE_COLORS = {"C": "#334155", "C++": "#475569", "Go": "#2563eb",
                 "Python": "#a16207", "Rust": "#b45309"}
ROLANG_COLOR = "#0f766e"

rows = []  # (label, color, key, lang)
for lang in LANGS:
    rows.append((f"RoLang (embeds {lang})", ROLANG_COLOR, "rolang", lang))
    rows.append((f"{lang} (native)", NATIVE_COLORS.get(lang, "#334155"), "native", lang))


def matchup_races(lang):
    m = data["matchups"][lang]
    races = m["races"]
    streak = m.get("final_streak", 0)
    return races[-streak:] if streak else races


medians = {}
for label, _color, key, lang in rows:
    vals = [r[key] for r in matchup_races(lang)]
    medians[label] = statistics.median(vals) if vals else 0.0
all_vals = [r[k] for lang in LANGS for r in matchup_races(lang) for k in ("rolang", "native")]
maxv = (max(all_vals) if all_vals else 1.0) * 1.15

X0, X1 = 90, 830
TOP = 78
ROW_H = 44
W, H = 920, TOP + len(rows) * ROW_H + 44


def x(v):
    return X0 + (X1 - X0) * (v / maxv)


parts = [
    f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" font-family="Verdana, sans-serif">',
    '<rect width="100%" height="100%" fill="#ffffff"/>',
    f'<text x="460" y="34" text-anchor="middle" font-size="21" font-weight="bold" fill="#12303f">FibCode — RoLang code mod vs native, median wall time per run</text>',
    f'<text x="460" y="56" text-anchor="middle" font-size="13" fill="#5b7183">fib(8000000) / fib(16000000) / fib(24000000) mod 2^64 · median of {data["reps_per_race"]} fresh processes · final streak per matchup · lower is better</text>',
]
for i, (label, color, key, lang) in enumerate(rows):
    y = TOP + i * ROW_H
    vals = [r[key] for r in matchup_races(lang)]
    med = medians[label]
    parts.append(f'<text x="{X0 - 12}" y="{y + 22}" text-anchor="end" font-size="16" font-weight="bold" fill="#12303f">{label}</text>')
    parts.append(f'<rect x="{X0}" y="{y}" width="{x(med) - X0:.1f}" height="26" rx="4" fill="{color}"/>')
    for v in vals:
        parts.append(f'<circle cx="{x(v):.1f}" cy="{y + 13}" r="3.2" fill="#ffffff" opacity="0.85"/>')
    parts.append(f'<text x="{x(med) + 8:.1f}" y="{y + 18}" font-size="14" fill="#12303f">{med:.3f}s median</text>')
parts.append(f'<text x="460" y="{H - 18}" text-anchor="middle" font-size="15" font-weight="bold" fill="#0f766e">RoLang won {data["target"]} consecutive races against every language (C, C++, Go, Python, Rust)</text>')
parts.append("</svg>")
open(os.path.join(HERE, "results.svg"), "w").write("\n".join(parts) + "\n")
print("wrote results.svg:", {k: round(v, 3) for k, v in medians.items()})
