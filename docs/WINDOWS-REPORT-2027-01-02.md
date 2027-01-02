# Comms Hub on a real Windows PC: the third check

Done on 2027-01-01 and 2027-01-02 (all times are UTC), by [WINDOWS-CHECK.md](WINDOWS-CHECK.md), on the PC of [the second check](WINDOWS-REPORT-2027-01-01.md). Builds 65 and 66, and short looks at [build 68](#build-68-a-short-look), which has the repairs, at [build 69](#build-69-folders), which has folders, and at [build 71](#build-71-the-microphone), which asks before an app uses the microphone.

## In three sentences

As far as it was tried, this PC can use Comms Hub every day: the sign-ins of Google, Discord and Messenger have lasted a night (build 57), several new starts and the changes to builds 66 and 68, those of Google and Discord sleep as well.
The worst that was found is a fault of Edge: its main process can crash when a page is closed that has been out of sight for two minutes, here at the end of 8 of 17 five-minute checks of a Gmail that was not signed in; the program opens the page in front again by itself, but what is typed there would be gone; build 68 has a switch against it, and there Edge crashed in none of six such checks (see 1).
What was wrong the second time is repaired, as far as it can be seen without a second person, and the rest that is new is small; standby, a real alert, an unsent mail over twelve minutes and calls are still open.

## Build 68, a short look

Done on 2027-01-02, 04:21 to 04:31. It has the repairs of 1 to 5 below. Only what decides was looked at.

| | Result |
| --- | --- |
| Self-test, plain and with `--encrypt` | **right**, once each, 121 and 139 s |
| The crash of 1: "Check every 5 min" with Gmail's public page, in six copies | **right: Edge crashed in 0 of 6** (build 66: 8 of 17). GitHub's Windows has since shown the crash as well, with the same version of Edge: at 18 of 20 closings of that page with the new kind of window, and at 0 of 20 with the program's own switches ([run 53238426615](https://github.com/ZevosSky/Comms-hub2/actions/runs/53238426615)) |
| A question for a password that is answered after 10 s | **right.** With the right pair, made up for this, the page opened three times of three within 0.3 s; after "Cancel" the server's own page came four times of four. Three of these seven came after "Reload" |
| Installed over build 66 by the agent, with the owner's permission | **right**, at 04:29, in 5 s. All 31 files as `files.txt` has them, and the new version had passed its trial within a minute |
| Gmail, Calendar, Tasks, Discord and Messenger | **signed in**, at once and again after closing and a new start |
| The same on the next morning | not done yet |

2 to 5 were not tried here again. GitHub's desktop test films them in each build, and in [build 68](https://github.com/ZevosSky/Comms-hub2/actions/runs/53233563622) it saw none of them: 20 clean changes of 20 to a busy page, no white before and behind
the question, and it came back after a film. That test has one failure of 505: after such a film a "Cancel" left the place of the page empty.

## Build 69, folders

Done on 2027-01-02, 05:40 to 05:46 and 06:30 to 06:36. Copies with an empty folder and six pages of this PC, one in the full window and one in the dock. The PC was locked: pulls and clicks were sent to the program's window, as Windows would give them to it, and not made with a
real mouse. After each step the settings file was compared with what it should hold.

| | Window | Dock |
| --- | --- | --- |
| An app pulled between two others: only the order changes | right | right |
| Onto another one, with a short rest: a folder, closed. A ring and both small pictures show it before (seen in pictures, in the dark look, at 250 %) | right | right |
| A click opens it, a click closes it, a double click only opens it | right | right |
| Another app into the closed folder, one into the open folder at its place, one out of it to the end | right | right |
| The whole folder to the top, an app before it | right | right |
| Right-click: "Rename", "Put into a folder" with a new one, "Take out of the folder". With one app left the folder goes | right | right |
| "Dissolve folder" | right | not tried |
| The number of a closed folder | "2 apps, 3 unread" | the same |
| Closed and started again: order, name and open or closed | right | right, in the full window |
| Opened with build 68 in between, which knows no folders, and then with 69 again | Each app there once, in its order; the folders are gone, as the commit says | not tried |

- **Self-test,** four at a time, two of them with `--no-gpu`, one plain, one with `--encrypt`: **right,** 154 to 189 s. The same checks failed once on GitHub with [build 70](https://github.com/ZevosSky/Comms-hub2/actions/runs/53256018098), with `--no-gpu`: an app was opened while another
  program held the file of its sign-in, and nobody was told. By the source that can happen when Edge does not answer within ten seconds while the file is held (`ProfileKeeper::knocked()`). Here it was right four times of four. The gap is older than the folders, and [`80e0655`](https://github.com/ZevosSky/Comms-hub2/commit/80e0655) closes it.
- **Installed over build 68** by the agent, with the owner's permission, at 06:33, in 5 s: all 31 files right, its trial passed within a minute. Gmail, Calendar, Tasks, Discord and Messenger are **signed in,** at once and again after closing and a new start. The next morning is not done yet.
- Edge ended by itself in none of these runs. Not tried: the real mouse, another look than the dark one, and a folder with real apps.

## Build 71, the microphone

Done on 2027-01-02, 07:25 to 07:31.

| | Result |
| --- | --- |
| Self-test, three side by side: plain, `--encrypt`, `--no-gpu` | **right,** 141, 187 and 141 s. The check that failed with build 70 on GitHub was right each time |
| A page of this PC asks for the microphone, in a copy with an empty folder | **right,** six of six. The first time the question comes: "Mic wants to use your microphone", with "Not now", "Block" and "Allow". After "Not now" it comes again the next time. After "Block" it does not, also after a new start, and the page is refused within 0.6 s. After "Reset site permissions" it comes again. While another app is in front none comes, and the page is refused |
| "Allow" | not tried, so that the PC's microphone stays off. The owner's next call will show it |
| Installed over build 69 by the agent, with the owner's permission | **right,** at 07:29, in 5 s. All 31 files as `files.txt` has them, and the new version had passed its trial within a minute |
| Gmail, Calendar, Tasks, Discord and Messenger | **signed in,** at once and again after closing and a new start |
| The same on the next morning | not done yet |

## What was wrong the second time

| | Second check, build 57 | Now, build 65 if nothing else is said |
| --- | --- | --- |
| A. From one open app to another | At every change an old picture, in the dock plain white, for 49 to 84 ms | **Gone.** 115 changes of 115 without it. The old page stays until the new one has drawn: 114 to 178 ms, up to 211 in the light look and 235 in the dock; Messenger 318 to 399 in the full window (205 in the dock, once). Another one is left that is much rarer, see 2 |
| B. Messenger's number | Seemed to count Facebook's notifications | **Gone.** In build 57 the owner's button said "1 unread", so the number did come from the page's title. In build 66 it has none any more, and the settings say "only new alerts", also in a folder of build 57. That an alert is counted, and whether Messenger sends any, was not seen |
| C. With Windows' title bar the window comes white | 17 to 51 ms in every start | **Gone.** Twelve starts without white or black below the title bar, eight of them with that of Windows, dark and light; six times out of the tray as well |
| D. Escape does not fold the dock | The README said that it does | The README is changed. In the page Escape does nothing, as it says now. That it folds the dock from outside of the page was not tried |
| E. The question for a password, on a busy PC | Came 13 times of 16. Four self-tests at a time: 8 of 16 passed | **Gone.** Came 16 times of 16, and 12 self-tests of 12 passed, four at a time |
| F. Hard to find: a second account, and the tray icon | "Gmail, added"; nobody said where the icon is | "Gmail, one more", and the form says that this one gets a sign-in of its own. Where the icon is, the README and the owner's list say now |

## Do the sign-ins last? Lines 4 to 6 of the owner's list

Done with the owner's own copy and real accounts. **The agent opened it, with the owner's permission.** No picture was taken. Read were only the program's round buttons, a few switches of its settings, its version and its own files, and of a page whether it has a field for a password.
Signed in means here: the button does not say "signed out", and the page has no such field (Google's first sign-in page has none either, so there only the button counts).

| [Line](TRY-ON-WINDOWS.md) | Result | About it |
| --- | --- | --- |
| 5 After a new start | **right** * | Build 57. Closed by its X: the program was gone after 0.5 s, its Edge after 1.2 s. Started again 2 s later: Gmail, Calendar, Tasks, Discord and Messenger signed in |
| 6 After a night | **right** * | Build 57. Closed on 2027-01-01 at 07:24, started again at 20:15: all five signed in |
| 4 After sleep | **right** * | Build 57. Gmail, Calendar, Tasks and Discord had been asleep, were there 3.7 to 7.9 s after the press, and signed in |
| Build 66 over build 57 | **right** | Installed by the agent, with the owner's permission, on 2027-01-02 at 00:01, by pressing the buttons of the setup's own pages, in 4 s. `state.txt` has the new folder as the one that counts and build 57 as the one before, all 31 files of each are right, and the new version had passed its trial within a minute. All five signed in at once, and again after closing and a new start. "Encrypt sign-ins" is off, Gmail is on "Sleep" |
| The same on the next morning | not done yet | |

## What is wrong

No sign-in was lost in any check, and no mark that a page had stored half a minute before. (When the self-test ends Edge by force, a page can lose what it has stored last in `localStorage`, and has what was there before. It was so in 11 of 18 runs, and the test takes it for right.)

### 1. Edge itself can crash when a page is closed

- **Seen** (build 66, copies with an empty folder, no account): 1 to 2 s after a page was closed Edge's main process ended. The program opened the page in front again 2 to 4 s later and said nothing about it. No sign-in and no stored mark was lost; what somebody has typed into the page in front would be (not tried). It came first at 21:52 in a trial of 1.4, when the public pages of five services were put to sleep one after the other, then at 00:06 at the end of a five-minute check. After that it was looked for, until 01:08.
- **How often.** Gmail's public page, if nothing else is said:

| How the page was closed | Edge crashed |
| --- | --- |
| By "Check every 5 min", at its limit of 120 s, never seen | **8 of 17** |
| Opened at the start by "Stay awake", never seen, put to sleep after 120 to 135 s | 1 of 12 |
| Seen for 5 s, then two minutes behind another app, put to sleep | 1 of 3 |
| The same two minutes, but shown again for 2 s right before | 0 of 3 |
| Out of sight for 15 to 60 s | 0 of 9 |
| After 5 s in view | 0 of 33 |
| Sign-in pages of Discord, Messenger, Slack and Teams, 3 to 22 minutes out of sight | 0 of 12 |
| Plain pages of this PC | 0 of about 190 |
| **With the switch below:** the five-minute check 8, "Stay awake" 9 | **0 of 17** |

- **Measured:** ten of Edge's own crash reports are the same: 0xc0000005 at `msedge.dll+0x2571c27` in the main process, WebView2 159.0.4402.78. By Microsoft's public symbols that is `views::HWNDMessageHandler::CloseNow`, `OnDestroy`, `aura::WindowTreeHost::DestroyCompositor`, which reads memory that has been freed. All ten name the window `WebView2MinimalFrame`.
- **Cause:** a fault of Edge. This kind of window is new, and Microsoft switches it on by a configuration that Edge loads, since version 157; the cloud session found that in [WebView2Feedback 5810](https://github.com/MicrosoftEdge/WebView2Feedback/issues/5810), where it breaks something else.
- **Repair, tried with a changed copy of build 66:** `--disable-features=msWebView2EnableMinimalWindow`. In Edge's own figures this kind of window is then gone, and no closing of 17 brought Edge down.
- **Not known:** how often it happens with pages that are signed in. In the owner's copy Edge has left no mark of such a crash (looked at were only the names and dates of its files). A check of a signed-in Gmail takes about 20 s, perhaps too short for it. Build 68 has the switch.

### 2. Between Gmail and Messenger the program's ground can show for a moment

- **Seen** (build 65, 21:27 and 21:34) in at least 2 of 36 changes to Messenger in the full window, both of them of the 28 that came from Gmail, in the dark look and without an account. The old page went after 320 and 323 ms, long before the half second that the program means to wait, then plain `#2e2a27` and `#25211f` for 42 and 39 ms, then Messenger.
- None in the other 79 changes: to other apps, to plain pages, and in the dock.
- Something else, probably the pages' own doing, for these colours are not the program's: Messenger begins with plain `#f0f2f5` for 4 to 187 ms, Discord with `#121214` for 182 and 233 ms, and in the dock once Gmail with `#0e0e0e` for 81 ms and once Teams with white for 82 ms. Not each time.

### 3. White before the question for a password

- **Done** (build 65, 21:36 to 21:40): dark look, a page of this PC whose server asks for a name and a password, "Reload".
- **Expected:** the dark ground. **Seen, five times of five:** `#ffffff` for 48 to 68 ms in the part that was filmed, the lower third of the page area, then the dark ground. When the page was opened for the first time there was none.

### 4. White beside the question after the window was minimised

- **Done** (build 65, 21:40): the question open, the window minimised and brought back.
- **Expected:** the dark ground. **Seen, once of once,** in the same part: dark at first, white from 0.24 s on, and still white 12 s later. The question was still there.

### 5. In the dock a window that fills the screen takes the question away

- **Seen, once of once** (build 65, 21:38): with the question open in the dock, another window filled the screen. The dock went away as it should and came back, the question did not. To the server that was a "no". The same happens when another app is opened in the dock. In the full window the question stayed when the window was minimised (once); more was not tried there.

### 6. One black picture when the window comes back from the taskbar

- **Only the first time after its size and its look have changed** (build 65, 21:29 to 21:32; always both, so which of them it is, is not known): black for 14 to 16 ms on 27 or 28 % of the page area in three of four, in the fourth the dark ground for 31 ms. The next twelve times nothing. Too short to be worth a repair.

### 7. Handles stay behind when a program asks for the controls by accessibility

- **Found by these checks themselves,** because they press by UI Automation (build 66, 00:12 to 00:16). Without it nothing stays, with still pages of this PC: see "Does it grow with use?".
- **Measured:** one walk through the whole window leaves 5 handles in `comms-hub.exe`, of the kind `Section`, and with a press 0.06 to 0.28 MB, the most with the settings open. They were still there 8 s after the program that asked had ended.
- **Measured:** one question to either of the two windows inside the main one (the frame around the page, `Qt6121QWindowIcon`, and Edge's own in this process, `Chrome_WidgetWin_0`) leaves one, ten times of ten. The main window itself leaves none, nor did a window of WPF with 40 buttons (how many of them answered was not noted).
- **Not known:** whether that is Comms Hub, Qt or Windows, and whether a screen reader does the same. None was tried.

## The PC and the builds

| | |
| --- | --- |
| Build 65 | Run 53183515461, commit be78df1. .zip `3EE6E14DCDF87D3BA806B5F4291C37381798D227A7DB27A77DF24955B3BAAA83`, installer `4B1D3AAD7B9E204FDC07479C0C9D663F3420C9FE5B8575A9A59863A6B2030F2B` |
| Build 66 | Run 53200098029, commit 2b7bf5f. .zip `BA36A4CD709FBD6E9725D5EF4283C4FC15CA05CD3D2EDEBA31E77C8D81979FDF`, installer `E5A11989A40205FBBDF012752D2450DBB61CC14A2DEE8961CC3E4DD006CC2E85` |
| Build 68 | Run 53233563622, commit a23acdd. .zip `182D4AD30F5AA4CF8B9AEDFD407026264ECCC0CA632C6065F8C387A4DAD65474`, installer `5A777694C60D7100F899B354764F9CAF9D923388AB7A166ABA713E4964159C06` |
| Build 69 | Run 53250629471, commit 8be0d39. .zip `A8820C8B2F17B818017627BF192159234984597837EED9AC784CBD58E62A82A0`, installer `A63C68115345BC1D00E7AC66171B74C704185FE4A761A38A578D22A102A71FBB` |
| Build 71 | Run 53261354074, commit e387ef0. .zip `2B8F373FF3F5EB747DE68F72A333BE8C180211EF52613535BBE26946FA06AC97`, installer `58E6132288CDE55D51726FC67BA74D2338CCFD0E6052019D568DD8CC3AD1B9F9` |
| Windows, WebView2 | 11 Home 26H2, 26300.10251; 159.0.4402.78 |
| The PC | The one of the second check, one screen, on mains |
| Load | 361 to 410 processes with 206,000 to 232,000 handles |

## The checks

**access:** pressed by UI Automation, in a copy with an empty folder. **mouse:** the real mouse and keyboard, moved by a program that had the PC to itself, also with an empty folder. Where it is about pictures the screen was filmed; half of the films lost 1 to 6 pictures, so what stands for a single one can have been missed.
When the checks began at 20:13 the PC was locked and its screen off, until 21:21; what was done then is marked with *. Each press took 2.0 to 2.6 s in that time.

| Check | Build | Result | How | About it |
| --- | --- | --- | --- | --- |
| 1.1 The program | 65, 66 | right | | All 31 files as `files.txt` has them |
| 1.2 Self-test | 65, 66 | right | | 114 s, 35 checks; 123 s, 36 checks, the second one with other checks beside it. Build 65 four at a time * 12 of 12, 127 to 145 s |
| 1.2 `--encrypt` | 65, 66 | right | | 162, 152 and 151 s *; 153 s. 39 checks each |
| 1.3/2 Encryption | 65 | right * | access | Five sign-in pages. On: program gone after 6.1 and 5.8 s with 1.4 and 1.8 s of processor time, five of five encrypted. Off again: it starts itself again after 4.2 s, all five back, `vault` gone |
| 1.3/7 First pictures | 65 | right | mouse | See C |
| 1.3/9 From app to app | 65 | right, but see 2 | access, mouse | See A. In the dock 20 changes of 20, 116 to 235 ms. Folded and opened five times: the page after 46 to 68 ms |
| 1.3/10 The question | 65 | right *, but see 3 to 5 | access | See E. 0.7 to 2.0 s after the page was asked for. Behind it stands "Opening Login" the first time and nothing after "Reload", never a word of a failure. Three a minute are asked, the fourth is refused without a word. Left alone it goes after 120 s |
| 1.4 The graphics process | 66 | measured | access | See "The graphics process" |
| 2.4/2 Dock, one monitor | 65 | right, but see 5 | mouse | All four corners, "Collapse", a click on the open app, the handle clicked and pulled. Above another active window. Away and back for a window that fills the screen, six times of six once that window had been clicked; four times before that the dock stayed |
| Keys | 65 | right | mouse | Ctrl+number ten of ten, 130 to 160 ms. There and back at once five of five: the letter typed next goes to the page that one sees. Ctrl+Tab held for 1.7 s: only whole pages, the first one after 1.1 s, the last one 0.7 s after letting go |
| Alerts, by a page that asks for them | 65 | right | mouse | A click opens the app that it came from, twice each in the full window, in the dock and out of the tray |
| "What is left before a release", 5: a folder with `Zoë Łukasz 王` | 66 | right | access | Four apps open, what three pages had stored is there after each new start, with the encryption on and off again |
| The same, 6: Gmail every five minutes, not signed in | 66 | right, but see 1 | access | "Signed out: no alerts until you sign in." One opening after 58 s, out of sight, for the 120 s that a check may take, then none in the four and a half minutes until the end. The three choices stand in the file as chosen, and a hidden app keeps its own |
| The same, while somebody types | 66 | right, but see 1 | mouse | 718 letters typed into the open page, 3.5 a second, from before such an opening until after its end: all 718 arrived, in order. In 13,060 looks neither the active window nor the keyboard had moved. In a second copy behind this window the same opening went on, and its Edge crashed at the end |
| Closing while a page holds typed text | 66 | right | mouse | A page of this PC with a text field, named "Type". It asks: "Type holds an unsent message." |

Not on the list. In the first seven rows pages of this PC stored a mark as cookie, in `localStorage` and in IndexedDB. **No mark was ever lost.**

| What | Build | Result |
| --- | --- | --- |
| Ended by force and started again, encryption on | 65 | Right * ten times of ten, 0 to 2 s later. All are encrypted again at the next end |
| The same without encryption | 65 | Right * 20 of 20 (page after 1.3 to 2.7 s), and 20 of 20 while four self-tests ran (1.6 to 3.0 s) |
| Closed and started again while it still encrypts | 65 | Right * five of five. The new one waits for the old one |
| Edge's `lockfile` held by the check for 2 s, as if the last Edge were still ending, encryption on | 65 | Right * four of four: "Opening", and the page 0.4 to 0.5 s after the file was free |
| The same for 45 s | 65 | Right * After 31 s it says that the browser data is in use, tries again by itself, and the page came 0.7 s after the file was free |
| The same for 4 s without encryption (0x800700aa) | 65, 66 | Build 65 says "didn't load", no page for 20 s more, then it comes with "Try again now", two of two. **Build 66: the page comes by itself 0.8 to 1.1 s after the file was free, three of three** |
| The last open app hidden, the next one opened | 65 | Right * three of three, after 1.0 s |
| A folder of build 57 | 65 | Right * Order, zoom and the switches "Unread count on the icon" are kept |
| Nine kinds of page that answer with an error, eight of them with 403 | 65 | Right * The program's own words and a button only where the page has nothing to offer. "Try again now", "Home", sleep and back work. An empty one deeper in the app is tried again after ten minutes |
| Numbers in titles | 65 | Right * (3), (12), (120) as "99+"; (2026) is no number. Off, on again, asleep |
| Twelve minutes alone | 65 | Right * Two pages asleep after five minutes, twelve more without a word from them, and they wake at the address where they were |

## The graphics process

Measured as 1.4 says, with build 66, from 21:57 to 23:55, with nobody at the PC. Three rounds of each kind in turns, and all of them count. Figures in MB, the middle one of ten looks in a minute, with a page in front that stands still.
"Card" is the dedicated and the shared memory of the graphics process together, each time on the card that drives the screen, "all" the private bytes of all processes of this copy, "whole PC" what the PC had promised to programs beyond what it had right before the start.

| State | Private working set | Private bytes | Card | All | Whole PC |
| --- | --- | --- | --- | --- | --- |
| One page in a small window, the page 1335x635 | 41, 27, 41 | 81, 81, 81 | 35, 35, 43 | 200, 202, 201 | 156, 297, 339 |
| The window made as large as the screen, the page 3675x2285 | 29, 30, 29 | 129, 129, 127 | 157, 157, 157 | 283, 283, 282 | 355, 466, 549 |
| Small again | 30, 30, 30 | 130, 129, 128 | 142, 142, 141 | 254, 253, 251 | 353, 360, 421 |
| One page in a window that was large from the start | 41, 41, 41 | 169, 170, 170 | 196, 196, 183 | 323, 319, 320 | 445, 510, 469 |
| Four sign-in pages more, out of sight for 3 minutes | 138, 157, 121 | 459, 491, 495 | 645, 654, 679 | 1064, 1072, 1093 | 1533, 1577, 1700 |
| The same after 20 minutes (two rounds) | 178, 123 | 459, 405 | 578, 578 | 1075, 994 | 1613, 1618 |
| Gmail's public page in front, which moves, the five others still open | 333, 360, 372 | 617, 646, 675 | 798, 725, 789 | 1339, 1337, 1372 | 1988, 2101, 2042 |
| All asleep but the still page | 98, 89, 96 | 222, 222, 224 | 209, 205, 213 | 431, 430, 429 | 701, 722, 618 |

- **It is mostly the pages, but the window counts too.** Four pages that nobody sees add 290 to 325 MB of private bytes to this process and 449 to 496 MB on the card. A large window adds 46 to 89 and 114 to 161 MB to a single page. Five pages in a small window were not measured.
- **Out of sight alone gives little back:** after 20 minutes private bytes were the same 459 MB in one round and 86 MB less in the other, and the card had 67 and 76 MB less. The private working set went from 138 to 178 MB in the one and from 157 to 123 in the other.
- **Sleep gives back** all but 52 to 54 MB of private bytes in this process, and all but 108 to 111 MB in all processes together.
- **A window that is made small again keeps what the large one took:** of 46 to 48 MB of private bytes nothing came back in three minutes, of 114 to 122 MB on the card 15 or 16.
- The same page in a window of the same size needed 40 MB more when the window had been large from the start. Why is not known.
- After the end the PC had promised 48 MB less to 66 MB more than before the start, so nothing stays behind.

## Does it grow with use?

Build 66, each in a copy of its own with an empty folder, 2027-01-02 from 00:09 to 00:35. **No, as far as runs of one to seven minutes can show.** Private bytes in MB, about 2 s after the last press and not after three minutes of rest as above.

| What | How often | The graphics process, pressed by accessibility | `comms-hub.exe`, by clicks and messages sent to the window alone, with still pages of this PC |
| --- | --- | --- | --- |
| The window as large as the screen and small again, one page | 30 and 24 times | 81 before, then 172, 185, 175, 174, 192, 176 after 1, 2, 5, 10, 20 and 30 times | One handle more, 0.1 MB more |
| From one of five pages to the next | 300 and 100 times | 514 before, then 569, 459, 468, 813, 637, 647 after each 50 | 6 handles fewer, 0.1 MB more |
| Asleep and awake again, four pages and one | 6 and 20 times | asleep 217, 337, 342, 305, 280, 255; awake 660, 616, 591, 605, 386, 650 | 32 handles fewer, 0.3 MB less |

- The graphics process goes up and down by some hundred MB. With the size and with sleep it does not climb. With the 300 changes that is open: the last three figures are above the first four, though what it had on the card stayed at 428 MB.
- Edge's main process: 68 to 75 MB during the 300 changes, at the end less than at the start. With the four asleep 61.1 MB the first time and 64.9 the sixth time, with the size changed 32.7 after the first and 36.2 after the thirtieth time. Whether that goes on only a whole day can show.
- While it was pressed by accessibility `comms-hub.exe` did grow, from 57 to 74 MB in the 300 changes and from 57 to 85 MB in the six rounds of sleep. That is 7.
- **Each opening of an app leaves a timer that runs for five minutes,** also when the app has long gone to sleep again: after twelve openings 12 more, five minutes later all of them gone. By the source it is the one that copies the sign-ins (`ProfileKeeper.cpp:887`, `CopyMs`). It does no harm: with a check every five minutes one or two of them run at a time.

## What is left

1. **With the owner.** Numbers of the list in [WINDOWS-CHECK.md](WINDOWS-CHECK.md): the look on the next morning with build 71 (4), an unsent mail for twelve minutes (5), standby (6), a real alert, and whether any comes from Messenger (7), a call or a stream in
   Discord (8), "Start at login" with a restart (9), and after that morning Gmail checked every five minutes (10).
2. "Allow" in the question for the microphone, and the one for the camera: with the next real call (8).
3. Not done: Slack, Teams and calls, a passkey, Google Messages, WeChat, a second monitor, the scale changed while the program runs, "Send test alert", lines 13 and 15 to 17 of the owner's list, the memory with real accounts, and the old program beside the new one. Not repeated, because right the second time: 1.3/1, 3 to 6 and 8.

## For whoever checks next

- **Look for crashes of Edge after every run.** The program opens the page again and says nothing, so one does not see it. Its log has "with its browser", and Edge's own report lies in `profiles\EBWebView\Crashpad\reports` of that copy until the next start of Comms Hub deletes it (`AppPaths.cpp:231-234`). Another graphics process than a moment before means the same.
- While the PC is locked nothing can be filmed, and each press by accessibility takes two seconds and more.
- The setup's window is made of Windows' own buttons. Press them with `BM_CLICK`; by accessibility they were there at one time and not at another.
- A window of your own that fills the screen counts as a film only once it has been the active one. Click it first.
- The question for a password is a window of its own, `Sign in - <name of the app> - Comms Hub`. While it is open, the main window is disabled and does not take `WM_SYSCOMMAND`; `ShowWindowAsync` minimises it.
- To see whether something grows, do not press by accessibility (7). Ask for the places of the buttons once, then send clicks to the window.
