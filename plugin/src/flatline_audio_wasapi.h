#ifndef FLATLINE_AUDIO_WASAPI_H
#define FLATLINE_AUDIO_WASAPI_H
#include "flatline_gunfire_mixer.h"

typedef struct {
    bool pack_loaded, r99_pack_loaded;
    int32_t init_hr; /* HRESULT */
    uint32_t buffer_frames, mix_rate;
    float session_vol;
    uint32_t ready_epochs, reconnects, max_queue_depth, max_shots_per_cb;
    uint32_t dropped_backlog_shots, timeout_resets;
    uint32_t max_cb_ms, underruns;
    uint32_t sched_late, max_wait_ms;
} FlAudioDiag;
uint32_t flatline_audio_generation(void);
void flatline_audio_get_diag(FlAudioDiag *out);

/* Game callbacks serialize producers. Join outside the plugin lock, never in DllMain. */
typedef void (*FlLog)(const char *, ...);
bool flatline_audio_start(FlAudioPreset preset, FlLog log_fn);
void flatline_audio_shutdown(void);
bool flatline_audio_is_ready(void);
bool r99_audio_is_ready(void);
unsigned r99_action_sample(const char *normalized);
bool r99_gun_sample(const char *normalized);
bool r99_audio_fx(unsigned id, float gain);
bool r99_audio_trigger_inspect(float gain);
bool r99_audio_trigger_evo_layers(unsigned atk_index, unsigned tail_index, float gain);
bool r99_audio_trigger_evo(unsigned evo_index, float gain);
bool r99_audio_trigger_shot_at(int remaining_clip, bool low_ammo_enabled, float soundtime);
void r99_audio_trigger_up(void);
void r99_audio_empty_stop(bool low_ammo_enabled);
bool flatline_audio_trigger_shot_at(int remaining_clip, float soundtime);
bool flatline_audio_trigger_shot(int remaining_clip);
void flatline_audio_notify_stop_hint(void);
bool flatline_audio_trigger_evo(unsigned evo_index, float gain);
bool flatline_audio_fx(unsigned id, float gain);
bool flatline_audio_trigger_inspect(float gain);
void flatline_audio_stop_inspect(void);
void flatline_audio_set_inspect_gain(float gain);
bool flatline_audio_trigger_knockdown(float gain);
void flatline_audio_stop_gunfire(void);
void flatline_audio_stop_evo(void);
void flatline_audio_set_evo_gain(float gain);
void flatline_audio_hard_stop(void);
void flatline_audio_set_preset(FlAudioPreset preset);
void flatline_audio_set_master_gain(float gain);
#ifdef FL_AUDIO_TEST
void fl_test_timeline(void);
void fl_test_callback(bool active, unsigned padding, int64_t prev, int64_t end);
bool fl_test_shot_timed_at(int64_t qpc, float soundtime);
bool r99_test_shot_timed_at(int64_t qpc, int remaining_clip, bool low_ammo_enabled, float soundtime);
bool r99_test_trigger_up_at(int64_t qpc);
bool r99_test_empty_stop_at(int64_t qpc, bool low_ammo_enabled);
bool fl_test_hard_stop_at(int64_t qpc);
bool fl_test_evo_at(int64_t qpc, unsigned index, float gain);
bool r99_test_evo_layers_at(int64_t qpc, unsigned atk_index, unsigned tail_index, float gain);
bool fl_test_stop_evo_at(int64_t qpc);
bool fl_test_stop_gunfire_at(int64_t qpc);
bool fl_test_inspect_at(int64_t qpc, float gain);
bool fl_test_stop_inspect_at(int64_t qpc);
bool fl_test_knockdown_at(int64_t qpc, float gain);
float fl_test_inspect_gain(void);
float fl_test_evo_gain(void);
bool fl_test_hint_at(int64_t qpc);
bool fl_test_shot_at(int64_t qpc);
void fl_test_mix(FlGunfireMixer *m, float *out, unsigned n, int64_t end);
void fl_test_live(bool live);
float fl_test_gain(void);
bool fl_test_load(const wchar_t *path);
bool r99_test_load(const wchar_t *path);
void fl_test_reset(uint32_t cursor);
bool fl_test_push(int value);
bool fl_test_pop(int *value);
#endif
#endif
