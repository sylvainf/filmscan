// Conversion between Image16 and QImage, and file output.
#pragma once

#include "processing.h"

#include <QImage>
#include <QString>

enum class OutputFormat { Tiff16, Tiff8, Png16, Png8, Jpeg };

QString formatLabel(OutputFormat format);
QString formatExtension(OutputFormat format);

/// 16-bit QImage (Grayscale16 or RGBX64) holding a copy of the pixels.
QImage toQImage(const Image16 &image);

bool saveImage(const Image16 &image, const QString &path, OutputFormat format, int dpi, QString *error);

/// First unused "<prefix>_NNNN.<ext>" in `folder`.
QString nextFilePath(const QString &folder, const QString &prefix, const QString &extension);
