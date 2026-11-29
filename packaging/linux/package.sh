#!/usr/bin/env bash
# (task 25) Package the Linux build from the CMake artefacts tree: a tarball containing the
# VST3 bundle and the Standalone executable. No signing is involved on Linux.
#
# Usage: packaging/linux/package.sh [build-dir] [out-dir] [version]
set -euo pipefail

BUILD_DIR="${1:-build}"
OUT_DIR="${2:-dist}"
VERSION="${3:-7.0.0}"

# Single-config generators put artefacts under <config>/; CMakeLists defaults to Release.
ART_DIR="$BUILD_DIR/SpectralStretch_artefacts/Release"
if [ ! -d "$ART_DIR" ]; then
    # Multi-config (e.g. Ninja Multi-Config) may have written Release/ anyway; if the
    # directory is missing, fail with the path we looked at instead of packing nothing.
    echo "error: artefacts not found: $ART_DIR" >&2
    exit 1
fi

VST3="$ART_DIR/VST3/SpectralStretch.vst3"
STANDALONE="$ART_DIR/Standalone/SpectralStretch"
[ -d "$VST3" ] || { echo "error: missing $VST3" >&2; exit 1; }
[ -x "$STANDALONE" ] || { echo "error: missing $STANDALONE" >&2; exit 1; }

mkdir -p "$OUT_DIR"
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

cp -a "$VST3" "$STAGE/"
cp -a "$STANDALONE" "$STAGE/"

OUT="$OUT_DIR/SpectralStretch-$VERSION-linux-x86_64.tar.gz"
rm -f "$OUT"
tar -C "$STAGE" -czf "$OUT" .
echo "created $OUT"
