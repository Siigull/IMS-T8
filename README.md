# IMS-T8 — Rare-earth processing chain

A discrete-event simulation of a rare-earth factory, built on the SIMLIB
library. The simulation is `simlib_main.cpp`.

## What it simulates

This simulation models a rare-earth factory as a chain of processing steps
that turn mined ore into neodymium magnets. Ore arrives from the mine in
irregular amounts and quality, gets crushed and concentrated, is dissolved
in acid, and then flows through a long cascade of mixing stages where the
metals — so chemically similar that no single step can tell them apart —
slowly separate. That cascade is the heart of the plant: solvent circulates
in a closed loop against the liquor flow, the metals load onto it in the
extraction stages and are scrubbed clean in the others, and at the end each
batch is checked against the purity spec — anything below spec is recycled
back into the cascade rather than sold. What passes becomes oxide, then
metal in the reduction furnaces, and finally magnets: the metal is melted
with imported dysprosium and iron, milled into powder, pressed, sintered
and machined, with the cutting waste leached and returned as new liquor,
so the material loop closes.

Around this chain everything is uncertain, but we only model a small part of it.
In our simulation machines break down and need repairs, acid comes weekly by rail 
but the supply sometimes stops for days, dysprosium orders take a month to arrive, 
and every step works only in whole batches with a minimum size, 
so storages between steps fill up and hold back everything upstream. 

## How the model works

As a program, it is a discrete-event simulation built on the SIMLIB
library, with model time in days: every machine, truck, conveyor and
solvent ferry is an independent process that waits for its inputs, runs
for a randomly drawn duration, and pushes its output downstream; when it
cannot act, it rechecks every five minutes rather than being woken. All
randomness — operation lengths, recoveries, yields, failure intervals,
repair times, supply disruptions — flows from a single seeded generator, so
runs are reproducible.

Material is carried in "blobs" that record tons of each metal plus
everything else riding along (rock, acid, solvent, iron), and every
transfer between two stocks is a proportional slice, so element ratios
travel with the material exactly as they do in a real mixed pipeline. The
books are checked at every report — everything ever mined or imported must
still sit in exactly one place, and an imbalance means a bug, not the
model. Conveyors and pipes move mass cell by cell, so even transport takes
real time. Utilization of every machine, level of every store and purity
of every batch are collected as statistics and a daily CSV log.

## Model diagram
```
                           Zone 1/2                             : Zone 3
                                                                :
     MINER──[truck]──┐                                          :
                     ▼                                          :
                  CRUSHER                                       :
                     │     ┌────> scrap/waste (dam)             :
                   [belt]  │                                    :
                     │     │          residue/waste (pond)      :
                     ▼     │                  ▲                 :
                    FLOTATION───[belt]────┐   │                 :
                                          ▼   │                 :
   CHEM_SCRUM───┐                         DIGEST with PLS tank  :
                ▼                         ▲            │        :
               CHEM_SUPPLIER────[pipe]────┘            └─[belt]---->Mixer (Zone 3)
                     ▲                                          :
  CHEM_DISRUPTION────┘                                          :
                                                                :

"""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""

 Zone2 :                        Zone 3                              : Zone 4
       :                                                            : 
       :                ┌──[spg]───┐   ╭────────────╮               :
       :                │          ▼   │ liq + spg  │               :
       :      ┌────────>M(  SX_0   )───│LOADED_FERRY│──>SX_STRIP─┬────>PRECIPITATION
       :      │         ▲          │   ╰────────────╯     │      │  :
       :      │         │          ▼               ┌──────┘      │  :
       :      │       ................             │             │  :
       :      │         ▲          │               │             │  :
       :  [clean liq]   │          ▼    ╭──────────│──────────╮  │  :
       :      │         M(SX_FEED-1)    │inadequate purity liq│  │  :
       :      │         ▲          │    │    RECYCLE_FERRY    │  │  :
       :  SCRUB_PUMP    │       [liq]   ╰──────────│──────────╯  │  :
       :               [spg]       │               │             │  :
       :                │          ▼               │             │  :
  PLS ────────────────> M(SX_FEED+0)<──────────────┘             │  :
       :                ▲          │                             │  :
       :                │          ▼                             │  :
       :                M(SX_FEED+1)                             │  :
       :                ▲          │                             │  :
       :                │       [liq]                            │  :
       :               [spg]       │                             │  :
       :                │          ▼                             │  :
       :              ................                           │  :
       :                ▲          │          ╭────────────╮     │  :
       :                │          ▼          │ liq + spg  │     │  :
       :                M(  SX_N   )<─────────│BARREN_FERRY│─────┘  :
       :                      │               ╰────────────╯        :
       :                      │                                     :
       :  liq => liqour       └────[liq]───>RAFFINATE (waste)       :
       :  spg => sponge                                             :
       :  SX_FEED => at time of writing Index 12                    :
       :  SX_N => at time of writing 32                             :

"""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""

  Zone 3   :                Zone 4                     :  Zone 5
           :                                           :
           :             OX_SUPPLIER                   :
           :                 │                         :
           :            [oxalic acid]                  :
           :                 │                         :
           :                 ▼                         :
 SX_STRIP────[liq]───>PRECIPITATION───>effluent/waste  :
           :                  │                        :
           :                  ▼                        :
           :               CALCINE                     :
           :                │   │                      :
           :           ┌────┘   └────┐                 :
           :           ▼             ▼                 :
           : REDUCT_FURNACE_0 ... REDUCT_FURNACE_N     :
           :     │     │              │     │          :
           :     │     └> slag/waste <┘     │          :
           :     │                          │          :
           :     └──────>metal_ingots<──────┘          :
           :                  │                        :
           :                  └──────────────────────────>ALLOY_FURNACE
           :                                           :
           :  // 3 REDUCT_FURNACE defualt now          :

"""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""""

     Zone 4      :     Zone 5                               
                 :                                          
                 :  ADDITIVE_SUPPLIER                       
                 :          │                               
                 :         [Dy]     ┌───────────SCRAP_LOOP  
                 :          │       │                ▲      
                 :          ▼       ▼                │      
  metal_ingots───────────>ALLOY_FURNACE───[scrap]────┤      
                 :                │                  │      
                 :                ▼                  │      
                 :            MILL_PRESS             │      
                 :              │   │                │      
                 :         ┌────┘   └────┐           │      
                 :         ▼             ▼           │      
                 : SINTER_FURNACE1 SINTER_FURNACE2   │      
                 :   │     │             │      │    │      
                 :   │     └───[scrap]───┘      │    │      
                 :   │            │             │    │      
                 :   │            └──────────────────┤      
                 :   └─────────>blocks<─────────┘    │      
                 :                │                  │      
                 :                ▼                  │      
                 :            MACHINING───[scrap]────┘      
                 :                │                         
                 :                ▼                         
                 :             magnets                      
                 :                                          
                 : There could be more sinter furnaces.     
```

## Building and running

```sh
make simlib_main          # builds the vendored SIMLIB library on first use
./simlib_main             # 5-year run, console report every 30 days
```

Experiment flags:

| Flag | Meaning |
| --- | --- |
| `--stages N` | number of stages in the SX cascade (default 32) |
| `--feed-stage F` | where the PLS enters the cascade (default 13) |
| `--purity P` | didymium purity spec (default 0.995) |
| `--kill-stage #` / `--kill-at d` / `--repair-at d` | take a stage down at day *d*, optionally repair later |
| `--tbf d` / `--ttr h` | stage failure / repair times |
| `--reduct N` | number of reduction furnaces |
| `--red-tbf d` / `--red-ttr d` | reduction-furnace rebuild interval (days) / median rebuild duration (days) |
| `--dy-frac F` | dysprosium target in the alloy |
| `--basket "33,50,4,12,1"` | ore element basket (La, Ce, Pr, Nd, Dy) — fractions or percentages, normalized to sum to 1 |
| `--mach-yield Y` | machining yield |
| `--no-recycle` / `--no-scrap` | switch off the recycle loops |
| `--raff-recycle` / `--raff-thresh X` / `--raff-rate R` | raffinate reflux (E6): pump the pile back to stage F while its didymium fraction ≥ X; deterministic, no RNG impact | off / 0.03 / 4 t/d |
| `--seed s` / `--end d` | RNG seed (default 440) / run length in days (default 1825 = 5 years) |
| `--csv path` | daily experiment log |

The old pre-SIMLIB engine (`main.cpp`, now `old_unused/prev_main.cpp`),
the raylib trace viewer and their support files (`old_unused/`) are kept
for reference; the SVGs and zone docs are study material; the simulation
itself is `simlib_main.cpp`.
