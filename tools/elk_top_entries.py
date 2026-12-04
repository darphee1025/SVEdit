"""把靠近模块顶角的侧边端口改成顶边端口，避免“从上方下来再拐进侧面”的小钩子。

只改布局 JSON 的折线端点，方块/箭头仍由目标风格绘制。标题在上方时，
水平折线若会穿过标题文字带则跳过该端点。
"""

import json
import math

TOP_ZONE = 28.0
TOP_LEAD = 19.0
TOP_MARGIN = 6.0
TOP_GAP = 8.0


def flatten(edge):
    points = []
    for section in edge.get("sections", []):
        start = (section["startPoint"]["x"], section["startPoint"]["y"])
        if not points or points[-1] != start:
            points.append(start)
        for bend in section.get("bendPoints", []):
            points.append((bend["x"], bend["y"]))
        points.append((section["endPoint"]["x"], section["endPoint"]["y"]))
    return points


def write_sections(edge, points):
    edge["sections"] = [{
        "startPoint": {"x": points[0][0], "y": points[0][1]},
        "bendPoints": [{"x": x, "y": y} for x, y in points[1:-1]],
        "endPoint": {"x": points[-1][0], "y": points[-1][1]},
    }]


def dedupe(points):
    result = []
    for point in points:
        if not result or math.hypot(point[0] - result[-1][0],
                                    point[1] - result[-1][1]) > 1e-6:
            result.append(point)
    return result


def face_of(block, point):
    distances = {
        "W": abs(point[0] - block["x"]),
        "E": abs(point[0] - (block["x"] + block["w"])),
        "N": abs(point[1] - block["y"]),
        "S": abs(point[1] - (block["y"] + block["h"])),
    }
    return min(distances, key=distances.get)


def title_span(block, name):
    width = min(block["w"] - 8.0, max(24.0, len(name) * 8.0 + 6.0))
    center = block["x"] + block["w"] / 2.0
    return center - width / 2.0, center + width / 2.0


def place_top(used, block_index, desired, block):
    low = block["x"] + TOP_MARGIN
    high = block["x"] + block["w"] - TOP_MARGIN
    candidates = [min(high, max(low, desired))]
    for step in range(1, 8):
        candidates.append(min(high, max(low, desired + step * TOP_GAP)))
        candidates.append(min(high, max(low, desired - step * TOP_GAP)))
    for candidate in candidates:
        if all(abs(candidate - existing) >= TOP_GAP - 1e-6
               for existing in used.get(block_index, [])):
            used.setdefault(block_index, []).append(candidate)
            return candidate
    return None


def crosses_title(start_x, end_x, block, name):
    left, right = title_span(block, name)
    low, high = sorted((start_x, end_x))
    return high > left and low < right


def reattach(layout, ours, titles_above):
    blocks = {
        int(child["id"]): {
            "x": float(child["x"]), "y": float(child["y"]),
            "w": float(child["width"]), "h": float(child["height"]),
        } for child in layout.get("children", [])
    }
    names = {int(node["index"]): node.get("module", str(node["index"]))
             for node in ours.get("nodes", [])}
    bundles = ours.get("bundles", [])
    used_top = {}
    changed = 0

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
        points = flatten(edge)
        if len(points) < 3:
            continue
        modified = False

        target = blocks.get(bundle["to"])
        if target is not None:
            last, previous, before = points[-1], points[-2], points[-3]
            name = names.get(bundle["to"], "")
            if (face_of(target, last) in ("W", "E")
                    and abs(last[1] - target["y"]) <= TOP_ZONE
                    and abs(last[1] - previous[1]) < 1e-6
                    and abs(previous[0] - before[0]) < 1e-6
                    and before[1] < target["y"] - TOP_LEAD):
                top_x = place_top(used_top, bundle["to"], previous[0], target)
                if top_x is not None and not (
                        titles_above
                        and crosses_title(previous[0], top_x, target, name)):
                    points = points[:-2] + [
                        (previous[0], target["y"] - TOP_LEAD),
                        (top_x, target["y"] - TOP_LEAD),
                        (top_x, target["y"]),
                    ]
                    points = dedupe(points)
                    modified = True

        source = blocks.get(bundle["from"])
        if source is not None:
            first, second, after = points[0], points[1], points[2]
            name = names.get(bundle["from"], "")
            if (face_of(source, first) in ("W", "E")
                    and abs(first[1] - source["y"]) <= TOP_ZONE
                    and abs(first[1] - second[1]) < 1e-6
                    and abs(second[0] - after[0]) < 1e-6
                    and after[1] < source["y"] - TOP_LEAD):
                top_x = place_top(used_top, bundle["from"], second[0], source)
                if top_x is not None and not (
                        titles_above
                        and crosses_title(second[0], top_x, source, name)):
                    points = [
                        (top_x, source["y"]),
                        (top_x, source["y"] - TOP_LEAD),
                        (second[0], source["y"] - TOP_LEAD),
                    ] + points[2:]
                    points = dedupe(points)
                    modified = True

        if modified:
            write_sections(edge, points)
            changed += 1
    return changed


def reattach_file(layout_path, ours_path, output_path, titles_above):
    layout = json.loads(open(layout_path, encoding="utf-8").read())
    ours = json.loads(open(ours_path, encoding="utf-8").read())
    changed = reattach(layout, ours, titles_above)
    with open(output_path, "w", encoding="utf-8") as handle:
        json.dump(layout, handle)
    return changed
