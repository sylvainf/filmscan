#include "imageio.h"

#include <QDir>
#include <QFileInfo>
#include <QImageWriter>
#include <QRgba64>
#include <cmath>
#include <cstring>

QString formatLabel(OutputFormat format) {
    switch (format) {
    case OutputFormat::Tiff16: return QStringLiteral("TIFF 16 bits");
    case OutputFormat::Tiff8: return QStringLiteral("TIFF 8 bits");
    case OutputFormat::Png16: return QStringLiteral("PNG 16 bits");
    case OutputFormat::Png8: return QStringLiteral("PNG 8 bits");
    case OutputFormat::Jpeg: return QStringLiteral("JPEG");
    }
    return {};
}

QString formatExtension(OutputFormat format) {
    switch (format) {
    case OutputFormat::Tiff16:
    case OutputFormat::Tiff8: return QStringLiteral("tif");
    case OutputFormat::Png16:
    case OutputFormat::Png8: return QStringLiteral("png");
    case OutputFormat::Jpeg: return QStringLiteral("jpg");
    }
    return {};
}

QImage toQImage(const Image16 &image) {
    if (image.width <= 0 || image.height <= 0) return {};
    if (image.channels == 1) {
        QImage out(image.width, image.height, QImage::Format_Grayscale16);
        for (int y = 0; y < image.height; ++y)
            std::memcpy(out.scanLine(y), image.pixels.data() + static_cast<size_t>(y) * image.width,
                        static_cast<size_t>(image.width) * sizeof(uint16_t));
        return out;
    }
    QImage out(image.width, image.height, QImage::Format_RGBX64);
    for (int y = 0; y < image.height; ++y) {
        auto *line = reinterpret_cast<QRgba64 *>(out.scanLine(y));
        const uint16_t *src = image.pixels.data() + static_cast<size_t>(y) * image.width * 3;
        for (int x = 0; x < image.width; ++x, src += 3) line[x] = qRgba64(src[0], src[1], src[2], 65535);
    }
    return out;
}

bool saveImage(const Image16 &image, const QString &path, OutputFormat format, int dpi, QString *error) {
    QImage out = toQImage(image);
    const bool eightBit = format == OutputFormat::Tiff8 || format == OutputFormat::Png8 || format == OutputFormat::Jpeg;
    if (eightBit)
        out = out.convertToFormat(image.channels == 1 ? QImage::Format_Grayscale8 : QImage::Format_RGB888);
    const int dotsPerMeter = static_cast<int>(std::lround(dpi / 0.0254));
    out.setDotsPerMeterX(dotsPerMeter);
    out.setDotsPerMeterY(dotsPerMeter);

    QImageWriter writer(path);
    switch (format) {
    case OutputFormat::Tiff16:
    case OutputFormat::Tiff8:
        writer.setFormat("tiff");
        writer.setCompression(1); // LZW
        break;
    case OutputFormat::Png16:
    case OutputFormat::Png8:
        writer.setFormat("png");
        break;
    case OutputFormat::Jpeg:
        writer.setFormat("jpeg");
        writer.setQuality(95);
        break;
    }
    if (!writer.write(out)) {
        if (error) *error = writer.errorString();
        return false;
    }
    return true;
}

QString nextFilePath(const QString &folder, const QString &prefix, const QString &extension) {
    const QDir dir(folder);
    for (int index = 1;; ++index) {
        const QString candidate = dir.filePath(
            QStringLiteral("%1_%2.%3").arg(prefix).arg(index, 4, 10, QLatin1Char('0')).arg(extension));
        if (!QFileInfo::exists(candidate)) return candidate;
    }
}
