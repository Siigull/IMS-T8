# IMS Doku — Simulační studie (Téma 8)

LaTeX source of the simulation study report
**„Zpracovatelský řetězec kovů vzácných zemin"**
(Elena Elsterová, Daniel Pelánek, FIT VUT v Brně).

The document language is Czech; output is `main.pdf` (17 pages).

## How to build

`pdflatex` is all you need (e.g. from [BasicTeX](https://www.tug.org/mactex/morepackages.html) / MacTeX / TeX Live):

```sh
pdflatex main.tex   # 1st pass — generates .aux, .toc
pdflatex main.tex   # 2nd pass — resolves TOC + citations
```

Run it twice; the first pass leaves the table of contents and `\ref`/`\cite`
labels unresolved. A third pass is only needed if the log still says
`Rerun to get cross-references right` (adding/removing content can shift pages).

If you have `latexmk`:

```sh
latexmk -pdf main.tex
```

Clean build artifacts with:

```sh
rm -f main.aux main.log main.toc main.out main.pdf
```

## Requirements

- `pdflatex` (TeX Live 2020+ / BasicTeX). The document is plain pdfLaTeX —
  no LuaLaTeX/XeLaTeX needed.
- Standard packages from any TeX distribution: `babel-czech`, `lmodern`,
  `geometry`, `hyperref`, `microtype`, `listings`, `xcolor`, `placeins`.
- **Note for BasicTeX users:** `placeins.sty` is *not* part of the BasicTeX
  scheme, so a copy (v2.2 from CTAN) is vendored next to `main.tex` and picked
  up automatically. On a full TeX installation you can delete it and
  `tlmgr install placeins` instead — behavior is identical.
- `lmodern` + `fontenc` (T1) are required by `microtype` font expansion:
  default Computer Modern bitmaps are not scalable and cause
  `pdfTeX error (font expansion)`.

## Repository layout

```
main.tex          # the report (single file, Czech)
placeins.sty      # vendored dependency (see note above)
FIT_logo.pdf      # title-page logo
plots/            # included figures (PDF; SVG are sources)
  diagram_chain.pdf   # conceptual diagram of the 5 process zones
                      # (source: ../../tmp/diagram_chain.dot, graphviz)
  e1_train.pdf        # E1 — cascade inventory over time
  e3_target.pdf       # E3 — purity target vs. production
  e3_purity.pdf       # E3 — purity vs. number of stages
  e4_raffinate.pdf    # E4 — raffinate growth over 5 years
  e5_rampup.pdf       # E5 — cumulative production during ramp-up
```

## Editing notes

- Every `\section` starts on a new page, and every `\subsection` issues a
  `\FloatBarrier` — floats (figures/tables) cannot leak into another section
  (enforced in the preamble by redefining both commands).
- Figures are referenced from `plots/` — keep the `.pdf` versions there.
- Compile twice after editing (see above), otherwise the TOC in `main.pdf`
  will be stale.
