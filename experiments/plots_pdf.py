#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""PDF grafy pro LaTeX studii (info/studie.tex) — běží v prostředí s matplotlibem.

Použití:  /tmp/plotvenv/bin/python experiments/plots_pdf.py
(vytvoř si venv:  python3 -m venv /tmp/plotvenv && /tmp/plotvenv/bin/pip install matplotlib)
"""
import csv
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt   # noqa: E402

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from analyze import load_csv, load_console   # noqa: E402

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = os.path.join(ROOT, "info", "plots")
os.makedirs(OUT, exist_ok=True)

plt.rcParams.update({
    "font.size": 11, "axes.grid": True, "grid.alpha": 0.35,
    "figure.autolayout": True, "axes.spines.top": False, "axes.spines.right": False,
})


def save(fig, name):
    fig.savefig(os.path.join(OUT, name))
    plt.close(fig)
    print("zapsáno", os.path.join(OUT, name))


# ---------------------------------------------------------------- E1
reps = load_console(os.path.join(ROOT, "experiments/e1_transit/console.txt"))
fig, ax = plt.subplots(figsize=(8, 4.2))
ax.plot([r["day"] for r in reps], [r["train"] for r in reps], "-o", color="#1a6faf",
        lw=2, ms=4, label="zásoba kaskády")
ax.axhline(0.9 * max(r["train"] for r in reps), color="#666", ls="--", lw=1.2)
ax.annotate("90 % maximální zásoby (den 60)", xy=(60, 0.9 * max(r["train"] for r in reps)),
            xytext=(130, 0.62 * max(r["train"] for r in reps)), fontsize=9.5,
            arrowprops=dict(arrowstyle="->", color="#666"))
ax.set_xlabel("den simulace")
ax.set_ylabel("t REO")
ax.set_title("E1 — zásoba extrakční kaskády v čase")
ax.legend(loc="lower right")
save(fig, "e1_train.pdf")

# ---------------------------------------------------------------- E3 (dvě grafy)
rows = list(csv.DictReader(open(os.path.join(ROOT, "experiments/e3_purity_stages/summary.csv"))))
nor = sorted((r for r in rows if r["no_recycle"] == "1"), key=lambda r: int(r["stages"]))
fig, ax = plt.subplots(figsize=(8, 4.2))
ax.plot([int(r["stages"]) for r in nor], [100 * float(r["mean_onspec_purity"]) for r in nor],
        "-o", color="#1a6faf", lw=2, label="čistota produktu")
ax.axhline(99.0, color="#d62728", ls="--", lw=1.4, label="spec 99,0 %")
ax.axhline(99.5, color="#2ca02c", ls="--", lw=1.4, label="spec 99,5 % (cíl závodu)")
ax.set_xlabel("počet stupňů N")
ax.set_ylabel("čistota (Pr+Nd+Dy)/Σ REO [%]")
ax.set_title("E3 — čistota, kterou dá samotná kaskáda (recyklace vypnutá)")
ax.set_ylim(97.8, 100)
ax.legend(loc="lower left")
save(fig, "e3_purity.pdf")

tar = sorted((r for r in rows if r["no_recycle"] == "0" and r["run"].startswith("target")),
             key=lambda r: float(r["target"]))
fig, ax = plt.subplots(figsize=(8, 4.2))
ax.plot([float(r["target"]) for r in tar], [float(r["onspec_tons_per_day"]) for r in tar],
        "-o", color="#1a6faf", lw=2, label="vyhovující produkce")
ax.plot([float(r["target"]) for r in tar], [float(r["offspec_tons"]) / 200 for r in tar],
        "-s", color="#d62728", lw=2, label="recyklované nevyhovující")
ax.set_xlabel("cílová čistota (Pr+Nd+Dy)/Σ REO")
ax.set_ylabel("t/d")
ax.set_title("E3 — vliv požadované čistoty na produkci (N = 32)")
ax.legend()
save(fig, "e3_target.pdf")

# ---------------------------------------------------------------- E4
_, D4 = load_csv(os.path.join(ROOT, "experiments/e4_five_year/data.csv"))
fig, ax = plt.subplots(figsize=(8, 4.2))
ax.plot([d["day"] for d in D4], [d["raffinate"] for d in D4], lw=2, color="#1a6faf",
        label="raffinát celkem")
ax.plot([d["day"] for d in D4], [d["raff_e"][0] for d in D4], lw=1.5, color="#d62728",
        label="La")
ax.plot([d["day"] for d in D4], [d["raff_e"][1] for d in D4], lw=1.5, color="#2ca02c",
        label="Ce")
ax.plot([d["day"] for d in D4], [d["raff_e"][3] for d in D4], lw=1.5, color="#9467bd",
        label="Nd")
ax.set_xlabel("den simulace")
ax.set_ylabel("t REO")
ax.set_title("E4 — růst skladu prvků, o které není zájem (5 let)")
ax.legend()
save(fig, "e4_raffinate.pdf")

# ---------------------------------------------------------------- E5
B5, _ = load_csv(os.path.join(ROOT, "experiments/e5_rampup/data.csv"))
cum, tot = [], 0.0
for b in sorted(B5, key=lambda b: b["day"]):
    if not b["offspec"]:
        tot += b["tons"]
        cum.append((b["day"], tot))
fig, ax = plt.subplots(figsize=(8, 4.2))
ax.plot([d for d, _ in cum], [t for _, t in cum], lw=2.2, color="#1a6faf",
        label="kumulativní vyhovující produkce")
ax.axvline(60, color="#666", ls="--", lw=1.2)
ax.annotate("první vyhovující dávka (den 60)", xy=(60, 5), xytext=(110, 60), fontsize=9.5,
            arrowprops=dict(arrowstyle="->", color="#666"))
ax.set_xlabel("den simulace")
ax.set_ylabel("t REO")
ax.set_title("E5 — náběh závodu z nuly: kumulativní vyhovující produkce")
ax.legend(loc="lower right")
save(fig, "e5_rampup.pdf")

# ---------------------------------------------------------------- E6
rows6 = list(csv.DictReader(open(os.path.join(ROOT, "experiments/e6_raff_recycle/summary.csv"))))
r6 = [r for r in rows6 if not r["run"].startswith("five_year")
      and not r["run"].endswith("_lo")]  # varianta s nízkým prahem jen v tabulce
fig, ax = plt.subplots(figsize=(8, 4.2))
rates = [float(r["raff_rate"]) for r in r6]
ax.bar([str(int(x)) for x in rates], [float(r["onspec_tons"]) for r in r6],
       width=0.55, color="#1a6faf", label="vyhovující produkce [t / 2 roky]")
ax.set_xlabel("rychlost refluxu [t louhu / den]")
ax.set_ylabel("t REO / 2 roky")
ax2 = ax.twinx()
ax2.plot([str(int(x)) for x in rates], [float(r["pile_dym_pct"]) for r in r6],
         "-s", color="#d62728", lw=2, ms=6, label="didymium v hromadě [% REO]")
ax2.set_ylabel("didymium v hromadě [% REO]")
ax2.set_ylim(0, 20)
for r, x in zip(r6, [str(int(x)) for x in rates]):
    ax.annotate(f"{float(r['onspec_tons']):.0f} t", xy=(x, float(r["onspec_tons"])),
                xytext=(0, 4), textcoords="offset points", ha="center", fontsize=9)
ax.set_title("E6 — recyklace rafinátu: produkce klesá, hromada se nevyčistí")
h1, l1 = ax.get_legend_handles_labels()
h2, l2 = ax2.get_legend_handles_labels()
ax.legend(h1 + h2, l1 + l2, loc="upper right")
save(fig, "e6_raffinate.pdf")

# ---------------------------------------------------------------- diagram řetězce
fig, ax = plt.subplots(figsize=(10.5, 5.4))
ax.axis("off")



def box(x, y, w, h, text, fc="#eaf2fb", ec="#1a6faf", fs=9.3):
    ax.add_patch(plt.Rectangle((x, y), w, h, fc=fc, ec=ec, lw=1.4, zorder=3))
    ax.text(x + w / 2, y + h / 2, text, ha="center", va="center", fontsize=fs, zorder=4)


def arrow(x1, y1, x2, y2, style="-|>", color="#333", ls="-"):
    ax.annotate("", xy=(x2, y2), xytext=(x1, y1),
                arrowprops=dict(arrowstyle=style, color=color, lw=1.4, ls=ls,
                                shrinkA=0, shrinkB=0), zorder=2)


W, H = 1.62, 0.52
y1, y2, y3 = 4.05, 2.55, 0.95
r1 = [("Důl\n(Exp dobývání)", 0.3), ("Kamion\n100 t", 2.3), ("Drtič\nU(67–100) t/h", 4.3),
      ("Flotace\nTriag 72–88 %", 6.3), ("Rozklad\nH₂SO₄, kampaně", 8.3), ("PLS", 10.3)]
for t, x in r1:
    box(x, y1, W, H, t)
for i in range(len(r1) - 1):
    arrow(r1[i][1] + W, y1 + H / 2, r1[i + 1][1], y1 + H / 2)
ax.text(0.3, y1 + H + 0.12, "zóna 1 — od rudy ke koncentrátu", fontsize=8.6, color="#555")
ax.text(8.3, y1 + H + 0.12, "zóna 2 — rozklad", fontsize=8.6, color="#555")

box(4.4, y2, 4.4, H * 1.5, "Extrakční kaskáda — 32 mísicích a usazovacích stupňů\n"
    "(scrub 1–12 · vstup PLS na stupni 13 · extrakce 13–32)", fc="#fdf3e3", ec="#c8860d")
# PLS → prostředek kaskády: loket — dolů, vlevo, šipka do horní hrany
ax.plot([11.11, 11.11], [y1, 3.45], color="#333", lw=1.4, zorder=2)
ax.plot([11.11, 6.6], [3.45, 3.45], color="#333", lw=1.4, zorder=2)
arrow(6.6, 3.45, 6.6, y2 + H * 1.5)
box(9.6, y2 - 0.32, 1.7, H, "Strip\n(kontrola čistoty)", fc="#fdf3e3", ec="#c8860d")
arrow(8.8, y2 + H * 0.75, 9.6, y2 + H * 0.18)          # kaskáda → strip
arrow(9.6, y2 - 0.1, 8.8, y2 + 0.35, ls="--", color="#c8860d")  # off-spec recyklace
ax.text(8.95, y2 - 0.28, "off-spec\nrecyklace", fontsize=7.6, ha="center", color="#8a5a00")
box(0.3, y2 - 0.32, 1.7, H, "Raffinát\n(La/Ce)", fc="#fdeaea", ec="#b03030")
arrow(4.4, y2 + 0.15, 2.0, y2 - 0.06)                  # kaskáda → raffinát
ax.text(2.15, y2 - 0.42, "sklad nechtěných prvků", fontsize=8.2, color="#8a2828")
# Dodávky HCl: box vpravo nahoře, trasa nad řadou do rozkladu
box(12.2, y1, 2.0, H, "Dodávky H₂SO₄\n(železnice, výpadky)", fc="#eef7ee", ec="#2c7a2c")
ax.plot([13.2, 13.2], [y1 + H, 4.95], color="#2c7a2c", lw=1.4, ls="--", zorder=2)
ax.plot([13.2, 9.1], [4.95, 4.95], color="#2c7a2c", lw=1.4, ls="--", zorder=2)
arrow(9.1, 4.95, 9.1, y1 + H, color="#2c7a2c", ls="--")

r3 = [("Srážení\nšťavelanem", 2.2), ("Kalcinace\n(oxid)", 4.05), ("Redukční\npece 3×", 5.9),
      ("Slitina\n+ import Dy", 7.75), ("Mletí, lis", 9.4), ("Spékání", 11.0),
      ("Obrábění", 12.4), ("Magnety\nNdFeB", 13.8)]
for t, x in r3:
    box(x, y3, W, H, t, fc="#eaf2fb")
for i in range(len(r3) - 1):
    arrow(r3[i][1] + W, y3 + H / 2, r3[i + 1][1], y3 + H / 2)
arrow(10.45, y2 - 0.32, 2.2 + W / 2, y3 + H)            # strip → srážení
ax.annotate("", xy=(7.75, y3), xytext=(12.4 + W / 2, y3 - 0.42),
            arrowprops=dict(arrowstyle="-|>", color="#2c7a2c", lw=1.3, ls="--",
                            connectionstyle="arc3,rad=-0.25"))
ax.text(10.0, y3 - 0.75, "šrot zpět do louhu", fontsize=7.8, color="#2c7a2c", ha="center")
ax.text(2.2, y3 + H + 0.1, "zóna 4 — oxidy a kov", fontsize=8.6, color="#555")
ax.text(9.4, y3 + H + 0.1, "zóna 5 — výroba magnetů", fontsize=8.6, color="#555")
ax.set_xlim(0, 15.6)
ax.set_ylim(-0.6, 5.2)
save(fig, "diagram_chain.pdf")
