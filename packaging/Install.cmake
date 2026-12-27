# `cmake --install` for a build against the system's own Qt (distribution packagers).
if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(TARGETS comms-hub RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/linux/com.garyyang.commshub.native.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES resources/icon.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME com.garyyang.commshub.native.svg)
    # The font inside the program asks for its licence to come along.
    install(FILES packaging/licenses/OFL-HankenGrotesk.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/comms-hub-native)
elseif(WIN32)
    install(TARGETS comms-hub RUNTIME DESTINATION .)
    install(FILES packaging/licenses/OFL-HankenGrotesk.txt DESTINATION licenses)
    if(webview2_loader)
        install(FILES "${webview2_loader}" DESTINATION .)
    endif()
endif()
