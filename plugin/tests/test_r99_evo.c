#define FL_AUDIO_TEST
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vfx_d3d9.c" // Exercise real pose code and the private R99 pack context.
#define VFX_D3D9_MOCK_ONLY
#define R99_AMMO_TEST
#include "test_vfx_d3d9.c"
#undef R99_AMMO_TEST
#undef VFX_D3D9_MOCK_ONLY
#include "ads_state.h"
#include "evo_state.h"
#include "r99_evo.h"
#include "r99_panel_anim_data.h"
#include "flatline_audio_wasapi.h"

static float mat_col_len(const float m[3][4], int col)
{
    return sqrtf(m[0][col]*m[0][col] + m[1][col]*m[1][col] + m[2][col]*m[2][col]);
}

static void tick_for(R99PanelState *ps, unsigned stage, float seconds)
{
    unsigned steps = (unsigned)(seconds * 60.0f + 0.5f);
    for (unsigned i = 0; i < steps; ++i)
        r99_panel_tick(ps, stage, 1.0f / 60.0f);
}

static void test_panels_stage0_and_transitions(void)
{
    R99PanelState ps;
    float local[R99_EVO_PANEL_COUNT][3][4];
    float rest[R99_EVO_PANEL_COUNT][3][4];

    /* 1. Stage 0 must equal exact MDL bind pose with unit scale. */
    r99_panel_reset(&ps, 0);
    r99_panel_eval_local(&ps, rest);
    for (unsigned i = 0; i < R99_EVO_PANEL_COUNT; ++i) {
        for (int r = 0; r < 3; ++r)
            assert(fabsf(rest[i][r][3] - r99_panel_bind_pos[i][r]) < 1e-5f);
        for (int c = 0; c < 3; ++c)
            assert(fabsf(mat_col_len(rest[i], c) - 1.0f) < 1e-4f);
    }

    /* 2. Promotion 0 -> 1 plays reactive_transition_blend_0 (21f @ 30fps = 0.667s).
       At t=0, tr0(0) + idle1(0) must cancel seamlessly back to Stage 0 bind pose! */
    r99_panel_on_stage(&ps, 0, 1);
    assert(ps.tr_kind == 0);
    r99_panel_eval_local(&ps, local);
    for (unsigned i = 0; i < R99_EVO_PANEL_COUNT; ++i)
        for (int r = 0; r < 3; ++r)
            assert(fabsf(local[i][r][3] - rest[i][r][3]) < 0.002f);

    /* Advance to peak of transition 0 (~0.333s = frame 10) -> panels pop outward > 0.20 in! */
    tick_for(&ps, 1, 0.333f);
    assert(ps.tr_kind == 0);
    r99_panel_eval_local(&ps, local);
    assert(local[11][0][3] - rest[11][0][3] > 0.20f); /* 01_L pops outward +X */

    /* Finish transition 0 -> settles cleanly into idle_reactive_1 (+0.11 in outward). */
    tick_for(&ps, 1, 0.45f);
    assert(ps.tr_kind == -1);
    r99_panel_eval_local(&ps, local);
    assert(local[0][0][3] - rest[0][0][3] > 0.05f);

    /* 3. Promotion 1 -> 2 plays reactive_transition_blend_1 (11f @ 30fps = 0.333s). */
    r99_panel_on_stage(&ps, 1, 2);
    assert(ps.tr_kind == 1);
    tick_for(&ps, 2, 0.45f);
    assert(ps.tr_kind == -1);
    r99_panel_eval_local(&ps, local);
    /* In Stage 2, P12_L (index 0) spreads backward by > 2.0 in and P05_L (index 7) shrinks to < 0.20! */
    assert(local[0][2][3] - rest[0][2][3] < -2.0f);
    assert(mat_col_len(local[7], 0) < 0.20f); /* P05_L shrunk/hidden in Stage 2! */

    /* 4. Promotion 2 -> 3 plays reactive_transition_blend_2 (26f @ 30fps = 0.833s).
       At t=0, P05_L multiplicative scale (idle3 * tr2) recovers cleanly without NaN/blowup! */
    r99_panel_on_stage(&ps, 2, 3);
    assert(ps.tr_kind == 2);
    r99_panel_eval_local(&ps, local);
    for (unsigned i = 0; i < R99_EVO_PANEL_COUNT; ++i)
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                assert(isfinite(local[i][r][c]));

    /* Advance through Stage 3 full 6s loop: verify P03_L (index 9) both hides (<0.15) and flashes (>0.85)! */
    tick_for(&ps, 3, 1.0f);
    assert(ps.tr_kind == -1);
    float p03_min_s = 99.0f, p03_max_s = 0.0f;
    float p12_max_tz = 0.0f;
    for (unsigned step = 0; step < 180; ++step) {
        r99_panel_tick(&ps, 3, 1.0f / 30.0f);
        r99_panel_eval_local(&ps, local);
        float s03 = mat_col_len(local[9], 0);
        if (s03 < p03_min_s) p03_min_s = s03;
        if (s03 > p03_max_s) p03_max_s = s03;
        float dz = fabsf(local[0][2][3] - rest[0][2][3]);
        if (dz > p12_max_tz) p12_max_tz = dz;
    }
    assert(p03_min_s < 0.15f && p03_max_s > 0.85f);
    assert(p12_max_tz > 4.0f);
    printf("PASS: 24-panel full TRS idle0..3 & transition_blend0..2 (P03 blink S=%.3f..%.3f, P12 |dZ|=%.2f in)\n",
           p03_min_s, p03_max_s, p12_max_tz);
}

static void test_emissive_and_vfx(void)
{
    R99PanelState ps;
    EvoState s = {0};
    const float base[]={0,1,2,6};
    r99_panel_reset(&ps,0);
    for(unsigned st=0;st<=3;st++) {
        s.stage=st;
        r99_panel_on_stage(&ps,ps.stage,st);
        assert(ps.emissive_cur==base[st] && r99_evo_emissive_scalar(&s,&ps)==base[st]);
        for(unsigned encore=0;encore<2;encore++) {
            evo_trigger_stage_fx(&s,encore?EVO_TRIGGER_ENCORE:EVO_TRIGGER_PULSE);
            for(unsigned i=0;i<90;i++) {
                r99_panel_tick(&ps,st,1.f/60);
                evo_tick(&s,1.f/60);
                assert(ps.emissive_cur==base[st] && r99_evo_emissive_scalar(&s,&ps)==base[st]);
                assert(r99_evo_flow_speed(&s)==1.f);
            }
        }
    }
    puts("PASS: immediate emissive 0/1/2/6, no breath, pulse or flow surge");

    R99VfxState v={0};
    R99FxFrame fx={0},world={0};
    for(unsigned stage=0;stage<=3;stage++) {
        r99_vfx_tick(&v,stage,0,false);
        r99_vfx_snapshot(&v,false,0,&fx);
        unsigned early=0;
        for(unsigned i=0;i<fx.count;i++) {
            unsigned part=fx.models[i].part;
            assert(part==9 || (part>=12 && part<=15) || part==17 || part==20);
            early|=1u<<part;
        }
        r99_vfx_tick(&v,stage,.125f,false);
        r99_vfx_snapshot(&v,false,0,&fx);
        r99_vfx_snapshot(&v,true,0,&world);
        assert(!fx.sprites.count && !world.sprites.count);
        if(!stage) { assert(!fx.count && !world.count); continue; }
        unsigned seen=early, shells=0;
        for(unsigned i=0;i<fx.count;i++) {
            R99FxModelInst *m=&fx.models[i];
            seen|=1u<<m->part;
            assert(m->mode==(m->part>=16?R99_FX_MODE_WPN_PBR:
                            m->part>=12?R99_FX_MODE_CUTOUT:R99_FX_MODE_TRANSPARENT));
            if(m->part==10) {
                const float gain[]={0,.0360828925f,.2056880731f,.6479350797f};
                for(unsigned j=0;j<3;j++) assert(fabsf(m->mod[j]-gain[stage])<1e-6f);
                assert(m->mod[3]>=.5f && m->mod[3]<=1);
            }
            if(m->part==9) {
                shells++;
                if(m->local[0][0]==1) {
                    assert(m->mod[0]==1 && m->mod[1]==1 && m->mod[2]==1 && m->mod[3]==1);
                }
            }
        }
        unsigned expected=(1u<<9)|(1u<<10)|(1u<<17)|(1u<<20);
        if(stage>=2) expected|=(1u<<18)|(1u<<21);
        if(stage==3) expected|=(1u<<16)|(1u<<19)|(15u<<12);
        assert(seen==expected && shells==(stage==3?2u:1u));
        for(unsigned i=0;i<world.count;i++) assert(world.models[i].part==9 || world.models[i].part>=16);
        // r99_s20_lvl3_base_mdl Lifespan Decay is EndCap-only (+0x58==1), so part 9 persists past 0.20s.
        r99_vfx_tick(&v,stage,.24f,false);
        r99_vfx_snapshot(&v,false,0,&fx);
        unsigned persist_shells=0;
        for(unsigned i=0;i<fx.count;i++) if(fx.models[i].part==9) persist_shells++;
        assert(persist_shells==(stage==3?2u:1u));
    }
    unsigned rises=0;
    bool lit=fx.models[1].mod[3]>.6f;
    float cycle[120],color[3];
    memcpy(color,fx.models[1].mod,sizeof(color));
    for(unsigned i=0;i<240;i++) {
        r99_vfx_tick(&v,3,.005f,false);
        r99_vfx_snapshot(&v,false,0,&fx);
        assert(fx.models[0].part==9 && fx.models[0].local[0][0]==1.f && fx.models[0].mod[3]==1.f);
        assert(fx.models[1].part==9 && fx.models[1].local[0][0]==1.08f);
        float a=fx.models[1].mod[3];
        assert(a>=.5f && a<=.7f && !memcmp(color,fx.models[1].mod,sizeof(color)));
        if(i<120) cycle[i]=a;
        else assert(fabsf(a-cycle[i-120])<1e-5f);
        bool next=a>.6f;
        rises+=next&&!lit; lit=next;
        if(i==119) assert(rises==3);
    }
    assert(rises==6);
    r99_vfx_tick(&v,3,0,true);
    R99FxFrame initial={0};
    r99_vfx_snapshot(&v,false,0,&initial);
    unsigned left=0,right=0;
    for(unsigned i=0;i<initial.sprites.count;i++) {
        const R99FxSprite *p=&initial.sprites.items[i];
        if(p->type!=R99_SQUARE) continue;
        if(p->pos[0]>0) left++; else right++;
        float green=powf((179.f/255+.055f)/1.055f,2.4f)*(1-v.burst_color);
        assert(fabsf(p->col[1]-2*green)<1e-5f && p->col[3]==0);
    }
    assert(left==16 && right==16 && initial.sprites.count==32);
    for(unsigned i=0;i<initial.count;i++) assert(initial.models[i].part!=11);

    r99_vfx_tick(&v,3,.01f,false);
    r99_vfx_snapshot(&v,false,0,&fx);
    assert(fx.dlight.radius==50 && fx.dlight.pos[0]==0 && fx.dlight.pos[1]==3 && fx.dlight.pos[2]==5);
    assert(fx.dlight.col[2]>fx.dlight.col[1] && fx.dlight.col[1]>fx.dlight.col[0] && fx.dlight.col[0]>0);
    float blue=powf((249.f/255+.055f)/1.055f,2.4f);
    assert(fabsf(fx.dlight.col[2]-blue*(.5f+.5f*.726636f*.005f/.093502f))<1e-6f);
    unsigned types=0,squares=0;
    for(unsigned i=0;i<fx.count;i++) assert(fx.models[i].part!=11);
    for(unsigned i=0;i<fx.sprites.count;i++) {
        R99FxSprite *p=&fx.sprites.items[i];
        types|=1u<<p->type;
        assert(p->type!=R99_LIGHT);
        if(p->type==R99_SQUARE) {
            ++squares;
            float r0=initial.sprites.items[i].width;
            assert(r0>=.01f && r0<=.2f && p->width>=r0 && p->width<=2*r0 && p->height==p->width);
            assert(p->col[3]==1);
        } else if(p->type==R99_LINE) {
            assert(p->height>=.5f && p->height<=2 && p->width<=.5f*p->height && p->col[3]==1);
        } else if(p->type==R99_GLOW) {
            assert(p->height==9 && p->trail_dir[2]==70 && p->trail_dir[1]==0);
            assert(p->col[3]>=25.f/255 && p->col[3]<=50.f/255);
            bool found=false;
            for(unsigned j=0;j<v.count;j++) {
                const R99Particle *g=&v.pool[j];
                if(g->vy!=-50 || g->y!=p->pos[0]) continue;
                assert(p->trail_dir[0]==(g->vx>0?-50.f:50.f));
                assert(p->pos[0]==g->y && p->pos[1]==g->z && p->pos[2]==g->x);
                float u=g->age/g->life;
                float rad=g->radius*(1-u)/(1-.037765f);
                assert(fabsf(2*p->width-rad)<1e-5f && p->col[3]==g->alpha);
                found=true;
            }
            assert(found);
        }
        for(unsigned j=0;j<3;j++) assert(p->col[j]>=0 && p->col[j]<=4);
    }
    assert(types==((1u<<R99_SQUARE)|(1u<<R99_LINE)) && squares==32);
    r99_vfx_tick(&v,3,.024f,false);
    r99_vfx_snapshot(&v,false,0,&fx);
    bool dark_panel=false;
    for(unsigned i=0;i<fx.count;i++) {
        const R99FxModelInst *m=&fx.models[i];
        if(m->part==11) assert(m->mod[0]!=0);
        if((m->part==12||m->part==13)&&m->mod[0]==0) dark_panel=true;
    }
    assert(dark_panel);
    r99_vfx_tick(&v,3,.029f,false);
    r99_vfx_snapshot(&v,false,0,&fx);
    unsigned mask=0;
    for(unsigned i=0;i<fx.count;i++) {
        R99FxModelInst *m=&fx.models[i];
        if(m->part==11 && m->mode==R99_FX_MODE_CUTOUT) mask|=m->mod[0]==0?1:2;
        if(fabsf(m->local[0][1])>.0001f) {
            if(m->mode==R99_FX_MODE_CUTOUT && m->mod[0]==0) { assert(m->part==12 || m->part==13); mask|=4; }
            if(m->mode==R99_FX_MODE_WPN_PBR) { assert(m->part>=16 && m->part<=18); mask|=8; }
        }
    }
    assert(mask==15);
    r99_vfx_snapshot(&v,true,0,&world);
    unsigned world_parts=0;
    for(unsigned i=0;i<world.count;i++) {
        const R99FxModelInst *m=&world.models[i];
        world_parts|=1u<<m->part;
        if(m->part==10) assert(fabsf(m->mod[0]-1.44f)<1e-6f);
        if(m->part==12 || m->part==14) assert(m->mod[0]==2.25f && m->mod[3]==1);
    }
    assert((world_parts & ((1u<<10)|(1u<<12)|(1u<<14)))==((1u<<10)|(1u<<12)|(1u<<14)));
    assert(world.sprites.count==0);
    r99_vfx_snapshot(&v,false,1,&fx);
    bool ads_black=false;
    for(unsigned i=0;i<fx.count;i++) {
        const R99FxModelInst *m=&fx.models[i];
        if(m->part==11 && m->mod[0]==0) {
            assert(m->mode==R99_FX_MODE_CUTOUT && m->mod[1]==0 && m->mod[2]==0);
            assert(m->local[0][0]==1.01f && fabsf(m->local[0][3])>=.3f && fabsf(m->local[0][3])<=.6f);
            ads_black=true;
        }
    }
    assert(ads_black);
    r99_vfx_tick(&v,3,.15f,false);
    r99_vfx_snapshot(&v,false,0,&fx);
    for(unsigned j=0;j<3;j++) assert(fx.dlight.col[j]==0);
    puts("PASS: 16+16 squares, trails, stationary glow, dlight on at 10 ms / off at 213 ms");
    r99_vfx_tick(&v,3,.5f,false);
    r99_vfx_snapshot(&v,false,0,&fx);
    assert(!fx.sprites.count);
    r99_vfx_tick(&v,0,0,false);
    r99_vfx_snapshot(&v,false,0,&fx);
    assert(!fx.count && !fx.sprites.count);
    puts("PASS: R99 efct stages, persistent base, 3 pulses, 1P/3P burst, ADS and reset");
}

static void test_particle_streams(void)
{
    R99VfxState a={.run_seed=41},b={.run_seed=41},c={.run_seed=42};
    for(unsigned stage=0;stage<=3;stage++) {
        for(unsigned k=0;k<8;k++) {
            r99_vfx_tick(&a,stage,1.f/60,!k && stage);
            r99_vfx_tick(&b,stage,1.f/60,!k && stage);
            r99_vfx_tick(&c,stage,1.f/60,!k && stage);
            assert(a.run_seed==41 && c.run_seed==42 && a.count==b.count);
            assert(!memcmp(a.pool,b.pool,a.count*sizeof(R99Particle)));
            if(stage && k==2) {
                R99FxFrame x,y;
                r99_vfx_snapshot(&a,false,0,&x);
                r99_vfx_snapshot(&c,false,0,&y);
                const R99FxModelInst *m=NULL,*n=NULL;
                for(unsigned j=0;j<x.count;j++) if(x.models[j].part==12 && !x.models[j].mod[0]) m=x.models+j;
                for(unsigned j=0;j<y.count;j++) if(y.models[j].part==12 && !y.models[j].mod[0]) n=y.models+j;
                assert(m && n && memcmp(m->local,n->local,sizeof(m->local)));
                assert(m->use_particle_basis && n->use_particle_basis);
                assert(!x.models[0].use_particle_basis);
                r99_vfx_snapshot(&a,true,0,&x);
                for(unsigned l=0;l<x.count;l++)assert(!x.models[l].use_particle_basis);
            }
        }
    }
    puts("PASS: reproducible per-run model transforms, independent seeds across resets");
}
static void test_stage_streams(void)
{
    R99PanelState panels;
    r99_panel_reset(&panels,0);
    R99VfxState a={0},b={0};
    float previous[3]={0};
    for(unsigned st=1;st<=3;st++) {
        r99_panel_tick(&panels,st,.25f);
        assert(panels.tr_kind==(int)st-1 && panels.tr_time==0);
        r99_vfx_tick(&a,st,0,true);
        r99_vfx_tick(&b,st,0,true);
        for(unsigned k=0;k<5;k++) {
            if(k) {
                r99_vfx_tick(&a,st,.0625f,false);
                r99_vfx_tick(&b,st,.0625f,false);
            }
            assert(a.count==b.count);
            R99FxFrame frame;
            r99_vfx_snapshot(&a,false,0,&frame);
            unsigned sides=0;
            for(unsigned n=0;n<frame.sprites.count;n++) {
                const R99FxSprite *s=&frame.sprites.items[n];
                if(s->type!=R99_GLOW) continue;
                assert(s->height==9 && s->trail_dir[2]==70);
                assert(s->trail_dir[0]==(s->pos[0]>0?-50.f:50.f));
                sides|=s->pos[0]>0?1u:2u;
            }
            assert(sides==(k?3u:0u));
            unsigned glows=0;
            for(unsigned i=0;i<a.count;i++) {
                const R99Particle *p=&a.pool[i];
                assert(p->life==b.pool[i].life && p->x==b.pool[i].x);
                if(p->vy!=-50 || p->age!=0) continue;
                unsigned side=p->vx>0?1:2;
                assert(p->y==(side==1?10.5f:-1.f)-5.5f*(k-1)/8 && p->z==7);
                if(k==1) {
                    if(st>1) assert(fabsf(previous[side]-p->x)>.01f);
                    previous[side]=p->x;
                }
                glows|=side;
            }
            assert(glows==(k?3u:0u));
        }
    }
    puts("PASS: stage clock, reproducible independent streams and CP2 -> CP1 glow positions");
}

static void test_continuous_births(void)
{
    const unsigned rates[]={20,30,60,144};
    for(unsigned r=0;r<4;r++) {
        R99VfxState v={0};
        R99FxFrame f;
        unsigned first=0,seen=0;
        for(unsigned k=0;k<=rates[r];k++) {
            r99_vfx_tick(&v,1,1.f/rates[r],k==0);
            r99_vfx_snapshot(&v,false,0,&f);
            for(unsigned i=0;i<f.count;i++) {
                const R99FxModelInst *m=f.models+i;
                if(m->mode!=R99_FX_MODE_CUTOUT || m->mod[0]!=0) continue;
                assert(k && k*1.0/rates[r]<.4);
                if(m->part==11) assert(k*16>=rates[r]);
                if(!seen++) first=k;
            }
            if(k*1.0/rates[r]>=.4) assert(f.sprites.count==0);
        }
        assert(seen && first==(rates[r]+29)/30);
        r99_vfx_tick(&v,1,0,true);
        r99_vfx_tick(&v,1,.08f,false);
        r99_vfx_tick(&v,1,.01f,true);
        r99_vfx_snapshot(&v,false,0,&f);
        assert(f.sprites.count==32);
        for(unsigned i=0;i<f.count;i++) assert(f.models[i].mode!=R99_FX_MODE_CUTOUT);
        r99_vfx_tick(&v,1,4,false);
        r99_vfx_snapshot(&v,false,0,&f);
        assert(!f.sprites.count && !v.bursting);
    }
    puts("PASS: OP27 at 20/30/60/144 Hz, burst restart and long pause");
}

static void test_fx_copy(void)
{
    R99FxFrame src={0},dst={0};
    const unsigned n[]={0,1,R99_MAX_MODELS,3,0};
    for(unsigned j=0;j<5;j++) {
        memset(&src,0,sizeof(src));
        src.count=n[j];
        src.sprites.count=j==2?R99_MAX_SPRITES:n[j];
        src.time=(float)j;
        src.dlight.radius=50.f;
        for(unsigned i=0;i<src.count;i++) src.models[i].part=(uint8_t)(i+1);
        for(unsigned i=0;i<src.sprites.count;i++) src.sprites.items[i].width=(float)(i+1);
        r99_copy_fx(&dst,&src);
        assert(dst.count==src.count && dst.sprites.count==src.sprites.count);
        assert(dst.time==src.time && dst.dlight.radius==src.dlight.radius);
        assert(!memcmp(dst.models,src.models,src.count*sizeof(*src.models)));
        assert(!memcmp(dst.sprites.items,src.sprites.items,src.sprites.count*sizeof(*src.sprites.items)));
    }
    puts("PASS FX snapshot copy: empty, live, full, shrinking and reset");
}

static void test_pose(void)
{
    KMATHeader legacy_pack={.version=1,.bone_count=28,.chunk_count=45};
    assert(r99_pack_skins(&legacy_pack)==1);
    legacy_pack.chunk_count=64;
    assert(!r99_pack_skins(&legacy_pack));
    legacy_pack.version=2;
    assert(r99_pack_skins(&legacy_pack)==2);
    legacy_pack.chunk_count=45;
    assert(!r99_pack_skins(&legacy_pack));
    legacy_pack.version=3;
    legacy_pack.chunk_count=R99_KMAT_CHUNKS;
    assert(r99_pack_skins(&legacy_pack)==2);
    active_pack=&r99_pbr;
    wcscpy(r99_pbr.path,L"../release_v1/bin/neko/plugins/kanouaya_r99/renderer/kanouaya_r99_pbr.kmat");
    assert(pbr_load()==S_OK && r99_pbr.stats.skin_count==2 && r99_pbr.has_cro);
    assert(r99_pbr.header.version==3 && r99_pbr.header.chunk_count==R99_KMAT_CHUNKS);
    unsigned pos=sizeof(KMATHeader)+28*sizeof(KMATBone);
    for(unsigned i=0;i<R99_KMAT_CHUNKS;i++) {
        KMATChunk c;
        assert(pos+sizeof(c)<=r99_pbr.size);
        memcpy(&c,r99_pbr.data+pos,sizeof(c));
        assert(c.id==i && pbr_shape(&c));
        if((i>=45 && i<=58) || (i>=64 && i<=67)) {
            assert(pbr_tex_slot(i)==(i>=64 ? i-27 : i-22));
            unsigned size=0;
            for(unsigned mip=0;mip<c.b;mip++) {
                unsigned w=c.a>>mip,h=r99_tex_heights[i]>>mip;
                size+=4*(w?w:1)*(h?h:1);
            }
            assert(c.raw_size==size);
        }
        pos+=sizeof(c)+c.comp_size;
    }
    assert(pos==r99_pbr.size);
    const float root[1][3][4]={{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};
    PBRFrameSnapshot world={0};
    assert(!r99_pbr_pose(&world,root,NULL,true,0));
    r99_pbr.stats.world_ready=true;
    for(unsigned skin=0;skin<2;skin++) for(unsigned optic=0;optic<3;optic++) {
        world.skin_variant=skin;
        assert(r99_pbr_pose(&world,root,NULL,true,optic));
        assert(world.active && world.world && world.r99 && world.optic==optic);
        assert(r99_skin(&world)==skin && !world.has_ammo && !world.shell_count);
    }
    r99_pbr.stats.world_ready=false;
    puts("PASS R99 world pose preserves both material and FX selectors across three optics");
    free(r99_pbr.data);
    r99_pbr.data=NULL;
    active_pack=&flatline_pbr;
    float bones[92][3][4]={[65]={{0,-1,0,11},{1,0,0,-27},{0,0,1,30}}};
    R99PanelState ps;
    r99_panel_reset(&ps,0);
    for(unsigned stage=0;stage<=3;stage++) {
        if(stage) r99_panel_on_stage(&ps,stage-1,stage);
        tick_for(&ps,stage,.2f);
        float local[24][3][4];
        r99_panel_eval_local(&ps,local);
        PBRFrameSnapshot legacy={0},native={0};
        assert(r99_pbr_pose(&legacy,bones,local,false,0));
        r99_apply_panels(bones,local);
        assert(r99_pbr_pose(&native,bones,NULL,false,0));
        for(unsigned i=1;i<=24;i++) for(unsigned r=0;r<3;r++) for(unsigned c=0;c<4;c++)
            assert(fabsf(legacy.bones[i][r][c]-native.bones[i][r][c])<1e-5f);
    }
    puts("PASS: 24 native panel transforms match legacy PBR pose across stages 0-3");
}

static void test_r99_evo_audio_pack(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    assert(fseek(f, 0, SEEK_END) == 0);
    long sz = ftell(f);
    assert(sz > 0);
    rewind(f);
    void *buf = malloc((size_t)sz);
    assert(buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);

    FlAudioPack pack = {0};
    assert(r99_pack_parse(buf, (size_t)sz, &pack));
    assert(!memcmp(buf, "KNR99S04", 8));
    for (unsigned i = 0; i < FL_R99_EVO_ATK_COUNT; ++i)
        assert(pack.clips[FL_R99_EVO_ATK_FIRST + i].frames > 0);
    for (unsigned i = 0; i < FL_R99_EVO_TAIL_COUNT; ++i)
        assert(pack.clips[FL_R99_EVO_TAIL_FIRST + i].frames > 44100 * 4);

    FlGunfireMixer m;
    fl_mixer_init(&m, &pack, FL_PRESET_REAL_LIVELY, 12345u);
    fl_mixer_trigger_r99_evo_from(&m, &pack, 4, 4, 1.0f); /* Phase 3 variant 01 */
    assert(m.evo_active == 2);
    float gun[512 * 2], evo[512 * 2], insp[512 * 2];
    float evo_pk = 0.0f, gun_pk = 0.0f;
    for (int block = 0; block < 20; ++block) {
        fl_mixer_render_buses(&m, gun, evo, insp, 512);
        for (int i = 0; i < 1024; ++i) {
            if (fabsf(evo[i]) > evo_pk) evo_pk = fabsf(evo[i]);
            if (fabsf(gun[i]) > gun_pk) gun_pk = fabsf(gun[i]);
        }
    }
    assert(evo_pk > 0.10f && gun_pk == 0.0f); /* Strictly on independent evo bus! */
    free(buf);
    printf("PASS: KNR99S04 13 evo clips parsed & routed to independent evo bus (evo_pk=%.3f, gun_pk=%.3f)\n",
           evo_pk, gun_pk);
}

static void test_material_clock(void)
{
    R99VfxState v={0};
    R99FxFrame a,b;
    r99_vfx_tick(&v,0,0,false);
    for(int i=0;i<180;i++) r99_vfx_tick(&v,i/60,1.f/60,i%60==0 && i>0);
    r99_vfx_snapshot(&v,false,0,&a);
    assert(fabsf(a.time-3.f)<1e-6f && v.time<1);
    for(int i=0;i<8;i++) {
        r99_vfx_snapshot(&v,i%2,0,&b);
        assert(a.time==b.time);
    }
    r99_vfx_tick(&v,3,1.f/60,true);
    r99_vfx_snapshot(&v,false,0,&a);
    assert(fabsf(a.time-181.f/60)<1e-6f && v.time==0);
    r99_vfx_tick(&v,3,1,false);
    r99_vfx_tick(&v,3,NAN,false);
    r99_vfx_tick(&v,3,-1,false);
    r99_vfx_snapshot(&v,true,0,&b);
    assert(a.time==b.time);
    puts("PASS: R99 shared material clock");
}

static unsigned instances(const R99FxFrame *f,unsigned part,unsigned mode)
{
    unsigned count=0;
    for(unsigned i=0;i<f->count;i++)
        if(f->models[i].part==part && f->models[i].mode==mode) count++;
    return count;
}

static void test_rt01(void)
{
    R99VfxState v={0};
    R99FxFrame f,w;
    static const float intensity[]={0,1.5f,4,10};
    for(unsigned st=0;st<=3;st++) {
        EvoState e={.stage=st};
        assert(r99_evo_emissive_scalar_skin(&e,NULL,1)==intensity[st]);
        r99_vfx_tick_skin(&v,st,1,0,false);
        r99_vfx_snapshot(&v,false,0,&f);
        r99_vfx_snapshot(&v,true,0,&w);
        if(!st) { assert(!f.count && !w.count); continue; }
        assert(instances(&f,22,R99_FX_MODE_G2_TRANSPARENT)==2);
        assert(instances(&w,22,R99_FX_MODE_G2_TRANSPARENT)==2);
        assert(instances(&f,10,R99_FX_MODE_G2_TRANSPARENT)==(st==2));
        assert(instances(&f,24,R99_FX_MODE_G2_OPAQUE)==(st==3));
        assert(instances(&f,23,R99_FX_MODE_HEX)==1);
        assert(instances(&w,23,R99_FX_MODE_HEX)==(st>=2));
        assert(instances(&w,9,R99_FX_MODE_TRANSPARENT)==(st==2));
        assert(!instances(&f,9,R99_FX_MODE_TRANSPARENT));
        r99_vfx_tick_skin(&v,st,1,.065f,false);
        r99_vfx_snapshot(&v,false,0,&f);
        r99_vfx_snapshot(&v,true,0,&w);
        assert(instances(&f,10,R99_FX_MODE_TRANSPARENT_RT)==2);
        assert(instances(&w,26,R99_FX_MODE_HEX)==(st==3));
        unsigned seen=0;
        for(unsigned i=0;i<f.count;i++) {
            R99FxModelInst *m=&f.models[i];
            if(m->part==10) assert(m->exposure_half);
            if(m->part==24) assert(m->exposure_half && m->local[1][3]==.04f);
            if(m->part<25) continue;
            assert(m->mode==R99_FX_MODE_HEX && !m->exposure_half);
            float x=m->local[2][3],y=m->local[0][3],z=m->local[1][3];
            assert(m->local[0][0]==1 && m->local[1][1]==1 && m->local[2][2]==1);
            if(m->part==26) { assert(x>=0 && x<=10 && y==0 && z==0); seen|=1; }
            else if(y==-2) { assert(x>=3.5f && x<=10 && z==0); seen|=2; }
            else {
                assert(x>=0 && x<=3 && fabsf(z)<=.5f && (y==0 || y==-1.8f));
                seen|=y==0?4:8;
            }
        }
        assert(seen==(st==3?15u:st==2?3u:0u));
    }
    r99_vfx_tick_skin(&v,3,1,0,true);
    r99_vfx_tick_skin(&v,3,1,.04f,false);
    r99_vfx_snapshot(&v,false,0,&f);
    r99_vfx_snapshot(&v,true,0,&w);
    assert(f.count<R99_MAX_MODELS && f.sprites.count && f.dlight.col[0]>f.dlight.col[1]);
    assert(instances(&f,10,R99_FX_MODE_G2_OPAQUE)==1);
    assert(instances(&w,11,R99_FX_MODE_CUTOUT)==1 && !w.sprites.count);
    assert(instances(&f,25,R99_FX_MODE_HEX)>=3);
    r99_vfx_tick_skin(&v,3,1,.12f,false);
    r99_vfx_snapshot(&v,false,0,&f);
    assert(!f.dlight.col[0] && instances(&f,22,R99_FX_MODE_G2_TRANSPARENT)==2);
    r99_vfx_tick(&v,3,0,false);
    r99_vfx_snapshot(&v,false,0,&f);
    assert(!v.skin && !v.bursting && !f.sprites.count && instances(&f,9,R99_FX_MODE_TRANSPARENT)==2);
    for(unsigned i=0;i<f.count;i++) assert(f.models[i].part<22);
    r99_vfx_tick(&v,3,0,true);
    r99_vfx_tick_skin(&v,3,1,0,false);
    r99_vfx_snapshot(&v,false,0,&f);
    assert(!v.bursting && !f.sprites.count && instances(&f,23,R99_FX_MODE_HEX)==1);
    for(unsigned level=1;level<=3;level++) {
        static const float half_period[]={0,.2f,.04f,.02f};
        r99_vfx_tick_skin(&v,level,1,0,false);
        for(unsigned k=0;k<3;k++) {
            if(k) r99_vfx_tick_skin(&v,level,1,half_period[level],false);
            r99_vfx_snapshot(&v,false,0,&f);
            for(unsigned j=0;j<f.count;j++) {
                const R99FxModelInst *m=&f.models[j];
                if(m->part==23) {
                    float expected=k==0?(level==3?1.f:50.f/255.f):k==1?1.f:.6f;
                    assert(fabsf(m->mod[3]-expected)<1e-5f);
                }
                if(m->part==22) {
                    float expected=(220.f/255.f)*(k?.9f+.05f*(float)v.time:1.f);
                    assert(fabsf(m->mod[3]-expected)<1e-5f);
                }
            }
        }
    }
    puts("PASS rt01 emission, OP33, roots, G2, Hex offsets, burst, dlight and skin reset");
}

static void test_r99_ammo_display(void)
{
    const int cases[][4]={
        {50,50,50,0},{31,0,31,0},{30,50,30,1},{17,50,17,1},{16,50,16,2},
        {1,50,1,2},{0,50,0,2},{-1,50,0,2},{110,120,99,0},{60,120,60,0},
        {26,-1,26,1},{1,1,1,0},{9,27,9,2},{10,27,10,1}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        const int *v=cases[i];
        PBRFrameSnapshot s={.ammo_clip=v[0],.ammo_max=v[1]};
        PBRAmmoDisplay a=r99_ammo_display(&s);
        assert(a.clip==v[2] && a.lights==5 && a.tier==v[3]);
    }
    puts("PASS R99 ammo: clip, capacity, tiers, five lights");
}

static void test_panel_retract(void)
{
    R99PanelState p;
    float old[24][3][4],now[24][3][4],rest[24][3][4];
    r99_panel_reset(&p,0);
    r99_panel_eval_local(&p,rest);
    for(unsigned k=1;k<=3;k++)for(int mid=0;mid<=1;mid++){
        r99_panel_reset(&p,k-mid);
        r99_panel_tick(&p,k,0);
        r99_panel_tick(&p,k,.18f);
        r99_panel_eval_local(&p,old);
        r99_panel_tick(&p,0,.016f);
        r99_panel_eval_local(&p,now);
        assert(!memcmp(now,old,sizeof(old)));
        r99_panel_tick(&p,0,.125f);
        r99_panel_eval_local(&p,now);
        assert(memcmp(now,old,sizeof(old)) && memcmp(now,rest,sizeof(rest)));
        for(int i=0;i<24;i++)for(int j=0;j<3;j++)
            assert(fabsf(now[i][j][3]-.5f*(old[i][j][3]+rest[i][j][3]))<1.e-5f);
        r99_panel_tick(&p,0,.125f);
        r99_panel_eval_local(&p,now);
        assert(!memcmp(now,rest,sizeof(now)));
    }
    puts("PASS 24 panels retract from idle and mid-transition stages 1/2/3 to bind");
}

int main(int argc, char **argv)
{
    test_panel_retract();
    test_r99_ammo_display();
    test_r99_ammo_gpu();
    test_rt01();
    assert(r99_exposure_scalar((float[]){4,4,4})==4);
    assert(r99_exposure_scalar((float[]){1,2,3})==1);
    assert(r99_exposure_scalar((float[]){NAN,NAN,NAN})==1);
    assert(r99_exposure_scalar((float[]){0,0,0})==1);
    R99FxModelInst ex={.mode=R99_FX_MODE_TRANSPARENT};
    assert(r99_emission_response(&ex,.25f)==.25f && r99_emission_response(&ex,4)==4);
    assert(r99_emission_response(&ex,0)==1 && r99_emission_response(&ex,INFINITY)==1);
    ex.exposure_half=1;
    assert(r99_emission_response(&ex,.25f)==.5f && r99_emission_response(&ex,4)==2);
    ex.exposure_half=0; ex.mode=R99_FX_MODE_HEX;
    assert(r99_emission_response(&ex,.25f)==1 && r99_emission_response(&ex,4)==1);
    puts("PASS VM exposure scalar, invalid inputs, resident, FRONT and Hex");
    const char *ksfx = argc > 1 ? argv[1]
        : "f:/Gemini/l4d2_apex_r99_reactive/release_v1/bin/neko/plugins/kanouaya_r99/audio/kanouaya_r99_sfx.ksfx";
    test_panels_stage0_and_transitions();
    test_emissive_and_vfx();
    test_particle_streams();
    assert(r99_vm_body_emission(0)==0);
    for (unsigned i=0; i<=EVO_MAX_STAGE; ++i) {
        EvoState state = {.stage=i};
        float scalar = r99_evo_emissive_scalar(&state, NULL);
        assert(r99_vm_body_layer(scalar)==(i==3 ? r99_vm_body_emission(6) : 0.f));
    }
    assert(fabsf(r99_vm_body_emission(1)-.022034f)<2e-6f);
    assert(fabsf(r99_vm_body_emission(2)-.101240f)<2e-6f);
    assert(fabsf(r99_vm_body_emission(6)-1.103289f)<2e-6f);
    test_material_clock();
    test_stage_streams();
    test_continuous_births();
    test_fx_copy();
    test_pose();
    test_r99_evo_audio_pack(ksfx);
    printf("PASS: test_r99_evo\n");
    return 0;
}
