#!/usr/bin/env python3
"""Turns a trace into one page with its steps and pictures, to be read without a network: trace_html.py DIR [page.html]"""
import base64
import html
import json
import pathlib
import sys

from stress import lines_of

STYLE = """
body { font: 14px/1.45 system-ui, sans-serif; margin: 0; color: #1c1c1c; background: #fafafa }
header { position: sticky; top: 0; background: #fff; border-bottom: 1px solid #ccc; padding: 10px 20px; z-index: 1 }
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
    parts += [f"<span class=changed>{html.escape(key)}: nothing</span>" for key in before if key not in after and key != "hit"]
    return " &middot; ".join(parts)


def picture(folder, name):
    path = folder / name
    if not name or not path.is_file():
        return ""
    kind = "png" if path.suffix == ".png" else "jpeg"
    return f'<img loading=lazy alt="{html.escape(name)}" src="data:image/{kind};base64,{base64.b64encode(path.read_bytes()).decode()}">'


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    folder = pathlib.Path(sys.argv[1])
    lines = list(lines_of(folder / "trace.jsonl"))
    head = lines[0]
    steps = [line for line in lines if "do" in line]
    end = next((line for line in lines if line.get("ended")), {})
    wrong = sum(bool(line.get("complaints")) for line in steps + [end])
    facts = ", ".join(f"{key} {value}" for key, value in head.items())
    page = [f"<!doctype html><html lang=en><meta charset=utf-8><title>Stress test, seed {html.escape(str(head.get('seed')))}</title><style>{STYLE}</style>",
            f"<header><h1>{len(steps)} steps, {wrong} with something wrong</h1><div class=state>{html.escape(facts)}</div>",
            "<label><input type=checkbox onchange=\"document.body.classList.toggle('short', this.checked)\"> only what is wrong</label></header>"]
    for line in steps + ([{"step": "end", "do": {"action": "after the end"}, **end}] if end.get("complaints") else []):
        found = line.get("complaints") or []
        details = {key: line[key] for key in ("presses", "notes", "longestMs") if line.get(key)}
        page.append(f"<article{' class=wrong' if found else ''}><div class=number>{line['step']}<br>{line.get('at', 0) / 1000:.1f} s</div><div>"
                    f"<div class=what>{html.escape(told(line['do']))}</div>"
                    + "".join(f"<div class=complaint>{html.escape(one['rule'])}: {html.escape(one['text'])}</div>" for one in found)
                    + f"<div class=state>{state_of(line.get('before', {}), line.get('after', {}))}</div>"
                    + (f"<div class=state>{html.escape(json.dumps(details, ensure_ascii=False))}</div>" if details else "")
                    + picture(folder, line.get("picture", "")) + "".join(picture(folder, note) for note in line.get("notes") or [] if note.endswith("-difference.png"))
                    + f"<details><summary>as it is in the trace</summary><pre>{html.escape(json.dumps(line['do'], ensure_ascii=False, indent=1))}</pre></details></div></article>")
    target = pathlib.Path(sys.argv[2]) if len(sys.argv) == 3 else folder / "trace.html"
    target.write_text("\n".join(page) + "</html>\n", encoding="utf-8", errors="backslashreplace") # Half a character can have been typed.
    print(target)


if __name__ == "__main__":
    main()
