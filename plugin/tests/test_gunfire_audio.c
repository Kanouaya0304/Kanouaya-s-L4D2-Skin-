/* Exercise production callbacks with an offline consumer instead of a device. */
// Keep submit_world_frame real; replace only the offline renderer boundary.
#define vfx_d3d9_is_ready array_ready
#define vfx_d3d9_prepare_snapshot array_prepare
#define r99_pbr_pose array_pose
#define vfx_d3d9_submit_frame array_submit
#include "plugin_main.c"
#undef vfx_d3d9_is_ready
#undef vfx_d3d9_prepare_snapshot
#undef r99_pbr_pose
#undef vfx_d3d9_submit_frame
#include "flatline_audio_wasapi.h"
#include "ads_state.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%d: %s\n",__LINE__,#x); exit(1); } } while (0)

static void reject(unsigned char *data, size_t size, size_t offset, uint32_t bad) {
    FlAudioPack tmp;
    uint32_t saved;
    memcpy(&saved,data+offset,4);
    memcpy(data+offset,&bad,4);
    CHECK(!fl_pack_parse(data,size,&tmp));
    memcpy(data+offset,&saved,4);
}

#include "test_gunfire_mixer.c"

/* 2026-12-14 01:06:39 and 01:07:02, wall-clock deltas in ms. */
static const unsigned dt25970[] = {
    132,131,131,138,132,130,134,131,131,104,132,132,136,
    129,133,132,137,132,132,104,131,129,138,127,137,131,
    131,133,103,131,131,139,131,132,131,132,144,120,104
};
static const unsigned dt25978[] = {
    132,131,132,135,137,131,131,132,131,104,132,132,131,
    138,131,131,132,131,139,96,132,131,139,132,131,132,
    133,130,103,131,131,132,139,131,431,333,270,298,166
};

static unsigned body_age(const FlGunfireMixer *m)
{
    unsigned age = 0, found = 0;
    for (unsigned i = 0; i < m->active; ++i) {
        const FlVoice *v = &m->voices[i];
        if (v->track != FL_BODY || v->fade_left) continue;
        CHECK(v->step > 0);
        age = (unsigned)llround(v->pos / v->step);
        CHECK(age > 0);
        ++found;
    }
    CHECK(found == 1);
    return age;
}

static bool replay(const FlAudioPack *pack, const unsigned *dt, unsigned line, float base_st)
{
    FlGunfireMixer m;
    float out[882];
    FlAudioDiag before, after;
    unsigned arrival[40] = {0}, fired[40], ms = 0, sent = 0, seen = 0;
    for (unsigned k = 1; k < 40; ++k) {
        ms += dt[k-1];
        arrival[k] = (ms * 441 + 5) / 10;
    }
    fl_test_timeline();
    fl_mixer_init(&m, pack, FL_PRESET_REAL_LIVELY, 231);
    flatline_audio_get_diag(&before);
    for (unsigned end = 441; end <= arrival[39] + 4410; end += 441) {
        if (sent < 40 && arrival[sent] < end) {
            CHECK(fl_test_shot_timed_at(10000 + arrival[sent], base_st + sent * 0.130f));
            ++sent;
        }
        unsigned prior = m.burst_count;
        fl_test_mix(&m, out, 441, 10000 + end);
        if (m.burst_count > prior) {
            CHECK(seen < 40 && m.burst_count == prior + 1);
            unsigned age = body_age(&m);
            CHECK(age <= 441);
            fired[seen++] = end - age;
        }
    }
    flatline_audio_get_diag(&after);
    CHECK(seen == 40 && fired[0] == 1234);
    CHECK(after.dropped_backlog_shots == before.dropped_backlog_shots);
    if(line==357) {
        unsigned late=after.sched_late-before.sched_late;
        int worst=0;
        for(unsigned i=1;i<40;++i) {
            int gap=(int)(fired[i]-fired[i-1]);
            CHECK(gap>0);
            if(gap>worst) worst=gap;
        }
        printf("Replay 357 rounded arrivals: 40/40 drop=0 late=%u maxgap=%d frames\n",late,worst);
        return true;
    }
    unsigned regular = line == 25978 ? 35 : 40;
    CHECK(after.sched_late - before.sched_late == 40 - regular);
    int lo = 9999, hi = 0;
    for (unsigned i = 1; i < regular; ++i) {
        int gap = (int)(fired[i] - fired[i-1]);
        if (gap < lo) lo = gap;
        if (gap > hi) hi = gap;
    }
    for (unsigned i = regular; i < 40; ++i) CHECK(fired[i] == arrival[i]);
    int tol = base_st > 100.0f ? 22 : 1;
    printf("Replay %u (0=splice, base=%.3f) 40/40 drop=0 late=%u regular=%u gaps=%d..%d frames (tol +/-%d)\n",
           line, base_st, after.sched_late - before.sched_late, regular, lo, hi, tol);
    if (base_st > 100.f) return lo >= 5727 && hi <= 5750;
    return lo >= 5733 - tol && hi <= 5733 + tol;
}

static void test_soundtime(const FlAudioPack *pack)
{
    FlGunfireMixer m;
    FlAudioDiag before, after;
    static float out[20000];
    for (int hint = 0; hint <= 2; ++hint) {
        fl_test_timeline();
        fl_mixer_init(&m, pack, FL_PRESET_REAL_LIVELY, 231);
        CHECK(fl_test_shot_timed_at(10000, 1));
        fl_test_mix(&m, out, 441, 10441);
        CHECK(!m.burst_count);
        if (!hint) CHECK(fl_test_hard_stop_at(10500));
        else CHECK(fl_test_hint_at(hint == 1 ? 10500 : 11234));
        fl_test_mix(&m, out, 1000, 11441);
        CHECK(m.burst_count == (unsigned)(hint != 0));
        if (hint) CHECK(m.state == FL_BURST_LOOP && body_age(&m) == 207);
        else CHECK(!m.active);
    }
    fl_test_timeline();
    fl_mixer_init(&m, pack, FL_PRESET_REAL_LIVELY, 231);
    const float times[] = {1, 1.75f, 0.25f, NAN, -1, INFINITY, 2};
    for (unsigned i = 0; i < sizeof(times)/sizeof(*times); ++i) {
        CHECK(fl_test_shot_timed_at(10000 + 5000*i, times[i]));
        fl_test_mix(&m, out, 2000, 12000 + 5000*i);
        CHECK(body_age(&m) == (i >= 3 && i <= 5 ? 2000 : 766));
        fl_test_mix(&m, out, 3000, 15000 + 5000*i);
    }
    fl_test_timeline();
    fl_mixer_init(&m, pack, FL_PRESET_REAL_LIVELY, 231);
    flatline_audio_get_diag(&before);
    CHECK(fl_test_shot_timed_at(10000, 1));
    fl_test_mix(&m, out, 8000, 18000);
    CHECK(fl_test_shot_timed_at(18000, 1.125f));
    fl_test_mix(&m, out, 2000, 20000);
    CHECK(body_age(&m) == 2000);
    fl_test_mix(&m, out, 3000, 23000);
    CHECK(fl_test_shot_timed_at(23000, 1.25f));
    fl_test_mix(&m, out, 1000, 24000);
    CHECK(m.burst_count == 3 && body_age(&m) == 488);
    CHECK(fl_test_shot_timed_at(26000, 1.625f));
    fl_test_mix(&m, out, 6000, 30000);
    CHECK(m.burst_count == 4 && body_age(&m) == 252);
    flatline_audio_get_diag(&after);
    CHECK(after.sched_late == before.sched_late + 1 && after.max_wait_ms == 84);
    CHECK(after.dropped_backlog_shots == before.dropped_backlog_shots);
    puts("PASS hard stop, ordered hints, reanchor, invalid timestamps, late shift and 3748-frame cap");
    unsigned combined[39];
    memcpy(combined, dt25978, sizeof(combined));
    memcpy(combined + 34, dt25970 + 34, 5 * sizeof(unsigned));
    // 2026-12-15 13:20:51.709, v0.35.7: wall-clock deltas rounded to ms.
    static const unsigned pickup357[39]={131,131,137,131,131,133,136,131,132,99,133,131,131,132,138,132,131,134,131,104,131,132,131,132,156,115,132,131,97,138,132,131,131,133,131,138,132,131,97};
    CHECK(replay(pack,pickup357,357,15879.996f));
    bool exact_regular = replay(pack, dt25970, 25970, 1.0f);
    bool exact_splice = replay(pack, combined, 0, 1.0f);
    bool regular = replay(pack, dt25970, 25970, 7683.832f);
    bool stalled = replay(pack, dt25978, 25978, 7683.832f);
    bool splice = replay(pack, combined, 0, 7683.832f);
    CHECK(exact_regular && exact_splice && regular && stalled && splice);
    fl_test_live(false);
}

static void test_timeline(const FlAudioPack *pack)
{
    static float actual[24000], expected[24000];
    FlGunfireMixer m, ref;
    FlAudioDiag before, after;
    fl_test_timeline();
    fl_test_callback(false,0,1,44101);
    fl_test_callback(true,32,0,44101);
    flatline_audio_get_diag(&before);
    CHECK(!before.max_cb_ms && !before.underruns);
    fl_test_callback(true,0,100,982);
    fl_test_callback(true,16,982,1423);
    flatline_audio_get_diag(&before);
    CHECK(before.max_cb_ms==20 && before.underruns==1);
    puts("PASS active callback max 20ms, underrun 1, idle excluded");
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    ref=m;
    CHECK(fl_test_shot_at(30000-11026)); /* stale */
    CHECK(fl_test_shot_at(22100));
    CHECK(fl_test_shot_at(22982)); /* +20ms rejected */
    CHECK(fl_test_shot_at(23864)); /* +40ms accepted */
    fl_test_mix(&m,actual,8000,30000);
    fl_mixer_render(&ref,expected,100);
    fl_mixer_trigger_shot(&ref);
    fl_mixer_render(&ref,expected+200,1764);
    fl_mixer_trigger_shot(&ref);
    fl_mixer_render(&ref,expected+3728,6136);
    CHECK(m.burst_count==2 && !memcmp(actual,expected,16000*sizeof(float)));
    CHECK(fl_test_shot_at(24000));
    fl_test_mix(&m,actual,10000,40000);
    flatline_audio_get_diag(&after);
    CHECK(after.max_shots_per_cb==2 && after.dropped_backlog_shots==before.dropped_backlog_shots+3);
    CHECK(after.timeout_resets==before.timeout_resets);
    fl_test_timeline();
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    CHECK(fl_test_shot_at(20000-11025) && fl_test_shot_at(15000));
    fl_test_mix(&m,actual,256,20000);
    CHECK(m.burst_count==1);
    flatline_audio_get_diag(&after);
    CHECK(after.dropped_backlog_shots==before.dropped_backlog_shots+4);
    fl_test_timeline();
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    CHECK(fl_test_shot_at(30000) && fl_test_shot_at(31322) && fl_test_shot_at(31323));
    fl_test_mix(&m,actual,4000,34000);
    flatline_audio_get_diag(&after);
    CHECK(m.burst_count==2 && after.dropped_backlog_shots==before.dropped_backlog_shots+5);
    for (int preset=0; preset<FL_PRESET_COUNT; ++preset) {
        fl_test_timeline();
        flatline_audio_set_preset((FlAudioPreset)preset);
        fl_test_reset(0);
        fl_mixer_init(&m,pack,(FlAudioPreset)preset,231);
        float peak=0;
        flatline_audio_set_master_gain(2.f*1.65f*1.4f);
        CHECK(fabsf(fl_test_gain()-4.62f)<1e-5f);
        for (int shot=0; shot<40; ++shot) {
            int64_t start=30000+shot*5733;
            CHECK(fl_test_shot_at(start));
            fl_test_mix(&m,actual,5733,start+5733);
            for (int j=0;j<11466;++j) {
                CHECK(isfinite(actual[j]));
                peak=fmaxf(peak,fabsf(actual[j]));
            }
        }
        CHECK(peak>0 && peak<1);
        printf("PASS WASAPI preset %02d, 40 shots 4.62x peak %.6f\n",preset+1,peak);
    }
    fl_test_live(false);
    puts("PASS QPC 20ms rejected, 30/40ms accepted, split PCM, stale/close/cross-block and same-sample backlog, timeout diagnostics");
}

enum { TOTAL = 200000 };
static DWORD WINAPI producer(void *arg) {
    (void)arg;
    for (int i=0; i<TOTAL; ++i)
        while (!fl_test_push(i)) SwitchToThread();
    return 0;
}

static void test_queue(void) {
    int n;
    fl_test_reset(UINT32_MAX-31);
    for (int i=0;i<64;++i) CHECK(fl_test_push(i));
    CHECK(!fl_test_push(64));
    for (int i=0;i<64;++i) CHECK(fl_test_pop(&n) && n==i);
    CHECK(!fl_test_pop(&n));
    fl_test_reset(UINT32_MAX-9999);
    HANDLE t=CreateThread(NULL,0,producer,NULL,0,NULL);
    CHECK(t);
    ULONGLONG until=GetTickCount64()+15000;
    for (int i=0;i<TOTAL;++i) {
        while (!fl_test_pop(&n)) {
            CHECK(GetTickCount64()<until);
            SwitchToThread();
        }
        CHECK(n==i);
    }
    CHECK(WaitForSingleObject(t,2000)==WAIT_OBJECT_0 && !fl_test_pop(&n));
    CloseHandle(t);
    puts("PASS SPSC 64 slots, full, empty, uint32 wrap and 200000 concurrent FIFO commands");
}

static void test_settings(void) {
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH,dir) && GetTempFileNameW(dir,L"fla",0,path));
    AdsConfig cfg;
    ads_config_defaults(WEAPON_FLATLINE, &cfg);
    for (int p=0;p<FL_PRESET_COUNT;++p) {
        ads_config_indep_gunfire_set(WEAPON_FLATLINE, false);
        ads_config_gunfire_preset_set(WEAPON_FLATLINE, p);
        ads_config_gunfire_vol_pct_set(WEAPON_FLATLINE, p ? 140 : 60);
        CHECK(ads_config_save_ini(WEAPON_FLATLINE, &cfg,path));
        ads_config_defaults(WEAPON_FLATLINE, &cfg);
        CHECK(ads_config_indep_gunfire_get(WEAPON_FLATLINE) && ads_config_gunfire_preset_get(WEAPON_FLATLINE)==1 &&
              ads_config_gunfire_vol_pct_get(WEAPON_FLATLINE)==100);
        CHECK(ads_config_load_ini(WEAPON_FLATLINE, &cfg,path) && ads_config_indep_gunfire_get(WEAPON_FLATLINE) &&
              ads_config_gunfire_preset_get(WEAPON_FLATLINE)==p && ads_config_gunfire_vol_pct_get(WEAPON_FLATLINE)==(p ? 140 : 60));
    }
    FILE *f=_wfopen(path,L"wb");
    CHECK(f && fputs("[flatline_evo]\ngunfire_preset=0\ngunfire_vol_pct=65\n",f)>=0 && !fclose(f));
    CHECK(ads_config_load_ini(WEAPON_FLATLINE, &cfg,path) && ads_config_indep_gunfire_get(WEAPON_FLATLINE) &&
          ads_config_gunfire_preset_get(WEAPON_FLATLINE)==1 && ads_config_gunfire_vol_pct_get(WEAPON_FLATLINE)==100);
    f=_wfopen(path,L"wb");
    CHECK(f && fputs("[flatline_evo]\ngunfire_sound=3\n",f)>=0 && !fclose(f));
    ads_config_gunfire_preset_set(WEAPON_FLATLINE, 0);
    CHECK(ads_config_load_ini(WEAPON_FLATLINE, &cfg,path) && ads_config_gunfire_preset_get(WEAPON_FLATLINE)==1);
    f=_wfopen(path,L"wb");
    CHECK(f && fputs("[flatline_evo]\ngunfire_sound=2\ngunfire_preset=0\n",f)>=0 && !fclose(f));
    CHECK(ads_config_load_ini(WEAPON_FLATLINE, &cfg,path) && ads_config_gunfire_preset_get(WEAPON_FLATLINE)==2);
    CHECK(!fl_test_load(path) && DeleteFileW(path) && !fl_test_load(path));
    CHECK(!flatline_audio_is_ready() && !flatline_audio_trigger_shot(0));
    puts("PASS INI defaults, invalid keys, presets, missing/corrupt pack fallback");
}

typedef struct { VtableEntry *slots; int count, recipient; } MockFilter;
static int SDK_THISCALL mock_count(void *self) { return ((MockFilter *)self)->count; }
static int SDK_THISCALL mock_index(void *self, int i) {
    MockFilter *f=self;
    CHECK(i>=0 && i<f->count);
    return i==f->count-1 ? f->recipient : 2;
}
static VtableEntry recipients[] = {[3]=(VtableEntry)mock_count, [4]=(VtableEntry)mock_index};
static MockFilter local_filter={recipients,1,1};
static int forwarded, expected_flags;
static float expected_volume=1;
static void SDK_THISCALL native_audio(void *self, void *filter, int ent, int channel, const char *s,
    float vol, int level, int flags, int pitch, const void *pos, const void *dir, void *list,
    int update, float when, int speaker)
{
    CHECK(self==plugin.sound && filter==&local_filter && ent && channel==1 && s && (vol==expected_volume || (isnan(vol) && isnan(expected_volume))) && level==80 &&
          flags==expected_flags && pitch==100 && !pos && !dir && !list && update && !when && speaker==-1);
    ++forwarded;
}

// Model resolution is exercised separately by the DLL fixture. Inject only
// the host ownership decision while exercising the real dispatch and mixer.
static bool owned_audio = true;
static bool test_owner(WeaponId r99, const void *owner)
{
    (void)r99; (void)owner;
    return owned_audio;
}
static void emit_test(int ent, const char *s)
{
    dispatch_sample(test_owner,plugin.sound,&local_filter,ent,1,s,1,80,0,100,NULL,NULL,NULL,1,0,-1);
}

static HANDLE contender_started;
static DWORD WINAPI contended_emit(void *sample)
{
    SetEvent(contender_started);
    emit_test(1,sample);
    return 0;
}

#include "log_audio.h"
static void test_routing(void)
{
    static const char *samples[] = {
        "*#)(@^><~!?WEAPONS\\rifle_ak47\\gunfire\\rifle_fire_1.wav",
        "weapons/rifle_ak47/gunfire/rifle_fire_1_incendiary.wav",
        "weapons/apex_flatline_toptier_kanou/gunfire/rifle_fire_2.wav",
        "weapons/apex_flatline_toptier_kanou/gunfire/rifle_fire_3.wav"
    };
    struct { int pad, clip; } obj={0,6};
    lock_plugin();
    unlock_plugin();
    plugin.sound=&obj;
    plugin.net.clip1=sizeof(int);
    audio_rt.sound_emit_original=(VtableEntry)native_audio;
    fl_test_live(true);
    fl_test_reset(0);
    GameContext g={.active_weapon=&obj,.weapon_clip=6,.local_index=1,.weapon_index=202};
    sync_audio(&g,true,false,true,false);
    CHECK(fabsf(fl_test_gain()-1.65f)<1e-5f);
    // Same slot changed between frame tick and dispatch. Even stale dedup
    // and action ownership must not swallow a single native sound.
    owned_audio=false;
    sync_deploy(&g,true,0);
    audio_rt.last_shot=GetTickCount64();
    emit_test(1,samples[0]);
    emit_test(1,"AK47.ClipOut");
    emit_test(1,"KanouFlatline.Inspect");
    audio_rt.local_r99=true;
    emit_test(1,"weapons/smg_silenced/gunfire/smg_fire_1.wav");
    CHECK(forwarded==4 && !audio_rt.dedup_swallowed && !audio_rt.indep);
    forwarded=0;
    audio_rt.local_r99=false;
    audio_rt.last_shot=0;
    sync_deploy(&g,false,0);
    owned_audio=true;
    puts("PASS foreign switch: four native calls, zero replacement, zero dedup");
    emit_test(1,samples[0]); /* not drawn in first person */
    audio_rt.last_drawn_ms=GetTickCount64();
    emit_test(2,samples[1]);
    emit_test(1,"weapons/rifle_ak47/gunfire/rifle_fire_1.wav.bak");
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, false);
    emit_test(1,samples[0]);
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, true);
    CHECK(forwarded==4);
    fl_test_reset(0);
    const int flags[]={1,2,4,32,0,0,0,0};
    const float vols[]={1,1,0,1,0,-1,NAN,INFINITY};
    for (unsigned i=0;i<8;++i) {
        expected_flags=flags[i];
        expected_volume=vols[i];
        dispatch_sample(test_owner,plugin.sound,&local_filter,1,1,samples[0],vols[i],80,flags[i],100,NULL,NULL,NULL,1,0,-1);
    }
    CHECK(forwarded==12 && audio_rt.ctrl_filtered==8 && !audio_rt.last_shot);
    expected_flags=0;
    expected_volume=1;
    int value;
    CHECK(!filter_targets_local(NULL,1) && !filter_targets_local(&local_filter,0));
    local_filter.count=65;
    CHECK(!filter_targets_local(&local_filter,1));
    local_filter.count=64;
    CHECK(filter_targets_local(&local_filter,1));
    local_filter.count=0;
    unsigned vpk=audio_rt.vpk;
    audio_rt.last_drawn_ms=GetTickCount64();
    emit_test(1,samples[0]);
    CHECK(forwarded==13 && audio_rt.filter_skipped==1 && !audio_rt.last_shot &&
          audio_rt.vpk==vpk && !fl_test_pop(&value));
    local_filter.count=1;
    local_filter.recipient=2;
    emit_test(202,samples[0]);
    CHECK(forwarded==14 && audio_rt.filter_skipped==2 && !audio_rt.last_shot &&
          audio_rt.vpk==vpk && !fl_test_pop(&value));
    local_filter.recipient=1;
    emit_test(1,samples[0]);
    CHECK(forwarded==14 && audio_rt.indep==1 && audio_rt.last_shot &&
          fl_test_pop(&value) && value==5 && !fl_test_pop(&value));
    CHECK(audio_rt.qpc_freq>0 && audio_rt.last_shot_qpc && !audio_rt.dt_count && !audio_rt.nz_soundtime);
    ULONGLONG accepted=audio_rt.last_shot;
    local_filter.count=0;
    emit_test(-1,samples[0]);
    CHECK(forwarded==15 && audio_rt.filter_skipped==3 && audio_rt.last_shot==accepted &&
          !audio_rt.dedup_swallowed && audio_rt.vpk==vpk && !fl_test_pop(&value));
    local_filter.count=1;
    puts("PASS IRecipientFilter empty, remote, local, replay before dedup, 64/65");
    const unsigned intervals[]={35,85};
    for (unsigned i=0;i<2;++i) {
        audio_rt.last_shot=GetTickCount64()-intervals[i];
        audio_rt.last_drawn_ms=GetTickCount64();
        LARGE_INTEGER start;
        QueryPerformanceCounter(&start);
        int64_t prev=start.QuadPart-audio_rt.qpc_freq*intervals[i]/1000;
        audio_rt.last_shot_qpc=prev;
        dispatch_sample(test_owner,plugin.sound,&local_filter,1,1,samples[0],1,80,0,100,NULL,NULL,NULL,1,i ? .25f : -.5f,-1);
        CHECK(audio_rt.dt_count==i+1 && audio_rt.nz_soundtime==i+1 && audio_rt.max_soundtime==.5f);
        CHECK(audio_rt.dt_ms[i]==(audio_rt.last_shot_qpc-prev)*1000/audio_rt.qpc_freq);
        CHECK(fl_test_pop(&value) && !fl_test_pop(&value) && forwarded==15);
    }
    forwarded=4;
    for (int i=0;i<6;++i) {
        obj.clip=6-i-(i&1);
        audio_rt.last_shot=0;
        audio_rt.last_drawn_ms=GetTickCount64();
        lock_plugin();
        emit_test(i%3==0 ? -1 : i%3==1 ? 202 : 1,samples[i%4]);
        CHECK(plugin_lock_depth==1);
        unlock_plugin();
        sync_audio(&g,true,false,true,false);
        CHECK(audio_rt.last_clip==5-i);
        audio_rt.last_drawn_ms=0;
        obj.clip=-1;
        audio_rt.last_shot=GetTickCount64()-20;
        emit_test(1,samples[0]);
        audio_rt.last_drawn_ms=GetTickCount64();
        obj.clip=0;
        CHECK(fl_test_pop(&value) && value==5-i && !fl_test_pop(&value));
        CHECK(audio_rt.last_clip==value && audio_rt.last_indep_ms);
        play_low_ammo_for_clip(value);
    }
    CHECK(forwarded==4);
    lock_plugin();
    contender_started=CreateEventW(NULL,TRUE,FALSE,NULL);
    CHECK(contender_started);
    HANDLE competitor=CreateThread(NULL,0,contended_emit,(void *)samples[0],0,NULL);
    CHECK(competitor && WaitForSingleObject(contender_started,2000)==WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(competitor,20)==WAIT_TIMEOUT);
    audio_rt.last_drawn_ms=GetTickCount64();
    audio_rt.last_shot=0;
    unlock_plugin();
    CHECK(WaitForSingleObject(competitor,2000)==WAIT_OBJECT_0);
    CloseHandle(competitor);
    CloseHandle(contender_started);
    CHECK(forwarded==4 && fl_test_pop(&value) && value==0);
    ads_config_low_ammo_cue_set(WEAPON_FLATLINE, false);
    audio_rt.last_shot=0;
    emit_test(1,samples[0]);
    CHECK(fl_test_pop(&value) && value==-1);
    ads_config_low_ammo_cue_set(WEAPON_FLATLINE, true);
    for (int i=0;i<64;++i) CHECK(fl_test_push(i));
    audio_rt.last_shot=0;
    emit_test(1,samples[0]);
    CHECK(forwarded==5 && audio_rt.dedup_swallowed==6);
    VtableEntry low_methods[]={[SOUND_EmitAmbientSound]=(VtableEntry)low_mock};
    VtableEntry *low_table=low_methods;
    plugin.sound=&low_table;
    plugin.precached=1u<<SOUND_LOW_AMMO_LAST;
    CHECK(audio_rt.low_until && audio_rt.pending_low_clip==0);
    play_low_ammo_for_clip(0);
    play_low_ammo_for_clip(0);
    CHECK(low_count==1 && !audio_rt.low_until);
    audio_rt.low_until=GetTickCount64()+250;
    audio_rt.pending_low_clip=1;
    play_low_ammo_for_clip(0);
    CHECK(low_count==1);
    plugin.sound=&obj;
    plugin.precached=0;
    puts("PASS queue-full fallback once and matching clip only");
    audio_rt.last_drawn_ms=GetTickCount64()-251;
    emit_test(1,samples[0]);
    audio_rt.last_drawn_ms=GetTickCount64();
    obj.clip=-1;
    emit_test(1,samples[0]);
    fl_test_live(false);
    emit_test(1,samples[0]);
    CHECK(forwarded==8 && audio_rt.fallback_mask==31);
    CHECK(audio_rt.dt_count==10 && audio_rt.nz_soundtime==2);
    deactivate_audio();
    CHECK(!audio_rt.last_shot_qpc && audio_rt.dt_count==10);
    audio_rt.started=true;
    audio_rt.started_ms=GetTickCount64()-1500;
    audio_rt.last_capture=GetTickCount64()-600;
    audio_rt.last_control=GetTickCount()-600;
    report_audio(GetTickCount64(),1,1);
    CHECK(audio_rt.init_logged && !audio_rt.ctrl_filtered && !audio_rt.plays && !audio_rt.filter_skipped && !audio_rt.vpk);
    CHECK(!audio_rt.dt_count && !audio_rt.nz_soundtime && !audio_rt.max_soundtime && !audio_rt.last_shot_qpc);
    puts("PASS accepted QPC intervals, soundtime count/max, deactivate and burst reset");
    audio_rt.started=false;
    fl_test_live(true);
    fl_test_reset(0);
    ads_config_gunfire_vol_pct_set(WEAPON_FLATLINE, 140);
    sync_audio(&g,true,false,true,false);
    CHECK(fabsf(fl_test_gain()-1.65f*1.4f)<1e-5f);
    plugin.shoulder=true;
    obj.clip=12;
    audio_rt.last_drawn_ms=0;
    sync_audio(&g,true,false,true,false);
    int before_shoulder=forwarded;
    emit_test(1,samples[0]);
    emit_test(1,samples[0]);
    CHECK(forwarded==before_shoulder && fl_test_pop(&value) && !fl_test_pop(&value));
    emit_test(203,samples[0]);
    CHECK(forwarded==before_shoulder+1);
    audio_rt.last_shot=0;
    audio_rt.shoulder_active_ms=GetTickCount64()-251;
    emit_test(1,samples[0]);
    CHECK(forwarded==before_shoulder+2);
    plugin.shoulder=false;
    sync_audio(&g,true,false,true,false);
    emit_test(1,samples[0]);
    CHECK(forwarded==before_shoulder+3 && !audio_rt.shoulder_active_ms);
    puts("PASS shoulder local gunfire without VM, dedup, remote, stale and FP fallback");
    unsigned char cvar[CONVAR_FLOAT_OFFSET+sizeof(float)]={0};
    audio_rt.volume=cvar;
    float vol=2.f;
    memcpy(cvar+CONVAR_PARENT_OFFSET,&audio_rt.volume,sizeof(audio_rt.volume));
    memcpy(cvar+CONVAR_FLOAT_OFFSET,&vol,sizeof(vol));
    sync_audio(&g,true,false,true,false);
    CHECK(fl_test_evo_gain()==2 && audio_rt.volume_ok && fabsf(fl_test_gain()-4.62f)<1e-5f);
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 130);
    sync_audio(&g,true,false,true,false);
    CHECK(fabsf(fl_test_evo_gain()-2.6f)<1e-5f && fabsf(fl_test_gain()-4.62f)<1e-5f);
    ads_config_gunfire_vol_pct_set(WEAPON_FLATLINE, 60);
    sync_audio(&g,true,false,true,false);
    CHECK(fabsf(fl_test_evo_gain()-2.6f)<1e-5f && fabsf(fl_test_gain()-1.98f)<1e-5f);
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 100);
    audio_rt.volume=NULL;
    sync_audio(&g,true,false,false,false);
    CHECK(!audio_rt.local_active_ak47 && fl_test_gain()==0 && fl_test_evo_gain()==0);
    fl_test_live(false);
    puts("PASS control flags/volume, nested and contended lock, clip guard, fallback mask and diagnostic reset");
    puts("PASS EmitSound: local/weapon/-1, 4 paths, native passthrough, 25ms dedup (20/35/85), pre/post clip 5..0, queue full, focus");
}

static void test_evo_audio(const FlAudioPack *pack) {
    FlGunfireMixer m, ref;
    static float out[11466], expected[11466], evo[11466];
    FlAudioDiag before, after;
    for (int stop=0;stop<2;++stop) {
        fl_test_timeline();
        fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
        flatline_audio_get_diag(&before);
        CHECK(fl_test_evo_at(1,0,1)); /* stale by shot rules */
        CHECK(fl_test_shot_timed_at(30000,1));
        CHECK(fl_test_evo_at(30001,1,.95f));
        fl_test_mix(&m,out,441,30441);
        CHECK(m.evo_active==2 && m.evo[0].pos==441 && m.evo[1].pos==440 && !m.burst_count);
        CHECK(stop ? fl_test_stop_gunfire_at(30500) : fl_test_stop_evo_at(30500));
        fl_test_mix(&m,out,2000,32441);
        if (stop) CHECK(!m.burst_count && m.evo_active==2);
        else CHECK(m.burst_count==1 && body_age(&m)==1207 && !m.evo_active);
        flatline_audio_get_diag(&after);
        CHECK(after.dropped_backlog_shots==before.dropped_backlog_shots && after.sched_late==before.sched_late);
    }
    for (int gun=0;gun<2;++gun) {
        fl_test_timeline();
        fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
        fl_mixer_trigger_shot(&m);
        fl_mixer_trigger_evo(&m,0,1);
        for (int i=0;i<64;++i) CHECK(fl_test_push(i));
        if (gun) flatline_audio_stop_gunfire(); else flatline_audio_stop_evo();
        fl_test_mix(&m,out,1400,20000);
        CHECK(m.active==(unsigned)!gun && m.evo_active==(unsigned)gun);
    }
    fl_test_timeline();
    CHECK(!flatline_audio_trigger_evo(7,1) && !flatline_audio_trigger_evo(0,0) &&
          !flatline_audio_trigger_evo(0,NAN) && !flatline_audio_trigger_evo(0,INFINITY));
    flatline_audio_set_evo_gain(NAN);
    CHECK(!fl_test_evo_gain() && fl_test_gain()==1);
    flatline_audio_set_evo_gain(1);
    flatline_audio_set_master_gain(0);
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    fl_mixer_trigger_evo(&m,6,.5f);
    fl_test_mix(&m,out,5733,20000);
    CHECK(!fl_test_gain() && fl_test_evo_gain()==1);
    ref=m;
    fl_mixer_trigger_shot(&m);
    fl_test_mix(&m,out,5733,25733);
    fl_mixer_render_split(&ref,expected,evo,5733);
    CHECK(!memcmp(out,evo,sizeof(out)));
    flatline_audio_set_evo_gain(0);
    flatline_audio_set_master_gain(1);
    fl_test_mix(&m,out,5733,31466);
    ref=m;
    fl_test_mix(&m,out,5733,37199);
    fl_mixer_render_split(&ref,expected,evo,5733);
    CHECK(!memcmp(out,expected,sizeof(out)));
    fl_test_timeline();
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    flatline_audio_set_master_gain(4.62f);
    flatline_audio_set_evo_gain(2.6f);
    fl_test_mix(&m,out,441,10000);
    float peak=0;
    for (int i=0;i<40;++i) {
        int start=10000+i*5733;
        CHECK(fl_test_shot_timed_at(start,1+i*.13f));
        CHECK(fl_test_evo_at(start,i%7,1));
        fl_test_mix(&m,out,5733,start+5733);
        CHECK(m.burst_count==(unsigned)i+1);
        for (unsigned j=0;j<11466;++j) {
            CHECK(isfinite(out[j]) && fabsf(out[j])<1);
            peak=fmaxf(peak,fabsf(out[j]));
        }
    }
    CHECK(peak>.92f);
    printf("PASS 40/40 scheduled + EVO, force stops, gain isolation, 4.62x + 2.6x peak %.7f\n",peak);
}

static int ambient_count;
static float expected_ambient=.95f;
static void SDK_THISCALL mock_ambient(void *self,const char *sample,float gain,int pitch,int flags,float when) {
    CHECK(self==plugin.sound && !strcmp(sample,sounds[SOUND_EVO_LVL3_03]) &&
          fabsf(gain-expected_ambient)<1e-6f && pitch==100 && !flags && !when);
    ++ambient_count;
}

static void test_evo_routing(const FlAudioPack *pack) {
    VtableEntry methods[]={[SOUND_EmitAmbientSound]=(VtableEntry)mock_ambient};
    VtableEntry *table=methods;
    plugin.sound=&table;
    plugin.precached=1u<<SOUND_EVO_LVL3_03;
    FlGunfireMixer m;
    float out[4096];
    fl_test_timeline();
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, false);
    play_evo_sound_at(SOUND_EVO_LVL3_03,.95f);
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, true);
    fl_test_live(false);
    play_evo_sound_at(SOUND_EVO_LVL3_03,.95f);
    fl_test_live(true);
    for (int i=0;i<64;++i) CHECK(fl_test_push(i));
    play_evo_sound_at(SOUND_EVO_LVL3_03,.95f);
    CHECK(ambient_count==3);
    fl_test_reset(0);
    play_evo_sound_at(SOUND_EVO_LVL3_03,.95f);
    fl_test_mix(&m,out,512,1);
    CHECK(ambient_count==3 && m.evo_active==1 && m.evo[0].gain==.95f && m.evo[0].clip==&pack->clips[23]);
    GameContext g={.local_index=1,.active_weapon=&m};
    sync_audio(&g,true,false,true,false);
    g.active_weapon=out;
    sync_audio(&g,true,false,true,false);
    sync_audio(&g,true,false,true,true);
    sync_audio(&g,false,false,true,false);
    fl_test_mix(&m,out,2048,1);
    CHECK(m.evo_active==1 && !m.evo[0].fade_left);
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 60);
    sync_audio(&g,false,false,true,false);
    CHECK(fl_test_evo_gain()==.6f && m.evo_active==1);
    wchar_t dir[MAX_PATH];
    plugin.configured=true;
    CHECK(GetTempPathW(MAX_PATH,dir) && GetTempFileNameW(dir,L"evo",0,runtime.weapons[WEAPON_FLATLINE].path));
    plugin.sound=NULL; // Keep the offline consumer; do not hook the mock vtable.
    CHECK(hud_action((void *)(uintptr_t)HUD_EVO_VOLUME_BASE) && !ads_config_evo_vol_pct_get(WEAPON_FLATLINE));
    CHECK(DeleteFileW(runtime.weapons[WEAPON_FLATLINE].path));
    runtime.weapons[WEAPON_FLATLINE].path[0]=0;
    plugin.sound=&table;
    fl_test_mix(&m,out,512,1);
    CHECK(m.evo_active==1 && m.evo[0].fade_left==1322);
    play_evo_sound_at(SOUND_EVO_LVL3_03,1);
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, false);
    play_evo_sound_at(SOUND_EVO_LVL3_03,.95f);
    fl_test_mix(&m,out,2048,1);
    CHECK(!m.evo_active && ambient_count==3);
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 60);
    expected_ambient=.57f;
    play_evo_sound_at(SOUND_EVO_LVL3_03,.95f);
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 130);
    expected_ambient=1;
    play_evo_sound_at(SOUND_EVO_LVL3_03,.95f);
    CHECK(ambient_count==5);
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, true);
    sync_audio(&g,false,false,true,false);
    play_evo_sound_at(SOUND_EVO_LVL3_03,1);
    fl_test_mix(&m,out,512,1);
    CHECK(m.evo_active==1 && m.evo[0].gain==1 && fl_test_evo_gain()==1.3f);
    puts("PASS EVO volume live change, HUD stop, muted WASAPI/VPK, scaled and capped fallback");
    g.incap=true;
    for (int i=0;i<100;++i) sync_audio(&g,false,false,true,false);
    for (int i=0;i<63;++i) CHECK(fl_test_push(i));
    CHECK(!fl_test_push(0));
    fl_test_mix(&m,out,512,1);
    CHECK(m.evo[0].fade_left==1322);
    fl_test_mix(&m,out,1322,1);
    CHECK(!m.evo_active);
    fl_mixer_trigger_evo(&m,0,1);
    deactivate_audio();
    fl_test_mix(&m,out,1,1);
    CHECK(m.evo[0].fade_left==660);
    plugin.sound=NULL;
    fl_test_live(false);
    puts("PASS VPK fallback disabled/offline/full, pulse routing, weapon/menu continuity, single incap stop, map stop");
}

static void test_inspect_audio(const FlAudioPack *pack) {
    FlGunfireMixer m;
    static float out[11466];
    fl_test_timeline();
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    CHECK(!flatline_audio_trigger_inspect(NAN) && !flatline_audio_trigger_inspect(0));
    CHECK(fl_test_inspect_at(1,1) && fl_test_inspect_at(30001,1));
    fl_test_mix(&m,out,441,30441);
    CHECK(m.inspect_active==2 && m.inspect[0].pos==441 && m.inspect[1].pos==440);
    CHECK(fl_test_stop_inspect_at(30442));
    fl_test_mix(&m,out,1323,31764);
    CHECK(m.inspect_active==1 && m.inspect[0].fade_left==1);
    fl_test_mix(&m,out,1,31765);
    CHECK(!m.inspect_active);
    fl_mixer_trigger_inspect(&m,1);
    for (int i=0;i<64;i++) CHECK(fl_test_push(i));
    flatline_audio_stop_inspect();
    fl_test_mix(&m,out,1323,33088);
    CHECK(!m.inspect_active);
    fl_mixer_trigger_inspect(&m,1);
    CHECK(fl_test_shot_timed_at(33088,1));
    fl_test_mix(&m,out,1102,34190);
    CHECK(!m.inspect_active && !m.burst_count);
    fl_test_mix(&m,out,200,34390);
    CHECK(m.burst_count==1);
    fl_mixer_trigger_inspect(&m,1);
    CHECK(fl_test_shot_at(34390));
    fl_test_mix(&m,out,1102,35492);
    CHECK(!m.inspect_active && m.burst_count==1);
    for (int combined=0;combined<2;combined++) {
        fl_test_timeline();
        fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
        flatline_audio_set_master_gain(4.62f);
        flatline_audio_set_evo_gain(2.6f);
        flatline_audio_set_inspect_gain(2.f);
        uint32_t hash=2166136261u;
        float peak=0;
        for (int i=0;i<40;i++) {
            int start=10000+i*5733;
            CHECK(fl_test_shot_timed_at(start,1+i*.13f));
            if (combined) {
                CHECK(fl_test_evo_at(start,i%7,1));
                CHECK(fl_test_inspect_at(start+1235,1));
            }
            fl_test_mix(&m,out,5733,start+5733);
            CHECK(m.burst_count==(unsigned)i+1);
            if (combined) CHECK(m.active && m.evo_active && m.inspect_active);
            for (unsigned j=0;j<11466;j++) {
                CHECK(isfinite(out[j]) && fabsf(out[j])<1);
                peak=fmaxf(peak,fabsf(out[j]));
            }
            for (size_t j=0;j<sizeof(out);j++) hash=(hash^((unsigned char*)out)[j])*16777619u;
        }
        if (!combined) {
            CHECK(hash==0x3092fe13u); /* v0.28.0 rollback, identical x86 Zig flags */
            printf("PASS gun-only v0.28.0 40 shots FNV1a %08x\n",hash);
        } else {
            CHECK(peak>.92f);
            printf("PASS 40/40 gun + EVO + inspect 4.62x + 2.6x + 2.0x peak %.8f\n",peak);
        }
    }
}

static void test_inspect_routing(const FlAudioPack *pack) {
    const char *sample="*#)(@^><~!?WEAPONS\\apex_flatline_toptier_kanou\\inspect_basic_new.wav";
    struct { int pad, clip; } obj={0,6};
    GameContext g={.active_weapon=&obj,.weapon_clip=6,.local_index=1,.weapon_index=202,
                   .viewmodel_handle=0x1033,.vm_seq=VM_SEQ_FIDGET};
    FlGunfireMixer m;
    float out[4096];
    fl_test_timeline();
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    plugin.sound=&obj;
    plugin.net.clip1=sizeof(int);
    audio_rt.sound_emit_original=(VtableEntry)native_audio;
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, true);
    ads_config_evo_vol_pct_set(WEAPON_FLATLINE, 0);
    sync_audio(&g,true,false,true,false);
    CHECK(!fl_test_evo_gain() && fl_test_inspect_gain()==1 && audio_rt.local_viewmodel_entindex==51);
    flatline_audio_set_master_gain(0);
    forwarded=0;
    audio_rt.last_drawn_ms=GetTickCount64()-251;
    emit_test(1,sample);
    audio_rt.last_drawn_ms=GetTickCount64();
    emit_test(203,sample);
    local_filter.recipient=2;
    emit_test(1,sample);
    local_filter.recipient=1;
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, false);
    emit_test(1,sample);
    ads_config_indep_gunfire_set(WEAPON_FLATLINE, true);
    fl_test_live(false);
    emit_test(1,sample);
    fl_test_live(true);
    for (int i=0;i<64;i++) CHECK(fl_test_push(i));
    emit_test(1,sample);
    fl_test_reset(0);
    CHECK(forwarded==6 && !audio_rt.inspect_playing);
    // Real HUD callback, then an inspect without an engine event on the first
    // frame back. The first-person DrawModelExecute is later than OverrideView.
    plugin.configured=true;
    ads_config_defaults(WEAPON_FLATLINE, &runtime.weapons[WEAPON_FLATLINE].config);
    wcscpy(runtime.weapons[WEAPON_FLATLINE].path,L"inspect_fixture.ini");
    const unsigned selection[]={1,2,2,0,3};
    for (unsigned j=0;j<5;j++) {
        CHECK(hud_action((void *)(uintptr_t)(HUD_SKIN_CURRENT+selection[j])));
        CHECK(runtime.weapons[WEAPON_FLATLINE].config.skin_variant==(int)selection[j]);
        ULONGLONG t=GetTickCount64();
        CHECK(plugin.hud_block_until>=t);
        sync_audio(&g,true,false,true,true);
        tick_inspect(&g,true,false,false,false,t);
        sync_audio(&g,true,false,true,false);
        tick_inspect(&g,true,false,false,false,t+251);
        CHECK(!audio_rt.inspect_playing);
        audio_rt.last_drawn_ms=t+252;
        tick_inspect(&g,true,false,false,false,t+267);
        CHECK(audio_rt.inspect_playing);
        fl_test_mix(&m,out,441,1);
        CHECK(m.inspect_active==1);
        tick_inspect(&g,true,false,false,false,t+283);
        CHECK(audio_rt.inspect_started_ms==t+267);
        float peak=0;
        for(int b=0;b<30;b++) {
            fl_test_mix(&m,out,441,1+441*(b+1));
            for(int q=0;q<882;q++) peak=fmaxf(peak,fabsf(out[q]));
        }
        CHECK(peak>0);
        g.vm_seq=2;
        tick_inspect(&g,true,false,false,false,t+600);
        CHECK(!audio_rt.inspect_playing);
        fl_test_mix(&m,out,1,1);
        fl_test_mix(&m,out,1323,1);
        CHECK(!m.inspect_active);
        g.vm_seq=VM_SEQ_FIDGET;
        printf("PASS HUD skin=%u delayed draw, no sound event, single PCM voice peak=%f\n",selection[j],peak);
    }
    plugin.hud_block_until=0;
    for(int j=0;j<5;j++) {
        ULONGLONG t=GetTickCount64();
        audio_rt.last_drawn_ms=0;
        tick_inspect(&g,true,false,false,false,t);
        CHECK(!audio_rt.inspect_playing);
        audio_rt.last_drawn_ms=t+1;
        if(j==0) g.vm_seq=2;
        if(j==1) stop_inspect_if_playing();
        tick_inspect(&g,true,j==2,false,j==3,t+(j==4?251:2));
        tick_inspect(&g,true,false,false,false,t+(j==4?252:3));
        CHECK(!audio_rt.inspect_playing);
        g.vm_seq=2;
        tick_inspect(&g,true,false,false,false,t+300);
        g.vm_seq=VM_SEQ_FIDGET;
    }
    puts("PASS pending inspect: exit, stop, shot, reload, deadline all cancel");
    // No skin switch: a late audio device, a late real event and three
    // consecutive inspections must each produce exactly one voice.
    for (int pass=0;pass<5;pass++) {
        ULONGLONG t=GetTickCount64();
        audio_rt.last_drawn_ms=pass==1?0:t;
        if(pass==0) fl_test_live(false);
        tick_inspect(&g,true,false,false,false,t);
        if(pass<2) CHECK(!audio_rt.inspect_playing);
        if(pass==0) fl_test_live(true);
        if(pass==1) {
            audio_rt.last_drawn_ms=GetTickCount64();
            emit_test(51,sample);
            CHECK(audio_rt.inspect_playing && forwarded==6);
        }
        tick_inspect(&g,true,false,false,false,t+250);
        CHECK(audio_rt.inspect_playing);
        ULONGLONG started=audio_rt.inspect_started_ms;
        tick_inspect(&g,true,false,false,false,t+350);
        CHECK(audio_rt.inspect_started_ms==started);
        fl_test_mix(&m,out,441,1);
        CHECK(m.inspect_active==1);
        g.vm_seq=2;
        tick_inspect(&g,true,false,false,false,t+610);
        fl_test_mix(&m,out,1,1);
        fl_test_mix(&m,out,1323,1);
        CHECK(!audio_rt.inspect_playing && !m.inspect_active);
        g.vm_seq=VM_SEQ_FIDGET;
    }
    puts("PASS delayed audio readiness at 250ms, real event wins, consecutive inspections");
    const int entity[]={1,202,51,-1};
    for (int i=0;i<4;i++) {
        audio_rt.last_drawn_ms=GetTickCount64();
        emit_test(entity[i],sample);
        CHECK(audio_rt.inspect_playing && forwarded==6);
        fl_test_mix(&m,out,1,1);
        CHECK(m.inspect_active && out[0]!=0);
    }
    expected_flags=4;
    dispatch_sample(test_owner,plugin.sound,&local_filter,51,1,sample,1,80,4,100,NULL,NULL,NULL,1,0,-1);
    expected_flags=0;
    CHECK(forwarded==7 && !audio_rt.inspect_playing);
    fl_test_mix(&m,out,1,1);
    fl_test_mix(&m,out,1323,1);
    CHECK(!m.inspect_active);
    unsigned char vm[0x984]={0}, layer[ANIM_LAYER_STRIDE]={0};
    void *layers=layer;
    int count=1, seq=37;
    float weight=1;
    memcpy(vm+VM_ANIM_OVERLAY_PTR_OFFSET,&layers,sizeof(layers));
    memcpy(vm+VM_ANIM_OVERLAY_COUNT_OFFSET,&count,sizeof(count));
    memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&seq,sizeof(seq));
    memcpy(layer+ANIM_LAYER_WEIGHT_OFFSET,&weight,sizeof(weight));
    // The shipped AK viewmodel dispatches the same event on item_loop,
    // item_loop_layer and fidget. Simulate both event-first and missing-event paths.
    const int slots[]={19,20,37};
    for (int pass=0;pass<6;++pass) {
        int slot=slots[pass%3];
        g.vm_seq=pass<3?slot:2;
        g.viewmodel=pass<3?NULL:vm;
        memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&slot,sizeof(slot));
        audio_rt.last_drawn_ms=GetTickCount64();
        if(pass<3) emit_test(51,sample);
        ULONGLONG t=GetTickCount64();
        tick_inspect(&g,true,false,false,false,t);
        tick_inspect(&g,true,false,false,false,t+151);
        CHECK(audio_rt.inspect_playing);
        emit_test(51,sample);
        float peak=0;
        for (unsigned n=0;n<100;n++) {
            fl_test_mix(&m,out,441,1+441*n);
            CHECK(m.inspect_active==1);
            if(n>=20) for(int j=0;j<882;++j) peak=fmaxf(peak,fabsf(out[j]));
        }
        CHECK(peak>0.0001f);
        tick_inspect(&g,true,false,false,false,t+1000);
        CHECK(audio_rt.inspect_playing);
        g.vm_seq=21;
        g.viewmodel=NULL;
        tick_inspect(&g,true,false,false,false,t+1010);
        CHECK(!audio_rt.inspect_playing);
        fl_test_mix(&m,out,1,1); // Consume STOP at the end of this block.
        fl_test_mix(&m,out,1323,1);
        CHECK(!m.inspect_active);
        printf("PASS inspect slot=%d overlay=%d post-200ms PCM peak=%f single voice + retract\n",slot,pass>=3,peak);
    }
    AdsLocoState motion={0};
    AdsLocoInput moving={.dt=.016f,.vel_fwd=200,.vel_right=75,.speed_xy=214,
        .on_ground=true,.sprint_enabled=true,.crouch_enabled=true};
    for(int n=0;n<90;n++) tick_weapon_motion(&motion,moving,false);
    CHECK(motion.sprint_latched && motion.sway_side>0);
    moving.ducking=true;
    tick_weapon_motion(&motion,moving,false);
    CHECK(motion.slide_active);
    g.viewmodel=vm;
    g.vm_seq=VM_SEQ_IDLE;
    for(int n=0;n<6;n++) {
        int inspect=VM_SEQ_FIDGET, actual;
        float start=100.f+n, cycle=.21f;
        memcpy(layer,&start,4);
        memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&inspect,4);
        memcpy(layer+ANIM_LAYER_CYCLE_OFFSET,&cycle,4);
        ULONGLONG t=GetTickCount64();
        audio_rt.last_drawn_ms=t;
        CHECK(tick_inspect(&g,true,false,false,false,t));
        fl_test_mix(&m,out,441,1);
        CHECK(audio_rt.inspect_playing && m.inspect_active==1);
        for(int frame=0;frame<100;frame++) {
            moving.ducking=frame<50;
            tick_weapon_motion(&motion,moving,tick_inspect(&g,true,false,false,false,t+frame));
            CHECK(!motion.slide_active && !motion.sprint_blend && !motion.crouch_blend &&
                  !motion.bob_amp && !motion.sway_side && !motion.sway_fwd);
        }
        g.shove_pressed=n%2==0;
        if(!g.shove_pressed) g.vm_seq=VM_SEQ_MELEE;
        CHECK(!tick_inspect(&g,true,false,false,false,t+101));
        memcpy(&actual,layer+ANIM_LAYER_SEQUENCE_OFFSET,4);
        CHECK(actual==-1 && !audio_rt.inspect_playing && !audio_rt.inspect_anim_active);
        fl_test_mix(&m,out,1,1);
        fl_test_mix(&m,out,1323,1);
        CHECK(!m.inspect_active);
        g.shove_pressed=false;
        g.vm_seq=VM_SEQ_IDLE;
        // No intervening idle sample, same first cycle, no engine sound event.
    }
    for(int crouched=0;crouched<2;crouched++) {
        moving.ducking=crouched;
        for(int n=0;n<100;n++) tick_weapon_motion(&motion,moving,false);
        CHECK(crouched ? motion.crouch_blend>.9f : motion.sprint_blend>.9f);
    }
    const int old_cycle=plugin.net.cycle;
    plugin.net.cycle=0x650;
    float finished=1, running=.45f;
    for(int n=0;n<2;n++) {
        g.vm_seq=n ? VM_SEQ_MELEE : VM_SEQ_FIDGET;
        memcpy(vm+plugin.net.cycle,&running,4);
        CHECK(motion_sequence(&g)==g.vm_seq);
        memcpy(vm+plugin.net.cycle,&finished,4);
        CHECK(motion_sequence(&g)==VM_SEQ_IDLE);
    }
    plugin.net.cycle=old_cycle;
    g.vm_seq=VM_SEQ_IDLE;
    unsigned char controller[0x19]={0};
    memcpy(controller,&g.active_weapon,sizeof(g.active_weapon));
    memcpy(controller+4,&seq,4);
    controller[0x18]=1;
    int shove=VM_SEQ_MELEE_LAYER;
    memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&shove,4);
    cancel_lookat(&g,controller);
    CHECK(!controller[0x18] && !memcmp(controller,"\0\0\0\0",4));
    CHECK(!memcmp(layer+ANIM_LAYER_SEQUENCE_OFFSET,&shove,4));
    puts("PASS inspect: sprint/slide/duck/sway reset and recovery, six shove/replay cycles, preserve melee");
    memset(layer,0,sizeof(float));
    // Missing engine event: a shove may leave the old inspection visible.
    for (int mode=0;mode<6;mode++) {
        const bool layered=mode==2 || mode==5;
        const int slot=mode==1 ? VM_SEQ_ITEM_LOOP : VM_SEQ_FIDGET;
        const int melee=VM_SEQ_MELEE_LAYER;
        float cycle=mode==5 ? 0 : .42f;
        g.viewmodel=vm;
        g.vm_seq=layered ? VM_SEQ_IDLE : slot;
        int overlay=layered ? VM_SEQ_ITEM_LOOP_LAYER : 0;
        memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&overlay,4);
        unsigned char *progress=layered ? layer+ANIM_LAYER_CYCLE_OFFSET : vm+0x65c;
        memcpy(progress,&cycle,4);
        ULONGLONG t=GetTickCount64();
        audio_rt.last_drawn_ms=t;
        tick_inspect(&g,true,false,false,false,t);
        fl_test_mix(&m,out,441,1);
        CHECK(audio_rt.inspect_playing && m.inspect_active==1);
        if(mode>=2) g.vm_seq=VM_SEQ_MELEE;
        else memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&melee,4);
        g.vm_overlay_melee=vm_overlay_has_active_seq(vm,VM_SEQ_MELEE,VM_SEQ_MELEE_LAYER);
        plugin.hipfire_suppress_jolt=g.vm_overlay_melee || g.vm_seq==VM_SEQ_MELEE;
        tick_inspect(&g,true,false,false,false,t+50);
        CHECK(!audio_rt.inspect_playing);
        fl_test_mix(&m,out,1,1);
        fl_test_mix(&m,out,1323,1);
        CHECK(!m.inspect_active);
        g.vm_overlay_melee=plugin.hipfire_suppress_jolt=false;
        memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&overlay,4);
        if(mode>=2) g.vm_seq=VM_SEQ_IDLE;
        tick_inspect(&g,true,false,false,false,t+500);
        CHECK(!audio_rt.inspect_playing && !audio_rt.inspect_anim_active);
        for(int repeat=0;repeat<2;repeat++) {
            t+=800;
            audio_rt.last_drawn_ms=t;
            if(!layered) g.vm_seq=slot;
            cycle=mode==5 ? 0 : .002f;
            if(mode==5) {
                float start_time=10.f+repeat;
                memcpy(layer,&start_time,sizeof(start_time));
            }
            memcpy(progress,&cycle,4);
            tick_inspect(&g,true,false,false,false,t);
            CHECK(audio_rt.inspect_playing && audio_rt.inspect_started_ms==t);
            cycle=.6f;
            memcpy(progress,&cycle,4);
            tick_inspect(&g,true,false,false,false,t+300);
            fl_test_mix(&m,out,441,1);
            CHECK(m.inspect_active==1 && audio_rt.inspect_started_ms==t);
            if(mode==4) g.vm_seq=VM_SEQ_IDLE;
            else {
                cycle=1;
                memcpy(progress,&cycle,4);
            }
            tick_inspect(&g,true,false,false,false,t+600);
            CHECK(!audio_rt.inspect_anim_active && !audio_rt.inspect_playing);
            fl_test_mix(&m,out,1,1);
            fl_test_mix(&m,out,1323,1);
            CHECK(!m.inspect_active);
        }
    }
    puts("PASS shove: retained base 37/19, retained overlay 20, melee 9/10, restart and re-entry");
    g.viewmodel=NULL;
    memset(layer+ANIM_LAYER_CYCLE_OFFSET,0,sizeof(float));
    g.vm_seq=37;
    memcpy(layer+ANIM_LAYER_SEQUENCE_OFFSET,&seq,sizeof(seq));
    for (int i=0;i<10;i++) {
        audio_rt.last_drawn_ms=GetTickCount64();
        emit_test(51,sample);
        fl_test_mix(&m,out,1,1);
        CHECK(audio_rt.inspect_playing && m.inspect_active==1);
        plugin.hipfire_suppress_jolt=false;
        plugin.ads.aiming=false;
        plugin.ads.eased=0;
        ULONGLONG start=audio_rt.inspect_started_ms;
        tick_inspect(&g,true,false,false,false,start+11499);
        CHECK(audio_rt.inspect_playing);
        g.vm_seq=0;
        tick_inspect(&g,true,false,false,false,start+149);
        CHECK(audio_rt.inspect_playing);
        g.viewmodel=vm;
        tick_inspect(&g,true,false,false,false,start+150);
        CHECK(audio_rt.inspect_playing);
        g.viewmodel=NULL;
        g.vm_seq=i==0 ? 0 : 37;
        plugin.hipfire_suppress_jolt=i==4;
        plugin.ads.aiming=i==5;
        plugin.ads.eased=i==6 ? .011f : 0;
        if (i==7) g.active_weapon=vm;
        tick_inspect(&g,i!=8,i==1,i==2,i==3,start+(i==9 ? 11500 : i==0 ? 150 : 1));
        CHECK(!audio_rt.inspect_playing);
        fl_test_mix(&m,out,1,1);
        CHECK(m.inspect[0].fade_left==1322);
        fl_test_mix(&m,out,1322,1);
        CHECK(!m.inspect_active);
        g.active_weapon=&obj;
        g.vm_seq=37;
    }
    audio_rt.last_drawn_ms=GetTickCount64();
    emit_test(51,sample);
    emit_test(1,"weapons/rifle_ak47/gunfire/rifle_fire_1.wav");
    CHECK(!audio_rt.inspect_playing && forwarded==7);
    fl_test_mix(&m,out,1,1);
    CHECK(m.inspect_active && m.inspect[0].fade_left==1101);
    fl_test_mix(&m,out,1101,1);
    CHECK(!m.inspect_active);
    for (int i=0;i<5;i++) {
        g.dead=g.incap=false;
        g.active_weapon=&obj;
        sync_audio(&g,true,false,true,false);
        audio_rt.last_drawn_ms=GetTickCount64();
        emit_test(51,sample);
        CHECK(audio_rt.inspect_playing);
        g.dead=i==0;
        g.incap=i==1;
        if (i==2) g.active_weapon=vm;
        if (i==3) deactivate_audio();
        else sync_audio(&g,!g.dead && !g.incap,false,i!=4,false);
        CHECK(!audio_rt.inspect_playing);
        CHECK(audio_rt.local_viewmodel_entindex==(i==2 ? 51 : 0));
        fl_test_mix(&m,out,1,1);
        fl_test_mix(&m,out,1323,1);
        CHECK(!m.inspect_active);
    }
    CHECK(!fl_test_inspect_gain());
    plugin.sound=NULL;
    fl_test_live(false);
    puts("PASS inspect hook: local/player/weapon/VM/-1, filter, VPK fallback, SND_STOP, muted gun/EVO");
    puts("PASS inspect tick: seq37/overlay, 149/150, 11499/11500, shot/clip/punch/reload/shove/ADS/switch/death/incap/map/focus");
}

#include "test_fx.h"
static void test_world(void)
{
    static VfxSimBatch batch;
    CHECK(world_color_pass(1,true) && world_color_pass(0x81,true));
    CHECK(!world_color_pass(0x10000E01,true));
    CHECK(r99_array_color(0) && r99_array_color(1) && r99_array_color(0x21));
    CHECK(!r99_array_color(2) && !r99_array_color(0x81) && !r99_array_color(0x801));
    CHECK(!r99_array_color(0x40000001) && !r99_array_color(0x10000E01));
    CHECK(!world_color_pass(0x81,false) && world_color_pass(1,false));
    CHECK(!world_color_pass(0x80,true) && !world_color_pass(0x801,true));
    CHECK(!world_color_pass(0x40000081,true) && !world_color_pass(0x10000001,true));
    Matrix3x4 dropped={{0,-1,0,7},{1,0,0,-3},{0,0,1,1}},resolved;
    const void *state[4]={NULL,NULL,NULL,&dropped};
    CHECK(r99_rigid_root(state,resolved));
    CHECK(resolved[0][2]==1 && resolved[1][0]==1 && resolved[2][1]==1);
    CHECK(resolved[0][3]==7 && resolved[1][3]==-3 && fabsf(resolved[2][3]-.98761326f)<.00001f);
    dropped[0][1]=NAN;
    CHECK(!r99_rigid_root(state,resolved));
    state[3]=NULL;
    CHECK(!r99_rigid_root(state,resolved));
    puts("PASS R99 world color, no-shadow, depth, outline and rigid placement");
    Matrix3x4 root={{0,-1,0,100},{1,0,0,200},{0,0,1,300}};
    ads_config_defaults(WEAPON_FLATLINE, &runtime.weapons[WEAPON_FLATLINE].config);
    plugin.burst_active=false;
    void *old_materials=plugin.materials, *sample=NULL;
    plugin.materials=&plugin;
    plugin.map_transitioning=false;
    const unsigned pending=plugin.pending_count;
    for(int skin=0;skin<4;skin++) for(unsigned stage=0;stage<4;stage++) {
        runtime.weapons[WEAPON_FLATLINE].config.skin_variant=skin;
        evo_reset_score(&runtime.weapons[WEAPON_FLATLINE].evo);
        runtime.weapons[WEAPON_FLATLINE].evo.stage=stage;
        evo_tick(&runtime.weapons[WEAPON_FLATLINE].evo,.63f);
        VfxFrameSnapshot s={0};
        publish_world();
        runtime.weapons[WEAPON_FLATLINE].evo.stage=(stage+1)%4;
        CHECK(world_state(&s,root,GetTickCount64(),&sample) && sample==plugin.materials);
        runtime.weapons[WEAPON_FLATLINE].evo.stage=stage;
        CHECK(s.pbr.world && s.pbr.active && s.pbr.skin_variant==(unsigned)skin && s.sim.stage==stage);
        CHECK(s.pbr.bone_count==22 && !s.pbr.has_ammo && !s.sim.muzzle_active);
        CHECK(s.pbr.main_tint_scale==.5f*(1+stage) && !memcmp(root,s.pbr.bones[0],sizeof(root)));
        for(int i=0;i<12;i++) CHECK(s.sim.attachments[i].valid && finite_pose(s.sim.attachments[i].mat));
        s.view[0]=s.view[5]=s.view[10]=s.view[15]=1;
        s.projection[0]=s.projection[5]=1;
        s.projection[14]=-1;
        CHECK(world_camera(&s) && !s.material_only);
        vfx_sim_build(&s.sim,&batch);
        CHECK(batch.glow_count && !batch.muzzle_core_count);
        s.view[3]=1100;
        CHECK(world_camera(&s) && s.material_only);
        s.view[3]=2500;
        CHECK(world_camera(&s) && s.material_only);
        s.projection[14]=0;
        CHECK(!world_camera(&s));
    }
    VfxFrameSnapshot s={0};
    plugin.map_transitioning=true;
    publish_world();
    CHECK(!world_state(&s,root,GetTickCount64(),&sample) && !sample);
    plugin.map_transitioning=false;
    plugin.materials=old_materials;
    puts("PASS world snapshot coherence and transition invalidation");
    float poses[EVO_VENT_COUNT]={0};
    for(unsigned i=0;i<EVO_VENT_COUNT;i++) {
        poses[i]=1;
        CHECK(world_pose(&s,root,poses));
        const unsigned k=world_motion[i].bone;
        CHECK(fabsf(s.pbr.bones[k][0][3]-100+world_motion[i].delta[1])<.00002f);
        CHECK(fabsf(s.pbr.bones[k][1][3]-200-world_motion[i].delta[0])<.00002f);
        poses[i]=0;
    }
    poses[1]=NAN;
    CHECK(!world_pose(&s,root,poses));
    poses[1]=0;
    root[1][0]=NAN;
    CHECK(!world_pose(&s,root,poses));
    CHECK(plugin.pending_count==pending);
    puts("PASS world draws do not enqueue evolution cues");
    puts("PASS world rig 4 skins x 4 stages, 14 strokes, 12 anchors, distance and invalid poses");
}

static bool array_live;
static int submissions, native_calls;
static struct { void *data; int count,stride,flags; } runs[8];
static DrawModelArrayFn saved_draw;
static StudioModelArrayInfo array_info;

bool array_ready(void) { return array_live; }
bool array_prepare(VfxFrameSnapshot *s) { return array_live && s; }
bool array_pose(PBRFrameSnapshot *s,const Matrix3x4 *bones,const Matrix3x4 *panels,bool world,unsigned optic)
{
    CHECK(array_live && bones && !panels && world && optic==2);
    s->world=s->r99=s->active=true;
    s->optic=optic;
    return true;
}
bool array_submit(const VfxFrameSnapshot *s,void *queue)
{
    CHECK(!queue && s->pbr.world && s->pbr.r99 && s->pbr.optic==2 && s->pbr.skin_variant==1);
    CHECK(s->sim.base_pose.valid && s->r99_fx.time==5.f);
    ++submissions;
    return s->sim.base_pose.mat[0][3]!=99.f;
}
static void *SDK_THISCALL array_context(void *self) { return self; }
static void *SDK_THISCALL array_queue(void *self) { (void)self; return NULL; }
static int SDK_THISCALL array_release(void *self) { (void)self; return 0; }
static void SDK_THISCALL array_flush(void *self,bool sync) { CHECK(self && !sync); }
static void SDK_THISCALL array_matrix(void *self,int mode,float *m)
{
    CHECK(self);
    m[0]=m[5]=1;
    if(mode==MATERIAL_VIEW) m[10]=m[15]=1;
    else m[14]=-1;
}
static void SDK_THISCALL array_native(void *self,const StudioModelArrayInfo *info,int n,void *data,int stride,int flags)
{
    CHECK(self==plugin.studio_render && info==&array_info && native_calls<8);
    runs[native_calls].data=data;
    runs[native_calls].count=n;
    runs[native_calls].stride=stride;
    runs[native_calls++].flags=flags;
}
static void SDK_THISCALL array_chain(void *self,const StudioModelArrayInfo *info,int n,void *data,int stride,int flags)
{
    saved_draw(self,info,n,data,stride,flags);
}

static void test_world_array(void)
{
    memset(&plugin,0,sizeof(plugin));
    plugin.configured=true;
    VtableEntry table[45]={[44]=(VtableEntry)array_native}, *studio=table;
    plugin.studio_render=&studio;
    try_init_runtime(true);
    saved_draw=(DrawModelArrayFn)table[44];
    CHECK(saved_draw==hook_DrawModelArray && atomic_load(&plugin.studio_array1_original)==(VtableEntry)array_native);
    VtableEntry methods[]={
        [MATSYS080_GetRenderContext]=(VtableEntry)array_context,
        [MATCTX_GetMatrix_VMatrix]=(VtableEntry)array_matrix,
        [MATCTX_Flush]=(VtableEntry)array_flush,
        [MATCTX_GetCallQueue]=(VtableEntry)array_queue,
        [MATCTX_Release]=(VtableEntry)array_release
    }, *materials=methods;
    world_frame.materials=&materials;
    world_frame.r99_optic=2;
    world_frame.r99_fx.time=5.f;
    atomic_store(&r99_world_skin,1);
    array_live=true;
    uint32_t hdr[2868/4]={[0]=0x54534449,[1]=49,[2]=0xdfb4249b,[76/4]=2868,
        [156/4]=1,[160/4]=664,[232/4]=2,[236/4]=1580,[1692/4]=3066,[1840/4]=499,[1988/4]=519};
    strcpy((char *)hdr+12,"w_models/weapons/w_smg_a.mdl");
    array_info=(StudioModelArrayInfo){0,NULL,hdr,hdr};
    unsigned char data[6][0x48]={0};
    Matrix3x4 ok={{1,0,0,10},{0,1,0,20},{0,0,1,30}},fail={{1,0,0,99},{0,1,0,20},{0,0,1,30}};
    const Matrix3x4 *poses[]={NULL,&ok,&fail,NULL,&ok,NULL};
    for(int i=0;i<6;++i) memcpy(data[i]+12,&poses[i],sizeof(poses[i]));
    saved_draw(&studio,&array_info,1,data[1],0x48,0);
    CHECK(!native_calls && submissions==1 && (atomic_load(&rw_path)&RW_ARRAY1));
    const int passes[][2]={{0x60,1},{0x60,0},{0x48,1},{0x48,2},{0x48,0}};
    for(int i=0;i<5;i++) {
        if(i==4) hdr[2]=0;
        saved_draw(&studio,&array_info,1,data[1],passes[i][0],passes[i][1]);
        CHECK(native_calls==i+1 && runs[i].data==data[1] && runs[i].count==1 && submissions==1);
        CHECK(runs[i].stride==passes[i][0] && runs[i].flags==passes[i][1]);
    }
    hdr[2]=0xdfb4249b;
    native_calls=0;
    saved_draw(&studio,&array_info,6,data,0x48,0);
    CHECK(submissions==4 && native_calls==3);
    CHECK(runs[0].data==data[0] && runs[0].count==1);
    CHECK(runs[1].data==data[2] && runs[1].count==2);
    CHECK(runs[2].data==data[5] && runs[2].count==1);
    array_live=false;
    CHECK(unbind_runtime() && table[44]==(VtableEntry)array_native);
    try_init_runtime(true);
    CHECK(table[44]==(VtableEntry)saved_draw);
    table[44]=(VtableEntry)array_chain;
    CHECK(!unbind_runtime() && table[44]==(VtableEntry)array_chain);
    ((DrawModelArrayFn)table[44])(&studio,&array_info,1,data[1],0x48,0);
    CHECK(native_calls==4 && runs[3].data==data[1]);
    table[44]=(VtableEntry)saved_draw;
    CHECK(unbind_runtime() && table[44]==(VtableEntry)array_native);
    plugin.studio_render=NULL;
    puts("PASS R99 DrawModelArray slot 44: world submit, pass filters, mixed runs, restore and chain");
}

static void check_model_file(const char *path, bool r99, bool world, bool expected)
{
    FILE *f=fopen(path,"rb");
    CHECK(f && !fseek(f,0,SEEK_END));
    long len=ftell(f);
    CHECK(len>=240 && !fseek(f,0,SEEK_SET));
    unsigned char *h=malloc(len);
    CHECK(h && fread(h,1,len,f)==(size_t)len);
    fclose(f);
    const long need=world?R99_WORLD_HEADER_BYTES:R99_VM_HEADER_BYTES;
    CHECK(flatline_model_match(h,world)==(!r99 && expected));
    CHECK((len>=need && r99_model_match(h,world))==(r99 && expected));
    h[8]^=1;
    CHECK(!flatline_model_match(h,world) && !(len>=need && r99_model_match(h,world)));
    free(h);
}
static int SDK_THISCALL audio_model_index(void *self,const char *name)
{
    (void)self;
    return !strcmp(name,"models/v_models/v_rifle_ak47.mdl") ? 1 : -1;
}
static const void *SDK_THISCALL audio_model(void *self,int index)
{
    return index==1 ? self : NULL;
}
static const void *SDK_THISCALL audio_studio(void *self,const void *model)
{
    CHECK(self==model);
    static const uint32_t header[60] = {
        [0]=0x54534449,[1]=49,[2]=2878524923u,[19]=345972,[39]=86,[40]=664,
        [47]=47,[51]=14,[56]=4,[58]=5,[59]=325784
    };
    static unsigned char bytes[sizeof(header)];
    memcpy(bytes,header,sizeof(header));
    strcpy((char*)bytes+12,"v_models/v_rifle_ak47.mdl");
    return bytes;
}
#include "test_platform.h"
int main(int argc, char **argv) {
    static VtableEntry models[MODEL_GetStudiomodel+1]={
        [MODEL_GetModelIndex]=(VtableEntry)audio_model_index,
        [MODEL_GetModel]=(VtableEntry)audio_model,
        [MODEL_GetStudiomodel]=(VtableEntry)audio_studio
    };
    static VtableEntry *model_table=models;
    plugin.models=&model_table;
    if (argc==2 && !strcmp(argv[1],"--platform")) { test_platform(); return 0; }
    if (argc==10 && !strcmp(argv[1],"--models")) {
        for (int i=0;i<8;++i) check_model_file(argv[i+2],(i&2)!=0,(i&1)!=0,i<4);
        puts("PASS packed models: 4 owned, 4 vanilla, same-path checksum mutations rejected");
        return 0;
    }
    test_log_limit();
    test_routing();
    test_queue();
    test_settings();
    CHECK(argc==2);
    wchar_t path[MAX_PATH];
    CHECK(MultiByteToWideChar(CP_UTF8,0,argv[1],-1,path,MAX_PATH) && fl_test_load(path));
    FILE *f=fopen(argv[1],"rb");
    CHECK(f && !fseek(f,0,SEEK_END));
    long n=ftell(f);
    CHECK(n>0);
    rewind(f);
    size_t size=(size_t)n;
    unsigned char *data=malloc(size);
    CHECK(data && fread(data,1,size,f)==size);
    fclose(f);
    FlAudioPack pack;
    CHECK(!fl_pack_parse(data,31,&pack));
    CHECK(!fl_pack_parse(data,size-1,&pack));
    reject(data,size,0,0);
    reject(data,size,8,0);
    reject(data,size,8,2);
    reject(data,size,8,6);
    reject(data,size,12,48000);
    reject(data,size,16,51);
    reject(data,size,32,1);
    reject(data,size,36,0);
    reject(data,size,36,UINT32_MAX);
    reject(data,size,40,0xfffffff8u);
    CHECK(!memcmp(data,"KNSFX001",8) && FL_FLATLINE_CLIP_COUNT==39 && FL_PRESET_COUNT==3);
    memcpy(data,"FLAUDIO6",8);
    CHECK(!fl_pack_parse(data,size,&pack));
    memcpy(data,"KNSFX002",8);
    CHECK(!fl_pack_parse(data,size,&pack));
    memcpy(data,"KNSFX001",8);
    reject(data,size,8,5);
    reject(data,size,16,25);
    reject(data,size,8,4);
    reject(data,size,16,24);
    reject(data,size,8,3);
    reject(data,size,16,17);
    const uint32_t table = 32 + 32 * FL_FLATLINE_CLIP_COUNT;
    for (unsigned i=20;i<=28;i+=4) reject(data,size,i,1);
    for (unsigned i=48;i<=60;i+=4) reject(data,size,i,1);
    reject(data,size,44,0x7fc00000);
    reject(data,size,40,table+1);
    reject(data,size,72,table);
    reject(data,size,size-4,0xff800000);
    reject(data,size,table,0x7fc00000);
    reject(data,size,table,0x7f800000);
    CHECK(fl_pack_parse(data,size,&pack));
    CHECK(pack.clips[0].pcm==data+table);
    puts("PASS KNSFX001 rejects FLAUDIO6/KNSFX002, zero-copy pack, truncation, header, entries, NaN/Inf");
    for (int i=0;i<FL_PRESET_COUNT;++i) test_sequence(&pack,(FlAudioPreset)i);
    test_timeline(&pack);
    test_bus(&pack);
    test_lowammo(&pack);
    test_soundtime(&pack);
    test_evo_mixer(&pack);
    test_evo_audio(&pack);
    test_evo_routing(&pack);
    test_inspect_mixer(&pack);
    test_inspect_audio(&pack);
    test_inspect_routing(&pack);
    test_knockdown_mixer(&pack);
    {
        FlGunfireMixer m;
        float out[4096];
        fl_test_timeline();
        fl_mixer_init(&m,&pack,FL_PRESET_REAL_LIVELY,330);
        flatline_audio_set_inspect_gain(1.0f);
        CHECK(!flatline_audio_trigger_knockdown(NAN) && !flatline_audio_trigger_knockdown(0));
        CHECK(fl_test_knockdown_at(100,1.25f));
        fl_test_mix(&m,out,512,612);
        CHECK(m.knockdown_active==1);
        double energy=0;
        for (unsigned i=0;i<1024;++i) { CHECK(isfinite(out[i]) && fabsf(out[i])<1.0f); energy += out[i]*out[i]; }
        CHECK(energy>0);
        fl_test_live(false);
        puts("PASS knockdown WASAPI queue command & timeline mix");
    }
    test_fx(&pack); test_world(); test_world_array(); DeleteCriticalSection(&lock);
    free(data);
    puts("ALL PASS");
    return 0;
}

