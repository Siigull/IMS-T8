#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Analýza experimentálních dat IMS-T8.

Použití:
    analyze.py e1 <e1_transit_adresář>      — doba průchodu kaskádou
    analyze.py e3 <e3_purity_stages_adresář>— souhrn sweep čistota vs. stupně
    analyze.py e4 <e4_five_year_adresář>    — pětiletní běh, složení rafinátu
    analyze.py e5 <e5_rampup_adresář>        — náběh závodu z nuly
    analyze.py e6 <e6_raff_recycle_adresář> — recyklace rafinátu (reflux)

Data čte z data.csv (D = denní snímky, B = strip dávky) a console.txt
(30denní reporty). Žádné externí závislosti, jen stdlib.
"""
import os
import re
import sys

# ---------------------------------------------------------------- načtení

SX_LINE = re.compile(
    r"sx\s+train ([\d.]+) t REO \| product ([\d.]+) t @ ([\d.]+) %"
    r" \| raffinate ([\d.]+) t \| offspec recycled ([\d.]+) t")
DAY_LINE = re.compile(r"^day ([\d.]+)$")


def load_csv(path):
    """Vrací (batches, days).

    B záznam:  day, tons, purity, offspec
    D záznam:  day, pls_tons, pls_dym (didymiová frakce PLS),
               product, raffinate (hladiny/kumulativy)
    """
    B, D = [], []
    with open(path) as f:
        for line in f:
            p = line.strip().split(",")
            if len(p) < 2 or p[0] not in ("B", "D"):
                continue
            try:
                if p[0] == "B":
                    B.append({"day": float(p[1]), "tons": float(p[2]),
                              "purity": float(p[3]), "offspec": int(p[9])})
                else:
                    tons = float(p[2])
                    dym = (float(p[5]) + float(p[6]) + float(p[7])) / tons if tons > 1e-9 else None
                    D.append({"day": float(p[1]), "pls_tons": tons, "pls_dym": dym,
                              "product": float(p[8]), "raffinate": float(p[14]),
                              "raff_e": (float(p[15]), float(p[16]), float(p[17]),
                                         float(p[18]), float(p[19]))})
            except (IndexError, ValueError):
                pass
    return B, D


def load_console(path):
    """Vrací seznam reportů z console.txt: {day, train, product, purity, raffinate, offspec}."""
    out, cur_day = [], None
    with open(path) as f:
        for line in f:
            m = DAY_LINE.match(line.strip())
            if m:
                cur_day = float(m.group(1))
                continue
            m = SX_LINE.search(line)
            if m and cur_day is not None:
                out.append({"day": cur_day, "train": float(m.group(1)),
                            "product": float(m.group(2)), "purity": float(m.group(3)),
                            "raffinate": float(m.group(4)), "offspec": float(m.group(5))})
    return out


def pearson(xs, ys):
    n = len(xs)
    if n < 3:
        return None
    mx, my = sum(xs) / n, sum(ys) / n
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    sxx = sum((x - mx) ** 2 for x in xs)
    syy = sum((y - my) ** 2 for y in ys)
    if sxx <= 0 or syy <= 0:
        return None
    return sxy / (sxx * syy) ** 0.5

# ---------------------------------------------------------------- E1

def cmd_e1(d):
    B, D = load_csv(os.path.join(d, "data.csv"))
    reps = load_console(os.path.join(d, "console.txt"))
    print("E1 — doba průchodu materiálu kaskádou")
    print("=" * 60)

    # (a) křížová korelace: denní didymiová frakce PLS (vstup) vs. čistota
    #     produktu (výstup); zpoždění s maximální korelací = doba průchodu
    #     (+ vyhlazení kaskádou)
    pls = {r["day"]: r["pls_dym"] for r in D if r["pls_dym"] is not None}
    by_day = {}
    for b in B:
        a = by_day.setdefault(int(b["day"]), [0.0, 0.0])
        a[0] += b["tons"] * b["purity"]
        a[1] += b["tons"]
    prod = {k: v[0] / v[1] for k, v in by_day.items() if v[1] > 0}

    t0 = 60  # až za náběhem, v ustáleném stavu
    best = (None, -2.0)
    pairs_stat = 0
    for lag in range(0, 61):
        xs, ys = [], []
        for t, f in pls.items():
            if t < t0:
                continue
            y = prod.get(int(t) + lag)
            if y is not None:
                xs.append(f)
                ys.append(y)
        r = pearson(xs, ys)
        if r is not None and r > best[1]:
            best = (lag, r)
            pairs_stat = len(xs)
    if best[0] is not None:
        note = ""
        if best[1] < 0.3:
            note = "  (slabá korelace — recyklační smyčka přiškrtává čistotu " \
                  "produktu na spec, vstupní variabilita se do výstupu " \
                  "téměř nepřenáší; používat odhad (b)/(c))"
        print(f"(a) křížová korelace PLS→produkt: zpoždění {best[0]} dní "
              f"(r = {best[1]:.3f}, {pairs_stat} párů dní){note}")
    else:
        print("(a) korelaci nelze spočítat — málo překrývajících se dat")

    # (b) Littleův zákon: doba průchodu = zásoba vlaku / průtok vlakem
    #     (průtok ≈ denní nárůst raffinátu + denní produkce on-spec)
    steady = reps[len(reps) // 2:]
    lo_d, hi_d = steady[0]["day"], steady[-1]["day"]
    onspec_tons = sum(b["tons"] for b in B
                      if not b["offspec"] and lo_d <= b["day"] <= hi_d)
    if steady:
        span = steady[-1]["day"] - steady[0]["day"]
        raff_rate = (steady[-1]["raffinate"] - steady[0]["raffinate"]) / span
        prod_rate = onspec_tons / span
        mean_train = sum(r["train"] for r in steady) / len(steady)
        print(f"(b) Littleův zákon: vlak {mean_train:.1f} t REO ÷ průtok "
              f"{raff_rate + prod_rate:.2f} t/d (raffinát {raff_rate:.2f} + "
              f"produkt {prod_rate:.2f}) = {mean_train / (raff_rate + prod_rate):.1f} dní")

    # (c) studené naplnění vlaku (den, kdy vlak dosáhne 90 % ustálené zásoby)
    if reps:
        top = max(r["train"] for r in reps)
        fill = next((r["day"] for r in reps if r["train"] >= 0.9 * top), None)
        print(f"(c) naplnění vlaku na 90 % ({0.9 * top:.0f} t): den {fill}")

    print("\nreporty (den, vlak t, produkt t, čistota %, raffinát t):")
    for r in reps:
        print(f"  {r['day']:6.0f}  {r['train']:7.1f}  {r['product']:6.1f}"
              f"  {r['purity']:5.1f}  {r['raffinate']:8.1f}")

# ---------------------------------------------------------------- E3

def cmd_e3(d):
    print("E3 — čistota produktu vs. počet stupňů")
    print("=" * 60)
    rows = []
    for name in sorted(os.listdir(d)):
        sub = os.path.join(d, name)
        if not os.path.isdir(sub) or not os.path.exists(os.path.join(sub, "data.csv")):
            continue
        cmd = ""
        with open(os.path.join(sub, "manifest.txt")) as f:
            cmd = f.read()
        m_n = re.search(r"--stages (\d+)", cmd)
        m_p = re.search(r"--purity ([\d.]+)", cmd)
        norecyc = "--no-recycle" in cmd
        B, D = load_csv(os.path.join(sub, "data.csv"))
        end_day = max((b["day"] for b in B), default=0) or 1
        onspec = [b for b in B if not b["offspec"]]
        offspec = [b for b in B if b["offspec"]]
        on_t = sum(b["tons"] for b in onspec)
        on_p = (sum(b["tons"] * b["purity"] for b in onspec) / on_t) if on_t > 0 else float("nan")
        rows.append({
            "run": name, "N": m_n.group(1) if m_n else "32",
            "target": m_p.group(1) if m_p else "0.995",
            "norecyc": norecyc,
            "onspec_t": on_t, "rate": on_t / end_day,
            "purity": on_p, "offspec_t": sum(b["tons"] for b in offspec),
            "batches": len(B),
        })

    def table(sel, title):
        print(f"\n{title}")
        print(f"  {'běh':<14} {'N':>3} {'cíl':>6} {'onspec t':>9} {'t/d':>6} "
              f"{'čistota':>8} {'offspec t':>9} {'dávek':>6}")
        for r in sorted((r for r in rows if sel(r)), key=lambda r: float(r["N"])):
            print(f"  {r['run']:<14} {r['N']:>3} {r['target']:>6} {r['onspec_t']:>9.1f} "
                  f"{r['rate']:>6.2f} {100 * r['purity']:>7.2f}% {r['offspec_t']:>9.1f} {r['batches']:>6}")

    table(lambda r: not r["norecyc"] and r["run"].startswith("stages"),
          "(a) počet stupňů N, cíl 0.995, recyklace ZAP:")
    table(lambda r: not r["norecyc"] and r["run"].startswith("target"),
          "(b) cílová čistota při N=32, recyklace ZAP:")
    table(lambda r: r["norecyc"] and r["run"].startswith("norecyc"),
          "(c) křivka purity(N) — recyklace VYP (čistota, kterou dá samotná kaskáda):")
    table(lambda r: r["run"].startswith("feedstage"),
          "(d) kontrolní: posun vstupního stupně F (N=32, recyklace VYP):")
    table(lambda r: r["run"].startswith("seed"),
          "(e) robustnost: opakování (a) se seedy 1-3, cíl 0.995, recyklace ZAP:")

    curve = sorted((int(r["N"]), r["purity"]) for r in rows
                   if r["norecyc"] and r["run"].startswith("norecyc"))
    if curve:
        print("\n  minimální N pro dosažení čistoty (z křivky (c)):")
        for tgt in (0.99, 0.995):
            ok = next((n for n, p in curve if p >= tgt), None)
            print(f"    ≥ {100 * tgt:.1f} %: "
                  f"{('%d stupňů' % ok) if ok else 'nedosahuje ani při max N'}")

    # strojově čitelný souhrn
    with open(os.path.join(d, "summary.csv"), "w") as f:
        f.write("run,stages,target,no_recycle,onspec_tons,onspec_tons_per_day,"
                "mean_onspec_purity,offspec_tons,batches\n")
        for r in rows:
            f.write(f"{r['run']},{r['N']},{r['target']},{int(r['norecyc'])},"
                    f"{r['onspec_t']:.2f},{r['rate']:.4f},{r['purity']:.5f},"
                    f"{r['offspec_t']:.2f},{r['batches']}\n")
    print(f"\nsouhrn uložen: {os.path.join(d, 'summary.csv')}")

# ---------------------------------------------------------------- E4

def cmd_e4(d):
    B, D = load_csv(os.path.join(d, "data.csv"))
    print("E4 — pětiletní běh: růst skladu prvků, o které není zájem")
    print("=" * 60)
    print("raffinát = nechtěné prvky (především La/Ce), produkt = didymium (Pr+Nd+Dy)")
    print("\n rok  raffinát t    La t     Ce t    Pr t    Nd t    Dy t"
    "   nechtěno/t produktu za rok")
    prev = 0.0
    for year in range(1, 6):
        snap = next((r for r in reversed(D) if r["day"] <= year * 365), None)
        if snap is None:
            continue
        y0, y1 = (year - 1) * 365, year * 365
        onspec = sum(b["tons"] for b in B
                     if not b["offspec"] and y0 < b["day"] <= y1)
        delta = snap["raffinate"] - prev
        prev = snap["raffinate"]
        la, ce, pr, nd, dy = snap["raff_e"]
        ratio = delta / onspec if onspec > 0 else float("nan")
        print(f" {year}.  {snap['raffinate']:9.1f} {la:8.1f} {ce:8.1f} {pr:8.1f}"
              f" {nd:8.1f} {dy:8.1f}   {ratio:6.1f}")
    print("\npodrobné denní složení: data.csv, D záznamy (sloupce 15–20)")


def cmd_e5(d):
    B, D = load_csv(os.path.join(d, "data.csv"))
    reps = load_console(os.path.join(d, "console.txt"))
    print("E5 — náběh závodu z nuly")
    print("=" * 60)

    onspec = sorted((b for b in B if not b["offspec"] and b["tons"] >= 0.01),
                    key=lambda b: b["day"])
    if onspec:
        first = onspec[0]
        total = sum(b["tons"] for b in onspec)
        print(f"první on-spec dávka (≥ 0.01 t): den {first['day']:.1f} "
              f"({first['tons']:.2f} t @ {100 * first['purity']:.2f} %)")
        print(f"on-spec produkt za rok: {total:.1f} t REO")
    else:
        print("žádná on-spec dávka za běh!")

    # 30denní kbelíky: kolik dávek on-spec / off-spec — kdy se to ustálí
    print("\n30denní okna (od, do, on-spec dávek, off-spec dávek, on-spec t):")
    for lo in range(0, 365, 30):
        w = [b for b in B if lo <= b["day"] < lo + 30]
        onw = [b for b in w if not b["offspec"]]
        print(f"  {lo:>4}–{lo + 30:<4} {len(onw):>3} {sum(b['offspec'] for b in w):>3}"
              f" {sum(b['tons'] for b in onw):>8.1f}")

    if reps:
        top = max(r["train"] for r in reps)
        fill = next((r["day"] for r in reps if r["train"] >= 0.9 * top), None)
        print(f"\nnaplnění vlaku na 90 % ({0.9 * top:.0f} t): den {fill}")
        print("trajektorie vlaku (den, t REO):")
        print("  " + "  ".join(f"{r['day']:.0f}:{r['train']:.0f}" for r in reps))

def cmd_e6(d):
    print("E6 — recyklace rafinátu (raffinate reflux)")
    print("=" * 60)
    print("pumpa vrací rafinát na stupeň 13 (vstup PLS), dokud hromada nese")
    print("dost didymia; měří se vliv na produkci a složení hromady")

    RAFF_LINE = re.compile(
        r"raff\s+reflux returned ([\d.]+) t \| pile didymium ([\d.]+) %")

    def load_run(name):
        sub = os.path.join(d, name)
        if not os.path.exists(os.path.join(sub, "data.csv")):
            return None
        with open(os.path.join(sub, "manifest.txt")) as f:
            cmd = f.read()
        m_rate = re.search(r"--raff-rate ([\d.]+)", cmd)
        m_thr = re.search(r"--raff-thresh ([\d.]+)", cmd)
        m_end = re.search(r"--end (\d+)", cmd)
        B, D = load_csv(os.path.join(sub, "data.csv"))
        on_t = sum(b["tons"] for b in B if not b["offspec"])
        # vráceno [t] a didymium v hromadě [%] z posledního reportu
        returned, pile_pct = 0.0, None
        with open(os.path.join(sub, "console.txt")) as f:
            for line in f:
                m = RAFF_LINE.search(line)
                if m:
                    returned, pile_pct = float(m.group(1)), float(m.group(2))
        # didymium (Pr+Nd+Dy) zůstávající v hromadě [t] z posledního D záznamu
        dym_t, raff_t = None, None
        if D:
            snap = D[-1]
            pr, nd, dy = snap["raff_e"][2], snap["raff_e"][3], snap["raff_e"][4]
            dym_t, raff_t = pr + nd + dy, snap["raffinate"]
            if pile_pct is None:
                pile_pct = 100.0 * dym_t / raff_t if raff_t > 1e-9 else float("nan")
        return {"run": name,
                "rate": float(m_rate.group(1)) if m_rate else 0.0,
                "thresh": float(m_thr.group(1)) if m_thr else 0.03,
                "end": int(m_end.group(1)) if m_end else 0,
                "onspec_t": on_t, "returned": returned,
                "pile_pct": pile_pct, "pile_dym_t": dym_t, "pile_t": raff_t}

    two = [load_run(n) for n in ("baseline", "rate_4", "rate_8",
                                  "rate_16", "rate_32", "rate_32_lo")]
    two = [r for r in two if r]
    base = next((r["onspec_t"] for r in two if r["run"] == "baseline"), None)
    print(f"\n  {'běh':<14} {'rate t/d':>8} {'práh':>6} {'on-spec [t]':>11} "
          f"{'Δ baseline':>10} {'vráceno [t]':>11} {'didym v hromadě':>15}")
    for r in two:
        pct = ((r["onspec_t"] / base - 1.0) * 100) if base else float("nan")
        dl = "—" if r["run"] == "baseline" else f"{pct:+.0f} %"
        print(f"  {r['run']:<14} {r['rate']:>8.0f} {r['thresh']:>6.3f} {r['onspec_t']:>11.1f} "
              f"{dl:>10} {r['returned']:>11.1f} {r['pile_pct']:>14.2f} %")

    for tag, title in (("five_year_base", "pětiletní běh — baseline"),
                       ("five_year_r4", "pětiletní běh — reflux rate 4 t/d")):
        r = load_run(tag)
        if r:
            print(f"\n  {title}: on-spec {r['onspec_t']:.1f} t, "
                  f"rafinát {r['pile_t']:.0f} t, didymium v hromadě "
                  f"{r['pile_dym_t']:.0f} t ({r['pile_pct']:.1f} %), "
                  f"vráceno {r['returned']:.0f} t")

    # strojově čitelný souhrn (pro grafy)
    with open(os.path.join(d, "summary.csv"), "w") as f:
        f.write("run,raff_rate,thresh,onspec_tons,returned_tons,pile_dym_pct,pile_dym_tons,pile_tons\n")
        for r in two:
            f.write(f"{r['run']},{r['rate']:.0f},{r['thresh']},{r['onspec_t']:.2f},"
                    f"{r['returned']:.2f},{r['pile_pct']:.2f},{r['pile_dym_t']:.1f},{r['pile_t']:.1f}\n")
        for tag in ("five_year_base", "five_year_r4"):
            r = load_run(tag)
            if r:
                f.write(f"{r['run']},{r['rate']:.0f},{r['thresh']},{r['onspec_t']:.2f},"
                        f"{r['returned']:.2f},{r['pile_pct']:.2f},{r['pile_dym_t']:.1f},{r['pile_t']:.1f}\n")
    print(f"\nsouhrn uložen: {os.path.join(d, 'summary.csv')}")

# ---------------------------------------------------------------- main

def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("e1", "e3", "e4", "e5", "e6"):
        print(__doc__)
        sys.exit(1)
    {"e1": cmd_e1, "e3": cmd_e3, "e4": cmd_e4, "e5": cmd_e5, "e6": cmd_e6}[sys.argv[1]](sys.argv[2])


if __name__ == "__main__":
    main()
