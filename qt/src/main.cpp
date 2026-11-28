#include "imageio.h"
#include "mainwindow.h"
#include "processing.h"

#include <QApplication>
#include <QFileInfo>
#include <QTimer>
#include <cstdio>
#include <cstring>

namespace {

FilmType parseFilm(const char *name) {
    if (std::strcmp(name, "bw") == 0) return FilmType::BwNegative;
    if (std::strcmp(name, "slide") == 0) return FilmType::Slide;
    return FilmType::ColorNegative;
}

// Converts an existing raw scan without the interface:
//   filmscan --convert input.pnm output.tif [color|bw|slide] [auto]
int convert(int argc, char **argv) {
    const FilmType film = parseFilm(argc > 4 ? argv[4] : "color");
    Image16 raw;
    std::string error;
    if (!loadPNM(argv[2], raw, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const std::optional<RectN> region = RectN{0.05, 0.05, 0.9, 0.9};
    Adjustments adj;
    if (argc > 5 && std::strcmp(argv[5], "auto") == 0) {
        adj = autoAdjust(raw, film, adj, region, true);
        std::printf("auto: brightness %.2f, contrast %.2f, temperature %.2f, tint %.2f\n", adj.brightness,
                    adj.contrast, adj.temperature, adj.tint);
    }
    const Image16 rendered = render(raw, film, adj, region, true);
    const QString output = QString::fromLocal8Bit(argv[3]);
    const QString ext = QFileInfo(output).suffix().toLower();
    const OutputFormat format = ext == QLatin1String("png") ? OutputFormat::Png8
                                : (ext == QLatin1String("jpg") || ext == QLatin1String("jpeg")) ? OutputFormat::Jpeg
                                : OutputFormat::Tiff16;
    QString writeError;
    if (!saveImage(rendered, output, format, 300, &writeError)) {
        std::fprintf(stderr, "cannot write %s: %s\n", argv[3], qPrintable(writeError));
        return 1;
    }
    std::printf("%dx%d -> %s\n", rendered.width, rendered.height, argv[3]);
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication::setOrganizationName(QStringLiteral("FilmScan"));
    QCoreApplication::setApplicationName(QStringLiteral("FilmScan"));

    if (argc >= 4 && std::strcmp(argv[1], "--convert") == 0) {
        QCoreApplication app(argc, argv); // image format plugins need an application object
        return convert(argc, argv);
    }

    QApplication app(argc, argv);
    MainWindow window;
    window.show();

    // filmscan --screenshot file.png : render the window to a file and quit (used for testing).
    if (argc >= 3 && std::strcmp(argv[1], "--screenshot") == 0) {
        const QString path = QString::fromLocal8Bit(argv[2]);
        QTimer::singleShot(1500, &window, [&window, path] {
            window.grab().save(path);
            QCoreApplication::quit();
        });
    }
    return app.exec();
}
