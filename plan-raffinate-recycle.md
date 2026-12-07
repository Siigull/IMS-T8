# Plan — `--raff-recycle`: raffinate reflux experiment (E6)

**Status:** implemented in `simlib_main.cpp` (this change) · motivated by
`verification-2026-12-07.md` item **#1 (CRITICAL)**: the cascade's first-pass Pr+Nd
capture is ~33 % (real Mountain Pass: ~90 %), so ~65 % of the didymium-group value
ends up in the raffinate pile, inflating E4's "16 t waste : 1 t didymium" ratio to
~3× the geology-driven ~5.2:1.

## Goal

Add an **optional** raffinate reflux loop behind a CLI flag, so the study can
measure — instead of assert — what recycling the pile back through the cascade
does to didymium capture, fresh throughput and pile composition.

## Hard constraint: flag-off runs must be bit-identical

SIMLIB has a single RNG stream; randomness is consumed only by draws
(`Uniform/Triag/Exponential/Normal/Logar`). Therefore:

1. The reflux process is **instantiated only when the flag is present**
   (`if (cfg.raff_recycle) g_raffpump = new RaffinateReflux(...)`). Flag off ⇒
   no extra calendar events, no draws, no output lines ⇒ identical trajectory.
2. Even with the flag **on**, the pump is **fully deterministic**: fixed cadence,
   no random draws — a flag-on run then consumes the same random numbers in the
   same order as the baseline, just applied to a different trajectory. Runs stay
   comparable seed-to-seed.
3. Report line for the pump is printed only when the flag is on; CSV format
   untouched.

Verification of (1) is a byte-level `diff` of console output and CSV between the
pre-change baseline binary and the new binary, both flag-off (2-year run, seed 440).

## Design

### What gets recycled, and where it goes

- **Source:** `g_raffinate` — the terminal pile (last stage's liquor outlet,
  nothing drains it today; E4 tracks its growth).
- **Return point:** the **feed stage's liquor tank `liq_feed`** (stage F) — the
  same target the off-spec recycle ferry uses. Rationale: mirrors a real
  group-cut train's reflux (raffinate becomes feed of another pass), keeps the
  change inside zone 3 (no zone-2 coupling), and inherits natural backpressure:
  `mass_move` clamps to the tank cap (3 t), so when the train is full the pump
  simply waits.
- **Not `SxStrip`:** the strip works the organic side; the raffinate is aqueous
  and never passes through it.

### The gate (why naive 100 % recycle would jam)

The raffinate is the **only outlet** for La/Ce. Recycle all of it and La/Ce has
no exit — inventory grows until stores cap out and the plant jams. Real plants
can't do full raffinate recycle either.

The pile is one blended blob and `mass_move` takes proportional slices, so any
pulled slice has the pile's *average* composition. That makes a clean policy
possible:

> **Recycle while the pile's didymium fraction `(Pr+Nd+Dy)/REO` ≥ threshold;
> stop when repeated passes have stripped it below the threshold — the pile then
> freezes as final (≈ pure La/Ce) waste.**

Arithmetic check: per-pass capture η ≈ 0.33 ⇒ didymium share decays ×0.67 per
pass. From 16.1 % fresh-PLS share down to a 3 % cut-off ⇒ ≈ 5 effective passes ⇒
overall capture ≈ 1 − 0.67⁵ ≈ 87 % — right at the real plant's 89.6 %. The exact
number is an empirical question (see *Expectations*).

### Determinism and rate limiting

- Pump cadence: fixed 1 h cycle; per cycle it moves
  `min(raff_rate_d/24, pile, tank room)` tons (proportional slice). Idle/poll:
  the standard 5-min `POLL`. **No RNG calls anywhere.**
- `raff_rate_d` (default **4 t liquor/day**, ≈ 35 % of the measured 11.3 t/d
  raffinate flow) limits how much train capacity is spent re-processing.
- Priority `P_FERRY3` (same "delivery into stage F" class as the off-spec ferry).

### Knobs

| flag | meaning | default |
|---|---|---|
| `--raff-recycle` | turn the reflux loop on | off |
| `--raff-thresh X` | stop recycling below pile didymium fraction X | 0.03 |
| `--raff-rate R` | pump capacity, t liquor/day | 4.0 |

## Expectations (honest — this is why it's an experiment)

Two opposing effects, outcome measured, not assumed:

- **Capture gain:** every recycled ton gives its didymium another ~33 % pass;
  geometric series ⇒ in the mass-flow limit *all* fresh didymium is eventually
  captured.
- **Throughput cost:** train capacity (~11.3 t REO/d) is shared between fresh
  feed and returned liquor; returned liquor is didymium-*lean*, so hauling it
  consumes capacity that would otherwise process fresh ore. Rough bound: recycle
  beats baseline only while `rate < (1−η)·throughput ≈ 7.6 t/d`.

Possible outcomes, all publishable in E6:
1. Production ↑ and pile turns La/Ce-rich (the "it works" case),
2. Production ↓ (capacity-bound train; reflux without added organic circulation
   doesn't pay — which *is* the verification's point that the real fix is the
   phase ratio, not loops),
3. Oscillation/jam at high rates (sweeps the boundary).

## Files touched

- `simlib_main.cpp`: header flag list, `T_Config` fields, `RAFF_CYCLE` constant,
  `RaffinateReflux` class + `g_raffpump`, wiring in `main()`, conditional report
  line, `parse_params` branches + validation.
- `README.md`: three rows in the flag table.
- *(not in this change)*: `experiments/` E6 folder + `run_all.sh` entry,
  `doku` section — follow-up once the flag-on numbers are agreed.

## Verification protocol

1. **Baseline:** build pre-change binary → `/tmp/baseline_simlib` (done before
   editing).
2. **Flag-off identity:** new binary vs baseline, `--end 730 --csv` —
   `diff` console and CSV must be **empty**.
3. **Flag-on smoke:** 1-year and 5-year runs with `--raff-recycle` — the global
   element-books assert must not fire (nothing disappears; the loop closes).
4. **Effect measurement:** compare flag-off vs flag-on at day 730/1825:
   cumulative on-spec product, final raffinate tons **and composition**
   (Nd+Pr left in the pile), pile didymium fraction vs the threshold.

---

# Results (2026-12-07, post-implementation)

## Checks — all pass

- ✅ **Flag-off bit-identity:** baseline vs new binary, `--end 730 --csv`:
  console `diff` empty, CSV `diff` empty (3 461 lines identical). 5-year
  flag-off vs baseline also identical (21 736.4 t raffinate, 1 086.6 t on-spec
  in both).
- ✅ **Flag-on conservation:** the global element-books assert never fired in
  any flag-on run (5-year, sweep, extreme settings) — the loop closes, nothing
  disappears.
- ✅ **Pump behavior:** deterministic, gate opens when the pile crosses the
  threshold, throttles on feed-tank room as designed.

## The experiment's answer: reflux through one train is a net loss

2-year runs (seed 440, thresh 0.03 unless noted):

| config | on-spec [t/2y] | Δ product | returned [t] | pile didymium [%] |
|---|---|---|---|---|
| baseline (no reflux) | 498.7 | — | 0 | ~12 |
| `--raff-rate 4` | 363.0 | **−27 %** | 1 997 | 12.49 |
| `--raff-rate 8` | 349.6 | −30 % | 3 695 | 12.18 |
| `--raff-rate 16` | 380.4 | −24 % | 5 883 | 11.69 |
| `--raff-rate 32` | 324.6 | −35 % | 9 839 | 12.57 |
| rate 32, `--raff-thresh 0.005` | — | — | 10 799 | **13.65** |

5-year: on-spec 1 086.6 → 934.9 t (−14 %); didymium left in the pile
2 592 → 2 492 t (−3.9 %).

**Interpretation.** The pile's didymium fraction is pinned at ~12 % at *every*
recycle rate — even when the pump returns ~the whole raffinate flow, and even
with the threshold dropped to 0.5 %. The raffinate exits the train in
**equilibrium with the most-loaded solvent** at stage N; pumping it back to
stage F just re-equilibrates it against the same internal profile, and it
re-exits at ~the same composition. Reflux therefore buys ~zero extra capture
while displacing fresh feed in the capacity-bound train — production falls
14–35 %.

This is a clean **negative result that empirically confirms the verification's
fix direction**: the ~65 % Pr+Nd loss is a phase-ratio/chemistry problem
(`SX_D_SCALE`, organic circulation, upstream Ce rejection), not a plumbing
problem. In real plants a train's raffinate feeds a *second train with different
chemistry* — within one train with fixed D and O/A, recirculation cannot work.

## Suggested use in the study (follow-up)

- Keep the flag (zero-risk: default runs untouched) and report E6 as the
  reflux experiment above — it directly supports the "separation capacity
  cannot be rushed/cheated" thesis of T8.
- The genuinely promising knob the verification points at is `SX_D_SCALE`
  (phase ratio) — a small sweep there would likely *raise* capture and shrink
  the 16:1 artifact. That is a separate change and decision.

