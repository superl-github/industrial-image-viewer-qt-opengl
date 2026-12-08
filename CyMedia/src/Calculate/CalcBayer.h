#pragma once

#include "../common/ImageTypes.h"

#include <vector>

namespace CyMediaCalc_Bayer {
    //计算坐标处颜色
    CyMedia::RgbPixel calcCoordinateColor(const CyMedia::ImageShowInfo& info, const uint8_t* pdata, int32_t x, int32_t y, CyMedia::DemosaicingMethod func = CyMedia::DEMOSAIC_BILINEAR);

    //计算直方图
    bool computeHistogram(const CyMedia::ImageShowInfo& info, const uint8_t* data, std::vector<uint8_t>* mask, bool useMask,
        std::vector<double>& Rhistogram,
        std::vector<double>& Ghistogram,
        std::vector<double>& Bhistogram,
        std::vector<double>& maxPixel, std::vector<double>& minPixel, std::vector<double>& avePixel,
        CyMedia::DemosaicingMethod func = CyMedia::DEMOSAIC_BILINEAR, const std::vector<CyMedia::RoiSpan>* spans = nullptr);

    bool computeHistogram_Stretch(const CyMedia::ImageShowInfo& info, const uint8_t* data,
        std::vector<double>& Rhistogram,
        CyMedia::DemosaicingMethod func = CyMedia::DEMOSAIC_BILINEAR,
        CyMedia::StretchType type = CyMedia::stretch_None);

    //图像转换
    bool bayer2RGB(const CyMedia::ImageShowInfo& info, const uint8_t* data, uint8_t* outdata, CyMedia::DemosaicingMethod func = CyMedia::DEMOSAIC_BILINEAR);
    bool bayer2RGB_8(const CyMedia::ImageShowInfo& info, const uint8_t* data, uint8_t* outdata, CyMedia::DemosaicingMethod func = CyMedia::DEMOSAIC_BILINEAR);
}
