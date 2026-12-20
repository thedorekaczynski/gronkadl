"""The loader's folder: the loader, and each build in its own folder with a
manifest the loader checks it against.

    python tools/package.py <folder> [--version 0.9.4] [--game-build 27334807] [--change "Release note"]
    python tools/package.py <folder> --check

Takes build\\gk_loader.exe and build\\gronkadl.dll (run build.ps1 first) and
writes:

    <folder>\\gk_loader.exe
    <folder>\\builds\\<version>\\gronkadl.dll
    <folder>\\builds\\<version>\\build.json   version, commit, branch, built,
                                             sha256, game_build, changes
    <folder>\\current.ini                     the build the loader selects

`changes` are the commit subjects since the newest build already in the
folder (at most 20). Repeat --change to supply the exact notes for a build
that includes uncommitted work. `game_build` is Steam's build id of the installed game
unless given. The version defaults to the short commit. A version already in
the folder is refused, so a published build never changes under its name.
Debug symbols are left out.

--check reads the folder back: every build's DLL against its manifest's
SHA-256, and current.ini against the build it names. Exit code 1 on any
mismatch.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
APPID = "1422450"
FORMAT = "gronkadl-loader-build-v1"
MAX_CHANGES = 20


def git(*args):
    r = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    return r.stdout.strip() if r.returncode == 0 else ""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def is_x64_dll(path):
    head = Path(path).read_bytes()[:4096]
    if len(head) < 64 or head[:2] != b"MZ":
        return False
    pe = int.from_bytes(head[0x3C:0x40], "little")
    if pe + 26 > len(head) or head[pe:pe + 4] != b"PE\0\0":
        return False
    machine = int.from_bytes(head[pe + 4:pe + 6], "little")
    chars = int.from_bytes(head[pe + 22:pe + 24], "little")
    return machine == 0x8664 and bool(chars & 0x2000)


def installed_game_build():
    """Steam's build id of the installed game, from its app manifest; '' when not found."""
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as k:
            steam = Path(winreg.QueryValueEx(k, "SteamPath")[0])
    except OSError:
        return ""
    libraries = [steam]
    vdf = steam / "steamapps" / "libraryfolders.vdf"
    if vdf.exists():
        for m in re.finditer(r'"path"\s+"([^"]+)"', vdf.read_text(encoding="utf-8", errors="replace")):
            libraries.append(Path(m.group(1).replace("\\\\", "\\")))
    for lib in libraries:
        acf = lib / "steamapps" / f"appmanifest_{APPID}.acf"
        if acf.exists():
            m = re.search(r'"buildid"\s+"(\d+)"', acf.read_text(encoding="utf-8", errors="replace"))
            if m:
                return m.group(1)
    return ""


def builds_in(folder):
    """(manifest, its folder) for every build in the folder, newest first."""
    out = []
    for d in (folder / "builds").glob("*"):
        j = d / "build.json"
        if d.is_dir() and j.exists():
            try:
                out.append((json.loads(j.read_text(encoding="utf-8")), d))
            except ValueError:
                pass
    return sorted(out, key=lambda m: m[0].get("built", ""), reverse=True)


def write(path, text):
    """Written whole or not at all."""
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(text, encoding="utf-8", newline="\n")
    os.replace(tmp, path)


def package(folder, version, game_build, notes=None):
    loader, dll = BUILD / "gk_loader.exe", BUILD / "gronkadl.dll"
    for f in (loader, dll):
        if not f.exists():
            sys.exit(f"{f.name} isn't built: run build.ps1 first")
    if not is_x64_dll(dll):
        sys.exit("gronkadl.dll isn't a 64-bit DLL")

    commit = git("rev-parse", "--short=7", "HEAD")
    if git("status", "--porcelain", "--untracked-files=no"):
        commit += "-dirty"
    version = version or commit.split("-")[0]
    if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._-]{0,40}", version):
        sys.exit(f"'{version}' can't name a build folder")
    target = folder / "builds" / version
    if target.exists():
        sys.exit(f"{version} is already in {folder}: a published build doesn't change under its name")

    # What changed since the newest build already here.
    earlier = builds_in(folder)
    since = next((m.get("commit", "").split("-")[0] for m, _ in earlier if m.get("commit")), "")
    rng = f"{since}..HEAD" if since and git("cat-file", "-t", since) == "commit" else "HEAD"
    changes = [s for s in git("log", f"--max-count={MAX_CHANGES}", "--format=%s", rng).splitlines() if s]
    # The subjects, as a changelog line each: without their conventional prefix.
    changes = [re.sub(r"^[a-z]+(\([^)]*\))?!?:\s*", "", s) for s in changes]
    changes = [s[:1].upper() + s[1:] for s in changes]
    if notes is not None:
        if not 1 <= len(notes) <= MAX_CHANGES or any(not n.strip() or len(n.splitlines()) != 1 for n in notes):
            sys.exit(f"Provide 1 to {MAX_CHANGES} nonempty, single-line release notes")
        changes = [n.strip() for n in notes]

    digest = sha256(dll)
    target.mkdir(parents=True)
    shutil.copy2(dll, target / "gronkadl.dll")
    if sha256(target / "gronkadl.dll") != digest:
        shutil.rmtree(target)
        sys.exit("the copied DLL doesn't match the build")
    manifest = {
        "format": FORMAT,
        "version": version,
        "commit": commit,
        "branch": git("rev-parse", "--abbrev-ref", "HEAD"),
        "built": datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d-%H%M%S"),
        "sha256": digest,
        "game_build": game_build if game_build is not None else installed_game_build(),
        "changes": changes,
    }
    write(target / "build.json", json.dumps(manifest, indent=2) + "\n")
    # A running loader locks its own file: copy it only when it changed.
    if not (folder / "gk_loader.exe").exists() or sha256(folder / "gk_loader.exe") != sha256(loader):
        shutil.copy2(loader, folder / "gk_loader.exe")
    write(folder / "current.ini", f"[build]\npayload=builds\\{version}\\gronkadl.dll\nsha256={digest}\n")
    print(f"{folder}: build {version} ({digest[:12]}), {len(changes)} change{'s' if len(changes) != 1 else ''}")


def check(folder):
    bad = 0

    def say(ok, what):
        nonlocal bad
        print(("PASS  " if ok else "FAIL  ") + what)
        bad += not ok

    say((folder / "gk_loader.exe").exists(), "the loader is there")
    found = builds_in(folder)
    say(bool(found), "at least one build")
    for m, d in found:
        dlls = list(d.glob("*.dll"))
        name = d.name
        say(len(dlls) == 1, f"{name}: one DLL")
        say(m.get("format") == FORMAT, f"{name}: the manifest's format")
        say(m.get("version") == name, f"{name}: the manifest names its folder")
        if dlls:
            say(sha256(dlls[0]) == m.get("sha256"), f"{name}: the DLL matches its SHA-256")
            say(is_x64_dll(dlls[0]), f"{name}: a 64-bit DLL")
        say(not list(d.glob("*.pdb")), f"{name}: no debug symbols")
    cur = folder / "current.ini"
    if cur.exists():
        text = cur.read_text(encoding="utf-8")
        payload = re.search(r"^payload=(.+)$", text, re.M)
        digest = re.search(r"^sha256=([0-9a-f]{64})$", text, re.M)
        path = folder / payload.group(1).strip() if payload else None
        say(bool(path and path.exists()), "current.ini names a build that is there")
        say(bool(path and digest and path.exists() and sha256(path) == digest.group(1)), "current.ini's SHA-256 matches it")
    else:
        say(False, "current.ini is there")
    print(f"{'ALL PASSED' if not bad else 'FAILED'}: {bad} failure{'s' if bad != 1 else ''}")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description="The loader's folder.")
    ap.add_argument("folder", type=Path)
    ap.add_argument("--version")
    ap.add_argument("--game-build")
    ap.add_argument("--change", action="append", help="release note, repeat to replace the commit list")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    a.folder.mkdir(parents=True, exist_ok=True)
    if a.check:
        return check(a.folder)
    package(a.folder, a.version, a.game_build, a.change)
    return check(a.folder)


if __name__ == "__main__":
    sys.exit(main())
