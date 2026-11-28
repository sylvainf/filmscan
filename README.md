# FilmScan

A small film-scanning application for the **Reflecta ProScan 7200** (also sold as
Pacific Image PrimeFilm 7200), built on [SANE](http://www.sane-project.org/).

Pick the scanner, make a preview, drag a crop frame, scan. Negatives are converted to
positives on the way.

![FilmScan on Linux](docs/screenshot-linux.png)

## Features

- Preview scan, mouse-drawn crop, final scan from 300 to 3600 dpi
- Colour negatives (orange mask removed per channel in the density domain),
  black-and-white negatives, and slides
- One-click automatic enhancement: brightness, contrast, colour balance
- Manual brightness, contrast, black point, white point, temperature, tint, rotation, mirror
- Output as 8- or 16-bit TIFF or PNG, or JPEG, with automatic file numbering

The interface is in French.

## Download

Ready-to-use builds are attached to the
[releases](../../releases). They include the patched scanner driver, so nothing else has to
be installed.

- **macOS 13+** (Apple Silicon and Intel): `FilmScan-<version>-macos-universal.zip`.
  The application is not signed with an Apple Developer ID. On first launch, right-click it
  and choose *Open*, or run `xattr -dr com.apple.quarantine FilmScan.app`.
- **Ubuntu 24.04** (amd64, arm64): `filmscan_<version>_<arch>.deb`, installed with
  `sudo apt install ./filmscan_*.deb`. Replug the scanner afterwards so the access rule
  applies.

The rest of this document explains how to build from source.

## Two front ends, one behaviour

| Directory | Toolkit | Platforms |
|-----------|---------|-----------|
| `macos/`  | Swift / SwiftUI, no dependencies | macOS 13+, Apple Silicon and Intel |
| `qt/`     | C++17 / Qt 6 | Linux (should also build on macOS, untested) |

Both drive the scanner through SANE's `scanimage` command and share the same image
pipeline; they produce identical output from the same raw scan.

## 1. Build the scanner driver

SANE 1.4.0's `pieusb` backend fails on the ProScan 7200 with firmware 1.70: every scan stops
at `sane_start` with *Error during device I/O*. The backend sends the "write gain/offset"
command (`0xDC`) with a 29-byte payload, and the scanner rejects it with sense code `0x1A`
(parameter list length error). It accepts 23 bytes, which covers every field the backend
fills in. A freshly powered scanner also reports zero exposure times, which the patch
replaces with the minimum exposure the scanner advertises.

`sane/pieusb-proscan7200.patch` contains both changes. The script below downloads SANE 1.4.0,
verifies its checksum, applies the patch and installs a self-contained `scanimage` as
`~/.local/sane-pieusb/bin/scanimage`. The driver is linked into the binary: it needs no SANE
installation or configuration file, and does not touch any system-wide SANE.

```sh
# Debian / Ubuntu
sudo apt install build-essential pkg-config libusb-1.0-0-dev curl patch
# macOS
xcode-select --install

sh sane/build-sane.sh
```

On macOS, `ARCHS="arm64 x86_64" sh sane/build-sane.sh` produces a universal binary.

On Linux, allow access to the scanner without root, then replug it:

```sh
sudo cp qt/linux/60-filmscan-pieusb.rules /etc/udev/rules.d/
sudo udevadm control --reload
```

## 2. Build the application

### macOS

```sh
macos/build.sh
open macos/FilmScan.app
```

The result is a universal binary (Apple Silicon and Intel); set `ARCHS=arm64` or
`ARCHS=x86_64` to build a single architecture.

### Linux

```sh
sudo apt install build-essential cmake qt6-base-dev qt6-image-formats-plugins libgl1-mesa-dev
cmake -S qt -B build
cmake --build build -j
./build/filmscan
```

`qt6-image-formats-plugins` provides TIFF output. `sudo cmake --install build` is optional.

## Packaging and releases

```sh
# macOS: universal app with the driver bundled, zipped into dist/
VERSION=1.2.0 macos/package.sh

# Linux: .deb with the driver bundled
PREFIX="$PWD/sane-out" sh sane/build-sane.sh
cmake -S qt -B build -DFILMSCAN_VERSION=1.2.0 \
      -DFILMSCAN_BUNDLED_SCANIMAGE="$PWD/sane-out/bin/scanimage"
cmake --build build -j && (cd build && cpack)
```

The GitHub Actions workflow in `.github/workflows/build.yml` runs both on every push.
Pushing a tag of the form `v1.2.0` also publishes the packages as a GitHub release.

## Finding `scanimage`

Both front ends look for `scanimage` in this order:

1. the `FILMSCAN_SCANIMAGE` environment variable
2. a saved setting (macOS: `defaults write local.filmscan scanimagePath /path/to/scanimage`)
3. the copy shipped with the application (inside the `.app`, or `/usr/libexec/filmscan`)
4. `~/.local/sane-pieusb/bin/scanimage`, the patched build from step 1
5. the system `scanimage`

## Command-line conversion

Both binaries can convert an existing raw scan (PNM, as written by `scanimage --format=pnm`)
without opening a window:

```sh
filmscan --convert scan.pnm out.tif [color|bw|slide] [auto]
```

## Limitations

- Only the `pieusb` backend is targeted. Other SANE scanners are not supported.
- The backend tops out at 3600 dpi.
- No infrared dust and scratch removal.
- Draw a crop frame before scanning. Without one, the automatic levels have to guess where
  the film holder ends.

## Test status

Scanning was tested on macOS with a ProScan 7200, firmware 1.70: natively on Apple Silicon,
and with the Intel build running under Rosetta. The Intel build has not been run on Intel
hardware. The Qt version and its `.deb` were built, installed and started on Ubuntu 24.04
(Qt 6.4); they have not been run against a real scanner on Linux.

## Licence

FilmScan is released under the MIT licence, see [LICENSE](LICENSE).

`sane/pieusb-proscan7200.patch` modifies a file of sane-backends and is distributed under
that project's licence (GPL-2.0-or-later with the SANE exception).

Release packages also contain a `scanimage` binary built from sane-backends 1.4.0 with that
patch, and on macOS from libusb 1.0.27 (LGPL-2.1-or-later). `sane/build-sane.sh` is the
complete recipe to rebuild it from the upstream sources.
