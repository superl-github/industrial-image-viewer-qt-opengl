#include "GrayBar.h"

#include <QFile>
#include <QLinearGradient>
#include <QPainter>
#include <QPen>
#include <QSize>

#include <algorithm>

namespace CyMedia {
namespace Widgets {

namespace {

constexpr int kColorEntries = 256;
constexpr int kColorMapBytes = kColorEntries * 3;

} // namespace

CyMediaDisGrayBar::CyMediaDisGrayBar(QWidget* parent)
    : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    resetColorMap();
}

QSize CyMediaDisGrayBar::sizeHint() const {
    if (m_orientation == Qt::Vertical) return QSize(16, 256);
    return QSize(256, 16);
}

QSize CyMediaDisGrayBar::minimumSizeHint() const {
    if (m_orientation == Qt::Vertical) return QSize(8, 32);
    return QSize(32, 8);
}

void CyMediaDisGrayBar::resetColorMap() {
    m_colors.resize(kColorEntries);
    for (int i = 0; i < kColorEntries; ++i) {
        const int value = i * 255 / (kColorEntries - 1);
        m_colors[i] = QColor(value, value, value);
    }
    update();
}

bool CyMediaDisGrayBar::setColorMapData(const QByteArray& rgbData) {
    if (rgbData.size() != kColorMapBytes) return false;

    const auto* bytes = reinterpret_cast<const uchar*>(rgbData.constData());
    QVector<QColor> colors(kColorEntries);
    for (int i = 0; i < kColorEntries; ++i) {
        colors[i] = QColor(bytes[i * 3], bytes[i * 3 + 1], bytes[i * 3 + 2]);
    }
    m_colors = colors;
    update();
    return true;
}

bool CyMediaDisGrayBar::loadColorMap(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    return setColorMapData(file.readAll());
}

void CyMediaDisGrayBar::setSelection(std::int32_t start, std::int32_t end, std::int32_t max) {
    if (max <= 0) return;
    start = qBound<std::int32_t>(0, start, max);
    end = qBound<std::int32_t>(0, end, max);
    if (start > end) std::swap(start, end);
    if (start == m_start && end == m_end && max == m_max) return;

    m_start = start;
    m_end = end;
    m_max = max;
    update();
}

void CyMediaDisGrayBar::setHorizontalMargins(int left, int right) {
    left = qMax(0, left);
    right = qMax(0, right);
    if (left == m_marginLeft && right == m_marginRight) return;
    m_marginLeft = left;
    m_marginRight = right;
    update();
}

void CyMediaDisGrayBar::setVerticalMargins(int top, int bottom) {
    top = qMax(0, top);
    bottom = qMax(0, bottom);
    if (top == m_marginTop && bottom == m_marginBottom) return;
    m_marginTop = top;
    m_marginBottom = bottom;
    update();
}

void CyMediaDisGrayBar::setOrientation(Qt::Orientation orientation) {
    if (m_orientation == orientation) return;
    m_orientation = orientation;
    const bool vertical = (m_orientation == Qt::Vertical);
    setSizePolicy(vertical ? QSizePolicy::Fixed : QSizePolicy::Expanding,
        vertical ? QSizePolicy::Expanding : QSizePolicy::Fixed);
    updateGeometry();
    update();
}

void CyMediaDisGrayBar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);

    const QRectF bar = QRectF(rect()).adjusted(
        m_marginLeft, m_marginTop, -m_marginRight, -m_marginBottom);
    if (bar.width() <= 1.0 || bar.height() <= 1.0) return;

    QPainter painter(this);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QColor trackColor = dark ? QColor(0x1f, 0x22, 0x26) : QColor(0xeb, 0xee, 0xf2);
    const QColor borderColor = dark ? QColor(0x44, 0x49, 0x50) : QColor(0xd2, 0xd7, 0xde);

    painter.fillRect(bar, trackColor);

    if (m_max > 0 && !m_colors.isEmpty()) {
        const qreal span = qreal(m_max);
        const qreal t0 = qBound(0.0, qreal(m_start) / span, 1.0);
        const qreal t1 = qBound(0.0, qreal(m_end) / span, 1.0);
        QRectF selection;
        QLinearGradient gradient;
        if (m_orientation == Qt::Vertical) {
            // 低值在下、高值在上，和竖向直方图的灰度轴一致。
            const qreal yBottom = bar.bottom() - bar.height() * t0;
            const qreal yTop = bar.bottom() - bar.height() * t1;
            selection = QRectF(bar.left(), yTop, bar.width(), yBottom - yTop);
            gradient = QLinearGradient(selection.bottomLeft(), selection.topLeft());
        }
        else {
            const qreal x0 = bar.left() + bar.width() * t0;
            const qreal x1 = bar.left() + bar.width() * t1;
            selection = QRectF(x0, bar.top(), x1 - x0, bar.height());
            gradient = QLinearGradient(selection.topLeft(), selection.topRight());
        }
        if (selection.width() > 0.0 && selection.height() > 0.0) {
            const int last = m_colors.size() - 1;
            for (int i = 0; i <= last; ++i) {
                const qreal t = last > 0 ? qreal(i) / qreal(last) : 0.0;
                gradient.setColorAt(t, m_colors.at(i));
            }
            painter.fillRect(selection, gradient);
        }
    }

    painter.setPen(QPen(borderColor, 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(bar.adjusted(0.5, 0.5, -0.5, -0.5));
}

} // namespace Widgets
} // namespace CyMedia
