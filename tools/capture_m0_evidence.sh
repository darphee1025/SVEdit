#!/usr/bin/env bash
# M0 真实 X11 会话取证脚本（可重复执行）。
# 依赖：xdotool（驱动键盘/鼠标）、import（ImageMagick 全屏截图）。
# 输出：artifacts/m0-*.png，每张图对应验收指南 AT-13/AT-14/AT-15 的一个观察点。
# 说明：只结束本脚本自己启动的应用进程，不批量杀进程。
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
"$ROOT/tools/fixture_guard.sh" >/dev/null 2>&1 || { echo "取证中止：验收样例与基线不一致（跑 tools/fixture_guard.sh 看详情）"; exit 4; }

APP="$ROOT/build/bin/svedit"
FIXTURE="$ROOT/examples/F-A_fifo.sv"
OUT="$ROOT/artifacts"
DELAY="${DELAY:-1.5}"

command -v xdotool >/dev/null || { echo "缺少 xdotool，无法自动化键盘取证"; exit 2; }
command -v import >/dev/null || { echo "缺少 ImageMagick import，无法截图"; exit 2; }
[ -x "$APP" ] || { echo "未找到可执行文件：$APP"; exit 2; }
mkdir -p "$OUT"

shot() { import -window root "$OUT/$1"; echo "已保存 $OUT/$1"; }

"$APP" "$FIXTURE" --input-mode=pinyin >/tmp/svedit_capture_stdout.log 2>&1 &
APP_PID=$!
trap 'kill "$APP_PID" 2>/dev/null; wait "$APP_PID" 2>/dev/null' EXIT

sleep "$DELAY"
WIN="$(xdotool search --pid "$APP_PID" --onlyvisible --name "SVEdit" | head -n1)"
if [ -z "${WIN:-}" ]; then
	echo "未找到应用窗口（pid=$APP_PID）"
	cat /tmp/svedit_capture_stdout.log
	exit 3
fi

xdotool windowactivate --sync "$WIN" 2>/dev/null || true
sleep 0.3
eval "$(xdotool getwindowgeometry --shell "$WIN")"
# 点击文本区中部，确保键盘焦点落在编辑器而不是菜单/状态栏
xdotool mousemove --sync $((X + WIDTH / 2)) $((Y + 150)) click 1
sleep 0.3

# 1) 初始状态：随包字体、高亮、状态栏应显示“拼音”
shot "m0-01-initial.png"

# 2) 输入 nihao：出现预编辑与候选窗，文档内容不变
xdotool type --delay 60 --clearmodifiers "nihao"
sleep 0.7
shot "m0-02-pinyin-candidates.png"

# 3) 数字 1 选词：候选写入文档，候选窗消失
xdotool key --clearmodifiers 1
sleep 0.5
shot "m0-03-committed-word.png"

# 4) 输入后 Esc：取消预编辑，不写入文档
xdotool type --delay 60 --clearmodifiers "zhongwen"
sleep 0.6
xdotool key --clearmodifiers Escape
sleep 0.4
shot "m0-04-escape-cancelled.png"

# 5) 有预编辑时按 Enter：提交原始字母而不是换行
xdotool type --delay 60 --clearmodifiers "xyz"
sleep 0.4
xdotool key --clearmodifiers Return
sleep 0.4
shot "m0-05-enter-commits-raw.png"

# 6) 多光标 + 拼音：应暂停内置中文并提示，按键按普通文本进入文档
xdotool key --clearmodifiers ctrl+d
xdotool key --clearmodifiers ctrl+d
sleep 0.3
xdotool type --delay 60 --clearmodifiers "abc"
sleep 0.5
shot "m0-06-multicaret-blocks-chinese.png"

# 7) Ctrl+Space 切换：若被桌面环境占用则状态栏不变，作为冲突证据记录
xdotool key --clearmodifiers ctrl+space
sleep 0.5
shot "m0-07-after-ctrl-space.png"

echo "取证完成，产物在 $OUT"
