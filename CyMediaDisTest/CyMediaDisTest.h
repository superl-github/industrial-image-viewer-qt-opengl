#pragma once

#include "CyMediaTestCommon.h"
#include "common/Language.h"
#include "common/Log.h"
#include "DisplayTypes.h"
#include "Render/CyMediaDisView.h"
#include "Annotation/AnnotationManager.h"
#include "Annotation/AnnotationTool.h"
#include "Widgets/GrayStretch.h"
#include "Widgets/GrayMeasurement.h"
#include "CyTestFramePipeline.h"
#include "Dialogs/RawInfoDialog.h"
#include "Dialogs/LicenseW.h"
#include "Parse/ImageParse.h"
#include "Parse/VideoParse.h"
#include "Parse/FileFunc.h"
#include "Window/CyWindowChrome.h"
#include "cyplayslider.h"
#include "CyPixelFormat.h"

#include <QApplication>
#include <QWidget>
#include <QStatusBar>
#include <QMenuBar>
#include <QThread>
#include <QElapsedTimer>
#include <QLabel>
#include <QDragEnterEvent>
#include <QmimeData>
#include <QSettings>
#include <QSPinBox>
#include <QMetaObject>
#include <QPoint>
#include <QPainterPath>
#include <QTranslator>
#include <QUuid>

#include <atomic>
#include <vector>

class CyMediaDisTest : public QWidget {
    Q_OBJECT

public:
    CyMediaDisTest(QWidget *parent = nullptr);
    ~CyMediaDisTest();

signals:
    void upPlaySlider(int num, bool isFinish);

public:
    QString geyBayerMethodStr(CyMedia::DemosaicingMethod methord);
    QString geyYUVMethodStr(CyMedia::YUVTransMethod methord);
    QString genDrawItemTypeStr(CyMediaAnnotation::Type type);

    void openFile(QString filePath);

    static void rePlayImageCallBack(const CyMedia::ImageShowInfo& info, const uint8_t* data, int nCount, void* userData);
    static void cyMediaLogCallBack(CyMedia::LogLevel level, const std::string_view& msg, void* puser);
    static uint8_t calcValueFigures(quint32 value);

private:
    void initGUI();
    void initStatus();
    void initMenu();
    void initContexMenu();
    void flushTranslate();
    void initcap();

    //Menu
    void on_act_file_open();
    void on_act_image_save();
    void on_act_video_rec_start();
    void on_act_video_rec_pause();
    void on_act_video_rec_stop();

    void on_act_acq_img_type(QAction* act);
    void on_act_acq_color_type(QAction* act);
    void on_act_acq_bit_type(QAction* act);
    void on_act_acq_analog();
    void on_act_acq_stop();

    void on_act_clear_image();
    void on_act_view_colormap_type(QAction* act);
    void on_act_view_bayer_rebuild_type(QAction* act);
    void on_act_view_yuv_rebuild_type(QAction* act);
    void on_act_gray_stretch(bool checked);
    void on_act_tool_item_drawMode(QAction* act);

    void on_act_grayscale_measure();

    void on_act_language(QAction* act);
    void on_act_about();
    void on_act_qt();

    void on_status_timerout();

    //replay
    bool CYCam_FormatTrans(CY_PIXEL_FORMAT SDKFormat, CyMedia::ePixType* CyDisFormat, uint8_t* nBit);
    void closeReplay();
    void upPlayFrame(const CyMedia::ImageShowInfo& info, const uint8_t* p_data, int nCount);
    void onPlayBtnClick();
    void setPause(bool pause);
    void onPlaySliderMoved(int num);
    void onPlaySliderDraged(int value);
    void onPlaySliderReleased(void);
    void onUplaySlider(int num, bool isFinish);
    void onReplayFPSChanged(int value);

private:
    void onFileOpen(QString filepath);
    void onOpenRawFile(QString filePath);
    CyMedia::ParseResult onOpenVideo(QString filepath, bool format);
    void onViewUpPosPix(qint32 x, qint32 y, double r, double g, double b, bool signlR);
    void onImageSizeChanged(int32_t w, int32_t h, int bit);
    void onViewMousePos(int x, int y);
    void sampleCursorColor();

    /// 把当前选中的 ROI 序列化成面板快照（应用层统一的 ROI 数据源）。
    void pushRoi(const QUuid& id);
    /// 灰度测量面板显示/隐藏时的 ROI 恢复/移除（应用层决定，不碰绘制模式）。
    void restoreGrayTestRoi();

private:
    void dragEnterEvent(QDragEnterEvent* event)override;
    void dropEvent(QDropEvent* event)override;
    void urlsDropOpe(QList<QUrl> urls);

private:
    void thread_acquisition();

private:
    /// 采集线程的统一推帧入口：交给应用侧管线做 latest-wins 缓冲。
    void pushAcqFrame(const CyMedia::ImageShowInfo& info, const uint8_t* data, size_t len);

    /**
     * @brief 把 RGB888 测试图转换成菜单选择的像素格式/位深。
     * @param img    genAnalogImage() 生成的 RGB888 测试图。
     * @param format 目标像素格式（CyMedia::ePixType）。
     * @param bit    目标位深；YUV / MJPG / 打包 MONO 会按格式取固定值。
     * @param out    转换结果（复用调用方缓冲区）。
     * @param info   成功时写入宽、高、格式、位深与长度。
     * @return 支持并转换成功返回 true；未知格式返回 false。
     */
    bool convertTestImage(const QImage& img, CyMedia::ePixType format, uint8_t bit,
        std::vector<uint8_t>& out, CyMedia::ImageShowInfo& info);

    /// 同步“测试图像位深”菜单：固定位深格式自动选中实际值并禁用该菜单。
    void syncAcqBitMenu();

private:
    enum PlayingStatus { playing = 0, pause, finish, ending };

    QSettings* m_Setting;
    const QString m_app_name = QString("CyMediaTest");
    CyMedia::eLanguage m_language = CyMedia::ENGLISH;
    QTranslator* m_trans = nullptr;
    QAction* m_OldLangugeAct = nullptr;
    CyMediaDisView* m_view = nullptr;
    CyMediaAnnotation::Manager* m_items = nullptr;
    CyMediaAnnotation::Tool* m_tool = nullptr;
    CyMedia::Widgets::CyMediaDisGrayStretch* m_stretchPanel = nullptr;
    CyMedia::Widgets::CyMediaDisGrayTest* m_histPanel = nullptr;
    CyTestFramePipeline* m_pipeline = nullptr;
    CyMedia::GetRawInfoDialog* m_rawHeaderW = nullptr;
    CyMedia::CyMediaImageParse* m_image_func;

    //status
    QStatusBar* ui_statusBar = nullptr;
    QLabel* ui_ImageSizeLabel = nullptr;
    QLabel* ui_ImageSize_NameLabel = nullptr;
    QLabel* ui_PosColorLabel = nullptr;
    QLabel* ui_PosColor_NameLabel = nullptr;
    QLabel* ui_CapFpsLabel = nullptr;
    QLabel* ui_CapFps_NameLabel = nullptr;
    QLabel* ui_DisFpsLabel = nullptr;
    QLabel* ui_DisFps_NameLabel = nullptr;
    //Menu
    QMenuBar* ui_menu_bar = nullptr;
    //Menu/File
    QMenu* ui_menu_file = nullptr;
    QAction* ui_act_file_open = nullptr;
    QAction* ui_act_image_save = nullptr;
    QAction* ui_act_video_rec_start = nullptr;
    QAction* ui_act_video_rec_pause = nullptr;
    QAction* ui_act_video_rec_stot = nullptr;
    //Menu/capture
    QAction* ui_act_acq_analog = nullptr;
    QAction* ui_act_acq_stop = nullptr;
    QMenu* ui_menu_acqSet = nullptr;
    QMenu* ui_menu_acq = nullptr;
    QMenu* ui_menu_acq_img_type = nullptr;
    QVector<QAction*> ui_act_acq_img_type_list;
    QActionGroup* ui_act_group_acq_img_type = nullptr;
    QMenu* ui_menu_acq_color_type = nullptr;
    QVector<QAction*> ui_act_acq_color_type_list;
    QActionGroup* ui_act_group_acq_color_type = nullptr;
    QMenu* ui_menu_acq_bit_type = nullptr;
    QVector<QAction*> ui_act_acq_bit_type_list;
    QActionGroup* ui_act_group_acq_bit_type = nullptr;
    //Menu/image
    QMenu* ui_menu_image = nullptr;
    QAction* ui_act_zoomraw = nullptr;
    QAction* ui_act_zoomfit = nullptr;
    QAction* ui_act_clear_image = nullptr;
    QMenu* ui_menu_colormaping = nullptr;
    QVector<QAction*> ui_act_view_colomap_list;
    QActionGroup* ui_act_group_view_colomap = nullptr;
    QMenu* ui_menu_bayer_rebuild = nullptr;
    QVector<QAction*> ui_act_view_bayer_rebuild_list;
    QActionGroup* ui_act_group_view_bayer_rebuild = nullptr;
    QMenu* ui_menu_yuv_rebuild = nullptr;
    QVector<QAction*> ui_act_view_yuv_rebuild_list;
    QActionGroup* ui_act_group_view_yuv_rebuild = nullptr;
    QAction* ui_grayscaleStretchAct = nullptr;
    //Menu/Tool
    QMenu* ui_menu_tool = nullptr;
    QAction* ui_grayscaleMeasurementAct = nullptr;
    QMenu* ui_menu_Annotation = nullptr;
    QAction* ui_sigleTooItemAct = nullptr;
    QMenu* m_ToolDrawModeMenu = nullptr;
    QVector<QAction*> ui_act_tool_DrawMode_list;
    QActionGroup* ui_act_group_tool_DrawMode = nullptr;
    QAction* ui_clearDrawItemAct = nullptr;
    //Menu/About
    QMenu* ui_menu_help = nullptr;
    QMenu* ui_menu_language = nullptr;
    QActionGroup* ui_actGroup_language = nullptr;
    QAction* ChineseAct = nullptr;
    QAction* EnglishAct = nullptr;
    QAction* ui_act_about = nullptr;
    QAction* ui_act_qt = nullptr;

    //Dialog
    CyMedia::AboutQTDialog* m_AboutQtDialog = nullptr;

    //acquistion
    CyMediaTest::eAnalogImageType m_analog_img_type = CyMediaTest::AnalogImage_Tunnel;
    CyMedia::ImageShowInfo m_ImageInfo;
    int m_width_figure = 4;
    int m_height_figure = 4;
    int m_bit_figure = 3;
    bool m_bIsAcuistion = false;
    bool m_bStopView = false;
    QThread* m_AnalogAcquisitionThread = nullptr;
    double  m_CapFps = 0.0;

    CyMedia::ePixType m_test_format = CyMedia::FOURCC_NV12;
    uint8_t m_test_bit = 8;
    QThread* mUpImageThread = nullptr;
    bool mUpImageThreadFlag = false;

    QTimer* m_statusTimer = nullptr;

    //鼠标位置 / 颜色采样 / 当前 ROI
    QPoint m_mousePos{ -1, -1 };
    QTimer* m_colorTimer = nullptr;
    QUuid m_roiId;
    QMetaObject::Connection m_roiConn;
    QPainterPath m_restorePath;
    CyMediaAnnotation::Type m_restoreType = CyMediaAnnotation::Type::Invalid;

    //replay
    QWidget* m_replay_w = nullptr;
    QPushButton* ui_playBtn = nullptr;
    CyPlaySlider* ui_PlaySlider = nullptr;
    QLabel* m_playFPSLabel = nullptr;
    QSpinBox* m_playFps_box = nullptr;
    CyMediaDisTest::PlayingStatus m_playStatus = ending;
    bool m_bIsPlayFinish = false;
    bool m_bManualPause = false;
    bool m_bVideoFormat = false;
    bool m_bVideoIsRaw = false;
    CyMedia::VideoParser* m_videoParse = nullptr;
    CyMedia::VideoParseInfo m_VideoInfo;
};
