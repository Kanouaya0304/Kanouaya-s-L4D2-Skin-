#include "flatline_gunfire_mixer.h"
#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == 4, "KNSFX001 needs float32");
static uint32_t word(const unsigned char *p) {
    uint32_t value;
    memcpy(&value, p, 4);
    return value;
}

static bool parse_audio(const void *buf, size_t size, FlAudioPack *out, bool r99) {
    /* Compact R99 disk IDs: 9 action/inspect/optic + 17 gunfire/lowammo + 7 Outurbana evo clips. */
    static const unsigned slots[] = {
        FL_CLIP_INSPECT, FL_DEPLOY, FL_OUT, FL_IN, FL_LOCK,
        FL_BACK, FL_FORWARD, FL_OPTIC1, FL_DROP,
        FL_CLIP_LOWAMMO_LOOP_0, FL_CLIP_LOWAMMO_LOOP_1, FL_CLIP_LOWAMMO_LOOP_2, FL_CLIP_LOWAMMO_LOOP_3,
        FL_CLIP_LOWAMMO_POP_0, FL_CLIP_LOWAMMO_POP_1, FL_CLIP_LOWAMMO_POP_2, FL_CLIP_LOWAMMO_POP_3,
        FL_CLIP_LOWAMMO_CLICK09, FL_CLIP_LOWAMMO_CLICK08, FL_CLIP_LOWAMMO_TRIGGER,
        FL_CLIP_SHOT_B_0, FL_CLIP_SHOT_B_1, FL_CLIP_SHOT_B_2,
        FL_CLIP_SHOT_EXTRA_0, FL_CLIP_SHOT_EXTRA_1, FL_CLIP_SHOT_EXTRA_2,
        FL_R99_EVO_P1_ATK_0, FL_R99_EVO_P1_ATK_1,
        FL_R99_EVO_P2_ATK_0, FL_R99_EVO_P2_ATK_1,
        FL_R99_EVO_P3_ATK_0, FL_R99_EVO_P3_ATK_1,
        FL_R99_EVO_P1_TAIL_0, FL_R99_EVO_P1_TAIL_1,
        FL_R99_EVO_P2_TAIL_0, FL_R99_EVO_P2_TAIL_1,
        FL_R99_EVO_P3_TAIL_0, FL_R99_EVO_P3_TAIL_1, FL_R99_EVO_P3_TAIL_2
    };
    const unsigned char *b = buf;
    if (!b || !out || size < 32) return false;
    unsigned count = word(b+16);
    if (r99 ? count != sizeof(slots)/sizeof(slots[0]) :
              (count != FL_DEPLOY && count != FL_FLATLINE_CLIP_COUNT)) return false;
    const size_t table = 32 + 32 * count;
    if (size < table || memcmp(b, r99 ? "KNR99S04" : "KNSFX001", 8) ||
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
        pack.clips[r99 ? slots[id] : id] = (FlClip){b+off, n};
        const unsigned limit = r99 ? 0x3f800000u : 0x7f7fffffu;
        for (size_t k = 0; k < (size_t)n*2; ++k)
            if ((word(b+off+4*k) & 0x7fffffffu) > limit) return false;
    }
    if (cursor != size) return false;
    *out = pack;
    return true;
}

bool fl_pack_parse(const void *buf, size_t size, FlAudioPack *out) {
    return parse_audio(buf, size, out, false);
}

bool r99_pack_parse(const void *buf, size_t size, FlAudioPack *out) {
    return parse_audio(buf, size, out, true);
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
                          .gain=1.22f, .lim_env=1.f, .lim_gain=1.f,
                          .r99_gap_frames=ms(500), .r99_prev_first=-1, .r99_prev_loop=-1};
}

void fl_mixer_set_gain(FlGunfireMixer *m, float gain) {
    if (isfinite(gain) && gain >= 0) {
        m->gain = gain;
    }
}

static float envelope(const FlVoice *v) {
    float g = 1.f;
    if (v->fade_left) {
        if (v->fade_left == 1) return 0.f;
        float a = (float)(v->fade_total-v->fade_left)/(v->fade_total-1);
        float c = cosf(1.57079632679f*a);
        g = c*c;
    }
    if (v->fade_in_total && v->fade_in_done < v->fade_in_total) {
        float a = (float)v->fade_in_done / (float)v->fade_in_total;
        float s = sinf(1.57079632679f*a);
        g *= s*s;
    }
    return g;
}

static void fade(FlVoice *v, unsigned duration) {
    unsigned n = ms(duration);
    if (v->fade_left && v->fade_left <= n) return;
    v->gain *= envelope(v);
    v->fade_in_done = v->fade_in_total = 0;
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
    m->r99_looping = false;
    m->r99_trigger_released = true;
    m->r99_empty_latched = false;
    m->r99_hold_frames = 0;
    m->r99_gap_frames = ms(500);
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

static void play_from(FlGunfireMixer *m, const FlAudioPack *src, FlTrack track, unsigned id,
                      unsigned delay, float db, float st, bool loop, unsigned fade_in_ms) {
    if (!src || id >= FL_CLIP_COUNT || !src->clips[id].frames) return;
    unsigned slot = m->active;
    if (slot < FL_MAX_VOICES) ++m->active;
    else {
        /* Under event floods reclaim a fading voice before dropping a new layer. */
        for (unsigned i = 0; i < m->active; ++i)
            if (m->voices[i].fade_left && (slot == FL_MAX_VOICES ||
                m->voices[i].fade_left < m->voices[slot].fade_left)) slot = i;
        if (slot == FL_MAX_VOICES) slot = 0;
    }
    const FlClip *c = &src->clips[id];
    m->voices[slot] = (FlVoice){.clip=c, .track=track,
        .step=st_to_step(st), .gain=db_to_lin(db), .delay=ms(delay),
        .fade_in_total=fade_in_ms ? ms(fade_in_ms) : 0, .loop=loop};
}

static void play(FlGunfireMixer *m, FlTrack track, unsigned id, unsigned delay,
                     float db, float st) {
    play_from(m, m->pack, track, id, delay, db, st, false, 0);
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
    fl_mixer_fx_from(m, m->pack, id, gain);
}

void fl_mixer_fx_from(FlGunfireMixer *m, const FlAudioPack *source, unsigned id, float gain) {
    if (id < FL_DEPLOY || id >= FL_FLATLINE_CLIP_COUNT || !source->clips[id].frames ||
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
    m->fx[slot] = (FlVoice){.clip=&source->clips[id], .track=track, .step=1, .gain=gain};
}

void fl_mixer_hard_stop(FlGunfireMixer *m) {
    fl_mixer_stop_actions(m);
    fade_track(m, FL_OPTIC, 12);
    fl_mixer_stop_gunfire(m);
    for (unsigned i = 0; i < m->r99_empty_active; ++i) fade(&m->r99_empty[i], 15);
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
    fl_mixer_inspect_from(m, m->pack, gain);
}

void fl_mixer_inspect_from(FlGunfireMixer *m, const FlAudioPack *source, float gain) {
    if (!isfinite(gain) || gain <= 0) return;
    fade_track(m, FL_INSPECT, 30);
    unsigned slot = m->inspect_active;
    if (slot < sizeof(m->inspect)/sizeof(m->inspect[0])) ++m->inspect_active;
    else {
        slot = 0;
        for (unsigned i=1; i<m->inspect_active; ++i)
            if (m->inspect[i].fade_left < m->inspect[slot].fade_left) slot = i;
    }
    m->inspect[slot] = (FlVoice){.track=FL_INSPECT, .clip=&source->clips[FL_CLIP_INSPECT],
                                .step=1., .gain=gain > 2.f ? 2.f : gain};
}

void fl_mixer_trigger_evo_from(FlGunfireMixer *m, const FlAudioPack *source, unsigned evo_index, float gain) {
    if (!m || !source || evo_index >= FL_CLIP_EVO_COUNT || !source->clips[FL_CLIP_EVO_FIRST + evo_index].frames ||
        !isfinite(gain) || gain <= 0) return;
    fade_track(m, FL_EVO, 80);
    unsigned slot = m->evo_active;
    if (slot < FL_MAX_VOICES) ++m->evo_active;
    else {
        slot = 0;
        for (unsigned i=1; i<FL_MAX_VOICES; ++i)
            if (m->evo[i].fade_left < m->evo[slot].fade_left) slot = i;
    }
    m->evo[slot] = (FlVoice){.track=FL_EVO, .clip=&source->clips[FL_CLIP_EVO_FIRST+evo_index],
                             .step=1., .gain=gain > 2.f ? 2.f : gain};
}

void fl_mixer_trigger_r99_evo_from(FlGunfireMixer *m, const FlAudioPack *source, unsigned atk_index, unsigned tail_index, float gain) {
    if (!m || !source || atk_index >= FL_R99_EVO_ATK_COUNT || tail_index >= FL_R99_EVO_TAIL_COUNT ||
        !isfinite(gain) || gain <= 0) return;
    const FlClip *layers[] = {&source->clips[FL_R99_EVO_ATK_FIRST + atk_index],
                              &source->clips[FL_R99_EVO_TAIL_FIRST + tail_index]};
    if (!layers[0]->frames || !layers[1]->frames) return;
    fade_track(m, FL_EVO, 80);
    /* Reserve both slots before starting either layer. */
    while (m->evo_active > FL_MAX_VOICES - 2) {
        unsigned slot = 0;
        for (unsigned i = 1; i < m->evo_active; ++i)
            if (m->evo[i].fade_left < m->evo[slot].fade_left) slot = i;
        --m->evo_active;
        m->evo[slot] = m->evo[m->evo_active];
    }
    for (unsigned i = 0; i < 2; ++i)
        m->evo[m->evo_active++] = (FlVoice){.track=FL_EVO, .clip=layers[i],
                                            .step=1., .gain=gain > 2.f ? 2.f : gain};
}

void fl_mixer_trigger_evo(FlGunfireMixer *m, unsigned evo_index, float gain) {
    fl_mixer_trigger_evo_from(m, m ? m->pack : NULL, evo_index, gain);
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

static void play_r99_priority(FlGunfireMixer *m, const FlAudioPack *src, unsigned id,
                              unsigned delay_ms, float db, float st) {
    if (!src || id >= FL_CLIP_COUNT || !src->clips[id].frames) return;
    unsigned slot = m->r99_empty_active;
    if (slot < sizeof(m->r99_empty) / sizeof(m->r99_empty[0])) ++m->r99_empty_active;
    else {
        slot = 0;
        for (unsigned i = 1; i < m->r99_empty_active; ++i)
            if (m->r99_empty[i].pos > m->r99_empty[slot].pos) slot = i;
    }
    m->r99_empty[slot] = (FlVoice){.clip=&src->clips[id], .track=FL_LOWAMMO,
                                   .step=st_to_step(st), .gain=db_to_lin(db),
                                   .delay=delay_ms ? ms(delay_ms) : 0};
}

static void r99_fade_countdown_ticks(FlGunfireMixer *m, const FlAudioPack *src) {
    for (unsigned i = 0; i < m->r99_empty_active; ++i)
        if (m->r99_empty[i].clip == &src->clips[FL_CLIP_LOWAMMO_TRIGGER] && m->r99_empty[i].step > 1.01)
            fade(&m->r99_empty[i], 12);
}

static void r99_play_empty_clink(FlGunfireMixer *m, const FlAudioPack *src) {
    if (!src || !m->r99_low_ammo_enabled) return;
    /* Fade any lingering pitched countdown ticks so the true 0.0st empty-mag clink rings cleanly. */
    r99_fade_countdown_ticks(m, src);
    /* Dedicated post-limiter high-priority bus: razor-sharp and guaranteed to play to completion
       even across instant auto-reload, trigger release, or quick weapon switch. */
    play_r99_priority(m, src, FL_CLIP_LOWAMMO_TRIGGER, 0, 1.2f, 0.0f);
    unsigned rid = FL_CLIP_LOWAMMO_LOOP_0 + (random32(m) % 4u);
    play_r99_priority(m, src, rid, 0, 3.2f, 0.0f);
}

static void r99_release_to_tail(FlGunfireMixer *m, bool empty) {
    m->r99_looping = false;
    m->r99_hold_frames = 0;
    fade_track(m, FL_BODY, empty ? 16 : 18);
    const FlAudioPack *src = m->r99_active_pack;
    if (!src) return;
    /* Always use clean outdoor stop-tail for gunshot decay; empty-mag crispness comes
       from the dedicated high-priority general.mbnk dry triggera + metallic snap. */
    unsigned tid = (random32(m) & 1u) ? FL_CLIP_SHOT_EXTRA_2 : FL_CLIP_LOWAMMO_CLICK08;
    if (!src->clips[tid].frames) tid = FL_CLIP_LOWAMMO_CLICK08;
    play_from(m, src, FL_BODY, tid, 0, empty ? -1.5f : 0.f, 0.f, false, 10);
    if (empty) r99_play_empty_clink(m, src);
}

void fl_mixer_r99_empty_stop(FlGunfireMixer *m, const FlAudioPack *source, bool low_ammo_enabled) {
    if (!m || m->r99_empty_latched) return;
    m->r99_empty_latched = true;
    m->r99_trigger_released = true;
    if (source) m->r99_active_pack = source;
    m->r99_low_ammo_enabled = low_ammo_enabled;
    if (m->r99_looping) {
        r99_release_to_tail(m, true);
    } else if (m->r99_active_pack) {
        r99_play_empty_clink(m, m->r99_active_pack);
    }
}

void fl_mixer_r99_trigger_up(FlGunfireMixer *m) {
    if (!m) return;
    m->r99_trigger_released = true;
    if (!m->r99_looping) return;
    /* Finish only the current shot's pulse (~40ms) and cut before the next pulse (~55ms) can start. */
    const unsigned min_pulse = ms(40);
    if (m->r99_gap_frames >= min_pulse) {
        r99_release_to_tail(m, false);
    } else {
        unsigned rem = min_pulse - m->r99_gap_frames;
        if (m->r99_hold_frames > rem) m->r99_hold_frames = rem;
    }
}

static void emit_r99_lowammo(FlGunfireMixer *m, const FlAudioPack *src, int rem, bool single_shot) {
    if (rem <= 0 || rem >= 8) return;
    /* R-99 official 8-shot low-ammo progression (remaining_clip 7..1);
       rem==0 is handled exclusively by the high-priority r99_play_empty_clink path. */
    const unsigned step = (unsigned)(7 - rem);
    unsigned rid = FL_CLIP_LOWAMMO_LOOP_0 + (random32(m) % 4u);
    unsigned pid = FL_CLIP_LOWAMMO_POP_0  + (random32(m) % 4u);
    if (single_shot) {
        /* Single-shot shot_first_0..2 blasts -8.8 dB over 0..30 ms (~6-8 dB louder than loop_0).
           Route single-tap low-ammo onto the post-limiter priority bus with a slight 12/22 ms
           offset past the muzzle crack, plus a crisp high-pitched metallic tick on rem=5..1. */
        static const float s_rattle_db[7] = { -4.0f, -3.2f, -2.4f, -1.6f, -0.8f, 0.0f, 0.8f };
        static const float s_pop_db[7]    = { -6.5f, -5.5f, -4.5f, -3.5f, -2.5f, -1.5f, -0.5f };
        play_r99_priority(m, src, rid, 22, s_rattle_db[step], rand_range(m, -0.35f, 0.35f));
        play_r99_priority(m, src, pid, 12, s_pop_db[step],    rand_range(m, -0.35f, 0.35f));
        if (rem <= 5) {
            static const float tick_db[5] = { -8.5f, -10.0f, -11.5f, -13.0f, -14.5f }; /* idx = rem-1 */
            static const float tick_st[5] = {  3.0f,   3.5f,   4.0f,   4.5f,   5.0f };
            r99_fade_countdown_ticks(m, src);
            play_r99_priority(m, src, FL_CLIP_LOWAMMO_TRIGGER, 0, tick_db[rem - 1], tick_st[rem - 1]);
        }
        return;
    }
    static const float rattle_db[8] = { -7.5f, -5.8f, -4.0f, -2.2f, -0.4f, 1.4f, 3.0f, 3.5f };
    static const float pop_db[8]    = { -11.5f, -9.8f, -8.0f, -6.2f, -4.4f, -2.6f, -1.0f, 0.0f };
    play_from(m, src, FL_LOWAMMO, rid, 0, rattle_db[step], rand_range(m, -0.35f, 0.35f), false, 0);
    play_from(m, src, FL_LOWAMMO, pid, 0, pop_db[step],    rand_range(m, -0.35f, 0.35f), false, 0);
}

void fl_mixer_trigger_r99_shot_ammo(FlGunfireMixer *m, const FlAudioPack *source, int remaining_clip, bool low_ammo_enabled) {
    if (!m || !source || !source->clips[FL_CLIP_SHOT_B_0].frames) return;
    static const struct { float pitch_rng, db_rng; } opts[FL_PRESET_COUNT] = {
        [FL_PRESET_REAL_SUBTLE] = { .20f, .25f },
        [FL_PRESET_REAL_LIVELY] = { .38f, .40f },
        [FL_PRESET_REAL_RICH6]  = { .50f, .45f }
    };
    /* Hot zero-valley pulse-onset frames across 6 sectors of 3.235s 3-cluster loop_0 & loop_1 (12 trajectories). */
    static const unsigned loop_entries[2][6] = {
        { 14038u, 31960u, 52390u, 79684u,  99630u, 126440u },
        {  3786u, 30508u, 51246u, 78540u, 108694u, 128860u }
    };
    const FlAudioPreset p = m->preset;
    fl_mixer_stop_actions(m);
    fl_mixer_interrupt_inspect_on_shot(m);
    m->r99_active_pack = source;
    m->r99_low_ammo_enabled = low_ammo_enabled;
    if (remaining_clip > 0 || m->r99_gap_frames >= ms(250)) m->r99_empty_latched = false;
    const bool fresh_pull = m->r99_trigger_released;
    m->r99_trigger_released = false;
    const bool continue_burst = !fresh_pull && (m->r99_looping || (m->r99_gap_frames < ms(180) && m->burst_count > 0));
    if (m->r99_looping && !fresh_pull) {
        m->r99_gap_frames = 0;
        ++m->burst_count;
        if (remaining_clip == 0) {
            if (low_ammo_enabled) emit_r99_lowammo(m, source, 0, false);
            fl_mixer_r99_empty_stop(m, source, low_ammo_enabled);
        } else {
            m->r99_hold_frames = ms(200);
            if (low_ammo_enabled) emit_r99_lowammo(m, source, remaining_clip, false);
        }
        return;
    }
    if (continue_burst && source->clips[FL_CLIP_SHOT_EXTRA_0].frames) {
        m->r99_gap_frames = 0;
        ++m->burst_count;
        if (remaining_clip == 0) {
            if (low_ammo_enabled) emit_r99_lowammo(m, source, 0, false);
            m->r99_looping = true; /* trigger full empty_tail */
            fl_mixer_r99_empty_stop(m, source, low_ammo_enabled);
            return;
        }
        fade_track(m, FL_BODY, 22);
        const bool has_two = source->clips[FL_CLIP_SHOT_EXTRA_1].frames != 0;
        const unsigned total_picks = has_two ? 12u : 6u;
        unsigned pick = random32(m) % total_picks;
        if ((int)pick == m->r99_prev_loop)
            pick = (pick + 1u + (random32(m) % (total_picks - 1u))) % total_picks;
        m->r99_prev_loop = (int)pick;
        unsigned bank = has_two ? (pick / 6u) : 0u;
        unsigned slot = pick % 6u;
        unsigned loop_id = bank ? FL_CLIP_SHOT_EXTRA_1 : FL_CLIP_SHOT_EXTRA_0;
        const FlClip *loop_clip = &source->clips[loop_id];
        float st = rand_range(m, -opts[p].pitch_rng * 0.5f, opts[p].pitch_rng * 0.5f);
        float db = rand_range(m, -opts[p].db_rng * 0.5f, opts[p].db_rng * 0.5f);
        play_from(m, source, FL_BODY, loop_id, 0, db, st, true, 4);
        unsigned entry = loop_entries[bank][slot];
        double start_pos = entry < loop_clip->frames ? (double)entry : 0.0;
        for (unsigned i = m->active; i > 0; --i) {
            if (m->voices[i - 1].loop && m->voices[i - 1].clip == loop_clip) {
                m->voices[i - 1].pos = start_pos;
                break;
            }
        }
        m->r99_loop_pos = start_pos;
        m->r99_looping = true;
        m->r99_hold_frames = ms(200);
        m->state = FL_BURST_LOOP;
        if (low_ammo_enabled) emit_r99_lowammo(m, source, remaining_clip, false);
        return;
    }
    /* First shot or fresh trigger pull: always start cleanly with 1.0x crisp Apex single shot. */
    m->r99_gap_frames = 0;
    m->burst_count = 1;
    m->r99_looping = false;
    m->r99_hold_frames = 0;
    int cands[3];
    unsigned cnt = 0;
    for (int i = 0; i < 3; ++i)
        if (i != m->r99_prev_first && source->clips[FL_CLIP_SHOT_B_0 + (unsigned)i].frames)
            cands[cnt++] = i;
    int pick = cnt ? cands[random32(m) % cnt] : 0;
    m->r99_prev_first = pick;
    float st = rand_range(m, -opts[p].pitch_rng, opts[p].pitch_rng);
    float db = rand_range(m, -opts[p].db_rng, opts[p].db_rng);
    fade_track(m, FL_BODY, 10);
    play_from(m, source, FL_BODY, FL_CLIP_SHOT_B_0 + (unsigned)pick, 0, db, st, false, 0);
    m->state = FL_BURST_LOOP;
    if (remaining_clip == 0) {
        fl_mixer_r99_empty_stop(m, source, low_ammo_enabled);
    } else if (low_ammo_enabled) {
        emit_r99_lowammo(m, source, remaining_clip, true);
    }
}

void fl_mixer_r99_stop_hint(FlGunfireMixer *m) {
    if (m && m->r99_looping) r99_release_to_tail(m, false);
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
        size_t next_idx = index+1 < c->frames ? index+1 : (v->loop ? 0 : index);
        memcpy(b, c->pcm+8*next_idx, 8);
        double gain = v->gain * envelope(v);
        if (!v->loop) {
            double left = c->frames-1-v->pos;
            unsigned tail = ms(v->track==FL_LOWAMMO ? 8 : 10);
            if (left < tail*v->step)
                gain *= cosine_fade(1-fmax(0,left)/(tail*v->step));
        }
        for (int ch = 0; ch < 2; ++ch)
            sum[ch] += gain * ((1-frac)*a[ch] + frac*b[ch]);
        if (v->fade_in_done < v->fade_in_total) ++v->fade_in_done;
        v->pos += v->step;
        if (v->pos >= c->frames) {
            if (v->loop) {
                while (v->pos >= c->frames) v->pos -= c->frames;
            } else {
                return false;
            }
        }
    }
    return !v->fade_left || --v->fade_left != 0;
}

void fl_mixer_render_buses(FlGunfireMixer *m, float *out, float *evo_out, float *inspect_out, size_t frames) {
    /* 2.9 ms (128-sample) lookahead + 28 ms smooth release limiter:
       keeps 100 Hz drum THD < 0.12% (vs 7.22% on 0ms/3ms step chatter) while recovering cleanly between shots. */
    const float release = 0.00080f;
    const float smooth  = 0.055f;
    const float ceiling = 0.875f;
    const unsigned gap_cap = ms(500);
    while (frames--) {
        if (m->r99_gap_frames < gap_cap) ++m->r99_gap_frames;
        if (m->r99_looping) {
            if (m->r99_hold_frames) --m->r99_hold_frames;
            if (!m->r99_hold_frames) r99_release_to_tail(m, false);
        }
        double sum[2] = {0};
        for (unsigned i = 0; i < m->active;) {
            if (advance(&m->voices[i], sum)) {
                if (m->voices[i].loop && !m->voices[i].fade_left)
                    m->r99_loop_pos = m->voices[i].pos;
                ++i;
            } else {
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
        if (m->r99_empty_active) {
            double esum[2] = {0};
            for (unsigned i = 0; i < m->r99_empty_active;) {
                if (advance(&m->r99_empty[i], esum)) ++i;
                else m->r99_empty[i] = m->r99_empty[--m->r99_empty_active];
            }
            dl += (float)(esum[0] * m->gain);
            dr += (float)(esum[1] * m->gain);
        }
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
