# Comms Hub on a real Windows PC: the second check

Done on 2027-01-01 (all times are UTC), by [WINDOWS-CHECK.md](WINDOWS-CHECK.md), on the PC of the first check ([issue 1](https://github.com/ZevosSky/Comms-hub2/issues/1)). Part 1 is done, and of part 2 the
sign-ins that the owner made.

## In three sentences

As far as it was tried, this PC can use Comms Hub every day: Google, Discord and Messenger let the owner sign in, but nobody knows yet whether they are still signed in after a new start and on the next day.
Of the five faults of the first check four are gone, above all the one that left sign-ins readable after quitting although "Encrypt sign-ins" was on (tried once, and not yet with real accounts); number 4, the build with Visual Studio 2022, was not tried.
The worst that was found: by what the owner saw, Messenger seems to go by Facebook's notifications and not by new messages, which nobody has checked yet (B), and at every change between two open apps an old picture, in the dock plain white, flashes up for less than a tenth of a second (A).

## The faults of the first check

| | First check, 2026-12-29 | Now |
| --- | --- | --- |
| 1. Encryption after quitting | Three of five profiles still readable when the program had ended, after about a minute with one processor core busy | **Gone.** Five of five encrypted when the program ended, after 9.4 s and with 1.5 s of processor time. Tried once, with five sign-in pages and no account, and 214,000 handles on the PC |
| Encryption while apps sleep | Two of four, 638 s after they had fallen asleep, with 43 s of processor time | **Gone.** Four of four, at most 6 s after the ten minutes that the program waits on purpose, with 1.7 s of processor time |
| `--self-test --encrypt` | Failed two times of two, in five checks | Those five passed three times of three. One run failed another check, see E |
| 2. Switches and choices by accessibility | Showed "On" and did nothing; several values of a choice marked | **Gone.** 55 presses of 55 |
| 3. Half of the screen | The window stayed 2000 pixels wide, half is 1920 | **Gone.** Win+arrow gives 1920 |
| 4. Visual Studio 2022 | Two warnings stop the build with `COMMSHUB_WERROR` | Not tried, nothing was built |
| 5. Self-test under load: "the page does not object to being left" | One run of four | **Gone.** That check passed in 16 runs of 16, four at a time. As a whole only 8 of the 16 passed: two other checks fail under that load, see E |

## The PC and the build

| | |
| --- | --- |
| Build | Run 53087915622 (build 57), commit d2fd3eb |
| SHA-256 | .zip `F8919BD9B2DCC901270B3B6CED1603BC65043F750125A212BDEC39EACA81D6AE`, installer `306533A533CDFEFD85CCE0712CFD09A6B47560CFDDDF7AFB0CFA6947E28ED93A` |
| Windows | 11 Home 26H2, 26300.10251 |
| Processor, memory | AMD Ryzen AI 9 HX 370 with 24 threads, 29.6 GB |
| Graphics | AMD Radeon 890M, which drives the screen, and NVIDIA GeForce RTX 4060 Laptop |
| Monitor | One, 3840x2400 at 250 %, 60 Hz. The taskbar hides itself |
| Power | Laptop, on mains |
| WebView2 | 159.0.4402.78 |
| Load | 359 to 391 processes with 200,000 to 214,000 handles |

## The checks

**owner:** by hand, with the installed program and real accounts; no picture was taken and no page was read. **mouse:** the real mouse and keyboard, moved by a program that had the PC to itself, with an empty
folder. **access:** by UI Automation, with an empty folder. Letters stand for the faults below.

| Check | Result | How | About it |
| --- | --- | --- | --- |
| 1.1 The program | right | | |
| 1.2 Self-test | right | | 107 s, 35 checks |
| 1.2 `--encrypt` | right two times of three | | 131, 150 and 135 s, 38 checks. "all apps were encrypted" 0.5 to 2.3 s after the end. The second run had other work beside it and failed a check that has nothing to do with the encryption, see E |
| 2.5 `--self-test --no-gpu` | right | | 102 s, "no GPU" |
| 1.3/1 Settings | right | access, mouse | In the theme "Type" nine switches, "Sleep after" and "Light or dark" both ways; in "Soft" the two choices by accessibility only. State and `hub-config.json` agreed each time, and one value of each choice was marked. After a new start five changed values were still there |
| 1.3/2 Encryption | right | access | See the table above. Turned off again: it asks, starts itself again after 4 s, all five profiles are back and `vault` is gone |
| 1.3/3 Halves and edges | right | mouse | Left and right exactly half. While an edge is pulled the page is up to 22 pixels behind, then it stands right. Nothing black (7 to 24 pictures of each film were lost) |
| 1.3/4 Dock while an app opens | right | access | Three rounds, there with Calendar, Slack and Discord, back with Tasks, Teams and Messenger: the page's window has the right place and size each time. In the first round no dock came for 15 s, because a window of the check itself filled the screen; when that was closed, it was there |
| 1.3/5 Tray | right | mouse | With "Keep running when closed" on, "X" hides the window and a click on the icon brings it to the front. "Quit Comms Hub" in its menu ends the program in 0.2 s and its Edge in 0.7 s; with five apps open Edge needs up to 1.1 s. The owner's own was closed by "X": no Edge was left 0.7 s after the program |
| 1.3/6 Find in page | right | access, mouse | Marked and counted, also with the keys Ctrl+F, Enter and Escape. On Gmail's public page the count skips a few numbers as one goes from match to match, on Slack's it does not |
| 1.3/7 First pictures | **wrong** with Windows' title bar | mouse | See C. With the program's own title bar seven starts, four dark and three light, without a flash. Windows' title bar is as dark or light as the program, also when that changes |
| 1.3/8 Virus scanner | right | | Nothing about these files. All 31 are as `files.txt` has them, before and after. No crash in Windows' own log either |
| Not on the list: from one open app to another | **wrong** | access | At every change, see A |
| Installing | right | owner | With `Comms-Hub-Native-Setup.exe`, no warning. The file had come by `gh` without the mark of the web, so SmartScreen was not put to the test |
| 2.2/1 **Gmail** | **right** | owner | Signed in. Not refused, and nothing unusual was asked |
| 2.2/2 Calendar and Tasks | right | owner | Signed in already, through Gmail |
| 2.2/4 Messenger | signed in | owner | No call. Its notifications: see B |
| 2.2/5 Discord | signed in | owner | No voice channel, no stream |
| 2.2/8 Numbers on the icons | Discord right, Messenger probably **wrong** | owner | Messenger: see B. Gmail's was not compared exactly |
| 2.3/1 Unsent message | right, as far as it went | owner | Closing the window asks, and says that Gmail holds an unsent message. After "Cancel" the text was still there. The mail was eight minutes old and apps fall asleep after ten, so it is open whether it keeps Gmail awake |
| 2.4/2 Dock, on one monitor | right, but Escape not as described | mouse | The strip pulled to all four corners, folded by "Collapse" and by a click on the open app, opened by its handle, clicked and pulled. It goes away while another window fills the screen, and comes back 0.3 s after that. Escape: see D |
| 2.5 Memory | partly | | See "Memory" |
| Not on the list: a page that asks for a password | **wrong** under load | access | See E |
| The rest of part 2, and part 3 | not done | | See "What is left" |

## What is wrong

### A. At every change between two open apps an old picture flashes up

- **Done:** opened Gmail, Discord, Messenger, Slack and Teams without an account, waited until the program no longer said that they were loading, and went from one to another by the icons at the left (07:39, in the dock 08:02, again 08:38). Every picture
  that the screen showed was recorded, 60 a second. The owner had spoken of a flash before, with real accounts, also between apps that had loaded.
- **Expected:** one page after the other.
- **Seen in the main window, 26 changes of 26:** for 49 to 84 ms, 67 in the middle, the whole page area shows the last notice of the program, "Opening Teams" with its line, even on the way from Discord to Gmail. Teams was the last app
  that had been opened. After a change to the light look it was still the dark notice. Of eight more changes only sums were kept; they fit, but for one in which it stood for 34 ms at most.
- **Seen in the dock, in the dark look:** plain white for 51 to 66 ms, in the three films that were looked at.
- **Measured** (08:02, a copy of the main window's own surface by `GetDCEx` with `DCX_CACHE`): with Gmail open, "Opening Slack" still stood below the page, in light colours although the look was dark by then. So that place is not drawn again
  while pages lie over it.
- **Suspected, from the source:** `PageArea::takePage()` hides the old page (`PageFrame.cpp:112`) before `refresh()` shows the new one (`:176`), and Edge needs a few frames until its first picture. What Qt draws in the meantime does not
  reach the window, because Windows cuts off what lies under a page.
- **Repair, not tried:** `repaint()` of a native page's area right before `m_page->show()` should put the plain ground in place of the old notice. The flash itself goes only if the old page stays until the new one has drawn. The test that looks
  for this, `comesBackWithItsPicture` in `tst_engine_views.cpp`, runs on Linux only.
- **New in this build?** Not known. The first check took single pictures, and those miss it.
- **Something else, probably the page's own doing:** in a wide window Messenger's sign-in page shows its first picture, goes plain light grey (`#f0f2f5`) for 0.15 to 0.58 s, and comes back, eight times of eight. Discord's went plain dark for 0.02
  and 0.37 s, two times of four.

### B. Messenger seems to go by Facebook's notifications, not by new messages

- **Said by the owner,** with a real account: Messenger "is basing its notifications off the notifications from facebook, not new messages". Asked where, the owner named notifications and recommendations of Facebook, and did not report pop-ups of Windows.
- **Expected:** the number of unread messages.
- **Suspected:** it is the number on the icon. By the source Messenger is `www.facebook.com/messages/`, and the program takes the number at the front of the page's title for unread messages (`Badges.cpp:87-92, 195`); `tst_core_badges.cpp:87` takes the
  same for granted. What Facebook counts there it cannot know. Not known: which number it was, and how many messages were unread.
- **Before any repair:** hold the mouse over Messenger's icon. "3 unread" comes from the title, "3 new alerts" from alerts (`Words.cpp:204-210`).
- **Repair, not tried:** if it is the title, no number from it, as for Outlook (`Title::None` in Messenger's row, `Catalog.cpp:187`). Then only alerts count. What that looks like can be seen today with "Unread count on the icon" off.

### C. With Windows' title bar the window comes white

- **Done:** "Use the system's title bar" on (it is off at first), the dark look, started three times so that the window came up in front (07:38).
- **Expected:** no white flash, as with the program's own title bar.
- **Seen, three times of three:** first the title bar, dark as it should be, then everything below it `#ffffff` for 48, 34 and 17 ms, then the dark ground. In the light look it was the same in the one start that was filmed (51 ms), where it hardly shows.
- **Suspected, from the source:** the white comes from Windows, not from the program or from Qt, while the window is shown and made the active one, and before Windows asks for the ground (`WM_ERASEBKGND`, `FirstGround.cpp:36`). With its own title bar the
  program steps in earlier (`WindowFrame.cpp:236, 298, 330`).
- **Repair, not tried:** paint the ground at the first message that finds the window visible. The desktop test looks for black in the light look only (`desktop_test.cpp:2051`), so it cannot see this.

### D. Escape does not fold the dock, though the README says so

- **Done:** in the dock with a page open, a click on the free part of its head, into the page, and on the free part of the strip, each time followed by Escape (07:45). Four tries of four: nothing happens.
- **By the source that is meant to be so.** In a page Escape belongs to the page (`DockUi.cpp:833-838`), and after each of these clicks the keyboard is in the page. With the keyboard on one of the dock's own buttons Escape does fold it.
- **So the documents are wrong:** `README.md:317` and line 60 of [TRY-ON-WINDOWS.md](TRY-ON-WINDOWS.md). "Collapse", a click on the open app, and the handle work.

### E. On a busy PC the question for a name and a password sometimes does not come

This is about pages whose server asks by itself (HTTP authentication), not about the sign-in pages of Gmail or Discord.

- **Done:** a page of this kind on a server on this PC (status 401 with `WWW-Authenticate: Basic`, and a short page in the answer), added with "+" as "Login". While four self-tests ran, "Reload" was pressed eight times, 21 s apart, each time after "Cancel" in
  the question that was still open; and all of that twice (08:39 to 08:45).
- **Expected:** the question each time. Only more than three in a minute are refused on purpose.
- **Seen:** 13 times the question, after 0.2 to 1.5 s. **Three times none:** by the server's log the program refused at once, and it said nothing. Later "Reload" brought the question again. Without load it came three times of three.
- **The self-test shows it, too:** "a server gets a name and a password that are typed, and the box says who asks" failed in 7 of 16 runs, four at a time, with `the page was not let in, after these questions: ""`, and in none of the five that ran one at a time. It is older than this
  build: the first check had it once, with the same words, in a run that had three others beside it.
- **Seen behind the question,** the three times without load (not noted for the others): "Login didn't load. The site answered with error 401 and nothing else." That is not true either, the server had sent a page.
- **Suspected, from the source:** the program takes the server's first answer for a page that failed (`WebView2View.cpp:998`) and takes the page out of the window. The question only waits for its turn (`:1329`), and is given up when the page is not in the window any more (`:1341`).
  On a busy PC the one overtakes the other.
- **Repair, not tried:** an answer that goes with a question for a password is no failed page.
- **Another check of the self-test** failed in 1 of the 16, and in the second `--encrypt`, which had other work beside it: "the page's process cannot be seen". By the source that is a weakness of the test alone: right after a reload it can be told a process that is about to end, and it looks at the first one only
  (`SelfTest.cpp:1743-1745`).

### F. Hard to find

- **A second account of the same service.** It works: "+", "Gmail" again, and "Gmail 2" gets a sign-in of its own (tried with an empty folder). But nothing in the program says so before one presses "+", and there the row reads "Gmail, added", which sounds finished. The README says it (`:73`).
  Calendar and Tasks go with the first Gmail only; added once more, each wants one more sign-in.
- **The tray icon.** The program and the notes speak of "Quit Comms Hub" in its menu and do not say where it is. Where the taskbar hides itself, one does not see it. As long as "Keep running when closed" is off, as it is at first, the "X" of the window quits just as well, and is easier to explain.

## Memory

Whether the new program needs less memory than the old one is still open: the old one was not measured. These figures were taken from outside by process ids: the program and its Edge, nothing else. Private working set is about what the Task Manager shows as memory; private bytes are all that was asked of Windows. Both leave out shared memory, so "whole PC" says how much more memory the whole PC
had promised to programs than right before the start. Of ten looks in one minute the middle counts.

**On this PC a switch for drawing without the graphics card is not worth it.** It looks as if it saved some 190 MB of private working set, or 400 MB of private bytes. Over the whole PC no saving showed, but those are only two runs of each kind, up to 231 MB apart. What decides is the film: without the card it keeps almost two processor cores busy and loses more than half of its pictures.

**Left alone, five sign-in pages** (Gmail's public page in front, which moves; window 3600x2388; left alone for 75 s before). 14 processes in every run.

| | Private working set | Private bytes | Graphics process alone | On the card, dedicated / shared | Whole PC | Processor time in 61 s |
| --- | --- | --- | --- | --- | --- | --- |
| with the card | 647, 631, 780, 715, 687 MB | 1176, 1212, 1275, 1242, 1277 MB | 254 to 362 MB | 312 to 381 / 332 to 342 MB | -, -, -, 1663, 1564 MB | 9.5, 10.8, 10.8, 11.2, 10.2 s |
| without (`--no-gpu`) | 489, 510, 498, 471, 526 MB | 832, 848, 854, 757, 844 MB | 64 MB | 0 | -, -, -, 1762, 1531 MB | 10.8, 10.2, 8.9, 9.8, 10.1 s |

In this order: with, without, without, with, with, without, and later with, without, without, with.

**A film** (H.264, 1920x1080, 60 pictures a second, without sound, from a server on this PC, as large as the page):

| | Private working set | Private bytes | Whole PC | Processor time in 61 s | Pictures left out |
| --- | --- | --- | --- | --- | --- |
| with the card | 180, 199 MB | 316, 319 MB | 439, 416 MB | 12.3, 14.0 s | 9 of 5393, 18 of 4788 |
| without (`--no-gpu`) | 226, 221 MB | 269, 263 MB | (579), 405 MB | 108.8, 109.8 s | 2657 of 4737, 2648 of 4728 |

The figure in brackets does not count: another program was searching the disk. Edge used the AMD card only, and its decoder for the film; the NVIDIA one did nothing for it.

**With real accounts, once:** two pages awake, one of them with an unsent mail. Private working set 922 MB, private bytes 1694 MB, nine processes, 1.2 s of processor time in a minute of rest. The graphics process had 366 and 626 MB of that.

## What is left

For the owner, about an hour. The numbers are lines of [TRY-ON-WINDOWS.md](TRY-ON-WINDOWS.md), which says what to do and what is right.

1. **First 5 and 6: close Comms Hub with the "X" of its window (that quits it, unless "Keep running when closed" is on), start it again, and look once more on the next day. Still signed in everywhere?**
2. Then 4 (apps that slept), 7 (an unsent mail for twelve minutes), 9 (standby), 10 (an alert), 11 ("Start at login"), 12 (voice and a stream in Discord), and the new lines 15 to 17 (is a chat marked as read?), which need a second account or a helper.
3. When Messenger's icon shows a number, hold the mouse over it: does it say "unread" or "new alerts", and how many messages are really unread? B cannot be repaired before that is known.
4. The scale of the screen changed while the program runs, and the memory of each app with real accounts.

Not done either: Slack, Teams and calls, a passkey, Google Messages, WeChat, a second monitor, and the old program against the new one, which would have to be installed again.

## For whoever checks next

- `comms-hub.exe` hides its path and its command line, so go by the process id. In Windows' counters use `pid_<id>_*`: `pid_<id>*` also takes longer ids.
- Started by a script in the background the window opens behind the one in front. That is Windows' rule. Click a window of your own first and start the program from there.
- A window that fills the screen counts as a film, and the dock is away as long as it is there.
- Single pictures miss A and C. Every picture of the screen can be had by Windows' Desktop Duplication.
- For `--no-gpu`, measure the whole PC too. The sums of 2.5 leave out the shared memory in which the pictures lie then.
