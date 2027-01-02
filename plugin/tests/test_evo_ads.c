#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef near

#include "ads_state.h"
#include "evo_state.h"
#include "vent_anim_data.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

_Static_assert(ADS_VM_IDLE == 2 && ADS_VM_FIRE == 5 && ADS_VM_FIRE_LAYER == 6 &&
               ADS_VM_RELOAD == 7 && ADS_VM_RELOAD_LAYER == 8 && ADS_VM_MELEE == 9 && ADS_VM_MELEE_LAYER == 10 &&
               ADS_VM_ADS_IDLE == 38 && ADS_VM_ADS_FIRE == 39 && ADS_VM_RELOAD_TAC == 40 &&
               ADS_VM_RELOAD_TAC_LAYER == 41 && ADS_VM_FIRE_VAR1 == 42 && ADS_VM_FIRE_VAR1_LAYER == 43 &&
               ADS_VM_FIRE_VAR2 == 44 && ADS_VM_FIRE_VAR2_LAYER == 45 && ADS_VM_ADS_FIRE_LAYER == 46,
               "compiled viewmodel sequence ABI");
_Static_assert(VENT_BONE_COUNT == EVO_VENT_COUNT && VENT_IDLE_FRAMES == 101 && VENT_KILL_FRAMES == 21,
               "generated vent animation dimensions");

static void near(double actual, double expected, double tolerance)
{
    if (fabs(actual - expected) <= tolerance)
        return;
    fprintf(stderr, "actual %.9f, expected %.9f (+/- %.9f)\n", actual, expected, tolerance);
    assert(false);
}

static void test_scoring(void)
{
    EvoState s = {0};
    assert(evo_on_level_name(&s, "maps/C1M1_Hotel.bsp"));
    assert(!evo_on_level_name(&s, "maps\\c1m1_hotel.bsp"));
    const EvoVictim victim = {2, 42};
    assert(evo_record_kill(&s, EVO_KILL_COMMON, (EvoVictim){1, 0},
                           EVO_SOURCE_INFECTED_DEATH, 100, true) == EVO_TRIGGER_NONE && s.score == 1);
    assert(evo_record_kill(&s, EVO_KILL_SPECIAL, victim,
                           EVO_SOURCE_PLAYER_DEATH, 110, true) == EVO_TRIGGER_NONE && s.score == 6);
    assert(evo_record_kill(&s, EVO_KILL_BOSS, (EvoVictim){2, 0},
                           EVO_SOURCE_BOSS_EVENT, 120, true) == EVO_TRIGGER_LEVELUP && s.score == 21);
    assert(evo_record_kill(&s, EVO_KILL_BOSS, (EvoVictim){0, 42},
                           EVO_SOURCE_BOSS_EVENT, 130, true) == EVO_TRIGGER_NONE && s.score == 21);
    assert(evo_record_kill(&s, EVO_KILL_SPECIAL, victim,
                           EVO_SOURCE_PLAYER_DEATH, 140, true) == EVO_TRIGGER_NONE && s.score == 21);
    assert(evo_add_points(&s, 19, false) == EVO_TRIGGER_PULSE && s.stage == 1);
    assert(evo_add_points(&s, 20, false) == EVO_TRIGGER_LEVELUP && s.stage == 2);
    assert(evo_add_points(&s, 20, false) == EVO_TRIGGER_PULSE && s.stage == 2);
    assert(evo_add_points(&s, 20, false) == EVO_TRIGGER_LEVELUP && s.stage == 3);
    assert(evo_add_points(&s, 40, false) == EVO_TRIGGER_ENCORE && s.encore_count == 2);
    assert(!evo_on_level_name(&s, "../bad.bsp") && s.score == 140);
    EvoRules rules = evo_rules_default();
    rules.tier_pts = 10;
    evo_reset_score(&s);
    assert(evo_add_points_ex(&s, 20, &rules) == EVO_TRIGGER_LEVELUP && s.stage == 1);
    assert(evo_add_points_ex(&s, 7, &rules) == EVO_TRIGGER_NONE);
    assert(evo_complete_next_tier(&s, &rules) == EVO_TRIGGER_LEVELUP && s.score == 30);
    assert(evo_complete_next_tier(&s, &rules) == EVO_TRIGGER_PULSE && s.score == 40);
    assert(evo_complete_next_tier(&s, &rules) == EVO_TRIGGER_LEVELUP && s.score == 50);
    assert(evo_complete_next_tier(&s, &rules) == EVO_TRIGGER_ENCORE && s.score == 60);
    rules.max_stage_evo = false;
    assert(evo_complete_next_tier(&s, &rules) == EVO_TRIGGER_NONE && s.score == 60);
    assert(evo_add_points_ex(&s, 20, &rules) == EVO_TRIGGER_NONE && s.last_tier == 8 && s.encore_count == 1);
    evo_sync_tier_pts(&s, 50);
    assert(s.score == 80 && s.stage == 1 && s.last_tier == 1);
    evo_sync_tier_pts(&s, 20);
    assert(s.stage == 2 && s.last_tier == 4);
    for (unsigned i = 0; i < ADS_EVO_OPTIONS; ++i) {
        rules = (EvoRules){ads_evo_options[0][i], ads_evo_options[1][i], ads_evo_options[2][i],
                           ads_evo_options[3][i], true};
        const EvoKill kinds[] = {EVO_KILL_COMMON, EVO_KILL_SPECIAL, EVO_KILL_BOSS};
        for (unsigned k = 0; k < 3; ++k) {
            evo_reset_score(&s);
            evo_record_kill_ex(&s, kinds[k], victim, EVO_SOURCE_PLAYER_DEATH, 0, &rules, false);
            const unsigned pts = ads_evo_options[k + 1][i];
            assert(s.score == (pts ? pts : rules.tier_pts));
            assert(s.last_tier == s.score / rules.tier_pts);
        }
    }
    rules = evo_rules_default();
    rules.boss_pts = ADS_EVO_BOSS_INSTANT;
    for (unsigned crossed = 0; crossed <= 1; ++crossed) {
        evo_reset_score(&s);
        evo_add_points_ex(&s, crossed ? 15 : 4, &rules);
        assert(evo_record_kill_ex(&s, EVO_KILL_SPECIAL, victim, EVO_SOURCE_PLAYER_DEATH, 100, &rules, false)
               == (crossed ? EVO_TRIGGER_LEVELUP : EVO_TRIGGER_NONE));
        assert(evo_record_kill_ex(&s, EVO_KILL_BOSS, victim, EVO_SOURCE_BOSS_EVENT, 600, &rules, false)
               == (crossed ? EVO_TRIGGER_NONE : EVO_TRIGGER_LEVELUP));
        assert(s.score == 20 && s.stage == 1);
    }
    evo_reset_score(&s);
    assert(evo_record_kill_ex(&s, EVO_KILL_BOSS, victim, EVO_SOURCE_BOSS_EVENT, 1, &rules, false)
           == EVO_TRIGGER_LEVELUP);
    assert(evo_record_kill_ex(&s, EVO_KILL_SPECIAL, victim, EVO_SOURCE_PLAYER_DEATH, 250, &rules, false)
           == EVO_TRIGGER_NONE && s.score == 20);
    rules.special_pts = 20;
    rules.tier_pts = 10;
    evo_reset_score(&s);
    evo_add_points_ex(&s, 9, &rules);
    assert(evo_record_kill_ex(&s, EVO_KILL_SPECIAL, victim, EVO_SOURCE_PLAYER_DEATH, 1, &rules, true)
           == EVO_TRIGGER_LEVELUP && s.score == 10);
    assert(evo_record_kill_ex(&s, EVO_KILL_BOSS, victim, EVO_SOURCE_BOSS_EVENT, 150, &rules, true)
           == EVO_TRIGGER_NONE && s.score == 10);
    puts("PASS custom points, cross-tier, instant boss aliases, exact completion, max FX and tier sync");
    assert(evo_on_level_name(&s, "maps/c1m2_streets.bsp"));
    assert(s.score == 0 && s.stage == 0 && s.last_tier == 0 && s.encore_count == 0 && !s.fx_active);
    assert(evo_record_kill(&s, EVO_KILL_BOSS, victim, EVO_SOURCE_BOSS_EVENT, 750, true) == EVO_TRIGGER_LEVELUP);
    assert(s.score == 20);
    puts("PASS common/special/boss 1/5/20, alias upgrades, 20-point thresholds, off-hand triggers and map reset");
}

static EvoState steady_stage(unsigned stage)
{
    EvoState s = {0};
    evo_reset_score(&s);
    for (unsigned tier = 0; tier < stage; ++tier)
        assert(evo_add_points(&s, tier ? 40 : 20, false) == EVO_TRIGGER_LEVELUP);
    evo_tick(&s, (VENT_IDLE_FRAMES - 1) / VENT_FPS);
    assert(s.stage == stage && s.vent_idle_time == 0.0f);
    return s;
}

static double frame_sample(const float table[][VENT_BONE_COUNT], unsigned half_frame, unsigned vent)
{
    const unsigned key = half_frame / 2;
    return half_frame % 2 ? 0.5 * (table[key][vent] + table[key + 1][vent]) : table[key][vent];
}

static void test_vent_curves(void)
{
    for (unsigned stage = 0; stage <= EVO_MAX_STAGE; ++stage) {
        const EvoState steady = steady_stage(stage);
        for (unsigned half = 0; half <= 2 * (VENT_IDLE_FRAMES - 1); ++half) {
            EvoState s = steady;
            evo_tick(&s, half / (2.0f * VENT_FPS));
            for (unsigned vent = 0; vent < EVO_VENT_COUNT; ++vent)
                near(s.vent_poses[vent], frame_sample(vent_idle_table[stage], half, vent), 1e-5);
        }
    }

    const unsigned stages[] = {0, 1, 2, 3, 3};
    const EvoTrigger triggers[] = {EVO_TRIGGER_LEVELUP, EVO_TRIGGER_LEVELUP,
                                   EVO_TRIGGER_LEVELUP, EVO_TRIGGER_ENCORE};
    for (unsigned i = 0; i < sizeof(triggers) / sizeof(*triggers); ++i) {
        const unsigned previous = stages[i], stage = stages[i + 1];
        EvoState triggered = steady_stage(previous);
        assert(triggered.stage == previous);
        const EvoTrigger trigger = evo_add_points(&triggered, (previous && previous < 3 ? 2 : 1) * EVO_POINTS_PER_TIER, true);
        assert(trigger == triggers[i] && triggered.stage == stage);
        const EvoState untriggered = triggered;
        evo_trigger_stage_fx(&triggered, trigger);
        assert(triggered.fx_active && triggered.fx_trigger == trigger);
        assert(!triggered.vent_kill_active && triggered.vent_kill_elapsed == 0.0f);

        // Sample all 21 former kill keys, their midpoints, and just past the clip.
        for (unsigned half = 0; half <= 2 * (VENT_KILL_FRAMES - 1) + 1; ++half) {
            EvoState s = triggered, control = untriggered;
            const float dt = half / (2.0f * VENT_FPS);
            evo_tick(&s, dt);
            evo_tick(&control, dt);
            assert(!s.vent_kill_active && s.vent_kill_elapsed == 0.0f);
            for (unsigned vent = 0; vent < EVO_VENT_COUNT; ++vent) {
                const double idle = frame_sample(vent_idle_table[stage], half, vent);
                near(s.vent_poses[vent], idle, 1e-6);
                assert(s.vent_poses[vent] == control.vent_poses[vent]);
            }
        }
    }
    EvoState s = steady_stage(0);
    evo_add_points(&s, 20, false);
    evo_tick(&s, 0.05f);
    for (unsigned stage = 2; stage <= 3; ++stage) {
        evo_add_points(&s, 2 * EVO_POINTS_PER_TIER, false);
        assert(s.stage == stage);
        for (unsigned vent = 0; vent < EVO_VENT_COUNT; ++vent)
            near(s.vent_poses[vent], frame_sample(vent_idle_table[stage], 3, vent), 1e-6);
    }
    puts("PASS four stages, 14 idle vents, instant stage switch, and no LEVELUP/ENCORE kick on 21 keys and half-frames");
}

static void test_evo_curves(void)
{
    const float baselines[][3] = {{0.5f, 0.5f, 0.5f}, {1.40f, 0.85f, 1.75f},
                                  {2.20f, 1.15f, 2.80f}, {3.20f, 1.55f, 4.20f}};
    const float shell_baselines[][3] = {{0, 0, 0}, {0.22f, 0.08f, 0.36f},
                                       {0.38f, 0.14f, 0.62f}, {0.55f, 0.22f, 0.88f}};
    const unsigned variants[] = {0, 1, 2, 2};
    const float strong[] = {6.80f, 2.80f, 9.00f};
    const float pulse[] = {5.20f, 2.20f, 7.00f};
    const float shell_peak[] = {4.20f, 1.95f, 5.80f};
    const float shell_encore[] = {4.60f, 2.75f, 5.20f};
    EvoState s = steady_stage(0), base_zero = s;
    assert(s.shell_variant == 0);
    evo_trigger_stage_fx(&base_zero, EVO_TRIGGER_PULSE);
    evo_tick(&base_zero, 0.10f);
    assert(base_zero.shell_variant == 2);
    evo_tick(&base_zero, 1.05f - 0.10f);
    assert(!base_zero.fx_active && base_zero.shell_variant == 0);
    for (unsigned i = 0; i < 3; ++i)
        assert(base_zero.shell_rgb[i] == 0.0f);

    for (unsigned tier = 1; tier <= 6; ++tier) {
        const EvoTrigger trigger = evo_add_points(&s, 20, true);
        assert(trigger == (tier == 2 || tier == 4 ? EVO_TRIGGER_PULSE : tier == 6 ? EVO_TRIGGER_ENCORE : EVO_TRIGGER_LEVELUP));
        const float *peak = trigger == EVO_TRIGGER_PULSE ? pulse : strong;
        const float *glow = trigger == EVO_TRIGGER_ENCORE ? shell_encore : shell_peak;
        evo_trigger_stage_fx(&s, trigger);
        EvoState idle = s;
        idle.fx_active = false;
        evo_tick(&s, -0.25f);
        near(s.fx_elapsed, 0, 1e-6);
        assert(s.shell_variant == 2);
        const float keys[][2] = {
            {0.0f, 0.0f}, {0.0055f, 0.5f}, {0.011f, 1.0f}, {0.0745f, 1.0f},
            {0.2305f, 0.383f}, {0.3885f, 0.054f}, {0.50f, 0.0f},
        };
        for (unsigned sample = 0; sample < sizeof(keys) / sizeof(*keys); ++sample) {
            EvoState burst_at_key = s, idle_at_key = idle;
            evo_tick(&burst_at_key, keys[sample][0]);
            evo_tick(&idle_at_key, keys[sample][0]);
            for (unsigned i = 0; i < 3; ++i) {
                const float ambient = idle_at_key.shell_rgb[i];
                near(burst_at_key.shell_rgb[i], ambient + (glow[i] - ambient) * keys[sample][1], 1e-6);
            }
        }
        evo_tick(&s, 0.10f);
        for (unsigned i = 0; i < 3; ++i)
            near(s.emission_rgb[i], peak[i], 1e-6);
        evo_tick(&s, (0.10f + 1.05f) / 2.0f - s.fx_elapsed);
        assert(s.fx_active && s.shell_variant == 2);
        evo_tick(&idle, s.fx_elapsed);
        for (unsigned i = 0; i < 3; ++i)
            near(s.shell_rgb[i], idle.shell_rgb[i], 1e-6);
        evo_tick(&s, 1.05f - s.fx_elapsed);
        assert(!s.fx_active && !s.vent_kill_active && s.shell_variant == variants[s.stage]);
        float idle_min = 1.0f, idle_max = 0.0f;
        for (unsigned sample = 0; sample < 48; ++sample) {
            evo_tick(&s, 0.011f);
            const double breath = s.stage == 3 ? 1 + 0.12 * sin(2 * s.breath_time) : 1;
            const float intensity = s.shell_rgb[2] / shell_baselines[s.stage][2];
            assert(intensity >= 0.55f - 1e-6f && intensity <= 1.0f + 1e-6f);
            idle_min = fminf(idle_min, intensity);
            idle_max = fmaxf(idle_max, intensity);
            for (unsigned i = 0; i < 3; ++i) {
                near(s.emission_rgb[i], baselines[s.stage][i] * breath, 1e-6);
                near(s.shell_rgb[i], shell_baselines[s.stage][i] * intensity, 1e-6);
            }
        }
        assert(idle_max - idle_min > 0.30f);
    }
    evo_reset_score(&s);
    assert(!s.fx_active && !s.vent_kill_active && s.vent_idle_time == 0.0f && s.shell_variant == 0);
    puts("PASS body RGB, hidden stage-0 shell, three idle flicker curves and 0.50s normal/Encore shell bursts");
}

static void test_flow_curves(void)
{
    const float strengths[] = {0.26f, 0.48f, 0.72f, 0.90f};
    const float baselines[][3] = {{0.72f, 0.30f, 1.00f}, {0.88f, 0.40f, 1.22f},
                                  {1.05f, 0.48f, 1.45f}, {1.20f, 0.58f, 1.68f}};
    const float peak[] = {1.65f, 0.95f, 2.20f}, encore[] = {1.85f, 1.25f, 2.05f};
    EvoState s = steady_stage(0);
    for (unsigned stage = 0; stage <= EVO_MAX_STAGE; ++stage) {
        s = steady_stage(stage);
        const double breath = stage == 3 ? 1 + 0.05 * sin(2 * s.breath_time) : 1;
        near(s.flow_strength, strengths[stage] * breath, 1e-6);
        for (unsigned channel = 0; channel < 3; ++channel)
            near(s.flow_rgb[channel], baselines[stage][channel] * breath, 1e-6);
    }

    s = steady_stage(0);
    evo_trigger_stage_fx(&s, evo_add_points(&s, 20, true));
    evo_tick(&s, 0);
    near(s.flow_strength, strengths[0], 1e-6);
    for (unsigned channel = 0; channel < 3; ++channel)
        near(s.flow_rgb[channel], baselines[0][channel], 1e-6);
    evo_tick(&s, 0.1f);
    near(s.flow_strength, 1, 1e-6);
    for (unsigned channel = 0; channel < 3; ++channel)
        near(s.flow_rgb[channel], peak[channel], 1e-6);
    evo_tick(&s, 0.475f);
    near(s.flow_strength, 0.5 * (strengths[1] + 1), 1e-6);
    for (unsigned channel = 0; channel < 3; ++channel)
        near(s.flow_rgb[channel], 0.5 * (baselines[1][channel] + peak[channel]), 1e-6);
    evo_tick(&s, 1.05f - s.fx_elapsed);
    assert(!s.fx_active);
    near(s.flow_strength, strengths[1], 1e-6);
    for (unsigned channel = 0; channel < 3; ++channel)
        near(s.flow_rgb[channel], baselines[1][channel], 1e-6);

    s = steady_stage(3);
    evo_trigger_stage_fx(&s, EVO_TRIGGER_PULSE);
    evo_tick(&s, 0.05f);
    const EvoState interrupted = s;
    evo_trigger_stage_fx(&s, EVO_TRIGGER_ENCORE);
    evo_tick(&s, 0.0f);
    assert(s.flow_strength == interrupted.flow_strength);
    for (unsigned channel = 0; channel < 3; ++channel)
        assert(s.flow_rgb[channel] == interrupted.flow_rgb[channel]);
    evo_tick(&s, 0.10f);
    assert(s.flow_strength == 1.0f);
    for (unsigned channel = 0; channel < 3; ++channel)
        near(s.flow_rgb[channel], encore[channel], 1e-6);
    for (unsigned frame = 0; frame < 90; ++frame) {
        evo_tick(&s, 0.016f);
        assert(s.flow_strength >= 0.0f && s.flow_strength <= 1.0f);
    }
    const double breath = 1 + 0.05 * sin(2 * s.breath_time);
    assert(!s.fx_active);
    near(s.flow_strength, strengths[3] * breath, 1e-6);
    evo_reset_score(&s);
    assert(s.flow_strength == strengths[0] && s.flow_strength_start == strengths[0]);
    for (unsigned channel = 0; channel < 3; ++channel)
        assert(s.flow_rgb[channel] == baselines[0][channel] && s.flow_rgb_start[channel] == baselines[0][channel]);
    puts("PASS tube flow T0-T3, normal and Encore peaks, retrigger continuity, clamp and 1.05s recovery");
}

static void test_ads_stabilization(void)
{
    const float weapon_origin[3] = {9, 5, 2}, camera_origin[3] = {3, 1, 6};
    const float weapon_angles[3] = {5, 179, -179}, camera_angles[3] = {-5, -179, 179};
    float pos[3], ang[3];
    ads_blend_viewmodel_pose(weapon_origin, weapon_angles, camera_origin, camera_angles, 0.5f, pos, ang);
    near(pos[0], 6, 1e-6);
    near(pos[1], 3, 1e-6);
    near(pos[2], 4, 1e-6);
    near(ang[0], 0, 1e-6);
    near(ang[1], 180, 1e-6);
    near(ang[2], -180, 1e-6);
    for (unsigned sample = 0; sample < 2; ++sample) {
        ads_blend_viewmodel_pose(weapon_origin, weapon_angles, camera_origin, camera_angles, (float)sample, pos, ang);
        for (unsigned i = 0; i < 3; ++i) {
            near(pos[i], sample ? camera_origin[i] : weapon_origin[i], 1e-6);
            near(ang[i], sample ? camera_angles[i] : weapon_angles[i], 1e-6);
        }
    }
    puts("PASS ADS stabilization interpolation, exact endpoints and shortest angular path");
}

static void to_eye_basis(double v[3], const float angles[3])
{
    const double rad = acos(-1) / 180;
    const double y = angles[1] * rad, p = angles[0] * rad, r = angles[2] * rad;
    const double x_yaw = cos(y) * v[0] + sin(y) * v[1];
    const double y_yaw = -sin(y) * v[0] + cos(y) * v[1];
    const double z_pitch = sin(p) * x_yaw + cos(p) * v[2];
    v[0] = cos(p) * x_yaw - sin(p) * v[2];
    v[1] = -cos(r) * y_yaw - sin(r) * z_pitch;
    v[2] = -sin(r) * y_yaw + cos(r) * z_pitch;
}

static void test_optics(void)
{
    const float base_pos[] = {85.5f, -61.25f, 13.125f};
    const float angles[][3] = {{0, 0, 3.28484f}, {23, -117, 3.28484f}, {-65, 142, 3.28484f}};
    const double reference[ADS_OPTIC_COUNT][4] = {
        {-4.38234, -5.79817, 1.20984, 1.15},
        {-5.00033, -5.83918, 0.95507, 1.25},
        {-5.78032, -5.79817, 0.54517, 1.65}
    };
    double max_error = 0;
    for (unsigned optic = 0; optic < ADS_OPTIC_COUNT; ++optic) {
        const AdsOptic *a = &ads_optics[optic];
        near(a->unroll_deg, -3.28484, 1e-6);
        for (unsigned orientation = 0; orientation < sizeof(angles) / sizeof(*angles); ++orientation) {
            const float *ang = angles[orientation];
            for (unsigned sample = 0; sample <= 4; ++sample) {
                const float e = sample / 4.0f;
                float out_pos[3], out_ang[3];
                ads_apply_viewmodel_pose(base_pos, ang, a->shift_fwd, a->shift_right, a->shift_up,
                                         a->unroll_deg, e, out_pos, out_ang);
                double delta[] = {out_pos[0] - base_pos[0], out_pos[1] - base_pos[1], out_pos[2] - base_pos[2]};
                to_eye_basis(delta, ang);
                double sq_error = 0;
                for (unsigned axis = 0; axis < 3; ++axis) {
                    const double error = delta[axis] - e * reference[optic][axis];
                    sq_error += error * error;
                }
                max_error = fmax(max_error, sqrt(sq_error));
                assert(sqrt(sq_error) < 1e-4);
                near(out_ang[0], ang[0], 1e-6);
                near(out_ang[1], ang[1], 1e-6);
                near(out_ang[2], (1.0 - e) * ang[2], 1e-6);
                const double rad = acos(-1) / 180;
                const double zoom = 1 + (reference[optic][3] - 1) * e;
                const double fov = 2 * atan(tan(90 * rad / 2) / zoom) / rad;
                near(ads_compute_fov(90, a->fov_scale, e, true), fov, 2e-5);
                near(ads_compute_fov(90, a->fov_scale, e, false), 90, 1e-6);
            }
        }
    }
    near(ads_compute_fov(10, 1.65f, 1, true), 20, 1e-6);
    near(ads_compute_fov(170, 1.65f, 0, true), 150, 1e-6);
    printf("PASS three optic anchors, roll and photographic FOV (max inverse position error %.8f in)\n", max_error);
}

static void test_ads_transitions(void)
{
    AdsConfig cfg;
    AdsState s;
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    assert(cfg.ads_vk == 0x06 && cfg.optic_vk == 0x05 && !cfg.ads_toggle && cfg.fov_zoom);
    for (unsigned k = 0; k < ADS_KEY_COUNT; ++k)
        assert(ads_keys[k] != 0x02 && optic_keys[k] != 0x02);
    ads_reset(&s, &cfg);
    AdsInput in = {.dt = 0.08f, .holding_ak47 = true, .vm_seq = ADS_VM_IDLE};
    assert(!ads_tick(&s, &cfg, in).ads_entered);
    in.ads_key_down = true;
    assert(ads_tick(&s, &cfg, in).ads_entered);
    near(s.alpha, 0.5, 1e-6);
    near(s.eased, 0.5, 1e-6);
    assert(!ads_tick(&s, &cfg, in).ads_entered);
    near(s.eased, 1, 1e-6);
    for (unsigned next = 1; next <= ADS_OPTIC_COUNT; ++next) {
        const int target = (int)(next % ADS_OPTIC_COUNT);
        const float previous_fov = s.cur_fov_scale, previous_up = s.cur_shift_up;
        in.dt = 0.01f;
        in.optic_key_down = true;
        const AdsEvents edge = ads_tick(&s, &cfg, in);
        assert(edge.optic_switched && !edge.ads_exited && cfg.optic == target);
        near(s.eased, 1, 1e-6);
        const double blend = 1 - exp(-0.01 / 0.055);
        near(s.cur_fov_scale, previous_fov + blend * (ads_optics[target].fov_scale - previous_fov), 1e-6);
        near(s.cur_shift_up, previous_up + blend * (ads_optics[target].shift_up - previous_up), 1e-6);
        assert(!ads_tick(&s, &cfg, in).optic_switched);
        in.optic_key_down = false;
        in.dt = 0.1f;
        for (unsigned i = 0; i < 8; ++i)
            assert(!ads_tick(&s, &cfg, in).optic_switched);
        near(s.cur_shift_fwd, ads_optics[target].shift_fwd, 1e-5);
        near(s.cur_shift_right, ads_optics[target].shift_right, 1e-5);
        near(s.cur_shift_up, ads_optics[target].shift_up, 1e-5);
    }
    in.ads_key_down = false;
    in.dt = 0.07f;
    assert(ads_tick(&s, &cfg, in).ads_exited);
    near(s.eased, 0.5, 1e-6);
    assert(!ads_tick(&s, &cfg, in).ads_exited);
    near(s.eased, 0, 1e-6);

    for (int seq = -1; seq <= 47; ++seq) {
        const bool expected = seq == 2 || seq == 5 || seq == 6 || seq == 38 || seq == 39 || (seq >= 42 && seq <= 46);
        ads_reset(&s, &cfg);
        const AdsInput attempt = {.dt = 0.08f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = seq};
        assert(ads_tick(&s, &cfg, attempt).ads_entered == expected);
    }
    cfg.ads_toggle = true;
    const AdsInput aiming = {.dt = 0.08f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = ADS_VM_IDLE};
    const AdsInput interruptions[] = {
        {.dt = 0.07f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = ADS_VM_IDLE, .in_reload = true},
        {.dt = 0.07f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = 3},
        {.dt = 0.07f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = 37},
        {.dt = 0.07f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = ADS_VM_IDLE, .incap = true},
        {.dt = 0.07f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = ADS_VM_IDLE, .dead = true},
        {.dt = 0.07f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = ADS_VM_IDLE, .ui_blocked = true},
        {.dt = 0.07f, .ads_key_down = true, .vm_seq = ADS_VM_IDLE},
    };
    for (unsigned i = 0; i < sizeof(interruptions) / sizeof(*interruptions); ++i) {
        ads_reset(&s, &cfg);
        assert(ads_tick(&s, &cfg, aiming).ads_entered);
        AdsInput released = aiming;
        released.ads_key_down = false;
        assert(!ads_tick(&s, &cfg, released).ads_exited && s.toggle_latched);
        // Observe the held key during the interruption, then keep it held after recovery.
        assert(ads_tick(&s, &cfg, interruptions[i]).ads_exited && !s.toggle_latched);
        near(s.eased, 0.5, 1e-6);
        assert(!ads_tick(&s, &cfg, aiming).ads_entered);
        near(s.eased, 0, 1e-6);
        ads_tick(&s, &cfg, released);
        assert(ads_tick(&s, &cfg, aiming).ads_entered);
        ads_tick(&s, &cfg, released);
        assert(ads_tick(&s, &cfg, aiming).ads_exited);
    }
    puts("PASS Hold/Toggle, hot optics, animation whitelist and automatic ADS release");
}

static void test_rotation(const double axis[3], double radians, double out[3][3])
{
    const double c = cos(radians), s = sin(radians);
    const double cross[3][3] = {{0, -axis[2], axis[1]}, {axis[2], 0, -axis[0]}, {-axis[1], axis[0], 0}};
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned k = 0; k < 3; ++k)
            out[r][k] = c * (r == k) + (1 - c) * axis[r] * axis[k] + s * cross[r][k];
}

static void test_ads_bone_lock(void)
{
    const double radians = acos(-1.0) / 180;
    const double angles[][3] = {{27, 79, -22}, {-34, -137, 41}, {57, 12, 75}};
    const double origins[][3] = {{73, -41, 22}, {-33, 65, 19}, {12, -34, -68}};
    const double disturbance[][3] = {{3, -3, 2}, {-3, 3, -3}, {2, 3, 3}};
    const double axis[] = {2.0 / 7, -3.0 / 7, 6.0 / 7};
    const float expected[][4] = {
        {0, 5.6668011f, 4.7820120f, 14.5f}, {-0.041f, 5.9215657f, 6.9f, 16.0f},
        {0, 6.3314634f, 6.88f, 15.2f},
    };
    double max_position = 0, max_angle = 0;
    for (unsigned optic = 0; optic < ADS_OPTIC_COUNT; ++optic) {
        const AdsSightCalib *cal = &ads_sight_calibs[optic];
        assert(cal->target_fwd_x == expected[optic][3]);
        assert(!memcmp(cal->anchor_local, expected[optic], sizeof(cal->anchor_local)));
        for (unsigned sample = 0; sample < 3; ++sample) {
            const double *origin = origins[sample], *offset = disturbance[sample];
            const double p = angles[sample][0] * radians, y = angles[sample][1] * radians;
            const double r = angles[sample][2] * radians;
            const double sp = sin(p), cp = cos(p), sy = sin(y), cy = cos(y), sr = sin(r), cr = cos(r);
            const double cam[3][3] = {
                {cp * cy, sr * sp * cy - cr * sy, cr * sp * cy + sr * sy},
                {cp * sy, sr * sp * sy + cr * cy, cr * sp * sy - sr * cy},
                {-sp, sr * cp, cr * cp},
            };
            float view[16] = {0};
            view[15] = 1;
            for (unsigned i = 0; i < 3; ++i) {
                view[i] = (float)-cam[i][1];
                view[i + 4] = (float)cam[i][2];
                view[i + 8] = (float)-cam[i][0];
            }
            for (unsigned j = 0; j < 3; ++j)
                for (unsigned i = 0; i < 3; ++i)
                    view[j * 4 + 3] -= (float)(view[j * 4 + i] * origin[i]);
            const double twist = (sample == 1 ? -12 : 12) * radians;
            double rel[3][3];
            test_rotation(axis, twist, rel);
            const unsigned bone_to_sight[] = {1, 2, 0};
            const double pos[] = {cal->target_fwd_x + offset[0], offset[1], offset[2]};
            float bones[2][3][4] = {0}, original[2][3][4], output[2][3][4], corr[3][4];
            for (unsigned i = 0; i < 3; ++i) {
                double t = origin[i];
                for (unsigned j = 0; j < 3; ++j) {
                    double v = 0;
                    for (unsigned k = 0; k < 3; ++k)
                        v += cam[i][k] * rel[k][bone_to_sight[j]];
                    bones[0][i][j] = (float)v;
                    t += cam[i][j] * pos[j] - v * cal->anchor_local[j];
                }
                bones[0][i][3] = (float)t;
                memcpy(bones[1][i], bones[0][i], sizeof(bones[0][i]));
                bones[1][i][3] += (float)cam[i][1] * 2;
            }
            memcpy(original, bones, sizeof(bones));
            assert(!ads_compute_bone_lock(view, bones[0], cal->anchor_local, cal->target_fwd_x, 0, 0, 0, corr));
            for (unsigned mode = 0; mode < 3; ++mode) {
                const float w = mode == 0 ? 0.5f : 1, recoil = mode == 2 ? 0 : -0.58f;
                const float roll = mode == 2 ? 0 : (sample == 1 ? -0.25f : 0.16f);
                assert(ads_compute_bone_lock(view, bones[0], cal->anchor_local, cal->target_fwd_x,
                                             recoil, roll, w, corr));
                ads_apply_bone_lock(corr, bones, output, 2);
                assert(!memcmp(bones, original, sizeof(bones)));

                double undone[3][3], rolled[3][3], aim[3][3] = {{0}}, want[3][3] = {{0}};
                const double forward[] = {1, 0, 0};
                test_rotation(axis, (1 - w) * twist, undone);
                test_rotation(forward, w * roll * radians, rolled);
                double optical[3] = {0}, predicted[3] = {0};
                for (unsigned i = 0; i < 3; ++i) {
                    double point = output[0][i][3] - origin[i];
                    for (unsigned j = 0; j < 3; ++j)
                        point += (double)output[0][i][j] * cal->anchor_local[j];
                    for (unsigned j = 0; j < 3; ++j) {
                        optical[j] += cam[i][j] * point;
                        for (unsigned k = 0; k < 3; ++k) {
                            aim[j][bone_to_sight[k]] += cam[i][j] * output[0][i][k];
                            want[j][k] += rolled[j][i] * undone[i][k];
                        }
                    }
                }
                double inv[3][3];
                test_rotation(axis, -w * twist, inv);
                for (unsigned i = 0; i < 3; ++i) {
                    predicted[i] = i == 0 ? w * (cal->target_fwd_x + w * recoil) : 0;
                    for (unsigned j = 0; j < 3; ++j) {
                        near(aim[i][j], want[i][j], 2e-6);
                        for (unsigned k = 0; k < 3; ++k)
                            predicted[i] += (1 - w) * rolled[i][j] * inv[j][k] * pos[k];
                    }
                    near(optical[i], predicted[i], 1e-4);
                    max_position = fmax(max_position, fabs(optical[i] - predicted[i]));
                }
                if (w == 1) {
                    const double pitch = atan2(-aim[2][0], hypot(aim[0][0], aim[1][0])) / radians;
                    const double yaw = atan2(aim[1][0], aim[0][0]) / radians;
                    const double bank = atan2(aim[2][1], aim[2][2]) / radians;
                    near(pitch, 0, 1e-4);
                    near(yaw, 0, 1e-4);
                    near(bank, roll, 1e-4);
                    max_angle = fmax(max_angle, fmax(fabs(bank - roll), fmax(fabs(pitch), fabs(yaw))));
                    near(optical[1] / optical[0], 0, 1e-5);
                    near(optical[2] / optical[0], 0, 1e-5);
                } else {
                    assert(fabs(optical[1]) < fabs(pos[1]) && fabs(optical[2]) < fabs(pos[2]));
                    const double forward_yaw = fabs(atan2(aim[1][0], aim[0][0]));
                    assert(forward_yaw > 0 && forward_yaw < fabs(atan2(rel[1][0], rel[0][0])));
                }
                double distance = 0;
                for (unsigned i = 0; i < 3; ++i) {
                    const double d = (double)output[1][i][3] - output[0][i][3];
                    distance += d * d;
                }
                near(sqrt(distance), 2, 1e-4);
            }
        }
    }
    const float camera[16] = {0, -1, 0, 0, 0, 0, 1, 0, -1, 0, 0, 0, 0, 0, 0, 1};
    const float upside_down[1][3][4] = {{{0, 0, 1, 8}, {-1, 0, 0, 0}, {0, -1, 0, 0}}};
    const float anchor[3] = {0};
    float corr[3][4], fixed[1][3][4];
    assert(ads_compute_bone_lock(camera, upside_down[0], anchor, 14, 0, 0, 0.5f, corr));
    ads_apply_bone_lock(corr, upside_down, fixed, 1);
    near(fixed[0][0][2], 1, 1e-6);
    near(fixed[0][1][0], 0, 1e-6);
    near(fabs(fixed[0][2][0]), 1, 1e-6);
    float invalid_view[16];
    memcpy(invalid_view, camera, sizeof(camera));
    invalid_view[15] = NAN;
    assert(!ads_compute_bone_lock(invalid_view, upside_down[0], anchor, 14, 0, 0, 1, corr));
    memcpy(invalid_view, camera, sizeof(camera));
    invalid_view[6] = -1;
    assert(!ads_compute_bone_lock(invalid_view, upside_down[0], anchor, 14, 0, 0, 1, corr));
    float invalid_bone[3][4] = {{0}};
    assert(!ads_compute_bone_lock(camera, invalid_bone, anchor, 14, 0, 0, 1, corr));
    memcpy(invalid_bone, upside_down[0], sizeof(invalid_bone));
    invalid_bone[0][3] = NAN;
    assert(!ads_compute_bone_lock(camera, invalid_bone, anchor, 14, 0, 0, 1, corr));
    assert(!ads_compute_bone_lock(camera, upside_down[0], anchor, INFINITY, 0, 0, 1, corr));
    assert(!ads_compute_bone_lock(camera, upside_down[0], anchor, 14, 0, 0, NAN, corr));
    printf("PASS closed-loop ADS: 3 optics x 3 cameras, max anchor error %.8f in, max angular error %.8f deg; 180 deg and invalid inputs\n",
           max_position, max_angle);
}

static void test_ads_arms_sync(void)
{
    const float corr[3][4] = {{0, -1, 0, 5}, {1, 0, 0, -2}, {0, 0, 1, 7}};
    const float gun[3][3][4] = {
        {{0, 0, 1, 14}, {1, 0, 0, 4}, {0, 1, 0, 3}},
        {{0, -1, 0, 10}, {1, 0, 0, 20}, {0, 0, 1, 30}},
        {{1, 0, 0, 50}, {0, 1, 0, 60}, {0, 0, 1, 70}},
    };
    const float arms[11][3][4] = {
        {{2, 1, 0, 20}, {0, 3, 0, 24}, {0, 0, 4, 19}}, // Ribbon: sleeve translated (2, 1, 1) in its frame.
        {{1, 0, 0, 20}, {0, 1, 0, 4}, {0, 0, 1, 3}},   // Stale right hand.
        {{2, 1, 0, 16}, {0, 3, 0, 20}, {0, 0, 4, 30}}, // Stale, scaled and sheared left hand.
        {{2, 1, 0, 15}, {0, 3, 0, 21}, {0, 0, 4, 15}}, // Sleeve: translated (-2/3, 1/3, -15/4) in hand space.
        {{1, 0, 0, 1}, {0, 0, 0, 2}, {0, 0, 1, 3}},    // Singular source, but still copied by name.
        {{1, 0, 0, 4}, {0, 1, 0, 5}, {0, 0, 1, 6}},
        {{1, 0, 0, 7}, {0, 1, 0, 8}, {0, 0, 1, 9}},
        {{1, 0, 0, 10}, {0, 1, 0, 11}, {0, 0, 1, 12}},
        {{1, 0, 0, 13}, {0, 1, 0, 14}, {0, 0, 1, 15}},
        {{1, 0, 0, 2}, {0, 1, 0, 3}, {0, 0, 1, 4}},
        {{1, 0, 0, 0}, {0, 1, 0, NAN}, {0, 0, 1, 0}},
    };
    const char *const gun_names[] = {"ValveBiped.Bip01_R_Hand", "ValveBiped.Bip01_L_Hand", "ValveBiped.Singular"};
    const char *const arms_names[] = {
        "custom_ribbon", "ValveBiped.Bip01_R_Hand", "ValveBiped.Bip01_L_Hand", "custom_sleeve",
        "ValveBiped.Singular", "custom_on_singular", "custom_root", "", NULL, "custom_on_fallback", "custom_invalid",
    };
    const int parents[] = {3, -1, -1, 2, -1, 4, -1, 8, 7, 5, 2};
    float out[11][3][4], locked[11][3][4], in_place[11][3][4];
    AdsArmsSyncStats stats;
    memcpy(in_place, arms, sizeof(arms));
    ads_apply_bone_lock(corr, arms, locked, 11);
    ads_apply_bone_lock(corr, in_place, in_place, 11);
    assert(!memcmp(locked, in_place, sizeof(locked)));
    assert(locked[1][0][3] == 1 && locked[1][1][3] == 18 && locked[1][2][3] == 10);

    ads_sync_arms_bones(corr, arms, arms_names, parents, 11, gun, gun_names, 3, out, &stats);
    assert(stats.matched_bones == 3 && stats.parent_chain_bones == 3 && stats.fallback_bones == 5);
    assert(!memcmp(out[1], gun[0], sizeof(out[1])));
    assert(!memcmp(out[2], gun[1], sizeof(out[2])));
    assert(!memcmp(out[4], gun[2], sizeof(out[4])));
    const double sleeve_local[] = {-2.0 / 3, 1.0 / 3, -15.0 / 4};
    const double ribbon_local[] = {2, 1, 1};
    const unsigned children[] = {3, 0};
    const double *local[] = {sleeve_local, ribbon_local};
    // The input child and parent have the same linear transform in this fixture.
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned child = children[i];
        const float (*parent)[4] = out[parents[child]];
        for (unsigned r = 0; r < 3; ++r) {
            double translation = parent[r][3];
            for (unsigned c = 0; c < 3; ++c) {
                near(out[child][r][c], parent[r][c], 1e-5);
                translation += parent[r][c] * local[i][c];
            }
            near(out[child][r][3], translation, 1e-5);
        }
    }
    for (unsigned i = 5; i <= 9; ++i)
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned c = 0; c < 4; ++c)
                near(out[i][r][c], locked[i][r][c], 1e-5);
    assert(isnan(out[10][1][3]));

    // Bones beyond the supported sync table, and children pointing there, stay in bounds.
    float oversized[257][3][4] = {0}, oversized_out[257][3][4];
    int oversized_parents[257] = {[0] = 256};
    memcpy(oversized[256], arms[1], sizeof(oversized[256]));
    ads_sync_arms_bones(corr, oversized, NULL, oversized_parents, 257, NULL, NULL, 0, oversized_out, &stats);
    assert(stats.matched_bones == 0 && stats.parent_chain_bones == 0 && stats.fallback_bones == 257);
    assert(!memcmp(oversized_out[256], locked[1], sizeof(locked[1])));
    puts("PASS in-place ADS lock, exact ValveBiped sync, affine sleeve/ribbon chain and bounded fallbacks");
}

static void test_ads_recoil(void)
{
    AdsConfig cfg;
    AdsState s;
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    ads_reset(&s, &cfg);
    AdsInput in = {.dt = 0.08f, .ads_key_down = true, .holding_ak47 = true, .vm_seq = ADS_VM_IDLE};
    ads_tick(&s, &cfg, in);
    ads_tick(&s, &cfg, in);
    assert(s.eased == 1.0f);
    ads_trigger_recoil(&s);
    near(s.recoil_fwd_x, -0.20, 1e-7);
    near(s.jolt_back_vel, -13.5, 1e-7);
    near(s.jolt_pitch_vel, -3.14, 1e-6);
    assert(s.recoil_roll_deg == 0.0f && s.jolt_roll_vel == 2.0f);
    const float step = 1.0f / 240.0f;
    in.dt = step;
    ads_tick(&s, &cfg, in);
    near(s.recoil_fwd_x, -0.20 + (-13.5 + (440.0 * 0.20 + 32.0 * 13.5) * step) * step, 1e-7);
    near(s.recoil_roll_deg, 0.25 * 2.0 * (1.0 - 30.0 * step) * step, 1e-7);
    assert(s.punch_target_pitch < 0.0f && ads_needs_engine_aim_pitch(&s));
    in.dt = 0.055f;
    in.optic_key_down = true;
    assert(ads_tick(&s, &cfg, in).optic_switched && cfg.optic == 1);
    const double blend = -expm1(-1);
    for (unsigned i = 0; i < 3; ++i)
        near(s.cur_anchor_local[i], ads_sight_calibs[0].anchor_local[i] +
             blend * (ads_sight_calibs[1].anchor_local[i] - ads_sight_calibs[0].anchor_local[i]), 5e-7);
    near(s.cur_target_fwd_x, 14.5 + blend * 1.5, 1e-6);
    const float previous_back = s.jolt_back, previous_roll = s.jolt_roll, previous_roll_vel = s.jolt_roll_vel;
    ads_trigger_recoil(&s);
    near(s.recoil_fwd_x, previous_back - 0.20, 1e-7);
    assert(s.jolt_roll == previous_roll && s.recoil_shot_count == 2);
    near(s.jolt_roll_vel, previous_roll_vel - 10.0, 2e-6);
    near(s.punch_micro_pitch, -0.18, 1e-7);
    s.jolt_back = -1.7f;
    s.jolt_roll = 3.0f;
    ads_trigger_recoil(&s);
    assert(s.jolt_back == -1.35f && s.recoil_fwd_x == -1.15f && s.recoil_roll_deg == 0.28f);
    s.jolt_roll = -3.0f;
    ads_trigger_recoil(&s);
    assert(s.recoil_roll_deg == -0.28f);
    in.dt = 0.1f;
    for (unsigned i = 0; i < 12; ++i)
        ads_tick(&s, &cfg, in);
    assert(s.recoil_fwd_x == 0 && s.recoil_roll_deg == 0);
    ads_trigger_recoil(&s);
    in.ads_key_down = false;
    ads_tick(&s, &cfg, in);
    assert(!s.aiming && s.eased > 0 && s.recoil_fwd_x < 0);
    ads_tick(&s, &cfg, in);
    assert(s.eased == 0 && s.recoil_fwd_x == 0 && s.recoil_roll_deg == 0);
    assert(s.punch_hold_pitch < 0 && s.punch_micro_pitch < 0 &&
           s.punch_burst_timer >= 0.185f && s.punch_burst_shots == 0);
    in.holding_ak47 = false;
    ads_tick(&s, &cfg, in);
    assert(s.punch_hold_pitch == 0 && s.punch_target_pitch == 0 && s.punch_micro_pitch == 0 &&
           s.punch_burst_timer == 10.0f && s.punch_burst_shots == 0);
    ads_reset(&s, &cfg);
    assert(!s.recoil_shot_count && s.cur_target_fwd_x == 16 &&
           !memcmp(s.cur_anchor_local, ads_sight_calibs[1].anchor_local, sizeof(s.cur_anchor_local)));
    puts("PASS ADS second-order axial kick/roll, both pose clamps and 55 ms optic blend");
}

static void check_springs(const AdsState *s, bool at_rest)
{
    const float axes[][4] = {
        {s->jolt_back, s->jolt_back_vel, -1.35f, 0.25f},
        {s->jolt_side, s->jolt_side_vel, -0.22f, 0.22f},
        {s->jolt_up, s->jolt_up_vel, -0.15f, 0.22f},
        {s->jolt_pitch, s->jolt_pitch_vel, -1.8f, 0.6f},
        {s->jolt_yaw, s->jolt_yaw_vel, -0.95f, 0.95f},
        {s->jolt_roll, s->jolt_roll_vel, -0.95f, 0.95f}
    };
    for (unsigned i = 0; i < sizeof(axes) / sizeof(*axes); ++i) {
        const float *a = axes[i];
        assert(isfinite(a[0]) && isfinite(a[1]) && a[0] >= a[2] && a[0] <= a[3]);
        if (a[0] == a[2])
            assert(a[1] >= 0.0f);
        if (a[0] == a[3])
            assert(a[1] <= 0.0f);
        if (at_rest)
            assert(a[0] == 0.0f && a[1] == 0.0f);
    }
}

static void test_jolt_springs(void)
{
    AdsConfig cfg;
    AdsState s;
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    ads_reset(&s, &cfg);
    AdsInput in = {.dt = 0.01f, .holding_ak47 = true, .vm_seq = ADS_VM_FIRE};
    ads_trigger_recoil(&s);
    near(s.jolt_back, -0.28, 1e-7);
    near(s.jolt_back_vel, -14.0, 1e-7);
    near(s.jolt_yaw_vel, 4.6, 1e-6);
    near(s.jolt_pitch_vel, -15.82, 2e-6);
    assert(s.jolt_shot_index == 1 && s.jolt_roll_vel == 3.0f);
    assert(s.recoil_fwd_x == 0 && s.recoil_roll_deg == 0);
    assert(s.punch_target_pitch == 0 && s.punch_micro_pitch == 0 &&
           s.punch_burst_timer == 10.0f && s.punch_burst_shots == 0 && !ads_needs_engine_aim_pitch(&s));
    ads_tick(&s, &cfg, in);
    assert(s.jolt_back < -0.28f && s.jolt_yaw > 0.0f && s.jolt_roll > 0.0f);
    assert(!ads_needs_engine_aim_pitch(&s));

    s.jolt_shot_index = 29;
    s.recoil_shot_count = 0;
    s.jolt_yaw_vel = s.jolt_pitch_vel = 0.0f;
    ads_trigger_recoil(&s);
    near(s.jolt_yaw_vel, 0.01 * 16.0 + 3.0, 1e-6);
    near(s.jolt_pitch_vel, -10.5 + 7.0 * -0.31, 2e-6);
    s.jolt_yaw_vel = s.jolt_pitch_vel = 0.0f;
    ads_trigger_recoil(&s);
    assert(s.jolt_shot_index == 31);
    near(s.jolt_yaw_vel, 0.10 * 16.0 - 3.0, 1e-6);
    near(s.jolt_pitch_vel, -15.82, 2e-6);
    in.dt = 0.1f;
    for (int i = 0; i < 2; ++i)
        ads_tick(&s, &cfg, in);
    assert(s.jolt_shot_index == 31);
    ads_tick(&s, &cfg, in);
    assert(s.jolt_shot_index == 0);
    for (int i = 0; i < 110; ++i)
        ads_tick(&s, &cfg, in);
    assert(s.jolt_burst_timer == 10.0f);

    const float rates[] = {1.0f/30, 1.0f/60, 1.0f/240, 1.0f/500, 0.1f};
    for (unsigned ads = 0; ads < 2; ++ads) {
        for (unsigned r = 0; r < sizeof(rates) / sizeof(*rates); ++r) {
            ads_reset(&s, &cfg);
            in = (AdsInput){.dt = rates[r], .holding_ak47 = true, .ads_key_down = ads != 0,
                            .vm_seq = ADS_VM_ADS_FIRE_LAYER};
            for (unsigned i = 0; i < (unsigned)ceilf(0.17f / in.dt); ++i)
                ads_tick(&s, &cfg, in);
            assert(s.eased == (float)ads);
            for (unsigned i = 0; i < 32; ++i) {
                ads_trigger_recoil(&s);
                ads_tick(&s, &cfg, in);
                check_springs(&s, false);
            }
            const unsigned frames = (unsigned)ceilf(1.5f / in.dt);
            for (unsigned i = 0; i < frames; ++i) {
                ads_tick(&s, &cfg, in);
                check_springs(&s, i + 1 == frames);
            }
            assert(s.jolt_shot_index == 0 && s.recoil_fwd_x == 0.0f && s.recoil_roll_deg == 0.0f);
        }
    }

    for (unsigned suppression = 0; suppression < 2; ++suppression) {
        ads_reset(&s, &cfg);
        ads_trigger_recoil(&s);
        const float prior = s.jolt_back, velocity = s.jolt_back_vel;
        in = (AdsInput){.dt = 0.025f, .holding_ak47 = true, .in_reload = suppression == 0,
                        .vm_seq = suppression == 0 ? ADS_VM_RELOAD : ADS_VM_MELEE_LAYER};
        ads_tick(&s, &cfg, in);
        near(s.jolt_back, prior * exp(-1.0), 1e-7);
        near(s.jolt_back_vel, velocity * exp(-1.0), 1e-6);
        for (unsigned i = 0; i < 15; ++i)
            ads_tick(&s, &cfg, in);
        check_springs(&s, true);
    }
    for (unsigned reason = 0; reason < 3; ++reason) {
        ads_reset(&s, &cfg);
        ads_trigger_recoil(&s);
        in = (AdsInput){.dt = 0.01f, .holding_ak47 = reason != 0, .dead = reason == 1,
                        .incap = reason == 2, .vm_seq = ADS_VM_FIRE};
        ads_tick(&s, &cfg, in);
        check_springs(&s, true);
        assert(s.jolt_burst_timer == 10.0f && s.jolt_shot_index == 0);
    }
    puts("PASS hip/ADS jolt pattern wrap/reset, six bounded spring axes (10/30/60/240/500 Hz), reload/shove damping and hard reset");
}

static void test_hipfire_pose_and_fire_variants(void)
{
    AdsConfig cfg;
    AdsState s;
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    ads_reset(&s, &cfg);
    const float pos[] = {10.0f, 20.0f, 30.0f};
    const float punch[] = {-2.0f, 1.5f, -1.25f};
    float view[3], out_pos[3], out_ang[3];
    assert(s.jolt_burst_timer == 10.0f && s.punch_burst_timer == 10.0f);
    for (unsigned i = 0; i < 3; ++i) {
        // Reset, a timer without a shot, and a shot exactly at the expiry boundary.
        if (i == 1)
            s.jolt_burst_timer = 0.0f;
        if (i == 2) {
            s.recoil_shot_count = 1;
            s.jolt_burst_timer = 0.45f;
        }
        memcpy(view, punch, sizeof(view));
        ads_apply_view_punch_filter(&s, punch, 0.0f, view);
        ads_apply_hipfire_jolt(&s, pos, view, punch, true, out_pos, out_ang);
        assert(!memcmp(view, punch, sizeof(view)) && !memcmp(out_ang, view, sizeof(view)));
    }

    s.jolt_burst_timer = 0.449f;  // Isolate punch stripping from the spring impulse.
    float previous_pitch = -0.6f;
    for (unsigned i = 0; i <= 1400; ++i) {
        const float raw[] = {-2.0f - 0.01f * (i <= 700 ? i : 1400 - i), 1.5f, -1.25f};
        memcpy(view, raw, sizeof(view));
        ads_apply_view_punch_filter(&s, raw, 0.0f, view);
        near(view[0], raw[0] * 0.30f, 1e-6);
        near(view[1], 0.30, 1e-7);
        assert(view[2] == 0.0f && fabsf(view[0] - previous_pitch) < 0.00301f);
        previous_pitch = view[0];
        ads_apply_hipfire_jolt(&s, pos, view, raw, true, out_pos, out_ang);
        assert(!memcmp(pos, out_pos, sizeof(pos)));
        for (unsigned axis = 0; axis < 3; ++axis)
            near(out_ang[axis], 0.0, 1e-6);
    }
    const float fade_pitch[] = {-9.5f, -9.51f, -11.0f, -12.49f, -12.5f};
    const float fade_yaw[] = {0.20f, 0.20f, 0.60f, 1.0f, 1.0f};
    for (unsigned i = 0; i < sizeof(fade_pitch) / sizeof(*fade_pitch); ++i) {
        const float raw[] = {fade_pitch[i], 1.0f, -1.0f};
        memcpy(view, raw, sizeof(view));
        ads_apply_view_punch_filter(&s, raw, 0.0f, view);
        near(view[1], fade_yaw[i], 3e-5);  // Near-zero slope at both cosine junctions.
        ads_apply_hipfire_jolt(&s, pos, view, raw, true, out_pos, out_ang);
        near(out_ang[1], (fade_yaw[i] - 0.20f) / 0.80f, 4e-5);
        assert(out_ang[2] == view[2]);
    }
    const float hits[][3] = {{2.5f, 2.0f, -1.0f}, {-15.0f, 2.0f, -1.0f},
                             {0.0f, 2.0f, -1.0f}, {-2.0f, NAN, -1.0f}};
    for (unsigned i = 0; i < sizeof(hits) / sizeof(*hits); ++i) {
        memcpy(view, punch, sizeof(view));
        ads_apply_view_punch_filter(&s, hits[i], 0.0f, view);
        assert(!memcmp(view, punch, sizeof(view)));
        ads_apply_hipfire_jolt(&s, pos, punch, hits[i], true, out_pos, out_ang);
        assert(!memcmp(punch, out_ang, sizeof(punch)));
    }
    ads_apply_hipfire_jolt(&s, pos, punch, punch, false, out_pos, out_ang);
    assert(!memcmp(punch, out_ang, sizeof(punch)));
    ads_apply_hipfire_jolt(&s, pos, punch, NULL, true, out_pos, out_ang);
    assert(!memcmp(punch, out_ang, sizeof(punch)));
    const float eye[] = {-0.6f, 90.25f, 0.0f}, cancel[] = {-2.0f, 1.25f, -1.0f};
    s.jolt_back = -0.5f; s.jolt_side = 0.20f; s.jolt_up = 0.2f;
    s.jolt_pitch = -1.0f; s.jolt_yaw = 0.5f; s.jolt_roll = -0.75f;
    ads_apply_hipfire_jolt(&s, pos, eye, cancel, true, out_pos, out_ang);
    near(out_pos[0], 10.20, 1e-6); near(out_pos[1], 19.5, 1e-6); near(out_pos[2], 30.2, 1e-6);
    near(out_ang[0], -1.0, 3e-7); near(out_ang[1], 90.5, 1e-7); near(out_ang[2], -0.75, 1e-7);

    const int fire[] = {ADS_VM_FIRE_VAR1, ADS_VM_FIRE_VAR1_LAYER, ADS_VM_FIRE_VAR2,
                        ADS_VM_FIRE_VAR2_LAYER, ADS_VM_ADS_FIRE_LAYER};
    for (unsigned i = 0; i < sizeof(fire) / sizeof(*fire); ++i) {
        ads_reset(&s, &cfg);
        AdsInput in = {.dt = 0.08f, .holding_ak47 = true, .ads_key_down = true, .vm_seq = fire[i]};
        assert(ads_tick(&s, &cfg, in).ads_entered);
        assert(!ads_tick(&s, &cfg, in).ads_exited && s.eased == 1.0f);
    }
    puts("PASS hipfire 70/80/100 screen filter, residual-only gun pose, jump sweep, cosine fade, idle/hit passthrough and fire variants");
}

typedef struct {
    AdsConfig config;
    AdsState state;
    float engine_pitch;
    float max_alignment_error;
} AimFixture;

static const AdsInput aim_input = {.dt = 0.01f, .ads_key_down = true, .holding_ak47 = true,
                                  .vm_seq = ADS_VM_IDLE};

static AimFixture aim_fixture(void)
{
    AimFixture f = {0};
    ads_config_defaults(WEAPON_FLATLINE, &f.config);
    ads_reset(&f.state, &f.config);
    for (unsigned i = 0; i < 20; ++i)
        ads_tick(&f.state, &f.config, aim_input);
    assert(f.state.eased == 1.0f);
    return f;
}

static float aim_frame(AimFixture *f, bool advance, float raw_pitch)
{
    if (advance)
        ads_tick(&f->state, &f->config, aim_input);
    const float raw[3] = {raw_pitch, 0, 0};
    const float old_pitch = f->engine_pitch;
    float view[3] = {old_pitch + raw_pitch, 0, 0};
    const float delta = ads_step_engine_aim_pitch(&f->state, old_pitch, true, &f->engine_pitch);
    near(delta, f->engine_pitch - old_pitch, 1e-7);
    ads_apply_view_punch_filter(&f->state, raw, delta, view);
    const float error = fabsf(view[0] - f->engine_pitch);
    assert(error < 1e-5f);
    f->max_alignment_error = fmaxf(f->max_alignment_error, error);
    assert(f->state.recoverable_pitch <= 0.0f);
    return f->engine_pitch;
}

static void test_ads_engine_aim(void)
{
    AimFixture burst = aim_fixture(), fourth = {0};
    AdsState *s = &burst.state;
    const float ceiling = -2.18f;
    const float targets[10] = {-0.715f, -1.25125f, -1.6534375f, -1.955078125f,
                               -2.18f, -2.18f, -2.18f, -2.18f, -2.18f, -2.18f};
    const float low[4] = {-0.80f, -1.35f, -1.75f, -2.08f};
    const float high[4] = {-0.65f, -1.18f, -1.58f, -1.88f};
    const double rise = -expm1(-0.01 / 0.038);
    float ramp_end[4], raw = 0.0f, peak = 0.0f, max_oscillation = 0.0f, fifth_excursion = 0.0f;
    for (unsigned shot = 0; shot < 10; ++shot) {
        near(raw, 0.0, 1e-6); // The previous -2 deg punch is gone before the next shot.
        raw = -2.0f;
        const float before = burst.engine_pitch, before_hold = s->punch_hold_pitch;
        ads_trigger_recoil(s);
        assert(s->punch_hold_pitch == before_hold && s->punch_burst_shots == shot + 1);
        near(s->punch_target_pitch, targets[shot], 1e-6);
        float previous = aim_frame(&burst, false, raw);
        near(previous - before, -0.14, 1e-6);
        // Measure the post-trigger interval; shot 5 still glides toward the ceiling.
        float shot_min = previous, shot_max = previous;
        for (unsigned tick = 1; tick <= 13; ++tick) {
            const float hold = s->punch_hold_pitch;
            raw = fminf(0.0f, raw + 20.0f * aim_input.dt);
            const float pitch = aim_frame(&burst, true, raw);
            near(s->punch_hold_pitch, hold + (targets[shot] - hold) * rise, 1e-6);
            assert(s->punch_hold_pitch >= ceiling && pitch >= -2.38f);
            if (shot < 4)
                assert(pitch < previous);
            previous = pitch;
            shot_min = fminf(shot_min, pitch);
            shot_max = fmaxf(shot_max, pitch);
        }
        peak = fminf(peak, shot_min);
        if (shot < 4) {
            assert(previous >= low[shot] && previous <= high[shot]);
            ramp_end[shot] = previous;
        } else {
            const float oscillation = shot_max - shot_min;
            assert(oscillation <= 0.20f);
            max_oscillation = fmaxf(max_oscillation, oscillation);
        }
        if (shot == 3)
            fourth = burst;
        if (shot == 4)
            fifth_excursion = before - shot_min;
    }
    near(s->punch_hold_pitch, ceiling, 0.001);

    AimFixture partial = burst;
    const float ceased = burst.engine_pitch;
    for (unsigned ms = 140; ms <= 800; ms += 10) {
        const float before = burst.engine_pitch, hold = s->punch_hold_pitch;
        const float pitch = aim_frame(&burst, true, 0.0f);
        if (ms <= 180)
            near(pitch, ceased, 0.02);
        else {
            assert(pitch > before && pitch - before <= 0.16f && pitch <= 0.0f);
            near(s->punch_hold_pitch, hold * exp(-0.01 / 0.140), 1e-6);
        }
        if (ms == 230)
            assert(s->punch_burst_shots == 10);
        if (ms == 250)
            assert(s->punch_burst_shots == 0);
        if (ms == 290)
            partial = burst;
    }
    assert(fabsf(burst.engine_pitch) < 0.05f);

    const float restart_hold = partial.state.punch_hold_pitch;
    const float restart_step = 0.25f * (restart_hold - ceiling) + 0.17f;
    near(restart_hold, -1.0, 0.05);
    near(restart_step, 0.465, 0.015);
    const float restart_before = partial.engine_pitch;
    ads_trigger_recoil(&partial.state);
    near(partial.state.punch_target_pitch, restart_hold - restart_step, 1e-6);
    near(aim_frame(&partial, false, -2.0f), restart_before - 0.14f, 1e-6);
    for (unsigned tick = 1; tick <= 13; ++tick) {
        const float before = partial.engine_pitch;
        const float pitch = aim_frame(&partial, true, fminf(0.0f, -2.0f + 0.2f * tick));
        assert(pitch < before && pitch - before >= -0.16f);
        assert(partial.state.punch_hold_pitch >= ceiling);
    }
    near(partial.engine_pitch, restart_before - restart_step, 0.04);

    fourth.engine_pitch += 1.95f;
    const float corrected = fourth.engine_pitch;
    near(corrected, 0.0, 0.05);
    near(aim_frame(&fourth, false, 0.0f), corrected, 1e-6);
    assert(fourth.state.recoverable_pitch < -1.85f);
    for (unsigned shot = 0; shot < 2; ++shot) {
        ads_trigger_recoil(&fourth.state);
        aim_frame(&fourth, false, -2.0f);
        for (unsigned tick = 1; tick <= 13; ++tick)
            aim_frame(&fourth, true, fminf(0.0f, -2.0f + 0.2f * tick));
    }
    for (unsigned ms = 140; ms <= 800; ms += 10) {
        const float before = fourth.engine_pitch;
        const float pitch = aim_frame(&fourth, true, 0.0f);
        assert(pitch >= before && pitch - before <= 0.16f && pitch <= 1.95f + 1e-6f);
    }
    near(fourth.engine_pitch, 1.95f, 0.05f);

    printf("PASS 10-shot ADS engine aim: ramp %.3f / %.3f / %.3f / %.3f deg; peak %.3f deg; "
           "post-trigger oscillation <= %.3f deg; shot 5 total excursion %.3f deg; "
           "max view-pitch error %.9f deg; recovery %.3f deg; "
           "refire step %.3f deg; manual recovery settled at %.3f deg\n",
           ramp_end[0], ramp_end[1], ramp_end[2], ramp_end[3], peak, max_oscillation, fifth_excursion,
           fmaxf(burst.max_alignment_error, fmaxf(partial.max_alignment_error, fourth.max_alignment_error)),
           burst.engine_pitch, restart_step, fourth.engine_pitch);
}

static AimFixture four_shot_burst(bool toggle)
{
    AimFixture f = aim_fixture();
    f.config.ads_toggle = toggle;
    f.state.toggle_latched = toggle;
    for (unsigned shot = 0; shot < 4; ++shot) {
        ads_trigger_recoil(&f.state);
        aim_frame(&f, false, 0.0f);
        for (unsigned tick = 0; tick < 13; ++tick)
            aim_frame(&f, true, 0.0f);
    }
    assert(f.engine_pitch < -1.85f && f.state.punch_burst_shots == 4);
    return f;
}

static float recovery_frame(AimFixture *f, AdsInput in)
{
    const float raw[3] = {2.5f, 0.4f, -0.2f}; // Landing flinch stays native even during burst recovery.
    const float before = f->engine_pitch;
    float view[3] = {before + raw[0], raw[1], raw[2]};
    ads_tick(&f->state, &f->config, in);
    const float delta = ads_step_engine_aim_pitch(&f->state, before, true, &f->engine_pitch);
    assert(fabsf(delta) <= 0.25f);
    ads_apply_view_punch_filter(&f->state, raw, delta, view);
    if (f->state.eased == 0.0f) {
        near(view[0], f->engine_pitch + raw[0], 1e-6);
        assert(view[1] == raw[1] && view[2] == raw[2]);
    }
    return delta;
}

static void test_ads_shove_and_exit_recovery(void)
{
    float max_shove = 0.0f, max_release = 0.0f;
    const int sequences[] = {ADS_VM_IDLE, ADS_VM_MELEE, ADS_VM_MELEE_LAYER};
    for (unsigned toggle = 0; toggle < 2; ++toggle) {
        for (unsigned cause = 0; cause < sizeof(sequences) / sizeof(*sequences); ++cause) {
            AimFixture f = four_shot_burst(toggle != 0);
            AdsInput in = aim_input;
            in.dt = 1.0f / 60.0f;
            in.vm_seq = sequences[cause];
            in.shove_key_down = cause == 0;  // Either the key alone or a melee sequence alone.
            max_shove = fmaxf(max_shove, recovery_frame(&f, in));
            assert(!f.state.aiming && f.state.alpha == 0 && f.state.eased == 0 && !f.state.toggle_latched);
            assert(f.engine_pitch < -1.5f && f.state.recoverable_pitch < -1.5f);
            if (cause == 0) {
                assert(f.state.shove_cancel_hold && f.state.shove_grace_timer == 0.22f);
                in.shove_key_down = false;
            }
            for (unsigned frame = 1; frame < 48; ++frame) {
                if (cause == 0 && frame == 20)
                    in.vm_seq = ADS_VM_IDLE;  // Recovery and hold cancellation outlive the grace window.
                const float delta = recovery_frame(&f, in);
                assert(delta >= 0.0f && f.engine_pitch <= 1e-6f && f.state.eased == 0.0f);
                max_shove = fmaxf(max_shove, delta);
                if (frame == 12)
                    assert(f.engine_pitch < -0.25f);
            }
            assert(fabsf(f.engine_pitch) < 0.01f && f.state.shove_grace_timer == 0.0f);
            in.vm_seq = ADS_VM_IDLE;
            if (cause == 0) {
                assert(f.state.shove_cancel_hold && !ads_tick(&f.state, &f.config, in).ads_entered);
                in.ads_key_down = false;
                ads_tick(&f.state, &f.config, in);
                assert(!f.state.shove_cancel_hold);
                in.ads_key_down = true;
                assert(ads_tick(&f.state, &f.config, in).ads_entered);
            }
        }
    }

    for (unsigned manual = 0; manual < 2; ++manual) {
        AimFixture f = four_shot_burst(false);
        AdsInput release = aim_input;
        release.ads_key_down = false;
        release.dt = 1.0f / 60.0f;
        for (unsigned frame = 0; frame < 48; ++frame) {
            if (manual && frame == 12) {
                assert(f.state.eased == 0.0f && f.state.recoverable_pitch < -0.25f);
                f.engine_pitch += 0.40f;
            }
            const float delta = recovery_frame(&f, release);
            max_release = fmaxf(max_release, fabsf(delta));
            assert(!f.state.aiming);
            if (manual) {
                assert(f.engine_pitch <= 0.42f);
                if (frame >= 12)
                    assert(delta >= 0.0f);
            } else {
                assert(f.engine_pitch <= 0.01f);
            }
            if (frame == 0)
                assert(f.state.eased > 0.0f && f.state.eased < 1.0f && f.engine_pitch < -1.5f);
            if (frame == 10)
                assert(f.state.eased == 0.0f && f.state.recoverable_pitch < -0.25f);
        }
        if (manual)
            near(f.engine_pitch, 0.40f, 0.02f);
        else
            assert(fabsf(f.engine_pitch) < 0.02f);
    }
    printf("PASS immediate Hold/Toggle shove, both melee sequences, landing punch passthrough, "
           "four-shot recovery at 60 Hz: shove <= %.3f deg, release <= %.3f deg; +0.40 deg pull preserved\n",
           max_shove, max_release);
}

static void test_ads_aim_boundaries(void)
{
    AimFixture f = aim_fixture();
    AdsState *s = &f.state;
    float new_pitch;
    s->punch_hold_pitch = -0.25f;
    near(ads_step_engine_aim_pitch(s, -88.95f, true, &new_pitch), -0.05, 1e-5);
    assert(new_pitch == -89.0f);
    near(s->recoverable_pitch, -0.05, 1e-5);
    s->punch_hold_pitch = 0.0f;
    near(ads_step_engine_aim_pitch(s, new_pitch, true, &new_pitch), 0.05, 1e-5);
    near(new_pitch, -88.95, 1e-5);
    assert(s->recoverable_pitch == 0.0f);

    const float hits[][3] = {{2.5f, 0.8f, -0.4f}, {-15.0f, 4.0f, 6.0f}};
    float view[3];
    for (unsigned i = 0; i < sizeof(hits) / sizeof(*hits); ++i) {
        memcpy(view, hits[i], sizeof(view));
        ads_apply_view_punch_filter(s, hits[i], 0.0f, view);
        assert(!memcmp(view, hits[i], sizeof(view)));
        ads_apply_view_punch_filter(s, hits[i], -0.14f, view);
        near(view[0], hits[i][0] - 0.14f, 1e-6);
        assert(view[1] == hits[i][1] && view[2] == hits[i][2]);
    }
    const float raw[3] = {-2.0f, 0.4f, -0.2f};
    s->eased = 0.5f;
    s->recoil_shot_count = 1;
    s->jolt_burst_timer = 0.0f;
    memcpy(view, raw, sizeof(view));
    ads_apply_view_punch_filter(s, raw, -0.14f, view);
    near(view[0], -0.44, 1e-6);
    near(view[1], 0.09, 1e-6);
    near(view[2], 0.0, 1e-6);
    view[0] = 88.97f;
    ads_apply_view_punch_filter(s, NULL, 0.14f, view);
    assert(view[0] == 89.0f);
    const float invalid[3] = {raw[0], NAN, raw[2]};
    memcpy(view, raw, sizeof(view));
    ads_apply_view_punch_filter(s, invalid, -0.14f, view);
    ads_apply_view_punch_filter(s, raw, NAN, view);
    near(view[0], -2.14, 1e-6);
    assert(view[1] == raw[1] && view[2] == raw[2]);
    view[2] = INFINITY;
    ads_apply_view_punch_filter(s, raw, -0.14f, view);
    near(view[0], -2.28, 1e-6);
    assert(view[1] == raw[1] && isinf(view[2]));
    assert(ads_step_engine_aim_pitch(s, NAN, true, &new_pitch) == 0.0f && isnan(new_pitch));
    assert(!s->has_last_engine_pitch && s->prev_shaped_pitch == 0.0f && s->recoverable_pitch == 0.0f);

    s->punch_hold_pitch = -0.5f;
    assert(ads_step_engine_aim_pitch(s, 15.0f, true, NULL) < 0.0f);
    assert(ads_step_engine_aim_pitch(s, 15.0f, false, &new_pitch) == 0.0f && new_pitch == 15.0f);
    assert(!s->has_last_engine_pitch && s->prev_shaped_pitch == 0.0f && s->recoverable_pitch == 0.0f);

    AdsInput hip = aim_input;
    hip.ads_key_down = false;
    hip.dt = 0.1f;
    ads_tick(s, &f.config, hip);
    ads_tick(s, &f.config, hip);
    assert(!s->has_last_engine_pitch && s->last_engine_pitch == 0.0f &&
           s->prev_shaped_pitch == 0.0f && s->recoverable_pitch == 0.0f);
    assert(s->eased == 0.0f && s->punch_hold_pitch < 0.0f);
    memcpy(view, raw, sizeof(view));
    ads_apply_view_punch_filter(s, NULL, -0.14f, view);
    near(view[0], raw[0] - 0.14f, 1e-6);
    assert(view[1] == raw[1] && view[2] == raw[2]);
    hip.dead = true;
    ads_tick(s, &f.config, hip);
    assert(s->punch_hold_pitch == 0.0f && s->punch_burst_shots == 0);
    assert(ads_step_engine_aim_pitch(s, 15.0f, true, &new_pitch) == 0.0f && new_pitch == 15.0f);
    puts("PASS ADS aim clamp, hit passthrough, transition weighting, invalid inputs and death reset");
}

static void test_ini(void)
{
    wchar_t temp[MAX_PATH], path[MAX_PATH];
    const DWORD temp_length = GetTempPathW(MAX_PATH, temp);
    assert(temp_length > 0 && temp_length < MAX_PATH);
    assert(swprintf(path, MAX_PATH, L"%lsads_roundtrip_\u00e9.ini", temp) > 0);
    AdsConfig cfg = {.optic = 2, .ads_vk = 'V', .optic_vk = 'N', .ads_toggle = true,
                     .skin_variant = 2, .metal_pct = 120, .gloss_pct = 80, .one_kill_evo = true};
    AdsConfig loaded;
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 0);
    ads_config_defaults(WEAPON_FLATLINE, &loaded);
    assert(ads_config_evo_vol_pct_get(WEAPON_FLATLINE) == 100);
    assert(ads_config_dark_bright_pct_get(WEAPON_FLATLINE) == 100 && ads_config_vfx_bright_pct_get(WEAPON_FLATLINE) == 100);
    for (unsigned i = 0; i < ADS_EVO_OPTIONS; ++i) {
        for (unsigned f = 0; f < ADS_EVO_FIELDS; ++f)
            ads_config_evo_pts_set(WEAPON_FLATLINE, f, ads_evo_options[f][i]);
        ads_config_evo_max_stage_fx_set(WEAPON_FLATLINE, i % 2);
        assert(ads_config_save_ini(WEAPON_FLATLINE, &cfg, path));
        ads_config_defaults(WEAPON_FLATLINE, &loaded);
        assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
        for (unsigned f = 0; f < ADS_EVO_FIELDS; ++f)
            assert(ads_config_evo_pts_get(WEAPON_FLATLINE, f) == ads_evo_options[f][i]);
        assert(ads_config_evo_max_stage_fx_get(WEAPON_FLATLINE) == (i % 2));
    }
    FILE *legacy = _wfopen(path, L"wb");
    assert(legacy && fputs("indep_gunfire=0\nevo_tier_pts=25\nevo_common_pts=-1\nevo_special_pts=4\n"
                           "evo_boss_pts=1\nevo_max_stage_fx=2\n", legacy) >= 0 && !fclose(legacy));
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, false);
    assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path) && ads_config_indep_gunfire_get(WEAPON_FLATLINE));
    // Values 25, 4 and 1 used to be rejected because they were not presets.
    assert(ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_TIER) == 25 && ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_COMMON) == 1 &&
           ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_SPECIAL) == 4 && ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_BOSS) == 1 &&
           ads_config_evo_max_stage_fx_get(WEAPON_FLATLINE));
    const unsigned point_cases[][4] = {{5,1,1,0}, {50,5,20,20}, {35,7,37,83}, {100,10,50,100}};
    for (unsigned row = 0; row < sizeof(point_cases)/sizeof(point_cases[0]); ++row) {
        for (unsigned f = 0; f < ADS_EVO_FIELDS; ++f)
            ads_config_evo_pts_set(WEAPON_FLATLINE, f, point_cases[row][f]);
        assert(ads_config_save_ini(WEAPON_FLATLINE, &cfg, path));
        ads_config_defaults(WEAPON_FLATLINE, &loaded);
        assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
        for (unsigned f = 0; f < ADS_EVO_FIELDS; ++f)
            assert(ads_config_evo_pts_get(WEAPON_FLATLINE, f) == point_cases[row][f]);
    }
    legacy = _wfopen(path, L"wb");
    assert(legacy && fputs("evo_tier_pts=105\nevo_common_pts=11\nevo_special_pts=51\nevo_boss_pts=101\n", legacy) >= 0 && !fclose(legacy));
    assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
    assert(ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_TIER) == 20 && ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_COMMON) == 1 &&
           ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_SPECIAL) == 5 && ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_BOSS) == 20);
    ads_config_evo_pts_set(WEAPON_FLATLINE, ADS_EVO_TIER, 0);
    assert(ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_TIER) == 20);
    ads_config_evo_pts_set(WEAPON_FLATLINE, ADS_EVO_TIER, 23);
    assert(ads_config_evo_pts_get(WEAPON_FLATLINE, ADS_EVO_TIER) == 20);
    puts("PASS custom points: non-presets, limits, direct mode and INI rejection");
    for (int value = 60; value <= 140; value += 10) {
        ads_config_dark_bright_pct_set(WEAPON_FLATLINE, value);
        ads_config_vfx_bright_pct_set(WEAPON_FLATLINE, 200 - value);
        assert(ads_config_save_ini(WEAPON_FLATLINE, &cfg, path));
        ads_config_defaults(WEAPON_FLATLINE, &loaded);
        assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
        assert(ads_config_dark_bright_pct_get(WEAPON_FLATLINE) == value && ads_config_vfx_bright_pct_get(WEAPON_FLATLINE) == 200 - value);
    }
    ads_config_dark_bright_pct_set(WEAPON_FLATLINE, -5);
    ads_config_vfx_bright_pct_set(WEAPON_FLATLINE, 300);
    assert(ads_config_dark_bright_pct_get(WEAPON_FLATLINE) == 60 && ads_config_vfx_bright_pct_get(WEAPON_FLATLINE) == 140);
    ads_config_defaults(WEAPON_FLATLINE, &loaded);
    const int volumes[] = {0, 60, 70, 80, 90, 100, 110, 120, 130, -10, 50, 65, 140};
    for (unsigned i = 0; i < sizeof(volumes) / sizeof(volumes[0]); ++i) {
        const int expected = i < 9 ? volumes[i] : 100;
        ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 70);
        ads_config_evo_vol_pct_set(WEAPON_FLATLINE, volumes[i]);
        assert(ads_config_evo_vol_pct_get(WEAPON_FLATLINE) == expected);
        assert(ads_config_save_ini(WEAPON_FLATLINE, &cfg, path));
        ads_config_evo_vol_pct_set(WEAPON_FLATLINE, expected ? 0 : 100);
        assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path) && ads_config_evo_vol_pct_get(WEAPON_FLATLINE) == expected);
        FILE *raw = _wfopen(path, L"wb");
        assert(raw && fprintf(raw, "[flatline_evo]\nevo_vol_pct=%d\n", volumes[i]) > 0 && !fclose(raw));
        assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path) && ads_config_evo_vol_pct_get(WEAPON_FLATLINE) == expected);
    }
    ads_config_low_ammo_cue_set(WEAPON_FLATLINE, false);
    ads_config_defaults(WEAPON_FLATLINE, &loaded);
    assert(ads_config_low_ammo_cue_get(WEAPON_FLATLINE));
    ads_config_low_ammo_cue_set(WEAPON_FLATLINE, false);
    assert(!loaded.one_kill_evo && loaded.tactical_reload);
    assert(loaded.skin_variant == 0 && loaded.metal_pct == 100 && loaded.gloss_pct == 100);
    assert(ads_config_save_ini(WEAPON_FLATLINE, &cfg, path));
    ads_config_low_ammo_cue_reset_default(WEAPON_FLATLINE);
    assert(ads_config_low_ammo_cue_get(WEAPON_FLATLINE));
    assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
    assert(!ads_config_low_ammo_cue_get(WEAPON_FLATLINE));
    assert(loaded.optic == 2 && loaded.ads_vk == 'V' && loaded.optic_vk == 'N' &&
           loaded.ads_toggle && !loaded.fov_zoom && loaded.one_kill_evo && !loaded.tactical_reload);
    assert(loaded.skin_variant == 2 && loaded.metal_pct == 120 && loaded.gloss_pct == 80);
    cfg.one_kill_evo = false;
    ads_config_low_ammo_cue_set(WEAPON_FLATLINE, true);
    cfg.tactical_reload = true;
    assert(ads_config_save_ini(WEAPON_FLATLINE, &cfg, path));
    assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path) && !loaded.one_kill_evo && loaded.tactical_reload);
    FILE *file = _wfopen(path, L"wb");
    assert(file);
    assert(fputs("\xef\xbb\xbf[flatline_evo]\r\noptic=1\noptic=99\nads_vk=0x02\n"
                 "optic_vk=0x42 ; B\nads_toggle=nonsense\nfov_zoom=0\nfuture=17\none_kill_evo=2\none_kill_evo=on\n", file) >= 0);
    assert(fclose(file) == 0);
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 0);
    loaded.one_kill_evo = true;
    ads_config_low_ammo_cue_set(WEAPON_FLATLINE, false);
    assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
    assert(ads_config_low_ammo_cue_get(WEAPON_FLATLINE));
    assert(ads_config_evo_vol_pct_get(WEAPON_FLATLINE) == 100);
    assert(loaded.optic == 1 && loaded.ads_vk == 0x06 && loaded.optic_vk == 'B' &&
           !loaded.ads_toggle && !loaded.fov_zoom && !loaded.one_kill_evo && loaded.tactical_reload);
    assert(loaded.skin_variant == 0 && loaded.metal_pct == 100 && loaded.gloss_pct == 100);
    const struct { const char *settings; int skin, metal, gloss; } appearance_cases[] = {
        {"skin_variant=99\nmetallic_pct=-1\ngloss_pct=201\n", 3, 60, 140},
        {"skin_variant=-1\nmetallic_pct=999\ngloss_pct=-7\n", 0, 140, 60},
        {"skin_variant=3\nmetallic_pct=138\ngloss_pct=87\n", 3, 140, 90},
        {"skin_variant=bad\nmetallic_pct=bad\ngloss_pct=bad\n", 0, 100, 100},
    };
    for (unsigned i = 0; i < sizeof(appearance_cases) / sizeof(*appearance_cases); ++i) {
        file = _wfopen(path, L"wb");
        assert(file && fputs(appearance_cases[i].settings, file) >= 0 && fclose(file) == 0);
        assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
        assert(loaded.skin_variant == appearance_cases[i].skin &&
               loaded.metal_pct == appearance_cases[i].metal && loaded.gloss_pct == appearance_cases[i].gloss);
    }
    file = _wfopen(path, L"wb");
    assert(file && fputs("b05_shader=0\ndark_bright_pct=113\n", file) >= 0 && fclose(file) == 0);
    assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
    assert(ads_config_dark_bright_pct_get(WEAPON_FLATLINE) == 110 && ads_config_vfx_bright_pct_get(WEAPON_FLATLINE) == 100);
    assert(_wremove(path) == 0);
    loaded.optic = 1;
    assert(!ads_config_load_ini(WEAPON_FLATLINE, &loaded, path) && loaded.optic == 1);
    puts("PASS Unicode-path INI round trip, appearance defaults, clamps and metallic quantization");
}

static void check_bag_cycles(EvoSoundBag *bag, unsigned cycles)
{
    unsigned last = bag->count;
    for (unsigned cycle = 0; cycle < cycles; ++cycle) {
        unsigned seen = 0;
        for (unsigned i = 0; i < bag->count; ++i) {
            const unsigned picked = evo_sound_bag_next(bag);
            assert(picked < bag->count && (bag->count == 1 || picked != last));
            seen |= 1u << picked;
            last = picked;
        }
        assert(seen == (1u << bag->count) - 1u);
    }
}

static void test_evo_sound_bag(void)
{
    const uint32_t seeds[] = {0, 1, 17, 0x6D2B79F5u, UINT32_MAX};
    for (unsigned count = 1; count <= 4; ++count) {
        for (unsigned i = 0; i < sizeof(seeds) / sizeof(*seeds); ++i) {
            EvoSoundBag bag, fresh;
            evo_sound_bag_init(&bag, count, seeds[i]);
            check_bag_cycles(&bag, 160);
            (void)evo_sound_bag_next(&bag);
            const uint32_t rng = bag.rng;
            const unsigned char last = bag.last;
            evo_sound_bag_reset(&bag);
            assert(bag.cursor == count && !bag.has_last && bag.last == last && bag.rng == rng);
            evo_sound_bag_init(&fresh, count, rng);
            assert(evo_sound_bag_next(&bag) == evo_sound_bag_next(&fresh));
            assert(bag.rng == fresh.rng && bag.has_last);
            evo_sound_bag_reset(&bag);
            check_bag_cycles(&bag, 160);
        }
    }
    puts("PASS evolution sound bags: full permutations, no repeats across refills, reset keeps RNG");
}

static void test_laser_filter(void)
{
    AdsState s = {.recoil_shot_count = 1};
    const float raw[3] = {-2, 4, -4};
    float out[3];
    for (int i = 0; i <= 2; ++i) {
        s.eased = 0.5f * i;
        float view[3] = {-2, 4, -4};
        ads_apply_view_punch_filter(&s, raw, 0, view);
        ads_filter_laser_punch(&s, raw, out);
        for (int j = 0; j < 3; ++j)
            near(out[j], view[j], 1e-6);
        near(out[0], -0.6f * (1 - s.eased), 1e-6);
        near(out[1], 1.6f + 0.15f * s.eased, 1e-6);
        near(out[2], -1, 1e-6);
    }
    s.punch_burst_timer = s.jolt_burst_timer = 1;
    ads_filter_laser_punch(&s, raw, out);
    assert(out[0] == 0 && out[1] == 4 && out[2] == -4);
    ads_filter_laser_punch(&s, (float[]){-2, NAN, 1}, out);
    assert(out[0] == -2 && isnan(out[1]) && out[2] == 1);
}

static void test_optic_recoil(void)
{
    AdsInput input = {.dt = 0.05f, .holding_ak47 = true, .ads_key_down = true, .vm_seq = ADS_VM_IDLE};
    for (int i = 0; i < ADS_OPTIC_COUNT; ++i) {
        AdsConfig cfg = {.optic = i};
        AdsState s;
        const float pitch = i == 2 ? 1.85f : 1, jolt = i == 2 ? 1.35f : 1;
        ads_reset(&s, &cfg);
        ads_trigger_recoil(&s);
        near(s.jolt_back_vel, -14, 1e-6);
        near(s.jolt_back, -0.28, 1e-6);
        ads_reset(&s, &cfg);
        s.eased = s.alpha = 1;
        ads_trigger_recoil(&s);
        near(s.punch_target_pitch, -0.715f * pitch, 1e-6);
        near(s.punch_micro_pitch, -0.14f * pitch, 1e-6);
        near(s.jolt_back_vel, -13.5f * jolt, 1e-6);
        near(s.jolt_back, -0.20f * jolt, 1e-6);
        for (int n = 0; n < 30; ++n)
            ads_trigger_recoil(&s);
        near(s.punch_target_pitch, -2.18f * pitch, 1e-6);
        near(s.punch_micro_pitch, -0.18f * pitch, 1e-6);
        s.punch_hold_pitch = -1;
        s.punch_burst_timer = 0.3f;
        ads_tick(&s, &cfg, input);
        near(s.punch_hold_pitch, -expf(-input.dt / (i == 2 ? 0.1655f : 0.14f)), 1e-6);
        if (i == 1) {
            cfg.optic = 2;
            ads_tick(&s, &cfg, input);
            const float blend = -expm1f(-input.dt / 0.055f);
            near(s.cur_recoil_pitch_scale, 1 + 0.85f * blend, 1e-6);
            near(s.cur_recoil_jolt_scale, 1 + 0.35f * blend, 1e-6);
        }
    }
}

static void test_render_attachments(void)
{
    const float origin[] = {10,20,30}, zero[] = {0,0,0}, angles[] = {12,43,-5};
    const float view[] = {0,-1,0,20, 0,0,1,-30, -1,0,0,10, 0,0,0,1};
    const float world[3][4] = {{0,-1,0,14},{1,0,0,22},{0,0,1,33}};
    float local[3][4], pose[3][4];
    assert(ads_extract_attach_in_cam(view, world, local));
    assert(ads_extract_attach_in_cam_pose(origin, zero, world, pose));
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            near(local[i][j], pose[i][j], 1e-5);
    assert(ads_extract_attach_in_cam_pose(origin, angles, world, pose));
    assert(ads_reconstruct_attach_world(origin, angles, pose, pose));
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            near(pose[i][j], world[i][j], 1e-5);
    const float corr[3][4] = {{0,-1,0,1},{1,0,0,2},{0,0,1,3}};
    assert(ads_apply_world_corr_at_origin(corr, zero, origin, pose, pose));
    near(pose[0][3], 9, 1e-5);
    near(pose[1][3], 26, 1e-5);
    near(pose[2][3], 36, 1e-5);
    near(pose[0][0], -1, 1e-5);
    assert(!ads_reconstruct_attach_world(origin, (float[]){0,NAN,0}, local, pose));
    near(pose[0][3], 9, 1e-5);
}

static void test_locomotion_and_kill_status(void)
{
    AdsConfig cfg;
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    assert(ads_config_sprint_anim_get(WEAPON_FLATLINE) && ads_config_crouch_anim_get(WEAPON_FLATLINE) && ads_config_kill_feedback_get(WEAPON_FLATLINE));

    AdsLocoState s;
    ads_loco_reset(&s);
    const float base_pos[3] = {10.0f, -5.0f, 64.0f};
    const float base_ang[3] = {5.0f, 90.0f, 0.0f};
    float out_pos[3], out_ang[3];

    // Stationary is a strict no-op.
    ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .on_ground = true, .sprint_enabled = true});
    ads_apply_locomotion(&s, base_pos, base_ang, 0.0f, out_pos, out_ang);
    assert(!memcmp(out_pos, base_pos, sizeof(base_pos)) && !memcmp(out_ang, base_ang, sizeof(base_ang)));

    // Shift-walk (85 u/s) produces walk bob only, never sprint.
    for (int i = 0; i < 40; ++i)
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 85.0f, .speed_xy = 85.0f,
                                         .on_ground = true, .sprint_enabled = true});
    assert(s.bob_amp > 0.2f && s.sprint_blend == 0.0f && !s.sprint_latched);
    ads_apply_locomotion(&s, base_pos, base_ang, 0.0f, out_pos, out_ang);
    assert(memcmp(out_pos, base_pos, sizeof(base_pos)) != 0 || memcmp(out_ang, base_ang, sizeof(base_ang)) != 0);

    // Pure strafe (vel_fwd=0) and backward (vel_fwd=-220) do NOT sprint.
    for (int i = 0; i < 30; ++i)
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 0.0f, .vel_right = 220.0f, .speed_xy = 220.0f,
                                         .on_ground = true, .sprint_enabled = true});
    assert(!s.sprint_latched && s.sprint_blend == 0.0f && fabsf(s.sway_side) > 0.5f);
    for (int i = 0; i < 30; ++i)
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = -220.0f, .speed_xy = 220.0f,
                                         .on_ground = true, .sprint_enabled = true});
    assert(!s.sprint_latched && s.sprint_blend == 0.0f);

    // Bhop anti-jitter: repeated brief grounded landings (< 0.25s) alternating with airborne frames never latch sprint.
    for (int hop = 0; hop < 6; ++hop) {
        for (int i = 0; i < 6; ++i) // 0.12s grounded
            ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 220.0f, .speed_xy = 220.0f,
                                             .on_ground = true, .sprint_enabled = true});
        assert(!s.sprint_latched && s.sprint_blend == 0.0f);
        for (int i = 0; i < 15; ++i) // 0.30s airborne
            ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 250.0f, .speed_xy = 250.0f,
                                             .on_ground = false, .sprint_enabled = true});
        assert(!s.sprint_latched && s.sprint_hold_timer == 0.0f);
    }

    // Diagonal W+A (vel_fwd = 155.6 > 145 enter threshold) held >= 0.35s latches sprint and ramps blend to 1.
    for (int i = 0; i < 15; ++i) // 0.30s < 0.35s delay: not latched yet
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 155.6f, .vel_right = -155.6f, .speed_xy = 220.0f,
                                         .on_ground = true, .sprint_enabled = true});
    assert(!s.sprint_latched && s.sprint_blend == 0.0f);
    for (int i = 0; i < 45; ++i) // additional 0.90s -> latches and reaches full blend
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 155.6f, .vel_right = -155.6f, .speed_xy = 220.0f,
                                         .on_ground = true, .sprint_enabled = true});
    assert(s.sprint_latched && s.sprint_blend > 0.99f);
    ads_apply_locomotion(&s, base_pos, base_ang, 0.0f, out_pos, out_ang);
    for (int i = 0; i < 3; ++i)
        assert(isfinite(out_pos[i]) && isfinite(out_ang[i]));
    assert(fabsf(out_ang[1] - base_ang[1]) > 5.0f || fabsf(out_ang[0] - base_ang[0]) > 5.0f);

    // Hysteresis: 138 u/s stays latched; 130 u/s (< 132 exit) held past 0.05s slowdown grace unlatches.
    ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 138.0f, .speed_xy = 138.0f,
                                     .on_ground = true, .sprint_enabled = true});
    assert(s.sprint_latched);
    for (int i = 0; i < 3; ++i)
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 130.0f, .speed_xy = 130.0f,
                                         .on_ground = true, .sprint_enabled = true});
    assert(!s.sprint_latched);

    // Full ADS suppresses locomotion completely (strict no-op).
    ads_apply_locomotion(&s, base_pos, base_ang, 1.0f, out_pos, out_ang);
    assert(!memcmp(out_pos, base_pos, sizeof(base_pos)) && !memcmp(out_ang, base_ang, sizeof(base_ang)));

    // Disabled toggle / ducking / sprint_blocked prevent sprint.
    ads_loco_reset(&s);
    for (int i = 0; i < 20; ++i)
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 220.0f, .speed_xy = 220.0f,
                                         .on_ground = true, .sprint_enabled = false});
    assert(!s.sprint_latched && s.sprint_blend == 0.0f);
    for (int i = 0; i < 20; ++i)
        ads_loco_tick(&s, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 220.0f, .speed_xy = 220.0f,
                                         .on_ground = true, .ducking = true, .sprint_enabled = true});
    assert(!s.sprint_latched && s.sprint_blend == 0.0f);

    // Apex crouch hold + 0.35s bhop/landing guard + 14-frame sprintslide_0.cast handoff.
    const int rates[] = {30, 60, 120, 240};
    for (unsigned r = 0; r < 4; ++r) {
        const int hz = rates[r];
        const float zero[3] = {0.0f, 0.0f, 0.0f};
        ads_loco_reset(&s);
        AdsLocoInput ci = {.dt = 1.0f / (float)hz, .on_ground = false, .ducking = true, .crouch_enabled = true};
        // Airborne crouch-jump never triggers crouch.
        for (int k = 0; k < hz / 2; ++k)
            ads_loco_tick(&s, ci);
        assert(s.crouch_blend == 0.0f && !s.slide_active);
        // Bhop short landings (< 0.35s) alternating with air never trigger crouch.
        for (int hop = 0; hop < 4; ++hop) {
            ci.on_ground = true;
            for (int k = 0; k < hz / 5; ++k) // 0.20s < 0.35s
                ads_loco_tick(&s, ci);
            assert(s.crouch_blend == 0.0f);
            ci.on_ground = false;
            for (int k = 0; k < hz / 4; ++k)
                ads_loco_tick(&s, ci);
            assert(s.crouch_ground_timer == 0.0f && s.crouch_blend == 0.0f);
        }
        // Once grounded >= 0.35s, pressing crouch triggers on Frame 1 with zero delay & zero bounce.
        ci.on_ground = true;
        ci.ducking = false;
        for (int k = 0; k < hz; ++k)
            ads_loco_tick(&s, ci);
        assert(s.crouch_ground_timer >= ADS_CROUCH_LAND_DELAY && s.crouch_blend == 0.0f);
        ci.ducking = true;
        ads_loco_tick(&s, ci);
        assert(s.crouch_blend > 0.01f);
        ads_apply_locomotion(&s, zero, zero, 0.0f, out_pos, out_ang);
        assert(out_ang[2] < -0.5f);
        float prev_roll = out_ang[2];
        for (int k = 0; k < hz; ++k) {
            ads_loco_tick(&s, ci);
            ads_apply_locomotion(&s, zero, zero, 0.0f, out_pos, out_ang);
            assert(isfinite(out_ang[0]) && isfinite(out_ang[1]) && isfinite(out_ang[2]));
            assert(out_ang[2] <= prev_roll + 1e-4f && out_ang[2] >= -60.0f);
            prev_roll = out_ang[2];
        }
        assert(fabsf(out_ang[2] - (-59.80f)) < 0.25f);
        assert(fabsf(out_ang[0]) < 1.0f && fabsf(out_ang[1]) < 1.0f);
        // Full ADS completely suppresses crouch pose.
        ads_apply_locomotion(&s, base_pos, base_ang, 1.0f, out_pos, out_ang);
        assert(!memcmp(out_pos, base_pos, sizeof(base_pos)) && !memcmp(out_ang, base_ang, sizeof(base_ang)));
        // Blocked action (reload/shove) smoothly fades blend to 0 and restores monotonically.
        ci.crouch_blocked = true;
        for (int k = 0; k < hz; ++k)
            ads_loco_tick(&s, ci);
        assert(s.crouch_blend < 0.01f);
        ci.crouch_blocked = false;
        for (int k = 0; k < hz; ++k)
            ads_loco_tick(&s, ci);
        assert(s.crouch_blend > 0.99f);
        // Release crouch: immediate monotonic return to exact no-op (zero rebound past 0 deg).
        ci.ducking = false;
        prev_roll = -59.80f;
        for (int k = 0; k < hz * 2; ++k) {
            ads_loco_tick(&s, ci);
            ads_apply_locomotion(&s, zero, zero, 0.0f, out_pos, out_ang);
            assert(out_ang[2] >= prev_roll - 1e-4f && out_ang[2] <= 0.05f);
            prev_roll = out_ang[2];
        }
        assert(s.crouch_blend == 0.0f);
        ads_apply_locomotion(&s, base_pos, base_ang, 0.0f, out_pos, out_ang);
        assert(!memcmp(out_pos, base_pos, sizeof(base_pos)) && !memcmp(out_ang, base_ang, sizeof(base_ang)));
        // Sprint -> Crouch triggers Apex sprintslide_0.cast from frame 4 without twitching upward (roll <= -43 deg).
        ci.sprint_enabled = true;
        ci.vel_fwd = ci.speed_xy = 220.0f;
        for (int k = 0; k < hz; ++k)
            ads_loco_tick(&s, ci);
        assert(s.sprint_latched && s.sprint_blend > 0.95f);
        for (int delay = 0; delay <= 2; ++delay) {
            AdsLocoState run = s;
            AdsLocoInput slow = ci;
            slow.vel_fwd = slow.speed_xy = 75.0f;
            slow.vel_right = 45.0f;
            if (delay == 2)
                run.sprint_blend = 0.12f; // newly latched, not yet past the old cutoff
            const int frames = delay == 0 ? 1 : hz / 5;
            for (int k = 0; k < frames; ++k) {
                const float prev = run.sprint_blend;
                ads_loco_tick(&run, slow);
                assert(run.sprint_blend >= prev);
            }
            if (delay)
                assert(!run.sprint_latched);
            if (delay == 2)
                run.sprint_blend = 0.12f;
            float before_pos[3], before_ang[3];
            ads_apply_locomotion(&run, zero, zero, 0, before_pos, before_ang);
            slow.ducking = true;
            ads_loco_tick(&run, slow);
            assert(run.slide_active && run.slide_frame == 4.0f && run.slide_xfade == 0.0f);
            ads_apply_locomotion(&run, zero, zero, 0, out_pos, out_ang);
            for (int j = 0; j < 3; ++j) {
                near(out_ang[j], before_ang[j], 1e-4);
                near(out_pos[j], before_pos[j], 1e-4);
            }
            slow.crouch_enabled = false;
            ads_loco_tick(&run, slow);
            assert(!run.slide_active && run.crouch_blend == 0.0f);
        }
        AdsLocoState stopped = s;
        AdsLocoInput stop = ci;
        stop.vel_fwd = stop.speed_xy = 0;
        for (int k = 0; k < hz; ++k)
            ads_loco_tick(&stopped, stop);
        stop.ducking = true;
        ads_loco_tick(&stopped, stop);
        assert(!stopped.slide_active && stopped.crouch_blend > 0.0f);
        ci.ducking = true;
        ads_loco_tick(&s, ci);
        assert(s.slide_active && !s.sprint_latched && s.crouch_blend > 0.99f);
        for (int k = 0; k < hz; ++k) {
            ads_loco_tick(&s, ci);
            if (k + 1 == hz / 10) {
                const float elapsed = (float)(k + 1) / hz;
                assert(s.slide_active);
                near(s.slide_xfade, elapsed / 0.26f, 1e-4);
                near(s.slide_frame, 4.0f + elapsed * 22.0f, 1e-4);
            }
            ads_apply_locomotion(&s, zero, zero, 0.0f, out_pos, out_ang);
            assert(isfinite(out_pos[0]) && isfinite(out_ang[2]) && out_ang[2] > -64.0f && out_ang[2] < -40.0f);
        }
        assert(!s.slide_active && s.crouch_blend > 0.99f && fabsf(out_ang[2] - (-59.80f)) < 0.35f);
        // Toggle off immediately disables crouch & slide.
        ci.crouch_enabled = false;
        ads_loco_tick(&s, ci);
        assert(s.crouch_blend == 0.0f && !s.slide_active);
    }

    // Running through weapon deploy must hold sprint off until handoff, then ease in smoothly with zero extra delay.
    {
        AdsLocoState dep;
        ads_loco_reset(&dep);
        for (int i = 0; i < 38; ++i) { // 0.76s active deploy while running forward
            ads_loco_tick(&dep, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 220.0f, .speed_xy = 220.0f,
                .on_ground = true, .sprint_enabled = true, .deploy_active = true, .crouch_enabled = true,
                .crouch_blocked = true});
            assert(!dep.sprint_latched && dep.sprint_blend == 0.0f && dep.bob_amp == 0.0f);
        }
        assert(dep.sprint_hold_timer >= ADS_SPRINT_ENTER_DELAY);
        // First tick of settle-tail handoff immediately latches sprint and uses the softer blend curve.
        ads_loco_tick(&dep, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 220.0f, .speed_xy = 220.0f,
            .on_ground = true, .sprint_enabled = true, .deploy_handoff = true, .crouch_enabled = true});
        assert(dep.sprint_latched && dep.sprint_blend > 0.05f && dep.sprint_blend < 0.14f);
        for (int i = 0; i < 12; ++i) {
            ads_loco_tick(&dep, (AdsLocoInput){.dt = 0.02f, .vel_fwd = 220.0f, .speed_xy = 220.0f,
                .on_ground = true, .sprint_enabled = true, .deploy_handoff = (i < 11), .crouch_enabled = true});
        }
        assert(dep.sprint_latched && dep.sprint_blend > 0.65f && dep.sprint_blend < 0.85f);
    }

    // Airborne stock punch must not enter either camera or model pitch.
    {
        AdsState air;
        ads_reset(&air, &cfg);
        ads_tick(&air, &cfg, (AdsInput){.dt = 0.016f, .holding_ak47 = true, .vm_seq = ADS_VM_FIRE, .airborne = true});
        ads_trigger_recoil(&air);
        assert(air.airborne_recoil_timer > 1.0f);
        const float jump_punch[3] = {-28.0f, 10.0f, -6.0f};
        float view[3] = {-28.0f, 10.0f, -6.0f};
        ads_apply_view_punch_filter(&air, jump_punch, 0.0f, view);
        near(view[0], 0.0f, 1e-5);
        near(view[1], 10.0f * 0.08f, 1e-5);
        near(view[2], 0.0f, 1e-5);
        // The VM must not compensate a second time.
        float vm_pos[3], vm_ang[3];
        air.jolt_pitch = air.jolt_yaw = air.jolt_roll = 0.0f;
        ads_apply_hipfire_jolt(&air, base_pos, view, jump_punch, true, vm_pos, vm_ang);
        near(vm_ang[0], 0.0f, 1e-5);
        near(vm_ang[1], 0.0f, 1e-5);
        // Stock VerticalPunch=2, airborne multiplier=2. Include decay between shots.
        const float burst[] = {-4.0f, -1.8f, -5.8f, -3.5f, -7.5f, -0.25f};
        for (unsigned i = 0; i < sizeof(burst) / sizeof(burst[0]); ++i) {
            const float raw[3] = {burst[i], 0, 0};
            float laser[3];
            view[0] = 13.0f + raw[0];
            ads_apply_view_punch_filter(&air, raw, 0, view);
            near(view[0], 13.0f, 1e-5);
            ads_filter_laser_punch(&air, raw, laser);
            near(laser[0], 0, 1e-5);
            view[0] += 0.3f;
            ads_apply_hipfire_jolt(&air, base_pos, view, raw, true, vm_pos, vm_ang);
            near(vm_ang[0], 13.3f, 1e-5);
            for (int k = 1; k <= 2; ++k) {
                air.eased = k * 0.5f;
                view[0] = 13.0f + raw[0];
                ads_apply_view_punch_filter(&air, raw, -0.2f, view);
                near(view[0], 12.8f, 1e-5);
            }
            air.eased = 0;
        }
        // Retail order: VM receives a separate, still punched eye before OverrideView.
        // The first predicted shot precedes the frame tick; later samples exceed both old limits.
        const float pitches[] = {-4, -2, -12, -35, -38, -41.6f, -46, -16, -0.3f, 0, 2.5f};
        for (int k = 0; k <= 2; ++k) {
            AdsState frame;
            ads_reset(&frame, &cfg);
            frame.eased = 0.5f * k;
            for (unsigned j = 0; j < sizeof(pitches) / sizeof(pitches[0]); ++j) {
                const float raw[3] = {pitches[j], 0, 0};
                const float eye[3] = {13 + raw[0], 0, 0};
                float vm_eye[3];
                AdsState snap = frame;
                ads_prepare_vm_eye(&snap, true, j == 0, raw, eye, vm_eye);
                const float expected = 13 + fmaxf(0, raw[0]);
                near(vm_eye[0], expected, 1e-5);
                near(eye[0], 13 + raw[0], 1e-5);
                ads_apply_hipfire_jolt(&snap, base_pos, vm_eye, raw, true, vm_pos, vm_ang);
                near(vm_ang[0], expected, 1e-5);
                frame.airborne_recoil_timer = 1.2f;
                memcpy(view, eye, sizeof(view));
                ads_apply_view_punch_filter(&frame, raw, 0, view);
                near(view[0], expected, 1e-5);
            }
        }
        // Landing positive punch flinch still stays native.
        const float land_punch[3] = {2.5f, 0.5f, -0.3f};
        memcpy(view, land_punch, sizeof(view));
        ads_apply_view_punch_filter(&air, land_punch, 0.0f, view);
        assert(!memcmp(view, land_punch, sizeof(view)));
        // Continued ground fire cannot renew an airborne burst.
        for (int i = 0; i < 80; ++i) {
            ads_tick(&air, &cfg, (AdsInput){.dt = 0.02f, .holding_ak47 = true, .vm_seq = ADS_VM_FIRE});
            if (i % 5 == 0)
                ads_trigger_recoil(&air);
        }
        near(air.airborne_recoil_timer, 0, 1e-5);
        const float ground[3] = {-2, 0, 0};
        memcpy(view, ground, sizeof(view));
        ads_apply_view_punch_filter(&air, ground, 0, view);
        near(view[0], -0.6f, 1e-5);
    }

    // INI persistence for sprint_anim, crouch_anim, and kill_feedback.
    wchar_t temp[MAX_PATH], path[MAX_PATH];
    assert(GetTempPathW(MAX_PATH, temp) > 0 && GetTempFileNameW(temp, L"loc", 0, path));
    ads_config_sprint_anim_set(WEAPON_FLATLINE, false);
    ads_config_crouch_anim_set(WEAPON_FLATLINE, false);
    ads_config_kill_feedback_set(WEAPON_FLATLINE, false);
    assert(ads_config_save_ini(WEAPON_FLATLINE, &cfg, path));
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    assert(ads_config_sprint_anim_get(WEAPON_FLATLINE) && ads_config_crouch_anim_get(WEAPON_FLATLINE) && ads_config_kill_feedback_get(WEAPON_FLATLINE));
    assert(ads_config_load_ini(WEAPON_FLATLINE, &cfg, path));
    assert(!ads_config_sprint_anim_get(WEAPON_FLATLINE) && !ads_config_crouch_anim_get(WEAPON_FLATLINE) && !ads_config_kill_feedback_get(WEAPON_FLATLINE));
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    assert(DeleteFileW(path));

    // Kill status dedup for Special Infected / Tank / Witch feedback.
    EvoState evo;
    evo_reset_score(&evo);
    EvoRules rules = evo_rules_default();
    rules.max_stage_evo = false;
    bool fresh = false;
    // Tank player_death (SPECIAL) followed by tank_killed (BOSS) -> only first fires feedback.
    evo_record_kill_status(&evo, EVO_KILL_SPECIAL, (EvoVictim){10, 50}, EVO_SOURCE_PLAYER_DEATH, 1000, &rules, false, &fresh);
    assert(fresh);
    evo_record_kill_status(&evo, EVO_KILL_BOSS, (EvoVictim){10, 50}, EVO_SOURCE_BOSS_EVENT, 1050, &rules, false, &fresh);
    assert(!fresh);
    // Common infected_death upgraded to Witch BOSS -> fires once on upgrade.
    evo_record_kill_status(&evo, EVO_KILL_COMMON, (EvoVictim){77, 0}, EVO_SOURCE_INFECTED_DEATH, 2000, &rules, false, &fresh);
    assert(fresh);
    evo_record_kill_status(&evo, EVO_KILL_BOSS, (EvoVictim){77, 0}, EVO_SOURCE_BOSS_EVENT, 2020, &rules, false, &fresh);
    assert(fresh);
    evo_record_kill_status(&evo, EVO_KILL_BOSS, (EvoVictim){77, 0}, EVO_SOURCE_BOSS_EVENT, 2030, &rules, false, &fresh);
    assert(!fresh);
    // Max stage with max_stage_evo=false still reports fresh=true for SI kill feedback.
    evo.score = 5 * rules.tier_pts;
    evo_sync_tier_pts(&evo, rules.tier_pts);
    assert(evo.stage == EVO_MAX_STAGE);
    const EvoTrigger t = evo_record_kill_status(&evo, EVO_KILL_SPECIAL, (EvoVictim){88, 99},
                                                EVO_SOURCE_PLAYER_DEATH, 3000, &rules, false, &fresh);
    assert(t == EVO_TRIGGER_NONE && fresh);
    puts("PASS locomotion (walk bob/sway, 145/132 u/s diagonal sprint hysteresis, ADS zero, INI) & SI/Boss kill feedback dedup");
}

#include "lyt_hud.h"
static void test_lyt(void)
{
    LytHud h = {.slot = {[1]="特感\n10\n 3",[2]="丧尸\n1\n2",[3]="友伤\n0\n0",
                         [4]="名字\nB\n ",[8]=" \n \n玩家",[9]="玩家  ︻╦╦═─  Hunter"}};
    LytTrack t = {0};
    assert(lyt_rank(&h, "玩家")==3 && lyt_rank(&h,"玩")==-1);
    strcpy(h.slot[4], "名字\n玩家\n ");
    assert(lyt_rank(&h,"玩家")==-1);
    strcpy(h.slot[4], "名字\nB\n ");
    assert(lyt_special("玩家  →‖ →⊙ ︻╦╦═─  Charger","玩家"));
    assert(!lyt_special("玩家  ⌐╤═─  Charger","玩家"));
    assert(lyt_special_for("玩家  ⌐╤═─  Smoker","玩家",true)==1);
    assert(lyt_special_for("玩家  →‖ →⊙ ⌐╤═─  Charger","玩家",true)==6);
    assert(!lyt_special_for("玩家  ︻╦╦═─  Charger","玩家",true));
    assert(!lyt_special_for("玩家  ⌐╤═─  Tank","玩家",true));
    {
        LytHud rh = {.slot = {[1]="特感\n10\n 3",[2]="丧尸\n1\n2",[3]="友伤\n0\n0",
                              [4]="名字\nB\n ",[8]=" \n \n玩家"}};
        LytTrack rt = {0};
        assert(!lyt_sample_for(&rt,&rh,"玩家",3,500,true));
        rt.shot = 600;
        strcpy(rh.slot[9],"玩家  ⌐╤═─  Hunter");
        strcpy(rh.slot[10],"玩家  →⊙ ⌐╤═─  Smoker");
        assert(!lyt_sample_for(&rt,&rh,"玩家",3,700,true) && rt.pending==2 && rt.fresh_count==2);
        assert(lyt_sample_for(&rt,&rh,"玩家",5,1500,true)==2);
        /* Switching weapon mode resets LYT track so rifle feed cannot cross-credit R-99. */
        strcpy(rh.slot[11],"玩家  ︻╦╦═─  Jockey");
        assert(!lyt_sample_for(&rt,&rh,"玩家",6,1600,false) && !rt.r99 && !rt.pending);
    }
    assert(!lyt_special("玩家  ︻╦╦═─  Tank","玩家"));
    assert(!lyt_special("玩家  ︻╦╦═─  Witch","玩家"));
    assert(!lyt_special("玩家  ︻╦╦═─  Infected","玩家"));
    assert(!lyt_special("玩家B  ︻╦╦═─  Charger","玩家"));
    assert(!lyt_sample(&t,&h,"玩家",3,500));
    t.shot=600;
    assert(!lyt_sample(&t,&h,"玩家",3,650));
    strcpy(h.slot[10],h.slot[9]);
    strcpy(h.slot[11],"玩家  ︻╦╦═─  Smoker");
    assert(!lyt_sample(&t,&h,"玩家",3,700));
    assert(lyt_sample(&t,&h,"玩家",5,1500)==2);
    assert(!lyt_sample(&t,&h,"玩家",5,1700));
    memmove(h.slot[9],h.slot[10],2*128);
    h.slot[11][0]=0;
    t.shot=1800;
    assert(!lyt_sample(&t,&h,"玩家",6,1810));
    assert(!lyt_sample(&t,&h,"玩家",6,2300));
    assert(!lyt_sample(&t,&h,"玩家",0,2400));
    strcpy(h.slot[11],h.slot[9]);
    assert(!lyt_sample(&t,&h,"玩家",1,2550));
    assert(!lyt_sample(&t,&h,"玩家",1,3050));
    assert(!lyt_sample(&t,&h,"玩家",-1,3200));
    assert(!lyt_sample(&t,&h,"玩家",4,3600));
    t.shot = 3700;
    assert(!lyt_sample(&t,&h,"玩家",5,3800));
    strcpy(h.slot[12],"玩家  ︻╦╦═─  Charger");
    assert(!lyt_sample(&t,&h,"玩家",5,3860));
    assert(lyt_sample(&t,&h,"玩家",5,4300)==1);
    assert(!lyt_sample(&t,&h,"玩家",6,4800));
    t.shot = 4860;
    strcpy(h.slot[13],"玩家  ︻╦╦═─  Hunter");
    assert(!lyt_sample(&t,&h,"玩家",6,4890));
    assert(!lyt_sample(&t,&h,"玩家",6,5400));
    // A feed match must be observable before the scoreboard moves.
    LytTrack w = {0};
    LytSounds snd = {0};
    LytHud feed = {0};
    assert(!lyt_sample(&w,&feed,"Me",0,1000));
    w.shot=1010;
    strcpy(feed.slot[9],"Me  ︻╦╦═─  Hunter");
    strcpy(feed.slot[10],"Me  ︻╦╦═─  Jockey");
    assert(!lyt_sample(&w,&feed,"Me",0,1020));
    assert(w.fresh_count==2 && w.fresh[0]==3 && w.fresh[1]==5);
    lyt_remember_sound(&snd,w.fresh[0],1020);
    assert(!lyt_sound_mask(&w,0,1)); // second sound failed to enqueue
    assert(!lyt_sample(&w,&feed,"Me",0,1040) && !w.fresh_count);
    assert(!lyt_consume_sound(&snd,5,1050));
    assert(lyt_consume_sound(&snd,3,1050));
    assert(!lyt_consume_sound(&snd,3,1050));
    assert(lyt_sample(&w,&feed,"Me",1,1400)==1 && !w.fresh_count);
    assert(lyt_sound_mask(&w,1,0)==1);
    assert(lyt_sample(&w,&feed,"Me",2,1450)==1 && !w.fresh_count);
    assert(!lyt_sound_mask(&w,1,0));
    lyt_remember_sound(&snd,3,1500);
    assert(!lyt_consume_sound(&snd,3,1851));
    w.shot=1900;
    strcpy(feed.slot[11],"Me  ︻╦╦═─  Tank");
    strcpy(feed.slot[12],"Other  ︻╦╦═─  Hunter");
    assert(!lyt_sample(&w,&feed,"Me",2,1920) && !w.fresh_count);
    strcpy(feed.slot[13],"Me  ︻╦╦═─  Smoker");
    assert(!lyt_sample(&w,&feed,"Me",2,1940) && w.fresh_count==1);
    assert(!lyt_sound_mask(&w,0,1));
    assert(!lyt_sample(&w,&feed,"Me",2,3000));
    assert(!lyt_sample(&w,&feed,"Me",2,3800));
    assert(!w.pending && !w.played_mask && !w.fresh_count);
    EvoWaiting q={0};
    EvoState state={0};
    EvoUnverified ready;
    assert(evo_wait_special(&q,&state,(EvoVictim){5,5},100,true));
    assert(!evo_due_special(&q,299,&ready));
    assert(evo_due_special(&q,300,&ready) && ready.feedback_sent);
    LytTrack burst={0};
    LytHud rows={0};
    assert(!lyt_sample(&burst,&rows,"Me",0,100));
    burst.shot=110;
    strcpy(rows.slot[9],"Me  ︻╦╦═─  Hunter");
    assert(!lyt_sample(&burst,&rows,"Me",1,120));
    assert(!lyt_sound_mask(&burst,0,1));
    strcpy(rows.slot[10],"Me  ︻╦╦═─  Smoker");
    assert(!lyt_sample(&burst,&rows,"Me",2,200));
    assert(!lyt_sound_mask(&burst,0,0));
    assert(!lyt_sample(&burst,&rows,"Me",2,269));
    assert(lyt_sample(&burst,&rows,"Me",2,270)==1);
    assert(lyt_sound_mask(&burst,1,0)==1 && burst.settled[0].feed==120 && burst.settled[0].rank==120);
    assert(!lyt_sample(&burst,&rows,"Me",2,349));
    assert(lyt_sample(&burst,&rows,"Me",2,350)==1);
    assert(!lyt_sound_mask(&burst,1,0) && burst.settled[0].feed==200 && burst.settled[0].rank==200);
    assert(!lyt_sample(&burst,&rows,"Me",2,370));
    puts("PASS LYT per-row 149/150 ms, 199/200 ms identity, staggered rank and audio FIFO");
    puts("PASS LYT early feedback, partial confirmation, timeout and native handoff");
    puts("PASS LYT rank split, duplicate name, repeated kills, feed roll, stale and reset");
}

static void test_boss_precedence(void)
{
    EvoState state = {0};
    EvoRules rules = evo_rules_default();
    rules.tier_pts = 30;
    rules.special_pts = 5;
    EvoVictim both = {98, 73}, entity = {98, 0};
    EvoUnverified out;
    for (unsigned pass = 0; pass < 2; ++pass) {
        EvoWaiting queue = {0};
        evo_reset_score(&state);
        rules.boss_pts = pass ? 1 : 0;
        evo_add_points_ex(&state,28,&rules);
        assert(evo_wait_special(&queue,&state,both,100,false));
        assert(!evo_due_special(&queue,299,&out));
        assert(evo_take_candidate(&queue,entity,600,NULL));
        assert(!evo_due_special(&queue,601,&out));
        bool fresh;
        EvoTrigger result = evo_record_kill_status(&state,EVO_KILL_BOSS,entity,EVO_SOURCE_BOSS_EVENT,600,&rules,false,&fresh);
        assert(fresh && result == (pass ? EVO_TRIGGER_NONE : EVO_TRIGGER_LEVELUP));
        assert(!evo_wait_special(&queue,&state,both,620,false));
        evo_record_kill_status(&state,EVO_KILL_BOSS,both,EVO_SOURCE_PLAYER_DEATH,650,&rules,false,&fresh);
        assert(!fresh && state.score == (pass ? 29u : 30u));
    }
    for(unsigned boss=0;boss<2;boss++) {
        evo_reset_score(&state);
        rules.boss_pts=boss;
        evo_add_points_ex(&state,28,&rules);
        bool fresh=false;
        evo_record_kill_status(&state,EVO_KILL_SPECIAL,both,EVO_SOURCE_PLAYER_DEATH,100,&rules,false,&fresh);
        assert(fresh && state.score==28+rules.special_pts);
        evo_record_kill_status(&state,EVO_KILL_SPECIAL,both,EVO_SOURCE_PLAYER_DEATH,101,&rules,false,&fresh);
        assert(!fresh && state.score==28+rules.special_pts);
        evo_record_kill_status(&state,EVO_KILL_BOSS,entity,EVO_SOURCE_BOSS_EVENT,600,&rules,false,&fresh);
        assert(!fresh && state.score==(boss?29u:30u) && state.stage==(boss?0u:1u));
    }
    puts("PASS native immediate special, duplicate suppressed and late boss correction");
    puts("PASS Boss arbitration: 28/30 direct -> 30, one-point boss -> 29, feedback once");
}

#include "pbr_d3d9.h"
static void test_shells(void)
{
    ShellEjectPool p={0};
    float m[3][4]={{0.342038450f,0.000027030f,-0.939685940f,19.819789000f},
        {-0.817963660f,0.492239000f,-0.297718320f,-4.445323000f},
        {0.462542030f,0.870460090f,0.168386770f,-3.920959000f}};
    ShellEjectInstance a,b;
    shell_eject_request(&p,100000);
    assert(!p.items[0].life);
    shell_eject_spawn(&p,m,101000);
    ShellEject *s=p.items;
    assert(s->life>=.55f && s->life<=.70f);
    ShellEjectPool moving={.player={21,-40,87}};
    shell_eject_request(&moving,100000);shell_eject_spawn(&moving,m,101000);
    for(int i=0;i<3;i++) near(moving.items[0].velocity[i]-s->velocity[i],moving.player[i],.00002);
    float hold[3][4]={{0.337418068f,0.007288233f,-0.941326668f,23.424508936f},
        {-0.014182491f,0.999895779f,0.002657990f,-0.382991351f},
        {0.941247941f,0.012453510f,0.337486266f,-4.797728328f}};
    for(int pose=0;pose<2;pose++) {
        ShellEjectPool shots={0};
        float up=0;
        for(int j=0;j<2048;j++) {
            ShellEject *shot=shots.items+shots.next;
            shell_eject_request(&shots,1000);shell_eject_spawn(&shots,pose?hold:m,1000);
            assert(shot->velocity[0]>36 && -shot->velocity[1]>6);
            assert(shot->origin[1]<0 && (!pose || shot->velocity[2]>57));
            up+=shot->velocity[2];
        }
        assert(up>2048*10);
    }
    assert(shell_eject_sample(s,101000,&a)&&shell_eject_sample(s,201000,&b));
    for(int i=0;i<3;i++) near(a.mat[i][3],((double[]){21.144689,-3.803923,-3.798359})[i]+.25*s->basis[i][0],.00001);
    double travel=(1-exp(-.03))/.3;
    near(b.mat[2][3],a.mat[2][3]+travel*s->velocity[2]-400*(.1-travel)/.3,.0001);
    assert(fabs(a.mat[0][2]-b.mat[0][2])>.001);
    for(int i=0;i<3;i++) for(int j=0;j<3;j++) {
        float dot=0;
        for(int k=0;k<3;k++) dot+=b.mat[i][k]*b.mat[j][k];
        near(dot,i==j,.00005);
    }
    ShellEject still=*s;
    memset(still.omega,0,sizeof(still.omega));
    assert(shell_eject_sample(&still,201000,&b));
    near(b.mat[0][2],a.mat[0][2],.00001);
    still.life=.6f;
    assert(shell_eject_sample(&still,656000,&b));
    near(b.mat[0][2],.5*a.mat[0][2],.0001);
    assert(shell_eject_sample(&still,700000,&a)&&!shell_eject_sample(&still,701000,&a));
    for(unsigned i=1;i<=24;i++){shell_eject_request(&p,101000+i*1000);shell_eject_spawn(&p,m,101000+i*1000);}
    for(int k=0;k<3;k++) {
        unsigned signs=0;
        for(int i=0;i<SHELL_EJECT_MAX;i++) {
            float spin=p.items[i].omega[k];
            assert(fabsf(spin)>4 && fabsf(spin)<15);
            signs|=spin<0?1u:2u;
        }
        assert(signs==3u);
    }
    assert(p.next==1 && p.items[0].born==125000);
    p=(ShellEjectPool){0};
    assert(!shell_eject_sample(p.items,126000,&a)&&!p.pending);
    shell_eject_request(&p,130000);shell_eject_spawn(&p,m,300000);
    assert(!p.pending&&!p.next);
    puts("PASS shell trajectory, spin, overflow, expiry and reset");
}

static void test_vent_retract(void)
{
    for (unsigned stage=1;stage<=3;stage++) {
        EvoState s={.stage=stage}, dest={0};
        float before[EVO_VENT_COUNT];
        evo_tick(&s,.37f);
        memcpy(before,s.vent_poses,sizeof(before));
        evo_reset_score(&s);
        evo_tick(&s,0);
        evo_retract_vents(&s,before);
        evo_tick(&s,0);
        assert(!memcmp(before,s.vent_poses,sizeof(before)) && s.stage==0 && !s.fx_active);
        evo_tick(&s,.125f);
        evo_tick(&dest,.125f);
        float delta=0;
        for(unsigned i=0;i<EVO_VENT_COUNT;i++){
            near(s.vent_poses[i],.5f*(before[i]+dest.vent_poses[i]),1e-6);
            delta+=fabsf(s.vent_poses[i]-before[i]);
        }
        assert(delta>0);
        evo_tick(&s,.125f);
        evo_tick(&dest,.125f);
        assert(!memcmp(dest.vent_poses,s.vent_poses,sizeof(before)) && s.retract_left==0);
        evo_retract_vents(&s,before);
        s.score=EVO_POINTS_PER_TIER;
        evo_sync_tier_pts(&s,EVO_POINTS_PER_TIER);
        assert(s.stage==1 && s.retract_left==0);
        evo_retract_vents(&s,before);
        evo_reset_score(&s);
        assert(!s.retract_left);
    }
    puts("PASS Flatline 14 vents stages 1/2/3 to 0 start, midpoint, finish and cancellation");
}

int main(void)
{
    test_vent_retract();
    test_shells();
    test_boss_precedence();
    test_lyt();
    test_evo_sound_bag();
    test_scoring();
    test_vent_curves();
    test_evo_curves();
    test_flow_curves();
    test_optics();
    test_ads_stabilization();
    test_ads_transitions();
    test_ads_bone_lock();
    test_ads_arms_sync();
    test_laser_filter();
    test_optic_recoil();
    test_render_attachments();
    test_ads_recoil();
    test_jolt_springs();
    test_hipfire_pose_and_fire_variants();
    test_ads_engine_aim();
    test_ads_aim_boundaries();
    test_ads_shove_and_exit_recovery();
    test_ini();
    test_locomotion_and_kill_status();
    puts("EVO/ADS PASS (21/21 groups)");
    return 0;
}
