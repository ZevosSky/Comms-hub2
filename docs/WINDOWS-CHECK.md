# Checking Comms Hub on a real Windows PC

This is for the agent on the owner's own Windows PC. The PC is in use, with real accounts on it. Read all of this first, then work from top to
bottom.

Comms Hub shows Gmail, Google Calendar and Tasks, Discord, Messenger, Slack, Teams and other web apps in one window. It is a C++20 program with
Qt 6 and Microsoft's WebView2 (Edge). It replaces an Electron app of the same name, version 1.4.0, which may be installed here as well.

GitHub's machines run the unit tests, the self-test, the desktop test and a stress test with every build. **Do not repeat those, and build
nothing.** Your job is what those machines cannot show: a real graphics card, real monitors, this PC's virus scanner, standby, real memory use,
and, with the owner at the keyboard, real accounts.

The installer, the update and "Start at login" are **not** part of this round. They come later, with a practice release.

## Rules

1. **The owner signs in, you do not.** Never type, ask for, read or write down a password, a code, a PIN or a passkey.
   What you read or see goes to the company that runs you, and into your log. So once an account is open, take no picture of the screen and read
   no page, unless the owner says yes to that very one: ask them what they see. Before that, take pictures of Comms Hub's window only.
2. **Do not open what holds sign-ins or addresses:** no file in `%LOCALAPPDATA%\Comms Hub Native`, in `%LOCALAPPDATA%\Comms Hub Trial` or in the
   old app's folder, `%APPDATA%\Comms Hub`. You may list sizes and dates of folders.
3. **Run nothing from the repository:** no script, no test, no `desktop-test.exe`. The package from 1.1 is all you need. The others take over the
   mouse and the keyboard, change the resolution and other settings, restart Explorer, or install and remove Comms Hub. Some refuse to run
   outside GitHub. Do not get around that, for example by setting `GITHUB_ACTIONS`.
4. **Install, delete and uninstall nothing,** neither the old app nor the new one nor their folders. Create new folders only below
   `%TEMP%\comms-hub-check` and as 2.1 says, and leave them for the owner to delete.
5. **Change nothing about the PC or the accounts:** no drivers, no registry, no scheduled task, no Windows settings. If a check needs a setting,
   ask the owner to change it, and to put it back. **But no protection is switched off, not by the owner either:** virus scanner and its
   quarantine, SmartScreen, Smart App Control, two-step sign-in. What they prevent is a result.
6. **End only programs that you started yourself,** and those by their process id. A Comms Hub with the owner's accounts, old or new, is only ever
   quit from its tray icon ("Quit Comms Hub"), also when you have started it: ended by force it can lose sign-ins and messages. If it hangs, ask
   the owner. Never end `msedgewebview2.exe` by its name: Teams, Outlook and Windows use it too.
7. **In every Comms Hub with the owner's accounts** leave "Encrypt sign-ins" as it is, and never use "Remove app", "Sign out and clear data",
   "Forgotten?" or "Start afresh".
8. **Publish nothing.** No issue, no commit, no upload, and start no workflow: with `gh` only the two commands in 1.1. The result is one file on
   this PC, see "The report".
9. If something looks like lost data or a lost sign-in: stop, touch nothing else, and tell the owner.

## Before you start

Write into the report:

- Windows' edition and build, processor, memory, graphics cards with their driver versions, each monitor's resolution and scale, whether this is
  a laptop and on battery.
- The version of the WebView2 runtime.
- Whether Smart App Control is on: `(Get-MpComputerStatus).SmartAppControlState`, if your Windows knows it. Which virus scanner is active.
- Whether the old Comms Hub is installed, whether it starts with Windows, and whether it is open.
- Whether the new one is already installed: `%LOCALAPPDATA%\Programs\Comms Hub Native`. If so, leave it alone, and ask the owner whether they
  have signed in to anything in it.

## Part 1: what you can do alone

### 1.1 Fetch the program

```powershell
gh run list -R ZevosSky/Comms-hub2 --workflow build.yml --branch main --status success --limit 1
gh run download <run id> -R ZevosSky/Comms-hub2 -n comms-hub-native-windows -D "$env:TEMP\comms-hub-check\package"
```

It holds `Comms-Hub-Native-windows-x64.zip`, which you need, and `Comms-Hub-Native-Setup.exe`, which stays where it is. If `gh` is not there or not
signed in, do not install it and do not sign in: ask the owner to download the artifact with the browser. Note the run id, the commit, and the
SHA-256 of the .zip (`Get-FileHash`). Unpack it to `%TEMP%\comms-hub-check\zip`.

### 1.2 The self-test

It uses a temporary profile, shows no window, speaks only to servers on 127.0.0.1 and takes five minutes at most. It touches no other Comms Hub.
Run it three times without and once with encryption. Together that is some ten minutes, and 24 at most: run it in the background if your shell
ends a command earlier.

```powershell
$folder = "$env:TEMP\comms-hub-check"
foreach ($run in 1, 2, 3, 'encrypt') {
    $arguments = if ($run -eq 'encrypt') { '--self-test', '--encrypt' } else { , '--self-test' }
    $p = Start-Process "$folder\zip\comms-hub.exe" $arguments -PassThru -RedirectStandardOutput "$folder\self-test-$run.txt"
    $null = $p.Handle                       # Without this the exit code stays empty.
    $ended = $p.WaitForExit(360000)
    "$run : $(if ($ended) { "exit code $($p.ExitCode)" } else { "not done after 6 minutes, process id $($p.Id)" })"
}
```

Right: exit code 0, no line with `FAIL`, and a last line "Every check passed". If the exit code is empty, that last line counts. Otherwise keep the
whole file. If a run has not ended, look which process still runs and write that down before you end the one that you started.

### 1.3 The virus scanner

Has it said anything about these files, slowed them down or taken one away? Look at its own history (for Defender: Windows Security, Protection
history), and compare the files in the `zip` folder with those in the .zip.

### 1.4 First look, with an empty folder

- **Never start this copy without `--profile-dir`,** also not by a double click. It would open the owner's own folder with the sign-ins.
- First ask the owner to quit every other Comms Hub: the tray icons look the same, and you could quit the wrong one.
- Before you move the mouse or type, ask the owner to leave the PC to you. Look before each key that this window is in front. Otherwise you type
  into the owner's work.

```powershell
Start-Process "$env:TEMP\comms-hub-check\zip\comms-hub.exe" "--profile-dir `"$env:TEMP\comms-hub-check\empty`"" -PassThru    # Note the id.
```

The built-in apps appear, with the settings of a new installation. Nobody signs in here. If you can see the screen, look yourself; otherwise ask
the owner to look with you.

- Does the window come up at once, sharp, and without a white or black flash? Are the texts sharp on every monitor?
- Do the sign-in pages of all apps appear, without black areas, flicker or wrong colours, also while you scroll? This is the first time that the
  program draws with a real graphics card, so **look at this closely**. Note in the Task Manager whether Edge's GPU process uses the card.
- Settings (gear or Ctrl+,): light and dark, the two looks, every switch once. Is anything cut off or hard to read? "Start at login" says "not
  available here". "Encrypt sign-ins" may be tried in this folder: switched off again, it makes Comms Hub start again. Leave it off.
- Resize the window slowly by each edge, maximise it, and snap it to the left and right (Win+arrow keys). Does the page follow without a gap?
- "Find in page" (Ctrl+F), zoom (Ctrl+plus, Ctrl+minus, Ctrl+0), back and forward, reload.
- Switch on "Keep running when closed" (it is off in a new folder, and then closing the window quits). Close the window: it goes to the tray.
  Open it from there. Then quit from the tray. After ten seconds its `comms-hub.exe` must be gone, and every `msedgewebview2.exe` whose command
  line names `comms-hub-check`. Go by the process ids: Comms Hub shuts other programs out, so its path may read as empty.

## Part 2: with the owner, with real accounts

It takes about two hours, on one day or two. The owner does the clicking and typing where accounts are concerned; you say what comes next, and
write down what they tell you. The old app stays installed and signed in. Whether it goes one day is for the owner to decide, not for you.

- **The owner says first which accounts take part.** One of an employer or a school only if its rules allow such a program. In doubt, leave it
  out. If a sign-in wants to register or manage this PC, stop there. For Google a second account is best.
- **Calls, huddles and test messages reach real people.** Only to a second account of the owner, or to somebody who has agreed beforehand. Before
  the owner shares a screen or the camera, they close what the others must not see.

### 2.1 Start

If the owner has already signed in to something in the new Comms Hub, go on with that one, started as they started it. Otherwise use the .zip with
a folder of its own, which stays when this round is over:

```powershell
Start-Process "$env:TEMP\comms-hub-check\zip\comms-hub.exe" "--profile-dir `"$env:LOCALAPPDATA\Comms Hub Trial`"" -PassThru
```

### 2.2 The accounts, the most important first

Two-step sign-in, phone and, for Messenger, the PIN for encrypted chats should be at hand. Mails about a "new device" are to be expected.
Without the PIN, stop at Messenger's question for it: a reset can cost the older chats. **If a service refuses a sign-in, stop there and look for no
way around it:** too many tries can lock the account.

| | What to do | What to look for |
| --- | --- | --- |
| 1 | **Gmail**: sign in | "Couldn't sign you in. This browser or app may not be secure", before or after the password. **This decides whether there can be a release.** Write down the exact words, and the address up to the first `?` |
| 2 | Calendar and Tasks | Already signed in through Gmail? |
| 3 | **Slack**: sign in with the code from the mail; then start a huddle | Slack may say that a huddle needs Chrome or Firefox. That is suspected: exact words, please. A second workspace: does it open here or in the browser? |
| 4 | **Messenger**: sign in with the second step | Does everything stay in the window? Is the PIN asked for, and do older chats appear? A voice or video call |
| 5 | **Discord**: sign in, join a voice channel | Hear and be heard; watch a stream; share a window, then a whole screen |
| 6 | **Teams**: sign in | A banner about the browser? A call with camera and shared screen |
| 7 | A sign-in page with a passkey | The window for passkeys comes only after a click, never by itself |
| 8 | The unread number on each app's icon | Against the number in the app itself, with none and with some unread |

### 2.3 Sleep, alerts and a new start

1. "Put idle apps to sleep" must be on, and "Stay awake for alerts" off for Gmail. "Sleep after" says how long it takes, usually 10 minutes. The owner
   starts a new mail in Gmail, without a recipient, types two lines, and leaves it for two minutes longer than that, with another app open. Gmail
   must stay awake, and the panel must say "unsent message". **If the text is gone, stop and report it.** The owner discards this one mail
   afterwards.
2. Let the other apps fall asleep (after that time, or with "Sleep" in the list of apps) and wake them. Signed in everywhere?
3. Switch on "Stay awake for alerts" for one app; a new installation has it off for all. Open another app, then have a message sent to the first.
   Does Windows show an alert? Leave it until it goes by itself. Is it still in Windows' list of notifications? (Expected on Windows 11: no.) A
   click on another one: does the right app open?
4. Quit from the tray and start it again the same way. Signed in everywhere?
5. Save the report first. The owner saves their work, puts the PC into standby for some minutes, with Comms Hub open, and wakes it. Do the pages
   come back by themselves? Black areas?

### 2.4 Monitors and the dock

1. Move the window from one monitor to another, slowly, above all between monitors of different scale. Right size, sharp, no gap?
2. Dock mode (the button in the title bar): pull the strip to every corner of every monitor. Fold it, pull it out again. Is it above other
   windows? Does it get out of the way of a film or a game that fills the screen, and come back?
3. The owner unplugs a monitor on which the window or the dock is, and plugs it in again. Both must stay within reach and return home.
4. The owner changes the scale of one monitor while Comms Hub is open, and back again.

### 2.5 Memory, the old app against the new one

Only when the owner is signed in to the same apps in both. It is the reason for this program, so measure carefully, and **report the figures
whichever way they come out**.

- Ask the owner to close other large programs. Only one of the two may run at a time.
- For each program: start it, open the same apps one after the other, return to the first, wait three minutes without touching it, then take ten
  looks, six seconds apart, and note the middle one. Quit it from the tray. Do that at least three times for each, in turn: old, new, new, old,
  old, new. Click only on the icons of the apps, never in a page.
- Two states: all apps awake; and all but one asleep. An app sleeps once it was not used for the time under "Sleep after", or at once with "Sleep" in
  the list of apps. One that is set to stay awake never does ("Stay awake for alerts", in the old app "Keep alive in background"): ask the owner to
  switch that off in both, and back on afterwards. The list shows which apps are awake: look before and after each measurement.
- **All processes count, each once, by its id.** Old: `Comms Hub.exe` and its children. New: `comms-hub.exe` and every `msedgewebview2.exe` whose
  command line holds `--webview-exe-name=comms-hub.exe`, with their children. Print no command lines, neither into the report nor for yourself: they
  hold paths and names.
- Two figures for each: the sum of the **private working set** (`WorkingSetPrivate` of `Win32_PerfRawData_PerfProc_Process`, which the Task Manager
  shows as well) and the sum of the **private bytes** (`PrivateMemorySize64`). Also the number of processes.
- Write a small script that only reads for this, below `%TEMP%\comms-hub-check`, and compare its sum once with the Task Manager.

### 2.6 WeChat's own program

Only if the owner has it on this PC already. Comms Hub offers a button for it, and nobody has tried that with the real one yet. Take no picture of
its window and read nothing in it.

1. "+", then "WeChat". "Added WeChat." means that it was found. If it says that WeChat is not installed, look how Windows has it on its list:
   `reg query HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall /s /f Weixin`, once more with `/reg:32` at the end, then both with `WeChat`, and
   the four again with `HKCU`. Note the name of the entry and its `InstallLocation`, `DisplayIcon` and `UninstallString`.
2. Press its icon while WeChat is not running, while it is behind other windows, while it is minimised, and after its window was closed. Each time
   its window must come to the front, from the full window and from the dock. A second window or a second sign-in is wrong.
3. The owner quits WeChat. Press the icon again and again until its window is there. How long does it take, and how many come?
4. In the dock, with another program's window behind it, double-click the icon. Nothing may happen in that other window.

## Part 3: later

Only when the owner calls you for it. Set up nothing that starts by itself.

- **The next day:** still signed in everywhere, above all at Google and Slack? Mails about a sign-in?
- **During a week of normal use,** as often as the owner likes: the two memory figures, the number of handles (`HandleCount`) of all its processes,
  and the size of the folder with the sign-ins. Do they keep growing? Did it crash, or did an app lose its sign-in?

## The report

One file, `%USERPROFILE%\Documents\comms-hub-windows-report.md`. It must be fit for other eyes: no names, no mail addresses, no text of messages,
no names of workspaces, servers or contacts, no user or PC name (write `%USERPROFILE%`), no pictures with private content.

1. **In three sentences:** can this PC use it every day, and what is the worst thing you found?
2. The PC, and which build (run id, commit, SHA-256).
3. A table: number of the check, `right` / `wrong` / `not done`, and one line about it. **Say plainly what was not done, and why.** Nothing counts as
   right that nobody looked at.
4. For everything wrong: what was done, what was expected, what happened, whether it happens again (try three times, but never a sign-in, and not
   where data is at risk), the exact words of a message, and the time.
5. The memory table, with every single run.

Then tell the owner that it is ready, and let them read it before they pass it on.

## Known already, so only confirm it

- An app that has not been used for ten minutes sleeps and sends no alerts, unless "Stay awake for alerts" is on for it.
- The old app and the new one can both alert if both run.
- If two apps had an alert within ten seconds, a click opens Comms Hub, but no particular app.
- Sign-ins are not taken over from the old app, and with `--profile-dir` its list of apps and its settings are not either.
- "Check now" beside the version ends with "the check failed", because there is no release yet.
- The program is not signed, so Windows may warn, or refuse it with Smart App Control on. If it refuses, that is a result: stop there.
