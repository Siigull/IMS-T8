#include "helpers.h"

//////////////////////////////////////////////////////////////////////////////
// Forward decls for the report helpers (defined below, after the classes).
//////////////////////////////////////////////////////////////////////////////
static void print_report(const T_Config& cfg);
static void sx_train_inventory(const T_Config& cfg, double* train, double* product, double* raff);

//////////////////////////////////////////////////////////////////////////////
// Reporter — the old log_report, every 30 days.
//////////////////////////////////////////////////////////////////////////////
class Reporter : public Process {
  public:
    const T_Config& cfg;
    Reporter(const T_Config& c) : cfg(c) { Priority = P_REPORTER; }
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
class DailySampler : public Process {
  public:
    const T_Config& cfg; // experiment knobs (stage/furnace counts)
    FILE* csv;           // optional experiment log (D records)
    DailySampler(const T_Config& c, FILE* csv_) : cfg(c), csv(csv_) { Priority = P_SAMPLER; }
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
        t += g_liq[i]->reo() + g_spg[i]->reo();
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
              g_liq[s]->tons());
        Print("  %-7s%.1f\n", (std::string("sxS") + (s < 9 ? "0" : "") + std::to_string(s + 1)).c_str(),
              g_spg[s]->tons());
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
    double books = T_Mass::all_reo_tons();
    double mined_plus = g_miner->reo_mined + g_addsup->reo_imported;
    if (std::abs(books - mined_plus) > 1e-6 * std::max(1.0, mined_plus)) {
        Print("[assert] REO conservation broken by a mass map "
              "(books %.6f vs mined+imported %.6f)\n", books, mined_plus);
        Abort();
    }
}
