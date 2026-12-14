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

    int bitMaxFor(int bit) {
        if (bit <= 0) return 0;
        if (bit >= 31) return 0x7FFFFFFF;
        return (1 << bit) - 1;
    }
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

    // CPU 预处理：MJPG 解码、MONO10P/12P 解包、Bayer DEMOSAIC_NONE、AHD。
    // 其余 Bayer/YUV 仍交给 GL 着色器；转换结果可能指向 m_processor 的复用缓冲。
    CyMedia::ImageShowInfo frame = info;
    void* frameData = data;
    CyMedia::ImageProcessor::Context ctx;
    ctx.colorOpe.bayerFunc = m_view->Demosaic();
    ctx.colorOpe.YUVFunc = m_view->YUVMethod();
    ctx.colorOpe.stretchType = CyMedia::stretch_None;
    ctx.colorOpe.stretch_S = 0;
    ctx.colorOpe.stretch_E = 0;
    ctx.bayerToRgbOnCpu = (ctx.colorOpe.bayerFunc == CyMedia::DEMOSAIC_AHD);
    ctx.yuvToRgbOnCpu = false;
    if (!m_processor.process(frame, frameData, ctx)) {
        CyMediaLog::instance().log_printf_Error(
            "[Presenter] format conversion failed: %dx%d bit=%d format=%d len=%llu",
            frame.width, frame.height, int(frame.bit), int(frame.format),
            static_cast<unsigned long long>(frame.length));
        return false;
    }

    bool sizeChanged = false;
    bool infoChanged = false;
    {
        QMutexLocker lock(&m_infoMutex);
        sizeChanged = m_info.width != frame.width || m_info.height != frame.height;
        infoChanged = !(m_info == frame);
        if (infoChanged) {
            m_info = frame;
        }
    }

    if (infoChanged && !requestInfoUpdate(frame, sizeChanged)) {
        return false;
    }

    if (!ensureUploadContext()) {
        return false;
    }

    const bool uploaded = m_view->imageDraw()->upBackGround(
        frame, static_cast<uint8_t*>(frameData), m_uploadCtx);
    if (!uploaded) {
        if (!m_uploadFailed.exchange(true)) {
            CyMediaLog::instance().log_printf_Warning(
                "[Presenter] texture upload failed: %dx%d bit=%d format=%d "
                "(further failures suppressed until recovery)",
                frame.width, frame.height, int(frame.bit), int(frame.format));
        }
        return false;
    }

    m_hasImage.store(true, std::memory_order_release);
    m_lastFrameInfo = frame;
    m_lastFrameData = static_cast<const uint8_t*>(frameData);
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

CyMedia::ImageShowInfo CyMediaDisImagePresenter::lastFrameInfo() const {
    return m_lastFrameInfo;
}

const uint8_t* CyMediaDisImagePresenter::lastFrameData() const {
    return m_lastFrameData;
}

void CyMediaDisImagePresenter::clearImage() {
    if (!m_view) return;

    {
        QMutexLocker lock(&m_infoMutex);
        m_info = CyMedia::ImageShowInfo();
    }
    m_hasImage.store(false, std::memory_order_release);
    m_pendingThumbRefresh.store(false, std::memory_order_release);
    m_lastFrameInfo = CyMedia::ImageShowInfo();
    m_lastFrameData = nullptr;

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

//==================== 拉伸 ====================

CyMedia::StretchType CyMediaDisImagePresenter::stretchType() const {
    return m_stretchType;
}

void CyMediaDisImagePresenter::setStretchType(CyMedia::StretchType type) {
    if (type == CyMedia::stretch_None) {
        setStretchState(type,
            m_stretchRange.start, m_stretchRange.end, m_stretchRange.max, true);
        return;
    }

    const int max = stretchMaxForType(type);
    if (max <= 0) {
        // 还没有图像：先记类型，首帧后再补量程。
        setStretchState(type, 0, 0, 0, true);
        return;
    }

    const bool typeChanged = (m_stretchType != type);
    if (typeChanged
        || m_stretchRange.max != max
        || m_stretchRange.end <= m_stretchRange.start) {
        // 类型切换/位深变化一律回到全量程，即"不拉伸"。
        setStretchState(type, 0, max, max, true);
    }
}

void CyMediaDisImagePresenter::setStretchPara(uint32_t start /*= 0*/, uint32_t end /*= 0*/) {
    const int max = stretchMaxForCurrentImage();
    if (max <= 0) {
        // 首帧前调用：暂存，等 updateStretchForImageInfo 补量程。
        m_pendingStretch = true;
        m_pendingStart = int(start);
        m_pendingEnd = int(end);
        if (m_stretchType == CyMedia::stretch_None) {
            m_stretchType = CyMedia::stretch_Gray;
        }
        CyMediaLog::instance().log_printf_Debug(
            "[Presenter] setStretchPara deferred: no image info yet (start=%u end=%u)",
            start, end);
        return;
    }

    auto type = m_stretchType;
    if (type == CyMedia::stretch_None) type = CyMedia::stretch_Gray;
    setStretchState(type, int(start), int(end), max, true);
}

CyMedia::StretchRange CyMediaDisImagePresenter::stretchRange() const {
    return m_stretchRange;
}

bool CyMediaDisImagePresenter::isStretchEnabled() const {
    return m_stretchType != CyMedia::stretch_None
        && m_stretchRange.max > 0
        && m_stretchRange.end > m_stretchRange.start;
}

CyMedia::ImageColorOpe CyMediaDisImagePresenter::colorOpe() const {
    CyMedia::ImageColorOpe ope;
    ope.bayerFunc = m_view ? m_view->Demosaic() : CyMedia::DEMOSAIC_BILINEAR;
    ope.YUVFunc = m_view ? m_view->YUVMethod() : CyMedia::BT601;
    ope.stretchType = m_stretchType;
    ope.stretch_S = m_stretchRange.start;
    ope.stretch_E = m_stretchRange.end;
    return ope;
}

void CyMediaDisImagePresenter::applyStretch(bool requestRepaint) {
    if (!m_view || !m_view->imageDraw()) return;

    const bool enabled = (m_stretchType != CyMedia::stretch_None)
        && m_stretchRange.max > 0
        && m_stretchRange.end > m_stretchRange.start;

    if (enabled) {
        m_view->imageDraw()->setStretchType(m_stretchType);
        m_view->imageDraw()->setStreaChPara(
            uint32_t(m_stretchRange.start),
            uint32_t(m_stretchRange.end),
            uint32_t(m_stretchRange.max));
    }
    else {
        m_view->imageDraw()->setStretchType(CyMedia::stretch_None);
    }

    if (requestRepaint) {
        m_view->viewport()->update();
        if (m_view->thumnailWidget() && m_view->thumbnailVisible()) {
            m_view->thumnailWidget()->update();
        }
    }
}

bool CyMediaDisImagePresenter::setStretchState(
    CyMedia::StretchType type, int start, int end, int max, bool notify) {
    if (type == CyMedia::stretch_None) {
        if (m_stretchType == CyMedia::stretch_None) return false;
        m_stretchType = type;
        applyStretch(true);
        if (notify) {
            emit stretchChanged(int(type),
                m_stretchRange.start, m_stretchRange.end, m_stretchRange.max);
        }
        return true;
    }

    if (max <= 0) {
        if (m_stretchType == type) return false;
        m_stretchType = type;
        applyStretch(true);
        if (notify) emit stretchChanged(int(type), start, end, max);
        return true;
    }

    start = qBound(0, start, max - 1);
    end = qBound(start + 1, end, max);

    if (m_stretchType == type
        && m_stretchRange.start == start
        && m_stretchRange.end == end
        && m_stretchRange.max == max) {
        return false;
    }

    m_stretchType = type;
    m_stretchRange = { start, end, max };
    m_pendingStretch = false;

    applyStretch(true);
    if (notify) emit stretchChanged(int(type), start, end, max);
    return true;
}

void CyMediaDisImagePresenter::updateStretchForImageInfo(
    const CyMedia::ImageShowInfo& info) {
    int newMax = bitMaxFor(info.bit);
    if (m_stretchType == CyMedia::stretch_Lab) newMax = 100;
    if (newMax <= 0) return;

    const int oldMax = m_stretchRange.max;
    if (oldMax == newMax && !m_pendingStretch) return;

    int start = m_stretchRange.start;
    int end = m_stretchRange.end;

    if (m_pendingStretch) {
        start = m_pendingStart;
        end = m_pendingEnd;
        m_pendingStretch = false;
    }
    else if (oldMax <= 0 || (start == 0 && end == oldMax)) {
        // 首帧或原来是全量程：跟着位深扩展到新的全量程。
        start = 0;
        end = newMax;
    }

    if (m_stretchType == CyMedia::stretch_None) {
        // 未启用拉伸也记录量程，否则之后打开面板还是旧位深。
        start = qBound(0, start, newMax - 1);
        end = qBound(start + 1, end, newMax);
        m_stretchRange = { start, end, newMax };
        return;
    }

    // 绝对窗口只做 clamp；越界部分收回新量程。
    setStretchState(m_stretchType, start, end, newMax, true);
}

int CyMediaDisImagePresenter::stretchMaxForType(CyMedia::StretchType type) const {
    if (type == CyMedia::stretch_Lab) return 100;
    if (!hasImage()) return 0;
    QMutexLocker lock(&m_infoMutex);
    return bitMaxFor(m_info.bit);
}

int CyMediaDisImagePresenter::stretchMaxForCurrentImage() const {
    return stretchMaxForType(m_stretchType);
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

    updateStretchForImageInfo(info);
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
