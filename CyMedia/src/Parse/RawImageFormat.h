/**
 * @file RawImageFormat.h
 * @brief `.raw` 图像文件的版本化文件头与解析辅助。
 * @ingroup Parse
 *
 * @details
 *  历史实现把 `ImageShowInfo` 的内存镜像直接写进文件（packed 21 字节），
 *  一旦结构体布局（填充、位深、长度类型）变化，旧文件就读不了，也没有
 *  任何校验。这里改成显式文件头：
 *
 *  - v2（当前写出版本）：`magic + version + headerSize + 固定宽度字段`，
 *    little-endian，40 字节；字段逐个按值写，不依赖内存对齐；
 *  - v1（兼容读取）：旧的 21 字节 packed `ImageShowInfo` 镜像，只读不写。
 *
 *  解析时先读前 4 字节判断 magic：`CYRW` 走 v2，否则按 v1 映射。
 */
#pragma once

#include "../common/ImageTypes.h"

#include <cstdint>
#include <cstring>

namespace CyMedia {
    namespace RawImageFormat {
        /// 'CYRW'（小端）。
        constexpr uint32_t kMagic = 0x57525943u;
        constexpr uint16_t kVersion = 2;
        constexpr size_t kHeaderSize = 40;
        /// 旧格式头长度：packed ImageShowInfo（width4 + height4 + bit1 + format4 + special4 + length4）。
        constexpr size_t kLegacyHeaderSize = 21;

#pragma pack(push, 1)
        /// v2 磁盘头。字段顺序与宽度固定，新增字段只能放进 reserved 或提升版本号。
        struct HeaderV2 {
            uint32_t magic;        ///< `CYRW`
            uint16_t version;      ///< 2
            uint16_t headerSize;   ///< sizeof(HeaderV2)
            uint32_t width;
            uint32_t height;
            uint8_t bit;           ///< 1~31
            uint16_t format;       ///< ePixType
            uint8_t special;       ///< ePixelValueType
            uint8_t reserved0;     ///< 对齐用，写 0
            uint32_t stride;       ///< 每行字节数；0 表示紧凑排列
            uint64_t length;       ///< 像素数据总字节数
            uint8_t reserved[7];   ///< 预留，写 0
        };

        /// v1 旧头：就是 packed 的 ImageShowInfo 镜像，只用于读取。
        struct HeaderV1 {
            int32_t width;
            int32_t height;
            int8_t bit;
            int32_t format;
            int32_t special;
            uint32_t length;
        };
#pragma pack(pop)

        static_assert(sizeof(HeaderV2) == kHeaderSize, "RAW v2 header layout changed");
        static_assert(sizeof(HeaderV1) == kLegacyHeaderSize, "RAW v1 header layout changed");

        /// 由运行时描述生成 v2 头。
        inline HeaderV2 makeHeader(const ImageShowInfo& info) {
            HeaderV2 h{};
            h.magic = kMagic;
            h.version = kVersion;
            h.headerSize = static_cast<uint16_t>(kHeaderSize);
            h.width = static_cast<uint32_t>(info.width);
            h.height = static_cast<uint32_t>(info.height);
            h.bit = info.bit;
            h.format = static_cast<uint16_t>(info.format);
            h.special = static_cast<uint8_t>(info.special_pixel);
            h.stride = info.stride;
            h.length = info.length;
            return h;
        }

        /// 把 v2 头序列化成字节（按 packed 布局，little-endian）。
        inline void serializeHeader(const ImageShowInfo& info, uint8_t* out, size_t outSize) {
            if (!out || outSize < kHeaderSize) return;
            const HeaderV2 h = makeHeader(info);
            std::memcpy(out, &h, sizeof(h));
        }

        /**
         * @brief 解析文件头（v2 优先，回退 v1）。
         * @param buf        文件起始字节（至少 4 字节）。
         * @param size       可读字节数。
         * @param info       [out] 解析出的图像描述。
         * @param dataOffset [out] 像素数据起始偏移。
         * @param version    [out] 识别到的格式版本（1 或 2）。
         * @return 解析成功返回 true；magic 匹配但版本/尺寸非法、或缓冲区不足返回 false。
         */
        inline bool parseHeader(const uint8_t* buf, size_t size, ImageShowInfo& info,
            uint64_t& dataOffset, int& version) {
            if (!buf || size < 4) return false;

            uint32_t magic = 0;
            std::memcpy(&magic, buf, 4);
            if (magic == kMagic) {
                if (size < kHeaderSize) return false;
                HeaderV2 h{};
                std::memcpy(&h, buf, sizeof(h));
                if (h.version != kVersion || h.headerSize != kHeaderSize) return false;
                if (h.width == 0 || h.height == 0 || h.bit == 0 || h.bit > 31 || h.length == 0) return false;
                if (h.format > static_cast<uint16_t>(MJPG)) return false;

                info.width = static_cast<int32_t>(h.width);
                info.height = static_cast<int32_t>(h.height);
                info.bit = h.bit;
                info.format = static_cast<ePixType>(h.format);
                info.special_pixel = static_cast<ePixelValueType>(h.special);
                info.stride = h.stride;
                info.length = h.length;
                dataOffset = kHeaderSize;
                version = kVersion;
                return true;
            }

            // 旧格式：packed ImageShowInfo 镜像
            if (size < kLegacyHeaderSize) return false;
            HeaderV1 h{};
            std::memcpy(&h, buf, sizeof(h));
            if (h.width <= 0 || h.height <= 0 || h.bit <= 0 || h.bit > 31 || h.length == 0) return false;

            info.width = h.width;
            info.height = h.height;
            info.bit = static_cast<uint8_t>(h.bit);
            info.format = static_cast<ePixType>(h.format);
            info.special_pixel = static_cast<ePixelValueType>(h.special);
            info.stride = 0;
            info.length = h.length;
            dataOffset = kLegacyHeaderSize;
            version = 1;
            return true;
        }

        /// 快速判断缓冲区是否以 v2 magic 开头。
        inline bool hasMagic(const uint8_t* buf, size_t size) {
            if (!buf || size < 4) return false;
            uint32_t magic = 0;
            std::memcpy(&magic, buf, 4);
            return magic == kMagic;
        }
    }
}
