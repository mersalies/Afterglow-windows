cmake_minimum_required(VERSION 3.21)
project(afterglow VERSION 0.23.0 LANGUAGES CXX)

# Windows host for Afterglow: the Linux version's QML (in the folder above) on
# plain Qt 6, with the Quickshell modules it uses implemented here.

if(NOT WIN32)
    message(FATAL_ERROR "This is the Windows host. On Linux, Afterglow runs on Quickshell (see PKGBUILD).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Qml Quick Concurrent Network)

qt_add_executable(afterglow WIN32
    src/main.cpp
    src/qs_core.h src/qs_core.cpp
    src/qs_io.h src/qs_io.cpp
    src/qs_mpris.h src/qs_mpris.cpp
    src/win_effects.h src/win_effects.cpp
    src/spectrum.cpp
)

qt_add_resources(afterglow "shim"
    PREFIX "/shim"
    BASE qml
    FILES
        qml/FloatingWindow.qml
        qml/PanelWindow.qml
        qml/PanelAnchors.qml
        qml/Process.qml
        qml/ClippingRectangle.qml
)

target_compile_definitions(afterglow PRIVATE
    QT_NO_KEYWORDS UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
if(MSVC)
    target_compile_options(afterglow PRIVATE /utf-8 /permissive- /bigobj /EHsc /Zc:__cplusplus)
endif()

target_link_libraries(afterglow PRIVATE
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Concurrent Qt6::Network
    dwmapi ole32 shell32 user32 advapi32 windowsapp)

# The app's QML, shaders, fonts and helpers next to the exe, in shell/.
set(AFTERGLOW_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")
add_custom_target(afterglow_shell ALL
    COMMAND ${CMAKE_COMMAND}
        -DSRC=${AFTERGLOW_SOURCE_DIR}
        -DDST=$<TARGET_FILE_DIR:afterglow>/shell
        -P ${CMAKE_CURRENT_SOURCE_DIR}/copy_shell.cmake
    COMMENT "Copying Afterglow QML into shell/"
    VERBATIM)
add_dependencies(afterglow afterglow_shell)
