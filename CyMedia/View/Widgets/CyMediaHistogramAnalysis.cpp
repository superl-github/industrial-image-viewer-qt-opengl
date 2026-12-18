#include "CyMediaHistogramAnalysis.h"

#include "Calculate.h"

namespace CyMedia {
namespace Widgets {

namespace {

    /// 与两个面板现有的上限保持一致：超过后 Calculate 会分配巨量内存。
    constexpr int kMaxHistogramBits = 20;

    inline void resetRgb( HistogramSnapshot& snapshot ) {
        snapshot.red.clear();
        snapshot.green.clear();
        snapshot.blue.clear();
        snapshot.rgbMax.assign(3, 0.0);
        snapshot.rgbMin.assign(3, 0.0);
        snapshot.rgbAve.assign(3, 0.0);
    }

} // namespace

bool HistogramAnalyzer::analyze(const ImageShowInfo& info, uint8_t* data,
    const ImageColorOpe& colorOpe, const Request& request,
    HistogramSnapshot& out) const {
    out = HistogramSnapshot();
    out.info = info;
    out.colorOpe = colorOpe;

    if (!data || (!request.needMeasurement && !request.needStretch)) return false;
    if (info.bit < 1 || info.bit > kMaxHistogramBits) return false;

    ImageShowInfo infoCopy = info;

    // 1) 测量窗口的整图直方图（单色/彩色分支与 CyMediaDisGrayTest::upImage 一致）。
    if (request.needMeasurement) {
        const bool monoLike = info.isMono(colorOpe);
        if (monoLike) {
            bool ok = false;
            if (info.isYUV()) {
                // 与 GrayTest::upImage_Mono 的处理保持一致：只取第一个通道的统计值。
                out.rgbMax.assign(3, 0.0);
                out.rgbMin.assign(3, 0.0);
                out.rgbAve.assign(3, 0.0);
                ok = CyMediaCalc::computerYUVHistogram(data, infoCopy,
                    out.gray, out.gray, out.gray,
                    out.rgbMax, out.rgbMin, out.rgbAve,
                    colorOpe.YUVFunc, request.roiSpans);
                if (ok) {
                    out.grayMax = out.rgbMax[0];
                    out.grayMin = out.rgbMin[0];
                    out.grayAve = out.rgbAve[0];
                }
            }
            else {
                ok = CyMediaCalc::computeGrayHistogram(data, infoCopy, out.gray,
                    &out.grayMax, &out.grayMin, &out.grayAve, request.roiSpans);
            }
            out.grayValid = ok && !out.gray.empty();
        }
        else if (info.isRGB()) {
            resetRgb(out);
            const bool ok = CyMediaCalc::computeRGBHistogram(data, infoCopy,
                out.red, out.green, out.blue,
                out.rgbMax, out.rgbMin, out.rgbAve, request.roiSpans);
            out.rgbValid = ok && !out.red.empty();
        }
        else if (info.isBayer()) {
            resetRgb(out);
            const bool ok = CyMediaCalc::computeBayerHistogram(data, infoCopy,
                out.red, out.green, out.blue,
                out.rgbMax, out.rgbMin, out.rgbAve,
                colorOpe.bayerFunc, request.roiSpans);
            out.rgbValid = ok && !out.red.empty();
        }
        else if (info.isYUV()) {
            resetRgb(out);
            const bool ok = CyMediaCalc::computerYUVHistogram(data, infoCopy,
                out.red, out.green, out.blue,
                out.rgbMax, out.rgbMin, out.rgbAve,
                colorOpe.YUVFunc, request.roiSpans);
            out.rgbValid = ok && !out.red.empty();
        }
        // 其它格式（如 RGBA）不支持直方图：保持 invalid，由调用方清空显示。
    }

    // 2) 拉伸面板/自动拉伸的单通道直方图。
    if (request.needStretch) {
        const StretchType histType = (request.stretchType == stretch_None)
            ? stretch_Gray : request.stretchType;

        // 纯单色、或 Bayer 按原始数据统计时，测量窗口与拉伸面板需要的是同一份
        // computeGrayHistogram 结果；整图无 ROI 时直接复用，避免同一帧扫两遍。
        const bool canShareGray = request.needMeasurement
            && out.grayValid
            && request.roiSpans == nullptr
            && (info.isMono()
                || (info.isBayer() && colorOpe.bayerFunc == DEMOSAIC_NONE));

        if (canShareGray) {
            out.stretch = out.gray;
        }
        else if (info.isMono()) {
            double maxV = 0.0, minV = 0.0, aveV = 0.0;
            CyMediaCalc::computeGrayHistogram(data, infoCopy, out.stretch,
                &maxV, &minV, &aveV);
        }
        else if (info.isBayer()) {
            // 与 GrayStretch::upImageData 一致：raw 选项跳过去马赛克，直接统计 CFA。
            const DemosaicingMethod func = request.rawBayer
                ? DEMOSAIC_NONE : colorOpe.bayerFunc;
            const StretchType type = request.rawBayer
                ? stretch_Gray : histType;
            CyMediaCalc::computeBayerHistogram(data, infoCopy, out.stretch, type, func);
        }
        else if (info.isYUV()) {
            CyMediaCalc::computerYUVHistogram(data, infoCopy, out.stretch,
                histType, colorOpe.YUVFunc);
        }
        else {
            // 与 GrayStretch 一致：RGB/BGR（以及其它非单色格式）走 RGB 拉伸直方图。
            CyMediaCalc::computeRGBHistogram(data, infoCopy, out.stretch, histType);
        }

        out.stretchValid = !out.stretch.empty();
        out.stretchType = request.stretchType;
        out.stretchRawBayer = request.rawBayer;
    }

    return out.valid();
}

} // namespace Widgets
} // namespace CyMedia
