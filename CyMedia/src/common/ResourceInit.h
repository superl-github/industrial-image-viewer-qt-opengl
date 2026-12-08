/**
 * @file ResourceInit.h
 * @brief 显式注册 CyMedia 的 Qt 资源（GLSL 着色器、图标、翻译）。
 * @ingroup Common
 *
 * @details
 *  动态库由 Qt 在加载时自动注册资源；静态库/源码集成时，链接器可能因为
 *  没有符号引用而丢弃 qrc 生成的目标文件，导致 `:/resources/glslSource/...`
 *  全部找不到。库内部的门面与会话构造时会调用 `ensureResources()`，
 *  把该目标文件拉进最终二进制。
 */
#pragma once

#include "./Export.h"

namespace CyMedia {
    /// 幂等：确保 CyMedia.qrc 中的资源已注册。
    void CYMEDIA_LIB ensureResources();
}
