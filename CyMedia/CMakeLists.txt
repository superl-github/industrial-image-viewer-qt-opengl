# =============================================================================
# CyMedia library
# =============================================================================

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(CYMEDIA_ARCH "x64")
else()
    set(CYMEDIA_ARCH "Win32")
endif()

set(CYMEDIA_FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/ffmpeg")
set(CYMEDIA_FFMPEG_INCLUDE_DIR "${CYMEDIA_FFMPEG_ROOT}/include/${CYMEDIA_ARCH}")
set(CYMEDIA_FFMPEG_LIB_DIR "${CYMEDIA_FFMPEG_ROOT}/Lib/${CYMEDIA_ARCH}")
set(CYMEDIA_FFMPEG_BIN_DIR "${CYMEDIA_FFMPEG_ROOT}/Bin/${CYMEDIA_ARCH}")

if(CYMEDIA_ENABLE_MEDIAIO)
    if(NOT EXISTS "${CYMEDIA_FFMPEG_INCLUDE_DIR}")
        message(FATAL_ERROR "FFmpeg include directory not found: ${CYMEDIA_FFMPEG_INCLUDE_DIR}")
    endif()
    if(NOT EXISTS "${CYMEDIA_FFMPEG_LIB_DIR}")
        message(FATAL_ERROR "FFmpeg library directory not found: ${CYMEDIA_FFMPEG_LIB_DIR}")
    endif()
    # Make the runtime path available to the demo target.
    set(CYMEDIA_FFMPEG_BIN_DIR "${CYMEDIA_FFMPEG_BIN_DIR}" PARENT_SCOPE)
endif()

# 共享库导出符号；静态库/源码集成时所有 CYMEDIA_LIB 展开为空。
if(CYMEDIA_BUILD_SHARED)
    set(CYMEDIA_LIBRARY_TYPE SHARED)
    set(CYMEDIA_LIB_DEFINITIONS CYMEDIA_EXPORT)
else()
    set(CYMEDIA_LIBRARY_TYPE STATIC)
    set(CYMEDIA_LIB_DEFINITIONS CYMEDIA_STATIC)
endif()

# ---------------------------------------------------------------------------
# Sources（按 E6 拆分为 Render / Widgets / MediaIO / App 四组）
# ---------------------------------------------------------------------------
# 渲染 + 标注 + 计算：不含 FFmpeg、不依赖 Parse 与 Widgets。
set(CYMEDIA_RENDER_SOURCES
    src/Calculate/CalcBayer.cpp
    src/Calculate/CalcColor.cpp
    src/Calculate/CalcMono.cpp
    src/Calculate/CalcRgb.cpp
    src/Calculate/CalcYUV.cpp
    src/Calculate/Calculate.cpp
    src/Calculate/StbImageImpl.cpp

    src/View/Annotation/BaseItem.cpp
    src/View/Annotation/DrawItem.cpp
    src/View/Annotation/DrawItemTool.cpp
    src/View/Annotation/Item_Ellipse.cpp
    src/View/Annotation/Item_Line.cpp
    src/View/Annotation/Item_Point.cpp
    src/View/Annotation/Item_Polygon.cpp
    src/View/Annotation/Item_Rect.cpp
    src/View/Annotation/ItemFactory.cpp
    src/View/Annotation/ItemManager.cpp

    src/View/Render/CyDMediaDisScen.cpp
    src/View/Render/CyMediaDisView.cpp
    src/View/Render/CyMediaDisViewBckDraw.cpp
    src/View/Render/CyMediaDisViewThumbnail.cpp
)

# 辅助控件：只依赖 Render（灰度测量要用 Calculate + 标注 pathToSpans）。
set(CYMEDIA_WIDGET_SOURCES
    src/View/Widgets/GrayStretch.cpp
    src/View/Widgets/GrayMeasurement.cpp
    src/View/Widgets/CyHistogramView.cpp
    src/View/Widgets/CyCellStepper.cpp
)

# 媒体 I/O：Parse/* + FFmpeg。
set(CYMEDIA_MEDIAIO_SOURCES
    src/Parse/FileFunc.cpp
    src/Parse/ImageParse.cpp
    src/Parse/VideoParse.cpp
    src/Parse/VideoParseBase.cpp
    src/Parse/VideoParseFfmpeg.cpp
    src/Parse/VideoParseRaw.cpp
)

# 兼容层：门面 / 会话 / 管线 / 对话框 / 剩余控件，最终打包成 CyMedia.dll。
set(CYMEDIA_APP_SOURCES
    src/common/CyMediaLog.cpp
    src/common/CyMediaI18n.cpp
    src/common/ResourceInit.cpp

    src/View/Display.cpp
    src/View/Dialogs/RawInfoDialog.cpp
    src/View/Dialogs/LicenseW.cpp
    src/View/Dialogs/recordindicatordialog.cpp
    src/View/Pipeline/ImagePipeline.cpp
    src/View/Pipeline/ImageProcessor.cpp
    src/View/Session/CyMediaDisSession.cpp
    src/View/Ui/DisplayToolBar.cpp
    src/View/Ui/ImageShowWindow.cpp
    src/View/Widgets/ledindicator.cpp
    src/View/Widgets/cycustomwidget.cpp
)

set(CYMEDIA_SOURCES
    ${CYMEDIA_RENDER_SOURCES}
    ${CYMEDIA_WIDGET_SOURCES}
    ${CYMEDIA_MEDIAIO_SOURCES}
    ${CYMEDIA_APP_SOURCES}
)

set(CYMEDIA_HEADERS
    3rdparty/stb_image/stb_image.h
    3rdparty/stb_image/stb_image_write.h

    src/Calculate/CalcBayer.h
    src/Calculate/CalcColor.h
    src/Calculate/CalcMono.h
    src/Calculate/CalcRgb.h
    src/Calculate/CalcYUV.h
    src/Calculate/Calculate.h

    src/Parse/FileFunc.h
    src/Parse/ImageParse.h
    src/Parse/RawImageFormat.h
    src/Parse/VideoFormatRegistry.h
    src/Parse/VideoParse.h
    src/Parse/VideoParseBase.h
    src/Parse/VideoParseFfmpeg.h
    src/Parse/VideoParseRaw.h

    src/common/CyMediaBaseDef.h
    src/common/CyMediaI18n.h
    src/common/Export.h
    src/common/Version.h
    src/common/Language.h
    src/common/Log.h
    src/common/ImageTypes.h
    src/common/ParseTypes.h
    src/common/CyMediaLog.h
    src/common/ResourceInit.h

    src/I18n/CyMedia_en_US.ts
    src/I18n/CyMedia_zh_CN.ts

    src/View/Display.h
    src/View/DisplayTypes.h
    src/View/Annotation/BaseItem.h
    src/View/Annotation/DrawItem.h
    src/View/Annotation/IItemProvider.h
    src/View/Annotation/DrawItemTool.h
    src/View/Annotation/ItemFactory.h
    src/View/Annotation/ItemManager.h
    src/View/Annotation/Item_Ellipse.h
    src/View/Annotation/Item_Line.h
    src/View/Annotation/Item_Point.h
    src/View/Annotation/Item_Polygon.h
    src/View/Annotation/Item_Rect.h
    src/View/Dialogs/RawInfoDialog.h
    src/View/Dialogs/LicenseW.h
    src/View/Dialogs/recordindicatordialog.h
    src/View/Pipeline/ImagePipeline.h
    src/View/Pipeline/ImageProcessor.h
    src/View/Render/CyDMediaDisScen.h
    src/View/Render/CyMediaDisView.h
    src/View/Render/CyMediaDisViewBckDraw.h
    src/View/Render/CyMediaDisViewThumbnail.h
    src/View/Session/CyMediaDisSession.h
    src/View/Ui/DisplayToolBar.h
    src/View/Ui/ImageShowWindow.h
    src/View/Widgets/GrayStretch.h
    src/View/Widgets/GrayMeasurement.h
    src/View/Widgets/CyHistogramView.h
    src/View/Widgets/CyCellStepper.h
    src/View/Widgets/ledindicator.h
    src/View/Widgets/cycustomwidget.h
)

# ---------------------------------------------------------------------------
# E6 target 拆分：Render / Widgets / MediaIO 三个对象库分别编译。
# 最终仍由兼容的 CyMedia.dll 汇总导出，保持既有 ABI、导出符号与安装不变；
# 依赖方向：Render 不碰 FFmpeg / Parse / Widgets，MediaIO 只依赖 Render。
# ---------------------------------------------------------------------------
add_library(CyMediaRender OBJECT ${CYMEDIA_RENDER_SOURCES})
add_library(CyMediaWidgets OBJECT ${CYMEDIA_WIDGET_SOURCES})

set(CYMEDIA_OBJECT_TARGETS CyMediaRender CyMediaWidgets)
if(CYMEDIA_ENABLE_MEDIAIO)
    add_library(CyMediaMediaIO OBJECT ${CYMEDIA_MEDIAIO_SOURCES})
    list(APPEND CYMEDIA_OBJECT_TARGETS CyMediaMediaIO)
endif()

foreach(_cy_tgt IN LISTS CYMEDIA_OBJECT_TARGETS)
    target_include_directories(${_cy_tgt} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/common
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/stb_image
    )
    target_compile_definitions(${_cy_tgt} PRIVATE
        ${CYMEDIA_LIB_DEFINITIONS}
        QT_NO_PRINTER
    )
    if(MSVC)
        target_compile_options(${_cy_tgt} PRIVATE /utf-8 /MP)
    endif()
endforeach()

if(CYMEDIA_ENABLE_MEDIAIO)
    target_include_directories(CyMediaMediaIO PRIVATE ${CYMEDIA_FFMPEG_INCLUDE_DIR})
endif()
target_link_libraries(CyMediaRender PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets Qt5::OpenGL)
target_link_libraries(CyMediaWidgets PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets)
if(CYMEDIA_ENABLE_MEDIAIO)
    target_link_libraries(CyMediaMediaIO PRIVATE Qt5::Core)
endif()

set(CYMEDIA_LINK_OBJECTS
    $<TARGET_OBJECTS:CyMediaRender>
    $<TARGET_OBJECTS:CyMediaWidgets>
)
if(CYMEDIA_ENABLE_MEDIAIO)
    list(APPEND CYMEDIA_LINK_OBJECTS $<TARGET_OBJECTS:CyMediaMediaIO>)
endif()

add_library(CyMedia ${CYMEDIA_LIBRARY_TYPE}
    ${CYMEDIA_APP_SOURCES}
    CyMedia.qrc
    ${CYMEDIA_LINK_OBJECTS}
)

# ---------------------------------------------------------------------------
# Includes / definitions
# ---------------------------------------------------------------------------
target_include_directories(CyMedia
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/common>
        $<INSTALL_INTERFACE:include>
        $<INSTALL_INTERFACE:include/common>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/stb_image
)
if(CYMEDIA_ENABLE_MEDIAIO)
    target_include_directories(CyMedia PRIVATE ${CYMEDIA_FFMPEG_INCLUDE_DIR})
endif()

target_compile_definitions(CyMedia PRIVATE QT_NO_PRINTER)
if(CYMEDIA_BUILD_SHARED)
    target_compile_definitions(CyMedia PRIVATE CYMEDIA_EXPORT)
else()
    # 静态库：消费者包含公共头时不能看到 dllimport。
    target_compile_definitions(CyMedia PUBLIC CYMEDIA_STATIC)
endif()

if(MSVC)
    # 公共头里有 UTF-8 中文注释；/utf-8 作为 INTERFACE 选项传给消费者，
    # 否则中文 Windows 代码页（936）下会把注释解析坏。
    target_compile_options(CyMedia PUBLIC /utf-8)
    target_compile_options(CyMedia PRIVATE /MP)
endif()

# ---------------------------------------------------------------------------
# Qt / FFmpeg
# ---------------------------------------------------------------------------
target_link_libraries(CyMedia
    PUBLIC
        Qt5::Core
        Qt5::Gui
        Qt5::Widgets
        Qt5::OpenGL
)

if(CYMEDIA_ENABLE_MEDIAIO)
    if(CYMEDIA_ARCH STREQUAL "Win32")
        set(CYMEDIA_FFMPEG_LIBS
            avcodec-63
            avdevice-63
            avfilter-12
            avformat-63
            avutil-61
            swresample-7
            swscale-10
        )
    else()
        set(CYMEDIA_FFMPEG_LIBS
            avcodec
            avdevice
            avfilter
            avformat
            avutil
            swresample
            swscale
        )
    endif()

    set(CYMEDIA_FFMPEG_LINK_LIBS)
    foreach(_ffmpeg_name IN LISTS CYMEDIA_FFMPEG_LIBS)
        string(REPLACE "-" "_" _ffmpeg_var "${_ffmpeg_name}")
        find_library(FFMPEG_${_ffmpeg_var}_LIBRARY
            NAMES ${_ffmpeg_name}
            PATHS "${CYMEDIA_FFMPEG_LIB_DIR}"
            NO_DEFAULT_PATH
        )
        if(NOT FFMPEG_${_ffmpeg_var}_LIBRARY)
            message(FATAL_ERROR
                "FFmpeg library '${_ffmpeg_name}' not found in ${CYMEDIA_FFMPEG_LIB_DIR}")
        endif()
        list(APPEND CYMEDIA_FFMPEG_LINK_LIBS ${FFMPEG_${_ffmpeg_var}_LIBRARY})
    endforeach()

    target_link_libraries(CyMedia PRIVATE ${CYMEDIA_FFMPEG_LINK_LIBS})
endif()

# ---------------------------------------------------------------------------
# Installation (headers + binary)
# ---------------------------------------------------------------------------
include(GNUInstallDirs)

install(TARGETS CyMedia
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

# Keep the flat umbrella header available; module headers use common/*.h.
install(FILES src/common/CyMediaBaseDef.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(DIRECTORY src/common/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/common
    FILES_MATCHING PATTERN "*.h"
)
install(DIRECTORY src/View/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View
    FILES_MATCHING
        PATTERN "Display.h"
        PATTERN "DisplayTypes.h"
        PATTERN "CyMediaDisSession.h"
        PATTERN "CyHistogramView.h"
        PATTERN "IItemProvider.h"
        PATTERN "ImagePipeline.h"
        PATTERN "README.md"
)
if(CYMEDIA_ENABLE_MEDIAIO)
    install(FILES
        src/Parse/ImageParse.h
        src/Parse/VideoParse.h
        src/Parse/VideoParseBase.h
        src/Parse/FileFunc.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/Parse
    )
endif()
install(DIRECTORY src/Calculate/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/Calculate
    FILES_MATCHING PATTERN "*.h"
)

# Runtime data required by the parser / color map renderer.
if(CYMEDIA_ENABLE_MEDIAIO)
    install(DIRECTORY "${CYMEDIA_FFMPEG_BIN_DIR}/"
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        FILES_MATCHING PATTERN "*.dll"
    )
endif()
install(DIRECTORY resources/colorMap_ALL/
    DESTINATION ${CMAKE_INSTALL_BINDIR}/colorMap
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    install(FILES README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
endif()
