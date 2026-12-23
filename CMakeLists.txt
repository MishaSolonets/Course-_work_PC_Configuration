cmake_minimum_required(VERSION 3.19)
project(Course_work_PC_Configuration LANGUAGES CXX)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Widgets Svg)

qt_standard_project_setup()

qt_add_executable(Course_work_PC_Configuration
    WIN32 MACOSX_BUNDLE
    main.cpp
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui
    core/WmiClient.cpp
    core/WmiClient.h
    core/SystemInfoTypes.h
    core/SystemInfoCollector.h
    core/SystemInfoCollector.cpp
    assets/icon.rc
    core/SharedIoctl.h
    core/KernelDriverClient.h
    core/KernelDriverClient.cpp
    StressTestWidget.h
    StressTestWidget.cpp
    core/SharedIoctl.h
    core/KernelDriverClient.h
    core/KernelDriverClient.cpp
    StressTestWidget.h
    StressTestWidget.cpp
)

qt_add_resources(Course_work_PC_Configuration "app_styles"
    PREFIX "/"
    FILES
        styles/dark_theme.qss
        assets/icon.ico
        assets/icons/summary.svg
        assets/icons/cpu.svg
        assets/icons/memory-stick.svg
        assets/icons/gpu.svg
        assets/icons/hard-drive.svg
        assets/icons/network.svg
        assets/icons/motherboard.svg
        assets/icons/file-text-sparkles.svg
        assets/assistant.png
)
target_link_libraries(Course_work_PC_Configuration
    PRIVATE
        Qt::Core
        Qt::Widgets
        Qt::Svg
        wbemuuid
        ole32
        oleaut32
        dxgi
        iphlpapi
        ws2_32
        pdh
        advapi32
)

include(GNUInstallDirs)

install(TARGETS Course_work_PC_Configuration
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

qt_generate_deploy_app_script(
    TARGET Course_work_PC_Configuration
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})
