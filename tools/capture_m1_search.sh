#!/usr/bin/env bash
# M1 搜索面板取证：真实 X11 下执行“在工作目录中搜索”，截图结果列表与状态行。
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
"$ROOT/tools/fixture_guard.sh" >/dev/null 2>&1 || { echo "取证中止：验收样例与基线不一致（跑 tools/fixture_guard.sh 看详情）"; exit 4; }

APP="$ROOT/build/bin/svedit"
OUT="$ROOT/artifacts"
PATTERN="${PATTERN:-module}"
TARGET_DIR="${TARGET_DIR:-$ROOT/examples}"

mkdir -p "$OUT"
[ -x "$APP" ] || { echo "未找到 $APP"; exit 2; }

"$APP" "$TARGET_DIR/F-A_fifo.sv" >/tmp/svedit_search_run.log 2>&1 &
PID=$!
trap 'kill "$PID" 2>/dev/null; wait "$PID" 2>/dev/null' EXIT

sleep 1.6
WIN="$(xdotool search --pid "$PID" --onlyvisible --name "SVEdit" | head -n1)"
[ -n "$WIN" ] || { echo "未找到主窗口"; cat /tmp/svedit_search_run.log; exit 3; }
xdotool windowactivate --sync "$WIN" 2>/dev/null
eval "$(xdotool getwindowgeometry --shell "$WIN")"
xdotool mousemove --sync $((X + WIDTH / 2)) $((Y + 200)) click 1
sleep 0.3

# Ctrl+Shift+F：打开面板并切到“工作目录”作用域，根目录预置为当前文件所在目录
xdotool key --clearmodifiers ctrl+shift+f
sleep 0.4
xdotool type --delay 60 --clearmodifiers "$PATTERN"
sleep 0.3
# 用鼠标点击“搜索”按钮触发：不依赖回车键，输入法处于任何状态下都能跑通
xdotool mousemove --sync $((X + 830)) $((Y + 408)) click 1
# 扫描在子线程完成后一次性回报，等待过短会截到不完整的结果列表
sleep 3

import -window root "$OUT/m1-03-project-search.png"
echo "已保存 $OUT/m1-03-project-search.png"
echo "若结果列表为空，请检查面板作用域是否为“工作目录”、根目录是否为 $TARGET_DIR"
