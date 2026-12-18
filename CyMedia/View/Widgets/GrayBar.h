/**
 * @file GrayBar.h
 * @brief 灰度/颜色映射渐变条
 *
 * @details
 * 默认绘制从左到右的黑白渐变；可通过 setColorMapData() 或 loadColorMap()
 * 换成 .cm 色表。setSelection() 指定灰度拉伸选区后，整段渐变会压缩绘制在
 * 对应的选区宽度内，其余区域只显示底色，便于和直方图上的选区对齐。
 * setOrientation(Qt::Vertical) 时改为低值在下、高值在上，与竖向直方图一致。
 */
#pragma once

#include "common/Export.h"

#include <QByteArray>
#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>
#include <cstdint>

namespace CyMedia {
namespace Widgets {

class CYMEDIA_LIB CyMediaDisGrayBar : public QWidget {
    Q_OBJECT

public:
    explicit CyMediaDisGrayBar(QWidget* parent = nullptr);
    ~CyMediaDisGrayBar() override = default;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    /// 恢复默认的左黑右白渐变。
    void resetColorMap();
    /// 载入 768 字节交错 RGB 色表（与 .cm 文件内容一致）。
    bool setColorMapData(const QByteArray& rgbData);
    /// 从 .cm 文件载入色表。
    bool loadColorMap(const QString& filePath);

    /// 设置灰度拉伸选区 [start, end]（总量程 max）；渐变会压缩到该区间。
    void setSelection(std::int32_t start, std::int32_t end, std::int32_t max);
    std::int32_t selectionStart() const { return m_start; }
    std::int32_t selectionEnd() const { return m_end; }
    std::int32_t selectionMax() const { return m_max; }

    /// 渲染方向：Horizontal 时低值在左、高值在右；Vertical 时低值在下、高值在上。
    void setOrientation(Qt::Orientation orientation);
    Qt::Orientation orientation() const { return m_orientation; }

    /// 左右内边距，用于与直方图绘图区对齐。
    void setHorizontalMargins(int left, int right);
    int horizontalMarginLeft() const { return m_marginLeft; }
    int horizontalMarginRight() const { return m_marginRight; }
    /// 上下内边距，竖向模式下用于与直方图绘图区对齐。
    void setVerticalMargins(int top, int bottom);
    int verticalMarginTop() const { return m_marginTop; }
    int verticalMarginBottom() const { return m_marginBottom; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<QColor> m_colors;
    std::int32_t m_start = 0;
    std::int32_t m_end = 255;
    std::int32_t m_max = 255;
    int m_marginLeft = 0;
    int m_marginRight = 0;
    int m_marginTop = 0;
    int m_marginBottom = 0;
    Qt::Orientation m_orientation = Qt::Horizontal;
};

} // namespace Widgets
} // namespace CyMedia
