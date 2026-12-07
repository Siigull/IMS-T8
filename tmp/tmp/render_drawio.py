#!/usr/bin/env python3
# Renders a drawio file (boxes + edges/waypoints) to PNG for visual inspection,
# and reports vertex overlaps + edge counts.
import sys, re, html
import xml.etree.ElementTree as ET
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch

path, out = sys.argv[1], sys.argv[2]
root = ET.parse(path).getroot()
gm = root.find('.//mxGraphModel')
cells = gm.find('root').findall('mxCell')

def attr(style, k, d=None):
    m = re.search(k + r'=([^;]*)', style)
    return m.group(1) if m else d

verts, edges = {}, []
for c in cells:
    st = c.get('style', '')
    if c.get('vertex') == '1':
        g = c.find('mxGeometry')
        verts[c.get('id')] = dict(
            x=float(g.get('x')), y=float(g.get('y')),
            w=float(g.get('width')), h=float(g.get('height')),
            fill=attr(st, 'fillColor', '#eaf2fb'), stroke=attr(st, 'strokeColor', '#2f5f8f'),
            dashed='dashed=1' in st, font=attr(st, 'fontColor', '#000000'),
            label=html.unescape(c.get('value') or ''))
    elif c.get('edge') == '1':
        g = c.find('mxGeometry')
        pts = [(float(p.get('x')), float(p.get('y'))) for p in g.findall('.//mxPoint')] if g is not None else []
        edges.append(dict(s=c.get('source'), t=c.get('target'), pts=pts,
                          color=attr(st, 'strokeColor', '#555555'),
                          dashed='dashed=1' in st, label=html.unescape(c.get('value') or '')))

minx = min(v['x'] for v in verts.values()); miny = min(v['y'] for v in verts.values())
maxx = max(v['x'] + v['w'] for v in verts.values()); maxy = max(v['y'] + v['h'] for v in verts.values())

fig = plt.figure(figsize=((maxx - minx + 40) / 100, (maxy - miny + 40) / 100), dpi=100)
fig.set_size_inches((maxx - minx + 40) / 100, (maxy - miny + 40) / 100)
ax = fig.add_axes([0, 0, 1, 1])
ax.set_xlim(minx - 20, maxx + 20); ax.set_ylim(maxy + 20, miny - 20)
ax.axis('off')
for v in verts.values():
    ax.add_patch(FancyBboxPatch((v['x'], v['y']), v['w'], v['h'],
                 boxstyle='round,pad=0,rounding_size=6', fc=v['fill'], ec=v['stroke'],
                 lw=1.4, linestyle='--' if v['dashed'] else '-'))
    ax.text(v['x'] + v['w'] / 2, v['y'] + v['h'] / 2, v['label'], ha='center', va='center',
            fontsize=9, color=v['font'], linespacing=1.15)
n_ok = 0
for e in edges:
    if e['s'] in verts and e['t'] in verts:
        n_ok += 1
        s, t = verts[e['s']], verts[e['t']]
        if e['pts']:
            xs = [p[0] for p in e['pts']]; ys = [p[1] for p in e['pts']]
        else:
            xs = [s['x'] + s['w'] / 2, t['x'] + t['w'] / 2]
            ys = [s['y'] + s['h'] / 2, t['y'] + t['h'] / 2]
        ax.plot(xs, ys, color=e['color'], lw=1.1, ls='--' if e['dashed'] else '-')
print(f'edges drawn: {n_ok} / {len(edges)}')
names = list(verts)
for i in range(len(names)):
    for j in range(i + 1, len(names)):
        a, b = verts[names[i]], verts[names[j]]
        ox = min(a['x'] + a['w'], b['x'] + b['w']) - max(a['x'], b['x'])
        oy = min(a['y'] + a['h'], b['y'] + b['h']) - max(a['y'], b['y'])
        if ox > 2 and oy > 2:
            print('OVERLAP:', names[i], '<->', names[j], round(ox, 1), 'x', round(oy, 1))
fig.savefig(out, facecolor='white')
print('wrote', out)
