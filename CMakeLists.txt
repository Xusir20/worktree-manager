cmake_minimum_required(VERSION 3.21)

project(WorktreeManager VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if(MSVC)
    add_compile_options(/utf-8)
endif()

# Support Homebrew Qt 6 on Apple Silicon and Intel Macs automatically
if(APPLE)
    list(APPEND CMAKE_PREFIX_PATH "/opt/homebrew/opt/qt" "/usr/local/opt/qt")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Sql Network Test)

add_library(wt_core STATIC
    src/model/Types.h
    src/core/GitRunner.h
    src/core/GitRunner.cpp
    src/core/MetadataStore.h
    src/core/MetadataStore.cpp
    src/core/IdeLauncher.h
    src/core/IdeLauncher.cpp
    src/core/RepoScanner.h
    src/core/RepoScanner.cpp
    src/core/WorktreeService.h
    src/core/WorktreeService.cpp
)

target_include_directories(wt_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(wt_core PUBLIC
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::Sql
)

option(BUILD_GUI "Build Qt Widgets GUI application" ON)

if(BUILD_GUI)
    set(PLATFORM_GUI_SOURCES)
    if(APPLE)
        set(APP_ICON_MACOS "${CMAKE_CURRENT_SOURCE_DIR}/resources/AppIcon.icns")
        set_source_files_properties(${APP_ICON_MACOS} PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources"
        )
        list(APPEND PLATFORM_GUI_SOURCES ${APP_ICON_MACOS})
    elseif(WIN32)
        list(APPEND PLATFORM_GUI_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/resources/AppIcon.rc")
    endif()

    qt_add_executable(WorktreeManager
        MACOSX_BUNDLE
        WIN32
        ${PLATFORM_GUI_SOURCES}
        src/main.cpp
        src/ui/MainWindow.h
        src/ui/MainWindow.cpp
        src/ui/WorktreeCard.h
        src/ui/WorktreeCard.cpp
        src/ui/TrayManager.h
        src/ui/TrayManager.cpp
        src/ui/QuickSwitcherPopup.h
        src/ui/QuickSwitcherPopup.cpp
        src/ui/CreateWorktreeDialog.h
        src/ui/CreateWorktreeDialog.cpp
        src/ui/CleanConfirmDialog.h
        src/ui/CleanConfirmDialog.cpp
        src/ui/SettingsDialog.h
        src/ui/SettingsDialog.cpp
        resources/resources.qrc
    )

    target_link_libraries(WorktreeManager PRIVATE wt_core Qt6::Network)

    if(APPLE)
        set_target_properties(WorktreeManager PROPERTIES
            MACOSX_BUNDLE_BUNDLE_NAME "Worktree Manager"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.local.worktree-manager"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_ICON_FILE "AppIcon.icns"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in"
        )
    endif()
endif()

enable_testing()
add_subdirectory(tests)
