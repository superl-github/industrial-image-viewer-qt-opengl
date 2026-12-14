cmake_minimum_required(VERSION 3.16)

project(CyMedia VERSION 2.0.0 LANGUAGES CXX)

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

if(NOT WIN32)
    message(FATAL_ERROR "CyMedia currently supports Windows builds only.")
endif()

find_package(Qt5 5.14 REQUIRED COMPONENTS Core Gui Widgets OpenGL)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_cymedia_demo_default ON)
else()
    set(_cymedia_demo_default OFF)
endif()

option(CYMEDIA_BUILD_DEMO "Build the CyMediaDisTest demo application" ${_cymedia_demo_default})
option(CYMEDIA_BUILD_IMAGE "Build the CyMediaImage module (BMP/JPG/RAW read/write)" ON)
option(CYMEDIA_BUILD_VIDEO "Build the CyMediaVideo module (FFmpeg video/RAW video)" ON)
option(CYMEDIA_BUILD_WIDGETS "Build the CyMediaWidgets module (gray stretch/measurement panels)" ON)
option(CYMEDIA_DEPLOY_QT "Run windeployqt for the demo after build" OFF)

if(CYMEDIA_BUILD_DEMO AND (NOT CYMEDIA_BUILD_IMAGE OR NOT CYMEDIA_BUILD_VIDEO OR NOT CYMEDIA_BUILD_WIDGETS))
    message(STATUS "CyMediaDisTest needs Image + Video + Widgets modules; demo disabled.")
    set(CYMEDIA_BUILD_DEMO OFF CACHE BOOL "Build the CyMediaDisTest demo application" FORCE)
endif()

add_subdirectory(CyMedia)

if(CYMEDIA_BUILD_DEMO)
    add_subdirectory(CyMediaDisTest)
endif()
