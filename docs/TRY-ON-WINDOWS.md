# What only a real Windows PC can show

GitHub's machines test every build, but they have no graphics card, no second monitor, no sound and no accounts. This is what is left for a person.
It is sorted by weight, so stop wherever you like: the first part alone decides whether there can be a release.

What an agent can check by itself on your PC, and with you beside it, is in [WINDOWS-CHECK.md](WINDOWS-CHECK.md).

## Get it (5 minutes)

1. Sign in to GitHub and open the newest [build with a green tick](https://github.com/ZevosSky/Comms-hub2/actions/workflows/build.yml?query=branch%3Amain+is%3Asuccess).
   At the bottom of its page take `comms-hub-native-windows` (27 MB).
2. If Comms Hub is running, choose "Quit Comms Hub" in the menu of its tray icon.
3. Unpack the download and start `Comms-Hub-Native-Setup.exe`. It goes over the copy that you may have; apps, settings and sign-ins stay. It is not signed, so
   Windows warns: "More info", "Run anyway". If Windows gives no way past it, stop there. That is a result.

- **Keep the old app,** installed and signed in, until this one has held your sign-ins for a day. Do not run both at once, or every alert comes twice.
- **Leave "Encrypt sign-ins (trial)" off.** It failed on a real PC in December and has been repaired since. The agent's list tries it with an empty folder first.
- **Have at hand:** the phone for the second step, and Messenger's PIN. Without the PIN stop at the question for it, since a reset can cost you old chats.

## 1. Sign-ins: these decide about a release (20 minutes)

| | Do this | Right is |
| --- | --- | --- |
| 1 | **Gmail:** sign in, best with a second account first | The inbox. If Google says "This browser or app may not be secure", note the exact words and do not try again |
| 2 | Calendar and Tasks | Signed in already, through Gmail |
| 3 | Slack, Discord, Messenger, Teams, those that you use | Each opens its chats. A sign-in window that opens by itself closes by itself |
| 4 | Wait until an app has fallen asleep (ten minutes after you left it), then open it | Still signed in |
| 5 | "Quit Comms Hub" in the tray's menu, start it again | Still signed in, everywhere |
| 6 | The next morning | Still signed in, above all Google and Slack |

## 2. Nothing may get lost (15 minutes)

| | Do this | Right is |
| --- | --- | --- |
| 7 | Start a mail in Gmail, type two lines, use another app for 12 minutes | The text is there, and the list of apps in the settings says "unsent message". **If it is gone, stop here and report it** |
| 8 | "Quit Comms Hub" with that mail still open, then "Cancel" | It asks before it quits, and the text is still there |
| 9 | Put the PC into standby with Comms Hub open, and wake it | The pages come back by themselves, no black areas |
| 10 | Right-click an app, "Stay awake for alerts". Open another app, and have somebody write to you | An alert, and a click on it opens the right app |
| 11 | Settings, "Start at login", then restart the PC | It is there in the tray, once, and signed in |

## 3. Calls, sound and pictures (15 minutes)

Nothing of this has ever been tried with a real camera, microphone or stream.

| | Do this | Right is |
| --- | --- | --- |
| 12 | Discord: join a voice channel, watch a stream, share a window | You hear and are heard, the stream is smooth, and only the window you chose is shared |
| 13 | Discord in the dock: the stream goes on while you work in another program | It stays above the other windows and does not stutter |
| 14 | A Slack huddle, a Teams call, a Messenger call | It works, or it says which browser it wants. Note the words |

## 4. What needs your eye (10 minutes)

These have no right or wrong. What you think of them decides.

- **The drops and the glass.** Click through the apps on the left and through the settings. Does the movement feel right, too slow, too much? Now switch off
  "Transparency effects" in Windows' settings (Personalization, Colors): still good without glass?
- **The tall letters of the titles.** Only titles should have them. Do you see one somewhere else, or a size that does not fit beside its neighbours?
- **"Type" and "Soft", light and dark** (Settings, "Appearance"). Is anything hard to read on your screen?
- **The dock.** Press "Dock mode" in the title bar, best while an app is still opening: the page has to fill its place. Pull the strip to another corner. Fold it
  with Escape, pull it out again at its handle. Does it get out of the way of a film that fills the screen?
- **The line that says an app is asleep.** It comes at most once an hour. Useful, or in the way?

## 5. Windows and monitors (10 minutes)

- Windows key and an arrow, left and right: the window fills half of the screen, without a gap.
- With a second monitor: move the window and the dock across, best between different scales. Unplug the monitor that they are on, and plug it in again. Both stay
  within reach and go back.
- Change the resolution or the scale while Comms Hub is open.

## 6. Memory, the reason for all of this (10 minutes)

Open the same apps in the old program, wait three minutes, and read "Memory" in the Task Manager for the whole group. Quit it, and do the same with the new one. Edge's
part may stand in a group of its own ("WebView2"). A rough figure is enough; the agent's list measures it exactly. Report the figures whichever way they come out.

**What real apps need.** The settings show the memory of each app ("MB in use"). Note it for Gmail, Slack, Discord and Teams after five minutes, and which of them have "Stay
awake for alerts" on. So far only test pages have been measured, and an app that stays awake keeps all of it all day.

**With and without hardware acceleration** (10 minutes more). This needs build 57 or a newer one.

1. Start Comms Hub as always, open the same three or four apps, with a stream or a film in one, wait three minutes. Note the memory and the processor time of the whole
   group in the Task Manager, and how the stream and scrolling in a long chat feel.
2. "Quit Comms Hub" in the tray's menu. Then press the Windows key and R, and enter this. It lasts until the next start, nothing is changed for good:

   ```
   "%LOCALAPPDATA%\Programs\Comms Hub Native\comms-hub.exe" --no-gpu
   ```
3. At the end of the settings, by the version, it says "no GPU". If it does not, Comms Hub was still running: quit it and start it again like that.
4. Do the same as in 1, with the window as large as you use it. Then quit, and start it as always.

Less memory and nothing that stutters: then a switch in the settings is worth it. More memory, or a processor that works hard: then it stays as it is.

## 7. If you have them

- **Google Messages,** with an Android phone that has the app of that name: "+", "Google Messages". Where does it stop, if it does?
- **WeChat,** if its program is on the PC: "+", "WeChat". Its button has to bring WeChat to the front, when it is closed, minimised or behind other windows.

## 8. Could a chat be checked every five minutes? (10 minutes for each app)

Planned: an app that sleeps, and is opened out of sight every five minutes to read its unread number. Gmail comes first. Discord, Teams and Messenger open with a chat in
front, and that might mark its newest message as read. Today's program can show whether it does: an app that stays awake opens in the same way when Comms Hub starts.
You need a second account, or somebody who helps.

| | Do this | Right is |
| --- | --- | --- |
| 15 | Open the chat with the second account, right-click the app, "Stay awake for alerts". Open Gmail, then "Quit Comms Hub" in the tray's menu. Write to yourself from the second account. Start Comms Hub and leave that app alone for two minutes | A number on its icon, and the second account sees no "seen" |
| 16 | Look at yourself from the second account meanwhile | Note whether you are shown as online, and for how long |
| 17 | Now open the app | The message is still marked as unread |

Afterwards switch "Stay awake for alerts" off again, if you do not want it.

## What to report

The number of the line and one sentence are enough: "3: Slack signed in, but asked again after the restart." For a refusal the exact words help most. This repository is
public, so no pictures of your messages, no addresses and no names in an issue.

**Not yet:** updating from one version to the next. That needs a practice release. Before it, every test build is uninstalled once (your sign-ins stay).
