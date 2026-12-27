"""The game's numbers behind unsecured souls and the soul bag.

    python tools/souls.py [--game <Deadlock folder>] [--cli <Source2Viewer-CLI.exe>]
    python tools/souls.py --check      exit 1 when the installed game differs from the table

Writes game/souls.generated.h for game/souls (docs/architecture.md, Unsecured
souls).
Each number, and where it comes from:

- server.dll, the pawn's per-tick think that keeps the carry particle a hero
  holding unsecured souls wears: the particle's path, and the RemapValClamped
  call made just before the particle is, which turns the pile (xmm0) from
  xmm1..xmm2 to xmm3..[rsp+0x20], clamped: the x the server sets control
  point 1 to;
- server.dll, the registrations of citadel_player_neutral_gold_drop_min and
  citadel_player_neutral_gold_drop_min_increase_per_minute: the defaults of
  the soul bag minimum (a kill drops a bag only above it). They are server
  convars a client isn't sent;
- scripts/misc.vdata, citadel_pickup_soulbag's m_flCollisionRadius: the
  sphere a bag is punched by, at scale 1.

Needs capstone (pip install capstone) and ValveResourceFormat's CLI; the game
is found through Steam (tools/source2.py).
"""
from __future__ import annotations

import argparse
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from source2 import KV3, ROOT, default_cli, game_arg  # noqa: E402

TABLE = ROOT / "game" / "souls.generated.h"
VPK = "game/citadel/pak01_dir.vpk"
CARRY = "particles/generic/holding_gold_neutral.vpcf"
DROP_MIN = "citadel_player_neutral_gold_drop_min"
DROP_PER_MINUTE = "citadel_player_neutral_gold_drop_min_increase_per_minute"
BAG = "citadel_pickup_soulbag"

# A rip-relative lea: REX.W (48) or REX.WR (4C), 8D, a ModRM with mod 00 and rm 101.
LEA = re.compile(rb"[\x48\x4C]\x8D[\x05\x0D\x15\x1D\x25\x2D\x35\x3D]", re.S)


# ---- server.dll ---------------------------------------------------------------------------------
def string_at(data: bytes, text: str) -> int:
    """Where `text` is stored as a whole C string; -1 when it isn't."""
    want = text.encode() + b"\0"
    at = data.find(want)
    while at > 0 and data[at - 1] != 0:
        at = data.find(want, at + 1)
    return at


def leas_to(data: bytes, text_section: tuple[int, int], target: int) -> list[int]:
    """Every rip-relative lea in the code section that loads `target`."""
    begin, size = text_section
    code = bytes(data[begin:begin + size])
    out = []
    for m in LEA.finditer(code):
        at = begin + m.start()
        if at + 7 > begin + size:
            continue
        if at + 7 + struct.unpack_from("<i", data, at + 3)[0] == target:
            out.append(at)
    return out


def walk(mod, begin: int, end: int):
    """The instructions from `begin` up to `end`, in address order."""
    return list(mod.md.disasm(bytes(mod.data[begin:end]), begin))


def remap_before(mod, lea: int) -> tuple[float, float, float, float] | None:
    """The constant RemapValClamped range of the last call before `lea`: (in lo, in hi, out lo, out hi).

    xmm registers and the [rsp+0x20] stack slot are followed from the function's start: loaded
    from a constant, copied, zeroed; anything else written to one makes it unknown, and so does a
    call for the volatile ones. None when no call before it has all four known, in order.
    """
    from capstone import x86

    begin = mod.function_start(lea)
    if begin is None or lea - begin > 0x4000:
        return None
    xmm: dict[int, float | None] = {}
    stack: dict[int, float | None] = {}
    found = None
    for ins in walk(mod, begin, lea):
        ops = ins.operands
        name = ins.mnemonic
        if name == "call":
            args = (xmm.get(x86.X86_REG_XMM1), xmm.get(x86.X86_REG_XMM2), xmm.get(x86.X86_REG_XMM3), stack.get(0x20))
            if None not in args:
                found = args
            for r in range(x86.X86_REG_XMM0, x86.X86_REG_XMM5 + 1):
                xmm[r] = None
            continue
        if not ops or ops[0].type != x86.X86_OP_REG and not (ops[0].type == x86.X86_OP_MEM and ops[0].mem.base == x86.X86_REG_RSP):
            continue
        dst = ops[0]
        if dst.type == x86.X86_OP_MEM:
            # A store to the stack: the fifth argument's slot.
            if name == "movss" and len(ops) == 2 and ops[1].type == x86.X86_OP_REG:
                stack[dst.mem.disp] = xmm.get(ops[1].reg)
            elif dst.mem.disp in stack:
                stack[dst.mem.disp] = None
            continue
        if not (x86.X86_REG_XMM0 <= dst.reg <= x86.X86_REG_XMM31):
            continue
        value = None
        if len(ops) == 2 and ops[1].type == x86.X86_OP_MEM and ops[1].mem.base == x86.X86_REG_RIP and name == "movss":
            value = struct.unpack_from("<f", mod.data, ins.address + ins.size + ops[1].mem.disp)[0]
        elif len(ops) == 2 and ops[1].type == x86.X86_OP_REG and name in ("movaps", "movups", "movss"):
            value = xmm.get(ops[1].reg)
        elif name in ("xorps", "pxor") and len(ops) == 2 and ops[1].type == x86.X86_OP_REG and ops[1].reg == dst.reg:
            value = 0.0
        xmm[dst.reg] = value
    return found if found and found[0] < found[1] and found[2] < found[3] else None


def int_default(mod, lea: int) -> int:
    """An int convar's default: the last dword its registration stores on the stack before the name's lea."""
    from capstone import x86

    begin = mod.function_start(lea)
    if begin is None or lea - begin > 0x400:
        raise SystemExit(f"souls: no registration around 0x{lea:X}")
    regs: dict[int, int | None] = {}
    last = None
    for ins in walk(mod, begin, lea):
        ops = ins.operands
        if len(ops) != 2:
            continue
        dst, src = ops
        if dst.type == x86.X86_OP_REG:
            if ins.mnemonic == "mov" and src.type == x86.X86_OP_IMM:
                regs[dst.reg] = src.imm
            elif ins.mnemonic == "xor" and src.type == x86.X86_OP_REG and src.reg == dst.reg:
                regs[dst.reg] = 0
            else:
                regs[dst.reg] = None
        elif dst.type == x86.X86_OP_MEM and dst.mem.base == x86.X86_REG_RSP and dst.size == 4 and ins.mnemonic == "mov":
            last = src.imm if src.type == x86.X86_OP_IMM else regs.get(src.reg) if src.type == x86.X86_OP_REG else None
    if last is None:
        raise SystemExit(f"souls: no default stored before 0x{lea:X}")
    return last


def server_numbers(game: Path) -> dict:
    from anchors import Module
    from schema import module_path

    mod = Module(module_path(game, "server.dll"))
    text = mod.img.sections.get(".text")
    if not text:
        raise SystemExit("souls: server.dll has no .text section")
    out = {}

    at = string_at(mod.data, CARRY)
    leas = leas_to(mod.data, text, at) if at > 0 else []
    if not leas:
        raise SystemExit(f"souls: server.dll no longer names {CARRY}")
    # The particle is also named where it is precached; only the think sets it from a range.
    ranges = {r for r in (remap_before(mod, lea) for lea in leas) if r}
    if len(ranges) != 1:
        raise SystemExit(f"souls: {len(leas)} uses of the carry particle, ranges read: {sorted(ranges) or 'none'}")
    out["range"] = ranges.pop()

    for key, name in (("drop_min", DROP_MIN), ("drop_per_minute", DROP_PER_MINUTE)):
        at = string_at(mod.data, name)
        leas = leas_to(mod.data, text, at) if at > 0 else []
        values = {int_default(mod, lea) for lea in leas if (mod.function_start(lea) or 0) and lea - mod.function_start(lea) < 0x400}
        if len(values) != 1:
            raise SystemExit(f"souls: {name}'s registration reads {sorted(values) or 'nothing'}")
        out[key] = values.pop()
    return out


# ---- the VData ----------------------------------------------------------------------------------
def bag_radius(game: Path, cli: Path) -> float:
    vpk = game / VPK
    if not cli.is_file() or not vpk.is_file():
        raise SystemExit(f"needs the VRF CLI ({cli}) and the installed game ({vpk})")
    with tempfile.TemporaryDirectory(prefix="gk-souls-") as folder:
        out = Path(folder) / "misc.vdata"
        r = subprocess.run([str(cli), "-i", str(vpk), "-o", str(out), "-d", "-f", "scripts/misc.vdata_c"],
                           capture_output=True, encoding="utf-8", errors="replace")
        if r.returncode or not out.is_file():
            raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-1500:])
        data = KV3.parse(out.read_text(encoding="utf-8-sig"))
    bag = data.get(BAG)
    if not isinstance(bag, dict) or "m_flCollisionRadius" not in bag:
        raise SystemExit(f"souls: misc.vdata has no {BAG} with an m_flCollisionRadius")
    return float(bag["m_flCollisionRadius"])


# ---- the table ----------------------------------------------------------------------------------
def number(v: float) -> str:
    return repr(float(v)) + "f"


def table(n: dict) -> str:
    lo, hi, out_lo, out_hi = n["range"]
    return "\n".join([
        "// Generated by tools/souls.py from the installed game. Do not edit: run the",
        "// tool again. Included by game/souls.cpp only.",
        "#pragma once",
        "",
        "namespace gk::game::souls::data {",
        "",
        "// The particle a hero holding unsecured souls wears; the server sets its",
        "// control point 1's x to the pile remapped from kPileLo..kPileHi to",
        "// kPointLo..kPointHi, clamped.",
        f'inline constexpr const char* kCarryParticle = "{CARRY}";',
        f"inline constexpr float kPileLo = {number(lo)}, kPileHi = {number(hi)};",
        f"inline constexpr float kPointLo = {number(out_lo)}, kPointHi = {number(out_hi)};",
        "",
        "// A kill drops a soul bag only with more souls than kDropMin + kDropPerMinute",
        "// x whole match minutes: the defaults of",
        f"// {DROP_MIN} and",
        f"// {DROP_PER_MINUTE}.",
        f"inline constexpr int kDropMin = {n['drop_min']}, kDropPerMinute = {n['drop_per_minute']};",
        "",
        "// The sphere a soul bag is punched by, at scale 1:",
        f"// {BAG}'s m_flCollisionRadius.",
        f"inline constexpr float kBagRadius = {number(n['bag_radius'])};",
        "",
        "} // namespace gk::game::souls::data",
        "",
    ])


def build(game: Path, cli: Path) -> str:
    n = server_numbers(game)
    n["bag_radius"] = bag_radius(game, cli)
    return table(n)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--cli", default=None, help="Source2Viewer-CLI.exe (default: tools/source2.py's)")
    ap.add_argument("--check", action="store_true", help="only say whether the table matches the installed game")
    a = ap.parse_args()
    text = build(game_arg(a.game), Path(a.cli) if a.cli else default_cli())
    if a.check:
        current = TABLE.read_text(encoding="utf-8") if TABLE.is_file() else ""
        if current != text:
            print(f"FAIL souls: {TABLE.relative_to(ROOT)} differs from the installed game; run tools/souls.py")
            return 1
        print("PASS souls: the carry particle's range, the bag minimum and the bag's radius, as in the installed game")
        return 0
    TABLE.write_text(text, encoding="utf-8", newline="\n")
    print(f"souls numbers -> {TABLE.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
