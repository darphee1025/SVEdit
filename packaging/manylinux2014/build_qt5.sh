#!/usr/bin/env bash
# 在 CentOS 7 底层容器（manylinux2014，glibc 2.17）内构建 Qt 5.15 运行库。
# 目标：产出的 Qt 只依赖 glibc 2.17 与目标系统本就有的 X11 基础库，从而满足
# “普通用户拿到包即可运行、不需要管理员补装依赖”。
#
# 这一步很慢（几十分钟量级），因此放在 Dockerfile 里作为可缓存层。
set -eu

QT_VERSION="${QT_VERSION:-5.15.2}"
QT_SHA256="${QT_SHA256:-}"
# 官方源在境内构建节点可能很慢；CI 可传镜像站，默认仍走官方地址。
QT_URL_BASE="${QT_URL_BASE:-https://download.qt.io/archive/qt/5.15}"
QT_PREFIX="${QT_PREFIX:-/opt/qt5}"
JOBS="${JOBS:-$(nproc)}"

echo "== 预检 =="
GLIBC="$(ldd --version 2>/dev/null | head -n1 | grep -oE '[0-9]+\.[0-9]+$' || true)"
echo "容器 glibc: ${GLIBC:-未知}"
if [ -n "${GLIBC:-}" ]; then
	major="${GLIBC%%.*}"; minor="${GLIBC##*.}"
	if [ "$major" -gt 2 ] || { [ "$major" -eq 2 ] && [ "$minor" -gt 17 ]; }; then
		echo "错误: 容器 glibc 高于 2.17，产物无法在 CentOS 7.9 运行"; exit 1
	fi
fi

if [ -z "$QT_SHA256" ]; then
	cat <<'MSG'
错误: 未提供 QT_SHA256。
请从官方发布页取对应源码包的校验值后重试：
  https://download.qt.io/archive/qt/5.15/5.15.2/submodules/  （single 包同名 .sha256）
不允许在未校验来源的情况下构建可分发产物。
MSG
	exit 2
fi

# devtoolset：CentOS 7 自带 gcc 4.8 编不动 Qt 5.15（需要 C++17）
DEVTOOLSET=""
for candidate in /opt/rh/devtoolset-*/enable; do
	[ -e "$candidate" ] || continue
	DEVTOOLSET="$candidate"
done
if [ -z "$DEVTOOLSET" ]; then
	echo "错误: 容器内没有 devtoolset，无法使用足够新的编译器构建 Qt 5.15"
	exit 1
fi
# shellcheck disable=SC1090
# devtoolset 的 enable 脚本会引用未定义的 MANPATH，在 set -u 下会直接终止脚本
# （实测 manylinux2014 + devtoolset-10 如此），所以只在这里放开 nounset。
set +u
source "$DEVTOOLSET"
set -u
echo "编译器: $(gcc --version | head -n1)（来自 $DEVTOOLSET）"

# Python 供 Qt 构建脚本使用
if ! command -v python3 >/dev/null; then
	for p in /opt/python/cp311-cp311/bin /opt/python/cp310-cp310/bin /opt/python/cp39-cp39/bin; do
		[ -x "$p/python3" ] && export PATH="$p:$PATH" && break
	done
fi
command -v python3 >/dev/null || { echo "错误: 容器内找不到 python3"; exit 1; }
echo "python3: $(python3 --version)"

echo "== 依赖检查（缺哪个装哪个，构建容器内可以用 yum，目标机不需要）=="
# 包名以 CentOS 7.9 vault 仓库实测为准（21 个全部可装）。
# 不列 cups：configure 里有 -no-cups，且 CentOS 7 的包名是 cups-devel 而非 Fedora 系的
# cups-libs-devel——写错名字会让整条依赖安装在 "Not tolerating missing names" 处终止。
REQUIRED_PKGS=(
	pkgconfig
	libX11-devel libxcb-devel libXext-devel libXrender-devel libXi-devel libXcursor-devel
	# xcb 平台插件的硬性前置：缺了它们 configure 会报
	# "Feature 'xcb' was enabled, but the pre-condition ... features.xkbcommon-x11 failed"
	libxkbcommon-devel libxkbcommon-x11-devel
	libXrandr-devel libXtst-devel libXScrnSaver-devel mesa-libGL-devel
	fontconfig-devel freetype-devel dbus-devel glib2-devel openssl-devel
	xcb-util-devel xcb-util-image-devel xcb-util-keysyms-devel
	xcb-util-renderutil-devel xcb-util-wm-devel
)
MISSING=()
for pkg in "${REQUIRED_PKGS[@]}"; do
	rpm -q "$pkg" >/dev/null 2>&1 || MISSING+=("$pkg")
done
if [ ${#MISSING[@]} -gt 0 ]; then
	echo "缺少构建依赖: ${MISSING[*]}"
	echo "尝试用 yum 安装（仅构建容器内需要，目标机不装任何东西）..."
	FIX_REPOS="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/fix_centos7_repos.sh"
	if ! yum install -y "${MISSING[@]}"; then
		# CentOS 7 已 EOL：mirrorlist 停服、vault 对部分网络 403，首次失败多半是仓库而不是包
		echo "首次安装失败，改写 CentOS 7 vault 源后重试…"
		if [ -f "$FIX_REPOS" ]; then
			bash "$FIX_REPOS" || echo "仓库改写失败，继续用现有源重试一次"
		else
			echo "提示: 未找到 fix_centos7_repos.sh，无法自动改写源"
		fi
		yum install -y "${MISSING[@]}" || {
			echo "错误: 依赖安装失败。可改用自带这些包的自建基线镜像；"
			echo "手工排查时先执行 bash $FIX_REPOS 看镜像探测结果。"
			exit 1
		}
	fi
fi

echo "== 下载并校验 Qt ${QT_VERSION} 源码 =="
WORK=/usr/local/src/qt-build
mkdir -p "$WORK"
TARBALL="qt-everywhere-src-${QT_VERSION}.tar.xz"
URL="${QT_URL_BASE%/}/${QT_VERSION}/single/${TARBALL}"
if [ ! -f "$WORK/$TARBALL" ]; then
	curl -fL --retry 3 -o "$WORK/$TARBALL" "$URL"
fi
echo "${QT_SHA256}  $WORK/$TARBALL" | sha256sum -c - || {
	echo "错误: 源码包 sha256 校验失败，拒绝继续"
	exit 1
}
SRC="$WORK/qt-everywhere-src-${QT_VERSION}"

# 模块取舍：应用只需要 Core/Gui/Widgets/Test，这些全在 qtbase 里，所以正确做法是
# "除白名单外全部跳过"，而不是点名排除不要的模块——点名会漏（实测漏了 qtlocation，
# 它在 -no-opengl 下编不过：地图渲染用了 QOpenGLShaderProgram）。
# 需要更多模块时用 QT_KEEP_MODULES="qtbase qtsvg" 覆盖。
QT_KEEP_MODULES="${QT_KEEP_MODULES:-qtbase}"

# 取值型库选项（帮助里写作 "Select used X [system/qt/no]"）必须连写成 -qt-X；
# 分写成 "-zlib qt" 会被判为 "Invalid command line parameter 'qt'"。
# 布尔型（-xcb、-no-gtk…）不能带值。两类混用是这个配方反复失败的地方。
# fontconfig 是 Qt 5.15 的系统字体发现路径；它的启用条件同时要求
# system-freetype，所以这里不能再使用 -qt-freetype（否则 Fontconfig 会被强制关闭）。
QT_STATIC_OPTS=(-xcb -qt-zlib -qt-pcre -qt-libpng -qt-libjpeg -system-freetype -fontconfig
	-qt-harfbuzz -qt-doubleconversion -no-gtk -no-cups -no-opengl -no-egl)
OPT_HASH="$(printf '%s\n' "${QT_BUILD_STAGE:-all}" "$QT_VERSION" "$QT_PREFIX" \
	"$QT_KEEP_MODULES" "${QT_STATIC_OPTS[@]}" "${REQUIRED_PKGS[@]}" | sha256sum | cut -c1-12)"
if [ "${#QT_STATIC_OPTS[@]}" -lt 12 ]; then
	echo "错误: QT_STATIC_OPTS 只有 ${#QT_STATIC_OPTS[@]} 项，选项集被意外裁剪"
	exit 1
fi
if [ -x "$SRC/qtbase/configure" ] && [ "$(cat "$SRC/.svedit-config-hash" 2>/dev/null)" != "$OPT_HASH" ]; then
	echo "源码树存在但配置指纹不符（上一轮用了别的选项），重新解压以免残留"
	rm -rf "$SRC"
fi
if [ ! -x "$SRC/qtbase/configure" ]; then
	tar -xf "$WORK/$TARBALL" -C "$WORK"
else
	echo "源码已解压且指纹一致，跳过解包"
fi

echo "== 配置 Qt（最小模块集 + 自带第三方库，减少目标机依赖面）=="
SKIP_ARGS=()
KEPT=()
for dir in "$SRC"/qt*; do
	[ -d "$dir" ] || continue
	mod="$(basename "$dir")"
	case " $QT_KEEP_MODULES " in
	*" $mod "*) KEPT+=("$mod"); continue ;;
	esac
	SKIP_ARGS+=(-skip "$mod")
done
if [ ${#KEPT[@]} -eq 0 ]; then
	echo "错误: 白名单 $QT_KEEP_MODULES 在源码树里一个模块都没匹配上"
	exit 1
fi
echo "  保留模块：${KEPT[*]}"
echo "  跳过 $((${#SKIP_ARGS[@]} / 2)) 个模块：$(printf '%s ' "${SKIP_ARGS[@]}" | tr -s ' ')"
cd "$SRC"

# 先拿该版本的 configure -help 校验选项拼写，拼错几秒内报出来，不等 qmake 建完
QT_CONFIGURE_OPTS=(
	-prefix "$QT_PREFIX"
	-release
	-opensource -confirm-license
	-nomake examples -nomake tests
	${SKIP_ARGS[@]+"${SKIP_ARGS[@]}"}
	${QT_STATIC_OPTS[@]+"${QT_STATIC_OPTS[@]}"}
)
HELP="$(./configure -help 2>&1 || true)"
UNKNOWN=()
for opt in "${QT_CONFIGURE_OPTS[@]}"; do
	case "$opt" in
	-qt-*) stem="${opt#-qt-}"
		# 只有"Select used X"这种取值型库选项才接受 -qt-X
		echo "$HELP" | grep -qE "^[[:space:]]*-$stem[[:space:]]*\.+.*(Select used|Use )" \
			|| UNKNOWN+=("$opt（$stem 不是可选内置库的取值型选项）") ;;
	-system-*) stem="${opt#-system-}"
		echo "$HELP" | grep -qE "^[[:space:]]*-$stem[[:space:]]*\.+.+(Select used|Use |system)" \
			|| UNKNOWN+=("$opt（$stem 不接受系统库形式）") ;;
	-no-*) stem="${opt#-no-}"
		echo "$HELP" | grep -qE "^[[:space:]]*(-no-)?-$stem([[:space:].|]|\.\.)" \
			|| UNKNOWN+=("$opt（该版本没有 $stem 选项）") ;;
	-*) stem="${opt#-}"
		echo "$HELP" | grep -qE "^[[:space:]]*-$stem([[:space:].|]|\.\.)" \
			|| UNKNOWN+=("$opt（该版本没有 $stem 选项）") ;;
	esac
done
if [ ${#UNKNOWN[@]} -gt 0 ]; then
	echo "错误: 以下 configure 选项在该 Qt 版本里不存在：${UNKNOWN[*]}"
	echo "用 ./configure -help 查实际拼写（第三方库是取值型，如 -zlib qt）"
	exit 1
fi
echo "configure 选项校验通过（${#QT_CONFIGURE_OPTS[@]} 项）"

# 选项必须显式展开传进去；这里再加两道断言，防止"参数没传但 configure 也成功了"
# 这种静默跑偏（曾经真的发生过：configure 用默认前缀和默认模块集跑完，
# 编了 20 分钟才发现装到 /usr/local/Qt-5.15.2 而不是 $QT_PREFIX）。
./configure "${QT_CONFIGURE_OPTS[@]}" > /tmp/qt-configure.log 2>&1 || {
	tail -40 /tmp/qt-configure.log; exit 1; }

for required in -xcb -system-freetype -fontconfig -qt-harfbuzz -no-opengl -no-egl -no-cups; do
	if ! grep -qF -- "$required" /tmp/qt-configure.log; then
		echo "错误: configure 实际命令行里没有 $required —— 选项没有真正传进去"
		grep -m1 "qtbase/configure -top-level" /tmp/qt-configure.log || true
		exit 1
	fi
done
if ! grep -qF "Qt will be installed into '$QT_PREFIX'" /tmp/qt-configure.log; then
	echo "错误: configure 的安装前缀不是 $QT_PREFIX，说明选项没有真正生效"
	grep -E "Qt will be installed into" /tmp/qt-configure.log || echo "（日志里没有前缀行）"
	exit 1
fi
# 只传了选项不代表特性真的启用：Qt 5.15 还要求 system-freetype 条件成立。
if ! grep -qiE 'Fontconfig[ .]+yes' /tmp/qt-configure.log \
	|| ! grep -qiE 'Using system FreeType[ .]+yes' /tmp/qt-configure.log; then
	echo "错误: Fontconfig/System FreeType 未实际启用，检查 fontconfig-devel/freetype-devel 和 configure 摘要"
	grep -iE 'Fontconfig|FreeType' /tmp/qt-configure.log | tail -8 || true
	exit 1
fi
if grep -qiE "Qt WebEngine|QtWebView" /tmp/qt-configure.log && ! grep -q "webengine" <(echo "${SKIP_ARGS[*]:-}"); then
	echo "提示: 配置摘要仍提到 WebEngine/WebView，检查 -skip 是否生效"
fi
echo "$OPT_HASH" > "$SRC/.svedit-config-hash"
echo "configure 已按预期配置（前缀 $QT_PREFIX，选项指纹 $OPT_HASH）"

if [ "${QT_BUILD_STAGE:-all}" = "preflight" ]; then
	echo "== 预检模式：依赖、源码校验与 configure 均通过，不进入编译 =="
	echo "configure 结果里与图形栈相关的判定："
	grep -iE "^\s*(OpenGL|OpenGLES|EGL|XCB)|using.*xcb|OpenGL" /tmp/qt-configure.log | tail -12 || true
	echo "解压后源码占用: $(du -sh "$SRC" 2>/dev/null | cut -f1)；继续编译预计还需同等量级的磁盘"
	echo "去掉 QT_BUILD_STAGE=preflight 即执行完整编译与打包。"
	exit 0
fi

echo "== 编译并安装 =="
make -j"$JOBS" > /tmp/qt-make.log 2>&1 || { tail -40 /tmp/qt-make.log; exit 1; }
make install > /tmp/qt-install.log 2>&1 || { tail -40 /tmp/qt-install.log; exit 1; }

"$QT_PREFIX/bin/qmake" -query QT_VERSION
"$QT_PREFIX/bin/qmake" -query QT_INSTALL_PLUGINS
# 关掉 OpenGL/EGL 的理由：目标机可能是"只跑 X 转发、没装 mesa"的计算节点，
# 而 GL 用户态与宿主内核 DRM/DRI 驱动强耦合、不能随包携带（见 packaging/README.md“随包范围”）。
# 编辑器全走 QPainter 光栅渲染，不需要 GL。这里把"不再依赖 GL"做成硬检查，
# 而不是等产物拷到目标机上才发现起不来。
if ldd "$QT_PREFIX/plugins/platforms/libqxcb.so" 2>/dev/null | grep -qE "libEGL|libGL"; then
	echo "错误: xcb 平台插件仍依赖 libEGL/libGL —— 无 mesa 的目标机会起不来，检查 -no-opengl/-no-egl 是否生效"
	ldd "$QT_PREFIX/plugins/platforms/libqxcb.so" | grep -E "libEGL|libGL" || true
	exit 1
fi
echo "OK: xcb 平台插件不依赖 libEGL/libGL"

ls "$QT_PREFIX/plugins/platforms" | grep -q libqxcb.so || {
	echo "错误: 未生成 xcb 平台插件，产物在目标机会启动失败"; exit 1; }
echo "Qt ${QT_VERSION} 构建完成，安装于 ${QT_PREFIX}"
