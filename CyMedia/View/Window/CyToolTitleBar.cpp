#include "CyToolTitleBar.h"

#include <QAbstractButton>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QVariant>

namespace CyMedia {
namespace Widgets {
namespace WindowChrome {
namespace {

/// 标题过长时右侧省略，避免把关闭按钮挤出标题栏。
class ElidedLabel : public QLabel {
public:
    explicit ElidedLabel(QWidget* parent = nullptr)
        : QLabel(parent) {
    }

    QSize sizeHint() const override {
        const int width = qMin(fontMetrics().horizontalAdvance(text()) + 2, 360);
        return QSize(width, QLabel::sizeHint().height());
    }

    QSize minimumSizeHint() const override {
        return QSize(0, QLabel::minimumSizeHint().height());
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, width());
        p.setPen(palette().color(foregroundRole()));
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, shown);
    }
};

/// 关闭按钮：字形自绘，任何 DPI 下都是干净的 1px 线条。
class CloseButton : public QAbstractButton {
public:
    explicit CloseButton(QWidget* parent)
        : QAbstractButton(parent) {
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::ArrowCursor);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setFixedSize(46, CyTitleBarBase::kHeight - 1);
    }

    QSize sizeHint() const override { return size(); }

protected:
    void enterEvent(QEvent* event) override {
        QAbstractButton::enterEvent(event);
        update();
    }

    void leaveEvent(QEvent* event) override {
        QAbstractButton::leaveEvent(event);
        update();
    }

    void paintEvent(QPaintEvent*) override {
        const bool lit = underMouse() || isDown();
        QColor foreground = palette().color(QPalette::WindowText);
        QColor background = Qt::transparent;
        if (lit) {
            // Windows 原生关闭按钮的悬停红，亮/暗主题下都统一。
            background = QColor(0xe8, 0x11, 0x23);
            if (isDown()) background = background.darker(115);
            foreground = QColor(0xff, 0xff, 0xff);
        }

        QPainter p(this);
        if (background.alpha() > 0) p.fillRect(rect(), background);
        p.setRenderHint(QPainter::Antialiasing, false);
        QPen pen(foreground);
        pen.setWidth(1);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);

        const QPoint mid = rect().center();
        const int cx = mid.x();
        const int cy = mid.y();
        p.drawLine(cx - 5, cy - 5, cx + 5, cy + 5);
        p.drawLine(cx - 5, cy + 5, cx + 5, cy - 5);
    }
};

} // namespace

CyToolTitleBar::CyToolTitleBar(QWidget* parent)
    : CyTitleBarBase(parent) {
    setFixedHeight(kHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(8, 0, 0, 1);
    m_layout->setSpacing(6);

    m_icon = new QLabel(this);
    m_icon->setFixedSize(18, 18);
    m_icon->setProperty("cyHitTest", "caption");

    m_title = new ElidedLabel(this);
    m_title->setProperty("cyHitTest", "caption");
    m_title->setMaximumWidth(360);
    m_title->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    QFont titleFont = m_title->font();
    titleFont.setWeight(QFont::DemiBold);
    m_title->setFont(titleFont);

    m_spacer = new QWidget(this);
    m_spacer->setProperty("cyHitTest", "caption");
    m_spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_spacer->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    CloseButton* closeBtn = new CloseButton(this);
    closeBtn->setProperty("cyHitTest", "client");
    m_btnClose = closeBtn;
    connect(closeBtn, &QAbstractButton::clicked, this, &CyToolTitleBar::closeRequested);

    m_layout->addWidget(m_icon, 0, Qt::AlignVCenter);
    m_layout->addWidget(m_title, 0, Qt::AlignVCenter);
    m_layout->addWidget(m_spacer, 1);
    m_layout->addSpacing(6);
    m_layout->addWidget(closeBtn);
}

CyToolTitleBar::~CyToolTitleBar() = default;

void CyToolTitleBar::setTitle(const QString& title) {
    if (!m_title) return;
    m_title->setText(title);
    m_title->updateGeometry();
    m_title->update();
}

void CyToolTitleBar::setIcon(const QIcon& icon, int size) {
    if (!m_icon) return;
    if (icon.isNull()) {
        m_icon->clear();
        return;
    }
    m_icon->setPixmap(icon.pixmap(size, size));
}

void CyToolTitleBar::setTopInset(int pixels) {
    const int inset = qMax(0, pixels);
    if (m_topInset == inset) return;
    m_topInset = inset;
    if (m_layout) {
        m_layout->setContentsMargins(8 + m_sideInsetLeft, inset, m_sideInsetRight, 1);
    }
    setFixedHeight(kHeight + inset);
    update();
}

void CyToolTitleBar::setSideInset(int left, int right) {
    left = qMax(0, left);
    right = qMax(0, right);
    if (m_sideInsetLeft == left && m_sideInsetRight == right) return;
    m_sideInsetLeft = left;
    m_sideInsetRight = right;
    if (m_layout) {
        m_layout->setContentsMargins(8 + m_sideInsetLeft, m_topInset, m_sideInsetRight, 1);
    }
    update();
}

void CyToolTitleBar::setAccentColor(const QColor& color) {
    if (m_accentColor == color) return;
    m_accentColor = color;
    update();
}

void CyToolTitleBar::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);

    QPainter painter(this);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    // 宿主调色板约定：Button 是浅色主题的标题栏底色，Base 是暗色主题的标题栏底色；
    // 边框取 Dark、文字取 WindowText，和主窗口的主题色语义保持一致。
    QColor background = palette().color(dark ? QPalette::Base : QPalette::Button);
    if (!background.isValid())
        background = dark ? QColor(0x1c, 0x22, 0x2a) : QColor(0xf6, 0xf8, 0xfb);
    painter.fillRect(rect(), background);

    const QColor border = palette().color(QPalette::Dark);
    if (border.isValid()) {
        painter.setPen(QPen(border, 1));
        painter.drawLine(0, height() - 1, width(), height() - 1);
    }

    const QColor accent = m_accentColor.isValid()
        ? m_accentColor : palette().color(QPalette::Highlight);
    if (accent.isValid() && kTopAccentHeight > 0) {
        painter.fillRect(QRect(0, 0, width(), qMin(kTopAccentHeight, height())), accent);
    }
}

void CyToolTitleBar::changeEvent(QEvent* event) {
    CyTitleBarBase::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::FontChange
        || event->type() == QEvent::StyleChange) {
        update();
    }
}

} // namespace WindowChrome
} // namespace Widgets
} // namespace CyMedia
