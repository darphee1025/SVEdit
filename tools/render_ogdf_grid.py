#!/usr/bin/env python3
"""OGDF 精修风格：4×3 网格 + 独立通道路由 + 端口/车道后处理。

用法：
    render_ogdf_grid.py <ogdf-layout.json> <ours-layout.json> <out.svg> [标题后缀]
    --no-postprocess 只画通道路由结果，跳过端口/车道后处理。
"""

import argparse
import copy
import json
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import ogdf_channel_router as channel_router
import ogdf_post
import render_ogdf_style as base


def optimize_order(order, bundles):
    """交换网格位置，降低模块间曼哈顿距离。"""
    positions = {}
    for index, block in enumerate(order):
        positions[block["id"]] = index

    def score():
        total = 0.0
        for bundle in bundles:
            first = order[positions[bundle["from"]]]
            second = order[positions[bundle["to"]]]
            total += bundle.get("count", 1) * (
                abs(first["grid_x"] - second["grid_x"])
                + abs(first["grid_y"] - second["grid_y"])
            )
        return total

    best = score()
    for _pass in range(4):
        changed = False
        for first_index in range(len(order)):
            for second_index in range(first_index + 1, len(order)):
                first = order[first_index]
                second = order[second_index]
                positions[first["id"]], positions[second["id"]] = second_index, first_index
                current = score()
                if current + 0.01 < best:
                    best = current
                    order[first_index], order[second_index] = second, first
                    changed = True
                else:
                    positions[first["id"]], positions[second["id"]] = first_index, second_index
        if not changed:
            break
    return order


def main():
    parser = argparse.ArgumentParser(description="OGDF 二维网格实验")
    parser.add_argument("layout")
    parser.add_argument("ours")
    parser.add_argument("output")
    parser.add_argument("suffix", nargs="?", default="")
    parser.add_argument("--columns", type=int, default=4)
    parser.add_argument("--col-gap", type=float, default=140.0)
    parser.add_argument("--row-gap", type=float, default=140.0)
    parser.add_argument("--optimize", action="store_true",
                        help="交换网格位置以降低模块间曼哈顿距离")
    parser.add_argument("--no-postprocess", action="store_true",
                        help="只画通道路由结果，跳过端口/车道后处理")
    args = parser.parse_args()

    layout = base.load_json(args.layout)
    ours = base.load_json(args.ours)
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
    module_bundles = [bundle for bundle in ours.get("bundles", [])
                      if bundle.get("kind") == 0]

    order = sorted(blocks, key=lambda block: (block["y"], block["x"]))
    for index, block in enumerate(order):
        block["grid_x"] = index % args.columns
        block["grid_y"] = index // args.columns
    if args.optimize:
        order = optimize_order(order, module_bundles)

    for block in order:
        block["x"] = block["grid_x"] * (block["w"] + args.col_gap)
        block["y"] = block["grid_y"] * (block["h"] + args.row_gap)

    paths, endpoint_blocks = channel_router.route_graph(blocks, module_bundles)
    paths = {edge_id: channel_router.simplify_path(points)
             for edge_id, points in paths.items()}
    if args.no_postprocess:
        print("端口/车道后处理：已跳过（--no-postprocess）")
    else:
        paths = ogdf_post.run(paths, endpoint_blocks, blocks)
    bands = [base.title_band(dict(block, name=ogdf_post.SHORT(block["name"])))
             for block in blocks]
    conflicts = base.line_conflicts(paths)
    overlaps = sum(1 for conflict in conflicts if conflict[0] == "overlap")
    parallel = len(conflicts) - overlaps
    leads = base.lead_violations(paths, endpoint_blocks)
    hairpins = base.hairpin_conflicts_paths(paths)
    squares = ogdf_post.square_hits(paths, endpoint_blocks)
    violations, title_hits = base.count_metrics(paths, blocks, bands)
    print(f"A11：重叠 {overlaps}，平行净距不足 {parallel}")
    for conflict in conflicts[:3]:
        print("  示例：", conflict)
    print(f"A12：违规 {len(leads)}；发卡：{len(hairpins)}；"
          f"端口方块穿越：{len(squares)}；净距违规线 {violations}；"
          f"标题穿越 {title_hits}；全图交叉 {base.crossing_count(paths)}")
    for edge_id, conflict in hairpins[:5]:
        print(f"  发卡：{edge_id} 段{conflict[0]} vs 段{conflict[1]} "
              f"间距 {conflict[4]:.1f} path={paths[edge_id]}")
    for edge_id, index, other_id, other_at, x0, y0 in squares[:5]:
        print(f"  方块穿越：{edge_id} 段{index} vs {other_id} 的"
              f"{'起' if other_at else '终'}点方块 ({x0}, {y0})")

    normalized = copy.deepcopy(layout)
    normalized["children"] = [{
        "id": str(block["id"]),
        "x": block["x"],
        "y": block["y"],
        "width": block["w"],
        "height": block["h"],
    } for block in blocks]
    for edge in normalized.get("edges", []):
        points = paths[edge["id"]]
        edge["sections"] = [{
            "startPoint": {"x": points[0][0], "y": points[0][1]},
            "bendPoints": [{"x": x, "y": y} for x, y in points[1:-1]],
            "endPoint": {"x": points[-1][0], "y": points[-1][1]},
        }]
    with tempfile.TemporaryDirectory(prefix="svedit-ogdf-grid-") as temp_dir:
        normalized_path = Path(temp_dir) / "layout.json"
        normalized_path.write_text(json.dumps(normalized), encoding="utf-8")
        command = [sys.executable, str(base.TARGET_RENDERER), str(normalized_path),
                   args.ours, args.output]
        if args.suffix:
            command.append(args.suffix)
        result = subprocess.run(command, check=False)
    return result.returncode or (1 if (overlaps or parallel or leads or hairpins
                                       or squares) else 0)


if __name__ == "__main__":
    sys.exit(main())