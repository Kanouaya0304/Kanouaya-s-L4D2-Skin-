"""Bake Apex wpn_muzzleflash_smg_FP textures + AlphaBlend smoke ps_3_0 shader into plugin/src/r99_muzzle_assets.h.
Run with: py -3.13 -B plugin/pbr/r99_muzzle_assets.py
Strictly reads resident TXTR assets from local Apex common.rpak; never modifies flatline assets or CSOs.
"""
import ctypes as c
import struct
import sys
from pathlib import Path
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
SRC_OUT = ROOT / "plugin/src/r99_muzzle_assets.h"
sys.path.insert(0, str(ROOT.parent / "l4d2_apex_flatline_toptier/stage4/work/v0.8.0/efct_audit"))
from rpak import RPak, PAK

# Resident TXTR GUIDs referenced by wpn_muzzleflash_smg_FP (0x6654ff2fa95e0ff6) materials:
GUID_CORE_CARD  = 0x2DF045A5F08A9231  # flash_core_card_add_ptcs (128x256 x4, R8G8B8A8)
GUID_CLOUD_CARD = 0xD5E0756E6E0A3661  # flash_cloud_card_add_ptcu (512x512, R8)
GUID_FLASH_LUT  = 0xC4C00B9C06361618  # muzzle flash color LUT (256x16, R8G8B8A8)
GUID_SPARK      = 0xDB09E23099057557  # particle_spark_ptcs (32x64, BC1)
GUID_SMOKE      = 0xE16DB8CFB975BC77  # smoke_charge02_LP_DB4_ptcu (256x256 x32, R8)
GUID_SMOKE_LUT  = 0x615F785F066D7436  # smoke_charge02 ramp LUT (256x16, BC1)

SMOKE_PS_HLSL = """
sampler2D tex0 : register(s0);
float4 cGlobal : register(c0); // .y = opacity scale
float4 main(float4 uv : TEXCOORD0, float4 parm : TEXCOORD1, float4 col : TEXCOORD2) : COLOR0 {
    float4 s = tex2D(tex0, uv.xy);
    return float4(s.rgb * col.rgb, saturate(s.a * col.a * cGlobal.y));
}
"""


def compile_ps30(hlsl: str) -> bytes:
    P = c.c_void_p

    def blob(b):
        table = c.cast(b, c.POINTER(c.POINTER(P)))[0]
        addr = c.WINFUNCTYPE(P, P)(table[3])(b)
        size = c.WINFUNCTYPE(c.c_size_t, P)(table[4])(b)
        return c.string_at(addr, size)

    result, err = P(), P()
    code = hlsl.encode("utf-8")
    hr = c.WinDLL("d3dcompiler_47").D3DCompile(
        code, c.c_size_t(len(code)), None, None, None, b"main",
        b"ps_3_0", (1 << 18) | (1 << 15), 0, c.byref(result), c.byref(err)
    )
    if hr:
        raise RuntimeError(blob(err).decode("utf-8", "replace") if err else f"hr=0x{hr:08X}")
    return blob(result)


def decode_bc1(data: bytes, w: int, h: int) -> np.ndarray:
    out = np.zeros((h, w, 4), dtype=np.uint8)
    bw, bh = (w + 3) // 4, (h + 3) // 4
    pos = 0
    for by in range(bh):
        for bx in range(bw):
            c0, c1, bits = struct.unpack_from("<HHI", data, pos)
            pos += 8

            def rgb565(v: int):
                return (((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31, 255)

            p = [rgb565(c0), rgb565(c1)]
            if c0 > c1:
                p.append(tuple((2 * p[0][i] + p[1][i]) // 3 for i in range(3)) + (255,))
                p.append(tuple((p[0][i] + 2 * p[1][i]) // 3 for i in range(3)) + (255,))
            else:
                p.append(tuple((p[0][i] + p[1][i]) // 2 for i in range(3)) + (255,))
                p.append((0, 0, 0, 0))
            for y in range(4):
                for x in range(4):
                    if by * 4 + y < h and bx * 4 + x < w:
                        out[by * 4 + y, bx * 4 + x] = p[(bits >> (2 * (y * 4 + x))) & 3]
    return out


def align16(n: int) -> int:
    return (n + 15) & ~15


def read_txtr(rp: RPak, guid: int):
    a = rp.assets[guid]
    assert a.kind == "txtr"
    h = rp.page_read(a.head, a.head_size)
    fmt, w, ht, depth, arr = struct.unpack_from("<HHHHH", h, 8)
    res, normal, opt = h[24:27]
    assert normal == 0 and opt == 0 and res >= 1

    def msz(m: int) -> int:
        mw, mh = max(1, w >> m), max(1, ht >> m)
        if fmt == 32:
            b = mw * mh * 4
        elif fmt == 53:
            b = mw * mh
        elif fmt == 1:
            b = max(8, ((mw + 3) // 4) * ((mh + 3) // 4) * 8)
        else:
            raise ValueError(f"unsupported fmt {fmt}")
        return align16(b)

    total = sum(arr * msz(m) for m in range(res))
    raw = rp.page_read(a.data, total)
    top_sz = msz(0)
    top = raw[-arr * top_sz:]
    slices = []
    for s in range(arr):
        chunk = top[s * top_sz:(s + 1) * top_sz]
        if fmt == 32:
            slices.append(np.frombuffer(chunk[:w * ht * 4], np.uint8).reshape(ht, w, 4))
        elif fmt == 53:
            slices.append(np.frombuffer(chunk[:w * ht], np.uint8).reshape(ht, w))
        elif fmt == 1:
            slices.append(decode_bc1(chunk, w, ht))
    return slices


def lz4_raw(s: bytes) -> bytes:
    """Raw LZ4 block compatible with pbr_decode / r99_muzzle_decode."""
    out = bytearray()
    seen = {}
    i = start = 0

    def ext(v: int):
        if v >= 15:
            v -= 15
            out.extend(b"\xff" * (v // 255))
            out.append(v % 255)

    while i <= len(s) - 12:
        key = s[i:i + 4]
        j = seen.get(key)
        seen[key] = i
        if j is None or i - j > 65535:
            i += 1
            continue
        k = 4
        while i + k < len(s) - 5 and s[j + k] == s[i + k]:
            k += 1
        m = i - start
        out.append(min(m, 15) * 16 + min(k - 4, 15))
        ext(m)
        out.extend(s[start:i])
        out.extend((i - j).to_bytes(2, "little"))
        ext(k - 4)
        for h in range(i + 1, i + k):
            seen[s[h:h + 4]] = h
        start = i = i + k
    m = len(s) - start
    out.append(min(m, 15) * 16)
    ext(m)
    out.extend(s[start:])
    return bytes(out)


def to_bgra_bytes(rgba: np.ndarray) -> bytes:
    assert rgba.ndim == 3 and rgba.shape[2] == 4
    return rgba[:, :, [2, 1, 0, 3]].astype(np.uint8).tobytes()


def colorize_add(mask_u8: np.ndarray, lut: np.ndarray) -> np.ndarray:
    """Apply Apex muzzle color LUT + mask intensity (pre-multiplied for additive blending)."""
    m = mask_u8.astype(np.float32) / 255.0
    rgb = np.clip(lut[mask_u8] * m[:, :, None] * 255.0, 0.0, 255.0).astype(np.uint8)
    out = np.zeros((*mask_u8.shape, 4), dtype=np.uint8)
    out[:, :, :3] = rgb
    out[:, :, 3] = mask_u8
    return out


def format_u8(name: str, data: bytes) -> str:
    lines = [f"static const unsigned char {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 24):
        lines.append("    " + ",".join(str(b) for b in data[i:i + 24]) + ",")
    lines.append("};\n")
    return "\n".join(lines)


def format_u32(name: str, raw: bytes) -> str:
    assert len(raw) % 4 == 0
    words = struct.unpack(f"<{len(raw) // 4}I", raw)
    lines = [f"static const uint32_t {name}[{len(words)}] = {{"]
    for i in range(0, len(words), 8):
        lines.append("    " + ", ".join(f"0x{w:08x}u" for w in words[i:i + 8]) + ",")
    lines.append("};\n")
    return "\n".join(lines)


def main():
    with RPak(PAK) as rp:
        core_slices = read_txtr(rp, GUID_CORE_CARD)
        cloud_raw = read_txtr(rp, GUID_CLOUD_CARD)[0]
        flash_lut = read_txtr(rp, GUID_FLASH_LUT)[0].mean(axis=0)[:, :3].astype(np.float32) / 255.0
        spark_raw = read_txtr(rp, GUID_SPARK)[0]
        smoke_slices = read_txtr(rp, GUID_SMOKE)
        smoke_lut = read_txtr(rp, GUID_SMOKE_LUT)[0].mean(axis=0)[:, :3].astype(np.float32) / 255.0

    # 1. Finger atlas: 256x256 containing 4 vertical flame cards (each 64x256 -> preserves 1:2 aspect ratio).
    finger_atlas = np.zeros((256, 256, 4), dtype=np.uint8)
    for i in range(4):
        colored = colorize_add(core_slices[i][:, :, 0], flash_lut)
        resized = np.array(Image.fromarray(colored, "RGBA").resize((64, 256), Image.Resampling.LANCZOS))
        finger_atlas[:, i * 64:(i + 1) * 64, :] = resized

    # 2. Base cloud: 128x128 from 512x512 flash_cloud_card + flash_lut.
    base_colored = colorize_add(cloud_raw, flash_lut)
    base_128 = np.array(Image.fromarray(base_colored, "RGBA").resize((128, 128), Image.Resampling.LANCZOS))

    # 3. Spark streak: 64x64 (32x64 particle_spark centered horizontally with soft pad so CLAMP never bleeds).
    spark_64 = np.zeros((64, 64, 4), dtype=np.uint8)
    spark_luma = spark_raw[:, :, :3].max(axis=2)
    spark_rgba = np.zeros((64, 32, 4), dtype=np.uint8)
    spark_rgba[:, :, :3] = spark_raw[:, :, :3]
    spark_rgba[:, :, 3] = spark_luma
    spark_64[:, 16:48, :] = spark_rgba

    # 4. Smoke atlas: 256x256 2x2 grid from 4 well-spaced frames of smoke_charge02 (0, 8, 16, 24) + smoke_lut.
    smoke_atlas = np.zeros((256, 256, 4), dtype=np.uint8)
    for idx, si in enumerate((0, 8, 16, 24)):
        sm = smoke_slices[si]
        rgb = np.clip(smoke_lut[sm] * 255.0, 0.0, 255.0).astype(np.uint8)
        tile = np.zeros((256, 256, 4), dtype=np.uint8)
        tile[:, :, :3] = rgb
        tile[:, :, 3] = sm
        t128 = np.array(Image.fromarray(tile, "RGBA").resize((128, 128), Image.Resampling.LANCZOS))
        gx, gy = (idx & 1) * 128, (idx >> 1) * 128
        smoke_atlas[gy:gy + 128, gx:gx + 128, :] = t128

    finger_lz4 = lz4_raw(to_bgra_bytes(finger_atlas))
    base_lz4 = lz4_raw(to_bgra_bytes(base_128))
    spark_lz4 = lz4_raw(to_bgra_bytes(spark_64))
    smoke_lz4 = lz4_raw(to_bgra_bytes(smoke_atlas))
    smoke_ps = compile_ps30(SMOKE_PS_HLSL)

    header = [
        "/* Generated by plugin/pbr/r99_muzzle_assets.py from Apex wpn_muzzleflash_smg_FP (0x6654ff2fa95e0ff6). */",
        "#ifndef R99_MUZZLE_ASSETS_H",
        "#define R99_MUZZLE_ASSETS_H",
        "",
        "#include <stdint.h>",
        "",
        "enum {",
        "    R99_MUZZLE_FINGER_SIZE = 256,",
        "    R99_MUZZLE_BASE_SIZE = 128,",
        "    R99_MUZZLE_SPARK_SIZE = 64,",
        "    R99_MUZZLE_SMOKE_SIZE = 256,",
        "};",
        "",
        format_u32("r99_muzzle_smoke_ps30_cso", smoke_ps),
        format_u8("r99_muzzle_finger_lz4", finger_lz4),
        format_u8("r99_muzzle_base_lz4", base_lz4),
        format_u8("r99_muzzle_spark_lz4", spark_lz4),
        format_u8("r99_muzzle_smoke_lz4", smoke_lz4),
        "#endif",
        "",
    ]
    SRC_OUT.write_text("\n".join(header), encoding="ascii")
    print(
        f"Wrote {SRC_OUT.name}: ps={len(smoke_ps)}B, "
        f"finger={len(finger_lz4)}B, base={len(base_lz4)}B, "
        f"spark={len(spark_lz4)}B, smoke={len(smoke_lz4)}B, "
        f"total_lz4={len(finger_lz4)+len(base_lz4)+len(spark_lz4)+len(smoke_lz4)}B"
    )


if __name__ == "__main__":
    main()
