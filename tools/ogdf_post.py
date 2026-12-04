#!/usr/bin/env python3
"""OGDF 精修风格的端口与车道后处理（4×3 网格 + 通道路由之后）。

按顺序执行：端口方块避让 → 同面排序/交换/全排列/三槽轮换 → 扫掠滑动 →
扇出换位 → 快速换面 → 换面后再排序 → 车道平移；每一步都过 A11 8px、
A12 13px、发卡、标题带、块体、端口方块六类门槛，按（交叉, 拐弯, 长度）
严格变优才接受。
"""

import collections
import itertools
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import ogdf_channel_router as router
import render_elk_post as ep
import render_ogdf_style as base

SHORT = lambda value: value.replace("PRJ_TOP_", "").replace("DUT_TOP_", "")

SQ_SIZE = 6.0

SQ_HALF = 3.0

def port_squares(paths, endpoints):
    result = []
    for edge_id, points in paths.items():
        for at_start, block, point in (
                (True, endpoints[edge_id][0], points[0]),
                (False, endpoints[edge_id][1], points[-1])):
            face = ep.face_of(block, point)
            if face == "E":
                x0, y0 = block["x"] + block["w"], point[1] - SQ_HALF
            elif face == "W":
                x0, y0 = block["x"] - SQ_SIZE, point[1] - SQ_HALF
            elif face == "N":
                x0, y0 = point[0] - SQ_HALF, block["y"] - SQ_SIZE
            else:
                x0, y0 = point[0] - SQ_HALF, block["y"] + block["h"]
            result.append((edge_id, at_start, x0, y0))
    return result

def square_hits(paths, endpoints, pad=0.5, edge_id=None):
    """线段穿过别的端点小方块（自己的首末方块不算）。"""
    squares = port_squares(paths, endpoints)
    cell = 8.0
    buckets = {"y": collections.defaultdict(list),
               "x": collections.defaultdict(list)}
    for item in squares:
        x0, y0 = item[2], item[3]
        for key in range(int((y0 - pad) // cell),
                         int((y0 + SQ_SIZE + pad) // cell) + 1):
            buckets["y"][key].append(item)
        for key in range(int((x0 - pad) // cell),
                         int((x0 + SQ_SIZE + pad) // cell) + 1):
            buckets["x"][key].append(item)
    hits = []
    for current_id, points in paths.items():
        if edge_id is not None and current_id != edge_id:
            continue
        last = len(points) - 2
        for index, (a, b) in enumerate(zip(points, points[1:])):
            rect = base.segment_rect(a, b)
            if abs(a[1] - b[1]) < 0.01:
                axis, span = "y", (rect[1] - pad, rect[1] + rect[3] + pad)
            elif abs(a[0] - b[0]) < 0.01:
                axis, span = "x", (rect[0] - pad, rect[0] + rect[2] + pad)
            else:
                axis, span = None, None
            if axis is None:
                candidates = set(squares)
            else:
                candidates = {item for key in range(int(span[0] // cell),
                                                    int(span[1] // cell) + 1)
                              for item in buckets[axis].get(key, ())}
            for other_id, other_at, x0, y0 in candidates:
                if other_id == current_id and (
                        (other_at and index == 0)
                        or ((not other_at) and index == last)):
                    continue
                if base.rects_overlap(
                        rect, (x0 - pad, y0 - pad,
                               SQ_SIZE + 2 * pad, SQ_SIZE + 2 * pad)):
                    hits.append((current_id, index, other_id, other_at,
                                 x0, y0))
    return hits

CHECK_SQUARES = False

def gates(paths, endpoints, blocks, bands, check_squares=None):
    if check_squares is None:
        check_squares = CHECK_SQUARES
    if _sync_pairs(paths)["total_conf"]:
        return False
    if check_squares and square_hits(paths, endpoints):
        return False
    if base.lead_violations(paths, endpoints):
        return False
    if base.hairpin_conflicts_paths(paths):
        return False
    if base.count_metrics(paths, blocks, bands)[1]:
        return False
    return not module_hits(paths, endpoints, blocks)

_PAIRS = {"paths": None, "cross": {}, "conf": {},
          "total_cross": 0, "total_conf": 0}

def _rebuild_pairs(paths):
    cache = _PAIRS
    ids = sorted(paths)
    cache["cross"], cache["conf"] = {}, {}
    cache["total_cross"] = cache["total_conf"] = 0
    for first_index in range(len(ids)):
        first = ids[first_index]
        for second in ids[first_index + 1:]:
            key = (first, second)
            cross = ep.crossings_between(paths, first, second)
            conf = len(base.line_conflicts({first: paths[first],
                                            second: paths[second]}))
            cache["cross"][key] = cross
            cache["conf"][key] = conf
            cache["total_cross"] += cross
            cache["total_conf"] += conf
    cache["paths"] = {edge_id: list(points)
                      for edge_id, points in paths.items()}
    return cache

def _sync_pairs(paths):
    """只重算发生变化的边与其他边的线对，候选评分从 O(E²) 降到 O(E)。"""
    cache = _PAIRS
    old = cache["paths"]
    if old is None:
        return _rebuild_pairs(paths)
    changed = [edge_id for edge_id in set(paths) | set(old)
               if paths.get(edge_id) != old.get(edge_id)]
    if not changed:
        return cache
    if len(changed) > 8 or any(edge_id not in paths for edge_id in old):
        return _rebuild_pairs(paths)
    ids = sorted(paths)
    for edge_id in changed:
        for other in ids:
            if other == edge_id:
                continue
            key = (edge_id, other) if edge_id < other else (other, edge_id)
            cache["total_cross"] -= cache["cross"].get(key, 0)
            cache["total_conf"] -= cache["conf"].get(key, 0)
            cross = ep.crossings_between(paths, edge_id, other)
            conf = len(base.line_conflicts({edge_id: paths[edge_id],
                                            other: paths[other]}))
            cache["cross"][key] = cross
            cache["conf"][key] = conf
            cache["total_cross"] += cross
            cache["total_conf"] += conf
    cache["paths"] = {edge_id: list(points)
                      for edge_id, points in paths.items()}
    return cache

def score(paths):
    cache = _sync_pairs(paths)
    return (cache["total_cross"],
            sum(len(points) - 2 for points in paths.values()),
            round(sum(base.path_length(points) for points in paths.values()), 1))

def sort_ports(paths, endpoints, blocks, bands):
    by_id = {block["id"]: block for block in blocks}
    for _ in range(4):
        improved = False
        for (owner_id, face), items in port_groups(paths, endpoints).items():
            if len(items) < 2:
                continue
            slots = sorted(item[2] for item in items)
            ordered = sorted(items, key=lambda item: (item[3], item[0], item[1]))
            if ordered == items and [item[2] for item in items] == slots:
                continue
            trial = dict(paths)
            okay = True
            for item, slot in zip(ordered, slots):
                candidate = ep.reanchor_endpoint(
                    paths[item[0]], by_id[owner_id], item[1], slot)
                if candidate is None:
                    okay = False
                    break
                trial[item[0]] = router.simplify_path(candidate)
            if not okay or not gates(trial, endpoints, blocks, bands):
                continue
            if score(trial) < score(paths):
                paths = trial
                improved = True
                print(f"同面排序：模块 {owner_id} {face} 面，"
                      f"交叉 {score(paths)[0]}")
                break
        if not improved:
            break
    return paths

def swap_ports(paths, endpoints, blocks, bands):
    """同面任意两两交换端口槽位，按总交叉/拐弯/长度验收。"""
    by_id = {block["id"]: block for block in blocks}
    for _ in range(4):
        improved = False
        for (owner_id, face), items in port_groups(paths, endpoints).items():
            if len(items) < 2:
                continue
            owner = by_id[owner_id]
            items = sorted(items, key=lambda item: item[2])
            slots = [item[2] for item in items]
            current = score(paths)
            best = None
            for first in range(len(items)):
                for second in range(first + 1, len(items)):
                    assignment = list(slots)
                    assignment[first], assignment[second] =                         assignment[second], assignment[first]
                    trial = dict(paths)
                    okay = True
                    for item, slot in zip(items, assignment):
                        candidate = ep.reanchor_endpoint(
                            paths[item[0]], owner, item[1], slot)
                        if candidate is None:
                            okay = False
                            break
                        trial[item[0]] = router.simplify_path(candidate)
                    if not okay or not gates(trial, endpoints, blocks, bands):
                        continue
                    value = score(trial)
                    if value < current and (best is None or value < best[0]):
                        best = (value, trial)
            if best is not None:
                paths = best[1]
                print(f"端口交换：模块 {owner_id} {face} 面，交叉 {best[0][0]}")
                improved = True
                break
        if not improved:
            break
    return paths

def permute_ports(paths, endpoints, blocks, bands):
    """面内端口 ≤4 时做全排列，补充两两交换覆盖不到的循环换位。"""
    by_id = {block["id"]: block for block in blocks}
    for _ in range(3):
        improved = False
        for (owner_id, face), items in port_groups(paths, endpoints).items():
            if len(items) < 2 or len(items) > 4:
                continue
            owner = by_id[owner_id]
            items = sorted(items, key=lambda item: item[2])
            slots = [item[2] for item in items]
            current = score(paths)
            best = None
            for permutation in itertools.permutations(slots):
                trial = dict(paths)
                okay = True
                for item, slot in zip(items, permutation):
                    candidate = ep.reanchor_endpoint(
                        paths[item[0]], owner, item[1], slot)
                    if candidate is None:
                        okay = False
                        break
                    trial[item[0]] = router.simplify_path(candidate)
                if not okay or not gates(trial, endpoints, blocks, bands):
                    continue
                value = score(trial)
                if value < current and (best is None or value < best[0]):
                    best = (value, trial)
            if best is not None:
                paths = best[1]
                print(f"端口全排列：模块 {owner_id} {face} 面，交叉 {best[0][0]}")
                improved = True
                break
        if not improved:
            break
    return paths

def cycle_ports(paths, endpoints, blocks, bands):
    """三个槽位的循环换位（覆盖两两交换做不到的轮换）。"""
    by_id = {block["id"]: block for block in blocks}
    for _ in range(3):
        improved = False
        for (owner_id, face), items in port_groups(paths, endpoints).items():
            if len(items) < 3:
                continue
            owner = by_id[owner_id]
            items = sorted(items, key=lambda item: item[2])
            slots = [item[2] for item in items]
            current = score(paths)
            best = None
            for combo in itertools.combinations(range(len(items)), 3):
                for order in ((combo[1], combo[2], combo[0]),
                              (combo[2], combo[0], combo[1])):
                    trial = dict(paths)
                    okay = True
                    for target, source in zip(combo, order):
                        item = items[source]
                        candidate = ep.reanchor_endpoint(
                            paths[item[0]], owner, item[1], slots[target])
                        if candidate is None:
                            okay = False
                            break
                        trial[item[0]] = router.simplify_path(candidate)
                    if not okay or not gates(trial, endpoints, blocks, bands):
                        continue
                    value = score(trial)
                    if value < current and (best is None or value < best[0]):
                        best = (value, trial)
            if best is not None:
                paths = best[1]
                print(f"端口轮换：模块 {owner_id} {face} 面，"
                      f"交叉 {best[0][0]}，拐弯 {best[0][1]}")
                improved = True
                break
        if not improved:
            break
    return paths

def slide_ports_sweep(paths, endpoints, blocks, bands, passes=3):
    """滑动的一遍扫版：接受改进后继续扫下一条，不从头重来。"""
    by_id = {block["id"]: block for block in blocks}
    for _ in range(passes):
        improved = False
        for edge_id, points in list(paths.items()):
            source, target = endpoints[edge_id]
            for at_start, owner, point in ((True, source, paths[edge_id][0]),
                                           (False, target, paths[edge_id][-1])):
                points = paths[edge_id]
                if len(points) < 2:
                    continue
                face = ep.face_of(owner, point)
                along = point[1] if face in ("W", "E") else point[0]
                if face in ("W", "E"):
                    low, high = owner["y"] + 10.0, owner["y"] + owner["h"] - 10.0
                else:
                    low, high = owner["x"] + 10.0, owner["x"] + owner["w"] - 10.0
                rest = points[2:] if at_start else points[:-2]
                candidates = {round(item[1] if face in ("W", "E") else item[0], 2)
                              for item in rest}
                for step in (-24, -16, -8, 8, 16, 24):
                    value = along + step
                    if low <= value <= high:
                        candidates.add(round(value, 2))
                occupied = [item[2] for item in port_groups(paths, endpoints).get(
                    (owner["id"], face), []) if item[0] != edge_id]
                current = score(paths)
                best = None
                for value in sorted(candidates):
                    if abs(value - along) < 0.5 or not (low <= value <= high):
                        continue
                    if any(abs(value - other) < 9.7 for other in occupied):
                        continue
                    candidate = ep.reanchor_endpoint(points, owner, at_start, value)
                    if candidate is None:
                        continue
                    candidate = router.simplify_path(candidate)
                    trial = dict(paths)
                    trial[edge_id] = candidate
                    if not gates(trial, endpoints, blocks, bands):
                        continue
                    value_score = score(trial)
                    if value_score[0] > current[0]:
                        continue
                    if value_score[0] < current[0] \
                            or value_score[1] < current[1] \
                            or (value_score[1] == current[1]
                                and value_score[2] + 2.0 < current[2]):
                        if best is None or value_score < best[0]:
                            best = (value_score, candidate, value)
                if best is not None:
                    paths[edge_id] = best[1]
                    print(f"扫掠滑动 {edge_id}：{along:.0f} → {best[2]:.0f}，"
                          f"交叉 {best[0][0]}，拐弯 {best[0][1]}")
                    improved = True
        if not improved:
            break
    return paths

def shift_lanes(paths, endpoints, blocks, bands, passes=2, min_len=100.0):
    """整段车道平移：长横/竖段整体加减偏移，减少交叉或拐弯后接受。"""
    deltas = (-48.0, -40.0, -32.0, -24.0, -16.0,
              16.0, 24.0, 32.0, 40.0, 48.0)
    for _ in range(passes):
        improved = False
        for edge_id in list(paths):
            points = paths[edge_id]
            for index in range(1, len(points) - 2):
                a, b = points[index], points[index + 1]
                horizontal = abs(a[1] - b[1]) < 0.01
                length = abs(b[0] - a[0]) if horizontal else abs(b[1] - a[1])
                if length < min_len:
                    continue
                current = score(paths)
                best = None
                for delta in deltas:
                    candidate = router.simplify_path(
                        ep.shift_segment(points, index, delta))
                    if candidate == points:
                        continue
                    trial = dict(paths)
                    trial[edge_id] = candidate
                    if not gates(trial, endpoints, blocks, bands):
                        continue
                    value = score(trial)
                    if value < current and (best is None or value < best[0]):
                        best = (value, candidate, delta)
                if best is not None:
                    paths[edge_id] = best[1]
                    print(f"车道平移 {edge_id} 段{index}：{best[2]:+.0f}px，"
                          f"交叉 {best[0][0]}，拐弯 {best[0][1]}")
                    improved = True
                    break
        if not improved:
            break
    return paths

def face_groups(paths, endpoints):
    result = collections.defaultdict(list)
    for edge_id, points in paths.items():
        source, target = endpoints[edge_id]
        for at_start, owner, point, other in (
                (True, source, points[0], points[-1]),
                (False, target, points[-1], points[0])):
            face = ep.face_of(owner, point)
            along = point[1] if face in ("W", "E") else point[0]
            other_along = other[1] if face in ("W", "E") else other[0]
            result[(owner["id"], face, at_start)].append(
                (edge_id, along, other_along))
    return result

def port_groups(paths, endpoints):
    """按物理面分组，出/入端口放在同一组，允许互换。"""
    result = collections.defaultdict(list)
    for edge_id, points in paths.items():
        source, target = endpoints[edge_id]
        for at_start, owner, point, other in (
                (True, source, points[0], points[-1]),
                (False, target, points[-1], points[0])):
            face = ep.face_of(owner, point)
            along = point[1] if face in ("W", "E") else point[0]
            other_along = other[1] if face in ("W", "E") else other[0]
            result[(owner["id"], face)].append(
                (edge_id, at_start, along, other_along))
    return result

def module_hits(paths, endpoints, blocks):
    """与渲染器 A7 对齐：任何线段都不得进入块体内缩 1px 的矩形。

    不能按「源/目标前两段」豁免——换面拼接可能让首/末段横穿自己的块体。
    """
    for points in paths.values():
        for a, b in zip(points, points[1:]):
            rect = base.segment_rect(a, b)
            for block in blocks:
                if base.rects_overlap(rect, (block["x"] + 1, block["y"] + 1,
                                            block["w"] - 2, block["h"] - 2)):
                    return True
    return False

def _face_normal(block, point):
    face = ep.face_of(block, point)
    if face == "E":
        return (1.0, 0.0)
    if face == "W":
        return (-1.0, 0.0)
    if face == "N":
        return (0.0, -1.0)
    return (0.0, 1.0)

def _square_obstacles(paths, endpoints, edge_id):
    fake = []
    for index, item in enumerate(port_squares(paths, endpoints)):
        if item[0] == edge_id:
            continue
        fake.append({"id": 100000 + index, "x": item[2] - 1.0,
                     "y": item[3] - 1.0, "w": SQ_SIZE + 2.0,
                     "h": SQ_SIZE + 2.0})
    return fake

def repair_squares(paths, endpoints, blocks, bands, rounds=12):
    """线段穿过端点小方块时，优先小幅平移，其次挪相邻段，最后带障碍重路由。"""
    deltas = (2, -2, 4, -4, 6, -6, 8, -8, 10, -10, 12, -12,
              16, -16, 20, -20, 24, -24, 30, -30, 32, -32, 40, -40,
              48, -48)
    for _ in range(rounds):
        hits = square_hits(paths, endpoints)
        if not hits:
            break
        edge_id, index = hits[0][0], hits[0][1]
        current = score(paths)
        points = paths[edge_id]
        best = None

        def evaluate(candidate, allowance):
            trial = dict(paths)
            trial[edge_id] = candidate
            if square_hits(trial, endpoints, edge_id=edge_id):
                return None
            if not gates(trial, endpoints, blocks, bands, check_squares=False):
                return None
            value = score(trial)
            if value[0] > current[0] + allowance or value[1] > current[1] + 2:
                return None
            return value

        for delta in deltas:
            candidate = router.simplify_path(
                ep.shift_segment(points, index, delta))
            if candidate == points:
                continue
            value = evaluate(candidate, 2)
            if value is not None and (best is None or value < best[0]):
                best = (value, candidate, f"平移段{index} {delta:+d}px")
        if best is None:
            for other in range(len(points) - 1):
                if other == index:
                    continue
                for delta in (-48, -32, -24, -16, 16, 24, 32, 48):
                    moved = router.simplify_path(
                        ep.shift_segment(points, index, delta))
                    if moved == points:
                        continue
                    for delta2 in (-48, -32, -24, -16, 16, 24, 32, 48):
                        candidate = router.simplify_path(
                            ep.shift_segment(moved, other, delta2))
                        value = evaluate(candidate, 2)
                        if value is not None and (best is None or value < best[0]):
                            best = (value, candidate,
                                    f"平移段{index}{delta:+d}/段{other}{delta2:+d}")
                    if best is not None:
                        break
                if best is not None:
                    break
        if best is None:
            source, target = endpoints[edge_id]
            used = [segment for other_id, other_points in paths.items()
                    if other_id != edge_id
                    for segment in router.segments(other_points)]
            candidate = router.route_fixed(
                points[0], _face_normal(source, points[0]),
                points[-1], _face_normal(target, points[-1]),
                blocks + _square_obstacles(paths, endpoints, edge_id),
                used, router.title_bands(blocks))
            if candidate is not None:
                candidate = router.simplify_path(candidate)
                value = evaluate(candidate, 6)
                if value is not None:
                    best = (value, candidate, "重路由")
        if best is None:
            print(f"方块避让失败 {edge_id} 段{index}")
            break
        paths[edge_id] = best[1]
        print(f"方块避让 {edge_id}：{best[2]}，交叉 {best[0][0]}，"
              f"拐弯 {best[0][1]}")
    return paths

def swap_fanout(paths, endpoints, blocks, bands):
    by_id = {block["id"]: block for block in blocks}
    for _ in range(3):
        improved = False
        for (owner_id, face, at_start), items in face_groups(paths, endpoints).items():
            if len(items) < 2:
                continue
            for first_index in range(len(items)):
                for second_index in range(first_index + 1, len(items)):
                    first_id, first_along, first_other = items[first_index]
                    second_id, second_along, second_other = items[second_index]
                    pair_before = ep.crossings_between(paths, first_id, second_id)
                    if pair_before == 0:
                        continue
                    owner = by_id[owner_id]
                    points_first = paths[first_id]
                    points_second = paths[second_id]
                    first_point = points_first[0] if at_start else points_first[-1]
                    first_lead = points_first[1] if at_start else points_first[-2]
                    second_point = points_second[0] if at_start else points_second[-1]
                    second_lead = points_second[1] if at_start else points_second[-2]
                    if face in ("W", "E"):
                        first_lane, second_lane = first_lead[0], second_lead[0]
                    else:
                        first_lane, second_lane = first_lead[1], second_lead[1]
                    current = score(paths)
                    best = None

                    def build(points, along, lane):
                        if face in ("W", "E"):
                            square = owner["x"] - ep.SNAP if face == "W" \
                                else owner["x"] + owner["w"] + ep.SNAP
                            point = (square, along)
                            lead = (lane, along)
                        else:
                            square = owner["y"] - ep.SNAP if face == "N" \
                                else owner["y"] + owner["h"] + ep.SNAP
                            point = (along, square)
                            lead = (along, lane)
                        if at_start:
                            paths_built = []
                            for k in (2, 3):
                                if k < len(points):
                                    paths_built += ep.join_start_path(points, point, lead, k)
                            return paths_built
                        paths_built = []
                        for k in (len(points) - 3, len(points) - 4):
                            if 0 <= k < len(points) - 1:
                                paths_built += ep.join_end_path(points, point, lead, k)
                        return paths_built

                    for first_path in build(points_first, second_along, second_lane):
                        first_path = router.simplify_path(first_path)
                        for second_path in build(points_second, first_along, first_lane):
                            second_path = router.simplify_path(second_path)
                            trial = dict(paths)
                            trial[first_id] = first_path
                            trial[second_id] = second_path
                            pair_after = ep.crossings_between(trial, first_id, second_id)
                            if pair_after >= pair_before:
                                continue
                            if not gates(trial, endpoints, blocks, bands):
                                continue
                            value = score(trial)
                            if value[0] > current[0]:
                                continue
                            if best is None or value < best[0]:
                                best = (value, trial)
                    if best is not None:
                        paths = best[1]
                        print(f"扇出换位 {first_id}/{second_id}："
                              f"交叉 {pair_before}→{best[0][0]}")
                        improved = True
                        break
                if improved:
                    break
            if improved:
                break
        if not improved:
            break
    return paths

def switch_faces_quick(paths, endpoints, blocks, bands, passes=12):
    """四面换边的精简版：四面都试，但每面只试 1-3 个沿面值、只拼一种 k。"""
    by_id = {block["id"]: block for block in blocks}
    ceiling = sum(base.path_length(points) for points in paths.values()) * 1.01
    for _ in range(passes):
        improved = False
        for edge_id, points in list(paths.items()):
            source, target = endpoints[edge_id]
            for at_start, owner, other in ((True, source, target),
                                           (False, target, source)):
                if len(points) < 4:
                    continue
                point = points[0] if at_start else points[-1]
                old_face = ep.face_of(owner, point)
                dx = (other["x"] + other["w"] / 2.0) \
                    - (owner["x"] + owner["w"] / 2.0)
                dy = (other["y"] + other["h"] / 2.0) \
                    - (owner["y"] + owner["h"] / 2.0)
                faces = [name for name, _ in sorted(
                    (("E", dx), ("W", -dx), ("S", dy), ("N", -dy)),
                    key=lambda item: -item[1])]
                current = score(paths)
                best = None
                for face in faces:
                    if face == old_face:
                        continue
                    if face in ("W", "E"):
                        low, high = owner["y"] + 7.0, owner["y"] + owner["h"] - 7.0
                    else:
                        low, high = owner["x"] + 7.0, owner["x"] + owner["w"] - 7.0
                    values = {round(min(max(
                        other["y"] if face in ("W", "E") else other["x"],
                        low), high), 2)}
                    if face == "N":
                        band = base.title_band(
                            dict(owner, name=ep.SHORT(owner["name"])))
                        for value in (band[0] - 7.0, band[0] + band[2] + 7.0):
                            values.add(round(min(max(value, low), high), 2))
                    occupied = [item[2] for item in port_groups(
                        paths, endpoints).get((owner["id"], face), [])
                        if item[0] != edge_id]
                    if face in ("W", "E"):
                        square = owner["x"] - ep.SNAP if face == "W" \
                            else owner["x"] + owner["w"] + ep.SNAP
                        normal = -1.0 if face == "W" else 1.0
                        base_point = (square, 0.0)
                        base_lead = (square + normal * 13.0, 0.0)
                    else:
                        square = owner["y"] - ep.SNAP if face == "N" \
                            else owner["y"] + owner["h"] + ep.SNAP
                        normal = -1.0 if face == "N" else 1.0
                        base_point = (0.0, square)
                        base_lead = (0.0, square + normal * 13.0)
                    for along in sorted(values):
                        if any(abs(along - other_along) < 9.7
                               for other_along in occupied):
                            continue
                        if face in ("W", "E"):
                            point_at = (base_point[0], along)
                            lead_at = (base_lead[0], along)
                        else:
                            point_at = (along, base_point[1])
                            lead_at = (along, base_lead[1])
                        if at_start:
                            joins = ep.join_start_path(points, point_at,
                                                       lead_at, 2)
                        else:
                            joins = ep.join_end_path(points, point_at,
                                                     lead_at, len(points) - 3)
                        for candidate in joins:
                            candidate = router.simplify_path(candidate)
                            if base.path_length(candidate) > \
                                    base.path_length(points) + 100.0:
                                continue
                            trial = dict(paths)
                            trial[edge_id] = candidate
                            if not gates(trial, endpoints, blocks, bands):
                                continue
                            value_score = score(trial)
                            if value_score[0] > current[0] \
                                    or value_score[1] > current[1]:
                                continue
                            if value_score[2] > ceiling:
                                continue
                            if best is None or value_score < best[0]:
                                best = (value_score, candidate, face)
                if best is not None and best[0] < current:
                    paths[edge_id] = best[1]
                    print(f"快速换面 {edge_id}：{old_face} → {best[2]}，"
                          f"交叉 {best[0][0]}，拐弯 {best[0][1]}")
                    improved = True
                    break
            if improved:
                break
        if not improved:
            break
    return paths

def run(paths, endpoints, blocks):
    """对通道路由结果做端口/车道整理，返回整理后的路径。"""
    global CHECK_SQUARES
    bands = [base.title_band(dict(block, name=SHORT(block["name"])))
             for block in blocks]
    _rebuild_pairs(paths)
    paths = repair_squares(paths, endpoints, blocks, bands)
    CHECK_SQUARES = True
    variants = []

    def consider(name, trial):
        if gates(trial, endpoints, blocks, bands):
            variants.append((score(trial), name, trial))

    ordered = sort_ports(dict(paths), endpoints, blocks, bands)
    swapped = swap_ports(dict(ordered), endpoints, blocks, bands)
    permuted = permute_ports(dict(swapped), endpoints, blocks, bands)
    cycled = cycle_ports(dict(permuted), endpoints, blocks, bands)
    slid = slide_ports_sweep(dict(cycled), endpoints, blocks, bands)
    fanned = swap_fanout(dict(slid), endpoints, blocks, bands)
    consider("排序·交换·全排列·轮换·扫掠滑动·扇出", fanned)

    quick = switch_faces_quick(dict(fanned), endpoints, blocks, bands)
    consider("+快速换面", quick)
    reordered = cycle_ports(permute_ports(swap_ports(
        sort_ports(dict(quick), endpoints, blocks, bands),
        endpoints, blocks, bands), endpoints, blocks, bands),
        endpoints, blocks, bands)
    settled = slide_ports_sweep(dict(reordered), endpoints, blocks, bands)
    consider("+换面后再排序·扫掠滑动", settled)
    consider("+车道平移", shift_lanes(dict(settled), endpoints, blocks, bands))

    if not variants:
        # 与产品 RouteOptimizer 一致：整组都不满足闸门时保留路由原始路径，
        # 让调用方按既有指标报告违规，而不是在这里抛异常。
        print("端口后处理：无可用变体，保留原始路径")
        return paths
    variants.sort(key=lambda item: item[0])
    final_score, chosen, result = variants[0]
    print(f"端口后处理：{chosen}；交叉 {final_score[0]}，拐弯 {final_score[1]}，"
          f"长度 {final_score[2]:.0f}")
    return result
