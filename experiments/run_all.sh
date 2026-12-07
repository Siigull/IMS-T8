#!/usr/bin/env bash
# ============================================================================
# run_all.sh — spustí experimenty E1–E6 pro IMS-T8
#
# Každý běh uloží do své složky:
#   manifest.txt  — přesný příkaz, git revize, datum (reprodukovatelnost)
#   console.txt   — kompletní konzolový výstup (30denní reporty + souhrny)
#   data.csv      — denní (D) a dávkové (B) záznamy, pokud běh CSV produkuje
#
# Experimenty podle zadání T8 a zone3-solvent-extraction.md §5.
# Spuštění:  ./experiments/run_all.sh        (z libovolného adresáře)
# ============================================================================
set -euo pipefail
cd "$(dirname "$0")/.."     # kořen repozitáře

BIN=./simlib_main
EXP=experiments

[ -x "$BIN" ] || { echo "chybí $BIN — nejdřív 'make'" >&2; exit 1; }

# Jedna simulace: manifest + konzole (+ CSV, když je v argumentech --csv).
run() {
    local dir="$1"; shift
    mkdir -p "$dir"
    {
        echo "binary:  $BIN"
        echo "command: $BIN $*"
        echo "git:     $(git rev-parse HEAD 2>/dev/null || echo unknown)"
        echo "date:    $(date -Is)"
    } > "$dir/manifest.txt"
    echo "  → $BIN $*"
    local t0=$SECONDS
    $BIN "$@" > "$dir/console.txt" 2>&1
    echo "    hotovo za $((SECONDS - t0)) s" >> "$dir/manifest.txt"
}

echo "== E1: doba průchodu materiálu kaskádou (2 roky, výchozí konfigurace) =="
run "$EXP/e1_transit" --end 730 --csv "$EXP/e1_transit/data.csv"
python3 "$EXP/analyze.py" e1 "$EXP/e1_transit" | tee "$EXP/e1_transit/analysis.txt"

echo
echo "== E2: výpad stupně 16 uprostřed kaskády =="
# Hlavní běh: pád v den 35, oprava v den 65 — reporty v den 30/60/90 ukáží
# stav před, během a po výpadku (šíření oběma směry + zotavení).
run "$EXP/e2_kill_stage/kill_repair" \
    --end 200 --kill-stage 16 --kill-at 35 --repair-at 65 \
    --csv "$EXP/e2_kill_stage/kill_repair/data.csv"
# Doplněk: trvalý výpad — kompletní zastavení vlaku, zahlcení proti proudu.
run "$EXP/e2_kill_stage/kill_permanent" \
    --end 120 --kill-stage 16 --kill-at 35

echo
echo "== E3: čistota produktu vs. počet stupňů =="
# (a) sweep počtu stupňů při fixním cíli 0.995 (recyklace zapnutá)
for N in 24 28 32 36 40 48; do
    run "$EXP/e3_purity_stages/stages_$N" \
        --end 200 --stages "$N" --csv "$EXP/e3_purity_stages/stages_$N/data.csv"
done
# (b) sweep cílové čistoty při fixních 32 stupních (recyklace zapnutá)
for P in 0.990 0.995 0.997 0.998 0.999; do
    run "$EXP/e3_purity_stages/target_$P" \
        --end 200 --purity "$P" --csv "$EXP/e3_purity_stages/target_$P/data.csv"
done
# (c) sweep stupňů BEZ recyklace — křivka purity(N): kolik stupňů potřebuje
#     samotná kaskáda, než dosáhne dané čistoty (off-spec jde rovnou do produktu)
for N in 24 28 32 36 40 48; do
    run "$EXP/e3_purity_stages/norecyc_$N" \
        --end 200 --stages "$N" --no-recycle --csv "$EXP/e3_purity_stages/norecyc_$N/data.csv"
done
# (d) kontrolní běhy: posun vstupního stupně F — čistotu řídí délka vymývací
#     sekce (scrub 1..F-1), nikoli celkový počet stupňů (viz studie, E3)
for F in 8 18; do
    run "$EXP/e3_purity_stages/feedstage$F" \
        --end 200 --stages 32 --no-recycle --feed-stage "$F" \
        --csv "$EXP/e3_purity_stages/feedstage$F/data.csv"
done
# (e) robustnost: opakování konfigurace (a) se seedy 1-3 — odhad rozptylu
#     produkce za 200denní okno mezi běhy
for S in 1 2 3; do
    for N in 32 36 40 48; do
        run "$EXP/e3_purity_stages/seed${S}_n$N" \
            --end 200 --stages "$N" --seed "$S" \
            --csv "$EXP/e3_purity_stages/seed${S}_n$N/data.csv"
    done
done
python3 "$EXP/analyze.py" e3 "$EXP/e3_purity_stages" | tee "$EXP/e3_purity_stages/summary.txt"

echo
echo "== E4: pětiletní běh — růst skladu prvků, o které není zájem =="
run "$EXP/e4_five_year" --end 1825 --csv "$EXP/e4_five_year/data.csv"

echo
echo "== E5: náběh závodu z nuly (výchozí prázdné sklady, 1 rok) =="
run "$EXP/e5_rampup" --end 365 --csv "$EXP/e5_rampup/data.csv"
python3 "$EXP/analyze.py" e5 "$EXP/e5_rampup" | tee "$EXP/e5_rampup/analysis.txt"

echo

echo "== E6: recyklace rafinátu — reflux zpět na vstup kaskády =="
# Hypotéza z E4: ~65 % vstupního Pr+Nd končí v rafinátu; dá se to levně
# vrátit? Pumpa vrací rafinát na stupeň 13 (vstup PLS), dokud hromada
# nese dost didymia (prahová frakce). Sweep rychlosti čerpání + nižší
# práh + 5leté srovnání. Negativní výsledek: reflux jedním vlakem
# záchyt nezvýší (rafinát je v rovnováze s profilem kaskády).
run "$EXP/e6_raff_recycle/baseline"  --end 730 --csv "$EXP/e6_raff_recycle/baseline/data.csv"
for R in 4 8 16 32; do
    run "$EXP/e6_raff_recycle/rate_$R" --end 730 --raff-recycle \
        --raff-rate "$R" --csv "$EXP/e6_raff_recycle/rate_$R/data.csv"
done
run "$EXP/e6_raff_recycle/rate_32_lo" --end 730 --raff-recycle --raff-rate 32 \
    --raff-thresh 0.005 --csv "$EXP/e6_raff_recycle/rate_32_lo/data.csv"
run "$EXP/e6_raff_recycle/five_year_base" --end 1825 --csv "$EXP/e6_raff_recycle/five_year_base/data.csv"
run "$EXP/e6_raff_recycle/five_year_r4"  --end 1825 --raff-recycle --raff-rate 4 \
    --csv "$EXP/e6_raff_recycle/five_year_r4/data.csv"
python3 "$EXP/analyze.py" e6 "$EXP/e6_raff_recycle" | tee "$EXP/e6_raff_recycle/summary.txt"

echo
echo "Hotovo. Výstupy: $EXP/e{1,2,3,4,5,6}*"
