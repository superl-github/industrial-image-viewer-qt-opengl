/**
 * @file DisplayTypes.h
 * @brief CyMedia 显示模块的轻量公共类型（不依赖 QGraphics / OpenGL）。
 * @ingroup Display
 *
 * @details
 *  该头文件只包含图像显示 API 需要的枚举和简单值类型，保持
 *  显示公共头轻量、可被非 UI 模块安全包含。
 *
 *  - `CyDisDrawItem::ItemType`：图形标注类型，供显示控件与业务层共享。
 *  - `CyMedia::StretchRange`：灰度拉伸区间，供拉伸控件/处理管线共享。
 *
 *  @note 该头文件保持 C++/QtCore 级别依赖，可被非 UI 模块安全包含。
 */
#pragma once

#include "common/ImageTypes.h"

#include <QPainterPath>
#include <QPointF>
#include <QSize>
#include <QString>
#include <QUuid>

#include <cstdint>
#include <functional>
#include <vector>

namespace CyMediaAnnotation {
    /**
     * @brief 可绘制的图形标注类型。
     * @details `Invalid` 表示未激活绘制；其余值对应点、矩形、线、椭圆、多边形。
     */
    enum Type {
        Invalid = 0, ///< 未激活 / 取消绘制
        Point,       ///< 点
        Rectangle,   ///< 矩形
        Line,        ///< 线
        Ellipse,     ///< 椭圆
        Polygon,     ///< 多边形
        // Text, Image ... 预留
    };

    /// 标注项的唯一标识（与 QUuid 同一类型，仅用于公共 API 表达语义）。
    using AnnotationId = QUuid;
}

namespace CyMedia {
    /**
     * @brief 灰度/对比度拉伸区间。
     * @details `start`、`end` 为拉伸输入范围，`max` 为当前位深允许的最大值。
     */
    struct StretchRange {
        int32_t start = 0; ///< 拉伸起点
        int32_t end = 0;   ///< 拉伸终点
        int32_t max = 0;   ///< 位深上限（例如 8bit 为 255）
    };

    /**
     * @brief 当前 ROI 的值快照（GUI 线程写入、图像工作线程读取）。
     * @details 面板不再访问 QGraphicsItem：几何、预览态与扫描线区间都由
     *          `CyDisDrawItem::ItemManager::roiSnapshot()` 序列化后推入。
     *          `spans` 是按 `imageSize` 预算好的 ROI 行区间；尺寸变化后需要重取快照。
     */
    struct CyMediaRoiSnapshot {
        CyMediaAnnotation::Type type = CyMediaAnnotation::Type::Invalid;
        QPointF point;                       ///< 点模式的场景坐标
        QPainterPath path;                   ///< 区域/线段的场景路径
        QSize imageSize;                     ///< spans 对应的图像尺寸
        std::vector<CyMedia::RoiSpan> spans; ///< ROI 扫描线区间（区域模式）
        bool preview = false;                ///< 是否仍在绘制中（预览态不参与统计）
        quint64 revision = 0;                ///< 每次推送自增，供缓存失效判断
    };

    /**
     * @brief 图像处理完成回调。
     * @details 参数依次为：处理后的图像信息、数据指针、用户上下文。
     *          回调在工作线程中执行，data 仅在回调期间有效。
     */
    using ImageFrameCallback = std::function<void(const ImageShowInfo&, const uint8_t*, void*)>;

    /**
     * @brief 像素格式枚举转可读字符串（如 "MONO10P"）。
     * @note 与显示控件解耦的纯函数，供菜单/日志复用。
     */
    inline QString pixelFormatString(CyMedia::ePixType format) {
        switch (format) {
            case CyMedia::MONO: return QStringLiteral("MONO");
            case CyMedia::MONO10P: return QStringLiteral("MONO10P");
            case CyMedia::MONO10P_GVSP: return QStringLiteral("MONO10P_GVSP");
            case CyMedia::MONO12P: return QStringLiteral("MONO12P");
            case CyMedia::MONO12P_GVSP: return QStringLiteral("MONO12P_GVSP");
            case CyMedia::MONO_OVERSIZE: return QStringLiteral("CMONO_OVERSIZE");
            case CyMedia::RGB: return QStringLiteral("RGB");
            case CyMedia::RGBA: return QStringLiteral("RGBA");
            case CyMedia::BGR: return QStringLiteral("BGR");
            case CyMedia::BAYERGR: return QStringLiteral("BAYER GRBG");
            case CyMedia::BAYERBG: return QStringLiteral("BAYER BGGR");
            case CyMedia::BAYERGB: return QStringLiteral("BAYER GBRG");
            case CyMedia::BAYERRG: return QStringLiteral("BAYER RGGB");
            case CyMedia::FOURCC_YUY2: return QStringLiteral("YUYV422");
            case CyMedia::FOURCC_YVYU: return QStringLiteral("YVYU422");
            case CyMedia::FOURCC_I422: return QStringLiteral("YUV422P");
            case CyMedia::FOURCC_YV16: return QStringLiteral("YVU422P");
            case CyMedia::FOURCC_I420: return QStringLiteral("YUV420P");
            case CyMedia::FOURCC_YV12: return QStringLiteral("YVU420P");
            case CyMedia::FOURCC_NV12: return QStringLiteral("YUV420SP");
            case CyMedia::FOURCC_NV21: return QStringLiteral("YVU420SP");
            case CyMedia::MJPG: return QStringLiteral("JPG");
            default: return QStringLiteral("UNKNOW");
        }
    }
}
