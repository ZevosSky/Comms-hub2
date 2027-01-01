Comms Hub, portable version

Start it with bin/comms-hub. To have it in your desktop's menu, run ./install-launcher.sh as your own user.

Ubuntu 23.10 and later: the app opens no page until AppArmor allows it to build its sandbox. install-launcher.sh shows the
two commands for that. On Debian and Ubuntu the .deb does all of this by itself.

Needs a 64-bit PC with glibc 2.28 or later and the usual libraries of a desktop (X11 or Wayland, OpenGL, fontconfig, ALSA).
For sound with PipeWire or PulseAudio it needs their ALSA plug-in (Debian, Ubuntu: pipewire-alsa or libasound2-plugins).
To encrypt your sign-ins on the disk, which is a switch in the settings, it needs fusermount3 (in nearly every distribution the
package fuse3).
For printing on paper it needs CUPS (Debian, Ubuntu: libcups2). Without it there is still "Print to file (PDF)".

The engine in this version plays no H.264 video and no AAC sound, checks no spelling and cannot share a screen on Wayland. It
gets security fixes only with a new version of Comms Hub. Those come by themselves as long as this folder and the one above
belong to you alone and the program xz is there; the settings can turn it off. An update replaces this folder, so keep nothing
of your own in it. Until the new version has run for a while, the old one lies beside it in .comms-hub-native.update.

To remove it, delete this folder and the menu entry below ~/.local/share. Your settings and sign-ins are in
~/.config/Comms Hub Native. If you have encrypted the sign-ins, their key is in your keyring, as "Comms Hub: key of your apps'
data", or in a file in ~/.local/state/comms-hub-native. The licences of the bundled software are in the folder licenses.
