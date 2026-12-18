#include "CyTestFramePipeline.h"

#include "View/Render/CyMediaDisView.h"
#include "View/Widgets/GrayMeasurement.h"
#include "View/Widgets/GrayStretch.h"

#include <QElapsedTimer>
#include <QMetaObject>
#include <QMutexLocker>
#include <QThread>
#include <QTimer>

using CyMedia::Widgets::CyMediaDisGrayStretch;
using CyMedia::Widgets::CyMediaDisGrayTest;

namespace {
    constexpr int kPollIntervalMs = 5;
    constexpr int kStreamingWindowMs = 500;
    constexpr int kPanelFeedIntervalMs = 100;
    constexpr int kMaxUploadAttempts = 3;
}

//========================================================================================
// 推送线程 worker：唯一调用 view->upImage() 的地方
// ========================================================================================
class CyTestFrameWorker : public QObject {
public:
    CyTestFrameWorker(CyTestFramePipeline* pipeline, CyMediaDisView* view)
        : m_pipeline(pipeline)
        , m_view(view) {
    }

    void start() {
        if (m_timer) return;
        m_timer = new QTimer(this);
        m_timer->setInterval(kPollIntervalMs);
        QObject::connect(m_timer, &QTimer::timeout, this, [this]() { tick(); });
        m_timer->start();
    }

    void stop() {
        if (m_timer) {
            m_timer->stop();
            m_timer->deleteLater();
            m_timer = nullptr;
        }
        // 必须在创建上传上下文的同一线程调用。
        if (m_view) m_view->releaseUploadContext();
    }

private:
    void tick() {
        if (!m_pipeline || !m_view) return;
        if (!m_view->isRendererReady()) return;

        bool repush = false;
        auto frame = m_pipeline->takeFrame(&repush);
        if (!frame) return;

        if (!m_view->upImage(frame->info, frame->data.data())) {
            if (frame->attempts < kMaxUploadAttempts) {
                ++frame->attempts;
                m_pipeline->requeue(frame);
            }
            else {
                m_pipeline->recordFailed(
                    QStringLiteral("upload failed: %1x%2 format=%3")
                    .arg(frame->info.width).arg(frame->info.height).arg(int(frame->info.format)));
            }
            return;
        }

        m_pipeline->publishLatest(frame);
        feedPanels(*frame, repush);
        m_pipeline->recordPushed();
    }

    void feedPanels(const CyTestFramePipeline::Frame& frame, bool force) {
        auto* stretch = m_pipeline ? m_pipeline->m_stretch : nullptr;
        auto* hist = m_pipeline ? m_pipeline->m_hist : nullptr;
        if (!stretch && !hist) return;
        if (!force && m_panelTimer.isValid()
            && m_panelTimer.elapsed() < kPanelFeedIntervalMs) {
            return;
        }
        m_panelTimer.restart();

        // 与旧 Display 一样：面板在推送线程算，结果用队列信号回 UI。
        // 用"已完成 CPU 转换"的帧，MJPG/10P/AHD 直方图才是对的。
        CyMedia::ImageShowInfo info = m_view->lastFrameInfo();
        const uint8_t* data = m_view->lastFrameData();
        if (data == nullptr) return;
        Q_UNUSED(frame);
        const CyMedia::ImageColorOpe ope = m_view->colorOpe();
        if (stretch) {
            stretch->upImageData(info, const_cast<uint8_t*>(data), ope);
        }
        if (hist) {
            hist->upImage(info, const_cast<uint8_t*>(data), ope);
        }
    }

private:
    CyTestFramePipeline* m_pipeline = nullptr;
    CyMediaDisView* m_view = nullptr;
    QTimer* m_timer = nullptr;
    QElapsedTimer m_panelTimer;
};

CyTestFramePipeline::CyTestFramePipeline(CyMediaDisView* view, QObject* parent /*= nullptr*/)
    : QObject(parent)
    , m_view(view) {
}

CyTestFramePipeline::~CyTestFramePipeline() {
    stop();
}

bool CyTestFramePipeline::start() {
    if (!m_view) return false;
    if (m_thread) return true;

    m_thread = new QThread(this);
    auto* worker = new CyTestFrameWorker(this, m_view);
    m_worker = worker;
    worker->moveToThread(m_thread);

    connect(m_thread, &QThread::started, worker, [worker]() { worker->start(); });
    connect(m_thread, &QThread::finished, worker, &QObject::deleteLater);
    m_thread->start();
    return true;
}

void CyTestFramePipeline::stop() {
    if (!m_thread) return;

    // 阻塞调用保证 releaseUploadContext() 在推送线程执行；最坏情况等一次
    // upImage 的 500ms 尺寸同步超时，不会永久互锁。
    if (m_thread->isRunning() && m_worker) {
        QMetaObject::invokeMethod(m_worker, [w = m_worker]() {
            static_cast<CyTestFrameWorker*>(w)->stop();
            }, Qt::BlockingQueuedConnection);
    }

    m_thread->quit();
    m_thread->wait();
    m_thread = nullptr;
    m_worker = nullptr;
}

bool CyTestFramePipeline::submit(const CyMedia::ImageShowInfo& info, const uint8_t* data) {
    if (!data || info.width <= 0 || info.height <= 0
        || info.bit <= 0 || info.length == 0) {
        return false;
    }

    auto frame = std::make_shared<Frame>();
    frame->info = info;
    frame->data.assign(data, data + info.length);

    {
        QMutexLocker lock(&m_mutex);
        frame->seq = ++m_pendingSeq;
        m_pending = frame;   // latest wins：未推送的旧帧直接丢弃
        m_lastSubmit.restart();
    }
    return true;
}

void CyTestFramePipeline::repushLatest() {
    QMutexLocker lock(&m_mutex);
    if (m_latest) m_repush = true;
}

void CyTestFramePipeline::clear() {
    QMutexLocker lock(&m_mutex);
    m_pending.reset();
    m_latest.reset();
    m_repush = false;
}

std::shared_ptr<const CyTestFramePipeline::Frame> CyTestFramePipeline::latestFrame(
    CyMedia::ImageShowInfo* info) const {
    QMutexLocker lock(&m_mutex);
    if (info && m_latest) *info = m_latest->info;
    return m_latest;
}

bool CyTestFramePipeline::isStreaming() const {
    QMutexLocker lock(&m_mutex);
    return m_lastSubmit.isValid() && m_lastSubmit.elapsed() < kStreamingWindowMs;
}

double CyTestFramePipeline::pushFps() const {
    QMutexLocker lock(&m_mutex);
    return m_pushFps;
}

void CyTestFramePipeline::setPanels(
    CyMediaDisGrayStretch* stretch, CyMediaDisGrayTest* hist) {
    m_stretch = stretch;
    m_hist = hist;
}

std::shared_ptr<CyTestFramePipeline::Frame> CyTestFramePipeline::takeFrame(bool* repush) {
    QMutexLocker lock(&m_mutex);
    if (m_pending) {
        auto frame = m_pending;
        m_pending.reset();
        return frame;
    }
    if (m_repush && m_latest) {
        m_repush = false;
        if (repush) *repush = true;
        return m_latest;
    }
    return std::shared_ptr<Frame>();
}

void CyTestFramePipeline::requeue(const std::shared_ptr<Frame>& frame) {
    if (!frame) return;
    QMutexLocker lock(&m_mutex);
    if (!m_pending) m_pending = frame;
}

void CyTestFramePipeline::publishLatest(const std::shared_ptr<Frame>& frame) {
    QMutexLocker lock(&m_mutex);
    m_latest = frame;
}

void CyTestFramePipeline::recordPushed() {
    quint64 total = 0;
    {
        QMutexLocker lock(&m_mutex);
        ++m_pushedTotal;
        ++m_fpsCount;
        total = m_pushedTotal;
        if (!m_fpsTimer.isValid()) {
            m_fpsTimer.start();
        }
        else if (m_fpsTimer.elapsed() >= 1000) {
            m_pushFps = double(m_fpsCount) * 1000.0 / double(m_fpsTimer.elapsed());
            m_fpsTimer.restart();
            m_fpsCount = 0;
        }
    }

    QMetaObject::invokeMethod(this, [this, total]() { emit pushed(total); },
        Qt::QueuedConnection);
}

void CyTestFramePipeline::recordFailed(const QString& reason) {
    QMetaObject::invokeMethod(this, [this, reason]() { emit pushFailed(reason); },
        Qt::QueuedConnection);
}
