"""The game's schema (classes, fields, offsets), read from the installed
client.dll on disk: no process, nothing injected.

    python tools/schema.py C_CitadelPlayerPawn             # a class, bases included
    python tools/schema.py PlayerDataGlobal_t m_nHeroID    # some of its fields
    python tools/schema.py --grep ObserverTarget           # fields whose name matches
    python tools/schema.py --check                         # every Offset/Size in the code
    python tools/schema.py --fix                           # rewrite the numbers that moved

The DLL keeps a record for every class its schema registers, in .data:

    +0x08  name             char*
    +0x20  size             u32
    +0x24  field count      u16
    +0x29  base count       u8
    +0x2A  0xFFFFFFFF       until the schema system registers it at runtime
    +0x30  fields           {name char*, ..., +0x10 offset u32} x count, 0x20 each
    +0x38  bases            {offset u32, ..., +0x08 record*} x count, 0x10 each

The code resolves every field by name at runtime (game/schema.h); the
numbers compiled in are where it starts. --check compares them with the
installed client: "moved" means the runtime will find the field elsewhere
(the log says so), "missing" means it was renamed or removed and the part
that reads it stays off. Run it after a game update; --fix brings the
numbers up to date.
"""
import argparse
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import source2  # noqa: E402

SOURCES = ("game", "features", "app", "platform")
DECL = re.compile(r'\b(Offset|Size)\s+\w+\{"(\w+)",\s*(?:"(\w+)",\s*)?(0x[0-9A-Fa-f]+|\d+)(?:,\s*"([\w.]+)")?\}')


class Image:
    """A DLL mapped the way the loader would, without loading it."""

    def __init__(self, path: Path):
        raw = path.read_bytes()
        pe = struct.unpack_from("<I", raw, 0x3C)[0]
        nsec, opt_size = struct.unpack_from("<H", raw, pe + 6)[0], struct.unpack_from("<H", raw, pe + 20)[0]
        opt = pe + 24
        self.base = struct.unpack_from("<Q", raw, opt + 24)[0]
        self.data = bytearray(struct.unpack_from("<I", raw, opt + 56)[0])
        self.sections = {}
        for i in range(nsec):
            o = opt + opt_size + 40 * i
            name = raw[o:o + 8].rstrip(b"\0").decode()
            vsize, va, rsize, rawptr = struct.unpack_from("<IIII", raw, o + 8)
            n = min(rsize, vsize) if vsize else rsize
            self.data[va:va + n] = raw[rawptr:rawptr + n]
            self.sections[name] = (va, max(vsize, rsize))

    def ptr(self, at: int) -> int:
        """The RVA a stored pointer points at; -1 for anything outside the image."""
        if not 0 <= at <= len(self.data) - 8:
            return -1
        v = struct.unpack_from("<Q", self.data, at)[0] - self.base
        return v if 0 <= v < len(self.data) else -1

    def string(self, at: int) -> str | None:
        if at < 0:
            return None
        end = self.data.find(b"\0", at, at + 256)
        s = bytes(self.data[at:end]) if end > at else b""
        return s.decode() if s and all(32 < c < 127 for c in s) else None


IDENT = re.compile(r"[A-Za-z_]\w*")


def records(img: Image) -> dict[int, dict]:
    """Every class record in .data, by its RVA."""
    out = {}
    va, size = img.sections[".data"]
    d = img.data
    sentinel = b"\xff\xff\xff\xff"
    at = va
    while True:
        # Records are 8-aligned and carry the sentinel at +0x2A: look for it.
        at = d.find(sentinel, at + 1, va + size)
        if at < 0:
            break
        rec = at - 0x2A
        if rec % 8:
            continue
        name = img.string(img.ptr(rec + 8))
        if not name or not IDENT.fullmatch(name):
            continue
        csize, count = struct.unpack_from("<IH", d, rec + 0x20)
        nbases = d[rec + 0x29]
        if not 0 < csize <= 0x100000 or count > 4096 or nbases > 8:
            continue
        fields = []
        table = img.ptr(rec + 0x30) if count else 0
        for i in range(count):
            e = table + 0x20 * i
            fname = img.string(img.ptr(e)) if table >= 0 else None
            if not fname or not IDENT.fullmatch(fname):
                break
            off = struct.unpack_from("<I", d, e + 0x10)[0]
            if off >= csize:
                break
            fields.append((fname, off))
        if len(fields) != count:
            continue
        bases = []
        table = img.ptr(rec + 0x38) if nbases else 0
        for i in range(nbases):
            e = table + 0x10 * i
            if table < 0 or e > len(d) - 0x10:
                break
            bases.append((img.ptr(e + 8), struct.unpack_from("<I", d, e)[0]))
        if len(bases) != nbases:
            continue
        out[rec] = {"name": name, "size": csize, "fields": fields, "bases": bases}
    return out


class Schema:
    def __init__(self, dll: Path):
        self.recs = records(Image(dll))
        self.by_name: dict[str, list[int]] = {}
        for at, r in self.recs.items():
            self.by_name.setdefault(r["name"], []).append(at)
        self.unresolved = 0   # bases the file doesn't hold (registered at runtime)

    def flat(self, at: int, shift: int = 0, depth: int = 0) -> list[tuple[str, int, str]]:
        """A class's fields with its bases', as (field, offset, declared in)."""
        r = self.recs.get(at)
        if r is None or depth > 16:
            self.unresolved += 1
            return []
        out = []
        for base, off in r["bases"]:
            out += self.flat(base, shift + off, depth + 1)
        out += [(f, shift + o, r["name"]) for f, o in r["fields"]]
        return out

    def size(self, cls: str) -> int | None:
        sizes = {self.recs[a]["size"] for a in self.by_name.get(cls, [])}
        return sizes.pop() if len(sizes) == 1 else None

    def field(self, cls: str, name: str) -> int | None:
        """The offset, or None when the class or field isn't there (or is ambiguous)."""
        found = {o for a in self.by_name.get(cls, []) for f, o, _ in self.flat(a) if f == name}
        return found.pop() if len(found) == 1 else None


def module_path(game: Path, module: str) -> Path:
    for sub in ("game/citadel/bin/win64", "game/bin/win64"):
        p = game / sub / module
        if p.is_file():
            return p
    raise SystemExit(f"{module} is not in {game}")


def declarations(root: Path):
    """Every Offset/Size declaration in the code: (path, match)."""
    for top in SOURCES:
        for p in sorted((root / top).rglob("*")):
            if p.suffix in (".h", ".cpp") and p.is_file():
                text = p.read_text(encoding="utf-8")
                for m in DECL.finditer(text):
                    yield p, m


def check(game: Path, fix: bool) -> int:
    schemas: dict[str, Schema] = {}
    moved, missing, same = [], [], 0
    edits: dict[Path, list[tuple[re.Match, int]]] = {}
    for p, m in declarations(source2.ROOT):
        kind, cls, field, number, module = m.groups()
        module = module or "client.dll"
        if module not in schemas:
            schemas[module] = Schema(module_path(game, module))
        s = schemas[module]
        dumped = int(number, 0)
        now = s.field(cls, field) if field else s.size(cls)
        what = f"{cls}::{field}" if field else f"sizeof {cls}"
        where = p.relative_to(source2.ROOT).as_posix()
        if now is None:
            missing.append(f"  missing  {what:58} {where}")
        elif now != dumped:
            moved.append(f"  moved    {what:58} 0x{dumped:X} -> 0x{now:X}  {where}")
            edits.setdefault(p, []).append((m, now))
        else:
            same += 1
    for line in moved + missing:
        print(line)
    if fix:
        for p, list_ in edits.items():
            text = p.read_text(encoding="utf-8")
            for m, now in sorted(list_, key=lambda e: -e[0].start(4)):
                text = text[:m.start(4)] + f"0x{now:X}" + text[m.end(4):]
            p.write_text(text, encoding="utf-8")
        if edits:
            print(f"rewrote {sum(len(v) for v in edits.values())} numbers in {len(edits)} files")
    total = same + len(moved) + len(missing)
    verdict = "PASS" if not moved and not missing else "FIXED" if fix and not missing else "FAIL"
    print(f"{verdict} schema: {total} offsets, {same} as compiled, {len(moved)} moved, {len(missing)} missing")
    return 0 if verdict != "FAIL" else 1


def show(s: Schema, cls: str, wanted: list[str]) -> int:
    ats = s.by_name.get(cls)
    if not ats:
        near = sorted(n for n in s.by_name if cls.lower() in n.lower())[:20]
        print(f"no class {cls}" + (f"; similar: {', '.join(near)}" if near else ""))
        return 1
    for at in ats:
        r = s.recs[at]
        print(f"{cls}  size 0x{r['size']:X}")
        for f, o, owner in sorted(s.flat(at), key=lambda x: x[1]):
            if not wanted or f in wanted:
                print(f"  +0x{o:<6X} {f:44} {owner if owner != cls else ''}")
    return 0


def grep(s: Schema, pattern: str) -> int:
    rx = re.compile(pattern, re.I)
    hits = sorted({(r["name"], f, o) for r in s.recs.values() for f, o in r["fields"] if rx.search(f)})
    for cls, f, o in hits:
        print(f"  {cls}::{f}  +0x{o:X}")
    print(f"{len(hits)} fields")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cls", nargs="?")
    ap.add_argument("fields", nargs="*")
    ap.add_argument("--grep")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--fix", action="store_true")
    ap.add_argument("--module", default="client.dll")
    ap.add_argument("--game", type=Path, default=None, help="the Deadlock folder (default: from Steam)")
    a = ap.parse_args()
    game = a.game or source2.find_game()
    if game is None:
        raise SystemExit("Deadlock not found: pass --game")
    if a.check or a.fix:
        return check(game, a.fix)
    s = Schema(module_path(game, a.module))
    if a.grep:
        return grep(s, a.grep)
    if a.cls:
        return show(s, a.cls, a.fields)
    print(f"{len(s.recs)} classes in {a.module}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
