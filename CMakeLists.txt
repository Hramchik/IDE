cmake_minimum_required(VERSION 3.26)
project(IDE VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Quick QuickWidgets)
qt_policy(SET QTP0001 NEW)
qt_policy(SET QTP0004 NEW)

add_executable(ide WIN32
        src/main.cpp
        src/app/MainWindow.cpp
        src/app/MainWindow.h
        src/editor/EditorWidget.cpp
        src/editor/EditorWidget.h
        src/editor/EditorTabs.cpp
        src/editor/EditorTabs.h
        src/project/ProjectView.cpp
        src/project/ProjectView.h
        src/app/WelcomePage.cpp
        src/app/WelcomePage.h
        src/app/RecentProjectsModel.cpp
        src/app/RecentProjectsModel.h
        src/editor/FindBar.cpp
        src/editor/FindBar.h
)

qt_add_qml_module(ide
        URI IDE
        VERSION 1.0
        QML_FILES src/qml/WelcomePage.qml
)
target_link_libraries(ide PRIVATE Qt6::Widgets Qt6::Quick Qt6::QuickWidgets)

set_target_properties(ide PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_compile_definitions(ide PRIVATE IDE_VERSION="${PROJECT_VERSION}")
target_compile_options(ide PRIVATE -Wall -Wextra)

if(WIN32)
    set(_qt_bin "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}")
    get_filename_component(_cxx_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    find_program(WINDEPLOYQT windeployqt HINTS "${_qt_bin}" REQUIRED)

    add_custom_command(TARGET ide POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            -t $<TARGET_FILE_DIR:ide> $<TARGET_RUNTIME_DLLS:ide>
            COMMAND "${WINDEPLOYQT}" --no-translations --no-system-d3d-compiler --no-opengl-sw --qmldir "${CMAKE_SOURCE_DIR}/src/qml" "$<TARGET_FILE:ide>"
            COMMAND ${CMAKE_COMMAND}
            -DEXE=$<TARGET_FILE:ide>
            "-DSEARCH_DIRS=${_qt_bin}\;${_cxx_bin}"
            -DCMAKE_OBJDUMP=${_cxx_bin}/llvm-objdump.exe
            -P "${CMAKE_SOURCE_DIR}/cmake/deploy_deps.cmake"
            COMMAND_EXPAND_LISTS
            COMMENT "Deploying all runtime dependencies")
endif()

if(WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Release")
    set(_pf86 "ProgramFiles(x86)")
    find_program(ISCC ISCC
            HINTS "$ENV{${_pf86}}/Inno Setup 6" "$ENV{LOCALAPPDATA}/Programs/Inno Setup 6"
            REQUIRED)

    file(TO_NATIVE_PATH "${CMAKE_BINARY_DIR}/bin" INSTALLER_SOURCE_DIR)
    file(TO_NATIVE_PATH "${CMAKE_BINARY_DIR}" INSTALLER_OUTPUT_DIR)
    configure_file(cmake/installer.iss.in "${CMAKE_BINARY_DIR}/installer.iss" @ONLY)

    add_custom_command(TARGET ide POST_BUILD
            COMMAND "${ISCC}" /Q "${CMAKE_BINARY_DIR}/installer.iss"
            COMMENT "Building installer")
endif()