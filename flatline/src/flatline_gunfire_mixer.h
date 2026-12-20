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
    FL_OPTIC1, FL_OPTIC2, FL_DROP, FL_CLIP_COUNT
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
    int prev_knockdown;
} FlGunfireMixer;

/* Little-endian float32. Keep buf immutable and alive for the pack's lifetime.
   Keep pack alive and serialize calls per mixer, including event delivery. */
bool fl_pack_parse(const void *buf, size_t size, FlAudioPack *out);
void fl_mixer_init(FlGunfireMixer *m, const FlAudioPack *pack, FlAudioPreset preset, uint32_t seed);
void fl_mixer_set_preset(FlGunfireMixer *m, FlAudioPreset preset);
void fl_mixer_set_gain(FlGunfireMixer *m, float linear_gain);
void fl_mixer_trigger_shot(FlGunfireMixer *m);
/* remaining_clip is bullets left AFTER this shot: 5..1 progressive low-ammo (Apex shot6..shot2),
   0 final empty shot (Apex shot1), <0 or >=6 normal gunfire. */
void fl_mixer_trigger_shot_ammo(FlGunfireMixer *m, int remaining_clip);
void fl_mixer_trigger_low_ammo_only(FlGunfireMixer *m, int remaining_clip);
void fl_mixer_notify_stop_hint(FlGunfireMixer *m);
void fl_mixer_trigger_evo(FlGunfireMixer *m, unsigned evo_index, float gain);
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
