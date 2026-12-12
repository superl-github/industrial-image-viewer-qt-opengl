#include "rectimeitem.h"

#include <QFont>

namespace CyMedia {

RecTimeItem::RecTimeItem(QWidget* parent)
    : QDialog(parent) {
    // 与内置实现一致的窗口语义：无边框 / 置顶 / 不抢焦点 / 不进任务栏 / 半透明背景。
    // 子类不用再关心这些，也不要再改 windowFlags。
    setWindowFlags(Qt::FramelessWindowHint
        | Qt::WindowStaysOnTopHint
        | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);

    // 应用侧样式表里通常有 `QDialog { background-color: ... }`，它会把这种
    // “自己绘制背景”的半透明提示框刷成一个不透明矩形，圆角外面露出直角。
    // 实例样式表优先级高于应用样式表，这里显式压掉；子类派生自 RecTimeItem，
    // 选择器同样命中。
    setStyleSheet(QStringLiteral("RecTimeItem { background: transparent; }"));
}

RecTimeItem::~RecTimeItem() = default;

void RecTimeItem::setTextFont(const QFont& /*font*/) {
    // 默认不做任何事：自定义实现自己在 paintEvent 里决定字体。
    // 内置的 RecordIndicatorDialog 会覆盖本函数。
}

} // namespace CyMedia
