/**
 * @file CyTestFramePipeline.h
 * @brief Demo 侧的应用帧管线：环缓冲 + 单一推送线程 + 最近一帧缓存。
 *
 * @details
 *  `CyMedia` 3.0 不再提供队列/工作线程/原始帧缓存，这些由应用层自己实现。
 *  本类就是 demo 的"应用层管线"：
 *  - `submit()` 可从采集线程、回放线程调用，内部只保留最新一帧（latest-wins）；
 *  - 只有一个推送线程调用 `CyMediaDisView::upImage()`，满足"同一 View 固定线程"；
 *  - 保存最近一帧，供面板 `needImage` 重推、鼠标颜色采样使用；
 *  - 停止时在推送线程内调用 `releaseUploadContext()`。
 */
#pragma once

#include "common/ImageTypes.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>

#include <memory>
#include <vector>

class CyMediaDisView;
class QThread;

namespace CyMedia {
namespace Widgets {
class CyMediaDisGrayStretch;
class CyMediaDisGrayTest;
} // namespace Widgets
} // namespace CyMedia

class CyTestFramePipeline : public QObject {
    Q_OBJECT

public:
    struct Frame {
        CyMedia::ImageShowInfo info;
        std::vector<uint8_t> data;
        quint64 seq = 0;
        int attempts = 0;
    };

public:
    explicit CyTestFramePipeline(CyMediaDisView* view, QObject* parent = nullptr);
    ~CyTestFramePipeline() override;

    CyTestFramePipeline(const CyTestFramePipeline&) = delete;
    CyTestFramePipeline& operator=(const CyTestFramePipeline&) = delete;

    /// 启动唯一的推送线程；可重复调用。
    bool start();
    /// 停止推送线程并在该线程内释放上传上下文；必须在 View 销毁前调用。
    void stop();

    /// 任意生产线程调用；拷贝一帧进"最新待推"槽（latest-wins）。
    bool submit(const CyMedia::ImageShowInfo& info, const uint8_t* data);

    /// 面板需要图像时调用：下一次推送重发最近一帧。
    void repushLatest();

    /// 清掉待推/最近一帧（例如清空图像后，避免旧帧回填）。
    void clear();

    /// 最近一次成功推送的帧（只读；不复制数据）。
    std::shared_ptr<const Frame> latestFrame(CyMedia::ImageShowInfo* info = nullptr) const;

    /// 最近 500ms 内是否有新帧提交。
    bool isStreaming() const;

    double pushFps() const;

    /// 面板喂帧（推送线程内调用；指针归 demo 所有）。
    void setPanels(CyMedia::Widgets::CyMediaDisGrayStretch* stretch,
        CyMedia::Widgets::CyMediaDisGrayTest* hist);

signals:
    void pushed(quint64 total);
    void pushFailed(const QString& reason);

private:
    friend class CyTestFrameWorker;

    std::shared_ptr<Frame> takeFrame(bool* repush);
    void requeue(const std::shared_ptr<Frame>& frame);
    void publishLatest(const std::shared_ptr<Frame>& frame);
    void recordPushed();
    void recordFailed(const QString& reason);

private:
    CyMediaDisView* m_view = nullptr;
    CyMedia::Widgets::CyMediaDisGrayStretch* m_stretch = nullptr;
    CyMedia::Widgets::CyMediaDisGrayTest* m_hist = nullptr;

    QThread* m_thread = nullptr;
    QObject* m_worker = nullptr;

    mutable QMutex m_mutex;
    std::shared_ptr<Frame> m_pending;
    std::shared_ptr<Frame> m_latest;
    bool m_repush = false;
    quint64 m_pendingSeq = 0;

    QElapsedTimer m_lastSubmit;
    QElapsedTimer m_fpsTimer;
    quint64 m_fpsCount = 0;
    quint64 m_pushedTotal = 0;
    double m_pushFps = 0.0;
};
