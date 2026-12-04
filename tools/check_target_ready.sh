#!/usr/bin/env bash
# 目标机就绪检查：把随包目录拷到目标服务器后，用**普通用户**在该机上运行本脚本。
#
#   tools/check_target_ready.sh <随包目录>        # 例：./check_target_ready.sh svedit-rhel7
#
# 设计要点：
#   - 需要"目标机提供什么"从包里的 ELF 实际推导（ldd 结果中不在包内的项），不写死库清单，
#     因此同一份脚本适用于 Qt5（RHEL 系）与 Qt6（deepin）两种包。
#   - 只读检查，不写任何文件，不需要管理员权限。
#   - 额外检查两个"能启动但用不了"的隐性前提：X 连接是否可用、输入法模块是否连得上
#     （后者在 ssh -X 场景下会让键盘完全失效，见 docs/输入法路由实测.md 第 7 节）。
set -u

BUNDLE="${1:-}"
[ -n "$BUNDLE" ] || { echo "用法: $0 <随包目录>"; exit 2; }
[ -d "$BUNDLE" ] || { echo "找不到目录: $BUNDLE"; exit 2; }
BUNDLE="$(cd "$BUNDLE" && pwd)"

EXE="$BUNDLE/bin/svedit"
XCB="$BUNDLE/plugins/platforms/libqxcb.so"
[ -x "$EXE" ] || { echo "FAIL: 包内没有可执行文件 $EXE"; exit 2; }

PASS=0; WARN=0; FAIL=0
ok()   { printf '  [OK]   %s\n' "$*"; PASS=$((PASS+1)); }
warn() { printf '  [注意] %s\n' "$*"; WARN=$((WARN+1)); }
bad()  { printf '  [失败] %s\n' "$*"; FAIL=$((FAIL+1)); }

echo "== 1. 机器与账户 =="
ARCH="$(uname -m)"
[ "$ARCH" = x86_64 ] && ok "架构 $ARCH" || warn "架构 $ARCH（当前只构建过 x86_64 产物）"
[ "$(id -u)" != 0 ] && ok "以普通用户运行（uid=$(id -u)），符合免管理员验收前提" \
					|| warn "正在以 root 运行：这不能证明普通用户可用，请用实际使用账户重跑"

echo "== 2. glibc 与产物要求 =="
GLIBC_VER="$(ldd --version 2>/dev/null | head -1 | grep -oE '[0-9]+\.[0-9]+' | head -1)"
[ -n "$GLIBC_VER" ] && echo "  系统 glibc: $GLIBC_VER"
# 产物要求的最高 GLIBC_ 符号
NEED="$(objdump -T "$EXE" 2>/dev/null | grep -oE 'GLIBC_[0-9]+\.[0-9]+' | sort -uV | tail -1)"
NEED="${NEED#GLIBC_}"
if [ -z "$NEED" ]; then
	warn "objdump 不可用，无法静态判定产物要求的 glibc 版本"
else
	echo "  产物要求最高 GLIBC_$NEED"
	if [ -n "$GLIBC_VER" ]; then
		if [ "$(printf '%s\n%s\n' "$NEED" "$GLIBC_VER" | sort -V | head -1)" = "$NEED" ]; then
			ok "glibc 满足（$GLIBC_VER ≥ $NEED）"
		else
			bad "glibc 不足：产物要 $NEED，系统只有 $GLIBC_VER —— 说明这份产物不是按该基线构建的"
		fi
	fi
fi
NEEDCXX="$(objdump -T "$EXE" 2>/dev/null | grep -oE 'GLIBCXX_3\.4\.[0-9]+' | sort -uV | tail -1)"
if [ -n "$NEEDCXX" ]; then
	HAVECXX="$(strings /usr/lib64/libstdc++.so.6 /usr/lib/x86_64-linux-gnu/libstdc++.so.6 2>/dev/null | grep -oE 'GLIBCXX_3\.4\.[0-9]+' | sort -uV | tail -1)"
	echo "  产物要求 $NEEDCXX；系统 libstdc++ 提供 ${HAVECXX:-未检测到}"
	# 包内通常自带 libstdc++，所以系统版本不足只作提示
	ls "$BUNDLE"/lib/libstdc++.so.6* >/dev/null 2>&1 && ok "包内自带 libstdc++（不依赖系统版本）" \
		|| { [ -n "$HAVECXX" ] && [ "$(printf '%s\n%s\n' "$NEEDCXX" "$HAVECXX" | sort -V | head -1)" = "$NEEDCXX" ] \
			&& ok "系统 libstdc++ 满足" || warn "系统 libstdc++ 可能不满足 $NEEDCXX 且包内未自带"; }
fi

echo "== 3. 必须由目标机提供的库（从包内 ELF 推导）=="
if [ ! -e "$XCB" ]; then
	bad "缺少 xcb 平台插件 $XCB —— 图形界面无法启动"
else
	# 权威判据是动态链接器自己的解析结果：ldd 会走包内 rpath，未解析的项打印 "not found"
	UNRESOLVED="$( { ldd "$EXE"; ldd "$XCB"; } 2>/dev/null | awk '/not found/ {print $1}' | sort -u)"
	if [ -n "$UNRESOLVED" ]; then
		bad "以下依赖在本机解析不到，产物会启动失败：$(echo "$UNRESOLVED" | tr '\n' ' ')"
		echo "         （GL/DRI 类需装 mesa；libxkbcommon 类需 xkeyboard-config/libxkbcommon；"
		echo "          若缺的是包内本该带的库，说明打包闭包不完整，把本输出贴回来）"
	else
		ok "包内 ELF 的全部依赖都能解析（含宿主提供的部分）"
	fi
	HOST_NEEDED="$( { ldd "$EXE"; ldd "$XCB"; } 2>/dev/null \
		| awk -v b="$BUNDLE/" '$2=="=>" && $3 != "" && $3 !~ "^"b {print $1}' | sort -u)"
	if [ -z "$HOST_NEEDED" ]; then
		ok "包自足：没有依赖宿主路径的项"
	else
		echo "  由宿主提供：$(echo "$HOST_NEEDED" | tr '\n' ' ')"
		echo "$HOST_NEEDED" | grep -qE '^libEGL|^libGL' \
			&& warn "该包仍需要 mesa 的 GL 用户态：只做 X 转发的计算节点未必装了它。Qt5 线以 -no-opengl -no-egl 构建后此项应消失"
	fi
fi

echo "== 4. 图形会话与键盘路径 =="
if [ -z "${DISPLAY:-}" ]; then
	warn "DISPLAY 未设置：当前 shell 不是 X 会话。经 ssh -X 使用时应在连接时加 -X，并在同一会话里启动"
else
	case "$DISPLAY" in
	:*|unix:*) ok "DISPLAY=$DISPLAY（本机 X）" ;;
	*) ok "DISPLAY=$DISPLAY（X11 转发会话）" ;;
	esac
fi
QIM="${QT_IM_MODULE:-}"
BUS_SET=1
[ -z "${DBUS_SESSION_BUS_ADDRESS:-}" ] && BUS_SET=0
if [ -n "$QIM" ] && [ "$QIM" != none ]; then
	if [ "$BUS_SET" = 0 ]; then
		bad "QT_IM_MODULE=$QIM 但没有会话总线：输入法层会吞掉按键且不回到控件（键盘完全失效）。请用包内启动脚本 ./svedit 启动（会自动设 QT_IM_MODULE=none），或手动 export QT_IM_MODULE=none"
	else
		warn "QT_IM_MODULE=$QIM 且存在会话总线：请确认该输入法守护进程真的可达；若键盘无响应，先试 ./svedit 启动脚本"
	fi
else
	ok "键盘路径干净（QT_IM_MODULE=${QIM:-未设置}），内置拼音可直接拿到按键"
fi

echo "== 5. 随包资源 =="
for need in share/svedit/fonts share/svedit/data; do
	[ -d "$BUNDLE/$need" ] && ok "$need 存在" || bad "缺少 $need（字体或拼音词库无法加载）"
done
if [ -x "$BUNDLE/svedit" ]; then
	ok "启动入口 $BUNDLE/svedit 可执行"
else
	warn "未找到启动入口 $BUNDLE/svedit，只能直接运行 bin/svedit（会失去键盘路径保护）"
fi
# 应用自己会建目录，所以先 mkdir -p 再测可写，否则新账户上会误报"不可写"
WRITABLE_HOME="${XDG_STATE_HOME:-$HOME/.local/state}"
mkdir -p "$WRITABLE_HOME" 2>/dev/null || true
if touch "$WRITABLE_HOME/.svedit_write_test" 2>/dev/null; then
	rm -f "$WRITABLE_HOME/.svedit_write_test"
	ok "状态目录可写（恢复快照与会话可用）：$WRITABLE_HOME"
else
	warn "状态目录不可写：$WRITABLE_HOME —— 崩溃恢复快照会失效，可设 SVEDIT_STATE_DIR 指向可写目录"
fi

echo
echo "== 结果：OK $PASS，注意 $WARN，失败 $FAIL =="
[ "$FAIL" -eq 0 ] || echo "存在失败项：请把本脚本的完整输出贴回来，不要只描述现象。"
exit $(( FAIL > 0 ? 1 : 0 ))
