# Zone 5: The NdFeB magnet line — alloy, powder, sinter, finishing, scrap loop

This document covers the last step of the chain — turning Zone 4's didymium
metal ingots (`g_metal`) plus imported additives into **sintered NdFeB
magnets** (`MAG_OUT = g_magnets`), with per-stage yield losses and a
scrap-recycle loop back into Zone 4's front. Same three parts as the other
zone docs: reality, the model, the ledger.

> **Research status.** Web research done non-interactively (2026-11-30),
> including the full text of a 4,000 tpa sintered-NdFeB plant design
> (Golden Dragon / GDNM, with the complete equipment list, batch sizes and
> cycle times) and the JOM review "Manufacturing Processes for Permanent
> Magnets" (2022). Tags: **[W]** web-verified, **[M]** literature-typical,
> **[H]**, **design**. Raw log in `progress-log.md` §Z5.1.

---

## 1. What the step is — in one sentence

Melt didymium metal with iron, ferroboron and a dysprosium additive into the
Nd₂Fe₁₄B alloy, strip-cast it to flakes, decrepitate and jet-mill it to
~3 µm powder, press it in a magnetic field, vacuum-sinter and anneal it,
then slice, grind and coat the blocks into finished magnets — losing
20–30 % of the material as swarf along the way, most of which is recycled
back to the chemical front.

This is where the assignment's chain terminates, and where its economics
land: the magnet is the only product anyone buys, and it contains only
~31 % rare earth — so every ton of magnets sold must carry the mining,
digestion and weeks-long separation of ~3 t of ore-basket REE plus the
imported Dy, while the raffinate warehouse (La/Ce) grows at ~5 t per ton
of magnets. The yield ladder (melt → mill → sinter → machining) and the
scrap loop are the zone's own physics: the machining step alone discards
20–30 % of the sintered mass [W], and a real plant sends it back to
leaching [W].

---

## 2. Reality in brief

### 2.1 The route, step by step [W]

```
ingredient batching (NdPr metal, pure iron, ferroboron, Dy, Co, Al …)
   └─> VACUUM INDUCTION MELT + STRIP CASTING      ~1450–1480 °C, Ar
   │     500–1000 kg pours, ~4 h cycle/furnace     (flakes 0.2–0.3 mm)
   ├─> HYDROGEN DECREPITATION (HD)                 H2 absorbs along the
   │     ~1000 kg batches, 14–16 h cycle           Nd-rich phase → flakes
   ├─> JET MILLING (air-flow mill)                to 3–5 µm single-crystal
   │     + powder mixing/batching under N2         powder (N2 protection)
   ├─> MAGNETIC-FIELD PRESSING + ISOSTATIC PRESS   green compacts
   ├─> VACUUM SINTERING                           1030–1050 °C, ~32–35 h
   │     + ANNEAL (heat treatment)                 two-stage, ~14 h
   ├─> MACHINING (slicing, wire cutting, grinding)
   │     20–30 % of the sintered mass becomes swarf
   ├─> SURFACE TREATMENT (Zn/Ni/Cu plating)       often outsourced
   └─> MAGNETIZATION (30–40 kOe pulse) + testing  → MAG_OUT
```

### 2.2 The numbers that matter for the model

| quantity | value | conf. |
|---|---|---|
| alloy REE content (PrNd + Dy) | 28–35 wt % | **[W]** (HGT plant page; MagWeb "~30 % Neo, 66 % Fe") |
| iron / boron | Fe 60–70 %, B 0.8–1.2 % | **[W]** |
| Dy addition | 0–5 wt % by grade; improves high-temperature coercivity; added as Dy metal / DyFe | **[W]** |
| melt + strip-cast cycle | ~4 h per 500–1000 kg furnace (vacuum ~40 min) | **[W]** (GDNM plant) |
| HD cycle | 14–16 h per ~1000 kg | **[W]** |
| sinter + anneal cycle | ~32–35 h + ~14 h per ≤500 kg (intermittent) or 3 t/d (continuous) | **[W]** |
| jet-mill product size | 3–5 µm | **[W]** |
| melting temp | 1450–1480 °C, Ar protection | **[W]** |
| machining swarf | 20–30 % of production scrapped; swarf/sludge is the biggest industrial waste | **[W]** (ICPE-CA; MDPI reviews: "6–73 % industrial scrap") |
| other industrial scrap | furnace slags (melt), ultrafine powder (milling), defective blocks (press/sinter) | **[W]** |
| plant reference | 4,000 tpa: 4 melt furnaces, 10 HD furnaces, 6+17 sinter furnaces, 300 d/y, 24 h/d | **[W]** (GDNM) |
| construction period (ramp-up anchor) | 12 months | **[W]** |
| swarf recycling | leach → REE solution → precipitate → oxide (bypasses separation — the alloy is already didymium) | **[W]** (recycling literature) |

### 2.3 Where the randomness comes from

| source | character |
|---|---|
| ingot supply | Zone 4's furnace taps (~0.4 t batches) + furnace rebuilds |
| additive (Dy) supply | imported metal, episodic lots — availability hazard |
| cycle times | per-campaign draws (melt 4 h, HD/sinter day-scale) |
| failures | vacuum systems, crucibles, pressing/sinter defects |
| machining yield | grade mix / shape complexity — per-lot draw |
| demand | *not* modeled as a constraint — the plant runs to capacity; the assignment's demand-mix question is answered in the write-up from the KPIs (ledger §4) |

---

## 3. The model

Material is the same `T_Mass` blob; **`elem[e]` = contained REE tons;
Fe, B and coating mass ride as `waste` tons** (the zone-4 convention —
Fe/B are not book-keeping objects, they appear when the melt charges them
and leave as swarf/residue). No selectivity anywhere in Zone 5: element
ratios pass through every map; only yields bite.

### 3.1 Objects

| object | count | role |
|---|---|---|
| `AdditiveSupplier` | 1 | imported Dy metal: memoryless lots (5 t, Exp(300 d) gaps) into `g_additives` (registered, now with a source); burn ~16 kg/d — a mild, occasional stockout hazard |
| `AlloyFurnace` | 1 | VIM + strip caster: charge = didymium ingots + Dy additive + Fe/B (waste); melt loss 1.5 % → scrap; failures (crucible/vacuum) |
| `MillPress` | 1 | HD + jet mill + magnetic press (aggregated): 3 % ultrafine loss → scrap |
| `SinterFurnace` | 2 | vacuum sinter + anneal: 2.5 % defective blocks → scrap; failures (vacuum leak) |
| `Machining` | 1 | slicing/grinding/coating: the big yield step, Tri(0.70, 0.76, 0.82) → magnets; the rest is swarf → scrap |
| `ScrapLoop` | 1 | swarf dissolution (leach): returns 95 % of scrap REE as didymium liquor into `g_product` (the zone-4 front — the real short route: the alloy is already didymium, no SX needed); residue (Fe/B + 5 % REE) → pond |
| `g_magnets` | — | MAG_OUT, unbounded (the plant's shipped product) |
| `g_scrap` | — | scrap store (all zone-5 losses; cap 20 t) |

**Books extension:** the additive source *creates* REE tons (imported Dy)
outside the ore chain — the global conservation check becomes
`all_reo_tons() == g_reo_mined + g_reo_imported` (one new global counter,
one changed line in the assert).

### 3.2 The mass maps

**Alloy charge** (at start): ingots `m` (elem) from `g_metal`, plus Dy from
`g_additives`. Alloy mass `A = reo / ALLOY_REE_FRAC`; Fe/B charged as
`waste = A · (1 − ALLOY_REE_FRAC)`:

```
dy_target = ALLOY_DY_FRAC · A            (Dy wanted in the alloy)
dy_in     = m.elem[Dy]                     (the didymium's own ~0.6 %)
dy_add    = max(0, dy_target − dy_in)      (imported Dy deficit)
precondition: g_additives.elem[Dy] ≥ dy_add      (starvation mode 2)
charge: {elem = m.elem + dy_add, waste = Fe/B}
```

**Melt** (at completion, slag yield `s = 0.985` [W furnace slags]):

```
alloy.elem[e] = charge.elem[e] · s        → flake store
alloy.waste   = charge.waste · s          (Fe/B)
scrap  gets the (1−s) slice, elem and waste  → g_scrap
```

**Mill/press** (ultrafine loss 3 % [W]) and **sinter** (defects 2.5 % [W]):
same shape — a proportional split into the next store and `g_scrap`.

**Machining** (yield `y ~ Tri(0.70, 0.76, 0.82)` per lot [W 20–30 %]):

```
magnets.elem[e] = lot.elem[e] · y         → g_magnets (elem + Fe/B waste)
magnets.waste   = lot.waste · y
scrap.elem[e]  += lot.elem[e] · (1 − y)   (swarf: REE + Fe/B together)
scrap.waste    += lot.waste · (1 − y)
```

**Scrap dissolution** (recovery `r ~ Tri(0.93, 0.95, 0.97)` [M]):

```
g_product.elem[e] += scrap.elem[e] · r     (didymium liquor — joins the
                                            zone-4 front; purity ≥ SX
                                            product's, Dy counts as wanted)
g_pond.elem[e]    += scrap.elem[e] · (1−r) (leach residue REE)
g_pond.waste      += scrap.waste           (Fe/B residue)
```

All maps exact-conserving per element; the global assert covers every new
blob (`g_additives` now has a writer, `g_magnets`, `g_scrap` registered).

### 3.3 State machines (the zone-4 pattern, four times + a loop)

`AlloyFurnace` — batch server with an **additive precondition** (like
`Precip`'s reagent gate), plus the `SxStage` failure pattern:

```
IDLE:   ingots = g_metal.reo(); if < MIN (0.3 t): poll
        A = ingots/REE_FRAC; dy_add = …; if additives short: poll
        seize; move ingots (g_metal → wip); g_additives.elem[Dy] -= dy_add
        g_additive_used += dy_add; wip.waste += Fe/B
        rate ~ Tri(2.2, 2.8, 3.4) t alloy/d; dur = A/rate
        tbf ~ Exp(g_alloy_tbf); if tbf < dur: DOWN (ttr ~ LogNorm(1 d))
FINISH: if flake store lacks space: poll (DONE_BLOCKED)
        apply melt map; release; IDLE
```

`MillPress`, `SinterFurnace ×2`, `Machining` — same shape (source store →
wip → timer → DONE_BLOCKED → proportional-split map → next store). The two
sinter furnaces pull from the shared green store (the 3-reduct-furnaces
precedent) and share `P_SINTER`. Machining's `--mach-yield` knob is the
experiment lever for the yield ladder.

`ScrapLoop` — pulls from `g_scrap`, pushes liquor into `g_product`
(cap-clamped — when the product tank is full the loop holds its output and
polls; it competes with the strip for tank space, as a real recycler would
for the precipitation front).

`AdditiveSupplier` — an **(s, Q) inventory policy** (the as-built redesign):
the line starts with one lot on hand (a new plant buys its Dy feedstock
first), and procurement re-orders a 5 t lot whenever the stock falls below
2 t; the order arrives after a memoryless shipping delay (mean 30 d).
At the ~27 kg/d burn a lot is ~185 d of cover, so a stockout needs a
lead ≫ 74 d (≈8 % of orders) — an occasional, bounded stall of the alloy
furnace (the 2011-Dy-crunch story). The first design (raw Exp(300 d)
gaps) starved the whole magnet line for the first 200+ days in a third of
runs — memoryless gaps with mean ≈ cover time spend most of their life
near-empty; a reorder-point policy is how a real plant actually buys a
strategic metal.

### 3.4 Parameters

| param | value | anchor | conf. |
|---|---|---|---|
| ALLOY_REE_FRAC | 0.31 | REE 28–35 wt % | **[W]** |
| ALLOY_DY_FRAC | 0.012 | H/SH-grade magnet; ingots' own Dy covers part | design + **[W]** grade band |
| additive policy | (s=2 t, Q=5 t, lead Exp(30 d)); opening lot | strategic-metal procurement | design |
| alloy campaign (ingots) | 0.3 / 0.6 t | ~1–2 reduct taps | design |
| melt rate | Tri(2.2, 2.8, 3.4) t alloy/d | 500 kg/4 h caster ≈ 3 t/d | **[W]** scale |
| melt loss | 1.5 % → scrap | furnace slags | **[W]** |
| flake store cap | 8 t | ~3 days | design |
| mill rate | Tri(1.8, 2.4, 3.0) t/d | HD 14–16 h/1000 kg + jet mill | **[W]** scale |
| mill loss | 3 % → scrap | ultrafine powder | **[W]** |
| green store cap | 8 t | | design |
| sinter furnaces | 2 × Tri(1.2, 1.6, 2.0) t/d | 500 kg/35 h + anneal ≈ 0.34 t/d×10 real; ours ~2.7 t/d | **[W]** scale |
| sinter loss | 2.5 % → scrap | defective blocks | **[W]** |
| blocks store cap | 8 t | | design |
| machining rate | Tri(1.8, 2.4, 3.2) t/d | line of slicers/grinders | **[M]** |
| machining yield | Tri(0.70, 0.76, 0.82) | 20–30 % scrapped | **[W]** |
| scrap loop rate | Tri(0.6, 1.0, 1.4) t/d | small leach line vs ~0.8 t/d scrap | design |
| scrap leach recovery | Tri(0.93, 0.95, 0.97) | swarf leach recoveries | **[M]** |
| scrap store cap | 20 t | | design |
| additive lot / gap | 5 t / Exp(300 d) | imported Dy metal, ~16 kg/d burn | design || failures | melt Exp(120 d)/LogNorm(1 d); sinter Exp(90 d)/LogNorm(1.5 d) | vacuum/crucible wear | **[M]** |
| CLI | `--dy-frac`, `--mach-yield`, `--no-scrap` | experiment knobs | design |

### 3.5 Engine fit

* Priorities (all below `P_REDUCT` = 3): `P_ADDSUP = 2, P_ALLOY = 1,
  P_MILL = 0, P_SINTER = −1, P_MACH = −2, P_SCRAP = −3` (negative values
  are legal — stage priorities already go negative for N > 48).
* All blocked states poll at `POLL`; DONE_BLOCKED holds campaigns inside
  (the zone-4 pattern). Every zone-5 gate checks BOTH its product store AND
  the scrap store's space for the loss share (as-built fix — see below).
* **As-built fix 1 (the sludge bug):** `mass_move` is proportional — elem
  AND waste move together. The scrap loop originally pushed its liquor to
  `g_product` before ponding the Fe/B residue, so the waste flushed into
  the product tank; the precip then charged that sludge into its reactor
  and its map (which zeroes `elem` but not `waste`) let it accumulate
  there forever, silently throttling campaigns from 1.5 t to 0.3 t while
  the acid book kept charging for the requested tons. Fixed three ways:
  the scrap loop ponds its waste BEFORE the push; the precip zeroes
  `wip.waste` after every map; the acid burn/duration use the ACTUAL moved
  tons. (Found by the Z5.3/Z5.4 gate via a temporary instrumented build.)
* **As-built fix 2 (campaign sizing):** the precip's original 3 t REO
  campaign makes ~11.2 t of cake — nearly the whole 12 t cake store — so
  its discharge gate demanded a near-empty store while calcine waited
  for ≥ 2 t to accumulate: a genuine deadlock once the interleaving went
  wrong. Fixed: campaign 1.0–1.5 t REO (cake ≤ 5.6 t), calcine min 1.0 t.
* **As-built fix 3 (Dy starvation):** see the AdditiveSupplier redesign in
  §3.3 — raw memoryless lots starve the line; the (s, Q) policy with an
  opening lot keeps the hazard bounded.
* **As-built fixes 4–7 (the Z5.5 validation round):** (4) the scrap loop's
  leach map originally ran BEFORE the blocked product-tank push — every
  5-min retry re-applied it, bleeding (1−r) of the remainder to the pond
  until the liquor vanished (recycled ≪ scrap-generated); now a `leached`
  flag makes the map run once and the push retry purely. (5) The calcine's
  8-t campaign ≈ the cake store's whole turnover, slaving the precip's
  discharge to the kiln's batch rhythm (plant throttled to 0.5 t/d);
  campaigns are now 3-t bites. (6) The furnace charge moved
  `take·OXYGEN_FACTOR` total tons but the oxide store weighs
  `reo·(1+OXYGEN_FACTOR)` — campaigns carried only ~46 % of the element
  (half-rate potline); the conversion and the furnace wip cap both fixed
  to (1+OXYGEN_FACTOR). (7) A hard scrap-store cap created a cross-zone
  circular deadlock (scrap full → mill blocked → … → product tank pins →
  scrap loop cannot push → scrap stays full); the yard is now unbounded
  (trucked away) and the loop drains it whenever the product tank has
  room. After these: 5-year run at 1.61 t/d magnets steady-state, scrap
  loop closing, no freeze.
* Stats: `S_ALLOY, S_GREEN, S_BLOCKS, S_MAGNETS, S_SCRAP, S_ADDSTOCK`
  (daily TStats), `ST_MAG_BATCH`, `ST_MAG_YIELD`; facilities per server;
  report lines `add0, alloy0, flake, mill0, green, sint0/1, blocks, mach0,
  scrap0, magnets` + a `z5` KPI line (magnets t and t/d, REE purity, scrap,
  recycled, additive used).
* CSV "D" records gain the magnets series (38 fields).
* Books: `g_reo_imported` added; the assert in `print_report` becomes
  `books == g_reo_mined + g_reo_imported`.
* CLI: `--dy-frac F`, `--mach-yield Y` (mid of a ±0.06 band), `--no-scrap`.

### 3.6 Sanity arithmetic (defaults)

Didymium metal ~0.85 t/d (zone 4) carrying Dy 0.6 % of its REE:

* alloy = 0.85 / 0.31 ≈ **2.74 t/d**; Dy additive ≈ 0.008·2.74 − 0.005 ≈
  **16 kg/d** (≈ one 5 t lot per 10 months — matches the supplier).
* melt 1.5 % + mill 3 % + sinter 2.5 % + machining ~24 % losses ≈ scrap
  **0.75 t/d** alloy-equivalent (0.23 t/d REE);
* magnets = 2.74 × 0.985 × 0.97 × 0.975 × 0.76 ≈ **1.96 t/d** (≈ 600 tpa
  vs the 4,000 tpa reference plant — ours is the ~1/10-scale chain);
* scrap loop returns 0.95 × 0.23 ≈ 0.22 t/d REE to `g_product` — the net
  ingot draw returns to ~0.85 t/d: **the loop closes**;
* zone-5 transit (flake + green + blocks stores, ~0.5 d melt + ~1 d mill +
  ~1.5 d sinter + ~0.8 d machining) ≈ **5–8 d** — a real lot spends 1–2
  weeks in the magnet plant [M]; plant-level, documented in the ledger;
* end-to-end: ore → magnet ≈ zone-3 weeks + zone-4 ~2 weeks + zone-5 ~1
  week — the assignment's "response time is the sum of the zones" story.

---

## 4. Ledger — dropped on purpose

1. **Demand**: the plant runs to capacity; MAG_OUT is an unbounded sink.
   The assignment's demand-mix/profitability question is a write-up
   calculation from the KPIs (magnet rate, co-production ratios), not a
   control loop. A demand-gated magnet store would add a whole new
   feedback system for no experiment the assignment asks for.
2. **Alloy chemistry**: Nd₂Fe₁₄B stoichiometry, phase fractions, Co/Al/Cu/
   Ga/Nb dopants — folded into one REE fraction + Fe/B waste.
3. **Powder metallurgy detail**: HD kinetics, particle-size distribution,
   oxygen control, binder/debind — folded into cycle times and yields.
4. **Grain-boundary diffusion (GBD)** as the Dy-saving alternative route
   (real high-grade practice): our Dy addition is the classical
   melt-alloying route — simpler, and the additive-import story the
   assignment wants.
5. **Coating**: outsourced at the reference plant; its mass/cycle folded
   into machining. Plating chemicals not modeled.
6. **Magnetization/testing**: instantaneous.
7. **Fe/B supply logistics**: pure iron and ferroboron are bulk
   commodities — charged as waste tons without a supplier (unlike Dy,
   which is the strategic one).
8. **Multiple grades/batches**: one alloy composition per run (the Dy
   fraction is a knob, not a per-lot draw).
9. **Continuous vs intermittent furnaces**: both sinter furnaces are the
   intermittent type (the batch-server abstraction).
10. **EOL magnet recycling**: only *internal* scrap recycles (the
    assignment's SCRAP_LOOP); end-of-life magnets never enter the plant.
11. **Short-loop (magnet-to-magnet) recycling**: the alternative to the
    leach route — real plants re-melt clean scrap directly; our loop
    always leaches (conservative, simpler).

---

## 5. Sanity checks

1. Conservation per element exact at every report, now
   `books == g_reo_mined + g_reo_imported`.
2. Steady-state magnets ≈ 1.6–2.2 t/d (± 30 % of 1.96); REE shipped in
   magnets + raffinate growth + effluent/sludge/residue losses ≈ REE mined
   + imported Dy.
3. Scrap loop: `g_scrap` does not grow unboundedly (loop capacity ≥ scrap
   generation); `g_sx_recycled`-style counter for returned REE grows
   ~0.22 t/d.
4. Additive stock cycles 0–10 t with occasional stockouts stalling the
   alloy furnace only.
5. Zone-4 ingot store: no longer pins at cap — the magnet line drains it;
   the whole chain runs without freezing (the Z4.5 caveat resolves).
6. Upstream zones distributionally unchanged vs `baseline_zone4_200d.txt`.
7. Determinism: same seed → byte-identical console tail.

---

## 6. Sources

Fetched (2026-11-30, kept via the fetch tool):

* Golden Dragon New Materials, "How to build a 4,000 tpa sintered NdFeB
  permanent magnet plant" — the equipment list, batch sizes, cycle times
  (melt 4 h, HD 14–16 h, sinter 32–35 h + anneal 14 h), materials and
  flowsheet (also: 12-month construction, 300 d/y operation).
* Jun Cui (Ames / ARPA-E), "Sintering Anisotropic Nd-Fe-B-based Magnets"
  — the route outline (strip casting → HD → jet milling → alignment →
  sintering → cutting/chamfering → coating).

Web-verified (snippets, non-interactive):

* JOM (2022), "Manufacturing Processes for Permanent Magnets: Part I —
  Sintering and Casting" — route, ingredients, reclaimed alloy.
* HGT Advanced Magnets, "Sintered NdFeB Magnets Manufacturing Process
  Flow" — REE 28–35 wt %, Fe 60–70 %, B 0.8–1.2 %, DyFe/Tb as ingredients.
* MagWeb PMAG handbook — "~66 % Fe, 30 % Neo"; Hyab — Nd 35 / Fe 61 /
  B 1.2.
* MDPI *Metals* 13(4):779 (2023), "Technologies of Recycling REEs and
  Iron from NdFeB Scrap" — industrial scrap 6–73 %, waste sources, leach
  routes. *PMC* (2023) machining-wastes characterization; *Chin. Phys. B*
  28(7):077506 (2019) — swarf is the biggest industrial waste.
* JESI (2021) — "20–30 % of produced PM are scrapped".
* MDPI *Metals* 11(9):1434 (2021) — GBD as the Dy-saving route (ledger).
* OSTI / patents — swarf dissolution → REE precipitate routes.
* LCM (600 kg strip-cast furnaces, 1,400 tpa alloy); vacuum-furnace vendor
  cycle-time guides (2–4 h VIM cycles).

Repo-internal: `assignment.txt`, `mermaid-explain.md` (Z5 node archetypes:
CAST_MILL, PRESS_SINT, SCRAP_LOOP, ADDITIVES, Q_INGOT, MAG_OUT),
`zone4-oxides-and-metal.md` (feed rate, ingot store, conventions),
`progress-log.md` §Z5.1.
