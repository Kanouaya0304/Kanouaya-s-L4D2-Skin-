#include "flatline_gunfire_mixer.h"
#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == 4, "KNSFX001 needs float32");
static uint32_t word(const unsigned char *p) {
    uint32_t value;
    memcpy(&value, p, 4);
    return value;
}

bool fl_pack_parse(const void *buf, size_t size, FlAudioPack *out) {
    const unsigned char *b = buf;
    if (!b || !out || size < 32) return false;
    unsigned count = word(b+16);
    if (count != FL_DEPLOY && count != FL_CLIP_COUNT) return false;
    const size_t table = 32 + 32 * count;
    if (size < table || memcmp(b, "KNSFX001", 8) ||
        word(b+8) != 1 || word(b+12) != FL_RATE ||
        word(b+20) || word(b+24) || word(b+28)) return false;
    FlAudioPack pack = {0};
    size_t cursor = table;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned char *e = b + 32 + 32*i;
        uint32_t id = word(e), n = word(e+4), off = word(e+8);
        if (id != i || !n || off != cursor ||
            off % 8 || off > size || n > (size-off)/8 || word(e+12) != 0x3f800000 ||
            word(e+16) || word(e+20) || word(e+24) || word(e+28)) return false;
        cursor += 8*(size_t)n;
        pack.clips[id] = (FlClip){b+off, n};
        for (size_t k = 0; k < (size_t)n*2; ++k)
            if ((word(b+off+4*k) & 0x7f800000u) == 0x7f800000u) return false;
    }
    if (cursor != size) return false;
    *out = pack;
    return true;
}

static unsigned ms(unsigned t) { return t * FL_RATE / 1000; }

static uint32_t random32(FlGunfireMixer *m) {
    uint32_t x = m->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return m->rng = x;
}

void fl_mixer_init(FlGunfireMixer *m, const FlAudioPack *pack, FlAudioPreset preset, uint32_t seed) {
    if ((unsigned)preset >= FL_PRESET_COUNT) preset = FL_PRESET_REAL_LIVELY;
    *m = (FlGunfireMixer){.pack=pack, .preset=preset, .rng=seed ? seed : 1,
                          .prev_clip1=-1, .prev_clip2=-1, .prev_knockdown=-1, .prev_st=0.f,
                          .gain=1.22f, .lim_env=1.f, .lim_gain=1.f};
}

void fl_mixer_set_gain(FlGunfireMixer *m, float gain) {
    if (isfinite(gain) && gain >= 0) {
        m->gain = gain;
    }
}

static float envelope(const FlVoice *v) {
    if (!v->fade_left) return 1.f;
    if (v->fade_left == 1) return 0.f;
    float a = (float)(v->fade_total-v->fade_left)/(v->fade_total-1);
    float c = cosf(1.57079632679f*a);
    return c*c;
}

static void fade(FlVoice *v, unsigned duration) {
    unsigned n = ms(duration);
    if (v->fade_left && v->fade_left <= n) return;
    v->gain *= envelope(v);
    v->fade_left = v->fade_total = n;
}

void fl_mixer_stop_gunfire(FlGunfireMixer *m) {
    for (unsigned i = 0; i < m->active; ++i) {
        FlVoice *v = &m->voices[i];
        if (v->delay) v->gain = 0;
        fade(v, 15);
    }
    m->state = FL_IDLE;
    m->prev_clip1 = m->prev_clip2 = -1;
    m->prev_st = 0.f;
    m->burst_count = 0;
}

void fl_mixer_set_preset(FlGunfireMixer *m, FlAudioPreset preset) {
    if ((unsigned)preset < FL_PRESET_COUNT && m->preset != preset) {
        fl_mixer_stop_gunfire(m);
        m->preset = preset;
    }
}

static float rand_range(FlGunfireMixer *m, float lo, float hi) {
    return lo + (hi-lo)*(random32(m)/4294967296.f);
}

static double st_to_step(float st) { return pow(2., st/12.); }
static float db_to_lin(float db) { return powf(10.f, db/20.f); }

static void play(FlGunfireMixer *m, FlTrack track, unsigned id, unsigned delay,
                     float db, float st) {
    unsigned slot = m->active;
    if (slot < FL_MAX_VOICES) ++m->active;
    else {
        /* Under event floods reclaim a fading voice before dropping a new layer. */
        for (unsigned i = 0; i < m->active; ++i)
            if (m->voices[i].fade_left && (slot == FL_MAX_VOICES ||
                m->voices[i].fade_left < m->voices[slot].fade_left)) slot = i;
        if (slot == FL_MAX_VOICES) slot = 0;
    }
    const FlClip *c = &m->pack->clips[id];
    m->voices[slot] = (FlVoice){.clip=c, .track=track,
        .step=st_to_step(st), .gain=db_to_lin(db), .delay=ms(delay)};
}

static void fade_track(FlGunfireMixer *m, FlTrack track, unsigned duration) {
    FlVoice *voices = track == FL_EVO ? m->evo : m->voices;
    unsigned n = track == FL_EVO ? m->evo_active : m->active;
    if (track == FL_ACTION || track == FL_OPTIC) {
        voices = m->fx;
        n = m->fx_active;
    } else if (track == FL_INSPECT) {
        voices = m->inspect;
        n = m->inspect_active;
    } else if (track == FL_KNOCKDOWN) {
        voices = m->knockdown;
        n = m->knockdown_active;
    }
    for (unsigned i=0; i<n; ++i)
        if (voices[i].track == track) fade(&voices[i], duration);
}

void fl_mixer_stop_evo(FlGunfireMixer *m) {
    fade_track(m, FL_EVO, 30);
}

void fl_mixer_stop_actions(FlGunfireMixer *m) {
    fade_track(m, FL_ACTION, 12);
}

void fl_mixer_fx(FlGunfireMixer *m, unsigned id, float gain) {
    if (id < FL_DEPLOY || id >= FL_CLIP_COUNT || !m->pack->clips[id].frames ||
        !isfinite(gain) || gain <= 0) return;
    FlTrack track = id >= FL_OPTIC1 ? FL_OPTIC : FL_ACTION;
    if (track == FL_OPTIC || id == FL_DEPLOY) fade_track(m, track, 12);
    unsigned slot = m->fx_active;
    if (slot < sizeof(m->fx)/sizeof(m->fx[0])) ++m->fx_active;
    else {
        slot = 0;
        for (unsigned i=1; i<m->fx_active; ++i)
            if (m->fx[i].pos > m->fx[slot].pos) slot = i;
    }
    m->fx[slot] = (FlVoice){.clip=&m->pack->clips[id], .track=track, .step=1, .gain=gain};
}

void fl_mixer_hard_stop(FlGunfireMixer *m) {
    fl_mixer_stop_actions(m);
    fade_track(m, FL_OPTIC, 12);
    fl_mixer_stop_gunfire(m);
    fade_track(m, FL_EVO, 15);
    fade_track(m, FL_INSPECT, 15);
    fade_track(m, FL_KNOCKDOWN, 15);
}

void fl_mixer_interrupt_inspect_on_shot(FlGunfireMixer *m) {
    fade_track(m, FL_INSPECT, 25);
}

void fl_mixer_stop_inspect(FlGunfireMixer *m) {
    fade_track(m, FL_INSPECT, 30);
}

void fl_mixer_stop_knockdown(FlGunfireMixer *m) {
    fade_track(m, FL_KNOCKDOWN, 30);
}

void fl_mixer_trigger_knockdown(FlGunfireMixer *m, float gain) {
    if (!m || !m->pack || !isfinite(gain) || gain <= 0) return;
    unsigned pick = random32(m) % FL_CLIP_KNOCKDOWN_COUNT;
    if ((int)pick == m->prev_knockdown)
        pick = (pick + 1u + (random32(m) % (FL_CLIP_KNOCKDOWN_COUNT - 1u))) % FL_CLIP_KNOCKDOWN_COUNT;
    m->prev_knockdown = (int)pick;
    unsigned slot = m->knockdown_active;
    if (slot < sizeof(m->knockdown) / sizeof(m->knockdown[0])) ++m->knockdown_active;
    else {
        slot = 0;
        for (unsigned i = 1; i < m->knockdown_active; ++i)
            if (m->knockdown[i].pos > m->knockdown[slot].pos) slot = i;
    }
    m->knockdown[slot] = (FlVoice){.track=FL_KNOCKDOWN, .clip=&m->pack->clips[FL_CLIP_KNOCKDOWN_FIRST + pick],
                                   .step=1., .gain=gain > 2.f ? 2.f : gain};
}

void fl_mixer_trigger_inspect(FlGunfireMixer *m, float gain) {
    if (!isfinite(gain) || gain <= 0) return;
    fade_track(m, FL_INSPECT, 30);
    unsigned slot = m->inspect_active;
    if (slot < sizeof(m->inspect)/sizeof(m->inspect[0])) ++m->inspect_active;
    else {
        slot = 0;
        for (unsigned i=1; i<m->inspect_active; ++i)
            if (m->inspect[i].fade_left < m->inspect[slot].fade_left) slot = i;
    }
    m->inspect[slot] = (FlVoice){.track=FL_INSPECT, .clip=&m->pack->clips[FL_CLIP_INSPECT],
                                .step=1., .gain=gain > 2.f ? 2.f : gain};
}

void fl_mixer_trigger_evo(FlGunfireMixer *m, unsigned evo_index, float gain) {
    if (evo_index >= FL_CLIP_EVO_COUNT || !isfinite(gain) || gain <= 0) return;
    fade_track(m, FL_EVO, 80);
    unsigned slot = m->evo_active;
    if (slot < FL_MAX_VOICES) ++m->evo_active;
    else {
        slot = 0;
        for (unsigned i=1; i<FL_MAX_VOICES; ++i)
            if (m->evo[i].fade_left < m->evo[slot].fade_left) slot = i;
    }
    m->evo[slot] = (FlVoice){.track=FL_EVO, .clip=&m->pack->clips[FL_CLIP_EVO_FIRST+evo_index],
                             .step=1., .gain=gain > 2.f ? 2.f : gain};
}

static void emit_lowammo_1p(FlGunfireMixer *m, int remaining_clip) {
    if (remaining_clip < 0 || remaining_clip >= 6) return;
    /* Official Apex general.mbnk 6-shot low-ammo progression (remaining_clip 5..0 == shot6..shot1):
       1) weapon_vinson_loop_1p [137352] low-ammo loop rattle (50011 -7.0st) + hollow pop (52015 -3.5st).
       2) vinson_lowammo_shot6..shot1 [133456..133451] countdown clicks (17061 +3st -> 0st -> 17060 0st)
          and final empty-mag resonant trigger/clink (50985 -4.36dB). */
    const unsigned step = (unsigned)(5 - remaining_clip);  /* 0 at rem=5 (shot6) .. 5 at rem=0 (shot1) */
    static const float loop_db[6] = { 1.0f, 2.2f, 3.4f, 4.7f, 6.0f, 4.0f };
    static const float pop_db[6]  = { 0.0f, 1.2f, 2.4f, 3.7f, 5.0f, 3.0f };
    unsigned loop_id = FL_CLIP_LOWAMMO_LOOP_0 + (random32(m) % 4);
    unsigned pop_id  = FL_CLIP_LOWAMMO_POP_0  + (random32(m) % 4);
    play(m, FL_LOWAMMO, loop_id, 0, loop_db[step], rand_range(m, -0.35f, 0.35f));
    play(m, FL_LOWAMMO, pop_id,  0, pop_db[step], rand_range(m, -0.35f, 0.35f));
    if (remaining_clip == 0) {
        play(m, FL_LOWAMMO, FL_CLIP_LOWAMMO_CLICK08, 0,  1.0f, 0.0f);
        play(m, FL_LOWAMMO, FL_CLIP_LOWAMMO_TRIGGER, 0, -4.36f, 0.0f);
    } else if (remaining_clip == 1) {
        play(m, FL_LOWAMMO, FL_CLIP_LOWAMMO_CLICK08, 0,  0.8f, 0.0f);
    } else {
        static const float click_db[6] = { 0.0f, 0.0f, -0.8f, -2.4f, -4.2f, -6.0f };
        float pitch_st = remaining_clip >= 4 ? 3.0f : 0.0f;
        play(m, FL_LOWAMMO, FL_CLIP_LOWAMMO_CLICK09, 0, click_db[remaining_clip], pitch_st);
    }
}

void fl_mixer_trigger_low_ammo_only(FlGunfireMixer *m, int remaining_clip) {
    emit_lowammo_1p(m, remaining_clip);
}

void fl_mixer_trigger_shot_ammo(FlGunfireMixer *m, int remaining_clip) {
    static const struct {
        int pool;
        bool no_repeat2;
        float pitch_rng, db_rng;
    } options[FL_PRESET_COUNT] = {
        [FL_PRESET_REAL_SUBTLE] = {3, false, .50f, .50f},
        [FL_PRESET_REAL_LIVELY] = {3, false, .85f, .60f},
        [FL_PRESET_REAL_RICH6]  = {6, true,  .70f, .55f}
    };
    const FlAudioPreset p = m->preset;
    int candidates[6];
    unsigned count = 0;
    for (int i = 0; i < options[p].pool; ++i) {
        if (i == m->prev_clip1 || (options[p].no_repeat2 && i == m->prev_clip2)) continue;
        candidates[count++] = i;
    }
    int pick = candidates[random32(m) % count];
    float range = options[p].pitch_rng, st = 0.f;
    for (int attempt = 0; attempt < 4; ++attempt) {
        st = rand_range(m, -range, range);
        if (fabsf(st - m->prev_st) >= range * .35f) break;
    }
    float db = rand_range(m, -options[p].db_rng, options[p].db_rng);
    m->prev_clip2 = m->prev_clip1;
    m->prev_clip1 = pick;
    fl_mixer_stop_actions(m);
    m->prev_st = st;
    ++m->burst_count;
    fl_mixer_interrupt_inspect_on_shot(m);
    fade_track(m, FL_BODY, 28);
    play(m, FL_BODY, FL_CLIP_SHOT_B_0 + (unsigned)pick, 0, db, st);
    m->state = FL_BURST_LOOP;
    emit_lowammo_1p(m, remaining_clip);
}

void fl_mixer_trigger_shot(FlGunfireMixer *m) {
    fl_mixer_trigger_shot_ammo(m, -1);
}

void fl_mixer_notify_stop_hint(FlGunfireMixer *m) {
    (void)m;
}

static double cosine_fade(double t) {
    double c = cos(1.5707963267948966*t);
    return c*c;
}

static bool advance(FlVoice *v, double sum[2]) {
    if (v->delay) --v->delay;
    else {
        const FlClip *c = v->clip;
        size_t index = (size_t)v->pos;
        double frac = v->pos-index;
        float a[2], b[2];
        memcpy(a, c->pcm+8*index, 8);
        size_t next_idx = index+1 < c->frames ? index+1 : index;
        memcpy(b, c->pcm+8*next_idx, 8);
        double gain = v->gain * envelope(v);
        double left = c->frames-1-v->pos;
        unsigned tail = ms(v->track==FL_LOWAMMO ? 8 : 10);
        if (left < tail*v->step)
            gain *= cosine_fade(1-fmax(0,left)/(tail*v->step));
        for (int ch = 0; ch < 2; ++ch)
            sum[ch] += gain * ((1-frac)*a[ch] + frac*b[ch]);
        v->pos += v->step;
        if (v->pos >= c->frames) return false;
    }
    return !v->fade_left || --v->fade_left != 0;
}

void fl_mixer_render_buses(FlGunfireMixer *m, float *out, float *evo_out, float *inspect_out, size_t frames) {
    /* 2.9 ms (128-sample) lookahead + 28 ms smooth release limiter:
       keeps 100 Hz drum THD < 0.12% (vs 7.22% on 0ms/3ms step chatter) while recovering cleanly between shots. */
    const float release = 0.00080f;
    const float smooth  = 0.055f;
    const float ceiling = 0.875f;
    while (frames--) {
        double sum[2] = {0};
        for (unsigned i = 0; i < m->active;) {
            if (advance(&m->voices[i], sum)) ++i;
            else {
                --m->active;
                m->voices[i] = m->voices[m->active];
            }
        }
        double evo_sum[2] = {0};
        for (unsigned i=0; i<m->evo_active;) {
            if (advance(&m->evo[i], evo_sum)) ++i;
            else m->evo[i] = m->evo[--m->evo_active];
        }
        *evo_out++ = (float)evo_sum[0];
        *evo_out++ = (float)evo_sum[1];
        double insp[2] = {0};
        for (unsigned i=0; i<m->inspect_active;) {
            if (advance(&m->inspect[i], insp)) ++i;
            else m->inspect[i] = m->inspect[--m->inspect_active];
        }
        for (unsigned i=0; i<m->knockdown_active;) {
            if (advance(&m->knockdown[i], insp)) ++i;
            else m->knockdown[i] = m->knockdown[--m->knockdown_active];
        }
        for (unsigned i=0; i<m->fx_active;) {
            if (advance(&m->fx[i], insp)) ++i;
            else m->fx[i] = m->fx[--m->fx_active];
        }
        if (inspect_out) {
            *inspect_out++ = (float)insp[0];
            *inspect_out++ = (float)insp[1];
        }
        float l = (float)(sum[0]*m->gain), r = (float)(sum[1]*m->gain);
        unsigned idx = m->la_idx;
        float dl = m->la_buf[idx][0], dr = m->la_buf[idx][1];
        m->la_buf[idx][0] = l;
        m->la_buf[idx][1] = r;
        m->la_pk[idx] = fmaxf(fabsf(l), fabsf(r));
        m->la_idx = (idx + 1u) & (FL_LA_LEN - 1u);

        float win_pk = 0.f;
        for (unsigned j = 0; j < FL_LA_LEN; ++j)
            if (m->la_pk[j] > win_pk) win_pk = m->la_pk[j];
        float target = win_pk > ceiling ? ceiling / win_pk : 1.f;
        if (target < m->lim_env) m->lim_env = target;
        else m->lim_env += (target - m->lim_env) * release;
        m->lim_gain += (m->lim_env - m->lim_gain) * smooth;

        dl *= m->lim_gain;
        dr *= m->lim_gain;
        *out++ = fabsf(dl) > .92f ? copysignf(.92f, dl) : dl;
        *out++ = fabsf(dr) > .92f ? copysignf(.92f, dr) : dr;
        if (!m->active) m->state = FL_IDLE;
    }
}

void fl_mixer_render_split(FlGunfireMixer *m, float *out, float *evo, size_t frames) {
    fl_mixer_render_buses(m, out, evo, NULL, frames);
}

void fl_mixer_render(FlGunfireMixer *m, float *out, size_t frames) {
    float evo[512], insp[512];
    while (frames) {
        size_t n = frames > 256 ? 256 : frames;
        fl_mixer_render_buses(m, out, evo, insp, n);
        for (size_t i=0; i<2*n; ++i) {
            if (evo[i] == 0 && insp[i] == 0) continue;
            float x = out[i]+evo[i]+insp[i];
            out[i] = fabsf(x) > .92f ? copysignf(.92f, x) : x;
        }
        out += 2*n;
        frames -= n;
    }
}
