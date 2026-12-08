#!/usr/bin/env bash
# 在基线容器内构建 SVEdit 并组装 CentOS 7.9 可用的免安装目录包。
# 由 Dockerfile 的 CMD 调用；源码通过挂载目录提供（默认 /src/svedit）。
set -eu

SRC_DIR="${SRC_DIR:-/src/svedit}"
QT_PREFIX="${QT_PREFIX:-/opt/qt5}"
BASELINE="${BASELINE:-centos7}"
JOBS="${JOBS:-$(nproc)}"

cd "$SRC_DIR"
[ -f CMakeLists.txt ] || { echo "错误: $SRC_DIR 不是仓库根目录"; exit 2; }

# shellcheck disable=SC1091
# devtoolset 的 enable 脚本引用未定义的 MANPATH，在 set -u 下会终止脚本（与 build_qt5.sh 同一坑）
set +u
for candidate in /opt/rh/devtoolset-*/enable; do [ -e "$candidate" ] && source "$candidate" && break; done
set -u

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

echo "== 配置（Qt5 路径）=="
cmake -S . -B build-c7 \
	-DCMAKE_BUILD_TYPE=Release \
	-DSVEDIT_QT_MAJOR=5 \
	-DSVEDIT_VERSION_OVERRIDE="${SVEDIT_VERSION:-}" \
	-DCMAKE_PREFIX_PATH="$QT_PREFIX" \
	"${CACHE_ARGS[@]+"${CACHE_ARGS[@]}"}" \
	"${LINKER_ARGS[@]+"${LINKER_ARGS[@]}"}"

echo "== 构建 =="
cmake --build build-c7 -j"$JOBS"
if [ "$CCACHE_READY" = 1 ]; then
	echo "== ccache 统计（命中率看这里；低于预期先查 /ccache 卷是否生效）=="
	ccache -s 2>/dev/null | sed -n '1,8p' || true
fi

echo "== 自动化测试（offscreen，容器内可跑；-j4 与本地验收同一并发口径）=="
ctest --test-dir build-c7 -j4 --output-on-failure --repeat after-timeout:2
# 容器没有真实输入法与桌面合成器，这一步只证明逻辑与渲染初始化，
# 不能替代目标机上的输入法/显示验收（验收指南 AT-15/AT-17）。

echo "== 组装目录包 =="
# 插件目录用该 Qt 安装自己的 qmake 查：容器里 qmake 不在 PATH 上，
# 靠 make_bundle.sh 的 PATH 探测会找不到 Qt 插件（平台插件缺失=产物起不来）
QT_PLUGINS_DIR="$("$QT_PREFIX/bin/qmake" -query QT_INSTALL_PLUGINS)"
[ -d "$QT_PLUGINS_DIR" ] || { echo "错误: 找不到 Qt 插件目录 $QT_PLUGINS_DIR"; exit 2; }
echo "Qt 插件目录: $QT_PLUGINS_DIR"
bash tools/make_bundle.sh --build build-c7 --out "dist/svedit-${BASELINE}" --baseline "$BASELINE" \
	--qt-plugins "$QT_PLUGINS_DIR"

echo
echo "下一步（必须在真实目标机做，容器无法替代）："
echo "  1. 把 dist/svedit-${BASELINE} 拷到 CentOS 7.9 桌面，用普通用户执行 ./svedit"
echo "  2. 按验收指南 AT-17 逐项记录：无提权、零补依赖、字体与拼音可用"
echo "  3. 按 AT-15 验证与系统输入法（fcitx/ibus）的隔离"
