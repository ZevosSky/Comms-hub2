#!/usr/bin/env python3
"""app_sum.py <results.jsonl>...: what app_test.py has found, by phase, one kind beside the other. The name of a run ends with its kind."""
import collections
import json
import os
import re
import statistics
import sys

NAMES = {"plain": "plain", "vault": "encrypted", "restart": "only restarted", "on": "turned on", "off": "turned off", "rest": "second cut"}
runs = collections.defaultdict(lambda: collections.defaultdict(list))
for path in sys.argv[1:]:
    kind = os.path.basename(path).split(".")[0].rsplit("-", 1)[1]
    for text in open(path):
        line = json.loads(text)
        runs[line["phase"]][kind].append(line)
        runs["all"][kind].append(line)
kinds = [kind for kind in NAMES if kind in runs["all"]]


def short(text):
    return re.sub(r"\d+", "#", re.sub(r"\[.*\]|\{.*", "", re.sub(r"Error: .*", "Error", text)))[:90]


def middle(values):
    return f"{statistics.median(values):.2f} / {max(values):.2f}" if values else "-"


def missing(line, kind):
    return [one[kind] for one in line.get("missing", {}).values() if kind in one]


def left_by(was):
    if was["vault"] is None:
        return "no vault"
    if "turned-off" in was["vault"]:
        return "to be deleted"
    if "turn-off" in was["vault"]:
        return "to be turned off"
    return "a vault, and something in the clear" if was["clear"] else "a vault with all in it"


for phase in ("starting", "opening", "writing", "turning", "after", "ending", "all"):
    if phase not in runs:
        continue
    print(f"\n{phase:74}" + "".join(f"{NAMES[kind]:>16}" for kind in kinds))
    rows = collections.OrderedDict()

    def row(what, of):
        rows[what] = [of(runs[phase][kind]) for kind in kinds]
    row("cuts", len)
    row("with something written that no flush had covered", lambda all: sum(1 for one in all if one["open"]))
    for text in ("no vault", "a vault, and something in the clear", "a vault with all in it", "to be turned off", "to be deleted"):
        row("the cut left: " + text, lambda all, text=text: sum(1 for one in all if left_by(one["was"]) == text))
    row("pages after the cut", lambda all: sum(1 for one in all if "seconds" in one))
    row("seconds until they had looked, middle / most", lambda all: middle([one["seconds"] for one in all if "seconds" in one]))
    for text, name in (("encrypted", "encrypted"), ("in the clear", "clear"), ("neither", None)):
        row(f"in the end: {text}", lambda all, name=name: sum(1 for one in all if one["is"] == name))
    row("turned off after that, and all was there", lambda all: sum(1 for one in all if one.get("turned off") == "clear" and not one["lost"]))
    row("files that the helper showed as empty", lambda all: sum(one["emptied"] for one in all))
    row("a database that the engine threw away", lambda all: sum(1 for one in all if one["thrown away"]))
    row("second starts", lambda all: sum(1 for one in all if "kept" in one))
    row("with something lost", lambda all: sum(1 for one in all if one["lost"]))
    texts = collections.Counter(short(text) for kind in kinds for one in runs[phase][kind] for text in one["lost"])
    for text, _ in sorted(texts.items()):
        row("  " + text, lambda all, text=text: sum(1 for one in all if any(short(lost) == text for lost in one["lost"])))
    for kind in ("sid", "cookie", "strict", "relaxed", "opfs", "local", "cache"):
        row(f"seconds of writing that are gone, {kind}", lambda all, kind=kind: middle([some for one in all for some in missing(one, kind)]))
    for what, values in rows.items():
        print(f"{what:74}" + "".join(f"{value:>16}" for value in values))
