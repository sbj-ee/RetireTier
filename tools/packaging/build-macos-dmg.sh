#!/usr/bin/env bash
# Packages a built macOS arm64 RetireTier.app bundle into a verified .dmg.
# Usage: tools/packaging/build-macos-dmg.sh <build_dir> <source_dir> <version> <out_dmg>
set -euo pipefail

if [ "$#" -ne 4 ]; then
  echo "Usage: $0 <build_dir> <source_dir> <version> <out_dmg>" >&2
  exit 2
fi

BUILD_DIR="$1"
SOURCE_DIR="$2"
VERSION="$3"
OUT_DMG="$4"

APP_BUNDLE="${BUILD_DIR}/app/RetireTier.app"
CLI_BIN="${BUILD_DIR}/cli/retiretier-cli"
if [ ! -d "$APP_BUNDLE" ]; then
  echo "error: expected macOS app bundle at $APP_BUNDLE (configure with -DRETIRETIER_MACOS_BUNDLE=ON)" >&2
  exit 1
fi

RESOURCES="${APP_BUNDLE}/Contents/Resources"
MACOS_DIR="${APP_BUNDLE}/Contents/MacOS"
mkdir -p "${RESOURCES}" "${RESOURCES}/data/returns"

# Bundle tax rules and historical return data inside Contents/Resources.
rm -rf "${RESOURCES}/rules"
cp -R "${SOURCE_DIR}/rules" "${RESOURCES}/rules"
cp "${SOURCE_DIR}/data/returns/us-annual.json" "${RESOURCES}/data/returns/"
cp "${SOURCE_DIR}/data/returns/README.md" "${RESOURCES}/data/returns/"

# Include retiretier-cli alongside the desktop binary for convenience.
if [ -f "$CLI_BIN" ]; then
  cp "$CLI_BIN" "${MACOS_DIR}/retiretier-cli"
fi

# Generate retiretier.icns from app/retiretier.svg when iconutil + sips are available.
if command -v iconutil >/dev/null 2>&1 && command -v sips >/dev/null 2>&1; then
  ICONSET_TMP="$(mktemp -d)"
  ICONSET="${ICONSET_TMP}/retiretier.iconset"
  mkdir -p "${ICONSET}"
  BASE_PNG="${ICONSET_TMP}/base.png"
  if command -v rsvg-convert >/dev/null 2>&1; then
    rsvg-convert -w 1024 -h 1024 "${SOURCE_DIR}/app/retiretier.svg" -o "${BASE_PNG}"
  elif command -v qlmanage >/dev/null 2>&1; then
    qlmanage -t -s 1024 -o "${ICONSET_TMP}" "${SOURCE_DIR}/app/retiretier.svg" >/dev/null 2>&1 || true
    if [ -f "${ICONSET_TMP}/retiretier.svg.png" ]; then
      mv "${ICONSET_TMP}/retiretier.svg.png" "${BASE_PNG}"
    fi
  fi
  if [ -f "${BASE_PNG}" ]; then
    for sz in 16 32 128 256 512; do
      sips -z "${sz}" "${sz}" "${BASE_PNG}" --out "${ICONSET}/icon_${sz}x${sz}.png" >/dev/null
      sz2=$((sz * 2))
      sips -z "${sz2}" "${sz2}" "${BASE_PNG}" --out "${ICONSET}/icon_${sz}x${sz}@2x.png" >/dev/null
    done
    iconutil -c icns "${ICONSET}" -o "${RESOURCES}/retiretier.icns"
  fi
  rm -rf "${ICONSET_TMP}"
fi

# Deploy Qt frameworks and plugins into the bundle.
if command -v macdeployqt >/dev/null 2>&1; then
  macdeployqt "${APP_BUNDLE}" -always-overwrite
elif [ -x "$(brew --prefix qt)/bin/macdeployqt" ]; then
  "$(brew --prefix qt)/bin/macdeployqt" "${APP_BUNDLE}" -always-overwrite
else
  echo "error: macdeployqt not found" >&2
  exit 1
fi

# Ad-hoc sign the bundle so macOS Gatekeeper / codesign verification succeeds cleanly.
codesign --force --deep --sign - "${APP_BUNDLE}"
codesign --verify --deep --strict --verbose=2 "${APP_BUNDLE}"

# Assemble Drag-and-Drop staging directory with Applications symlink.
STAGE="$(mktemp -d)"
trap 'rm -rf "${STAGE}"' EXIT
cp -R "${APP_BUNDLE}" "${STAGE}/RetireTier.app"
ln -s /Applications "${STAGE}/Applications"

rm -f "${OUT_DMG}"
hdiutil create   -volname "RetireTier ${VERSION}"   -srcfolder "${STAGE}"   -ov   -format UDZO   "${OUT_DMG}"

# Verify mounted .dmg contents.
MNT="$(mktemp -d)"
hdiutil attach -nobrowse -readonly -mountpoint "${MNT}" "${OUT_DMG}"
trap 'hdiutil detach "${MNT}" -quiet || true; rm -rf "${MNT}" "${STAGE}"' EXIT
test -d "${MNT}/RetireTier.app"
test -f "${MNT}/RetireTier.app/Contents/Resources/rules/us-federal/2026.json"
codesign --verify --deep --strict "${MNT}/RetireTier.app"
echo "Verified macOS .dmg: ${OUT_DMG}"
