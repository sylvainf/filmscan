#include "mainwindow.h"

#include "previewwidget.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {
const int kPreviewResolution = 600;
// Area used to measure film base and density on a full frame: skip the holder edges.
const RectN kDefaultStatsInset{0.05, 0.05, 0.9, 0.9};
} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("FilmScan"));
    resize(1100, 720);

    QSettings settings;
    m_outputFolder = settings.value(QStringLiteral("outputFolder")).toString();
    if (m_outputFolder.isEmpty()) {
        QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (pictures.isEmpty()) pictures = QDir::homePath();
        m_outputFolder = QDir(pictures).filePath(QStringLiteral("FilmScan"));
    }

    m_preview = new PreviewWidget;
    auto *scroll = new QScrollArea;
    scroll->setWidget(buildSettingsPanel());
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(320);
    scroll->setMaximumWidth(400);

    auto *splitter = new QSplitter;
    splitter->addWidget(scroll);
    splitter->addWidget(m_preview);
    splitter->setStretchFactor(1, 1);
    setCentralWidget(splitter);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setFixedWidth(160);
    m_progress->setTextVisible(false);
    m_cancelButton = new QPushButton(QStringLiteral("Annuler"));
    m_statusLabel = new QLabel(QStringLiteral("Prêt."));
    m_clearCropButton = new QPushButton(QStringLiteral("Effacer le cadrage"));
    statusBar()->addWidget(m_progress);
    statusBar()->addWidget(m_cancelButton);
    statusBar()->addWidget(m_statusLabel, 1);
    statusBar()->addPermanentWidget(m_clearCropButton);
    m_progress->hide();
    m_cancelButton->hide();
    m_clearCropButton->hide();

    m_renderTimer = new QTimer(this);
    m_renderTimer->setSingleShot(true);
    m_renderTimer->setInterval(30);
    connect(m_renderTimer, &QTimer::timeout, this, &MainWindow::renderPreview);

    connect(m_cancelButton, &QPushButton::clicked, this, [this] {
        m_scanner.cancel();
        setStatus(QStringLiteral("Annulation…"));
    });
    connect(m_clearCropButton, &QPushButton::clicked, m_preview, &PreviewWidget::clearCrop);
    connect(m_preview, &PreviewWidget::cropChanged, this, [this] {
        m_clearCropButton->setVisible(m_preview->crop().has_value());
        scheduleRender();
    });

    connect(&m_scanner, &Scanner::devicesFound, this, [this](const QList<ScanDevice> &devices) {
        const QString previous = currentDevice();
        m_deviceCombo->clear();
        for (const ScanDevice &d : devices) m_deviceCombo->addItem(d.label, d.id);
        const int index = m_deviceCombo->findData(previous);
        if (index >= 0) m_deviceCombo->setCurrentIndex(index);
        if (devices.isEmpty()) {
            setBusy(false);
            setStatus(QStringLiteral("Aucun scanner détecté. Vérifiez le branchement et l'alimentation."));
        } else {
            m_scanner.queryGeometry(currentDevice());
        }
    });
    connect(&m_scanner, &Scanner::geometryFound, this, [this](const DeviceGeometry &geometry) {
        m_geometry = geometry;
        const int previous = m_resolutionCombo->currentData().isValid() ? m_resolutionCombo->currentData().toInt() : 1800;
        m_resolutionCombo->clear();
        for (int dpi : {300, 600, 900, 1200, 1800, 2400, 3600, 7200})
            if (dpi <= geometry.maxResolution) m_resolutionCombo->addItem(QStringLiteral("%1 dpi").arg(dpi), dpi);
        const int index = m_resolutionCombo->findData(previous);
        m_resolutionCombo->setCurrentIndex(index >= 0 ? index : m_resolutionCombo->count() - 1);
        setBusy(false);
        setStatus(QStringLiteral("Scanner prêt : %1").arg(m_deviceCombo->currentText()));
    });
    connect(&m_scanner, &Scanner::progress, this,
            [this](double fraction) { m_progress->setValue(static_cast<int>(fraction * 1000)); });
    connect(&m_scanner, &Scanner::scanFinished, this, &MainWindow::onScanFinished);
    connect(&m_scanner, &Scanner::failed, this, &MainWindow::onFailed);

    writeSliders();
    updateColourControls();
    QTimer::singleShot(0, this, &MainWindow::refreshDevices);
}

// ---------------------------------------------------------------------------------------------
// Interface construction

MainWindow::AdjustSlider MainWindow::addSlider(QVBoxLayout *layout, const QString &label, int min, int max,
                                               const QString &unit) {
    AdjustSlider s;
    s.row = new QWidget;
    auto *column = new QVBoxLayout(s.row);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto *header = new QHBoxLayout;
    header->addWidget(new QLabel(label));
    header->addStretch();
    s.value = new QLabel;
    header->addWidget(s.value);
    column->addLayout(header);
    s.slider = new QSlider(Qt::Horizontal);
    s.slider->setRange(min, max);
    column->addWidget(s.slider);
    layout->addWidget(s.row);

    QLabel *valueLabel = s.value;
    connect(s.slider, &QSlider::valueChanged, this, [this, valueLabel, unit](int v) {
        valueLabel->setText(QString::number(v / 100.0, 'f', 2) + unit);
        readSliders();
        scheduleRender();
    });
    return s;
}

QWidget *MainWindow::buildSettingsPanel() {
    auto *panel = new QWidget;
    auto *root = new QVBoxLayout(panel);

    // Scanner
    auto *scannerBox = new QGroupBox(QStringLiteral("Scanner"));
    auto *scannerForm = new QFormLayout(scannerBox);
    auto *deviceRow = new QHBoxLayout;
    m_deviceCombo = new QComboBox;
    m_deviceCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto *refresh = new QPushButton(QStringLiteral("⟳"));
    refresh->setToolTip(QStringLiteral("Rechercher les scanners"));
    refresh->setFixedWidth(36);
    deviceRow->addWidget(m_deviceCombo, 1);
    deviceRow->addWidget(refresh);
    scannerForm->addRow(deviceRow);
    m_filmCombo = new QComboBox;
    m_filmCombo->addItem(QStringLiteral("Négatif couleur"), static_cast<int>(FilmType::ColorNegative));
    m_filmCombo->addItem(QStringLiteral("Négatif N&B"), static_cast<int>(FilmType::BwNegative));
    m_filmCombo->addItem(QStringLiteral("Diapositive"), static_cast<int>(FilmType::Slide));
    scannerForm->addRow(QStringLiteral("Film"), m_filmCombo);
    m_resolutionCombo = new QComboBox;
    scannerForm->addRow(QStringLiteral("Résolution"), m_resolutionCombo);
    root->addWidget(scannerBox);
    connect(refresh, &QPushButton::clicked, this, &MainWindow::refreshDevices);
    connect(m_filmCombo, &QComboBox::currentIndexChanged, this, [this] {
        updateColourControls();
        scheduleRender();
    });

    // Image
    auto *imageBox = new QGroupBox(QStringLiteral("Image"));
    auto *imageLayout = new QVBoxLayout(imageBox);
    m_autoButton = new QPushButton(QStringLiteral("Amélioration auto"));
    m_autoButton->setToolTip(
        QStringLiteral("Règle automatiquement luminosité, contraste et couleurs d'après l'aperçu"));
    m_autoButton->setEnabled(false);
    imageLayout->addWidget(m_autoButton);
    m_brightness = addSlider(imageLayout, QStringLiteral("Luminosité"), -100, 100, {});
    m_contrast = addSlider(imageLayout, QStringLiteral("Contraste"), -100, 100, {});
    m_blackClip = addSlider(imageLayout, QStringLiteral("Point noir"), 0, 500, QStringLiteral(" %"));
    m_whiteClip = addSlider(imageLayout, QStringLiteral("Point blanc"), 0, 500, QStringLiteral(" %"));
    m_temperature = addSlider(imageLayout, QStringLiteral("Température"), -100, 100, {});
    m_tint = addSlider(imageLayout, QStringLiteral("Teinte"), -100, 100, {});
    auto *orientation = new QHBoxLayout;
    auto *rotateLeft = new QPushButton(QStringLiteral("↺"));
    auto *rotateRight = new QPushButton(QStringLiteral("↻"));
    m_flipButton = new QPushButton(QStringLiteral("⇋"));
    m_flipButton->setCheckable(true);
    rotateLeft->setToolTip(QStringLiteral("Pivoter à gauche"));
    rotateRight->setToolTip(QStringLiteral("Pivoter à droite"));
    m_flipButton->setToolTip(QStringLiteral("Miroir horizontal (film inséré à l'envers)"));
    for (QPushButton *b : {rotateLeft, rotateRight, m_flipButton}) b->setFixedWidth(40);
    auto *reset = new QPushButton(QStringLiteral("Réinitialiser"));
    orientation->addWidget(rotateLeft);
    orientation->addWidget(rotateRight);
    orientation->addWidget(m_flipButton);
    orientation->addStretch();
    orientation->addWidget(reset);
    imageLayout->addLayout(orientation);
    root->addWidget(imageBox);
    connect(m_autoButton, &QPushButton::clicked, this, &MainWindow::autoEnhance);
    connect(reset, &QPushButton::clicked, this, &MainWindow::resetAdjustments);
    auto reorient = [this](int turns, bool toggleFlip) {
        m_adj.rotation = (m_adj.rotation + turns) % 4;
        if (toggleFlip) m_adj.flipH = m_flipButton->isChecked();
        m_preview->clearCrop(); // the crop was drawn for the previous orientation
        scheduleRender();
    };
    connect(rotateLeft, &QPushButton::clicked, this, [reorient] { reorient(3, false); });
    connect(rotateRight, &QPushButton::clicked, this, [reorient] { reorient(1, false); });
    connect(m_flipButton, &QPushButton::toggled, this, [reorient] { reorient(0, true); });

    // Output
    auto *outputBox = new QGroupBox(QStringLiteral("Enregistrement"));
    auto *outputForm = new QFormLayout(outputBox);
    m_formatCombo = new QComboBox;
    for (OutputFormat f : {OutputFormat::Tiff16, OutputFormat::Tiff8, OutputFormat::Png16, OutputFormat::Png8,
                           OutputFormat::Jpeg})
        m_formatCombo->addItem(formatLabel(f), static_cast<int>(f));
    outputForm->addRow(QStringLiteral("Format"), m_formatCombo);
    m_prefixEdit = new QLineEdit(QStringLiteral("scan"));
    outputForm->addRow(QStringLiteral("Nom"), m_prefixEdit);
    auto *folderRow = new QHBoxLayout;
    m_folderLabel = new QLabel(m_outputFolder);
    m_folderLabel->setWordWrap(true);
    m_folderLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *folderButton = new QPushButton(QStringLiteral("Dossier…"));
    folderRow->addWidget(m_folderLabel, 1);
    folderRow->addWidget(folderButton);
    outputForm->addRow(folderRow);
    root->addWidget(outputBox);
    connect(folderButton, &QPushButton::clicked, this, &MainWindow::chooseOutputFolder);

    // Actions
    auto *actions = new QHBoxLayout;
    m_previewButton = new QPushButton(QStringLiteral("Aperçu"));
    m_scanButton = new QPushButton(QStringLiteral("Scanner"));
    m_scanButton->setDefault(true);
    for (QPushButton *b : {m_previewButton, m_scanButton}) b->setMinimumHeight(36);
    actions->addWidget(m_previewButton);
    actions->addWidget(m_scanButton);
    root->addLayout(actions);
    root->addStretch();
    connect(m_previewButton, &QPushButton::clicked, this, &MainWindow::runPreview);
    connect(m_scanButton, &QPushButton::clicked, this, &MainWindow::runScan);
    return panel;
}

// ---------------------------------------------------------------------------------------------
// State helpers

FilmType MainWindow::filmType() const { return static_cast<FilmType>(m_filmCombo->currentData().toInt()); }

QString MainWindow::currentDevice() const { return m_deviceCombo->currentData().toString(); }

std::optional<RectN> MainWindow::rawCrop() const {
    const auto crop = m_preview->crop();
    if (!crop) return std::nullopt;
    return displayRectToRaw(*crop, m_adj.rotation, m_adj.flipH);
}

void MainWindow::readSliders() {
    m_adj.brightness = m_brightness.slider->value() / 100.0;
    m_adj.contrast = m_contrast.slider->value() / 100.0;
    m_adj.blackClip = m_blackClip.slider->value() / 100.0;
    m_adj.whiteClip = m_whiteClip.slider->value() / 100.0;
    m_adj.temperature = m_temperature.slider->value() / 100.0;
    m_adj.tint = m_tint.slider->value() / 100.0;
}

void MainWindow::writeSliders() {
    const Adjustments adj = m_adj; // slider signals call readSliders(), keep the target values
    auto set = [](const AdjustSlider &s, double value) { s.slider->setValue(static_cast<int>(std::lround(value * 100))); };
    set(m_brightness, adj.brightness);
    set(m_contrast, adj.contrast);
    set(m_blackClip, adj.blackClip);
    set(m_whiteClip, adj.whiteClip);
    set(m_temperature, adj.temperature);
    set(m_tint, adj.tint);
    // setValue() emits nothing when the value is unchanged: refresh the labels explicitly.
    for (const AdjustSlider *s : {&m_brightness, &m_contrast, &m_blackClip, &m_whiteClip, &m_temperature, &m_tint})
        emit s->slider->valueChanged(s->slider->value());
    m_adj = adj;
    readSliders();
}

void MainWindow::updateColourControls() {
    const bool colour = filmType() != FilmType::BwNegative;
    m_temperature.row->setVisible(colour);
    m_tint.row->setVisible(colour);
}

void MainWindow::setBusy(bool busy) {
    m_busy = busy;
    m_progress->setVisible(busy);
    m_cancelButton->setVisible(busy && m_pending != Pending::None);
    if (busy) m_progress->setValue(0);
    const bool ready = !busy && m_deviceCombo->count() > 0;
    m_previewButton->setEnabled(ready);
    m_scanButton->setEnabled(ready);
}

void MainWindow::setStatus(const QString &text) { m_statusLabel->setText(text); }

// ---------------------------------------------------------------------------------------------
// Actions

void MainWindow::refreshDevices() {
    if (m_busy) return;
    m_pending = Pending::None;
    setBusy(true);
    setStatus(QStringLiteral("Recherche des scanners…"));
    m_scanner.listDevices();
}

void MainWindow::runPreview() {
    if (m_busy || currentDevice().isEmpty()) return;
    m_pending = Pending::Preview;
    setBusy(true);
    setStatus(QStringLiteral("Aperçu en cours…"));
    m_scanner.scan(currentDevice(), m_geometry, kPreviewResolution, std::nullopt);
}

void MainWindow::runScan() {
    if (m_busy || currentDevice().isEmpty()) return;
    m_pending = Pending::Final;
    m_finalArea = rawCrop();
    const int dpi = m_resolutionCombo->currentData().toInt();
    setBusy(true);
    setStatus(QStringLiteral("Scan à %1 dpi en cours…").arg(dpi));
    m_scanner.scan(currentDevice(), m_geometry, dpi, m_finalArea);
}

void MainWindow::onFailed(const QString &message) {
    m_pending = Pending::None;
    setBusy(false);
    setStatus(message);
}

void MainWindow::onScanFinished(const QString &pnmPath) {
    const Pending pending = m_pending;

    if (pending == Pending::Preview) {
        struct Loaded {
            std::shared_ptr<Image16> image;
            QString error;
        };
        auto *watcher = new QFutureWatcher<Loaded>(this);
        connect(watcher, &QFutureWatcher<Loaded>::finished, this, [this, watcher] {
            const Loaded loaded = watcher->result();
            watcher->deleteLater();
            m_pending = Pending::None;
            setBusy(false);
            if (!loaded.image) {
                setStatus(loaded.error);
                return;
            }
            m_previewRaw = loaded.image;
            m_autoButton->setEnabled(true);
            m_preview->clearCrop();
            renderPreview();
            setStatus(QStringLiteral(
                "Aperçu terminé. Tracez un cadre sur l'image pour recadrer, puis lancez le scan."));
        });
        watcher->setFuture(QtConcurrent::run([pnmPath]() -> Loaded {
            Loaded loaded;
            auto image = std::make_shared<Image16>();
            std::string error;
            if (loadPNM(pnmPath.toStdString(), *image, error))
                loaded.image = image;
            else
                loaded.error = QString::fromStdString(error);
            QFile::remove(pnmPath);
            return loaded;
        }));
        return;
    }

    // Final scan: convert and save in the background.
    setStatus(QStringLiteral("Traitement de l'image…"));
    const FilmType film = filmType();
    const Adjustments adj = m_adj;
    const auto area = m_finalArea;
    const auto format = static_cast<OutputFormat>(m_formatCombo->currentData().toInt());
    const int dpi = m_resolutionCombo->currentData().toInt();
    const QString folder = m_outputFolder;
    const QString prefix = m_prefixEdit->text().trimmed().isEmpty() ? QStringLiteral("scan") : m_prefixEdit->text().trimmed();

    struct Saved {
        QString path, error;
    };
    auto *watcher = new QFutureWatcher<Saved>(this);
    connect(watcher, &QFutureWatcher<Saved>::finished, this, [this, watcher] {
        const Saved saved = watcher->result();
        watcher->deleteLater();
        m_pending = Pending::None;
        setBusy(false);
        setStatus(saved.error.isEmpty() ? QStringLiteral("Enregistré : %1").arg(saved.path) : saved.error);
    });
    watcher->setFuture(QtConcurrent::run([=]() -> Saved {
        Saved saved;
        Image16 raw;
        std::string error;
        const bool loaded = loadPNM(pnmPath.toStdString(), raw, error);
        QFile::remove(pnmPath);
        if (!loaded) {
            saved.error = QString::fromStdString(error);
            return saved;
        }
        // A cropped scan is measured as a whole; a full frame skips the holder edges.
        const std::optional<RectN> region = area ? std::nullopt : std::optional<RectN>(kDefaultStatsInset);
        const Image16 rendered = ::render(raw, film, adj, region, !area.has_value());
        if (!QDir().mkpath(folder)) {
            saved.error = QStringLiteral("Impossible de créer le dossier %1").arg(folder);
            return saved;
        }
        const QString path = nextFilePath(folder, prefix, formatExtension(format));
        QString writeError;
        if (saveImage(rendered, path, format, dpi, &writeError))
            saved.path = path;
        else
            saved.error = QStringLiteral("Impossible d'écrire %1 : %2").arg(path, writeError);
        return saved;
    }));
}

void MainWindow::scheduleRender() {
    if (m_previewRaw) m_renderTimer->start();
}

void MainWindow::renderPreview() {
    if (!m_previewRaw) return;
    const int generation = ++m_generation;
    const auto raw = m_previewRaw;
    const FilmType film = filmType();
    const Adjustments adj = m_adj;
    const auto cropped = rawCrop();

    auto *watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, generation] {
        if (generation == m_generation) m_preview->setImage(watcher->result());
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([=]() -> QImage {
        const std::optional<RectN> region = cropped ? cropped : std::optional<RectN>(kDefaultStatsInset);
        return toQImage(::render(*raw, film, adj, region, !cropped.has_value()));
    }));
}

void MainWindow::autoEnhance() {
    if (!m_previewRaw) {
        setStatus(QStringLiteral("Faites d'abord un aperçu."));
        return;
    }
    const auto raw = m_previewRaw;
    const FilmType film = filmType();
    const Adjustments current = m_adj;
    const auto cropped = rawCrop();

    auto *watcher = new QFutureWatcher<Adjustments>(this);
    connect(watcher, &QFutureWatcher<Adjustments>::finished, this, [this, watcher] {
        m_adj = watcher->result();
        watcher->deleteLater();
        writeSliders();
        scheduleRender();
        setStatus(QStringLiteral("Amélioration automatique appliquée."));
    });
    watcher->setFuture(QtConcurrent::run([=]() -> Adjustments {
        const std::optional<RectN> region = cropped ? cropped : std::optional<RectN>(kDefaultStatsInset);
        return autoAdjust(*raw, film, current, region, !cropped.has_value());
    }));
}

void MainWindow::resetAdjustments() {
    Adjustments fresh;
    fresh.rotation = m_adj.rotation;
    fresh.flipH = m_adj.flipH;
    m_adj = fresh;
    writeSliders();
    scheduleRender();
}

void MainWindow::chooseOutputFolder() {
    const QString chosen = QFileDialog::getExistingDirectory(this, QStringLiteral("Dossier d'enregistrement"),
                                                             m_outputFolder);
    if (chosen.isEmpty()) return;
    m_outputFolder = chosen;
    m_folderLabel->setText(chosen);
    QSettings().setValue(QStringLiteral("outputFolder"), chosen);
}
