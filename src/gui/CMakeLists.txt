# SPDX-FileCopyrightText: 2026 NanoTank
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Concurrent)
get_target_property(qmake Qt6::qmake IMPORTED_LOCATION)
execute_process(COMMAND "${qmake}" -query QT_HOST_BINS
    OUTPUT_VARIABLE qt_host_bins OUTPUT_STRIP_TRAILING_WHITESPACE)
find_program(CLIPREPAIR_LRELEASE NAMES lrelease lrelease6 HINTS "${qt_host_bins}" REQUIRED)

set(translation "${CMAKE_BINARY_DIR}/translations/cliprepair_de.qm")
add_custom_command(OUTPUT "${translation}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/translations"
    COMMAND "${CLIPREPAIR_LRELEASE}" "${PROJECT_SOURCE_DIR}/translations/cliprepair_de.ts" -qm "${translation}"
    DEPENDS "${PROJECT_SOURCE_DIR}/translations/cliprepair_de.ts"
    VERBATIM)
add_custom_target(cliprepair_gui_translations DEPENDS "${translation}")

add_library(cliprepair_desktop STATIC
    main_window.cpp layout.cpp workflows.cpp presentation.cpp playback.cpp preview_widgets.cpp workspace_model.cpp)
set_target_properties(cliprepair_desktop PROPERTIES AUTOMOC ON)
target_link_libraries(cliprepair_desktop PUBLIC cliprepair_static Qt6::Widgets Qt6::Concurrent)
target_include_directories(cliprepair_desktop PRIVATE "${PROJECT_SOURCE_DIR}/src/core")

add_executable(cliprepair-gui main.cpp resources.qrc)
set_target_properties(cliprepair-gui PROPERTIES AUTORCC ON RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_link_libraries(cliprepair-gui PRIVATE cliprepair_desktop)
add_dependencies(cliprepair-gui cliprepair_gui_translations cliprepair_a01 cliprepair_a05)
install(TARGETS cliprepair-gui RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES "${translation}" DESTINATION "${CMAKE_INSTALL_BINDIR}/translations")
install(FILES org.nanotank.ClipRepair.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES org.nanotank.ClipRepair.png DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/64x64/apps")

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    find_program(CLIPREPAIR_GUI_FFMPEG ffmpeg REQUIRED)
    add_executable(cliprepair_gui_tests "${PROJECT_SOURCE_DIR}/tests/gui.cpp")
    set_target_properties(cliprepair_gui_tests PROPERTIES
        AUTOMOC ON RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    target_link_libraries(cliprepair_gui_tests PRIVATE cliprepair_desktop Qt6::Test)
    target_include_directories(cliprepair_gui_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(cliprepair_gui_tests PRIVATE GUI_TEST_FFMPEG="${CLIPREPAIR_GUI_FFMPEG}")
    add_dependencies(cliprepair_gui_tests cliprepair_a01 cliprepair_a05)
    add_test(NAME cliprepair.gui COMMAND cliprepair_gui_tests)
    set_tests_properties(cliprepair.gui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 150)
endif()
