# Third-party software in this package

| Part | License | Source |
| --- | --- | --- |
| Qt 6 (Core, Gui, Widgets, Network, Svg, DBus, WebEngine) | LGPL-3.0-only | https://download.qt.io, https://github.com/conda-forge/qt-main-feedstock |
| Chromium, inside Qt WebEngine | BSD-3-Clause and others, listed on the page chrome://credits | https://code.qt.io/cgit/qt/qtwebengine-chromium.git |
| ICU, OpenSSL, libvpx, HarfBuzz, NSS and the other libraries in `lib/` | their own permissive or weak-copyleft licenses | https://conda-forge.org |

Qt is linked dynamically. You may replace the Qt libraries in `lib/` with your own build of the same version.
