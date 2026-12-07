/**
 * @file CyDisDrawItem.h
 * @brief 绘图模块的全局枚举、类型定义及工具函数。
 *
 * 本文件定义了整个绘图子系统的基础设施：
 * - ItemType：所有可绘制图形类型的枚举（包括 Point、Rectangle、Line、Ellipse、Polygon）。
 * - HandlePosition：图形编辑手柄的位置枚举（用于缩放/平移）。
 * - pathToMask：将 QPainterPath 转换为二值掩码图像的工具函数。
 * - drawItemIcon：根据 ItemType 生成对应的工具栏图标。
 *
 * 该文件被所有图形项类、工厂类及工具类包含，应保持轻量，避免引入具体类的依赖。
 */
#pragma once

#include "../DisplayTypes.h"

#include <vector>

#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QMenu>
#include <QUuid>
#include <QAction>
#include <QPainter>

namespace CyDisDrawItem {
    enum HandlePosition {
        TopLeft = 0, Top, TopRight,
        Left, Center, Right,
        BottomLeft, Bottom, BottomRight,
        Free,
    };

    QImage CYMEDIA_LIB pathToMask(const QPainterPath& scenePath, const QSize& imageSize);
    bool CYMEDIA_LIB pathToMask(const QPainterPath& scenePath, const QSize& imageSize, std::vector<uint8_t>& outMask);

    /**
     * @brief 只做栅格化，不重新分配/清零缓冲（供上层缓存掩码时增量刷新）。
     * @param outMask 必须是 imageSize 大小、调用方已按要求清零的缓冲。
     * @return 路径闭合且栅格化成功返回 true；未闭合/空路径返回 false。
     */
    bool CYMEDIA_LIB rasterizePathMask(const QPainterPath& scenePath, const QSize& imageSize, std::vector<uint8_t>& outMask);

    /**
     * @brief 直接把路径转成扫描线区间（不需要整幅掩码缓冲）。
     * @details 只在路径包围盒内分配一张灰度图并栅格化，然后逐行压成 `[x0,x1)`。
     *          4K 图下内存从 8MB（整幅掩码）降到 ROI 面积。
     * @param boundsOut 可选，返回实际使用的包围盒（已按图像范围裁剪）。
     * @param spansOut  输出区间，坐标为图像绝对坐标（不是包围盒局部坐标）。
     * @return 路径闭合且在图像内返回 true；未闭合/空路径/完全落在图像外返回 false。
     */
    bool CYMEDIA_LIB pathToSpans(const QPainterPath& scenePath, const QSize& imageSize,
        QRect* boundsOut, std::vector<CyMedia::RoiSpan>* spansOut);

    QPixmap CYMEDIA_LIB drawItemIcon(ItemType type, int size = 24, QColor color = Qt::black);
};
