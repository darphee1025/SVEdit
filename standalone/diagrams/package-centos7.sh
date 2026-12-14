#!/usr/bin/env bash
# Run in the same baseline container as the main bundle. Reuse its checked Qt/X11 runtime.
set -euo pipefail
build=${1:?standalone build directory}
base=${2:?svedit-centos7 bundle directory}
out=${3:?new output directory}
mkdir -p "$out/bin" "$out/share/svedit"
cp -a "$base/lib" "$base/plugins" "$out/"
cp -a "$base/share/svedit/"{fonts,licenses} "$out/share/svedit/"
cp "$base/bin/qt.conf" "$out/bin/"
cp LICENSE standalone/diagrams/README.md "$out/"
if [[ ! -e "$out/lib/libQt5Xml.so.5" ]]; then
    cp -L /opt/qt5/lib/libQt5Xml.so.5 "$out/lib/"
    patchelf --force-rpath --set-rpath '$ORIGIN' "$out/lib/libQt5Xml.so.5"
fi
for app in WaveEditor DrawioViewer; do
    cp "$build/$app" "$out/bin/"
    patchelf --force-rpath --set-rpath '$ORIGIN/../lib' "$out/bin/$app"
    sed "s@bin/svedit\"@bin/$app\"@" "$base/svedit" > "$out/$app"
    chmod +x "$out/$app"
    bash tools/check_glibc.sh centos7 "$out/bin/$app"
    deps=$(ldd "$out/bin/$app")
    if grep -Eq 'not found|libQt5.*=> /(usr|opt)/' <<< "$deps"; then echo "$deps"; exit 1; fi
done
temp=$(mktemp -d)
# The portable distribution ships XCB. Supply the test plugin for this smoke test only.
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORM_PLUGIN_PATH=/opt/qt5/plugins/platforms
"$out/WaveEditor" --demo --export "$temp/test.drawio"
"$out/DrawioViewer" "$temp/test.drawio" --export "$temp/test.png"
test -s "$temp/test.png"
