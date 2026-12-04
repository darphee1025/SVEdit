#!/usr/bin/env python3
"""ELK 精修风格后处理：保留 ELK 的节点位置与行内折线，做标题/引出/端口/净距整理。

1. 避免折线穿越模块标题带（标题文字上方 24px 区域）；
2. 端点先沿模块面法向外伸 13px 再允许拐弯（与 OGDF A12 相同的绘制口径）。

跨行边（ELK 换行后分别落在两行的线束）不再绕整幅图外圈，而是统一走两行之间
的空隙：上行端点接模块底面，下行端点接模块左/右侧面，中间按 12px 车道排布。

用法：
    render_elk_post.py <elk-layout.json> <ours-layout.json> <out.svg> [标题后缀]
"""

import argparse
import copy
import itertools
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import render_ogdf_style as base

LEAD = 13.0
TITLE_CLEAR = 4.0
LANE_GAP = 12.0
MODULE_CLEAR = 12.0
PARALLEL_GAP = 6.0
SNAP = 6.0


def load_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


SHORT = lambda value: value.replace("PRJ_TOP_", "").replace("DUT_TOP_", "")


def blocks_from(layout, names):
    return [{
        "id": int(child["id"]),
        "x": float(child["x"]), "y": float(child["y"]),
        "w": float(child["width"]), "h": float(child["height"]),
        "name": SHORT(names.get(str(child["id"]), str(child["id"]))),
    } for child in layout.get("children", [])]


def face_of(block, point):
    distances = {
        "W": abs(point[0] - block["x"]),
        "E": abs(point[0] - (block["x"] + block["w"])),
        "N": abs(point[1] - block["y"]),
        "S": abs(point[1] - (block["y"] + block["h"])),
    }
    return min(distances, key=distances.get)


def sq_outer(block, face, along):
    if face == "W":
        return (block["x"] - SNAP, along)
    if face == "E":
        return (block["x"] + block["w"] + SNAP, along)
    if face == "N":
        return (along, block["y"] - SNAP)
    return (along, block["y"] + block["h"] + SNAP)


def snap_path(points, source, target):
    points = list(points)
    if len(points) < 2:
        return points
    face = face_of(source, points[0])
    along = points[0][1] if face in ("W", "E") else points[0][0]
    points[0] = sq_outer(source, face, along)
    face = face_of(target, points[-1])
    along = points[-1][1] if face in ("W", "E") else points[-1][0]
    points[-1] = sq_outer(target, face, along)
    return orthogonalize(points)


def orthogonalize(points):
    result = [points[0]]
    for point in points[1:]:
        last = result[-1]
        if abs(point[0] - last[0]) < 0.01 or abs(point[1] - last[1]) < 0.01:
            result.append(point)
        else:
            result.append((point[0], last[1]))
            result.append(point)
    # 去掉重合点与共线中间点
    compact = [result[0]]
    for point in result[1:]:
        if math.hypot(point[0] - compact[-1][0],
                      point[1] - compact[-1][1]) > 0.01:
            compact.append(point)
    final = [compact[0]]
    for index in range(1, len(compact) - 1):
        a, b, c = final[-1], compact[index], compact[index + 1]
        if (abs(a[0] - b[0]) < 0.01 and abs(b[0] - c[0]) < 0.01) \
                or (abs(a[1] - b[1]) < 0.01 and abs(b[1] - c[1]) < 0.01):
            continue
        final.append(b)
    if len(compact) > 1:
        final.append(compact[-1])
    return final


def title_band(block):
    width = min(block["w"] - 8.0, max(24.0, len(block["name"]) * 8.0 + 6.0))
    return (block["x"] + block["w"] / 2.0 - width / 2.0,
            block["y"] - 24.0, width, 24.0)


def seg_rect(a, b, width=1.6):
    return (min(a[0], b[0]) - width / 2, min(a[1], b[1]) - width / 2,
            abs(b[0] - a[0]) + width, abs(b[1] - a[1]) + width)


def rects_hit(a, b, pad=0.0):
    return (a[0] - pad < b[0] + b[2] + pad and a[0] + a[2] + pad > b[0] and
            a[1] - pad < b[1] + b[3] + pad and a[1] + a[3] + pad > b[1])


def path_hits_band(points, bands):
    hits = []
    for index, (a, b) in enumerate(zip(points, points[1:])):
        for band in bands:
            if rects_hit(seg_rect(a, b), band):
                hits.append((index, band))
    return hits


def enforce_lead(points, block, at_start):
    """端点已吸附到方块外缘；保证首/末段法向至少 13px。"""
    if len(points) < 2:
        return points
    point = points[0] if at_start else points[-1]
    inward = points[1] if at_start else points[-2]
    face = face_of(block, point)
    horizontal = abs(point[1] - inward[1]) < 0.01
    vertical = abs(point[0] - inward[0]) < 0.01
    perpendicular = horizontal if face in ("W", "E") else vertical
    lead = math.hypot(inward[0] - point[0], inward[1] - point[1])
    if perpendicular and lead >= LEAD - 0.01:
        return points
    if face == "W":
        target = (point[0] - LEAD, point[1])
    elif face == "E":
        target = (point[0] + LEAD, point[1])
    elif face == "N":
        target = (point[0], point[1] - LEAD)
    else:
        target = (point[0], point[1] + LEAD)
    if perpendicular:
        if at_start:
            points[1] = target
            if len(points) >= 3:
                if horizontal:
                    points[2] = (target[0], points[2][1])
                else:
                    points[2] = (points[2][0], target[1])
        else:
            points[-2] = target
            if len(points) >= 3:
                if horizontal:
                    points[-3] = (target[0], points[-3][1])
                else:
                    points[-3] = (points[-3][0], target[1])
        return orthogonalize(points)
    # 方向不正确：插入一段法向引出，再折回原线。
    jog = target
    if at_start:
        rest = points[2:] if len(points) >= 3 else points[1:]
        if rest:
            first = rest[0]
            connector = (jog[0], first[1]) if horizontal else (first[0], jog[1])
            return orthogonalize([point, jog, connector] + rest)
        return orthogonalize([point, jog])
    rest = points[:-2] if len(points) >= 3 else points[:-1]
    if rest:
        last = rest[-1]
        connector = (jog[0], last[1]) if horizontal else (last[0], jog[1])
        return orthogonalize(rest + [connector, jog, point])
    return orthogonalize([jog, point])


def choose_band_lane(points, index, bands, blocks, endpoint_block=None):
    a, b = points[index], points[index + 1]
    hits = [band for band in bands if rects_hit(seg_rect(a, b), band)]
    if not hits:
        return None
    if abs(a[1] - b[1]) > 0.01:  # 只处理水平段
        return None
    low = min(band[1] for band in hits)
    high = max(band[1] + band[3] for band in hits)
    for candidate in (low - TITLE_CLEAR - 2.0, high + TITLE_CLEAR + 2.0):
        if any(rects_hit(seg_rect((min(a[0], b[0]), candidate),
                                  (max(a[0], b[0]), candidate)), band)
               for band in bands):
            continue
        if any(candidate > block["y"] - 1 and candidate < block["y"] + block["h"] + 1
               and min(a[0], b[0]) < block["x"] + block["w"]
               and max(a[0], b[0]) > block["x"] for block in blocks):
            continue
        if endpoint_block is not None:
            # 首/末段的端点只能沿原面滑动，车道必须落在该面的范围内。
            if not (endpoint_block["y"] + 10.0 <= candidate
                    <= endpoint_block["y"] + endpoint_block["h"] - 10.0):
                continue
        return candidate
    return None


def fix_title_hits(points, bands, blocks, source=None, target=None):
    for _ in range(8):
        hits = path_hits_band(points, bands)
        if not hits:
            return points
        index = hits[0][0]
        a, b = points[index], points[index + 1]
        if abs(a[1] - b[1]) > 0.01:
            return points
        first = index == 0
        last = index == len(points) - 2
        endpoint = source if first else target if last else None
        lane = choose_band_lane(points, index, bands, blocks, endpoint)
        if lane is None:
            return points
        if first and last:
            # 只有一段：两端各保留 13px，再从中间绕开标题带。
            start = points[0]
            end = points[-1]
            start_sign = 1 if end[0] > start[0] else -1
            end_sign = 1 if start[0] > end[0] else -1
            inner_start = (start[0] + start_sign * LEAD, start[1])
            inner_end = (end[0] + end_sign * LEAD, end[1])
            points = orthogonalize([start, inner_start, (inner_start[0], lane),
                                    (inner_end[0], lane), inner_end, end])
        elif first:
            sign = 1 if b[0] > a[0] else -1
            lead = (a[0] + sign * LEAD, a[1])
            points = orthogonalize([a, lead, (lead[0], lane), (b[0], lane)]
                                   + points[2:])
        else:
            # 中段或末段：整段平移；末段的端点沿所在面滑动。
            points = list(points)
            points[index] = (a[0], lane)
            points[index + 1] = (b[0], lane)
            points = orthogonalize(points)
    return points


def strict_lead_violations(paths, endpoints):
    result = []
    for edge_id, points in paths.items():
        if len(points) < 2:
            continue
        source, target = endpoints[edge_id]
        for at_start, block in ((True, source), (False, target)):
            point = points[0] if at_start else points[-1]
            inward = points[1] if at_start else points[-2]
            face = face_of(block, point)
            if face in ("W", "E"):
                perpendicular = abs(point[1] - inward[1]) < 0.01
                sign = 1.0 if face == "E" else -1.0
                outward = (inward[0] - point[0]) * sign > 0.01
            else:
                perpendicular = abs(point[0] - inward[0]) < 0.01
                sign = 1.0 if face == "S" else -1.0
                outward = (inward[1] - point[1]) * sign > 0.01
            lead = math.hypot(inward[0] - point[0], inward[1] - point[1])
            if not perpendicular or not outward or lead < LEAD - 0.01:
                result.append((edge_id, 0 if at_start else 1, face,
                               lead, point, inward))
    return result


def valid_path(points, source, target, blocks, bands):
    if len(points) < 2:
        return False
    for face_point, block in ((points[0], source), (points[-1], target)):
        face = face_of(block, face_point)
        along = face_point[1] if face in ("W", "E") else face_point[0]
        low = block["y"] if face in ("W", "E") else block["x"]
        high = low + (block["h"] if face in ("W", "E") else block["w"])
        if not (low + 7.0 <= along <= high - 7.0):
            return False
    last = len(points) - 2
    for index, (a, b) in enumerate(zip(points, points[1:])):
        rect = seg_rect(a, b)
        for band in bands:
            if rects_hit(rect, band):
                return False
        for block in blocks:
            # 首/末两段是端点引出车道，允许贴着所接模块。
            if block is source and index <= 1:
                continue
            if block is target and index >= last - 1:
                continue
            if rects_hit(rect, (block["x"] - MODULE_CLEAR,
                                block["y"] - MODULE_CLEAR,
                                block["w"] + 2 * MODULE_CLEAR,
                                block["h"] + 2 * MODULE_CLEAR)):
                return False
    if strict_lead_violations({"candidate": points}, {"candidate": (source, target)}):
        return False
    return True


def shift_segment(points, index, delta):
    points = list(points)
    a, b = points[index], points[index + 1]
    if abs(a[1] - b[1]) < 0.01:
        points[index] = (a[0], a[1] + delta)
        points[index + 1] = (b[0], b[1] + delta)
    else:
        points[index] = (a[0] + delta, a[1])
        points[index + 1] = (b[0] + delta, b[1])
    return orthogonalize(points)


def resolve_conflicts(paths, endpoints, blocks, bands, passes=8):
    for _ in range(passes):
        conflicts = base.line_conflicts(paths)
        if not conflicts:
            return paths
        improved = False
        for conflict in conflicts:
            for edge_id, segment_index in ((conflict[1], conflict[2]),
                                           (conflict[4], conflict[5])):
                points = paths.get(edge_id)
                source, target = endpoints[edge_id]
                if points is None or segment_index >= len(points) - 1:
                    continue
                current = len(base.line_conflicts(paths))
                best = None
                for delta in (-10, -20, -30, 10, 20, 30):
                    candidate = shift_segment(points, segment_index, delta)
                    if not valid_path(candidate, source, target, blocks, bands):
                        continue
                    leads = strict_lead_violations({edge_id: candidate},
                                                 {edge_id: (source, target)})
                    if leads:
                        continue
                    trial = dict(paths)
                    trial[edge_id] = candidate
                    count = len(base.line_conflicts(trial))
                    if count < current:
                        score = (count, base.crossing_count(trial),
                                 base.path_length(candidate))
                        if best is None or score < best[0]:
                            best = (score, candidate)
                if best is not None:
                    paths[edge_id] = best[1]
                    improved = True
                    break
            if improved:
                break
        if not improved:
            break
    return paths


def separate_clusters(paths, endpoints, blocks, bands):
    """把间距不足的近共线平行段按 10.5px 分簇拉开。"""
    def collect(axis):
        items = []
        for edge_id, points in paths.items():
            for index, (a, b) in enumerate(zip(points, points[1:])):
                if axis == "v" and abs(a[0] - b[0]) < 0.01:
                    items.append((a[0], edge_id, index, min(a[1], b[1]), max(a[1], b[1])))
                elif axis == "h" and abs(a[1] - b[1]) < 0.01:
                    items.append((a[1], edge_id, index, min(a[0], b[0]), max(a[0], b[0])))
        return items

    for axis in ("v", "h"):
        items = collect(axis)
        items.sort()
        groups = []
        for item in items:
            placed = False
            for group in groups:
                if abs(item[0] - group[0][0]) <= LANE_GAP and any(
                        item[3] < other[4] - 0.8 and item[4] > other[3] + 0.8
                        for other in group):
                    group.append(item)
                    placed = True
                    break
            if not placed:
                groups.append([item])
        for group in groups:
            if len(group) < 2:
                continue
            coords = [item[0] for item in group]
            if max(coords) - min(coords) >= LANE_GAP:
                continue
            ordered = sorted(group, key=lambda item: (item[0], item[1], item[2]))
            for anchor in ("left", "right"):
                trial = dict(paths)
                changed = {}
                okay = True
                for position, item in enumerate(ordered):
                    _, edge_id, index, _, _ = item
                    if anchor == "left":
                        target = min(coords) + position * (PARALLEL_GAP + 2.5)
                    else:
                        target = max(coords) - (len(ordered) - 1 - position) * (PARALLEL_GAP + 2.5)
                    candidate = shift_segment(trial[edge_id], index, target - item[0])
                    source, target_block = endpoints[edge_id]
                    if not valid_path(candidate, source, target_block, blocks, bands):
                        okay = False
                        break
                    if strict_lead_violations({edge_id: candidate},
                                            {edge_id: (source, target_block)}):
                        okay = False
                        break
                    trial[edge_id] = candidate
                    changed[edge_id] = candidate
                if not okay:
                    continue
                if len(line_conflicts_gap(trial)) < len(line_conflicts_gap(paths)):
                    paths.update(changed)
                    break
            # 簇内塞不下时，把其中一段整体挪到簇外的空车道。
            moved = False
            for item in ordered:
                _, edge_id, index, _, _ = item
                source, target = endpoints[edge_id]
                for direction in (1, -1):
                    for step in range(1, 7):
                        if direction > 0:
                            target_x = max(coords) + step * (PARALLEL_GAP + 2.5)
                        else:
                            target_x = min(coords) - step * (PARALLEL_GAP + 2.5)
                        candidate = shift_segment(paths[edge_id], index,
                                                  target_x - item[0])
                        if not valid_path(candidate, source, target, blocks, bands):
                            continue
                        if strict_lead_violations({edge_id: candidate},
                                                {edge_id: (source, target)}):
                            continue
                        trial = dict(paths)
                        trial[edge_id] = candidate
                        if len(line_conflicts_gap(trial)) < len(line_conflicts_gap(paths)):
                            paths[edge_id] = candidate
                            moved = True
                            break
                    if moved:
                        break
                if moved:
                    break
            if moved:
                break
    return paths


def shrink_low_port_modules(blocks, bundles, layout):
    """端口少的模块把底边上收，给下方走线留净距；顶边与侧面挂点不动。"""
    by_id = {block["id"]: block for block in blocks}
    counts = {block["id"]: 0 for block in blocks}
    attachments = {block["id"]: [] for block in blocks}
    for index, bundle in enumerate(bundles):
        edge = layout["edges"][index]
        points = []
        for section in edge["sections"]:
            if not points:
                points.append((section["startPoint"]["x"], section["startPoint"]["y"]))
            points += [(b["x"], b["y"]) for b in section.get("bendPoints", [])]
            points.append((section["endPoint"]["x"], section["endPoint"]["y"]))
        for block_id, point in ((bundle["from"], points[0]),
                                (bundle["to"], points[-1])):
            counts[block_id] += 1
            block = by_id[block_id]
            face = face_of(block, point)
            attachments[block_id].append((face, point[1] if face in ("W", "E")
                                          else point[0]))
    for block in blocks:
        count = counts[block["id"]]
        if count >= 5:
            continue
        if any(face in ("N", "S") for face, _ in attachments[block["id"]]):
            continue
        allowed = (72.0, 80.0, 84.0, 96.0) if count <= 2 else (80.0, 84.0, 96.0)
        chosen = block["h"]
        for height in allowed:
            if height >= block["h"]:
                break
            if all(block["y"] + 12.0 <= along <= block["y"] + height - 12.0
                   for _, along in attachments[block["id"]]):
                chosen = height
                break
        if chosen < block["h"]:
            print(f"缩高 {block['name']}：{block['h']:.0f} → {chosen:.0f}"
                  f"（模块线端点 {count}）")
            block["h"] = chosen
    return blocks


def module_clearance_hits(paths, endpoints, blocks):
    hits = []
    for edge_id, points in paths.items():
        source, target = endpoints[edge_id]
        last = len(points) - 2
        for index, (a, b) in enumerate(zip(points, points[1:])):
            rect = seg_rect(a, b)
            for block in blocks:
                if block is source and index <= 1:
                    continue
                if block is target and index >= last - 1:
                    continue
                if rects_hit(rect, (block["x"] - MODULE_CLEAR,
                                    block["y"] - MODULE_CLEAR,
                                    block["w"] + 2 * MODULE_CLEAR,
                                    block["h"] + 2 * MODULE_CLEAR)):
                    hits.append((edge_id, index, block["name"], a, b))
    return hits


def resolve_clearance(paths, endpoints, blocks, bands):
    for _ in range(6):
        hits = module_clearance_hits(paths, endpoints, blocks)
        if not hits:
            return paths
        improved = False
        for edge_id, index, block, a, b in hits:
            points = paths[edge_id]
            source, target = endpoints[edge_id]
            best = None
            base_hits = len(hits)
            for delta in (-16, -12, -8, -4, 4, 8, 12, 16):
                candidate = shift_segment(points, index, delta)
                if not valid_path(candidate, source, target, blocks, bands):
                    continue
                if strict_lead_violations({edge_id: candidate},
                                        {edge_id: (source, target)}):
                    continue
                trial = dict(paths)
                trial[edge_id] = candidate
                count = len(module_clearance_hits(trial, endpoints, blocks))
                if count < base_hits:
                    score = (count, len(base.line_conflicts(trial)))
                    if best is None or score < best[0]:
                        best = (score, candidate)
            if best is not None:
                paths[edge_id] = best[1]
                improved = True
                break
        if not improved:
            break
    return paths


def line_conflicts_gap(paths, gap=PARALLEL_GAP):
    """与 A11 相同，但平行净距阈值可调（ELK 后处理用 6px）。"""
    min_center = base.LINE_WIDTH + gap
    conflicts = []
    entries = list(paths.items())
    for first_index in range(len(entries)):
        first_id, first_points = entries[first_index]
        for second_index in range(first_index + 1, len(entries)):
            second_id, second_points = entries[second_index]
            for first_seg_index, first in enumerate(zip(first_points, first_points[1:])):
                first_axis = base.segment_axis(first)
                if first_axis is None:
                    continue
                for second_seg_index, second in enumerate(zip(second_points,
                                                              second_points[1:])):
                    if base.segment_axis(second) != first_axis:
                        continue
                    lo1, hi1 = base.projection(first, first_axis)
                    lo2, hi2 = base.projection(second, first_axis)
                    if min(hi1, hi2) - max(lo1, lo2) <= 0.8:
                        continue
                    if first_axis == "h":
                        center_gap = abs(first[0][1] - second[0][1])
                    else:
                        center_gap = abs(first[0][0] - second[0][0])
                    if center_gap < base.LINE_WIDTH:
                        conflicts.append(("overlap", first_id, first_seg_index,
                                          first, second_id, second_seg_index, second))
                    elif (center_gap < min_center
                          and not base.shares_endpoint(first, second)):
                        conflicts.append(("parallel", first_id, first_seg_index,
                                          first, second_id, second_seg_index, second))
    return conflicts


def enforce_parallel_gap(paths, endpoints, blocks, bands, passes=10):
    for _ in range(passes):
        conflicts = line_conflicts_gap(paths)
        if not conflicts:
            return paths
        improved = False
        for conflict in conflicts:
            for edge_id, segment_index in ((conflict[1], conflict[2]),
                                           (conflict[4], conflict[5])):
                points = paths.get(edge_id)
                source, target = endpoints[edge_id]
                if points is None or segment_index >= len(points) - 1:
                    continue
                current = len(line_conflicts_gap(paths))
                best = None
                for delta in (-24, -20, -16, -12, -8, 8, 12, 16, 20, 24):
                    candidate = shift_segment(points, segment_index, delta)
                    if not valid_path(candidate, source, target, blocks, bands):
                        continue
                    if strict_lead_violations({edge_id: candidate},
                                            {edge_id: (source, target)}):
                        continue
                    trial = dict(paths)
                    trial[edge_id] = candidate
                    count = len(line_conflicts_gap(trial))
                    if count < current:
                        score = (count, base.crossing_count(trial),
                                 base.path_length(candidate))
                        if best is None or score < best[0]:
                            best = (score, candidate)
                if best is not None:
                    paths[edge_id] = best[1]
                    improved = True
                    break
            if improved:
                break
        if not improved:
            break
    return paths


def reanchor_endpoint(points, block, at_start, new_along):
    point = points[0] if at_start else points[-1]
    lead = points[1] if at_start else points[-2]
    face = face_of(block, point)
    if face in ("W", "E"):
        if abs(point[1] - lead[1]) > 0.01:
            return None
        new_point = (point[0], new_along)
        new_lead = (lead[0], new_along)
    else:
        if abs(point[0] - lead[0]) > 0.01:
            return None
        new_point = (new_along, point[1])
        new_lead = (new_along, lead[1])
    if at_start:
        return orthogonalize([new_point, new_lead] + points[2:])
    return orthogonalize(points[:-2] + [new_lead, new_point])


def crossings_between(paths, first_id, second_id):
    count = 0
    for a, b in zip(paths[first_id], paths[first_id][1:]):
        for c, d in zip(paths[second_id], paths[second_id][1:]):
            if abs(a[0] - b[0]) < 0.01 and abs(c[1] - d[1]) < 0.01:
                if (min(c[0], d[0]) < a[0] < max(c[0], d[0])
                        and min(a[1], b[1]) < c[1] < max(a[1], b[1])):
                    count += 1
            elif abs(c[0] - d[0]) < 0.01 and abs(a[1] - b[1]) < 0.01:
                if (min(a[0], b[0]) < c[0] < max(a[0], b[0])
                        and min(c[1], d[1]) < a[1] < max(c[1], d[1])):
                    count += 1
    return count


def reverse_pair_total(paths, endpoints):
    total = 0
    edge_ids = sorted(paths)
    for first, second in itertools.combinations(edge_ids, 2):
        first_source, first_target = endpoints[first]
        second_source, second_target = endpoints[second]
        if (first_source["id"] == second_target["id"]
                and first_target["id"] == second_source["id"]):
            total += crossings_between(paths, first, second)
    return total


class PathEvaluator:
    """缓存两两线对的交叉/6px 冲突；候选只重算受影响的线对。"""

    def __init__(self, paths):
        self.paths = {edge_id: list(points) for edge_id, points in paths.items()}
        self.edges = sorted(paths)
        self.cross = {}
        self.conf = {}
        self.total_cross = 0
        self.total_conf = 0
        for first, second in itertools.combinations(self.edges, 2):
            key = (first, second)
            cross = crossings_between(self.paths, first, second)
            conf = len(line_conflicts_gap({first: self.paths[first],
                                           second: self.paths[second]}))
            self.cross[key] = cross
            self.conf[key] = conf
            self.total_cross += cross
            self.total_conf += conf

    def _affected(self, trial):
        changes = {edge_id for edge_id in self.edges
                   if trial[edge_id] != self.paths[edge_id]}
        affected = set()
        for edge_id in changes:
            for other in self.edges:
                if other == edge_id:
                    continue
                affected.add((edge_id, other) if edge_id < other
                             else (other, edge_id))
        return changes, affected

    def score(self, trial, group=None):
        changes, affected = self._affected(trial)
        total_cross = self.total_cross
        total_conf = self.total_conf
        for first, second in affected:
            total_cross -= self.cross.get((first, second), 0)
            total_conf -= self.conf.get((first, second), 0)
            total_cross += crossings_between(trial, first, second)
            total_conf += len(line_conflicts_gap({first: trial[first],
                                                  second: trial[second]}))
        bends = sum(len(trial[edge_id]) - 2 for edge_id in self.edges)
        reverse = 0
        if group:
            edge_ids = sorted({item[1] for item in group})
            for first, second in itertools.combinations(edge_ids, 2):
                first_source, first_target = ENDPOINTS[first]
                second_source, second_target = ENDPOINTS[second]
                if (first_source["id"] == second_target["id"]
                        and first_target["id"] == second_source["id"]):
                    reverse += crossings_between(trial, first, second)
        return total_cross, reverse, total_conf, bends

    def apply(self, trial):
        full = dict(self.paths)
        full.update(trial)
        changes, affected = self._affected(full)
        for first, second in affected:
            self.total_cross -= self.cross.get((first, second), 0)
            self.total_conf -= self.conf.get((first, second), 0)
            self.cross[(first, second)] = crossings_between(full, first, second)
            self.conf[(first, second)] = len(line_conflicts_gap(
                {first: full[first], second: full[second]}))
            self.total_cross += self.cross[(first, second)]
            self.total_conf += self.conf[(first, second)]
        for edge_id in changes:
            self.paths[edge_id] = list(full[edge_id])


ENDPOINTS = {}


def reorder_ports(paths, endpoints, blocks, bands, exhaustive=True):
    """同一模块面上的端点槽位重排；总交叉不增时优先消掉反向边局部交叉。"""
    global ENDPOINTS
    ENDPOINTS = endpoints
    evaluator = PathEvaluator(paths)

    def groups():
        result = {}
        for edge_id, points in paths.items():
            source, target = endpoints[edge_id]
            for at_start, block, point in ((True, source, points[0]),
                                           (False, target, points[-1])):
                face = face_of(block, point)
                along = point[1] if face in ("W", "E") else point[0]
                result.setdefault((block["id"], face), []).append(
                    (along, edge_id, at_start))
        return result

    def pair_crossings(paths_current, group):
        edge_ids = sorted({item[1] for item in group})
        total = 0
        for first, second in itertools.combinations(edge_ids, 2):
            first_source, first_target = endpoints[first]
            second_source, second_target = endpoints[second]
            if (first_source["id"] == second_target["id"]
                    and first_target["id"] == second_source["id"]):
                total += crossings_between(paths_current, first, second)
        return total

    def evaluate(paths_current, group):
        total, reverse, conflicts, _ = evaluator.score(paths_current, group)
        return total, reverse, conflicts

    def apply_slots(group, assignment):
        trial = dict(paths)
        for item, slot in assignment:
            _, edge_id, at_start = item
            source, target = endpoints[edge_id]
            block = source if at_start else target
            points = reanchor_endpoint(trial[edge_id], block, at_start, slot)
            if points is None or not valid_path(points, source, target, blocks, bands):
                return None
            if strict_lead_violations({edge_id: points},
                                      {edge_id: (source, target)}):
                return None
            trial[edge_id] = points
        return trial

    def acceptable(score, current):
        return (score[0] <= current[0] and score[2] <= current[2]
                and score < current)

    def accept(trial, group, current):
        if trial is None:
            return None
        score = evaluate(trial, group)
        if acceptable(score, current):
            return trial, score
        # 交换能消掉反向对交叉但暂时多一处 6px 时，先消距再验收。
        if score[0] <= current[0] and score[1] < current[1]:
            repaired = enforce_parallel_gap(trial, endpoints, blocks, bands)
            repaired_score = evaluate(repaired, group)
            if acceptable(repaired_score, current):
                return repaired, repaired_score
        return None

    for _ in range(16):
        improved = False
        for (block_id, face), group in groups().items():
            if len(group) < 2:
                continue
            name = next(block["name"] for block in blocks if block["id"] == block_id)
            current = evaluate(paths, group)
            slots = sorted(item[0] for item in group)

            others = {}
            for along, edge_id, at_start in group:
                source, target = endpoints[edge_id]
                other = target if at_start else source
                others[(edge_id, at_start)] = (
                    other["y"] + other["h"] / 2.0 if face in ("W", "E")
                    else other["x"] + other["w"] / 2.0)
            ordered = sorted(group, key=lambda item: (others[(item[1], item[2])],
                                                      item[1], item[2]))
            trial = apply_slots(group, list(zip(ordered, slots)))
            result = accept(trial, group, current)
            if result is not None:
                trial, score = result
                evaluator.apply(trial)
                print(f"端口重排 {name} {face} 面：交叉 {current[0]} → {score[0]}，"
                      f"反向对交叉 {current[1]} → {score[1]}")
                paths, improved = trial, True
                break

            for first_index in range(len(group)):
                for second_index in range(first_index + 1, len(group)):
                    assignment = list(group)
                    assignment[first_index] = (group[second_index][0],
                                               group[first_index][1], group[first_index][2])
                    assignment[second_index] = (group[first_index][0],
                                                group[second_index][1], group[second_index][2])
                    trial = apply_slots(group, zip(assignment, slots))
                    result = accept(trial, group, current)
                    if result is not None:
                        trial, score = result
                        evaluator.apply(trial)
                        print(f"端口重排 {name} {face} 面：交叉 {current[0]} → {score[0]}，"
                              f"反向对交叉 {current[1]} → {score[1]}")
                        paths, improved = trial, True
                        break
                if improved:
                    break
            if improved:
                break

            if len(group) <= 6 and exhaustive:
                best = None
                for permutation in itertools.permutations(slots):
                    trial = apply_slots(group, zip(group, permutation))
                    result = accept(trial, group, current)
                    if result is not None and (best is None or result[1] < best[0]):
                        best = (result[1], result[0])
                if best is not None:
                    score, trial = best
                    evaluator.apply(trial)
                    print(f"端口重排 {name} {face} 面：交叉 {current[0]} → {score[0]}，"
                          f"反向对交叉 {current[1]} → {score[1]}")
                    paths, improved = trial, True
                    break
        if not improved:
            break
    return paths

def align_modules_vertically(paths, endpoints, blocks, bands, max_shift=20.0):
    """按端口目标 y 的中位数给模块做小幅上下移动，改善端口对齐。"""
    evaluator = PathEvaluator(paths)
    by_id = {block["id"]: block for block in blocks}
    gap, split_y = row_split(blocks)
    top_ids = {block["id"] for block in blocks
               if block["y"] + block["h"] <= split_y}
    row_tops = {}
    row_bottoms = {}
    for block in blocks:
        key = block["id"] in top_ids
        row_tops[key] = min(row_tops.get(key, block["y"]), block["y"])
        row_bottoms[key] = max(row_bottoms.get(key, block["y"] + block["h"]),
                               block["y"] + block["h"])

    def conflicts_with_others(block, new_y):
        for other in blocks:
            if other is block:
                continue
            if (block["x"] < other["x"] + other["w"]
                    and block["x"] + block["w"] > other["x"]
                    and new_y < other["y"] + other["h"] + 8.0
                    and new_y + block["h"] + 8.0 > other["y"]):
                return True
        return False

    def shift_endpoint(points, at_start, delta):
        points = list(points)
        index = 0 if at_start else len(points) - 1
        lead = 1 if at_start else len(points) - 2
        points[index] = (points[index][0], points[index][1] + delta)
        points[lead] = (points[lead][0], points[lead][1] + delta)
        return orthogonalize(points)

    for block in blocks:
        attached = []
        port_ys = []
        target_ys = []
        for edge_id, points in paths.items():
            source, target = endpoints[edge_id]
            for at_start, owner, point in ((True, source, points[0]),
                                           (False, target, points[-1])):
                if owner is not block:
                    continue
                face = face_of(block, point)
                if face not in ("W", "E"):
                    continue
                attached.append((edge_id, at_start))
                port_ys.append(point[1])
                target_ys.append(points[-1][1] if at_start else points[0][1])
        if not attached or not target_ys:
            continue
        port_median = sorted(port_ys)[len(port_ys) // 2]
        target_median = sorted(target_ys)[len(target_ys) // 2]
        base_delta = target_median - port_median
        base_delta = max(-max_shift, min(max_shift, base_delta))
        key = block["id"] in top_ids

        current_score = evaluator.score(paths)
        best = None
        candidates = {round(base_delta, 1)}
        for step in (-18, -12, -6, 6, 12, 18):
            candidates.add(round(base_delta + step, 1))
        for step in (-24, -18, -12, -6, 6, 12, 18, 24):
            candidates.add(float(step))
        for delta in sorted(candidates):
            if abs(delta) < 4.0:
                continue
            delta = max(-max_shift, min(max_shift, delta))
            new_y = block["y"] + delta
            if new_y < row_tops[key] or new_y + block["h"] > row_bottoms[key]:
                continue
            if conflicts_with_others(block, new_y):
                continue
            old_y = block["y"]
            block["y"] = new_y
            trial = dict(paths)
            for edge_id, at_start in attached:
                trial[edge_id] = shift_endpoint(trial[edge_id], at_start, delta)
            new_bands = [title_band(item) for item in blocks]
            valid = True
            for edge_id, points in trial.items():
                source, target = endpoints[edge_id]
                if not valid_path(points, source, target, blocks, new_bands):
                    valid = False
                    break
            if not valid:
                block["y"] = old_y
                continue
            score = evaluator.score(trial)
            if (score[0] <= current_score[0] and score[2] <= current_score[2]
                    and (score[0] < current_score[0]
                         or score[3] < current_score[3])):
                if best is None or score < best[0]:
                    best = (score, delta, trial)
            block["y"] = old_y
        if best is None:
            continue
        score, delta, trial = best
        block["y"] += delta
        for edge_id, at_start in attached:
            trial[edge_id] = shift_endpoint(paths[edge_id], at_start, delta)
        evaluator.apply(trial)
        paths.update(trial)
        print(f"上下对齐 {block['name']}：Δy {delta:+.0f}，交叉 "
              f"{current_score[0]} → {score[0]}，拐弯 {current_score[3]} → {score[3]}")
    return paths


def join_start_path(points, point, lead, k):
    target = points[k]
    prefix = [point, lead]
    if abs(lead[0] - target[0]) < 0.01 or abs(lead[1] - target[1]) < 0.01:
        return [orthogonalize(prefix + points[k:])]
    return [orthogonalize(prefix + [elbow] + points[k:])
            for elbow in ((lead[0], target[1]), (target[0], lead[1]))]


def join_end_path(points, point, lead, k):
    target = points[k]
    prefix = points[:k + 1]
    if abs(lead[0] - target[0]) < 0.01 or abs(lead[1] - target[1]) < 0.01:
        return [orthogonalize(prefix + [lead, point])]
    return [orthogonalize(prefix + [elbow, lead, point])
            for elbow in ((target[0], lead[1]), (lead[0], target[1]))]


def swap_fanout_pairs(paths, endpoints, blocks, bands):
    """同模块同面的扇出对：同时交换端口位置与引出车道，消掉近端交叉。"""
    evaluator = PathEvaluator(paths)

    def groups():
        result = {}
        for edge_id, points in paths.items():
            source, target = endpoints[edge_id]
            for at_start, owner, point, lead in (
                    (True, source, points[0], points[1]),
                    (False, target, points[-1], points[-2])):
                face = face_of(owner, point)
                result.setdefault((owner["id"], face, at_start), []).append(
                    (edge_id, point, lead))
        return result

    def build(paths_current, edge_id, along, lane, at_start):
        source, target = endpoints[edge_id]
        points = paths_current[edge_id]
        point = points[0] if at_start else points[-1]
        owner = source if at_start else target
        face = face_of(owner, point)
        if face in ("W", "E"):
            square_x = owner["x"] - SNAP if face == "W" else owner["x"] + owner["w"] + SNAP
            min_lane = square_x - LEAD if face == "W" else square_x + LEAD
            lane = min(lane, min_lane) if face == "W" else max(lane, min_lane)
            new_point = (square_x, along)
            new_lead = (lane, along)
        else:
            square_y = owner["y"] - SNAP if face == "N" else owner["y"] + owner["h"] + SNAP
            min_lane = square_y - LEAD if face == "N" else square_y + LEAD
            lane = min(lane, min_lane) if face == "N" else max(lane, min_lane)
            new_point = (along, square_y)
            new_lead = (along, lane)
        if at_start:
            joins = []
            for k in (2, 3):
                if k < len(points):
                    joins += join_start_path(points, new_point, new_lead, k)
        else:
            joins = []
            for k in (len(points) - 3, len(points) - 4):
                if 0 <= k < len(points) - 1:
                    joins += join_end_path(points, new_point, new_lead, k)
        return joins

    for _ in range(4):
        improved = False
        for (owner_id, face, at_start), group in groups().items():
            if len(group) < 2:
                continue
            name = next(block["name"] for block in blocks if block["id"] == owner_id)
            for first_index in range(len(group)):
                for second_index in range(first_index + 1, len(group)):
                    first_id, first_point, first_lead = group[first_index]
                    second_id, second_point, second_lead = group[second_index]
                    pair_before = crossings_between(paths, first_id, second_id)
                    if pair_before == 0:
                        continue
                    if face in ("W", "E"):
                        along_first, lane_first = first_point[1], first_lead[0]
                        along_second, lane_second = second_point[1], second_lead[0]
                    else:
                        along_first, lane_first = first_point[0], first_lead[1]
                        along_second, lane_second = second_point[0], second_lead[1]
                    current_total, _, current_conf, _ = evaluator.score(paths)
                    best = None
                    for first_path in build(paths, first_id, along_second, lane_second, at_start):
                        if not valid_path(first_path, *endpoints[first_id], blocks, bands):
                            continue
                        for second_path in build(paths, second_id, along_first, lane_first, at_start):
                            if not valid_path(second_path, *endpoints[second_id], blocks, bands):
                                continue
                            trial = dict(paths)
                            trial[first_id] = first_path
                            trial[second_id] = second_path
                            pair_after = crossings_between(trial, first_id, second_id)
                            if pair_after >= pair_before:
                                continue
                            total, _, conf, _ = evaluator.score(trial)
                            if total > current_total:
                                continue
                            if conf > current_conf:
                                repaired = enforce_parallel_gap(trial, endpoints, blocks, bands)
                                total, _, conf, _ = evaluator.score(repaired)
                                if conf > current_conf or total > current_total:
                                    continue
                                trial = repaired
                            score = (pair_after, total, conf,
                                     round(sum(base.path_length(trial[e]) for e in
                                               (first_id, second_id)), 1))
                            if best is None or score < best[0]:
                                best = (score, trial)
                    if best is not None:
                        score, trial = best
                        changes = {edge_id: trial[edge_id]
                                   for edge_id in (first_id, second_id)}
                        evaluator.apply(changes)
                        paths.update(changes)
                        print(f"扇出换位 {name} {face} 面：{first_id}/{second_id} "
                              f"交叉 {pair_before} → {score[0]}，总交叉 → {score[1]}")
                        improved = True
                        break
                if improved:
                    break
            if improved:
                break
        if not improved:
            break
    return paths


def slide_fanout_ports(paths, endpoints, blocks, bands):
    """同面成对端口联动上下移动，优先减少总拐弯。"""
    evaluator = PathEvaluator(paths)

    def candidates(points, at_start, block, face, along):
        if face in ("W", "E"):
            lo, high = block["y"] + 7.0, block["y"] + block["h"] - 7.0
            axis = 1
        else:
            lo, high = block["x"] + 7.0, block["x"] + block["w"] - 7.0
            axis = 0
        rest = points[2:] if at_start else points[:-2]
        values = {round(item[axis], 2) for item in rest
                  if lo <= item[axis] <= high}
        for step in (-32, -24, -16, -8, 8, 16, 24, 32):
            value = along + step
            if lo <= value <= high:
                values.add(round(value, 2))
        return sorted(values)

    def ports_on_face(block, face):
        result = []
        for edge_id, points in paths.items():
            source, target = endpoints[edge_id]
            for at_start, owner, point in ((True, source, points[0]),
                                           (False, target, points[-1])):
                if owner is block and face_of(block, point) == face:
                    result.append((edge_id, at_start,
                                   point[1] if face in ("W", "E") else point[0]))
        return result

    for _ in range(4):
        improved = False
        for block in blocks:
            for face in ("W", "E", "N", "S"):
                group = ports_on_face(block, face)
                if len(group) < 2:
                    continue
                for first_index in range(len(group)):
                    for second_index in range(first_index + 1, len(group)):
                        first_id, first_at, first_along = group[first_index]
                        second_id, second_at, second_along = group[second_index]
                        others = [value for edge_id, at, value in group
                                  if (edge_id, at) not in
                                  ((first_id, first_at), (second_id, second_at))]
                        current_total, _, current_conf, current_bends = evaluator.score(paths)
                        best = None
                        for first_value in candidates(paths[first_id], first_at,
                                                       block, face, first_along):
                            if abs(first_value - first_along) < 0.5:
                                continue
                            if any(abs(first_value - value) < 9.0 for value in others):
                                continue
                            first_path = reanchor_endpoint(paths[first_id], block,
                                                           first_at, first_value)
                            if first_path is None or not valid_path(
                                    first_path, *endpoints[first_id], blocks, bands):
                                continue
                            for second_value in candidates(paths[second_id], second_at,
                                                            block, face, second_along):
                                if abs(second_value - second_along) < 0.5:
                                    continue
                                if abs(first_value - second_value) < 9.0:
                                    continue
                                if any(abs(second_value - value) < 9.0
                                       for value in others):
                                    continue
                                second_path = reanchor_endpoint(
                                    paths[second_id], block, second_at, second_value)
                                if second_path is None or not valid_path(
                                        second_path, *endpoints[second_id],
                                        blocks, bands):
                                    continue
                                trial = dict(paths)
                                trial[first_id] = first_path
                                trial[second_id] = second_path
                                total, _, conf, bends = evaluator.score(trial)
                                if bends >= current_bends or total > current_total:
                                    continue
                                if conf > current_conf:
                                    repaired = enforce_parallel_gap(
                                        trial, endpoints, blocks, bands)
                                    total, _, conf, bends = evaluator.score(repaired)
                                    if conf > current_conf or total > current_total:
                                        continue
                                    trial = repaired
                                score = (bends, total, conf,
                                         round(base.path_length(first_path) +
                                               base.path_length(second_path), 1))
                                if best is None or score < best[0]:
                                    best = (score, trial)
                        if best is not None:
                            score, trial = best
                            changes = {edge_id: trial[edge_id]
                                       for edge_id in (first_id, second_id)}
                            evaluator.apply(changes)
                            paths.update(changes)
                            print(f"端口成对滑动 {block['name']} {face} 面："
                                  f"{first_id}/{second_id}，总拐弯 "
                                  f"{current_bends} → {score[0]}")
                            improved = True
                            break
                    if improved:
                        break
                if improved:
                    break
            if improved:
                break
        if not improved:
            break
    return paths


def slide_ports(paths, endpoints, blocks, bands):
    """端口沿所在面上下滑动：优先减少拐弯，其次缩短线长。"""
    evaluator = PathEvaluator(paths)

    def other_ports(block, face, edge_id, at_start):
        result = []
        for other_id, points in paths.items():
            source, target = endpoints[other_id]
            for at, owner, point in ((True, source, points[0]),
                                     (False, target, points[-1])):
                if owner is block and face_of(block, point) == face                         and not (other_id == edge_id and at == at_start):
                    result.append(point[1] if face in ("W", "E") else point[0])
        return result

    for _ in range(12):
        improved = False
        for edge_id, points in list(paths.items()):
            source, target = endpoints[edge_id]
            for at_start, block, point in ((True, source, points[0]),
                                           (False, target, points[-1])):
                points = paths[edge_id]
                face = face_of(block, point)
                along = point[1] if face in ("W", "E") else point[0]
                if face in ("W", "E"):
                    lo, high = block["y"] + 7.0, block["y"] + block["h"] - 7.0
                else:
                    lo, high = block["x"] + 7.0, block["x"] + block["w"] - 7.0
                candidates = set()
                rest = points[2:] if at_start else points[:-2]
                for item in rest:
                    value = item[1] if face in ("W", "E") else item[0]
                    if lo <= value <= high:
                        candidates.add(round(value, 2))
                for step in (-32, -24, -16, -8, 8, 16, 24, 32):
                    value = along + step
                    if lo <= value <= high:
                        candidates.add(round(value, 2))
                other = points[-1] if at_start else points[0]
                value = other[1] if face in ("W", "E") else other[0]
                if lo <= value <= high:
                    candidates.add(round(value, 2))
                occupied = other_ports(block, face, edge_id, at_start)
                current_total, _, current_conf, _ = evaluator.score(paths)
                current_bends = len(points) - 2
                current_length = base.path_length(points)
                best = None
                for candidate_along in sorted(candidates):
                    if abs(candidate_along - along) < 0.5:
                        continue
                    if any(abs(candidate_along - value) < 9.0
                           for value in occupied):
                        continue
                    candidate = reanchor_endpoint(points, block, at_start,
                                                  candidate_along)
                    if candidate is None or not valid_path(
                            candidate, source, target, blocks, bands):
                        continue
                    if strict_lead_violations({edge_id: candidate},
                                               {edge_id: (source, target)}):
                        continue
                    trial = dict(paths)
                    trial[edge_id] = candidate
                    total, _, conf, _ = evaluator.score(trial)
                    if total > current_total or conf > current_conf:
                        continue
                    bends = len(candidate) - 2
                    length = base.path_length(candidate)
                    if bends > current_bends:
                        continue
                    if bends == current_bends and length + 2.0 >= current_length:
                        continue
                    score = (bends, round(length, 1), total, conf)
                    if best is None or score < best[0]:
                        best = (score, candidate_along, candidate)
                if best is not None:
                    score, candidate_along, candidate = best
                    evaluator.apply({edge_id: candidate})
                    paths[edge_id] = candidate
                    print(f"端口滑动 {block['name']} {face} 面："
                          f"y {along:.0f} → {candidate_along:.0f}，"
                          f"拐弯 {current_bends} → {score[0]}")
                    improved = True
                    break
            if improved:
                break
        if not improved:
            break
    return paths


def switch_faces(paths, endpoints, blocks, bands):
    """端点迎向对端换边：空间足够时改贴更近的面，减少拐弯。"""
    evaluator = PathEvaluator(paths)

    def block_by_id(block_id):
        return next(block for block in blocks if block["id"] == block_id)

    def join_start(points, point, lead, k):
        target = points[k]
        prefix = [point, lead]
        if abs(lead[0] - target[0]) < 0.01 or abs(lead[1] - target[1]) < 0.01:
            return [orthogonalize(prefix + points[k:])]
        return [orthogonalize(prefix + [elbow] + points[k:])
                for elbow in ((lead[0], target[1]), (target[0], lead[1]))]

    def join_end(points, point, lead, k):
        target = points[k]
        prefix = points[:k + 1]
        if abs(lead[0] - target[0]) < 0.01 or abs(lead[1] - target[1]) < 0.01:
            return [orthogonalize(prefix + [lead, point])]
        return [orthogonalize(prefix + [elbow, lead, point])
                for elbow in ((target[0], lead[1]), (lead[0], target[1]))]

    def candidates(points, block, at_start, other_point, other_block):
        center_x = block["x"] + block["w"] / 2.0
        center_y = block["y"] + block["h"] / 2.0
        dx = other_block["x"] + other_block["w"] / 2.0 - center_x
        dy = other_block["y"] + other_block["h"] / 2.0 - center_y
        order = sorted(
            [("E", dx, 1), ("W", -dx, 1), ("S", dy, 0), ("N", -dy, 0)],
            key=lambda item: -item[1])
        faces = [name for name, value, _ in order if value > 0][:2]
        for face in faces:
            if face in ("W", "E"):
                lo, high = block["y"] + 7.0, block["y"] + block["h"] - 7.0
                guides = [other_point[1], other_block["y"] + other_block["h"] / 2.0]
            else:
                lo, high = block["x"] + 7.0, block["x"] + block["w"] - 7.0
                guides = [other_point[0], other_block["x"] + other_block["w"] / 2.0]
            alones = []
            for guide in guides:
                alones.append(min(max(guide, lo), high))
            if face in ("N", "S"):
                band = title_band(block)
                for alone in list(alones):
                    if band[0] - 4.0 <= alone <= band[0] + band[2] + 4.0:
                        alones += [band[0] - 7.0, band[0] + band[2] + 7.0]
            alones = sorted({round(min(max(value, lo), high), 2) for value in alones})
            if face in ("W", "E"):
                square_x = block["x"] - SNAP if face == "W"                     else block["x"] + block["w"] + SNAP
                normal_x = -1.0 if face == "W" else 1.0
                for alone in alones:
                    point = (square_x, alone)
                    lead = (square_x + normal_x * LEAD, alone)
                    yield face, point, lead
            else:
                square_y = block["y"] - SNAP if face == "N"                     else block["y"] + block["h"] + SNAP
                normal_y = -1.0 if face == "N" else 1.0
                for alone in alones:
                    point = (alone, square_y)
                    lead = (alone, square_y + normal_y * LEAD)
                    yield face, point, lead

    def score(current_paths, edge_id, candidate):
        trial = dict(current_paths)
        trial[edge_id] = candidate
        total_cross, _, total_conf, _ = evaluator.score(trial)
        return (len(candidate) - 2, total_conf, total_cross,
                round(base.path_length(candidate), 1))

    for _ in range(3):
        changed = False
        for edge_id, points in list(paths.items()):
            source, target = endpoints[edge_id]
            current = score(paths, edge_id, points)
            for at_start, block, other_block, other_point, old_point in (
                    (True, source, target, points[-1], points[0]),
                    (False, target, source, points[0], points[-1])):
                if len(points) < 4:
                    continue
                old_face = face_of(block, old_point)
                best = None
                for face, point, lead in candidates(points, block, at_start,
                                                    other_point, other_block):
                    if face == old_face:
                        continue
                    joins = []
                    if at_start:
                        for k in (2, 3):
                            if k < len(points):
                                joins += join_start(points, point, lead, k)
                    else:
                        for k in (len(points) - 3, len(points) - 4):
                            if 0 <= k < len(points) - 1:
                                joins += join_end(points, point, lead, k)
                    for candidate in joins:
                        if not valid_path(candidate, source, target, blocks, bands):
                            continue
                        value = score(paths, edge_id, candidate)
                        if value[1] > current[1] or value[2] > current[2]:
                            continue
                        if value[0] >= current[0]:
                            if value[0] > current[0] or value[3] + 2.0 >= current[3]:
                                continue
                        if value >= current:
                            continue
                        if best is None or value < best[0]:
                            best = (value, candidate, face)
                if best is not None:
                    evaluator.apply({edge_id: best[1]})
                    paths[edge_id] = best[1]
                    current = best[0]
                    changed = True
                    print(f"换边 {block['name']} {best[2]} 面："
                          f"拐弯 {len(points) - 2} → {len(best[1]) - 2}，"
                          f"6px 冲突 {best[0][1]}，交叉 {best[0][2]}")
                    break
        if not changed:
            break
    return paths


def row_split(blocks):
    spans = sorted((block["y"], block["y"] + block["h"]) for block in blocks)
    best = None
    for index in range(len(spans) - 1):
        gap = spans[index + 1][0] - spans[index][1]
        if best is None or gap > best[0]:
            best = (gap, (spans[index][1] + spans[index + 1][0]) / 2.0)
    return best


def clear_vertical(block, x, y1, y2, blocks):
    low, high = min(y1, y2), max(y1, y2)
    for other in blocks:
        if other is block:
            continue
        if (other["x"] + 0.5 < x < other["x"] + other["w"] - 0.5
                and other["y"] + 0.5 < high and other["y"] + other["h"] - 0.5 > low):
            return False
    return True


def corridor_layout(blocks, bundles, pathes):
    """只重排跨行边；返回新的路径字典。"""
    if not pathes:
        return pathes
    gap, split_y = row_split(blocks)
    if gap <= 0:
        return pathes
    by_id = {block["id"]: block for block in blocks}
    top_ids = {block["id"] for block in blocks
               if block["y"] + block["h"] <= split_y}
    bottom_ids = {block["id"] for block in blocks if block["id"] not in top_ids}
    cross = [index for index, bundle in enumerate(bundles)
             if (bundle["from"] in top_ids) != (bundle["to"] in top_ids)]
    if not cross:
        return pathes

    top_bottom = max(by_id[i]["y"] + by_id[i]["h"] for i in top_ids)
    bottom_top = min(by_id[i]["y"] for i in bottom_ids)
    lane_high = bottom_top - 8.0
    lane_low = top_bottom + LEAD + 8.0
    available = max(0.0, lane_high - lane_low)
    step = min(LANE_GAP, available / max(1, len(cross) - 1)) if len(cross) > 1 else 0.0

    def top_of(index):
        bundle = bundles[index]
        return by_id[bundle["from"] if bundle["from"] in top_ids else bundle["to"]]

    def bottom_of(index):
        bundle = bundles[index]
        return by_id[bundle["from"] if bundle["from"] not in top_ids else bundle["to"]]

    # 上行模块底面若被同列模块挡住，改走左/右侧面。
    top_face = {}
    for index in cross:
        top = top_of(index)
        center = top["x"] + top["w"] / 2.0
        if clear_vertical(top, center, top["y"] + top["h"] + SNAP, lane_low, blocks):
            top_face[index] = "S"
    blocked = {}
    for index in cross:
        if top_face.get(index) == "S":
            continue
        blocked.setdefault(top_of(index)["id"], []).append(index)
    side_extra = {}
    for block_id, items in blocked.items():
        block = by_id[block_id]
        items.sort()
        for position, index in enumerate(items):
            side = "W" if position % 2 == 0 else "E"
            top_face[index] = side
            top_slot_y = block["y"] + block["h"] / 2.0 \
                + (position // 2 - (len(items) - 1) / 4.0) * LANE_GAP
            side_extra[index] = (side, top_slot_y, LANE_GAP * 2 + (position // 2) * LANE_GAP)

    top_x = {}
    s_edges = {}
    for index in cross:
        if top_face.get(index) == "S":
            s_edges.setdefault(top_of(index)["id"], []).append(index)
    for block_id, items in s_edges.items():
        block = by_id[block_id]
        items.sort(key=lambda index: (bottom_of(index)["x"] + bottom_of(index)["w"] / 2.0,
                                      index))
        count = len(items)
        step_slot = min(11.5, (block["w"] - 20.0) / max(1, count - 1))
        center = block["x"] + block["w"] / 2.0
        start = center - (count - 1) * step_slot / 2.0
        for offset, index in enumerate(items):
            top_x[index] = start + offset * step_slot

    bottom_side = {}
    for index in cross:
        bottom = bottom_of(index)
        top = top_of(index)
        anchor = top_x.get(index, top["x"] + top["w"] / 2.0)
        bottom_side[index] = "E" if anchor >= bottom["x"] + bottom["w"] / 2.0 else "W"
    bottom_slots = {}
    for index in cross:
        bottom_slots.setdefault(bottom_of(index)["id"], []).append(index)
    bottom_y = {}
    trunk_extra = {}
    for block_id, items in bottom_slots.items():
        block = by_id[block_id]
        for side in ("W", "E"):
            side_items = [index for index in items if bottom_side[index] == side]
            side_items.sort(key=lambda index: (top_x.get(index, 0.0), index))
            for offset, index in enumerate(side_items):
                bottom_y[index] = block["y"] + 26.0 + offset * LANE_GAP
                trunk_extra[index] = offset * LANE_GAP

    def build(order):
        lanes = {index: lane_low + position * step
                 for position, index in enumerate(order)}
        result = {}
        for index in cross:
            bundle = bundles[index]
            top = top_of(index)
            bottom = bottom_of(index)
            lane = lanes[index]
            face = top_face[index]
            if face == "S":
                x_top = top_x[index]
                top_points = [
                    (x_top, top["y"] + top["h"] + SNAP),
                    (x_top, top["y"] + top["h"] + SNAP + LEAD),
                    (x_top, lane),
                ]
            else:
                _, y_side, offset = side_extra[index]
                if face == "W":
                    x_square = top["x"] - SNAP
                    x_escape = top["x"] - SNAP - LEAD - offset
                else:
                    x_square = top["x"] + top["w"] + SNAP
                    x_escape = top["x"] + top["w"] + SNAP + LEAD + offset
                top_points = [(x_square, y_side), (x_escape, y_side),
                              (x_escape, lane)]
            side = bottom_side[index]
            x_square_b = (bottom["x"] - SNAP if side == "W"
                          else bottom["x"] + bottom["w"] + SNAP)
            x_trunk = (bottom["x"] - SNAP - LEAD - trunk_extra[index]
                       if side == "W"
                       else bottom["x"] + bottom["w"] + SNAP + LEAD + trunk_extra[index])
            y_bottom = bottom_y[index]
            path = top_points + [(x_trunk, lane), (x_trunk, y_bottom),
                                 (x_square_b, y_bottom)]
            if bundle["from"] in bottom_ids:
                path.reverse()
            result[f"m{index}"] = orthogonalize(path)
        return result

    def score(paths):
        merged = dict(pathes)
        merged.update(paths)
        title = sum(len(path_hits_band(points, [title_band(block) for block in blocks]))
                    for points in paths.values())
        conflicts = len(base.line_conflicts(merged))
        crossings = base.crossing_count(merged)
        length = sum(abs(b[0] - a[0]) + abs(b[1] - a[1])
                     for points in paths.values()
                     for a, b in zip(points, points[1:]))
        return (title, conflicts, crossings, round(length, 1))

    orders = sorted({tuple(sorted(cross, key=key))
                     for key in (
                         lambda index: top_x.get(index, 0.0),
                         lambda index: (bottom_side[index], bottom_y[index]),
                         lambda index: (top_x.get(index, 0.0) + bottom_y[index]),
                     )})
    best = None
    for order in orders:
        candidate = build(order)
        current = score(candidate)
        if best is None or current < best[0]:
            best = (current, candidate)
    if not best:
        return pathes
    merged = dict(pathes)
    merged.update(best[1])
    return merged

def main():
    parser = argparse.ArgumentParser(description="ELK 快速后处理")
    parser.add_argument("layout")
    parser.add_argument("ours")
    parser.add_argument("output")
    parser.add_argument("suffix", nargs="?", default=" · ELK 后处理")
    parser.add_argument("--no-switch-faces", action="store_true",
                        help="关闭端点迎向换边，用于前后对照")
    parser.add_argument("--legacy", action="store_true",
                        help="关闭模块上下对齐，保留端口全排列（旧行为）")
    parser.add_argument("--no-align-y", action="store_true",
                        help="关闭模块上下对齐")
    parser.add_argument("--fast-ports", action="store_true",
                        help="端口只排序/两两交换，不做全排列（更快但可能更多交叉）")
    args = parser.parse_args()

    layout = load_json(args.layout)
    ours = load_json(args.ours)
    names = {str(node["index"]): node.get("module", str(node["index"]))
             for node in ours.get("nodes", [])}
    blocks = blocks_from(layout, names)
    shrink_low_port_modules(blocks, [bundle for bundle in ours.get("bundles", [])
                                     if bundle.get("kind") == 0], layout)
    by_id = {block["id"]: block for block in blocks}
    bundles = [bundle for bundle in ours.get("bundles", [])
               if bundle.get("kind") == 0]
    bands = [title_band(block) for block in blocks]

    paths = {}
    endpoints = {}
    for index, bundle in enumerate(bundles):
        edge_id = f"m{index}"
        edge = layout["edges"][index]
        points = []
        for section in edge["sections"]:
            if not points:
                points.append((section["startPoint"]["x"], section["startPoint"]["y"]))
            points += [(b["x"], b["y"]) for b in section.get("bendPoints", [])]
            points.append((section["endPoint"]["x"], section["endPoint"]["y"]))
        source, target = by_id[bundle["from"]], by_id[bundle["to"]]
        points = snap_path(points, source, target)
        paths[edge_id] = points
        endpoints[edge_id] = (source, target)

    paths = corridor_layout(blocks, bundles, paths)

    for edge_id, (source, target) in endpoints.items():
        if edge_id not in paths:
            continue
        points = paths[edge_id]
        points = enforce_lead(points, source, True)
        points = enforce_lead(points, target, False)
        paths[edge_id] = fix_title_hits(points, bands, blocks, source, target)
    paths = resolve_conflicts(paths, endpoints, blocks, bands)
    for _ in range(4):
        before = len(line_conflicts_gap(paths))
        paths = separate_clusters(paths, endpoints, blocks, bands)
        if len(line_conflicts_gap(paths)) >= before:
            break
    paths = resolve_clearance(paths, endpoints, blocks, bands)
    exhaustive = not args.fast_ports
    if not args.legacy and not args.no_align_y:
        paths = align_modules_vertically(paths, endpoints, blocks, bands)
    paths = reorder_ports(paths, endpoints, blocks, bands, exhaustive=exhaustive)
    paths = enforce_parallel_gap(paths, endpoints, blocks, bands)
    bends_before = sum(len(points) - 2 for points in paths.values())
    print(f"换边前：总拐弯 {bends_before}，交叉 {base.crossing_count(paths)}，"
          f"6px 冲突 {len(line_conflicts_gap(paths))}")
    if not args.no_switch_faces:
        paths = switch_faces(paths, endpoints, blocks, bands)
    paths = reorder_ports(paths, endpoints, blocks, bands, exhaustive=exhaustive)
    paths = enforce_parallel_gap(paths, endpoints, blocks, bands)
    paths = swap_fanout_pairs(paths, endpoints, blocks, bands)
    paths = enforce_parallel_gap(paths, endpoints, blocks, bands)
    paths = reorder_ports(paths, endpoints, blocks, bands, exhaustive=exhaustive)
    paths = enforce_parallel_gap(paths, endpoints, blocks, bands)
    paths = slide_fanout_ports(paths, endpoints, blocks, bands)
    paths = slide_ports(paths, endpoints, blocks, bands)
    paths = enforce_parallel_gap(paths, endpoints, blocks, bands)
    bends_after = sum(len(points) - 2 for points in paths.values())
    print(f"换边后：总拐弯 {bends_after}，交叉 {base.crossing_count(paths)}，"
          f"6px 冲突 {len(line_conflicts_gap(paths))}，"
          f"反向边对交叉 {reverse_pair_total(paths, endpoints)}")

    conflicts = base.line_conflicts(paths)
    conflicts6 = line_conflicts_gap(paths)
    overlaps = sum(1 for conflict in conflicts if conflict[0] == "overlap")
    parallel = len(conflicts) - overlaps
    leads = strict_lead_violations(paths, endpoints)
    hairpins = base.hairpin_conflicts_paths(paths)
    violations, _ = base.count_metrics(paths, blocks, bands)
    title_hits = sum(len(path_hits_band(points, bands)) for points in paths.values())
    overlaps6 = sum(1 for c in conflicts6 if c[0] == "overlap")
    parallel6 = len(conflicts6) - overlaps6
    print(f"A11(8px)：重叠 {overlaps}，平行净距不足 {parallel}")
    print(f"A11(6px)：重叠 {overlaps6}，平行净距不足 {parallel6}")
    for conflict in conflicts6[:5]:
        print("  A11(6px) 示例：", conflict)
    clearance = module_clearance_hits(paths, endpoints, blocks)
    print(f"A12：违规 {len(leads)}；发卡 {len(hairpins)}；"
          f"标题穿越 {title_hits}；模块净距不足 {len(clearance)}；"
          f"净距违规线 {violations}；全图交叉 {base.crossing_count(paths)}")
    for item in clearance[:5]:
        print("  模块净距示例：", item)
    for violation in leads[:5]:
        print("  A12 示例：", violation)

    normalized = copy.deepcopy(layout)
    for child in normalized.get("children", []):
        block = by_id.get(int(child["id"]))
        if block is not None:
            child["height"] = block["h"]
    normalized["edges"] = []
    for index, bundle in enumerate(bundles):
        points = paths[f"m{index}"]
        normalized["edges"].append({
            "id": f"m{index}",
            "sections": [{
                "startPoint": {"x": points[0][0], "y": points[0][1]},
                "bendPoints": [{"x": x, "y": y} for x, y in points[1:-1]],
                "endPoint": {"x": points[-1][0], "y": points[-1][1]},
            }],
        })

    io_modules = sorted({bundle[key] for bundle in ours.get("bundles", [])
                         if bundle.get("kind") in (1, 2)
                         for key in ("from", "to") if bundle[key] >= 0})

    def render(layout_path, output_path):
        process = subprocess.run(
            [sys.executable, str(base.TARGET_RENDERER), str(layout_path),
             args.ours, str(output_path), args.suffix],
            capture_output=True, text=True)
        return process.returncode, process.stdout, process.stderr

    with tempfile.TemporaryDirectory(prefix="svedit-elk-post-") as temp_dir:
        work_dir = Path(temp_dir)
        layout_path = work_dir / "elk-post.json"
        layout_path.write_text(json.dumps(normalized), encoding="utf-8")
        code, stdout, stderr = render(layout_path, args.output)
        # IO 条仍在标题带内时，逐个尝试把该模块的 Top 侧让开。
        if code == 0 and "穿越 0 处" not in stdout:
            for module_id in io_modules:
                for child in normalized["children"]:
                    if int(child["id"]) == module_id:
                        child["avoid"] = ["Top"]
                layout_path.write_text(json.dumps(normalized), encoding="utf-8")
                candidate = work_dir / f"candidate-{module_id}.svg"
                code2, stdout2, stderr2 = render(layout_path, candidate)
                if code2 == 0 and "穿越 0 处" in stdout2:
                    Path(args.output).write_bytes(candidate.read_bytes())
                    stdout, stderr = stdout2, stderr2
                    print(f"IO 条让开 Top：模块 {module_id}")
                    break
                for child in normalized["children"]:
                    if int(child["id"]) == module_id:
                        child.pop("avoid", None)
        if stdout:
            print(stdout, end="")
        if stderr:
            print(stderr, end="", file=sys.stderr)

    # 本阶段只把“标题穿越 + A12 引出”作为失败条件；A11 作为后续优化项报告。
    title_clear = "穿越 0 处" in stdout
    failed = (leads or hairpins or title_hits or clearance
              or conflicts6 or not title_clear)
    return code or (1 if failed else 0)


if __name__ == "__main__":
    sys.exit(main())
