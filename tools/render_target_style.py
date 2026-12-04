#!/usr/bin/env python3
# 模块图目标风格渲染器（单一事实来源，勿复制粘贴派生）。
# 规格与规则记录：docs/模块图目标风格规格.md（本脚本是该规格的可执行参照）。
# 用法：render_target_style.py <elk-json> <ours-layout.json> <输出.svg> [标题后缀]
#   输入 JSON 来自 ELK 集成 spike（artifacts/elk-quality/，已 gitignore，可由
#   ElkLayoutEngine 或 artifacts 内 node 脚本对真实工程再生）。
# 规格常量居顶；断言 A1-A10 用绘制时数据校验，失败退出非零。
# 放置顺序：毫米线几何(ELK) → 方块 → 条避障放置(障碍含毫米线段) → IO 线。
import json, html, math, sys
from collections import defaultdict

# ============ 规格常量（唯一的几何事实来源） ============
BAR_LEN, BAR_T = 28.0, 8.0      # IO 总线条长/厚
SQ_HALF, SQ_SIZE = 3.0, 6.0     # 端口方块：中心=块缘外3px（内缘贴边框），外缘=块缘外6px
CORNER_R, LINE_W = 11.0, 1.7
ML, MT, MR, MB = 90.0, 130.0, 90.0, 90.0
GAPS_PREF = (60.0, 44.0, 32.0, 20.0, 72.0, 84.0)   # 条近缘距块面首选档
GAP_MIN  = 20.0   # 条近缘距块面最小距离（方块0-6 + 箭头7 + 余量 → 线/箭头/端点可辨）
TITLE_H  = 24.0   # 模块标题带高（块顶向上文字区；条/线/方块尽量避开）
GAPS = tuple(list(GAPS_PREF) + [float(g) for g in range(22, 91, 2) if g not in GAPS_PREF])
assert min(GAPS) >= GAP_MIN
DAS  = (0.0, -10.0, 10.0, -20.0, 20.0, -30.0, 30.0, -40.0, 40.0, -50.0, 50.0, -60.0, 60.0)  # 沿面错位候选
BLUE_C, GREEN_C = '#3b82d0', '#3fa455'
SQ_FILL, SQ_STROKE = '#7477d6', '#3d4b78'
PALETTE = ['#d2691e', '#c99a2e', '#b5533c', '#8a63c9', '#3f9d8f', '#6f8f3f', '#c05a9a', '#4a7ab5', '#b05a9a']
# =======================================================

RAW_ARGV = sys.argv[1:]
TITLE_INSIDE = '--title-inside' in RAW_ARGV
ARGV = [argument for argument in RAW_ARGV if argument != '--title-inside']
if TITLE_INSIDE:
    TITLE_H = 0.0
elk_path, ours_path, out_path = ARGV[0], ARGV[1], ARGV[2]
suffix = ARGV[3] if len(ARGV) > 3 else ''
elk = json.load(open(elk_path)); ours = json.load(open(ours_path))
TITLE = ours.get('top') or 'PRJ_TOP'
name_by_index = {str(n['index']): n['module'] for n in ours['nodes']}
SHORT = lambda s: s.replace('PRJ_TOP_', '').replace('DUT_TOP_', '')

blocks = {int(c['id']): {'x': c['x'], 'y': c['y'], 'w': c['width'], 'h': c['height'],
                         'name': SHORT(name_by_index[c['id']]),
                         'avoid': tuple(c.get('avoid', ()))} for c in elk['children']}
bundles = [b for b in ours['bundles'] if b['kind'] != 3
           and (b['from'] < 0 or b['from'] in blocks) and (b['to'] < 0 or b['to'] in blocks)]
kind0 = [b for b in bundles if b['kind'] == 0]
elk_paths = {}
for e in elk['edges']:
    pts = []
    for s in e['sections']:
        if not pts or pts[-1] != (s['startPoint']['x'], s['startPoint']['y']):
            pts.append((s['startPoint']['x'], s['startPoint']['y']))
        for b in s.get('bendPoints', []):
            pts.append((b['x'], b['y']))
        pts.append((s['endPoint']['x'], s['endPoint']['y']))
    elk_paths[e['id']] = pts

minX = min(b['x'] for b in blocks.values()); minY = min(b['y'] for b in blocks.values())
maxX = max(b['x']+b['w'] for b in blocks.values()); maxY = max(b['y']+b['h'] for b in blocks.values())
cx1, cy1, cx2, cy2 = minX-ML, minY-MT, maxX+MR, maxY+MB   # 仅用于就近侧判定

def title_band(blk):
    tw = min(blk['w']-8.0, max(24.0, len(blk['name'])*8.0+6.0))
    return (blk['x']+blk['w']/2-tw/2, blk['y']-TITLE_H, tw, TITLE_H)
TITLE_BANDS = [] if TITLE_INSIDE else [title_band(b) for b in blocks.values()]

def nearest_side(b):
    cx, cy = b['x']+b['w']/2, b['y']+b['h']/2
    d = {'Left': cx-cx1, 'Top': cy-cy1, 'Right': cx2-cx, 'Bottom': cy2-cy}
    return min(d, key=lambda k: (d[k], ['Left','Top','Right','Bottom'].index(k)))

def face_of(blk, p):
    x, y = p
    d = {'W': abs(x-blk['x']), 'E': abs(x-(blk['x']+blk['w'])),
         'N': abs(y-blk['y']), 'S': abs(y-(blk['y']+blk['h']))}
    return min(d, key=d.get)

def sq_on_face(blk, face, along):
    if face == 'W': return (blk['x']-SQ_HALF, along)
    if face == 'E': return (blk['x']+blk['w']+SQ_HALF, along)
    if face == 'N': return (along, blk['y']-SQ_HALF)
    return (along, blk['y']+blk['h']+SQ_HALF)

def sq_outer(c, face):
    if face == 'W': return (c[0]-SQ_HALF, c[1])
    if face == 'E': return (c[0]+SQ_HALF, c[1])
    if face == 'N': return (c[0], c[1]-SQ_HALF)
    return (c[0], c[1]+SQ_HALF)

def rects_hit(a, b, pad=0.0):
    return (a[0]-pad < b[0]+b[2]+pad and a[0]+a[2]+pad > b[0] and
            a[1]-pad < b[1]+b[3]+pad and a[1]+a[3]+pad > b[1])

def seg_rect(p1, p2, w=1.6):
    return (min(p1[0], p2[0])-w/2, min(p1[1], p2[1])-w/2,
            abs(p2[0]-p1[0])+w, abs(p2[1]-p1[1])+w)

def bar_rect(hor, sgn, face, along, g):
    near = face + sgn*g
    if hor:
        return (along-14, near-BAR_T if sgn < 0 else near, BAR_LEN, BAR_T)
    return (near-BAR_T if sgn < 0 else near, along-14, BAR_T, BAR_LEN)

def cleanup(points, min_seg=0.8):
    # 只去掉端点处的重合点，不能吞掉合法的短引出段（OGDF A12 为 6px）。
    pts = [tuple(p) for p in points]
    while len(pts) >= 3 and math.hypot(pts[-2][0]-pts[-1][0], pts[-2][1]-pts[-1][1]) < min_seg:
        del pts[-2]
    while len(pts) >= 3 and math.hypot(pts[0][0]-pts[1][0], pts[0][1]-pts[1][1]) < min_seg:
        del pts[1]
    return pts

mod_inputs = defaultdict(list); mod_outputs = defaultdict(list)
for b in bundles:
    if b['kind'] == 1: mod_inputs[b['to']].append(b)
    elif b['kind'] == 2: mod_outputs[b['from']].append(b)

alloc = {}
for idx in sorted(blocks):
    blk = blocks[idx]
    side = nearest_side(blk)
    side_len = blk['w'] if side in ('Top','Bottom') else blk['h']
    for dirn, lst in (('in', mod_inputs.get(idx, [])), ('out', mod_outputs.get(idx, []))):
        n = len(lst)
        same = bool(mod_inputs.get(idx)) and bool(mod_outputs.get(idx))
        anchor = (0.25 if dirn == 'in' else 0.75) if same else 0.5
        step = min(9.0, (BAR_LEN-8)/max(1, n))
        for j, b in enumerate(lst):
            off_px = (j-(n-1)/2)*step
            frac = min(0.97, max(0.03, anchor+off_px/side_len))
            alloc[id(b)] = (side, frac, off_px)

# ---- ① 毫米线几何（先于条放置，作为条的障碍）----
src_color, src_n = {}, 0
squares, mm_lines = set(), []
for b in kind0:
    if b['from'] not in src_color:
        src_color[b['from']] = PALETTE[src_n % len(PALETTE)]; src_n += 1
    raw = elk_paths.get('m%d' % kind0.index(b), [])
    if len(raw) < 2: continue
    bf, bt = blocks[b['from']], blocks[b['to']]
    fs, ft = face_of(bf, raw[0]), face_of(bt, raw[-1])
    c_s = sq_on_face(bf, fs, raw[0][1] if fs in 'WE' else raw[0][0])
    c_t = sq_on_face(bt, ft, raw[-1][1] if ft in 'WE' else raw[-1][0])
    squares.add(c_s); squares.add(c_t)
    pts = cleanup(raw)
    pts[0], pts[-1] = sq_outer(c_s, fs), sq_outer(c_t, ft)
    mm_lines.append((pts, src_color[b['from']]))

# ---- ② 条避障放置：障碍 = 块体 + 毫米线段 + 毫米方块 ----
obstacles = [(b['x'], b['y'], b['w'], b['h']) for b in blocks.values()]
obstacles += [seg_rect(pts[i], pts[i+1]) for pts, _ in mm_lines for i in range(len(pts)-1)]
obstacles += [(sx-SQ_HALF, sy-SQ_HALF, SQ_SIZE, SQ_SIZE) for sx, sy in squares]
def seg_for(hor, sgn, face, aj, g):
    return ((aj-1.5, min(face+sgn*6, face+sgn*g), 3, abs(g-6)) if hor
            else (min(face+sgn*6, face+sgn*g), aj-1.5, abs(g-6), 3))

placed_bars, mod_bars = [], {}
SIDE_ORDER = ('Left', 'Top', 'Right', 'Bottom')
def side_dist(b, s):
    cx, cy = b['x']+b['w']/2, b['y']+b['h']/2
    return {'Left': cx-cx1, 'Top': cy-cy1, 'Right': cx2-cx, 'Bottom': cy2-cy}[s]
for idx in sorted(blocks, key=lambda i: (blocks[i]['y'], blocks[i]['x'])):
    blk = blocks[idx]
    sides = [s for s in sorted(SIDE_ORDER, key=lambda s: (side_dist(blk, s), SIDE_ORDER.index(s)))
             if s not in blk['avoid']]
    if not sides:
        sides = sorted(SIDE_ORDER, key=lambda s: (side_dist(blk, s), SIDE_ORDER.index(s)))
    for dirn in ('in', 'out'):
        lst = mod_inputs.get(idx) if dirn == 'in' else mod_outputs.get(idx)
        if not lst: continue
        zinfo = None
        side_infos = []
        for side in sides:
            hor = side in ('Top', 'Bottom')
            face = blk['y'] if side == 'Top' else blk['y']+blk['h'] if side == 'Bottom' \
                else blk['x'] if side == 'Left' else blk['x']+blk['w']
            sgn = -1 if side in ('Top', 'Left') else 1
            lo = (blk['x'] if hor else blk['y']) + 10
            hi = (blk['x']+blk['w'] if hor else blk['y']+blk['h']) - 10
            base = {}
            for b in lst:
                _, fr, off = alloc[id(b)]
                base[id(b)] = (blk['w'] if hor else blk['h'])*fr + (blk['x'] if hor else blk['y']) + off
            side_infos.append((side, hor, face, sgn, lo, hi, base))
        FACE_LETTER = {'Top':'N','Bottom':'S','Left':'W','Right':'E'}
        def t1_search(extra, check_sq):
            for si in side_infos:
                side, hor, face, sgn, lo, hi, base = si
                along0 = base[id(lst[0])]
                for da in DAS:
                    if not (lo <= along0+da <= hi): continue
                    for g in GAPS:
                        bar_r = bar_rect(hor, sgn, face, along0+da, g)
                        if any(rects_hit(bar_r, o, 2) for o in extra): continue
                        bad = False
                        for b in lst:
                            aj = base[id(b)]+da
                            if any(rects_hit(seg_for(hor, sgn, face, aj, g), o, 0) for o in extra):
                                bad = True; break
                            if check_sq:
                                sc = sq_on_face(blk, FACE_LETTER[side], aj)
                                sr = (sc[0]-SQ_HALF, sc[1]-SQ_HALF, SQ_SIZE, SQ_SIZE)
                                if any(rects_hit(sr, o, 0) for o in extra):
                                    bad = True; break
                        if not bad:
                            return (si, g, da)
            return None
        # 先做含标题带的硬避让搜索，无解再放宽（「尽量不经过标题」）
        chosen = t1_search(obstacles + TITLE_BANDS, True) or t1_search(obstacles, False)
        if chosen is None and len(lst) == 1:
            # Tier-2 角部逃逸：条越出面端贴角放置，线走面旁 8px 近车道
            # （车道深度 <24：edgeNode 间距保证无毫米线垂直段；本面扇面由 A/B 选位避让）
            b0 = lst[0]
            d1, g = 9.0, GAP_MIN
            for si in side_infos:
                side, hor, face, sgn, lo, hi, base = si
                A0 = base[id(b0)]
                face_lo = (blk['x'] if hor else blk['y'])
                face_hi = (blk['x']+blk['w'] if hor else blk['y']+blk['h'])
                for da in DAS:
                    A = A0 + da
                    if not (lo <= A <= hi): continue
                    for B in (face_lo-14.0, face_hi+14.0, face_lo-34.0, face_hi+34.0):
                        pl = ([(A, face+sgn*6), (A, face+sgn*d1), (B, face+sgn*d1), (B, face+sgn*g)] if hor
                              else [(face+sgn*6, A), (face+sgn*d1, A), (face+sgn*d1, B), (face+sgn*g, B)])
                        bar_r = bar_rect(hor, sgn, face, B, g)
                        if sgn < 0:
                            sq_r = ((A-SQ_HALF, face-SQ_SIZE, SQ_SIZE, SQ_SIZE) if hor
                                    else (face-SQ_SIZE, A-SQ_HALF, SQ_SIZE, SQ_SIZE))
                        else:
                            sq_r = ((A-SQ_HALF, face, SQ_SIZE, SQ_SIZE) if hor
                                    else (face, A-SQ_HALF, SQ_SIZE, SQ_SIZE))
                        segs = [seg_rect(pl[i], pl[i+1]) for i in range(3)]
                        non_blk = obstacles[len(blocks):]   # 方块贴自身边框属设计行为，块体关系由 A1 负责
                        t2obs = obstacles + TITLE_BANDS
                        if any(rects_hit(bar_r, o, 2) for o in t2obs): continue
                        if any(rects_hit(sq_r, o, 0.5) for o in non_blk + TITLE_BANDS): continue
                        if any(rects_hit(s2, o, 0) for s2 in segs for o in t2obs): continue
                        chosen = (side, g, da, face, sgn, hor, base)
                        zinfo = (A, B, d1)
                        break
                    if chosen: break
                if chosen: break
        if chosen is None:
            # 最小穿越兜底：枚举全部候选，按命中代价取最小（块体10/方块5/条5/毫米线1）
            def cost(si, da, g):
                side, hor, face, sgn, lo, hi, base = si
                along0 = base[id(lst[0])]
                if not (lo <= along0+da <= hi): return None
                c = 0
                br = bar_rect(hor, sgn, face, along0+da, g)
                for o in obstacles:
                    if rects_hit(br, o, 5):
                        c += 10 if o in block_set else 5
                for b in lst:
                    sg2 = seg_for(hor, sgn, face, base[id(b)]+da, g)
                    for o in obstacles:
                        if rects_hit(sg2, o, 2):
                            c += 1
                return c
            block_set = {id(o) for o in obstacles[:len(blocks)]}
            cand = [(cost(si, da, g), i, si, da, g)
                    for i, si in enumerate(side_infos) for da in DAS for g in GAPS]
            cand = [c for c in cand if c[0] is not None]
            cand.sort(key=lambda c: (c[0], c[1], GAPS.index(c[4]), DAS.index(c[3])))
            _, _, si, da, g = cand[0]
            chosen = (si, g, da)
            print('⚠ 兜底 %s/%s side=%s gap=%.0f da=%.0f 代价=%d' %
                  (blk['name'], dirn, si[0], g, da, cand[0][0]), file=sys.stderr)
        si, g, da = chosen
        side, hor, face, sgn, lo, hi, base = si
        along0 = base[id(lst[0])]
        if zinfo is not None:
            A, B, d1 = zinfo
            mod_bars[(idx, dirn)] = {'side': side, 'along': B, 'gap': g, 'z': (A, d1)}
            bar_r = bar_rect(hor, sgn, face, B, g)
            pl = ([(A, face+sgn*6), (A, face+sgn*d1), (B, face+sgn*d1), (B, face+sgn*g)] if hor
                  else [(face+sgn*6, A), (face+sgn*d1, A), (face+sgn*d1, B), (face+sgn*g, B)])
            obstacles.append(bar_r); placed_bars.append((idx, dirn, bar_r))
            obstacles += [seg_rect(pl[i], pl[i+1]) for i in range(3)]
        else:
            mod_bars[(idx, dirn)] = {'side': side, 'along': along0+da, 'gap': g, 'z': None}
            bar_r = bar_rect(hor, sgn, face, along0+da, g)
            obstacles.append(bar_r)
            placed_bars.append((idx, dirn, bar_r))
            for b in lst:
                aj = base[id(b)] + da
                seg = ((aj-1.5, min(face+sgn*6, face+sgn*g), 3, abs(g-6)) if hor
                       else (min(face+sgn*6, face+sgn*g), aj-1.5, abs(g-6), 3))
                obstacles.append(seg)

def bus_edge(idx, dirn):
    """条朝向面（近缘）挂点 = 面外 gap 处，along 对齐"""
    bar = mod_bars[(idx, dirn)]; blk = blocks[idx]
    side, along, g = bar['side'], bar['along'], bar['gap']
    if side == 'Top':    return (along, blk['y']-g)
    if side == 'Bottom': return (along, blk['y']+blk['h']+g)
    if side == 'Left':   return (blk['x']-g, along)
    return (blk['x']+blk['w']+g, along)

# ---- ③ IO 线：条近缘 ↔ 方块外缘，正交直线，箭头在消费端 ----
io_lines = []
for idx in sorted(blocks):
    blk = blocks[idx]
    for dirn in ('in', 'out'):
        lst = mod_inputs.get(idx) if dirn == 'in' else mod_outputs.get(idx)
        if not lst: continue
        bar = mod_bars[(idx, dirn)]
        side = bar['side']
        hor = side in ('Top', 'Bottom')
        face = {'Top':'N','Bottom':'S','Left':'W','Right':'E'}[side]
        sgn2 = -1 if side in ('Top', 'Left') else 1
        fcv = blk['y'] if side == 'Top' else blk['y']+blk['h'] if side == 'Bottom' \
            else blk['x'] if side == 'Left' else blk['x']+blk['w']
        da = bar['along'] - ((blk['w'] if hor else blk['h'])*alloc[id(lst[0])][1]
             + (blk['x'] if hor else blk['y']) + alloc[id(lst[0])][2])
        z = bar.get('z')
        for j, b in enumerate(lst):
            off_px = alloc[id(b)][2]
            along = (blk['w'] if hor else blk['h'])*alloc[id(b)][1] \
                + (blk['x'] if hor else blk['y']) + off_px + (0.0 if z else da)
            c = sq_on_face(blk, face, along)
            squares.add(c)
            out = sq_outer(c, face)
            if z:
                A, B, d1 = z
                pl = ([(along, fcv+sgn2*6), (along, fcv+sgn2*d1), (B, fcv+sgn2*d1), (B, fcv+sgn2*bar['gap'])] if hor
                      else [(fcv+sgn2*6, along), (fcv+sgn2*d1, along), (fcv+sgn2*d1, B), (fcv+sgn2*bar['gap'], B)])
                io_lines.append((list(reversed(pl)) if dirn == 'in' else pl,
                                 BLUE_C if dirn == 'in' else GREEN_C))
                continue
            be = bus_edge(idx, dirn)
            io_lines.append(([be, out] if dirn == 'in' else [out, be],
                             BLUE_C if dirn == 'in' else GREEN_C))

def rounded_path(points, r=CORNER_R):
    if len(points) < 2: return ''
    d = 'M%s,%s' % points[0]
    for i in range(1, len(points)-1):
        p0, p1, p2 = points[i-1], points[i], points[i+1]
        l1 = math.hypot(p1[0]-p0[0], p1[1]-p0[1]); l2 = math.hypot(p2[0]-p1[0], p2[1]-p1[1])
        if l1 < 0.01 or l2 < 0.01: continue
        rr = min(r, l1/2, l2/2)
        ax, ay = p1[0]-(p1[0]-p0[0])/l1*rr, p1[1]-(p1[1]-p0[1])/l1*rr
        bx, by = p1[0]+(p2[0]-p1[0])/l2*rr, p1[1]+(p2[1]-p1[1])/l2*rr
        d += ' L%s,%s Q%s,%s %s,%s' % (ax, ay, p1[0], p1[1], bx, by)
    d += ' L%s,%s' % points[-1]
    return d

# ---- 视口：按全部绘制几何求界（含 ELK 绕页折行路线），标题区预留 90px ----
all_pts = [p for pts, _ in mm_lines for p in pts] + [p for pts, _ in io_lines for p in pts] \
    + [(sx+SQ_HALF, sy) for sx, sy in squares] + [(r[0], r[1]) for _, _, r in placed_bars] \
    + [(r[0]+r[2], r[1]+r[3]) for _, _, r in placed_bars]
mnx = min(p[0] for p in all_pts); mny = min(p[1] for p in all_pts)
mxx = max(p[0] for p in all_pts); mxy = max(p[1] for p in all_pts)
OFFX, OFFY = 30-mnx, 90-mny
W, H = mxx-mnx+60, mxy-mny+120
def T(p): return (p[0]+OFFX, p[1]+OFFY)

# ================= 绘制（同时收集断言数据） =================
d_blocks, d_bars, d_squares, d_lines, d_arrows = [], [], [], [], []
parts = ['<svg xmlns="http://www.w3.org/2000/svg" font-family="sans-serif">',
         '<rect width="100%" height="100%" fill="#f5f6f9"/>']

for idx, dirn, bar_r in placed_bars:
    fill, border = (('#d8e6f8', BLUE_C) if dirn == 'in' else ('#ddf0e2', GREEN_C))
    bx, by = T((bar_r[0], bar_r[1]))
    bw, bh = bar_r[2], bar_r[3]
    parts.append(f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="3" fill="{fill}" stroke="{border}" stroke-width="1.4"/>')
    d_bars.append((bx, by, bw, bh))

for idx, b in sorted(blocks.items()):
    bx, by = T((b['x'], b['y']))
    parts.append(f'<rect x="{bx}" y="{by}" width="{b["w"]}" height="{b["h"]}" rx="3" fill="#d9d6f6" stroke="#8f93d9" stroke-width="1.3"/>')
    d_blocks.append((bx, by, b['w'], b['h']))

for pts, color in mm_lines:
    if len(pts) < 2: continue
    tpts = [T(p) for p in pts]
    parts.append(f'<path d="{rounded_path(tpts)}" fill="none" stroke="{color}" stroke-width="{LINE_W}"/>')
    d_lines.append((color, tpts)); d_arrows.append((tpts[-1], color, tuple(tpts[-2])))
for pts, color in io_lines:
    tpts = [T(p) for p in pts]
    dstr = (rounded_path(tpts) if len(tpts) > 2
            else 'M%s,%s L%s,%s' % (tpts[0][0], tpts[0][1], tpts[1][0], tpts[1][1]))
    parts.append(f'<path d="{dstr}" fill="none" stroke="{color}" stroke-width="{LINE_W}"/>')
    d_lines.append((color, tpts)); d_arrows.append((tpts[-1], color, tuple(tpts[-2])))

for (px, py) in sorted(squares):
    sx, sy = T((px, py))
    parts.append(f'<rect x="{sx-SQ_HALF}" y="{sy-SQ_HALF}" width="{SQ_SIZE}" height="{SQ_SIZE}" fill="{SQ_FILL}" stroke="{SQ_STROKE}" stroke-width="0.8"/>')
    d_squares.append((sx-SQ_HALF, sy-SQ_HALF))

for tip, color, prev in d_arrows:
    dx, dy = tip[0]-prev[0], tip[1]-prev[1]
    l = math.hypot(dx, dy) or 1
    ux, uy = dx/l, dy/l; nx, ny = -uy, ux
    base = (tip[0]-ux*7, tip[1]-uy*7)
    parts.append(f'<polygon points="{tip[0]},{tip[1]} {base[0]+nx*4},{base[1]+ny*4} {base[0]-nx*4},{base[1]-ny*4}" fill="{color}"/>')

for idx, b in sorted(blocks.items()):
    bx, by = T((b['x'], b['y']))
    if TITLE_INSIDE:
        parts.append(f'<text x="{bx+8}" y="{by+18}" font-size="12.5" font-weight="bold" fill="#1e2433">{html.escape(b["name"])}</text>')
    else:
        parts.append(f'<text x="{bx+b["w"]/2}" y="{by-7}" font-size="13.5" font-weight="bold" text-anchor="middle" fill="#1e2433">{html.escape(b["name"])}</text>')

parts.append(f'<text x="18" y="34" font-size="18" font-weight="bold" fill="#1e2433">{html.escape(TITLE)} · 目标风格{suffix}</text>')
parts.append(f'<text x="18" y="58" font-size="12.5" fill="#5a6678">方块整体在块外（内缘贴边框）；线接 条近缘↔方块外缘；就近蓝/绿 IO 条（见图例；避让毫米线，收窄/错位）；块间线按源模块着色</text>')
# 图例（右上角顶带内；蓝条=输入、绿条=输出、紫方块=连接点）
lx, ly = W-166, 18
parts.append(f'<rect x="{lx-10}" y="{ly-8}" width="156" height="64" rx="6" fill="#ffffff" opacity="0.92" stroke="#c8cdd8" stroke-width="1"/>')
parts.append(f'<rect x="{lx}" y="{ly}" width="{BAR_LEN:.0f}" height="{BAR_T:.0f}" rx="3" fill="#d8e6f8" stroke="{BLUE_C}" stroke-width="1.4"/>')
parts.append(f'<text x="{lx+38}" y="{ly+9}" font-size="11.5" fill="#3b4a5a">输入</text>')
parts.append(f'<rect x="{lx}" y="{ly+22}" width="{BAR_LEN:.0f}" height="{BAR_T:.0f}" rx="3" fill="#ddf0e2" stroke="{GREEN_C}" stroke-width="1.4"/>')
parts.append(f'<text x="{lx+38}" y="{ly+31}" font-size="11.5" fill="#3b4a5a">输出</text>')
parts.append(f'<rect x="{lx+11}" y="{ly+41}" width="{SQ_SIZE:.0f}" height="{SQ_SIZE:.0f}" fill="{SQ_FILL}" stroke="{SQ_STROKE}" stroke-width="0.8"/>')
parts.append(f'<text x="{lx+38}" y="{ly+49}" font-size="11.5" fill="#3b4a5a">连接点</text>')
parts.append('</svg>')
open(out_path, 'w').write(''.join(parts))

# ================= 断言（绘制时数据，失败退出非零） =================
def dist(a, b): return math.hypot(a[0]-b[0], a[1]-b[1])
errors = []
# A1 方块与块体零重叠
for (sx, sy) in d_squares:
    for (bx, by, bw, bh) in d_blocks:
        if sx < bx+bw-0.5 and sx+SQ_SIZE > bx+0.5 and sy < by+bh-0.5 and sy+SQ_SIZE > by+0.5:
            errors.append('A1 方块压块体: %s' % ((sx, sy),)); break
# A2 方块中心距最近块缘 = SQ_HALF（内缘贴边框）
for (sx, sy) in d_squares:
    c = (sx+SQ_HALF, sy+SQ_HALF); best = 1e9
    for (bx, by, bw, bh) in d_blocks:
        if bx-0.5 <= c[0] <= bx+bw+0.5:
            best = min(best, abs(c[1]-by), abs(c[1]-(by+bh)))
        if by-0.5 <= c[1] <= by+bh+0.5:
            best = min(best, abs(c[0]-bx), abs(c[0]-(bx+bw)))
    if abs(best - SQ_HALF) > 0.6:
        errors.append('A2 方块中心距块缘 %.2f≠%.0f: %s' % (best, SQ_HALF, (sx, sy)))
# A3 每根线两端都附着（方块/条/块体）
for color, pts in d_lines:
    for end in (pts[0], pts[-1]):
        att = any(dist(end, (sx+SQ_HALF, sy+SQ_HALF)) <= SQ_HALF+0.2 for sx, sy in d_squares) \
           or any(rects_hit(seg_rect(end, end), (bx, by, bw, bh), 1.2) for bx, by, bw, bh in d_bars) \
           or any(bx-1 <= end[0] <= bx+bw+1 and by-1 <= end[1] <= by+bh+1 for bx, by, bw, bh in d_blocks)
        if not att:
            errors.append('A3 线端悬空: %s %s' % (color, end))
# A4 每根线在端点恰有 1 个箭头
for color, pts in d_lines:
    n = sum(1 for tip, c2, _ in d_arrows if c2 == color and (dist(tip, pts[0]) <= 2 or dist(tip, pts[-1]) <= 2))
    if n != 1:
        errors.append('A4 箭头数 %d: %s' % (n, color))
# A5 IO 线逐段正交
for color, pts in d_lines:
    if color in (BLUE_C, GREEN_C):
        for i in range(len(pts)-1):
            if abs(pts[i][0]-pts[i+1][0]) > 0.01 and abs(pts[i][1]-pts[i+1][1]) > 0.01:
                errors.append('A5 IO线非正交: %s 段%d' % (color, i))
# A6 同色 IO 线两两不重叠
def segs_of(pts):
    return [(pts[i], pts[i+1]) for i in range(len(pts)-1)]
ios = [(c2, pts) for c2, pts in d_lines if c2 in (BLUE_C, GREEN_C)]
def ends_touch(s1, s2):
    return any(dist(a, c) < 0.6 for a in s1 for c in s2)
for i in range(len(ios)):
    for j in range(i+1, len(ios)):
        (c1, p1), (c2, p2) = ios[i], ios[j]
        if c1 != c2: continue
        for s1 in segs_of(p1):
            for s2 in segs_of(p2):
                if ends_touch(s1, s2): continue
                if rects_hit(seg_rect(*s1), seg_rect(*s2), -0.2):
                    errors.append('A6 IO线段重叠: %s %s vs %s' % (c1, s1, s2))
# A7 线不穿块体/条（整段矩形相交判定；条缩1.5px 允许端点贴近缘）
for color, pts in d_lines:
    for i in range(len(pts)-1):
        r = seg_rect(pts[i], pts[i+1])
        for bx, by, bw, bh in d_bars:
            if rects_hit(r, (bx+1.5, by+1.5, bw-3, bh-3)):
                errors.append('A7 线穿条: %s 段%s' % (color, (pts[i], pts[i+1]))); break
        for bx, by, bw, bh in d_blocks:
            if rects_hit(r, (bx+1, by+1, bw-2, bh-2)):
                errors.append('A7 线穿块体: %s 段%s' % (color, (pts[i], pts[i+1]))); break
# A8 条不压块体/条/方块
for bx, by, bw, bh in d_bars:
    for cx, cy, cw, ch in d_blocks:
        if rects_hit((bx, by, bw, bh), (cx, cy, cw, ch), 0.5):
            errors.append('A8 条压块体: %s' % ((bx, by, bw, bh),)); break
    for sx, sy in d_squares:
        if rects_hit((bx, by, bw, bh), (sx, sy, SQ_SIZE, SQ_SIZE), 0.5):
            errors.append('A8 条压方块: %s vs %s' % ((bx, by), (sx, sy))); break
for i in range(len(d_bars)):
    for j in range(i+1, len(d_bars)):
        if rects_hit(d_bars[i], d_bars[j], 0.5):
            errors.append('A8 条压条: %s vs %s' % (d_bars[i], d_bars[j])); break
# A9 全部绘制内容在视口内（不被裁剪）
def in_view(p):
    return 2 <= p[0] <= W-2 and 2 <= p[1] <= H-2
for color, pts in d_lines:
    for p in pts:
        if not in_view(p):
            errors.append('A9 线点出视口: %s %s' % (color, p))
for (sx, sy) in d_squares:
    if not in_view((sx, sy)) or not in_view((sx+SQ_SIZE, sy+SQ_SIZE)):
        errors.append('A9 方块出视口: %s' % ((sx, sy),))
for bx, by, bw, bh in d_bars + d_blocks:
    if not in_view((bx, by)) or not in_view((bx+bw, by+bh)):
        errors.append('A9 矩形出视口: %s' % ((bx, by, bw, bh),))

# A10 标题避让（尽量级）：穿越仅计数告警，不作失败
n_title = 0
for tb in [(b2[0]+OFFX, b2[1]+OFFY, b2[2], b2[3]) for b2 in TITLE_BANDS]:
    for (sx, sy) in d_squares:
        if rects_hit((sx, sy, SQ_SIZE, SQ_SIZE), tb, 0): n_title += 1
    for b2 in d_bars:
        if rects_hit(b2, tb, 0): n_title += 1
    for color, pts in d_lines:
        for s2 in segs_of(pts):
            if rects_hit(seg_rect(*s2), tb, 0): n_title += 1
print('标题避让: 穿越 %d 处' % n_title)

if errors:
    for e in errors[:40]: print('✗', e)
    sys.exit(1)
print('断言通过：方块 %d、线 %d、箭头 %d（零压块/内缘贴边框/零悬空/箭头1:1/IO正交/线不穿块条/条不压块条/视口内）' %
      (len(d_squares), len(d_lines), len(d_arrows)))
