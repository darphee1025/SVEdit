#!/usr/bin/env bash
# Qt5 构建预检：只跑"依赖安装 + 源码校验 + configure"，不编译。
# 目的是用几分钟暴露失败模式（EOL 源、缺 -devel 包、configure 选项不认），
# 而不是等几十分钟编译到一半才发现。
#
#   packaging/manylinux2014/preflight_qt5.sh
#   QT_SHA256=<官方校验值> packaging/manylinux2014/preflight_qt5.sh
#
# 源码包缓存在 build/qt-cache/，重复执行不重新下载。
set -eu

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
IMAGE="${IMAGE:-quay.io/pypa/manylinux2014_x86_64:latest}"
QT_VERSION="${QT_VERSION:-5.15.2}"
CACHE="$REPO_ROOT/build/qt-cache"

if [ -z "${QT_SHA256:-}" ]; then
	echo "未提供 QT_SHA256，尝试从官方取 ${QT_VERSION} 的校验值…"
	QT_SHA256="$(curl -fsSL --max-time 60 \
		"https://download.qt.io/archive/qt/5.15/${QT_VERSION}/single/qt-everywhere-src-${QT_VERSION}.tar.xz.sha256" \
		| awk '{print $1}')" || {
		echo "错误: 取不到校验值。手工取一次后这样跑："
		echo "  QT_SHA256=<值> $0"
		exit 2
	}
fi
echo "使用校验值 $QT_SHA256"

mkdir -p "$CACHE"
docker image inspect "$IMAGE" >/dev/null 2>&1 || docker pull "$IMAGE"

docker run --rm \
	-v "$REPO_ROOT:/src:ro" \
	-v "$CACHE:/usr/local/src/qt-build" \
	-e QT_VERSION="$QT_VERSION" \
	-e QT_SHA256="$QT_SHA256" \
	-e QT_BUILD_STAGE=preflight \
	"$IMAGE" bash /src/packaging/manylinux2014/build_qt5.sh
