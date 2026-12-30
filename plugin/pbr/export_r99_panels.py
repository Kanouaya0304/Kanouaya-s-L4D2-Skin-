"""Export R-99 Party Starter 24-side-panel full TRS (T+R+S) reactive animations to C header."""
from pathlib import Path
import struct
import sys
import numpy as np
from scipy.spatial.transform import Rotation

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT.parent / "apex_flatline_skin_preview/scripts"))
from cast_reader import read_cast

MDL_PATH = ROOT / "stage1_v1/game/models/v_models/v_silenced_smg.mdl"
ANIM_ROOT = ROOT / "stage0/raw_anims/animseq/weapons/r97/ptpov_r99_reactive"
OUT_H = ROOT / "plugin/src/r99_panel_anim_data.h"

# Fixed-point scales (int16 range -32767..32767):
#   T: /4096 -> +-8.00 in (precision 0.00024 in; max observed 4.54 in)
#   Q: /32767 -> +-1.00 (precision 0.003 deg)
#   S: /2048 -> +-16.00 (precision 0.00049; max observed 8.51 in tr2)
T_SCALE = 4096.0
Q_SCALE = 32767.0
S_SCALE = 2048.0


def read_mdl_panels():
    mdl = MDL_PATH.read_bytes()
    boff = struct.unpack_from("<I", mdl, 160)[0]
    def read_bone(idx):
        off = boff + idx * 216
        noff = struct.unpack_from("<I", mdl, off)[0]
        par = struct.unpack_from("<i", mdl, off + 4)[0]
        pos = np.array(struct.unpack_from("<3f", mdl, off + 32), dtype=np.float64)
        quat = np.array(struct.unpack_from("<4f", mdl, off + 44), dtype=np.float64)
        p2b = np.array(struct.unpack_from("<12f", mdl, off + 96), dtype=np.float64).reshape(3, 4)
        name = mdl[off + noff:].split(b"\0")[0].decode("ascii")
        return name, par, pos, quat, p2b

    base_name, _, _, _, base_p2b = read_bone(65)
    assert base_name == "def_c_base"
    base_p2b4 = np.vstack([base_p2b, [0, 0, 0, 1]])

    panels = []
    for idx in range(66, 90):
        name, par, pos, quat, p2b = read_bone(idx)
        assert par == 65 and "side_panel" in name, (idx, name, par)
        # Verify M_bind_local * poseToBone[p] == poseToBone[65]
        m_loc = np.eye(4)
        m_loc[:3, :3] = Rotation.from_quat(quat).as_matrix()
        m_loc[:3, 3] = pos
        p2b4 = np.vstack([p2b, [0, 0, 0, 1]])
        err = np.max(np.abs(m_loc @ p2b4 - base_p2b4))
        assert err < 1e-4, f"Bone {idx} {name} bind mismatch {err}"
        panels.append((idx, name, pos, quat))
    assert len(panels) == 24
    return panels


def load_clip_trs(rel, panel_names, expected_frames):
    c = read_cast(ANIM_ROOT / rel)[0]
    a = c.of_type("anim")[0]
    fps = float(a.properties["fr"][0])
    assert abs(fps - 30.0) < 1e-3, (rel, fps)
    by_b = {}
    max_f = 0
    for cv in a.of_type("curv"):
        nn = cv.properties.get("nn", "")
        if "side_panel" not in nn:
            continue
        assert cv.properties.get("m") == "additive", (rel, nn, cv.properties.get("m"))
        kp = cv.properties.get("kp", "")
        kb = np.asarray(cv.properties.get("kb", []), dtype=int)
        kv = np.asarray(cv.properties.get("kv", []), dtype=float)
        if kb.size:
            max_f = max(max_f, int(kb.max()))
        by_b.setdefault(nn, {})[kp] = (kb, kv)
    nf = max_f + 1
    assert nf == expected_frames, f"{rel}: got {nf}, expected {expected_frames}"
    frames = np.arange(nf)
    out = np.zeros((nf, len(panel_names), 10), dtype=np.float64)
    out[:, :, 6] = 1.0  # qw = 1
    out[:, :, 7:10] = 1.0  # sx, sy, sz = 1
    for pi, name in enumerate(panel_names):
        d = by_b.get(name, {})
        for k, ax in enumerate(("tx", "ty", "tz")):
            if ax in d:
                out[:, pi, k] = np.interp(frames, d[ax][0], d[ax][1])
        if "rq" in d:
            kb, kv = d["rq"]
            for f in range(nf):
                i = int(np.searchsorted(kb, f))
                if i >= len(kb):
                    i = len(kb) - 1
                q = kv[i].copy()
                q /= np.linalg.norm(q)
                if q[3] < 0:
                    q = -q
                out[f, pi, 3:7] = q
        for k, ax in enumerate(("sx", "sy", "sz")):
            if ax in d:
                out[:, pi, 7 + k] = np.interp(frames, d[ax][0], d[ax][1])
    return out


def quantize(arr):
    q = np.empty(arr.shape, dtype=np.int16)
    t_q = np.rint(arr[..., 0:3] * T_SCALE)
    r_q = np.rint(arr[..., 3:7] * Q_SCALE)
    s_q = np.rint(arr[..., 7:10] * S_SCALE)
    assert np.all(np.abs(t_q) <= 32767) and np.all(np.abs(r_q) <= 32767) and np.all(np.abs(s_q) <= 32767)
    q[..., 0:3] = t_q.astype(np.int16)
    q[..., 3:7] = r_q.astype(np.int16)
    q[..., 7:10] = s_q.astype(np.int16)
    # Round-trip accuracy check
    rt_t = q[..., 0:3] / T_SCALE
    rt_r = q[..., 3:7] / Q_SCALE
    rt_s = q[..., 7:10] / S_SCALE
    err_t = float(np.max(np.abs(rt_t - arr[..., 0:3])))
    err_r = float(np.max(np.abs(rt_r - arr[..., 3:7])))
    err_s = float(np.max(np.abs(rt_s - arr[..., 7:10])))
    assert err_t < 0.001 and err_r < 0.001 and err_s < 0.001, (err_t, err_r, err_s)
    return q, (err_t, err_r, err_s)


def format_i16_array(name, q):
    flat = q.reshape(-1)
    lines = [f"static const int16_t {name}[{q.shape[0]}][{q.shape[1]}][10] = {{"]
    for f in range(q.shape[0]):
        lines.append("  {")
        for p in range(q.shape[1]):
            vals = ",".join(str(int(v)) for v in q[f, p])
            lines.append(f"    {{{vals}}},")
        lines.append("  },")
    lines.append("};")
    return "\n".join(lines)


def main():
    panels = read_mdl_panels()
    names = [p[1] for p in panels]
    clips = [
        ("r99_panel_idle1", "idle_reactive.rseq/idle_reactive_1.cast", 181),
        ("r99_panel_idle2", "idle_reactive.rseq/idle_reactive_2.cast", 181),
        ("r99_panel_idle3", "idle_reactive.rseq/idle_reactive_3.cast", 181),
        ("r99_panel_tr0", "reactive_transition_blend.rseq/reactive_transition_blend_0.cast", 21),
        ("r99_panel_tr1", "reactive_transition_blend.rseq/reactive_transition_blend_1.cast", 11),
        ("r99_panel_tr2", "reactive_transition_blend.rseq/reactive_transition_blend_2.cast", 26),
    ]
    parts = [
        "// Generated by plugin/pbr/export_r99_panels.py from Apex ptpov_r99_reactive/*.cast.",
        "// Order matches compiled v_silenced_smg.mdl bones 66..89 (12_L..01_L, 12_R..01_R).",
        "#pragma once",
        "#include <stdint.h>",
        "",
        "enum {",
        "    R99_PANEL_COUNT = 24,",
        "    R99_PANEL_IDLE_FRAMES = 181,",
        "    R99_PANEL_TR0_FRAMES = 21,",
        "    R99_PANEL_TR1_FRAMES = 11,",
        "    R99_PANEL_TR2_FRAMES = 26,",
        "};",
        "#define R99_PANEL_FPS 30.0f",
        "#define R99_PANEL_T_INV (1.0f / 4096.0f)",
        "#define R99_PANEL_Q_INV (1.0f / 32767.0f)",
        "#define R99_PANEL_S_INV (1.0f / 2048.0f)",
        "",
        "static const float r99_panel_bind_pos[R99_PANEL_COUNT][3] = {",
    ]
    for _, n, pos, _ in panels:
        parts.append(f"    {{{pos[0]:.7f}f, {pos[1]:.7f}f, {pos[2]:.7f}f}}, // {n}")
    parts.append("};")
    parts.append("static const float r99_panel_bind_quat[R99_PANEL_COUNT][4] = {")
    for _, n, _, quat in panels:
        parts.append(f"    {{{quat[0]:.7f}f, {quat[1]:.7f}f, {quat[2]:.7f}f, {quat[3]:.7f}f}}, // {n}")
    parts.append("};")
    parts.append("")

    total_bytes = 0
    for cname, rel, nf in clips:
        arr = load_clip_trs(rel, names, nf)
        q, errs = quantize(arr)
        total_bytes += q.nbytes
        print(f"{cname:16s}: {nf:3d}f x 24p ({q.nbytes:6d} B) max_err T={errs[0]:.5f}in Q={errs[1]:.5f} S={errs[2]:.5f}")
        parts.append(format_i16_array(cname, q))
        parts.append("")

    OUT_H.write_text("\n".join(parts) + "\n", encoding="ascii")
    print(f"Wrote {OUT_H} (total table bytes = {total_bytes})")


if __name__ == "__main__":
    main()
