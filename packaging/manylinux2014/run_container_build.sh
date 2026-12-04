#!/usr/bin/env bash
# 宿主机入口：构建基线镜像（含 Qt5，慢，一次即可），再挂载当前源码跑构建与打包。
#
#   packaging/manylinux2014/run_container_build.sh <官方 Qt 源码包 sha256>
#
# 说明：本机 docker 可用即可，不需要管理员权限；产物写到当前目录的 dist/ 下。
set -eu

QT_SHA256="${1:-}"
QT_VERSION="${QT_VERSION:-5.15.2}"
IMAGE="${IMAGE:-svedit-baseline-c7}"

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"

if [ -z "$QT_SHA256" ]; then
	cat <<MSG
用法: $0 <qt-everywhere-src-${QT_VERSION}.tar.xz 的 sha256>

校验值获取方式（官方发布目录，选与版本匹配的 .sha256 文件内容）：
  curl -s https://download.qt.io/archive/qt/5.15/${QT_VERSION}/single/qt-everywhere-src-${QT_VERSION}.tar.xz.sha256
MSG
	exit 2
fi

command -v docker >/dev/null || { echo "错误: 未找到 docker"; exit 2; }

cd "$REPO_ROOT"

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
	echo "== 构建基线镜像（首次会编译 Qt ${QT_VERSION}，耗时较长）=="
	docker build -f packaging/manylinux2014/Dockerfile \
		--build-arg QT_VERSION="$QT_VERSION" \
		--build-arg QT_SHA256="$QT_SHA256" \
		-t "$IMAGE" .
else
	echo "== 复用已有镜像 $IMAGE（要重建 Qt 层请 docker rmi $IMAGE）=="
fi

echo "== 挂载源码构建应用并打包 =="
SVEDIT_VERSION="${SVEDIT_VERSION:-$(git -C "$REPO_ROOT" describe --tags --abbrev=0 2>/dev/null || echo dev)}"
docker run --rm \
	-v "$REPO_ROOT":/src/svedit \
	-e SRC_DIR=/src/svedit \
	-e SVEDIT_VERSION="$SVEDIT_VERSION" \
	"$IMAGE"

echo
echo "产物: $REPO_ROOT/dist/svedit-centos7"
