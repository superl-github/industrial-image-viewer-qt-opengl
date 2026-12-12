#include "DisplayToolBar.h"

#include <QBoxLayout>
#include <QEvent>
#include <QPalette>
#include <QPushButton>
#include <QSpacerItem>

namespace CyMedia {
    namespace {
        constexpr int kDefaultIconSize = 24;

        const char* builtinIconName(int item, bool hovered) {
            static const char* normal[] = {
                "ZoomIn", "ZoomOut", "zoomRaw", "zoomFit", "FlipH", "FlipV"
            };
            static const char* hover[] = {
                "ZoomIn-hover", "ZoomOut-hover", "zoomRaw-hover", "zoomFit-hover", "FlipH-hover", "FlipV-hover"
            };
            if (item < 0 || item >= DisplayToolBar::ItemCount) return "";
            return hovered ? hover[item] : normal[item];
        }

        /// 工具栏按钮：无边框、透明底，图标由 setIcon 提供（不写 QSS image:url，
        /// 这样任意来源的 QIcon 都能用，含 QPainter 画的矢量图标）。
        class ToolButton : public QPushButton {
        public:
            explicit ToolButton(QWidget* parent = nullptr)
                : QPushButton(parent) {
                setFocusPolicy(Qt::NoFocus);
                setCursor(Qt::PointingHandCursor);
                // 压掉应用级 QSS 对 QPushButton 的边框/底色，只留图标
                setStyleSheet(QStringLiteral("QPushButton{border:none;background:transparent;}"));
            }
        };
    }

    class DisplayToolBar::PrivateData {
    public:
        QString             iconPrefix;
        QColor              background{ Qt::black };   // 默认与内置观感一致
        int                 iconSize = kDefaultIconSize;
        const IconProvider* provider = nullptr;
        Placement           placement = TopHorizontal;

        QBoxLayout*  box = nullptr;
        QPushButton* buttons[DisplayToolBar::ItemCount] = {};
        int          hoveredIndex = -1;
        QSpacerItem* tailSpacer = nullptr;   ///< 竖直排列时把按钮顶到顶部

        QIcon iconFor(int item, bool hovered) const {
            if (provider) return provider->icon(item, iconSize, hovered);

            const QString path = QStringLiteral("%1%2.png")
                .arg(iconPrefix, QString::fromLatin1(builtinIconName(item, hovered)));
            return QIcon(path);
        }

        void applyIcons() {
            for (int i = 0; i < DisplayToolBar::ItemCount; ++i) {
                if (!buttons[i]) continue;
                buttons[i]->setIcon(iconFor(i, hoveredIndex == i));
                buttons[i]->setIconSize(QSize(iconSize, iconSize));
                buttons[i]->setFixedSize(iconSize, iconSize);
            }
        }

        void applyBackground(QWidget* owner) {
            const QColor color = background.isValid() ? background : QColor(Qt::black);
            // 用具名选择器把背景写进样式表：本控件自己也带样式表（QToolTip 规则）时，
            // QStyleSheetStyle 会接管背景绘制，palette + autoFillBackground 不一定生效。
            owner->setStyleSheet(QStringLiteral(
                "QWidget#cyDisplayToolBar{background-color:%1;}"
                "QToolTip{background-color:white;color:black;}").arg(color.name()));
            owner->update();
        }

        void applyPlacement(QWidget* owner) {
            if (!box) return;

            if (tailSpacer) {
                box->removeItem(tailSpacer);
                delete tailSpacer;
                tailSpacer = nullptr;
            }

            box->setDirection(placement == TopHorizontal
                ? QBoxLayout::LeftToRight
                : QBoxLayout::TopToBottom);
            owner->setSizePolicy(placement == TopHorizontal
                ? QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed)
                : QSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding));

            if (placement == RightVertical) {
                // 竖直排列时按钮贴着顶部成组，别被均匀摊满整条高度
                tailSpacer = new QSpacerItem(0, 0, QSizePolicy::Minimum, QSizePolicy::Expanding);
                box->addSpacerItem(tailSpacer);
            }

            owner->updateGeometry();
        }
    };

    DisplayToolBar::DisplayToolBar(const QString& iconPrefix, QWidget* parent /*= nullptr*/)
        : QWidget(parent)
        , d(new PrivateData) {
        d->iconPrefix = iconPrefix;

        // 自定义 QWidget 必须显式开启，QSS 才会绘制；
        // 背景由 applyBackground() 写进具名样式表规则
        setObjectName(QStringLiteral("cyDisplayToolBar"));
        setAttribute(Qt::WA_StyledBackground, true);
        setAutoFillBackground(true);
        d->applyBackground(this);

        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        d->box = new QBoxLayout(QBoxLayout::LeftToRight, this);
        d->box->setContentsMargins(0, 0, 0, 0);
        d->box->setSpacing(0);

        for (int i = 0; i < ItemCount; ++i) {
            auto* btn = new ToolButton(this);
            btn->installEventFilter(this);
            d->buttons[i] = btn;
            d->box->addWidget(btn);
        }

        connect(d->buttons[ZoomIn], &QPushButton::clicked, this, &DisplayToolBar::zoomInRequested);
        connect(d->buttons[ZoomOut], &QPushButton::clicked, this, &DisplayToolBar::zoomOutRequested);
        connect(d->buttons[ZoomRaw], &QPushButton::clicked, this, &DisplayToolBar::zoomRawRequested);
        connect(d->buttons[ZoomFit], &QPushButton::clicked, this, &DisplayToolBar::zoomFitRequested);
        connect(d->buttons[FlipHorizontal], &QPushButton::clicked, this, &DisplayToolBar::flipHorizontalRequested);
        connect(d->buttons[FlipVertical], &QPushButton::clicked, this, &DisplayToolBar::flipVerticalRequested);

        d->applyIcons();
        d->applyPlacement(this);
        flushTrans();
    }

    DisplayToolBar::~DisplayToolBar() {
        delete d;
    }

    // -----------------------------------------------------------------------------

    void DisplayToolBar::setBackgroundColor(const QColor& color) {
        d->background = color;
        d->applyBackground(this);
    }

    QColor DisplayToolBar::backgroundColor() const {
        return d->background;
    }

    void DisplayToolBar::setIconSize(int size) {
        const int value = qBound(12, size, 64);
        if (d->iconSize == value) return;
        d->iconSize = value;
        d->applyIcons();
    }

    int DisplayToolBar::iconSize() const {
        return d->iconSize;
    }

    void DisplayToolBar::setIconProvider(const IconProvider* provider) {
        d->provider = provider;
        d->applyIcons();
    }

    void DisplayToolBar::setPlacement(Placement placement) {
        if (d->placement == placement) return;
        d->placement = placement;
        d->applyPlacement(this);
    }

    DisplayToolBar::Placement DisplayToolBar::placement() const {
        return d->placement;
    }

    bool DisplayToolBar::eventFilter(QObject* watched, QEvent* event) {
        const QEvent::Type type = event->type();
        if (type == QEvent::Enter || type == QEvent::Leave) {
            for (int i = 0; i < ItemCount; ++i) {
                if (watched != d->buttons[i]) continue;

                const bool hovered = (type == QEvent::Enter);
                d->hoveredIndex = hovered ? i : -1;
                // 只刷这一个按钮：图标由提供者按悬停态决定（通常是更亮的一版）
                d->buttons[i]->setIcon(d->iconFor(i, hovered));
                break;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    void DisplayToolBar::flushTrans() {
        d->buttons[ZoomIn]->setToolTip(tr("Zoom In"));
        d->buttons[ZoomOut]->setToolTip(tr("Zoom Out"));
        d->buttons[ZoomRaw]->setToolTip(tr("Actual Size"));
        d->buttons[ZoomFit]->setToolTip(tr("Fit to window"));
        d->buttons[FlipHorizontal]->setToolTip(tr("Flip Horizontal"));
        d->buttons[FlipVertical]->setToolTip(tr("Flip Vertical"));
    }
}
