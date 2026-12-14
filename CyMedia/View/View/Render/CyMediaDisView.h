/*****************************************************************//**
 * @file   CyMediaDisView.h
 * @brief  CyMediaDisView头文件
 * @ingroup Display
 * 
 * @details
 *  高性能图像显示控件类
 * 
 * @author LLF
 * @date   July 2026
 * @version 1.2.3
 *********************************************************************/
#pragma once
#include "common/Export.h"
#include "common/ImageTypes.h"
#include "../DisplayTypes.h"

#include <QGraphicsView>
#include <QWheelEvent>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

class CyMediaDisViewBckDraw;
class CyMediaDisViewThumbnail;
class CyDMediaDisScen;
class CyMediaDisImagePresenter;
/**
 * @class CyMediaDisView
 * brief  高性能图像显示控件（基于 QGraphicsView + OpenGL）
 * @details
 *  本控件集成了完整的图像显示、交互与辅助功能，适用于需要实时显示
 *  高分辨率或特殊格式图像（如 Bayer、YUV、16位灰度等）的应用程序。
 *
 *  ## 核心功能
 *  1. **图像渲染**：通过 `CyMediaDisViewBckDraw` 实现 OpenGL 加速渲染，
 *     支持单色、RGB/RGBA、Bayer、多种 YUV 格式（Packed/Planar/Semi-Planar），
 *     自动处理 8/16/32 位深度，并提供颜色映射（ColorMap）和拉伸（Stretch）功能。
 *  2. **交互操作**：
 *      - 缩放：Ctrl+滚轮 以鼠标为中心缩放，最大倍数可配置。
 *      - 平移：左键拖拽视口。
 *      - 旋转/镜像：提供编程接口设置旋转角度（0~360°）及水平/垂直翻转。
 *  3. **缩略图导航**：内置 `CyMediaDisViewThumbnail` 小窗口，实时显示图像缩略图，
 *     并用矩形框标识当前视口位置，支持通过拖拽矩形框快速定位视图。
 *  4. **多线程纹理上传**：渲染后端支持在子线程中更新 OpenGL 纹理，
 *     避免阻塞 UI，适用于实时数据流（如相机采集）。
 *  5. **可配置项**：可启用/禁用缩略图，设置缩放范围，切换 Bayer 插值算法，
 *     YUV 转换标准，颜色映射列表等。
 *
 *  ## 典型用法
 *  ```cpp
 *  // 1. 创建控件并设置场景
 *  CyMediaDisView* view = new CyMediaDisView(parent);
 *  QGraphicsScene* scene = new QGraphicsScene(this);
 *  view->setCyScene(scene);
 *
 *  // 2. 获取渲染后端，上传图像（可在主线程或子线程）
 *  CyMediaDisViewBckDraw* drawer = view->imageDraw();
 *  drawer->initgl(glContext);            // 需要先初始化 OpenGL
 *  CyMedia::ImageShowInfo info{...};
 *  drawer->upBackGround(info, data, drawer->mainContext());
 *
 *  // 3. 控制视图
 *  view->zoomIn();
 *  view->rotateView(90.0);
 *  view->setThumbnailEnable(true);
 *  ```
 *  ## 依赖
 *  - Qt 5.14.2
 *  - OpenGL 3.3 Core Profile
 *
 *  @note 采用全局共享上下文方案，需要在初始化QApplication前，QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
 * 
 *  @see CyMediaDisViewBckDraw, CyMediaDisViewThumbnail
 */
class CYMEDIA_LIB CyMediaDisView : public QGraphicsView {
    Q_OBJECT

public:
    CyMediaDisView(QWidget* parent = nullptr);
    ~CyMediaDisView();

public: signals:
    void onMousePress();
    void onMouseDoubleClick();

    void zoomValueChange(double value);

    /// 鼠标在场景中的坐标；每次有效移动都会发，且只带坐标。
    void mousePosChange(int x, int y);
    /// 有文件/URL 拖入内置场景。
    void urlsDrop(QList<QUrl> urls);
    /// 图像尺寸/位深变化（UI 线程）。
    void imageSizeChanged(int32_t w, int32_t h, int nbit);
    /// 拉伸参数变化：type 0=None 1=Gray 2=HSV 3=Lab。
    void stretchChanged(int type, int start, int end, int max);

public:
    void setCyScene(QGraphicsScene* scene);

    /// 内置场景是否接受拖放（内部转 CyDMediaDisScen::setAcceptDrops）。
    void setSceneAcceptDrop(bool accept);

    //==================== 图像输入（同步；同一实例固定线程） ====================
    /**
     * @brief 同步上传一帧；返回后 data 即可释放。
     * @details 内部复用按线程创建的共享 GL 上下文；首帧/分辨率变化会先把
     *          场景矩形与视图模式套好再上传。渲染器未就绪时返回 false，
     *          由调用方重试或丢帧。
     * @note 必须在同一线程调用；该线程退出前调用 releaseUploadContext()。
     */
    bool upImage(const CyMedia::ImageShowInfo& info, void* data);
    /// 释放当前线程创建的共享上传上下文；必须由创建它的线程调用。
    void releaseUploadContext();
    bool isRendererReady() const;
    bool hasImage() const;
    CyMedia::ImageShowInfo imageInfo() const;
    /// 最近一次成功上传时已完成 CPU 转换的图像信息/数据（仅推帧线程使用）。
    CyMedia::ImageShowInfo lastFrameInfo() const;
    const uint8_t* lastFrameData() const;
    void clearImage();
    double displayFps() const;

    //==================== 显示参数（内部转渲染后端） ====================
    CyMedia::DemosaicingMethod Demosaic() const;
    void setDemosaic(CyMedia::DemosaicingMethod method);
    CyMedia::YUVTransMethod YUVMethod() const;
    void setYUVMethod(CyMedia::YUVTransMethod method);

    QStringList ColorMapList() const;
    QString colorMapPath() const;
    QString colorMapIconPath(int index) const;
    QString colorMapIconPath(const QString& name) const;
    quint32 colorMapIndex() const;
    bool setColorMap(quint32 index);
    bool setColorMap(const QString& name);

    //==================== 灰度拉伸（UI 线程） ====================
    CyMedia::StretchType stretchType() const;
    void setStretchType(CyMedia::StretchType type);
    /// end 必须大于 start；type 为 None 时自动切到 Gray。
    void setStretchPara(uint32_t start = 0, uint32_t end = 0);
    CyMedia::StretchRange stretchRange() const;
    bool isStretchEnabled() const;
    /// 当前 Demosaic/YUV/拉伸，供应用层在自有帧上复算颜色。
    CyMedia::ImageColorOpe colorOpe() const;

    //==================== 平台 ====================
    /// 查询系统 OpenGL 版本；不支持时返回 false。
    static bool supportsOpenGL(int& mainV, int& subV);
    /// 是否满足最低要求（3.3）。
    static bool supportsOpenGLForCyMedia();

    void sceneRectUp(const QRectF& rect);

    //视图操作
    void setViewFromThumbnailPos(double xRatio, double yRatio);

    float zoomValue(void);
    void zoomIn(void);
    void zoomOut(void);
    /**
     * @brief 适应窗口，并开启“跟窗适应”模式。
     * @details 开启后视口尺寸每变化一次都会重新适应窗口，直到显式改变缩放
     *          （zoomIn / zoomOut / zoomRaw，或 applyViewMode(false) 套用 1:1）。
     *          这是显示“自适应”状态的一部分，不属于逐帧路径。
     */
    void zoomAuto(void);
    void zoomRaw(bool Reset = true);

    /// 当前是否处于“跟窗适应”模式。
    bool isFitFollowing(void) const;
    /**
     * @brief 显式开/关“跟窗适应”模式。
     * @details 关闭只停止后续跟窗，不改变当前缩放；开启后下一次视口变化即生效。
     */
    void setFitFollowing(bool enable);

    /**
     * @brief 依据“即将上屏的图像尺寸”直接设定视图模式（适应窗口 / 1:1）。
     * @param fit       true = 适应窗口；false = 1:1（并重置旋转/镜像）。
     * @param imageSize 新图像的像素尺寸。
     *
     * @details
     *  与 zoomAuto()/zoomRaw() 的唯一区别是**不检查“是否已有图像”**。
     *  它用于尺寸变化通知（ImageInfoChange）的接收端：该通知在纹理上传
     *  排队的那次 update() 之前投递到 UI 线程，所以在这里定好缩放后，
     *  新分辨率的第一次绘制就已经是目标比例，不会出现“先按旧/默认比例
     *  画一帧、再跳变”的现象。
     *  @note fit=false 会套用 1:1，同时关闭“跟窗适应”模式；fit=true 不改变
     *        该模式（只在已开启时继续跟随新图像尺寸）。
     */
    void applyViewMode(bool fit, const QSize& imageSize);

    /// 按当前场景矩形/图像状态刷新缩略图（可见性 + 位置框）。
    void refreshThumbnail(void);

    bool isHoriMirror();
    bool isVerMirror();
    void horiMirror(void);
    void verMirror(void);

    double rotateValue(void);
    void rotateView(double angle);

    //图像操作
    bool glIsInit();
    CyMediaDisViewBckDraw* imageDraw() const;
    void clearBackGround();

    //交互开关（多窗口并排时禁用缩放/平移/滚轮；双击仍可用）
    void setInteractionEnabled(bool enable);
    bool isInteractionEnabled() const;

    //缩略图
    void setViewTopLeft(const QPointF& topLeft);
    QWidget* thumnailWidget();
    bool thumbnailEnable();
    void setThumbnailEnable(bool enable);
    bool thumbnailVisible();
    void setThumbnailSelectColor(QColor color);
    QPen thumbnailBorderPen();
    void setThumbnailBorderPen(QPen pen);

    //测量工具
    bool drawMode();
    void setDrawMode(bool draw);

    /// 图像区底色（图片之外的部分）；默认黑色。
    /// 注意：本视图重写了 drawBackground 只调自绘层，scene 的 backgroundBrush
    /// 并不生效，所以颜色要在这一层填。
    void setBackgroundColor(const QColor& color);
    QColor backgroundColor() const;

private:
    void drawBackground(QPainter* painter, const QRectF& rect) override;
    void showEvent(QShowEvent* e)override;
    void closeEvent(QCloseEvent* e)override;

    void wheelEvent(QWheelEvent* event) override;

    void mousePressEvent(QMouseEvent* event)override;
    void mouseMoveEvent(QMouseEvent* event)override;
    void mouseReleaseEvent(QMouseEvent* event)override;
    void mouseDoubleClickEvent(QMouseEvent* event)override;
    void keyPressEvent(QKeyEvent* event)override;
    void keyReleaseEvent(QKeyEvent* event)override;

    void resizeEvent(QResizeEvent* event) override;

private:
    void onScrollValueChanged();

    /// 按给定的图像尺寸计算并套用“适应窗口”缩放（不检查是否已有图像）。
    void fitToSize(const QSizeF& imageSize);
    /// 套用 1:1 视图；Reset=true 时同时清零旋转/镜像。不检查是否已有图像。
    /// @note 1:1 是显式的“非适应”模式，会关闭跟窗适应。
    void rawView(bool Reset);

private:
    class MyViewPrivateData;
    MyViewPrivateData* d = nullptr;

    bool m_interactionEnabled = true;

    CyMediaDisViewBckDraw* m_backDraw;
    CyMediaDisViewThumbnail* m_Thumbnail = nullptr;
    /// 图像输入/上传适配（内部实现，生命周期由本类持有）。
    CyMediaDisImagePresenter* m_presenter = nullptr;
    /// 构造时内置的场景；setCyScene 换成外部场景时销毁。
    CyDMediaDisScen* m_ownedScene = nullptr;
    QColor m_backgroundColor{ Qt::black };   ///< 图像区底色，见 setBackgroundColor()
};
