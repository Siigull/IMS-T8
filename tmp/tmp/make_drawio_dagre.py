#!/usr/bin/env python3
# Generates tmp/diagram_chain.drawio from:
#   - content/styles: chain_final.dot (edge regex FIXED: bracket-less edges kept)
#   - node positions AND edge routes: dagre render of unsteered diagram_chain.d2
# Every edge carries dagre's real polyline as waypoints (curved=1), so exports
# contain all edges and the picture matches the dagre render.
import json, re, html, base64, subprocess

TMP = '/Users/dan/Documents/src/IMS/tmp/tmp'
DOT = open(f'{TMP}/chain_final.dot').read()

subprocess.run(['d2', f'{TMP}/../diagram_chain.d2', f'{TMP}/dagre.svg'], check=True)
svg = open(f'{TMP}/dagre.svg').read()

# ---------- dagre node boxes ----------
box = {}
for m in re.finditer(r'<g class="([^"]+)"><g class="shape"><rect x="([-\d.]+)" y="([-\d.]+)" width="([-\d.]+)" height="([-\d.]+)"', svg):
    name = base64.b64decode(m.group(1)).decode()
    box[name] = tuple(map(float, m.group(2, 3, 4, 5)))

# ---------- dagre edge routes ----------
def flatten_path(d):
    toks = re.findall(r'([MLCQZz])\s*((?:[-\d.,eE\s]*))', d)
    pts, cur = [], None
    for op, args in toks:
        nums = [float(v) for v in re.findall(r'-?\d+(?:\.\d+)?(?:e[-+]?\d+)?', args)]
        if op == 'M':
            cur = (nums[0], nums[1]); pts.append(cur)
        elif op == 'L':
            for i in range(0, len(nums), 2):
                cur = (nums[i], nums[i + 1]); pts.append(cur)
        elif op == 'C':
            x0, y0 = cur
            for i in range(0, len(nums), 6):
                x1, y1, x2, y2, x3, y3 = nums[i:i + 6]
                for k in range(1, 9):
                    t = k / 8
                    mt = 1 - t
                    px = mt**3*x0 + 3*mt*mt*t*x1 + 3*mt*t*t*x2 + t**3*x3
                    py = mt**3*y0 + 3*mt*mt*t*y1 + 3*mt*t*t*x2*0 + 3*mt*t*t*y2 + t**3*y3
                    py = mt**3*y0 + 3*mt*mt*t*y1 + 3*mt*t*t*y2 + t**3*y3
                    pts.append((px, py))
                x0, y0 = x3, y3; cur = (x3, y3)
        elif op == 'Q':
            x0, y0 = cur
            for i in range(0, len(nums), 4):
                x1, y1, x2, y2 = nums[i:i + 4]
                for k in range(1, 9):
                    t = k / 8; mt = 1 - t
                    pts.append((mt*mt*x0 + 2*mt*t*x1 + t*t*x2, mt*mt*y0 + 2*mt*t*y1 + t*t*y2))
                x0, y0 = x2, y2; cur = (x2, y2)
    return pts

def decimate(pts, mind=12):
    out = [pts[0]]
    for p in pts[1:]:
        if ((p[0] - out[-1][0])**2 + (p[1] - out[-1][1])**2) ** 0.5 >= mind:
            out.append(p)
    if out[-1] != pts[-1]:
        out.append(pts[-1])
    return out

routes = {}
for m in re.finditer(r'<g class="([^"]+)">(.*?)</g>', svg, re.S):
    try:
        dec = html.unescape(base64.b64decode(m.group(1)).decode())
    except Exception:
        continue
    pm = re.search(r'<path d="([^"]+)"', m.group(2))
    if '->' not in dec or not pm:
        continue
    tail, head = re.match(r'\((\w+) -> (\w+)\)', dec).groups()
    routes[(tail, head)] = decimate(flatten_path(pm.group(1)))
print('dagre routes:', len(routes))

# ---------- DOT content (edge regex fixed: ';' outside optional group) ----------
nodes_attr = {}
for m in re.finditer(r'^\s*(\w+)\s*\[((?:[^\[\]]|\n)*?)\]\s*;', DOT, re.M):
    ident, body = m.group(1), m.group(2)
    attrs = dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', body))
    attrs.update({k: v for k, v in re.findall(r'(\w+)\s*=\s*([\w.]+)\b\s*(?:,|$)', body) if k not in attrs})
    nodes_attr[ident] = attrs

edges = []
for m in re.finditer(r'^\s*(\w+)\s*->\s*(\w+)\s*(?:\[((?:[^\[\]]|\n)*?)\])?\s*;\s*$', DOT, re.M):
    t, h, body = m.group(1), m.group(2), m.group(3) or ''
    attrs = dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', body))
    attrs.update({k: v for k, v in re.findall(r'(\w+)\s*=\s*([\w.]+)\b\s*(?:,|$)', body) if k not in attrs})
    if 'invis' in attrs.get('style', ''):
        continue
    edges.append((t, h, attrs))
print('dot edges:', len(edges))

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
    st.append(f'fontSize={round(float(a.get("fontsize", 10)) * 4 / 3)}')
    if 'Bold' in a.get('fontname', ''): st.append('fontStyle=1')
    return ';'.join(st) + ';'

def edge_style(a):
    st = ['curved=1', 'html=1', 'endArrow=block', 'endFill=1',
          'labelBackgroundColor=#ffffff', 'fontSize=11']
    st.append(f'strokeColor={a.get("color", "#555555")}')
    if 'dashed' in a.get('style', ''): st.append('dashed=1')
    if a.get('fontcolor'): st.append(f'fontColor={a["fontcolor"]}')
    return ';'.join(st) + ';'

cells = []
for name in sorted(box, key=lambda n: (box[n][1], box[n][0])):
    a = nodes_attr.get(name, {})
    x, y, w, h = box[name]
    cells.append(
        f'        <mxCell id="{name}" value="{lbl(a.get("label", name))}" '
        f'style="{node_style(a)}" vertex="1" parent="1">'
        f'<mxGeometry x="{round(x,1)}" y="{round(y,1)}" width="{round(w,1)}" height="{round(h,1)}" as="geometry"/></mxCell>')

n_wp = 0
for i, (t, hd, a) in enumerate(edges):
    wp = routes.get((t, hd))
    geo = '<mxGeometry relative="1" as="geometry"/>'
    if wp and len(wp) > 2:
        n_wp += 1
        inner = ''.join(f'<mxPoint x="{round(px,1)}" y="{round(py,1)}"/>' for px, py in wp[1:-1])
        geo = f'<mxGeometry relative="1" as="geometry"><Array as="points">{inner}</Array></mxGeometry>'
    cells.append(
        f'        <mxCell id="e{i}" value="{lbl(a.get("label"))}" '
        f'style="{edge_style(a)}" edge="1" parent="1" source="{t}" target="{hd}">{geo}</mxCell>')
print('edges with dagre waypoints:', n_wp)

xml = f'''<mxfile host="app.diagrams.net" agent="generator" version="24.0.0" type="device">
  <diagram id="chain" name="řetězec">
    <mxGraphModel dx="1200" dy="800" grid="1" gridSize="10" guides="1" tooltips="1" connect="1" arrows="1" fold="1" page="1" pageScale="1" pageWidth="1800" pageHeight="4150" math="0" shadow="0">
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
ET.fromstring(xml)
print('OK, wrote', out)
