# The stress test

A program of its own that starts Comms Hub with test pages, presses everything in it at random or again and again, and looks
after each few steps whether what one sees is still right. Everything it does goes into a trace, so that a failure can be
played again and cut down to the few steps it needs.

It is not part of the normal build, not a ctest and not in the packages. Nothing in it reaches a real service: the pages are
its own, settings and downloads live in the folder one gives it.

    ninja -C build stress

## Running it

`tools/stress.py` needs Python 3 and nothing else. Beside what the program says of itself, it looks at how it ended, at what
the sanitizers wrote and for processes that are still there.

    # one seed, then many, two at a time
    tests/stress/tools/stress.py run --program build/stress --out out --seeds 7
    tests/stress/tools/stress.py run --program build/stress --out out --seeds 1-20 --jobs 2 -- --steps 300

    # one control, 300 times, 15 ms apart; then every control of the window and the dock in turn
    tests/stress/tools/stress.py spam --program build/stress --out out "main/rail/Settings" --count 300 --every 15
    tests/stress/tools/stress.py spam --program build/stress --out out all --count 41 --every 25

    # the same steps at the same times once more; the few that are needed; and a page to read
    tests/stress/tools/stress.py replay --program build/stress --out again out/seed-7/trace.jsonl
    tests/stress/tools/stress.py shrink --program build/stress --out small out/seed-7/trace.jsonl --rule hover-left
    tests/stress/tools/trace_html.py out/seed-7

What stands behind `--` goes to the program:

| Option | Meaning |
| --- | --- |
| `--steps 200`, `--seconds 60` | How long. |
| `--input qt` or `system` | `qt` puts the events straight into Qt and works without a desktop (`QT_QPA_PLATFORM=offscreen`). `system` moves the real mouse and types on the real keyboard: XTEST on X11, SendInput on Windows. Do that on a screen of its own, for example `xvfb-run` with a window manager. |
| `--pages fake` or `web` | `fake` are plain widgets, fast and without a browser. `web` are real pages from a server inside the program, in the real engine. |
| `--own-screen` | The screen belongs to the test: it may change its size. |
| `--blocked 250` | How long the program may be deaf, in milliseconds. 250 in a release build, no limit in a debug one: with the sanitizers everything takes several times as long. |
| `--pictures 25` | A picture every so many steps. There is one at every complaint in any case. |
| `--theme type` | Otherwise the seed decides. |
| `--encrypt` | Linux, with `--pages web`: begins with encrypted sign-ins. The switch in the settings is there as well, and the program begins anew after it. Needs `fuse3`. No keyring is asked. |

With every third seed, 7 among them, a new version is prepared: "Restart now" is there to be pressed, and the program begins
anew afterwards. Nothing is fetched for that.

`run` has options of its own for a machine that nobody watches. `--only-serious` ends with an error only when the program
crashed, hung, did not begin or did not quit, or a press was lost, was taken twice or did something it should not; everything else is still
printed. `--print-trace` prints the trace of a run with a complaint, cut to what `replay` needs, so that a log is enough to
play it again, and what was on the screen: on Windows every window with its place and its program, whether it stays on top and
whose it is, the taskbar among them, and the steps that have pressed on one that is not ours. After that come the last lines that the program and Qt have written. With
`QT_LOGGING_RULES=commshub.leaving=true` the program tells there whether it was asked to quit and how far it got, on Windows only
with `QT_FORCE_STDERR_LOGGING=1`. `--pictures-in-log`, which `replay` has as well, adds a small picture of
each complaint as text, between `BEGIN PICTURE` and `END PICTURE`: base64 of a JPEG.

Every build does that for about two minutes on Windows (real WebView2, SendInput) and on Ubuntu (real Qt WebEngine, XTEST),
with seed 7, which is always the same, and one drawn from the number of the run, which a release leaves out. The step is called
"Stress test" in `.github/workflows/build.yml`, and the log names the seeds.

`traces/` keeps traces that have shown something, cut to what `replay` needs. `about` in their first line says what. On a real
Windows they are played by `.github/workflows/windows-lab.yml`, started by hand with `stress`: the name of such a trace, or any
seeds. `stress_before` there takes the hash of an older commit and lets its test run as well, with the same program.

The time between two steps of the same seed depends on the computer, so the same seed can go another way after a while. The
trace holds what was really done, and that is what `replay` plays.

## The trace

`trace.jsonl` has one line for each step: its number and time, `do` (the action, the point, the name of the control such as
`main/panel/app.awake/SwitchRow`, how often and how fast), `before` and `after` (which app is open and which is marked, whose
page is shown, the panel, the mode, windows with their places, questions, the focus, a grab, the theme, and counts of
widgets, windows, animations, timers and memory), the longest wait of the event loop, what came of the presses, and
complaints. On Windows `stranger` in `before` is the window of another program that lay where the step pressed, and `others` are
all windows of other programs, whenever they are not the same any more. With a complaint comes `seen`: everything that was on the
screen at that moment, and not after the driver had put things right.

## What it takes for wrong

| Rule | |
| --- | --- |
| `crash`, `sanitizer`, `message`, `hang`, `blocked` | It ended, the sanitizers or Qt had something to say, nobody answered. |
| `unfinished`, `did not begin` | Said by `stress.py`: the time was up while it still worked, or an option was wrong. |
| `press-ignored`, `press-lost`, `press-wrong`, `clicked-twice`, `press-not-arrived`, `switch-parity` | One press does its job exactly once. |
| `marks`, `page`, `title`, `mode`, `theme`, `panel-setting`, `settings-file` | Everything says the same about which app is open and what is set, the file as well. `page` is also said when the page does not fill its place, or lies in another window. On Windows it then names where the page's own window should be, where Windows has it and where Qt does. |
| `double-box`, `double-window`, `strange-window`, `window-place`, `window-hidden` | One box for one thing, no window that nobody asked for, none out of reach. Below the taskbar the program puts none by itself: not at a start, not when the frame is another one, not when it was told to be smaller, and no question or dialog is larger than what is free. |
| `grab-left`, `button-stuck`, `hover-left`, `focus`, `focus-jumped` | Nothing holds the mouse or the keyboard, and the keyboard stays where somebody types. |
| `cut-text`, `overlap`, `covered` | |
| `paint-screen`, `paint-fresh` | The screen shows what the window would paint now, and that is what a new window with the same facts shows. |
| `restless`, `no-way-back` | It comes to rest, and ordinary presses lead back to the first app in the full window. |
| `in-the-way` | Another program held the keyboard and did not give it back, so nobody knows whether there is a way back. |
| `more-widgets`, `more-windows`, `more-timers`, `more-animations`, `more-memory`, `page-left` | Counted each time it is back there. |
| `quit-unasked`, `no-quit`, `left-behind`, `process-left`, `no-start` | It ends once, when it is told to, and nothing stays. |
| `browser-broke` | Edge's main process ended, which no step does. The program only opens its pages anew. Said is what was closed last. |

Some presses are left out by the program on purpose. The test knows each of these rules by its name, counts how often it was
used (`leftOut` in the trace) and takes no other excuse. It works the other way round as well: a question that takes a press it
should have left out, or a second click that hits what has come to the place of the first, is `press-wrong`. The rules are in
`Presses.cpp`:

- rows of the panel have just moved, the panel was just led to the settings, or the keyboard to a row; in a panel that was made
  anew only the rows that are somewhere else than before; in one that was just opened all of them,
- the second click of a double click on a button that takes a row away, or on whatever has come to the place of the first one,
- a question that has just come takes no press; what counts is when the press was made, not when a busy program gets round to it,
- ten links in five seconds are enough,
- starting at login is for the standard profile only.

An app that is told to hide asks its page first, and goes up to some seconds later. When another button was pressed in the meantime, that
is no second effect of this press: of an app that was told to hide it is expected once that it goes, with what belongs to it, and that the
first app takes its place if it was the open one. Any other change after a press is still `press-wrong`, and so is an app that goes and was
not told to.

On Windows other programs are on the screen as well, the taskbar at least, and a press beside the window can start one of them. A
press or a key that goes to such a program says nothing of ours. So nothing is pressed below the taskbar, and at home the window lies
beside it with all of its frame. On the way back and at the end our window is fetched when another one has come in front, as a press
in the taskbar would do it; what is still covered is done with a key, and at the end the window is told to close without the mouse.
Each such turn is told to the program and counts: when it does not get home in 25 of them, that is `no-way-back`, and when it is
still there after 15 seconds of being told to quit, `no-quit`. What was fetched from behind what stands in `notes` of the trace.

On X11 a window manager itself loses one press in some hundred when they come less than 15 ms apart; a plain program misses
them too. Up to one in twenty is only noted in the trace, more is a complaint.

## Which file does what

`Run` leads through the steps, `Actions` thinks of them, `Tour` goes from control to control, `input/` is the hand, `World`
is what happens by itself, `pages/` are the pages. `Presses` follows every single press, `Checks` and `PaintChecks` look
around at rest, `LoopWatch` watches the event loop, `WayHome` finds the way back. `State` and `Trace` write it down, `Life`
starts and ends the program.
