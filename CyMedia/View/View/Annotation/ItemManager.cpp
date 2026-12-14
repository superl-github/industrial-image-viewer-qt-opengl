#include "ItemManager.h"
#include "ItemFactory.h"
#include "common/CyMediaLog.h"

#include <cmath>

namespace CyDisDrawItem {
    //====== class CyDisDrawItem::ItemManager ======
    ItemManager::ItemManager(QGraphicsScene* scene, QObject* parent /*= nullptr*/)
        : QObject(parent)
        , m_scene(scene) {
        if (!m_scene) {
            CyMediaLog::instance().log_printf_Error(
                "[Annotation] ItemManager created with null scene, item operations are disabled");
        }
        // 拖动时按 ~60Hz 合并几何变化，而不是每个鼠标移动事件都转发一次
        m_geometryTimer.setSingleShot(true);
        m_geometryTimer.setInterval(kGeometryThrottleMs);
        connect(&m_geometryTimer, &QTimer::timeout,
            this, &ItemManager::flushItemGeometryChanged);
    }

    ItemManager::~ItemManager() {
        clearAll();
    }

	void ItemManager::flushTrans() {
        ;
	}

    bool ItemManager::trackingGeometry() {
        return m_trackingGeometryChange;
    }

    void ItemManager::setTrackingGeometry(bool track) {
        if (m_trackingGeometryChange != track) {
            m_trackingGeometryChange = track;
            for (auto item : m_items) {
                item->setTrackingGeometry(m_trackingGeometryChange);
            }
        }
    }

    void ItemManager::setLineWidth(qreal width) {
        // 与 BaseItem::setLineWidth 同一套归一化：非法值按 1px 细线
        const qreal value = (width > 0.0 && std::isfinite(width)) ? width : 1.0;
        if (qFuzzyCompare(m_lineWidth, value)) return;

        m_lineWidth = value;
        // setLineWidth 的语义是"当前+以后"，因此清掉"只影响新项"的覆盖。
        m_newItemLineWidth = -1.0;
        for (auto* item : m_items) {
            item->setLineWidth(value);
        }
    }

    void ItemManager::setNewItemColor(const QColor& color) {
        m_newItemColor = color;
    }

    void ItemManager::setNewItemLineWidth(qreal width) {
        m_newItemLineWidth = (width > 0.0 && std::isfinite(width)) ? width : 1.0;
    }

    qreal ItemManager::newItemLineWidth() const {
        return m_newItemLineWidth > 0.0 ? m_newItemLineWidth : m_lineWidth;
    }

    void ItemManager::addItem(BaseItem* item) {
        if (!item) return;
        if (!m_scene) {
            CyMediaLog::instance().log_printf_Error(
                "[Annotation] addItem failed: scene is null");
            delete item;
            return;
        }
        if (m_items.contains(item)) return;

        item->setTrackingGeometry(m_trackingGeometryChange);
        // 新建项沿用管理器当前线宽；显式设置过 newItemLineWidth 时优先。
        // 颜色同时覆盖选中/未选中，两者使用同一颜色。
        item->setLineWidth(newItemLineWidth());
        if (m_newItemColor.isValid()) {
            item->setUnSelectedContourColor(m_newItemColor);
            item->setSelectedContourColor(m_newItemColor);
        }
        // 添加到场景
        if (item->scene() != m_scene) {
            if (item->scene()) {
                item->scene()->removeItem(item);
            }
            m_scene->addItem(item);
        }


        // 加入管理列表
        m_items.append(item);
        mIdAndItemMap[item->id()] = item;

        // 监听选中状态变化
        connect(item, &BaseItem::selectedChanged,
            this, &ItemManager::onItemSelectionChanged,
            Qt::UniqueConnection);
        //处理删除事件
		connect(item, &BaseItem::removeThis,
			this, &ItemManager::onItemRemoveClicked,
			Qt::UniqueConnection);
        // 几何变化统一从管理器转发给外部
        connect(item, &BaseItem::geometryChanged,
            this, &ItemManager::onItemGeometryChanged,
            Qt::UniqueConnection);

        emit itemAdded(item->id());
    }

    QUuid ItemManager::addItemByType(CyDisDrawItem::ItemType itemType) {
        auto tempItem = ItemFactory::createItem(itemType);
        if (!tempItem) {
            CyMediaLog::instance().log_printf_Error(
                "[Annotation] create item failed: unsupported type %d", int(itemType));
            return QUuid();
        }
        if (!m_scene) {
            CyMediaLog::instance().log_printf_Error(
                "[Annotation] addItem failed: scene is null");
            delete tempItem;
            return QUuid();
        }
        addItem(tempItem);
        return tempItem->id();
	}

	QUuid ItemManager::addItemByTypeWidthPath(CyDisDrawItem::ItemType itemType, QPainterPath path) {
        BaseItem* tempItem = nullptr;
        //查找是否有相同Item
        for (auto item : m_items) {
            if (item->itemType() == itemType && item->pathInScene() == path) {
                CyMediaLog::instance().log_printf_Debug(
                    "[Annotation] duplicate item reused: type=%d id=%s",
                    int(itemType), item->id().toString().toUtf8().constData());
                return item->id();
            }
        }
        tempItem = ItemFactory::createItem(itemType);
        if (tempItem) {
            if (!m_scene) {
                CyMediaLog::instance().log_printf_Error(
                    "[Annotation] addItem(path) failed: scene is null");
                delete tempItem;
                return QUuid();
            }
            tempItem->setPainterPathInScene(path);
            addItem(tempItem);
            return tempItem->id();
        }
        CyMediaLog::instance().log_printf_Error(
            "[Annotation] create item failed: unsupported type %d", int(itemType));
        return QUuid();
	}

	void ItemManager::removeItem(BaseItem* item, bool needSignal/* = true*/) {
        if (!item || !m_items.contains(item)) return;
        if (!m_scene) {
            CyMediaLog::instance().log_printf_Error(
                "[Annotation] removeItem(%s) failed: scene is null",
                item->id().toString().toUtf8().constData());
            return;
        }

        m_scene->removeItem(item);
        mIdAndItemMap.remove(item->id());
        m_items.removeOne(item);
        disconnect(item, &BaseItem::selectedChanged, this, nullptr);
        disconnect(item, &BaseItem::geometryChanged, this, nullptr);
        m_pendingGeometry.remove(item->id());
        if (m_pendingGeometry.isEmpty()) m_geometryTimer.stop();

        // 如果是当前选中项，清空
        if (m_selectedItem == item) m_selectedItem = nullptr;

        if (needSignal) emit itemRemoved(item->id());

        emit itemSelectionChanged(item->id(), false);
        item->deleteLater();
    }

	void ItemManager::removeItem(QUuid id, bool needSignal /*= true*/) {
        auto item = getItem(id);
        if (item) {
            removeItem(item);
        }
	}

	void ItemManager::sendRemove(QUuid id) {
        emit itemRemoved(id);
    }

    void ItemManager::clearAll() {
        mIdAndItemMap.clear();
		for (auto* item : m_items) {
            disconnect(item, &BaseItem::selectedChanged, this, nullptr);
			item->setSelected(false);
		}
        m_pendingGeometry.clear();
        m_geometryTimer.stop();

        for (auto* item : m_items) {
            if (m_scene) m_scene->removeItem(item);
        }

        for (auto* item : m_items) {
            emit itemRemoved(item->id());
            item->deleteLater();
        }

        m_items.clear();
        
        m_selectedItem = nullptr;
    }

	int ItemManager::itemCount() {
        return m_items.count();
	}

	CyDisDrawItem::BaseItem* ItemManager::getItem(QUuid id) {
        auto it = mIdAndItemMap.find(id);
        if (it == mIdAndItemMap.end()) {
            return nullptr;
        }
        else {
            return it.value();
        }
    }

    QUuid ItemManager::selectedItem() const {
        return m_selectedItem ? m_selectedItem->id() : QUuid();
    }

    QUuid ItemManager::getLastItem() {
        if (m_items.size() <= 0) return QUuid();
        else return m_items[m_items.size() - 1]->id();
    }

    bool ItemManager::roiSnapshot(QUuid id, const QSize& imageSize, CyMedia::CyMediaRoiSnapshot* out) {
        if (!out) return false;
        *out = CyMedia::CyMediaRoiSnapshot();

        BaseItem* item = getItem(id);
        if (!item) return false;

        out->type = item->itemType();
        out->point = item->pos();
        out->path = item->pathInScene();
        out->preview = item->isPreViewMode();
        out->imageSize = imageSize;
        out->revision = ++m_roiRevision;

        // 点/线走采样/剖面，不需要区域扫描线；预览态也不参与统计。
        if (out->type == ItemType::Invalid
            || out->type == ItemType::Point
            || out->type == ItemType::Line
            || out->preview
            || out->path.isEmpty()
            || imageSize.width() <= 0
            || imageSize.height() <= 0) {
            return true;
        }

        pathToSpans(out->path, imageSize, nullptr, &out->spans);
        return true;
    }

    void ItemManager::onItemSelectionChanged() {
        BaseItem* senderItem = qobject_cast<CyDisDrawItem::BaseItem*>(sender());
        if (!senderItem) return;

        if (senderItem->isSelected()) {
            if (m_selectedItem && m_selectedItem != senderItem) {
                m_selectedItem->setSelected(false);
            }
            m_selectedItem = senderItem;
            emit itemSelectionChanged(senderItem->id(), true);
        }
        else if (m_selectedItem == senderItem) {
            m_selectedItem = nullptr;
            emit itemSelectionChanged(senderItem->id(), false);
        }
    }

	void ItemManager::onItemRemoveClicked(QUuid id) {
        removeItem(id, true);
	}

    void ItemManager::onItemGeometryChanged() {
        BaseItem* senderItem = qobject_cast<BaseItem*>(sender());
        if (!senderItem) return;

        const QUuid id = senderItem->id();
        m_pendingGeometry.insert(id);
        if (!m_geometryTimer.isActive()) {
            // 默认模式：拖动/绘制结束时同一轮事件循环里可能来两次（几何 setter + 预览结束），
            // 用 0ms 定时器合并到下一轮，保证"一次拖动一次事件"；
            // 实时跟踪模式：每个鼠标移动都来一次，限到 ~60Hz。
            m_geometryTimer.start(m_trackingGeometryChange ? kGeometryThrottleMs : 0);
        }
    }

    void ItemManager::flushItemGeometryChanged() {
        if (m_pendingGeometry.isEmpty()) return;

        const QSet<QUuid> pending = m_pendingGeometry;
        m_pendingGeometry.clear();
        for (const QUuid& id : pending) {
            emit itemGeometryChanged(id);
        }
    }

}
