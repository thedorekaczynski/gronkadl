"""Places the third-party files from downloads made with curl.

    python -I tools/vendor.py <dir with Figtree.ttf and OFL.txt> <dir with json.hpp>
    python -I tools/vendor.py luau <extracted luau-<tag> release dir>

Figtree (SIL OFL 1.1): the variable font, google/fonts ofl/figtree/
Figtree[wght].ttf saved as Figtree.ttf; one file serves every weight and is
embedded in the binary as a resource. nlohmann/json 3.12.0 (MIT): the single
header. The icon font has its own script, fa_icons.py. MinHook is vendored
by hand in third_party/minhook (its commit is in CMakeLists.txt).

Luau (MIT), the script VM: a release tarball from
github.com/luau-lang/luau/archive/refs/tags/<tag>.tar.gz, extracted. Only
what compiling and running scripts needs is kept: Common, Ast, Bytecode,
Compiler and VM, with both licences. The tag is in CMakeLists.txt.
"""
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LUAU_PARTS = ('Common', 'Ast', 'Bytecode', 'Compiler', 'VM')


def fonts_and_json(figtree_dir: str, json_dir: str) -> None:
    fonts = ROOT / 'assets' / 'fonts'
    fonts.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(Path(figtree_dir) / 'Figtree.ttf', fonts / 'Figtree-Variable.ttf')
    shutil.copyfile(Path(figtree_dir) / 'OFL.txt', fonts / 'Figtree-LICENSE.txt')
    dst = ROOT / 'third_party' / 'nlohmann'
    dst.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(Path(json_dir) / 'json.hpp', dst / 'json.hpp')
    for p in sorted(fonts.iterdir()) + [dst / 'json.hpp']:
        print(f'{p.relative_to(ROOT)}  {p.stat().st_size} bytes')


def luau(src_dir: str) -> None:
    src = Path(src_dir)
    for part in LUAU_PARTS:
        if not (src / part / 'src').is_dir():
            raise SystemExit(f'{src} has no {part}/src: not an extracted Luau release')
    dst = ROOT / 'third_party' / 'luau'
    if dst.exists():
        shutil.rmtree(dst)
    dst.mkdir(parents=True)
    files = 0
    for part in LUAU_PARTS:
        for sub in ('include', 'src'):
            if (src / part / sub).is_dir():
                shutil.copytree(src / part / sub, dst / part / sub)
                files += sum(1 for p in (dst / part / sub).rglob('*') if p.is_file())
    for lic in ('LICENSE.txt', 'lua_LICENSE.txt'):
        shutil.copyfile(src / lic, dst / lic)
    print(f'third_party/luau: {", ".join(LUAU_PARTS)}, {files} files')


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == 'luau':
        luau(sys.argv[2])
    elif len(sys.argv) == 3:
        fonts_and_json(sys.argv[1], sys.argv[2])
    else:
        raise SystemExit(__doc__)
