#ifndef FLATLINE_GUNFIRE_MIXER_H
#define FLATLINE_GUNFIRE_MIXER_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

enum { FL_RATE = 44100, FL_MAX_VOICES = 48, FL_LA_LEN = 128 };
typedef enum {
    FL_CLIP_LOWAMMO_LOOP_0,
    FL_CLIP_LOWAMMO_LOOP_1,
    FL_CLIP_LOWAMMO_LOOP_2,
    FL_CLIP_LOWAMMO_LOOP_3,
    FL_CLIP_LOWAMMO_POP_0,
    FL_CLIP_LOWAMMO_POP_1,
    FL_CLIP_LOWAMMO_POP_2,
    FL_CLIP_LOWAMMO_POP_3,
    FL_CLIP_LOWAMMO_CLICK09,
    FL_CLIP_LOWAMMO_CLICK08,
    FL_CLIP_LOWAMMO_TRIGGER,
    FL_CLIP_SHOT_B_0,
    FL_CLIP_SHOT_B_1,
    FL_CLIP_SHOT_B_2,
    FL_CLIP_SHOT_EXTRA_0,
    FL_CLIP_SHOT_EXTRA_1,
    FL_CLIP_SHOT_EXTRA_2,
    FL_CLIP_EVO_LVL1_01 = 17, FL_CLIP_EVO_LVL1_02,
    FL_CLIP_EVO_LVL2_01, FL_CLIP_EVO_LVL2_02,
    FL_CLIP_EVO_LVL3_01, FL_CLIP_EVO_LVL3_02, FL_CLIP_EVO_LVL3_03,
    FL_CLIP_EVO_FIRST = FL_CLIP_EVO_LVL1_01, FL_CLIP_EVO_COUNT = 7,
    FL_CLIP_INSPECT = 24,
    FL_CLIP_KNOCKDOWN_0 = 25, FL_CLIP_KNOCKDOWN_1 = 26,
    FL_CLIP_KNOCKDOWN_2 = 27, FL_CLIP_KNOCKDOWN_3 = 28,
    FL_CLIP_KNOCKDOWN_FIRST = FL_CLIP_KNOCKDOWN_0, FL_CLIP_KNOCKDOWN_COUNT = 4,
    FL_DEPLOY = 29, FL_OUT, FL_IN, FL_LOCK, FL_CHARGE, FL_BACK, FL_FORWARD,
    FL_OPTIC1, FL_OPTIC2, FL_DROP,
    FL_FLATLINE_CLIP_COUNT = FL_DROP + 1,
    FL_R99_EVO_P1_ATK_0 = FL_FLATLINE_CLIP_COUNT, FL_R99_EVO_P1_ATK_1,
    FL_R99_EVO_P2_ATK_0, FL_R99_EVO_P2_ATK_1,
    FL_R99_EVO_P3_ATK_0, FL_R99_EVO_P3_ATK_1,
    FL_R99_EVO_P1_TAIL_0, FL_R99_EVO_P1_TAIL_1,
    FL_R99_EVO_P2_TAIL_0, FL_R99_EVO_P2_TAIL_1,
    FL_R99_EVO_P3_TAIL_0, FL_R99_EVO_P3_TAIL_1, FL_R99_EVO_P3_TAIL_2,
    FL_CLIP_COUNT,
    FL_R99_EVO_ATK_FIRST = FL_R99_EVO_P1_ATK_0, FL_R99_EVO_ATK_COUNT = 6,
    FL_R99_EVO_TAIL_FIRST = FL_R99_EVO_P1_TAIL_0, FL_R99_EVO_TAIL_COUNT = 7
} FlClipId;

typedef enum {
    FL_PRESET_REAL_SUBTLE = 0,
    FL_PRESET_REAL_LIVELY = 1,
    FL_PRESET_REAL_RICH6 = 2,
    FL_PRESET_COUNT = 3
} FlAudioPreset;
typedef enum { FL_IDLE, FL_BURST_LOOP } FlGunfireState;
typedef enum { FL_BODY, FL_LOWAMMO, FL_EVO, FL_INSPECT, FL_KNOCKDOWN, FL_ACTION, FL_OPTIC } FlTrack;

typedef struct { const unsigned char *pcm; uint32_t frames; } FlClip;
typedef struct { FlClip clips[FL_CLIP_COUNT]; } FlAudioPack;
typedef struct {
    const FlClip *clip;
    FlTrack track;
    double pos, step;
    float gain;
    unsigned delay, fade_left, fade_total;
    unsigned fade_in_done, fade_in_total;
    bool loop;
} FlVoice;
typedef struct {
    const FlAudioPack *pack;
    FlAudioPreset preset;
    FlGunfireState state;
    uint32_t rng, burst_count, timeout_resets;
    int prev_clip1, prev_clip2;
    float prev_st;
    float gain, lim_env, lim_gain;
    unsigned active, la_idx;
    float la_buf[FL_LA_LEN][2];
    float la_pk[FL_LA_LEN];
    FlVoice voices[FL_MAX_VOICES]; /* active counts gun voices only */
    unsigned evo_active;
    FlVoice evo[FL_MAX_VOICES]; /* independent allocation and swap-removal order */
    unsigned inspect_active;
    FlVoice inspect[4];
    unsigned knockdown_active;
    FlVoice knockdown[8];
    unsigned fx_active;
    FlVoice fx[16];
    unsigned r99_empty_active;
    FlVoice r99_empty[8]; /* high-priority low-ammo/empty-mag bus: immune to gunfire stops and limiter ducking */
    int prev_knockdown;
    /* R-99 continuous burst-loop state (driven strictly by EmitSound + trigger edge). */
    const FlAudioPack *r99_active_pack;
    bool r99_looping, r99_low_ammo_enabled, r99_trigger_released, r99_empty_latched;
    unsigned r99_hold_frames, r99_gap_frames, r99_entry_idx;
    int r99_prev_first, r99_prev_loop;
    double r99_loop_pos;
} FlGunfireMixer;

/* Little-endian float32. Keep buf immutable and alive for the pack's lifetime.
   Keep pack alive and serialize calls per mixer, including event delivery. */
bool fl_pack_parse(const void *buf, size_t size, FlAudioPack *out);
bool r99_pack_parse(const void *buf, size_t size, FlAudioPack *out);
void fl_mixer_fx_from(FlGunfireMixer *m, const FlAudioPack *source, unsigned id, float gain);
void fl_mixer_inspect_from(FlGunfireMixer *m, const FlAudioPack *source, float gain);
void fl_mixer_init(FlGunfireMixer *m, const FlAudioPack *pack, FlAudioPreset preset, uint32_t seed);
void fl_mixer_set_preset(FlGunfireMixer *m, FlAudioPreset preset);
void fl_mixer_set_gain(FlGunfireMixer *m, float linear_gain);
void fl_mixer_trigger_shot(FlGunfireMixer *m);
/* remaining_clip is bullets left AFTER this shot: 5..1 progressive low-ammo (Apex shot6..shot2),
   0 final empty shot (Apex shot1), <0 or >=6 normal gunfire. */
void fl_mixer_trigger_shot_ammo(FlGunfireMixer *m, int remaining_clip);
void fl_mixer_trigger_r99_shot_ammo(FlGunfireMixer *m, const FlAudioPack *source, int remaining_clip, bool low_ammo_enabled);
void fl_mixer_r99_trigger_up(FlGunfireMixer *m);
void fl_mixer_r99_empty_stop(FlGunfireMixer *m, const FlAudioPack *source, bool low_ammo_enabled);
void fl_mixer_r99_stop_hint(FlGunfireMixer *m);
void fl_mixer_trigger_low_ammo_only(FlGunfireMixer *m, int remaining_clip);
void fl_mixer_notify_stop_hint(FlGunfireMixer *m);
void fl_mixer_trigger_evo(FlGunfireMixer *m, unsigned evo_index, float gain);
void fl_mixer_trigger_r99_evo_from(FlGunfireMixer *m, const FlAudioPack *source, unsigned atk_index, unsigned tail_index, float gain);
void fl_mixer_trigger_evo_from(FlGunfireMixer *m, const FlAudioPack *source, unsigned evo_index, float gain);
void fl_mixer_stop_gunfire(FlGunfireMixer *m);
void fl_mixer_fx(FlGunfireMixer *m, unsigned id, float gain);
void fl_mixer_stop_actions(FlGunfireMixer *m);
void fl_mixer_stop_evo(FlGunfireMixer *m);
void fl_mixer_trigger_inspect(FlGunfireMixer *m, float gain);
void fl_mixer_interrupt_inspect_on_shot(FlGunfireMixer *m);
void fl_mixer_stop_inspect(FlGunfireMixer *m);
void fl_mixer_trigger_knockdown(FlGunfireMixer *m, float gain);
void fl_mixer_stop_knockdown(FlGunfireMixer *m);
void fl_mixer_render_buses(FlGunfireMixer *m, float *gun_out, float *evo_out, float *inspect_out, size_t frames);
void fl_mixer_render_split(FlGunfireMixer *m, float *gun_out, float *evo_out, size_t frames);
void fl_mixer_hard_stop(FlGunfireMixer *m);
void fl_mixer_render(FlGunfireMixer *m, float *out_interleaved_stereo, size_t frames);
#endif
