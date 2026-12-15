#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
qt=${QT_PREFIX:-$(brew --prefix qtbase)}
build=${BUILD_DIR:-build-macos}
if [[ ! -f build-ghostty-macos/lib/libghostty-vt.a ]]; then
    ZIG="${ZIG:-zig}" sh third_party/libghostty-vt/rebuild.sh
fi
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSVEDIT_QT_MAJOR=6 -DCMAKE_PREFIX_PATH="$qt" \
    -DSVEDIT_VERSION_OVERRIDE="${SVEDIT_VERSION:-}"
cmake --build "$build" --target svedit -j8

out=${OUTPUT_DIR:-dist}
mkdir -p "$out"
stage=$(mktemp -d "$build/mac.XXXXXX")
app="$stage/SVEdit.app"
ditto "$build/bin/SVEdit.app" "$app"
res="$app/Contents/Resources"
ditto resources "$res"
cp "$build/resources/data/pinyin_full.index" "$res/data/"
cp "$build/resources/usage-guide.html" "$res/"
# ICNS 支持直接嵌入 PNG，复用仓库已有各尺寸图标。
/usr/bin/perl -e '
    my $body = "";
    for my $pair (qw(icp4:16 icp5:32 icp6:64 ic07:128 ic08:256 ic09:512)) {
        my ($type,$size) = split /:/, $pair;
        open my $file, "<:raw", "resources/icons/svedit-$size.png" or die $!;
        local $/;
        my $png = <$file>;
        $body .= pack("a4N", $type, 8 + length($png)) . $png;
    }
    print pack("a4N", "icns", 8 + length($body)), $body;
' > "$res/SVEdit.icns"
plutil -insert CFBundleDocumentTypes -json '[{"CFBundleTypeName":"HDL source","CFBundleTypeRole":"Editor","LSHandlerRank":"Alternate","CFBundleTypeExtensions":["v","vh","sv","svh"]},{"CFBundleTypeName":"PDF and images","CFBundleTypeRole":"Viewer","LSHandlerRank":"Alternate","CFBundleTypeExtensions":["pdf","png","svg","xlsx","csv","md","markdown","drawio","wavejson","wavedrom","vcd","fst"]}]' "$app/Contents/Info.plist"
if [[ ${SVEDIT_VERSION:-} =~ ^v([0-9]+[.][0-9]+)$ ]]; then
    version=${BASH_REMATCH[1]}
    plutil -replace CFBundleVersion -string "$version" "$app/Contents/Info.plist"
    plutil -replace CFBundleShortVersionString -string "$version" "$app/Contents/Info.plist"
fi
"$qt/bin/macdeployqt" "$app" -no-strip -always-overwrite
test -f "$app/Contents/Frameworks/libpdfium.dylib"
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
if [[ -e "$out/SVEdit.app" ]]; then
    mv "$out/SVEdit.app" "$stage/previous.app"
fi
mv "$app" "$out/SVEdit.app"
echo "Built $out/SVEdit.app"
