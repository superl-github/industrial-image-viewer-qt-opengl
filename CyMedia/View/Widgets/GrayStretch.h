/**
 * @file CyMediaDisGrayStretch.h
 * @brief 灰度拉伸（对比度增强）交互控件
 *
 * @details
 * 本类提供了一个基于直方图的可视化交互控件，用于调整图像的灰度/亮度拉伸范围，
 * 以增强图像对比度。核心功能包括：
 *
 * 1. 直方图展示
 *    - 支持 Mono、Bayer、RGB、YUV 等多种图像格式的灰度/亮度直方图绘制；
 *    - 由自绘控件 CyHistogramView 渲染，支持柱形/折线/半透明轮廓三种风格，
 *      "每格灰度级/每格计数"可在界面上精确设置，Y 轴可选自动调整；
 *    - Bayer 图像可选择"按原始数据统计"，跳过去马赛克直接统计 CFA 像素，速度更快。
 *
 * 2. 拉伸区间交互
 *    - 在直方图上叠加一个可拖拽的选区，左右边界分别对应拉伸的起始和结束值；
 *    - 用户可拖拽整体平移，或拖拽左右边缘调整宽度；选区外区域自动压暗；
 *    - 选区宽度受最小限制（默认 10 个灰度级），防止无效区间；
 *    - 同时提供 QSpinBox 微调框，支持键盘精确输入起始/结束值。
 *
 * 3. 自动拉伸
 *    - 提供开关按钮，开启后自动根据直方图分布计算最优拉伸范围（由 CyMediaCalc 库实现），
 *      并自动覆盖手动选区。
 *
 * 4. 拉伸类型选择
 *    - 支持三种拉伸策略：Gray（灰度直接拉伸）、HSV（基于 V 亮度通道）、Lab（基于 L* 明度通道）。
 *    - 针对彩色图像，可有效避免拉伸导致的色偏问题。
 *
 * 5. 竖向布局
 *    - 可通过 setOrientation(Qt::Vertical) 切换为竖向紧凑布局，适合嵌入图像窗口侧边；
 *    - 从上到下依次为：自动拉伸/拉伸类型、直方图（灰度级自下而上，即高值在上、
 *      低值在下）、拉伸上限值、拉伸下限值、复位按钮；
 *    - 复位按钮把拉伸区间恢复为全量程并关闭自动拉伸（不改变拉伸类型）。
 *
 * @note 设计要点
 *    - 本控件不直接修改图像数据，仅输出拉伸参数（起始/结束值）和拉伸类型。
 *    - 外部模块需监听 stretchParaChange 信号，获取参数后执行实际的像素拉伸计算。
 *    - 控件内部通过 needImage 信号主动请求外部更新图像数据（当显示或自动拉伸状态变化时）。
 *    - 拉伸区间/类型的权威状态由外部持有（3.0 起为 `CyMediaDisView`），
 *      本控件只维护用于显示的镜像值，不自行决定位深变化等策略；外部通过
 *      setStretchValue() 单向刷新面板。
 *
 * @note 外部依赖
 *    - 依赖自绘直方图控件 CyHistogramView。
 *    - 依赖 CyMediaCalc 命名空间下的直方图计算和自动拉伸参数计算函数。
 *
 * @see CyMediaCalc::computeGrayHistogram, CyMediaCalc::computeGrayStretchPara
 *
 * @author LLF
 * @date   July 2026
 * @version 2.0
 */
#pragma once
#include "common/Export.h"
#include "common/ImageTypes.h"
#include "CyMediaHistogramAnalysis.h"

#include <QWidget>
#include <QStackedWidget>
#include <QSpinBox>
#include <QComboBox>
#include <QBoxLayout>
#include <QCheckBox>
#include <QColor>
#include <QPointF>
#include <QRect>

namespace CyMedia {
namespace Widgets {

class CyHistogramView;
class CyMediaDisGrayBar;

class CYMEDIA_LIB CyMediaDisGrayStretch : public QWidget {
    Q_OBJECT

public:
    struct StretchValue {
        int32_t start;
        int32_t end;
        int32_t max;
    };

public:
    CyMediaDisGrayStretch(QWidget* parent = nullptr);
    ~CyMediaDisGrayStretch();

public:signals:
    void needImage();
    void stretchParaChange();
    void stretchTypeChanged();
    /// 面板选区变化（拖动、编辑、自动拉伸或 setStretchValue 同步后）。
    void stretchSelectionChanged(int32_t start, int32_t end, int32_t max);

private:signals:
    void transImageType(int index);
    void upStretchRange(int start, int end);
    void upHisRange(int minX, int maxX, int maxY);
    void upEditRange(bool bitChange = false);

public:
    void flushTrans();
    void setThemeColor(QColor color);

    //histogram
    bool upImageData(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe colorOpe);
    /// 使用共享的直方图快照刷新（工作线程调用，不再接触原始像素）。
    /// 快照中 stretch 通道必须有效；自动拉伸仍基于同一份直方图计算。
    bool upHistogram(const HistogramSnapshot& snapshot);
    /// 当前帧是否需要直方图：面板可见，或隐藏但自动拉伸对单色图像仍生效。
    bool needsHistogram(const CyMedia::ImageShowInfo& info) const;
    /// “Bayer 原始数据”统计选项（用于向分析器构造请求）。
    bool rawBayerEnabled() const;

    //layout
    /**
     * @brief 设置面板布局方向。
     * @details
     *  - Horizontal（默认）：直方图在上，区间编辑、Y 轴控制、自动拉伸/拉伸类型
     *    与复位按钮合并为同一行紧凑控制栏，放在直方图下方；
     *  - Vertical：竖向紧凑布局，从上到下依次为控制行（自动拉伸/拉伸类型）、
     *    直方图（灰度级自下而上，高值在上）、拉伸上限值、拉伸下限值、复位按钮；
     *    坐标轴格子等行内控件不显示。
     *  切换方向只改变布局，不改变拉伸参数，也不触发 stretchParaChange。
     */
    void setOrientation(Qt::Orientation orientation);
    Qt::Orientation orientation() const;

    /**
     * @brief 是否显示直方图刻度文字。
     * @param levelLabels 灰度/数值轴刻度（竖向模式位于左侧）。
     * @param countLabels 计数轴刻度（竖向模式位于底部）。
     * @details 竖向嵌入窄侧栏时可关闭灰度刻度文字，把宽度让给直方图。
     */
    void setAxisLabelsVisible(bool levelLabels, bool countLabels);
    bool levelLabelsVisible() const;
    bool countLabelsVisible() const;

    /// 左上角灰度/数量读数框显示开关；嵌入全宽紧凑布局时可关闭，给直方图让出空间。
    void setReadoutVisible(bool visible);
    bool readoutVisible() const;

    //stretch
    CyMedia::StretchType stretchtype();
    StretchValue stretchValue();
    bool isAutoStretch();

    /// 用外部值刷新面板 UI（内部 blockSignals，不触发 stretchParaChange）。
    void setStretchValue(CyMedia::StretchType type,
        int32_t start, int32_t end, int32_t max);
    /// 外部手动设置时关闭面板自动拉伸；不触发信号。
    void setAutoStretch(bool on);
    /// 直方图绘图区在本面板坐标系中的矩形（用于和外部色条等控件对齐）。
    QRect histogramPlotRect() const;
    /// 竖向模式下限制直方图最大宽度（0 表示铺满面板），水平居中显示；横向模式不受影响。
    void setHistogramMaximumWidth(int width);
    int histogramMaximumWidth() const;
    /// 是否在直方图旁显示渐变条（默认隐藏）。
    void setGrayBarVisible(bool visible);
    bool grayBarVisible() const;
    /// 内置渐变条；颜色表由外部通过 loadColorMap()/setColorMapData() 设置。
    CyMediaDisGrayBar* grayBar() const;
    /// 复位拉伸区间为全量程并关闭自动拉伸（不改变拉伸类型）；区间变化时发出 stretchParaChange。
    void resetStretch();

protected:
    void closeEvent(QCloseEvent* event)override;
    void showEvent(QShowEvent* event)override;
    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    void initGUI();
    /// 竖向模式下把顶部控制行收紧到当前控件需要的单行高度。
    void updateControlRowHeight();
    /// 让渐变条的绘制区与直方图绘图区对齐。
    void updateGrayBarAlignment();

    void onStartValueEdit(int start);
    void onEndValueEdit(int end);

    void onAutoStretchChange(bool enable);
    void onStretchTypeChange(int idx);
    void onRawBayerChange(bool enable);

    /// 按当前方向重建主布局（只移动控件，不改变拉伸状态）。
    void applyOrientation();
    /// 用 d->mHisData 刷新直方图显示、量程与自动拉伸（upImageData / upHistogram 共用）。
    void applyHistogram(const CyMedia::ImageShowInfo& info, const CyMedia::ImageColorOpe& colorOpe);

    void upSelectRectChange(int32_t start, int32_t end, bool needSignals = true);
    void onUpSelectRectRange(int32_t start, int32_t end);
    void onUpEditorNumber(int32_t start, int32_t end);

    void onTransImageType(int index);
    void onUpStretchRange(int start, int end);
    void onUpHisRange(int minX, int maxX, int maxY);
    void onUpEditRange(bool bitChange = false);

    /// 直方图选区拖动：UI 立即更新，stretchParaChange 按固定间隔合并发送。
    void onSelectionChanged(double start, double end);
    /// 拖动结束（鼠标松开）：补发一次最终值，保证最后一次一定准确。
    void onSelectionEditFinished();

    /// 同步"每格"编辑框与控件状态（不触发信号）。
    void syncAxisControls();
    void updateAxisRanges();
    /// 按拉伸类型刷新 X 轴标题（Grayscale / Brightness）。
    void updateAxisTitle();

private:
    struct PrivateData;
    PrivateData* d = nullptr;
};

} // namespace Widgets
} // namespace CyMedia
