#include "r99_evo.h"
#include "r99_panel_anim_data.h"

#include <math.h>
#include <string.h>

_Static_assert(R99_EVO_PANEL_COUNT == R99_PANEL_COUNT, "R-99 panel count");

typedef R99PanelTRS PanelTRS;

static float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

static float smooth01(float x)
{
    float u = clampf(x, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

static void qnorm(float q[4])
{
    float len2 = q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3];
    if (len2 > 1e-12f) {
        float inv = 1.0f / sqrtf(len2);
        q[0] *= inv; q[1] *= inv; q[2] *= inv; q[3] *= inv;
    } else {
        q[0] = 0.0f; q[1] = 0.0f; q[2] = 0.0f; q[3] = 1.0f;
    }
}

static void qmul(const float a[4], const float b[4], float out[4])
{
    float r[4] = {
        a[3]*b[0] + a[0]*b[3] + a[1]*b[2] - a[2]*b[1],
        a[3]*b[1] - a[0]*b[2] + a[1]*b[3] + a[2]*b[0],
        a[3]*b[2] + a[0]*b[1] - a[1]*b[0] + a[2]*b[3],
        a[3]*b[3] - a[0]*b[0] - a[1]*b[1] - a[2]*b[2]
    };
    qnorm(r);
    memcpy(out, r, sizeof(r));
}

static void qnlerp(const float a[4], const float b[4], float u, float out[4])
{
    float dot = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
    float sign = dot < 0.0f ? -1.0f : 1.0f;
    float r[4];
    for (int i = 0; i < 4; ++i)
        r[i] = a[i] + (sign * b[i] - a[i]) * u;
    qnorm(r);
    memcpy(out, r, sizeof(r));
}

static PanelTRS decode_key(const int16_t k[10])
{
    PanelTRS trs;
    trs.t[0] = k[0] * R99_PANEL_T_INV;
    trs.t[1] = k[1] * R99_PANEL_T_INV;
    trs.t[2] = k[2] * R99_PANEL_T_INV;
    trs.q[0] = k[3] * R99_PANEL_Q_INV;
    trs.q[1] = k[4] * R99_PANEL_Q_INV;
    trs.q[2] = k[5] * R99_PANEL_Q_INV;
    trs.q[3] = k[6] * R99_PANEL_Q_INV;
    qnorm(trs.q);
    trs.s[0] = k[7] * R99_PANEL_S_INV;
    trs.s[1] = k[8] * R99_PANEL_S_INV;
    trs.s[2] = k[9] * R99_PANEL_S_INV;
    return trs;
}

static PanelTRS identity_trs(void)
{
    return (PanelTRS){.t = {0, 0, 0}, .q = {0, 0, 0, 1}, .s = {1, 1, 1}};
}

/* Sample a table with crisp glitch-snap preservation: continuous motion interpolates smoothly,
   while intentional 1-frame Apex glitch jumps (|dT|>0.4in, |dS|>0.35, or large flip) hold crisply. */
static PanelTRS sample_table(const int16_t (*table)[R99_PANEL_COUNT][10], unsigned nframes,
                             unsigned panel, float time_sec, bool loop, float *out_jump)
{
    if (!table || nframes <= 1)
        return identity_trs();
    const unsigned last = nframes - 1;
    float f = time_sec * R99_PANEL_FPS;
    if (loop) {
        f = fmodf(f, (float)last);
        if (f < 0.0f) f += (float)last;
    } else {
        f = clampf(f, 0.0f, (float)last);
    }
    unsigned f0 = (unsigned)f;
    if (f0 > last) f0 = last;
    unsigned f1 = f0 < last ? f0 + 1 : (loop ? 0 : last);
    float frac = f - (float)f0;

    PanelTRS a = decode_key(table[f0][panel]);
    PanelTRS b = decode_key(table[f1][panel]);
    float dt2 = (b.t[0]-a.t[0])*(b.t[0]-a.t[0]) + (b.t[1]-a.t[1])*(b.t[1]-a.t[1]) + (b.t[2]-a.t[2])*(b.t[2]-a.t[2]);
    float ds = fabsf(b.s[0]-a.s[0]) + fabsf(b.s[1]-a.s[1]) + fabsf(b.s[2]-a.s[2]);
    float qdot = fabsf(a.q[0]*b.q[0] + a.q[1]*b.q[1] + a.q[2]*b.q[2] + a.q[3]*b.q[3]);

    if (out_jump) {
        float act = sqrtf(dt2) * 0.45f + ds * 0.5f + (1.0f - qdot) * 2.0f;
        if (act > *out_jump) *out_jump = act;
    }
    if (dt2 > 0.16f || ds > 0.35f || qdot < 0.80f)
        return frac < 0.5f ? a : b;

    PanelTRS out;
    for (int i = 0; i < 3; ++i) {
        out.t[i] = a.t[i] + (b.t[i] - a.t[i]) * frac;
        out.s[i] = a.s[i] + (b.s[i] - a.s[i]) * frac;
    }
    qnlerp(a.q, b.q, frac, out.q);
    return out;
}

static PanelTRS sample_idle_stage(unsigned stage, unsigned panel, float time_sec, float *out_jump)
{
    switch (stage) {
    case 1: return sample_table(r99_panel_idle1, R99_PANEL_IDLE_FRAMES, panel, time_sec, true, out_jump);
    case 2: return sample_table(r99_panel_idle2, R99_PANEL_IDLE_FRAMES, panel, time_sec, true, out_jump);
    case 3: return sample_table(r99_panel_idle3, R99_PANEL_IDLE_FRAMES, panel, time_sec, true, out_jump);
    default: return identity_trs();
    }
}

static unsigned tr_frames(int kind)
{
    return kind == 0 ? R99_PANEL_TR0_FRAMES :
           kind == 1 ? R99_PANEL_TR1_FRAMES :
           kind == 2 ? R99_PANEL_TR2_FRAMES : 0u;
}

static PanelTRS sample_transition(int kind, unsigned panel, float time_sec, float *out_jump)
{
    switch (kind) {
    case 0: return sample_table(r99_panel_tr0, R99_PANEL_TR0_FRAMES, panel, time_sec, false, out_jump);
    case 1: return sample_table(r99_panel_tr1, R99_PANEL_TR1_FRAMES, panel, time_sec, false, out_jump);
    case 2: return sample_table(r99_panel_tr2, R99_PANEL_TR2_FRAMES, panel, time_sec, false, out_jump);
    default: return identity_trs();
    }
}

static PanelTRS compose_additive(PanelTRS base, PanelTRS delta)
{
    PanelTRS out;
    for (int i = 0; i < 3; ++i) {
        out.t[i] = base.t[i] + delta.t[i];
        out.s[i] = clampf(base.s[i] * delta.s[i], 0.005f, 16.0f);
    }
    qmul(base.q, delta.q, out.q);
    return out;
}

static PanelTRS blend_trs(PanelTRS a, PanelTRS b, float u)
{
    PanelTRS out;
    for (int i = 0; i < 3; ++i) {
        out.t[i] = a.t[i] + (b.t[i] - a.t[i]) * u;
        out.s[i] = clampf(a.s[i] + (b.s[i] - a.s[i]) * u, 0.005f, 16.0f);
    }
    qnlerp(a.q, b.q, u, out.q);
    return out;
}

static const float r99_emissive_base[4] = {0.0f, 1.0f, 2.0f, 6.0f};

static PanelTRS panel_pose(const R99PanelState *p, unsigned i)
{
    if (!p) return identity_trs();
    const unsigned stage = p->stage <= EVO_MAX_STAGE ? p->stage : 0;
    PanelTRS cur = sample_idle_stage(stage, i, p->idle_time, NULL);
    if (p->tr_kind >= 0)
        cur = compose_additive(cur, sample_transition(p->tr_kind, i, p->tr_time, NULL));
    if (p->blend_elapsed < p->blend_duration && p->blend_from_stage != stage) {
        PanelTRS prev = p->blend_from_stage > stage ? p->retract_from[i]
                      : sample_idle_stage(p->blend_from_stage, i, p->idle_time, NULL);
        if (p->blend_elapsed <= 0.f) return prev;
        cur = blend_trs(prev, cur, smooth01(p->blend_elapsed / p->blend_duration));
    }
    return cur;
}

void r99_panel_reset(R99PanelState *p, unsigned stage)
{
    if (!p) return;
    if (stage > EVO_MAX_STAGE) stage = EVO_MAX_STAGE;
    *p = (R99PanelState){
        .stage = stage,
        .idle_time = 0.0f,
        .tr_kind = -1,
        .tr_time = 0.0f,
        .blend_from_stage = stage,
        .blend_elapsed = 1.0f,
        .blend_duration = 0.25f,
        .emissive_cur = r99_emissive_base[stage],
        .glitch_activity = 0.0f,
    };
}

void r99_panel_on_stage(R99PanelState *p, unsigned old_stage, unsigned new_stage)
{
    if (!p) return;
    if (old_stage > EVO_MAX_STAGE) old_stage = EVO_MAX_STAGE;
    if (new_stage > EVO_MAX_STAGE) new_stage = EVO_MAX_STAGE;
    // Snapshot the actual animated pose, even mid-promotion or mid-retraction.
    if (new_stage < old_stage)
        for (unsigned i=0; i<R99_PANEL_COUNT; ++i)
            p->retract_from[i] = panel_pose(p, i);
    p->stage = new_stage;
    p->emissive_cur = r99_emissive_base[new_stage];
    if (new_stage == old_stage) return;

    if (new_stage == old_stage + 1 && old_stage < 3) {
        /* Play the authentic Apex additive mechanical transition clip (0->1, 1->2, or 2->3).
           Reset idle_time to 0 so tr_k(0) + idle_{k+1}(0) cancels seamlessly to the prior stage! */
        p->idle_time = 0.0f;
        p->tr_kind = (int)old_stage;
        p->tr_time = 0.0f;
        p->blend_from_stage = new_stage;
        p->blend_elapsed = p->blend_duration;
    } else if (new_stage > old_stage && new_stage <= 3) {
        /* Multi-stage jump (e.g. Boss instant jump 0->2 or 1->3): play the destination
           stage's mechanical transition clip for crisp deformation feel. */
        p->idle_time = 0.0f;
        p->tr_kind = (int)(new_stage - 1);
        p->tr_time = 0.0f;
        p->blend_from_stage = old_stage;
        p->blend_elapsed = 0.0f;
        p->blend_duration = 0.22f;
    } else {
        /* Demotion / reset (e.g. 3->0): smooth mechanical retract. */
        p->tr_kind = -1;
        p->tr_time = 0.0f;
        p->blend_from_stage = old_stage;
        p->blend_elapsed = 0.0f;
        p->blend_duration = 0.25f;
    }
}

void r99_panel_tick(R99PanelState *p, unsigned stage, float dt)
{
    if (!p) return;
    if (stage > EVO_MAX_STAGE) stage = EVO_MAX_STAGE;
    if (stage != p->stage) {
        r99_panel_on_stage(p, p->stage, stage);
        dt = 0; // The elapsed interval belongs to the preceding stage.
    }

    const float step = isfinite(dt) && dt > 0.0f ? fminf(dt, 0.25f) : 0.0f;
    const float idle_dur = (float)(R99_PANEL_IDLE_FRAMES - 1) / R99_PANEL_FPS;
    p->idle_time = (float)fmod((double)p->idle_time + (double)step, (double)idle_dur);

    if (p->tr_kind >= 0) {
        p->tr_time += step;
        const float tr_dur = (float)(tr_frames(p->tr_kind) - 1) / R99_PANEL_FPS;
        if (p->tr_time >= tr_dur) {
            p->tr_kind = -1;
            p->tr_time = 0.0f;
        }
    }
    if (p->blend_elapsed < p->blend_duration)
        p->blend_elapsed = fminf(p->blend_elapsed + step, p->blend_duration);

    /* Measure instantaneous mechanical glitch activity across the 24 panels for VFX sync. */
    float peak = 0.0f;
    for (unsigned i = 0; i < R99_PANEL_COUNT; ++i) {
        (void)sample_idle_stage(p->stage, i, p->idle_time, &peak);
        if (p->tr_kind >= 0)
            (void)sample_transition(p->tr_kind, i, p->tr_time, &peak);
    }
    float target = clampf(peak, 0.0f, 1.0f);
    if (p->tr_kind >= 0) target = fmaxf(target, 0.75f);
    /* Fast attack, smooth 0.14s decay so glitch VFX pulses feel snappy like 60fps Apex. */
    if (target >= p->glitch_activity)
        p->glitch_activity = target;
    else
        p->glitch_activity = fmaxf(target, p->glitch_activity - step * 6.5f);
}

static void trs_to_3x4(const float bind_pos[3], const float bind_quat[4],
                       PanelTRS delta, float out[3][4])
{
    float q[4];
    qmul(bind_quat, delta.q, q);
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float r[3][3] = {
        {1.0f - 2.0f*(y*y + z*z), 2.0f*(x*y - w*z),        2.0f*(x*z + w*y)},
        {2.0f*(x*y + w*z),        1.0f - 2.0f*(x*x + z*z), 2.0f*(y*z - w*x)},
        {2.0f*(x*z - w*y),        2.0f*(y*z + w*x),        1.0f - 2.0f*(x*x + y*y)},
    };
    float sx = clampf(delta.s[0], 0.005f, 16.0f);
    float sy = clampf(delta.s[1], 0.005f, 16.0f);
    float sz = clampf(delta.s[2], 0.005f, 16.0f);
    for (int row = 0; row < 3; ++row) {
        out[row][0] = r[row][0] * sx;
        out[row][1] = r[row][1] * sy;
        out[row][2] = r[row][2] * sz;
        out[row][3] = bind_pos[row] + delta.t[row];
    }
}

void r99_panel_eval_local(const R99PanelState *p, float out_local[R99_EVO_PANEL_COUNT][3][4])
{
    if (!out_local) return;
    for (unsigned i = 0; i < R99_PANEL_COUNT; ++i) {
        PanelTRS cur = panel_pose(p, i);
        trs_to_3x4(r99_panel_bind_pos[i], r99_panel_bind_quat[i], cur, out_local[i]);
    }
}

// Neutral entity RGB. Pack the intensity field independently of render alpha.
// Main MATL maps [0,1] to [0,4] before model-instance gamma; cb23.yzw = .001.
float r99_vm_body_emission(float intensity)
{
    if (!(intensity > 0.f)) return 0.f;
    float packed = nearbyintf(fminf(20.f, intensity) / 20.f * 256.f);
    float channel = fminf(255.f, packed) / 255.f * 20.f;
    return .001f * powf(4.f * channel, 2.2f);
}

// First-person body only. The snapshot carries the discrete stage scalar;
// edge materials and glass retain their own early-stage illumination.
float r99_vm_body_layer(float stage_scalar)
{
    return stage_scalar == r99_emissive_base[EVO_MAX_STAGE]
        ? r99_vm_body_emission(stage_scalar) : 0.f;
}

float r99_evo_emissive_scalar(const EvoState *s, const R99PanelState *p)
{
    return r99_evo_emissive_scalar_skin(s,p,0);
}

float r99_evo_emissive_scalar_skin(const EvoState *s,const R99PanelState *p,unsigned skin)
{
    static const float rt01[]={0,1.5f,4,10};
    if (!s) return 0.0f;
    const unsigned st = s->stage <= EVO_MAX_STAGE ? s->stage : EVO_MAX_STAGE;
    (void)p;
    return skin==1 ? rt01[st] : r99_emissive_base[st];
}

float r99_evo_flow_speed(const EvoState *s)
{
    (void)s;
    return 1.f; // cb0 scroll rates are per second, not per animation frame.
}

// efct v38: keep simulation in FX_BASE (forward,left,up). Only snapshots
// permute into def_c_base. Emitters share a clock, never tick per draw.
enum {
    FRONT, W1L,W1R,W2L,W2R,W3L,W3R, N1L,N1R,N2L,N2R,
    BRIGHT,DARK,D1L,D1R,D2L,D2R, K1L,K1R,K2L,K2R,K3L,K3R,
    SQL,SQR,LINES,GL,GR, WORLD_FRONT,WL,WR, EMITTERS, // slot 31 remains the R33 color stream
    HEX_BL,HEX_BR,HEX_FL,HEX_FR,RT_CLOCKS
};
typedef struct { unsigned level,max; float rate,life_min,life_max,duration; } Emitter;
#define PAIR(...) {__VA_ARGS__},{__VA_ARGS__}
static const Emitter emitters[RT_CLOCKS]={
    {1,2,32,.5f,.5f,0},
    PAIR(3,2,8,.10f,.15f,0), PAIR(1,2,16,.2f,.2f,0), PAIR(2,2,8,.10f,.15f,0),
    PAIR(3,2,4,.05f,.10f,0), PAIR(3,2,16,.05f,.10f,0),
    {0,1,64,.015f,.05f,.20f},{0,1,16,.015f,.05f,.20f},
    PAIR(0,1,30,.05f,.15f,.20f), PAIR(0,1,30,.05f,.10f,.20f),
    PAIR(0,2,32,.05f,.10f,.2f), PAIR(0,2,30,.05f,.10f,.2f), PAIR(0,2,30,.05f,.10f,.2f),
    PAIR(0,16,50,.05f,.10f,.15f), {0,3,128,.03f,.1f,.2f},
    PAIR(0,20,16,.05f,.10f,.30f),
    {0,1,0,.2f,.2f,0}, PAIR(0,4,32,.05f,.1f,.2f),
    {0}, PAIR(3,4,16,.10f,.15f,0), PAIR(2,4,16,.10f,.20f,0)
};
#undef PAIR
_Static_assert(EMITTERS==31 && RT_CLOCKS<=36,"emitter clocks");

static float random_range(R99VfxState *v,unsigned id,float a,float b)
{
    v->seed[id]=v->seed[id]*1664525u+1013904223u;
    return a+(b-a)*(v->seed[id]>>8)*(1.f/16777216.f);
}

static void spawn_fx(R99VfxState *v,unsigned id,float age)
{
    const Emitter *e=&emitters[id];
    unsigned live=0;
    for(unsigned i=0;i<v->count;i++) {
        const R99Particle *p=&v->pool[i];
        if(p->emitter==id && p->age-age<p->life-1e-7f) ++live;
    }
    if(live>=e->max || v->count>=sizeof(v->pool)/sizeof(v->pool[0])) return;
    const float side=(id==W1R||id==W2R||id==W3R||id==N1R||id==N2R||id==D1R||id==D2R||
                      id==K1R||id==K2R||id==K3R||id==SQR||id==GR||id==WR)?-1.f:1.f;
#define RAND(a,b) random_range(v,id,a,b)
    R99Particle p={.emitter=id,.age=age,.life=RAND(e->life_min,e->life_max),.radius=1,.alpha=1,.z=4};
    switch(id) {
    case FRONT:
        p.z=0; p.radius=.98f;
        if(v->skin && v->stage<3) p.life=RAND(.10f,.15f);
        if(v->stage==3) { p.life=RAND(.05f,.10f); p.y=RAND(-.1f,.1f); }
        break;
    case BRIGHT: case DARK:
        p.z=0; p.radius=id==DARK?1.01f:1.f;
        p.y=id==DARK?RAND(.3f,.6f):RAND(0,.5f);
        if(RAND(0,1)<.5f) p.y=-p.y;
        p.alpha=v->skin && id==BRIGHT?1.f:RAND(0,1);
        break;
    case W1L: case W1R: case K1L: case K1R:
        p.x=RAND(0,2); p.y=side*RAND(1,1.5f); break;
    case W2L: case W2R: case K2L: case K2R:
        p.x=RAND(9.5f,15); p.y=side*1.2f; p.radius=RAND(1.2f,1.5f); break;
    case W3L: case W3R:
        p.x=RAND(3,9); p.y=side*RAND(1,1.5f); p.radius=1.5f; break;
    case K3L: case K3R:
        p.x=RAND(4.5f,9.5f); p.y=side*1.5f; break;
    case N1L: case N1R: case D1L: case D1R:
        p.x=RAND(-2.5f,2); p.y=side; p.radius=id>=D1L?RAND(1.2f,1.5f):RAND(1,1.5f); break;
    case N2L: case N2R: case D2L: case D2R:
        p.x=RAND(9.5f,15); p.y=side; p.radius=id>=D1L?RAND(1,2):RAND(1,1.5f); break;
    case SQL: case SQR:
        p.x=RAND(0,15); p.y=side*1.5f; p.z=RAND(4,4.5f); p.vy=side*RAND(0,30);
        p.radius=.1f+1.9f*powf(RAND(0,1),10.f); p.roll=RAND(0,6.2831853f); break;
    case LINES:
        p.x=RAND(0,20); p.radius=RAND(.05f,1); p.color=RAND(0,1);
        p.vx=RAND(-1,1); p.vy=RAND(-1,1); p.vz=RAND(-.2f,.2f); break;
    case GL: case GR:
        // OP 163 defines CP2 -> CP1, init 83 samples nine points, then init 89 offsets.
        // Use the emission clock, not the number of surviving particles.
        p.x=RAND(5,-12);
        p.y=8.f-5.5f*((unsigned)(v->next[id])%9)/8.f+(id==GL?2.5f:-9.f);
        p.z=3.f+4.f;
        p.vx=side*70; p.vy=-50;
        p.radius=RAND(4,5); p.alpha=RAND(25,50)/255.f; break;
    case HEX_BL: case HEX_BR:
        p.x=RAND(3,0); p.y=id==HEX_BR?-1.8f:0; p.z=RAND(.5f,-.5f); break;
    case HEX_FL: case HEX_FR:
        p.x=RAND(10,id==HEX_FR?3.5f:0); p.y=id==HEX_FR?-2.f:0; p.z=0; break;
    case WORLD_FRONT: p.z=0; break;
    case WL: case WR:
        p.x=RAND(0,15); p.y=side*RAND(1.5f,2); p.vy=side*RAND(10,25); p.radius=RAND(1.2f,1.5f); break;
    }
    if((id>=D1L && id<=K3R) || id==WL || id==WR) {
        p.roll=RAND(-6.2831853f,6.2831853f);
        // 1P kill panels: OP151 +1c draws a separate sign before OP157.
        // Do not change 3P emitters. Host PRNG remains emitter-local.
        if(id<=K3R && RAND(0,1)<.5f) p.roll=-p.roll;
        // OP157: only 01_drk starts at -360 deg; 02_drk and wpn start at 0.
        float yaw_min=(id==D1L || id==D1R || (!v->skin && id>=WL))?-6.2831853f:0.f;
        p.yaw=RAND(yaw_min,6.2831853f);
    }
#undef RAND
    v->pool[v->count++]=p;
}

static void expire_fx(R99VfxState *v,float dt,bool restart)
{
    unsigned keep=0;
    for(unsigned i=0;i<v->count;i++) {
        R99Particle p=v->pool[i];
        p.age+=dt;
        if(p.age<p.life && !(restart && p.emitter>=BRIGHT && p.emitter<EMITTERS)) v->pool[keep++]=p;
    }
    v->count=keep;
}

// Bijective 32-bit finalizer over disjoint (level, emitter) keys.
static unsigned stream_seed(unsigned stage,unsigned id,unsigned run_seed)
{
    unsigned key=id<32?stage*32u+id:128u+stage*4u+(id-32);
    unsigned x=(0x99ab123u+key)^run_seed;
    x=(x^(x>>16))*0x7feb352du;
    x=(x^(x>>15))*0x846ca68bu;
    return x^(x>>16);
}

void r99_vfx_tick(R99VfxState *v,unsigned stage,float dt,bool trigger)
{
    r99_vfx_tick_skin(v,stage,0,dt,trigger);
}

void r99_vfx_tick_skin(R99VfxState *v,unsigned stage,unsigned skin,float dt,bool trigger)
{
    skin=skin==1;
    unsigned clocks=skin?RT_CLOCKS:EMITTERS;
    // One material clock per frame, independent of visibility and level changes.
    // Ignore a host stall, not an interval between two draws of this model.
    if(v->initialized && isfinite(dt) && dt>0 && dt<1)
        v->material_time+=(double)dt*r99_evo_flow_speed(NULL);
    if(!v->initialized || v->stage!=stage || v->skin!=skin) {
        unsigned color_seed=v->initialized && v->skin==skin?v->seed[EMITTERS]:stream_seed(stage,EMITTERS,v->run_seed);
        *v=(R99VfxState){.stage=stage,.skin=skin,.initialized=true,.material_time=v->material_time,.run_seed=v->run_seed};
        for(unsigned i=0;i<clocks;i++) v->seed[i]=stream_seed(stage,i,v->run_seed);
        v->seed[EMITTERS]=color_seed;
        if(stage>=2) v->glitch_color=random_range(v,EMITTERS,0,1);
        dt=0;
    }
    if(!isfinite(dt) || dt<0) dt=0;
    v->time+=dt;
    if(v->bursting) v->burst+=dt;
    // Keep particles alive for capacity checks at sub-frame emission times.
    if(trigger) expire_fx(v,0,true);
    for(unsigned i=0;i<v->count;i++) v->pool[i].age+=dt;
    if(trigger) {
        // The spare stream after the emitter clocks belongs to the kill parent.
        v->burst_color=random_range(v,EMITTERS,0,1);
        v->bursting=true; v->burst=0;
        for(unsigned i=BRIGHT;i<EMITTERS;i++) v->next[i]=0;
        for(unsigned i=0;i<20;i++) { spawn_fx(v,SQL,0); spawn_fx(v,SQR,0); }
        spawn_fx(v,WORLD_FRONT,0);
    }
    for(unsigned id=0;id<clocks;id++) {
        const Emitter *e=&emitters[id];
        bool kill=id>=BRIGHT && id<EMITTERS;
        if(!e->rate || stage<e->level || (kill && !v->bursting)) continue;
        double now=kill?v->burst:v->time;
        double *next=&v->next[id];
        if(id==W2L||id==W2R||(id>=N1L && id<=N2R)) {
            // OP24 has a separate noise clock, not OP27's fractional output.
            if(now-*next>1.0) *next=now-.5;
            while(*next<=now) {
                spawn_fx(v,id,(float)(now-*next));
                *next+=1.0/random_range(v,id,1,e->rate);
            }
            continue;
        }
        // OP27 1424EB9DC..1424EBA60: integrate the active interval,
        // consume whole births even at capacity, distribute accepted births
        // over this step. next holds the cumulative ordinal, not seconds.
        double end=e->duration?fmin(now,e->duration):now;
        double total=floor(end*e->rate);
        if(total<=*next) continue;
        double start=fmax(0.,now-fmin(dt,1.));
        if(start>=end) { *next=total; continue; }
        if(dt>1) *next=floor(start*e->rate);
        unsigned available=e->max;
        for(unsigned i=0;i<v->count && available;i++) {
            const R99Particle *p=&v->pool[i];
            if(p->emitter==id && p->age<p->life) --available;
        }
        unsigned births=(unsigned)fmin(total-*next,available);
        for(unsigned i=0;i<births;i++) {
            double when=start+(end-start)*(i+1)/births;
            spawn_fx(v,id,(float)(now-when));
            ++*next;
        }
        *next=total;
    }
    expire_fx(v,0,false);
    if(v->burst>=.4) v->bursting=false;
}

static const float pulse[][2]={
    {0.000000000f,0.000000000f},
    {0.038603000f,0.000000000f},
    {0.086397000f,1.000000000f},
    {0.152574003f,1.000000000f},
    {0.242647007f,0.000000000f},
    {0.316175997f,0.000000000f},
    {0.387867987f,1.000000000f},
    {0.500000000f,1.000000000f},
    {0.531250000f,0.000000000f},
    {0.617646992f,0.000000000f},
    {0.707720995f,1.000000000f},
    {0.867646992f,1.000000000f},
    {0.917279005f,0.000000000f},
    {1.000000000f,0.000000000f}
};
static const float front[][2]={
    {0.000000000f,0.000000000f},
    {0.434639990f,0.983606994f},
    {1.000000000f,0.000000000f}
};
static const float panel[][2]={
    {0.000000000f,0.000000000f},
    {0.033280998f,0.000000000f},
    {0.500681996f,1.000000000f},
    {0.998161972f,0.000000000f}
};
static const float shell[][2]={
    {0.000000000f,0.000000000f},
    {0.441929996f,0.991804004f},
    {1.000000000f,0.000000000f}
};
static const float square_alpha[][2]={
    {0.000000000f,0.000000000f},
    {0.034864999f,1.000000000f},
    {0.997596979f,1.000000000f}
};
static const float square_radius[][2]={
    {0.000000000f,0.000000000f},
    {0.011094000f,1.000000000f},
    {0.045959000f,0.088785000f},
    {0.993991017f,1.000000000f}
};
static const float square_flash[][2]={
    {0.000000000f,0.000000000f},
    {0.011094000f,1.000000000f},
    {0.045959000f,0.088785000f},
    {1.000000000f,0.000000000f}
};
static const float line_flash[][2]={
    {0.000000000f,0.000000000f},
    {0.064975999f,1.000000000f},
    {0.152138993f,0.714953005f},
    {0.294770002f,0.425233990f},
    {0.527733982f,0.156542003f},
    {0.751188993f,0.072430000f},
    {1.000000000f,0.000000000f}
};
static const float glow_radius[][2]={
    {0.000000000f,0.000000000f},
    {0.037765000f,1.000000000f},
    {1.000000000f,0.000000000f}
};
static const float glow_length[][2]={
    {0.000000000f,0.000000000f},
    {0.194929004f,0.474299014f},
    {0.470681012f,0.789719999f},
    {1.000000000f,1.000000000f}
};
static const float glow_flash[][2]={
    {0.000000000f,0.979507983f},
    {0.074216001f,0.007086000f},
    {0.104425997f,1.000000000f},
    {0.496571004f,0.799180984f},
    {0.757202029f,0.524590015f},
    {1.000000000f,0.000000000f}
};
static const float world_front[][2]={{0,0},{.014263f,1},{1,0}};
static const float dlight_curve[][2]={
    {0,0},{.093502f,.726636f},{.201268f,.892523f},{.248811f,.607477f},
    {.347068f,.320093f},{.5f,1},{.62916f,.432243f},{.748019f,.415888f},
    {.832013f,.668224f},{.900158f,.301402f},{1,0}
};
static float graph(const float xy[][2],unsigned n,float u)
{
    for(unsigned i=1;i<n;i++) if(u<=xy[i][0]) {
        float f=(u-xy[i-1][0])/(xy[i][0]-xy[i-1][0]);
        return xy[i-1][1]+f*(xy[i][1]-xy[i-1][1]);
    }
    return xy[n-1][1];
}
static float graph_mapped(const float xy[][2],unsigned n,float u,float lo,float hi)
{
    return lo+(hi-lo)*graph(xy,n,u);
}
#define CURVE(name,lo,hi) graph_mapped(name,sizeof(name)/sizeof(name[0]),u,lo,hi)

static float srgb_to_lin(float c)
{
    return c <= .04045f ? c / 12.92f : powf((c + .055f) / 1.055f, 2.4f);
}

// OP135: store linear intensity as sRGB; the model-instance writer then
// uses the transparent MATL [0,1] range and gamma 2.2. Alpha is independent.
static float front_instance(float gain)
{
    float lin=gain*gain;
    float encoded=lin<=.0031308f ? 12.92f*lin : 1.055f*powf(lin,1.f/2.4f)-.055f;
    return powf(encoded,2.2f);
}

static float linear_mix(float a,float b,float t)
{
    float lo=srgb_to_lin(a/255.f),hi=srgb_to_lin(b/255.f);
    return lo+(hi-lo)*t;
}

static void kill_rgb(float rgb[3],float t)
{
    rgb[0]=linear_mix(21,172,t);
    rgb[1]=linear_mix(179,0,t);
    rgb[2]=linear_mix(201,255,t);
}

static void sprite_fx(R99FxSpriteBatch *b,const R99Particle *p,float x,float y,float z,const float parent[3],bool rt)
{
    const float u=p->age/p->life;
    R99FxSprite *s=&b->items[b->count++];
    // OP 143 +0x36: GL uses current - previous, GR and lines previous - current.
    const float dir=p->emitter==GL?1.f:-1.f;
    *s=(R99FxSprite){.pos={y,z,x},.trail_dir={dir*p->vy,dir*p->vz,dir*p->vx},.angle=p->roll};
    float attr23,base_rgb[3];
    const float *rgb=parent;
    if(p->emitter==SQL || p->emitter==SQR) {
        s->type=R99_SQUARE;
        s->width=s->height=p->radius*CURVE(square_radius,.1f,.2f);
        attr23=CURVE(square_flash,2,10);
        s->col[3]=CURVE(square_alpha,0,1);
    } else {
        if(p->emitter==LINES) {
            float speed=sqrtf(p->vx*p->vx+p->vy*p->vy+p->vz*p->vz);
            s->type=R99_LINE;
            s->height=clampf(speed,.5f,2);
            s->width=.5f*fminf(p->radius,s->height);
            if(rt) {
                base_rgb[0]=linear_mix(201,25,p->color);
                base_rgb[1]=linear_mix(21,0,p->color);
                base_rgb[2]=linear_mix(21,255,p->color);
            } else kill_rgb(base_rgb,p->color);
            rgb=base_rgb;
            attr23=rt?1.f:CURVE(line_flash,0,.5f);
            s->col[3]=1;
        } else {
            s->type=R99_GLOW;
            s->width=.5f*p->radius*CURVE(glow_radius,0,1);
            // Both glow renderers set +0x35. 1425268D5..142526953 replaces
            // displacement magnitude and inverse dt with 1 before attr10 and limits.
            s->height=clampf(CURVE(glow_length,.5f,1),9,200);
            attr23=CURVE(glow_flash,0,2);
            s->col[3]=p->alpha;
        }
    }
    for(unsigned j=0;j<3;j++) s->col[j]=fminf(rgb[j]*attr23,4.f);
}

static R99FxModelInst *model_fx(R99FxFrame *out,unsigned part,float x,float y,float z,
                                float scale,float roll,float yaw,float rgb,float alpha)
{
    R99FxModelInst *m=&out->models[out->count++];
    float a=cosf(roll),b=sinf(roll),c=cosf(yaw),d=sinf(yaw);
    // Yaw around local up, roll around local forward.
    *m=(R99FxModelInst){.part=part,.mode=part>=16?R99_FX_MODE_WPN_PBR:
                          part>=11?R99_FX_MODE_CUTOUT:R99_FX_MODE_TRANSPARENT,
        .mod={rgb,rgb,rgb,alpha},.local={{scale*c*a,-scale*c*b,scale*d,y},
        {scale*b,scale*a,0,z},{-scale*d*a,scale*d*b,scale*c,x}}};
    m->exposure_half=part==10 || part==11;
    return m;
}

// Source supplies a linear scale, not the Apex adaptation texture. Do
// not convert a channel tint, an unset snapshot or NaN to invented EV.
float r99_exposure_scalar(const float rgb[3])
{
    return isfinite(rgb[0]) && rgb[0]>0 && rgb[0]==rgb[1] && rgb[1]==rgb[2] ? rgb[0] : 1.f;
}

// t61(0,0)=E, t61(1,0)=ln E. The net emission term after post is
// E * exp(-rate*ln E). OP135 overrides the material rate on FRONT.
// Apply only to VM effects: the host already lights the base surfaces.
float r99_emission_response(const R99FxModelInst *m,float exposure)
{
    if (!(exposure>0) || !isfinite(exposure) || exposure==1.f) return 1.f;
    if (m->exposure_half) return sqrtf(exposure);
    switch(m->mode) {
    case R99_FX_MODE_TRANSPARENT:
    case R99_FX_MODE_TRANSPARENT_RT:
    case R99_FX_MODE_G2_TRANSPARENT:
    case R99_FX_MODE_G2_OPAQUE:
        return exposure;
    default: return 1.f; // Hex, cutout and weapon: MATL +0xc0 = 1.
    }
}

static void tint_fx(R99FxModelInst *m,float r,float g,float b)
{
    m->mod[0]*=srgb_to_lin(r/255.f);
    m->mod[1]*=srgb_to_lin(g/255.f);
    m->mod[2]*=srgb_to_lin(b/255.f);
}

// EndCap-only decay: represent stationary instances analytically, not as
// repeated OP27 births. OP33 1424F1FEE..1424F200C dispatches by
// mode + 5*normalizeAge. +80 wraps, +84 scales time, +88 divides by life.
// Mode 0 replaces alpha (142513A1C); mode 1 multiplies the birth value
// (142512B32, 142513E12). Keep the R33 graph convention separate.
static void rt01_residents(const R99VfxState *v,bool world,R99FxFrame *out)
{
    static const float root[][2]={{0,.991803f},{.486499f,0},{1,1}};
    static const float triangle[][2]={{0,0},{.5f,1},{1,0}};
    float u=(float)fmod(v->time,1.);
    if(v->stage==2) {
        if(world) model_fx(out,9,0,0,0,1,0,0,1,1); // N37
        else {
            R99FxModelInst *m=model_fx(out,10,0,0,0,1,0,0,1,CURVE(root,.5f,.6f));
            m->mode=R99_FX_MODE_G2_TRANSPARENT;
            tint_fx(m,110,88,244);
        }
    }
    if(!world && v->stage==3) {
        // N34: r5apex_dx12 OP135 142521DA4..142521DC2 forwards nonnegative
        // skin 2. Studio 141DA4432 sets row 0; 141DA4458 jge keeps it.
        // 141DA9E0C..141DA9E17 also zeroes invalid indices. M1, not a skip.
        R99FxModelInst *m=model_fx(out,24,0,0,.04f,1,0,0,1.2f*1.2f,1);
        m->mode=R99_FX_MODE_G2_OPAQUE;
        m->exposure_half=1;
    }
    // N38 OP29 asks for 16 at the same CP; only two fit. OP33.18
    // 14251293A..142512957 uses seconds, not the EndCap life of 0.1 s.
    u=(float)fmod(v->time/4.,1.);
    float alpha=(220.f/255.f)*(v->time==0?1.f:CURVE(triangle,.9f,1));
    for(unsigned i=0;i<2;i++)
        model_fx(out,22,0,0,0,1,0,0,1,alpha)->mode=R99_FX_MODE_G2_TRANSPARENT;
    if(!world || v->stage>=2) {
        unsigned level=world?3:v->stage;
        float gain=level==3?5.f:(float)level;
        // OP33.16: 142513818..142513835 divides by life before wrapping.
        static const double life[]={0,1,.2,.1};
        u=(float)fmod(v->time/(life[level]*.4),1.);
        float a=v->time==0?(level==3?1.f:50.f/255.f):CURVE(triangle,.6f,1);
        R99FxModelInst *m=model_fx(out,23,0,0,0,1,0,0,gain*gain,a);
        m->mode=R99_FX_MODE_HEX;
        tint_fx(m,255,72,72);
    }
}

void r99_vfx_snapshot(const R99VfxState *v,bool world,float ads,R99FxFrame *out)
{
    out->count=out->sprites.count=0;
    out->time=(float)v->material_time;
    (void)ads; // Apex 1P kill FX remain visible through ADS.
    float parent[3];
    if(v->skin) {
        parent[0]=linear_mix(21,174,v->burst_color);
        parent[1]=linear_mix(47,0,v->burst_color);
        parent[2]=linear_mix(201,255,v->burst_color);
    } else kill_rgb(parent,v->burst_color);
    out->dlight=(R99FxDlight){.pos={0,3,5},.radius=50};
    if(v->bursting && v->burst<.15) {
        float u=fmodf((float)v->burst/(v->skin?.30f:2.f),1.f);
        float alpha=CURVE(dlight_curve,.5f,1);
        static const float cyan[]={93,221,249},red[]={249,93,93};
        for(unsigned j=0;j<3;j++) out->dlight.col[j]=srgb_to_lin((v->skin?red:cyan)[j]/255.f)*alpha;
    }
    if(v->skin && v->stage && v->stage<=3) rt01_residents(v,world,out);
    else if(v->stage && v->stage<=3) {
        float u=fmodf((float)v->time/.60f,1.f),t=v->glitch_color;
        if(world) {
            static const float lo[]={0,.2f,.6f,.9f},hi[]={0,.4f,.7f,1};
            model_fx(out,9,0,0,0,v->stage==1?1.05f:1.f,0,0,1,CURVE(pulse,lo[v->stage],hi[v->stage]));
        } else {
            // r99_s20_lvl3_base_mdl (0xD6E8FDCE19C4BA48) is spawned by lvl1/2/3 at delay 0;
            // its Lifespan Decay has m_nOpEndCapState == 1 (EndCap-only), so it persists
            // throughout Stages 1-3 with its own f5c=1.0 and rgba=(255,255,255,255).
            model_fx(out,9,0,0,0,1,0,0,1,1);
            // Only lvl3's parent renders an additional pulsing 1.08x outer shell.
            if(v->stage==3) {
                R99FxModelInst *m=model_fx(out,9,0,0,0,1.08f,0,0,1,CURVE(pulse,.5f,.7f));
                m->mod[0]=linear_mix(120,228,t);
                m->mod[1]=linear_mix(235,177,t);
                m->mod[2]=linear_mix(251,252,t);
            }
        }
    }
    for(unsigned i=0;i<v->count;i++) {
        const R99Particle *p=&v->pool[i];
        unsigned id=p->emitter;
        if(id>=HEX_BL) {
            if((!world || v->stage==3) && out->count<R99_MAX_MODELS) {
                // N42 really uses hex_back. OP89 already offsets the right pair.
                model_fx(out,id==HEX_FL?26:25,p->x,p->y,p->z,1,0,0,4,1)->mode=R99_FX_MODE_HEX;
            }
            continue;
        }
        if(world ? !(id>=W1L && id<=W3R) && id<WORLD_FRONT : id>=WORLD_FRONT) continue;
        float age=p->age,u=age/p->life;
        // Glow has OP 143 but no OP 55: velocity only defines the trail.
        if(id==GL || id==GR) age=0;
        float x=p->x+p->vx*age,z=p->z+p->vz*age;
        float y=p->y+p->vy*((id==SQL||id==SQR)?-expm1f(-.7f*age)/.7f:age);
        if(id>=SQL && id<=GR) {
            if(out->sprites.count<R99_MAX_SPRITES) sprite_fx(&out->sprites,p,x,y,z,parent,v->skin);
            continue;
        }
        if(out->count>=R99_MAX_MODELS) continue;
        unsigned part;
        float f5c=1,alpha=p->alpha;
        if(id==FRONT) {
            if(v->skin) {
                static const float rt_front[][2]={{0,0},{.514513f,.995902f},{1,0}};
                float a=CURVE(rt_front,v->stage==3?.5f:1.f,1.f);
                model_fx(out,10,x,y,z,p->radius,0,0,1,a)->mode=R99_FX_MODE_TRANSPARENT_RT;
                continue;
            }
            static const float gain[]={0,.20f,.45f,.80f};
            model_fx(out,10,x,y,z,p->radius,p->roll,p->yaw,
                     front_instance(gain[v->stage]),CURVE(front,.5f,1));
            continue;
        } else if(id==BRIGHT || id==DARK) {
            part=v->skin && id==BRIGHT?10:11; f5c=id==BRIGHT; alpha*=CURVE(shell,0,1);
        } else if(id==WORLD_FRONT) {
            part=v->skin?11:10; f5c=1.2f; alpha=CURVE(world_front,0,1); // part 11 carries cutout VXD
        } else if(id>=WL) {
            part=id==WL || v->skin?12:14; f5c=1.5f;
        } else if((id>=N1L && id<=N2R) || (id>=D1L && id<=D2R)) {
            unsigned j=id>=D1L?id-D1L:id-N1L;
            // 1P kill nodes reuse the left CAST on both sides (unlike idle).
            part=12+j/2+(id<D1L?2*(j%2):0); f5c=id<D1L; alpha=CURVE(panel,0,1);
        } else {
            unsigned j=id>=K1L?id-K1L:id-W1L;
            part=16+j/2+(id<K1L?3*(j%2):0);
        }
        R99FxModelInst *model=model_fx(out,part,x,y,z,p->radius,p->roll,p->yaw,f5c*f5c,alpha);
        if(v->skin) {
            if(id==BRIGHT) model->mode=R99_FX_MODE_G2_OPAQUE;
            if(id>=N1L && id<=N2R) tint_fx(model,86,97,255);
            if(id>=WORLD_FRONT) {
                model->mode=R99_FX_MODE_CUTOUT;
                tint_fx(model,252,105,72);
            }
        }
        model->use_particle_basis=!world && id>=D1L && id<=K3R;
    }
}
#undef CURVE
