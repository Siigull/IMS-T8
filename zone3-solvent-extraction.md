# Zone 3: Solvent extraction cascade — reality, model, and build plan

**Status: PLAN ONLY.** Nothing below exists in `main.cpp` yet. The chain today
ends at the temporary stub `temp_belt2 → temp_digest_out` ("PLS store").
This document is the design + build plan for replacing that stub with the
counter-current solvent-extraction (SX) train — the step where element
separation first happens, and where the assignment's core phenomena live:
weeks of transit, purity only reachable through many stages, a dead stage
stalling the train in both directions, and the slow crawl of unwanted La/Ce
into a warehouse.

> **Research status.** Web search was available while writing this. Numbers
> tagged **[W]** were verified against fetched sources (listed in §9);
> **[M]** = literature-typical from training knowledge; **[H]** = high
> confidence; **design** = free model knob with no real-world anchor.

---

## 1. What the step is — in one sentence

Take Zone 2's whole-basket pregnant leach solution (PLS) and progressively
swap rare-earth ions between an aqueous liquor flowing one way and an organic
solvent flowing the other way across a long counter-current train of
mixer-settlers, until the wanted pair (Nd, Pr — plus Dy riding along) leaves
in the organic at ≥ 99.5 % purity while the unwanted (La, Ce) leaves behind in
the raffinate — over **weeks**, not hours.

Why this zone is the heart of the assignment (T8):

* adjacent lanthanides are so alike that one contact barely separates them —
  purity comes only from *many stages, each nudging the odds a little*;
* the train holds weeks of material, so a demand change cannot propagate
  quickly — the plant's response time *is* the transit time;
* stages cannot be bypassed, so one dead stage halts the train in **both**
  directions;
* the geology-given basket means every ton of wanted Nd drags ~5 t of unwanted
  La/Ce through the train into inventory, whatever the demand.

All five assignment experiments ("doba průchodu", "výpadek jednoho stupně",
"čistota vs. počet stupňů", "růst skladu nechtěných prvků", "náběh závodu
z nuly") are Zone-3 experiments.

---

## 2. Reality in brief

### 2.1 One contact — the mixer-settler

An agitated box where two immiscible liquids are dispersed, then left to
separate by gravity:

* **Aqueous phase**: the PLS — RE³⁺ (sulfate/chloride/nitrate) in acid water.
* **Organic phase**: an extractant (industrially for LREE: **P507 / PC88A**
  (2-ethylhexyl phosphonic acid), or D2EHPA / naphthenic acid) dissolved in
  kerosene, partially **saponified** (NH₃/NaOH) to control loading.
* Mixing takes minutes, settling tens of minutes; each stage therefore holds
  both a liquor and a solvent inventory, and discharges both
  **counter-current**: liquor to the next stage one way, solvent the other
  way [H].

The equilibrium of one contact is summarized per element *e* by a
distribution coefficient **Dₑ** = (concentration of e in organic) ÷ (in
aqueous). The ratio of two elements' D's is the **separation factor**
β = D₁/D₂. Measured values (P507/D2EHPA systems) **[W]**: β_Ce/La ≈ 3–6,
β_Pr/Ce ≈ 2–3, β_Nd/Pr ≈ 1.1–1.2; heavier elements extract more strongly, so
D grows along the lanthanide row (Dy ≫ Nd). Strong acid strips everything
back (D → 0 at high acidity).

### 2.2 The cascade — two sections and a loop

A real train is run as **fractional extraction** (schematic below; this
corrects the original `diagram-mermaid.txt`, which drew the PLS feed at
stage 1 — real trains feed mid-cascade, because the *scrub section* is what
makes purity scale with stage count):

```
 ┌─[ SCRUB SECTION · stages 1..F−1 ]──┐  ┌───[ EXTRACTION SECTION · stages F..N ]───┐
 │   the loaded solvent is polished   │  │  the feed liquor gives up its Nd/Pr/Dy   │
 │against clean acid — PURITY set here│  │   to fresh solvent — RECOVERY set here   │
 └────────────────────────────────────┘  └──────────────────────────────────────────┘

   scrub acid                        PLS from Zone 2
   (clean liquor)          (the whole basket: La Ce Pr Nd Dy)
        │                                   │
        ▼                                   ▼
   ┌────────┐        ┌────────┐        ┌────────┐                          ┌────────┐
   │  SX 1  │───────►│  SX 2  │─ ⋯ ⋯ ─►│  SX F  │─ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ─►│  SX N  │────► raffinate (La, Ce)
   │        │◄───────│        │◄ ⋯ ⋯ ──│        │◄─ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ⋯ ─│        │      (→ the unwanted store)
   └────────┘        └────────┘        └────────┘                          └────────┘
        │                                                                       ▲
        │ loaded organic                                                         │ barren organic
        │ (Pr, Nd, Dy + co-extracted                                             │ (clean solvent — the
        │  La, Ce — to the strip)                                                │  loop's inventory)
        ▼                                                                       │
   ┌──────────────────┐                                                         │
   │      STRIP       │───►┌──────────────────────┐                             │
   │ strong acid, D→0 │    │    SOLVENT RETURN    │─────────────────────────────┘
   └──────────────────┘    └──────────────────────┘
        │
        │ product liquor (one batch per stripped slug)
        ▼
   ┌────────────────────────┐ off-spec  ┌──────────────────────────────────┐
   │     PRODUCT ASSAY      │──────────►│ RECYCLE — back into stage F feed │
   │ purity = (Pr+Nd+Dy)/Σ │            │   (joins the PLS feed buffer)    │
   └────────────────────────┘           └──────────────────────────────────┘
        │
        │ on-spec (purity ≥ target)
        ▼
   PRODUCT — Pr+Nd+Dy ≥ 99.5 %  →  Zone 4 (precipitate + calcine the oxides)

 flows:   ─────►  aqueous phase (liquor), stage i → i+1        ◄─────  organic phase (solvent), stage i+1 → i
 each box is one mixer-settler bank: it mixes the two incoming streams, lets them settle by gravity,
 and discharges both — every neighbouring pair of stages exchanges BOTH streams, in opposite directions
```

* **Scrub section** (stages 1..F−1): the loaded solvent moving toward the
  strip meets progressively *cleaner* scrub acid; co-extracted La/Ce is
  back-exchanged into the liquor, which carries it back toward the feed.
  Product purity is set here — each scrub contact multiplies the target/
  impurity odds by ~β (Kremser-type law).
* **Extraction section** (stages F..N): the feed liquor moving toward the
  raffinate exit meets progressively *fresher* solvent; Nd/Pr/Dy load the
  solvent. Recovery is set here.
* **Strip**: strong acid empties the loaded solvent into the product liquor;
  the barren solvent is pumped back to stage N. The solvent is a **closed
  circulating inventory** — not consumed, only lost slowly (makeup, crud,
  entrainment).
* **Raffinate**: the depleted liquor (La/Ce-rich) leaves at the organic-in
  end and becomes the "unwanted oxides" warehouse of the assignment.

### 2.3 Real trains, real numbers

| quantity | value | confidence |
|---|---|---|
| stages per complete separation train | hundreds | **[W]** |
| stages for a Nd/Pr split alone | ~30 (one worked example: ~70 tanks) | **[W]** |
| didymium (Pr+Nd) oxide product spec | 99.5 % | **[W]** |
| didymium recovery | 92–98 % | **[M]** |
| separation factors (P507, LREE) | β_Ce/La 3–6, β_Pr/Ce 2–3, β_Nd/Pr 1.1–1.2 | **[W]** |
| mixer + settler residence per stage | ~5–15 min mix + 20–90 min settle | **[M]** |
| plant feed-to-separated-oxide time | **weeks** (= inventory ÷ rate, §2.4) | **[M]** |
| startup of a new train to stable purity | long startup periods; "notoriously large and complex" | **[W]** |
| solvent losses / crud | few % of inventory per month + entrainment 0.1–1 % per stage | **[M]** |

### 2.4 Why material spends weeks — the inventory argument

Transit time = REE inventory in the train ÷ feed rate. The inventory is
N stages × holdup of *both phases* per stage. A few hundred stages each
holding a mixer's worth of liquor plus a large circulating solvent volume
gives ~10² t REO of inventory at plant scale; at ~15 t REO/day feed that is
**weeks** [M]. Nothing else is needed — no slow kinetics, no chemistry delay:
the train is simply *big*. The model must reproduce this by construction
(§3.8 sizing rule).

### 2.5 Where the randomness really comes from

| source | character |
|---|---|
| feed composition & rate | Zone 2's output — AR(1) mine grade, digest campaign batching, acid outages |
| stage failures | pumps, mixers, agitators, emulsion/crud upsets — TBF weeks–months, TTR hours–days [M] |
| stage efficiency | wanders with temperature, acidity, crud — a per-run constant here (ledger) |
| strip/scrub acid & solvent makeup deliveries | same logistics story as Zone 2's acid (optional later coupling) |
| operator setpoints | phase ratio, purity spec — *experiment knobs*, not noise, here |

---

## 3. The model

Material is the same `T_Mass` blob as everywhere else: `elem[5]` = contained
REO tons (La, Ce, Pr, Nd, Dy), `waste` = phase carrier tons (liquor or
solvent). First element selectivity in the chain appears here.

### 3.1 Objects (all are nodes, all traced)

| object | count | role |
|---|---|---|
| `N_SX_STAGE` | N = 32 | one mixer-settler *bank*; aqueous in/out + organic in/out + mixing WIP |
| `N_SX_STRIP` | 1 | batch server: empties loaded organic → product liquor; emits barren slug |
| `N_SX_FERRY` | 3 | timer+move pipes with τ > 0: loaded organic (SX1→strip), barren (strip→SX N), off-spec recycle (strip→stage F) |
| `N_TAILINGS` (reuse) | 2 | raffinate store (La/Ce), product store (didymium) — passive sinks |

The temporary `temp_digest_out` ("PLS store") node is deleted; the existing
`temp_belt2` (PLS belt) now feeds stage F directly. Node budget: 14
remaining existing + 32 + 6 = **52 ≤ 63** (the trace's u64 masks cap real
nodes at 63; keep an assert with a clear message).

**Framing:** each simulated stage node is calibrated to behave as a bank of
~5 physical mixer-settlers (32 × 5 = 160 stages — the assignment's
"hundreds"). The bank size never appears in code; it is absorbed by the
per-node cycle time, holdup, and efficiency calibration (§3.8).

### 3.2 The stage cycle and its stocks

Per stage node, using existing `T_Node` stocks:

```
mass        aq_in   — aqueous feed buffer (cap ~1.5 slugs, node mass_capacity)
wip         mixed   — the contact in progress (both phases)
out         aq_out  — decanted liquor waiting to move to i+1
belt[0]     org_in  — solvent slug waiting to be contacted (cap 1 slug)
belt[1]     org_out — decanted solvent waiting to move to i−1
```

`belt[0..1]` reuse means **zero trace-format change**: organic stocks ride
the existing belt-cell mass slots 18..29 and are auto-traced; set
`TraceNodeInfo.belt_cells = 2` for stage nodes so the viewer renders them.
(If the organic stocks deserve first-class slots later, that is a
TRACE_VERSION 4 change — deferred; see §4.)

State machine (single `next_tick` per node, like CRUSHER/DIGEST):

```
IDLE  (both inputs present?)
    aq = min(mass.tons(), A_MAX)            # whole buffer up to a slug
    need org_in occupied by a slug           # a slug = waste W_ORG + any REO
    if not both: sleep; the transaction wake-up hack re-arms on arrival
    move aq (mass→wip) and the slug (org_in→wip)          # inner moves
    inject scrub carrier at stage 1: wip.waste += SCRUB_SLUG
    timer = aq_REO_tons / STAGE_RATE          # rate ~ Tri, one draw per cycle
    → RUNNING

RUNNING (timer fires)
    split wip by the equilibrium map (§3.3)
    → DRAINING

DRAINING (poll 5 MIN while blocked; successful pushes also re-arm)
    push aq_out  → stage i+1 mass    (T_MOVE transaction, gated by its cap)
    push org_out → stage i−1 org_in  (T_MOVE transaction, gated manually)
    when both empty → IDLE
```

Neighbors are **implicit in array order** (`i±1` in the stage slice), exactly
as `engine-design.md` prescribes ("flat array of Stage PODs; links implicit
in order"). Inter-stage moves are ordinary `T_MOVE` transactions, which come
with capacity gating, exact flow accounting for the viewer, and the wake-up
semantics — no new transfer-node type needed.

Counter-current blocking emerges by construction: stage i−1 cannot decant its
solvent while i's `org_in` is full (cap 1 slug), and i's `org_out` stays full
while (i−1)'s `org_in` is full — solvent backpressure propagates toward the
strip, liquor backpressure toward the digest; starvation propagates both
ways.

### 3.3 The exchange map — the only place selectivity happens

One contact, with batch *a* (aqueous blob) and slug *o* (organic blob,
solvent weight W_ORG tracked as its `waste` tons):

```
W_a = a.tons()                     # aqueous phase weight (REO + carrier)

for each element e:
    phi[e] = (D[e] * W_ORG) / (W_a + D[e] * W_ORG)      # equilibrium organic share
    o_star = (a.elem[e] + o.elem[e]) * phi[e]           # equilibrium organic load
    o_out  = o.elem[e] + E * (o_star - o.elem[e])       # Murphree approach, factor E
    a_out  = a.elem[e] + o.elem[e] - o_out               # conservation exact
```

* Mass-conserving to the ton per element, per stage, always:
  `a_out + o_out = a + o`. The engine's conservation invariant needs no
  special casing.
* If the incoming slug is *over*-loaded relative to equilibrium (loaded
  solvent meeting clean scrub liquor), `o_star < o_in` and the update
  **unloads** into the liquor — that *is* scrubbing; the same equation does
  extraction (F..N) and scrub (1..F−1).
* `D[e]` ordering is fixed by chemistry: `D_Dy ≫ D_Nd ≈ D_Pr > D_Ce > D_La`
  — the solvent preferentially carries the wanted elements.
* `waste` (solvent weight W_ORG) rides the slug around the closed loop
  unchanged, so the loop's solvent inventory is conserved and assertable:
  `Σ organic waste == (2N + in-transit) × W_ORG`. A barren slug is never an
  "empty" blob — occupancy and caps keep working (a slug with zero REO
  still weighs W_ORG tons).
* Carrier tons (scrub liquor) flow 1→N in `waste` and leave the books at the
  raffinate store. They are a *unit convention* for the partition ratio, not
  a physical water balance (ledger).

### 3.4 Strip, product routing, recycle

`N_SX_STRIP` (batch server, cycle ~Tri(1.5, 2, 3) h per slug):

```
inputs:  loaded slug (from ferry 1)
map:     ALL elem → product blob;  barren slug = {waste W_ORG, elem 0}
         (strong acid: D → 0 — the strip is one more contact with D ≈ 0)
outputs: product liquor → purity check → product store OR recycle ferry
         barren slug → barren ferry → stage N org_in
```

**Purity check** at each strip batch: `purity = (Pr + Nd + Dy) / Σ REO`
(didymium + Dy count as product — Dy is wanted for magnets). If
`purity < PURITY_TARGET` → off-spec → recycle ferry → stage F `mass`
(the PLS feed buffer). Discrete per batch, no flapping; during ramp-up and
after failures the recycle loop visibly eats throughput.

### 3.5 Failures and the kill-stage experiment

Per stage node:

* **DOWN**: TBF ~ Exp(45 d) while running; TTR ~ LogNorm(median 24 h,
  σ 0.5). On DOWN the stage holds both its blobs (`wip` frozen — "stages
  hold liquor", per `engine-design.md`), stops exchanging, stops passing
  solvent. Repair re-arms IDLE with a **re-equilibration penalty**: the
  first cycle after repair runs with E halved (crud/emulsion aftermath), and
  the resulting off-spec product is caught by the recycle gate.
* **Experiment hook**: runtime params `KILL_STAGE` (node id, −1 = off) and
  `KILL_AT` (time), optionally `REPAIR_AT`. A killed stage behaves exactly
  like a DOWN stage — no rewiring, no special-casing (the dead flag is
  state, not topology).
* Because stages cannot be bypassed, a DOWN stage stops **both** phase flows:
  liquor blocks backward toward the digest, solvent blocks forward toward
  the strip — the whole train goes flat within a few buffer-times, which is
  precisely the assignment's "výpadek se šíří oběma směry".

### 3.6 Determinism (draw order, frozen)

Single `std::mt19937_64`; stage nodes are created in train order (1..N), so
node id order = sweep order = draw order. Per settled tick, in node order:

1. failure-transition draws (TTR on entering DOWN; next TBF armed at repair),
2. cycle-start draw (STAGE_RATE ~ Tri) — one draw per stage cycle,
3. strip: cycle-rate draw; ferries: none (constant τ).

The exchange map itself is deterministic. A re-run from (seed, params) is
bit-identical. Note: adding nodes shifts the stream, so **Zone-1/2 acceptance
is by distribution match, not by trace match** — re-run the distribution
checks (grade/recovery histograms, Q_CONC fill ~400–720 h, acid sawtooth)
after landing. Golden-trace hashes must be re-baselined once, deliberately.

### 3.7 Parameters (defaults + anchors)

| param | default | anchor | conf. |
|---|---|---|---|
| N (stage nodes) | 32 (~160 physical contacts) | complete trains = hundreds of stages | **[W]** / design |
| F (feed stage) | 13 → scrub 12 / extract 20 nodes | scrub:extract ≈ 2:3 typical | **[M]** / design |
| D vector (La, Ce, Pr, Nd, Dy) | (1, 3.2, 8.6, 9.9, 100) | β_Ce/La 3–6, β_Pr/Ce 2–3, β_Nd/Pr 1.1–1.2, Dy≫Nd | **[W]** shape |
| E (Murphree approach per node) | 0.5 | effective efficiency ≪ 1 in real trains | design (calibrate) |
| W_ORG (slug solvent weight) | 3.0 t | organic circulates ≥ aqueous volume | **[M]** |
| A_MAX (aq slug) | 3.0 t REO | ~5 h of PLS feed | design |
| SCRUB_SLUG (carrier per stage-1 cycle) | 3.0 t | scrub liquor ≈ feed volume | design |
| STAGE_RATE | Tri(0.7, 0.9, 1.2) t REO/h | 0.62 t/h feed at ~70 % util — the tight server after flotation | design |
| aq_in cap | 1.5 × A_MAX | hours of inter-stage surge | design |
| strip cycle | Tri(1.5, 2, 3) h | strip = 1–2 more contacts | **[M]** |
| ferry τ (loaded / barren / recycle) | 1 / 1.5 / 2 h | pipes & pumps; every transfer τ > 0 | design |
| PURITY_TARGET | 0.995 (Pr+Nd+Dy over Σ REO) | didymium oxide spec | **[W]** |
| TBF / TTR | Exp(45 d) / LogNorm(24 h, σ 0.5) | wear items, emulsion upsets | **[M]** |
| KILL_STAGE / KILL_AT / REPAIR_AT | −1 / 0 / ∞ | assignment experiment 2 | design |

### 3.8 Calibration targets (what must hold at the defaults)

1. **Purity**: product purity ≥ 99.5 % within 60 days of steady feed at
   N = 32. Design rule: enrichment per scrub node ≈ β_node ≈ 1.8× odds
   (β_Nd/Ce ≈ 3.1 diluted by E); 12 scrub nodes → 1.8¹² ≈ 1.2 × 10³ ≥
   needed odds (0.995/0.005) ÷ (0.161/0.839) ≈ 1.04 × 10³. Knobs: E,
   D-scale. Measure the purity-vs-N curve once — it is the answer to
   "kolik stupňů navíc" (99.5 → 99.9 % needs ΔN ≈ ln(5.0)/ln(1.8) ≈ 3 nodes
   ≈ 15 physical stages; verify by sweep).
2. **Recovery**: raffinate carries ≥ 95 % of feed La/Ce and ≤ 8 % of feed Nd
   (knobs: W_ORG, D scale; the extraction section has large margin —
   20 nodes × φ_Nd ≈ 0.9 ⇒ near-total extraction).
3. **Transit**: measured (step test + cross-correlation, §5) ≈ 1.5–2 weeks.
   Sizing rule: train REE inventory ≈ N × (aq slug 3 t + slug load ~1.5 t)
   ≈ 145 t at 0.6 t/h ⇒ ~10 d; add strip/ferries/recycle ⇒ target band
   7–14 days. Cold-start fill time is the same arithmetic (E5).
4. **Blocking wavefront**: a full train halts within ~cap/rate per stage
   (4–6 h/stage aqueous, 3–5 h/stage organic) — predicted vs measured ±20 %.

### 3.9 What Zone 3 does NOT include (scope)

No precipitation/calcination, no reduction, no magnet line — Zone 4/5. Ends
at the two stores. The imported Dy additive stock (`g_additives`) stays
untouched (Zone 5 will consume it; Zone 3's Dy is only the trace feed
content riding the solvent).

---

## 4. Mapping onto the engine — verified constraints

Design decisions were checked against the *actual* `main.cpp` machinery:

* **One clock per node** (`next_tick`): the stage is a strict
  IDLE → RUNNING → DRAINING sequence; no concurrent sub-clocks. The 5-min
  wake-up hack in `enact_transaction` re-arms sleeping stages on arrival
  (stage = dst of inter-stage moves; `proc_state = S_IDLE` at init, like
  CRUSHER/FLOTATION/DIGEST). Bounded: a starved stage sleeps until material
  arrives; a draining stage polls at 5 MIN only while blocked.
* **Passive-store trap**: never make a `N_TAILINGS`-like store a transaction
  *source* — the wake-up hack would schedule it and its `tick()` asserts
  (unhandled type). Therefore stages **pull nothing from stores**: the PLS
  belt pushes directly into stage F's `mass` (dst wake works), the recycle
  ferry pushes into stage F's `mass`, stages push into the raffinate/product
  stores (dst side never wakes a store — `proc_state == S_NULL`). The old
  `temp_digest_out` passive store disappears; the PLS buffer becomes
  `digest.out` (30 t REO cap, unchanged) + belt + stage F's `mass` — the
  Zone-2 "2 days of cover" story is preserved.
* **Per-stock caps**: `T_MOVE` gating checks the destination node's
  `mass_capacity` — fine for `aq_in`; the organic caps (1 slug per buffer)
  are checked manually inside the stage's DRAINING logic (precedent:
  DIGEST's PLS gate). Optional cleanup later: honor `T_Mass.max_tons` in
  `enact_transaction` (all blobs default HUGE_VAL ⇒ no behavior change).
* **Node budget**: 52 real nodes + additive pseudo = 53 ≤ 64 (trace asserts
  `g_node_count + 1 ≤ TRACE_MAX_NODES`). Zone 4 will exceed the cap → plan a
  TRACE_VERSION 4 with two mask words then, not now.
* **Trace/viewer**: stages auto-appear (generic node support); organic
  stocks ride belt-cell slots (set `belt_cells = 2` for stage nodes);
  `next_tick`, `proc_state` (new enum values for RUNNING/DRAINING/DOWN),
  flow counters, per-element stocks all delta-encode as today. Name them
  "SX 01 (scrub)" … "SX 32". Expected trace growth ~2–3× (~25–30 MB for 5 y)
  — fine.
* **Event rate**: ~6 stage cycles/day × 32 + ferries + strip ≈ 300
  events/day ≈ same order as today's ~574 k ticks/5 y; polls only while
  blocked.
* **τ discipline**: every phase hop crosses a cycle timer or a ferry
  (hours-scale τ ≫ 0); the quiescence-iteration cap remains the
  zero-delay-cycle detector; the "stalled: no events scheduled" report is
  the gridlock alarm. The only structural halt risk (recycle flood of stage
  F) is impossible at the design rates (recycle ≈ 2.3 t/d vs feed 14.4 t/d
  vs stage-F drain ~21 t/d).
* **Conservation**: the exchange map splits exactly; the trace tooling
  (`tools/validate_trace.py`) cross-checks per-element books globally. The
  organic loop adds one new invariant: Σ organic `waste` tons constant.

---

## 5. Experiments (assignment → measurement → knob)

| # | assignment experiment | how measured | knob |
|---|---|---|---|
| E1 | doba průchodu materiálu kaskádou; proč nelze rychle přizpůsobit poptávku | (a) step test: shift mine grade/basket at t₀, cross-correlate PLS vs product composition → lag = transit + smoothing; (b) train REE inventory ÷ throughput (independent estimate); (c) cold-fill time. Then flip `PURITY_TARGET` or demand mix and show the response is capped by transit | — |
| E2 | vyřaďte jeden stupeň uprostřed, sledujte šíření oběma směry | `KILL_STAGE=16 KILL_AT=…`; viewer: mark lane + buffer envelopes; KPIs: aqueous block wavefront speed (h/stage), organic starvation wavefront, whole-train flat time, restart off-spec window (recycle mass) | TBF/TTR, caps |
| E3 | vyšší požadavek na čistotu → kolik stupňů navíc | sweep `N` (and scrub/extraction split) at fixed target → purity(N) log-linear curve; sweep `PURITY_TARGET` at fixed N → recycle fraction & effective yield drop | N, F, target, E |
| E4 | nechte běžet roky, sledujte růst skladu nechtěných | raffinate store level over the 5 y run; steady ≈ 12 t/day of La/Ce at 0.6 t/h feed (≈ 4.4 kt/yr); ratio: ~5.2 t unwanted per 1 t product (the basket's 83.9/16.1 split) | basket (Zone 1) |
| E5 | náběh závodu z nula | default initial condition (all stocks empty — the chain already starts empty); KPIs: first on-spec product (~3 transits), time to steady purity (~60 d), fill trajectory of the ~145 t train | seed |

Runtime flags (small argv parser, per `engine-design.md`: compile-time
structure, runtime values): `--stages N --feed-stage F --purity P
--kill-stage id --kill-at t --repair-at t --tbf d --ttr h --seed s --end T`
plus the trace path. Defaults reproduce §3.7.

---

## 6. Build plan

Phase gates are validation criteria; do not proceed on a failed gate.

### P0 — engine prep (no behavior change)
* `E_Node_Type`: `N_SX_STAGE`, `N_SX_STRIP`, `N_SX_FERRY`; init wiring (caps,
  `proc_state = S_IDLE`, stage slice in train order).
* Rewire: delete `temp_digest_out`; `temp_belt2` output → stage F.
  Node-count assert with the 63-cap message.
* Trace: `belt_cells = 2` for stages; names for all new nodes.
* **Gate**: build passes; Zone-1/2 run unchanged bit-for-bit (same seed ⇒
  identical trace hash) since no draws or topology semantics changed.

### P1 — core cascade (happy path, no failures, recycle off)
* Stage machine (§3.2) + exchange map (§3.3) + scrub injection + strip +
  both organic ferries + stores.
* Console 30-day report gains: `train REO`, `product t & purity`,
  `raffinate t`, `recycle t`.
* Calibration runs (§3.8): purity(N) sweep, recovery check, transit step
  test; tune E and D-scale only.
* **Gate**: per-element conservation exact over 90 d (trace tool);
  purity ≥ 0.995 at N = 32 within 60 d of steady feed; transit 7–14 d;
  re-run bit-identical; no livelock assert; stall detector silent.

### P2 — failures, recycle, experiments
* DOWN state + TBF/TTR + re-equilibration penalty; off-spec recycle routing
  on; `KILL_*` flags; all runtime flags of §5.
* **Gate**: kill-stage run matches wavefront arithmetic ±20 %; restart
  off-spec window ≤ 1 transit; determinism intact; Zone-1/2 distributions
  re-validated (distribution match, not path match — draw order shifted by
  design).

### P3 — viewer & write-up polish
* Mark lanes: stage-down bands, off-spec/recycle ticks, first-on-spec
  marker; top-bar purity series; stage inspector shows both phase stocks
  (belt slots). Experiment scripts for E1–E5 + the numbers for the
  assignment write-up (transit, spread speeds, Δstages for purity,
  warehouse growth, ramp-up curve).
* **Gate**: `viewer --dump` cross-check at 3 times; shot checks pass.

### Risks

| risk | mitigation |
|---|---|
| purity over/under-shoots at N = 32 | single calibration knob E (and D-scale); the purity(N) curve is the deliverable anyway |
| event blowup during long blockages | polls only in DRAINING; wake-up hack already bounded; monitor tick count vs today's ~574 k |
| organic-loop deadlock edge cases | slug-count invariant assert; quiescence cap + loud stall report; recycle flood shown impossible at design rates (§4) |
| node cap 63 blocks Zone 4 | known — TRACE_VERSION 4 (two mask words) when Zone 4 lands; Zone 3 fits with 11 spare |
| golden traces invalidated | one deliberate re-baseline in P2; distribution-match acceptance for Zones 1–2 |

---

## 7. Ledger — dropped on purpose (one line each)

Real SX chemistry (pH, saponification, extractant concentration, acidity
gradients → one constant D vector). Strip chemistry (→ one D→0 contact).
Scrub acidity (→ carrier-weight dilution convention). Solvent mass balance,
crud, entrainment losses, solvent makeup logistics (→ closed loop of
constant-weight slugs; recovery therefore optimistic, Nd loss to raffinate
≈ 0). Stage efficiency wander (→ constant E). Mixer/settler internals and
true pulp residence (→ bank abstraction, zone-1-style "plant-level cycle").
Temperature. Online analysis and operator feedback control (setpoints are
static experiment knobs). Multiple parallel trains and multi-element
sections (La/Ce polish, pure-Nd vs pure-Pr split, heavy-REE train for Dy —
product is lumped didymium + Dy). Raffinate as a real solution
(contained-REO tons only). Batch identity for transit measurement (→ step
tests + cross-correlation instead). Reagent deliveries for SX (scrub/strip
acid, kerosene — optional later coupling to a Zone-2-style supplier).

## 8. Sanity checks (arithmetic recap)

* Feed 0.6 t REO/h ⇒ 14.4 t/d: La 4.8, Ce 7.3, Pr 0.58, Nd 1.74, Dy 0.01.
* Product ≈ 2.3 t/d at 99.5 % (Pr+Nd+Dy = 16.2 % of feed); raffinate ≈
  12.1 t/d La/Ce — ~5.2 t unwanted per 1 t product (feed odds 83.9/16.1) —
  the co-production number the assignment wants shown.
* Train inventory ≈ 32 × 4.5 t ≈ 145 t REO ⇒ transit ≈ 10 d (+ strip,
  ferries, recycle) ⇒ "weeks" ✓; cold start fills the same ~145 t ⇒
  ramp-up visible ✓.
* Purity law: odds needed (0.995/0.005) ÷ (0.161/0.839) ≈ 1.04 × 10³; at
  ~1.8× per scrub node, 12 nodes ⇒ 1.2 × 10³ ✓; 99.9 % needs ~3 more nodes
  (~15 physical stages).
* Element balance over any window: PLS in + recycle in = product + raffinate
  + Δ train inventory, exact by the map (checked by the trace tool).

## 9. Sources

Repo-internal: `assignment.txt` (T8), `engine-design.md`, `diagram-mermaid.txt`,
`mermaid-explain.md`, `mermaid-distribution-functions.md`, `zone1-ore-extraction.md`,
`zone2-acid-digestion.md`, `main.cpp` (transaction/tick/wake-up semantics,
node budget), `trace_format.h` (node cap, mass slots), `VISUALIZER.md`
(generic node support, extension path).

Web-verified (fetched 2026-11-28):

* Turgeon, Boulanger & Bazin, "Simulation of Solvent Extraction Circuits for
  the Separation of Rare Earth Elements", *Minerals* 13(6):714, 2023 —
  stage counts, circuit simulation approach.
* "Flowsheet design and modelling for high purity praseodymium and
  neodymium by solvent extraction", IIUM repository, 2026 — multi-train Pr/Nd
  flowsheets for high purity.
* "Dynamic Modeling for the Separation of Rare Earth Elements Using Solvent
  Extraction", *Ind. Eng. Chem. Res.* 2017 (doi:10.1021/acs.iecr.6b04009) —
  PC88A/P507 systems, low separation factors, dynamic models.
* Osmond Resources / SpecialElement / Peculiar Materials explainers —
  complete trains contain hundreds of mixer-settlers; Nd/Pr alone ~30;
  long residence and startup.
* Lexin Hydromet, "Rare Earth Separation by Solvent Extraction: Plant
  Design" (worked 1,000 t/a example) — didymium oxide 99.5 % product spec.
* APMonitor / Hedengren, "Two Time Scales and a Late Laboratory in Rare
  Earth Solvent Extraction" — the ~70-tank Nd/Pr example, two-time-scale
  dynamics.
* Metal Tech News, "Critical Conversations on REE separation", 2026 —
  "long startup periods before reaching stable production".
* scirp.org data tables (P507/D2EHPA La–Ce–Pr–Nd) and Mori et al., *J. Chem.
  Eng. Japan* 21(1) — separation factors β_Ce/La ≈ 3–6, β_Pr/Ce ≈ 2–3,
  β_Nd/Pr ≈ 1.1–1.2.

Literature-typical (unfetched, **[M]**): Gupta & Krishnamurthy, *Extractive
Metallurgy of Rare Earths* (2nd ed. 2016) — the canonical SX chapter;
Gupta/Krishnamurthy mixer-settler residence practice.
