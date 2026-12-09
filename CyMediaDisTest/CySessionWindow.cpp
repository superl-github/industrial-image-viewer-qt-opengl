#include "CySessionWindow.h"

#include "CyMediaTestCommon.h"

#include "View/Render/CyDMediaDisScen.h"
#include "View/Render/CyMediaDisView.h"
#include "View/Annotation/ItemManager.h"
#include "View/Annotation/DrawItemTool.h"
#include "View/Session/CyMediaDisSession.h"
#include "View/Widgets/GrayStretch.h"
#include "View/Widgets/GrayMeasurement.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>

//========================================================================================
// 会话子类：把标注状态与面板的 ROI 请求接进来
//
// CyMediaDis 内部做的就是这件事；这里演示脱离门面时如何用同一个扩展点。
// 不继承 Q_OBJECT：只重写虚函数，不需要信号槽。
//========================================================================================
class CySessionWindow::AnnotatedSession : public CyMedia::CyMediaDisSession {
public:
    AnnotatedSession(CyMediaDisView* view,
        CyDisDrawItem::ItemManager* items,
        CyDisDrawItem::DrawItemTool* tool,
        QObject* parent = nullptr)
        : CyMediaDisSession(parent)
        , m_view(view)
        , m_items(items)
        , m_tool(tool) {
        if (m_items) {
            // 测量目标由本类维护：新画/选中标注 -> 推给面板；删除/取消选中 -> 回到整幅图像
            QObject::connect(m_items, &CyDisDrawItem::ItemManager::itemAdded, this,
                [this](QUuid id) { pushRoi(id); });
            QObject::connect(m_items, &CyDisDrawItem::ItemManager::itemRemoved, this,
                [this](QUuid id) { if (id == m_roiId) pushRoi(QUuid()); });
            QObject::connect(m_items, &CyDisDrawItem::ItemManager::itemSelectionChanged, this,
                [this](QUuid id, bool selected) {
                    if (selected) pushRoi(id);
                    else if (id == m_roiId) pushRoi(QUuid());
                });
        }
    }

    //===== CyDisDrawItem::IItemProvider（只保留状态查询；ROI 几何走值快照） =====
    bool singleItemMode() const override {
        return m_tool && m_tool->replaceMode();
    }
    bool drawing() const override {
        return m_tool && m_tool->isDrawing();
    }

    /// 把某个标注项作为当前测量目标推给面板；id 为空表示统计整幅图像。
    void pushRoi(const QUuid& id) {
        auto* panel = grayTestPanel();
        if (!panel) return;

        if (m_roiConn) {
            QObject::disconnect(m_roiConn);
            m_roiConn = QMetaObject::Connection();
        }

        CyDisDrawItem::BaseItem* item = (id.isNull() || !m_items) ? nullptr : m_items->getItem(id);
        if (!item) {
            m_roiId = QUuid();
            panel->clearRoiSnapshot();
            return;
        }

        CyMediaRoiSnapshot cfg;
        cfg.type = item->itemType();
        cfg.point = item->pos();
        cfg.path = item->pathInScene();
        cfg.preview = item->isPreViewMode();
        panel->setRoiSnapshot(cfg);
        m_roiId = id;

        QPointer<CyDisDrawItem::BaseItem> guard(item);
        m_roiConn = QObject::connect(item, &CyDisDrawItem::BaseItem::geometryChanged, this,
            [this, guard]() { if (guard) pushRoi(m_roiId); });
    }

protected:
    //===== 面板 ROI 形状切换 -> 标注层 =====
    void onGrayTestDrawModeChange(int drawType, int emitType) override {
        if (!m_tool || !m_items) return;
        if (!grayTestPanel()) return;

        const auto mode = CyDisDrawItem::ItemType(drawType);
        m_tool->setDrawMode(mode);
        if (m_view) m_view->setDrawMode(mode != CyDisDrawItem::Invalid);

        // 移除前先记住路径，用于面板重新显示时恢复
        auto rememberThenRemove = [this]() {
            if (m_roiId.isNull()) return;
            if (auto* item = m_items->getItem(m_roiId)) {
                m_restorePath = item->pathInScene();
            }
            m_items->removeItem(m_roiId);
        };

        if (mode == CyDisDrawItem::Invalid) {
            rememberThenRemove();
        }
        switch (CyMediaDisGrayTest::testModeChangeType(emitType)) {
            case CyMediaDisGrayTest::ModeChange_normal:
                onGrayToolNeedImage();
                break;
            case CyMediaDisGrayTest::ModeChange_hide:
                rememberThenRemove();
                break;
            case CyMediaDisGrayTest::QPainterPath_show: {
                if (m_restorePath.elementCount()) {
                    m_items->addItemByTypeWidthPath(mode, m_restorePath);
                }
            } break;
        }
    }

private:
    CyMediaDisView* m_view = nullptr;
    CyDisDrawItem::ItemManager* m_items = nullptr;
    CyDisDrawItem::DrawItemTool* m_tool = nullptr;

    QUuid m_roiId;
    QMetaObject::Connection m_roiConn;
    QPainterPath m_restorePath;
};

//========================================================================================

CySessionWindow::CySessionWindow(QWidget* parent /*= nullptr*/)
    : QWidget(parent) {
    setWindowTitle(tr("Session assembly demo"));
    resize(1100, 720);

    // 1) 场景 / 视图 / 标注：全部由本窗口创建
    m_scene = new CyDMediaDisScen(0, 0, 1000, 1000);
    m_view = new CyMediaDisView();
    m_view->setCyScene(m_scene);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_items = new CyDisDrawItem::ItemManager(m_scene);
    m_tool = new CyDisDrawItem::DrawItemTool(m_items, m_view);

    // 2) 面板：自己创建、自己放进布局（不是浮动工具窗）
    m_stretchPanel = new CyMediaDisGrayStretch();
    m_histPanel = new CyMediaDisGrayTest();

    // 3) 会话：接管帧服务与面板喂养
    //    标注查询由 AnnotatedSession 自己的虚函数实现，无需再 setItemProvider。
    m_session = new AnnotatedSession(m_view, m_items, m_tool);
    m_session->attachView(m_view);
    m_session->setStretchPanel(m_stretchPanel);
    m_session->setGrayTestPanel(m_histPanel);

    // 冻结状态下，ROI 的增删/几何变化都用"保留帧"重推一次 —— 这就是静态数据源的用法。
    connect(m_items, &CyDisDrawItem::ItemManager::itemGeometryChanged, this,
        [this](QUuid) { repushLastFrame(); });
    connect(m_items, &CyDisDrawItem::ItemManager::itemAdded, this,
        [this](QUuid) { repushLastFrame(); });
    connect(m_items, &CyDisDrawItem::ItemManager::itemSelectionChanged, this,
        [this](QUuid, bool selected) { if (selected) repushLastFrame(); });


    // 4) 布局
    initUI();

    // 5) 定时推帧
    m_timer = new QTimer(this);
    m_timer->setInterval(50);   // 20 fps
    connect(m_timer, &QTimer::timeout, this, &CySessionWindow::pushFrame);
    m_timer->start();
}


CySessionWindow::~CySessionWindow() {
    // 先停会话（内部处理线程），再按依赖逆序释放。
    delete m_session;
    m_session = nullptr;
    delete m_tool;
    m_tool = nullptr;
    delete m_items;
    m_items = nullptr;
    delete m_view;      // 必须先于 scene
    m_view = nullptr;
    delete m_scene;
    m_scene = nullptr;
}

void CySessionWindow::initUI() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    //===== 顶部按钮：直接调 View 的公共接口 =====
    auto* bar = new QHBoxLayout();
    auto* btnIn = new QPushButton("+", this);
    auto* btnOut = new QPushButton("-", this);
    auto* btnFit = new QPushButton("Fit", this);
    auto* btnRaw = new QPushButton("1:1", this);
    auto* btnRect = new QPushButton("Rect", this);
    for (auto* b : { btnIn, btnOut, btnFit, btnRaw, btnRect }) {
        b->setFixedHeight(26);
        b->setCursor(Qt::PointingHandCursor);
        bar->addWidget(b);
    }
    btnIn->setToolTip(tr("Zoom in"));
    btnOut->setToolTip(tr("Zoom out"));
    btnFit->setToolTip(tr("Fit to window"));
    btnRaw->setToolTip(tr("1:1"));
    btnRect->setToolTip(tr("Add a rectangle annotation"));

    connect(btnIn, &QPushButton::clicked, this, [this]() { m_view->zoomIn(); });
    connect(btnOut, &QPushButton::clicked, this, [this]() { m_view->zoomOut(); });
    connect(btnFit, &QPushButton::clicked, this, [this]() { m_view->zoomAuto(); });
    connect(btnRaw, &QPushButton::clicked, this, [this]() { m_view->zoomRaw(); });
    connect(btnRect, &QPushButton::clicked, this, [this]() {
        m_items->addItemByType(CyDisDrawItem::ItemType::Rectangle);
        });

    auto* hint = new QLabel(tr("No CyMediaDis: scene / view / items / panels are assembled here."), this);
    hint->setStyleSheet("color:#666;");
    bar->addSpacing(12);
    bar->addWidget(hint);

    //===== 回归开关（Step 3）=====
    bar->addSpacing(18);
    m_zeroCopyBox = new QCheckBox(tr("zero-copy"), this);
    m_zeroCopyBox->setToolTip(tr("Use upImageFrame(shared_ptr<FrameBuffer>) instead of upImageData"));
    connect(m_zeroCopyBox, &QCheckBox::toggled, this, [this](bool on) { m_zeroCopy = on; });
    bar->addWidget(m_zeroCopyBox);

    m_freezeBox = new QCheckBox(tr("freeze stream"), this);
    m_freezeBox->setToolTip(tr("Stop pushing frames; ROI edits re-push the retained frame"));
    connect(m_freezeBox, &QCheckBox::toggled, this, &CySessionWindow::setFrozen);
    bar->addWidget(m_freezeBox);

    bar->addStretch(1);
    root->addLayout(bar);

    //===== 中间：视图 + 两个面板 =====
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(m_view);

    auto* panelBox = new QWidget(splitter);
    auto* panelLayout = new QVBoxLayout(panelBox);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->setSpacing(4);
    panelLayout->addWidget(m_stretchPanel, 1);
    panelLayout->addWidget(m_histPanel, 1);
    splitter->addWidget(panelBox);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    splitter->setSizes({ 700, 380 });

    root->addWidget(splitter, 1);

    //===== 底部状态 =====
    m_status = new QLabel(tr("waiting for first frame..."), this);
    root->addWidget(m_status);
}

void CySessionWindow::pushFrame() {
    if (m_frozen) return;

    // 用 shared_ptr 持有整帧：零拷贝路径下它同时充当 FrameBuffer::owner，
    // 保证管线还在处理这一帧时内存不会被回收。
    auto img = std::make_shared<QImage>(640, 480, QImage::Format_RGB888);
    CyMediaTest::genAnalogImage(CyMediaTest::AnalogImage_Plasma, *img, m_frameIdx++);

    CyMedia::ImageShowInfo info(img->width(), img->height(), 8, CyMedia::RGB);

    if (m_zeroCopy) {
        auto fb = std::make_shared<CyMedia::FrameBuffer>();
        fb->data = img->bits();
        fb->length = info.length;
        fb->owner = img;                    // 管线只 retain，不再整帧 memcpy
        m_session->upImageFrame(info, fb);
    }
    else {
        m_session->upImageData(info, img->bits());
    }

    // 保留最后一帧：这就是"静态数据源"
    m_lastImg = std::move(img);
    m_lastInfo = info;

    if ((m_frameIdx % 20) == 1 && m_status) {
        m_status->setText(QString("%1x%2  frame %3   data %4 fps   display %5 fps   [%6]")
            .arg(info.width).arg(info.height).arg(m_frameIdx)
            .arg(m_session->dataFps(), 0, 'f', 1)
            .arg(m_session->displayFps(), 0, 'f', 1)
            .arg(m_zeroCopy ? tr("zero-copy") : tr("copy")));
    }
}

void CySessionWindow::repushLastFrame() {
    if (!m_frozen || !m_lastImg) return;

    auto fb = std::make_shared<CyMedia::FrameBuffer>();
    fb->data = m_lastImg->bits();
    fb->length = m_lastInfo.length;
    fb->owner = m_lastImg;
    // force=true 保证即使队列里有残留也能立刻替换
    m_session->upImageFrame(m_lastInfo, fb, /*force=*/true);
}

void CySessionWindow::setFrozen(bool frozen) {
    m_frozen = frozen;
    if (m_frozen) {
        if (m_timer) m_timer->stop();
        if (m_status) {
            m_status->setText(tr("frozen: drag/resize the rectangle — stats recompute from the retained frame"));
        }
        // 冻结瞬间先用当前帧刷新一次面板，确保有数据
        repushLastFrame();
    }
    else {
        if (m_timer) m_timer->start();
        if (m_status) m_status->setText(tr("live"));
    }
}
