# libdocklayer.so, the dock's part for Wayland desktops with wlr-layer-shell. A module of its own, because it uses Qt's private
# headers and so fits one version of Qt. The program builds and runs without it, and says then why the dock is not there. WeChat, which
# it starts, may have to stay behind other windows then.
# Included by the main CMakeLists.txt, so paths count from the top folder.
set(layer_folder ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/dock/layer)
# Where the program looks for it, and nowhere else. Beside itself, which holds for a build and for the bundle; a package for
# /usr sets ../lib/comms-hub-native, since programs only belong into /usr/bin.
set(COMMSHUB_DOCK_MODULE_DIR "." CACHE STRING "Folder of libdocklayer.so, as seen from the folder of the program")

# Program and module must agree on more than Qt: on the header between them. Its fingerprint says so without anybody's care.
file(SHA256 ${layer_folder}/LayerShell.h layer_header)
string(SUBSTRING ${layer_header} 0 16 layer_header)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${layer_folder}/LayerShell.h)
target_compile_definitions(hub_platform PRIVATE COMMSHUB_LAYER_HEADER="${layer_header}" COMMSHUB_DOCK_MODULE_DIR="${COMMSHUB_DOCK_MODULE_DIR}")

# The stage is not there on Windows, so its test is not with those that are built everywhere. It does not need the module.
# CTest is included later, and until then its switch has no value.
set(layer_tests OFF)
if((BUILD_TESTING OR NOT DEFINED BUILD_TESTING) AND TARGET Qt6::Test)
    set(layer_tests ON)
    set(layer_suppressions "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/lsan.supp")
    find_path(COMMSHUB_QPA_HEADERS qpa/qplatformnativeinterface.h PATHS ${Qt6Gui_INCLUDE_DIRS} PATH_SUFFIXES ${Qt6Gui_VERSION}/QtGui NO_DEFAULT_PATH)
    add_executable(tst_ui_layerstage tests/wayland/tst_ui_layerstage.cpp)
    target_include_directories(tst_ui_layerstage PRIVATE tests)
    if(COMMSHUB_QPA_HEADERS)
        target_include_directories(tst_ui_layerstage SYSTEM PRIVATE ${COMMSHUB_QPA_HEADERS})
    endif()
    target_link_libraries(tst_ui_layerstage PRIVATE hub_platform hub_boxes Qt6::Test)
    add_test(NAME tst_ui_layerstage COMMAND tst_ui_layerstage)
    set_tests_properties(tst_ui_layerstage PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;${layer_suppressions}")
endif()

set(QT_NO_PRIVATE_MODULE_WARNING ON)                        # That it fits one version only is known, see above.
find_package(Qt6WaylandClient QUIET)
if(NOT TARGET Qt6::WaylandClientPrivate)                    # A package of its own since Qt 6.9.
    find_package(Qt6WaylandClientPrivate QUIET)
endif()
unset(QT_NO_PRIVATE_MODULE_WARNING)
# The packages of some distributions have the target without the headers.
find_path(COMMSHUB_WAYLAND_HEADERS private/qwaylandwindow_p.h PATHS ${Qt6WaylandClient_INCLUDE_DIRS}
    PATH_SUFFIXES ${Qt6WaylandClient_VERSION}/QtWaylandClient NO_DEFAULT_PATH)
find_program(COMMSHUB_WAYLAND_SCANNER wayland-scanner)
mark_as_advanced(COMMSHUB_WAYLAND_HEADERS COMMSHUB_WAYLAND_SCANNER)
set(layer_missing)
if(NOT TARGET Qt6::WaylandClientPrivate OR NOT COMMSHUB_WAYLAND_HEADERS)
    list(APPEND layer_missing "Qt's private Wayland headers")
endif()
if(NOT COMMSHUB_WAYLAND_SCANNER)
    list(APPEND layer_missing "wayland-scanner")
endif()
if(layer_missing)
    list(JOIN layer_missing " and " layer_missing)
    message(STATUS "Dock mode on Wayland is not built: ${layer_missing} not found (Debian, Ubuntu: qt6-base-private-dev libwayland-dev)")
    return()
endif()

set(layer_generated ${CMAKE_CURRENT_BINARY_DIR}/layer)
file(MAKE_DIRECTORY ${layer_generated})
set(layer_protocols)
foreach(protocol wlr-layer-shell-unstable-v1 wlr-foreign-toplevel-management-unstable-v1 xdg-activation-v1 xdg-shell)
    set(xml ${layer_folder}/${protocol}.xml)
    set(out ${layer_generated}/${protocol})
    add_custom_command(OUTPUT ${out}-client.h ${out}-code.h DEPENDS ${xml} VERBATIM
        COMMAND ${COMMSHUB_WAYLAND_SCANNER} client-header ${xml} ${out}-client.h
        COMMAND ${COMMSHUB_WAYLAND_SCANNER} private-code ${xml} ${out}-code.h)
    list(APPEND layer_protocols ${out}-client.h ${out}-code.h)
endforeach()

add_library(docklayer MODULE ${layer_folder}/LayerShell.cpp ${layer_folder}/LayerShell.h ${layer_folder}/FilmWatch.cpp ${layer_folder}/FilmWatch.h ${layer_folder}/Protocols.cpp
    ${layer_folder}/Protocols.h ${layer_folder}/StartToken.cpp ${layer_protocols})
set_target_properties(docklayer PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
set_source_files_properties(${layer_protocols} PROPERTIES SKIP_AUTOMOC ON)
target_include_directories(docklayer SYSTEM PRIVATE ${layer_generated})
target_compile_definitions(docklayer PRIVATE COMMSHUB_LAYER_HEADER="${layer_header}")
target_link_libraries(docklayer PRIVATE hub_options Qt6::Gui Qt6::WaylandClientPrivate)
add_dependencies(hub_platform docklayer)                    # Whoever builds the program gets its module, too.

# The module against a small desktop, which needs the other half of the Wayland library.
find_path(COMMSHUB_WAYLAND_SERVER wayland-server.h HINTS ${Qt6WaylandClient_INCLUDE_DIRS} ${CMAKE_PREFIX_PATH} PATH_SUFFIXES include)
find_library(COMMSHUB_WAYLAND_SERVER_LIBRARY wayland-server)
mark_as_advanced(COMMSHUB_WAYLAND_SERVER COMMSHUB_WAYLAND_SERVER_LIBRARY)
if(layer_tests AND COMMSHUB_WAYLAND_SERVER AND COMMSHUB_WAYLAND_SERVER_LIBRARY)
    foreach(protocol wlr-layer-shell-unstable-v1 wlr-foreign-toplevel-management-unstable-v1 xdg-activation-v1 xdg-shell)
        add_custom_command(OUTPUT ${layer_generated}/${protocol}-server.h DEPENDS ${layer_folder}/${protocol}.xml VERBATIM
            COMMAND ${COMMSHUB_WAYLAND_SCANNER} server-header ${layer_folder}/${protocol}.xml ${layer_generated}/${protocol}-server.h)
        list(APPEND layer_protocols ${layer_generated}/${protocol}-server.h)
    endforeach()
    add_executable(tst_ui_layershell tests/wayland/tst_ui_layershell.cpp tests/wayland/Desktop.cpp tests/wayland/Desktop.h ${layer_protocols})
    set_source_files_properties(${layer_protocols} PROPERTIES SKIP_AUTOMOC ON)
    target_include_directories(tst_ui_layershell SYSTEM PRIVATE ${layer_generated} ${COMMSHUB_WAYLAND_SERVER})
    target_compile_definitions(tst_ui_layershell PRIVATE COMMSHUB_DOCK_MODULE_DIR="${COMMSHUB_DOCK_MODULE_DIR}")
    target_link_libraries(tst_ui_layershell PRIVATE hub_platform hub_boxes Qt6::Test Qt6::WaylandClientPrivate ${COMMSHUB_WAYLAND_SERVER_LIBRARY})
    add_dependencies(tst_ui_layershell docklayer)
    add_test(NAME tst_ui_layershell COMMAND tst_ui_layershell)
    set_tests_properties(tst_ui_layershell PROPERTIES TIMEOUT 300 ENVIRONMENT "${layer_suppressions}")
endif()
