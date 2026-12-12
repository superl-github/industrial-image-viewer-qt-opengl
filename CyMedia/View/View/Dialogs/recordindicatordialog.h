#pragma once
#include "rectimeitem.h"

#include <QColor>
#include <QPoint>

class QLabel;
class LedIndicator;

/**
 * 无边框录制提示框（RecTimeItem 的内置默认实现）：左边 LED，右边文本。
 *
 * 想换成自己的样式时不要改这个类，继承 CyMedia::RecTimeItem 后
 * 用 `CyMediaDis::setRecTimeItem()` 注入即可。
 *
 * 接口：
 *   updateText(text)     更新文本，同时翻转 LED 亮/灭
 *   setLedVisible(bool)  设置 LED 可见性（不是亮/灭状态）
 *   isLedVisible()       查询 LED 是否可见
 */
class CYMEDIA_LIB RecordIndicatorDialog : public CyMedia::RecTimeItem {
    Q_OBJECT
public:
    explicit RecordIndicatorDialog(const QString& text = QString(),
        QWidget* parent = nullptr);

    // ---- 用户接口 ----
    void updateText(const QString& text, bool blink = false) override;

    bool isLedVisible() const override;
    void setLedVisible(bool visible) override;

    bool isDraggable();
    void setDraggable(bool flag);

    // ---- 外观配置 ----
    void setBackgroundColor(const QColor& color);
    void setTextColor(const QColor& color);
    void setTextFont(const QFont& font) override;
    void setLedColor(const QColor& color);
    void setCornerRadius(int radius);
    /// 左右 / 上下内边距（默认 12 / 6）。改完立即重新计算窗口尺寸。
    void setContentPadding(int horizontal, int vertical);
    /// 1px 级描边；width <= 0 或颜色无效表示不描边。
    void setBorder(const QColor& color, int width);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    LedIndicator* m_led = nullptr;
    QLabel* m_label = nullptr;

    QColor m_bgColor{ 0, 0, 0, 160 };   // 背景色（含 alpha）
    QColor m_borderColor;             // 描边色（无效 = 不描边）
    int    m_radius = 8;              // 圆角半径
    int    m_borderWidth = 0;         // 描边宽度
    int    m_paddingH = 12;           // 左右内边距
    int    m_paddingV = 6;            // 上下内边距

    bool m_Draggable = false;
    QPoint m_dragOffset;
    bool   m_dragging = false;
};