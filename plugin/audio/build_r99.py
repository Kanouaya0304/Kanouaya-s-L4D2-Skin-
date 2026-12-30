"""Build kanouaya_r99_sfx.ksfx from Apex Legends Miles v50 bank recipes (NumPy, SciPy)."""
from pathlib import Path
import struct
import numpy as np
from scipy import ndimage
from scipy.interpolate import CubicSpline
from scipy.io import wavfile
from scipy.signal import resample_poly

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RAW = ROOT / 'stage0/raw_audio/decoded_wav'
FIRE_RAW = ROOT / 'stage0/raw_audio/fire_wav'
PACK = ROOT / 'release_v1/bin/neko/plugins/kanouaya_r99/audio/kanouaya_r99_sfx.ksfx'
RATE = 44100
MAGIC = b'KNR99S04'
NAMES = (
    'inspect', 'deploy', 'clip_out', 'clip_in', 'clip_locked',
    'slide_back', 'slide_forward', 'optic_1x', 'optic_drop',
    'la_rattle_0', 'la_rattle_1', 'la_rattle_2', 'la_rattle_3',
    'la_pop_0', 'la_pop_1', 'la_pop_2', 'la_pop_3',
    'empty_tail', 'stop_tail_0', 'la_trigger',
    'shot_first_0', 'shot_first_1', 'shot_first_2',
    'loop_0', 'loop_1', 'stop_tail_1',
    'evo_p1_atk_01', 'evo_p1_atk_02', 'evo_p2_atk_01', 'evo_p2_atk_02',
    'evo_p3_atk_01', 'evo_p3_atk_02',
    'evo_p1_tail_01', 'evo_p1_tail_02', 'evo_p2_tail_01', 'evo_p2_tail_02',
    'evo_p3_tail_01', 'evo_p3_tail_02', 'evo_p3_tail_03',
)

# Flatline-identical 4x oversampled stereo-linked soft-knee peak protection.
OVERSAMPLE = 4
LIMITER_RADIUS = round(0.00005 * RATE * OVERSAMPLE)
MASTER_KNEE_DB = -1.0
MASTER_PEAK_DB = -0.30
TRUE_PEAK_LIMIT_DB = -0.02


def db(val):
    return 10.0 ** (val / 20.0)


def dbfs(amp):
    return float(20.0 * np.log10(amp)) if amp > 0 else -999.0


def peak(x):
    return float(np.max(np.abs(x)))


def safe(x, target_peak=0.95):
    p = peak(x)
    if not np.isfinite(p) or p == 0:
        raise ValueError('empty or non-finite audio')
    return x * (target_peak / p) if p > target_peak else x


def load_raw(name, folder=RAW):
    """Load dry WAV at 44.1 kHz stereo, preserving true float32 dynamics."""
    rate, wave = wavfile.read(folder / (name + '.wav'))
    if rate not in (44100, 48000) or wave.dtype not in (np.int16, np.float32):
        raise ValueError(name)
    x = wave.astype(np.float64)
    if wave.dtype == np.int16:
        x /= 32768.0
    if x.ndim == 1:
        x = np.repeat(x[:, None], 2, axis=1) / np.sqrt(2.0)
    if x.shape[1] != 2:
        raise ValueError(name)
    if rate == 48000:
        x = resample_poly(x, 147, 160, axis=0)
    return x


def pitch_shift(x, semitones):
    """Exact Miles-style playback-rate pitch shift (2^(st/12)) via cubic spline."""
    if abs(semitones) < 1e-6:
        return x.copy()
    ratio = 2.0 ** (semitones / 12.0)
    n_in = len(x)
    n_out = max(1, int(round(n_in / ratio)))
    t_in = np.arange(n_in, dtype=np.float64)
    t_out = np.linspace(0.0, n_in - 1.0, n_out)
    out = np.empty((n_out, x.shape[1]), dtype=np.float64)
    for ch in range(x.shape[1]):
        out[:, ch] = CubicSpline(t_in, x[:, ch], bc_type='natural')(t_out)
    return out


def mix_layers(layers, min_len=0):
    total = max([min_len] + [start + len(buf) for start, buf, _ in layers])
    out = np.zeros((total, 2), dtype=np.float64)
    for start, buf, gain in layers:
        out[start:start + len(buf)] += buf * gain
    return out


def fade_out(x, fade_ms=70):
    y = x.copy()
    fo = min(len(y), int(RATE * fade_ms / 1000))
    if fo > 0:
        t = np.linspace(0.0, np.pi * 0.5, fo)
        y[-fo:] *= (np.cos(t) ** 2)[:, None]
    return y


def center_dc(x):
    """Remove DC offset over the active span without adding a floor to silent tails."""
    y = x.copy()
    active = np.flatnonzero(np.any(y != 0, axis=1))
    if not len(active):
        return y
    first, last = int(active[0]), int(active[-1])
    seg = y[first:last + 1]
    w = np.ones((len(seg), 1), dtype=np.float64)
    ramp = min(round(0.020 * RATE), len(seg) // 2)
    if ramp > 0:
        r = (0.5 - 0.5 * np.cos(np.linspace(0.0, np.pi, ramp)))[:, None]
        w[:ramp] = r
        w[-ramp:] = r[::-1]
    seg -= w * (seg.sum(axis=0) / w.sum())
    return y


def soft_knee_master(x, drive_db, base_gain_db=0.0):
    """4x oversampled stereo-linked soft-knee peak protection matching Flatline."""
    y = center_dc(x) * db(base_gain_db)
    oversampled = resample_poly(y, OVERSAMPLE, 1, axis=0)
    env = ndimage.maximum_filter1d(np.max(np.abs(oversampled), axis=1), 2 * LIMITER_RADIUS + 1)
    in_gain = db(drive_db)
    driven = env * in_gain
    ceiling = db(MASTER_PEAK_DB)
    knee = db(MASTER_KNEE_DB)
    width = ceiling - knee
    over = np.maximum(driven - knee, 0.0)
    target = (driven - over) + width * over / (width + over)
    red = np.divide(target, driven, out=np.ones_like(driven), where=driven > 0)
    red = ndimage.uniform_filter1d(red, 2 * (LIMITER_RADIUS // 2) + 1)
    np.minimum(red, 1.0, out=red)
    rendered = y * (in_gain * red)[::OVERSAMPLE, None]

    # Spend residual DC correction only on energetic samples.
    residual = rendered.sum(axis=0)
    weights = np.where(rendered * residual > 0, rendered ** 2, 0.0)
    energy = weights.sum(axis=0)
    corr = np.divide(residual, energy, out=np.zeros_like(energy), where=energy > 0)
    rendered -= weights * corr
    return rendered


def master_group(clips_list, drive_db):
    """Master linked cues with one common base gain + drive, preserving Apex balance."""
    ref_peak = max(peak(c) for c in clips_list)
    base_gain_db = MASTER_PEAK_DB - dbfs(ref_peak)
    limited = [soft_knee_master(c, drive_db, base_gain_db) for c in clips_list]
    out_peak = max(peak(c) for c in limited)
    out_gain_db = MASTER_PEAK_DB - dbfs(out_peak)
    true_peak_db = max(dbfs(peak(resample_poly(c, OVERSAMPLE, 1, axis=0))) for c in limited)
    safety_db = min(0.0, TRUE_PEAK_LIMIT_DB - true_peak_db - out_gain_db)
    scale = db(out_gain_db + safety_db)
    return [c * scale for c in limited]


def make_seamless_loop_n(takes, xf_ms=14.0):
    """Join N valley-trimmed takes into a click-free circularly loopable stereo bed."""
    xf = min(min(len(c) for c in takes) // 4, int(round(xf_ms * RATE / 1000.0)))
    t = np.linspace(0.0, np.pi * 0.5, xf)[:, None]
    fa, fb = np.cos(t) ** 2, np.sin(t) ** 2
    out = takes[0].copy()
    for c in takes[1:]:
        out = np.vstack([out[:-xf], out[-xf:] * fa + c[:xf] * fb, c[xf:]])
    head = out[:xf] * fb + out[-xf:] * fa
    return np.vstack([head, out[xf:-xf]])


def slice_dry_pulses(x, min_gap_ms, post_ms, n_pick=4, skip_first=2):
    mono = x.mean(axis=1)
    env = np.sqrt(np.convolve(mono * mono, np.ones(66) / 66, mode='same'))
    thr = env.max() * 0.35
    pks = []
    i = 0
    while i < len(env):
        if env[i] > thr:
            j = min(len(env), i + int(0.025 * RATE))
            p = i + int(np.argmax(env[i:j]))
            pks.append(p)
            i = p + int(min_gap_ms * RATE / 1000.0)
        else:
            i += 1
    post = int(post_ms * RATE / 1000.0)
    cands = pks[skip_first:-2]
    step = max(1, len(cands) // n_pick)
    pulses = []
    for idx in range(0, len(cands), step):
        if len(pulses) >= n_pick:
            break
        p = cands[idx]
        lo = max(0, p - int(0.010 * RATE))
        onset = lo + int(np.argmin(env[lo:p]))
        seg = x[onset:min(len(x), p + post)].copy()
        fi = min(len(seg), int(0.0015 * RATE))
        seg[:fi] *= (0.5 - 0.5 * np.cos(np.linspace(0.0, np.pi, fi)))[:, None]
        fo = min(len(seg), int(0.006 * RATE))
        seg[-fo:] *= (0.5 + 0.5 * np.cos(np.linspace(0.0, np.pi, fo)))[:, None]
        pulses.append(seg)
    assert len(pulses) == n_pick
    return pulses


def gunfire_clips():
    """R-99 Plan 02 gunfire + low-ammo clips calibrated to Flatline WASAPI loudness."""
    singles = [load_raw(f'r99_rec_single_0{k}', FIRE_RAW) for k in (1, 2, 3, 4)]
    c0 = load_raw('r99_rec_loop_089_c0', FIRE_RAW)
    c1 = load_raw('r99_rec_loop_089_c1', FIRE_RAW)
    c2 = load_raw('r99_rec_loop_089_c2', FIRE_RAW)
    empty_raw = load_raw('r99_rec_empty_tail', FIRE_RAW)

    # First-shot / single-shot variants (1.0x unstretched) + 2 non-empty stop-tail variants.
    # Master together with +1.8 dB gentle drive so single shots sit balanced next to Flatline.
    tail_off = int(0.045 * RATE)
    stop_tails_raw = []
    for s in (singles[2], singles[3]):
        tl = s[tail_off:].copy() * db(-1.5)
        fi = int(0.012 * RATE)
        tl[:fi] *= (0.5 - 0.5 * np.cos(np.linspace(0.0, np.pi, fi)))[:, None]
        stop_tails_raw.append(tl)

    # Continuous 0.8889x valley-locked 3-cluster circular loops (~3.235s > 50-rd mag 3.125s!).
    loop0_raw = make_seamless_loop_n([c0, c1, c2], xf_ms=14.0)
    loop1_raw = make_seamless_loop_n([c2, c1, c0], xf_ms=14.0)

    # Master all gunfire bodies together with one common gain so first-shot -> loop -> tail
    # keeps the exact relative loudness measured in real Apex gameplay!
    gun_mastered = master_group(
        [singles[0], singles[1], singles[2], loop0_raw, loop1_raw,
         stop_tails_raw[0], stop_tails_raw[1], empty_raw],
        drive_db=1.8,
    )
    shot_f0, shot_f1, shot_f2, loop0, loop1, stop0, stop1, empty_tail = gun_mastered

    # R-99 official dry low-ammo layers from general.mbnk (1.0x unstretched).
    rattle_src = load_raw('Wpn_R97_1p_WpnFire_Loop_LowAmmo_1ch_v1_01', FIRE_RAW)
    pop_src = load_raw('Wpn_ProwlerPDW_3p_WpnFire_LowAmmo_Pop_1ch_v1_01', FIRE_RAW)
    trig_src = load_raw('wpn_lowammo_rifle5_triggera_2ch_v1_01', FIRE_RAW)

    rattles = [safe(c * (db(-3.0) / peak(c)), db(MASTER_PEAK_DB))
               for c in slice_dry_pulses(rattle_src, 35, 52.0, 4, 2)]
    pops = [safe(c * (db(-3.0) / peak(c)), db(MASTER_PEAK_DB))
            for c in slice_dry_pulses(pop_src, 55, 58.0, 4, 2)]
    la_trig = master_group([trig_src], drive_db=1.5)[0]

    return (
        *rattles, *pops, empty_tail, stop0, la_trig,
        shot_f0, shot_f1, shot_f2, loop0, loop1, stop1,
    )


def evo_peaks(stems):
    # Measure complete zero-aligned pairs, including the longer layer's decay.
    sample = true = 0.0
    for base, tails in ((0, 2), (2, 2), (4, 3)):
        for atk in stems[base:base + 2]:
            for tail in stems[6 + base:6 + base + tails]:
                pair = mix_layers([(0, atk, 1.), (0, tail, 1.)])
                sample = max(sample, peak(pair))
                true = max(true, peak(resample_poly(pair, OVERSAMPLE, 1, axis=0)))
    return sample, true


def evo_clips():
    raw = []
    for name in NAMES[26:]:
        _, phase, layer, take = name.split('_')
        src = f'R99_Outurbana_ReactiveFX_Phase{phase[1]}_{layer.title()}_2ch_v1_{take}'
        raw.append(fade_out(center_dc(load_raw(src)), 60))
    sample, true = evo_peaks(raw)
    # One linear gain for all phases and both selectors; reserve float32 rounding margin.
    gain = min(1. / max(map(peak, raw)), db(MASTER_PEAK_DB) / sample,
               db(min(MASTER_PEAK_DB, TRUE_PEAK_LIMIT_DB)) / true) * (1. - 1e-6)
    print(f'Evo shared gain: {gain:.9f} ({dbfs(gain):+.4f} dB)')
    return tuple(x * gain for x in raw)


def clips():
    def r97(part):
        return load_raw('wpn_r97_reload_' + part + '_2ch_v1_01')

    # Exact Apex Legends general.mbnk Miles v50 recipes (verified against both
    # real Apex recordings: 08.35.39.03.mp4 and 08.34.11.02.mp4).
    # All 5 reload events have 0x10 = +6.0 dB except handgrab (+3.0 dB = -3 dB rel).

    # 1. wpn_r97_reload_pullmag:
    #    act[1] pullmag_fr6 (-18.0 dB), act[2] Foley_Holster_Plastic_Draw_C (0.0 dB).
    #    Trim pullmag_fr6 tail cleanly at 0.95 s (before ClipIn at +1.036 s) starting from t=0.
    pull_main = fade_out(r97('pullmag_fr6')[:int(0.95 * RATE)], 70)
    raw_pull = mix_layers([
        (0, pull_main, db(-18.0)),
        (0, load_raw('Foley_Holster_Plastic_Draw_C_1ch_v1_06'), db(0.0)),
    ])

    # 2. wpn_r97_reload_insertmag:
    #    act[1] insertmag_fr42 (-12.8 dB),
    #    act[2] Foley_Holster_Plastic_Draw_B (+3.0 st fixed, 0.0 dB),
    #    act[3] Foley_M4_Clicks_Medium_1ch_v1_05 (+3.0 st fixed, 0.0 dB, +56 ms delay).
    raw_insert = mix_layers([
        (0, r97('insertmag_fr42'), db(-12.8)),
        (0, pitch_shift(load_raw('Foley_Holster_Plastic_Draw_B_1ch_v1_04'), 3.0), db(0.0)),
        (round(0.056 * RATE), pitch_shift(load_raw('Foley_M4_Clicks_Medium_1ch_v1_05'), 3.0), db(0.0)),
    ])

    # 3. wpn_r97_reload_handgrab:
    #    act[1] handgrab_fr53 (-12.8 dB) with 0x10 = +3 dB (-3 dB vs other 4 reload events).
    raw_grab = r97('handgrab_fr53') * db(-15.8)

    # 4. wpn_r97_reload_chargeback:
    #    act[1] chargeback_fr56 (-18.0 dB), act[2] Foley_M4_Dryfire_1ch_v1_04 (-6.0 dB).
    raw_back = mix_layers([
        (0, r97('chargeback_fr56'), db(-18.0)),
        (0, load_raw('Foley_M4_Dryfire_1ch_v1_04'), db(-6.0)),
    ])

    # 5. wpn_r97_reload_chargeforward:
    #    act[1] chargeforward_fr60 (-12.0 dB), act[2] Foley_M4_Dryfire_1ch_v1_06 (-6.0 dB).
    raw_fwd = mix_layers([
        (0, r97('chargeforward_fr60'), db(-12.0)),
        (0, load_raw('Foley_M4_Dryfire_1ch_v1_06'), db(-6.0)),
    ])

    # Master all 5 reload cues together (+4.5 dB soft-knee drive) so slide_forward
    # matches Flatline's -0.30 dBFS / ~-13.5 dB active RMS while preserving Apex's
    # exact relative loudness across pullmag, insertmag, handgrab, chargeback, chargeforward.
    clip_out, clip_in, clip_locked, back, forward = master_group(
        [raw_pull, raw_insert, raw_grab, raw_back, raw_fwd], drive_db=4.5
    )

    # 6. deploy = Apex weapon_r97_equip (0x10 = 0 dB) + drawfirst.rseq (+6 dB reload events).
    #    deploy_layer emits at f1 (31 fps); detailD pulls back at f8 (+7/31) and returns f13 (+12/31).
    #    Dryfire_04 peaks at 29 ms; Dryfire_06 peaks at 39 ms.
    equip = mix_layers([
        (round(0.100 * RATE), pitch_shift(load_raw('Foley_AK47_Movement_Ups_Light_1ch_v1_01'), -3.0), db(-12.0)),
        (0, pitch_shift(load_raw('Foley_AK47_Movement_Generic_1ch_v1_01'), 3.0), db(-6.0)),
        (0, load_raw('Foley_Holster_LeatherBoxy_Holster_1ch_v1_01'), db(-26.0)),
        (0, pitch_shift(load_raw('Foley_Pistol_Movement_MagSlap_1ch_v1_01'), -4.0), db(-26.0)),
        (0, load_raw('Foley_M4_Movement_Pats_1ch_v1_01'), db(-16.0)),
    ])
    raw_deploy = mix_layers([
        (0, equip, db(0.0)),
        (0, raw_grab, db(6.0)),
        (round((7 / 31 - 0.029) * RATE), raw_back, db(6.0)),
        (round((12 / 31 - 0.039) * RATE), raw_fwd, db(6.0)),
    ])
    deploy = master_group([raw_deploy], drive_db=4.5)[0]

    # 7. Weapon_R97_Inspect: full 10.54 s take, clean 4x soft-knee mastering matching Flatline inspect.
    inspect = master_group([load_raw('Weapon_R97_Inspect_2ch_v1_01')], drive_db=5.5)[0]

    # 8-9. Optic cues (identical verified Apex stems from Flatline).
    optic_1x = safe(load_raw('optic_attach_1x', HERE), db(MASTER_PEAK_DB))
    optic_drop = safe(load_raw('optic_drop', HERE), db(MASTER_PEAK_DB))
    return (inspect, deploy, clip_out, clip_in, clip_locked,
            back, forward, optic_1x, optic_drop, *gunfire_clips(), *evo_clips())


def readback(path):
    data = path.read_bytes()
    assert struct.unpack_from('<8sIII', data) == (MAGIC, 1, RATE, len(NAMES))
    cursor = 32 * (1 + len(NAMES))
    stems = []
    for i, name in enumerate(NAMES):
        ident, n, offset, gain = struct.unpack_from('<IIIf', data, 32 * (1 + i))
        assert (ident, offset, gain) == (i, cursor, 1.) and n > 0
        x = np.frombuffer(data, '<f4', 2 * n, cursor).reshape(n, 2).astype(np.float64)
        if i >= 26:
            stems.append(x)
        pk = peak(x)
        assert np.isfinite(x).all() and 0 < pk <= 1.0
        mag = np.max(np.abs(x), axis=1)
        act = mag > pk * 0.01
        act_rms = float(np.sqrt(np.mean(x[act] ** 2))) if act.any() else 0.0
        m = x.mean(axis=1)
        w = min(441, len(m))
        rms10 = float(np.sqrt(np.convolve(m * m, np.ones(w) / w, mode='valid')).max())
        if name == 'inspect':
            assert abs(n / RATE - 10.54) < 0.005
        print(f'{name:14s} {n:6d} ({n/RATE:6.3f}s) pk={dbfs(pk):+6.2f}dB act_rms={dbfs(act_rms):+6.2f}dB rms10={dbfs(rms10):+6.2f}dB ({rms10:.4f})')
        cursor += 8 * n
    assert cursor == len(data) and len(stems) == 13
    sample, true = evo_peaks(stems)
    assert sample <= db(MASTER_PEAK_DB) and true <= db(min(MASTER_PEAK_DB, TRUE_PEAK_LIMIT_DB))
    print(f'14 pairs: sample={dbfs(sample):.6f} dBFS true={dbfs(true):.6f} dBTP dry={max(map(peak, stems)):.8f}')


if __name__ == '__main__':
    samples = clips()
    assert len(samples) == len(NAMES)
    header = struct.pack('<8sIII12x', MAGIC, 1, RATE, len(samples))
    offset = 32 * (1 + len(samples))
    for i, x in enumerate(samples):
        header += struct.pack('<IIIf16x', i, len(x), offset, 1.)
        offset += len(x) * 8
    PACK.parent.mkdir(exist_ok=True, parents=True)
    PACK.write_bytes(header + b''.join(x.astype('<f4').tobytes() for x in samples))
    readback(PACK)
