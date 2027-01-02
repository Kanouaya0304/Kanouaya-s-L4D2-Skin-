#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>

#include "ads_state.h"
#include "sdk_offsets.h"
#include "vfx_d3d9.h"
#include "pbr_surfaces.h"
#ifndef R99_AMMO_TEST
#include "shell_eject_assets.h"
#endif
#include "vfx_textures_dds.h"
#include "vfx_muzzle_assets.h"
#include "r99_muzzle_assets.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void finite_vertices(const VfxVertex *vertices, unsigned count, unsigned capacity)
{
    assert(count <= capacity && count % 3 == 0);
    for (unsigned i = 0; i < count; ++i) {
        const VfxVertex *v = &vertices[i];
        for (unsigned j = 0; j < 3; ++j)
            assert(isfinite(v->pos[j]));
        for (unsigned j = 0; j < 4; ++j)
            assert(isfinite(v->uv[j]) && isfinite(v->parm[j]) && isfinite(v->col[j]));
    }
}

#ifndef VFX_D3D9_MOCK_ONLY
static VfxSimBatch geom;

static void attach(VfxSimInput *in, unsigned i)
{
    // Local +X points along world +Y. Each port has a distinct world origin.
    const float mat[3][4] = {{0, -1, 0, (float)i * 2}, {1, 0, 0, 10}, {0, 0, 1, 2}};
    in->attachments[i].valid = true;
    memcpy(in->attachments[i].mat, mat, sizeof(mat));
}

static float midpoint(const VfxVertex *verts, unsigned a, unsigned b, unsigned axis)
{
    return (verts[a].pos[axis] + verts[b].pos[axis]) * 0.5f;
}

static float half_width(const VfxVertex *a, const VfxVertex *b)
{
    const float x = a->pos[0] - b->pos[0], y = a->pos[1] - b->pos[1], z = a->pos[2] - b->pos[2];
    return 0.5f * sqrtf(x * x + y * y + z * z);
}

static float fork_random(uint32_t seed);

static void test_plumes(void)
{
    VfxSimInput in = {.burst_active=true,.cam_origin={-12,1,6},.cam_forward={1,0,0}};
    unsigned samples=0;
    double mean=0;
    for (unsigned skin=0;skin<4;++skin) {
        in.skin_variant=skin;
        in.burst_is_levelup=skin&1;
        in.ads_eased=skin/3.f;
        in.arc_event=421+skin;
        for (unsigned port=0;port<6;++port) {
            attach(&in,port);
            const uint32_t stream=(port+1u)*0x9e3779b9u ^ in.arc_event*0x85ebca6bu;
            float life[25];
            unsigned seq[25], deck[]={0,1,2};
            for (unsigned k=0;k<25;k+=3) {
                unsigned j=(unsigned)(fork_random(stream+7*k+3)*3);
                unsigned tmp=deck[2]; deck[2]=deck[j]; deck[j]=tmp;
                if (fork_random(stream+7*k+6)<.5f) {
                    tmp=deck[1]; deck[1]=deck[0]; deck[0]=tmp;
                }
                for (unsigned n=0;n<3 && k+n<25;++n) seq[k+n]=deck[n];
            }
            for (unsigned k=0;k<25;++k) {
                const float u=fork_random(stream+7u*k);
                life[k]=.12f+.03f*powf(u,5);
                mean+=life[k];
                ++samples;
            }
            for (unsigned ms=0;ms<650;++ms) {
                in.burst_age=(ms+.5f)*.001f;
                vfx_sim_build(&in,&geom);
                finite_vertices(geom.plume,geom.plume_count,MAX_PLUME_VERTS);
                unsigned i=0;
                for (unsigned k=0;k<25;++k) {
                    const float t=(in.burst_age-k*.02f)/life[k];
                    if (t<=0 || t>=1) continue;
                    assert(i+6<=geom.plume_count);
                    const VfxVertex *v=geom.plume+i;
                    unsigned right=seq[k]==2;
                    assert(fabsf(v[0].uv[0]-(.001f+.5f*right))<1e-6f);
                    const float dx=midpoint(v,0,1,0)-port*2.f;
                    const float dz=midpoint(v,0,1,2)-2;
                    const float y=midpoint(v,0,1,1);
                    assert(fabsf(hypotf(dx,dz)-.6f)<1e-5f);
                    assert(fabsf(y-(skin<2?9.4f:9.5f))<1e-5f);
                    assert(fabsf(midpoint(v,2,5,1)-y-5)<1e-5f);
                    for (unsigned axis=0;axis<3;axis+=2)
                        assert(fabsf(midpoint(v,2,5,axis)-midpoint(v,0,1,axis))<1e-5f);
                    const float width=half_width(v,v+1);
                    assert(width>=.24999f && width<=.50001f);
                    assert(fabsf(2*width-(.5f+.5f*fork_random(stream+7u*k+2u)))<1e-5f);
                    assert(fabsf(half_width(v+2,v+5)-width)<1e-5f);
                    const float expected=fminf(1,(1-t)/.621236f);
                    for (unsigned j=0;j<6;++j) {
                        assert(fabsf(v[j].col[3]-expected)<2e-6f);
                        assert(v[j].parm[1]==in.ads_eased && v[j].parm[2]==(in.burst_is_levelup?.40f:.33f));
                        assert(v[j].uv[0]>0 && v[j].uv[0]<1);
                    }
                    i+=6;
                }
                assert(geom.plume_count==i && i<=48);
            }
            in.attachments[port].valid=false;
        }
    }
    assert(mean/samples>.123 && mean/samples<.127);
    for (unsigned i=0;i<6;++i) attach(&in,i);
    in.burst_age=.11f;
    vfx_sim_build(&in,&geom);
    assert(geom.plume_count==36*6);
    VfxVertex original[36*6];
    memcpy(original,geom.plume,sizeof original);
    in.cam_origin[2]=-20;
    vfx_sim_build(&in,&geom);
    assert(geom.plume_count==216 && memcmp(original,geom.plume,sizeof original));
    for(unsigned i=0;i<216;i+=6)
        for(unsigned j=0;j<3;++j)
            assert(fabsf(midpoint(original+i,0,1,j)-midpoint(geom.plume+i,0,1,j))<1e-5f);
    printf("PASS plume: 4 skins x 6 ports x 25 births, mean %.6fs, 5-unit strips, linear fade, camera-facing width\n",mean/samples);
}

enum { SEGMENTS = 14, ARC_VERTS = 12 * SEGMENTS,
       RIM_ARC = 0, VERTICAL_ARC, SMALL_TOP_ARC, IDLE_ARC_COUNT };

static void check_electric_vertex(const VfxVertex *v, float kind, float energy)
{
    assert(v->col[0] == 152.0f / 255.0f && v->col[1] == 125.0f / 255.0f && v->col[2] == 1);
    assert(v->col[3] >= 0.0f && v->col[3] <= 1.0f && (!kind || v->col[3] > 0));
    assert((kind ? v->parm[1] == 0 : (v->parm[1]>=0 && v->parm[1]<=1)) && v->parm[3] == kind && v->parm[2] == energy);
}

static void bolt_center(const VfxVertex *bolt, unsigned index, unsigned port,
                        float *depth, float *up, float *fwd)
{
    const unsigned a = index == SEGMENTS ? ARC_VERTS - 7 : 12 * index + 1;
    const unsigned b = a;
    const float local_y = port * 2.0f - midpoint(bolt, a, b, 0);
    const float local_z = midpoint(bolt, a, b, 2) - 2.0f;
    const bool swapped = port < 6 && (port & 1u) != 0;
    *depth = midpoint(bolt, a, b, 1) - 10.0f;
    *up = swapped ? local_z : local_y;
    *fwd = swapped ? local_y : local_z;
}

static float check_bolt_strip(const VfxVertex *bolt, unsigned segments, float energy)
{
    const unsigned count = segments * 12;
    finite_vertices(bolt,count,count);
    float width=0;
    for(unsigned i=0;i<count;++i){
        check_electric_vertex(bolt+i,0,energy);
        assert(!memcmp(bolt[i].parm,bolt[0].parm,sizeof bolt[0].parm));
    }
    for(unsigned i=0;i<=segments;i++){
        unsigned a=i==segments?count-10:i*12;
        const VfxVertex *lo=bolt+a, *mid=lo+(i==segments?3:1), *hi=lo+(i==segments?9:7);
        assert(mid->uv[0]==.5f && lo->uv[0]>=0 && lo->uv[0]<=.5f && hi->uv[0]>=.5f && hi->uv[0]<=1);
        assert(mid->uv[1]==lo->uv[1] && mid->uv[1]==hi->uv[1]);
        float w=2*fmaxf(half_width(lo,mid),half_width(mid,hi));
        if(!i) width=w;
        assert(fabsf(w-width)<1e-5f);
        assert(fabsf(half_width(lo,hi)-width*(hi->uv[0]-lo->uv[0]))<1e-5f);
        float opacity=bolt[segments*6].col[3]*fminf(1,fminf(i,segments-i)/4);
        assert(lo->col[3]==opacity && hi->col[3]==opacity && mid->col[3]==opacity);
        if(i==segments) break;
        assert(!memcmp(lo+1,lo+6,sizeof(*lo)) && !memcmp(lo+5,lo+8,sizeof(*lo)));
        for(unsigned k=0;k<12;k+=6){
            assert(!memcmp(lo+k+2,lo+k+3,sizeof(*lo)));
            assert(!memcmp(lo+k+1,lo+k+4,sizeof(*lo)));
            if(i+1<segments){
                assert(!memcmp(lo+k+2,lo+k+12,sizeof(*lo)));
                assert(!memcmp(lo+k+5,lo+k+13,sizeof(*lo)));
            }
        }
        if(!(i&1)){
            const VfxVertex *end=i+2==segments?bolt+count-7:mid+24;
            float dv=2*half_width(mid,end)*(energy==2.85f?.2f:.3f);
            assert(fabsf(end->uv[1]-mid->uv[1]-dv)<1e-5f);
            assert(fabsf(lo[5].uv[1]-mid->uv[1]-.5f*dv)<1e-5f);
        }
    }
    assert(bolt[segments*6].col[3]>0);
    return width;
}

static float expected_rope_alpha(float age, float scale)
{
    const float u = age / scale;
    if (u < .033281f) return u / .033281f;
    if (u <= .128368f) return 1;
    if (u <= .179081f) return 1 - .857477f * (u - .128368f) / .050713f;
    if (u <= .383518f) return .142523f - .086448f * (u - .179081f) / .204437f;
    return .056075f * (1-u) / .616482f;
}

static void test_idle_curve(void)
{
    VfxSimInput in = {.stage = 1, .cam_origin = {-12, 1, 6}, .cam_forward = {1, 0, 0}};
    attach(&in, 0);
    float birth = -1;
    float prev = 0;
    for (unsigned step = 0; step <= 2100; ++step) {
        in.time_sec = step * .001f;
        vfx_sim_build(&in, &geom);
        const float a = geom.ribbon_count ? geom.ribbon[84].col[3] : 0;
        if (step && prev < .001f && a > prev) {
            birth = in.time_sec - .0232967f * a;
            break;
        }
        prev = a;
    }
    assert(birth >= 0);

    for (unsigned ms = 1; ms < 1200; ++ms) {
        const float age = ms * 0.001f;
        in.time_sec = birth + age;
        vfx_sim_build(&in, &geom);
        if (ms > 700) { assert(!geom.ribbon_count); continue; }
        if (ms == 700 && !geom.ribbon_count) continue;
        assert(geom.ribbon_count == ARC_VERTS);
        assert(fabsf(geom.ribbon[84].col[3] - expected_rope_alpha(age, .7f)) < 5e-5f);
        assert(fabsf(geom.ribbon[84].parm[1]-fmaxf(0,expected_rope_alpha(age,.3f)))<5e-5f);
        if(ms>300) assert(geom.ribbon[84].parm[1]==0);
        float f = age / 2;
        const float pulse = f < .187005f ? f/.187005f : (1-f)/.812995f;
        assert(fabsf(2*fmaxf(half_width(geom.ribbon,geom.ribbon+1),half_width(geom.ribbon+1,geom.ribbon+7)) - .5f*(.3f+1.2f*pulse)) < 1e-5f);
    }
}

static void check_arc(const VfxVertex *bolt, unsigned port, unsigned kind, bool kill)
{
    const bool rim = kind == RIM_ARC, top = kind == SMALL_TOP_ARC;
    const float width = check_bolt_strip(bolt, SEGMENTS, kill ? 2.85f : rim ? 2.35f : top ? 2.40f : 2.45f);
    assert(width >= (kill?.29999f:.14999f) && width <= (kill?1.00001f:.75001f));
    for (unsigned i = 0; i < 8; ++i) {
        float x, up, fwd;
        bolt_center(bolt, i*2, port, &x, &up, &fwd);
        const float t = (i+1) * .7853981634f, c = cosf(t), s = sinf(t);
        const float ex = kill ? -c : rim ? -.5f : top ? -.5f*c : -.5f-s;
        const float eu = kill ? s : rim ? -c : top ? .5f*s : c;
        const float ef = rim ? ((port & 1) ? s : -s) : 0;
        const float tolerance = kill ? 1e-5f : .20001f;
        assert(fabsf(x-ex) < tolerance && fabsf(up-eu) < tolerance && fabsf(fwd-ef) < tolerance);
    }
}

static void test_arc_clocks(void)
{
    VfxSimInput in = {.stage=3, .cam_origin={-12,1,6}, .cam_forward={1,0,0}};
    attach(&in, 6);
    for (unsigned skin=0; skin<4; ++skin) {
        in.skin_variant=skin;
        float prev=-1, last=-1, shortest=2, longest=0;
        unsigned samples=0;
        for (unsigned frame=0; frame<13000; ++frame) {
            in.time_sec=frame*.01f;
            vfx_sim_build(&in,&geom);
            if (!geom.ribbon_count) continue;
            assert(geom.ribbon_count==ARC_VERTS);
            const float phase=geom.ribbon[0].parm[0];
            if (phase==prev) continue;
            if (last>0) { // frame zero may already be inside an idle cycle
                const float dt=in.time_sec-last;
                assert(dt >= (skin<2 ? .5f : 1.5f)-.0101f && dt<=1.8101f);
                shortest=fminf(shortest,dt);
                longest=fmaxf(longest,dt);
                ++samples;
            }
            last=in.time_sec;
            prev=phase;
        }
        assert(samples>=64 && longest-shortest > (skin<2 ? 1.f : .2f));
    }
    in.attachments[6].valid=false;
    attach(&in,0);
    in.burst_active=true;
    in.burst_age=.55f;
    in.arc_event=123;
    vfx_sim_build(&in,&geom);
    assert(geom.ribbon_count==ARC_VERTS && geom.fork_count>0);
    VfxVertex first[ARC_VERTS], forks[120];
    const unsigned n=geom.fork_count;
    assert(n<=120);
    memcpy(first,geom.ribbon,sizeof first);
    memcpy(forks,geom.fork,n*sizeof(*forks));
    in.arc_event=456;
    vfx_sim_build(&in,&geom);
    assert(geom.ribbon_count==ARC_VERTS && memcmp(first,geom.ribbon,sizeof first));
    assert(geom.fork_count==n && !memcmp(forks,geom.fork,n*sizeof(*forks)));
    in.arc_event=123;
    vfx_sim_build(&in,&geom);
    assert(geom.ribbon_count==ARC_VERTS && !memcmp(first,geom.ribbon,sizeof first));
    puts("PASS 4 skin clocks across block boundaries, event replay and fork isolation");
}

static void test_geometry(void)
{

    VfxSimInput in = {.cam_origin = {-12, 1, 6}, .cam_forward = {1, 0, 0}};
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port) {
            const unsigned glow_count = (port == 4 || port == 5) && stage != 2 ? 0 : 6;
            unsigned expected_arcs = 0;
            if ((stage == 1 && port < 4) || (stage >= 2 && port < 6))
                expected_arcs |= 1u << VERTICAL_ARC;
            if (stage == 3 && port < 4)
                expected_arcs |= 1u << RIM_ARC;
            if (stage == 3 && port >= 6 && port != 7)
                expected_arcs |= 1u << SMALL_TOP_ARC;

            unsigned seen = 0, previous = 0, measured = 0, completed = 0;
            unsigned full_steps[IDLE_ARC_COUNT] = {0};
            float started[IDLE_ARC_COUNT] = {-1, -1, -1};
            attach(&in, port);
            for (unsigned step = 0; step <= 1600; ++step) {
                in.time_sec = step * 0.005f;
                vfx_sim_build(&in, &geom);
                assert(geom.glow_count == glow_count && !geom.plume_count && !geom.fork_count);
                if (glow_count)
                    assert(fabsf(midpoint(geom.glow, 0, 5, 1) - 10.0f) < 1e-5f);
                if (!expected_arcs)
                    assert(!geom.ribbon_count);
                unsigned active = 0, full = 0;
                assert(geom.ribbon_count % ARC_VERTS == 0);
                for (unsigned i = 0; i < geom.ribbon_count; i += ARC_VERTS) {
                    const VfxVertex *bolt = geom.ribbon + i;
                    const float energy = bolt[0].parm[2];
                    const unsigned kind = energy == 2.35f ? RIM_ARC :
                                          energy == 2.40f ? SMALL_TOP_ARC : VERTICAL_ARC;
                    const unsigned bit = 1u << kind;
                    const float alpha = bolt[84].col[3];
                    assert((expected_arcs & bit) && !(active & bit));
                    check_arc(bolt, port, kind, false);
                    active |= bit;
                    if (alpha == 1.0f)
                        full |= bit;
                }
                seen |= active;
                for (unsigned kind = 0; kind < IDLE_ARC_COUNT; ++kind) {
                    const unsigned bit = 1u << kind;
                    if ((full & bit) && !(previous & bit) && step > 0) {
                        if (started[kind] >= 0.0f) {
                            const float dt = in.time_sec - started[kind];
                            assert(dt >= (kind == SMALL_TOP_ARC ? .5f : 1.2f) - .0051f);
                            assert(dt <= (kind == RIM_ARC ? 1.6f : 1.8f) + .0051f);
                            measured |= bit;
                        }
                        started[kind] = in.time_sec;
                        full_steps[kind] = 0;
                    } else if (!(full & bit) && (previous & bit) && started[kind] >= 0) {
                        assert(full_steps[kind] >= 13 && full_steps[kind] <= 14);
                        completed |= bit;
                    }
                    if (full & bit) ++full_steps[kind];
                }
                previous = full;
            }
            assert(seen == expected_arcs && measured == expected_arcs && completed == expected_arcs);
            in.attachments[port].valid = false;
        }
    }

    for (unsigned skin=0; skin<4; ++skin) {
        VfxSimInput other = {.skin_variant=skin, .stage=2, .cam_origin={-12,1,6}};
        attach(&other,4);
        attach(&other,5);
        vfx_sim_build(&other,&geom);
        assert(geom.glow_count==12);
        other.stage=3;
        vfx_sim_build(&other,&geom);
        assert(!geom.glow_count);
        assert(vfx_shell_base_energy(&other)==(skin==0?3.f:1.f));
        attach(&other,0);
        vfx_sim_build(&other,&geom);
        assert(geom.glow_count==6);
        other.burst_active=true;
        other.burst_age=.15f;
        vfx_sim_build(&other,&geom);
        assert(geom.glow_count==6 && geom.plume_count && geom.ribbon_count);
    }
    in.time_sec = 1.17f;
    attach(&in, 0);
    vfx_sim_build(&in, &geom);
    const float alpha = geom.glow[0].col[3];
    in.ads_eased = 1;
    vfx_sim_build(&in, &geom);
    assert(fabsf(geom.glow[0].col[3] - alpha * 0.35f) < 1e-6f);
    assert(fabsf(midpoint(geom.glow, 0, 5, 1) - 10.0f) < 1e-5f);
    in.attachments[0].mat[0][0] = NAN;
    vfx_sim_build(&in, &geom);
    assert(!geom.glow_count && !geom.plume_count && !geom.ribbon_count && !geom.fork_count);
    attach(&in, 0);
    in.time_sec = INFINITY;
    vfx_sim_build(&in, &geom);
    assert(!geom.glow_count && !geom.plume_count && !geom.ribbon_count && !geom.fork_count);
    for (unsigned skin = 0; skin < 4; ++skin) {
        VfxSimInput full = {.stage=3, .skin_variant=skin, .cam_origin={-12,1,6}};
        attach(&full, 7);
        for (unsigned frame=0; frame<300; ++frame) {
            full.time_sec = frame / 60.0f;
            vfx_sim_build(&full, &geom);
            assert(geom.glow_count == 6 && geom.glow[0].col[3] > 0 && !geom.ribbon_count);
        }
    }
    puts("PASS idle lightning: vertical arches, Stage 3 rear base rim arcs and five small top vent rings; right top 01 retains glow only,"
         " 700/300 ms dual opacity, variable restart intervals, per-port phases, centered glow and no top arcs in Stages 0-2");
}

static void check_kill_fork(const VfxVertex *fork, unsigned port, unsigned *frames)
{
    const float depth = midpoint(fork, 0, 5, 1) - 10.0f;
    const float radial_x = midpoint(fork, 0, 5, 0) - port * 2.0f;
    const float radial_z = midpoint(fork, 0, 5, 2) - 2.0f;
    const float radius = half_width(fork, fork + 1);
    const unsigned tile_x = fork[0].uv[0] > 0.5f, tile_y = fork[0].uv[1] > 0.5f;
    assert(sqrtf(depth*depth+radial_x*radial_x+radial_z*radial_z)<=.10001f);
    assert(fabsf(radius-1)<1e-5f);
    *frames |= 1u << (tile_x + 2 * tile_y);
    for (unsigned j = 0; j < 6; ++j) {
        check_electric_vertex(fork + j, 1, 2.45f);
        assert(fork[j].uv[0] >= tile_x * 0.5f + 0.015f && fork[j].uv[0] <= tile_x * 0.5f + 0.485f);
        assert(fork[j].uv[1] >= tile_y * 0.5f + 0.015f && fork[j].uv[1] <= tile_y * 0.5f + 0.485f);
    }
}

static float fork_random(uint32_t seed)
{
    seed = (seed ^ (seed >> 16)) * 0x85ebca6bu;
    seed = (seed ^ (seed >> 13)) * 0xc2b2ae35u;
    return ((seed ^ (seed >> 16)) >> 8) / 16777216.0f;
}

static float expected_fork_alpha(float u)
{
    if (u < .023772f) return .990654f * u / .023772f;
    if (u < .144216f) return .990654f - .457944f * (u - .023772f) / .120444f;
    if (u < .488114f) return .532710f - .362149f * (u - .144216f) / .343898f;
    return .002336f + .168225f * (1-u) / .511886f;
}

static void check_kill_port(VfxSimInput *in, unsigned port, unsigned *frames)
{

    const bool top = port >= 6;
    const unsigned sweep_ms = top ? 2751 : 1300;
    const float initial_time = in->time_sec;
    bool saw_top_idle = false;
    unsigned seen_forks = 0, resets = 0;
    float cycle = 0, prior_phase = -1;
    attach(in, port);
    for (unsigned ms = 0; ms < sweep_ms; ++ms) {
        in->burst_age = (ms + 0.5f) * 0.001f;
        if (top)
            in->time_sec = initial_time + in->burst_age;
        vfx_sim_build(in, &geom);
        if (top) {
            assert(!geom.fork_count);
            if (ms < 1000 || in->stage < 3 || port == 7)
                assert(!geom.ribbon_count);
            else if (geom.ribbon_count) {
                assert(geom.ribbon_count == ARC_VERTS);
                check_arc(geom.ribbon, port, SMALL_TOP_ARC, false);
                saw_top_idle = true;
            }
            continue;
        }
        const float age = in->burst_age;
        if (age < 1) {
            assert(geom.ribbon_count == ARC_VERTS);
            check_arc(geom.ribbon, port, VERTICAL_ARC, true);
            // Detect a new generation by its UV phase, not by an alpha drop:
            // the first sampled point of a flash may already exceed the last tail.
            if (prior_phase >= 0 && prior_phase != geom.ribbon[0].parm[0]) {
                assert(geom.ribbon[84].col[3] <= .043f);
                const float start = age - geom.ribbon[84].col[3] * .0232967f;
                assert(start-cycle >= .29999f && start-cycle <= .50001f);
                cycle = start;
                ++resets;
            }
            prior_phase = geom.ribbon[0].parm[0];
            assert(fabsf(geom.ribbon[84].parm[1]-fmaxf(0,expected_rope_alpha(age-cycle,.3f)))<5e-5f);
            assert(fabsf(geom.ribbon[84].col[3] - expected_rope_alpha(age-cycle, .7f)) < 2e-5f);
        }
        unsigned verts = 0;
        const uint32_t surge_seed = 0xb76445d9u + port * 0x9e3779b9u + 0x1000193u;
        float birth = 0;
        unsigned k = 0;
        for (; birth < 1 && k < 20; ++k) {
            const uint32_t seed = surge_seed + 0x42c66047u + k * 0x9e3779b9u;
            const float life = .20f + .10f * fork_random(seed);
            const float elapsed = age - birth;
            birth += 1.0f / (10 + 10 * fork_random(seed + 1u));
            if (elapsed <= 0 || elapsed >= life)
                continue;
            assert(verts + 6 <= geom.fork_count);
            const VfxVertex *fork = geom.fork + verts;
            check_kill_fork(fork, port, frames);
            const unsigned frame = (fork[0].uv[0] > 0.5f) + 2u * (fork[0].uv[1] > 0.5f);
            assert(frame == (unsigned)(3.0f * fork_random(seed + 2u)));
            assert(fabsf(fork[0].col[3] - expected_fork_alpha(elapsed / life)) < 1e-5f);
            seen_forks |= 1u << k;
            verts += 6;
        }
        assert(geom.fork_count == verts && k >= 10 && k <= 20);
        if (ms == 1299) assert(seen_forks == (1u << k) - 1u && !verts);
    }

    if (!top) assert(resets >= 1 && resets <= 3);
    assert(saw_top_idle == (top && port != 7 && in->stage == 3));
    in->time_sec = initial_time;
    in->burst_age = 1.30f;
    vfx_sim_build(in, &geom);
    assert(!geom.fork_count);
    if (top) {
        if (in->stage < 3 || port == 7)
            assert(!geom.ribbon_count);
        else if (geom.ribbon_count) {
            assert(geom.ribbon_count == ARC_VERTS);
            check_arc(geom.ribbon, port, SMALL_TOP_ARC, false);
        }
    }
    in->attachments[port].valid = false;
}

static void test_kill_lightning(void)
{
    VfxSimInput in = {.time_sec = 1.17f, .cam_origin = {-12, 1, 6}, .burst_active = true};
    unsigned frames = 0;
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port)
            check_kill_port(&in, port, &frames);
    }
    assert(frames == 0x7);
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&in, i);
    for (unsigned variant = 0; variant < 2; ++variant) {
        in.burst_is_levelup = variant != 0;
        in.burst_age = 0.42f;
        in.ads_eased = 0;
        vfx_sim_build(&in, &geom);
        assert(geom.ribbon_count == 6 * ARC_VERTS && geom.fork_count >= 6 * 6);
        const float arc = geom.ribbon[84].col[3], fork = geom.fork[0].col[3];
        in.ads_eased = 1;
        vfx_sim_build(&in, &geom);
        assert(fabsf(geom.ribbon[84].col[3] - arc * 0.35f) < 1e-6f);
        assert(fabsf(geom.fork[0].col[3] - fork * 0.35f) < 1e-6f);
    }
    puts("PASS kill/evolution: 300-500 ms restarts within 1 s strike, 10-20 Hz forks with independent tails;"
         " top vents return to Stage 3 idle rings only at/after 1000 ms");
}

static void test_independent_ports(void)
{
    VfxSimInput in = {.stage = 3, .cam_origin = {-12, 1, 6}};
    VfxVertex ribbons[(6 * 2 + 6) * ARC_VERTS], forks[6 * 7 * 6];
    for (unsigned ms = 0; ms <= 10750; ms += 5) {
        in.burst_active = ms >= 8000;
        in.time_sec = ms * 0.001f;
        in.burst_age = in.time_sec - 8.0f;
        unsigned ribbon_count = 0, fork_count = 0;
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port) {
            attach(&in, port);
            vfx_sim_build(&in, &geom);
            assert(geom.ribbon_count <= (port < 6 ? 2 : 1) * ARC_VERTS);
            assert(geom.fork_count <= (port < 6 ? 7 : 0) * 6);
            assert(ribbon_count + geom.ribbon_count <= sizeof(ribbons) / sizeof(*ribbons));
            assert(fork_count + geom.fork_count <= sizeof(forks) / sizeof(*forks));
            memcpy(ribbons + ribbon_count, geom.ribbon, geom.ribbon_count * sizeof(*ribbons));
            memcpy(forks + fork_count, geom.fork, geom.fork_count * sizeof(*forks));
            ribbon_count += geom.ribbon_count;
            fork_count += geom.fork_count;
            in.attachments[port].valid = false;
        }
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port)
            attach(&in, port);
        vfx_sim_build(&in, &geom);
        assert(geom.ribbon_count == ribbon_count && !memcmp(geom.ribbon, ribbons, ribbon_count * sizeof(*ribbons)));
        assert(geom.fork_count == fork_count && !memcmp(geom.fork, forks, fork_count * sizeof(*forks)));
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port)
            in.attachments[port].valid = false;
    }
    puts("PASS all 12 ports: combined ribbons and forks byte-match isolated ports in Stage 3 idle, burst and recovery");
}

#endif

typedef struct MockDevice MockDevice;
enum { TEXTURE, VS, PS, DECL, VB, STATE, RESOURCE_COUNT };

typedef union {
    IDirect3DTexture9 tex;
    IDirect3DVertexShader9 vs;
    IDirect3DPixelShader9 ps;
    IDirect3DVertexDeclaration9 decl;
    IDirect3DVertexBuffer9 vb;
    IDirect3DIndexBuffer9 ib;
    IDirect3DStateBlock9 state;
} MockInterface;

typedef struct {
    MockInterface iface;
    MockDevice *dev;
    unsigned kind, texture, level;
    D3DPOOL pool;
    unsigned pitch, rows, row_bytes, offset, size;
    unsigned char *data;
} MockResource;

struct MockDevice {
    IDirect3DDevice9 iface;
    IDirect3DDevice9Vtbl table;
    unsigned refs, created[RESOURCE_COUNT], live[RESOURCE_COUNT];
    unsigned uploads[VFX_TEX_COUNT], pool_attempts[3], default_textures, updates;
    unsigned muzzle_uploads[3], muzzle_pool_attempts[3], r99_muzzle_pool_attempts[3];
    unsigned locks, captures, applies, draws, next_vertex, expected_vertices;
    unsigned reset_calls, overlay_reset_calls;
    unsigned draw_texture, noise_texture, draw_shader, draw_pass, draw_mask;
    unsigned gpu_reads;
    bool counter, pistol, r99_first;
    bool reject_managed, reject_draw, reject_reset, captured;
    HRESULT gpu_read_result;
    float gpu_vp[16], expected_vp[16];
    void (*inspect_vertices)(const VfxVertex *, unsigned);
    DWORD states[256], saved_states[256], sampler[3][16];
    D3DVIEWPORT9 viewport;
};

static MockResource *resource(MockDevice *d, unsigned kind)
{
    MockResource *r = calloc(1, sizeof(*r));
    assert(r);
    r->kind = kind;
    r->dev = d;
    ++d->created[kind];
    ++d->live[kind];
    return r;
}

static ULONG free_resource(MockResource *r)
{
    assert(r->dev->live[r->kind] > 0);
    --r->dev->live[r->kind];
    if (r->kind == TEXTURE && r->pool == D3DPOOL_DEFAULT)
        --r->dev->default_textures;
    free(r->data);
    free(r);
    return 0;
}

#define MOCK_RELEASE(name, type) \
    static ULONG STDMETHODCALLTYPE name(type *p) { return free_resource((MockResource *)p); }
MOCK_RELEASE(tex_release, IDirect3DTexture9)
MOCK_RELEASE(vs_release, IDirect3DVertexShader9)
MOCK_RELEASE(ps_release, IDirect3DPixelShader9)
MOCK_RELEASE(decl_release, IDirect3DVertexDeclaration9)
MOCK_RELEASE(vb_release, IDirect3DVertexBuffer9)
MOCK_RELEASE(state_release, IDirect3DStateBlock9)
#undef MOCK_RELEASE

static HRESULT STDMETHODCALLTYPE tex_lock(IDirect3DTexture9 *tex, UINT level, D3DLOCKED_RECT *rect,
                                          const RECT *subrect, DWORD flags)
{
    MockResource *r = (MockResource *)tex;
    assert(!subrect && !flags && r->pool != D3DPOOL_DEFAULT && !r->data);
    if (r->dev->pistol) {
        assert(!level);
        r->level=0;
        r->row_bytes=128*4;
        r->rows=128;
    } else if (r->texture == VFX_TEX_COUNT+3) {
        assert(!level);
        r->row_bytes = 512*4;
        r->rows = 768;
    } else if (r->texture >= VFX_TEX_COUNT + 10u) {
        static const UINT r99_sz[4] = {256u, 128u, 64u, 256u};
        const UINT sz = r99_sz[r->texture - (VFX_TEX_COUNT + 10u)];
        assert(level == 0 && r->level == 0);
        r->row_bytes = sz * 4u;
        r->rows = sz;
    } else if (r->texture >= VFX_TEX_COUNT) {
        const unsigned m = r->texture - VFX_TEX_COUNT;
        const UINT sz = m == 2 ? VFX_MUZZLE_JET_SIZE : (m == 1 ? VFX_MUZZLE_CLOUD_SIZE : VFX_MUZZLE_CORE_SIZE);
        assert(level == 0 && r->level == 0);
        r->row_bytes = sz * 4u;
        r->rows = sz;
    } else {
        const VfxDxt5TexDesc *desc = &vfx_tex_descs[r->texture];
        assert(level == r->level && level < desc->mip_count);
        r->row_bytes = (((desc->width >> level) + 3) / 4) * 16;
        r->rows = ((desc->height >> level) + 3) / 4;
    }
    r->pitch = r->row_bytes + 16;
    r->data = malloc(r->rows * r->pitch);
    assert(r->data);
    memset(r->data, 0xa5, r->rows * r->pitch);
    *rect = (D3DLOCKED_RECT){(INT)r->pitch, r->data};
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE tex_unlock(IDirect3DTexture9 *tex, UINT level)
{
    MockResource *r = (MockResource *)tex;
    assert(r->data && level == r->level);
    if (r->dev->pistol) {
        for(unsigned y=0;y<128;y++) assert(r->data[y*r->pitch+512]==0xa5);
        ++r->level;
    } else if (r->texture == VFX_TEX_COUNT+3) {
        unsigned cores=0, halos=0;
        for(unsigned y=0;y<r->rows;y++) {
            const BYTE *row=r->data+y*r->pitch;
            for(unsigned x=0;x<r->row_bytes;x+=4) {
                assert(row[x]==0 && row[x+3]==255);
                cores+=row[x+2]==255;
                halos+=row[x+1]>0 && !row[x+2];
            }
            assert(row[r->row_bytes]==0xa5);
        }
        assert(cores && halos);
        ++r->level;
    } else if (r->texture >= VFX_TEX_COUNT + 10u) {
        for (unsigned row = 0; row < r->rows; ++row) {
            const unsigned char *bytes = r->data + row * r->pitch;
            for (unsigned i = r->row_bytes; i < r->pitch; ++i)
                assert(bytes[i] == 0xa5);
        }
        ++r->level;
    } else if (r->texture >= VFX_TEX_COUNT) {
        const unsigned m = r->texture - VFX_TEX_COUNT;
        const unsigned char *src = m == 2 ? vfx_muzzle_jet_bgra :
                                   (m == 1 ? vfx_muzzle_cloud_bgra : vfx_muzzle_core_bgra);
        for (unsigned row = 0; row < r->rows; ++row) {
            const unsigned char *bytes = r->data + row * r->pitch;
            assert(!memcmp(bytes, src + (size_t)row * r->row_bytes, r->row_bytes));
            for (unsigned i = r->row_bytes; i < r->pitch; ++i)
                assert(bytes[i] == 0xa5);
        }
        ++r->level;
        ++r->dev->muzzle_uploads[m];
    } else {
        for (unsigned row = 0; row < r->rows; ++row) {
            const unsigned char *bytes = r->data + row * r->pitch;
            assert(!memcmp(bytes, vfx_tex_blob + r->offset, r->row_bytes));
            for (unsigned i = r->row_bytes; i < r->pitch; ++i)
                assert(bytes[i] == 0xa5);
            r->offset += r->row_bytes;
        }
        ++r->level;
        ++r->dev->uploads[r->texture];
    }
    free(r->data);
    r->data = NULL;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE vb_lock(IDirect3DVertexBuffer9 *buffer, UINT offset, UINT size,
                                         void **out, DWORD flags)
{
    MockResource *r = (MockResource *)buffer;
    if(r->dev->counter && !flags && r->size==size && !offset) {
        *out=r->data;
        return D3D_OK;
    }
    assert(offset == 0 && size > 0 && size <= r->size && flags == D3DLOCK_DISCARD);
    assert(size % sizeof(VfxVertex) == 0);
    *out = r->data;
    r->dev->expected_vertices = size / sizeof(VfxVertex);
    ++r->dev->locks;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE vb_unlock(IDirect3DVertexBuffer9 *buffer)
{
    MockResource *r = (MockResource *)buffer;
    if(r->dev->counter) return D3D_OK;
    finite_vertices((const VfxVertex *)r->data, r->dev->expected_vertices, r->size / sizeof(VfxVertex));
    if (r->dev->inspect_vertices)
        r->dev->inspect_vertices((const VfxVertex *)r->data, r->dev->expected_vertices);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE capture(IDirect3DStateBlock9 *block)
{
    MockDevice *d = ((MockResource *)block)->dev;
    assert(!d->captured);
    d->captured = true;
    ++d->captures;
    d->draw_mask = d->next_vertex = 0;
    memcpy(d->saved_states, d->states, sizeof(d->states));
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE apply(IDirect3DStateBlock9 *block)
{
    MockDevice *d = ((MockResource *)block)->dev;
    assert(d->captured);
    d->captured = false;
    ++d->applies;
    memcpy(d->states, d->saved_states, sizeof(d->states));
    d->states[D3DRS_SRGBWRITEENABLE] = 0;
    d->viewport.Width = 93;
    return D3D_OK;
}

static IDirect3DTexture9Vtbl tex_methods = {.Release = tex_release, .LockRect = tex_lock, .UnlockRect = tex_unlock};
static IDirect3DVertexShader9Vtbl vs_methods = {.Release = vs_release};
static IDirect3DPixelShader9Vtbl ps_methods = {.Release = ps_release};
static IDirect3DVertexDeclaration9Vtbl decl_methods = {.Release = decl_release};
static IDirect3DVertexBuffer9Vtbl vb_methods = {.Release = vb_release, .Lock = vb_lock, .Unlock = vb_unlock};
static IDirect3DStateBlock9Vtbl state_methods = {.Release = state_release, .Capture = capture, .Apply = apply};

static ULONG STDMETHODCALLTYPE device_add_ref(IDirect3DDevice9 *dev)
{
    return ++((MockDevice *)dev)->refs;
}

static ULONG STDMETHODCALLTYPE device_release(IDirect3DDevice9 *dev)
{
    MockDevice *d = (MockDevice *)dev;
    assert(d->refs);
    return --d->refs;
}

static HRESULT STDMETHODCALLTYPE device_reset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *parameters)
{
    MockDevice *d = (MockDevice *)dev;
    assert(parameters && !d->captured && !d->live[VB] && !d->live[STATE] && !d->default_textures);
    ++d->reset_calls;
    return d->reject_reset ? D3DERR_DEVICELOST : D3D_OK;
}

static HRESULT STDMETHODCALLTYPE overlay_reset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *parameters)
{
    ++((MockDevice *)dev)->overlay_reset_calls;
    return device_reset(dev, parameters);
}

static HRESULT STDMETHODCALLTYPE mock_create_texture(IDirect3DDevice9 *dev, UINT w, UINT h, UINT levels,
    DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9 **out, HANDLE *shared)
{
    MockDevice *d = (MockDevice *)dev;
    assert((format == D3DFMT_DXT5 || format == D3DFMT_A8R8G8B8) && !usage && !shared &&
           (unsigned)pool <= D3DPOOL_SYSTEMMEM);
    unsigned i;
    if (d->pistol) {
        assert(w==128 && h==128 && levels==1 && format==D3DFMT_A8R8G8B8);
        i=VFX_TEX_COUNT+4;
    } else if (d->counter && format == D3DFMT_A8R8G8B8 && w==512 && h==768 && levels==1) {
        i=VFX_TEX_COUNT+3;
    } else if (format == D3DFMT_A8R8G8B8 &&
               d->muzzle_pool_attempts[pool] % 3u == 0 &&
               (w == 256u || d->r99_muzzle_pool_attempts[pool] % 4u == 1u ||
                d->r99_muzzle_pool_attempts[pool] % 4u == 2u)) {
        static const UINT r99_sz[4] = {256u, 128u, 64u, 256u};
        const unsigned rm = d->r99_muzzle_pool_attempts[pool]++ % 4u;
        assert(w == r99_sz[rm] && h == r99_sz[rm] && levels == 1);
        i = VFX_TEX_COUNT + 10u + rm;
    } else if (format == D3DFMT_A8R8G8B8) {
        const unsigned m = d->muzzle_pool_attempts[pool]++ % 3u;
        const UINT sz = m == 2 ? VFX_MUZZLE_JET_SIZE : (m == 1 ? VFX_MUZZLE_CLOUD_SIZE : VFX_MUZZLE_CORE_SIZE);
        assert(w == sz && h == sz && levels == 1);
        i = VFX_TEX_COUNT + m;
    } else {
        i = d->pool_attempts[pool]++ % VFX_TEX_COUNT;
        const VfxDxt5TexDesc *desc = &vfx_tex_descs[i];
        assert(w == desc->width && h == desc->height && levels == desc->mip_count);
    }
    if (pool == D3DPOOL_MANAGED && d->reject_managed)
        return D3DERR_INVALIDCALL;
    MockResource *r = resource(d, TEXTURE);
    r->iface.tex.lpVtbl = &tex_methods;
    r->pool = pool;
    r->texture = i;
    r->offset = i < VFX_TEX_COUNT ? vfx_tex_descs[i].data_offset : 0;
    if (pool == D3DPOOL_DEFAULT)
        ++d->default_textures;
    *out = &r->iface.tex;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE update_texture(IDirect3DDevice9 *dev, IDirect3DBaseTexture9 *from,
                                                IDirect3DBaseTexture9 *to)
{
    const MockResource *src = (const MockResource *)from, *dst = (const MockResource *)to;
    assert(src->pool == D3DPOOL_SYSTEMMEM && dst->pool == D3DPOOL_DEFAULT && src->texture == dst->texture);
    assert(src->level == (src->texture >= VFX_TEX_COUNT ? 1u : vfx_tex_descs[src->texture].mip_count));
    ++((MockDevice *)dev)->updates;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_vs(IDirect3DDevice9 *dev, const DWORD *code, IDirect3DVertexShader9 **out)
{
    assert(code[0] == 0xfffe0300u);
    MockResource *r = resource((MockDevice *)dev, VS);
    r->iface.vs.lpVtbl = &vs_methods;
    *out = &r->iface.vs;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_ps(IDirect3DDevice9 *dev, const DWORD *code, IDirect3DPixelShader9 **out)
{
    assert(code[0] == 0xffff0300u);
    MockResource *r = resource((MockDevice *)dev, PS);
    r->texture = r->dev->created[PS] - 1;
    // A cold R99 uses only the two muzzle shaders, with no Flatline warmup.
    if (r->dev->r99_first) {
        if (r->texture == 0) {
            assert(!memcmp(code,vfx_muzzle_ps30_cso,sizeof vfx_muzzle_ps30_cso));
            r->texture = 5;
        } else if (r->texture == 1) {
            assert(!memcmp(code,r99_muzzle_smoke_ps30_cso,sizeof r99_muzzle_smoke_ps30_cso));
            r->texture = 6;
        } else r->texture -= 2;
    }
    r->iface.ps.lpVtbl = &ps_methods;
    *out = &r->iface.ps;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_decl(IDirect3DDevice9 *dev, const D3DVERTEXELEMENT9 *elements,
                                             IDirect3DVertexDeclaration9 **out)
{
    const unsigned offsets[] = {0, 12, 28, 44};
    bool counter = ((MockDevice *)dev)->counter;
    unsigned count = counter ? 2 : 4;
    if(((MockDevice *)dev)->pistol) {
        assert(elements[1].Usage==D3DDECLUSAGE_NORMAL && elements[2].Offset==24 &&
               elements[3].Offset==32 && elements[3].Usage==D3DDECLUSAGE_TANGENT);
        count=4;
    } else
    for (unsigned i = 0; i < count; ++i) {
        assert(elements[i].Stream == 0 && elements[i].Offset == offsets[i]);
        assert(elements[i].Type == (i && !counter ? D3DDECLTYPE_FLOAT4 : D3DDECLTYPE_FLOAT3));
        assert(elements[i].Usage == (i ? D3DDECLUSAGE_TEXCOORD : D3DDECLUSAGE_POSITION));
        assert(elements[i].UsageIndex == (i ? i - 1 : 0));
    }
    assert(elements[count].Stream == 0xff);
    MockResource *r = resource((MockDevice *)dev, DECL);
    r->iface.decl.lpVtbl = &decl_methods;
    *out = &r->iface.decl;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_vb(IDirect3DDevice9 *dev, UINT size, DWORD usage, DWORD fvf,
    D3DPOOL pool, IDirect3DVertexBuffer9 **out, HANDLE *shared)
{
    assert((size == sizeof(VfxVertex) * 9904 && usage == (D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY)) ||
           (((MockDevice *)dev)->counter && usage==D3DUSAGE_WRITEONLY && size%24==0));
    assert(!fvf && !shared && pool == D3DPOOL_DEFAULT);
    MockResource *r = resource((MockDevice *)dev, VB);
    r->size = size;
    r->data = malloc(size);
    assert(r->data);
    r->iface.vb.lpVtbl = &vb_methods;
    *out = &r->iface.vb;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_state(IDirect3DDevice9 *dev, D3DSTATEBLOCKTYPE type,
                                              IDirect3DStateBlock9 **out)
{
    assert(type == D3DSBT_ALL);
    MockResource *r = resource((MockDevice *)dev, STATE);
    r->iface.state.lpVtbl = &state_methods;
    *out = &r->iface.state;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE get_view(IDirect3DDevice9 *dev, D3DVIEWPORT9 *view)
{
    *view = ((MockDevice *)dev)->viewport;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_view(IDirect3DDevice9 *dev, const D3DVIEWPORT9 *view)
{
    ((MockDevice *)dev)->viewport = *view;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE get_state(IDirect3DDevice9 *dev, D3DRENDERSTATETYPE state, DWORD *value)
{
    *value = ((MockDevice *)dev)->states[state];
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_state(IDirect3DDevice9 *dev, D3DRENDERSTATETYPE state, DWORD value)
{
    ((MockDevice *)dev)->states[state] = value;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_sampler(IDirect3DDevice9 *dev, DWORD slot, D3DSAMPLERSTATETYPE state, DWORD value)
{
    assert(slot < (((MockDevice *)dev)->pistol?3u:2u) && (unsigned)state < 16);
    ((MockDevice *)dev)->sampler[slot][state] = value;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_texture(IDirect3DDevice9 *dev, DWORD slot, IDirect3DBaseTexture9 *tex)
{
    assert(tex && slot < (((MockDevice *)dev)->pistol?3u:2u));
    unsigned i = ((MockResource *)tex)->texture;
    if (slot == 0)
        ((MockDevice *)dev)->draw_texture = i;
    else
        ((MockDevice *)dev)->noise_texture = i;
    return D3D_OK;
}

#define MOCK_BIND(name, type, expected_kind) \
    static HRESULT STDMETHODCALLTYPE name(IDirect3DDevice9 *dev, type *p) { \
        const MockResource *r = (const MockResource *)p; \
        assert(r && r->dev == (MockDevice *)dev && r->kind == expected_kind); \
        return D3D_OK; \
    }
MOCK_BIND(set_vs, IDirect3DVertexShader9, VS)
MOCK_BIND(set_decl, IDirect3DVertexDeclaration9, DECL)
#undef MOCK_BIND

static HRESULT STDMETHODCALLTYPE set_ps(IDirect3DDevice9 *dev, IDirect3DPixelShader9 *p)
{
    const MockResource *r = (const MockResource *)p;
    assert(r && r->dev == (MockDevice *)dev && r->kind == PS && r->texture < 7);
    r->dev->draw_shader = r->texture;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_stream(IDirect3DDevice9 *dev, UINT stream, IDirect3DVertexBuffer9 *buffer,
                                            UINT offset, UINT stride)
{
    assert(stream == 0 && offset == 0 && stride == (((MockDevice *)dev)->pistol ? 48u : ((MockDevice *)dev)->counter ? 24u : 60u) && ((MockResource *)buffer)->dev == (MockDevice *)dev);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_freq(IDirect3DDevice9 *dev, UINT stream, UINT divider)
{
    assert(((MockDevice *)dev)->captured && stream == 0 && divider == 1);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_vs_constants(IDirect3DDevice9 *dev, UINT start, const float *data, UINT count)
{
    const MockDevice *d = (const MockDevice *)dev;
    assert(d->captured && start == 0 && count == 4 && !memcmp(data, d->expected_vp, sizeof(d->expected_vp)));
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE get_vs_constants(IDirect3DDevice9 *dev, UINT start, float *data, UINT count)
{
    MockDevice *d = (MockDevice *)dev;
    assert(!d->captured && start == 8 && count == 4);
    ++d->gpu_reads;
    if (SUCCEEDED(d->gpu_read_result))
        memcpy(data, d->gpu_vp, sizeof(d->gpu_vp));
    return d->gpu_read_result;
}

static float expected_brightness = 1.f;
static HRESULT STDMETHODCALLTYPE set_ps_constants(IDirect3DDevice9 *dev, UINT start, const float *data, UINT count)
{
    const float peaks[] = {3.075f, 1.95f, 1.38f, 1.55f, 2.15f, 1.85f};
    const float twists[] = {0, 0, 0.0f, 0, 0, 0};
    const unsigned shaders[] = {4, 4, 3, 0, 1, 2};
    MockDevice *d = (MockDevice *)dev;
    if (d->draw_texture >= VFX_TEX_COUNT + 10u) {
        assert(start == 0 && count == 1);
        const unsigned rm = d->draw_texture - (VFX_TEX_COUNT + 10u);
        assert((rm == 3u && d->draw_shader == 6u) || (rm < 3u && d->draw_shader == 5u));
        d->draw_pass = 10u + rm;
        return D3D_OK;
    }
    if (d->draw_shader == 5) {
        const float mpeaks[] = {1.32f, 0.72f, 1.18f};
        assert(start == 0 && count == 4 && d->draw_texture >= VFX_TEX_COUNT &&
               d->draw_texture < VFX_TEX_COUNT + 3u);
        const unsigned m = d->draw_texture - VFX_TEX_COUNT;
        assert(fabsf(data[1] - mpeaks[m]) < 1e-6f);
        d->draw_pass = d->draw_texture;
        return D3D_OK;
    }
    const unsigned i = d->draw_texture == VFX_TEX_GLOW_SOFT && d->draw_shader == 2
        ? 5 : d->draw_texture;
    assert(start == 0 && count == 4 && i < 6 && data[1] == peaks[i] * expected_brightness && data[11] == twists[i]);
    assert(d->draw_shader == shaders[i]);
    d->draw_pass = i;
    if (i <= VFX_TEX_PLUME_ATLAS) {
        const float colors[][12] = {
            {1, 0.97f, 1, 1, 1, 1, 1, 0, 0.52f, 0.26f, 1, 0},
            {1, 0.97f, 1, 1, 1, 1, 1, 0, 0.56f, 0.28f, 1, 0},
            {1, 0.96f, 1, 1, 1, 1, 1, 0.0f, 0.60f, 0.34f, 1, 0},
        };
        assert(!memcmp(data + 4, colors[i], sizeof(colors[0])));
    }
    if (i >= VFX_TEX_GLOW_SOFT) {
        const float colors[][12] = {
            {0.98f, 0.94f, 1, 2.2f, 1, 1, 1, 0, 0.50f, 0.24f, 1, 0},
            {0.98f, 0.94f, 1, 2.6f, 1, 1, 1, 0, 0.48f, 0.24f, 1, 0},
            {1, 0.97f, 1, 2.4f, 0.78f, 0.60f, 1, 0, 0.52f, 0.28f, 1, 0},
        };
        assert(!memcmp(data + 4, colors[i - VFX_TEX_GLOW_SOFT], sizeof(colors[0])));
    }
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE draw(IDirect3DDevice9 *dev, D3DPRIMITIVETYPE type, UINT start, UINT count)
{
    MockDevice *d = (MockDevice *)dev;
    assert(d->captured && type == D3DPT_TRIANGLELIST && count && start == d->next_vertex);
    assert(!(d->draw_mask & (1u << d->draw_pass)));
    d->draw_mask |= 1u << d->draw_pass;
    d->next_vertex += count * 3;
    assert(d->next_vertex <= d->expected_vertices);
    const bool r99_muzzle = d->draw_texture >= VFX_TEX_COUNT + 10u;
    const bool r99_smoke = d->draw_texture == VFX_TEX_COUNT + 13u;
    assert(d->states[D3DRS_ZENABLE] && !d->states[D3DRS_ZWRITEENABLE] &&
           d->states[D3DRS_ZFUNC] == D3DCMP_LESSEQUAL && d->states[D3DRS_COLORWRITEENABLE] == 0xf &&
           !d->states[D3DRS_SRGBWRITEENABLE] &&
           d->states[D3DRS_SRCBLEND] == (r99_smoke ? D3DBLEND_SRCALPHA : D3DBLEND_ONE) &&
           d->states[D3DRS_DESTBLEND] == (r99_smoke ? D3DBLEND_INVSRCALPHA : D3DBLEND_ONE));
    assert(d->sampler[0][D3DSAMP_MIPFILTER] == D3DTEXF_LINEAR);
    const bool shell = d->draw_texture == VFX_TEX_NOISE_VORONOI;
    assert(d->sampler[0][D3DSAMP_ADDRESSU] == (shell ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP) &&
           d->sampler[0][D3DSAMP_ADDRESSV] ==
               (shell || d->draw_texture == VFX_TEX_ARC_RIBBON ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP));
    if (!r99_muzzle) {
        assert(d->sampler[1][D3DSAMP_ADDRESSU] == D3DTADDRESS_WRAP &&
               d->sampler[1][D3DSAMP_ADDRESSV] == D3DTADDRESS_WRAP);
        assert(d->noise_texture == (shell ? VFX_TEX_FLOW_MAP : VFX_TEX_NOISE_VORONOI));
    }
    ++d->draws;
    return d->reject_draw ? D3DERR_INVALIDCALL : D3D_OK;
}

static void init_device(MockDevice *d, bool fallback)
{
    *d = (MockDevice){
        .table = {
            .AddRef = device_add_ref, .Release = device_release, .Reset = overlay_reset,
            .CreateTexture = mock_create_texture, .UpdateTexture = update_texture, .CreateVertexShader = create_vs,
            .CreatePixelShader = create_ps, .CreateVertexDeclaration = create_decl, .CreateVertexBuffer = create_vb,
            .CreateStateBlock = create_state, .GetViewport = get_view, .SetViewport = set_view,
            .GetRenderState = get_state, .SetRenderState = set_state, .SetSamplerState = set_sampler,
            .SetTexture = set_texture, .SetVertexShader = set_vs, .SetPixelShader = set_ps,
            .SetVertexDeclaration = set_decl, .SetStreamSource = set_stream, .SetStreamSourceFreq = set_freq,
            .SetVertexShaderConstantF = set_vs_constants, .SetPixelShaderConstantF = set_ps_constants,
            .GetVertexShaderConstantF = get_vs_constants,
            .DrawPrimitive = draw
        },
        .refs = 1, .reject_managed = fallback, .viewport = {7, 10, 1280, 720, 0.05f, 0.98f},
        .gpu_read_result = D3DERR_INVALIDCALL,
        .expected_vp = {2, 0, 0, 6, 0, 3, 0, -12, 0, 0, 4, 20, 0, 0, 0, 1}
    };
    d->iface.lpVtbl = &d->table;
    d->states[D3DRS_SRGBWRITEENABLE] = TRUE;
    d->states[D3DRS_COLORWRITEENABLE] = 7;
}

#ifdef R99_AMMO_TEST
// Included by test_r99_evo.c alongside the private renderer implementation.
static ULONG STDMETHODCALLTYPE ammo_ib_release(IDirect3DIndexBuffer9 *ib)
{
    return free_resource((MockResource *)ib);
}

static HRESULT STDMETHODCALLTYPE ammo_ib_lock(IDirect3DIndexBuffer9 *ib,UINT off,UINT len,void **out,DWORD flags)
{
    MockResource *r=(MockResource *)ib;
    assert(!off && !flags && len==r->size);
    *out=r->data;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_ib_unlock(IDirect3DIndexBuffer9 *ib)
{
    MockResource *r=(MockResource *)ib;
    if(r->dev->pistol) assert(!memcmp(r->data,r99_shell_eject_indices,sizeof(r99_shell_eject_indices)));
    else assert(!memcmp(r->data,r99_ammo_idx,sizeof(r99_ammo_idx)));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_create_ib(IDirect3DDevice9 *dev,UINT size,DWORD usage,D3DFORMAT fmt,
    D3DPOOL pool,IDirect3DIndexBuffer9 **out,HANDLE *shared)
{
    static IDirect3DIndexBuffer9Vtbl methods={
        .Release=ammo_ib_release,.Lock=ammo_ib_lock,.Unlock=ammo_ib_unlock
    };
    assert(size==(((MockDevice *)dev)->pistol?sizeof(r99_shell_eject_indices):sizeof(r99_ammo_idx)) && usage==D3DUSAGE_WRITEONLY && fmt==D3DFMT_INDEX16);
    assert(pool==D3DPOOL_DEFAULT && !shared);
    MockResource *r=resource((MockDevice *)dev,VB);
    r->size=size;
    r->data=malloc(size);
    assert(r->data);
    r->iface.ib.lpVtbl=&methods;
    *out=&r->iface.ib;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_indices(IDirect3DDevice9 *dev,IDirect3DIndexBuffer9 *ib)
{
    assert(dev==bm.device && ib==(((MockDevice *)dev)->pistol?bm.shell_eject_ib:bm.ammo_ib));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_vs_constants(IDirect3DDevice9 *dev,UINT reg,const float *v,UINT n)
{
    MockDevice *d=(MockDevice *)dev;
    if(d->pistol) {
        assert((reg==8 && n==4 && v[0]==2) || (reg==16 && n==3) || (reg==20 && n==1) ||
               (reg==96 && n==20) || (reg==116 && n==1 && v[0]==1));
        d->draw_mask|=reg==8?1:reg==16?2:reg==20?4:reg==96?8:16;
        return S_OK;
    }
    assert((reg==8 && n==4 && v[0]==2) || (reg==16 && n==3 && v[0]==3));
    d->draw_mask|=reg;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_ps_constants(IDirect3DDevice9 *dev,UINT reg,const float *v,UINT n)
{
    if(((MockDevice *)dev)->pistol) {
        assert(((reg==1 || reg==2) && n==1) || ((reg==6 || reg==32) && n==6));
        return S_OK;
    }
    assert(!reg && n==1 && v[0]==16 && v[1]==5 && v[2]==2 && v[3]==1);
    ((MockDevice *)dev)->draw_mask|=1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_draw(IDirect3DDevice9 *dev,D3DPRIMITIVETYPE type,INT base,UINT first,
    UINT verts,UINT start,UINT triangles)
{
    MockDevice *d=(MockDevice *)dev;
    const DWORD *rs=d->states;
    assert(type==D3DPT_TRIANGLELIST && !base && !first && !start);
    if(d->pistol) {
        assert(verts==154 && triangles==168 && d->draw_mask==31);
        assert(rs[D3DRS_ZENABLE] && rs[D3DRS_ZWRITEENABLE] && !rs[D3DRS_ALPHABLENDENABLE]);
        assert(d->sampler[0][D3DSAMP_SRGBTEXTURE] && d->sampler[1][D3DSAMP_SRGBTEXTURE] &&
               !d->sampler[2][D3DSAMP_SRGBTEXTURE]);
        ++d->draws;
        return S_OK;
    }
    assert(verts==R99_AMMO_VERTS && triangles==R99_AMMO_TRIS);
    assert(d->draw_mask==25 && d->draw_texture==VFX_TEX_COUNT+3);
    assert(rs[D3DRS_ZENABLE] && !rs[D3DRS_ZWRITEENABLE] && rs[D3DRS_ZFUNC]==D3DCMP_LESSEQUAL);
    assert(rs[D3DRS_CULLMODE]==D3DCULL_NONE && rs[D3DRS_DEPTHBIAS]==pbr_bits(-.00025f) &&
           rs[D3DRS_SLOPESCALEDEPTHBIAS]==pbr_bits(-2.0f));
    assert(rs[D3DRS_ALPHABLENDENABLE] && rs[D3DRS_SRCBLEND]==D3DBLEND_SRCALPHA &&
           rs[D3DRS_DESTBLEND]==D3DBLEND_INVSRCALPHA);
    d->draws++;
    return S_OK;
}

static void test_r99_ammo_gpu(void)
{
    MockDevice d;
    init_device(&d,false);
    d.counter=true;
    d.table.CreateIndexBuffer=ammo_create_ib;
    d.table.SetIndices=ammo_indices;
    d.table.SetVertexShaderConstantF=ammo_vs_constants;
    d.table.SetPixelShaderConstantF=ammo_ps_constants;
    d.table.DrawIndexedPrimitive=ammo_draw;
    active_pack=&r99_pbr;
    bm.device=&d.iface;
    MockResource *layout=resource(&d,DECL);
    layout->iface.decl.lpVtbl=&decl_methods;
    bm.layout=&layout->iface.decl;
    assert(pbr_upload_r99_ammo(bm.device)==S_OK && d.updates==1 && d.default_textures==1);
    MockResource *vb=(MockResource *)bm.ammo_vb;
    assert(vb->size==sizeof(r99_ammo_verts) && !memcmp(vb->data,r99_ammo_verts,vb->size));
    PBROverrideEnv e={.vp={2}};
    PBRFrameSnapshot s={.draw_iron_sight=true,.has_ammo=true,.ammo_clip=16,.ammo_max=50,
        .has_brightness=true,.vfx_bright_scale=1.2f};
    s.bones[0][0][0]=3;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK && d.draws==1 &&
           !d.states[D3DRS_ALPHABLENDENABLE] && !d.states[D3DRS_DEPTHBIAS] && !d.states[D3DRS_SLOPESCALEDEPTHBIAS]);
    s.optic=true;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK);
    s.optic=false;
    s.draw_iron_sight=false;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK);
    s.draw_iron_sight=true;
    s.world=true;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK);
    s.world=false;
    s.has_ammo=false;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK && d.draws==1);
    pbr_d3d9_on_lost_device();
    for(unsigned i=0;i<RESOURCE_COUNT;i++) assert(!d.live[i]);
    assert(!r99_pbr.device && !r99_pbr.ammo && !r99_pbr.ammo_ib && !r99_pbr.ammo_vb);
    const float socket[3][4]={{-.816281f,.495396f,-.29710f,-.61704f},
        {.465522f,.868667f,.169428f,3.53208f},{.342014f,0,-.939695f,7.56115f}};
    ShellEjectPool pool={0};
    shell_eject_request(&pool,1000);
    shell_eject_spawn_r99(&pool,socket,1000);
    assert(!pool.pending && pool.next==1 && pool.items[0].life==10.f);
    s=(PBRFrameSnapshot){.active=true,.r99=true,.shell_count=1};
    assert(shell_eject_sample(pool.items,1000,s.shells) && s.shells[0].mat[0][3]<-1.86f);
    ShellEjectInstance end;
    assert(shell_eject_sample(pool.items,9001000,&end) && end.mat[0][3]<-300 && end.mat[2][3]<-7000);
    assert(!shell_eject_sample(pool.items,10001000,&end));
    pool=(ShellEjectPool){0};
    assert(!shell_eject_sample(pool.items,1000,&end));
    d.pistol=true;
    e.lights=1;
    for(unsigned pass=0;pass<2;pass++) {
        active_pack=&r99_pbr;
        bm.device=&d.iface;
        d.draw_mask=0;
        assert(pbr_upload_shell_eject(bm.device)==S_OK && d.updates==4+3*pass && d.default_textures==3);
        vb=(MockResource *)bm.shell_eject_vb;
        assert(vb->size==sizeof(r99_shell_eject_vertices) && !memcmp(vb->data,r99_shell_eject_vertices,vb->size));
        s.world=true;
        assert(pbr_draw_shell_eject(bm.device,&s,&e,168)==S_OK && d.draws==1+pass);
        s.world=false;
        assert(pbr_draw_shell_eject(bm.device,&s,&e,168)==S_OK && d.draws==2+pass);
        pbr_d3d9_on_lost_device();
        for(unsigned i=0;i<RESOURCE_COUNT;i++) assert(!d.live[i]);
        assert(!d.default_textures && !r99_pbr.device);
    }
    puts("PASS R99 shell spawn/expiry, upload, lighting, indexed draw, lost device/reupload, COM zero");
    puts("PASS R99 ammo D3D9: upload, indexed draw, optic/world/invalid suppression, lost device");
}
#endif

#ifndef VFX_D3D9_MOCK_ONLY
static const VfxAttachPose identity_pose = {.valid = true, .mat = {
    {1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}
}};

static void test_vent_shell_and_glow(void)
{
    VfxSimInput in = {.base_pose = identity_pose, .ads_eased = 0.35f,
                      .cam_origin = {-10, 7, 0}, .cam_forward = {1, 0, 0}};
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&in, i);
    const float shell_energy[] = {1, 1.7f, 2.5f, 3};
    const float shell_period[] = {0, 2.0f, 2.0f, 0.5f};
    const float shell_first_peak[] = {0, 0.0285260007f, 0.0570520014f, 0.106181003f};
    const float shell_minimum[] = {1.0f, 0.5f, 0.4f, 0.5f};
    const float large[] = {40,20,20,20}, small[] = {20,10,10,20};
    static VfxShellLayout layouts[2];
    static VfxSimBatch indexed;
    vfx_shell_layouts(layouts);
    assert(layouts[0].vertices == 832 && layouts[1].vertices == 832);
    VfxVertex slow;
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        vfx_sim_build(&in, &geom);
        assert(geom.shell_count == 3264u);
        unsigned mode = 2;
        vfx_sim_build_indexed(&in, &indexed, layouts, &mode);
        assert(mode == (stage >= 2) && layouts[mode].count == geom.shell_count);
        assert(indexed.shell_count == layouts[mode].vertices);
        for (unsigned v = 0; v < geom.shell_count; ++v) {
            unsigned index = layouts[mode].indices[v];
            assert(index < indexed.shell_count);
            assert(!memcmp(&indexed.shell[index], &geom.shell[v], sizeof(VfxVertex)));
        }
        if (stage == 3) puts("PASS indexed shell exact topology and attributes all stages");
        assert(geom.glow_count == (stage == 2 ? 72u : 60u));
        finite_vertices(geom.shell, geom.shell_count, MAX_SHELL_VERTS);
        float top_alpha[3] = {0};
        unsigned sample_vertex = 0;
        for (unsigned i = 0; i < geom.shell_count; ++i) {
            const VfxVertex *v = &geom.shell[i];
            if (v->col[3] > geom.shell[sample_vertex].col[3])
                sample_vertex = i;
            assert(v->uv[3]==0.f || v->uv[3]==1.f);
            assert(fabsf(fabsf(v->uv[2])-v->parm[0])<1e-5f);
            assert(v->parm[0] >= 0.0f && v->parm[0] <= 1.0f && v->parm[1] == in.ads_eased);
            assert(v->parm[3] == (stage >= 2));
            assert(v->col[0] == 158.0f / 255.0f && v->col[1] == 107.0f / 255.0f);
            const float z = v->pos[2];
            if (v->pos[1] > 4.2f && z > 6.0f && z < 14.2f) {
                const unsigned port = z < 8.45f ? 0 : (z < 11.5f ? 1 : 2);
                top_alpha[port] = fmaxf(top_alpha[port], v->col[3]);
            }
        }
        assert(top_alpha[0] > top_alpha[1] && top_alpha[1] > top_alpha[2] && top_alpha[2] > 0);
        assert(geom.shell[0].parm[2] == shell_energy[stage]);
        const unsigned count = geom.glow_count;
        VfxVertex original[MAX_GLOW_VERTS];
        memcpy(original, geom.glow, count * sizeof(*original));
        if (stage == 0)
            slow = geom.shell[0];
        VfxVertex still = geom.shell[0];
        VfxSimInput moved = in;
        moved.cam_origin[0] = 20;
        vfx_sim_build(&moved, &geom);
        // Only signed facing (uv.z) follows the camera; UV and edge membership are fixed.
        assert(!memcmp(still.uv,geom.shell[0].uv,2*sizeof(float)));
        assert(still.uv[3]==geom.shell[0].uv[3] && still.uv[2]!=geom.shell[0].uv[2]);
        assert(geom.glow_count == count && memcmp(original, geom.glow, count * sizeof(*original)));
        for (unsigned i = 0; i < count; i += 6) {
            const VfxVertex *q = geom.glow + i;
            const unsigned lg=stage==2?6:4;
            const unsigned port = i/6 + (stage!=2 && i/6>=4 ? 2 : 0);
            assert(fabsf(midpoint(q,0,5,0)-2.f*port)<1e-5f);
            const float raw=i/6<lg?large[stage]:(stage==3 && port==7?10:small[stage]);
            assert(fabsf(q->col[3]-raw*(1-.65f*in.ads_eased)/255.f)<1e-6f);
            assert(fabsf(half_width(q,q+1)-2)<1e-5f && fabsf(half_width(q,q+2)-2)<1e-5f);
            assert(fabsf(midpoint(q,0,5,1)-10)<1e-5f);
        }
        assert(geom.glow[0].col[0] == 174.0f / 255.0f && geom.glow[0].col[1] == 125.0f / 255.0f &&
               geom.glow[0].col[2] == 1.0f && geom.glow[0].parm[1] == in.ads_eased);
        assert(geom.glow[0].parm[2] == 1.0f && geom.glow[geom.glow_count - 1].parm[2] == 1.0f);

        const float initial_alpha = geom.shell[sample_vertex].col[3];
        assert(initial_alpha > 0);
        in.time_sec = stage ? .10f + shell_first_peak[stage] * shell_period[stage] : 0.35f;
        vfx_sim_build(&in, &geom);
        assert(fabsf(geom.shell[sample_vertex].col[3] * shell_minimum[stage] - initial_alpha) < 1e-6f);
        in.time_sec = .1f + shell_period[stage];
        vfx_sim_build(&in, &geom);
        assert(fabsf(geom.shell[sample_vertex].col[3] - initial_alpha) < 1e-6f);
        in.time_sec = 0;
    }
    in.stage = 0;
    in.burst_active = true;
    in.burst_age=.05f;
    vfx_sim_build(&in,&geom);
    assert(geom.shell[0].parm[3]==0 && geom.shell[0].parm[2]==1);
    in.burst_age=.15f;
    vfx_sim_build(&in,&geom);
    assert(geom.shell_count==3264 && geom.shell[0].parm[3]==1 && geom.shell[0].parm[2]==3);
    assert(geom.shell[0].col[0]==171.f/255);
    assert(memcmp(slow.uv,geom.shell[0].uv,sizeof slow.uv));
    for(unsigned skin=2;skin<4;++skin){
        in.skin_variant=skin;
        vfx_sim_build(&in,&geom);
        assert(geom.shell[0].parm[3]==0 && geom.shell[0].parm[2]==.5f);
        in.stage=3;
        vfx_sim_build(&in,&geom);
        assert(geom.shell[0].parm[2]==3);
        in.stage=0;
    }
    in.skin_variant=0;
    in.burst_age=.60f;
    vfx_sim_build(&in,&geom);
    assert(geom.shell_count==3264 && geom.shell[0].parm[3]==0 && geom.shell[0].parm[2]==1);
    assert(!memcmp(slow.uv,geom.shell[0].uv,sizeof slow.uv));
    in.base_pose.valid = false;
    vfx_sim_build(&in, &geom);
    assert(!geom.shell_count && geom.glow_count == 60);
    puts("PASS vent shell/glow: full topology, per-skin burst gates, stage periods and per-port billboard alpha");
}

static VfxFrameSnapshot snapshot(void)
{
    VfxFrameSnapshot s = {
        .sim = {.stage = 3, .time_sec = 1.5f, .burst_active = true, .burst_age = 0.07f,
                .cam_origin = {-10, 1, 5}, .cam_forward = {1, 0, 0}},
        .view = {1, 0, 0, 3, 0, 1, 0, -4, 0, 0, 1, 5, 0, 0, 0, 1},
        .projection = {2, 0, 0, 0, 0, 3, 0, 0, 0, 0, 4, 0, 0, 0, 0, 1}
    };
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&s.sim, i);
    assert(vfx_d3d9_prepare_snapshot(&s));
    return s;
}

static MockDevice device;

static void assert_restored(const MockDevice *d)
{
    const D3DVIEWPORT9 expected = {7, 10, 1280, 720, 0.05f, 0.98f};
    assert(d->captures == d->applies && !d->captured);
    assert(d->states[D3DRS_SRGBWRITEENABLE] && d->states[D3DRS_COLORWRITEENABLE] == 7);
    assert(!memcmp(&d->viewport, &expected, sizeof(expected)));
}

static void assert_released(MockDevice *d)
{
    assert(d->table.Reset == overlay_reset && d->refs == 1);
    for (unsigned i = 0; i < RESOURCE_COUNT; ++i)
        assert(!d->live[i]);
    assert(IDirect3DDevice9_Release(&d->iface) == 0);
}

static void test_drift_disabled(void)
{
    VfxDriftPool pool;
    VfxSimInput in = {.base_pose = identity_pose};
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&in, i);
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        in.burst_active = false;
        vfx_drift_reset(&pool);
        // Seed stale state to verify the tick clears both simulated and batched drift.
        pool.slots[0].active = true;
        in.drift_count = 1;
        geom.drift_count = 6;
        for (unsigned i = 0; i < 150; ++i) {
            in.time_sec = i * 0.02f;
            vfx_drift_tick(&pool, &in, 0.02f);
            assert(in.drift_count == 0 && !pool.slots[0].active);
            vfx_sim_build(&in, &geom);
            assert(geom.drift_count == 0);
        }
        in.burst_active = true;
        const float burst_ages[] = {0, 0.01f, 0.49f, 0.50f, 0.01f};
        for (unsigned i = 0; i < sizeof(burst_ages) / sizeof(*burst_ages); ++i) {
            in.burst_age = burst_ages[i];
            vfx_drift_tick(&pool, &in, i ? 0.02f : 0);
            assert(in.drift_count == 0);
            vfx_sim_build(&in, &geom);
            assert(geom.drift_count == 0);
        }
    }

    const float boundary_dt[] = {-0.01f, 0.251f, NAN, 0};
    for (unsigned i = 0; i < sizeof(boundary_dt) / sizeof(*boundary_dt); ++i) {
        in.base_pose.valid = i < 3;
        in.drift_count = 1;
        pool.has_prev_base = true;
        pool.slots[0].active = true;
        vfx_drift_tick(&pool, &in, boundary_dt[i]);
        assert(in.drift_count == 0 && !pool.has_prev_base && !pool.slots[0].active);
        vfx_sim_build(&in, &geom);
        assert(geom.drift_count == 0);
    }

    init_device(&device, false);
    vfx_d3d9_on_device(&device.iface, false);
    VfxFrameSnapshot frame = snapshot();
    frame.sim.base_pose = identity_pose;
    vfx_drift_tick(&pool, &frame.sim, 0);
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 5 && device.draw_mask == 0x1f && device.next_vertex == device.expected_vertices);
    assert_restored(&device);

    frame.sim.drift_count = 2;
    frame.sim.drift[0] = (VfxDriftParticle){
        .pos = {0, 10.18f, 0}, .radius = 0.06f, .age_norm = 0.2f, .seed = 0.25f, .heat = 2, .alpha = 0.4f
    };
    frame.sim.drift[1] = frame.sim.drift[0];
    frame.sim.drift[1].seed = 0.75f;
    vfx_sim_build(&frame.sim, &geom);
    assert(geom.drift_count == 2 * 6);
    assert(geom.drift[0].uv[2] != geom.drift[6].uv[2]);
    assert(geom.drift[0].parm[0] == frame.sim.drift[0].seed &&
           geom.drift[0].parm[1] == frame.sim.drift[0].age_norm &&
           geom.drift[0].parm[2] == frame.sim.drift[0].heat &&
           geom.drift[0].parm[3] == frame.sim.ads_eased);
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 11 && device.draw_mask == 0x3f && device.next_vertex == device.expected_vertices);
    assert_restored(&device);
    frame.has_vfx_bright = true;
    frame.vfx_bright_scale = 0;
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 11);
    assert_restored(&device);
    frame.vfx_bright_scale = expected_brightness = 2.f;
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 17 && device.draw_mask == 0x3f);
    assert_restored(&device);
    expected_brightness = 1.f;
    puts("PASS particle brightness: zero draws at 0%, all six peaks doubled at 200%");
    assert(vfx_d3d9_shutdown());
    assert_released(&device);
    puts("PASS drift: zero particles and vertices for all stages, kill bursts and reset boundaries; empty and manual D3D9 draws release all resources");
}

static void assert_gpu_facing(const VfxVertex *vertices, unsigned count)
{
    assert(count > geom.glow_count);
    assert(!memcmp(vertices, geom.glow, geom.glow_count * sizeof(*vertices)));
}

static void test_gpu_matrix(void)
{
    MockDevice *d = &device;
    init_device(d, false);
    vfx_d3d9_on_device(&d->iface, false);
    VfxFrameSnapshot s = snapshot();
    s.used_bones = true;
    const float ctx_vp[16] = {2, 0, 0, 6, 0, 3, 0, -12, 0, 0, 4, 20, 0, 0, 0, 1};
    const float gpu_vp[16] = {0, 2, 0, -2, 0, 0, 3, -18, 1.01f, 0, 0, 11.5f, 1, 0, 0, 12};
    memcpy(d->gpu_vp, gpu_vp, sizeof(gpu_vp));
    memcpy(d->expected_vp, gpu_vp, sizeof(gpu_vp));
    d->gpu_read_result = D3D_OK;
    VfxSimInput expected = s.sim;
    const float origin[3] = {-12, 1, 6}, forward[3] = {1, 0, 0};
    memcpy(expected.cam_origin, origin, sizeof(origin));
    memcpy(expected.cam_forward, forward, sizeof(forward));
    vfx_sim_build(&expected, &geom);
    d->inspect_vertices = assert_gpu_facing;
    vfx_d3d9_submit_frame(&s, NULL);
    VfxD3D9Stats stats = vfx_d3d9_get_stats();
    assert(d->gpu_reads == 1 && stats.last_used_gpu_vp && stats.last_used_bones);
    assert(stats.last_vp_w == 1280 && stats.last_vp_h == 720 && stats.last_vp_minz == 0.05f &&
           stats.last_vp_maxz == 0.98f && stats.last_total_verts == d->expected_vertices);

    d->inspect_vertices = NULL;
    s.used_bones = false;
    memcpy(d->expected_vp, ctx_vp, sizeof(ctx_vp));
    for (unsigned i = 0; i < 4; ++i) {
        memcpy(d->gpu_vp, gpu_vp, sizeof(gpu_vp));
        if (i == 0)
            d->gpu_vp[11] = NAN;
        else if (i == 1)
            d->gpu_vp[12] = 0;
        else if (i == 2)
            memset(d->gpu_vp + 4, 0, 4 * sizeof(float));
        else
            d->gpu_read_result = D3DERR_INVALIDCALL;
        vfx_d3d9_submit_frame(&s, NULL);
        stats = vfx_d3d9_get_stats();
        assert(d->gpu_reads == i + 2 && d->draws == 4 * (i + 2) && !stats.last_used_gpu_vp &&
               !stats.last_used_bones && !stats.consecutive_errors && stats.ready);
    }
    assert_restored(d);
    assert(vfx_d3d9_shutdown());
    assert_released(d);
    puts("PASS GPU c8..c11, billboard camera, viewport/bones stats and silent P * V fallback");
}

static void test_shell_eject_socket(void)
{
    const float local[3][4]={
        {-.81796366f,.492239f,-.29771832f,-.95f},
        {.46254203f,.87046009f,.16838677f,3.10f},
        {.34203845f,.00002703f,-.93968594f,-1.50f}
    };
    const float apex[3]={-.3086f,3.2226f,-.1751f};
    ShellEjectPool p={0};
    shell_eject_request(&p,1000);
    shell_eject_spawn(&p,local,151000);
    assert(p.next==1);
    for(int i=0;i<3;i++)
        assert(fabsf(p.items[0].origin[i]-apex[i]-.25f*p.items[0].basis[i][0])<1e-5f);
    shell_eject_request(&p,200000);
    shell_eject_spawn(&p,local,350001);
    assert(!p.pending && p.next==1);

    // Compiled idle and -59.8 degree crouch hold in Source camera space (+Y left).
    const float poses[2][3][4]={
        {{.34203845f,.00002703f,-.93968594f,19.819789f},
         {-.81796366f,.492239f,-.29771832f,-4.445323f},
         {.46254203f,.87046009f,.16838677f,-3.920959f}},
        {{.337418068f,.007288233f,-.941326668f,23.424508936f},
         {-.014182491f,.999895779f,.002657990f,-.382991351f},
         {.941247941f,.012453510f,.337486266f,-4.797728328f}}
    };
    for(int i=0;i<2;i++) {
        ShellEjectPool shots={0};
        shell_eject_request(&shots,1000000);
        shell_eject_spawn(&shots,poses[i],1000000);
        ShellEjectInstance start,mid,next;
        assert(shell_eject_sample(shots.items,1000000,&start));
        assert(shell_eject_sample(shots.items,1007000,&mid));
        assert(shell_eject_sample(shots.items,1007001,&next));
        assert(fabsf(mid.age_norm*shots.items[0].life-.007f)<1e-7f);
        assert(mid.mat[1][3]<start.mat[1][3] && next.mat[1][3]<mid.mat[1][3]);
        assert(start.mat[1][3]<0);
        printf("PASS shell socket pose %d minRight=%.6f, sub-ms travel\n",i,-start.mat[1][3]);
    }
}

static void test_device(bool fallback)
{
    MockDevice *d = &device;
    init_device(d, fallback);
    pbr_d3d9_set_pack_path(L"?:\\missing.fpack");
    vfx_d3d9_on_device(&d->iface, fallback);
    assert(!pbr_d3d9_is_ready() && pbr_d3d9_get_stats().failed);
    wchar_t tmp[MAX_PATH], bad[MAX_PATH];
    assert(GetTempPathW(MAX_PATH,tmp) && GetTempFileNameW(tmp,L"pbr",0,bad));
    FILE *pack = _wfopen(bad,L"wb");
    KMATHeader broken = {0};
    assert(pack && fwrite(&broken,sizeof(broken),1,pack)==1 && !fclose(pack));
    pbr_d3d9_set_pack_path(bad);
    assert(!pbr_d3d9_get_stats().pack_loaded && pbr_d3d9_get_stats().failed);
    assert(DeleteFileW(bad));
    assert(sizeof(shell_eject_vertices)/sizeof(shell_eject_vertices[0])==180 && sizeof(shell_eject_indices)/sizeof(WORD)==648);
    for(int i=0;i<648;i++) assert(shell_eject_indices[i]<180);
    for(int i=0;i<180;i++) {
        const float *v=shell_eject_vertices[i];
        assert(fabsf(v[3]*v[8]+v[4]*v[9]+v[5]*v[10])<.00001f);
        assert(fabsf(v[8]*v[8]+v[9]*v[9]+v[10]*v[10]-1)<.00001f && fabsf(v[11])==1);
    }
    assert(sizeof(shell_eject_col_ao)+sizeof(shell_eject_spc_gls)+sizeof(shell_eject_nml)<3*128*128*4);
    PBRFrameSnapshot shell_frame={.active=true,.shell_count=SHELL_EJECT_MAX};
    assert(pbr_d3d9_render_override(&d->iface,&shell_frame,NULL,NULL,NULL)==S_FALSE);
    assert(!d->captures && !d->draws);

    assert(vfx_d3d9_is_ready() && vfx_d3d9_is_healthy() && d->refs == 2 && d->table.Reset != overlay_reset);
    VfxFrameSnapshot s = snapshot();
    const unsigned generation = vfx_d3d9_get_stats().device_generation;
    d->viewport.Width = 0;
    vfx_d3d9_submit_frame(&s, NULL);
    assert(!d->captures && !d->draws && !d->created[VS]);
    d->viewport.Width = 1280;
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 4 && d->draw_mask == 0xf && d->expected_vertices == d->next_vertex);
    assert(d->locks == 1 && d->captures == 1 && d->live[TEXTURE] == 9);
    assert(d->created[VS] == 1 && d->created[PS] == 6 && d->created[DECL] == 1 &&
           d->created[VB] == 1 && d->created[STATE] == 1);
    for (unsigned i = 0; i < VFX_TEX_COUNT; ++i)
        assert(d->uploads[i] == vfx_tex_descs[i].mip_count);
    for (unsigned i = 0; i < 3; ++i)
        assert(d->muzzle_uploads[i] == 1u);
    assert(d->pool_attempts[D3DPOOL_MANAGED] == 6 && d->muzzle_pool_attempts[D3DPOOL_MANAGED] == 3);
    assert(d->updates == (fallback ? 9u : 0u) && d->default_textures == d->updates);
    assert_restored(d);
    D3DPRESENT_PARAMETERS params = {0};
    d->reject_reset = true;
    assert(IDirect3DDevice9_Reset(&d->iface, &params) == D3DERR_DEVICELOST);
    assert(!pbr_d3d9_is_ready());
    assert(!vfx_d3d9_is_ready() && !d->default_textures && !d->live[VB] && !d->live[STATE]);
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 4);
    d->reject_reset = false;
    assert(IDirect3DDevice9_Reset(&d->iface, &params) == D3D_OK);
    assert(d->reset_calls == 2 && d->overlay_reset_calls == 2 && !d->live[VB] && !d->live[STATE]);
    assert(vfx_d3d9_is_ready() && vfx_d3d9_get_stats().device_generation == generation + 1);
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 4);
    s = snapshot();
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 8 && d->created[VB] == 2 && d->created[STATE] == 2 && d->created[PS] == 6);
    assert(d->updates == (fallback ? 18u : 0u));
    for (unsigned i = 0; i < VFX_TEX_COUNT; ++i)
        assert(d->uploads[i] == vfx_tex_descs[i].mip_count * (fallback ? 2u : 1u));
    for (unsigned i = 0; i < 3; ++i)
        assert(d->muzzle_uploads[i] == (fallback ? 2u : 1u));
    assert_restored(d);

    d->reject_draw = true;
    for (unsigned i = 0; i < 3; ++i) {
        assert(vfx_d3d9_is_ready());
        vfx_d3d9_submit_frame(&s, NULL);
        assert_restored(d);
    }
    const VfxD3D9Stats stats = vfx_d3d9_get_stats();
    assert(stats.failed && !stats.ready && stats.consecutive_errors == 3 && stats.last_error == D3DERR_INVALIDCALL);
    assert(!vfx_d3d9_is_healthy() && !vfx_d3d9_is_ready());
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 11);
    assert(vfx_d3d9_shutdown());
    assert_released(d);
    printf("PASS %s: 6 BC3 padded mip uploads, 6 shaders, isolated draws, Reset chain/rebuild, error fallback, COM refs zero\n",
           fallback ? "SYSTEMMEM + UpdateTexture" : "MANAGED");
}

typedef void (*Slot)(void);
typedef struct {
    const Slot *vtable;
    void *calls[32];
    unsigned count;
    HANDLE latch;
    bool delay;
} MockQueue;

typedef LONG (SDK_THISCALL *RefMethod)(void *);
typedef void (SDK_THISCALL *InvokeMethod)(void *);

static void SDK_THISCALL enqueue(void *self, void *functor)
{
    MockQueue *q = self;
    const Slot *methods = *(const Slot **)functor;
    assert(q->count < 32 && methods[FUNCTOR_Dtor]);
    assert(((RefMethod)methods[FUNCTOR_AddRef])(functor) == 2);
    q->calls[q->count++] = functor;
    assert(((RefMethod)methods[FUNCTOR_Release])(functor) == 1);
}

static DWORD WINAPI drain_queue(void *self)
{
    MockQueue *q = self;
    assert(WaitForSingleObject(q->latch, 2000) == WAIT_OBJECT_0);
    if (q->delay)
        Sleep(12);
    for (unsigned i = 0; i < q->count; ++i) {
        void *functor = q->calls[i];
        const Slot *methods = *(const Slot **)functor;
        ((InvokeMethod)methods[FUNCTOR_Invoke])(functor);
        assert(((RefMethod)methods[FUNCTOR_Release])(functor) == 0);
    }
    q->count = 0;
    return 0;
}

static HANDLE start_drain(MockQueue *q, bool delay)
{
    q->delay = delay;
    q->latch = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(q->latch);
    HANDLE thread = CreateThread(NULL, 0, drain_queue, q, 0, NULL);
    assert(thread && SetEvent(q->latch));
    return thread;
}

static void join_drain(MockQueue *q, HANDLE thread)
{
    assert(WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0 && !q->count);
    assert(CloseHandle(thread) && CloseHandle(q->latch));
}

static void test_queue(void)
{
    init_device(&device, false);
    vfx_d3d9_on_device(&device.iface, false);
    VfxFrameSnapshot s = snapshot();
    const unsigned dropped = vfx_d3d9_get_stats().queue_drops;
    const Slot table[] = {[CALLQUEUE_QueueFunctorInternal] = (Slot)enqueue};
    MockQueue q = {.vtable = table};
    for (unsigned i = 0; i < 9; ++i)
        vfx_d3d9_submit_frame(&s, &q);
    assert(q.count == 8 && !device.draws && vfx_d3d9_get_stats().queue_drops == dropped + 1);
    MockQueue world_q = {.vtable = table};
    VfxFrameSnapshot w = s;
    w.pbr.world = true;
    for(unsigned i=0;i<32;i++) assert(vfx_d3d9_submit_frame(&w,&world_q));
    assert(!vfx_d3d9_submit_frame(&w,&world_q));
    join_drain(&world_q,start_drain(&world_q,false));
    assert(!device.draws);
    puts("PASS world queue isolated, saturation returns native fallback");
    join_drain(&q, start_drain(&q, false));
    assert(device.draws == 32);
    vfx_d3d9_submit_frame(&s, &q);
    vfx_d3d9_set_enabled(false);
    vfx_d3d9_set_enabled(true);
    join_drain(&q, start_drain(&q, false));
    assert(device.draws == 32);
    s = snapshot();
    for (unsigned i = 0; i < 8; ++i)
        vfx_d3d9_submit_frame(&s, &q);
    assert(q.count == 8);
    HANDLE draining = start_drain(&q, true);
    assert(vfx_d3d9_shutdown());
    join_drain(&q, draining);
    assert(device.draws == 32);
    assert_released(&device);
    puts("PASS retail CFunctor refs: 8-slot saturation, render-thread drain, menu invalidation and shutdown");
}

static void test_ini(void)
{
    wchar_t temp[MAX_PATH], path[MAX_PATH];
    assert(GetTempPathW(MAX_PATH, temp) > 0 && GetTempFileNameW(temp, L"vfx", 0, path));
    FILE *legacy = _wfopen(path, L"wb");
    assert(legacy && fputs("[flatline_evo]\noptic=1\nvfx_backend=pcf\nads_vk=5\noptic_vk=66\n"
                           "ads_toggle=1\nfov_zoom=0\none_kill_evo=1\n"
                           "skin_variant=2\nmetallic_pct=120\ngloss_pct=80\n", legacy) >= 0 &&
           fclose(legacy) == 0);
    AdsConfig config, loaded;
    assert(ads_config_load_ini(WEAPON_FLATLINE, &config, path));
    assert(config.optic == 1 && config.ads_vk == 5 && config.optic_vk == 'B');
    assert(config.ads_toggle && !config.fov_zoom && config.one_kill_evo);
    assert(config.skin_variant == 2 && config.metal_pct == 120 && config.gloss_pct == 80);
    assert(ads_config_save_ini(WEAPON_FLATLINE, &config, path));
    FILE *saved = _wfopen(path, L"rb");
    char text[512];
    assert(saved);
    const size_t count = fread(text, 1, sizeof(text) - 1, saved);
    assert(count > 0 && feof(saved) && fclose(saved) == 0);
    text[count] = '\0';
    assert(!strstr(text, "vfx_backend="));
    assert(ads_config_load_ini(WEAPON_FLATLINE, &loaded, path));
    assert(loaded.optic == config.optic && loaded.ads_vk == config.ads_vk && loaded.optic_vk == config.optic_vk);
    assert(loaded.ads_toggle == config.ads_toggle && loaded.fov_zoom == config.fov_zoom &&
           loaded.one_kill_evo == config.one_kill_evo);
    assert(loaded.skin_variant == config.skin_variant && loaded.metal_pct == config.metal_pct &&
           loaded.gloss_pct == config.gloss_pct);
    assert(DeleteFileW(path));
    puts("PASS legacy vfx_backend=pcf is ignored, omitted on save, and other INI values round-trip");
}

static void test_pbr_emission(void)
{
    static const float levels[] = {.5f, 1.f, 1.5f, 2.f};
    for (unsigned skin = 0; skin < 4; ++skin) {
        assert(pbr_surfaces[skin].masked_lod_cut == (skin == 0 ? .20f : skin == 3 ? .1f : 0.f));
        assert(pbr_surfaces[skin].gold_env_gain == (skin == 0 ? .05f : 0.f));
        assert(pbr_surfaces[skin].indoor_trim == 0.f);
        assert(pbr_surfaces[skin].emission == 1.f);
        PBRFrameSnapshot frame = {.skin_variant = skin};
        for (unsigned stage = 0; stage < 4; ++stage) {
            for (int k = 0; k <= 2; ++k) {
                pbr_set_emission(&frame, stage, .5f * k);
                for (int c = 0; c < 3; ++c)
                    assert(fabsf(frame.instance_rgb[c] - levels[stage] * (1.f + .225f * k)) < 1e-6f);
                assert(fabsf(frame.main_tint_scale - levels[stage] * (1.f + .175f * k)) < 1e-6f);
            }
        }
    }
    puts("PASS PBR emission: 4 skins x 4 stages x 3 boosts, piston and body");
}

static void test_pbr_ammo(void)
{
    PBRFrameSnapshot s={0};
    assert(!s.has_ammo);
    s.has_ammo=true;
    const int cases[][5]={
        {-1,40,0,0,2},{0,40,0,0,2},{1,40,1,1,2},{9,40,9,1,2},{10,40,10,1,2},
        {11,40,11,2,2},{13,40,13,2,2},{14,40,14,2,1},{20,40,20,2,1},{21,40,21,3,1},
        {24,40,24,3,1},{25,40,25,3,0},{30,40,30,3,0},{31,40,31,4,0},{40,40,40,4,0},
        {11,35,11,2,2},{12,35,12,2,1},{21,35,21,3,1},{22,35,22,3,0},{35,35,35,4,0},
        {9,29,9,2,2},{10,29,10,2,1},{11,29,11,2,1},{17,29,17,3,1},{18,29,18,3,0},
        {24,99,24,1,2},{25,99,25,2,2},{33,99,33,2,2},{34,99,34,2,1},
        {100,120,99,4,0},{1,2,1,2,1},{41,0,41,4,0}};
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);++i) {
        const int *v=cases[i];
        s.ammo_clip=v[0];
        s.ammo_max=v[1];
        PBRAmmoDisplay a=pbr_ammo_display(&s);
        assert(a.clip==v[2] && a.lights==v[3] && a.tier==v[4]);
    }
}

static void test_muzzle_flash(void)
{
    VfxSimInput in = {.stage = 0, .time_sec = 0.5f, .cam_origin = {-12, 0, 0}, .cam_forward = {1, 0, 0},
                      .muzzle_pose = {.valid = true, .mat = {{1, 0, 0, 20}, {0, 1, 0, 2}, {0, 0, 1, -1}}},
                      .muzzle_active = false, .muzzle_age = 0.008f, .muzzle_seed = 0x12345678u};
    vfx_sim_build(&in, &geom);
    assert(!geom.muzzle_core_count && !geom.muzzle_cloud_count && !geom.muzzle_jet_count);

    in.muzzle_active = true;
    vfx_sim_build(&in, &geom);
    assert(geom.muzzle_cloud_count == 18 && geom.muzzle_jet_count == 12 && geom.muzzle_core_count == 6);
    finite_vertices(geom.muzzle_core, geom.muzzle_core_count, MAX_MUZZLE_CORE_VERTS);
    finite_vertices(geom.muzzle_cloud, geom.muzzle_cloud_count, MAX_MUZZLE_CLOUD_VERTS);
    finite_vertices(geom.muzzle_jet, geom.muzzle_jet_count, MAX_MUZZLE_JET_VERTS);
    const float hip_cloud_w = half_width(&geom.muzzle_cloud[0], &geom.muzzle_cloud[1]);
    const float hip_jet_w = half_width(&geom.muzzle_jet[0], &geom.muzzle_jet[1]);

    in.ads_eased = 1.0f;
    vfx_sim_build(&in, &geom);
    const float ads_cloud_w = half_width(&geom.muzzle_cloud[0], &geom.muzzle_cloud[1]);
    const float ads_jet_w = half_width(&geom.muzzle_jet[0], &geom.muzzle_jet[1]);
    assert(ads_cloud_w > 0.0f && ads_cloud_w < hip_cloud_w * 0.7f);
    assert(ads_jet_w > 0.0f && ads_jet_w < hip_jet_w * 0.7f);

    in.ads_eased = 0.0f;
    in.muzzle_age = 0.076f;
    vfx_sim_build(&in, &geom);
    assert(!geom.muzzle_core_count && !geom.muzzle_jet_count && !geom.muzzle_cloud_count);

    init_device(&device, false);
    vfx_d3d9_on_device(&device.iface, false);
    VfxFrameSnapshot frame = snapshot();
    frame.sim.muzzle_pose = in.muzzle_pose;
    frame.sim.muzzle_active = true;
    frame.sim.muzzle_age = 0.008f;
    frame.sim.muzzle_seed = 0x55AA1234u;
    frame.has_vfx_bright = true;
    frame.vfx_bright_scale = 0.0f; // Muzzle flash stays active even if evo VFX brightness is 0.
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 3 && device.draw_mask == ((1u << 10) | (1u << 11) | (1u << 12)));
    assert_restored(&device);
    assert(device.created[PS]==6 && device.r99_muzzle_pool_attempts[D3DPOOL_MANAGED]==3);
    frame.pbr.r99=true;
    vfx_d3d9_submit_frame(&frame,NULL);
    assert(device.draws==7 && device.created[PS]==7 && device.r99_muzzle_pool_attempts[D3DPOOL_MANAGED]==4);
    assert_restored(&device);
    assert(vfx_d3d9_shutdown());
    assert_released(&device);
    init_device(&device,false);
    device.r99_first=true;
    vfx_d3d9_on_device(&device.iface,false);
    frame=snapshot();
    frame.pbr.r99=true;
    frame.sim.muzzle_pose=in.muzzle_pose;
    frame.sim.muzzle_active=true;
    frame.sim.muzzle_age=.008f;
    frame.sim.muzzle_seed=123;
    vfx_d3d9_submit_frame(&frame,NULL);
    assert(device.created[PS]==2 && device.created[TEXTURE]==4);
    assert(!device.pool_attempts[D3DPOOL_MANAGED] && !device.muzzle_pool_attempts[D3DPOOL_MANAGED]);
    /* 4 R99 SMG layers: smoke (AlphaBlend) + base + twin fingers + sparks (Additive). */
    assert(device.draws==4 && device.draw_mask==((1u<<10)|(1u<<11)|(1u<<12)|(1u<<13)));
    assert_restored(&device);
    /* Multi-shot burst: older shot (180ms) keeps smoke/sparks alive while new shot (8ms) flashes. */
    frame.sim.r99_muzzle_count = 2;
    frame.sim.r99_muzzle_shots[0] = (R99MuzzleShot){.age=.18f,.origin={20,2,-1},.x={1,0,0},.y={0,1,0},.z={0,0,1},.seed=456};
    frame.sim.r99_muzzle_shots[1] = (R99MuzzleShot){.age=.008f,.origin={20,2,-1},.x={1,0,0},.y={0,1,0},.z={0,0,1},.seed=789};
    const float vp[16]={0,2,0,-2,0,0,3,-18,1.01f,0,0,11.5f,1,0,0,12};
    memcpy(device.gpu_vp,vp,sizeof(vp));
    memcpy(device.expected_vp,vp,sizeof(vp));
    device.gpu_read_result=D3D_OK;
    vfx_d3d9_submit_frame(&frame,NULL);
    assert(device.draws==8 && device.gpu_reads==2 && device.draw_mask==((1u<<10)|(1u<<11)|(1u<<12)|(1u<<13)));
    assert_restored(&device);
    frame.pbr.world=true;
    vfx_d3d9_submit_frame(&frame,NULL);
    assert(device.draws==8);
    frame.pbr.world=false;
    frame.pbr.r99=false;
    frame.sim.r99_muzzle_count=0;
    frame.has_vfx_bright=true;
    frame.vfx_bright_scale=0.f; // Compare muzzle-only draws in both directions.
    vfx_d3d9_submit_frame(&frame,NULL);
    assert(device.draws==11 && device.created[PS]==7 && device.r99_muzzle_pool_attempts[D3DPOOL_MANAGED]==4);
    assert_restored(&device);
    assert(vfx_d3d9_shutdown());
    assert_released(&device);
    init_device(&device,true);
    device.r99_first=true;
    vfx_d3d9_on_device(&device.iface,false);
    for (unsigned pass=0; pass<2; ++pass) {
        frame=snapshot();
        frame.pbr.r99=true;
        frame.sim.muzzle_pose=in.muzzle_pose;
        frame.sim.muzzle_active=true;
        frame.sim.muzzle_age=.008f;
        frame.sim.muzzle_seed=123;
        vfx_d3d9_submit_frame(&frame,NULL);
        assert_restored(&device);
        assert(device.draws==4*(pass+1) && device.updates==4*(pass+1));
        assert(device.default_textures==4 && device.created[PS]==2);
        if (!pass) {
            D3DPRESENT_PARAMETERS params={0};
            assert(IDirect3DDevice9_Reset(&device.iface,&params)==D3D_OK);
            assert(!device.default_textures);
            vfx_d3d9_submit_frame(&frame,NULL);
            assert(device.draws==4);
        }
    }
    assert(vfx_d3d9_shutdown());
    assert_released(&device);
    puts("PASS cold R99: 2 PS, 4 textures, both switch directions reuse shared textures");
    puts("PASS R99 wpn_muzzleflash_smg_FP 4-layer (AlphaBlend smoke + additive base/fingers/sparks), burst & GPU VP");
    puts("PASS muzzle flash: 3 additive layers (core/jet/cloud), lifetimes, ADS scale, independent of evo brightness, COM refs zero");
}

int main(void)
{
    assert(pbr_optic.masked_lod_cut == 0.f && pbr_optic.gold_env_gain == 0.f);
    test_pbr_emission();
    test_pbr_ammo();
    test_geometry();
    test_idle_curve();
    test_arc_clocks();
    test_kill_lightning();
    test_independent_ports();
    test_plumes();
    test_shell_eject_socket();
    test_vent_shell_and_glow();
    test_muzzle_flash();
    test_drift_disabled();
    test_gpu_matrix();
    test_device(false);
    test_device(true);
    assert(!pbr_d3d9_get_stats().failed && !pbr_d3d9_is_ready());
    test_queue();
    test_ini();
    return 0;
}
#endif
