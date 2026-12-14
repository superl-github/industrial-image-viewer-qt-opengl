#pragma once
#include <QObject>
#include <QList>
#include <QSize>
#include <QSet>
#include <QTimer>

#include "BaseItem.h"

namespace CyDisDrawItem {
    class CYMEDIA_LIB ItemManager : public QObject {
        Q_OBJECT

    public:
        explicit ItemManager(QGraphicsScene* scene, QObject* parent = nullptr);
        ~ItemManager();

        // 禁止拷贝
        ItemManager(const ItemManager&) = delete;
        ItemManager& operator=(const ItemManager&) = delete;

    public:signals:
		void itemAdded(QUuid id);
		void itemRemoved(QUuid id);
		void itemSelectionChanged(QUuid id, bool selected);
		/// 某个标注项的几何发生变化。
		/// @note 未开启 trackingGeometry() 时（默认）一次拖动/绘制结束发一次：
		///       同一轮事件循环内的重复变化（几何 setter + 预览结束）会合并；
		///       开启后拖动过程中按 ~60Hz 合并，避免逐帧刷爆消费者。
		void itemGeometryChanged(QUuid id);

    public:
        void flushTrans();

        bool trackingGeometry();
        void setTrackingGeometry(bool track);

        /// 标注线条宽度（屏幕像素，默认 1.0）。
        qreal lineWidth() const { return m_lineWidth; }
        /**
         * @brief 设置线条宽度：已存在的标注项立即应用，之后新建的项也用它。
         * @param width <=0 或非有限值按 1px 细线处理。
         */
        void setLineWidth(qreal width);

        void addItem(BaseItem* item);
        QUuid addItemByType(CyDisDrawItem::ItemType itemType);
        QUuid addItemByTypeWidthPath(CyDisDrawItem::ItemType itemType, QPainterPath path);
        void removeItem(BaseItem* item, bool needSignal = true);
        void removeItem(QUuid id, bool needSignal = true);
        void sendRemove(QUuid id);
        void clearAll();

        int itemCount();
        BaseItem* getItem(QUuid id);

        const QList<BaseItem*>& items() { return m_items; }
        QUuid selectedItem() const;
        QUuid getLastItem();

        /**
         * @brief 把指定图元序列化成面板可直接消费的 ROI 快照。
         * @param imageSize 当前图像尺寸；用于把 path 栅格化成扫描线区间。
         * @return 图元存在返回 true；不存在返回 false 且 out 为空快照。
         * @note 必须在 GUI 线程调用（读取 QGraphicsItem 几何）。
         */
        bool roiSnapshot(QUuid id, const QSize& imageSize, CyMedia::CyMediaRoiSnapshot* out);

        QGraphicsScene* scene() const { return m_scene; }

    private slots:
        void onItemSelectionChanged();
        void onItemRemoveClicked(QUuid id);
        void onItemGeometryChanged();
        void flushItemGeometryChanged();

    private:
        static constexpr int kGeometryThrottleMs = 16;

        QList<BaseItem*> m_items;
        QMap<QUuid, BaseItem*> mIdAndItemMap;

        QGraphicsScene* m_scene = nullptr;
        BaseItem* m_selectedItem = nullptr;

        bool m_trackingGeometryChange = false;
        /// 新建标注项的默认线宽（屏幕像素）。
        qreal m_lineWidth = 1.0;

        /// 合并窗口内的待发几何变化（占位 60Hz；同一项只记一次）
        QSet<QUuid> m_pendingGeometry;
        QTimer m_geometryTimer;

        /// ROI 快照版本号：每次取快照自增，避免面板误用旧缓存。
        quint64 m_roiRevision = 0;
    };
}
