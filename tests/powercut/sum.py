#!/usr/bin/env python3
"""sum.py <results.jsonl>...: what files_test.py has found, one column for each name. Results of the parts of a run go together."""
import collections
import json
import os
import sys

columns = collections.OrderedDict()
for path in sys.argv[1:]:
    columns.setdefault(os.path.basename(path).split(".")[0], []).extend(json.loads(line) for line in open(path))
rows = collections.OrderedDict([("cuts", None), ("with something lost", None), ("with something open", None), ("files emptied by the helper", None)])
seen = {}
for name, lines in columns.items():
    here = seen[name] = collections.Counter()
    here["cuts"] = len(lines)
    here["with something lost"] = sum(1 for line in lines if line["lost"])
    here["with something open"] = sum(1 for line in lines if " open 0 " not in line["made"])
    here["files emptied by the helper"] = sum(line["emptied"] for line in lines)
    for line in lines:
        for what, count in line["counts"].items():
            here[what] += count
            rows.setdefault(what)
print(" " * 48 + "".join(f"{name:>12}" for name in columns))
for row in list(rows)[:4] + sorted(list(rows)[4:]):
    print(f"{row:48}" + "".join(f"{seen[name][row]:12}" for name in columns))
for name, lines in columns.items():
    lost = collections.Counter(text for line in lines for text in line["lost"])
    for text, count in lost.most_common(12):
        print(f"LOST {name}: {count} x {text[:200]}")
