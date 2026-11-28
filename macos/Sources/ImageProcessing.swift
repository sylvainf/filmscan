import Foundation
import CoreGraphics
import ImageIO
import UniformTypeIdentifiers

// MARK: - Raw scan data

/// Scanner output: 16-bit samples, interleaved, 1 or 3 channels.
struct RawImage {
    let width: Int
    let height: Int
    let channels: Int
    let pixels: [UInt16]
}

enum ImageError: LocalizedError {
    case invalidPNM(String)
    case cannotCreateImage
    case cannotWrite(String)

    var errorDescription: String? {
        switch self {
        case .invalidPNM(let why): return "Fichier de scan illisible : \(why)"
        case .cannotCreateImage: return "Impossible de créer l'image."
        case .cannotWrite(let path): return "Impossible d'écrire \(path)."
        }
    }
}

/// Reads the binary PNM (P5/P6) written by scanimage.
func loadPNM(_ url: URL) throws -> RawImage {
    let data = try Data(contentsOf: url, options: .mappedIfSafe)
    var pos = 0
    let count = data.count

    func isSpace(_ c: UInt8) -> Bool { c == 32 || c == 10 || c == 13 || c == 9 }

    func token() throws -> String {
        while pos < count {
            let c = data[pos]
            if c == 35 { // '#': comment until end of line
                while pos < count && data[pos] != 10 { pos += 1 }
            } else if isSpace(c) {
                pos += 1
            } else {
                break
            }
        }
        var s = ""
        while pos < count, !isSpace(data[pos]) {
            s.append(Character(UnicodeScalar(data[pos])))
            pos += 1
        }
        guard !s.isEmpty else { throw ImageError.invalidPNM("en-tête tronqué") }
        return s
    }

    let magic = try token()
    let channels: Int
    switch magic {
    case "P5": channels = 1
    case "P6": channels = 3
    default: throw ImageError.invalidPNM("format \(magic) non pris en charge")
    }
    guard let width = Int(try token()), let height = Int(try token()), let maxVal = Int(try token()),
          width > 0, height > 0, maxVal > 0, maxVal <= 65535 else {
        throw ImageError.invalidPNM("dimensions invalides")
    }
    pos += 1 // single whitespace after maxval

    let samples = width * height * channels
    let bytesPerSample = maxVal > 255 ? 2 : 1
    guard count - pos >= samples * bytesPerSample else {
        throw ImageError.invalidPNM("données incomplètes (scan interrompu ?)")
    }

    var pixels = [UInt16](repeating: 0, count: samples)
    data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
        let bytes = raw.bindMemory(to: UInt8.self)
        pixels.withUnsafeMutableBufferPointer { out in
            if bytesPerSample == 2 {
                var p = pos
                for i in 0..<samples {
                    out[i] = (UInt16(bytes[p]) << 8) | UInt16(bytes[p + 1]) // PNM is big-endian
                    p += 2
                }
            } else {
                for i in 0..<samples { out[i] = UInt16(bytes[pos + i]) * 257 }
            }
        }
    }
    return RawImage(width: width, height: height, channels: channels, pixels: pixels)
}

// MARK: - Settings

enum FilmType: String, CaseIterable, Identifiable {
    case colorNegative, bwNegative, slide
    var id: String { rawValue }
    var label: String {
        switch self {
        case .colorNegative: return "Négatif couleur"
        case .bwNegative: return "Négatif N&B"
        case .slide: return "Diapositive"
        }
    }
}

struct Adjustments: Equatable {
    var brightness: Double = 0      // -1...1
    var contrast: Double = 0        // -1...1
    var blackClip: Double = 0.1     // percent of pixels clipped to black
    var whiteClip: Double = 0.1     // percent of pixels clipped to white
    var temperature: Double = 0     // -1 (cold) ... 1 (warm)
    var tint: Double = 0            // -1 (magenta) ... 1 (green)
    var rotation: Int = 0           // quarter turns clockwise
    var flipH: Bool = false
}

// MARK: - Orientation helpers

/// Maps a rectangle drawn on the displayed (rotated/flipped) image back to raw scan coordinates.
/// Both rectangles are normalised to 0...1.
func displayRectToRaw(_ r: CGRect, rotation: Int, flipH: Bool) -> CGRect {
    func map(_ p: CGPoint) -> CGPoint {
        let u = p.x, v = p.y
        var x: CGFloat, y: CGFloat
        switch ((rotation % 4) + 4) % 4 {
        case 1: x = v; y = 1 - u
        case 2: x = 1 - u; y = 1 - v
        case 3: x = 1 - v; y = u
        default: x = u; y = v
        }
        if flipH { x = 1 - x }
        return CGPoint(x: x, y: y)
    }
    let a = map(CGPoint(x: r.minX, y: r.minY))
    let b = map(CGPoint(x: r.maxX, y: r.maxY))
    return CGRect(x: min(a.x, b.x), y: min(a.y, b.y), width: abs(a.x - b.x), height: abs(a.y - b.y))
}

// MARK: - Negative conversion

struct RenderedImage {
    let width: Int
    let height: Int
    let channels: Int      // 1 (grey) or 3 (RGB)
    let data: [UInt16]
}

private func percentile(_ hist: [Int], _ percent: Double) -> Int {
    let total = hist.reduce(0, +)
    guard total > 0 else { return 0 }
    let target = Int((Double(total) * min(max(percent, 0), 100) / 100).rounded())
    var acc = 0
    for (value, n) in hist.enumerated() {
        acc += n
        if acc >= target && n > 0 { return value }
    }
    return hist.count - 1
}

/// Histograms of the raw data inside `region` (normalised raw coordinates).
/// With `mono`, a single histogram of the channel average is returned.
private func histograms(_ img: RawImage, region: CGRect?, mono: Bool) -> [[Int]] {
    let r = (region ?? CGRect(x: 0, y: 0, width: 1, height: 1))
        .intersection(CGRect(x: 0, y: 0, width: 1, height: 1))
    var x0 = Int(r.minX * CGFloat(img.width)), x1 = Int(r.maxX * CGFloat(img.width))
    var y0 = Int(r.minY * CGFloat(img.height)), y1 = Int(r.maxY * CGFloat(img.height))
    if x1 - x0 < 8 || y1 - y0 < 8 { x0 = 0; x1 = img.width; y0 = 0; y1 = img.height }
    let area = Double((x1 - x0) * (y1 - y0))
    let step = max(1, Int((area / 2_000_000).squareRoot()))
    let ch = img.channels
    let outCount = (mono || ch == 1) ? 1 : 3
    var hist = [[Int]](repeating: [Int](repeating: 0, count: 65536), count: outCount)
    img.pixels.withUnsafeBufferPointer { px in
        var y = y0
        while y < y1 {
            var x = x0
            while x < x1 {
                let i = (y * img.width + x) * ch
                if ch == 1 {
                    hist[0][Int(px[i])] += 1
                } else if mono {
                    hist[0][(Int(px[i]) + Int(px[i + 1]) + Int(px[i + 2])) / 3] += 1
                } else {
                    hist[0][Int(px[i])] += 1
                    hist[1][Int(px[i + 1])] += 1
                    hist[2][Int(px[i + 2])] += 1
                }
                x += step
            }
            y += step
        }
    }
    return hist
}

/// Builds the per-channel transfer curve from raw scanner value to output value.
private func buildLUT(hist: [Int], film: FilmType, adj: Adjustments, gain: Double, excludeOpaque: Bool) -> [UInt16] {
    var lut = [UInt16](repeating: 0, count: 65536)
    let gamma = pow(2.0, -adj.brightness * 1.5)
    let k = pow(2.0, adj.contrast * 1.5)

    func tone(_ input: Double) -> UInt16 {
        var n = min(max(input * gain, 0), 1)
        n = pow(n, gamma)
        if k != 1 {
            n = n < 0.5 ? 0.5 * pow(2 * n, k) : 1 - 0.5 * pow(2 * (1 - n), k)
        }
        return UInt16(min(max(n * 65535, 0), 65535).rounded())
    }

    switch film {
    case .colorNegative, .bwNegative:
        // On a negative the clear film base is the brightest raw value (black in the print)
        // and the densest silver/dye is the darkest raw value (white in the print).
        // Working per channel in the density (log) domain removes the orange mask.
        let rawBase = percentile(hist, 100 - adj.blackClip)
        var measured = hist
        if excludeOpaque {
            // On an uncropped frame the opaque film holder would be taken for the densest
            // part of the negative. Ignore anything more than 2.0 D above the film base.
            for v in 0..<min(rawBase / 100, 65536) { measured[v] = 0 }
        }
        let dense = max(1, percentile(measured, adj.whiteClip))
        let base = max(dense + 1, rawBase)
        let logBase = log(Double(base)), logDense = log(Double(dense))
        let range = max(logBase - logDense, 1e-6)
        for v in 0..<65536 {
            lut[v] = tone((logBase - log(Double(max(v, 1)))) / range)
        }
    case .slide:
        let lo = percentile(hist, adj.blackClip)
        let hi = max(lo + 1, percentile(hist, 100 - adj.whiteClip))
        let range = Double(hi - lo)
        for v in 0..<65536 {
            let n = min(max(Double(v - lo) / range, 0), 1)
            lut[v] = tone(pow(n, 1 / 2.2))
        }
    }
    return lut
}

/// Converts a raw scan into the final positive image.
/// `statsRegion` (normalised raw coordinates) limits the area used to measure film base and density.
func render(_ img: RawImage, film: FilmType, adj: Adjustments, statsRegion: CGRect?, excludeOpaque: Bool = false) -> RenderedImage {
    let mono = film == .bwNegative || img.channels == 1
    let hist = histograms(img, region: statsRegion, mono: mono)

    var luts: [[UInt16]]
    if mono {
        luts = [buildLUT(hist: hist[0], film: film, adj: adj, gain: 1, excludeOpaque: excludeOpaque)]
    } else {
        let gains = [1 + 0.25 * adj.temperature, 1 + 0.25 * adj.tint, 1 - 0.25 * adj.temperature]
        luts = (0..<3).map { buildLUT(hist: hist[$0], film: film, adj: adj, gain: gains[$0], excludeOpaque: excludeOpaque) }
    }

    let w = img.width, h = img.height, ch = img.channels
    let rot = ((adj.rotation % 4) + 4) % 4
    let outW = rot % 2 == 0 ? w : h
    let outH = rot % 2 == 0 ? h : w
    let outCh = mono ? 1 : 3
    var out = [UInt16](repeating: 0, count: outW * outH * outCh)
    let flip = adj.flipH

    img.pixels.withUnsafeBufferPointer { src in
        out.withUnsafeMutableBufferPointer { dst in
            let srcBase = src.baseAddress!, dstBase = dst.baseAddress!
            luts[0].withUnsafeBufferPointer { l0 in
                luts[mono ? 0 : 1].withUnsafeBufferPointer { l1 in
                    luts[mono ? 0 : 2].withUnsafeBufferPointer { l2 in
                        let l0p = l0.baseAddress!, l1p = l1.baseAddress!, l2p = l2.baseAddress!
                        DispatchQueue.concurrentPerform(iterations: h) { y in
                            for x in 0..<w {
                                let xf = flip ? w - 1 - x : x
                                let dx: Int, dy: Int
                                switch rot {
                                case 1: dx = h - 1 - y; dy = xf
                                case 2: dx = w - 1 - xf; dy = h - 1 - y
                                case 3: dx = y; dy = w - 1 - xf
                                default: dx = xf; dy = y
                                }
                                let s = srcBase + (y * w + x) * ch
                                let d = dstBase + (dy * outW + dx) * outCh
                                if mono {
                                    let v = ch == 1 ? Int(s[0]) : (Int(s[0]) + Int(s[1]) + Int(s[2])) / 3
                                    d[0] = l0p[v]
                                } else {
                                    d[0] = l0p[Int(s[0])]
                                    d[1] = l1p[Int(s[1])]
                                    d[2] = l2p[Int(s[2])]
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return RenderedImage(width: outW, height: outH, channels: outCh, data: out)
}

// MARK: - CGImage and file output

func makeCGImage(_ r: RenderedImage, eightBit: Bool = false) throws -> CGImage {
    let colorSpace = r.channels == 1
        ? CGColorSpace(name: CGColorSpace.genericGrayGamma2_2)!
        : CGColorSpace(name: CGColorSpace.sRGB)!
    let data: Data
    let bits: Int
    var info = CGBitmapInfo(rawValue: CGImageAlphaInfo.none.rawValue)
    if eightBit {
        var bytes = [UInt8](repeating: 0, count: r.data.count)
        for i in 0..<r.data.count { bytes[i] = UInt8((UInt32(r.data[i]) + 128) / 257) }
        data = Data(bytes)
        bits = 8
    } else {
        data = r.data.withUnsafeBufferPointer { Data(buffer: $0) }
        bits = 16
        info.insert(.byteOrder16Little)
    }
    guard let provider = CGDataProvider(data: data as CFData),
          let image = CGImage(width: r.width, height: r.height,
                              bitsPerComponent: bits, bitsPerPixel: bits * r.channels,
                              bytesPerRow: r.width * r.channels * (bits / 8),
                              space: colorSpace, bitmapInfo: info, provider: provider,
                              decode: nil, shouldInterpolate: true, intent: .defaultIntent) else {
        throw ImageError.cannotCreateImage
    }
    return image
}

enum OutputFormat: String, CaseIterable, Identifiable {
    case tiff16, tiff8, png16, png8, jpeg
    var id: String { rawValue }
    var label: String {
        switch self {
        case .tiff16: return "TIFF 16 bits"
        case .tiff8: return "TIFF 8 bits"
        case .png16: return "PNG 16 bits"
        case .png8: return "PNG 8 bits"
        case .jpeg: return "JPEG"
        }
    }
    var fileExtension: String {
        switch self {
        case .tiff16, .tiff8: return "tif"
        case .png16, .png8: return "png"
        case .jpeg: return "jpg"
        }
    }
    var eightBit: Bool { self == .tiff8 || self == .png8 || self == .jpeg }
    var utType: UTType {
        switch self {
        case .tiff16, .tiff8: return .tiff
        case .png16, .png8: return .png
        case .jpeg: return .jpeg
        }
    }
}

func saveImage(_ r: RenderedImage, to url: URL, format: OutputFormat, dpi: Int) throws {
    let image = try makeCGImage(r, eightBit: format.eightBit)
    guard let dest = CGImageDestinationCreateWithURL(url as CFURL, format.utType.identifier as CFString, 1, nil) else {
        throw ImageError.cannotWrite(url.path)
    }
    var props: [CFString: Any] = [
        kCGImagePropertyDPIWidth: dpi,
        kCGImagePropertyDPIHeight: dpi,
    ]
    switch format {
    case .jpeg:
        props[kCGImageDestinationLossyCompressionQuality] = 0.95
    case .tiff16, .tiff8:
        props[kCGImagePropertyTIFFDictionary] = [kCGImagePropertyTIFFCompression: 5] // LZW
    default:
        break
    }
    CGImageDestinationAddImage(dest, image, props as CFDictionary)
    guard CGImageDestinationFinalize(dest) else { throw ImageError.cannotWrite(url.path) }
}
