"""Index one offline menu capture and optionally compare matching views."""

import argparse
from html import escape
import os
from pathlib import Path
import re
from urllib.parse import quote


GROUPS = [
    ("Players and World", r"esp|players|world|minimap|chams|radar"),
    ("Dodge and parry", r"dodge|grid|parry"),
    ("Heroes", r"hero|owl|haze|talon|shiv|ivy|silver|vindicta|cast|dagger"),
    ("Scripts", r"script"),
    ("Settings and logs", r"developer|settings|bind|config|menu|context|key|search|slider|accent|scroll"),
    ("HUD and notices", r"hud|notice|snap|scoreboard|spectator|crosshair"),
    ("Other views", r"."),
]

HEADER = """<!doctype html>
<html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Menu review</title>
<style>
*{box-sizing:border-box}body{margin:auto;max-width:1640px;padding:32px 4vw 80px;background:#101319;
color:#e9edf4;font:16px/1.45 "Segoe UI",sans-serif}h1,h2{letter-spacing:-.03em;margin:.8em 0 .3em}
h1{font-size:clamp(32px,4vw,48px);margin-top:0}p{color:#bdc6d3;margin:0 0 20px}
nav{display:flex;flex-wrap:wrap;gap:8px}a{color:#80dafa}nav a{background:#242b37;padding:7px 13px;
border-radius:8px;text-decoration:none;font-size:14px}a:hover,a:focus-visible{color:white;outline:2px solid #7cd2ff}
section{display:grid;gap:16px;grid-template-columns:repeat(auto-fill,minmax(min(340px,100%),1fr))}
figure{margin:0;background:#1a202b;padding:11px;border:1px solid #303b49;border-radius:12px}
figcaption{display:flex;justify-content:space-between;gap:6px;font-size:14px;margin:0 2px 10px}
img{display:block;width:100%;border-radius:6px}figure>a{display:block}figure:target{border-color:#7cd2ff}
details{margin-top:10px}summary{cursor:pointer;color:#80dafa;font-size:14px}details img{margin-top:10px}
</style><body id="top"><h1>Menu review</h1>"""


def shots(folder):
    result = {}
    for path in sorted(folder.glob("*.png")):
        match = re.fullmatch(r"(\d+)-(.+)", path.stem)
        if not match:
            continue
        name = match[2]
        if name in result:
            raise ValueError(f"Duplicate view {name} in {folder}. Use a clean capture folder.")
        with path.open("rb") as stream:
            if stream.read(8) != b"\x89PNG\r\n\x1a\n":
                raise ValueError(f"Invalid PNG header in {path.name}")
            if stream.seek(0, os.SEEK_END) < 45:
                raise ValueError(f"Truncated PNG in {path.name}")
            stream.seek(-12, os.SEEK_END)
            if stream.read() != b"\0\0\0\0IEND\xaeB\x60\x82":
                raise ValueError(f"Missing PNG end marker in {path.name}")
        result[name] = (int(match[1]), path)
    if not result:
        raise ValueError(f"No numbered screenshots in {folder}")
    return result


def make(folder, previous=None):
    current = shots(folder)
    earlier = shots(previous) if previous else {}
    parts = [HEADER, f"<p>{len(current)} simulated views. Select an image to see the full capture.</p><nav>"]
    groups = [[] for _ in GROUPS]
    for name, (number, path) in sorted(current.items(), key=lambda item: item[1]):
        group = next(i for i, (_, pattern) in enumerate(GROUPS) if re.search(pattern, name, re.I))
        groups[group].append((number, name, path))
    for i, group in enumerate(groups):
        if group:
            parts.append(f'<a href="#group-{i}">{GROUPS[i][0]} ({len(group)})</a>')
    parts.append("</nav>")
    for i, group in enumerate(groups):
        if not group:
            continue
        parts.append(f'<h2 id="group-{i}">{GROUPS[i][0]}</h2><section>')
        for index, (number, name, path) in enumerate(group):
            title = escape(name.replace("-", " ").replace("esp ", "ESP "))
            slug = f"shot-{i}-{index}"
            parts.append(f'<figure id="{slug}"><figcaption>{title}<a href="#{slug}">#{number}</a></figcaption>')
            parts.append(image(path, folder, title))
            if name in earlier:
                parts.append("<details><summary>Earlier view</summary>")
                parts.append(image(earlier[name][1], folder, title))
                parts.append("</details>")
            parts.append("</figure>")
        parts.append('</section><p><a href="#top">Back to top</a></p>')
    parts.append("</body></html>")
    output = folder / "review.html"
    output.write_text("\n".join(parts), encoding="utf-8")
    print(f"{len(current)} views, {len(current.keys() & earlier.keys())} comparisons in {output}")


def image(path, folder, title):
    src = quote(Path(os.path.relpath(path, folder)).as_posix())
    return f'<a href="{src}"><img loading="lazy" src="{src}" alt="{title}"></a>'


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--previous", type=Path)
    args = parser.parse_args()
    try:
        make(args.folder, args.previous)
    except (OSError, ValueError) as error:
        parser.error(str(error))
