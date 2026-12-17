"""Export every released hero's default-bodygroup mesh, rigged, with its idle
loop baked to bone palettes, for the ESP preview (features/esp/preview.cpp,
drawn by gfx/mesh.h).

    python tools/hero_models.py            say whether the meshes match the installed game
    python tools/hero_models.py --apply    export them when they don't
    python tools/hero_models.py --demo     self-check, no game needed

What is drawn is what the game submits: the model's default mesh-group mask,
matched to glTF meshes by NAME through the CTRL block. Matching by order is
wrong: Viscous lists its LOD1 meshes in a different order from LOD0. The loop
is the model's own idle sequence; a hero without one gets a single bind frame.

Skinning stays on the GPU: the file carries bind-space vertices with four
joint/weight pairs, and per frame one 3x4 matrix per used joint (joint world x
inverse bind, with the preview normalisation folded in), so a frame is a few
KB instead of a copy of the mesh.

Output is a cache of the installed game, by default %APPDATA%\\gronkadl\\hero-models:
one <code>.ghm per hero plus manifest.json. Layout of a .ghm, little-endian:
    char magic[4] "GHM3"; uint32 vertices, indices, bones, frames;
    float32 fps; uint32 reserved[2]                                  (32 bytes)
    vertex[vertices]: float32 pos[3]; int8 normal[4] (snorm, w=0);
                      uint16 joint[4]; uint8 weight[4] (sum 255);
                      uint8 color[4] (RGBA; alpha < 128 is cut out)  (32 bytes)
    uint32 index[indices]                                             triangle list
    float32 palette[frames][bones][3][4]                              row-major 3x4
Posed space is Y-up, feet at y=0, height 1, centred on x/z in frame 0.
A vertex's colour is its material's colour map at its UV (Colors).

Needs numpy, Pillow and ValveResourceFormat's CLI; the game is found through
Steam (tools/source2.py).
"""
from __future__ import annotations
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_art  # noqa: E402  (which heroes are released: the same rule as the kit)
from source2 import array, default_cli, game_arg  # noqa: E402

# Base names, in preference order. Heroes on the newer clip set name it
# weapon_stand_idle, and some ship it only as "<model dir>/clips/<name>".
IDLE = ('primary_stand_idle', 'weapon_stand_idle', 'idle', 'idle_01', 'base_idle')
FPS, MAX_FRAMES = 30, 150
VERTEX = np.dtype([('pos', '<f4', 3), ('normal', 'i1', 4), ('joint', '<u2', 4), ('weight', 'u1', 4),
                   ('color', 'u1', 4)])
# A material's colour map is sampled at this size at most: at the preview's
# size a vertex covers about a pixel, so the map's average over that area is
# what shows, and sampling a smaller copy keeps fine print from aliasing.
COLOR_SIZE = 128
GREY = (168, 173, 184, 255)    # a vertex whose material gives no colour
HEADER = struct.Struct('<4sIIIIfII')
VPK = 'game/citadel/pak01_dir.vpk'


def default_output() -> Path:
    return Path(os.environ.get('APPDATA') or Path.home()) / 'gronkadl' / 'hero-models'


def idle_filter(models) -> str:
    clips = [f'{m.rsplit("/", 1)[0]}/clips/weapon_stand_idle' for m in models]
    return ','.join([*IDLE, *clips])


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


# ---- glTF (binary) ------------------------------------------------------------------------------
def glb(path: Path):
    raw = path.read_bytes()
    magic, version, length = struct.unpack_from('<III', raw)
    if magic != 0x46546C67 or version != 2 or length != len(raw):
        raise ValueError(f'{path.name} is not a glTF 2 binary')
    at, doc, binary = 12, None, None
    while at < len(raw):
        n, kind = struct.unpack_from('<II', raw, at)
        data = raw[at + 8:at + 8 + n]
        at += 8 + n
        if kind == 0x4E4F534A:
            doc = json.loads(data)
        elif kind == 0x004E4942:
            binary = data
    return doc, binary


def accessor(doc, binary, index):
    a = doc['accessors'][index]
    view = doc['bufferViews'][a['bufferView']]
    types = {5120: 'i1', 5121: 'u1', 5122: '<i2', 5123: '<u2', 5125: '<u4', 5126: '<f4'}
    sizes = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
    dtype = np.dtype(types[a['componentType']])
    n = sizes[a['type']]
    start = view.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = view.get('byteStride', dtype.itemsize * n)
    data = np.ndarray((a['count'], n), dtype, binary, start, (stride, dtype.itemsize)).copy()
    if a.get('normalized') and a['componentType'] != 5126:
        data = np.maximum(data.astype(float) / np.iinfo(dtype).max, -1)
    return data


def transform(node):
    if 'matrix' in node:
        return np.array(node['matrix']).reshape(4, 4).T
    x, y, z, w = node.get('rotation', [0, 0, 0, 1])
    s = node.get('scale', [1, 1, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4)
    m[:3, :3] = r @ np.diag(s)
    m[:3, 3] = node.get('translation', [0, 0, 0])
    return m


# ---- the model ----------------------------------------------------------------------------------
def default_meshes(data: str, ctrl: str) -> set[str]:
    """Names of the embedded meshes the default mesh-group mask draws."""
    found = re.search(r'\bm_nDefaultMeshGroupMask = (\d+)', data)
    if not found:
        raise ValueError('Model has no default mesh-group mask')
    mask = int(found.group(1))
    # Integers, not floats: an all-groups mask (2**64-1, Deadpack's) parsed as
    # a float rounds to 2**64, whose AND with anything is 0.
    groups = [int(v) for v in re.findall(r'\d+', array(data, 'm_refMeshGroupMasks'))]
    names = re.findall(r'm_Name = "([^"]*)"\s*m_nMeshIndex = (\d+)', ctrl)
    if not names:
        raise ValueError('Model has no embedded mesh table')
    keep = set()
    for name, index in names:
        index = int(index)
        if index >= len(groups):
            raise ValueError(f'Mesh {name} index {index} outside {len(groups)} group masks')
        if groups[index] & mask:
            keep.add(name)
    return keep


def sample(times, values, interpolation, path, t):
    """One glTF channel at time t (clamped to its own range)."""
    if interpolation == 'CUBICSPLINE':
        values = values.reshape(len(times), 3, -1)[:, 1]   # keep the values, drop tangents
    if t <= times[0]:
        return values[0]
    if t >= times[-1]:
        return values[-1]
    i = int(np.searchsorted(times, t, side='right')) - 1
    if interpolation == 'STEP':
        return values[i]
    u = (t - times[i]) / (times[i + 1] - times[i])
    a, b = values[i], values[i + 1]
    if path == 'rotation':
        if np.dot(a, b) < 0:
            b = -b                       # shortest arc
        q = a * (1 - u) + b * u
        return q / np.linalg.norm(q)
    return a * (1 - u) + b * u


class Colors:
    """Each material's base colour at a UV: its colour map (the game's g_tColor,
    which the glTF export writes as a PNG beside the model) times its factor.
    An alpha-tested material keeps its alpha, so the cut-out parts can be left
    out where they are drawn; any other material is opaque."""

    def __init__(self, doc, folder: Path):
        self.doc, self.folder, self.maps = doc, folder, {}

    def image(self, texture):
        if texture not in self.maps:
            pixels = None
            try:
                from PIL import Image
                uri = self.doc['images'][self.doc['textures'][texture]['source']].get('uri')
                if uri:
                    with Image.open(self.folder / uri) as im:
                        # Colour and alpha apart: an RGBA resize weights colour
                        # by alpha, and a colour map's alpha is often another
                        # mask, zero where the colour is real.
                        rgb, alpha = im.convert('RGB'), im.convert('RGBA').getchannel('A')
                        if max(im.size) > COLOR_SIZE:
                            scale = COLOR_SIZE / max(im.size)
                            size = (max(1, round(im.width * scale)), max(1, round(im.height * scale)))
                            rgb = rgb.resize(size, Image.Resampling.BOX)
                            alpha = alpha.resize(size, Image.Resampling.BOX)
                        pixels = np.dstack([np.asarray(rgb), np.asarray(alpha)]).astype(np.float32) / 255
            except (ImportError, OSError, KeyError, IndexError):
                pixels = None
            self.maps[texture] = pixels
        return self.maps[texture]

    def at(self, material, uv):
        """RGBA 0..255 for each UV of a primitive drawn with `material`."""
        out = np.tile(np.array(GREY, np.float32), (len(uv), 1))
        if material is None or uv is None:
            return out.astype(np.uint8)
        m = self.doc['materials'][material]
        pbr = m.get('pbrMetallicRoughness', {})
        factor = np.array(pbr.get('baseColorFactor', [1, 1, 1, 1]), np.float32)
        pixels = self.image(pbr['baseColorTexture']['index']) if 'baseColorTexture' in pbr else None
        if pixels is None:
            rgba = np.tile(factor, (len(uv), 1)) if 'baseColorFactor' in pbr else out / 255
        else:
            rgba = bilinear(pixels, uv) * factor
        if m.get('alphaMode') != 'MASK':
            rgba[:, 3] = 1                       # opaque: the map's alpha is something else
        return np.clip(np.round(rgba * 255), 0, 255).astype(np.uint8)


def bilinear(pixels, uv):
    """The map at each UV, wrapped as the game's samplers repeat; glTF's v runs down."""
    h, w = pixels.shape[:2]
    x = np.mod(uv[:, 0], 1) * w - .5
    y = np.mod(uv[:, 1], 1) * h - .5
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    x0, x1 = np.mod(x0, w), np.mod(x0 + 1, w)
    y0, y1 = np.mod(y0, h), np.mod(y0 + 1, h)
    top = pixels[y0, x0] * (1 - fx) + pixels[y0, x1] * fx
    bottom = pixels[y1, x0] * (1 - fx) + pixels[y1, x1] * fx
    return top * (1 - fy) + bottom * fy


def rig(path: Path, keep: set[str]):
    """Bind-space vertices, triangles and the per-frame palette of the kept meshes."""
    doc, binary = glb(path)
    colors = Colors(doc, path.parent)
    base = [dict(n) for n in doc['nodes']]
    by_base = {}
    for a in doc.get('animations', []):
        by_base.setdefault(a.get('name', '').rsplit('/', 1)[-1], a)
    animation = next((by_base[n] for n in IDLE if n in by_base), None)
    channels = []
    if animation:
        for c in animation['channels']:
            s = animation['samplers'][c['sampler']]
            if c['target']['path'] == 'weights':
                continue
            channels.append((c['target']['node'], c['target']['path'],
                             accessor(doc, binary, s['input'])[:, 0],
                             accessor(doc, binary, s['output']), s.get('interpolation', 'LINEAR')))
    duration = max((float(ch[2][-1]) for ch in channels), default=0.0)
    frames = max(1, min(MAX_FRAMES, round(duration * FPS))) if duration > 0 else 1
    parents = [-1] * len(base)
    for i, n in enumerate(base):
        for child in n.get('children', []):
            parents[child] = i

    # Palette slots: a (skin, joint) pair, or a whole node for an unskinned
    # mesh, which then rides its node's animated transform.
    slots, slot_of = [], {}

    def slot(key, node, inverse):
        if key not in slot_of:
            slot_of[key] = len(slots)
            slots.append((node, inverse))
        return slot_of[key]
    skins = []
    for skin in doc.get('skins', []):
        inv = accessor(doc, binary, skin['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1)
        skins.append((skin['joints'], inv))

    pos, nrm, jnt, wgt, col, tris, used, offset = [], [], [], [], [], [], set(), 0
    for ni, node in enumerate(base):
        if 'mesh' not in node:
            continue
        # VRF names glTF meshes "<source file>.<embedded mesh name>".
        name = doc['meshes'][node['mesh']].get('name', '').rsplit('.', 1)[-1]
        if name not in keep:
            continue
        used.add(name)
        for prim in doc['meshes'][node['mesh']]['primitives']:
            if prim.get('mode', 4) != 4:
                continue
            a = prim['attributes']
            p = accessor(doc, binary, a['POSITION']).astype(float)
            n = accessor(doc, binary, a['NORMAL']).astype(float) if 'NORMAL' in a else np.tile([0., 1., 0.], (len(p), 1))
            if 'skin' in node and 'JOINTS_0' in a and 'WEIGHTS_0' in a:
                joints_of, inv = skins[node['skin']]
                j = accessor(doc, binary, a['JOINTS_0']).astype(int)
                w = accessor(doc, binary, a['WEIGHTS_0']).astype(float)
                lookup = np.array([slot(('j', node['skin'], k), joints_of[k], inv[k]) for k in range(len(joints_of))])
                j = lookup[j]
            else:
                j = np.full((len(p), 4), slot(('n', ni), ni, None))
                w = np.tile([1., 0, 0, 0], (len(p), 1))
            t = (accessor(doc, binary, prim['indices']).flatten().astype(np.int64)
                 if 'indices' in prim else np.arange(len(p)))
            if len(t) % 3 or (len(t) and (t.min() < 0 or t.max() >= len(p))):
                raise ValueError(f'Mesh {name} has a malformed index buffer')
            uv = accessor(doc, binary, a['TEXCOORD_0']).astype(float) if 'TEXCOORD_0' in a else None
            pos.append(p); nrm.append(n); jnt.append(j); wgt.append(w); tris.append(t + offset)
            col.append(colors.at(prim.get('material'), uv) if uv is not None else colors.at(None, np.zeros((len(p), 2))))
            offset += len(p)
    if not pos:
        raise ValueError('No default-group triangles in ' + path.name)
    pos, nrm, jnt, wgt, col = map(np.concatenate, (pos, nrm, jnt, wgt, col))
    w_sum = wgt.sum(axis=1, keepdims=True)
    wgt = np.where(w_sum > 0, wgt / np.maximum(w_sum, 1e-9), [1., 0, 0, 0])
    jnt = np.where(wgt > 0, jnt, jnt[:, :1])          # unused lanes point at a used slot

    # Only slots a vertex actually weights get a palette row.
    live = np.unique(jnt[wgt > 0])
    remap = np.zeros(len(slots), int)
    remap[live] = np.arange(len(live))
    jnt = remap[jnt]
    slots = [slots[s] for s in live]

    def palette_at(t):
        nodes = [dict(n) for n in base]
        for node, path_, times, values, interp in channels:
            nodes[node][path_] = sample(times, values, interp, path_, t).tolist()
        worlds = {}

        def world(i):
            if i not in worlds:
                worlds[i] = (world(parents[i]) if parents[i] >= 0 else np.eye(4)) @ transform(nodes[i])
            return worlds[i]
        return np.stack([world(node) @ inverse if inverse is not None else world(node) for node, inverse in slots])

    palettes = [palette_at(duration * f / frames) for f in range(frames)]
    # Normalise on frame 0's posed bounds, folded into every matrix.
    m0 = np.einsum('vk,vkij->vij', wgt, palettes[0][jnt])
    posed0 = np.einsum('vij,vj->vi', m0, np.column_stack([pos, np.ones(len(pos))]))[:, :3]
    if not np.isfinite(posed0).all():
        raise ValueError('Non-finite posed vertex')
    lo, hi = posed0.min(axis=0), posed0.max(axis=0)
    height = hi[1] - lo[1]
    if not height > 0:
        raise ValueError('Model has no vertical extent')
    norm = np.eye(4)
    norm[:3, :3] /= height
    norm[:3, 3] = -np.array([(lo[0] + hi[0]) / 2, lo[1], (lo[2] + hi[2]) / 2]) / height
    palette = np.stack([norm @ p for p in palettes])[:, :, :3, :].astype('<f4')

    nrm = nrm / np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
    q = np.floor(wgt * 255).astype(int)
    q[np.arange(len(q)), wgt.argmax(axis=1)] += 255 - q.sum(axis=1)   # sum exactly 255
    vertices = np.zeros(len(pos), VERTEX)
    vertices['pos'] = pos
    vertices['normal'][:, :3] = np.clip(np.round(nrm * 127), -127, 127)
    vertices['joint'] = jnt
    vertices['weight'] = q
    vertices['color'] = col
    # A loop longer than MAX_FRAMES is sampled sparser, not cut short, so the
    # playback rate is whatever the frames actually span.
    fps = frames / duration if duration > 0 else FPS
    return vertices, np.concatenate(tris).astype('<u4'), palette, sorted(used), \
        (animation.get('name') if animation else 'bind pose'), fps


# ---- the file -----------------------------------------------------------------------------------
def pack(vertices, indices, palette, fps=FPS) -> bytes:
    frames, bones = palette.shape[:2]
    if not np.isfinite(palette).all():
        raise ValueError('Non-finite palette')
    if vertices['joint'].max(initial=0) >= bones:
        raise ValueError('Joint outside palette')
    if not 0 < fps <= 240:
        raise ValueError('Implausible frame rate')
    return (HEADER.pack(b'GHM3', len(vertices), len(indices), bones, frames, fps, 0, 0)
            + vertices.tobytes() + indices.astype('<u4').tobytes() + palette.astype('<f4').tobytes())


def unpack(blob: bytes):
    magic, nv, ni, bones, frames, fps, _, _ = HEADER.unpack_from(blob)
    if magic != b'GHM3' or len(blob) != HEADER.size + nv * VERTEX.itemsize + ni * 4 + frames * bones * 48:
        raise ValueError('Not a GHM3 mesh')
    at = HEADER.size
    vertices = np.frombuffer(blob, VERTEX, nv, at)
    at += nv * VERTEX.itemsize
    indices = np.frombuffer(blob, '<u4', ni, at)
    at += ni * 4
    palette = np.frombuffer(blob, '<f4', frames * bones * 12, at).reshape(frames, bones, 3, 4)
    return vertices, indices, palette, fps


def pose(vertices, palette, frame=0):
    """CPU skin of one frame: what the vertex shader computes."""
    m = np.einsum('vk,vkij->vij', vertices['weight'] / 255., palette[frame][vertices['joint']])
    return np.einsum('vij,vj->vi', m, np.column_stack([vertices['pos'], np.ones(len(vertices))]))


# ---- export -------------------------------------------------------------------------------------
def refresh(game: Path, output: Path, apply=False, cli=None):
    cli = Path(cli) if cli else default_cli()
    vpk = game / VPK
    if not cli.is_file() or not vpk.is_file():
        raise ValueError(f'needs the VRF CLI ({cli}) and the installed game ({vpk})')

    def run(args, check=True):
        r = subprocess.run([str(cli), *map(str, args)], capture_output=True, encoding='utf-8', errors='replace')
        if check and r.returncode:
            raise ValueError('Source2Viewer-CLI failed: ' + (r.stderr or r.stdout)[-1500:])
        return r.stdout

    inputs = {'vpk_directory_sha256': sha(vpk.read_bytes()),
              'generator_sha256': sha(Path(__file__).read_bytes().replace(b'\r\n', b'\n'))}
    manifest = output / 'manifest.json'
    old = json.loads(manifest.read_text()) if manifest.is_file() else {}
    if old.get('inputs') == inputs and old.get('heroes') and all(
            (output / (code + '.ghm')).is_file() and sha((output / (code + '.ghm')).read_bytes()) == info.get('sha256')
            for code, info in old['heroes'].items()):
        print(f'PASS hero models: {len(old["heroes"])} meshes in {output} match the installed game')
        return
    if not apply:
        raise ValueError('the hero meshes are missing or stale: run python tools/hero_models.py --apply')

    with tempfile.TemporaryDirectory(prefix='gk-hero-models-') as folder:
        temp = Path(folder)
        run(['-i', vpk, '-o', temp / 'heroes.vdata', '-d', '-f', 'scripts/heroes.vdata_c'])
        # m_strModelName = resource_name:"models/heroes_wip/haze/haze.vmdl"
        rows = [(code, re.search(r'(models/[^"]+\.vmdl)', game_art.scalar(block, 'm_strModelName')))
                for code, block in game_art.heroes((temp / 'heroes.vdata').read_text(encoding='utf-8-sig'))]
        rows = [(code, m.group(1)) for code, m in rows if m]
        if not rows:
            raise ValueError('no released heroes with a model in heroes.vdata')
        paths = [model + '_c' for _, model in rows]
        run(['-i', vpk, '-o', temp / 'raw', '-f', ','.join(paths)])
        # VRF exits nonzero for "filter matched no animations" on heroes
        # without an idle sequence; the files are validated below instead.
        # Materials too: each one's colour map is written beside its model
        # (Colors reads it for the vertex colours).
        run(['-i', vpk, '-o', temp / 'glb', '-d', '-f', ','.join(paths), '-e', 'vmdl_c',
             '--gltf_export_format', 'glb', '--gltf_export_animations', '--gltf_export_materials',
             '--gltf_animation_list', idle_filter([m for _, m in rows])], check=False)

        def one(row):
            code, model = row
            raw, mesh = temp / 'raw' / (model + '_c'), (temp / 'glb' / model).with_suffix('.glb')
            if not raw.is_file() or not mesh.is_file():
                raise ValueError(f'{code}: {model} did not export')
            keep = default_meshes(run(['-i', raw, '-b', 'DATA']), run(['-i', raw, '-b', 'CTRL']))
            vertices, indices, palette, used, idle, fps = rig(mesh, keep)
            blob = pack(vertices, indices, palette, fps)
            return code, blob, dict(model=model, pose=idle, meshes=used,
                                    vertices=len(vertices), triangles=len(indices) // 3,
                                    bones=palette.shape[1], frames=palette.shape[0],
                                    fps=round(fps, 3), sha256=sha(blob))
        with ThreadPoolExecutor(max_workers=4) as pool:
            results = list(pool.map(one, rows))
        stage = output.with_name(output.name + '.new')
        shutil.rmtree(stage, ignore_errors=True)
        stage.mkdir(parents=True)
        for code, blob, _ in results:
            (stage / (code + '.ghm')).write_bytes(blob)
        report = dict(inputs=inputs, heroes={code: info for code, _, info in results},
                      limits=['Default mesh group, LOD0, the idle loop sampled at 30 fps; not the live pose.',
                              'Normalised on the first frame; later frames may dip a little below y=0.',
                              'Colour per vertex from each material\'s colour map at '
                              f'{COLOR_SIZE} px; no tint masks, lighting maps or effects.'])
        (stage / 'manifest.json').write_text(json.dumps(report, indent=2) + '\n')
        shutil.rmtree(output, ignore_errors=True)
        stage.rename(output)
    total = sum(info['triangles'] for _, _, info in results)
    print(f'PASS hero models: exported {len(results)} heroes, {total} triangles, into {output}')


def demo():
    """Self-check: masks, channel sampling, weight quantisation and the round trip."""
    data = 'm_refMeshGroupMasks = [ 1, 2, 1, 1, 2, 1 ]\nm_nDefaultMeshGroupMask = 1\n'
    ctrl = ''.join(f'm_Name = "{n}"\n m_nMeshIndex = {i}\n'
                   for i, n in enumerate(['body', 'alt', 'gun', 'body_lod1', 'alt_lod1', 'gun_lod1']))
    assert default_meshes(data, ctrl) == {'body', 'gun', 'body_lod1', 'gun_lod1'}
    full = 'm_refMeshGroupMasks = [ 18446744073709551615 ]\nm_nDefaultMeshGroupMask = 18446744073709551615\n'
    assert default_meshes(full, 'm_Name = "only"\n m_nMeshIndex = 0\n') == {'only'}
    times = np.array([0., 1.])
    moves = np.array([[0., 0, 0], [2., 4, 6]])
    assert np.allclose(sample(times, moves, 'LINEAR', 'translation', .5), [1, 2, 3])
    assert np.allclose(sample(times, moves, 'STEP', 'translation', .5), [0, 0, 0])
    assert np.allclose(sample(times, moves, 'LINEAR', 'translation', 9), [2, 4, 6])
    turn = np.array([[0., 0, 0, 1], [0, 0, -.70710678, -.70710678]])   # same-sign check: b flips
    assert np.isclose(np.linalg.norm(sample(times, turn, 'LINEAR', 'rotation', .5)), 1)
    # A two-bone rig: vertex 0 on bone 0, vertex 1 split 50/50; frame 1 moves bone 1 up.
    v = np.zeros(2, VERTEX)
    v['pos'] = [[0, 0, 0], [0, 1, 0]]
    v['joint'] = [[0, 0, 0, 0], [0, 1, 0, 0]]
    v['weight'] = [[255, 0, 0, 0], [128, 127, 0, 0]]
    pal = np.zeros((2, 2, 3, 4), '<f4')
    pal[:, :, :, :3] = np.eye(3)
    pal[1, 1, 1, 3] = 1
    v2, i2, p2, fps = unpack(pack(v, np.array([0, 1, 1], '<u4'), pal))
    assert fps == FPS and list(i2) == [0, 1, 1] and np.allclose(p2, pal)
    assert np.allclose(pose(v2, p2, 0)[1], [0, 1, 0])
    assert np.allclose(pose(v2, p2, 1)[1], [0, 1 + 127 / 255, 0])
    # Colours: a 2x2 map sampled at texel centres, wrapped, and through a material.
    v['color'] = [[1, 2, 3, 4], [250, 251, 252, 253]]
    assert (unpack(pack(v, np.array([0, 1, 1], '<u4'), pal))[0]['color'] == v['color']).all()
    tex = np.array([[[1, 0, 0, 1], [0, 1, 0, 1]], [[0, 0, 1, 1], [1, 1, 1, 0]]], np.float32)
    at = bilinear(tex, np.array([[.25, .25], [.75, .25], [.25, .75], [1.25, 1.25], [-.75, -.25]]))
    assert np.allclose(at[0], [1, 0, 0, 1]) and np.allclose(at[1], [0, 1, 0, 1])
    assert np.allclose(at[2], [0, 0, 1, 1]) and np.allclose(at[3], at[0]) and np.allclose(at[4], at[2])
    doc = {'materials': [{'pbrMetallicRoughness': {'baseColorFactor': [.5, .5, .5, 1]}},
                         {'pbrMetallicRoughness': {}, 'alphaMode': 'MASK'}]}
    c = Colors(doc, Path('.'))
    assert (c.at(0, np.zeros((1, 2)))[0] == [128, 128, 128, 255]).all()   # a factor alone
    assert (c.at(1, np.zeros((1, 2)))[0] == GREY).all()                    # nothing to go by
    assert (c.at(None, np.zeros((1, 2)))[0] == GREY).all()
    print('demo ok')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--game', default=None, help='the Deadlock folder (default: found through Steam)')
    p.add_argument('--out', type=Path, default=None, help='where the meshes go (default: %%APPDATA%%\\gronkadl\\hero-models)')
    p.add_argument('--apply', action='store_true', help='export when the meshes are missing or stale')
    p.add_argument('--cli', type=Path)
    p.add_argument('--demo', action='store_true')
    a = p.parse_args()
    if a.demo:
        demo()
        return 0
    try:
        refresh(game_arg(a.game), a.out or default_output(), a.apply, a.cli)
    except (ValueError, OSError) as error:
        print('FAIL:', error)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
