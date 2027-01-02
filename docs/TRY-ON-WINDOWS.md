# What only a real Windows PC can show

GitHub's machines test every build, but they have no graphics card, no second monitor, no sound and no accounts. This is what is left for a person.
It is sorted by weight, so stop wherever you like: the first part alone decides whether there can be a release.

**Done on 1 January 2027** ([report](WINDOWS-REPORT-2027-01-01.md)): installing, the sign-ins of Gmail, Calendar, Tasks, Discord and Messenger, and "Cancel" with an
unsent mail. Also the comparison with and without hardware acceleration: no switch for it, because without the card a film stuttered and no memory was saved for
certain. **And on 2 January** ([report](WINDOWS-REPORT-2027-01-02.md)): the sign-ins after sleep, after a new start and after a night, lines 4 to 6, and a newer
build over the one that was there. The lines below kept their numbers, so some are missing.

What an agent can check by itself on your PC, and with you beside it, is in [WINDOWS-CHECK.md](WINDOWS-CHECK.md).

## Get it (5 minutes)

1. Sign in to GitHub and open the newest [build with a green tick](https://github.com/ZevosSky/Comms-hub2/actions/workflows/build.yml?query=branch%3Amain+is%3Asuccess).
   At the bottom of its page take `comms-hub-native-windows` (27 MB).
2. If Comms Hub is running, quit it.
3. Unpack the download and start `Comms-Hub-Native-Setup.exe`. It goes over the copy that you may have; apps, settings and sign-ins stay. It is not signed, so
   Windows warns: "More info", "Run anyway". If Windows gives no way past it, stop there. That is a result.

- **To quit** means "Quit Comms Hub" in the menu of its tray icon. That icon is by the clock, mostly behind the small arrow there: right-click it. The X of the window
  quits as well, as long as "Keep running when closed" in the settings is off, as it is at first.
- **Leave "Encrypt sign-ins (trial)" off** until lines 4 to 6 are done. It is repaired, but has been tried only once on a real PC, and not with real accounts.
- **If you still have the old app,** keep it until this one has held your sign-ins for a day. Do not run both at once, or every alert comes twice.

## 1. Still signed in? This decides about a release (5 minutes, on two days)

| | Do this | Right is |
| --- | --- | --- |
| 5 | Quit Comms Hub and start it again | Still signed in, everywhere |
| 6 | The same look on the next morning | Still signed in, above all at Google |
| 4 | Wait until an app has fallen asleep (ten minutes after you left it), then open it | Still signed in |
| 3 | Slack and Teams, if you use them: sign in | Each opens its chats. A sign-in window that opens by itself closes by itself. Then 4 to 6 for them, too |

## 2. Nothing may get lost (20 minutes)

| | Do this | Right is |
| --- | --- | --- |
| 7 | Start a mail in Gmail, type two lines, use another app for 12 minutes | The text is there, and the list of apps in the settings says "unsent message". **If it is gone, stop here and report it** |
| 9 | Put the PC into standby with Comms Hub open, and wake it | The pages come back by themselves, no black areas |
| 10 | Right-click an app, "Stay awake for alerts". Open another app, and have somebody write to you | An alert, and a click on it opens the right app |
| 18 | The same with Messenger | It may be that none comes. Note it, and whether any alert was about something other than a message. Its icon shows only alerts now, no longer the number in the page's title: that one counts Facebook's own notifications as well |
| 11 | Settings, "Start at login", then restart the PC | It is there in the tray, once, and signed in |

## 3. Calls, sound and pictures (15 minutes)

Nothing of this has ever been tried with a real camera, microphone or stream.

| | Do this | Right is |
| --- | --- | --- |
| 12 | Discord: join a voice channel, watch a stream, share a window | You hear and are heard, the stream is smooth, and only the window you chose is shared |
| 13 | Discord in the dock: the stream goes on while you work in another program | It stays above the other windows and does not stutter |
| 14 | A Slack huddle, a Teams call, a Messenger call | It works, or it says which browser it wants. Note the words |

## 4. Gmail, checked every five minutes: a trial (half an hour, then a week)

**Only when lines 4 to 6 are right.** Gmail is opened again and again for this. As long as it is not certain that sign-ins last, nobody could say what has lost one.

Open Gmail, then the settings: "When not in use", "Check every 5 min". From then on it sleeps when you use something else, and every five minutes its page opens out of
sight for about 20 seconds, only to read its unread number. Best with a second Gmail account first ("+", "Gmail").

| | Do this | Right is |
| --- | --- | --- |
| 19 | Open another app. After a quarter of an hour send yourself a mail | An alert within seven minutes. Its number is the one that Gmail shows, and a click opens the inbox |
| 20 | Read that mail on the phone | The number on the icon follows, after eleven minutes at the latest |
| 21 | Click Gmail in the very moment an alert comes, three times in all | It opens within seconds and is signed in |
| 22 | The next morning, with the PC left on | Gmail, Calendar and Tasks are still signed in, and no mail from Google about unusual activity. **If not, choose "Sleep" and report it** |
| 23 | The same for a week with your own account | As in 22. Then the trial is over |
| 24 | In the Task Manager, the memory of Comms Hub with all its Edge, in the morning and in the evening. On a laptop also the battery over an hour, once with "Stay awake" and once with "Check every 5 min" | Write the figures down. They decide whether anybody may say that it saves battery |
| 25 | A call or a stream for a quarter of an hour | It does not stutter every five minutes |

When nobody has touched the PC for an hour, the checks wait. So none at night is right.

## 5. Could a chat be checked, too? (10 minutes for each app)

Discord and Teams open with a chat in front, and that might mark its newest message as read. Today's program can show whether it does: an app that stays awake opens in
the same way when Comms Hub starts. You need a second account, or somebody who helps.

| | Do this | Right is |
| --- | --- | --- |
| 15 | Open the chat with the second account, right-click the app, "Stay awake for alerts". Open Gmail, then quit Comms Hub. Write to yourself from the second account. Start Comms Hub and leave that app alone for two minutes | A number on its icon, and the second account sees no "seen" |
| 16 | Look at yourself from the second account meanwhile | Note whether you are shown as online, and for how long |
| 17 | Now open the app | The message is still marked as unread |

Afterwards switch "Stay awake for alerts" off again, if you do not want it.

## 6. Windows and monitors (10 minutes)

- Change the scale or the resolution while Comms Hub is open, and back.
- With a second monitor: move the window and the dock across, best between different scales. Unplug the monitor that they are on, and plug it in again. Both stay
  within reach and go back.

## 7. Memory (5 minutes)

The settings show the memory of each app ("MB in use"). Note it for Gmail, Discord and the others after five minutes, and which of them stay awake. With real accounts
only one sum has been measured so far, and an app that stays awake keeps all of it all day.

The old program beside the new one has never been measured on a real PC. That is worth it only if you want to install the old one again: open the same apps in
one, wait three minutes, read "Memory" in the Task Manager for the whole group, quit it, and do the same with the other. Edge's part may stand in a group of its own
("WebView2"). Report the figures whichever way they come out.

## 8. What needs your eye (10 minutes)

These have no right or wrong. What you think of them decides.

- **The drops and the glass.** Click through the apps on the left and through the settings. Does the movement feel right, too slow, too much? Now switch off
  "Transparency effects" in Windows' settings (Personalization, Colors): still good without glass?
- **The tall letters of the titles.** Only titles should have them. Do you see one somewhere else, or a size that does not fit beside its neighbours?
- **"Type" and "Soft", light and dark** (Settings, "Appearance"). Is anything hard to read on your screen?
- **The dock.** Press "Dock mode" in the title bar, and work with it for a while. "Collapse" or a click on the open app folds it, its handle brings it back. Escape
  folds it only while the keyboard is outside of the page, so mostly not. Do you miss that?
- **The line that says an app is asleep.** It comes at most once an hour. Useful, or in the way?

## 9. If you have them

- **Google Messages,** with an Android phone that has the app of that name: "+", "Google Messages". Where does it stop, if it does?
- **WeChat,** if its program is on the PC: "+", "WeChat". Its button has to bring WeChat to the front, when it is closed, minimised or behind other windows.

## What to report

The number of the line and one sentence are enough: "3: Slack signed in, but asked again after the restart." For a refusal the exact words help most. This repository is
public, so no pictures of your messages, no addresses and no names in an issue.

**Not yet:** updating from one version to the next. That needs a practice release. Before it, every test build is uninstalled once (your sign-ins stay).
