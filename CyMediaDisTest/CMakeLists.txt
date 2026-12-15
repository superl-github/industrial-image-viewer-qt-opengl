# =============================================================================
# CyMediaDisTest demo / integration example
#
# 两种模式：
#   1. in-tree：由顶层 CMakeLists.txt 引入，直接链接四个模块目标；
#   2. standalone：从静态发布包（include/ + Lib/）构建，创建四个 imported STATIC 目标。
# =============================================================================

cmake_minimum_required(VERSION 3.16)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(CyMediaDisTest LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
    set(CMAKE_AUTOUIC ON)
    set(CMAKE_INCLUDE_CURRENT_DIR ON)
    find_package(Qt5 5.14 REQUIRED COMPONENTS Core Gui Widgets)
endif()

set(CYMEDIA_DEMO_SOURCES
    main.cpp
    CyMediaDisTest.cpp
    CyMediaTestCommon.cpp
    CyPlaySlider.cpp
    CyTestFramePipeline.cpp
    CyMediaDisTest.h
    CyMediaTestCommon.h
    CyPlaySlider.h
    CyTestFramePipeline.h
    CyPixelFormat.h
    resource.h
    CyMediaDisTest.ui
    CyMediaDisTest.qrc
)

if(WIN32)
    list(APPEND CYMEDIA_DEMO_SOURCES CyMediaTest.rc)
endif()

add_executable(CyMediaDisTest ${CYMEDIA_DEMO_SOURCES})

target_include_directories(CyMediaDisTest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

# ---------------------------------------------------------------------------
# 链接四个模块
# ---------------------------------------------------------------------------
if(TARGET CyMediaView)
    target_link_libraries(CyMediaDisTest PRIVATE
        CyMediaCalc CyMediaImage CyMediaVideo CyMediaView
        CyMediaAnnotation CyMediaWidgets CyMediaSupport Qt5::Widgets)
else()
    # ---- standalone：从静态发布包构建 ----
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_cymedia_arch "x64")
    else()
        set(_cymedia_arch "Win32")
    endif()

    get_filename_component(_cymedia_default_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../CyMedia/CMakeLists.txt")
        get_filename_component(_cymedia_default_root "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
    endif()
    set(CYMEDIA_PACKAGE_ROOT "${_cymedia_default_root}" CACHE PATH
        "CyMedia static package root (contains include/ and Lib/)")

    find_path(CYMEDIA_INCLUDE_DIR
        NAMES View/DisplayTypes.h
        HINTS "${CYMEDIA_PACKAGE_ROOT}/include"
        NO_DEFAULT_PATH
    )
    if(NOT CYMEDIA_INCLUDE_DIR)
        message(FATAL_ERROR
            "CyMedia headers not found. Set -DCYMEDIA_PACKAGE_ROOT=<package root>.")
    endif()

set(_cymedia_modules CyMediaCalc CyMediaImage CyMediaVideo CyMediaView
    CyMediaAnnotation CyMediaWidgets CyMediaSupport)
    foreach(_mod IN LISTS _cymedia_modules)
        find_library(${_mod}_LIB_RELEASE
            NAMES ${_mod}
            HINTS "${CYMEDIA_PACKAGE_ROOT}/Lib/${_cymedia_arch}/Release"
            NO_DEFAULT_PATH
        )
        find_library(${_mod}_LIB_DEBUG
            NAMES ${_mod}
            HINTS "${CYMEDIA_PACKAGE_ROOT}/Lib/${_cymedia_arch}/Debug"
            NO_DEFAULT_PATH
        )
        if(NOT ${_mod}_LIB_RELEASE AND NOT ${_mod}_LIB_DEBUG)
            message(FATAL_ERROR "${_mod}.lib not found under ${CYMEDIA_PACKAGE_ROOT}/Lib/${_cymedia_arch}.")
        endif()
        add_library(${_mod} STATIC IMPORTED)
        set_target_properties(${_mod} PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${CYMEDIA_INCLUDE_DIR};${CYMEDIA_INCLUDE_DIR}/Calculate"
            INTERFACE_COMPILE_DEFINITIONS "CYMEDIA_STATIC"
        )
        if(${_mod}_LIB_RELEASE)
            set_target_properties(${_mod} PROPERTIES
                IMPORTED_CONFIGURATIONS RELEASE
                IMPORTED_LOCATION_RELEASE "${${_mod}_LIB_RELEASE}")
        endif()
        if(${_mod}_LIB_DEBUG)
            set_target_properties(${_mod} PROPERTIES
                IMPORTED_CONFIGURATIONS "DEBUG;RELEASE"
                IMPORTED_LOCATION_DEBUG "${${_mod}_LIB_DEBUG}")
        elseif(${_mod}_LIB_RELEASE)
            set_target_properties(${_mod} PROPERTIES
                IMPORTED_LOCATION_DEBUG "${${_mod}_LIB_RELEASE}")
        endif()
    endforeach()

    # Video 模块需要 FFmpeg 导入库
    file(GLOB _cymedia_ffmpeg_libs
        "${CYMEDIA_PACKAGE_ROOT}/Lib/${_cymedia_arch}/Debug/ffmpeg/*.lib"
        "${CYMEDIA_PACKAGE_ROOT}/Lib/${_cymedia_arch}/Release/ffmpeg/*.lib")
    if(_cymedia_ffmpeg_libs)
        list(REMOVE_DUPLICATES _cymedia_ffmpeg_libs)
        target_link_libraries(CyMediaVideo INTERFACE ${_cymedia_ffmpeg_libs})
    endif()

    target_link_libraries(CyMediaDisTest PRIVATE
        CyMediaCalc CyMediaImage CyMediaVideo CyMediaView
        CyMediaAnnotation CyMediaWidgets CyMediaSupport Qt5::Widgets)
endif()

if(WIN32)
    set_target_properties(CyMediaDisTest PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_libraries(CyMediaDisTest PRIVATE Qt5::WinMain)
endif()

if(MSVC)
    target_compile_options(CyMediaDisTest PRIVATE /utf-8 /MP)
endif()

# ---------------------------------------------------------------------------
# 运行时布局：翻译 + FFmpeg DLL（静态库不需要拷贝 .lib/.dll）
# ---------------------------------------------------------------------------
set(CYMEDIA_DEMO_RUNTIME_DIR "$<TARGET_FILE_DIR:CyMediaDisTest>")

add_custom_command(TARGET CyMediaDisTest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/App_en_US.qm"
        "${CMAKE_CURRENT_SOURCE_DIR}/App_zh_CN.qm"
        "${CYMEDIA_DEMO_RUNTIME_DIR}"
    COMMENT "Copying demo translations next to CyMediaDisTest"
)

if(DEFINED CYMEDIA_FFMPEG_BIN_DIR AND EXISTS "${CYMEDIA_FFMPEG_BIN_DIR}")
    add_custom_command(TARGET CyMediaDisTest POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CYMEDIA_FFMPEG_BIN_DIR}"
            "${CYMEDIA_DEMO_RUNTIME_DIR}"
        COMMENT "Copying FFmpeg DLLs next to CyMediaDisTest"
    )
elseif(DEFINED CYMEDIA_PACKAGE_ROOT)
    add_custom_command(TARGET CyMediaDisTest POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CYMEDIA_PACKAGE_ROOT}/Bin/${_cymedia_arch}/$<CONFIG>"
            "${CYMEDIA_DEMO_RUNTIME_DIR}"
        COMMENT "Copying package runtime next to CyMediaDisTest"
    )
endif()

if(DEFINED CYMEDIA_DEPLOY_QT AND CYMEDIA_DEPLOY_QT)
    find_program(WINDEPLOYQT_EXECUTABLE
        NAMES windeployqt
        HINTS "${Qt5_DIR}/../../../bin"
    )
    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET CyMediaDisTest POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                --no-compiler-runtime
                "$<TARGET_FILE:CyMediaDisTest>"
            COMMENT "Deploying Qt runtime with windeployqt"
        )
    else()
        message(WARNING "windeployqt not found; set CYMEDIA_DEPLOY_QT=OFF or add Qt bin to PATH.")
    endif()
endif()
