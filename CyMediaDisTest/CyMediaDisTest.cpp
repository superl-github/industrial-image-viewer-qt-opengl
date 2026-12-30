#include "CyMediaDisTest.h"
#include "View/Dialogs/recordindicatordialog.h"
#include "Calculate.h"
#include "CalcYUV.h"
#include "common/CyMediaI18n.h"
#include "common/CyMediaLog.h"

#include <QFile>
#include <QFileDialog>
#include <QMessageBox>
#include <QTimer>
#include <QBuffer>
#include <QVariant>
#include <QLayout>
#include <QPointer>
#include <qDebug>

#include <cstring>
#include <memory>
#include <vector>

using CyMedia::Widgets::CyMediaDisGrayStretch;
using CyMedia::Widgets::CyMediaDisGrayTest;

namespace {
    /// “测试图像格式”菜单的可选值（MONO_OVERSIZE 是内部显示标记，不作为输入）。
    constexpr CyMedia::ePixType kTestFormatList[] = {
        CyMedia::MONO,
        CyMedia::MONO10P,
        CyMedia::MONO10P_GVSP,
        CyMedia::MONO12P,
        CyMedia::MONO12P_GVSP,
        CyMedia::RGB,
        CyMedia::RGBA,
        CyMedia::BGR,
        CyMedia::BAYERRG,
        CyMedia::BAYERGR,
        CyMedia::BAYERBG,
        CyMedia::BAYERGB,
        CyMedia::FOURCC_YUY2,
        CyMedia::FOURCC_YVYU,
        CyMedia::FOURCC_I422,
        CyMedia::FOURCC_YV16,
        CyMedia::FOURCC_I420,
        CyMedia::FOURCC_YV12,
        CyMedia::FOURCC_NV12,
        CyMedia::FOURCC_NV21,
        CyMedia::MJPG,
    };

    /// “测试图像位深”菜单的可选值。
    constexpr uint8_t kTestBitList[] = { 8, 10, 12, 14, 16, 18 };

    bool isSupportedTestFormat(CyMedia::ePixType format) {
        for (auto one : kTestFormatList) {
            if (one == format) return true;
        }
        return false;
    }

    bool isSupportedTestBit(uint32_t bit) {
        for (auto one : kTestBitList) {
            if (one == bit) return true;
        }
        return false;
    }

    /**
     * @brief 像素格式的位深是否固定。
     * @details YUV / MJPG 只能按 8bit 解释；MONO10P/12P 这类打包格式的位深
     *          由格式本身决定，菜单里的位深对它们没有意义。
     */
    bool isTestBitFixed(CyMedia::ePixType format) {
        switch (format) {
        case CyMedia::MONO10P:
        case CyMedia::MONO10P_GVSP:
        case CyMedia::MONO12P:
        case CyMedia::MONO12P_GVSP:
        case CyMedia::FOURCC_YUY2:
        case CyMedia::FOURCC_YVYU:
        case CyMedia::FOURCC_I422:
        case CyMedia::FOURCC_YV16:
        case CyMedia::FOURCC_I420:
        case CyMedia::FOURCC_YV12:
        case CyMedia::FOURCC_NV12:
        case CyMedia::FOURCC_NV21:
        case CyMedia::MJPG:
            return true;
        default:
            return false;
        }
    }

    /// 返回格式实际使用的位深（固定位深格式忽略菜单设置）。
    uint8_t effectiveTestBit(CyMedia::ePixType format, uint8_t bit) {
        switch (format) {
        case CyMedia::MONO10P:
        case CyMedia::MONO10P_GVSP:
            return 10;
        case CyMedia::MONO12P:
        case CyMedia::MONO12P_GVSP:
            return 12;
        case CyMedia::FOURCC_YUY2:
        case CyMedia::FOURCC_YVYU:
        case CyMedia::FOURCC_I422:
        case CyMedia::FOURCC_YV16:
        case CyMedia::FOURCC_I420:
        case CyMedia::FOURCC_YV12:
        case CyMedia::FOURCC_NV12:
        case CyMedia::FOURCC_NV21:
        case CyMedia::MJPG:
            return 8;
        default:
            return bit;
        }
    }

    /// Bayer 排列：返回 (x, y) 处应保留的通道（0=R，1=G，2=B）。
    int bayerChannel(CyMedia::ePixType format, int x, int y) {
        const bool evenX = ((x & 1) == 0);
        const bool evenY = ((y & 1) == 0);
        switch (format) {
        case CyMedia::BAYERRG: // RGGB
            return evenY ? (evenX ? 0 : 1) : (evenX ? 1 : 2);
        case CyMedia::BAYERGR: // GRBG
            return evenY ? (evenX ? 1 : 0) : (evenX ? 2 : 1);
        case CyMedia::BAYERBG: // BGGR
            return evenY ? (evenX ? 2 : 1) : (evenX ? 1 : 0);
        case CyMedia::BAYERGB: // GBRG
            return evenY ? (evenX ? 1 : 2) : (evenX ? 0 : 1);
        default:
            return 1;
        }
    }

    /// 程序语言在 CyMediaDisTest.ini 中的键。
    constexpr const char* kSettingAppLanguage = "App/Language";

    /// 打开图像设置在 CyMediaDisTest.ini 中的键。
    constexpr const char* kSettingOpenWidth = "ImgageInfo/imageWidth";
    constexpr const char* kSettingOpenHeight = "ImgageInfo/imageHeight";
    constexpr const char* kSettingOpenBit = "ImgageInfo/imagenBit";
    constexpr const char* kSettingOpenPVT = "ImgageInfo/imagePixelValueType";
    constexpr const char* kSettingOpenPT = "ImgageInfo/imagePixelType";
    constexpr const char* kSettingOpenOffset = "ImgageInfo/imageOffset";

    /// 模拟图像类型/测试图像格式/位深在 CyMediaDisTest.ini 中的键。
    constexpr const char* kSettingAnalogType = "Acq/imageType";
    constexpr const char* kSettingTestImageFormat = "Acq/TestImageFormat";
    constexpr const char* kSettingTestImageBit = "Acq/TestImageBit";
}

CyMediaDisTest::CyMediaDisTest(QWidget* parent)
    : QMainWindow(parent) {
    ui.setupUi(this);
    this->setWindowIcon(QIcon(":/CyMediaDisTest/CyMedia.png"));
    setAcceptDrops(true);
    resize(1000, 800);

    m_Setting = new QSettings(QString("CyMediaDisTest.ini"), QSettings::IniFormat, this);
    initGUI();
    initcap();

    //语言
    CyMedia::eLanguage cyLanguage = CyMedia::CHINESE;
    QAction* upAct = ChineseAct;
    auto language = m_Setting->value(QString("App/Language"));
    if (language.isValid()) {
        cyLanguage = (CyMedia::eLanguage)language.toUInt();
    }
    switch (cyLanguage) {
    case CyMedia::CHINESE:ChineseAct->setChecked(true); upAct = ChineseAct; break;
    case CyMedia::ENGLISH:EnglishAct->setChecked(true); upAct = EnglishAct; break;
    }
    on_act_language(upAct);
}

CyMediaDisTest::~CyMediaDisTest() {
    // 先停推送线程：它在 View 销毁前释放共享上传上下文。
    if (m_pipeline) m_pipeline->stop();
    //停止回放
    closeReplay();
    //停止采集
    if (m_AnalogAcquisitionThread && m_AnalogAcquisitionThread->isRunning()) {
        m_bIsAcuistion = false;
        m_AnalogAcquisitionThread->wait();
        m_AnalogAcquisitionThread->terminate();
    }

    delete m_pipeline;
    m_pipeline = nullptr;

    // ItemManager 持有 scene 里的图元指针，必须先于 View 销毁。
    delete m_tool;
    m_tool = nullptr;
    delete m_items;
    m_items = nullptr;
    delete m_stretchPanel;
    m_stretchPanel = nullptr;
    delete m_histPanel;
    m_histPanel = nullptr;
}

QString CyMediaDisTest::geyBayerMethodStr(CyMedia::DemosaicingMethod methord) {
    switch (methord) {
    case CyMedia::DEMOSAIC_NONE:return tr("Source");
    case CyMedia::DEMOSAIC_BILINEAR:return tr("Bilinear");
    case CyMedia::DEMOSAIC_MALVA:return tr("Malva");
    case CyMedia::DEMOSAIC_AHD:return tr("AHD");
    }

    return QString("unknown");
}

QString CyMediaDisTest::geyYUVMethodStr(CyMedia::YUVTransMethod methord) {
    switch (methord) {
    case CyMedia::BT601:return tr("BT.601");
    case CyMedia::YUVTRANS_Y:return tr("Only Y");
    }

    return QString("unknown");
}

QString CyMediaDisTest::genDrawItemTypeStr(CyMediaAnnotation::Type type) {
    switch (type) {
    case CyMediaAnnotation::Invalid: return tr("pointer");
    case CyMediaAnnotation::Point: return tr("Point");
    case CyMediaAnnotation::Rectangle: return tr("Rectangle");
    case CyMediaAnnotation::Line: return tr("Line");
    case CyMediaAnnotation::Ellipse: return tr("Ellipse");
    case CyMediaAnnotation::Polygon: return tr("Polygon");
    }

    return QString("unknown");
}

void CyMediaDisTest::openFile(QString filePath) {
    urlsDropOpe(QList<QUrl>{QUrl::fromUserInput(filePath)});
}

void CyMediaDisTest::rePlayImageCallBack(const CyMedia::ImageShowInfo& info, const uint8_t* data, int ncount, void* userData) {
    CyMediaDisTest* pThis = (CyMediaDisTest*)userData;
    if (pThis) {
        pThis->upPlayFrame(info, data, ncount);
    }
}

void CyMediaDisTest::cyMediaLogCallBack(CyMedia::LogLevel level, const std::string_view& msg, void* puser) {
    printf("[CyMedia]%s\n", msg.data());
}

uint8_t CyMediaDisTest::calcValueFigures(quint32 value) {
    quint32 max = 1000000000;
    for (uint8_t i = 10; i > 0; i--) {
        if (value / max != 0) {
            return i;
        }
        max = max / 10;
    }
    return 1;
}

void CyMediaDisTest::initGUI() {
    m_view = new CyMediaDisView(this);
    m_view->setAcceptDrops(acceptDrops());
    m_view->setSceneAcceptDrop(acceptDrops());
    m_view->setYUVMethod(CyMedia::YUVTRANS_Y);
    m_view->setThumbnailEnable(true);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    CyMediaLog::instance().setLogCallback(&CyMediaDisTest::cyMediaLogCallBack, this);
    CyMediaLog::instance().setLevel(CyMedia::LogLevel::DEBUG);

    // 标注：应用层自己把 ItemManager / DrawItemTool 接到 View 的内置场景上。
    m_items = new CyMediaAnnotation::Manager(m_view->scene(), this);
    m_items->setNewItemLineWidth(3);
    m_tool = new CyMediaAnnotation::Tool(m_items, m_view, this);

    // 两个面板由应用创建、应用布局；库不再按需创建。
    m_stretchPanel = new CyMediaDisGrayStretch(this);
    m_stretchPanel->setOrientation(Qt::Vertical);
    m_stretchPanel->setAxisLabelsVisible(false, true);
    m_stretchPanel->setFixedWidth(80);
    m_histPanel = new CyMediaDisGrayTest(this);
    m_histPanel->setWindowFlag(Qt::Tool);
    m_histPanel->resize(800, 400);
    m_histPanel->hide();

    // 应用自己的帧管线：单推送线程 + 最近一帧缓存 + needImage 重推。
    m_pipeline = new CyTestFramePipeline(m_view, this);
    m_pipeline->setPanels(m_stretchPanel, m_histPanel);
    m_pipeline->start();

    connect(m_view, &CyMediaDisView::imageSizeChanged,
        this, &CyMediaDisTest::onImageSizeChanged);
    connect(m_view, &CyMediaDisView::urlsDrop, this, &CyMediaDisTest::urlsDropOpe);
    connect(m_view, &CyMediaDisView::mousePosChange,
        this, &CyMediaDisTest::onViewMousePos);
    connect(m_view, &CyMediaDisView::stretchChanged, this,
        [this](int type, int start, int end, int max) {
            if (m_stretchPanel) {
                m_stretchPanel->setStretchValue(
                    CyMedia::StretchType(type), start, end, max);
            }
        });

    connect(m_stretchPanel, &CyMediaDisGrayStretch::needImage, this, [this]() {
        if (m_pipeline) m_pipeline->repushLatest();
        });
    connect(m_histPanel, &CyMediaDisGrayTest::needImage, this, [this]() {
        if (m_pipeline) m_pipeline->repushLatest();
        });
    connect(m_stretchPanel, &CyMediaDisGrayStretch::stretchParaChange, this, [this]() {
        if (!m_view || !m_stretchPanel) return;
        const auto v = m_stretchPanel->stretchValue();
        m_view->setStretchType(m_stretchPanel->stretchtype());
        m_view->setStretchPara(uint32_t(v.start), uint32_t(v.end));
        });
    connect(m_stretchPanel, &CyMediaDisGrayStretch::stretchTypeChanged, this, [this]() {
        if (m_view && m_stretchPanel) {
            m_view->setStretchType(m_stretchPanel->stretchtype());
        }
        });
    connect(m_histPanel, &CyMediaDisGrayTest::roiRestoreRequested,
        this, &CyMediaDisTest::restoreGrayTestRoi);

    // ROI：由 ItemManager 组装快照，面板只吃值。
    connect(m_items, &CyMediaAnnotation::Manager::itemAdded, this,
        [this](QUuid id) { pushRoi(id); });
    connect(m_items, &CyMediaAnnotation::Manager::itemRemoved, this,
        [this](QUuid id) { if (id == m_roiId) pushRoi(QUuid()); });
    connect(m_items, &CyMediaAnnotation::Manager::itemSelectionChanged, this,
        [this](QUuid id, bool selected) {
            if (selected) pushRoi(id);
            else if (id == m_roiId) pushRoi(QUuid());
        });

    // 鼠标颜色：库只发坐标；应用从最近一帧采样。
    m_colorTimer = new QTimer(this);
    m_colorTimer->setInterval(200);
    connect(m_colorTimer, &QTimer::timeout, this, &CyMediaDisTest::sampleCursorColor);
    m_colorTimer->start();

    m_rawHeaderW = new CyMedia::GetRawInfoDialog(this);
    m_image_func = new CyMedia::CyMediaImageParse();

    //Replay
    m_replay_w = new QWidget(this);
    
    ui_playBtn = new QPushButton(QIcon(":/CyMediaDisTest/Icon/play.png"), QString(""), this);
    ui_playBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    ui_PlaySlider = new CyPlaySlider(this);
    ui_PlaySlider->setHandleTracking(true);
    connect(ui_playBtn, &QPushButton::clicked, this, &CyMediaDisTest::onPlayBtnClick);
    connect(ui_PlaySlider, &CyPlaySlider::sliderMoved, this, &CyMediaDisTest::onPlaySliderMoved);
    connect(ui_PlaySlider, &CyPlaySlider::sliderDrag, this, &CyMediaDisTest::onPlaySliderDraged);
    connect(ui_PlaySlider, &CyPlaySlider::sliderRelease, this, &CyMediaDisTest::onPlaySliderReleased);
    connect(this, &CyMediaDisTest::upPlaySlider, this, &CyMediaDisTest::onUplaySlider);

    m_playFPSLabel = new QLabel(m_replay_w);
    m_playFps_box = new QSpinBox(m_replay_w);
    m_playFps_box->setKeyboardTracking(false);
    connect(m_playFps_box, QOverload<int>::of(&QSpinBox::valueChanged), this, &CyMediaDisTest::onReplayFPSChanged);

    QHBoxLayout* t_replay_W_Layout = new QHBoxLayout(m_replay_w);
    t_replay_W_Layout->addWidget(ui_playBtn);
    t_replay_W_Layout->addWidget(m_playFPSLabel);
    t_replay_W_Layout->addWidget(m_playFps_box);
    t_replay_W_Layout->addWidget(ui_PlaySlider);
    m_replay_w->setVisible(false);

    QGridLayout* mainLyout = new QGridLayout(ui.centralWidget);
    mainLyout->setContentsMargins(0, 0, 0, 0);
    mainLyout->setSpacing(0);
    mainLyout->setColumnStretch(0, 1);
    mainLyout->setColumnStretch(1, 0);
    mainLyout->setRowStretch(0, 1);
    mainLyout->setRowStretch(1, 0);
    mainLyout->addWidget(m_view, 0, 0, 1, 1);
    mainLyout->addWidget(m_replay_w, 1, 0, 1, 1);
    mainLyout->addWidget(m_stretchPanel, 0, 1, 2, 1);

    initStatus();
    initMenu();
    initContexMenu();

    m_AboutQtDialog = new CyMedia::AboutQTDialog(this);

    ui_act_acq_stop->setEnabled(false);
}

void CyMediaDisTest::initStatus() {
    ui_ImageSizeLabel = new QLabel(this);
    ui_ImageSize_NameLabel = new QLabel(this);
    ui_PosColorLabel = new QLabel(this);
    ui_PosColor_NameLabel = new QLabel(this);
    ui_CapFpsLabel = new QLabel(this);
    ui_CapFps_NameLabel = new QLabel(this);
    ui_DisFpsLabel = new QLabel(this);
    ui_DisFps_NameLabel = new QLabel(this);

    ui.statusBar->addPermanentWidget(ui_ImageSize_NameLabel);
    ui.statusBar->addPermanentWidget(ui_ImageSizeLabel);
    ui.statusBar->addPermanentWidget(ui_PosColor_NameLabel);
    ui.statusBar->addPermanentWidget(ui_PosColorLabel);
    ui.statusBar->addPermanentWidget(ui_CapFps_NameLabel);
    ui.statusBar->addPermanentWidget(ui_CapFpsLabel);
    ui.statusBar->addPermanentWidget(ui_DisFps_NameLabel);
    ui.statusBar->addPermanentWidget(ui_DisFpsLabel);

    m_statusTimer = new QTimer(this);
    connect(m_statusTimer, &QTimer::timeout, this, &CyMediaDisTest::on_status_timerout);
    m_statusTimer->start(1000);
}

void CyMediaDisTest::initMenu() {
    //读取配置文件
    auto readSet = m_Setting->value(kSettingAnalogType);
    if (readSet.isValid()) m_analog_img_type = CyMediaTest::eAnalogImageType(readSet.toUInt());

    readSet = m_Setting->value(kSettingTestImageFormat);
    if (readSet.isValid()) m_test_format = CyMedia::ePixType(readSet.toUInt());

    readSet = m_Setting->value(kSettingTestImageBit);
    if (readSet.isValid()) m_test_bit = readSet.toUInt();
    m_test_bit = effectiveTestBit(m_test_format, m_test_bit);

    //判断 if (QMenu) 只是为了分块方便查看代码
    ui_menu_bar = this->menuBar();
    QAction* t_act = nullptr;
    //file
    ui_menu_file = new QMenu(this);
    if (ui_menu_file) {
        ui_act_file_open = new QAction(ui_menu_file);
        ui_act_image_save = new QAction(ui_menu_file);
        ui_act_video_rec_start = new QAction(ui_menu_file);
        ui_act_video_rec_pause = new QAction(ui_menu_file);
        ui_act_video_rec_stot = new QAction(ui_menu_file);
        
        ui_menu_file->addAction(ui_act_file_open);
        ui_menu_file->addAction(ui_act_image_save);
        ui_menu_file->addAction(ui_act_video_rec_start);
        ui_menu_file->addAction(ui_act_video_rec_pause);
        ui_menu_file->addAction(ui_act_video_rec_stot);

        connect(ui_act_file_open, &QAction::triggered, this, &CyMediaDisTest::on_act_file_open);
        connect(ui_act_image_save, &QAction::triggered, this, &CyMediaDisTest::on_act_image_save);
        connect(ui_act_video_rec_start, &QAction::triggered, this, &CyMediaDisTest::on_act_video_rec_start);
        connect(ui_act_video_rec_pause, &QAction::triggered, this, &CyMediaDisTest::on_act_video_rec_pause);
        connect(ui_act_video_rec_stot, &QAction::triggered, this, &CyMediaDisTest::on_act_video_rec_stop);
    }

    //capture
    ui_menu_acq = new QMenu(this);
    if (ui_menu_acq) {
        ui_menu_acqSet = new QMenu(ui_menu_acq);
        //模拟图像类型
        ui_menu_acq_img_type = new QMenu(ui_menu_acqSet);
        ui_act_group_acq_img_type = new QActionGroup(this);
        for (int i = CyMediaTest::AnalogImage_Begin + 1; i < CyMediaTest::AnalogImage_End; i++) {
            t_act = new QAction(ui_menu_acq_img_type);
            t_act->setCheckable(true);
            t_act->setData(i);
            ui_menu_acq_img_type->addAction(t_act);
            ui_act_group_acq_img_type->addAction(t_act);
            ui_act_acq_img_type_list.append(t_act);
            if (i == m_analog_img_type) {
                t_act->setChecked(true);
            }
        }
        // 测试图像格式：CyMedia 支持的所有可生成像素格式
        ui_menu_acq_color_type = new QMenu(ui_menu_acqSet);
        ui_act_group_acq_color_type = new QActionGroup(this);
        for (auto format : kTestFormatList) {
            t_act = new QAction(ui_menu_acq_color_type);
            t_act->setCheckable(true);
            t_act->setData(int(format));
            t_act->setText(CyMedia::pixelFormatString(format));
            ui_menu_acq_color_type->addAction(t_act);
            ui_act_group_acq_color_type->addAction(t_act);
            ui_act_acq_color_type_list.append(t_act);
            if (format == m_test_format) {
                t_act->setChecked(true);
            }
        }
        // 测试图像位深：固定位深格式会自动选中实际值并禁用本菜单
        ui_menu_acq_bit_type = new QMenu(ui_menu_acqSet);
        ui_act_group_acq_bit_type = new QActionGroup(this);
        for (auto bit : kTestBitList) {
            t_act = new QAction(ui_menu_acq_bit_type);
            t_act->setCheckable(true);
            t_act->setData(int(bit));
            t_act->setText(QString::number(bit));
            ui_menu_acq_bit_type->addAction(t_act);
            ui_act_group_acq_bit_type->addAction(t_act);
            ui_act_acq_bit_type_list.append(t_act);
            if (bit == m_test_bit) {
                t_act->setChecked(true);
            }
        }
        ui_menu_acqSet->addMenu(ui_menu_acq_img_type);
        ui_menu_acqSet->addMenu(ui_menu_acq_color_type);
        ui_menu_acqSet->addMenu(ui_menu_acq_bit_type);
        ui_act_acq_analog = new QAction(ui_menu_acq);
        ui_act_acq_stop = new QAction(ui_menu_acq);
        
        ui_menu_acq->addAction(ui_act_acq_analog);
        ui_menu_acq->addAction(ui_act_acq_stop);
        ui_menu_acq->addMenu(ui_menu_acqSet);
        
        syncAcqBitMenu();

        connect(ui_act_group_acq_img_type, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_acq_img_type);
        connect(ui_act_group_acq_color_type, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_acq_color_type);
        connect(ui_act_group_acq_bit_type, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_acq_bit_type);
        connect(ui_act_acq_analog, &QAction::triggered, this, &CyMediaDisTest::on_act_acq_analog);
        connect(ui_act_acq_stop, &QAction::triggered, this, &CyMediaDisTest::on_act_acq_stop);
    }

    //image
    ui_menu_image = new QMenu(this);
    if (ui_menu_image) {
        ui_act_zoomraw = new QAction(this);
        ui_act_zoomfit = new QAction(this);
        ui_act_clear_image = new QAction(this);
        ui_menu_colormaping = new QMenu(ui_menu_image);
        ui_act_group_view_colomap = new QActionGroup(this);
        auto colormaplist = m_view->ColorMapList();
        QString iConPath;
        for (int i = 0; i < colormaplist.size(); i++) {
            t_act = new QAction(ui_menu_colormaping);
            t_act->setCheckable(true);
            t_act->setData(i);
            t_act->setText(colormaplist[i]);
            t_act->setIcon(QIcon(m_view->colorMapIconPath(i)));
            ui_act_view_colomap_list.append(t_act);
            ui_act_group_view_colomap->addAction(t_act);
            ui_menu_colormaping->addAction(t_act);
            if (i == m_view->colorMapIndex()) {
                t_act->setChecked(true);
            }
        }
        ui_menu_bayer_rebuild = new QMenu(ui_menu_image);
        ui_act_group_view_bayer_rebuild = new QActionGroup(this);
        for (int i = CyMedia::DEMOSAIC_NONE; i <= CyMedia::DEMOSAIC_AHD; i++) {
            t_act = new QAction(ui_menu_bayer_rebuild);
            t_act->setCheckable(true);
            t_act->setData(i);
            ui_act_view_bayer_rebuild_list.append(t_act);
            ui_act_group_view_bayer_rebuild->addAction(t_act);
            ui_menu_bayer_rebuild->addAction(t_act);
            if (i == m_view->Demosaic()) {
                t_act->setChecked(true);
            }
        }
        ui_menu_yuv_rebuild = new QMenu(ui_menu_image);
        ui_act_group_view_yuv_rebuild = new QActionGroup(this);
        for (int i = CyMedia::YUVTRANS_Y; i <= CyMedia::BT601; i++) {
            t_act = new QAction(ui_menu_yuv_rebuild);
            t_act->setCheckable(true);
            t_act->setData(i);
            ui_act_view_yuv_rebuild_list.append(t_act);
            ui_act_group_view_yuv_rebuild->addAction(t_act);
            ui_menu_yuv_rebuild->addAction(t_act);
            if (i == m_view->YUVMethod()) {
                t_act->setChecked(true);
            }
        }
        ui_grayscaleStretchAct = new QAction(ui_menu_image);
        ui_grayscaleStretchAct->setCheckable(true);
        ui_grayscaleStretchAct->setChecked(true);
        

        ui_menu_image->addAction(ui_act_zoomraw);
        ui_menu_image->addAction(ui_act_zoomfit);
        ui_menu_image->addAction(ui_grayscaleStretchAct);
        ui_menu_image->addMenu(ui_menu_colormaping);
        ui_menu_image->addMenu(ui_menu_bayer_rebuild);
        ui_menu_image->addMenu(ui_menu_yuv_rebuild);
        ui_menu_image->addAction(ui_act_clear_image);

        ui_act_clear_image->setCheckable(false);

        connect(ui_act_zoomraw, &QAction::triggered, 
            this, [this]() {
                m_view->zoomRaw();
            });
        connect(ui_act_zoomfit, &QAction::triggered,
            this, [this]() {
                m_view->zoomAuto();
            });
        connect(ui_act_clear_image, &QAction::triggered, this, &CyMediaDisTest::on_act_clear_image);
        connect(ui_act_group_view_colomap, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_view_colormap_type);
        connect(ui_act_group_view_bayer_rebuild, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_view_bayer_rebuild_type);
        connect(ui_act_group_view_yuv_rebuild, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_view_yuv_rebuild_type);
        connect(ui_grayscaleStretchAct, &QAction::triggered, this, &CyMediaDisTest::on_act_gray_stretch);
    }
    
    //Tool
    ui_menu_tool = new QMenu(this);
    if (ui_menu_tool) {
        ui_grayscaleMeasurementAct = new QAction(ui_menu_tool);

        ui_menu_Annotation = new QMenu(ui_menu_tool);
        ui_sigleTooItemAct = new QAction(this);
        m_ToolDrawModeMenu = new QMenu(this);
        ui_act_group_tool_DrawMode = new QActionGroup(this);
        for (int i = CyMediaAnnotation::Invalid; i <= CyMediaAnnotation::Polygon; i++) {
            t_act = new QAction(m_ToolDrawModeMenu);
            t_act->setCheckable(true);
            t_act->setData(i);
            ui_act_tool_DrawMode_list.append(t_act);
            ui_act_group_tool_DrawMode->addAction(t_act);
            m_ToolDrawModeMenu->addAction(t_act);
            if (i == m_tool->draMode()) {
                t_act->setChecked(true);
            }
        }
        ui_clearDrawItemAct = new QAction(this);
        ui_menu_Annotation->addAction(ui_sigleTooItemAct);
        ui_menu_Annotation->addMenu(m_ToolDrawModeMenu);
        ui_menu_Annotation->addAction(ui_clearDrawItemAct);

        ui_menu_tool->addAction(ui_grayscaleMeasurementAct);
        ui_menu_tool->addMenu(ui_menu_Annotation);

        ui_sigleTooItemAct->setCheckable(true);
        ui_sigleTooItemAct->setChecked(m_tool->replaceMode());
        ui_clearDrawItemAct->setCheckable(false);

        connect(ui_grayscaleMeasurementAct, &QAction::triggered, this, &CyMediaDisTest::on_act_grayscale_measure);
        connect(ui_sigleTooItemAct, &QAction::triggered, this, [this](bool checked) {
            m_tool->setReplaceMode(checked);
            });
        connect(ui_act_group_tool_DrawMode, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_tool_item_drawMode);
        connect(ui_clearDrawItemAct, &QAction::triggered, this, [this]() {
            m_items->clearAll();
            });
    }

    //About
    ui_menu_help = new QMenu(this);
    if (ui_menu_help) {
        ui_menu_language = new QMenu(this);
        ChineseAct = new QAction(this);
        ChineseAct->setData(CyMedia::CHINESE);
        ChineseAct->setCheckable(true);
        ui_menu_language->addAction(ChineseAct);
        EnglishAct = new QAction(this);
        EnglishAct->setData(CyMedia::ENGLISH);
        EnglishAct->setCheckable(true);
        ui_menu_language->addAction(EnglishAct);
        ui_actGroup_language = new QActionGroup(this);
        ui_actGroup_language->addAction(ChineseAct);
        ui_actGroup_language->addAction(EnglishAct);
        ui_menu_help->addMenu(ui_menu_language);
        ui_act_about = new QAction(this);
        ui_menu_help->addAction(ui_act_about);
        ui_act_qt = new QAction("Qt", this);
        ui_menu_help->addAction(ui_act_qt);
        
        ui_menu_bar->addMenu(ui_menu_file);
        ui_menu_bar->addMenu(ui_menu_acq);
        ui_menu_bar->addMenu(ui_menu_image);
        ui_menu_bar->addMenu(ui_menu_tool);
        ui_menu_bar->addMenu(ui_menu_help);

        connect(ui_actGroup_language, &QActionGroup::triggered, this, &CyMediaDisTest::on_act_language);
        connect(ui_act_about, &QAction::triggered, this, &CyMediaDisTest::on_act_about);
        connect(ui_act_qt, &QAction::triggered, this, &CyMediaDisTest::on_act_qt);
    }
}

void CyMediaDisTest::initContexMenu() {

}

void CyMediaDisTest::flushTranslate() {
    //status
    ui_ImageSize_NameLabel->setText(tr("Image size: "));
    ui_PosColor_NameLabel->setText(tr("Coordinate color: "));
    ui_CapFps_NameLabel->setText(tr("Acquisition fps: "));
    ui_DisFps_NameLabel->setText(tr("Display fps: "));

    //menu
    ui_menu_file->setTitle(tr("File"));
    ui_act_file_open->setText(tr("Open file"));
    ui_act_image_save->setText(tr("save frame"));
    ui_act_video_rec_start->setText(tr("Start recording"));
    ui_act_video_rec_pause->setText(tr("Pause recording"));
    ui_act_video_rec_stot->setText(tr("Stop recording"));

    ui_menu_acq->setTitle(tr("Capture"));
    ui_menu_acq_img_type->setTitle(tr("Capture image type"));
    for (auto oneact : ui_act_acq_img_type_list) {
        oneact->setText(getAnalogImageTypeName(CyMediaTest::eAnalogImageType(oneact->data().toUInt())));
    }
    ui_menu_acq_color_type->setTitle(tr("Test image format"));
    for (auto oneact : ui_act_acq_color_type_list) {
        oneact->setText(CyMedia::pixelFormatString(CyMedia::ePixType(oneact->data().toInt())));
    }
    ui_menu_acq_bit_type->setTitle(tr("Test image bit depth"));
    ui_menu_acq_bit_type->setToolTip(isTestBitFixed(m_test_format)
        ? tr("The selected format has a fixed bit depth")
        : QString());
    ui_menu_acqSet->setTitle(tr("acq set"));
    ui_act_acq_analog->setText(tr("Analog capture"));
    ui_act_acq_stop->setText(tr("Stop analog capture"));

    ui_menu_image->setTitle(tr("Image"));
    ui_act_clear_image->setText(tr("Clear image"));
    ui_menu_colormaping->setTitle(tr("Color mapping"));
    ui_menu_bayer_rebuild->setTitle(tr("Demosaicing Method"));
    for (auto oneact : ui_act_view_bayer_rebuild_list) {
        oneact->setText(geyBayerMethodStr(CyMedia::DemosaicingMethod(oneact->data().toUInt())));
    }
    ui_menu_yuv_rebuild->setTitle(tr("YUV Method"));
    for (auto oneact : ui_act_view_yuv_rebuild_list) {
        oneact->setText(geyYUVMethodStr(CyMedia::YUVTransMethod(oneact->data().toUInt())));
    }
    ui_act_zoomraw->setText("1:1");
    ui_act_zoomfit->setText(tr("Fit to window size"));
    ui_grayscaleStretchAct->setText(tr("Grayscale stretching"));

    ui_menu_tool->setTitle(tr("Tool"));
    ui_grayscaleMeasurementAct->setText(tr("Grayscale measurement"));

    ui_menu_help->setTitle(tr("Help"));
    ui_menu_language->setTitle(tr("Language"));
    ChineseAct->setText("中文");
    EnglishAct->setText("English");
    ui_act_about->setText(tr("about ") + m_app_name);

    ui_menu_Annotation->setTitle(tr("Annotation"));
    ui_sigleTooItemAct->setText(tr("Sigle Draw"));
    m_ToolDrawModeMenu->setTitle(tr("Draw Tool Type"));
    for (auto oneact : ui_act_tool_DrawMode_list) {
        oneact->setText(genDrawItemTypeStr(CyMediaAnnotation::Type(oneact->data().toUInt())));
    }
    ui_clearDrawItemAct->setText(tr("Clear Too Item"));
    //replay
    m_playFPSLabel->setText("Fps");
}


void CyMediaDisTest::initcap() {
    m_AnalogAcquisitionThread = new QThread(this);
    connect(m_AnalogAcquisitionThread, &QThread::started, this, &CyMediaDisTest::thread_acquisition, Qt::DirectConnection);

    //回放
    m_videoParse = new CyMedia::VideoParser;
}

void CyMediaDisTest::on_act_file_open() {
    //停止采集
    if (m_bIsAcuistion == true) {
        on_act_acq_analog();
        QTimer::singleShot(300, this,
            [=]() {
                on_act_file_open();
            });
        return;
    }

    auto selFilePath = QFileDialog::getOpenFileName(
        this,
        tr("Select the file to open"),
        "",
        "File(*.*)"
    );
    if (selFilePath.isEmpty()) return;
    onFileOpen(selFilePath);
}

void CyMediaDisTest::on_act_image_save() {

}

void CyMediaDisTest::on_act_video_rec_start() {

}

void CyMediaDisTest::on_act_video_rec_pause() {

}

void CyMediaDisTest::on_act_video_rec_stop() {

}

void CyMediaDisTest::on_act_acq_img_type(QAction* act) {
    m_analog_img_type = CyMediaTest::eAnalogImageType(act->data().toUInt());
    m_Setting->setValue(kSettingAnalogType, uint32_t(m_analog_img_type));
}

void CyMediaDisTest::on_act_acq_color_type(QAction* act) {
    if (!act) return;
    m_test_format = CyMedia::ePixType(act->data().toInt());
    m_Setting->setValue(QString(kSettingTestImageFormat), uint32_t(m_test_format));
    syncAcqBitMenu();
}

void CyMediaDisTest::on_act_acq_bit_type(QAction* act) {
    if (!act) return;
    m_test_bit = static_cast<uint8_t>(act->data().toUInt());
    m_Setting->setValue(kSettingTestImageBit, m_test_bit);
}

void CyMediaDisTest::syncAcqBitMenu() {
    m_test_bit = effectiveTestBit(m_test_format, m_test_bit);
    if (ui_menu_acq_bit_type) {
        const bool fixed = isTestBitFixed(m_test_format);
        ui_menu_acq_bit_type->setEnabled(!fixed);
        ui_menu_acq_bit_type->setToolTip(fixed
            ? tr("The selected format has a fixed bit depth")
            : QString());
    }
    for (auto oneact : ui_act_acq_bit_type_list) {
        if (oneact->data().toUInt() == m_test_bit) {
            oneact->setChecked(true);
        }
    }
}

void CyMediaDisTest::on_act_acq_analog() {
    if (m_bIsAcuistion) return;

    ////测试超限图像
    //CyMedia::ImageShowInfo info;
    //info.width = 8976*4;
    //info.height = 4560;
    //info.format = MONO;
    //info.bit = 8;
    //info.upLenth();
    //std::vector<uint8_t> data(info.length);
    //auto pData = data.data();
    ////左上
    //for (int h = 0; h < info.height / 2; h++) {
    //    memset(&pData[h * info.width], 0x00, info.width / 2);
    //}
    ////右上
    //for (int h = 0; h < info.height / 2; h++) {
    //    memset(&pData[h * info.width + info.width / 2], 0xFF, (info.width - (info.width / 2)));
    //}
    ////左下
    //for (int h = info.height / 2; h < info.height; h++) {
    //    memset(&pData[h * info.width], 0xFF, info.width / 2);
    //}
    ////右下
    //for (int h = info.height / 2; h < info.height; h++) {
    //    memset(&pData[h * info.width + info.width / 2], 0x00, (info.width - (info.width / 2)));
    //}

    //m_pipeline->submit(info, pData);
    //return;

    //启动采集线程
    m_bIsAcuistion = true;
    m_AnalogAcquisitionThread->start();
    
    //UI
    ui_act_acq_analog->setEnabled(false);
    ui_act_acq_stop->setEnabled(true);
}

void CyMediaDisTest::on_act_acq_stop() {
    if (false == m_bIsAcuistion) return;

    //停止采集线程
    m_bIsAcuistion = false;
    m_AnalogAcquisitionThread->quit();
    m_AnalogAcquisitionThread->wait(3000);
    m_AnalogAcquisitionThread->terminate();

    //UI
    ui_act_acq_analog->setEnabled(true);
    ui_act_acq_stop->setEnabled(false);
}

void CyMediaDisTest::on_act_clear_image() {
    if (m_pipeline) m_pipeline->clear();
    if (m_histPanel) {
        m_roiId = QUuid();
        m_histPanel->clearRoiSnapshot();
    }
    m_view->clearImage();
}

void CyMediaDisTest::on_act_view_colormap_type(QAction* act) {
    m_view->setColorMap(act->data().toUInt());
}

void CyMediaDisTest::on_act_view_bayer_rebuild_type(QAction* act) {
    m_view->setDemosaic(CyMedia::DemosaicingMethod(act->data().toUInt()));
    // AHD 走 CPU 转换：静态帧需要重推一次才能看到效果。
    if (m_pipeline) m_pipeline->repushLatest();
}

void CyMediaDisTest::on_act_view_yuv_rebuild_type(QAction* act) {
    m_view->setYUVMethod(CyMedia::YUVTransMethod(act->data().toUInt()));
    if (m_pipeline) m_pipeline->repushLatest();
}

void CyMediaDisTest::on_act_gray_stretch(bool checked) {
    if (m_stretchPanel) {
        m_stretchPanel->setVisible(checked);
    }
}

void CyMediaDisTest::on_act_tool_item_drawMode(QAction* act) {
    const auto mode = CyMediaAnnotation::Type(act->data().toUInt());
    m_tool->setDrawMode(mode);
    m_view->setDrawMode(mode != CyMediaAnnotation::Type::Invalid);
}

void CyMediaDisTest::on_act_grayscale_measure() {
    auto* w = m_histPanel;
    if (!w) return;
    if (false == w->isVisible()) {
        w->setVisible(true);
    }
    else {
        w->raise();
        auto parentPos = pos();
        w->move(parentPos.x() + (width() - w->width()) / 2, parentPos.y() + (height() - w->height()) / 2);
    }
}

void CyMediaDisTest::on_act_language(QAction* act) {
    if (!act) return;
    CyMedia::eLanguage tLanguage = (CyMedia::eLanguage)act->data().toUInt();
    //创建/移除的翻译器，先移除再创建，避免第一次移除nullptr
    if (m_trans) qApp->removeTranslator(m_trans);
    if (!m_trans) m_trans = new QTranslator(qApp);
    //加载新文件
    QString tsFilePath;
    switch (tLanguage) {
        case CyMedia::CHINESE: {
            tsFilePath += QString("App_zh_CN.qm");
        }break;

        case CyMedia::ENGLISH: {
            tsFilePath += QString("App_en_US.qm");
        }break;
    }
    if (false == m_trans->load(tsFilePath, qApp->applicationDirPath())) {
        QMessageBox::warning(this, 
            tr("error"),
            tr("Failed to load language."),
            QMessageBox::Ok);
        //选中旧的Act
        if (m_OldLangugeAct) {
            ui_actGroup_language->blockSignals(true);
            m_OldLangugeAct->setChecked(true);
            ui_actGroup_language->blockSignals(false);
        }
        return;
    }
    qApp->installTranslator(m_trans);
    m_OldLangugeAct = act;
    flushTranslate();
    CyMediaI18n::instance()->setLanguage(tLanguage);
    // 面板/标注是自绘控件，不处理 QEvent::LanguageChange，需要显式刷新。
    if (m_stretchPanel) m_stretchPanel->flushTrans();
    if (m_histPanel) m_histPanel->flushTrans();
    if (m_items) m_items->flushTrans();
    m_AboutQtDialog->flushTrans();
    m_language = tLanguage;
    m_Setting->setValue(kSettingAppLanguage, uint32_t(m_language));
}

void CyMediaDisTest::on_act_about() {

}

void CyMediaDisTest::on_act_qt() {
    m_AboutQtDialog->exec();
}

void CyMediaDisTest::on_status_timerout() {
    ui_CapFpsLabel->setText(QString::number(m_CapFps, 'f', 2));
    ui_DisFpsLabel->setText(QString::number(m_view->displayFps(), 'f', 2));
}

bool CyMediaDisTest::CYCam_FormatTrans(CY_PIXEL_FORMAT SDKFormat, CyMedia::ePixType* CyDisFormat, uint8_t* nBit) {
    bool suppot = true;
    switch (SDKFormat) {
    case CY_PIXEL_FORMAT_Mono8:
        *CyDisFormat = CyMedia::MONO;
        *nBit = 8;
        break;

    case CY_PIXEL_FORMAT_Mono10:
        *CyDisFormat = CyMedia::MONO;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_Mono10p:
        *CyDisFormat = CyMedia::MONO10P;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_GVSP_Mono10Packed:
        *CyDisFormat = CyMedia::MONO10P_GVSP;
        *nBit = 10;
        break;

    case CY_PIXEL_FORMAT_Mono12:
        *CyDisFormat = CyMedia::MONO;
        *nBit = 12;
        break;

    case CY_PIXEL_FORMAT_GVSP_Mono12Packed:
        *CyDisFormat = CyMedia::MONO12P_GVSP;
        *nBit = 12;
        break;

    case CY_PIXEL_FORMAT_Mono14:
        *CyDisFormat = CyMedia::MONO;
        *nBit = 14;
        break;

    case CY_PIXEL_FORMAT_Mono16:
        *CyDisFormat = CyMedia::MONO;
        *nBit = 16;
        break;

    case CY_PIXEL_FORMAT_Mono32:
        *CyDisFormat = CyMedia::MONO;
        *nBit = 31;
        break;

    case CY_PIXEL_FORMAT_BayerBG8:
        *CyDisFormat = CyMedia::BAYERBG;
        *nBit = 8;
        break;
    case CY_PIXEL_FORMAT_BayerBG10:
        *CyDisFormat = CyMedia::BAYERBG;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_BayerBG12:
        *CyDisFormat = CyMedia::BAYERBG;
        *nBit = 12;
        break;
    case CY_PIXEL_FORMAT_BayerBG14:
        *CyDisFormat = CyMedia::BAYERBG;
        *nBit = 14;
        break;
    case CY_PIXEL_FORMAT_BayerBG16:
        *CyDisFormat = CyMedia::BAYERBG;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_BayerGB8:
        *CyDisFormat = CyMedia::BAYERGB;
        *nBit = 8;
        break;
    case CY_PIXEL_FORMAT_BayerGB10:
        *CyDisFormat = CyMedia::BAYERGB;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_BayerGB12:
        *CyDisFormat = CyMedia::BAYERGB;
        *nBit = 12;
        break;
    case CY_PIXEL_FORMAT_BayerGB14:
        *CyDisFormat = CyMedia::BAYERGB;
        *nBit = 14;
        break;
    case CY_PIXEL_FORMAT_BayerGB16:
        *CyDisFormat = CyMedia::BAYERGB;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_BayerGR8:
        *CyDisFormat = CyMedia::BAYERGR;
        *nBit = 8;
        break;
    case CY_PIXEL_FORMAT_BayerGR10:
        *CyDisFormat = CyMedia::BAYERGR;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_BayerGR12:
        *CyDisFormat = CyMedia::BAYERGR;
        *nBit = 12;
        break;
    case CY_PIXEL_FORMAT_BayerGR14:
        *CyDisFormat = CyMedia::BAYERGR;
        *nBit = 14;
        break;
    case CY_PIXEL_FORMAT_BayerGR16:
        *CyDisFormat = CyMedia::BAYERGR;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_BayerRG8:
        *CyDisFormat = CyMedia::BAYERRG;
        *nBit = 8;
        break;
    case CY_PIXEL_FORMAT_BayerRG10:
        *CyDisFormat = CyMedia::BAYERRG;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_BayerRG12:
        *CyDisFormat = CyMedia::BAYERRG;
        *nBit = 12;
        break;
    case CY_PIXEL_FORMAT_BayerRG14:
        *CyDisFormat = CyMedia::BAYERRG;
        *nBit = 14;
        break;
    case CY_PIXEL_FORMAT_BayerRG16:
        *CyDisFormat = CyMedia::BAYERRG;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_RGBa8:
        *CyDisFormat = CyMedia::RGBA;
        *nBit = 8;
        break;
    case CY_PIXEL_FORMAT_RGBa10:
        *CyDisFormat = CyMedia::RGBA;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_RGBa12:
        *CyDisFormat = CyMedia::RGBA;
        *nBit = 12;
        break;
    case CY_PIXEL_FORMAT_RGBa14:
        *CyDisFormat = CyMedia::RGBA;
        *nBit = 14;
        break;
    case CY_PIXEL_FORMAT_RGBa16:
        *CyDisFormat = CyMedia::RGBA;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_RGB8:
        *CyDisFormat = CyMedia::RGB;
        *nBit = 8;
        break;
    case CY_PIXEL_FORMAT_RGB10:
        *CyDisFormat = CyMedia::RGB;
        *nBit = 10;
        break;
    case CY_PIXEL_FORMAT_RGB12:
        *CyDisFormat = CyMedia::RGB;
        *nBit = 12;
        break;
    case CY_PIXEL_FORMAT_RGB14:
        *CyDisFormat = CyMedia::RGB;
        *nBit = 14;
        break;
    case CY_PIXEL_FORMAT_RGB16:
        *CyDisFormat = CyMedia::RGB;
        *nBit = 16;
        break;

    case CY_PIXEL_FORMAT_YCbCr420_8_YY_CbCr_Semiplanar:
        *CyDisFormat = CyMedia::FOURCC_NV12;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_YCbCr420_8_YY_CrCb_Semiplanar:
        *CyDisFormat = CyMedia::FOURCC_NV21;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_YCbCr422_8:
        *CyDisFormat = CyMedia::FOURCC_YUY2;
        *nBit = 16;
        break;
    case CY_PIXEL_FORMAT_YCbCr422_8_CbYCrY:
        *CyDisFormat = CyMedia::FOURCC_YUY2;
        *nBit = 16;
        break;

    default:
        suppot = false;
        break;
    }

    return suppot;
}

void CyMediaDisTest::closeReplay() {
    if (m_playStatus != ending) {
        m_playStatus = ending;
        m_videoParse->close();
        m_replay_w->setVisible(false);
    }
}

void CyMediaDisTest::upPlayFrame(const CyMedia::ImageShowInfo& info, const uint8_t* pdata, int nCount) {
    if (m_playStatus != ending) {
        //更新图像
        m_ImageInfo = info;
        //格式转换
        if (true == m_bVideoIsRaw && false == m_bVideoFormat) {
            if (false == CYCam_FormatTrans(CY_PIXEL_FORMAT(info.format), &m_ImageInfo.format, &m_ImageInfo.bit)) {
                return;
            }
        }
        
        //判断是否是结尾帧
        if (nCount >= m_VideoInfo.frameCount) {
            m_bIsPlayFinish = true;
        }
        else {
            m_bIsPlayFinish = false;
        }
        //更新图像
        if (pdata) m_pipeline->submit(m_ImageInfo, (uint8_t*)pdata);
        //更新进度条
        emit upPlaySlider(nCount, m_bIsPlayFinish);
    }
}

void CyMediaDisTest::onPlayBtnClick() {
    switch (m_playStatus) {
        case CyMediaDisTest::playing: {
            setPause(true);
            ui_playBtn->setIcon(QIcon(":/CyMediaDisTest/Icon/play.png"));
        }break;

        case CyMediaDisTest::pause: {
            ui_playBtn->setIcon(QIcon(":/CyMediaDisTest/Icon/pause.png"));
            setPause(false);
        }break;

        case CyMediaDisTest::finish: {
            m_videoParse->seek(1);
            ui_playBtn->setIcon(QIcon(":/CyMediaDisTest/Icon/pause.png"));
            setPause(false);
            m_bIsPlayFinish = false;
        }break;

        case CyMediaDisTest::ending: {

        }break;
    }
}

void CyMediaDisTest::setPause(bool pause) {
    if (m_playStatus != CyMediaDisTest::ending) {
        if (pause) {
            m_playStatus = CyMediaDisTest::pause;
            m_videoParse->pause();
        }
        else {
            m_playStatus = CyMediaDisTest::playing;
            m_videoParse->play();
        }
    }
}

void CyMediaDisTest::onPlaySliderMoved(int num) {
    if (num >= ui_PlaySlider->maxmum())
        num = ui_PlaySlider->maxmum() - 1;
    m_videoParse->seek(num);
    switch (m_playStatus) {
        case CyMediaDisTest::playing: {
            ;
        }break;

        case CyMediaDisTest::pause: {
            std::vector<uint8_t> data;
            if (m_videoParse->getFrame(num, data)) {
                upPlayFrame(m_VideoInfo.frameInfo, data.data(), num);
            }
        }break;

        case CyMediaDisTest::finish: {
            setPause(true);
            ui_playBtn->setIcon(QIcon(":/CyMediaDisTest/ICon/play.png"));
        }break;

        case CyMediaDisTest::ending: {
            ;
        }break;

        default:
            break;
    }
}

void CyMediaDisTest::onPlaySliderDraged(int value) {
    if (value >= ui_PlaySlider->maxmum())
        value = ui_PlaySlider->maxmum() - 1;
    m_videoParse->seek(value);
    switch (m_playStatus) {
        case CyMediaDisTest::playing: {
            onPlayBtnClick();
            m_bManualPause = true;
        }break;

        case CyMediaDisTest::pause: {
            ;
        }break;

        case CyMediaDisTest::finish: {
            setPause(true);
            ui_playBtn->setIcon(QIcon(":/CyMediaDisTest/ICon/play.png"));
        }break;

        case CyMediaDisTest::ending: {
            ;
        }break;

        default:
            break;
    }
}

void CyMediaDisTest::onPlaySliderReleased(void) {
    if (true == m_bManualPause) {
        onPlayBtnClick();
        m_bManualPause = false;
    }
}

void CyMediaDisTest::onUplaySlider(int num, bool isFinish) {
    ui_PlaySlider->setValue(num);
    if (isFinish) {
        m_playStatus = finish;
        ui_playBtn->setIcon(QIcon(":/CyMediaDisTest/Icon/replay.png"));
        //自动重播
        //QTimer::singleShot(0, this, &customCyDisplay::onPlayBtnClick);
    }
}

void CyMediaDisTest::onReplayFPSChanged(int value) {
    if (m_playStatus != finish) {
        m_videoParse->setPlayFps(value);
        ui_PlaySlider->setRate(value);
    }
}

void CyMediaDisTest::onFileOpen(QString filePath) {
    printf("打开文件:%s\n", filePath.toUtf8().data());
    closeReplay();
    //是否是视频
    printf("判断视频格式\n");
    auto videoType = CyMedia::VideoParser::getvideoTypeByPath(filePath.toUtf8().toStdString());
    if (videoType == CyMedia::VideoSuffix::RAWV) {
        onOpenRawFile(filePath);
        return;
    }
    else if (videoType != CyMedia::VideoSuffix::INVALID){
        m_bVideoIsRaw = false;
        auto openVideoRe = onOpenVideo(filePath, false);
        if (openVideoRe == CyMedia::ParseResult::OK) {
            return;
        }
        //文件错误
        else if (openVideoRe == CyMedia::ParseResult::FILE_OPEN_FAIL) {
            QMessageBox::warning(
                this,
                tr("error"),
                tr("file error"),
                QMessageBox::Ok
            );
            return;
        }
    }
    //处理图像
    printf("判断图像格式\n");
    auto imageType = CyMedia::CyMediaImageParse::getTypeByPath(filePath.toUtf8().toStdString());
    if (imageType == CyMedia::ImageSuffix::INVALID) {
        QMessageBox::warning(
            this,
            tr("error"),
            tr("Invalid file or unsupported format : %1").arg(filePath),
            QMessageBox::Ok
        );
        return;
    }
    printf("打开Raw文件\n");
    if (imageType == CyMedia::ImageSuffix::RAW) {
        onOpenRawFile(filePath);
        return;
    }

    printf("打开其他格式图像\n");
    //其他图像
    CyMedia::ImageShowInfo info;
    std::vector<uint8_t> data;
    auto openRet = m_image_func->openImage(filePath.toStdWString(), imageType, info, data);
    if (CyMedia::ParseResult::OK != openRet) {
        QString errStr;
        if (openRet == CyMedia::ParseResult::FILE_OPEN_FAIL) {
            errStr = tr("file error");
        }
        else if (openRet == CyMedia::ParseResult::UNSUPPORTED) {
            errStr = tr("Invalid file format");
        }
        else if (openRet == CyMedia::ParseResult::FORMAT_ERROR) {
            errStr = tr("image header error");
        }
        QMessageBox::warning(
            this,
            tr("error"),
            errStr,
            QMessageBox::Ok
        );
        return;
    }

    //更新图像
    m_pipeline->submit(info, data.data());
}

void CyMediaDisTest::onOpenRawFile(QString filePath) {
    m_bVideoIsRaw = true;
    //先按照有头视频解析
    printf("按有头视频解析\n");
    auto openVideoRe = onOpenVideo(filePath, false);
    if (openVideoRe == CyMedia::ParseResult::OK) {
        return;
    }
    //文件错误
    else if (openVideoRe == CyMedia::ParseResult::FILE_OPEN_FAIL) {
        QMessageBox::warning(
            this,
            tr("error"),
            tr("file error"),
            QMessageBox::Ok
        );
        return;
    }
    //按照有头的图像解析
    printf("按有头图像解析\n");
    CyMedia::ImageShowInfo info;
    std::vector<uint8_t> data;
    QString errStr;
    auto openRet = m_image_func->openImage(filePath.toStdWString(), CyMedia::ImageSuffix::RAW, info, data);
    //未找到头
    if (openRet == CyMedia::ParseResult::FORMAT_ERROR) {
        printf("未找到头，获取用户输入信息\n");
        //初始化头信息窗口值
        m_rawHeaderW->setOpenFileName(QFileInfo(filePath).completeBaseName());
        quint32 width = m_rawHeaderW->imageWidth();
        quint32 height = m_rawHeaderW->imageHeight();
        quint32 nbit = m_rawHeaderW->imagenBit();
        CyMedia::ePixType pixelFormat = m_rawHeaderW->imagePixelType();
        CyMedia::ePixelValueType pix_val_type = m_rawHeaderW->specialPixe();
        quint32 offset = m_rawHeaderW->imageOffset();

        QVariant readValue;
        readValue = m_Setting->value(kSettingOpenWidth);
        if (readValue.isValid())
            width = readValue.toUInt();
        readValue = m_Setting->value(kSettingOpenHeight);
        if (readValue.isValid())
            height = readValue.toUInt();
        readValue = m_Setting->value(kSettingOpenBit);
        if (readValue.isValid())
            nbit = readValue.toUInt();
        readValue = m_Setting->value(kSettingOpenPVT);
        if (readValue.isValid())
            pix_val_type = CyMedia::ePixelValueType(readValue.toUInt());
        readValue = m_Setting->value(kSettingOpenPT);
        if (readValue.isValid())
            pixelFormat = CyMedia::ePixType(readValue.toUInt());
        readValue = m_Setting->value(kSettingOpenOffset);
        if (readValue.isValid())
            offset = readValue.toUInt();

        m_rawHeaderW->setOpenInfo(width, height, nbit, pixelFormat, pix_val_type, offset);
        auto re = m_rawHeaderW->exec();
        if (CyMedia::GetRawInfoDialog::Accepted != re) {
            return;
        }
        //应用设置的信息
        info.width = m_rawHeaderW->imageWidth();
        info.height = m_rawHeaderW->imageHeight();
        info.bit = m_rawHeaderW->imagenBit();
        info.format = m_rawHeaderW->imagePixelType();
        info.special_pixel = m_rawHeaderW->specialPixe();
        offset = m_rawHeaderW->imageOffset();
        info.upLenth();
        //保存本次选择
        m_Setting->setValue(kSettingOpenWidth, info.width);
        m_Setting->setValue(kSettingOpenHeight, info.height);
        m_Setting->setValue(kSettingOpenBit, info.bit);
        m_Setting->setValue(kSettingOpenPVT, quint32(info.special_pixel));
        m_Setting->setValue(kSettingOpenPT, quint32(info.format));
        m_Setting->setValue(kSettingOpenOffset, offset);
        m_Setting->sync();
        //判断解析方式
        auto fileSize = QFileInfo(filePath).size();
        int64_t twoFrameAndHeadSize = (info.upLenth() * 2) + offset;
        //大于两帧按视频解析
        if (fileSize >= twoFrameAndHeadSize) {
            printf("文件大于两帧，按照视频处理\n");
            m_VideoInfo.frameInfo = info;
            m_VideoInfo.dataOffset = offset;
            m_VideoInfo.fps = m_rawHeaderW->videoFps();
            openVideoRe = onOpenVideo(filePath, true);
            if (openVideoRe == CyMedia::ParseResult::OK) {
                return;
            }
            else if (openVideoRe == CyMedia::ParseResult::FILE_OPEN_FAIL || openVideoRe == CyMedia::ParseResult::IO_ERROR) {
                QMessageBox::warning(
                    this,
                    tr("error"),
                    tr("file error"),
                    QMessageBox::Ok
                );
                return;
            }
            else if (openVideoRe == CyMedia::ParseResult::FORMAT_ERROR) {
                QMessageBox::warning(
                    this,
                    tr("error"),
                    tr("Format parsing error"),
                    QMessageBox::Ok
                );
                return;
            }
        }
        //按图片解析
        printf("文件小于两帧，按照图像处理\n");
        openRet = m_image_func->openImage_NotHeaderRaw(filePath.toStdWString(), offset, info, data);
    }
    if (CyMedia::ParseResult::OK != openRet) {
        QString errStr;
        if (openRet == CyMedia::ParseResult::FILE_OPEN_FAIL) {
            errStr = tr("file error");
        }
        else if (openRet == CyMedia::ParseResult::UNSUPPORTED) {
            errStr = tr("Invalid file format");
        }
        else if (openRet == CyMedia::ParseResult::FORMAT_ERROR) {
            errStr = tr("image header error");
        }
        QMessageBox::warning(
            this,
            tr("error"),
            errStr,
            QMessageBox::Ok
        );
        return;
    }

    //更新图像
    m_pipeline->submit(info, data.data());
}

CyMedia::ParseResult CyMediaDisTest::onOpenVideo(QString filepath, bool format) {
    m_bVideoFormat = format;
    printf("CyMediaDisTest::onOpenRawVideo\n");
    const std::filesystem::path videoPath = std::filesystem::u8path(filepath.toUtf8().toStdString());
    printf("m_videoParse->open\n");
    auto opeRe = m_videoParse->open(videoPath, m_VideoInfo, format);
    if (opeRe == CyMedia::ParseResult::OK) {
        if (false == format) {
            qDebug() << QString("解析有头视频成功: %1 * %2 * %3 bit format:%4")
                .arg(m_VideoInfo.frameInfo.width)
                .arg(m_VideoInfo.frameInfo.height)
                .arg(m_VideoInfo.frameInfo.bit)
                .arg(CyMedia::pixelFormatString(m_VideoInfo.frameInfo.format));
        }
        m_videoParse->registerFrameCallback(CyMediaDisTest::rePlayImageCallBack, this);
        m_playStatus = pause;
        //更新第一帧数据
        std::vector<uint8_t> firstFrameData;
        auto imageData = m_videoParse->getFrame(1, firstFrameData);
        upPlayFrame(m_VideoInfo.frameInfo, firstFrameData.data(), 1);
        //更新进度条
        ui_PlaySlider->setRange(1, m_VideoInfo.frameCount - 1);
        ui_PlaySlider->setRate(m_VideoInfo.fps);
        m_playFps_box->blockSignals(true);
        m_playFps_box->setRange(1, int(m_VideoInfo.fps * 2.0));
        m_playFps_box->setValue(m_VideoInfo.fps);
        m_playFps_box->blockSignals(false);
        m_playFps_box->setToolTip(tr("min:%1 max:%2").arg(1).arg(int(m_VideoInfo.fps * 2.0)));
        ui_playBtn->setIcon(QIcon(":/CyMediaDisTest/Icon/play.png"));
        m_replay_w->setVisible(true);
    }
    return opeRe;
}

void CyMediaDisTest::onViewUpPosPix(qint32 x, qint32 y, double r, double g, double b, bool signlR) {
    if (signlR) {
        ui_PosColorLabel->setText(QString("(%1, %2) %3 %4")
            .arg(x, m_width_figure, 10, QLatin1Char('0'))
            .arg(y, m_height_figure, 10, QLatin1Char('0'))
            .arg(tr("Gray"))
            .arg(int(r), m_bit_figure, 10, QLatin1Char('0')));
    }
    else {
        ui_PosColorLabel->setText(QString("(%1, %2) RGB %3 %4 %5")
            .arg(x, m_width_figure, 10, QLatin1Char('0'))
            .arg(y, m_height_figure, 10, QLatin1Char('0'))
            .arg(int(r), m_bit_figure, 10, QLatin1Char('0'))
            .arg(int(g), m_bit_figure, 10, QLatin1Char('0'))
            .arg(int(b), m_bit_figure, 10, QLatin1Char('0')));
    }
}

void CyMediaDisTest::onImageSizeChanged(int32_t w, int32_t h, int bit) {
    m_width_figure = calcValueFigures(w);
    m_height_figure = calcValueFigures(h);
    m_bit_figure = calcValueFigures((1 << bit) - 1);

    ui_ImageSizeLabel->setText(QString("%1 * %2 (%3bit)")
        .arg(w)
        .arg(h)
        .arg(bit));

    // ROI 快照里的 spans 依赖图像尺寸，尺寸变化后重取。
    if (!m_roiId.isNull()) pushRoi(m_roiId);
}

void CyMediaDisTest::onViewMousePos(int x, int y) {
    bool changeed = m_mousePos.x() != x || m_mousePos.y() != y;

    if (changeed) {
        m_mousePos = QPoint(x, y);
    }
}

void CyMediaDisTest::sampleCursorColor() {
    if (!m_pipeline || !m_view) return;
    if (m_mousePos.x() < 0 || m_mousePos.y() < 0) return;

    CyMedia::ImageShowInfo info;
    auto frame = m_pipeline->latestFrame(&info);
    if (!frame) return;
    if (m_mousePos.x() >= info.width || m_mousePos.y() >= info.height) return;

    CyMedia::ImageShowInfo sampleInfo = info;
    double r = 0.0, g = 0.0, b = 0.0;
    const CyMedia::ImageColorOpe ope = m_view->colorOpe();
    CyMediaCalc::calcCoordinateColor(sampleInfo,
        const_cast<uint8_t*>(frame->data.data()),
        m_mousePos.x(), m_mousePos.y(), &r, &g, &b, ope);

    const bool isGray = sampleInfo.isMono()
        || (sampleInfo.isBayer() && ope.bayerFunc == CyMedia::DEMOSAIC_NONE)
        || (sampleInfo.isYUV() && ope.YUVFunc == CyMedia::YUVTRANS_Y);
    onViewUpPosPix(m_mousePos.x(), m_mousePos.y(), r, g, b, isGray);
}

void CyMediaDisTest::pushRoi(const QUuid& id) {
    if (!m_histPanel || !m_items) return;

    if (m_roiConn) {
        QObject::disconnect(m_roiConn);
        m_roiConn = QMetaObject::Connection();
    }

    auto* item = id.isNull() ? nullptr : m_items->getItem(id);
    if (!item) {
        m_roiId = QUuid();
        m_histPanel->clearRoiSnapshot();
        if (m_histPanel->isVisible() && m_pipeline) m_pipeline->repushLatest();
        return;
    }

    CyMedia::ImageShowInfo info;
    if (m_pipeline && m_pipeline->latestFrame(&info)) {
        // 用最近一帧的尺寸生成 spans
    }
    else if (m_view) {
        info = m_view->imageInfo();
    }

    CyMedia::CyMediaRoiSnapshot snap;
    if (!m_items->roiSnapshot(id, QSize(info.width, info.height), &snap)) {
        m_roiId = QUuid();
        m_histPanel->clearRoiSnapshot();
        if (m_histPanel->isVisible() && m_pipeline) m_pipeline->repushLatest();
        return;
    }

    m_histPanel->setRoiSnapshot(snap);
    m_roiId = id;

    QPointer<CyMediaAnnotation::BaseItem> guard(item);
    m_roiConn = connect(item, &CyMediaAnnotation::BaseItem::geometryChanged, this,
        [this, guard]() {
            if (guard) pushRoi(m_roiId);
        });

    // 面板可见时立即用新 ROI 重算一次；静态帧没有下一帧，不能只等流。
    if (m_histPanel->isVisible() && m_pipeline) m_pipeline->repushLatest();
}

void CyMediaDisTest::restoreGrayTestRoi() {
    if (!m_items) return;

    // 只恢复上次 ROI，不修改当前绘制模式。
    if (m_restorePath.elementCount()) {
        const auto id = m_items->addItemByTypeWidthPath(m_restoreType, m_restorePath);
        if (!id.isNull()) pushRoi(id);
    }
    if (m_pipeline) m_pipeline->repushLatest();
}

void CyMediaDisTest::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void CyMediaDisTest::dropEvent(QDropEvent* event) {
    QList<QUrl> urls = event->mimeData()->urls();
    urlsDropOpe(urls);
}

void CyMediaDisTest::urlsDropOpe(QList<QUrl> urls) {
    QString fileName;
    QFileInfo oneFileInfo;
    for (QUrl var : urls) {
        fileName = var.toLocalFile();
        oneFileInfo.setFile(fileName);
        if (oneFileInfo.exists()) {
            onFileOpen(fileName);
            break;
        }
    }
}

void CyMediaDisTest::pushAcqFrame(const CyMedia::ImageShowInfo& info, const uint8_t* data, size_t len) {
    if (!m_pipeline || !data || 0 == len) return;
    m_pipeline->submit(info, data);
}

bool CyMediaDisTest::convertTestImage(const QImage& img, CyMedia::ePixType format, uint8_t bit,
    std::vector<uint8_t>& out, CyMedia::ImageShowInfo& info) {
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) return false;
    if (img.format() != QImage::Format_RGB888) return false;

    const int w = img.width();
    const int h = img.height();
    // genAnalogImage() 按紧凑 RGB888（每行 width*3）写入，这里保持同样的行跨度。
    const int stride = w * 3;
    const uint8_t* rgb = img.constBits();

    bit = effectiveTestBit(format, bit);
    const uint32_t maxValue = (1u << bit) - 1u;
    const int sampleBytes = (bit <= 8) ? 1 : (bit <= 16) ? 2 : 4;

    auto storeSample = [sampleBytes](uint8_t* p, uint32_t value) {
        if (sampleBytes == 1) {
            p[0] = static_cast<uint8_t>(value);
        }
        else if (sampleBytes == 2) {
            const uint16_t v = static_cast<uint16_t>(value);
            std::memcpy(p, &v, sizeof(v));
        }
        else {
            const uint32_t v = value;
            std::memcpy(p, &v, sizeof(v));
        }
    };
    auto scale8 = [maxValue](uint32_t value8) {
        return (value8 * maxValue + 127u) / 255u;
    };
    auto luma = [](int r, int g, int b) {
        return static_cast<uint32_t>((77 * r + 150 * g + 29 * b + 128) >> 8);
    };
    auto clamp8 = [](int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); };
    // BT.601 全范围：与 View 的 YUV 着色器一致（U/V 以 128 为零点）。
    auto toYuv = [&clamp8](int r, int g, int b, uint8_t& y, uint8_t& u, uint8_t& v) {
        y = static_cast<uint8_t>(clamp8((77 * r + 150 * g + 29 * b + 128) >> 8));
        u = static_cast<uint8_t>(clamp8(((-43 * r - 85 * g + 128 * b + 128) >> 8) + 128));
        v = static_cast<uint8_t>(clamp8(((128 * r - 107 * g - 21 * b + 128) >> 8) + 128));
    };
    auto toUv = [&clamp8](int r, int g, int b, uint8_t& u, uint8_t& v) {
        u = static_cast<uint8_t>(clamp8(((-43 * r - 85 * g + 128 * b + 128) >> 8) + 128));
        v = static_cast<uint8_t>(clamp8(((128 * r - 107 * g - 21 * b + 128) >> 8) + 128));
    };
    // 取 dx*dy 块的平均 RGB（色度下采样用），越界像素跳过。
    auto blockAverage = [&](int x, int y, int dx, int dy, int& r, int& g, int& b) {
        int sumR = 0, sumG = 0, sumB = 0, count = 0;
        for (int j = 0; j < dy; ++j) {
            const int yy = y + j;
            if (yy >= h) break;
            for (int i = 0; i < dx; ++i) {
                const int xx = x + i;
                if (xx >= w) break;
                const uint8_t* p = rgb + static_cast<size_t>(yy) * stride + static_cast<size_t>(xx) * 3;
                sumR += p[0];
                sumG += p[1];
                sumB += p[2];
                ++count;
            }
        }
        if (count <= 0) {
            r = g = b = 0;
            return;
        }
        r = sumR / count;
        g = sumG / count;
        b = sumB / count;
    };

    // MJPG：直接用 Qt 的 JPEG 编码器压缩（位深固定 8bit，长度由压缩结果决定）。
    if (format == CyMedia::MJPG) {
        QByteArray jpg;
        QBuffer buffer(&jpg);
        if (!buffer.open(QIODevice::WriteOnly)) return false;
        if (!img.save(&buffer, "JPG", 90)) return false;
        buffer.close();
        out.assign(jpg.constData(), jpg.constData() + jpg.size());
        info.width = w;
        info.height = h;
        info.bit = 8;
        info.format = format;
        info.special_pixel = CyMedia::PIXEL_VALUE_INT;
        info.length = out.size();
        return true;
    }

    if (format == CyMedia::MONO || format == CyMedia::BAYERRG || format == CyMedia::BAYERGR
        || format == CyMedia::BAYERBG || format == CyMedia::BAYERGB) {
        // 单通道：MONO 取亮度，Bayer 按排列只保留对应颜色通道。
        out.resize(static_cast<size_t>(w) * h * sampleBytes);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = rgb + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
                const uint32_t value = (format == CyMedia::MONO)
                    ? scale8(luma(p[0], p[1], p[2]))
                    : scale8(p[bayerChannel(format, x, y)]);
                storeSample(&out[(static_cast<size_t>(y) * w + x) * sampleBytes], value);
            }
        }
    }
    else if (format == CyMedia::RGB || format == CyMedia::BGR || format == CyMedia::RGBA) {
        const int channels = (format == CyMedia::RGBA) ? 4 : 3;
        const size_t pixelBytes = static_cast<size_t>(channels) * sampleBytes;
        out.resize(static_cast<size_t>(w) * h * pixelBytes);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = rgb + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
                uint8_t* dst = &out[(static_cast<size_t>(y) * w + x) * pixelBytes];
                if (format == CyMedia::BGR) {
                    storeSample(dst + 0 * sampleBytes, scale8(p[2]));
                    storeSample(dst + 1 * sampleBytes, scale8(p[1]));
                    storeSample(dst + 2 * sampleBytes, scale8(p[0]));
                }
                else {
                    storeSample(dst + 0 * sampleBytes, scale8(p[0]));
                    storeSample(dst + 1 * sampleBytes, scale8(p[1]));
                    storeSample(dst + 2 * sampleBytes, scale8(p[2]));
                }
                if (channels == 4) {
                    storeSample(dst + 3 * sampleBytes, maxValue);
                }
            }
        }
    }
    else if (format == CyMedia::MONO10P || format == CyMedia::MONO10P_GVSP
        || format == CyMedia::MONO12P || format == CyMedia::MONO12P_GVSP) {
        // 打包单色：与 CyMediaCalc::monoUnPack 一致，按 LSB 优先的连续位流写入。
        const int bitsPerPixel = (format == CyMedia::MONO10P || format == CyMedia::MONO10P_GVSP) ? 10 : 12;
        const uint32_t monoMax = (1u << bitsPerPixel) - 1u;
        out.assign((static_cast<size_t>(w) * h * bitsPerPixel + 7) / 8, 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = rgb + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
                const uint32_t value = (luma(p[0], p[1], p[2]) * monoMax + 127u) / 255u;
                const size_t bitPos = (static_cast<size_t>(y) * w + x) * bitsPerPixel;
                const size_t bytePos = bitPos >> 3;
                const int shift = static_cast<int>(bitPos & 7);
                const uint32_t packed = value << shift;
                const int bytes = (shift + bitsPerPixel + 7) >> 3;
                for (int i = 0; i < bytes; ++i) {
                    out[bytePos + i] |= static_cast<uint8_t>(packed >> (8 * i));
                }
            }
        }
    }
    else if (format == CyMedia::FOURCC_YUY2 || format == CyMedia::FOURCC_YVYU) {
        // 4:2:2 打包：每两个像素共享一组 U/V。
        out.resize(static_cast<size_t>(w) * h * 2);
        const bool yvu = (format == CyMedia::FOURCC_YVYU);
        for (int y = 0; y < h; ++y) {
            uint8_t* row = out.data() + static_cast<size_t>(y) * w * 2;
            for (int x = 0; x < w; x += 2) {
                const uint8_t* p0 = rgb + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
                uint8_t y0, u0, v0, y1, u1, v1;
                toYuv(p0[0], p0[1], p0[2], y0, u0, v0);
                if (x + 1 < w) {
                    const uint8_t* p1 = p0 + 3;
                    toYuv(p1[0], p1[1], p1[2], y1, u1, v1);
                    const uint8_t u = static_cast<uint8_t>((int(u0) + u1 + 1) / 2);
                    const uint8_t v = static_cast<uint8_t>((int(v0) + v1 + 1) / 2);
                    row[x * 2 + 0] = y0;
                    row[x * 2 + 1] = yvu ? v : u;
                    row[x * 2 + 2] = y1;
                    row[x * 2 + 3] = yvu ? u : v;
                }
                else {
                    row[x * 2 + 0] = y0;
                    row[x * 2 + 1] = yvu ? v0 : u0;
                }
            }
        }
    }
    else if (format == CyMedia::FOURCC_I422 || format == CyMedia::FOURCC_YV16) {
        // 4:2:2 平面：Y + 两个半宽色度平面。
        const size_t ySize = static_cast<size_t>(w) * h;
        const int uvW = w / 2;
        const size_t uvSize = static_cast<size_t>(uvW) * h;
        out.resize(ySize + uvSize * 2);
        uint8_t* yPlane = out.data();
        uint8_t* plane0 = out.data() + ySize; // I422: U / YV16: V
        uint8_t* plane1 = plane0 + uvSize;    // I422: V / YV16: U
        const bool yvu = (format == CyMedia::FOURCC_YV16);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = rgb + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
                yPlane[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(luma(p[0], p[1], p[2]));
            }
            for (int x = 0; x < w; x += 2) {
                int r, g, b;
                blockAverage(x, y, 2, 1, r, g, b);
                uint8_t u, v;
                toUv(r, g, b, u, v);
                const size_t idx = static_cast<size_t>(y) * uvW + x / 2;
                plane0[idx] = yvu ? v : u;
                plane1[idx] = yvu ? u : v;
            }
        }
    }
    else if (format == CyMedia::FOURCC_I420 || format == CyMedia::FOURCC_YV12) {
        // 4:2:0 平面：Y + 两个 1/4 大小色度平面。
        const size_t ySize = static_cast<size_t>(w) * h;
        const int uvW = w / 2;
        const int uvH = h / 2;
        const size_t uvSize = static_cast<size_t>(uvW) * uvH;
        out.resize(ySize + uvSize * 2);
        uint8_t* yPlane = out.data();
        uint8_t* plane0 = out.data() + ySize; // I420: U / YV12: V
        uint8_t* plane1 = plane0 + uvSize;    // I420: V / YV12: U
        const bool yvu = (format == CyMedia::FOURCC_YV12);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = rgb + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
                yPlane[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(luma(p[0], p[1], p[2]));
            }
        }
        for (int y = 0; y < h; y += 2) {
            for (int x = 0; x < w; x += 2) {
                int r, g, b;
                blockAverage(x, y, 2, 2, r, g, b);
                uint8_t u, v;
                toUv(r, g, b, u, v);
                const size_t idx = static_cast<size_t>(y / 2) * uvW + x / 2;
                plane0[idx] = yvu ? v : u;
                plane1[idx] = yvu ? u : v;
            }
        }
    }
    else if (format == CyMedia::FOURCC_NV12 || format == CyMedia::FOURCC_NV21) {
        // 4:2:0 半平面：Y + 交错 UV。
        const size_t ySize = static_cast<size_t>(w) * h;
        out.resize(ySize + static_cast<size_t>(w) * (h / 2));
        uint8_t* yPlane = out.data();
        uint8_t* uvPlane = out.data() + ySize;
        const bool nv21 = (format == CyMedia::FOURCC_NV21);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = rgb + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
                yPlane[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(luma(p[0], p[1], p[2]));
            }
        }
        for (int y = 0; y < h; y += 2) {
            for (int x = 0; x < w; x += 2) {
                int r, g, b;
                blockAverage(x, y, 2, 2, r, g, b);
                uint8_t u, v;
                toUv(r, g, b, u, v);
                const size_t idx = static_cast<size_t>(y / 2) * w + x;
                uvPlane[idx] = nv21 ? v : u;
                uvPlane[idx + 1] = nv21 ? u : v;
            }
        }
    }
    else {
        return false;
    }

    info.width = w;
    info.height = h;
    info.bit = bit;
    info.format = format;
    info.special_pixel = CyMedia::PIXEL_VALUE_INT;
    info.upLenth();
    return info.length == out.size();
}

void CyMediaDisTest::thread_acquisition() {
    QElapsedTimer t_CapFpsTimer;
    uint64_t t_CapFpsCount = 0;

    CyMedia::ImageShowInfo info;
    info.width = 640;
    info.height = 640;
    info.bit = 8;
    info.format = CyMedia::RGB;
    info.upLenth();
    QImage img(info.width, info.height, QImage::Format_RGB888);

    std::vector<uint8_t> formatTransBuf;

    int framId = 0;
    while (m_bIsAcuistion) {
        t_CapFpsCount++;
        if (false == t_CapFpsTimer.isValid()) {
            t_CapFpsTimer.start();
        }
        else if (t_CapFpsTimer.elapsed() >= 1000){
            m_CapFps = t_CapFpsCount * 1000.0 / t_CapFpsTimer.elapsed();
            t_CapFpsCount = 0;
            t_CapFpsTimer.restart();
        }
        //生成 RGB888 测试图案
        genAnalogImage(m_analog_img_type, img, framId);
        //按菜单选择的图像格式/位深转换测试图
        CyMedia::ImageShowInfo frameInfo = info;
        bool trans = m_test_format != CyMedia::RGB || m_test_bit != 8;
        if (trans && convertTestImage(img, m_test_format, m_test_bit, formatTransBuf, frameInfo)) {
            pushAcqFrame(frameInfo, formatTransBuf.data(), size_t(frameInfo.length));
        }
        else {
            //转换失败时退回 RGB888，保证预览不断流
            frameInfo.format = CyMedia::RGB;
            frameInfo.bit = 8;
            frameInfo.upLenth();
            pushAcqFrame(frameInfo, img.constBits(), size_t(frameInfo.length));
        }
        framId++;if (framId == INT_MAX) framId = 0;
        QThread::msleep(1);
    }

    m_AnalogAcquisitionThread->quit();
}
