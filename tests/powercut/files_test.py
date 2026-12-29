"""The made-up files (files.py), plain beside encrypted: the same writes, and cuts at the same steps.

    run.sh files_test.py record <name> <plain|vault> <seed> <steps> [helper] [mount options]
    run.sh files_test.py cut <name> <cuts> <seed> [part/parts]

The results go to <name>.<kind>.jsonl, one line for each cut.
"""
import json
import os
import random
import sys
import time

import rig

WAYS = os.environ.get("POWERCUT_WAYS", "none none some some torn torn late all").split()


def place():
    return rig.HOME + "/run/shown"


def files(what, kind, *rest, helper=None, **more):
    here = os.path.dirname(os.path.abspath(__file__))
    vault = [helper, place()] if kind == "vault" else []
    return rig.as_user("python3", here + "/files.py", what, kind, rig.DISK + "/data", *rest, *vault, **more)


def record(name, kind, seed, steps, helper, options):
    image, log = f"{rig.WORK}/{name}.img", f"{rig.WORK}/{name}.rec"
    rig.new_image(image)
    with rig.PracticeDisk(image, log, options) as disk:
        rig.run("install", "-d", "-o", rig.USER, "-m", "700", rig.DISK + "/data")
        rig.run("sync", "-f", rig.DISK)
        disk.mark("begin")
        begun = time.time()
        if files("write", kind, rig.MARKS, seed, steps, helper=helper).wait(280) != 0:
            raise RuntimeError("the writer failed")
        time.sleep(2)
        disk.mark("idle")
    with open(f"{rig.WORK}/{name}.json", "w") as file:
        json.dump({"kind": kind, "seed": seed, "steps": steps, "helper": helper, "options": options}, file)
    seen = rig.Record(log)
    print(f"{name}: {time.time() - begun:.0f} s, {len(seen)} events, {seen.flushes} flushes, {seen.written / 1e6:.1f} MB,"
          f" {sum(1 for one in seen.open if one)} events with something open")


def cut(name, cuts, seed, part, parts):
    with open(f"{rig.WORK}/{name}.json") as file:
        given = json.load(file)
    seen = rig.Record(f"{rig.WORK}/{name}.rec")
    places = [(event, text) for event, _, text in seen.marks if text.startswith("step") or text == "closed"] + [(len(seen), "")]
    draw = random.Random(seed)
    copy = f"{rig.WORK}/{name}.{part}.copy"
    with open(f"{rig.WORK}/{name}.{part}.jsonl", "a") as out:
        for number in range(cuts):
            # Drawn alike for both kinds: after which step, in the middle of the writing or right after a promise, and what is left.
            at = draw.randrange(len(places) - 1)
            share = draw.random()
            in_a_gap = draw.random() < 2 / 3
            way = draw.choice(WAYS)
            if number % parts != part:
                continue
            event = None if in_a_gap else places[at][0] + 1
            for at in [*range(at, len(places) - 1), *range(at)] if in_a_gap else ():
                event = seen.between(places[at][0] + 1, places[at + 1][0] + 1, share, True)
                if event is not None:
                    break
            done = given["steps"] if places[at][1] == "closed" else int(places[at][1].split()[1])
            made = rig.run(rig.BIN + "/cut", "make", f"{rig.WORK}/{name}.img", f"{rig.WORK}/{name}.rec", copy, event, way,
                           seed * 1000 + number).strip()
            try:
                with rig.Copy(copy):
                    check = files("check", given["kind"], given["seed"], done, helper=given["helper"], stdout=-1, stderr=-1, text=True)
                    said, errors = check.communicate(timeout=120)
            finally:
                os.unlink(copy)
            line = {"cut": number, "step": done, "event": event, "gap": in_a_gap, "way": way, "made": made}
            line.update(json.loads(said) if check.returncode == 0 else {"lost": ["the check failed: " + errors[-600:]], "counts": {}})
            line["emptied"] = errors.count("lost its first block")
            print(json.dumps(line), file=out, flush=True)


def main():
    what, name = sys.argv[1:3]
    if what == "record":
        kind, seed, steps = sys.argv[3:6]
        rig.prepare_system(kind)
        record(name, kind, int(seed), int(steps), sys.argv[6] if len(sys.argv) > 6 else None, sys.argv[7] if len(sys.argv) > 7 else "")
    else:
        with open(f"{rig.WORK}/{name}.json") as file:
            rig.prepare_system(json.load(file)["kind"])
        part, parts = (int(one) for one in (sys.argv[5] if len(sys.argv) > 5 else "0/1").split("/"))
        cut(name, int(sys.argv[3]), int(sys.argv[4]), part, parts)


if __name__ == "__main__":
    main()
