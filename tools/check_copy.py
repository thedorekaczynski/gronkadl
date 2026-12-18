"""tools/check_copy.py - the menu's copy rules (docs/menu.md) over every string
a player can read that the harness can't see by walking settings: notes,
callouts, status lines and notices in the product's source, and the docs.

The banned phrases are the harness's own list (kBanned in tools/harness.cpp,
the `design` scenario), read from there so there is one list.

    python tools/check_copy.py        # exit 1 and one line per hit
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
# What ships: the DLL's and the loader's source, the shipped scripts, the docs.
SOURCE_DIRS = ["app", "core", "features", "game", "gfx", "platform", "script", "ui", "loader", "launcher"]
SOURCE_EXT = {".cpp", ".h", ".hpp", ".c"}
SCRIPT_DIRS = ["scripts"]
DOC_GLOBS = ["README.md", "docs/*.md", "docs/**/*.md"]
STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
# Lines allowed a banned phrase, each with the reason. Keep it short.
ALLOW = {
    # Dragging a HUD panel in the menu: Alt turns snapping off. A menu drag
    # modifier, not a key needed to play.
    ("features/hud/page.cpp", "hold alt"),
}


def banned():
    text = (ROOT / "tools" / "harness.cpp").read_text(encoding="utf-8")
    block = re.search(r"kBanned\[\]\s*=\s*\{(.*?)\};", text, re.S)
    if not block:
        sys.exit("check_copy: no kBanned list in tools/harness.cpp")
    body = re.sub(r"//[^\n]*", "", block.group(1))
    phrases = re.findall(r'"([^"]+)"', body)
    if not phrases:
        sys.exit("check_copy: kBanned is empty")
    return phrases


def files():
    for d in SOURCE_DIRS:
        base = ROOT / d
        if base.is_dir():
            for p in base.rglob("*"):
                if p.suffix in SOURCE_EXT and "generated" not in p.name and "third_party" not in p.parts:
                    yield p, "source"
    for d in SCRIPT_DIRS:
        base = ROOT / d
        if base.is_dir():
            for p in base.rglob("*.lua"):
                yield p, "script"
    seen = set()
    for g in DOC_GLOBS:
        for p in ROOT.glob(g):
            if p not in seen:
                seen.add(p)
                yield p, "doc"


def main():
    phrases = banned()
    # Internals ("0x", "m_", ".dll") are normal in code and in docs written for
    # contributors; in source only string literals count, and only the
    # phrases a player would read as instructions or policy count in docs.
    player_facing = [p for p in phrases if " " in p or p in ("sandbox", "insecure")]
    hits = []
    for path, kind in files():
        try:
            lines = path.read_text(encoding="utf-8").splitlines()
        except UnicodeDecodeError:
            continue
        rel = path.relative_to(ROOT).as_posix()
        for n, line in enumerate(lines, 1):
            if kind == "doc":
                # Docs describe the scope and the match types; only the
                # held-key instructions are banned there.
                texts, check = [line], [p for p in player_facing if p.startswith("hold ")]
            else:
                stripped = line.strip()
                if stripped.startswith(("//", "--", "#include", "GK_INFO", "GK_WARN", "GK_ERROR", "GK_DEBUG")):
                    continue
                texts, check = STRING.findall(line), player_facing
            for t in texts:
                low = t.lower()
                for p in check:
                    if p in low and (rel, p) not in ALLOW:
                        hits.append(f"{rel}:{n}: \"{p}\" in {t.strip()[:100]!r}")
    for h in hits:
        print(h)
    print(f"check_copy: {len(hits)} found" if hits else "check_copy: clean")
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main())
