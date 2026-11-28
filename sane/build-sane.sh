#!/bin/sh
# Builds a self-contained `scanimage` with the patched pieusb driver (Reflecta ProScan 7200,
# firmware 1.70) and installs it as $PREFIX/bin/scanimage.
#
# The pieusb backend is linked statically into the binary, so it needs no SANE installation,
# no configuration files and can be moved or bundled freely.
#
# Prerequisites
#   Debian/Ubuntu: sudo apt install build-essential pkg-config libusb-1.0-0-dev curl patch
#   macOS:         xcode-select --install
#
# Environment
#   PREFIX   install location (default: ~/.local/sane-pieusb)
#   ARCHS    macOS only: architectures to build, e.g. "arm64 x86_64" for a universal binary
#            (default: the machine's own architecture)
set -eu

SANE_VERSION=1.4.0
SANE_URL="https://gitlab.com/-/project/429008/uploads/843c156420e211859e974f78f64c3ea3/sane-backends-$SANE_VERSION.tar.gz"
SANE_SHA256=f99205c903dfe2fb8990f0c531232c9a00ec9c2c66ac7cb0ce50b4af9f407a72
# libusb is only built from source on macOS, where it is linked statically.
LIBUSB_VERSION=1.0.27
LIBUSB_URL="https://github.com/libusb/libusb/releases/download/v$LIBUSB_VERSION/libusb-$LIBUSB_VERSION.tar.bz2"
LIBUSB_SHA256=ffaa41d741a8a3bee244ac8e54a72ea05bf2879663c098c82fc5757853441575

PREFIX="${PREFIX:-$HOME/.local/sane-pieusb}"
HERE="$(cd "$(dirname "$0")" && pwd)"
OS="$(uname -s)"
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

fetch() { # url sha256 output
    curl -fsSL -o "$3" "$1"
    if command -v sha256sum >/dev/null 2>&1; then
        echo "$2  $3" | sha256sum -c - >/dev/null
    else
        echo "$2  $3" | shasum -a 256 -c - >/dev/null
    fi
}

# Builds scanimage in a fresh source tree. Extra configure arguments are passed through;
# compiler flags come from the environment.
build_sane() { # build-dir [configure args...]
    dir="$1"
    shift
    mkdir -p "$dir"
    tar xzf "$WORK/sane.tar.gz" -C "$dir" --strip-components 1
    (
        cd "$dir"
        patch -s -p1 < "$HERE/pieusb-proscan7200.patch"
        # SANE's preload table mixes function pointer types, which recent compilers reject.
        CFLAGS="${CFLAGS:--O2} -Wno-error=incompatible-pointer-types" \
        # Optional image libraries are switched off: FilmScan only needs PNM output, and the
        # binary must not depend on whatever happens to be installed on the build machine.
        BACKENDS="pieusb" PRELOADABLE_BACKENDS="pieusb" ./configure --quiet \
            --disable-shared --enable-static --disable-locking --disable-nls \
            --without-gphoto2 --without-snmp --without-avahi --without-poppler-glib \
            --without-libcurl --without-v4l --without-systemd --without-usb-record-replay \
            ac_cv_lib_jpeg_jpeg_start_decompress=no ac_cv_lib_png_png_init_io=no \
            ac_cv_lib_tiff_TIFFFdOpen=no ac_cv_header_png_h=no ac_cv_header_tiffio_h=no \
            "$@" >/dev/null
        if ! grep -q '^#define HAVE_LIBUSB 1' include/sane/config.h; then
            echo "error: SANE was configured without USB support (libusb not found)" >&2
            exit 1
        fi
        # Build only what scanimage needs. The rest of the tree (docs, tools) runs helper
        # programs built for the target architecture, which breaks cross-compilation.
        for sub in include lib sanei backend; do
            make -s -C "$sub" -j"$JOBS" >/dev/null
        done
        make -s -C frontend -j"$JOBS" scanimage >/dev/null
    )
}

cd "$WORK"
echo "Downloading SANE $SANE_VERSION"
fetch "$SANE_URL" "$SANE_SHA256" sane.tar.gz
mkdir -p "$PREFIX/bin"

if [ "$OS" = Darwin ]; then
    ARCHS="${ARCHS:-$(uname -m)}"
    export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-13.0}"
    echo "Downloading libusb $LIBUSB_VERSION"
    fetch "$LIBUSB_URL" "$LIBUSB_SHA256" libusb.tar.bz2
    SLICES=""
    for arch in $ARCHS; do
        echo "Building for $arch"
        case "$arch" in
            arm64) triple=aarch64-apple-darwin ;;
            x86_64) triple=x86_64-apple-darwin ;;
            *) echo "error: unsupported architecture $arch" >&2; exit 1 ;;
        esac
        # Always pass --host: configure then cross-compiles and never has to run its test
        # programs, which keeps the build independent of Rosetta.
        usb="$WORK/usb-$arch"
        mkdir -p "$WORK/libusb-$arch"
        tar xjf libusb.tar.bz2 -C "$WORK/libusb-$arch" --strip-components 1
        (
            cd "$WORK/libusb-$arch"
            CFLAGS="-arch $arch -O2" ./configure --quiet --host="$triple" --prefix="$usb" \
                --disable-shared --enable-static >/dev/null
            make -s -j"$JOBS" install >/dev/null
        )
        CFLAGS="-arch $arch -O2" CXXFLAGS="-arch $arch -O2" LDFLAGS="-arch $arch" \
        USB_CFLAGS="-I$usb/include/libusb-1.0" \
        USB_LIBS="-L$usb/lib -lusb-1.0 -framework IOKit -framework CoreFoundation -framework Security" \
            build_sane "$WORK/sane-$arch" --host="$triple"
        SLICES="$SLICES $WORK/sane-$arch/frontend/scanimage"
    done
    # shellcheck disable=SC2086
    lipo -create $SLICES -output "$PREFIX/bin/scanimage"
    codesign --force --sign - "$PREFIX/bin/scanimage" 2>/dev/null || true
else
    echo "Building"
    build_sane "$WORK/sane"
    cp "$WORK/sane/frontend/scanimage" "$PREFIX/bin/scanimage"
    strip "$PREFIX/bin/scanimage" 2>/dev/null || true
fi

echo
echo "Installed $PREFIX/bin/scanimage"
"$PREFIX/bin/scanimage" -L || true
