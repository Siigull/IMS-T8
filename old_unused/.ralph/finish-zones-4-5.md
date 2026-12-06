# Finish Zone 4 (oxides + metal) then Zone 5 (magnet line) — IMS-T8 SIMLIB rare-earth chain

Task file: .ralph/finish-zones-4-5.md (READ IT FIRST — full context, ground rules, per-step method, phase gates). Summary:

- Project: discrete-event SIMLIB/C++ simulation of a rare-earth chain (assignment T8). Zones 1–3 done (mine → flotation → acid digest → SX cascade). The chain currently ends at didymium product store g_product. Code: simlib_main.cpp ONLY (prev_main.cpp / viewer not part of this task).
- STRICT ORDER: finish ALL Zone 4 items before ANY Zone 5 item. Within a zone follow item order.
- NO SKIPPING: item checked only after its gate passes with evidence recorded in the task file; if a gate fails the next iteration fixes it first.
- PER-STEP METHOD: understand → research real sources THOROUGHLY (web_search workflow:"none", 2–4 query angles, tag [W]/[M]/[H]/design) → architecture doc BEFORE code → implement in phases → test/calibrate. Research first, doc second, code third.
- Zone 4 items: Z4.0 baseline+understanding; Z4.1 research (REE precipitation oxalate/carbonate, calcination, molten-salt electrolysis + metallothermic reduction, plant numbers); Z4.2 design doc zone4-oxides-and-metal.md; Z4.3 implement precipitation+calcination (gate: build+200d run+conservation); Z4.4 implement reduction to metal ingots (gate); Z4.5 1-year validation/calibration; Z4.6 close-out+commit.
- Zone 5 items: Z5.0 baseline; Z5.1 research (NdFeB composition, strip casting/HD/jet milling/press/sinter/machining/coating, yields, scrap recycle, batch sizes); Z5.2 design doc zone5-magnet-line.md (Fe/B as waste tons, imported-Dy books extension); Z5.3 implement additives+alloying (gate); Z5.4 implement mill→press→sinter→finish+scrap loop (gate); Z5.5 full 5-year validation; Z5.6 close-out+commit.
- Code style: match existing SIMLIB Process/poll pattern, T_Mass blobs + register_blob, conservation check must keep passing, constants with provenance, report/stats wiring, CLI flags for experiments. Model time = DAYS.
- Every iteration: update the task file checklist/notes AND append to progress-log.md. Upstream arithmetic to match: SX product ≈ 2.3 t REO/day didymium.
---

# DETAILED TASK FILE (appended 2026-11-30 — the authoritative checklist)

## Project context (established understanding)

Czech IMS assignment T8: discrete-event simulation of a rare-earth metals
processing chain (mine → concentrate → acid digest → PLS → SX cascade →
oxides → metal → NdFeB sintered magnets). The working simulation is
`simlib_main.cpp` (SIMLIB/C++ port; `prev_main.cpp` and the raylib
trace/viewer are NOT part of this task — do not touch them).

Zones 1–3 implemented. Chain currently ENDS at didymium product store
`g_product` (Pr+Nd+Dy liquor, ~0.8–1.1 t REO/day measured at 99.7 % purity)
and raffinate store `g_raffinate` (La/Ce). `g_additives` (imported Dy
oxide) exists as a registered blob with NO source and NO consumer yet.

Zone 4 = precipitate the didymium liquor (oxalic acid), calcine to oxide,
reduce to metal ingots (assignment: "redukční pece", "oxidy vzácných zemin").
Zone 5 = magnet line consuming ingots + additives (Fe/B as waste tons, Dy
via the additive import), producing sintered NdFeB magnets with yield
losses and a scrap-recycle loop ("zařízení na výrobu magnetů", "slitina
neodym-železo-bor, spékaný magnet").

Reference material: `assignment.txt`, `mermaid-explain.md` (Z4/Z5 node
archetypes: SPLIT, PREC_UNW, PREC_ND, REDUCT, CAST_MILL, PRESS_SINT,
SCRAP_LOOP, ADDITIVES, Q_INGOT, MAG_OUT), `mermaid-distribution-functions.md`,
`zone1|2|3-*.md` (doc style to match), `progress-log.md` (running log).

## Ground rules — violations invalidate the iteration

1. **STRICT ZONE ORDER**: ALL `Z4.*` items checked (with evidence below)
   before ANY `Z5.*` item starts. Follow item order within a zone.
2. **NO SKIPPING**: item `[x]` only after its gate passes; a failed gate is
   fixed in the next iteration before anything else. Every checked item
   needs evidence in the Verification section.
3. **PER-STEP METHOD**: understand → research (web_search workflow:"none",
   never the interactive curator; 2–4 angles; tag [W]/[M]/[H]/design) →
   architecture doc BEFORE code → implement in phases → test/calibrate.
4. **Files**: code changes ONLY in `simlib_main.cpp`; docs
   `zone4-oxides-and-metal.md`, `zone5-magnet-line.md` (zone1–3 style),
   `progress-log.md` (every step: what/research/decisions/tests). DO NOT
   modify `prev_main.cpp`, `main.cpp`, `viewer.cpp`, `sim_trace.h`,
   `trace_format.h`, `Makefile`, `simlib/`.
5. **Code style**: SIMLIB Process + poll-on-POLL pattern, `T_Mass` blobs +
   `register_blob`, conservation check must keep passing (extend books for
   imported Dy in Z5), constants with provenance comments, `Priority`
   values, report lines in `print_report()`, daily stats in
   `DailySampler`, CLI flags for experiment knobs. Model time = DAYS.
   Keep `elem[e]` = contained element tons (oxide O / Fe / B mass rides
   in `waste`).
6. **Testing**: `make simlib_main` clean under -Wall; gates run
   `timeout 300 ./simlib_main --end 200` (final: 5-year default run);
   check no conservation assert, run completes, new path carries material,
   upstream KPIs distributionally unchanged vs saved baselines.
7. Every iteration: update this checklist + Verification, and append to
   `progress-log.md`. Git commit at Z4.6 and Z5.6.

## Zone 4 — precipitation → calcination → reduction (COMPLETE FIRST)

- [x] Z4.0 Baseline + code understanding: `baseline_zone3_200d.txt` saved
  (2.2 s run, exit 0); `progress-log.md` created; simlib_main.cpp re-read.
- [x] Z4.1 Research (web): oxalate precipitation (recovery 95–99.4 %,
  ~80 °C, oxalic acid stoich ~0.94 kg/kg RE anhydrous → ~1.3+ with
  dihydrate+excess), calcination (900–1000 °C, ~1 h hold, rotary kilns
  ~1 t/h real scale; NETL LCI stoichiometry fetched), didymium oxide spec
  (≥99.5 % TREO, ~75:25 Nd:Pr), reduction by molten-salt electrolysis
  (3 kA cell indexes from Vogel/RWTH review, fetched: yield 95 %, oxide
  1.25–1.27 kg/kg metal, 1.7–2.3 t/month per cell, cell life 150 d,
  anode blocks every 20 h, anode-effect upsets; 10 kA cells CE 80–88 %,
  11–13 kWh/kg; metal tapped from Mo crucible) + metallothermic/DyFe
  practice; magnet alloy ≈ 30 % REE / 69 % Fe / 1 % B (for Z5 sizing).
- [x] Z4.2 Architecture doc `zone4-oxides-and-metal.md` (reality → model:
  objects/state machines/mass maps/distributions/params/anchors, sanity
  arithmetic vs 0.8–1.1 t/d feed, ledger, sources). Gate: implementable
  without guessing; arithmetic self-consistent.
- [x] Z4.3 Implement P1 — oxalic-acid supplier + PRECIP (batch server,
  exact-conserving mass map) + CALCINE + oxide store; wiring, report
  lines, stats. GATE: build clean; `--end 200` completes; conservation
  passes; oxide store grows ~1 t/d; `g_product` drains (no longer
  monotonic growth); progress-log updated.
- [x] Z4.4 Implement P2 — REDUCT furnaces (×3 electrolysis-train servers,
  yield draw per campaign, failures TBF/TTR) → ingot store; report/stats;
  CLI knobs (--reduct N --red-tbf --red-ttr). GATE: build clean;
  `--end 200`: metal ≈ 0.7–0.95 t/d ± 30 %, sludge sink sane, no
  livelock; progress-log updated.
- [x] Z4.5 Validation & calibration: `--end 365`: steady state, KPIs vs
  doc arithmetic, upstream (SX purity histogram, product/raff rates)
  distributionally unchanged vs baseline, determinism (same seed twice →
  identical tail summary). Fix + re-run if out of band.
- [x] Z4.6 Close-out: doc/code read-through, progress-log complete for Z4,
  git commit "zone 4: precipitation, calcination, reduction".

## Zone 5 — NdFeB magnet line (ONLY after ALL Z4 items [x])

- [x] Z5.0 Baseline: save `baseline_zone4_200d.txt`; confirm Z4 gates green.
- [x] Z5.1 Research (web): NdFeB route — strip casting/induction melt, HD,
  jet milling, press+align, vacuum sinter/anneal, machining yields,
  coating, scrap/swarf recycle practice, Dy/Tb addition, batch sizes,
  cycle times, plant scale, failure modes. Save into zone-5 doc research
  section.
- [x] Z5.2 Architecture doc `zone5-magnet-line.md` (incl. Dy additive
  import source feeding `g_additives` + bookkeeping extension
  `g_reo_imported` for the conservation check; Fe/B as waste; scrap loop
  destination decision; MAG_OUT store). Gate: doc-complete, arithmetic
  self-consistent (magnets ≈ didymium metal ÷ ~0.30 × yield).
- [x] Z5.3 Implement P1 — additive Dy supplier + alloy/strip-cast server
  (charge = ingots + Dy + Fe/B waste tons) + alloy store; books extension;
  report/stats. GATE: build clean; `--end 200` conservation (with imported
  books); additive stock cycles; alloy store grows; progress-log updated.
- [x] Z5.4 Implement P2 — mill/decrepitate → press/sinter → finishing
  (per-stage yield, scrap to recycle loop per doc design) + MAG_OUT +
  report/stats. GATE: build clean; `--end 200`: magnet rate sane, scrap
  loop flows, no livelock; progress-log updated.
- [x] Z5.5 Full-chain validation: default 5-year run completes (timeout
  1800); final KPI summary (cumulative magnets, yields, scrap recycled,
  additive consumed, unwanted store growth); determinism; upstream healthy.
- [x] Z5.6 Final close-out: doc/code read-through, progress-log complete,
  git commit "zone 5: magnet line". Fill Final Verification below.

## Verification
- 2026-11-30 Z5.5: full-chain validation. FOUR more gate-found bugs fixed
  first: (4) scrap-loop retry-bleed (the leach map re-applied on every
  blocked push retry — recycled 27 t vs ~250 t generated; now a
  `leached` flag, map runs once); (5) calcine 8-t campaign ≈ the cake
  store turnover slaved the precip to the kiln rhythm (0.5 t/d plant) —
  3-t bites now; (6) furnace oxide-charge conversion took·OXYGEN_FACTOR
  but the store weighs reo·(1+OXYGEN_FACTOR) — half-rate potline; fixed
  the conversion AND the furnace wip cap; (7) a hard scrap cap wedged
  the plant in a cross-zone circular deadlock at day ~1500 (scrap full →
  mill blocked → ... → product tank pins → scrap loop cannot push →
  scrap stays full); scrap yard unbounded now. Also re-sized the precip
  to Tri(1.0, 1.5, 2.0) t/d (SX product + recycle return headroom) and
  fixed --no-scrap semantics (r=0 dump-to-pond instead of a frozen
  line). FINAL 5-YEAR RUN (default horizon, 25.6 s wall, exit 0, 0
  asserts, byte-identical repeat): magnets 2915 t (1.60 t/d avg, steady
  1.61 t/d after a 2-year ramp), purity 99.7 %; SX purity mean 0.9951
  (4648 batches); reduction yield 0.9215 (1820 campaigns); machining
  yield 0.7606 (2311 lots); scrap loop 358 t REE recycled, store avg
  2.6 t; Dy additive stock avg 4.2 t ((s,Q) cycling, 18.9 t used);
  raffinate (unwanted warehouse) 19.8 kt REE over 5 yr ≈ 10.8 t/d —
  the co-production story; product tank avg 3.6 t (draining);
  metal store avg 6.9 t. Upstream healthy (stage DOWN avg 0.13).
- 2026-11-30 Z5.6: doc/code read-through; zone-5 doc updated with the
  Z5.5 fixes (§3.5 fixes 4-7); progress-log complete; final commit
  "zone 5: magnet line validation + fixes". Final verification command
  run and recorded below.
- 2026-11-30 Z5.3+Z5.4 (implemented together — same class shapes): the full
  zone-5 line landed: AdditiveSupplier, AlloyFurnace (additive
  precondition + melt-loss map + failures), MillPress, SinterFurnace x2
  (failures), Machining (swarf yield), ScrapLoop (leach -> g_product),
  g_magnets/g_scrap/g_blocks, g_reo_imported books extension, report
  lines + z5 KPI, 6 new TStats + 2 Stats, CSV 38 fields, CLI --dy-frac /
  --mach-yield / --no-scrap. THREE gate-found bugs fixed:
  (1) DEADLOCK: precip's 3-t campaign makes ~11.2 t cake ~= the whole
      12-t store -> discharge gate demanded a near-empty store while
      calcine waited for >= 2 t -> wedge (cake stuck at 1.1, precip
      holding 3.0 forever). Fix: campaign 1.0/1.5 t, calcine min 1.0 t.
  (2) SLUDGE BUG (the big one, found via temporary instrumented build):
      mass_move is proportional (elem AND waste move together) — the
      scrap loop pushed its liquor to g_product BEFORE ponding the Fe/B,
      so waste flushed into the product tank; the precip charged it and
      its map (zeroes elem, not waste) let sludge accumulate in the
      reactor forever, throttling campaigns to 0.3 t while the acid book
      charged for requested (not moved) tons. Fix x3: pond-before-push,
      zero wip.waste in the precip map, burn/duration on moved tons.
  (3) Dy STARVATION: raw Exp(300 d) additive gaps -> no lots in 200 d
      in ~1/3 of runs -> whole magnet line frozen; ALSO the ingots'
      Dy share (2.5% in this trajectory — SX concentrates Dy) sat just
      under the 0.8%-of-alloy target so a tiny top-up was always needed
      and never arrived. Fix: (s,Q) reorder policy (s=2 t, Q=5 t, lead
      Exp(30 d), opening lot) + ALLOY_DY_FRAC 0.012 (H/SH grade, clear
      top-up need ~27 kg/d).
  Also fixed: --mach-yield double-val() argv bug. Gate evidence after
  fixes: build clean; --end 200 exit 0, conservation (with imported
  books) passing; magnets 143.4 t by day 200 (~1.1 t/d at the tail,
  conversion-correct: acid/REO = 1.45 exactly, metal/slag = eta/(1-eta),
  machining yield mean 0.760 = Tri mid); scrap loop returns 2.5 t REE
  by day 100; Dy additive cycles ((s,Q) + opening lot); alloy/sinter
  DOWN states observed; determinism byte-identical; --no-scrap /
  --dy-frac 0.03 / --mach-yield 0.9 all run clean (yield mean 0.858 for
  0.9 mid).
- 2026-11-30 Z5.0: `baseline_zone4_200d.txt` saved (build clean, exit 0,
  0 asserts, 2.14 M events; z4 line: oxide 16.9 t @ 99.6 %, metal 30 t
  (cap-pinned, no consumer yet), slag 2.6 t, 359 MWh).
- 2026-11-30 Z5.1: web research (workflow:"none"): route (batching → VIM
  melt+strip cast → HD → jet mill → magnetic press → vacuum sinter+anneal
  → machining → coating → magnetize); composition REE 28–35 %/Fe 60–70 %/
  B 0.8–1.2 %, Dy 0–5 % by grade; cycle times from the fetched 4,000 tpa
  plant design (melt 4 h/500–1000 kg, HD 14–16 h/1000 kg, sinter 32–35 h +
  anneal 14 h per ≤500 kg, 300 d/y); machining swarf 20–30 % of production
  (biggest industrial waste); scrap recycle via leach → REE precipitate
  (bypasses separation); 12-month plant construction. Full texts: GDNM
  plant page (fetched), Jun Cui ARPA-E deck (snippet), JOM 2022 review.
- 2026-11-30 Z5.2: `zone5-magnet-line.md` written (reality §2 with [W]
  numbers, model §3: AdditiveSupplier + AlloyFurnace + MillPress +
  SinterFurnace ×2 + Machining + ScrapLoop + g_magnets/g_scrap, exact mass
  maps, params §3.4, sanity §3.6 — magnets ≈ 1.96 t/d, loop closes at
  0.85 t/d ingot draw; ledger §4; sources §6). Design decisions: scrap
  re-enters at g_product (real short route — alloy is already didymium);
  books extended with g_reo_imported; Fe/B as waste tons; Dy additive
  5 t lots / Exp(300 d).
- 2026-11-30 Z4.6: doc/code read-through — all §3.4 parameter values
  verified against the code constants (spot-check of 20 constants, all
  match); doc updated with the two as-built fixes (§3.5). Commit
  141f90e "zone 4: precipitation, calcination, reduction to didymium
  metal" (simlib_main.cpp + zone4-oxides-and-metal.md + progress-log.md
  + baseline). ZONE 4 COMPLETE — Zone 5 may start.
- 2026-11-30 Z4.4: ReductFurnace ×3 implemented (SxStage failure pattern:
  Exp(150 d) TBF integrated per campaign, LogNorm(3 d) rebuild, re-work
  from held charge; η ~ Tri(0.88, 0.925, 0.96); sludge sink; energy KPI;
  ingot store cap 30 t; CLI --reduct N / --red-tbf / --red-ttr; report
  lines red0..N/ingot/slag + z4 KPI line; S_REDDOWN + ST_RED_BATCH +
  ST_RED_YIELD stats; CSV D records extended to 32 fields (oxide+metal
  series). BUG FOUND BY GATE AND FIXED: precip/calcine DONE_BLOCKED gates
  under-sized the stores' additions (forgot the REE mass itself lands in
  out.tons() — elem + waste): cake gate now reo·r·(1+OXALATE_FACTOR),
  oxide gate reo·(1+OXYGEN_FACTOR); cake now 3.2 t ≤ cap 12, oxide
  16.9–19.9 ≤ cap 20 (was 14.5 > 12). Gate evidence: build clean; --end
  200 run exit 0, no assert; metal tracks precipitated × η (metal/slag =
  11.3 ≈ η̄/(1−η̄), ST_RED_YIELD avg 0.920 vs Tri mid 0.925); oxide/metal
  purity 99.6 % = liquor purity (no selectivity ✓); energy 359 MWh ≈
  31 t metal × 12 kWh/kg (±3.5 %); failure path exercised
  (--red-tbf 20 --red-ttr 2: avg DOWN 8.2 %/furnace ≈ TTR/(TBF+TTR) ✓);
  --reduct 2/6 run clean; ingot pins at 30 t cap with no consumer yet
  (Zone 5) — chain backs up product tank → strip → train as designed.
- 2026-11-30 Z4.5: validation on 150-day window vs regenerated old-code
  baseline (git stash): strip purity 0.9914±0.011 (old) vs 0.9898±0.012
  (new), batch size 0.268 vs 0.264 t, train inventory 108 vs 101 t — in
  family (RNG trajectory shift, accepted by port rules); product store
  now DRAINS (30.5 → 7.1 t avg) ✓. Determinism: repeated --end 150 runs
  byte-identical ✓. Conservation exact over 365-day and 150-day runs
  (0 asserts). Zone-4 conversions match doc arithmetic (η, effluent
  2.1 %, energy). CAVEAT documented: end-to-end steady-state rates
  deferred to Z5.5 (the chain freezes once the ingot store fills with no
  Zone-5 consumer — by design until Zone 5 exists).
- 2026-11-30 Z4.2: zone4-oxides-and-metal.md written (reality §2 with
  [W]-tagged numbers, model §3 with exact mass maps/state machines, params
  §3.4 with anchors, sanity §3.6, ledger §4, sources §6).
- 2026-11-30 Z4.3: implemented OxSupplier (lean zone-2 supply pattern,
  self-contained), Precip, Calcine + wiring/report/stats; g_product capped
  (15 t) + strip product-holding gate (SX_STRIP_OUT_CAP 1.5 t, digest
  PLS-gate precedent). TWO bugs found and fixed during the gate:
  (1) supplier flex band anchored on trailing burn deadlocked ramp-up
  (burn=0 → rate crushed to trickle → no deliveries → burn stays 0);
  fixed: clamp(want, OX_MIN_RATE trickle, OX_MAX_RATE 4 t/d string cap),
  initial rate = fill-the-silo 3 t/d; (2) strip's unbounded out blob was an
  infinite overflow — a slow Zone 4 never propagated into the train; fixed
  with the out gate. Gate evidence: build clean (-Wall, no warnings);
  `timeout 300 ./simlib_main --end 200` exit 0, no conservation assert;
  oxide 0→20.3 t by day ~90 (~0.7-1 t/d) @ 99.5 % purity (didymium spec);
  cake/effluent/burn consistent with the mass maps (effluent REE 0.35 t =
  2.1 % of precipitated ≈ 1-r ✓); after the oxide cap pins (no reduction
  consumer yet — that is Z4.4) the back-pressure chain engages: strip
  DONE_BLOCKED (wip 3.3/out 1.4 held), solvent loop stalls, liquor
  bypasses to raffinate — the designed bidirectional blocking. Determinism:
  two --end 100 runs byte-identical tails ✓.
- 2026-11-30 pre-loop: `make simlib_main` clean; `./simlib_main --end 200`
  completes (SX purity mean 0.9929, 800 batches, conservation passing).
- 2026-11-30 Z4.0: `baseline_zone3_200d.txt` saved (exit 0, ~2.2 s);
  product trajectory: day 90→200 = 39.4→147.6 t (≈0.8–1.1 t/d steady),
  purity 99.7 %, raffinate ≈ 8 t REO/d, off-spec recycled 62.1 t cum.
- 2026-11-30 Z4.1: web research done WITHOUT interactive curator
  (workflow:"none"); full texts fetched: Vogel & Friedrich, "Development
  and Research Trends of the Neodymium Electrolysis", EMC 2015 (13 pp,
  saved ~/Downloads/sechsunddreiigpunkt.md) and NETL LCI "Rare earth
  oxide formation" (8 pp, saved
  ~/Downloads/dfstage1orareearthoxideformation201401.md). Key numbers
  above in Z4.1; sources listed in zone-4 doc §sources.

## Final Verification
- Exact monitor-rerunnable command: `make simlib_main && timeout 600 ./simlib_main --end 200 2>&1 | tail -30`
- Working directory: `/home/sigull/IMS-T8`
- Required preserved artifacts: `simlib_main` binary, `simlib/` library
  (vendored), `zone4-oxides-and-metal.md`, `zone5-magnet-line.md`,
  `progress-log.md`, `baseline_zone3_200d.txt`, `baseline_zone4_200d.txt`
- Result (2026-11-30): build clean under -Wall; run exits 0 in ~5 s with
  the REO conservation assert passing at every 30-day report; the final
  report shows zone-4 (oxide + metal) and zone-5 (magnets, scrap,
  recycle) KPI lines populated and consistent with the zone docs'
  sanity arithmetic. Full 5-year default run: 25.6 s, magnets 2915 t,
  byte-identical on repeat.

## Notes
- Upstream arithmetic: didymium product ≈ 0.8–1.1 t REO/day measured
  (NOT the 2.3 t/d the zone-3 doc predicted — SX train is the plant
  bottleneck); zone 4/5 sized to the measured rate.
- Subagents: up to 3 (agent_team) allowed for review/research fan-out;
  web research MUST use workflow:"none". Vision → glm-5.3-flash.
- Priority slots: zone-4 processes at 6..3, zone-5 at 2..0 (note:
  theoretical collision with extreme --stages > ~44 stage priority
  ranges — acceptable, same-instant race order only; document in docs).
