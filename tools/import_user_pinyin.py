#!/usr/bin/env python3
"""把本机输入法词库合并成 SVEdit 的“本地用户词库”（个人使用，不随包分发）。

支持：
  - 清风输入法（windinput）的 Rime YAML 词库目录；
  - 水杉输入法（MSIME）的 msime-pinyin.db（SQLite）；
  - 用户自己导出的 TSV/CSV（词、拼音、权重）。

默认应用与随包词库相同的筛选规则（tools/pinyin_filters.py），并按 (词, 拼音) 去重；
已存在于随包词库中的条目默认跳过。输出格式与随包词库相同，应用启动时追加加载。

重要：清风/水杉词库是 GPL-3.0（且水杉含未授权来源），搜狗/讯飞词库是专有数据。
本脚本只用于**本机个人使用**；生成的 pinyin_user.tsv 不要随发布包分发。
"""
from __future__ import annotations

import argparse
import csv
import os
import sqlite3
import sys
from pathlib import Path

from pinyin_filters import decide, is_domain_word, load_domain_terms

TONE_MAP = str.maketrans({
    "ā": "a", "á": "a", "ǎ": "a", "à": "a",
    "ē": "e", "é": "e", "ě": "e", "è": "e",
    "ī": "i", "í": "i", "ǐ": "i", "ì": "i",
    "ō": "o", "ó": "o", "ǒ": "o", "ò": "o",
    "ū": "u", "ú": "u", "ǔ": "u", "ù": "u",
    "ǖ": "v", "ǘ": "v", "ǚ": "v", "ǜ": "v", "ü": "v",
    "ń": "n", "ň": "n", "ǹ": "n", "ḿ": "m",
})


def normalize_pinyin(raw: str) -> str:
    value = raw.strip().lower().replace("u:", "v").translate(TONE_MAP)
    syllables = [part for part in value.replace("'", " ").split() if part]
    if not syllables or not all(s.isascii() and s.isalpha() for s in syllables):
        return ""
    if len(syllables) > 12:
        return ""
    return " ".join(syllables)


def default_out() -> Path:
    state = os.environ.get("SVEDIT_STATE_DIR")
    if state:
        return Path(state) / "pinyin_user.tsv"
    return Path.home() / ".config" / "svedit" / "pinyin_user.tsv"


def load_core_keys(path: Path) -> set[tuple[str, str]]:
    keys: set[tuple[str, str]] = set()
    if not path.is_file():
        return keys
    with path.open(encoding="utf-8") as handle:
        for line in handle:
            if not line or line.startswith("#"):
                continue
            parts = line.rstrip("\n").split("\t")
            if len(parts) >= 2:
                keys.add((parts[0].strip(), parts[1].replace(" ", "").strip()))
    return keys


def parse_windinput(directory: Path):
    files = sorted(directory.glob("cn_dicts/*.dict.yaml")) + sorted(directory.glob("ext/*.dict.yaml"))
    for path in files:
        # 用户要求删除名字/地名/体育等；这些扩展文件整文件跳过，正文仍会经过规则。
        if any(tag in path.name for tag in ("name", "place", "sport")):
            continue
        with path.open(encoding="utf-8") as handle:
            for line in handle:
                line = line.strip()
                if not line or line.startswith("#") or line in ("---", "...") or "\t" not in line:
                    continue
                parts = line.split("\t")
                if len(parts) < 2:
                    continue
                weight = 1
                if len(parts) >= 3:
                    try:
                        weight = int(parts[2])
                    except ValueError:
                        weight = 1
                yield parts[0].strip(), parts[1].strip(), weight, path.name


def parse_msime(path: Path):
    connection = sqlite3.connect(f"file:{path}?mode=ro", uri=True)
    try:
        tables = [row[0] for row in connection.execute(
            "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name")]
        for table in tables:
            if not (table.startswith("tbl_") or table == "quick_parases"):
                continue
            columns = {row[1] for row in connection.execute(f'PRAGMA table_info("{table}")')}
            if not {"key", "value"}.issubset(columns):
                continue
            weight_expr = "weight" if "weight" in columns else "1"
            for key, value, weight in connection.execute(
                    f'SELECT key, value, {weight_expr} FROM "{table}"'):
                try:
                    parsed_weight = int(weight)
                except (TypeError, ValueError):
                    parsed_weight = 1
                yield str(value), str(key), parsed_weight, "msime-pinyin"
    finally:
        connection.close()


def parse_table(path: Path):
    delimiter = "," if path.suffix.lower() == ".csv" else "\t"
    with path.open(encoding="utf-8-sig", newline="") as handle:
        reader = csv.reader(handle, delimiter=delimiter)
        for row in reader:
            if not row or row[0].startswith("#"):
                continue
            if len(row) < 2:
                continue
            try:
                weight = int(row[2]) if len(row) >= 3 else 1
            except ValueError:
                weight = 1
            yield row[0].strip(), row[1].strip(), weight, path.name


def main() -> int:
    parser = argparse.ArgumentParser(description="合并本机输入法词库为 SVEdit 本地用户词库")
    parser.add_argument("--windinput", default="/usr/lib/windinput/data/schemas/pinyin",
                        help="清风输入法 pinyin 词库目录")
    parser.add_argument("--msime", default=str(Path.home() / ".local/share/msime-client/resources/msime-pinyin.db"),
                        help="水杉输入法 msime-pinyin.db")
    parser.add_argument("--tsv", action="append", default=[],
                        help="额外 TSV/CSV（词 拼音 [权重]）；可重复")
    parser.add_argument("--out", default=str(default_out()), help="输出文件")
    parser.add_argument("--core", default=str(Path(__file__).resolve().parent.parent
                        / "resources/data/pinyin_full.tsv"),
                        help="随包词库路径，用于跳过重复项")
    parser.add_argument("--keep-all", action="store_true",
                        help="不做名字/地名/体育/美容/生物等筛选（仅个人使用）")
    parser.add_argument("--include-core", action="store_true",
                        help="保留与随包词库重复的条目（默认跳过）")
    parser.add_argument("--max-entries", type=int, default=200000,
                        help="本地词库上限；默认 20 万条，0 表示不限制")
    args = parser.parse_args()

    domain = load_domain_terms()
    core_keys = set() if args.include_core else load_core_keys(Path(args.core))
    entries: dict[tuple[str, str], int] = {}
    sources: list[str] = []
    saw_excluded = 0
    skipped_core = 0
    skipped_long = 0

    def add(word: str, pinyin: str, weight: int, source: str, source_kind: str) -> None:
        nonlocal saw_excluded, skipped_core, skipped_long
        word = word.strip()
        key = normalize_pinyin(pinyin)
        if not word or not key or len(word) > 64:
            return
        if not args.keep_all:
            decision = decide(word, "", max(1, weight), False, domain)
            if not decision.keep:
                saw_excluded += 1
                return
        # 系统词库里单字与 5 字以上的独有词大多不是目标词：单字已由随包词库覆盖，
        # 长词多为公司/地名/人名/长机构名；领域词表中的长术语仍保留。
        if source_kind in ("windinput", "msime") and len(word) < 2:
            skipped_long += 1
            return
        if source_kind in ("windinput", "msime") and len(word) > 4 \
                and not is_domain_word(word, domain):
            skipped_long += 1
            return
        compact = (word, key.replace(" ", ""))
        if compact in core_keys:
            skipped_core += 1
            return
        weight = max(1, min(weight, 100000))
        entries[(word, key)] = max(entries.get((word, key), 0), weight)

    if Path(args.windinput).is_dir():
        sources.append("windinput")
        for word, pinyin, weight, source in parse_windinput(Path(args.windinput)):
            add(word, pinyin, weight, source, "windinput")
    if Path(args.msime).is_file():
        sources.append("msime")
        for word, pinyin, weight, source in parse_msime(Path(args.msime)):
            add(word, pinyin, weight, source, "msime")
    for item in args.tsv:
        path = Path(item)
        if path.is_file():
            sources.append(path.name)
            for word, pinyin, weight, source in parse_table(path):
                add(word, pinyin, weight, source, "tsv")

    if args.max_entries > 0 and len(entries) > args.max_entries:
        ordered = sorted(entries.items(), key=lambda item: (
            0 if is_domain_word(item[0][0], domain) else 1,
            -item[1], len(item[0][0]), item[0][1], item[0][0]))
        entries = dict(ordered[:args.max_entries])

    output = Path(args.out).expanduser()
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="utf-8") as handle:
        handle.write("# SVEdit 本地用户词库（仅个人使用，不随发布包分发）。\n")
        handle.write("# 来源: " + ", ".join(sources or ["(none)"]) + "\n")
        handle.write("# 清风/水杉数据为 GPL-3.0；搜狗/讯飞为专有数据，均不得随包再分发。\n")
        handle.write("# 词\t拼音\t权重\n")
        for (word, key), weight in sorted(entries.items(), key=lambda item: (item[0][1], item[0][0])):
            handle.write(f"{word}\t{key}\t{weight}\n")

    print(f"写出 {output}: {len(entries)} 条")
    print(f"与随包词库重复跳过: {skipped_core} 条；被规则排除: {saw_excluded} 条；"
          f"系统词库长词跳过: {skipped_long} 条")
    print("来源: " + ", ".join(sources or ["(none)"]))
    print("提醒: 该文件可能含 GPL/专有词库内容，仅限本机使用，不要打入发布包。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
