#pragma once

#include "../common/ImageTypes.h"
#include <vector>

using namespace CyMedia;
namespace CyMediaCalc_Mono {
    //计算坐标处颜色
    int32_t calcCoordinateColor_Mono(ImageShowInfo& info, uint8_t* pdata, size_t idx);
    int32_t calcCoordinateColor_Mono10P(const uint8_t* data, size_t idx);
    int32_t calcCoordinateColor_Mono12P(const uint8_t* data, size_t idx);
    int32_t calcCoordinateColor_Mono10P_GVSP(const uint8_t* data, size_t idx);
    int32_t calcCoordinateColor_Mono12P_GVSP(const uint8_t* data, size_t idx);

    //计算直方图
    // spans 非空时走"扫描线"快速路径：只遍历 ROI 内的像素，不做掩码查询（D3），
    // 局部直方图用 uint32 降低每帧分配/带宽（D5）。
    bool computeHistogram(const ImageShowInfo& info, const uint8_t* data, std::vector<uint8_t>* calcMask, bool useMask,
        std::vector<double>& histogram,
        double* maxPixel, double* minPixel, double* avePixel,
        const std::vector<RoiSpan>* spans = nullptr);

    void computerUniformity(const std::vector<double>& histogram, const double& ave, double& maxBitColor, double* std, double* uniformity, int* hisXRangeMax);

    //图像转换
    bool Mono10P2MonoConver(const ImageShowInfo& info, const uint8_t* data, uint16_t* outdata);
    bool Mono12P2MonoConver(const ImageShowInfo& info, const uint8_t* data, uint16_t* outdata);
    bool Mono10P_GVSP2MonoConver(const ImageShowInfo& info, const uint8_t* data, uint16_t* outdata);
    bool Mono12P_GVSP2MonoConver(const ImageShowInfo& info, const uint8_t* data, uint16_t* outdata);
    bool MonoUmPack_8(const ImageShowInfo& info, const uint8_t* data, uint8_t* outdata);
}
