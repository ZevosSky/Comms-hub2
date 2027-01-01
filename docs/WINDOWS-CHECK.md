# Checking Comms Hub on a real Windows PC

This is for the agent on the owner's own Windows PC. The PC is in use, with real accounts on it. Read all of this first, then work from top to
bottom. The owner has a shorter list, [TRY-ON-WINDOWS.md](TRY-ON-WINDOWS.md). Ask what of it is done: that need not be done twice.

Comms Hub shows Gmail, Google Calendar and Tasks, Discord, Messenger, Slack, Teams and other web apps in one window. It is a C++20 program with
Qt 6 and Microsoft's WebView2 (Edge). It replaces an Electron app of the same name, version 1.4.0, which may be installed here as well.

GitHub's machines run the unit tests, the self-test, the desktop test and a stress test with every build. Of those only the self-test is worth
doing here as well. Your job is what those machines cannot show: a real graphics card, real monitors, a virus scanner, a PC on which much else
runs, standby, real memory use, and, with the owner at the keyboard, real accounts.

**Where this stands:** the first look with an empty folder was done on 2026-12-29, on a PC with one screen and with run 52582512500. It found five
faults ([issue 1](https://github.com/ZevosSky/Comms-hub2/issues/1)). All five have been worked on since, and on GitHub's machines they are gone. **Whether
they are gone on a real PC is what part 1 is for now,** above all the self-test with `--encrypt`, which failed there two times out of two. It takes
about 45 minutes. **Part 2 has never been done: the real accounts, a second monitor, the memory.** The update comes later, with a practice release.
Installing and "Start at login" are on the owner's list.

## Rules

1. **The owner signs in, you never do.** Never type, ask for, read or write down a password, a code, a PIN or a passkey. What you read or see goes
   to the company that runs you, and into your log. So once an account is open, take no picture of the screen and read no page, also not by
   accessibility, unless the owner says yes to that very one: ask them what they see. Before that, a picture shows Comms Hub's window only.
2. **A sign-in that is refused is not tried a second time,** not on another way either. Refused means that the service does not want this program
   or suspects something: "may not be secure", "unusual activity", "too many tries". Write down the words and go on with the next app. A password
   that was mistyped the owner may correct once.
3. **No Comms Hub with real accounts is ended by force,** old or new, by nobody: it can lose sign-ins and messages. It ends only with "Quit Comms
   Hub" in the menu of its tray icon, and when it then asks a question, the owner answers it. If it hangs, leave it alone, write down since
   when, and ask the owner. Elsewhere end only what you started yourself, by its process id, and never `msedgewebview2.exe` by its name: Teams,
   Outlook and Windows use it too.
4. **Where real accounts are,** leave "Encrypt sign-ins" as it is, in a new folder off, and never use "Remove app", "Sign out and clear data",
   "Forgotten?" or "Start afresh".
5. **Do not open what holds sign-ins or addresses:** no file in `%LOCALAPPDATA%\Comms Hub Native`, in `%LOCALAPPDATA%\Comms Hub Trial` or in the
   old app's folder, `%APPDATA%\Comms Hub`. You may list sizes and dates of folders.
6. **Run no script and no test from the repository,** above all not `desktop-test.exe` and the stress test: they take over the mouse and the
   keyboard, change settings, restart Explorer, or install and remove Comms Hub. You need no build either, only the package from 1.1. A small
   script of your own that only reads is fine, below `%TEMP%\comms-hub-check`.
7. **Install, delete and uninstall nothing,** and change nothing about the PC: no drivers, no registry, no scheduled task. If a check needs a
   setting, the owner changes it and puts it back. No protection is switched off, not by the owner either: virus scanner and its quarantine,
   SmartScreen, Smart App Control, two-step sign-in. What they prevent is a result.
8. **Publish nothing.** The result is one file on this PC, see "The report".
9. If something looks like lost data or a lost sign-in: stop, touch nothing else, and tell the owner.

**The mouse and the keyboard belong to the owner.** While they work, press buttons by accessibility (UI Automation) or with clicks that are sent
to the window, and never bring a window to the front. That shows less than a hand does, so say in the report which of the two it was, and when
something does nothing, have the owner press it before you call it broken. What needs a real mouse is marked **by hand**: ask for ten minutes in
which either the owner does it or the PC is yours.

## Part 1: an empty folder, nobody signs in

### 1.1 The program

```powershell
$folder = "$env:TEMP\comms-hub-check"
gh run list -R ZevosSky/Comms-hub2 --workflow build.yml --branch main --status success --limit 1
gh run download <run id> -R ZevosSky/Comms-hub2 -n comms-hub-native-windows -D "$folder\package-<run id>"
Expand-Archive "$folder\package-<run id>\Comms-Hub-Native-windows-x64.zip" "$folder\zip-<run id>"
```

Take run 53087915622 (build 57) or a newer one. An older build does not have all the repairs, nor `--no-gpu`.

These are the only commands of `gh` that you need. If it is not there or not signed in, the owner downloads the artifact with the browser. Leave
`Comms-Hub-Native-Setup.exe` where it is. Note the run id, the commit and the SHA-256 of the .zip (`Get-FileHash`), Windows' version, whether the
PC is on battery, the memory, the graphics cards, each monitor's resolution and scale, the version of the WebView2 runtime, and how many processes
and handles there are (`Get-Process | Measure-Object HandleCount -Sum`).

### 1.2 The self-test

It has a temporary folder, shows no window and speaks only to servers on this PC. It disturbs no other Comms Hub, and none disturbs it. But run
one at a time and start nothing large beside it: every step has a limit of time, and the whole has 290 seconds.

```powershell
foreach ($run in '--self-test', '--self-test --encrypt') {
    $p = Start-Process "$folder\zip-<run id>\comms-hub.exe" $run -PassThru -RedirectStandardOutput "$folder\$($run -replace '\W').txt"
    $null = $p.Handle                       # Without this the exit code stays empty.
    "$run : $(if ($p.WaitForExit(360000)) { "exit code $($p.ExitCode)" } else { "not done after 6 minutes, process id $($p.Id)" })"
}
```

Right: exit code 0 and a last line "Every check passed". Keep the file of one that failed, and run that one once more. If `--encrypt` fails again, note
how many processes and handles there were: the cause was that Windows needs long to say who has a file open when very many are.

### 1.3 What was wrong or open the first time

- First the owner quits every other Comms Hub: the tray icons look the same, and you could quit the wrong one.
- **Never start this copy without `--profile-dir`,** also not by a double click. It would open the owner's own folder with the sign-ins.

```powershell
Start-Process "$folder\zip-<run id>\comms-hub.exe" "--profile-dir `"$folder\empty-<run id>`"" -PassThru    # Note the id.
```

| | What to do | Right is |
| --- | --- | --- |
| 1 | Settings: press switches and choices, once by accessibility and once by a click | Both do the same, and it is still so after a new start. Of a choice only one is marked |
| 2 | Open five apps, turn "Encrypt sign-ins" on, quit from the tray | How long is `comms-hub.exe` still there, and how much processor time did it need? It may be up to three minutes, but seconds are expected. After that, `empty-<run id>\vault` has a `.sealed` file for each app that was opened, one for all of Google's. Then turn it off again |
| 3 | **By hand:** Win+arrow left and right, and pull each edge slowly | The window fills half of the screen, and the page follows without a gap |
| 4 | **By hand:** "Dock mode" while an app is still opening, and back to the full window | The page fills its place both times |
| 5 | **By hand:** the tray icon: open, close the window with "Keep running when closed" on, open, quit | Ten seconds after "Quit", with the encryption off, `comms-hub.exe` and its Edge are gone. Go by the process ids |
| 6 | "Find in page" (Ctrl+F) with a word that is on the sign-in page | It is marked, and the bar counts it |
| 7 | Start it three times and watch, with the system's title bar as well | No black or white flash. The title bar is as dark or light as the program |
| 8 | The virus scanner's own history (Defender: Windows Security, Protection history) | Nothing about these files, and all that the .zip holds is still in its folder |

## Part 2: with the owner, with real accounts

About two hours, on one day or two. The owner clicks and types, you say what comes next and write down what they tell you. The old app stays
installed and signed in.

Before it starts, the owner decides:

- **Which accounts take part.** One of an employer or a school only if its rules allow such a program. If a sign-in wants to register or manage
  this PC, stop there. For Google a second account is best.
- **Who gets the calls and the test messages:** a second account of their own, or somebody who has agreed. Before a screen or the camera is shared,
  they close what others must not see.

### 2.1 Start

If the owner has already signed in to something in the new Comms Hub, go on with that one, started as they started it. Otherwise, with a folder that
stays when this round is over:

```powershell
Start-Process "$folder\zip-<run id>\comms-hub.exe" "--profile-dir `"$env:LOCALAPPDATA\Comms Hub Trial`"" -PassThru
```

### 2.2 The accounts, the most important first

The phone for the second step and Messenger's PIN should be at hand. Mails about a "new device" are to be expected.

| | What the owner does | What to write down |
| --- | --- | --- |
| 1 | **Gmail**: sign in | Is it refused ("This browser or app may not be secure"), before or after the password? **This decides whether there can be a release.** The exact words, and the address up to the first `?` |
| 2 | Calendar and Tasks, but not if Google has refused Gmail: it is the same sign-in | Already signed in through Gmail? |
| 3 | **Slack**: sign in with the code from the mail, start a huddle | Does the huddle want Chrome or Firefox? The exact words. Does a second workspace open here or in the browser? |
| 4 | **Messenger**: sign in, then a call | Does everything stay in the window? **Without the PIN, stop at the question for it:** a reset can cost the older chats |
| 5 | **Discord**: sign in, join a voice channel | Hear and be heard; watch a stream; share a window, then a screen |
| 6 | **Teams**: sign in, then a call | A banner about the browser? Camera and shared screen |
| 7 | A sign-in page with a passkey | The window for passkeys comes only after a click |
| 8 | Look at the numbers on the apps' icons | The same as in the app, with none and with some unread? |
| 9 | **Google Messages,** if the owner has an Android phone whose texts are in that app, and not if Google has refused Gmail: "+", "Google Messages", sign in with the phone's Google account, confirm on the phone | Where does it stop, if it does? The exact words, and the address up to the first `?`. Once signed in, the panel must not say "Signed out" |

### 2.3 Drafts, sleep, alerts and a new start

1. **An unsent message.** "Put idle apps to sleep" is on, and "Stay awake for alerts" off for Gmail. The owner starts a mail without a recipient,
   types two lines, opens another app, and leaves it two minutes longer than "Sleep after" says. Gmail stays awake, and the list of apps says
   "unsent message". Now "Quit" from the tray: it has to ask, and the owner presses "Cancel". The text is still there? **If not, stop and report
   it.** Then they discard this mail.
2. **Sleep.** The other apps fall asleep (after that time, or with "Sleep" in the list of apps) and wake. Signed in everywhere?
3. **Alerts.** "Stay awake for alerts" on for one app, another app open, a message to the first. Is there an alert? Is it in Windows' list
   of notifications afterwards? (Expected: no.) Does a click on another one open the right app?
4. **A new start.** Quit from the tray, start it again the same way. Signed in everywhere?
5. **Standby.** Save the report. The owner saves their work, puts the PC into standby for some minutes with Comms Hub open, and wakes it. Do the
   pages come back by themselves? Black areas?

### 2.4 A second monitor, by hand

1. Move the window slowly from one monitor to the other and back, best with different scales. Right size, sharp, no gap?
2. Dock mode (the button in the title bar): pull the strip to the corners of both monitors, fold it, pull it out. Does it stay above other windows,
   and get out of the way of a film that fills the screen?
3. Unplug the monitor that has the window, then the one that has the dock, and plug it in again. Both stay within reach and return.
4. Change the scale of one monitor while Comms Hub is open, and back.

### 2.5 Memory, the old app against the new one

This is the reason for the program, so **report the figures whichever way they come out**. Only with the same apps signed in in both.

1. Close other large programs. Switch off "Stay awake for alerts" (in the old app "Keep alive in background") in both, and note where it was on, to
   put it back. Only one of the two runs at a time.
2. One run: start it, open the same apps one after the other, return to the first, touch nothing for three minutes. Then take ten looks, six
   seconds apart, and keep the middle one. Then all but the first to "Sleep" in the list of apps, three minutes, ten looks. Quit from the tray.
3. Six runs: old, new, new, old, old, new. The list of apps shows which ones are awake: look before and after each measurement.
4. **What counts:** the sums of `WorkingSetPrivate` and of `PrivateBytes` from `Win32_PerfRawData_PerfProc_Process`, and the number of processes, each
   once by its id. Old: `Comms Hub.exe` and its children. New: `comms-hub.exe`, every `msedgewebview2.exe` whose command line holds
   `--webview-exe-name=comms-hub.exe`, and their children. Print no command lines: they hold paths and names. Compare one sum with the Task Manager.
5. **The graphics process by itself,** in every run: the same two figures for the one whose command line holds `--type=gpu-process`, and what Windows says of
   it in the counters `\GPU Process Memory(pid_<id>*)\Dedicated Usage` and `\GPU Process Memory(pid_<id>*)\Shared Usage`. It is the most that drawing without the
   graphics card could save, and no build machine has a card. Say which card it was: a laptop has two.

**Then the new one alone, with and without hardware acceleration.** `--no-gpu` beside the other options draws without the card until the next start; the settings then
say "no GPU" by the version. It needs run 53087915622 or a newer one. Its self-test first, with an empty folder as in 1.2: `--self-test --no-gpu`.

1. Six runs as above, with, without, without, with, with, without, and the window as large as the owner uses it. Note its size and the scale: without the card, pictures of
   the whole page lie in ordinary memory, so the size decides much.
2. In each, beside the memory by kind of process: the processor time of all processes together during one minute of rest, and during one minute in which a film or a stream plays
   in the open app. The same minute of the same film each time.
3. The owner looks and says: does scrolling in a long chat or the stream stutter, is the text as sharp, are there white or black areas?
4. On a laptop, both cards: which one does Edge use (`\GPU Engine(*)\Utilization Percentage`, by process id), and does the large one wake up for Comms Hub at all?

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

## Part 3: later, only when the owner calls you for it

- **The next day:** still signed in everywhere, above all at Google and Slack? Mails about a sign-in?
- **During a week of normal use:** the two sums of 2.5, the number of handles, and the size of the folder with the sign-ins. Do they keep growing?
  Did it crash, or did an app lose its sign-in?

## The report

One file, `%USERPROFILE%\Documents\comms-hub-windows-report.md`. Write into it after each step. It must be fit for other eyes: no names, no mail
addresses, no text of messages, no names of workspaces, servers or contacts, no user or PC name (write `%USERPROFILE%`), no private pictures.

1. **In three sentences:** can this PC use it every day, and what is the worst thing you found?
2. The PC and the build, as noted in 1.1.
3. A table: number of the check, `right` / `wrong` / `not done`, pressed by hand or not, and one line about it. **Nothing counts as right that nobody
   looked at.**
4. For everything wrong: what was done, expected and seen, the exact words, the time, and whether it happens again (three times, but never a sign-in,
   and not where data is at risk). Keep apart what you saw, what you measured and what you suspect: a cause that was not measured is a guess.
5. The memory, with every single run.

Then tell the owner that it is ready. They read it before anybody else does. The repository is public: if they want it there, they say so, and
leave out what would point to this PC.

## Known already, so only confirm it

- An app that has not been used for ten minutes sleeps and sends no alerts, unless "Stay awake for alerts" is on for it.
- The old app and the new one can both alert if both run.
- If two apps had an alert within ten seconds, a click opens Comms Hub, but no particular app.
- Sign-ins are not taken over from the old app, and with `--profile-dir` its list of apps and its settings are not either.
- "Start at login" is not available in a copy with a folder of its own. "Check now" beside the version fails as long as there is no release.
- The program is not signed, so Windows may warn, or refuse it with Smart App Control on. If it refuses, that is a result: stop there.
