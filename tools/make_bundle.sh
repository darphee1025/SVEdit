#!/usr/bin/env bash
# 组装可搬运目录包：把产物 + 非基线运行库 + Qt 插件 + 资源收进一个普通用户可直接运行的目录。
#
# 用法：
#   tools/make_bundle.sh --build build --out dist/svedit [--baseline centos7|rocky8|deepin25]
#                        [--qt-plugins <目录>] [--no-gate]
#
# 重要前提（决定包是否真的可用）：
#   - 必须在与目标基线 glibc 相同或更旧的环境里构建。本脚本只做“搬运 + 闭合校验”，
#     不能把在 glibc 2.38 上构建的产物变成 CentOS 7 可用；最后一步的 glibc 闸门会拦下这种包。
#   - 基线白名单只排除 glibc 自身与内核提供的库；libstdc++/libgcc_s 随包携带
#     （GCC 运行时例外允许再分发），因为老系统的 GLIBCXX 版本通常低于新编译器要求。
set -eu

BUILD="build"
OUT=""
BASELINE="deepin25"
QT_PLUGINS=""
RUN_GATE=1

while [ $# -gt 0 ]; do
	case "$1" in
	--build) BUILD="$2"; shift 2 ;;
	--out) OUT="$2"; shift 2 ;;
	--baseline) BASELINE="$2"; shift 2 ;;
	--qt-plugins) QT_PLUGINS="$2"; shift 2 ;;
	--no-gate) RUN_GATE=0; shift ;;
	*) echo "未知参数: $1"; exit 2 ;;
	esac
done

[ -n "$OUT" ] || { echo "必须指定 --out"; exit 2; }
EXE="$BUILD/bin/svedit"
[ -x "$EXE" ] || { echo "找不到可执行文件: $EXE（先构建）"; exit 2; }

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/src"
RES="$ROOT/resources"

command -v ldd >/dev/null || { echo "缺少 ldd"; exit 2; }
command -v patchelf >/dev/null || { echo "缺少 patchelf，无法保证随包库可搬运"; exit 2; }

BIN="$OUT/bin"
LIB="$OUT/lib"
PLUG="$OUT/plugins"
SHARE="$OUT/share/svedit"

rm -rf "$OUT"
mkdir -p "$BIN" "$LIB" "$PLUG" "$SHARE"
OUT_ABS="$(cd "$OUT" && pwd)"
LIB_ABS="$OUT_ABS/lib"

# 1) 可执行文件与资源
cp -a "$EXE" "$BIN/svedit"
cp -a "$BUILD/bin/libpdfium.so" "$BIN/"
GENERATOR="$BUILD/bin/svedit_pinyin_index"
[ -x "$GENERATOR" ] || { echo "找不到拼音索引生成器 $GENERATOR（先完整构建）"; exit 2; }
cp -a "$GENERATOR" "$BIN/svedit_pinyin_index"
if [ -x "$BUILD/bin/svwave-reader" ]; then
	cp -a "$BUILD/bin/svwave-reader" "$BIN/"
fi
chmod 755 "$BIN/svedit" "$BIN/svedit_pinyin_index"
cp -a "$RES/fonts" "$SHARE/fonts"
cp -a "$RES/data" "$SHARE/data"
[ -d "$RES/images" ] && cp -a "$RES/images" "$SHARE/images"
# 方案 A：正式包只带权威 TSV 和离线生成器，不预置约 26.4 MiB 的查询索引。
# 构建期索引仍由 CMake 生成，供开发构建与自动化测试使用；目标机可按权限手工生成。
mkdir -p "$SHARE/icons"
cp -a "$RES/icons/." "$SHARE/icons/"
cp -a "$RES/changelog.txt" "$SHARE/changelog.txt"
mkdir -p "$SHARE/elk"
cp -a "$RES/elk/elk.bundled.js" "$SHARE/elk/elk.bundled.js"
GUIDE_HTML="$BUILD/resources/usage-guide.html"
[ -f "$GUIDE_HTML" ] || { echo "错误: 缺少构建生成的 F1 指南 $GUIDE_HTML（先构建 svedit_usage_guide）"; exit 1; }
cp -a "$GUIDE_HTML" "$SHARE/usage-guide.html"
mkdir -p "$SHARE/licenses"
[ -d "$RES/licenses" ] && cp -a "$RES/licenses/." "$SHARE/licenses/" || true
cp -a "$ROOT/third_party/PATCHES.md" "$SHARE/PATCHES.md" 2>/dev/null || true
# 两个上游许可证都叫 License.txt，必须改名，否则后一个会覆盖前一个（实测过）
[ -f "$ROOT/third_party/scintilla/License.txt" ] \
	&& cp -a "$ROOT/third_party/scintilla/License.txt" "$SHARE/licenses/Scintilla-License.txt" || true
[ -f "$ROOT/third_party/lexilla/License.txt" ] \
	&& cp -a "$ROOT/third_party/lexilla/License.txt" "$SHARE/licenses/Lexilla-License.txt" || true
# 组件清单与离线说明直接放在包根目录，用户拷走就能看到
cp -a "$ROOT/packaging/bundle/LICENSES-INDEX.md" "$SHARE/licenses/INDEX.md" 2>/dev/null || true
cp -a "$ROOT/packaging/bundle/README-离线使用.txt" "$OUT/README-离线使用.txt" 2>/dev/null || true

# 2) Qt 插件（平台插件缺失会导致“无法启动”，是免管理员交付最常见的坑）
if [ -z "$QT_PLUGINS" ]; then
	for qm in qmake6 qmake; do
		if command -v "$qm" >/dev/null; then
			QT_PLUGINS="$("$qm" -query QT_INSTALL_PLUGINS 2>/dev/null || true)"
			[ -n "$QT_PLUGINS" ] && break
		fi
	done
fi
# 插件白名单，不整目录复制：
#  - 平台只带 xcb（vnc 插件链接 QtNetwork/OpenSSL；wayland/eglfs/minimal 与本应用无关）
#  - 图片只带 gif/ico/jpeg（png 已编进 Qt）；主题插件（chameleon/breeze 等）链接网络/桌面栈，
#    应用不需要，Qt 会自动回退到内置 Fusion 样式。
# 自检脚本会拦截任何链接网络栈的随包组件。
if [ -n "$QT_PLUGINS" ] && [ -d "$QT_PLUGINS" ]; then
	mkdir -p "$PLUG/platforms" "$PLUG/imageformats"
	[ -f "$QT_PLUGINS/platforms/libqxcb.so" ] \
		&& cp -a "$QT_PLUGINS/platforms/libqxcb.so" "$PLUG/platforms/" || true
	for img in libqgif.so libqico.so libqjpeg.so; do
		[ -f "$QT_PLUGINS/imageformats/$img" ] \
			&& cp -a "$QT_PLUGINS/imageformats/$img" "$PLUG/imageformats/" || true
	done
	# xcb 平台插件是 Linux 桌面的必需项；缺失直接失败，不做静默降级
	if [ ! -e "$PLUG/platforms/libqxcb.so" ]; then
		echo "错误: 未找到 xcb 平台插件（$QT_PLUGINS/platforms/libqxcb.so）"
		exit 1
	fi
else
	echo "错误: 未能定位 Qt 插件目录，请用 --qt-plugins 指定"
	exit 1
fi

# 3) 递归收集非基线依赖
#
# 例外：只有"与内核 UAPI 或合成器版本强耦合"的库不随包携带，必须由目标系统提供。
# 判据是耦合方式，不是"看起来像系统库"：
#   - GL/EGL/DRM 用户态要和宿主的内核 DRM 与 dri/*.so 驱动配对，包内副本配宿主驱动会
#     出现"包内 libEGL 配宿主 dri/*.so"的错配，轻则 GL 初始化失败，重则启动即崩；
#   - libwayland-* 要和正在运行的合成器配对；
#   - libxkbcommon / libxkbcommon-x11 只是纯协议库，与随包携带的 libX11/libxcb 同级，
#     排除它们会造成"带 libxcb 却不带 libxkbcommon"的自相矛盾切分；而只做 X 转发的
#     计算节点可能根本没装它，产物会连启动都做不到。两个库成对携带，同源同包不会互相错配。
# 免管理员交付允许依赖系统已有的图形栈（它属于"目标系统提供的运行前提"，
# 不是要求用户补装的应用依赖）。
do_not_bundle() {
	case "$(basename "$1")" in
	libGL.so*|libGLX.*|libGLdispatch.*|libOpenGL.*|libEGL*.so*|libGLESv1_CM.so*|libGLESv2.so*|libopenvg.so*|libdrm.so*|libgbm.so*|libgallium*.so*|libOSMesa.so*|libvulkan.so*|libnvidia*.so*|libcuda.so*|libGLX_vendor.so*) return 0 ;;
	libwayland-client.so*|libwayland-cursor.so*|libwayland-egl.so*|libwayland-server.so*) return 0 ;;
	# libsystemd 由宿主提供，它间接依赖 libgcrypt/libgpg-error；把 CentOS 7 的旧
	# libgpg-error 塞进包会在 Rocky 8.10 上劫持宿主 libgcrypt.so.20，报
	# "undefined symbol: gpgrt_lock_lock, version GPG_ERROR_1.0"。
	# 这两个库必须与宿主的 systemd/libcrypt 成对，故整体交给目标系统。
	libgpg-error.so*|libgcrypt.so*) return 0 ;;
	esac
	return 1
}

is_baseline() {
	case "$(basename "$1")" in
	ld-linux*|ld-musl*) return 0 ;;
	libc.so*|libm.so*|libdl.so*|librt.so*|libpthread.so*|libresolv.so*|libnsl.so*|libutil.so*|libanl.so*|libBrokenLocale.so*|libthread_db.so*|libsegfault.so*) return 0 ;;
	vdso|linux-vdso.so*|linux-gate.so*|libsystemd.so*|*/ld-so*) return 0 ;;
	esac
	return 1
}

collect_one() {
	local path="$1"
	[ -n "$path" ] || return 0
	case "$path" in
	"not a dynamic"*) return 0 ;;
	esac
	[ -e "$path" ] || return 0
	is_baseline "$path" && return 0
	if do_not_bundle "$path"; then
		SKIPPED+=("$(basename "$path")")
		return 0
	fi

	local name
	name="$(basename "$path")"
	if [ -e "$LIB/$name" ]; then
		return 0
	fi
	cp -L "$path" "$LIB/$name" || { echo "错误: 无法复制依赖 $path"; exit 1; }
	enqueue "$LIB/$name"
}

QUEUE=()
SKIPPED=()
enqueue() { QUEUE+=("$1"); }

# 起点：主程序 + 所有插件
enqueue "$BIN/svedit"
enqueue "$BIN/svedit_pinyin_index"
find "$PLUG" -name '*.so' -type f -print0 | while read -r -d '' f; do echo "$f"; done > /tmp/svedit_bundle_plugins.$$
while read -r plugin; do enqueue "$plugin"; done < /tmp/svedit_bundle_plugins.$$
rm -f /tmp/svedit_bundle_plugins.$$

# 闭包遍历期间，被拷进包里的插件会丢失原有的 $ORIGIN 相对 rpath（Qt 插件的
# rpath 是 "$ORIGIN/../lib"，换目录后解析不到自己人），直接 ldd 会把
# libQt5XcbQpa 这类同族库判成不存在而漏收。所以遍历时把"依赖原本所在的目录"
# 临时喂给 ldd；最终闭合校验不这么做，保证校验是诚实的。
ORIGIN_DIRS="$( { ldd "$BIN/svedit"; ldd "$BIN/svedit_pinyin_index"; find "$PLUG" -name '*.so' -exec ldd {} +; } 2>/dev/null \
	| awk '$2=="=>" && $3 ~ /^\// {print $3}' | xargs -r -n1 dirname | sort -u | tr '\n' ':')"
WALK_LD="$ORIGIN_DIRS$LIB/"

# 迭代直到闭包稳定（复制进来的库自身还可能依赖别的非基线库）
index=0
while [ $index -lt ${#QUEUE[@]} ]; do
	current="${QUEUE[$index]}"
	index=$((index + 1))
	[ -e "$current" ] || continue
	# awk 取 "=> /path" 的第三列，或直接以 / 开头的依赖行；括号里的地址会被丢掉
	while read -r dep; do
		collect_one "$dep"
	done < <(LD_LIBRARY_PATH="$WALK_LD" ldd "$current" 2>/dev/null | awk '{ if ($2 == "=>") print $3; else if ($1 ~ /^\//) print $1 }')
done

# 4) rpath：让 bin 找 ../lib，插件找 ../lib
patchelf --force-rpath --set-rpath '$ORIGIN/../lib' "$BIN/svedit" "$BIN/svedit_pinyin_index"
find "$PLUG" -name '*.so' -exec patchelf --force-rpath --set-rpath '$ORIGIN/../../lib' {} +
find "$LIB" -name '*.so*' -exec patchelf --force-rpath --set-rpath '$ORIGIN' {} +

# 5) qt.conf：插件路径与资源相对定位
# Prefix 默认是 qt.conf 所在目录（bin）；显式指回包根，避免 Qt 把 LibrariesPath 算成 bin/lib。
cat > "$BIN/qt.conf" <<'CONF'
[Paths]
Prefix = ..
Plugins = plugins
CONF

# 6) 启动入口
cp -a "$ROOT/packaging/bundle/svedit-launcher.sh" "$OUT/svedit"
chmod +x "$OUT/svedit"

# 6.5) 报告故意不随包携带的库（这些必须由目标系统提供）
if [ ${#SKIPPED[@]} -gt 0 ]; then
	printf '故意不随包携带（由目标系统图形栈/基础系统库提供）：%s\n' "$(printf '%s ' "${SKIPPED[@]}" | tr ' ' '\n' | sort -u | tr '\n' ' ')"
fi

# 6.6) 目标机就绪检查脚本随包携带：拷到目标机上由普通用户自己跑，
# 它从包内 ELF 推导宿主依赖，不写死清单，因此 Qt5/Qt6 两种包通用
cp -a "$ROOT/tools/check_target_ready.sh" "$OUT/check_target_ready.sh" 2>/dev/null \
	&& chmod +x "$OUT/check_target_ready.sh" \
	|| echo "提示: 未找到 tools/check_target_ready.sh，包内不含目标机就绪检查"

# 7) 闭包与来源校验：任何未解析依赖或宿主 Qt 都视为打包失败
missing=0
while IFS= read -r -d '' target; do
	unresolved="$(ldd "$target" 2>/dev/null | awk '/not found/')"
	if [ -n "$unresolved" ]; then
		echo "错误: $target 仍有未解析依赖"
		printf '%s\n' "$unresolved"
		missing=1
	fi
done < <(find "$OUT_ABS/bin" "$OUT_ABS/lib" "$OUT_ABS/plugins" -type f \
	\( -name '*.so*' -o -name 'svedit' -o -name 'svedit_pinyin_index' \) -print0)

host_qt="$(while IFS= read -r entry; do
	name="${entry%% => *}"
	resolved="${entry#* => }"
	resolved="$(readlink -f "$resolved")"
	case "$resolved" in
	"$LIB_ABS"/*) ;;
	*) printf '%s => %s\n' "$name" "$resolved" ;;
	esac
done < <({ ldd "$OUT_ABS/bin/svedit"; ldd "$OUT_ABS/bin/svedit_pinyin_index"; \
	find "$PLUG" -name '*.so' -type f -exec ldd {} +; } 2>/dev/null \
	| awk '$1 ~ /^libQt[56]/ && $2 == "=>" && $3 != "not" {print}'))"
if [ -n "$host_qt" ]; then
	echo "错误: 以下 Qt 依赖没有来自随包目录"
	printf '%s\n' "$host_qt"
	missing=1
fi

for runtime in libstdc++.so.6 libgcc_s.so.1; do
	resolved="$(ldd "$OUT_ABS/bin/svedit" | awk -v name="$runtime" '$1 == name && $2 == "=>" {print $3}')"
	resolved="$(readlink -f "$resolved")"
	case "$resolved" in
	"$LIB_ABS"/*) ;;
	*) echo "错误: $runtime 未从随包目录解析（实际: ${resolved:-缺失}）"; missing=1 ;;
	esac
done
[ $missing -eq 0 ] || exit 1

# 8) 基线闸门
if [ $RUN_GATE -eq 1 ]; then
	bash "$ROOT/tools/check_glibc.sh" "$BASELINE" "$BIN/svedit" "$BIN/svedit_pinyin_index"
fi

count_libs=$(find "$LIB" -type f | wc -l)
echo "打包完成: $OUT"
echo "  随包库: $count_libs 个，$(du -sh "$LIB" | cut -f1)"
echo "  总大小: $(du -sh "$OUT" | cut -f1)"
echo "  启动方式: $OUT/svedit（普通用户，无需安装）"
