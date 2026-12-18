"""Checks that nothing internal is public: every tracked file, and every
commit message and identity on HEAD.

    python tools/check_public.py            # the tree and HEAD's commits
    python tools/check_public.py --tree     # the tree only
    python tools/check_public.py --message <file>   # one commit message

Everything tracked and every commit message is public. None of it names a
machine, a user, a private address, a home path or an internal tool, states
session or version history, carries AI attribution or an em dash, or uses a
personal email; subjects read "[area] What changed". Names that must
never appear (people, machines, other projects) are regexes in
tools/public_deny.txt, one a line, which git ignores. Extend the patterns,
never loosen them. Exits 1 when anything is found.
"""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DENY_FILE = ROOT / "tools" / "public_deny.txt"

# Third-party code and licences stay verbatim.
VENDORED = ("third_party/", "assets/fonts/")

# The files that state the attribution rule itself.
RULE_FILES = {".githooks/commit-msg", "tools/check_public.py"}

ATTRIBUTION = re.compile(
    r"claude-session:|claude\.ai/code|co-authored-by:.*(claude|anthropic)|generated with \[?claude|\U0001F916 generated",
    re.I)
EM_DASH = chr(0x2014)
HOME_PATH = re.compile(r"\b[A-Za-z]:[\\/]{1,2}Users[\\/]{1,2}[^\\/\s\"'<>%]+|(?<![\w.])/(home|Users)/[a-z][\w.-]*/", re.I)
OCTET = r"(25[0-5]|2[0-4]\d|1?\d?\d)"
PRIVATE_IP = re.compile(
    rf"(?<![\d.])(10\.{OCTET}\.{OCTET}\.{OCTET}|192\.168\.{OCTET}\.{OCTET}|172\.(1[6-9]|2\d|3[01])\.{OCTET}\.{OCTET})(?![\d.])")
EMAIL = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+")
EMAIL_OK = re.compile(r"@(users\.noreply\.github\.com|example\.(com|org|net))$", re.I)
STEAM64 = re.compile(r"(?<!\d)7656119\d{10}(?!\d)")
STEAM64_FIRST_REAL = 0x0110000100000000  # account 0 of an individual in universe 1: no real account is below it
HISTORY = re.compile(r"\bported from\b|\bprevious (version|implementation)\b|\bold implementation\b", re.I)
BUILD_PRODUCT = re.compile(r"\.(pdb|map|dll|exe|lib|obj|ilk|exp)$", re.I)
# "[area] What changed" or "[area, area] What changed": lowercase areas, then
# a sentence that starts with a capital or digit and has no closing period.
SUBJECT = re.compile(r"^\[[a-z][a-z0-9-]*(, [a-z][a-z0-9-]*)*\] [A-Z0-9].*[^.\s]$")
SUBJECT_MAX = 80
# This commit and its ancestors use an earlier subject format and are exempt
# from SUBJECT. Every rule other than the subject still applies to them.
SUBJECT_FROM = "50670d805f57f2e41ab282538f98543dcc66fd11"
IDENTITY_OK = re.compile(r"@users\.noreply\.github\.com$", re.I)
# Merged on GitHub's site: GitHub itself is the committer. Only these exact
# commits may carry its address, and only as committer.
GITHUB_MERGES = {"aa1e99191a7de80f65042e906e921c1a1758dd3d"}
GITHUB_COMMITTER = "noreply" + "@" + "github.com"   # split so the tree check reads no address


def deny_patterns():
    if not DENY_FILE.exists():
        return []
    out = []
    for line in DENY_FILE.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            out.append(re.compile(line, re.I))
    return out


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True, encoding="utf-8",
                          errors="replace", check=True).stdout


def check_text(where, text, deny, rule_file=False, history=True):
    """Problems in one text, as 'where:line: what' strings."""
    found = []
    for n, line in enumerate(text.splitlines(), 1):
        def add(what):
            found.append(f"{where}:{n}: {what}: {line.strip()[:120]}")
        if EM_DASH in line:
            add("em dash")
        if not rule_file and ATTRIBUTION.search(line):
            add("AI attribution")
        if HOME_PATH.search(line):
            add("home path")
        if PRIVATE_IP.search(line):
            add("private address")
        for m in EMAIL.finditer(line):
            if not EMAIL_OK.search(m.group(0)):
                add(f"email {m.group(0)}")
        for m in STEAM64.finditer(line):
            if int(m.group(0)) >= STEAM64_FIRST_REAL:
                add(f"a real-looking Steam id {m.group(0)}")
        if history and not rule_file and HISTORY.search(line):
            add("version history")
        for p in deny:
            if p.search(line):
                add(f"internal name /{p.pattern}/")
    return found


def check_tree(deny):
    found = []
    for path in git("ls-files", "-z").split("\0"):
        if not path:
            continue
        if BUILD_PRODUCT.search(path):
            found.append(f"{path}: a build product is tracked")
            continue
        if path.startswith(VENDORED):
            continue
        data = (ROOT / path).read_bytes() if (ROOT / path).exists() else b""
        if b"\0" in data[:8192]:
            continue  # binary
        text = data.decode("utf-8", errors="replace")
        found += check_text(path, text, deny, rule_file=path in RULE_FILES)
    return found


def check_subject(where, subject):
    if not SUBJECT.match(subject):
        return [f"{where}: the subject is not \"[area] What changed\": {subject[:90]}"]
    if len(subject) > SUBJECT_MAX:
        return [f"{where}: the subject is over {SUBJECT_MAX} characters: {subject[:90]}"]
    return []


def check_message(where, message, deny, subject=True):
    found = check_text(where, message, deny)
    if subject:
        found += check_subject(where, message.strip().splitlines()[0] if message.strip() else "")
    return found


def exempt_subjects():
    try:
        return set(git("rev-list", SUBJECT_FROM).split())
    except Exception:
        return set()


def check_commits(deny):
    found = []
    exempt = exempt_subjects()
    log = git("log", "-z", "--format=%H%x1f%an%x1f%ae%x1f%cn%x1f%ce%x1f%B")
    for entry in log.split("\0"):
        if not entry.strip():
            continue
        sha, an, ae, cn, ce, body = entry.lstrip("\n").split("\x1f", 5)
        where = f"commit {sha[:8]}"
        for role, email in (("author", ae), ("committer", ce)):
            if role == "committer" and sha in GITHUB_MERGES and email == GITHUB_COMMITTER:
                continue
            if not IDENTITY_OK.search(email):
                found.append(f"{where}: the {role} email is not the GitHub noreply address: {email}")
        found += check_message(where, body, deny, subject=sha not in exempt)
    return found


def main():
    deny = deny_patterns()
    args = sys.argv[1:]
    if args[:1] == ["--message"]:
        found = check_message(args[1], pathlib.Path(args[1]).read_text(encoding="utf-8"), deny)
    else:
        found = check_tree(deny)
        if "--tree" not in args:
            found += check_commits(deny)
    for f in found:
        print(f)
    if not DENY_FILE.exists():
        print("note: tools/public_deny.txt is missing, so no internal names were checked")
    print(f"check_public: {len(found)} found" if found else "check_public: clean")
    return 1 if found else 0


sys.exit(main())
