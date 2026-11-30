/*
    #####################################
    #### Real world simulation match ####
*/

// TODO(Sigull): Can there be two transactions which depend on each other.
//               Is that even an issue?

// TODO(Sigull): My first time doing ECS. Should I pass by id more and by how much.

// NOTE(Sigull): Starting to think that a purely wakeup thing, than this tick thing, 
//               would have been easier. Idk.

// TODO(Sigull): Refactor into at least a little cpp. Like constructors and shit.
// TODO(Sigull): Refactor vars to the start of block etc.

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <iostream>
#include <iomanip>
#include <algorithm>
#include <cstring>
#include <cstdio>

#define i64 int64_t
#define u64 uint64_t
#define b32 int32_t

#define T_ID int64_t

// Base simulation time is in milliseconds.
constexpr i64 MS   =          1;
constexpr i64 SEC  =      1'000;
constexpr i64 MIN  =     60'000;
constexpr i64 HOUR =  3'600'000;
constexpr i64 DAY  = 86'400'000;

// ###################### Miner params ################################
// Miner params — realistic setup, rationale in zone1-ore-extraction.md §3.2–§3.4.
//
// - Exp arrivals: uncoordinated external supply, memoryless gaps.
//
// - U(80,120) t: truckload mass, simplest bounded draw.
//
// - Grade: AR(1) drift around the deposit mean — real mines feed from
//   different faces over days, so grade wanders slowly (corr. time ~5 d)
//   instead of jumping per batch. Bounds are a physical guarantee (±6σ,
//   essentially never bind).
//
// - Basket: hardcoded deposit constant — the real bastnäsite pattern
//   (Ce>La>Nd≫Pr, Dy trace), fixed by the mineral lattice, so no per-batch
//   draw. Concentration preserves the basket: every ton of Nd drags
//   ~4.2 t Ce + ~2.8 t La through the plant.
//
// - Stock feedback: the mine throttles against its own stockpile (the blob
//   it feeds). Pad near target → nominal pace; pad full → slow down;
//   pad dry → catch up. speed = clamp(TARGET / stock, MIN, MAX).
//
// - Dy is NOT in the ore (real bastnäsite carries <0.1 %). It arrives as
//   imported Dy oxide lots into its own blob (g_additives), outside the ore
//   chain until a consumer exists.
constexpr double TONS_IN_BASKET_MIN = 80;
constexpr double TONS_IN_BASKET_MAX = 120;
constexpr double ARRIVAL_MEAN = 10.0 * HOUR; // time to dig one batch

// Feed grade AR(1): g_{k+1} = MEAN + PHI·(g_k − MEAN) + ε, ε ~ N(0, INNOV).
// PHI = 0.92 per ~10 h batch ⇒ correlation time ≈ 5 days; stationary sd 0.005.
constexpr double GRADE_MEAN          = 0.08;
constexpr double GRADE_STATIONARY_SD = 0.005;
constexpr double GRADE_PHI           = 0.92;
constexpr double GRADE_MIN = 0.05, GRADE_MAX = 0.11;
const    double GRADE_INNOV_SD = GRADE_STATIONARY_SD * std::sqrt(1.0 - GRADE_PHI*GRADE_PHI);

// Basket: fixed deposit constant — real Mountain Pass bastnäsite pattern,
// renormalized over the five tracked elements: La 33 %, Ce 50 %, Pr 4 %,
// Nd 12 %, Dy 0.1 %. Sums to 1; set by the mineral's crystal lattice.
constexpr double BASKET[] = {0.333, 0.505, 0.040, 0.121, 0.001};
// elements: La, Ce, Pr, Nd, Dy
constexpr int    N_ELEMS = sizeof(BASKET) / sizeof(BASKET[0]);

// Stock feedback on mining pace (see miner bullet above).
constexpr double STOCK_TARGET   = 150.0; // t of ore the mine aims to keep piled
constexpr double MINE_SPEED_MIN = 0.5;   // pace multiplier when the pad is full
constexpr double MINE_SPEED_MAX = 2.0;   // pace multiplier when the pad runs dry


// ######################## Truck transfer #############################
// Truck transfer: discrete haulage mine → crusher. Loads whatever is on
// the pad, up to TRUCK_CAPACITY — a low pad means a partial load, the
// truck does not wait for a full one. Constant drive time, dumps into the
// crusher's feed stock on arrival.
constexpr double TRUCK_CAPACITY   = 100.0;    // t per load
constexpr i64    TRUCK_DRIVE_TIME = 1 * HOUR; // one way, loaded or empty


// ######################### Conveyor transfer #########################
// Conveyor transfer: granular in-plant flow crusher → flotation. The belt is
// a circular buffer of cells with distinct ends: every tick the discharge
// end dumps its cell into the downstream stock while the feed end
// simultaneously fills the cell behind it from upstream, then the belt
// advances one cell. A load rides BELT_CELLS - 1 ticks. No priming: the belt
// outputs whatever reaches the read head (first discharge one transit after
// the first fill) and keeps advancing while empty (no stop-start pulsing).
// A cell never takes more than BELT_CELL_CAP: if the read cell can't
// discharge (downstream full), the belt tops the cell up to cap and holds.
constexpr i64    BELT_TICK  = 5 * MIN;                         // one iteration
constexpr double BELT_RATE  = 100.0;                          // t/h
constexpr int    MAX_BELT_CELLS = 6;                              // τ = 30 min

// ########################### Crusher #################################
// Crusher: rate server — consumes its feed stock at capacity, product lands
// in its out-stock for the belt to meter out. Rates calibrated from the old
// U(1, 1.5) h per ~100 t batch cycle.
constexpr double CRUSHER_MIN_RATE = 100.0 / 1.5; // t/h
constexpr double CRUSHER_MAX_RATE = 100.0 / 1.0; // t/h


// ########################### Flotation ###############################
// Flotation: rate server + mass map. Feed capacity calibrated from the old
// Tri(5, 7, 11) h per ~100 t campaign — deliberately the tight server.
// Recovery r is drawn per campaign (chemistry shifts between runs, not
// between 5-min ticks). Concentrate lands at the grade setpoint below.
constexpr double FLOTATION_MIN_CAPACITY = 100.0 / 11.0; // t/h
constexpr double FLOTATION_MID_CAPACITY = 100.0 / 7.0;  // t/h
constexpr double FLOTATION_MAX_CAPACITY = 100.0 / 5.0;  // t/h

// Concentrate grade setpoint — real concentrates run 40–60 % REO [H].
constexpr double CONC_GRADE = 0.55;

// REO recovery into concentrate: Tri(0.72, 0.80, 0.88) — plant-typical
// 70–85 % [M]; element-uniform (recovery is mineral-driven, not element-driven).
// recovered REO  elem·r     → out-stock (concentrate, grade setpoint)
// lost REO       elem·(1−r) → tailings dam
// conc mass = recovered/CONC_GRADE; the mass above pure REO is
// gangue reporting to the concentrate, the rest to the dam.
constexpr double FLOTATION_MIN_RECOVERY = 0.72;
constexpr double FLOTATION_MID_RECOVERY = 0.80;
constexpr double FLOTATION_MAX_RECOVERY = 0.88;


// ######################## Imported additives ########################
// Imported additives (Dy oxide for the magnet line): memoryless shipping
// gaps. Pools into its own blob — nothing in the ore chain consumes it yet,
// so the source node is built but not scheduled.
constexpr double ADDITIVE_LOT_TONS     = 10.0;        // t per delivery
constexpr double ADDITIVE_ARRIVAL_MEAN = 10.0 * DAY;  // ≈ 1 t/day
constexpr int    ADDITIVE_ELEM         = N_ELEMS - 1; // Dy


// ######################### Chemical supply ##########################
// Bulk H2SO4 for the (future) acid digestion, built FROM SCRATCH: the tank
// starts empty and the string starts at 0 cars — the contract bootstraps
// from the first scrum. Three nodes, one next_tick each — no mini-scheduler:
//
// - N_CHEM_SRC:           the supplier. Acid tonnage is a T_Mass blob on the
//                         node (mass.waste — no REO elements, tons() applies),
//                         tank size = mass_capacity. Runs a FIXED timetable —
//                         one delivery slot every CHEM_DELIVERY_PERIOD — and
//                         each slot unloads chem_cars x 85 t: a string of rail
//                         cars. The timetable is the railway's; the string
//                         length is the contract's (what the scrum flexes).
// - N_CHEM_MONTHLY_SCRUM: the S&OP loop. Reads the supplier's trailing burn
//                         and tank level, sets chem_cars = trailing burn per
//                         slot plus a deficit correction, rounded to WHOLE
//                         cars — the step is one 85 t car per weekly slot
//                         (~12 t/day) and the tank farm absorbs the rounding.
// - N_CHEM_DISRUPTION:    the market/logistics hazard. Onsets are a renewal
//                         process; each suspends the supplier's stream for a
//                         lognormal duration. The supplier slips its slot to
//                         recovery — lost volume is not made up.
//
// One delivery slot per week, ~3 cars per string at the design burn of
// ~33 t/day (85 t cars [W]). Disruptions (the 2022–23 acid squeeze) are
// what the tank farm and the scrum exist to absorb.
constexpr double CHEM_LOT_TONS         = 85.0;      // t per rail car
constexpr double CHEM_TANK_CAP         = 400.0;     // t, tank farm (mass_capacity)
constexpr double CHEM_TARGET           = 200.0;     // t, planning target (~6 d cover)
constexpr double CHEM_CATCHUP_DAYS     = 10.0;      // refill slope: must beat the ~12 t/day
                                                   // car step, or a deficit could never
                                                   // add a car (200/10 = 20 > 12)
constexpr i64    CHEM_DELIVERY_PERIOD  = 7 * DAY;   // fixed timetable: one slot per week
constexpr i64    CHEM_MAX_CARS         = 6;         // string length cap (~2.2x design burn)
constexpr i64    CHEM_SCRUM_PERIOD     = 30 * DAY;   // S&OP cadence
constexpr i64    CHEM_EVENT_MEAN       = 120 * DAY;  // mean gap between disruptions
constexpr i64    CHEM_DISRUPT_MEDIAN   = 6 * DAY;    // median disruption length
constexpr double CHEM_DISRUPT_SIGMA    = 0.6;       // lognormal sigma (right-skew)


// ############## Digest. Combination chemicals and flotation. ##############
constexpr double DIGEST_MIN_CAMPAIGN = 8; // [tons]. Min to start digest batch.
constexpr double DIGEST_MAX_CAMPAIGN = 40; // [tons]

constexpr double DIGEST_MAX_PLS = 30; // [tons]. Pregnant leach solution.

constexpr double DIGEST_RATE_MIN = 1.0;
constexpr double DIGEST_RATE_MID = 1.6;
constexpr double DIGEST_RATE_MAX = 2.4;

constexpr double DIGEST_A_MIN = 0.9;
constexpr double DIGEST_A_MID = 1.2;
constexpr double DIGEST_A_MAX = 1.5;

constexpr double DIGEST_R_MIN = 0.9;
constexpr double DIGEST_R_MID = 0.945;
constexpr double DIGEST_R_MAX = 0.98;


// ############## Solvent extraction cascade (Zone 3). ##############
// Counter-current mixer-settler train — the first element selectivity in the
// chain. Full rationale: zone3-solvent-extraction.md (model §3, params §3.7,
// calibration targets §3.8, ledger §7). Framing: each simulated stage node is
// calibrated as a BANK of ~5 physical mixer-settlers (32 nodes ≈ 160 contacts —
// the assignment's "hundreds of stages"). The train is two sections — scrub
// 1..F-1 (product purity is set here) and extraction F..N (recovery is set
// here), with the PLS feed entering mid-cascade at stage F. Liquor flows
// i -> i+1 (out to the raffinate at N); organic slugs flow the other way,
// from the strip back to stage 1. The solvent is a CLOSED circulating
// inventory: slugs move whole and only into empty buffers, so their waste
// tonnage (the solvent weight W_ORG) is conserved around the loop exactly.
constexpr double SX_D[N_ELEMS] = {1.0, 3.2, 8.6, 9.9, 100.0}; // La Ce Pr Nd Dy — β: Ce/La 3.2, Pr/Ce 2.7, Nd/Pr 1.15, Dy≫Nd [W shape]
// D-scale — the calibration knob for the effective phase ratio (the ledger's
// "one constant D vector" stands in for pH/saponification/acidity; its absolute
// scale sets the extraction factors D·W_org/W_a around 1, which is what makes
// the scrub wash Ce while keeping Nd on the solvent). Spec §3.8 sanctions tuning
// E and D-scale; measured against the 99.5 % target at N = 32.
constexpr double SX_D_SCALE  = 0.2;
// Murphree approach per node — calibrated to 1.0 (ideal equilibrium stages):
// with the spec's literal 0.5 the 12 scrub nodes deliver only ~2.6× odds and the
// 99.5 % target is unreachable at any phase ratio (see the task file analysis).
constexpr double SX_E          = 1.0;
constexpr double SX_W_ORG      = 3.0;   // t solvent per slug
constexpr double SX_A_MAX      = 3.0;   // t aqueous taken per contact (whole buffer up to)
constexpr double SX_SCRUB_SLUG = 3.0;   // t clean scrub carrier injected at stage 1 per cycle
constexpr i64    SX_SCRUB_PERIOD = 6 * HOUR; // pump cadence: ~one slug per period ≈ feed volume (scrub liquor flow)
constexpr double SX_RATE_MIN   = 0.7;   // t REO/h per stage cycle, Tri — the tight
constexpr double SX_RATE_MID   = 0.9;   //   server after flotation (~70% util at feed)
constexpr double SX_RATE_MAX   = 1.2;
constexpr double SX_MIN_CONTACT_H = 1.0; // h floor: mix+settle per bank (binds carrier-only cycles)
constexpr double SX_A_MIN        = 0.25; // t: minimum real liquor charge for a contact
constexpr double SX_AQ_CAP     = 3.0 * SX_A_MAX;  // t, liquor-tank buffer: decouples the
                                   // stages (the old design's out-bank slack, now in the tank)
constexpr double SX_OUT_CAP    = 9.0;   // t, decanted liquor banked while a neighbor blocks
                                        //      (the decant gate — advisory capacity, never clamps)
constexpr double SX_STRIP_H_MIN = 1.5;  // strip batch, Tri — one more contact, h per slug
constexpr double SX_STRIP_H_MID = 2.0;
constexpr double SX_STRIP_H_MAX = 3.0;
constexpr i64    SX_FERRY_LOADED_TAU  = (i64)(1.0 * HOUR);  // loaded org: stage 1 -> strip
constexpr i64    SX_FERRY_BARREN_TAU  = (i64)(1.5 * HOUR); // barren slug: strip -> stage N
constexpr i64    SX_FERRY_RECYCLE_TAU = (i64)(2.0 * HOUR); // off-spec liquor: strip -> stage F
constexpr double SX_RECYCLE_MIN_LOAD = 0.25; // t: the recycle ferry departs at this load
constexpr double SX_RECYCLE_FERRY_CAP = 2.0; // t liquor aboard the recycle ferry
constexpr double SX_TTR_SIGMA = 0.5;    // lognormal sigma of stage repair time
constexpr double SX_EPS = 1e-6;        // t: blob occupancy epsilon (FP-dust guard)

// One cap per physical stock, now that every T_Mass/T_Chem_Mass owns its
// own max_tons. The whole plant's stock register (t; sinks unbounded):
//
//   stock                        cap    anchor
//   ---------------------------  -----  ------------------------------------------
//   ROM pad (miner mass)          500   ~2 days of mining; throttle target is 150,
//                                      hard stop = supplier's full-farm wait
//   truck box (truck mass)         100   one truckload (= TRUCK_CAPACITY)
//   crusher feed bin (mass)       150   one truckload + margin while crushing
//   crusher chamber (wip)         150   the chamber takes the whole feed bin
//   crusher surge (out)           200   one crushed batch ahead of the belt
//   flot feed tank (mass)         150   campaign scale (the circuit takes all)
//   flot circuit (wip)            150   one whole campaign in the roughers
//   Q_CONC (flot out)             150   ~5 days of concentrate between the
//                                      concentrator pace and the chemical plant
//   digest feed storage (mass)     80   2x max kiln charge — surge between
//                                      the dribbling belt and the batch kiln
//   digest kiln + leach (wip)     40   one max campaign (= DIGEST_MAX_CAMPAIGN)
//   Q_PLS (digest out)             30   ~2 days of Zone-3 feed (DIGEST_MAX_PLS)
//   digest acid day tank           60   ~2 days of burn, refilled by the pipe
//                                      (bigger and the pipe hoovers the farm
//                                      and the scrum's deficit term goes blind)
//   chem tank farm                 400   CHEM_TANK_CAP — weeks of cover
//   belt/pipe cells (each)           5   one belt tick of transfer granularity
//   tailings dam, residue pond      ∞   sinks; real dams outlive the horizon
//
// Enforced where: moves into a stock clamp to its max_tons (enact +
// inner_node_mass_move + mass_move_amount); crusher/flot/digest gate their
// wip->out release on the out cap; the supplier waits out a full farm; the
// miner skips a batch onto a full pad; the truck treats a box within 1e-6 t
// of its cap (or of empty) as done (FP creep from partial moves can wedge a
// state whose only exit is a successful move — see the N_TRUCK case).
constexpr double ROM_PAD_CAP      = 500.0; // t, ROM pad ≈ 2 days of mining (throttle target 150)
constexpr double CRUSHER_FEED_CAP = 150.0; // t, fine-ore bin: one truckload + margin
constexpr double CRUSHER_WIP_CAP  = 150.0; // t, the chamber takes the whole feed bin in one batch
constexpr double CRUSHER_OUT_CAP  = 200.0; // t, crushed-ore surge ahead of the belt
constexpr double FLOT_FEED_CAP   = 150.0; // t, conditioner feed: one campaign scale
constexpr double FLOT_WIP_CAP    = 150.0; // t, the circuit holds a whole campaign
constexpr double Q_CONC_CAP      = 150.0; // t, concentrate store ≈ 5 days between the
                                          //     concentrator pace and the chemical plant
constexpr double DIGEST_DAY_TANK  = 60.0;  // t acid at the kiln ≈ 2 days of burn


// Ground simulation params.
constexpr i64 SEED  = 'm' + 'e' + 'o' + 'w';


void assert(bool cond, const char* why) {
    if(!cond) {
        std::cout << "[Assert]: " << why;
        exit(1);
    }
}

void debug_assert(bool cond, const char* why) {
    if(!cond) {
        std::cout << "[Assert]: " << why;
        exit(1);
    }
}


// Standard normal CDF: Phi(x) = 0.5 * (1 + erf(x / sqrt(2))).
static double normal_cdf(double x) {
    return 0.5 * (1.0 + std::erf(x * 0.70710678118654752));
}

// Inverse error function (Abramowitz & Stegun 7.1.26-based approximation).
static double erfinv(double y) {
    constexpr double A  = 0.147;
    constexpr double PI = 3.14159265358979323846;
    double ln = std::log(1.0 - y * y);
    double t  = 2.0 / (PI * A) + ln / 2.0;
    return std::copysign(std::sqrt(-t + std::sqrt(t * t - ln / A)), y);
}

class C_World {
    public:
        i64 END = 5 * 365 * DAY; // assignment experiment: several years (flag --end)

        i64 time = -1;

        // Chemical disruption
        i64 chem_disrupted_until = -1;
        double chem_burned = 0;

        // Single global RNG
        std::mt19937_64 rng;

        double uniform(double lo, double hi) {
            return std::uniform_real_distribution<double>(lo, hi)(rng);
        }

        double exponential(double mean) {
            return std::exponential_distribution<double>(1.0 / mean)(rng);
        }

        double normal_distribution(double mean, double deviation) {
            return std::normal_distribution<double>(mean, deviation)(rng);
        }

        double normal_clamped(double mean, double deviation, std::pair<double, double>clamp) {
            // Exact truncated normal: draw u uniformly between the boundary CDF
            // values, then map back through the inverse normal CDF.
            double lo = normal_cdf((clamp.first  - mean) / deviation);
            double hi = normal_cdf((clamp.second - mean) / deviation);
            double u  = uniform(lo, hi);
            return mean + deviation * std::sqrt(2.0) * erfinv(2.0 * u - 1.0);
        }

        double triangular(double lo, double mode, double hi) {
            double u = uniform(0, 1);
            if (u < (mode - lo) / (hi - lo)) return lo + std::sqrt(u * (hi - lo) * (mode - lo));
            return hi - std::sqrt((1 - u) * (hi - lo) * (hi - mode));
        }

        double gamma(double n) {
            return std::gamma_distribution<double>(n)(rng);
        }

        C_World() {
            rng.seed(SEED);
        }
};



// One aggregate material mass — "the blob". elem[e] is the contained REO
// tonnage of element e; waste is the rest. Ore tons = Σ elem + waste; head
// grade is derivable: Σ elem / ore tons. No batch identity: a blob is a
// blend of everything that entered it, like a real stockpile.
class T_Mass {
    public:
        double elem[N_ELEMS] = {};
        double waste = 0;

        double max_tons = HUGE_VAL;

        double tons() {
            double t = this->waste;
            for (int el = 0; el < N_ELEMS; el++) t += this->elem[el];

            return t;
        }
};

class T_Chem_Mass {
    public:
        double chem = 0; // H_2SO_4

        double max_tons = HUGE_VAL;

        double tons() {
            return chem;
        }
};

enum E_Node_Type : u64 {
    N_MINER,
    N_CHEM_SRC, // Imported chemicals (acid for digestion) — the supplier.
    N_CHEM_DISRUPTION,      // market/logistics event suspending N_CHEM_SRC's stream
    N_CHEM_MONTHLY_SCRUM,   // S&OP: sets N_CHEM_SRC's contracted rate, wakes it
    N_ADDITIVE_SRC, // imported additives (e.g. Dy oxide) — pools into g_additives
    N_TRUCK,
    N_CRUSHER,
    N_CONVEYOR,
    N_PIPE,
    N_FLOTATION,
    N_DIGEST,
    N_TAILINGS,     // passive sink: the dam (never scheduled)

    N_SX_STAGE,     // one mixer-settler bank of the solvent-extraction train
    N_SX_STRIP,     // batch server: empties loaded organic into product liquor
    N_SX_FERRY,     // timer+move pipe with τ > 0 (loaded/barren organic, off-spec recycle)
    N_SX_PUMP,      // scrub-acid source: the train's only liquor input, on a fixed cadence

    N_COUNT,
};

enum E_Processor_State : u64 {
    S_NULL = 0, // For nodes which don't use state.
    S_IDLE,
    S_FINISH,
    S_DOWN,     // SX stage failed/killed: blobs held, nothing passes (state, not rewiring)
};

enum E_Conveyor_State : u64 {
    C_MOVING,
    C_LOADING,
};

// TODO(Sigull): Maybe I am just too sleep deprived but these wrods are too hard. 
enum E_Truck_State : u64 {
    TRUCK_LOAD,
    TRUCK_HAUL,
    TRUCK_TRAVEL_TO_MINE,
    TRUCK_TRAVEL_TO_EXTRACTION,  
};

// Ferries are timer+move pipes with τ > 0 (spec §3.1): loaded organic (SX 1 ->
// strip), barren organic (strip -> SX N), off-spec recycle (strip -> stage F).
enum E_Ferry_State : u64 {
    FERRY_AT_SRC,   // at the source, waiting for cargo
    FERRY_TO_DST,   // loaded, in transit (arrival at next_tick)
    FERRY_AT_DST,   // at the sink, dumping (retries while the sink is full)
    FERRY_TO_SRC,   // empty, returning
};

enum E_Ferry_Kind : u64 {
    FERRY_LOADED,   // pulls stage 1's org_out, dumps into the strip's loaded buffer
    FERRY_BARREN,  // pulls the strip's barren out, dumps into stage N's org_in
    FERRY_RECYCLE, // off-spec liquor pushed by the strip, dumps into stage F's aq_in
};

// TODO(Sigull): Need better node docs, like I did in IFJ project for AST.

// TODO(Sigull): Thinking about having an ordered queue for ticks. Not just next tick.
// That was my original idea, but AI did it differently and I kept it.
typedef struct T_Node {
    T_ID id = -1;
    E_Node_Type type;

    T_ID input = -1;
    T_ID output = -1;
    T_ID waste_output = -1; // Used for example in in N_FLOTATION to connect dam.
    
    // FOR SX
    T_ID input_sponge = -1;
    // Zone-3 mixer links — wired once at startup; the tick never does id
    // arithmetic to find its neighbors.
    T_ID input_liquor  = -1;   // our liquor tank L(i)
    T_ID output_liquor = -1;   // settled liquor destination: L(i+1), or the raffinate store
    T_ID output_sponge = -1;   // settled sponge destination: O(i-1); stage 1 -> own tank
    
    i64 next_tick = -1; // next scheduled event; -1 = idle

    // Owned stock: feed-side holdup, material in processing, product side.
    T_Mass mass;
    T_Mass wip;
    T_Mass out;
    T_Mass org;      // the strip's barren-slug bank (mixers hold their sponge in `mass`)

    T_Chem_Mass chem_mass; // When gets used, it is just burned.

    // N_TRUCK
    E_Truck_State truck_state = TRUCK_LOAD;

    // N_CONVEYOR
    E_Conveyor_State conv_state = C_LOADING;
    T_Mass belt[MAX_BELT_CELLS];
    i64 belt_size = MAX_BELT_CELLS;
    i64 belt_head = 1;
    
    // N_PIPE
    T_Chem_Mass belt_chem[MAX_BELT_CELLS];

    // N_TRANSFER
    i64 transfer_length = 0;
    
    // N_FLOTATION && N_CRUSHER
    E_Processor_State proc_state = S_NULL;

    // N_CHEM_SRC — the acid tonnage itself is the node's T_Mass blob
    i64 chem_cars = 0; // cars per delivery string (set by the scrum)
    T_ID owned_chem_scrum = -1; // N_CHEM_MONTHLY_SCRUM 

    // N_CHEM_MONTHLY_SCRUM
    double chem_burned_at_scrum = 0; // chem_burned snapshot at the last scrum
    i64    chem_last_scrum      = 0; // when the last scrum happened

    // N_DIGEST
    T_ID chem_input = -1; // digest has chem and ore input.

    // N_SX_FERRY
    E_Ferry_State ferry_state = FERRY_AT_SRC;
    E_Ferry_Kind  ferry_kind  = FERRY_LOADED;

    // Passive stores (the zone-3 liquor/sponge tanks): the mixer that consumes
    // what arrives here. Deliveries wake it (see enact_transaction).
    T_ID consumer = -1;

    // N_SX_STAGE / N_SX_STRIP
    b32 sx_reequil     = false;  // stage: first cycle after repair runs at E/2
    b32 sx_transit     = false;  // stage: liquor transiting without solvent — no exchange
    b32 sx_settled     = false;  // stage: contact done, settled material waiting to drain
    b32 recycle_batch  = false;  // strip: current batch failed the purity gate
    E_Processor_State sx_prev_state = S_NULL; // state to resume after a kill DOWN

} T_Node;



enum E_Transaction_Type : u64 {
    T_MOVE = 1 << 0,
    T_HEAD_INCREMENT = 1 << 1, // Increment head on conveyor
    T_STATE = 1 << 2,
    T_TICK = 1 << 3, // Probably something with event planning.
    T_MOVE_CHEM = 1 << 4,
};

// ALL PASSED IN ONE TRANSACTION HAVE SUCCEED TO HAPPEN. ATOMIC.
typedef struct T_Transaction {
    u64 type; // FLAGS
    b32 not_done = true; // Don't do transaction twice.

    // T_MOVE
    T_Mass* mass_src;
    T_Mass* mass_dst;
    T_Node* src;
    T_Node* dst;
    double amt;

    // T_MOVE_CHEM
    T_Chem_Mass* chem_mass_src;
    T_Chem_Mass* chem_mass_dst;
    T_Node* chem_src;
    T_Node* chem_dst;
    double chem_amt;

    // T_HEAD_INCREMENT
    T_Node* conveyor;
    
    // T_STATE
    E_Conveyor_State* conv_state;
    E_Conveyor_State new_conv_state;

    E_Truck_State* truck_state;
    E_Truck_State new_truck_state;

    E_Ferry_State* ferry_state;
    E_Ferry_State new_ferry_state;

    // T_TICK
    i64* tick_var;
    i64 timestamp;

} T_Transaction;


C_World g_w;

constexpr int MAX_NODE_COUNT = 1000;
T_Node g_nodes[MAX_NODE_COUNT];
int g_node_count = 0;

// Memory helpers
T_ID g_transfer_nodes[MAX_NODE_COUNT];
int g_transfer_node_count = 0;

constexpr int MAX_TRANSACTIONS = 1000;
T_Transaction g_transactions[MAX_TRANSACTIONS];
i64 g_transaction_count = 0;

// Imported additive stock — its own blob, outside the ore chain (see params).
T_Mass g_additives;

// #### Zone-3 layout + runtime experiment knobs (spec §5): compile-time
// structure, runtime values. Stage ids are contiguous in train order —
// neighbors are id±1, node id order = sweep order = draw order (§3.6).
T_ID g_sx_first = -1;             // L(0): stage 1's liquor tank (stages stride by 3)
T_ID g_sx_strip = -1;
T_ID g_sx_ferry_loaded  = -1;     // stage 1 org_out -> strip
T_ID g_sx_ferry_barren  = -1;     // strip barren out -> stage N org_in
T_ID g_sx_ferry_recycle = -1;     // strip off-spec liquor -> stage F aq_in
T_ID g_sx_raffinate = -1;         // the unwanted store (La/Ce oxides, E4)
T_ID g_sx_product   = -1;         // the didymium store (Pr+Nd+Dy)
T_ID g_digest_id    = -1;         // for the experiment CSV's daily PLS snapshot

i64    g_sx_n             = 32;    // stage nodes N (~160 physical contacts)
i64    g_sx_feed          = 13;   // feed stage F, 1-based: scrub 1..F-1, extract F..N
double g_sx_purity_target = 0.995; // (Pr+Nd+Dy)/Σ REO, the didymium spec
i64    g_sx_kill_stage    = -1;   // 1-based stage number, -1 = off (E2)
double g_sx_kill_at_d     = 0.0;  // days
double g_sx_repair_at_d   = -1.0; // days, -1 = never
double g_sx_tbf_d         = 45.0; // mean time between stage failures, days
double g_sx_ttr_h         = 24.0; // median stage repair, hours
b32    g_sx_recycle_on    = true; // route off-spec product back into stage F

i64 g_sx_kill_at_ms   = 0;
i64 g_sx_repair_at_ms = -1;
b32 g_sx_kill_fired    = false;

i64 g_seed     = SEED;           // runtime --seed (re-seeded in main, no draws before)
i64 g_end_days = 5 * 365;

double g_reo_mined   = 0;   // global books: everything the mine ever dug + imports
double g_sx_recycled = 0;  // cumulative off-spec tons sent back to stage F

// Optional experiment log (spec §5): per-strip-batch records + daily snapshots
// ("B" = batch, "D" = day) — the raw series behind E1/E3/E5.
FILE* g_csv      = NULL;
i64   g_csv_day = -1;

T_Transaction* make_transaction(u64 type) {
    assert(g_transaction_count < MAX_TRANSACTIONS, "Increase transaction capacity.");
    // Check enact_transaction comment for reason for these asserts.
    // They can be implemented, just not worth it for now.
    assert(!(type & T_HEAD_INCREMENT) || !(type & T_MOVE), 
            "Can't have move and head increment in single transaction.");
    assert(!(type & T_HEAD_INCREMENT) || !(type & T_MOVE_CHEM), 
            "Can't have move and head increment in single transaction.");
    assert(!(type & T_MOVE_CHEM) || !(type & T_MOVE), 
            "Can't move chem and materials in the same transaction.");

    T_Transaction* t = &g_transactions[g_transaction_count++];
    *t = T_Transaction();
    
    t->type = type;
    t->not_done = true;

    return t;
}

T_Transaction* get_transaction(T_ID id) {
    assert(id < g_transaction_count, "Transaction id out of bounds.");
    
    T_Transaction* t = &g_transactions[id];

    assert(!(t->type & T_HEAD_INCREMENT) || !(t->type & T_MOVE), 
            "Can't have move and head increment in single transaction.");
    
    if (!t->not_done) {
        return NULL;
    }

    return t;
}

void trans_add_move(T_Transaction* t, T_Mass* mass_src, T_Node* src, T_Mass* mass_dst, T_Node* dst, double amt) {
    debug_assert(t->type & T_MOVE, "Move 1");
    assert(((size_t)mass_src - (size_t)src) < sizeof(T_Node), "add_move: src mass not in src");
    assert(((size_t)mass_dst - (size_t)dst) < sizeof(T_Node), "add_move: dst mass not in dst");

    t->mass_src = mass_src;
    t->mass_dst = mass_dst;
    t->src = src;
    t->dst = dst;

    t->amt = amt;
}

void trans_add_move_chem(T_Transaction* t, T_Chem_Mass* chem_src, T_Node* src, T_Chem_Mass* chem_dst, T_Node* dst, double amt) {
    debug_assert(t->type & T_MOVE_CHEM, "Chem 1");
    assert(((size_t)chem_src - (size_t)src) < sizeof(T_Node), "add_move: src mass not in src");
    assert(((size_t)chem_dst - (size_t)dst) < sizeof(T_Node), "add_move: dst mass not in dst");

    t->chem_mass_src = chem_src;
    t->chem_mass_dst = chem_dst;
    t->chem_src = src;
    t->chem_dst = dst;

    t->chem_amt = amt;
}

void trans_add_head(T_Transaction* t, T_Node* conveyor) {
    debug_assert(t->type & T_HEAD_INCREMENT, "Var 1");

    assert(conveyor->type == N_CONVEYOR || 
           conveyor->type == N_PIPE, "trans_add_head passed param is not conveyor.");

    t->conveyor = conveyor;
}

void trans_add_truck_state(T_Transaction* t, E_Truck_State* state_var, E_Truck_State new_state) {
    debug_assert(t->type & T_STATE, "State 1");

    t->truck_state = state_var;
    t->new_truck_state = new_state;
}

void trans_add_conveyor_state(T_Transaction* t, E_Conveyor_State* state_var, E_Conveyor_State new_state) {
    debug_assert(t->type & T_STATE, "State 1");

    t->conv_state = state_var;
    t->new_conv_state = new_state;
}

void trans_add_ferry_state(T_Transaction* t, E_Ferry_State* state_var, E_Ferry_State new_state) {
    debug_assert(t->type & T_STATE, "State 1");

    t->ferry_state = state_var;
    t->new_ferry_state = new_state;
}


void trans_add_tick(T_Transaction* t, i64* tick_var, i64 timestamp) {
    debug_assert(timestamp > g_w.time, "Tick 1");

    t->tick_var = tick_var;
    t->timestamp = timestamp;
}

static void clear_transactions() {
    g_transaction_count = 0;
}

// Flow hook for the trace (defined in sim_trace.h, included after transfer()):
// records exact tons moved per node, so the viewer gets true edge throughput.
static void trace_note_move(T_Node* dst_node, T_Node* src_node, double amt);

// !! have to be careful !!
// IF ANY PART OF A TRANSACTION FAILS, THE WHOLE THING FAILS
//
// Move and Head_Increment can't be together, because Atomicity stuff.
// Both can fail.
//
// return true only at the end
// Transfer nodes schedule themselves through their moving state (truck /
// conveyor / pipe ticks, ferry T_TICKs) — the wake hack must not touch them.
static b32 is_transfer_node(E_Node_Type t) {
    return t == N_TRUCK || t == N_CONVEYOR || t == N_PIPE || t == N_SX_FERRY;
}

static T_Node* get_node(T_ID id); // defined below; the wake hack wakes consumers

static b32 enact_transaction(T_ID id) {
    T_Transaction* t = get_transaction(id);
    if (t == NULL) return false; // Already successfully processed before.

    // MOVE BLOB OF MATERIALS BETWEEN NODES.
    if(t->type & T_MOVE) {
        T_Mass* dst = t->mass_dst;
        T_Mass* src = t->mass_src;
        T_Node* dst_node = t->dst;
        double want_amt = t->amt;

        double from_total = src->tons();
        double to_total = dst->tons();
        double to_space_left = dst->max_tons - to_total;

        // Don't do transaction at all
        if (to_space_left <= 0.0) return false;
        if (from_total <= 0.0) return false;

        if (want_amt > to_space_left) want_amt = to_space_left;
        if (want_amt > from_total)    want_amt = from_total;

        // Blend by the source's composition: the tons landing in dst are a
        // proportional slice of src, so per-element tonnage is conserved.
        // (dst's own composition only describes what's already there — a
        // fresh-empty dst is fine, no to_frac / to_total division.)
        double from_frac = want_amt / from_total;
        for (int el = 0; el < N_ELEMS; el++) {
            double moved = src->elem[el] * from_frac;
            dst->elem[el] += moved;
            src->elem[el] -= moved;
        }
        double moved_waste = src->waste * from_frac;
        dst->waste += moved_waste;
        src->waste -= moved_waste;

        trace_note_move(dst_node, t->src, want_amt);

    } else if(t->mass_dst || t->mass_src || t->dst || t->amt) {
        debug_assert(false, "Uninitialized enact Move");
    }

    if(t->type & T_MOVE_CHEM) {
        T_Chem_Mass* dst = t->chem_mass_dst;
        T_Chem_Mass* src = t->chem_mass_src;
        T_Node* dst_node = t->chem_dst;
        double want_amt = t->chem_amt;

        double from_total = src->tons();
        double to_total = dst->tons();
        double to_space_left = dst->max_tons - to_total;

        // Don't do transaction at all
        if (to_space_left <= 0.0) return false;
        if (from_total <= 0.0) return false;

        if (want_amt > to_space_left) want_amt = to_space_left;
        if (want_amt > from_total)    want_amt = from_total;

        double from_frac = want_amt / from_total;
        double moved = src->chem * from_frac;
        dst->chem += moved;
        src->chem -= moved;

        trace_note_move(dst_node, t->chem_src, want_amt);

    } else if(t->chem_mass_dst || t->chem_mass_src || t->chem_dst || t->chem_amt) {
        debug_assert(false, "Uninitialized enact Move (chem)");
    }

    // INCREMENT CONVEYOR HEAD. 
    if(t->type & T_HEAD_INCREMENT) {
        T_Node* c = t->conveyor;
        i64 head = c->belt_head % c->belt_size;
        double head_value = HUGE_VAL;
        if (c->type == N_CONVEYOR) {
            head_value = c->belt[head].tons();
        
        } else if (c->type == N_PIPE) {
            head_value = c->belt_chem[head].tons();
        
        } else {
            assert(false, "Head increment.");
        }


        if (head_value <= 0.0) {
            c->belt_head++;
        } else {
            return false;
        }

    } else if(t->conveyor) {
        debug_assert(false, "Uninitialized enact Head");
    }

    // CHANGE (TRUCK | CONV) = TRANSFERs STATE
    if(t->type & T_STATE) {
        assert(((bool)(t->truck_state)+(bool)t->conv_state+(bool)t->ferry_state) == 1, 
            "Only one change state per transaction.");
        
        if (t->truck_state != NULL) {
            *t->truck_state = t->new_truck_state;
        
        } else if (t->conv_state != NULL) {
            *t->conv_state = t->new_conv_state;

        } else if (t->ferry_state != NULL) {
            *t->ferry_state = t->new_ferry_state;

        } else {
            assert(false, "State change improperly init.");
        }

    } else if(t->truck_state || t->new_truck_state || t->ferry_state || t->new_ferry_state) {
        debug_assert(false, "Uninitialized enact State");
    }

    // SET TICK
    // NOTE(Sigull): Can rewrite previous tick. Not deterministic.
    if(t->type & T_TICK) {
        *t->tick_var = t->timestamp;

    } else if(t->tick_var || t->timestamp) {
        debug_assert(false, "Uninitialized enact Tick");
    }


    // WAKE THE ENDPOINTS OF A MOVE IF THEY ARE ASLEEP.
    // Fires only for the src/dst of the move itself, and only when the node has
    // no pending event (next_tick <= now) — a running timer is never touched.
    // Transfer nodes are excluded: their moving state schedules them (truck /
    // conveyor / pipe ticks, ferry T_TICKs). A delivery into a store also wakes
    // the store's consumer — mail in the inbox wakes the reader.
    if (t->type & T_MOVE || t->type & T_MOVE_CHEM) {
        T_Node* dst = t->type & T_MOVE ? t->dst : t->chem_dst;
        T_Node* src = t->type & T_MOVE ? t->src : t->chem_src;

        if (dst->next_tick <= g_w.time && !is_transfer_node(dst->type))
            dst->next_tick = g_w.time + 5 * MIN;
        if (src->next_tick <= g_w.time && !is_transfer_node(src->type))
            src->next_tick = g_w.time + 5 * MIN;

        if (dst->consumer >= 0) {
            T_Node* c = get_node(dst->consumer);
            if (c->next_tick <= g_w.time && !is_transfer_node(c->type))
                c->next_tick = g_w.time + 5 * MIN;
        }
    }

    t->not_done = false;
    return true;
}

// T_Node* find_node(E_Node_Type type) {
//     for (int i = 0; i < g_node_count; i++) {
//         if (g_nodes[i].type == type) return &g_nodes[i];
//     }

//     assert(false, "Node of this type not found.");
//     return NULL;
// }

// TODO(Sigull): This should have a better abstraction, but don't know what yet.
void link_nodes(T_Node* from, T_Node* to) {
    assert(from->output == -1, "From output already linked.");
    assert(to->input    == -1, "To input already linked.");

    from->output = to->id;
    to->input    = from->id;
}

void link_waste(T_Node* from, T_Node* to) {
    assert(from->waste_output == -1, "Waste from output already linked.");
    assert(to->input    == -1, "Waste to input already linked.");

    from->waste_output = to->id;
    to->input          = from->id;
}

void link_chems(T_Node* from, T_Node* to) {
    assert(from->output   == -1, "Chem from output already set.");
    assert(to->chem_input == -1, "Chem to input already linked.");

    from->output   = to->id;
    to->chem_input = from->id;

    if (to->type == N_PIPE) {
        to->input = from->id;
    }
}

T_Node* init_node(E_Node_Type type) {
    assert(g_node_count < MAX_NODE_COUNT, "Too many nodes. Increase MAX_NODE_COUNT.");

    T_Node* n = &g_nodes[g_node_count];

    n->id = g_node_count++;
    n->type = type;
    n->next_tick = -1;
    
    if (type == N_MINER) {
        n->mass.max_tons = ROM_PAD_CAP;
        n->next_tick = (i64)g_w.exponential(ARRIVAL_MEAN);
    }

    if (type == N_CHEM_DISRUPTION) {
        n->next_tick = (i64)g_w.exponential(CHEM_EVENT_MEAN);
    }

    // Transfer nodes
    if (type == N_CONVEYOR || type == N_TRUCK || type == N_PIPE || type == N_SX_FERRY) {
        g_transfer_nodes[g_transfer_node_count++] = n->id;
    }

    if (type == N_CONVEYOR || type == N_PIPE) {
        // TODO(Sigull): Pass this better.
        constexpr int MAX_CONV_CELL_MASS = 5;
        
        for (int i=0; i < n->belt_size; i++) {
            n->belt[i].max_tons = MAX_CONV_CELL_MASS;
            n->belt_chem[i].max_tons = MAX_CONV_CELL_MASS;
        }
    }

    // Nodes with state, which can be woken up by getting a transfer.
    if (type == N_CRUSHER || type == N_FLOTATION || type == N_DIGEST) {
        n->proc_state = S_IDLE;
    }

    if (type == N_TRUCK) {
        n->mass.max_tons = TRUCK_CAPACITY; // the box is one truckload, enforced
    }

    if (type == N_CRUSHER) {
        n->mass.max_tons = CRUSHER_FEED_CAP;
        n->wip.max_tons  = CRUSHER_WIP_CAP;
        n->out.max_tons  = CRUSHER_OUT_CAP;
    }

    if (type == N_FLOTATION) {
        n->mass.max_tons = FLOT_FEED_CAP;
        n->wip.max_tons  = FLOT_WIP_CAP;
        n->out.max_tons  = Q_CONC_CAP;
    }

    // The chem SUBSYSTEM constructor: creating the supplier builds its
    // whole chain — the delivery pipe, the S&OP scrum and the market
    // disruption clock — wired statically right here. The supplier's output
    // goes to the pipe; the scrum reads the supplier directly, so it must
    // NOT go through link_nodes (that would need the output again). The
    // pipe's far end dangles until a digest links itself onto it (see
    // N_DIGEST) — until then the pipe idles.
    if (type == N_CHEM_SRC) {
        n->chem_mass.max_tons = CHEM_TANK_CAP;
        n->next_tick = 1 * DAY;

        T_Node* scrum = init_node(N_CHEM_MONTHLY_SCRUM);
        scrum->input = n->id; // the scrum reads the supplier's tank + burn

        n->owned_chem_scrum = scrum->id;

        init_node(N_CHEM_DISRUPTION); // free-floating clock, writes the global
    }

    if (type == N_DIGEST) {
        // Feed storage in front of the kiln = 2x the max charge (surge
        // between the dribbling belt and the batch kiln); the kiln + leach
        // train holds one max campaign; the PLS tank is ~2 days of Zone-3
        // feed; the acid day tank ≈ 2 days of burn, refilled by the pipe.
        n->mass.max_tons      = DIGEST_MAX_CAMPAIGN * 2;
        n->wip.max_tons       = DIGEST_MAX_CAMPAIGN;
        n->out.max_tons       = DIGEST_MAX_PLS;
        n->chem_mass.max_tons = DIGEST_DAY_TANK;

        // n->next_tick = 1 * DAY;
    }

    if (type == N_CHEM_MONTHLY_SCRUM) {
        n->next_tick = 1 * DAY;
    }

    // Zone 3 — the solvent-extraction train (zone3-solvent-extraction.md §3.2,
    // v2 layout: each stage is THREE nodes — liquor tank, sponge tank, mixer).
    // The mixer is the only processor, and a pass-through: it pulls the liquor
    // charge (wip) and the sponge slug (mass) from its two tanks, mixes/settles,
    // then pushes the settled results straight to the next stores — liquor to
    // L(i+1), sponge to O(i-1). No internal banks: the tanks are the buffers.
    // The belt cells stay conveyor-only; `org` is the strip's barren bank.
    if (type == N_SX_STAGE) {
        n->proc_state    = S_IDLE;      // a starved mixer sleeps; deliveries wake it
        n->mass.max_tons = HUGE_VAL;    // the sponge: in contact, then settled
        n->wip.max_tons  = HUGE_VAL;    // the liquor: in contact, then settled
        n->next_tick = 1 * HOUR;
    }

    if (type == N_SX_STRIP) {
        n->proc_state   = S_IDLE;
        n->mass.max_tons = HUGE_VAL;
        n->wip.max_tons  = HUGE_VAL;
        n->out.max_tons  = HUGE_VAL; // product liquor, drained per batch
        n->org.max_tons  = HUGE_VAL; // barren-slug bank (≤2, pipelined batches)
    }

    if (type == N_SX_FERRY) {
        n->ferry_state = FERRY_AT_SRC;
        n->mass.max_tons = HUGE_VAL; // carries one whole slug (recycle ferry: liquor, cap set at wiring)
    }

    if (type == N_SX_PUMP) {
        n->mass.max_tons = SX_SCRUB_SLUG; // holds at most one carrier slug
        n->next_tick = 1 * HOUR;
    }

    return n;
}

static void inner_node_mass_move(T_Node* n, T_Mass* src, T_Mass* dst, double max_amt) {
    assert(((size_t)src - (size_t)n) < sizeof(T_Node), "Supposedly inner src mass not inside of node.");
    assert(((size_t)dst - (size_t)n) < sizeof(T_Node), "Supposedly inner dst mass not inside of node.");
    
    double total     = src->tons();
    double dst_space = dst->max_tons - dst->tons(); 
    if (max_amt > total)     max_amt = total;
    if (dst_space < max_amt) max_amt = dst_space;
    if (max_amt <= 0.0)      return;

    double frac = max_amt / total;
    for (int el = 0; el < N_ELEMS; el++) {
        double moved = src->elem[el] * frac;
        dst->elem[el] += moved;
        src->elem[el] -= moved;
    }
    double moved_waste = src->waste * frac;
    dst->waste += moved_waste;
    src->waste -= moved_waste;
}

// Contained REO — the PLS currency (everything the digest dissolves; the
// gangue reporting to the residue is not part of it).
static double reo_tons(const T_Mass* m) {
    double t = 0;
    for (int el = 0; el < N_ELEMS; el++) t += m->elem[el];
    return t;
}

// One solvent-extraction contact (spec §3.3 — the only place selectivity
// happens): the aqueous blob `a` (REO + carrier waste) meets the organic slug
// `o` (REO + W_ORG solvent waste). Per element e:
//     phi[e]  = D[e]·W_org / (W_a + D[e]·W_org)   equilibrium organic share
//     o_star  = (a[e] + o[e]) · phi[e]
//     o_out   = o[e] + E·(o_star − o[e])          Murphree approach, factor E
//     a_out   = a[e] + o[e] − o_out              conservation exact
// The same equation does extraction (feed liquor loading fresh solvent) and
// scrubbing (loaded solvent meeting clean carrier — it UNloads into the liquor
// when o_star < o_in). Mass-conserving to the ton per element, always.
static void sx_exchange(T_Mass* a, T_Mass* o, double E_eff) {
    double W_a  = a->tons(); // aq phase weight (REO + carrier)
    double W_or = o->waste;  // solvent weight riding the slug (constant around the loop)

    for (int e = 0; e < N_ELEMS; e++) {
        double D = SX_D[e] * SX_D_SCALE;
        double phi    = (D * W_or) / (W_a + D * W_or);
        double o_star = (a->elem[e] + o->elem[e]) * phi;
        double o_out  = o->elem[e] + E_eff * (o_star - o->elem[e]);

        double tot = a->elem[e] + o->elem[e];
        if (o_out < 0.0) o_out = 0.0; // FP safety
        if (o_out > tot) o_out = tot;
        o->elem[e] = o_out;
        a->elem[e] = tot - o_out;
    }
}

// Enter the DOWN state (random failure or the kill hook): the stage holds its
// blobs — the contact freezes mid-run, "stages hold liquor" (engine-design.md).
// The dead flag is state, not topology: nothing is rewired or bypassed.
static void sx_enter_down(T_Node* n) {
    n->sx_prev_state = n->proc_state;
    n->proc_state    = S_DOWN;
}

// Experiment hook (spec §3.5 / §5-E2): kill one stage mid-train at a set time.
// Checked from the main loop every event, so a sleeping stage still dies on
// time. A killed stage behaves exactly like a failed one; it repairs at
// REPAIR_AT (default: never).
static T_Node* get_node(i64 id); // declared below; the kill hook runs early

static void sx_apply_kill() {
    if (g_sx_kill_stage <= 0 || g_sx_kill_fired) return;
    if (g_w.time < g_sx_kill_at_ms) return;
    g_sx_kill_fired = true;

    T_Node* s = get_node(g_sx_first + 3 * (g_sx_kill_stage - 1) + 2); // the stage's mixer
    if (s->proc_state == S_DOWN) return; // already down: keep its own repair clock

    sx_enter_down(s);
    s->next_tick = (g_sx_repair_at_ms > 0) ? g_sx_repair_at_ms : g_w.END + 1;
}

// Global REO books: everything ever created (mined + imported additives) must
// still sit in some blob — stocks, WIP, belt/pipe cells, sinks. Exact by
// construction of every mass map in the chain; checked by log_report.
static double all_reo_tons() {
    double t = reo_tons(&g_additives);
    for (int i = 0; i < g_node_count; i++) {
        T_Node* n = &g_nodes[i];
        t += reo_tons(&n->mass) + reo_tons(&n->wip) + reo_tons(&n->out) + reo_tons(&n->org);
        for (int c = 0; c < MAX_BELT_CELLS; c++) t += reo_tons(&n->belt[c]);
    }
    return t;
}

T_Node* get_node(i64 id) {
    assert(id < g_node_count && id >= 0, "Code problem. Send ID out of range.");

    return &g_nodes[id];
}

void tick(T_ID id) {
    T_Node* n = get_node(id);
    if (n->next_tick != g_w.time) return;

     switch(n->type) {
        case N_MINER:
        {
            // Total amount of raw ore received
            double tons = g_w.uniform(TONS_IN_BASKET_MIN, TONS_IN_BASKET_MAX);
            
            // Grade of received ore. Changes over time.
            static double grade_state = GRADE_MEAN;
            grade_state = GRADE_MEAN
                        + GRADE_PHI * (grade_state - GRADE_MEAN)
                        + g_w.normal_distribution(0.0, GRADE_INNOV_SD);

            if (grade_state < GRADE_MIN) grade_state = GRADE_MIN;
            if (grade_state > GRADE_MAX) grade_state = GRADE_MAX;

            // Production is material entering the node from the (virtual)
            // deposit: exact mined tonnage lands in the trace flow counters.
            trace_note_move(n, NULL, tons);

            // A full pad stops the dig — the throttle already slows the mine
            // near target, this is the hard stop (same pattern as the chem
            // supplier's full tank farm). Draws still happen, so the RNG
            // stream is identical whether or not the batch lands.
            if (n->mass.tons() + tons <= n->mass.max_tons) {
                // Get REO from grade_state and load it into mass.
                double reo = 0;
                for (int el = 0; el < N_ELEMS; el++) {
                    double add = tons * grade_state * BASKET[el];
                    n->mass.elem[el] += add;
                    reo += add;
                }
                n->mass.waste += tons - reo;
                g_reo_mined += reo; // global books (checked in log_report)
            }

            // Mine throttles against its own stockpile: pad near target runs at
            // nominal pace, a full pad slows the mine, a dry pad speeds it up.
            double stock = n->mass.tons();
            double speed = std::clamp(STOCK_TARGET / stock, MINE_SPEED_MIN, MINE_SPEED_MAX);

            // TODO(Sigull): Maybe add slower modulation, but like this is overcooking.
            n->next_tick = g_w.time + g_w.exponential(ARRIVAL_MEAN / speed);
        } break;

        
        case N_CHEM_DISRUPTION:
        {
            double len = (double)CHEM_DISRUPT_MEDIAN *
                         std::exp(CHEM_DISRUPT_SIGMA * g_w.normal_distribution(0.0, 1.0));
            g_w.chem_disrupted_until = g_w.time + (i64)len;

            n->next_tick = g_w.time + (i64)g_w.exponential(CHEM_EVENT_MEAN);
        } break;

        
        case N_CHEM_MONTHLY_SCRUM:
        {
            T_Node* src = get_node(n->input);

            double window = std::max(1.0, (double)(g_w.time - n->chem_last_scrum));
            double burn = (g_w.chem_burned - n->chem_burned_at_scrum) * DAY / window;
            double want = burn + (CHEM_TARGET - src->chem_mass.chem) / CHEM_CATCHUP_DAYS;

            i64 cars = (i64)std::llround(want * ((double)CHEM_DELIVERY_PERIOD / DAY) / CHEM_LOT_TONS);
            i64 lo   = (want > 0.0) ? 1 : 0; // a live contract ships at least one car
            src->chem_cars = std::clamp(cars, lo, CHEM_MAX_CARS);

            n->chem_burned_at_scrum = g_w.chem_burned;
            n->chem_last_scrum = g_w.time;
            n->next_tick = g_w.time + CHEM_SCRUM_PERIOD;
        } break;


        case N_CHEM_SRC:
        {
            if (g_w.time < g_w.chem_disrupted_until) {
                n->next_tick = g_w.chem_disrupted_until;
                break;
            }

            if (n->chem_cars <= 0) {
                n->next_tick = g_w.time + CHEM_DELIVERY_PERIOD;
                break;
            }

            double tons = n->chem_cars * CHEM_LOT_TONS;
            if (n->chem_mass.chem + tons > n->chem_mass.max_tons) {
                // TODO(Sigull): AI handled this like fking shit.
                n->next_tick = g_w.time + CHEM_DELIVERY_PERIOD;
                break;
            }

            n->chem_mass.chem += tons;
            n->next_tick = g_w.time + CHEM_DELIVERY_PERIOD;
        } break;


        case N_DIGEST:
        {
            if (n->proc_state == S_FINISH) {
                if (n->out.tons() + reo_tons(&n->wip) <= n->out.max_tons) {
                    double r = g_w.triangular(DIGEST_R_MIN, DIGEST_R_MID, DIGEST_R_MAX);

                    T_Node* pond = get_node(n->waste_output);
                    for (int el = 0; el < N_ELEMS; el++) {
                        pond->mass.elem[el] += n->wip.elem[el] * (1.0 - r);
                        n->wip.elem[el]     *= r;
                    }

                    pond->mass.waste += n->wip.waste;
                    n->wip.waste = 0;

                    inner_node_mass_move(n, &n->wip, &n->out, HUGE_VAL);

                    n->proc_state = S_IDLE;
                    n->next_tick = g_w.time + 5 * MIN;
                }

            } else if (n->proc_state == S_IDLE) {
                double feed = n->mass.tons();

                double a = g_w.triangular(DIGEST_A_MIN, DIGEST_A_MID, DIGEST_A_MAX);
                double tons = std::min(std::min(feed, DIGEST_MAX_CAMPAIGN), n->chem_mass.tons() / a);

                // Proceed to batch and digest.
                if (feed >= DIGEST_MIN_CAMPAIGN && tons >= DIGEST_MIN_CAMPAIGN) {
                    inner_node_mass_move(n, &n->mass, &n->wip, tons);
                    n->chem_mass.chem -= a * tons;
                    // The burn bookkeeping lives on the supplier — that is
                    // what the scrum reads for its trailing-burn term.
                    g_w.chem_burned += a * tons;

                    double rate = g_w.triangular(DIGEST_RATE_MIN, DIGEST_RATE_MID, DIGEST_RATE_MAX);
                    n->proc_state = S_FINISH;
                    n->next_tick = g_w.time + (i64)std::llround(tons / rate * HOUR);
                }
            }
        } break;


        case N_ADDITIVE_SRC:
        {
            g_additives.elem[ADDITIVE_ELEM] += ADDITIVE_LOT_TONS;
            g_reo_mined += ADDITIVE_LOT_TONS; // imported REO enters the books here
            n->next_tick = g_w.time + g_w.exponential(ADDITIVE_ARRIVAL_MEAN);
        } break;


        case N_TRUCK:
        {            
            if (n->truck_state == TRUCK_TRAVEL_TO_EXTRACTION) {
                n->truck_state = TRUCK_HAUL;

            } else if (n->truck_state == TRUCK_TRAVEL_TO_MINE) {
                n->truck_state = TRUCK_LOAD;
            
            } else {
                assert(false, "Truck bad tick.");
            }
        } break;


        case N_CRUSHER:
        {
            if (n->proc_state == S_FINISH) {
                if (n->out.tons() + n->wip.tons() < n->out.max_tons) {
                    inner_node_mass_move(n, &n->wip, &n->out, HUGE_VAL);

                    n->proc_state = S_IDLE;
                    n->next_tick = g_w.time + 5 * MIN;
                }

            } else if (n->proc_state == S_IDLE) {
                double tons = n->mass.tons();
                if (tons > 0.0) {
                    double rate = g_w.uniform(CRUSHER_MIN_RATE, CRUSHER_MAX_RATE);
                    inner_node_mass_move(n, &n->mass, &n->wip, HUGE_VAL);
        
                    n->proc_state = S_FINISH;
                    n->next_tick = g_w.time + (i64)std::llround(tons / rate * HOUR);
                }
            } 

        } break;


        case N_CONVEYOR:
        {
            if (n->conv_state != C_MOVING) {
                assert(false, "Bad conveyor tick");
            }

            n->conv_state = C_LOADING;
        } break;


        case N_PIPE:
        {
            if (n->conv_state != C_MOVING) {
                assert(false, "Bad pipe tick");
            }

            n->conv_state = C_LOADING;
        } break;


        // TODO(Sigull): This whole code can't really map to real life.
        //               Also I remember it should have a failure state.
        
        // TODO(Sigull): Has no capacity limit on output.
        case N_FLOTATION:
        {
            // CASE S_FINISH
            if (n->proc_state == S_FINISH) {
                // DONE_BLOCKED: Q_CONC full — hold the finished campaign
                // inside; the concentrate belt's pulls poke us when the
                // store drains (crusher pattern). Sized by the concentrate
                // share the map actually lands in out — the rest goes to
                // the dam, so raw wip tons would over-block.
                double conc_in = reo_tons(&n->wip) * FLOTATION_MID_RECOVERY / CONC_GRADE;
                if (n->out.tons() + conc_in > n->out.max_tons) break;

                double r = g_w.triangular(FLOTATION_MIN_RECOVERY,
                                    FLOTATION_MID_RECOVERY,
                                    FLOTATION_MAX_RECOVERY);

                T_Node* dam = get_node(n->waste_output);
                double rec = 0;
                for (int el = 0; el < N_ELEMS; el++) {
                    dam->mass.elem[el] += n->wip.elem[el] * (1.0 - r);
                    n->wip.elem[el] *= r;
                    rec += n->wip.elem[el];
                }

                double conc_mass = rec / CONC_GRADE;
                double gangue_to_conc = conc_mass - rec;
                dam->mass.waste += n->wip.waste - gangue_to_conc;
                n->wip.waste = gangue_to_conc;

                inner_node_mass_move(n, &n->wip, &n->out, HUGE_VAL);

                // TODO(Sigull): How long does this take irl.
                n->proc_state = S_IDLE;
                n->next_tick = g_w.time + 5 * MIN;
            
            // CASE S_IDLE
            } else if(n->proc_state == S_IDLE) {
                double tons = n->mass.tons();
                
                // NOTE(Sigull):
                //   If it can't start now. It will be woken up with tick from
                //   enact_transaction. Not great, I know. Don't want to think.
                if (tons <= 0.0) break;

                double cap = g_w.triangular(FLOTATION_MIN_CAPACITY,
                                            FLOTATION_MID_CAPACITY,
                                            FLOTATION_MAX_CAPACITY);

                inner_node_mass_move(n, &n->mass, &n->wip, HUGE_VAL);
                n->proc_state = S_FINISH;
                n->next_tick = g_w.time + (i64)((tons / cap) * HOUR);

            // DEFAULT
            } else {
                assert(false, "Unhandled/Wrong floation state.");
            }
        } break;


        case N_TAILINGS:
        {
            // Passive store: holds mass, acts never. Woken on deliveries (wake
            // hack); doing nothing here lets the tick self-expire — the scheduler
            // ignores ticks in the past — until the next delivery re-wakes us.
        } break;

        case N_SX_STAGE:
        {
            // Repair, re-equilibration penalty
            if (n->proc_state == S_DOWN) {
                n->sx_reequil = true;
                if (n->sx_prev_state == S_FINISH) {
                    // The interrupted contact is re-worked from scratch.
                    double rate = g_w.triangular(SX_RATE_MIN, SX_RATE_MID, SX_RATE_MAX);
                    i64 dur = (i64)std::llround(std::max(reo_tons(&n->wip) / rate, SX_MIN_CONTACT_H) * HOUR);
                    n->proc_state = S_FINISH;
                    n->next_tick  = g_w.time + dur;
                } else {
                    n->proc_state = S_IDLE;
                    n->next_tick  = g_w.time + 5 * MIN;
                }
                break;
            }

            // Output drains — settled material only. The in-contact charge is
            // protected: nothing leaves the mixer before sx_settled.
            // Liquor: clamped partials into the next liquor tank (the LAST
            // mixer's link is the raffinate store).
            if (n->wip.tons() > SX_EPS && n->sx_settled) {
                T_Node* dst = get_node(n->output_liquor);
                T_Transaction* t = make_transaction(T_MOVE);
                trans_add_move(t, &n->wip, n, &dst->mass, dst, n->wip.tons());
            }

            // Sponge: the settled slug, WHOLE, blended into the sponge tank —
            // never blocked: the tank is a multi-slug buffer and the consumer
            // pulls one slug's share of the blend (fraction pull, ferry-style).
            if (n->mass.tons() > SX_EPS && n->sx_settled) {
                T_Node* dst = get_node(n->output_sponge);
                T_Transaction* t = make_transaction(T_MOVE);
                trans_add_move(t, &n->mass, n, &dst->mass, dst, n->mass.tons());
            }

            // Finished settling
            if (n->proc_state == S_FINISH) {
                // The contact finished at this tick: run the exchange ONCE — the
                // settled results then wait right here until both destinations
                // take them (the tanks are the buffers; the mixer holds nothing
                // back). Transit liquor skips the map — there was no contact.
                if (!n->sx_settled) {
                    if (!n->sx_transit) {
                        double E_eff = n->sx_reequil ? 0.5 * SX_E : SX_E;
                        n->sx_reequil = false;
                        sx_exchange(&n->wip, &n->mass, E_eff);
                    }
                    n->sx_settled = true;
                }

                // Overflow relief: while this mixer holds a settled batch it
                // cannot ship, a FULL liquor tank bypasses forward tank-to-tank —
                // the liquor chain keeps its drain path even when blocked.
                if (n->sx_settled) {
                    T_Node* lt = get_node(n->input_liquor);
                    if (lt->mass.tons() >= lt->mass.max_tons - SX_EPS) {
                        T_Node* fwd = get_node(n->output_liquor);
                        T_Transaction* t = make_transaction(T_MOVE);
                        trans_add_move(t, &lt->mass, lt, &fwd->mass, fwd, SX_A_MAX);
                    }
                }

                // Both settled streams gone → back to idle; otherwise keep polling.
                if (n->wip.tons() <= SX_EPS && n->mass.tons() <= SX_EPS) {
                    n->sx_settled = false;
                    n->sx_transit = false;
                    n->proc_state = S_IDLE;
                }
                n->next_tick = g_w.time + 5 * MIN;
                break;
            } else if (n->proc_state == S_IDLE) {
                // Start a cycle when both inputs are present; while they are not,
                // the surge relief below keeps a full liquor tank moving and
                // everything else sleeps until a delivery wakes us.
                T_Node* lt = get_node(n->input_liquor);  // our liquor tank
                T_Node* st = get_node(n->input_sponge); // our sponge tank
                b32 have_aq   = lt->mass.tons() >= SX_A_MIN;
                b32 have_slug = st->mass.waste >= SX_W_ORG - SX_EPS;

                if (have_aq && have_slug) {
                    // A real contact — the phases stay in separate stocks: wip
                    // holds the liquor, mass the sponge; the map never sees them
                    // blended. The aq charge: up to A_MAX tons of liquor pulled
                    // from our tank — one pulse per contact, never a merged
                    // double-charge (that would halve the contact rate and
                    // dilute the exchange's phase ratio). Carrier tons ride
                    // along with the REO.
                    double m_t = lt->mass.tons();
                    double take = std::min(m_t, SX_A_MAX);
                    T_Transaction* t = make_transaction(T_MOVE);
                    trans_add_move(t, &lt->mass, lt, &n->wip, n, take);
                    double take_reo = take * (reo_tons(&lt->mass) / m_t); // proportional slice

                    {   // pull ONE slug's share of our sponge tank (the tank may
                        // hold several — a proportional slice is exactly one slug)
                        T_Transaction* t2 = make_transaction(T_MOVE);
                        trans_add_move(t2, &st->mass, st, &n->mass, n,
                                       st->mass.tons() * (SX_W_ORG / st->mass.waste));
                    }
                    n->sx_settled = false;

                    double rate = g_w.triangular(SX_RATE_MIN, SX_RATE_MID, SX_RATE_MAX);
                    i64 dur = (i64)std::llround(std::max(take_reo / rate, SX_MIN_CONTACT_H) * HOUR);

                    n->proc_state = S_FINISH;
                    n->next_tick  = g_w.time + dur;

                    // Failures strike while running (§3.5): memoryless hazard
                    // integrated over exactly this cycle — draw Exp(TBF), compare
                    // to the duration. The staged contact freezes (mixers hold liquor).
                    double tbf = g_w.exponential(g_sx_tbf_d * DAY);
                    if (tbf < (double)dur) {
                        double ttr = g_sx_ttr_h * HOUR
                                   * std::exp(SX_TTR_SIGMA * g_w.normal_distribution(0.0, 1.0));
                        sx_enter_down(n);
                        n->next_tick = g_w.time + (i64)ttr;
                    }

                } else if (lt->mass.tons() >= lt->mass.max_tons - SX_EPS) {
                    // Surge relief: no sponge here right now AND our liquor tank is
                    // full — the liquor spills forward with a residence delay, no
                    // exchange (nothing to exchange with). Waiting for the sponge
                    // when there is tank room is the point: the liquor stream must
                    // not outrun the sponge loop, or un-contacted feed bypasses
                    // the train into the raffinate. The full-tank relief keeps the
                    // counter-current streams from wedging head-to-tail and
                    // throttles the front end through the PLS belt.
                    T_Transaction* t = make_transaction(T_MOVE);
                    trans_add_move(t, &lt->mass, lt, &n->wip, n, SX_A_MAX);

                    n->sx_transit = true;
                    n->proc_state = S_FINISH;
                    n->next_tick  = g_w.time + (i64)std::llround(SX_MIN_CONTACT_H * HOUR);
                }
                // else: sleep — deliveries into our tanks wake us (consumer wake
                // in enact_transaction)
            }
        } break;

        // Final output from solvent extraction.
        case N_SX_STRIP:
        {
            // Product push (state-independent, retry at every tick): on-spec liquor
            // to the didymium store, off-spec back into the train's feed buffer.
            if (n->out.tons() > SX_EPS) {
                T_Node* dst = n->recycle_batch ? get_node(g_sx_ferry_recycle)
                                              : get_node(g_sx_product);
                T_Transaction* t = make_transaction(T_MOVE);
                trans_add_move(t, &n->out, n, &dst->mass, dst, n->out.tons());
            }

            if (n->proc_state == S_FINISH) {
                // Batch timer fired. DONE_BLOCKED while TWO barren slugs already
                // wait for the barren ferry (b0 buffers two — the strip batches
                // pipelined with ferry2's shuttles; serializing them is what caps
                // the whole solvent loop's flux).
                if (n->org.waste > SX_W_ORG + SX_EPS) {
                    n->next_tick = g_w.time + 5 * MIN;
                    break;
                }

                // The strip is one more contact with D ≈ 0 (strong acid): every
                // ton the slug carried reports to the product liquor, the barren
                // slug leaves clean and returns to stage N. Purity gate on the
                // BATCH (§3.4): (Pr+Nd+Dy)/Σ REO — Dy counts as product (magnets).
                double sum    = reo_tons(&n->wip);
                double wanted = n->wip.elem[2] + n->wip.elem[3] + n->wip.elem[4];
                n->recycle_batch = g_sx_recycle_on && (sum > SX_EPS)
                                 && (wanted < g_sx_purity_target * sum);
                if (n->recycle_batch) g_sx_recycled += sum;

                for (int e = 0; e < N_ELEMS; e++) {
                    n->out.elem[e] += n->wip.elem[e];
                    n->wip.elem[e] = 0;
                }
                n->org.waste += n->wip.waste; // barren slug joins any waiting one
                n->wip.waste = 0;

                if (g_csv) { // per-batch record: the raw series for E1/E3/E5
                    double p = (sum > SX_EPS) ? wanted / sum : 1.0;
                    fprintf(g_csv, "B,%.4f,%.4f,%.5f,%.4f,%.4f,%.4f,%.4f,%.4f,%d\n",
                            (double)g_w.time / DAY, sum, p,
                            n->out.elem[0], n->out.elem[1], n->out.elem[2],
                            n->out.elem[3], n->out.elem[4], n->recycle_batch ? 1 : 0);
                }

                n->proc_state = S_IDLE;
                n->next_tick = g_w.time + 5 * MIN;

            } else if (n->proc_state == S_IDLE) {
                if (n->mass.waste < SX_W_ORG - SX_EPS) {
                    // no whole slug buffered: push leftovers if any, else sleep
                    // (the loaded ferry's dump re-arms us)
                    if (n->out.tons() > SX_EPS) n->next_tick = g_w.time + 5 * MIN;
                    break;
                }

                // Take exactly one slug's share of the (up to two-slug) buffer:
                // slugs are whole, so a W_ORG/waste fraction is one slug's blend.
                double take = n->mass.tons() * (SX_W_ORG / n->mass.waste);
                inner_node_mass_move(n, &n->mass, &n->wip, take);

                double hours = g_w.triangular(SX_STRIP_H_MIN, SX_STRIP_H_MID, SX_STRIP_H_MAX);
                n->proc_state = S_FINISH;
                n->next_tick = g_w.time + (i64)std::llround(hours * HOUR);
            }
        } break;

        case N_SX_FERRY:
        {
            if      (n->ferry_state == FERRY_TO_DST) n->ferry_state = FERRY_AT_DST;
            else if (n->ferry_state == FERRY_TO_SRC) n->ferry_state = FERRY_AT_SRC;
        } break;

        case N_SX_PUMP:
        {
            // The scrub-acid pump — the train's only liquor source and its pace-
            // setter: one clean carrier slug (3 t) per period into stage 1's
            // liquor tank (wired to hold exactly one slug — a pulse passes
            // through intact and never accumulates). If the tank still holds
            // the previous pulse, the pump keeps this one and retries next
            // period. An ordinary source: stage 1's mixer treats it like any
            // tank, so no mixer carries pump logic.
            if (n->mass.tons() <= SX_EPS) n->mass.waste += SX_SCRUB_SLUG;
            T_Node* dst = get_node(n->output);
            T_Transaction* t = make_transaction(T_MOVE);
            trans_add_move(t, &n->mass, n, &dst->mass, dst, n->mass.tons());
            n->next_tick = g_w.time + SX_SCRUB_PERIOD;
        } break;

        default:
        {
            assert(false, "Unhandled/Wrong node type.");
        } break;
    }
}

// Send and receive. Mostly for Transfer processors.
// NOTE(Sigull): Two transferers after each other probably not handled well.
b32 transfer(T_ID id) {
    T_Node* n = get_node(id);

    // The chem pipe is built eagerly with its supplier and only gets its far
    // end when a digest links itself onto it — until then there is nobody to
    // feed and the pipe idles.
    if (n->type == N_PIPE && n->output == -1) return true;

    assert(n->output != -1, "Mistake in initing g_send_nodes.");
    T_Node* dst = get_node(n->output);
    T_Node* src = get_node(n->input);

    switch(n->type) {
        // Maybe better to have a multiway wake up model.
        // NOTE(Sigull): Yep, can't keep my eyes open. See the mistakes,
        //               but I just can't get a hold of them. It's like 
        //               the thought immediately after it was seen falls
        //               into a dark bottomless pit behind and trying to 
        //               get it back is warping the space to throw the 
        //               from the top back into the mind. And I can't meow.
        case N_TRUCK:
        {
            // The box is a capped stock that partial dumps/reloads can walk
            // onto its cap (or an ulp past zero) through FP rounding — a
            // state whose only exit is a successful move would then be
            // wedged forever. A full truck drives on, an empty one drives
            // home; a milligram of tolerance is far above the rounding
            // noise and far below any physical load.
            constexpr double TRUCK_BOX_EPSILON = 1e-6; // t

            if (n->truck_state == TRUCK_HAUL) {
                if (n->mass.tons() <= TRUCK_BOX_EPSILON) {
                    n->truck_state = TRUCK_TRAVEL_TO_MINE;
                    n->next_tick = g_w.time + TRUCK_DRIVE_TIME;
                    break;
                }

                T_Transaction* t = make_transaction(T_MOVE | T_STATE | T_TICK);
                trans_add_move(t, &n->mass, n, &dst->mass, dst, n->mass.tons());
                trans_add_truck_state(t, &n->truck_state, TRUCK_TRAVEL_TO_MINE);
                
                trans_add_tick(t, &n->next_tick, g_w.time + TRUCK_DRIVE_TIME);

            } else if(n->truck_state == TRUCK_LOAD) {
                if (n->mass.tons() >= n->mass.max_tons - TRUCK_BOX_EPSILON) {
                    n->truck_state = TRUCK_TRAVEL_TO_EXTRACTION;
                    n->next_tick = g_w.time + TRUCK_DRIVE_TIME;
                    break;
                }

                T_Transaction* t = make_transaction(T_MOVE | T_STATE | T_TICK);
                trans_add_move(t, &src->mass, src, &n->mass, n, TRUCK_CAPACITY);
                trans_add_truck_state(t, &n->truck_state, TRUCK_TRAVEL_TO_EXTRACTION);

                trans_add_tick(t, &n->next_tick, g_w.time + TRUCK_DRIVE_TIME);
            }
        } break;


        case N_CONVEYOR:
        {
            if (n->conv_state != C_MOVING){
                // Sending
                i64 read_head  = n->belt_head % n->belt_size;
                T_Transaction* t1;
                t1 = make_transaction(T_MOVE);
                trans_add_move(t1, &n->belt[read_head], n, &dst->mass, dst, n->belt[read_head].tons());
    
                // Receiving
                i64 write_head = (n->belt_head - 1) % n->belt_size;
                T_Transaction* t2 = make_transaction(T_MOVE);
                trans_add_move(t2, &src->out, src, &n->belt[write_head], n, n->belt[write_head].max_tons);
    
                // Increment head
                T_Transaction* t3 = make_transaction(T_HEAD_INCREMENT | T_STATE | T_TICK);
                trans_add_head(t3, n); // Takes care of the fact, that it can only increment when at read head 0 tons.
                trans_add_tick(t3, &n->next_tick, g_w.time + BELT_TICK);
                trans_add_conveyor_state(t3, &n->conv_state, C_MOVING);
                //#############################
            }
        } break;


        case N_PIPE:
        {
            if (n->conv_state != C_MOVING){
                // Sending
                i64 read_head  = n->belt_head % n->belt_size;
                T_Transaction* t1;
                t1 = make_transaction(T_MOVE_CHEM);
                trans_add_move_chem(t1, &n->belt_chem[read_head], n, &dst->chem_mass, dst, n->belt_chem[read_head].tons());

                // Receiving
                i64 write_head = (n->belt_head - 1) % n->belt_size;
                T_Transaction* t2 = make_transaction(T_MOVE_CHEM);
                trans_add_move_chem(t2, &src->chem_mass, src, &n->belt_chem[write_head], n, n->belt_chem[write_head].max_tons);

                // Increment head
                T_Transaction* t3 = make_transaction(T_HEAD_INCREMENT | T_STATE | T_TICK);
                trans_add_head(t3, n); // Takes care of the fact, that it can only increment when at read head 0 tons.
                trans_add_tick(t3, &n->next_tick, g_w.time + BELT_TICK);
                trans_add_conveyor_state(t3, &n->conv_state, C_MOVING);
                //#############################
            }
        } break;


        case N_SX_FERRY:
        {
            T_Node* src = get_node(n->input);
            T_Node* dst = get_node(n->output);

            if (n->ferry_state == FERRY_AT_SRC) {
                if (n->ferry_kind == FERRY_RECYCLE) {
                    // The strip pushes off-spec liquor into our hold; depart once
                    // loaded (the strip's own drain polls generate the events).
                    if (n->mass.tons() >= SX_RECYCLE_MIN_LOAD) {
                        T_Transaction* t = make_transaction(T_STATE | T_TICK);
                        trans_add_ferry_state(t, &n->ferry_state, FERRY_TO_DST);
                        trans_add_tick(t, &n->next_tick, g_w.time + n->transfer_length);
                    }

                } else {
                    // Pull one whole slug from the source buffer (loaded: stage 1's
                    // org_out, barren: the strip's barren out) and depart the moment
                    // the pull lands — atomic, the truck pattern. A partial source
                    // blob is never pulled: the ≥ W_ORG gate waits for a whole slug.
                    T_Mass* src_blob = (n->ferry_kind == FERRY_LOADED) ? &src->mass
                                                                       : &src->org;
                    // Take exactly ONE slug's share of the source buffer (the strip's
                    // barren bank may hold two): a W_ORG/waste-proportional slice is one
                    // slug of the blend — the k×W_ORG discipline is preserved.
                    double one = (src_blob->waste > SX_EPS)
                               ? src_blob->tons() * (SX_W_ORG / src_blob->waste) : 0.0;
                    if (src_blob->waste >= SX_W_ORG - SX_EPS && n->mass.waste <= SX_EPS) {
                        T_Transaction* t = make_transaction(T_MOVE | T_STATE | T_TICK);
                        trans_add_move(t, src_blob, src, &n->mass, n, one);
                        trans_add_ferry_state(t, &n->ferry_state, FERRY_TO_DST);
                        trans_add_tick(t, &n->next_tick, g_w.time + n->transfer_length);
                    }
                }

            } else if (n->ferry_state == FERRY_AT_DST) {
                // Dump gates (manual — these buffers' only writer is this ferry,
                // so gate-at-creation cannot go stale between create and enact):
                //   loaded:  the strip's loaded buffer holds ≤ 1 buffered slug
                //   barren: stage N's org_in must be empty
                //   recycle: the whole off-spec batch must fit stage F's aq_in
                b32 room = false;
                if      (n->ferry_kind == FERRY_LOADED)  room = dst->mass.waste <= SX_W_ORG + SX_EPS;
                else if (n->ferry_kind == FERRY_BARREN) room = dst->mass.tons() <= SX_EPS;
                else                                    room = dst->mass.tons() + n->mass.tons()
                                                                    <= dst->mass.max_tons;

                if (room && n->mass.tons() > SX_EPS) {
                    T_Mass* dst_blob = &dst->mass;
                    T_Transaction* t = make_transaction(T_MOVE | T_STATE | T_TICK);
                    trans_add_move(t, &n->mass, n, dst_blob, dst, n->mass.tons());
                    trans_add_ferry_state(t, &n->ferry_state, FERRY_TO_SRC);
                    trans_add_tick(t, &n->next_tick, g_w.time + n->transfer_length);
                }
                // (blocked → retry at the next event; the blocking party always
                //  self-schedules — a running strip/stage has a timer or a poll)
            }
        } break;

        default:
        {
            assert(false, "Unhandled/Wrong node type.");
        } break;
    }

    return true;
}

#include "sim_trace.h"

// g_w.END if there are no ticks in the future.
i64 get_closest_node_tick() {
    i64 best = g_w.END;

    for (int i = 0; i < g_node_count; i++) {
        i64 tick_i = g_nodes[i].next_tick;

        if (tick_i < best && tick_i >= g_w.time) {
            best = g_nodes[i].next_tick;
        }
    }

    return best;
}

void log_report() {
    std::cout << "day " << g_w.time / DAY << "\n";

    std::ios::fmtflags  f = std::cout.flags();
    std::streamsize     p = std::cout.precision();
    std::cout << std::fixed << std::setprecision(1) << std::left;

    int type_count[N_COUNT] = {};

    auto label = [](char* buf, size_t size, const char* name, int idx) {
        snprintf(buf, size, "%s%d", name, idx);
    };

    for (int i = 0; i < g_node_count; i++) {
        T_Node* n = &g_nodes[i];
        int     idx = type_count[n->type]++;
        char    name[16];

        switch (n->type) {
            case N_MINER:
            {
                label(name, sizeof(name), "mine", idx);
                std::cout << "  " << std::setw(7) << name << n->mass.tons() << "\n";
            } break;

            case N_TRUCK:
            {
                label(name, sizeof(name), "truck", idx);
                std::cout << "  " << std::setw(7) << name << n->mass.tons() << "\n";
            } break;

            case N_CRUSHER:
            {
                label(name, sizeof(name), "crush", idx);
                std::cout << "  " << std::setw(7) << name << n->mass.tons() << "/" << n->out.tons() << "\n";
            } break;

            case N_CONVEYOR:
            {
                double belt_tons = 0;
                for (int c = 0; c < n->belt_size; c++) belt_tons += n->belt[c].tons();

                label(name, sizeof(name), "belt", idx);
                std::cout << "  " << std::setw(7) << name << belt_tons << "\n";
            } break;

            case N_PIPE:
            {
                double pipe_tons = 0;
                for (int c = 0; c < n->belt_size; c++) pipe_tons += n->belt_chem[c].tons();

                label(name, sizeof(name), "pipe", idx);
                std::cout << "  " << std::setw(7) << name << pipe_tons << "\n";
            } break;

            case N_FLOTATION:
            {
                label(name, sizeof(name), "flot", idx);
                std::cout << "  " << std::setw(7) << name << n->mass.tons() << "/" << n->out.tons() << "\n";
            } break;

            case N_DIGEST:
            {
                label(name, sizeof(name), "dig", idx);
                std::cout << "  " << std::setw(7) << name << n->wip.tons() << "/" << n->out.tons()
                          << "  acid " << n->chem_mass.tons() << "\n";
            } break;

            case N_TAILINGS:
            {
                if (n->id >= g_sx_first && n->id < g_sx_first + 3 * g_sx_n) {
                    // zone-3 tank: label by stage and phase (L = liquor, S = sponge)
                    i64 k = n->id - g_sx_first;
                    snprintf(name, sizeof(name), "sx%c%02d", (k % 3 == 0) ? 'L' : 'S',
                             (int)(k / 3 + 1));
                } else if (n->id == g_sx_raffinate) {
                    snprintf(name, sizeof(name), "raffinate");
                } else if (n->id == g_sx_product) {
                    snprintf(name, sizeof(name), "product");
                } else {
                    label(name, sizeof(name), "tail", idx);
                }
                std::cout << "  " << std::setw(7) << name << n->mass.tons() << "\n";
            } break;

            case N_CHEM_SRC:
            {
                label(name, sizeof(name), "acid", idx);
                std::cout << "  " << std::setw(7) << name << n->chem_mass.tons()
                          << "t " << n->chem_cars << "c\n";
            } break;

            case N_SX_STAGE:
            {
                label(name, sizeof(name), "sx", idx);
                double aq = reo_tons(&n->wip);
                double og = reo_tons(&n->mass);
                std::cout << "  " << std::setw(7) << name << aq << "/" << og;
                if (n->proc_state == S_DOWN) std::cout << "  DOWN";
                std::cout << "\n";
            } break;

            case N_SX_STRIP:
            {
                label(name, sizeof(name), "strip", idx);
                std::cout << "  " << std::setw(7) << name << n->wip.tons() << "/" << n->out.tons();
                if (n->recycle_batch) std::cout << "  offspec";
                std::cout << "\n";
            } break;

            case N_SX_FERRY:
            {
                label(name, sizeof(name), "ferry", idx);
                std::cout << "  " << std::setw(7) << name << n->mass.tons() << "\n";
            } break;

            case N_SX_PUMP:
            {
                label(name, sizeof(name), "pump", idx);
                std::cout << "  " << std::setw(7) << name << n->mass.tons() << "\n";
            } break;

            default:
            {
                // Logic-only nodes (scrum, disruption clock) hold no stock.
                type_count[n->type]--; // Don't burn a label index on them.
            } break;
        }
    }

    // Additives live in a global blob, outside the node list.
    std::cout << "  " << std::setw(7) << "add" << g_additives.tons() << "\n";

    // Zone-3 summary (spec §6 P1) — the numbers the experiments read: train
    // REO inventory, product tonnage & purity, raffinate (the unwanted store),
    // cumulative off-spec recycle. Plus the global element-books check.
    {
        double train = 0;
        for (T_ID id = g_sx_first; id < g_sx_first + 3 * g_sx_n; id++) {
            T_Node* s = get_node(id);   // the stage's three nodes: liquor tank, sponge tank, mixer
            train += reo_tons(&s->mass) + reo_tons(&s->wip) + reo_tons(&s->out)
                   + reo_tons(&s->org);
        }
        T_Node* strp = get_node(g_sx_strip);
        train += reo_tons(&strp->mass) + reo_tons(&strp->wip) + reo_tons(&strp->out)
               + reo_tons(&strp->org);
        train += reo_tons(&get_node(g_sx_ferry_loaded)->mass);
        train += reo_tons(&get_node(g_sx_ferry_barren)->mass);
        train += reo_tons(&get_node(g_sx_ferry_recycle)->mass);

        T_Node* prod = get_node(g_sx_product);
        T_Node* raff = get_node(g_sx_raffinate);
        double pt = reo_tons(&prod->mass);
        double purity = pt > SX_EPS
            ? (prod->mass.elem[2] + prod->mass.elem[3] + prod->mass.elem[4]) / pt : 0.0;

        std::cout << "  sx     train " << train << " t REO | product " << pt
                  << " t @ " << (100.0 * purity) << " % | raffinate " << reo_tons(&raff->mass)
                  << " t | offspec recycled " << g_sx_recycled << " t\n";

        // Global element books: every ton ever created is still in some blob.
        double books = all_reo_tons();
        assert(std::abs(books - g_reo_mined) <= 1e-6 * std::max(1.0, g_reo_mined),
               "REO conservation broken by a mass map");
    }

    std::cout.flags(f);
    std::cout.precision(p);
}

// One "D" line per simulated day for the experiment CSV: the PLS tank (feed
// composition), and the two pure sinks (product, raffinate) as cumulative
// snapshots — differencing them gives the daily flows.
static void sx_csv_daily() {
    i64 day = g_w.time / DAY;
    if (day == g_csv_day) return;
    g_csv_day = day;

    T_Node* dig  = get_node(g_digest_id);
    T_Node* prod = get_node(g_sx_product);
    T_Node* raff = get_node(g_sx_raffinate);

    fprintf(g_csv, "D,%.4f", (double)g_w.time / DAY);
    fprintf(g_csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", dig->out.tons(),
            dig->out.elem[0], dig->out.elem[1], dig->out.elem[2], dig->out.elem[3], dig->out.elem[4]);
    fprintf(g_csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f", reo_tons(&prod->mass),
            prod->mass.elem[0], prod->mass.elem[1], prod->mass.elem[2], prod->mass.elem[3], prod->mass.elem[4]);
    fprintf(g_csv, ",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n", reo_tons(&raff->mass),
            raff->mass.elem[0], raff->mass.elem[1], raff->mass.elem[2], raff->mass.elem[3], raff->mass.elem[4]);
}

int main(int argc, char** argv) {
    // Experiment flags (spec §5): compile-time structure, runtime values.
    //   --stages N --feed-stage F --purity P --kill-stage # --kill-at d
    //   --repair-at d --tbf d --ttr h --seed s --end d --no-recycle --csv path
    // Stage numbers are 1-based; times are days (ttr: hours). A bare positional
    // argument is the trace path ("-" disables tracing), as before.
    const char* trace_path = "trace.bin.gz";
    const char* csv_path   = NULL;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        auto val = [&]() -> const char* {
            if (++i >= argc) { std::cout << "[flags] missing value after " << a << "\n"; exit(1); }
            return argv[i];
        };
        if      (!strcmp(a, "--stages"))     g_sx_n  = strtoll(val(), NULL, 10);
        else if (!strcmp(a, "--feed-stage")) g_sx_feed = strtoll(val(), NULL, 10);
        else if (!strcmp(a, "--purity"))     g_sx_purity_target = strtod(val(), NULL);
        else if (!strcmp(a, "--kill-stage")) g_sx_kill_stage = strtoll(val(), NULL, 10);
        else if (!strcmp(a, "--kill-at"))    g_sx_kill_at_d  = strtod(val(), NULL);
        else if (!strcmp(a, "--repair-at"))  g_sx_repair_at_d = strtod(val(), NULL);
        else if (!strcmp(a, "--tbf"))        g_sx_tbf_d = strtod(val(), NULL);
        else if (!strcmp(a, "--ttr"))        g_sx_ttr_h = strtod(val(), NULL);
        else if (!strcmp(a, "--seed"))       g_seed = strtoll(val(), NULL, 10);
        else if (!strcmp(a, "--end"))        g_end_days = strtoll(val(), NULL, 10);
        else if (!strcmp(a, "--no-recycle")) g_sx_recycle_on = false;
        else if (!strcmp(a, "--csv"))        csv_path = val();
        else                                  trace_path = a;
    }

    assert(g_sx_n >= 2, "--stages: need at least a scrub and an extract stage");
    assert(g_sx_feed >= 2 && g_sx_feed <= g_sx_n, "--feed-stage must sit inside the train");
    assert(g_sx_purity_target > 0.0 && g_sx_purity_target < 1.0, "--purity out of range");

    g_w.END = g_end_days * DAY;
    g_w.rng.seed(g_seed);        // re-seed (no draws happened before main)
    g_sx_kill_at_ms   = (i64)(g_sx_kill_at_d * DAY);
    g_sx_repair_at_ms = (i64)(g_sx_repair_at_d * DAY);

    // Node budget: the trace's u64 masks cap real nodes at 63 (+1 pseudo additive).
    // 14 existing + N stages + strip + 3 ferries + 2 stores + 1 pseudo ≤ 63.
    // Node budget: the trace's masks are two u64 words (v4) → 128 logged nodes.
    // 14 existing + 3 per stage + strip + 3 ferries + 2 stores + pump + 1 pseudo.
    assert(14 + 3 * g_sx_n + 8 <= TRACE_MAX_NODES, "Too many nodes for the trace (max 128). Reduce --stages or pass '-' as trace path");

    if (csv_path) {
        g_csv = fopen(csv_path, "w");
        if (g_csv) fprintf(g_csv, "type,day,tons,purity,La,Ce,Pr,Nd,Dy,offspec\n");
        else std::cout << "[csv] could not open '" << csv_path << "'\n";
    }

    // miner -> truck ─> crusher -> belt ─> flotation -> rejects ─> dam
    T_Node* miner = init_node(N_MINER);
    // Creating the supplier builds the whole chem subsystem — the delivery
    // pipe, the S&OP scrum and the disruption clock (see init_node).
    T_Node* chem  = init_node(N_CHEM_SRC);

    T_Node* truck   = init_node(N_TRUCK);
    T_Node* crusher = init_node(N_CRUSHER);
    T_Node* belt    = init_node(N_CONVEYOR);
    T_Node* flot    = init_node(N_FLOTATION);
    T_Node* dam     = init_node(N_TAILINGS);

    T_Node* belt1  = init_node(N_CONVEYOR); 
    T_Node* pipe   = init_node(N_PIPE); 
    T_Node* digest = init_node(N_DIGEST); // links itself onto the chem pipe
    T_Node* pond   = init_node(N_TAILINGS);
    
    T_Node* pls_belt = init_node(N_CONVEYOR); // PLS belt: digest -> the train's feed stage
    // (the old temp_digest_out sink is gone — the train is Zone 2's customer now)

    // Zone 3 — the solvent-extraction train (zone3-solvent-extraction.md §3.1,
    // v2 layout): each stage is THREE nodes created in train order — liquor
    // tank L(i), sponge tank O(i), mixer M(i). Node id order = sweep order =
    // draw order (§3.6); the mixers' neighbors are wired as explicit links
    // (input/output_liquor, input/output_sponge), never id arithmetic.
    g_sx_first = g_node_count;
    for (i64 s = 0; s < g_sx_n; s++) {
        T_Node* lt = init_node(N_TAILINGS);  // L(i): the stage's liquor tank
        T_Node* ot = init_node(N_TAILINGS);  // O(i): the stage's sponge tank
        T_Node* mn = init_node(N_SX_STAGE);  // M(i): the mixer-settler
        lt->mass.max_tons = (s == 0) ? SX_SCRUB_SLUG : SX_AQ_CAP;
        //            ^ stage 1's tank holds exactly ONE pump pulse — the pump's slug
        //              passes through intact; a full tank triggers the surge relief,
        //              which keeps the liquor column alive while sponge is away
        ot->mass.max_tons = HUGE_VAL;       // sponge: multi-slug buffer (share pulls)
        // Seed the closed solvent loop: one clean slug per sponge tank, plus a
        // second slug on the extraction side (48 slugs total — the same loop
        // inventory the pre-refactor design circulated). The mixers' empty
        // stocks are the surplus holes that let the slugs circulate (a fully
        // packed pipeline deadlocks head-to-tail — the sliding-puzzle rule).
        ot->mass.waste = SX_W_ORG;
        if (s >= 16) ot->mass.waste += SX_W_ORG; // extra solvent on the extraction side
        lt->consumer = mn->id;              // a delivery into the tank wakes its mixer
        ot->consumer = (s == 0) ? -1 : mn->id; // stage 1's slug leaves by ferry (it polls)
        mn->input_liquor = lt->id;
        mn->input_sponge = ot->id;
    }
    T_Node* strip  = init_node(N_SX_STRIP);  g_sx_strip = strip->id;
    T_Node* ferry1 = init_node(N_SX_FERRY);  g_sx_ferry_loaded  = ferry1->id;
    T_Node* ferry2 = init_node(N_SX_FERRY);  g_sx_ferry_barren  = ferry2->id;
    T_Node* ferry3 = init_node(N_SX_FERRY);  g_sx_ferry_recycle = ferry3->id;
    T_Node* raff   = init_node(N_TAILINGS);  g_sx_raffinate = raff->id;
    T_Node* prod   = init_node(N_TAILINGS);  g_sx_product   = prod->id;
    T_Node* pump   = init_node(N_SX_PUMP);   // the scrub-acid pump: the train's only liquor source
    g_digest_id = digest->id;

    // The mixers' two output links, wired once — the tick never branches on
    // stage position. Liquor: the next liquor tank; the LAST mixer's liquor
    // destination IS the raffinate store. Sponge: the previous stage's sponge
    // tank; stage 1 settles into its own sponge tank, where the ferry waits.
    for (i64 s = 0; s < g_sx_n; s++) {
        T_Node* mn = get_node(g_sx_first + 3*s + 2);
        mn->output_liquor = (s < g_sx_n - 1) ? g_sx_first + 3*(s+1) : raff->id;
        mn->output_sponge = (s > 0)         ? g_sx_first + 3*(s-1) + 1 : g_sx_first + 1;
    }

    // Ferries — timer+move pipes with τ > 0. input = source, output = sink.
    ferry1->ferry_kind = FERRY_LOADED;   ferry1->transfer_length = SX_FERRY_LOADED_TAU;
    ferry1->input = g_sx_first + 1;           ferry1->output = strip->id; // stage 1's sponge tank -> strip

    ferry2->ferry_kind = FERRY_BARREN;   ferry2->transfer_length = SX_FERRY_BARREN_TAU;
    ferry2->input = strip->id;               ferry2->output = g_sx_first + 3*(g_sx_n - 1) + 1; // -> stage N's sponge tank

    ferry3->ferry_kind = FERRY_RECYCLE;  ferry3->transfer_length = SX_FERRY_RECYCLE_TAU;
    ferry3->input = strip->id;               ferry3->output = g_sx_first + 3*(g_sx_feed - 1); // -> stage F's liquor tank
    ferry3->mass.max_tons = SX_RECYCLE_FERRY_CAP;

    strip->input = ferry1->id; // viewer edge: the loaded ferry feeds the strip
    pump->output = g_sx_first; // -> stage 1's liquor tank (its only feeder)

    // The additive source stays unbuilt/unscheduled for now: its step case
    // exists, but nothing consumes g_additives yet.
    
    link_waste(flot, dam);

    link_nodes(flot, belt1);
    link_nodes(belt1, digest);

    link_chems(chem, pipe);
    link_chems(pipe, digest);

    link_waste(digest, pond);

    // PLS pushes straight into stage F's liquor tank (spec §4: processors pull
    // nothing from stores; a delivery wakes the tank's consumer — its mixer).
    link_nodes(digest, pls_belt);
    link_nodes(pls_belt, get_node(g_sx_first + 3 * (g_sx_feed - 1)));

    link_nodes(miner,   truck);
    link_nodes(truck,   crusher);
    link_nodes(crusher, belt);
    link_nodes(belt,    flot);

    // Trace every tick for the viewer app ("-" disables, see sim_trace.h).
    trace_set_name(miner->id,              "Mine");
    trace_set_name(truck->id,              "Haul truck");
    trace_set_name(crusher->id,            "Crusher");
    trace_set_name(belt->id,               "Belt conveyor");
    trace_set_name(flot->id,               "Flotation");
    trace_set_name(dam->id,                "Tailings dam");
    trace_set_name(chem->id,               "Acid supplier");
    trace_set_name(chem->owned_chem_scrum, "Acid S&OP");
    trace_set_name(pipe->id,               "Acid pipe");
    trace_set_name(digest->id,             "Acid digest");
    trace_set_name(pond->id,               "Residue pond");
    trace_set_name(belt1->id,              "Concentrate belt");
    trace_set_name(pls_belt->id,           "PLS belt");
    {
        char sx_name[32];
        for (i64 s = 0; s < g_sx_n; s++) {
            T_ID l = g_sx_first + 3*s, o = l + 1, m = l + 2;
            snprintf(sx_name, sizeof(sx_name), "SX %02lld liq", (long long)(s + 1));
            trace_set_name(l, sx_name);
            snprintf(sx_name, sizeof(sx_name), "SX %02lld spg", (long long)(s + 1));
            trace_set_name(o, sx_name);
            snprintf(sx_name, sizeof(sx_name), "SX %02lld %s", (long long)(s + 1),
                     (s + 1 < g_sx_feed) ? "(scrub)" : "(extract)");
            trace_set_name(m, sx_name);
        }
    }
    trace_set_name(strip->id,  "SX strip");
    trace_set_name(ferry1->id, "Loaded-org ferry");
    trace_set_name(ferry2->id, "Barren-org ferry");
    trace_set_name(ferry3->id, "Off-spec recycle");
    trace_set_name(raff->id,   "Raffinate store");
    trace_set_name(prod->id,   "Product store");
    trace_open(trace_path);

    i64 next_report = 30 * DAY;
    while (g_w.time < g_w.END) {
        g_w.time++;

        // Clean slate of transactions.
        // Transactions are only mid tick.
        clear_transactions();


        i64 next_tick = get_closest_node_tick();
        if (next_tick == g_w.END) {
            if (g_w.END - g_w.time >= 1 * DAY) {
                std::cout << "[engine] stalled: no events scheduled at t = "
                          << g_w.time / DAY << " d\n";
            }

            break;
        }
        g_w.time = next_tick;

        // Experiment hook (§3.5/E2): kill one stage at a set time — checked
        // every event so a sleeping stage still dies on time.
        sx_apply_kill();
        // Which nodes actually get their tick() body run at this time (2 mask words).
        u64 ticked_mask[2] = { 0, 0 };
        for (int i = 0; i < g_node_count; i++)
            if (g_nodes[i].next_tick == g_w.time) ticked_mask[i >> 6] |= 1ull << (i & 63);

        for (int i=0; i<g_node_count; i++) {
            tick(i);
        }

        // On every tick, if in correct state, transfer nodes try to send/receive.
        for (int i=0; i<g_transfer_node_count; i++) {
            transfer(g_transfer_nodes[i]);
        }

        b32 changed = true;
        while (changed) {
            changed = false;
            for (int i = 0; i < g_transaction_count; i++)
                // TODO(Sigull): When finished program check if precedence really isn't necessary.
                // Maybe do it, by resending more again.
                changed |= enact_transaction(i); // If all remaining transactions don't do shit, break.
        }

        // State after everything settled — this is what the viewer sees.
        trace_tick(ticked_mask[0], ticked_mask[1]);

        if (g_csv) sx_csv_daily();

        // TODO(Sigull): This needs to be done better.
        if (g_w.time >= next_report) {
            next_report += 30 * DAY;

            log_report();
        }
    }

    trace_close();

    if (g_csv) fclose(g_csv);

    std::cout << "done at day " << g_w.time / DAY << "\n";
    return 0;
}
