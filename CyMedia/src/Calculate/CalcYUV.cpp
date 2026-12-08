#include "CalcYUV.h"
#include "CalcColor.h"

#include <vector>
#include <algorithm>
#include <cmath>
#include <cstring>

#if defined _MSC_VER
#include <ppl.h>
#include <thread>
#elif defined _OPENMP
#include <omp.h>
#endif

namespace CyMediaCalc_YUV {

// ---------- 内部辅助函数 ----------
// YUV 转 RGB (BT.601 全范围，Y/U/V 均为 0~255)
static inline void YUVtoRGB(uint8_t Y, uint8_t U, uint8_t V,
    uint8_t& R, uint8_t& G, uint8_t& B) {
    int y = Y;
    int u = U - 128;
    int v = V - 128;

    int r = y + static_cast<int>(1.402 * v + 0.5);
    int g = y - static_cast<int>(0.344 * u + 0.714 * v + 0.5);
    int b = y + static_cast<int>(1.772 * u + 0.5);

    R = static_cast<uint8_t>(std::clamp(r, 0, 255));
    G = static_cast<uint8_t>(std::clamp(g, 0, 255));
    B = static_cast<uint8_t>(std::clamp(b, 0, 255));
}

// 从 YUV 数据中提取指定坐标的 Y、U、V 分量
static inline bool getYUV(const ImageShowInfo& info, const uint8_t* data,
    int x, int y, uint8_t& Y, uint8_t& U, uint8_t& V) {
    int w = info.width;
    int h = info.height;
    if (x < 0 || x >= w || y < 0 || y >= h)
        return false;

    switch (info.format) {
        case FOURCC_YUY2: {
            int stride = w * 2;               // 每行字节数
            const uint8_t* row = data + y * stride;
            int pix_byte = x * 2;
            Y = row[pix_byte];
            int macro = (x / 2) * 4;
            U = row[macro + 1];
            V = row[macro + 3];
            break;
        }
        case FOURCC_YVYU: {
            int stride = w * 2;
            const uint8_t* row = data + y * stride;
            int pix_byte = x * 2;
            Y = row[pix_byte];
            int macro = (x / 2) * 4;
            V = row[macro + 1];
            U = row[macro + 3];
            break;
        }
        case FOURCC_I422: {
            int y_stride = w;
            int uv_stride = w / 2;
            int y_off = y * y_stride + x;
            int uv_x = x / 2;
            int uv_off = y * uv_stride + uv_x;  // 422 中 U/V 与 Y 同高
            Y = data[y_off];
            U = data[w * h + uv_off];
            V = data[w * h + (w / 2) * h + uv_off];
            break;
        }
        case FOURCC_YV16: {
            int y_stride = w;
            int uv_stride = w / 2;
            int y_off = y * y_stride + x;
            int uv_x = x / 2;
            int uv_off = y * uv_stride + uv_x;
            Y = data[y_off];
            V = data[w * h + uv_off];
            U = data[w * h + (w / 2) * h + uv_off];
            break;
        }
        case FOURCC_I420: {
            int y_stride = w;
            int uv_stride = w / 2;
            int y_off = y * y_stride + x;
            int uv_x = x / 2;
            int uv_y = y / 2;
            int uv_off = uv_y * uv_stride + uv_x;
            Y = data[y_off];
            int uv_start = w * h;
            int uv_size = (w / 2) * (h / 2);
            U = data[uv_start + uv_off];
            V = data[uv_start + uv_size + uv_off];
            break;
        }
        case FOURCC_YV12: {
            int y_stride = w;
            int uv_stride = w / 2;
            int y_off = y * y_stride + x;
            int uv_x = x / 2;
            int uv_y = y / 2;
            int uv_off = uv_y * uv_stride + uv_x;
            Y = data[y_off];
            int uv_start = w * h;
            int uv_size = (w / 2) * (h / 2);
            V = data[uv_start + uv_off];
            U = data[uv_start + uv_size + uv_off];
            break;
        }
        case FOURCC_NV12: {
            int y_stride = w;
            int uv_stride = w;          // UV 平面每行也是 w 字节（因为 U/V 交错）
            int y_off = y * y_stride + x;
            int uv_x = x / 2;
            int uv_y = y / 2;
            int uv_off = uv_y * uv_stride + uv_x * 2;  // 每个 UV 对占 2 字节
            Y = data[y_off];
            int uv_start = w * h;
            U = data[uv_start + uv_off];
            V = data[uv_start + uv_off + 1];
            break;
        }
        case FOURCC_NV21: {
            int y_stride = w;
            int uv_stride = w;
            int y_off = y * y_stride + x;
            int uv_x = x / 2;
            int uv_y = y / 2;
            int uv_off = uv_y * uv_stride + uv_x * 2;
            Y = data[y_off];
            int uv_start = w * h;
            V = data[uv_start + uv_off];
            U = data[uv_start + uv_off + 1];
            break;
        }
        default:
            return false;
    }
    return true;
}

// ---------- 公开函数实现 ----------

RgbPixel calcCoordinateColor(const ImageShowInfo& info, const uint8_t* pdata,
    int32_t x, int32_t y, YUVTransMethod func) {
    RgbPixel result{ 0, 0, 0 };
    uint8_t Y, U, V;
    if (!getYUV(info, pdata, x, y, Y, U, V)) {
        return result;   // 格式不支持或坐标越界返回黑色
    }

    if (func == YUVTRANS_Y) {
        result.r = result.g = result.b = static_cast<int32_t>(Y);
    }
    else {
        uint8_t R, G, B;
        YUVtoRGB(Y, U, V, R, G, B);
        result.r = static_cast<int32_t>(R);
        result.g = static_cast<int32_t>(G);
        result.b = static_cast<int32_t>(B);
    }
    return result;
}

bool computeHistogram(const ImageShowInfo& info, const uint8_t* data,
    std::vector<uint8_t>* mask, bool useMask,
    std::vector<double>& Rhistogram,
    std::vector<double>& Ghistogram,
    std::vector<double>& Bhistogram,
    std::vector<double>& maxPixel,
    std::vector<double>& minPixel,
    std::vector<double>& avePixel,
    YUVTransMethod func, const std::vector<RoiSpan>* spans) {
    if (!info.isYUV() || data == nullptr)
        return false;

    int w = info.width;
    int h = info.height;
    int total = w * h;

    // 初始化直方图 (0~255)
    Rhistogram.assign(256, 0.0);
    if (func != YUVTRANS_Y) {
        Ghistogram.assign(256, 0.0);
        Bhistogram.assign(256, 0.0);
    }
        
    // 统计变量
    double sumR = 0.0, sumG = 0.0, sumB = 0.0;
    int32_t minR = 255, maxR = 0;
    int32_t minG = 255, maxG = 0;
    int32_t minB = 255, maxB = 0;
    int64_t count = 0;

    // 【D3】扫描线快速路径：只遍历 ROI 区间，不做掩码查询
    if (spans && !spans->empty()) {
        for (const RoiSpan& s : *spans) {
            const int x1 = std::min(s.x1, w);
            for (int x = std::max(0, s.x0); x < x1; ++x) {
                uint8_t Y, U, V;
                if (!getYUV(info, data, x, s.y, Y, U, V))
                    continue;

                int32_t r, g, b;
                if (func == YUVTRANS_Y) {
                    r = g = b = static_cast<int32_t>(Y);
                    Rhistogram[Y] += 1.0;
                }
                else {
                    uint8_t R8, G8, B8;
                    YUVtoRGB(Y, U, V, R8, G8, B8);
                    r = static_cast<int32_t>(R8);
                    g = static_cast<int32_t>(G8);
                    b = static_cast<int32_t>(B8);
                    Rhistogram[r] += 1.0;
                    Ghistogram[g] += 1.0;
                    Bhistogram[b] += 1.0;
                }

                sumR += r; sumG += g; sumB += b;
                if (r < minR) minR = r;
                if (r > maxR) maxR = r;
                if (g < minG) minG = g;
                if (g > maxG) maxG = g;
                if (b < minB) minB = b;
                if (b > maxB) maxB = b;
                ++count;
            }
        }

        maxPixel.clear();
        minPixel.clear();
        avePixel.clear();
        if (count > 0) {
            maxPixel.push_back(static_cast<double>(maxR));
            maxPixel.push_back(static_cast<double>(maxG));
            maxPixel.push_back(static_cast<double>(maxB));
            minPixel.push_back(static_cast<double>(minR));
            minPixel.push_back(static_cast<double>(minG));
            minPixel.push_back(static_cast<double>(minB));
            avePixel.push_back(sumR / count);
            avePixel.push_back(sumG / count);
            avePixel.push_back(sumB / count);
        }
        else {
            maxPixel.assign(3, 0.0);
            minPixel.assign(3, 0.0);
            avePixel.assign(3, 0.0);
        }
        return true;
    }

    // 遍历所有像素
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            // 掩码过滤
            if (useMask && mask != nullptr) {
                if ((*mask)[y * w + x] == 0)
                    continue;
            }

            uint8_t Y, U, V;
            if (!getYUV(info, data, x, y, Y, U, V))
                continue;

            int32_t r, g, b;
            if (func == YUVTRANS_Y) {
                r = g = b = static_cast<int32_t>(Y);
                // 更新直方图
                Rhistogram[r] += 1.0;
            }
            else {
                uint8_t R8, G8, B8;
                YUVtoRGB(Y, U, V, R8, G8, B8);
                r = static_cast<int32_t>(R8);
                g = static_cast<int32_t>(G8);
                b = static_cast<int32_t>(B8);
                // 更新直方图
                Rhistogram[r] += 1.0;
                Ghistogram[g] += 1.0;
                Bhistogram[b] += 1.0;
            }

            // 累计统计
            sumR += r;
            sumG += g;
            sumB += b;
            if (r < minR) minR = r;
            if (r > maxR) maxR = r;
            if (g < minG) minG = g;
            if (g > maxG) maxG = g;
            if (b < minB) minB = b;
            if (b > maxB) maxB = b;
            ++count;
        }
    }

    // 计算最大、最小、平均
    maxPixel.clear();
    minPixel.clear();
    avePixel.clear();
    if (count > 0) {
        maxPixel.push_back(static_cast<double>(maxR));
        maxPixel.push_back(static_cast<double>(maxG));
        maxPixel.push_back(static_cast<double>(maxB));
        minPixel.push_back(static_cast<double>(minR));
        minPixel.push_back(static_cast<double>(minG));
        minPixel.push_back(static_cast<double>(minB));
        avePixel.push_back(sumR / count);
        avePixel.push_back(sumG / count);
        avePixel.push_back(sumB / count);
    }
    else {
        // 无有效像素，填充 0
        maxPixel.assign(3, 0.0);
        minPixel.assign(3, 0.0);
        avePixel.assign(3, 0.0);
    }

    return true;
}


bool computeHistogram_Stretch(const ImageShowInfo& info, const uint8_t* data, std::vector<double>& Rhistogram, YUVTransMethod func /*= YUVTRANS_NORMAL*/, StretchType type /*= stretch_None*/) {
    if (!info.isYUV() || data == nullptr) return false;

    int w = info.width;
    int h = info.height;
    int total = w * h;
    uint32_t bitMax = 256;
    // 初始化直方图 (0~255)
    Rhistogram.assign(bitMax, 0.0);
    double* pHis = Rhistogram.data();
    // 获取 CPU 核心数
    static int cpuCores = []() {
        int cores = static_cast<int>(std::thread::hardware_concurrency());
        return cores > 0 ? cores : 4;
        }();
    int totalPixels = w * h;
    // 阈值：每个核心至少处理 20000 像素才值得并行（可调）
    const int threshold = cpuCores * 20000;
    bool useParallel = (totalPixels > threshold);
    if (useParallel) {
#if defined _MSC_VER
        // 使用 PPL
        concurrency::combinable<std::vector<double>> localHistComb(
            [bitMax]() { return std::vector<double>(bitMax, 0.0); });

        concurrency::parallel_for(0, h, [&](int y) {
            auto& localHist = localHistComb.local();
            for (int x = 0; x < w; ++x) {
                uint8_t Y, U, V;
                if (!getYUV(info, data, x, y, Y, U, V)) continue;
                RgbPixel rgb;
                if (func == YUVTRANS_Y) {
                    rgb.r = rgb.g = rgb.b = Y;
                }
                else {
                    uint8_t R8, G8, B8;
                    YUVtoRGB(Y, U, V, R8, G8, B8);
                    rgb.r = R8;
                    rgb.g = G8;
                    rgb.b = B8;
                }
                int idx = CyMediaCalc::RGBT2StretchOneFast(rgb, type, bitMax);
                localHist[idx] += 1.0;
            }
            });

        // 合并所有线程的局部直方图
        localHistComb.combine_each([&](const std::vector<double>& local) {
            for (int i = 0; i < bitMax; ++i) {
                pHis[i] += local[i];
            }
            });

#elif defined _OPENMP
        // 使用 OpenMP
#pragma omp parallel
        {
            std::vector<double> localHist(bitMax, 0.0);
#pragma omp for
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    uint8_t Y, U, V;
                    if (!getYUV(info, data, x, y, Y, U, V))
                        continue;
                    RgbPixel rgb;
                    if (func == YUVTRANS_Y) {
                        rgb.r = rgb.g = rgb.b = Y;
                    }
                    else {
                        uint8_t R8, G8, B8;
                        YUVtoRGB(Y, U, V, R8, G8, B8);
                        rgb.r = R8;
                        rgb.g = G8;
                        rgb.b = B8;
                    }
                    int idx = CyMediaCalc::RGBT2StretchOneFast(rgb, type, bitMax);
                    localHist[idx] += 1.0;
                }
            }
#pragma omp critical
            {
                for (int i = 0; i < bitMax; ++i) {
                    pHis[i] += localHist[i];
                }
            }
        }

#else
        useParallel = false;
#endif
    }
    if (false == useParallel) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint8_t Y, U, V;
                if (!getYUV(info, data, x, y, Y, U, V))
                    continue;
                RgbPixel rgb;
                if (func == YUVTRANS_Y) {
                    rgb.r = rgb.g = rgb.b = Y;
                }
                else {
                    uint8_t R8, G8, B8;
                    YUVtoRGB(Y, U, V, R8, G8, B8);
                    rgb.r = R8;
                    rgb.g = G8;
                    rgb.b = B8;
                }
                int idx = CyMediaCalc::RGBT2StretchOneFast(rgb, type, bitMax);
                pHis[idx] += 1.0;
            }
        }
    }

    return true;
}

//------------------------------------------------------------------------
// YUV→RGB / Y 的行专用内核（F2）
//
// 原实现逐像素调用 getYUV()：每个像素都要 switch 一次格式、算一次 x/2 和行偏移。
// 这里把格式 switch 提到行外，每行只算一次行指针；4:2:2 的宏块与 4:2:0 的 UV
// 行按 2 像素成对处理，U/V 每对只取一次。数值仍走 YUVtoRGB（同样的 double
// 常量与截断），所以输出与旧实现逐字节一致。
//------------------------------------------------------------------------
namespace {
    template<bool SwapUV>
    inline void yuvRowPacked422(const uint8_t* row, int w, uint8_t* out) {
        int x = 0;
        for (; x + 1 < w; x += 2) {
            const uint8_t* p = row + x * 2;
            const uint8_t u = SwapUV ? p[3] : p[1];
            const uint8_t v = SwapUV ? p[1] : p[3];
            uint8_t r = 0, g = 0, b = 0;
            YUVtoRGB(p[0], u, v, r, g, b);
            out[x * 3 + 0] = r; out[x * 3 + 1] = g; out[x * 3 + 2] = b;
            YUVtoRGB(p[2], u, v, r, g, b);
            out[(x + 1) * 3 + 0] = r; out[(x + 1) * 3 + 1] = g; out[(x + 1) * 3 + 2] = b;
        }
        if (x < w) {
            const int macro = (x / 2) * 4;
            const uint8_t u = SwapUV ? row[macro + 3] : row[macro + 1];
            const uint8_t v = SwapUV ? row[macro + 1] : row[macro + 3];
            uint8_t r = 0, g = 0, b = 0;
            YUVtoRGB(row[x * 2], u, v, r, g, b);
            out[x * 3 + 0] = r; out[x * 3 + 1] = g; out[x * 3 + 2] = b;
        }
    }

    inline void yuvGrayRowPacked422(const uint8_t* row, int w, uint8_t* out) {
        for (int x = 0; x < w; ++x) {
            out[x] = row[x * 2];
        }
    }

    /// 4:2:2 平面：U/V 与 Y 同高，每两列共用一个 UV。
    template<bool SwapUV>
    inline void yuvRowPlanar422(const uint8_t* yrow, const uint8_t* urow,
        const uint8_t* vrow, int w, uint8_t* out) {
        const uint8_t* up = SwapUV ? vrow : urow;
        const uint8_t* vp = SwapUV ? urow : vrow;
        int x = 0;
        for (; x + 1 < w; x += 2) {
            const uint8_t u = up[x >> 1];
            const uint8_t v = vp[x >> 1];
            uint8_t r = 0, g = 0, b = 0;
            YUVtoRGB(yrow[x], u, v, r, g, b);
            out[x * 3 + 0] = r; out[x * 3 + 1] = g; out[x * 3 + 2] = b;
            YUVtoRGB(yrow[x + 1], u, v, r, g, b);
            out[(x + 1) * 3 + 0] = r; out[(x + 1) * 3 + 1] = g; out[(x + 1) * 3 + 2] = b;
        }
        if (x < w) {
            const uint8_t u = up[x >> 1];
            const uint8_t v = vp[x >> 1];
            uint8_t r = 0, g = 0, b = 0;
            YUVtoRGB(yrow[x], u, v, r, g, b);
            out[x * 3 + 0] = r; out[x * 3 + 1] = g; out[x * 3 + 2] = b;
        }
    }

    /// 4:2:0 半平面（NV12/NV21）：UV 交错，每两列共用一个 UV 对。
    template<bool SwapUV>
    inline void yuvRowSemiPlanar420(const uint8_t* yrow, const uint8_t* uvrow,
        int w, uint8_t* out) {
        int x = 0;
        for (; x + 1 < w; x += 2) {
            const uint8_t* uv = uvrow + (x >> 1) * 2;
            const uint8_t u = SwapUV ? uv[1] : uv[0];
            const uint8_t v = SwapUV ? uv[0] : uv[1];
            uint8_t r = 0, g = 0, b = 0;
            YUVtoRGB(yrow[x], u, v, r, g, b);
            out[x * 3 + 0] = r; out[x * 3 + 1] = g; out[x * 3 + 2] = b;
            YUVtoRGB(yrow[x + 1], u, v, r, g, b);
            out[(x + 1) * 3 + 0] = r; out[(x + 1) * 3 + 1] = g; out[(x + 1) * 3 + 2] = b;
        }
        if (x < w) {
            const uint8_t* uv = uvrow + (x >> 1) * 2;
            const uint8_t u = SwapUV ? uv[1] : uv[0];
            const uint8_t v = SwapUV ? uv[0] : uv[1];
            uint8_t r = 0, g = 0, b = 0;
            YUVtoRGB(yrow[x], u, v, r, g, b);
            out[x * 3 + 0] = r; out[x * 3 + 1] = g; out[x * 3 + 2] = b;
        }
    }
}

bool YUV2RGBConver(const ImageShowInfo& info, const uint8_t* __restrict data,
    uint8_t* __restrict outdata, YUVTransMethod func) {
    if (!info.isYUV() || data == nullptr || outdata == nullptr)
        return false;

    const int w = info.width;
    const int h = info.height;
    if (w <= 0 || h <= 0) return false;

    const bool gray = (func == YUVTRANS_Y);
    const size_t outStride = static_cast<size_t>(w) * (gray ? 1 : 3);

    auto runRows = [&](auto&& rowFn) {
#if defined _MSC_VER
        concurrency::parallel_for(0, h, [&](int y) {
            rowFn(y, outdata + static_cast<size_t>(y) * outStride);
            });
#elif defined _OPENMP
#pragma omp parallel for
        for (int y = 0; y < h; ++y) {
            rowFn(y, outdata + static_cast<size_t>(y) * outStride);
        }
#else
        for (int y = 0; y < h; ++y) {
            rowFn(y, outdata + static_cast<size_t>(y) * outStride);
        }
#endif
    };

    const size_t ySize = static_cast<size_t>(w) * h;
    const int uvW = w / 2;

    switch (info.format) {
    case FOURCC_YUY2:
        runRows([&](int y, uint8_t* out) {
            const uint8_t* row = data + static_cast<size_t>(y) * w * 2;
            if (gray) yuvGrayRowPacked422(row, w, out);
            else yuvRowPacked422<false>(row, w, out);
            });
        return true;
    case FOURCC_YVYU:
        runRows([&](int y, uint8_t* out) {
            const uint8_t* row = data + static_cast<size_t>(y) * w * 2;
            if (gray) yuvGrayRowPacked422(row, w, out);
            else yuvRowPacked422<true>(row, w, out);
            });
        return true;
    case FOURCC_I422: {
        const uint8_t* uplane = data + ySize;
        const uint8_t* vplane = uplane + static_cast<size_t>(uvW) * h;
        runRows([&](int y, uint8_t* out) {
            const uint8_t* yrow = data + static_cast<size_t>(y) * w;
            if (gray) std::memcpy(out, yrow, static_cast<size_t>(w));
            else yuvRowPlanar422<false>(yrow, uplane + static_cast<size_t>(y) * uvW,
                vplane + static_cast<size_t>(y) * uvW, w, out);
            });
        return true;
    }
    case FOURCC_YV16: {
        const uint8_t* vplane = data + ySize;
        const uint8_t* uplane = vplane + static_cast<size_t>(uvW) * h;
        runRows([&](int y, uint8_t* out) {
            const uint8_t* yrow = data + static_cast<size_t>(y) * w;
            if (gray) std::memcpy(out, yrow, static_cast<size_t>(w));
            else yuvRowPlanar422<true>(yrow, uplane + static_cast<size_t>(y) * uvW,
                vplane + static_cast<size_t>(y) * uvW, w, out);
            });
        return true;
    }
    case FOURCC_I420: {
        const uint8_t* uplane = data + ySize;
        const uint8_t* vplane = uplane + static_cast<size_t>(uvW) * (h / 2);
        runRows([&](int y, uint8_t* out) {
            const uint8_t* yrow = data + static_cast<size_t>(y) * w;
            if (gray) std::memcpy(out, yrow, static_cast<size_t>(w));
            else {
                const size_t uvRow = static_cast<size_t>(y >> 1) * uvW;
                yuvRowPlanar422<false>(yrow, uplane + uvRow, vplane + uvRow, w, out);
            }
            });
        return true;
    }
    case FOURCC_YV12: {
        const uint8_t* vplane = data + ySize;
        const uint8_t* uplane = vplane + static_cast<size_t>(uvW) * (h / 2);
        runRows([&](int y, uint8_t* out) {
            const uint8_t* yrow = data + static_cast<size_t>(y) * w;
            if (gray) std::memcpy(out, yrow, static_cast<size_t>(w));
            else {
                const size_t uvRow = static_cast<size_t>(y >> 1) * uvW;
                yuvRowPlanar422<true>(yrow, uplane + uvRow, vplane + uvRow, w, out);
            }
            });
        return true;
    }
    case FOURCC_NV12: {
        const uint8_t* uvplane = data + ySize;
        runRows([&](int y, uint8_t* out) {
            const uint8_t* yrow = data + static_cast<size_t>(y) * w;
            if (gray) std::memcpy(out, yrow, static_cast<size_t>(w));
            else yuvRowSemiPlanar420<false>(yrow,
                uvplane + static_cast<size_t>(y >> 1) * w, w, out);
            });
        return true;
    }
    case FOURCC_NV21: {
        const uint8_t* uvplane = data + ySize;
        runRows([&](int y, uint8_t* out) {
            const uint8_t* yrow = data + static_cast<size_t>(y) * w;
            if (gray) std::memcpy(out, yrow, static_cast<size_t>(w));
            else yuvRowSemiPlanar420<true>(yrow,
                uvplane + static_cast<size_t>(y >> 1) * w, w, out);
            });
        return true;
    }
    default:
        return false;
    }
}

} // namespace CyMediaCalc_YUV