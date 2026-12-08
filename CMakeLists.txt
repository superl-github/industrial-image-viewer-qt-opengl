cmake_minimum_required(VERSION 3.16)

project(CyMedia VERSION 1.2.7 LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

# The library currently depends on the Windows FFmpeg binaries in 3rdparty.
if(NOT WIN32)
    message(FATAL_ERROR "CyMedia currently supports Windows builds only.")
endif()

find_package(Qt5 5.14 REQUIRED COMPONENTS Core Gui Widgets OpenGL)

# 作为顶层工程时默认构建 demo；被其它工程 add_subdirectory() 引入时默认不构建。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_cymedia_demo_default ON)
else()
    set(_cymedia_demo_default OFF)
endif()

option(CYMEDIA_BUILD_DEMO "Build the CyMediaDisTest demo application" ${_cymedia_demo_default})
option(CYMEDIA_BUILD_SHARED "Build CyMedia as a DLL (OFF builds a static library)" ON)
option(CYMEDIA_ENABLE_MEDIAIO "Build the Parse/FFmpeg module (Video/RAW/Image file I/O)" ON)
option(CYMEDIA_DEPLOY_QT "Run windeployqt for the demo after build" OFF)

if(CYMEDIA_BUILD_DEMO AND NOT CYMEDIA_ENABLE_MEDIAIO)
    message(STATUS "CyMediaDisTest needs the MediaIO module (FFmpeg/Parse); demo disabled.")
    set(CYMEDIA_BUILD_DEMO OFF CACHE BOOL "Build the CyMediaDisTest demo application" FORCE)
endif()

add_subdirectory(CyMedia)

if(CYMEDIA_BUILD_DEMO)
    add_subdirectory(CyMediaDisTest)
endif()
