#include "scanner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>

#ifdef Q_OS_UNIX
#include <signal.h>
#endif

Scanner::Scanner(QObject *parent) : QObject(parent) {}

QString Scanner::scanimagePath() {
    const QString fromEnv = qEnvironmentVariable("FILMSCAN_SCANIMAGE");
    if (!fromEnv.isEmpty()) return fromEnv;
    const QString saved = QSettings().value(QStringLiteral("scanimagePath")).toString();
    if (!saved.isEmpty() && QFileInfo(saved).isExecutable()) return saved;
    // Copy shipped with the application (packages install it in <prefix>/libexec/filmscan).
    const QString bundled = QDir(QCoreApplication::applicationDirPath())
                                .absoluteFilePath(QStringLiteral("../libexec/filmscan/scanimage"));
    if (QFileInfo(bundled).isExecutable()) return QFileInfo(bundled).canonicalFilePath();
    const QString patched = QDir::homePath() + QStringLiteral("/.local/sane-pieusb/bin/scanimage");
    if (QFileInfo(patched).isExecutable()) return patched;
    const QString inPath = QStandardPaths::findExecutable(QStringLiteral("scanimage"));
    return inPath.isEmpty() ? QStringLiteral("scanimage") : inPath;
}

bool Scanner::start(const QStringList &args,
                    std::function<void(int, const QString &, const QString &)> done) {
    if (m_process) {
        emit failed(QStringLiteral("Le scanner est déjà occupé."));
        return false;
    }
    m_cancelled = false;
    m_stderr.clear();
    m_process = new QProcess(this);

    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        const QString text = QString::fromUtf8(m_process->readAllStandardError());
        m_stderr += text;
        static const QRegularExpression re(QStringLiteral("Progress: ([0-9.]+)%"));
        auto it = re.globalMatch(text);
        double last = -1;
        while (it.hasNext()) last = it.next().captured(1).toDouble();
        if (last >= 0) emit progress(last / 100.0);
    });

    auto finish = [this, done](int code, bool crashed, const QString &startError) {
        QProcess *p = m_process;
        if (!p) return;
        m_process = nullptr;
        const QString out = QString::fromUtf8(p->readAllStandardOutput());
        m_stderr += QString::fromUtf8(p->readAllStandardError());
        p->deleteLater();
        if (m_cancelled) {
            emit failed(QStringLiteral("Scan annulé."));
        } else if (!startError.isEmpty()) {
            emit failed(startError);
        } else {
            done(crashed ? -1 : code, out, m_stderr);
        }
    };

    connect(m_process, &QProcess::finished, this,
            [finish](int code, QProcess::ExitStatus status) { finish(code, status == QProcess::CrashExit, {}); });
    connect(m_process, &QProcess::errorOccurred, this, [this, finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(-1, false, QStringLiteral("Impossible de lancer scanimage (%1). SANE est-il installé ?")
                                  .arg(scanimagePath()));
    });

    m_process->start(scanimagePath(), args);
    return true;
}

void Scanner::cancel() {
    if (!m_process) return;
    m_cancelled = true;
#ifdef Q_OS_UNIX
    // SIGINT lets scanimage call sane_cancel and park the scanner head.
    ::kill(static_cast<pid_t>(m_process->processId()), SIGINT);
#else
    m_process->terminate();
#endif
}

void Scanner::listDevices() {
    start({QStringLiteral("-f"), QStringLiteral("%d|%v %m (%t)%n")},
          [this](int, const QString &out, const QString &) {
              QList<ScanDevice> devices;
              const auto lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
              for (const QString &line : lines) {
                  const int sep = line.indexOf(QLatin1Char('|'));
                  if (sep <= 0) continue;
                  QString id = line.left(sep);
#ifdef Q_OS_MACOS
                  // libusb device numbers change between invocations on macOS, so address the
                  // scanner by backend name: SANE then opens that backend's first device.
                  id = id.section(QLatin1Char(':'), 0, 0);
#endif
                  bool known = false;
                  for (const ScanDevice &d : devices) known = known || d.id == id;
                  if (!known) devices.append({id, line.mid(sep + 1)});
              }
              emit devicesFound(devices);
          });
}

void Scanner::queryGeometry(const QString &device) {
    start({QStringLiteral("-d"), device, QStringLiteral("-A")},
          [this](int, const QString &out, const QString &) {
              DeviceGeometry g;
              auto first = [&out](const QString &pattern, double &value) {
                  const auto m = QRegularExpression(pattern).match(out);
                  if (m.hasMatch()) value = m.captured(1).toDouble();
              };
              double res = g.maxResolution;
              first(QStringLiteral("-x 0\\.\\.([0-9.]+)mm"), g.widthMM);
              first(QStringLiteral("-y 0\\.\\.([0-9.]+)mm"), g.heightMM);
              first(QStringLiteral("--resolution [0-9]+\\.\\.([0-9]+)dpi"), res);
              g.maxResolution = static_cast<int>(res);
              emit geometryFound(g);
          });
}

void Scanner::scan(const QString &device, const DeviceGeometry &geometry, int resolution,
                   const std::optional<RectN> &area) {
    const QString output = QDir::temp().filePath(
        QStringLiteral("filmscan-%1.pnm").arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));

    QStringList args{QStringLiteral("-d"), device,
                     QStringLiteral("--mode"), QStringLiteral("Color"),
                     QStringLiteral("--depth"), QStringLiteral("16"),
                     QStringLiteral("--resolution"), QString::number(resolution)};
    if (device.startsWith(QStringLiteral("pieusb")))
        args << QStringLiteral("--advance=no"); // do not move a slide magazine after the scan
    args << QStringLiteral("--format=pnm") << QStringLiteral("-p") << QStringLiteral("-o") << output;
    if (area && area->w > 0.02 && area->h > 0.02) {
        args << QStringLiteral("-l") << QString::number(area->x * geometry.widthMM, 'f', 3)
             << QStringLiteral("-t") << QString::number(area->y * geometry.heightMM, 'f', 3)
             << QStringLiteral("-x") << QString::number(area->w * geometry.widthMM, 'f', 3)
             << QStringLiteral("-y") << QString::number(area->h * geometry.heightMM, 'f', 3);
    }

    const bool started = start(args, [this, output](int code, const QString &, const QString &err) {
        if (code == 0) {
            emit scanFinished(output);
            return;
        }
        QFile::remove(output);
        QStringList lines;
        const auto all = QString(err).replace(QLatin1Char('\r'), QLatin1Char('\n'))
                             .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : all)
            if (!line.startsWith(QStringLiteral("Progress:")) && !line.trimmed().isEmpty()) lines << line;
        while (lines.size() > 3) lines.removeFirst();
        emit failed(lines.isEmpty() ? QStringLiteral("Le scan a échoué.") : lines.join(QLatin1Char('\n')));
    });
    if (!started) QFile::remove(output);
}
