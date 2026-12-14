"""
edges.py - the scenes' ends in widescreen, laid out by hand.

In widescreen the picture is wider than the arcade's, and at the ends of a scene its margins show columns of the playfields
that are not the scene's (left over from the scene before, or past the end of its map). Each scene's ends are described in
tools/edges/scene_NN.json and drawn by the native renderer (runtime/native/nv_video.c, NvEdge/NvMargin) in the margins only:
the arcade's 320 dots are never touched.

A scene file:

    {
      "scene": 2, "name": "Stage 2, the raft",
      "layers": {                                  playfields 1 (near) and 2 (far)
        "1": {"start": 18, "end": 978},            the x scroll register with the scene's start at the screen's left edge and
        "2": {"start": 20, "end": 596}             its end at the right edge (the camera, E0064, at 0 and at its last value)
      },                                           also "left"/"right": false (that end left alone), "lper"/"rper" (dots
                                                   repeated where nothing is laid out, 32), "by_camera": true (row scroll whose
                                                   rows move with the camera: the register taken as camera + start),
                                                   "shift": {"from": U, "row0": R, "grid": [...]} (a foreground thing at
                                                   the end pushed out to the picture's edge, in widescreen only: the
                                                   playfield from the scene's x U on (dots from its start; 0 at the left
                                                   edge) drawn `margin` dots further right, and the gap left drawn from
                                                   the grid, its first cell at U, cells as below; "align": A rounds
                                                   that push up to a multiple of A, e.g. the period of the planks
                                                   under it, so they still meet: then the gap is that wide),
                                                   "inner": true (its ends may lie inside the arcade's 320, in the
                                                   wide picture only: where a push uncovered them)
      "art": [
        {"layer": 1, "side": "right", "row0": 48,  the playfield's tile rows from row0 down (`grab` says which are on screen)
         "grid": ["0d44/0006 0d45/0006 -- ..",     one string a row, the cells left to right as on screen; for "right" the
                  ...]}                            first is next to the edge, for "left" the last is
      ],
      "custom": {"name": ["0123456789abcdef", ...]}  tiles drawn for it: 8 rows of 8 pens (hex, 0-f), original art only
    }

A cell: "CODE/ATTR" in hex (a tile of the game's and its attributes as the playfield holds them: palette 0-7f, 80/100
priority, 200 flip x, 400 flip y), "#name/ATTR" (a custom tile), "--" (nothing: the playfield below shows), ".." (the edge
repeated, as where nothing is laid out).

Commands (py -I tools/edges.py ...):
    build                                   the scene files into runtime/native/ng_edges_data.c
    render DUMP N [--out F.png] [--scale S] [--layers 12] [--plain]
                                            frame N of a dump (hook_console --headless ... --dump-frames N --dump-dir DUMP
                                            --widescreen W, with HOOK_NV_DUMP=1) drawn as the scene files say: playfields
                                            1 and 2 only, no sprites or HUD (--plain: without the layouts, as the game left
                                            them); lines mark the arcade's screen (grey) and the scene's ends (red)
    grab DUMP N LAYER X0 X1 [ROW0 ROW1]     the playfield's own cells under the picture's x X0..X1 (0 = the wide picture's
                                            left edge), in the grid's syntax, and which rows are on screen
    tiles DUMP N CODE[/ATTR] ... [--out F.png] [--scale S]
                                            tiles (and runs: CODE-CODE) drawn with a palette, labelled, to look through

Nothing made from the ROM is kept: dumps (tiles.bin, the VRAM) go to a scratch folder.
"""
import json
import os
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SPEC_DIR = os.path.join(ROOT, 'tools', 'edges')
OUT_C = os.path.join(ROOT, 'runtime', 'native', 'ng_edges_data.c')
VIS_X0, VIS_Y0, SCREEN_W, SCREEN_H = 80, 8, 320, 240
CELL_CUSTOM, CELL_CLEAR, CELL_REPEAT = 0x8000, 0xFFFE, 0xFFFF


# ---- the scene files ---------------------------------------------------------------------------------------------------

def load_specs():
    specs = {}
    if os.path.isdir(SPEC_DIR):
        for fn in sorted(os.listdir(SPEC_DIR)):
            if fn.endswith('.json'):
                with open(os.path.join(SPEC_DIR, fn), encoding='utf-8') as f:
                    s = json.load(f)
                specs[int(s['scene'])] = s
    return specs


def parse_cell(text, custom_index):
    if text == '--':
        return CELL_CLEAR, 0
    if text == '..':
        return CELL_REPEAT, 0
    code, _, attr = text.partition('/')
    a = int(attr, 16) if attr else 0
    if code.startswith('#'):
        name = code[1:]
        if name not in custom_index:
            raise ValueError('no custom tile %r' % name)
        return CELL_CUSTOM + custom_index[name], a
    return int(code, 16) & 0x7FFF, a


def margin_of(art, custom_index):
    """an "art" entry as (ncols, row0, nrows, cells[col][row])"""
    rows = [r.split() for r in art['grid']]
    ncols = max(len(r) for r in rows) if rows else 0
    cells = [[(CELL_REPEAT, 0)] * len(rows) for _ in range(ncols)]
    for ri, r in enumerate(rows):
        for ci, t in enumerate(r):
            col = ci if art['side'] == 'right' else len(r) - 1 - ci
            cells[col][ri] = parse_cell(t, custom_index)
    return ncols, int(art['row0']), len(rows), cells


def custom_tiles(spec):
    names = list(spec.get('custom', {}).keys())
    pens = []
    for n in names:
        rows = spec['custom'][n]
        if len(rows) != 8 or any(len(r) != 8 for r in rows):
            raise ValueError('custom tile %r: 8 rows of 8 pens' % n)
        pens.append([int(ch, 16) for r in rows for ch in r])
    return {n: i for i, n in enumerate(names)}, pens


def layer_edge(spec, layer):
    """the scene's edge on a playfield: dict with left, right, start, end, lper, rper, by_camera; or None"""
    l = spec.get('layers', {}).get(str(layer))
    if not l:
        return None
    return dict(left=l.get('left', True), right=l.get('right', True), start=int(l['start']), end=int(l['end']),
                lper=int(l.get('lper', 32)), rper=int(l.get('rper', 32)), by_camera=bool(l.get('by_camera', False)),
                shift=l.get('shift'), inner=bool(l.get('inner', False)))


def cmd_build():
    specs = load_specs()
    out = ['/* ng_edges_data.c - made by tools/edges.py from tools/edges/*.json: do not edit (edit those, run `py -I tools/edges.py build`).',
           ' * The scenes\' ends in widescreen: where they are and how their margins are laid out (ng_wide.c, NvEdge). Tile codes',
           ' * name the game\'s tiles; the custom tiles are drawn for this, not taken from the game. */',
           '#include "ng_wide.h"', '#include "nv_video.h"', '#include <stddef.h>', '']
    entries = {}
    for sc, spec in sorted(specs.items()):
        cidx, pens = custom_tiles(spec)
        if pens:
            out.append('static const uint8_t custom_%02d[%d][64] = {' % (sc, len(pens)))
            for name, p in zip(cidx, pens):
                out.append('\t{ %s },   /* %s */' % (', '.join(str(v) for v in p), name))
            out.append('};')
        for art in spec.get('art', []):
            ncols, row0, nrows, cells = margin_of(art, cidx)
            tag = '%02d_%d_%s' % (sc, int(art['layer']), art['side'])
            out.append('static const NvCell cells_%s[%d] = {' % (tag, ncols * nrows))
            for c in range(ncols):
                out.append('\t' + ' '.join('{ 0x%04x, 0x%04x },' % cells[c][r] for r in range(nrows)))
            out.append('};')
            out.append('static const NvMargin margin_%s = { %d, %d, %d, cells_%s, %s };' % (
                tag, ncols, row0, nrows, tag, 'custom_%02d' % sc if pens else 'NULL'))
            entries[(sc, int(art['layer']), art['side'])] = 'margin_' + tag
        for layer in (1, 2):
            e = layer_edge(spec, layer)
            if e and e['shift']:
                ncols, row0, nrows, cells = margin_of(dict(e['shift'], side='right'), cidx)
                tag = '%02d_%d_shift' % (sc, layer)
                out.append('static const NvCell cells_%s[%d] = {' % (tag, ncols * nrows))
                for c in range(ncols):
                    out.append('\t' + ' '.join('{ 0x%04x, 0x%04x },' % cells[c][r] for r in range(nrows)))
                out.append('};')
                out.append('static const NvMargin margin_%s = { %d, %d, %d, cells_%s, %s };' % (
                    tag, ncols, row0, nrows, tag, 'custom_%02d' % sc if pens else 'NULL'))
                entries[(sc, layer, 'shift')] = 'margin_' + tag
        if pens or spec.get('art') or any((sc, l, 'shift') in entries for l in (1, 2)):
            out.append('')
    out.append('const NgSceneEdge ng_scene_edges[NG_SCENES][2] = {')
    for sc in range(15):
        spec = specs.get(sc)
        row = []
        for layer in (1, 2):
            e = layer_edge(spec, layer) if spec else None
            if not e:
                row.append('{ 0 }')
                continue
            lm = entries.get((sc, layer, 'left'))
            rm = entries.get((sc, layer, 'right'))
            sm = entries.get((sc, layer, 'shift'))
            row.append('{ %d, %d, %d, %d, %d, %d, %d, %s, %s, %d, %s, %d, %d }' % (
                e['left'], e['right'], e['start'], e['end'], e['lper'], e['rper'], e['by_camera'],
                '&' + lm if lm else 'NULL', '&' + rm if rm else 'NULL',
                int(e['shift']['from']) if sm else 0, '&' + sm if sm else 'NULL',
                int(e['shift'].get('align', 0)) if sm else 0, int(e['inner'])))
        out.append('\t/* %2d %s */ { %s },' % (sc, (spec or {}).get('name', ''), ', '.join(row)))
    out.append('};')
    with open(OUT_C, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(out) + '\n')
    print('wrote', os.path.relpath(OUT_C, ROOT), '(%d scenes, %d layouts)' % (len(specs), len(entries)))


# ---- a dump ------------------------------------------------------------------------------------------------------------

class Dump:
    def __init__(self, d, n):
        with open(os.path.join(d, 'nv_%d.json' % n)) as f:
            self.meta = json.load(f)
        self.vram = []
        k = 0
        while os.path.exists(os.path.join(d, 'nv_%d_vram%d.bin' % (n, k))):
            self.vram.append(np.fromfile(os.path.join(d, 'nv_%d_vram%d.bin' % (n, k)), dtype='<u2'))
            k += 1
        self.tiles = np.fromfile(os.path.join(d, 'tiles.bin'), dtype=np.uint8).reshape(-1, 8, 8)
        pal = np.fromfile(os.path.join(d, 'pal_%d.bin' % n), dtype='<u2').astype(np.uint32)
        p5 = lambda v: ((v << 3) | (v >> 2)).astype(np.uint8)
        self.rgb = np.stack([p5(pal & 31), p5((pal >> 5) & 31), p5((pal >> 10) & 31)], axis=1)
        self.scene = self.meta['scene']
        ram = np.fromfile(os.path.join(d, 'ram_%d.bin' % n), dtype=np.uint8)
        self.stage1 = bytes(ram[0x0a:0x10]) == b'TSEG11'
        self.camera = self.meta['camera']
        wide = os.path.join(d, 'hook_%d_wide.ppm' % n)
        self.margin = 0
        if os.path.exists(wide):
            with open(wide, 'rb') as f:
                f.readline()
                w = int(f.readline().split()[0])
            self.margin = (w - SCREEN_W) // 2

    def band(self, y):
        for b in self.meta['bands']:
            if b['y0'] <= y < b['y1']:
                return b
        return self.meta['bands'][-1]


def wrap(v, n):
    return v % n


def s16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


# pen roles, as nv_video.c (0 clear; 1 drawn); the priority groups only decide sprites, so drawn or not is all here
FRONT_CLEAR = (0xFFFF, 0x00FF, 0x0001)
BACK_CLEAR = ((0x0001, 0xFF01, 0xFFFF), (0x0000, 0xFF00, 0xFFFE))


def drawn(layer, group, pen):
    k = 1 if layer == 2 else 0
    return not ((FRONT_CLEAR[group] >> pen) & 1) or not ((BACK_CLEAR[k][group] >> pen) & 1)


STAR = {0x0d44, 0x0d45, 0x0d48, 0x0d49, 0x0d4d, 0x0d26, 0x0d51, 0x0d52, 0x0d1a, 0x0d1e, 0x0d22}   # ng_wide_scenery's
DRAWN = {(L, g): np.array([drawn(L, g, p) for p in range(16)]) for L in (1, 2) for g in range(3)}


def row_cells(dump, layer, y):
    """the playfield's geometry on bitmap row y: (ctl, width, cols, base, xscroll, rowscroll, trow, py, bank, vram)"""
    b = dump.band(y)
    vram = dump.vram[b['vram']]
    ctl = b['master'][layer]
    wide = (ctl & 4) != 0
    width, cols = (1024, 128) if wide else (512, 64)
    dx = 2 * layer - 256 if wide else 2 * layer
    ty = wrap(y - wrap(-128 - b['control'][layer][0], 512), 512)
    rowscroll = int(vram[((0xF400 + 0x400 * layer) // 2 + ty) & 0x7FFF]) if ctl & 0x40 else b['control'][layer][2]
    xscroll = wrap(dx - rowscroll, width)
    bank = (b['videocontrol'] >> 7) & 0x180
    return ctl, width, cols, b['base'][layer], xscroll, rowscroll, ty >> 3, ty & 7, bank, vram, b


def edge_for(spec, layer, dump):
    e = layer_edge(spec, layer) if spec else None
    if not e:
        return None
    e = dict(e)
    e['camera'] = dump.camera + e['start']
    return e


def render(dump, specs, layers=(2, 1), plain=False):
    """the playfields (2 then 1) as the renderer draws them: (pw x 240) palette indexes, -1 where nothing"""
    margin = dump.margin
    pw = SCREEN_W + 2 * margin
    out = np.full((SCREEN_H, pw), -1, dtype=np.int32)
    spec = specs.get(dump.scene)
    cidx, cpens = custom_tiles(spec) if spec else ({}, [])
    cpens = [np.array(p, dtype=np.uint8).reshape(8, 8) for p in cpens]
    maps = {}
    if spec and not plain:
        for art in spec.get('art', []):
            maps[(int(art['layer']), art['side'])] = margin_of(art, cidx)
    for layer in layers:
        ed0 = None if plain else edge_for(spec, layer, dump)
        for yy in range(SCREEN_H):
            y = VIS_Y0 + yy
            ctl, width, cols, base, xscroll, rowscroll, trow, py, bank, vram, b = row_cells(dump, layer, y)
            if ctl & 0x10 or not (b['mask'] >> layer) & 1:
                continue
            ed = ed0 if (ed0 and (not (ctl & 0x40) or ed0['by_camera'])) else None
            reg = (ed['camera'] if ed else 0) if ctl & 0x40 else rowscroll
            e0 = s16(ed['start'] - reg) if ed and ed['left'] else -100000
            e1 = SCREEN_W + s16(ed['end'] - reg) if ed and ed['right'] else 100000
            if not (ed and ed['inner'] and margin):
                e0, e1 = min(e0, 0), max(e1, SCREEN_W)
            sf = None
            if ed and ed['shift'] and margin and not plain and not ctl & 0x40:
                sf = margin_of(dict(ed['shift'], side='right'), cidx)
                sfrom = int(ed['shift']['from'])
                al = int(ed['shift'].get('align', 0))
                push = (margin + al - 1) // al * al if al > 1 else margin
            for sx in range(pw):
                bx = sx - margin
                if sf:
                    u = bx + rowscroll - ed['start']
                    if u >= sfrom + push:
                        bx -= push
                    elif u >= sfrom:
                        ncols, row0, nrows, cells = sf
                        col, cpx2, r = (u - sfrom) >> 3, (u - sfrom) & 7, trow - row0
                        if col < ncols and 0 <= r < nrows and cells[col][r][0] < CELL_CLEAR:
                            code, attr = cells[col][r]
                            pens = cpens[code - CELL_CUSTOM] if code >= CELL_CUSTOM else dump.tiles[code & 0x7FFF]
                            pen = int(pens[7 - py if (attr >> 10) & 1 else py][7 - cpx2 if (attr >> 9) & 1 else cpx2])
                            group = 2 if attr & 0x100 else (1 if attr & 0x80 else 0)
                            if DRAWN[(layer, group)][pen]:
                                out[yy, sx] = (((attr & 0x7F) | bank) << 4) + pen
                        continue
                tx = wrap(bx + VIS_X0 - xscroll, width)
                code = attr = None
                cpx = None
                if bx < e0 or bx >= e1:
                    m = maps.get((layer, 'left' if bx < e0 else 'right'))
                    cell = None
                    col = 0
                    if m:
                        ncols, row0, nrows, cells = m
                        phase = (wrap((e1 if bx >= e1 else e0) + VIS_X0 - xscroll, width) + 4) % 8 - 4
                        if bx >= e1:
                            q = phase + (bx - e1)
                            col = q >> 3 if q >= 0 else -1
                        else:
                            q = phase - 1 - (e0 - 1 - bx)
                            col = (-q - 1) // 8 if q < 0 else -1
                        cpx = q % 8
                        r = trow - row0
                        if 0 <= col < ncols and 0 <= r < nrows:
                            cell = cells[col][r]
                    if cell and cell[0] != CELL_REPEAT:
                        if cell[0] == CELL_CLEAR:
                            continue
                        code, attr = cell
                    else:
                        if not (m and col < 0):
                            per_l, per_r = ed['lper'], ed['rper']
                            t = (e0 + (bx - e0) % per_l) if bx < e0 else (e1 - per_r + (bx - e1) % per_r)
                            tx = wrap(t + VIS_X0 - xscroll, width)
                        cpx = None
                if code is None and layer == 1 and margin and dump.scene == 0 and dump.stage1:
                    # (Stage 1's hidden booth, mended as ng_wide_scenery does: the half sign drawn from the planks)
                    pa0 = 112 - 128 - dump.camera
                    if pa0 <= bx < min(pa0 + 24, 0) and not (bx < e0 or bx >= e1):
                        w0 = (2 * (trow * cols + (tx >> 3)) + base) & 0x7FFF
                        if int(vram[w0]) & 0x7FFF in STAR:
                            tx = wrap(pa0 - 4 + (bx - pa0) % 4 + VIS_X0 - xscroll, width)
                if code is None:
                    w0 = (2 * (trow * cols + (tx >> 3)) + base) & 0x7FFF
                    attr = int(vram[(w0 + 1) & 0x7FFF])
                    code = (int(vram[w0]) + ((attr & 0x8000) << 1)) & 0x7FFF
                    cpx = tx & 7
                    pens = dump.tiles[code]
                elif code >= CELL_CUSTOM:
                    pens = cpens[code - CELL_CUSTOM]
                else:
                    pens = dump.tiles[code & 0x7FFF]
                flipx, flipy = (attr >> 9) & 1, (attr >> 10) & 1
                pen = int(pens[7 - py if flipy else py][7 - cpx if flipx else cpx])
                group = 2 if attr & 0x100 else (1 if attr & 0x80 else 0)
                if DRAWN[(layer, group)][pen]:
                    out[yy, sx] = (((attr & 0x7F) | bank) << 4) + pen
    return out


def to_image(dump, idx, scale=2, marks=True, spec=None):
    from PIL import Image, ImageDraw
    rgb = dump.rgb[np.where(idx < 0, 0, idx) & 0x1FFF]
    im = Image.fromarray(rgb.astype(np.uint8), 'RGB')
    im = im.resize((im.width * scale, im.height * scale), Image.NEAREST)
    if marks:
        d = ImageDraw.Draw(im)
        m = dump.margin
        for x in (m, m + SCREEN_W):
            for y in range(0, im.height, 8):
                d.line([(x * scale, y), (x * scale, y + 3)], fill=(160, 160, 160))
        if spec:
            for layer, col in ((1, (255, 40, 40)), (2, (255, 160, 0))):
                e = edge_for(spec, layer, dump)
                if not e:
                    continue
                reg = e['camera']   # (with no row scroll: the register; nearly so with)
                for x in ((s16(e['start'] - reg)) if e['left'] else None, (SCREEN_W + s16(e['end'] - reg)) if e['right'] else None):
                    if x is not None and -m <= x <= SCREEN_W + m:
                        X = (x + m) * scale
                        off = 0 if layer == 1 else 4
                        for y in range(off, im.height, 12):
                            d.line([(X, y), (X, y + 5)], fill=col, width=1)
    return im


def cmd_render(args):
    d, n = args[0], int(args[1])
    out = opt(args, '--out', 'edges_%s.png' % n)
    scale = int(opt(args, '--scale', '2'))
    layers = tuple(int(c) for c in opt(args, '--layers', '21'))
    specs = load_specs()
    dump = Dump(d, n)
    idx = render(dump, specs, layers, plain='--plain' in args)
    to_image(dump, idx, scale, True, specs.get(dump.scene)).save(out)
    print('scene', dump.scene, 'camera', dump.camera, 'margin', dump.margin, '->', out)


def cmd_grab(args):
    d, n, layer, x0, x1 = args[0], int(args[1]), int(args[2]), int(args[3]), int(args[4])
    dump = Dump(d, n)
    m = dump.margin
    rows = {}
    for yy in range(SCREEN_H):
        ctl, width, cols, base, xscroll, rowscroll, trow, py, bank, vram, b = row_cells(dump, layer, VIS_Y0 + yy)
        rows.setdefault(trow, []).append(yy)
    r0 = int(args[5]) if len(args) > 5 else min(rows)
    r1 = int(args[6]) if len(args) > 6 else max(rows)
    print('scene %d camera %d margin %d, playfield %d; screen rows by tile row: %s' % (
        dump.scene, dump.camera, m, layer, ', '.join('%d: y %d-%d' % (r, v[0], v[-1]) for r, v in sorted(rows.items()))))
    for trow in range(r0, r1 + 1):
        ys = rows.get(trow)
        y = VIS_Y0 + (ys[0] if ys else 0)
        ctl, width, cols, base, xscroll, rowscroll, _, py, bank, vram, b = row_cells(dump, layer, y)
        cells = []
        seen = set()
        for sx in range(x0, x1):
            tx = wrap(sx - m + VIS_X0 - xscroll, width)
            c = tx >> 3
            if c in seen:
                continue
            seen.add(c)
            w0 = (2 * (trow * cols + c) + base) & 0x7FFF
            attr = int(vram[(w0 + 1) & 0x7FFF])
            code = (int(vram[w0]) + ((attr & 0x8000) << 1)) & 0x7FFF
            cells.append('%04x/%04x' % (code, attr & 0x7FFF))
        print('row %2d: "%s"' % (trow, ' '.join(cells)))


def cmd_tiles(args):
    from PIL import Image, ImageDraw
    d, n = args[0], int(args[1])
    out = opt(args, '--out', 'tiles.png')
    scale = int(opt(args, '--scale', '4'))
    dump = Dump(d, n)
    bank = (dump.meta['bands'][0]['videocontrol'] >> 7) & 0x180
    items = []
    for a in args[2:]:
        if a.startswith('--') or a in (out, str(scale)):
            continue
        code, _, attr = a.partition('/')
        at = int(attr, 16) if attr else 0
        lo, _, hi = code.partition('-')
        for c in range(int(lo, 16), int(hi or lo, 16) + 1):
            items.append((c, at))
    per = 16
    W, H = per * (8 * scale + 4), ((len(items) + per - 1) // per) * (8 * scale + 14)
    im = Image.new('RGB', (max(W, 1), max(H, 1)), (24, 24, 32))
    d2 = ImageDraw.Draw(im)
    for i, (c, at) in enumerate(items):
        pens = dump.tiles[c]
        if at & 0x200:
            pens = pens[:, ::-1]
        if at & 0x400:
            pens = pens[::-1, :]
        idx = (((at & 0x7F) | bank) << 4) + pens.astype(np.int32)
        rgb = dump.rgb[idx & 0x1FFF].copy()
        rgb[pens == 0] = (255, 0, 255) if True else rgb[pens == 0]
        t = Image.fromarray(rgb.astype(np.uint8), 'RGB').resize((8 * scale, 8 * scale), Image.NEAREST)
        x, y = (i % per) * (8 * scale + 4), (i // per) * (8 * scale + 14)
        im.paste(t, (x, y))
        d2.text((x, y + 8 * scale), '%04x' % c, fill=(220, 220, 220))
    im.save(out)
    print(len(items), 'tiles ->', out, '(pen 0 shown magenta)')


def opt(args, name, default):
    if name in args:
        i = args.index(name)
        if i + 1 < len(args):
            return args[i + 1]
    return default


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        return
    {'build': lambda: cmd_build(), 'render': lambda: cmd_render(a[1:]), 'grab': lambda: cmd_grab(a[1:]),
     'tiles': lambda: cmd_tiles(a[1:])}[a[0]]()


if __name__ == '__main__':
    main()
