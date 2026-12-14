#!/usr/bin/env bash
# 校验 DEB 的内容边界、元数据与解包后的启动路径，不修改系统。
set -eu

DEB="${1:-}"
[ -n "$DEB" ] || { echo "用法: $0 <deb 文件>"; exit 2; }
[ -f "$DEB" ] || { echo "找不到 DEB: $DEB"; exit 2; }

T="$(mktemp -d "${TMPDIR:-/tmp}/svedit-verify-deb.XXXXXX")"
trap 'rm -rf "$T"' EXIT
ROOT="$T/root"
dpkg-deb --extract "$DEB" "$ROOT"

fail() { echo "[失败] $*" >&2; exit 1; }
ok() { echo "[OK] $*"; }

[ "$(dpkg-deb -f "$DEB" Package)" = svedit ] || fail "包名不是 svedit"
[ "$(dpkg-deb -f "$DEB" Architecture)" = amd64 ] || fail "架构不是 amd64"
DEPENDS="$(dpkg-deb -f "$DEB" Depends)"
for dep in libqt6core6 libqt6gui6 libqt6widgets6 libstdc++6 libgcc-s1 desktop-file-utils hicolor-icon-theme; do
	printf '%s\n' "$DEPENDS" | grep -Fq "$dep" || fail "Depends 缺少 $dep"
done
ok "包名、架构与 Qt/系统运行时依赖正确"

dpkg-deb -e "$DEB" "$T/control"
[ -s "$T/control/postinst" ] || fail "DEB 缺少 postinst"
grep -Fq 'update-desktop-database -q' "$T/control/postinst" \
	|| fail "postinst 未刷新 desktop 数据库"
grep -Fq 'gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor' "$T/control/postinst" \
	|| fail "postinst 未刷新 hicolor 图标缓存"
[ -s "$T/control/triggers" ] || fail "DEB 缺少 triggers"
grep -Fq 'activate-noawait /usr/share/applications' "$T/control/triggers" \
	|| fail "triggers 未激活 desktop 数据库更新"
grep -Fq 'activate-noawait /usr/share/icons/hicolor' "$T/control/triggers" \
	|| fail "triggers 未激活 hicolor 图标缓存更新"
ok "DEB 安装后会刷新 desktop 与 hicolor 图标缓存"

for path in \
	usr/bin/svedit \
	usr/lib/svedit/svedit \
	usr/lib/svedit/bin/svedit \
	usr/lib/svedit/bin/libpdfium.so \
	usr/lib/svedit/bin/svedit_pinyin_index \
	usr/share/svedit/fonts/LXGWWenKaiMono-Medium.ttf \
	usr/share/svedit/data/pinyin_full.tsv \
	usr/share/svedit/usage-guide.html \
	usr/share/svedit/licenses/INDEX.md \
	usr/share/applications/svedit-qt6.desktop \
	usr/share/doc/svedit/copyright; do
	[ -e "$ROOT/$path" ] || fail "缺少安装路径 $path"
done
for size in 16 24 32 48 64 128 256 512; do
	icon="usr/share/icons/hicolor/${size}x${size}/apps/svedit-qt6.png"
	[ -f "$ROOT/$icon" ] || fail "图标未安装到标准 hicolor 目录 $icon"
done
[ "$(readlink "$ROOT/usr/bin/svedit")" = ../lib/svedit/svedit ] || fail "/usr/bin/svedit 链接目标错误"
ok "启动器、资源、桌面入口与标准尺寸图标路径完整"

[ ! -e "$ROOT/usr/lib/svedit/bin/qt.conf" ] || fail "DEB 不应包含便携包 qt.conf"
[ -z "$(find "$ROOT/usr/lib/svedit" -type f ! -path "$ROOT/usr/lib/svedit/bin/libpdfium.so" \( -name '*.so' -o -name '*.so.*' \) -print -quit)" ] \
	|| fail "DEB 仅允许内置 PDFium 动态库"
[ -z "$(find "$ROOT/usr" -type d -name plugins -path '*svedit*' -print -quit)" ] \
	|| fail "DEB 不应携带便携包 plugins/"
ok "DEB 只携带 PDFium，Qt 使用系统库"

for bin in svedit svedit_pinyin_index libpdfium.so; do
	elf="$ROOT/usr/lib/svedit/bin/$bin"
	if readelf -d "$elf" 2>/dev/null | grep -qE 'RPATH|RUNPATH'; then
		fail "$bin 仍带构建路径 RPATH/RUNPATH"
	fi
	if ldd "$elf" 2>/dev/null | grep -q 'not found'; then
		fail "$bin 在当前构建环境有未解析依赖"
	fi
done
ok "DEB 二进制无构建 RPATH 且依赖可解析"

if command -v desktop-file-validate >/dev/null 2>&1; then
	desktop-file-validate "$ROOT/usr/share/applications/svedit-qt6.desktop" \
		|| fail "desktop 文件校验失败"
	ok "desktop 文件有效"
fi

mkdir -p "$T/state"
LOG="$T/smoke.log"
set +e
env -u DISPLAY -u DBUS_SESSION_BUS_ADDRESS \
	QT_QPA_PLATFORM=offscreen \
	SVEDIT_STATE_DIR="$T/state" \
	SVEDIT_EXIT_AFTER_MS=2500 \
	SVEDIT_DIAG=1 \
	timeout 30 "$ROOT/usr/bin/svedit" >"$LOG" 2>&1
STATUS=$?
set -e
if [ "$STATUS" -ne 0 ]; then
	cat "$LOG" >&2
	fail "解包启动冒烟失败，退出码 $STATUS"
fi
grep -Fq "resource root: $ROOT/usr/share/svedit" "$LOG" \
	|| { cat "$LOG" >&2; fail "启动器没有使用安装布局的资源目录"; }
ok "解包启动成功并使用 /usr/share/svedit 资源"
