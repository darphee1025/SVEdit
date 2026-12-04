#!/usr/bin/env bash
# 验收样例完整性检查：取证脚本依赖 examples/ 下的样例内容稳定（文档里引用的哈希、
# 搜索结果条数、词法高亮范围都以它们为准），一旦被手工编辑或误保存，证据就会失真。
#
#   tools/fixture_guard.sh            # 校验 examples/SHA256SUMS
#   tools/fixture_guard.sh --record   # 重新记录基线（仅在有意修改样例后使用，并同步更新文档）
#
# 诚实说明：本清单建立于 2026-10-19。其中 F-A_fifo.sv 与 legacy.v 的哈希在建立前就有
# 独立参照（F-A 记录在 docs/m0-验证结果.md，legacy 在当天的复测中算过）；
# 其余样例是"以建立时刻为准"，更早发生的漂移不会被本脚本发现。
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MANIFEST="$ROOT/examples/SHA256SUMS"

if [ "${1:-}" = --record ]; then
	(cd "$ROOT/examples" && sha256sum F-A_fifo.sv legacy.v smoke_test.sv pad_io.v \
		$(cd boundary && ls | sed 's|^|boundary/|' 2>/dev/null)) > "$MANIFEST"
	echo "已重新记录样例基线：$MANIFEST（记得同步更新 docs 里引用的哈希）"
	exit 0
fi

[ -f "$MANIFEST" ] || { echo "缺少 $MANIFEST（先跑 tools/fixture_guard.sh --record）"; exit 2; }

bad=0
while read -r want name; do
	[ -n "${name:-}" ] || continue
	path="$ROOT/examples/$name"
	if [ ! -f "$path" ]; then
		echo "样例缺失: $name"
		bad=1
		continue
	fi
	got="$(sha256sum "$path" | cut -d' ' -f1)"
	if [ "$got" != "$want" ]; then
		echo "样例已漂移: examples/$name"
		echo "  期望 $want"
		echo "  实际 $got"
		bad=1
	fi
done < "$MANIFEST"

if [ "$bad" -ne 0 ]; then
	cat <<'MSG'
样例内容与基线不一致。取证脚本的结果（命中条数、哈希对比）不再可信。
处置：确认改动是否来自手工编辑——需要保留就另存为工作副本，
样例本身还原后重跑；确实有意更新样例则用 --record 并同时改文档里的引用。
MSG
	exit 1
fi
echo "样例完整性：通过（$(grep -c . "$MANIFEST") 个文件与基线一致）"
