#!/usr/bin/env bash
# 生成使用 deepin 25 系统 Qt 的 DEB；便携包内的 lib/ 与 plugins/ 不会进入安装包。
set -eu

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD=""
BUNDLE=""
VERSION=""
OUT=""

while [ $# -gt 0 ]; do
	case "$1" in
	--build) BUILD="$2"; shift 2 ;;
	--bundle) BUNDLE="$2"; shift 2 ;;
	--version) VERSION="$2"; shift 2 ;;
	--out) OUT="$2"; shift 2 ;;
	*) echo "未知参数: $1"; exit 2 ;;
	esac
done

[ -n "$BUILD" ] && [ -n "$BUNDLE" ] && [ -n "$VERSION" ] && [ -n "$OUT" ] \
	|| { echo "必须指定 --build、--bundle、--version 与 --out"; exit 2; }
[ -x "$BUILD/bin/svedit" ] || { echo "找不到 $BUILD/bin/svedit"; exit 2; }
[ -d "$BUNDLE/share/svedit" ] || { echo "找不到 $BUNDLE/share/svedit"; exit 2; }

DEB_VERSION="${VERSION#v}"
dpkg --validate-version "$DEB_VERSION" >/dev/null 2>&1 \
	|| { echo "错误: tag 转成 DEB 版本后无效：$DEB_VERSION"; exit 2; }
ARCH="$(dpkg --print-architecture)"
[ "$ARCH" = amd64 ] || { echo "错误: 当前只构建 amd64 DEB，实际为 $ARCH"; exit 2; }

STAGE="$(mktemp -d "${TMPDIR:-/tmp}/svedit-deb.XXXXXX")"
trap 'rm -rf "$STAGE"' EXIT
PKG="$STAGE/pkg"
META="$STAGE/meta"
mkdir -p "$PKG/DEBIAN" "$PKG/usr/lib/svedit/bin" "$PKG/usr/bin" \
	"$PKG/usr/share/applications" "$PKG/usr/share/doc/svedit" "$META/debian"

install -Dm755 "$BUILD/bin/svedit" "$PKG/usr/lib/svedit/bin/svedit"
install -Dm644 "$BUILD/bin/libpdfium.so" "$PKG/usr/lib/svedit/bin/libpdfium.so"
install -Dm755 "$BUILD/bin/svedit_pinyin_index" "$PKG/usr/lib/svedit/bin/svedit_pinyin_index"
patchelf --remove-rpath "$PKG/usr/lib/svedit/bin/svedit" "$PKG/usr/lib/svedit/bin/svedit_pinyin_index"
cp -a "$BUNDLE/share/svedit" "$PKG/usr/share/svedit"
install -Dm755 "$ROOT/packaging/bundle/svedit-launcher.sh" "$PKG/usr/lib/svedit/svedit"
ln -s ../lib/svedit/svedit "$PKG/usr/bin/svedit"
install -Dm644 "$ROOT/packaging/deepin25/svedit.desktop" "$PKG/usr/share/applications/svedit-qt6.desktop"

for icon in "$ROOT"/resources/icons/svedit-*.png; do
	size="$(basename "$icon" .png)"
	size="${size#svedit-}"
	install -Dm644 "$icon" "$PKG/usr/share/icons/hicolor/${size}x${size}/apps/svedit-qt6.png"
done
install -Dm644 "$ROOT/packaging/bundle/LICENSES-INDEX.md" "$PKG/usr/share/doc/svedit/copyright"
install -Dm644 "$ROOT/packaging/bundle/README-离线使用.txt" "$PKG/usr/share/doc/svedit/README-离线使用.txt"

cat > "$META/debian/control" <<'CONTROL'
Source: svedit
Maintainer: Local Build <local@localhost.invalid>

Package: svedit
Architecture: any
Depends: ${shlibs:Depends}
Description: Verilog/SystemVerilog/UVM editor for RTL design
 SVEdit focuses on reading, searching, navigating and tracing signals in
 Verilog, SystemVerilog and UVM sources on Linux desktops.
CONTROL

SHLIBS_OUTPUT="$(cd "$META" && dpkg-shlibdeps -O \
	-e"$PKG/usr/lib/svedit/bin/svedit" \
	-e"$PKG/usr/lib/svedit/bin/svedit_pinyin_index" 2>"$META/shlibdeps.log")"
cat "$META/shlibdeps.log" >&2
case "$SHLIBS_OUTPUT" in
shlibs:Depends=*) DEPENDS="${SHLIBS_OUTPUT#*=}" ;;
*) echo "错误: dpkg-shlibdeps 未生成依赖：$SHLIBS_OUTPUT"; exit 1 ;;
esac
[ -n "$DEPENDS" ] || { echo "错误: DEB 依赖为空"; exit 1; }
for dep in libqt6gui6 libqt6widgets6; do
	case ", $DEPENDS" in
	*" $dep "*) ;;
	*) DEPENDS="$DEPENDS, $dep (>= 6.8.0)" ;;
	esac
done
for dep in desktop-file-utils hicolor-icon-theme; do
	case ", $DEPENDS" in
	*" $dep "*) ;;
	*) DEPENDS="$DEPENDS, $dep" ;;
	esac
done
INSTALLED_SIZE="$(du -sk "$PKG" | awk '{print $1}')"

cat > "$PKG/DEBIAN/control" <<CONTROL
Package: svedit
Version: $DEB_VERSION
Architecture: $ARCH
Maintainer: Local Build <local@localhost.invalid>
Installed-Size: $INSTALLED_SIZE
Depends: $DEPENDS
Section: editors
Priority: optional
Description: Verilog/SystemVerilog/UVM editor for RTL design
 SVEdit focuses on reading, searching, navigating and tracing signals in
 Verilog, SystemVerilog and UVM sources on Linux desktops.
CONTROL
chmod 644 "$PKG/DEBIAN/control"

cat > "$PKG/DEBIAN/postinst" <<'POSTINST'
#!/bin/sh
set -e

if [ "$1" = configure ]; then
	if command -v update-desktop-database >/dev/null 2>&1; then
		update-desktop-database -q
	fi
	if command -v gtk-update-icon-cache >/dev/null 2>&1; then
		gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor
	fi
fi
POSTINST
chmod 755 "$PKG/DEBIAN/postinst"

cat > "$PKG/DEBIAN/triggers" <<'TRIGGERS'
activate-noawait /usr/share/applications
activate-noawait /usr/share/icons/hicolor
TRIGGERS
chmod 644 "$PKG/DEBIAN/triggers"

mkdir -p "$(dirname "$OUT")"
dpkg-deb --build --root-owner-group "$PKG" "$OUT"
echo "DEB 已生成: $OUT（版本 $DEB_VERSION，架构 $ARCH）"
