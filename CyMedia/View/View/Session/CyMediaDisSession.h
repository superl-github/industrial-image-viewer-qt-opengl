/**
 * @file CyMediaDisSession.h
 * @brief 无 UI 的显示会话：把"一帧图像"从输入送到渲染与面板的整合层。
 * @ingroup Display
 *
 * @details
 *  `CyMediaDisSession` 是 `CyMediaDis` 里原本藏在私有实现中的那一层：
 *
 *  - 持有 `ImagePipeline`（帧队列 / 工作线程 / CPU 格式转换 / 原始帧缓存）；
 *  - 为渲染后端创建并复用共享 OpenGL 上传上下文；
 *  - 处理尺寸变化（先定缩放再上传）、鼠标像素采样、帧率与慢速数据判定；
 *  - 维护拉伸权威状态，并在状态与面板之间双向同步；
 *  - 按需创建/接入灰度拉伸与灰度测量面板，并向它们喂帧。
 *
 *  它**不创建任何控件、不做布局、不提供工具栏**，只要求绑定一个
 *  `CyMediaDisView` 作为渲染目标。因此可以这样单独装配：
 *
 *  @code{.cpp}
 *  // 1) 渲染 + 标注（完全不用 CyMediaDis）
 *  auto* view  = new CyMediaDisView(parent);
 *  auto* scene = new CyDMediaDisScen(0, 0, 1000, 1000);
 *  view->setCyScene(scene);
 *  auto* mgr  = new CyDisDrawItem::ItemManager(scene, parent);
 *  auto* tool = new CyDisDrawItem::DrawItemTool(mgr, view, parent);
 *
 *  // 2) 帧服务
 *  auto* session = new CyMedia::CyMediaDisSession(this);
 *  session->attachView(view);
 *  session->setItemProvider(mgrAdapter);        // 可选：接入标注 ROI
 *
 *  // 3) 可选面板（自己持有、自己放入布局）
 *  auto* hist = new CyMediaDisGrayTest(this);
 *  layout->addWidget(hist);
 *  session->setGrayTestPanel(hist);
 *
 *  // 4) 推帧（任意线程，语义与 CyMediaDis::upImageData 一致）
 *  session->upImageData(info, data);
 *  @endcode
 *
 *  ## 与 CyMediaDis 的关系
 *  `CyMediaDis` 的私有实现直接继承本类：帧服务只有一份实现，门面只保留
 *  "场景 + 视图 + 工具栏 + 标注交互 + 布局"。子类可在受保护钩子里追加
 *  业务连线（例如把面板的 ROI 形状切换接到自己的绘制工具）。
 *
 *  ## 线程模型
 *  - `upImageData()` / `registerImageCallBack()`：任意线程；
 *  - 其余接口：对象所属线程（通常 UI）；
 *  - 信号默认在 UI 线程投递；
 *  - 外部帧源模式下，`upImageData()` 的调用线程必须固定，并由该线程调用
 *    `releaseUploadContext()`。
 *
 *  @note 构造时会把 `CyMediaI18n` 的翻译路径设为内置资源，并把语言重置为中文
 *        （与 `CyMediaDis` 旧行为一致）。自建多窗口时如需保留调用方语言，
 *        请在创建会话后重新调用 `CyMediaI18n::setLanguage()`。
 *
 *  @see CyMediaDis, CyMediaDisView, ImagePipeline
 */
#pragma once

#include "common/Export.h"
#include "../Annotation/IItemProvider.h"
#include "../DisplayTypes.h"
#include "../Pipeline/ImagePipeline.h"

#include <QColor>
#include <QObject>
#include <QSize>

class CyMediaDisGrayStretch;
class CyMediaDisGrayTest;
class CyMediaDisView;

namespace CyMedia {

    /**
     * @class CyMedia::CyMediaDisSession
     * @brief 渲染目标 + 可选面板的帧服务与会话状态。
     */
    class CYMEDIA_LIB CyMediaDisSession : public QObject,
        public ImagePipeline::Sink,
        public CyDisDrawItem::IItemProvider {
        Q_OBJECT

    public:
        explicit CyMediaDisSession(QObject* parent = nullptr);
        ~CyMediaDisSession() override;

        CyMediaDisSession(const CyMediaDisSession&) = delete;
        CyMediaDisSession& operator=(const CyMediaDisSession&) = delete;

    signals:
        //==================== 由帧驱动发出的通知 ====================
        /// 图像尺寸或位深变化。
        void imageSizeChanged(int32_t w, int32_t h, int nbit);
        /// 鼠标所在像素的坐标与颜色（isGray 为 true 时 r 表示灰度值）。
        void upPosPix(qint32 x, qint32 y, double r, double g, double b, bool isGray);
        /// 鼠标所在坐标（无图像数据可采样时发出，不会与 upPosPix 同时发出）。
        void upPos(qint32 x, qint32 y);
        /// 直接更新模式下，需要外部重新提供一帧图像。
        void needUpImage();
        /// 拉伸参数变化：type 0=None 1=Gray 2=HSV 3=Lab。
        void stretchChanged(int type, int start, int end, int max);

        //==================== 内部投递信号（实现细节，勿在业务层连接） ====================
        /// 工作线程 -> UI 线程投递：图像信息变化。
        void imageInfoChange(CyMedia::ImageShowInfo info, bool sizeChanged);
        /// 工作线程 -> UI 线程投递：纹理上传完成。
        void imageDataDone(CyMedia::ImageShowInfo info);

    public:
        //==================== 绑定 ====================
        /**
         * @brief 绑定渲染目标。
         * @details 必须在推帧前调用；GL 未初始化时首帧会被丢弃（由调用方重试）。
         * @return view 非空返回 true。
         */
        bool attachView(CyMediaDisView* view);
        CyMediaDisView* view() const;

        /**
         * @brief 面板的父对象（本类自行创建面板时使用）。
         * @details 必须在创建面板前设置；为空时创建的面板没有父对象，
         *          生命周期由调用方负责。
         */
        void setPanelParent(QWidget* parent);
        QWidget* panelParent() const;

        /**
         * @brief 接入标注状态查询能力（可选）。
         * @details 不设置时按"无 ROI / 整幅图像"统计，且视为单图形模式。
         *          子类也可直接重写 `singleItemMode/drawing`；
         *          此时不要再把 `this` 传进来（会造成递归，已被忽略并告警）。
         */
        void setItemProvider(CyDisDrawItem::IItemProvider* provider);

        //==================== ImagePipeline::Sink ====================
        bool isReady() const override;
        void onFrame(const PipelineFrame& frame) override;

        //==================== CyDisDrawItem::IItemProvider ====================
        bool singleItemMode() const override;
        bool drawing() const override;

        //==================== 图像输入 ====================
        /// 设置内部帧缓存队列深度（1~10，默认 3）。
        void setImageStackNum(uint32_t num);
        uint32_t imageStackNum() const;

        /**
         * @brief 推送一帧图像。
         * @param force 队列满时是否覆盖最早帧。
         */
        bool upImageData(const CyMedia::ImageShowInfo& info, void* data, bool force = false);

        /**
         * @brief 推送一帧图像（零拷贝）。`frame->owner` 负责保活，管线不再整帧复制。
         * @details 语义与 upImageData 一致：
         *          - `clearImage()` 后 300ms 内拒帧；
         *          - 外源模式下降级为同步上传（frame 在函数返回前必须有效）；
         *          - 队列模式下限 1 槽时不要配合 `force=true`（会与工作线程撕裂同一缓冲）。
         * @return 成功入队/上传返回 true。
         */
        bool upImageFrame(const CyMedia::ImageShowInfo& info,
                          std::shared_ptr<const CyMedia::FrameBuffer> frame,
                          bool force = false);

        void registerImageCallBack(CyMedia::ImageFrameCallback func, void* pUser);

        //==================== 外部帧源 ====================
        void setExternalSource(bool enable);
        bool isExternalSource() const;
        bool isRendererReady() const;
        void releaseUploadContext();

        //==================== 状态 ====================
        void setInteractionEnabled(bool enable);
        bool isInteractionEnabled() const;

        bool hasImage() const;
        void clearImage();

        void setFrameCache(bool enable);
        bool isFrameCacheEnabled();

        ImageShowInfo imageInfoCopy() const;
        double displayFps() const;
        double dataFps() const;
        bool isDataSlow() const;

        /// 用缓存原始帧采样像素颜色（线程安全）。
        bool samplePixel(int x, int y, double* r, double* g, double* b, bool* gray);

        /**
         * @brief 记录鼠标位置（视图坐标），并在慢速数据源下立即采样。
         * @details 视觉层把 scene 的 mousePosChange 转到这里即可，
         *          像素采样/节流逻辑由会话统一处理。
         */
        void setMousePos(int x, int y);

        /// 停止内部处理线程（销毁前调用可确保工作线程不再访问渲染目标）。
        void stop();

        //==================== 显示效果 ====================
        CyMedia::StretchType stretchType();
        void setStretchType(CyMedia::StretchType type);
        void setStretchPara(uint32_t start = 0, uint32_t end = 0);
        CyMedia::StretchRange stretchRange();
        bool isStretchEnabled();

        CyMedia::DemosaicingMethod Demosaic();
        void setDemosaic(CyMedia::DemosaicingMethod method);
        CyMedia::YUVTransMethod YUVMethod();
        void setYUVMethod(CyMedia::YUVTransMethod method);

        //==================== 缩略图 / 滚动条（帧驱动策略） ====================
        bool thumbnailEnable();
        void setThumbnailEnable(bool enable);
        bool thumbnailAutoEnable();
        void setThumbnailAutoEnable(bool enable);
        QSize thumbnailAutoEnableSize();
        void setThumbnailAutoEnableSize(const QSize size);

        bool zoomScrollBarVisible();
        void setZoomScrollBarVisible(bool show);

        //==================== 可选面板 ====================
        CyMediaDisGrayStretch* stretchPanel() const;
        CyMediaDisGrayTest* grayTestPanel() const;

        /// 灰度拉伸面板；首次调用时按需创建。
        CyMediaDisGrayStretch* ensureStretchPanel();
        /// 灰度测量面板；首次调用时按需创建。
        CyMediaDisGrayTest* ensureGrayTestPanel();

        /// 注入调用方创建的拉伸面板；`owned=false` 时生命周期由调用方负责。
        void setStretchPanel(CyMediaDisGrayStretch* panel, bool owned = false);
        /// 注入调用方创建的测量面板；`owned=false` 时生命周期由调用方负责。
        void setGrayTestPanel(CyMediaDisGrayTest* panel, bool owned = false);

        void setStretchPanelVisible(bool visible);
        void setGrayTestPanelVisible(bool visible);

        /// 面板主题色；已创建的面板立即生效，之后创建的沿用该颜色。
        void setThemeColor(const QColor& color);
        QColor themeColor() const;

        /// 把当前状态（拉伸/去马赛克/YUV/缩略图）同步给处理管线。
        void syncOptions();

    protected:
        /// 跟踪面板显示状态，使管线配置不依赖 UI 对象。
        bool eventFilter(QObject* watched, QEvent* event) override;

        /**
         * @brief 灰度测量面板请求切换 ROI 形状 / 隐藏 / 恢复。
         * @details 默认实现什么都不做：独立装配时由调用方自己连线。
         *          `CyMediaDis` 重写它，把请求转给标注层。
         */
        virtual void onGrayTestDrawModeChange(int drawType, int emitType);

        /// 面板需要一帧时（显示/自动拉伸/ROI 变化）调用。
        void onGrayToolNeedImage();

    private:
        void initSession();
        void ensureFrameContext();
        bool shouldUpdateTools();
        void updateTools(const PipelineFrame& frame);
        bool pushExternal(const ImageShowInfo& info, void* data);

        void imageInfoChangeReceiver(CyMedia::ImageShowInfo info, bool sizeChanged);
        void imageDataDoneReceiver(CyMedia::ImageShowInfo info);
        void onLanguageChanged();

        void onStretchPanelChanged();
        /// 面板切换拉伸类型：回到 Session 重新计算量程/是否重置为全量程。
        void onStretchTypeChangedFromPanel();

        void attachStretchPanel(CyMediaDisGrayStretch* panel, bool owned);
        void attachGrayTestPanel(CyMediaDisGrayTest* panel, bool owned);
        void detachStretchPanel();
        void detachGrayTestPanel();

        bool updateStretchFromPanel();
        void updateStretchForImageInfo(const ImageShowInfo& info);
        void syncStretchPanelFromState();
        void applyStretch(bool requestRepaint);
        bool setStretchState(CyMedia::StretchType type, int start, int end, int max, bool notify);
        /// 指定拉伸类型对应的量程（Lab 固定 0~100；其余取当前图像位深）。
        int stretchMaxForType(CyMedia::StretchType type) const;
        int stretchMaxForCurrentImage() const;

    private:
        class PrivateData;
        PrivateData* d = nullptr;
    };
}
