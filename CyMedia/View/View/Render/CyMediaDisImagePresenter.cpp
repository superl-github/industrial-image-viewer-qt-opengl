#include "CyMediaDisImagePresenter.h"

#include "CyMediaDisView.h"
#include "CyMediaDisViewBckDraw.h"
#include "common/CyMediaLog.h"

#include <QGraphicsScene>
#include <QMetaObject>
#include <QMutexLocker>
#include <QOpenGLContext>
#include <QThread>
#include <QWidget>

namespace {
    constexpr int kClearCooldownMs = 300;
    constexpr int kInfoApplyTimeoutMs = 500;
}

CyMediaDisImagePresenter::CyMediaDisImagePresenter(CyMediaDisView* view, QObject* parent /*= nullptr*/)
    : QObject(parent)
    , m_view(view) {
}

CyMediaDisImagePresenter::~CyMediaDisImagePresenter() {
    if (!m_uploadCtx) return;
    if (QThread::currentThread() == m_uploadThread) {
        delete m_uploadCtx;
    }
    else {
        // 不能在错误的线程 delete QOpenGLContext；宁可泄漏也不跨线程析构。
        CyMediaLog::instance().log_printf_Error(
            "[Presenter] upload context leaked at destruction (owner=%p current=%p)",
            (void*)m_uploadThread, (void*)QThread::currentThread());
    }
    m_uploadCtx = nullptr;
    m_uploadThread = nullptr;
}

bool CyMediaDisImagePresenter::upImage(const CyMedia::ImageShowInfo& info, void* data) {
    if (!m_view || !m_view->imageDraw()) {
        return false;
    }
    if (!data || info.width <= 0 || info.height <= 0
        || info.bit <= 0 || info.length == 0) {
        CyMediaLog::instance().log_printf_Error(
            "[Presenter] invalid frame: %dx%d bit=%d len=%llu data=%p",
            info.width, info.height, int(info.bit),
            static_cast<unsigned long long>(info.length), data);
        return false;
    }

    // 与旧会话一致：清空后的短暂窗口内拒帧，避免空图立刻被旧帧回填。
    if (m_clearTimer.isValid() && m_clearTimer.elapsed() < kClearCooldownMs) {
        CyMediaLog::instance().log_printf_Debug(
            "[Presenter] frame rejected during clear cooldown (%lld/%d ms)",
            static_cast<long long>(m_clearTimer.elapsed()), kClearCooldownMs);
        return false;
    }

    // 渲染器还没初始化（View 未 show）：由调用方重试或丢帧。
    if (!m_view->glIsInit()) {
        return false;
    }

    bool sizeChanged = false;
    bool infoChanged = false;
    {
        QMutexLocker lock(&m_infoMutex);
        sizeChanged = m_info.width != info.width || m_info.height != info.height;
        infoChanged = !(m_info == info);
        if (infoChanged) {
            m_info = info;
        }
    }

    if (infoChanged && !requestInfoUpdate(info, sizeChanged)) {
        return false;
    }

    if (!ensureUploadContext()) {
        return false;
    }

    const bool uploaded = m_view->imageDraw()->upBackGround(
        info, static_cast<uint8_t*>(data), m_uploadCtx);
    if (!uploaded) {
        if (!m_uploadFailed.exchange(true)) {
            CyMediaLog::instance().log_printf_Warning(
                "[Presenter] texture upload failed: %dx%d bit=%d format=%d "
                "(further failures suppressed until recovery)",
                info.width, info.height, int(info.bit), int(info.format));
        }
        return false;
    }

    m_hasImage.store(true, std::memory_order_release);
    if (m_uploadFailed.exchange(false)) {
        CyMediaLog::instance().log_printf_Info("[Presenter] texture upload recovered");
    }
    postUploadUi();
    return true;
}

void CyMediaDisImagePresenter::releaseUploadContext() {
    if (!m_uploadCtx) return;

    if (QThread::currentThread() != m_uploadThread) {
        CyMediaLog::instance().log_printf_Error(
            "[Presenter] releaseUploadContext from wrong thread (owner=%p current=%p); "
            "context leaked",
            (void*)m_uploadThread, (void*)QThread::currentThread());
        m_uploadCtx = nullptr;
        m_uploadThread = nullptr;
        return;
    }

    delete m_uploadCtx;
    m_uploadCtx = nullptr;
    m_uploadThread = nullptr;
    CyMediaLog::instance().log_printf_Debug("[Presenter] upload context released");
}

bool CyMediaDisImagePresenter::isRendererReady() const {
    return m_view && m_view->glIsInit();
}

bool CyMediaDisImagePresenter::hasImage() const {
    return m_hasImage.load(std::memory_order_acquire);
}

CyMedia::ImageShowInfo CyMediaDisImagePresenter::imageInfo() const {
    QMutexLocker lock(&m_infoMutex);
    return m_info;
}

void CyMediaDisImagePresenter::clearImage() {
    if (!m_view) return;

    {
        QMutexLocker lock(&m_infoMutex);
        m_info = CyMedia::ImageShowInfo();
    }
    m_hasImage.store(false, std::memory_order_release);
    m_pendingThumbRefresh.store(false, std::memory_order_release);

    if (m_view->imageDraw()) {
        m_view->imageDraw()->clearBackGround();
    }
    m_view->zoomRaw(true);
    m_clearTimer.start();
    m_view->viewport()->update();

    CyMediaLog::instance().log_printf_Info("[Presenter] image cleared");
}

double CyMediaDisImagePresenter::displayFps() const {
    if (!m_view || !m_view->imageDraw()) return 0.0;
    return m_view->imageDraw()->flushFps();
}

bool CyMediaDisImagePresenter::ensureUploadContext() {
    if (!m_view || !m_view->imageDraw()) return false;

    QThread* cur = QThread::currentThread();
    if (m_uploadCtx) {
        if (m_uploadThread == cur) return true;

        // 上传线程变了：旧上下文不能在新线程安全 delete，只记录并放弃。
        CyMediaLog::instance().log_printf_Error(
            "[Presenter] upload thread changed (owner=%p current=%p); old context leaked",
            (void*)m_uploadThread, (void*)cur);
        m_uploadCtx = nullptr;
        m_uploadThread = nullptr;
    }

    m_uploadCtx = m_view->imageDraw()->createSharedContext();
    m_uploadThread = cur;
    if (!m_uploadCtx) {
        if (!m_ctxErrorLogged.exchange(true)) {
            CyMediaLog::instance().log_printf_Error(
                "[Presenter] create shared OpenGL context failed (thread=%p), "
                "texture upload disabled",
                (void*)QThread::currentThreadId());
        }
        return false;
    }

    m_ctxErrorLogged.store(false);
    CyMediaLog::instance().log_printf_Debug(
        "[Presenter] upload context created (thread=%p)",
        (void*)QThread::currentThreadId());
    return true;
}

bool CyMediaDisImagePresenter::requestInfoUpdate(
    const CyMedia::ImageShowInfo& info, bool sizeChanged) {
    if (QThread::currentThread() == thread()) {
        applyInfoUpdate(info, sizeChanged);
        return true;
    }

    // 丢掉上一帧可能残留的令牌，只等本次 UI 更新。
    while (m_infoApplied.tryAcquire()) {
    }

    QMetaObject::invokeMethod(this, [this, info, sizeChanged]() {
        applyInfoUpdate(info, sizeChanged);
        m_infoApplied.release();
        }, Qt::QueuedConnection);

    if (!m_infoApplied.tryAcquire(1, kInfoApplyTimeoutMs)) {
        CyMediaLog::instance().log_printf_Warning(
            "[Presenter] info update not applied within %d ms; frame dropped",
            kInfoApplyTimeoutMs);
        return false;
    }
    return true;
}

void CyMediaDisImagePresenter::applyInfoUpdate(
    const CyMedia::ImageShowInfo& info, bool sizeChanged) {
    if (!m_view) return;

    if (sizeChanged) {
        const QRect rect(0, 0, info.width, info.height);
        if (auto* scene = m_view->scene()) {
            scene->setSceneRect(rect);
        }
        m_view->sceneRectUp(QRectF(rect));

        // 首帧/分辨率变化：先套用视图模式，再让上传排队，避免按旧比例画一帧。
        const bool fit = info.width > m_view->viewport()->width()
            || info.height > m_view->viewport()->height();
        m_view->applyViewMode(fit, QSize(info.width, info.height));
        m_pendingThumbRefresh.store(true, std::memory_order_release);
    }

    emit imageSizeChanged(info.width, info.height, int(info.bit));
}

void CyMediaDisImagePresenter::postUploadUi() {
    QMetaObject::invokeMethod(this, [this]() {
        if (!m_view) return;

        // 尺寸变化时首次上传后还没有图，缩略图可见性判断会失败，补一次刷新。
        if (m_pendingThumbRefresh.exchange(false, std::memory_order_acq_rel)) {
            m_view->refreshThumbnail();
        }
        else if (m_view->thumbnailVisible()) {
            if (auto* thumb = m_view->thumnailWidget()) {
                thumb->update();
            }
        }
        }, Qt::QueuedConnection);
}
