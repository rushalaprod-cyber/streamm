#!/usr/bin/env bash
# Builds streamm-<version>-macos.pkg from the staged artefacts.
# Usage: build_pkg.sh <stage dir> <version> <output dir>
#   stage dir contains: VST3/streamm.vst3  AU/streamm.component  AAX/streamm.aaxplugin (optional)
#                       streamm Engine.app  driver/streamm Audio.driver  docs/
set -euo pipefail
STAGE="${1:?}"; VERSION="${2:?}"; OUT="${3:?}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(mktemp -d)/root"

mkdir -p "$ROOT/Library/Audio/Plug-Ins/VST3" "$ROOT/Library/Audio/Plug-Ins/Components" \
         "$ROOT/Library/Audio/Plug-Ins/HAL" "$ROOT/Applications" \
         "$ROOT/Library/Application Support/streamm"
cp -R "$STAGE/VST3/streamm.vst3" "$ROOT/Library/Audio/Plug-Ins/VST3/"
cp -R "$STAGE/AU/streamm.component" "$ROOT/Library/Audio/Plug-Ins/Components/"
if [ -d "$STAGE/AAX/streamm.aaxplugin" ]; then
  mkdir -p "$ROOT/Library/Application Support/Avid/Audio/Plug-Ins"
  cp -R "$STAGE/AAX/streamm.aaxplugin" "$ROOT/Library/Application Support/Avid/Audio/Plug-Ins/"
fi
cp -R "$STAGE/streamm Engine.app" "$ROOT/Applications/"
cp -R "$STAGE/driver/streamm Audio.driver" "$ROOT/Library/Audio/Plug-Ins/HAL/"
cp -R "$STAGE/docs" "$ROOT/Library/Application Support/streamm/" 2>/dev/null || true
cp "$STAGE/driver/"BlackHole-*.txt "$ROOT/Library/Application Support/streamm/" 2>/dev/null || true

chmod 755 "$HERE/scripts/postinstall" "$HERE/scripts/preinstall"
mkdir -p "$OUT"
pkgbuild --root "$ROOT" --scripts "$HERE/scripts" --identifier com.rush.streamm.pkg \
         --version "$VERSION" --install-location / "$OUT/streamm-$VERSION-macos.pkg"
ls -la "$OUT"
