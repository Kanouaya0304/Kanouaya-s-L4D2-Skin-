#ifndef ADS_STATE_H
#define ADS_STATE_H

#include <stdbool.h>
#include <wchar.h>
#include "vent_anim_data.h"
#include "../../stage1_v1/vm_seq_ids.h"

#include "weapon_id.h"

int r99_overlay_sequence(int seq, bool tactical, bool to_ads);

enum { ADS_OPTIC_COUNT = 3, ADS_KEY_COUNT = 6 };
enum { ADS_APPEARANCE_MIN_PCT = 60, ADS_APPEARANCE_MAX_PCT = 140, ADS_APPEARANCE_STEP_PCT = 10 };
#define ADS_MAX_RECOIL_PITCH_DEG 9.5f
// Sequence indices exported directly from the compiled AK-47 viewmodel.
enum {
    ADS_VM_IDLE = VM_SEQ_IDLE, ADS_VM_DEPLOY = 3, ADS_VM_DEPLOY_LAYER = 4,
    ADS_VM_FIRE = VM_SEQ_FIRE, ADS_VM_FIRE_LAYER = VM_SEQ_FIRE_LAYER,
    ADS_VM_RELOAD = VM_SEQ_RELOAD, ADS_VM_RELOAD_LAYER = VM_SEQ_RELOAD_LAYER,
    ADS_VM_MELEE = VM_SEQ_MELEE, ADS_VM_MELEE_LAYER = VM_SEQ_MELEE_LAYER,
    ADS_VM_ADS_IDLE = VM_SEQ_ADS_IDLE, ADS_VM_ADS_FIRE = VM_SEQ_ADS_FIRE,
    ADS_VM_RELOAD_TAC = VM_SEQ_RELOAD_TAC, ADS_VM_RELOAD_TAC_LAYER = VM_SEQ_RELOAD_TAC_LAYER,
    ADS_VM_FIRE_VAR1 = VM_SEQ_FIRE_VAR1, ADS_VM_FIRE_VAR1_LAYER = VM_SEQ_FIRE_VAR1_LAYER,
    ADS_VM_FIRE_VAR2 = VM_SEQ_FIRE_VAR2, ADS_VM_FIRE_VAR2_LAYER = VM_SEQ_FIRE_VAR2_LAYER,
    ADS_VM_ADS_FIRE_LAYER = VM_SEQ_ADS_FIRE_LAYER
};

typedef struct {
    float shift_fwd, shift_right, shift_up, unroll_deg, fov_scale;
    float recoil_pitch_scale, recoil_jolt_scale;
} AdsOptic;

extern const AdsOptic ads_optics[ADS_OPTIC_COUNT];
typedef struct {
    float anchor_local[3];
    float target_fwd_x;
} AdsSightCalib;

extern const AdsSightCalib ads_sight_calibs[ADS_OPTIC_COUNT];
extern const int ads_keys[ADS_KEY_COUNT];
extern const int optic_keys[ADS_KEY_COUNT];

typedef struct {
    int optic, ads_vk, optic_vk;
    int skin_variant, metal_pct, gloss_pct;
    bool ads_toggle, fov_zoom;
    bool one_kill_evo, tactical_reload;
    WeaponId weapon;
} AdsConfig;

typedef struct {
    float dt;
    bool ads_key_down, optic_key_down, holding_ak47, in_reload;
    int vm_seq;
    bool incap, dead, ui_blocked, shove_key_down;
    bool airborne;
} AdsInput;

typedef struct {
    bool ads_entered, ads_exited, optic_switched;
} AdsEvents;

typedef struct {
    float alpha, eased;
    float cur_shift_fwd, cur_shift_right, cur_shift_up, cur_fov_scale;
    float cur_unroll_deg;
    float cur_recoil_pitch_scale, cur_recoil_jolt_scale;
    float cur_anchor_local[3], cur_target_fwd_x;
    float recoil_fwd_x, recoil_roll_deg;
    unsigned recoil_shot_count;
    float punch_hold_pitch;   // Negative is up; sustained elevation during a burst.
    float punch_target_pitch; // Accumulated sustained pitch target, not an instantaneous kick.
    float punch_micro_pitch;  // Negative is up; short per-shot pulse.
    float punch_burst_timer;  // Seconds since an ADS shot, capped at 10.
    unsigned punch_burst_shots;
    bool prev_ads_key, prev_optic_key, toggle_latched, aiming;
    bool prev_shove_key, shove_cancel_hold;
    float shove_grace_timer;
    float prev_shaped_pitch;   // Last frame's hold and micro-kick, independent of ADS blend.
    float recoverable_pitch;   // Uncompensated upward recoil (<= 0).
    float last_engine_pitch;   // Engine pitch after the last aim step.
    bool has_last_engine_pitch;
    float jolt_back, jolt_back_vel;
    float jolt_side, jolt_side_vel;
    float jolt_up, jolt_up_vel;
    float jolt_pitch, jolt_pitch_vel;
    float jolt_yaw, jolt_yaw_vel;
    float jolt_roll, jolt_roll_vel;
    float jolt_burst_timer;
    unsigned jolt_shot_index;
    bool is_airborne;
    float airborne_recoil_timer;
} AdsState;

typedef struct {
    unsigned matched_bones;
    unsigned parent_chain_bones;
    unsigned fallback_bones;
} AdsArmsSyncStats;

enum { ADS_EVO_TIER, ADS_EVO_COMMON, ADS_EVO_SPECIAL, ADS_EVO_BOSS, ADS_EVO_FIELDS,
       ADS_EVO_OPTIONS = 4, ADS_EVO_BOSS_INSTANT = 0 };
extern const unsigned ads_evo_options[ADS_EVO_FIELDS][ADS_EVO_OPTIONS];
typedef struct { int step, large_step, limit; } AdsPointRange;
extern const AdsPointRange ads_point_ranges[ADS_EVO_FIELDS];
unsigned ads_config_evo_pts_get(WeaponId weapon, unsigned field);
void ads_config_evo_pts_set(WeaponId weapon, unsigned field, unsigned value);
bool ads_config_evo_max_stage_fx_get(WeaponId weapon);
void ads_config_evo_max_stage_fx_set(WeaponId weapon, bool enabled);
bool ads_config_indep_gunfire_get(WeaponId weapon);
void ads_config_indep_gunfire_set(WeaponId weapon, bool enabled);
int ads_config_gunfire_preset_get(WeaponId weapon);
void ads_config_gunfire_preset_set(WeaponId weapon, int preset);
int ads_config_gunfire_vol_pct_get(WeaponId weapon);
void ads_config_gunfire_vol_pct_set(WeaponId weapon, int pct);
int ads_config_dark_bright_pct_get(WeaponId weapon);
void ads_config_dark_bright_pct_set(WeaponId weapon, int pct);
int ads_config_vfx_bright_pct_get(WeaponId weapon);
void ads_config_vfx_bright_pct_set(WeaponId weapon, int pct);
int ads_config_evo_vol_pct_get(WeaponId weapon);
void ads_config_evo_vol_pct_set(WeaponId weapon, int pct);
bool ads_config_low_ammo_cue_get(WeaponId weapon);
void ads_config_low_ammo_cue_set(WeaponId weapon, bool enabled);
void ads_config_low_ammo_cue_reset_default(WeaponId weapon);
bool ads_config_sprint_anim_get(WeaponId weapon);
void ads_config_sprint_anim_set(WeaponId weapon, bool enabled);
bool ads_config_crouch_anim_get(WeaponId weapon);
void ads_config_crouch_anim_set(WeaponId weapon, bool enabled);
enum { R99_THREAT_OFF = 0, R99_THREAT_ALL = 1, R99_THREAT_SPECIAL = 2, R99_THREAT_MODES = 3 };
int ads_config_threat_mode_get(WeaponId weapon);
void ads_config_threat_mode_set(WeaponId weapon, int mode);
bool ads_config_kill_feedback_get(WeaponId weapon);
void ads_config_kill_feedback_set(WeaponId weapon, bool enabled);
typedef struct {
    bool start_max, random_skin;
    unsigned skins_used;
} ChapterOptions;
ChapterOptions *ads_chapter_options(WeaponId weapon);
bool ads_r99_rotate_skin(WeaponId weapon, AdsConfig *cfg,unsigned skin_count);
void ads_config_defaults(WeaponId weapon, AdsConfig *cfg);
bool ads_config_load_ini(WeaponId weapon, AdsConfig *cfg, const wchar_t *path);
bool ads_config_save_ini(WeaponId weapon, const AdsConfig *cfg, const wchar_t *path);
void ads_reset(AdsState *s, const AdsConfig *cfg);
AdsEvents ads_tick(AdsState *s, AdsConfig *cfg, AdsInput input);
void ads_trigger_recoil(AdsState *s);
void ads_apply_hipfire_jolt(const AdsState *s, const float base_pos[3], const float base_ang[3],
                            const float raw_punch[3], bool has_punch,
                            float out_pos[3], float out_ang[3]);
bool ads_needs_engine_aim_pitch(const AdsState *s);
float ads_step_engine_aim_pitch(AdsState *s, float current_engine_pitch, bool weapon_active,
                               float *out_new_engine_pitch);
void ads_filter_laser_punch(const AdsState *s, const float raw_punch[3], float out_punch[3]);
bool ads_extract_attach_in_cam(const float view[16], const float world[3][4], float out[3][4]);
bool ads_extract_attach_in_cam_pose(const float origin[3], const float angles[3],
                                    const float world[3][4], float out[3][4]);
bool ads_reconstruct_attach_world(const float origin[3], const float angles[3],
                                  const float local[3][4], float out[3][4]);
bool ads_apply_world_corr_at_origin(const float corr[3][4], const float old_origin[3],
                                    const float origin[3], const float in[3][4], float out[3][4]);
void ads_prepare_vm_eye(AdsState *snapshot, bool airborne, bool shot_edge,
                        const float raw[3], const float eye[3], float out[3]);
void ads_apply_view_punch_filter(const AdsState *s, const float raw_punch[3],
                                 float applied_aim_delta, float view_angles[3]);
bool ads_compute_bone_lock(const float view[16], const float base_bone[3][4], const float anchor_local[3],
                           float target_fwd_x, float recoil_fwd_x, float recoil_roll_deg, float eased,
                           float out_world_corr[3][4]);
void ads_apply_bone_lock(const float world_corr[3][4], const float (*in_bones)[3][4],
                         float (*out_bones)[3][4], unsigned count);
// The incoming arms pose remains the reference for every descendant; output is separate.
void ads_sync_arms_bones(const float world_corr[3][4],
                         const float (*in_arms_bones)[3][4],
                         const char *const *arms_bone_names,
                         const int *arms_bone_parents,
                         unsigned arms_count,
                         const float (*final_gun_bones)[3][4],
                         const char *const *gun_bone_names,
                         unsigned gun_count,
                         float (*out_arms_bones)[3][4],
                         AdsArmsSyncStats *stats_out);
float ads_compute_fov(float base_fov_deg, float cur_fov_scale, float ads_eased, bool fov_zoom_enabled);
void ads_apply_viewmodel_pose(const float eye_pos[3], const float eye_ang[3],
                             float shift_fwd, float shift_right, float shift_up,
                             float unroll_deg, float eased, float out_pos[3], float out_ang[3]);
void ads_blend_viewmodel_pose(const float from_pos[3], const float from_ang[3],
                             const float to_pos[3], const float to_ang[3],
                             float eased, float out_pos[3], float out_ang[3]);

// Standalone locomotion state (kept outside AdsState / PluginState to preserve ABI layouts).
#define ADS_SPRINT_ENTER_FWD_SPEED 145.0f
#define ADS_SPRINT_EXIT_FWD_SPEED  132.0f
#define ADS_SPRINT_ENTER_DELAY     0.35f
#define ADS_CROUCH_LAND_DELAY      0.35f

typedef struct {
    float bob_phase;
    bool r99;
    float bob_amp;
    float sway_fwd;
    float sway_side;
    float sprint_blend;
    float sprint_phase;
    float sprint_hold_timer;
    float sprint_exit_grace;
    float sprint_recent_timer;
    float sprint_soft_timer;
    bool sprint_latched;
    float crouch_blend;
    float crouch_ground_timer;
    bool slide_active;
    float slide_frame;
    float slide_xfade, slide_from_walk;
    float slide_from_dp[3];
    float slide_from_quat[4];
    float slide_from_pivot[3];
    float slide_cur_dp[3];
    float slide_cur_quat[4];
    float slide_cur_pivot[3];
} AdsLocoState;

typedef struct {
    float dt;
    float vel_fwd;
    float vel_right;
    float speed_xy;
    bool on_ground;
    bool ducking;
    bool sprint_enabled;
    bool sprint_blocked;
    bool deploy_active;
    bool deploy_handoff;
    bool crouch_enabled;
    bool crouch_blocked;
    float ads_eased;
    WeaponId weapon;
} AdsLocoInput;

void ads_loco_reset(AdsLocoState *s);
void ads_loco_tick(AdsLocoState *s, AdsLocoInput in);
void ads_apply_locomotion(const AdsLocoState *s, const float base_pos[3], const float base_ang[3],
                          float ads_eased, float out_pos[3], float out_ang[3]);

#endif
