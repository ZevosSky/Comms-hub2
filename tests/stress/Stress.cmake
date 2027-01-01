# The program that clicks at random, and what it needs. Not part of "all", not a ctest and not in the packages: a run takes
# as long as one wants. "ninja stress" builds it; tools/stress.py runs it.
add_executable(stress EXCLUDE_FROM_ALL resources/resources.qrc
    tests/stress/main.cpp
    tests/stress/Actions.cpp
    tests/stress/Checks.cpp
    tests/stress/ConfigDiff.cpp
    tests/stress/Controls.cpp
    tests/stress/Life.cpp
    tests/stress/LoopWatch.cpp
    tests/stress/PaintChecks.cpp
    tests/stress/Presses.cpp
    tests/stress/Run.cpp
    tests/stress/ScreenSize.cpp
    tests/stress/State.cpp
    tests/stress/Step.cpp
    tests/stress/Tour.cpp
    tests/stress/Trace.cpp
    tests/stress/WayHome.cpp
    tests/stress/World.cpp
    tests/stress/input/Player.cpp
    tests/stress/input/QtInput.cpp
    tests/stress/pages/FakePages.cpp
    tests/stress/pages/WebPages.cpp)
target_include_directories(stress PRIVATE tests/stress tests)
target_link_libraries(stress PRIVATE hub_app Qt6::Test)
if(COMMSHUB_QPA_HEADERS)
    target_include_directories(stress SYSTEM PRIVATE ${COMMSHUB_QPA_HEADERS})
endif()

# The mouse and the keyboard of the system: SendInput on Windows, XTEST on X11. Without either only the way through Qt is left.
if(WIN32)
    target_sources(stress PRIVATE tests/stress/input/WindowsInput.cpp)
    target_link_libraries(stress PRIVATE user32 psapi dwmapi)
else()
    find_path(COMMSHUB_XTEST_HEADERS xcb/xtest.h)
    find_library(COMMSHUB_XTEST_LIBRARY xcb-xtest)
    mark_as_advanced(COMMSHUB_XTEST_HEADERS COMMSHUB_XTEST_LIBRARY)
    if(TARGET hub_xcb AND COMMSHUB_XTEST_HEADERS AND COMMSHUB_XTEST_LIBRARY)
        target_sources(stress PRIVATE tests/stress/input/X11Input.cpp)
        target_include_directories(stress SYSTEM PRIVATE ${COMMSHUB_XTEST_HEADERS})
        target_link_libraries(stress PRIVATE hub_xcb ${COMMSHUB_XTEST_LIBRARY})
    else()
        target_sources(stress PRIVATE tests/stress/input/NoSystemInput.cpp)
    endif()
endif()

# Built by name as well: the program that opens the sign-in pages for .github/workflows/linux-lab.yml.
if(TARGET Qt6::WebEngineWidgets)
    add_executable(pages_lab EXCLUDE_FROM_ALL tests/lab/pages_lab.cpp resources/resources.qrc)
    target_link_libraries(pages_lab PRIVATE hub_engine Qt6::WebEngineWidgets)

    # Brings about a freeze inside Qt WebEngine. tests/lab/freeze_lab.py runs it in all its ways.
    add_executable(freeze_lab EXCLUDE_FROM_ALL tests/lab/freeze_lab.cpp tests/stress/LoopWatch.cpp resources/resources.qrc)
    target_include_directories(freeze_lab PRIVATE tests/stress)
    target_link_libraries(freeze_lab PRIVATE hub_engine Qt6::WebEngineWidgets Qt6::Test ${CMAKE_DL_LIBS})
endif()
