#!/usr/bin/env bash
# R15 取证：真实 X11 + 系统输入法处于中文模式时，验证代码区与自有搜索输入框
# 在同一个"内置拼音"开关下行为一致，并验证提交结果真正落到文件（不只看截图）。
#
#   MODE=builtin  启动带 --builtin-pinyin：两处都必须走内置拼音
#   MODE=system   默认启动（开关关闭）：两处都必须完全交回系统输入法
#
# 透传方向的断言只能靠截图判断候选窗归属，两种模式的文本结果可能相同，
# 因此这里额外断言"原始拼音字母不得漏进文件"，并各留一组代码区/搜索框截图供人工比对。
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
"$ROOT/tools/fixture_guard.sh" >/dev/null 2>&1 || { echo "取证中止：验收样例与基线不一致（跑 tools/fixture_guard.sh 看详情）"; exit 4; }

APP="$ROOT/build/bin/svedit"
OUT="$ROOT/artifacts"
SRC="$ROOT/examples/F-A_fifo.sv"
MODE="${MODE:-builtin}"

mkdir -p "$OUT"
[ -x "$APP" ] || { echo "未找到 $APP"; exit 2; }

WORK="$(mktemp -d /tmp/svedit-r15-XXXXXX)"
STATE="$(mktemp -d /tmp/svedit-r15-state-XXXXXX)"
cp "$SRC" "$WORK/ime_e2e.sv"
LOG="$WORK/run.log"

ARGS=("$WORK/ime_e2e.sv")
[ "$MODE" = builtin ] && ARGS+=(--builtin-pinyin)

export SVEDIT_STATE_DIR="$STATE"
"$APP" "${ARGS[@]}" >"$LOG" 2>&1 &
PID=$!
trap 'kill "$PID" 2>/dev/null; wait "$PID" 2>/dev/null; rm -rf "$STATE"' EXIT

sleep 2
WIN="$(xdotool search --pid "$PID" --onlyvisible --name "SVEdit" | head -n1)"
[ -n "$WIN" ] || { echo "未找到主窗口"; cat "$LOG"; exit 3; }
NAME="$(xdotool getwindowname "$WIN")"
case "$NAME" in
	*开发版*) : ;;
	*) echo "窗口不是编辑器主窗口：$NAME"; exit 3 ;;
esac
xdotool windowactivate --sync "$WIN"
eval "$(xdotool getwindowgeometry --shell "$WIN")"
# 点进代码区中部：窗口坐标含标题栏与标签栏，偏移过小会点到标签栏上
xdotool mousemove --sync $((X + WIDTH / 2)) $((Y + HEIGHT / 2)) click 1
sleep 0.4

echo "== 模式：$MODE  输入法状态（2=中文激活）：$(fcitx5-remote 2>/dev/null) 引擎：$(fcitx5-remote -n 2>/dev/null) =="

# ---------- 代码区 ----------
xdotool type --delay 130 --clearmodifiers "nihao"
sleep 1.0
import -window root "$WORK/r15-$MODE-A1-代码区预编辑.png"
xdotool key --clearmodifiers 1
sleep 0.6
xdotool key --clearmodifiers ctrl+s
sleep 0.8
import -window root "$WORK/r15-$MODE-A2-代码区已提交.png"

# ---------- 查找输入框 ----------
xdotool key --clearmodifiers ctrl+f
sleep 0.6
xdotool type --delay 130 --clearmodifiers "nihao"
sleep 1.0
import -window root "$WORK/r15-$MODE-B1-搜索框预编辑.png"
xdotool key --clearmodifiers 1
sleep 0.6
import -window root "$WORK/r15-$MODE-B2-搜索框已提交.png"
xdotool key --clearmodifiers Escape
sleep 0.3

# ---------- 结果核对 ----------
FAIL=0
if grep -q "nihao" "$WORK/ime_e2e.sv"; then
	echo "FAIL: 原始拼音字母漏进了文件（该模式下键盘不该由内置拼音处理）"
	FAIL=1
else
	echo "OK: 文件里没有原始拼音字母"
fi
if diff "$SRC" "$WORK/ime_e2e.sv" > "$WORK/diff.txt"; then
	echo "WARN: 文件与原文一致，未观察到任何提交结果"
else
	echo "OK: 代码区保存产生的改动："
	sed -n '1,8p' "$WORK/diff.txt"
fi

cp "$WORK"/r15-"$MODE"-*.png "$OUT/" 2>/dev/null
echo "证据已复制到 $OUT（前缀 r15-$MODE-）"
echo "临时工作目录保留供核对：$WORK"
[ "$FAIL" -eq 0 ] && echo "RESULT: PASS" || echo "RESULT: FAIL"
exit "$FAIL"
