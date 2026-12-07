#!/usr/bin/env python3
# Generates a native draw.io (.drawio) file from the diagram:
#   - node/edge content + styles parsed from tmp/tmp/chain_final.dot
#   - initial positions from `dot -Tjson` (the band layout of the current PDF)
# Every node becomes a real mxCell vertex, every edge an mxCell edge with
# source/target -> fully movable in draw.io with live connectors.
import json, re, html

DOT  = open('/Users/dan/Documents/src/IMS/tmp/tmp/chain_final.dot').read()
LAYS = json.load(open('/Users/dan/Documents/src/IMS/tmp/tmp/layout.json'))

# ---------- parse DOT: node attrs, edges ----------
nodes_attr = {}
for m in re.finditer(r'^\s*(\w+)\s*\[((?:[^\[\]]|\n)*?)\]\s*;', DOT, re.M):
    ident, body = m.group(1), m.group(2)
    attrs = dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', body))
    attrs.update({k: v for k, v in re.findall(r'(\w+)\s*=\s*([\w.]+)\b\s*(?:,|$)', body) if k not in attrs})
    nodes_attr[ident] = attrs

edges = []
for m in re.finditer(r'^\s*(\w+)\s*->\s*(\w+)\s*(?:\[((?:[^\[\]]|\n)*?)\]\s*;)?\s*$', DOT, re.M):
    t, h, body = m.group(1), m.group(2), m.group(3) or ''
    attrs = dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', body))
    attrs.update({k: v for k, v in re.findall(r'(\w+)\s*=\s*([\w.]+)\b\s*(?:,|$)', body) if k not in attrs})
    if 'invis' in attrs.get('style', ''):
        continue
    edges.append((t, h, attrs))

# ---------- parse layout JSON: gvid -> name, bbox ----------
gvid2name, box = {}, {}
for o in LAYS['objects']:
    if 'nodes' in o:            # subgraph (rank=same) container
        continue
    if 'name' not in o:
        continue
    gvid2name[o['_gvid']] = o['name']
    pts = [p for d in o.get('_draw_', []) if d.get('op') in ('P', 'B') for p in d['points']]
    if pts:
        xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
        box[o['name']] = (min(xs), maxx := max(xs), min(ys), max(ys)) if False else (min(xs), max(xs), min(ys), max(ys))

BB_H = max(ys for (_, _, _, ys) in [(b[0], b[1], b[2], b[3]) for b in box.values()])

S = 4/3  # points -> px

def geom(name):
    x0, x1, y0, y1 = box[name]
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    w, h = (x1 - x0) * S, (y1 - y0) * S
    y_drawio = (BB_H - cy) * S - h / 2      # graphviz y-up -> drawio y-down
    return round((cx * S) - w / 2, 1), round(y_drawio, 1), round(w, 1), round(h, 1)

def lbl(s):
    if s is None: return ''
    return html.escape(s.replace('\\n', '\n')).replace('\n', '&lt;br&gt;')

def node_style(a):
    st = ['rounded=1', 'whiteSpace=wrap', 'html=1']
    if a.get('shape') == 'plaintext':
        st = ['rounded=0', 'whiteSpace=wrap', 'html=1']
    if a.get('fillcolor'): st.append(f'fillColor={a["fillcolor"]}')
    if a.get('color'):     st.append(f'strokeColor={a["color"]}')
    if a.get('fontcolor'): st.append(f'fontColor={a["fontcolor"]}')
    if 'dashed' in a.get('style', ''): st.append('dashed=1')
    if a.get('penwidth'): st.append(f'strokeWidth={round(float(a["penwidth"]) * 1.4)}')
    fs = float(a.get('fontsize', 10))
    st.append(f'fontSize={round(fs * S)}')
    if 'Bold' in a.get('fontname', ''): st.append('fontStyle=1')
    return ';'.join(st) + ';'

def edge_style(a):
    st = ['edgeStyle=orthogonalEdgeStyle', 'rounded=1', 'html=1',
          'endArrow=block', 'endFill=1', 'labelBackgroundColor=#ffffff',
          'fontSize=11']
    st.append(f'strokeColor={a.get("color", "#555555")}')
    if 'dashed' in a.get('style', ''): st.append('dashed=1')
    if a.get('fontcolor'): st.append(f'fontColor={a["fontcolor"]}')
    return ';'.join(st) + ';'

cells = []
for name in sorted(box, key=lambda n: (geom(n)[1], geom(n)[0])):
    a = nodes_attr.get(name, {})
    x, y, w, h = geom(name)
    cells.append(
        f'        <mxCell id="{name}" value="{lbl(a.get("label", name))}" '
        f'style="{node_style(a)}" vertex="1" parent="1">'
        f'<mxGeometry x="{x}" y="{y}" width="{w}" height="{h}" as="geometry"/></mxCell>')

for i, (t, hd, a) in enumerate(edges):
    cells.append(
        f'        <mxCell id="e{i}" value="{lbl(a.get("label"))}" '
        f'style="{edge_style(a)}" edge="1" parent="1" source="{t}" target="{hd}">'
        f'<mxGeometry relative="1" as="geometry"/></mxCell>')

xml = f'''<mxfile host="app.diagrams.net" modified="2026-12-07T00:00:00.000Z" agent="generator" version="24.0.0" type="device">
  <diagram id="chain" name="řetězec">
    <mxGraphModel dx="1200" dy="800" grid="1" gridSize="10" guides="1" tooltips="1" connect="1" arrows="1" fold="1" page="1" pageScale="1" pageWidth="1000" pageHeight="1200" math="0" shadow="0">
      <root>
        <mxCell id="0"/>
        <mxCell id="1" parent="0"/>
{chr(10).join(cells)}
      </root>
    </mxGraphModel>
  </diagram>
</mxfile>
'''

out = '/Users/dan/Documents/src/IMS/tmp/diagram_chain.drawio'
open(out, 'w').write(xml)
import xml.etree.ElementTree as ET
ET.fromstring(xml)  # validation
print('OK, wrote', out)
print('vertices:', len(box), ' edges:', len(edges))
print('sanity: dul at', geom('dul')[:2], ' scrap at', geom('scrap')[:2])
