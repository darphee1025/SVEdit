#!/usr/bin/env python3
"""OGDF 快速风格：OGDF 布局后处理适配器，复用模块图目标风格渲染器。

OGDF 的 FastHierarchyLayout 会产生斜线、贴块中段和标题带穿越，因此这里只负责
把布局整理成目标规格可接受的正交折线；端口方块、IO 条、箭头、配色和 A1-A10
断言全部交给 tools/render_target_style.py，避免维护两份渲染器。

用法：
    render_ogdf_style.py <ogdf-layout.json> <ours-layout.json> <out.svg> [标题后缀]

可选：
    --verbose   打印单轮后处理指标。
"""

import argparse
import copy
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

TARGET_RENDERER = Path(__file__).with_name("render_target_style.py")
TITLE_H = 24.0
CLEAR = 24.0
TITLE_CLEAR = 4.0
OUTER_MARGIN = 80.0
EPS = 0.01
LINE_WIDTH = 1.7
LINE_GAP_MIN = 8.0
MIN_CENTER_GAP = LINE_WIDTH + LINE_GAP_MIN
LEAD_OUT_MIN = 13.0
HAIRPIN_GAP = 40.0
MAX_SEPARATION_STEPS = 80
VERBOSE = False


def load_json(path):
    try:
        with open(path, encoding="utf-8") as handle:
            return json.load(handle)
    except (OSError, json.JSONDecodeError) as exc:
        raise SystemExit(f"读取失败 {path}: {exc}") from exc


def block_rect(block):
    return (block["x"], block["y"], block["w"], block["h"])


def inflate(rect, amount):
    return (rect[0] - amount, rect[1] - amount,
            rect[2] + 2.0 * amount, rect[3] + 2.0 * amount)


def rects_overlap(a, b):
    return (a[0] < b[0] + b[2] and a[0] + a[2] > b[0]
            and a[1] < b[1] + b[3] and a[1] + a[3] > b[1])


def segment_rect(a, b, half_width=0.8):
    return (min(a[0], b[0]) - half_width, min(a[1], b[1]) - half_width,
            abs(b[0] - a[0]) + 2.0 * half_width,
            abs(b[1] - a[1]) + 2.0 * half_width)


def path_length(points):
    return sum(abs(b[0] - a[0]) + abs(b[1] - a[1])
               for a, b in zip(points, points[1:]))


def hairpin_conflicts(points, min_gap=HAIRPIN_GAP):
    """检测同一条线的近距反向平行段（发卡弯）。"""
    segments = list(zip(points, points[1:]))
    result = []
    for first_index, first in enumerate(segments):
        first_axis = segment_axis(first)
        if first_axis is None:
            continue
        first_lo, first_hi = projection(first, first_axis)
        first_delta = (first[1][0] - first[0][0]) if first_axis == "h" \
            else (first[1][1] - first[0][1])
        for second_index in range(first_index + 1, len(segments)):
            second = segments[second_index]
            if segment_axis(second) != first_axis:
                continue
            second_lo, second_hi = projection(second, first_axis)
            if min(first_hi, second_hi) - max(first_lo, second_lo) <= 0.8:
                continue
            second_delta = (second[1][0] - second[0][0]) if first_axis == "h" \
                else (second[1][1] - second[0][1])
            if first_delta * second_delta >= 0.0:
                continue
            if first_axis == "h":
                gap = abs(first[0][1] - second[0][1])
            else:
                gap = abs(first[0][0] - second[0][0])
            if gap < min_gap:
                result.append((first_index, second_index, first, second, gap))
    return result


def deduplicate(points):
    result = []
    for point in points:
        point = (float(point[0]), float(point[1]))
        if not result or math.hypot(point[0] - result[-1][0],
                                    point[1] - result[-1][1]) > EPS:
            result.append(point)
    return result


def simplify(points):
    points = deduplicate(points)
    if len(points) < 3:
        return points
    result = [points[0]]
    for index in range(1, len(points) - 1):
        a, b, c = result[-1], points[index], points[index + 1]
        collinear_x = abs(a[0] - b[0]) <= EPS and abs(b[0] - c[0]) <= EPS
        collinear_y = abs(a[1] - b[1]) <= EPS and abs(b[1] - c[1]) <= EPS
        if not collinear_x and not collinear_y:
            result.append(b)
    result.append(points[-1])
    return result


def orthogonalize(points):
    """对角段插入一个直角肘；水平优先，与旧实验保持一致。"""
    points = simplify(points)
    if len(points) < 2:
        return points
    result = [points[0]]
    for point in points[1:]:
        previous = result[-1]
        if abs(previous[0] - point[0]) > EPS and abs(previous[1] - point[1]) > EPS:
            elbow = (point[0], previous[1])
            if math.hypot(elbow[0] - previous[0], elbow[1] - previous[1]) > EPS:
                result.append(elbow)
        result.append(point)
    return simplify(result)


def face_of(block, point):
    distances = {
        "W": abs(point[0] - block["x"]),
        "E": abs(point[0] - (block["x"] + block["w"])),
        "N": abs(point[1] - block["y"]),
        "S": abs(point[1] - (block["y"] + block["h"])),
    }
    return min(distances, key=distances.get)


def attached_block(point, blocks):
    for block in blocks:
        if (block["x"] - 8 <= point[0] <= block["x"] + block["w"] + 8
                and block["y"] - 8 <= point[1] <= block["y"] + block["h"] + 8):
            return block
    return None


def title_band(block):
    width = min(block["w"] - 8.0, max(24.0, len(block["name"]) * 8.0 + 6.0))
    return (block["x"] + block["w"] / 2.0 - width / 2.0,
            block["y"] - TITLE_H, width, TITLE_H)


def path_violations(points, blocks, bands, block_clear=CLEAR,
                    title_clear=TITLE_CLEAR):
    """返回 [(段下标, 障碍矩形)]；首末段只检查非附着块，避免禁止正常接入。"""
    result = []
    if len(points) < 2:
        return result
    head_block = attached_block(points[0], blocks)
    tail_block = attached_block(points[-1], blocks)
    last = len(points) - 2
    for index, (a, b) in enumerate(zip(points, points[1:])):
        segment = segment_rect(a, b)
        for block in blocks:
            if index == 0 and block is head_block:
                continue
            if index == last and block is tail_block:
                continue
            clearance = block_clear
            # A12 允许引出后沿本模块平行走 12px；接入块相邻段不再要求 24px，
            # 仍保持 8px，避免贴边。无关模块继续使用完整净距。
            if ((block is head_block and index == 1)
                    or (block is tail_block and index == last - 1)):
                clearance = min(clearance, LINE_GAP_MIN)
            if rects_overlap(segment, inflate(block_rect(block), clearance)):
                result.append((index, block_rect(block)))
        for band in bands:
            if rects_overlap(segment, inflate(band, title_clear)):
                result.append((index, band))
    return result


def count_metrics(paths, blocks, bands):
    violations = sum(1 for points in paths.values()
                     if path_violations(points, blocks, bands))
    title_hits = 0
    for points in paths.values():
        last = len(points) - 2
        for index, (a, b) in enumerate(zip(points, points[1:])):
            if index in (0, last):
                continue
            segment = segment_rect(a, b)
            title_hits += sum(1 for band in bands
                              if rects_overlap(segment, inflate(band, TITLE_CLEAR)))
    return violations, title_hits


def fix_title_endpoints(paths, blocks, bands):
    bands_by_block = {id(block): band for block, band in zip(blocks, bands)}
    for edge_id in paths:
        for end in (0, -1):
            points = paths[edge_id]
            if len(points) < 2:
                break
            point = points[end]
            block = attached_block(point, blocks)
            if block is None:
                continue
            band = bands_by_block[id(block)]
            face = face_of(block, point)
            if face in ("W", "E") and band[1] < point[1] < band[1] + band[3]:
                y = block["y"] + TITLE_H + 4.0
                x = block["x"] - 6.0 if face == "W" else block["x"] + block["w"] + 6.0
                points[end] = (x, y)
                paths[edge_id] = orthogonalize(points)
            elif face == "N" and band[0] < point[0] < band[0] + band[2]:
                y = block["y"] + 28.0
                attach = (block["x"] - 6.0, y)
                lane_x = block["x"] - 28.0
                if end == 0:
                    inward = points[1]
                    points[:] = [attach, (lane_x, y), (lane_x, inward[1]),
                                 inward] + points[2:]
                else:
                    inward = points[-2]
                    points[:] = points[:-2] + [(lane_x, inward[1]),
                                               (lane_x, y), attach]
                paths[edge_id] = orthogonalize(points)


def shift_candidates(points, violation):
    """为一条违规中段生成“垂直平移该段”的候选路径。"""
    index, obstacle = violation
    a, b = points[index], points[index + 1]
    horizontal = abs(a[1] - b[1]) <= EPS
    coordinates = []
    if horizontal:
        for value in (obstacle[1] - CLEAR - 2.0,
                      obstacle[1] + obstacle[3] + CLEAR + 2.0,
                      a[1] - CLEAR, a[1] + CLEAR):
            if value not in coordinates:
                coordinates.append(value)
    else:
        for value in (obstacle[0] - CLEAR - 2.0,
                      obstacle[0] + obstacle[2] + CLEAR + 2.0,
                      a[0] - CLEAR, a[0] + CLEAR):
            if value not in coordinates:
                coordinates.append(value)
    result = []
    for coordinate in coordinates:
        if horizontal:
            replacement = [(a[0], coordinate), (b[0], coordinate)]
        else:
            replacement = [(coordinate, a[1]), (coordinate, b[1])]
        result.append(orthogonalize(points[:index] + replacement + points[index + 2:]))
    return result


def audit_and_shift(paths, blocks, bands):
    for edge_id, points in paths.items():
        violations = path_violations(points, blocks, bands)
        # 首末段承载接入点，不能整体平移；否则端点会脱离模块。
        violations = [item for item in violations
                      if item[0] not in (0, len(points) - 2)]
        if not violations:
            continue
        index, obstacle = violations[0]
        best = None
        best_score = None
        for candidate in shift_candidates(points, (index, obstacle)):
            remaining = len(path_violations(candidate, blocks, bands))
            score = (remaining, path_length(candidate))
            if best_score is None or score < best_score:
                best, best_score = candidate, score
        if best is not None and best_score[0] < len(violations):
            paths[edge_id] = best


def outer_detour(points, blocks, bands):
    if not path_violations(points, blocks, bands) or len(points) < 2:
        return points
    start, end = points[0], points[-1]
    horizontal_lanes = {
        min(block["y"] for block in blocks) - OUTER_MARGIN,
        max(block["y"] + block["h"] for block in blocks) + OUTER_MARGIN,
    }
    vertical_lanes = {
        min(block["x"] for block in blocks) - OUTER_MARGIN,
        max(block["x"] + block["w"] for block in blocks) + OUTER_MARGIN,
    }
    # 同时尝试障碍物旁边的局部车道，避免相邻模块的短线绕到整幅图外圈。
    for block in blocks:
        horizontal_lanes.add(block["y"] - CLEAR - 2.0)
        horizontal_lanes.add(block["y"] + block["h"] + CLEAR + 2.0)
        vertical_lanes.add(block["x"] - CLEAR - 2.0)
        vertical_lanes.add(block["x"] + block["w"] + CLEAR + 2.0)
    offsets = (CLEAR, -CLEAR, 40.0, -40.0, 80.0, -80.0, 140.0, -140.0)
    candidates = []
    for lane in sorted(horizontal_lanes):
        for sx in (start[0], *(start[0] + delta for delta in offsets)):
            for tx in (end[0], *(end[0] + delta for delta in offsets)):
                candidates.append([start, (sx, start[1]), (sx, lane),
                                   (tx, lane), (tx, end[1]), end])
    for lane in sorted(vertical_lanes):
        for sy in (start[1], *(start[1] + delta for delta in offsets)):
            for ty in (end[1], *(end[1] + delta for delta in offsets)):
                candidates.append([start, (lane, start[1]), (lane, sy),
                                   (lane, ty), (end[0], ty), end])
    valid = []
    for candidate in candidates:
        candidate = orthogonalize(candidate)
        if (not path_violations(candidate, blocks, bands)
                and not hairpin_conflicts(candidate)):
            valid.append(candidate)
    return min(valid, key=path_length) if valid else points


def enforce_perpendicular_attach(points, blocks, bands):
    if len(points) < 2:
        return points
    for at_head in (True, False):
        endpoint = points[0] if at_head else points[-1]
        block = attached_block(endpoint, blocks)
        if block is None:
            continue
        face = face_of(block, endpoint)
        inward = points[1] if at_head else points[-2]
        face_horizontal = face in ("W", "E")
        if face_horizontal and abs(endpoint[1] - inward[1]) <= EPS:
            continue
        if not face_horizontal and abs(endpoint[0] - inward[0]) <= EPS:
            continue
        if face_horizontal:
            x = endpoint[0] + (-CLEAR if face == "W" else CLEAR)
            jog = [(x, endpoint[1]), (x, inward[1])]
        else:
            y = endpoint[1] + (-CLEAR if face == "N" else CLEAR)
            jog = [(inward[0], y), (endpoint[0], y)]
        if at_head:
            candidate = [endpoint, *jog, inward, *points[2:]]
        else:
            candidate = [*points[:-2], *reversed(jog), endpoint]
        candidate = orthogonalize(candidate)
        if not path_violations(candidate, blocks, bands):
            points = candidate
    return points


def snap_endpoints(paths, blocks, endpoint_blocks):
    """把接入点收束到逻辑端点的块面，避免折线端点脱离模块。"""
    for edge_id, points in paths.items():
        changed = False
        blocks_for_edge = endpoint_blocks.get(edge_id)
        if not blocks_for_edge:
            continue
        for end, block in zip((0, -1), blocks_for_edge):
            point = points[end]
            if block is None:
                continue
            # 离角至少 10px，确保目标渲染器按最近边判定时不会落到错误的贴面。
            x = min(max(point[0], block["x"] + 10.0), block["x"] + block["w"] - 10.0)
            y = min(max(point[1], block["y"] + 10.0), block["y"] + block["h"] - 10.0)
            candidates = [
                ("W", abs(point[0] - block["x"]), (block["x"] - 6.0, y)),
                ("E", abs(point[0] - (block["x"] + block["w"])),
                 (block["x"] + block["w"] + 6.0, y)),
                ("N", abs(point[1] - block["y"]), (x, block["y"] - 6.0)),
                ("S", abs(point[1] - (block["y"] + block["h"])),
                 (x, block["y"] + block["h"] + 6.0)),
            ]
            snap = min(candidates, key=lambda item: item[1])[2]
            if math.hypot(point[0] - snap[0], point[1] - snap[1]) <= EPS:
                continue
            # 端点沿面移动几像素时，平移相邻车道而不是补一个小横段，
            # 否则会出现“向下-横移几像素-向上”的发卡弯。
            if len(points) >= 3:
                adjacent_index = 1 if end == 0 else -2
                adjacent = points[adjacent_index]
                if (abs(adjacent[0] - point[0]) <= EPS
                        and abs(snap[0] - point[0]) > EPS):
                    points[adjacent_index] = (snap[0], adjacent[1])
                elif (abs(adjacent[1] - point[1]) <= EPS
                        and abs(snap[1] - point[1]) > EPS):
                    points[adjacent_index] = (adjacent[0], snap[1])
            points[end] = snap
            changed = True
        if changed:
            paths[edge_id] = orthogonalize(points)


def segment_axis(segment):
    a, b = segment
    horizontal = abs(a[1] - b[1]) <= EPS
    vertical = abs(a[0] - b[0]) <= EPS
    return "h" if horizontal and not vertical else ("v" if vertical else None)


def projection(segment, axis):
    a, b = segment
    values = (a[0], b[0]) if axis == "h" else (a[1], b[1])
    return min(values), max(values)


def shares_endpoint(first, second):
    return any(math.hypot(a[0] - b[0], a[1] - b[1]) <= 0.8
               for a in first for b in second)


def line_conflicts(paths):
    """返回不同折线之间的 A11 冲突，首末相接的扇出不按间距违规处理。"""
    conflicts = []
    entries = list(paths.items())
    for first_index in range(len(entries)):
        first_id, first_points = entries[first_index]
        for second_index in range(first_index + 1, len(entries)):
            second_id, second_points = entries[second_index]
            for first_seg_index, first in enumerate(zip(first_points, first_points[1:])):
                first_axis = segment_axis(first)
                if first_axis is None:
                    continue
                for second_seg_index, second in enumerate(zip(second_points,
                                                              second_points[1:])):
                    if segment_axis(second) != first_axis:
                        continue
                    lo1, hi1 = projection(first, first_axis)
                    lo2, hi2 = projection(second, first_axis)
                    overlap = min(hi1, hi2) - max(lo1, lo2)
                    if overlap <= 0.8:
                        continue
                    if first_axis == "h":
                        center_gap = abs(first[0][1] - second[0][1])
                    else:
                        center_gap = abs(first[0][0] - second[0][0])
                    if center_gap < LINE_WIDTH:
                        conflicts.append(("overlap", first_id, first_seg_index,
                                          first, second_id, second_seg_index, second))
                    elif (center_gap < MIN_CENTER_GAP
                          and not shares_endpoint(first, second)):
                        conflicts.append(("parallel", first_id, first_seg_index,
                                          first, second_id, second_seg_index, second))
    return conflicts


def shift_segment(points, index, coordinate, endpoints=None):
    """平移一段；若该段接模块，端点只沿所贴面滑动，不离开面。"""
    a, b = points[index], points[index + 1]
    horizontal = abs(a[1] - b[1]) <= EPS
    if index == 0 and endpoints and endpoints[0] is not None:
        block = endpoints[0]
        if horizontal:
            use_west = points[0][0] < block["x"] + block["w"] / 2.0
            fixed_x = block["x"] - 6.0 if use_west else block["x"] + block["w"] + 6.0
            y = min(max(coordinate, block["y"] + 10.0),
                    block["y"] + block["h"] - 10.0)
            return orthogonalize([(fixed_x, y), (points[1][0], y)] + points[2:])
        use_north = points[0][1] < block["y"] + block["h"] / 2.0
        fixed_y = block["y"] - 6.0 if use_north else block["y"] + block["h"] + 6.0
        x = min(max(coordinate, block["x"] + 10.0),
                block["x"] + block["w"] - 10.0)
        return orthogonalize([(x, fixed_y), (x, points[1][1])] + points[2:])
    if index == len(points) - 2 and endpoints and endpoints[1] is not None:
        block = endpoints[1]
        if horizontal:
            use_west = points[-1][0] < block["x"] + block["w"] / 2.0
            fixed_x = block["x"] - 6.0 if use_west else block["x"] + block["w"] + 6.0
            y = min(max(coordinate, block["y"] + 10.0),
                    block["y"] + block["h"] - 10.0)
            return orthogonalize(points[:-2] + [(points[-2][0], y), (fixed_x, y)])
        use_north = points[-1][1] < block["y"] + block["h"] / 2.0
        fixed_y = block["y"] - 6.0 if use_north else block["y"] + block["h"] + 6.0
        x = min(max(coordinate, block["x"] + 10.0),
                block["x"] + block["w"] - 10.0)
        return orthogonalize(points[:-2] + [(x, points[-2][1]), (x, fixed_y)])
    if horizontal:
        replacement = [(a[0], coordinate), (b[0], coordinate)]
    else:
        replacement = [(coordinate, a[1]), (coordinate, b[1])]
    return orthogonalize(points[:index] + replacement + points[index + 2:])


def lead_violations(paths, endpoint_blocks):
    """A12：端点必须沿所贴面法向外伸至少 6px，之后才允许拐弯。"""
    violations = []
    for edge_id, points in paths.items():
        if len(points) < 2:
            continue
        endpoints = endpoint_blocks.get(edge_id, (None, None))
        for side, block in ((0, endpoints[0]), (1, endpoints[1])):
            if block is None:
                continue
            point = points[0] if side == 0 else points[-1]
            inward = points[1] if side == 0 else points[-2]
            face = face_of(block, point)
            horizontal = abs(point[1] - inward[1]) <= EPS
            vertical = abs(point[0] - inward[0]) <= EPS
            perpendicular = horizontal if face in ("W", "E") else vertical
            lead = math.hypot(inward[0] - point[0], inward[1] - point[1])
            if not perpendicular or lead < LEAD_OUT_MIN - 0.01:
                violations.append((edge_id, side, face, lead, point, inward))
    return violations


def enforce_outward_leads(paths, blocks, bands, endpoint_blocks,
                          start_min=LEAD_OUT_MIN, end_min=LEAD_OUT_MIN):
    for edge_id, points in paths.items():
        endpoints = endpoint_blocks.get(edge_id, (None, None))
        for side, block in ((0, endpoints[0]), (1, endpoints[1])):
            if block is None or len(points) < 2:
                continue
            point = points[0] if side == 0 else points[-1]
            inward = points[1] if side == 0 else points[-2]
            face = face_of(block, point)
            horizontal = abs(point[1] - inward[1]) <= EPS
            vertical = abs(point[0] - inward[0]) <= EPS
            perpendicular = horizontal if face in ("W", "E") else vertical
            minimum = start_min if side == 0 else end_min
            lead = math.hypot(inward[0] - point[0], inward[1] - point[1])
            if perpendicular and lead >= minimum - 0.01:
                continue
            if face == "W":
                lead_point = (point[0] - minimum, point[1])
            elif face == "E":
                lead_point = (point[0] + minimum, point[1])
            elif face == "N":
                lead_point = (point[0], point[1] - minimum)
            else:
                lead_point = (point[0], point[1] + minimum)

            if perpendicular and lead < minimum:
                # 方向已正确但太短：延长整条法向车道，避免补小横段后折返。
                extended = list(points)
                if side == 0:
                    extended[1] = lead_point
                    if len(extended) >= 3:
                        if horizontal:
                            extended[2] = (lead_point[0], extended[2][1])
                        else:
                            extended[2] = (extended[2][0], lead_point[1])
                else:
                    extended[-2] = lead_point
                    if len(extended) >= 3:
                        if horizontal:
                            extended[-3] = (lead_point[0], extended[-3][1])
                        else:
                            extended[-3] = (extended[-3][0], lead_point[1])
                candidate = orthogonalize(extended)
                if (not path_violations(candidate, blocks, bands)
                        and not hairpin_conflicts(candidate)):
                    paths[edge_id] = candidate
                continue
            if side == 0:
                tail = points[2:] if len(points) >= 3 else points[1:]
                candidate = orthogonalize([point, lead_point] + tail)
            elif len(points) >= 3:
                # 从外侧车道折回端点，避免 lead_point 与末段共线后被化简掉。
                connector = (points[-3][0], lead_point[1])
                candidate = orthogonalize(points[:-2]
                                          + [connector, lead_point, point])
            else:
                candidate = orthogonalize(points[:1] + [lead_point, point])
            if not path_violations(candidate, blocks, bands):
                paths[edge_id] = candidate
                continue
            if side == 1 and face in ("N", "S") and len(points) >= 3:
                # 末段贴着底/顶面时，需要从块外侧 24px 车道折回，
                # 否则直线回接仍会保留贴边平行段。
                bypass_x = (block["x"] + block["w"] + CLEAR + 2.0
                            if point[0] >= block["x"] + block["w"] / 2.0
                            else block["x"] - CLEAR - 2.0)
                detour = orthogonalize(points[:-2] + [
                    (bypass_x, points[-3][1]),
                    (bypass_x, lead_point[1]),
                    (point[0], lead_point[1]),
                    point,
                ])
                if not path_violations(detour, blocks, bands):
                    paths[edge_id] = detour


def crossing_count(paths):
    entries = list(paths.items())
    count = 0
    for first_index in range(len(entries)):
        first_id, first_points = entries[first_index]
        for second_index in range(first_index + 1, len(entries)):
            second_id, second_points = entries[second_index]
            for first in zip(first_points, first_points[1:]):
                for second in zip(second_points, second_points[1:]):
                    x1, y1 = first[0]
                    x2, y2 = first[1]
                    x3, y3 = second[0]
                    x4, y4 = second[1]
                    if abs(y1 - y2) <= EPS and abs(x3 - x4) <= EPS:
                        if (min(x1, x2) < x3 < max(x1, x2)
                                and min(y3, y4) < y1 < max(y3, y4)):
                            count += 1
                    elif abs(x1 - x2) <= EPS and abs(y3 - y4) <= EPS:
                        if (min(y1, y2) < y3 < max(y1, y2)
                                and min(x3, x4) < x1 < max(x3, x4)):
                            count += 1
    return count


def order_fanout_lanes(paths, blocks, bands, endpoint_blocks):
    """同源同面同方向的扇出按沿面位置分配引出深度，避免 L 形互穿。"""
    groups = {}
    for edge_id, points in paths.items():
        endpoints = endpoint_blocks.get(edge_id)
        if not endpoints or endpoints[0] is None or len(points) < 3:
            continue
        block = endpoints[0]
        point, first, second = points[0], points[1], points[2]
        face = face_of(block, point)
        if face in ("N", "S"):
            if abs(point[0] - first[0]) > EPS or abs(first[1] - second[1]) > EPS:
                continue
            direction = 1 if second[0] > first[0] else -1
            along = point[0]
        else:
            if abs(point[1] - first[1]) > EPS or abs(first[0] - second[0]) > EPS:
                continue
            direction = 1 if second[1] > first[1] else -1
            along = point[1]
        groups.setdefault((id(block), face, direction), []).append(
            (edge_id, along))

    for (block_id, face, direction), members in groups.items():
        if len(members) < 2:
            continue
        block = next(block for block in blocks if id(block) == block_id)
        members.sort(key=lambda item: -item[1] * direction)
        replacements = {}
        for rank, (edge_id, _) in enumerate(members):
            points = paths[edge_id]
            point, second = points[0], points[2]
            depth = LEAD_OUT_MIN + rank * (MIN_CENTER_GAP + 1.0)
            if face == "S":
                first = (point[0], block["y"] + block["h"] + 6.0 + depth)
                third = (second[0], first[1])
            elif face == "N":
                first = (point[0], block["y"] - 6.0 - depth)
                third = (second[0], first[1])
            elif face == "W":
                first = (block["x"] - 6.0 - depth, point[1])
                third = (first[0], second[1])
            else:
                first = (block["x"] + block["w"] + 6.0 + depth, point[1])
                third = (first[0], second[1])
            candidate = orthogonalize([point, first, third] + points[3:])
            if (path_violations(candidate, blocks, bands)
                    or hairpin_conflicts(candidate)):
                replacements = {}
                break
            replacements[edge_id] = candidate
        if len(replacements) != len(members):
            continue
        before = crossing_count(paths)
        originals = {edge_id: paths[edge_id] for edge_id in replacements}
        paths.update(replacements)
        if (crossing_count(paths) >= before
                or line_conflicts(paths)
                or hairpin_conflicts_paths(paths)):
            paths.update(originals)


def hairpin_conflicts_paths(paths):
    return [(edge_id, conflict) for edge_id, points in paths.items()
            for conflict in hairpin_conflicts(points)]


def simplify_staircases(paths, blocks, bands, endpoint_blocks):
    """合并连续两个折点为单拐；仅接受更短且不破坏约束的路径。"""
    for edge_id, original in paths.items():
        points = original
        while len(points) >= 5:
            before_crossings = crossing_count(paths)
            best = None
            best_score = (path_length(points), len(points))
            for index in range(1, len(points) - 2):
                prefix = points[:index]
                suffix = points[index + 2:]
                elbows = [
                    (suffix[0][0], prefix[-1][1]),
                    (prefix[-1][0], suffix[0][1]),
                ]
                for elbow in elbows:
                    candidate = orthogonalize(prefix + [elbow] + suffix)
                    score = (path_length(candidate), len(candidate))
                    if score >= best_score:
                        continue
                    if (path_violations(candidate, blocks, bands)
                            or hairpin_conflicts(candidate)):
                        continue
                    previous = paths[edge_id]
                    paths[edge_id] = candidate
                    leads = [item for item in lead_violations(paths, endpoint_blocks)
                             if item[0] == edge_id]
                    conflicts = line_conflicts(paths)
                    crossings = crossing_count(paths)
                    paths[edge_id] = previous
                    if leads or conflicts or crossings > before_crossings:
                        continue
                    best = candidate
                    best_score = score
            if best is None:
                break
            points = best
            paths[edge_id] = points


def untangle_reverse_pairs(paths, blocks, bands, endpoint_blocks):
    """同一对模块的双向 L 形边交换中间车道，消除可避免的双交叉。"""
    groups = {}
    for edge_id in paths:
        endpoints = endpoint_blocks.get(edge_id)
        if not endpoints or not endpoints[0] or not endpoints[1]:
            continue
        key = frozenset((id(endpoints[0]), id(endpoints[1])))
        if len(key) == 2:
            groups.setdefault(key, []).append(edge_id)

    for edge_ids in groups.values():
        if len(edge_ids) < 2:
            continue
        for first_pos in range(len(edge_ids)):
            for second_pos in range(first_pos + 1, len(edge_ids)):
                first_id = edge_ids[first_pos]
                second_id = edge_ids[second_pos]
                first = paths[first_id]
                second = paths[second_id]
                if len(first) != 4 or len(second) != 4:
                    continue
                first_vertical = (abs(first[1][0] - first[2][0]) <= EPS
                                  and abs(first[0][1] - first[1][1]) <= EPS
                                  and abs(first[2][1] - first[3][1]) <= EPS)
                second_vertical = (abs(second[1][0] - second[2][0]) <= EPS
                                   and abs(second[0][1] - second[1][1]) <= EPS
                                   and abs(second[2][1] - second[3][1]) <= EPS)
                first_horizontal = (abs(first[1][1] - first[2][1]) <= EPS
                                    and abs(first[0][0] - first[1][0]) <= EPS
                                    and abs(first[2][0] - first[3][0]) <= EPS)
                second_horizontal = (abs(second[1][1] - second[2][1]) <= EPS
                                     and abs(second[0][0] - second[1][0]) <= EPS
                                     and abs(second[2][0] - second[3][0]) <= EPS)
                if first_vertical and second_vertical:
                    first_lane = first[1][0]
                    second_lane = second[1][0]
                    if abs(first_lane - second_lane) <= EPS:
                        continue
                    first_candidate = [first[0], (second_lane, first[1][1]),
                                       (second_lane, first[2][1]), first[3]]
                    second_candidate = [second[0], (first_lane, second[1][1]),
                                        (first_lane, second[2][1]), second[3]]
                elif first_horizontal and second_horizontal:
                    first_lane = first[1][1]
                    second_lane = second[1][1]
                    if abs(first_lane - second_lane) <= EPS:
                        continue
                    first_candidate = [first[0], (first[1][0], second_lane),
                                       (first[2][0], second_lane), first[3]]
                    second_candidate = [second[0], (second[1][0], first_lane),
                                        (second[2][0], first_lane), second[3]]
                else:
                    continue

                before_crossings = crossing_count(paths)
                previous_first = paths[first_id]
                previous_second = paths[second_id]
                paths[first_id] = first_candidate
                paths[second_id] = second_candidate
                leads = [item for item in lead_violations(paths, endpoint_blocks)
                         if item[0] in (first_id, second_id)]
                invalid = (leads
                           or line_conflicts(paths)
                           or hairpin_conflicts(first_candidate)
                           or hairpin_conflicts(second_candidate)
                           or path_violations(first_candidate, blocks, bands)
                           or path_violations(second_candidate, blocks, bands)
                           or crossing_count(paths) >= before_crossings)
                if invalid:
                    paths[first_id] = previous_first
                    paths[second_id] = previous_second


def untangle_reverse_attachments(paths, blocks, bands, endpoint_blocks):
    """反向边共用同一模块面时，交换沿面挂点顺序以消除交叉。"""
    groups = {}
    for edge_id in paths:
        endpoints = endpoint_blocks.get(edge_id)
        if not endpoints or not endpoints[0] or not endpoints[1]:
            continue
        key = frozenset((id(endpoints[0]), id(endpoints[1])))
        if len(key) == 2:
            groups.setdefault(key, []).append(edge_id)

    def moved(points, side, block, coordinate):
        candidate = list(points)
        index = 0 if side == 0 else len(candidate) - 1
        adjacent = 1 if side == 0 else len(candidate) - 2
        face = face_of(block, candidate[index])
        if face in ("N", "S"):
            coordinate = min(max(coordinate, block["x"] + 10.0),
                             block["x"] + block["w"] - 10.0)
            candidate[index] = (coordinate, candidate[index][1])
            candidate[adjacent] = (coordinate, candidate[adjacent][1])
        else:
            coordinate = min(max(coordinate, block["y"] + 10.0),
                             block["y"] + block["h"] - 10.0)
            candidate[index] = (candidate[index][0], coordinate)
            candidate[adjacent] = (candidate[adjacent][0], coordinate)
        return orthogonalize(candidate)

    for edge_ids in groups.values():
        if len(edge_ids) < 2:
            continue
        for first_pos in range(len(edge_ids)):
            for second_pos in range(first_pos + 1, len(edge_ids)):
                first_id = edge_ids[first_pos]
                second_id = edge_ids[second_pos]
                first_endpoints = endpoint_blocks[first_id]
                second_endpoints = endpoint_blocks[second_id]
                for first_side in (0, 1):
                    first_block = first_endpoints[first_side]
                    for second_side in (0, 1):
                        second_block = second_endpoints[second_side]
                        if first_block is not second_block:
                            continue
                        first_point = paths[first_id][0 if first_side == 0 else -1]
                        second_point = paths[second_id][0 if second_side == 0 else -1]
                        first_face = face_of(first_block, first_point)
                        second_face = face_of(second_block, second_point)
                        if first_face != second_face:
                            continue
                        axis = 0 if first_face in ("N", "S") else 1
                        first_candidate = moved(paths[first_id], first_side,
                                                first_block, second_point[axis])
                        second_candidate = moved(paths[second_id], second_side,
                                                 second_block, first_point[axis])
                        before_crossings = crossing_count(paths)
                        previous_first = paths[first_id]
                        previous_second = paths[second_id]
                        paths[first_id] = first_candidate
                        paths[second_id] = second_candidate
                        leads = [item for item in lead_violations(paths, endpoint_blocks)
                                 if item[0] in (first_id, second_id)]
                        invalid = (leads
                                   or line_conflicts(paths)
                                   or hairpin_conflicts(first_candidate)
                                   or hairpin_conflicts(second_candidate)
                                   or path_violations(first_candidate, blocks, bands)
                                   or path_violations(second_candidate, blocks, bands)
                                   or crossing_count(paths) >= before_crossings)
                        if invalid:
                            paths[first_id] = previous_first
                            paths[second_id] = previous_second


def shortcut_diagonal_blocks(paths, blocks, bands, endpoint_blocks):
    """枚举一横一竖的 L 形面向组合，选择更短的端点面与转角。"""
    def outer_point(block, face, coordinate):
        if face == "W":
            return (block["x"] - 6.0, coordinate)
        if face == "E":
            return (block["x"] + block["w"] + 6.0, coordinate)
        if face == "N":
            return (coordinate, block["y"] - 6.0)
        return (coordinate, block["y"] + block["h"] + 6.0)

    def samples(low, high, current):
        if low > high:
            return []
        values = {min(max(current, low), high), (low + high) / 2.0, low, high}
        for step in range(1, 4):
            values.add(low + (high - low) * step / 4.0)
        return sorted(values)

    def evaluate(edge_id, candidate, blocks, bands, endpoint_blocks,
                 best_score, before_crossings):
        if path_length(candidate) >= best_score[0] - 0.01:
            return None
        if path_violations(candidate, blocks, bands) or hairpin_conflicts(candidate):
            return None
        previous = paths[edge_id]
        paths[edge_id] = candidate
        leads = [item for item in lead_violations(paths, endpoint_blocks)
                 if item[0] == edge_id]
        conflicts = line_conflicts(paths)
        score = (path_length(candidate), len(candidate), crossing_count(paths))
        paths[edge_id] = previous
        if leads or conflicts or score[2] > before_crossings:
            return None
        return score

    for edge_id, points in paths.items():
        endpoints = endpoint_blocks.get(edge_id)
        if not endpoints or not endpoints[0] or not endpoints[1]:
            continue
        source, target = endpoints
        before_crossings = crossing_count(paths)
        best_score = (path_length(points), len(points), before_crossings)
        best = None

        # 源面横向（W/E），目标面纵向（N/S）。
        for source_face in ("W", "E"):
            for target_face in ("N", "S"):
                for source_y in samples(source["y"] + 10.0,
                                        source["y"] + source["h"] - 10.0, points[0][1]):
                    for target_x in samples(target["x"] + 10.0,
                                            target["x"] + target["w"] - 10.0,
                                            points[-1][0]):
                        source_point = outer_point(source, source_face, source_y)
                        target_point = outer_point(target, target_face, target_x)
                        source_out = (target_x - source_point[0]) if source_face == "E" \
                            else (source_point[0] - target_x)
                        target_out = (source_y - target_point[1]) if target_face == "S" \
                            else (target_point[1] - source_y)
                        if source_out < LEAD_OUT_MIN or target_out < LEAD_OUT_MIN:
                            continue
                        candidate = [source_point, (target_x, source_y), target_point]
                        score = evaluate(edge_id, candidate, blocks, bands,
                                         endpoint_blocks, best_score, before_crossings)
                        if score is not None and score < best_score:
                            best, best_score = candidate, score

        # 源面纵向（N/S），目标面横向（W/E）。
        for source_face in ("N", "S"):
            for target_face in ("W", "E"):
                for source_x in samples(source["x"] + 10.0,
                                        source["x"] + source["w"] - 10.0, points[0][0]):
                    for target_y in samples(target["y"] + 10.0,
                                            target["y"] + target["h"] - 10.0,
                                            points[-1][1]):
                        source_point = outer_point(source, source_face, source_x)
                        target_point = outer_point(target, target_face, target_y)
                        source_out = (source_point[1] - target_y) if source_face == "N" \
                            else (target_y - source_point[1])
                        target_out = (target_point[0] - source_x) if target_face == "W" \
                            else (source_x - target_point[0])
                        if source_out < LEAD_OUT_MIN or target_out < LEAD_OUT_MIN:
                            continue
                        candidate = [source_point, (source_x, target_y), target_point]
                        score = evaluate(edge_id, candidate, blocks, bands,
                                         endpoint_blocks, best_score, before_crossings)
                        if score is not None and score < best_score:
                            best, best_score = candidate, score

        if best is not None:
            paths[edge_id] = best


def plan_reverse_pair_channels(paths, blocks, bands, endpoint_blocks):
    """反向边按双车道模板成对重路由：上下直连或对角 Z 形。"""
    groups = {}
    for edge_id in paths:
        endpoints = endpoint_blocks.get(edge_id)
        if endpoints and endpoints[0] and endpoints[1]:
            groups.setdefault(frozenset((id(endpoints[0]), id(endpoints[1]))),
                              []).append(edge_id)

    def pair_paths(first_id, second_id):
        first = endpoint_blocks[first_id]
        second = endpoint_blocks[second_id]
        if first[0] is second[1] and first[1] is second[0]:
            return first[0], first[1], first_id, second_id
        if first[1] is second[0] and first[0] is second[1]:
            return first[0], first[1], second_id, first_id
        return None

    def accept(replacements, before_crossings):
        edge_pair = list(replacements)
        originals = {edge_id: paths[edge_id] for edge_id in replacements}
        paths.update(replacements)
        pair_crossings = crossing_count({
            edge_id: paths[edge_id] for edge_id in edge_pair
        })
        invalid = (line_conflicts(paths)
                   or hairpin_conflicts_paths(paths)
                   or pair_crossings > 0
                   or crossing_count(paths) > before_crossings
                   or any(path_violations(points, blocks, bands)
                          for points in replacements.values())
                   or any(item[0] in replacements
                          for item in lead_violations(paths, endpoint_blocks)))
        if invalid:
            paths.update(originals)
            return False
        return True

    lane_gap = MIN_CENTER_GAP + 6.0
    for edge_ids in groups.values():
        if len(edge_ids) != 2:
            continue
        oriented = pair_paths(edge_ids[0], edge_ids[1])
        if oriented is None:
            continue
        first_block, second_block, edge_forward, edge_backward = oriented
        before_crossings = crossing_count(paths)
        lane_gap = MIN_CENTER_GAP + 6.0
        upper, lower = ((first_block, second_block)
                        if first_block["y"] + first_block["h"] / 2.0
                        < second_block["y"] + second_block["h"] / 2.0
                        else (second_block, first_block))

        upper_y_low = upper["y"] + 10.0
        upper_y_high = upper["y"] + upper["h"] - 10.0
        lower_y_low = lower["y"] + 10.0
        lower_y_high = lower["y"] + lower["h"] - 10.0
        if (upper_y_high - upper_y_low >= lane_gap
                and lower_y_high - lower_y_low >= lane_gap):
            upper_y2 = upper_y_low
            upper_y1 = upper_y_low + lane_gap
            lower_y1 = lower_y_low
            lower_y2 = lower_y_low + lane_gap
            upper_to_lower = edge_forward \
                if endpoint_blocks[edge_forward][0] is upper else edge_backward
            lower_to_upper = edge_backward \
                if upper_to_lower == edge_forward else edge_forward
            accepted = False
            for side in ("right", "left"):
                if side == "right":
                    x1 = max(first_block["x"] + first_block["w"],
                             second_block["x"] + second_block["w"]) + 6.0 + LEAD_OUT_MIN
                    x2 = x1 + lane_gap
                else:
                    x1 = min(first_block["x"], second_block["x"]) - 6.0 - LEAD_OUT_MIN
                    x2 = x1 - lane_gap
                path_ul = [
                    (upper["x"] + upper["w"] + 6.0, upper_y1)
                    if side == "right" else (upper["x"] - 6.0, upper_y1),
                    (x1, upper_y1),
                    (x1, lower_y1),
                    (lower["x"] + lower["w"] + 6.0, lower_y1)
                    if side == "right" else (lower["x"] - 6.0, lower_y1),
                ]
                path_lu = [
                    (lower["x"] + lower["w"] + 6.0, lower_y2)
                    if side == "right" else (lower["x"] - 6.0, lower_y2),
                    (x2, lower_y2),
                    (x2, upper_y2),
                    (upper["x"] + upper["w"] + 6.0, upper_y2)
                    if side == "right" else (upper["x"] - 6.0, upper_y2),
                ]
                replacements = {
                    upper_to_lower: path_ul,
                    lower_to_upper: path_lu,
                }
                if accept(replacements, before_crossings):
                    accepted = True
                    break
            if accepted:
                continue

        # 上下相邻：双竖车道直连。
        low_x = max(first_block["x"], second_block["x"]) + 10.0
        high_x = min(first_block["x"] + first_block["w"],
                     second_block["x"] + second_block["w"]) - 10.0
        if high_x - low_x >= lane_gap:
            upper, lower = (first_block, second_block) \
                if first_block["y"] < second_block["y"] else (second_block, first_block)
            x1 = (low_x + high_x - lane_gap) / 2.0
            x2 = x1 + lane_gap
            upper_to_lower = [
                (x1, upper["y"] + upper["h"] + 6.0),
                (x1, lower["y"] - 6.0),
            ]
            lower_to_upper = [
                (x2, lower["y"] - 6.0),
                (x2, upper["y"] + upper["h"] + 6.0),
            ]
            forward_is_upper = endpoint_blocks[edge_forward][0] is upper
            replacements = {
                edge_forward: upper_to_lower if forward_is_upper else lower_to_upper,
                edge_backward: lower_to_upper if forward_is_upper else upper_to_lower,
            }
            if accept(replacements, before_crossings):
                continue

        # 左上/右下对角：Z 形双车道。
        if (first_block["x"] + first_block["w"] < second_block["x"]
                and first_block["y"] + first_block["h"] < second_block["y"]):
            upper_left, lower_right = first_block, second_block
        elif (second_block["x"] + second_block["w"] < first_block["x"]
                and second_block["y"] + second_block["h"] < first_block["y"]):
            upper_left, lower_right = second_block, first_block
        else:
            continue
        x_low = lower_right["x"] + 10.0
        x_high = lower_right["x"] + lower_right["w"] - 10.0
        y_low = upper_left["y"] + 10.0
        y_high = upper_left["y"] + upper_left["h"] - 10.0
        if x_high - x_low < lane_gap or y_high - y_low < lane_gap:
            continue
        x1 = (x_low + x_high - lane_gap) / 2.0
        x2 = x1 + lane_gap
        y2 = (y_low + y_high - lane_gap) / 2.0
        y1 = y2 + lane_gap
        upper_right = (upper_left["x"] + upper_left["w"] + 6.0, y1)
        lower_top_left = (x1, lower_right["y"] - 6.0)
        forward_to_lower = [
            upper_right,
            (x1, y1),
            lower_top_left,
        ]
        lower_to_upper = [
            (x2, lower_right["y"] - 6.0),
            (x2, y2),
            (upper_left["x"] + upper_left["w"] + 6.0, y2),
        ]
        forward_is_upper = endpoint_blocks[edge_forward][0] is upper_left
        replacements = {
            edge_forward: forward_to_lower if forward_is_upper else lower_to_upper,
            edge_backward: lower_to_upper if forward_is_upper else forward_to_lower,
        }
        accept(replacements, before_crossings)


def shortcut_shared_source_pairs(paths, blocks, bands, endpoint_blocks):
    """同源两条边同时改到面向目标的面，并按目标横向车道分序。"""
    groups = {}
    for edge_id in paths:
        endpoints = endpoint_blocks.get(edge_id)
        if endpoints and endpoints[0] and endpoints[1]:
            groups.setdefault(id(endpoints[0]), []).append(edge_id)

    def outer_point(block, face, coordinate):
        if face == "W":
            return (block["x"] - 6.0, coordinate)
        if face == "E":
            return (block["x"] + block["w"] + 6.0, coordinate)
        if face == "N":
            return (coordinate, block["y"] - 6.0)
        return (coordinate, block["y"] + block["h"] + 6.0)

    for edge_ids in groups.values():
        if len(edge_ids) < 2:
            continue
        for first_pos in range(len(edge_ids)):
            for second_pos in range(first_pos + 1, len(edge_ids)):
                pair = (edge_ids[first_pos], edge_ids[second_pos])
                before_crossings = crossing_count(paths)
                before_length = sum(path_length(paths[edge_id]) for edge_id in pair)
                source = endpoint_blocks[pair[0]][0]
                specs = []
                valid = True
                for edge_id in pair:
                    target = endpoint_blocks[edge_id][1]
                    source_face = "E" if target["x"] + target["w"] / 2.0 \
                        >= source["x"] + source["w"] / 2.0 else "W"
                    target_face = "S" if target["y"] + target["h"] / 2.0 \
                        < source["y"] + source["h"] / 2.0 else "N"
                    if target_face in ("N", "S"):
                        target_coordinate = min(max(paths[edge_id][-1][0],
                                                    target["x"] + 10.0),
                                                target["x"] + target["w"] - 10.0)
                    else:
                        target_coordinate = min(max(paths[edge_id][-1][1],
                                                    target["y"] + 10.0),
                                                target["y"] + target["h"] - 10.0)
                    specs.append((edge_id, source_face, target_face, target_coordinate))
                if any(spec[1] != specs[0][1] or spec[2] != specs[0][2]
                       for spec in specs):
                    continue

                low = source["y"] + 10.0 if specs[0][1] in ("W", "E") \
                    else source["x"] + 10.0
                high = source["y"] + source["h"] - 10.0 if specs[0][1] in ("W", "E") \
                    else source["x"] + source["w"] - 10.0
                step = MIN_CENTER_GAP + 2.0
                if high - low + 0.01 < step:
                    continue
                slot_orders = ([low, low + step], [low + step, low])
                for slots in slot_orders:
                    candidates = {}
                    for (edge_id, source_face, target_face, target_coordinate), slot \
                            in zip(specs, slots):
                        target = endpoint_blocks[edge_id][1]
                        source_point = outer_point(source, source_face, slot)
                        target_point = outer_point(target, target_face, target_coordinate)
                        if source_face in ("W", "E"):
                            elbow = (target_coordinate, slot)
                        else:
                            elbow = (slot, target_coordinate)
                        candidate = orthogonalize([source_point, elbow, target_point])
                        if (path_violations(candidate, blocks, bands)
                                or hairpin_conflicts(candidate)):
                            valid = False
                            break
                        candidates[edge_id] = candidate
                    if not valid:
                        valid = True
                        continue
                    originals = {edge_id: paths[edge_id] for edge_id in pair}
                    paths.update(candidates)
                    leads = [item for item in lead_violations(paths, endpoint_blocks)
                             if item[0] in pair]
                    invalid = (leads
                               or line_conflicts(paths)
                               or crossing_count(paths) > before_crossings
                               or sum(path_length(candidates[edge_id]) for edge_id in pair)
                               >= before_length)
                    if invalid:
                        paths.update(originals)
                    else:
                        break
                else:
                    continue
                continue


def shortcut_facing_blocks(paths, blocks, bands, endpoint_blocks):
    """两个模块正对且中间无遮挡时，改为面对面直连。"""
    for edge_id, points in paths.items():
        endpoints = endpoint_blocks.get(edge_id)
        if not endpoints or endpoints[0] is None or endpoints[1] is None:
            continue
        source, target = endpoints
        current_length = path_length(points)
        candidates = []

        source_center_y = source["y"] + source["h"] / 2.0
        target_center_y = target["y"] + target["h"] / 2.0
        low_x = max(source["x"], target["x"]) + 10.0
        high_x = min(source["x"] + source["w"], target["x"] + target["w"]) - 10.0
        if low_x <= high_x:
            if target_center_y < source_center_y:
                source_y = source["y"] - 6.0
                target_y = target["y"] + target["h"] + 6.0
            else:
                source_y = source["y"] + source["h"] + 6.0
                target_y = target["y"] - 6.0
            if abs(source_y - target_y) >= LEAD_OUT_MIN:
                values = {min(max(points[0][0], low_x), high_x),
                          min(max(points[-1][0], low_x), high_x),
                          (low_x + high_x) / 2.0}
                for step in range(6):
                    values.add(low_x + (high_x - low_x) * step / 5.0)
                for x in sorted(values):
                    candidates.append([(x, source_y), (x, target_y)])

        source_center_x = source["x"] + source["w"] / 2.0
        target_center_x = target["x"] + target["w"] / 2.0
        low_y = max(source["y"], target["y"]) + 10.0
        high_y = min(source["y"] + source["h"], target["y"] + target["h"]) - 10.0
        if low_y <= high_y:
            if target_center_x < source_center_x:
                source_x = source["x"] - 6.0
                target_x = target["x"] + target["w"] + 6.0
            else:
                source_x = source["x"] + source["w"] + 6.0
                target_x = target["x"] - 6.0
            if abs(source_x - target_x) >= LEAD_OUT_MIN:
                values = {min(max(points[0][1], low_y), high_y),
                          min(max(points[-1][1], low_y), high_y),
                          (low_y + high_y) / 2.0}
                for step in range(6):
                    values.add(low_y + (high_y - low_y) * step / 5.0)
                for y in sorted(values):
                    candidates.append([(source_x, y), (target_x, y)])

        best = None
        best_score = (current_length, len(points), crossing_count(paths))
        for candidate in candidates:
            candidate = orthogonalize(candidate)
            if path_length(candidate) >= best_score[0] - 0.01:
                continue
            if (path_violations(candidate, blocks, bands)
                    or hairpin_conflicts(candidate)):
                continue
            previous = paths[edge_id]
            paths[edge_id] = candidate
            leads = [item for item in lead_violations(paths, endpoint_blocks)
                     if item[0] == edge_id]
            conflicts = line_conflicts(paths)
            crossing_score = (path_length(candidate), len(candidate),
                              crossing_count(paths))
            paths[edge_id] = previous
            if leads or conflicts or crossing_score[2] > best_score[2]:
                continue
            if crossing_score < best_score:
                best = candidate
                best_score = crossing_score
        if best is not None:
            paths[edge_id] = best


def repair_hairpins(paths, blocks, bands):
    """删除同线近距折返的中间折点，保留两端接入。"""
    for edge_id, points in paths.items():
        for _attempt in range(4):
            conflicts = hairpin_conflicts(points)
            if not conflicts:
                break
            _, _, first, second, _ = conflicts[0]
            first_index = next(index for index, segment in enumerate(zip(points, points[1:]))
                               if segment == first)
            second_index = next(index for index, segment in enumerate(zip(points, points[1:]))
                                if segment == second)
            candidates = [
                points[:first_index + 1] + points[second_index + 1:],
                points[:first_index + 1] + points[second_index:],
            ]
            replaced = False
            for candidate in candidates:
                candidate = orthogonalize(candidate)
                if (len(candidate) >= 2
                        and not path_violations(candidate, blocks, bands)
                        and not hairpin_conflicts(candidate)):
                    paths[edge_id] = candidate
                    points = candidate
                    replaced = True
                    break
            if not replaced:
                break


def separate_lines(paths, blocks, bands, endpoint_blocks):
    """扫描 A11 冲突，把线段放入净距达标的相邻车道；端点只能沿块面滑动。"""
    for _step in range(MAX_SEPARATION_STEPS):
        conflicts = line_conflicts(paths)
        if not conflicts:
            return True
        conflict = conflicts[0]
        current_count = len(conflicts)
        options = [(conflict[4], conflict[5], conflict[6]),
                   (conflict[1], conflict[2], conflict[3])]
        best = None
        best_score = None
        for edge_id, segment_index, other in options:
            points = paths[edge_id]
            a, b = points[segment_index], points[segment_index + 1]
            horizontal = abs(a[1] - b[1]) <= EPS
            other_coordinate = other[0][1] if horizontal else other[0][0]
            candidates = set()
            for side in (-1.0, 1.0):
                for extra in (0.0, 4.0, 10.0, 18.0):
                    candidates.add(other_coordinate + side * (MIN_CENTER_GAP + extra))
            edge_endpoints = endpoint_blocks.get(edge_id)
            endpoint_index = 0 if segment_index == 0 else (1 if segment_index == len(points) - 2 else None)
            if edge_endpoints and endpoint_index is not None and edge_endpoints[endpoint_index]:
                block = edge_endpoints[endpoint_index]
                low, high = ((block["y"] + 10.0, block["y"] + block["h"] - 10.0)
                             if horizontal else
                             (block["x"] + 10.0, block["x"] + block["w"] - 10.0))
                value = low
                while value <= high + EPS:
                    candidates.add(value)
                    value += 4.0
            for coordinate in sorted(candidates,
                                     key=lambda value: abs(value - (a[1] if horizontal else a[0]))):
                candidate = shift_segment(points, segment_index, coordinate,
                                          endpoint_blocks.get(edge_id))
                if (candidate is None
                        or path_violations(candidate, blocks, bands)
                        or hairpin_conflicts(candidate)):
                    continue
                previous = paths[edge_id]
                paths[edge_id] = candidate
                remaining = len(line_conflicts(paths))
                paths[edge_id] = previous
                if remaining >= current_count:
                    continue
                score = (remaining, path_length(candidate))
                if best_score is None or score < best_score:
                    best = (edge_id, candidate)
                    best_score = score
        if best is None:
            return False
        paths[best[0]] = best[1]
    return not line_conflicts(paths)


def postprocess(paths, blocks, endpoint_blocks):
    bands = [title_band(block) for block in blocks]
    for edge_id in paths:
        paths[edge_id] = orthogonalize(paths[edge_id])
    snap_endpoints(paths, blocks, endpoint_blocks)
    fix_title_endpoints(paths, blocks, bands)
    audit_and_shift(paths, blocks, bands)
    for edge_id, points in paths.items():
        points = outer_detour(points, blocks, bands)
        paths[edge_id] = enforce_perpendicular_attach(points, blocks, bands)
    for edge_id in paths:
        paths[edge_id] = orthogonalize(paths[edge_id])
    snap_endpoints(paths, blocks, endpoint_blocks)
    fix_title_endpoints(paths, blocks, bands)
    enforce_outward_leads(paths, blocks, bands, endpoint_blocks)
    repair_hairpins(paths, blocks, bands)
    separate_lines(paths, blocks, bands, endpoint_blocks)
    enforce_outward_leads(paths, blocks, bands, endpoint_blocks)
    repair_hairpins(paths, blocks, bands)
    order_fanout_lanes(paths, blocks, bands, endpoint_blocks)
    simplify_staircases(paths, blocks, bands, endpoint_blocks)
    shortcut_diagonal_blocks(paths, blocks, bands, endpoint_blocks)
    shortcut_shared_source_pairs(paths, blocks, bands, endpoint_blocks)
    shortcut_facing_blocks(paths, blocks, bands, endpoint_blocks)
    untangle_reverse_pairs(paths, blocks, bands, endpoint_blocks)
    untangle_reverse_attachments(paths, blocks, bands, endpoint_blocks)
    plan_reverse_pair_channels(paths, blocks, bands, endpoint_blocks)
    return bands


def flatten_sections(edge):
    points = []
    for section in edge.get("sections", []):
        start = (section["startPoint"]["x"], section["startPoint"]["y"])
        if not points or points[-1] != start:
            points.append(start)
        for bend in section.get("bendPoints", []):
            points.append((bend["x"], bend["y"]))
        points.append((section["endPoint"]["x"], section["endPoint"]["y"]))
    return deduplicate(points)


def write_layout(layout, paths):
    result = copy.deepcopy(layout)
    for edge in result.get("edges", []):
        points = paths.get(edge["id"])
        if not points or len(points) < 2:
            raise SystemExit(f"边 {edge['id']} 缺少有效折线")
        edge["sections"] = [{
            "startPoint": {"x": points[0][0], "y": points[0][1]},
            "bendPoints": [{"x": x, "y": y} for x, y in points[1:-1]],
            "endPoint": {"x": points[-1][0], "y": points[-1][1]},
        }]
    return result


def main():
    parser = argparse.ArgumentParser(description="OGDF 布局目标风格渲染适配器")
    parser.add_argument("layout", help="ogdf_harness 输出的布局 JSON")
    parser.add_argument("ours", help="PRJ_TOP 图束数据 JSON")
    parser.add_argument("output", help="输出 SVG")
    parser.add_argument("suffix", nargs="?", default="", help="标题后缀")
    parser.add_argument("--verbose", action="store_true", help="打印单轮后处理指标")
    args = parser.parse_args()
    global VERBOSE
    VERBOSE = args.verbose

    if not TARGET_RENDERER.is_file():
        raise SystemExit(f"找不到目标风格渲染器: {TARGET_RENDERER}")
    layout = load_json(args.layout)
    ours = load_json(args.ours)
    names = {str(node["index"]): node.get("module", str(node["index"]))
             for node in ours.get("nodes", [])}
    blocks = [{
        "id": int(child["id"]),
        "x": float(child["x"]),
        "y": float(child["y"]),
        "w": float(child["width"]),
        "h": float(child["height"]),
        "name": names.get(str(child["id"]), str(child["id"])),
    } for child in layout.get("children", [])]
    if not blocks:
        raise SystemExit("布局中没有模块节点")
    blocks_by_id = {block["id"]: block for block in blocks}
    module_bundles = [bundle for bundle in ours.get("bundles", [])
                      if bundle.get("kind") == 0]
    edge_by_id = {edge["id"]: edge for edge in layout.get("edges", [])}
    paths = {}
    endpoint_blocks = {}
    for index, bundle in enumerate(module_bundles):
        edge_id = f"m{index}"
        if edge_id not in edge_by_id:
            raise SystemExit(f"布局缺少模块间边 {edge_id}")
        points = flatten_sections(edge_by_id[edge_id])
        if len(points) < 2:
            raise SystemExit(f"边 {edge_id} 没有有效折线")
        paths[edge_id] = points
        endpoint_blocks[edge_id] = (
            blocks_by_id.get(bundle.get("from")),
            blocks_by_id.get(bundle.get("to")),
        )

    bands = postprocess(paths, blocks, endpoint_blocks)
    violations, title_hits = count_metrics(paths, blocks, bands)
    if VERBOSE:
        print(f"OGDF 单轮后处理：{len(paths)} 条线；"
              f"净距违规 {violations}，标题穿越 {title_hits}")

    conflicts = line_conflicts(paths)
    overlaps = sum(1 for conflict in conflicts if conflict[0] == "overlap")
    parallel = len(conflicts) - overlaps
    print(f"A11 线间检查（OGDF 专用）：重叠 {overlaps}，"
          f"平行净距不足 {parallel}（最小 {LINE_GAP_MIN:.0f}px）")
    for conflict in conflicts[:20]:
        kind, first_id, _, first, second_id, _, second = conflict
        if kind == "overlap":
            print(f"✗ A11 线重叠: {first_id} {first} vs {second_id} {second}")
        else:
            axis = segment_axis(first)
            center = abs(first[0][1] - second[0][1]) if axis == "h" \
                else abs(first[0][0] - second[0][0])
            print(f"✗ A11 平行净距 {center - LINE_WIDTH:.1f}<{LINE_GAP_MIN:.0f}: "
                  f"{first_id} {first} vs {second_id} {second}")

    leads = lead_violations(paths, endpoint_blocks)
    print(f"A12 引出段（OGDF 专用）：违规 {len(leads)}")
    for edge_id, side, face, lead, point, inward in leads[:20]:
        print(f"✗ A12 引出不足: {edge_id} {'head' if side == 0 else 'tail'} "
              f"face={face} lead={lead:.1f} {point} -> {inward}")

    hairpins = [(edge_id, conflict) for edge_id, points in paths.items()
                for conflict in hairpin_conflicts(points)]
    print(f"OGDF 发卡检查：违规 {len(hairpins)}"
          f"（同线反向段间距 <{HAIRPIN_GAP:.0f}px）")
    for edge_id, conflict in hairpins[:20]:
        print(f"✗ 发卡弯: {edge_id} 段{conflict[0]} vs 段{conflict[1]} "
              f"间距 {conflict[4]:.1f}")

    normalized = write_layout(layout, paths)
    with tempfile.TemporaryDirectory(prefix="svedit-ogdf-") as temp_dir:
        normalized_path = Path(temp_dir) / "layout.json"
        normalized_path.write_text(json.dumps(normalized), encoding="utf-8")
        command = [sys.executable, str(TARGET_RENDERER), str(normalized_path),
                   args.ours, args.output]
        if args.suffix:
            command.append(args.suffix)
        result = subprocess.run(command, check=False)
        return result.returncode or (1 if conflicts or leads or hairpins else 0)


if __name__ == "__main__":
    sys.exit(main())
