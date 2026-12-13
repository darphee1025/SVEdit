#!/bin/sh
# 重新生成 libghostty-vt 静态库（需要 Zig 0.17.x）。用法：
#   ZIG=/path/to/zig ./rebuild.sh
# 版本与哈希见同目录 README.md。
set -eu

VERSION=1.0.1
ROOT=$(cd "$(dirname "$0")" && pwd)
ZIG=${ZIG:?需要设置 ZIG=/path/to/zig（0.17.x）}
target=x86_64-linux-gnu.2.17
if [ "$(uname -s)" = Darwin ]; then
    target=native
    ROOT="$ROOT/../../build-ghostty-macos"
    mkdir -p "$ROOT"
fi
WORK=$(mktemp -d)
WORK=$(cd "$WORK" && pwd -P)
trap 'rm -rf "$WORK"' EXIT

SRC_SHA=333dfce97641ef9b536bb9e08907ad86abaaada50e8f7417b70d9284adef37aa
DEPS_SHA=91a4e10960a52bf5bf4b15aa2a2cddaff8a89d6cd903d3055bda4fd17de3356d
BASE=https://release.files.ghostty.org/libghostty-vt/$VERSION

fetch() {
    file=$1
    sum=$2
    curl -fsSL --retry 3 -o "$WORK/$file" "$BASE/$file"
    echo "$sum  $WORK/$file" | sha256sum -c -
}

fetch "libghostty-vt-$VERSION.tar.gz" "$SRC_SHA"
fetch "libghostty-vt-$VERSION-deps.tar.gz" "$DEPS_SHA"

tar -C "$WORK" -xzf "$WORK/libghostty-vt-$VERSION.tar.gz"
tar -C "$WORK" -xzf "$WORK/libghostty-vt-$VERSION-deps.tar.gz"

(
    cd "$WORK/libghostty-vt-$VERSION"
    "$ZIG" build \
        --prefix "$WORK/install" \
        --system "$WORK/libghostty-vt-$VERSION-deps" \
        -Doptimize=ReleaseFast -Dcpu=baseline -Dstrip=true \
        -Dtarget="$target"
)

mkdir -p "$ROOT/include" "$ROOT/lib"
cp -r "$WORK/install/include/ghostty" "$ROOT/include/"
cp "$WORK/install/lib/libghostty-vt.a" "$ROOT/lib/"
cp "$WORK/libghostty-vt-$VERSION/LICENSE" "$ROOT/LICENSE"
echo "done: $ROOT/lib/libghostty-vt.a"
sha256sum "$ROOT/lib/libghostty-vt.a"