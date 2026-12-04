#!/usr/bin/env bash
# 编译并驱动输入法路由探针，输出"哪种设置能让系统输入法把按键让给控件"的结论表。
# 用法：bash tools/ime_probe/run.sh        （需要 DISPLAY、xdotool、import）
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT_DIR="${OUT_DIR:-/tmp/svedit-ime-probe}"
KEYWORD="${KEYWORD:-nihao}"
mkdir -p "$OUT_DIR"

PKG="${PKG:-Qt6Widgets}"
pkg-config --exists "$PKG" || PKG=Qt5Widgets
pkg-config --exists "$PKG" || { echo "找不到 Qt6Widgets/Qt5Widgets 的 pkg-config"; exit 2; }
echo "使用 $PKG 构建"

g++ -std=c++17 -fPIC "$HERE/probe.cpp" -o "$OUT_DIR/probe" $(pkg-config --cflags --libs "$PKG") \
	|| { echo "编译失败"; exit 2; }

rm -f "$OUT_DIR/probe.log"
"$OUT_DIR/probe" >"$OUT_DIR/probe.stdout" 2>"$OUT_DIR/probe.log" &
PID=$!
trap 'kill "$PID" 2>/dev/null; wait "$PID" 2>/dev/null' EXIT

sleep 2
WIN="$(xdotool search --onlyvisible --name SVEDIT-IME-PROBE | head -n1)"
[ -n "$WIN" ] || { echo "未找到探针窗口"; cat "$OUT_DIR/probe.log"; exit 3; }
xdotool windowactivate --sync "$WIN"
sleep 1

if command -v fcitx5-remote >/dev/null 2>&1; then
	echo "fcitx5 状态=$(fcitx5-remote) 引擎=$(fcitx5-remote -n)"
	fcitx5-remote -o >/dev/null 2>&1
elif command -v ibus >/dev/null 2>&1; then
	echo "ibus 引擎=$(ibus engine 2>/dev/null)"
else
	echo "警告：未检测到 fcitx5-remote / ibus，请手动确认输入法处于中文模式"
fi

for i in 1 2 3 4 5 6 7; do
	echo "### 第 $i 格" >>"$OUT_DIR/probe.log"
	xdotool type --delay 140 --clearmodifiers "$KEYWORD"
	sleep 1.0
	xdotool key --clearmodifiers space
	sleep 0.8
	xdotool key --clearmodifiers Tab
	sleep 0.8
done

import -window "$WIN" "$OUT_DIR/预览-输入法探针.png" 2>/dev/null
sleep 0.5
kill "$PID" 2>/dev/null
wait "$PID" 2>/dev/null

echo
echo "===== 原始按键是否到达控件 ====="
grep -E "^REACH" "$OUT_DIR/probe.log" | awk '{print $2, $3, $4}' | sort | uniq -c | sort -k2
echo
echo "===== 最终文本（可见明文 = 输入法没有把它变成掩码或组合）====="
grep -E "^RESULT" "$OUT_DIR/probe.log" | tail -n 7
echo
echo "完整日志：$OUT_DIR/probe.log 截图：$OUT_DIR/预览-输入法探针.png"
