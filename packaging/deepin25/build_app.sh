#!/usr/bin/env bash
# 在 deepin 25 构建机内生成 Qt6 便携目录包、tar.gz 和使用系统 Qt 的 DEB。
set -eu

SRC_DIR="${SRC_DIR:-/src/svedit}"
BUILD_DIR="${BUILD_DIR:-build-deepin25}"
DIST_DIR="${DIST_DIR:-dist}"
BASELINE=deepin25
JOBS="${JOBS:-$(nproc)}"

cd "$SRC_DIR"
[ -f CMakeLists.txt ] || { echo "错误: $SRC_DIR 不是仓库根目录"; exit 2; }
command -v qmake6 >/dev/null || { echo "错误: 缺少 qmake6"; exit 2; }

VERSION="${SVEDIT_VERSION:-}"
if [ -z "$VERSION" ]; then
	VERSION="$(git describe --tags --abbrev=0 2>/dev/null || echo dev)"
fi
BUNDLE="$DIST_DIR/svedit-deepin25"
TARBALL="$DIST_DIR/svedit-deepin25-$VERSION.tar.gz"
DEB="$DIST_DIR/svedit-deepin25-$VERSION.deb"

echo "== 配置（Qt6 / deepin 25，$VERSION）=="
# 编译缓存与链接器都按“可用才启用”处理：缺 ccache/ld.gold 时退回原参数，不让构建失败。
# ccache 目录由 .cnb.yml 的持久卷挂到 /ccache；读不到可写目录就明确按全量编译走。
CCACHE_DIR="${CCACHE_DIR:-/ccache}"
CCACHE_READY=0
if command -v ccache >/dev/null 2>&1; then
	mkdir -p "$CCACHE_DIR" 2>/dev/null || true
	if [ -w "$CCACHE_DIR" ]; then
		CCACHE_READY=1
	fi
fi
CACHE_ARGS=()
if [ "$CCACHE_READY" = 1 ]; then
	export CCACHE_DIR CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-2G}"
	CACHE_ARGS=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
	echo "== ccache 已启用：$CCACHE_DIR（跨发版复用）=="
else
	echo "提示: 没有可写的 ccache（$CCACHE_DIR），本次按全量编译"
fi
LINKER_ARGS=()
if command -v ld.gold >/dev/null 2>&1; then
	LINKER_ARGS=(-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=gold)
fi
cmake -S . -B "$BUILD_DIR" \
	-DCMAKE_BUILD_TYPE=Release \
	-DSVEDIT_QT_MAJOR=6 \
	-DSVEDIT_VERSION_OVERRIDE="$VERSION" \
	"${CACHE_ARGS[@]+"${CACHE_ARGS[@]}"}" \
	"${LINKER_ARGS[@]+"${LINKER_ARGS[@]}"}"

echo "== 构建 =="
cmake --build "$BUILD_DIR" -j"$JOBS"
if [ "$CCACHE_READY" = 1 ]; then
	echo "== ccache 统计（命中率看这里；低于预期先查 /ccache 卷是否生效）=="
	ccache -s 2>/dev/null | sed -n '1,8p' || true
fi

echo "== 自动化测试（offscreen；-j4 与本地验收同一并发口径）=="
QT_QPA_PLATFORM=offscreen ctest --test-dir "$BUILD_DIR" -j4 --output-on-failure --repeat after-timeout:2

echo "== Qt6 便携目录包 =="
QT_PLUGINS_DIR="$(qmake6 -query QT_INSTALL_PLUGINS)"
bash tools/make_bundle.sh --build "$BUILD_DIR" --out "$BUNDLE" --baseline "$BASELINE" \
	--qt-plugins "$QT_PLUGINS_DIR"
bash tools/verify_bundle.sh "$BUNDLE" "$BASELINE"

echo "== deepin 25 DEB =="
bash packaging/deepin25/build_deb.sh --build "$BUILD_DIR" --bundle "$BUNDLE" \
	--version "$VERSION" --out "$DEB"
bash packaging/deepin25/verify_deb.sh "$DEB"

echo "== 发布文件与校验和 =="
mkdir -p "$DIST_DIR"
tar -czf "$TARBALL" -C "$DIST_DIR" svedit-deepin25
(
	cd "$DIST_DIR"
	sha256sum "$(basename "$TARBALL")" > "$(basename "$TARBALL").sha256"
	sha256sum "$(basename "$DEB")" > "$(basename "$DEB").sha256"
)
ls -lh "$TARBALL" "$TARBALL.sha256" "$DEB" "$DEB.sha256"
