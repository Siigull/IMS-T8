# Implement Zone 3: solvent extraction cascade in /home/sigull/IMS-T8 (sim only, no viewer work)

Follow the approved plan in `zone3-solvent-extraction.md` (read it first — it is the spec). House rules:
- Existing zone docs style; engine semantics in `engine-design.md`; current code in `main.cpp` (single `next_tick` per node, atomic transactions, wake-up hack in `enact_transaction`, single RNG, sweep order = node id order).
- DO NOT touch `viewer.cpp`, `sim_trace.h`, `trace_format.h` UNLESS the plan requires a tiny wiring change (belt_cells=2 for stages, default names) — plan says trace changes allowed in P0; keep them minimal. No trace format version bumps.
- Phased build with gates (from §6 of the plan):

## P0 — engine prep (no behavior change)
- Add `N_SX_STAGE`, `N_SX_STRIP`, `N_SX_FERRY` node types; stage nodes created in train order 1..N; neighbors implicit i±1.
- Rewire: delete `temp_digest_out` stub; `temp_belt2` (PLS belt) output → stage F. Add node-count assert (≤63 real nodes incl. +1 pseudo in trace).
- Stage stocks: `mass`=aq_in, `wip`=mixed, `out`=aq_out, `belt[0]`=org_in, `belt[1]`=org_out. Organic caps checked manually in stage logic (precedent: digest PLS gate).
- Parameters as constants block with comments (§3.7 defaults): N=32, F=13, D=(La,Ce,Pr,Nd,Dy)=(1,3.2,8.6,9.9,100), E=0.5, W_ORG=3.0, A_MAX=3.0, SCRUB_SLUG=3.0, STAGE_RATE Tri(0.7,0.9,1.2) t/h, aq_in cap 1.5*A_MAX, strip Tri(1.5,2,3)h, ferry τ 1/1.5/2h, PURITY_TARGET 0.995, TBF Exp(45d), TTR LogNorm(24h, σ0.5), KILL_STAGE=-1/KILL_AT/REPAIR_AT.
- Gate: `make main` passes; `./main -` runs with trace disabled and Zone-1/2 behavior unchanged (compare console output vs a pre-change baseline run — save baseline first!).

## P1 — core cascade (happy path, no failures, recycle off)
- Stage state machine: IDLE (need aq in mass + org slug in belt[0]) → mix into wip (+scrub carrier injection at stage 1) → RUNNING timer = aq_REO/STAGE_RATE → DRAINING: equilibrium split (§3.3 map, exact conservation) into out (aq) + belt[1] (org), then push aq_out→stage i+1 mass and org_out→stage i−1 belt[0] via T_MOVE transactions; poll 5 MIN while blocked; → IDLE.
- Stage 1 = extract end: org_out → loaded ferry → strip. Stage N = raffinate end: org_out→raffinate store... NO wait — read the plan: stage 1 org goes via ferry to strip; barren ferry strip→stage N belt[0]; stage N aq out → raffinate store; PLS feed = stage F mass (belt2 rewired); scrub injection at stage 1.
- `N_SX_STRIP`: batch server, cycle Tri(1.5,2,3)h, consumes a loaded slug, ALL elem → product blob, barren slug {waste=W_ORG} → barren ferry → stage N. Purity check (Pr+Nd+Dy)/ΣREE ≥ PURITY_TARGET → product store, else recycle ferry → stage F mass. (For P1 keep recycle routing implemented but it may rarely trigger.)
- Ferries: timer+move nodes with constant τ (load → move after τ), T_MOVE transactions, never sources from passive stores incorrectly (strip/product store push into them).
- Console 30-day report gains: train REO, product t & purity, raffinate t, recycle t.
- Gate: conservation per element exact (add a periodic check: PLS_in + recycle_in == product + raffinate + Δtrain, print at report times); steady state reached; no livelock assert; stall detector silent; re-run bit-identical (diff trace hashes or console at fixed seed).

## P2 — failures + experiments
- DOWN state per stage: TBF Exp(45d) armed while running, TTR LogNorm(24h,0.5) on failure; holds wip; stops both flows; first cycle after repair E halved. KILL_STAGE/KILL_AT/REPAIR_AT runtime flags force DOWN.
- Runtime argv flags: --stages N --feed-stage F --purity P --kill-stage id --kill-at h --repair-at h --tbf d --ttr h --seed s --end y plus trace path (keep default "trace.bin.gz"; "-" disables).
- Gate: kill-stage run halts train both directions; restart produces off-spec caught by recycle; determinism intact.

## P3 — calibration + validation (sim only)
- Calibrate E (and D-scale only if needed) so product purity ≥ 0.995 within 60 days of steady feed at N=32. If transit (train inventory/throughput) not in 7–14 d band, adjust A_MAX/W_ORG/STAGE_RATE.
- Validate: purity(N) sweep at a few N values (e.g. 16/24/32/40 within node cap) shows log-linear growth; recovery: raffinate keeps ≥95% of feed La/Ce, ≤8% of feed Nd.
- Print final KPI summary at end of run: cumulative product/raffinate/recycle tons, product purity at end, train inventory, transit estimate.

Definition of done: all phase gates pass, `make` builds main (viewer build must still work: only allowed viewer-adjacent change is sim-side trace wiring in sim_trace.h if strictly needed), clean git diff scoped to main.cpp (+ optionally tiny sim_trace.h wiring), a run of ./main produces sane KPIs per §8 arithmetic of the plan.