# SPDX-FileCopyrightText: 2026 NanoTank
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(ClipRepair VERSION 0.1.0 LANGUAGES CXX)

set(CLIPREPAIR_VERSION "${PROJECT_VERSION}-dev")
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat>=60 libavcodec>=60 libavutil>=58 libswscale>=7)

add_library(cliprepair_core OBJECT
    src/core/version.cpp
    src/core/analysis.cpp
    src/core/frame_measurements.cpp
    src/core/report.cpp
)
set_target_properties(cliprepair_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(cliprepair_core PRIVATE CLIPREPAIR_VERSION="${CLIPREPAIR_VERSION}")
target_link_libraries(cliprepair_core PRIVATE PkgConfig::FFMPEG)

add_library(cliprepair_static STATIC $<TARGET_OBJECTS:cliprepair_core>)
add_library(cliprepair_shared SHARED $<TARGET_OBJECTS:cliprepair_core>)
set_target_properties(cliprepair_static cliprepair_shared PROPERTIES OUTPUT_NAME cliprepair)
target_link_libraries(cliprepair_static PRIVATE PkgConfig::FFMPEG)
target_link_libraries(cliprepair_shared PRIVATE PkgConfig::FFMPEG)

foreach(target IN ITEMS cliprepair_core cliprepair_static cliprepair_shared)
    target_compile_features(${target} PUBLIC cxx_std_20)
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
endforeach()

add_executable(cliprepair src/cli/main.cpp src/cli/analyse.cpp)
target_link_libraries(cliprepair PRIVATE cliprepair_static)

option(BUILD_TESTING "Build the P0 smoke tests" ON)
if(BUILD_TESTING)
    enable_testing()
    add_executable(cliprepair_version_smoke tests/version.cpp)
    target_link_libraries(cliprepair_version_smoke PRIVATE cliprepair_shared)
    add_test(NAME cliprepair.version COMMAND cliprepair_version_smoke "${CLIPREPAIR_VERSION}")
    add_test(NAME cliprepair.cli
        COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:cliprepair>"
            "-DVERSION=${CLIPREPAIR_VERSION}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake"
    )
    find_program(FFMPEG_EXECUTABLE NAMES ffmpeg)
    if(FFMPEG_EXECUTABLE)
        add_test(NAME cliprepair.analysis
            COMMAND "${CMAKE_COMMAND}"
                "-DCLI=$<TARGET_FILE:cliprepair>"
                "-DFFMPEG=${FFMPEG_EXECUTABLE}"
                "-DVERSION=${CLIPREPAIR_VERSION}"
                "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/Testing/cliprepair-analysis"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/analysis.cmake"
        )
    endif()
endif()
