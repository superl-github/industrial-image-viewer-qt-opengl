#include "FileFunc.h"
#include "RawImageFormat.h"

#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace CyMedia {
    FileFunc::FileFunc(QObject* parent /*= nullptr*/) 
    : QObject(parent){

    }

    QString FileFunc::fileTypeStr(CyMedia::ImageSuffix type) {
        switch (type) {
        case ImageSuffix::RAW: return "raw";
        case ImageSuffix::BMP: return "bmp";
        case ImageSuffix::TIFF: return "tiff";
        }
        return "Undefined";
    }


    CyMedia::ImageSuffix FileFunc::getTypeByPath(QString& filepath) {
        QFileInfo fileInfo(filepath);
        QString suffix = fileInfo.suffix().toLower();
        if (suffix == "raw") {
            return ImageSuffix::RAW;
        }
        else if (suffix == "bmp") {
            return ImageSuffix::BMP;
        }
        else if (suffix == "tiff" || suffix == "tif") {
            return ImageSuffix::TIFF;
        }

        return ImageSuffix::INVALID;
    }


    int FileFunc::openImage(QString filePath, CyMedia::ImageSuffix fileType, CyMedia::ImageShowInfo& info, std::vector<uint8_t>& data) {
        QFile tFile(filePath);
        if (false == tFile.exists()) return 1;
        switch (fileType) {
            case ImageSuffix::RAW: {
                if (false == tFile.open(QIODevice::ReadOnly)) {
                    return 1;
                }
                const uint64_t fileSize = static_cast<uint64_t>(tFile.size());
                //读取头：先读 v2 头长度，按 magic 判定 v2 / v1
                uint8_t head[RawImageFormat::kHeaderSize]{};
                const size_t headWant = static_cast<size_t>(
                    std::min<uint64_t>(fileSize, sizeof(head)));
                const QByteArray headCode = tFile.read(static_cast<qint64>(headWant));
                if (static_cast<size_t>(headCode.size()) != headWant) {
                    tFile.close();
                    return 1;
                }

                ImageShowInfo parsed;
                uint64_t dataOffset = 0;
                int version = 0;
                if (false == RawImageFormat::parseHeader(
                    reinterpret_cast<const uint8_t*>(headCode.constData()),
                    static_cast<size_t>(headCode.size()), parsed, dataOffset, version)) {
                    tFile.close();
                    return 3;
                }
                if (fileSize != dataOffset + parsed.length) {
                    tFile.close();
                    return 3;
                }
                if (parsed.length > static_cast<uint64_t>(SIZE_MAX)) {
                    tFile.close();
                    return 2;
                }
                if (false == tFile.seek(static_cast<qint64>(dataOffset))) {
                    tFile.close();
                    return 1;
                }
                const QByteArray imgCode = tFile.readAll();
                tFile.close();
                if (static_cast<uint64_t>(imgCode.size()) != parsed.length) {
                    return 1;
                }
                data.resize(static_cast<size_t>(parsed.length));
                std::memcpy(data.data(), imgCode.constData(), static_cast<size_t>(parsed.length));
                info = parsed;
                return 0;
            }break;

            case ImageSuffix::BMP: {
                return 2;
            }break;

            case ImageSuffix::TIFF: {
                return 2;
            }break;

            case ImageSuffix::PNG: {
                return 2;
            }break;

            case ImageSuffix::JPEG: {
                return 2;
            }break;
        }

        return 2;
    }


    int FileFunc::openImage_NotHeaderRaw(QString filePath, int dataOffset, CyMedia::ImageShowInfo& info, std::vector<uint8_t>& data) {
        QFile rawFile(filePath);
        if (false == rawFile.exists()) return 1;
        const uint64_t fileSize = static_cast<uint64_t>(rawFile.size());
        if (fileSize < static_cast<uint64_t>(dataOffset) + info.length) return 1;
        if (false == rawFile.open(QIODevice::ReadOnly)) return 1;
        if (false == rawFile.seek(static_cast<qint64>(dataOffset))) {
            rawFile.close();
            return 1;
        }
        const QByteArray imgCode = rawFile.read(static_cast<qint64>(info.length));
        rawFile.close();
        if (static_cast<uint64_t>(imgCode.size()) != info.length) return 1;
        data.resize(static_cast<size_t>(info.length));
        std::memcpy(data.data(), imgCode.constData(), static_cast<size_t>(info.length));
        return 0;
    }


    int FileFunc::saveImageToFile(QString filePath, const CyMedia::ImageShowInfo& info, const uint8_t* data, bool addRawHeader) {
        auto fileType = getTypeByPath(filePath);
        switch (fileType) {
            case ImageSuffix::RAW: {
                QFile tFile(filePath);
                if (false == tFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 1;
                if (addRawHeader) {
                    uint8_t head[RawImageFormat::kHeaderSize]{};
                    RawImageFormat::serializeHeader(info, head, sizeof(head));
                    if (tFile.write(reinterpret_cast<const char*>(head),
                        static_cast<qint64>(sizeof(head))) != static_cast<qint64>(sizeof(head))) {
                        tFile.close();
                        return 1;
                    }
                }
                if (info.length > 0) {
                    if (tFile.write(reinterpret_cast<const char*>(data),
                        static_cast<qint64>(info.length)) != static_cast<qint64>(info.length)) {
                        tFile.close();
                        return 1;
                    }
                }
                return tFile.flush() ? 0 : 1;
            }break;

            case ImageSuffix::BMP: {
                return 3;
            }break;

            case ImageSuffix::TIFF: {
                return 3;
            }break;

            case ImageSuffix::PNG: {
                return 3;
            }break;

            case ImageSuffix::JPEG: {
                return 3;
            }break;
        }
        return 3;
    }

};
