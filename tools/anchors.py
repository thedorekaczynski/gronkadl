"""Every byte pattern the code searches a whole module for (an anchor),
recorded on a good build and found again on a new one by the function it sits
in, when the pattern itself no longer matches.

    python tools/anchors.py --record    # the installed build is good: record each anchor's function
    python tools/anchors.py --check     # each anchor matches the installed build as recorded
    python tools/anchors.py             # heal: each anchor that no longer matches, found again by structure
    python tools/anchors.py --fix       # and rewrite the patterns it is sure of in game/layout.h
    python tools/anchors.py --selftest  # break each anchor on purpose, in a copy, and heal it

What is recorded (tools/anchors.json), per anchor: the function holding its
match (the unwind table's), that function's size, its fingerprint with every
rip-relative displacement and 32-bit branch or call target counted as zero
(the addresses a relink moves), where the match sits in it, its instruction
sequence and the strings it references.

How a broken anchor is found again:
  relinked  a function of the recorded size with the recorded fingerprint:
            the same code at new addresses. The new pattern is the old one,
            its length and wildcards kept, with every relocated byte in it
            made a wildcard; every offset the code takes into the match still
            holds. --fix writes it.
  changed   no such function: the candidates are the functions that reference
            one of the recorded strings (else those of about the same size),
            ranked by how much of the recorded instruction sequence they
            share. --fix writes the new pattern only when one candidate is
            clearly best (90 % alike, 5 points ahead of the next), the
            matched instructions have the same lengths (so offsets into the
            match still hold) and the pattern matches as the code needs.
            Anything less is printed for a person to judge.
Then gk_tests: each resolver still checks the shape around what it finds.

Needs capstone (pip install capstone).
"""
from __future__ import annotations

import argparse
import difflib
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import source2  # noqa: E402
from schema import Image, module_path  # noqa: E402

try:
    from capstone import CS_ARCH_X86, CS_MODE_64, Cs, x86
except ImportError:  # pragma: no cover
    raise SystemExit("anchors.py needs capstone: pip install capstone")

ROOT = source2.ROOT
LAYOUT = ROOT / "game" / "layout.h"
RECORD = ROOT / "tools" / "anchors.json"
CODE_DIRS = ("game", "app", "features")

# Each pattern the code searches a whole module for, the module, and how it
# takes the matches: the first, the only one (more is refused), or all.
ANCHORS = (
    ("kEntitySystemSig", "client.dll", "first"),
    ("kViewRenderSig", "client.dll", "first"),
    ("kCreateMoveSig", "client.dll", "first"),
    ("kSetViewAngles", "client.dll", "unique"),
    ("kGetViewAngles", "client.dll", "unique"),
    ("kChatSendSig", "client.dll", "unique"),
    ("kViewInitSig", "client.dll", "unique"),
    ("kViewRemoveSig", "client.dll", "all"),
    ("kViewEvaluateSig", "client.dll", "unique"),
    ("kTraceSite", "client.dll", "unique"),
    ("kDamageMultiplierSig", "client.dll", "all"),
    ("kTakenReductionSig", "client.dll", "all"),
    ("kEntitySystemSig", "server.dll", "first"),
    ("kRewindWindowSig", "server.dll", "unique"),
    ("kServerClockSig", "server.dll", "unique"),
    ("kMeleeTimeoutSig", "server.dll", "unique"),
    ("kMeleeViewSig", "server.dll", "unique"),
    ("kCastInfoSig", "server.dll", "unique"),
    ("kCastPointSig", "server.dll", "unique"),
    ("kNetHandleEncoderSig", "server.dll", "all"),
)

SURE_RATIO, SURE_MARGIN, POOL = 0.90, 0.05, 6000
UNW_FLAG_CHAININFO = 4


# ---- the code's own patterns -------------------------------------------------------------------

# The literal (group 2) starts right after the '=', so a rewrite replaces the
# whitespace before it too and literal() decides the line breaks.
PATTERN = re.compile(r'inline constexpr const char\*\s+(k\w+)\s*=((?:\s*"[^"]*")+)\s*;')
# A whole-module search: mem::scan, scan_unique, scan_all, or a find_in up to
# the module's end (find_in inside a function already found isn't an anchor).
USE = re.compile(r"mem::scan(?:_unique|_all)?\([^;]*?(?:\bL|\blayout)::(k\w+)"
                 r"|mem::find_in\([^;]*?\.size\b[^;]*?(?:\bL|\blayout)::(k\w+)")


def patterns(text: str) -> dict:
    """Each named pattern in layout.h: its text, and where its literal is."""
    return {m.group(1): ("".join(re.findall(r'"([^"]*)"', m.group(2))), m.span(2)) for m in PATTERN.finditer(text)}


def scanned_names() -> set:
    """Every layout constant the code hands to a module-wide search."""
    names = set()
    for top in CODE_DIRS:
        for p in sorted((ROOT / top).rglob("*.cpp")):
            for m in USE.finditer(p.read_text(encoding="utf-8")):
                name = m.group(1) or m.group(2)
                if not name.endswith("Max"):
                    names.add(name)
    return names


def compile_ida(ida: str) -> tuple[re.Pattern, list]:
    tokens = ida.split()
    body = b"".join(b"." if t.startswith("?") else re.escape(bytes([int(t, 16)])) for t in tokens)
    return re.compile(b"(?=" + body + b")", re.DOTALL), tokens


def ida_of(tokens: list) -> str:
    return " ".join(tokens)


# ---- a module, its functions and their code ----------------------------------------------------

class Module:
    def __init__(self, path: Path):
        self.path = path
        self.img = Image(path)
        self.data = self.img.data
        raw = path.read_bytes()
        pe = struct.unpack_from("<I", raw, 0x3C)[0]
        opt = pe + 24
        va, size = struct.unpack_from("<II", raw, opt + 112 + 3 * 8)
        self.funcs = sorted(struct.unpack_from("<III", self.data, va + i * 12) for i in range(size // 12))
        self.begins = [f[0] for f in self.funcs]
        self.index = {f[0]: i for i, f in enumerate(self.funcs)}
        self.md = Cs(CS_ARCH_X86, CS_MODE_64)
        self.md.detail = True
        self.lite = Cs(CS_ARCH_X86, CS_MODE_64)
        self._sizes: dict | None = None

    def chained(self, unwind: int) -> bool:
        return bool((self.data[unwind & ~1] >> 3) & UNW_FLAG_CHAININFO)

    def function_start(self, rva: int) -> int | None:
        """The function holding rva, through its chained entries to the root (core/mem.cpp)."""
        import bisect
        i = bisect.bisect_right(self.begins, rva) - 1
        if i < 0 or rva >= self.funcs[i][1]:
            return None
        begin, _, unwind = self.funcs[i]
        for _ in range(32):
            info = unwind & ~1
            if not self.chained(unwind):
                return begin
            count = self.data[info + 2]
            begin, _, unwind = struct.unpack_from("<III", self.data, info + 4 + ((count + 1) & ~1) * 2)
        return None

    def function_size(self, begin: int) -> int:
        """Its entry and the chained entries right behind it (core/mem.cpp)."""
        i = self.index.get(begin)
        if i is None:
            return 0
        end = self.funcs[i][1]
        for b, e, u in self.funcs[i + 1:]:
            if b != end or not self.chained(u):
                break
            end = e
        return end - begin

    def sizes(self) -> dict:
        """Each root function's size: {begin: size}."""
        if self._sizes is None:
            self._sizes = {b: self.function_size(b) for b, _, u in self.funcs if not self.chained(u)}
        return self._sizes

    def code(self, begin: int, size: int) -> list:
        """Its instructions, each (offset, length, mnemonic, relocation offset or -1, rip target or -1)."""
        out = []
        for ins in self.md.disasm(bytes(self.data[begin:begin + size]), begin):
            off = ins.address - begin
            rel, target = -1, -1
            op = ins.opcode
            if ins.size >= 5 and (op[0] in (0xE8, 0xE9) or (op[0] == 0x0F and 0x80 <= op[1] <= 0x8F)):
                rel = ins.size - 4
            for o in ins.operands:
                if o.type == x86.X86_OP_MEM and o.mem.base == x86.X86_REG_RIP:
                    rel = ins.disp_offset
                    target = ins.address + ins.size + o.mem.disp
            out.append((off, ins.size, ins.mnemonic, rel if rel >= 0 and off + rel + 4 <= size else -1, target))
        return out

    def mnemonics(self, begin: int, size: int) -> list:
        return [m for _, _, m, _ in self.lite.disasm_lite(bytes(self.data[begin:begin + size]), begin)]

    def masked(self, begin: int, size: int, code: list | None = None) -> str:
        """FNV-1a 64 with every relocated field zeroed (as trace::masked_hash)."""
        code = code if code is not None else self.code(begin, size)
        b = bytearray(self.data[begin:begin + size])
        for off, _, _, rel, _ in code:
            if rel >= 0:
                b[off + rel:off + rel + 4] = b"\0\0\0\0"
        h = 14695981039346656037
        for c in b:
            h = ((h ^ c) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
        return f"{h:016X}"

    def string_at(self, rva: int) -> str | None:
        if not 0 <= rva < len(self.data):
            return None
        end = self.data.find(b"\0", rva, rva + 256)
        s = bytes(self.data[rva:end]) if end > rva else b""
        return s.decode() if len(s) >= 4 and all(32 <= c < 127 for c in s) else None

    def matches(self, rx: re.Pattern) -> list:
        return [m.start() for m in rx.finditer(self.data)]

    def string_users(self, strings: list) -> set:
        """The functions with a rip-relative reference to one of these strings."""
        import numpy as np
        targets = set()
        for s in strings:
            for m in re.finditer(re.escape(s.encode() + b"\0"), self.data):
                if m.start() == 0 or self.data[m.start() - 1] == 0:
                    targets.add(m.start())
        if not targets:
            return set()
        va, size = self.img.sections.get(".text", (0, 0))
        want = np.array(sorted(targets), dtype=np.int64)
        users = set()
        for shift in range(4):
            n = (size - shift) // 4
            disp = np.frombuffer(bytes(self.data[va + shift:va + shift + 4 * n]), dtype="<i4").astype(np.int64)
            at = va + shift + 4 * np.arange(n, dtype=np.int64)
            for pos in at[np.isin(at + 4 + disp, want)]:
                f = self.function_start(int(pos))
                if f is not None:
                    users.add(f)
        return users


# ---- recording a good build --------------------------------------------------------------------

def leaf_size(mod: Module, at: int, length: int) -> int:
    """A match outside every unwind entry is in a leaf function (no frame, no
    entry): its region is the match, to the end of its last instruction."""
    size = 0
    for _, n, _, _ in mod.lite.disasm_lite(bytes(mod.data[at:at + length + 15]), at):
        size += n
        if size >= length:
            return size
    return 0


def body_pattern(mod: Module, begin: int, size: int, code: list) -> str:
    """The region's bytes with each relocated field a wildcard: what finds it
    again after a relink."""
    tokens = [f"{c:02X}" for c in mod.data[begin:begin + size]]
    for off, _, _, rel, _ in code:
        if rel >= 0:
            tokens[off + rel:off + rel + 4] = ["?"] * 4
    return ida_of(tokens)


def site_of(mod: Module, at: int, length: int, light: bool = False) -> dict | None:
    begin = mod.function_start(at)
    if begin is None:
        size = leaf_size(mod, at, length)
        if not size:
            return None
        code = mod.code(at, size)
        body = body_pattern(mod, at, size, code)
        return {"function": f"0x{at:X}", "leaf": True, "size": size, "masked": mod.masked(at, size, code),
                "body": body, "twins": len(mod.matches(compile_ida(body)[0])), "offset": 0,
                "insns": [0, len(code)], "lengths": [c[1] for c in code], "mnemonics": " ".join(c[2] for c in code),
                "strings": []}
    size = mod.function_size(begin)
    if light:
        return {"function": f"0x{begin:X}", "size": size, "masked": mod.masked(begin, size), "offset": at - begin}
    code = mod.code(begin, size)
    first = next((i for i, c in enumerate(code) if c[0] <= at - begin < c[0] + c[1]), None)
    if first is None or code[first][0] != at - begin:
        return None
    last = first
    while last + 1 < len(code) and code[last + 1][0] < at - begin + length:
        last += 1
    strings = sorted({s for c in code if c[4] >= 0 for s in [mod.string_at(c[4])] if s})
    masked = mod.masked(begin, size, code)
    return {"function": f"0x{begin:X}", "size": size, "masked": masked, "twins": len(relinked(mod, size, masked)),
            "offset": at - begin, "insns": [first, last + 1], "lengths": [c[1] for c in code[first:last + 1]],
            "mnemonics": " ".join(c[2] for c in code), "strings": strings[:12]}


def build_id(game: Path) -> str:
    manifest = game.parent.parent / f"appmanifest_{source2.APP_ID}.acf"
    m = re.search(r'"buildid"\s+"(\d+)"', manifest.read_text(encoding="utf-8-sig", errors="replace")) \
        if manifest.is_file() else None
    return m.group(1) if m else "unknown"


def taken(how: str, hits: list) -> list:
    if how == "first":
        return hits[:1]
    if how == "unique":
        return hits if len(hits) == 1 else []
    return hits


def record(game: Path) -> int:
    pats = patterns(LAYOUT.read_text(encoding="utf-8"))
    mods: dict = {}
    out, bad = [], 0
    for name, module, how in ANCHORS:
        mod = mods.setdefault(module, Module(module_path(game, module)))
        ida = pats[name][0]
        rx, tokens = compile_ida(ida)
        hits = mod.matches(rx)
        use = taken(how, hits)
        sites = [site_of(mod, at, len(tokens), light=how == "all") for at in use]
        if not use or None in sites:
            print(f"FAIL {name} in {module}: {len(hits)} matches, {'no function' if use else 'not as the code takes it'}")
            bad += 1
            continue
        out.append({"name": name, "module": module, "how": how, "pattern": ida, "matches": len(hits), "sites": sites})
        print(f"     {name} in {module}: {len(hits)} match{'es' if len(hits) != 1 else ''}, "
              + ", ".join(f"{s['function']}+0x{s['offset']:X}" for s in sites))
    if bad:
        print(f"{bad} anchors don't match: not a good build to record")
        return 1
    RECORD.write_text(json.dumps({"build": build_id(game), "anchors": out}, indent=1) + "\n", encoding="utf-8")
    print(f"recorded {len(out)} anchors of build {build_id(game)} in {RECORD.relative_to(ROOT)}")
    return 0


# ---- checking and healing ----------------------------------------------------------------------

def load_record() -> dict:
    if not RECORD.is_file():
        raise SystemExit(f"no {RECORD.relative_to(ROOT)}: run --record on a good build")
    return json.loads(RECORD.read_text(encoding="utf-8"))


def holds(mod: Module, a: dict, ida: str) -> tuple[bool, str]:
    """Whether the pattern still finds the recorded code, as the code takes it."""
    rx, tokens = compile_ida(ida)
    hits = mod.matches(rx)
    use = taken(a["how"], hits)
    if not use:
        return False, f"{len(hits)} matches"
    if a["how"] == "all" and len(use) != len(a["sites"]):
        return False, f"{len(use)} matches, {len(a['sites'])} recorded"
    for at, s in zip(use, a["sites"]):
        if s.get("leaf"):
            begin, size = at, s["size"]
        else:
            begin = mod.function_start(at)
            size = mod.function_size(begin) if begin is not None else 0
        if begin is None or at - begin != s["offset"] or size != s["size"] or mod.masked(begin, size) != s["masked"]:
            return False, f"matches at 0x{at:X}, not in the recorded function"
    return True, f"{len(hits)} match{'es' if len(hits) != 1 else ''}"


def relinked(mod: Module, size: int, masked: str) -> list:
    """The functions of this size with this fingerprint."""
    return [b for b, n in mod.sizes().items() if n == size and mod.masked(b, n) == masked]


def heal_pattern(old: list, mod: Module, begin: int, at: int, code: list, keep_wild: bool) -> list:
    """The pattern at `at`: the old one's wildcards kept, every other byte the
    new code's, and each relocated field in it a wildcard."""
    out = []
    for i, t in enumerate(old):
        out.append("?" if (keep_wild and t.startswith("?")) else f"{mod.data[at + i]:02X}")
    for off, _, _, rel, _ in code:
        for k in range(4):
            p = begin + off + rel + k - at if rel >= 0 else -1
            if 0 <= p < len(out):
                out[p] = "?"
    return out


def fuzzy(mod: Module, s: dict) -> list:
    """Candidates for a changed function: (ratio, begin), best first."""
    want = s["mnemonics"].split()
    pool = mod.string_users(s["strings"]) if s["strings"] else set()
    if not pool:
        sizes = mod.sizes()
        near = sorted((abs(n - s["size"]), b) for b, n in sizes.items() if 0.8 * s["size"] <= n <= 1.25 * s["size"])
        pool = {b for _, b in near[:POOL]}
    sm = difflib.SequenceMatcher(None, autojunk=False)
    sm.set_seq2(want)
    scored = []
    for b in pool:
        n = mod.function_size(b)
        if not n:
            continue
        sm.set_seq1(mod.mnemonics(b, n))
        if sm.real_quick_ratio() < 0.6 or sm.quick_ratio() < 0.6:
            continue
        scored.append((sm.ratio(), b))
    return sorted(scored, reverse=True)[:5]


def align(mod: Module, s: dict, begin: int) -> tuple[int, list, list] | None:
    """Where the recorded match's instructions are in a changed function: its
    rva, the function's code, and those instructions' lengths now. None when
    they aren't all there, in order."""
    code = mod.code(begin, mod.function_size(begin))
    first, end = s["insns"]
    sm = difflib.SequenceMatcher(None, s["mnemonics"].split(), [c[2] for c in code], autojunk=False)
    mapping = {i + k: j + k for i, j, n in sm.get_matching_blocks() for k in range(n)}
    js = [mapping.get(i) for i in range(first, end)]
    if None in js or js != list(range(js[0], js[0] + len(js))):
        return None
    return begin + code[js[0]][0], code, [code[j][1] for j in js]


def heal_one(mod: Module, a: dict, ida: str) -> dict:
    """One anchor that doesn't hold: what it can be found again as."""
    old = ida.split()
    if a["how"] == "all":
        return {"sure": False, "why": "a pattern taken for all its matches is healed by hand"}
    s = a["sites"][0]
    if s.get("leaf"):
        hits = mod.matches(compile_ida(s["body"])[0])
        if s["twins"] == 1 and len(hits) == 1:
            code = mod.code(hits[0], s["size"])
            tokens = heal_pattern(old, mod, hits[0], hits[0], code, keep_wild=True)
            return {"sure": True, "how": "relinked", "at": hits[0], "pattern": ida_of(tokens)}
        return {"sure": False, "why": f"a leaf function (no unwind entry), {len(hits)} copies of its recorded "
                                      "code: changed code in one is healed by hand"}
    same = relinked(mod, s["size"], s["masked"])
    if s.get("twins", 1) == 1 and len(same) == 1:
        begin = same[0]
        code = mod.code(begin, s["size"])
        tokens = heal_pattern(old, mod, begin, begin + s["offset"], code, keep_wild=True)
        return {"sure": True, "how": "relinked", "at": begin + s["offset"], "pattern": ida_of(tokens)}
    if same:
        return {"sure": False, "why": f"{len(same)} functions with the recorded fingerprint "
                                      f"({s.get('twins', 1)} on the recorded build)"}
    ranked = fuzzy(mod, s)
    if not ranked:
        return {"sure": False, "why": "no function like the recorded one"}
    best, begin = ranked[0]
    second = ranked[1][0] if len(ranked) > 1 else 0.0
    names = ", ".join(f"0x{b:X} {r:.0%}" for r, b in ranked[:3])
    found = align(mod, s, begin)
    if not found:
        return {"sure": False, "why": "the match's instructions aren't in the closest function", "candidates": names}
    at, code, lengths = found
    # The matched instructions at their old lengths: every offset the code
    # takes into the match still lands on the same instruction.
    same_len = lengths == s["lengths"]
    clear = best >= SURE_RATIO and best - second >= SURE_MARGIN
    out = {"sure": clear and same_len, "how": f"changed, {best:.0%} alike (next {second:.0%})", "at": at,
           "pattern": ida_of(heal_pattern(old, mod, begin, at, code, keep_wild=True)), "candidates": names}
    if not out["sure"]:
        out["why"] = "not clearly the one" if not clear else "its instructions changed length"
    return out


def verify(mods: dict, rec: dict, name: str, pattern: str, module: str, at: int) -> tuple[bool, str]:
    """A new pattern must find the healed site in its module, as the code
    takes it, and still find the recorded code in every other module that
    searches for it."""
    for a in rec["anchors"]:
        if a["name"] != name:
            continue
        mod = mods[a["module"]]
        if a["module"] == module:
            rx, _ = compile_ida(pattern)
            use = taken(a["how"], mod.matches(rx))
            if use[:1] != [at]:
                return False, f"in {module} it doesn't find 0x{at:X} as the code takes it"
        elif not holds(mod, a, pattern)[0]:
            return False, f"in {a['module']} it no longer finds the recorded code"
    return True, ""


def run(game: Path, fix: bool, check_only: bool, module_override: dict | None = None,
        layout_text: str | None = None, quiet: bool = False) -> tuple[int, dict]:
    rec = load_record()
    text = layout_text if layout_text is not None else LAYOUT.read_text(encoding="utf-8")
    pats = patterns(text)
    mods = module_override or {}
    healed: dict = {}
    broken = 0
    say = (lambda *a: None) if quiet else print
    for a in rec["anchors"]:
        if mods.get(a["module"]) is None:
            mods[a["module"]] = Module(module_path(game, a["module"]))
        mod = mods[a["module"]]
        ida = pats.get(a["name"], ("", None))[0]
        if not ida:
            say(f"FAIL {a['name']}: not in game/layout.h")
            broken += 1
            continue
        ok, how = holds(mod, a, ida)
        if ok:
            say(f"PASS {a['name']} in {a['module']}: {how}, as recorded")
            continue
        broken += 1
        if check_only:
            say(f"FAIL {a['name']} in {a['module']}: {how}")
            continue
        h = heal_one(mod, a, ida)
        h["module"] = a["module"]
        h["why_broken"] = how
        if h.get("pattern"):
            good, why = verify(mods, rec, a["name"], h["pattern"], a["module"], h["at"])
            if not good:
                h["sure"], h["why"] = False, f"the new pattern doesn't hold: {why}"
        healed[(a["name"], a["module"])] = h
        verdict = "HEAL" if h["sure"] else "OPEN"
        say(f"{verdict} {a['name']} in {a['module']}: {how}; " + (
            f"{h['how']} at 0x{h['at']:X}: {h['pattern']}" if h.get("pattern") else "") +
            (f" ({h['why']})" if not h["sure"] else "") + (f"; candidates {h['candidates']}" if h.get("candidates") else ""))
    out = text
    if fix:
        for (name, _), h in healed.items():
            # The same pattern found again where it was: only the function
            # around it changed, which --record takes, not layout.h.
            if h["sure"] and h["pattern"].split() != pats[name][0].split():
                m = next(m for m in PATTERN.finditer(out) if m.group(1) == name)
                out = out[:m.start(2)] + literal(h["pattern"]) + out[m.end(2):]
    return broken, healed, out


def literal(ida: str) -> str:
    """A pattern as layout.h writes it: one string, or pieces of 24 bytes on
    their own lines."""
    tokens = ida.split()
    if len(tokens) <= 24:
        return f' "{ida}"'
    pieces = [" ".join(tokens[i:i + 24]) for i in range(0, len(tokens), 24)]
    return "".join(f'\n    "{p}{" " if i < len(pieces) - 1 else ""}"' for i, p in enumerate(pieces))


# ---- selftest -----------------------------------------------------------------------------------

def selftest(game: Path) -> int:
    """On the installed build: each anchor's pattern broken (it must be found
    again where it was, as relinked), then each anchor's code changed in a
    copy (a register swapped in its match: found again where it was, or left
    open; never somewhere else)."""
    rec = load_record()
    text = LAYOUT.read_text(encoding="utf-8")
    pats = patterns(text)
    mods = {m: Module(module_path(game, m)) for m in {a["module"] for a in rec["anchors"]}}
    fails = 0
    for a in rec["anchors"]:
        if a["how"] == "all":
            continue
        mod, s = mods[a["module"]], a["sites"][0]
        site = int(s["function"], 16) + s["offset"]
        old = pats[a["name"]][0].split()
        # 1. The pattern broken, the code the same: relinked, at the same place.
        k = next(i for i, t in enumerate(old) if not t.startswith("?"))
        broken = old.copy()
        broken[k] = f"{int(old[k], 16) ^ 0xFF:02X}"
        h = heal_one(mod, a, ida_of(broken))
        ok = h.get("sure") and h.get("at") == site and h.get("how") == "relinked" and holds(mod, a, h["pattern"])[0]
        print(f"{'PASS' if ok else 'FAIL'} {a['name']} in {a['module']}: a broken pattern is found again as relinked"
              + ("" if ok else f": {h}"))
        fails += not ok
        # 2. The code changed in a copy: a ModRM register field flipped inside the match.
        begin = int(s["function"], 16)
        code = mod.code(begin, s["size"])
        first, end = s["insns"]
        target = None
        for off, n, mnem, rel, _ in code[first:end]:
            raw = mod.data[begin + off:begin + off + n]
            for j in range(n - 1, 0, -1):
                pos = begin + off + j
                if 0 <= pos - site < len(old) and not old[pos - site].startswith("?") and rel < 0 and mnem.startswith("mov") \
                        and 0x88 <= raw[j - 1] <= 0x8B and (raw[j] >> 6) == 3:
                    target = pos
                    break
            if target:
                break
        if target is None:
            print(f"     {a['name']} in {a['module']}: no register-to-register mov in the match to change")
            continue
        copy = Module.__new__(Module)
        copy.__dict__.update(mod.__dict__)
        copy.data = bytearray(mod.data)
        copy.data[target] ^= 0x09   # both register fields: another register, the same length
        copy._sizes = mod._sizes
        h = heal_one(copy, a, pats[a["name"]][0])
        wrong = h.get("sure") and (h.get("at") != site
                                   or taken(a["how"], copy.matches(compile_ida(h["pattern"])[0]))[:1] != [site])
        print(f"{'FAIL' if wrong else 'PASS'} {a['name']} in {a['module']}: changed code is "
              + ("found again where it was, its new pattern matching there" if h.get("sure")
                 else f"left open ({h.get('why')})")
              + (f", but not at 0x{site:X}: {h}" if wrong else ""))
        fails += bool(wrong)
    # 3. --fix: the trace site's pattern broken in a copy of layout.h comes
    # back as the relinked pattern, every other line unchanged.
    a = next(x for x in rec["anchors"] if x["name"] == "kTraceSite")
    m = next(m for m in PATTERN.finditer(text) if m.group(1) == "kTraceSite")
    tokens = pats["kTraceSite"][0].split()
    tokens[0] = f"{int(tokens[0], 16) ^ 0xFF:02X}"
    broken_text = text[:m.start(2)] + literal(ida_of(tokens)) + text[m.end(2):]
    n, healed, out = run(game, True, False, module_override=mods, layout_text=broken_text, quiet=True)
    fixed = patterns(out).get("kTraceSite", ("",))[0]
    rest_same = {k: v[0] for k, v in patterns(out).items() if k != "kTraceSite"} == \
        {k: v[0] for k, v in pats.items() if k != "kTraceSite"}
    ok = n == 1 and fixed and holds(mods[a["module"]], a, fixed)[0] and rest_same
    print(f"{'PASS' if ok else 'FAIL'} --fix: a broken kTraceSite is rewritten to a pattern that holds, "
          f"nothing else in layout.h changed" + ("" if ok else f": {n} broken, {healed}"))
    fails += not ok
    print("selftest:", "passed" if not fails else f"{fails} FAILED")
    return 1 if fails else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game", help="the Deadlock folder (default: from Steam's libraries)")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--record", action="store_true", help="record each anchor from the installed (good) build")
    g.add_argument("--check", action="store_true", help="each anchor matches the installed build as recorded")
    g.add_argument("--fix", action="store_true", help="heal, and rewrite the patterns it is sure of")
    g.add_argument("--selftest", action="store_true", help="break each anchor on purpose and heal it")
    a = ap.parse_args()
    game = source2.game_arg(a.game)
    named = {n for n, _, _ in ANCHORS}
    code = scanned_names()
    if code != named:
        print("the anchor table and the code disagree:",
              ", ".join(f"{n} searched but not listed" for n in sorted(code - named)) or "",
              ", ".join(f"{n} listed but not searched" for n in sorted(named - code)) or "")
        return 1
    if a.record:
        return record(game)
    if a.selftest:
        return selftest(game)
    rec = load_record()
    if a.check and {(x["name"], x["module"], x["how"]) for x in rec["anchors"]} != set(ANCHORS):
        print("tools/anchors.json doesn't list the anchors in this file: run --record")
        return 1
    broken, healed, out = run(game, a.fix, a.check)
    if a.fix and out != LAYOUT.read_text(encoding="utf-8"):
        LAYOUT.write_text(out, encoding="utf-8")
        print("game/layout.h rewritten: build, then run gk_tests (each resolver checks the shape around its match)")
    if a.check:
        print(f"{'PASS' if not broken else 'FAIL'} anchors: {len(rec['anchors'])} recorded, "
              f"{len(rec['anchors']) - broken} as recorded in the installed build"
              + (f" (recorded on build {rec['build']})" if rec["build"] != build_id(game) else ""))
        return 1 if broken else 0
    if not broken:
        print("every anchor holds: nothing to heal")
    sure = sum(1 for h in healed.values() if h["sure"])
    if broken:
        print(f"{broken} broken: {sure} found again for sure, {broken - sure} left for a person")
    return 0 if broken == sure else 1


if __name__ == "__main__":
    sys.exit(main())
