static const char *__cdecl hud_action(void *data);
static const char *make_menu(WeaponId weapon, HudMenu page, bool refresh, const char *notice)
{
    if (page == MENU_ROOT) weapon = WEAPON_NONE;
    MenuView view = {.weapon=weapon, .state=&runtime.weapons[weapon],
                     .callback=(uintptr_t)hud_action, .title=title};
    if (page == MENU_ROOT) {
        for (unsigned i=1; i<WEAPON_COUNT; ++i) view.mounted[i]=mounted_view((WeaponId)i);
    } else if (weapon == WEAPON_R99) {
        view.skin=r99_current_skin();
        view.count=r99_skin_count();
    } else {
        const PBRD3D9Stats renderer = pbr_d3d9_get_stats();
        view.single_skin=renderer.pack_loaded && renderer.skin_count == 1;
    }
    return menu_format(&view,page,refresh,notice);
}

static const char *slot_action(WeaponId weapon, uintptr_t action);
static const char *dispatch_menu(uintptr_t value)
{
    const WeaponId weapon = value & R99_MENU_FLAG ? WEAPON_R99 : WEAPON_FLATLINE;
    const uintptr_t action = value & ~((uintptr_t)R99_MENU_FLAG);
    return (action == MENU_ROOT || mounted_view(weapon))
        ? slot_action(weapon,action) : make_menu(weapon, MENU_ROOT,true,NULL);
}

static const char *__cdecl hud_action(void *data)
{
    uintptr_t value = (uintptr_t)data;
    lock_plugin();
    try_init_runtime(false);
    const char *menu = dispatch_menu(value);
    unlock_plugin();
    return menu;
}

static const char *slot_action(WeaponId weapon, uintptr_t action)
{
    const bool r99 = weapon == WEAPON_R99;
    AdsConfig *cfg = &runtime.weapons[weapon].config;
    bool config_changed = false;
    const char *notice = NULL;
    char recolor_notice[64];
    HudMenu page = MENU_ROOT;
    plugin.hud_block_until = GetTickCount64() + 250;
    if (action > MENU_ROOT && action <= MENU_PAGE_LAST) {
        // Replace the current page: Left4Neko would otherwise pop a stale snapshot.
        const char *menu = make_menu(weapon, (HudMenu)action, true, NULL);
        return menu;
    }

    switch (action) {
    case R99_OPTIC_SWITCH:
        if (!r99) return NULL;
        cfg->optic = (cfg->optic + 1) % ADS_OPTIC_COUNT;
        if (cfg->optic == 2 && !r99_pbr_has_cro()) {
            cfg->optic = 0;
            notice = "请更新 R-99 材质包至 V3";
        }
        if (runtime.active == WEAPON_R99) play_optic_sound(cfg->optic);
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case R99_THREAT_MODE_SWITCH:
        if (!r99) return NULL;
        ads_config_threat_mode_set(weapon, (ads_config_threat_mode_get(weapon) + 1) % R99_THREAT_MODES);
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case HUD_ADS_MODE:
        cfg->ads_toggle = !cfg->ads_toggle;
        if (runtime.active == weapon) plugin.ads.toggle_latched = false;
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case HUD_FOV:
        cfg->fov_zoom = !cfg->fov_zoom;
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case HUD_ADD_SCORE: {
        const GameContext game = game_context();
        EvoState *target_evo = &runtime.weapons[weapon].evo;
        const uint64_t before = target_evo->score;
        const EvoRules rules = weapon_rules(weapon);
        if (target_evo->stage >= EVO_MAX_STAGE && !rules.max_stage_evo)
            notice = "已满阶段";
        const EvoTrigger trigger = evo_complete_next_tier(target_evo, &rules);
        if (r99) {
            r99_queue_stage_fx(game, trigger);
            TRACE_LOG("R99 HUD simulate delta=%" PRIu64 " score=%" PRIu64 " stage=%u action=%s",
                      target_evo->score - before, target_evo->score, target_evo->stage, trigger_name(trigger));
        } else {
            queue_stage_fx(game, trigger);
            log_score("HUD simulate", before, trigger);
        }
        page = MENU_EVO;
        break;
    }
    case HUD_RESET_SCORE:
        flatline_audio_stop_evo();
        discard_vfx(true);
        if (r99) {
            evo_reset_score(&runtime.weapons[WEAPON_R99].evo);
            r99_sync_start_stage(true);
            r99_reset_evo_sound_bags();
            r99_reset_evo_queue();
            log_line("R99 HUD score reset level=%s", runtime.weapons[WEAPON_R99].evo.level_name);
        } else {
            memset(&lyt.track, 0, sizeof(lyt.track));
            lyt.sounds = (LytSounds){0};
            memset(lyt.settled_feed,0,sizeof(lyt.settled_feed));
            flatline_hud_stage(true);
            reset_evo_sound_bags();
            reset_evo_queue();
            plugin.shell_model = NULL;
    reset_r99_lens_alpha(false);
    reset_flatline_lens_alpha(false);
            log_line("HUD score reset level=%s", runtime.weapons[WEAPON_FLATLINE].evo.level_name);
        }
        page = MENU_EVO;
        break;
    case HUD_ONE_KILL_EVO:
        cfg->one_kill_evo = !cfg->one_kill_evo;
        config_changed = true;
        log_line("%sHUD one_kill_evo=%d", r99 ? "R99 " : "", cfg->one_kill_evo);
        page = MENU_EVO;
        break;
    case HUD_START_MAX:
        ads_chapter_options(weapon)->start_max = !ads_chapter_options(weapon)->start_max;
        discard_vfx(true);
        flatline_audio_stop_evo();
        if (r99) {
            r99_evo_rt.pending_count = 0;
            r99_evo_rt.deferred_trigger = EVO_TRIGGER_NONE;
            runtime.weapons[WEAPON_R99].evo.fx_active = false;
            r99_sync_start_stage(true);
        } else {
            plugin.pending_count = 0;
            evo_rt.evo_deferred_trigger = EVO_TRIGGER_NONE;
            runtime.weapons[WEAPON_FLATLINE].evo.fx_active = false;
            flatline_hud_stage(false);
        }
        config_changed = true;
        page = MENU_EVO;
        break;
    case HUD_RANDOM_SKIN: {
        ChapterOptions *opt = ads_chapter_options(weapon);
        const PBRD3D9Stats renderer = pbr_d3d9_get_stats();
        if (r99 && r99_skin_count()<2) {
            notice = "请更新 R-99 材质包至 V2";
        } else if (!r99 && !opt->random_skin && renderer.pack_loaded && renderer.skin_count == 1) {
            notice = "当前材质包仅支持最高段位，请更新材质包";
        } else {
            opt->random_skin = !opt->random_skin;
            opt->skins_used = 0;
            if (opt->random_skin && in_game() && !chapter_pending) {
                if (r99 && runtime.weapons[WEAPON_R99].evo.level_name[0])
                    ads_r99_rotate_skin(weapon, cfg,r99_skin_count());
                else if (!r99 && runtime.weapons[WEAPON_FLATLINE].evo.level_name[0])
                    rotate_skin();
            }
            config_changed = true;
        }
        page = MENU_APPEARANCE;
        break;
    }
    case HUD_MAX_STAGE_EVO:
        ads_config_evo_max_stage_fx_set(weapon, !ads_config_evo_max_stage_fx_get(weapon));
        config_changed = true;
        page = MENU_EVO;
        break;
    case HUD_LOW_AMMO_CUE:
        ads_config_low_ammo_cue_set(weapon, !ads_config_low_ammo_cue_get(weapon));
        config_changed = true;
        log_line("HUD low_ammo_cue=%d", ads_config_low_ammo_cue_get(weapon));
        page = MENU_MISC;
        break;
    case HUD_SPRINT_ANIM:
        ads_config_sprint_anim_set(weapon, !ads_config_sprint_anim_get(weapon));
        config_changed = true;
        log_line("HUD sprint_anim=%d", ads_config_sprint_anim_get(weapon));
        page = MENU_MISC;
        break;
    case HUD_CROUCH_ANIM:
        ads_config_crouch_anim_set(weapon, !ads_config_crouch_anim_get(weapon));
        config_changed = true;
        log_line("HUD crouch_anim=%d", ads_config_crouch_anim_get(weapon));
        page = MENU_MISC;
        break;
    case HUD_KILL_FEEDBACK:
        ads_config_kill_feedback_set(weapon, !ads_config_kill_feedback_get(weapon));
        config_changed = true;
        log_line("HUD kill_feedback=%d", ads_config_kill_feedback_get(weapon));
        page = MENU_MISC;
        break;
    case HUD_TACTICAL_RELOAD:
        cfg->tactical_reload = !cfg->tactical_reload;
        config_changed = true;
        log_line("HUD tactical_reload=%d", cfg->tactical_reload);
        page = MENU_MISC;
        break;
    default:
        if (action >= HUD_SKIN_CURRENT && action <= HUD_SKIN_HEAT_WAVE) {
            int selected = action - HUD_SKIN_CURRENT;
            const PBRD3D9Stats renderer = pbr_d3d9_get_stats();
            if (r99) {
                if (selected > 1) return NULL;
                if (selected && r99_skin_count()<2) {
                    notice = "请更新 R-99 材质包至 V2";
                } else {
                    ChapterOptions *opt=ads_chapter_options(weapon);
                    config_changed=cfg->skin_variant!=selected || opt->random_skin;
                    opt->random_skin=false;
                    opt->skins_used=0;
                    cfg->skin_variant=selected;
                    snprintf(recolor_notice,sizeof(recolor_notice),"当前：%s",r99_skins[selected]);
                    notice=recolor_notice;
                }
            } else if (selected && renderer.pack_loaded && renderer.skin_count == 1) {
                notice = "当前材质包仅支持最高段位，请更新材质包";
            } else {
                config_changed = cfg->skin_variant != selected || ads_chapter_options(weapon)->random_skin;
                ads_chapter_options(weapon)->random_skin = false;
                ads_chapter_options(weapon)->skins_used = 0;
                cfg->skin_variant = selected;
                atomic_store_explicit(&world_skin, (unsigned)selected, memory_order_relaxed);
                snprintf(recolor_notice, sizeof(recolor_notice), "当前：%s", skin_labels[selected]);
                notice = recolor_notice;
            }
            page = MENU_RECOLOR;
        } else if (action >= HUD_METAL_BASE && action < HUD_ADS_KEY_BASE) {
            const unsigned offset = (unsigned)action - HUD_METAL_BASE;
            const int pct = ADS_APPEARANCE_MIN_PCT + (int)(offset % HUD_APPEARANCE_PRESET_COUNT) * ADS_APPEARANCE_STEP_PCT;
            switch (offset / HUD_APPEARANCE_PRESET_COUNT) {
            case 0: cfg->metal_pct = pct; break;
            case 1: cfg->gloss_pct = pct; break;
            case 2: ads_config_dark_bright_pct_set(weapon, pct); break;
            case 3: ads_config_vfx_bright_pct_set(weapon, pct); break;
            }
            page = MENU_APPEARANCE;
            config_changed = true;
        } else if (action >= HUD_POINTS_BASE && action < HUD_ACTION_COUNT) {
            const unsigned offset = (unsigned)action - HUD_POINTS_BASE;
            const unsigned field = offset / HUD_POINT_SLOTS;
            const unsigned slot = offset % HUD_POINT_SLOTS;
            const unsigned current = ads_config_evo_pts_get(weapon, field);
            unsigned value;
            if (slot < ADS_EVO_OPTIONS) {
                value = ads_evo_options[field][slot];
            } else {
                const AdsPointRange *range = &ads_point_ranges[field];
                const int delta = point_delta(field, slot - ADS_EVO_OPTIONS);
                if (!delta) {
                    return NULL;
                }
                int next = (int)current + delta;
                // Only the explicit preset enters instant mode. Minus cannot leave it.
                if (current == ADS_EVO_BOSS_INSTANT && delta < 0)
                    next = ADS_EVO_BOSS_INSTANT;
                else if (next < range->step)
                    next = range->step;
                else if (next > range->limit)
                    next = range->limit;
                value = (unsigned)next;
            }
            if (current != value) {
                ads_config_evo_pts_set(weapon, field, value);
                if (field == ADS_EVO_TIER) {
                    if (r99) {
                        evo_sync_tier_pts(&runtime.weapons[WEAPON_R99].evo, value);
                        if (runtime.weapons[WEAPON_R99].evo.stage > r99_evo_rt.panels.stage)
                            r99_evo_rt.fx_trigger=true;
                    } else {
                        evo_sync_tier_pts(&runtime.weapons[WEAPON_FLATLINE].evo, value);
                    }
                }
                config_changed = true;
            }
            page = (HudMenu)(MENU_EVO_TIER_PTS + field);
        } else if (action >= HUD_ADS_KEY_BASE && action < HUD_POINTS_BASE) {
            config_changed = true;
            page = action < HUD_GUN_PRESET_BASE ? MENU_OPTIC : MENU_AUDIO;
            if (action < HUD_OPTIC_KEY_BASE) {
                cfg->ads_vk = ads_keys[action - HUD_ADS_KEY_BASE];
            } else if (action < HUD_GUN_PRESET_BASE) {
                cfg->optic_vk = optic_keys[action - HUD_OPTIC_KEY_BASE];
            } else if (action < HUD_GUN_VOLUME_BASE) {
                const int preset = (int)action - HUD_GUN_PRESET_BASE;
                ads_config_gunfire_preset_set(weapon, preset);
                flatline_audio_set_preset((FlAudioPreset)preset);
            } else if (action < HUD_EVO_VOLUME_BASE) {
                ads_config_gunfire_vol_pct_set(weapon, 60 + ((int)action - HUD_GUN_VOLUME_BASE) * 10);
            } else {
                const int pct = evo_vol_options[action - HUD_EVO_VOLUME_BASE];
                ads_config_evo_vol_pct_set(weapon, pct);
                if (!pct) flatline_audio_stop_evo();
            }
        } else {
            return NULL;
        }
        break;
    }
    if (r99 && config_changed && r99_evo_rt.fx.skin!=r99_current_skin()) {
        r99_vfx_tick_skin(&r99_evo_rt.fx,runtime.weapons[WEAPON_R99].evo.stage,r99_current_skin(),0,false);
        publish_world();
    }
    if (config_changed && !weapon_save(&runtime, weapon))
        notice = "配置保存失败";
    const char *menu = make_menu(weapon, page, true, notice);
    return menu;
}

static const char *SDK_THISCALL request_menu(void *self, bool request_title)
{
    (void)self;
    lock_plugin();
    try_init_runtime(false);
    if (!request_title) {
        plugin.hud_block_until = GetTickCount64() + 250;
        if (in_game())
            update_level();
    }
    const char *menu = request_title ? title : make_menu(WEAPON_NONE, MENU_ROOT, false, NULL);
    unlock_plugin();
    return menu;
}
