#!/usr/bin/env bash
# Builds the "streamm Audio" CoreAudio virtual device: BlackHole v0.7.2 (Existential Audio, GPL-3.0) compiled
# unchanged, renamed with its documented build constants. Universal binary (Apple Silicon + Intel).
# Usage: build_driver.sh <output dir>
set -euo pipefail

OUT="${1:?dossier de sortie}"
TAG="v0.7.2"
WORK="$(mktemp -d)"
git clone --depth 1 --branch "$TAG" https://github.com/ExistentialAudio/BlackHole.git "$WORK/BlackHole"
cd "$WORK/BlackHole"

bundleID="com.rush.streamm.audio"
# names with spaces cannot go through GCC_PREPROCESSOR_DEFINITIONS: they are defined at the top of the source
# (BlackHole reads them with #ifndef, the rest of the driver is untouched)
{ printf '#define kDriver_Name "streamm"\n#define kDevice_Name "streamm Audio"\n#define kDevice2_Name "streamm Audio 2"\n';
  printf '#define kPlugIn_BundleID "%s"\n#define kNumber_Of_Channels 2\n' "$bundleID";
  cat BlackHole/BlackHole.c; } > BlackHole/BlackHole.c.new && mv BlackHole/BlackHole.c.new BlackHole/BlackHole.c
xcodebuild \
  -project BlackHole.xcodeproj \
  -configuration Release \
  -target BlackHole CONFIGURATION_BUILD_DIR=build \
  ARCHS="arm64 x86_64" ONLY_ACTIVE_ARCH=NO \
  MACOSX_DEPLOYMENT_TARGET=11.0 \
  CODE_SIGN_IDENTITY="-" CODE_SIGN_STYLE=Manual DEVELOPMENT_TEAM="" \
  PRODUCT_BUNDLE_IDENTIFIER=$bundleID

# unique factory UUID so it never collides with a real BlackHole installed next to it
uuid=$(uuidgen)
plist=build/BlackHole.driver/Contents/Info.plist
awk '{sub(/e395c745-4eea-4d94-bb92-46224221047c/,"'$uuid'")}1' "$plist" > Temp.plist && mv Temp.plist "$plist"

mkdir -p "$OUT"
rm -rf "$OUT/streamm Audio.driver"
mv build/BlackHole.driver "$OUT/streamm Audio.driver"
codesign --force --deep --sign - "$OUT/streamm Audio.driver"
lipo -info "$OUT/streamm Audio.driver/Contents/MacOS/"* || true
cp LICENSE "$OUT/BlackHole-LICENSE.txt"
echo "BlackHole $TAG ($(git rev-parse HEAD)) : https://github.com/ExistentialAudio/BlackHole" > "$OUT/BlackHole-SOURCE.txt"
