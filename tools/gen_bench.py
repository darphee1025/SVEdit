#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""按验收指南 4.1 的规则生成绩效基准数据，保证结果可复现。

用法：
  tools/gen_bench.py --out bench --mode small     # 1MiB 与 20MiB 文本样例
  tools/gen_bench.py --out bench --mode search    # 1 万文件搜索集（约 200MiB，AT-18 时再生成）
  tools/gen_bench.py --out bench --mode verify    # 重新计算并打印已有产物大小与命中数

生成的文件行数与字节数由固定算法决定，不掺随机数；脚本自身版本记录在 MANIFEST.txt。
"""

import argparse
import hashlib
import os
import sys

MARKER = "SVEDIT_ACCEPT_MARKER"
LINE_TEMPLATE = "  logic [{width}:0] sig_{n:06d};  // 基准行 {n} width={width}\n"
COMMENT_TEMPLATE = "// 基准注释行 {n}：中文注释用于验证多字节字符不拖慢渲染\n"


def gen_hdl_line(n: int) -> str:
    """生成合法 HDL 声明行，位宽随序号循环，包含中文注释。"""
    width = (n % 32) + 1
    if n % 17 == 0:
        return COMMENT_TEMPLATE.format(n=n)
    return LINE_TEMPLATE.format(width=width, n=n)


def build_hdl_file(path: str, target_bytes: int) -> dict:
    """写入接近 target_bytes 的文件，末尾带 endmodule 结构。"""
    header = "module bench_unit (\n    input logic clk\n);\n"
    footer = "endmodule\n"
    parts = [header]
    total = len(header.encode("utf-8"))
    n = 0
    while total < target_bytes:
        line = gen_hdl_line(n)
        size = len(line.encode("utf-8"))
        parts.append(line)
        total += size
        n += 1
    parts.append(footer)
    total += len(footer.encode("utf-8"))

    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("".join(parts))

    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return {
        "path": path,
        "bytes": os.path.getsize(path),
        "lines": n + 2,
        "sha256": digest.hexdigest(),
    }


def build_search_tree(root: str, dirs: int, files_per_dir: int, approx_kb: int,
                      excluded_dirs: int = 0) -> dict:
    """每个文件恰好一行包含 MARKER；excluded 目录同样包含标记，用于验证排除规则。"""
    os.makedirs(root, exist_ok=True)
    payload = "  // 填充行，不含标记，用于把文件撑到目标大小\n"
    per_file_bytes = approx_kb * 1024
    repeats = max(1, (per_file_bytes - len(payload.encode("utf-8"))) // len(payload.encode("utf-8")))
    body = payload * repeats
    count = 0
    total_bytes = 0
    for group in range(dirs + excluded_dirs):
        excluded = group >= dirs
        directory = os.path.join(root, "excluded" if excluded else f"d{group:03d}")
        os.makedirs(directory, exist_ok=True)
        for index in range(files_per_dir):
            name = f"unit_{index:03d}.v"
            path = os.path.join(directory, name)
            with open(path, "w", encoding="utf-8", newline="\n") as handle:
                handle.write(f"module u_{group}_{index};\n")
                handle.write(f"  wire sig_{group}_{index};  // {MARKER}\n")  # 标记只出现一次，保证预期命中数可精确核对
                handle.write(body)
                handle.write("endmodule\n")
            if not excluded:
                count += 1
                total_bytes += os.path.getsize(path)
    return {"root": root, "files_with_marker": count, "total_bytes": total_bytes,
            "expected_hits": count, "excluded_dirs": excluded_dirs}


def write_manifest(out_dir: str, records: list) -> None:
    with open(os.path.join(out_dir, "MANIFEST.txt"), "w", encoding="utf-8") as handle:
        handle.write("generator=%s\n" % os.path.abspath(__file__))
        handle.write("python=%s\n" % sys.version.split()[0])
        for record in records:
            for key, value in record.items():
                handle.write(f"{key}={value}\n")
            handle.write("\n")


def main() -> int:
    parser = argparse.ArgumentParser(description="生成 SVEdit 验收基准数据")
    parser.add_argument("--out", default="bench")
    parser.add_argument("--mode", choices=["small", "search", "verify"], default="small")
    parser.add_argument("--with-excluded-dir", action="store_true",
                       help="仅当编辑器实现可选目录排除时使用")
    args = parser.parse_args()

    os.makedirs(args.out, exist_ok=True)
    records = []

    if args.mode in ("small", "verify"):
        records.append(build_hdl_file(os.path.join(args.out, "open_1mib.sv"), 1 << 20))
        records.append(build_hdl_file(os.path.join(args.out, "open_20mib.sv"), 20 << 20))

    if args.mode == "search":
        records.append(build_search_tree(
            os.path.join(args.out, "search_tree"),
            dirs=100, files_per_dir=100, approx_kb=20,
            excluded_dirs=1 if args.with_excluded_dir else 0))

    write_manifest(args.out, records)
    for record in records:
        print(record)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
