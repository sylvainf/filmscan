import Foundation
import CoreGraphics

/// Automatic enhancement: analyses the converted image and proposes brightness, contrast and
/// colour balance. Clip points and orientation of `current` are kept.
///
/// - Brightness: brings the median tone to a normal mid-grey.
/// - Contrast: stretches flat images, softens very hard ones.
/// - Colour: neutralises the average cast of the mid-tones (grey-world), at partial strength.
func autoAdjust(_ img: RawImage, film: FilmType, current: Adjustments,
                statsRegion: CGRect?, excludeOpaque: Bool) -> Adjustments {
    var neutral = Adjustments()
    neutral.blackClip = current.blackClip
    neutral.whiteClip = current.whiteClip
    let base = render(img, film: film, adj: neutral, statsRegion: statsRegion, excludeOpaque: excludeOpaque)

    let r = (statsRegion ?? CGRect(x: 0, y: 0, width: 1, height: 1))
        .intersection(CGRect(x: 0, y: 0, width: 1, height: 1))
    let x0 = Int(r.minX * CGFloat(base.width)), x1 = max(Int(r.maxX * CGFloat(base.width)), 1)
    let y0 = Int(r.minY * CGFloat(base.height)), y1 = max(Int(r.maxY * CGFloat(base.height)), 1)
    let step = max(1, Int((Double((x1 - x0) * (y1 - y0)) / 400_000).squareRoot()))
    let ch = base.channels

    var lumas: [Double] = []
    var sum = [0.0, 0.0, 0.0]
    var midCount = 0
    var y = y0
    while y < y1 {
        var x = x0
        while x < x1 {
            let i = (y * base.width + x) * ch
            let rr = Double(base.data[i]) / 65535
            let gg = ch == 3 ? Double(base.data[i + 1]) / 65535 : rr
            let bb = ch == 3 ? Double(base.data[i + 2]) / 65535 : rr
            let luma = 0.299 * rr + 0.587 * gg + 0.114 * bb
            // Skip fully clipped pixels: film holder, frame gaps, burnt highlights.
            if luma > 0.004 && luma < 0.996 {
                lumas.append(luma)
                if luma > 0.15 && luma < 0.85 {
                    sum[0] += rr; sum[1] += gg; sum[2] += bb
                    midCount += 1
                }
            }
            x += step
        }
        y += step
    }

    var result = current
    result.brightness = 0
    result.contrast = 0
    result.temperature = 0
    result.tint = 0
    guard lumas.count > 100 else { return result }
    lumas.sort()
    func pct(_ p: Double) -> Double { lumas[min(lumas.count - 1, Int(Double(lumas.count) * p))] }

    // Brightness: tone curve is n^gamma with gamma = 2^(-1.5 * brightness).
    let median = min(max(pct(0.5), 0.02), 0.98)
    let gamma = min(max(log(0.46) / log(median), 0.4), 2.5)
    result.brightness = min(max(-log2(gamma) / 1.5, -1), 1)

    // Contrast: look at the 5 %..95 % spread once the brightness correction is applied.
    let spread = pow(pct(0.95), gamma) - pow(pct(0.05), gamma)
    result.contrast = min(max((0.70 - spread) * 1.2, -0.2), 0.6)

    // Colour balance (channel gains are 1 ± 0.25 × slider).
    if ch == 3 && midCount > 100 {
        let mr = sum[0] / Double(midCount), mg = sum[1] / Double(midCount), mb = sum[2] / Double(midCount)
        if mr > 0.01 && mg > 0.01 && mb > 0.01 {
            let strength = 0.8
            result.temperature = min(max(4 * (mb - mr) / (mr + mb) * strength, -1), 1)
            result.tint = min(max(4 * ((mr + mb) / 2 / mg - 1) * strength, -1), 1)
        }
    }
    return result
}
