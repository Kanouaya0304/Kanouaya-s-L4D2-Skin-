// Separate process: use real registry, menu formatter, INI and transition code.
static void test_platform(void)
{
    const WeaponId f=WEAPON_FLATLINE, r=WEAPON_R99, n=WEAPON_NONE;
    CHECK(!weapon_profile(n) && !weapon_profile(WEAPON_COUNT));
    CHECK(weapon_from_view(NULL)==n && weapon_from_view("other.mdl")==n);
    CHECK(weapon_from_view("V_RIFLE_AK47.MDL")==f && weapon_from_view("v_silenced_smg.mdl")==r);
    CHECK(weapon_event_number(26)==f && weapon_event_number(7)==r && weapon_event_number(3)==n);
    CHECK(weapon_death_event("weapon_SMG_Silenced")==r && weapon_death_event("rifle_ak47")==f);
    CHECK(weapon_boss_event("other",7,r,true,true)==n);
    CHECK(weapon_boss_event(NULL,4,f,true,true)==n);
    CHECK(weapon_boss_event("",7,f,true,false)==r && weapon_boss_event("AK47",7,r,false,true)==f);
    CHECK(weapon_boss_event("",-1,n,false,true)==r && weapon_boss_event("",-1,r,true,false)==f);
    CHECK(weapon_boss_event(NULL,-1,n,false,false)==n);
    weapon_defaults(&runtime);
    runtime.weapons[f].evo.score=25;
    runtime.weapons[r].evo.score=49;
    for (WeaponId a=n; a<WEAPON_COUNT; ++a)
        for (WeaponId b=n; b<WEAPON_COUNT; ++b)
            for (int early=0; early<2; ++early) {
                runtime.active=a;
                WeaponTransition t=weapon_transition(&runtime,b,early ? r : n);
                CHECK(runtime.active==b && t.reset_view==((a==r)!=(b==r)));
                CHECK(t.stop_audio==(t.reset_view && (b!=r || !early)));
                CHECK(runtime.weapons[f].evo.score==25 && runtime.weapons[r].evo.score==49);
            }
    CHECK(!weapon_save(&runtime,n) && !mounted_view(n));
    MenuView v={.state=&runtime.weapons[n],.title=title,.callback=1};
    for (int mask=0;mask<4;mask++) {
        v.mounted[f]=(mask&1)!=0;
        v.mounted[r]=(mask&2)!=0;
        const char *s=menu_format(&v,MENU_ROOT,true,NULL);
        CHECK(s && (strstr(s,weapon_profile(f)->title)!=NULL)==v.mounted[f]);
        CHECK((strstr(s,weapon_profile(r)->title)!=NULL)==v.mounted[r]);
        CHECK((strstr(s,"\"user_data\" \"0x1\"")!=NULL)==v.mounted[f]);
        CHECK((strstr(s,"\"user_data\" \"0x10001\"")!=NULL)==v.mounted[r]);
    }
    // Fake engine has only the Flatline model, not R99. A stale callback
    // must redraw the root without toggling the absent slot.
    bool prior=ads_config_low_ammo_cue_get(r);
    const char *root=dispatch_menu(R99_MENU_FLAG|HUD_LOW_AMMO_CUE);
    CHECK(root && strstr(root,weapon_profile(f)->title) && !strstr(root,weapon_profile(r)->title));
    CHECK(ads_config_low_ammo_cue_get(r)==prior && runtime.active==r);
    wchar_t tmp[MAX_PATH],dir[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH,tmp) && GetTempFileNameW(tmp,L"ksb",0,dir));
    CHECK(DeleteFileW(dir) && CreateDirectoryW(dir,NULL));
    weapon_load(&runtime,dir);
    ads_config_gunfire_vol_pct_set(f,60);
    ads_config_gunfire_vol_pct_set(r,130);
    CHECK(weapon_save(&runtime,r) && weapon_save(&runtime,f));
    ads_config_gunfire_vol_pct_set(f,100);
    ads_config_gunfire_vol_pct_set(r,100);
    weapon_load(&runtime,dir);
    CHECK(ads_config_gunfire_vol_pct_get(f)==60 && ads_config_gunfire_vol_pct_get(r)==130);
    CHECK(runtime.weapons[f].config.weapon==f && runtime.weapons[r].config.weapon==r);
    CHECK(DeleteFileW(runtime.weapons[f].path) && DeleteFileW(runtime.weapons[r].path) && RemoveDirectoryW(dir));
    puts("PASS platform: ownership, event priority, 18 transitions, four menu masks, stale action and isolated INI roundtrip");
}
