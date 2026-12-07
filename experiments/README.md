# experiments/ — data z experimentů E1–E6

Spustí vše (na běžném stroji ~4 minuty):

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
| `e6_raff_recycle/` | E6 (navíc k zadání, navazuje na E4): recyklace rafinátu — dá se poměr ~16:1 srazit levně? | `baseline/` (bez refluxu), `rate_4/8/16/32/` (sweep rychlosti čerpání), `rate_32_lo/` (nízký práh 0,5 %), `five_year_base/` + `five_year_r4/` (5leté srovnání); `summary.txt` + `summary.csv` |

Každý běh má `manifest.txt` (přesný příkaz, git revize, datum) — všechna data
jsou deterministická (defaultní seed 440), takže každý výsledek lze přehrát.

Formát `data.csv` (viz `simlib_main.cpp`, `DailySampler` a strip):
- **B** záznam = jedna strip dávka: `B, den, tuny, čistota, La,Ce,Pr,Nd,Dy, offspec`
- **D** záznam = denní snímek: `D, den,` PLS `tuny+5 prvků,` produkt `t+5,`
  raffinát `t+5,` kalcin `t+5,` kov `t+5,` magnety `t+5` (kumulativy/sklady)

Pomocné skripty: `analyze.py` (souhrny E1/E3/E4/E5/E6; `run_all.sh` ho volá
pro E1/E3/E5/E6, E4 ručně: `python3 analyze.py e4 e4_five_year`),
`plots.py` (SVG grafy, čistý Python) a `plots_pdf.py` (PDF grafy pro LaTeX
studii, vyžaduje matplotlib), `svg_labels_to_text.py` (převod draw.io diagramu
na text).
