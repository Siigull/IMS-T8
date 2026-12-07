#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Vykreslí SVG grafy z experimentálních dat (čistý Python, žádné závislosti).

Výstup: info/plots/*.svg — vkládají se do info/doc.md (návrh simulační studie).
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from analyze import load_csv, load_console   # noqa: E402

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = os.path.join(ROOT, "info", "plots")
os.makedirs(OUT, exist_ok=True)

PALETTE = ["#1a6faf", "#d62728", "#2ca02c", "#9467bd", "#ff7f0e"]


def nice_ticks(lo, hi, n=6):
    """Standardní 'nice' hodnoty na ose: 1, 2, 2.5, 5 × 10^k."""
    span = hi - lo
    if span <= 0:
        return [lo]
    raw = span / n
    mag = 10 ** math.floor(math.log10(raw))
    for m in (1, 2, 2.5, 5, 10):
        step = mag * m
        if span / step <= n * 1.5:
            break
    t = math.ceil(lo / step - 1e-9) * step
    out = []
    while t <= hi + step / 2:
        out.append(round(t, 10))
        t += step
    return out


def line_svg(fname, title, series, xlabel, ylabel, hlines=None, fmt="{:.4g}"):
    """series = [(jméno, [(x, y)...]), ...]; hlines = [(y, popisek), ...]"""
    W, H = 860, 470
    L, R, T, B = 78, 18, 52, 58
    hlines = hlines or []
    xs = [p[0] for _, pts in series for p in pts]
    ys = [p[1] for _, pts in series for p in pts] + [h[0] for h in hlines]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    if y0 == y1:
        y0, y1 = y0 - 1, y1 + 1
    pad = (y1 - y0) * 0.06
    y0, y1 = y0 - pad, y1 + pad

    def px(x):
        return L + (x - x0) / (x1 - x0) * (W - L - R)

    def py(y):
        return H - B - (y - y0) / (y1 - y0) * (H - T - B)

    svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" '
           f'viewBox="0 0 {W} {H}" font-family="DejaVu Sans, sans-serif">',
           f'<rect width="{W}" height="{H}" fill="white"/>',
           f'<text x="{W/2}" y="28" font-size="19" text-anchor="middle" '
           f'font-weight="bold">{title}</text>']
    for ty in nice_ticks(y0, y1):
        svg.append(f'<line x1="{L}" y1="{py(ty):.1f}" x2="{W-R}" y2="{py(ty):.1f}" '
                   f'stroke="#dddddd"/>')
        svg.append(f'<text x="{L-8}" y="{py(ty)+4:.1f}" font-size="13" text-anchor="end">'
                   f'{fmt.format(ty)}</text>')
    for tx in nice_ticks(x0, x1):
        svg.append(f'<line x1="{px(tx):.1f}" y1="{T}" x2="{px(tx):.1f}" y2="{H-B}" '
                   f'stroke="#eeeeee"/>')
        svg.append(f'<text x="{px(tx):.1f}" y="{H-B+22}" font-size="13" text-anchor="middle">'
                   f'{fmt.format(tx)}</text>')
    svg.append(f'<line x1="{L}" y1="{T}" x2="{L}" y2="{H-B}" stroke="black"/>')
    svg.append(f'<line x1="{L}" y1="{H-B}" x2="{W-R}" y2="{H-B}" stroke="black"/>')
    svg.append(f'<text x="{(L+W-R)/2}" y="{H-12}" font-size="15" text-anchor="middle">{xlabel}</text>')
    svg.append(f'<text x="22" y="{(T+H-B)/2}" font-size="15" text-anchor="middle" '
               f'transform="rotate(-90 22 {(T+H-B)/2})">{ylabel}</text>')
    for y, label in hlines:
        svg.append(f'<line x1="{L}" y1="{py(y):.1f}" x2="{W-R}" y2="{py(y):.1f}" '
                   f'stroke="#666666" stroke-dasharray="6 4" stroke-width="1.3"/>')
        svg.append(f'<text x="{W-R-6}" y="{py(y)-5:.1f}" font-size="12.5" text-anchor="end" '
                   f'fill="#666666">{label}</text>')
    for i, (name, pts) in enumerate(series):
        c = PALETTE[i % len(PALETTE)]
        pl = " ".join(f"{px(x):.1f},{py(y):.1f}" for x, y in pts)
        svg.append(f'<polyline points="{pl}" fill="none" stroke="{c}" stroke-width="2.2"/>')
        if len(pts) <= 40:  # tečky jen u řídkých řad (sweepy), ne u denních dat
            for x, y in pts:
                svg.append(f'<circle cx="{px(x):.1f}" cy="{py(y):.1f}" r="3.4" fill="{c}"/>')
    for i, (name, _) in enumerate(series):
        c = PALETTE[i % len(PALETTE)]
        lx, ly = L + 14, T + 18 + i * 24
        svg.append(f'<line x1="{lx}" y1="{ly}" x2="{lx+34}" y2="{ly}" stroke="{c}" stroke-width="3"/>')
        svg.append(f'<text x="{lx+42}" y="{ly+4}" font-size="14">{name}</text>')
    svg.append("</svg>")
    with open(os.path.join(OUT, fname), "w") as f:
        f.write("\n".join(svg))
    print("zapsáno", os.path.join(OUT, fname))


# ---------------------------------------------------------------- E1: vlak

reps = load_console(os.path.join(ROOT, "experiments/e1_transit/console.txt"))
line_svg("e1_train.svg", "E1 — zásoba extrakční kaskády v čase",
         [("zásoba kaskády [t REO]", [(r["day"], r["train"]) for r in reps])],
         "den", "t REO")

# ---------------------------------------------------------------- E3: dvě grafy

import csv as _csv
rows = list(_csv.DictReader(open(os.path.join(ROOT, "experiments/e3_purity_stages/summary.csv"))))
nor = sorted((r for r in rows if r["no_recycle"] == "1"), key=lambda r: int(r["stages"]))
line_svg("e3_purity.svg", "E3 — čistota, kterou dá samotná kaskáda (recyklace vypnutá)",
         [("čistota produktu", [(int(r["stages"]), 100 * float(r["mean_onspec_purity"])) for r in nor])],
         "počet stupňů N", "čistota (Pr+Nd+Dy)/Σ REO [%]",
         hlines=[(99.0, "spec 99,0 %"), (99.5, "spec 99,5 % (cíl závodu)")], fmt="{:.2f}")

tar = sorted((r for r in rows if r["no_recycle"] == "0" and r["run"].startswith("target")),
             key=lambda r: float(r["target"]))
line_svg("e3_target.svg", "E3 — vliv požadované čistoty na produkci (N = 32)",
         [("vyhovující produkce [t/d]", [(float(r["target"]), float(r["onspec_tons_per_day"])) for r in tar]),
          ("recyklované nevyhovující [t/d]", [(float(r["target"]),
           float(r["offspec_tons"]) / 200) for r in tar])],
         "cílová čistota (Pr+Nd+Dy)/Σ REO", "t/d", fmt="{:.4g}")

# ---------------------------------------------------------------- E4: raffinát

B4, D4 = load_csv(os.path.join(ROOT, "experiments/e4_five_year/data.csv"))
line_svg("e4_raffinate.svg", "E4 — růst skladu prvků, o které není zájem (5 let)",
         [("raffinát celkem", [(d["day"], d["raffinate"]) for d in D4]),
          ("La", [(d["day"], d["raff_e"][0]) for d in D4]),
          ("Ce", [(d["day"], d["raff_e"][1]) for d in D4]),
          ("Nd", [(d["day"], d["raff_e"][3]) for d in D4])],
         "den", "t REO")

# ---------------------------------------------------------------- E5: náběh

B5, D5 = load_csv(os.path.join(ROOT, "experiments/e5_rampup/data.csv"))
cum, tot = [], 0.0
for b in sorted(B5, key=lambda b: b["day"]):
    if not b["offspec"]:
        tot += b["tons"]
        cum.append((b["day"], tot))
line_svg("e5_rampup.svg", "E5 — náběh závodu z nuly: kumulativní vyhovující produkce",
         [("kumulativní produkt [t REO]", cum)],
         "den", "t REO")

# ---------------------------------------------------------------- E6: reflux rafinátu

rows6 = [dict(zip(
    ["run", "raff_rate", "thresh", "onspec_tons", "returned_tons",
     "pile_dym_pct", "pile_dym_tons", "pile_tons"],
    line.strip().split(",")))
    for line in open(os.path.join(ROOT, "experiments/e6_raff_recycle/summary.csv"))
    if line[:4] not in ("run,", "five")]
r6 = sorted((r for r in rows6 if not r["run"].startswith("five")),
            key=lambda r: float(r["raff_rate"]))
xs6 = [float(r["raff_rate"]) for r in r6]
line_svg("e6_onspec.svg", "E6 — recyklace rafinátu: produkce (2 roky)",
         [("vyhovující produkce [t REO]", [(x, float(r["onspec_tons"]))
                                           for x, r in zip(xs6, r6)])],
         "rychlost refluxu [t/den]", "t REO")
line_svg("e6_pile.svg", "E6 — didymium v hromadě rafinátu (2 roky)",
         [("didymium v hromadě [% REO]", [(x, float(r["pile_dym_pct"]))
                                         for x, r in zip(xs6, r6)])],
         "rychlost refluxu [t/den]", "% REO", fmt="{:.3g}")
