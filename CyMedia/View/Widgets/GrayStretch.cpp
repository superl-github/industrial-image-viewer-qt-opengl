#include "GrayStretch.h"
#include "GrayBar.h"

#include "Calculate.h"
#include "common/CyMediaLog.h"
#include "../Widgets/CyCellStepper.h"
#include "../Widgets/CyHistogramView.h"
#include "../Widgets/cycustomwidget.h"

#include <QBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QElapsedTimer>
#include <QTimer>

#include <atomic>
#include <cmath>

namespace CyMedia {
namespace Widgets {

enum grayHistogrameIndex {
    hisI_Gray = 0,
    hisI_R,
    hisI_G,
    hisI_B
};

namespace {
    /// 直方图桶数上限：超过后 Calculate 会分配巨量内存，这里直接拒绝并提示。
    const int kMaxHistogramBits = 20;

    /// 拖动选区时 stretchParaChange 的最小发送间隔（毫秒）。
    /// 大图重处理耗时高，拖动过程中合并请求；松开鼠标时再补发最终值。
    const int kStretchDragThrottleMs = 50;

    /// 同一幅图像的直方图/自动拉伸最小重算间隔（毫秒）。
    /// 直方图、自动拉伸是慢变量，5Hz 已足够；图像信息变化或用户改变选项时立即重算。
    const int kHistogramUpdateIntervalMs = 200;
}

struct CyMediaDisGrayStretch::PrivateData {
public:
    //UI
    QColor mThemeColor = QColor(0x2a, 0xa3, 0xc6);
    bool mIsInit = false;
    Qt::Orientation orientation = Qt::Horizontal;

    CyHistogramView* mHisView = nullptr;

    CyCellStepper* mYCellStep = nullptr;
    QCheckBox* mAutoYBox = nullptr;
    QCheckBox* mRawBayerBox = nullptr;

    QSpinBox* mStartNumberBox = nullptr;
    QSpinBox* mEndNumberBox = nullptr;

    QStackedWidget* mControlTab = nullptr;

    QLabel* mAutoStretchLab = nullptr;
    CustomWidget::CyCheckButton* mAutoStretchBtn = nullptr;

    QLabel* mRGBStretchTypeLab = nullptr;
    QComboBox* mRGBStretchTypeBox = nullptr;

    // layout containers
    QVBoxLayout* mMainLayout = nullptr;
    QWidget* mFooterW = nullptr;
    QHBoxLayout* mFooterLayout = nullptr;
    QWidget* mHistRowW = nullptr;
    QHBoxLayout* mHistRowLayout = nullptr;
    CyMediaDisGrayBar* mGrayBar = nullptr;
    bool mGrayBarVisible = false;
    QWidget* mRangeW = nullptr;
    QHBoxLayout* mRangeLayout = nullptr;
    QWidget* mAxisW = nullptr;
    QWidget* mEndRowW = nullptr;
    QWidget* mStartRowW = nullptr;
    QHBoxLayout* mEndRowLayout = nullptr;
    QHBoxLayout* mStartRowLayout = nullptr;
    QLabel* mEndLab = nullptr;
    QLabel* mStartLab = nullptr;
    QPushButton* mResetBtn = nullptr;
    int mHistMaxWidth = 0;
    QSizePolicy mRGBStretchTypeLabPolicy;

    //histogram
    std::vector<double> mHisData;
    int32_t mImageBit = 8;
    int mLastUnsupportedBit = -1;
    int32_t mXLevels = 256;
    int32_t mYHint = 1000;
    bool mMonoTab = true;
    QElapsedTimer mLastHistogramUpdate;
    CyMedia::ImageShowInfo mLastHistogramInfo;
    /// UI 线程（显示/选项变化）请求立即重算；工作线程读到后清掉，避免跨线程碰 QElapsedTimer。
    std::atomic<bool> mForceHistogramUpdate{ false };

    // stretch
    StretchValue mStretchValue{ 0, 255, 255 };
    CyMedia::StretchType mStretchType = CyMedia::stretch_None;
    bool mAutostretch = false;
    bool mRawBayer = false;
    double mSelect_max = 255;
    double mSelect_min_width = 10.0;

    // 拖动选区时的 stretchParaChange 节流
    QTimer* mStretchEmitTimer = nullptr;
    bool mStretchEmitPending = false;
    bool mSelectionDragging = false;
};

CyMediaDisGrayStretch::CyMediaDisGrayStretch(QWidget* parent /*= nullptr*/)
    :QWidget(parent) {
    d = new CyMediaDisGrayStretch::PrivateData;
    initGUI();
}

CyMediaDisGrayStretch::~CyMediaDisGrayStretch() {
    delete d;
    d = nullptr;
}

void CyMediaDisGrayStretch::flushTrans() {
    d->mAutoStretchLab->setText(tr("Automatic"));

    d->mRGBStretchTypeLab->setText(tr("Stretching methods"));
    int32_t idx = 0;
    d->mRGBStretchTypeBox->setItemText(idx++, tr("None"));
    d->mRGBStretchTypeBox->setItemText(idx++, tr("Gray"));
    d->mRGBStretchTypeBox->setItemText(idx++, tr("HSV"));
    d->mRGBStretchTypeBox->setItemText(idx++, tr("Lab"));

    d->mYCellStep->setCaption(tr("Y/cell"));
    d->mAutoYBox->setText(tr("Auto Y"));
    d->mRawBayerBox->setText(tr("Bayer raw data"));
    d->mEndLab->setText(tr("Upper limit"));
    d->mStartLab->setText(tr("Lower limit"));
    d->mResetBtn->setText(tr("Reset"));

    d->mHisView->setChannelName(CyHistogramView::Ch_Gray, tr("Quantity"));
    updateAxisTitle();
    updateControlRowHeight();
}

void CyMediaDisGrayStretch::setThemeColor(QColor color) {
    d->mHisView->setThemeColor(color);
    d->mHisView->setSeriesColor(CyHistogramView::Ch_Gray, color);
    d->mYCellStep->setThemeColor(color);

    color.setAlpha(0xFF);
    d->mAutoStretchBtn->setEnableCheckColor(color);
}

void CyMediaDisGrayStretch::setOrientation(Qt::Orientation orientation) {
    if (d->orientation == orientation) return;
    d->orientation = orientation;
    applyOrientation();
}

Qt::Orientation CyMediaDisGrayStretch::orientation() const {
    return d->orientation;
}

void CyMediaDisGrayStretch::setAxisLabelsVisible(bool levelLabels, bool countLabels) {
    d->mHisView->setAxisLabelsVisible(levelLabels, countLabels);
    updateGrayBarAlignment();
}

bool CyMediaDisGrayStretch::levelLabelsVisible() const {
    return d->mHisView->levelLabelsVisible();
}

bool CyMediaDisGrayStretch::countLabelsVisible() const {
    return d->mHisView->countLabelsVisible();
}

void CyMediaDisGrayStretch::setReadoutVisible(bool visible) {
    d->mHisView->setReadoutVisible(visible);
}

bool CyMediaDisGrayStretch::readoutVisible() const {
    return d->mHisView->readoutVisible();
}

void CyMediaDisGrayStretch::updateControlRowHeight() {
    if (!d->mControlTab) return;

    const bool vertical = (d->orientation == Qt::Vertical);
    if (!vertical) {
        d->mControlTab->setMinimumHeight(0);
        d->mControlTab->setMaximumHeight(QWIDGETSIZE_MAX);
        d->mControlTab->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Minimum);
        return;
    }

    // 直接按可见控件计算行高，不用 QStackedWidget::sizeHint():
    // 隐藏的 RGB 页在窄宽度下标签换行，会把堆叠控件的公共高度撑大。
    int rowHeight = qMax(d->mAutoStretchBtn->minimumSizeHint().height(),
        d->mRGBStretchTypeBox->minimumSizeHint().height());
    rowHeight = qMax(rowHeight, d->mAutoStretchLab->minimumSizeHint().height());
    rowHeight = qMax(rowHeight, d->mRGBStretchTypeLab->minimumSizeHint().height());
    rowHeight = qMax(rowHeight, 24);
    d->mControlTab->setFixedHeight(rowHeight);
    d->mControlTab->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CyMediaDisGrayStretch::applyOrientation() {
    const bool vertical = (d->orientation == Qt::Vertical);

    // 清空主布局和横向控制栏：这里只取走布局项（不删除控件），随后按方向重新排列。
    while (QLayoutItem* item = d->mMainLayout->takeAt(0)) {
        delete item;
    }
    while (QLayoutItem* item = d->mFooterLayout->takeAt(0)) {
        delete item;
    }
    while (QLayoutItem* item = d->mHistRowLayout->takeAt(0)) {
        delete item;
    }

    // 上下限编辑框在横向（同一行）与竖向（各占一行）容器之间移动。
    d->mRangeLayout->removeWidget(d->mStartNumberBox);
    d->mRangeLayout->removeWidget(d->mEndNumberBox);
    d->mEndRowLayout->removeWidget(d->mEndNumberBox);
    d->mStartRowLayout->removeWidget(d->mStartNumberBox);

    if (vertical) {
        d->mEndRowLayout->addWidget(d->mEndNumberBox, 1);
        d->mStartRowLayout->addWidget(d->mStartNumberBox, 1);

        d->mGrayBar->setOrientation(Qt::Vertical);
        d->mResetBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        d->mMainLayout->addWidget(d->mControlTab);
        const bool useHistRow = d->mGrayBarVisible || d->mHistMaxWidth > 0;
        if (useHistRow) {
            if (d->mHistMaxWidth > 0) {
                d->mHisView->setMaximumWidth(d->mHistMaxWidth);
                d->mHistRowLayout->addStretch(1);
                d->mHistRowLayout->addWidget(d->mHisView);
                if (d->mGrayBarVisible) {
                    d->mHistRowLayout->addSpacing(4);
                    d->mHistRowLayout->addWidget(d->mGrayBar);
                }
                d->mHistRowLayout->addStretch(1);
            }
            else {
                d->mHisView->setMaximumWidth(QWIDGETSIZE_MAX);
                d->mHistRowLayout->addWidget(d->mHisView, 1);
                if (d->mGrayBarVisible) {
                    d->mHistRowLayout->addSpacing(4);
                    d->mHistRowLayout->addWidget(d->mGrayBar);
                }
            }
            d->mMainLayout->addWidget(d->mHistRowW, 1);
        }
        else {
            d->mHisView->setMaximumWidth(QWIDGETSIZE_MAX);
            d->mMainLayout->addWidget(d->mHisView, 1);
        }
        d->mMainLayout->addWidget(d->mEndRowW);
        d->mMainLayout->addWidget(d->mStartRowW);
        d->mMainLayout->addWidget(d->mResetBtn);
    }
    else {
        d->mRangeLayout->insertWidget(0, d->mStartNumberBox);
        d->mRangeLayout->addWidget(d->mEndNumberBox);

        d->mGrayBar->setOrientation(Qt::Horizontal);
        // 横向模式：控制项全部并成一行，避免每个小控件各占一行造成大面积留白
        d->mRangeW->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        d->mAxisW->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        d->mResetBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        d->mFooterLayout->addWidget(d->mRangeW);
        d->mFooterLayout->addWidget(d->mAxisW);
        d->mFooterLayout->addStretch(1);
        d->mFooterLayout->addWidget(d->mControlTab);
        d->mFooterLayout->addWidget(d->mResetBtn);

        d->mHisView->setMaximumWidth(QWIDGETSIZE_MAX);
        if (d->mGrayBarVisible) {
            d->mMainLayout->addWidget(d->mGrayBar);
        }
        d->mMainLayout->addWidget(d->mHisView, 1);
        d->mMainLayout->addWidget(d->mFooterW);
    }

    // 不属于当前方向的容器必须显式隐藏：它们仍是 this 的子控件，
    // 不在布局里时若不隐藏会叠在控件左上角。
    d->mRangeW->setVisible(!vertical);
    d->mAxisW->setVisible(!vertical);
    d->mFooterW->setVisible(!vertical);
    d->mHistRowW->setVisible(vertical && (d->mGrayBarVisible || d->mHistMaxWidth > 0));
    d->mGrayBar->setVisible(d->mGrayBarVisible);
    d->mEndRowW->setVisible(vertical);
    d->mStartRowW->setVisible(vertical);

    //竖向窄侧栏：允许拉伸类型标签换行/收缩，避免英文长标签把面板撑宽。
    if (vertical) {
        d->mRGBStretchTypeLab->setWordWrap(true);
        QSizePolicy policy = d->mRGBStretchTypeLabPolicy;
        policy.setHorizontalPolicy(QSizePolicy::Ignored);
        d->mRGBStretchTypeLab->setSizePolicy(policy);
    }
    else {
        d->mRGBStretchTypeLab->setWordWrap(false);
        d->mRGBStretchTypeLab->setSizePolicy(d->mRGBStretchTypeLabPolicy);
    }

    d->mHisView->setOrientation(vertical
        ? CyHistogramView::Vertical : CyHistogramView::Horizontal);

    updateControlRowHeight();
    d->mMainLayout->activate();
    d->mGrayBar->setSelection(
        d->mStretchValue.start, d->mStretchValue.end, d->mStretchValue.max);
    updateGrayBarAlignment();
    updateGeometry();
}

void CyMediaDisGrayStretch::updateAxisTitle() {
    if (d->mStretchType == CyMedia::stretch_Gray || d->mStretchType == CyMedia::stretch_None) {
        d->mHisView->setAxisTitles(tr("Grayscale"), tr("Quantity"));
    }
    else {
        d->mHisView->setAxisTitles(tr("Brightness"), tr("Quantity"));
    }
}

bool CyMediaDisGrayStretch::upImageData(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe colorOpe) {
    if (false == this->isVisible()) {
        if (false == d->mAutostretch || false == info.isMono()) {
            return false;
        }
    }
    if (!data) {
        CyMediaLog::instance().log_printf_Error(
            "[GrayStretch] null image data: %dx%d bit=%d format=%d",
            info.width, info.height, int(info.bit), int(info.format));
        return false;
    }
    if (info.bit < 1 || info.bit > kMaxHistogramBits) {
        if (d->mLastUnsupportedBit != info.bit) {
            d->mLastUnsupportedBit = info.bit;
            CyMediaLog::instance().log_printf_Warning(
                "[GrayStretch] unsupported bit depth %d (supported 1..%d), histogram update skipped",
                int(info.bit), int(kMaxHistogramBits));
        }
        return false;
    }
    d->mLastUnsupportedBit = -1;

    // 同一幅图像按固定节拍重算，避免每帧都在工作线程上做整幅直方图。
    // 分辨率/格式/位深变化时立即重算；显示/选项变化由 showEvent/各类 on*Change 复位计时器。
    if (d->mLastHistogramUpdate.isValid()
        && d->mLastHistogramUpdate.elapsed() < kHistogramUpdateIntervalMs
        && false == d->mForceHistogramUpdate.load(std::memory_order_acquire)
        && d->mLastHistogramInfo == info) {
        return false;
    }
    d->mLastHistogramUpdate.restart();
    d->mLastHistogramInfo = info;
    d->mForceHistogramUpdate.store(false, std::memory_order_release);

    //更新直方图（None 只是“不拉伸”，直方图仍按灰度统计）
    const CyMedia::StretchType histogramType =
        (d->mStretchType == CyMedia::stretch_None)
        ? CyMedia::stretch_Gray : d->mStretchType;
    if (info.isMono()) {
        double maxV, minV, aveV;
        CyMediaCalc::computeGrayHistogram(data, info,
            d->mHisData,
            &maxV, &minV, &aveV);
    }
    else if (info.isBayer()) {
        //按原始数据统计：跳过去马赛克，直接统计 CFA 像素，耗时大幅下降
        const CyMedia::DemosaicingMethod func = d->mRawBayer
            ? CyMedia::DEMOSAIC_NONE : colorOpe.bayerFunc;
        const CyMedia::StretchType type = d->mRawBayer
            ? CyMedia::stretch_Gray : histogramType;
        CyMediaCalc::computeBayerHistogram(data, info,
            d->mHisData,
            type,
            func);
    }
    else if (info.isYUV()) {
        CyMediaCalc::computerYUVHistogram(data, info,
            d->mHisData,
            histogramType,
            colorOpe.YUVFunc);
    }
    else {
        CyMediaCalc::computeRGBHistogram(data, info,
            d->mHisData,
            histogramType);
    }

    if (d->mHisData.empty()) {
        //未支持的格式或不支持的类型：清空曲线，避免显示上一帧
        d->mHisView->setSeriesData(CyHistogramView::Ch_Gray, nullptr, 0);
        return false;
    }

    applyHistogram(info, colorOpe);
    return true;
}

    bool CyMediaDisGrayStretch::upHistogram(const HistogramSnapshot& snapshot) {
    const CyMedia::ImageShowInfo& info = snapshot.info;

    //与 upImageData 相同的可见性策略：隐藏时只有单色自动拉伸仍需要更新。
    if (false == this->isVisible()) {
        if (false == d->mAutostretch || false == info.isMono()) {
            return false;
        }
    }
    if (info.bit < 1 || info.bit > kMaxHistogramBits) {
        if (d->mLastUnsupportedBit != info.bit) {
            d->mLastUnsupportedBit = info.bit;
            CyMediaLog::instance().log_printf_Warning(
                "[GrayStretch] unsupported bit depth %d (supported 1..%d), histogram update skipped",
                int(info.bit), int(kMaxHistogramBits));
        }
        return false;
    }
    d->mLastUnsupportedBit = -1;

    if (false == snapshot.stretchValid || snapshot.stretch.empty()) {
        d->mHisView->setSeriesData(CyHistogramView::Ch_Gray, nullptr, 0);
        return false;
    }

    //快照必须按面板当前选项生成，否则阈值/直方图类型会与界面不一致；等下一次分析即可。
    if (snapshot.stretchType != d->mStretchType || snapshot.stretchRawBayer != d->mRawBayer) {
        return false;
    }

    d->mHisData = snapshot.stretch;
    applyHistogram(info, snapshot.colorOpe);
    return true;
}

bool CyMediaDisGrayStretch::needsHistogram(const CyMedia::ImageShowInfo& info) const {
    if (this->isVisible()) return true;
    return d->mAutostretch && info.isMono();
}

bool CyMediaDisGrayStretch::rawBayerEnabled() const {
    return d->mRawBayer;
}

void CyMediaDisGrayStretch::applyHistogram(const CyMedia::ImageShowInfo& info,
    const CyMedia::ImageColorOpe& colorOpe) {
    //切换单色/彩色页签（工作线程只改镜像状态，界面通过排队信号更新）
    const bool tMono = info.isMono(colorOpe);
    if (tMono != d->mMonoTab) {
        d->mMonoTab = tMono;
        emit transImageType(tMono ? 0 : 1);
    }

    d->mImageBit = info.bit;
    //计算直方图（31 位时 1<<31 不适合用 int 表示）
    const double maxBitValue = double(info.bitRange());
    int stretchMax = int(maxBitValue - 1);
    if (d->mStretchType == CyMedia::stretch_Lab) {
        stretchMax = 100;
    }

    //更新拉伸边界范围
    if (stretchMax != d->mSelect_max) {
        d->mSelect_max = stretchMax;
        emit upEditRange(true);
    }

    d->mHisView->setSeriesData(CyHistogramView::Ch_Gray,
        d->mHisData.data(), int(d->mHisData.size()));

    //X 轴：0 ~ 最大 bit 值（Lab 为 0~100）
    d->mXLevels = (d->mStretchType == CyMedia::stretch_Lab) ? 101 : int(maxBitValue);
    if (d->mXLevels < 2) d->mXLevels = 2;

    //计算Y轴显示范围：优先显示全部数据，极端尖峰做截断
    const double calcHisMaxY = CyMediaCalc::determineYAxisMax(d->mHisData, int(d->mHisData.size() * 0.02));
    d->mYHint = qMax(1, int(calcHisMaxY));

    emit upHisRange(0, d->mXLevels - 1, d->mYHint);

    //自动拉伸（单色直方图才有意义）
    if (d->mAutostretch && d->mMonoTab) {
        int32_t start, end;
        CyMediaCalc::computeGrayStretchPara(d->mHisData, start, end);
        emit upStretchRange(start, end);
    }
}

CyMedia::StretchType CyMediaDisGrayStretch::stretchtype() {
    return d->mStretchType;
}

CyMediaDisGrayStretch::StretchValue CyMediaDisGrayStretch::stretchValue() {
    return d->mStretchValue;
}

bool CyMediaDisGrayStretch::isAutoStretch() {
    return d->mAutoStretchBtn->isChecked() && d->mControlTab->currentIndex() == 0;
}

QRect CyMediaDisGrayStretch::histogramPlotRect() const {
    if (!d->mHisView) return QRect();
    const QRect plot = d->mHisView->plotRect();
    if (!plot.isValid()) return QRect();
    return QRect(d->mHisView->mapTo(this, plot.topLeft()), plot.size());
}

void CyMediaDisGrayStretch::setHistogramMaximumWidth(int width) {
    width = qMax(0, width);
    if (d->mHistMaxWidth == width) return;
    d->mHistMaxWidth = width;
    applyOrientation();
}

int CyMediaDisGrayStretch::histogramMaximumWidth() const {
    return d->mHistMaxWidth;
}

void CyMediaDisGrayStretch::setGrayBarVisible(bool visible) {
    if (d->mGrayBarVisible == visible) return;
    d->mGrayBarVisible = visible;
    applyOrientation();
}

bool CyMediaDisGrayStretch::grayBarVisible() const {
    return d->mGrayBarVisible;
}

CyMediaDisGrayBar* CyMediaDisGrayStretch::grayBar() const {
    return d->mGrayBar;
}

void CyMediaDisGrayStretch::updateGrayBarAlignment() {
    if (!d->mGrayBar || !d->mHisView || !d->mGrayBarVisible) return;
    const QRect plot = d->mHisView->plotRect();
    if (!plot.isValid() || plot.isEmpty()) return;

    if (d->orientation == Qt::Vertical) {
        d->mGrayBar->setHorizontalMargins(0, 0);
        d->mGrayBar->setVerticalMargins(qMax(0, plot.top()),
            qMax(0, d->mHisView->height() - (plot.top() + plot.height())));
    }
    else {
        d->mGrayBar->setVerticalMargins(0, 0);
        d->mGrayBar->setHorizontalMargins(qMax(0, plot.left()),
            qMax(0, d->mHisView->width() - (plot.left() + plot.width())));
    }
}

void CyMediaDisGrayStretch::setStretchValue(CyMedia::StretchType type, int32_t start, int32_t end, int32_t max) {
    if (max <= 0) return;

    const int32_t minW = int32_t(d->mSelect_min_width);
    max = qMax(max, minW + 1);
    start = qBound(0, start, max - minW);
    end = qBound(minW, end, max);
    if (end <= start) end = qMin(max, start + minW);

    d->mStretchType = type;
    d->mSelect_max = double(max);
    d->mStretchValue = { start, end, max };

    {
        QSignalBlocker b(d->mRGBStretchTypeBox);
        d->mRGBStretchTypeBox->setCurrentIndex(int(type));
    }
    updateAxisTitle();

    {
        QSignalBlocker b(d->mStartNumberBox);
        d->mStartNumberBox->setRange(0, int(max - minW));
        d->mStartNumberBox->setValue(start);
    }
    {
        QSignalBlocker b(d->mEndNumberBox);
        d->mEndNumberBox->setRange(int(minW), int(max));
        d->mEndNumberBox->setValue(end);
    }

    d->mHisView->setXMaxRange(max);
    d->mHisView->setSelection(start, end);
    d->mGrayBar->setSelection(start, end, max);
    syncAxisControls();
    emit stretchSelectionChanged(start, end, max);
}

void CyMediaDisGrayStretch::setAutoStretch(bool on) {
    if (d->mAutostretch == on) return;
    d->mAutostretch = on;
    QSignalBlocker b(d->mAutoStretchBtn);
    d->mAutoStretchBtn->setChecked(on);
    d->mForceHistogramUpdate.store(true, std::memory_order_release);
}

void CyMediaDisGrayStretch::resetStretch() {
    const int32_t maxV = int32_t(d->mSelect_max);
    if (maxV <= 0) return;

    // 自动拉伸会在下一帧重新覆盖区间，复位时必须一并关闭（不触发 needImage）。
    if (d->mAutostretch) {
        d->mAutostretch = false;
        QSignalBlocker blocker(d->mAutoStretchBtn);
        d->mAutoStretchBtn->setChecked(false);
    }

    // 丢掉还没发出的拖动节流，避免复位后又被旧值覆盖。
    d->mSelectionDragging = false;
    if (d->mStretchEmitTimer) {
        d->mStretchEmitTimer->stop();
        d->mStretchEmitPending = false;
    }

    d->mStretchValue.max = maxV;
    if (d->mStretchValue.start == 0 && d->mStretchValue.end == maxV) {
        return;
    }

    if (d->mStretchType == CyMedia::stretch_None) {
        // None 状态下没有生效的拉伸：只复位显示值，不把类型自动切到 Gray。
        d->mStretchValue.start = 0;
        d->mStretchValue.end = maxV;
        d->mHisView->setSelection(0, maxV);
        onUpEditorNumber(0, maxV);
        return;
    }

    upSelectRectChange(0, maxV, true);
}

void CyMediaDisGrayStretch::closeEvent(QCloseEvent* event) {
    QWidget::closeEvent(event);
    if (parent()) {
        hide();
    }
    else {
        close();
    }
}

void CyMediaDisGrayStretch::showEvent(QShowEvent* event) {
    d->mForceHistogramUpdate.store(true, std::memory_order_release);
    updateControlRowHeight();
    updateGrayBarAlignment();
    d->mHisView->setAutoY(true);
    syncAxisControls();
    emit needImage();
    QWidget::showEvent(event);
}


bool CyMediaDisGrayStretch::eventFilter(QObject* obj, QEvent* event) {
    if (event->type() == QEvent::Wheel && (obj->inherits("QSpinBox") || obj->inherits("QComboBox"))) return true;
    if (obj == d->mHisView
        && (event->type() == QEvent::Resize
            || event->type() == QEvent::Show
            || event->type() == QEvent::LayoutRequest)) {
        updateGrayBarAlignment();
    }

    return QWidget::eventFilter(obj, event);
}

void CyMediaDisGrayStretch::onStartValueEdit(int start) {
    if (d->mStretchValue.start == start) {
        return;
    }
    if (start >= d->mStretchValue.end) {
        start = qMax(0, d->mStretchValue.end - 1);
    }
    upSelectRectChange(start, d->mStretchValue.end);
}

void CyMediaDisGrayStretch::onEndValueEdit(int end) {
    if (d->mStretchValue.end == end) {
        return;
    }
    if (end <= d->mStretchValue.start) {
        end = qMin(int(d->mSelect_max), d->mStretchValue.start + 1);
    }
    upSelectRectChange(d->mStretchValue.start, end);
}

void CyMediaDisGrayStretch::onAutoStretchChange(bool enable) {
    if (d->mAutostretch == enable)
        return;
    d->mAutostretch = enable;
    d->mForceHistogramUpdate.store(true, std::memory_order_release);
    emit needImage();
}

void CyMediaDisGrayStretch::onStretchTypeChange(int idx) {
    d->mStretchType = CyMedia::StretchType(idx);
    updateAxisTitle();
    if (d->mStretchType == CyMedia::stretch_Lab && d->mSelect_max != 100) {
        d->mSelect_max = 100;
        onUpEditRange(true);
    }
    d->mForceHistogramUpdate.store(true, std::memory_order_release);
    emit stretchTypeChanged();
    emit needImage();
}

void CyMediaDisGrayStretch::onRawBayerChange(bool enable) {
    if (d->mRawBayer != enable) {
        d->mRawBayer = enable;
    }
    d->mForceHistogramUpdate.store(true, std::memory_order_release);
    emit needImage();
}

void CyMediaDisGrayStretch::upSelectRectChange(int32_t start, int32_t end, bool needSignals /* = true*/) {
    const int32_t maxV = int32_t(d->mSelect_max);
    if (start < 0) start = 0;
    if (end > maxV) end = maxV;
    if (end - start < int32_t(d->mSelect_min_width)) {
        end = qMin(maxV, start + int32_t(d->mSelect_min_width));
        if (end - start < int32_t(d->mSelect_min_width)) {
            start = qMax(0, end - int32_t(d->mSelect_min_width));
        }
    }

    d->mStretchValue.start = start;
    d->mStretchValue.end = end;

    // None 状态下用户拖动/编辑选区，视为开始拉伸：单色默认 Gray，彩色默认 HSV。
    if (d->mStretchType == CyMedia::stretch_None) {
        d->mStretchType = d->mMonoTab ? CyMedia::stretch_Gray : CyMedia::stretch_HSV;
        {
            QSignalBlocker b(d->mRGBStretchTypeBox);
            d->mRGBStretchTypeBox->setCurrentIndex(int(d->mStretchType));
        }
        updateAxisTitle();
    }

    d->mHisView->setSelection(start, end);
    onUpEditorNumber(start, end);
    d->mGrayBar->setSelection(start, end, maxV);
    emit stretchSelectionChanged(start, end, maxV);

    if (needSignals) {
        emit stretchParaChange();
    }
}

void CyMediaDisGrayStretch::onUpSelectRectRange(int32_t start, int32_t end) {
    d->mHisView->setSelection(start, end);
    emit stretchParaChange();
}

void CyMediaDisGrayStretch::onUpEditorNumber(int32_t start, int32_t end) {
    {
        QSignalBlocker blocker(d->mStartNumberBox);
        d->mStartNumberBox->setValue(start);
    }
    {
        QSignalBlocker blocker(d->mEndNumberBox);
        d->mEndNumberBox->setValue(end);
    }
}

void CyMediaDisGrayStretch::initGUI() {
    if (d->mIsInit)
        return;
    d->mIsInit = true;

    //histogram
    d->mHisView = new CyHistogramView(this);
    d->mHisView->setDisplayStyle(CyHistogramView::Style_Area);
    d->mHisView->setCellPixelSize(QSize(58, 34));
    d->mHisView->setXMaxRange(255);
    d->mHisView->setSelectionEnabled(true);
    d->mHisView->setSelectionMinWidth(d->mSelect_min_width);
    d->mHisView->setSelection(d->mStretchValue.start, d->mStretchValue.end);
    d->mHisView->setSeriesColor(CyHistogramView::Ch_Gray, d->mThemeColor);
    d->mHisView->setSeriesVisible(CyHistogramView::Ch_Gray, true);
    //X 轴固定为全量程（0 ~ 最大 bit 值），不提供缩放/平移
    d->mHisView->setXAdjustable(false);
    d->mHisView->installEventFilter(this);

    // 可选的内置渐变条，默认隐藏，由 setGrayBarVisible() 打开
    d->mGrayBar = new CyMediaDisGrayBar(this);
    d->mGrayBar->hide();

    //格子
    d->mYCellStep = new CyCellStepper(CyCellStepper::Vertical, this);
    d->mYCellStep->setRange(1, 1000000000);
    d->mYCellStep->setValue(1);
    d->mAutoYBox = new QCheckBox(this);
    d->mAutoYBox->setChecked(true);

    d->mRawBayerBox = new QCheckBox(this);
    d->mRawBayerBox->setChecked(false);

    //Ctroll
    d->mStartNumberBox = new QSpinBox(this);
    d->mStartNumberBox->setMouseTracking(false);
    d->mStartNumberBox->setKeyboardTracking(false);
    d->mStartNumberBox->setRange(0, int(d->mSelect_max - d->mSelect_min_width));
    d->mStartNumberBox->setValue(d->mStretchValue.start);
    d->mStartNumberBox->installEventFilter(this);
    d->mEndNumberBox = new QSpinBox(this);
    d->mEndNumberBox->setMouseTracking(false);
    d->mEndNumberBox->setKeyboardTracking(false);
    d->mEndNumberBox->setRange(int(d->mSelect_min_width), int(d->mSelect_max));
    d->mEndNumberBox->setValue(d->mStretchValue.end);
    d->mEndNumberBox->installEventFilter(this);

    d->mControlTab = new QStackedWidget(this);

    d->mAutoStretchLab = new QLabel(this);
    d->mAutoStretchBtn = new CustomWidget::CyCheckButton(this);
    d->mAutoStretchBtn->setChecked(d->mAutostretch);

    d->mRGBStretchTypeLab = new QLabel(this);
    d->mRGBStretchTypeLabPolicy = d->mRGBStretchTypeLab->sizePolicy();
    d->mRGBStretchTypeBox = new QComboBox(this);
    d->mRGBStretchTypeBox->installEventFilter(this);
    d->mRGBStretchTypeBox->addItem("");
    d->mRGBStretchTypeBox->addItem("");
    d->mRGBStretchTypeBox->addItem("");
    d->mRGBStretchTypeBox->addItem("");
    d->mRGBStretchTypeBox->setCurrentIndex(int(CyMedia::stretch_None));

    //layout
    QWidget* grayCtrW = new QWidget(this);
    QHBoxLayout* grayCtrLayout = new QHBoxLayout(grayCtrW);
    grayCtrLayout->setContentsMargins(0, 0, 0, 0);
    grayCtrLayout->addItem(new QSpacerItem(20, 20, QSizePolicy::Expanding, QSizePolicy::Minimum));
    grayCtrLayout->addWidget(d->mAutoStretchLab);
    grayCtrLayout->addWidget(d->mAutoStretchBtn);

    QWidget* rgbCtrW = new QWidget(this);
    QHBoxLayout* rgbCtrLyout = new QHBoxLayout(rgbCtrW);
    rgbCtrLyout->setContentsMargins(0, 0, 0, 0);
    rgbCtrLyout->addItem(new QSpacerItem(20, 20, QSizePolicy::Expanding, QSizePolicy::Minimum));
    rgbCtrLyout->addWidget(d->mRGBStretchTypeLab);
    rgbCtrLyout->addWidget(d->mRGBStretchTypeBox);
    d->mControlTab->addWidget(grayCtrW);
    d->mControlTab->addWidget(rgbCtrW);
    grayCtrW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    rgbCtrW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    //拉伸区间编辑行
    d->mRangeW = new QWidget(this);
    d->mRangeLayout = new QHBoxLayout(d->mRangeW);
    d->mRangeLayout->setContentsMargins(0, 0, 0, 0);
    d->mRangeLayout->setSpacing(4);
    d->mRangeLayout->addWidget(d->mStartNumberBox);
    d->mRangeLayout->addItem(new QSpacerItem(20, 10, QSizePolicy::Expanding, QSizePolicy::Minimum));
    d->mRangeLayout->addWidget(d->mEndNumberBox);
    d->mRangeW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    //坐标轴/风格控制行
    d->mAxisW = new QWidget(this);
    QHBoxLayout* axisLayout = new QHBoxLayout(d->mAxisW);
    axisLayout->setContentsMargins(0, 0, 0, 0);
    //X 轴固定为全量程，只保留 Y 轴格子调节
    axisLayout->addWidget(d->mYCellStep);
    axisLayout->addWidget(d->mAutoYBox);
    axisLayout->addItem(new QSpacerItem(10, 10, QSizePolicy::Expanding, QSizePolicy::Minimum));
    axisLayout->addWidget(d->mRawBayerBox);
    d->mAxisW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    //竖向布局的上下限行（默认隐藏，切换方向时把编辑框挂进来）
    d->mEndLab = new QLabel(this);
    d->mStartLab = new QLabel(this);
    d->mEndRowW = new QWidget(this);
    d->mEndRowLayout = new QHBoxLayout(d->mEndRowW);
    d->mEndRowLayout->setContentsMargins(0, 0, 0, 0);
    d->mEndRowLayout->setSpacing(4);
    d->mEndRowLayout->addWidget(d->mEndLab);
    d->mStartRowW = new QWidget(this);
    d->mStartRowLayout = new QHBoxLayout(d->mStartRowW);
    d->mStartRowLayout->setContentsMargins(0, 0, 0, 0);
    d->mStartRowLayout->setSpacing(4);
    d->mStartRowLayout->addWidget(d->mStartLab);
    d->mEndRowW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    d->mStartRowW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    d->mResetBtn = new QPushButton(this);
    d->mResetBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    // 横向布局的底部控制栏：区间、Y 轴、自动/拉伸类型并排一行
    d->mFooterW = new QWidget(this);
    d->mFooterW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    d->mFooterLayout = new QHBoxLayout(d->mFooterW);
    d->mFooterLayout->setContentsMargins(0, 0, 0, 0);
    d->mFooterLayout->setSpacing(10);

    // 竖向布局里可选的直方图居中容器：限制宽度时用它撑开左右留白
    d->mHistRowW = new QWidget(this);
    d->mHistRowW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    d->mHistRowLayout = new QHBoxLayout(d->mHistRowW);
    d->mHistRowLayout->setContentsMargins(0, 0, 0, 0);
    d->mHistRowLayout->setSpacing(0);

    d->mMainLayout = new QVBoxLayout(this);
    d->mMainLayout->setContentsMargins(0, 0, 0, 0);
    d->mMainLayout->setSpacing(2);
    d->mHisView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    d->mControlTab->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    applyOrientation();
    flushTrans();
    setThemeColor(d->mThemeColor);
    updateAxisRanges();

    //Connection
    connect(d->mStartNumberBox, QOverload<int>::of(&QSpinBox::valueChanged),
        this, &CyMediaDisGrayStretch::onStartValueEdit);
    connect(d->mEndNumberBox, QOverload<int>::of(&QSpinBox::valueChanged),
        this, &CyMediaDisGrayStretch::onEndValueEdit);
    connect(d->mAutoStretchBtn, &CustomWidget::CyCheckButton::stateChanged, this, &CyMediaDisGrayStretch::onAutoStretchChange);
    connect(d->mRGBStretchTypeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CyMediaDisGrayStretch::onStretchTypeChange);
    connect(d->mRawBayerBox, &QCheckBox::toggled, this, &CyMediaDisGrayStretch::onRawBayerChange);
    connect(d->mResetBtn, &QPushButton::clicked, this, &CyMediaDisGrayStretch::resetStretch);

    connect(d->mYCellStep, &CyCellStepper::valueChanged, this,
        [this](int value) {
            d->mHisView->setYPerCell(value, true);
            syncAxisControls();
        });
    connect(d->mAutoYBox, &QCheckBox::toggled, this,
        [this](bool checked) {
            d->mHisView->setAutoY(checked);
            syncAxisControls();
        });
    connect(d->mHisView, &CyHistogramView::autoYChanged, this,
        [this](bool on) {
            QSignalBlocker blocker(d->mAutoYBox);
            d->mAutoYBox->setChecked(on);
        });
    connect(d->mHisView, &CyHistogramView::autoXChanged, this,
        [this](bool) {
            syncAxisControls();
        });
    d->mStretchEmitTimer = new QTimer(this);
    d->mStretchEmitTimer->setSingleShot(true);
    d->mStretchEmitTimer->setInterval(kStretchDragThrottleMs);
    connect(d->mStretchEmitTimer, &QTimer::timeout, this, [this]() {
        if (!d->mStretchEmitPending) return;
        d->mStretchEmitPending = false;
        emit stretchParaChange();
        if (d->mSelectionDragging) {
            d->mStretchEmitTimer->start();
        }
        });

    connect(d->mHisView, &CyHistogramView::selectionChanged,
        this, &CyMediaDisGrayStretch::onSelectionChanged);
    connect(d->mHisView, &CyHistogramView::selectionEditFinished,
        this, &CyMediaDisGrayStretch::onSelectionEditFinished);

    connect(this, &CyMediaDisGrayStretch::transImageType, this, &CyMediaDisGrayStretch::onTransImageType);
    connect(this, &CyMediaDisGrayStretch::upStretchRange, this, &CyMediaDisGrayStretch::onUpStretchRange);
    connect(this, &CyMediaDisGrayStretch::upHisRange, this, &CyMediaDisGrayStretch::onUpHisRange);
    connect(this, &CyMediaDisGrayStretch::upEditRange, this, &CyMediaDisGrayStretch::onUpEditRange);
}

void CyMediaDisGrayStretch::onTransImageType(int index) {
    d->mControlTab->setCurrentIndex(index);
    d->mMonoTab = (index == 0);
    updateControlRowHeight();
}

void CyMediaDisGrayStretch::onSelectionChanged(double start, double end) {
    d->mSelectionDragging = true;
    // UI 选区/数值框立即跟手；只对 stretchParaChange 做节流。
    upSelectRectChange(int32_t(std::lround(start)), int32_t(std::lround(end)), false);

    if (d->mStretchEmitTimer->isActive()) {
        // 本窗口内已有一次发送：只记下“还有更新”，等定时器到点合并发送。
        d->mStretchEmitPending = true;
        return;
    }

    // 拖动起点立即发一次，保证按下后马上有反馈。
    emit stretchParaChange();
    d->mStretchEmitTimer->start();
}

void CyMediaDisGrayStretch::onSelectionEditFinished() {
    d->mSelectionDragging = false;
    d->mStretchEmitTimer->stop();
    d->mStretchEmitPending = false;
    // 鼠标松开：无条件补发一次最终值，避免最后一次拖动被节流掉。
    emit stretchParaChange();
}

void CyMediaDisGrayStretch::onUpStretchRange(int start, int end) {
    if (start == d->mStretchValue.start && end == d->mStretchValue.end) return;
    // 自动拉伸算出的区间同样要通知外部：由 Session 统一校验/应用后再推回面板，
    // 不能只在面板内部改选区，否则渲染端拿不到新参数。
    upSelectRectChange(start, end, true);
}

void CyMediaDisGrayStretch::onUpHisRange(int minX, int maxX, int maxY) {
    if (d->mHisView->xMaxRange() != maxX || d->mHisView->xMinRange() != minX) {
        d->mHisView->setXMinRange(minX);
        d->mHisView->setXMaxRange(maxX);
        updateAxisRanges();
        //位深变化后重新应用一次选区，避免选区被旧的坐标范围截断
        d->mHisView->setSelection(d->mStretchValue.start, d->mStretchValue.end);
    }

    if (maxY > 0) {
        d->mHisView->setYMaxRange(qMax(1.0, double(maxY) * 4.0));
        d->mHisView->setYHintMax(maxY);
    }
    syncAxisControls();
}

void CyMediaDisGrayStretch::onUpEditRange(bool bitChange /* = false*/) {
    d->mStretchValue.max = int32_t(d->mSelect_max);

    int start = d->mStretchValue.start;
    int end = d->mStretchValue.end;

    if (bitChange) {
        // 面板只做边界收敛，不决定“位深变化后区间怎么变”。
        // 权威策略在 CyMediaDisView 的拉伸状态，随后会通过
        // setStretchValue() 把正确区间推回来。
        start = qBound(0, start, int(d->mSelect_max - d->mSelect_min_width));
        end = qBound(int(d->mSelect_min_width), end, int(d->mSelect_max));
    }

    {
        QSignalBlocker b(d->mStartNumberBox);
        d->mStartNumberBox->setRange(0, int(d->mSelect_max - d->mSelect_min_width));
    }
    {
        QSignalBlocker b(d->mEndNumberBox);
        d->mEndNumberBox->setRange(int(d->mSelect_min_width), int(d->mSelect_max));
    }

    d->mStretchValue.start = int32_t(start);
    d->mStretchValue.end = int32_t(end);
    onUpEditorNumber(start, end);
    d->mHisView->setSelection(start, end);
}

void CyMediaDisGrayStretch::updateAxisRanges() {
    syncAxisControls();
}

void CyMediaDisGrayStretch::syncAxisControls() {
    if (!d->mHisView) return;

    const double yBound = std::ceil(d->mHisView->yMaxRange());
    const int maxY = (yBound >= 2000000000.0) ? 2000000000 : qMax(1, int(yBound));
    d->mYCellStep->setRange(1, maxY);
    d->mYCellStep->setValue(d->mHisView->yPerCell());

    {
        QSignalBlocker blocker(d->mAutoYBox);
        d->mAutoYBox->setChecked(d->mHisView->autoY());
    }
}

} // namespace Widgets
} // namespace CyMedia
