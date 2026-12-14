
#include "CyMediaDisView.h"
#include "Calculate/Calculate.h"
#include "common/CyMediaLog.h"
#include "common/CyMediaI18n.h"
#include "common/ResourceInit.h"
#include "CyDMediaDisScen.h"
#include "CyMediaDisImagePresenter.h"
#include "CyMediaDisViewBckDraw.h"
#include "CyMediaDisViewThumbnail.h"

#include <QGraphicsScene.h>
#include <QApplication>
#include <QScrollBar>
#include <QTimer>
#include <QOpenGLWidget>
#include <QOpenGLContext>
#include <QOffscreenSurface>
#include <QSurfaceFormat>
#include <QGraphicsItem>
#include <QElapsedTimer>
#include <QThread>
#include <QMessageBox>

static const double THUMBNAIL_RATIO = 0.30;     // 占主视图宽高的比例

class CyMediaDisView::MyViewPrivateData {
public:
    CyMediaDisView* pView = nullptr;
    bool m_GLIsInit = false;
    //Zoom
    float scaleFactor = 1.2;            ///< 当前缩放因子
    float xZoomValue = 1.0;             ///< 当前图像宽缩放倍率
    float yZoomValue = 1.0;             ///< 当前图像高缩放倍率
    float maxZoomValue = 256.0;         ///< 最大放大倍数

    //rotate
    double rotateAngle = 0.0;            ///< 当前旋转角度

    //mirror
    bool hIsMirror = false;
    bool vIsMirror = false;

    QPointF posAnchor;                        // 当前鼠标在View中的位置，用来在mouseMove事件中计算偏移
    bool spaceIsPrese = false;
    bool haveTools = false;
    bool drawMode = false;

    bool mThumbnailEnable = true;
    /// 跟窗适应：zoomAuto 开启，显式缩放/1:1 关闭；resizeEvent 据此重新 fit。
    bool m_isFitFollowing = false;
public:
    void zoom(double zoomValue);

    void updateThumbnail();
    bool shouldShowThumbnail() const;
    void onViewRectChanged(const QRectF& rect);
    void upThumbanilSize();
    void upThumbanilPosition();
};

void CyMediaDisView::MyViewPrivateData::zoom(double zoomValue) {
    //避免像素点的杂色
    /*if (zoomValue > 10.0)
        zoomValue = int(zoomValue) / 2 * 2;*/
    zoomValue = (int(zoomValue * 1000) / 2 * 2) / 1000.0;
    if (zoomValue > 25.0)
        zoomValue = int(zoomValue);
    // 缩放到 0 会让变换矩阵奇异，并且后面 zoomValue / xZoomValue 除零得到 inf/NaN
    // （超宽图自适应时 viewport/图像宽度 会落到 0.001 以下）。
    if (zoomValue < 1e-4)
        zoomValue = 1e-4;
    if (xZoomValue <= 0.0f)
        xZoomValue = 1.0f;
    if (xZoomValue == zoomValue) return;
    QTransform transform(pView->transform());
    transform.scale(zoomValue / xZoomValue, zoomValue / xZoomValue);
    pView->setTransform(transform);
    CyMediaLog::instance().log_printf_Trace(
        "[View] zoom: %.3f -> %.3f", xZoomValue, zoomValue);
    xZoomValue = zoomValue;
    yZoomValue = zoomValue;
    pView->emit zoomValueChange(xZoomValue);
    updateThumbnail();
    //setupMatrix();
}

void CyMediaDisView::MyViewPrivateData::updateThumbnail() {
    if (!pView->m_Thumbnail || !pView->scene()) {
        return;
    }

    // 检查是否需要显示缩略图
    if (!shouldShowThumbnail()) {
        pView->m_Thumbnail->hide();
        return;
    }

    QRectF sceneRect = pView->scene()->sceneRect();
    if (sceneRect.isEmpty()) return;

    // 获取当前视口在场景中的矩形（世界坐标）
    QPointF topLeft = pView->mapToScene(0, 0);
    QPointF bottomRight = pView->mapToScene(pView->viewport()->width(), pView->viewport()->height());
    //QRectF viewSceneRect(topLeft, bottomRight);
    QRectF viewSceneRect = pView->mapToScene(pView->viewport()->rect()).boundingRect();

    // 获取缩略图实际尺寸
    QSize thumbSize = pView->m_Thumbnail->size();
    // 直接计算实际坐标，避免百分比转换的精度问题
    double x = (viewSceneRect.x() - sceneRect.x()) / sceneRect.width() * thumbSize.width();
    double y = (viewSceneRect.y() - sceneRect.y()) / sceneRect.height() * thumbSize.height();
    double w = viewSceneRect.width() / sceneRect.width() * thumbSize.width();
    double h = viewSceneRect.height() / sceneRect.height() * thumbSize.height();
    // 精确的边界限制
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > thumbSize.width()) {
        w = thumbSize.width() - x;
    }
    if (y + h > thumbSize.height()) {
        h = thumbSize.height() - y;
    }
    // 确保宽度和高度为正数
    w = qMax(w, 0.0);
    h = qMax(h, 0.0);

    QRectF thumbnailViewRect(x, y, w, h);
    pView->m_Thumbnail->setViewRect(thumbnailViewRect);
    upThumbanilPosition();
    pView->m_Thumbnail->show();
    pView->m_Thumbnail->raise();
    pView->m_Thumbnail->update();
}

bool CyMediaDisView::MyViewPrivateData::shouldShowThumbnail() const {
    if (!pView->scene() || !pView->m_backDraw->haveImage() || false == mThumbnailEnable) {
        return false;
    }

    // 检查是否场景放大后超过视图窗口
    return (pView->scene()->sceneRect().width() * xZoomValue  > pView->viewport()->width() ||
            pView->scene()->sceneRect().height() * xZoomValue > pView->viewport()->height());
}

void CyMediaDisView::MyViewPrivateData::onViewRectChanged(const QRectF& rect) {
    // 计算场景中的位置
    QRectF sceneRect = pView->scene()->sceneRect();
    QPointF topLeft = QPointF(rect.x() * sceneRect.width() / 100,
        rect.y() * sceneRect.height() / 100);

    // 转换为视图坐标
    QPointF viewPos = pView->mapFromScene(topLeft.x(), topLeft.y());

    // 设置视图位置
    pView->centerOn(viewPos);
}

void CyMediaDisView::MyViewPrivateData::upThumbanilPosition() {
    static int margin = 10;
    pView->m_Thumbnail->move(pView->width() - pView->m_Thumbnail->width() - margin,
        pView->height() - pView->m_Thumbnail->height() - margin);
}

void CyMediaDisView::MyViewPrivateData::upThumbanilSize() {
    //预期大小
    float w = pView->viewport()->width() * THUMBNAIL_RATIO;
    float h = pView->viewport()->height() * THUMBNAIL_RATIO;
    //图像大小
    auto imageSize = pView->sceneRect().size();
    //放大倍数
    float wRadio = w * 1.0 / imageSize.width();
    float hRadio = h * 1.0 / imageSize.height();
    if (wRadio < hRadio) {
        if (w < 100.0) {
            w = 100.0;
            wRadio = w * 1.0 / imageSize.width();
        }
        h = imageSize.height() * wRadio;
    }
    else {
        if (h < 100.0) {
            h = 100.0;
            hRadio = h * 1.0 / imageSize.height();
        }
        w = imageSize.width() * hRadio;
    }
    QSize setSize(w + 0.5, h + 0.5);
    if (setSize != pView->m_Thumbnail->size()) pView->m_Thumbnail->setThumbnailSize(setSize);
}

CyMediaDisView::CyMediaDisView(QWidget* parent /*= nullptr*/)
    :QGraphicsView(parent) {
    d = new MyViewPrivateData;
    d->pView = this;
    CyMediaLog::instance().log_printf_Debug(
        "[View] created (parent=%p)", parent);

    // 静态链接时 GLSL/图标/翻译由 qrc 提供，必须在第一次 initgl 之前注册。
    CyMedia::ensureResources();
    CyMediaI18n::instance()->setTranslatorPath(":/resources/translate/");

    //setAttribute(Qt::WA_TranslucentBackground);
    setFrameShape(QFrame::NoFrame);
    setMouseTracking(true);
    setAcceptDrops(true);
    setRenderHints(QPainter::Antialiasing);
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, &CyMediaDisView::onScrollValueChanged);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, &CyMediaDisView::onScrollValueChanged);

    m_backDraw = new CyMediaDisViewBckDraw(this);

    // 默认内置场景：调用方只 new View 就能接标注/鼠标坐标/拖放；
    // 需要自定义场景时仍可 setCyScene()，但内置场景会被销毁。
    m_ownedScene = new CyDMediaDisScen(0, 0, 1000, 1000, this);
    setCyScene(m_ownedScene);

    m_presenter = new CyMediaDisImagePresenter(this, this);
    connect(m_presenter, &CyMediaDisImagePresenter::imageSizeChanged,
        this, &CyMediaDisView::imageSizeChanged);
    connect(m_presenter, &CyMediaDisImagePresenter::stretchChanged,
        this, &CyMediaDisView::stretchChanged);

    // 初始化缩略图窗口
    //m_Thumbnail = new CyMediaDisViewThumbnail(this, this);
    ////m_Thumbnail->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
    //m_Thumbnail->setAttribute(Qt::WA_TranslucentBackground);
    //d->updateThumbnail();
    //d->upThumbanilPosition();
    //m_Thumbnail->hide();

    //指定opengl版本
    QOpenGLWidget* OpenGlwidget = new QOpenGLWidget();
    OpenGlwidget->setUpdateBehavior(QOpenGLWidget::PartialUpdate);
    OpenGlwidget->setMouseTracking(true);
    QSurfaceFormat fmt = OpenGlwidget->format();
    fmt.setAlphaBufferSize(8);
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    OpenGlwidget->setFormat(fmt);
    setViewport(OpenGlwidget);
}

CyMediaDisView::~CyMediaDisView() {
    CyMediaLog::instance().log_printf_Debug(
        "[View] destroying");

    // 先停图像输入：presenter 可能持有共享上传上下文与排队中的 UI 通知。
    delete m_presenter;
    m_presenter = nullptr;

    if (m_Thumbnail) {
        m_Thumbnail->setParent(nullptr);
        delete m_Thumbnail;
        m_Thumbnail = nullptr;
    }

    if (m_ownedScene) {
        auto* scene = m_ownedScene;
        m_ownedScene = nullptr;
        setScene(nullptr);
        delete scene;
    }

    if (d) {
        m_backDraw->clearBackGround();
        delete m_backDraw;
        m_backDraw = nullptr;
        delete d;
        d = nullptr;
    }
}

void CyMediaDisView::setCyScene(QGraphicsScene* scene) {
    if (!scene) {
        CyMediaLog::instance().log_printf_Error(
            "[View] setCyScene called with null scene");
        return;
    }

    // 换场景：内置场景由本类持有，直接销毁；外部场景不接管生命周期。
    if (m_ownedScene && m_ownedScene != scene) {
        auto* old = m_ownedScene;
        m_ownedScene = nullptr;
        disconnect(old, nullptr, this, nullptr);
        setScene(nullptr);
        delete old;
    }

    this->setScene(scene);
    scene->setBackgroundBrush(QBrush(Qt::black, Qt::SolidPattern));

    // 内置场景类型才有鼠标坐标/拖放信号；自定义 QGraphicsScene 不保证。
    if (auto* cyScene = qobject_cast<CyDMediaDisScen*>(scene)) {
        connect(cyScene, &CyDMediaDisScen::mousePosChange,
            this, &CyMediaDisView::mousePosChange, Qt::UniqueConnection);
        connect(cyScene, &CyDMediaDisScen::urlsDrop,
            this, &CyMediaDisView::urlsDrop, Qt::UniqueConnection);
    }
    CyMediaLog::instance().log_printf_Debug(
        "[View] scene attached: %p", scene);
}

void CyMediaDisView::setSceneAcceptDrop(bool accept) {
    if (auto* cyScene = qobject_cast<CyDMediaDisScen*>(scene())) {
        cyScene->setAcceptDrops(accept);
        return;
    }
    CyMediaLog::instance().log_printf_Warning(
        "[View] setSceneAcceptDrop ignored: current scene is not CyDMediaDisScen");
}

void CyMediaDisView::sceneRectUp(const QRectF& rect) {
    if (rect.isEmpty() || rect.width() <= 0 || rect.height() <= 0) {
        CyMediaLog::instance().log_printf_Warning(
            "[View] invalid scene rect ignored: %fx%f", rect.width(), rect.height());
        return;
    }
    setSceneRect(rect);
    d->upThumbanilSize();
    d->updateThumbnail();
}

void CyMediaDisView::setViewFromThumbnailPos(double xRatio, double yRatio) {
    if (!scene()) return;
    QRectF sceneRect = scene()->sceneRect();
    if (sceneRect.isEmpty()) return;
    double targetX = sceneRect.x() + xRatio * sceneRect.width();
    double targetY = sceneRect.y() + yRatio * sceneRect.height();
    setViewTopLeft(QPointF(targetX, targetY));
}

float CyMediaDisView::zoomValue(void) {
    return d->xZoomValue;
}

void CyMediaDisView::zoomIn(void) {
    if (!this->scene() || !m_backDraw->haveImage()) {
        CyMediaLog::instance().log_printf_Debug(
            "[View] zoomIn ignored: no scene/image");
        return;
    }

    // 显式缩放即退出跟窗适应：此后窗口尺寸变化保持当前倍数。
    setFitFollowing(false);
    float value = d->xZoomValue * d->scaleFactor;
    value = (value > d->maxZoomValue) ? d->maxZoomValue : value;
    d->zoom(value);
}

void CyMediaDisView::zoomOut(void) {
    if (!this->scene() || !m_backDraw->haveImage()) {
        CyMediaLog::instance().log_printf_Debug(
            "[View] zoomOut ignored: no scene/image");
        return;
    }

    // 同 zoomIn：用户一动手，就跟窗适应脱钩。
    setFitFollowing(false);
    float value = d->xZoomValue / d->scaleFactor;
    if ((value * this->scene()->width()) <= 200 ||
        (value * this->scene()->height()) <= 100) {
        CyMediaLog::instance().log_printf_Debug(
            "[View] zoomOut stopped at minimum: %.3f", d->xZoomValue);
        return;
    }
    d->zoom(value);
}

void CyMediaDisView::fitToSize(const QSizeF& imageSize) {
    if (!this->scene() || imageSize.width() <= 0 || imageSize.height() <= 0) return;

    const QSize fRect = viewport()->size();
    if (fRect.isEmpty()) {
        CyMediaLog::instance().log_printf_Warning(
            "[View] fit skipped: viewport is empty");
        return;
    }
    qreal s = qMin(
        fRect.width() * 0.999 / imageSize.width(),
        fRect.height() * 0.999 / imageSize.height());
    d->zoom(s);
}

void CyMediaDisView::zoomAuto(void) {
    if (!this->scene() || !m_backDraw->haveImage()) return;

    QSize fRect = viewport()->size();
    QSizeF sceneRect = this->scene()->sceneRect().size();
    if (fRect.isEmpty() || sceneRect.isEmpty()) {
        CyMediaLog::instance().log_printf_Warning(
            "[View] zoomAuto skipped: viewport=%dx%d scene=%.0fx%.0f",
            fRect.width(), fRect.height(), sceneRect.width(), sceneRect.height());
        return;
    }
    fitToSize(sceneRect);
    // 点击/调用“适应窗口”即进入跟窗模式：之后视口尺寸变化继续 fit，
    // 直到显式缩放（zoomIn/zoomOut/zoomRaw）退出。
    setFitFollowing(true);
}

void CyMediaDisView::setFitFollowing(bool enable) {
    if (d->m_isFitFollowing == enable) return;
    d->m_isFitFollowing = enable;
    CyMediaLog::instance().log_printf_Debug(
        "[View] fit following: %s", enable ? "on" : "off");
}

bool CyMediaDisView::isFitFollowing(void) const {
    return d->m_isFitFollowing;
}

void CyMediaDisView::rawView(bool Reset /*= true*/) {
    // 1:1 是显式的“非适应”模式，与手动缩放一样退出跟窗。
    setFitFollowing(false);
    double value = 1.0;
    d->zoom(value);
    if (Reset) {
        d->hIsMirror = false;
        d->vIsMirror = false;
        d->rotateAngle = 0.0;
        //rotateView(0.0);
        resetTransform();
    }
}

void CyMediaDisView::zoomRaw(bool Reset /*= true*/) {
    if (!this->scene()) return;

    rawView(Reset);
}

void CyMediaDisView::applyViewMode(bool fit, const QSize& imageSize) {
    if (!this->scene() || imageSize.isEmpty()) return;

    if (fit) {
        fitToSize(QSizeF(imageSize));
        setFitFollowing(true);
    }
    else {
        rawView(true);
    }
    CyMediaLog::instance().log_printf_Debug(
        "[View] view mode applied before first paint: %s (image=%dx%d, zoom=%.3f)",
        fit ? "fit" : "raw", imageSize.width(), imageSize.height(), d->xZoomValue);
}

void CyMediaDisView::refreshThumbnail(void) {
    if (!m_Thumbnail || !scene()) return;

    d->upThumbanilSize();
    d->updateThumbnail();
}

bool CyMediaDisView::isHoriMirror() {
    return d->hIsMirror;
}

bool CyMediaDisView::isVerMirror() {
    return d->vIsMirror;
}

void CyMediaDisView::horiMirror(void) {
    if (!this->scene() || !m_backDraw->haveImage())
        return;

    QTransform transform(this->transform());
    transform.scale(-1, 1);
    setTransform(transform);

    d->hIsMirror = !d->hIsMirror;
    CyMediaLog::instance().log_printf_Debug(
        "[View] horizontal mirror: %s", d->hIsMirror ? "on" : "off");
}

void CyMediaDisView::verMirror(void) {
    if (!this->scene() || !m_backDraw->haveImage())
        return;

    QTransform transform(this->transform());
    transform.scale(1, -1);
    setTransform(transform);

    d->vIsMirror = !d->vIsMirror;
    CyMediaLog::instance().log_printf_Debug(
        "[View] vertical mirror: %s", d->vIsMirror ? "on" : "off");
}

double CyMediaDisView::rotateValue(void) {
    return d->rotateAngle;
}

void CyMediaDisView::rotateView(double angle) {
    if (!this->scene() || !m_backDraw->haveImage())
        return;

    QTransform transform(this->transform());
    d->rotateAngle += angle;
    if (d->rotateAngle > 360.0) {
        d->rotateAngle -= 360.0;
    }
    transform.rotate(d->rotateAngle);
    setTransform(transform);
    CyMediaLog::instance().log_printf_Debug(
        "[View] rotate: %.1f -> %.1f", angle, d->rotateAngle);
}

bool CyMediaDisView::glIsInit() {
    return d->m_GLIsInit;
}

//==================== 图像输入（转发给 presenter） ====================

bool CyMediaDisView::upImage(const CyMedia::ImageShowInfo& info, void* data) {
    return m_presenter ? m_presenter->upImage(info, data) : false;
}

void CyMediaDisView::releaseUploadContext() {
    if (m_presenter) m_presenter->releaseUploadContext();
}

bool CyMediaDisView::isRendererReady() const {
    return m_presenter ? m_presenter->isRendererReady() : false;
}

bool CyMediaDisView::hasImage() const {
    return m_presenter ? m_presenter->hasImage() : false;
}

CyMedia::ImageShowInfo CyMediaDisView::imageInfo() const {
    return m_presenter ? m_presenter->imageInfo() : CyMedia::ImageShowInfo();
}

CyMedia::ImageShowInfo CyMediaDisView::lastFrameInfo() const {
    return m_presenter ? m_presenter->lastFrameInfo() : CyMedia::ImageShowInfo();
}

const uint8_t* CyMediaDisView::lastFrameData() const {
    return m_presenter ? m_presenter->lastFrameData() : nullptr;
}

void CyMediaDisView::clearImage() {
    if (m_presenter) m_presenter->clearImage();
}

double CyMediaDisView::displayFps() const {
    return m_presenter ? m_presenter->displayFps() : 0.0;
}

//==================== 灰度拉伸 ====================

CyMedia::StretchType CyMediaDisView::stretchType() const {
    return m_presenter ? m_presenter->stretchType() : CyMedia::stretch_None;
}

void CyMediaDisView::setStretchType(CyMedia::StretchType type) {
    if (m_presenter) m_presenter->setStretchType(type);
}

void CyMediaDisView::setStretchPara(uint32_t start /*= 0*/, uint32_t end /*= 0*/) {
    if (m_presenter) m_presenter->setStretchPara(start, end);
}

CyMedia::StretchRange CyMediaDisView::stretchRange() const {
    return m_presenter ? m_presenter->stretchRange() : CyMedia::StretchRange();
}

bool CyMediaDisView::isStretchEnabled() const {
    return m_presenter && m_presenter->isStretchEnabled();
}

CyMedia::ImageColorOpe CyMediaDisView::colorOpe() const {
    return m_presenter ? m_presenter->colorOpe() : CyMedia::ImageColorOpe();
}

//==================== 显示参数 ====================

CyMedia::DemosaicingMethod CyMediaDisView::Demosaic() const {
    return m_backDraw ? m_backDraw->Demosaic() : CyMedia::DEMOSAIC_BILINEAR;
}

void CyMediaDisView::setDemosaic(CyMedia::DemosaicingMethod method) {
    if (!m_backDraw || m_backDraw->Demosaic() == method) return;
    m_backDraw->setDemosaic(method);
    viewport()->update();
    if (m_Thumbnail) m_Thumbnail->update();
}

CyMedia::YUVTransMethod CyMediaDisView::YUVMethod() const {
    return m_backDraw ? m_backDraw->yuvMethod() : CyMedia::BT601;
}

void CyMediaDisView::setYUVMethod(CyMedia::YUVTransMethod method) {
    if (!m_backDraw || m_backDraw->yuvMethod() == method) return;
    m_backDraw->setYUVTMethod(method);
    viewport()->update();
    if (m_Thumbnail) m_Thumbnail->update();
}

QStringList CyMediaDisView::ColorMapList() const {
    return m_backDraw ? m_backDraw->ColorMapList() : QStringList();
}

QString CyMediaDisView::colorMapPath() const {
    return m_backDraw ? m_backDraw->colorMapPath() : QString();
}

QString CyMediaDisView::colorMapIconPath(int index) const {
    return m_backDraw ? m_backDraw->colorMapIconPath(index) : QString();
}

QString CyMediaDisView::colorMapIconPath(const QString& name) const {
    return m_backDraw ? m_backDraw->colorMapIconPath(name) : QString();
}

quint32 CyMediaDisView::colorMapIndex() const {
    return m_backDraw ? quint32(m_backDraw->colorMapIndex()) : 0u;
}

bool CyMediaDisView::setColorMap(quint32 index) {
    if (!m_backDraw || !m_backDraw->setColorMap(qint32(index))) return false;
    viewport()->update();
    if (m_Thumbnail) m_Thumbnail->update();
    return true;
}

bool CyMediaDisView::setColorMap(const QString& name) {
    if (!m_backDraw || !m_backDraw->setColorMap(name)) return false;
    viewport()->update();
    if (m_Thumbnail) m_Thumbnail->update();
    return true;
}

bool CyMediaDisView::supportsOpenGL(int& mainV, int& subV) {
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
            "[View] OpenGL probe failed: offscreen surface creation failed");
        return false;
    }
    if (!ctx.create()) {
        CyMediaLog::instance().log_printf_Warning(
            "[View] OpenGL probe failed: context creation failed");
        return false;
    }
    if (!ctx.makeCurrent(&surface)) {
        CyMediaLog::instance().log_printf_Warning(
            "[View] OpenGL probe failed: makeCurrent failed");
        return false;
    }

    const QSurfaceFormat ver = ctx.format();
    mainV = ver.majorVersion();
    subV = ver.minorVersion();
    ctx.doneCurrent();
    CyMediaLog::instance().log_printf_Debug(
        "[View] OpenGL %d.%d detected", mainV, subV);
    return true;
}

bool CyMediaDisView::supportsOpenGLForCyMedia() {
    int mainV = 0;
    int subV = 0;
    if (!supportsOpenGL(mainV, subV)) return false;

    const bool ok = (mainV > 3) || (mainV == 3 && subV >= 3);
    if (!ok) {
        CyMediaLog::instance().log_printf_Warning(
            "[View] OpenGL %d.%d is below the required 3.3", mainV, subV);
    }
    return ok;
}

CyMediaDisViewBckDraw* CyMediaDisView::imageDraw() const {
    return m_backDraw;
}

void CyMediaDisView::setInteractionEnabled(bool enable) {
    if (m_interactionEnabled == enable) return;
    m_interactionEnabled = enable;

    if (!enable) {
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setDragMode(QGraphicsView::NoDrag);
        zoomAuto();
        CyMediaLog::instance().log_printf_Debug(
            "[View] interaction disabled (fit only)");
    }
    else {
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setDragMode(QGraphicsView::NoDrag);
        CyMediaLog::instance().log_printf_Debug(
            "[View] interaction enabled");
    }
}

bool CyMediaDisView::isInteractionEnabled() const {
    return m_interactionEnabled;
}

void CyMediaDisView::clearBackGround() {
    m_backDraw->clearBackGround();
    if (m_Thumbnail) {
        if (QThread::currentThread() == qApp->thread()) {
            m_Thumbnail->hide();
        }
    }
    CyMediaLog::instance().log_printf_Debug(
        "[View] background cleared");
}

void CyMediaDisView::setViewTopLeft(const QPointF& topLeft) {
    if (!scene()) return;
    QPointF oldTopLeft = mapToScene(QPoint(0, 0));
    QPointF delta = topLeft - oldTopLeft;
    QPointF newCenter = mapToScene(viewport()->rect().center()) + delta;
    centerOn(newCenter);
}

QWidget* CyMediaDisView::thumnailWidget() {
    return m_Thumbnail;
}

bool CyMediaDisView::thumbnailEnable() {
    return d->mThumbnailEnable;
}

void CyMediaDisView::setThumbnailEnable(bool enable) {
    if (d->mThumbnailEnable == enable) return;
    d->mThumbnailEnable = enable;
    if (false == enable) {
        if (m_Thumbnail) m_Thumbnail->hide();
    }
}

bool CyMediaDisView::thumbnailVisible() {
    if (!m_Thumbnail) return false;
    return m_Thumbnail->isVisible();
}

void CyMediaDisView::setThumbnailSelectColor(QColor color) {
    if (!m_Thumbnail) return;
    m_Thumbnail->setSelectColor(color);
}

QPen CyMediaDisView::thumbnailBorderPen() {
    if (!m_Thumbnail) return {};
    return m_Thumbnail->borderPen();
}

void CyMediaDisView::setThumbnailBorderPen(QPen pen) {
    if (!m_Thumbnail) return;
    m_Thumbnail->setBorderPen(pen);
}

bool CyMediaDisView::drawMode() {
    return d->drawMode;
}

void CyMediaDisView::setDrawMode(bool draw) {
    d->drawMode = draw;
    auto scene = this->scene();
    if (!scene) {
        return;
    }

    // 获取场景中所有项
    QList<QGraphicsItem*> allItems = scene->items();
    for (QGraphicsItem* item : allItems) {
        // 设置为不可选择
        item->setEnabled(draw);

        // 如果当前项被选中，取消选中状态
        if (item->isSelected()) {
            item->setSelected(draw);
        }
    }
}

void CyMediaDisView::drawBackground(QPainter* painter, const QRectF& rect) {
    // 先用视图自己的底色铺满：本函数重写了 QGraphicsView::drawBackground，
    // 不会再去调 scene->drawBackground()，所以 scene 的 backgroundBrush 是失效的。
    painter->fillRect(rect, m_backgroundColor);
    m_backDraw->drawBackground(painter, rect);
}

void CyMediaDisView::setBackgroundColor(const QColor& color) {
    if (!color.isValid() || m_backgroundColor == color) return;
    m_backgroundColor = color;
    if (viewport()) viewport()->update();
}

QColor CyMediaDisView::backgroundColor() const {
    return m_backgroundColor;
}

void CyMediaDisView::showEvent(QShowEvent* e) {
    QGraphicsView::showEvent(e);
    QOpenGLWidget* glWidget = qobject_cast<QOpenGLWidget*>(viewport());
    if (glWidget && false == m_backDraw->glIsInit()) {
        glWidget->makeCurrent();
        QOpenGLContext* ctx = glWidget->context();
        if (!ctx || QOpenGLContext::currentContext() != ctx) {
            CyMediaLog::instance().log_printf_Error(
                "[View] OpenGL makeCurrent failed during show");
        }
        else {
            m_backDraw->initgl(ctx);
        }
        glWidget->doneCurrent();
    }
    else if (!glWidget) {
        CyMediaLog::instance().log_printf_Error(
            "[View] viewport is not a QOpenGLWidget, GL rendering disabled");
    }
    // 创建缩略图（如果尚未创建）
    if (!m_Thumbnail) {
        m_Thumbnail = new CyMediaDisViewThumbnail(this, this);
        m_Thumbnail->setWindowOpacity(0.2);
        d->upThumbanilSize();
        d->upThumbanilPosition();
        m_Thumbnail->hide(); // 初始隐藏
    }
    d->updateThumbnail();
    // 只有渲染后端真正初始化成功才算就绪，否则管线会一直等待。
    d->m_GLIsInit = m_backDraw->glIsInit();
    if (d->m_GLIsInit) {
        CyMediaLog::instance().log_printf_Info(
            "[View] OpenGL renderer ready (scene %.0fx%.0f)",
            scene() ? scene()->sceneRect().width() : 0.0,
            scene() ? scene()->sceneRect().height() : 0.0);
    }
    else {
        CyMediaLog::instance().log_printf_Error(
            "[View] OpenGL renderer initialization failed");
    }
}

void CyMediaDisView::closeEvent(QCloseEvent* e) {
    QGraphicsView::closeEvent(e);
}

void CyMediaDisView::wheelEvent(QWheelEvent* event) {
    if (!m_interactionEnabled) {
        event->ignore();
        return;
    }
    // ========================
    // Ctrl + 滚轮 → 缩放(中心缩放)
    // ========================
    if (event->modifiers() & Qt::ControlModifier) {
        // 缩放前鼠标相对于View的位置
        QPointF cusorpoint = event->position();
        QPointF scenePos = mapToScene(QPoint(cusorpoint.x(), cusorpoint.y()));
        // 缩放前View的宽高
        qreal viewWidth = viewport()->width();
        qreal viewHeight = viewport()->height();
        // 缩放前鼠标当前位置相当于view大小的横纵比例
        qreal hScale = cusorpoint.x() / viewWidth;
        qreal vScale = cusorpoint.y() / viewHeight;

        //缩放
        event->angleDelta().y() > 0 ? zoomIn() : zoomOut();

        // 将scene坐标转换为放大缩小后的坐标
        QPointF viewPoint = matrix().map(scenePos);
        horizontalScrollBar()->setValue(int(viewPoint.x()) - viewWidth * hScale);
        verticalScrollBar()->setValue(int(viewPoint.y()) - viewHeight * vScale);

        event->accept();
        return;
    }
    // ========================
    // Shift + 滚轮 → 横向滑动
    // ========================
    if (event->modifiers() & Qt::ShiftModifier) {
        // 滚轮垂直方向 → 转为水平滚动
        int delta = event->angleDelta().y();
        if (delta != 0) {
            // 调整步长
            int scrollStep = delta / 2;
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - scrollStep);
            event->accept();
            return;
        }
    }

    QGraphicsView::wheelEvent(event);
}

void CyMediaDisView::mousePressEvent(QMouseEvent* event) {
    emit onMousePress();
    if (!m_interactionEnabled) {
        QGraphicsView::mousePressEvent(event);
        return;
    }
    if (event->button() == Qt::LeftButton && this->scene()) {
        d->posAnchor = event->pos();
    }
    QGraphicsView::mousePressEvent(event);
}

void CyMediaDisView::mouseMoveEvent(QMouseEvent* event) {
    if (!m_interactionEnabled) {
        QGraphicsView::mouseMoveEvent(event);
        return;
    }
    if (event->buttons() == Qt::LeftButton) {
        if (false == d->drawMode) {
            QPointF offsetPos = event->pos() - d->posAnchor;
            //setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() + (d->posAnchor.x() - event->x()));
            verticalScrollBar()->setValue(verticalScrollBar()->value() + (d->posAnchor.y() - event->y()));
            d->posAnchor = event->pos();
            return;
        }
    }
    QGraphicsView::mouseMoveEvent(event);
}

void CyMediaDisView::mouseReleaseEvent(QMouseEvent* event)
{
    return QGraphicsView::mouseReleaseEvent(event);
}

void CyMediaDisView::mouseDoubleClickEvent(QMouseEvent* event)
{
    emit onMouseDoubleClick();
    return QGraphicsView::mouseDoubleClickEvent(event);
}

void CyMediaDisView::keyPressEvent(QKeyEvent* event)
{
    return QGraphicsView::keyPressEvent(event);
}

void CyMediaDisView::keyReleaseEvent(QKeyEvent* event)
{
    return QGraphicsView::keyReleaseEvent(event);
}

void CyMediaDisView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);

    // 缩略图尺寸依赖视口，先按新视口定尺寸，后面 zoom() 内的刷新才用对尺寸。
    if (m_Thumbnail) {
        d->upThumbanilSize();
    }

    // 跟窗适应（以及并排时禁用交互）必须在这里同步套用：resizeEvent 返回后
    // Qt 随时可能绘制，排队到 0ms 定时器会先按旧比例画一帧再跳变。
    // 每次 resize 只多一次 O(1) 的 fit；尺寸/量化倍数未变时 zoom() 会提前返回。
    if (d->m_isFitFollowing || !m_interactionEnabled) {
        if (this->scene() && m_backDraw->haveImage()
            && viewport() && !viewport()->size().isEmpty()) {
            zoomAuto();
        }
    }

    // 延迟 1ms 刷新，等待 DWM 完成窗口位置计算
    QTimer::singleShot(1, this, [this]() {
        if (viewport()) viewport()->update();
        });

    if (m_Thumbnail) {
        d->updateThumbnail();
    }
}

void CyMediaDisView::onScrollValueChanged() {
    if (m_Thumbnail) {
        d->updateThumbnail();
    }
}
