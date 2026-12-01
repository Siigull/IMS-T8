//////////////////////////////////////////////////////////////////////////////
// simlib_main.cpp — SIMLIB/C++ port of main.cpp (IMS-T8 rare-earth chain)
//
// The original engine is a hand-rolled tick scheduler: nodes own stock blobs,
// a global loop advances to the earliest next_tick, ticks every node, then
// lets transfer nodes and atomic transactions settle. This port keeps the
// physics (mass blobs, element basket, SX exchange map) bit-for-bit, but
// re-expresses the control flow with SIMLIB primitives:
//
//   engine node            ->  SIMLIB entity
//   ---------------------------------------------------------------
//   N_MINER                ->  Process Miner        (exp. dig schedule)
//   N_TRUCK                ->  Process HaulTruck    (state machine in Behavior)
//   N_CRUSHER              ->  Process Crusher      (+ Facility utilization)
//   N_CONVEYOR / N_PIPE    ->  Process Conveyor / ChemPipe (5-min belt tick)
//   N_FLOTATION            ->  Process Flotation    (+ Facility)
//   N_DIGEST               ->  Process Digest       (+ Facility)
//   N_CHEM_SRC             ->  Process ChemSupplier (fixed weekly timetable)
//   N_CHEM_MONTHLY_SCRUM   ->  Process ChemScrum    (S&OP, 30 d cadence)
//   N_CHEM_DISRUPTION      ->  Process ChemDisruption (renewal + lognormal)
//   N_SX_STAGE mixer       ->  Process SxStage xN   (+ Facility per bank)
//   N_SX_STRIP             ->  Process SxStrip      (+ Facility)
//   N_SX_FERRY             ->  Process SxFerry x3   (timer+move pipes, tau > 0)
//   N_SX_PUMP              ->  Process ScrubPump    (6 h slug cadence)
//   log_report / csv days  ->  Process Reporter / DailySampler
//   sx kill hook (E2)      ->  Process StageKiller  (external Activate = kill)
//
//   slug-buffer gates      ->  Store (integer slug counts: 0/1/2)
//   servers                ->  Facility (busy-ratio accounting)
//   stocks / purity        ->  TStat / Stat / Histogram (daily sampled)
//
// Differences that are inherent to the port (documented, not bugs):
//   - Model time is a SIMLIB double in DAYS (the old engine used integer ms).
//     Durations are no longer quantized to whole milliseconds.
//   - The old engine woke blocked nodes with a t+5 min hack and let transfer
//     nodes poll on every event. Here every server polls on the same 5-minute
//     granularity when it cannot act (POLL below), so no wake bookkeeping is
//     needed and blocked states cannot wedge.
//   - RNG is mt19937_64 installed as SIMLIB's base generator (Random()), so
//     Exponential/Uniform/Normal/Triag all draw from it. The draw ORDER
//     differs from the old engine, so individual runs are not reproducible
//     against main.cpp — distributions and model structure are.
//   - The raylib trace (sim_trace.h/viewer) is engine-specific (node-id
//     masks, per-tick snapshots) and is NOT ported. The experiment CSV
//     (B/D records) is ported 1:1.
//
// CLI flags (same as main.cpp):
//   --stages N --feed-stage F --purity P --kill-stage # --kill-at d
//   --repair-at d --tbf d --ttr h --seed s --end d --no-recycle --csv path
//   --topology   print the runtime node/connection graph (this port only —
//                see the topology registry below: SimNode / wire() /
//                reads() / writes())
//////////////////////////////////////////////////////////////////////////////

#include <simlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

typedef int64_t i64;

//////////////////////////////////////////////////////////////////////////////
// Time units. SIMLIB model time is a double; 1.0 = one day.
//////////////////////////////////////////////////////////////////////////////
constexpr double DAY  = 1.0;
constexpr double HOUR = DAY / 24.0;
constexpr double MIN  = HOUR / 60.0;

// Idle poll granularity — mirrors the old engine's +5 min wake hack.
constexpr double POLL = 5 * MIN;

//////////////////////////////////////////////////////////////////////////////
// Miner params — realistic setup, rationale in zone1-ore-extraction.md §3.2–§3.4.
//
// - Exp arrivals: uncoordinated external supply, memoryless gaps.
// - U(80,120) t: truckload mass, simplest bounded draw.
// - Grade: AR(1) drift around the deposit mean (corr. time ~5 d).
// - Basket: hardcoded deposit constant — the real bastnäsite pattern
//   (Ce>La>Nd≫Pr, Dy trace), fixed by the mineral lattice. Concentration
//   preserves the basket: every ton of Nd drags ~4.2 t Ce + ~2.8 t La
//   through the plant.
// - Stock feedback: the mine throttles against its own stockpile.
// - Dy is NOT in the ore (real bastnäsite carries <0.1 %). It would arrive
//   as imported Dy oxide lots into its own blob (g_additives) — the old
//   engine built that source but never scheduled it (no consumer yet);
//   the port keeps the blob for the element books, no source.
//////////////////////////////////////////////////////////////////////////////
constexpr double TONS_IN_BASKET_MIN = 80;
constexpr double TONS_IN_BASKET_MAX = 120;
constexpr double ARRIVAL_MEAN = 10.0 * HOUR; // time to dig one batch

constexpr double GRADE_MEAN          = 0.08;
constexpr double GRADE_STATIONARY_SD = 0.005;
constexpr double GRADE_PHI           = 0.92;
constexpr double GRADE_MIN = 0.05, GRADE_MAX = 0.11;
const    double GRADE_INNOV_SD = GRADE_STATIONARY_SD * std::sqrt(1.0 - GRADE_PHI*GRADE_PHI);

constexpr double BASKET[] = {0.333, 0.505, 0.040, 0.121, 0.001};
// elements: La, Ce, Pr, Nd, Dy
constexpr int    N_ELEMS = sizeof(BASKET) / sizeof(BASKET[0]);

constexpr double STOCK_TARGET   = 150.0; // t of ore the mine aims to keep piled
constexpr double MINE_SPEED_MIN = 0.5;   // pace multiplier when the pad is full
constexpr double MINE_SPEED_MAX = 2.0;   // pace multiplier when the pad runs dry

//////////////////////////////////////////////////////////////////////////////
// Truck transfer: discrete haulage mine → crusher. Loads whatever is on the
// pad, up to TRUCK_CAPACITY — a low pad means a partial load, the truck does
// not wait for a full one. Constant drive time, dumps into the crusher's feed
// stock on arrival.
//////////////////////////////////////////////////////////////////////////////
constexpr double TRUCK_CAPACITY   = 100.0;   // t per load
constexpr double TRUCK_DRIVE_TIME = 1 * HOUR;
constexpr double TRUCK_BOX_EPSILON = 1e-6;   // t (FP creep guard)

//////////////////////////////////////////////////////////////////////////////
// Conveyor transfer: granular in-plant flow. Circular buffer of cells with
// distinct ends: every tick the discharge end dumps its cell into the
// downstream stock while the feed end fills the cell behind it from upstream,
// then the belt advances one cell. A load rides BELT_CELLS - 1 ticks. No
// priming: the belt outputs whatever reaches the read head and keeps
// advancing while empty (no stop-start pulsing). A cell never takes more
// than BELT_CELL_CAP: if the read cell can't discharge (downstream full),
// the belt tops the cell up to cap and holds.
//////////////////////////////////////////////////////////////////////////////
constexpr double BELT_TICK  = 5 * MIN;  // one iteration
constexpr int    MAX_BELT_CELLS = 6;    // τ = 30 min
constexpr int    BELT_CELL_CAP  = 5;    // t per cell (transfer granularity)

//////////////////////////////////////////////////////////////////////////////
// Crusher: rate server — consumes its feed stock at capacity, product lands
// in its out-stock for the belt to meter out. Rates calibrated from the old
// U(1, 1.5) h per ~100 t batch cycle.
//////////////////////////////////////////////////////////////////////////////
constexpr double CRUSHER_MIN_RATE = 100.0 / 1.5; // t/h
constexpr double CRUSHER_MAX_RATE = 100.0 / 1.0; // t/h

//////////////////////////////////////////////////////////////////////////////
// Flotation: rate server + mass map. Feed capacity calibrated from the old
// Tri(5, 7, 11) h per ~100 t campaign — deliberately the tight server.
// Recovery r is drawn per campaign (chemistry shifts between runs, not
// between 5-min ticks). Concentrate lands at the grade setpoint below.
// recovered REO  elem·r     → out-stock (concentrate, grade setpoint)
// lost REO       elem·(1−r) → tailings dam
// conc mass = recovered/CONC_GRADE; the mass above pure REO is gangue
// reporting to the concentrate, the rest to the dam.
//////////////////////////////////////////////////////////////////////////////
constexpr double FLOTATION_MIN_CAPACITY = 100.0 / 11.0; // t/h
constexpr double FLOTATION_MID_CAPACITY = 100.0 / 7.0;  // t/h
constexpr double FLOTATION_MAX_CAPACITY = 100.0 / 5.0;  // t/h

constexpr double CONC_GRADE = 0.55; // real concentrates run 40–60 % REO [H]

constexpr double FLOTATION_MIN_RECOVERY = 0.72; // plant-typical 70–85 % [M]
constexpr double FLOTATION_MID_RECOVERY = 0.80;
constexpr double FLOTATION_MAX_RECOVERY = 0.88;

//////////////////////////////////////////////////////////////////////////////
// Chemical supply (bulk H2SO4 for acid digestion). Three actors:
// - ChemSupplier:   the supplier. Runs a FIXED timetable — one delivery slot
//                   every CHEM_DELIVERY_PERIOD — and each slot unloads
//                   chem_cars x 85 t: a string of rail cars. The timetable is
//                   the railway's; the string length is the contract's.
// - ChemScrum:      the S&OP loop. Reads the supplier's trailing burn and
//                   tank level, sets chem_cars = trailing burn per slot plus
//                   a deficit correction, rounded to WHOLE cars — the step is
//                   one 85 t car per weekly slot (~12 t/day) and the tank farm
//                   absorbs the rounding.
// - ChemDisruption: the market/logistics hazard. Onsets are a renewal process;
//                   each suspends the supplier's stream for a lognormal
//                   duration. The supplier slips its slot to recovery — lost
//                   volume is not made up.
//
// One delivery slot per week, ~3 cars per string at the design burn of
// ~33 t/day (85 t cars [W]). Disruptions (the 2022–23 acid squeeze) are what
// the tank farm and the scrum exist to absorb.
//////////////////////////////////////////////////////////////////////////////
constexpr double CHEM_LOT_TONS         = 85.0;      // t per rail car
constexpr double CHEM_TANK_CAP         = 400.0;     // t, tank farm
constexpr double CHEM_TARGET           = 200.0;     // t, planning target (~6 d cover)
constexpr double CHEM_CATCHUP_DAYS     = 10.0;      // refill slope: must beat the
                                                    // ~12 t/day car step
constexpr double CHEM_DELIVERY_PERIOD  = 7 * DAY;   // fixed timetable: one slot/week
constexpr i64    CHEM_MAX_CARS         = 6;         // string length cap (~2.2x burn)
constexpr double CHEM_SCRUM_PERIOD     = 30 * DAY;  // S&OP cadence
constexpr double CHEM_EVENT_MEAN       = 120 * DAY; // mean gap between disruptions
constexpr double CHEM_DISRUPT_MEDIAN   = 6 * DAY;   // median disruption length
constexpr double CHEM_DISRUPT_SIGMA    = 0.6;       // lognormal sigma (right-skew)

//////////////////////////////////////////////////////////////////////////////
// Digest. Combination chemicals and flotation product; batch kiln + leach.
//////////////////////////////////////////////////////////////////////////////
constexpr double DIGEST_MIN_CAMPAIGN = 8;  // [t] min to start a digest batch
constexpr double DIGEST_MAX_CAMPAIGN = 40; // [t]
constexpr double DIGEST_MAX_PLS = 30;      // [t] pregnant leach solution

constexpr double DIGEST_RATE_MIN = 1.0;
constexpr double DIGEST_RATE_MID = 1.6;
constexpr double DIGEST_RATE_MAX = 2.4;

constexpr double DIGEST_A_MIN = 0.9;  // t acid per t batch
constexpr double DIGEST_A_MID = 1.2;
constexpr double DIGEST_A_MAX = 1.5;

constexpr double DIGEST_R_MIN = 0.9;    // REO dissolved into the PLS
constexpr double DIGEST_R_MID = 0.945;
constexpr double DIGEST_R_MAX = 0.98;

//////////////////////////////////////////////////////////////////////////////
// Solvent extraction cascade (Zone 3). Counter-current mixer-settler train —
// the first element selectivity in the chain. Full rationale:
// zone3-solvent-extraction.md (model §3, params §3.7, calibration §3.8).
// Each simulated stage node is calibrated as a BANK of ~5 physical
// mixer-settlers (32 nodes ≈ 160 contacts — the assignment's "hundreds of
// stages"). The train is two sections — scrub 1..F-1 (product purity is set
// here) and extraction F..N (recovery is set here) — with the PLS feed
// entering mid-cascade at stage F. Liquor flows i -> i+1 (out to the
// raffinate at N); organic slugs flow the other way, from the strip back to
// stage 1. The solvent is a CLOSED circulating inventory: slugs move whole
// and only into empty buffers, so their solvent weight (W_ORG) is conserved
// around the loop exactly.
//////////////////////////////////////////////////////////////////////////////
constexpr double SX_D[N_ELEMS] = {1.0, 3.2, 8.6, 9.9, 100.0}; // La Ce Pr Nd Dy — β: Ce/La 3.2, Pr/Ce 2.7, Nd/Pr 1.15, Dy≫Nd [W shape]
constexpr double SX_D_SCALE  = 0.2;  // calibration knob for the effective phase
                                     // ratio (stands in for pH/saponification)
constexpr double SX_E        = 1.0;  // Murphree approach per node (ideal stages)
constexpr double SX_W_ORG    = 3.0;  // t solvent per slug
constexpr double SX_A_MAX    = 3.0;  // t aqueous taken per contact (whole buffer up to)
constexpr double SX_SCRUB_SLUG = 3.0;   // t clean scrub carrier injected at stage 1 per cycle
constexpr double SX_SCRUB_PERIOD = 6 * HOUR; // pump cadence: ~one slug per period
constexpr double SX_RATE_MIN   = 0.7; // t REO/h per stage cycle, Tri — the tight
constexpr double SX_RATE_MID   = 0.9; //   server after flotation (~70% util at feed)
constexpr double SX_RATE_MAX   = 1.2;
constexpr double SX_MIN_CONTACT_H = 1.0; // h floor: mix+settle per bank (binds carrier-only cycles)
constexpr double SX_A_MIN        = 0.25; // t: minimum real liquor charge for a contact
constexpr double SX_AQ_CAP     = 3.0 * SX_A_MAX;  // t, liquor-tank buffer: decouples the stages
constexpr double SX_STRIP_H_MIN = 1.5;  // strip batch, Tri — one more contact, h per slug
constexpr double SX_STRIP_H_MID = 2.0;
constexpr double SX_STRIP_H_MAX = 3.0;
constexpr double SX_FERRY_LOADED_TAU  = 1.0 * HOUR;  // loaded org: stage 1 -> strip
constexpr double SX_FERRY_BARREN_TAU  = 1.5 * HOUR;  // barren slug: strip -> stage N
constexpr double SX_FERRY_RECYCLE_TAU = 2.0 * HOUR;  // off-spec liquor: strip -> stage F
constexpr double SX_RECYCLE_MIN_LOAD = 0.25; // t: the recycle ferry departs at this load
constexpr double SX_RECYCLE_FERRY_CAP = 2.0; // t liquor aboard the recycle ferry
constexpr double SX_TTR_SIGMA = 0.5;    // lognormal sigma of stage repair time
constexpr double SX_EPS = 1e-6;        // t: blob occupancy epsilon (FP-dust guard)
constexpr double SX_STRIP_OUT_CAP = 1.5; // t REO: the strip's product-liquor holding
                                          // volume (~6 batches). Zone 4 caps the product
                                          // tank; when BOTH are full the strip holds its
                                          // finished batch (DONE_BLOCKED, the digest PLS-gate
                                          // precedent) and the solvent loop backs up — a slow
                                          // Zone 4 stalls the train, not just the metal line.

//////////////////////////////////////////////////////////////////////////////
// Zone 4: oxides and metal — precipitation, calcination, reduction. Full
// rationale: zone4-oxides-and-metal.md (model §3, params §3.4, sanity §3.6).
//
// Three new actors, fed by Zone 3's didymium product liquor (g_product,
// which becomes a CAPPED tank here — a slow Zone 4 can now back up the SX
// train, the same DONE_BLOCKED physics every other boundary has):
//
// - OxSupplier: the oxalic-acid (dihydrate) reagent stream — the Zone-2
//               supply pattern (rate-following timetable + monthly review
//               + renewal/lognormal disruptions) compressed into ONE
//               self-contained process, so the working zone-2 classes and
//               their draw order stay untouched. 25 t trucked lots into a
//               60 t silo; a mild hazard by construction (bulk organic
//               acid, weeks of cover) — the delivery-delay experiment
//               belongs to Zone 2's sulfuric acid.
// - Precip:     batch server with a reagent precondition (liquor AND acid),
//               the digest pattern: oxalic acid crashes the REE out as
//               oxalate; per-campaign recovery r ~ Tri(0.96, 0.985, 0.995)
//               [W]; (1-r) REE leaves with the mother liquor to the
//               effluent sink. No selectivity — element ratios pass.
// - Calcine:    batch furnace: cake -> didymium oxide at ~900-1000 C.
//               Oxide mass = elem * OXYGEN_FACTOR rides in `waste` (elem
//               stays element tons — the chain-wide convention); the
//               oxalate/hydrate mass leaves the books as CO2 + H2O.
// - ReductFurnace (Zone 4 P2): electrolysis-train servers -> ingots.
//////////////////////////////////////////////////////////////////////////////
// Precipitation: batch tanks + filter press. Campaign scale is PLANT-level
// (the zone-1 convention: hours of chemistry become a days-scale campaign).
constexpr double PRECIP_MIN_CAMPAIGN = 1.5;  // t REO: ~1.5-2 days of didymium feed
constexpr double PRECIP_MAX_CAMPAIGN = 1.5;  // t REO — sized so ONE campaign's cake
                                              // (~5.6 t) always fits the store with
                                              // slack: a 3-t campaign's 11.2 t of cake
                                              // ≈ the whole 12-t store and deadlocks
                                              // against CALCINE_MIN (found by the Z5 gate)
constexpr double PRECIP_RATE_MIN = 1.0;   // t REO/d through the precip train
constexpr double PRECIP_RATE_MID = 1.5;    // sized for SX product PLUS the
constexpr double PRECIP_RATE_MAX = 2.0;    // scrap-recycle return (~1.25 t/d
                                            // together) — the Z5.5-gate sizing:
                                            // at 1.2 the recycle backed up the
                                            // shed and throttled the magnet line
constexpr double PRECIP_R_MIN = 0.96;    // REE recovery to the cake [W: 95-99.4 %]
constexpr double PRECIP_R_MID = 0.985;
constexpr double PRECIP_R_MAX = 0.995;
constexpr double PRECIP_A_MIN = 1.30;    // t oxalic acid (dihydrate) / t REO
constexpr double PRECIP_A_MID = 1.45;     // [W: 0.94 stoich anhydrous -> dihydrate
constexpr double PRECIP_A_MAX = 1.60;     //  + industrial excess]
constexpr double OXALATE_FACTOR = 2.8;   // t cake (decahydrate + filter moisture)
                                          // per t REE in the cake [W+M]
constexpr double CAKE_CAP = 12.0;          // t cake store: ~4 days of cake

// Calcination: rotary kiln / batch furnace, ~900-1000 C, ~1 h at temperature
// [W]; the campaign is again plant-level (charge the whole cake buffer).
constexpr double CALCINE_MIN_CAMPAIGN = 0.8;  // t cake (below one precip campaign's
                                                // residue — the anti-deadlock rule)
constexpr double CALCINE_MAX_CAMPAIGN = 3.0;  // t cake — SMALL bites: an 8-t campaign
                                                // ≈ the cake store's whole turnover,
                                                // gating the precip's discharge to
                                                // the kiln's batch rhythm (the Z5.5
                                                // throttle: precip slaved to 0.5 t/d)
constexpr double CALCINE_RATE_MIN = 2.5;  // t cake/d
constexpr double CALCINE_RATE_MID = 4.0;
constexpr double CALCINE_RATE_MAX = 5.5;
constexpr double OXYGEN_FACTOR = 1.17;    // t oxide oxygen per t REE [W stoich:
                                          //  Nd2O3 1.166, Pr6O11 1.208, Dy2O3 1.148]
constexpr double OXIDE_CAP = 20.0;        // t oxide store: ~2.5 weeks of oxide

// Oxalic-acid supply (the zone-2 pattern, lean; see block comment above).
constexpr double OX_LOT_TONS        = 25.0;     // t per trucked lot [M]
constexpr double OX_SILO_CAP        = 60.0;     // t silo
constexpr double OX_TARGET         = 30.0;     // t planning target (~3 weeks cover)
constexpr double OX_CATCHUP_DAYS   = 10.0;      // refill slope (like the acid farm)
constexpr double OX_MIN_RATE       = 25.0 / 90.0; // t/d floor: a trickle contract —
                                                   // keeps the delivery clock alive
constexpr double OX_MAX_RATE       = 4.0;      // t/d cap: the contract's string
                                                   // length (~3x design burn)
constexpr double OX_REVIEW_PERIOD  = 30 * DAY;   // procurement review cadence
constexpr double OX_EVENT_MEAN     = 150 * DAY;  // mean gap between disruptions
constexpr double OX_DISRUPT_MEDIAN = 5 * DAY;    // median disruption length
constexpr double OX_DISRUPT_SIGMA = 0.6;         // lognormal sigma

// Reduction to metal — the electrolysis train (molten-salt oxide electrolysis,
// zone4 doc §2.3): each furnace process is an aggregate of ~4-5 physical 3 kA
// cells (implied cell count = furnace rate / 65 kg/d [W]). The potline is 3
// furnaces by default: capacity ~1.0 t elem/d vs ~0.9 supply — the deliberate
// tight server of Zone 4. Failures: cell rebuilds (TBF ~ cell lifetime),
// repair = rebuild; anode-effect micro-upsets are folded into the rate noise
// (ledger). The oxygen mass of the oxide charge leaves as CO/CO2 off-gas;
// (1-eta) of the REE reports to the sludge sink (conservation exact).
constexpr int    REDUCT_DEFAULT_N  = 3;      // furnace-train servers
constexpr int    REDUCT_MAX_N      = 6;
constexpr double REDUCT_MIN_CAMPAIGN = 0.5;  // t elem: ~one tap-batch scale
constexpr double REDUCT_MAX_CAMPAIGN = 0.8;  // t elem
constexpr double REDUCT_RATE_MIN = 0.25;  // t elem/d per furnace
constexpr double REDUCT_RATE_MID = 0.33;
constexpr double REDUCT_RATE_MAX = 0.42;
constexpr double REDUCT_ETA_MIN = 0.88;   // metal yield (current efficiency +
constexpr double REDUCT_ETA_MID = 0.925;  // sludge losses) [W: 95 % yield,
constexpr double REDUCT_ETA_MAX = 0.96;     // 1.25-1.27 kg oxide per kg metal]
constexpr double METAL_CAP       = 30.0;   // t ingot store (~5 weeks — Zone-5 hook)
constexpr double REDUCT_TBF_D    = 150.0;  // mean days between furnace rebuilds
                                            // [W: average cell lifetime 150 d]
constexpr double REDUCT_TTR_D    = 3.0;    // median rebuild duration, days [M]
constexpr double REDUCT_TTR_SIGMA = 0.5;   // lognormal sigma of rebuild time
constexpr double REDUCT_KWH_PER_KG = 12.0;  // energy KPI [W: 11-13 kWh/kg]

//////////////////////////////////////////////////////////////////////////////
// Zone 5: the NdFeB magnet line. Full rationale: zone5-magnet-line.md
// (model §3, params §3.4, sanity §3.6). The plant's only SOLD product is
// made here: didymium ingots + imported Dy additive + Fe/B (waste tons —
// bulk commodities, no supplier) are melted and strip-cast to alloy
// flakes, decrepitated/jet-milled/pressed (MillPress), vacuum-sintered
// (2 furnaces, the classic vacuum-leak failures), then sliced/ground/
// coated (Machining — the big yield step: 20-30 % swarf [W]). All yield
// losses pool into g_scrap, and the ScrapLoop leaches it back into
// g_product as didymium liquor — the real short recycling route (the
// alloy is already didymium, no SX needed). elem[] stays REE tons;
// Fe/B ride as waste; imported Dy is NEW REE in the books -> the
// g_additives + bookkeeping extension (the supplier's reo_imported member)
// is the conservation assert's second book.
//////////////////////////////////////////////////////////////////////////////
// Alloy: Nd2Fe14B-family composition — REE 28-35 wt % [W], B ~1 %, Fe bal.
constexpr double ALLOY_REE_FRAC   = 0.31;  // REE share of alloy mass [W]
constexpr double ALLOY_DY_FRAC   = 0.012; // Dy target: H/SH-grade magnet —
                                           // the didymium's own ~0.6 % of REE
                                           // covers part, the import tops up
constexpr double ALLOY_MIN_INGOTS = 0.3;  // t REE: ~1 reduction tap batch
constexpr double ALLOY_MAX_INGOTS = 0.6;  // t REE (~1-2 t alloy per campaign)
constexpr double ALLOY_RATE_MIN = 2.2;  // t alloy/d (500 kg/4 h caster ≈ 3 t/d
constexpr double ALLOY_RATE_MID = 2.8;   // [W GDNM plant scale])
constexpr double ALLOY_RATE_MAX = 3.4;
constexpr double ALLOY_SLAG_LOSS = 0.015;  // melt loss -> scrap [W furnace slags]
constexpr double FLAKE_CAP = 8.0;         // t alloy flake store (~3 days)
constexpr double ALLOY_TBF_D = 120.0;      // days between melt-furnace failures
constexpr double ALLOY_TTR_D = 1.0;         // median repair, days [M]

// Mill + press (hydrogen decrepitation 14-16 h/1000 kg + jet mill +
// magnetic-field/isostatic pressing, aggregated — the plant-level cycle).
constexpr double MILL_MIN_CAMPAIGN = 1.0;  // t alloy
constexpr double MILL_MAX_CAMPAIGN = 2.5;  // t alloy
constexpr double MILL_RATE_MIN = 1.8;  // t/d
constexpr double MILL_RATE_MID = 2.4;
constexpr double MILL_RATE_MAX = 3.0;
constexpr double MILL_POWDER_LOSS = 0.03;  // ultrafine -> scrap [W]
constexpr double GREEN_CAP = 8.0;           // t green compacts (~3 days)

// Sinter + anneal: vacuum furnaces (sinter 32-35 h + anneal 14 h per
// ≤500 kg batch [W GDNM]); two of them — capacity 3.2 t/d vs ~2.7 supply.
constexpr int    SINTER_N = 2;
constexpr double SINTER_MIN_CAMPAIGN = 0.8; // t green
constexpr double SINTER_MAX_CAMPAIGN = 1.5; // t green
constexpr double SINTER_RATE_MIN = 1.2;  // t/d per furnace
constexpr double SINTER_RATE_MID = 1.6;
constexpr double SINTER_RATE_MAX = 2.0;
constexpr double SINTER_DEFECT_LOSS = 0.025; // defective blocks -> scrap [W]
constexpr double BLOCKS_CAP = 8.0;           // t sintered blocks (~3 days)
constexpr double SINTER_TBF_D = 90.0;  // days between vacuum failures
constexpr double SINTER_TTR_D = 1.5;   // median repair, days [M]

// Machining: slicing, wire cutting, grinding, plating — the big yield
// step. 20-30 % of production is scrapped as swarf [W].
constexpr double MACH_MIN_CAMPAIGN = 1.0;  // t blocks
constexpr double MACH_MAX_CAMPAIGN = 2.0;  // t blocks
constexpr double MACH_RATE_MIN = 1.8;  // t/d (a line of slicers/grinders)
constexpr double MACH_RATE_MID = 2.4;
constexpr double MACH_RATE_MAX = 3.2;
constexpr double MACH_YIELD_MIN = 0.70;   // magnet fraction of a machined lot
constexpr double MACH_YIELD_MID = 0.76;    // [W: 20-30 % scrapped]
constexpr double MACH_YIELD_MAX = 0.82;

// Scrap loop: swarf/sludge/slag/ultrafine leached back to didymium liquor
// (recovery 93-97 % [M]); residue (Fe/B + unrecovered REE) -> the pond.
constexpr double SCRAP_MIN_CAMPAIGN = 0.5; // t scrap
constexpr double SCRAP_MAX_CAMPAIGN = 2.0; // t scrap
constexpr double SCRAP_RATE_MIN = 0.6;  // t/d
constexpr double SCRAP_RATE_MID = 1.0;
constexpr double SCRAP_RATE_MAX = 1.4;
constexpr double SCRAP_R_MIN = 0.93;   // REE leach recovery
constexpr double SCRAP_R_MID = 0.95;
constexpr double SCRAP_R_MAX = 0.97;
// NOTE: the scrap store is deliberately UNBOUNDED (the yard is trucked
// away when full). A hard cap here creates a cross-zone circular deadlock:
// scrap full -> mill blocked -> flake pins -> alloy blocked -> ingots pin
// -> furnaces blocked -> oxide pins -> ... -> product tank pins -> the
// scrap loop cannot push -> scrap stays full. Every other buffer in the
// cycle drains when fed; the scrap cap was the only permanent block
// (found by the Z5.5 5-year run: the plant wedged at day ~1500).
constexpr double SCRAP_CAP = HUGE_VAL;   // t scrap store (effectively unbounded)
constexpr double TTR_SIGMA = 0.5;      // lognormal sigma of zone-5 repairs

// Imported Dy additive: strategic metal, episodic supply — availability is
// the hazard. Modeled as an (s, Q) inventory policy: when the stock falls
// below the reorder point, place a purchase order that arrives after a
// memoryless shipping delay (mean 30 d — a long lead occasionally bites
// and briefly stalls the alloy furnace: the 2011-Dy-crunch story, bounded).
// Burn ~27 kg/d at the design alloy rate; a 5 t lot ≈ 185 d of cover.
// The line starts with one lot on hand (a new plant buys feedstock first).
constexpr double ADDITIVE_LOT_TONS  = 5.0;    // t Dy metal per order (Q)
constexpr double ADDITIVE_REORDER  = 2.0;    // t: reorder point (s)
constexpr double ADDITIVE_LEAD_MEAN = 30 * DAY; // mean shipping delay
constexpr int    ADDITIVE_ELEM      = 4;     // Dy

// Zone-4 stock caps (t). The product liquor tank gets a cap HERE — the
// first time Zone 3's output has back-pressure (intended physics, see doc).
constexpr double PRODUCT_TANK_CAP = 15.0;  // t REO didymium liquor: ~2 weeks of feed

// One cap per physical stock (t; sinks unbounded):
constexpr double ROM_PAD_CAP      = 500.0; // t, ROM pad ≈ 2 days of mining (throttle target 150)
constexpr double CRUSHER_FEED_CAP = 150.0; // t, fine-ore bin: one truckload + margin
constexpr double CRUSHER_WIP_CAP  = 150.0; // t, the chamber takes the whole feed bin
constexpr double CRUSHER_OUT_CAP  = 200.0; // t, crushed-ore surge ahead of the belt
constexpr double FLOT_FEED_CAP    = 150.0; // t, conditioner feed: one campaign scale
constexpr double FLOT_WIP_CAP     = 150.0; // t, the circuit holds a whole campaign
constexpr double Q_CONC_CAP       = 150.0; // t, concentrate store ≈ 5 days
constexpr double DIGEST_FEED_CAP  = DIGEST_MAX_CAMPAIGN * 2; // 2x max kiln charge
constexpr double DIGEST_WIP_CAP   = DIGEST_MAX_CAMPAIGN;     // one max campaign
constexpr double DIGEST_DAY_TANK  = 60.0;  // t acid at the kiln ≈ 2 days of burn

//////////////////////////////////////////////////////////////////////////////
// Ground params + runtime experiment knobs (spec §5): compile-time structure,
// runtime values. The knobs live in ONE config struct, filled once in
// main() from the CLI and then const for the whole run — every process
// holds a `const T_Config&` (they cannot be constexpr: they are CLI
// values, but they are read-only by construction). Run-once values (seed,
// end time, csv path) are main() locals. Cross-process bookkeeping
// counters live as members of their owning process (Miner::reo_mined,
// Digest::burned, …), reached through the same wired pointers the model
// already uses — no loose mutable globals.
//////////////////////////////////////////////////////////////////////////////
constexpr i64 SEED = 'm' + 'e' + 'o' + 'w';

struct T_Config {
    // Zone 3 — the SX train
    int    sx_n             = 32;    // stage nodes N (~160 physical contacts)
    int    sx_feed          = 13;    // feed stage F, 1-based: scrub 1..F-1, extract F..N
    double sx_purity_target = 0.995; // (Pr+Nd+Dy)/Σ REO, the didymium spec
    int    sx_kill_stage    = -1;    // 1-based stage number, -1 = off (E2)
    double sx_kill_at_d     = 0.0;   // days
    double sx_repair_at_d   = -1.0;  // days, -1 = never
    double sx_tbf_d         = 45.0;  // mean time between stage failures, days
    double sx_ttr_h         = 24.0;  // median stage repair, hours
    bool   sx_recycle_on    = true;  // route off-spec product back into stage F
    // Zone 4 — the reduction potline
    int    reduct_n  = REDUCT_DEFAULT_N; // furnaces
    double red_tbf_d = REDUCT_TBF_D; // days between furnace rebuilds
    double red_ttr_d = REDUCT_TTR_D; // median rebuild duration, days
    // Zone 5 — the magnet line
    double alloy_dy_frac  = ALLOY_DY_FRAC;  // Dy target fraction of alloy mass
    double mach_yield_min = MACH_YIELD_MIN; // machining yield band
    double mach_yield_max = MACH_YIELD_MAX;
    bool   scrap_loop_on  = true;           // scrap recycle on/off
};

//////////////////////////////////////////////////////////////////////////////
// Mass blob — one aggregate material mass ("the blob"). elem[e] is the
// contained REO tonnage of element e; waste is the rest. Ore tons = Σ elem +
// waste; head grade is derivable. No batch identity: a blob is a blend of
// everything that entered it, like a real stockpile.
//////////////////////////////////////////////////////////////////////////////
struct T_Mass {
    double elem[N_ELEMS] = {};
    double waste = 0;
    double max_tons = HUGE_VAL;

    double tons() const {
        double t = waste;
        for (int el = 0; el < N_ELEMS; el++) t += elem[el];
        return t;
    }
    // Contained REO — the PLS currency (everything the digest dissolves; the
    // gangue reporting to the residue is not part of it).
    double reo() const {
        double t = 0;
        for (int el = 0; el < N_ELEMS; el++) t += elem[el];
        return t;
    }
};

// Chem stock (H2SO4) — no REO elements, tons() applies.
struct T_Chem_Mass {
    double chem = 0;
    double max_tons = HUGE_VAL;
    double tons() const { return chem; }
};

// Proportional-slice move with destination-cap clamp — the same semantics the
// old engine's mass transactions had: the tons landing in dst are a
// proportional slice of src, so per-element tonnage is conserved. Returns
// what actually moved (0 = nothing; the caller re-polls).
static double mass_move(T_Mass& src, T_Mass& dst, double want) {
    double from_total  = src.tons();
    double space_left  = dst.max_tons - dst.tons();
    if (from_total <= 0.0 || space_left <= 0.0 || want <= 0.0) return 0.0;
    double amt = std::min(std::min(want, from_total), space_left);
    double frac = amt / from_total;
    for (int el = 0; el < N_ELEMS; el++) {
        double moved = src.elem[el] * frac;
        dst.elem[el] += moved;
        src.elem[el] -= moved;
    }
    double moved_waste = src.waste * frac;
    dst.waste += moved_waste;
    src.waste -= moved_waste;
    return amt;
}

static double mass_move_chem(T_Chem_Mass& src, T_Chem_Mass& dst, double want) {
    double from_total = src.tons();
    double space_left = dst.max_tons - dst.tons();
    if (from_total <= 0.0 || space_left <= 0.0 || want <= 0.0) return 0.0;
    double amt = std::min(std::min(want, from_total), space_left);
    double moved = src.chem * (amt / from_total);
    dst.chem += moved;
    src.chem -= moved;
    return amt;
}

// One solvent-extraction contact (spec §3.3 — the only place selectivity
// happens): the aqueous blob `a` (REO + carrier waste) meets the organic slug
// `o` (REO + W_ORG solvent waste). Per element e:
//     phi[e]  = D[e]·W_org / (W_a + D[e]·W_org)   equilibrium organic share
//     o_star  = (a[e] + o[e]) · phi[e]
//     o_out   = o[e] + E·(o_star − o[e])          Murphree approach, factor E
//     a_out   = a[e] + o[e] − o_out              conservation exact
// The same equation does extraction (feed liquor loading fresh solvent) and
// scrubbing (loaded solvent meeting clean carrier — it UNloads into the
// liquor when o_star < o_in). Mass-conserving to the ton per element, always.
static void sx_exchange(T_Mass& a, T_Mass& o, double E_eff) {
    double W_a  = a.tons();  // aq phase weight (REO + carrier)
    double W_or = o.waste;   // solvent weight riding the slug (constant around the loop)

    for (int e = 0; e < N_ELEMS; e++) {
        double D = SX_D[e] * SX_D_SCALE;
        double phi    = (D * W_or) / (W_a + D * W_or);
        double o_star = (a.elem[e] + o.elem[e]) * phi;
        double o_out  = o.elem[e] + E_eff * (o_star - o.elem[e]);

        double tot = a.elem[e] + o.elem[e];
        if (o_out < 0.0) o_out = 0.0; // FP safety
        if (o_out > tot) o_out = tot;
        o.elem[e] = o_out;
        a.elem[e] = tot - o_out;
    }
}

//////////////////////////////////////////////////////////////////////////////
// RNG: mt19937_64 installed as SIMLIB's base generator. All SIMLIB
// distributions (Exponential, Uniform, Normal, Triag, ...) draw from Random().
// NOTE(SimLib): Triag(mod, min, max) takes the MODE first — the old
// C_World::triangular(lo, mode, hi) had it in the middle. Watch the call sites.
//////////////////////////////////////////////////////////////////////////////
static std::mt19937_64 g_rng;
static double mt_random() {
    return std::generate_canonical<double, 53>(g_rng);
}

//////////////////////////////////////////////////////////////////////////////
// Global stocks (sinks and shared stores live here; server-local stocks are
// members of their processes).
//////////////////////////////////////////////////////////////////////////////
static T_Mass g_dam;        // tailings dam (flotation rejects) — unbounded sink
static T_Mass g_pond;       // residue pond (digest leach residue) — unbounded sink
static T_Mass g_raffinate;  // the unwanted store (La/Ce oxides, E4)
static T_Mass g_product;    // the didymium store (Pr+Nd+Dy) — Zone 4's feed tank
static T_Mass g_additives;  // imported additives — outside the ore chain (no source scheduled)
static T_Mass g_effluent;   // Zone 4: precip mother-liquor REE (1-r of each campaign)
static T_Mass g_slag;       // Zone 4: electrolysis sludge REE ((1-eta) of each campaign)
static T_Mass g_metal;      // Zone 4: didymium metal ingots — Zone 5's feed
static T_Mass g_magnets;    // Zone 5: MAG_OUT — finished sintered magnets (the product)
static T_Mass g_scrap;      // Zone 5: pooled yield losses (swarf, slag, ultrafine, defects)
static T_Mass g_blocks;     // Zone 5: sintered blocks (shared by 2 furnaces + machining)

// Every REO-carrying blob, registered at wiring time. Global element books:
// every ton ever created must still sit in some blob — checked in the report.
static std::vector<T_Mass*> g_blobs;
static void register_blob(T_Mass* m) { g_blobs.push_back(m); }

static double all_reo_tons() {
    double t = 0;
    for (T_Mass* m : g_blobs) t += m->reo();
    return t;
}

//////////////////////////////////////////////////////////////////////////////
// Runtime topology registry — "loop through all nodes, find connections".
//
// The port dissolved the old engine's node graph into Process objects and
// raw T_Mass*/T_Chem_Mass* pointers, leaving nothing to iterate. This
// section rebuilds a graph that stays correct BY CONSTRUCTION when the
// model is extended — every way of expressing a connection IS the act that
// records it (the register_blob precedent: registration lives where it
// cannot be skipped):
//
//   nodes  SimNode base class — constructing a node registers it.
//          Loop: `for (SimNode* n : g_nodes)`.
//   edges  wire() — ONE statement that assigns the pointer member AND
//          records the port, so the wiring can never drift from the record.
//   ports  reads()/writes() — a node declares the blobs it touches inline
//          in its Behavior() (globals like g_product). The declaration
//          travels WITH the node, so a new zone needs no central-table edits.
//   links  control edges without mass (scrum -> supplier, killer -> stage).
//
// Connections are stock-mediated: nodes share blobs, so the graph is the
// bipartite incidence (node, blob, direction). A blob's writers × readers
// give the directed edges (writer --blob--> reader); blobs with writers only
// are sinks, readers only are sources. Movers (truck, belts, pipe, ferries)
// hold an in-port and an out-port on two blobs and chain naturally.
//
// The model never rewires at runtime (kill/repair is state on the node), so
// the graph is valid from the end of wiring for the whole run.
// topology_audit() runs once after wiring and fails loudly on forgotten
// declarations — the conservation-assert philosophy — and topology_dump()
// (the --topology flag) prints the whole thing.
//////////////////////////////////////////////////////////////////////////////

enum E_BlobKind { BK_MASS, BK_CHEM }; // T_Mass vs T_Chem_Mass (unrelated structs)
enum E_Dir      { DIR_IN, DIR_OUT };  // relative to the owning node

struct T_Port { // one declared node <-> blob touch
    void*       blob;  // the stock (T_Mass* or T_Chem_Mass*)
    E_BlobKind  kind;
    E_Dir       dir;
    const char* label; // the member role ("pad", "crusher_feed", ...)
};

class SimNode; // fwd — ports and links are defined on the class below

static std::vector<SimNode*> g_nodes; // every node, in creation order

class SimNode : public Process {
  public:
    const char* node_kind;   // class name, for dumps
    bool        observer;    // touches nothing by design (reporters)
    std::vector<T_Port> ports;               // blob-mediated connections
    std::vector<std::pair<SimNode*, const char*>> links; // control edges

    SimNode(const char* kind, bool observer_ = false)
        : node_kind(kind), observer(observer_) { g_nodes.push_back(this); }

    // Port declaration — the node states what it touches. Inline globals and
    // own members: from the constructor. Other nodes' members: at the wiring
    // site in main(), after their owner exists.
    void reads (T_Mass& b,      const char* label) { ports.push_back({&b, BK_MASS, DIR_IN,  label}); }
    void writes(T_Mass& b,      const char* label) { ports.push_back({&b, BK_MASS, DIR_OUT, label}); }
    void reads (T_Chem_Mass& b, const char* label) { ports.push_back({&b, BK_CHEM, DIR_IN,  label}); }
    void writes(T_Chem_Mass& b, const char* label) { ports.push_back({&b, BK_CHEM, DIR_OUT, label}); }

    // Single-statement wiring: assign the member AND record the port — the
    // assignment cannot drift from the topology record.
    void wire(T_Mass*& member, T_Mass* target, E_Dir dir, const char* label) {
        member = target;
        ports.push_back({target, BK_MASS, dir, label});
    }
    void wire(T_Chem_Mass*& member, T_Chem_Mass* target, E_Dir dir, const char* label) {
        member = target;
        ports.push_back({target, BK_CHEM, dir, label});
    }
    // Control wiring (no blob): assign a node-typed member AND record the
    // control edge — the scrum's supplier, the killer's stage.
    template <class N> void wire(N*& member, N* target, const char* label) {
        static_assert(std::is_base_of<SimNode, N>::value, "wire: node-typed member");
        member = target;
        links.push_back({target, label});
    }
};

// Chem blobs (the acid streams) are outside the REO books; the topology audit
// still wants them registered so chem ports can be verified.
static std::vector<T_Chem_Mass*> g_chem_blobs;
static void register_chem_blob(T_Chem_Mass* m) { g_chem_blobs.push_back(m); }

// Blob names for the dumps (cosmetic — the join key is the blob pointer).
static std::map<const void*, std::string> g_blob_names;
static void name_blob(const void* b, const char* nm) { g_blob_names[b] = nm; }
static const char* blob_name(const void* b) {
    auto it = g_blob_names.find(b);
    return it == g_blob_names.end() ? "?" : it->second.c_str();
}

// A derived directed connection: `from` pushes into the blob, `to` pulls
// from it (writer --via--> reader). Query: topology_edges().
struct T_Edge { SimNode* from; SimNode* to; const void* blob; const char* via; };

static std::string node_label(const SimNode* n) {
    return n->HasName() ? n->Name() : std::string(n->node_kind);
}

static bool same_blob(const T_Port& a, const T_Port& b) {
    return a.blob == b.blob && a.kind == b.kind;
}

// All connections, derived on demand from the port declarations.
static std::vector<T_Edge> topology_edges() {
    std::vector<T_Edge> edges;
    for (SimNode* w : g_nodes)
        for (const T_Port& pw : w->ports) {
            if (pw.dir != DIR_OUT) continue;
            for (SimNode* r : g_nodes) {
                if (r == w) continue; // self-touches are internal state
                for (const T_Port& pr : r->ports)
                    if (pr.dir == DIR_IN && same_blob(pw, pr))
                        edges.push_back({w, r, pw.blob, pr.label});
            }
        }
    return edges;
}

// Full graph dump (the --topology flag): nodes with their ports/control
// links, the derived edges, and the terminal blobs (sinks and sources).
static void topology_dump() {
    Print("== topology: %d nodes ==\n", (int)g_nodes.size());
    for (SimNode* n : g_nodes) {
        Print("node %s%s\n", node_label(n).c_str(), n->observer ? "  (observer)" : "");
        for (const T_Port& p : n->ports)
            Print("   %-3s %-16s %s\n", p.dir == DIR_IN ? "in" : "out",
                  p.label, blob_name(p.blob));
        for (const auto& l : n->links)
            Print("   ctl %-16s -> %s\n", l.second, node_label(l.first).c_str());
    }
    std::vector<T_Edge> edges = topology_edges();
    Print("== topology: %d connections ==\n", (int)edges.size());
    for (const T_Edge& e : edges) {
        // The stock is the connection — prefer its name, fall back to the
        // reader's port role when the blob was never named.
        const char* via = blob_name(e.blob);
        if (!strcmp(via, "?")) via = e.via;
        Print("   %s --%s--> %s\n", node_label(e.from).c_str(), via,
              node_label(e.to).c_str());
    }
    // Terminal blobs: writers only (sinks) and readers only (sources).
    std::vector<const void*> listed;
    for (SimNode* n : g_nodes)
        for (const T_Port& p : n->ports) {
            bool seen = false;
            for (const void* b : listed) if (b == p.blob) { seen = true; break; }
            if (seen) continue;
            listed.push_back(p.blob);
            int n_out = 0, n_in = 0;
            for (SimNode* m : g_nodes)
                for (const T_Port& q : m->ports)
                    if (same_blob(p, q)) { if (q.dir == DIR_OUT) n_out++; else n_in++; }
            if (n_out > 0 && n_in == 0) // a sink: every writer gets a line
                for (SimNode* w : g_nodes)
                    for (const T_Port& q : w->ports)
                        if (q.dir == DIR_OUT && same_blob(p, q))
                            Print("   %s --%s--> [sink %s]\n", node_label(w).c_str(),
                                  q.label, blob_name(p.blob));
            if (n_in > 0 && n_out == 0) // a source: every reader gets a line
                for (SimNode* r : g_nodes)
                    for (const T_Port& q : r->ports)
                        if (q.dir == DIR_IN && same_blob(p, q))
                            Print("   [source %s] --%s--> %s\n", blob_name(p.blob),
                                  q.label, node_label(r).c_str());
        }
}

// Fail-loud checks, run once after wiring: a forgotten declaration is a bug
// now, not a silent hole in the graph (the conservation-assert philosophy).
static void topology_audit() {
    int problems = 0;
    for (SimNode* n : g_nodes) {
        for (const T_Port& p : n->ports) {
            bool known = false;
            if (p.kind == BK_MASS) {
                for (T_Mass* m : g_blobs) if (m == p.blob) { known = true; break; }
            } else {
                for (T_Chem_Mass* m : g_chem_blobs) if (m == p.blob) { known = true; break; }
            }
            if (!known) {
                Print("[topology] %s: port '%s' targets an unregistered blob — "
                      "register it (the books must stay complete)\n",
                      node_label(n).c_str(), p.label);
                problems++;
            }
        }
        if (!n->observer && n->ports.empty() && n->links.empty()) {
            Print("[topology] %s declares no ports/links — forgot the topology "
                  "declarations, or mark it an observer\n", node_label(n).c_str());
            problems++;
        }
    }
    if (problems) { Abort(); }
    std::vector<T_Edge> edges = topology_edges();
    Print("topology: %d nodes, %d connections, %d mass blobs, %d chem blobs "
          "(audit ok)\n", (int)g_nodes.size(), (int)edges.size(),
          (int)g_blobs.size(), (int)g_chem_blobs.size());
}

//////////////////////////////////////////////////////////////////////////////
// SIMLIB service resources + statistics.
//
// The assignment's "obslužné zdroje" (the digest units, the cascade stages…)
// map to Facilities: each server seizes its own facility for the duration of
// a batch/contact, so the Facility's TStat is the busy/broken fraction. No
// queue ever forms (one process per server), which is honest — the plant is
// rate- and batch-limited, not contention-limited.
//
// The two slug buffers whose whole-slug discipline caps the solvent loop's
// flux are integer-capacity Stores (slug counts 0/1/2). Mass still lives in
// the T_Mass blobs; the Store mirrors the slug count and reports occupancy.
//////////////////////////////////////////////////////////////////////////////
static Facility F_CRUSHER ("Crusher");
static Facility F_FLOT    ("Flotation");
static Facility F_DIGEST  ("Acid digest");
static Facility F_STRIP   ("SX strip");
static Facility F_PRECIP  ("Oxalate precipitation");
static Facility F_CALCINE ("Oxide calcination");
static Facility F_MILL    ("HD + jet mill + press");
static Facility F_MACH    ("Machining line");
static Facility F_SCRAP   ("Scrap dissolution");

// Slug-buffer mirrors (SIMLIB Stores, integer slug counts — 0/1/2 slugs).
// The loaded buffer's writer is the loaded ferry (its dump gate allows ≤ 2
// buffered slugs), its reader is the strip. The barren bank's writer is the
// strip (the serialization gate: b0 buffers two slugs — strip batches
// pipelined with the barren ferry's shuttles), its reader is the barren ferry.
static Store ST_LOADED ("SX loaded-organic buffer [slugs]", 2);
static Store ST_BARREN ("SX barren-organic bank [slugs]", 2);

// Stock statistics — sampled once per simulated day by DailySampler.
static TStat S_PAD      ("ROM pad level [t]");
static TStat S_TRUCK    ("Truck box level [t]");
static TStat S_CRFEED   ("Crusher feed bin [t]");
static TStat S_CRSURGE  ("Crusher surge stock [t]");
static TStat S_FLOTFEED ("Flotation feed tank [t]");
static TStat S_QCONC    ("Concentrate store Q_CONC [t]");
static TStat S_DIGFEED  ("Digest feed storage [t]");
static TStat S_PLS      ("PLS tank [t REO]");
static TStat S_DAYTANK  ("Digest acid day tank [t]");
static TStat S_CHEMTANK ("Chemical tank farm [t]");
static TStat S_BELTS    ("All belt/pipe cells, in transit [t]");
static TStat S_TRAIN    ("SX train REO inventory [t]");
static TStat S_PRODUCT  ("Product store [t REO]");
static TStat S_RAFF     ("Raffinate store [t REO]");
static TStat S_DOWNCNT  ("SX stages DOWN [#]");
static TStat S_OXSILO   ("Oxalic-acid silo [t]");
static TStat S_CAKE     ("Oxalate cake store [t]");
static TStat S_OXIDE    ("Didymium oxide store [t]");
static TStat S_METAL    ("Didymium metal store [t]");
static TStat S_REDDOWN  ("Reduction furnaces DOWN [#]");
static TStat S_ALLOY    ("Alloy flake store [t]");
static TStat S_GREEN    ("Green compact store [t]");
static TStat S_BLOCKS   ("Sintered blocks store [t]");
static TStat S_MAGNETS  ("Finished magnets store [t]");
static TStat S_SCRAP    ("Scrap store [t]");
static TStat S_ADDSTOCK ("Dy additive stock [t]");

// Batch statistics — recorded at every strip batch completion.
static Stat      ST_BATCH_TONS   ("SX strip batch size [t REO]");
static Stat      ST_BATCH_PURITY ("SX strip batch purity (Pr+Nd+Dy)/REO");
static Histogram H_BATCH_PURITY  ("SX batch purity histogram", 0.90, 0.005, 20);

// Zone-4 batch statistics — recorded at every furnace campaign completion.
static Stat ST_RED_BATCH ("Reduction batch metal [t]");
static Stat ST_RED_YIELD ("Reduction yield eta");

// Zone-5 batch statistics — recorded at every machining lot completion.
static Stat ST_MAG_BATCH ("Machining lot magnets [t]");
static Stat ST_MAG_YIELD ("Machining yield");

//////////////////////////////////////////////////////////////////////////////
// Process priorities: at equal model time SIMLIB runs higher Priority first.
// These mirror the old engine's node-creation (= tick sweep) order, so
// same-timestamp races resolve the same way (e.g. the day-1 supplier slot
// runs before the day-1 scrum, so the first delivery lands on day 8).
//////////////////////////////////////////////////////////////////////////////
enum {
    P_MINER = 60, P_CHEMSRC = 59, P_SCRUM = 58, P_DISRUPT = 57,
    P_TRUCK = 56, P_CRUSHER = 55, P_BELT_ORE = 54, P_FLOT = 53,
    P_BELT_CONC = 52, P_PIPE = 51, P_DIGEST = 50, P_BELT_PLS = 49,
    P_STAGE_BASE = 48, // stages get P_STAGE_BASE - i (i < MAX_STAGES)
    P_STRIP = 14, P_FERRY1 = 13, P_FERRY2 = 12, P_FERRY3 = 11,
    P_PUMP = 10, P_KILLER = 9, P_REPORTER = 8, P_SAMPLER = 7,
    // Zone 4 (and 5): free slots below the sampler band; downstream of the
    // SX chain in flow order (upstream runs first at equal timestamps —
    // the same convention as the 60..7 ladder above). Negative values are
    // legal (stage priorities already go negative for N > 48); theoretical
    // priority collision only with --stages ≳ 44 (same-instant race order).
    P_OXSUP = 6, P_PRECIP = 5, P_CALCINE = 4, P_REDUCT = 3,
    P_ADDSUP = 2, P_ALLOY = 1, P_MILL = 0,
    P_SINTER = -1, P_MACH = -2, P_SCRAP = -3,
};

//////////////////////////////////////////////////////////////////////////////
// Miner — digs ore batches onto the ROM pad.
// The RNG draws still happen every cycle even when the batch cannot land
// (full pad), exactly like the old engine — only the deposit is skipped.
//////////////////////////////////////////////////////////////////////////////
class Miner : public SimNode {
  public:
    T_Mass pad;              // the ROM pad (this node's stock), cap 500 t
    double reo_mined = 0;    // global books: everything this mine ever dug
                             // (the conservation assert's first book)
    Miner() : SimNode("Miner") {
        pad.max_tons = ROM_PAD_CAP;
        Priority = P_MINER;
        writes(pad, "ROM pad"); // the mine's only stock — the truck pulls it
    }
    void Behavior() {
        double grade = GRADE_MEAN; // AR(1) state, persists across batches
        double speed = 1.0;        // pace multiplier (nominal before first dig)
        for (;;) {
            Wait(Exponential(ARRIVAL_MEAN / speed));

            // Truckload mass, simplest bounded draw.
            double tons = Uniform(TONS_IN_BASKET_MIN, TONS_IN_BASKET_MAX);

            // Grade of received ore. AR(1): g = MEAN + PHI·(g−MEAN) + ε.
            grade = GRADE_MEAN + GRADE_PHI * (grade - GRADE_MEAN)
                  + Normal(0.0, GRADE_INNOV_SD);
            if (grade < GRADE_MIN) grade = GRADE_MIN;
            if (grade > GRADE_MAX) grade = GRADE_MAX;

            // A full pad stops the dig — the throttle already slows the mine
            // near target, this is the hard stop (same pattern as the chem
            // supplier's full tank farm). Draws still happen.
            if (pad.tons() + tons <= pad.max_tons) {
                double reo = 0;
                for (int el = 0; el < N_ELEMS; el++) {
                    double add = tons * grade * BASKET[el];
                    pad.elem[el] += add;
                    reo += add;
                }
                pad.waste += tons - reo;
                reo_mined += reo;    // the conservation assert's first book
            }

            // Mine throttles against its own stockpile: pad near target runs
            // at nominal pace, a full pad slows the mine, a dry pad speeds up.
            double stock = pad.tons();
            speed = std::clamp(STOCK_TARGET / stock, MINE_SPEED_MIN, MINE_SPEED_MAX);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Haul truck — state machine mine ⇄ crusher, one truckload at a time.
// Old-engine semantics kept exactly: load ONCE (partial or full, whatever the
// pad holds), drive 1 h; dump whatever fits into the crusher feed bin and
// drive home even with a residual load (the residual tops up at the mine).
//////////////////////////////////////////////////////////////////////////////
class HaulTruck : public SimNode {
  public:
    enum E_State { TRUCK_LOAD, TRUCK_HAUL, TRUCK_TRAVEL_TO_MINE, TRUCK_TRAVEL_TO_EXTRACTION };
    T_Mass box;            // the truck box, cap = one truckload
    E_State state = TRUCK_LOAD;
    T_Mass* pad;           // the mine's ROM pad
    T_Mass* crusher_feed;  // the crusher's feed bin
    // pad (in) and crusher_feed (out) are wired in main() — see wire() there.
    HaulTruck() : SimNode("HaulTruck") { box.max_tons = TRUCK_CAPACITY; Priority = P_TRUCK; }
    void Behavior() {
        for (;;) switch (state) {
        case TRUCK_LOAD:
            // A full truck drives on (within tolerance — a capped stock can
            // walk an ulp past its cap through FP rounding of partial moves).
            if (box.tons() >= box.max_tons - TRUCK_BOX_EPSILON) {
                state = TRUCK_TRAVEL_TO_EXTRACTION;
                continue; // state flip only — arrival handled this instant
            }
            // Loads whatever is on the pad, up to capacity; a partial load
            // departs immediately (no waiting for a full one).
            if (mass_move(*pad, box, TRUCK_CAPACITY) > 0.0) {
                state = TRUCK_TRAVEL_TO_EXTRACTION;
                Wait(TRUCK_DRIVE_TIME);
            } else {
                Wait(POLL); // pad empty — wait for the miner
            }
            break;
        case TRUCK_HAUL:
            if (box.tons() <= TRUCK_BOX_EPSILON) {
                state = TRUCK_TRAVEL_TO_MINE;
                continue;
            }
            // Dumps into the crusher's feed stock; a full bin means a partial
            // dump and the truck drives home with the rest (old-engine quirk).
            if (mass_move(box, *crusher_feed, box.tons()) > 0.0) {
                state = TRUCK_TRAVEL_TO_MINE;
                Wait(TRUCK_DRIVE_TIME);
            } else {
                Wait(POLL); // feed bin full — wait for room
            }
            break;
        case TRUCK_TRAVEL_TO_MINE:
            state = TRUCK_LOAD;
            break; // the old travel tick did the same flip, same instant
        case TRUCK_TRAVEL_TO_EXTRACTION:
            state = TRUCK_HAUL;
            break;
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Crusher — rate server. Takes the whole feed bin as one batch, crushes at
// U(66.7, 100) t/h, releases into the surge stock (gated on its capacity).
//////////////////////////////////////////////////////////////////////////////
class Crusher : public SimNode {
  public:
    T_Mass feed, wip, out; // feed bin / chamber / surge stock
    bool busy = false;
    Crusher() : SimNode("Crusher") {
        feed.max_tons = CRUSHER_FEED_CAP;
        wip.max_tons  = CRUSHER_WIP_CAP;
        out.max_tons  = CRUSHER_OUT_CAP;
        Priority = P_CRUSHER;
        reads(feed, "feed bin"); writes(out, "surge"); // wip: internal charge
        name_blob(&feed, "crusher feed"); name_blob(&out, "crusher surge");
        register_blob(&feed); register_blob(&wip); register_blob(&out);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                // DONE_BLOCKED: surge full — hold the finished batch inside.
                if (out.tons() + wip.tons() < out.max_tons) {
                    mass_move(wip, out, HUGE_VAL);
                    busy = false;
                    F_CRUSHER.Release(this);
                    Wait(POLL);
                } else {
                    Wait(POLL);
                }
            } else {
                double tons = feed.tons();
                if (tons <= 0.0) { Wait(POLL); continue; }
                double rate = Uniform(CRUSHER_MIN_RATE, CRUSHER_MAX_RATE);
                F_CRUSHER.Seize(this);
                mass_move(feed, wip, HUGE_VAL);
                Wait(tons / rate * HOUR);
                busy = true;
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Conveyor (ore, concentrate, PLS) — the circular-buffer belt.
// Every BELT_TICK: discharge the read cell into the downstream stock (partial
// discharge allowed, the cell drains over ticks while the destination is
// full), fill the cell behind the read head from the upstream out-stock up to
// the cell cap, then advance the head only if the read cell emptied.
//////////////////////////////////////////////////////////////////////////////
class Conveyor : public SimNode {
  public:
    T_Mass belt[MAX_BELT_CELLS];
    int head = 1;
    T_Mass* src_out; // upstream out-stock we pull from
    T_Mass* dst;     // downstream stock we discharge into
    Conveyor(const char* name, T_Mass* src, T_Mass* dst_) : SimNode("Conveyor") {
        SetName(std::string(name));
        for (int i = 0; i < MAX_BELT_CELLS; i++) belt[i].max_tons = BELT_CELL_CAP;
        // wire() assigns AND records: the belt's two ends are its topology.
        // A dst wired later (nullptr here) is wire()'d at its main() site.
        if (src)  wire(src_out, src,  DIR_IN,  "upstream");
        if (dst_) wire(dst,     dst_, DIR_OUT, "downstream");
        for (int i = 0; i < MAX_BELT_CELLS; i++) register_blob(&belt[i]);
    }
    void Behavior() {
        for (;;) {
            int read_head  = head % MAX_BELT_CELLS;
            int write_head = (head + MAX_BELT_CELLS - 1) % MAX_BELT_CELLS;
            // Sending (clamped partial — a full destination stalls the head).
            mass_move(belt[read_head], *dst, belt[read_head].tons());
            // Receiving: top the cell behind the head up to its cap.
            mass_move(*src_out, belt[write_head], belt[write_head].max_tons);
            // Advance only past an empty read cell (the old head-increment gate).
            if (belt[read_head].tons() <= 0.0) head++;
            Wait(BELT_TICK);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Chem pipe — the same belt mechanics for the acid stream (T_Chem_Mass cells).
//////////////////////////////////////////////////////////////////////////////
class ChemPipe : public SimNode {
  public:
    T_Chem_Mass belt[MAX_BELT_CELLS];
    int head = 1;
    T_Chem_Mass* src_tank;
    T_Chem_Mass* dst_tank;
    ChemPipe() : SimNode("ChemPipe") { // src/dst tanks wired in main()
        for (int i = 0; i < MAX_BELT_CELLS; i++) belt[i].max_tons = BELT_CELL_CAP;
        Priority = P_PIPE;
    }
    void Behavior() {
        for (;;) {
            int read_head  = head % MAX_BELT_CELLS;
            int write_head = (head + MAX_BELT_CELLS - 1) % MAX_BELT_CELLS;
            mass_move_chem(belt[read_head], *dst_tank, belt[read_head].tons());
            mass_move_chem(*src_tank, belt[write_head], belt[write_head].max_tons);
            if (belt[read_head].tons() <= 0.0) head++;
            Wait(BELT_TICK);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Flotation — rate server + mass map (see the constant block above).
//////////////////////////////////////////////////////////////////////////////
class Flotation : public SimNode {
  public:
    T_Mass feed, wip, out; // conditioner feed / circuit / Q_CONC
    bool busy = false;
    Flotation() : SimNode("Flotation") {
        feed.max_tons = FLOT_FEED_CAP;
        wip.max_tons  = FLOT_WIP_CAP;
        out.max_tons  = Q_CONC_CAP;
        Priority = P_FLOT;
        reads(feed, "feed"); writes(out, "Q_CONC"); writes(g_dam, "tailings");
        name_blob(&feed, "flotation feed"); name_blob(&out, "Q_CONC");
        register_blob(&feed); register_blob(&wip); register_blob(&out);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                // DONE_BLOCKED: Q_CONC full — hold the finished campaign
                // inside; the concentrate belt's pulls drain it. Sized by the
                // concentrate share the map actually lands in out — the rest
                // goes to the dam, so raw wip tons would over-block.
                double conc_in = wip.reo() * FLOTATION_MID_RECOVERY / CONC_GRADE;
                if (out.tons() + conc_in > out.max_tons) { Wait(POLL); continue; }

                double r = Triag(FLOTATION_MID_RECOVERY, FLOTATION_MIN_RECOVERY,
                                 FLOTATION_MAX_RECOVERY);
                double rec = 0;
                for (int el = 0; el < N_ELEMS; el++) {
                    g_dam.elem[el] += wip.elem[el] * (1.0 - r);
                    wip.elem[el] *= r;
                    rec += wip.elem[el];
                }
                double conc_mass = rec / CONC_GRADE;
                double gangue_to_conc = conc_mass - rec;
                g_dam.waste += wip.waste - gangue_to_conc;
                wip.waste = gangue_to_conc;

                mass_move(wip, out, HUGE_VAL);
                busy = false;
                F_FLOT.Release(this);
                Wait(POLL);
            } else {
                double tons = feed.tons();
                if (tons <= 0.0) { Wait(POLL); continue; }
                double cap = Triag(FLOTATION_MID_CAPACITY, FLOTATION_MIN_CAPACITY,
                                   FLOTATION_MAX_CAPACITY);
                F_FLOT.Seize(this);
                mass_move(feed, wip, HUGE_VAL);
                Wait(tons / cap * HOUR);
                busy = true;
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Digest — batch kiln + leach. Combines concentrate with H2SO4 (acid burned
// at ratio a per ton of batch); the leach dissolves r of the REO into
// pregnant leach solution, residue reports to the pond.
//////////////////////////////////////////////////////////////////////////////
class Digest : public SimNode {
  public:
    T_Mass feed, wip, out;  // feed storage / kiln+leach / PLS tank
    T_Chem_Mass acid;       // acid day tank, refilled by the pipe
    double burned = 0;      // cumulative acid burn — what the scrum reads for
                            // its trailing-burn term (this is where acid burns)
    bool busy = false;
    Digest() : SimNode("Digest") {
        feed.max_tons = DIGEST_FEED_CAP;
        wip.max_tons  = DIGEST_WIP_CAP;
        out.max_tons  = DIGEST_MAX_PLS;
        acid.max_tons = DIGEST_DAY_TANK;
        Priority = P_DIGEST;
        reads(feed, "feed"); reads(acid, "acid day tank");
        writes(out, "PLS"); writes(g_pond, "leach residue");
        name_blob(&feed, "digest feed"); name_blob(&out, "PLS tank");
        name_blob(&acid, "acid day tank");
        register_blob(&feed); register_blob(&wip); register_blob(&out);
        register_chem_blob(&acid);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                // DONE_BLOCKED: PLS tank full — hold the batch inside.
                if (out.tons() + wip.reo() <= out.max_tons) {
                    double r = Triag(DIGEST_R_MID, DIGEST_R_MIN, DIGEST_R_MAX);
                    for (int el = 0; el < N_ELEMS; el++) {
                        g_pond.elem[el] += wip.elem[el] * (1.0 - r);
                        wip.elem[el] *= r;
                    }
                    g_pond.waste += wip.waste;
                    wip.waste = 0;
                    mass_move(wip, out, HUGE_VAL);
                    busy = false;
                    F_DIGEST.Release(this);
                    Wait(POLL);
                } else {
                    Wait(POLL);
                }
            } else {
                double feed_tons = feed.tons();
                double a = Triag(DIGEST_A_MID, DIGEST_A_MIN, DIGEST_A_MAX);
                double tons = std::min(std::min(feed_tons, DIGEST_MAX_CAMPAIGN),
                                       acid.tons() / a);
                // Proceed to batch and digest.
                if (feed_tons >= DIGEST_MIN_CAMPAIGN && tons >= DIGEST_MIN_CAMPAIGN) {
                    F_DIGEST.Seize(this);
                    mass_move(feed, wip, tons);
                    acid.chem -= a * tons;
                    // The burn bookkeeping lives here — that is what the scrum
                    // reads for its trailing-burn term.
                    burned += a * tons;
                    double rate = Triag(DIGEST_RATE_MID, DIGEST_RATE_MIN, DIGEST_RATE_MAX);
                    Wait(tons / rate * HOUR);
                    busy = true;
                } else {
                    Wait(POLL);
                }
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Chem supplier — fixed weekly timetable: one delivery slot every 7 d, each
// slot unloads chem_cars x 85 t. A disruption slips the slot to recovery —
// lost volume is not made up. A full tank farm waits out the slot.
//////////////////////////////////////////////////////////////////////////////
class ChemSupplier : public SimNode {
  public:
    T_Chem_Mass tank;   // the acid tonnage itself, cap = tank farm
    i64 chem_cars = 0;  // cars per delivery string (set by the scrum)
    double disrupted_until = -1.0; // active supply-event horizon — written by
                                   // the disruption clock, read by the timetable
    ChemSupplier() : SimNode("ChemSupplier") {
        tank.max_tons = CHEM_TANK_CAP;
        Priority = P_CHEMSRC;
        writes(tank, "tank farm");
        name_blob(&tank, "acid tank farm");
        register_chem_blob(&tank);
    }
    void Behavior() {
        Wait(DAY); // first slot at day 1, like the old init (next_tick = 1 DAY)
        for (;;) {
            // The timetable is the railway's: a disruption suspends the stream
            // and the slot fires at recovery, after which the cadence resumes.
            while (Time < disrupted_until) Wait(disrupted_until - Time);
            double tons = chem_cars * CHEM_LOT_TONS;
            if (chem_cars > 0 && tank.chem + tons <= tank.max_tons)
                tank.chem += tons;
            // else: the slot is skipped (contract not set, or a full farm wait)
            Wait(CHEM_DELIVERY_PERIOD);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Chem scrum — the S&OP loop (see the constant block above).
//////////////////////////////////////////////////////////////////////////////
class ChemScrum : public SimNode {
  public:
    double chem_burned_at_scrum = 0; // acid-burn snapshot at the last scrum
    double chem_last_scrum      = 0; // when the last scrum happened
    ChemSupplier* src; // the supplier (tank level, contract)
    Digest* dig;      // the burn counter's owner (trailing-burn term)
    ChemScrum() : SimNode("ChemScrum") { Priority = P_SCRUM; }
    // src (supplier) and dig (burn book) are ctrl-wired in main().
    void Behavior() {
        Wait(DAY); // first scrum at day 1 (old init), after the supplier's slot
        for (;;) {
            double window = std::max(1.0, Time - chem_last_scrum); // days
            double burn = (dig->burned - chem_burned_at_scrum) / window; // t/d
            double want = burn + (CHEM_TARGET - src->tank.chem) / CHEM_CATCHUP_DAYS;

            i64 cars = (i64)std::llround(want * (CHEM_DELIVERY_PERIOD / DAY) / CHEM_LOT_TONS);
            i64 lo   = (want > 0.0) ? 1 : 0; // a live contract ships at least one car
            src->chem_cars = std::clamp(cars, lo, CHEM_MAX_CARS);

            chem_burned_at_scrum = dig->burned;
            chem_last_scrum = Time;
            Wait(CHEM_SCRUM_PERIOD);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Chem disruption — the market/logistics hazard. Onsets are a renewal process
// (Exp gaps); each suspends the supplier's stream for a lognormal duration.
//////////////////////////////////////////////////////////////////////////////
class ChemDisruption : public SimNode {
  public:
    ChemSupplier* src; // whose timetable gets suspended
    ChemDisruption() : SimNode("ChemDisruption") { Priority = P_DISRUPT; }
    // src is ctrl-wired in main() (the suspension edge has no mass).
    void Behavior() {
        for (;;) {
            Wait(Exponential(CHEM_EVENT_MEAN));
            src->disrupted_until = Time + CHEM_DISRUPT_MEDIAN * Logar(0.0, CHEM_DISRUPT_SIGMA);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Zone-3 layout: each stage is a liquor tank L(i), a sponge tank O(i) and a
// mixer M(i). The mixer is the only processor, and a pass-through: it pulls
// the liquor charge (wip) and one slug's share of the sponge tank (mass) from
// its two tanks, mixes/settles, then pushes the settled results straight to
// the next stores — liquor to L(i+1), sponge to O(i-1). No internal banks:
// the tanks are the buffers. Tanks are indexed 0-based in train order.
//////////////////////////////////////////////////////////////////////////////
constexpr int MAX_STAGES = 160; // priorities P_STAGE_BASE - i stay in signed char
static T_Mass g_liq[MAX_STAGES]; // liquor tanks L(i)
static T_Mass g_spg[MAX_STAGES]; // sponge tanks O(i)

class SxStage;
class SxStrip;
class SxFerry;
class ScrubPump;

static SxStage*  g_mixer[MAX_STAGES];
static SxStrip*  g_strip;
static SxFerry*  g_ferry_loaded;   // stage 1 org_out -> strip
static SxFerry*  g_ferry_barren;   // strip barren out -> stage N org_in
static SxFerry*  g_ferry_recycle;  // strip off-spec liquor -> stage F aq_in
static ScrubPump* g_pump;

class Miner*          g_miner;
class HaulTruck*      g_truck;
class Crusher*        g_crusher;
class Flotation*      g_flot;
class ChemPipe*       g_pipe;
class Digest*         g_digest;
class Conveyor*       g_belt_ore;  // crusher surge -> flotation feed
class Conveyor*       g_belt_conc; // Q_CONC -> digest feed
class Conveyor*       g_belt_pls;  // PLS tank -> stage F liquor tank
class ChemSupplier*   g_chem;
class ChemScrum*      g_scrum;
class ChemDisruption* g_disrupt;
class OxSupplier*     g_oxsup;     // Zone 4: oxalic-acid stream
class Precip*         g_precip;    // Zone 4: oxalate precipitation
class Calcine*        g_calcine;   // Zone 4: oxide calcination
class ReductFurnace*   g_furnace[6]; // Zone 4: the reduction potline
class AdditiveSupplier* g_addsup;   // Zone 5: imported Dy metal
class AlloyFurnace*    g_alloy;    // Zone 5: VIM melt + strip caster
class MillPress*       g_mill;     // Zone 5: HD + jet mill + press
class SinterFurnace*    g_sinter[2]; // Zone 5: vacuum sinter + anneal
class Machining*       g_mach;     // Zone 5: slicing/grinding/coating
class ScrapLoop*       g_scraploop; // Zone 5: swarf dissolution -> liquor

//////////////////////////////////////////////////////////////////////////////
// SX ferry — timer+move pipes with τ > 0 (spec §3.1). Ferries are the only
// movers of whole organic slugs around the closed solvent loop:
//   loaded  : pulls stage 1's org_out, dumps into the strip's loaded buffer
//   barren  : pulls the strip's barren out, dumps into stage N's org_in
//   recycle : off-spec liquor pushed by the strip, dumps into stage F's aq_in
//////////////////////////////////////////////////////////////////////////////
class SxFerry : public SimNode {
  public:
    enum E_State { FERRY_AT_SRC, FERRY_TO_DST, FERRY_AT_DST, FERRY_TO_SRC };
    enum E_Kind  { FERRY_LOADED, FERRY_BARREN, FERRY_RECYCLE };
    E_Kind kind;
    double tau;    // one-way transfer time
    T_Mass hold;   // cargo
    E_State state = FERRY_AT_SRC;
    T_Mass* src_blob; // pull side (loaded: stage-1 sponge tank; barren: strip org bank)
    T_Mass* dst_blob; // dump side
    SxFerry(E_Kind k, double tau_, const char* name)
        : SimNode("SxFerry"), kind(k), tau(tau_) {
        SetName(std::string(name));
        hold.max_tons = (k == FERRY_RECYCLE) ? SX_RECYCLE_FERRY_CAP : HUGE_VAL;
        Priority = (k == FERRY_LOADED) ? P_FERRY1 : (k == FERRY_BARREN) ? P_FERRY2 : P_FERRY3;
        // The recycle ferry's cargo is PUSHED into its hold by the strip —
        // the hold is the strip's dump side, so it is a real in-port.
        // src/dst blobs are wired in main().
        if (k == FERRY_RECYCLE) reads(hold, "off-spec cargo");
        register_blob(&hold);
    }
    void Behavior() {
        for (;;) switch (state) {
        case FERRY_AT_SRC:
            if (kind == FERRY_RECYCLE) {
                // The strip pushes off-spec liquor into our hold; depart once
                // loaded (the strip's own drains generate the cargo).
                if (hold.tons() >= SX_RECYCLE_MIN_LOAD) {
                    state = FERRY_TO_DST;
                    Wait(tau);
                } else {
                    Wait(POLL);
                }
                break;
            }
            // Pull one whole slug from the source buffer (loaded: stage 1's
            // sponge tank, barren: the strip's barren bank) and depart the
            // moment the pull lands. A partial source blob is never pulled:
            // the ≥ W_ORG gate waits for a whole slug.
            if (src_blob->waste >= SX_W_ORG - SX_EPS && hold.waste <= SX_EPS) {
                double one = src_blob->tons() * (SX_W_ORG / src_blob->waste);
                mass_move(*src_blob, hold, one);
                if (kind == FERRY_BARREN) ST_BARREN.Leave(1);
                state = FERRY_TO_DST;
                Wait(tau);
            } else {
                Wait(POLL);
            }
            break;
        case FERRY_TO_DST:
            state = FERRY_AT_DST;
            break; // arrival — act this instant
        case FERRY_AT_DST: {
            // Dump gates (these buffers' only writer is this ferry, so the
            // gate cannot go stale between check and move):
            //   loaded:  the strip's loaded buffer holds ≤ 1 buffered slug
            //   barren: stage N's org_in must be empty
            //   recycle: the whole off-spec batch must fit stage F's aq_in
            bool room = false;
            if      (kind == FERRY_LOADED)  room = dst_blob->waste <= SX_W_ORG + SX_EPS;
            else if (kind == FERRY_BARREN)  room = dst_blob->tons() <= SX_EPS;
            else                            room = dst_blob->tons() + hold.tons()
                                                 <= dst_blob->max_tons;
            if (room && hold.tons() > SX_EPS) {
                mass_move(hold, *dst_blob, hold.tons());
                if (kind == FERRY_LOADED) ST_LOADED.Enter(this, 1);
                state = FERRY_TO_SRC;
                Wait(tau);
            } else {
                Wait(POLL); // blocked → retry; the blocking party self-schedules
            }
            break;
        }
        case FERRY_TO_SRC:
            state = FERRY_AT_SRC;
            break;
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// SX stage mixer — one contact cycle of a mixer-settler bank.
// States: S_IDLE (starved, polls), S_FINISH (in contact / settled, draining),
// S_DOWN (failed or killed: blobs held, nothing passes — state, not rewiring).
//////////////////////////////////////////////////////////////////////////////
class SxStage : public SimNode {
  public:
    enum E_State { S_IDLE, S_FINISH, S_DOWN };
    int idx; // 0-based stage number
    const T_Config& cfg; // experiment knobs: stage TBF/TTR, kill repair date
    T_Mass wip;  // the liquor charge: in contact, then settled
    T_Mass mass; // the sponge slug: in contact, then settled
    E_State state = S_IDLE;
    E_State prev_state = S_IDLE; // state to resume after a kill DOWN
    bool sx_reequil = false;     // first cycle after repair runs at E/2
    bool sx_transit  = false;    // liquor transiting without solvent — no exchange
    bool sx_settled  = false;    // contact done, settled material waiting to drain
    bool killed      = false;    // set by StageKiller (experiment E2)
    T_Mass* input_liquor;  // our liquor tank L(i)
    T_Mass* output_liquor; // settled liquor destination: L(i+1), or the raffinate
    T_Mass* input_sponge;  // our sponge tank O(i)
    T_Mass* output_sponge; // settled sponge destination: O(i-1); stage 1 -> own tank
    Facility* fac;         // utilization meter (bank busy or broken)

    SxStage(int i, const T_Config& c) : SimNode("SxStage"), idx(i), cfg(c) {
        Priority = (Entity::Priority_t)(P_STAGE_BASE - i);
        // wire() assigns AND records: the train's internal links are computed
        // here, so the graph follows --stages/--feed-stage automatically.
        wire(input_liquor,  &g_liq[idx], DIR_IN,  "liquor in");
        wire(input_sponge,  &g_spg[idx], DIR_IN,  "sponge in");
        wire(output_liquor, (idx < cfg.sx_n - 1) ? &g_liq[idx + 1] : &g_raffinate,
             DIR_OUT, "liquor out");
        wire(output_sponge, (idx > 0) ? &g_spg[idx - 1] : &g_spg[0],
             DIR_OUT, "sponge out");
        char nm[32];
        snprintf(nm, sizeof(nm), "SX stage %02d", idx + 1);
        SetName(nm); // readable topology dumps (the facility keeps its own copy)
        fac = new Facility(nm);
        register_blob(&wip); register_blob(&mass);
    }

    void Behavior() {
        for (;;) {
            // Experiment hook (spec §3.5 / §5-E2): a kill lands here — the
            // killer pulls us out of any Wait by external Activate(), which is
            // exactly the old engine's next_tick replacement. A stage already
            // DOWN keeps its own repair clock (the killer checks first).
            if (killed && state != S_DOWN) {
                killed = false;
                prev_state = state;
                state = S_DOWN;
                if (cfg.sx_repair_at_d > 0.0) {
                    double at = cfg.sx_repair_at_d * DAY;
                    if (at > Time) Wait(at - Time);
                } else {
                    Passivate(); // killed without a repair date: never runs again
                }
                continue; // falls into the repair path below
            }

            if (state == S_DOWN) {
                // Repair, re-equilibration penalty. If the interrupted cycle
                // was a real contact, it is re-worked from scratch (the
                // material was pulled but never exchanged — it is still held
                // in wip/mass).
                sx_reequil = true;
                if (prev_state == S_FINISH) {
                    double rate = Triag(SX_RATE_MID, SX_RATE_MIN, SX_RATE_MAX);
                    double dur = std::max(wip.reo() / rate, SX_MIN_CONTACT_H) * HOUR;
                    state = S_FINISH;
                    Wait(dur);
                } else {
                    state = S_IDLE;
                    Wait(POLL);
                }
                continue;
            }

            if (state == S_FINISH) {
                if (sx_settled) {
                    // Output drains — settled material only. The in-contact
                    // charge is protected: nothing leaves the mixer before
                    // sx_settled. Liquor: clamped partials into the next
                    // liquor tank (the LAST mixer's link is the raffinate).
                    mass_move(wip, *output_liquor, wip.tons());
                    // Sponge: the settled slug, WHOLE, blended into the sponge
                    // tank — never blocked: the tank is a multi-slug buffer and
                    // the consumer pulls one slug's share of the blend.
                    mass_move(mass, *output_sponge, mass.tons());
                } else {
                    // The contact finished at this wake: run the exchange ONCE —
                    // the settled results then wait right here until both
                    // destinations take them (the tanks are the buffers; the
                    // mixer holds nothing back). Transit liquor skips the map —
                    // there was no contact.
                    if (!sx_transit) {
                        double E_eff = sx_reequil ? 0.5 * SX_E : SX_E;
                        sx_reequil = false;
                        sx_exchange(wip, mass, E_eff);
                    }
                    sx_settled = true;
                }
                // Overflow relief: while this mixer holds a settled batch it
                // cannot ship, a FULL liquor tank bypasses forward tank-to-tank —
                // the liquor chain keeps its drain path even when blocked.
                if (input_liquor->tons() >= input_liquor->max_tons - SX_EPS)
                    mass_move(*input_liquor, *output_liquor, SX_A_MAX);
                // Both settled streams gone → back to idle; otherwise keep polling.
                if (wip.tons() <= SX_EPS && mass.tons() <= SX_EPS) {
                    sx_settled = false;
                    sx_transit = false;
                    state = S_IDLE;
                    fac->Release(this);
                }
                Wait(POLL);
                continue;
            }

            // S_IDLE: start a cycle when both inputs are present; while they
            // are not, the surge relief below keeps a full liquor tank moving
            // and everything else sleeps until a delivery lands.
            T_Mass* lt = input_liquor;
            T_Mass* st = input_sponge;
            bool have_aq   = lt->tons() >= SX_A_MIN;
            bool have_slug = st->waste >= SX_W_ORG - SX_EPS;

            if (have_aq && have_slug) {
                // A real contact — the phases stay in separate stocks: wip
                // holds the liquor, mass the sponge; the map never sees them
                // blended. The aq charge: up to A_MAX tons of liquor pulled
                // from our tank — one pulse per contact, never a merged
                // double-charge (that would halve the contact rate and dilute
                // the exchange's phase ratio). Carrier tons ride along.
                double m_t = lt->tons();
                double take = std::min(m_t, SX_A_MAX);
                double take_reo = take * (lt->reo() / m_t); // proportional slice (pre-move composition)
                mass_move(*lt, wip, take);
                {   // pull ONE slug's share of our sponge tank (the tank may
                    // hold several — a proportional slice is exactly one slug)
                    double st_t = st->tons(), st_w = st->waste;
                    mass_move(*st, mass, st_t * (SX_W_ORG / st_w));
                }
                sx_settled = false;
                fac->Seize(this);

                double rate = Triag(SX_RATE_MID, SX_RATE_MIN, SX_RATE_MAX);
                double dur = std::max(take_reo / rate, SX_MIN_CONTACT_H) * HOUR;

                // Failures strike while running (§3.5): memoryless hazard
                // integrated over exactly this cycle — draw Exp(TBF), compare
                // to the duration. The contact freezes (mixers hold liquor).
                double tbf = Exponential(cfg.sx_tbf_d * DAY);
                if (tbf < dur) {
                    double ttr = cfg.sx_ttr_h * HOUR * Logar(0.0, SX_TTR_SIGMA);
                    prev_state = S_FINISH;
                    state = S_DOWN;
                    Wait(ttr);
                } else {
                    state = S_FINISH;
                    Wait(dur);
                }
                continue;

            } else if (lt->tons() >= lt->max_tons - SX_EPS) {
                // Surge relief: no sponge here right now AND our liquor tank is
                // full — the liquor spills forward with a residence delay, no
                // exchange (nothing to exchange with). Waiting for the sponge
                // when there is tank room is the point: the liquor stream must
                // not outrun the sponge loop, or un-contacted feed bypasses
                // the train into the raffinate. The full-tank relief keeps the
                // counter-current streams from wedging head-to-tail and
                // throttles the front end through the PLS belt.
                mass_move(*lt, wip, SX_A_MAX);
                sx_transit = true;
                state = S_FINISH;
                fac->Seize(this);
                Wait(SX_MIN_CONTACT_H * HOUR); // day-unit model time: the 1.0 is hours
                continue;
            }
            // else: sleep — deliveries into our tanks wake us via the poll.
            Wait(POLL);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// SX strip — batch server: empties loaded organic into product liquor.
// The strip is one more contact with D ≈ 0 (strong acid): every ton the slug
// carried reports to the product liquor, the barren slug leaves clean and
// returns to stage N. Purity gate on the BATCH (§3.4).
//////////////////////////////////////////////////////////////////////////////
class SxStrip : public SimNode {
  public:
    enum E_State { S_IDLE, S_FINISH };
    const T_Config& cfg; // experiment knobs: purity target, recycle routing
    FILE* csv;            // optional experiment log (B records)
    double recycled = 0;  // cumulative off-spec tons sent back to stage F
    T_Mass mass; // loaded-slug buffer (ferry1 dumps here, ≤ 2 slugs)
    T_Mass wip;  // in-contact aqueous
    T_Mass out;  // product liquor, drained per batch
    T_Mass org;  // barren-slug bank (≤ 2, pipelined batches)
    E_State state = S_IDLE;
    bool recycle_batch = false; // current batch failed the purity gate
    SxStrip(const T_Config& c, FILE* csv_) : SimNode("SxStrip"), cfg(c), csv(csv_) {
        Priority = P_STRIP;
        out.max_tons = SX_STRIP_OUT_CAP;
        reads(mass, "loaded organic"); writes(org, "barren organic");
        writes(g_product, "product liquor"); // off-spec push: wired in main
        name_blob(&mass, "loaded-org buffer"); name_blob(&org, "barren-org bank");
        register_blob(&mass); register_blob(&wip); register_blob(&out); register_blob(&org);
    }
    void Behavior() {
        for (;;) {
            // Product push (state-independent, retried at every wake): on-spec
            // liquor to the didymium store, off-spec back into the train's
            // feed buffer (the recycle ferry's hold, clamped by its capacity).
            if (out.tons() > SX_EPS) {
                T_Mass& dst = recycle_batch ? g_ferry_recycle->hold : g_product;
                mass_move(out, dst, out.tons());
            }

            if (state == S_FINISH) {
                // Batch timer fired. DONE_BLOCKED while TWO barren slugs already
                // wait for the barren ferry — serializing them is what caps the
                // whole solvent loop's flux.
                if (org.waste > SX_W_ORG + SX_EPS) { Wait(POLL); continue; }

                // DONE_BLOCKED while the product tank (Zone 4's capped g_product)
                // and our holding volume cannot take this batch — the finished
                // batch waits in wip (product AND barren slug held together, the
                // digest PLS-gate precedent). With Zone 4 absent the product tank
                // is unbounded and this gate never binds — Zone-3 behavior is
                // unchanged; with Zone 4 slow, the strip stops, the loaded buffer
                // fills, and the whole solvent loop backs up.
                double sum = wip.reo();
                if (out.tons() + sum > out.max_tons) { Wait(POLL); continue; }

                // Purity gate on the BATCH (§3.4): (Pr+Nd+Dy)/Σ REE — Dy counts
                // as product (magnets).
                double wanted = wip.elem[2] + wip.elem[3] + wip.elem[4];
                recycle_batch = cfg.sx_recycle_on && (sum > SX_EPS)
                              && (wanted < cfg.sx_purity_target * sum);
                if (recycle_batch) recycled += sum;

                for (int e = 0; e < N_ELEMS; e++) {
                    out.elem[e] += wip.elem[e];
                    wip.elem[e] = 0;
                }
                org.waste += wip.waste; // barren slug joins any waiting one
                wip.waste = 0;
                ST_BARREN.Enter(this, 1); // slug-count mirror of the bank

                if (csv) { // per-batch record: the raw series for E1/E3/E5
                    double p = (sum > SX_EPS) ? wanted / sum : 1.0;
                    fprintf(csv, "B,%.4f,%.4f,%.5f,%.4f,%.4f,%.4f,%.4f,%.4f,%d\n",
                            Time / DAY, sum, p,
                            out.elem[0], out.elem[1], out.elem[2],
                            out.elem[3], out.elem[4], recycle_batch ? 1 : 0);
                }
                double p_stat = (sum > SX_EPS) ? wanted / sum : 1.0;
                ST_BATCH_TONS(sum);
                ST_BATCH_PURITY(p_stat);
                H_BATCH_PURITY(p_stat);

                state = S_IDLE;
                F_STRIP.Release(this);
                Wait(POLL);
                continue;
            }

            // S_IDLE: take exactly one slug's share of the (up to two-slug)
            // buffer: slugs are whole, so a W_ORG/waste fraction is one slug
            // of the blend.
            if (mass.waste < SX_W_ORG - SX_EPS) {
                // no whole slug buffered: sleep (the loaded ferry's dump
                // re-arms us via the poll)
                Wait(POLL);
                continue;
            }
            double take = mass.tons() * (SX_W_ORG / mass.waste);
            mass_move(mass, wip, take);
            ST_LOADED.Leave(1); // one slug consumed from the loaded buffer

            double hours = Triag(SX_STRIP_H_MID, SX_STRIP_H_MIN, SX_STRIP_H_MAX);
            F_STRIP.Seize(this);
            state = S_FINISH;
            Wait(hours * HOUR);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Scrub pump — the train's only liquor source and its pace-setter: one clean
// carrier slug (3 t) per period into stage 1's liquor tank (wired to hold
// exactly one slug — a pulse passes through intact and never accumulates).
// If the tank still holds the previous pulse, the pump keeps this one and
// retries next period. An ordinary source: stage 1's mixer treats it like any
// tank, so no mixer carries pump logic.
//////////////////////////////////////////////////////////////////////////////
class ScrubPump : public SimNode {
  public:
    T_Mass hold; // holds at most one carrier slug
    T_Mass* stage1_tank;
    // stage1_tank (out) is wired in main() — the train's only liquor source.
    ScrubPump() : SimNode("ScrubPump") { hold.max_tons = SX_SCRUB_SLUG; Priority = P_PUMP; }
    void Behavior() {
        for (;;) {
            if (hold.tons() <= SX_EPS) hold.waste += SX_SCRUB_SLUG;
            mass_move(hold, *stage1_tank, hold.tons());
            Wait(SX_SCRUB_PERIOD);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Stage killer — experiment hook (spec §3.5 / §5-E2): kill one stage mid-train
// at a set time. SIMLIB has no external "interrupt a Wait" primitive except
// re-scheduling: Activate(Time) pulls the stage process out of whatever wait
// it is in (poll or contact), which is exactly the old engine's next_tick
// replacement. A killed stage behaves exactly like a failed one; it repairs
// at --repair-at (default: never).
//////////////////////////////////////////////////////////////////////////////
class StageKiller : public SimNode {
  public:
    const T_Config& cfg; // experiment knobs: kill time
    SxStage* target = nullptr;
    StageKiller(const T_Config& c) : SimNode("StageKiller"), cfg(c) { Priority = P_KILLER; }
    // target is ctrl-wired in main() (the kill edge has no mass).
    void Behavior() {
        double at = cfg.sx_kill_at_d * DAY;
        if (at > Time) Wait(at - Time);
        if (target->state == SxStage::S_DOWN) return; // already down: keep its own repair clock
        target->killed = true;
        target->Activate(Time);
    }
};

//////////////////////////////////////////////////////////////////////////////
// Zone 4 — oxides and metal (spec: zone4-oxides-and-metal.md).
//
// OxSupplier — the oxalic-acid (dihydrate) reagent stream, the zone-2 supply
// pattern compressed into one self-contained process (the working zone-2
// classes and their draw order stay untouched). Rate-following timetable:
// a lot lands every LOT/planned_rate days; the monthly review sets
// planned_rate = trailing burn + deficit correction inside the flex band;
// disruptions (renewal onsets, lognormal lengths) slip the stream to recovery.
// A full silo skips the lot (the truck goes elsewhere — volume is not made up).
//////////////////////////////////////////////////////////////////////////////
class OxSupplier : public SimNode {
  public:
    T_Chem_Mass silo;         // the acid tonnage itself, cap = silo
    double planned_rate = OX_TARGET / OX_CATCHUP_DAYS; // t/d the contract delivers
                              // (starts at the fill-the-silo rate — a new plant's
                              //  first order; the review takes over from there)
    double disrupted_until = -1.0;    // active supply-event horizon
    double burned = 0;        // cumulative oxalic-acid burn — written by the
                              // precipitation (it burns the acid), read by our
                              // own trailing-burn review
    double burn_snap = 0, last_review = 0; // trailing-burn bookkeeping
    OxSupplier() : SimNode("OxSupplier") {
        silo.max_tons = OX_SILO_CAP;
        Priority = P_OXSUP;
        writes(silo, "oxalic silo");
        name_blob(&silo, "oxalic silo");
        register_chem_blob(&silo);
    }
    void Behavior() {
        double next_event  = Time + Exponential(OX_EVENT_MEAN);   // disruption clock
        double next_review = Time + OX_REVIEW_PERIOD;              // procurement clock
        for (;;) {
            double cadence = OX_LOT_TONS / std::max(planned_rate, OX_MIN_RATE);
            double next_due = Time + std::max(cadence, POLL);       // next delivery slot
            // Sleep to the nearest of the three clocks (a disruption or review
            // must not be overshot by a long delivery cadence).
            double t = std::min(next_due, std::min(next_review, next_event));
            Wait(std::max(t - Time, POLL));

            if (Time >= next_event - 1e-9) { // market/logistics event lands
                disrupted_until = Time + OX_DISRUPT_MEDIAN * Logar(0.0, OX_DISRUPT_SIGMA);
                next_event = Time + Exponential(OX_EVENT_MEAN);
            }
            if (Time >= next_review - 1e-9) { // the S&OP review
                double window = std::max(1.0, Time - last_review); // days
                double burn = (burned - burn_snap) / window; // t/d trailing
                double want = burn + (OX_TARGET - silo.chem) / OX_CATCHUP_DAYS;
                // The contract's band: a trickle floor (a live contract ships
                // something) and a string-length cap (~3x burn — like the
                // acid contract's car-count cap; a hard 0.8-1.25x band around
                // trailing burn would deadlock ramp-up, when burn is 0).
                planned_rate = std::clamp(want, OX_MIN_RATE, OX_MAX_RATE);
                burn_snap = burned;
                last_review = Time;
                next_review = Time + OX_REVIEW_PERIOD;
            }
            if (Time >= next_due - 1e-9) {
                // A disruption suspends the stream and the slot slips to
                // recovery — lost volume is not made up (zone-2 semantics).
                if (Time < disrupted_until) Wait(disrupted_until - Time);
                if (silo.chem + OX_LOT_TONS <= silo.max_tons) silo.chem += OX_LOT_TONS;
                // else: slot skipped (full silo — volume is not made up)
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Precip — oxalate precipitation: batch server with a reagent precondition
// (the digest pattern — two distinct starvation modes). Charges up to
// MAX_CAMPAIGN tons of didymium liquor from the (now capped) product tank,
// burns a·tons of oxalic acid, then crashes the REE out as oxalate:
//   cake.elem[e]  = charge.elem[e] · r      (r ~ Tri, per campaign)
//   effluent REE  = charge.elem[e] · (1-r)  (mother liquor, the effluent sink)
//   cake.waste    = charge REO · r · OXALATE_FACTOR (hydrate + moisture mass)
// No selectivity: element ratios pass through exactly (a sulfate/oxalate
// cannot prefer Nd over Pr). DONE_BLOCKED holds the campaign inside while the
// cake store is full.
//////////////////////////////////////////////////////////////////////////////
class Precip : public SimNode {
  public:
    T_Mass wip;  // the reactor charge (pure REO — the liquor carries no carrier)
    T_Mass out; // the cake store
    bool busy = false;
    Precip() : SimNode("Precip") {
        wip.max_tons = PRECIP_MAX_CAMPAIGN;
        out.max_tons = CAKE_CAP;
        Priority = P_PRECIP;
        reads(g_product, "didymium liquor"); writes(out, "oxalate cake");
        writes(g_effluent, "mother liquor"); // the silo read: wired in main
        name_blob(&out, "cake store");
        register_blob(&wip); register_blob(&out);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                // DONE_BLOCKED: cake store full — hold the finished campaign inside
                // (sized by the MID recovery the map actually lands in `out`; the
                // cake's own REE mass counts in out.tons() — elem + waste).
                double cake_in = wip.reo() * PRECIP_R_MID * (1.0 + OXALATE_FACTOR);
                if (out.tons() + cake_in > out.max_tons) { Wait(POLL); continue; }

                double r = Triag(PRECIP_R_MID, PRECIP_R_MIN, PRECIP_R_MAX);
                double reo = wip.reo();
                for (int el = 0; el < N_ELEMS; el++) {
                    out.elem[el] += wip.elem[el] * r;
                    g_effluent.elem[el] += wip.elem[el] * (1.0 - r);
                    wip.elem[el] = 0;
                }
                out.waste += reo * r * OXALATE_FACTOR; // oxalate hydrate + moisture
                wip.waste = 0; // belt-and-suspenders: nothing may ride in the
                               // reactor between campaigns (the charge is pure
                               // REE — found by the Z5 gate: proportional moves
                               // can carry foreign waste in, and it would never
                               // leave, silently throttling the campaigns)
                busy = false;
                F_PRECIP.Release(this);
                Wait(POLL);
            } else {
                double feed = g_product.reo();
                if (feed < PRECIP_MIN_CAMPAIGN) { Wait(POLL); continue; }
                double a = Triag(PRECIP_A_MID, PRECIP_A_MIN, PRECIP_A_MAX);
                double tons = std::min(feed, PRECIP_MAX_CAMPAIGN);
                // Reagent precondition: enough oxalic acid for THIS campaign's
                // stoichiometry (a wanders with liquor strength, like digest's).
                if (g_oxsup->silo.chem < a * tons) { Wait(POLL); continue; }

                F_PRECIP.Seize(this);
                double moved = mass_move(g_product, wip, tons);
                // The burn book keeps the ACTUAL charge (proportional moves can
                // deliver less than requested — the scrap-loop bug did exactly
                // that, and the inflated burn book misled the supplier's review).
                g_oxsup->silo.chem -= a * moved;
                g_oxsup->burned += a * moved; // the burn book the review reads

                double rate = Triag(PRECIP_RATE_MID, PRECIP_RATE_MIN, PRECIP_RATE_MAX);
                Wait(moved / rate); // days (model time unit)
                busy = true;
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Calcine — the oxide furnace: cake → didymium oxide. The campaign charges
// the whole cake buffer (up to MAX); at completion the REE pass over 100 %
// (no selectivity, no loss — dust dropped on purpose, ledger) and gain the
// oxygen mass: oxide.waste = reo · OXYGEN_FACTOR. The rest of the cake mass
// (oxalate radical + crystal water) leaves the books as CO2 + H2O off-gas.
// DONE_BLOCKED holds the charge while the oxide store is full.
//////////////////////////////////////////////////////////////////////////////
class Calcine : public SimNode {
  public:
    T_Mass wip;  // the kiln charge
    T_Mass out; // the oxide store (elem + oxygen waste)
    bool busy = false;
    T_Mass* src; // the cake store (precip's out)
    Calcine() : SimNode("Calcine") {
        wip.max_tons = CALCINE_MAX_CAMPAIGN;
        out.max_tons = OXIDE_CAP;
        Priority = P_CALCINE;
        writes(out, "didymium oxide"); // src (cake store): wired in main
        name_blob(&out, "oxide store");
        register_blob(&wip); register_blob(&out);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                // DONE_BLOCKED: oxide store full — hold the finished charge inside
                // (the oxide's own REE mass counts in out.tons() — elem + oxygen).
                double ox_in = wip.reo() * (1.0 + OXYGEN_FACTOR);
                if (out.tons() + ox_in > out.max_tons) { Wait(POLL); continue; }

                double reo = wip.reo();
                for (int el = 0; el < N_ELEMS; el++) {
                    out.elem[el] += wip.elem[el];
                    wip.elem[el] = 0;
                }
                out.waste += reo * OXYGEN_FACTOR; // oxide oxygen mass [W stoich]
                wip.waste = 0; // oxalate/hydrate rest left as CO2 + H2O off-gas
                busy = false;
                F_CALCINE.Release(this);
                Wait(POLL);
            } else {
                double cake = src->tons();
                if (cake < CALCINE_MIN_CAMPAIGN) { Wait(POLL); continue; }
                double tons = std::min(cake, CALCINE_MAX_CAMPAIGN);

                F_CALCINE.Seize(this);
                mass_move(*src, wip, tons);

                double rate = Triag(CALCINE_RATE_MID, CALCINE_RATE_MIN, CALCINE_RATE_MAX);
                Wait(tons / rate); // days
                busy = true;
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// ReductFurnace — one reduction-furnace train of the electrolysis potline
// (spec: zone4-oxides-and-metal.md §3.3). The campaign charges up to
// MAX_CAMPAIGN elem tons of didymium oxide (a proportional slice of the oxide
// store — elem + oxygen waste), electrolyses it at a per-campaign rate draw
// (each furnace ≈ 4-5 physical 3 kA cells [W]), and taps the metal batch:
//   metal.elem[e] = charge.elem[e] · eta       → g_metal (ingot store)
//   sludge.elem[e] = charge.elem[e] · (1-eta)  → g_slag (sink)
//   oxide oxygen → off-gas; energy → KPI book (kWh)
// Failures: cell rebuilds — memoryless hazard integrated over the campaign
// (the SxStage pattern); DOWN holds the charge (cells hold their bath) and
// the campaign is re-worked after the repair. DONE_BLOCKED holds the tap
// while the ingot store is full (Zone-5 back-pressure hook).
//////////////////////////////////////////////////////////////////////////////
class ReductFurnace : public SimNode {
  public:
    enum E_State { R_IDLE, R_FINISH, R_DOWN };
    int idx;       // 0-based furnace number
    const T_Config& cfg; // experiment knobs: rebuild TBF/TTR
    E_State state = R_IDLE;
    E_State prev_state = R_IDLE; // state to resume after a rebuild
    T_Mass wip;    // the cell charge (oxide: elem + oxygen waste)
    double kwh = 0; // this furnace's cumulative electrolysis energy (KPI —
                    // the report sums the potline)
    Facility* fac; // utilization meter (busy or broken)
    ReductFurnace(int i, const T_Config& c) : SimNode("ReductFurnace"), idx(i), cfg(c) {
        Priority = P_REDUCT; // identical furnaces: FIFO within priority
        // The charge is elem + oxide oxygen: a MAX_CAMPAIGN elem charge weighs
        // MAX_CAMPAIGN·(1+OXYGEN_FACTOR) total tons (the cap must not clamp it).
        wip.max_tons = REDUCT_MAX_CAMPAIGN * (1.0 + OXYGEN_FACTOR);
        writes(g_metal, "ingots"); writes(g_slag, "sludge"); // oxide read: wired in main
        char nm[32];
        snprintf(nm, sizeof(nm), "Reduction furnace %d", idx + 1);
        SetName(nm);
        fac = new Facility(nm);
        register_blob(&wip);
    }
    void Behavior() {
        for (;;) {
            if (state == R_DOWN) {
                // Rebuild done. If the interrupted campaign was real, it is
                // re-worked from the charge still held in wip (the SxStage
                // repair semantics: the material was charged, never reduced).
                if (prev_state == R_FINISH) {
                    double rate = Triag(REDUCT_RATE_MID, REDUCT_RATE_MIN, REDUCT_RATE_MAX);
                    state = R_FINISH;
                    Wait(wip.reo() / rate);
                } else {
                    state = R_IDLE;
                    Wait(POLL);
                }
                continue;
            }

            if (state == R_FINISH) {
                // DONE_BLOCKED: ingot store full — hold the finished tap inside
                // (sized by the MID yield the map actually lands in g_metal).
                double met_in = wip.reo() * REDUCT_ETA_MID;
                if (g_metal.tons() + met_in > g_metal.max_tons) { Wait(POLL); continue; }

                double eta = Triag(REDUCT_ETA_MID, REDUCT_ETA_MIN, REDUCT_ETA_MAX);
                double metal = 0;
                for (int el = 0; el < N_ELEMS; el++) {
                    g_metal.elem[el] += wip.elem[el] * eta;
                    g_slag.elem[el]  += wip.elem[el] * (1.0 - eta);
                    metal += wip.elem[el] * eta;
                    wip.elem[el] = 0;
                }
                wip.waste = 0; // oxide oxygen leaves as CO/CO2 off-gas
                kwh += metal * 1000.0 * REDUCT_KWH_PER_KG; // energy KPI [W]
                ST_RED_BATCH(metal);
                ST_RED_YIELD(eta);

                state = R_IDLE;
                fac->Release(this);
                Wait(POLL);
                continue;
            }

            // R_IDLE: start a campaign when the oxide store holds a batch.
            double avail = g_calcine->out.reo(); // elem tons in the oxide store
            if (avail < REDUCT_MIN_CAMPAIGN) { Wait(POLL); continue; }
            double take = std::min(avail, REDUCT_MAX_CAMPAIGN);

            fac->Seize(this);
            // The oxide store holds elem + oxygen (tons = reo · (1+OXYGEN_FACTOR)
            // by construction), so a slice of take·(1+OXYGEN_FACTOR) tons carries
            // exactly `take` elem tons. (take·OXYGEN_FACTOR moved only ~46 % of
            // the element — the Z5.5 gate found it as a half-rate potline.)
            mass_move(g_calcine->out, wip, take * (1.0 + OXYGEN_FACTOR));

            double rate = Triag(REDUCT_RATE_MID, REDUCT_RATE_MIN, REDUCT_RATE_MAX);
            double dur  = take / rate; // days

            // Cell rebuilds strike while running (§2.3): memoryless hazard
            // integrated over exactly this campaign — the SxStage pattern.
            double tbf = Exponential(cfg.red_tbf_d * DAY);
            if (tbf < dur) {
                double ttr = cfg.red_ttr_d * DAY * Logar(0.0, REDUCT_TTR_SIGMA);
                prev_state = R_FINISH;
                state = R_DOWN;
                Wait(ttr);
            } else {
                state = R_FINISH;
                Wait(dur);
            }
            continue;
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Zone 5 — the NdFeB magnet line (spec: zone5-magnet-line.md).
//
// AdditiveSupplier — imported Dy metal: the leanest source in the model (a
// strategic metal, not a bulk commodity): memoryless shipping gaps, whole
// lots into g_additives. Each lot CREATES REE tons outside the ore chain —
// reo_imported is the second book of the conservation assert.
//////////////////////////////////////////////////////////////////////////////
class AdditiveSupplier : public SimNode {
  public:
    double reo_imported = 0; // REE tons created outside the ore chain — the
                             // conservation assert's second book
    AdditiveSupplier() : SimNode("AdditiveSupplier") {
        Priority = P_ADDSUP;
        writes(g_additives, "imported Dy");
    }
    void Behavior() {
        // Opening stock: one lot on hand before the line starts (a new plant
        // buys its Dy feedstock first). Creates REE outside the ore chain —
        // reo_imported is the conservation assert's second book.
        g_additives.elem[ADDITIVE_ELEM] += ADDITIVE_LOT_TONS;
        reo_imported += ADDITIVE_LOT_TONS;
        for (;;) {
            if (g_additives.reo() < ADDITIVE_REORDER) {
                // Purchase order placed; the lot lands after a memoryless
                // shipping delay — the availability hazard.
                Wait(Exponential(ADDITIVE_LEAD_MEAN));
                g_additives.elem[ADDITIVE_ELEM] += ADDITIVE_LOT_TONS;
                reo_imported += ADDITIVE_LOT_TONS;
            } else {
                Wait(DAY); // procurement checks the stock daily
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// AlloyFurnace — vacuum induction melt + strip casting (the melt map, spec
// §3.2). The charge is didymium ingots from g_metal PLUS the Dy-additive
// deficit (target Dy fraction of the alloy mass — the ingots' own ~0.6 %
// Dy counts toward it) PLUS Fe/B, which enter as waste tons (bulk
// commodities, no supplier — ledger). Melt loss (furnace slag, 1.5 % [W])
// is the first yield step: the (1-s) slice of elem AND waste goes to the
// scrap store. Failures: crucible/vacuum — the SxStage hazard pattern.
//////////////////////////////////////////////////////////////////////////////
class AlloyFurnace : public SimNode {
  public:
    enum E_State { A_IDLE, A_FINISH, A_DOWN };
    const T_Config& cfg; // experiment knobs: Dy target fraction
    E_State state = A_IDLE;
    E_State prev_state = A_IDLE;
    double additive_used = 0; // cumulative Dy additive charged to alloys
    T_Mass wip;   // the melt charge (REE elem + Fe/B waste)
    T_Mass out;   // the alloy flake store
    Facility* fac;
    AlloyFurnace(const T_Config& c) : SimNode("AlloyFurnace"), cfg(c) {
        Priority = P_ALLOY;
        wip.max_tons = ALLOY_MAX_INGOTS / ALLOY_REE_FRAC;
        out.max_tons = FLAKE_CAP;
        reads(g_metal, "ingots"); reads(g_additives, "Dy additive");
        writes(out, "alloy flakes"); writes(g_scrap, "melt slag");
        name_blob(&out, "flake store");
        fac = new Facility("Alloy melt + strip cast");
        register_blob(&wip); register_blob(&out);
    }
    void Behavior() {
        for (;;) {
            if (state == A_DOWN) {
                if (prev_state == A_FINISH) {
                    double rate = Triag(ALLOY_RATE_MID, ALLOY_RATE_MIN, ALLOY_RATE_MAX);
                    state = A_FINISH;
                    Wait(wip.tons() / rate);
                } else {
                    state = A_IDLE;
                    Wait(POLL);
                }
                continue;
            }

            if (state == A_FINISH) {
                // DONE_BLOCKED while the flake store OR the scrap store cannot
                // take this cast (the whole charge, elem + waste, lands in
                // `out`; the slag share lands in g_scrap).
                double loss_in = wip.tons() * ALLOY_SLAG_LOSS;
                if (out.tons() + wip.tons() > out.max_tons
                    || g_scrap.tons() + loss_in > g_scrap.max_tons) { Wait(POLL); continue; }

                double s = 1.0 - ALLOY_SLAG_LOSS; // melt survival [W: furnace slags]
                for (int el = 0; el < N_ELEMS; el++) {
                    out.elem[el]   += wip.elem[el] * s;
                    g_scrap.elem[el] += wip.elem[el] * (1.0 - s);
                    wip.elem[el] = 0;
                }
                out.waste     += wip.waste * s;
                g_scrap.waste += wip.waste * (1.0 - s);
                wip.waste = 0;

                state = A_IDLE;
                fac->Release(this);
                Wait(POLL);
                continue;
            }

            // A_IDLE: start a melt when the ingot store holds a charge.
            double ingots = g_metal.reo();
            if (ingots < ALLOY_MIN_INGOTS) { Wait(POLL); continue; }
            double take = std::min(ingots, ALLOY_MAX_INGOTS);
            double alloy_t = take / ALLOY_REE_FRAC;      // alloy mass this campaign

            // Additive precondition: the Dy target for THIS alloy mass,
            // minus what the didymium itself carries (its ~0.6 % Dy).
            double dy_in_ingots = take * (g_metal.elem[ADDITIVE_ELEM] / std::max(g_metal.reo(), 1e-9));
            double dy_target = cfg.alloy_dy_frac * alloy_t;
            double dy_add = std::max(0.0, dy_target - dy_in_ingots);
            if (g_additives.elem[ADDITIVE_ELEM] < dy_add - SX_EPS) { Wait(POLL); continue; }

            fac->Seize(this);
            mass_move(g_metal, wip, take); // ingots: pure REE, elem tons
            if (dy_add > SX_EPS) {
                g_additives.elem[ADDITIVE_ELEM] -= dy_add;
                wip.elem[ADDITIVE_ELEM] += dy_add;
                additive_used += dy_add;
            }
            wip.waste += alloy_t - wip.reo(); // Fe/B charged (bulk, unbooked)

            double rate = Triag(ALLOY_RATE_MID, ALLOY_RATE_MIN, ALLOY_RATE_MAX);
            double dur = alloy_t / rate; // days

            double tbf = Exponential(ALLOY_TBF_D * DAY);
            if (tbf < dur) {
                double ttr = ALLOY_TTR_D * DAY * Logar(0.0, TTR_SIGMA);
                prev_state = A_FINISH;
                state = A_DOWN;
                Wait(ttr);
            } else {
                state = A_FINISH;
                Wait(dur);
            }
            continue;
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// MillPress — hydrogen decrepitation + jet milling + magnetic pressing,
// aggregated (the plant-level cycle convention). 3 % ultrafine powder loss
// [W] to the scrap store; the rest lands in the green-compact store.
//////////////////////////////////////////////////////////////////////////////
class MillPress : public SimNode {
  public:
    T_Mass wip;  // the powder lot in progress
    T_Mass out; // green compacts
    bool busy = false;
    T_Mass* src; // the flake store (alloy furnace's out)
    MillPress() : SimNode("MillPress") {
        Priority = P_MILL;
        wip.max_tons = MILL_MAX_CAMPAIGN;
        out.max_tons = GREEN_CAP;
        writes(out, "green compacts"); writes(g_scrap, "ultrafine"); // src: wired in main
        name_blob(&out, "green store");
        register_blob(&wip); register_blob(&out);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                double loss_in = wip.tons() * MILL_POWDER_LOSS;
                if (out.tons() + wip.tons() * (1.0 - MILL_POWDER_LOSS) > out.max_tons
                    || g_scrap.tons() + loss_in > g_scrap.max_tons) {
                    Wait(POLL); continue;
                }
                double s = 1.0 - MILL_POWDER_LOSS;
                for (int el = 0; el < N_ELEMS; el++) {
                    out.elem[el]     += wip.elem[el] * s;
                    g_scrap.elem[el] += wip.elem[el] * (1.0 - s);
                    wip.elem[el] = 0;
                }
                out.waste     += wip.waste * s;
                g_scrap.waste += wip.waste * (1.0 - s);
                wip.waste = 0;
                busy = false;
                F_MILL.Release(this);
                Wait(POLL);
            } else {
                double flake = src->tons();
                if (flake < MILL_MIN_CAMPAIGN) { Wait(POLL); continue; }
                double tons = std::min(flake, MILL_MAX_CAMPAIGN);
                F_MILL.Seize(this);
                mass_move(*src, wip, tons);
                double rate = Triag(MILL_RATE_MID, MILL_RATE_MIN, MILL_RATE_MAX);
                Wait(tons / rate);
                busy = true;
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// SinterFurnace — vacuum sinter + two-stage anneal (one server; two of
// them share the green store and the blocks store). 2.5 % defective
// blocks [W] to the scrap store. Vacuum-leak failures (the classic).
//////////////////////////////////////////////////////////////////////////////
class SinterFurnace : public SimNode {
  public:
    enum E_State { SI_IDLE, SI_FINISH, SI_DOWN };
    int idx;
    E_State state = SI_IDLE;
    E_State prev_state = SI_IDLE;
    T_Mass wip;
    Facility* fac;
    SinterFurnace(int i) : SimNode("SinterFurnace"), idx(i) {
        Priority = P_SINTER; // identical furnaces: FIFO within priority
        wip.max_tons = SINTER_MAX_CAMPAIGN;
        writes(g_blocks, "sintered blocks"); writes(g_scrap, "defects"); // flake read: wired in main
        char nm[32];
        snprintf(nm, sizeof(nm), "Sinter furnace %d", idx + 1);
        SetName(nm);
        fac = new Facility(nm);
        register_blob(&wip);
    }
    void Behavior() {
        for (;;) {
            if (state == SI_DOWN) {
                if (prev_state == SI_FINISH) {
                    double rate = Triag(SINTER_RATE_MID, SINTER_RATE_MIN, SINTER_RATE_MAX);
                    state = SI_FINISH;
                    Wait(wip.tons() / rate);
                } else {
                    state = SI_IDLE;
                    Wait(POLL);
                }
                continue;
            }

            if (state == SI_FINISH) {
                // DONE_BLOCKED while the blocks store OR the scrap store cannot
                // take this load.
                double loss_in = wip.tons() * SINTER_DEFECT_LOSS;
                if (g_blocks.tons() + wip.tons() * (1.0 - SINTER_DEFECT_LOSS)
                    > g_blocks.max_tons
                    || g_scrap.tons() + loss_in > g_scrap.max_tons) { Wait(POLL); continue; }

                double s = 1.0 - SINTER_DEFECT_LOSS;
                for (int el = 0; el < N_ELEMS; el++) {
                    g_blocks.elem[el]  += wip.elem[el] * s;
                    g_scrap.elem[el]   += wip.elem[el] * (1.0 - s);
                    wip.elem[el] = 0;
                }
                g_blocks.waste  += wip.waste * s;
                g_scrap.waste  += wip.waste * (1.0 - s);
                wip.waste = 0;

                state = SI_IDLE;
                fac->Release(this);
                Wait(POLL);
                continue;
            }

            // SI_IDLE: pull a green charge from the shared store.
            double green = g_mill->out.tons();
            if (green < SINTER_MIN_CAMPAIGN) { Wait(POLL); continue; }
            double tons = std::min(green / (double)SINTER_N, SINTER_MAX_CAMPAIGN);
            fac->Seize(this);
            mass_move(g_mill->out, wip, tons);

            double rate = Triag(SINTER_RATE_MID, SINTER_RATE_MIN, SINTER_RATE_MAX);
            double dur = tons / rate;

            double tbf = Exponential(SINTER_TBF_D * DAY);
            if (tbf < dur) {
                double ttr = SINTER_TTR_D * DAY * Logar(0.0, TTR_SIGMA);
                prev_state = SI_FINISH;
                state = SI_DOWN;
                Wait(ttr);
            } else {
                state = SI_FINISH;
                Wait(dur);
            }
            continue;
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Machining — slicing, wire cutting, grinding, plating: the big yield step.
// Per lot, y ~ Tri(0.70, 0.76, 0.82) [W: 20-30 % of production scrapped as
// swarf] of the blocks (elem AND Fe/B waste) becomes finished magnets in
// g_magnets; the rest is swarf to the scrap store.
//////////////////////////////////////////////////////////////////////////////
class Machining : public SimNode {
  public:
    const T_Config& cfg; // experiment knobs: machining-yield band
    T_Mass wip;
    bool busy = false;
    Machining(const T_Config& c) : SimNode("Machining"), cfg(c) {
        Priority = P_MACH;
        wip.max_tons = MACH_MAX_CAMPAIGN;
        reads(g_blocks, "sintered blocks");
        writes(g_magnets, "magnets"); writes(g_scrap, "swarf");
        register_blob(&wip);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                // DONE_BLOCKED while the scrap store cannot take this lot's
                // swarf share (the magnets themselves are unbounded — MAG_OUT).
                double y_mid = 0.5 * (cfg.mach_yield_min + cfg.mach_yield_max);
                double scrap_in = wip.tons() * (1.0 - y_mid);
                if (g_scrap.tons() + scrap_in > g_scrap.max_tons) { Wait(POLL); continue; }

                double y = Triag(MACH_YIELD_MID, cfg.mach_yield_min, cfg.mach_yield_max);
                double magnets = 0;
                for (int el = 0; el < N_ELEMS; el++) {
                    double m = wip.elem[el] * y;
                    g_magnets.elem[el] += m;
                    g_scrap.elem[el]   += wip.elem[el] - m;
                    magnets += m;
                    wip.elem[el] = 0;
                }
                g_magnets.waste += wip.waste * y;
                g_scrap.waste   += wip.waste * (1.0 - y);
                wip.waste = 0;
                ST_MAG_BATCH(magnets);
                ST_MAG_YIELD(y);
                busy = false;
                F_MACH.Release(this);
                Wait(POLL);
            } else {
                double blocks = g_blocks.tons();
                if (blocks < MACH_MIN_CAMPAIGN) { Wait(POLL); continue; }
                double tons = std::min(blocks, MACH_MAX_CAMPAIGN);
                F_MACH.Seize(this);
                mass_move(g_blocks, wip, tons);
                double rate = Triag(MACH_RATE_MID, MACH_RATE_MIN, MACH_RATE_MAX);
                Wait(tons / rate);
                busy = true;
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// ScrapLoop — swarf dissolution: leaches the pooled scrap (swarf, slag,
// ultrafine, defects) back into didymium liquor. The REAL short route:
// the alloy was made from 99.5 % didymium, so the liquor needs no SX —
// it lands in g_product and the precipitation treats it like strip
// product (Dy counts as wanted, so purity is not diluted). Recovery
// 93-97 % [M]; the residue (Fe/B + unrecovered REE) reports to the pond.
// Cap-clamped push: a full product tank makes the loop hold its liquor
// (it competes with the strip for tank space, as a real recycler would).
//////////////////////////////////////////////////////////////////////////////
class ScrapLoop : public SimNode {
  public:
    const T_Config& cfg; // experiment knobs: scrap recycle on/off
    T_Mass wip;
    bool busy = false;
    double recycled = 0;  // cumulative scrap REE returned to liquor
    bool leached = false; // the map ran for this batch (it must run ONCE —
                          // re-applying it on every blocked push retry would
                          // bleed (1-r) of the remainder to the pond again
                          // and again until the liquor vanishes: the Z5.5-gate
                          // bug, found from recycled ≪ scrap-generated)
    ScrapLoop(const T_Config& c) : SimNode("ScrapLoop"), cfg(c) {
        Priority = P_SCRAP;
        wip.max_tons = SCRAP_MAX_CAMPAIGN;
        reads(g_scrap, "pooled scrap");
        writes(g_product, "didymium liquor"); writes(g_pond, "leach residue");
        register_blob(&wip);
    }
    void Behavior() {
        for (;;) {
            if (busy) {
                if (!leached) {
                    double r = cfg.scrap_loop_on
                        ? Triag(SCRAP_R_MID, SCRAP_R_MIN, SCRAP_R_MAX) : 0.0;
                    for (int el = 0; el < N_ELEMS; el++) {
                        double back = wip.elem[el] * r;
                        g_pond.elem[el] += wip.elem[el] - back;
                        wip.elem[el] = back; // liquor waits HERE for tank space
                    }
                    // Pond the Fe/B leach residue FIRST, then push the liquor:
                    // mass_move is proportional (elem AND waste move
                    // together), so pushing with waste still aboard would
                    // flush the Fe/B into the product tank (the Z5.4 bug).
                    g_pond.waste += wip.waste;
                    wip.waste = 0;
                    leached = true;
                }
                // Push the liquor into the product tank (cap-clamped). Pure
                // retries from here — the map above never runs again.
                if (wip.reo() > SX_EPS) {
                    if (g_product.tons() + wip.reo() > g_product.max_tons) {
                        Wait(POLL); // product tank full — hold the batch
                        continue;
                    }
                    double moved = mass_move(wip, g_product, wip.reo());
                    recycled += moved;
                }
                leached = false;
                busy = false;
                F_SCRAP.Release(this);
                Wait(POLL);
            } else {
                double scrap = g_scrap.tons();
                if (scrap < SCRAP_MIN_CAMPAIGN) { Wait(POLL); continue; }
                // With the loop disabled (--no-scrap) the campaigns still run
                // at r = 0: the scrap is leached-and-dumped (trucked to the
                // pond) instead of recycled — the yield experiment keeps the
                // LINE running rather than freezing on a full shed.
                double tons = std::min(scrap, SCRAP_MAX_CAMPAIGN);
                F_SCRAP.Seize(this);
                mass_move(g_scrap, wip, tons);
                double rate = Triag(SCRAP_RATE_MID, SCRAP_RATE_MIN, SCRAP_RATE_MAX);
                Wait(tons / rate);
                busy = true;
            }
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Forward decls for the report helpers (defined below, after the classes).
//////////////////////////////////////////////////////////////////////////////
static void print_report(const T_Config& cfg);
static void sx_train_inventory(const T_Config& cfg, double* train, double* product, double* raff);

//////////////////////////////////////////////////////////////////////////////
// Reporter — the old log_report, every 30 days.
//////////////////////////////////////////////////////////////////////////////
class Reporter : public SimNode {
  public:
    const T_Config& cfg;
    Reporter(const T_Config& c) : SimNode("Reporter", /*observer=*/true), cfg(c) {
        Priority = P_REPORTER;
    }
    void Behavior() {
        for (;;) {
            Wait(30 * DAY);
            print_report(cfg);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// DailySampler — once per simulated day: record the time-weighted stock
// statistics and (if enabled) the experiment CSV "D" line (the PLS tank feed
// composition, and the two pure sinks as cumulative snapshots — differencing
// them gives the daily flows).
//////////////////////////////////////////////////////////////////////////////
class DailySampler : public SimNode {
  public:
    const T_Config& cfg; // experiment knobs (stage/furnace counts)
    FILE* csv;           // optional experiment log (D records)
    DailySampler(const T_Config& c, FILE* csv_)
        : SimNode("DailySampler", /*observer=*/true), cfg(c), csv(csv_) {
        Priority = P_SAMPLER;
    }
    void Behavior() {
        for (;;) {
            record();
            Wait(DAY);
        }
    }
    void record() {
        S_PAD     (g_miner->pad.tons());
        S_TRUCK   (g_truck->box.tons());
        S_CRFEED  (g_crusher->feed.tons());
        S_CRSURGE (g_crusher->out.tons());
        S_FLOTFEED(g_flot->feed.tons());
        S_QCONC   (g_flot->out.tons());
        S_DIGFEED (g_digest->feed.tons());
        S_PLS     (g_digest->out.reo());
        S_DAYTANK (g_digest->acid.tons());
        S_CHEMTANK(g_chem->tank.tons());
        {
            double belts = 0;
            for (int i = 0; i < MAX_BELT_CELLS; i++) {
                belts += g_belt_ore->belt[i].tons() + g_belt_conc->belt[i].tons()
                       + g_belt_pls->belt[i].tons() + g_pipe->belt[i].tons();
            }
            S_BELTS(belts);
        }
        double train_reo, prod_reo, raff_reo;
        sx_train_inventory(cfg, &train_reo, &prod_reo, &raff_reo);
        S_TRAIN(train_reo);
        S_PRODUCT(prod_reo);
        S_RAFF(raff_reo);
        S_OXSILO(g_oxsup->silo.chem);
        S_CAKE(g_precip->out.tons());
        S_OXIDE(g_calcine->out.tons());
        S_METAL(g_metal.tons());
        S_ALLOY(g_alloy->out.tons());
        S_GREEN(g_mill->out.tons());
        S_BLOCKS(g_blocks.tons());
        S_MAGNETS(g_magnets.tons());
        S_SCRAP(g_scrap.tons());
        S_ADDSTOCK(g_additives.reo());
        int red_down = 0;
        for (int i = 0; i < cfg.reduct_n; i++)
            if (g_furnace[i]->state == ReductFurnace::R_DOWN) red_down++;
        S_REDDOWN(red_down);
        int down = 0;
        for (int i = 0; i < cfg.sx_n; i++)
            if (g_mixer[i]->state == SxStage::S_DOWN) down++;
        S_DOWNCNT(down);

        if (csv) {
            T_Mass& pls = g_digest->out;
            fprintf(csv, "D,%.4f", Time / DAY);
            fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", pls.tons(),
                    pls.elem[0], pls.elem[1], pls.elem[2], pls.elem[3], pls.elem[4]);
            fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", g_product.reo(),
                    g_product.elem[0], g_product.elem[1], g_product.elem[2],
                    g_product.elem[3], g_product.elem[4]);
            fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", g_raffinate.reo(),
                    g_raffinate.elem[0], g_raffinate.elem[1], g_raffinate.elem[2],
                    g_raffinate.elem[3], g_raffinate.elem[4]);
            // Zone-4 series (v2 of the CSV, documented in the zone-4 doc):
            // oxide store, then metal ingots (each: total REO + per element).
            fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", g_calcine->out.reo(),
                    g_calcine->out.elem[0], g_calcine->out.elem[1], g_calcine->out.elem[2],
                    g_calcine->out.elem[3], g_calcine->out.elem[4]);
            fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", g_metal.reo(),
                    g_metal.elem[0], g_metal.elem[1], g_metal.elem[2],
                    g_metal.elem[3], g_metal.elem[4]);
            // Zone-5 series (v3): finished magnets (total + per element).
            fprintf(csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n", g_magnets.reo(),
                    g_magnets.elem[0], g_magnets.elem[1], g_magnets.elem[2],
                    g_magnets.elem[3], g_magnets.elem[4]);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Zone-3 summary (spec §6 P1) — the numbers the experiments read: train REO
// inventory, product tonnage, raffinate.
//////////////////////////////////////////////////////////////////////////////
static void sx_train_inventory(const T_Config& cfg, double* train, double* product, double* raff) {
    double t = 0;
    for (int i = 0; i < cfg.sx_n; i++) {
        t += g_liq[i].reo() + g_spg[i].reo();
        t += g_mixer[i]->wip.reo() + g_mixer[i]->mass.reo();
    }
    t += g_strip->mass.reo() + g_strip->wip.reo() + g_strip->out.reo() + g_strip->org.reo();
    t += g_ferry_loaded->hold.reo();
    t += g_ferry_barren->hold.reo();
    t += g_ferry_recycle->hold.reo();
    *train = t;
    *product = g_product.reo();
    *raff = g_raffinate.reo();
}

//////////////////////////////////////////////////////////////////////////////
// Report — the old log_report (console, every 30 days + at the end).
//////////////////////////////////////////////////////////////////////////////
static void print_report(const T_Config& cfg) {
    Print("day %.1f\n", Time / DAY);

    Print("  %-7s%.1f\n",   "mine0", g_miner->pad.tons());
    Print("  %-7s%.1ft %lldc\n", "acid0", g_chem->tank.tons(), (long long)g_chem->chem_cars);
    Print("  %-7s%.1f\n",   "truck0", g_truck->box.tons());
    Print("  %-7s%.1f/%.1f\n", "crush0", g_crusher->feed.tons(), g_crusher->out.tons());
    {
        double belt_tons = 0;
        for (int c = 0; c < MAX_BELT_CELLS; c++) belt_tons += g_belt_ore->belt[c].tons();
        Print("  %-7s%.1f\n", "belt0", belt_tons);
    }
    Print("  %-7s%.1f/%.1f\n", "flot0", g_flot->feed.tons(), g_flot->out.tons());
    Print("  %-7s%.1f\n",   "tail0", g_dam.tons());
    {
        double belt_tons = 0;
        for (int c = 0; c < MAX_BELT_CELLS; c++) belt_tons += g_belt_conc->belt[c].tons();
        Print("  %-7s%.1f\n", "belt1", belt_tons);
    }
    {
        double pipe_tons = 0;
        for (int c = 0; c < MAX_BELT_CELLS; c++) pipe_tons += g_pipe->belt[c].tons();
        Print("  %-7s%.1f\n", "pipe0", pipe_tons);
    }
    Print("  %-7s%.1f/%.1f  acid %.1f\n", "dig0",
          g_digest->wip.tons(), g_digest->out.tons(), g_digest->acid.tons());
    Print("  %-7s%.1f\n",   "tail1", g_pond.tons());
    {
        double belt_tons = 0;
        for (int c = 0; c < MAX_BELT_CELLS; c++) belt_tons += g_belt_pls->belt[c].tons();
        Print("  %-7s%.1f\n", "belt2", belt_tons);
    }
    for (int s = 0; s < cfg.sx_n; s++) {
        Print("  %-7s%.1f\n", (std::string("sxL") + (s < 9 ? "0" : "") + std::to_string(s + 1)).c_str(),
              g_liq[s].tons());
        Print("  %-7s%.1f\n", (std::string("sxS") + (s < 9 ? "0" : "") + std::to_string(s + 1)).c_str(),
              g_spg[s].tons());
        double aq = g_mixer[s]->wip.reo();
        double og = g_mixer[s]->mass.reo();
        Print("  %-7s%.1f/%.1f%s\n",
              (std::string("sx") + std::to_string(s)).c_str(), aq, og,
              (g_mixer[s]->state == SxStage::S_DOWN) ? "  DOWN" : "");
    }
    Print("  %-7s%.1f/%.1f%s\n", "strip0", g_strip->wip.tons(), g_strip->out.tons(),
          g_strip->recycle_batch ? "  offspec" : "");
    Print("  %-7s%.1f\n", "ferry0", g_ferry_loaded->hold.tons());
    Print("  %-7s%.1f\n", "ferry1", g_ferry_barren->hold.tons());
    Print("  %-7s%.1f\n", "ferry2", g_ferry_recycle->hold.tons());
    Print("  %-7s%.1f\n", "raffinate", g_raffinate.tons());
    Print("  %-7s%.1f\n", "product", g_product.tons());
    Print("  %-7s%.1f\n", "pump0", g_pump->hold.tons());
    Print("  %-7s%.1f\n", "add", g_additives.tons());
    Print("  %-7s%.1f  (rate %.2f t/d%s)\n", "oxacid0", g_oxsup->silo.chem,
          g_oxsup->planned_rate,
          (Time < g_oxsup->disrupted_until) ? "  DISRUPTED" : "");
    Print("  %-7s%.1f/%.1f%s\n", "prec0", g_precip->wip.tons(), g_precip->out.tons(),
          g_precip->busy ? "  busy" : "");
    Print("  %-7s%.1f/%.1f%s\n", "calc0", g_calcine->wip.tons(), g_calcine->out.tons(),
          g_calcine->busy ? "  busy" : "");
    Print("  %-7s%.1f\n", "effl", g_effluent.tons());
    for (int i = 0; i < cfg.reduct_n; i++) {
        char nm[8];
        snprintf(nm, sizeof(nm), "red%d", i);
        Print("  %-7s%.1f%s\n", nm, g_furnace[i]->wip.tons(),
              (g_furnace[i]->state == ReductFurnace::R_DOWN) ? "  DOWN" : "");
    }
    Print("  %-7s%.1f\n", "ingot", g_metal.tons());
    Print("  %-7s%.1f\n", "slag", g_slag.tons());
    Print("  %-7s%.1f\n", "add0", g_additives.tons());
    Print("  %-7s%.1f%s\n", "alloy0", g_alloy->wip.tons(),
          (g_alloy->state == AlloyFurnace::A_DOWN) ? "  DOWN" : "");
    Print("  %-7s%.1f\n", "flake", g_alloy->out.tons());
    Print("  %-7s%.1f\n", "mill0", g_mill->wip.tons());
    Print("  %-7s%.1f\n", "green", g_mill->out.tons());
    for (int i = 0; i < SINTER_N; i++) {
        char nm[8];
        snprintf(nm, sizeof(nm), "sint%d", i);
        Print("  %-7s%.1f%s\n", nm, g_sinter[i]->wip.tons(),
              (g_sinter[i]->state == SinterFurnace::SI_DOWN) ? "  DOWN" : "");
    }
    Print("  %-7s%.1f\n", "blocks", g_blocks.tons());
    Print("  %-7s%.1f\n", "mach0", g_mach->wip.tons());
    Print("  %-7s%.1f\n", "scrap0", g_scrap.tons());
    Print("  %-7s%.1f\n", "magnets", g_magnets.tons());

    double train, prod_reo, raff_reo;
    sx_train_inventory(cfg, &train, &prod_reo, &raff_reo);
    double purity = prod_reo > SX_EPS
        ? (g_product.elem[2] + g_product.elem[3] + g_product.elem[4]) / prod_reo : 0.0;
    Print("  sx     train %.1f t REO | product %.1f t @ %.1f %% | raffinate %.1f t"
          " | offspec recycled %.1f t\n",
          train, prod_reo, 100.0 * purity, raff_reo, g_strip->recycled);

    // Zone-4 KPI line: oxide + metal, yields, energy.
    {
        double ox_reo = g_calcine->out.reo();
        double ox_purity = ox_reo > SX_EPS
            ? (g_calcine->out.elem[2] + g_calcine->out.elem[3] + g_calcine->out.elem[4]) / ox_reo : 0.0;
        double met_reo = g_metal.reo();
        double met_purity = met_reo > SX_EPS
            ? (g_metal.elem[2] + g_metal.elem[3] + g_metal.elem[4]) / met_reo : 0.0;
        double kwh = 0;
        for (int i = 0; i < cfg.reduct_n; i++) kwh += g_furnace[i]->kwh;
        Print("  z4     oxide %.1f t @ %.1f %% | metal %.1f t @ %.1f %% | slag REO %.1f t"
              " | cake %.1f t | effluent REE %.2f t | oxacid burn %.1f t | %.0f MWh\n",
              g_calcine->out.tons(), 100.0 * ox_purity, g_metal.tons(), 100.0 * met_purity,
              g_slag.reo(), g_precip->out.tons(), g_effluent.reo(), g_oxsup->burned,
              kwh / 1000.0);
    }

    // Zone-5 KPI line: the plant's product + the recycle loop.
    {
        double mag_reo = g_magnets.reo();
        double mag_purity = mag_reo > SX_EPS
            ? (g_magnets.elem[2] + g_magnets.elem[3] + g_magnets.elem[4]) / mag_reo : 0.0;
        double days = std::max(Time / DAY, 1.0);
        Print("  z5     magnets %.1f t (%.2f t/d, %.1f %% REE) | scrap %.1f t"
              " | recycled REE %.1f t | Dy additive %.2f t\n",
              g_magnets.tons(), g_magnets.tons() / days, 100.0 * mag_purity,
              g_scrap.tons(), g_scraploop->recycled, g_alloy->additive_used);
    }

    // Global element books: every ton ever created — mined OR imported —
    // must still sit in some blob (zone 5's Dy lots added the second book).
    double books = all_reo_tons();
    double mined_plus = g_miner->reo_mined + g_addsup->reo_imported;
    if (std::abs(books - mined_plus) > 1e-6 * std::max(1.0, mined_plus)) {
        Print("[assert] REO conservation broken by a mass map "
              "(books %.6f vs mined+imported %.6f)\n", books, mined_plus);
        Abort();
    }
}

//////////////////////////////////////////////////////////////////////////////
// Experiment control.
//////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
    // Experiment flags (spec §5): compile-time structure, runtime values.
    // Stage numbers are 1-based; times are days (ttr: hours). Everything
    // lands in one T_Config instance, const for the rest of the run; the
    // seed, end time and csv path are run-once values local to main().
    T_Config cfg;
    i64 seed = SEED;
    i64 end_days = 5 * 365;
    const char* csv_path = nullptr;
    bool topo_dump = false; // --topology: print the runtime node/connection graph
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        auto val = [&]() -> const char* {
            if (++i >= argc) { fprintf(stderr, "[flags] missing value after %s\n", a); exit(1); }
            return argv[i];
        };
        if      (!strcmp(a, "--stages"))     cfg.sx_n  = atoi(val());
        else if (!strcmp(a, "--feed-stage")) cfg.sx_feed = atoi(val());
        else if (!strcmp(a, "--purity"))     cfg.sx_purity_target = atof(val());
        else if (!strcmp(a, "--kill-stage")) cfg.sx_kill_stage = atoi(val());
        else if (!strcmp(a, "--kill-at"))    cfg.sx_kill_at_d  = atof(val());
        else if (!strcmp(a, "--repair-at"))  cfg.sx_repair_at_d = atof(val());
        else if (!strcmp(a, "--tbf"))        cfg.sx_tbf_d = atof(val());
        else if (!strcmp(a, "--ttr"))        cfg.sx_ttr_h = atof(val());
        else if (!strcmp(a, "--reduct"))     cfg.reduct_n = atoi(val());
        else if (!strcmp(a, "--red-tbf"))     cfg.red_tbf_d = atof(val());
        else if (!strcmp(a, "--red-ttr"))     cfg.red_ttr_d = atof(val());
        else if (!strcmp(a, "--dy-frac"))     cfg.alloy_dy_frac = atof(val());
        else if (!strcmp(a, "--mach-yield")) {
            double y = atof(val());
            cfg.mach_yield_min = y - 0.06;
            cfg.mach_yield_max = y + 0.06;
        }
        else if (!strcmp(a, "--no-scrap"))    cfg.scrap_loop_on = false;
        else if (!strcmp(a, "--topology"))    topo_dump = true;
        else if (!strcmp(a, "--seed"))       seed = atoll(val());
        else if (!strcmp(a, "--end"))        end_days = atoll(val());
        else if (!strcmp(a, "--no-recycle")) cfg.sx_recycle_on = false;
        else if (!strcmp(a, "--csv"))        csv_path = val();
        else {
            fprintf(stderr, "[flags] unknown argument '%s' "
                    "(the old positional trace path is gone — the raylib viewer "
                    "trace is not part of the SIMLIB port)\n", a);
            exit(1);
        }
    }

    if (cfg.sx_n < 2 || cfg.sx_n > MAX_STAGES) {
        fprintf(stderr, "--stages: need at least a scrub and an extract stage (max %d)\n",
                MAX_STAGES);
        exit(1);
    }
    if (cfg.sx_feed < 2 || cfg.sx_feed > cfg.sx_n) {
        fprintf(stderr, "--feed-stage must sit inside the train\n");
        exit(1);
    }
    if (cfg.sx_purity_target <= 0.0 || cfg.sx_purity_target >= 1.0) {
        fprintf(stderr, "--purity out of range\n");
        exit(1);
    }
    if (cfg.sx_kill_stage > cfg.sx_n) {
        fprintf(stderr, "--kill-stage: no such stage\n");
        exit(1);
    }
    if (cfg.reduct_n < 1 || cfg.reduct_n > REDUCT_MAX_N) {
        fprintf(stderr, "--reduct: need 1..%d furnaces\n", REDUCT_MAX_N);
        exit(1);
    }
    if (cfg.alloy_dy_frac < 0.0 || cfg.alloy_dy_frac > 0.05) {
        fprintf(stderr, "--dy-frac out of range (0..0.05)\n");
        exit(1);
    }
    if (cfg.mach_yield_min <= 0.3 || cfg.mach_yield_max >= 1.0) {
        fprintf(stderr, "--mach-yield out of range\n");
        exit(1);
    }

    // RNG: install mt19937_64 as SIMLIB's base generator (see top comment).
    g_rng.seed((unsigned long long)seed);
    SetBaseRandomGenerator(mt_random);

    FILE* csv = nullptr;
    if (csv_path) {
        csv = fopen(csv_path, "w");
        if (csv) fprintf(csv, "type,day,tons,purity,La,Ce,Pr,Nd,Dy,offspec\n");
        else fprintf(stderr, "[csv] could not open '%s'\n", csv_path);
    }

    Print("IMS-T8 rare-earth chain — SIMLIB port of main.cpp\n");

    Init(0.0, (double)end_days * DAY);

    // Register the shared sinks first so every constructor can rely on them.
    // name_blob is cosmetic — the topology's join key is the blob pointer.
    register_blob(&g_dam);       name_blob(&g_dam, "tailings dam");
    register_blob(&g_pond);      name_blob(&g_pond, "residue pond");
    register_blob(&g_raffinate); name_blob(&g_raffinate, "raffinate");
    register_blob(&g_product);   name_blob(&g_product, "product tank");
    register_blob(&g_additives); name_blob(&g_additives, "Dy additive store");
    register_blob(&g_effluent);  name_blob(&g_effluent, "effluent");
    register_blob(&g_slag);      name_blob(&g_slag, "electrolysis sludge");
    register_blob(&g_metal);     name_blob(&g_metal, "ingot store");
    register_blob(&g_magnets);   name_blob(&g_magnets, "magnets");
    register_blob(&g_scrap);     name_blob(&g_scrap, "scrap store");
    register_blob(&g_blocks);    name_blob(&g_blocks, "blocks store");
    g_blocks.max_tons = BLOCKS_CAP; // shared sintered-blocks store
    g_scrap.max_tons  = SCRAP_CAP;  // pooled zone-5 losses
    // Zone 4 turns the didymium store into a capped feed tank — the first
    // back-pressure on the SX product push (intended physics, doc §3.1).
    g_product.max_tons = PRODUCT_TANK_CAP;

    // miner -> truck ─> crusher -> belt ─> flotation -> rejects ─> dam
    // Creating the supplier builds the whole chem subsystem — the delivery
    // pipe, the S&OP scrum and the disruption clock, wired statically here.
    g_miner   = new Miner;
    g_chem    = new ChemSupplier;
    g_scrum   = new ChemScrum;
    g_scrum->wire(g_scrum->src, g_chem, "sets chem_cars");        // control edge
    g_disrupt = new ChemDisruption;
    g_disrupt->wire(g_disrupt->src, g_chem, "suspends timetable"); // control edge
    g_truck   = new HaulTruck;
    g_truck->wire(g_truck->pad, &g_miner->pad, DIR_IN, "ROM pad");
    g_crusher = new Crusher;
    g_truck->wire(g_truck->crusher_feed, &g_crusher->feed, DIR_OUT, "crusher feed");
    g_flot    = new Flotation;
    g_belt_ore  = new Conveyor("Belt conveyor", &g_crusher->out, &g_flot->feed);
    g_belt_conc = new Conveyor("Concentrate belt", &g_flot->out, nullptr);
    g_pipe      = new ChemPipe;
    g_pipe->wire(g_pipe->src_tank, &g_chem->tank, DIR_IN, "acid tank farm");
    g_scrum->reads(g_chem->tank, "tank level"); // the deficit term reads the farm
    g_digest    = new Digest;
    g_scrum->wire(g_scrum->dig, g_digest, "reads acid burn"); // control edge
    g_pipe->wire(g_pipe->dst_tank, &g_digest->acid, DIR_OUT, "acid day tank");
    g_belt_conc->wire(g_belt_conc->dst, &g_digest->feed, DIR_OUT, "digest feed");
    g_belt_pls  = new Conveyor("PLS belt", &g_digest->out, nullptr); // dst wired below

    register_blob(&g_miner->pad); name_blob(&g_miner->pad, "ROM pad");
    register_blob(&g_truck->box); name_blob(&g_truck->box, "truck box");

    // Zone 3 — the solvent-extraction train: each stage is a liquor tank L(i),
    // a sponge tank O(i) and a mixer M(i), created in train order.
    for (int s = 0; s < cfg.sx_n; s++) {
        g_liq[s].max_tons = (s == 0) ? SX_SCRUB_SLUG : SX_AQ_CAP;
        //            ^ stage 1's tank holds exactly ONE pump pulse — the pump's
        //              slug passes through intact; a full tank triggers the
        //              surge relief, which keeps the liquor column alive while
        //              sponge is away
        g_spg[s].max_tons = HUGE_VAL;       // sponge: multi-slug buffer (share pulls)
        // Seed the closed solvent loop: one clean slug per sponge tank, plus a
        // second slug on the extraction side (48 slugs total). The mixers'
        // empty stocks are the surplus holes that let the slugs circulate (a
        // fully packed pipeline deadlocks head-to-tail — the sliding-puzzle rule).
        g_spg[s].waste = SX_W_ORG;
        if (s >= 16) g_spg[s].waste += SX_W_ORG; // extra solvent on the extraction side
        register_blob(&g_liq[s]); register_blob(&g_spg[s]);
        char nm[16]; // names for the topology dump
        snprintf(nm, sizeof(nm), "sxL%02d", s + 1); name_blob(&g_liq[s], nm);
        snprintf(nm, sizeof(nm), "sxS%02d", s + 1); name_blob(&g_spg[s], nm);
    }
    for (int s = 0; s < cfg.sx_n; s++) g_mixer[s] = new SxStage(s, cfg);

    g_strip         = new SxStrip(cfg, csv);
    g_ferry_loaded  = new SxFerry(SxFerry::FERRY_LOADED,  SX_FERRY_LOADED_TAU,  "Loaded-org ferry");
    g_ferry_barren  = new SxFerry(SxFerry::FERRY_BARREN,  SX_FERRY_BARREN_TAU,  "Barren-org ferry");
    g_ferry_recycle = new SxFerry(SxFerry::FERRY_RECYCLE, SX_FERRY_RECYCLE_TAU, "Off-spec recycle");
    g_ferry_loaded->wire(g_ferry_loaded->src_blob, &g_spg[0], DIR_IN, "stage-1 sponge");
    g_ferry_loaded->wire(g_ferry_loaded->dst_blob, &g_strip->mass, DIR_OUT, "loaded buffer");
    g_ferry_barren->wire(g_ferry_barren->src_blob, &g_strip->org, DIR_IN, "barren bank");
    g_ferry_barren->wire(g_ferry_barren->dst_blob, &g_spg[cfg.sx_n - 1], DIR_OUT, "stage-N sponge");
    g_ferry_recycle->wire(g_ferry_recycle->dst_blob, &g_liq[cfg.sx_feed - 1], DIR_OUT, "stage-F liquor");
    g_strip->writes(g_ferry_recycle->hold, "off-spec liquor"); // the strip pushes the cargo
    g_pump = new ScrubPump;
    g_pump->wire(g_pump->stage1_tank, &g_liq[0], DIR_OUT, "stage-1 liquor");

    // PLS pushes straight into stage F's liquor tank (spec §4: processors pull
    // nothing from stores; deliveries land in the tank its mixer polls).
    g_belt_pls->wire(g_belt_pls->dst, &g_liq[cfg.sx_feed - 1], DIR_OUT, "stage-F liquor");

    // Zone 4 — oxides and metal: oxalic-acid stream feeds the precipitation,
    // whose cake feeds the calcination, whose oxide store feeds the reduction
    // potline; the metal ingots land in g_metal (Zone 5's feed). All fed by
    // the capped didymium product tank.
    g_metal.max_tons = METAL_CAP;
    g_oxsup    = new OxSupplier;
    g_precip   = new Precip;
    g_precip->reads(g_oxsup->silo, "oxalic silo"); // reagent precondition
    g_calcine  = new Calcine;
    g_calcine->wire(g_calcine->src, &g_precip->out, DIR_IN, "cake store");
    for (int i = 0; i < cfg.reduct_n; i++) {
        g_furnace[i] = new ReductFurnace(i, cfg);
        g_furnace[i]->reads(g_calcine->out, "oxide store");
    }

    // Zone 5 — the magnet line: imported Dy + didymium ingots -> alloy
    // flakes -> powder/green compacts -> sintered blocks -> finished
    // magnets, with all yield losses pooling into the scrap store and the
    // leach loop returning them as didymium liquor to the product tank.
    g_addsup   = new AdditiveSupplier;
    g_alloy    = new AlloyFurnace(cfg);
    g_mill     = new MillPress;
    g_mill->wire(g_mill->src, &g_alloy->out, DIR_IN, "flake store");
    for (int i = 0; i < SINTER_N; i++) {
        g_sinter[i] = new SinterFurnace(i);
        g_sinter[i]->reads(g_mill->out, "flake store");
    }
    g_mach     = new Machining(cfg);
    g_scraploop = new ScrapLoop(cfg);

    // Experiment: the stage killer targets the 1-based stage's mixer.
    StageKiller* killer = nullptr;
    if (cfg.sx_kill_stage > 0) {
        killer = new StageKiller(cfg);
        killer->wire(killer->target, g_mixer[cfg.sx_kill_stage - 1], "kills");
    }
    Reporter*     reporter = new Reporter(cfg);
    DailySampler* sampler  = new DailySampler(cfg, csv);

    // Activate everything (calendar order at t=0 follows the priorities set
    // in the constructors, mirroring the old engine's node-creation order).
    g_miner->Activate();
    g_chem->Activate();
    g_scrum->Activate();
    g_disrupt->Activate();
    g_truck->Activate();
    g_crusher->Activate();
    g_belt_ore->Activate();
    g_flot->Activate();
    g_belt_conc->Activate();
    g_pipe->Activate();
    g_digest->Activate();
    g_belt_pls->Activate();
    for (int s = 0; s < cfg.sx_n; s++) g_mixer[s]->Activate();
    g_strip->Activate();
    g_ferry_loaded->Activate();
    g_ferry_barren->Activate();
    g_ferry_recycle->Activate();
    g_pump->Activate();
    g_oxsup->Activate();
    g_precip->Activate();
    g_calcine->Activate();
    for (int i = 0; i < cfg.reduct_n; i++) g_furnace[i]->Activate();
    g_addsup->Activate();
    g_alloy->Activate();
    g_mill->Activate();
    for (int i = 0; i < SINTER_N; i++) g_sinter[i]->Activate();
    g_mach->Activate();
    g_scraploop->Activate();
    if (killer) killer->Activate();
    reporter->Activate();
    sampler->Activate();

    // Topology: verify the declarations (loud on mistakes — the
    // conservation-assert philosophy), then dump the graph on --topology.
    // The model never rewires at runtime (kill/repair is state on the node),
    // so this snapshot is valid for the whole run.
    topology_audit();
    if (topo_dump) topology_dump();

    Run(); // - simulation run: SIMLIB stops at EndTime (5 years by default)

    if (csv) fclose(csv);

    Print("done at day %.1f\n", Time / DAY);
    print_report(cfg);

    // SIMLIB statistics outputs.
    F_CRUSHER.Output(); F_FLOT.Output(); F_DIGEST.Output(); F_STRIP.Output();
    for (int s = 0; s < cfg.sx_n; s++) g_mixer[s]->fac->Output();
    ST_LOADED.Output(); ST_BARREN.Output();
    S_PAD.Output(); S_TRUCK.Output(); S_CRFEED.Output(); S_CRSURGE.Output();
    S_FLOTFEED.Output(); S_QCONC.Output(); S_DIGFEED.Output(); S_PLS.Output();
    S_DAYTANK.Output(); S_CHEMTANK.Output(); S_BELTS.Output(); S_TRAIN.Output();
    S_PRODUCT.Output(); S_RAFF.Output(); S_DOWNCNT.Output();
    S_OXSILO.Output(); S_CAKE.Output(); S_OXIDE.Output(); S_METAL.Output();
    S_REDDOWN.Output();
    S_ALLOY.Output(); S_GREEN.Output(); S_BLOCKS.Output(); S_MAGNETS.Output();
    S_SCRAP.Output(); S_ADDSTOCK.Output();
    ST_BATCH_TONS.Output(); ST_BATCH_PURITY.Output(); H_BATCH_PURITY.Output();
    ST_RED_BATCH.Output(); ST_RED_YIELD.Output();
    ST_MAG_BATCH.Output(); ST_MAG_YIELD.Output();
    for (int i = 0; i < cfg.reduct_n; i++) g_furnace[i]->fac->Output();
    F_PRECIP.Output(); F_CALCINE.Output();
    g_alloy->fac->Output();
    for (int i = 0; i < SINTER_N; i++) g_sinter[i]->fac->Output();
    F_MILL.Output(); F_MACH.Output(); F_SCRAP.Output();
    SIMLIB_statistics.Output();
    return 0;
}
