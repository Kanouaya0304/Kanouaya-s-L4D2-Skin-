#ifndef R99_EVO_H
#define R99_EVO_H

#include "evo_state.h"
#include "vfx_sim.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { R99_EVO_PANEL_COUNT = 24 };
typedef struct { float t[3], q[4], s[3]; } R99PanelTRS;

typedef struct {
    unsigned stage;
    float idle_time;
    /* Active mechanical transition animation (0: 0->1, 1: 1->2, 2: 2->3, -1: none). */
    int tr_kind;
    float tr_time;
    /* Smooth fallback blend when jumping across non-adjacent stages (e.g. 0->3 start_max/reset). */
    unsigned blend_from_stage;
    float blend_elapsed;
    float blend_duration;
    R99PanelTRS retract_from[R99_EVO_PANEL_COUNT];
    float emissive_cur;
    float glitch_activity; /* 0..1 instantaneous mechanical glitch activity for VFX sync */
} R99PanelState;

void r99_panel_reset(R99PanelState *p, unsigned stage);
void r99_panel_on_stage(R99PanelState *p, unsigned old_stage, unsigned new_stage);
void r99_panel_tick(R99PanelState *p, unsigned stage, float dt);

/* Evaluate all 24 side panel local 3x4 transforms in def_c_base space (includes bind pose + TRS). */
void r99_panel_eval_local(const R99PanelState *p, float out_local[R99_EVO_PANEL_COUNT][3][4]);

static inline void r99_apply_panels(float bones[][3][4],const float local[][3][4])
{
    const float (*base)[4]=bones[65];
    for(unsigned p=0;p<R99_EVO_PANEL_COUNT;p++)
        for(unsigned i=0;i<3;i++) for(unsigned j=0;j<4;j++)
            bones[66+p][i][j]=base[i][0]*local[p][0][j]+base[i][1]*local[p][1][j]+
                base[i][2]*local[p][2][j]+(j==3?base[i][3]:0.f);
}

/* Exact Apex react_v23_outurbana emissive scalar: Stage 0=0, 1=1, 2=2, 3=6. */
float r99_vm_body_emission(float intensity);
float r99_vm_body_layer(float stage_scalar);
float r99_evo_emissive_scalar_skin(const EvoState *s,const R99PanelState *p,unsigned skin);
float r99_evo_emissive_scalar(const EvoState *s, const R99PanelState *p);

/* UV1 dynamic glitch flow speed multiplier (constant across stages and bursts). */
float r99_evo_flow_speed(const EvoState *s);

enum { R99_FX_MODE_WPN_PBR, R99_FX_MODE_CUTOUT, R99_FX_MODE_TRANSPARENT,
       R99_FX_MODE_TRANSPARENT_RT, R99_FX_MODE_G2_TRANSPARENT, R99_FX_MODE_G2_OPAQUE, R99_FX_MODE_HEX };
enum { R99_SQUARE, R99_LINE, R99_GLOW, R99_LIGHT, R99_MAX_MODELS=64, R99_MAX_SPRITES=96 };
typedef struct {
    float local[3][4], mod[4];
    uint8_t mode, part, use_particle_basis, exposure_half;
} R99FxModelInst;

float r99_exposure_scalar(const float rgb[3]);
float r99_emission_response(const R99FxModelInst *m,float exposure);
typedef struct {
    float pos[3], trail_dir[3], width, height, angle, col[4];
    uint8_t type;
} R99FxSprite;
typedef struct { R99FxSprite items[R99_MAX_SPRITES]; unsigned count; } R99FxSpriteBatch;
typedef struct { float pos[3],col[3],radius; } R99FxDlight;
typedef struct {
    R99FxModelInst models[R99_MAX_MODELS];
    unsigned count;
    float time;
    R99FxSpriteBatch sprites;
    R99FxDlight dlight;
} R99FxFrame;

// Only the active prefixes are consumed. Never retain pointers to producer memory.
static inline void r99_copy_fx(R99FxFrame *dst,const R99FxFrame *src)
{
    dst->time=src->time;
    dst->dlight=src->dlight;
    dst->count=src->count;
    dst->sprites.count=src->sprites.count;
    memcpy(dst->models,src->models,src->count*sizeof(*src->models));
    memcpy(dst->sprites.items,src->sprites.items,src->sprites.count*sizeof(*src->sprites.items));
}

typedef struct {
    float age,life,x,y,z,vx,vy,vz,radius,roll,yaw,color,alpha;
    unsigned emitter;
} R99Particle;
typedef struct {
    unsigned stage,skin,seed[36],count,run_seed;
    bool initialized;
    double time,burst,next[36],material_time;
    bool bursting;
    float burst_color,glitch_color;
    R99Particle pool[192];
} R99VfxState;
void r99_vfx_tick_skin(R99VfxState *v,unsigned stage,unsigned skin,float dt,bool trigger);
void r99_vfx_tick(R99VfxState *v,unsigned stage,float dt,bool trigger);
void r99_vfx_snapshot(const R99VfxState *v,bool world,float ads,R99FxFrame *out);

#endif
