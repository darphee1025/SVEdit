#!/usr/bin/env python3
"""把 MIT 许可的拼音数据合成为本编辑器使用的词库（TSV：词 / 拼音音节 / 频率）。

数据来源（均可再分发，许可证随包放入 resources/licenses/）：
  - mozillazg/phrase-pinyin-data  (MIT)  ：词 -> 带声调拼音
  - fxsjy/jieba                   (MIT)  ：词频（词典格式 word freq pos）
  - mozillazg/pinyin-data         (MIT)  ：单字读音（U+4F60: nǐ  # 你）

设计取舍：
  - 引擎按"整串拼音前缀"匹配，所以输出把音节用空格分开、词与拼音用 TAB 分隔；
    加载时引擎会去掉空格，与现有 pinyin_prototype.tsv 完全同格式。
  - 声调符号全部去掉，ü 统一写成 v（用户输入 nv 即可打"女"）。
  - 只保留纯字母拼音；带数字声调、儿化标记等无法用全拼键盘输入的条目不收。
  - 拒绝私有区（Co）与未赋码（Cn）字符，避免不可显示词条进入随包词库。
  - 按词频截断，同时保证常用词表（pinyin.txt）里的词全部保留。

用法：
  python3 tools/build_pinyin_dict.py --phrase-dir /path/phrase-pinyin-data \
      --jieba-dict /path/jieba/jieba/dict.txt \
      --out resources/data/pinyin_full.tsv [--limit 150000]
"""
import argparse
import collections
import sys

from pinyin_filters import decide, has_invalid_unicode, load_domain_terms

TONE_MAP = str.maketrans({
    "ā": "a", "á": "a", "ǎ": "a", "à": "a",
    "ē": "e", "é": "e", "ě": "e", "è": "e",
    "ī": "i", "í": "i", "ǐ": "i", "ì": "i",
    "ō": "o", "ó": "o", "ǒ": "o", "ò": "o",
    "ū": "u", "ú": "u", "ǔ": "u", "ù": "u",
    "ǖ": "v", "ǘ": "v", "ǚ": "v", "ǜ": "v", "ü": "v",
    "ń": "n", "ň": "n", "ǹ": "n", "ḿ": "m",
})

HEADER = """# 由 tools/build_pinyin_dict.py 生成，请勿手工编辑。
# 数据来源：phrase-pinyin-data (MIT) + pinyin-data (MIT) + jieba 词频/词性 (MIT)。
# 筛选规则：tools/pinyin_filters.py；领域词表：tools/domain_terms.tsv（自建）。
# 保留常用词与 EDA/电子/半导体/软件/芯片/视频编解码词，排除人名/地名/体育/美容/生物等。
# 格式：词<TAB>拼音音节(空格分隔)<TAB>词频权重
"""


def load_pinyin_file(path, line_filter=None):
    """读取 "词: pīn yīn" 格式；返回 word -> set(pinyin_plain)。"""
    entries = collections.defaultdict(set)
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            line = line.strip()
            if not line or line.startswith("#") or ": " not in line:
                continue
            word, _, raw = line.partition(": ")
            word = word.strip()
            plain = raw.translate(TONE_MAP)
            syllables = plain.split()
            if not word or not syllables:
                continue
            if not all(s.isascii() and s.isalpha() and s.islower() for s in syllables):
                continue
            key = " ".join(syllables)
            # 单音节词只保留一个音节；多音节词限制长度，避免怪条目
            if len(syllables) > 12:
                continue
            entries[word].add(key)
    return entries


def load_characters(path):
    """读取 "U+4F60: nǐ  # 你" 格式；返回 word -> set(pinyin_plain)。"""
    import re
    entries = collections.defaultdict(set)
    pattern = re.compile(r"^U\+[0-9A-Fa-f]+:\s*([^#]+)#\s*(\S)")
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            match = pattern.match(line.strip())
            if not match:
                continue
            word = match.group(2)
            if has_invalid_unicode(word):
                continue
            for reading in match.group(1).split(","):
                plain = reading.strip().translate(TONE_MAP)
                if plain and plain.isascii() and plain.isalpha() and plain.islower():
                    entries[word].add(plain)
    return entries


def load_frequencies(path):
    """返回 word -> (词频, 词性)；jieba dict.txt 为 word freq pos。"""
    freq = {}
    pos = {}
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            parts = line.split()
            if len(parts) < 2:
                continue
            word = parts[0]
            try:
                freq[word] = int(parts[1])
            except ValueError:
                continue
            if len(parts) >= 3:
                pos[word] = parts[2]
    return freq, pos


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--phrase-dir", required=True, help="phrase-pinyin-data 仓库目录")
    parser.add_argument("--jieba-dict", required=True, help="jieba dict.txt 路径")
    parser.add_argument("--char-file", help="pinyin-data 的 pinyin.txt（单字读音）")
    parser.add_argument("--out", required=True)
    parser.add_argument("--limit", type=int, default=400000,
                        help="按词频保留的条目上限；单字、常用词和领域词不受此限")
    parser.add_argument("--domain-terms", default=None,
                        help="领域词表 TSV（默认使用 tools/domain_terms.tsv）")
    args = parser.parse_args()

    common = load_pinyin_file(args.phrase_dir + "/pinyin.txt")
    large = load_pinyin_file(args.phrase_dir + "/large_pinyin.txt")
    freq, pos = load_frequencies(args.jieba_dict)
    domain = load_domain_terms(args.domain_terms)
    common_set = set(common)

    # large 与 common 合并后只筛选一次，避免重复统计；词频缺失按 1 处理。
    all_words = {word: set(keys) for word, keys in large.items()}
    for word, keys in common.items():
        all_words.setdefault(word, set()).update(keys)

    rows = {}
    stats = collections.Counter()

    def consider(word, keys):
        f = freq.get(word, 0)
        decision = decide(word, pos.get(word, ""), f, word in common_set, domain)
        if not decision.keep:
            stats[decision.reason] += 1
            return
        base = max(1, f)
        for key in keys:
            rows[(word, key)] = max(rows.get((word, key), 0), base)

    for word, keys in all_words.items():
        consider(word, keys)

    # 单字是逐字输入与消歧的基础：不过滤，全部保留。
    if args.char_file:
        for word, keys in load_characters(args.char_file).items():
            for key in keys:
                rows[(word, key)] = max(rows.get((word, key), 0), max(1, freq.get(word, 0)))

    # 领域词表补充 phrase-pinyin-data 没收录的术语；拼音和权重由 TSV 明确给出。
    for word, (pinyin, weight) in domain.items():
        if has_invalid_unicode(word):
            print(f"警告: 领域词 {word} 含私有区或未赋码字符，已跳过", file=sys.stderr)
            continue
        syllables = pinyin.split()
        if not syllables or len(syllables) > 12:
            print(f"警告: 领域词 {word} 的拼音长度异常，已跳过", file=sys.stderr)
            continue
        if not all(s.isascii() and s.isalpha() and s.islower() for s in syllables):
            print(f"警告: 领域词 {word} 的拼音不是纯字母小写，已跳过", file=sys.stderr)
            continue
        key = " ".join(syllables)
        rows[(word, key)] = max(rows.get((word, key), 0), weight)

    ranked = sorted(rows.items(), key=lambda item: (-item[1], item[0][0]))
    kept = ranked[: args.limit]
    # 单字、领域词和常用词是硬保留项，不受 limit 截断。
    seen = {item for item, _ in kept}
    for item, f in ranked:
        word = item[0]
        if (len(word) == 1 or word in domain or word in common_set) and item not in seen:
            kept.append((item, f))
            seen.add(item)

    kept.sort(key=lambda item: item[0][1])  # 按拼音键排序，便于人工核对
    with open(args.out, "w", encoding="utf-8") as handle:
        handle.write(HEADER)
        for (word, key), f in kept:
            handle.write(f"{word}\t{key}\t{f}\n")

    total = len(kept)
    singles = sum(1 for (word, _), _ in kept if len(word) == 1)
    print(f"写出 {args.out}: {total} 条（其中单字 {singles}），"
          f"{sum(len(w.encode()) + len(k.encode()) + 16 for (w, k), _ in kept) / 1e6:.1f} MB 估算")
    missing = sum(1 for (word, _), _ in kept if freq.get(word, 0) == 0)
    print(f"无 jieba 词频（按基础权重保留）: {missing} 条")
    print("排除统计: " + ", ".join(f"{k}={v}" for k, v in sorted(stats.items())))
    print(f"领域词表: {len(domain)} 条")
    return 0


if __name__ == "__main__":
    sys.exit(main())
