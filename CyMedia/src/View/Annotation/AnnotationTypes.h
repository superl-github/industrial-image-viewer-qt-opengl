/**
 * @file AnnotationTypes.h
 * @brief 标注模块对外暴露的值类型（不依赖 QGraphicsItem / 标注实现）。
 * @ingroup Display
 *
 * @details
 *  安装出来的 SDK 只应看到"用什么描述一个标注"，而不是 `BaseItem` 及其子类。
 *  本头文件集中放公共标注词汇：
 *
 *  - `CyDisDrawItem::ItemType`：标注形状（定义在 `View/DisplayTypes.h`，随本头文件一并可见）；
 *  - `CyDisDrawItem::AnnotationId`：标注项句柄（`QUuid` 的别名）；
 *  - `CyDisDrawItem::RoiGeometry`：ROI 的纯几何描述（类型 + 点 + 路径）；
 *  - `CyDisDrawItem::AnnotationStyle`：标注的颜色样式。
 *
 *  @note 这里只有值类型、不含行为；标注的创建/删除仍走门面的 UUID API，
 *        几何变化通过 `ItemManager` 的信号通知。
 */
#pragma once

#include "../DisplayTypes.h"

#include <QColor>
#include <QPainterPath>
#include <QPointF>
#include <QUuid>

namespace CyDisDrawItem {
    /// 标注项的唯一标识（与 `QUuid` 同一类型，仅用于公共 API 表达语义）。
    using AnnotationId = QUuid;

    /// ROI 的纯几何描述：图形类型 + 点模式坐标 + 区域/线段路径（场景坐标）。
    struct RoiGeometry {
        ItemType type = ItemType::Invalid; ///< 图形类型；`Invalid` 表示无 ROI
        QPointF point;                     ///< 点模式的场景坐标
        QPainterPath path;                 ///< 区域/线段在场景坐标下的路径
    };

    /// 标注的颜色样式。
    struct AnnotationStyle {
        QColor contourColor = QColor(128, 128, 128);         ///< 未选中轮廓色
        QColor selectedContourColor = QColor(0x2a, 0xa3, 0xc6); ///< 选中轮廓色
        QColor handleColor = Qt::white;                      ///< 控制手柄颜色
    };
}
