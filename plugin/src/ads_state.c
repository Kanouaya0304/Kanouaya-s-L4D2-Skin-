#include "ads_state.h"
#include "crouch_pose.h"
#include "r99_ads_data.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const AdsOptic ads_optics[ADS_OPTIC_COUNT] = {
    {-4.38234f, -5.79817f, 1.20984f, -3.28484f, 1.15f, 1.00f, 1.00f},
    {-5.00033f, -5.83918f, 0.95507f, -3.28484f, 1.25f, 1.00f, 1.00f},
    {-5.78032f, -5.79817f, 0.54517f, -3.28484f, 1.65f, 1.85f, 1.35f},
};

// def_c_base local axes: +X left, +Y up, +Z forward.
const AdsSightCalib ads_sight_calibs[ADS_OPTIC_COUNT] = {
    {{0.0f, 5.6668011f, 4.7820120f}, 14.500000f},
    {{-0.0410000f, 5.9215657f, 6.9000000f}, 16.000000f},
    {{0.0f, 6.3314634f, 6.8800000f}, 15.200000f},
};

enum { KEY_MBUTTON = 0x04, KEY_XBUTTON1 = 0x05, KEY_XBUTTON2 = 0x06, KEY_MENU = 0x12 };
const int ads_keys[ADS_KEY_COUNT] = {KEY_XBUTTON2, KEY_XBUTTON1, KEY_MBUTTON, 'V', KEY_MENU, 'C'};
const int optic_keys[ADS_KEY_COUNT] = {KEY_XBUTTON1, KEY_XBUTTON2, 'B', 'T', 'N', KEY_MBUTTON};

const unsigned ads_evo_options[ADS_EVO_FIELDS][ADS_EVO_OPTIONS] = {
    {10, 20, 30, 40}, {1, 2, 3, 4}, {1, 3, 5, 10}, {3, 5, 10, ADS_EVO_BOSS_INSTANT}
};
static const unsigned default_pts[ADS_EVO_FIELDS] = {20, 1, 5, 20};

typedef struct {
    unsigned evo_pts[ADS_EVO_FIELDS];
    int dark_bright_pct, vfx_bright_pct, evo_volume_pct, preset_id, volume_pct, threat_mode;
    bool max_stage_fx, independent, low_ammo_cue_setting;
    bool sprint_anim_setting, crouch_anim_setting, kill_feedback_setting;
    ChapterOptions chapters;
} WeaponSettings;

enum { R99_DEFAULT_VFX_PCT = 100 };
static WeaponSettings slots[2] = {
    {{20,1,5,20}, 100,100,100,1,100,R99_THREAT_OFF, true,true,true, true,true,true, {0}},
    {{20,1,5,20}, 100,R99_DEFAULT_VFX_PCT,100,1,100,R99_THREAT_ALL, false,true,true, true,true,false, {0}}
};
static WeaponSettings *settings = &slots[0];

bool ads_is_r99(void) { return settings == &slots[1]; }

bool ads_select_r99(bool enabled)
{
    const bool previous = ads_is_r99();
    settings = &slots[enabled];
    return previous;
}

static int optic_count(void) { return ADS_OPTIC_COUNT; }

int r99_overlay_sequence(int seq, bool tactical, bool to_ads)
{
    if (tactical) {
        if (seq == R99_SEQ_RELOAD) return R99_SEQ_RELOAD_TAC;
        if (seq == R99_SEQ_RELOAD_LAYER) return R99_SEQ_RELOAD_TAC_LAYER;
        return seq;
    }
    static const int pairs[][2] = {
        {R99_SEQ_FIRE, R99_SEQ_ADS_FIRE},
        {R99_SEQ_FIRE_LAYER, R99_SEQ_ADS_FIRE_LAYER},
        {R99_SEQ_FIRE_VAR1, R99_SEQ_ADS_FIRE_VAR1},
        {R99_SEQ_FIRE_VAR1_LAYER, R99_SEQ_ADS_FIRE_VAR1_LAYER}
    };
    for (unsigned i = 0; i < sizeof(pairs) / sizeof(pairs[0]); ++i)
        if (seq == pairs[i][!to_ads]) return pairs[i][to_ads];
    return seq;
}

// The smallest step is also the minimum numeric value. Boss 0 is a separate mode.
const AdsPointRange ads_point_ranges[ADS_EVO_FIELDS] = {
    [ADS_EVO_TIER] = {5, 10, 100},
    [ADS_EVO_COMMON] = {1, 0, 10},
    [ADS_EVO_SPECIAL] = {1, 5, 50},
    [ADS_EVO_BOSS] = {1, 5, 100}
};

static unsigned valid_points(unsigned field, unsigned value)
{
    const AdsPointRange *range = &ads_point_ranges[field];
    if (field == ADS_EVO_BOSS && value == ADS_EVO_BOSS_INSTANT)
        return value;
    if (value && value <= (unsigned)range->limit && value % (unsigned)range->step == 0)
        return value;
    return default_pts[field];
}

unsigned ads_config_evo_pts_get(unsigned field) { return settings->evo_pts[field]; }
void ads_config_evo_pts_set(unsigned field, unsigned value) { settings->evo_pts[field] = valid_points(field, value); }
bool ads_config_evo_max_stage_fx_get(void) { return settings->max_stage_fx; }
void ads_config_evo_max_stage_fx_set(bool enabled) { settings->max_stage_fx = enabled; }
static int quantize_appearance(long value);
int ads_config_dark_bright_pct_get(void) { return settings->dark_bright_pct; }
void ads_config_dark_bright_pct_set(int pct) { settings->dark_bright_pct = quantize_appearance(pct); }
int ads_config_vfx_bright_pct_get(void) { return settings->vfx_bright_pct; }
void ads_config_vfx_bright_pct_set(int pct) { settings->vfx_bright_pct = quantize_appearance(pct); }
bool ads_config_indep_gunfire_get(void) { return settings->independent; }
void ads_config_indep_gunfire_set(bool enabled) { settings->independent = enabled; }
int ads_config_gunfire_preset_get(void) { return settings->preset_id; }
void ads_config_gunfire_preset_set(int p) { settings->preset_id = p >= 0 && p <= 2 ? p : 1; }
int ads_config_evo_vol_pct_get(void) { return settings->evo_volume_pct; }
void ads_config_evo_vol_pct_set(int pct)
{
    settings->evo_volume_pct = (pct == 0 || (pct >= 60 && pct <= 130 && pct % 10 == 0)) ? pct : 100;
}
int ads_config_gunfire_vol_pct_get(void) { return settings->volume_pct; }
void ads_config_gunfire_vol_pct_set(int v) { settings->volume_pct = v >= 60 && v <= 140 && v % 10 == 0 ? v : 100; }
int ads_config_threat_mode_get(void) { return settings->threat_mode; }
void ads_config_threat_mode_set(int mode)
{
    settings->threat_mode = (mode >= 0 && mode < R99_THREAT_MODES) ? mode : R99_THREAT_ALL;
}

ChapterOptions *ads_chapter_options(void) { return &settings->chapters; }

bool ads_r99_rotate_skin(AdsConfig *cfg,unsigned skin_count)
{
    ChapterOptions *opt=ads_chapter_options();
    if(!ads_is_r99() || !opt->random_skin || skin_count<2) return false;
    // A two-entry shuffle bag has exactly one non-repeating choice.
    cfg->skin_variant=cfg->skin_variant==1?0:1;
    if(opt->skins_used==3) opt->skins_used=0;
    opt->skins_used|=1u<<cfg->skin_variant;
    return true;
}

bool ads_config_low_ammo_cue_get(void) { return settings->low_ammo_cue_setting; }
void ads_config_low_ammo_cue_set(bool enabled) { settings->low_ammo_cue_setting = enabled; }
void ads_config_low_ammo_cue_reset_default(void) { settings->low_ammo_cue_setting = true; }
bool ads_config_sprint_anim_get(void) { return settings->sprint_anim_setting; }
void ads_config_sprint_anim_set(bool enabled) { settings->sprint_anim_setting = enabled; }
bool ads_config_crouch_anim_get(void) { return settings->crouch_anim_setting; }
void ads_config_crouch_anim_set(bool enabled) { settings->crouch_anim_setting = enabled; }
bool ads_config_kill_feedback_get(void) { return settings->kill_feedback_setting; }
void ads_config_kill_feedback_set(bool enabled) { settings->kill_feedback_setting = enabled; }

static void config_fields_defaults(AdsConfig *cfg)
{
    *cfg = (AdsConfig){.optic = ads_is_r99() ? 1 : 0, .ads_vk = KEY_XBUTTON2, .optic_vk = KEY_XBUTTON1,
                       .skin_variant = 0, .metal_pct = 100, .gloss_pct = 100,
                       .fov_zoom = true, .one_kill_evo = false, .tactical_reload = true};
}

void ads_config_defaults(AdsConfig *cfg)
{
    config_fields_defaults(cfg);
    settings->chapters = (ChapterOptions){0};
    ads_config_low_ammo_cue_reset_default();
    settings->sprint_anim_setting = true;
    settings->crouch_anim_setting = true;
    settings->kill_feedback_setting = !ads_is_r99();
    settings->independent = true;
    memcpy(settings->evo_pts, default_pts, sizeof(settings->evo_pts));
    settings->max_stage_fx = !ads_is_r99();
    settings->preset_id = 1;
    settings->volume_pct = 100;
    settings->threat_mode = ads_is_r99() ? R99_THREAT_ALL : R99_THREAT_OFF;
    settings->dark_bright_pct = 100;
    settings->vfx_bright_pct = ads_is_r99() ? R99_DEFAULT_VFX_PCT : 100;
    settings->evo_volume_pct = 100;
}

void ads_reset(AdsState *s, const AdsConfig *cfg)
{
    const int index = (unsigned)cfg->optic < (unsigned)optic_count() ? cfg->optic : (int)ads_is_r99();
    const AdsOptic *o = &(ads_is_r99() ? r99_optics : ads_optics)[index];
    const AdsSightCalib *calib = &(ads_is_r99() ? r99_calibs : ads_sight_calibs)[index];
    *s = (AdsState){.cur_unroll_deg = o->unroll_deg, .cur_shift_fwd = o->shift_fwd, .cur_shift_right = o->shift_right,
                    .cur_shift_up = o->shift_up, .cur_fov_scale = o->fov_scale,
                    .cur_recoil_pitch_scale = o->recoil_pitch_scale,
                    .cur_recoil_jolt_scale = o->recoil_jolt_scale,
                    .cur_target_fwd_x = calib->target_fwd_x,
                    .jolt_burst_timer = 10.0f, .punch_burst_timer = 10.0f};
    memcpy(s->cur_anchor_local, calib->anchor_local, sizeof(s->cur_anchor_local));
}

// Apex flatline_2, in (yaw, pitch) order.
static const float flatline_pattern[30][2] = {
    { 0.10f, -0.76f}, { 0.05f, -0.24f}, { 0.32f, -0.48f}, { 0.21f, -0.35f}, { 0.11f, -0.46f},
    {-0.01f, -0.46f}, {-0.15f, -0.13f}, {-0.32f,  0.10f}, {-0.09f,  0.08f}, {-0.13f, -0.16f},
    {-0.09f, -0.33f}, { 0.15f, -0.10f}, { 0.33f, -0.22f}, { 0.17f, -0.07f}, { 0.32f,  0.08f},
    { 0.14f, -0.07f}, { 0.06f, -0.39f}, { 0.11f, -0.38f}, { 0.23f, -0.22f}, { 0.30f, -0.09f},
    { 0.13f, -0.03f}, {-0.04f, -0.28f}, {-0.23f, -0.16f}, {-0.15f, -0.13f}, {-0.26f, -0.16f},
    {-0.27f, -0.10f}, {-0.26f,  0.10f}, {-0.11f, -0.23f}, {-0.15f, -0.31f}, { 0.01f, -0.31f}
};

static float clampf(float x, float lo, float hi)
{
    return fminf(hi, fmaxf(lo, x));
}

static float recoil_punch_weight_for(const AdsState *s, float pitch_deg)
{
    if (!isfinite(pitch_deg) || pitch_deg >= 0.0f)
        return 0.0f;
    const bool air = s && s->airborne_recoil_timer > 0.0f;
    if (air)
        return 1.0f;
    const float max_deg = ADS_MAX_RECOIL_PITCH_DEG;
    const float span = 3.0f;
    if (pitch_deg >= -max_deg)
        return 1.0f;
    if (pitch_deg > -(max_deg + span))
        return 0.5f * (1.0f + cosf(3.14159265f * ((-pitch_deg - max_deg) / span)));
    return 0.0f;
}

static bool firing_jolt_active(const AdsState *s)
{
    return s->recoil_shot_count > 0 && s->jolt_burst_timer < 0.45f;
}

static void step_spring(float *x, float *v, float k, float d, float dt, float lo, float hi)
{
    if (*x == 0.0f && *v == 0.0f)
        return;
    // ads_tick caps dt at 100 ms, so each substep is <= 1/240 s.
    const unsigned steps = (unsigned)clampf(ceilf(dt * 240.0f), 1.0f, 24.0f);
    const float h = dt / steps;
    for (unsigned i = 0; i < steps; ++i) {
        *v += (-k * *x - d * *v) * h;
        *x += *v * h;
        if (*x <= lo) {
            *x = lo;
            *v = fmaxf(0.0f, *v);
        } else if (*x >= hi) {
            *x = hi;
            *v = fminf(0.0f, *v);
        }
    }
    if (fabsf(*x) < 1e-4f && fabsf(*v) < 1e-3f)
        *x = *v = 0.0f;
}

static void damp_spring(float *x, float *v, float decay)
{
    *x *= decay;
    *v *= decay;
    if (fabsf(*x) < 1e-4f)
        *x = 0.0f;
    if (fabsf(*v) < 1e-4f)
        *v = 0.0f;
}

static void update_ads_jolt_pose(AdsState *s)
{
    const bool ads = s->aiming || s->eased > 0.0001f;
    s->recoil_fwd_x = ads ? clampf(s->jolt_back, -1.15f, 0.15f) : 0.0f;
    s->recoil_roll_deg = ads ? clampf(s->jolt_roll * 0.25f, -0.28f, 0.28f) : 0.0f;
}

static float recoil_scale(float value)
{
    return value > 0.0f ? value : 1.0f;
}

AdsEvents ads_tick(AdsState *s, AdsConfig *cfg, AdsInput input)
{
    const bool ads_pressed = input.ads_key_down && !s->prev_ads_key;
    const bool optic_pressed = input.optic_key_down && !s->prev_optic_key;
    const bool shove_pressed = input.shove_key_down && !s->prev_shove_key;
    s->prev_shove_key = input.shove_key_down;
    s->prev_ads_key = input.ads_key_down;
    s->prev_optic_key = input.optic_key_down;
    const bool usable = input.holding_ak47 && !input.incap && !input.dead && !input.ui_blocked;
    const bool valid_sequence = ads_is_r99() ?
        (input.vm_seq == R99_SEQ_IDLE || input.vm_seq == R99_SEQ_ADS_IDLE ||
         input.vm_seq == R99_SEQ_FIRE || input.vm_seq == R99_SEQ_FIRE_LAYER ||
         input.vm_seq == R99_SEQ_FIRE_VAR1 || input.vm_seq == R99_SEQ_FIRE_VAR1_LAYER ||
         input.vm_seq == R99_SEQ_ADS_FIRE || input.vm_seq == R99_SEQ_ADS_FIRE_LAYER ||
         input.vm_seq == R99_SEQ_ADS_FIRE_VAR1 || input.vm_seq == R99_SEQ_ADS_FIRE_VAR1_LAYER) :
        input.vm_seq == ADS_VM_IDLE || input.vm_seq == ADS_VM_FIRE ||
                                input.vm_seq == ADS_VM_FIRE_LAYER || input.vm_seq == ADS_VM_ADS_IDLE ||
                                input.vm_seq == ADS_VM_ADS_FIRE || input.vm_seq == ADS_VM_ADS_FIRE_LAYER ||
                                input.vm_seq == ADS_VM_FIRE_VAR1 || input.vm_seq == ADS_VM_FIRE_VAR1_LAYER ||
                                input.vm_seq == ADS_VM_FIRE_VAR2 || input.vm_seq == ADS_VM_FIRE_VAR2_LAYER;
    const bool in_melee = ads_is_r99() ?
        (input.vm_seq == R99_SEQ_MELEE || input.vm_seq == R99_SEQ_MELEE_LAYER) :
        input.vm_seq == ADS_VM_MELEE || input.vm_seq == ADS_VM_MELEE_LAYER;
    const float dt = fminf(fmaxf(input.dt, 0.0f), 0.1f);
    s->shove_grace_timer = fmaxf(0.0f, s->shove_grace_timer - dt);
    if (!input.ads_key_down || !usable)
        s->shove_cancel_hold = false;
    if (usable && shove_pressed && (s->aiming || s->eased > 0.0001f || input.ads_key_down)) {
        s->toggle_latched = false;
        if (input.ads_key_down)
            s->shove_cancel_hold = true;
        s->shove_grace_timer = 0.22f;
    }
    const bool shove_active = in_melee || s->shove_grace_timer > 0.0f;
    const bool allowed = usable && !input.in_reload && valid_sequence && !shove_active && !s->shove_cancel_hold;
    if (!allowed || !cfg->ads_toggle)
        s->toggle_latched = false;
    else if (ads_pressed)
        s->toggle_latched = !s->toggle_latched;
    const bool aiming = allowed && (cfg->ads_toggle ? s->toggle_latched : input.ads_key_down);
    const bool switched = usable && optic_pressed;
    const AdsEvents events = {aiming && !s->aiming, !aiming && s->aiming, switched};
    s->aiming = aiming;
    if (switched)
        cfg->optic = (cfg->optic + 1) % optic_count();

    if (shove_active) {
        s->alpha = 0.0f;
        s->eased = 0.0f;
    } else {
        s->alpha = aiming ? fminf(1.0f, s->alpha + dt / 0.16f) :
                            fmaxf(0.0f, s->alpha - dt / 0.14f);
        s->eased = s->alpha * s->alpha * (3.0f - 2.0f * s->alpha);
    }
    const int index = (unsigned)cfg->optic < (unsigned)optic_count() ? cfg->optic : (int)ads_is_r99();
    const AdsOptic *o = &(ads_is_r99() ? r99_optics : ads_optics)[index];
    const float blend = -expm1f(-dt / 0.055f);
    s->cur_shift_fwd += (o->shift_fwd - s->cur_shift_fwd) * blend;
    s->cur_shift_right += (o->shift_right - s->cur_shift_right) * blend;
    s->cur_shift_up += (o->shift_up - s->cur_shift_up) * blend;
    const float pitch = recoil_scale(s->cur_recoil_pitch_scale);
    const float jolt = recoil_scale(s->cur_recoil_jolt_scale);
    s->cur_recoil_pitch_scale = pitch + (o->recoil_pitch_scale - pitch) * blend;
    s->cur_recoil_jolt_scale = jolt + (o->recoil_jolt_scale - jolt) * blend;
    s->cur_fov_scale += (o->fov_scale - s->cur_fov_scale) * blend;
    const AdsSightCalib *calib = &(ads_is_r99() ? r99_calibs : ads_sight_calibs)[index];
    for (unsigned i = 0; i < 3; ++i)
        s->cur_anchor_local[i] += (calib->anchor_local[i] - s->cur_anchor_local[i]) * blend;
    s->cur_target_fwd_x += (calib->target_fwd_x - s->cur_target_fwd_x) * blend;
    if (!input.holding_ak47 || input.dead || input.incap) {
        s->recoil_fwd_x = 0.0f;
        s->recoil_roll_deg = 0.0f;
        s->recoil_shot_count = 0;
        s->is_airborne = false;
        s->airborne_recoil_timer = 0.0f;
        s->jolt_back = s->jolt_back_vel = 0.0f;
        s->jolt_side = s->jolt_side_vel = 0.0f;
        s->jolt_up = s->jolt_up_vel = 0.0f;
        s->jolt_pitch = s->jolt_pitch_vel = 0.0f;
        s->jolt_yaw = s->jolt_yaw_vel = 0.0f;
        s->jolt_roll = s->jolt_roll_vel = 0.0f;
        s->jolt_burst_timer = 10.0f;
        s->jolt_shot_index = 0;
        s->punch_hold_pitch = 0.0f;
        s->punch_target_pitch = 0.0f;
        s->punch_micro_pitch = 0.0f;
        s->punch_burst_timer = 10.0f;
        s->punch_burst_shots = 0;
        s->prev_shaped_pitch = 0.0f;
        s->recoverable_pitch = 0.0f;
        s->last_engine_pitch = 0.0f;
        s->has_last_engine_pitch = false;
    } else {
        if (input.in_reload || shove_active) {
            const float decay = expf(-dt / 0.025f);
            damp_spring(&s->jolt_back, &s->jolt_back_vel, decay);
            damp_spring(&s->jolt_side, &s->jolt_side_vel, decay);
            damp_spring(&s->jolt_up, &s->jolt_up_vel, decay);
            damp_spring(&s->jolt_pitch, &s->jolt_pitch_vel, decay);
            damp_spring(&s->jolt_yaw, &s->jolt_yaw_vel, decay);
            damp_spring(&s->jolt_roll, &s->jolt_roll_vel, decay);
        } else {
            const float w = s->eased;
            step_spring(&s->jolt_back, &s->jolt_back_vel, 320.0f + 120.0f*w, 26.0f + 6.0f*w, dt, -1.35f, 0.25f);
            step_spring(&s->jolt_side, &s->jolt_side_vel, 300.0f + 220.0f*w, 26.0f + 10.0f*w, dt, -0.22f, 0.22f);
            step_spring(&s->jolt_up, &s->jolt_up_vel, 300.0f + 200.0f*w, 26.0f + 8.0f*w, dt, -0.15f, 0.22f);
            step_spring(&s->jolt_pitch, &s->jolt_pitch_vel, 220.0f + 880.0f*w, 24.0f + 10.0f*w, dt, -1.8f, 0.6f);
            step_spring(&s->jolt_yaw, &s->jolt_yaw_vel, 210.0f + 690.0f*w, 22.0f + 12.0f*w, dt, -0.95f, 0.95f);
            step_spring(&s->jolt_roll, &s->jolt_roll_vel, 480.0f, 30.0f, dt, -0.95f, 0.95f);
        }
        s->jolt_burst_timer = fminf(10.0f, s->jolt_burst_timer + dt);
        if (s->jolt_burst_timer >= 0.26f)
            s->jolt_shot_index = 0;
        update_ads_jolt_pose(s);
        if (!s->aiming && s->eased <= 0.0001f) {
            // Bone lock has ended, but camera pitch still has recoil to recover.
            s->punch_burst_timer = fmaxf(s->punch_burst_timer, 0.185f);
        }
        s->punch_micro_pitch *= expf(-dt / 0.055f);
        if (fabsf(s->punch_micro_pitch) < 1e-4f)
            s->punch_micro_pitch = 0.0f;
        s->punch_burst_timer = fminf(10.0f, s->punch_burst_timer + dt);
        // Glide through the AK-47's 0.13 s shot interval; recover only after a pause.
        if (s->punch_burst_timer < 0.185f) {
            const float rise = -expm1f(-dt / 0.038f);
            s->punch_hold_pitch += (s->punch_target_pitch - s->punch_hold_pitch) * rise;
        } else {
            const float decay = expf(-dt / (0.140f + 0.030f * fmaxf(0.0f, s->cur_recoil_pitch_scale - 1.0f)));
            s->punch_hold_pitch *= decay;
            s->punch_target_pitch = s->punch_hold_pitch;
            if (fabsf(s->punch_hold_pitch) < 1e-3f) {
                s->punch_hold_pitch = 0.0f;
                s->punch_target_pitch = 0.0f;
            }
        }
        if (s->punch_burst_timer >= 0.240f)
            s->punch_burst_shots = 0;
        s->is_airborne = input.airborne;
        const bool burst_live = firing_jolt_active(s) || s->punch_burst_timer < 0.45f;
        if (input.airborne && burst_live)
            s->airborne_recoil_timer = 1.20f;
        else
            s->airborne_recoil_timer = fmaxf(0.0f, s->airborne_recoil_timer - dt);
    }
    return events;
}

void ads_trigger_recoil(AdsState *s)
{
    // autofire_viewmodel_jolt drives the model on every shot, independent of camera recoil.
    if (s->is_airborne)
        s->airborne_recoil_timer = 1.20f;
    const unsigned idx = s->jolt_shot_index++ % 30u;
    const float pat_yaw = flatline_pattern[idx][0], pat_pitch = flatline_pattern[idx][1];
    const float alt = (s->recoil_shot_count++ & 1u) ? -1.0f : 1.0f;
    const float w = clampf(s->eased, 0.0f, 1.0f), hip = 1.0f - w;
    s->jolt_burst_timer = 0.0f;
    const float jolt_scale = recoil_scale(s->cur_recoil_jolt_scale);
    const float ads_jolt = jolt_scale * w;
    const float back_limit = -1.35f - 0.25f * fmaxf(0.0f, jolt_scale - 1.0f) * w;
    s->jolt_back = fmaxf(back_limit, s->jolt_back - (0.28f * hip + 0.20f * ads_jolt));
    s->jolt_back_vel -= 14.0f * hip + 13.5f * ads_jolt;
    s->jolt_up_vel += 1.4f * hip + 0.20f * ads_jolt;
    s->jolt_side_vel += (pat_yaw * 2.4f + alt * 0.55f) * hip + (pat_yaw * 0.45f + alt * 0.15f) * ads_jolt;
    s->jolt_pitch_vel += (-10.5f + 7.0f * pat_pitch) * hip + (-2.0f + 1.5f * pat_pitch) * ads_jolt;
    s->jolt_yaw_vel += (pat_yaw * 16.0f + alt * 3.0f) * hip + (pat_yaw * 3.0f + alt * 0.8f) * ads_jolt;
    s->jolt_roll_vel += (-8.0f + alt * 11.0f) * hip + (-4.0f + alt * 6.0f) * ads_jolt;
    update_ads_jolt_pose(s);
    if (!s->aiming && s->eased <= 0.0001f)
        return;
    const float pitch_scale = recoil_scale(s->cur_recoil_pitch_scale);
    const float ceiling = -2.18f * pitch_scale;
    const float base = s->punch_burst_timer < 0.185f
        ? fminf(s->punch_hold_pitch, s->punch_target_pitch)
        : s->punch_hold_pitch;
    const float headroom = fmaxf(0.0f, base - ceiling);
    const float step = fminf(headroom, 0.25f * headroom + 0.17f * pitch_scale);
    s->punch_target_pitch = fmaxf(ceiling, base - step);
    s->punch_micro_pitch = fmaxf(-0.18f * pitch_scale, s->punch_micro_pitch - 0.14f * pitch_scale);
    s->punch_burst_timer = 0.0f;
    ++s->punch_burst_shots;
}

bool ads_needs_engine_aim_pitch(const AdsState *s)
{
    if (s->eased > 0.0001f)
        return true;
    const float cur_shaped = s->punch_hold_pitch + s->punch_micro_pitch;
    return s->recoverable_pitch < -1e-5f &&
           (fabsf(s->prev_shaped_pitch) > 1e-4f || fabsf(cur_shaped) > 1e-4f);
}

float ads_step_engine_aim_pitch(AdsState *s, float current_engine_pitch, bool weapon_active,
                               float *out_new_engine_pitch)
{
    if (out_new_engine_pitch)
        *out_new_engine_pitch = current_engine_pitch;
    if (!s || !isfinite(current_engine_pitch) || !weapon_active) {
        if (s) {
            s->prev_shaped_pitch = 0.0f;
            s->recoverable_pitch = 0.0f;
            s->last_engine_pitch = 0.0f;
            s->has_last_engine_pitch = false;
        }
        return 0.0f;
    }

    if (!ads_needs_engine_aim_pitch(s)) {
        s->has_last_engine_pitch = false;
        s->last_engine_pitch = 0.0f;
        s->recoverable_pitch = 0.0f;
        s->prev_shaped_pitch = s->punch_hold_pitch + s->punch_micro_pitch;
        return 0.0f;
    }

    const float cur_shaped = s->punch_hold_pitch + s->punch_micro_pitch;
    const float raw_delta = cur_shaped - s->prev_shaped_pitch;
    s->prev_shaped_pitch = cur_shaped;

    float desired_delta = 0.0f;
    if (raw_delta < 0.0f)
        desired_delta = raw_delta;
    else if (raw_delta > 0.0f && s->recoverable_pitch < 0.0f)
        desired_delta = fminf(raw_delta, -s->recoverable_pitch);

    const float new_pitch = fminf(89.0f, fmaxf(-89.0f, current_engine_pitch + desired_delta));
    const float actual_delta = new_pitch - current_engine_pitch;
    s->recoverable_pitch = fminf(0.0f, s->recoverable_pitch + actual_delta);
    s->last_engine_pitch = new_pitch;
    s->has_last_engine_pitch = true;
    if (out_new_engine_pitch)
        *out_new_engine_pitch = new_pitch;
    return actual_delta;
}

static void subtract_stock_punch(const AdsState *s, const float raw_punch[3], float view_angles[3])
{
    if (raw_punch && isfinite(raw_punch[0]) && isfinite(raw_punch[1]) && isfinite(raw_punch[2]) &&
        isfinite(view_angles[1]) && isfinite(view_angles[2])) {
        const bool air = s && s->airborne_recoil_timer > 0.0f;
        const float rw = recoil_punch_weight_for(s, raw_punch[0]);
        const float w = clampf(s->eased, 0.0f, 1.0f), hip = 1.0f - w;
        if (rw > 0.0f) {
            const float lim = air ? 18.0f : 3.0f;
            const float yaw = clampf(raw_punch[1], -lim, lim);
            const float roll = clampf(raw_punch[2], -lim, lim);
            if (w > 0.0001f) {
                view_angles[0] -= raw_punch[0] * w * rw;
                if (s->punch_burst_timer < 0.35f || s->jolt_burst_timer < 0.45f || air ||
                    fabsf(s->punch_hold_pitch + s->punch_micro_pitch) > 0.01f) {
                    view_angles[1] -= yaw * (air ? 0.92f : 0.75f) * w * rw;
                    view_angles[2] -= roll * w * rw;
                }
            }
            if (hip > 0.0001f && (firing_jolt_active(s) || air)) {
                if (air) {
                    // FireBullet accumulates 2 * VerticalPunch in air. Remove it once,
                    // before VM sway; keeping even 25% makes consecutive shots climb.
                    view_angles[0] -= raw_punch[0] * hip * rw;
                    view_angles[1] -= yaw * 0.92f * hip * rw;
                    view_angles[2] -= roll * hip * rw;
                } else {
                    view_angles[0] -= raw_punch[0] * 0.70f * hip * rw;
                    view_angles[1] -= yaw * 0.80f * hip * rw;
                    view_angles[2] -= roll * hip * rw;
                }
            }
        }
    }
}

void ads_filter_laser_punch(const AdsState *s, const float raw_punch[3], float out_punch[3])
{
    if (!raw_punch || !out_punch)
        return;
    const float raw[3] = {raw_punch[0], raw_punch[1], raw_punch[2]};
    memcpy(out_punch, raw, sizeof(raw));
    if (s)
        subtract_stock_punch(s, raw, out_punch);
}

void ads_prepare_vm_eye(AdsState *snapshot, bool airborne, bool shot_edge,
                        const float raw[3], const float eye[3], float out[3])
{
    // SetUpView dispatches the VM at client+1BAA37, BEFORE OverrideView at +1BAAAA.
    // Only change the private input to lag/sway. The camera still contains native punch.
    memcpy(out, eye, 3 * sizeof(float));
    if (airborne && (shot_edge || firing_jolt_active(snapshot) || snapshot->punch_burst_timer < 0.45f))
        snapshot->airborne_recoil_timer = 1.20f;
    if (snapshot->airborne_recoil_timer > 0.0f)
        subtract_stock_punch(snapshot, raw, out);
}

void ads_apply_view_punch_filter(const AdsState *s, const float raw_punch[3],
                                 float applied_aim_delta, float view_angles[3])
{
    if (!s || !view_angles || !isfinite(applied_aim_delta) || !isfinite(view_angles[0]))
        return;
    view_angles[0] += applied_aim_delta;
    subtract_stock_punch(s, raw_punch, view_angles);
    view_angles[0] = clampf(view_angles[0], -89.0f, 89.0f);
}

static const float rad_per_deg = 0.01745329251994329577f;

static float dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static bool normalize3(float v[3])
{
    const float length = sqrtf(dot3(v, v));
    if (!isfinite(length) || length < 1e-5f)
        return false;
    for (unsigned i = 0; i < 3; ++i)
        v[i] /= length;
    return true;
}

static bool make_basis(float f[3], float l[3], const float up_hint[3], float basis[3][3])
{
    if (!normalize3(f))
        return false;
    const float along = dot3(l, f);
    for (unsigned i = 0; i < 3; ++i)
        l[i] -= along * f[i];
    if (!normalize3(l))
        return false;
    float u[3] = {f[1] * l[2] - f[2] * l[1], f[2] * l[0] - f[0] * l[2], f[0] * l[1] - f[1] * l[0]};
    const float handedness = dot3(u, up_hint);
    if (!isfinite(handedness) || handedness < 1e-5f || !normalize3(u))
        return false;
    for (unsigned i = 0; i < 3; ++i) {
        basis[i][0] = f[i];
        basis[i][1] = l[i];
        basis[i][2] = u[i];
    }
    return true;
}

static void partial_inverse(const float rel[3][3], float w, float corr[3][3])
{
    if (w >= 0.9999f) {
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned c = 0; c < 3; ++c)
                corr[r][c] = rel[c][r];
        return;
    }

    // Use the largest quaternion component to keep the divisor away from zero,
    // including for a relative rotation of 180 degrees.
    const float trace = rel[0][0] + rel[1][1] + rel[2][2];
    float q[4];
    if (trace > 0.0f) {
        const float d = 2.0f * sqrtf(1.0f + trace);
        q[0] = d * 0.25f;
        q[1] = (rel[2][1] - rel[1][2]) / d;
        q[2] = (rel[0][2] - rel[2][0]) / d;
        q[3] = (rel[1][0] - rel[0][1]) / d;
    } else {
        unsigned i = rel[1][1] > rel[0][0] ? 1u : 0u;
        if (rel[2][2] > rel[i][i])
            i = 2;
        const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
        const float d = 2.0f * sqrtf(1.0f + rel[i][i] - rel[j][j] - rel[k][k]);
        q[0] = (rel[k][j] - rel[j][k]) / d;
        q[i + 1] = d * 0.25f;
        q[j + 1] = (rel[j][i] + rel[i][j]) / d;
        q[k + 1] = (rel[k][i] + rel[i][k]) / d;
    }
    const float length = sqrtf(q[0] * q[0] + dot3(q + 1, q + 1));
    const float inv_sign = q[0] < 0.0f ? 1.0f : -1.0f;
    q[0] = fminf(fabsf(q[0]) / length, 1.0f);
    for (unsigned i = 1; i < 4; ++i)
        q[i] *= inv_sign / length;

    float a = 1.0f - w, b = w;
    if (q[0] <= 0.99999f) {
        const float theta = acosf(q[0]), denom = sinf(theta);
        a = sinf((1.0f - w) * theta) / denom;
        b = sinf(w * theta) / denom;
    }
    q[0] = a + b * q[0];
    for (unsigned i = 1; i < 4; ++i)
        q[i] *= b;
    const float scale = 2.0f / (q[0] * q[0] + dot3(q + 1, q + 1));
    const float x = q[1], y = q[2], z = q[3], h = q[0];
    corr[0][0] = 1.0f - scale * (y*y + z*z);
    corr[0][1] = scale * (x*y - h*z);
    corr[0][2] = scale * (x*z + h*y);
    corr[1][0] = scale * (x*y + h*z);
    corr[1][1] = 1.0f - scale * (x*x + z*z);
    corr[1][2] = scale * (y*z - h*x);
    corr[2][0] = scale * (x*z - h*y);
    corr[2][1] = scale * (y*z + h*x);
    corr[2][2] = 1.0f - scale * (x*x + y*y);
}

bool ads_compute_bone_lock(const float view[16], const float base_bone[3][4], const float anchor_local[3],
                           float target_fwd_x, float recoil_fwd_x, float recoil_roll_deg, float eased,
                           float out_world_corr[3][4])
{
    if (!(eased > 0.0001f) || !isfinite(eased) || !isfinite(target_fwd_x) ||
        !isfinite(recoil_fwd_x) || !isfinite(recoil_roll_deg))
        return false;
    for (unsigned i = 0; i < 16; ++i)
        if (!isfinite(view[i]))
            return false;
    for (unsigned r = 0; r < 3; ++r) {
        if (!isfinite(anchor_local[r]))
            return false;
        for (unsigned c = 0; c < 4; ++c)
            if (!isfinite(base_bone[r][c]))
                return false;
    }
    const float w = fminf(fmaxf(eased, 0.0f), 1.0f);

    float f[3], l[3], u_hint[3], origin[3], cam[3][3];
    for (unsigned i = 0; i < 3; ++i) {
        f[i] = -view[8 + i];
        l[i] = -view[i];
        u_hint[i] = view[4 + i];
        origin[i] = -(view[i] * view[3] + view[4 + i] * view[7] + view[8 + i] * view[11]);
    }
    if (!make_basis(f, l, u_hint, cam))
        return false;

    float sight[3][3], delta[3];
    for (unsigned i = 0; i < 3; ++i) {
        f[i] = base_bone[i][2];
        l[i] = base_bone[i][0];
        u_hint[i] = base_bone[i][1];
        delta[i] = dot3(base_bone[i], anchor_local) + base_bone[i][3] - origin[i];
    }
    if (!make_basis(f, l, u_hint, sight))
        return false;

    float rel[3][3] = {{0}}, pos[3] = {0};
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned k = 0; k < 3; ++k) {
            pos[r] += cam[k][r] * delta[k];
            for (unsigned c = 0; c < 3; ++c)
                rel[r][c] += cam[k][r] * sight[k][c];
        }

    float corr[3][3];
    partial_inverse(rel, w, corr);
    const float roll = (w * recoil_roll_deg) * rad_per_deg, cs = cosf(roll), sn = sinf(roll);
    for (unsigned c = 0; c < 3; ++c) {
        const float y = corr[1][c], z = corr[2][c];
        corr[1][c] = cs * y - sn * z;
        corr[2][c] = sn * y + cs * z;
    }
    const float target[3] = {target_fwd_x + w * recoil_fwd_x, 0.0f, 0.0f};
    float shift[3], cam_corr[3][3] = {{0}};
    for (unsigned r = 0; r < 3; ++r) {
        shift[r] = w * (target[r] - dot3(corr[r], pos));
        for (unsigned k = 0; k < 3; ++k)
            for (unsigned c = 0; c < 3; ++c)
                cam_corr[r][c] += cam[r][k] * corr[k][c];
    }
    float world[3][4];
    for (unsigned r = 0; r < 3; ++r) {
        for (unsigned c = 0; c < 3; ++c)
            world[r][c] = dot3(cam_corr[r], cam[c]);
        world[r][3] = origin[r] + dot3(cam[r], shift) - dot3(world[r], origin);
        for (unsigned c = 0; c < 4; ++c)
            if (!isfinite(world[r][c]))
                return false;
    }
    memcpy(out_world_corr, world, sizeof(world));
    return true;
}

static void mul_mat3x4(const float a[3][4], const float b[3][4], float out[3][4])
{
    float m[3][4];
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned c = 0; c < 4; ++c)
            m[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] +
                      (c == 3 ? a[r][3] : 0.0f);
    memcpy(out, m, sizeof(m));
}

static bool finite_mat3x4(const float m[3][4])
{
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned c = 0; c < 4; ++c)
            if (!isfinite(m[r][c]))
                return false;
    return true;
}

static bool invert_mat3x4_affine(const float m[3][4], float inv[3][4])
{
    for (unsigned r = 0; r < 3; ++r) {
        const unsigned j = (r + 1) % 3, k = (r + 2) % 3;
        for (unsigned c = 0; c < 3; ++c) {
            const unsigned u = (c + 1) % 3, v = (c + 2) % 3;
            inv[r][c] = m[u][j] * m[v][k] - m[u][k] * m[v][j];
        }
    }
    const float det = m[0][0] * inv[0][0] + m[0][1] * inv[1][0] + m[0][2] * inv[2][0];
    if (!isfinite(det) || fabsf(det) <= 1e-6f)
        return false;
    for (unsigned r = 0; r < 3; ++r) {
        for (unsigned c = 0; c < 3; ++c)
            inv[r][c] /= det;
        inv[r][3] = -(inv[r][0] * m[0][3] + inv[r][1] * m[1][3] + inv[r][2] * m[2][3]);
    }
    return finite_mat3x4(inv);
}

void ads_apply_bone_lock(const float world_corr[3][4], const float (*in_bones)[3][4],
                         float (*out_bones)[3][4], unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        mul_mat3x4(world_corr, in_bones[i], out_bones[i]);
}

void ads_sync_arms_bones(const float world_corr[3][4],
                         const float (*in_arms_bones)[3][4],
                         const char *const *arms_bone_names,
                         const int *arms_bone_parents,
                         unsigned arms_count,
                         const float (*final_gun_bones)[3][4],
                         const char *const *gun_bone_names,
                         unsigned gun_count,
                         float (*out_arms_bones)[3][4],
                         AdsArmsSyncStats *stats_out)
{
    AdsArmsSyncStats stats = {0, 0, 0};
    bool synced[256] = {false};
    const unsigned sync_count = arms_count < sizeof(synced) / sizeof(*synced) ?
        arms_count : sizeof(synced) / sizeof(*synced);
    unsigned unresolved = sync_count;
    for (unsigned i = 0; arms_bone_names && gun_bone_names && i < sync_count; ++i) {
        const char *name = arms_bone_names[i];
        if (!name || !name[0])
            continue;
        for (unsigned g = 0; g < gun_count; ++g) {
            if (gun_bone_names[g] && !strcmp(name, gun_bone_names[g])) {
                memcpy(out_arms_bones[i], final_gun_bones[g], sizeof(out_arms_bones[i]));
                synced[i] = true;
                ++stats.matched_bones;
                --unresolved;
                break;
            }
        }
    }

    // Revisit children whose parents appear later in a custom arm skeleton.
    for (unsigned pass = 0; arms_bone_parents && unresolved && pass < sync_count; ++pass) {
        const unsigned before = unresolved;
        for (unsigned i = 0; i < sync_count; ++i) {
            if (synced[i])
                continue;
            const int p = arms_bone_parents[i];
            if (p < 0 || (unsigned)p >= sync_count || !synced[p])
                continue;
            float inv_parent[3][4], delta[3][4], candidate[3][4];
            bool valid = invert_mat3x4_affine(in_arms_bones[p], inv_parent);
            if (valid) {
                mul_mat3x4(out_arms_bones[p], inv_parent, delta);
                mul_mat3x4(delta, in_arms_bones[i], candidate);
                valid = finite_mat3x4(candidate);
            }
            if (valid) {
                memcpy(out_arms_bones[i], candidate, sizeof(candidate));
                ++stats.parent_chain_bones;
            } else {
                ads_apply_bone_lock(world_corr, &in_arms_bones[i], &out_arms_bones[i], 1);
                ++stats.fallback_bones;
            }
            synced[i] = true;
            --unresolved;
        }
        if (unresolved == before)
            break;
    }

    for (unsigned i = 0; i < arms_count; ++i) {
        if (i >= sync_count || !synced[i]) {
            ads_apply_bone_lock(world_corr, &in_arms_bones[i], &out_arms_bones[i], 1);
            ++stats.fallback_bones;
        }
    }
    if (stats_out)
        *stats_out = stats;
}

void ads_blend_viewmodel_pose(const float from_pos[3], const float from_ang[3],
                             const float to_pos[3], const float to_ang[3],
                             float eased, float out_pos[3], float out_ang[3])
{
    for (unsigned i = 0; i < 3; ++i) {
        out_pos[i] = eased >= 1.0f ? to_pos[i] : from_pos[i] + (to_pos[i] - from_pos[i]) * eased;
        out_ang[i] = eased >= 1.0f ? to_ang[i] : from_ang[i] + remainderf(to_ang[i] - from_ang[i], 360.0f) * eased;
    }
}

float ads_compute_fov(float base_fov_deg, float cur_fov_scale, float ads_eased, bool fov_zoom_enabled)
{
    float fov = base_fov_deg;
    if (fov_zoom_enabled && ads_eased > 0.0f) {
        const float eff = 1.0f + (cur_fov_scale - 1.0f) * ads_eased;
        fov = 2.0f * atanf(tanf(base_fov_deg * rad_per_deg * 0.5f) / eff) / rad_per_deg;
    }
    return fminf(fmaxf(fov, 20.0f), 150.0f);
}

static void viewmodel_axes(const float ang[3], float fwd[3], float right[3], float up[3])
{
    const float p = ang[0] * rad_per_deg, y = ang[1] * rad_per_deg, r = ang[2] * rad_per_deg;
    const float sp = sinf(p), cp = cosf(p), sy = sinf(y), cy = cosf(y);
    const float sr = sinf(r), cr = cosf(r);
    fwd[0] = cp * cy; fwd[1] = cp * sy; fwd[2] = -sp;
    right[0] = -sr * sp * cy + cr * sy; right[1] = -sr * sp * sy - cr * cy; right[2] = -sr * cp;
    up[0] = cr * sp * cy + sr * sy; up[1] = cr * sp * sy - sr * cy; up[2] = cr * cp;
}

// Keep the engine matrix intact on failure, including in-place calls.
static bool compose_attach(const float a[3][4], const float b[3][4], float out[3][4])
{
    float result[3][4];
    if (!a || !b || !out)
        return false;
    mul_mat3x4(a, b, result);
    if (!finite_mat3x4(result))
        return false;
    memcpy(out, result, sizeof(result));
    return true;
}

bool ads_extract_attach_in_cam(const float view[16], const float world[3][4], float out[3][4])
{
    if (!view)
        return false;
    for (unsigned i = 0; i < 16; ++i)
        if (!isfinite(view[i]))
            return false;
    // MATERIAL_VIEW rows are right, up, backward. Include their translations.
    float inv[3][4];
    for (unsigned c = 0; c < 4; ++c) {
        inv[0][c] = -view[8 + c];
        inv[1][c] = -view[c];
        inv[2][c] = view[4 + c];
    }
    float basis[3][3];
    return make_basis(inv[0], inv[1], inv[2], basis) && compose_attach(inv, world, out);
}

static void camera_matrix(const float origin[3], const float angles[3], float cam[3][4])
{
    float f[3], right[3], up[3];
    viewmodel_axes(angles, f, right, up);
    for (unsigned i = 0; i < 3; ++i) {
        cam[i][0] = f[i];
        cam[i][1] = -right[i];
        cam[i][2] = up[i];
        cam[i][3] = origin[i];
    }
}

bool ads_extract_attach_in_cam_pose(const float origin[3], const float angles[3],
                                    const float world[3][4], float out[3][4])
{
    if (!origin || !angles)
        return false;
    float cam[3][4], inv[3][4];
    camera_matrix(origin, angles, cam);
    return invert_mat3x4_affine(cam, inv) && compose_attach(inv, world, out);
}

bool ads_reconstruct_attach_world(const float origin[3], const float angles[3],
                                  const float local[3][4], float out[3][4])
{
    if (!origin || !angles)
        return false;
    float cam[3][4];
    camera_matrix(origin, angles, cam);
    return compose_attach(cam, local, out);
}

bool ads_apply_world_corr_at_origin(const float corr[3][4], const float old_origin[3],
                                    const float origin[3], const float in[3][4], float out[3][4])
{
    if (!corr || !old_origin || !origin)
        return false;
    float moved[3][4], delta[3];
    memcpy(moved, corr, sizeof(moved));
    for (unsigned i = 0; i < 3; ++i)
        delta[i] = origin[i] - old_origin[i];
    for (unsigned i = 0; i < 3; ++i)
        moved[i][3] += delta[i] - dot3(corr[i], delta);
    return compose_attach(moved, in, out);
}

void ads_apply_hipfire_jolt(const AdsState *s, const float base_pos[3], const float base_ang[3],
                            const float raw_punch[3], bool has_punch,
                            float out_pos[3], float out_ang[3])
{
    if (!s || !base_pos || !base_ang || !out_pos || !out_ang)
        return;
    for (unsigned i = 0; i < 3; ++i) {
        out_pos[i] = base_pos[i];
        out_ang[i] = base_ang[i];
    }
    // Airborne VM input is filtered before native lag; ground jolt keeps its original mix.
    if (has_punch && raw_punch && (firing_jolt_active(s) || s->airborne_recoil_timer > 0.0f) &&
        isfinite(raw_punch[0]) && isfinite(raw_punch[1]) && isfinite(raw_punch[2])) {
        const bool air = s->airborne_recoil_timer > 0.0f;
        const float rw = recoil_punch_weight_for(s, raw_punch[0]);
        if (rw > 0.0f) {
            if (air) {
                // No residual pitch after ads_prepare_vm_eye. Preserve native sway and our jolt.
                out_ang[1] -= clampf(raw_punch[1], -18.0f, 18.0f) * 0.08f * rw;
            } else {
                out_ang[0] = clampf(out_ang[0] - raw_punch[0] * 0.30f * rw, -89.0f, 89.0f);
                out_ang[1] -= clampf(raw_punch[1], -3.0f, 3.0f) * 0.20f * rw;
            }
        }
    }
    float fwd[3], right[3], up[3];
    viewmodel_axes(out_ang, fwd, right, up);
    for (unsigned i = 0; i < 3; ++i)
        out_pos[i] += fwd[i] * s->jolt_back + right[i] * s->jolt_side + up[i] * s->jolt_up;
    out_ang[0] += s->jolt_pitch;
    out_ang[1] += s->jolt_yaw;
    out_ang[2] += s->jolt_roll;
}

void ads_apply_viewmodel_pose(const float eye_pos[3], const float eye_ang[3],
                             float shift_fwd, float shift_right, float shift_up,
                             float unroll_deg, float eased, float out_pos[3], float out_ang[3])
{
    float fwd[3], right[3], up[3];
    viewmodel_axes(eye_ang, fwd, right, up);
    for (int i = 0; i < 3; ++i)
        out_pos[i] = eye_pos[i] + fwd[i] * (shift_fwd * eased) +
                     right[i] * (shift_right * eased) + up[i] * (shift_up * eased);
    out_ang[0] = eye_ang[0];
    out_ang[1] = eye_ang[1];
    out_ang[2] = eye_ang[2] + unroll_deg * eased;
}

// Apex Legends ptpov_vinson sprint_0.cast (21 frames @ 36 FPS) converted to Source 1 camera space
// (+X forward, +Y left, +Z up) via P = [z, x, y]. Both hands stay locked to def_c_base (<= 0.006 in).
static const float sprint_idle_pos[3] = {8.596368f, -3.148534f, -5.452940f};
static const AdsSlideKey sprint_keys[21] = {
    {{+7.490866f, -2.472732f, -7.535034f}, {-0.411960f, -0.010491f, +0.160856f, +0.896830f}},
    {{+7.346745f, -2.459494f, -7.519296f}, {-0.416834f, -0.011033f, +0.124064f, +0.900409f}},
    {{+7.188180f, -2.560253f, -7.545259f}, {-0.418325f, +0.000118f, +0.110188f, +0.901589f}},
    {{+6.993951f, -2.911487f, -7.777615f}, {-0.418504f, +0.020660f, +0.099079f, +0.902558f}},
    {{+6.825869f, -3.444828f, -8.293080f}, {-0.417626f, +0.040816f, +0.091814f, +0.903046f}},
    {{+6.697173f, -4.017497f, -8.912814f}, {-0.416444f, +0.057588f, +0.089873f, +0.902873f}},
    {{+6.608183f, -4.477285f, -9.456649f}, {-0.415210f, +0.068353f, +0.095069f, +0.902159f}},
    {{+6.560874f, -4.675152f, -9.736889f}, {-0.414267f, +0.069622f, +0.108543f, +0.900974f}},
    {{+6.630841f, -4.523787f, -9.281900f}, {-0.412840f, +0.047816f, +0.134945f, +0.899481f}},
    {{+6.780728f, -4.152590f, -8.384058f}, {-0.408684f, +0.008380f, +0.170509f, +0.896568f}},
    {{+6.928349f, -3.754021f, -7.937390f}, {-0.402045f, -0.027955f, +0.203514f, +0.892278f}},
    {{+7.100070f, -3.440169f, -8.003742f}, {-0.392046f, -0.058619f, +0.234933f, +0.887508f}},
    {{+7.281735f, -3.269995f, -8.053803f}, {-0.381937f, -0.073100f, +0.261193f, +0.883493f}},
    {{+7.455316f, -3.141857f, -8.107759f}, {-0.375794f, -0.065750f, +0.278743f, +0.881339f}},
    {{+7.648267f, -2.947889f, -8.170184f}, {-0.371753f, -0.056445f, +0.292964f, +0.879082f}},
    {{+7.823398f, -2.740851f, -8.218968f}, {-0.370181f, -0.045242f, +0.302948f, +0.877008f}},
    {{+7.944148f, -2.574043f, -8.236464f}, {-0.370931f, -0.031908f, +0.307858f, +0.875566f}},
    {{+7.987292f, -2.497226f, -8.189773f}, {-0.374166f, -0.016869f, +0.306354f, +0.875136f}},
    {{+7.898326f, -2.493653f, -7.992958f}, {-0.384641f, -0.007571f, +0.279576f, +0.879677f}},
    {{+7.688505f, -2.483220f, -7.709347f}, {-0.400012f, -0.006959f, +0.223809f, +0.888736f}},
    {{+7.490866f, -2.472732f, -7.535034f}, {-0.411960f, -0.010491f, +0.160856f, +0.896830f}},
};

static void quat_slerp_xyzw(const float a[4], const float b[4], float t, float out[4])
{
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float sb[4] = {b[0], b[1], b[2], b[3]};
    if (dot < 0.0f) {
        dot = -dot;
        for (unsigned i = 0; i < 4; ++i)
            sb[i] = -sb[i];
    }
    float wa = 1.0f - t, wb = t;
    if (dot < 0.9995f) {
        const float theta = acosf(clampf(dot, -1.0f, 1.0f));
        const float sn = sinf(theta);
        if (sn > 1e-6f) {
            wa = sinf((1.0f - t) * theta) / sn;
            wb = sinf(t * theta) / sn;
        }
    }
    float len2 = 0.0f;
    for (unsigned i = 0; i < 4; ++i) {
        out[i] = wa * a[i] + wb * sb[i];
        len2 += out[i] * out[i];
    }
    const float inv = len2 > 1e-12f ? 1.0f / sqrtf(len2) : 1.0f;
    for (unsigned i = 0; i < 4; ++i)
        out[i] *= inv;
}

static void quat_to_mat3(const float q[4], float m[3][3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0][0] = 1.0f - 2.0f * (y * y + z * z);
    m[0][1] = 2.0f * (x * y - w * z);
    m[0][2] = 2.0f * (x * z + w * y);
    m[1][0] = 2.0f * (x * y + w * z);
    m[1][1] = 1.0f - 2.0f * (x * x + z * z);
    m[1][2] = 2.0f * (y * z - w * x);
    m[2][0] = 2.0f * (x * z - w * y);
    m[2][1] = 2.0f * (y * z + w * x);
    m[2][2] = 1.0f - 2.0f * (x * x + y * y);
}

static void mat3_to_qangles(const float m[3][3], float ang[3])
{
    const float horiz = sqrtf(m[0][0] * m[0][0] + m[1][0] * m[1][0]);
    if (horiz > 1e-4f) {
        ang[0] = atan2f(-m[2][0], horiz) / rad_per_deg;
        ang[1] = atan2f(m[1][0], m[0][0]) / rad_per_deg;
        ang[2] = atan2f(m[2][1], m[2][2]) / rad_per_deg;
    } else {
        ang[0] = atan2f(-m[2][0], horiz) / rad_per_deg;
        ang[1] = atan2f(-m[0][1], m[1][1]) / rad_per_deg;
        ang[2] = 0.0f;
    }
}

void ads_loco_reset(AdsLocoState *s)
{
    if (s)
        memset(s, 0, sizeof(*s));
}

static void sample_sprint_delta(bool r99, float phase, float out_dp[3], float out_quat[4])
{
    const AdsSlideKey *keys = r99 ? r99_sprint_keys : sprint_keys;
    const float *idle_pos = r99 ? r99_idle_pos : sprint_idle_pos;
    const float ph = clampf(phase, 0.0f, 20.0f);
    const unsigned f0 = (unsigned)ph < 20u ? (unsigned)ph : 19u;
    const unsigned f1 = f0 + 1u;
    const float frac = ph - (float)f0;
    for (unsigned i = 0; i < 3; ++i) {
        const float p = keys[f0].pos[i] + (keys[f1].pos[i] - keys[f0].pos[i]) * frac;
        out_dp[i] = p - idle_pos[i];
    }
    quat_slerp_xyzw(keys[f0].quat, keys[f1].quat, frac, out_quat);
}

static void sample_slide_keys(bool r99, float frame, float out_dp[3], float out_quat[4])
{
    const AdsSlideKey *keys = r99 ? r99_sprintslide_keys : sprintslide_keys;
    const float max_f = (float)(ADS_SLIDE_KEY_COUNT - 1);
    const float ph = clampf(frame, 0.0f, max_f);
    const unsigned f0 = (unsigned)ph < (unsigned)(ADS_SLIDE_KEY_COUNT - 1)
        ? (unsigned)ph : (unsigned)(ADS_SLIDE_KEY_COUNT - 2);
    const unsigned f1 = f0 + 1u;
    const float frac = ph - (float)f0;
    for (unsigned i = 0; i < 3; ++i)
        out_dp[i] = keys[f0].pos[i] + (keys[f1].pos[i] - keys[f0].pos[i]) * frac;
    quat_slerp_xyzw(keys[f0].quat, keys[f1].quat, frac, out_quat);
}

static void tick_crouch(AdsLocoState *s, AdsLocoInput in, float dt,
                        bool was_sprinting, float prev_sprint_blend, float prev_sprint_phase)
{
    const float *idle_pos = s->r99 ? r99_idle_pos : sprint_idle_pos;
    const float *crouch_pos = s->r99 ? r99_crouch_pivot_pos : crouch_pivot_pos;
    if (!in.on_ground)
        s->crouch_ground_timer = 0.0f;
    else if (s->crouch_ground_timer < ADS_CROUCH_LAND_DELAY)
        s->crouch_ground_timer = fminf(1.0f, s->crouch_ground_timer + dt);

    if (!in.crouch_enabled) {
        s->crouch_blend = 0.0f;
        s->slide_active = false;
        s->slide_frame = 0.0f;
        s->slide_xfade = 1.0f;
        return;
    }

    // Airborne never triggers crouch; after landing, require continuous grounded time >= 0.35s
    // so bhop crouch-jumps never jitter the weapon, while grounded crouch stays 0ms instant.
    const bool grounded_ready = in.on_ground && s->crouch_ground_timer >= ADS_CROUCH_LAND_DELAY;
    const bool want = grounded_ready && in.ducking && !in.crouch_blocked;

    // Sprint -> Crouch triggers authentic Apex sprintslide_0.cast from frame 4 (the downward
    // slide sweep) with a 0.26s crossfade from the live sprint pose, skipping the -17 deg lead-in
    // frames so the gun never twitches upward before sliding into the -59.8 deg crouch pose.
    if (want && !s->slide_active && s->crouch_blend < 0.15f && was_sprinting) {
        const float q_ident[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        float dp_sp[3], q_sp[4];
        sample_sprint_delta(s->r99, prev_sprint_phase, dp_sp, q_sp);
        const float b = clampf(prev_sprint_blend, 0.0f, 1.0f);
        const float sw = b * b * (3.0f - 2.0f * b);
        quat_slerp_xyzw(q_ident, q_sp, sw, s->slide_from_quat);
        // Preserve camera-space translation while moving the rotation pivot to crouch.
        float r_from[3][3];
        quat_to_mat3(s->slide_from_quat, r_from);
        for (unsigned r = 0; r < 3; ++r) {
            const float *row = r_from[r];
            const float t_from = idle_pos[r] + dp_sp[r] * sw
                - (row[0] * idle_pos[0] + row[1] * idle_pos[1] + row[2] * idle_pos[2]);
            s->slide_from_pivot[r] = crouch_pos[r];
            s->slide_from_dp[r] = t_from
                + (row[0] * crouch_pos[0] + row[1] * crouch_pos[1] + row[2] * crouch_pos[2])
                - crouch_pos[r];
        }
        memcpy(s->slide_cur_dp, s->slide_from_dp, sizeof(s->slide_cur_dp));
        memcpy(s->slide_cur_quat, s->slide_from_quat, sizeof(s->slide_cur_quat));
        memcpy(s->slide_cur_pivot, s->slide_from_pivot, sizeof(s->slide_cur_pivot));
        s->slide_active = true;
        s->slide_frame = 4.0f;
        s->slide_xfade = 0.0f;
        s->slide_from_walk = 1.0f - sw;
        s->sprint_recent_timer = 0.0f;
        s->crouch_blend = 1.0f;
        s->sprint_blend = 0.0f;
        s->sprint_latched = false;
        s->sprint_hold_timer = 0.0f;
        s->sprint_exit_grace = 0.0f;
        s->sprint_phase = 0.0f;
        return; // Present the captured pose for one frame, even at low FPS.
    }

    if (s->slide_active) {
        if (!want) {
            const float rate = in.crouch_blocked ? 22.0f : 16.0f;
            s->crouch_blend += (0.0f - s->crouch_blend) * (1.0f - expf(-rate * dt));
            if (s->crouch_blend < 1e-4f) {
                s->crouch_blend = 0.0f;
                s->slide_active = false;
                s->slide_frame = 0.0f;
            }
            return;
        }
        const float max_f = (float)(ADS_SLIDE_KEY_COUNT - 1);
        s->slide_frame = fminf(max_f, s->slide_frame + 22.0f * dt);
        float sl_dp[3], sl_quat[4];
        sample_slide_keys(s->r99, s->slide_frame, sl_dp, sl_quat);
        s->slide_xfade = fminf(1.0f, s->slide_xfade + dt / 0.26f);
        const float x = s->slide_xfade;
        const float t = x * x * (3.0f - 2.0f * x);
        for (unsigned i = 0; i < 3; ++i) {
            s->slide_cur_dp[i] = s->slide_from_dp[i] + (sl_dp[i] - s->slide_from_dp[i]) * t;
            s->slide_cur_pivot[i] = crouch_pos[i];
        }
        quat_slerp_xyzw(s->slide_from_quat, sl_quat, t, s->slide_cur_quat);
        s->crouch_blend = 1.0f;
        if (s->slide_frame >= max_f && s->slide_xfade >= 1.0f) {
            s->slide_active = false;
            s->slide_frame = 0.0f;
        }
        return;
    }

    // Normal grounded crouch: zero-delay, critically-damped monotonic blend (no bounce).
    const float target = want ? 1.0f : 0.0f;
    const float rate = want ? 12.5f : (in.crouch_blocked ? 22.0f : 14.5f);
    s->crouch_blend += (target - s->crouch_blend) * (1.0f - expf(-rate * dt));
    if (s->crouch_blend < 1e-4f && !want)
        s->crouch_blend = 0.0f;
    else if (s->crouch_blend > 0.9999f && want)
        s->crouch_blend = 1.0f;
}

void ads_loco_tick(AdsLocoState *s, AdsLocoInput in)
{
    if (!s)
        return;
    const float dt = isfinite(in.dt) && in.dt > 0.0f ? fminf(in.dt, 0.1f) : 0.0f;
    if (dt <= 0.0f)
        return;
    s->r99 = ads_is_r99();
    const float speed = isfinite(in.speed_xy) && in.speed_xy > 0.0f ? in.speed_xy : 0.0f;
    const float vfwd = isfinite(in.vel_fwd) ? in.vel_fwd : 0.0f;
    const float vright = isfinite(in.vel_right) ? in.vel_right : 0.0f;
    // Keep the visual pose through a brief W release without extending the sprint latch.
    const bool deploy_hold = in.deploy_active;
    const bool eligible = in.on_ground && in.sprint_enabled && in.crouch_enabled &&
                          !in.sprint_blocked && !deploy_hold && !in.crouch_blocked && in.ads_eased <= 0.02f;
    if (!eligible)
        s->sprint_recent_timer = 0.0f;
    else
        s->sprint_recent_timer = fmaxf(0.0f, s->sprint_recent_timer - dt);
    const bool was_sprinting = eligible && (s->sprint_latched || s->sprint_recent_timer > 0.0f);
    const float prev_sprint_blend = s->sprint_blend;
    const float prev_sprint_phase = s->sprint_phase;

    if (deploy_hold || in.deploy_handoff)
        s->sprint_soft_timer = 0.45f;
    else
        s->sprint_soft_timer = fmaxf(0.0f, s->sprint_soft_timer - dt);

    // Sprint hysteresis + continuous grounded confirmation delay:
    // Healthy diagonal W+A forward component is 220*cos(45)=155.6 u/s, so 145 enter / 132 exit
    // activates on W and W+A/W+D while staying in walk sway on A/D, S, Shift-walk (85), crouch (75).
    // Requiring 0.35s of continuous grounded speed prevents bhop landings from jittering into sprint.
    // Pre-charge sprint_hold_timer while running through deploy so the settle tail hands off cleanly
    // into sprint without a stiff 0.35s idle pause.
    const bool hold_blocked = in.sprint_blocked || in.ducking || in.ads_eased > 0.02f || !in.sprint_enabled;
    const bool blocked = hold_blocked || deploy_hold;
    if (hold_blocked || !in.on_ground || vfwd < ADS_SPRINT_ENTER_FWD_SPEED)
        s->sprint_hold_timer = 0.0f;
    else if (!s->sprint_latched)
        s->sprint_hold_timer = fminf(1.0f, s->sprint_hold_timer + dt);

    if (blocked) {
        s->sprint_latched = false;
        s->sprint_exit_grace = 0.0f;
    } else if (vfwd < ADS_SPRINT_EXIT_FWD_SPEED) {
        // Brief 0.05s slowdown grace avoids a 1-2 frame pull-back twitch when pressing crouch
        // right as forward speed drops from sprint to duck speed.
        if (s->sprint_latched) {
            s->sprint_exit_grace += dt;
            if (s->sprint_exit_grace >= 0.05f) {
                s->sprint_latched = false;
                s->sprint_exit_grace = 0.0f;
            }
        }
    } else {
        s->sprint_exit_grace = 0.0f;
        if (!s->sprint_latched && s->sprint_hold_timer >= ADS_SPRINT_ENTER_DELAY)
            s->sprint_latched = true;
    }

    if (eligible && s->sprint_latched && !in.ducking && vfwd >= ADS_SPRINT_EXIT_FWD_SPEED)
        s->sprint_recent_timer = 0.25f;
    const bool hold_pose = s->sprint_recent_timer > 0.0f && !s->sprint_latched && !in.ducking;
    const float target_sprint = s->sprint_latched ? 1.0f : (hold_pose ? prev_sprint_blend : 0.0f);
    const float enter_rate = s->sprint_soft_timer > 0.0f ? 5.2f : 9.5f;
    const float blend_rate = s->sprint_latched ? enter_rate : (in.sprint_blocked || deploy_hold || in.ads_eased > 0.02f ? 26.0f : 9.0f);
    s->sprint_blend += (target_sprint - s->sprint_blend) * (1.0f - expf(-blend_rate * dt));
    if (s->sprint_blend < 1e-4f && !s->sprint_latched)
        s->sprint_blend = 0.0f;
    else if (s->sprint_blend > 0.9999f && s->sprint_latched)
        s->sprint_blend = 1.0f;

    if (s->sprint_blend > 0.0f) {
        const float rate_scale = in.on_ground ? clampf(speed / 220.0f, 0.72f, 1.18f) : 0.35f;
        s->sprint_phase = fmodf(s->sprint_phase + dt * 36.0f * rate_scale, 20.0f);
    } else {
        s->sprint_phase = 0.0f;
    }

    tick_crouch(s, in, dt, was_sprinting, prev_sprint_blend, prev_sprint_phase);
    if (s->slide_active && s->slide_xfade == 0.0f && s->crouch_blend == 1.0f)
        return;

    // Apex mp_weapon_vinson walk bob (bob_cycle_time = 0.40s half-stride -> 0.80s full cycle, max 173 u/s)
    const bool loco_suppressed = in.sprint_blocked || deploy_hold;
    const bool moving = in.on_ground && speed > 12.0f && !loco_suppressed;
    const float target_amp = moving ? clampf((speed - 12.0f) / (173.0f - 12.0f), 0.0f, 1.0f) : 0.0f;
    s->bob_amp += (target_amp - s->bob_amp) * (1.0f - expf(-10.0f * dt));
    if (s->bob_amp < 1e-4f && target_amp == 0.0f)
        s->bob_amp = 0.0f;
    if (s->bob_amp > 0.0f) {
        const float freq_scale = 0.65f + 0.35f * clampf(speed / 173.0f, 0.0f, 1.25f);
        s->bob_phase = fmodf(s->bob_phase + dt * (6.2831853f / 0.80f) * freq_scale, 6.2831853f);
    }

    const float target_fwd = in.on_ground && !loco_suppressed ? clampf(vfwd / 173.0f, -1.0f, 1.0f) : 0.0f;
    const float target_side = in.on_ground && !loco_suppressed ? clampf(vright / 173.0f, -1.0f, 1.0f) : 0.0f;
    const float sway_k = 1.0f - expf(-9.0f * dt);
    s->sway_fwd += (target_fwd - s->sway_fwd) * sway_k;
    s->sway_side += (target_side - s->sway_side) * sway_k;
    if (fabsf(s->sway_fwd) < 1e-4f && target_fwd == 0.0f)
        s->sway_fwd = 0.0f;
    if (fabsf(s->sway_side) < 1e-4f && target_side == 0.0f)
        s->sway_side = 0.0f;

}

void ads_apply_locomotion(const AdsLocoState *s, const float base_pos[3], const float base_ang[3],
                          float ads_eased, float out_pos[3], float out_ang[3])
{
    if (!base_pos || !base_ang || !out_pos || !out_ang)
        return;
    for (unsigned i = 0; i < 3; ++i) {
        out_pos[i] = base_pos[i];
        out_ang[i] = base_ang[i];
    }
    if (!s)
        return;
    const float hip_w = clampf(1.0f - ads_eased, 0.0f, 1.0f);
    if (hip_w <= 1e-4f)
        return;
    const float b = clampf(s->sprint_blend, 0.0f, 1.0f) * hip_w;
    const float sw = b * b * (3.0f - 2.0f * b);
    const float cw = clampf(s->crouch_blend, 0.0f, 1.0f) * hip_w;
    const float x = s->slide_xfade;
    const float captured = s->slide_active ? s->slide_from_walk * (1.0f - x * x * (3.0f - 2.0f * x)) : 0.0f;
    const float sway_w = ((1.0f - sw) * (1.0f - cw) + captured * cw) * hip_w;
    const float walk_w = s->bob_amp * sway_w;
    if (sw <= 1e-4f && cw <= 1e-4f && walk_w <= 1e-4f &&
        fabsf(s->sway_fwd) * sway_w <= 1e-4f && fabsf(s->sway_side) * sway_w <= 1e-4f)
        return;

    const float *idle_pos = s->r99 ? r99_idle_pos : sprint_idle_pos;
    const float *crouch_pos = s->r99 ? r99_crouch_pivot_pos : crouch_pivot_pos;
    // 1. Sample 21-frame Apex sprint_0.cast and/or Apex crouch/sprintslide pose.
    float pivot[3] = {idle_pos[0], idle_pos[1], idle_pos[2]};
    float p_target[3] = {idle_pos[0], idle_pos[1], idle_pos[2]};
    float r_pose[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const float q_ident[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const float *cr_pivot = s->slide_active ? s->slide_cur_pivot : crouch_pos;
    const float *cr_dp = s->slide_active ? s->slide_cur_dp : (s->r99 ? r99_crouch_hold_dpos : crouch_hold_dpos);
    const float *cr_quat = s->slide_active ? s->slide_cur_quat : (s->r99 ? r99_crouch_hold_quat : crouch_hold_quat);
    float dp_sp[3] = {0.0f, 0.0f, 0.0f};
    float q_sp[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (sw > 1e-4f)
        sample_sprint_delta(s->r99, s->sprint_phase, dp_sp, q_sp);
    if (sw > 1e-4f && cw <= 1e-4f) {
        float q_blend[4];
        quat_slerp_xyzw(q_ident, q_sp, sw, q_blend);
        quat_to_mat3(q_blend, r_pose);
        for (unsigned i = 0; i < 3; ++i)
            p_target[i] = pivot[i] + dp_sp[i] * sw;
    } else if (cw > 1e-4f && sw <= 1e-4f) {
        float q_blend[4];
        quat_slerp_xyzw(q_ident, cr_quat, cw, q_blend);
        quat_to_mat3(q_blend, r_pose);
        for (unsigned i = 0; i < 3; ++i) {
            pivot[i] = cr_pivot[i];
            p_target[i] = pivot[i] + cr_dp[i] * cw;
        }
    } else if (sw > 1e-4f && cw > 1e-4f) {
        const float w_sum = sw + cw;
        const float mix = cw / w_sum;
        const float w_tot = fminf(1.0f, w_sum);
        float dp_mix[3], q_mix[4], q_blend[4];
        for (unsigned i = 0; i < 3; ++i) {
            pivot[i] = idle_pos[i] + (cr_pivot[i] - idle_pos[i]) * mix;
            dp_mix[i] = dp_sp[i] + (cr_dp[i] - dp_sp[i]) * mix;
        }
        quat_slerp_xyzw(q_sp, cr_quat, mix, q_mix);
        quat_slerp_xyzw(q_ident, q_mix, w_tot, q_blend);
        quat_to_mat3(q_blend, r_pose);
        for (unsigned i = 0; i < 3; ++i)
            p_target[i] = pivot[i] + dp_mix[i] * w_tot;
    }

    // 2. Add restrained Apex mp_weapon_vinson figure-8 walk bob + subtle strafe tilt
    //    pivoted around the active pose pivot, cross-faded out during sprint.
    const float sn = sinf(s->bob_phase);
    const float c2 = -cosf(2.0f * s->bob_phase);
    const float vert_bob = 0.19f * c2;
    const float lat_bob = 0.10f * sn;

    const float walk_ang[3] = {
        (0.75f * vert_bob) * walk_w,
        (-1.70f * lat_bob) * walk_w,
        (1.20f * lat_bob) * walk_w + 0.85f * s->sway_side * sway_w
    };
    float wf[3], wr[3], wu[3], r_walk[3][3];
    viewmodel_axes(walk_ang, wf, wr, wu);
    for (unsigned i = 0; i < 3; ++i) {
        r_walk[i][0] = wf[i];
        r_walk[i][1] = -wr[i];
        r_walk[i][2] = wu[i];
    }

    // Compose R_local = r_pose * r_walk around pivot, then apply linear walk bob.
    float r_local[3][3] = {{0}}, r_final[3][3] = {{0}}, cam[3][4];
    camera_matrix(base_pos, base_ang, cam);
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned c = 0; c < 3; ++c)
            for (unsigned k = 0; k < 3; ++k)
                r_local[r][c] += r_pose[r][k] * r_walk[k][c];
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned c = 0; c < 3; ++c)
            for (unsigned k = 0; k < 3; ++k)
                r_final[r][c] += cam[r][k] * r_local[k][c];

    float t_local[3];
    for (unsigned r = 0; r < 3; ++r)
        t_local[r] = p_target[r] - (r_local[r][0] * pivot[0] +
                                    r_local[r][1] * pivot[1] +
                                    r_local[r][2] * pivot[2]);
    // The captured walk rotation was applied about the sprint pivot, after pose sampling.
    // Its amplitude already fades with captured; compensate only its share of the sway.
    if (captured > 0.0f && sway_w > 0.0f) {
        const float share = captured * cw * hip_w / sway_w;
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned c = 0; c < 3; ++c)
                t_local[r] += share * (r_local[r][c] - r_pose[r][c]) * (pivot[c] - idle_pos[c]);
    }
    // Source 1 camera space: +X forward, +Y left (-right), +Z up.
    t_local[0] += -0.05f * s->sway_fwd * sway_w;
    t_local[1] += -(0.09f * sn * walk_w + 0.08f * s->sway_side * sway_w);
    t_local[2] += (0.11f * c2 * walk_w - 0.06f * fabsf(s->sway_fwd) * sway_w);

    for (unsigned r = 0; r < 3; ++r)
        out_pos[r] = base_pos[r] + cam[r][0] * t_local[0] + cam[r][1] * t_local[1] + cam[r][2] * t_local[2];
    mat3_to_qangles(r_final, out_ang);
}

static FILE *open_ini(const wchar_t *path, bool write)
{
    if (!path)
        return NULL;
#ifdef _WIN32
    // The Windows CRT opener preserves Unicode paths. Parsing uses standard C stdio.
    return _wfopen(path, write ? L"wb" : L"rb");
#else
    char narrow[4096];
    const size_t count = wcstombs(narrow, path, sizeof(narrow));
    return count < sizeof(narrow) ? fopen(narrow, write ? "wb" : "rb") : NULL;
#endif
}

static bool valid_key(long value, const int keys[ADS_KEY_COUNT])
{
    for (unsigned i = 0; i < ADS_KEY_COUNT; ++i)
        if (keys[i] == value)
            return true;
    return false;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s))
        ++s;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1]))
        *--end = '\0';
    return s;
}

static int clamp_appearance(long value, int max)
{
    return value < 0 ? 0 : value > max ? max : (int)value;
}

static int quantize_appearance(long value)
{
    const int pct = value < ADS_APPEARANCE_MIN_PCT ? ADS_APPEARANCE_MIN_PCT
                  : value > ADS_APPEARANCE_MAX_PCT ? ADS_APPEARANCE_MAX_PCT : (int)value;
    return (pct - ADS_APPEARANCE_MIN_PCT + ADS_APPEARANCE_STEP_PCT / 2) / ADS_APPEARANCE_STEP_PCT *
           ADS_APPEARANCE_STEP_PCT + ADS_APPEARANCE_MIN_PCT;
}

bool ads_config_load_ini(AdsConfig *cfg, const wchar_t *path)
{
    FILE *file = open_ini(path, false);
    if (!file)
        return false;
    AdsConfig parsed;
    ChapterOptions options = {0};
    config_fields_defaults(&parsed);
    bool parsed_low_ammo = true, parsed_max = !ads_is_r99();
    bool parsed_sprint = true, parsed_crouch = true, parsed_kill_fb = !ads_is_r99();
    bool legacy_r99_indep_off = false;
    unsigned points[ADS_EVO_FIELDS];
    memcpy(points, default_pts, sizeof(points));
    long dark = 100, vfx = ads_is_r99() ? R99_DEFAULT_VFX_PCT : 100;
    int preset = 1, volume = 100, evo_volume = 100;
    int threat_mode = ads_is_r99() ? R99_THREAT_ALL : R99_THREAT_OFF;
    char line[256];
    bool first = true;
    while (fgets(line, sizeof(line), file)) {
        const bool bom = first && !strncmp(line, "\xef\xbb\xbf", 3);
        first = false;
        if (!strchr(line, '\n') && !feof(file)) {
            int ch;
            do { ch = fgetc(file); } while (ch != '\n' && ch != EOF);
            continue;
        }
        char *name = trim(line + (bom ? 3 : 0));
        char *value = strchr(name, '=');
        if (!value || *name == ';' || *name == '#' || *name == '[')
            continue;
        *value++ = '\0';
        name = trim(name);
        char *comment = strpbrk(value, ";#");
        if (comment)
            *comment = '\0';
        value = trim(value);
        // Legacy setting: D3D9 is now the only backend.
        if (!strcmp(name, "vfx_backend") || !strcmp(name, "gunfire_preset"))
            continue;
        if (!strcmp(name, "indep_gunfire")) {
            if (ads_is_r99() && !strcmp(value, "0")) legacy_r99_indep_off = true;
            continue;
        }
        char *end;
        errno = 0;
        const long n = strtol(value, &end, 0);
        if (end == value || *end || errno == ERANGE)
            continue;
        if (!strcmp(name, "optic") && n >= 0 && n < optic_count())
            parsed.optic = (int)n;
        else if (!strcmp(name, "ads_vk") && valid_key(n, ads_keys))
            parsed.ads_vk = (int)n;
        else if (!strcmp(name, "optic_vk") && valid_key(n, optic_keys))
            parsed.optic_vk = (int)n;
        else if (!strcmp(name, "ads_toggle") && (n == 0 || n == 1))
            parsed.ads_toggle = n != 0;
        else if (!strcmp(name, "fov_zoom") && (n == 0 || n == 1))
            parsed.fov_zoom = n != 0;
        else if (!strcmp(name, "one_kill_evo") && (n == 0 || n == 1))
            parsed.one_kill_evo = n != 0;
        else if (!strcmp(name, "tactical_reload") && (n == 0 || n == 1))
            parsed.tactical_reload = n != 0;
        else if (!strcmp(name, "low_ammo_cue") && (n == 0 || n == 1))
            parsed_low_ammo = n != 0;
        else if (!strcmp(name, "sprint_anim") && (n == 0 || n == 1))
            parsed_sprint = n != 0;
        else if (!strcmp(name, "crouch_anim") && (n == 0 || n == 1))
            parsed_crouch = n != 0;
        else if (!strcmp(name, "kill_feedback") && (n == 0 || n == 1))
            parsed_kill_fb = n != 0;
        else if (!strcmp(name, "evo_max_stage_fx") && (n == 0 || n == 1))
            parsed_max = n != 0;
        else if (!strcmp(name, "evo_tier_pts"))
            points[ADS_EVO_TIER] = valid_points(ADS_EVO_TIER, n);
        else if (!strcmp(name, "evo_common_pts"))
            points[ADS_EVO_COMMON] = valid_points(ADS_EVO_COMMON, n);
        else if (!strcmp(name, "evo_special_pts"))
            points[ADS_EVO_SPECIAL] = valid_points(ADS_EVO_SPECIAL, n);
        else if (!strcmp(name, "evo_boss_pts"))
            points[ADS_EVO_BOSS] = valid_points(ADS_EVO_BOSS, n);
        else if (!strcmp(name, "gunfire_sound"))
            preset = n;
        else if (!strcmp(name, "gunfire_vol_pct"))
            volume = n;
        else if (!strcmp(name, "evo_vol_pct"))
            evo_volume = n;
        else if (!strcmp(name, "dark_bright_pct"))
            dark = n;
        else if (!strcmp(name, "vfx_bright_pct"))
            vfx = n;
        else if (!strcmp(name, "evo_start_max") && (n == 0 || n == 1))
            options.start_max = n;
        else if (!strcmp(name, "random_skin") && (n == 0 || n == 1))
            options.random_skin = n;
        else if (!strcmp(name, "skins_used") && n >= 0 && n <= (ads_is_r99()?3:15))
            options.skins_used = (unsigned)n;
        else if (!strcmp(name, "skin_variant"))
            parsed.skin_variant = ads_is_r99() ? (n == 1) : clamp_appearance(n, 3);
        else if (!strcmp(name, "metallic_pct") || (ads_is_r99() && !strcmp(name, "metal_pct")))
            parsed.metal_pct = quantize_appearance(n);
        else if (!strcmp(name, "gloss_pct"))
            parsed.gloss_pct = quantize_appearance(n);
        else if (ads_is_r99() && !strcmp(name, "threat_highlight_mode") && n >= 0 && n < R99_THREAT_MODES)
            threat_mode = (int)n;
    }
    const bool read_ok = !ferror(file);
    if (fclose(file) || !read_ok)
        return false;
    *cfg = parsed;
    if (!options.random_skin || !(options.skins_used & (1u << parsed.skin_variant)))
        options.skins_used = 0;
    settings->chapters = options;
    /* Auto-migrate V1 R-99 INI (where indep_gunfire=0 was written before gunfire existed). */
    if (legacy_r99_indep_off && !parsed_low_ammo) parsed_low_ammo = true;
    settings->low_ammo_cue_setting = parsed_low_ammo;
    settings->sprint_anim_setting = parsed_sprint;
    settings->crouch_anim_setting = parsed_crouch;
    settings->kill_feedback_setting = parsed_kill_fb;
    settings->independent = true;
    memcpy(settings->evo_pts, points, sizeof(points));
    settings->max_stage_fx = parsed_max;
    ads_config_gunfire_preset_set(preset);
    ads_config_gunfire_vol_pct_set(volume);
    ads_config_evo_vol_pct_set(evo_volume);
    settings->dark_bright_pct = quantize_appearance(dark);
    settings->vfx_bright_pct = quantize_appearance(vfx);
    settings->threat_mode = threat_mode;
    return true;
}

bool ads_config_save_ini(const AdsConfig *cfg, const wchar_t *path)
{
    if (cfg->optic < 0 || cfg->optic >= optic_count() ||
        !valid_key(cfg->ads_vk, ads_keys) || !valid_key(cfg->optic_vk, optic_keys))
        return false;
    FILE *file = open_ini(path, true);
    if (!file)
        return false;
    const bool written = fprintf(file, "[%s]\noptic=%d\nads_vk=%d\noptic_vk=%d\n"
                                 "ads_toggle=%d\nfov_zoom=%d\none_kill_evo=%d\ntactical_reload=%d\n"
                                 "skin_variant=%d\nmetallic_pct=%d\ngloss_pct=%d\nlow_ammo_cue=%d\n"
                                 "indep_gunfire=%d\ngunfire_sound=%d\ngunfire_vol_pct=%d\nevo_vol_pct=%d\ndark_bright_pct=%d\nvfx_bright_pct=%d\n"
                                 "evo_tier_pts=%u\nevo_common_pts=%u\nevo_special_pts=%u\nevo_boss_pts=%u\nevo_max_stage_fx=%d\n"
                                 "sprint_anim=%d\ncrouch_anim=%d\nkill_feedback=%d\nevo_start_max=%d\nrandom_skin=%d\nskins_used=%u\n",
                                 ads_is_r99() ? "kanouaya_r99" : "kanouaya_flatline", cfg->optic, cfg->ads_vk, cfg->optic_vk,
                                 cfg->ads_toggle, cfg->fov_zoom, cfg->one_kill_evo, cfg->tactical_reload,
                                 ads_is_r99() ? (cfg->skin_variant == 1) : clamp_appearance(cfg->skin_variant, 3), quantize_appearance(cfg->metal_pct),
                                 quantize_appearance(cfg->gloss_pct), settings->low_ammo_cue_setting,
                                 settings->independent, settings->preset_id, settings->volume_pct, settings->evo_volume_pct, settings->dark_bright_pct, settings->vfx_bright_pct,
                                 settings->evo_pts[ADS_EVO_TIER], settings->evo_pts[ADS_EVO_COMMON], settings->evo_pts[ADS_EVO_SPECIAL],
                                 settings->evo_pts[ADS_EVO_BOSS], settings->max_stage_fx,
                                 settings->sprint_anim_setting, settings->crouch_anim_setting, settings->kill_feedback_setting, settings->chapters.start_max,
                                 settings->chapters.random_skin, settings->chapters.skins_used) >= 0 &&
                                 (!ads_is_r99() || fprintf(file, "threat_highlight_mode=%d\n", settings->threat_mode) >= 0);
    return fclose(file) == 0 && written;
}
