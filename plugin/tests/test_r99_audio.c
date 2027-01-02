/* Offline: exercise the real command queue and audio consumer without WASAPI. */
#define FL_AUDIO_TEST
// Link with ads_state, evo_state, vfx_sim, vfx_d3d9 and flatline_gunfire_mixer.
#include "plugin_main.c"
#include "flatline_audio_wasapi.c"
#include <assert.h>
#include <stdio.h>

static void test_evo_layers(const FlClip *clips)
{
    r99_reset_evo_sound_bags();
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned base = 2 * i, tails = i == 2 ? 3 : 2;
        assert(r99_evo_rt.atk_bags[i].count == 2 && r99_evo_rt.tail_bags[i].count == tails);
        assert(r99_evo_rt.atk_bags[i].rng != r99_evo_rt.tail_bags[i].rng);
        r99_evo_rt.atk_bags[i].rng = 12345u + i;
        r99_evo_rt.tail_bags[i].rng = 54321u + i;
        unsigned seen = 0;
        for (unsigned j = 0; j < 96; ++j) {
            unsigned a, t;
            r99_pick_evo_layers(i + 1, &a, &t);
            assert(a - base < 2 && t - base < tails);
            seen |= 1u << ((a - base) * tails + t - base);
        }
        assert(seen == (1u << (2 * tails)) - 1);
    }
    FlGunfireMixer m;
    const FlAudioPack empty = {0};
    fl_mixer_init(&m, &empty, FL_PRESET_REAL_LIVELY, 123);
    float out[4096 * 2];
    assert(!r99_audio_trigger_evo_layers(6, 0, 1) && !r99_audio_trigger_evo_layers(0, 7, 1));
    assert(!r99_audio_trigger_evo_layers(0, 0, NAN) && !r99_audio_trigger_evo_layers(0, 0, 0));
    assert(r99_test_evo_layers_at(100, 1, 0, .95f));
    fl_test_mix(&m, out, 64, 164);
    assert(m.evo_active == 2 && m.evo[0].clip == &clips[FL_R99_EVO_P1_ATK_1]);
    assert(m.evo[1].clip == &clips[FL_R99_EVO_P1_TAIL_0]);
    for (unsigned i = 0; i < 2; ++i)
        assert(m.evo[i].pos == 64 && m.evo[i].step == 1 && m.evo[i].gain == .95f);
    fl_mixer_trigger_r99_evo_from(&m, &empty, 0, 0, 1);
    assert(m.evo_active == 2 && !m.evo[0].fade_left && !m.evo[1].fade_left);
    assert(r99_test_evo_layers_at(164, 4, 6, 1));
    fl_test_mix(&m, out, 64, 228);
    assert(m.evo_active == 4 && m.evo[2].clip == &clips[FL_R99_EVO_P3_ATK_0]);
    assert(m.evo[3].clip == &clips[FL_R99_EVO_P3_TAIL_2]);
    for (unsigned i = 0; i < 2; ++i) {
        assert(m.evo[i].fade_left == 3528 - 64 && m.evo[i].pos == 128);
        assert(!m.evo[i+2].fade_left && m.evo[i+2].pos == 64);
    }
    fl_test_mix(&m, out, 4096, 4324);
    assert(m.evo_active == 2 && m.evo[0].pos == 4160 && m.evo[1].pos == 4160);
    for (unsigned i = 0; i < FL_MAX_VOICES / 2; ++i)
        fl_mixer_trigger_r99_evo_from(&m, &audio.r99_pack, 2, 3, 3);
    assert(m.evo_active == FL_MAX_VOICES);
    const FlVoice *last = &m.evo[m.evo_active - 2];
    assert(last[0].clip == &clips[FL_R99_EVO_P2_ATK_0] && last[1].clip == &clips[FL_R99_EVO_P2_TAIL_1]);
    assert(last[0].gain == 2 && last[1].gain == 2 && !last[0].fade_left && !last[1].fade_left);
    puts("PASS R99 evo: 4+4+6 pairs, synchronized layers, 80 ms fade and full voice pool");
}

int main(int argc, char **argv)
{
    wchar_t path[MAX_PATH];
    assert(argc == 2 && MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, path, MAX_PATH));
    assert(!fl_test_load(path));
    fl_test_timeline();
    assert(flatline_audio_is_ready() && !r99_audio_is_ready());
    assert(!r99_audio_trigger_inspect(1) && !r99_audio_fx(FL_DEPLOY, 1));
    assert(r99_test_load(path));
    assert(r99_audio_is_ready() && flatline_audio_is_ready());
    const FlClip *clips = audio.r99_pack.clips;
    assert(clips[FL_CLIP_INSPECT].frames == 464692);
    for (unsigned i = 0; i <= FL_CLIP_SHOT_EXTRA_2; ++i) assert(clips[i].frames > 0);
    for (unsigned i = FL_CLIP_EVO_FIRST; i < FL_CLIP_INSPECT; ++i) assert(!clips[i].frames);
    for (unsigned i = FL_R99_EVO_ATK_FIRST; i < FL_CLIP_COUNT; ++i) assert(clips[i].frames > 0);
    test_evo_layers(clips);
    for (unsigned i = FL_CLIP_KNOCKDOWN_FIRST; i < FL_DEPLOY; ++i) assert(!clips[i].frames);
    assert(!clips[FL_OPTIC2].frames && !clips[FL_CHARGE].frames);
    assert(!r99_audio_fx(FL_CLIP_SHOT_B_0, 1) && !r99_audio_fx(FL_OPTIC2, 1));
    assert(!r99_audio_fx(FL_CHARGE, 1) && !r99_audio_fx(FL_DROP, NAN));
    assert(!r99_action_sample("SMG_Silenced.Fire"));
    assert(!r99_action_sample("SMG_Silenced.FireIncendiary"));
    assert(!r99_action_sample("weapons/SMG_silenced/gunfire/smg_fire_1.wav"));
    assert(r99_gun_sample("SMG_Silenced.Fire"));
    assert(r99_gun_sample("SMG_Silenced.FireIncendiary"));
    assert(r99_gun_sample("weapons/SMG_silenced/gunfire/smg_fire_1.wav"));
    assert(r99_gun_sample("sound/weapons/smg_silenced/gunfire/smg_fire_1_incendiary.wav"));
    assert(!r99_gun_sample("weapons/smg/gunfire/smg_fire_1.wav"));
    assert(!r99_gun_sample("weapons/rifle_ak47/gunfire/rifle_fire_1.wav"));
    assert(!r99_action_sample("SMG.ClipIn"));
    assert(!r99_action_sample("weapons/SMG/gunother/smg_deploy_1.wav"));
    assert(!r99_action_sample("AK47.ClipOut"));
    assert(r99_action_sample("SMG_Silenced.Deploy") == FL_DEPLOY);
    assert(r99_action_sample("weapons/smg_silenced/gunother/smg_silenced_deploy_1.wav") == FL_DEPLOY);
    assert(r99_action_sample("weapons/smg_silenced/gunother/smg_clip_out_1.wav") == FL_OUT);
    assert(r99_action_sample("weapons/smg_silenced/gunother/smg_clip_in_1.wav") == FL_IN);
    assert(r99_action_sample("weapons/smg_silenced/gunother/smg_clip_locked_1.wav") == FL_LOCK);
    assert(r99_action_sample("weapons/smg_silenced/gunother/smg_slideback_1.wav") == FL_BACK);
    assert(r99_action_sample("weapons/smg_silenced/gunother/smg_slideforward_1.wav") == FL_FORWARD);
    assert(r99_action_sample("weapons/SMG/gunother/smg_clip_out_1.wav") == FL_OUT);
    assert(r99_action_sample("weapons/smg/gunother/smg_clip_in_1.wav") == FL_IN);
    assert(r99_action_sample("weapons/smg/gunother/smg_clip_locked_1.wav") == FL_LOCK);
    assert(r99_action_sample("weapons/smg/gunother/smg_slideback_1.wav") == FL_BACK);
    assert(r99_action_sample("weapons/smg/gunother/smg_slideforward_1.wav") == FL_FORWARD);
    char path_buf[96];
    assert(normalize_sample(")sound\\weapons\\SMG_silenced\\gunother\\smg_silenced_deploy_1.wav",path_buf,sizeof(path_buf)));
    assert(r99_action_sample(path_buf)==FL_DEPLOY);
    assert(!r99_action_sample("sound/weapons/SMG_silenced/gunfire/smg_fire_1.wav"));
    FlAudioDiag status;
    flatline_audio_get_diag(&status);
    assert(status.r99_pack_loaded);
    audio.has_flatline = false;
    assert(!flatline_audio_trigger_shot(0) && !flatline_audio_trigger_evo(0, 1));
    assert(!flatline_audio_trigger_inspect(1) && !flatline_audio_trigger_knockdown(1));
    FlGunfireMixer mixer;
    const FlAudioPack empty = {0};
    fl_mixer_init(&mixer, &empty, FL_PRESET_REAL_LIVELY, 1);
    float out[2 * 4096];
    // EmitSound before OverrideView: AK -> R99 must stop the old owner once.
    int old_weapon, weapon;
    GameContext g = {.weapon_id=WEAPON_R99,.local_index=1,.weapon_index=7,.active_weapon=&weapon,
                     .viewmodel_handle=11,.vm_seq=R99_SEQ_DEPLOY};
    audio_rt.weapon=&old_weapon;
    audio_rt.local_active_ak47=true;
    audio_rt.stopped=false;
    plugin.sound=&weapon;
    assert(!route_r99_action(plugin.sound,false,&g,1,FL_DEPLOY,1));
    assert(!route_r99_action(plugin.sound,true,&g,9,FL_DEPLOY,1));
    assert(route_r99_action(plugin.sound,true,&g,11,FL_DEPLOY,.8f));
    select_weapon(WEAPON_R99);
    assert(runtime.active == WEAPON_R99);
    sync_audio(&g,true,false,true,false);
    assert(route_r99_action(plugin.sound,true,&g,-1,FL_DEPLOY,.8f));
    fl_test_mix(&mixer,out,4096,0);
    assert(mixer.fx_active==1 && mixer.fx[0].clip==&clips[FL_DEPLOY] && !mixer.fx[0].fade_left);
    assert(mixer.fx[0].gain==.8f);
    g.vm_seq=R99_SEQ_RELOAD_TAC_LAYER;
    for (unsigned i=FL_LOCK;i<=FL_FORWARD;++i)
        if (i!=FL_CHARGE) assert(route_r99_action(plugin.sound,true,&g,1,i,1));
    fl_test_mix(&mixer,out,64,0);
    assert(mixer.fx_active==1);
    g.vm_seq=R99_SEQ_RELOAD_LAYER;
    assert(route_r99_action(plugin.sound,true,&g,7,FL_BACK,1));
    assert(route_r99_action(plugin.sound,true,&g,7,FL_FORWARD,1));
    fl_test_mix(&mixer,out,64,0);
    assert(mixer.fx_active==3);
    play_optic_sound(1);
    deactivate_gunfire_audio();
    fl_test_mix(&mixer,out,64,0);
    fl_test_mix(&mixer,out,4096,0);
    assert(mixer.fx_active==1 && mixer.fx[0].clip==&clips[FL_OPTIC1]);
    sync_audio(&g,true,false,true,false);
    play_optic_sound(2);
    fl_test_mix(&mixer,out,64,0);
    assert(mixer.fx_active>=1 && mixer.fx[mixer.fx_active-1].clip==&clips[FL_OPTIC1]);
    g.vm_seq=R99_SEQ_ITEM_LOOP;
    assert(tick_inspect(&g,true,false,false,false,1000));
    fl_test_mix(&mixer,out,4096,0);
    assert(mixer.inspect_active==1);
    tick_inspect(&g,true,false,false,false,1184);
    g.vm_seq=R99_SEQ_IDLE;
    tick_inspect(&g,true,false,false,false,1200);
    g.vm_seq=R99_SEQ_ITEM_LOOP_LAYER;
    tick_inspect(&g,true,false,false,false,1216);
    for (int i=0;i<113;i++) fl_test_mix(&mixer,out,4096,0);
    assert(mixer.inspect_active==1 && mixer.inspect[0].pos>462000);
    tick_inspect(&g,true,false,false,false,11484);
    g.vm_seq=R99_SEQ_IDLE;
    tick_inspect(&g,true,false,false,false,11500);
    assert(audio_rt.inspect_playing);
    fl_test_mix(&mixer,out,4096,0);
    assert(!mixer.inspect_active);
    tick_inspect(&g,true,false,false,false,11650);
    assert(!audio_rt.inspect_playing);
    const unsigned actions[] = {FL_DEPLOY, FL_OUT, FL_IN, FL_LOCK, FL_BACK, FL_FORWARD, FL_OPTIC1, FL_DROP};
    for (unsigned i = 0; i < sizeof(actions)/sizeof(actions[0]); ++i) {
        assert(r99_audio_fx(actions[i], 1));
        fl_test_mix(&mixer, out, 64, 0);
        assert(mixer.fx_active && mixer.fx[mixer.fx_active-1].clip == &clips[actions[i]]);
    }
    assert(r99_audio_trigger_inspect(1));
    fl_test_mix(&mixer, out, 64, 0);
    assert(mixer.inspect_active && mixer.inspect[0].clip == &clips[FL_CLIP_INSPECT]);
    assert(!mixer.active && !mixer.evo_active && !mixer.knockdown_active);
    flatline_audio_stop_inspect();
    fl_test_mix(&mixer, out, 64, 0);
    fl_test_mix(&mixer, out, 4096, 0);
    assert(!mixer.inspect_active);
    flatline_audio_hard_stop();
    fl_test_mix(&mixer, out, 64, 0);
    fl_test_mix(&mixer, out, 4096, 0);
    assert(!mixer.fx_active);
    /* Exercise R-99 gunfire state machine: zero-cushion single tap -> 960 RPM burst loop -> instant trigger-up -> rapid re-fire -> empty tail. */
    fl_test_timeline();
    assert(r99_test_load(path));
    fl_mixer_init(&mixer, &empty, FL_PRESET_REAL_LIVELY, 7);
    assert(r99_test_shot_timed_at(100, 49, true, 1.0f));
    fl_test_mix(&mixer, out, 2048, 200); /* zero-cushion: dispatches in first block! */
    assert(mixer.active == 1 && !mixer.r99_looping);
    /* Wait >250ms (single tap stays non-looping) then fire 5-round 960 RPM burst (62.5ms = 2756 frames). */
    for (int i = 0; i < 4; ++i) fl_test_mix(&mixer, out, 4096, 200 + (i + 1) * 4096);
    assert(!mixer.r99_looping);
    int64_t q = 22000;
    for (int i = 0; i < 5; ++i) {
        int64_t tq = q + i * 2756;
        assert(r99_test_shot_timed_at(tq, 48 - i, true, 2.0f + i * 0.0625f));
        fl_test_mix(&mixer, out, 2756, tq + 64);
    }
    assert(mixer.r99_looping && mixer.active >= 1);
    /* A 130ms server-tick jitter gap while holding trigger must NOT break the loop. */
    double pos_before_jitter = mixer.r99_loop_pos;
    double loop_len = (double)clips[FL_CLIP_SHOT_EXTRA_0].frames;
    fl_test_mix(&mixer, out, 2866, q + 4 * 2756 + 64 + 2866);
    fl_test_mix(&mixer, out, 2866, q + 4 * 2756 + 64 + 5732); /* 130ms elapsed */
    double adv1 = mixer.r99_loop_pos - pos_before_jitter;
    if (adv1 < 0.0) adv1 += loop_len;
    assert(mixer.r99_looping && adv1 > 4000.0);
    int64_t t_res = q + 4 * 2756 + 64 + 5732;
    assert(r99_test_shot_timed_at(t_res, 43, true, 2.38f));
    fl_test_mix(&mixer, out, 2756, t_res + 64);
    double adv2 = mixer.r99_loop_pos - pos_before_jitter;
    if (adv2 < 0.0) adv2 += loop_len;
    assert(mixer.r99_looping && adv2 > 7000.0);
    /* Releasing trigger (R99_TRIGGER_UP) must cut loop within ~40ms (zero extra phantom shot!). */
    int64_t t_rel = t_res + 64;
    assert(r99_test_trigger_up_at(t_rel));
    fl_test_mix(&mixer, out, 2048, t_rel + 2048); /* 46ms -> released cleanly into stop-tail */
    assert(!mixer.r99_looping && mixer.active >= 1);
    /* Rapid re-fire even just 20ms (882 frames) after trigger-up must start instantaneously (zero dedup drop, zero cushion pause!). */
    int64_t t_re = t_rel + 882;
    assert(r99_test_shot_timed_at(t_re, 42, true, 2.45f));
    fl_test_mix(&mixer, out, 1024, t_re + 64);
    assert(!mixer.r99_looping && mixer.burst_count == 1 && mixer.active >= 1);
    /* Trigger low-ammo countdown (rem=3..1) + netvar-driven R99_EMPTY_STOP guarantees empty_tail exactly once. */
    q = t_re + 30000;
    for (int rem = 3; rem >= 1; --rem) {
        int step = 3 - rem;
        int64_t tq = q + step * 2756;
        assert(r99_test_shot_timed_at(tq, rem, true, 5.0f + step * 0.0625f));
        fl_test_mix(&mixer, out, 2756, tq + 64);
    }
    assert(r99_test_empty_stop_at(q + 3 * 2756, true));
    fl_test_mix(&mixer, out, 512, q + 3 * 2756 + 64);
    assert(!mixer.r99_looping && mixer.active >= 1);
    unsigned empty_count = 0;
    for (unsigned i = 0; i < mixer.r99_empty_active; ++i)
        if (mixer.r99_empty[i].clip == &clips[FL_CLIP_LOWAMMO_TRIGGER]) ++empty_count;
    assert(empty_count == 1);
    /* Duplicate R99_EMPTY_STOP must be latched (no double empty clink). */
    assert(r99_test_empty_stop_at(q + 3 * 2756 + 200, true));
    fl_test_mix(&mixer, out, 512, q + 3 * 2756 + 512);
    unsigned empty_count2 = 0;
    for (unsigned i = 0; i < mixer.r99_empty_active; ++i)
        if (mixer.r99_empty[i].clip == &clips[FL_CLIP_LOWAMMO_TRIGGER]) ++empty_count2;
    assert(empty_count2 == 1);
    /* High-priority empty-mag clink MUST survive fl_mixer_stop_gunfire (e.g. instant weapon switch) and finish naturally! */
    fl_mixer_stop_gunfire(&mixer);
    fl_test_mix(&mixer, out, 2048, q + 3 * 2756 + 4096);
    unsigned survived_empty = 0;
    for (unsigned i = 0; i < mixer.r99_empty_active; ++i)
        if (mixer.r99_empty[i].clip == &clips[FL_CLIP_LOWAMMO_TRIGGER] && !mixer.r99_empty[i].fade_left) ++survived_empty;
    assert(survived_empty == 1);
    for (int i = 0; i < 16; ++i) fl_test_mix(&mixer, out, 4096, q + 3 * 2756 + 4096 + (i + 1) * 4096);
    assert(mixer.r99_empty_active == 0);
    /* Bunched final shot (<30ms after shot #49) must STILL emit high-priority empty clink (never dropped by close!). */
    int64_t q2 = q + 3 * 2756 + 90000;
    assert(r99_test_shot_timed_at(q2, 2, true, 7.0f));
    fl_test_mix(&mixer, out, 2756, q2 + 64);
    assert(r99_test_shot_timed_at(q2 + 2756, 1, true, 7.0625f));
    fl_test_mix(&mixer, out, 1024, q2 + 2756 + 64);
    assert(mixer.r99_looping);
    assert(r99_test_shot_timed_at(q2 + 2756 + 800, 0, true, 7.08f)); /* 18ms < 30ms! */
    fl_test_mix(&mixer, out, 512, q2 + 2756 + 864);
    assert(!mixer.r99_looping);
    unsigned bunched_empty = 0;
    for (unsigned i = 0; i < mixer.r99_empty_active; ++i)
        if (mixer.r99_empty[i].clip == &clips[FL_CLIP_LOWAMMO_TRIGGER] &&
            mixer.r99_empty[i].step < 1.01 && !mixer.r99_empty[i].fade_left) ++bunched_empty;
    assert(bunched_empty == 1);
    /* Single-tap low-ammo (rem=5..1) must emit crisp post-limiter rattle/pop/tick (never masked by shot0). */
    for (int i = 0; i < 16; ++i) fl_test_mix(&mixer, out, 4096, q2 + 2756 + 864 + (i + 1) * 4096);
    assert(mixer.r99_empty_active == 0);
    int64_t q3 = q2 + 90000;
    assert(r99_test_shot_timed_at(q3, 3, true, 9.0f));
    fl_test_mix(&mixer, out, 512, q3 + 64);
    assert(!mixer.r99_looping && mixer.r99_empty_active == 3);
    assert(!r99_test_load(NULL) && !r99_audio_is_ready());
    flatline_audio_get_diag(&status);
    assert(!status.r99_pack_loaded);
    puts("PASS R99 KSFX, optional packs, action allowlist, gunfire loop/tail/lowammo and dry mix");
    return 0;
}
