#pragma once
#include "BaseItem.h"

namespace CyMediaAnnotation {
    class CyMediaDisLineItem_Menu_geo;
    class Item_Line : public BaseItem {
        Q_OBJECT

    public:
        explicit Item_Line(QGraphicsItem* parent = nullptr);
        ~Item_Line();

    public:
        //属性
        CyMediaAnnotation::Type annotationType() const override { return CyMediaAnnotation::Type::Line; }
        QRectF boundingRect() const override;
        QRect boundingRectInScene() const override;
        QPainterPath shape() const override;
        QPainterPath pathInScene() const override;
        void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;
        
        //更新形状
        void setBoundingRectInScene(const QPoint p1, const QPoint p2, bool needSignals = true) override;
        QLine lineInScene() const;
        /// 场景坐标下的两个端点（保留亚像素）。
        QLineF lineInSceneF() const;
        void setLineInScene(const QLine& line, bool needSignals = true);
        /// 保亚像素版本的设置入口（profile 取样用它，避免端点被取整后长度差 1~2px）。
        void setLineInSceneF(const QLineF& line, bool needSignals = true);
        void setPainterPathInScene(QPainterPath path, bool needSignals = true) override;

        /**
         * @brief 轴向判断（容差 1px，手画很难像素级精确）。
         * @return 1=竖直、2=水平、0=斜线；两个方向都在 1px 内（退化成一个点）按竖直处理。
         */
        int axisKind() const;
        /// `axis` 非空时写回 axisKind()；轴对齐返回 true。
        bool isAxisAligned(int* axis = nullptr) const;

    private:
        //绘制
        bool onDrawMouseEvent(QEvent::Type type, const QPointF& scenePos) override;
        bool isDrawFinished() const override;

        virtual QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;
        QPoint constrainToSceneByPos(const QPoint& pos) const override;
        bool changeByHandle(CyMediaAnnotation::HandlePosition handletype, int id, QPointF mousePos, QPointF delta)override;

        void createHandles();
        QPoint getHandlePos(CyMediaAnnotation::HandlePosition type, int id = 0)override;
        QPoint getHandlePosInScene(CyMediaAnnotation::HandlePosition type, int id = 0)override;
        //右键菜单
        void onContexMenu(ContextMenuType type, QGraphicsSceneContextMenuEvent* event) override;

    private:
        // 相对 item 中心的端点偏移，保留亚像素（场景坐标 = pos + offset）
        QPointF m_offsetP1;
        QPointF m_offsetP2;
        CyMediaDisLineItem_Menu_geo* m_Menu = nullptr;

        bool m_drawFinished = false;
        QPointF m_drawStartPos;
    };
};