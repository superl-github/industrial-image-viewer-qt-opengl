#pragma once

#include "common/Export.h"

#include <QPoint>
#include <QWidget>

namespace CyMedia {
namespace Widgets {
namespace WindowChrome {

/**
 * @brief 自绘标题栏的最小公共基类。
 *
 * 只保存与窗口装饰相关的通用能力：标题栏高度常量、拖动区域判定。
 * 标题栏里哪些子控件属于客户区由子类通过动态属性声明：
 *   - setProperty("cyHitTest", "client")  ：菜单、按钮等必须接收鼠标事件的区域
 *   - setProperty("cyHitTest", "caption") ：图标、标题等可拖动区域
 * 未声明属性的空白区域默认按可拖动处理。
 *
 * 具体外观（主窗口标题栏 / 工具窗口标题栏）由子类自行决定，避免把
 * 业务控件（菜单、相机状态、应用图标）带进媒体控件库。
 */
class CYMEDIA_LIB CyTitleBarBase : public QWidget {
public:
    explicit CyTitleBarBase(QWidget* parent = nullptr);
    ~CyTitleBarBase() override;

    /// 标题栏基准高度（逻辑像素，不含顶部给缩放热区让出的内缩）。
    static constexpr int kHeight = 38;
    /// 窗口顶部主题色高亮条的高度（逻辑像素），0 = 不画。
    static constexpr int kTopAccentHeight = 4;

    /**
     * @brief 该点（相对窗口客户区左上角的逻辑坐标）是否落在可拖动区。
     * @details 由 Windows 原生命中测试在 WM_NCHITTEST 中调用；逻辑坐标到物理
     *          像素的换算由 CyWindowFrame 处理。
     */
    bool isDragAreaAt(const QPoint& windowClientPos) const;
};

/// 处理 WM_NCCALCSIZE / WM_NCHITTEST。返回 true 表示已处理，*result 为消息返回值。
/// titleBar 为自绘标题栏（提供可拖动区判定），nullptr 表示整块客户区都交给 Qt。
CYMEDIA_LIB bool processMessage(void* message, const CyTitleBarBase* titleBar, long* result);

/// 缩放热区厚度（逻辑像素）。<=0 表示“跟随系统边框”。
CYMEDIA_LIB void setResizeBorderWidth(int logicalPixels);

/// 当前缩放热区厚度（逻辑像素）。窗口内容的内边距应当取同一个值。
CYMEDIA_LIB int resizeBorderWidth(const QWidget* window);

/// 是否给窗口内容留出与热区等宽的内边距（默认开）。
CYMEDIA_LIB void setContentInsetEnabled(bool enabled);
CYMEDIA_LIB bool contentInsetEnabled();

/**
 * @brief 给任意 Qt 顶层窗口挂上库内自绘标题栏。
 *
 * 标题栏覆盖在窗口顶部，内容布局自动让出同样的高度；窗口仍保留系统窗口样式，
 * 因此拖动、缩放、阴影、圆角等行为与主窗口一致。同一窗口重复调用是安全的。
 * 需要在窗口上的 setWindowFlag() 都设置完之后调用。
 *
 * @note 本函数不会在 attach 阶段调用 winId()。原生窗口的登记推迟到 Show，
 *       避免隐藏工具窗口连带提前创建主窗口原生句柄。
 *
 * 非 Windows 平台返回 false（保持系统标题栏）。
 */
CYMEDIA_LIB bool attachTitleBar(QWidget* window);

} // namespace WindowChrome
} // namespace Widgets
} // namespace CyMedia
