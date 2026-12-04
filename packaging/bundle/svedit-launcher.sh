#!/bin/sh
# 只影响本进程，不修改用户 shell 配置；readlink 让 /usr/bin 下的 DEB 链接也能找到真实包根。
self=$0
case "$self" in
*/*) ;;
*) self=$(command -v "$self") ;;
esac
here=$(CDPATH= cd "$(dirname "$(readlink -f "$self")")" && pwd)

SVEDIT_RESOURCE_DIR_DEFAULT=""
if [ -d "$here/share/svedit" ]; then
	SVEDIT_RESOURCE_DIR_DEFAULT="$here/share/svedit"
elif [ -d "$here/../../share/svedit" ]; then
	SVEDIT_RESOURCE_DIR_DEFAULT="$here/../../share/svedit"
fi
if [ -z "${SVEDIT_RESOURCE_DIR:-}" ]; then
	SVEDIT_RESOURCE_DIR="$SVEDIT_RESOURCE_DIR_DEFAULT"
	export SVEDIT_RESOURCE_DIR
fi

# Qt5 基线使用基础字体库，需要显式指向包内字体；Qt6/deepin 保留系统字体发现。
if [ -z "${QT_QPA_FONTDIR:-}" ] && [ -d "$SVEDIT_RESOURCE_DIR/fonts" ]; then
	if [ -f "$here/plugins/platforms/libqxcb.so" ] \
		&& ! ldd "$here/plugins/platforms/libqxcb.so" 2>/dev/null | grep -q 'libfontconfig'; then
		QT_QPA_FONTDIR="$SVEDIT_RESOURCE_DIR/fonts"
		export QT_QPA_FONTDIR
	fi
fi

# ssh -X 会话里的输入法守护进程通常不可达，默认让内置拼音直接接收按键。
case "${DISPLAY:-}" in
	:*|unix:*|"")	svedit_forwarded=0 ;;
	*)	svedit_forwarded=1 ;;
esac
if [ "${SVEDIT_USE_SYSTEM_IME:-0}" != 1 ]; then
	if [ "$svedit_forwarded" = 1 ]; then
		QT_IM_MODULE=none; export QT_IM_MODULE
	elif [ -z "${DBUS_SESSION_BUS_ADDRESS:-}" ]; then
		case "${QT_IM_MODULE:-}" in
		ibus|fcitx|fcitx5) QT_IM_MODULE=none; export QT_IM_MODULE ;;
		esac
	fi
fi

exec "$here/bin/svedit" "$@"
