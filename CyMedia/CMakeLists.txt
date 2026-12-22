# =============================================================================
# CyMedia 3.0 —— 七个静态模块 + header-only 公共定义
#
#   CyMediaCommon      (INTERFACE)  公共头、导出宏、include 根
#   CyMediaCalc        (STATIC)     计算：色彩转换 / 直方图 / 去马赛克
#   CyMediaImage       (STATIC)     图像：BMP/JPG/RAW 读写
#   CyMediaVideo       (STATIC)     视频：FFmpeg / RAW 视频
#   CyMediaSupport     (STATIC)     日志 / 翻译 / Qt 资源
#   CyMediaAnnotation  (STATIC)     标注：图元 / Manager / Tool
#   CyMediaWidgets     (STATIC)     灰度拉伸 / 灰度测量 / 直方图面板
#   CyMediaView        (STATIC)     渲染窗口：View / 内置场景 / 对话框
#
# 依赖方向：
#   Calc       -> Common
#   Image      -> Common, Calc
#   Video      -> Common, FFmpeg
#   Support    -> Common, Qt Core
#   Annotation -> Common, Support, Qt Widgets
#   Widgets    -> Common, Calc, Support, Qt Widgets
#   View       -> Common, Calc, Support, Qt Core/Gui/Widgets/OpenGL
#   Demo       -> 全部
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
    Calc/CalcBayer.h
    Calc/CalcColor.h
    Calc/CalcMono.h
    Calc/CalcRgb.h
    Calc/CalcYUV.h
    Calc/Calculate.h
)
set(CYMEDIA_CALC_SOURCES
    Calc/CalcBayer.cpp
    Calc/CalcColor.cpp
    Calc/CalcMono.cpp
    Calc/CalcRgb.cpp
    Calc/CalcYUV.cpp
    Calc/Calculate.cpp
    Calc/StbImageImpl.cpp
)
add_library(CyMediaCalc STATIC ${CYMEDIA_CALC_SOURCES} ${CYMEDIA_CALC_HEADERS})
target_include_directories(CyMediaCalc
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Calc>
        $<INSTALL_INTERFACE:include/Calculate>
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
# 支撑：日志 / 翻译 / Qt 资源
# ---------------------------------------------------------------------------
set(CYMEDIA_SUPPORT_SOURCES
    View/common/CyMediaLog.cpp
    View/common/CyMediaI18n.cpp
    View/common/ResourceInit.cpp
    common/CyMediaI18n.h
    CyMedia.qrc
)
add_library(CyMediaSupport STATIC ${CYMEDIA_SUPPORT_SOURCES})
target_link_libraries(CyMediaSupport PUBLIC CyMediaCommon Qt5::Core)
target_compile_definitions(CyMediaSupport PRIVATE QT_NO_PRINTER)

# 翻译资源归 Support 所有。lupdate 必须一次扫描全部主库模块，不能按目标单独执行。
find_program(CYMEDIA_POWERSHELL_EXECUTABLE NAMES pwsh powershell)
if(NOT CYMEDIA_POWERSHELL_EXECUTABLE)
    message(FATAL_ERROR "CyMedia translation update requires PowerShell")
endif()
add_custom_target(update_translations
    COMMAND "${CYMEDIA_POWERSHELL_EXECUTABLE}"
        -NoProfile -ExecutionPolicy Bypass
        -File "${CMAKE_CURRENT_SOURCE_DIR}/Support/I18n/update-translations.ps1"
        -QtBinDir "$<TARGET_FILE_DIR:Qt5::Core>"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Updating CyMediaSupport translation catalogs"
    VERBATIM
)

# ---------------------------------------------------------------------------
# 标注
# ---------------------------------------------------------------------------
set(CYMEDIA_ANNOTATION_SOURCES
    View/Annotation/Annotation.cpp
    View/Annotation/AnnotationFactory.cpp
    View/Annotation/AnnotationManager.cpp
    View/Annotation/AnnotationTool.cpp
    View/Annotation/BaseItem.cpp
    View/Annotation/Item_Ellipse.cpp
    View/Annotation/Item_Line.cpp
    View/Annotation/Item_Point.cpp
    View/Annotation/Item_Polygon.cpp
    View/Annotation/Item_Rect.cpp
)
set(CYMEDIA_ANNOTATION_HEADERS
    View/Annotation/Annotation.h
    View/Annotation/AnnotationFactory.h
    View/Annotation/AnnotationManager.h
    View/Annotation/AnnotationTool.h
    View/Annotation/BaseItem.h
    View/Annotation/Item_Ellipse.h
    View/Annotation/Item_Line.h
    View/Annotation/Item_Point.h
    View/Annotation/Item_Polygon.h
    View/Annotation/Item_Rect.h
)
add_library(CyMediaAnnotation STATIC ${CYMEDIA_ANNOTATION_SOURCES} ${CYMEDIA_ANNOTATION_HEADERS})
target_include_directories(CyMediaAnnotation
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/View>
        $<INSTALL_INTERFACE:include/View>
)
target_compile_definitions(CyMediaAnnotation PRIVATE QT_NO_PRINTER)
target_link_libraries(CyMediaAnnotation
    PUBLIC
        CyMediaCommon
        CyMediaSupport
        Qt5::Widgets
)

# ---------------------------------------------------------------------------
# 控件（可选）：灰度拉伸 / 灰度测量 / 直方图
# ---------------------------------------------------------------------------
if(CYMEDIA_BUILD_WIDGETS)
    set(CYMEDIA_WIDGETS_SOURCES
        View/Widgets/CyMediaHistogramAnalysis.cpp
        View/Widgets/CyCellStepper.cpp
        View/Widgets/CyHistogramView.cpp
        View/Widgets/GrayMeasurement.cpp
        View/Widgets/GrayBar.cpp
        View/Widgets/GrayStretch.cpp
        View/Widgets/cycustomwidget.cpp
        View/Window/CyWindowChrome.cpp
        View/Window/CyToolTitleBar.cpp
    )
    set(CYMEDIA_WIDGETS_HEADERS
        View/Widgets/CyMediaHistogramAnalysis.h
        View/Widgets/CyCellStepper.h
        View/Widgets/CyHistogramView.h
        View/Widgets/GrayMeasurement.h
        View/Widgets/GrayBar.h
        View/Widgets/GrayStretch.h
        View/Widgets/cycustomwidget.h
        View/Window/CyWindowChrome.h
        View/Window/CyToolTitleBar.h
    )
    add_library(CyMediaWidgets STATIC ${CYMEDIA_WIDGETS_SOURCES} ${CYMEDIA_WIDGETS_HEADERS})
    target_include_directories(CyMediaWidgets
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/View>
            $<INSTALL_INTERFACE:include/View>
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

# ---------------------------------------------------------------------------
# 渲染窗口
# ---------------------------------------------------------------------------
set(CYMEDIA_VIEW_SOURCES
    View/Render/CyDMediaDisScen.cpp
    View/Render/CyMediaDisImagePresenter.cpp
    View/Render/CyMediaDisView.cpp
    View/Render/CyMediaDisViewBckDraw.cpp
    View/Render/CyMediaDisViewThumbnail.cpp
    View/Render/ImageProcessor.cpp
    View/Dialogs/ledindicator.cpp
    View/Dialogs/LicenseW.cpp
    View/Dialogs/RawInfoDialog.cpp
    View/Dialogs/recordindicatordialog.cpp
    View/Dialogs/rectimeitem.cpp
)
file(GLOB_RECURSE CYMEDIA_VIEW_HEADERS CONFIGURE_DEPENDS
    View/Render/*.h
    View/Dialogs/*.h
)
list(APPEND CYMEDIA_VIEW_HEADERS View/DisplayTypes.h)
add_library(CyMediaView STATIC ${CYMEDIA_VIEW_SOURCES} ${CYMEDIA_VIEW_HEADERS})
target_include_directories(CyMediaView
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/View>
        $<INSTALL_INTERFACE:include/View>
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
install(DIRECTORY Calc/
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
    View/DisplayTypes.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View
)
install(FILES
    View/Render/CyMediaDisView.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Render
)
install(FILES
    View/Annotation/Annotation.h
    View/Annotation/AnnotationFactory.h
    View/Annotation/AnnotationManager.h
    View/Annotation/AnnotationTool.h
    View/Annotation/BaseItem.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Annotation
)
if(CYMEDIA_BUILD_WIDGETS)
install(FILES
    View/Widgets/CyMediaHistogramAnalysis.h
    View/Widgets/GrayStretch.h
    View/Widgets/GrayMeasurement.h
    View/Widgets/GrayBar.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Widgets
    )
install(FILES
    View/Window/CyWindowChrome.h
    View/Window/CyToolTitleBar.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Window
    )
endif()
install(FILES
    View/Dialogs/LicenseW.h
    View/Dialogs/RawInfoDialog.h
    View/Dialogs/ledindicator.h
    View/Dialogs/recordindicatordialog.h
    View/Dialogs/rectimeitem.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/View/Dialogs
)
install(FILES View/README.md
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
