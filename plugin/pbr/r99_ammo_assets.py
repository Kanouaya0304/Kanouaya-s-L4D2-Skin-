"""Bake R97 lower into the R99 rear sight, without running the KMAT writer."""
import hashlib
from struct import unpack_from
import sys
import lz4.block
import numpy as np
from PIL import Image, ImageFilter
from compile import array
from r99_kmat import WORK, SRC, model, read

W, H = 512, 768


def digit_masks():
    # Reuse the installed read-only v8/Oodle reader. Its unused sha256 helper
    # imports file_digest (3.11+); the decoder itself is compatible with 3.10.
    reader = WORK.parent / 'l4d2_apex_flatline_toptier/stage4/work/v0.8.0/efct_audit'
    sys.path.insert(0, str(reader))
    legacy = not hasattr(hashlib, 'file_digest')
    if legacy:
        hashlib.file_digest = None
    try:
        from rpak import PAK, RPak
    finally:
        sys.path.pop(0)
        if legacy:
            del hashlib.file_digest
    with RPak(PAK.with_name('ui.rpak')) as pak:
        asset = pak.assets[0x3027E77DEB37CE6E]
        assert asset.kind == 'font' and asset.version == 12
        head = pak.page_read(asset.head, asset.head_size)
        count, = read(head, 96)
        assert 7 < count <= 256
        pointers, sizes = (pak.page_read(read(head, off, 'II'), count * size)
                           for off, size in ((80, 8), (88, 4)))
        data = pak.page_read(read(pointers, 7*8, 'II'), read(sizes, 7*4)[0])
        assert data.startswith(b'OTTO')
        assert '0Arame-Mono Regular'.encode('utf-16be') in data
        # This SFNT has no CFF outlines. Resolve its format-4 ASCII segment
        # into font 19's baked distance field, not a system substitute.
        tables = {tag: offset for tag, _, offset, _ in
                  (unpack_from('>4sIII', data, 12+16*i)
                   for i in range(unpack_from('>H', data, 4)[0]))}
        cmap = tables[b'cmap']
        sub = cmap + unpack_from('>I', data, cmap+8)[0]
        assert unpack_from('>H', data, sub)[0] == 4
        stride = unpack_from('>H', data, sub+6)[0]
        seg = sub+16  # second segment, after newline
        assert unpack_from('>H', data, seg)[0] == 126
        assert unpack_from('>H', data, seg+stride+2)[0] == 32
        assert unpack_from('>H', data, seg+3*stride+2)[0] == 0
        delta = unpack_from('>h', data, seg+2*stride+2)[0]
        page = pak.page_read(read(head, 56, 'II'), 9*144)
        record = page[3*144:4*144]
        assert read(record, 8, 'H')[0] == 19
        source = pak.page_read(read(record, 128, 'II'), 48)
        glyphs = pak.page_read(read(record, 120, 'II'), 48*36)
        texture = pak.assets[read(head, 72, 'Q')[0]]
        w, h = read(head, 4, 'HH')
        assert texture.kind == 'txtr' and (w, h) == (8192, 3904)
        sdf = Image.frombytes('L', (w, h), pak.page_read(texture.data, w*h))
        threshold = round(255*read(record, 40, 'f')[0])
        masks = []
        for code in range(48, 58):
            gid = code + delta
            assert source[gid] == 7
            u, v = read(glyphs, 36*gid+12, 'ff')
            x, y = round(u*w), round(v*h)
            # UV anchors the lower left. Keep a border around the 40px/em ink.
            tile = sdf.crop((x-2, y-25, x+21, y+3))
            field = tile.resize((736, 896), Image.Resampling.BICUBIC)
            mask = field.point(lambda value: 255 if value >= threshold else 0)
            masks.append(mask.crop(mask.getbbox()))
        return masks


def atlas():
    masks = digit_masks()
    # Preserve relative glyph widths, including the narrower one. The PS
    # maps this 104 x 192 ink box to the physical aspect of the sight.
    core = Image.new('L', (W, H))
    width, height = max(m.width for m in masks), max(m.height for m in masks)
    for i, mask in enumerate(masks):
        size = round(416 * mask.width / width), round(768 * mask.height / height)
        cell = Image.new('L', (512, 1024))
        cell.paste(mask.resize(size, Image.Resampling.LANCZOS),
                   ((512-size[0])//2, (1024-size[1])//2))
        core.paste(cell.resize((128, 256), Image.Resampling.LANCZOS),
                   (128*(i%4), 256*(i//4)))
    glow = core.filter(ImageFilter.GaussianBlur(5))
    raw = Image.merge('LA', (core, glow)).tobytes()
    return lz4.block.compress(raw, store_size=False)


def clip(poly, axis, edge, sign):
    result = []
    for a, b in zip(poly[-1:] + poly[:-1], poly):
        inside = sign*(b[axis]-edge) >= 0
        if inside != (sign*(a[axis]-edge) >= 0):
            result.append(a + (b-a)*((edge-a[axis])/(b[axis]-a[axis])))
        if inside:
            result.append(b)
    return result


def geometry():
    bones, meshes = model(False)
    assert bones[0].startswith(b'def_c_base')
    n, count, _, buf = meshes[2]
    pos = np.frombuffer(buf, '<f4', n*17).reshape(n, 17)
    tris = np.frombuffer(buf, '<u4', count, n*68).reshape(-1, 3)
    p0 = np.array([-.35809299, 5.38496208, .64234066])
    d = np.array([-.35809299, 5.66953468, .76425743]) - p0
    d /= np.linalg.norm(d)
    ns = np.array([0, .45864292, -.88862066])
    verts, indices = {}, []
    for tri in tris[np.r_[633:637, 641:657]]:
        assert not pos[tri, 14].any()
        poly = []
        for p in pos[tri, :3].astype(float):
            u = (.35809299-p[0])/.71618599
            v_full = .5*(1-(p-p0)@d/.30958886)
            poly.append(np.r_[p, u, v_full])
        for plane in [(3, 0, 1), (3, 1, -1), (4, 0, 1), (4, .5, -1)]:
            poly = clip(poly, *plane)
        face = []
        for p in poly:
            vertex = tuple(np.round(np.r_[p[:3]+.010*ns, p[3], 2*p[4], 0], 8))
            face.append(verts.setdefault(vertex, len(verts)))
        for i in range(2, len(face)):
            indices.extend((face[0], face[i-1], face[i]))
    assert 0 < len(verts) < 65536 and indices
    return verts, indices


def main():
    data = atlas()
    verts, idx = geometry()
    out = f"""// Generated by plugin/pbr/r99_ammo_assets.py
#pragma once
#define R99_AMMO_ATLAS_W {W}
#define R99_AMMO_ATLAS_H {H}
#define R99_AMMO_VERTS {len(verts)}
#define R99_AMMO_TRIS {len(idx)//3}
static const float r99_ammo_verts[][6]={{
"""
    for v in verts:
        out += '    {' + ','.join(f'{x:.8f}f' for x in v) + '},\n'
    out += '};\nstatic const unsigned short r99_ammo_idx[]={\n    '
    out += ','.join(map(str, idx)) + '\n};\n' + array('r99_ammo_lz4', data)
    path = SRC / 'r99_ammo_display_assets.h'
    if '--check' in sys.argv:
        if path.read_text('ascii') != out:
            raise SystemExit(f'Stale assets: {path}')
    else:
        path.write_text(out, encoding='ascii', newline='\n')
    print(f'R99 ammo: {len(verts)} vertices, {len(idx)//3} triangles, {len(data)} bytes LZ4')


if __name__ == '__main__':
    main()
