#!/usr/bin/env python3
"""Turns a trace into one page with its steps and pictures, to be read without a network: trace_html.py DIR [page.html]

At the top the run in a few words and all its pictures in a row; below them one paragraph for each step."""
import base64
import collections
import html
import json
import pathlib
import sys

from stress import STRANGERS, lines_of

STYLE = """
body { font: 14px/1.45 system-ui, sans-serif; margin: 0; color: #1c1c1c; background: #fafafa }
header { background: #fff; border-bottom: 1px solid #ccc; padding: 14px 20px }
header p { margin: 0 0 6px; max-width: 110ch } header ul { margin: 4px 0; padding-left: 20px }
.sheet { display: grid; grid-template-columns: repeat(auto-fill, minmax(190px, 1fr)); gap: 10px; margin: 12px 0 }
.sheet a { color: #555; text-decoration: none; font-size: 12px } .sheet a.wrong { color: #b00020; font-weight: 600 }
.sheet img { display: block; width: 100%; aspect-ratio: 16 / 9; object-fit: cover; margin: 0 }
h1 { font-size: 17px; margin: 0 0 4px } label { margin-right: 16px }
article { padding: 8px 20px; border-bottom: 1px solid #e4e4e4; display: grid; grid-template-columns: 90px 1fr; gap: 4px 16px }
article.wrong { background: #fff1ef } .number { color: #666 } .wrong .number { color: #b00020; font-weight: 600 }
.what { font-weight: 600; overflow-wrap: anywhere } .state { color: #555; overflow-wrap: anywhere } .changed { color: #0a58a6 }
.complaint { color: #b00020; overflow-wrap: anywhere } img { max-width: 100%; border: 1px solid #ccc; margin-top: 6px }
summary { color: #666; cursor: pointer } pre { white-space: pre-wrap; overflow-wrap: anywhere; font-size: 12px }
body.short article:not(.wrong) { display: none }
"""


def told(step):
    """A step in one line."""
    def target(key):
        one = step.get(key)
        return "" if not one else f"{one.get('control') or 'a point'} at {one['point'][0]}, {one['point'][1]}"

    words = [step["action"], target("first")]
    if step.get("second"):
        words.append("and " + target("second"))
    if step.get("count", 1) > 1:
        words.append(f"{step['count']} times, every {step.get('every', 0)} ms")
    if step.get("button", 1) != 1:
        words.append("with the " + ("middle" if step["button"] == 2 else "right") + " button")
    if step.get("keys"):
        words.append(" ".join(step["keys"]))
    if step.get("text"):
        words.append(json.dumps(step["text"][:60], ensure_ascii=False))
    if step.get("event"):
        words.append(f"[after {step.get('after', 0)} ms by itself: {step['event']} {step.get('app', '')} {step.get('value', '')}]")
    return " ".join(word for word in words if word)


def state_of(before, after):
    """The state after the step. What the step has changed is marked."""
    parts = []
    for key, value in after.items():
        text = html.escape(f"{key}: {', '.join(value) if isinstance(value, list) else value}")
        parts.append(f"<span class=changed>{text}</span>" if before.get(key) != value else text)
    parts += [f"<span class=changed>{html.escape(key)}: nothing</span>" for key in before if key not in after and key not in ("hit", *STRANGERS)]
    return " &middot; ".join(parts)


def picture(folder, name, pictures):
    """The place of a picture. The picture itself goes into `pictures`, because it is shown in two places."""
    path = folder / name
    if not name or not path.is_file():
        return ""
    kind = "png" if path.suffix == ".png" else "jpeg"
    pictures[name] = f"data:image/{kind};base64,{base64.b64encode(path.read_bytes()).decode()}"
    return f'<img alt="{html.escape(name)}" data-name="{html.escape(name)}">'


def in_short(head, steps, end):
    """What somebody wants to know who does not read on."""
    pages = "real pages in the browser engine" if head.get("pages") == "web" else "plain test pages"
    hand = "straight into the program" if head.get("input") == "Qt" else f"with the mouse and the keys of the system ({head.get('input')})"
    pressed = sum((line.get("presses") or {}).get("arrived", 0) for line in steps)
    left_out = collections.Counter()
    for line in steps:
        left_out.update((line.get("presses") or {}).get("leftOut") or {})
    rules = collections.Counter(one["rule"] for line in steps + [end] for one in line.get("complaints") or [])
    longest = max(steps, key=lambda line: line.get("longestMs", 0), default={})
    text = [f"Seed {head.get('seed')}, theme {head.get('theme')} {'dark' if head.get('dark') else 'light'}, {pages}, pressed {hand}: "
            f"{len(steps)} steps with {pressed} presses in {end.get('seconds', '?')} seconds."]
    text.append("Nothing was wrong." if not rules else "Wrong: " + ", ".join(f"{rule} ({count})" for rule, count in rules.most_common()) + ".")
    if longest.get("longestMs"):
        text.append(f"The longest time without an answer was {longest['longestMs']} ms, in step {longest['step']}.")
    if not end:
        text.append("The trace has no end: the program was stopped, or it crashed.")
    return "".join(f"<p>{html.escape(line)}</p>" for line in text) + ("<p>Presses that the program leaves out on purpose:</p><ul>" + "".join(
        f"<li>{html.escape(rule)}: {count}</li>" for rule, count in left_out.most_common()) + "</ul>" if left_out else "")


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    folder = pathlib.Path(sys.argv[1])
    lines = list(lines_of(folder / "trace.jsonl"))
    head = lines[0]
    steps = [line for line in lines if "do" in line]
    end = next((line for line in lines if line.get("ended")), {})
    wrong = sum(bool(line.get("complaints")) for line in steps + [end])
    pictures, sheet = {}, []
    for line in steps:
        if place := picture(folder, line.get("picture", ""), pictures):
            sheet.append(f"<a{' class=wrong' if line.get('complaints') else ''} href=\"#step-{line['step']}\">{place}step {line['step']}, {line.get('at', 0) / 1000:.0f} s</a>")
    page = [f"<!doctype html><html lang=en><meta charset=utf-8><title>Stress test, seed {html.escape(str(head.get('seed')))}</title><style>{STYLE}</style>",
            f"<header><h1>{len(steps)} steps, {wrong} with something wrong</h1>{in_short(head, steps, end)}<div class=sheet>{''.join(sheet)}</div>",
            "<label><input type=checkbox onchange=\"document.body.classList.toggle('short', this.checked)\"> only what is wrong</label></header>"]
    for line in steps + ([{"step": "end", "do": {"action": "after the end"}, **end}] if end.get("complaints") else []):
        found = line.get("complaints") or []
        details = {key: line[key] for key in ("presses", "notes", "longestMs") if line.get(key)}
        details |= {key: line["before"][key] for key in STRANGERS if key in line.get("before", {})}
        page.append(f"<article id=step-{line['step']}{' class=wrong' if found else ''}><div class=number>{line['step']}<br>{line.get('at', 0) / 1000:.1f} s</div><div>"
                    f"<div class=what>{html.escape(told(line['do']))}</div>"
                    + "".join(f"<div class=complaint>{html.escape(one['rule'])}: {html.escape(one['text'])}</div>" for one in found)
                    + f"<div class=state>{state_of(line.get('before', {}), line.get('after', {}))}</div>"
                    + (f"<div class=state>{html.escape(json.dumps(details, ensure_ascii=False))}</div>" if details else "")
                    + picture(folder, line.get("picture", ""), pictures) + "".join(picture(folder, note, pictures) for note in line.get("notes") or [] if note.endswith("-difference.png"))
                    + f"<details><summary>as it is in the trace</summary><pre>{html.escape(json.dumps(line['do'], ensure_ascii=False, indent=1))}</pre></details></div></article>")
    page.append(f"<script>const pictures = {json.dumps(pictures)};\nfor (const one of document.querySelectorAll('img[data-name]')) {{ one.src = pictures[one.dataset.name]; }}</script>")
    target = pathlib.Path(sys.argv[2]) if len(sys.argv) == 3 else folder / "trace.html"
    target.write_text("\n".join(page) + "</html>\n", encoding="utf-8", errors="backslashreplace") # Half a character can have been typed.
    print(target)


if __name__ == "__main__":
    main()
