#!/bin/bash
# Builds FilmScan.app next to this script, as a universal binary (Apple Silicon + Intel).
#
# Environment
#   ARCHS      architectures to build (default: "arm64 x86_64")
#   VERSION    version written to Info.plist (default: 1.0.0)
#   SCANIMAGE  path of a scanimage binary to bundle inside the app (optional).
#              Without it the app uses the one installed by sane/build-sane.sh.
set -euo pipefail
cd "$(dirname "$0")"

ARCHS="${ARCHS:-arm64 x86_64}"
VERSION="${VERSION:-1.0.0}"
APP="FilmScan.app"
BUILD="build"

rm -rf "$APP" "$BUILD"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources" "$BUILD"

SLICES=()
for arch in $ARCHS; do
    swiftc -O -target "$arch-apple-macos13.0" Sources/*.swift -o "$BUILD/FilmScan-$arch"
    SLICES+=("$BUILD/FilmScan-$arch")
done
lipo -create "${SLICES[@]}" -output "$APP/Contents/MacOS/FilmScan"
rm -rf "$BUILD"

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>FilmScan</string>
    <key>CFBundleDisplayName</key><string>FilmScan</string>
    <key>CFBundleIdentifier</key><string>local.filmscan</string>
    <key>CFBundleExecutable</key><string>FilmScan</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$VERSION</string>
    <key>CFBundleVersion</key><string>$VERSION</string>
    <key>LSMinimumSystemVersion</key><string>13.0</string>
    <key>NSHighResolutionCapable</key><true/>
    <key>NSPrincipalClass</key><string>NSApplication</string>
</dict>
</plist>
EOF

if [ -n "${SCANIMAGE:-}" ]; then
    cp "$SCANIMAGE" "$APP/Contents/Resources/scanimage"
    chmod 755 "$APP/Contents/Resources/scanimage"
    codesign --force --sign - "$APP/Contents/Resources/scanimage"
fi

# Ad-hoc signature: enough to run locally, not a Developer ID signature.
codesign --force --sign - "$APP"
echo "Built $(pwd)/$APP ($(lipo -archs "$APP/Contents/MacOS/FilmScan"))"
