# =============================================================================
# CyMedia 2.0 —— 四个静态模块 + header-only 公共定义
#
#   CyMediaCommon  (INTERFACE)  公共头、导出宏、include 根
#   CyMediaCalc    (STATIC)     计算：色彩转换 / 直方图 / 去马赛克
#   CyMediaImage   (STATIC)     图像：BMP/JPG/RAW 读写
#   CyMediaVideo   (STATIC)     视频：FFmpeg / RAW 视频
#   CyMediaView    (STATIC)     渲染窗口：标注 / 渲染 / 面板 / 会话 / 门面
#
# 依赖方向：
#   Calc  -> Common
#   Image -> Common, Calc
#   Video -> Common, FFmpeg
#   View  -> Common, Calc, Qt/OpenGL
#   Demo  -> Calc + Image + Video + View
# =============================================================================

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(CYMEDIA_ARCH "x64")
else()
    set(CYMEDIA_ARCH "Win32")
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

set(CYMEDIA_FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/ffmpeg")
set(CYMEDIA_FFMPEG_INCLUDE_DIR "${CYMEDIA_FFMPEG_ROOT}/include/${CYMEDIA_ARCH}")
set(CYMEDIA_FFMPEG_LIB_DIR "${CYMEDIA_FFMPEG_ROOT}/Lib/${CYMEDIA_ARCH}")
set(CYMEDIA_FFMPEG_BIN_DIR "${CYMEDIA_FFMPEG_ROOT}/Bin/${CYMEDIA_ARCH}")

if(CYMEDIA_BUILD_VIDEO)
    if(NOT EXISTS "${CYMEDIA_FFMPEG_INCLUDE_DIR}")
        message(FATAL_ERROR "FFmpeg include directory not found: ${CYMEDIA_FFMPEG_INCLUDE_DIR}")
    endif()
    if(NOT EXISTS "${CYMEDIA_FFMPEG_LIB_DIR}")
        message(FATAL_ERROR "FFmpeg library directory not found: ${CYMEDIA_FFMPEG_LIB_DIR}")
    endif()
    set(CYMEDIA_FFMPEG_BIN_DIR "${CYMEDIA_FFMPEG_BIN_DIR}" PARENT_SCOPE)
endif()

# ---------------------------------------------------------------------------
# Common：header-only。所有模块和消费者都通过它拿到 include 根与 CYMEDIA_STATIC。
# ---------------------------------------------------------------------------
add_library(CyMediaCommon INTERFACE)
target_include_directories(CyMediaCommon INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include>
)
target_compile_definitions(CyMediaCommon INTERFACE CYMEDIA_STATIC)
if(MSVC)
    # 公共头是 UTF-8；作为 INTERFACE 选项传给所有使用方。
    target_compile_options(CyMediaCommon INTERFACE /utf-8 /FS)
endif()

# ---------------------------------------------------------------------------
# 计算
# ---------------------------------------------------------------------------
set(CYMEDIA_CALC_HEADERS
    Calc/Calculate/CalcBayer.h
    Calc/Calculate/CalcColor.h
    Calc/Calculate/CalcMono.h
    Calc/Calculate/CalcRgb.h
    Calc/Calculate/CalcYUV.h
    Calc/Calculate/Calculate.h
)
set(CYMEDIA_CALC_SOURCES
    Calc/Calculate/CalcBayer.cpp
    Calc/Calculate/CalcColor.cpp
    Calc/Calculate/CalcMono.cpp
    Calc/Calculate/CalcRgb.cpp
    Calc/Calculate/CalcYUV.cpp
    Calc/Calculate/Calculate.cpp
    Calc/Calculate/StbImageImpl.cpp
)
add_library(CyMediaCalc STATIC ${CYMEDIA_CALC_SOURCES} ${CYMEDIA_CALC_HEADERS})
target_include_directories(CyMediaCalc
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Calc>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/stb_image
)
target_link_libraries(CyMediaCalc PUBLIC CyMediaCommon)

# ---------------------------------------------------------------------------
# 图像（可选；不依赖 FFmpeg）
# ---------------------------------------------------------------------------
if(CYMEDIA_BUILD_IMAGE)
    set(CYMEDIA_IMAGE_HEADERS
        Image/Parse/FileFunc.h
        Image/Parse/ImageParse.h
        Image/Parse/RawImageFormat.h
    )
    set(CYMEDIA_IMAGE_SOURCES
        Image/Parse/FileFunc.cpp
        Image/Parse/ImageParse.cpp
    )
    add_library(CyMediaImage STATIC ${CYMEDIA_IMAGE_SOURCES} ${CYMEDIA_IMAGE_HEADERS})
    target_include_directories(CyMediaImage
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Image>
            $<INSTALL_INTERFACE:include>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/stb_image
    )
    target_link_libraries(CyMediaImage PUBLIC CyMediaCommon CyMediaCalc Qt5::Core)
endif()

# ---------------------------------------------------------------------------
# 视频（可选；只有它需要 FFmpeg）
# ---------------------------------------------------------------------------
if(CYMEDIA_BUILD_VIDEO)
    set(CYMEDIA_VIDEO_HEADERS
        Video/Parse/VideoFormatRegistry.h
        Video/Parse/VideoParse.h
        Video/Parse/VideoParseBase.h
        Video/Parse/VideoParseFfmpeg.h
        Video/Parse/VideoParseRaw.h
    )
    set(CYMEDIA_VIDEO_SOURCES
        Video/Parse/VideoParse.cpp
        Video/Parse/VideoParseBase.cpp
        Video/Parse/VideoParseFfmpeg.cpp
        Video/Parse/VideoParseRaw.cpp
    )
    add_library(CyMediaVideo STATIC ${CYMEDIA_VIDEO_SOURCES} ${CYMEDIA_VIDEO_HEADERS})
    target_include_directories(CyMediaVideo
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Video>
            $<BUILD_INTERFACE:${CYMEDIA_FFMPEG_INCLUDE_DIR}>
            $<INSTALL_INTERFACE:include>
    )
    target_link_libraries(CyMediaVideo PUBLIC CyMediaCommon Qt5::Core)

    if(CYMEDIA_ARCH STREQUAL "Win32")
        set(CYMEDIA_FFMPEG_LIBS
            avcodec-63 avdevice-63 avfilter-12 avformat-63 avutil-61 swresample-7 swscale-10)
    else()
        set(CYMEDIA_FFMPEG_LIBS
            avcodec avdevice avfilter avformat avutil swresample swscale)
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
    target_link_libraries(CyMediaVideo PUBLIC ${CYMEDIA_FFMPEG_LINK_LIBS})
endif()

# ---------------------------------------------------------------------------
# 渲染窗口
# ---------------------------------------------------------------------------
set(CYMEDIA_SUPPORT_SOURCES
    View/common/CyMediaLog.cpp
    View/common/CyMediaI18n.cpp
    View/common/ResourceInit.cpp
    CyMedia.qrc
)
add_library(CyMediaSupport STATIC ${CYMEDIA_SUPPORT_SOURCES})
target_link_libraries(CyMediaSupport PUBLIC CyMediaCommon Qt5::Core)
target_compile_definitions(CyMediaSupport PRIVATE QT_NO_PRINTER)

set(CYMEDIA_ANNOTATION_SOURCES
    View/View/Annotation/BaseItem.cpp
    View/View/Annotation/DrawItem.cpp
    View/View/Annotation/DrawItemTool.cpp
    View/View/Annotation/Item_Ellipse.cpp
    View/View/Annotation/Item_Line.cpp
    View/View/Annotation/Item_Point.cpp
    View/View/Annotation/Item_Polygon.cpp
    View/View/Annotation/Item_Rect.cpp
    View/View/Annotation/ItemFactory.cpp
    View/View/Annotation/ItemManager.cpp
    View/View/Annotation/BaseItem.h
    View/View/Annotation/DrawItem.h
    View/View/Annotation/DrawItemTool.h
    View/View/Annotation/ItemManager.h
    View/View/Annotation/Item_Ellipse.h
    View/View/Annotation/Item_Line.h
    View/View/Annotation/Item_Point.h
    View/View/Annotation/Item_Polygon.h
    View/View/Annotation/Item_Rect.h
    View/View/Annotation/ItemFactory.h
)
add_library(CyMediaAnnotation STATIC ${CYMEDIA_ANNOTATION_SOURCES})
target_include_directories(CyMediaAnnotation
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/View>
        $<INSTALL_INTERFACE:include>
)
target_compile_definitions(CyMediaAnnotation PRIVATE QT_NO_PRINTER)
target_link_libraries(CyMediaAnnotation
    PUBLIC
        CyMediaCommon
        CyMediaSupport
        Qt5::Widgets
)

if(CYMEDIA_BUILD_WIDGETS)
    set(CYMEDIA_WIDGETS_SOURCES
        View/View/Widgets/CyCellStepper.cpp
        View/View/Widgets/CyHistogramView.cpp
        View/View/Widgets/GrayMeasurement.cpp
        View/View/Widgets/GrayStretch.cpp
        View/View/Widgets/cycustomwidget.cpp
        View/View/Widgets/CyCellStepper.h
        View/View/Widgets/CyHistogramView.h
        View/View/Widgets/GrayMeasurement.h
        View/View/Widgets/GrayStretch.h
        View/View/Widgets/cycustomwidget.h
    )
    add_library(CyMediaWidgets STATIC ${CYMEDIA_WIDGETS_SOURCES})
    target_include_directories(CyMediaWidgets
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/View>
            $<INSTALL_INTERFACE:include>
    )
    target_compile_definitions(CyMediaWidgets PRIVATE QT_NO_PRINTER)
    target_link_libraries(CyMediaWidgets
        PUBLIC
            CyMediaCommon
            CyMediaCalc
            CyMediaSupport
            Qt5::Widgets
    )
endif()

set(CYMEDIA_VIEW_SOURCES
    View/View/Dialogs/LicenseW.cpp
    View/View/Dialogs/RawInfoDialog.cpp
    View/View/Dialogs/recordindicatordialog.cpp
    View/View/Dialogs/rectimeitem.cpp
    View/View/Render/ImageProcessor.cpp
    View/View/Dialogs/ledindicator.cpp
    View/View/Render/CyDMediaDisScen.cpp
    View/View/Render/CyMediaDisImagePresenter.cpp
    View/View/Render/CyMediaDisView.cpp
    View/View/Render/CyMediaDisViewBckDraw.cpp
    View/View/Render/CyMediaDisViewThumbnail.cpp

)
file(GLOB_RECURSE CYMEDIA_VIEW_HEADERS CONFIGURE_DEPENDS
    View/View/Render/*.h
    View/View/Dialogs/*.h
)
list(APPEND CYMEDIA_VIEW_HEADERS View/View/DisplayTypes.h)
set(CYMEDIA_VIEW_COMMON_HEADERS common/CyMediaI18n.h common/CyMediaLog.h common/ResourceInit.h)
add_library(CyMediaView STATIC ${CYMEDIA_VIEW_SOURCES} ${CYMEDIA_VIEW_HEADERS} ${CYMEDIA_VIEW_COMMON_HEADERS})
target_include_directories(CyMediaView
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/View>
        $<INSTALL_INTERFACE:include>
)
target_compile_definitions(CyMediaView PRIVATE QT_NO_PRINTER)
target_link_libraries(CyMediaView
    PUBLIC
        CyMediaCommon
        CyMediaCalc
        CyMediaSupport
        Qt5::Core
        Qt5::Gui
        Qt5::Widgets
        Qt5::OpenGL
)

# 便利聚合目标：不是独立产物，只是把已启用的模块串起来。
add_library(CyMediaAll INTERFACE)
target_link_libraries(CyMediaAll INTERFACE CyMediaCalc CyMediaSupport CyMediaAnnotation CyMediaView)
if(CYMEDIA_BUILD_WIDGETS)
    target_link_libraries(CyMediaAll INTERFACE CyMediaWidgets)
endif()
if(CYMEDIA_BUILD_IMAGE)
    target_link_libraries(CyMediaAll INTERFACE CyMediaImage)
endif()
if(CYMEDIA_BUILD_VIDEO)
    target_link_libraries(CyMediaAll INTERFACE CyMediaVideo)
endif()

# ---------------------------------------------------------------------------
# Installation（静态包：头 + .lib + 运行时数据；不再有 DLL）
# ---------------------------------------------------------------------------
include(GNUInstallDirs)

set(CYMEDIA_INSTALL_TARGETS CyMediaCalc CyMediaSupport CyMediaAnnotation CyMediaView)
if(CYMEDIA_BUILD_WIDGETS)
    list(APPEND CYMEDIA_INSTALL_TARGETS CyMediaWidgets)
endif()
if(CYMEDIA_BUILD_IMAGE)
    list(APPEND CYMEDIA_INSTALL_TARGETS CyMediaImage)
endif()
if(CYMEDIA_BUILD_VIDEO)
    list(APPEND CYMEDIA_INSTALL_TARGETS CyMediaVideo)
endif()

install(TARGETS ${CYMEDIA_INSTALL_TARGETS}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

install(DIRECTORY common/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/common
    FILES_MATCHING PATTERN "*.h"
)
install(FILES common/CyMediaBaseDef.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(DIRECTORY Calc/Calculate/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/Calculate
    FILES_MATCHING PATTERN "*.h"
)
if(CYMEDIA_BUILD_IMAGE)
    install(DIRECTORY Image/Parse/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/Parse
        FILES_MATCHING PATTERN "*.h"
    )
endif()
if(CYMEDIA_BUILD_VIDEO)
    install(DIRECTORY Video/Parse/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/Parse
        FILES_MATCHING PATTERN "*.h"
    )
endif()
install(FILES
    View/View/DisplayTypes.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View
)
install(FILES
    View/View/Render/CyMediaDisView.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Render
)
install(FILES
    View/View/Annotation/DrawItem.h
    View/View/Annotation/BaseItem.h
    View/View/Annotation/ItemManager.h
    View/View/Annotation/DrawItemTool.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Annotation
)
if(CYMEDIA_BUILD_WIDGETS)
    install(FILES
        View/View/Widgets/GrayStretch.h
        View/View/Widgets/GrayMeasurement.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Widgets
    )
endif()
install(FILES
    View/View/Dialogs/RawInfoDialog.h
    View/View/Dialogs/recordindicatordialog.h
    View/View/Dialogs/rectimeitem.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Dialogs
)
install(FILES View/View/README.md
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View
)

if(CYMEDIA_BUILD_VIDEO)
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
