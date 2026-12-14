// ResizableRectItem.cpp
#include "Item_Rect.h"

#include <QPen>
#include <QBrush>
#include <QLabel>
#include <QSpinBox>
#include <QPushButton>
#include <QLayout>
#include <QFormLayout>

namespace CyMediaAnnotation {
    class CyMediaDisRectItem_Menu_geo : public QDialog {
        Q_OBJECT

    public:
        CyMediaDisRectItem_Menu_geo(QWidget* parent = nullptr);

    public:
        void setPara(QRectF current, QRectF max);
        QRect getSetRect();

        void flushTrans();
    private:
        void initGUI();

        QLabel* m_Xlabel = nullptr;
        QLabel* m_Ylabel = nullptr;
        QLabel* m_Wlabel = nullptr;
        QLabel* m_Hlabel = nullptr;

        QSpinBox* m_XBox = nullptr;
        QSpinBox* m_YBox = nullptr;
        QSpinBox* m_WBox = nullptr;
        QSpinBox* m_HBox = nullptr;

        QPushButton* m_OkBtn = nullptr;
        QPushButton* m_CancelBtn = nullptr;
    };

    Item_Rect::Item_Rect(QGraphicsItem* parent /*= nullptr*/)
        : BaseItem(parent) {
        //m_MinSize = QSize(HandleItem::handleSize() * 3, HandleItem::handleSize() * 3);
        m_MinSize = QSize(5, 5);
        m_localRect = { 0, 0, 100, 50 };
        setPos(0, 0); // 初始位置
        createHandles();
        updateHandles();
    }

    QRectF Item_Rect::boundingRect() const {

        return m_localRect; // 返回本地坐标系的矩形 
    }

    QRect Item_Rect::boundingRectInScene() const {
        auto pos_I = pos().toPoint();
        return QRect(pos_I.x(), pos_I.y(), m_localRect.width(), m_localRect.height());
    }

    QPainterPath Item_Rect::shape() const {
        QPainterPath path;
        path.addRect(m_localRect);
        return path;
    }

    QPainterPath Item_Rect::pathInScene() const {
        return mapToScene(shape());
    }

    void Item_Rect::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) {
        Q_UNUSED(option);
        Q_UNUSED(widget);

        painter->setRenderHint(QPainter::Antialiasing);
        // 边框颜色/线宽/预览虚线统一由 BaseItem::contourPen() 决定
        painter->setPen(contourPen());
        painter->setBrush(Qt::transparent); // 填充颜色 
        painter->drawRect(m_localRect); // 绘制本地矩形 

        // 绘制中心点
        // painter->drawEllipse(m_localRect.center(), 2, 2);
    }

    void Item_Rect::setBoundingRectInScene(const QPoint p1, const QPoint p2, bool needSignals/* = true*/) {
        //约束不越界
        QRect sceneRect(p1, p2);
        QRect newRect = constrainToSceneByPos(sceneRect);

        // prepareGeometryChange 必须在包围盒变化之前调用，否则场景更新区域按旧包围盒计算会留下拖影
        prepareGeometryChange();
        m_localRect = QRect(0, 0, newRect.width(), newRect.height());
        setPos(newRect.topLeft());
        updateHandles();
        update(); // 触发重绘

        if (needSignals) {
            emit geometryChanged();
        }
    }

    void Item_Rect::setPainterPathInScene(QPainterPath path, bool needSignals /*= true*/) {
        // 从场景路径获取包围盒
        QRect sceneRect = path.boundingRect().toRect();
        QRect newRect = constrainToSceneByPos(sceneRect);
        prepareGeometryChange();
        m_localRect = QRect(0, 0, newRect.width(), newRect.height());
        setPos(newRect.topLeft());
        updateHandles();
        update(); // 触发重绘
        if (needSignals) {
            emit geometryChanged();
        }
    }

    bool Item_Rect::onDrawMouseEvent(QEvent::Type type, const QPointF& scenePos) {
        if (type == QEvent::MouseButtonPress) {
            m_drawStartPos = scenePos;
            return true;
        }
        else if (type == QEvent::MouseMove) {
            setBoundingRectInScene(m_drawStartPos.toPoint(), scenePos.toPoint(), false);
            return true;
        }
        else if (type == QEvent::MouseButtonRelease) {
            setBoundingRectInScene(m_drawStartPos.toPoint(), scenePos.toPoint(), true);
            m_drawFinished = true;
            return true;
        }
        return false;
    }

    bool Item_Rect::isDrawFinished() const {
        return m_drawFinished;
    }

    QPoint Item_Rect::constrainToSceneByPos(const QPoint& pos) const {
        if (!scene())
            return pos;

        QSize scenSize = scene()->sceneRect().toRect().size();

        int32_t newLeft = std::clamp(pos.x(), 0, scenSize.width() - m_localRect.width());
        int32_t newTop = std::clamp(pos.y(), 0, scenSize.height() - m_localRect.height());

        QPoint newPos(newLeft, newTop);

        return std::move(newPos);
    }

    bool Item_Rect::changeByHandle(CyMediaAnnotation::HandlePosition handletype, int id, QPointF mousePos, QPointF delta) {
        if (!scene()) return false;
        Q_UNUSED(id);
        ////判断增量
        //if (abs(delta.x()) < 1.0 &&
        //    abs(delta.y()) < 1.0) {
        //    return false;
        //}
        QPoint mousePos_I = mousePos.toPoint();
        QRect currentSceneRect = boundingRectInScene();
        QSize scenSize = scene()->sceneRect().toRect().size();
        int32_t newLeft = currentSceneRect.x();
        int32_t newTop = currentSceneRect.y();
        int32_t newRight = currentSceneRect.x() + currentSceneRect.width();
        int32_t newBottom = currentSceneRect.y() + currentSceneRect.height();

        if (handletype == CyMediaAnnotation::Center) {
            // 平移模式：整个矩形移动
            newLeft += delta.x();
            newTop += delta.y();
            newRight += delta.x();
            newBottom += delta.y();
        }
        else {
            // 缩放模式：根据手柄调整对应边
            switch (handletype) {
            case CyMediaAnnotation::TopLeft:     newLeft = mousePos_I.x(); newTop = mousePos_I.y(); break;
            case CyMediaAnnotation::Top:         newTop = mousePos_I.y(); break;
            case CyMediaAnnotation::TopRight:    newRight = mousePos_I.x(); newTop = mousePos_I.y(); break;
            case CyMediaAnnotation::Left:        newLeft = mousePos_I.x(); break;
            case CyMediaAnnotation::Right:       newRight = mousePos_I.x(); break;
            case CyMediaAnnotation::BottomLeft:  newLeft = mousePos_I.x(); newBottom = mousePos_I.y(); break;
            case CyMediaAnnotation::Bottom:      newBottom = mousePos_I.y(); break;
            case CyMediaAnnotation::BottomRight: newRight = mousePos_I.x(); newBottom = mousePos_I.y(); break;
            default: break;
            }
        }
        setBoundingRectInScene(QPoint(newLeft, newTop), QPoint(newRight, newBottom), false);
        return true;
    }

    void Item_Rect::createHandles() {
        static const QList<CyMediaAnnotation::HandlePosition> positions = {
            CyMediaAnnotation::TopLeft,
            CyMediaAnnotation::Top,
            CyMediaAnnotation::TopRight,
            CyMediaAnnotation::Left,
            /*CyMediaDisHandleItem::Center,*/
            CyMediaAnnotation::Right,
            CyMediaAnnotation::BottomLeft,
            CyMediaAnnotation::Bottom,
            CyMediaAnnotation::BottomRight
        };

        for (auto pos : positions) {
            auto* handle = new HandleItem(pos, this);
            m_handles.append(handle);
        }
        setHandlesVisible(m_handlesVisible);
    }

    QPoint Item_Rect::getHandlePos(CyMediaAnnotation::HandlePosition type, int id) {
        Q_UNUSED(id);
        int32_t l = 0;
        int32_t t = 0;
        int32_t r = m_localRect.width();
        int32_t b = m_localRect.height();

        switch (type) {
        case CyMediaAnnotation::TopLeft: return QPoint(l, t);
        case CyMediaAnnotation::Top: return QPoint((l + r) / 2, t);
        case CyMediaAnnotation::TopRight: return QPoint(r, t);
        case CyMediaAnnotation::Left: return QPoint(l, (t + b) / 2);
        case CyMediaAnnotation::Center: break;
        case CyMediaAnnotation::Right: return QPoint(r, (t + b) / 2);
        case CyMediaAnnotation::BottomLeft: return QPoint(l, b);
        case CyMediaAnnotation::Bottom: return QPoint((l + r) / 2, b);
        case CyMediaAnnotation::BottomRight: return QPoint(r, b);
        default:
            break;
        }

        return QPoint(0, 0);
    }

    QPoint Item_Rect::getHandlePosInScene(CyMediaAnnotation::HandlePosition type, int id) {
        Q_UNUSED(id);
        int32_t l = 0;
        int32_t t = 0;
        int32_t r = m_localRect.width();
        int32_t b = m_localRect.height();

        switch (type) {
        case CyMediaAnnotation::TopLeft: return mapToScene(QPointF(l, t)).toPoint();
        case CyMediaAnnotation::Top: return mapToScene(QPointF((l + r) / 2, t)).toPoint();
        case CyMediaAnnotation::TopRight: return mapToScene(QPointF(r, t)).toPoint();
        case CyMediaAnnotation::Left: return mapToScene(QPointF(l, (t + b) / 2)).toPoint();
        case CyMediaAnnotation::Center: break;
        case CyMediaAnnotation::Right: return mapToScene(QPointF(r, (t + b) / 2)).toPoint();
        case CyMediaAnnotation::BottomLeft: return mapToScene(QPointF(l, b)).toPoint();
        case CyMediaAnnotation::Bottom: return mapToScene(QPointF((l + r) / 2, b)).toPoint();
        case CyMediaAnnotation::BottomRight: return mapToScene(QPointF(r, b)).toPoint();
        default:
            break;
        }

        return pos().toPoint();
    }

	void Item_Rect::onContexMenu(ContextMenuType type, QGraphicsSceneContextMenuEvent* event) {
		switch (type) {
		    case CyMediaAnnotation::BaseItem::Contex_Geometric: {
			    CyMediaDisRectItem_Menu_geo menuW;
			    menuW.flushTrans();
			    menuW.setWindowTitle(getContextStr(type));
                auto size = scene()->sceneRect().size();
			    menuW.setPara(
				    boundingRectInScene(),
                    QRect(size.width() - m_MinSize.width(), 
                        size.height() - m_MinSize.height(), 
                        size.width(),
                        size.height()));
			    auto sel = menuW.exec();
			    if (sel == menuW.Accepted) {
				    auto setRect = menuW.getSetRect();
				    setBoundingRectInScene(setRect.topLeft(), setRect.bottomRight());
			    }
		    }break;

		    case CyMediaAnnotation::BaseItem::Contex_Delete: {
				this->setEnabled(false);
				emit removeThis(m_id);
		    }break;
		}
    }

    QRect Item_Rect::constrainToSceneByPos(const QRect& r) const {
        if (!scene())
            return r;

        QSize scenSize = scene()->sceneRect().toRect().size();

        int32_t newLeft = std::clamp(r.x(), 0, scenSize.width() - m_MinSize.width());
        int32_t newTop = std::clamp(r.y(), 0, scenSize.height() - m_MinSize.height());
        int32_t newRight = std::clamp(r.right(), newLeft + m_MinSize.width(), scenSize.width());
        int32_t newBottom = std::clamp(r.bottom(), newTop + m_MinSize.height(), scenSize.height());

        QRect newSceneRect(newLeft, newTop, newRight - newLeft, newBottom - newTop);

        return newSceneRect;
    }




    CyMediaDisRectItem_Menu_geo::CyMediaDisRectItem_Menu_geo(QWidget* parent /*= nullptr*/)
        : QDialog(parent) {
        initGUI();
    }

    void CyMediaDisRectItem_Menu_geo::setPara(QRectF current, QRectF max) {
        m_XBox->setMaximum(max.x());
        m_XBox->setValue(current.x());

        m_YBox->setMaximum(max.y());
        m_YBox->setValue(current.y());

        m_WBox->setMaximum(max.width());
        m_WBox->setValue(current.width());

        m_HBox->setMaximum(max.height());
        m_HBox->setValue(current.height());
    }

    QRect CyMediaDisRectItem_Menu_geo::getSetRect() {
        return QRect{
            m_XBox->value(),
            m_YBox->value(),
            m_WBox->value(),
            m_HBox->value() };
    }

    void CyMediaDisRectItem_Menu_geo::flushTrans() {
        m_Xlabel->setText("x");
        m_Ylabel->setText("y");
        m_Wlabel->setText(tr("width"));
        m_Hlabel->setText(tr("height"));

        m_OkBtn->setText(tr("confirm"));
        m_CancelBtn->setText(tr("cancel"));
    }

    void CyMediaDisRectItem_Menu_geo::initGUI() {
        m_Xlabel = new QLabel(this);
        m_Ylabel = new QLabel(this);
        m_Wlabel = new QLabel(this);
        m_Hlabel = new QLabel(this);

        m_XBox = new QSpinBox(this);
        m_YBox = new QSpinBox(this);
        m_WBox = new QSpinBox(this);
        m_HBox = new QSpinBox(this);

        m_OkBtn = new QPushButton(this);
        m_CancelBtn = new QPushButton(this);

        QFormLayout* propertyLayout = new QFormLayout();
        propertyLayout->setWidget(0, QFormLayout::LabelRole, m_Xlabel);
        propertyLayout->setWidget(1, QFormLayout::LabelRole, m_Ylabel);
        propertyLayout->setWidget(2, QFormLayout::LabelRole, m_Wlabel);
        propertyLayout->setWidget(3, QFormLayout::LabelRole, m_Hlabel);

        propertyLayout->setWidget(0, QFormLayout::FieldRole, m_XBox);
        propertyLayout->setWidget(1, QFormLayout::FieldRole, m_YBox);
        propertyLayout->setWidget(2, QFormLayout::FieldRole, m_WBox);
        propertyLayout->setWidget(3, QFormLayout::FieldRole, m_HBox);

        QHBoxLayout* BtnLayout = new QHBoxLayout();
        BtnLayout->addWidget(m_OkBtn);
        BtnLayout->addWidget(m_CancelBtn);

        QVBoxLayout* mainLayout = new QVBoxLayout(this);
        mainLayout->addLayout(propertyLayout);
        mainLayout->addItem(new QSpacerItem(20, 20, QSizePolicy::Minimum, QSizePolicy::Expanding));
        mainLayout->addLayout(BtnLayout);

        flushTrans();

        connect(m_OkBtn, &QPushButton::clicked, this, [this]() {
            this->accept();
            });
        connect(m_CancelBtn, &QPushButton::clicked, this, [this]() {
            this->reject();
            });
    }
}
#include "Item_Rect.moc"
