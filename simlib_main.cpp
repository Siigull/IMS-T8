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
//////////////////////////////////////////////////////////////////////////////

#include <simlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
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
// runtime values.
//////////////////////////////////////////////////////////////////////////////
constexpr i64 SEED = 'm' + 'e' + 'o' + 'w';

i64    g_seed     = SEED;
i64    g_end_days = 5 * 365;

int    g_sx_n             = 32;    // stage nodes N (~160 physical contacts)
int    g_sx_feed          = 13;    // feed stage F, 1-based: scrub 1..F-1, extract F..N
double g_sx_purity_target = 0.995; // (Pr+Nd+Dy)/Σ REO, the didymium spec
int    g_sx_kill_stage    = -1;    // 1-based stage number, -1 = off (E2)
double g_sx_kill_at_d     = 0.0;   // days
double g_sx_repair_at_d   = -1.0;  // days, -1 = never
double g_sx_tbf_d         = 45.0;  // mean time between stage failures, days
double g_sx_ttr_h         = 24.0;  // median stage repair, hours
bool   g_sx_recycle_on    = true;  // route off-spec product back into stage F

double g_reo_mined   = 0;   // global books: everything the mine ever dug
double g_sx_recycled = 0;   // cumulative off-spec tons sent back to stage F

double g_chem_disrupted_until = -1.0; // market/logistics hazard horizon
double g_chem_burned          = 0;   // acid burn bookkeeping (the scrum reads this)

// Optional experiment log (spec §5): per-strip-batch records + daily snapshots
// ("B" = batch, "D" = day) — the raw series behind E1/E3/E5.
FILE*  g_csv    = nullptr;
double g_csv_day = -1;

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
static T_Mass g_product;    // the didymium store (Pr+Nd+Dy)
static T_Mass g_additives;  // imported additives — outside the ore chain (no source scheduled)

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

// Batch statistics — recorded at every strip batch completion.
static Stat      ST_BATCH_TONS   ("SX strip batch size [t REO]");
static Stat      ST_BATCH_PURITY ("SX strip batch purity (Pr+Nd+Dy)/REO");
static Histogram H_BATCH_PURITY  ("SX batch purity histogram", 0.90, 0.005, 20);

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
};

//////////////////////////////////////////////////////////////////////////////
// Miner — digs ore batches onto the ROM pad.
// The RNG draws still happen every cycle even when the batch cannot land
// (full pad), exactly like the old engine — only the deposit is skipped.
//////////////////////////////////////////////////////////////////////////////
class Miner : public Process {
  public:
    T_Mass pad;              // the ROM pad (this node's stock), cap 500 t
    Miner() { pad.max_tons = ROM_PAD_CAP; Priority = P_MINER; }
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
                g_reo_mined += reo; // global books (checked in the report)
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
class HaulTruck : public Process {
  public:
    enum E_State { TRUCK_LOAD, TRUCK_HAUL, TRUCK_TRAVEL_TO_MINE, TRUCK_TRAVEL_TO_EXTRACTION };
    T_Mass box;            // the truck box, cap = one truckload
    E_State state = TRUCK_LOAD;
    T_Mass* pad;           // the mine's ROM pad
    T_Mass* crusher_feed;  // the crusher's feed bin
    HaulTruck() { box.max_tons = TRUCK_CAPACITY; Priority = P_TRUCK; }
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
class Crusher : public Process {
  public:
    T_Mass feed, wip, out; // feed bin / chamber / surge stock
    bool busy = false;
    Crusher() {
        feed.max_tons = CRUSHER_FEED_CAP;
        wip.max_tons  = CRUSHER_WIP_CAP;
        out.max_tons  = CRUSHER_OUT_CAP;
        Priority = P_CRUSHER;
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
class Conveyor : public Process {
  public:
    T_Mass belt[MAX_BELT_CELLS];
    int head = 1;
    T_Mass* src_out; // upstream out-stock we pull from
    T_Mass* dst;     // downstream stock we discharge into
    Conveyor(const char* name, T_Mass* src, T_Mass* dst_) {
        SetName(std::string(name));
        for (int i = 0; i < MAX_BELT_CELLS; i++) belt[i].max_tons = BELT_CELL_CAP;
        src_out = src; dst = dst_;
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
class ChemPipe : public Process {
  public:
    T_Chem_Mass belt[MAX_BELT_CELLS];
    int head = 1;
    T_Chem_Mass* src_tank;
    T_Chem_Mass* dst_tank;
    ChemPipe() {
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
class Flotation : public Process {
  public:
    T_Mass feed, wip, out; // conditioner feed / circuit / Q_CONC
    bool busy = false;
    Flotation() {
        feed.max_tons = FLOT_FEED_CAP;
        wip.max_tons  = FLOT_WIP_CAP;
        out.max_tons  = Q_CONC_CAP;
        Priority = P_FLOT;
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
class Digest : public Process {
  public:
    T_Mass feed, wip, out;  // feed storage / kiln+leach / PLS tank
    T_Chem_Mass acid;       // acid day tank, refilled by the pipe
    bool busy = false;
    Digest() {
        feed.max_tons = DIGEST_FEED_CAP;
        wip.max_tons  = DIGEST_WIP_CAP;
        out.max_tons  = DIGEST_MAX_PLS;
        acid.max_tons = DIGEST_DAY_TANK;
        Priority = P_DIGEST;
        register_blob(&feed); register_blob(&wip); register_blob(&out);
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
                    g_chem_burned += a * tons;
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
class ChemSupplier : public Process {
  public:
    T_Chem_Mass tank;   // the acid tonnage itself, cap = tank farm
    i64 chem_cars = 0;  // cars per delivery string (set by the scrum)
    ChemSupplier() { tank.max_tons = CHEM_TANK_CAP; Priority = P_CHEMSRC; }
    void Behavior() {
        Wait(DAY); // first slot at day 1, like the old init (next_tick = 1 DAY)
        for (;;) {
            // The timetable is the railway's: a disruption suspends the stream
            // and the slot fires at recovery, after which the cadence resumes.
            while (Time < g_chem_disrupted_until) Wait(g_chem_disrupted_until - Time);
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
class ChemScrum : public Process {
  public:
    double chem_burned_at_scrum = 0; // chem_burned snapshot at the last scrum
    double chem_last_scrum      = 0; // when the last scrum happened
    ChemSupplier* src;
    ChemScrum() { Priority = P_SCRUM; }
    void Behavior() {
        Wait(DAY); // first scrum at day 1 (old init), after the supplier's slot
        for (;;) {
            double window = std::max(1.0, Time - chem_last_scrum); // days
            double burn = (g_chem_burned - chem_burned_at_scrum) / window; // t/d
            double want = burn + (CHEM_TARGET - src->tank.chem) / CHEM_CATCHUP_DAYS;

            i64 cars = (i64)std::llround(want * (CHEM_DELIVERY_PERIOD / DAY) / CHEM_LOT_TONS);
            i64 lo   = (want > 0.0) ? 1 : 0; // a live contract ships at least one car
            src->chem_cars = std::clamp(cars, lo, CHEM_MAX_CARS);

            chem_burned_at_scrum = g_chem_burned;
            chem_last_scrum = Time;
            Wait(CHEM_SCRUM_PERIOD);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Chem disruption — the market/logistics hazard. Onsets are a renewal process
// (Exp gaps); each suspends the supplier's stream for a lognormal duration.
//////////////////////////////////////////////////////////////////////////////
class ChemDisruption : public Process {
  public:
    ChemDisruption() { Priority = P_DISRUPT; }
    void Behavior() {
        for (;;) {
            Wait(Exponential(CHEM_EVENT_MEAN));
            g_chem_disrupted_until = Time + CHEM_DISRUPT_MEDIAN * Logar(0.0, CHEM_DISRUPT_SIGMA);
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

//////////////////////////////////////////////////////////////////////////////
// SX ferry — timer+move pipes with τ > 0 (spec §3.1). Ferries are the only
// movers of whole organic slugs around the closed solvent loop:
//   loaded  : pulls stage 1's org_out, dumps into the strip's loaded buffer
//   barren  : pulls the strip's barren out, dumps into stage N's org_in
//   recycle : off-spec liquor pushed by the strip, dumps into stage F's aq_in
//////////////////////////////////////////////////////////////////////////////
class SxFerry : public Process {
  public:
    enum E_State { FERRY_AT_SRC, FERRY_TO_DST, FERRY_AT_DST, FERRY_TO_SRC };
    enum E_Kind  { FERRY_LOADED, FERRY_BARREN, FERRY_RECYCLE };
    E_Kind kind;
    double tau;    // one-way transfer time
    T_Mass hold;   // cargo
    E_State state = FERRY_AT_SRC;
    T_Mass* src_blob; // pull side (loaded: stage-1 sponge tank; barren: strip org bank)
    T_Mass* dst_blob; // dump side
    SxFerry(E_Kind k, double tau_, const char* name) : kind(k), tau(tau_) {
        SetName(std::string(name));
        hold.max_tons = (k == FERRY_RECYCLE) ? SX_RECYCLE_FERRY_CAP : HUGE_VAL;
        Priority = (k == FERRY_LOADED) ? P_FERRY1 : (k == FERRY_BARREN) ? P_FERRY2 : P_FERRY3;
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
class SxStage : public Process {
  public:
    enum E_State { S_IDLE, S_FINISH, S_DOWN };
    int idx; // 0-based stage number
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

    SxStage(int i) : idx(i) {
        Priority = (Entity::Priority_t)(P_STAGE_BASE - i);
        input_liquor  = &g_liq[idx];
        input_sponge  = &g_spg[idx];
        output_liquor = (idx < g_sx_n - 1) ? &g_liq[idx + 1] : &g_raffinate;
        output_sponge = (idx > 0) ? &g_spg[idx - 1] : &g_spg[0];
        char nm[32];
        snprintf(nm, sizeof(nm), "SX stage %02d", idx + 1);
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
                if (g_sx_repair_at_d > 0.0) {
                    double at = g_sx_repair_at_d * DAY;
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
                double tbf = Exponential(g_sx_tbf_d * DAY);
                if (tbf < dur) {
                    double ttr = g_sx_ttr_h * HOUR * Logar(0.0, SX_TTR_SIGMA);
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
class SxStrip : public Process {
  public:
    enum E_State { S_IDLE, S_FINISH };
    T_Mass mass; // loaded-slug buffer (ferry1 dumps here, ≤ 2 slugs)
    T_Mass wip;  // in-contact aqueous
    T_Mass out;  // product liquor, drained per batch
    T_Mass org;  // barren-slug bank (≤ 2, pipelined batches)
    E_State state = S_IDLE;
    bool recycle_batch = false; // current batch failed the purity gate
    SxStrip() {
        Priority = P_STRIP;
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

                // Purity gate on the BATCH (§3.4): (Pr+Nd+Dy)/Σ REO — Dy counts
                // as product (magnets).
                double sum    = wip.reo();
                double wanted = wip.elem[2] + wip.elem[3] + wip.elem[4];
                recycle_batch = g_sx_recycle_on && (sum > SX_EPS)
                              && (wanted < g_sx_purity_target * sum);
                if (recycle_batch) g_sx_recycled += sum;

                for (int e = 0; e < N_ELEMS; e++) {
                    out.elem[e] += wip.elem[e];
                    wip.elem[e] = 0;
                }
                org.waste += wip.waste; // barren slug joins any waiting one
                wip.waste = 0;
                ST_BARREN.Enter(this, 1); // slug-count mirror of the bank

                if (g_csv) { // per-batch record: the raw series for E1/E3/E5
                    double p = (sum > SX_EPS) ? wanted / sum : 1.0;
                    fprintf(g_csv, "B,%.4f,%.4f,%.5f,%.4f,%.4f,%.4f,%.4f,%.4f,%d\n",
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
class ScrubPump : public Process {
  public:
    T_Mass hold; // holds at most one carrier slug
    T_Mass* stage1_tank;
    ScrubPump() { hold.max_tons = SX_SCRUB_SLUG; Priority = P_PUMP; }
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
class StageKiller : public Process {
  public:
    SxStage* target = nullptr;
    StageKiller() { Priority = P_KILLER; }
    void Behavior() {
        double at = g_sx_kill_at_d * DAY;
        if (at > Time) Wait(at - Time);
        if (target->state == SxStage::S_DOWN) return; // already down: keep its own repair clock
        target->killed = true;
        target->Activate(Time);
    }
};

//////////////////////////////////////////////////////////////////////////////
// Forward decls for the report helpers (defined below, after the classes).
//////////////////////////////////////////////////////////////////////////////
static void print_report();
static void sx_train_inventory(double* train, double* product, double* raff);

//////////////////////////////////////////////////////////////////////////////
// Reporter — the old log_report, every 30 days.
//////////////////////////////////////////////////////////////////////////////
class Reporter : public Process {
  public:
    Reporter() { Priority = P_REPORTER; }
    void Behavior() {
        for (;;) {
            Wait(30 * DAY);
            print_report();
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// DailySampler — once per simulated day: record the time-weighted stock
// statistics and (if enabled) the experiment CSV "D" line (the PLS tank feed
// composition, and the two pure sinks as cumulative snapshots — differencing
// them gives the daily flows).
//////////////////////////////////////////////////////////////////////////////
class DailySampler : public Process {
  public:
    DailySampler() { Priority = P_SAMPLER; }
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
        sx_train_inventory(&train_reo, &prod_reo, &raff_reo);
        S_TRAIN(train_reo);
        S_PRODUCT(prod_reo);
        S_RAFF(raff_reo);
        int down = 0;
        for (int i = 0; i < g_sx_n; i++)
            if (g_mixer[i]->state == SxStage::S_DOWN) down++;
        S_DOWNCNT(down);

        if (g_csv) {
            T_Mass& pls = g_digest->out;
            fprintf(g_csv, "D,%.4f", Time / DAY);
            fprintf(g_csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", pls.tons(),
                    pls.elem[0], pls.elem[1], pls.elem[2], pls.elem[3], pls.elem[4]);
            fprintf(g_csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", g_product.reo(),
                    g_product.elem[0], g_product.elem[1], g_product.elem[2],
                    g_product.elem[3], g_product.elem[4]);
            fprintf(g_csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n", g_raffinate.reo(),
                    g_raffinate.elem[0], g_raffinate.elem[1], g_raffinate.elem[2],
                    g_raffinate.elem[3], g_raffinate.elem[4]);
        }
    }
};

//////////////////////////////////////////////////////////////////////////////
// Zone-3 summary (spec §6 P1) — the numbers the experiments read: train REO
// inventory, product tonnage, raffinate.
//////////////////////////////////////////////////////////////////////////////
static void sx_train_inventory(double* train, double* product, double* raff) {
    double t = 0;
    for (int i = 0; i < g_sx_n; i++) {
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
static void print_report() {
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
    for (int s = 0; s < g_sx_n; s++) {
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

    double train, prod_reo, raff_reo;
    sx_train_inventory(&train, &prod_reo, &raff_reo);
    double purity = prod_reo > SX_EPS
        ? (g_product.elem[2] + g_product.elem[3] + g_product.elem[4]) / prod_reo : 0.0;
    Print("  sx     train %.1f t REO | product %.1f t @ %.1f %% | raffinate %.1f t"
          " | offspec recycled %.1f t\n",
          train, prod_reo, 100.0 * purity, raff_reo, g_sx_recycled);

    // Global element books: every ton ever created is still in some blob.
    double books = all_reo_tons();
    if (std::abs(books - g_reo_mined) > 1e-6 * std::max(1.0, g_reo_mined)) {
        Print("[assert] REO conservation broken by a mass map "
              "(books %.6f vs mined %.6f)\n", books, g_reo_mined);
        Abort();
    }
}

//////////////////////////////////////////////////////////////////////////////
// Experiment control.
//////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
    // Experiment flags (spec §5): compile-time structure, runtime values.
    // Stage numbers are 1-based; times are days (ttr: hours).
    const char* csv_path = nullptr;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        auto val = [&]() -> const char* {
            if (++i >= argc) { fprintf(stderr, "[flags] missing value after %s\n", a); exit(1); }
            return argv[i];
        };
        if      (!strcmp(a, "--stages"))     g_sx_n  = atoi(val());
        else if (!strcmp(a, "--feed-stage")) g_sx_feed = atoi(val());
        else if (!strcmp(a, "--purity"))     g_sx_purity_target = atof(val());
        else if (!strcmp(a, "--kill-stage")) g_sx_kill_stage = atoi(val());
        else if (!strcmp(a, "--kill-at"))    g_sx_kill_at_d  = atof(val());
        else if (!strcmp(a, "--repair-at"))  g_sx_repair_at_d = atof(val());
        else if (!strcmp(a, "--tbf"))        g_sx_tbf_d = atof(val());
        else if (!strcmp(a, "--ttr"))        g_sx_ttr_h = atof(val());
        else if (!strcmp(a, "--seed"))       g_seed = atoll(val());
        else if (!strcmp(a, "--end"))        g_end_days = atoll(val());
        else if (!strcmp(a, "--no-recycle")) g_sx_recycle_on = false;
        else if (!strcmp(a, "--csv"))        csv_path = val();
        else {
            fprintf(stderr, "[flags] unknown argument '%s' "
                    "(the old positional trace path is gone — the raylib viewer "
                    "trace is not part of the SIMLIB port)\n", a);
            exit(1);
        }
    }

    if (g_sx_n < 2 || g_sx_n > MAX_STAGES) {
        fprintf(stderr, "--stages: need at least a scrub and an extract stage (max %d)\n",
                MAX_STAGES);
        exit(1);
    }
    if (g_sx_feed < 2 || g_sx_feed > g_sx_n) {
        fprintf(stderr, "--feed-stage must sit inside the train\n");
        exit(1);
    }
    if (g_sx_purity_target <= 0.0 || g_sx_purity_target >= 1.0) {
        fprintf(stderr, "--purity out of range\n");
        exit(1);
    }
    if (g_sx_kill_stage > g_sx_n) {
        fprintf(stderr, "--kill-stage: no such stage\n");
        exit(1);
    }

    // RNG: install mt19937_64 as SIMLIB's base generator (see top comment).
    g_rng.seed((unsigned long long)g_seed);
    SetBaseRandomGenerator(mt_random);

    if (csv_path) {
        g_csv = fopen(csv_path, "w");
        if (g_csv) fprintf(g_csv, "type,day,tons,purity,La,Ce,Pr,Nd,Dy,offspec\n");
        else fprintf(stderr, "[csv] could not open '%s'\n", csv_path);
    }

    Print("IMS-T8 rare-earth chain — SIMLIB port of main.cpp\n");

    Init(0.0, (double)g_end_days * DAY);

    // Register the shared sinks first so every constructor can rely on them.
    register_blob(&g_dam); register_blob(&g_pond);
    register_blob(&g_raffinate); register_blob(&g_product); register_blob(&g_additives);

    // miner -> truck ─> crusher -> belt ─> flotation -> rejects ─> dam
    // Creating the supplier builds the whole chem subsystem — the delivery
    // pipe, the S&OP scrum and the disruption clock, wired statically here.
    g_miner   = new Miner;
    g_chem    = new ChemSupplier;
    g_scrum   = new ChemScrum;   g_scrum->src = g_chem;
    g_disrupt = new ChemDisruption;
    g_truck   = new HaulTruck;   g_truck->pad = &g_miner->pad;
    g_crusher = new Crusher;     g_truck->crusher_feed = &g_crusher->feed;
    g_flot    = new Flotation;
    g_belt_ore  = new Conveyor("Belt conveyor", &g_crusher->out, &g_flot->feed);
    g_belt_conc = new Conveyor("Concentrate belt", &g_flot->out, nullptr);
    g_pipe      = new ChemPipe;  g_pipe->src_tank = &g_chem->tank;
    g_digest    = new Digest;
    g_pipe->dst_tank = &g_digest->acid;
    g_belt_conc->dst = &g_digest->feed;
    g_belt_pls  = new Conveyor("PLS belt", &g_digest->out, nullptr); // dst wired below

    register_blob(&g_miner->pad); register_blob(&g_truck->box);

    // Zone 3 — the solvent-extraction train: each stage is a liquor tank L(i),
    // a sponge tank O(i) and a mixer M(i), created in train order.
    for (int s = 0; s < g_sx_n; s++) {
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
    }
    for (int s = 0; s < g_sx_n; s++) g_mixer[s] = new SxStage(s);

    g_strip         = new SxStrip;
    g_ferry_loaded  = new SxFerry(SxFerry::FERRY_LOADED,  SX_FERRY_LOADED_TAU,  "Loaded-org ferry");
    g_ferry_barren  = new SxFerry(SxFerry::FERRY_BARREN,  SX_FERRY_BARREN_TAU,  "Barren-org ferry");
    g_ferry_recycle = new SxFerry(SxFerry::FERRY_RECYCLE, SX_FERRY_RECYCLE_TAU, "Off-spec recycle");
    g_ferry_loaded->src_blob = &g_spg[0];          // stage 1's sponge tank
    g_ferry_loaded->dst_blob = &g_strip->mass;     // strip's loaded buffer
    g_ferry_barren->src_blob = &g_strip->org;      // strip's barren bank
    g_ferry_barren->dst_blob = &g_spg[g_sx_n - 1]; // stage N's sponge tank
    g_ferry_recycle->dst_blob = &g_liq[g_sx_feed - 1]; // stage F's liquor tank
    g_pump = new ScrubPump; g_pump->stage1_tank = &g_liq[0];

    // PLS pushes straight into stage F's liquor tank (spec §4: processors pull
    // nothing from stores; deliveries land in the tank its mixer polls).
    g_belt_pls->dst = &g_liq[g_sx_feed - 1];

    // Experiment: the stage killer targets the 1-based stage's mixer.
    StageKiller* killer = nullptr;
    if (g_sx_kill_stage > 0) {
        killer = new StageKiller;
        killer->target = g_mixer[g_sx_kill_stage - 1];
    }
    Reporter*     reporter = new Reporter;
    DailySampler* sampler  = new DailySampler;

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
    for (int s = 0; s < g_sx_n; s++) g_mixer[s]->Activate();
    g_strip->Activate();
    g_ferry_loaded->Activate();
    g_ferry_barren->Activate();
    g_ferry_recycle->Activate();
    g_pump->Activate();
    if (killer) killer->Activate();
    reporter->Activate();
    sampler->Activate();

    Run(); // - simulation run: SIMLIB stops at EndTime (5 years by default)

    if (g_csv) fclose(g_csv);

    Print("done at day %.1f\n", Time / DAY);
    print_report();

    // SIMLIB statistics outputs.
    F_CRUSHER.Output(); F_FLOT.Output(); F_DIGEST.Output(); F_STRIP.Output();
    for (int s = 0; s < g_sx_n; s++) g_mixer[s]->fac->Output();
    ST_LOADED.Output(); ST_BARREN.Output();
    S_PAD.Output(); S_TRUCK.Output(); S_CRFEED.Output(); S_CRSURGE.Output();
    S_FLOTFEED.Output(); S_QCONC.Output(); S_DIGFEED.Output(); S_PLS.Output();
    S_DAYTANK.Output(); S_CHEMTANK.Output(); S_BELTS.Output(); S_TRAIN.Output();
    S_PRODUCT.Output(); S_RAFF.Output(); S_DOWNCNT.Output();
    ST_BATCH_TONS.Output(); ST_BATCH_PURITY.Output(); H_BATCH_PURITY.Output();
    SIMLIB_statistics.Output();
    return 0;
}
