#!/usr/bin/env bash
# 只在一次性 clean deepin 25 容器内运行：用 apt 安装 DEB 并验证依赖解析。
set -eu

DEB="${1:-}"
[ -n "$DEB" ] || { echo "用法: $0 <deb 文件>"; exit 2; }
[ "$(id -u)" -eq 0 ] || { echo "错误: 本脚本只允许在一次性容器内以 root 运行"; exit 2; }
DEB="$(readlink -f "$DEB")"
[ -f "$DEB" ] || { echo "找不到 DEB: $DEB"; exit 2; }

export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends "$DEB"

echo "== 已安装文件 =="
dpkg-query -L svedit
[ -x /usr/lib/svedit/bin/svedit ] || { echo "缺少可执行的真实程序"; exit 1; }
[ "$(readlink -f /usr/bin/svedit)" = /usr/lib/svedit/svedit ] \
	|| { echo "/usr/bin/svedit 没有解析到共享启动器"; exit 1; }
[ -x /var/lib/dpkg/info/svedit.postinst ] \
	|| { echo "安装后缺少可执行的 svedit postinst"; exit 1; }
grep -Fq 'activate-noawait /usr/share/icons/hicolor' /var/lib/dpkg/info/svedit.triggers \
	|| { echo "安装后缺少 hicolor 图标缓存触发器"; exit 1; }
for size in 16 24 32 48 64 128 256 512; do
	[ -f "/usr/share/icons/hicolor/${size}x${size}/apps/svedit-qt6.png" ] \
		|| { echo "图标未安装到标准 hicolor 目录 ${size}x${size}/apps"; exit 1; }
done

QT_LIBS="$(ldd /usr/lib/svedit/bin/svedit | grep 'libQt6')"
printf '%s\n' "$QT_LIBS"
if printf '%s\n' "$QT_LIBS" | grep -Fq '/src/'; then
	echo "错误: Qt 仍从构建工作区解析"; exit 1
fi

T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
LOG="$T/smoke.log"
set +e
env -u DISPLAY -u DBUS_SESSION_BUS_ADDRESS \
	QT_QPA_PLATFORM=offscreen \
	SVEDIT_STATE_DIR="$T/state" \
	SVEDIT_EXIT_AFTER_MS=2500 \
	SVEDIT_DIAG=1 \
	timeout 30 /usr/bin/svedit >"$LOG" 2>&1
STATUS=$?
set -e
if [ "$STATUS" -ne 0 ]; then
	cat "$LOG" >&2
	echo "错误: 安装后冒烟失败，退出码 $STATUS"; exit 1
fi
grep -Fq 'resource root: /usr/share/svedit' "$LOG" \
	|| { cat "$LOG" >&2; echo "错误: 资源目录不符合安装布局"; exit 1; }
echo "== clean deepin 25 安装与启动通过 =="
