static void tick_frame(void *view_setup)
{
    // A matching view matrix alone cannot distinguish two stationary frames.
    plugin.ads_bone_corr.valid = false;
    ++plugin.ads_bone_epoch;
    const float dt = frame_dt();
    if (!plugin.netvars_resolved)
        plugin.netvars_resolved = resolve_netvars();
    GameContext game = game_context();
    select_weapon(game.weapon_id);
    AdsConfig *cfg = &runtime.weapons[frame_settings()].config;
    const bool supported = game.weapon_id != WEAPON_NONE;
    if (plugin.map_transitioning && in_game() && game.player && !game.dead && game.viewmodel && game.active_weapon) {
        plugin.map_transitioning = false;
        log_line("map_transitioning cleared on active gameplay frame");
    }
    if (supported && game.player)
        install_effect_hook(plugin.punch_hooks, vtable_of(game.player), PLAYER_GetPunchAngle,
                            (VtableEntry)hook_player_get_punch_angle, "GetPunchAngle");
    report_r99_world();
    const unsigned diag=atomic_load_explicit(&world_diag,memory_order_relaxed);
    if((diag&7) && (diag&7)!=((diag>>3)&7)) {
        log_line("WorldPBR candidate=%u bones=%u submitted=%u stage=%u skin=%d",
                 diag&1,(diag>>1)&1,(diag>>2)&1,runtime.weapons[WEAPON_FLATLINE].evo.stage,cfg->skin_variant);
        atomic_fetch_or_explicit(&world_diag,(diag&7)<<3,memory_order_relaxed);
    }
    // OverrideView has already applied the native shoulder transform. No VM
    // camera corrections or latent first-person recoil may cross this boundary.
    int mode = 0;
    const bool shoulder = read_cvar_int(plugin.shoulder_cvar, &mode) && mode != 0;
    if (shoulder != plugin.shoulder) {
        plugin.shoulder = shoulder;
        ads_reset(&plugin.ads, cfg);
        reset_raw_punch_tracking();
        plugin.last_recoil_ms = 0;
        loco_rt.muzzle_active = false;
        shell_eject_pool = (ShellEjectPool){0};
    r99_muzzle_pool = (R99MuzzlePool){0};
        vfx_d3d9_discard_viewmodel();
        log_line("Flatline shoulder=%d camera=%s", shoulder, shoulder ? "native" : "viewmodel");
    }
    const bool viewmodel_hooked = !shoulder && supported && hook_viewmodel(game.viewmodel);
    const bool active = supported && !game.dead && !game.incap && !plugin.map_transitioning;
    if ((plugin.active_ak47_vm || plugin.reload_active) &&
        (!active || plugin.ads_weapon != game.active_weapon ||
         (plugin.active_ak47_vm && (plugin.active_ak47_vm != game.viewmodel ||
                                   plugin.active_model != game.model ||
                                   plugin.active_vm_handle != game.viewmodel_handle))))
        discard_vfx(false);
    if (active) game.vm_seq = motion_sequence(&game);
    const bool in_reload_state = active && (game.in_reload ||
        game.vm_seq == VM_SEQ_RELOAD || game.vm_seq == VM_SEQ_RELOAD_LAYER ||
        game.vm_seq == ((runtime.active == WEAPON_R99) ? R99_SEQ_RELOAD_TAC : VM_SEQ_RELOAD_TAC) ||
        game.vm_seq == ((runtime.active == WEAPON_R99) ? R99_SEQ_RELOAD_TAC_LAYER : VM_SEQ_RELOAD_TAC_LAYER) || game.vm_overlay_reload);
    plugin.hipfire_suppress_jolt = in_reload_state || game.vm_overlay_melee ||
                                  melee_sequence(game.vm_seq);
    if (in_reload_state && !plugin.reload_active) {
        // Retail prediction has normally already emptied m_iClip1 by OverrideView.
        int pre_reload_clip = 0;
        if (game.weapon_clip > 0) {
            pre_reload_clip = game.weapon_clip;
        } else if (game.active_weapon == plugin.recoil_weapon && plugin.last_weapon_clip >= 0) {
            pre_reload_clip = plugin.last_weapon_clip - plugin.shots_since_tick;
            if (pre_reload_clip < 0)
                pre_reload_clip = 0;
        }
        plugin.reload_active = true;
        plugin.reload_is_tactical = cfg->tactical_reload && pre_reload_clip > 0;
        plugin.reload_tactical_logged = false;
        TRACE_LOG("reload start clip=%d pre_clip=%d shots=%d tactical_opt=%d mode=%s",
                 game.weapon_clip, pre_reload_clip, plugin.shots_since_tick, cfg->tactical_reload,
                 plugin.reload_is_tactical ? "tactical" : "empty");
    } else if (!in_reload_state) {
        plugin.reload_active = false;
        plugin.reload_is_tactical = false;
        plugin.reload_tactical_logged = false;
    }
    plugin.active_ak47_vm = active && viewmodel_hooked ? game.viewmodel : NULL;
    plugin.active_arms_vm = plugin.active_ak47_vm ? game.arms_vm : NULL;
    plugin.active_arms_source = plugin.active_arms_vm ? game.arms_source : NULL;
    plugin.ads_player = active ? game.player : NULL;
    plugin.ads_weapon = active ? game.active_weapon : NULL;
    if ((runtime.active != WEAPON_R99)) track_pbr_ammo(plugin.ads_weapon, game.weapon_clip);
    plugin.active_model = plugin.active_ak47_vm ? game.model : NULL;
    plugin.active_vm_handle = game.viewmodel_handle;
    plugin.active_weapon_handle = game.weapon_handle;
    plugin.active_model_index = game.model_index;
    if ((runtime.active != WEAPON_R99) && plugin.evo_core_model != plugin.active_model)
        cached_evo_core_attachment();
    // These are only rejection hints. A candidate is revalidated under lock.
    atomic_store_explicit(&plugin.fast_vm_renderable, entity_renderable(plugin.active_ak47_vm), memory_order_relaxed);
    atomic_store_explicit(&plugin.fast_arms_renderable, entity_renderable(plugin.active_arms_vm), memory_order_relaxed);
    const bool focused = game_foreground();
    const bool blocked = game_ui_blocked();
    // The post-menu input debounce is not proof that the game is still paused.
    // Keep ADS/optic keys blocked without tearing down current audio and visibility.
    const bool ui_blocked = !focused || blocked || GetTickCount64() < plugin.hud_block_until;
    sync_deploy(&game, active, dt);
    sync_audio(&game, active, in_reload_state, focused, blocked);
    bool player_on_ground = true, player_flag_ducking = false;
    int player_flags = 0;
    if (game.player && read_netvar(game.player, loco_rt.net_flags, &player_flags, sizeof(player_flags))) {
        player_on_ground = (player_flags & 1) != 0;
        player_flag_ducking = (player_flags & 2) != 0;
    }
    const AdsInput input = {
        .dt = dt,
        .ads_key_down = focused && (GetAsyncKeyState(cfg->ads_vk) & 0x8000) != 0,
        .optic_key_down = focused && (GetAsyncKeyState(cfg->optic_vk) & 0x8000) != 0,
        .holding_ak47 = plugin.active_ak47_vm != NULL,
        .in_reload = in_reload_state,
        .vm_seq = (game.vm_overlay_melee && !melee_sequence(game.vm_seq)) ?
                  ((runtime.active == WEAPON_R99) ? R99_SEQ_MELEE_LAYER : VM_SEQ_MELEE_LAYER) : game.vm_seq,
        .incap = game.incap,
        .dead = game.dead,
        .ui_blocked = ui_blocked,
        .shove_key_down = focused && !ui_blocked && (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0,
        .airborne = !player_on_ground
    };
    if (!active) {
        defer_pending();
        r99_defer_pending();
    } else if (runtime.active == WEAPON_R99) {
        defer_pending();
        if (r99_evo_rt.deferred_trigger != EVO_TRIGGER_NONE) {
            const EvoTrigger trigger = r99_evo_rt.deferred_trigger;
            r99_evo_rt.deferred_trigger = EVO_TRIGGER_NONE;
            if (trigger == EVO_TRIGGER_LEVELUP && runtime.weapons[WEAPON_R99].evo.stage >= 1)
                r99_panel_on_stage(&r99_evo_rt.panels, runtime.weapons[WEAPON_R99].evo.stage - 1, runtime.weapons[WEAPON_R99].evo.stage);
            r99_queue_stage_fx(game, trigger);
        }
    } else {
        r99_defer_pending();
        if (evo_rt.evo_deferred_trigger != EVO_TRIGGER_NONE) {
            const EvoTrigger trigger = evo_rt.evo_deferred_trigger;
            evo_rt.evo_deferred_trigger = EVO_TRIGGER_NONE;
            queue_stage_fx(game, trigger);
        }
    }
    evo_tick(&runtime.weapons[WEAPON_FLATLINE].evo, dt);
    evo_tick(&runtime.weapons[WEAPON_R99].evo, dt);
    game.shove_pressed = input.shove_key_down && !plugin.ads.prev_shove_key;
    const AdsEvents edges = ads_tick(&plugin.ads, cfg, input);
    const bool clip_shot = active && !in_reload_state && recoil_clip_edge(game.active_weapon, game.weapon_clip);
    if (game.player && !plugin.map_transitioning) {
        EvoWaiting *wq = &runtime.weapons[frame_settings()].waiting;
        if (wq->count && (supported || mounted_view(frame_settings()))) {
            EvoUnverified ready;
            uint64_t now = GetTickCount64();
            while (evo_due_special(wq, now, &ready)) {
                const EvoVictim victim = ready.victim;
                EvoState *te = &runtime.weapons[frame_settings()].evo;
                const uint64_t before = te->score;
                EvoDecision decision;
                const EvoTrigger resolved = credit_evo_for(frame_settings(), game, EVO_KILL_SPECIAL, victim,
                                                           EVO_SOURCE_PLAYER_DEATH, &decision, false, ready.feedback_sent);
                if (diag_allow(true))
                    log_line("EvoDiag event=si_resolved local=1 result=%s entity=%d before=%" PRIu64
                             " after=%" PRIu64 " action=%s%s",
                             decision == EVO_DUPLICATE ? "duplicate" : "credited", victim.entity_id,
                             before, te->score, trigger_name(resolved), (runtime.active == WEAPON_R99) ? " r99=1" : "");
                const uint64_t credit=GetTickCount64();
                log_line("LYT timing identity_ms=%" PRIu64 " credit_ms=%" PRIu64 " elapsed_ms=%" PRIu64,
                         ready.at,credit,credit-ready.at);
            }
        }
    }
    lyt_tick(game, active, clip_shot);
    const float raw_pitch = game.punch_angle[0];
    const bool punch_shot = active && !plugin.hipfire_suppress_jolt && game.has_punch &&
        recoil_pitch_edge(raw_pitch, !player_on_ground || plugin.ads.airborne_recoil_timer > 0.0f);
    const bool inspecting = tick_inspect(&game, active, clip_shot, punch_shot, in_reload_state, GetTickCount64());
    plugin.r99_rapid_animation = (runtime.active == WEAPON_R99) && (in_reload_state || inspecting || game.vm_overlay_melee || melee_sequence(game.vm_seq));
    if ((game.weapon_id == WEAPON_FLATLINE) && game.local_index > 0) {
        prepare_sounds();
        prepare_flatline_materials();
    }
    if ((runtime.active == WEAPON_R99) && game.local_index > 0) {
        const PBRD3D9Stats rstats = pbr_d3d9_get_r99_stats();
        const bool hide_v_lens = use_d3d9_vfx() && plugin.d3d9_was_active &&
                                 rstats.ready && !rstats.failed && runtime.weapons[WEAPON_R99].config.optic == 1;
        sync_r99_lens_alpha(plugin.active_model ? plugin.active_model : game.active_weapon, hide_v_lens);
    } else if (r99_lens_alpha_state == 1) {
        sync_r99_lens_alpha(r99_lens_model, false);
    }
    if ((runtime.active == WEAPON_FLATLINE) && game.local_index > 0) {
        const PBRD3D9Stats fstats = pbr_d3d9_get_stats();
        const int fl_optic = runtime.weapons[WEAPON_FLATLINE].config.optic;
        const bool hide_fl_lens = use_d3d9_vfx() && plugin.d3d9_was_active &&
                                  fstats.ready && !fstats.failed && (fl_optic == 1 || fl_optic == 2);
        sync_flatline_lens_alpha(plugin.active_model ? plugin.active_model : game.active_weapon, hide_fl_lens);
    } else if (fl_lens_alpha_state == 1) {
        sync_flatline_lens_alpha(fl_lens_model, false);
    }
    if ((runtime.active != WEAPON_R99) && clip_shot)
        play_low_ammo_for_clip(game.weapon_clip);
    const ULONGLONG frame_now = GetTickCount64();
    if (clip_shot || punch_shot)
        trigger_recoil_once(frame_now);
    if (!active || !viewmodel_hooked) {
        ads_loco_reset(&loco_rt.state);
        loco_rt.has_prev_cam = false;
        loco_rt.has_prev_view_z = false;
    } else {
        float vel[3] = {0};
        bool have_vel = read_netvar(game.player, loco_rt.net_vel, vel, sizeof(vel)) &&
                        isfinite(vel[0]) && isfinite(vel[1]);
        if (!have_vel || !isfinite(vel[2])) vel[2]=0;
        if (!have_vel && plugin.camera_valid && loco_rt.has_prev_cam && dt > 1e-4f && dt < 0.25f) {
            const float vx = (plugin.cam_origin[0] - loco_rt.prev_cam[0]) / dt;
            const float vy = (plugin.cam_origin[1] - loco_rt.prev_cam[1]) / dt;
            if (isfinite(vx) && isfinite(vy) && vx * vx + vy * vy < 900.0f * 900.0f) {
                vel[0] = vx;
                vel[1] = vy;
                have_vel = true;
            }
        }
        if (plugin.camera_valid) {
            memcpy(loco_rt.prev_cam, plugin.cam_origin, sizeof(loco_rt.prev_cam));
            loco_rt.has_prev_cam = true;
        } else {
            loco_rt.has_prev_cam = false;
        }
        bool on_ground = player_on_ground, ducking = player_flag_ducking;
        unsigned char duck_trans = 0, duck_held = 0;
        const bool have_trans = read_netvar(game.player, loco_rt.net_ducking, &duck_trans, sizeof(duck_trans));
        const bool have_held = read_netvar(game.player, loco_rt.net_ducked, &duck_held, sizeof(duck_held));
        float view_z = 0.0f;
        const bool have_vz = read_netvar(game.player, loco_rt.net_view_z, &view_z, sizeof(view_z)) && isfinite(view_z);
        if (have_trans || have_held) {
            // Source 1 CGameMovement::Duck updates m_bDucking & m_bDucked together in CPlayerLocalData.
            // During transition (m_bDucking == 1), prefer view_z direction so 1-frame FL_DUCKING skew
            // never flip-flops crouch; fall back to !m_bDucked on frame 1 before view_z shifts.
            const bool eff_held = (have_held && duck_held == 1) || ducking;
            const bool eff_trans = have_trans && duck_trans == 1;
            if (!eff_trans) {
                ducking = eff_held;
            } else if (have_vz && loco_rt.has_prev_view_z && fabsf(view_z - loco_rt.prev_view_z) > 0.02f) {
                ducking = view_z < loco_rt.prev_view_z;
            } else {
                ducking = !(have_held && duck_held == 1);
            }
        }
        int duck_bits = 0;
        if (!ui_blocked && read_netvar(loco_rt.duck_button, 8, &duck_bits, sizeof(duck_bits)) &&
            (duck_bits & 3) != 0)
            ducking = true;
        if (have_vz) {
            loco_rt.prev_view_z = view_z;
            loco_rt.has_prev_view_z = true;
        } else {
            loco_rt.has_prev_view_z = false;
        }
        for(int i=0;i<3;i++) shell_eject_pool.player[i]=have_vel?vel[i]:0;
        float vel_fwd = 0.0f, vel_right = 0.0f, speed_xy = 0.0f;
        if (have_vel && plugin.camera_valid) {
            const float yaw = plugin.cam_angles[1] * 0.017453292519943295f;
            const float cy = cosf(yaw), sy = sinf(yaw);
            vel_fwd = vel[0] * cy + vel[1] * sy;
            vel_right = vel[0] * sy - vel[1] * cy;
            speed_xy = sqrtf(vel[0] * vel[0] + vel[1] * vel[1]);
        }
        const WeaponProfile *motion = weapon_profile(frame_settings());
        const int dep_seq = motion->deploy;
        const int dep_layer_seq = motion->deploy_layer;
        bool in_deploy = game.vm_overlay_deploy;
        float deploy_cycle = game.vm_deploy_cycle;
        if (!in_deploy && (game.vm_seq == dep_seq || game.vm_seq == dep_layer_seq)) {
            in_deploy = true;
            if (!vm_cycle(game.viewmodel, &deploy_cycle))
                deploy_cycle = 0.0f;
        }
        // Keep deploy raise/rack clean through 76% cycle; hand off into sprint/crouch on the final 24% settle tail.
        const bool deploy_blocking = in_deploy && deploy_cycle < 0.76f;
        const bool deploy_handoff = in_deploy && deploy_cycle >= 0.76f;
        const bool loco_valid_seq = in_deploy || weapon_motion_sequence(motion, game.vm_seq);
        const bool recent_shot = plugin.ads.jolt_burst_timer < 0.28f ||
            (plugin.last_recoil_ms && frame_now >= plugin.last_recoil_ms &&
             frame_now - plugin.last_recoil_ms < 280);
        const bool sprint_blocked = !loco_valid_seq || in_reload_state || plugin.hipfire_suppress_jolt ||
            inspecting || recent_shot || plugin.ads.aiming || plugin.ads.eased > 0.01f ||
            plugin.ads.shove_grace_timer > 0.0f;
        // Hipfire shooting stays crouched (authentic Apex behavior); ADS crossfades via hip_w.
        const bool crouch_blocked = !loco_valid_seq || deploy_blocking || in_reload_state || plugin.hipfire_suppress_jolt ||
            inspecting || plugin.ads.shove_grace_timer > 0.0f;
        tick_weapon_motion(&loco_rt.state, (AdsLocoInput){
            .weapon = game.weapon_id,
            .dt = dt,
            .vel_fwd = vel_fwd,
            .vel_right = vel_right,
            .speed_xy = speed_xy,
            .on_ground = on_ground,
            .ducking = ducking,
            .sprint_enabled = ads_config_sprint_anim_get(frame_settings()),
            .sprint_blocked = sprint_blocked,
            .deploy_active = deploy_blocking,
            .deploy_handoff = deploy_handoff,
            .crouch_enabled = ads_config_crouch_anim_get(frame_settings()),
            .crouch_blocked = crouch_blocked,
            .ads_eased = plugin.ads.eased
        }, inspecting);
    }
    plugin.recoil_weapon = active ? game.active_weapon : NULL;
    plugin.last_weapon_clip = active ? game.weapon_clip : -1;
    plugin.shots_since_tick = 0;
    plugin.has_last_raw_punch = active && game.has_punch;
    if (plugin.has_last_raw_punch)
        memcpy(plugin.last_raw_punch, game.punch_angle, sizeof(plugin.last_raw_punch));
    const bool aim_weapon_active = active && viewmodel_hooked;
    GetViewAnglesFn get_va = METHOD(GetViewAnglesFn, plugin.engine, ENGINE_GetViewAngles);
    SetViewAnglesFn set_va = METHOD(SetViewAnglesFn, plugin.engine, ENGINE_SetViewAngles);
    float applied_aim_delta = 0.0f;
    if (aim_weapon_active && get_va && set_va && ads_needs_engine_aim_pitch(&plugin.ads)) {
        float va[3];
        get_va(plugin.engine, va);
        if (isfinite(va[0]) && isfinite(va[1]) && isfinite(va[2])) {
            float new_pitch = va[0];
            applied_aim_delta = ads_step_engine_aim_pitch(&plugin.ads, va[0], aim_weapon_active, &new_pitch);
            if (fabsf(applied_aim_delta) > 1e-6f) {
                va[0] = new_pitch;
                set_va(plugin.engine, va);
            } else {
                applied_aim_delta = 0.0f;
            }
        } else {
            ads_step_engine_aim_pitch(&plugin.ads, 0.0f, false, NULL);
        }
    } else if (!aim_weapon_active || !get_va || !set_va) {
        ads_step_engine_aim_pitch(&plugin.ads, 0.0f, false, NULL);
    }
    if (aim_weapon_active && view_setup &&
        ((game.has_punch && (game.punch_angle[0] != 0 || game.punch_angle[1] != 0 || game.punch_angle[2] != 0)) ||
         fabsf(applied_aim_delta) > 1e-6f)) {
        unsigned char *field = (unsigned char *)view_setup + VIEWSETUP_ANGLES_OFFSET;
        float view_angles[3];
        if (memory_access(field, sizeof(view_angles), true)) {
            memcpy(view_angles, field, sizeof(view_angles));
            ads_apply_view_punch_filter(&plugin.ads, game.has_punch ? game.punch_angle : NULL,
                                        applied_aim_delta, view_angles);
            if (verbose_log && get_va && !player_on_ground && raw_pitch < 0.0f) {
                float engine_angles[3], before;
                get_va(plugin.engine, engine_angles);
                memcpy(&before, field, sizeof(before));
                TRACE_LOG("jump flags=%x offsets=%x/%x clipShot=%d punchShot=%d timer=%.3f ads=%.3f raw=%.3f engineAfter=%.3f delta=%.3f view=%.3f->%.3f",
                          (unsigned)player_flags, (unsigned)loco_rt.net_flags, (unsigned)plugin.net.punch_angle,
                          clip_shot, punch_shot, plugin.ads.airborne_recoil_timer, plugin.ads.eased,
                          raw_pitch, engine_angles[0], applied_aim_delta, before, view_angles[0]);
            }
            memcpy(field, view_angles, sizeof(view_angles));
            memcpy(plugin.cam_angles, view_angles, sizeof(view_angles));
        }
    }
    if (supported && plugin.cvar && GetTickCount64() >= plugin.cvar_retry_after) {
        for (unsigned i = 0; i < sizeof(plugin.sway_cvars) / sizeof(*plugin.sway_cvars); ++i) {
            if (!plugin.shoulder_cvar || !plugin.sway_cvars[i].cvar) {
                bind_ads_cvars(false);
                break;
            }
        }
    }
    update_ads_cvars(active && plugin.ads.eased > 0.0001f, inspecting);
    if (active && !shoulder)
        enforce_ads_sequence(game.viewmodel);
    if (active && edges.optic_switched) {
        if ((runtime.active == WEAPON_R99) && cfg->optic == 2 && !r99_pbr_has_cro()) cfg->optic = 0;
        weapon_save(&runtime, frame_settings());
        play_optic_sound(cfg->optic);
    }

    update_vfx_backend();
    if (game.weapon_id == WEAPON_R99) {
        if (!plugin.d3d9_was_active) {
            int vm_body = cfg->optic == 2 ? 0 : cfg->optic;
            write_netvar(game.viewmodel,plugin.net.body,&vm_body,sizeof(int));
        }
    } else if (game.weapon_id == WEAPON_FLATLINE) {
        if (!(use_d3d9_vfx() && plugin.d3d9_was_active)) {
            float shell[3];
            const float brightness = ads_config_vfx_bright_pct_get(WEAPON_FLATLINE) / 100.f;
            for (int j = 0; j < 3; ++j)
                shell[j] = runtime.weapons[WEAPON_FLATLINE].evo.shell_rgb[j] * brightness;
            update_shell_emission(game.model, shell);
        }
        write_evo_model(game.viewmodel);
    } else {
        plugin.shell_model = NULL;
    reset_r99_lens_alpha(false);
    reset_flatline_lens_alpha(false);
    }
    if (!plugin.vfx_first_frame_logged) {
        const VfxD3D9Stats stats = vfx_d3d9_get_stats();
        if (stats.frames_drawn > 0) {
            log_line("VFX d3d9 first frame: matrix=%s bones=%d viewport=%ux%u(%.3f..%.3f) verts=%u draws=%u",
                     stats.last_used_gpu_vp ? "gpu_c8" : "ctx_vp", stats.last_used_bones,
                     stats.last_vp_w, stats.last_vp_h, stats.last_vp_minz, stats.last_vp_maxz,
                     stats.last_total_verts, stats.draw_calls);
            plugin.vfx_first_frame_logged = true;
        }
    }
    if (active) {
        if (runtime.active == WEAPON_R99) {
            for (unsigned i = 0; i < r99_evo_rt.pending_count; ++i) {
                const R99PendingFx *fx = &r99_evo_rt.pending[i];
                r99_evo_rt.fx_trigger=true;
                r99_play_evo_layers_at(fx->atk_idx, fx->tail_idx, fx->trigger == EVO_TRIGGER_PULSE ? 0.95f : 1.0f);
            }
            r99_evo_rt.pending_count = 0;
        } else {
            for (unsigned i = 0; i < plugin.pending_count; ++i) {
                const PendingFx *fx = &plugin.pending[i];
                plugin.burst_active = true;
                plugin.burst_handle = game.viewmodel_handle;
                plugin.burst_started = GetTickCount64();
                plugin.burst_is_levelup = fx->trigger != EVO_TRIGGER_PULSE;
                play_evo_sound_at(fx->cue, fx->trigger == EVO_TRIGGER_PULSE ? 0.95f : 1.0f);
            }
            plugin.pending_count = 0;
        }
        if (viewmodel_hooked && view_setup && plugin.ads.eased > 0.0001f && cfg->fov_zoom) {
            unsigned char *field = (unsigned char *)view_setup + VIEWSETUP_FOV_OFFSET;
            float fov;
            if (memory_access(field, sizeof(fov), true)) {
                memcpy(&fov, field, sizeof(fov));
                if (isfinite(fov) && fov > 0.0f && fov < 180.0f) {
                    fov = ads_compute_fov(fov, plugin.ads.cur_fov_scale, plugin.ads.eased, true);
                    memcpy(field, &fov, sizeof(fov));
                }
            }
        }
    }
    // Pending score changes must reach the panel and particle clocks in the same frame.
    r99_panel_tick(&r99_evo_rt.panels, runtime.weapons[WEAPON_R99].evo.stage, dt);
    r99_vfx_tick_skin(&r99_evo_rt.fx,runtime.weapons[WEAPON_R99].evo.stage,r99_current_skin(),dt,r99_evo_rt.fx_trigger);
    r99_evo_rt.fx_trigger=false;
}
