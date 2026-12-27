# Comms Hub

Gmail, Discord, Messenger, Slack, Teams and any other web app in one window, without Electron.

This is a rewrite of the [Electron app](https://github.com/ZevosSky/personal-comms-hub). It is a C++20 program with Qt Widgets for everything around
the pages. The pages themselves run in a browser engine that fits the system:

| | Engine | Comes from |
| --- | --- | --- |
| Windows 10 and 11 | WebView2 (Edge) | Windows, which also keeps it up to date |
| Linux | Qt WebEngine (Chromium) | your distribution's Qt, or the bundled packages |

Both are Chromium. The services need it: calls, screen sharing and sign-in pages are made for it. What goes away is the
second browser that Electron ships, its Node.js runtime, and the browser process that drew the app's own buttons.

## What is different from the Electron version

- The rail, sidebar, dock and dialogs are native widgets. No web page draws them, so no page can reach them either.
- An app that sleeps gives back its page, its process and its profile. Signing in again is not needed.
- The dock needs a system that lets a program place its own windows: Windows, or Linux with X11. Wayland does not, so
  there the button is switched off and says why. Everything else works the same.
- Settings are separate, in a folder of their own. On the first start the apps and settings of the Electron version are
  copied over; its folder is only read. Sign-ins are not copied: sign in to each app once.
- "Launch at login" starts switched off, also when the Electron version had it on, so that you do not get both.

## Build on Windows

You need:

- Visual Studio 2022 or later with "Desktop development with C++".
- Qt 6.8 or later for MSVC 2022 64-bit, from the [Qt installer](https://www.qt.io/download-qt-installer) or with
  `aqtinstall` (`pip install aqtinstall`, then `aqt install-qt windows desktop 6.8.3 win64_msvc2022_64`). The base
  packages are enough. Qt WebEngine is not used on Windows.
- The WebView2 SDK: download [Microsoft.Web.WebView2](https://www.nuget.org/packages/Microsoft.Web.WebView2) from NuGet.
  A `.nupkg` is a zip file; unpack it to a folder.
- To run it: the WebView2 runtime. Windows 11 has it, and so does Windows 10 with Edge. Otherwise Microsoft offers the
  "Evergreen" installer.

In a "x64 Native Tools Command Prompt", from this folder:

```bat
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 -DCOMMSHUB_WEBVIEW2_SDK=C:\path\to\microsoft.web.webview2
cmake --build build --config Release --target comms-hub
C:\Qt\6.8.3\msvc2022_64\bin\windeployqt --release build\Release\comms-hub.exe
build\Release\comms-hub.exe --self-test | more
```

`windeployqt` copies the Qt libraries next to the program. `packaging/windows` holds the installer script.

## Build on Linux

With your distribution's Qt, 6.8 or later:

```bash
# Fedora
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtsvg-devel qt6-qtwebengine-devel
# Debian, Ubuntu
sudo apt install cmake ninja-build g++ qt6-base-dev qt6-svg-dev qt6-webengine-dev
# Arch
sudo pacman -S cmake ninja gcc qt6-base qt6-svg qt6-webengine

cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release
ninja -C build comms-hub
build/comms-hub --self-test
```

Two scripts make packages:

- `packaging/linux/build-deb-system.sh <output folder>` packs that build as a `.deb` of under 1 MB for the Debian or Ubuntu
  release it runs on. Use this one where you can.
- `packaging/linux/build-packages.sh <output folder>` is for distributions whose Qt is older than 6.8. It builds a bundle
  that carries its own Qt, as `.tar.gz`, `.deb` and `.rpm`. That Qt cannot play H.264 video or AAC sound, so some videos
  and streams may not play.

## Calls and streams

Discord, Teams, Slack and Messenger run as their web versions, so they can do what those can do in a browser: calls, video,
watching streams and sharing a screen or a window. On Linux a shared screen has no sound, because Qt WebEngine captures only
the picture.

Chromium's sandbox stays on and there is no switch to turn it off, so do not run the app as root. Ubuntu 23.10 and later
restrict the user namespaces that the sandbox needs to programs with an AppArmor profile. The profile is
`packaging/linux/apparmor-comms-hub-native`.

A tray icon on GNOME needs the AppIndicator extension, which Ubuntu includes. Without a tray the app never hides: closing
the window quits, and a hidden start shows up minimised.

## Options

```
comms-hub [--hidden] [--profile-dir <path>] [--self-test] [--version] [--help]
```

- `--hidden` starts in the tray. "Launch at login" uses it.
- `--profile-dir <path>` keeps settings and sign-ins in another folder. Each folder can have one running copy.
- `--self-test` proves that the engine and the app work together on this PC. It runs the real app with a temporary
  profile against a small web server on 127.0.0.1, loads nothing from anywhere else, shows no window, and takes at most
  90 seconds. It prints one `PASS` or `FAIL` line per check, writes the same lines to a log file whose path is on the
  first line, and exits with 0 only when everything passed. A log without a last line means that the test hung and was
  ended.

  A Windows program with windows has no console of its own. The results appear when the output goes to a pipe or a file
  (`comms-hub.exe --self-test | more`), and always in the log, which is in `%TEMP%`.

## Where your data is

| | Folder |
| --- | --- |
| Windows | `%LOCALAPPDATA%\Comms Hub Native` |
| Linux | `~/.config/Comms Hub Native` (or under `$XDG_CONFIG_HOME`) |

- `hub-config.json`: apps, settings, window position and remembered camera and microphone answers.
- `icons`: pictures you chose for apps.
- `profiles`: one browser profile per app, with its cookies and cache. **Whoever can read this folder can use your
  accounts.** On Linux only your user can open it.

"Remove app" can delete that app's profile as well. Uninstalling leaves the folder; delete it to remove everything.

## Security

The pages are treated as untrusted, even the ones you signed in to.

- **Separate profiles.** Each app has its own cookies, storage and cache, also when two apps use the same site. The one
  exception is Google: the built-in Gmail, Calendar and Tasks share one, so that you sign in once.
- **No way into the app.** Pages get no bridge to the program. One small script (`resources/guest.js`) watches for unsent
  text, running calls and streams you watch. The program asks it and treats the answer as a hint that can delay sleep,
  nothing more. It also refuses passkey and security-key questions that a page asks before you have touched it.
- **Permissions.** An app's own site may use the camera and microphone. Any other site inside it has to ask, and the
  answer can be remembered. Sharing the screen asks every time. Only an app's own site can show notifications. Location,
  reading the clipboard, USB and everything else is refused without a question. An app can ask three times a minute,
  and only while you are looking at it.
- **Links.** A window opened by an app stays in the app only for its own site and for known sign-in providers. Other web
  links go to your browser, and `mailto:` and `tel:` to the program your system uses for them. A link to any other
  program (`msteams:`) asks each time. `file:`, `javascript:` and others that can do damage are blocked. All of it is
  rate-limited per app.
- **Pop-outs** show the real address of their page in the title bar. An app can have five.
- **Downloads** get a safe, unused name in the Downloads folder, or go where you choose. The app never opens a file.
- **Notifications** carry the app's name, are cleaned of markup, and are folded together when there are too many.
- **Updates.** The app asks GitHub for the latest version number and offers the release page. It never downloads or
  installs anything.
- **One copy.** A second start only tells the first one to show itself. That is the only message the local socket
  understands, and only your user can reach it.
- **Engine switches** from the environment that weaken Chromium (remote debugging, no sandbox) are removed at start.

What it cannot do: protect you from a service itself, or from another program that runs as your user.

## Memory

- An app costs nothing until you open it. Then it has a page process of its own.
- With "Memory saver" on, an app you have not looked at for a while is put to sleep: page, process and profile are gone,
  and it loads again when you open it. It stays awake while it plays sound, is in a call or shows a stream, has a pop-out or a download,
  holds an unsent message, objects to being closed, or is set to "Keep alive". A sleeping app cannot send you alerts.
- The dock and the full window never exist at the same time. Dialogs, the find bar and the update check exist while they
  are in use.
- Lists that a page could fill (notifications, questions, pop-outs, waiting messages) all have a limit.
- The figures in the sidebar are measured only while it is open. On Linux they are proportional shares (PSS), so memory
  that processes share is counted once. On Windows they are private working sets.

Every object has one owner, which the type shows: `std::unique_ptr`, a Qt parent, or a borrowed `QPointer`. On exit
pages go first, then their profiles, the engine and the program.

## Source

| Folder | |
| --- | --- |
| `src/core` | Rules without windows or an engine: settings, links, badges, shortcuts, sleeping |
| `src/engine` | The interface to a browser engine, and its versions for WebView2 and Qt WebEngine |
| `src/ui` | The widgets |
| `src/app` | The program: connects the three, and the desktop (tray, notifications, login item, updates) |
| `tests` | Qt Test programs |

To run the tests with memory checking (GCC or Clang):

```bash
cmake -G Ninja -S . -B build-test -DCMAKE_BUILD_TYPE=Debug -DCOMMSHUB_SANITIZE=ON
ninja -C build-test && ctest --test-dir build-test --output-on-failure
```

`-DCOMMSHUB_ENGINE=none` builds everything with empty pages in place of an engine, for work on the rest.
