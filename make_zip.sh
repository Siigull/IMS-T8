#!/usr/bin/env bash
# ============================================================================
# make_zip.sh — sestaví odevzdávací archiv projektu IMS-T8.
#
# Vytvoří dist/08_xelstee00_xpeland00.zip obsahující POUZE to, co se odevzdává:
#   simlib_main.cpp   — zdrojový kód modelu
#   Makefile          — 'make' přeloží, 'make run' spustí (podmínky zadání)
#   README.md         — stručný návod ke spuštění + tabulka přepínačů
#   dokumentace.pdf   — simulační studie (doku/ims_doku/main.pdf, přejmenováno)
#   experiments/      — data + manifesty + skripty experimentů E1–E5
#   simlib/           — přiložená knihovna SIMLIB 3.10 (BEZ build artefaktů!)
#   zone1..zone5 .md  — parametrika zón; dokumentace je na ně odkazuje
#
# NEZAPOMENOUT (řeší tento skript):
#   * v simlib/src NESMÍ zůstat .o/.a/.so artefakty z macOS — na merlinovi by
#     je 'make' použil a linknutí Mach-O archivu do Linux binárky selže (0 bodů).
#     Proto se artefakty vynechávají a na merlinovi se SIMLIB přeloží znovu.
#   * žádné .DS_Store / __MACOSX / ._* / binárky / tmp / old_unused / .git
#   * jméno archivu: YY_xlogin_zástupce_xlogin_druhý.zip (dle zadání)
#
# Použití:  ./make_zip.sh [--no-verify] [--name 08_login1_login2]
# ============================================================================
set -euo pipefail

# ---------------------------------------------------------------- nastavení
TOPIC_NO="08"           # číslo okruhu: T8 -> 08 (zadání: YY_xlogin1_xlogin2.zip)
LOGIN_REP="xelstee00"   # login ZÁSTUPCE týmu (ten odevzdává ve WISu) — MUSÍ být první!
LOGIN_2="xpeland00"     # login druhého řešitele
ARCHIVE_NAME="${TOPIC_NO}_${LOGIN_REP}_${LOGIN_2}.zip"

ROOT="$(cd "$(dirname "$0")" && pwd)"
PDF_SRC="doku/ims_doku/main.pdf"   # zdrojové PDF studie v repozitáři
PDF_NAME="dokumentace.pdf"         # jméno v archivu (root)
INCLUDE_ZONE_DOCS=1                # PDF cituje 'zone1–zone5' — přibalit
VERIFY=1                           # 1 = čistý build + 'make run' na zkopírovaném stromu

while [ $# -gt 0 ]; do
    case "$1" in
        --no-verify) VERIFY=0 ;;
        --name)      ARCHIVE_NAME="$2"; shift ;;
        *) echo "neznámá volba: $1" >&2; exit 1 ;;
    esac
    shift
done

command -v zip   >/dev/null || { echo "chybí: zip"   >&2; exit 1; }
command -v unzip >/dev/null || { echo "chybí: unzip" >&2; exit 1; }

# ---------------------------------------------------------------- kontroly
[ -f "$ROOT/simlib_main.cpp" ] || { echo "chybí simlib_main.cpp" >&2; exit 1; }
[ -f "$ROOT/Makefile"        ] || { echo "chybí Makefile"        >&2; exit 1; }
[ -f "$ROOT/README.md"       ] || { echo "chybí README.md"       >&2; exit 1; }
[ -d "$ROOT/experiments"     ] || { echo "chybí experiments/"    >&2; exit 1; }
[ -d "$ROOT/simlib/src"      ] || { echo "chybí simlib/"         >&2; exit 1; }
[ -f "$ROOT/$PDF_SRC"        ] || { echo "chybí $PDF_SRC — nejdřív přeložte dokumentaci" >&2; exit 1; }

# PDF starší než .tex? (zapomenutý překlad dokumentace)
TEX="${ROOT}/doku/ims_doku/main.tex"
if [ -f "$TEX" ] && [ "$TEX" -nt "$ROOT/$PDF_SRC" ]; then
    echo "VAROVÁNÍ: main.pdf je starší než main.tex — dokumentace není přeložená?" >&2
fi

STAGE="$(mktemp -d /tmp/ims-submit.XXXXXX)"
OUT_DIR="$ROOT/dist"
OUT="$OUT_DIR/$ARCHIVE_NAME"
mkdir -p "$OUT_DIR"
trap 'rm -rf "$STAGE"' EXIT

echo "==> Staging -> $STAGE"

# ---- jádro odevzdání -------------------------------------------------------
cp "$ROOT/simlib_main.cpp" "$ROOT/Makefile" "$ROOT/README.md" "$STAGE/"
cp "$ROOT/$PDF_SRC" "$STAGE/$PDF_NAME"
cp -R "$ROOT/experiments" "$STAGE/experiments"
cp -R "$ROOT/simlib"      "$STAGE/simlib"

if [ "$INCLUDE_ZONE_DOCS" = 1 ]; then
    # dokumentace se na ně odkazuje ("soubory zone1–zone5 v repozitáři projektu")
    found=0
    for f in "$ROOT"/zone*-*.md; do
        [ -f "$f" ] && { cp "$f" "$STAGE/"; found=1; }
    done
    [ "$found" = 1 ] || echo "VAROVÁNÍ: zone*-*.md nenalezeny" >&2
fi

# ---- úklid stagingu --------------------------------------------------------
echo "==> Čištění build artefaktů a junku"
( cd "$STAGE" &&
  rm -f  simlib/src/*.o simlib/src/*.a simlib/src/*.so \
         simlib/src/simlib.nm simlib/src/dep simlib/src/generr \
         simlib/src/_test_.output* simlib/src/00-cppcheck-log* &&
  find . -name ".DS_Store"  -delete &&
  find . -name "._*"        -delete &&
  find . -name "__pycache__" -type d -prune -exec rm -rf {} + &&
  true )

# ------------------------------------------------------------------ kontrola
if [ "$VERIFY" = 1 ]; then
    echo "==> Kontrola: čistý build (make) + make run na staging kopii"
    make -C "$STAGE" >/dev/null
    ( cd "$STAGE" && make run >/dev/null )
    echo "    build i run OK"
    # po kontrole zase uklidit — do archivu žádné artefakty!
    ( cd "$STAGE" &&
      rm -f simlib_main simlib/src/*.o simlib/src/*.a simlib/src/*.so \
            simlib/src/simlib.nm simlib/src/dep simlib/src/generr \
            simlib/src/_test_.output* simlib/src/00-cppcheck-log* &&
      true )
fi

# --------------------------------------------------------------------- zip
echo "==> Zip -> $OUT"
rm -f "$OUT"
# COPYFILE_DISABLE: žádné AppleDouble ._ soubory; -X: žádné extra atributy;
# -9: max komprese (velikost pro WIS upload)
( cd "$STAGE" && COPYFILE_DISABLE=1 zip -r -X -9 -q "$OUT" . )

# -------------------------------------------------------------- ověření zipu
echo "==> Ověření archivu"
unzip -t "$OUT" >/dev/null && echo "    unzip -t OK"
LISTING=$(unzip -l "$OUT")   # pozor: grep -q na pipe by pod pipefail zabíjel unzip SIGPIPEm
n=$(printf '%s\n' "$LISTING" | tail -1 | awk '{print $2}')
echo "    souborů v archivu: $n"
if printf '%s\n' "$LISTING" | grep -E "\.o$|\.a$|\.so$|\.DS_Store|__MACOSX|src/dep$|src/generr$"; then
    echo "CHYBA: v archivu zůstal junk/artefakt!" >&2
    exit 1
fi
for must in dokumentace.pdf Makefile simlib_main.cpp README.md; do
    if ! printf '%s\n' "$LISTING" | grep -qE "(^| )${must}( |$)"; then
        echo "CHYBA: v archivu chybí $must!" >&2
        exit 1
    fi
done
# simulovaný rozbal na merlinovi: rozbal do čistého adresáře a zkus make
if [ "$VERIFY" = 1 ]; then
    CHECK="$(mktemp -d /tmp/ims-unzip-check.XXXXXX)"
    trap 'rm -rf "$STAGE" "$CHECK"' EXIT
    unzip -q "$OUT" -d "$CHECK"
    ( cd "$CHECK" && make >/dev/null && echo "    rozbaleno+přeloženo OK (čistý unzip)" )
fi

echo
echo "HOTOVO: $OUT ($(du -h "$OUT" | cut -f1))"
echo "Obsah (top-level):"
printf '%s\n' "$LISTING" | awk '{print $4}' | grep -v "^$" | grep -v "/" | sed 's/^/    /'
echo "    + experiments/, simlib/, zone*.md"
echo
echo "Odevzdává zástupce týmu (${LOGIN_REP}) — jméno archivu: ${ARCHIVE_NAME}"
