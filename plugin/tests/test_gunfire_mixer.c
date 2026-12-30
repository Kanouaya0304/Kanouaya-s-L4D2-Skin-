/* Included by the offline audio harness to share its validated pack and CHECK. */
static double render(FlGunfireMixer *m, unsigned frames) {
    double energy=0;
    while (frames) {
        float buf[512];
        unsigned n=frames>256 ? 256 : frames;
        fl_mixer_render(m,buf,n);
        for (unsigned i=0; i<2*n; ++i) {
            CHECK(isfinite(buf[i]) && fabsf(buf[i])<=.92f);
            energy+=(double)buf[i]*buf[i];
        }
        frames-=n;
    }
    return energy;
}

static void test_sequence(const FlAudioPack *pack, FlAudioPreset preset) {
    const float pitch[] = {.50f,.85f,.70f}, db[] = {.50f,.60f,.55f};
    const int pool = preset == FL_PRESET_REAL_RICH6 ? 6 : 3;
    FlGunfireMixer m;
    fl_mixer_init(&m,pack,preset,240);
    CHECK(m.gain==1.22f && m.prev_clip1==-1 && m.prev_clip2==-1 && !m.prev_st);
    unsigned used=0;
    double lo=1, hi=1;
    for (unsigned k=0;k<40;++k) {
        int last=m.prev_clip1, older=m.prev_clip2;
        int rem=39-(int)k;
        unsigned prior=m.active;
        fl_mixer_trigger_shot_ammo(&m,rem);
        int pick=m.prev_clip1;
        CHECK(m.state==FL_BURST_LOOP && m.burst_count==k+1 && m.prev_clip2==last);
        CHECK(pick>=0 && pick<pool && pick!=last && (pool==3 || pick!=older));
        used |= 1u<<pick;
        const FlVoice *v=&m.voices[prior];
        CHECK(v->track==FL_BODY && v->clip==&pack->clips[11+pick] && v->clip->frames==74970);
        CHECK(fabsf(m.prev_st)<=pitch[preset] && fabs(12*log2(v->step)-m.prev_st)<1e-6);
        CHECK(fabs(20*log10(v->gain))<=db[preset]+1e-5);
        lo=fmin(lo,v->step);
        hi=fmax(hi,v->step);
        CHECK(m.active==prior+1+(rem>=6 ? 0u : rem ? 3u : 4u));
        for (unsigned i=prior+1;i<m.active;++i) CHECK(m.voices[i].track==FL_LOWAMMO);
        if (!rem) CHECK(m.voices[m.active-1].clip==&pack->clips[FL_CLIP_LOWAMMO_TRIGGER]);
        unsigned fading=0;
        for (unsigned i=0;i<prior;++i) {
            if (m.voices[i].track!=FL_BODY) continue;
            ++fading;
            CHECK(m.voices[i].fade_left==28*FL_RATE/1000);
        }
        CHECK(fading==(k!=0));
        fl_mixer_notify_stop_hint(&m);
        CHECK(!v->fade_left && m.burst_count==k+1 && render(&m,5733)>0);
    }
    CHECK(used==(1u<<pool)-1 && lo<1 && hi>1 && !m.timeout_resets);
    render(&m,2*FL_RATE);
    CHECK(!m.active && m.state==FL_IDLE && render(&m,512)==0);
    fl_mixer_trigger_shot(&m);
    fl_mixer_set_preset(&m,(FlAudioPreset)((preset+1)%3));
    CHECK(m.state==FL_IDLE && !m.burst_count && m.prev_clip1==-1 && m.prev_clip2==-1 && !m.prev_st);
    CHECK(m.voices[0].fade_left==15*FL_RATE/1000);
    render(&m,661);
    CHECK(!m.active);
    printf("PASS preset %02d: 40 shots, %d variants, no repeats, pitch, gain, fades, cues\n",preset+1,pool);
}

static void test_bus(const FlAudioPack *pack) {
    FlGunfireMixer m;
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,1);
    fl_mixer_set_gain(&m,1);
    /* Linear pass-through for signals below the ceiling */
    float src1[1024]={.80f,-.80f,.125f,-.5f}, dst[(4+FL_LA_LEN)*2];
    FlClip clip1={(const unsigned char *)src1,512};
    m.voices[0]=(FlVoice){.clip=&clip1,.step=1,.gain=1};
    m.active=1;
    fl_mixer_render(&m,dst,4+FL_LA_LEN);
    CHECK(!memcmp(src1,dst+2*FL_LA_LEN,4*sizeof(float)));
    /* Lookahead peak protection: 5.0 spike is smoothly attenuated below 0.895 with L/R ratio preserved */
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,1);
    fl_mixer_set_gain(&m,1);
    float src2[1024]={0};
    src2[2*20]=5.0f; src2[2*20+1]=-2.5f;
    FlClip clip2={(const unsigned char *)src2,512};
    m.voices[0]=(FlVoice){.clip=&clip2,.step=1,.gain=1};
    m.active=1;
    float dst2[(256+FL_LA_LEN)*2];
    fl_mixer_render(&m,dst2,256+FL_LA_LEN);
    float sl=dst2[2*(20+FL_LA_LEN)], sr=dst2[2*(20+FL_LA_LEN)+1];
    CHECK(sl>.82f && sl<=.895f && fabsf(sr+0.5f*sl)<1e-6f);
    puts("PASS linear pass-through and zero-chatter 2.9ms lookahead peak protection");
}

static void test_lowammo(const FlAudioPack *pack) {
    FlGunfireMixer m;
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,7);
    fl_mixer_trigger_low_ammo_only(&m,6);
    fl_mixer_trigger_low_ammo_only(&m,-1);
    CHECK(m.active==0 && render(&m,1024)==0);
    double prev=0;
    for (int rem=5; rem>=0; --rem) {
        fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,7);
        fl_mixer_trigger_low_ammo_only(&m,rem);
        CHECK(m.active>=3);
        double e=render(&m,FL_RATE/5);
        CHECK(e>0);
        if (rem<5 && rem>0) CHECK(e>=prev*0.85);
        if (rem==0) CHECK(e>prev*1.2);
        prev=e;
    }
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,7);
    fl_mixer_trigger_shot_ammo(&m,0);
    CHECK(m.active==5);
    fl_mixer_hard_stop(&m);
    render(&m,661+FL_LA_LEN);
    CHECK(!m.active && render(&m,FL_RATE/4)==0);
    puts("PASS Apex 6-shot low-ammo progression (5..0), final trigger clink, and hard-stop");
}


static void test_evo_mixer(const FlAudioPack *pack) {
    FlGunfireMixer m, ref;
    float gun[1024], evo[1024], expected[1024];
    for (unsigned i=0; i<7; ++i) {
        fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,42);
        fl_mixer_trigger_evo(&m,i,1);
        CHECK(m.evo_active==1 && m.evo[0].track==FL_EVO && m.evo[0].step==1 && !m.evo[0].delay);
        fl_mixer_render_split(&m,gun,evo,512);
        CHECK(!memcmp(evo,pack->clips[17+i].pcm,sizeof(evo)));
        for (unsigned j=0;j<1024;++j) CHECK(!gun[j]);
        CHECK(render(&m,pack->clips[17+i].frames-512)>0 && !m.evo_active && m.state==FL_IDLE);
    }
    fl_mixer_trigger_shot_ammo(&m,0);
    ref=m;
    fl_mixer_trigger_evo(&m,7,1);
    fl_mixer_trigger_evo(&m,0,NAN);
    fl_mixer_trigger_evo(&m,0,INFINITY);
    fl_mixer_trigger_evo(&m,0,0);
    fl_mixer_trigger_evo(&m,0,-1);
    CHECK(!m.evo_active);
    fl_mixer_trigger_evo(&m,2,4);
    fl_mixer_trigger_evo(&m,3,.95f);
    CHECK(m.evo_active==2 && m.evo[0].gain==2 && m.evo[0].fade_left==3528 &&
          !m.evo[1].fade_left && m.evo[1].gain==.95f);
    CHECK(m.rng==ref.rng && m.prev_clip1==ref.prev_clip1 && m.prev_clip2==ref.prev_clip2 &&
          m.prev_st==ref.prev_st && m.burst_count==1 && m.state==FL_BURST_LOOP);
    for (int block=0;block<7;++block) {
        unsigned n=block==6 ? 456 : 512;
        fl_mixer_render_split(&m,gun,evo,n);
        fl_mixer_render(&ref,expected,n);
        CHECK(!memcmp(gun,expected,n*8));
        CHECK(m.evo_active==(block==6 ? 1u : 2u));
    }
    fl_mixer_stop_evo(&m);
    CHECK(m.evo[0].fade_left==1323 && m.burst_count==1);
    for (int k=0;k<3;++k) {
        fl_mixer_render_split(&m,gun,evo,512);
        fl_mixer_render(&ref,expected,512);
        CHECK(!memcmp(gun,expected,sizeof(gun)));
    }
    CHECK(!m.evo_active && m.active);
    for (int i=0;i<64;++i) fl_mixer_trigger_evo(&m,i%7,1);
    CHECK(m.evo_active==FL_MAX_VOICES && m.active==ref.active);
    fl_mixer_render_split(&m,gun,evo,512);
    fl_mixer_render(&ref,expected,512);
    CHECK(!memcmp(gun,expected,sizeof(gun)));
    render(&m,3528);
    CHECK(m.evo_active==1);
    fl_mixer_stop_gunfire(&m);
    CHECK(!m.evo[0].fade_left && m.state==FL_IDLE && !m.burst_count && !m.prev_st &&
          m.prev_clip1==-1 && m.prev_clip2==-1);
    render(&m,661);
    CHECK(!m.active && m.evo_active==1);
    fl_mixer_set_preset(&m,FL_PRESET_REAL_RICH6);
    CHECK(!m.evo[0].fade_left && render(&m,512)>0);
    fl_mixer_hard_stop(&m);
    CHECK(m.evo[0].fade_left==661);
    render(&m,661);
    CHECK(!m.evo_active);
    puts("PASS 7 EVO clips, 80/30/15ms fades, invalid gains, saturation, preset and bit-exact gun isolation");
}

static void test_inspect_mixer(const FlAudioPack *pack) {
    FlGunfireMixer m;
    float gun[1024], evo[1024], insp[1024];
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,231);
    fl_mixer_trigger_inspect(&m,NAN);
    fl_mixer_trigger_inspect(&m,INFINITY);
    fl_mixer_trigger_inspect(&m,0);
    CHECK(!m.inspect_active && pack->clips[FL_CLIP_INSPECT].frames==473340);
    fl_mixer_trigger_inspect(&m,1);
    fl_mixer_render_buses(&m,gun,evo,insp,512);
    CHECK(!memcmp(insp,pack->clips[24].pcm,sizeof(insp)));
    for (int i=0;i<1024;++i) CHECK(!gun[i] && !evo[i]);
    fl_mixer_trigger_inspect(&m,3);
    CHECK(m.inspect_active==2 && m.inspect[0].fade_left==1323 && m.inspect[1].gain==2);
    CHECK(render(&m,1322)>0 && m.inspect_active==2);
    render(&m,1);
    CHECK(m.inspect_active==1 && m.inspect[0].pos==1323);
    fl_mixer_trigger_evo(&m,0,1);
    fl_mixer_trigger_shot_ammo(&m,2);
    CHECK(m.inspect[0].fade_left==1102 && !m.evo[0].fade_left);
    render(&m,1101);
    CHECK(m.inspect_active==1);
    render(&m,1);
    CHECK(!m.inspect_active && m.active && m.evo_active);
    for (int i=0;i<10;++i) fl_mixer_trigger_inspect(&m,1);
    CHECK(m.inspect_active==4);
    fl_mixer_stop_inspect(&m);
    render(&m,1323);
    CHECK(!m.inspect_active && m.active && m.evo_active && !m.evo[0].fade_left);
    fl_mixer_trigger_inspect(&m,1);
    fl_mixer_stop_gunfire(&m);
    fl_mixer_render_split(&m,gun,evo,512);
    CHECK(m.inspect[0].pos==512 && !m.inspect[0].fade_left);
    fl_mixer_hard_stop(&m);
    CHECK(m.inspect[0].fade_left==661);
    render(&m,661);
    CHECK(!m.active && !m.inspect_active && !m.evo_active);
    fl_mixer_trigger_inspect(&m,1);
    render(&m,473339);
    CHECK(m.inspect_active);
    fl_mixer_render_buses(&m,gun,evo,insp,1);
    CHECK(!m.inspect_active && !insp[0] && !insp[1]);
    puts("PASS inspect: bus PCM, 4 voices, retrigger/stop 1323, shot 1102, global 661, natural tail");
}

static void test_knockdown_mixer(const FlAudioPack *pack) {
    FlGunfireMixer m;
    float gun[1024], evo[1024], insp[1024];
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,330);
    fl_mixer_trigger_knockdown(&m,NAN);
    fl_mixer_trigger_knockdown(&m,INFINITY);
    fl_mixer_trigger_knockdown(&m,0);
    CHECK(!m.knockdown_active);
    unsigned seen=0;
    int last=-1;
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,0x9E3779B9u);
    for (unsigned k=0;k<32;++k) {
        fl_mixer_trigger_knockdown(&m,1.25f);
        int idx=m.prev_knockdown;
        CHECK(idx>=0 && idx<FL_CLIP_KNOCKDOWN_COUNT && idx!=last);
        last=idx;
        seen |= 1u<<idx;
    }
    CHECK(seen==(1u<<FL_CLIP_KNOCKDOWN_COUNT)-1u && m.knockdown_active==8);
    fl_mixer_init(&m,pack,FL_PRESET_REAL_LIVELY,901);
    fl_mixer_trigger_knockdown(&m,1.25f);
    CHECK(m.knockdown_active==1 && m.knockdown[0].track==FL_KNOCKDOWN && m.knockdown[0].gain==1.25f);
    fl_mixer_render_buses(&m,gun,evo,insp,512);
    double e=0;
    for (int i=0;i<1024;++i) { CHECK(!gun[i] && !evo[i]); e += insp[i]*insp[i]; }
    CHECK(e>0);
    for (unsigned k=0;k<10;++k) fl_mixer_trigger_knockdown(&m,1.0f);
    CHECK(m.knockdown_active==8);
    fl_mixer_trigger_shot_ammo(&m,10);
    fl_mixer_stop_inspect(&m);
    fl_mixer_stop_evo(&m);
    for (unsigned i=0;i<m.knockdown_active;++i) CHECK(!m.knockdown[i].fade_left);
    fl_mixer_hard_stop(&m);
    for (unsigned i=0;i<m.knockdown_active;++i) CHECK(m.knockdown[i].fade_left==661);
    render(&m,661);
    CHECK(!m.knockdown_active && !m.active);
    puts("PASS knockdown: 4 variants, no immediate repeat, inspect bus, immune to shot/inspect/evo stop, global 661 fade");
}
