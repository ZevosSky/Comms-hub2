#!/usr/bin/env python3
"""Runs the stress test, once or many times, replays a trace, and cuts a failing one down to the steps it needs.

    stress.py run    --program build/stress --out DIR [--seeds 1-20] [--jobs 2] [-- options of the program]
    stress.py spam   --program build/stress --out DIR "main/panel/app.awake" [--count 300] [--every 15]
    stress.py replay --program build/stress --out DIR trace.jsonl
    stress.py shrink --program build/stress --out DIR trace.jsonl [--rule press-lost]

Beside what the program says of itself, this looks at how it ended, at what the sanitizers wrote, and for processes that are
still there. Everything after "--" goes to the program, for example "--input system --pages web --blocked 250".

For a build machine: with --only-serious the exit code speaks only of what SERIOUS names, and the rest is a warning; with
--print-trace the steps of a run with complaints are printed as a trace that "replay" takes, and what was on the screen; with
--pictures-in-log small pictures of that are printed as text as well, in the form of tests/windows/Report.h.
"""
import argparse
import base64
import concurrent.futures
import itertools
import json
import os
import pathlib
import re
import subprocess
import sys
import time
import uuid

MARK = "COMMSHUB_STRESS_RUN"
# It ended, it did not end, it did not answer, or a press did not do its job once. Everything else can be seen and has done no harm.
SERIOUS = {"crash", "hang", "unfinished", "did not begin", "no-start", "no-quit", "sanitizer", "press-lost", "press-wrong", "clicked-twice", "switch-parity", "browser-broke"}
# In a trace: the window of another program that lay where the step has pressed.
STRANGERS = ("stranger", "strangerAtSecond")
MOST_PICTURES = 14                                  # As in tests/windows/Report.h: a log has an end.
MOST_WORDS = 80
# The program opens its pages anew then, so nothing else tells. The test ends page processes, and never the browser. See src/engine/common/BrowserLife.h.
BROKE = re.compile(r"Edge's main process ended by itself.*")
NOISE = re.compile(r"ERROR: (AddressSanitizer|LeakSanitizer)|runtime error:|^ASSERT|QObject::|QWidget::|QPainter::|QBackingStore|QWindow::", re.M)


def lines_of(trace):
    """The last line lacks its end when the program died in its step."""
    for line in pathlib.Path(trace).read_text(encoding="utf-8", errors="replace").split("\n"):
        for end in ("", "}"):
            try:
                yield json.loads(line + end)
                break
            except ValueError:
                pass


def complaints_of(trace):
    found = []
    for line in lines_of(trace):
        found += [(line.get("step", "end"), one["rule"], one["text"]) for one in line.get("complaints") or []]
    return found


def processes_left(mark):
    """Processes that inherited the mark of this run. Only Linux tells."""
    left = []
    for folder in pathlib.Path("/proc").glob("[0-9]*"):
        try:
            if f"{MARK}={mark}".encode() in (folder / "environ").read_bytes().split(b"\0"):
                left.append((int(folder.name), (folder / "comm").read_text().strip()))
        except OSError:
            pass
    return left


def run(program, folder, options, limit):
    """One run. Returns its complaints as (step, rule, text)."""
    folder = pathlib.Path(folder).absolute()
    folder.mkdir(parents=True, exist_ok=True)
    trace = folder / "trace.jsonl"
    trace.unlink(missing_ok=True)
    mark = uuid.uuid4().hex
    with open(folder / "output.txt", "wb") as output:
        program = subprocess.Popen([program, "--folder", str(folder), *options], stdout=output, stderr=subprocess.STDOUT,
                                   env={**os.environ, "QT_FORCE_STDERR_LOGGING": "1", MARK: mark}) # Else Windows gives what it says to a debugger.
        try:
            code = program.wait(limit)
        except subprocess.TimeoutExpired:
            program.kill()
            program.wait()
            code = None
    found = complaints_of(trace) if trace.exists() else []
    text = (folder / "output.txt").read_text(errors="replace")
    last = max((line["step"] for line in lines_of(trace) if "step" in line), default=0) if trace.exists() else 0
    if code is None:
        found.append((last, "unfinished", f"Still busy after {limit} s and stopped. If the steps go on until then, it only needs a larger --limit"))
    elif code not in (0, 1):
        found.append((last, "crash" if code != 2 else "did not begin", f"The program ended with {code}"))
    for match in BROKE.finditer(text):
        found.append(("?", "browser-broke", match.group().strip()[:300]))
    for match in NOISE.finditer(text):
        line = text[text.rfind("\n", 0, match.start()) + 1:].split("\n", 1)[0]
        rule = "sanitizer" if "anitizer" in line or "runtime error" in line else "message"
        # Which step it was in is not known. The leaks come at the very end.
        found.append(("?", rule, line.strip()[:300]))
    for _ in range(20):
        left = processes_left(mark)
        if not left:
            break
        time.sleep(0.25)
    if left:
        found.append(("end", "process-left", ", ".join(f"{name} ({number})" for number, name in left)))
    return found


def show(name, found):
    print(f"{name}: " + ("nothing wrong" if not found else f"{len(found)} complaints"), flush=True)
    counted = {}
    for step, rule, text in found:
        counted.setdefault((rule, text), []).append(step)
    for (rule, text), steps in counted.items():
        print(f"    {rule:18} step {steps[0]}{'' if len(steps) == 1 else f' and {len(steps) - 1} more'}: {text[:400]}", flush=True)


def print_trace(folder):
    """The steps without the states around them, so that a minute is some ten thousand letters."""
    trace = pathlib.Path(folder) / "trace.jsonl"
    print("---- the trace, for \"stress.py replay\"")
    for line in lines_of(trace) if trace.exists() else []:
        if "do" in line:
            print(json.dumps({"step": line["step"], "do": line["do"]}))
        elif "seed" in line:
            print(json.dumps(line))
    print("---- its end", flush=True)


def print_words(folder):
    """What the program and Qt themselves have said last. With QT_LOGGING_RULES=commshub.leaving=true that is whether a press on Close arrived."""
    output = pathlib.Path(folder) / "output.txt"
    lines = output.read_text(encoding="utf-8", errors="replace").splitlines() if output.exists() else []
    said = [line.rstrip() for line in lines if line.strip() and not line.startswith("step ")]
    print("---- what the program said" + (f", the last {MOST_WORDS} of {len(said)} lines" if len(said) > MOST_WORDS else ""))
    for line in said[-MOST_WORDS:]:
        print("    " + line[:300])


def tell_screen(folder, with_pictures):
    """What was on the screen at each complaint, which windows of other programs the steps have met or opened, and how it got home and ended."""
    folder = pathlib.Path(folder)
    trace = folder / "trace.jsonl"
    print("---- what was on the screen")
    pictures = 0
    others = []
    for line in lines_of(trace) if trace.exists() else []:
        if "do" not in line:
            continue
        name = f"step {line['step']} {line['do']['action']}"
        for key in STRANGERS:
            if line.get("before", {}).get(key) and line["do"]["action"] != "rest":
                print(f"{name}: goes to {line['before'][key]}")
        if "others" in line:
            print("".join(f"{name}: now there is {one}\n" for one in line["others"] if one not in others)
                  + "".join(f"{name}: gone is {one}\n" for one in others if one not in line["others"]), end="")
            others = line["others"]
        if line.get("complaints"):
            print(f"{name}: WRONG, " + ", ".join(one["rule"] for one in line["complaints"]))
        elif line["do"]["action"] in ("home", "quit"):
            print(f"{name}: nothing wrong")
        else:
            continue
        if line.get("notes"):
            again = [(note, len(list(group))) for note, group in itertools.groupby(line["notes"])]
            print("    by itself: " + "; ".join(note + (f" ({times} times)" if times > 1 else "") for note, times in again))
        print("    presses: " + (json.dumps(line["presses"]) if line.get("presses") else "none arrived"))
        if not line.get("complaints"):
            continue
        seen = line.get("seen") or {}
        print("    for the program: " + "; ".join((seen.get("state") or {}).get("places") or ["nothing is on the screen"]))
        for window in seen.get("screen") or []:
            print(f"    on the screen, from the top: {window}")
        picture = folder / (seen.get("forLog") or "none")
        if with_pictures and pictures < MOST_PICTURES and picture.is_file():
            pictures += 1
            text = base64.b64encode(picture.read_bytes()).decode()
            print(f"BEGIN PICTURE {pictures} (JPEG, base64, {picture.stat().st_size} bytes) {folder.name} {name}")
            for at in range(0, len(text), 1000):
                print(text[at:at + 1000])
            print(f"END PICTURE {pictures}")
    print_words(folder)
    print("---- its end", flush=True)


def seeds_of(text):
    for part in text.split(","):
        first, _, last = part.partition("-")
        yield from range(int(first), int(last or first) + 1)


def command_run(arguments, options):
    seeds = list(seeds_of(arguments.seeds))
    # One that is asked for several times has a folder for each: the next run begins while the last one is still being read.
    folders = [pathlib.Path(arguments.out) / (f"seed-{seed}" + (f"-{seeds[:at].count(seed) + 1}" if seed in seeds[:at] else "")) for at, seed in enumerate(seeds)]

    def one(seed, folder):
        return seed, folder, run(arguments.program, folder, ["--seed", str(seed), *options], arguments.limit)

    wrong = grave = 0
    print("seeds " + ", ".join(map(str, seeds)), flush=True)
    with concurrent.futures.ThreadPoolExecutor(arguments.jobs) as pool:
        for done in concurrent.futures.as_completed([pool.submit(one, *both) for both in zip(seeds, folders)]):
            seed, folder, found = done.result()
            is_grave = any(rule in SERIOUS for _, rule, _ in found)
            wrong += bool(found)
            grave += is_grave
            show(folder.name.replace("-", " ", 1), found)
            if arguments.pictures_in_log or (found and arguments.print_trace):
                tell_screen(folder, arguments.pictures_in_log)
            if found and arguments.print_trace:
                print_trace(folder)
            if found and not is_grave and arguments.only_serious and os.environ.get("GITHUB_ACTIONS"):
                print(f"::warning title=Stress test::Seed {seed}: only small complaints, {', '.join(sorted({rule for _, rule, _ in found}))}", flush=True)
    print(f"{len(seeds)} runs, {wrong} with complaints" + (f", {grave} of them serious" if arguments.only_serious else ""))
    return (grave if arguments.only_serious else wrong) != 0


def command_spam(arguments, options):
    found = run(arguments.program, arguments.out, ["--spam", arguments.control, "--count", str(arguments.count), "--every", str(arguments.every), *options], arguments.limit)
    show(arguments.control, found)
    return bool(found)


def command_replay(arguments, options):
    found = run(arguments.program, arguments.out, ["--replay", arguments.trace, *options], arguments.limit)
    show(arguments.trace, found)
    if arguments.pictures_in_log:
        tell_screen(arguments.out, True)
    return bool(found)


def command_shrink(arguments, options):
    """Delta debugging: leaves out ever smaller pieces, as long as the same complaint still comes."""
    lines = list(lines_of(arguments.trace))
    head, steps = lines[0], [line for line in lines if "do" in line and line["do"]["action"] != "quit"]
    rule = arguments.rule
    if not rule:
        found = complaints_of(arguments.trace)
        rule = found[0][1] if found else "crash"
    ends = [index for index, line in enumerate(steps) if any(one["rule"] == rule for one in line.get("complaints") or [])]
    steps = steps[: ends[0] + 1] if ends else steps
    last = [steps.pop()] if ends else []            # The step that brought it to light always stays.
    out = pathlib.Path(arguments.out).absolute()
    out.mkdir(parents=True, exist_ok=True)
    tries = 0

    def fails(chosen):
        nonlocal tries
        for _ in range(arguments.again):
            tries += 1
            trace = out / "try.jsonl"
            trace.write_text("\n".join(json.dumps(line) for line in [head] + [{"step": one["step"], "do": one["do"]} for one in chosen + last]) + "\n", encoding="utf-8")
            if any(one[1] == rule for one in run(arguments.program, out / "try", ["--replay", str(trace), "--pictures", "0", *options], arguments.limit)):
                return True
        return False

    def keep(chosen):
        (out / "small.jsonl").write_text((out / "try.jsonl").read_text(encoding="utf-8"), encoding="utf-8")
        print(f"    {len(chosen) + len(last)} steps are enough", flush=True)

    print(f"looking for the steps that lead to \"{rule}\", from {len(steps) + len(last)}", flush=True)
    if not fails(steps):
        print("it does not come again with the whole trace: it needs luck, or another computer")
        return True
    keep(steps)
    pieces = 2
    while steps:
        size = max(1, -(-len(steps) // pieces))
        for start in range(0, len(steps), size):
            rest = steps[:start] + steps[start + size:]
            if fails(rest):
                steps = rest
                keep(steps)
                pieces = max(pieces - 1, 2)
                break
        else:
            if size == 1:
                break
            pieces = min(pieces * 2, len(steps))
    print(f"{len(steps) + len(last)} steps after {tries} tries: {out / 'small.jsonl'}")
    for one in steps + last:
        print("    " + json.dumps(one["do"])[:300])
    return False


def main():
    options = []
    given = sys.argv[1:]
    if "--" in given:
        options = given[given.index("--") + 1:]
        given = given[: given.index("--")]
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("run", "spam", "replay", "shrink"):
        command = commands.add_parser(name)
        command.add_argument("--program", required=True)
        command.add_argument("--out", required=True)
        command.add_argument("--limit", type=float, default=900, help="seconds for one run")
        if name == "run":
            command.add_argument("--seeds", default="1")
            command.add_argument("--jobs", type=int, default=1)
            command.add_argument("--only-serious", action="store_true", help="a small complaint is told, but does not count for the exit code")
            command.add_argument("--print-trace", action="store_true", help="print the steps of each run with complaints")
        elif name == "spam":
            command.add_argument("control")
            command.add_argument("--count", type=int, default=200)
            command.add_argument("--every", type=int, default=30)
        else:
            command.add_argument("trace")
        if name in ("run", "replay"):
            command.add_argument("--pictures-in-log", action="store_true", help="print what was on the screen, with a small picture of each complaint as text")
        if name == "shrink":
            command.add_argument("--rule", help="the complaint to keep; the first one if left out")
            command.add_argument("--again", type=int, default=2, help="how often a shorter trace may fail to show it")
    arguments = parser.parse_args(given)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace") # Names of apps that a console of Windows cannot show.
    arguments.program = os.path.abspath(arguments.program)
    return int({"run": command_run, "spam": command_spam, "replay": command_replay, "shrink": command_shrink}[arguments.command](arguments, options))


if __name__ == "__main__":
    sys.exit(main())
