#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ads_state.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void check_ini(AdsConfig *cfg)
{
    wchar_t path[MAX_PATH];
    assert(GetTempFileNameW(L".", L"r99", 0, path));
    ads_config_defaults(WEAPON_R99, cfg);
    assert(cfg->optic == 1 && cfg->skin_variant == 0 && cfg->ads_vk == 6 && cfg->optic_vk == 5);
    assert(!cfg->ads_toggle && cfg->fov_zoom && cfg->tactical_reload);
    assert(ads_config_sprint_anim_get(WEAPON_R99) && ads_config_crouch_anim_get(WEAPON_R99));
    assert(ads_config_indep_gunfire_get(WEAPON_R99) && ads_config_low_ammo_cue_get(WEAPON_R99));
    assert(ads_config_vfx_bright_pct_get(WEAPON_R99)==100 && ads_config_dark_bright_pct_get(WEAPON_R99)==100);
    ads_config_vfx_bright_pct_set(WEAPON_R99, 120);
    ChapterOptions *opt=ads_chapter_options(WEAPON_R99);
    assert(!opt->random_skin && !opt->skins_used && !ads_r99_rotate_skin(WEAPON_R99, cfg,2));
    opt->random_skin=true;
    assert(!ads_r99_rotate_skin(WEAPON_R99, cfg,1) && cfg->skin_variant==0);
    assert(ads_r99_rotate_skin(WEAPON_R99, cfg,2) && cfg->skin_variant==1 && opt->skins_used==2);
    cfg->metal_pct = 80;
    cfg->gloss_pct = 110;
    ads_config_evo_pts_set(WEAPON_R99, ADS_EVO_TIER, 50);
    ads_config_dark_bright_pct_set(WEAPON_R99, 120);
    ads_config_sprint_anim_set(WEAPON_R99, false);
    ads_config_low_ammo_cue_set(WEAPON_R99, false);
    ads_config_gunfire_preset_set(WEAPON_R99, 2);
    ads_config_gunfire_vol_pct_set(WEAPON_R99, 120);
    assert(ads_config_save_ini(WEAPON_R99, cfg, path));
    char buf[1024] = {0};
    FILE *fp = _wfopen(path, L"rb");
    assert(fp && fread(buf, 1, sizeof(buf) - 1, fp) > 0 && fclose(fp) == 0);
    assert(strstr(buf, "[kanouaya_r99]") && strstr(buf, "indep_gunfire=1") && strstr(buf, "low_ammo_cue=0"));
    ads_config_defaults(WEAPON_R99, cfg);
    assert(ads_config_load_ini(WEAPON_R99, cfg, path));
    assert(opt->random_skin && opt->skins_used==2 && cfg->skin_variant==1);
    assert(!ads_chapter_options(WEAPON_FLATLINE)->random_skin && !ads_chapter_options(WEAPON_FLATLINE)->skins_used);
    assert(!ads_r99_rotate_skin(WEAPON_FLATLINE, cfg,4));
    assert(ads_r99_rotate_skin(WEAPON_R99, cfg,2) && cfg->skin_variant==0 && opt->skins_used==3);
    assert(ads_r99_rotate_skin(WEAPON_R99, cfg,2) && cfg->skin_variant==1 && opt->skins_used==2);
    puts("PASS R99 V1 restriction, isolated shuffle bag and INI roundtrip");
    assert(ads_config_vfx_bright_pct_get(WEAPON_R99)==120);
    assert(cfg->optic == 1 && cfg->skin_variant == 1 && cfg->metal_pct == 80 && cfg->gloss_pct == 110);
    assert(!ads_config_sprint_anim_get(WEAPON_R99) && !ads_config_low_ammo_cue_get(WEAPON_R99) && ads_config_dark_bright_pct_get(WEAPON_R99) == 120);
    assert(ads_config_gunfire_preset_get(WEAPON_R99) == 2 && ads_config_gunfire_vol_pct_get(WEAPON_R99) == 120);
    assert(ads_config_evo_pts_get(WEAPON_R99, ADS_EVO_TIER) == 50);
    assert(ads_config_threat_mode_get(WEAPON_R99) == R99_THREAT_ALL);
    cfg->optic = 2;
    ads_config_threat_mode_set(WEAPON_R99, R99_THREAT_SPECIAL);
    assert(ads_config_save_ini(WEAPON_R99, cfg, path));
    ads_config_defaults(WEAPON_R99, cfg);
    assert(ads_config_load_ini(WEAPON_R99, cfg, path) && cfg->optic == 2 && ads_config_threat_mode_get(WEAPON_R99) == R99_THREAT_SPECIAL);
    cfg->optic = 3;
    assert(!ads_config_save_ini(WEAPON_R99, cfg, path));
    fp = _wfopen(path, L"wb");
    assert(fp && fprintf(fp, "optic=3\nskin_variant=3\nindep_gunfire=0\nlow_ammo_cue=0\nmetal_pct=90\nthreat_highlight_mode=0\n") > 0);
    assert(fclose(fp) == 0 && ads_config_load_ini(WEAPON_R99, cfg, path));
    assert(cfg->optic == 1 && cfg->skin_variant == 0 && ads_config_indep_gunfire_get(WEAPON_R99) && ads_config_low_ammo_cue_get(WEAPON_R99) && cfg->metal_pct == 90 && ads_config_threat_mode_get(WEAPON_R99) == R99_THREAT_OFF);
    assert(ads_config_vfx_bright_pct_get(WEAPON_R99)==100);
    assert(DeleteFileW(path));
}

static void check_lock(const AdsState *s, int optic)
{
    const float x = optic ? 16.0f : 14.2f;
    const float y = optic == 2 ? 6.340318f : optic ? 6.04738051f : 6.04f;
    const float z = optic == 2 ? 6.953470f : optic ? 6.95f : 1.45f;
    assert(fabsf(s->cur_target_fwd_x - x) < 1e-5f);
    assert(fabsf(s->cur_anchor_local[1] - y) < 1e-5f && fabsf(s->cur_anchor_local[2] - z) < 1e-5f);
    const float view[16] = {0,-1,0,0, 0,0,1,0, -1,0,0,0, 0,0,0,1};
    const float bone[1][3][4] = {{{0,0,1,18.85338f}, {.9981414f,-.0609398f,0,-3.41024f},
                                  {.0609398f,.9981414f,0,-7.36078f}}};
    float corr[3][4], final[1][3][4];
    assert(ads_compute_bone_lock(view, bone[0], s->cur_anchor_local, s->cur_target_fwd_x, 0, 0, 1, corr));
    ads_apply_bone_lock(corr, bone, final, 1);
    for (int i = 0; i < 3; ++i) {
        float *r = final[0][i];
        assert(fabsf(r[1] * y + r[2] * z + r[3] - (i ? 0 : x)) < 1e-4f);
    }
}

int main(void)
{
    AdsConfig flat, r99;
    ads_config_defaults(WEAPON_FLATLINE, &flat);
    assert(ads_config_vfx_bright_pct_get(WEAPON_FLATLINE)==100);
    flat.optic = 2;
    ads_config_dark_bright_pct_set(WEAPON_FLATLINE, 70);
    assert(ads_config_vfx_bright_pct_get(WEAPON_R99)==100);
    check_ini(&r99);
    AdsState state;
    ads_reset(&state, &r99);
    check_lock(&state, 1);
    AdsInput in = {.dt = .05f, .holding_ak47 = true, .ads_key_down = true, .vm_seq = R99_SEQ_IDLE};
    // R-99 starts on optic 1 (1x HCOG) -> cycles 2 (1x Digital Threat) -> 0 (iron) -> 1 (1x HCOG).
    static const int cycle[3] = {2, 0, 1};
    for (int k = 0; k < 3; ++k) {
        const int optic = cycle[k];
        in.optic_key_down = true;
        assert(ads_tick(&state, &r99, in).optic_switched && r99.optic == optic);
        assert(!ads_tick(&state, &r99, in).optic_switched);
        in.optic_key_down = false;
        in.vm_seq = R99_SEQ_ADS_FIRE_VAR1_LAYER;
        for (int n = 0; n < 24; ++n) ads_tick(&state, &r99, in);
        assert(state.aiming && state.eased == 1 && ads_compute_fov(90, state.cur_fov_scale, 1, true) < 90);
        check_lock(&state, optic);
    }
    in.vm_seq = R99_SEQ_MELEE_LAYER;
    assert(ads_tick(&state, &r99, in).ads_exited && state.eased == 0);
    assert(r99_overlay_sequence(R99_SEQ_RELOAD, true, false) == R99_SEQ_RELOAD_TAC);
    assert(r99_overlay_sequence(R99_SEQ_RELOAD_LAYER, true, false) == R99_SEQ_RELOAD_TAC_LAYER);
    assert(r99_overlay_sequence(R99_SEQ_FIRE_VAR1_LAYER, false, true) == R99_SEQ_ADS_FIRE_VAR1_LAYER);
    assert(r99_overlay_sequence(R99_SEQ_ADS_FIRE, false, false) == R99_SEQ_FIRE);
    assert(r99_overlay_sequence(R99_SEQ_ITEM_LOOP, false, true) == R99_SEQ_ITEM_LOOP);
    AdsLocoState loco = {0};
    AdsLocoInput move = {.weapon=WEAPON_R99,.dt=.05f, .on_ground=true, .sprint_enabled=true, .crouch_enabled=true,
                         .speed_xy=220, .vel_fwd=220};
    for (int i=0;i<24;i++) ads_loco_tick(&loco, move);
    float origin[3] = {0}, pos[3], ang[3];
    ads_apply_locomotion(&loco, origin, origin, 0, pos, ang);
    assert(loco.r99 && loco.sprint_latched && fabsf(ang[2]) > 20);
    move.ducking = true;
    for (int i=0;i<24;i++) ads_loco_tick(&loco, move);
    ads_apply_locomotion(&loco, origin, origin, 0, pos, ang);
    // R-99 authentic crouch cant is ~-48.5 deg (distinct from Flatline's -59.8 deg).
    assert(!loco.sprint_latched && loco.crouch_blend > .99f && fabsf(ang[2]) > 44.0f && fabsf(ang[2]) < 53.0f);
    ads_config_dark_bright_pct_set(WEAPON_R99, 120);
    assert(ads_config_vfx_bright_pct_get(WEAPON_FLATLINE)==100);
    ads_reset(&state, &flat);
    assert(state.cur_target_fwd_x == ads_sight_calibs[2].target_fwd_x);
    assert(ads_config_indep_gunfire_get(WEAPON_FLATLINE) && ads_config_dark_bright_pct_get(WEAPON_FLATLINE) == 70);
    assert(ads_config_dark_bright_pct_get(WEAPON_R99) == 120);
    puts("PASS R99 INI, isolated settings, both ADS locks, FOV, overlay remap, shove and locomotion");
    return 0;
}
