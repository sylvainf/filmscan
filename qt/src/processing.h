// Film scan processing: PNM loading, negative conversion, automatic enhancement.
// Pure C++17, no Qt dependency.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/// 16-bit samples, interleaved, 1 or 3 channels. Used for raw scans and converted images.
struct Image16 {
    int width = 0;
    int height = 0;
    int channels = 0;
    std::vector<uint16_t> pixels;
};

enum class FilmType { ColorNegative, BwNegative, Slide };

struct Adjustments {
    double brightness = 0;    // -1..1
    double contrast = 0;      // -1..1
    double blackClip = 0.1;   // percent of pixels clipped to black
    double whiteClip = 0.1;   // percent of pixels clipped to white
    double temperature = 0;   // -1 (cold) .. 1 (warm)
    double tint = 0;          // -1 (magenta) .. 1 (green)
    int rotation = 0;         // quarter turns clockwise
    bool flipH = false;
};

/// Rectangle normalised to 0..1.
struct RectN {
    double x = 0, y = 0, w = 1, h = 1;
};

/// Reads the binary PNM (P5/P6) written by scanimage. Returns false and fills `error` on failure.
bool loadPNM(const std::string &path, Image16 &out, std::string &error);

/// Maps a rectangle drawn on the displayed (rotated/flipped) image back to raw scan coordinates.
RectN displayRectToRaw(const RectN &r, int rotation, bool flipH);

/// Converts a raw scan into the final positive image.
/// `statsRegion` (raw coordinates) limits the area used to measure film base and density.
/// `excludeOpaque` ignores the opaque film holder on uncropped frames.
Image16 render(const Image16 &raw, FilmType film, const Adjustments &adj,
               const std::optional<RectN> &statsRegion, bool excludeOpaque);

/// Proposes brightness, contrast and colour balance from the image content.
/// Clip points and orientation of `current` are kept.
Adjustments autoAdjust(const Image16 &raw, FilmType film, const Adjustments &current,
                       const std::optional<RectN> &statsRegion, bool excludeOpaque);
