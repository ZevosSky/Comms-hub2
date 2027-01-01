Gmail, Discord, Messenger, Slack, Teams and any other web app in one window. An independent hobby project, not connected with Google, Microsoft, Discord, Slack, Meta or any other service. They can refuse it at any time.

| System | File |
| --- | --- |
| Windows 10 and 11 (on ARM not tried) | `Comms-Hub-Native-Setup.exe`, or the `.zip` without an installation |
| Debian, Ubuntu | `sudo apt install ~/Downloads/comms-hub-native_<version>_amd64.deb` |
| Fedora (installed on 45, not used there yet) | `sudo dnf install ~/Downloads/comms-hub-native-<version>-1.x86_64.rpm` |
| openSUSE (installed on Tumbleweed, not used there yet) | `sudo zypper install --allow-unsigned-rpm ~/Downloads/comms-hub-native-<version>-1.x86_64.rpm`, once you have compared the file as below: it is not signed |
| Other Linux | the `.tar.xz`, with a `README.txt` |

- **Windows warns,** because the files are not signed: "Windows protected your PC". Compare the file first, as below, and only then choose "More info" and "Run anyway". Where Smart App Control is on, Windows 11 blocks the file. Leave it on, and use the apps in your browser.
- **Linux is a preview.** No H.264 video and no AAC sound, so some clips do not play and Teams may show no camera. No spell checking, no sharing of the screen on Wayland. Only a new release renews the web engine. It calls itself Chrome 140, which Slack refuses as too old. So apps at Slack's own address, and no others, are told the version of the engine's security fixes. Then its sign-in page comes (tried without an account), but Slack can refuse it any day. Discord has refused the engine on GitHub's machines ("Temporary Network Error"), where Chrome and Firefox got its sign-in page; nobody has tried it at home yet. If it happens to you, Comms Hub says that the site has refused the page and offers to open it in your own browser. Discord's own program is another way.
- **Sign in once to each app,** and keep the program you use now until that has worked. Have your second factors and Messenger's PIN at hand, and expect mails about a new device. If the program you use now is the old Comms Hub (Electron): when every app has stayed signed in here for a few days, uninstall it and delete its folder, `%APPDATA%\Comms Hub` or `~/.config/Comms Hub`. That holds a second set of your sign-ins. `Comms Hub Native` is this program and its folder.
- **An app that sleeps sends no alerts.** It falls asleep ten minutes after you have gone to another app, and after a start of Comms Hub it sends none until you open it. "Stay awake for alerts" in its right-click menu prevents both. Messenger may send none at all and shows no unread count, so leave the alerts of your phone on.
- **Texts of an Android phone:** "+" offers Google Messages. You sign in with the Google account of the phone and confirm it there. It has not been tried with a phone yet.
- **What goes out.** Comms Hub asks GitHub for new versions, which shows GitHub your IP address and the language of your system. On Windows the pages run in Edge: its Microsoft Defender SmartScreen [sends Microsoft](https://learn.microsoft.com/legal/microsoft-edge/privacy#smartscreen) information about pages and downloads, and Edge sends diagnostic data, how much is a setting of Windows ([privacy statement](https://aka.ms/privacy)).
- **WeChat:** "+" offers a button that opens WeChat's own program, if it is installed. It has not been tried with the real one yet.
- **Something does not work?** [Open an issue](https://github.com/ZevosSky/Comms-hub2/issues) with your system and the version. Everybody can read it: no pictures of your messages. An answer may take time.

To compare the file on Windows: in PowerShell this has to print the number that `SHA256SUMS` has for it, in capitals.

```
Get-FileHash "$HOME\Downloads\Comms-Hub-Native-Setup.exe"
```

On Linux, with `SHA256SUMS` and `proof.json` in the same folder. The second line needs the [GitHub CLI](https://cli.github.com) and proves who has built the file.

```
cd ~/Downloads && sha256sum --check --ignore-missing SHA256SUMS
gh attestation verify ~/Downloads/<file> --bundle ~/Downloads/proof.json --repo ZevosSky/Comms-hub2 --signer-workflow ZevosSky/Comms-hub2/.github/workflows/release.yml
```
