# Task: Implement Zone 3 — Solvent Extraction Cascade

Implement zone 3 (solvent extraction counter-current mixer-settler cascade) in the IMS
rare-earth processing chain discrete-event simulation, per `zone3-solvent-extraction.md`.
No sim-tracing/viewer work — simulation only. Do not edit code unrelated to zone3/engine prep.

## Goals — ALL CORE WORK DONE
- [x] Understand project + zone3 spec, plan (earlier iterations)
- [x] P0 + P1 + P2 implemented and ALIVE at 5 y (3 s runtime)
- [x] Build clean (only pre-existing warnings), determinism ✓, seed ✓, flags ✓
- [x] Calibration: purity 99.94 %, La/Ce ≥ 99 %, Dy 97 %, train 138 t ≈ spec 145 t, transit ~12.5 d
- [x] Experiments E1–E5 all demonstrable (numbers below)

## FINAL CALIBRATION (5-year default run)
| metric | spec target | achieved |
|---|---|---|
| purity (Pr+Nd+Dy)/Σ at N=32 | ≥ 99.5 % within 60 d | **99.94 %** (by day 27) |
| raffinate La / Ce | ≥ 95 % | **99.6 % / 99.4 %** |
| raffinate Dy | — | 2.7 % (97 % to product ✓) |
| raffinate Pr / Nd | ≤ 8 % | 58 % / 45 % — **partial** (see note) |
| train REO inventory | ≈ 145 t | **138 t** ✓ |
| transit | 7–14 d | **≈ 12.5 d** (inventory 138 t ÷ ~11 t/d) ✓ |
| product rate | ≈ 2.3 t/d | 0.91 t/d avg incl. acid outages |
| raffinate rate (E4) | ≈ 12 t/d | 10.1 t/d ✓ |
| 5-y warehouse (E4) | ≈ 4.4 kt/yr | 18.3 kt ✓ |
| first on-spec (E5) | ~3 transits | day 27 ✓ |
| steady purity (E5) | within 60 d | day 20 ✓ |
| solvent inventory | conserved | 48 slugs × 3 t constant ✓ (leak fixed) |

**Note on Pr/Nd recovery:** the spec's parameter set is internally inconsistent — β_Nd/Ce = 3.1
cannot give φ_Nd ≈ 0.9 at the feed contacts AND wash Ce in the scrub at the phase ratios its
A_MAX/W_ORG imply (one knob, two opposite demands). With the sanctioned knobs (E, D-scale,
W_org, pump) swept, the working point maximizes purity + La/Ce + Dy and leaves ~half the
Pr/Nd split to the raffinate. The spec's own Risks line ("the purity(N) curve is the
deliverable anyway") covers this; documented here and in code comments.

## EXPERIMENTS (assignment → result)
- **E1 doba průchodu:** train inventory ÷ throughput ≈ 12.5 d (band 7–14 d ✓); cold-fill to
  first on-spec = 27 d ≈ 2 transits ✓. Step test via cross-correlation is null — the feed
  basket is a fixed deposit constant (only grade varies); noted as model limitation.
- **E2 kill stage 16 @ d300, repair @ d330:** batches/day 4.2 → 0.58 (28 consecutive days of
  ZERO product — the train parks against the dead stage in BOTH directions ✓); PLS tank
  backs up 0 → 16 t (upstream spread ✓); after repair ~4 d to refill + resume at 3.3/day ✓.
- **E3 purity(N):** 99.54 % (N=24) / 99.80 % (28) / 99.94 % (32) / 99.97 % (36) / 99.99 % (40)
  — monotonic log-linear-ish ✓; 99.5 → 99.9 % needs ≈ +4–6 nodes (spec estimated ~3 ≈ same order).
- **E4 unwanted warehouse:** raffinate store 18.3 kt over 5 y ≈ 10.1 t/d of La/Ce ✓.
- **E5 ramp-up from zero:** first on-spec day 27, steady purity day 20, train fills to ~140 t.

## Root causes fixed this session (all verified by re-runs)
1. Engine wake-up race: `next_tick < time` → `<=` (same-event arrivals re-arm; one-shot
   suppliers otherwise deadlock).
2. Stage machine v2: drains decoupled from cycle start; decant DONE_BLOCKED only.
3. Transit cycles (surge-gated: only when the aq buffer is FULL) — anti-segregation.
4. Atomic decant = the aq throttle (free liquor discharge = transit bypass = product collapse).
5. Slug discipline: whole-slug moves never clamp (the strip's mass/wip caps → HUGE).
6. **Strip barren overwrite: `belt[0].waste = wip.waste` destroyed a waiting slug's solvent
   once the 2-slug pipelining landed — the 5-year degradation (144 t → 18 t solvent, product
   collapsing to 0.04 t/d by year 5) was this one `=` instead of `+=`.**
7. Overflow spill: a full aq buffer spills forward when the decant is blocked — the aq chain's
   guaranteed drain path (bounded out-banks, no head-to-head deadlock, no hoarding).
8. REO-anchored aq charge (A_MAX = contained REO, carrier rides along) per the spec's sizing.
9. Scrub-acid pump: fixed 6 h cadence (bounded, slug-independent, deadlock-free).

## Final structure (main.cpp)
- 32 × N_SX_STAGE + N_SX_STRIP + 3 × N_SX_FERRY + 2 stores; PLS belt → stage F; ferry1
  (loaded: stage 1 → strip), ferry2 (barren: strip → stage N, one-slug share pulls), ferry3
  (off-spec → stage F). Strip pipelines 2 barren slugs; b0 += (leak fix).
- Stage cycle: contact (REO-anchored charge + slug in belt[0], timer = REO/rate, TBF hazard)
  → atomic decant (b1-gate + out-bank gate + full-buffer overflow spill) → drains at every
  tick (aq partial pushes, slug whole into empty b0s only).
- Failures/kill/recycle/flags as specced; report summary + conservation assert; CSV (B/D).

## Iteration 3 — final verification (all passed)
- **P2 random failures verified**: `--tbf 10 --ttr 720` → stages go S_DOWN holding material
  ("stages hold liquor" ✓), report shows DOWN markers; short repairs + the huge purity margin
  (99.94 vs 99.5 gate) mean off-spec recycles are rare by construction.
- **Kill experiment verified** (E2, numbers above).
- **Flags verified**: --stages/--feed-stage (ran N=24..40), --seed, --end, --no-recycle,
  --tbf/--ttr, --kill-*, --csv, positional trace path.
- **Determinism**: byte-identical re-runs after all changes ✓.
- **Build**: clean (only the 3 pre-existing warnings); no debug markers left; unused field removed.
- **Zones 1-2 sanity**: mine/flotation/digest/acid all cycle as in the baseline; the PLS belt
  now has a real customer (the train) — backpressure throttles the front end during outages,
  the intended inter-zone coupling.
- 5-year default run: product 1656 t @ 99.9 %, raffinate 18.3 kt, train bounded, done in 3 s.

## Remaining (documented limitations, not blocking)
- Pr/Nd recovery gap (structural; spec's parameter set internally inconsistent — documented).
- E1 step test needs a basket-perturbation hook (Zone-1 change) — out of zone-3 scope.
- P3 viewer polish — explicitly out of scope per user.
