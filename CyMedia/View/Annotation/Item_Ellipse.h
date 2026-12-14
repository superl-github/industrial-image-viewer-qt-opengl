#pragma once
#include "BaseItem.h"
#include <QVector>

namespace CyMediaAnnotation {
    class Item_Ellipse : public BaseItem {
        Q_OBJECT

    public:
        explicit Item_Ellipse(QGraphicsItem* parent = nullptr);

    public:
        //属性
        CyMediaAnnotation::Type annotationType() const override { return CyMediaAnnotation::Type::Ellipse; }
        QRectF boundingRect() const override;
        QRect boundingRectInScene() const override;
        QPainterPath shape() const override;
        QPainterPath pathInScene() const;
        void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;
        
        //更新形状
        void setBoundingRectInScene(const QPoint p1, const QPoint p2, bool needSignals = true) override;
        void setPainterPathInScene(QPainterPath path, bool needSignals = true) override;

    private:
        // 绘制过程事件接口
        bool onDrawMouseEvent(QEvent::Type type, const QPointF& scenePos) override;
        bool isDrawFinished() const override;
        QPoint constrainToSceneByPos(const QPoint& pos) const override;
        bool changeByHandle(CyMediaAnnotation::HandlePosition handletype, int id, QPointF mousePos, QPointF delta) override;
        void createHandles();
        QPoint getHandlePos(CyMediaAnnotation::HandlePosition type, int id = 0) override;
        QPoint getHandlePosInScene(CyMediaAnnotation::HandlePosition type, int id = 0) override;
        QRect constrainToSceneByPos(const QRect& r) const;
        //右键菜单
        void onContexMenu(ContextMenuType type, QGraphicsSceneContextMenuEvent* event) override;

    private:
        QRect m_localRect;
        QSize m_MinSize{ 10, 10 };

        // 绘制过程状态
        bool m_drawFinished = false;
        QPointF m_drawStartPos;

        QPointF projectToEllipse(const QPointF& rectCorner, const QRectF& rect);
        static bool isCornerHandle(CyMediaAnnotation::HandlePosition type);
    };
}