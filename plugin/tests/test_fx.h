static void test_fx(const FlAudioPack *pack) {
    memset(routes,0,sizeof(routes));
    int obj=0;
    GameContext g={.active_weapon=&obj,.local_index=1,.weapon_index=202,.viewmodel_handle=0x1033};
    plugin.sound=&obj;
    audio_rt.sound_emit_original=(VtableEntry)native_audio;
    local_filter.recipient=1;
    expected_flags=0; expected_volume=1; forwarded=0;
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, true);
    fl_test_timeline();
    sync_deploy(&g,true,0);
    emit_test(203,"AK47.Deploy");
    local_filter.recipient=2; emit_test(1,"AK47.Deploy"); local_filter.recipient=1;
    CHECK(forwarded==2 && !deploy.heard);
    const char *names[]={"AK47.Deploy","AK47.ClipOut","AK47.ClipIn","AK47.ClipLocked","KanouFlatline.ReloadCharge","AK47.SlideBack","AK47.SlideForward"};
    FlGunfireMixer m;
    float out[4096];
    for(unsigned id=FL_DEPLOY;id<FL_FLATLINE_CLIP_COUNT;++id){
        fl_test_timeline();
        fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,123);
        if(id<FL_OPTIC1){
            emit_test(51,names[id-FL_DEPLOY]);
            emit_test(202,names[id-FL_DEPLOY]);
        } else play_optic_sound((id-FL_OPTIC1+1)%3);
        CHECK(forwarded==2);
        fl_test_mix(&m,out,1024,1024);
        CHECK(m.fx_active==1 && m.fx[0].clip==&pack->clips[id]);
        double energy=0;
        for(int k=0;k<60;k++){
            fl_test_mix(&m,out,1024,2048+1024*k);
            for(int j=0;j<2048;j++){CHECK(isfinite(out[j]) && fabsf(out[j])<1);energy+=out[j]*out[j];}
        }
        CHECK(energy>0 && !m.fx_active);
    }
    CHECK(deploy.repeats==1);
    sync_deploy(&g,false,0);sync_deploy(&g,true,0);
    emit_test(1,")weapons/rifle_ak47/gunother/rifle_deploy_1.wav");
    emit_test(51,"AK47.Deploy");
    fl_test_mix(&m,out,1024,65000);
    CHECK(m.fx_active==1 && deploy.repeats==1 && forwarded==2);
    flatline_audio_stop_gunfire();
    fl_test_mix(&m,out,1024,66024);fl_test_mix(&m,out,1024,67048);
    CHECK(!m.fx_active);
    fl_test_live(false);
    emit_test(51,")weapons/apex_flatline_toptier_kanou/reload_charge.wav");
    CHECK(forwarded==3);
    fl_test_timeline();
    for(int j=0;j<64;j++) CHECK(fl_test_push(j));
    emit_test(1,"AK47.ClipOut");
    CHECK(forwarded==4);
    CHECK(routes[0].queued==2 && routes[0].duplicate==2 && !routes[0].native);
    CHECK(routes[1].queued==6 && routes[1].duplicate==6 && routes[1].native==2);
    CHECK(routes[2].queued==3 && !routes[2].native);
    fl_test_timeline();
    CHECK(!flatline_audio_fx(FL_FLATLINE_CLIP_COUNT,1) && !flatline_audio_fx(FL_IN,NAN));
    CHECK(fl_test_load(L"audio/legacy.ksfx") && !flatline_audio_fx(FL_IN,1) && flatline_audio_trigger_inspect(1));
    puts("PASS 10 FX, local/remote routing, equip twice, duplicate suppression, cancellation, queue full, device offline, legacy pack");
}
