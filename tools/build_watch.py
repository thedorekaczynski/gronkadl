"""Watches Steam's build id for Deadlock and, on a new build, runs every check
against it and reports what moved, what was found again and what is off.

    python tools\\build_watch.py             # run the checks if the build changed since the last run
    python tools\\build_watch.py --force     # run them now, whatever the build
    python tools\\build_watch.py --watch 10  # look every 10 minutes, run on a change
    python tools\\build_watch.py --status    # the installed build and the last one checked
    python tools\\build_watch.py --selftest  # the comparison, on made-up output

The checks are build\\gk_tests.exe (every resolver against the installed
binaries) and the --check of tools/schema.py, items.py, threats.py, melee_data.py,
particles.py, game_art.py, hitboxes.py and souls.py. Each run's results go to %APPDATA%\\gronkadl\\builds\\: last.json
(what the next run compares against), report-<build>.md and an item
snapshot and report. Rechecking a build keeps its previous baseline.

What the report calls
  moved     a check that passed both times, its detail naming another place
            (+0x..., a slot): found again by name or shape where it now is;
  off       a check failing now, or a --check tool that failed;
  changed   a check that passed both times with another detail and no place
            in it (a count, a value);
  new       a check failing last time and passing now.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from source2 import APP_ID, ROOT, game_arg  # noqa: E402

TOOLS = ("schema", "items", "threats", "game_art", "melee_data", "particles", "hitboxes", "souls")
PLACE = re.compile(r"\+0x[0-9A-Fa-f]+|\bslot \d+|\b0x[0-9A-Fa-f]{5,}\b")


def state_dir() -> Path:
    base = os.environ.get("APPDATA")
    return (Path(base) if base else Path.home()) / "gronkadl" / "builds"


def build_of(game: Path) -> dict:
    """Steam's build id for the installed game, and when Steam last updated it."""
    manifest = game.parent.parent / f"appmanifest_{APP_ID}.acf"
    if not manifest.is_file():
        raise SystemExit(f"no app manifest beside the game: {manifest}")
    text = manifest.read_text(encoding="utf-8-sig", errors="replace")
    build = re.search(r'"buildid"\s+"(\d+)"', text)
    updated = re.search(r'"LastUpdated"\s+"(\d+)"', text)
    if not build:
        raise SystemExit("the app manifest names no build id")
    return {"build": build.group(1), "updated": int(updated.group(1)) if updated else 0}


def parse_tests(out: str) -> tuple[dict, list]:
    """gk_tests' output as {key: {"ok": bool, "detail": str}}: each check by its
    case, its text and how many times that text came before in the case; each
    indented note the same way. Skips are left out. Also the cases that read
    the installed game (the runner's GAME line after them)."""
    checks: dict = {}
    game: list = []
    case = ""
    seen: dict = {}

    def put(what: str, ok: bool, detail: str) -> None:
        n = seen.get((case, what), 0)
        seen[(case, what)] = n + 1
        checks[f"{case} | {what}#{n}"] = {"ok": ok, "detail": detail}

    for line in out.splitlines():
        if not line.strip():
            continue
        if not line.startswith(" "):
            case = line.strip()
            continue
        m = re.match(r"^  (PASS|FAIL)  (.*)$", line)
        if m:
            what, _, detail = m.group(2).partition(": ")
            put(what, m.group(1) == "PASS", detail)
        elif line.startswith("  GAME  "):
            game.append(case)
        elif line.startswith("        "):
            put("note", True, line.strip())
    return checks, game


def compare(last: dict, now: dict, game: list) -> dict:
    """Each check sorted into moved, off, changed and new. Only a case that
    reads the installed game can have moved or changed with the build; the
    others' details (timings, counts of a race) are counted as varying."""
    out: dict = {"moved": [], "off": [], "changed": [], "new": [], "same": 0, "varies": 0}
    reads = set(game)
    for key, c in now.items():
        before = last.get(key)
        if not c["ok"]:
            out["off"].append((key, c["detail"], before["detail"] if before else None))
        elif before is None:
            continue
        elif not before["ok"]:
            out["new"].append((key, c["detail"], before["detail"]))
        elif before["detail"] == c["detail"]:
            out["same"] += 1
        elif key.split(" | ", 1)[0] not in reads:
            out["varies"] += 1
        elif PLACE.search(c["detail"]) or PLACE.search(before["detail"]):
            out["moved"].append((key, c["detail"], before["detail"]))
        else:
            out["changed"].append((key, c["detail"], before["detail"]))
    return out


def item_args(folder: Path, build: str, last: dict | None) -> tuple[list[str], str | None]:
    """Compare with the last successful export, even after a failed extraction or a repeated check."""
    previous = None
    if last:
        candidate = last["build"]
        if candidate != build and (folder / f"items-{candidate}.json.gz").is_file():
            previous = candidate
        elif last.get("item_base") and (folder / f"items-{last['item_base']}.json.gz").is_file():
            previous = last["item_base"]
    args = ["--snapshot", str(folder / f"items-{build}.json.gz"), "--audit", str(folder / f"items-{build}.md")]
    if previous:
        args.extend(["--against", str(folder / f"items-{previous}.json.gz")])
    return args, previous


def run_checks(game: Path, item_options: list[str]) -> dict:
    exe = ROOT / "build" / "gk_tests.exe"
    if not exe.is_file():
        raise SystemExit("no build\\gk_tests.exe: build first (powershell -File build.ps1)")
    env = dict(os.environ, GK_CLIENT_DLL=str(game / "game" / "citadel" / "bin" / "win64" / "client.dll"))
    with tempfile.TemporaryDirectory(prefix="gk-build-watch-") as scratch:
        print("running gk_tests against the installed build...", flush=True)
        t = subprocess.run([str(exe), scratch], capture_output=True, text=True, errors="replace", env=env)
    tools = {}
    for name in TOOLS:
        print(f"running {name}.py --check...", flush=True)
        cmd = [sys.executable, str(ROOT / "tools" / f"{name}.py"), "--check", "--game", str(game)]
        if name == "items":
            cmd.extend(item_options)
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
        lines = [s for s in (r.stdout + r.stderr).splitlines() if s.strip()]
        tools[name] = {"ok": r.returncode == 0, "last": lines[-3:] if lines else []}
    summary = [s for s in t.stdout.splitlines() if "cases," in s]
    checks, game = parse_tests(t.stdout)
    return {"tests": checks, "game_cases": game, "tests_ok": t.returncode == 0,
            "tests_summary": summary[-1] if summary else "gk_tests printed no summary", "tools": tools}


def report(build: dict, last: dict | None, now: dict) -> str:
    lines = [f"# Build {build['build']}", ""]
    when = time.strftime("%Y-%m-%d %H:%M", time.localtime(build["updated"])) if build["updated"] else "unknown"
    lines.append(f"Steam updated it {when}. Compared against build {last['build'] if last else '(none)'}.")
    lines += ["", f"gk_tests: {now['tests_summary']}"]
    if any(s.startswith("Item report:") for s in now["tools"]["items"]["last"]):
        base = now.get("item_base")
        label = f"Item changes since build {base}" if base else "Item catalog"
        lines += ["", f"[{label}](items-{build['build']}.md)", ""]
    for name, r in now["tools"].items():
        lines.append(f"{name}.py --check: {'passed' if r['ok'] else 'FAILED'}" +
                     ("" if r["ok"] else ": " + " / ".join(r["last"])))
    d = compare(last["tests"] if last else {}, now["tests"], now["game_cases"])
    off_tools = [n for n, r in now["tools"].items() if not r["ok"]]
    if not last:
        lines += ["", f"The first run: {len(now['tests'])} checks recorded ({len(now['game_cases'])} cases read "
                  "the installed game), for the next build to be compared with."]
        if d["off"] or off_tools:
            section_rows = [f"- {key}: {detail}" for key, detail, _ in d["off"]]
            lines += ["", f"## Off ({len(d['off'])})"] + (section_rows or ["none"])
            if off_tools:
                lines.append("- the --check of " + ", ".join(off_tools))
        return "\n".join(lines) + "\n"

    def section(title: str, rows: list, show_before: bool) -> None:
        lines.extend(["", f"## {title} ({len(rows)})"])
        if not rows:
            lines.append("none")
        for key, detail, before in rows:
            lines.append(f"- {key}: {detail}" + (f" (was: {before})" if show_before and before else ""))

    section("Off", d["off"], True)
    if off_tools:
        lines.append("- the --check of " + ", ".join(off_tools))
    section("Moved, found again", d["moved"], True)
    section("Changed", d["changed"], True)
    section("Passing again", d["new"], False)
    lines += ["", f"{d['same']} checks the same as before; {d['varies']} that don't read the game differ run to run "
              "(timings, races)."]
    return "\n".join(lines) + "\n"


def check_once(game: Path, force: bool) -> int:
    folder = state_dir()
    folder.mkdir(parents=True, exist_ok=True)
    last_file = folder / "last.json"
    last = json.loads(last_file.read_text(encoding="utf-8")) if last_file.is_file() else None
    build = build_of(game)
    if last and last.get("build") == build["build"] and not force:
        print(f"build {build['build']}: checked already ({folder / ('report-' + build['build'] + '.md')})")
        return 0
    options, base = item_args(folder, build["build"], last)
    now = run_checks(game, options)
    now["item_base"] = base
    text = report(build, last, now)
    out = folder / f"report-{build['build']}.md"
    out.write_text(text, encoding="utf-8")
    last_file.write_text(json.dumps({"build": build["build"], **now}, indent=1), encoding="utf-8")
    print(text)
    print(f"written to {out}")
    off = [r for r in now["tests"].values() if not r["ok"]] or [r for r in now["tools"].values() if not r["ok"]]
    return 1 if off else 0


def selftest() -> int:
    a = ("one\n  PASS  found: decision at +0x59D320\n        decision at +0x59D320\n"
         "  PASS  count: 42\n  PASS  same: yes\n  FAIL  broken: was off\n  GAME  read the installed game\n"
         "two\n  PASS  found: slot 29\n  SKIP  no game\n  GAME  read the installed game\n"
         "three\n  PASS  raced: 3560361 reads\n  PASS  timed: 0x12345678 took 9 s\n")
    b = ("one\n  PASS  found: decision at +0x59E000\n        decision at +0x59E000\n"
         "  PASS  count: 43\n  PASS  same: yes\n  PASS  broken: works\n  GAME  read the installed game\n"
         "two\n  FAIL  found: no slot\n  GAME  read the installed game\n"
         "three\n  PASS  raced: 3583904 reads\n  PASS  timed: 0x12345999 took 8 s\n")
    (last, _), (now, game) = parse_tests(a), parse_tests(b)
    d = compare(last, now, game)
    keys = {k: [r[0] for r in v] for k, v in d.items() if k not in ("same", "varies")}
    want = {"moved": ["one | found#0", "one | note#0"], "off": ["two | found#0"],
            "changed": ["one | count#0"], "new": ["one | broken#0"]}
    ok = keys == want and d["same"] == 1 and d["varies"] == 2 and game == ["one", "two"]
    print("selftest:", "passed" if ok else f"FAILED: {keys}, same {d['same']}, varies {d['varies']}, game {game}")
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game", help="the Deadlock folder (default: from Steam's libraries)")
    ap.add_argument("--force", action="store_true", help="run the checks even if the build is the one checked last")
    ap.add_argument("--watch", type=float, metavar="MINUTES", help="look every MINUTES, run on a new build")
    ap.add_argument("--status", action="store_true", help="the installed build and the last one checked")
    ap.add_argument("--selftest", action="store_true", help="the comparison, on made-up output")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    game = game_arg(a.game)
    if a.status:
        last_file = state_dir() / "last.json"
        last = json.loads(last_file.read_text(encoding="utf-8")) if last_file.is_file() else None
        print(f"installed build {build_of(game)['build']}, last checked {last['build'] if last else 'none'}")
        return 0
    if a.watch:
        while True:
            check_once(game, a.force)
            a.force = False
            time.sleep(max(1.0, a.watch) * 60)
    return check_once(game, a.force)


if __name__ == "__main__":
    sys.exit(main())
