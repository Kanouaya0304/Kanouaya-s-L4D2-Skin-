static void select_weapon(WeaponId weapon)
{
    if (runtime.active == weapon) return;
    const WeaponTransition change = weapon_transition(&runtime,weapon,
        audio_rt.local_r99 ? WEAPON_R99 : WEAPON_NONE);
    if (!change.reset_view) return;
    if (change.stop_audio) deactivate_gunfire_audio();
    flatline_audio_set_preset((FlAudioPreset)ads_config_gunfire_preset_get(frame_settings()));
    discard_vfx(false);
    reset_recoil_tracking();
    ads_reset(&plugin.ads,&runtime.weapons[frame_settings()].config);
    ads_loco_reset(&loco_rt.state);
    loco_rt.has_prev_cam = loco_rt.has_prev_view_z = false;
}
