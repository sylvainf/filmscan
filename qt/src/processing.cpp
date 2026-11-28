#include "processing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>

// ---------------------------------------------------------------------------------------------
// PNM loading

namespace {

bool isSpace(int c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

bool readToken(std::istream &in, std::string &token) {
    token.clear();
    int c = in.get();
    while (in && (isSpace(c) || c == '#')) {
        if (c == '#') {
            while (in && c != '\n') c = in.get();
        } else {
            c = in.get();
        }
    }
    while (in && !isSpace(c)) {
        token.push_back(static_cast<char>(c));
        c = in.get();
    }
    // The single whitespace character that ends the token has been consumed.
    return !token.empty();
}

} // namespace

bool loadPNM(const std::string &path, Image16 &out, std::string &error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open " + path;
        return false;
    }
    std::string magic, sw, sh, smax;
    if (!readToken(in, magic) || !readToken(in, sw) || !readToken(in, sh) || !readToken(in, smax)) {
        error = "truncated PNM header";
        return false;
    }
    int channels = magic == "P5" ? 1 : magic == "P6" ? 3 : 0;
    if (channels == 0) {
        error = "unsupported PNM format " + magic;
        return false;
    }
    int width = 0, height = 0, maxVal = 0;
    try {
        width = std::stoi(sw);
        height = std::stoi(sh);
        maxVal = std::stoi(smax);
    } catch (...) {
        error = "invalid PNM header";
        return false;
    }
    if (width <= 0 || height <= 0 || maxVal <= 0 || maxVal > 65535) {
        error = "invalid PNM dimensions";
        return false;
    }
    const size_t samples = static_cast<size_t>(width) * height * channels;
    const size_t bytesPerSample = maxVal > 255 ? 2 : 1;
    std::vector<unsigned char> bytes(samples * bytesPerSample);
    in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (static_cast<size_t>(in.gcount()) != bytes.size()) {
        error = "incomplete PNM data (scan interrupted?)";
        return false;
    }
    out.width = width;
    out.height = height;
    out.channels = channels;
    out.pixels.resize(samples);
    if (bytesPerSample == 2) {
        for (size_t i = 0; i < samples; ++i) // PNM is big-endian
            out.pixels[i] = static_cast<uint16_t>((bytes[2 * i] << 8) | bytes[2 * i + 1]);
    } else {
        for (size_t i = 0; i < samples; ++i) out.pixels[i] = static_cast<uint16_t>(bytes[i] * 257);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Orientation

RectN displayRectToRaw(const RectN &r, int rotation, bool flipH) {
    const int rot = ((rotation % 4) + 4) % 4;
    auto map = [&](double u, double v, double &x, double &y) {
        switch (rot) {
        case 1: x = v; y = 1 - u; break;
        case 2: x = 1 - u; y = 1 - v; break;
        case 3: x = 1 - v; y = u; break;
        default: x = u; y = v; break;
        }
        if (flipH) x = 1 - x;
    };
    double ax, ay, bx, by;
    map(r.x, r.y, ax, ay);
    map(r.x + r.w, r.y + r.h, bx, by);
    return RectN{std::min(ax, bx), std::min(ay, by), std::fabs(ax - bx), std::fabs(ay - by)};
}

// ---------------------------------------------------------------------------------------------
// Negative conversion

namespace {

using Histogram = std::vector<uint32_t>; // 65536 bins

int percentile(const Histogram &hist, double percent) {
    uint64_t total = 0;
    for (uint32_t n : hist) total += n;
    if (total == 0) return 0;
    percent = std::clamp(percent, 0.0, 100.0);
    const uint64_t target = static_cast<uint64_t>(std::llround(static_cast<double>(total) * percent / 100.0));
    uint64_t acc = 0;
    for (int v = 0; v < 65536; ++v) {
        acc += hist[v];
        if (acc >= target && hist[v] > 0) return v;
    }
    return 65535;
}

void pixelBounds(const std::optional<RectN> &region, int width, int height, int &x0, int &y0, int &x1, int &y1) {
    RectN r = region.value_or(RectN{});
    const double rx0 = std::clamp(r.x, 0.0, 1.0), ry0 = std::clamp(r.y, 0.0, 1.0);
    const double rx1 = std::clamp(r.x + r.w, 0.0, 1.0), ry1 = std::clamp(r.y + r.h, 0.0, 1.0);
    x0 = static_cast<int>(rx0 * width);
    x1 = static_cast<int>(rx1 * width);
    y0 = static_cast<int>(ry0 * height);
    y1 = static_cast<int>(ry1 * height);
    if (x1 - x0 < 8 || y1 - y0 < 8) {
        x0 = 0; y0 = 0; x1 = width; y1 = height;
    }
}

std::vector<Histogram> histograms(const Image16 &img, const std::optional<RectN> &region, bool mono) {
    int x0, y0, x1, y1;
    pixelBounds(region, img.width, img.height, x0, y0, x1, y1);
    const double area = static_cast<double>(x1 - x0) * (y1 - y0);
    const int step = std::max(1, static_cast<int>(std::sqrt(area / 2'000'000.0)));
    const int ch = img.channels;
    const bool single = mono || ch == 1;
    std::vector<Histogram> hist(single ? 1 : 3, Histogram(65536, 0));
    for (int y = y0; y < y1; y += step) {
        const uint16_t *row = img.pixels.data() + static_cast<size_t>(y) * img.width * ch;
        for (int x = x0; x < x1; x += step) {
            const uint16_t *p = row + static_cast<size_t>(x) * ch;
            if (ch == 1) {
                hist[0][p[0]]++;
            } else if (mono) {
                hist[0][(p[0] + p[1] + p[2]) / 3]++;
            } else {
                hist[0][p[0]]++;
                hist[1][p[1]]++;
                hist[2][p[2]]++;
            }
        }
    }
    return hist;
}

/// Per-channel transfer curve from raw scanner value to output value.
std::vector<uint16_t> buildLUT(const Histogram &hist, FilmType film, const Adjustments &adj, double gain,
                               bool excludeOpaque) {
    std::vector<uint16_t> lut(65536);
    const double gamma = std::pow(2.0, -adj.brightness * 1.5);
    const double k = std::pow(2.0, adj.contrast * 1.5);

    auto tone = [&](double input) -> uint16_t {
        double n = std::clamp(input * gain, 0.0, 1.0);
        n = std::pow(n, gamma);
        if (k != 1.0) n = n < 0.5 ? 0.5 * std::pow(2 * n, k) : 1 - 0.5 * std::pow(2 * (1 - n), k);
        return static_cast<uint16_t>(std::lround(std::clamp(n * 65535.0, 0.0, 65535.0)));
    };

    if (film == FilmType::Slide) {
        const int lo = percentile(hist, adj.blackClip);
        const int hi = std::max(lo + 1, percentile(hist, 100 - adj.whiteClip));
        const double range = hi - lo;
        for (int v = 0; v < 65536; ++v) {
            const double n = std::clamp((v - lo) / range, 0.0, 1.0);
            lut[v] = tone(std::pow(n, 1 / 2.2));
        }
        return lut;
    }

    // On a negative the clear film base is the brightest raw value (black in the print) and the
    // densest silver/dye is the darkest raw value (white in the print). Working per channel in
    // the density (log) domain removes the orange mask.
    const int rawBase = percentile(hist, 100 - adj.blackClip);
    Histogram measured = hist;
    if (excludeOpaque) {
        // On an uncropped frame the opaque film holder would be taken for the densest part of
        // the negative. Ignore anything more than 2.0 D above the film base.
        for (int v = 0; v < std::min(rawBase / 100, 65536); ++v) measured[v] = 0;
    }
    const int dense = std::max(1, percentile(measured, adj.whiteClip));
    const int base = std::max(dense + 1, rawBase);
    const double logBase = std::log(static_cast<double>(base));
    const double range = std::max(logBase - std::log(static_cast<double>(dense)), 1e-6);
    for (int v = 0; v < 65536; ++v)
        lut[v] = tone((logBase - std::log(static_cast<double>(std::max(v, 1)))) / range);
    return lut;
}

} // namespace

Image16 render(const Image16 &raw, FilmType film, const Adjustments &adj,
               const std::optional<RectN> &statsRegion, bool excludeOpaque) {
    const bool mono = film == FilmType::BwNegative || raw.channels == 1;
    const auto hist = histograms(raw, statsRegion, mono);

    std::array<std::vector<uint16_t>, 3> luts;
    if (mono) {
        luts[0] = buildLUT(hist[0], film, adj, 1.0, excludeOpaque);
    } else {
        const double gains[3] = {1 + 0.25 * adj.temperature, 1 + 0.25 * adj.tint, 1 - 0.25 * adj.temperature};
        for (int c = 0; c < 3; ++c) luts[c] = buildLUT(hist[c], film, adj, gains[c], excludeOpaque);
    }

    const int w = raw.width, h = raw.height, ch = raw.channels;
    const int rot = ((adj.rotation % 4) + 4) % 4;
    Image16 out;
    out.width = rot % 2 == 0 ? w : h;
    out.height = rot % 2 == 0 ? h : w;
    out.channels = mono ? 1 : 3;
    out.pixels.assign(static_cast<size_t>(out.width) * out.height * out.channels, 0);
    const int outW = out.width, outCh = out.channels;
    const bool flip = adj.flipH;

    auto work = [&](int yBegin, int yEnd) {
        for (int y = yBegin; y < yEnd; ++y) {
            const uint16_t *s = raw.pixels.data() + static_cast<size_t>(y) * w * ch;
            for (int x = 0; x < w; ++x, s += ch) {
                const int xf = flip ? w - 1 - x : x;
                int dx, dy;
                switch (rot) {
                case 1: dx = h - 1 - y; dy = xf; break;
                case 2: dx = w - 1 - xf; dy = h - 1 - y; break;
                case 3: dx = y; dy = w - 1 - xf; break;
                default: dx = xf; dy = y; break;
                }
                uint16_t *d = out.pixels.data() + (static_cast<size_t>(dy) * outW + dx) * outCh;
                if (mono) {
                    const int v = ch == 1 ? s[0] : (s[0] + s[1] + s[2]) / 3;
                    d[0] = luts[0][v];
                } else {
                    d[0] = luts[0][s[0]];
                    d[1] = luts[1][s[1]];
                    d[2] = luts[2][s[2]];
                }
            }
        }
    };

    const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 16);
    if (threads == 1 || h < 256) {
        work(0, h);
    } else {
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back(work, h * t / threads, h * (t + 1) / threads);
        for (auto &t : pool) t.join();
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Automatic enhancement

Adjustments autoAdjust(const Image16 &raw, FilmType film, const Adjustments &current,
                       const std::optional<RectN> &statsRegion, bool excludeOpaque) {
    Adjustments neutral;
    neutral.blackClip = current.blackClip;
    neutral.whiteClip = current.whiteClip;
    const Image16 base = render(raw, film, neutral, statsRegion, excludeOpaque);

    int x0, y0, x1, y1;
    pixelBounds(statsRegion, base.width, base.height, x0, y0, x1, y1);
    const double area = static_cast<double>(x1 - x0) * (y1 - y0);
    const int step = std::max(1, static_cast<int>(std::sqrt(area / 400'000.0)));
    const int ch = base.channels;

    std::vector<double> lumas;
    double sum[3] = {0, 0, 0};
    size_t midCount = 0;
    for (int y = y0; y < y1; y += step) {
        for (int x = x0; x < x1; x += step) {
            const uint16_t *p = base.pixels.data() + (static_cast<size_t>(y) * base.width + x) * ch;
            const double r = p[0] / 65535.0;
            const double g = ch == 3 ? p[1] / 65535.0 : r;
            const double b = ch == 3 ? p[2] / 65535.0 : r;
            const double luma = 0.299 * r + 0.587 * g + 0.114 * b;
            // Skip fully clipped pixels: film holder, frame gaps, burnt highlights.
            if (luma > 0.004 && luma < 0.996) {
                lumas.push_back(luma);
                if (luma > 0.15 && luma < 0.85) {
                    sum[0] += r; sum[1] += g; sum[2] += b;
                    ++midCount;
                }
            }
        }
    }

    Adjustments result = current;
    result.brightness = 0;
    result.contrast = 0;
    result.temperature = 0;
    result.tint = 0;
    if (lumas.size() <= 100) return result;
    std::sort(lumas.begin(), lumas.end());
    auto pct = [&](double p) { return lumas[std::min(lumas.size() - 1, static_cast<size_t>(lumas.size() * p))]; };

    // Brightness: the tone curve is n^gamma with gamma = 2^(-1.5 * brightness).
    const double median = std::clamp(pct(0.5), 0.02, 0.98);
    const double gamma = std::clamp(std::log(0.46) / std::log(median), 0.4, 2.5);
    result.brightness = std::clamp(-std::log2(gamma) / 1.5, -1.0, 1.0);

    // Contrast: 5 %..95 % spread once the brightness correction is applied.
    const double spread = std::pow(pct(0.95), gamma) - std::pow(pct(0.05), gamma);
    result.contrast = std::clamp((0.70 - spread) * 1.2, -0.2, 0.6);

    // Colour balance: grey-world on the mid-tones, at partial strength.
    if (ch == 3 && midCount > 100) {
        const double mr = sum[0] / midCount, mg = sum[1] / midCount, mb = sum[2] / midCount;
        if (mr > 0.01 && mg > 0.01 && mb > 0.01) {
            const double strength = 0.8;
            result.temperature = std::clamp(4 * (mb - mr) / (mr + mb) * strength, -1.0, 1.0);
            result.tint = std::clamp(4 * ((mr + mb) / 2 / mg - 1) * strength, -1.0, 1.0);
        }
    }
    return result;
}
