cmake_minimum_required(VERSION 3.21)

project(sysmon_widget VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Quick QuickControls2)

qt_standard_project_setup(REQUIRES 6.5)

qt_add_executable(sysmon_widget
    main.cpp
)

qt_add_qml_module(sysmon_widget
    URI SysMon
    VERSION 1.0
    QML_FILES
        Main.qml
    SOURCES
        SystemMonitor.h
        SystemMonitor.cpp
        ProcessListModel.h
        ProcessListModel.cpp
        ScreenHelper.h
        ScreenHelper.cpp
        PopupHelper.h
        PopupHelper.cpp
)

target_link_libraries(sysmon_widget PRIVATE
    Qt6::Quick
    Qt6::QuickControls2
)

if(WIN32)
    target_link_libraries(sysmon_widget PRIVATE powrprof pdh)
endif()

set_target_properties(sysmon_widget PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
)

# ---------------------------------------------------------------- иконка

# Иконка в ресурсах Qt: из неё берётся значок окна (файловый менеджер,
# переключатель окон). Значок самого .exe на Windows вшивается через .rc.
qt_add_resources(sysmon_widget "app_icon"
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    FILES
        assets/icon.png
)

if(WIN32)
    enable_language(RC)
    # windres ищет файл иконки относительно каталога сборки, поэтому путь
    # подставляется абсолютным.
    set(APP_ICON_ICO "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico")
    configure_file(assets/icon.rc.in "${CMAKE_CURRENT_BINARY_DIR}/icon.rc" @ONLY)
    target_sources(sysmon_widget PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/icon.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/icon.rc" PROPERTIES
        OBJECT_DEPENDS "${APP_ICON_ICO}"
    )
endif()

include(GNUInstallDirs)
install(TARGETS sysmon_widget
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

qt_generate_deploy_qml_app_script(
    TARGET sysmon_widget
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})
