#!/usr/bin/env python3
"""ELK 快速 · 端点方块间距实验（独立渲染文件，不改动原 ELK 快速方案）。

按面把方块中心推到目标间距（默认 14px），并给端点加一段正交小折线接到原
ELK 路径。面的长度放不下目标间距时，取该面最大可行间距并报告（不挪模块、
不改原渲染器）。

用法：
    render_elk_fast_ports.py <elk-layout.json> <ours-layout.json> <out.svg> [标题后缀]
"""

import argparse
import copy
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

import elk_leads

SQ_HALF = 3.0
TARGET_RENDERER = Path(__file__).with_name("render_target_style.py")


def flatten(edge):
    points = []
    for section in edge.get("sections", []):
        start = (section["startPoint"]["x"], section["startPoint"]["y"])
        if not points or points[-1] != start:
            points.append(start)
        for bend in section.get("bendPoints", []):
            points.append((bend["x"], bend["y"]))
        points.append((section["endPoint"]["x"], section["endPoint"]["y"]))
    return dedupe(points)


def dedupe(points):
    result = []
    for point in points:
        if not result or math.hypot(point[0] - result[-1][0],
                                    point[1] - result[-1][1]) > 1e-6:
            result.append(point)
    return result


def simplify(points):
    """去掉重合点和共线的中间点，避免端点搬移后留下小折线。"""
    points = dedupe(points)
    result = []
    for point in points:
        result.append(point)
        while len(result) >= 3:
            first, middle, last = result[-3], result[-2], result[-1]
            same_x = (abs(first[0] - middle[0]) < 1e-6
                      and abs(middle[0] - last[0]) < 1e-6)
            same_y = (abs(first[1] - middle[1]) < 1e-6
                      and abs(middle[1] - last[1]) < 1e-6)
            if same_x or same_y:
                del result[-2]
            else:
                break
    return result


def cleanup_jogs(points, max_short=8.0):
    """把长度小于 max_short 的中间折线并到相邻长段，去掉小台阶。

    只移动中间点，不动两端方块；移动后若相邻段不再正交则放弃该次调整。
    """
    points = simplify(points)
    changed = True
    while changed:
        changed = False
        for index in range(len(points) - 1):
            first, second = points[index], points[index + 1]
            length = math.hypot(second[0] - first[0], second[1] - first[1])
            if length >= max_short or length < 1e-6:
                continue
            vertical = abs(second[0] - first[0]) < 1e-6
            horizontal = abs(second[1] - first[1]) < 1e-6
            if not (vertical or horizontal):
                continue
            # 向左借：把 index-1 -> index 的长段平移到 index+1 的沿面坐标。
            if index - 1 > 0:
                previous = points[index - 1]
                before = points[index - 2]
                long_len = math.hypot(previous[0] - first[0],
                                      previous[1] - first[1])
                if long_len >= max_short:
                    if vertical and abs(previous[1] - first[1]) < 1e-6:
                        new_y = second[1]
                        if (abs(before[0] - previous[0]) < 1e-6
                                or abs(before[1] - new_y) < 1e-6):
                            points[index - 1] = (previous[0], new_y)
                            points[index] = (first[0], new_y)
                            points = simplify(points)
                            changed = True
                            break
                    if horizontal and abs(previous[0] - first[0]) < 1e-6:
                        new_x = second[0]
                        if (abs(before[1] - previous[1]) < 1e-6
                                or abs(before[0] - new_x) < 1e-6):
                            points[index - 1] = (new_x, previous[1])
                            points[index] = (new_x, first[1])
                            points = simplify(points)
                            changed = True
                            break
            # 向右借：把 index+1 -> index+2 的长段平移到 index 的沿面坐标。
            if index + 2 < len(points) - 1:
                following = points[index + 1]
                after = points[index + 2]
                long_len = math.hypot(after[0] - following[0],
                                      after[1] - following[1])
                if long_len >= max_short:
                    if vertical and abs(after[1] - following[1]) < 1e-6:
                        new_y = first[1]
                        if (abs(after[0] - following[0]) < 1e-6
                                or abs(points[index + 3][1] - new_y) < 1e-6):
                            points[index + 1] = (following[0], new_y)
                            points[index + 2] = (after[0], new_y)
                            points = simplify(points)
                            changed = True
                            break
                    if horizontal and abs(after[0] - following[0]) < 1e-6:
                        new_x = first[0]
                        if (abs(after[1] - following[1]) < 1e-6
                                or abs(points[index + 3][0] - new_x) < 1e-6):
                            points[index + 1] = (new_x, following[1])
                            points[index + 2] = (new_x, after[1])
                            points = simplify(points)
                            changed = True
                            break
    return points


def write_sections(edge, points):
    edge["sections"] = [{
        "startPoint": {"x": points[0][0], "y": points[0][1]},
        "bendPoints": [{"x": x, "y": y} for x, y in points[1:-1]],
        "endPoint": {"x": points[-1][0], "y": points[-1][1]},
    }]


def face_of(block, point):
    distances = {
        "W": abs(point[0] - block["x"]),
        "E": abs(point[0] - (block["x"] + block["w"])),
        "N": abs(point[1] - block["y"]),
        "S": abs(point[1] - (block["y"] + block["h"])),
    }
    return min(distances, key=distances.get)


def along_of(face, point):
    return point[1] if face in ("W", "E") else point[0]


def face_range(block, face, margin=4.0):
    if face in ("W", "E"):
        return block["y"] + margin, block["y"] + block["h"] - margin
    return block["x"] + margin, block["x"] + block["w"] - margin


def square_center(block, face, along):
    if face == "W":
        return block["x"] - SQ_HALF, along
    if face == "E":
        return block["x"] + block["w"] + SQ_HALF, along
    if face == "N":
        return along, block["y"] - SQ_HALF
    return along, block["y"] + block["h"] + SQ_HALF


def distribute(records, low, high, gap):
    """返回按原顺序排列的新沿面坐标、实际最小间距、是否达到目标。

    records: [{"along": float, "edge": str, "end": "s"|"t"}]
    """
    records = sorted(records, key=lambda item: (item["along"], item["edge"], item["end"]))
    count = len(records)
    if count <= 1:
        return records, [min(high, max(low, item["along"])) for item in records], None, True
    span = high - low
    if span < (count - 1) * gap:
        actual = span / (count - 1)
        return records, [low + index * actual for index in range(count)], actual, False

    positions = [min(high, max(low, item["along"])) for item in records]
    for index in range(1, count):
        positions[index] = max(positions[index], positions[index - 1] + gap)
    if positions[-1] > high:
        positions[-1] = high
        for index in range(count - 2, -1, -1):
            positions[index] = min(positions[index], positions[index + 1] - gap)
    if positions[0] < low:
        positions[0] = low
        for index in range(1, count):
            positions[index] = max(positions[index], positions[index - 1] + gap)
    # 有余量的面尽量回到原始车道，避免为 0.4~5px 的网格差加小台阶。
    for index, record in enumerate(records):
        original = min(high, max(low, record["along"]))
        if abs(positions[index] - original) < 1e-9:
            continue
        trial = list(positions)
        trial[index] = original
        if all(trial[position + 1] - trial[position] >= gap - 1e-6
               for position in range(count - 1)):
            positions = trial
    actual = min(positions[index + 1] - positions[index] for index in range(count - 1))
    return records, positions, actual, True


def reanchor_start(points, block, face, old_along, new_along):
    if abs(new_along - old_along) < 1e-6:
        return points
    lead = points[1]
    if face in ("W", "E"):
        border = block["x"] + block["w"] if face == "E" else block["x"]
        perpendicular = lead[0]
        if abs(lead[1] - old_along) > 1e-6:
            return simplify([(border, new_along), (perpendicular, new_along),
                             (perpendicular, lead[1])] + points[1:])
        if len(points) >= 3 and abs(points[2][0] - perpendicular) < 1e-6:
            return simplify([(border, new_along), (perpendicular, new_along)]
                            + points[2:])
        return simplify([(border, new_along), (perpendicular, new_along),
                         (perpendicular, old_along)] + points[2:])
    border = block["y"] + block["h"] if face == "S" else block["y"]
    perpendicular = lead[1]
    if abs(lead[0] - old_along) > 1e-6:
        return simplify([(new_along, border), (new_along, perpendicular),
                         (lead[0], perpendicular)] + points[1:])
    if len(points) >= 3 and abs(points[2][1] - perpendicular) < 1e-6:
        return simplify([(new_along, border), (new_along, perpendicular)]
                        + points[2:])
    return simplify([(new_along, border), (new_along, perpendicular),
                     (old_along, perpendicular)] + points[2:])


def reanchor_end(points, block, face, old_along, new_along):
    if abs(new_along - old_along) < 1e-6:
        return points
    lead = points[-2]
    if face in ("W", "E"):
        border = block["x"] + block["w"] if face == "E" else block["x"]
        perpendicular = lead[0]
        if len(points) >= 3 and abs(points[-3][0] - perpendicular) < 1e-6:
            return simplify(points[:-2] + [(perpendicular, new_along),
                                           (border, new_along)])
        return simplify(points[:-1] + [(perpendicular, new_along), (border, new_along)])
    border = block["y"] + block["h"] if face == "S" else block["y"]
    perpendicular = lead[1]
    if len(points) >= 3 and abs(points[-3][1] - perpendicular) < 1e-6:
        return simplify(points[:-2] + [(new_along, perpendicular),
                                       (new_along, border)])
    return simplify(points[:-1] + [(new_along, perpendicular), (new_along, border)])


def reanchor_two_point(points, face_start, face_end, new_start, new_end):
    (x0, y0), (x1, y1) = points
    if abs(y0 - y1) < 1e-6:
        if abs(new_start - new_end) < 1e-6:
            return [(x0, new_start), (x1, new_start)]
        middle = (x0 + x1) / 2.0
        return [(x0, new_start), (middle, new_start),
                (middle, new_end), (x1, new_end)]
    if abs(x0 - x1) < 1e-6:
        if abs(new_start - new_end) < 1e-6:
            return [(new_start, y0), (new_start, y1)]
        middle = (y0 + y1) / 2.0
        return [(new_start, y0), (new_start, middle),
                (new_end, middle), (new_end, y1)]
    print(f"警告：非正交原始路径 {points}，保留原样")
    return points


def main():
    parser = argparse.ArgumentParser(description="ELK 快速端点方块间距实验")
    parser.add_argument("layout")
    parser.add_argument("ours")
    parser.add_argument("output")
    parser.add_argument("suffix", nargs="?", default="")
    parser.add_argument("--gap", type=float, default=14.0,
                        help="方块中心目标间距（默认 14px）")
    parser.add_argument("--title-inside", action="store_true",
                        help="标题画在模块内部（配合自适应高使用）")
    parser.add_argument("--lead-enforce", action="store_true",
                        help="首弯≥6px、末弯≥13px 的引出段约束")
    parser.add_argument("--keep-layout", default="",
                        help="把调整后的 layout JSON 写到该路径，便于检查路径")
    args = parser.parse_args()

    layout = json.loads(Path(args.layout).read_text(encoding="utf-8"))
    ours = json.loads(Path(args.ours).read_text(encoding="utf-8"))
    blocks = {
        int(child["id"]): {
            "x": float(child["x"]), "y": float(child["y"]),
            "w": float(child["width"]), "h": float(child["height"]),
        } for child in layout.get("children", [])
    }
    bundles = ours.get("bundles", [])

    groups = {}
    edges = {}
    for edge in layout.get("edges", []):
        edge_id = edge["id"]
        index = int(edge_id.lstrip("m")) if edge_id.lstrip("m").isdigit() else -1
        if index < 0 or index >= len(bundles):
            continue
        bundle = bundles[index]
        if bundle.get("kind") != 0 or bundle.get("from", -1) < 0 or bundle.get("to", -1) < 0:
            continue
        points = flatten(edge)
        if len(points) < 2:
            continue
        edges[edge_id] = (points, bundle)
        for end, block_index, point in (
                ("s", bundle["from"], points[0]),
                ("t", bundle["to"], points[-1])):
            face = face_of(blocks[block_index], point)
            groups.setdefault((block_index, face), []).append({
                "along": along_of(face, point),
                "edge": edge_id,
                "end": end,
            })

    new_along = {}
    capped = []
    print(f"端点方块间距：目标 {args.gap:.0f}px 中心距")
    for (block_index, face), records in sorted(groups.items()):
        low, high = face_range(blocks[block_index], face)
        ordered, positions, actual, reached = distribute(records, low, high, args.gap)
        for record, position in zip(ordered, positions):
            new_along[(record["edge"], record["end"])] = position
        if len(records) > 1:
            original = [record["along"] for record in ordered]
            original_gap = min(original[index + 1] - original[index]
                               for index in range(len(original) - 1))
            note = ""
            if not reached:
                if face in ("W", "E"):
                    required = (len(records) - 1) * args.gap + 8.0
                    note = f"，需模块高 ≥ {required:.0f}px（当前 {blocks[block_index]['h']:.0f}px）"
                else:
                    required = (len(records) - 1) * args.gap + 8.0
                    note = f"，需模块宽 ≥ {required:.0f}px（当前 {blocks[block_index]['w']:.0f}px）"
                capped.append((block_index, face, len(records), actual, required))
            print(f"  块 {block_index} {face} 面：{len(records)} 个，"
                  f"最小 {original_gap:.1f} → {actual:.1f}px{note}")

    centers = []
    for (block_index, face), records in groups.items():
        for record in records:
            centers.append((square_center(blocks[block_index], face,
                                          new_along[(record["edge"], record["end"])]),
                            block_index, face, record))
    cross_tight = []
    minimum = None
    for first in range(len(centers)):
        for second in range(first + 1, len(centers)):
            distance = math.hypot(centers[first][0][0] - centers[second][0][0],
                                  centers[first][0][1] - centers[second][0][1])
            minimum = distance if minimum is None else min(minimum, distance)
            if (centers[first][1] != centers[second][1]
                    or centers[first][2] != centers[second][2]) and distance < args.gap - 1e-6:
                cross_tight.append((centers[first], centers[second], distance))
    if minimum is not None:
        print(f"全局最小中心距 {minimum:.1f}px；跨面 <{args.gap:.0f}px 的对数 "
              f"{len(cross_tight)}")
        for first, second, distance in cross_tight[:3]:
            print(f"  跨面偏近：块{first[1]}{first[2]} / 块{second[1]}{second[2]} "
                  f"{distance:.1f}px")

    modified = copy.deepcopy(layout)
    for edge in modified.get("edges", []):
        edge_id = edge["id"]
        if edge_id not in edges:
            continue
        original_points, bundle = edges[edge_id]
        points = list(original_points)
        start_key = (edge_id, "s")
        end_key = (edge_id, "t")
        start_new = new_along.get(start_key, along_of(
            face_of(blocks[bundle["from"]], points[0]), points[0]))
        end_new = new_along.get(end_key, along_of(
            face_of(blocks[bundle["to"]], points[-1]), points[-1]))
        if len(points) == 2:
            points = reanchor_two_point(points,
                face_of(blocks[bundle["from"]], points[0]),
                face_of(blocks[bundle["to"]], points[-1]),
                start_new, end_new)
        else:
            points = reanchor_start(points, blocks[bundle["from"]],
                face_of(blocks[bundle["from"]], points[0]),
                along_of(face_of(blocks[bundle["from"]], points[0]), points[0]),
                start_new)
            points = reanchor_end(points, blocks[bundle["to"]],
                face_of(blocks[bundle["to"]], points[-1]),
                along_of(face_of(blocks[bundle["to"]], points[-1]), points[-1]),
                end_new)
        points = cleanup_jogs(points)
        for index in range(len(points) - 1):
            if (abs(points[index][0] - points[index + 1][0]) > 1e-6
                    and abs(points[index][1] - points[index + 1][1]) > 1e-6):
                print(f"警告：{edge_id} 段 {index} 非正交，回退原路径")
                points = list(original_points)
                break
        write_sections(edge, points)

    if args.lead_enforce:
        elk_leads.enforce(modified, ours, titles_above=not args.title_inside)

    if capped:
        print(f"间距不足的面：{len(capped)} 个（按该面最大可行间距绘制）")
    else:
        print(f"所有面均达到 {args.gap:.0f}px")

    if args.keep_layout:
        keep_path = Path(args.keep_layout)
        keep_path.parent.mkdir(parents=True, exist_ok=True)
        keep_path.write_text(json.dumps(modified), encoding="utf-8")
        print(f"已写出调整后 layout：{keep_path}")

    with tempfile.TemporaryDirectory(prefix="svedit-elk-ports-") as temp_dir:
        layout_path = Path(temp_dir) / "layout.json"
        layout_path.write_text(json.dumps(modified), encoding="utf-8")
        command = [sys.executable, str(TARGET_RENDERER), str(layout_path),
                   args.ours, args.output]
        if args.suffix:
            command.append(args.suffix)
        if args.title_inside:
            command.append("--title-inside")
        result = subprocess.run(command, check=False)
    return result.returncode or (1 if capped else 0)


if __name__ == "__main__":
    sys.exit(main())
