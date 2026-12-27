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


def function(img: Image, rva: int) -> tuple[int, int] | None:
    """The [begin, end) of the function piece holding `rva`, from the unwind table (.pdata)."""
    va, size = img.sections.get(".pdata", (0, 0))
    lo, hi = 0, size // 12
    while lo < hi:
        mid = (lo + hi) // 2
        begin, end, _ = struct.unpack_from("<III", img.data, va + 12 * mid)
        if rva < begin:
            hi = mid
        elif rva >= end:
            lo = mid + 1
        else:
            return begin, end
    return None


def constructor(img: Image, rec: int) -> int:
    """A class's constructor, from its record: the manipulator at +0x68 tail-jumps
    to it (to allocate and to construct in place), the one function it jumps to
    from its body. -1 when that isn't so."""
    man = img.ptr(rec + 0x68)
    if man < 0 or not function(img, man):
        return -1
    # Its body runs to the int3 padding after it (its unwind entry can cover
    # only the first piece of a long switch).
    d, begin = img.data, man
    pad = d.find(b"\xcc\xcc\xcc", begin, begin + 0x2000)
    end = pad if pad > 0 else begin + 0x2000
    targets: dict[int, int] = {}
    for at in range(begin, end - 4):
        if d[at] == 0xE9:   # jmp rel32
            t = at + 5 + struct.unpack_from("<i", d, at + 1)[0]
            # A function's start, or a leaf's (no unwind entry): never into another's middle.
            piece = function(img, t) if 0 <= t < len(d) else (0, 0)
            if not begin <= t < end and 0 <= t < len(d) and (piece is None or piece[0] == t):
                targets[t] = targets.get(t, 0) + 1
    # Both paths jump there; some manipulators reach it by one jump only.
    twice = [t for t, n in targets.items() if n >= 2]
    if len(twice) == 1:
        return twice[0]
    return next(iter(targets)) if not twice and len(targets) == 1 else -1


# mov dword|qword ptr [reg + disp8|disp32], imm32 (REX.W sign-extends it to the
# qword). rsp-based forms carry a SIB byte and aren't members: left out.
STORE = re.compile(rb"(\x48|\x49)?\xc7([\x40-\x43\x45-\x47])(.)(.{4})|"
                   rb"(\x48|\x49)?\xc7([\x80-\x83\x85-\x87])(.{4})(.{4})", re.S)


def stores(img: Image, ctor: int) -> dict[int, list[bytes]]:
    """Every immediate a constructor's own body stores at a displacement: offset ->
    the 4-byte values (a qword store fills offset and offset + 4). The register
    isn't checked, so a store to a local or a member's member shows up too."""
    span = function(img, ctor)
    if not span:   # a leaf: no unwind entry, its body runs to the padding
        pad = img.data.find(b"\xcc\xcc\xcc", ctor, ctor + 0x800)
        span = (ctor, pad) if pad > ctor else None
    out: dict[int, list[bytes]] = {}
    if not span:
        return out
    for m in STORE.finditer(bytes(img.data[span[0]:span[1]])):
        if m.group(3) is not None:
            wide, disp, imm = m.group(1), struct.unpack("<b", m.group(3))[0], m.group(4)
        else:
            wide, disp, imm = m.group(5), struct.unpack("<i", m.group(7))[0], m.group(8)
        out.setdefault(disp, []).append(imm)
        if wide:
            out.setdefault(disp + 4, []).append(b"\xff\xff\xff\xff" if imm[3] & 0x80 else b"\0\0\0\0")
    return out


def default(img: Image, cls: str, field: str) -> bytes:
    """The 4 bytes `cls`'s constructor stores in `field`: one record, one constructor,
    one value. SystemExit when any of that isn't so."""
    recs = [(at, r) for at, r in records(img).items() if r["name"] == cls]
    if len(recs) != 1:
        raise SystemExit(f"{cls}: {len(recs)} class records")
    at, rec = recs[0]
    offsets = [o for f, o in rec["fields"] if f == field]
    ctor = constructor(img, at)
    if len(offsets) != 1 or ctor < 0:
        raise SystemExit(f"{cls}.{field}: no field or no constructor")
    values = set(stores(img, ctor).get(offsets[0], []))
    if len(values) != 1:
        raise SystemExit(f"{cls}.{field}: the constructor stores {len(values)} values there")
    return values.pop()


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
