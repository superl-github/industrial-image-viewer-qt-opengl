/**
 * @file Display.h
 * @brief CyMedia 图像显示模块的唯一主入口（对外 API）。
 * @ingroup Display
 *
 * @details
 *  `CyMedia::CyMediaDis` 是一个基于 Qt Widgets / QGraphicsView / OpenGL 的
 *  高性能图像显示控件，面向工业相机、机器视觉、医疗影像等实时图像场景。
 *
 *  ## 它提供什么
 *  - **多格式渲染**：Mono / Bayer / RGB / RGBA / BGR / YUV（Packed、Planar、
 *    Semi-Planar）/ MJPG，支持 8/10/12/16/32 位与浮点像素。
 *  - **图像增强**：ColorMap、灰度拉伸（Gray/HSV/Lab）、Bayer 去马赛克、YUV→RGB。
 *  - **交互视图**：缩放、平移、旋转、水平/垂直翻转、自适应、缩略图导航。
 *  - **图形标注**：点、矩形、线、椭圆、多边形；支持编辑、删除、ROI 统计。
 *  - **辅助面板**：灰度拉伸面板、灰度测试/直方图面板、录像计时器（**默认不创建**，
 *    首次访问或调用 `setXxxVisible(true)` 时才创建，也可由调用方注入自己的实例）。
 *
 *  ## 可选 UI
 *  本控件为开箱即用默认会带工具栏；两个辅助面板是"按需创建"的独立窗口：
 *  - 只想要画面：什么都不用做，不会创建面板；
 *  - 想要内置面板：`setGrayStretchVisible(true)` / `setGrayTestVisible(true)`；
 *  - 想自己摆位置：`stretchWidget()` / `grayTestWidget()` 拿到 `QWidget*` 自行入布局，
 *    或用 `setStretchPanel()` / `setGrayTestPanel()` 注入自己创建的实例；
 *  - 不想要工具栏：`setToolBarVisible(false)`，或用 `toolBar()` 把它移进自己的布局。
 *
 *  ## 最小用法
 *  @code{.cpp}
 *  // main.cpp：必须在 QApplication 创建前开启上下文共享
 *  QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
 *  QApplication app(argc, argv);
 *
 *  // 业务窗口
 *  auto* display = new CyMedia::CyMediaDis(parent);
 *  layout->addWidget(display);
 *
 *  // 推送一帧（data 在函数返回后即可释放，控件内部按需拷贝）
 *  CyMedia::ImageShowInfo info(width, height, bit, CyMedia::MONO);
 *  display->upImageData(info, data);
 *
 *  // 选择交互方式
 *  display->setColorMap("jet");
 *  display->setDrawMode(CyDisDrawItem::Rectangle);
 *  display->setThumbnailAutoEnable(true);
 *  @endcode
 *
 *  ## 线程模型（重要）
 *  - `upImageData()` 可从任意线程调用；内部有有界帧队列 + 独立处理线程。
 *  - 慢速数据源会自动逐帧缓存原始帧，便于参数变化后重处理；
 *  - 所有信号默认在控件所属线程（通常是 UI 线程）投递。
 *  - OpenGL 需要 Qt 共享上下文，务必在 `QApplication` 之前设置
 *    `Qt::AA_ShareOpenGLContexts`。
 *
 *  ## 模块边界
 *  本头文件只暴露稳定 API。图像处理管线、OpenGL 渲染器、标注实现均在
 *  `View/View` 内部；需要原始 RAW 参数对话框请单独包含
 *  `View/Dialogs/CyMediaDisRawInfoDialog.h`。
 *
 *  @see CyMediaDisView, CyMediaDisViewBckDraw, CyMediaDisViewThumbnail
 *  @see View/README.md
 */
#pragma once

#include "common/Export.h"
#include "common/Language.h"
#include "common/Log.h"
#include "DisplayTypes.h"
#include "Dialogs/rectimeitem.h"
#include "Ui/DisplayToolBar.h"
// 零拷贝推帧需要构造 FrameBuffer，因此公共头直接带上它的定义，
// 避免宿主遇到"只能用不能建"的困境。
#include "Pipeline/ImagePipeline.h"

#include <QColor>
#include <QFrame>
#include <QList>
#include <QPainterPath>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUuid>

#include <memory>

// 辅助面板：默认不创建，按需创建或由调用方注入（见 setStretchPanel/setGrayTestPanel）。
class CyMediaDisGrayStretch;
class CyMediaDisGrayTest;

namespace CyDisDrawItem {
    class BaseItem;      // 定义见 View/Annotation/BaseItem.h
    class ItemManager;   // 定义见 View/Annotation/ItemManager.h
}

namespace CyMedia {

    /**
     * @class CyMedia::CyMediaDis
     * @brief 高性能图像显示与交互控件（Qt QFrame 集成窗口）。
     *
     * @details
     *  对外只暴露"输入图像 / 设置显示 / 操作视图 / 管理标注"四类能力。
     *  内部 `privateData` 继承 `CyMediaDisSession`（帧服务、拉伸状态、面板喂养），
     *  自己只新增"场景 + 视图 + 工具栏 + 标注交互 + 布局"的装配。
     *  不需要本门面提供的 UI 时，可单独使用 `CyMediaDisSession` + `CyMediaDisView`。
     * @threadsafety
     *  upImageData / registerImageCallBack：任意线程
     *  其余所有 API：必须从对象所属线程（通常 UI）调用
     *  回调 registerImageCallBack：worker 线程执行
     */
    class CYMEDIA_LIB CyMediaDis : public QFrame {
        Q_OBJECT

    public:
        /// 图形标注类型的短别名，便于业务代码书写。
        using DrawItemType = CyDisDrawItem::ItemType;

        /**
         * @brief 弹出一个独立窗口显示单张图像。
         * @param info 图像信息。
         * @param data 图像数据（内部会拷贝/处理）。
         * @param titleName 窗口标题。
         * @return 窗口指针；无父窗口时关闭自动释放。
         */
        static QWidget* imgShow(CyMedia::ImageShowInfo info, void* data, const QString& title = {}, QWidget* parent = nullptr);

    public:
        explicit CyMediaDis(QWidget* parent = nullptr);
        ~CyMediaDis() override;

        CyMediaDis(const CyMediaDis&) = delete;
        CyMediaDis& operator=(const CyMediaDis&) = delete;

    signals:
        //==================== 交互信号 ====================
        /// 文件/URL 被拖入视图。
        void urlsDrop(QList<QUrl> urls);
        /// 鼠标在视图上按下。
        void pressOnView();
        /// 鼠标在视图上双击。
        void DoubleClickOnView();
        /// 直接更新模式下，需要外部重新提供一帧图像。
        void needUpImage();

        /**
         * @brief 鼠标所在像素的坐标与颜色。
         * @param signlR 为 true 时 r 表示灰度值，g/b 无效。
         */
        void upPosPix(qint32 x, qint32 y, double r, double g, double b, bool isGray);
        /**
         * @brief 鼠标所在像素的坐标，无图像数据用以计算时发出(setFrameCache(false))，不会与 upPosPix 同时发出
         * @param signlR 为 true 时 r 表示灰度值，g/b 无效。
         */
        void upPos(qint32 x, qint32 y);
        /// 图像尺寸或位深变化。
        void imageSizeChanged(int32_t w, int32_t h, int nbit);
        /// 缩放倍数变化。
        void zoomValueChange(double value);

        //==================== 标注信号 ====================
        /// 绘制模式变化。
        /// @note 标注项的增删/选中/几何变化不在本类重发，统一由
        ///       `CyDisDrawItem::ItemManager` 的 itemAdded / itemRemoved /
        ///       itemSelectionChanged / itemGeometryChanged 发布（会话装配时直接连接管理器）。
        void drawModeChange(CyDisDrawItem::ItemType mode);

        /// 拉伸参数变化：type 0=None 1=Gray 2=HSV 3=Lab。
        /// 外部 API、内置面板、位深变化都会触发，供 App 双向同步。
        void stretchChanged(int type, int start, int end, int max);

    public:
        //==================== 平台与格式 ====================
        /// 查询系统 OpenGL 版本；不支持时返回 false。
        static bool supportsOpenGL(int& mainV, int& subV);
        /// 是否满足本控件的最低 OpenGL 要求（3.3）。
        static bool supportsOpenGLForCyMedia();
        /// 像素格式枚举转可读字符串（如 "MONO10P"）。
        static QString pixelFormatStr(CyMedia::ePixType format);

        //==================== 国际化与日志 ====================
        CyMedia::eLanguage currentLanguage() const;
        bool setLanguage(CyMedia::eLanguage lang);

        /// 设置日志等级（TRACE~OFF）。
        void setLogLevel(CyMedia::LogLevel level);
        /// 注册日志回调；pUser 会在回调时原样传回。
        /// @note 日志可能来自图像处理线程（如 `[ImagePipeline]`），回调内不要直接操作 UI。
        void setLogCallback(CyMedia::LogCallback cb, void* pUser = nullptr);

        //==================== 基础属性 ====================
        /// 是否接受文件拖放。
        void setSceneAcceptDrop(bool accept);

        //==================== 图像输入 ====================
        /**
         * @brief 设置内部帧缓存队列深度（1~10，默认 3）。
         * @warning 修改会停止并重启处理线程，建议在开始推流前调用。
         */
        void setImageStackNum(uint32_t num);

        /**
         * @brief 推送一帧图像。
         * @param info 图像元数据。
         * @param data 图像数据；函数返回后调用方即可复用/释放。
         * @param force 队列满时是否覆盖最早帧。
         * @return 成功入队/处理返回 true。
         */
        bool upImageData(const CyMedia::ImageShowInfo& info, void* data, bool force = false);

        /**
         * @brief 推入一帧图像（零拷贝）：数据由调用方持有，管线只 retain shared_ptr。
         * @param frame 帧缓冲；`owner` 负责保活，管线不再整帧复制。
         * @details 语义与 upImageData 完全一致（含 clearImage 后 300ms 拒帧）。
         *          外源模式下退化为同步上传，frame 在函数返回前必须有效。
         * @code{.cpp}
         * auto fb = std::make_shared<CyMedia::FrameBuffer>();
         * fb->data = pool->data(); fb->length = len; fb->owner = pool;
         * display->upImageFrame(info, fb);
         * @endcode
         */
        bool upImageFrame(const CyMedia::ImageShowInfo& info,
                          std::shared_ptr<const CyMedia::FrameBuffer> frame,
                          bool force = false);

        /// 注册处理完成回调（工作线程调用，禁止耗时操作）。
        void registerImageCallBack(CyMedia::ImageFrameCallback func, void* pUser);

        //==================== 外部帧源（v1.4.1） ====================
        /**
         * @brief 外部帧源模式：不启动内部帧队列/处理线程/原始帧缓存。
         * @details upImageData() 在调用线程同步上传纹理，返回后 data 即可释放。
         *          必须在开始推流前调用；默认 false。
         * @note 关闭前必须先停止所有外部推流线程并调用 releaseUploadContext()。
         */
        void setExternalSource(bool enable);
        bool isExternalSource() const;

        /// OpenGL 渲染器是否已初始化（View 的 showEvent 中初始化）。
        bool isRendererReady() const;

        /**
         * @brief 释放当前线程创建的上传上下文。
         * @details 必须由创建它的线程调用（通常是 DisplayChannel 的工作线程）；
         *          在 Display 销毁前调用，避免跨线程 delete QOpenGLContext。
         */
        void releaseUploadContext();

        /// 多窗口布局时禁用缩放/平移/滚轮（双击仍可用）。
        void setInteractionEnabled(bool enable);
        bool isInteractionEnabled() const;

        /// 是否已有有效图像。
        bool hasImage(void) const;
        /// 清空图像与标注交互状态。
        void clearImage(void);

        /// 设置内部缓存图像使能，使能后，内部会根据帧率情况缓存数据供像素采样/参数变化后的重处理
        void setFrameCache(bool enable);
        /// 是否使能内部缓存输入图像
        bool isFrameCacheEnabled();

        /// 当前显示图像的信息。
        ImageShowInfo imageInfoCopy() const;
        /// 当前显示帧率。
        double displayFps(void) const;
        /// 数据处理帧率
        double  dataFps() const; 
        /// 当前是否慢速数据流
        bool isDataSlow() const;

        //==================== 显示效果 ====================
        CyMedia::StretchType stretchType();
        void setStretchType(CyMedia::StretchType type);
        /// end 必须大于 start；type 为 None 时自动切到 Gray；
        /// 会关闭内置面板的“自动拉伸”，保证外部参数优先。
        void setStretchPara(uint32_t start = 0, uint32_t end = 0);
        /// 当前权威拉伸数据（无图像时 max 可能为 0）。
        CyMedia::StretchRange stretchRange();
        /// 当前是否有效拉伸（type != None 且 end > start）。
        bool isStretchEnabled();

        CyMedia::DemosaicingMethod Demosaic();
        void setDemosaic(CyMedia::DemosaicingMethod method);

        CyMedia::YUVTransMethod YUVMethod();
        void setYUVMethod(CyMedia::YUVTransMethod method);

        const QString colorMapPath() const;
        const QString colorMapIconPath(int index)const;
        const QString colorMapIconPath(const QString& name)const;
        QStringList ColorMapList() const;
        quint32 colorMapIndex() const;
        bool setColorMap(quint32 index);
        bool setColorMap(const QString& mapName);

        //==================== 视图操作（UI线程操作） ====================
        void zoomIn();
        void zoomOut();
        /// 适应窗口；之后窗口尺寸变化会继续自动适应，直到 zoomIn/zoomOut/zoomRaw。
        void zoomAuto();
        /// 1:1 显示；reset=true 时同时重置旋转/镜像（并退出跟窗适应）。
        void zoomRaw(bool reset);
        bool isMirrorHorizon();
        void mirrorHorizon(bool mirror);
        bool isMirrorVertical();
        void mirrorVertical(bool mirror);

        //==================== 工具栏/缩略图 ====================
        CyDisDrawItem::ItemType drawMode();
        void setDrawMode(CyDisDrawItem::ItemType mode);
        void setThemeColor(const QColor color);

        bool toolBarVisible(void);
        void setToolBarVisible(bool show);
        /// 顶部工具栏指针；可 reparent 进调用方自己的布局，或直接不用它。
        QWidget* toolBar() const;

        /// 工具栏排布：顶部水平（默认）/ 右侧竖直。
        void setToolBarPlacement(DisplayToolBar::Placement placement);
        DisplayToolBar::Placement toolBarPlacement() const;
        /// 工具栏背景色；默认黑色。
        /// 想让它和图像区看起来是一体的，用 setViewBackgroundColor() 一起设。
        void setToolBarBackgroundColor(const QColor& color);
        /// 工具栏图标边长（逻辑像素），默认 24。
        void setToolBarIconSize(int size);
        /**
         * @brief 注入自定义图标（如 QPainter 画的矢量图标，可按主题色着色、悬停更亮）。
         * @param provider 图标提供者；传 nullptr 恢复内置 PNG。所有权归调用方。
         */
        void setToolBarIconProvider(DisplayToolBar::IconProvider* provider);
        /**
         * @brief 图像区背景色。
         * @note 若之前没有单独设置过工具栏背景色，工具栏会一起跟随，
         *       避免工具栏像是“硬拼上去”的一条黑带。
         */
        void setViewBackgroundColor(const QColor& color);

        bool zoomScrollBarVisible(void);
        void setZoomScrollBarVisible(bool show);

        bool thumbnailEnable();
        void setThumbnailEnable(bool enable);
        bool thumbnailAutoEnable();
        void setThumbnailAutoEnable(bool enable);
        QSize thumbnailAutoEnableSize();
        void setThumbnailAutoEnableSize(const QSize size);

        //==================== 图形标注（稳定 API：UUID） ====================
        /// 在图像中心添加默认尺寸的标注项，返回 UUID。
        CyDisDrawItem::AnnotationId addItem(CyDisDrawItem::ItemType itemType);
        /// 用场景坐标路径添加标注项。
        CyDisDrawItem::AnnotationId addItem(CyDisDrawItem::ItemType itemType, const QPainterPath& path);
        /// 删除指定 UUID 的标注项。
        void removeItem(CyDisDrawItem::AnnotationId id);
        int itemCount();
        void setItemSelected(CyDisDrawItem::AnnotationId id);
        void clearItem();

        /**
         * @brief 设置标注线条宽度（屏幕像素，缩放图像时不变）。
         * @details 同时作用于已存在的标注项与之后新建的项；绘制中的预览虚线
         *          也使用这个宽度。<=0 或非法值按 1px 细线处理。
         */
        void setItemLineWidth(qreal width);
        /// 当前标注线条宽度（屏幕像素）。
        qreal itemLineWidth() const;

        bool isSingleItemMode();
        void setSingleItemMode(bool flag);

        CyDisDrawItem::AnnotationId getLastItem();
        bool isDrawing();

        //==================== 标注访问（2.1 新增） ====================
        /**
         * @brief 标注管理器；GUI 未初始化时返回 nullptr。
         * @note 指针归控件所有，调用方不得 delete。只能在对象所属线程使用。
         *       通过它可以拿到 `items()/getItem()/itemCount()` 与
         *       `itemAdded/itemRemoved/itemSelectionChanged/itemGeometryChanged` 信号。
         */
        CyDisDrawItem::ItemManager* itemManager() const;
        /// 按 UUID 取标注项；不存在返回 nullptr。等价于 itemManager()->getItem(id)。
        CyDisDrawItem::BaseItem* itemAt(QUuid id) const;

        //==================== 录像计时器 ====================
        bool recTimeVisible();
        void setRecTimeVisible(bool visi);
        bool isRecTimeLEDVisbible();
        void setRecTimeLEDVisible(bool visi);
        void upRecTimeMsg(QString msg, bool blink = false);
        void setRecTimeFont(const QFont& font);//默认加粗，14
        /**
         * @brief 注入自定义的录制计时/进度提示框，完全接管其外观。
         * @param item 继承自 RecTimeItem 的实例；传 nullptr 恢复内置默认实现。
         * @note 所有权仍归调用方（不接管，不会 delete）；必须是顶层窗口，
         *       显示时由本类负责 raise() 并摆到画面左上角工具栏下方。
         *       若此前已创建过内置提示框，替换时会被隐藏并销毁。
         */
        void setRecTimeItem(RecTimeItem* item);

        //==================== 辅助面板（高级，可选） ====================
        /**
         * @brief 灰度拉伸面板；首次调用时按需创建。
         * @return 面板指针；面板默认是以 `m_parent` 为父的独立工具窗口。
         * @note 需要把面板嵌进自己的布局时，优先用 `setStretchPanel()` 注入
         *       调用方创建的实例（不要给内部面板改窗口标志）。
         */
        QWidget* stretchWidget();
        /**
         * @brief 注入调用方创建的灰度拉伸面板（传 nullptr 解除关联）。
         * @details 注入后由调用方负责生命周期；本控件只负责喂数据和同步拉伸状态。
         *          需包含 `View/Widgets/GrayStretch.h` 才能构造该类型。
         * @note 注入实例的可视性变化会同步到内部处理管线（仅在可见时计算直方图）。
         */
        void setStretchPanel(CyMediaDisGrayStretch* panel);
        void setGrayStretchVisible(bool visible);

        /// 灰度测试/直方图面板；首次调用时按需创建。
        QWidget* grayTestWidget();
        /// 注入调用方创建的灰度测试面板（传 nullptr 解除关联），语义同 setStretchPanel。
        void setGrayTestPanel(CyMediaDisGrayTest* panel);
        void setGrayTestVisible(bool visible);

    private:
        class privateData; ///< 私有实现（PIMPL）。
        privateData* d = nullptr;
    };
}
