#ifndef CONFIG_H
#define CONFIG_H

#include "types.h"

#include <vector>

//////////////////////////////////////////////////////////////////////////////
// Zone-3 layout: each stage is a liquor tank L(i), a sponge tank O(i) and a
// mixer M(i). The mixer is the only processor, and a pass-through: it pulls
// the liquor charge (wip) and one slug's share of the sponge tank (mass) from
// its two tanks, mixes/settles, then pushes the settled results straight to
// the next stores — liquor to L(i+1), sponge to O(i-1). No internal banks:
// the tanks are the buffers. Tanks are indexed 0-based in train order.
//////////////////////////////////////////////////////////////////////////////
constexpr int MAX_STAGES = 160; // priorities P_STAGE_BASE - i stay in signed char

// The zone-3 tanks, heap blobs chain-wired in main(): g_liq[s]/g_spg[s] are
// stage s+1's liquor/sponge tank (the report indexes them). The phases are
// aliases of T_Mass (see the typedef above) — elem + carrier in `waste`.
static std::vector<T_Liquor*> g_liq; // liquor tanks L(i)
static std::vector<T_Sponge*> g_spg; // sponge tanks O(i)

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

class Miner*            g_miner;
class HaulTruck*        g_truck;
class Crusher*          g_crusher;
class Flotation*        g_flot;
class ChemPipe*         g_pipe;
class Digest*           g_digest;
class Conveyor*         g_belt_ore;  // crusher surge -> flotation feed
class Conveyor*         g_belt_conc; // Q_CONC -> digest feed
class Conveyor*         g_belt_pls;  // PLS tank -> stage F liquor tank
class ChemSupplier*     g_chem;
class ChemScrum*        g_scrum;
class ChemDisruption*   g_disrupt;
class OxSupplier*       g_oxsup;     // Zone 4: oxalic-acid stream
class Precip*           g_precip;    // Zone 4: oxalate precipitation
class Calcine*          g_calcine;   // Zone 4: oxide calcination
class ReductFurnace*    g_furnace[6]; // Zone 4: the reduction potline
class AdditiveSupplier* g_addsup;   // Zone 5: imported Dy metal
class AlloyFurnace*     g_alloy;    // Zone 5: VIM melt + strip caster
class MillPress*        g_mill;     // Zone 5: HD + jet mill + press
class SinterFurnace*    g_sinter[2]; // Zone 5: vacuum sinter + anneal
class Machining*        g_mach;     // Zone 5: slicing/grinding/coating
class ScrapLoop*        g_scraploop; // Zone 5: swarf dissolution -> liquor

#endif // CONFIG_H