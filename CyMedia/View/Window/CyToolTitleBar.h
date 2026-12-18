#pragma once

#include "CyWindowChrome.h"

#include <QColor>
#include <QIcon>

class QHBoxLayout;
class QLabel;
class QWidget;

namespace CyMedia {
namespace Widgets {
namespace WindowChrome {

/**
 * @brief 工具窗口使用的紧凑自绘标题栏。
 *
 * 布局：[图标][标题][弹性空白][关闭]。只负责窗口外观，不包含任何业务控件或
 * 业务状态；颜色全部来自宿主控件的 QPalette，支持亮/暗主题自动跟随。
 *
 * 顶部高亮条默认取 QPalette::Highlight（宿主设置的主题色），也可通过
 * setAccentColor() 覆盖。
 */
class CYMEDIA_LIB CyToolTitleBar : public CyTitleBarBase {
    Q_OBJECT

public:
    explicit CyToolTitleBar(QWidget* parent = nullptr);
    ~CyToolTitleBar() override;

    void setTitle(const QString& title);
    void setIcon(const QIcon& icon, int size = 18);

    /// 顶部留给缩放热区的内缩（逻辑像素）。传 0 表示不内缩。
    void setTopInset(int pixels);
    /// 标题栏内容左右两侧的内缩（逻辑像素），用于把按钮让开缩放热区。
    void setSideInset(int left, int right);

    /// 顶部高亮条颜色；无效颜色表示跟随 QPalette::Highlight。
    void setAccentColor(const QColor& color);
    QColor accentColor() const { return m_accentColor; }

signals:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    QLabel* m_icon = nullptr;
    QLabel* m_title = nullptr;
    QWidget* m_spacer = nullptr;
    QHBoxLayout* m_layout = nullptr;
    QWidget* m_btnClose = nullptr;
    QColor m_accentColor;
    int m_topInset = 0;
    int m_sideInsetLeft = 0;
    int m_sideInsetRight = 0;
};

} // namespace WindowChrome
} // namespace Widgets
} // namespace CyMedia
