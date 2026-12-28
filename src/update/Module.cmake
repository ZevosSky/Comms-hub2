# hub_update decides whether a file of a release is genuine. A library of its own, so that the program, the root program of the
# packages, the check in release.yml and the test all ask the same code. Included before hub_options: a test build changes the version.
include_guard(GLOBAL)

add_library(hub_update STATIC src/update/Proof.cpp src/update/Proof.h src/update/Source.cpp src/update/Source.h src/update/Certificate.h
    src/update/authorities.inc)
set_target_properties(hub_update PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(hub_update PUBLIC hub_options Qt6::Core)
if(WIN32)
    target_sources(hub_update PRIVATE src/update/ProofWindows.cpp)
    target_link_libraries(hub_update PRIVATE crypt32 bcrypt)
else()
    find_package(OpenSSL COMPONENTS Crypto QUIET)
    if(OPENSSL_FOUND AND OPENSSL_VERSION VERSION_GREATER_EQUAL 3)
        target_sources(hub_update PRIVATE src/update/ProofOpenSsl.cpp)
        target_link_libraries(hub_update PRIVATE OpenSSL::Crypto)
    else()
        target_sources(hub_update PRIVATE src/update/ProofNone.cpp)
        message(STATUS "No headers of OpenSSL 3: this build only tells of a new version and cannot check it")
    endif()
endif()

# For release.yml, never shipped. Built by name.
add_executable(update-check EXCLUDE_FROM_ALL src/update/tools/check.cpp)
target_link_libraries(update-check PRIVATE hub_update)

# For the .deb and the .rpm: installs a newer version as root, see there. Built by name.
if(NOT WIN32)
    add_executable(install-update EXCLUDE_FROM_ALL src/update/root/install-update.cpp)
    target_link_libraries(install-update PRIVATE hub_update)
endif()

# Tests of whole updates need releases that GitHub has not made. A folder with authority.der (see tests/update/make_proof.py) and
# source.txt, two lines: the version that this build says it has, and the address of its server, such as http://127.0.0.1:8123.
# Only here can that be put in: a program that is finished has no way to it.
set(COMMSHUB_UPDATE_TEST "" CACHE PATH "For tests only: a folder that names another source of updates")
if(COMMSHUB_UPDATE_TEST)
    if("$ENV{COMMSHUB_RELEASE}" STREQUAL "1")
        message(FATAL_ERROR "COMMSHUB_UPDATE_TEST does not go with a release: that program would trust a key made for tests.")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${COMMSHUB_UPDATE_TEST}/authority.der" "${COMMSHUB_UPDATE_TEST}/source.txt")
    file(READ "${COMMSHUB_UPDATE_TEST}/authority.der" test_authority HEX)
    file(STRINGS "${COMMSHUB_UPDATE_TEST}/source.txt" test_source)
    list(GET test_source 0 test_version)
    list(GET test_source 1 test_address)
    if(NOT test_version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$" OR NOT test_address MATCHES "^http://127\\.0\\.0\\.1:[0-9]+$")
        message(FATAL_ERROR "${COMMSHUB_UPDATE_TEST}/source.txt has to hold a version and http://127.0.0.1:<port>")
    endif()
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/update-test/TestSource.inc"
        CONTENT "constexpr char TestAddress[] = \"@test_address@\";\nconstexpr char TestAuthority[] = \"@test_authority@\";\n" @ONLY)
    target_include_directories(hub_update PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/update-test")
    target_compile_definitions(hub_update PRIVATE COMMSHUB_UPDATE_TEST)
    set(PROJECT_VERSION "${test_version}") # What hub_options hands to all parts of the program.
    message(WARNING "This build takes its updates from ${test_address} and trusts a key made for tests. Never give it to anybody.")
endif()
