#!/usr/bin/env bash
# Signe streamm.aaxplugin avec PACE wraptool (macOS), iLok branche.
# Usage : sign-aax-mac.sh <compte PACE> <GUID wrap config> ["Developer ID Application: ..."] [chemin du .aaxplugin]
set -euo pipefail
ACCOUNT="${1:?compte PACE}"; WCGUID="${2:?GUID}"; SIGNID="${3:-}"
PLUGIN="${4:-/Library/Application Support/Avid/Audio/Plug-Ins/streamm.aaxplugin}"
WRAPTOOL="/Applications/PACEAntiPiracy/Eden/Fusion/Versions/5/bin/wraptool"
[ -x "$WRAPTOOL" ] || { echo "wraptool introuvable : installer PACE Eden"; exit 1; }
if [ -n "$SIGNID" ]; then
  "$WRAPTOOL" sign --verbose --account "$ACCOUNT" --wcguid "$WCGUID" --signid "$SIGNID" --in "$PLUGIN" --out "$PLUGIN"
else
  "$WRAPTOOL" sign --verbose --account "$ACCOUNT" --wcguid "$WCGUID" --dsig1-compat off --in "$PLUGIN" --out "$PLUGIN"
fi
"$WRAPTOOL" verify --verbose --in "$PLUGIN"
