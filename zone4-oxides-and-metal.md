# Zone 4: Oxides and metal — precipitation, calcination, reduction

This document covers the fourth step of the chain — turning Zone 3's
didymium product liquor (`g_product`) into metal ingots
(`REDUCT → g_metal`). It has the same three parts as the other zone docs:
reality, the model (equations, distributions, parameters, engine
semantics), and the ledger of simplifications.

> **Research status.** Web research was done non-interactively
> (2026-11-30). Numbers tagged **[W]** were verified against fetched
> sources (§6); **[M]** = literature-typical; **[H]** = high confidence;
> **design** = free model knob. Two full texts were fetched and kept:
> the Vogel/Friedrich RWTH review of neodymium electrolysis (the
> authoritative summary of the Chinese production indexes) and the NETL
> life-cycle-inventory unit process for oxide formation (precipitation +
> calcination stoichiometry). The raw log is in `progress-log.md` §Z4.1.

---

## 1. What the step is — in one sentence

Take the purified didymium liquor (Pr+Nd+Dy, ≥ 99.5 % of REO), crash the
rare earths out of solution as an insoluble oxalate with oxalic acid,
burn that cake into didymium oxide, then electrolyse the oxide in a
fluoride melt down to didymium **metal** — the form magnets need.

This is the step where the chain stops being chemistry-as-separation and
becomes chemistry-as-conversion: no selectivity happens anywhere in Zone 4
(all lanthanides oxalate/calcine/electrolyse alike), so the element
ratios handed over by Zone 3 pass through untouched, and every loss is a
*yield* loss, not a *purity* loss. It is also where the assignment's
"obslužné zdroje" gain a third archetype: batch chemical servers
(precipitation, calcination) and the reduction furnaces, each with its own
reagent/precondition, cycle time, and failure behavior.

Why the step matters to the assignment (T8):

* the **reduction furnaces are the plant's power hogs** (11–13 kWh/kg
  [W]) and its most failure-prone chemical equipment (cell rebuilds
  every ~150 days [W]) — the "redukční pece" service resource;
* it introduces a **second reagent logistics stream** (oxalic acid) —
  the same delayed-delivery hazard class as Zone 2's sulfuric acid, here
  in a milder form;
* it adds its own **transit and ramp-up delay** (liquor tank → cake →
  oxide → ingot, days-to-weeks), which stacks on top of Zone 3's
  weeks — the plant's response time is the *sum* of the zones' transits;
* its yields (precipitation recovery, electrolysis current efficiency)
  set the **metal tonnage** and hence everything Zone 5 can sell.

---

## 2. Reality in brief

### 2.1 Precipitation — oxalic acid [W]

After solvent extraction, the purified didymium liquor (a chloride or
sulfate strip liquor, tens of g/L REO) is contacted with **oxalic acid**
(H₂C₂O₄, shipped and dosed as the dihydrate):

```
2 RECl₃ + 3 H₂C₂O₄ + 10 H₂O → RE₂(C₂O₄)₃·10H₂O↓ + 6 HCl
```

The oxalate is finely crystalline and nearly insoluble; the slurry is
aged, settled and filter-pressed into a cake. Key numbers:

| quantity | value | conf. |
|---|---|---|
| REE recovery to cake | 95–99.4 % | **[W]** (papers) |
| product oxide purity | ≥ 99.8 % | **[W]** |
| conditions | ~80 °C, pH 0.5–2.5, stirred batch tanks | **[W]** |
| oxalic acid, stoichiometric | ≈ 0.94 kg anhydrous / kg RE | **[W]** (NETL stoich) |
| oxalic acid, industrial | ≈ 1.3–1.6 kg dihydrate / kg RE (excess) | **[M]** |
| cake mass per RE mass (decahydrate) | ≈ 2.54× | **[W]** (NETL stoich) |
| batch cycle (react+age+filter) | hours | **[M]** |

Contaminated liquors (Fe/Al) force acid doses up to 121–296 kg/t REO
**[W]** — our liquor is post-SX clean, so the low band applies.

### 2.2 Calcination [W]

The oxalate cake is calcined to oxide in a rotary kiln or batch furnace
at **~900–1000 °C, ~1 h at temperature** (NETL: 1000 °C / 1 h; kiln
vendors: 900 °C rotary kilns at ~1 t/h real-plant scale):

```
RE₂(C₂O₄)₃·10H₂O + O₂ → RE₂O₃ + CO₂↑ + H₂O↑
```

The oxide mass factors are set by stoichiometry: Nd₂O₃ = 1.166 × Nd,
Pr₆O₁₁ = 1.208 × Pr, Dy₂O₃ ≈ 1.148 × Dy — a single ≈ 1.17 factor covers
the didymium mix within 4 %. Commercial **didymium oxide** spec
(MP Materials, Aerisus): ≥ 99.5 % TREO, ~75:25 Nd:Pr **[W]** — exactly
the split our Zone 3 delivers (74.7 % Nd / 24.7 % Pr of the wanted
basket).

### 2.3 Reduction to metal — molten-salt electrolysis [W, Vogel review]

The dominant industrial route for Nd/Pr/didymium is **oxide electrolysis
in a fluoride melt** (the rare-earth cousin of Hall–Héroult):

* Electrolyte: **NdF₃–LiF**, ~1030–1050 °C; didymium oxide is
  screw-fed continuously, dissolving to ~2 wt % (solubility ~5 %).
* The cell: graphite crucible, tungsten cathode, consumable graphite
  anode; metal deposits, drips off and pools (denser than the
  electrolyte) in a molybdenum collecting crucible at the bottom, and is
  **tapped periodically as liquid metal** → cast into ingots.
* **Chinese 3 kA cell production indexes** (Vogel/Friedrich, EMC 2015):

| index | value | conf. |
|---|---|---|
| cell current / voltage | 1.8–2.5 kA / 9–11 V | **[W]** |
| current efficiency | 65–78 % (3 kA); 80–88 % (10 kA cells) | **[W]** |
| specific energy | 11–13 kWh / kg Nd metal | **[W]** |
| **Nd yield** (metal vs fed) | **95 %** | **[W]** |
| **oxide consumption** | **1.25–1.27 kg / kg metal** (theory 1.166) | **[W]** |
| per-cell output | 1.7–2.3 t / month = 57–77 kg / day | **[W]** |
| cell lifetime (rebuild) | ~150 days | **[W]** |
| anode blocks | exchanged in sections every ~20 h, hot | **[W]** |
| anode effect | oxide starvation → voltage surge, PFC off-gas, upset | **[W]** |

The unrecovered 5–8 % reports to **sludge** (oxide undissolved,
re-oxidized metal, electrolyte crust) — a waste sink carrying REE.
Failure physics worth modeling: (a) the **cell rebuild** — a furnace
goes down for days (TBF ~ cell lifetime, TTR = rebuild); (b) the
**anode effect** — short upsets tied to feed continuity; folded into
campaign-rate noise here (ledger).

Plants: Baotou-style smelters run dozens to hundreds of cells; a single
3,000 t/yr metal plant (Baotou Pulite) ≈ 8 t/day **[W]** — our model
plant (~0.85 t/day metal) is ~1/10 of that, consistent with the ~1/10
scale of the whole chain (zone-1 doc §3.4).

*Alternative route — metallothermic reduction* (Ca reduction of RE
fluorides): batch, energy-hungry, used where electrolysis is impractical
— notably for **Dy/Tb**, which magnets consume as DyFe master alloy
**[W]**. In our model the Dy rides the didymium stream (it is 0.6 % of
the product), and imported Dy for magnet grading arrives as the
Zone-5 additive — so no separate metallothermic train is modeled
(ledger).

### 2.4 Where the randomness really comes from

| real-world source | character |
|---|---|
| liquor feed rate & composition | Zone 3's strip batches (≈ 4/day, ~0.26 t REO) — bursty |
| precipitation recovery | reagent freshness, temperature control, liquor cleanliness — per-batch |
| oxalic acid deliveries | contracted trucked lots; market/logistics slippage (milder than the 2022–23 acid squeeze) |
| calcination | stable process; rate wanders with cake moisture |
| electrolysis yield (current efficiency) | oxide feed quality, anode state, bath temperature — per-campaign |
| cell rebuilds | wear — TBF ~150 d per cell, TTR days |
| anode-effect micro-upsets | feed gaps — minutes-to-hours, folded into rate noise |

---

## 3. The model

Material stays the same `T_Mass` blob everywhere. **Convention
(unchanged): `elem[e]` = contained element tons (metal-equivalent);
oxide oxygen, oxalate/hydrate mass, and (Zone 5) Fe/B ride as `waste`
tons.** No selectivity in Zone 4 — element ratios pass through every
map exactly; only *yields* bite.

### 3.1 Objects

| object | count | role |
|---|---|---|
| `OxSupplier` | 1 | oxalic-acid (dihydrate) stream: trucked 25 t lots on a rate-following timetable + own disruption clock; silo 60 t |
| `Precip` | 1 | batch server: didymium liquor + oxalic acid → oxalate cake (+ effluent sink) |
| `Calcine` | 1 | batch furnace: cake → didymium oxide (+ off-gas) |
| `ReductFurnace` | 3 | electrolysis-train servers: oxide → didymium metal ingots (+ sludge sink); failures |
| `g_product` (existing) | — | **becomes a capped tank** (15 t REO): the strip's product push now has back-pressure — a slow Zone 4 can stall the SX train (new, intended physics) |
| `g_effluent`, `g_slag` | 2 | new global sinks (mother-liquor REE, electrolysis sludge REE) — registered blobs, so the conservation check keeps closing |

Sinks and stores keep the global element books exact:
`g_reo_mined = Σ blobs` must hold at every report (existing assert).

### 3.2 The mass maps (the only places mass changes)

**Precipitation** (campaign charge `wip`, REE tons `R = wip.reo()`,
recovery `r ~ Tri(0.96, 0.985, 0.995)` drawn at completion):

```
acid at START:      a ~ Tri(1.30, 1.45, 1.60) t acid / t REE   [W stoich+practice]
                    acid.chem -= a · R          (start precondition: enough acid)
cake.elem[e]  += wip.elem[e] · r
effluent.elem[e] += wip.elem[e] · (1 − r)       → g_effluent (sink)
cake.waste    += R · r · OXALATE_FACTOR          (2.8, incl. filter moisture [M])
wip = empty
```

Per element: `cake + effluent = charge` — exact. The filtrate (water +
HCl) leaves the books (no carrier mass is tracked in the liquor; ledger).

**Calcination** (charge `wip` = cake slice, at completion):

```
oxide.elem[e] += wip.elem[e]                      (no selectivity, 100 % REE [design])
oxide.waste   += wip.reo() · OXYGEN_FACTOR         (1.17 [W stoich])
off-gas (CO₂+H₂O) = wip.waste − oxygen            (leaves the books)
wip = empty
```

**Reduction** (charge `wip` = oxide slice, yield
`η ~ Tri(0.88, 0.925, 0.96)` per campaign [W: yield 95 %, 1.25–1.27 kg
oxide per kg metal ⇒ metal/fed-element ≈ 1.166/1.26 ≈ 0.925]):

```
metal.elem[e] += wip.elem[e] · η                   → g_metal (ingot store)
sludge.elem[e] += wip.elem[e] · (1 − η)            → g_slag (sink)
oxygen waste of the charge → off-gas (CO/CO₂)      (leaves the books)
energy bookkeeping: kWh += wip.reo() · 1000 · 12   (KPI stat only [W])
wip = empty
```

All three maps are exact per element; the assert in `print_report`
needs no new cases beyond registering the new blobs.

### 3.3 State machines (the digest pattern, three times over)

`Precip` — batch server with a **reagent precondition** (two starvation
modes, like `Digest`):

```
IDLE:   if g_product.reo() < MIN_CAMPAIGN: poll
        a = Tri(...); tons = min(g_product.reo(), MAX_CAMPAIGN)
        if acid.silo < a·tons: poll                  # starved on oxalic acid
        seize; move tons REO (g_product → wip); acid -= a·tons; burn book += a·tons
        Wait(tons / rate),  rate ~ Tri(0.8, 1.2, 1.6) t REO/d
FINISH: if cake store lacks space for (R·r·2.8): poll      # DONE_BLOCKED
        apply map; release; IDLE
```

`Calcine` — same shape, cake → oxide:
`rate ~ Tri(2.5, 4.0, 5.5) t cake/d`, campaign = whole cake buffer up
to 8 t (min 2 t).

`ReductFurnace` — electrolysis train, with failures (the `SxStage`
pattern): each furnace is one aggregate of ~4–5 physical 3 kA cells
(implied cell count = furnace rate ÷ 65 kg/d ≈ 4.7 [W]).

```
IDLE:   if oxide store < MIN_CAMPAIGN: poll
        charge = min(oxide store share, MAX_CAMPAIGN 0.8 t)
        seize; move charge (oxide → wip)
        rate ~ Tri(0.25, 0.33, 0.42) t elem/d; dur = charge/rate
        tbf ~ Exp(g_red_tbf); if tbf < dur:  DOWN (Wait ttr ~ LogNorm(3 d, σ 0.5)), re-work
        else Wait(dur)
FINISH: if ingot store lacks space: poll               # DONE_BLOCKED
        apply map (η draw); release; IDLE
```

DOWN holds the charge inside (cells hold their bath); after repair the
campaign is re-worked from the charge still held in `wip` — same
semantics as `SxStage`'s repair path.

`OxSupplier` — the Zone-2 supply pattern (§2 of the zone-2 doc),
compressed into one self-contained process so the working zone-2 classes
stay untouched (their draw order, and therefore their distribution
baseline, must not shift):

```
state: silo, planned_rate (t/d), next review every 30 d, disrupted_until
delivery loop:  Wait(LOT / planned_rate); if disrupted: slip to recovery;
                if silo + LOT > CAP: poll (truck waits); else silo += LOT
review:  want = trailing_burn + (TARGET − silo)/CATCHUP; planned_rate =
         clamp(want, 0.8·burn, 1.25·burn)
disruption: onsets ~ Exp(150 d); length ~ LogNorm(median 5 d, σ 0.6)
```

At the design burn (~1.3 t/d) a 25 t lot lands every ~19 days; the silo
(60 t, target 30 t) holds weeks of cover, so this stream is a *mild*
hazard by construction — honest for a bulk organic acid, and the
assignment's delivery-delay story stays anchored in Zone 2's sulfuric
acid (whose crunch is the canonical event).

### 3.4 Parameters

| param | value | anchor | conf. |
|---|---|---|---|
| PRECIP min/max campaign | 1.0 / 1.5 t REO | ~1–1.5 d of feed; real batch tanks hours — plant-level cycle (zone-1 convention). As-built fix: a 3-t campaign's ~11.2 t of cake ≈ the whole 12-t cake store, so its discharge gate demanded a near-empty store while calcine waited for ≥ 2 t — a deadlock once interleaving went wrong; campaign now sized so ONE discharge always fits with slack, and CALCINE_MIN sits below one campaign's residue | design |
| PRECIP rate | Tri(0.8, 1.2, 1.6) t REO/d | util ~75 % vs feed 0.9 t/d — headroom for reagent hiccups | design |
| r (precip recovery) | Tri(0.96, 0.985, 0.995) | oxalate recoveries 95–99.4 % | **[W]** |
| a (acid ratio) | Tri(1.30, 1.45, 1.60) t/t | 0.94 stoich anhydrous → ~1.3–1.6 dihydrate+excess | **[W]**+**[M]** |
| OXALATE_FACTOR | 2.8 t cake / t REE | decahydrate 2.54 + moisture | **[W]**+**[M]** |
| OXYGEN_FACTOR | 1.17 t oxide / t REE | Nd₂O₃ 1.166 / Pr₆O₁₁ 1.208 | **[W]** |
| cake store cap | 12 t | ~4 days of cake | design |
| CALCINE rate | Tri(2.5, 4.0, 5.5) t cake/d | util ~70 % vs 2.8 t/d cake; real kilns ~1 t/h | design + **[W]** scale |
| oxide store cap | 20 t | ~2.5 weeks of oxide | design |
| furnaces (REDUCT) | 3 × Tri(0.25, 0.33, 0.42) t elem/d | potline 1.0 t/d vs 0.9 t/d supply → util ~90 %; ~4.7 cells/furnace | design on **[W]** cell rate |
| furnace campaign | min 0.5 / max 0.8 t elem | ~2.5 d per campaign | design |
| η (metal yield) | Tri(0.88, 0.925, 0.96) | yield 95 %, 1.25–1.27 kg oxide/kg metal | **[W]** |
| ingot store cap | 30 t | ~5 weeks — Zone-5 back-pressure hook | design |
| furnace TBF / TTR | Exp(150 d) / LogNorm(3 d, σ 0.5) | cell lifetime 150 d; rebuild days | **[W]** / **[M]** |
| energy | 12 kWh/kg (stat only) | 11–13 kWh/kg | **[W]** |
| oxalic LOT / silo / target | 25 t / 60 t / 30 t | trucked lots; weeks of cover | **[M]**/design |
| oxalic cadence | rate-following (LOT/planned_rate) | zone-2 supply pattern | design |
| oxalic planning band | clamp(want, 0.28 trickle, 4.0 string cap), start 3 t/d | as-built: burn-anchored flex deadlocks ramp-up (§3.5 fix 1) | design |
| oxalic disruption | Exp(150 d), LogNorm(5 d, σ 0.6) | milder than the acid squeeze | design |
| g_product cap | 15 t REO | ~2 weeks of product liquor | design |

### 3.5 Engine fit

* Priorities: `P_OXSUP = 6, P_PRECIP = 5, P_CALCINE = 4, P_REDUCT = 3`
  (downstream of everything; free slots below the existing 7–10 band;
  theoretical collision only with `--stages ≳ 44` — same-instant race
  order only, accepted). Furnaces share `P_REDUCT` (identical servers,
  FIFO within priority — deterministic in creation order).
* Poll discipline: every blocked state polls at `POLL` (5 min) — no
  wake bookkeeping, matching the port's conventions.
* **As-built fix 1 (ramp deadlock):** the review's flex band is
  `[trickle 0.28 t/d, string cap 4.0 t/d]`, NOT `[0.8×, 1.25×]·burn` —
  a burn-anchored band deadlocks ramp-up (trailing burn is 0 before the
  first campaign → no deliveries → burn stays 0). The contract starts
  at the fill-the-silo rate 3 t/d. (The zone-2 scrum avoids the same
  trap because its floor is 1 car, not burn-anchored.)
* **As-built fix 2 (strip gate):** capping `g_product` alone did nothing —
  the strip's `out` blob was an unbounded overflow. The strip now has a
  product-liquor holding volume (`SX_STRIP_OUT_CAP` 1.5 t) and blocks on
  it (DONE_BLOCKED, the digest PLS-gate precedent). Zone-3 standalone
  behavior is unchanged (the gate never binds with an unbounded tank);
  a slow Zone 4 now stalls strip → solvent loop → whole train.
* Stats: `S_OXSILO, S_CAKE, S_OXIDE, S_METAL, S_REDDOWN` (daily TStats),
  per-furnace `Facility` (busy incl. broken), `Stat` yield + batch tons;
  energy as a cumulative counter in the report.
* CSV "D" records gain two series (oxide store, metal store, per
  element — 32 fields) — our own format, extended in place (documented
  here).
* CLI: `--reduct N` (1–6), `--red-tbf d`, `--red-ttr d`.
* Draw order shifts (new processes draw from the shared stream) —
  accepted by the port's own rules (distribution-level equivalence).

### 3.6 Sanity arithmetic (what must hold at defaults)

Feed 0.9 t/d didymium REO (measured band 0.8–1.1; Pr 24.7 % / Nd 74.7 %
/ Dy 0.6 %):

* acid burn ≈ 1.45 × 0.9 ≈ **1.3 t/d**; lot cadence ≈ 25/1.3 ≈ 19 d;
  silo sawtooth 25–55 t around the 30 t target.
* cake ≈ 0.9 × 0.985 × 2.8 ≈ **2.5 t/d**; calcine util ≈ 2.5/4 ≈ 62 %.
* oxide ≈ 0.9 × 1.17 ≈ **1.05 t/d** (in element terms 0.89 t/d).
* potline capacity 3 × 0.33 ≈ 1.0 t/d vs supply 0.89 → util ≈ 89 % —
  the deliberate tight server of Zone 4 (flotation is Zone 1's).
* metal ≈ 0.89 × 0.925 ≈ **0.82 t/d**; sludge ≈ 0.07 t/d REE;
  effluent loss ≈ 0.014 t/d REE.
* energy ≈ 0.82 × 12 ≈ **10 MWh/d** (report-only).
* Zone-4 transit (liquor dwell + 2–3 d campaign + cake dwell + ~1 d
  calcine + oxide dwell + ~2.5 d furnace campaign) ≈ **8–14 d** —
  ~2–3× a real plant's few days (plant-level cycle convention; ledger).

---

## 4. Ledger — dropped on purpose

1. **Unwanted-oxide line (PREC_UNW/STORE_UNW)**: the raffinate's La/Ce
   already accumulates in `g_raffinate` (assignment experiment E4);
   precipitating/calcining it into a separate oxide warehouse adds no
   new phenomenon (no consumer, same mass) — dropped, the store stays
   the "unwanted warehouse".
2. **Precipitation chemistry detail**: pH control, oxalate morphology,
   wash-water circuits, carbonate alternative route — all folded into
   one recovery draw + one acid ratio.
3. **Mother liquor recycle**: real plants recycle filtrate to recover
   suspended oxalate; the 1.5 % REE loss is binned to `g_effluent`
   instead (conservative).
4. **Calcination dust loss** (baghouse): ~0.1–0.5 % REE — dropped
   (100 % REE to oxide), mass balance simpler.
5. **Per-element oxide factors**: single 1.17 (spread 1.148–1.208,
   < 4 % — below the model's noise floor).
6. **Electrolysis internals**: per-cell 3 kA cells, anode-block swaps
   every 20 h, fluoride make-up, PFC off-gas, cell voltage drift —
   aggregated into 3 furnace processes (each ≈ 4–5 cells), rate noise,
   and the energy KPI. Anode-effect micro-upsets folded into the
   campaign-rate Tri draw.
7. **Metallothermic route / DyFe line**: Dy rides the didymium stream;
   imported Dy arrives as the Zone-5 additive (the real split: DyFe is
   a magnet-maker's alloy, not a didymium product).
8. **Metal refining** (vacuum re-melt, impurity dressing): didymium
   metal is tapped straight to ingots at η yield.
9. **Oxalic-acid market dynamics** (price, allocation): one mild
   disruption stream; the assignment's delivery-delay experiment
   belongs to Zone 2's sulfuric acid.
10. **Power supply / grid outages**: cell rebuilds carry the failure
    story; a plant-wide power model would couple all zones' failures
    (out of scope).

---

## 5. Sanity checks

1. Conservation per element, exact, at every report (existing assert —
   no new blobs unregistered).
2. Steady-state metal ≈ 0.7–0.95 t/d (± 30 % of 0.82 arithmetic).
3. `g_product` no longer grows monotonically: it must *drain* into Zone 4
   (level oscillates low; blocking the strip only during Zone-4 outages
   ≥ the 15 t cover).
4. Oxide purity ≈ feed purity (no selectivity — check the histogram
   matches Zone 3's product stream).
5. Furnace utilization 75–95 %; rebuild outages dent potline rate by
   1/3 each, visible as metal-rate steps.
6. Upstream zones: SX purity histogram, product/raffinate rates
   distributionally unchanged vs `baseline_zone3_200d.txt`.
7. Determinism: same seed → identical console tail.

---

## 6. Sources

Fetched (kept in `~/Downloads/`, 2026-11-30):

* Vogel, H. & Friedrich, B., "Development and Research Trends of the
  Neodymium Electrolysis — A Literature Review", *Proceedings of EMC
  2015* (13 pp) — the Chinese 3 kA cell indexes, cell life, anode
  practice, anode effect, plant context.
* NETL, "Life Cycle Inventory Data — Unit Process: Rare earth oxide
  formation, v01" (2014, 8 pp) — oxalate precipitation + calcination
  stoichiometry, 1000 °C / 1 h calcine.

Web-verified (snippets, non-interactive search):

* MDPI *Processes* 10(11):2310 (2022) — oxalate precipitation–calcination
  recovery 99.44 %, purity 99.83 %, 80 °C.
* MDPI *Sustainability* 16(16):6984 (2024); *Minerals Eng.* 107352
  (2021); *Heliyon* (2024) — oxalic dosing, pH 0.5–2.5, 95–98.9 %.
* Patent WO2018195642A1 — dirty-liquor acid consumption 121–296 kg/t.
* MP Materials / Aerisus product pages — NdPr oxide ≥ 99.5 % TREO,
  ~75:25.
* MRS *MRS Bulletin* / Springer, "Processing the ores of rare-earth
  elements" (2022) — oxalate route, ~900 °C calcine.
* Kiln vendor pages (Sym, YingYong) — 900 °C rotary calciners, ~1 t/h.
* SpecialElement guide, "From oxide to metal" — magnet alloy ≈ 30 %
  REE / 69 % Fe / 1 % B; DyFe practice.
* Schreiber et al., *Adv. Eng. Mater.* (2020) — MSE LCA, 3 kA cell
  geometry; MDPI *Metals* 12(3):498 — anode-effect mechanism;
  MET 14(4):407 (2024) — Chinese electrolysis review.
* Asian Metal interview (Baotou Pulite) — 3,000 t/yr metals plant.

Repo-internal: `assignment.txt`, `mermaid-explain.md` (Z4 node
archetypes), `zone2-acid-digestion.md` (supply pattern reused),
`zone3-solvent-extraction.md` (feed rates, product spec),
`progress-log.md` §Z4.1 (raw research log).
