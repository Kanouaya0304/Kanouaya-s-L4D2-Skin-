#ifndef VFX_D3D9_H
#define VFX_D3D9_H

#include "vfx_sim.h"
#include "r99_evo.h"
#include "pbr_d3d9.h"

#include <stdint.h>

typedef struct {
    VfxSimInput sim;
    float view[16], projection[16];
    uint32_t device_generation, epoch, view_epoch;
    bool used_bones, material_only;
    bool has_vfx_bright;
    float vfx_bright_scale;
    PBRFrameSnapshot pbr;
    R99FxFrame r99_fx; // variable-length payload, keep last
} VfxFrameSnapshot;

typedef struct {
    unsigned device_generation, frames_drawn, draw_calls, queue_drops;
    unsigned failures, consecutive_errors;
    long last_error;
    bool ready, failed;
    bool last_used_gpu_vp, last_used_bones;
    unsigned last_vp_w, last_vp_h;
    float last_vp_minz, last_vp_maxz;
    unsigned last_total_verts;
} VfxD3D9Stats;

void vfx_d3d9_on_device(void *device, bool is_dxvk);
void *vfx_d3d9_retain_device(bool *is_dxvk);
void vfx_d3d9_set_enabled(bool enabled);
void vfx_d3d9_discard_frames(void);
void vfx_d3d9_discard_viewmodel(void);
bool vfx_d3d9_is_ready(void);
bool vfx_d3d9_is_healthy(void);
VfxD3D9Stats vfx_d3d9_get_stats(void);
bool vfx_d3d9_prepare_snapshot(VfxFrameSnapshot *snapshot);
void vfx_d3d9_report_failure(long error);
bool vfx_d3d9_submit_frame(const VfxFrameSnapshot *snapshot, void *call_queue);
bool vfx_d3d9_submit_threat(bool begin, uint32_t frame_id, void *call_queue);
bool vfx_d3d9_shutdown(void);

#endif
