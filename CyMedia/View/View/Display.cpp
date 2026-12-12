#include "Display.h"

#include "common/CyMediaI18n.h"
#include "common/CyMediaLog.h"
#include "common/ResourceInit.h"
#include "Session/CyMediaDisSession.h"
#include "Render/CyDMediaDisScen.h"
#include "Render/CyMediaDisView.h"
#include "Render/CyMediaDisViewBckDraw.h"
#include "Ui/DisplayToolBar.h"
#include "Ui/ImageShowWindow.h"
#include "Widgets/GrayStretch.h"
#include "Widgets/GrayMeasurement.h"
#include "Dialogs/recordindicatordialog.h"

#include "Annotation/DrawItem.h"
#include "Annotation/DrawItemTool.h"
#include "Annotation/IItemProvider.h"

#include <QBoxLayout>
#include <QGridLayout>
#include <QMetaObject>
#include <QPointer>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QTimer>
#include <QVBoxLayout>

namespace CyMedia {

/**
    * @brief CyMediaDis 的 UI 外壳。
    *
    * @details
    *  - 帧服务、拉伸状态、面板喂养全部由基类 `CyMediaDisSession` 负责；
    *  - 本类只做"场景 + 视图 + 工具栏 + 标注交互 + 布局"的装配，
    *    并把公开 API 转发给会话；
    *  - 标注状态通过重写 `IItemProvider` 的两个查询交给灰度测量面板。
    */
class CyMediaDis::privateData : public CyMediaDisSession {
    Q_OBJECT

public:
    explicit privateData(CyMediaDis* parent = nullptr);
    ~privateData() override;

public:
    friend class CyMediaDis;

    //==================== CyDisDrawItem::IItemProvider ====================
    bool singleItemMode() const override;
    bool drawing() const override;

    void initGUI();

    CyDisDrawItem::ItemType drawMode();
    void setDrawMode(CyDisDrawItem::ItemType mode);

    /// 录像指示器；首次调用时按需创建内置实现。
    RecTimeItem* ensureRecTime();
    /// 换掉当前提示框（内部负责销毁上一个内置实例）。
    void setRecTimeItem(RecTimeItem* item);

protected:
    /// 灰度测量面板请求切换 ROI 形状/隐藏/恢复时，转给标注层。
    void onGrayTestDrawModeChange(int drawType, int emitType) override;

private:
    void initScene();
    void initToolBar();
    void initItem();
    void initLayout();

    void onAddItem(QUuid id);
    void onRemoveItem(QUuid id);
    /// 把当前要测量的 ROI 推给测量面板；item 为空表示改为统计整幅图像。
    void pushRoiConfig(CyDisDrawItem::BaseItem* item);
    void onLanguageChanged();

private:
    bool guiIsInit = false;

public:
    //===== UI / Item =====
    QColor mThemeColor = QColor(0x2a, 0xa3, 0xc6);
    CyMediaDis* m_parent = nullptr;
    CyMediaDisView* m_view = nullptr;
    CyDMediaDisScen* scene = nullptr;
    CyDisDrawItem::ItemManager* drawmanager = nullptr;
    CyDisDrawItem::DrawItemTool* drawingTool = nullptr;

    // 测量目标由本层决定：当前 ROI 的 id、几何变化监听、隐藏时用于恢复的路径
    QUuid mRoiId;
    QMetaObject::Connection mRoiConn;
    QPainterPath mRoiRestorePath;

    //===== UI / Tool =====
    const QString m_IconPathPrefixStr;
    DisplayToolBar* toolWidget = nullptr;

    RecTimeItem* m_RetimeItem = nullptr;   // 当前提示框：内置默认实现或调用方注入
    bool m_RetimeOwned = false;            // true = 由本类创建，替换时需要销毁
    QFont m_recTimeFont;                   // setRecTimeFont() 传入的字体
    bool m_recTimeFontCustom = false;      // 是否自定义过字体

    bool toolBarColorExplicit = false;     // 调用方是否单独指定过工具栏背景色
    QGridLayout* rootLayout = nullptr;     // [工具栏][视图] 的容器布局，方向随工具栏排布切换

    /// 按工具栏当前排布方向重排 [工具栏][视图]（顶部水平 / 右侧竖直）。
    void applyToolBarPlacement();
};

QWidget* CyMediaDis::imgShow(CyMedia::ImageShowInfo info, void* data, const QString& title /*= {}*/, QWidget* parent /*= nullptr*/) {
    auto* w = new CyMedia::ImageShowWindow(parent);
    w->upImageData(info, data);
    w->setWindowTitle(title);
    return w;
}

CyMediaDis::CyMediaDis(QWidget* parent /* = nullptr */)
    : QFrame(parent)
    , d(new CyMediaDis::privateData(this)) {
    CyMedia::ensureResources();
    d->initGUI();
    setDrawMode(CyDisDrawItem::Invalid);
    setThemeColor(d->mThemeColor);
    setContentsMargins(0, 0, 0, 0);
    setMouseTracking(true);

    // 元类型注册已下移到 CyMediaDisSession::initSession()，独立装配会话时同样生效。
}

CyMediaDis::~CyMediaDis() {
    if (d) {
        delete d;
        d = nullptr;
    }
}

bool CyMediaDis::supportsOpenGL(int& mainV, int& subV) {
    mainV = 0;
    subV = 0;

    QOpenGLContext ctx;
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    ctx.setFormat(fmt);

    QOffscreenSurface surface;
    surface.create();
    if (!surface.isValid()) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] OpenGL probe failed: offscreen surface creation failed");
        return false;
    }
    if (!ctx.create()) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] OpenGL probe failed: context creation failed");
        return false;
    }
    if (!ctx.makeCurrent(&surface)) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] OpenGL probe failed: makeCurrent failed");
        return false;
    }

    auto ver = ctx.format();
    mainV = ver.majorVersion();
    subV = ver.minorVersion();
    ctx.doneCurrent();
    CyMediaLog::instance().log_printf_Debug(
        "[Display] OpenGL %d.%d detected", mainV, subV);
    return true;
}

bool CyMediaDis::supportsOpenGLForCyMedia() {
    int mainV = 0, subV = 0;
    if (!supportsOpenGL(mainV, subV)) return false;
    const bool ok = (mainV > 3) || (mainV == 3 && subV >= 3);
    if (!ok) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] OpenGL %d.%d is below the required 3.3", mainV, subV);
    }
    return ok;
}

QString CyMediaDis::pixelFormatStr(CyMedia::ePixType format) {
    switch (format) {
        case CyMedia::MONO: return QString("MONO");
        case CyMedia::MONO10P: return QString("MONO10P");
        case CyMedia::MONO10P_GVSP: return QString("MONO10P_GVSP");
        case CyMedia::MONO12P: return QString("MONO12P");
        case CyMedia::MONO12P_GVSP: return QString("MONO12P_GVSP");
        case CyMedia::MONO_OVERSIZE: return QString("CMONO_OVERSIZE");
        case CyMedia::RGB: return QString("RGB");
        case CyMedia::RGBA: return QString("RGBA");
        case CyMedia::BGR: return QString("BGR");
        case CyMedia::BAYERGR: return QString("BAYER GRBG");
        case CyMedia::BAYERBG: return QString("BAYER BGGR");
        case CyMedia::BAYERGB: return QString("BAYER GBRG");
        case CyMedia::BAYERRG: return QString("BAYER RGGB");
        case CyMedia::FOURCC_YUY2: return QString("YUYV422");
        case CyMedia::FOURCC_YVYU: return QString("YVYU422");
        case CyMedia::FOURCC_I422: return QString("YUV422P");
        case CyMedia::FOURCC_YV16: return QString("YVU422P");
        case CyMedia::FOURCC_I420: return QString("YUV420P");
        case CyMedia::FOURCC_YV12: return QString("YVU420P");
        case CyMedia::FOURCC_NV12: return QString("YUV420SP");
        case CyMedia::FOURCC_NV21: return QString("YVU420SP");
        case CyMedia::MJPG: return QString("JPG");
        default: return QString("UNKNOW");
    }
}

CyMedia::eLanguage CyMediaDis::currentLanguage() const {
    return CyMediaI18n::instance()->language();
}

bool CyMediaDis::setLanguage(CyMedia::eLanguage lang) {
    const bool ok = CyMediaI18n::instance()->setLanguage(lang);
    if (ok) {
        CyMediaLog::instance().log_printf_Info(
            "[Display] language set to %d", int(lang));
        d->toolWidget->flushTrans();
    }
    return ok;
}

void CyMediaDis::setLogLevel(CyMedia::LogLevel level) {
    CyMediaLog::instance().setLevel(level);
    CyMediaLog::instance().log_printf_Info(
        "[Display] log level set to %d", int(level));
}

void CyMediaDis::setLogCallback(CyMedia::LogCallback cb, void* pUser /*= nullptr*/) {
    CyMediaLog::instance().setLogCallback(cb, pUser);
    CyMediaLog::instance().log_printf_Info(
        "[Display] log callback registered (user=%p)", pUser);
}

void CyMediaDis::setSceneAcceptDrop(bool accept) {
    d->scene->setAcceptDrops(accept);
    CyMediaLog::instance().log_printf_Debug(
        "[Display] scene drop %s", accept ? "enabled" : "disabled");
}

//========================================================================================
// 帧服务：转发给 CyMediaDisSession
//========================================================================================

void CyMediaDis::setImageStackNum(uint32_t num) {
    d->setImageStackNum(num);
}

bool CyMediaDis::upImageData(const CyMedia::ImageShowInfo& info, void* data, bool force /*= false*/) {
    return d->upImageData(info, data, force);
}

bool CyMediaDis::upImageFrame(const CyMedia::ImageShowInfo& info,
                              std::shared_ptr<const CyMedia::FrameBuffer> frame,
                              bool force /*= false*/) {
    return d->upImageFrame(info, std::move(frame), force);
}

void CyMediaDis::registerImageCallBack(CyMedia::ImageFrameCallback func, void* pUser) {
    d->registerImageCallBack(func, pUser);
}

void CyMediaDis::setExternalSource(bool enable) {
    d->setExternalSource(enable);
}

bool CyMediaDis::isExternalSource() const {
    return d && d->isExternalSource();
}

bool CyMediaDis::isRendererReady() const {
    return d && d->isRendererReady();
}

void CyMediaDis::releaseUploadContext() {
    if (d) d->releaseUploadContext();
}

void CyMediaDis::setInteractionEnabled(bool enable) {
    if (d) d->setInteractionEnabled(enable);
}

bool CyMediaDis::isInteractionEnabled() const {
    return d && d->isInteractionEnabled();
}

bool CyMediaDis::hasImage(void) const {
    return d && d->hasImage();
}

void CyMediaDis::clearImage(void) {
    if (d) d->clearImage();
}

void CyMediaDis::setFrameCache(bool enable) {
    d->setFrameCache(enable);
}

bool CyMediaDis::isFrameCacheEnabled() {
    return d->isFrameCacheEnabled();
}

CyMedia::ImageShowInfo CyMediaDis::imageInfoCopy() const {
    return d ? d->imageInfoCopy() : CyMedia::ImageShowInfo();
}

double CyMediaDis::displayFps(void) const {
    return d ? d->displayFps() : 0.0;
}

double CyMediaDis::dataFps() const {
    return d ? d->dataFps() : 0.0;
}

bool CyMediaDis::isDataSlow() const {
    return d && d->isDataSlow();
}

//========================================================================================
// 显示效果
//========================================================================================

CyMedia::StretchType CyMediaDis::stretchType() {
    return d->stretchType();
}

void CyMediaDis::setStretchType(CyMedia::StretchType type) {
    d->setStretchType(type);
}

void CyMediaDis::setStretchPara(uint32_t start /*= 0*/, uint32_t end /*= 0*/) {
    d->setStretchPara(start, end);
}

CyMedia::StretchRange CyMediaDis::stretchRange() {
    return d->stretchRange();
}

bool CyMediaDis::isStretchEnabled() {
    return d->isStretchEnabled();
}

CyMedia::DemosaicingMethod CyMediaDis::Demosaic() {
    return d->Demosaic();
}

void CyMediaDis::setDemosaic(CyMedia::DemosaicingMethod method) {
    d->setDemosaic(method);
}

CyMedia::YUVTransMethod CyMediaDis::YUVMethod() {
    return d->YUVMethod();
}

void CyMediaDis::setYUVMethod(CyMedia::YUVTransMethod method) {
    d->setYUVMethod(method);
}

const QString CyMediaDis::colorMapPath() const {
    return d->view()->imageDraw()->colorMapPath();
}

const QString CyMediaDis::colorMapIconPath(int index) const {
    return d->view()->imageDraw()->colorMapIconPath(index);
}

const QString CyMediaDis::colorMapIconPath(const QString& name) const {
    return d->view()->imageDraw()->colorMapIconPath(name);
}

QStringList CyMediaDis::ColorMapList() const {
    return d->view()->imageDraw()->ColorMapList();
}

quint32 CyMediaDis::colorMapIndex() const {
    return d->view()->imageDraw()->colorMapIndex();
}

bool CyMediaDis::setColorMap(quint32 index) {
    CyMediaDisView* view = d->view();
    if (!view) return false;
    if (view->imageDraw()->colorMapIndex() == index) return true;
    const bool ok = view->imageDraw()->setColorMap(index);
    if (ok && d->isExternalSource()) {
        view->viewport()->update();
        return true;
    }
    if (!ok) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] setColorMap(index=%u) failed (%d map(s) available)",
            index, view->imageDraw()->ColorMapList().size());
        return false;
    }
    if (d->isDataSlow()) {
        QMetaObject::invokeMethod(view->viewport(), "update", Qt::QueuedConnection);
        if (auto* thumb = view->thumnailWidget()) {
            QMetaObject::invokeMethod(thumb, "update", Qt::QueuedConnection);
        }
    }
    return true;
}

bool CyMediaDis::setColorMap(const QString& mapName) {
    CyMediaDisView* view = d->view();
    if (!view) return false;
    if (view->imageDraw()->colorMapName() == mapName) return true;
    const bool ok = view->imageDraw()->setColorMap(mapName);
    if (ok && d->isExternalSource()) {
        view->viewport()->update();
        return true;
    }
    if (!ok) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] setColorMap(name=\"%s\") failed",
            mapName.toUtf8().constData());
        return false;
    }
    if (d->isDataSlow()) {
        QMetaObject::invokeMethod(view->viewport(), "update", Qt::QueuedConnection);
        if (auto* thumb = view->thumnailWidget()) {
            QMetaObject::invokeMethod(thumb, "update", Qt::QueuedConnection);
        }
    }
    return true;
}

//========================================================================================
// 视图操作（UI 线程）
//========================================================================================

void CyMediaDis::zoomIn() {
    d->view()->zoomIn();
}

void CyMediaDis::zoomOut() {
    d->view()->zoomOut();
}

void CyMediaDis::zoomAuto() {
    if (!hasImage()) return;
    if (d->isExternalSource() || d->isDataSlow()) {
        d->view()->zoomAuto();
    }
    else {
        QTimer::singleShot(0, d->view(), &CyMediaDisView::zoomAuto);
    }
}

void CyMediaDis::zoomRaw(bool reset) {
    if (!hasImage()) return;
    d->view()->zoomRaw(reset);
}

bool CyMediaDis::isMirrorHorizon() {
    return d->view()->isHoriMirror();
}

void CyMediaDis::mirrorHorizon(bool mirror) {
    if (d->view()->isHoriMirror() != mirror) d->view()->horiMirror();
}

bool CyMediaDis::isMirrorVertical() {
    return d->view()->isVerMirror();
}

void CyMediaDis::mirrorVertical(bool mirror) {
    if (d->view()->isVerMirror() != mirror) d->view()->verMirror();
}

CyDisDrawItem::ItemType CyMediaDis::drawMode() {
    return d->drawMode();
}

void CyMediaDis::setDrawMode(CyDisDrawItem::ItemType mode) {
    d->setDrawMode(mode);
}

void CyMediaDis::setThemeColor(const QColor color) {
    d->mThemeColor = color;
    d->setThemeColor(color);   // 会话负责已创建/之后创建的面板
    if (d->drawingTool) d->drawingTool->setThemeColor(color);
}

//========================================================================================
// 图形标注
//========================================================================================

CyDisDrawItem::AnnotationId CyMediaDis::addItem(CyDisDrawItem::ItemType itemType) {
    const QUuid id = d->drawmanager->addItemByType(itemType);
    if (id.isNull()) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] addItem failed: unsupported type %d", int(itemType));
    }
    return id;
}

CyDisDrawItem::AnnotationId CyMediaDis::addItem(CyDisDrawItem::ItemType itemType, const QPainterPath& path) {
    const QUuid id = d->drawmanager->addItemByTypeWidthPath(itemType, path);
    if (id.isNull()) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] addItem(path) failed: unsupported type %d or empty path", int(itemType));
    }
    return id;
}

void CyMediaDis::removeItem(CyDisDrawItem::AnnotationId id) {
    d->drawmanager->removeItem(id, true);
}

int CyMediaDis::itemCount() {
    return d->drawmanager->itemCount();
}

void CyMediaDis::setItemSelected(CyDisDrawItem::AnnotationId id) {
    auto* item = d->drawmanager->getItem(id);
    if (item) {
        item->setSelected(true);
    }
    else {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] select item failed: item %s not found",
            id.toString().toUtf8().constData());
    }
}

void CyMediaDis::clearItem() {
    d->drawmanager->clearAll();
}

void CyMediaDis::setItemLineWidth(qreal width) {
    if (d->drawmanager) d->drawmanager->setLineWidth(width);
}

qreal CyMediaDis::itemLineWidth() const {
    return (d && d->drawmanager) ? d->drawmanager->lineWidth() : 1.0;
}

//========================================================================================
// 标注访问（2.1 新增）
//========================================================================================

CyDisDrawItem::ItemManager* CyMediaDis::itemManager() const {
    return d ? d->drawmanager : nullptr;
}

CyDisDrawItem::BaseItem* CyMediaDis::itemAt(QUuid id) const {
    return (d && d->drawmanager) ? d->drawmanager->getItem(id) : nullptr;
}

bool CyMediaDis::isSingleItemMode() {
    return d->drawingTool->replaceMode();
}

void CyMediaDis::setSingleItemMode(bool flag) {
    CyMediaLog::instance().log_printf_Debug(
        "[Display] single item mode %s", flag ? "enabled" : "disabled");
    d->drawingTool->setReplaceMode(flag);
}

CyDisDrawItem::AnnotationId CyMediaDis::getLastItem() {
    return d->drawmanager->getLastItem();
}

bool CyMediaDis::isDrawing() {
    return d->drawingTool && d->drawingTool->isDrawing();
}

//========================================================================================
// 工具栏 / 缩略图 / 滚动条
//========================================================================================

bool CyMediaDis::toolBarVisible(void) {
    return d->toolWidget->isVisible();
}

void CyMediaDis::setToolBarVisible(bool show) {
    d->toolWidget->setVisible(show);
}

QWidget* CyMediaDis::toolBar() const {
    return d ? d->toolWidget : nullptr;
}

void CyMediaDis::setToolBarPlacement(DisplayToolBar::Placement placement) {
    if (!d->toolWidget) return;
    d->toolWidget->setPlacement(placement);
    d->applyToolBarPlacement();
}

DisplayToolBar::Placement CyMediaDis::toolBarPlacement() const {
    return d->toolWidget ? d->toolWidget->placement() : DisplayToolBar::TopHorizontal;
}

void CyMediaDis::setToolBarBackgroundColor(const QColor& color) {
    if (!d->toolWidget) return;
    d->toolBarColorExplicit = true;   // 显式指定后就不再跟随图像区背景
    d->toolWidget->setBackgroundColor(color);
}

void CyMediaDis::setToolBarIconSize(int size) {
    if (d->toolWidget) d->toolWidget->setIconSize(size);
}

void CyMediaDis::setToolBarIconProvider(DisplayToolBar::IconProvider* provider) {
    if (d->toolWidget) d->toolWidget->setIconProvider(provider);
}

void CyMediaDis::setViewBackgroundColor(const QColor& color) {
    if (!color.isValid()) return;

    // 图像区：视图重写了 drawBackground，底色必须设在视图这一层
    if (d->m_view) d->m_view->setBackgroundColor(color);
    if (d->scene) d->scene->setBackgroundBrush(QBrush(color, Qt::SolidPattern));

    // 没单独给工具栏指定颜色时让它一起跟随：工具栏与图像区同色才像一体的
    if (d->toolWidget && !d->toolBarColorExplicit) {
        d->toolWidget->setBackgroundColor(color);
    }
}

bool CyMediaDis::zoomScrollBarVisible(void) {
    return d->zoomScrollBarVisible();
}

void CyMediaDis::setZoomScrollBarVisible(bool show) {
    d->setZoomScrollBarVisible(show);
}

bool CyMediaDis::thumbnailEnable() {
    return d->thumbnailEnable();
}

void CyMediaDis::setThumbnailEnable(bool enable) {
    d->setThumbnailEnable(enable);
}

bool CyMediaDis::thumbnailAutoEnable() {
    return d->thumbnailAutoEnable();
}

void CyMediaDis::setThumbnailAutoEnable(bool enable) {
    d->setThumbnailAutoEnable(enable);
}

QSize CyMediaDis::thumbnailAutoEnableSize() {
    return d->thumbnailAutoEnableSize();
}

void CyMediaDis::setThumbnailAutoEnableSize(const QSize size) {
    d->setThumbnailAutoEnableSize(size);
}

//========================================================================================
// 录像计时器（纯 UI，按需创建）
//========================================================================================

bool CyMediaDis::recTimeVisible() {
    return d->m_RetimeItem && d->m_RetimeItem->isVisible();
}

void CyMediaDis::setRecTimeVisible(bool visi) {
    if (!visi) {
        if (d->m_RetimeItem) d->m_RetimeItem->setVisible(false);
        return;
    }
    auto* item = d->ensureRecTime();
    item->raise();
    item->move(20, d->toolWidget->height());
    item->setVisible(true);
}

bool CyMediaDis::isRecTimeLEDVisbible() {
    return d->m_RetimeItem && d->m_RetimeItem->isLedVisible();
}

void CyMediaDis::setRecTimeLEDVisible(bool visi) {
    d->ensureRecTime()->setLedVisible(visi);
}

void CyMediaDis::upRecTimeMsg(QString msg, bool blink /*= false*/) {
    d->ensureRecTime()->updateText(msg, blink);
}

void CyMediaDis::setRecTimeFont(const QFont& font) {
    // 只在用内置实现时生效；注入了自定义实例时字体由它自己决定。
    d->m_recTimeFont = font;
    d->m_recTimeFontCustom = true;
    if (auto* dialog = dynamic_cast<RecordIndicatorDialog*>(d->m_RetimeItem)) {
        dialog->setTextFont(font);
    }
}

void CyMediaDis::setRecTimeItem(RecTimeItem* item) {
    // 替换时保持原来的显示状态：录到一半换样式不会闪一下消失。
    const bool wasVisible = recTimeVisible();
    d->setRecTimeItem(item);
    if (wasVisible && item) setRecTimeVisible(true);
}

//========================================================================================
// 辅助面板（转发给会话；注入实例由调用方持有）
//========================================================================================

QWidget* CyMediaDis::stretchWidget() {
    return d->ensureStretchPanel();
}

void CyMediaDis::setStretchPanel(CyMediaDisGrayStretch* panel) {
    d->setStretchPanel(panel, false);
}

void CyMediaDis::setGrayStretchVisible(bool visible) {
    d->setStretchPanelVisible(visible);
}

QWidget* CyMediaDis::grayTestWidget() {
    return d->ensureGrayTestPanel();
}

void CyMediaDis::setGrayTestPanel(CyMediaDisGrayTest* panel) {
    d->setGrayTestPanel(panel, false);
}

void CyMediaDis::setGrayTestVisible(bool visible) {
    d->setGrayTestPanelVisible(visible);
}

//========================================================================================
// privateData
//========================================================================================

CyMediaDis::privateData::privateData(CyMediaDis* parent /*= nullptr*/)
    : CyMediaDisSession(parent)
    , m_parent(parent)
    , m_IconPathPrefixStr(":/resources/ICONS/") {
    setPanelParent(parent);

    // 会话信号 -> 门面信号（两者的槽都在 UI 线程）
    connect(this, &CyMediaDisSession::imageSizeChanged,
        parent, &CyMediaDis::imageSizeChanged);
    connect(this, &CyMediaDisSession::upPosPix,
        parent, &CyMediaDis::upPosPix);
    connect(this, &CyMediaDisSession::upPos,
        parent, &CyMediaDis::upPos);
    connect(this, &CyMediaDisSession::needUpImage,
        parent, &CyMediaDis::needUpImage);
    connect(this, &CyMediaDisSession::stretchChanged,
        parent, &CyMediaDis::stretchChanged);

    // 面板翻译由会话负责，这里只处理标注层。
    connect(CyMediaI18n::instance(), &CyMediaI18n::languageChanged,
        this, &privateData::onLanguageChanged);
}

CyMediaDis::privateData::~privateData() {
    CyMediaLog::instance().log_printf_Debug("[Display] destroying private data");

    // 先停管线：工作线程可能正在 onFrame() 里访问 view。
    stop();

    delete drawingTool;
    drawingTool = nullptr;
    delete drawmanager;
    drawmanager = nullptr;
    delete scene;
    scene = nullptr;
    delete m_view;
    m_view = nullptr;
}

void CyMediaDis::privateData::initGUI() {
    if (guiIsInit) return;
    guiIsInit = true;
    CyMediaLog::instance().log_printf_Debug("[Display] initializing GUI");

    initScene();
    initToolBar();
    initItem();
    initLayout();
    syncOptions();
}

void CyMediaDis::privateData::initScene() {
    scene = new CyDMediaDisScen(0, 0, 1000, 1000);
    scene->setItemIndexMethod(QGraphicsScene::NoIndex);

    connect(scene, &CyDMediaDisScen::mousePosChange,
        this, [this](int x, int y) {
        setMousePos(x, y);
        });

    connect(scene, &CyDMediaDisScen::urlsDrop,
        this, [this](QList<QUrl> urls) {
        m_parent->emit urlsDrop(urls);
        });

    m_view = new CyMediaDisView(m_parent);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
    m_view->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    m_view->setCyScene(scene);
    attachView(m_view);

    connect(m_view, &CyMediaDisView::onMousePress,
        m_parent, [this]() {
        m_parent->emit pressOnView();
        });
    connect(m_view, &CyMediaDisView::onMouseDoubleClick,
        m_parent, [this]() {
        m_parent->emit DoubleClickOnView();
        });
    connect(m_view, &CyMediaDisView::zoomValueChange,
        m_parent, &CyMediaDis::zoomValueChange);
}

void CyMediaDis::privateData::initToolBar() {
    toolWidget = new DisplayToolBar(m_IconPathPrefixStr, m_parent);
    connect(toolWidget, &DisplayToolBar::zoomInRequested, m_view, &CyMediaDisView::zoomIn);
    connect(toolWidget, &DisplayToolBar::zoomOutRequested, m_view, &CyMediaDisView::zoomOut);
    connect(toolWidget, &DisplayToolBar::zoomRawRequested, m_view, [this]() { m_view->zoomRaw(); });
    connect(toolWidget, &DisplayToolBar::zoomFitRequested, m_view, &CyMediaDisView::zoomAuto);
    connect(toolWidget, &DisplayToolBar::flipHorizontalRequested, m_view, &CyMediaDisView::horiMirror);
    connect(toolWidget, &DisplayToolBar::flipVerticalRequested, m_view, &CyMediaDisView::verMirror);
}

void CyMediaDis::privateData::initItem() {
    drawmanager = new CyDisDrawItem::ItemManager(scene, m_parent);
    connect(drawmanager, &CyDisDrawItem::ItemManager::itemAdded,
        this, &CyMediaDis::privateData::onAddItem);
    connect(drawmanager, &CyDisDrawItem::ItemManager::itemRemoved,
        this, &CyMediaDis::privateData::onRemoveItem);
    connect(drawmanager, &CyDisDrawItem::ItemManager::itemSelectionChanged,
        this, [this](QUuid id, bool selected) {
            if (selected) {
                // 多个 ROI 时，测量"当前选中"的那一个
                pushRoiConfig(drawmanager->getItem(id));
            }
            else if (id == mRoiId) {
                pushRoiConfig(nullptr);
            }
        });

    drawingTool = new CyDisDrawItem::DrawItemTool(drawmanager, m_view, m_parent);

    // 辅助面板与录像指示器不在这里创建：它们是可选的，见 ensure*()/attach*()。
}

void CyMediaDis::privateData::initLayout() {
    // 用网格布局而不是固定方向的盒布局：工具栏可以顶部水平、也可以右侧竖直，
    // 切换时只需要把两个控件重新放进不同的格子，不用销毁重建布局。
    rootLayout = new QGridLayout(m_parent);
    rootLayout->setSpacing(0);
    rootLayout->setContentsMargins(0, 0, 0, 0);

    applyToolBarPlacement();

    m_view->setVisible(true);
    toolWidget->setVisible(true);
}

void CyMediaDis::privateData::applyToolBarPlacement() {
    if (!rootLayout || !m_view || !toolWidget) return;

    rootLayout->removeWidget(m_view);
    rootLayout->removeWidget(toolWidget);

    // 先清掉上一次排布留下的伸展，避免切方向后尺寸分配错乱
    for (int i = 0; i < 2; ++i) {
        rootLayout->setRowStretch(i, 0);
        rootLayout->setColumnStretch(i, 0);
    }

    if (toolWidget->placement() == DisplayToolBar::TopHorizontal) {
        rootLayout->addWidget(toolWidget, 0, 0);
        rootLayout->addWidget(m_view, 1, 0);
        rootLayout->setRowStretch(1, 1);
        rootLayout->setColumnStretch(0, 1);
    }
    else {
        rootLayout->addWidget(m_view, 0, 0);
        rootLayout->addWidget(toolWidget, 0, 1);
        rootLayout->setRowStretch(0, 1);
        rootLayout->setColumnStretch(0, 1);
    }
}

//========================================================================================
// IItemProvider：把标注状态交给会话（灰度测量用）
//========================================================================================

bool CyMediaDis::privateData::singleItemMode() const {
    return drawingTool && drawingTool->replaceMode();
}

bool CyMediaDis::privateData::drawing() const {
    return drawingTool && drawingTool->isDrawing();
}

CyDisDrawItem::ItemType CyMediaDis::privateData::drawMode() {
    return drawingTool->draMode();
}

void CyMediaDis::privateData::setDrawMode(CyDisDrawItem::ItemType mode) {
    drawingTool->setDrawMode(mode);
    m_view->setDrawMode(mode != CyDisDrawItem::Invalid);
    m_parent->emit drawModeChange(mode);
}

void CyMediaDis::privateData::pushRoiConfig(CyDisDrawItem::BaseItem* item) {
    auto* panel = grayTestPanel();
    if (!panel) return;

    if (mRoiConn) {
        QObject::disconnect(mRoiConn);
        mRoiConn = QMetaObject::Connection();
    }

    if (!item) {
        // 没有 ROI（或 ROI 被删除/取消选中）：面板统计整幅图像
        mRoiId = QUuid();
        panel->clearRoiSnapshot();
        // 配置变了要主动要一帧：有流时下一帧会按新配置重算，停流/慢流时
        // 没有下一帧，面板就会停在上一个 ROI 的统计上。
        if (panel->isVisible()) onGrayToolNeedImage();
        return;
    }

    // 由本层把标注状态序列化成"测量配置"，面板不再自己查询标注层
    CyMediaRoiSnapshot cfg;
    cfg.type = item->itemType();
    cfg.point = item->pos();
    cfg.path = item->pathInScene();
    cfg.preview = item->isPreViewMode();
    panel->setRoiSnapshot(cfg);
    mRoiId = item->id();

    // 同 clear 分支：ROI 新增/选中/几何变化都可能发生在没有新帧的时候。
    if (panel->isVisible()) onGrayToolNeedImage();

    QPointer<CyDisDrawItem::BaseItem> guard(item);
    mRoiConn = connect(item, &CyDisDrawItem::BaseItem::geometryChanged, this, [this, guard]() {
        if (guard) pushRoiConfig(guard.data());
        });
}

void CyMediaDis::privateData::onAddItem(QUuid id) {
    auto* item = drawmanager->getItem(id);
    if (!item) {
        CyMediaLog::instance().log_printf_Warning(
            "[Display] itemAdded(%s) but lookup failed",
            id.toString().toUtf8().constData());
        return;
    }
    CyMediaLog::instance().log_printf_Debug(
        "[Display] item added: id=%s type=%d",
        id.toString().toUtf8().constData(), int(item->itemType()));
    // 外部决定测量目标：新画出的 ROI 默认成为当前测量对象
    pushRoiConfig(item);
}
void CyMediaDis::privateData::onRemoveItem(QUuid id) {
    CyMediaLog::instance().log_printf_Debug(
        "[Display] item removed: id=%s", id.toString().toUtf8().constData());
    if (id == mRoiId) {
        // 当前测量对象被删除：回到整幅图像统计
        pushRoiConfig(nullptr);
    }
}

void CyMediaDis::privateData::onLanguageChanged() {
    if (drawmanager) drawmanager->flushTrans();
}

void CyMediaDis::privateData::onGrayTestDrawModeChange(int drawType, int emitType) {
    setDrawMode(CyDisDrawItem::ItemType(drawType));

    if (!grayTestPanel()) return;
    if (!drawmanager) return;

    // 移除当前 ROI 前先记住它的路径，用于面板重新显示时恢复
    auto rememberThenRemove = [this]() {
        if (mRoiId.isNull()) return;
        if (auto* item = drawmanager->getItem(mRoiId)) {
            mRoiRestorePath = item->pathInScene();
        }
        drawmanager->removeItem(mRoiId);
    };

    if (drawType == CyDisDrawItem::ItemType::Invalid) {
        rememberThenRemove();
    }
    switch (CyMediaDisGrayTest::testModeChangeType(emitType)) {
        case CyMediaDisGrayTest::ModeChange_normal: onGrayToolNeedImage(); break;
        case CyMediaDisGrayTest::ModeChange_hide:
            rememberThenRemove();
            break;
        case CyMediaDisGrayTest::QPainterPath_show: {
            if (mRoiRestorePath.elementCount()) {
                drawmanager->addItemByTypeWidthPath(
                    CyDisDrawItem::ItemType(drawType), mRoiRestorePath);
            }
        }break;
    }
}

RecTimeItem* CyMediaDis::privateData::ensureRecTime() {
    if (m_RetimeItem) return m_RetimeItem;

    // 没注入就用内置默认实现：透黑圆角卡片 + 状态点 + 文本
    auto* dialog = new RecordIndicatorDialog(QString(), m_parent);
    dialog->setBackgroundColor(QColor(0, 0, 0, 80));
    if (m_recTimeFontCustom) dialog->setTextFont(m_recTimeFont);
    dialog->setVisible(false);

    m_RetimeItem = dialog;
    m_RetimeOwned = true;
    return m_RetimeItem;
}

void CyMediaDis::privateData::setRecTimeItem(RecTimeItem* item) {
    if (m_RetimeItem == item) return;

    if (m_RetimeItem && m_RetimeOwned) {
        // 内置实例由本类负责收尾；延迟删除，避免在它自己的事件里析构
        m_RetimeItem->setVisible(false);
        m_RetimeItem->deleteLater();
    }

    m_RetimeItem = item;
    m_RetimeOwned = false;   // 注入实例的所有权归调用方，这里不 delete

    if (m_RetimeItem) {
        m_RetimeItem->setVisible(false);
        if (m_recTimeFontCustom) m_RetimeItem->setTextFont(m_recTimeFont);
    }
}

}

#include "Display.moc"
