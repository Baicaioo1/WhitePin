cmake_minimum_required(VERSION 3.24)

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Minimum macOS deployment version" FORCE)
endif()

project(WhitePin VERSION 1.3.14 LANGUAGES CXX)

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    if(APPLE)
        set(CMAKE_OBJCXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    endif()
endif()

if(WIN32)
    enable_language(RC)
elseif(APPLE)
    enable_language(OBJCXX)
endif()

if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    # CMake 4.4 double-encodes MSVC's UTF-8 /showIncludes prefix on Chinese Windows;
    # restore exact UTF-8 bytes emitted by cl.exe so Ninja tracks header dependencies.
    if(CMAKE_CL_SHOWINCLUDES_PREFIX STREQUAL "娉ㄦ剰: 鍖呭惈鏂囦欢:  " OR
       CMAKE_CXX_CL_SHOWINCLUDES_PREFIX STREQUAL "娉ㄦ剰: 鍖呭惈鏂囦欢:  ")
        set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:  ")
        set(CMAKE_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:  ")
    endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

set(WHITEPIN_COMMON_SOURCES
    src/app/single_instance.h
    src/app/settings.h
    src/app/settings.cpp
    src/app/tray_manager.h
    src/app/tray_manager.cpp
    src/app/updater.h
    src/app/updater.cpp
    src/app/update_installer.h
    src/app/update_installer_common.cpp
    src/app/app_controller.h
    src/app/app_controller.cpp
    src/platform/win_capture.h
    src/platform/win_window_detector.h
    src/platform/window_hit_test.cpp
    src/platform/win_hotkey.h
    src/platform/win_window_style.h
    src/platform/platform_permissions.h
    src/platform/win_ocr.h
    src/platform/win_http.h
    src/platform/win_scroll_input.h
    src/ui/theme.h
    src/ui/glass_controls.h
    src/ui/glass_controls.cpp
    src/ui/mac_controls.h
    src/ui/mac_controls.cpp
    src/ui/icon_factory.h
    src/ui/icon_factory.cpp
    src/ui/settings_dialog.h
    src/ui/settings_dialog.cpp
    src/ui/update_dialog.h
    src/ui/update_dialog.cpp
    src/ui/mac_permission_dialog.h
    src/ui/mac_permission_dialog.cpp
    src/annotation/annotation_types.h
    src/annotation/annotation_model.h
    src/annotation/annotation_model.cpp
    src/annotation/text_editor_overlay.h
    src/annotation/text_editor_overlay.cpp
    src/ocr/ocr_text_utils.cpp
    src/ocr/ocr_worker.h
    src/ocr/ocr_worker.cpp
    src/ocr/ocr_overlay_dialog.h
    src/ocr/ocr_overlay_dialog.cpp
    src/capture/color_utils.h
    src/capture/color_utils.cpp
    src/capture/magnifier_widget.h
    src/capture/magnifier_widget.cpp
    src/capture/capture_toolbar.h
    src/capture/capture_toolbar.cpp
    src/capture/capture_overlay.h
    src/capture/capture_overlay.cpp
    src/capture/capture_controller.h
    src/capture/capture_controller.cpp
    src/pin/card_renderer.h
    src/pin/card_renderer.cpp
    src/pin/pin_window.h
    src/pin/pin_window.cpp
    src/pin/pin_manager.h
    src/pin/pin_manager.cpp
    src/scroll/scroll_stitcher.h
    src/scroll/scroll_stitcher.cpp
    src/scroll/scroll_capture_session.h
    src/scroll/scroll_capture_session.cpp
    src/record/record_types.h
    src/record/app_window_picker.h
    src/record/app_window_picker.cpp
    src/record/frame_capturer.h
    src/record/gif_encoder.h
    src/record/gif_encoder.cpp
    src/record/mp4_encoder.h
    src/record/record_session.h
    src/record/record_session.cpp
    src/translate/translator.h
    src/translate/translator.cpp
    src/translate/overlay_translator.h
    src/translate/overlay_translator.cpp
    src/translate/translate_popup.h
    src/translate/translate_popup.cpp
)

if(WIN32)
    set(WHITEPIN_PLATFORM_SOURCES
        src/app/single_instance.cpp
        src/app/update_installer_win.cpp
        src/platform/win_capture.cpp
        src/platform/win_window_detector.cpp
        src/platform/win_hotkey.cpp
        src/platform/win_window_style.cpp
        src/platform/win_permissions.cpp
        src/platform/win_ocr.cpp
        src/platform/win_http.cpp
        src/platform/win_scroll_input.cpp
        src/record/frame_capturer_win.cpp
        src/record/mp4_encoder.cpp
    )
elseif(APPLE)
    set(WHITEPIN_OBJCXX_SOURCES
        src/app/update_installer_mac.mm
        src/platform/mac_permissions.mm
        src/platform/mac_capture.mm
        src/platform/mac_window_detector.mm
        src/platform/mac_hotkey.mm
        src/platform/mac_window_style.mm
        src/platform/mac_ocr.mm
        src/platform/mac_http.mm
        src/platform/mac_scroll_input.mm
        src/record/frame_capturer_mac.mm
        src/record/mp4_encoder_mac.mm
    )
    set_source_files_properties(${WHITEPIN_OBJCXX_SOURCES} PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set(WHITEPIN_PLATFORM_SOURCES
        src/app/single_instance_mac.cpp
        src/platform/mac_coords.h
        ${WHITEPIN_OBJCXX_SOURCES}
    )
endif()

add_library(whitepin_core STATIC
    ${WHITEPIN_COMMON_SOURCES}
    ${WHITEPIN_PLATFORM_SOURCES}
)

target_include_directories(whitepin_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(whitepin_core PUBLIC WHITEPIN_VERSION="${PROJECT_VERSION}")
target_link_libraries(whitepin_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)

if(WIN32)
    target_link_libraries(whitepin_core PUBLIC
        user32
        gdi32
        dwmapi
        ole32
        oleaut32
        shell32
        windowsapp
        winhttp
        mfplat
        mfreadwrite
        mfuuid
        winmm
    )
elseif(APPLE)
    target_link_libraries(whitepin_core PUBLIC
        "-framework Cocoa"
        "-framework Foundation"
        "-framework CoreGraphics"
        "-framework CoreFoundation"
        "-framework ApplicationServices"
        "-framework Carbon"
        "-framework ScreenCaptureKit"
        "-framework Vision"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework CoreVideo"
        "-framework ImageIO"
        "-framework QuartzCore"
        "-framework ServiceManagement"
    )
endif()

if(MSVC)
    target_compile_options(whitepin_core PUBLIC
        /utf-8
        /EHsc
        /W3
        $<$<CONFIG:Release>:/O2 /GL>
    )
    target_link_options(whitepin_core PUBLIC
        $<$<CONFIG:Release>:/LTCG>
    )
endif()

if(WIN32)
    add_executable(WhitePin WIN32
        src/main.cpp
        resources/whitepin.rc
        resources/whitepin.manifest
        resources/whitepin.qrc
    )
elseif(APPLE)
    set(WHITEPIN_MAC_ICON "${CMAKE_CURRENT_SOURCE_DIR}/macos/AppIcon.icns")
    set(WHITEPIN_MAC_BUNDLE_RESOURCES "")
    if(EXISTS "${WHITEPIN_MAC_ICON}")
        set_source_files_properties("${WHITEPIN_MAC_ICON}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
        list(APPEND WHITEPIN_MAC_BUNDLE_RESOURCES "${WHITEPIN_MAC_ICON}")
    endif()
    add_executable(WhitePin MACOSX_BUNDLE
        src/main.cpp
        resources/whitepin.qrc
        ${WHITEPIN_MAC_BUNDLE_RESOURCES}
    )
    set_target_properties(WhitePin PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/macos/Info.plist"
        MACOSX_BUNDLE_BUNDLE_NAME "WhitePin"
        MACOSX_BUNDLE_GUI_IDENTIFIER "local.baicai.whitepin"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    )
else()
    add_executable(WhitePin
        src/main.cpp
        resources/whitepin.qrc
    )
endif()

target_link_libraries(WhitePin PRIVATE whitepin_core)

if(MSVC)
    target_link_options(WhitePin PRIVATE
        $<$<CONFIG:Release>:/LTCG>
    )
endif()

add_executable(whitepin_tests
    tests/test_core.cpp
    resources/whitepin.qrc
)

target_link_libraries(whitepin_tests PRIVATE whitepin_core)

if(MSVC)
    target_link_options(whitepin_tests PRIVATE
        $<$<CONFIG:Release>:/LTCG>
    )
endif()

enable_testing()
add_test(NAME whitepin_tests COMMAND whitepin_tests)
set_tests_properties(whitepin_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
