#!/usr/bin/env bash
# (task 25) Package the macOS universal build into an UNSIGNED installer .pkg:
#   /Applications/SpectralStretch.app
#   /Library/Audio/Plug-Ins/VST3/SpectralStretch.vst3
#
# No codesign/notarize/productsign step is run (user decision: no signing secrets).
# Both universal slices are verified with lipo before packaging.
#
# Usage: packaging/macos/package.sh [build-dir] [out-dir] [version]
set -euo pipefail

BUILD_DIR="${1:-build}"
OUT_DIR="${2:-dist}"
VERSION="${3:-7.0.0}"

ART_DIR="$BUILD_DIR/SpectralStretch_artefacts/Release"
VST3="$ART_DIR/VST3/SpectralStretch.vst3"
APP="$ART_DIR/Standalone/SpectralStretch.app"
VST3_BIN="$VST3/Contents/MacOS/SpectralStretch"
APP_BIN="$APP/Contents/MacOS/SpectralStretch"

[ -d "$VST3" ] || { echo "error: missing $VST3" >&2; exit 1; }
[ -d "$APP" ]  || { echo "error: missing $APP" >&2; exit 1; }

# Fail loudly if the build is not universal: a single-slice artefact must never be
# published as "universal".
for bin in "$VST3_BIN" "$APP_BIN"; do
    [ -f "$bin" ] || { echo "error: missing $bin" >&2; exit 1; }
    archs="$(lipo -archs "$bin")"
    echo "$bin: $archs"
    case " $archs " in
        *" arm64 "*) ;;
        *) echo "error: $bin has no arm64 slice" >&2; exit 1 ;;
    esac
    case " $archs " in
        *" x86_64 "*) ;;
        *) echo "error: $bin has no x86_64 slice" >&2; exit 1 ;;
    esac
done

mkdir -p "$OUT_DIR"
STAGE="$(mktemp -d)"
PKGROOT="$(mktemp -d)"
trap 'rm -rf "$STAGE" "$PKGROOT"' EXIT

# Installer payload: pkgbuild installs the root's tree relative to --install-location.
mkdir -p "$STAGE/Applications"
mkdir -p "$STAGE/Library/Audio/Plug-Ins/VST3"
ditto "$APP" "$STAGE/Applications/SpectralStretch.app"
ditto "$VST3" "$STAGE/Library/Audio/Plug-Ins/VST3/SpectralStretch.vst3"

COMPONENT="$PKGROOT/SpectralStretch-component.pkg"
pkgbuild \
    --root "$STAGE" \
    --identifier com.customaudio.spectralstretch \
    --version "$VERSION" \
    --install-location / \
    --ownership recommended \
    "$COMPONENT"

OUT="$OUT_DIR/SpectralStretch-$VERSION-macos-universal.pkg"
productbuild --package "$COMPONENT" "$OUT"
echo "created $OUT (unsigned)"
