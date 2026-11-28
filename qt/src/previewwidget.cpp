#include "previewwidget.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

PreviewWidget::PreviewWidget(QWidget *parent) : QWidget(parent) {
    setMinimumSize(480, 360);
    setCursor(Qt::CrossCursor);
}

void PreviewWidget::setImage(const QImage &image) {
    m_image = image;
    update();
}

void PreviewWidget::clearCrop() {
    if (!m_crop) return;
    m_crop.reset();
    update();
    emit cropChanged();
}

QRectF PreviewWidget::imageRect() const {
    if (m_image.isNull()) return {};
    const double margin = 16;
    const double availW = std::max(width() - 2 * margin, 1.0), availH = std::max(height() - 2 * margin, 1.0);
    const double scale = std::min(availW / m_image.width(), availH / m_image.height());
    const double w = m_image.width() * scale, h = m_image.height() * scale;
    return QRectF((width() - w) / 2, (height() - h) / 2, w, h);
}

QPointF PreviewWidget::normalised(const QPointF &p) const {
    const QRectF r = imageRect();
    return QPointF(std::clamp((p.x() - r.left()) / r.width(), 0.0, 1.0),
                   std::clamp((p.y() - r.top()) / r.height(), 0.0, 1.0));
}

void PreviewWidget::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Dark));
    if (m_image.isNull()) {
        painter.setPen(palette().color(QPalette::BrightText));
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("Insérez le film puis cliquez sur Aperçu."));
        return;
    }
    const QRectF r = imageRect();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(r, m_image);
    if (m_crop) {
        const QRectF frame(r.left() + m_crop->x * r.width(), r.top() + m_crop->y * r.height(),
                           m_crop->w * r.width(), m_crop->h * r.height());
        QPainterPath shade;
        shade.setFillRule(Qt::OddEvenFill);
        shade.addRect(r);
        shade.addRect(frame);
        painter.fillPath(shade, QColor(0, 0, 0, 115));
        QPen pen(Qt::white, 1, Qt::DashLine);
        painter.setPen(pen);
        painter.drawRect(frame);
    }
}

void PreviewWidget::mousePressEvent(QMouseEvent *event) {
    if (m_image.isNull() || event->button() != Qt::LeftButton) return;
    m_dragStart = normalised(event->position());
    m_dragging = true;
}

void PreviewWidget::mouseMoveEvent(QMouseEvent *event) {
    if (!m_dragging || !(event->buttons() & Qt::LeftButton)) return;
    const QPointF a = m_dragStart, b = normalised(event->position());
    RectN rect{std::min(a.x(), b.x()), std::min(a.y(), b.y()), std::fabs(a.x() - b.x()), std::fabs(a.y() - b.y())};
    if (rect.w > 0.03 && rect.h > 0.03) {
        m_crop = rect;
        update();
        emit cropChanged();
    }
}

void PreviewWidget::mouseDoubleClickEvent(QMouseEvent *) {
    m_dragging = false;
    clearCrop();
}
