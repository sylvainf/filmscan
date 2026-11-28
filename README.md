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

## Two front ends, one behaviour

| Directory | Toolkit | Platforms |
|-----------|---------|-----------|
| `macos/`  | Swift / SwiftUI, no dependencies | macOS 13+ |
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
verifies its checksum, applies the patch and installs a `pieusb`-only build into
`~/.local/sane-pieusb`. It does not touch any system-wide SANE.

```sh
# Debian / Ubuntu
sudo apt install build-essential pkg-config libusb-1.0-0-dev curl patch
# macOS
xcode-select --install && brew install libusb

sh sane/build-sane.sh
```

On Linux, allow access to the scanner without root, then replug it:

```sh
sudo cp qt/linux/60-filmscan-pieusb.rules /etc/udev/rules.d/
sudo udevadm control --reload
```

## 2. Build the application

### macOS

```sh
cd macos
./build.sh
open FilmScan.app
```

### Linux

```sh
sudo apt install build-essential cmake qt6-base-dev qt6-image-formats-plugins libgl1-mesa-dev
cmake -S qt -B build
cmake --build build -j
./build/filmscan
```

`qt6-image-formats-plugins` provides TIFF output. `sudo cmake --install build` is optional.

## Finding `scanimage`

Both front ends look for `scanimage` in this order:

1. the `FILMSCAN_SCANIMAGE` environment variable
2. a saved setting (macOS: `defaults write local.filmscan scanimagePath /path/to/scanimage`)
3. `~/.local/sane-pieusb/bin/scanimage`, the patched build from step 1
4. the system `scanimage`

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

Scanning was tested on macOS (Apple Silicon) with a ProScan 7200, firmware 1.70. The Qt
version was built and its conversion output checked on Ubuntu 24.04 (Qt 6.4); it has not
been run against a real scanner on Linux.

## Licence

FilmScan is released under the MIT licence, see [LICENSE](LICENSE).

`sane/pieusb-proscan7200.patch` modifies a file of sane-backends and is distributed under
that project's licence (GPL-2.0-or-later with the SANE exception).
