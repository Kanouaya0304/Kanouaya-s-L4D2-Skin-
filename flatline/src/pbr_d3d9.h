#ifndef PBR_D3D9_H
#define PBR_D3D9_H
#include "kmat_format.h"
#include <stdbool.h>

typedef struct {
    bool active, draw_iron_sight, world;
    uint8_t optic; // 0 = no additional frame, 1/2 = HCOG
    float time_sec, instance_rgb[3], main_tint_scale, metal_scale, gloss_scale;
    bool has_brightness; // Distinguish an unset snapshot from intentional 0%/0%.
    float dark_bright_scale, vfx_bright_scale;
    uint32_t bone_count;
    float bones[PBR_MAX_BONES][3][4];
    bool has_ammo;
    int ammo_clip, ammo_max;
    uint32_t skin_variant; // 0 rt03, 1 rt01, 2 main, 3 rt02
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
