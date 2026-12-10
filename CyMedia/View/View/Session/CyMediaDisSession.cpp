/**
 * @file CyMediaDisSession.cpp
 * @brief CyMediaDisSession 的实现：帧服务、拉伸状态与面板喂养。
 */
#include "CyMediaDisSession.h"

#include "common/CyMediaI18n.h"
#include "common/CyMediaLog.h"
#include "common/ResourceInit.h"
#include "Calculate/Calculate.h"
#include "../Annotation/DrawItem.h"
#include "../Render/CyMediaDisView.h"
#include "../Render/CyMediaDisViewBckDraw.h"
#include "../Widgets/GrayStretch.h"
#include "../Widgets/GrayMeasurement.h"

#include <QElapsedTimer>
#include <QEvent>
#include <QGraphicsScene>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QOpenGLContext>
#include <QThread>
#include <QWidget>

#include <atomic>

namespace {
    int bitMaxFor(int bit) {
        if (bit <= 0) return 0;
        if (bit >= 31) return 0x7FFFFFFF;
        return (1 << bit) - 1;
    }
}

namespace CyMedia {

class CyMediaDisSession::PrivateData {
public:
    CyMediaDisSession* q = nullptr;

    //===== 绑定 =====
    CyMediaDisView* view = nullptr;
    QWidget* panelParent = nullptr;
    CyDisDrawItem::IItemProvider* itemProvider = nullptr;

    //===== 图像管线 =====
    ImagePipeline* pipeline = nullptr;
    ImageShowInfo m_lastInfo;              ///< 最近一次显示/处理的信息
    QOpenGLContext* m_frameCtx = nullptr;  ///< 工作线程共享上下文
    QThread* m_frameCtxThread = nullptr;   ///< 上下文所属线程

    //===== 外部帧源 =====
    std::atomic<bool> externalSource{ false };
    std::atomic<bool> hasExternalImage{ false };
    /// 保护 m_lastInfo 与拉伸状态；外部上传线程与 UI 线程并发读写。
    mutable QMutex m_stateMutex{ QMutex::Recursive };
    std::atomic<int32_t> posX{ 0 };
    std::atomic<int32_t> posY{ 0 };
    /// 尺寸变化后，ImageDataDone 阶段需要补一次缩略图刷新（UI 线程使用）。
    bool m_pendingThumbRefresh = false;
    QElapsedTimer calcolorTimer;
    QElapsedTimer clearImageTime;
    QElapsedTimer moveTimer;   ///< 鼠标移动采样节流

    //===== 拉伸：唯一权威状态，仅 UI 线程访问 =====
    CyMedia::StretchType m_stretchType = CyMedia::stretch_None;
    CyMedia::StretchRange m_stretchRange;   // start/end/max
    bool m_pendingStretch = false;          // 首帧前 setStretchPara 暂存
    int m_pendingStart = 0;
    int m_pendingEnd = 0;

    //===== 缩略图 / 滚动条（帧驱动策略） =====
    bool m_AutoThumbnail = false;
    QSize m_AutoThumbnailSize = QSize(500, 500);
    bool bZoomScrollBarIsShow = false;

    const int m_upToolsTimeMs = 100;
    QElapsedTimer m_ToolWUpTimer;

    // 上传/上下文失败只在状态切换时记录，避免逐帧刷屏。
    std::atomic<bool> m_uploadFailed{ false };
    std::atomic<bool> m_frameCtxErrorLogged{ false };

    //===== 可选面板：按需创建；注入实例由调用方拥有 =====
    QColor m_themeColor = QColor(0x2a, 0xa3, 0xc6);
    CyMediaDisGrayStretch* m_StretchWidget = nullptr;
    CyMediaDisGrayTest* mGrayTestWidget = nullptr;
    bool m_stretchPanelOwned = false;
    bool m_grayTestPanelOwned = false;
    /// 拉伸面板可见性（由 eventFilter 维护）。管线配置只读这个标志，不碰 UI 对象。
    /// 外部帧源模式下 pushExternal() 会在上传线程读取，因此用原子量。
    std::atomic<bool> m_stretchPanelVisible{ false };
};

CyMediaDisSession::CyMediaDisSession(QObject* parent /*= nullptr*/)
    : QObject(parent)
    , d(new PrivateData) {
    d->q = this;
    initSession();
}

void CyMediaDisSession::initSession() {
    CyMedia::ensureResources();
    // 队列信号需要注册元类型。放在会话里而不是门面构造，保证只用 CyMediaDisSession
    // 独立装配时 imageInfoChange / imageDataDone 的 queued 连接也能真正投递。
    qRegisterMetaType<CyMedia::ImageShowInfo>("CyMedia::ImageShowInfo");

    d->pipeline = new ImagePipeline(this);
    CyMediaI18n::instance()->setTranslatorPath(":/resources/translate/");
    CyMediaI18n::instance()->setLanguage(CyMedia::CHINESE);

    connect(this, &CyMediaDisSession::imageInfoChange,
        this, &CyMediaDisSession::imageInfoChangeReceiver);
    connect(this, &CyMediaDisSession::imageDataDone,
        this, &CyMediaDisSession::imageDataDoneReceiver);
    connect(CyMediaI18n::instance(), &CyMediaI18n::languageChanged,
        this, &CyMediaDisSession::onLanguageChanged);

    CyMediaLog::instance().log_printf_Info(
        "[Session] pipeline created (stack=%u)", d->pipeline->stackSize());
}

CyMediaDisSession::~CyMediaDisSession() {
    if (!d) return;
    CyMediaLog::instance().log_printf_Debug("[Session] destroying");

    // 注入的面板可能比本对象活得久：先断开标注查询与事件过滤，避免悬空指针。
    if (d->mGrayTestWidget) d->mGrayTestWidget->clearRoiSnapshot();
    if (d->m_StretchWidget)  d->m_StretchWidget->removeEventFilter(this);

    if (d->pipeline) {
        d->pipeline->stop();
        delete d->pipeline;
        d->pipeline = nullptr;
    }
    if (d->m_frameCtx) {
        if (d->externalSource.load(std::memory_order_acquire)
            && QThread::currentThread() != d->m_frameCtxThread) {
            // 外部模式正常路径下 App 先 stop 通道并 releaseUploadContext；
            // 走到这里说明顺序错了，不跨线程 delete，只记录。
            CyMediaLog::instance().log_printf_Error(
                "[Session] external upload context leaked at destruction (owner=%p current=%p)",
                (void*)d->m_frameCtxThread, (void*)QThread::currentThread());
        }
        else {
            delete d->m_frameCtx;
        }
        d->m_frameCtx = nullptr;
    }

    delete d;
    d = nullptr;
}

//========================================================================================
// 绑定
//========================================================================================

bool CyMediaDisSession::attachView(CyMediaDisView* view) {
    if (!view) {
        CyMediaLog::instance().log_printf_Error("[Session] attachView(nullptr) ignored");
        return false;
    }
    if (d->view && d->view != view) {
        CyMediaLog::instance().log_printf_Warning(
            "[Session] view rebound (%p -> %p)", (void*)d->view, (void*)view);
    }
    d->view = view;
    return true;
}

CyMediaDisView* CyMediaDisSession::view() const {
    return d ? d->view : nullptr;
}

void CyMediaDisSession::setPanelParent(QWidget* parent) {
    d->panelParent = parent;
}

QWidget* CyMediaDisSession::panelParent() const {
    return d ? d->panelParent : nullptr;
}

void CyMediaDisSession::setItemProvider(CyDisDrawItem::IItemProvider* provider) {
    if (provider == this) {
        // 自身已经是 provider（子类重写了虚函数）；再存一份会形成递归调用。
        CyMediaLog::instance().log_printf_Warning(
            "[Session] setItemProvider(self) ignored; override the virtuals instead");
        provider = nullptr;
    }
    d->itemProvider = provider;
}

//========================================================================================
// Sink / IItemProvider
//========================================================================================

bool CyMediaDisSession::isReady() const {
    return d->view && d->view->glIsInit();
}

bool CyMediaDisSession::singleItemMode() const {
    // 没有标注能力时按"单图形模式"处理，即允许整幅图像统计。
    return d->itemProvider ? d->itemProvider->singleItemMode() : true;
}

bool CyMediaDisSession::drawing() const {
    return d->itemProvider && d->itemProvider->drawing();
}

//========================================================================================
// 图像输入
//========================================================================================

void CyMediaDisSession::setImageStackNum(uint32_t num) {
    const uint32_t old = d->pipeline->stackSize();
    d->pipeline->setStackSize(num);
    if (old != d->pipeline->stackSize()) {
        CyMediaLog::instance().log_printf_Info(
            "[Session] image stack size changed: %u -> %u", old, d->pipeline->stackSize());
    }
}

uint32_t CyMediaDisSession::imageStackNum() const {
    return d->pipeline ? d->pipeline->stackSize() : 0u;
}

bool CyMediaDisSession::upImageData(const CyMedia::ImageShowInfo& info, void* data, bool force /*= false*/) {
    // 清空后的短暂窗口内拒绝新帧，避免"空图"状态被立刻覆盖。
    if (d->clearImageTime.isValid() && d->clearImageTime.elapsed() < 300) {
        CyMediaLog::instance().log_printf_Debug(
            "[Session] frame rejected during clear cooldown (%lld/300 ms)",
            d->clearImageTime.elapsed());
        return false;
    }
    if (d->externalSource.load(std::memory_order_acquire)) {
        return pushExternal(info, data);
    }
    return d->pipeline->submit(info, data, force);
}

bool CyMediaDisSession::upImageFrame(const CyMedia::ImageShowInfo& info,
                                     std::shared_ptr<const CyMedia::FrameBuffer> frame,
                                     bool force /*= false*/) {
    if (!frame || !frame->data) {
        CyMediaLog::instance().log_printf_Error("[Session] upImageFrame: null frame/data");
        return false;
    }
    // 与 upImageData 保持一致：清空后的短暂窗口内拒绝新帧。
    if (d->clearImageTime.isValid() && d->clearImageTime.elapsed() < 300) {
        CyMediaLog::instance().log_printf_Debug(
            "[Session] frame rejected during clear cooldown (%lld/300 ms)",
            d->clearImageTime.elapsed());
        return false;
    }
    // 外源模式没有队列，只能退化为同步上传；frame 在返回前有效即可。
    if (d->externalSource.load(std::memory_order_acquire)) {
        return pushExternal(info, const_cast<uint8_t*>(frame->data));
    }
    return d->pipeline->submit(info, std::move(frame), force);
}

void CyMediaDisSession::registerImageCallBack(CyMedia::ImageFrameCallback func, void* pUser) {
    d->pipeline->setImageCallback(func, pUser);
}

//========================================================================================
// 外部帧源
//========================================================================================

void CyMediaDisSession::setExternalSource(bool enable) {
    if (!d) return;
    const bool old = d->externalSource.load(std::memory_order_acquire);
    if (old == enable) return;

    if (enable) {
        // 先停掉内置管线，避免它继续占线程/队列。
        d->pipeline->stop();
        d->pipeline->clear();
        d->externalSource.store(true, std::memory_order_release);
        d->hasExternalImage.store(false, std::memory_order_release);
        {
            QMutexLocker lock(&d->m_stateMutex);
            d->m_lastInfo = ImageShowInfo();
        }
        CyMediaLog::instance().log_printf_Info(
            "[Session] external source enabled (internal pipeline bypassed)");
    }
    else {
        d->externalSource.store(false, std::memory_order_release);
        d->hasExternalImage.store(false, std::memory_order_release);
        {
            QMutexLocker lock(&d->m_stateMutex);
            d->m_lastInfo = ImageShowInfo();
        }
        if (d->view) d->view->clearBackGround();
        CyMediaLog::instance().log_printf_Info(
            "[Session] external source disabled");
    }
}

bool CyMediaDisSession::isExternalSource() const {
    return d && d->externalSource.load(std::memory_order_acquire);
}

bool CyMediaDisSession::isRendererReady() const {
    return d && d->view && d->view->glIsInit();
}

void CyMediaDisSession::releaseUploadContext() {
    if (!d || !d->m_frameCtx) return;

    if (QThread::currentThread() != d->m_frameCtxThread) {
        // 不能在错误的线程 delete QOpenGLContext；宁可泄漏也不跨线程析构。
        CyMediaLog::instance().log_printf_Error(
            "[Session] releaseUploadContext called from wrong thread (owner=%p current=%p); context leaked",
            (void*)d->m_frameCtxThread, (void*)QThread::currentThread());
        d->m_frameCtx = nullptr;
        d->m_frameCtxThread = nullptr;
        return;
    }

    delete d->m_frameCtx;
    d->m_frameCtx = nullptr;
    d->m_frameCtxThread = nullptr;
    CyMediaLog::instance().log_printf_Debug("[Session] upload context released");
}

//========================================================================================
// 状态
//========================================================================================

void CyMediaDisSession::setInteractionEnabled(bool enable) {
    if (d->view) d->view->setInteractionEnabled(enable);
}

bool CyMediaDisSession::isInteractionEnabled() const {
    return d->view && d->view->isInteractionEnabled();
}

bool CyMediaDisSession::hasImage() const {
    if (d->externalSource.load(std::memory_order_acquire)) {
        return d->hasExternalImage.load(std::memory_order_acquire);
    }
    return d->pipeline->hasImage();
}

void CyMediaDisSession::clearImage() {
    if (!d->view) return;

    if (d->externalSource.load(std::memory_order_acquire)) {
        if (!d->hasExternalImage.load(std::memory_order_acquire)) return;

        ImageShowInfo last;
        {
            QMutexLocker lock(&d->m_stateMutex);
            last = d->m_lastInfo;
            d->m_lastInfo = ImageShowInfo();
        }
        d->hasExternalImage.store(false, std::memory_order_release);
        CyMediaLog::instance().log_printf_Info(
            "[Session] clear external image (last=%dx%d bit=%d format=%d)",
            last.width, last.height, int(last.bit), int(last.format));
        d->view->clearBackGround();
        d->view->zoomRaw(true);
        if (d->view->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff) {
            d->view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            d->view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        d->clearImageTime.start();
        return;
    }

    if (!d->pipeline->hasImage()) return;

    const ImageShowInfo last = d->pipeline->imageInfo();
    CyMediaLog::instance().log_printf_Info(
        "[Session] clear image (last=%dx%d bit=%d format=%d)",
        last.width, last.height, int(last.bit), int(last.format));
    d->pipeline->clear();
    d->view->clearBackGround();
    d->m_lastInfo = ImageShowInfo();   // 复位后下一帧会被判定为“尺寸变化”，从而重新套用视图模式
    d->view->zoomRaw(true);
    if (d->view->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff) {
        d->view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        d->view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    d->clearImageTime.start();
}

void CyMediaDisSession::setFrameCache(bool enable) {
    d->pipeline->setFrameCache(enable);
}

bool CyMediaDisSession::isFrameCacheEnabled() {
    return d->pipeline->isFrameCacheEnabled();
}

CyMedia::ImageShowInfo CyMediaDisSession::imageInfoCopy() const {
    if (d->externalSource.load(std::memory_order_acquire)) {
        QMutexLocker lock(&d->m_stateMutex);
        return d->m_lastInfo;
    }
    return d->pipeline->imageInfo();
}

double CyMediaDisSession::displayFps() const {
    if (!d->view || !d->view->imageDraw()) return 0.0;
    return d->view->imageDraw()->flushFps();
}

double CyMediaDisSession::dataFps() const {
    return d->pipeline ? d->pipeline->dataFps() : 0.0;
}

bool CyMediaDisSession::isDataSlow() const {
    return d->pipeline && d->pipeline->isDataSlow();
}

bool CyMediaDisSession::samplePixel(int x, int y, double* r, double* g, double* b, bool* gray) {
    return d->pipeline && d->pipeline->samplePixel(x, y, r, g, b, gray);
}

void CyMediaDisSession::setMousePos(int x, int y) {
    d->posX.store(x, std::memory_order_relaxed);
    d->posY.store(y, std::memory_order_relaxed);

    if (!d->pipeline || !d->pipeline->isDataSlow()) return;

    // 慢速数据源：鼠标移动时立即采样，节流 200ms。
    if (d->moveTimer.isValid() && d->moveTimer.elapsed() < 200) return;
    d->moveTimer.restart();

    double r = 0, g = 0, b = 0;
    bool gray = false;
    if (d->pipeline->samplePixel(x, y, &r, &g, &b, &gray)) {
        emit upPosPix(x, y, r, g, b, gray);
    }
    else {
        emit upPos(x, y);
    }
}

void CyMediaDisSession::stop() {
    if (d && d->pipeline) d->pipeline->stop();
}

//========================================================================================
// 显示效果
//========================================================================================

CyMedia::StretchType CyMediaDisSession::stretchType() {
    if (!d->view || !d->view->imageDraw()) return CyMedia::stretch_None;
    return d->view->imageDraw()->stretchType();
}

void CyMediaDisSession::setStretchType(CyMedia::StretchType type) {
    QMutexLocker lock(&d->m_stateMutex);
    // 外部手动设置优先：关闭内置面板的自动拉伸（面板可能尚未创建）
    if (d->m_StretchWidget) d->m_StretchWidget->setAutoStretch(false);
    if (type == CyMedia::stretch_None) {
        setStretchState(type,
            d->m_stretchRange.start, d->m_stretchRange.end, d->m_stretchRange.max, true);
        return;
    }

    const int max = stretchMaxForType(type);
    if (max <= 0) {
        setStretchState(type, 0, 0, 0, true);   // 记下类型，首帧后补量程
        return;
    }

    const bool typeChanged = (d->m_stretchType != type);

    if (typeChanged
        || d->m_stretchRange.max != max
        || d->m_stretchRange.end <= d->m_stretchRange.start) {
        // 任何类型切换都默认回到全量程，即“不拉伸”；
        // 首帧/位深变化导致量程变化时同样回到全量程。
        setStretchState(type, 0, max, max, true);
        return;
    }
}

void CyMediaDisSession::setStretchPara(uint32_t start /*= 0*/, uint32_t end /*= 0*/) {
    QMutexLocker lock(&d->m_stateMutex);
    if (d->m_StretchWidget) d->m_StretchWidget->setAutoStretch(false);
    const int max = stretchMaxForCurrentImage();
    if (max <= 0) {
        // 首帧前调用：暂存，等 imageInfoChangeReceiver 补量程
        d->m_pendingStretch = true;
        d->m_pendingStart = int(start);
        d->m_pendingEnd = int(end);
        if (d->m_stretchType == CyMedia::stretch_None)
            d->m_stretchType = CyMedia::stretch_Gray;
        syncOptions();
        CyMediaLog::instance().log_printf_Debug(
            "[Session] setStretchPara deferred: no image info yet (start=%u end=%u)",
            start, end);
        return;
    }

    auto type = d->m_stretchType;
    if (type == CyMedia::stretch_None) type = CyMedia::stretch_Gray;
    setStretchState(type, int(start), int(end), max, true);
}

CyMedia::StretchRange CyMediaDisSession::stretchRange() {
    if (!d) return CyMedia::StretchRange{};
    QMutexLocker lock(&d->m_stateMutex);
    return d->m_stretchRange;
}

bool CyMediaDisSession::isStretchEnabled() {
    if (!d) return false;
    QMutexLocker lock(&d->m_stateMutex);
    return d->m_stretchType != CyMedia::stretch_None
        && d->m_stretchRange.max > 0
        && d->m_stretchRange.end > d->m_stretchRange.start;
}

CyMedia::DemosaicingMethod CyMediaDisSession::Demosaic() {
    if (!d->view || !d->view->imageDraw()) return DEMOSAIC_BILINEAR;
    return d->view->imageDraw()->Demosaic();
}

void CyMediaDisSession::setDemosaic(CyMedia::DemosaicingMethod method) {
    if (!d->view || !d->view->imageDraw()) return;
    if (d->view->imageDraw()->Demosaic() == method) return;
    CyMediaLog::instance().log_printf_Debug(
        "[Session] demosaic method: %d -> %d",
        int(d->view->imageDraw()->Demosaic()), int(method));
    d->view->imageDraw()->setDemosaic(method);
    syncOptions();
    if (d->externalSource.load(std::memory_order_acquire)) {
        d->view->viewport()->update();
        return;
    }
    if (d->pipeline->isDataSlow() && hasImage()) {
        d->pipeline->requestReprocess(false);
        QMetaObject::invokeMethod(d->view->viewport(), "update", Qt::QueuedConnection);
        if (auto* thumb = d->view->thumnailWidget()) {
            QMetaObject::invokeMethod(thumb, "update", Qt::QueuedConnection);
        }
    }
}

CyMedia::YUVTransMethod CyMediaDisSession::YUVMethod() {
    if (!d->view || !d->view->imageDraw()) return BT601;
    return d->view->imageDraw()->yuvMethod();
}

void CyMediaDisSession::setYUVMethod(CyMedia::YUVTransMethod method) {
    if (!d->view || !d->view->imageDraw()) return;
    if (d->view->imageDraw()->yuvMethod() == method) return;
    CyMediaLog::instance().log_printf_Debug(
        "[Session] YUV method: %d -> %d",
        int(d->view->imageDraw()->yuvMethod()), int(method));
    d->view->imageDraw()->setYUVTMethod(method);
    syncOptions();
    if (d->externalSource.load(std::memory_order_acquire)) {
        d->view->viewport()->update();
        return;
    }
    if (d->pipeline->isDataSlow() && hasImage()) {
        d->pipeline->requestReprocess(false);
        QMetaObject::invokeMethod(d->view->viewport(), "update", Qt::QueuedConnection);
        if (auto* thumb = d->view->thumnailWidget()) {
            QMetaObject::invokeMethod(thumb, "update", Qt::QueuedConnection);
        }
    }
}

//========================================================================================
// 缩略图 / 滚动条
//========================================================================================

bool CyMediaDisSession::thumbnailEnable() {
    return d->view && d->view->thumbnailEnable();
}

void CyMediaDisSession::setThumbnailEnable(bool enable) {
    if (!d->view) return;
    if (d->m_AutoThumbnail) {
        CyMediaLog::instance().log_printf_Warning(
            "[Session] setThumbnailEnable ignored: auto-thumbnail mode is enabled");
        return;
    }
    CyMediaLog::instance().log_printf_Debug(
        "[Session] thumbnail %s", enable ? "enabled" : "disabled");
    d->view->setThumbnailEnable(enable);
    syncOptions();
}

bool CyMediaDisSession::thumbnailAutoEnable() {
    return d->m_AutoThumbnail;
}

void CyMediaDisSession::setThumbnailAutoEnable(bool enable) {
    d->m_AutoThumbnail = enable;
    CyMediaLog::instance().log_printf_Debug(
        "[Session] auto-thumbnail %s (threshold=%dx%d)",
        enable ? "enabled" : "disabled",
        d->m_AutoThumbnailSize.width(), d->m_AutoThumbnailSize.height());
    syncOptions();
    if (d->pipeline->isDataSlow()) {
        d->pipeline->requestReprocess(true, false);
    }
}

QSize CyMediaDisSession::thumbnailAutoEnableSize() {
    return d->m_AutoThumbnailSize;
}

void CyMediaDisSession::setThumbnailAutoEnableSize(const QSize size) {
    CyMediaLog::instance().log_printf_Debug(
        "[Session] auto-thumbnail threshold: %dx%d -> %dx%d",
        d->m_AutoThumbnailSize.width(), d->m_AutoThumbnailSize.height(),
        size.width(), size.height());
    d->m_AutoThumbnailSize = size;
    syncOptions();
    if (d->pipeline->isDataSlow()) {
        d->pipeline->requestReprocess(true, false);
    }
}

bool CyMediaDisSession::zoomScrollBarVisible() {
    return d->bZoomScrollBarIsShow;
}

void CyMediaDisSession::setZoomScrollBarVisible(bool show) {
    if (d->bZoomScrollBarIsShow == show) return;
    if (!show && d->view) {
        if (d->view->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff) {
            d->view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            d->view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
    }
    d->bZoomScrollBarIsShow = show;
}

//========================================================================================
// 管线配置
//========================================================================================

void CyMediaDisSession::syncOptions() {
    if (d->externalSource.load(std::memory_order_acquire)) return;
    if (!d->pipeline || !d->view) return;

    ImagePipeline::Options opt;
    opt.demosaic = d->view->imageDraw()->Demosaic();
    opt.yuv = d->view->imageDraw()->yuvMethod();

    opt.stretch = d->m_stretchType;
    opt.stretchRange = d->m_stretchRange;
    // 只读内部标志：管线配置不再依赖任何 UI 对象是否存在。
    opt.stretchPanelVisible = d->m_stretchPanelVisible.load(std::memory_order_relaxed);

    opt.thumbnailVisible = d->view->thumbnailVisible();

    opt.forceCpuBayer = false; // AHD 由 ImagePipeline 内部强制 CPU
    opt.forceCpuYuv = false;

    d->pipeline->setOptions(opt);
}

//========================================================================================
// 可选 UI：按需创建 / 注入
//========================================================================================

bool CyMediaDisSession::eventFilter(QObject* watched, QEvent* event) {
    if (watched == d->m_StretchWidget) {
        if (event->type() == QEvent::Show) {
            if (!d->m_stretchPanelVisible.load(std::memory_order_relaxed)) {
                d->m_stretchPanelVisible.store(true, std::memory_order_relaxed);
                syncOptions();
            }
        }
        else if (event->type() == QEvent::Hide) {
            if (d->m_stretchPanelVisible.load(std::memory_order_relaxed)) {
                d->m_stretchPanelVisible.store(false, std::memory_order_relaxed);
                syncOptions();
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

void CyMediaDisSession::onGrayTestDrawModeChange(int drawType, int emitType) {
    // 默认什么都不做：独立装配时由调用方自己把 ROI 形状请求接到标注层。
    Q_UNUSED(drawType);
    Q_UNUSED(emitType);
}

CyMediaDisGrayStretch* CyMediaDisSession::ensureStretchPanel() {
    if (d->m_StretchWidget) return d->m_StretchWidget;

    auto* panel = new CyMediaDisGrayStretch(d->panelParent);
    panel->setWindowFlag(Qt::Tool);
    panel->resize(800, 400);
    panel->setVisible(false);
    attachStretchPanel(panel, true);

    CyMediaLog::instance().log_printf_Debug("[Session] stretch panel created on demand");
    return d->m_StretchWidget;
}

CyMediaDisGrayTest* CyMediaDisSession::ensureGrayTestPanel() {
    if (d->mGrayTestWidget) return d->mGrayTestWidget;

    auto* panel = new CyMediaDisGrayTest(d->panelParent);
    panel->setWindowFlag(Qt::Tool);
    panel->resize(800, 400);
    panel->setVisible(false);
    attachGrayTestPanel(panel, true);

    CyMediaLog::instance().log_printf_Debug("[Session] gray test panel created on demand");
    return d->mGrayTestWidget;
}

CyMediaDisGrayStretch* CyMediaDisSession::stretchPanel() const {
    return d ? d->m_StretchWidget : nullptr;
}

CyMediaDisGrayTest* CyMediaDisSession::grayTestPanel() const {
    return d ? d->mGrayTestWidget : nullptr;
}

void CyMediaDisSession::setStretchPanel(CyMediaDisGrayStretch* panel, bool owned /*= false*/) {
    attachStretchPanel(panel, owned);
}

void CyMediaDisSession::setGrayTestPanel(CyMediaDisGrayTest* panel, bool owned /*= false*/) {
    attachGrayTestPanel(panel, owned);
}

void CyMediaDisSession::setStretchPanelVisible(bool visible) {
    if (!visible) {
        if (d->m_StretchWidget) d->m_StretchWidget->setVisible(false);
        syncOptions();
        return;
    }
    ensureStretchPanel();
    // 先同步再 show：避免 showEvent 的 needImage 读到旧面板值
    syncStretchPanelFromState();
    d->m_StretchWidget->setVisible(true);
    syncOptions();
}

void CyMediaDisSession::setGrayTestPanelVisible(bool visible) {
    if (visible) {
        ensureGrayTestPanel()->setVisible(true);
    }
    else if (d->mGrayTestWidget) {
        d->mGrayTestWidget->setVisible(false);
    }
}

void CyMediaDisSession::setThemeColor(const QColor& color) {
    d->m_themeColor = color;
    if (d->m_StretchWidget) d->m_StretchWidget->setThemeColor(color);
    if (d->mGrayTestWidget) d->mGrayTestWidget->setThemeColor(color);
}

QColor CyMediaDisSession::themeColor() const {
    return d->m_themeColor;
}

void CyMediaDisSession::attachStretchPanel(CyMediaDisGrayStretch* panel, bool owned) {
    if (d->m_StretchWidget == panel) return;
    detachStretchPanel();

    d->m_StretchWidget = panel;
    d->m_stretchPanelOwned = owned;
    if (!panel) {
        syncOptions();
        return;
    }

    panel->setThemeColor(d->m_themeColor);
    panel->installEventFilter(this);
    d->m_stretchPanelVisible.store(panel->isVisible(), std::memory_order_relaxed);

    connect(panel, &QObject::destroyed, this, [this](QObject* obj) {
        if (obj != d->m_StretchWidget) return;
        d->m_StretchWidget = nullptr;
        d->m_stretchPanelOwned = false;
        d->m_stretchPanelVisible.store(false, std::memory_order_relaxed);
        syncOptions();
        });
    connect(panel, &CyMediaDisGrayStretch::stretchParaChange,
        this, &CyMediaDisSession::onStretchPanelChanged);
    connect(panel, &CyMediaDisGrayStretch::stretchTypeChanged,
        this, &CyMediaDisSession::onStretchTypeChangedFromPanel);
    connect(panel, &CyMediaDisGrayStretch::needImage,
        this, &CyMediaDisSession::onGrayToolNeedImage);

    // 让面板立刻显示当前权威拉伸状态（例如首帧前就设置过参数）。
    syncStretchPanelFromState();
    syncOptions();
}

void CyMediaDisSession::attachGrayTestPanel(CyMediaDisGrayTest* panel, bool owned) {
    if (d->mGrayTestWidget == panel) return;
    detachGrayTestPanel();

    d->mGrayTestWidget = panel;
    d->m_grayTestPanelOwned = owned;
    if (!panel) return;

    panel->setThemeColor(d->m_themeColor);

    connect(panel, &QObject::destroyed, this, [this](QObject* obj) {
        if (obj != d->mGrayTestWidget) return;
        d->mGrayTestWidget = nullptr;
        d->m_grayTestPanelOwned = false;
        });
    connect(panel, &CyMediaDisGrayTest::needImage,
        this, &CyMediaDisSession::onGrayToolNeedImage);
    connect(panel, &CyMediaDisGrayTest::testModeChange, this,
        [this](int drawType, CyMediaDisGrayTest::testModeChangeType emitType) {
            onGrayTestDrawModeChange(drawType, int(emitType));
        });
}

void CyMediaDisSession::detachStretchPanel() {
    if (!d->m_StretchWidget) return;

    auto* panel = d->m_StretchWidget;
    d->m_StretchWidget = nullptr;
    d->m_stretchPanelVisible.store(false, std::memory_order_relaxed);
    panel->removeEventFilter(this);
    disconnect(panel, nullptr, this, nullptr);   // 含 destroyed 监听

    if (d->m_stretchPanelOwned) {
        d->m_stretchPanelOwned = false;
        panel->hide();
        panel->deleteLater();
    }
    syncOptions();
}

void CyMediaDisSession::detachGrayTestPanel() {
    if (!d->mGrayTestWidget) return;

    auto* panel = d->mGrayTestWidget;
    d->mGrayTestWidget = nullptr;
    disconnect(panel, nullptr, this, nullptr);   // 含 destroyed 监听

    if (d->m_grayTestPanelOwned) {
        d->m_grayTestPanelOwned = false;
        panel->hide();
        panel->deleteLater();
    }
}

void CyMediaDisSession::onLanguageChanged() {
    if (d->m_StretchWidget) d->m_StretchWidget->flushTrans();
    if (d->mGrayTestWidget) d->mGrayTestWidget->flushTrans();
}

//========================================================================================
// 帧处理
//========================================================================================

void CyMediaDisSession::ensureFrameContext() {
    QThread* cur = QThread::currentThread();
    if (d->m_frameCtx && d->m_frameCtxThread == cur) return;

    if (d->m_frameCtx) {
        if (d->externalSource.load(std::memory_order_acquire)) {
            // 外部模式要求上传线程固定；线程变化说明调用方违约。
            CyMediaLog::instance().log_printf_Error(
                "[Session] external upload thread changed (owner=%p current=%p); old context leaked and recreated",
                (void*)d->m_frameCtxThread, (void*)cur);
        }
        else {
            // 内置管线重启 worker 时沿用原行为。
            delete d->m_frameCtx;
        }
        d->m_frameCtx = nullptr;
        d->m_frameCtxThread = nullptr;
    }
    d->m_frameCtx = d->view->imageDraw()->createSharedContext();
    d->m_frameCtxThread = cur;
    if (!d->m_frameCtx) {
        // 逐帧重试，但只在首次失败时记录，避免刷屏。
        if (!d->m_frameCtxErrorLogged.exchange(true)) {
            CyMediaLog::instance().log_printf_Error(
                "[Session] create shared OpenGL context failed (thread=%p), texture upload disabled",
                (void*)QThread::currentThreadId());
        }
        return;
    }
    d->m_frameCtxErrorLogged.store(false);
    CyMediaLog::instance().log_printf_Debug(
        "[Session] frame upload context created (thread=%p)",
        (void*)QThread::currentThreadId());
}

bool CyMediaDisSession::shouldUpdateTools() {
    // 外部帧源没有 pipeline 的慢速/快速判定，统一按 100ms 节流。
    if (d->externalSource.load(std::memory_order_acquire)) {
        if (!d->m_ToolWUpTimer.isValid()) {
            d->m_ToolWUpTimer.start();
            return true;
        }
        if (d->m_ToolWUpTimer.elapsed() > d->m_upToolsTimeMs) {
            d->m_ToolWUpTimer.restart();
            return true;
        }
        return false;
    }

    if (d->pipeline->isDataSlow()) return true;
    if (!d->m_ToolWUpTimer.isValid()) {
        d->m_ToolWUpTimer.start();
        return true;
    }
    if (d->m_ToolWUpTimer.elapsed() > d->m_upToolsTimeMs) {
        d->m_ToolWUpTimer.restart();
        return true;
    }
    return false;
}

void CyMediaDisSession::updateTools(const PipelineFrame& frame) {
    ImageShowInfo info = frame.info;
    if (frame.updateStretch && frame.stretchPanelVisible && d->m_StretchWidget) {
        d->m_StretchWidget->upImageData(info, frame.data, frame.colorOpe);
    }
    if (d->mGrayTestWidget) {
        d->mGrayTestWidget->upImage(info, frame.data, frame.colorOpe);
    }
}

bool CyMediaDisSession::pushExternal(const ImageShowInfo& info, void* data) {
    if (!d->view) return false;
    if (!data || info.width <= 0 || info.height <= 0
        || info.bit <= 0 || info.length == 0) {
        CyMediaLog::instance().log_printf_Error(
            "[Session] external frame invalid: w=%d h=%d bit=%d len=%llu data=%p",
            info.width, info.height, int(info.bit), info.length, data);
        return false;
    }
    if (!d->view->glIsInit()) {
        return false;   // 渲染器尚未就绪，调用方重试/丢弃
    }

    bool sizeChanged = false;
    bool infoChanged = false;
    CyMedia::StretchType stretchType = CyMedia::stretch_None;
    CyMedia::StretchRange stretchRange;
    {
        QMutexLocker lock(&d->m_stateMutex);
        sizeChanged = d->m_lastInfo.width != info.width
            || d->m_lastInfo.height != info.height;
        infoChanged = sizeChanged
            || d->m_lastInfo.bit != info.bit
            || d->m_lastInfo.format != info.format
            || d->m_lastInfo.length != info.length
            || d->m_lastInfo.special_pixel != info.special_pixel;
        d->m_lastInfo = info;
        stretchType = d->m_stretchType;
        stretchRange = d->m_stretchRange;
    }

    if (infoChanged) {
        CyMediaLog::instance().log_printf_Info(
            "[Session] external image info changed: %dx%d bit=%d format=%d len=%llu",
            info.width, info.height, int(info.bit), int(info.format), info.length);
        // 与 onFrame 一致：先投递尺寸变化，让 UI 在纹理上传排队前套好视图模式。
        emit imageInfoChange(info, sizeChanged);
    }

    ImageColorOpe colorOpe;
    colorOpe.bayerFunc = d->view->imageDraw()->Demosaic();
    colorOpe.YUVFunc = d->view->imageDraw()->yuvMethod();
    colorOpe.stretchType = stretchType;
    colorOpe.stretch_S = stretchRange.start;
    colorOpe.stretch_E = stretchRange.end;

    // 鼠标像素颜色：外部模式没有 rawData 缓存，直接用本帧数据算。
    const int32_t x = d->posX.load(std::memory_order_relaxed);
    const int32_t y = d->posY.load(std::memory_order_relaxed);
    if (x >= 0 && y >= 0 && x < info.width && y < info.height) {
        if (!d->calcolorTimer.isValid()) {
            d->calcolorTimer.start();
        }
        else if (d->calcolorTimer.elapsed() > 200
            || d->view->imageDraw()->flushFps() <= 5.0) {
            ImageShowInfo sampleInfo = info;
            double r = 0.0, g = 0.0, b = 0.0;
            CyMediaCalc::calcCoordinateColor(sampleInfo,
                static_cast<uint8_t*>(data), x, y, &r, &g, &b, colorOpe);
            const bool gray = sampleInfo.isMono()
                || (sampleInfo.isBayer() && colorOpe.bayerFunc == DEMOSAIC_NONE)
                || (sampleInfo.isYUV() && colorOpe.YUVFunc == YUVTRANS_Y);
            emit upPosPix(x, y, r, g, b, gray);
            d->calcolorTimer.restart();
        }
    }

    if (shouldUpdateTools()) {
        PipelineFrame toolFrame;
        toolFrame.info = info;
        toolFrame.data = static_cast<uint8_t*>(data);
        toolFrame.colorOpe = colorOpe;
        toolFrame.updateDisplay = true;
        toolFrame.updateStretch = true;
        toolFrame.stretchPanelVisible = d->m_stretchPanelVisible.load(std::memory_order_relaxed);
        toolFrame.stretch = stretchRange;
        updateTools(toolFrame);
    }

    // 首帧/分辨率变化：等 UI 把 sceneRect 调整到新尺寸，避免第一帧按旧比例画。
    if (sizeChanged) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 500) {
            if (d->view->sceneRect().width() == info.width
                && d->view->sceneRect().height() == info.height) {
                break;
            }
            QThread::msleep(1);
        }
    }

    ensureFrameContext();
    if (!d->m_frameCtx) return false;

    const bool uploaded = d->view->imageDraw()->upBackGround(
        info, static_cast<uint8_t*>(data), d->m_frameCtx);
    if (uploaded) {
        d->hasExternalImage.store(true, std::memory_order_release);
        if (d->m_uploadFailed.exchange(false)) {
            CyMediaLog::instance().log_printf_Info(
                "[Session] external texture upload recovered");
        }
        emit imageDataDone(info);
    }
    else if (!d->m_uploadFailed.exchange(true)) {
        CyMediaLog::instance().log_printf_Warning(
            "[Session] external texture upload failed: %dx%d bit=%d format=%d",
            info.width, info.height, int(info.bit), int(info.format));
    }
    return uploaded;
}

void CyMediaDisSession::onFrame(const PipelineFrame& frame) {
    if (!d->view) return;

    // 1) 图像尺寸/格式变化通知（在工作线程发出，Qt 自动排队到 UI 线程）。
    const bool sizeChanged = d->m_lastInfo.width != frame.info.width
        || d->m_lastInfo.height != frame.info.height;
    bool infoChanged = sizeChanged
        || d->m_lastInfo.bit != frame.info.bit
        || d->m_lastInfo.format != frame.info.format
        || d->m_lastInfo.length != frame.info.length
        || d->m_lastInfo.special_pixel != frame.info.special_pixel;
    if (infoChanged) {
        d->m_lastInfo = frame.info;
        CyMediaLog::instance().log_printf_Info(
            "[Session] image info changed: %dx%d bit=%d format=%d len=%llu",
            frame.info.width, frame.info.height,
            int(frame.info.bit), int(frame.info.format), frame.info.length);
        emit imageInfoChange(frame.info, sizeChanged);
    }

    // 2) 鼠标像素颜色（节流）。
    if (d->calcolorTimer.isValid()) {
        if (d->calcolorTimer.elapsed() > 200 || d->view->imageDraw()->flushFps() <= 5.0) {
            double r = 0, g = 0, b = 0;
            bool gray = false;
            if (d->pipeline->samplePixel(d->posX, d->posY, &r, &g, &b, &gray))
                emit upPosPix(d->posX, d->posY, r, g, b, gray);
            else
                emit upPos(d->posX, d->posY);
            d->calcolorTimer.restart();
        }
    }
    else {
        d->calcolorTimer.start();
    }

    // 3) 辅助面板（帧率低时每帧，高帧率时节流到 (1000/m_upToolsTimeMs) Hz）。
    if (shouldUpdateTools()) {
        updateTools(frame);
    }

    // 4) 上传纹理并请求刷新。
    if (frame.updateDisplay) {
        //等待尺寸调整完毕
        if (sizeChanged) {
            QElapsedTimer t;
            t.start();
            while (d->pipeline->isRunning() && t.elapsed() < 500) {
                if (d->view->sceneRect().width() == frame.info.width
                    && d->view->sceneRect().height() == frame.info.height) {
                    break;
                }
                QThread::msleep(1);
            }
            if (!d->pipeline->isRunning()) return;   // 管线正在停止，丢弃本帧
        }
        ensureFrameContext();
        if (!d->m_frameCtx) return;

        const bool uploaded = d->view->imageDraw()->upBackGround(frame.info, frame.data, d->m_frameCtx);
        if (uploaded) {
            if (d->m_uploadFailed.exchange(false)) {
                CyMediaLog::instance().log_printf_Info(
                    "[Session] texture upload recovered");
            }
        }
        else if (!d->m_uploadFailed.exchange(true)) {
            CyMediaLog::instance().log_printf_Warning(
                "[Session] texture upload failed: %dx%d bit=%d format=%d "
                "(further failures suppressed until recovery)",
                frame.info.width, frame.info.height,
                int(frame.info.bit), int(frame.info.format));
        }
        emit imageDataDone(frame.info);
    }
}

void CyMediaDisSession::imageInfoChangeReceiver(CyMedia::ImageShowInfo info, bool sizeChanged) {
    if (!d->view) return;

    // 首帧 / 分辨率变化：**先**把视图设成目标模式，再更新场景矩形。
    // 详见 Display.cpp 中同名实现的历史说明。
    if (auto* scene = d->view->scene()) {
        scene->setSceneRect(QRect(0, 0, info.width, info.height));
    }
    d->view->sceneRectUp(QRect(0, 0, info.width, info.height));
    updateStretchForImageInfo(info);
    if (sizeChanged) {
        const bool fit = info.width > d->view->viewport()->width()
            || info.height > d->view->viewport()->height();
        d->view->applyViewMode(fit, QSize(info.width, info.height));
        // 此时还没有图像，缩略图可见性判断会失败，留到 imageDataDone 补一次。
        d->m_pendingThumbRefresh = true;
    }
    emit imageSizeChanged(info.width, info.height, info.bit);
}

void CyMediaDisSession::imageDataDoneReceiver(CyMedia::ImageShowInfo info) {
    if (!d->view) return;

    if (d->bZoomScrollBarIsShow && d->view->horizontalScrollBarPolicy() != Qt::ScrollBarAsNeeded) {
        d->view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        d->view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    }

    if (d->m_AutoThumbnail) {
        d->view->setThumbnailEnable(info.width >= d->m_AutoThumbnailSize.width()
            || info.height >= d->m_AutoThumbnailSize.height());
    }
    if (d->m_pendingThumbRefresh) {
        // 缩放已在 imageInfoChange 阶段应用（那时还没有图像），
        // 这里图像已上屏，按“已有图像”补一次缩略图刷新。
        d->m_pendingThumbRefresh = false;
        d->view->refreshThumbnail();
    }
    else if (d->view->thumbnailVisible()) {
        d->view->thumnailWidget()->update();
    }
    // 视图刷新已由渲染器在 upBackGround 里排队投递一次，这里不再重复 update(),
    // 否则每帧两次全视口重绘会让 MinimalViewportUpdate 失去意义。
    syncOptions();
}

//========================================================================================
// 面板驱动的重处理
//========================================================================================

void CyMediaDisSession::onStretchTypeChangedFromPanel() {
    if (!d->m_StretchWidget) return;
    // 类型切换同样交给权威状态处理：Lab 与 Gray/HSV 量程不同，必须重算 max。
    setStretchType(d->m_StretchWidget->stretchtype());
    syncOptions();
}

void CyMediaDisSession::onGrayToolNeedImage() {
    if (d->externalSource.load(std::memory_order_acquire)) {
        // 外部模式没有原始帧缓存：请求 App 重推最近一帧。
        emit needUpImage();
        return;
    }

    if (!d->pipeline->isDataSlow()) return;

    syncOptions();
    if (d->pipeline && d->pipeline->isDataSlow()) {
        d->pipeline->requestReprocess(true, true, true);
    }
}

void CyMediaDisSession::onStretchPanelChanged() {
    if (!d->m_StretchWidget) return;

    bool changed = false;
    // 面板已隐藏（如 closeEvent）时只更新 options，不反向改状态
    if (d->m_StretchWidget->isVisible()) {
        changed = updateStretchFromPanel();
    }

    syncOptions();

    if (d->externalSource.load(std::memory_order_acquire)) {
        // 外部模式下拉伸已直接更新 GL uniform，无需内部重处理。
        if (changed && d->view) d->view->viewport()->update();
        return;
    }

    if (changed && d->pipeline && d->pipeline->isDataSlow()) {
        d->pipeline->requestReprocess(true, true, true);
    }
}

bool CyMediaDisSession::updateStretchFromPanel() {
    if (!d->m_StretchWidget) return false;
    const auto pv = d->m_StretchWidget->stretchValue();
    if (pv.max <= 0 || pv.end <= pv.start) return false;
    return setStretchState(d->m_StretchWidget->stretchtype(),
        pv.start, pv.end, pv.max, true);
}

void CyMediaDisSession::updateStretchForImageInfo(const ImageShowInfo& info) {
    QMutexLocker lock(&d->m_stateMutex);
    int newMax = bitMaxFor(info.bit);
    if (d->m_stretchType == CyMedia::stretch_Lab) newMax = 100;
    if (newMax <= 0) return;
    const int oldMax = d->m_stretchRange.max;
    if (oldMax == newMax && !d->m_pendingStretch) return;

    int start = d->m_stretchRange.start;
    int end = d->m_stretchRange.end;

    if (d->m_pendingStretch) {
        start = d->m_pendingStart;
        end = d->m_pendingEnd;
        d->m_pendingStretch = false;
    }
    else if (oldMax <= 0 || (start == 0 && end == oldMax)) {
        // 首帧或之前就是全量程：跟着位深扩展到新的全量程，
        // 否则 8bit 的 0~255 会被当成"绝对窗口"原样 clamp 到 12bit。
        start = 0;
        end = newMax;
    }

    if (d->m_stretchType == CyMedia::stretch_None) {
        // 拉伸未启用时不会走 setStretchState（None 分支直接返回），
        // 但量程仍必须记录，否则之后再打开面板还是旧的 0~255。
        start = qBound(0, start, newMax - 1);
        end = qBound(start + 1, end, newMax);
        d->m_stretchRange = { start, end, newMax };
        syncStretchPanelFromState();
        return;
    }

    // 策略：绝对窗口只做 clamp；越界部分收回新量程。
    setStretchState(d->m_stretchType, start, end, newMax, true);
}

void CyMediaDisSession::syncStretchPanelFromState() {
    QMutexLocker lock(&d->m_stateMutex);
    if (!d->m_StretchWidget) return;

    CyMedia::StretchType type = d->m_stretchType;
    int start = d->m_stretchRange.start;
    int end = d->m_stretchRange.end;
    int max = d->m_stretchRange.max;

    if (type == CyMedia::stretch_None) {
        // 未启用拉伸：面板显示 None + 当前位深满量程（中性状态）
        int imageMax = stretchMaxForType(CyMedia::stretch_None);
        if (imageMax <= 0) imageMax = d->m_stretchRange.max;
        if (imageMax <= 0) return;
        max = imageMax;
        start = 0;
        end = max;
    }
    else if (max <= 0) {
        return;
    }

    const auto pv = d->m_StretchWidget->stretchValue();
    if (d->m_StretchWidget->stretchtype() == type
        && pv.start == start && pv.end == end && pv.max == max) {
        return;   // 一致，不恢复
    }

    // 不一致：以权威状态恢复面板（setStretchValue 内部 blockSignals）
    d->m_StretchWidget->setStretchValue(type, start, end, max);
}

void CyMediaDisSession::applyStretch(bool requestRepaint) {
    QMutexLocker lock(&d->m_stateMutex);
    if (!d->view || !d->view->imageDraw()) return;

    const bool enabled = (d->m_stretchType != CyMedia::stretch_None)
        && d->m_stretchRange.max > 0
        && d->m_stretchRange.end > d->m_stretchRange.start;

    if (enabled) {
        d->view->imageDraw()->setStretchType(d->m_stretchType);
        d->view->imageDraw()->setStreaChPara(
            d->m_stretchRange.start, d->m_stretchRange.end, d->m_stretchRange.max);
    }
    else {
        d->view->imageDraw()->setStretchType(CyMedia::stretch_None);
    }

    syncOptions();

    if (requestRepaint) {
        d->view->viewport()->update();
        // 缩略图窗口在首次 show 之后才创建，这里必须判空。
        if (auto* thumb = d->view->thumnailWidget()) {
            if (thumb->isVisible()) thumb->update();
        }
    }
}

bool CyMediaDisSession::setStretchState(CyMedia::StretchType type, int start, int end, int max, bool notify) {
    QMutexLocker lock(&d->m_stateMutex);
    if (type == CyMedia::stretch_None) {
        if (d->m_stretchType == CyMedia::stretch_None) return false;
        d->m_stretchType = type;
        applyStretch(true);
        syncStretchPanelFromState();
        if (notify)
            emit stretchChanged(int(type),
                d->m_stretchRange.start, d->m_stretchRange.end, d->m_stretchRange.max);
        return true;
    }

    if (max <= 0) {
        if (d->m_stretchType == type) return false;
        d->m_stretchType = type;
        applyStretch(true);
        if (notify)
            emit stretchChanged(int(type), start, end, max);
        return true;
    }

    start = qBound(0, start, max - 1);
    end = qBound(start + 1, end, max);

    if (d->m_stretchType == type
        && d->m_stretchRange.start == start
        && d->m_stretchRange.end == end
        && d->m_stretchRange.max == max) {
        return false;
    }

    d->m_stretchType = type;
    d->m_stretchRange = { start, end, max };
    d->m_pendingStretch = false;

    applyStretch(true);
    syncStretchPanelFromState();

    if (notify)
        emit stretchChanged(int(type), start, end, max);
    return true;
}

int CyMediaDisSession::stretchMaxForType(CyMedia::StretchType type) const {
    if (type == CyMedia::stretch_Lab) return 100;
    // 还没有图像时不要用 ImageShowInfo 的默认位深（8）去算量程，
    // 否则会在首帧前就按 0~255 应用拉伸，并把“首帧后补量程”的暂存逻辑绕过去。
    if (!hasImage()) return 0;
    if (d->externalSource.load(std::memory_order_acquire)) {
        return bitMaxFor(d->m_lastInfo.bit);
    }
    return bitMaxFor(d->pipeline->imageInfo().bit);
}

int CyMediaDisSession::stretchMaxForCurrentImage() const {
    QMutexLocker lock(&d->m_stateMutex);
    return stretchMaxForType(d->m_stretchType);
}

}
