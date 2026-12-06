cmake_minimum_required(VERSION 3.26)
project(IDE VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Quick QuickWidgets)
qt_policy(SET QTP0001 NEW)
qt_policy(SET QTP0004 NEW)

include(FetchContent)
FetchContent_Declare(lua
        URL https://www.lua.org/ftp/lua-5.4.7.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(tree_sitter
        GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter.git
        GIT_TAG v0.27.2
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR none)
FetchContent_Declare(tree_sitter_cpp
        GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-cpp.git
        GIT_TAG v0.23.4
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR none)
FetchContent_Declare(tree_sitter_c
        GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-c.git
        GIT_TAG v0.24.2
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR none)
FetchContent_MakeAvailable(tree_sitter tree_sitter_cpp tree_sitter_c lua)

add_library(tree-sitter STATIC "${tree_sitter_SOURCE_DIR}/lib/src/lib.c")
target_include_directories(tree-sitter
        PUBLIC "${tree_sitter_SOURCE_DIR}/lib/include"
        PRIVATE "${tree_sitter_SOURCE_DIR}/lib/src")
target_compile_definitions(tree-sitter PRIVATE _POSIX_C_SOURCE=200112L _DEFAULT_SOURCE)
set_target_properties(tree-sitter PROPERTIES C_STANDARD 11)

add_library(tree-sitter-c STATIC "${tree_sitter_c_SOURCE_DIR}/src/parser.c")
target_include_directories(tree-sitter-c PRIVATE "${tree_sitter_c_SOURCE_DIR}/src")
target_link_libraries(tree-sitter-c PUBLIC tree-sitter)
add_library(tree-sitter-cpp STATIC
        "${tree_sitter_cpp_SOURCE_DIR}/src/parser.c"
        "${tree_sitter_cpp_SOURCE_DIR}/src/scanner.c")
target_include_directories(tree-sitter-cpp PRIVATE "${tree_sitter_cpp_SOURCE_DIR}/src")
target_link_libraries(tree-sitter-cpp PUBLIC tree-sitter)

file(GLOB LUA_SOURCES "${lua_SOURCE_DIR}/src/*.c")
list(REMOVE_ITEM LUA_SOURCES "${lua_SOURCE_DIR}/src/lua.c" "${lua_SOURCE_DIR}/src/luac.c")
add_library(lua STATIC ${LUA_SOURCES})
target_include_directories(lua PUBLIC "${lua_SOURCE_DIR}/src")
set_target_properties(lua PROPERTIES C_STANDARD 99)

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
        src/editor/TreeSitterHighlighter.cpp
        src/editor/TreeSitterHighlighter.h
        src/plugins/LuaEngine.cpp
        src/plugins/LuaEngine.h
        src/languages/Language.h
        src/languages/LanguageRegistry.cpp
        src/languages/LanguageRegistry.h
        src/languages/Theme.cpp
        src/languages/Theme.h
        src/languages/ThemeImport.cpp
        src/languages/ThemeImport.h
)

qt_add_qml_module(ide
        URI IDE
        VERSION 1.0
        QML_FILES src/qml/WelcomePage.qml
)

target_link_libraries(ide PRIVATE
        Qt6::Widgets
        Qt6::Quick
        Qt6::QuickWidgets
        tree-sitter-cpp
        tree-sitter-c
        lua
)

set_target_properties(ide PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_compile_definitions(ide PRIVATE IDE_VERSION="${PROJECT_VERSION}")
target_compile_options(ide PRIVATE -Wall -Wextra)
add_custom_command(TARGET ide POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/themes" "$<TARGET_FILE_DIR:ide>/themes"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/languages" "$<TARGET_FILE_DIR:ide>/languages"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ide>/languages/c/queries" "$<TARGET_FILE_DIR:ide>/languages/cpp/queries"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${tree_sitter_c_SOURCE_DIR}/queries/highlights.scm" "$<TARGET_FILE_DIR:ide>/languages/c/queries/"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${tree_sitter_cpp_SOURCE_DIR}/queries/highlights.scm" "$<TARGET_FILE_DIR:ide>/languages/cpp/queries/"
        COMMENT "Copying language packages and themes"
)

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
            HINTS "$ENV{${_pf86}}/Inno Setup 6" "$ENV{LOCALAPPDATA}/Programs/Inno Setup 6")

    if(ISCC)
        file(TO_NATIVE_PATH "${CMAKE_BINARY_DIR}/bin" INSTALLER_SOURCE_DIR)
        file(TO_NATIVE_PATH "${CMAKE_BINARY_DIR}" INSTALLER_OUTPUT_DIR)
        configure_file(cmake/installer.iss.in "${CMAKE_BINARY_DIR}/installer.iss" @ONLY)

        add_custom_command(TARGET ide POST_BUILD
                COMMAND "${ISCC}" /Q "${CMAKE_BINARY_DIR}/installer.iss"
                COMMENT "Building installer")
    else()
        message(STATUS "ISCC (Inno Setup 6) не найден — установщик собран не будет")
    endif()
endif()