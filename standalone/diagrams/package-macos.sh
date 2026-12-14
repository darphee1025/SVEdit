#!/usr/bin/env bash
# Run from repository root, using an empty output directory.
set -euo pipefail
build=${1:?standalone build directory}
dest=${2:?new output directory}
qt=${QT_PREFIX:-$(brew --prefix qtbase)}
mkdir "$dest"
for app in WaveEditor DrawioViewer; do
    ditto "$build/$app.app" "$dest/$app.app"
    "$qt/bin/macdeployqt" "$dest/$app.app" -no-strip -always-overwrite
    codesign --force --deep --sign - "$dest/$app.app"
    codesign --verify --deep --strict "$dest/$app.app"
done
cp LICENSE standalone/diagrams/README.md resources/licenses/Qt-*.txt "$dest/"
