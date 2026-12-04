#!/usr/bin/env python3
"""ELK 自适应高：按端口数变高/变矮 + 14px 端点方块中心距。

独立方案：按每个模块 E/W 面上实际挂到的端点数，把模块加高到能容纳 14px
中心距，重新跑 ELK，迭代到面容量稳定；再把布局交给
render_elk_fast_ports.py 做方块间距。原 ELK 快速与产品都不改。

用法：
    render_elk_adaptive_height.py <elk-layout.json> <ours-layout.json> <out.svg> [标题后缀]
"""

import argparse
import copy
import json
import math
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import elk_top_entries

GAP = 14.0
CUSHION = 1.0
BASE_WIDTH = 150.0
BASE_HEIGHT = 96.0
MIN_HEIGHT = 40.0
TOOLS_DIR = Path(__file__).resolve().parent
ROOT = TOOLS_DIR.parent
ELK_BUNDLE = ROOT / "resources" / "elk" / "elk.bundled.js"
PORTS_RENDERER = TOOLS_DIR / "render_elk_fast_ports.py"

LAYOUT_OPTIONS = {
    "elk.algorithm": "layered",
    "elk.direction": "RIGHT",
    "elk.edgeRouting": "ORTHOGONAL",
    "elk.layered.layering.strategy": "NETWORK_SIMPLEX",
    "elk.layered.cycleBreaking.strategy": "GREEDY",
    "elk.layered.crossingMinimization.strategy": "LAYER_SWEEP",
    "elk.layered.crossingMinimization.layerSweep.activeDeterministic": True,
    "elk.layered.nodePlacement.strategy": "BRANDES_KOEPF",
    "elk.layered.spacing.nodeNodeBetweenLayers": 100,
    "elk.spacing.nodeNode": 46,
    "elk.spacing.edgeNode": 40,
    "elk.spacing.edgeEdge": 8,
    "elk.layered.spacing.edgeEdgeBetweenLayers": 8,
    "elk.padding": "[top=28,left=30,bottom=28,right=30]",
    "elk.aspectRatio": 1.6,
    "elk.layered.wrapping.strategy": "MULTI_EDGE",
    "elk.layered.wrapping.additionalEdgeSpacing": 22,
    "elk.layered.wrapping.correctionFactor": 1.0,
}

NODE_RUNNER = r"""
const fs = require('fs');
const modulePath = process.argv[2];
const graphPath = process.argv[3];
const outputPath = process.argv[4];
const loaded = require(modulePath);
const ELK = loaded.default || loaded;
const graph = JSON.parse(fs.readFileSync(graphPath, 'utf8'));
new ELK().layout(graph).then((layout) => {
  fs.writeFileSync(outputPath, JSON.stringify(layout));
}).catch((error) => {
  console.error(error && error.stack ? error.stack : String(error));
  process.exit(1);
});
"""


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


def face_of(block, point):
    distances = {
        "W": abs(point[0] - block["x"]),
        "E": abs(point[0] - (block["x"] + block["w"])),
        "N": abs(point[1] - block["y"]),
        "S": abs(point[1] - (block["y"] + block["h"])),
    }
    return min(distances, key=distances.get)


def run_elk(graph, work_dir):
    graph_path = Path(work_dir) / "graph.json"
    layout_path = Path(work_dir) / "layout.json"
    runner_path = Path(work_dir) / "run-elk.js"
    graph_path.write_text(json.dumps(graph), encoding="utf-8")
    runner_path.write_text(NODE_RUNNER, encoding="utf-8")
    node = shutil.which("node")
    if node is None:
        raise SystemExit("找不到 node，无法运行变高 ELK 布局")
    result = subprocess.run(
        [node, str(runner_path), str(ELK_BUNDLE), str(graph_path), str(layout_path)],
        check=False, capture_output=True, text=True)
    if result.returncode != 0:
        raise SystemExit(f"ELK 运行失败：{result.stderr.strip()}")
    return json.loads(layout_path.read_text(encoding="utf-8"))


def count_faces(layout, bundles):
    blocks = {
        int(child["id"]): {
            "x": float(child["x"]), "y": float(child["y"]),
            "w": float(child["width"]), "h": float(child["height"]),
        } for child in layout.get("children", [])
    }
    counts = {}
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
        if len(points) < 2:
            continue
        for block_index, point in ((bundle["from"], points[0]),
                                   (bundle["to"], points[-1])):
            if block_index < 0 or block_index not in blocks:
                continue
            face = face_of(blocks[block_index], point)
            counts[(block_index, face)] = counts.get((block_index, face), 0) + 1
    return counts


def required_height(count):
    if count <= 1:
        return MIN_HEIGHT
    return max(MIN_HEIGHT, (count - 1) * GAP + 8.0 + CUSHION)


def required_width(count):
    if count <= 1:
        return BASE_WIDTH
    return max(BASE_WIDTH, (count - 1) * GAP + 8.0 + CUSHION)


def main():
    global GAP
    parser = argparse.ArgumentParser(description="ELK 自适应高")
    parser.add_argument("layout")
    parser.add_argument("ours")
    parser.add_argument("output")
    parser.add_argument("suffix", nargs="?", default="")
    parser.add_argument("--gap", type=float, default=GAP)
    parser.add_argument("--title-inside", action="store_true",
                        help="标题画在模块内部，并允许顶边改接")
    parser.add_argument("--max-iterations", type=int, default=4)
    parser.add_argument("--aspect", type=float, default=2.2,
                        help="ELK 期望宽高比（变高后默认 2.2）")
    parser.add_argument("--keep-layout", default="",
                        help="把最终 layout/ours 写到该目录，便于检查")
    args = parser.parse_args()

    GAP = args.gap
    layout_options = dict(LAYOUT_OPTIONS)
    layout_options["elk.aspectRatio"] = args.aspect
    ours = json.loads(Path(args.ours).read_text(encoding="utf-8"))
    bundles = ours.get("bundles", [])
    nodes = ours.get("nodes", [])
    sizes = {
        int(node["index"]): [float(node.get("w", BASE_WIDTH)),
                             float(node.get("h", BASE_HEIGHT))]
        for node in nodes
    }

    work_root = Path(tempfile.mkdtemp(prefix="svedit-elk-tall-"))
    try:
        layout = None
        for iteration in range(1, args.max_iterations + 1):
            graph = {
                "id": "root",
                "layoutOptions": layout_options,
                "children": [{
                    "id": str(index),
                    "width": sizes[index][0],
                    "height": sizes[index][1],
                } for index in sorted(sizes)],
                "edges": [{
                    "id": f"m{index}",
                    "sources": [str(bundle["from"])],
                    "targets": [str(bundle["to"])],
                } for index, bundle in enumerate(bundles)
                    if bundle.get("kind") == 0
                    and bundle.get("from", -1) >= 0
                    and bundle.get("to", -1) >= 0],
            }
            layout = run_elk(graph, work_root)
            counts = count_faces(layout, bundles)
            max_ew = {}
            max_ns = {}
            for (block_index, face), count in counts.items():
                if face in ("W", "E"):
                    max_ew[block_index] = max(max_ew.get(block_index, 0), count)
                else:
                    max_ns[block_index] = max(max_ns.get(block_index, 0), count)
            changed = False
            for block_index, size in sizes.items():
                count = max_ew.get(block_index, 0)
                height = required_height(count) if count else BASE_HEIGHT
                if abs(height - size[1]) > 0.01:
                    size[1] = height
                    changed = True
                width = required_width(max_ns.get(block_index, 0))
                if width > size[0] + 0.01:
                    print(f"警告：块 {block_index} N/S 面需要宽 {width:.0f}px，"
                          f"当前按 {size[0]:.0f}px 保留")
            print(f"迭代 {iteration}：高度 {dict((k, round(v[1], 0)) for k, v in sorted(sizes.items()))}")
            if not changed:
                break
        else:
            print("警告：变高未在迭代上限内稳定")

        blocks = {
            int(child["id"]): child for child in layout.get("children", [])
        }
        tall_ours = copy.deepcopy(ours)
        for node in tall_ours.get("nodes", []):
            child = blocks.get(int(node["index"]))
            if child is None:
                continue
            node["x"] = child["x"]
            node["y"] = child["y"]
            node["w"] = child["width"]
            node["h"] = child["height"]

        if args.title_inside:
            changed = elk_top_entries.reattach(layout, tall_ours, titles_above=False)
            print(f"顶边改接：{changed} 个端点")
        keep = Path(args.keep_layout) if args.keep_layout else work_root
        keep.mkdir(parents=True, exist_ok=True)
        layout_path = keep / "tall-layout.json"
        ours_path = keep / "tall-ours.json"
        layout_path.write_text(json.dumps(layout), encoding="utf-8")
        ours_path.write_text(json.dumps(tall_ours), encoding="utf-8")

        command = [sys.executable, str(PORTS_RENDERER), str(layout_path),
                   str(ours_path), args.output, "--gap", str(args.gap),
                   "--lead-enforce"]
        if args.title_inside:
            command.append("--title-inside")
        if args.suffix:
            command.append(args.suffix)
        return subprocess.run(command, check=False).returncode
    finally:
        if not args.keep_layout:
            shutil.rmtree(work_root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
