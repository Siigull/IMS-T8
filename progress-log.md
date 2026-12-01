# Progress log — Zones 4 & 5 (IMS-T8 rare-earth chain, SIMLIB port)

This file logs every step of the "finish zone 4, then zone 5" work
(Ralph loop `.ralph/finish-zones-4-5.md`): what was done, research
findings, decisions and why, implementation notes, test commands and
their outputs. Zone design docs: `zone4-oxides-and-metal.md`,
`zone5-magnet-line.md`.

## Project understanding (pre-loop, 2026-11-30)

**What the project is.** Czech IMS assignment T8: a discrete-event
simulation (SHO) of a rare-earth metals processing chain — from ore
through concentration, acid digestion, a counter-current solvent
extraction (SX) cascade, oxide production, reduction to metal, down to
sintered NdFeB magnets. Purpose: demonstrate why such a plant responds
slowly (weeks of transit in the cascade, years of ramp-up), why one dead
stage stalls the train both directions, why unwanted co-produced La/Ce
piles up, and what demand composition would make the plant profitable.

**Code layout.** `simlib_main.cpp` (SIMLIB/C++ port) is the live
simulation; `prev_main.cpp` is the obsolete hand-rolled engine;
`main.cpp`+`sim_trace.h`+`viewer.cpp` are the old trace path (not part of
this task). Model time unit: 1 day. Processes poll at `POLL` (5 min) when
blocked. Material = `T_Mass` blobs with `elem[5]` (La, Ce, Pr, Nd, Dy;
contained-element tons) + `waste` tons; global conservation check
`all_reo_tons() == g_reo_mined` at every report.

**Zones 1–3 (done, pre-loop):**
- Z1 mine → haul truck → crusher → conveyor → flotation → concentrate
  (Q_CONC). AR(1) ore grade, fixed bastnäsite basket
  (La .333 / Ce .505 / Pr .040 / Nd .121 / Dy .001), mine throttle.
- Z2 ChemSupplier (weekly 85 t rail cars, S&OP scrum flexes cars/slot) +
  ChemDisruption (renewal, lognormal) + Digest (acid bake+leach, PLS out,
  residue to pond).
- Z3 32-node SX train (scrub 1..12, feed at 13, extract to 32), strip,
  ferries (loaded/barren/recycle), scrub pump, stage failures
  (TBF Exp 45 d / TTR lognorm 24 h), purity gate 0.995 → didymium store
  `g_product`; La/Ce → `g_raffinate`. `g_additives` (imported Dy oxide
  blob) registered but source-less/consumer-less.

**Chain end today:** `g_product` (didymium liquor). Baseline 200-day run
saved to `baseline_zone3_200d.txt` (2.2 s wall). Key steady-state numbers
(day 150→200): product grows ≈ **0.8–1.1 t REO/day** at **99.7 %**
(Pr+Nd+Dy)/REO; raffinate ≈ 8 t REO/day; train inventory ≈ 25–160 t REO
(oscillates); off-spec recycled 62.1 t cumulative. NOTE: the zone-3 doc
predicted 2.3 t/d product; the measured rate is ~1 t/d — zone 4/5 are
sized against the *measured* rate (SX train is the plant bottleneck),
with buffers absorbing the fluctuation.

## Zone 4 — precipitation → calcination → reduction

### Z4.0 Baseline + code understanding (2026-11-30)
- Re-read `simlib_main.cpp` end-to-end (structure, priorities, wiring,
  draw sites, report/stats wiring, CLI flags).
- Saved full baseline console output: `baseline_zone3_200d.txt`
  (`timeout 600 ./simlib_main --end 200`, exit 0, ~2.2 s, conservation
  check passing — no assert at any report).
- Extracted product/raffinate trajectory (see above).

### Z4.1 Research — see `zone4-oxides-and-metal.md` §2 (findings summary appended below when done)

### Z4.1 Research findings — real-world zone 4 (2026-11-30, web via workflow:"none")

All web searches done non-interactively. Full texts fetched and kept:
`~/Downloads/sechsunddreiigpunkt.md` (Vogel & Friedrich, RWTH Aachen,
"Development and Research Trends of the Neodymium Electrolysis",
EMC 2015 — the literature review of the Chinese Nd electrolysis),
`~/Downloads/dfstage1orareearthoxideformation201401.md` (NETL LCI unit
process "Rare earth oxide formation" — oxalate precipitation +
calcination stoichiometry). Key numbers (details + sources in
`zone4-oxides-and-metal.md`):

**Precipitation (oxalic acid route) [W]:**
- Feed = purified didymium liquor after SX (chloride/sulfate).
- Recovery 95–99.4 % (papers); purity of product oxide 99.8 %+.
- Conditions ~80 °C, pH 0.5–2.5; batch tanks, settle + filter press.
- Stoichiometry (NETL): 0.377 kg H2C2O4 per kg NdCl3·6H2O → ≈ 0.94 kg
  anhydrous oxalic acid per kg contained Nd; industrial practice uses
  the dihydrate with excess → ≈ 1.3–1.6 t acid / t REO.
- Dirty liquors (Fe/Al) drive acid up to 121–296 kg/t REO (patent
  WO2018195642A1) — our liquor is clean (post-SX), so the low band.

**Calcination [W]:**
- Oxalate decahydrate → oxide at ~900–1000 °C, ~1 h hold (NETL cites
  1000 °C/1 h; MRS review "≈ 900 °C"; kiln vendors run 900 °C rotary).
- Real rotary kilns ~1 t/h at plant scale; our scale needs ~3 t/day cake.
- Stoichiometry: cake = 2.54 × REE mass (decahydrate, before filter
  moisture); oxide = 1.166 × Nd, 1.208 × Pr, 1.148 × Dy (oxygen mass).
- Didymium oxide spec (MP Materials / Aerisus): ≥ 99.5 % TREO,
  ~75:25 Nd:Pr — matches our model's product split (74.7/24.7).

**Reduction to metal — molten-salt electrolysis (the dominant industrial
route for Nd/Pr/didymium) [W, Vogel review]:**
- Electrolyte NdF3–LiF, ~1030–1050 °C; oxide feed dissolves (~2 wt%,
  solubility ~5 wt%) — feed continuity matters: oxide starvation
  triggers the anode effect (voltage surge, PFC off-gas, process upset).
- Chinese 3 kA cell production indexes: 1.8–2.5 kA, 9–11 V, current
  efficiency 65–78 %; big 10 kA cells 80–88 %; 11–13 kWh/kg Nd.
- Per-cell output 1.7–2.3 t Nd/month = 57–77 kg/day; metal collects as
  liquid in a Mo crucible (denser than electrolyte), tapped from the
  bottom periodically.
- **Nd yield 95 %; oxide consumption 1.25–1.27 kg per kg metal** (theory
  1.166; the rest = sludge losses).
- Cell lifetime ~150 days (rebuild); anode = graphite blocks, exchanged
  in sections every ~20 h without stopping.
- Plant scale: Baotou Pulite 3,000 t/yr metals plant; smelters cluster
  ~6 groups in China.
- Alternative metallothermic (Ca reduction of fluorides) = batch route,
  used for Dy/Tb (DyFe "ferrodysprosium" master alloy for magnets via
  consumable-Fe-cathode electrolysis or Ca-thermic reduction).
- Magnet alloy (for Z5 sizing): ~30 % REE metal / 69 % Fe / 1 % B.

**Model implications (carried to Z4.2 design):**
- Zone 4 = 3 servers (precip, calcine, reduction furnace train) + 2
  stores (cake, oxide) + ingot store + oxalic-acid reagent stream.
- Reduction = electrolysis-train abstraction: furnace = ~4 cells
  aggregated; per-campaign yield draw η ~ Tri(0.88, 0.925, 0.96)
  (metal ÷ element fed; anchored on 95 % yield / 1.26 kg oxide per kg
  metal); REE not reduced → sludge sink (conservation kept exact).
- Failures: cell rebuild TBF Exp(150 d) per furnace, TTR LogNorm(~3 d);
  anode-effect micro-upsets folded into rate noise (ledger).
- Convention: `elem[e]` stays element tons; oxide oxygen, oxalate mass,
  Fe, B ride as `waste` tons (keeps global books exact).

### Z4.2 Architecture doc (2026-11-30)
- Wrote `zone4-oxides-and-metal.md` (reality → model → params → sanity →
  ledger → sources), matching the zone1–3 doc style. Core design:
  3 servers (Precip batch + Calcine batch + 3×ReductFurnace electrolysis
  trains), 2 intermediate stores (cake 12 t, oxide 20 t), ingot store
  (30 t, Zone-5 hook), oxalic-acid reagent stream (lean zone-2 pattern),
  `g_product` capped at 15 t (first back-pressure on the SX product push),
  mass maps exact-conserving with elem = element tons and oxide oxygen /
  oxalate mass riding as `waste`.

### Z4.3 Implementation P1 — supplier + precipitation + calcination (2026-11-30)
- Code: constants block (zone-4 params with provenance), `OxSupplier`,
  `Precip`, `Calcine` classes (digest pattern: reagent precondition,
  DONE_BLOCKED holding, per-campaign draws), priorities 6/5/4, facilities
  F_PRECIP/F_CALCINE, TStats S_OXSILO/S_CAKE/S_OXIDE/S_METAL, report lines
  (oxacid0/prec0/calc0/effl + z4 KPI line), wiring in main(), g_product
  cap, g_effluent/g_slag/g_metal sink blobs registered.
- **Bug 1 (found by gate, fixed):** the oxalic supplier's flex band
  [0.8×burn, 1.25×burn] deadlocked ramp-up — trailing burn is 0 before the
  first campaign, so the deficit-correction `want` (3 t/d) was crushed to
  the 0.28 t/d trickle → 90-day cadence → no acid → no campaigns → burn
  stays 0 (chicken-and-egg). Fix: band = [trickle floor 0.28, string cap
  4.0 t/d] with initial planned_rate = 3 t/d (fill-the-silo first order).
  Note: the zone-2 scrum avoids this because its car-count floor is 1 car,
  not burn-anchored.
- **Bug 2 (found by gate, fixed):** capping `g_product` alone did nothing
  to the train — the strip's unbounded `out` blob became an infinite
  overflow (product piled up INSIDE the strip, train kept separating).
  Fix: `SX_STRIP_OUT_CAP` 1.5 t + DONE_BLOCKED gate on batch completion
  (digest PLS-gate precedent). Zone-3 standalone behavior unchanged (the
  gate never binds when the product tank is unbounded); a slow Zone 4 now
  stalls strip → solvent loop → whole train, with the liquor column
  bypassing uncontacted to the raffinate (zone-3 designed flat-train
  behavior).
- Gate results: build clean; 200-day run exit 0, conservation passing;
  oxide 0 → 20.3 t by ~day 90 (~0.7–1 t/d) at 99.5 % purity; effluent REE
  0.35 t ≈ 2.1 % of 18.6 t precipitated (matches 1−r̄); after the oxide
  cap pins (no reduction consumer yet — Z4.4), the blocking chain engages
  as designed. Determinism verified (identical tails on repeated runs).

### Z4.4 Implementation P2 — reduction furnaces (2026-11-30)
- Code: `ReductFurnace` class (SxStage failure pattern: per-campaign
  Exp(TBF 150 d) hazard, LogNorm(3 d) rebuild, re-work from the held
  charge), η draw Tri(0.88, 0.925, 0.96), sludge sink `g_slag`, ingot
  store `g_metal` (cap 30 t), energy book (kWh), CLI knobs
  (`--reduct N`, `--red-tbf d`, `--red-ttr d`), report lines, stats
  (S_REDDOWN, ST_RED_BATCH, ST_RED_YIELD), CSV D-record extension to
  32 fields (oxide + metal series).
- **Bug 3 (found by gate, fixed):** the precip/calcine DONE_BLOCKED
  gates under-sized the store additions — they counted only the oxalate /
  oxygen waste mass but not the REE mass itself that lands in the store
  (`out.tons()` = elem + waste). Cake gate now
  `reo·r·(1+OXALATE_FACTOR)`, oxide gate `reo·(1+OXYGEN_FACTOR)`.
  Symptom: cake 14.5 t > cap 12 t; after fix 3.2 t ≤ 12.
- Gate results: build clean; `--end 200`: conservation exact, metal
  tracks precipitated×η (yield avg 0.920), purity carried through
  exactly (99.6 % in → 99.6 % out — no selectivity in zone 4),
  energy ≈ 12 kWh/kg metal, failure path exercised (avg 8.2 % DOWN per
  furnace at TBF 20 d/TTR 2 d ≈ analytic 9 %), `--reduct 2/6` clean.

### Z4.5 Validation & calibration (2026-11-30)
- Regenerated old-code baseline at `--end 150` (git stash dance) for a
  fair pre-freeze window comparison:
  - strip batch purity: old 0.9914 ± 0.011 (n=601) vs new 0.9898 ± 0.012
    (n=448) — in family;
  - strip batch size: 0.268 vs 0.264 t; train inventory 108 vs 101 t;
  - product store: old avg 30.5 t (unbounded sink) vs new avg 7.1 t
    (drains into zone 4) ✓ — the intended new behavior;
  - batch count lower in new run because the chain freezes once the
    ingot store (30 t) fills — no Zone-5 consumer yet (by design until
    Zone 5 lands; end-to-end steady-state re-measured at Z5.5).
- Determinism: repeated `--end 150` runs byte-identical.
- Conservation: exact over 150-day and 365-day runs (model assert).
- Conversion KPIs vs doc §3.6: η 0.920 (design 0.925), effluent REE
  2.1 % ≈ (1−r̄), metal/slag = 11.3 ≈ η/(1−η), energy 359 MWh ≈ metal
  31 t × 12 kWh/kg.

## Zone 5 — NdFeB magnet line

### Z5.0 Baseline (2026-11-30)
- `baseline_zone4_200d.txt` saved (build clean, exit 0, conservation
  passing; zone-4 state: oxide 16.9 t @ 99.6 %, ingot store pinned at
  30 t cap with no consumer — expected until Zone 5 lands).

### Z5.1 Research findings — real-world magnet line (2026-11-30)
Non-interactive web research; full text of a 4,000 tpa sintered-NdFeB
plant design fetched (GDNM — equipment list, batch sizes, cycle times).
Key numbers (details + sources in `zone5-magnet-line.md` §2):

**Route [W]:** batching (PrNd metal + pure iron + ferroboron + Dy + Co/Al)
→ vacuum induction melt + strip casting (1450–1480 °C, Ar; 500–1000 kg
pours, ~4 h cycle) → hydrogen decrepitation (1000 kg, 14–16 h) → jet
milling to 3–5 µm under N2 → magnetic-field press + isostatic press →
vacuum sinter (1030–1050 °C, 32–35 h) + two-stage anneal (~14 h) →
machining (slicing/wire-cut/grinding) → plating (often outsourced) →
pulse magnetization (30–40 kOe).

**Composition [W]:** REE 28–35 wt % (PrNd), Fe 60–70 %, B 0.8–1.2 %,
Dy 0–5 % by grade (coercivity for >120 °C service).

**Yields & scrap [W]:** machining swarf = 20–30 % of production (the
biggest industrial waste); furnace slags (melt), ultrafine powder (mill),
defective blocks (press/sinter) also recycle; swarf route = leach →
REE precipitate → oxide (bypasses separation — the alloy is already
didymium).

**Plant anchors [W]:** 4,000 tpa = 4 melt + 10 HD + 23 sinter furnaces,
300 d/y, 24 h/d, 12-month build. Our ~1/10-scale chain (2.7 t/d alloy)
maps to 1 melt caster + 1 HD/mill line + 2 sinter furnaces.

### Z5.2 Architecture doc (2026-11-30)
- `zone5-magnet-line.md` written. Objects: AdditiveSupplier (Dy metal,
  5 t lots, Exp(300 d) — mild hazard), AlloyFurnace (VIM + strip cast,
  additive precondition, melt loss 1.5 % → scrap), MillPress (HD + jet
  mill + press, 3 % loss), SinterFurnace ×2 (2.5 % defects, vacuum
  failures), Machining (yield Tri(0.70, 0.76, 0.82) — the swarf step),
  ScrapLoop (leach: 95 % of scrap REE → g_product liquor, residue →
  pond), g_magnets (MAG_OUT), g_scrap. Books extended:
  `g_reo_imported` (imported Dy) added to the conservation assert.
  Fe/B ride as waste tons. Sanity: magnets ≈ 1.96 t/d at 0.85 t/d
  ingots; scrap loop returns 0.22 t/d REE → net ingot draw 0.85 t/d
  (loop closes).

### Z5.3 + Z5.4 Implementation — the full magnet line (2026-11-30)
- Code: AdditiveSupplier, AlloyFurnace (VIM+strip cast: ingots + Dy
  additive + Fe/B waste; 1.5 % melt loss; crucible/vacuum failures),
  MillPress (HD + jet mill + press, 3 % ultrafine loss), SinterFurnace ×2
  (2.5 % defects, vacuum-leak failures), Machining (yield
  Tri(0.70, 0.76, 0.82) — swarf), ScrapLoop (leach: 95 % of scrap REE →
  g_product liquor, residue → pond), g_magnets (MAG_OUT) + g_scrap +
  g_blocks; books extended with `g_reo_imported` (conservation assert now
  `books == mined + imported`); report lines + z5 KPI; 6 TStats + 2 Stats;
  CSV D records 38 fields; CLI --dy-frac/--mach-yield/--no-scrap.
- **Bug 4 (deadlock, gate-found):** precip campaign 3 t REO → 11.2 t cake
  ≈ the whole 12 t store → the discharge gate demanded a near-empty store
  while calcine waited for ≥ 2 t → wedge. Fix: campaign 1.0/1.5 t REO,
  calcine min 1.0 t (anti-deadlock rule: a campaign's output must always
  fit the store with slack, and the consumer's min must sit below one
  campaign's residue).
- **Bug 5 (sludge — the big one):** mass_move is proportional, so the
  scrap loop's push (before ponding its Fe/B waste) flushed waste into
  g_product; the precip charged it into its reactor, and the precip map
  (zeroes elem, never waste) let the sludge accumulate there forever —
  campaigns silently shrank to 0.3 t while the acid book charged for the
  REQUESTED tons (3.8× inflated burn). Diagnosed with a temporary
  instrumented build (debug charge/moved/wip lines). Fixes: pond-before-
  push in ScrapLoop; zero wip.waste in the precip map; acid burn and
  campaign duration on the ACTUAL moved tons.
- **Bug 6 (Dy starvation):** Exp(300 d) additive gaps → no lots in the
  first 200 d in ~1/3 of runs; and the ingots' Dy share (~2.5 % — the SX
  train concentrates Dy) sat just under the 0.8 %-of-alloy target, so a
  tiny top-up was always needed and never arrived → the magnet line
  froze. Fix: (s,Q) reorder policy (s = 2 t, Q = 5 t, memoryless lead
  30 d, one opening lot) + ALLOY_DY_FRAC 0.012 (H/SH grade; top-up
  ~27 kg/d). A stockout now needs a lead ≫ 74 d (~8 % of orders) — the
  bounded 2011-Dy-crunch story.
- Also: --mach-yield called val() twice (ate two argv) — fixed.
- Gate evidence: build clean; 200-day run exit 0 with conservation
  passing; end-to-end flow verified by instrumented totals: strip
  521 batches (126.5 t incl. 53.3 t off-spec recycle → 73 t net),
  precipitated 60 t REO with acid/REO = 1.45 exactly (design), metal
  39.7 t (metal/slag = η/(1−η) ✓), magnets 87.6 t by day 150 /
  143.4 t by day 200 (~1.1 t/d tail, feed-limited by the SX train),
  machining yield mean 0.760; scrap loop 2.5 t REE recycled by day 100;
  determinism byte-identical; all experiment flags run clean.

### Z5.5 Full-chain validation (2026-11-30)
The validation run itself found four more bugs — each fixed, then re-run:

- **Bug 7 (retry-bleed):** the scrap loop's leach map ran BEFORE the
  blocked product-tank push, so every 5-minute retry re-applied the map —
  each retry bled another (1−r) of the remaining liquor into the pond
  until it vanished (recycled 27 t vs ~250 t scrap generated). Fix: a
  `leached` flag — the map runs once; only the push retries.
- **Bug 8 (calcine batch rhythm):** the calcine's 8-t campaign ≈ the cake
  store's whole turnover, so the precip's discharge gate only opened once
  per calcine cycle — the whole zone-4 front slaved to a 2.6-day rhythm
  (plant throttled to 0.5 t/d). Fix: 3-t bites (a kiln drains its feed
  bin continuously).
- **Bug 9 (oxide-charge conversion, ×2):** the furnace charge moved
  take·OXYGEN_FACTOR total tons, but the oxide store weighs
  reo·(1+OXYGEN_FACTOR) — each campaign carried only ~46 % of the
  intended element (half-rate potline); and the furnace wip cap
  (MAX×1.25) also clamped the total-ton charge. Both fixed to
  (1+OXYGEN_FACTOR).
- **Bug 10 (cross-zone circular deadlock):** a hard scrap-store cap made
  the plant wedge at day ~1500: scrap full → mill blocked → flake pins →
  alloy blocked → ingots pin → furnaces blocked → oxide pins → calcine
  blocked → cake pins → precip blocked → product tank pins → scrap loop
  cannot push → scrap stays full. Every other buffer drains when fed;
  the scrap cap was the only permanent block. Fix: the scrap yard is
  unbounded (trucked away when full); the loop drains it whenever the
  product tank has room.
- Also: precip re-sized to Tri(1.0, 1.5, 2.0) t/d (headroom for the
  recycle return), and `--no-scrap` now dumps at r=0 (pond) instead of
  freezing the line on a full shed.

**Final 5-year run (default horizon):** 25.6 s wall, exit 0, REO
conservation (mined + imported Dy) exact at every report, byte-identical
on repeat. KPIs: magnets **2915 t** (1.60 t/d average; steady 1.61 t/d
after a ~2-year ramp) at 99.7 % REE purity; SX strip purity mean 0.9951
(4 648 batches); reduction yield 0.9215 (1 820 campaigns); machining
yield 0.7606 (2 311 lots); scrap loop recycled 358 t REE (store avg
2.6 t — keeping up); Dy additive stock cycling 2–7 t (avg 4.2,
18.9 t consumed over 5 yr); raffinate warehouse 19.8 kt REE (~10.8 t/d —
the unwanted co-production, incl. bypass losses during train stalls);
product tank avg 3.6 t; ingot store avg 6.9 t. Failure activity: SX
stages DOWN avg 0.13, reduction furnaces DOWN avg 0.038.

### Z5.6 Final close-out (2026-11-30)
- Zone-5 doc updated with the Z5.5 fixes; all checklist items [x] with
  evidence; final verification command recorded in the task file.
- The chain is complete end-to-end: ore → concentrate → acid digest →
  SX cascade → oxalate/calcine → electrolytic reduction → NdFeB alloy →
  powder/press/sinter → machining → magnets, with reagent streams
  (H2SO4, oxalic acid, imported Dy), failures at every level, the
  scrap-recycle loop, and full per-element mass conservation including
  imports.

## Refactor: the loose globals (2026-12-01)

User request: get rid of the block of `g_*` globals; anything not
runtime-changeable should be constexpr. The listed globals mixed three
different things, now separated:

1. **CLI experiment knobs → one `T_Config` struct** (fields sx_n, sx_feed,
   sx_purity_target, sx_kill_stage/at/repair, sx_tbf_d, sx_ttr_h,
   sx_recycle_on, reduct_n, red_tbf_d, red_ttr_d, alloy_dy_frac,
   mach_yield_min/max, scrap_loop_on). Filled once in `main()` from argv,
   then **const for the whole run**: every process that needs a knob
   holds a `const T_Config&` (SxStage, SxStrip, StageKiller,
   ReductFurnace, AlloyFurnace, Machining, ScrapLoop, Reporter,
   DailySampler, print_report, sx_train_inventory). They cannot be
   constexpr — they are CLI values — but they are read-only by
   construction, which is the same guarantee expressed the right way.
2. **Cross-process bookkeeping counters → members of their owning
   process**, reached through the wired pointers the model already uses:
   Miner::reo_mined, AdditiveSupplier::reo_imported (the conservation
   assert's two books), Digest::burned (scrum reads via `dig` pointer),
   ChemSupplier::disrupted_until (disruption writes via `src` pointer),
   OxSupplier::burned (precip writes), SxStrip::recycled,
   ReductFurnace::kwh (per furnace — the report sums the potline),
   AlloyFurnace::additive_used, ScrapLoop::recycled.
3. **Run-once values → main() locals**: seed, end_days, csv path + the
   FILE* (passed to SxStrip/DailySampler constructors). `g_csv_day` was
   dead code — deleted.

Deliberately unchanged (SIMLIB framework constraints or the established
wiring pattern, not in the requested list): `g_rng` (required — the
`SetBaseRandomGenerator` C callback needs a free function), `g_blobs` +
`register_blob` (the conservation registry), the process wiring pointers
(g_miner … g_scraploop, g_mixer[], g_furnace[], …) and the shared
store/sink blobs (g_dam … g_blocks) — genuinely shared state wired in
`main()`, and the SIMLIB statistics objects (static by design).

**Verification (behavior must be untouched — pure reorganization):**
build clean under -Wall; byte-identical console output vs the
pre-refactor binary at the same seed for: default 200 d, the kill-stage
experiment (--kill-stage 16 --kill-at 40 --repair-at 70 --no-recycle),
the flag combo (--reduct 5 --red-tbf 25 --mach-yield 0.88 --dy-frac
0.02), the CSV output, and the full 5-year default run. Two typos made
and caught during the edit (a `%.6f` format slip, a double `val()` argv
consumption earlier fixed) — no behavioral drift remains.

## Refactor 2: startup links instead of global-name lookups (2026-12-01)

User request (restoring the old engine's design principle — nodes were
linked at startup, the global arena was pure storage and the tick never
did id lookups): business logic must not reach for blob globals by name.

Every process that touched an arena blob now holds `T_Mass*` link members,
assigned in `main()` at startup:

- Flotation::tailings (g_dam), Digest::residue (g_pond)
- SxStage: tank-array bases + raffinate sink now constructor params
  (`SxStage(i, cfg, liq, spg, raff)`) — a second train passes its own
  arrays, nothing else changes
- SxStrip::product / recycle_hold (was g_product / g_ferry_recycle->hold)
- Precip::feed_tank / effluent / ox (g_product, g_effluent, g_oxsup)
- ReductFurnace::oxide_src / metal_store / slag
- AdditiveSupplier::stock (g_additives)
- AlloyFurnace::ingots / dy_stock / scrap; MillPress::scrap;
  SinterFurnace::src / blocks / scrap; Machining::src / magnets / scrap
- ScrapLoop::src / product / residue

The arena declarations carry the rule as a comment; the report/sampler
(the viewer) still walk it by name, as the old engine's report did.
What this buys: a second SX train (or potline, or magnet line) is now a
wiring decision in `main()` — create another set of blobs and instances,
link them the same way; no renames, no class surgery.

**Verification (must be behavior-neutral):** build clean under -Wall;
byte-identical console output vs the pre-change binary for the default
200 d run, the kill-stage experiment, the flag combo (--reduct 5
--red-tbf 25 --mach-yield 0.88 --dy-frac 0.02), the full 5-year default
run, and the CSV output. One wiring-order slip caught during the edit
(recycle_hold assigned before the ferry existed) — fixed before it ever
ran.

## Fix pass on the user's zone-3 refactor (2026-12-01)

The user's refactor kept (all retained): T_Mass auto-registration in its
constructor (register_blob is gone), full constructor injection for every
process (HaulTruck, ChemPipe, Flotation, Digest, ChemScrum, ChemDisruption,
SxFerry, SxStrip, ScrubPump, SxStage), heap-allocated stage tanks in
vectors, the train built as a wiring CHAIN in main (liq_in/liq_out/
spg_in/spg_out threading — a second train is now pure wiring), and the
zone-sectioned main(). The split types (T_Mass_Liquor with a dead `liq`
field, T_Mass_Sponge with no elem[], the T_Blob variant, the
SxBlobConverter polling process) were replaced per the agreed plan:

- `typedef T_Mass T_Liquor; typedef T_Mass T_Sponge;` — clarity aliases;
  the phases are ROLES: a liquor's aqueous carrier and a sponge's solvent
  (plus impurities riding it) both live in `waste`, exactly as before.
  Stage tanks, the strip's phase stocks, the pump hold, and g_raffinate
  use the alias names; machinery (mass_move, sx_exchange) stays T_Mass.
- SxBlobConverter deleted — the PLS belt pushes straight into stage F's
  tank again (a polling converter would have quantized arrivals into
  5-min steps and shifted the RNG stream).
- Wiring fixes: stage 1's liquor tank got its special ONE-pulse cap back
  (SX_SCRUB_SLUG — load-bearing for the surge-relief dynamics); the
  off-spec recycle ferry re-enters at stage F (the feed stage), not stage
  N; the solvent seeding (one slug per sponge tank, doubled on the
  extraction side) restored via `waste`.
- Report/sampler/sx_train_inventory follow the vectors (g_liq[s]->tons()).
- One bug of my own during the fix: spg_first was never captured in the
  chain loop — the loaded ferry dereferenced null and the run segfaulted
  instantly; caught by the very first gate run.

**Verification:** build clean under -Wall; byte-identical console output
vs the pre-refactor binary for the default 200 d run, the kill-stage
experiment, the flag combo (--reduct 5 --red-tbf 25 --mach-yield 0.88
--dy-frac 0.02), the full 5-year default run, and the CSV.
