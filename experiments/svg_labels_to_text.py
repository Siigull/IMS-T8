#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Převod drawio SVG exportu na PDF pro dokumentaci (vektorově).

Vstupní SVG (export z app.diagrams.net) nese labely dvakrát: jako
<foreignObject> s HTML (prohlížeče) a jako vnořený PNG obrázek (fallback).
Pro LaTeX potřebujeme PDF; cairosvg HTML ve foreignObject neumí a PNG by
zůstalo rastrované — a navíc by neslo staré texty (HCl, „87–100 t/h",
„stupně 14–32"). Skript proto:

  1. každý (foreignObject + následující image) pár nahradí čistým
     <text>/<tspan> elementem (pozice z image bounding boxu, font a barva
     z HTML stylu),
  2. v labelech opraví známé odchylky od modelu (kyselina, drtič, číslování
     stupňů kaskády),
  3. výsledek uloží a převede cairosvg na PDF.

Použití:  python3 svg_labels_to_text.py <vstup.svg> <vystup.pdf>
"""
import html
import re
import sys

# textové opravy labelů (starý text -> nový text), aplikují se na celé řádky
REPLACEMENTS = [
    ("HCl", "H\u2082SO\u2084"),   # kyselina chlorovodíková -> sírová (model)
    ("87\u2013100", "67\u2013100"),  # drtič: kód má 100/1.5..100/1.0 t/h
    ("stupn\u011b 14\u201332", "stupn\u011b 13\u201332"),  # feed = extrakce
    ("extra\u010dn\u00ed", "extrak\u010dn\u00ed"),  # překlep v drawio labelu
]

# Zónová pozadí: SVG nese velké obdélníky (fill #0050ef, sytá modř) pod
# celými zónami — přebarvujeme na pastelové barvy se tmavým okrajem
# (odpovídá původnímu zónovému labelování z drawio XML).
ZONE_STYLE = {
    "1/2": ("#eaf2fb", "#b8c9dd", "#2f5f8f"),
    "3":   ("#f0eaf8", "#cbb8e0", "#7b4fa6"),
    "4":   ("#fbf3e4", "#e0c9a0", "#b26a00"),
    "5":   ("#eaf6ec", "#a8d0b0", "#2e7d32"),
}
BLUE_FILL = "#0050ef"   # drawio "blue" syté pozadí
BLUE_STROKE = "#001dbc"

FO_RE = re.compile(
    r'<foreignObject[^>]*>.*?</foreignObject>\s*'
    r'<image\s+([^>]*?)/>', re.DOTALL)
IMG_ATTR_RE = re.compile(
    r'x="([\d.-]+)"\s+y="([\d.-]+)"\s+width="([\d.]+)"\s+height="([\d.]+)"')
TEXT_DIV_RE = re.compile(
    r'<div style="display: inline-block; font-size: (\d+)px;[^"]*"[^>]*>'
    r'(.*?)</div></div></div>', re.DOTALL)
COLOR_RE = re.compile(r'color:\s*(#?[0-9a-fA-F]{3,8}|var\([^)]*\))')


def fix_line(line: str) -> str:
    for old, new in REPLACEMENTS:
        line = line.replace(old, new)
    return line


def label_to_text(img_attrs: str, html_blob: str) -> str:
    m = IMG_ATTR_RE.search(img_attrs)
    if not m:
        return ""
    x, y, w, h = float(m.group(1)), float(m.group(2)), float(m.group(3)), float(m.group(4))
    tm = TEXT_DIV_RE.search(html_blob)
    if not tm:
        return ""
    fs = float(tm.group(1))
    raw = tm.group(2)
    cm = COLOR_RE.search(raw)
    color = "#000000"
    if cm:
        c = cm.group(1)
        hexm = re.search(r"#([0-9a-fA-F]{3,8})", c)
        color = ("#" + hexm.group(1)) if hexm else "#000000"
    lines = [html.unescape(t.strip()) for t in re.split(r"<br\s*/?>", raw)]
    lines = [fix_line(re.sub(r"<[^>]+>", "", t)) for t in lines if t.strip()]
    if not lines:
        return ""
    cx, cy = x + w / 2.0, y + h / 2.0
    lh = 1.2 * fs
    n = len(lines)
    tspans = []
    for i, t in enumerate(lines):
        baseline = cy + (i - (n - 1) / 2.0) * lh + 0.35 * fs
        tspans.append(
            f'<tspan x="{cx:.1f}" y="{baseline:.1f}">{html.escape(t)}</tspan>')
    return (f'<text font-family="Helvetica, DejaVu Sans, sans-serif" '
            f'font-size="{fs:.0f}" fill="{color}" text-anchor="middle" '
            f'pointer-events="all">{"".join(tspans)}</text>')


def sanitize_css(svg: str) -> str:
    """cairosvg neumí CSS proměnné ani light-dark(): odstranit deklarace,
    aby platily atributy fill/stroke (ty už jsou přebarvené na pastel)."""
    def var_sub(m):
        hexm = re.search(r"#([0-9a-fA-F]{3,8})", m.group(0))
        return ("#" + hexm.group(1)) if hexm else "#000000"
    svg = re.sub(r"var\([^)]*\)", var_sub, svg)
    svg = svg.replace("color-scheme: light dark", "")
    # inline light-dark() přebíjí atribut fill/stroke — pryč s ním
    svg = re.sub(r"fill:\s*light-dark\([^)]*\);?\s*", "", svg)
    svg = re.sub(r"stroke:\s*light-dark\([^)]*\);?\s*", "", svg)
    svg = svg.replace(' style=""', "")
    return svg


def zone_of(lines):
    """Zóna podle textu labelu ('Zóna 3 - ...'), None pro ostatní labely."""
    for t in lines:
        m = re.search(r"Z\u00f3na\s*(1/2|1\+2|[345])", t)
        if m:
            return m.group(1).replace("+", "/")
    return None


def recolor_zones(svg, labels):
    """Velké modré recty (pozadí zón) -> pastel; bílý text zón -> tmavý.

    `labels` = [(zone_key, cx, cy)] zónových labelů z transformované textové
    vrstvy. Každému velkému modrému rectu přiřadíme zónu podle toho, který
    zónový label leží uvnitř jeho plochy."""
    big = []  # (match, x, y, w, h)
    for m in re.finditer(r'<rect([^>]*/>)', svg):
        attrs = m.group(1)
        if f'fill="{BLUE_FILL}"' not in attrs:
            continue
        g = {k: float(v) for k, v in re.findall(r'(x|y|width|height)="([\d.-]+)"', attrs)}
        if g.get("width", 0) > 300 and g.get("height", 0) > 300:
            big.append((m.group(0), g["x"], g["y"], g["width"], g["height"]))
    for rect_xml, x, y, w, h in big:
        zone = None
        for zk, cx, cy in labels:
            if x <= cx <= x + w and y <= cy <= y + h:
                zone = zk
                break
        if zone is None and labels:  # fallback: nejbližší zónový label
            zone = min(labels, key=lambda L: (L[1] - (x + w / 2)) ** 2
                       + (L[2] - (y + h / 2)) ** 2)[0]
        if zone is None:
            continue
        fill, stroke, _ = ZONE_STYLE[zone]
        new_rect = rect_xml.replace(f'fill="{BLUE_FILL}"', f'fill="{fill}"')
        new_rect = new_rect.replace(f'stroke="{BLUE_STROKE}"', f'stroke="{stroke}"')
        svg = svg.replace(rect_xml, new_rect, 1)
        print(f"  zónové pozadí {zone}: {w:.0f}x{h:.0f} px -> {fill}")
    return svg


def recolor_zone_text(svg, labels):
    """Bílé zónové labely -> tmavá barva zóny (na pastelovém pozadí)."""
    for zk, cx, cy in labels:
        fill, _, dark = ZONE_STYLE[zk]
        # <text ... fill="#ffffff" ...> jehož tspan leží na (cx, cy)
        for m in re.finditer(r'<text ([^>]*)>(.*?)</text>', svg):
            tspans = re.findall(r'<tspan x="([\d.]+)" y="([\d.]+)">', m.group(2))
            if not tspans:
                continue
            if all(abs(float(tx) - cx) < 400 and abs(float(ty) - cy) < 200
                   for tx, ty in tspans):
                head = m.group(1)
                if 'fill="#ffffff"' in head:
                    svg = svg.replace(m.group(0),
                                      m.group(0).replace('fill="#ffffff"',
                                                          f'fill="{dark}"'), 1)
                break
    return svg


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(1)
    src, out_pdf = sys.argv[1], sys.argv[2]
    svg = open(src, encoding="utf-8").read()

    # zónové labely si zapamatujeme (text + pozice) pro přebarvení pozadí
    zone_labels = []

    replaced = [0]

    def sub(m):
        txt = label_to_text(m.group(1), m.group(0))
        if txt:
            replaced[0] += 1
            zk = zone_of(re.findall(r'>([^<]+)</tspan>', txt))
            if zk:
                pos = re.search(r'<tspan x="([\d.]+)" y="([\d.]+)">', txt)
                zone_labels.append((zk, float(pos.group(1)), float(pos.group(2))))
            return txt
        return m.group(0)

    svg2 = FO_RE.sub(sub, svg)
    svg2 = sanitize_css(svg2)
    print(f"nahrazeno labelů: {replaced[0]}")
    if zone_labels:
        svg2 = recolor_zones(svg2, zone_labels)
        svg2 = recolor_zone_text(svg2, zone_labels)
    out_svg = out_pdf.rsplit(".", 1)[0] + ".fixed.svg"
    with open(out_svg, "w", encoding="utf-8") as f:
        f.write(svg2)
    print("SVG uloženo:", out_svg)

    import cairosvg
    cairosvg.svg2pdf(url=out_svg, write_to=out_pdf)
    print("PDF uloženo:", out_pdf)


if __name__ == "__main__":
    main()
