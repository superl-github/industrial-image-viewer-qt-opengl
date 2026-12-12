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
}

RecTimeItem::~RecTimeItem() = default;

void RecTimeItem::setTextFont(const QFont& /*font*/) {
    // 默认不做任何事：自定义实现自己在 paintEvent 里决定字体。
    // 内置的 RecordIndicatorDialog 会覆盖本函数。
}

} // namespace CyMedia
