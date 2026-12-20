#!/bin/bash
# Build a drag-to-install image from the signed application.
set -euo pipefail
cd "$(dirname "$0")/../.."
version=${SVEDIT_VERSION:?Set SVEDIT_VERSION}
out=${OUTPUT_DIR:-dist/$version}
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
ditto "$out/SVEdit.app" "$stage/SVEdit.app"
codesign --verify --deep --strict "$stage/SVEdit.app"
ln -s /Applications "$stage/Applications"
hdiutil create -volname "SVEdit $version" -srcfolder "$stage" -format UDZO "$out/SVEdit-$version-macOS-arm64.dmg"
