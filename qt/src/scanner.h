// Thin asynchronous wrapper around SANE's `scanimage` command-line tool.
#pragma once

#include "processing.h"

#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <functional>
#include <optional>

struct ScanDevice {
    QString id;      // SANE device name (or backend name on macOS)
    QString label;
};

struct DeviceGeometry {
    double widthMM = 37.6767;
    double heightMM = 24.2993;
    int maxResolution = 3600;
};

class Scanner : public QObject {
    Q_OBJECT
public:
    explicit Scanner(QObject *parent = nullptr);

    /// Resolution order: $FILMSCAN_SCANIMAGE, the saved setting, the copy shipped with the
    /// application, the patched build installed by sane/build-sane.sh (~/.local/sane-pieusb),
    /// then scanimage from PATH.
    static QString scanimagePath();

    bool busy() const { return m_process != nullptr; }

    void listDevices();
    void queryGeometry(const QString &device);
    /// Scans to a temporary 16-bit PNM file. `area` is in normalised raw coordinates.
    void scan(const QString &device, const DeviceGeometry &geometry, int resolution,
              const std::optional<RectN> &area);
    void cancel();

signals:
    void devicesFound(const QList<ScanDevice> &devices);
    void geometryFound(const DeviceGeometry &geometry);
    void progress(double fraction);
    void scanFinished(const QString &pnmPath);
    void failed(const QString &message);

private:
    bool start(const QStringList &args, std::function<void(int exitCode, const QString &out, const QString &err)> done);

    QProcess *m_process = nullptr;
    bool m_cancelled = false;
    QString m_stderr;
};
