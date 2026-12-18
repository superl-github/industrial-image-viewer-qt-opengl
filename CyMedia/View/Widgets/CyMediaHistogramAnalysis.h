/**
 * @file CyMediaHistogramAnalysis.h
 * @brief 共享直方图分析：一次分析结果供多个面板消费。
 *
 * @details
 *  CyMediaDisGrayStretch（拉伸/自动拉伸）与 CyMediaDisGrayTest（直方图/统计）
 *  原先各自接收原始帧、各自做整幅直方图计算。大图高帧率下同一帧被重复扫描，
 *  自动拉伸还会随每帧数据重算。
 *
 *  本模块把“计算”从两个控件中抽出来：调用方按自己的节拍（建议 4~5Hz）
 *  对最近一帧调用 HistogramAnalyzer::analyze()，得到 HistogramSnapshot；
 *  再把同一份快照交给两个控件（upHistogram）。控件只负责渲染、统计指标和
 *  基于已有直方图计算自动拉伸参数，不再触碰原始像素。
 *
 *  点模式时序、线段剖面、带 ROI 的统计等特殊测量仍保留原控件入口；
 *  HistogramSnapshot 的测量通道当前用于“整幅图像、无 ROI”的直方图。
 *
 * @note 纯计算/值类型，不依赖 Qt UI；可被工作线程调用。快照内数据为调用方
 *       所有，下一次 analyze() 复用前不会被修改。
 */
#pragma once
#include "common/Export.h"
#include "common/ImageTypes.h"

#include <vector>

namespace CyMedia {
namespace Widgets {

    /**
     * @brief 一次分析的结果。
     * @details
     *  - grayValid：单色/按单色显示的图像（含 Bayer raw、YUV 只取 Y）的整图直方图；
     *  - rgbValid：RGB/Bayer/YUV 按彩色处理时的三通道整图直方图；
     *  - stretchValid：供灰度拉伸面板/自动拉伸使用的单通道直方图。
     *  - stretch 与 gray 在“纯单色（或 Bayer raw）+ 整图”时只计算一次、内容相同。
     */
    struct HistogramSnapshot {
        ImageShowInfo info;
        ImageColorOpe colorOpe;

        // 供直方图/测量窗口使用（整图，无 ROI）
        bool grayValid = false;
        std::vector<double> gray;
        double grayMax = 0.0;
        double grayMin = 0.0;
        double grayAve = 0.0;

        bool rgbValid = false;
        std::vector<double> red;
        std::vector<double> green;
        std::vector<double> blue;
        std::vector<double> rgbMax;   ///< 3 项，与 RGB 通道对应
        std::vector<double> rgbMin;
        std::vector<double> rgbAve;

        // 供拉伸面板/自动拉伸使用
        bool stretchValid = false;
        std::vector<double> stretch;
        StretchType stretchType = stretch_None;
        bool stretchRawBayer = false;

        bool valid() const { return grayValid || rgbValid || stretchValid; }
    };

    /**
     * @brief 直方图分析器。
     * @details 无内部线程、无缓存；同一实例可重复使用，缓冲区复用由输出快照承担。
     *          调用方负责节拍与“哪些面板需要数据”的判断。
     */
    class CYMEDIA_LIB HistogramAnalyzer {
    public:
        struct Request {
            bool needMeasurement = false; ///< 需要 gray/rgb 测量直方图（直方图窗口）
            bool needStretch = false;     ///< 需要 stretch 直方图（拉伸面板/自动拉伸）
            StretchType stretchType = stretch_None;
            bool rawBayer = false;        ///< 拉伸面板的“Bayer 原始数据”选项
            /// 测量通道的 ROI 扫描线区间；为空表示整幅图像。
            const std::vector<RoiSpan>* roiSpans = nullptr;
        };

        /**
         * @brief 按请求计算直方图，写入 snapshot。
         * @return 至少有一个请求的直方图有效时返回 true。
         * @note data 必须与 info 描述一致；调用期间数据保持有效。
         */
        bool analyze(const ImageShowInfo& info, uint8_t* data,
                     const ImageColorOpe& colorOpe, const Request& request,
                     HistogramSnapshot& snapshot) const;
    };

} // namespace Widgets
} // namespace CyMedia
