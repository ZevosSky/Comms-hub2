# Comms Hub

Gmail, Discord, Messenger, Slack, Teams and any other web app in one window, without Electron. An app that you do not use sleeps and gives its
memory back.

**There is no release yet.** This page describes the first one. So far it has run with pages made for the tests, and on Linux its engine has also
opened the public sign-in pages of some services. On one PC with Windows 11 Google, Discord and Messenger have let somebody sign in, and stayed signed in
over a night, several new starts and a new build. Whether they do so for weeks is not known yet.

## Before you install it

- **Windows 10 and 11:** `Comms-Hub-Native-Setup.exe` from the [releases](https://github.com/ZevosSky/Comms-hub2/releases), or the `.zip`. It is not
  signed, so expect "Windows protected your PC". Compare first: `Get-FileHash "$HOME\Downloads\Comms-Hub-Native-Setup.exe"` in PowerShell has to
  print the number that `SHA256SUMS` there has for it, in capitals. Only then choose "More info" and "Run anyway". Where Smart App Control is on,
  Windows 11 blocks the file. Leave it on, and use the apps in your browser. (So Microsoft describes it; not tried.) Windows on ARM: not tried.
- **Debian and Ubuntu:** `sudo apt install ~/Downloads/comms-hub-native_<version>_amd64.deb`, tried on Ubuntu 24.04.
- **Fedora:** `sudo dnf install ~/Downloads/comms-hub-native-<version>-1.x86_64.rpm`. **openSUSE:**
  `sudo zypper install --allow-unsigned-rpm ~/Downloads/comms-hub-native-<version>-1.x86_64.rpm`. The package is not signed, and without that option
  zypper stops. So compare the file first: "Packages" says how. On both it has been installed, started once without a window and removed (Fedora 45,
  openSUSE Tumbleweed), but nobody has used it there. **Other Linux:** the `.tar.xz`, with a `README.txt`.
- **Linux is a preview.** No H.264 video and no AAC sound, so some clips do not play and Teams may show no camera. No spell checking, no sharing of the
  screen on Wayland. Only a new release renews the web engine. It calls itself Chrome 140, which Slack refuses as too old. So apps at Slack's
  own address, and no others, are told the version of the engine's security fixes. Then its sign-in page comes (tried without an account), but
  Slack can refuse it any day. Discord has refused the engine under either name with "Temporary Network Error", where Chrome and Firefox got its
  sign-in page. That was on GitHub's machines; nobody has tried it at home yet. If it happens to you, Comms Hub says that the site has refused the
  page and offers to open it in your own browser.
- **Sign in once to each app,** and keep the program you use now until that has worked. Have your second factors and Messenger's PIN at hand, and expect
  mails about a new device. If the program you use now is the old Comms Hub (Electron): when every app has stayed signed in here for a few days,
  uninstall it and delete its folder, `%APPDATA%\Comms Hub` or `~/.config/Comms Hub`. That holds a second set of your sign-ins. `Comms Hub Native` is
  this program and its folder.
- **An app that sleeps sends no alerts.** It falls asleep ten minutes after you have gone to another app, and after a start of Comms Hub it sends none
  until you open it. "Stay awake for alerts" in its right-click menu prevents both. Gmail can be checked every five minutes instead, on trial: see
  "Gmail, checked every five minutes".
- **An independent hobby project,** not connected with Google, Microsoft, Discord, Slack, Meta or any other service. They can refuse it at any time.
- **What goes out.** Comms Hub asks GitHub for new versions, after each start and then once a day. GitHub sees your IP address and the language of your
  system, as with any visit. On Windows the pages run in Edge: its Microsoft Defender SmartScreen
  [sends Microsoft](https://learn.microsoft.com/legal/microsoft-edge/privacy#smartscreen) information about pages and downloads, and Edge sends
  diagnostic data, how much is a setting of Windows ([privacy statement](https://aka.ms/privacy)).
- **Something does not work?** [Open an issue](https://github.com/ZevosSky/Comms-hub2/issues) with your system and the version from the end of the
  settings. Everybody can read it: no pictures of your messages. An answer may take time.

## What it is made of

This is a rewrite of the [Electron app](https://github.com/ZevosSky/personal-comms-hub). It is a C++20 program with Qt Widgets for everything around
the pages. The pages themselves run in a browser engine that fits the system:

| | Engine | Comes from |
| --- | --- | --- |
| Windows 10 and 11 | WebView2 (Edge) | Windows, which also keeps it up to date |
| Linux | Qt WebEngine (Chromium) | the packages, which bring their own and renew it only with a new release. Your own build can take your distribution's |

Both are Chromium. The services need it: calls, screen sharing and sign-in pages are made for it. What goes away is
Electron's Node.js runtime, the browser process that drew the app's own buttons and, on Windows, the second browser that Electron ships.

## What is different from the Electron version

- The title bar, rail, settings panel, dock and dialogs are native widgets. No web page draws them, so no page can reach
  them either.
- An app that sleeps gives back its page, its process and its profile. Signing in again is not needed.
- The dock works on Wayland as well, see "Dock". Sharing the screen does not yet, see "Calls and streams".
- Settings are separate, in a folder of their own. On the first start the apps and settings of the Electron version are
  copied over; its folder is only read. If they cannot be read, every start tries again until you have set something up
  here. Sign-ins are not copied: sign in to each app once.
- Calendar and Tasks are new. After such a first start they are hidden and the app offers once to add them; later you
  find them in the panel under "Hidden".
- "Start at login" starts switched off, also when the Electron version had it on, so that you do not get both. It
  follows the desktop's own list: switch the entry off or remove it there, and the switch is off at the next start.
- Spell checking on Linux uses the dictionaries of your distribution (`hunspell-en-us` and similar packages), and only
  works with the distribution's Qt, see "Packages".
- "Add to dictionary" and the CPU figure per app are gone.

## Mail

"+" offers the common mail providers ready-made. Pick one, or type a name, your mail address or any web address; the mail
address only finds the provider and is not kept. Each is the provider's own web page, and you sign in there. An app you once
added by hand at such an address is treated the same.

For a second account, pick the provider again, where it says "one more". It gets a sign-in of its own, and what its
name adds ("Yahoo work", "Gmail 2") stands small on its icon.

| | When you sign in | Unread count | Alerts, while it is awake |
| --- | --- | --- | --- |
| Gmail | nothing to choose | yes | yes |
| Outlook, also for work or school | answer Yes to "Stay signed in?" | no | may not arrive |
| Yahoo Mail | nothing to choose | probably | turn them on in its settings, under Notifications |
| iCloud Mail | tick "Keep me signed in" | no | may not arrive |
| Proton Mail | tick "Keep me signed in" | probably | probably |
| AOL Mail | nothing to choose | not known | turn them on in its settings, under Notifications |
| GMX, WEB.DE | nothing to choose; opens at the front page after a sleep | no | no |
| Fastmail | tick "Keep me logged in" | probably | probably |

Of all this only the sign-in to Gmail has been seen with a real account. What the table says of Gmail comes from the Electron
version, and the rest from the providers' help pages and from public reports. Where the app is not sure of a number, it shows none. Proton Mail gives none
while "Show unread count in Favicon" is on in its settings. GMX opens at `www.gmx.net`: for a mailbox at gmx.com type that, or
change the address to `www.gmx.com`.

## Texts

"+" also offers Google Messages, Google's own web page for the texts of an Android phone; it has not been tried with a phone yet.
You pair it with the app of the same name on the phone, which has to stay online; some phones come with another one for texts. The sign-in
is its own, not Gmail's. iMessage has no web page, so it cannot be added.

## Look

The gear, or Ctrl+, opens the panel: the open app first, then all apps, then the settings. Their heading stands at the
panel's foot until you get there; a click on it goes there. With Tab it is the panel's first stop. The groups "Appearance"
and "Window and dock":

- **Light or dark.** A new installation starts dark. "System" follows the system. Pages that follow the system follow this
  choice too.
- **Theme.** "Type" is the first: words on one ground, large names, no boxes, and a clear drop for what is chosen or touched.
  "Soft" sets the rows on soft grounds. Both show and do the same.
- **Use the system's title bar.** The main window draws its own. If your window manager gets on badly with that, switch this
  on. The app does so itself where a window cannot be moved or resized without the system's frame.

Ctrl+, also moves the keyboard into the panel, and back to the page when it closes the panel. That is the way from a page
to the buttons around it, because a page keeps Tab for itself.

A change shows at once: open pages stay as they are, and so does what you have typed in a box.

Text is as large as the system's, between 100 and 150 %, and rows, buttons and the panel grow with it. Nothing moves when
the system asks for reduced motion. The drops, and what the signs lie on, are drawn as glass; where Windows has its
transparency effects off, in high contrast, in a remote session and with the battery saver on, they are plain grounds with a
line around them.

The app brings its own fonts, [Hanken Grotesk](https://github.com/marcologous/hanken-grotesk) for what is read and [Barlow
Condensed](https://github.com/jpt/barlow) for titles, both under the SIL Open Font License.

## Packages

A version tag makes GitHub build and test everything and prepare a release (`.github/workflows/release.yml`): an installer
and a `.zip` for Windows, and for Linux a `.deb`, an `.rpm` and a `.tar.xz` with a web engine of their own. To check a file you
have downloaded, in the folder with it, `SHA256SUMS` and `proof.json`; the second line needs the [GitHub CLI](https://cli.github.com)
and proves that this workflow has built the file, and from which commit. On Windows `Get-FileHash <file>` in PowerShell takes the
place of the first.

```bash
sha256sum --check --ignore-missing SHA256SUMS
gh attestation verify <file> --bundle proof.json --repo ZevosSky/Comms-hub2 --signer-workflow ZevosSky/Comms-hub2/.github/workflows/release.yml
```

On Linux there are two kinds. Use the one with its own engine. Neither has everything:

| | With its own engine, `comms-hub-native` | With your distribution's, `comms-hub-native-system-qt` |
| --- | --- | --- |
| Where from | the releases, or `build-packages.sh` | only `build-deb-system.sh`, on your own PC |
| Security fixes of the engine | those of the newest engine there was when the release was prepared; newer ones only with the next release | whenever the distribution brings them |
| H.264 video, AAC sound | no, so some videos and streams do not play | yes |
| Spell checking | no | yes |
| fcitx | yes, through what it has for ibus | yes, with `fcitx5-frontend-qt6` |

A web page gets at an app's session through holes that such fixes close, so an engine without them is the greater evil.
Ubuntu 26.04 is the example: at the end of 2026 its engine still had the fixes up to Chromium 144 with which it came out,
and that of the releases those up to 158. `build-deb-system.sh` therefore stops when the engine is older than that of the
releases. The panel says "Web engine misses security fixes" when that is so, and also when the engine of your version is more
than three months old. `comms-hub --version` names the engine.

The two cannot be installed side by side, and no upgrade leads from one to the other: installing one takes the other away.
Settings and sign-ins stay. The first `.deb` for Ubuntu 26.04, of version 2.0.0, still had the name of the other one: remove
it before you install the new one.

## Updates

Comms Hub looks for a new version after the start and at most once a day while you use it. What it does then depends on how you
installed it:

| | A new version |
| --- | --- |
| Windows, with the installer | comes by itself |
| Linux, `.tar.xz` | comes by itself, where its folder and the one above belong to you alone and hold nothing of yours. It needs the program `xz` |
| Linux, `.deb` and `.rpm` of the releases | on a click on "Install". The system asks for your password |
| Windows `.zip`, a package of a distribution, your own build | is only announced. "Open release page" is the way |

- **By itself** means: it is fetched in the background, checked and laid beside the old one, and one line says that it is ready.
  "Restart now" takes you there. Without that click it comes at your next start; nothing ends in the middle of your work. "Install
  updates by themselves" at the end of the settings turns it off: then it is as with a package.
- **A day's wait.** A new version that is less than a day old is announced, and comes by itself only after that. A bad release can
  be taken back until then. "Install" does not wait.
- **When it does not start.** The old version stays until the new one has run for half a minute. If that does not happen in two
  starts, the old one comes back, says so, and leaves that version alone. After half a minute there is no way back but the
  installer or the archive of the older version. An older web engine throws away cookies that a newer one has stored in a new
  way, so for that time the `.tar.xz` keeps a copy of them. It does not do that for what sites store in other ways.
- **What it cannot do.** With a `.deb` or an `.rpm` there is no old version beside the new one. The `.tar.xz` cannot renew what lies
  outside of its folder, the menu entry and the AppArmor profile. Losing the power in the middle of an update has not been
  tried; ending the program at any moment is a test, see `tests/update/archive.py` and `tests/windows/update.ps1`.

So far this has happened in tests only, never with a release from GitHub.

"What counts as a genuine release", under "Security", says what is checked before anything is unpacked or started.

## Build on Windows

So far the Windows version has run on a build machine with Windows Server 2025 and on one PC with Windows 11, with one screen each.

You need:

- Visual Studio 2022 or later with "Desktop development with C++".
- Qt 6.8 or later for MSVC 2022 64-bit, from the [Qt installer](https://www.qt.io/download-qt-installer) or with
  `aqtinstall` (`pip install aqtinstall`, then `aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -m qtimageformats`).
  Besides the base packages it needs Qt Image Formats: without it WebP pictures cannot be used as icons, and the self-test
  says so. Qt WebEngine is not used on Windows.
- The WebView2 SDK: download [Microsoft.Web.WebView2](https://www.nuget.org/packages/Microsoft.Web.WebView2) from NuGet.
  A `.nupkg` is a zip file; unpack it to a folder.
- To run it: the WebView2 runtime. Windows 11 has it, and so does Windows 10 with Edge. Otherwise Microsoft offers the
  "Evergreen" installer.

In a "x64 Native Tools Command Prompt", from this folder:

```bat
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 -DCOMMSHUB_WEBVIEW2_SDK=C:\path\to\microsoft.web.webview2
cmake --build build --config Release --target comms-hub
C:\Qt\6.8.3\msvc2022_64\bin\windeployqt --release build\Release\comms-hub.dll
build\Release\comms-hub.exe --self-test | more
```

The program is `comms-hub.dll`, and `comms-hub.exe` only starts it, so that an update never changes the file that shortcuts and
the taskbar point to. The build puts `WebView2Loader.dll` next to them, and `windeployqt` adds the Qt libraries.
`packaging/windows` holds the installer script; its first lines say how to run it.

A debugger that starts the program works as always. To attach to one that runs already it has to run as administrator. In a
debug build (`--config Debug`) `COMMSHUB_OPEN_MEMORY=1` in the environment leaves that out.

## Build on Linux

With your distribution's Qt, 6.8 or later:

```bash
# Fedora
sudo dnf install cmake ninja-build gcc-c++ openssl-devel libxcb-devel wayland-devel qt6-qtbase-devel qt6-qtbase-private-devel qt6-qtsvg-devel \
    qt6-qtwebengine-devel qt6-qtimageformats
# Debian, Ubuntu
sudo apt install cmake ninja-build g++ dpkg-dev libssl-dev libxcb1-dev libwayland-dev qt6-base-dev qt6-base-private-dev qt6-svg-dev \
    qt6-webengine-dev qt6-image-formats-plugins
# Arch
sudo pacman -S cmake ninja gcc openssl libxcb wayland qt6-base qt6-svg qt6-webengine qt6-imageformats

cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release
ninja -C build comms-hub
build/comms-hub --self-test
```

The dock on Wayland is a small module beside the program, `libdocklayer.so`. It needs Qt's private headers and
`wayland-scanner`; without them CMake says so, and the rest works without it. It fits only the version of Qt it was built
with, so build again after an update of Qt. `-DCOMMSHUB_DOCK_MODULE_DIR=<folder>` says where the program looks for it, as
seen from its own folder. This has been tried with Ubuntu 26.04; the names of Fedora's and Arch's packages are from their
lists.

`comms-hub-vault`, which encrypts the profiles, is built along with the program and has to stay beside it, or in `../libexec` or
`../lib/comms-hub-native`. It needs `fusermount3` from the package `fuse3`, which most desktops already have. Without that everything
works but the switch "Encrypt sign-ins (trial)".

Ubuntu 23.10 and later let a program build a sandbox for web pages only if an AppArmor profile names the place it is in.
Without one Comms Hub opens no page and says so. The packages below bring their profile. For your own build, make one:

```bash
packaging/linux/apparmor-profile.sh comms-hub-build build/comms-hub | sudo tee /etc/apparmor.d/comms-hub-build
sudo apparmor_parser -r /etc/apparmor.d/comms-hub-build
```

It holds for whatever lies at that path, so do not use it for a folder that others can write to.

Once the first page is open, a debugger can no longer attach to the program. In a debug build (`-DCMAKE_BUILD_TYPE=Debug`)
`COMMSHUB_OPEN_MEMORY=1` in the environment leaves that out.

Two scripts make the packages described above. Neither needs root. Both name what is missing before they start, use new work
folders each time and delete nothing.

- `packaging/linux/build-packages.sh <output folder>` builds the bundle that carries its own Qt, as `.tar.xz`, `.deb` and
  `.rpm`, for systems with glibc 2.28 or later. It needs `sudo apt install python3 binutils dpkg rpm zstd xz-utils`, and the
  first run downloads about 460 MB (2 GB unpacked): the compiler, Qt and everything below it, each held to the hash in
  `conda.lock`.
- `packaging/linux/build-deb-system.sh <output folder>` packs the build above as a `.deb` of less than 2 MB for the Debian or
  Ubuntu release it runs on. When it stops because the engine is too old, `--old-engine` builds the package all the same. A
  second package, `comms-hub-native-dock-wayland`, holds the module for the dock. It asks for exactly the Qt it was built with:
  after an update of Qt, build both again.

The `.deb` and `.rpm` contain a `QtWebEngineProcess` of our own, in `libexec/comms-hub-native`. That root owns it and nobody
else can read it is what keeps other programs out of the memory of the pages, so keep its rights (`0711`) if you make a
package of your own with `cmake --install`. Without it Comms Hub takes Qt's.

The bundle's sound goes through ALSA and needs the plug-in for your sound server: `pipewire-alsa`, or `libasound2-plugins` with
PulseAudio. The `.deb` and `.rpm` recommend it. Printing on paper goes through CUPS, which they bring along; with the `.tar.xz`
on a system without it there is only "Print to file (PDF)".

The `.tar.xz` needs no installation: start `bin/comms-hub`. `./install-launcher.sh` adds it to your menu and, on Ubuntu 23.10
and later, prints the two AppArmor commands. Run it again after you move the folder. The licence texts are in the folder
`licenses`; for the code of other projects inside Qt and Chromium it links to Qt's lists.

## Calls and streams

Discord, Teams, Slack and Messenger run as their web versions, so what works is up to them and to the engine. Comms Hub gives them the
camera and the microphone once you have said yes, which it asks each app the first time, and a screen or a window when you choose one. So
far this has been tried with pages made for the tests only.

- **On Windows** the engine is Edge. Slack offers huddles in a browser only for Chrome and Firefox, by what its help says: do not count on them.
- **On Linux** the packages of the releases have no H.264 and no AAC. So some videos and streams do not play, and Teams may show no camera. A shared
  screen has no sound, because Qt WebEngine captures only the picture.

On Wayland, sharing needs a Qt WebEngine that was built with PipeWire. Neither the bundled one nor that of Ubuntu 26.04 is,
so the app refuses and says so. Use an X11 session, or a web browser for that call.

Chromium's sandbox stays on and there is no switch to turn it off, so do not run the app as root. The packages install the
AppArmor profile it needs (`packaging/linux/apparmor-comms-hub-native`) where AppArmor understands it, version 4 and later.
For a program in any other folder see "Build on Linux".

## Dock

In dock mode the apps are a strip in a corner of the screen, with the page beside it, above the windows of other programs
and on every virtual desktop. Press the button for it in the title bar, or "Enter dock mode" in the tray's menu.

| Desktop | How the dock gets its place |
| --- | --- |
| Windows 10 and 11 | As a window that stays on top |
| Linux with X11: KDE, Cinnamon, Xfce, MATE, LXQt, Openbox, i3 | The same, by asking the window manager |
| Wayland: KDE Plasma, Sway, labwc, Wayfire and others with wlr-layer-shell | As a part of the desktop, like its panels |
| Wayland: GNOME | Through XWayland. The change to dock mode restarts Comms Hub, after a question, and other X11 programs can then read what is typed into the dock. The full window starts with Wayland |

Anywhere else the button is switched off and says why.

- **Its place.** Pull the strip, or the handle of the folded dock, to any corner of any screen. The corner button goes
  from corner to corner and on to the next screen. When its screen is unplugged the dock moves to another one, and it goes
  home when the screen returns. So do the other windows, also after a restart.
- **Folded.** "Collapse" or a click on the open app leaves only the handle at the edge of the screen. Escape does that only while the
  keyboard is outside of the page: inside, the key is the page's. Click the handle, or pull it out, and the dock is back. A red dot
  on it says that something is unread, and its tooltip how much.
- **Films and games.** While another program fills the dock's screen, the dock is away, and comes back by itself. "Show
  dock" in the tray's menu, a second start or a click on an alert brings it above.
- **The keyboard** stays where it is when the dock opens. The first click into the dock takes it.
- **Other programs that stay on top.** The dock asks to be on top once and never fights for it: the last one that asked is
  above.

Its limits:

- So far no real second monitor has been tried, on no system, and Windows only with one screen: the other
  desktops above ran in a lab with virtual screens. Hyprland, niri and COSMIC should work as Sway does, but have not been tried.
- i3 cannot show the dock above a film.
- With GNOME, Sway, labwc and Wayfire you have to click into the page again after a dialog or the page's own full screen has
  closed, and with the last three sometimes into a dialog before you can type there. A dock that you called above a film
  there can stay until the film ends or you fold it.
- After you have pulled or folded the dock on i3 you may have to click into the other program again.
- With GNOME on Wayland, the full window goes on through XWayland after dock mode, until the next start.

## Day to day

- **Quitting**, closing a pop-out, hiding or removing an app and changing its address ask first when something would be
  lost: a call, an unsent message, something unsaved or a download. They also ask when a page waits for an answer, because it
  cannot say then what it holds. A page that is too slow to answer holds what it said last, as long as the list of apps shows
  it. Logging out and shutting down do not ask, except perhaps on KDE Plasma with Wayland, which may close the window like you
  would.
- **A page that did not load** is tried again by itself: soon when there is no connection, otherwise every ten minutes, and
  within seconds when the network is back or the PC wakes up. If the site has refused the page an app opens with, it is not tried every
  ten minutes, but only then, or when you open the app again or press "Try again now". After that button you see what the site itself
  shows, if it has sent anything at all. A page that hangs is replaced when you press Reload or Home.
- **Reload** asks first when the page came from a form, such as an order or a payment, because that would be sent again. A
  form that got no answer is not sent again by Reload, and the app never sends one again by itself. (On Windows "Refresh" in
  the right-click menu is Edge's own.)
- **A download** whose connection breaks goes on by itself if the connection is back within a minute.
- **When everything stands still, on Linux.** The web engine has a fault by which the whole program can stop for good, above all with Nvidia's own
  driver. Comms Hub keeps clear of it. If it happens all the same, Comms Hub notices that, starts itself again in less than a minute and says so.
  You stay signed in, but text that you had not sent may be gone. Twice within a minute, it ends instead and asks you whether to try again. If it
  happens more than once, start it with `--no-gpu`: pages drawn without the graphics card cannot stop like that.
- **Ctrl+F** searches the page. Pressed again in the search bar, it goes to the page, for apps with a search of their own.
- **Folders.** Drag an app onto the middle of another one and wait until a ring comes: let go, and the two are in a folder. A click opens it,
  with its apps below it, and closes it again. Drag an app into it or out, and the folder by its own button. "Put into a folder" in an app's
  right-click menu does the same without the mouse, and the folder's own menu renames or dissolves it. Closed, it shows what is unread in all
  its apps together. With one app left it goes by itself. Apps in a closed folder are there as ever for alerts, Ctrl+1 to Ctrl+9 and Ctrl+Tab.
  Alt+Up and Alt+Down move an app within its folder, a folder with all it holds, and any other app past a whole folder.
- **WeChat.** "+" also offers a button for WeChat's own program: a click starts the one that is installed or asks it to come to
  the front, which has not been tried with the real one yet. It finds one that was installed for all users on Windows, and one from
  a package or Flathub on Linux. Any other, such as an AppImage or one for a single user on Windows, counts as not installed.
- **Numbers on the icons.** What is unread, if the title of the page says it, as with Gmail, Discord and Teams. Slack's does not, and
  the number in Messenger's has Facebook's own notifications in it. So these two show how many alerts are new since you last looked, and
  so do some mail services, such as Outlook and iCloud. The panel then says "only new alerts".
  From Messenger perhaps none comes: as makers of similar programs found, its page sends alerts only when it is installed as an app
  of its own. So leave the alerts of your phone on.
- **Tray.** On Windows the icon is by the clock, as a rule behind the arrow there, and "Quit Comms Hub" is in its menu. The X of the
  window quits too, as long as "Keep running when closed" is off, as it is at first.
- **Tray on Linux.** On GNOME a tray icon needs the AppIndicator extension, which Ubuntu includes. Without a tray the app never
  hides: closing the window quits, and a hidden start shows up minimised. A tray that appears later is used from then on.
  If the tray goes away while the window is hidden, as on GNOME when the screen is locked, the window waits in the taskbar
  and is hidden again when the tray returns.
- **Encrypting your sign-ins.** "Encrypt sign-ins (trial)" in the settings is off until you turn it on. See "What the encryption does, and what it
  does not". You can turn it off again, and stay signed in both times. Only on Windows, sites that forget you when the browser closes ask again
  after you have turned it off, because Comms Hub starts again for that.
- **Passphrase.** Your system keeps the key of encrypted sign-ins. You can have them opened with a passphrase instead: Comms Hub then asks
  for it at every start, also when it starts itself again, and at no other time. Until you have typed it no app loads and no alert
  arrives; a hidden start waits in the tray. Nobody can recover it: "Forgotten?" lets you start afresh and sign in again.
- **Questions on Wayland.** When a page asks something while you work in another program, the question comes when you turn to
  Comms Hub again. A window that came up by itself would take what you are typing.
- **Alerts on Windows.** Windows does not say which tray message was clicked. If two apps had one within ten seconds, a click
  opens Comms Hub, but no app.

## Options

```
comms-hub [--hidden] [--profile-dir <path>] [--no-gpu] [--self-test [--encrypt]] [--version] [--help]
```

- `--hidden` starts in the tray. "Start at login" uses it.
- `--profile-dir <path>` keeps settings and sign-ins in another folder. Each folder can have one running copy. It has to be
  on a disk of this PC and must not be kept the same on two PCs, because one would write over the sign-ins of the other. Encrypted
  ones open only together with their key: on the same PC and for the same user, or with your passphrase. On Windows Edge ties the
  cookies to the PC in any case. Choose a folder where only you can write. On Linux Comms Hub does not start when other
  users could put a folder of theirs in its place, and it says so once when the disk or a group may let others in. On Windows a
  folder that it makes outside of your user folder can be opened by you and by administrators only; if you made it yourself and
  others can open it, it says so.
- `--no-gpu` draws without the graphics card until the next start, for a driver that makes trouble and to see what the card costs. On Windows
  the settings then say "no GPU" by the version. It need not be the lighter way: on Linux each app that is awake then keeps two pictures as
  large as its page in ordinary memory, and the processor has to decode films and calls. On a PC with a graphics card and Windows no saving of
  memory showed, and a film kept almost two processor cores busy and lost more than half of its pictures. So the settings have no switch for it.
- `--version` prints the version, on Linux also that of the web engine and up to where it has the security fixes.
- `--self-test` proves that the engine and the app work together on this PC. It runs the real app with a temporary
  profile against small web servers on 127.0.0.1 (on Linux also one whose certificate must be refused), loads nothing from
  anywhere else, shows no window, and takes five minutes at most. It prints one `PASS` or `FAIL` line per check, writes the
  same lines to a log file whose path is on the first line, and exits with 0 only when everything passed. A log without a
  last line means that the test hung and was ended. If it ends after "next: an https page", a part of the NSS library is
  missing. It may run beside Comms Hub and beside another self-test: each has its own folder, ports and pages. But on a very busy PC
  the time may not be enough, and then checks fail that are fine.
- `--self-test --encrypt` does the same with encrypted sign-ins, and fails where this PC can't encrypt them. Your keyring is not asked.

  A Windows program with windows has no console of its own. The results appear when the output goes to a pipe or a file
  (`comms-hub.exe --self-test | more`), and always in the log, which is in `%TEMP%`.

## Where your data is

| | Folder |
| --- | --- |
| Windows | `%LOCALAPPDATA%\Comms Hub Native` |
| Linux | `~/.config/Comms Hub Native` (or under `$XDG_CONFIG_HOME`) |

- `hub-config.json`: apps, settings, window position and what you have allowed or blocked. Beside it lies
  `hub-config.good.json`, what the last good start has read. It is used when the first file is damaged or gone. Apps you
  have removed since stay removed, what you blocked stays blocked, and what you had allowed is asked again.
  `hub-config.v2.json` (or a higher number) is what a newer Comms Hub had written before an older one wrote over it.
- `icons`: pictures you chose for apps.
- `profiles`: one browser profile per app, with its sign-ins, its storage and its cache. **Whoever can read this folder can use your
  accounts.** On Windows Edge encrypts the cookies in it, but not what pages store, and opens it for no other program that uses Edge while
  Comms Hub runs. On Linux only your user can open it, unless you keep it on a disk without access rights, such as many USB sticks.
- `vault`: the same encrypted. It is there while "Encrypt sign-ins (trial)" is on, and as long as it holds profiles Comms Hub uses them, whatever
  `hub-config.json` says. `vault.json` in it holds the key, which is itself encrypted. The settings say what opens it. When that is not to
  be had, Comms Hub says so, and you can start afresh. Turned off, it stays without profiles until your keyring has deleted the key.
  - Linux: while Comms Hub runs, its helper `comms-hub-vault` shows the profiles as a folder below `$XDG_RUNTIME_DIR` to Comms Hub alone.
    `profiles` is empty but for those that are still waiting to be encrypted.
    What opens `vault.json` is in the keyring of your desktop or, where none keeps it, in a file in `~/.local/state/comms-hub-native` (or
    under `$XDG_STATE_HOME`). For a backup you need both, or a passphrase and this folder alone. A backup from before you set a passphrase
    no longer opens: the key of that time is deleted.
  - Windows: a profile is here while its app sleeps, as one file, and in `profiles` while the app is awake. Without a passphrase Windows
    opens `vault.json` only for your user on this PC. So a copy opens nowhere else, and neither does the folder itself once Windows has lost
    what it encrypts with, as can happen when an administrator gives you a new password.
- `vault-aside-<date>`: what `vault` was before you started afresh. Nothing uses it. If the key or the passphrase turns up again, give it
  its old name back; otherwise delete it.

A version that has just installed itself changes nothing about this in its first half minute, because it may have to give way to the one
before. An older Comms Hub that does not know `vault` asks you to sign in again. On Windows what it stores then counts from there on. On
Linux it counts only if you use it for more than a week; otherwise you find the sign-ins from before again. The other one stays for 30 days,
or until you turn the encryption off, as `vault/profiles/<app>.aside-…`.

"Remove app" can delete that app's profile as well. The built-in apps have "Sign out and clear data" instead: they stay,
but their data goes. Gmail, Calendar and Tasks share one sign-in and are signed out together. If Comms Hub ends before the
data is deleted, it finishes at the next start. If something could not be deleted it says so, and you can try again.
Uninstalling leaves the folder; delete it to remove everything. On Linux also delete `~/.local/state/comms-hub-native`, the entry
"Comms Hub: key of your apps' data" in your keyring and, if there is one, `/var/tmp/comms-hub-native-*.key`. They are of no use by
themselves.

## Security

The pages are treated as untrusted, even the ones you signed in to.

- **Separate profiles.** Each app has its own cookies, storage and cache, also when two apps use the same site. The one
  exception is Google: the built-in Gmail, Calendar and Tasks share one, so that you sign in once.
- **Encrypted on the disk,** if you turn it on, and on Windows only while an app sleeps. The next section says what that does and what it
  does not.
- **No way into the app.** Pages get no bridge to the program. One small script (`resources/guest.js`) watches for
  unsent text, running calls and streams you watch. The program asks it and treats the answer as a hint that can keep
  the app from sleeping, or bring up a question before you close it, nothing more: no page can keep itself open. It also
  holds back passkey and security-key questions that a page asks before you have touched it. That is a courtesy, not a
  protection: a page can get around it.
  The program also asks a page whether it has drawn anything yet. The answer only decides the colour below the page.
- **An app's own site** is the one of its address and the one that this address leads to. An address with `http://` is not
  encrypted, so anyone on the network can lead it somewhere else: from there only the same site counts as the app's own, for
  example the same address with `https://`.
- **Permissions.** Every app asks before it uses the camera or the microphone for the first time. For an app's own
  site the answer is kept, unless it is "Not now": "Reset" beside "Site permissions" in the app's settings takes it
  back. For any other site inside an app a yes lasts only with "Always allow"; a Block always lasts. Only an app's own
  site can show notifications. Location, reading the clipboard, USB and everything else that is not named here is
  refused without a question. A page can put something on the clipboard only in the five seconds after you clicked or
  typed in it, and so can, on Linux, the sites inside that page. The next page gets none of that time.
  - Sharing the screen asks every time, and nothing is shared before you have chosen what. On Linux that is one box: it says
    which app and site ask, and your choice of a screen or window is the yes. On Windows the choice is Edge's own box, which
    does not know the app or these rules, so a short question comes before it.
  - On Linux a yes without "Always allow" is for one use: what has started goes on, and the next time the site asks again.
    If that site fills the whole page or pop-out, the yes lasts until the page is closed or reloaded.
  - An app can ask three times a minute, and only while you are looking at it; its pop-outs only while the app is open in
    the main window or the dock as well. What you have allowed goes on in the background.
  - A question ignores clicks and keys for two thirds of a second whenever it comes to the front, and as long as a row of
    them goes on, so that a stray click does not answer it. The button on the left is always the one that changes nothing.
  - "Site permissions: Reset" in the panel, or "Reset site permissions" in the app's right-click menu, makes every other site
    ask again. One that is recording goes on until it stops or you reload the app.
- **Servers on this PC and in your network.** On Windows a page from the internet, the app's own included, reaches them without
  asking, as far as such a server lets it: Edge 158 asked nobody when this was tried, not even with the switches for that check.
  If a later Edge asks, Comms Hub passes the question on to you. On Linux it cannot ask, and such a page is refused, except that
  a WebSocket connection still reaches this PC. The package that uses the engine of your system has this protection only if that
  engine knows it; the one of Ubuntu 26.04 does not. A company sign-in that needs a helper program on the PC, such as Okta
  FastPass, therefore does not work with the Linux download, and neither does a page of your network that another page shows
  inside itself. Being sent on to a sign-in page in your network works, and so does an app whose own address is on this PC
  or in your network.
- **Your Windows password.** A server in the same network can ask who is signed in to the PC, and Edge would answer by itself
  with something made from your password, also when that server is a stranger's. In Comms Hub a box asks you for a name and a
  password instead, and says which address wants them.
- **Boxes a page causes**, its questions and sign-ins included, stand over the upper edge of the page, where no page can
  draw, and ignore the first clicks as well. (On Wayland the desktop decides where a box stands.)
- **Boxes a page opens** name the site that opened them. A site inside another page cannot ask you to type something: that
  is refused, and the app says so. An app that is not in front opens no box and does not wait for one either. In front, a
  page with unsaved changes asks "Leave this page?" before it goes, also when you press "Reload".
- **Security keys.** On Linux the box says which site asks, and it comes up only if you have just clicked or typed in that
  app. Only keys you plug in work there, no passkeys on a phone or in a password manager. Some versions of Qt, such as 6.10,
  do not tell when a site waits for a key: there the box comes only for a PIN, an account or a problem. On Windows the
  system asks.
- **Printing.** On Linux only the page in front can ask to print, one at a time: once for each click or key, and three times
  a minute by itself.
- **Files.** A page gets the files you choose for it and no others. On Linux, choosing a whole folder asks once more, with
  Cancel as the default, because the page gets everything in it. The pickers with which a page can keep access to your
  files and folders are off there.
- **Full screen** names the site that fills the screen. Esc leaves it, and it ends by itself when a question appears.
- **Where a page is.** The panel shows the site a page is really on. When that is neither the app's own site nor a
  known sign-in page, a line above the page says so.
- **Links.** A window opened by an app stays in the app only for its own site and for known sign-in providers. Other web
  links go to your browser, and `mailto:` and `tel:` to the program your system uses for them. A mail link cannot attach a
  file. A link to any other program (`msteams:`) asks each time. `file:`, `javascript:` and others that can do damage are
  blocked, and so are windows for pages that have no address of their own (`blob:`): you get a message instead. All of it is
  rate-limited per app. What is started this way gets none of the files Comms Hub has open.
- **Without a click** nothing opens in your browser, in another program or as an empty window, and an app that is not on
  screen opens no window at all. The title row says once what was refused, with a button to open it; for an app in the
  background it is only counted.
- **Pop-outs** show the real address of their page in the title bar; one without an address says that first, and which app
  opened it. One that you clicked for, or clicked in, may follow links and sign-in steps to other sites. An app can have
  five.
- **Downloads** get a safe, unused name in the Downloads folder, without a leading dot and never in the home folder itself,
  or go where you choose. The "Save as" box names the app and opens only for the app on screen. The app never opens a file.
  When you have not used an app lately, a page saves one file of its own by itself and one from other sites. The others wait
  for a "Save" in the title row, and so does everything past 20 files in ten minutes from other sites. Your "Save" is for the
  site that the line names, until the page changes. On Windows Edge decides what waits: from the second file another site
  saves without a new click. The notification names the site that sent the file.
- **Notifications** carry the app's name, are cleaned of markup, and are folded together when there are too many.
- **Updates.** The app asks GitHub for the latest version number, after the start and at most once a day while you use it,
  and fetches a new one only from there, see "Updates". Before a file is unpacked or started it has to be the one that the proof
  names, and from then until it runs nobody can exchange it without being the same user. A version that is not newer is refused.
- **Other programs of the same user** can change the program itself on Windows and with the `.tar.xz`, where no administrator is
  asked: during an update, before it and after it. The `.deb` and the `.rpm` belong to the system, and there they cannot.
- **What counts as a genuine release.** The code in `src/update` believes neither https nor the release page nor `SHA256SUMS`: who
  can exchange a file there can exchange those as well. It asks for `proof.json`, in which GitHub has signed the name and the hash
  of each file, with a certificate that says who was asking: `release.yml` of this very repository, started from the tag of just
  this version, on a machine of GitHub, and after the owner's approval. Who may sign such a certificate is part of the program, and
  no setting or variable can change it. Without a proof that is right in all of this, a file is not genuine.
- **The web engine.** On Windows Edge renews it. On Linux it is as new as the package it comes in, and the panel says so when it
  misses security fixes. For that the app only compares it with the engine this version was made with, and with the date.
- **One copy.** A second start only tells the first one to show itself, on Wayland together with the token that lets a
  window come to the front. That is the only message the local socket understands, and only your user can reach it. When
  the first one is just ending, the second waits for that, says so if it takes long, and then starts. When it hangs, the
  second offers to end it.
- **Engine switches** from the environment that weaken Chromium (remote debugging, no sandbox) are removed at start.
- **Memory.** Other programs of your user cannot open the memory of Comms Hub itself, which holds sign-ins of your apps: on Linux
  once its first page is open, on Windows from the start. They can read that of the processes that show the pages. On Linux
  they cannot if you have installed the `.deb` or `.rpm` package. On Windows these are Edge's processes, with the sign-ins of
  the apps that are awake, and no program that uses Edge can prevent it. An administrator can read everything.
  - On Windows some tools that arrange windows, such as PowerToys, may therefore not be able to tell that a window is Comms Hub's.
  - On Linux Comms Hub overwrites memory that it gives back. That leaves less of an app's sign-in behind when the app sleeps, is
    signed out or removed, but not nothing: some pieces stay until their place is used again.
  - On Linux it leaves no file with its memory when it crashes. If an older version has left one in Comms Hub's folder, it is
    deleted.
  - What your system writes of its memory to the disk, for swapping or hibernation, is not in Comms Hub's hands. Encrypt the
    whole disk against that.

What it cannot do: protect you from a service itself, from an administrator, or from another program that runs as your user
and is made for this. It can ask for the key of the profiles, or put itself in Comms Hub's place. On Windows it can also have code of
its own loaded into any program with a window.

## What the encryption does, and what it does not

It is off until you turn it on: Settings, "Sign-ins on this disk", "Encrypt sign-ins (trial)". While it has never been on, no part of it runs,
your keyring is not asked and no file is made for it. It is a trial because only tests have used it so far, and nobody from day to day: have
your passwords and second factors at hand.

Turned on, the profiles are encrypted with a key that your system keeps for you: Windows for your user account, on Linux the keyring of your
desktop. Without a keyring the key is in a file in your home folder. With a passphrase only the passphrase opens them. On Linux Comms Hub
starts itself again for this and then encrypts one app after the other, and each app waits for that. On Windows an app is encrypted once it
has slept for ten minutes, and when you quit.

If the key is gone, because the keyring was reset, an administrator has given you a new Windows password or the passphrase is forgotten,
nobody can open the profiles any more. Comms Hub then says so and offers to start afresh, and you sign in again everywhere.

It protects you from

- somebody who gets a copy of the Comms Hub folder: a backup, a synced folder, a stolen disk. On Linux, if the key is in a file or the
  keyring has no password, a copy of the whole home folder can be opened; with a passphrase it cannot.
- programs that search your disk for sign-ins without knowing Comms Hub.

On Windows both hold for the apps that sleep, and for all of them after you have quit. Edge has to find its files as it writes them. So a
profile is encrypted once its app has slept for ten minutes, and when you quit Comms Hub, which then runs on without a window: for some
seconds, and for up to three minutes if the profiles are large or another program has their files open. You can start it again meanwhile.
While an app is awake, after a crash, and when the PC is shut down with Comms Hub open, what its pages store can be read until Comms Hub has
run again. A profile that takes long to open is encrypted only when you quit. The cookies are encrypted by Edge all the time. Turn on
Windows' own device encryption against a stolen PC.

If a profile could not be encrypted, for want of room on the disk for example, it stays as it is and its app works on. The settings name
such apps. On Windows Comms Hub then tries again every ten minutes while the app sleeps, and within seconds if only another program had its
files open. The next start says which ones stayed unencrypted after you quit, unless you have started Comms Hub again before it was done:
then it has only been put off. Should Edge ever keep a profile in another folder than expected, that one is never encrypted, and the settings
say so.

It does not protect you from

- a program that runs as your user and is made for this. It can ask the system for the key like Comms Hub does, read what you type, or put
  itself in Comms Hub's place. A passphrase makes it wait until you have typed it, no more.
- an administrator, the services themselves, or what a page does with what you give it.

What stays readable: `hub-config.json` with the names and addresses of your apps; on Linux the names and sizes of the files in a profile, and
some of the names contain addresses of sites; on Windows the cache of compiled scripts, with the addresses they came from. What was stored in
the clear before is deleted, but can still be found in free parts of the disk. On Windows that goes for every time that an app was awake. It
is of no use once you have signed out of your apps and in again.

On Linux another program shows the encrypted folder to the browser, `comms-hub-vault`. If somebody ends that one by force, Comms Hub starts
itself again and says so. What a page has stored in the seconds before can be lost then, and now and then (4 of 432 times in a test) all
that a site keeps in a database of its own.

A Linux without `fuse3`, or one that does not let a program mount a folder, as in most containers, cannot encrypt the profiles, and the
settings say so when you try. If they were encrypted before, nothing is lost, and Comms Hub says what is missing. You can also start afresh:
you sign in again, and nothing is encrypted from then on.

Turned off again, Comms Hub first looks whether there is room on the disk. Then it starts itself again and decrypts every profile before an
app opens, with your passphrase if you have set one. If the key is in a keyring, it lies in a file until that is done, because the keyring
may be locked or reset by then. Each copy is checked against what the encrypted one gives; on Linux damage that was there before is not
noticed. Only when all of them are on the disk, the encrypted ones and the key are deleted. If one of them can't be decrypted, or not even
looked at, Comms Hub says which, all of them stay encrypted, and your apps go on. Wherever this is interrupted, the next start does it, on
Linux from the beginning. Afterwards

- a backup from the time when they were encrypted no longer opens, because its key is gone.
- a damaged file that was kept on Windows is gone as well. The question before says so.
- your keyring is asked at the next starts to delete the key, until it has done so or 30 days are over.

## Memory

Web pages need what they need. What Comms Hub saves: apps that nobody uses sleep, and sooner when memory runs short; pages
that nobody sees draw nothing (see Pace); and where there is no graphics card, none is simulated.

- An app costs nothing until you open it. Then it has a page process of its own.
- At the start the app you had open loads first. Those that stay awake follow when it is there, or after three seconds.
- With "Put idle apps to sleep" on, an app you have not looked at for a while is put to sleep: page, process and profile
  are gone, and it loads again when you open it. It stays awake while it plays sound, is in a call or shows a stream, has a
  pop-out or a download, holds an unsent message, objects to being closed, was given a file to send within the last hour,
  or is set to "Stay awake for alerts".
- When less than a tenth of the computer's memory is free, and less than 1 GB, apps you have not used for a minute go to
  sleep before their time, the one unused for longest first. The same things keep them awake, and so does a silent film. A
  page that does not say in time what it does may only be slow: it is left alone, and another one goes.
- "Sleep" in the panel or in an app's menu does it at once, also while the app plays sound. While it is in a call or
  sharing, holds an unsent message or something unsaved, there is no "Sleep", but the reason stands in its place.
- A sleeping app cannot send you alerts, and Calendar's reminders wait too: set it to "Stay awake for alerts" if you rely
  on them. For Gmail there is something in between, see below. An app that stays awake tells you once when it has been
  signed out for two minutes or did not load three times in a row, and at once when the site has refused it. One that is
  signed out has no alerts to send: it sleeps even with "Stay awake for alerts", and says so.
  The first time an app with pop-up alerts falls asleep by itself, a line at the top of the window says so, with a button that
  keeps it awake: once for each app, when you are in the window, and at most one an hour.
- An app behind a separate sign-in, such as a company's, starts over once after it has been idle. Only then does Comms Hub
  know which site is the app's own; until then its alerts may be missing.
- What a site keeps only until the browser is closed outlasts a sleep, on Windows in the memory of Comms Hub, encrypted and
  never on disk. It ends with Comms Hub: a site may then ask you to sign in again if you did not choose its "stay signed in".
  What it keeps for a single page (`sessionStorage`) goes with that page.
- A new sign-in is written to the disk a few seconds after you have left a known sign-in page, and before the computer
  sleeps. After a power cut within the first minute a site may still ask again: some keep their sign-in in a storage of their
  own (`localStorage`), and no program can tell the browser when to write that.
  If the browser is ended by force just while it writes there, that one change is lost and, as a rule, nothing after it: Comms Hub looks
  for such a place before the browser starts again. Else the browser may lose whatever the app keeps there, at one start after the other.
- On Windows a download no longer keeps an app awake once you close the pop-out that started it. An app may take a few
  seconds to open again right after it was closed: Edge has to let go of its sign-in first. If another program holds it, such
  as a backup, the app says so instead of opening signed out, and is tried again.
- When Edge has updated itself, Comms Hub opens its pages again in the new version. It waits until nobody has used it for
  ten minutes and no page holds anything unsaved, a call, sound or a download. After a day without such a moment it asks you
  to restart it.
- Without a graphics card (Linux), pages and windows are drawn without OpenGL, which would only be simulated and needs more
  than 100 MB for that. `--self-test` prints which way it is. Setting `QT_QUICK_BACKEND=rhi` brings OpenGL back.
  An app that is awake but not in view keeps two pictures as large as its page there, and a third is made again when you open
  it. The two follow the size of the page, and to a page another size would be a new layout: chats would lose their place. So
  many apps awake in a very large window need much memory. Sleep helps.
- On Linux the encryption, while it is on, is a small program of its own, `comms-hub-vault`. It takes about 4 MB.
- The dock and the full window never exist at the same time, and only the theme in use is in memory. Dialogs, the find bar
  and the update check exist while they are in use.
- Lists that a page could fill (notifications, questions, pop-outs, waiting messages) all have a limit.
- The figures in the panel are measured only while it is open, every 5 seconds, and every 30 while another window is in use
  and no app comes or goes. One stays until it is off by more than 5 % and 8 MB.
  On Linux they are proportional shares (PSS), so memory that processes share is counted once. The packages keep the page
  processes closed, and there the share is an estimate. On Windows they are private working sets.

Every object has one owner, which the type shows: `std::unique_ptr`, a Qt parent, or a borrowed `QPointer`. On exit
pages go first, then their profiles, the engine and the program.

### Gmail, checked every five minutes

On trial, and for Gmail only, a second Gmail too: "When not in use" in the panel, or the app's right-click menu, has "Check every 5 min". Gmail then falls
asleep after the time at "Sleep after", also with "Put idle apps to sleep" off. Every five minutes its page opens out of sight for about 20 seconds, its
unread number is read, and the page closes. If there are more than before, you get an alert: "7 unread", but not who has written. Until you open it, that
page gets no sound, asks nothing, downloads nothing and opens no window.

**What it is good for:** it saves memory. Whether it saves battery is not known. Model pages on Linux, no real mailbox: awake, a light one held 57 MB and a heavy one
161 MB. Checked, that makes 5 and 11 MB on average. One check took 0.6 to 1.6 seconds of processor time.

What it can't do, compared with "Stay awake":

- Alerts come about five minutes late.
- It compares numbers and knows no mails. If you read one mail on the phone and a new one comes before the next check, the number is the same, and there is no
  alert. Another message in a conversation that was unread already probably changes nothing either. With tabs in the inbox, Gmail counts "Primary" alone.
- The first check after a start of Comms Hub only learns the number. What came before it, over night for example, is on the icon, without an alert.
- A mail that arrives just while Gmail falls asleep may be in the number on the icon only.
- There are no checks without a network, on a metered one, with the battery saver of Windows on or with little memory left, and the panel says so. It does not say
  that there are none while no app at all is open and, on Windows, when nobody has used the PC for an hour.
- Signed out, it is not checked. To be sure of that, Comms Hub keeps the page open for two minutes, once. It says so, and goes on when you have opened
  Gmail and are signed in there, also if you have signed in again through Calendar or Tasks.
- If three checks in a row read nothing, Comms Hub says so and tries once an hour. So it is with Gmail in a language whose word for "Inbox" it does not know.
- If Comms Hub or its browser is ended by force during a check, Gmail's newest sign-in can be lost, as with any open page.
- With the encryption on Windows, Gmail and the apps that share its sign-in are encrypted only when you quit. The settings name them.

Nobody has tried it for long with a real account. If Google asks you to sign in again or warns you of something unusual, choose "Sleep" and please
[say so](https://github.com/ZevosSky/Comms-hub2/issues).

## Pace

How often a page draws depends on who can see it, and that saves power. The page you use, calls, streams, films, sound,
uploads, downloads and what you type are never slowed, and messages and connections never wait for a picture.

| The page | Pictures |
| --- | --- |
| Behind another app, in a window that is closed or minimised, or in a folded dock | none |
| In a window of which the desktop has shown nothing for a second, such as on another virtual desktop (Linux) | none * |
| In view, in a window or the dock, while you have used another window for three seconds (Linux) | 5 a second * |
| Any other | as many as the screen can show |

\* Not while the page is in a call, shows a stream or a film, plays sound, loads, or holds an unsent message. A page that does
not say what it does runs at full speed.

- A key, a click, the wheel or the pointer over the page brings full speed back at once. Sound does as well. A film without
  sound that begins in a slowed page is noticed after three seconds at most.
- When an app sends an alert or its title changes, it has full speed for a moment, so that what is new is there at once.
- GIFs, animations and clips that are muted and start over for ever are decoration: they slow down with their page.
- The timers of a page that nobody sees run once a second. After a minute Chromium would let them run only once a minute.
  That is turned off on Linux: an app that looks for news with a timer would have it that late.
- "Slow down unused pages" in the settings turns the third line off.
- Without a graphics card a moving picture in the app you use costs a lot of processor time in a very large window: Qt
  WebEngine hands over the whole page for every picture, however little of it has changed.
- Turn it off if you share the window of Comms Hub in a call of another program: the others would see 5 pictures a second
  while you work elsewhere. The same goes for a moving chart you want to watch on a second screen.

## Renew what the packages are made of

```bash
python3 packaging/renew.py
```

It writes the newest Qt WebEngine and all below it to `packaging/linux/conda.lock`, the newest Qt for Windows, WebView2 SDK, NSIS
and micromamba to `packaging/downloads.txt`, each with the hash of every file, and to `packaging/engine-minimum.txt` which engine
counts as old from now on. It needs Linux and the program `zstd`. Qt for Windows stays below 6.13, which is said to run on
Windows 11 only. Look at what has changed, build and test it, and commit the files together.

`.github/workflows/newer-engine.yml` looks every Monday whether this is due and keeps one issue about it.

`renew.py` also renews `src/update/authorities.inc`: who may sign the certificate of a release. That is Sigstore, which GitHub uses, and
its present authority ends on 5 October 2031. A new one is taken up only when Sigstore's packages for Python and for JavaScript
both name it. `renew.py --authorities` does this part alone. A release that knows the new one has to be out before GitHub signs with
it, or else older programs can only point to the release page.

## Make a release

Once, in the settings of the repository on GitHub:

- **Environments**, a new one with the name `release`: yourself as required reviewer, "Prevent self-review" off, and under
  "Deployment branches and tags" only tags `v*`. Its name is a part of every proof, so nothing that you have not approved can ever
  pass for a release. Without a reviewer `release.yml` stops at once.
- **Rules**, one for the tags `v*`: only you create them, and nobody moves or deletes them. And switch on immutable releases.
- Whoever has your account, or a token that may do everything in your name, can approve as you do. `gh auth login` stores such a
  token on your PC, and a classic one with the scope `repo` is one, too. So protect the account with a passkey and keep no token
  that you do not need.

Two things in the files have to be right, and `release.yml` stops if one of them is missing ("-"):

- `RepositoryId` in `src/update/Source.cpp`, the number that `gh api repos/ZevosSky/Comms-hub2 --jq .id` prints.
- The hashes of Qt for Windows in `packaging/downloads.txt`. For another version of Qt the step that fetches it in a run of
  `build.yml` prints the lines that belong there, and `packaging/renew.py` writes them itself.

The text of a release is `packaging/release-notes.md`. Read it and "Before you install it" on this page before you set the tag: what they call
"not tried" may have been tried by then, and a newer engine for Linux may call itself another Chrome. What is new you write above the text
in the draft. Before the first release, also delete the paragraph "There is no release yet" at the top of this page.

Then for each release:

1. Raise the version in `CMakeLists.txt` and `packaging/windows/comms-hub.rc`, commit, and push it to `main`. Then start the Build
   workflow for `main` by hand. That run takes the place of the one from the push. It also installs the `.rpm` on Fedora and openSUSE and
   compiles everything with Visual Studio 2022, as the release will. Only when it is green push the tag `v<version>`: a tag stays, so a
   mistake found after it has used up the number.
2. GitHub builds and tests everything and then waits for you: approve it in the run of the workflow.
3. It signs, and then asks the code of the new program on Linux and Windows whether it would take these files. If not, there is no
   release.
4. Look at the draft and publish it.

A bad version is out? Tick "Set as a pre-release" on it. If GitHub refuses that because the release is immutable, delete the release and
leave the tag. Either way programs that have not fetched it yet are no longer offered it. Then repair it and release a higher number:
whoever has the bad one gets only that. None of this has been tried yet.

Do not rename the repository, its owner, `release.yml` or the environment, and keep the repository public: programs that are
installed already ask for just these.

## Source

| Folder | |
| --- | --- |
| `src/core` | Rules without windows or an engine: settings, the ready-made apps, links, badges, shortcuts, sleeping |
| `src/boxes` | Questions and messages, wherever they come from. The style sheet of the theme gives them their look |
| `src/platform` | What the desktop is asked about screens and windows; in `dock`, one file for each way to place the dock |
| `src/platform/dock/layer` | The module for the dock on Wayland, with the protocols it speaks |
| `src/engine` | The interface to a browser engine, and its versions for WebView2 and Qt WebEngine |
| `src/ui` | What is shown (the models), how it looks (`Theme`, `themes`), and the widgets by place |
| `src/vault` | The key for encrypted profiles and the places where it is kept. For Linux also the encryption, the helper that shows the encrypted folder, and the move of the profiles into it and back. For Windows the encrypted file that a profile is while its app sleeps |
| `src/app` | The program: connects the three, and the desktop (tray, notifications, login item, updates) |
| `src/update` | Which version starts and which one was the one before; whether a file of a release is genuine; in `root`, the program that installs one as root; in `tools`, the check for `release.yml` |
| `src/starter` | `comms-hub.exe` for Windows: starts the newest version that works |
| `tests` | Qt Test programs; `wayland` holds a small desktop for the dock, `windows` a test on a real one, `lab` questions to the real Edge, to Windows, to Qt WebEngine and to the finished Linux program |

To run the tests with memory checking (GCC or Clang):

```bash
cmake -G Ninja -S . -B build-test -DCMAKE_BUILD_TYPE=Debug -DCOMMSHUB_SANITIZE=ON
ninja -C build-test && ctest --test-dir build-test --output-on-failure
```

`tests/update/make_proof.py` makes proofs with a key of their own, for the tests. Only a build with `-DCOMMSHUB_UPDATE_TEST=<folder>`
trusts such a key, see `src/update/Module.cmake`: never give one to anybody. With it, `tests/update/archive.py` lets the `.tar.xz` update
itself from a server on this PC, again and again, also from false and broken files. For the installer `tests/windows/update.ps1` does
that, on GitHub's Windows: `.github/workflows/windows-lab.yml` with "update". `COMMSHUB_NOISE=100000 build-test/tst_update_proof noise`
changes the good proof so many times by chance and looks for one that still counts.

The engine tests need a display and a user other than root and, on Ubuntu 23.10 and later, an AppArmor profile for
`build-test/comms-hub`, `build-test/tst_engine_views`, `build-test/tst_engine_devtools`, `build-test/tst_engine_vault`,
`build-test/tst_engine_checks` and `build-test/tst_app_mail`, made as in "Build on Linux". Those for the encrypted folder are skipped without `fuse3`.

- `COMMSHUB_SELF_TEST_STORAGE=mended build-test/comms-hub --self-test` ends the browser by force (on Linux only the pages) and starts
  again for three minutes, and says at the first loss what lies on the disk. With `unmended` Comms Hub does nothing about it. On GitHub's
  Windows: `windows-lab.yml` with "storage".
- `COMMSHUB_TEST_MOUNT=1 build-test/tst_engine_views` runs all tests of the engine on the encrypted folder.
- `COMMSHUB_TEST_KILLS=40 build-test/tst_engine_vault losesNothingToAKill` ends the browser, the helper and both by force while a page
  writes, 40 times each. For before a release; the usual run does it twice.
- `COMMSHUB_TEST_CHECKS=300 build-test/tst_engine_checks losesNoSignIn` checks a sleeping mail so many times as the program does it, in twelve minutes,
  against a model service that refuses an old sign-in. `COMMSHUB_TEST_KILLS=40 build-test/tst_engine_checks outlastsAnEndByForce` ends the program by force
  during 40 checks. The usual run does a few of each, in shorter times, in two minutes. On GitHub's Windows: `windows-lab.yml` with "checks" for both, in
  about half an hour, and with "M" for what 300 openings cost Edge: cookies that are old or gone, and memory.
- `tests/powercut/README.md` says how to find out what a power cut leaves of the encrypted profiles, beside plain ones. That needs root, and
  switches nothing off.

Qt WebEngine has a deadlock: on Linux the whole program can stop for ever while an app is opened. That needs pages that are drawn without
"native buffers", above all with Nvidia's own driver. Comms Hub keeps clear of it: until a new page has its first picture, which takes about a
tenth of a second, the other pages keep the picture they have (`OpeningGate`). They wait for five seconds at most, so a first picture that takes
longer leaves the danger as it was. Then `FreezeWatch` notices the freeze, and the program starts again. `freeze_lab` brings the freeze about
within seconds in Qt's own views, and shows that the watch notices it there and that the views of Comms Hub do not freeze. Its script runs all of
it in 15 minutes at most and ends with a table. It is no part of `ctest` and needs `gdb`, `Xvfb`, such a profile as above, and for the way
through Vulkan the package `mesa-vulkan-drivers`:

```bash
ninja -C build-test freeze_lab
tests/lab/freeze_lab.py build-test/freeze_lab --vulkan /usr/share/vulkan/icd.d/lvp_icd.json
tests/lab/freeze_lab.py build-test/freeze_lab --here    # On the screen and the graphics card of this computer
```

On Windows there is one more test, for a real desktop: resolutions, scales, the tray, Explorer, windows of others on top,
and "Leave this page?", which needs a real click. It moves the mouse, changes the resolution, restarts Explorer and takes
pictures of the whole desktop, so close first what nobody should see:

```bat
cmake --build build --config Release --target desktop-test
build\Release\desktop-test.exe build\Release\comms-hub.exe <folder for the pictures> --yes
```

`--only maximised,film` runs a part of it; a wrong name prints the right ones.

`-DCOMMSHUB_ENGINE=none` builds everything with empty pages in place of an engine, for work on the rest.

The tests draw the interface into pictures, in every theme, light and dark:

```bash
COMMSHUB_SHOTS=<folder> QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 build-test/tst_ui_look pictures
COMMSHUB_SHOTS=<folder> QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 build-test/tst_ui_picker pictures   # "+", and all icons
```

A program of its own presses everything at random, or one control hundreds of times, and looks whether what one sees is still
right. It is not part of the normal build; `tests/stress/README.md` says how to run it and how to play a failure again:

```bash
ninja -C build stress
QT_QPA_PLATFORM=offscreen tests/stress/tools/stress.py run --program build/stress --out <folder> --seeds 1-10
```

Every build on GitHub does the same for about two minutes on Windows and on Linux, with real pages and a real mouse.

A new ready-made app is one row in `src/core/Catalog.cpp` and a picture in `resources/icons`. The row says only what is known
for sure to belong to that provider; `Catalog.h` says what must never be in one. The colour of its mark stands in
`src/ui/Theme.cpp`, and what one should know before signing in, if anything, in `src/ui/Words.cpp`.

A new theme is one file in `src/ui/themes`, its function in `Themes.h` there, and one line in the table in
`src/ui/ThemeHost.cpp`; the first line of the table is the default. `src/ui/Theme.h` says what it can change. Most views take
their measures in a struct (`TitleBarLook`, `FindBarLook` and so on), and `src/ui/panel/RowPanel.h` does everything about the
panel but the places of its rows. The tests run every window in every theme of the table.
