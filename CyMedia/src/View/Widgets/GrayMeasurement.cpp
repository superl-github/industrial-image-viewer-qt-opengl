#include "GrayMeasurement.h"

#include "../../Calculate/Calculate.h"
#include "../../common/CyMediaLog.h"
#include "../Widgets/CyCellStepper.h"
#include "../Widgets/CyHistogramView.h"

#include "../Annotation/DrawItem.h"

#include <QPointer>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <QToolBar>
#include <QPushButton>
#include <QActionGroup>
#include <QSignalBlocker>
#include <QLabel>
#include <QGridLayout>
#include <QTimer>

#include <cmath>
#include <cstring>

namespace {
    // 1<<31 用 int 表示是未定义行为；这里统一用 double 计算位深范围。
    inline double bitRangeValue(int bit) {
        return (bit >= 31) ? 2147483648.0 : double(1u << bit);
    }

    inline double bitMaxValue(int bit) {
        return bitRangeValue(bit) - 1.0;
    }

    /// 只把矩形范围内的掩码清零（整幅 memset 的代价在 4K/20MP 上太贵）。
    inline void clearMaskRect(std::vector<uint8_t>& mask, int width, const QRect& rect) {
        if (mask.empty() || width <= 0 || rect.isEmpty()) return;
        const int y0 = qMax(0, rect.top());
        const int y1 = rect.bottom();
        const int x0 = qMax(0, rect.left());
        const int x1 = qMin(width - 1, rect.right());
        if (x0 > x1) return;
        const int rows = int(mask.size() / size_t(width));
        for (int y = y0; y <= qMin(y1, rows - 1); ++y) {
            std::memset(mask.data() + size_t(y) * size_t(width) + size_t(x0), 0, size_t(x1 - x0 + 1));
        }
    }

    // 点模式的统计量：对已采样的历史序列求值。
    struct PosStatistics {
        double ave = 0.0;
        double max = 0.0;
        double min = 0.0;
        double std = 0.0;
        double uniformity = 0.0;
    };

    inline PosStatistics calcPosStatistics(const std::vector<double>& samples, double bitMax) {
        PosStatistics st;
        if (samples.empty()) return st;

        const double count = static_cast<double>(samples.size());
        st.max = samples.front();
        st.min = samples.front();

        double sum = 0.0;
        for (double v : samples) {
            sum += v;
            if (v > st.max) st.max = v;
            if (v < st.min) st.min = v;
        }
        st.ave = sum / count;

        double variance = 0.0;
        for (double v : samples) {
            variance += (v - st.ave) * (v - st.ave);
        }
        st.std = std::sqrt(variance / count);
        // 与 CyMediaCalc::computerUniformity 保持同一公式，避免两种模式口径不一致
        st.uniformity = (st.std > 0.0 && bitMax > 0.0)
            ? 20.0 * std::log10(bitMax / st.std)
            : 0.0;
        return st;
    }
}

struct CyMediaDisGrayTest::PrivateData {
public:
    //UI
    CyDisDrawItem::IItemProvider* mItemProvider = nullptr;
    QColor m_ThemeColor = QColor(0x2a, 0xa3, 0xc6);
    bool mIsInit = false;

    CyHistogramView* mHisView = nullptr;
    CyCellStepper* mXCellStep = nullptr;
    CyCellStepper* mYCellStep = nullptr;
    QCheckBox* mAutoYBox = nullptr;

    QWidget* nTestInfoEditWidget[4] = { nullptr };
    QLabel* mCahnnelLabel = nullptr;
    QCheckBox* mChannelCtlLab[4] = { nullptr };
    QLabel* mAveageLabel[5] = { nullptr };
    QLabel* mMaximumLabel[5] = { nullptr };
    QLabel* mMinimumLabel[5] = { nullptr };
    QLabel* mStdLabel[5] = { nullptr };
    QLabel* mUniformityLabel[5] = { nullptr };

    QActionGroup* mDrawBtnGroup = nullptr;
    QAction* mDrawAct[6];

    QPushButton* mResetBtn = nullptr;

    //histogram
    std::vector<double> mHistogramData[4];
    PosHis mPosHisData[4];
    double mPosHisMaxY = 0.0;

    int mXLevels = 256;   ///< X 轴上可显示的总灰度级数（点模式下为采样点数）
    int mYHint = 1;       ///< 自动 Y 的参考峰值

    bool mIsGray = false;
    bool mIsPos = false;

    //test
    QUuid mCurrentItemID;
    CyDisDrawItem::ItemType mDrawType = CyDisDrawItem::ItemType::Invalid;
    QPainterPath mOldItemPath;

    // ROI 值快照：GUI 线程写、图像工作线程读
    mutable QMutex roiMutex;
    CyMediaRoiSnapshot roi;
    quint64 roiRevision = 0;
    QMetaObject::Connection roiConn;

    // 线段剖面（工作线程写；mProfileActive 由 UI 槽函数维护，供 onUphisVisible 读取）
    bool mProfileActive = false;
    int  mSeriesBase = 0;          ///< publishSeries 使用的 X 起点
    int  mProfileKeyAxis = -1;     ///< 工作线程用于判断配置是否变化
    int  mProfileKeyBase = 0;
    bool mProfileKeyActive = false;

    std::vector<uint8_t> mClacMask;
    std::vector<CyMedia::RoiSpan> mMaskSpans;   ///< 由掩码生成的扫描线区间（D3）
    bool mMaskHaveData = false;
    bool mMaskIsfullzero = false;
    // 掩码缓存：几何版本/图像尺寸/包围盒都没变就直接复用，不再整幅重建
    QSize mMaskImageSize;
    quint64 mMaskRevision = 0;
    QRect mMaskBounds;
    bool mMaskReady = false;

    oneChannelTestInfo mHisTestData;
    threeChannelTestInfo mRGBTestData;
    bool currentIsPosCalc = false;
    int mLastUnsupportedBit = -1;
    int mLastUnsupportedFormat = -1;
};

CyMediaDisGrayTest::CyMediaDisGrayTest(QWidget* parent /*= nullptr*/)
    :QWidget(parent) {
    d = new CyMediaDisGrayTest::PrivateData;
    initGUI();
    qRegisterMetaType<CyMediaDisGrayTest::testModeChangeType>("CyMediaDisGrayTest::testModeChangeType");

    connect(this, &CyMediaDisGrayTest::uphisVisible, this, &CyMediaDisGrayTest::onUphisVisible);
    connect(this, &CyMediaDisGrayTest::upTestData, this, &CyMediaDisGrayTest::onUpTestData);
    connect(this, &CyMediaDisGrayTest::upHisRange, this, &CyMediaDisGrayTest::onUpHisRange);
    connect(this, &CyMediaDisGrayTest::upProfileConfig, this, &CyMediaDisGrayTest::onUpProfileConfig);
}

CyMediaDisGrayTest::~CyMediaDisGrayTest() {
    delete d;
    d = nullptr;
}

void CyMediaDisGrayTest::setItemProvider(CyDisDrawItem::IItemProvider* provider) {
    d->mItemProvider = provider;
}

void CyMediaDisGrayTest::setRoiSnapshot(const CyMediaRoiSnapshot& snapshot) {
    QMutexLocker lock(&d->roiMutex);
    d->roi = snapshot;
    d->roi.revision = ++d->roiRevision;
}

void CyMediaDisGrayTest::updateRoiFromItem(CyDisDrawItem::BaseItem* item) {
    CyMediaRoiSnapshot snapshot;
    if (item) {
        snapshot.type = item->itemType();
        snapshot.point = item->pos();
        snapshot.path = item->pathInScene();
        snapshot.preview = item->isPreViewMode();
    }
    setRoiSnapshot(snapshot);
}

void CyMediaDisGrayTest::Itemdraw(CyDisDrawItem::BaseItem* item) {
    if (false == isVisible() ||
        false == isEnabled() ||
        d->mDrawType == CyDisDrawItem::ItemType::Invalid) {
        return;
    }
    if (!item) {
        CyMediaLog::instance().log_printf_Warning(
            "[GrayTest] Itemdraw called with null item");
        return;
    }
    d->mCurrentItemID = item->id();
    if (d->mDrawType != item->itemType()) {
        // 切换测试形状后重新允许 Y 轴自动调整
        d->mHisView->setAutoY(true);
        syncAxisControls();
    }

    // 在 GUI 线程把几何序列化成快照；图像工作线程只读快照，不再碰 QGraphicsItem。
    if (d->roiConn) {
        QObject::disconnect(d->roiConn);
        d->roiConn = QMetaObject::Connection();
    }
    QPointer<CyDisDrawItem::BaseItem> guard(item);
    d->roiConn = connect(item, &CyDisDrawItem::BaseItem::geometryChanged, this, [this, guard]() {
        if (!guard) return;
        updateRoiFromItem(guard.data());
        emit needImage();
        });

    updateRoiFromItem(item);
    emit needImage();
}

void CyMediaDisGrayTest::ItemRemoved(QUuid id) {
    if (id != d->mCurrentItemID) return;
    if (d->roiConn) {
        QObject::disconnect(d->roiConn);
        d->roiConn = QMetaObject::Connection();
    }
    setRoiSnapshot(CyMediaRoiSnapshot());
    if (QThread::currentThread() == this->thread()) {
        d->mDrawAct[CyDisDrawItem::Invalid]->setChecked(true);
    }
    else {
        QTimer::singleShot(0, this, [this]() {
            d->mDrawAct[CyDisDrawItem::Invalid]->setChecked(true);
            });
    }
    emit needImage();
}

CyDisDrawItem::BaseItem* CyMediaDisGrayTest::getCurrentItem() {
    if (d->mCurrentItemID.isNull()) {
        return nullptr;
    }
    if (!d->mItemProvider) {
        // 未接入标注层：没有 ROI 可解析，按"无当前图形"处理。
        return nullptr;
    }
    return d->mItemProvider->itemById(d->mCurrentItemID);
}

QPainterPath CyMediaDisGrayTest::oldItemPpath() {
    return d->mOldItemPath;
}

bool CyMediaDisGrayTest::upImage(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe formatOpe) {
    if (false == this->isVisible()) return false;

    if (!data) {
        CyMediaLog::instance().log_printf_Error(
            "[GrayTest] null image data: %dx%d bit=%d format=%d",
            info.width, info.height, int(info.bit), int(info.format));
        return false;
    }
    if (info.bit < 1 || info.bit > mMaxHistogramBits) {
        if (d->mLastUnsupportedBit != info.bit) {
            d->mLastUnsupportedBit = info.bit;
            CyMediaLog::instance().log_printf_Warning(
                "[GrayTest] unsupported bit depth %d (supported 1..%d), histogram update skipped",
                int(info.bit), int(mMaxHistogramBits));
        }
        return false;
    }
    d->mLastUnsupportedBit = -1;

    // 未接入标注层时按"单图形模式 + 未在绘制"处理，即整幅图像统计。
    const bool singleItem = d->mItemProvider ? d->mItemProvider->singleItemMode() : true;
    const bool drawing = d->mItemProvider && d->mItemProvider->drawing();
    if (false == singleItem) return false;
    {
        // 绘制中且还没有任何 ROI（快照为空）时不统计
        QMutexLocker lock(&d->roiMutex);
        if (drawing && d->roi.type == CyDisDrawItem::ItemType::Invalid) return false;
    }

    //切换
    bool tIsMono = info.isMono() ||
        (info.isBayer() && formatOpe.bayerFunc == DEMOSAIC_NONE) ||
        (info.isYUV() && formatOpe.YUVFunc == YUVTRANS_Y);
    if (d->mIsGray != tIsMono ||
        d->mIsPos != currentItemIsPos()) {
        d->mIsGray = tIsMono;
        d->mIsPos = currentItemIsPos();
        emit uphisVisible();
    }

    // 线段 ROI：按坐标出剖面（竖直→行号、水平→列号、斜线→沿线距离），不走掩码/直方图
    {
        CyMediaRoiSnapshot roiSnapshot;
        {
            QMutexLocker lock(&d->roiMutex);
            roiSnapshot = d->roi;
        }
        const bool isLine = (roiSnapshot.type == CyDisDrawItem::ItemType::Line
            && !roiSnapshot.preview && !roiSnapshot.path.isEmpty());

        if (isLine) {
            return updateLineProfile(info, data, formatOpe);
        }

        // 退出剖面：恢复直方图视图（只在状态变化时投递一次）
        if (d->mProfileKeyActive) {
            d->mProfileKeyActive = false;
            d->mProfileKeyAxis = -1;
            d->mProfileKeyBase = 0;
            emit upProfileConfig(0, 0, 0, 0, false);
        }
        d->mSeriesBase = 0;
    }

    //清空点统计（点模式的曲线按有效样本重建，这里只需要清空历史序列）
    if (d->mIsPos != d->currentIsPosCalc) {
        d->mPosHisMaxY = 0.0;
        d->currentIsPosCalc = true;
        for (int i = hisI_Gray; i <= hisI_B; i++) {
            d->mPosHisData[i].init();
            d->mHistogramData[i].clear();
        }
    }
    if (false == d->mIsPos) {
        d->currentIsPosCalc = false;
    }

    //更新计算掩码
    //点模式不需要掩码：点只采样自身坐标处的像素，不能套用区域掩码的"未绘制"判断，
    //否则 upMask 会因为 Point 类型把 mMaskHaveData 置 false，直接 return，点模式就永远没有数据。
    if (d->mIsPos) {
        d->mMaskHaveData = false;
        d->mMaskIsfullzero = false;
    }
    else if (d->mDrawType == CyDisDrawItem::ItemType::Invalid) {
        d->mMaskHaveData = false;
        d->mMaskIsfullzero = false;
    }
    else {
        upMask({ info.width, info.height });
        //选择了图形项目但未绘制
        if (false == d->mMaskHaveData) return false;
    }
    //计算直方图
    calcImageHisFlag cancHisFlag;
    if (info.isMono() || tIsMono) {
        cancHisFlag = upImage_Mono(info, data, formatOpe);
    }
    else if (info.isRGB()) {
        cancHisFlag = upImage_RGB(info, data, formatOpe);
    }
    else if (info.isBayer()) {
        cancHisFlag = upImage_Bayer(info, data, formatOpe);
    }
    else if (info.isYUV()) {
        cancHisFlag = upImage_YUV(info, data, formatOpe);
    }
    else {
        //未支持的格式（例如 RGBA）：清空曲线，避免继续显示上一帧的旧数据
        if (d->mLastUnsupportedFormat != int(info.format)) {
            d->mLastUnsupportedFormat = int(info.format);
            CyMediaLog::instance().log_printf_Warning(
                "[GrayTest] unsupported pixel format %d, histogram cleared", int(info.format));
        }
        for (int i = hisI_Gray; i <= hisI_B; i++) {
            d->mHistogramData[i].clear();
            publishSeries(i);
        }
        return false;
    }

    //X 轴范围：点模式为采样点数，其余为完整位深范围（便于查看每一个灰度级）
    d->mXLevels = d->mIsPos ? mPosHisMax : int(bitRangeValue(info.bit));
    if (d->mXLevels < 2) d->mXLevels = 2;
    d->mYHint = qMax(1, int(cancHisFlag.calcHisMaxY));

    emit upHisRange(0, d->mXLevels - 1, d->mYHint);
    emit upTestData();
    return true;
}

bool CyMediaDisGrayTest::currentTestDataIsGray() {
    return d->mIsGray;
}

CyMediaDisGrayTest::oneChannelTestInfo& CyMediaDisGrayTest::getGrayTestData() {
    return d->mHisTestData;
}

CyMediaDisGrayTest::threeChannelTestInfo& CyMediaDisGrayTest::getRGBTestData() {
    return d->mRGBTestData;
}

void CyMediaDisGrayTest::closeEvent(QCloseEvent* event) {
    QWidget::closeEvent(event);
    if (parent()) {
        hide();
        {
            QMutexLocker lock(&d->roiMutex);
            d->mOldItemPath = d->roi.path;
        }
        emit testModeChange(int(CyDisDrawItem::ItemType::Invalid), CyMediaDisGrayTest::ModeChange_hide);
    }
    else {
        close();
    }
}

void CyMediaDisGrayTest::showEvent(QShowEvent* event) {
    if (!d->mItemProvider || true == d->mItemProvider->singleItemMode())
        emit testModeChange(d->mDrawType, CyMediaDisGrayTest::QPainterPath_show);
    //重新显示时恢复 Y 轴自动调整
    d->mHisView->setAutoY(true);
    syncAxisControls();
    emit needImage();
    QWidget::showEvent(event);
}

void CyMediaDisGrayTest::initGUI() {
    if (d->mIsInit)
        return;

    d->mIsInit = true;

    const char testLabHeadStyle[] =
        "QLabel{\n"
        "    background-color:#AAAAAA;\n"
        "    font-family:Microsoft YaHei UI;\n"
        "    font-size:13px;\n"
        "    font-weight:Bold;\n"
        "}\n";
    const char testLabInfoStyle[] =
        "QLabel{\n"
        "   background-color:#D2D2D2;\n"
        "}\n"
        "QCheckBox{\n"
        "   background-color:#D2D2D2;\n"
        "}\n"
        "QCheckBox::indicator {\n"
        "   qproperty-alignment:AlignHCenter AlignVCenter;\n"
        "}\n";

    //histogram view
    d->mHisView = new CyHistogramView(this);
    d->mHisView->setDisplayStyle(CyHistogramView::Style_Area);
    d->mHisView->setCellPixelSize(QSize(58, 34));
    d->mHisView->setXMaxRange(255);
    d->mHisView->setSeriesColor(CyHistogramView::Ch_Gray, QColor(Qt::darkGray));
    d->mHisView->setSeriesColor(CyHistogramView::Ch_Red, QColor(200, 30, 30, 255));
    d->mHisView->setSeriesColor(CyHistogramView::Ch_Green, QColor(30, 160, 30, 255));
    d->mHisView->setSeriesColor(CyHistogramView::Ch_Blue, QColor(30, 60, 200, 255));
    d->mHisView->setSeriesVisible(CyHistogramView::Ch_Gray, true);
    d->mHisView->setSeriesVisible(CyHistogramView::Ch_Red, false);
    d->mHisView->setSeriesVisible(CyHistogramView::Ch_Green, false);
    d->mHisView->setSeriesVisible(CyHistogramView::Ch_Blue, false);

    d->mXCellStep = new CyCellStepper(CyCellStepper::Horizontal, this);
    d->mXCellStep->setRange(1, 4096);
    d->mXCellStep->setValue(16);

    d->mYCellStep = new CyCellStepper(CyCellStepper::Vertical, this);
    d->mYCellStep->setRange(1, 1000000000);
    d->mYCellStep->setValue(1);

    d->mAutoYBox = new QCheckBox(this);
    d->mAutoYBox->setChecked(true);

    d->mCahnnelLabel = new QLabel(this);
    d->mCahnnelLabel->setAlignment(Qt::AlignHCenter);
    for (int i = 0; i < 5; i++) {
        if (i <= 3) {
            d->mChannelCtlLab[i] = new QCheckBox(this);
            d->mChannelCtlLab[i]->setChecked(true);
            connect(d->mChannelCtlLab[i], &QCheckBox::stateChanged, this,
                [this](int state) {
                    onUphisVisible();
                });
        }
        d->mAveageLabel[i] = new QLabel(this);
        d->mAveageLabel[i]->setAlignment(Qt::AlignHCenter);

        d->mMaximumLabel[i] = new QLabel(this);
        d->mMaximumLabel[i]->setAlignment(Qt::AlignHCenter);

        d->mMinimumLabel[i] = new QLabel(this);
        d->mMinimumLabel[i]->setAlignment(Qt::AlignHCenter);

        d->mStdLabel[i] = new QLabel(this);
        d->mStdLabel[i]->setAlignment(Qt::AlignHCenter);

        d->mUniformityLabel[i] = new QLabel(this);
        d->mUniformityLabel[i]->setAlignment(Qt::AlignHCenter);
    }
    d->mChannelCtlLab[0]->setChecked(true);

    QToolBar* itemtypeToolbar = new QToolBar(this);
    itemtypeToolbar->setToolButtonStyle(Qt::ToolButtonIconOnly); // 仅显示图标
    itemtypeToolbar->setIconSize(QSize(24, 24));

    d->mDrawBtnGroup = new QActionGroup(this);
    for (int i = CyDisDrawItem::ItemType::Invalid; i <= CyDisDrawItem::ItemType::Polygon; i++) {
        d->mDrawAct[i] = new QAction(QIcon(), "", itemtypeToolbar);
        d->mDrawAct[i]->setData(QVariant(i));
        d->mDrawAct[i]->setCheckable(true);
        itemtypeToolbar->addAction(d->mDrawAct[i]);

        d->mDrawBtnGroup->addAction(d->mDrawAct[i]);
    }
    d->mDrawAct[CyDisDrawItem::ItemType::Invalid]->setChecked(true);
    d->mResetBtn = new QPushButton(QIcon(":/CyMediaDis/ICONS/ResetShaft.png"), "", this);
    connect(d->mResetBtn, &QPushButton::clicked, this, &CyMediaDisGrayTest::onResetShaft);

    QWidget* testInfoHeadWidget = new QWidget(this);
    QHBoxLayout* tastInfoTitleLayout = new QHBoxLayout(testInfoHeadWidget);
    tastInfoTitleLayout->addWidget(d->mCahnnelLabel);
    tastInfoTitleLayout->addWidget(d->mAveageLabel[4]);
    tastInfoTitleLayout->addWidget(d->mMaximumLabel[4]);
    tastInfoTitleLayout->addWidget(d->mMinimumLabel[4]);
    tastInfoTitleLayout->addWidget(d->mStdLabel[4]);
    tastInfoTitleLayout->addWidget(d->mUniformityLabel[4]);
    tastInfoTitleLayout->setContentsMargins(0, 0, 0, 0);
    tastInfoTitleLayout->setSpacing(2);
    testInfoHeadWidget->setStyleSheet(testLabHeadStyle);

    for (int i = hisI_Gray; i <= hisI_B; i++) {
        d->nTestInfoEditWidget[i] = new QWidget(this);
        QGridLayout* testInfoEditLayout = new QGridLayout(d->nTestInfoEditWidget[i]);
        testInfoEditLayout->setContentsMargins(0, 0, 0, 0);
        testInfoEditLayout->setSpacing(2);
        int columI = 0;
        testInfoEditLayout->addWidget(d->mChannelCtlLab[i], 0, columI++, 1, 1);
        testInfoEditLayout->addWidget(d->mAveageLabel[i], 0, columI++, 1, 1);
        testInfoEditLayout->addWidget(d->mMaximumLabel[i], 0, columI++, 1, 1);
        testInfoEditLayout->addWidget(d->mMinimumLabel[i], 0, columI++, 1, 1);
        testInfoEditLayout->addWidget(d->mStdLabel[i], 0, columI++, 1, 1);
        testInfoEditLayout->addWidget(d->mUniformityLabel[i], 0, columI++, 1, 1);
        d->nTestInfoEditWidget[i]->setStyleSheet(testLabInfoStyle);
    }

    QWidget* testInfoW = new QWidget(this);
    QVBoxLayout* testInfoLyout = new QVBoxLayout(testInfoW);
    testInfoLyout->addWidget(testInfoHeadWidget);
    for (int i = hisI_Gray; i <= hisI_B; i++) {
        testInfoLyout->addWidget(d->nTestInfoEditWidget[i]);
    }
    testInfoLyout->setContentsMargins(0, 0, 0, 0);
    testInfoLyout->setSpacing(2);
    testInfoW->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    //坐标轴格子控制行
    QWidget* axisCtlW = new QWidget(this);
    QHBoxLayout* axisLayout = new QHBoxLayout(axisCtlW);
    axisLayout->setContentsMargins(0, 0, 0, 0);
    axisLayout->addSpacing(8);
    axisLayout->addWidget(d->mXCellStep);
    axisLayout->addSpacing(8);
    axisLayout->addWidget(d->mYCellStep);
    axisLayout->addWidget(d->mAutoYBox);
    axisLayout->addItem(new QSpacerItem(20, 10, QSizePolicy::Expanding, QSizePolicy::Minimum));
    axisCtlW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QWidget* tCtlW = new QWidget(this);
    QHBoxLayout* tCtrlLayout = new QHBoxLayout(tCtlW);
    tCtrlLayout->addWidget(itemtypeToolbar);
    tCtrlLayout->addItem(new QSpacerItem(20, 10, QSizePolicy::Expanding, QSizePolicy::Minimum));
    //重置轴按钮放在工具行右侧，避免坐标轴行在窄窗口/高 DPI 下溢出
    tCtrlLayout->addWidget(d->mResetBtn);
    tCtrlLayout->setContentsMargins(0, 0, 0, 0);
    tCtlW->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QVBoxLayout* mainLyout = new QVBoxLayout(this);
    mainLyout->addWidget(d->mHisView, 1);
    mainLyout->addWidget(axisCtlW);
    mainLyout->addWidget(testInfoW);
    mainLyout->addWidget(tCtlW);
    mainLyout->setContentsMargins(0, 0, 0, 0);
    mainLyout->setSpacing(2);

    flushTrans();
    setThemeColor(d->m_ThemeColor);

    onUphisVisible();
    updateAxisRanges();

    //connect
    connect(d->mChannelCtlLab[hisI_Gray], &QCheckBox::clicked, this, &CyMediaDisGrayTest::onGrayCheckClicked);
    connect(d->mChannelCtlLab[hisI_R], &QCheckBox::clicked, this, &CyMediaDisGrayTest::onRedCheckClicked);
    connect(d->mChannelCtlLab[hisI_G], &QCheckBox::clicked, this, &CyMediaDisGrayTest::onGreenCheckClicked);
    connect(d->mChannelCtlLab[hisI_B], &QCheckBox::clicked, this, &CyMediaDisGrayTest::onBlueCheckClicked);

    connect(d->mDrawBtnGroup, &QActionGroup::triggered, this, &CyMediaDisGrayTest::onDrawActTriggered);

    //直方图风格/坐标轴格子
    connect(d->mXCellStep, &CyCellStepper::valueChanged, this,
        [this](int value) {
            d->mHisView->setXPerCell(value, true);
            syncAxisControls();
        });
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
}

void CyMediaDisGrayTest::onGrayCheckClicked(bool flag) {
    Q_UNUSED(flag);
    d->mChannelCtlLab[hisI_Gray]->setChecked(true);
    return;
}

void CyMediaDisGrayTest::onRedCheckClicked(bool flag) {
    Q_UNUSED(flag);
    onUphisVisible();
}

void CyMediaDisGrayTest::onGreenCheckClicked(bool flag) {
    Q_UNUSED(flag);
    onUphisVisible();
}

void CyMediaDisGrayTest::onBlueCheckClicked(bool flag) {
    Q_UNUSED(flag);
    onUphisVisible();
}

void CyMediaDisGrayTest::onResetShaft() {
    d->mHisView->resetView();
    syncAxisControls();
}

void CyMediaDisGrayTest::onDrawActTriggered(QAction* act) {
    d->mDrawType = CyDisDrawItem::ItemType(act->data().toInt());
    if (!d->mItemProvider || true == d->mItemProvider->singleItemMode())
        emit testModeChange(int(d->mDrawType), CyMediaDisGrayTest::ModeChange_normal);
}

void CyMediaDisGrayTest::publishSeries(int channel) {
    if (!d->mHisView) return;
    if (channel < hisI_Gray || channel > hisI_B) return;

    const std::vector<double>& data = d->mHistogramData[channel];
    //size 为 0 时表示清空，控件内部同样走排队通道；剖面模式下 X 起点是行号/列号
    d->mHisView->setSeriesData(channel, data.data(), int(data.size()), d->mSeriesBase);
}

CyMediaDisGrayTest::calcImageHisFlag CyMediaDisGrayTest::upImage_Mono(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe formatOpe) {
    calcImageHisFlag calcRe;

    if (d->mIsPos) {
        QPointF pos;
        {
            QMutexLocker lock(&d->roiMutex);
            if (d->roi.type != CyDisDrawItem::ItemType::Point) {
                return calcRe;
            }
            pos = d->roi.point;
        }

        //计算像素点
        double temR = 0.0, tempG = 0.0, tempB = 0.0;
        CyMediaCalc::calcCoordinateColor(info, data, static_cast<int>(pos.x()), static_cast<int>(pos.y()),
            &temR, &tempG, &tempB, formatOpe);
        //入队
        d->mPosHisData[hisI_Gray].addData(temR);
        d->mPosHisData[hisI_Gray].getLinearData(d->mHistogramData[hisI_Gray]);
        if (d->mPosHisMaxY < temR) {
            d->mPosHisMaxY = temR;
        }
        d->mHisTestData.currentGray = static_cast<int32_t>(std::lround(temR));
        //点模式统计：对采样序列求值，否则界面上的统计值会一直停在 0
        const PosStatistics st = calcPosStatistics(d->mHistogramData[hisI_Gray], bitMaxValue(info.bit));
        d->mHisTestData.ave = st.ave;
        d->mHisTestData.max = st.max;
        d->mHisTestData.min = st.min;
        d->mHisTestData.std = st.std;
        d->mHisTestData.Uniformity = st.uniformity;
        //更新折线
        publishSeries(hisI_Gray);
        calcRe.calcHisMaxY = std::max(1.0, d->mPosHisMaxY);
        calcRe.calcXRangePara = mPosHisMax;
    }
    else {
        if (d->mMaskIsfullzero) {
            d->mHistogramData[hisI_Gray].assign(d->mHistogramData[hisI_Gray].size(), 0.0);
        }
        else {
            if (info.isBayer()) {
                CyMediaCalc::computeGrayHistogram(data, info, &d->mClacMask, d->mMaskHaveData,
                    d->mHistogramData[hisI_Gray],
                    &d->mHisTestData.max, &d->mHisTestData.min, &d->mHisTestData.ave,
                    d->mMaskHaveData && !d->mMaskIsfullzero && !d->mMaskSpans.empty() ? &d->mMaskSpans : nullptr);
            }
            else if (info.isYUV()) {
                CyMediaCalc::computerYUVHistogram(data, info, &d->mClacMask, d->mMaskHaveData,
                    d->mHistogramData[hisI_Gray], d->mHistogramData[hisI_Gray], d->mHistogramData[hisI_Gray],
                    d->mRGBTestData.max, d->mRGBTestData.min, d->mRGBTestData.ave, formatOpe.YUVFunc,
                    d->mMaskHaveData && !d->mMaskIsfullzero && !d->mMaskSpans.empty() ? &d->mMaskSpans : nullptr);
                d->mHisTestData.max = d->mRGBTestData.max[0];
                d->mHisTestData.min = d->mRGBTestData.min[0];
                d->mHisTestData.ave = d->mRGBTestData.ave[0];
            }
            else {
                CyMediaCalc::computeGrayHistogram(data, info, &d->mClacMask, d->mMaskHaveData,
                    d->mHistogramData[hisI_Gray],
                    &d->mHisTestData.max, &d->mHisTestData.min, &d->mHisTestData.ave,
                    d->mMaskHaveData && !d->mMaskIsfullzero && !d->mMaskSpans.empty() ? &d->mMaskSpans : nullptr);
            }
        }
        //更新数据
        publishSeries(hisI_Gray);
    }
    //计算参数（点模式的统计量在采样时已经算好，这里只处理直方图模式）
    if (false == d->mIsPos) {
        int maxXrange = 0;
        CyMediaCalc::computerUniformity(d->mHistogramData[hisI_Gray], d->mHisTestData.ave, bitMaxValue(info.bit),
            &d->mHisTestData.std, &d->mHisTestData.Uniformity, &maxXrange);
        calcRe.calcXRangePara = maxXrange;
    }
    //计算Y轴显示范围
    if (false == d->mMaskIsfullzero && false == d->mIsPos) {
        calcRe.calcHisMaxY = CyMediaCalc::determineYAxisMax(d->mHistogramData[hisI_Gray]);
    }

    return calcRe;
}

CyMediaDisGrayTest::calcImageHisFlag CyMediaDisGrayTest::upImage_RGB(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe formatOpe) {
    calcImageHisFlag calcRe;
    if (d->mIsPos) {
        QPointF pos;
        {
            QMutexLocker lock(&d->roiMutex);
            if (d->roi.type != CyDisDrawItem::ItemType::Point) {
                return calcRe;
            }
            pos = d->roi.point;
        }

        //计算像素点
        double tempRGB[4] = { 0.0, 0.0, 0.0, 0.0 };
        CyMediaCalc::calcCoordinateColor(info, data, static_cast<int>(pos.x()), static_cast<int>(pos.y()),
            &tempRGB[hisI_R], &tempRGB[hisI_G], &tempRGB[hisI_B], formatOpe);
        if (d->mRGBTestData.currentGray.size() != 3) {
            d->mRGBTestData.currentGray.resize(3);
        }
        //入队
        for (int i = hisI_R; i <= hisI_B; i++) {
            d->mPosHisData[i].addData(tempRGB[i]);
            d->mPosHisData[i].getLinearData(d->mHistogramData[i]);
            if (d->mPosHisMaxY < tempRGB[i]) {
                d->mPosHisMaxY = tempRGB[i];
            }
            //点模式统计：对采样序列求值，否则界面上的统计值会一直停在 0
            const PosStatistics st = calcPosStatistics(d->mHistogramData[i], bitMaxValue(info.bit));
            d->mRGBTestData.ave[i - 1] = st.ave;
            d->mRGBTestData.max[i - 1] = st.max;
            d->mRGBTestData.min[i - 1] = st.min;
            d->mRGBTestData.std[i - 1] = st.std;
            d->mRGBTestData.Uniformity[i - 1] = st.uniformity;
            //更新折线
            publishSeries(i);
        }
        d->mRGBTestData.currentGray[0] = static_cast<int32_t>(std::lround(tempRGB[hisI_R]));
        d->mRGBTestData.currentGray[1] = static_cast<int32_t>(std::lround(tempRGB[hisI_G]));
        d->mRGBTestData.currentGray[2] = static_cast<int32_t>(std::lround(tempRGB[hisI_B]));
        calcRe.calcHisMaxY = std::max(1.0, d->mPosHisMaxY);
        calcRe.calcXRangePara = mPosHisMax;
    }
    else {
        if (d->mMaskIsfullzero) {
            d->mHistogramData[hisI_R].assign(d->mHistogramData[hisI_R].size(), 0.0);
            d->mHistogramData[hisI_G].assign(d->mHistogramData[hisI_G].size(), 0.0);
            d->mHistogramData[hisI_B].assign(d->mHistogramData[hisI_B].size(), 0.0);

            d->mRGBTestData.ave.assign(d->mRGBTestData.ave.size(), 0.0);
            d->mRGBTestData.max.assign(d->mRGBTestData.max.size(), 0.0);
            d->mRGBTestData.min.assign(d->mRGBTestData.min.size(), 0.0);
            d->mRGBTestData.std.assign(d->mRGBTestData.std.size(), 0.0);
            d->mRGBTestData.Uniformity.assign(d->mRGBTestData.Uniformity.size(), 0.0);
        }
        else {
            CyMediaCalc::computeRGBHistogram(data, info, &d->mClacMask, d->mMaskHaveData,
                d->mHistogramData[hisI_R], d->mHistogramData[hisI_G], d->mHistogramData[hisI_B],
                d->mRGBTestData.max, d->mRGBTestData.min, d->mRGBTestData.ave,
                d->mMaskHaveData && !d->mMaskIsfullzero && !d->mMaskSpans.empty() ? &d->mMaskSpans : nullptr);
        }
        //更新数据
        for (int hisI = hisI_R; hisI <= hisI_B; hisI++) {
            publishSeries(hisI);
            calcRe.calcXRangePara = bitRangeValue(info.bit);
        }
        if (false == d->mMaskIsfullzero) {
            //计算参数
            std::vector<int> maxXrange(3);
            CyMediaCalc::computerThreeUniformity(
                d->mHistogramData[hisI_R], d->mHistogramData[hisI_G], d->mHistogramData[hisI_B],
                d->mRGBTestData.ave, bitMaxValue(info.bit),
                d->mRGBTestData.std, d->mRGBTestData.Uniformity, maxXrange);
            //计算Y轴显示范围
            for (int hisI = hisI_R; hisI <= hisI_B; hisI++) {
                //注意：upImage* 在管线工作线程执行，不能访问控件的 GUI 状态，
                //这里对所有通道取最大值，显示范围略保守但线程安全。
                calcRe.calcHisMaxY = std::max(calcRe.calcHisMaxY,
                    CyMediaCalc::determineYAxisMax(d->mHistogramData[hisI], int(d->mHistogramData[hisI].size() * 0.02)));
            }
            calcRe.calcXRangePara = (maxXrange[0] > maxXrange[1]) ? maxXrange[0] : qMax(maxXrange[1], maxXrange[2]);
        }
    }

    return calcRe;
}

CyMediaDisGrayTest::calcImageHisFlag CyMediaDisGrayTest::upImage_Bayer(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe formatOpe) {
    calcImageHisFlag calcRe;

    if (d->mIsPos) {
        QPointF pos;
        {
            QMutexLocker lock(&d->roiMutex);
            if (d->roi.type != CyDisDrawItem::ItemType::Point) {
                return calcRe;
            }
            pos = d->roi.point;
        }

        double tempRGB[4] = { 0.0, 0.0, 0.0, 0.0 };
        CyMediaCalc::calcCoordinateColor(info, data, static_cast<int>(pos.x()), static_cast<int>(pos.y()),
            &tempRGB[hisI_R], &tempRGB[hisI_G], &tempRGB[hisI_B], formatOpe);
        if (d->mRGBTestData.currentGray.size() != 3) {
            d->mRGBTestData.currentGray.resize(3);
        }
        //入队
        for (int i = hisI_R; i <= hisI_B; i++) {
            d->mPosHisData[i].addData(tempRGB[i]);
            d->mPosHisData[i].getLinearData(d->mHistogramData[i]);
            if (d->mPosHisMaxY < tempRGB[i]) {
                d->mPosHisMaxY = tempRGB[i];
            }
            //点模式统计：对采样序列求值，否则界面上的统计值会一直停在 0
            const PosStatistics st = calcPosStatistics(d->mHistogramData[i], bitMaxValue(info.bit));
            d->mRGBTestData.ave[i - 1] = st.ave;
            d->mRGBTestData.max[i - 1] = st.max;
            d->mRGBTestData.min[i - 1] = st.min;
            d->mRGBTestData.std[i - 1] = st.std;
            d->mRGBTestData.Uniformity[i - 1] = st.uniformity;
            //更新折线
            publishSeries(i);
        }
        d->mRGBTestData.currentGray[0] = static_cast<int32_t>(std::lround(tempRGB[hisI_R]));
        d->mRGBTestData.currentGray[1] = static_cast<int32_t>(std::lround(tempRGB[hisI_G]));
        d->mRGBTestData.currentGray[2] = static_cast<int32_t>(std::lround(tempRGB[hisI_B]));
        calcRe.calcHisMaxY = std::max(1.0, d->mPosHisMaxY);
        calcRe.calcXRangePara = mPosHisMax;
    }
    else {
        if (d->mMaskIsfullzero) {
            d->mHistogramData[hisI_R].assign(d->mHistogramData[hisI_R].size(), 0.0);
            d->mHistogramData[hisI_G].assign(d->mHistogramData[hisI_G].size(), 0.0);
            d->mHistogramData[hisI_B].assign(d->mHistogramData[hisI_B].size(), 0.0);

            d->mRGBTestData.ave.assign(d->mRGBTestData.ave.size(), 0.0);
            d->mRGBTestData.max.assign(d->mRGBTestData.max.size(), 0.0);
            d->mRGBTestData.min.assign(d->mRGBTestData.min.size(), 0.0);
            d->mRGBTestData.std.assign(d->mRGBTestData.std.size(), 0.0);
            d->mRGBTestData.Uniformity.assign(d->mRGBTestData.Uniformity.size(), 0.0);
        }
        else {
            CyMediaCalc::computeBayerHistogram(data, info, &d->mClacMask, d->mMaskHaveData,
                d->mHistogramData[hisI_R], d->mHistogramData[hisI_G], d->mHistogramData[hisI_B],
                d->mRGBTestData.max, d->mRGBTestData.min, d->mRGBTestData.ave, formatOpe.bayerFunc,
                d->mMaskHaveData && !d->mMaskIsfullzero && !d->mMaskSpans.empty() ? &d->mMaskSpans : nullptr);
        }
        //更新数据
        for (int hisI = hisI_R; hisI <= hisI_B; hisI++) {
            publishSeries(hisI);
        }
    }
    if (false == d->mIsPos && false == d->mMaskIsfullzero) {
        //计算参数
        std::vector<int> maxXrange(3);
        CyMediaCalc::computerThreeUniformity(
            d->mHistogramData[hisI_R], d->mHistogramData[hisI_G], d->mHistogramData[hisI_B],
            d->mRGBTestData.ave, bitMaxValue(info.bit),
            d->mRGBTestData.std, d->mRGBTestData.Uniformity, maxXrange);
        calcRe.calcXRangePara = (maxXrange[0] > maxXrange[1]) ? maxXrange[0] : qMax(maxXrange[1], maxXrange[2]);
        //计算Y轴显示范围
        for (int hisI = hisI_R; hisI <= hisI_B; hisI++) {
            if (d->mHisView->isSeriesVisible(hisI)) {
                calcRe.calcHisMaxY = std::max(calcRe.calcHisMaxY,
                    CyMediaCalc::determineYAxisMax(d->mHistogramData[hisI], int(d->mHistogramData[hisI].size() * 0.02)));
            }
        }
    }

    return calcRe;
}

CyMediaDisGrayTest::calcImageHisFlag CyMediaDisGrayTest::upImage_YUV(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe formatOpe) {
    calcImageHisFlag calcRe;

    if (d->mIsPos) {
        QPointF pos;
        {
            QMutexLocker lock(&d->roiMutex);
            if (d->roi.type != CyDisDrawItem::ItemType::Point) {
                return calcRe;
            }
            pos = d->roi.point;
        }

        //计算像素点
        double tempRGB[4] = { 0.0, 0.0, 0.0, 0.0 };
        CyMediaCalc::calcCoordinateColor(info, data, static_cast<int>(pos.x()), static_cast<int>(pos.y()),
            &tempRGB[hisI_R], &tempRGB[hisI_G], &tempRGB[hisI_B], formatOpe);
        if (d->mRGBTestData.currentGray.size() != 3) {
            d->mRGBTestData.currentGray.resize(3);
        }
        d->mRGBTestData.currentGray[0] = static_cast<int32_t>(std::lround(tempRGB[hisI_R]));
        d->mRGBTestData.currentGray[1] = static_cast<int32_t>(std::lround(tempRGB[hisI_G]));
        d->mRGBTestData.currentGray[2] = static_cast<int32_t>(std::lround(tempRGB[hisI_B]));

        //只取 Y 分量时等同灰度（正常流程会走 upImage_Mono，这里兜底），否则按 RGB 三通道显示
        if (formatOpe.YUVFunc == YUVTRANS_Y) {
            const double gray = tempRGB[hisI_Gray];
            d->mPosHisData[hisI_Gray].addData(gray);
            d->mPosHisData[hisI_Gray].getLinearData(d->mHistogramData[hisI_Gray]);
            if (d->mPosHisMaxY < gray) {
                d->mPosHisMaxY = gray;
            }
            d->mHisTestData.currentGray = static_cast<int32_t>(std::lround(gray));
            //点模式统计：对采样序列求值，否则界面上的统计值会一直停在 0
            const PosStatistics st = calcPosStatistics(d->mHistogramData[hisI_Gray], bitMaxValue(info.bit));
            d->mHisTestData.ave = st.ave;
            d->mHisTestData.max = st.max;
            d->mHisTestData.min = st.min;
            d->mHisTestData.std = st.std;
            d->mHisTestData.Uniformity = st.uniformity;
            //更新折线
            publishSeries(hisI_Gray);
        }
        else {
            for (int i = hisI_R; i <= hisI_B; i++) {
                d->mPosHisData[i].addData(tempRGB[i]);
                d->mPosHisData[i].getLinearData(d->mHistogramData[i]);
                if (d->mPosHisMaxY < tempRGB[i]) {
                    d->mPosHisMaxY = tempRGB[i];
                }
                const PosStatistics st = calcPosStatistics(d->mHistogramData[i], bitMaxValue(info.bit));
                d->mRGBTestData.ave[i - 1] = st.ave;
                d->mRGBTestData.max[i - 1] = st.max;
                d->mRGBTestData.min[i - 1] = st.min;
                d->mRGBTestData.std[i - 1] = st.std;
                d->mRGBTestData.Uniformity[i - 1] = st.uniformity;
                //更新折线
                publishSeries(i);
            }
        }
        calcRe.calcHisMaxY = std::max(1.0, d->mPosHisMaxY);
        calcRe.calcXRangePara = mPosHisMax;
    }
    else {
        if (d->mMaskIsfullzero) {
            d->mHistogramData[hisI_R].assign(d->mHistogramData[hisI_R].size(), 0.0);
            d->mHistogramData[hisI_G].assign(d->mHistogramData[hisI_G].size(), 0.0);
            d->mHistogramData[hisI_B].assign(d->mHistogramData[hisI_B].size(), 0.0);

            d->mRGBTestData.ave.assign(d->mRGBTestData.ave.size(), 0.0);
            d->mRGBTestData.max.assign(d->mRGBTestData.max.size(), 0.0);
            d->mRGBTestData.min.assign(d->mRGBTestData.min.size(), 0.0);
            d->mRGBTestData.std.assign(d->mRGBTestData.std.size(), 0.0);
            d->mRGBTestData.Uniformity.assign(d->mRGBTestData.Uniformity.size(), 0.0);
        }
        else {
            CyMediaCalc::computerYUVHistogram(data, info, &d->mClacMask, d->mMaskHaveData,
                d->mHistogramData[hisI_R], d->mHistogramData[hisI_G], d->mHistogramData[hisI_B],
                d->mRGBTestData.max, d->mRGBTestData.min, d->mRGBTestData.ave, formatOpe.YUVFunc,
                    d->mMaskHaveData && !d->mMaskIsfullzero && !d->mMaskSpans.empty() ? &d->mMaskSpans : nullptr);
        }
        //更新数据
        for (int hisI = hisI_R; hisI <= hisI_B; hisI++) {
            publishSeries(hisI);
        }
    }
    if (false == d->mIsPos && false == d->mMaskIsfullzero) {
        //计算参数
        std::vector<int> maxXrange(3);
        CyMediaCalc::computerThreeUniformity(
            d->mHistogramData[hisI_R], d->mHistogramData[hisI_G], d->mHistogramData[hisI_B],
            d->mRGBTestData.ave, bitMaxValue(info.bit),
            d->mRGBTestData.std, d->mRGBTestData.Uniformity, maxXrange);
        calcRe.calcXRangePara = (maxXrange[0] > maxXrange[1]) ? maxXrange[0] : qMax(maxXrange[1], maxXrange[2]);
        //计算Y轴显示范围
        for (int hisI = hisI_R; hisI <= hisI_B; hisI++) {
            if (d->mHisView->isSeriesVisible(hisI)) {
                calcRe.calcHisMaxY = std::max(calcRe.calcHisMaxY,
                    CyMediaCalc::determineYAxisMax(d->mHistogramData[hisI], int(d->mHistogramData[hisI].size() * 0.02)));
            }
        }
    }

    return calcRe;
}

void CyMediaDisGrayTest::flushTrans() {
    d->mCahnnelLabel->setText(tr("Channel"));
    d->mAveageLabel[4]->setText(tr("Average"));
    d->mMaximumLabel[4]->setText(tr("Maximum"));
    d->mMinimumLabel[4]->setText(tr("Minimum"));
    d->mStdLabel[4]->setText(tr("std"));
    d->mUniformityLabel[4]->setText(tr("Uniformity"));

    d->mChannelCtlLab[0]->setText(tr("Gray"));
    d->mChannelCtlLab[1]->setText(tr("Red"));
    d->mChannelCtlLab[2]->setText(tr("Green"));
    d->mChannelCtlLab[3]->setText(tr("Blue"));

    d->mDrawAct[CyDisDrawItem::ItemType::Invalid]->setText(tr("None"));
    d->mDrawAct[CyDisDrawItem::ItemType::Point]->setText(tr("Point"));
    d->mDrawAct[CyDisDrawItem::ItemType::Rectangle]->setText(tr("Rectangle"));
    d->mDrawAct[CyDisDrawItem::ItemType::Line]->setText(tr("Line"));
    d->mDrawAct[CyDisDrawItem::ItemType::Ellipse]->setText(tr("Ellipse"));
    d->mDrawAct[CyDisDrawItem::ItemType::Polygon]->setText(tr("Polygon"));

    d->mResetBtn->setText(tr("Reset shaft"));

    //直方图控件
    d->mXCellStep->setCaption(tr("X/cell"));
    d->mYCellStep->setCaption(tr("Y/cell"));
    d->mAutoYBox->setText(tr("Auto Y"));

    d->mHisView->setChannelName(CyHistogramView::Ch_Gray, (!d->mIsPos && d->mIsGray) ? tr("Quantity") : tr("Gray"));
    d->mHisView->setChannelName(CyHistogramView::Ch_Red, tr("Red"));
    d->mHisView->setChannelName(CyHistogramView::Ch_Green, tr("Green"));
    d->mHisView->setChannelName(CyHistogramView::Ch_Blue, tr("Blue"));
    d->mHisView->setAxisTitles(
        (d->mIsPos || !d->mIsGray) ? tr("Horizontal axis") : tr("Grayscale"), tr("Quantity"));
}

void CyMediaDisGrayTest::setThemeColor(QColor color) {
    d->mHisView->setThemeColor(color);
    d->mXCellStep->setThemeColor(color);
    d->mYCellStep->setThemeColor(color);

    d->mDrawAct[CyDisDrawItem::ItemType::Invalid]->setIcon(CyDisDrawItem::drawItemIcon(CyDisDrawItem::Invalid, 32, color));
    d->mDrawAct[CyDisDrawItem::ItemType::Point]->setIcon(CyDisDrawItem::drawItemIcon(CyDisDrawItem::Point, 32, color));
    d->mDrawAct[CyDisDrawItem::ItemType::Rectangle]->setIcon(CyDisDrawItem::drawItemIcon(CyDisDrawItem::Rectangle, 32, color));
    d->mDrawAct[CyDisDrawItem::ItemType::Line]->setIcon(CyDisDrawItem::drawItemIcon(CyDisDrawItem::Line, 32, color));
    d->mDrawAct[CyDisDrawItem::ItemType::Ellipse]->setIcon(CyDisDrawItem::drawItemIcon(CyDisDrawItem::Ellipse, 32, color));
    d->mDrawAct[CyDisDrawItem::ItemType::Polygon]->setIcon(CyDisDrawItem::drawItemIcon(CyDisDrawItem::Polygon, 32, color));
}

void CyMediaDisGrayTest::onUphisVisible() {
    //折线图 / 柱形图由统一控件切换风格；点模式与线段剖面固定使用折线，且按样本点连线而非阶梯线
    if (d->mIsPos || d->mProfileActive) {
        d->mHisView->setDisplayStyle(CyHistogramView::Style_Line);
        d->mHisView->setStepLine(false);
    }
    else {
        d->mHisView->setDisplayStyle(CyHistogramView::Style_Bars);
        d->mHisView->setStepLine(true);
    }

    for (int i = hisI_Gray; i <= hisI_B; i++) {
        if (i == hisI_Gray) {
            d->mHisView->setSeriesVisible(i, d->mIsGray);
        }
        else {
            d->mHisView->setSeriesVisible(i,
                !d->mIsGray && d->mChannelCtlLab[i]->isChecked());
        }
    }

    d->nTestInfoEditWidget[hisI_Gray]->setVisible(d->mIsGray);
    d->nTestInfoEditWidget[hisI_R]->setVisible(!d->mIsGray);
    d->nTestInfoEditWidget[hisI_G]->setVisible(!d->mIsGray);
    d->nTestInfoEditWidget[hisI_B]->setVisible(!d->mIsGray);

    d->mHisView->setChannelName(CyHistogramView::Ch_Gray, (!d->mIsPos && d->mIsGray) ? tr("Quantity") : tr("Gray"));
    d->mHisView->setAxisTitles(
        (d->mIsPos || !d->mIsGray) ? tr("Horizontal axis") : tr("Grayscale"), tr("Quantity"));

    d->mHisView->update();
}

void CyMediaDisGrayTest::onUpTestData() {
    bool isPoint = d->mIsPos;
    if (d->mIsGray) {
        if (isPoint) {
            d->mAveageLabel[hisI_Gray]->setText(QString("%1(%2)")
            .arg(QString::number(d->mHisTestData.ave, 'f', 3))
            .arg(QString::number(d->mHisTestData.currentGray)));
        }
        else {
            d->mAveageLabel[hisI_Gray]->setText(QString::number(d->mHisTestData.ave, 'f', 3));
        }
        d->mMaximumLabel[hisI_Gray]->setText(QString::number(d->mHisTestData.max, 'f', 3));
        d->mMinimumLabel[hisI_Gray]->setText(QString::number(d->mHisTestData.min, 'f', 3));
        d->mStdLabel[hisI_Gray]->setText(QString::number(d->mHisTestData.std, 'f', 3));
        d->mUniformityLabel[hisI_Gray]->setText(QString::number(d->mHisTestData.Uniformity, 'f', 3));
    }
    else{
        for (int i = hisI_R; i <= hisI_B; i++) {
            if (isPoint) {
                d->mAveageLabel[i]->setText(QString("%1(%2)")
                    .arg(QString::number(d->mRGBTestData.ave[i - 1], 'f', 3))
                    .arg(QString::number(d->mRGBTestData.currentGray[i - 1])));
            }
            else {
                d->mAveageLabel[i]->setText(QString::number(d->mRGBTestData.ave[i - 1], 'f', 3));
            }
            d->mMaximumLabel[i]->setText(QString::number(d->mRGBTestData.max[i - 1], 'f', 3));
            d->mMinimumLabel[i]->setText(QString::number(d->mRGBTestData.min[i - 1], 'f', 3));
            d->mStdLabel[i]->setText(QString::number(d->mRGBTestData.std[i - 1], 'f', 3));
            d->mUniformityLabel[i]->setText(QString::number(d->mRGBTestData.Uniformity[i - 1], 'f', 3));
        }
    }
}

void CyMediaDisGrayTest::onUpHisRange(int minX, int maxX, int maxY) {
    if (d->mHisView->xMaxRange() != maxX || d->mHisView->xMinRange() != minX) {
        d->mHisView->setXMinRange(minX);
        d->mHisView->setXMaxRange(maxX);
        updateAxisRanges();
    }

    if (maxY > 0) {
        //限制手动缩放的 Y 上限，同时给自动模式一个参考峰值
        d->mHisView->setYMaxRange(qMax(1.0, double(maxY) * 4.0));
        d->mHisView->setYHintMax(maxY);
    }
    syncAxisControls();
}

void CyMediaDisGrayTest::updateAxisRanges() {
    syncAxisControls();
}

void CyMediaDisGrayTest::syncAxisControls() {
    if (!d->mHisView) return;

    const int maxX = qMax(1, d->mHisView->xMaxRange() - d->mHisView->xMinRange() + 1);
    const double yBound = std::ceil(d->mHisView->yMaxRange());
    const int maxY = (yBound >= 2000000000.0) ? 2000000000 : qMax(1, int(yBound));

    d->mXCellStep->setRange(1, maxX);
    d->mXCellStep->setValue(d->mHisView->xPerCell());
    d->mYCellStep->setRange(1, maxY);
    d->mYCellStep->setValue(d->mHisView->yPerCell());

    {
        QSignalBlocker blocker(d->mAutoYBox);
        d->mAutoYBox->setChecked(d->mHisView->autoY());
    }
}

bool CyMediaDisGrayTest::updateLineProfile(CyMedia::ImageShowInfo& info, uint8_t* data, CyMedia::ImageColorOpe formatOpe) {
    CyMediaRoiSnapshot roi;
    {
        QMutexLocker lock(&d->roiMutex);
        roi = d->roi;
    }
    const QPolygonF poly = roi.path.toSubpathPolygons().value(0);
    if (poly.size() < 2) return false;

    QPointF p1 = poly.first();
    QPointF p2 = poly.last();

    int axisKind = 0;
    const double dx = p2.x() - p1.x();
    const double dy = p2.y() - p1.y();
    if (qAbs(dx) <= 1.0) axisKind = 1;        // 竖直（容差 1px）
    else if (qAbs(dy) <= 1.0) axisKind = 2;   // 水平（容差 1px）

    // 顺序规范化：竖直按 y 升序、水平按 x 升序、斜线按 (y,x) 字典序。
    // 不规范化的话，同一根线从右往左/从下往上画，曲线方向会反过来。
    bool swap = false;
    if (axisKind == 1) {
        swap = (p2.y() < p1.y());
    }
    else if (axisKind == 2) {
        swap = (p2.x() < p1.x());
    }
    else {
        swap = (p2.y() < p1.y())
            || (qFuzzyCompare(1.0 + p2.y(), 1.0 + p1.y()) && p2.x() < p1.x());
    }
    if (swap) std::swap(p1, p2);

    const double spanX = p2.x() - p1.x();
    const double spanY = p2.y() - p1.y();
    const int count = int(std::lround(std::max(qAbs(spanX), qAbs(spanY)))) + 1;
    if (count < 2) return false;

    const int channels = d->mIsGray ? 1 : 3;
    std::vector<double> samples[3];
    for (int c = 0; c < channels; ++c) samples[c].resize(size_t(count));

    for (int i = 0; i < count; ++i) {
        const double t = double(i) / double(count - 1);
        int x = qRound(p1.x() + spanX * t);
        int y = qRound(p1.y() + spanY * t);
        x = qBound(0, x, int(info.width) - 1);
        y = qBound(0, y, int(info.height) - 1);

        double r = 0.0, g = 0.0, b = 0.0;
        CyMediaCalc::calcCoordinateColor(info, data, x, y, &r, &g, &b, formatOpe);
        if (channels == 1) {
            samples[0][size_t(i)] = r;
        }
        else {
            samples[0][size_t(i)] = r;
            samples[1][size_t(i)] = g;
            samples[2][size_t(i)] = b;
        }
    }

    // X 轴起点：竖直=起始行号、水平=起始列号、斜线=0（沿线距离）
    int base = 0;
    if (axisKind == 1) base = qRound(qMin(p1.y(), p2.y()));
    else if (axisKind == 2) base = qRound(qMin(p1.x(), p2.x()));

    d->mSeriesBase = base;
    d->mHistogramData[hisI_Gray] = samples[0];
    if (channels == 3) {
        d->mHistogramData[hisI_R] = samples[0];
        d->mHistogramData[hisI_G] = samples[1];
        d->mHistogramData[hisI_B] = samples[2];
    }
    else {
        d->mHistogramData[hisI_R].clear();
        d->mHistogramData[hisI_G].clear();
        d->mHistogramData[hisI_B].clear();
    }

    const double bitMax = bitMaxValue(info.bit);
    const int bitMaxI = int(bitMax);

    // 视图配置只能在 GUI 线程做：轴/起点变化时投递一次
    if (!d->mProfileKeyActive
        || d->mProfileKeyAxis != axisKind
        || d->mProfileKeyBase != base) {
        d->mProfileKeyActive = true;
        d->mProfileKeyAxis = axisKind;
        d->mProfileKeyBase = base;
        emit upProfileConfig(axisKind, base, count, bitMaxI, true);
    }

    // 统计量复用点模式的样本统计，保证“线上测量”与“点测量”口径一致
    if (channels == 1) {
        const PosStatistics st = calcPosStatistics(samples[0], bitMax);
        d->mHisTestData.ave = st.ave;
        d->mHisTestData.max = st.max;
        d->mHisTestData.min = st.min;
        d->mHisTestData.std = st.std;
        d->mHisTestData.Uniformity = st.uniformity;
        d->mHisTestData.currentGray = static_cast<int32_t>(std::lround(samples[0].back()));
    }
    else {
        for (int c = 0; c < 3; ++c) {
            const PosStatistics st = calcPosStatistics(samples[c], bitMax);
            d->mRGBTestData.ave[c] = st.ave;
            d->mRGBTestData.max[c] = st.max;
            d->mRGBTestData.min[c] = st.min;
            d->mRGBTestData.std[c] = st.std;
            d->mRGBTestData.Uniformity[c] = st.uniformity;
            d->mRGBTestData.currentGray[c] = static_cast<int32_t>(std::lround(samples[c].back()));
        }
    }

    for (int i = hisI_Gray; i <= hisI_B; ++i) {
        publishSeries(i);
    }
    emit upHisRange(base, base + count - 1, bitMaxI);
    emit upTestData();
    return true;
}

void CyMediaDisGrayTest::onUpProfileConfig(int axisKind, int base, int count, int bitMax, bool active) {
    Q_UNUSED(base);
    Q_UNUSED(count);
    if (!d->mHisView) return;

    d->mProfileActive = active;

    if (!active) {
        d->mHisView->setPlotKind(CyHistogramView::Plot_Histogram);
        d->mHisView->setXAdjustable(true);
        d->mHisView->setLevelFormat(0);
        d->mHisView->setLevelUnit(QString());
        d->mHisView->setAxisTitles(QString(), QString());
        d->mHisView->setDownsample(CyHistogramView::Down_PeakHold);
        onUphisVisible();
        return;
    }

    d->mHisView->setPlotKind(CyHistogramView::Plot_Profile);
    d->mHisView->setXAdjustable(false);
    d->mHisView->setLevelFormat(1);
    d->mHisView->setLevelUnit(axisKind == 0 ? QString() : QStringLiteral("px"));
    d->mHisView->setAxisTitles(
        axisKind == 1 ? tr("Row") : axisKind == 2 ? tr("Column") : tr("Distance"),
        tr("Gray"));
    d->mHisView->setDownsample(CyHistogramView::Down_MinMax);
    if (bitMax > 0) {
        d->mHisView->setYMaxRange(double(bitMax) * 4.0);
    }
    onUphisVisible();
}

bool CyMediaDisGrayTest::currentItemIsPos() {
    QMutexLocker lock(&d->roiMutex);
    return d->roi.type == CyDisDrawItem::ItemType::Point;
}

void CyMediaDisGrayTest::upMask(QSize imgSize) {
    d->mMaskIsfullzero = false;

    CyMediaRoiSnapshot roi;
    {
        QMutexLocker lock(&d->roiMutex);
        roi = d->roi;
    }

    if (roi.preview ||
        roi.type == CyDisDrawItem::ItemType::Invalid ||
        roi.type == CyDisDrawItem::ItemType::Point ||
        roi.path.isEmpty() ||
        imgSize.width() <= 0 || imgSize.height() <= 0) {
        d->mMaskHaveData = false;
        d->mMaskReady = false;
        d->mMaskSpans.clear();
        return;
    }

    const int w = imgSize.width();
    const int h = imgSize.height();
    const QRect imageRect(0, 0, w, h);
    // 包围盒向外放 2px：路径几何之外还有 1px 画笔描边。
    const QRect bounds = roi.path.boundingRect().toAlignedRect().adjusted(-2, -2, 2, 2) & imageRect;

    // 缓存命中：几何版本、图像尺寸、包围盒都没变 → 直接复用，不重建
    if (d->mMaskReady
        && d->mMaskImageSize == imgSize
        && d->mMaskRevision == roi.revision
        && d->mMaskBounds == bounds) {
        d->mMaskHaveData = true;
        return;
    }

    const size_t pixelCount = size_t(w) * size_t(h);
    if (d->mClacMask.size() != pixelCount) {
        d->mClacMask.assign(pixelCount, 0);
        d->mMaskBounds = QRect();
        d->mMaskReady = false;
    }

    if (bounds.isEmpty()) {
        d->mMaskHaveData = false;
        d->mMaskReady = false;
        d->mMaskSpans.clear();
        return;
    }

    // 只清"旧包围盒 ∪ 新包围盒"：几何变化时旧像素必须清掉，否则会残留在新掩码里。
    clearMaskRect(d->mClacMask, w, d->mMaskBounds);
    clearMaskRect(d->mClacMask, w, bounds);

    d->mMaskIsfullzero = !CyDisDrawItem::rasterizePathMask(roi.path, imgSize, d->mClacMask);
    d->mMaskHaveData = true;

    // 由掩码生成扫描线区间：统计时只遍历这些 [x0,x1)，不再逐像素查表（D3）
    d->mMaskSpans.clear();
    if (!d->mMaskIsfullzero) {
        const int bx0 = bounds.left();
        const int bx1 = bounds.right();
        for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
            const uint8_t* row = d->mClacMask.data() + size_t(y) * size_t(w);
            int x = bx0;
            while (x <= bx1) {
                while (x <= bx1 && row[x] == 0) ++x;
                if (x > bx1) break;
                const int start = x;
                while (x <= bx1 && row[x] != 0) ++x;
                d->mMaskSpans.push_back(CyMedia::RoiSpan{ y, start, x });
            }
        }
    }

    d->mMaskImageSize = imgSize;
    d->mMaskRevision = roi.revision;
    d->mMaskBounds = bounds;
    d->mMaskReady = true;
}
