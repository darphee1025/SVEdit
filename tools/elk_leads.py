"""ELK 方案端点引出段约束：首弯距线起点 ≥6px，末弯距箭头尖 ≥13px。

方块外缘在块边外 6px，因此原始端点（块边）到首/末弯分别至少 12px/19px。
直接复用 OGDF 的引出段延长逻辑；标题在上方时仍把标题带作为障碍。
"""

import json
import math

import render_ogdf_style as ogdf

SQ_OUTER = 6.0
START_MIN_VISIBLE = 6.0
END_MIN_VISIBLE = 13.0
EPS = 1e-6


def flatten(edge):
    points = []
    for section in edge.get("sections", []):
        start = (section["startPoint"]["x"], section["startPoint"]["y"])
        if not points or points[-1] != start:
            points.append(start)
        for bend in section.get("bendPoints", []):
            points.append((bend["x"], bend["y"]))
        points.append((section["endPoint"]["x"], section["endPoint"]["y"]))
    return simplify(points)


def simplify(points):
    result = []
    for point in points:
        if result and math.hypot(point[0] - result[-1][0],
                                 point[1] - result[-1][1]) < EPS:
            continue
        result.append(point)
        while len(result) >= 3:
            a, b, c = result[-3], result[-2], result[-1]
            same_x = abs(a[0] - b[0]) < EPS and abs(b[0] - c[0]) < EPS
            same_y = abs(a[1] - b[1]) < EPS and abs(b[1] - c[1]) < EPS
            if same_x or same_y:
                del result[-2]
            else:
                break
    return result


def write_sections(edge, points):
    edge["sections"] = [{
        "startPoint": {"x": points[0][0], "y": points[0][1]},
        "bendPoints": [{"x": x, "y": y} for x, y in points[1:-1]],
        "endPoint": {"x": points[-1][0], "y": points[-1][1]},
    }]


def square_outer(block, face, along):
    if face == "W":
        return block["x"] - SQ_OUTER, along
    if face == "E":
        return block["x"] + block["w"] + SQ_OUTER, along
    if face == "N":
        return along, block["y"] - SQ_OUTER
    return along, block["y"] + block["h"] + SQ_OUTER


def visible_leads(points, source, target):
    start = math.hypot(points[1][0] - square_outer(
        source, ogdf.face_of(source, points[0]),
        points[0][1] if ogdf.face_of(source, points[0]) in ("W", "E") else points[0][0])[0],
        points[1][1] - square_outer(
        source, ogdf.face_of(source, points[0]),
        points[0][1] if ogdf.face_of(source, points[0]) in ("W", "E") else points[0][0])[1])
    face = ogdf.face_of(target, points[-1])
    end_point = square_outer(
        target, face,
        points[-1][1] if face in ("W", "E") else points[-1][0])
    end = math.hypot(points[-2][0] - end_point[0],
                     points[-2][1] - end_point[1])
    return start, end



def force_lead(points, block, side, raw_min):
    """把首/末弯所在车道整体移到最小引出距离；需要至少 4 个点。"""
    if len(points) < 4:
        return points
    point = points[0] if side == 0 else points[-1]
    inward = points[1] if side == 0 else points[-2]
    face = ogdf.face_of(block, point)
    horizontal = abs(point[1] - inward[1]) < EPS
    vertical = abs(point[0] - inward[0]) < EPS
    lead = math.hypot(inward[0] - point[0], inward[1] - point[1])
    if lead >= raw_min - 0.01:
        return points
    second = points[2] if side == 0 else points[-3]
    third = points[3] if side == 0 else points[-4]
    result = list(points)
    if face in ("W", "E"):
        if not horizontal or abs(inward[0] - second[0]) > EPS:
            return points
        if side == 0 and abs(second[1] - third[1]) > EPS:
            return points
        if side == 1 and abs(second[1] - third[1]) > EPS:
            return points
        new_x = point[0] + (raw_min if face == "E" else -raw_min)
        if side == 0:
            result[1] = (new_x, result[1][1])
            result[2] = (new_x, result[2][1])
        else:
            result[-2] = (new_x, result[-2][1])
            result[-3] = (new_x, result[-3][1])
    else:
        if not vertical or abs(inward[1] - second[1]) > EPS:
            return points
        if abs(second[0] - third[0]) > EPS:
            return points
        new_y = point[1] + (raw_min if face == "S" else -raw_min)
        if side == 0:
            result[1] = (result[1][0], new_y)
            result[2] = (result[2][0], new_y)
        else:
            result[-2] = (result[-2][0], new_y)
            result[-3] = (result[-3][0], new_y)
    result = simplify(result)
    for index in range(len(result) - 1):
        if (abs(result[index][0] - result[index + 1][0]) > EPS
                and abs(result[index][1] - result[index + 1][1]) > EPS):
            return points
    return result

def enforce(layout, ours, titles_above):
    blocks = {
        int(child["id"]): {
            "x": float(child["x"]), "y": float(child["y"]),
            "w": float(child["width"]), "h": float(child["height"]),
            "name": "",
        } for child in layout.get("children", [])
    }
    names = {int(node["index"]): node.get("module", str(node["index"]))
             for node in ours.get("nodes", [])}
    for index, block in blocks.items():
        block["name"] = names.get(index, str(index)).replace(
            "PRJ_TOP_", "").replace("DUT_TOP_", "")
    bundles = ours.get("bundles", [])
    paths = {}
    endpoints = {}
    for edge in layout.get("edges", []):
        edge_id = edge["id"]
        digits = edge_id.lstrip("m")
        if not digits.isdigit():
            continue
        index = int(digits)
        if index < 0 or index >= len(bundles):
            continue
        bundle = bundles[index]
        if bundle.get("kind") != 0:
            continue
        if bundle.get("from", -1) not in blocks or bundle.get("to", -1) not in blocks:
            continue
        paths[edge_id] = flatten(edge)
        endpoints[edge_id] = (blocks[bundle["from"]], blocks[bundle["to"]])

    block_list = list(blocks.values())
    bands = []
    if titles_above:
        bands = [ogdf.title_band(dict(block, name=block["name"]))
                 for block in block_list]
    ogdf.enforce_outward_leads(
        paths, block_list, bands, endpoints,
        start_min=START_MIN_VISIBLE + SQ_OUTER,
        end_min=END_MIN_VISIBLE + SQ_OUTER)
    for edge_id, points in list(paths.items()):
        source, target = endpoints[edge_id]
        points = force_lead(points, source, 0, START_MIN_VISIBLE + SQ_OUTER)
        points = force_lead(points, target, 1, END_MIN_VISIBLE + SQ_OUTER)
        paths[edge_id] = points
    conflicts = _separate_lines(paths, block_list, bands, endpoints)
    print(f"线间距：中心距 ≥{MIN_LINE_CENTER:.0f}px"
          f"，冲突 {conflicts} 条")

    minimum_start = None
    minimum_end = None
    short_start = 0
    short_end = 0
    for edge in layout.get("edges", []):
        edge_id = edge["id"]
        if edge_id not in paths:
            continue
        points = simplify(paths[edge_id])
        if len(points) < 2:
            continue
        source, target = endpoints[edge_id]
        start, end = visible_leads(points, source, target)
        minimum_start = start if minimum_start is None else min(minimum_start, start)
        minimum_end = end if minimum_end is None else min(minimum_end, end)
        if start < START_MIN_VISIBLE - 0.05:
            short_start += 1
            if short_start <= 4:
                print(f"  首弯不足 {edge_id}: {start:.1f}px {points}")
        if end < END_MIN_VISIBLE - 0.05:
            short_end += 1
            if short_end <= 4:
                print(f"  末弯不足 {edge_id}: {end:.1f}px {points}")
        write_sections(edge, points)
    print(f"引出段：首弯最小 {minimum_start:.1f}px、末弯最小 {minimum_end:.1f}px；"
          f"<6px {short_start} 条、<13px {short_end} 条")
    return short_start, short_end


MIN_LINE_CENTER = 6.0


def _separate_lines(paths, blocks, bands, endpoints):
    """在保持端点/方块/引出段不动的前提下，把平行/重合线段推开。

    以中心距 LINE_WIDTH + 5px 为目标；只平移内部线段，端点方块不移动。
    """
    old_center_gap = ogdf.MIN_CENTER_GAP
    ogdf.MIN_CENTER_GAP = MIN_LINE_CENTER
    try:
        def valid(candidate, edge_id):
            for index in range(len(candidate) - 1):
                if (abs(candidate[index][0] - candidate[index + 1][0]) > EPS
                        and abs(candidate[index][1] - candidate[index + 1][1]) > EPS):
                    return False
            source, target = endpoints[edge_id]
            start, end = visible_leads(candidate, source, target)
            if (start < START_MIN_VISIBLE - 0.05
                    or end < END_MIN_VISIBLE - 0.05):
                return False
            return (not ogdf.path_violations(candidate, blocks, bands,
                                             block_clear=6.0, title_clear=4.0)
                    and not ogdf.hairpin_conflicts(candidate))

        def try_shift(points, segment, coordinate, edge_id):
            if segment <= 0 or segment >= len(points) - 2:
                return None
            candidate = ogdf.shift_segment(points, segment, coordinate,
                                           endpoints.get(edge_id))
            if candidate is None or not valid(candidate, edge_id):
                return None
            return candidate

        for _step in range(60):
            conflicts = ogdf.line_conflicts(paths)
            if not conflicts:
                break
            current_count = len(conflicts)
            best = None
            for conflict in conflicts:
                for edge_id, segment, other in (
                        (conflict[1], conflict[2], conflict[3]),
                        (conflict[4], conflict[5], conflict[6])):
                    points = paths[edge_id]
                    if segment <= 0 or segment >= len(points) - 2:
                        continue
                    a, b = points[segment], points[segment + 1]
                    horizontal = abs(a[1] - b[1]) <= EPS
                    current = a[1] if horizontal else a[0]
                    other_coord = other[0][1] if horizontal else other[0][0]
                    candidates = set()
                    for base in (current, other_coord):
                        for delta in (0.0, ogdf.MIN_CENTER_GAP, 8.0, 10.0,
                                      13.4, 16.0, 20.0, 24.0, 32.0, 40.0, 48.0, 60.0):
                            candidates.add(base + delta)
                            candidates.add(base - delta)
                    for coordinate in sorted(candidates,
                                             key=lambda value: abs(value - current)):
                        if abs(coordinate - current) < 0.5:
                            continue
                        candidate = try_shift(points, segment, coordinate, edge_id)
                        if candidate is None:
                            continue
                        trial = dict(paths)
                        trial[edge_id] = candidate
                        remaining = len(ogdf.line_conflicts(trial))
                        score = (remaining, len(candidate))
                        if remaining < current_count and (best is None
                                                          or score < best[0]):
                            best = (score, edge_id, candidate)
            if best is None:
                # 贪心卡住时，直接找能把剩余冲突清零的自由车道。
                for conflict in conflicts:
                    for edge_id, segment, other in (
                            (conflict[1], conflict[2], conflict[3]),
                            (conflict[4], conflict[5], conflict[6])):
                        points = paths[edge_id]
                        if segment <= 0 or segment >= len(points) - 2:
                            continue
                        a, b = points[segment], points[segment + 1]
                        horizontal = abs(a[1] - b[1]) <= EPS
                        current = a[1] if horizontal else a[0]
                        for delta in range(-80, 81, 2):
                            candidate = try_shift(points, segment,
                                                  current + delta, edge_id)
                            if candidate is None:
                                continue
                            trial = dict(paths)
                            trial[edge_id] = candidate
                            if not ogdf.line_conflicts(trial):
                                paths[edge_id] = candidate
                                return 0
                break
            paths[best[1]] = best[2]
        return len(ogdf.line_conflicts(paths))
    finally:
        ogdf.MIN_CENTER_GAP = old_center_gap
