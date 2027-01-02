#ifndef VFX_SIM_H
#define VFX_SIM_H

#include <stdbool.h>
#include <stdint.h>

enum {
    VFX_ATTACHMENT_COUNT = 12,
    MAX_DRIFT_PARTICLES = 160,
    MAX_GLOW_VERTS = 192,
    MAX_SHELL_VERTS = 3264,
    MAX_DRIFT_VERTS = MAX_DRIFT_PARTICLES * 6,
    MAX_PLUME_VERTS = 768,
    MAX_RIBBON_VERTS = 4096,
    MAX_FORK_VERTS = 576,
    MAX_MUZZLE_CORE_VERTS = 12,
    MAX_MUZZLE_CLOUD_VERTS = 18,
    MAX_MUZZLE_JET_VERTS = 18,
    R99_MUZZLE_SHOT_MAX = 8,
    MAX_R99_MUZZLE_SMOKE_VERTS = 96,
    MAX_R99_MUZZLE_BASE_VERTS = 48,
    MAX_R99_MUZZLE_FINGER_VERTS = 192,
    MAX_R99_MUZZLE_SPARK_VERTS = 192
};

typedef struct {
    float age;
    float origin[3], x[3], y[3], z[3], player_vel[3];
    uint32_t seed;
} R99MuzzleShot;

typedef struct {
    float pos[3], uv[4], parm[4], col[4];
} VfxVertex;

_Static_assert(sizeof(VfxVertex) == 60, "SM3 particle vertex stride");

typedef struct {
    bool valid;
    float mat[3][4];
} VfxAttachPose;

typedef struct {
    float pos[3], radius, spin, age_norm, seed, heat, alpha;
} VfxDriftParticle;

typedef struct {
    bool active;
} VfxDriftSlot;

typedef struct {
    VfxDriftSlot slots[MAX_DRIFT_PARTICLES];
    bool has_prev_base;
} VfxDriftPool;

typedef struct {
    unsigned stage;
    float time_sec, ads_eased;
    bool burst_active;
    float burst_age;
    bool burst_is_levelup;
    uint32_t arc_event; /* Stable across render passes; main ribbon and plume. */
    float cam_origin[3], cam_forward[3];
    VfxAttachPose attachments[VFX_ATTACHMENT_COUNT];
    VfxAttachPose base_pose;  /* def_c_base world transform */
    unsigned drift_count;
    VfxDriftParticle drift[MAX_DRIFT_PARTICLES];
    VfxAttachPose muzzle_pose; /* muzzle_flash attachment world transform (+X forward) */
    bool muzzle_active;
    float muzzle_age;
    uint32_t muzzle_seed;
    uint32_t skin_variant; /* Resolved PBR selection, 0 for legacy packs. */
    unsigned r99_muzzle_count;
    R99MuzzleShot r99_muzzle_shots[R99_MUZZLE_SHOT_MAX];
} VfxSimInput;

typedef struct {
    unsigned glow_count, shell_count, drift_count, plume_count, ribbon_count, fork_count;
    unsigned muzzle_core_count, muzzle_cloud_count, muzzle_jet_count;
    unsigned r99_smoke_count, r99_base_count, r99_finger_count, r99_spark_count;
    VfxVertex shell[MAX_SHELL_VERTS], drift[MAX_DRIFT_VERTS];
    VfxVertex glow[MAX_GLOW_VERTS], plume[MAX_PLUME_VERTS];
    VfxVertex ribbon[MAX_RIBBON_VERTS], fork[MAX_FORK_VERTS];
    VfxVertex muzzle_core[MAX_MUZZLE_CORE_VERTS];
    VfxVertex muzzle_cloud[MAX_MUZZLE_CLOUD_VERTS];
    VfxVertex muzzle_jet[MAX_MUZZLE_JET_VERTS];
    VfxVertex r99_smoke[MAX_R99_MUZZLE_SMOKE_VERTS];
    VfxVertex r99_base[MAX_R99_MUZZLE_BASE_VERTS];
    VfxVertex r99_finger[MAX_R99_MUZZLE_FINGER_VERTS];
    VfxVertex r99_spark[MAX_R99_MUZZLE_SPARK_VERTS];
} VfxSimBatch;

typedef struct {
    uint8_t glow[3], shell[3], shell_kill[3], plume[3], plume_end[3], electric[3];
} VfxPalette;

float vfx_shell_base_energy(const VfxSimInput *in);
const VfxPalette *vfx_palette(const VfxSimInput *in);
void vfx_drift_reset(VfxDriftPool *pool);
void vfx_drift_tick(VfxDriftPool *pool, VfxSimInput *sim, float dt);
// CPU remap and immutable triangle order for slow and fast shells.
typedef struct {
    uint16_t source[MAX_SHELL_VERTS], indices[MAX_SHELL_VERTS];
    unsigned vertices, count;
} VfxShellLayout;
void vfx_shell_layouts(VfxShellLayout layouts[2]);
void vfx_sim_build_indexed(const VfxSimInput *input, VfxSimBatch *batch,
                           const VfxShellLayout layouts[2], unsigned *shell_mode);
void vfx_sim_build(const VfxSimInput *input, VfxSimBatch *batch);
void vfx_sim_build_muzzle_only(const VfxSimInput *input, VfxSimBatch *batch,
                               float size_scale, float alpha_scale);
void vfx_sim_build_r99_muzzle(const VfxSimInput *input, VfxSimBatch *batch);

#endif
