# SPDX-FileCopyrightText: 2026 NanoTank
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(ClipRepair VERSION 1.1.0 LANGUAGES CXX)

set(CLIPREPAIR_VERSION "${PROJECT_VERSION}")
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(Threads REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat>=60 libavcodec>=60 libavutil>=58 libswscale>=7)

add_library(cliprepair_core OBJECT
    src/core/version.cpp
    src/core/analysis.cpp
    src/core/media.cpp
    src/core/frame_measurements.cpp
    src/core/report.cpp
    src/core/source_file.cpp
    src/core/pipeline.cpp
    src/core/detection.cpp
    src/core/planner.cpp
    src/core/command.cpp
    src/core/detection_report.cpp
    src/core/correspondence.cpp
    src/core/repair_json.cpp
    src/core/repair_media.cpp
    src/core/selection.cpp
    src/core/repair.cpp
)
set_target_properties(cliprepair_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(cliprepair_core PRIVATE CLIPREPAIR_VERSION="${CLIPREPAIR_VERSION}")
target_link_libraries(cliprepair_core PRIVATE PkgConfig::FFMPEG OpenSSL::Crypto Threads::Threads ${CMAKE_DL_LIBS})

add_library(cliprepair_static STATIC $<TARGET_OBJECTS:cliprepair_core>)
add_library(cliprepair_shared SHARED $<TARGET_OBJECTS:cliprepair_core>)
set_target_properties(cliprepair_static cliprepair_shared PROPERTIES OUTPUT_NAME cliprepair)
set_target_properties(cliprepair_shared PROPERTIES VERSION "${PROJECT_VERSION}" SOVERSION "${PROJECT_VERSION_MAJOR}")
target_link_libraries(cliprepair_static PRIVATE PkgConfig::FFMPEG OpenSSL::Crypto Threads::Threads ${CMAKE_DL_LIBS})
target_link_libraries(cliprepair_shared PRIVATE PkgConfig::FFMPEG OpenSSL::Crypto Threads::Threads ${CMAKE_DL_LIBS})

foreach(target IN ITEMS cliprepair_core cliprepair_static cliprepair_shared)
    target_compile_features(${target} PUBLIC cxx_std_20)
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
endforeach()

add_library(cliprepair_plugin_sdk INTERFACE)
target_include_directories(cliprepair_plugin_sdk INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
foreach(algorithm IN ITEMS a01 a05)
    add_library(cliprepair_${algorithm} MODULE algorithms/${algorithm}.cpp)
    target_compile_features(cliprepair_${algorithm} PRIVATE cxx_std_20)
    target_link_libraries(cliprepair_${algorithm} PRIVATE cliprepair_plugin_sdk)
    set_target_properties(cliprepair_${algorithm} PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        PREFIX ""
        OUTPUT_NAME "nanotank-${algorithm}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/algorithms")
endforeach()

add_executable(cliprepair src/cli/main.cpp src/cli/analyse.cpp src/cli/detect.cpp src/cli/repair.cpp)
target_link_libraries(cliprepair PRIVATE cliprepair_static)
add_dependencies(cliprepair cliprepair_a01 cliprepair_a05)

install(TARGETS cliprepair cliprepair_static cliprepair_shared
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(TARGETS cliprepair_a01 cliprepair_a05
    LIBRARY DESTINATION "${CMAKE_INSTALL_BINDIR}/plugins/algorithms")
install(DIRECTORY include/cliprepair DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")
install(FILES COPYING LICENSE COPYRIGHT README.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(DIRECTORY docs/ DESTINATION "${CMAKE_INSTALL_DOCDIR}/docs"
    FILES_MATCHING PATTERN "*.md")

option(BUILD_TESTING "Build and register ClipRepair tests" ON)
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

    add_executable(cliprepair_cadence_tests tests/cadence.cpp)
    target_include_directories(cliprepair_cadence_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/core")
    target_link_libraries(cliprepair_cadence_tests PRIVATE cliprepair_static ${CMAKE_DL_LIBS})
    add_test(NAME cliprepair.cadence
        COMMAND cliprepair_cadence_tests "$<TARGET_FILE:cliprepair_a01>" "$<TARGET_FILE:cliprepair_a05>")
    find_package(Python3 QUIET COMPONENTS Interpreter)
    find_program(FFPROBE_EXECUTABLE NAMES ffprobe)
    if(Python3_Interpreter_FOUND AND FFMPEG_EXECUTABLE AND FFPROBE_EXECUTABLE)
        add_test(NAME cliprepair.detection
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/detection.py"
                "$<TARGET_FILE:cliprepair>" "${FFMPEG_EXECUTABLE}" "${FFPROBE_EXECUTABLE}"
                "${CMAKE_CXX_COMPILER}" "${CMAKE_CURRENT_SOURCE_DIR}" "$<TARGET_FILE:cliprepair_a05>")
        add_test(NAME cliprepair.repair
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/repair.py"
                "$<TARGET_FILE:cliprepair>" "${FFMPEG_EXECUTABLE}" "${FFPROBE_EXECUTABLE}")
    endif()
endif()

option(CLIPREPAIR_BUILD_GUI "Build the Qt 6 desktop frontend" OFF)
if(CLIPREPAIR_BUILD_GUI)
    add_subdirectory(src/gui)
endif()

string(TOLOWER "${CMAKE_SYSTEM_NAME}" CLIPREPAIR_PACKAGE_SYSTEM)
set(CPACK_GENERATOR "TGZ")
set(CPACK_PACKAGE_VENDOR "NanoTank")
set(CPACK_PACKAGE_FILE_NAME "cliprepair-${PROJECT_VERSION}-${CLIPREPAIR_PACKAGE_SYSTEM}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_STRIP_FILES ON)
include(CPack)
