cmake_minimum_required(VERSION 3.21)
project(CommsHub VERSION 2.0.0 LANGUAGES CXX DESCRIPTION "Your messaging apps in one light window")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(WIN32)
    set(default_engine webview2)
else()
    set(default_engine qtwebengine)
endif()
set(COMMSHUB_ENGINE ${default_engine} CACHE STRING "Web engine: webview2 (Windows), qtwebengine (Linux) or none (shell only)")
set_property(CACHE COMMSHUB_ENGINE PROPERTY STRINGS webview2 qtwebengine none)
set(COMMSHUB_WEBVIEW2_SDK "" CACHE PATH "Unpacked Microsoft.Web.WebView2 NuGet package (webview2 engine only)")
option(COMMSHUB_SANITIZE "Build with AddressSanitizer, LeakSanitizer and UBSan (GCC or Clang)" OFF)
option(COMMSHUB_WERROR "Treat warnings as errors" OFF)
# Input methods, screen readers and graphics drivers load their code into this process, and all of it has to agree. So this stays
# off until it has been tried with them on a real Windows.
option(COMMSHUB_CET "Visual C++: the processor guards return addresses (/CETCOMPAT)" OFF)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network Svg)
find_package(Qt6 COMPONENTS Test DBus QUIET)
if(COMMSHUB_ENGINE STREQUAL "qtwebengine")
    find_package(Qt6WebEngineWidgets REQUIRED)
    find_package(Qt6 REQUIRED COMPONENTS PrintSupport Quick QuickWidgets)
endif()

# Said here and not left to the compiler's default.
include(CheckPIESupported)
check_pie_supported()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(src/update/Module.cmake OPTIONAL)

add_library(hub_options INTERFACE)
target_include_directories(hub_options INTERFACE src)
target_compile_definitions(hub_options INTERFACE
    COMMSHUB_VERSION="${PROJECT_VERSION}"
    QT_NO_CAST_TO_ASCII QT_NO_FOREACH QT_NO_URL_CAST_FROM_STRING QT_DISABLE_DEPRECATED_UP_TO=0x060800
    $<$<BOOL:${WIN32}>:UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN>)
if(MSVC)
    target_compile_options(hub_options INTERFACE /W4 /permissive- /utf-8 /guard:cf /sdl $<$<BOOL:${COMMSHUB_WERROR}>:/WX>)
    target_link_options(hub_options INTERFACE /guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT $<$<BOOL:${COMMSHUB_CET}>:/CETCOMPAT>)
    target_compile_options(hub_options INTERFACE $<$<CONFIG:Release>:/Z7>) # For comms-hub.pdb, see below.
else()
    target_compile_options(hub_options INTERFACE -Wall -Wextra -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual
        $<$<BOOL:${COMMSHUB_WERROR}>:-Werror>)
    if(COMMSHUB_SANITIZE)
        target_compile_options(hub_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(hub_options INTERFACE -fsanitize=address,undefined)
    elseif(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        # packaging/check-protections.py looks for these in the finished program.
        target_compile_options(hub_options INTERFACE -fstack-protector-strong -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -D_GLIBCXX_ASSERTIONS)
        if(NOT WIN32)
            include(CheckCXXCompilerFlag)
            foreach(flag IN ITEMS -fstack-clash-protection -fcf-protection) # Not every processor has the second one.
                string(MAKE_C_IDENTIFIER "COMMSHUB_HAS${flag}" has_flag)
                check_cxx_compiler_flag(${flag} ${has_flag})
                target_compile_options(hub_options INTERFACE $<$<BOOL:${${has_flag}}>:${flag}>)
            endforeach()
        endif()
    endif()
    if(NOT WIN32)
        target_link_options(hub_options INTERFACE -Wl,-z,relro,-z,now -Wl,--as-needed)
    endif()
endif()

# Each folder is one static library; new .cpp files are picked up when CMake runs again.
file(GLOB core_sources CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
set_source_files_properties(src/core/Version.cpp PROPERTIES COMPILE_DEFINITIONS COMMSHUB_VERSION="${PROJECT_VERSION}")
set(update_state src/update/State.cpp src/update/State.h src/update/Disk.cpp src/update/Disk.h) # Without Qt. The starter for Windows has them as well.
add_library(hub_core STATIC ${core_sources} ${update_state} src/update/Copy.cpp src/update/Copy.h src/engine/WebView.h)
target_link_libraries(hub_core PUBLIC hub_options Qt6::Core Qt6::Gui Qt6::Network Qt6::Svg)
set_target_properties(hub_core PROPERTIES LINKER_LANGUAGE CXX)
if(WIN32)
    target_link_libraries(hub_core PUBLIC shell32 ole32)
endif()

# What X11 has and Qt does not offer is asked on Qt's own connection to the X server, and once before Qt starts.
add_library(hub_xcb INTERFACE)
if(NOT WIN32)
    find_path(COMMSHUB_XCB_HEADERS xcb/xcb.h REQUIRED)
    find_library(COMMSHUB_XCB_LIBRARY xcb REQUIRED)
    mark_as_advanced(COMMSHUB_XCB_HEADERS COMMSHUB_XCB_LIBRARY)
    target_include_directories(hub_xcb SYSTEM INTERFACE ${COMMSHUB_XCB_HEADERS})
    target_link_libraries(hub_xcb INTERFACE ${COMMSHUB_XCB_LIBRARY})
endif()

# The dialog windows that the engine, the shell and the application share.
file(GLOB box_sources CONFIGURE_DEPENDS src/boxes/*.cpp src/boxes/*.h)
if(WIN32)
    list(FILTER box_sources EXCLUDE REGEX "/X11[^/]*$")
endif()
add_library(hub_boxes STATIC ${box_sources})
set_target_properties(hub_boxes PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(hub_boxes PUBLIC hub_core Qt6::Widgets PRIVATE hub_xcb)

# What the program asks of the desktop about screens and the place of its windows. In dock/, a name that begins with X11,
# Wayland, Layer or Windows is a file for that system only.
file(GLOB platform_sources CONFIGURE_DEPENDS src/platform/*.cpp src/platform/*.h src/platform/dock/*.cpp src/platform/dock/*.h)
if(WIN32)
    list(FILTER platform_sources EXCLUDE REGEX "/dock/(X11|Wayland|Layer)[^/]*$")
else()
    list(FILTER platform_sources EXCLUDE REGEX "/dock/Windows[^/]*$")
endif()
add_library(hub_platform STATIC ${platform_sources})
set_target_properties(hub_platform PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(hub_platform PUBLIC hub_boxes)
if(WIN32)
    target_link_libraries(hub_platform PUBLIC user32 shell32)
else()
    target_link_libraries(hub_platform PRIVATE hub_xcb)
    include(src/platform/dock/layer/Module.cmake OPTIONAL)
endif()

file(GLOB engine_sources CONFIGURE_DEPENDS src/engine/${COMMSHUB_ENGINE}/*.cpp src/engine/${COMMSHUB_ENGINE}/*.h src/engine/common/*.cpp src/engine/common/*.h)
add_library(hub_engine STATIC ${engine_sources} src/engine/Engine.h)
set_target_properties(hub_engine PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(hub_engine PUBLIC hub_platform)
if(COMMSHUB_ENGINE STREQUAL "qtwebengine")
    target_link_libraries(hub_engine PRIVATE Qt6::WebEngineWidgets Qt6::PrintSupport Qt6::Quick Qt6::QuickWidgets)
    if(COMMSHUB_SANITIZE) # The engine's own classes carry no type information, which this one check needs.
        set_source_files_properties(src/engine/qtwebengine/FrameGate.cpp PROPERTIES COMPILE_OPTIONS -fno-sanitize=vptr)
    endif()
    file(STRINGS packaging/engine-minimum.txt minimum REGEX "^[0-9]")
    string(REPLACE " " ";" minimum "${minimum}")
    list(GET minimum 0 engine_fixes)
    list(GET minimum 1 engine_built)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS packaging/engine-minimum.txt)
    target_compile_definitions(hub_engine PRIVATE COMMSHUB_ENGINE_FIXES="${engine_fixes}" COMMSHUB_ENGINE_BUILT="${engine_built}")
    # Most builds of the engine come without it, and those cannot share a screen on Wayland. The engine itself does not say so.
    get_target_property(engine_lacks Qt6::WebEngineCore QT_DISABLED_PRIVATE_FEATURES)
    if("webengine_webrtc_pipewire" IN_LIST engine_lacks)
        target_compile_definitions(hub_engine PUBLIC COMMSHUB_NO_PIPEWIRE)
    endif()
    # The packages' own program for page processes. It is of use only where root has installed it, see there. As seen from the
    # folder of the program, which looks for it nowhere else.
    set(helper_folder ../libexec/comms-hub-native)
    target_compile_definitions(hub_engine PUBLIC COMMSHUB_HELPER="${helper_folder}/QtWebEngineProcess")
    add_executable(page_process src/engine/qtwebengine/helper/main.cpp)
    set_target_properties(page_process PROPERTIES OUTPUT_NAME QtWebEngineProcess RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/page_process)
    target_link_libraries(page_process PRIVATE Qt6::WebEngineCore)
    target_compile_options(page_process PRIVATE -Wall -Wextra $<$<BOOL:${COMMSHUB_WERROR}>:-Werror>) # Not the sanitizers: it runs in the sandbox.
    target_link_options(page_process PRIVATE -Wl,-z,relro,-z,now)
elseif(COMMSHUB_ENGINE STREQUAL "webview2")
    if(NOT EXISTS "${COMMSHUB_WEBVIEW2_SDK}/build/native/include/WebView2.h")
        message(FATAL_ERROR "Set COMMSHUB_WEBVIEW2_SDK to an unpacked Microsoft.Web.WebView2 package (see README.md).")
    endif()
    target_include_directories(hub_engine SYSTEM PRIVATE "${COMMSHUB_WEBVIEW2_SDK}/build/native/include")
    if(MINGW)
        target_include_directories(hub_engine SYSTEM PRIVATE cmake/mingw)
    endif()
    target_link_libraries(hub_engine PRIVATE ole32 shlwapi version crypt32)
endif()

file(GLOB ui_sources CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h src/ui/*/*.cpp src/ui/*/*.h)
add_library(hub_ui STATIC ${ui_sources})
set_target_properties(hub_ui PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(hub_ui PUBLIC hub_platform Qt6::Svg)
if(WIN32)
    target_link_libraries(hub_ui PUBLIC user32 dwmapi ole32)
endif()

file(GLOB app_sources CONFIGURE_DEPENDS src/app/*.cpp src/app/*.h)
list(FILTER app_sources EXCLUDE REGEX "/main\\.cpp$")
add_library(hub_app STATIC ${app_sources})
set_target_properties(hub_app PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(hub_app PUBLIC hub_ui hub_engine Qt6::Network)
if(TARGET Qt6::DBus AND NOT WIN32)
    target_link_libraries(hub_app PUBLIC Qt6::DBus)
    target_compile_definitions(hub_app PUBLIC COMMSHUB_DBUS)
endif()
if(WIN32)
    target_link_libraries(hub_app PUBLIC ole32 shell32 psapi dwmapi advapi32)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/main.cpp")
    set(main_sources src/app/main.cpp resources/resources.qrc)
    if(WIN32)
        list(APPEND main_sources packaging/windows/comms-hub.rc)
    endif()
    add_executable(comms-hub WIN32 ${main_sources})
    target_link_libraries(comms-hub PRIVATE hub_app)
    if(TARGET page_process)
        add_dependencies(comms-hub page_process)
    endif()
    if(MSVC)
        # The .rc file carries our manifest. The linker's own would be a second one with the same number, which is an error.
        target_link_options(comms-hub PRIVATE /MANIFEST:NO)
        # Names for the stack of a crash, in a file of their own that is not shipped. The rest keeps the program as it was.
        target_link_options(comms-hub PRIVATE "$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO;/PDBALTPATH:%_PDB%>")
    endif()
    if(COMMSHUB_ENGINE STREQUAL "webview2")
        # Loaded only from the program's own folder, and at run time, so windeployqt cannot know about it.
        set(webview2_loader "${COMMSHUB_WEBVIEW2_SDK}/build/native/x64/WebView2Loader.dll")
        add_custom_command(TARGET comms-hub POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${webview2_loader}" "$<TARGET_FILE_DIR:comms-hub>")
    endif()
    include(packaging/Install.cmake OPTIONAL)
endif()

# These ask the real Edge and the real Windows what no documentation says; see .github/workflows/windows-lab.yml. Neither part of
# the app nor tests, so they are built only by name: cmake --build build --target webview2_lab
if(WIN32 AND COMMSHUB_ENGINE STREQUAL "webview2")
    foreach(lab webview2_lab disk_lab access_lab hardening_lab)
        add_executable(${lab} EXCLUDE_FROM_ALL tests/lab/${lab}.cpp)
        target_link_libraries(${lab} PRIVATE hub_options Qt6::Core Qt6::Gui Qt6::Network ole32 user32 gdi32 psapi winmm
            advapi32 bcrypt crypt32 shell32 urlmon ws2_32)
        target_include_directories(${lab} SYSTEM PRIVATE "${COMMSHUB_WEBVIEW2_SDK}/build/native/include")
        if(MINGW)
            target_include_directories(${lab} SYSTEM PRIVATE cmake/mingw)
        endif()
        add_custom_command(TARGET ${lab} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${COMMSHUB_WEBVIEW2_SDK}/build/native/x64/WebView2Loader.dll" "$<TARGET_FILE_DIR:${lab}>")
    endforeach()
endif()

include(CTest)
if(WIN32 AND BUILD_TESTING)
    include(tests/windows/DesktopTest.cmake OPTIONAL)
endif()
if(BUILD_TESTING AND TARGET Qt6::Test)
    # For tests/Screens.h. Not every package of Qt has this header; without it the tests that need it are skipped.
    find_path(COMMSHUB_QPA_HEADERS qpa/qplatformnativeinterface.h PATHS ${Qt6Gui_INCLUDE_DIRS} PATH_SUFFIXES ${Qt6Gui_VERSION}/QtGui NO_DEFAULT_PATH)
    mark_as_advanced(COMMSHUB_QPA_HEADERS)
    file(GLOB test_sources CONFIGURE_DEPENDS tests/tst_*.cpp)
    foreach(source IN LISTS test_sources)
        get_filename_component(name ${source} NAME_WE)
        add_executable(${name} ${source} resources/resources.qrc)
        target_include_directories(${name} PRIVATE tests)
        if(COMMSHUB_QPA_HEADERS)
            target_include_directories(${name} SYSTEM PRIVATE ${COMMSHUB_QPA_HEADERS})
        endif()
        # tst_core_* needs only hub_core, tst_update_* hub_update, tst_ui_* the widgets, tst_app_* everything.
        if(name MATCHES "^tst_app_")
            target_link_libraries(${name} PRIVATE hub_app Qt6::Test)
        elseif(name MATCHES "^tst_engine_")
            target_link_libraries(${name} PRIVATE hub_engine Qt6::Test)
            if(TARGET Qt6::WebEngineWidgets) # One test changes a setting that the app has no reason to change.
                target_link_libraries(${name} PRIVATE Qt6::WebEngineWidgets Qt6::Quick)
            endif()
            if(COMMSHUB_ENGINE STREQUAL "webview2") # One test plays the part of Edge.
                target_include_directories(${name} SYSTEM PRIVATE "${COMMSHUB_WEBVIEW2_SDK}/build/native/include" $<$<BOOL:${MINGW}>:${CMAKE_CURRENT_SOURCE_DIR}/cmake/mingw>)
            endif()
        elseif(name MATCHES "^tst_ui_")
            target_link_libraries(${name} PRIVATE hub_ui hub_xcb Qt6::Test)
        elseif(name MATCHES "^tst_update_")
            target_link_libraries(${name} PRIVATE hub_update Qt6::Test)
        else()
            target_link_libraries(${name} PRIVATE hub_core Qt6::Test)
        endif()
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES TIMEOUT 300)
        if(name MATCHES "^tst_engine_|^tst_app_")
            # These need a display for everything they can test, a user other than root, and Chromium's own one-time
            # allocations left out of the leak report.
            set_tests_properties(${name} PROPERTIES ENVIRONMENT "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/lsan.supp")
        elseif(name STREQUAL "tst_ui_x11")                  # Takes the X server that is there, or skips itself.
            set_tests_properties(${name} PROPERTIES ENVIRONMENT "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/lsan.supp")
        else()
            set_tests_properties(${name} PROPERTIES ENVIRONMENT
                                 "QT_QPA_PLATFORM=offscreen;LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/lsan.supp")
        endif()
    endforeach()
endif()
