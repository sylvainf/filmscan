#!/bin/bash
# Builds a distributable, self-contained FilmScan.app (universal, scanner driver bundled)
# and zips it into dist/FilmScan-<version>-macos-universal.zip at the repository root.
#
#   VERSION=1.2.0 macos/package.sh
set -euo pipefail
cd "$(dirname "$0")/.."

export VERSION="${VERSION:-1.0.0}"
export ARCHS="${ARCHS:-arm64 x86_64}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

PREFIX="$WORK/sane" sh sane/build-sane.sh
SCANIMAGE="$WORK/sane/bin/scanimage" macos/build.sh

mkdir -p dist
ZIP="dist/FilmScan-$VERSION-macos-universal.zip"
rm -f "$ZIP"
ditto -c -k --keepParent macos/FilmScan.app "$ZIP"
echo "Packaged $ZIP"
