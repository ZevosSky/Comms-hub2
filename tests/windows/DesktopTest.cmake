# The test that drives the packed program on a real desktop of Windows. Not part of "all" and not a ctest: it changes the
# resolution and moves the mouse. The folder it comes in is not the program's, so it brings no library along.
add_executable(desktop-test EXCLUDE_FROM_ALL tests/windows/desktop_test.cpp)
target_compile_definitions(desktop-test PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(desktop-test PRIVATE $<IF:$<BOOL:${MSVC}>,/W4;/permissive-;/utf-8,-Wall;-Wextra>)
target_link_options(desktop-test PRIVATE $<$<BOOL:${MINGW}>:-municode;-static>)
target_link_libraries(desktop-test PRIVATE gdiplus dwmapi ole32 oleaut32 shell32 ws2_32 psapi advapi32 uuid user32 gdi32)
set_target_properties(desktop-test PROPERTIES AUTOMOC OFF AUTORCC OFF AUTOUIC OFF MSVC_RUNTIME_LIBRARY MultiThreaded)

# For tests/windows/update.ps1.
add_library(broken_update SHARED EXCLUDE_FROM_ALL tests/windows/broken_update.cpp)
target_link_options(broken_update PRIVATE $<$<BOOL:${MINGW}>:-static>)
set_target_properties(broken_update PROPERTIES PREFIX "" AUTOMOC OFF AUTORCC OFF AUTOUIC OFF MSVC_RUNTIME_LIBRARY MultiThreaded)
