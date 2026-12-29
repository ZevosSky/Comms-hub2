# `cmake --install` for a build against the system's own Qt (distribution packagers).
if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(TARGETS comms-hub RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(TARGET comms-hub-vault)                              # Nobody starts it by hand. The program looks for it there.
        cmake_path(SET vault_place NORMALIZE "${CMAKE_INSTALL_BINDIR}/../lib/comms-hub-native")
        install(TARGETS comms-hub-vault RUNTIME DESTINATION ${vault_place})
    endif()
    install(FILES packaging/linux/com.garyyang.commshub.native.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES resources/icon.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME com.garyyang.commshub.native.svg)
    # The fonts inside the program ask for their licence to come along.
    install(FILES packaging/licenses/OFL-BarlowCondensed.txt packaging/licenses/OFL-HankenGrotesk.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/comms-hub-native)
    # Nobody but its owner, root, may read this one: that is what it is there for.
    if(TARGET page_process)
        cmake_path(SET helper_place NORMALIZE "${CMAKE_INSTALL_BINDIR}/${helper_folder}")
        install(TARGETS page_process RUNTIME DESTINATION ${helper_place}
            PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_EXECUTE WORLD_EXECUTE)
    endif()
    # The dock on Wayland fits one version of Qt. A component of its own can become a package of its own.
    if(TARGET docklayer)
        cmake_path(SET module_folder NORMALIZE "${CMAKE_INSTALL_BINDIR}/${COMMSHUB_DOCK_MODULE_DIR}")
        install(TARGETS docklayer LIBRARY DESTINATION ${module_folder} COMPONENT dock-wayland)
        install(FILES packaging/licenses/wayland-protocols.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/comms-hub-native-dock-wayland
            COMPONENT dock-wayland)
    endif()
elseif(WIN32)
    install(TARGETS comms-hub ${program} RUNTIME DESTINATION .)
    install(FILES packaging/licenses/OFL-BarlowCondensed.txt packaging/licenses/OFL-HankenGrotesk.txt DESTINATION licenses)
    if(webview2_loader)
        install(FILES "${webview2_loader}" DESTINATION .)
    endif()
endif()
