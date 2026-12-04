#!/usr/bin/env bash
# 保存冲突三条路径的 GUI 取证（R12 / AT-12）：
#   磁盘被外部修改后按 Ctrl+S -> 对话框 -> 分别选择“取消 / 重新加载 / 覆盖”
# 每一步都读回文件内容并检查窗口标题的脏标记，不只依赖截图。
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="$ROOT/build/bin/svedit"
OUT="$ROOT/artifacts"
"$ROOT/tools/fixture_guard.sh" >/dev/null 2>&1 || { echo "取证中止：验收样例与基线不一致"; exit 4; }
mkdir -p "$OUT"
[ -x "$APP" ] || { echo "未找到 $APP"; exit 2; }

PASS=0; FAIL=0
ok()   { echo "  [OK]   $*"; PASS=$((PASS+1)); }
bad()  { echo "  [失败] $*"; FAIL=$((FAIL+1)); }

run_case() {
	local mode="$1" save_shot="$2"
	local work; work="$(mktemp -d /tmp/svedit-conflict-XXXXXX)"
	printf 'module a;\n' > "$work/t.sv"

	SVEDIT_STATE_DIR="$work/state" "$APP" "$work/t.sv" >"$work/run.log" 2>&1 &
	local pid=$!
	sleep 2.5
	local win; win="$(xdotool search --pid "$pid" --onlyvisible --name "t.sv" | head -n1)"
	if [ -z "$win" ]; then bad "$mode: 主窗口未出现"; kill "$pid" 2>/dev/null; return; fi
	xdotool windowactivate --sync "$win"
	eval "$(xdotool getwindowgeometry --shell "$win")"
	xdotool mousemove --sync $((X + 500)) $((Y + 300)) click 1
	sleep 0.4
	xdotool key ctrl+End
	xdotool type --delay 60 --clearmodifiers "EDITED_${mode}"
	sleep 0.4

	# 外部改动：内容与大小都变，确保触发冲突而不是误判为"时间戳变化"
	printf 'module a; // external_%s\n' "$mode" > "$work/t.sv"
	sleep 0.3
	xdotool key ctrl+s
	sleep 1.5

	local dlg=""
	for candidate in $(xdotool search --pid "$pid" 2>/dev/null); do
		if [ "$(xdotool getwindowname "$candidate" 2>/dev/null)" = "文件已被外部修改" ]; then
			dlg="$candidate"; break
		fi
	done
	if [ -z "$dlg" ]; then
		bad "$mode: 没有弹出保存冲突对话框"
		kill "$pid" 2>/dev/null; return
	fi
	import -window "$dlg" "$OUT/$save_shot" 2>/dev/null

	# 先激活对话框再发按键：xdotool key --window 用 XSendEvent，Qt 对话框可能不接收，
	# 而且窗口销毁瞬间会报 BadWindow。用全局按键/相对坐标点击更可靠。
	xdotool windowactivate --sync "$dlg" 2>/dev/null
	sleep 0.3
	case "$mode" in
	cancel)
		# Esc 依赖模态窗口持有键盘焦点；激活竞态时退回点击 Cancel 按钮
		if [ "$(xdotool getwindowfocus 2>/dev/null)" = "$dlg" ]; then
			xdotool key Escape
		else
			xdotool mousemove --window "$dlg" 597 330 click 1
		fi ;;
	reload)  xdotool mousemove --window "$dlg" 421 330 click 1 ;;
	overwrite) xdotool mousemove --window "$dlg" 247 330 click 1 ;;
	esac
	sleep 1.2

	# 硬断言：对话框必须真的消失，否则后面的磁盘/标题检查可能"看起来通过"
	local still=0
	for _ in $(seq 1 10); do
		still=0
		for candidate in $(xdotool search --pid "$pid" 2>/dev/null); do
			[ "$(xdotool getwindowname "$candidate" 2>/dev/null)" = "文件已被外部修改" ] && still=1
		done
		[ "$still" -eq 0 ] && break
		sleep 0.3
	done
	if [ "$still" -ne 0 ] && [ "$mode" = cancel ]; then
		# 再兜底点一次 Cancel，仍不关才判失败
		xdotool mousemove --window "$dlg" 597 330 click 1 2>/dev/null
		sleep 1.0
		still=0
		for candidate in $(xdotool search --pid "$pid" 2>/dev/null); do
			[ "$(xdotool getwindowname "$candidate" 2>/dev/null)" = "文件已被外部修改" ] && still=1
		done
	fi
	if [ "$still" -ne 0 ]; then
		bad "$mode: 选择后对话框仍未关闭，后续结论不成立"
		kill "$pid" 2>/dev/null; return
	else
		ok "$mode: 选择后对话框已关闭"
	fi

	local title disk
	title="$(xdotool getwindowname "$win" 2>/dev/null)"
	disk="$(cat "$work/t.sv")"
	case "$mode" in
	cancel)
		[ "$disk" = "module a; // external_cancel" ] \
			&& ok "取消：磁盘保持外部内容" || bad "取消：磁盘被改动（$disk）"
		case "$title" in
		"● "*) ok "取消：文档仍为未保存状态（标题有脏标记）" ;;
		*) bad "取消：文档被错误标为已保存（$title）" ;;
		esac ;;
	reload)
		[ "$disk" = "module a; // external_reload" ] \
			&& ok "重新加载：磁盘保持外部内容" || bad "重新加载：磁盘被覆盖（$disk）"
		case "$title" in
		"● "*) bad "重新加载：文档仍是脏的（$title）" ;;
		*) ok "重新加载：文档已清洁" ;;
		esac
		# 再按一次 Ctrl+S：若缓冲区确实换成了磁盘版本，应静默成功且内容不变
		xdotool windowactivate --sync "$win"; xdotool key ctrl+s
		sleep 1.0
		[ "$(cat "$work/t.sv")" = "module a; // external_reload" ] \
			&& ok "重新加载：再次保存写入的就是磁盘版本，无二次冲突" \
			|| bad "重新加载：再次保存后内容异常（$(cat "$work/t.sv")）" ;;
	overwrite)
		case "$disk" in
		*EDITED_overwrite*) ok "覆盖：磁盘已写入编辑器内容" ;;
		*) bad "覆盖：磁盘没有编辑器内容（$disk）" ;;
		esac
		case "$title" in
		"● "*) bad "覆盖：文档仍标记为脏（$title）" ;;
		*) ok "覆盖：文档已清洁" ;;
		esac ;;
	esac

	import -window "$win" "$OUT/${save_shot%.png}-结果.png" 2>/dev/null
	kill "$pid" 2>/dev/null
	wait "$pid" 2>/dev/null
	rm -rf "$work"
}

echo "== 保存冲突三路径 =="
run_case cancel    m1-07-conflict-cancel.png
run_case reload    m1-08-conflict-reload.png
run_case overwrite m1-09-conflict-overwrite.png

echo
echo "== 结果：OK $PASS，失败 $FAIL =="
[ "$FAIL" -eq 0 ] || echo "有失败项：先看截图与磁盘断言，别只看对话框长什么样。"
exit $(( FAIL > 0 ? 1 : 0 ))
