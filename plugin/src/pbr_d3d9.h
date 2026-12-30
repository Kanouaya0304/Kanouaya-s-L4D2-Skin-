#ifndef PBR_D3D9_H
#define PBR_D3D9_H
#include "kmat_format.h"
#include <stdbool.h>

#include <math.h>
#define SHELL_EJECT_MAX 24
typedef struct { float mat[3][4], age_norm; } ShellEjectInstance;
typedef struct {
    uint64_t born;
    float origin[3], velocity[3], basis[3][3], omega[3], life;
} ShellEject;
typedef struct {
    ShellEject items[SHELL_EJECT_MAX];
    unsigned next, pending, seed;
    float player[3];
    uint64_t requested;
} ShellEjectPool;

static inline float shell_eject_noise(unsigned *seed)
{
    *seed=*seed*1664525u+1013904223u;
    return (*seed>>8)*(2.f/16777216.f)-1.f;
}

static inline void shell_eject_request(ShellEjectPool *p,uint64_t now_us)
{
    if(p->pending<SHELL_EJECT_MAX) ++p->pending;
    ++p->seed;
    p->requested=now_us;
}

static inline void shell_eject_spawn(ShellEjectPool *p,const float m[3][4],uint64_t now_us)
{
    if(now_us<p->requested) return;
    if(now_us-p->requested>150000) p->pending=0;
    while(p->pending) {
        unsigned seed=(p->seed- --p->pending)*2654435769u;
        ShellEject *b=p->items+p->next;
        p->next=(p->next+1)%SHELL_EJECT_MAX;
        b->born=now_us;
        b->life=.625f+.075f*shell_eject_noise(&seed);
        float vx=90.f+10.f*shell_eject_noise(&seed);
        // Hold pose: the original -50 crosses the reticle; -34 guarantees >6 ips right.
        float vy=-14.5f-19.5f*shell_eject_noise(&seed);
        static const float transform[3][3]={ // transpose(L4D2 shell) * Apex shell
            {0.871649889f,-0.438311067f,-0.219321604f},
            {-0.450211941f,-0.892913557f,-0.004801397f},
            {-0.193739596f,0.102935057f,-0.975641418f}
        };
        for(int i=0;i<3;i++) {
            float *a=b->basis[i];
            for(int j=0;j<3;j++)
                a[j]=m[i][0]*transform[0][j]+m[i][1]*transform[1][j]+m[i][2]*transform[2][j];
            // L4D2 shell-local translation to the Apex shell socket, then clearance.
            static const float delta[3]={-.014767500f,.422476310f,-1.415302210f};
            b->origin[i]=m[i][3]+m[i][0]*delta[0]+m[i][1]*delta[1]+m[i][2]*delta[2]+.25f*a[0];
            b->velocity[i]=vx*a[0]+vy*a[1]+p->player[i];
            b->omega[i]=6.28318531f*(i==0?1.f:1.5f+.75f*shell_eject_noise(&seed));
            if(shell_eject_noise(&seed)<0) b->omega[i]=-b->omega[i];
        }
    }
}

// wpn_shelleject_pistol_fp. See r99_shell_assets.py for the two-pose bounds.
static inline void shell_eject_spawn_r99(ShellEjectPool *p,const float m[3][4],uint64_t now_us)
{
    if(now_us<p->requested) return;
    if(now_us-p->requested>150000) p->pending=0;
    static const float transform[3][3]={
        {.939681341f,-.004987162f,-.342014393f},
        {.005309409f,.999985897f,.000005880f},
        {.342009568f,-.001821414f,.939694596f}
    };
    // Both sockets coincide (delta=0); offset along Apex X clears the receiver.
    while(p->pending) {
        unsigned seed=(p->seed- --p->pending)*2654435769u;
        ShellEject *b=p->items+p->next;
        p->next=(p->next+1)%SHELL_EJECT_MAX;
        b->born=now_us;
        b->life=10.f;
        // Rotate the EFCT (100,50..150,0) fan -64 degrees without changing speed.
        float y=100.f+50.f*shell_eject_noise(&seed);
        float vx=.438371147f*100.f+.898794046f*y;
        float vy=-.898794046f*100.f+.438371147f*y;
        for(int i=0;i<3;i++) {
            float *a=b->basis[i];
            for(int j=0;j<3;j++)
                a[j]=m[i][0]*transform[0][j]+m[i][1]*transform[1][j]+m[i][2]*transform[2][j];
            b->origin[i]=m[i][3]+1.45f*a[0];
            b->velocity[i]=vx*a[0]+vy*a[1]+p->player[i];
            b->omega[i]=6.28318531f*(i==0?1.f:1.5f+.75f*shell_eject_noise(&seed));
            if(shell_eject_noise(&seed)<0) b->omega[i]=-b->omega[i];
        }
    }
}

// Evaluate at absolute time so repeated submissions and skipped frames do not change spin.
static inline bool shell_eject_sample(const ShellEject *b,uint64_t now_us,ShellEjectInstance *out)
{
    if(!b->life||now_us<b->born) return false;
    float t=(now_us-b->born)*1e-6f;
    if(t>=b->life) return false;
    out->age_norm=t/b->life;
    float u=(1-out->age_norm)/.15f;
    float scale=u>=1?1:u*u*(3-2*u);
    // Drag .01 at reference 30 Hz. Integrated exponential series, dt <= .21.
    float d=.01f*30.f*t;
    float h=.5f-d*(1.f/6-d*(1.f/24-d*(1.f/120-d*(1.f/720-d/5040))));
    float travel=t*(1-d*h),fall=400.f*t*t*h;
    if(t>.70f) { // Outside the short-life series range.
        travel=-expm1f(-d)/.3f;
        fall=(400.f/.3f)*(t-travel);
    }
    const float *v=b->omega;
    float speed=sqrtf(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
    float half=.5f*t*speed,k=speed>1e-4f?sinf(half)/speed:0;
    float x=k*v[0],y=k*v[1],z=k*v[2],w=cosf(half);
    float r[3][3]={{1-2*(y*y+z*z),2*(x*y-w*z),2*(x*z+w*y)},
                   {2*(x*y+w*z),1-2*(x*x+z*z),2*(y*z-w*x)},
                   {2*(x*z-w*y),2*(y*z+w*x),1-2*(x*x+y*y)}};
    for(int i=0;i<3;i++) {
        const float *a=b->basis[i];
        for(int j=0;j<3;j++)
            out->mat[i][j]=scale*(a[0]*r[0][j]+a[1]*r[1][j]+a[2]*r[2][j]);
        out->mat[i][3]=b->origin[i]+travel*b->velocity[i]-(i==2?fall:0);
    }
    return true;
}


typedef struct {
    bool active, draw_iron_sight, world, r99;
    uint8_t optic; // 0 = no additional frame, 1/2 = HCOG
    float time_sec, instance_rgb[3], main_tint_scale, metal_scale, gloss_scale;
    float vm_camera_scale; // VM-only; missing snapshots use neutral exposure.
    bool skip_glass_history;
    bool has_brightness; // Distinguish an unset snapshot from intentional 0%/0%.
    float dark_bright_scale, vfx_bright_scale;
    uint32_t bone_count;
    float bones[PBR_MAX_BONES][3][4];
    bool has_ammo;
    int ammo_clip, ammo_max;
    uint32_t skin_variant; // 0 rt03, 1 rt01, 2 main, 3 rt02
    uint8_t shell_count;
    ShellEjectInstance shells[SHELL_EJECT_MAX];
} PBRFrameSnapshot;

static inline void pbr_set_emission(PBRFrameSnapshot *s, unsigned stage, float boost)
{
    // All four settings specify scalar intensity. The material supplies the hue.
    const float intensity = .5f * (stage + 1);
    const float piston = intensity * (1.f + .45f * boost);
    for (int j = 0; j < 3; ++j) s->instance_rgb[j] = piston;
    s->main_tint_scale = intensity * (1.f + .35f * boost);
}

typedef struct { int clip, lights, tier; } PBRAmmoDisplay;

static inline PBRAmmoDisplay pbr_ammo_display(const PBRFrameSnapshot *s)
{
    int n=s->ammo_clip<0?0:s->ammo_clip>99?99:s->ammo_clip;
    int cap=s->ammo_max<=0?40:s->ammo_max>99?99:s->ammo_max;
    int lights=(4*n+cap-1)/cap;
    return (PBRAmmoDisplay){n,lights>4?4:lights,5*n>3*cap?0:3*n>cap?1:2};
}

typedef struct {
    bool pack_loaded, ready, world_ready, failed, last_has_map_cube, last_host_srgb, compact_rg;
    unsigned frames_drawn, failures, consecutive_errors, skin_count;
    unsigned world_draws, world_skin, world_models, world_sprites;
    long world_result;
    long last_error;
    unsigned rt_w, rt_h, rt_scale, last_host_rt_fmt, last_num_lights;
    float last_light_scale, last_room_luma;
    unsigned warmup_ms;
    long warmup_hr, latency_hr;
    unsigned prior_latency, current_latency;
} PBRD3D9Stats;

typedef struct {
    float vp[16], eye[4], ambient[6][4], axes[3][4], tint[4], env_scale;
    float light_info[20][4], native[6][4], light_scale;
    unsigned lights;
} PBROverrideEnv;

void pbr_d3d9_set_pack_path(const wchar_t *path);
bool pbr_d3d9_get_bone_table(KMATBone out_bones[PBR_MAX_BONES], uint32_t *out_count);
bool pbr_d3d9_is_ready(void);
PBRD3D9Stats pbr_d3d9_get_stats(void);
PBRD3D9Stats pbr_d3d9_get_r99_stats(void);
// Render owner calls these with the shared VFX render lock held exclusively.
void pbr_d3d9_on_device(void *device);
void pbr_d3d9_on_lost_device(void);
void pbr_restore_latency(void);
void pbr_d3d9_shutdown(void);
long pbr_d3d9_render_frame(void *device, const PBRFrameSnapshot *snap,
                              const float *view, const float *projection);
long pbr_d3d9_render_override(void *device, const PBRFrameSnapshot *snap,
                                 const float *view, const float *projection, const PBROverrideEnv *env);
#endif
