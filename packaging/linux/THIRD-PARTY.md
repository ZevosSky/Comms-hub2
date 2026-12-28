# Third-party software in this package

The folder of each package below holds its licence texts, as conda-forge (https://conda-forge.org) ships them. The recipe
names the address of the source code and holds every change made to it.

Qt is used under the LGPL 3.0, which adds to the GPL 3.0 (`GPL-3.0.txt`). It is linked dynamically: you may replace the Qt
libraries in `lib/` with your own build of the same version.

Qt and the Chromium inside Qt WebEngine contain code of many other projects. Qt lists them with their licences at
https://doc.qt.io/qt-6/licenses-used-in-qt.html and https://doc.qt.io/qt-6/qtwebengine-licensing.html.

The program itself contains two fonts under the SIL Open Font License 1.1: Hanken Grotesk (`OFL-HankenGrotesk.txt`), from
https://github.com/marcologous/hanken-grotesk, and Familjen Grotesk (`OFL-FamiljenGrotesk.txt`), from
https://github.com/Familjen-Sthlm/Familjen-Grotesk.

Its module for the dock on Wayland, `bin/libdocklayer.so`, contains code that wayland-scanner made from three protocol
descriptions: wlr-layer-shell and wlr-foreign-toplevel-management of the wlroots project
(https://gitlab.freedesktop.org/wlroots/wlr-protocols) and xdg-shell of Wayland
(https://gitlab.freedesktop.org/wayland/wayland-protocols). All allow any use as long as their notices come along
(`wayland-protocols.txt`).

| Package | Licence | Home page | Recipe | Files here |
| --- | --- | --- | --- | --- |
