/**
 * @file CySessionWindow.h
 * @brief 外部管线演示：自己建帧队列/生产线程，用 Session 只做显示与面板。
 *
 * @details
 *  本窗口演示的是 README 5.1「外部帧源」+ 5.2「脱离门面装配」的组合：
 *  - 自己模拟相机，按 30fps 生产 640x480 RGB 帧，写入 20 帧环形缓冲；
 *  - 自己启动显示线程，从环形缓冲取最新帧，同步推给
 *    `CyMediaDisSession::upImageData()`（外部源模式，不经过内部 ImagePipeline）；
 *  - 自己处理静态数据：冻结时保存最后一帧，面板需要图像时从冻结帧重推；
 *  - 自己实现录制消费者：从同一个环形缓冲取帧，写成 RAW 文件；
 *  - CyMedia 只负责显示、拉伸/直方图面板和标注交互。
 *
 *  与旧版"手工装配 + 内部管线"演示的区别：帧队列、生产/消费线程、录制都在
 *  本窗口内，`CyMediaDisSession` 不持有原始帧缓存，也不启动内部处理线程。
 */
#pragma once

#include <QMetaObject>
#include <QPainterPath>
#include <QUuid>
#include <QWidget>
#include <QElapsedTimer>

#include <memory>

#include "common/ImageTypes.h"   // CyMedia::ImageShowInfo 作值成员，需要完整类型

class CyDMediaDisScen;
class CyMediaDisView;
class CyMediaDisGrayStretch;
class CyMediaDisGrayTest;
class QCheckBox;
class QLabel;
class QThread;

class CySessionFrameRing;
class CyCameraWorker;
class CyDisplayWorker;
class CyRecordWorker;

namespace CyDisDrawItem {
    class ItemManager;
    class DrawItemTool;
}

class CySessionWindow : public QWidget {
    Q_OBJECT

public:
    explicit CySessionWindow(QWidget* parent = nullptr);
    ~CySessionWindow() override;

private:
    void initUI();
    void startPipeline();
    void stopPipeline();
    void updateStatus();

    /// 标注/ROI 变化后让显示线程重推当前帧（冻结时推 hold frame）。
    void requestRepush();

private:
    /// 内部会话子类：把标注状态和面板的 ROI 请求接进来。
    class AnnotatedSession;

    CyDMediaDisScen* m_scene = nullptr;
    CyMediaDisView* m_view = nullptr;
    CyDisDrawItem::ItemManager* m_items = nullptr;
    CyDisDrawItem::DrawItemTool* m_tool = nullptr;
    AnnotatedSession* m_session = nullptr;

    CyMediaDisGrayStretch* m_stretchPanel = nullptr;
    CyMediaDisGrayTest* m_histPanel = nullptr;

    //===== 应用侧自己的帧管线 =====
    CySessionFrameRing* m_ring = nullptr;
    CyCameraWorker* m_camera = nullptr;
    CyDisplayWorker* m_display = nullptr;
    CyRecordWorker* m_recorder = nullptr;
    QThread* m_cameraThread = nullptr;
    QThread* m_displayThread = nullptr;
    QThread* m_recordThread = nullptr;

    //===== UI =====
    QLabel* m_status = nullptr;
    QLabel* m_imageStatus = nullptr;
    QLabel* m_mouseStatus = nullptr;
    QLabel* m_pipelineStatus = nullptr;
    QCheckBox* m_frameApiBox = nullptr;   ///< upImageFrame() / upImageData() 对照
    QCheckBox* m_freezeBox = nullptr;
    QCheckBox* m_recordBox = nullptr;

    /// 冻结状态下鼠标移动时用于节流重推（外部模式没有 raw cache，颜色采样靠重推）。
    QElapsedTimer m_mouseRepushTimer;

    // UI 线程统计（由工作线程信号更新）
    quint64 m_produced = 0;
    quint64 m_dropped = 0;
    quint64 m_pushed = 0;
    quint64 m_recorded = 0;
    quint64 m_recordBytes = 0;
};
