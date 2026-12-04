#!/usr/bin/env python3
"""ELK 快速 · 标题内置实验：模块标题画在方块内部，上方不再留标题带。

布局仍使用 ELK 快速输入；只改目标风格绘制。上边界不再被标题带占用，
靠近顶角的侧边端口会改接顶边，避免“从上方下来再拐进侧面”的小钩子。

用法：
    render_elk_title_inside.py <elk-layout.json> <ours-layout.json> <out.svg> [标题后缀]
"""

import json
import subprocess
import sys
import tempfile
from pathlib import Path

import elk_leads
import elk_top_entries

TARGET_RENDERER = Path(__file__).with_name("render_target_style.py")


def main():
    if len(sys.argv) < 4:
        print("用法: render_elk_title_inside.py <elk-layout.json> "
              "<ours-layout.json> <out.svg> [标题后缀]", file=sys.stderr)
        return 2
    layout_path, ours_path, output = sys.argv[1], sys.argv[2], sys.argv[3]
    suffix = sys.argv[4] if len(sys.argv) > 4 else ""
    with tempfile.TemporaryDirectory(prefix="svedit-title-inside-") as temp_dir:
        adjusted = Path(temp_dir) / "layout.json"
        changed = elk_top_entries.reattach_file(
            layout_path, ours_path, adjusted, titles_above=False)
        print(f"顶边改接：{changed} 个端点")
        layout = json.loads(adjusted.read_text(encoding="utf-8"))
        ours = json.loads(Path(ours_path).read_text(encoding="utf-8"))
        elk_leads.enforce(layout, ours, titles_above=False)
        adjusted.write_text(json.dumps(layout), encoding="utf-8")
        command = [sys.executable, str(TARGET_RENDERER), str(adjusted),
                   ours_path, output]
        if suffix:
            command.append(suffix)
        command.append("--title-inside")
        return subprocess.run(command, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
