// Shows the preview image and lets the user draw a crop rectangle with the mouse.
#pragma once

#include "processing.h"

#include <QImage>
#include <QWidget>
#include <optional>

class PreviewWidget : public QWidget {
    Q_OBJECT
public:
    explicit PreviewWidget(QWidget *parent = nullptr);

    void setImage(const QImage &image);
    bool hasImage() const { return !m_image.isNull(); }

    /// Crop rectangle normalised to the displayed image, if any.
    std::optional<RectN> crop() const { return m_crop; }
    void clearCrop();

signals:
    void cropChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;

private:
    QRectF imageRect() const;
    QPointF normalised(const QPointF &p) const;

    QImage m_image;
    std::optional<RectN> m_crop;
    QPointF m_dragStart;
    bool m_dragging = false;
};
