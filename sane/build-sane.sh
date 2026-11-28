#!/bin/sh
# Builds SANE 1.4.0 with the patched pieusb driver (Reflecta ProScan 7200, firmware 1.70)
# into ~/.local/sane-pieusb, where FilmScan looks for it first.
#
# Prerequisites
#   Debian/Ubuntu: sudo apt install build-essential pkg-config libusb-1.0-0-dev curl patch
#   macOS:         xcode-select --install && brew install libusb
#
# Override the install location with PREFIX=/some/dir sh build-sane.sh
set -eu

VERSION=1.4.0
URL="https://gitlab.com/-/project/429008/uploads/843c156420e211859e974f78f64c3ea3/sane-backends-$VERSION.tar.gz"
SHA256=f99205c903dfe2fb8990f0c531232c9a00ec9c2c66ac7cb0ce50b4af9f407a72
PREFIX="${PREFIX:-$HOME/.local/sane-pieusb}"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

cd "$WORK"
curl -fsSL -o sane.tar.gz "$URL"
if command -v sha256sum >/dev/null 2>&1; then
    echo "$SHA256  sane.tar.gz" | sha256sum -c -
else
    echo "$SHA256  sane.tar.gz" | shasum -a 256 -c -
fi
tar xzf sane.tar.gz
cd "sane-backends-$VERSION"
patch -p1 < "$HERE/pieusb-proscan7200.patch"

# Without pkg-config (typical on macOS), point configure at Homebrew's libusb.
if ! command -v pkg-config >/dev/null 2>&1 && command -v brew >/dev/null 2>&1; then
    LIBUSB_PREFIX="$(brew --prefix libusb)"
    export USB_CFLAGS="-I$LIBUSB_PREFIX/include/libusb-1.0"
    export USB_LIBS="-L$LIBUSB_PREFIX/lib -lusb-1.0"
fi

BACKENDS=pieusb ./configure --prefix="$PREFIX" --disable-locking --disable-nls \
    --without-gphoto2 --without-snmp --without-avahi --without-poppler-glib
if ! grep -q '^#define HAVE_LIBUSB 1' include/sane/config.h; then
    echo "error: SANE was built without USB support (libusb not found)" >&2
    exit 1
fi
make -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
make install
echo
echo "Patched SANE installed in $PREFIX"
"$PREFIX/bin/scanimage" -L || true
