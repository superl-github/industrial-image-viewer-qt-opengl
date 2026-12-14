/**
 * @file CyMediaDisImagePresenter.h
 * @brief 把"一帧图像"送到 CyMediaDisView 的内部适配层。
 *
 * @details
 *  本类是 `CyMediaDisView` 的私有实现细节（不安装、不导出）：
 *  - 管理按线程复用的共享 OpenGL 上传上下文；
 *  - 同步接收调用方推入的帧，必要时先让 UI 线程把场景矩形/缩放调好再上传；
 *  - 维护最近一次显示的图像信息、清空冷却与缩略图刷新；
 *  - 不做队列、不做工作线程、不缓存原始帧——这些是应用层的职责。
 *
 *  线程约定与旧 `CyMediaDisSession` 的外源模式一致：同一实例的 `upImage()`
 *  必须始终由同一个线程调用，并在该线程退出前调用 `releaseUploadContext()`。
 */
#pragma once

#include "common/ImageTypes.h"
#include "../DisplayTypes.h"
#include "ImageProcessor.h"

#include <QObject>
#include <QElapsedTimer>
#include <QMutex>
#include <QSemaphore>

#include <atomic>

class CyMediaDisView;
class QOpenGLContext;
class QThread;

class CyMediaDisImagePresenter : public QObject {
    Q_OBJECT

public:
    explicit CyMediaDisImagePresenter(CyMediaDisView* view, QObject* parent = nullptr);
    ~CyMediaDisImagePresenter() override;

    CyMediaDisImagePresenter(const CyMediaDisImagePresenter&) = delete;
    CyMediaDisImagePresenter& operator=(const CyMediaDisImagePresenter&) = delete;

    /**
     * @brief 同步上传一帧；返回后 data 即可释放。
     * @note 渲染器未初始化、清空后 300ms 内、或尺寸同步超时会返回 false。
     */
    bool upImage(const CyMedia::ImageShowInfo& info, void* data);

    /// 由上传线程调用；错误线程只记录，不跨线程 delete。
    void releaseUploadContext();

    bool isRendererReady() const;
    bool hasImage() const;
    CyMedia::ImageShowInfo imageInfo() const;
    /// 最近一次成功上传时已完成 CPU 转换的图像信息/数据（仅推帧线程使用；
    /// data 在下一次 upImage 前有效）。供应用层立即喂直方图/面板。
    CyMedia::ImageShowInfo lastFrameInfo() const;
    const uint8_t* lastFrameData() const;
    void clearImage();
    double displayFps() const;

    //==================== 拉伸（UI 线程） ====================
    CyMedia::StretchType stretchType() const;
    void setStretchType(CyMedia::StretchType type);
    void setStretchPara(uint32_t start = 0, uint32_t end = 0);
    CyMedia::StretchRange stretchRange() const;
    bool isStretchEnabled() const;
    /// 当前显示参数（Demosaic/YUV/拉伸），供应用层在自有帧上复算颜色。
    CyMedia::ImageColorOpe colorOpe() const;

signals:
    /// 在 UI 线程发出；w/h/bit 为本次上传的图像信息。
    void imageSizeChanged(int32_t w, int32_t h, int nbit);
    /// 拉伸参数变化：type 0=None 1=Gray 2=HSV 3=Lab。
    void stretchChanged(int type, int start, int end, int max);

private:
    bool ensureUploadContext();
    bool requestInfoUpdate(const CyMedia::ImageShowInfo& info, bool sizeChanged);
    void applyInfoUpdate(const CyMedia::ImageShowInfo& info, bool sizeChanged);
    void postUploadUi();

    void applyStretch(bool requestRepaint);
    bool setStretchState(CyMedia::StretchType type, int start, int end, int max, bool notify);
    void updateStretchForImageInfo(const CyMedia::ImageShowInfo& info);
    int stretchMaxForType(CyMedia::StretchType type) const;
    int stretchMaxForCurrentImage() const;

private:
    CyMediaDisView* m_view = nullptr;

    QOpenGLContext* m_uploadCtx = nullptr;
    QThread* m_uploadThread = nullptr;
    std::atomic<bool> m_ctxErrorLogged{ false };

    mutable QMutex m_infoMutex;
    CyMedia::ImageShowInfo m_info;

    QElapsedTimer m_clearTimer;
    std::atomic<bool> m_hasImage{ false };
    std::atomic<bool> m_uploadFailed{ false };
    std::atomic<bool> m_pendingThumbRefresh{ false };

    CyMedia::ImageShowInfo m_lastFrameInfo;
    const uint8_t* m_lastFrameData = nullptr;

    /// 非 UI 线程推帧时等待 UI 把尺寸/缩放套用完毕；不用 BlockingQueuedConnection。
    QSemaphore m_infoApplied;

    /// CPU 格式转换（仅上传线程使用）。
    CyMedia::ImageProcessor m_processor;

    // 拉伸权威状态：只在 UI 线程读写（与应用的面板同步同线程）。
    CyMedia::StretchType m_stretchType = CyMedia::stretch_None;
    CyMedia::StretchRange m_stretchRange;
    bool m_pendingStretch = false;
    int m_pendingStart = 0;
    int m_pendingEnd = 0;
};
