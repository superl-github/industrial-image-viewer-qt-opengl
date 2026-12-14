#include "CySessionWindow.h"

#include "CyMediaTestCommon.h"

#include "View/Render/CyDMediaDisScen.h"
#include "View/Render/CyMediaDisView.h"
#include "View/Annotation/ItemManager.h"
#include "View/Annotation/DrawItemTool.h"
#include "View/Session/CyMediaDisSession.h"
#include "View/Pipeline/ImagePipeline.h"
#include "View/Widgets/GrayStretch.h"
#include "View/Widgets/GrayMeasurement.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMutex>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSplitter>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>

//========================================================================================
// 应用侧自己的 20 帧环形缓冲
//
// 生产者写入前先占用一个 users==0 的槽位，发布后释放自己的引用；
// 消费者（显示/录制）acquire 时 users++，用完 release。
// 槽位在 users>0 期间不会被生产者覆盖，因此外部帧源可以安全地同步上传，
// 不需要 CyMedia 内部再复制一份。
//========================================================================================
class CySessionFrameRing {
public:
    CySessionFrameRing(int width, int height, int count = 20)
        : m_width(width), m_height(height), m_slots(count) {
        const size_t bytes = size_t(width) * size_t(height) * 3;
        for (auto& s : m_slots) s.data.resize(bytes);
    }

    int width() const { return m_width; }
    int height() const { return m_height; }
    int count() const { return int(m_slots.size()); }

    /// 生产者占用一个槽位；槽位在 publish/release 前只属于生产者。
    bool beginWrite(int& index) {
        QMutexLocker lock(&m_mutex);
        for (int i = 0; i < count(); ++i) {
            const int idx = (m_writeCursor + i) % count();
            if (m_slots[idx].users == 0) {
                m_slots[idx].users = 1;
                m_slots[idx].valid = false;
                m_writeCursor = (idx + 1) % count();
                index = idx;
                return true;
            }
        }
        return false;
    }

    /// 生产者/消费者已持有槽位时可以取数据指针。
    uint8_t* data(int index) {
        return m_slots[index].data.data();
    }

    void publish(int index, const CyMedia::ImageShowInfo& info, uint64_t seq) {
        QMutexLocker lock(&m_mutex);
        auto& slot = m_slots[index];
        slot.info = info;
        slot.seq = seq;
        slot.valid = true;
        m_latestIndex = index;
        m_latestSeq = seq;
    }

    bool acquireLatest(int& index, CyMedia::ImageShowInfo& info, uint64_t& seq) {
        QMutexLocker lock(&m_mutex);
        if (m_latestIndex < 0 || !m_slots[m_latestIndex].valid) return false;
        auto& slot = m_slots[m_latestIndex];
        ++slot.users;
        index = m_latestIndex;
        info = slot.info;
        seq = slot.seq;
        return true;
    }

    void release(int index) {
        QMutexLocker lock(&m_mutex);
        if (m_slots[index].users > 0) --m_slots[index].users;
    }

private:
    struct Slot {
        std::vector<uint8_t> data;
        CyMedia::ImageShowInfo info;
        uint64_t seq = 0;
        int users = 0;
        bool valid = false;
    };

    QMutex m_mutex;
    std::vector<Slot> m_slots;
    int m_width = 0;
    int m_height = 0;
    int m_writeCursor = 0;
    int m_latestIndex = -1;
    uint64_t m_latestSeq = 0;
};

//========================================================================================
// 相机生产者：30fps 生成测试图案写入环形缓冲
//========================================================================================
class CyCameraWorker : public QObject {
    Q_OBJECT

public:
    explicit CyCameraWorker(CySessionFrameRing* ring, QObject* parent = nullptr)
        : QObject(parent), m_ring(ring) {}

public slots:
    void start() {
        if (m_timer) return;
        m_timer = new QTimer(this);
        m_timer->setInterval(33);
        connect(m_timer, &QTimer::timeout, this, &CyCameraWorker::tick);
        m_timer->start();
    }

    void stop() {
        if (!m_timer) return;
        m_timer->stop();
        m_timer->deleteLater();
        m_timer = nullptr;
    }

signals:
    void produced(quint64 seq);
    void dropped(quint64 total);

private slots:
    void tick() {
        int idx = -1;
        if (!m_ring->beginWrite(idx)) {
            ++m_dropped;
            emit dropped(m_dropped);
            return;
        }

        QImage img(m_ring->data(idx), m_ring->width(), m_ring->height(),
            m_ring->width() * 3, QImage::Format_RGB888);
        CyMediaTest::genAnalogImage(CyMediaTest::AnalogImage_Plasma, img, m_patternFrame++);

        const CyMedia::ImageShowInfo info(
            m_ring->width(), m_ring->height(), 8, CyMedia::RGB);
        m_ring->publish(idx, info, ++m_seq);
        m_ring->release(idx);   // 生产者的引用；消费者可能已经 acquire 了
        emit produced(m_seq);
    }

private:
    CySessionFrameRing* m_ring = nullptr;
    QTimer* m_timer = nullptr;
    int m_patternFrame = 0;
    quint64 m_seq = 0;
    quint64 m_dropped = 0;
};

//========================================================================================
// 显示消费者：从环形缓冲取最新帧，同步推给外部帧源模式的 Session
//
// 外部源模式下 pushExternal() 在调用线程同步上传纹理，返回后即可 release；
// 因此这里直接传环形缓冲指针，CyMedia 不会再复制整帧。
//========================================================================================
class CyDisplayWorker : public QObject {
    Q_OBJECT

public:
    CyDisplayWorker(CyMedia::CyMediaDisSession* session, CySessionFrameRing* ring,
        QObject* parent = nullptr)
        : QObject(parent), m_session(session), m_ring(ring) {}

public slots:
    void start() {
        if (m_timer) return;
        m_timer = new QTimer(this);
        m_timer->setInterval(30);
        connect(m_timer, &QTimer::timeout, this, &CyDisplayWorker::tick);
        m_timer->start();
    }

    void stop() {
        if (m_timer) {
            m_timer->stop();
            m_timer->deleteLater();
            m_timer = nullptr;
        }
        // 必须由创建上传上下文的同一线程调用。
        if (m_session) m_session->releaseUploadContext();
    }

    void setFrozen(bool frozen) {
        if (m_frozen == frozen) return;
        if (frozen) {
            // 冻结：从环形缓冲复制一份“最后一帧”，之后相机继续覆盖环槽也不影响静态数据。
            int idx = -1;
            uint64_t seq = 0;
            CyMedia::ImageShowInfo info;
            if (m_ring->acquireLatest(idx, info, seq)) {
                m_hold.assign(m_ring->data(idx), m_ring->data(idx) + info.length);
                m_holdInfo = info;
                m_holdValid = true;
                m_ring->release(idx);
            }
        }
        m_frozen = frozen;
        if (!frozen) m_lastSeq = 0;   // 恢复后立即推最新帧
    }

    void setUseFrameApi(bool use) {
        m_useFrameApi = use;
    }

    /// 面板 needImage / ROI 变化时调用：冻结状态下重推静态帧。
    void requestRepush() {
        if (!m_session) return;
        if (m_frozen && m_holdValid) {
            m_session->upImageData(m_holdInfo, m_hold.data());
            ++m_pushed;
            emit pushed(m_pushed);
            return;
        }
        m_lastSeq = 0;
        tick();
    }

signals:
    void pushed(quint64 total);
    void uploadFailed();

private slots:
    void tick() {
        if (!m_session || m_frozen) return;

        int idx = -1;
        uint64_t seq = 0;
        CyMedia::ImageShowInfo info;
        if (!m_ring->acquireLatest(idx, info, seq)) return;
        if (seq == m_lastSeq) {
            m_ring->release(idx);
            return;
        }
        if (!m_session->isRendererReady()) {
            m_ring->release(idx);
            return;
        }

        bool ok = false;
        if (m_useFrameApi) {
            // 外部模式下 upImageFrame 也是同步上传，owner 不参与保活；
            // 帧在调用返回前有效即可（这里由环形槽的 users 引用保证）。
            auto fb = std::make_shared<CyMedia::FrameBuffer>();
            fb->data = m_ring->data(idx);
            fb->length = info.length;
            ok = m_session->upImageFrame(info, fb);
        }
        else {
            ok = m_session->upImageData(info, m_ring->data(idx));
        }

        m_ring->release(idx);
        if (ok) {
            m_lastSeq = seq;
            ++m_pushed;
            emit pushed(m_pushed);
        }
        else {
            emit uploadFailed();
        }
    }

private:
    CyMedia::CyMediaDisSession* m_session = nullptr;
    CySessionFrameRing* m_ring = nullptr;
    QTimer* m_timer = nullptr;
    quint64 m_lastSeq = 0;
    quint64 m_pushed = 0;
    bool m_useFrameApi = false;
    bool m_frozen = false;
    bool m_holdValid = false;
    std::vector<uint8_t> m_hold;
    CyMedia::ImageShowInfo m_holdInfo;
};

//========================================================================================
// 录制消费者：从同一个环形缓冲取帧写成 RAW 文件（5fps，应用侧行为）
//
// CyMedia 目前没有视频编码 API；这里只演示“录制不经过显示组件”，
// 真正的 H.264/MP4 编码应在这个线程里替换成调用 FFmpeg 等编码器。
//========================================================================================
class CyRecordWorker : public QObject {
    Q_OBJECT

public:
    CyRecordWorker(CySessionFrameRing* ring, QString basePath, QObject* parent = nullptr)
        : QObject(parent), m_ring(ring), m_basePath(std::move(basePath)) {}

public slots:
    void start() {
        if (m_timer) return;
        m_timer = new QTimer(this);
        m_timer->setInterval(200);   // 5fps，避免演示文件增长过快
        connect(m_timer, &QTimer::timeout, this, &CyRecordWorker::tick);
        m_timer->start();
    }

    void stop() {
        closeFile();
        if (m_timer) {
            m_timer->stop();
            m_timer->deleteLater();
            m_timer = nullptr;
        }
    }

    void setRecording(bool on) {
        if (on) {
            if (m_file) return;
            m_path = m_basePath + "_"
                + QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss") + ".raw";
            m_file = new QFile(m_path, this);
            if (!m_file->open(QIODevice::WriteOnly)) {
                emit error(tr("cannot open %1").arg(m_path));
                delete m_file;
                m_file = nullptr;
                return;
            }
            m_headerWritten = false;
            m_frames = 0;
            m_bytes = 0;
            emit recordingStarted(m_path);
            emit recorded(0, 0);
        }
        else {
            closeFile();
        }
    }

signals:
    void recorded(quint64 frames, quint64 bytes);
    void recordingStarted(const QString& path);
    void error(const QString& message);

private slots:
    void tick() {
        if (!m_file) return;

        int idx = -1;
        uint64_t seq = 0;
        CyMedia::ImageShowInfo info;
        if (!m_ring->acquireLatest(idx, info, seq)) return;

        if (!m_headerWritten) {
            QByteArray header;
            QDataStream ds(&header, QIODevice::WriteOnly);
            ds.setByteOrder(QDataStream::LittleEndian);
            ds.writeRawData("CYRAW1", 6);
            ds << quint32(info.width) << quint32(info.height)
               << quint8(info.bit) << quint32(info.format);
            m_file->write(header);
            m_headerWritten = true;
        }

        QByteArray lenBytes;
        QDataStream ds(&lenBytes, QIODevice::WriteOnly);
        ds.setByteOrder(QDataStream::LittleEndian);
        ds << quint64(info.length);
        m_file->write(lenBytes);
        m_file->write(reinterpret_cast<const char*>(m_ring->data(idx)),
            qint64(info.length));
        m_file->flush();

        ++m_frames;
        m_bytes += info.length;
        m_ring->release(idx);
        emit recorded(m_frames, m_bytes);
    }

private:
    void closeFile() {
        if (!m_file) return;
        m_file->close();
        delete m_file;
        m_file = nullptr;
        emit recorded(m_frames, m_bytes);
    }

    CySessionFrameRing* m_ring = nullptr;
    QString m_basePath;
    QString m_path;
    QTimer* m_timer = nullptr;
    QFile* m_file = nullptr;
    bool m_headerWritten = false;
    quint64 m_frames = 0;
    quint64 m_bytes = 0;
};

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
            // spans 依赖图像尺寸：尺寸变化后重取快照。
            QObject::connect(this, &CyMedia::CyMediaDisSession::imageSizeChanged, this,
                [this](int32_t, int32_t, int) {
                    if (!m_roiId.isNull()) pushRoi(m_roiId);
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

        const auto imageInfo = imageInfoCopy();
        CyMedia::CyMediaRoiSnapshot cfg;
        if (!m_items->roiSnapshot(id,
            QSize(imageInfo.width, imageInfo.height), &cfg)) {
            m_roiId = QUuid();
            panel->clearRoiSnapshot();
            return;
        }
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
    setWindowTitle(tr("External pipeline demo (20-frame ring)"));
    if (const QScreen* screen = QGuiApplication::primaryScreen()) {
        const QRect avail = screen->availableGeometry();
        resize(qMin(1400, avail.width() - 40), qMin(840, avail.height() - 40));
        move(avail.x() + (avail.width() - width()) / 2,
             avail.y() + (avail.height() - height()) / 2);
    }
    else {
        resize(1400, 820);
    }

    // 1) 场景 / 视图 / 标注：全部由本窗口创建
    m_scene = new CyDMediaDisScen(0, 0, 1000, 1000);
    m_view = new CyMediaDisView();
    m_view->setCyScene(m_scene);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_items = new CyDisDrawItem::ItemManager(m_scene);
    m_tool = new CyDisDrawItem::DrawItemTool(m_items, m_view);

    // 2) 面板：自己创建、自己放进布局
    m_stretchPanel = new CyMediaDisGrayStretch();
    m_histPanel = new CyMediaDisGrayTest();

    // 3) 会话：只负责显示/面板；帧队列和线程由本窗口自己管
    m_session = new AnnotatedSession(m_view, m_items, m_tool);
    m_session->attachView(m_view);
    m_session->setStretchPanel(m_stretchPanel);
    m_session->setGrayTestPanel(m_histPanel);
    // 必须在首帧之前：旁路 CyMedia 内部 ImagePipeline
    m_session->setExternalSource(true);

    // 4) 应用侧自己的 20 帧环形缓冲
    m_ring = new CySessionFrameRing(640, 480, 20);

    // 5) 布局 + 工作线程
    initUI();
    startPipeline();

    // 6) 静态数据联动：冻结后画形状/移动 ROI/切换选中项，都要把 hold frame 重推一次，
    //    否则测量面板拿不到新图像，形状和 ROI 变化不会刷新统计。
    connect(m_items, &CyDisDrawItem::ItemManager::itemAdded, this,
        [this](QUuid) { requestRepush(); });
    connect(m_items, &CyDisDrawItem::ItemManager::itemRemoved, this,
        [this](QUuid) { requestRepush(); });
    connect(m_items, &CyDisDrawItem::ItemManager::itemGeometryChanged, this,
        [this](QUuid) { requestRepush(); });
    connect(m_items, &CyDisDrawItem::ItemManager::itemSelectionChanged, this,
        [this](QUuid, bool selected) { if (selected) requestRepush(); });

    // 7) 鼠标坐标/像素颜色：外部模式没有 raw cache，实时流靠每帧采样；
    //    冻结时鼠标移动需要按节流重推 hold frame，才能更新颜色读数。
    connect(m_scene, &CyDMediaDisScen::mousePosChange, this, [this](int x, int y) {
        if (m_session) m_session->setMousePos(x, y);
        if (m_freezeBox && m_freezeBox->isChecked()) {
            if (!m_mouseRepushTimer.isValid() || m_mouseRepushTimer.elapsed() >= 100) {
                m_mouseRepushTimer.restart();
                requestRepush();
            }
        }
        });
    connect(m_session, &CyMedia::CyMediaDisSession::upPosPix, this,
        [this](qint32 x, qint32 y, double r, double g, double b, bool isGray) {
            if (!m_mouseStatus) return;
            if (isGray) {
                m_mouseStatus->setText(tr("pos: (%1, %2)  Gray %3")
                    .arg(x).arg(y).arg(int(r)));
            }
            else {
                m_mouseStatus->setText(tr("pos: (%1, %2)  RGB %3 %4 %5")
                    .arg(x).arg(y).arg(int(r)).arg(int(g)).arg(int(b)));
            }
        });
    connect(m_session, &CyMedia::CyMediaDisSession::upPos, this,
        [this](qint32 x, qint32 y) {
            if (m_mouseStatus) m_mouseStatus->setText(tr("pos: (%1, %2)").arg(x).arg(y));
        });
    connect(m_session, &CyMedia::CyMediaDisSession::imageSizeChanged, this,
        [this](int32_t w, int32_t h, int nbit) {
            if (m_imageStatus) {
                m_imageStatus->setText(tr("image: %1 x %2 (%3bit)").arg(w).arg(h).arg(nbit));
            }
        });
}

CySessionWindow::~CySessionWindow() {
    stopPipeline();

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

    delete m_ring;
    m_ring = nullptr;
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
    for (auto* b : { btnIn, btnOut, btnFit, btnRaw }) {
        b->setFixedHeight(26);
        b->setCursor(Qt::PointingHandCursor);
        bar->addWidget(b);
    }
    btnIn->setToolTip(tr("Zoom in"));
    btnOut->setToolTip(tr("Zoom out"));
    btnFit->setToolTip(tr("Fit to window"));
    btnRaw->setToolTip(tr("1:1"));

    connect(btnIn, &QPushButton::clicked, this, [this]() { m_view->zoomIn(); });
    connect(btnOut, &QPushButton::clicked, this, [this]() { m_view->zoomOut(); });
    connect(btnFit, &QPushButton::clicked, this, [this]() { m_view->zoomAuto(); });
    connect(btnRaw, &QPushButton::clicked, this, [this]() { m_view->zoomRaw(); });

    auto* hint = new QLabel(
        tr("External pipeline: camera -> 20-frame ring -> display thread -> Session."), this);
    hint->setStyleSheet("color:#666;");
    bar->addSpacing(12);
    bar->addWidget(hint);

    //===== 回归/演示开关 =====
    bar->addSpacing(18);
    m_frameApiBox = new QCheckBox(tr("upImageFrame()"), this);
    m_frameApiBox->setToolTip(
        tr("External source mode: upImageFrame/upImageData both upload synchronously; "
           "the ring slot is pinned during the call, so neither path copies the frame."));
    connect(m_frameApiBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_display) {
            QMetaObject::invokeMethod(m_display, "setUseFrameApi", Qt::QueuedConnection,
                Q_ARG(bool, on));
        }
        });
    bar->addWidget(m_frameApiBox);

    m_freezeBox = new QCheckBox(tr("freeze stream"), this);
    m_freezeBox->setToolTip(
        tr("Stop display updates; keep the last frame in app memory and re-push it "
           "when a panel asks for an image."));
    connect(m_freezeBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_display) {
            QMetaObject::invokeMethod(m_display, "setFrozen", Qt::QueuedConnection,
                Q_ARG(bool, on));
        }
        });
    bar->addWidget(m_freezeBox);

    m_recordBox = new QCheckBox(tr("record (RAW)"), this);
    m_recordBox->setToolTip(
        tr("App-side recorder: consume the same ring every 200ms and write a RAW stream. "
           "CyMedia provides no video encoder."));
    connect(m_recordBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_recorder) {
            QMetaObject::invokeMethod(m_recorder, "setRecording", Qt::QueuedConnection,
                Q_ARG(bool, on));
        }
        });
    bar->addWidget(m_recordBox);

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
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({ 650, 750 });

    root->addWidget(splitter, 1);

    //===== 底部状态 =====
    auto* infoRow = new QHBoxLayout();
    m_imageStatus = new QLabel(tr("image: --"), this);
    m_mouseStatus = new QLabel(tr("pos: --"), this);
    infoRow->addWidget(m_imageStatus);
    infoRow->addSpacing(18);
    infoRow->addWidget(m_mouseStatus);
    infoRow->addStretch(1);
    root->addLayout(infoRow);

    m_status = new QLabel(tr("waiting for first frame..."), this);
    m_pipelineStatus = new QLabel(this);
    m_pipelineStatus->setStyleSheet("color:#666;");
    root->addWidget(m_status);
    root->addWidget(m_pipelineStatus);

    auto* uiTimer = new QTimer(this);
    uiTimer->setInterval(300);
    connect(uiTimer, &QTimer::timeout, this, &CySessionWindow::updateStatus);
    uiTimer->start();
}

void CySessionWindow::startPipeline() {
    // 相机生产线程
    m_cameraThread = new QThread(this);
    m_camera = new CyCameraWorker(m_ring);
    m_camera->moveToThread(m_cameraThread);
    connect(m_cameraThread, &QThread::finished, m_camera, &QObject::deleteLater);
    connect(m_camera, &CyCameraWorker::produced, this, [this](quint64 seq) {
        m_produced = seq;
        });
    connect(m_camera, &CyCameraWorker::dropped, this, [this](quint64 total) {
        m_dropped = total;
        });
    m_cameraThread->start();
    QMetaObject::invokeMethod(m_camera, "start", Qt::QueuedConnection);

    // 显示消费线程（外部源模式，必须始终由同一线程上传）
    m_displayThread = new QThread(this);
    m_display = new CyDisplayWorker(m_session, m_ring);
    m_display->moveToThread(m_displayThread);
    connect(m_displayThread, &QThread::finished, m_display, &QObject::deleteLater);
    connect(m_display, &CyDisplayWorker::pushed, this, [this](quint64 total) {
        m_pushed = total;
        });
    connect(m_display, &CyDisplayWorker::uploadFailed, this, [this]() {
        if (m_status) m_status->setText(tr("upload failed / renderer not ready"));
        });
    // 面板/ROI 需要图像：外部模式没有 raw cache，必须由 App 重推
    connect(m_session, &CyMedia::CyMediaDisSession::needUpImage, m_display,
        &CyDisplayWorker::requestRepush, Qt::QueuedConnection);
    m_displayThread->start();
    QMetaObject::invokeMethod(m_display, "start", Qt::QueuedConnection);

    // 应用侧录制线程：从同一个环形缓冲取帧，与显示互不影响
    const QString recordBase = QCoreApplication::applicationDirPath() + "/session_record";
    m_recordThread = new QThread(this);
    m_recorder = new CyRecordWorker(m_ring, recordBase);
    m_recorder->moveToThread(m_recordThread);
    connect(m_recordThread, &QThread::finished, m_recorder, &QObject::deleteLater);
    connect(m_recorder, &CyRecordWorker::recorded, this,
        [this](quint64 frames, quint64 bytes) {
            m_recorded = frames;
            m_recordBytes = bytes;
        });
    connect(m_recorder, &CyRecordWorker::recordingStarted, this,
        [this](const QString& path) {
            if (m_recordBox) {
                m_recordBox->setToolTip(
                    tr("App-side recorder (RAW, 5fps).\nFile: %1").arg(path));
            }
        });
    connect(m_recorder, &CyRecordWorker::error, this, [this](const QString& msg) {
        if (m_status) m_status->setText(tr("record error: %1").arg(msg));
        });
    m_recordThread->start();
    QMetaObject::invokeMethod(m_recorder, "start", Qt::QueuedConnection);
}

void CySessionWindow::stopPipeline() {
    if (m_recorder && m_recordThread && m_recordThread->isRunning()) {
        QMetaObject::invokeMethod(m_recorder, "stop", Qt::BlockingQueuedConnection);
    }
    if (m_display && m_displayThread && m_displayThread->isRunning()) {
        QMetaObject::invokeMethod(m_display, "stop", Qt::BlockingQueuedConnection);
    }
    if (m_camera && m_cameraThread && m_cameraThread->isRunning()) {
        QMetaObject::invokeMethod(m_camera, "stop", Qt::BlockingQueuedConnection);
    }

    if (m_recordThread) {
        m_recordThread->quit();
        m_recordThread->wait();
        m_recordThread = nullptr;
    }
    if (m_displayThread) {
        m_displayThread->quit();
        m_displayThread->wait();
        m_displayThread = nullptr;
    }
    if (m_cameraThread) {
        m_cameraThread->quit();
        m_cameraThread->wait();
        m_cameraThread = nullptr;
    }

    m_camera = nullptr;
    m_display = nullptr;
    m_recorder = nullptr;
}

void CySessionWindow::requestRepush() {
    if (!m_display || !m_displayThread || !m_displayThread->isRunning()) return;
    QMetaObject::invokeMethod(m_display, "requestRepush", Qt::QueuedConnection);
}

void CySessionWindow::updateStatus() {
    if (m_status && m_pushed > 0) {
        m_status->setText(tr("running: external frame source (CyMedia internal pipeline bypassed)"));
    }
    if (m_pipelineStatus) {
        const double recordMB = double(m_recordBytes) / (1024.0 * 1024.0);
        m_pipelineStatus->setText(
            tr("ring: 20 frames | camera: %1 | dropped: %2 | displayed: %3 | "
               "recorded: %4 frames / %5 MB")
            .arg(m_produced).arg(m_dropped).arg(m_pushed)
            .arg(m_recorded).arg(recordMB, 0, 'f', 1));
    }
}

#include "CySessionWindow.moc"
