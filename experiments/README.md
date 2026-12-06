# experiments/ — data z experimentů E1–E5

Spustí vše (na běžném stroji ~2 minuty):

```sh
./experiments/run_all.sh
```

Mapování na zadání T8 (detailně `zone3-solvent-extraction.md` §5):

| složka | experiment (zadání) | co v ní je |
| --- | --- | --- |
| `e1_transit/` | E1: doba průchodu materiálu kaskádou; proč závod nelze rychle přizpůsobit poptávce | 2letý defaultní běh; `analysis.txt` = odhad zpoždění křížovou korelací PLS↔produkt + Littleův zákon + naplnění vlaku |
| `e2_kill_stage/` | E2: vyřadit stupeň uprostřed kaskády, šíření výpadku oběma směry | `kill_repair/` (pád den 35, oprava den 65) a `kill_permanent/` (trvalý výpad); per-stupeň stavy v 30denních reportech `console.txt` |
| `e3_purity_stages/` | E3: vyšší požadavek na čistotu → kolik stupňů navíc | sweep `--stages` i `--purity` s recyklací (a, b) a bez recyklace (c, křivka purity(N)); `summary.txt` + `summary.csv` |
| `e4_five_year/` | E4: několik let běhu → růst skladu prvků, o které není zájem | defaultní 5letý běh; `analysis.txt` = roční tabulka růstu raffinátu po prvcích + poměr nechtěno/produkt |
| `e5_rampup/` | E5: náběh závodu z nuly | 1letý běh z prázdných skladů; `analysis.txt` = první on-spec dávka, 30denní okna, trajektorie naplňování |

Každý běh má `manifest.txt` (přesný příkaz, git revize, datum) — všechna data
jsou deterministická (defaultní seed 440), takže každý výsledek lze přehrát.

Formát `data.csv` (viz `simlib_main.cpp`, `DailySampler` a strip):
- **B** záznam = jedna strip dávka: `B, den, tuny, čistota, La,Ce,Pr,Nd,Dy, offspec`
- **D** záznam = denní snímek: `D, den,` PLS `tuny+5 prvků,` produkt `t+5,`
  raffinát `t+5,` kalcin `t+5,` kov `t+5,` magnety `t+5` (kumulativy/sklady)
