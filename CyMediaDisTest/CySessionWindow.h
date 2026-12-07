/**
 * @file CySessionWindow.h
 * @brief 演示窗口：不使用 CyMediaDis，用 Session + View + 面板自行装配。
 *
 * @details
 *  该窗口是 `View/README.md`「脱离门面装配」一节的活代码：
 *  - 自己创建 `CyDMediaDisScen` / `CyMediaDisView` / `ItemManager` / `DrawItemTool`；
 *  - 用 `CyMediaDisSession` 接管帧服务、拉伸状态和面板喂养；
 *  - 面板由本窗口创建并放进自己的布局（不是浮动工具窗）；
 *  - 通过继承 `CyMediaDisSession` 重写受保护钩子，把灰度测量的 ROI 形状请求
 *    接到自己的绘制工具上。
 *
 *  内部定时生成测试图案并推帧，因此不依赖相机或文件。
 */
#pragma once

#include <QMetaObject>
#include <QPainterPath>
#include <QUuid>
#include <QWidget>

class CyDMediaDisScen;
class CyMediaDisView;
class CyMediaDisGrayStretch;
class CyMediaDisGrayTest;
class QLabel;
class QTimer;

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
    void pushFrame();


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

    QTimer* m_timer = nullptr;
    QLabel* m_status = nullptr;
    int m_frameIdx = 0;

};
