#pragma once
#include <QDialog>

#include "common/Export.h"

class QFont;

namespace CyMedia {

/**
 * 录制计时 / 连拍进度提示（OSD）的基类。
 *
 * CyMedia 自己有一套默认实现（RecordIndicatorDialog：透黑圆角卡片 + 状态点 + 文本），
 * 应用如果觉得样式不搭，可以继承本类实现自己的提示框，再交给
 * `CyMediaDis::setRecTimeItem()` 注入，完全接管绘制，不再受内置样式限制。
 *
 * 生命周期约定：
 *  - CyMedia **不接管**注入实例的所有权，调用方负责释放（通常给主窗口当 parent）；
 *  - 传 `nullptr` 恢复为内置默认实现；
 *  - 注入前如果内部已经创建过默认提示框，它会先被隐藏并销毁。
 *
 * 窗口属性：构造时已经设好无边框 / 置顶 / 不抢焦点 / 半透明背景，
 * 子类只需要关心 paintEvent 与 updateText()，不要再去改 windowFlags。
 *
 * 显示时 CyMedia 会 `raise()` 并 `move()` 到固定位置（与内置实现完全同一套逻辑，
 * 目前是相对屏幕的左上角偏移），所以自定义实现必须是顶层窗口（QDialog 即可），
 * 不要当成普通子控件用；也不要假设位置会跟着显示控件缩放/移动。
 *
 * 最小用法：
 * @code{.cpp}
 *  class MyRecTip : public CyMedia::RecTimeItem {
 *  public:
 *      explicit MyRecTip(QWidget* parent) : RecTimeItem(parent) {}
 *      void updateText(const QString& text, bool blink) override { ... update(); }
 *      void setLedVisible(bool visible) override { ... }
 *      bool isLedVisible() const override { ... }
 *  protected:
 *      void paintEvent(QPaintEvent*) override { 自己画圆角胶囊/文字/状态点 }
 *  };
 *  display->setRecTimeItem(new MyRecTip(parent));
 * @endcode
 */
class CYMEDIA_LIB RecTimeItem : public QDialog {
    Q_OBJECT
public:
    explicit RecTimeItem(QWidget* parent = nullptr);
    ~RecTimeItem() override;

    /// 更新显示文本。blink = true 时表示这一拍要翻转状态点（录像计时/进度节拍）。
    virtual void updateText(const QString& text, bool blink = false) = 0;

    /// 状态点是否可见（不是“亮/灭”状态）。
    virtual void setLedVisible(bool visible) = 0;
    virtual bool isLedVisible() const = 0;

    /// 一次性设置文本字体；由 setRecTimeFont() 转发，自定义实现可忽略。
    virtual void setTextFont(const QFont& font);
};

} // namespace CyMedia
