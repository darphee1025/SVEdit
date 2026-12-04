#!/usr/bin/env bash
# AT-12 崩溃恢复取证：制造未保存修改 → 等待快照 → kill -9 → 重启验证恢复提示与内容。
# 只操作本脚本创建的临时副本与本脚本启动的进程；不触碰 examples/ 下的基准样例。
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
"$ROOT/tools/fixture_guard.sh" >/dev/null 2>&1 || { echo "取证中止：验收样例与基线不一致（跑 tools/fixture_guard.sh 看详情）"; exit 4; }

APP="$ROOT/build/bin/svedit"
WORK="$(mktemp -d /tmp/svedit-crash-XXXXXX)"
TARGET="$WORK/crash_sample.sv"
OUT="$ROOT/artifacts"
SNAPSHOT_WAIT=$(( $((${SNAPSHOT_MS:-10000})) / 1000 + 3 ))

[ -x "$APP" ] || { echo "未找到 $APP，先构建"; exit 2; }
mkdir -p "$OUT"
cp "$ROOT/examples/F-A_fifo.sv" "$TARGET"
ORIG_SHA="$(sha256sum "$TARGET" | cut -d' ' -f1)"

shot() { import -window root "$OUT/$1" 2>/dev/null || echo "截图失败: $1"; }

echo "== 1) 启动并制造未保存修改 =="
"$APP" "$TARGET" >/tmp/svedit_crash_run1.log 2>&1 &
PID=$!
sleep 1.6
# 只取可见窗口：Qt 会为每个进程创建一个隐形的 "Qt Selection Owner for svedit"
# 工具窗口，它的名字同样匹配 --name，必须用 --onlyvisible 排除，否则按键全部落空。
WIN="$(xdotool search --pid "$PID" --onlyvisible --name "SVEdit" | head -n1)"
[ -n "$WIN" ] || { echo "未找到窗口"; kill -9 "$PID" 2>/dev/null; rm -rf "$WORK"; exit 3; }
xdotool windowactivate --sync "$WIN" 2>/dev/null
eval "$(xdotool getwindowgeometry --shell "$WIN")"
xdotool mousemove --sync $((X + WIDTH / 2)) $((Y + 160)) click 1
sleep 0.3
xdotool type --delay 60 --clearmodifiers "  // 未保存的中文修改标记"
xdotool key --clearmodifiers Return
sleep 0.5
TITLE="$(xdotool getwindowname "$WIN" 2>/dev/null)"
echo "窗口标题: $TITLE"
case "$TITLE" in
	*"●"*) echo "  通过：标题出现未保存标记，按键已进入编辑器" ;;
	*) echo "  失败：标题无未保存标记，按键没有落到编辑器（后续快照必然为空）";;
esac

echo "== 2) 等待恢复快照写入（${SNAPSHOT_WAIT}s）=="
sleep "$SNAPSHOT_WAIT"

RECOVERY_DIR="${XDG_STATE_HOME:-$HOME/.local/state}/svedit/recovery"
echo "快照目录: $RECOVERY_DIR"
ls -l "$RECOVERY_DIR" 2>/dev/null | tail -3
echo "源文件未被自动改写检查:"
NEW_SHA="$(sha256sum "$TARGET" | cut -d' ' -f1)"
[ "$ORIG_SHA" = "$NEW_SHA" ] && echo "  通过：快照期间源文件字节未变" || echo "  失败：源文件被改写了！"

echo "== 3) kill -9 模拟崩溃 =="
kill -9 "$PID" 2>/dev/null
wait "$PID" 2>/dev/null
sleep 0.5

echo "== 4) 重启，应出现恢复提示 =="
"$APP" >/tmp/svedit_crash_run2.log 2>&1 &
PID2=$!
sleep 2.0
WIN2="$(xdotool search --pid "$PID2" | head -n1)"
shot "m1-01-recovery-prompt.png"

# 选择“是”恢复
if [ -n "${WIN2:-}" ]; then
	xdotool windowactivate --sync "$WIN2" 2>/dev/null
	sleep 0.3
	xdotool key --clearmodifiers alt+y 2>/dev/null || xdotool key --clearmodifiers Return
	sleep 1.0
	shot "m1-02-recovered-content.png"
	# 恢复后应显示为未保存（● 前缀），且不自动落盘
	POST_SHA="$(sha256sum "$TARGET" | cut -d' ' -f1)"
	[ "$ORIG_SHA" = "$POST_SHA" ] && echo "  通过：恢复后源文件仍未被改写" || echo "  失败：恢复过程改写了源文件"
	kill -TERM "$PID2" 2>/dev/null
	wait "$PID2" 2>/dev/null
fi

echo "== 5) 快照目录清理检查 =="
ls -l "$RECOVERY_DIR" 2>/dev/null | tail -3
rm -rf "$WORK"
echo "取证完成：$OUT/m1-01-recovery-prompt.png、$OUT/m1-02-recovered-content.png"
