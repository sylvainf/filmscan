#pragma once

#include "imageio.h"
#include "processing.h"
#include "scanner.h"

#include <QMainWindow>
#include <memory>
#include <optional>

class PreviewWidget;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QTimer;
class QWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

private:
    struct AdjustSlider {
        QSlider *slider = nullptr;
        QLabel *value = nullptr;
        QWidget *row = nullptr;
    };

    QWidget *buildSettingsPanel();
    AdjustSlider addSlider(class QVBoxLayout *layout, const QString &label, int min, int max, const QString &unit);

    void refreshDevices();
    void runPreview();
    void runScan();
    void autoEnhance();
    void resetAdjustments();
    void chooseOutputFolder();

    void onScanFinished(const QString &pnmPath);
    void onFailed(const QString &message);

    void readSliders();
    void writeSliders();
    void scheduleRender();
    void renderPreview();
    void setBusy(bool busy);
    void setStatus(const QString &text);
    void updateColourControls();

    FilmType filmType() const;
    std::optional<RectN> rawCrop() const;
    QString currentDevice() const;

    enum class Pending { None, Preview, Final };

    Scanner m_scanner;
    DeviceGeometry m_geometry;
    Adjustments m_adj;
    std::shared_ptr<const Image16> m_previewRaw;
    std::optional<RectN> m_finalArea;
    Pending m_pending = Pending::None;
    bool m_busy = false;
    int m_generation = 0;
    QString m_outputFolder;

    PreviewWidget *m_preview = nullptr;
    QComboBox *m_deviceCombo = nullptr;
    QComboBox *m_filmCombo = nullptr;
    QComboBox *m_resolutionCombo = nullptr;
    QComboBox *m_formatCombo = nullptr;
    QLineEdit *m_prefixEdit = nullptr;
    QLabel *m_folderLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_previewButton = nullptr;
    QPushButton *m_scanButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QPushButton *m_autoButton = nullptr;
    QPushButton *m_clearCropButton = nullptr;
    QPushButton *m_flipButton = nullptr;
    QTimer *m_renderTimer = nullptr;
    AdjustSlider m_brightness, m_contrast, m_blackClip, m_whiteClip, m_temperature, m_tint;
};
