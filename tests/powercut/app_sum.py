#!/usr/bin/env python3
"""app_sum.py <results.jsonl>...: what app_test.py has found, by phase, plain beside encrypted. The name of a run ends with -plain or -vault."""
import collections
import json
import os
import re
import statistics
import sys

KINDS = ("plain", "vault")
runs = collections.defaultdict(lambda: {kind: [] for kind in KINDS})
for path in sys.argv[1:]:
    name = os.path.basename(path).split(".")[0]
    for text in open(path):
        line = json.loads(text)
        line["name"] = os.path.basename(path)
        runs[line["phase"]][name.rsplit("-", 1)[1]].append(line)
        runs["all"][name.rsplit("-", 1)[1]].append(line)


def short(text):
    return re.sub(r"\d+", "#", re.sub(r"\[.*\]", "", re.sub(r"Error: .*", "Error", text)))[:90]


def middle(values):
    return f"{statistics.median(values):.2f} / {max(values):.2f}" if values else "-"


for phase in ("starting", "opening", "writing", "ending", "all"):
    if phase not in runs:
        continue
    print(f"\n{phase:74}{'plain':>14}{'encrypted':>14}")
    rows = collections.OrderedDict()

    def row(what, of):
        rows[what] = [of(runs[phase][kind]) for kind in KINDS]
    row("cuts", len)
    row("with something written that no flush had covered", lambda all: sum(1 for one in all if one["open"]))
    row("a page after the cut", lambda all: sum(1 for one in all if "seconds" in one))
    row("seconds until it had looked, middle / most", lambda all: middle([one["seconds"] for one in all if "seconds" in one]))
    row("files that the helper showed as empty", lambda all: sum(one["emptied"] for one in all))
    row("a profile still in the clear after the start", lambda all: sum(1 for one in all if "left in the clear" in one))
    row("second starts", lambda all: sum(1 for one in all if "kept" in one))
    row("with something lost", lambda all: sum(1 for one in all if one["lost"]))
    texts = collections.Counter(short(text) for kind in KINDS for one in runs[phase][kind] for text in one["lost"])
    for text, _ in sorted(texts.items()):
        row("  " + text, lambda all, text=text: sum(1 for one in all if any(short(lost) == text for lost in one["lost"])))
    for kind in ("sid", "cookie", "strict", "relaxed", "opfs", "local", "cache"):
        row(f"seconds of writing that are gone, {kind}",
            lambda all, kind=kind: middle([one["missing"][kind] for one in all if kind in one.get("missing", {})]))
    for what, (one, other) in rows.items():
        print(f"{what:74}{one:>14}{other:>14}")
