# Verification audit — model vs. doku vs. real plant (Mountain Pass)

**Date:** 2026-12-07 · **Scope:** `simlib_main.cpp` + all zone docs + `doku/ims_doku/main.tex`,
checked against primary sources fetched live (see *Sources*). **No files were edited** — this
document only records findings.

**Method note.** Every quantitative claim in the zone docs was originally written while the
web-search API was down (HTTP 402, see `research.md`) and marked unverified. For this audit the
same API was still out of credits, so verification was done by direct fetch: the **MP Materials
SEC Technical Report Summary** (Exhibit 96.1, the source `main.tex` itself cites), **USGS
Mineral Commodity Summaries 2026**, Wikipedia (NdFeB), and an open-access paper on Pr/Nd
separation factors. All numbers below were read from the fetched documents, not recalled.

---

## Summary

| # | Item | Model / doc says | Real place says | Severity |
|---|------|------------------|-----------------|----------|
| 1 | Zone-3 Pr+Nd recovery | ~31–35 % captured, ~65 % to raffinate (E4) | **89.6 %** concentrate→product; 94.6 % leach; "93+%" SXD | **CRITICAL** |
| 2 | Didymium composition | doc: 74.7 % Nd / 24.7 % Pr / 0.6 % Dy; run delivers **80 / 17.5 / 2.5 %** | PrNd oxide lots: **Nd 76.8–78.0 %, Pr 22.2–23.6 %, no Dy** | MAJOR |
| 3 | Concentrate grade `CONC_GRADE` | code **0.55**; doku "≈ 60 %" | **60.6–61.2 %** actual, 60 % design basis | MAJOR |
| 4 | Flotation recovery | Tri(0.72, 0.80, 0.88) | **66.8–69.8 %** actual; SEC design curve **capped at 70 %** | MAJOR |
| 5 | Digest acid chemistry | doku: **HCl** (Molycorp); code/zone2: **H₂SO₄** bake | Real MP = roast + **HCl leach with Ce rejection during leach** | MAJOR (doc/code contradiction) |
| 6 | β(Nd/Pr) separation factor | D 9.9/8.6 → **1.15**; zone3 doc claims "1.1–1.2 [W]" | PC-88A/P507: **~1.5**; enhanced systems 1.9–2.2 | MINOR |
| 7 | Ore basket | {33.3, 50.5, 4.0, 12.1, 0.1} | SEC Table 9-6: 29.1–33.4 / 48.8–49.1 / 4.25–4.67 / 11.5–13.8 / 0.07–0.20 | OK (Ce +1.4 pp hot) |
| 8 | Dy routing into didymium | ore Dy (0.1 %) ends up in didymium, accumulates to ~2.5 % via scrap loop | Real SXH strips SEG+ (incl. Dy) **before** the didymium circuit; PrNdCl₃ has ~0 Dy | MINOR |
| 9 | E4 "produkt" metric | console/report `product` is a capped 15-t tank *level* | cumulative production must come from uncapped sinks / batch records | NOTE (metric pitfall) |
| 10 | Oxalic-acid dose | 1.45 t/t REO ≈ 1.3× stoich | real pilot ran at "feed ratios close to 1.0" (stoich) | MINOR |

The headline consequence of #1: the doku's economic centrepiece — **"≈ 16 t nechtěných prvků
na 1 t didymia" (E4)** — is a model artifact. The same cut at the real plant's recoveries gives
**≈ 5.8 : 1**, and lower still because real MP *sells* La (78.5 % recovery) and most Ce is
rejected before SX rather than through it.

---

## Details

### 1. CRITICAL — the cascade loses ~65 % of Pr+Nd; the real plant recovers ~90 %

**Model evidence** (`experiments/e4_five_year`, 5-year run, seed 440):

* Raffinate after 5 y: 20 179 t, containing **Nd 1 612 t + Pr 634 t** (i.e. Pr+Nd that escaped
  the extraction section).
* True cumulative sold didymium ≈ **1.05–1.2 kt**. (Cross-check: the uncapped magnet sink holds
  945.3 t REE at day 1825; magnets ≈ 0.98× zone-4 metal with the scrap loop at steady state;
  zone-4 metal ≈ 0.985 × 0.925 of didymium feed.) The doku's implied ~1.2–1.3 kt is consistent.
* ⇒ **Pr+Nd capture ≈ 31–35 %** of what enters the cascade; the doku's own "≈ 65 % vstupního
  Pr a Nd odchází do raffinátu" matches.

**Real place** (SEC TRS, MP Materials 2021):

* *"Overall Recovery: Concentrate to Finished Products — Praseodymium/Neodymium 89.6 %"*
  (Figure 10-4), La 78.5 %, Ce 9.2 % (deliberately rejected), SEG+ 97.8 %.
* Roast/leach pilot: *"optimal extraction of 94.63 % Nd₂O₃ and %Pr₆O₁₁ and %SEG+ … Cerium
  extraction 9.57–13.90 %"*, target *"rejection of 80 %+ cerium oxide and the extraction of
  90 %+ PrNd"*.
* SXD pilot: *"93+% PrNd Extractions"*; *">99 % pure (Pr/Nd)Cl₃"* product.

**Symptoms in the experiments** — E3a (more stages ⇒ less production within the window) and
E3c (cascade-alone purity stuck at 98.4–99.2 % regardless of N) are both signatures of the
same undertuning (phase ratio / organic circulation), not of the chemistry constants.

**Ratio impact.** Geology alone gives La+Ce : didymium = 83.8/16.2 ≈ **5.2 : 1**. With the real
~90 % PrNd capture the waste-to-didymium ratio is ≈ **5.8 : 1** (La/Ce are *products* at the
real plant, making it lower still). The model's **16 : 1** comes almost entirely from the
65 % Pr+Nd loss. The doku presents 16:1 as geology-driven; it is not.

### 2. MAJOR — didymium composition: docs claim a split the cascade does not deliver

`zone4-oxides-and-metal.md` claims the feed is *"Pr 24.7 % / Nd 74.7 % / Dy 0.6 % … exactly the
split our Zone 3 delivers"*. That is simply the **basket ratio** of the Pr+Nd+Dy group — not
what the cascade outputs. Measured from the 5-year E4 run (B-record on-spec batches, and final
D-record store compositions):

| store (day 1825) | Nd % | Pr % | Dy % |
|---|---|---|---|
| strip on-spec batches (5-y sum) | 79.9 | 18.1 | 1.7 |
| product tank | 80.0 | 17.3 | 2.5 |
| metal ingots | 79.1 | 18.8 | 1.8 |
| magnets (REE) | 78.2 | 17.7 | 3.8 |

**Real PrNd oxide** (SEC TRS, Figure 10-12 customer-spec lots): **Nd₂O₃ 76.8–78.0 %,
Pr₆O₁₁ 22.2–23.6 %**, TREO 99.7–99.8 %; SXD preg liquor ~70 % Nd / 30 % Pr. Real didymium
carries **no Dy** (see #8).

Causes in the model: `D_Nd = 9.9 > D_Pr = 8.6` so Pr is preferentially scrubbed/lost to
raffinate (Pr capture 26 % vs Nd 38 % first-pass), and Dy (effective D = 100·0.2 = 20) follows
the didymium, then concentrates further because the scrap loop returns Dy-enriched swarf
(magnets carry 3.8 % Dy of REE after the imported Dy top-up).

### 3. MAJOR — `CONC_GRADE = 0.55` vs 60 % everywhere else

* Code: `constexpr double CONC_GRADE = 0.55;` (comment: *"real concentrates run 40–60 % [H]"*).
* `zone1-ore-extraction.md` §3.3: same 0.55, anchored to the generic 40–60 % band.
* `doku/ims_doku/main.tex`: *"koncentrát (≈ 60 % REO)"*.
* Real MP: design basis **60 %** cleaner concentrate (SEC Table 10-3); actuals **60.6 %** (2020),
  **61.2 %** (2021); sold as ~60 % REO concentrate.

Genealogy (git): the constant enters in `860a3ab` (`ore_concentration.cc`) when the model was
deposit-agnostic (basket was still Dirichlet-drawn); 0.55 is a mid-range of a band spanning
Mount Weld (~40 %), Bayan Obo (~50 %), Mountain Pass (~60 %). The SIMLIB port froze it
("bit-for-bit" policy) and the Mountain-Pass narrative was adopted later without re-deriving it.

Why nobody noticed: `CONC_GRADE` only splits **gangue** between dam and concentrate — REO flows
are untouched, so every experiment (all REO-based) is blind to it. Mass-only effects at 0.55 vs
0.60: +9 % carrier mass per t REO downstream, mass pull 11.6 % vs real 9.6 %
(8.7 % × 0.668 / 60.6), acid-per-REO +9 %, pond growth +9 %.

Also: `zone1` §5.4's sanity check compares the model's 11.6 % mass pull (0.55-based) against
"real Mountain Pass ≈ 12.6 %" computed with (8.6 %, 0.85, **0.60**) — mixing the model's grade
with reality's and calling it consistent.

**Alignment caveat:** if the constant moves to 0.60, the honest pairing is with recovery
~0.67–0.70 (real MP achieves 60 % grade *at* 67–70 % recovery). Keeping Tri(0.72,0.80,0.88)
with 0.60 would make flotation optimistic on both axes. The zone-1 doc's upgrade #2 (grade as a
setpoint with r = f(g_c)) is the structural fix.

### 4. MAJOR — flotation recovery is ~10–15 pp above the real plant

Model Tri(0.72, **0.80**, 0.88). SEC TRS actuals: overall TREO recovery **66.8 %** (2020),
**69.8 %** (2021 Jan–Sep); MP's own design relationship is *"capped at 70 % recovery to
conservatively reflect actual plant performance"* (§10.3). The zone-1 doc's "70–85 % [M]" range
reflects older literature, not the plant the model is nominally matched to.

### 5. MAJOR — the doku and the code describe two different digestion processes

* `main.tex` (§Zóna 2): *"Koncentrát se rozkládá kyselinou chlorovodíkovou (Molycorp: kalcinace
  + loužení HCl)"* — **HCl** route.
* `simlib_main.cpp` + `zone2-acid-digestion.md`: **H₂SO₄ acid bake** (93–98 % acid, 250–500 °C
  rotary kiln, Bayan Obo / Lynas-style cracking), 85 t rail cars.

Both are real industrial processes, but they are different plants. The real Mountain Pass
flowsheet (SEC TRS) is **roast + HCl leach**, and — structurally important — **cerium is
rejected during leaching** ("cerium recovery below 20 %"; Ce extraction 9.57–13.9 %; leach
liquor assays show Ce already down from ~49 % of REO in ore to ~35 % in PLS). The model pushes
**100 % of La+Ce into the SX cascade** (the doku notes the Ce-oxidation substitution, but the
load consequence is part of why the modeled cascade drowns — see #1). Pick one story and align
doc ↔ code.

### 6. MINOR — β(Nd/Pr) = 1.15 is below the literature

`zone3-solvent-extraction.md` claims *"β_Nd/Pr ≈ 1.1–1.2 [W]"* citing *J. Chem. Eng. Japan
21(1)*. Open-access literature (Gorzin et al., *Scientia Iranica C* 29 (2022) 1391–1409,
reviewing the Pr/Nd systems): saponified **PC-88A (= P507/HEHEHP) max β(Pr/Nd) ≈ 1.5** (Banda
et al.); HEHEHP + lactic acid **2.19–2.23** (He et al.); Cyanex 272 non-equilibrium 1.4→1.9
(Matsuyama et al.). The model's 9.9/8.6 = 1.15 sits at/below the low end. Low impact for the
group cut (it only shifts Nd/Pr enrichment within didymium — cf. #2), but the cited range looks
off-source and should be re-verified. β_Ce/La = 3.2 and β_Pr/Ce = 2.7 sit inside their claimed
ranges (3–6, 2–3).

### 7. OK — the ore basket does match the real place (with two footnotes)

SEC TRS Table 9-6 (Molycorp 2009 assays, share of TREO; grade categories >5 % / 2–5 % / <2 %):

| | La₂O₃ | CeO₂ | Pr₆O₁₁ | Nd₂O₃ | Dy₂O₃ | Sm₂O₃ | Y₂O₃ |
|---|---|---|---|---|---|---|---|
| real | 33.4/30.4/29.1 | 49.1/48.8/49.0 | 4.25/4.52/4.67 | 11.5/13.2/13.8 | 0.07/0.17/0.20 | 0.86/1.21/1.34 | 0.21/0.66/0.79 |
| model | 33.3 | 50.5 | 4.0 | 12.1 | 0.1 | — | — |

Footnotes: (a) model Ce is ~1.4 pp above the real deposit range and Pr slightly low — within
tolerance for a study model; (b) the basket percentages are **oxide-basis** numbers applied to
**element-basis** tons (`elem[]` is element tons). Converting properly shifts each element by
its oxide→metal mass fraction (La 0.853, Ce 0.814, Pr 0.828, Nd 0.857), a ≤ 2 pp net effect
after normalization. Head grade 8 % (range 5–11) vs real 8.7–8.9 % plant feed, 6.35 % in-situ
reserves — fine.

### 8. MINOR — Dy routing differs from the real flowsheet

Real MP: **SXH separates Sm+ (and the heavies, incl. Dy) before the didymium circuit**, so
commercial PrNdCl₃/oxide contains essentially no Dy; magnet-grade Dy is blended in from
imported Dy/DyFe. The model has no heavies cut, so ore Dy (0.1 % of REO) rides into didymium
(~0.6 % first-pass) and then **accumulates to ~2–2.5 %** in the product tank because the scrap
loop returns Dy-enriched swarf. (Dy build-up in recycle streams is a real phenomenon in magnet
recycling, but no commercial NdPr product carries 2.5 % Dy.) The code comment "the didymium's
own ~0.6 % of REE" is stale relative to the 5-year steady state.

### 9. NOTE — "product" in the reports is a tank level, not a cumulative

The console/report line `product` and the D-record product column show `g_product`, a tank
**capped at 15 t** — it saturates and stays at 15.0 while outflow continues. Any analysis that
differenced it would undercount sold didymium; the E4 ratio was cross-checked here against the
**uncapped magnet sink** (945.3 t REE at day 1825) and the B-record batch sums, and the doku's
per-year ratios hold. Future analyses should use uncapped sinks or batch records only.

### 10. MINOR — oxalic-acid dose is high but harmless

Model `PRECIP_A` = 1.30–1.60 (mid 1.45) t dihydrate per t REO ≈ 1.3× stoichiometric. The real
SxD precipitation pilot ran at *"feed ratios close to (or even slightly lower than) 1.0"* with
99.9 % recovery. Precipitation recovery model Tri(0.96, 0.985, 0.995) vs real 99.9 % — slightly
conservative, fine.

---

## What checks out ✅

* **Ore basket** vs SEC Table 9-6 (item 7) — the "matched against a real place" claim is true
  for the ore.
* **Head grade** 8 % vs real 8.7–8.9 % (2020–21 actuals).
* **USGS MCS 2026 numbers in the doku are exact**: US 51 kt (2025), world 390 kt, prices
  La 1.00 / Ce 1.71 / Pr 74 / Nd 73 / NdPr oxide 69 $/kg.
* **Plant scale** ≈ 5 kt REO/yr ≈ 1/10 of Mountain Pass (45–51 kt/yr).
* **Purity target 0.995** vs real PrNd oxide TREO 99.7–99.8 %.
* **NdFeB alloy**: 31 % REE vs real 29–32.5 % (Nd₂Fe₁₄B stoich 26.7 wt%); Dy 1.2 % of alloy ≈
  H-grade practice; Fe/B as balance.
* **Stoichiometry**: OXYGEN_FACTOR 1.17 (Nd₂O₃ 1.166), OXALATE_FACTOR 2.8 (oxalate decahydrate
  + moisture) — both right.
* **Zone-5 yield cascade** (melt 1.5 %, mill 3 %, sinter 2.5 %, machining 20–30 % swarf,
  scrap-leach 93–97 %) — plausible vs the cited literature; not contradicted by anything found.
* **SX selectivity ordering** La < Ce < Pr < Nd ≪ Dy — correct.

## Recommended fixes (not applied)

1. **Re-tune Zone 3** toward ~90 % PrNd capture: effective phase ratio (`SX_D_SCALE`), organic
   circulation rate, or — closest to the real plant — a **Ce-rejection step ahead of the
   cascade** (roast/leach chemistry), which is what makes 90 % reachable at Mountain Pass.
   Then re-derive the raffinate:didymium ratio (~6:1 expected) and update E4's narrative.
   *Round-2 evidence:* stage count is not the constraint — real group-cut trains use ~18
   stages (MDPI Mining 2023) vs the model's 32 nodes/160 contacts; retune the organic/PLS
   ratio (real O/A ≈ 0.5–1 per contact) instead of adding stages.
2. **CONC_GRADE 0.55 → 0.60** with a decision on the recovery pairing (see #3/#4); update the
   zone-1 §3.3/§5.4 tables and the affected comments.
3. **Fix the zone4 doc claim** "exactly the split our Zone 3 delivers" — replace with the
   measured steady-state split, or retune the cascade so the claim is true.
4. **Align the acid story** (doku HCl vs code H₂SO₄): either describe the H₂SO₄ bake in the
   doku (Bayan Obo/Lynas framing) or note the deliberate substitution; if Mountain Pass is the
   reference plant, the Ce-rejection-during-leach fact belongs in the narrative (see #1).
5. **Re-verify the β table source** in zone3 ("J. Chem. Eng. Japan 21(1)"); consider
   β(Nd/Pr) ≈ 1.4–1.5 for P507-class systems.
6. **Rename/annotate the "product" metric** in reports (level vs cumulative) to prevent the
   differencing pitfall (#9).

## Sources (fetched live, 2026-12-07)

* MP Materials Corp., *SEC Technical Report Summary — Pre-Feasibility Study, Mountain Pass Mine*,
  Exhibit 96.1 (Feb 2022): <https://www.sec.gov/Archives/edgar/data/1801368/000180136822000010/d215279dex961.htm>
  — Tables 9-6, 10-1..10-10, Figures 10-2/10-4/10-5/10-8/10-10/10-12, §14.2.2. (Fetched with a
  browser User-Agent; plain curl gets 403.)
* USGS, *Mineral Commodity Summaries 2026 — Rare Earths*:
  <https://pubs.usgs.gov/periodicals/mcs2026/mcs2026-rare-earths.pdf>
* Gorzin et al., *Scientia Iranica C* 29 (2022) 1391–1409, DOI
  [10.24200/sci.2022.56208.4601](https://doi.org/10.24200/sci.2022.56208.4601) — Pr/Nd
  separation-factor literature review (open-access PDF via scientiairanica.sharif.edu).
* Wikipedia, *Neodymium magnet* — Nd₂Fe₁₄B 26.7 wt% REE; Dy/Tb for coercivity.
* Xie et al. 2014 (the doku's main SX citation) is paywalled on ScienceDirect (OA copy exists
  but bot-blocked); its claims were cross-checked via the SEC data and the Scientia Iranica
  review instead. Unpaywall/Semantic Scholar list only the publisher copy.

*Local artifacts of this audit (temp, not in repo): `/tmp/mp_sec.{html,txt}`,
`/tmp/mcs2026.{pdf,txt}`, `/tmp/sep_fac.{pdf,txt}`, `/tmp/ndfeb.html`.*

---

# Round 2 — live-search verification (2026-12-07, later the same day)

Web search became available mid-audit (e-INFRA-hosted SearXNG via MCP + direct fetches),
so the two items that had rested on secondary sources were re-checked against primary
literature, and the fix direction for item #1 gained hard numbers.

## 6. β(Nd/Pr) — partially resolved; the story is condition-dependence

* Gorzin et al., *Scientia Iranica C* 29 (2022) 1391–1409 (open access, fetched): literature
  review of Pr/Nd systems — saponified **PC-88A (= P507/HEHEHP) max β(Pr/Nd) ≈ 1.5** (Banda
  et al.), HEHEHP + lactic acid **2.19–2.23** (He et al.), Cyanex 272 non-equilibrium
  **1.4 → 1.9** (Matsuyama et al.).
* Srivastava, Werner & Honaker, *Design of Multi-Stage Solvent Extraction Process for
  Separation of Rare Earth Elements*, **Mining 2023, 3(3), 552–578** (MDPI, open access,
  fetched): single-contact extraction separation factors S = E_A/E_B (EHEHPA, pH 1.5–2.2,
  O/A 0.1–2): **Nd/Pr 0.53–1.03, Pr/Ce 0.87–2.05, Ce/La 2.07–6.29, Sm/Nd 1.01–3.43** —
  i.e. adjacent-element factors swing ~4× with pH and phase ratio at constant extractant.

**Verdict:** the model's fixed D vector (β_Nd/Pr = 1.15) sits at the very low end of the
mainstream equilibrium range (~1.4–1.6 for saponified P507 at optimal pH) but inside the
condition-dependent envelope; no fetched source reproduces the zone-3 doc's fixed triple
"β_Ce/La 3–6, β_Pr/Ce 2–3, β_Nd/Pr 1.1–1.2" as *the* values — real systems vary them by
process condition. Low practical impact on the group cut (the model never splits Nd/Pr),
but the doc's "[W]" table should be re-anchored to a citable, condition-aware statement.
Xie et al. 2014's own β table remains unreachable (ScienceDirect JS wall; ResearchGate 403;
Wayback holds only the abstract page) — the conclusion above rests on the two fetched
sources instead.

## NEW — real cascade designs for the fix of item #1

From the same MDPI paper (flowsheet + PSO stage optimization, monazite-type feed): real
SX **trains** run **8–14 loading + 3–12 scrubbing + 3–6 stripping stages each**, and a full
plant uses **four sequential trains** (Y out; Gd–Sm bulk; Gd/Sm split; Nd+Pr+Ce vs La).
The La-cut train — the model's analog of the La/Ce-vs-didymium group cut — is
**10 loading + 3 scrubbing + 5 stripping = 18 stages**, achieving 89.3 % combined purity
of the Nd+Pr+Ce product.

Consequences for the model:

1. The model's 32 nodes ≈ 160 contacts is stage-wise **generous** for one group cut — the
   ~65 % Pr+Nd loss (item #1) is a **phase-ratio / tuning problem, not a stage-count problem**.
   Real trains hold O/A ≈ 0.5–1 per contact with reflux, and they tune pH per train; the
   model has one fixed `SX_D_SCALE` standing in for all of it.
2. The real design pattern (loading | scrub | strip with per-train set-points) matches the
   model's section layout — the fix direction is retuning the organic circulation vs PLS
   feed ratio, not adding stages (consistent with E3a's "more stages ⇒ less production").

## Zone-5 machining swarf — verified

Independent summary (SpecForge, 2026, citing recycling assessments): NdFeB machining
generates **6–73 % swarf depending on route and geometry, ≈25 % typical** for some processes.
The model's machining yield Tri(0.70, 0.76, 0.82) and the zone-5 doc's "20–30 % scrapped"
citation are consistent with this range. (No single universal percentage exists — the doc's
range framing is the honest form.)

## Zone-2 acid consumption — still unverified

The canonical source for H₂SO₄ bake consumption is Owusu et al., *The sulfuric acid bake and
leach route for processing of rare earth ores and concentrates: A review*, Hydrometallurgy
(2019) — paywalled, ResearchGate 403, no OA copy found via Unpaywall/Semantic Scholar. The
zone-2 doc's "1.0–1.5 t H₂SO₄/t concentrate" remains **[M]** (plausible, primary source
unfetched). Candidates for a future check: the Owusu review itself, or Lynas operating
disclosures.

*Round-2 temp artifacts: `/tmp/p507.pdf` (vendor-generated, **not citable**),
`/tmp/mdpi_multi.{html,pdf,txt}`, `/tmp/eurare.pdf`, `/tmp/ein_mcp.html` (e-INFRA MCP docs).*
