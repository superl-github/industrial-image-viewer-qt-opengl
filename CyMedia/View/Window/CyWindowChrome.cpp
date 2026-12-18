#include "CyWindowChrome.h"

#include "CyToolTitleBar.h"

#include <QtGlobal>

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QHash>
#include <QIcon>
#include <QLayout>
#include <QMargins>
#include <QPalette>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QVariant>
#include <QWindow>

#ifdef Q_OS_WIN

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <windowsx.h>

#pragma comment(lib, "dwmapi.lib")

#endif // Q_OS_WIN

namespace CyMedia {
namespace Widgets {
namespace WindowChrome {

CyTitleBarBase::CyTitleBarBase(QWidget* parent)
    : QWidget(parent) {
}

CyTitleBarBase::~CyTitleBarBase() = default;

bool CyTitleBarBase::isDragAreaAt(const QPoint& windowClientPos) const {
    const QPoint local = mapFrom(window(), windowClientPos);
    if (!rect().contains(local)) return false;

    // 子控件用 cyHitTest 声明自己算哪种区域：client = 菜单/按钮，caption = 图标/标题。
    // 没声明的（布局间距、空白）一律按可拖动处理。
    for (QWidget* child = childAt(local); child && child != this; child = child->parentWidget()) {
        const QVariant hint = child->property("cyHitTest");
        if (hint.isValid()) return hint.toString() == QLatin1String("caption");
    }
    return true;
}

#ifdef Q_OS_WIN

namespace {

/// 缩放热区厚度（逻辑像素）；0 表示跟随系统边框。
int g_resizeBorderLogical = 0;
/// 是否给窗口内容留出与热区等宽的内边距。
bool g_contentInset = true;

using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
using GetSystemMetricsForDpiFn = int(WINAPI*)(int, UINT);

/// GetDpiForWindow / GetSystemMetricsForDpi 是 Win10 1607 才有的导出，
/// 直接调用会让程序在 Win7 上加载失败，所以动态取。
GetDpiForWindowFn getDpiForWindowFn() {
    static const auto fn = reinterpret_cast<GetDpiForWindowFn>(
        ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    return fn;
}

GetSystemMetricsForDpiFn getSystemMetricsForDpiFn() {
    static const auto fn = reinterpret_cast<GetSystemMetricsForDpiFn>(
        ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetSystemMetricsForDpi"));
    return fn;
}

/// 窗口所在屏幕的 DPI；拿不到时按 96（100%）算。
UINT windowDpi(HWND hwnd) {
    if (const auto fn = getDpiForWindowFn()) {
        const UINT dpi = fn(hwnd);
        if (dpi > 0) return dpi;
    }
    return 96;
}

/// 系统边框厚度（物理像素）：WS_THICKFRAME 的可见/不可见厚度。
int frameInset(HWND hwnd, bool horizontal) {
    const int frame = horizontal ? SM_CXSIZEFRAME : SM_CYSIZEFRAME;
    // SDK 只提供 SM_CXPADDEDBORDER 一个常量（=92）：四边的 padding 厚度相同
    const int padded = SM_CXPADDEDBORDER;

    if (const auto fn = getSystemMetricsForDpiFn()) {
        const UINT dpi = windowDpi(hwnd);
        return fn(frame, dpi) + fn(padded, dpi);
    }
    return ::GetSystemMetrics(frame) + ::GetSystemMetrics(padded);
}

/// 实际用于命中测试的缩放热区厚度（物理像素）。
int resizeBand(HWND hwnd, bool horizontal) {
    if (g_resizeBorderLogical > 0) {
        return ::MulDiv(g_resizeBorderLogical, static_cast<int>(windowDpi(hwnd)), 96);
    }
    return frameInset(hwnd, horizontal);
}

} // namespace

namespace {

/// 工具窗口的标题栏装饰器。一个实例服务所有挂接了自绘标题栏的顶层窗口。
class ToolTitleChrome : public QObject, public QAbstractNativeEventFilter {
public:
    struct Entry {
        QPointer<QWidget> window;
        QPointer<CyToolTitleBar> bar;
        QMargins layoutMargins;
        QMargins widgetMargins;
        bool hasLayout = false;
        qreal lastInset = 0;
        WId hwnd = 0;
        QPointer<QWindow> hookedWindow;
    };

    static ToolTitleChrome& instance() {
        // 不析构：窗口和标题栏的生命周期由 Qt 管理，进程退出时不再回调过滤器。
        static ToolTitleChrome* s = new ToolTitleChrome;
        return *s;
    }

    ToolTitleChrome() {
        if (QCoreApplication* app = QCoreApplication::instance())
            app->installNativeEventFilter(this);
    }

    bool attach(QWidget* window) {
        if (!window) return false;
        if (m_entries.contains(window)) return true;

        QLayout* layout = window->layout();
        Entry* e = new Entry;
        e->window = window;
        e->hasLayout = layout != nullptr;
        e->layoutMargins = layout ? layout->contentsMargins() : QMargins();
        e->widgetMargins = window->contentsMargins();
        m_entries.insert(window, e);

        CyToolTitleBar* bar = new CyToolTitleBar(window);
        bar->setTitle(titleForWindow(window));
        const QIcon icon = window->windowIcon().isNull()
            ? QApplication::windowIcon() : window->windowIcon();
        if (!icon.isNull()) bar->setIcon(icon, 18);
        bar->raise();
        e->bar = bar;
        connect(bar, &CyToolTitleBar::closeRequested, window, &QWidget::close);
        window->installEventFilter(this);

        const QSize oldSize = window->size();
        const bool fixed = isFixedSize(window);
        // 这里不能调用 winId()：创建隐藏的顶层窗口会连带创建其父窗口（主窗口）
        // 的原生窗口，触发主窗口的 resizeEvent，此时主窗口还没读取上次保存的尺寸，
        // 会用默认 640x480 把配置覆盖掉。原生窗口的登记推迟到 Show 事件里做。
        updateChrome(e, false);
        const int inset = qRound(e->lastInset);
        const int barH = bar->height();
        if (fixed) {
            window->setFixedSize(oldSize.width(), oldSize.height() + barH);
        }
        else {
            window->resize(oldSize.width() + 2 * inset, oldSize.height() + barH + inset);
        }

        if (window->isVisible()) {
            registerNative(e);
            applyDwmChrome(window);
            updateChrome(e);
        }

        connect(window, &QObject::destroyed, this, [this, e, window]() {
            unregisterNative(e);
            m_entries.remove(window);
            delete e;
        });
        return true;
    }

    bool nativeEventFilter(const QByteArray& eventType, void* message, long* result) override {
        if (eventType != QByteArrayLiteral("windows_generic_MSG")
            && eventType != QByteArrayLiteral("windows_dispatcher_MSG")) {
            return false;
        }
        MSG* msg = static_cast<MSG*>(message);
        if (!msg || !msg->hwnd) return false;
        Entry* e = m_byHwnd.value(reinterpret_cast<quintptr>(msg->hwnd), nullptr);
        if (!e || !e->bar) return false;
        return processMessage(message, e->bar, result);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        Entry* e = m_entries.value(qobject_cast<QWidget*>(watched), nullptr);
        if (e && e->window) {
            QWidget* window = e->window;
            switch (event->type()) {
            case QEvent::Show:
                registerNative(e);
                applyDwmChrome(window);
                updateChrome(e);
                break;
            case QEvent::Resize:
                updateChrome(e, window->internalWinId() != 0);
                break;
            case QEvent::WinIdChange:
                registerNative(e);
                updateChrome(e);
                break;
            case QEvent::WindowTitleChange:
                if (e->bar) e->bar->setTitle(titleForWindow(window));
                break;
            case QEvent::WindowStateChange:
                updateChrome(e, window->internalWinId() != 0);
                break;
            default:
                break;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    static QString titleForWindow(const QWidget* window) {
        const QString title = window ? window->windowTitle() : QString();
        return title.isEmpty() ? QCoreApplication::applicationName() : title;
    }

    static bool isFixedSize(const QWidget* window) {
        return window->minimumWidth() == window->maximumWidth()
            && window->minimumHeight() == window->maximumHeight();
    }

    void registerNative(Entry* e) {
        QWidget* window = e->window;
        if (!window) return;
        const WId id = window->winId();
        if (id == e->hwnd) return;
        if (e->hwnd) m_byHwnd.remove(e->hwnd);
        e->hwnd = id;
        m_byHwnd.insert(id, e);
        hookScreenChanged(e);
    }

    void unregisterNative(Entry* e) {
        if (!e->hwnd) return;
        m_byHwnd.remove(e->hwnd);
        e->hwnd = 0;
    }

    /// 跨屏后 Qt 可能沿用上一块屏幕的窗口框架计算，导致原生窗口矩形
    /// 与 QWidget 的几何不一致（黑边 / 内容错位 / 右侧底部残留带）。
    /// 直接响应 QWindow::screenChanged 并下发 SWP_FRAMECHANGED，让 Qt
    /// 在随后的 WM_NCCALCSIZE 中重新记录真实的 0 边距。
    void hookScreenChanged(Entry* e) {
        QWidget* window = e->window;
        if (!window) return;
        QWindow* qw = window->windowHandle();
        if (!qw || e->hookedWindow == qw) return;
        e->hookedWindow = qw;
        QPointer<QWidget> guard(window);
        QObject::connect(qw, &QWindow::screenChanged, window, [guard](QScreen*) {
            if (!guard) return;
            const HWND hwnd = reinterpret_cast<HWND>(guard->winId());
            if (!hwnd) return;
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER
                | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        });
    }

    void updateChrome(Entry* e, bool native = true) {
        QWidget* window = e->window;
        CyToolTitleBar* bar = e->bar;
        if (!window || !bar) return;

        int inset = 0;
        if (native) {
            const HWND hwnd = reinterpret_cast<HWND>(window->winId());
            const LONG_PTR style = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
            const bool canResize = !isFixedSize(window) && (style & WS_THICKFRAME) != 0
                && !::IsZoomed(hwnd) && !window->isFullScreen()
                && contentInsetEnabled();
            inset = canResize ? resizeBorderWidth(window) : 0;
        }
        else if (!isFixedSize(window) && contentInsetEnabled()
            && g_resizeBorderLogical > 0) {
            // 原生窗口尚未创建时只能先按全局热区厚度预留，Show 时再按真实边框修正。
            inset = g_resizeBorderLogical;
        }
        e->lastInset = inset;

        const int topInset = qMax(inset, CyTitleBarBase::kTopAccentHeight);
        bar->setTopInset(topInset);
        bar->setSideInset(inset, inset);
        bar->setGeometry(0, 0, window->width(), bar->height());
        bar->raise();

        const QMargins base = e->hasLayout ? e->layoutMargins : e->widgetMargins;
        const QMargins target(base.left() + inset, base.top() + bar->height(),
            base.right() + inset, base.bottom() + inset);
        if (e->hasLayout) {
            if (QLayout* layout = window->layout()) {
                if (layout->contentsMargins() != target)
                    layout->setContentsMargins(target);
            }
        }
        else if (window->contentsMargins() != target) {
            window->setContentsMargins(target);
        }
    }

    static void applyDwmChrome(QWidget* window) {
        const HWND hwnd = reinterpret_cast<HWND>(window->winId());
        if (!hwnd) return;

        const BOOL dark = window->palette().color(QPalette::Window).lightness() < 128 ? TRUE : FALSE;
        if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark))))
            DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));

        const DWORD cornerPreference = 2 /*DWMWCP_ROUND*/;
        DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/,
            &cornerPreference, sizeof(cornerPreference));
        const QColor borderColor = window->palette().color(QPalette::Dark);
        if (borderColor.isValid()) {
            const COLORREF borderRef = RGB(borderColor.red(), borderColor.green(), borderColor.blue());
            DwmSetWindowAttribute(hwnd, 34 /*DWMWA_BORDER_COLOR*/,
                &borderRef, sizeof(borderRef));
        }
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    QHash<QWidget*, Entry*> m_entries;
    QHash<quintptr, Entry*> m_byHwnd;
};

} // namespace

bool processMessage(void* message, const CyTitleBarBase* titleBar, long* result) {
    if (!message || !result) return false;

    MSG* msg = static_cast<MSG*>(message);
    const HWND hwnd = msg->hwnd;
    if (!hwnd) return false;

    switch (msg->message) {
    case WM_NCCALCSIZE: {
        // wParam == FALSE 是“单纯问客户区矩形”，交给 DefWindowProc
        if (!msg->wParam) return false;

        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
        if (!params) return false;

        // 最大化时系统给出的窗口矩形被撑出屏幕一个边框厚度，必须扣回来，
        // 否则客户区比工作区大，右下角会有一块被裁掉（最常见的“最大化少一截”）。
        if (::IsZoomed(hwnd)) {
            const int insetX = frameInset(hwnd, true);
            const int insetY = frameInset(hwnd, false);
            params->rgrc[0].left += insetX;
            params->rgrc[0].right -= insetX;
            params->rgrc[0].top += insetY;
            params->rgrc[0].bottom -= insetY;
        }

        // 返回 0 且不缩小矩形 = 客户区覆盖整个窗口，系统标题栏不再绘制
        *result = 0;
        return true;
    }
    case WM_NCHITTEST: {
        RECT windowRect{};
        if (!::GetWindowRect(hwnd, &windowRect)) return false;

        const int x = GET_X_LPARAM(msg->lParam);
        const int y = GET_Y_LPARAM(msg->lParam);

        // 窗口外：和系统默认一致（拖动阴影/圆角外侧点击不该落在窗口上）
        if (x < windowRect.left || x >= windowRect.right ||
            y < windowRect.top || y >= windowRect.bottom) {
            *result = HTNOWHERE;
            return true;
        }

        // 四边 + 四角的缩放手势必须自己算。
        // 客户区铺满整窗之后，DefWindowProc 的 WM_NCHITTEST 对整窗都返回 HTCLIENT，
        // 系统那圈缩放热区已经不存在了 —— 照抄它的结果会出现「移到边缘没有缩放光标、
        // 也拖不动」的现象。所以这里按热区厚度重新划分。
        // 最大化时边框整个在屏幕外（窗口矩形比工作区大一个边框厚），
        // 这里不给缩放热区，与原生窗口表现一致。
        const LONG_PTR style = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
        if ((style & WS_THICKFRAME) != 0 && !::IsZoomed(hwnd)) {
            const int bandX = resizeBand(hwnd, true);
            const int bandY = resizeBand(hwnd, false);
            const bool onLeft = x < windowRect.left + bandX;
            const bool onRight = x >= windowRect.right - bandX;
            const bool onTop = y < windowRect.top + bandY;
            const bool onBottom = y >= windowRect.bottom - bandY;

            if (onLeft || onRight || onTop || onBottom) {
                if (onTop && onLeft)          *result = HTTOPLEFT;
                else if (onTop && onRight)    *result = HTTOPRIGHT;
                else if (onBottom && onLeft)  *result = HTBOTTOMLEFT;
                else if (onBottom && onRight) *result = HTBOTTOMRIGHT;
                else if (onLeft)              *result = HTLEFT;
                else if (onRight)             *result = HTRIGHT;
                else if (onTop)               *result = HTTOP;
                else                          *result = HTBOTTOM;
                return true;
            }
        }

        // 顶部那条系统仍然当成标题栏（HTCAPTION），这里按自绘标题栏的
        // “可拖动区”重新划分：空白/标题 → HTCAPTION，菜单栏/按钮 → HTCLIENT，
        // 否则 Qt 收不到鼠标事件。
        if (titleBar) {
            // lParam 是屏幕物理像素；Qt 控件坐标是逻辑像素。先转成客户区物理像素，
            // 再按窗口 DPR 折算，否则 150%/200% 缩放下命中区域会整体偏移。
            POINT nativePoint{ x, y };
            if (::ScreenToClient(hwnd, &nativePoint)) {
                const qreal dpr = titleBar->devicePixelRatioF();
                const qreal scale = (dpr > 0.0) ? dpr : 1.0;
                const QPoint clientPos(qRound(nativePoint.x / scale), qRound(nativePoint.y / scale));
                if (titleBar->isDragAreaAt(clientPos)) {
                    *result = HTCAPTION;
                    return true;
                }
            }
        }

        *result = HTCLIENT;
        return true;
    }
    default:
        return false;
    }
}

bool attachTitleBar(QWidget* window) {
    return ToolTitleChrome::instance().attach(window);
}

void setResizeBorderWidth(int logicalPixels) {
    g_resizeBorderLogical = logicalPixels > 0 ? logicalPixels : 0;
}

int resizeBorderWidth(const QWidget* window) {
    if (g_resizeBorderLogical > 0) return g_resizeBorderLogical;
    if (!window) return 0;

    const HWND hwnd = reinterpret_cast<HWND>(const_cast<QWidget*>(window)->winId());
    const qreal dpr = window->devicePixelRatioF();
    const qreal scale = (dpr > 0.0) ? dpr : 1.0;
    return qRound(resizeBand(hwnd, true) / scale);
}

void setContentInsetEnabled(bool enabled) {
    g_contentInset = enabled;
}

bool contentInsetEnabled() {
    return g_contentInset;
}

#else

bool processMessage(void*, const CyTitleBarBase*, long*) {
    return false;
}

bool attachTitleBar(QWidget*) {
    return false;
}

void setResizeBorderWidth(int) {
}

int resizeBorderWidth(const QWidget*) {
    return 0;
}

void setContentInsetEnabled(bool) {
}

bool contentInsetEnabled() {
    return false;
}

#endif // Q_OS_WIN

} // namespace WindowChrome
} // namespace Widgets
} // namespace CyMedia
