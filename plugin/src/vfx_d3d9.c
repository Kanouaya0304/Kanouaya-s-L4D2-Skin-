#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>

#include "sdk_offsets.h"
#include "vfx_d3d9.h"
#include "r99_evo.h"
#include "vfx_shaders_ps30.h"
#include "vfx_textures_dds.h"
#include "vfx_muzzle_assets.h"
#include "r99_muzzle_assets.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
    QUEUE_CAPACITY = 8, WORLD_QUEUE_CAPACITY = 32, RESET_TABLE_CAPACITY = 8, ERROR_LIMIT = 3,
    VERTEX_CAPACITY = MAX_GLOW_VERTS + MAX_SHELL_VERTS + MAX_DRIFT_VERTS +
                      MAX_PLUME_VERTS + MAX_RIBBON_VERTS + MAX_FORK_VERTS +
                      MAX_MUZZLE_CLOUD_VERTS + MAX_MUZZLE_JET_VERTS + MAX_MUZZLE_CORE_VERTS
};
enum {
    PASS_GLOW, PASS_SHELL, PASS_DRIFT, PASS_PLUME, PASS_RIBBON, PASS_FORK,
    PASS_MUZZLE_CLOUD, PASS_MUZZLE_JET, PASS_MUZZLE_CORE, PASS_COUNT
};
enum { PS_GLOW, PS_VENT_SHELL, PS_DRIFT, PS_PLUME, PS_ELECTRIC, PS_MUZZLE, PS_COUNT };
enum { VFX_MUZZLE_TEX_CORE = 0, VFX_MUZZLE_TEX_CLOUD = 1, VFX_MUZZLE_TEX_JET = 2, VFX_MUZZLE_TEX_COUNT = 3 };
enum { R99_MUZZLE_TEX_FINGER = 0, R99_MUZZLE_TEX_BASE = 1, R99_MUZZLE_TEX_SPARK = 2, R99_MUZZLE_TEX_SMOKE = 3, R99_MUZZLE_TEX_COUNT = 4 };
_Static_assert(MAX_R99_MUZZLE_SMOKE_VERTS + MAX_R99_MUZZLE_BASE_VERTS +
               MAX_R99_MUZZLE_FINGER_VERTS + MAX_R99_MUZZLE_SPARK_VERTS <= VERTEX_CAPACITY,
               "R99 muzzle batch fits dynamic VB");

typedef HRESULT (STDMETHODCALLTYPE *ResetFn)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);
_Static_assert(offsetof(IDirect3DDevice9Vtbl, Reset) == D3D9_Reset * sizeof(void *), "D3D9 Reset ABI");
_Static_assert(offsetof(VfxVertex, uv) == 12 && offsetof(VfxVertex, parm) == 28 &&
               offsetof(VfxVertex, col) == 44, "SM3 particle vertex offsets");

typedef struct {
    const IDirect3DDevice9Vtbl *table;
    ResetFn original;
    bool installed;
} ResetHook;

typedef struct {
    IDirect3DTexture9 *texture;
    bool default_pool;
} VfxTexture;

typedef struct {
    IDirect3DDevice9 *device;
    bool is_dxvk, in_reset;
    IDirect3DVertexShader9 *vs;
    IDirect3DPixelShader9 *ps[PS_COUNT];
    IDirect3DPixelShader9 *r99_smoke_ps;
    IDirect3DVertexDeclaration9 *decl;
    IDirect3DVertexBuffer9 *dynamic_vb;
    IDirect3DStateBlock9 *state_block;
    IDirect3DIndexBuffer9 *shell_ib;
    VfxShellLayout shells[2];
    unsigned shell_mode;
    bool shell_attempted;
    VfxTexture textures[VFX_TEX_COUNT];
    VfxTexture muzzle_textures[VFX_MUZZLE_TEX_COUNT];
    VfxTexture r99_muzzle_textures[R99_MUZZLE_TEX_COUNT];
    ResetHook reset_hooks[RESET_TABLE_CAPACITY];
    volatile LONG generation, ready, enabled, epoch, view_epoch;
    VfxD3D9Stats stats;
    VfxSimBatch batch;
} Renderer;

static Renderer renderer = {.enabled = true};
static SRWLOCK render_lock = SRWLOCK_INIT;
static volatile LONG plain_device;
static volatile LONG shutting_down, publishers, queue_cursor, queue_drops, resets_in_flight;

typedef struct Functor Functor;
typedef struct {
    LONG (SDK_THISCALL *add_ref)(Functor *);
    LONG (SDK_THISCALL *release)(Functor *);
    void *(SDK_THISCALL *destroy)(Functor *, unsigned);
    void (SDK_THISCALL *invoke)(Functor *);
} FunctorVtable;

struct Functor {
    const FunctorVtable *vtable;
    uint32_t user_id, reserved;
    volatile LONG refs;
    VfxFrameSnapshot snapshot;
};

_Static_assert(offsetof(FunctorVtable, add_ref) == FUNCTOR_AddRef * sizeof(void *) &&
               offsetof(FunctorVtable, release) == FUNCTOR_Release * sizeof(void *) &&
               offsetof(FunctorVtable, destroy) == FUNCTOR_Dtor * sizeof(void *) &&
               offsetof(FunctorVtable, invoke) == FUNCTOR_Invoke * sizeof(void *) &&
               offsetof(Functor, refs) == 0x0c, "Retail CFunctor ABI");

static Functor queue_slots[QUEUE_CAPACITY + WORLD_QUEUE_CAPACITY]; // world draws cannot starve viewmodels

enum { THREAT_QUEUE_CAPACITY = 64 };
typedef struct ThreatFunctor ThreatFunctor;
typedef struct {
    LONG (SDK_THISCALL *add_ref)(ThreatFunctor *);
    LONG (SDK_THISCALL *release)(ThreatFunctor *);
    void *(SDK_THISCALL *destroy)(ThreatFunctor *, unsigned);
    void (SDK_THISCALL *invoke)(ThreatFunctor *);
} ThreatFunctorVtable;

struct ThreatFunctor {
    const ThreatFunctorVtable *vtable;
    uint32_t user_id, reserved;
    volatile LONG refs;
    uint32_t device_generation, epoch, frame_id;
    bool begin;
};

_Static_assert(offsetof(ThreatFunctor, refs) == 0x0c, "Retail Threat CFunctor ABI");
static ThreatFunctor threat_slots[THREAT_QUEUE_CAPACITY];
static volatile LONG threat_cursor;
static void r99_threat_begin(IDirect3DDevice9 *dev, uint32_t frame_id);
static void r99_threat_end(IDirect3DDevice9 *dev);

static LONG atomic_read(volatile LONG *value)
{
    return InterlockedCompareExchange(value, 0, 0);
}

#define RELEASE(type, ptr) do { if (ptr) { type##_Release(ptr); (ptr) = NULL; } } while (0)
#define DEVICE(method, ...) IDirect3DDevice9_##method(dev, __VA_ARGS__)
#define TRY(call) do { hr = (call); if (FAILED(hr)) return hr; } while (0)

static void release_default(void)
{
    RELEASE(IDirect3DVertexBuffer9, renderer.dynamic_vb);
    RELEASE(IDirect3DStateBlock9, renderer.state_block);
    RELEASE(IDirect3DIndexBuffer9, renderer.shell_ib);
    renderer.shell_attempted = false;
    for (unsigned i = 0; i < VFX_TEX_COUNT; ++i)
        if (renderer.textures[i].default_pool)
            RELEASE(IDirect3DTexture9, renderer.textures[i].texture);
    for (unsigned i = 0; i < VFX_MUZZLE_TEX_COUNT; ++i)
        if (renderer.muzzle_textures[i].default_pool)
            RELEASE(IDirect3DTexture9, renderer.muzzle_textures[i].texture);
    for (unsigned i = 0; i < R99_MUZZLE_TEX_COUNT; ++i)
        if (renderer.r99_muzzle_textures[i].default_pool)
            RELEASE(IDirect3DTexture9, renderer.r99_muzzle_textures[i].texture);
}

static void release_resources(void)
{
    release_default();
    RELEASE(IDirect3DVertexShader9, renderer.vs);
    RELEASE(IDirect3DVertexDeclaration9, renderer.decl);
    for (unsigned i = 0; i < PS_COUNT; ++i)
        RELEASE(IDirect3DPixelShader9, renderer.ps[i]);
    RELEASE(IDirect3DPixelShader9, renderer.r99_smoke_ps);
    for (unsigned i = 0; i < VFX_TEX_COUNT; ++i) {
        RELEASE(IDirect3DTexture9, renderer.textures[i].texture);
        renderer.textures[i].default_pool = false;
    }
    for (unsigned i = 0; i < VFX_MUZZLE_TEX_COUNT; ++i) {
        RELEASE(IDirect3DTexture9, renderer.muzzle_textures[i].texture);
        renderer.muzzle_textures[i].default_pool = false;
    }
    for (unsigned i = 0; i < R99_MUZZLE_TEX_COUNT; ++i) {
        RELEASE(IDirect3DTexture9, renderer.r99_muzzle_textures[i].texture);
        renderer.r99_muzzle_textures[i].default_pool = false;
    }
}

static ResetHook *find_reset_hook(const IDirect3DDevice9Vtbl *table)
{
    for (unsigned i = 0; i < RESET_TABLE_CAPACITY; ++i)
        if (renderer.reset_hooks[i].table == table)
            return &renderer.reset_hooks[i];
    return NULL;
}

static HRESULT STDMETHODCALLTYPE hook_Reset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *params)
{
    InterlockedIncrement(&resets_in_flight);
    AcquireSRWLockExclusive(&render_lock);
    const ResetHook *hook = find_reset_hook(dev->lpVtbl);
    const ResetFn original = hook ? hook->original : NULL;
    const LONG generation = atomic_read(&renderer.generation);
    if (renderer.device == dev) {
        release_default();
        pbr_d3d9_on_lost_device();
        renderer.in_reset = true;
        InterlockedExchange(&renderer.ready, 0);
    }
    ReleaseSRWLockExclusive(&render_lock);

    const HRESULT result = original ? original(dev, params) : D3DERR_INVALIDCALL;

    AcquireSRWLockExclusive(&render_lock);
    if (renderer.device == dev && atomic_read(&renderer.generation) == generation && SUCCEEDED(result)) {
        InterlockedIncrement(&renderer.generation);
        renderer.in_reset = false;
        pbr_d3d9_on_device(dev);
        renderer.stats.failed = false;
        renderer.stats.consecutive_errors = 0;
        renderer.stats.last_error = 0;
        InterlockedExchange(&renderer.ready, 1);
    }
    ReleaseSRWLockExclusive(&render_lock);
    InterlockedDecrement(&resets_in_flight);
    return result;
}

static bool replace_reset(const IDirect3DDevice9Vtbl *table, ResetFn expected, ResetFn replacement)
{
    void *volatile *slot = (void *volatile *)&table->Reset;
    DWORD old_protection;
    if (!VirtualProtect((void *)slot, sizeof(*slot), PAGE_READWRITE, &old_protection))
        return false;
    const bool exchanged = InterlockedCompareExchangePointer(slot, (void *)replacement,
                                                            (void *)expected) == (void *)expected;
    DWORD ignored;
    VirtualProtect((void *)slot, sizeof(*slot), old_protection, &ignored);
    return exchanged;
}

static bool install_reset(const IDirect3DDevice9Vtbl *table)
{
    ResetHook *hook = find_reset_hook(table);
    if (hook && hook->installed)
        return true;  // A later overlay can still chain through our entry.
    if (!hook) {
        for (unsigned i = 0; i < RESET_TABLE_CAPACITY; ++i)
            if (!renderer.reset_hooks[i].table) {
                hook = &renderer.reset_hooks[i];
                break;
            }
    }
    const ResetFn original = table->Reset;
    if (!hook || !original || original == hook_Reset ||
        !replace_reset(table, original, hook_Reset))
        return false;
    *hook = (ResetHook){table, original, true};
    return true;
}

void vfx_d3d9_on_device(void *device, bool is_dxvk)
{
    IDirect3DDevice9 *dev = device;
    if (!dev)
        return;
    AcquireSRWLockExclusive(&render_lock);
    if (renderer.device == dev) {
        ReleaseSRWLockExclusive(&render_lock);
        return;
    }
    InterlockedExchange(&renderer.ready, 0);
    InterlockedIncrement(&renderer.generation);
    InterlockedIncrement(&renderer.epoch);
    pbr_d3d9_on_lost_device();
    release_resources();
    RELEASE(IDirect3DDevice9, renderer.device);
    renderer.in_reset = false;
    renderer.is_dxvk = is_dxvk;
    renderer.stats.failed = false;
    renderer.stats.consecutive_errors = 0;
    renderer.stats.last_error = 0;
    InterlockedExchange(&shutting_down, 0);
    // The callback owns its incoming reference. Keep our own until shutdown.
    IDirect3DDevice9_AddRef(dev);
    renderer.device = dev;
    if (install_reset(dev->lpVtbl)) {
        pbr_d3d9_on_device(dev);
        InterlockedExchange(&renderer.ready, 1);
    } else {
        renderer.stats.failed = true;
        renderer.stats.last_error = D3DERR_INVALIDCALL;
    }
    ReleaseSRWLockExclusive(&render_lock);
}

void *vfx_d3d9_retain_device(bool *is_dxvk)
{
    AcquireSRWLockShared(&render_lock);
    IDirect3DDevice9 *dev = renderer.device;
    if (dev)
        IDirect3DDevice9_AddRef(dev);
    *is_dxvk = renderer.is_dxvk;
    ReleaseSRWLockShared(&render_lock);
    return dev;
}

void vfx_d3d9_set_enabled(bool enabled)
{
    AcquireSRWLockExclusive(&render_lock);
    if (!enabled) pbr_restore_latency();
    if (atomic_read(&renderer.enabled) != enabled) {
        InterlockedIncrement(&renderer.epoch);
        InterlockedExchange(&renderer.enabled, enabled);
    }
    ReleaseSRWLockExclusive(&render_lock);
}

static void discard_epoch(volatile LONG *epoch)
{
    // An already executing draw owns its snapshot. Invalidate queued draws
    // immediately; only Ex can have a device latency setting to restore.
    if (atomic_read(&plain_device)) {
        InterlockedIncrement(epoch);
        return;
    }
    AcquireSRWLockExclusive(&render_lock);
    InterlockedIncrement(epoch);
    pbr_restore_latency();
    ReleaseSRWLockExclusive(&render_lock);
}

void vfx_d3d9_discard_frames(void) { discard_epoch(&renderer.epoch); }
void vfx_d3d9_discard_viewmodel(void) { discard_epoch(&renderer.view_epoch); }

bool vfx_d3d9_is_ready(void)
{
    return atomic_read(&renderer.ready) != 0 && !atomic_read(&shutting_down);
}

bool vfx_d3d9_is_healthy(void)
{
    AcquireSRWLockShared(&render_lock);
    const bool healthy = renderer.device && !renderer.stats.failed;
    ReleaseSRWLockShared(&render_lock);
    return healthy;
}

VfxD3D9Stats vfx_d3d9_get_stats(void)
{
    AcquireSRWLockShared(&render_lock);
    VfxD3D9Stats stats = renderer.stats;
    stats.device_generation = (unsigned)atomic_read(&renderer.generation);
    stats.queue_drops = (unsigned)atomic_read(&queue_drops);
    stats.ready = vfx_d3d9_is_ready();
    ReleaseSRWLockShared(&render_lock);
    return stats;
}

bool vfx_d3d9_prepare_snapshot(VfxFrameSnapshot *snapshot)
{
    snapshot->view_epoch = (uint32_t)atomic_read(&renderer.view_epoch);
    snapshot->epoch = (uint32_t)atomic_read(&renderer.epoch);
    snapshot->device_generation = (uint32_t)atomic_read(&renderer.generation);
    return atomic_read(&renderer.enabled) && vfx_d3d9_is_ready();
}

static void record_failure(HRESULT hr)
{
    ++renderer.stats.failures;
    renderer.stats.last_error = hr;
    if (++renderer.stats.consecutive_errors >= ERROR_LIMIT) {
        renderer.stats.failed = true;
        InterlockedExchange(&renderer.ready, 0);
        release_resources();
    }
}

void vfx_d3d9_report_failure(long error)
{
    AcquireSRWLockExclusive(&render_lock);
    if (atomic_read(&renderer.enabled) && vfx_d3d9_is_ready())
        record_failure((HRESULT)error);
    ReleaseSRWLockExclusive(&render_lock);
}

static HRESULT upload_mips(IDirect3DTexture9 *tex, const VfxDxt5TexDesc *desc)
{
    UINT width = desc->width, height = desc->height;
    size_t offset = desc->data_offset;
    const size_t end = offset + desc->data_size;
    for (UINT level = 0; level < desc->mip_count; ++level) {
        const UINT row_bytes = ((width + 3) / 4) * 16, rows = (height + 3) / 4;
        D3DLOCKED_RECT lock;
        HRESULT hr;
        TRY(IDirect3DTexture9_LockRect(tex, level, &lock, NULL, 0));
        const bool valid = lock.pBits && lock.Pitch >= (INT)row_bytes &&
                           offset + (size_t)row_bytes * rows <= end;
        if (valid) {
            for (UINT row = 0; row < rows; ++row) {
                memcpy((char *)lock.pBits + (size_t)row * lock.Pitch, vfx_tex_blob + offset, row_bytes);
                offset += row_bytes;
            }
        }
        TRY(IDirect3DTexture9_UnlockRect(tex, level));
        if (!valid)
            return D3DERR_INVALIDCALL;
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
    }
    return offset == end ? D3D_OK : D3DERR_INVALIDCALL;
}

static HRESULT create_texture(IDirect3DDevice9 *dev, unsigned index)
{
    const VfxDxt5TexDesc *desc = &vfx_tex_descs[index];
    IDirect3DTexture9 *tex = NULL, *upload = NULL;
    const UINT w = desc->width, h = desc->height, levels = desc->mip_count;
    HRESULT hr = DEVICE(CreateTexture, w, h, levels, 0, D3DFMT_DXT5, D3DPOOL_MANAGED, &tex, NULL);
    const bool fallback = FAILED(hr);
    if (fallback) {
        hr = DEVICE(CreateTexture, w, h, levels, 0, D3DFMT_DXT5, D3DPOOL_SYSTEMMEM, &upload, NULL);
        if (SUCCEEDED(hr))
            hr = upload_mips(upload, desc);
        if (SUCCEEDED(hr))
            hr = DEVICE(CreateTexture, w, h, levels, 0, D3DFMT_DXT5, D3DPOOL_DEFAULT, &tex, NULL);
        if (SUCCEEDED(hr))
            hr = DEVICE(UpdateTexture, (IDirect3DBaseTexture9 *)upload, (IDirect3DBaseTexture9 *)tex);
        RELEASE(IDirect3DTexture9, upload);
    } else {
        hr = upload_mips(tex, desc);
    }
    if (FAILED(hr)) {
        RELEASE(IDirect3DTexture9, tex);
    } else {
        renderer.textures[index] = (VfxTexture){tex, fallback};
    }
    return hr;
}

static HRESULT upload_bgra(IDirect3DTexture9 *tex, UINT size, const unsigned char *bgra)
{
    D3DLOCKED_RECT lock;
    HRESULT hr;
    TRY(IDirect3DTexture9_LockRect(tex, 0, &lock, NULL, 0));
    const UINT row_bytes = size * 4u;
    const bool valid = lock.pBits && lock.Pitch >= (INT)row_bytes;
    if (valid) {
        for (UINT row = 0; row < size; ++row)
            memcpy((char *)lock.pBits + (size_t)row * lock.Pitch, bgra + (size_t)row * row_bytes, row_bytes);
    }
    TRY(IDirect3DTexture9_UnlockRect(tex, 0));
    return valid ? D3D_OK : D3DERR_INVALIDCALL;
}

static HRESULT create_muzzle_texture(IDirect3DDevice9 *dev, unsigned index)
{
    static const struct { UINT size; const unsigned char *data; } desc[VFX_MUZZLE_TEX_COUNT] = {
        [VFX_MUZZLE_TEX_CORE]  = {VFX_MUZZLE_CORE_SIZE,  vfx_muzzle_core_bgra},
        [VFX_MUZZLE_TEX_CLOUD] = {VFX_MUZZLE_CLOUD_SIZE, vfx_muzzle_cloud_bgra},
        [VFX_MUZZLE_TEX_JET]   = {VFX_MUZZLE_JET_SIZE,   vfx_muzzle_jet_bgra},
    };
    IDirect3DTexture9 *tex = NULL, *upload = NULL;
    const UINT s = desc[index].size;
    HRESULT hr = DEVICE(CreateTexture, s, s, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, NULL);
    const bool fallback = FAILED(hr);
    if (fallback) {
        hr = DEVICE(CreateTexture, s, s, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &upload, NULL);
        if (SUCCEEDED(hr))
            hr = upload_bgra(upload, s, desc[index].data);
        if (SUCCEEDED(hr))
            hr = DEVICE(CreateTexture, s, s, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL);
        if (SUCCEEDED(hr))
            hr = DEVICE(UpdateTexture, (IDirect3DBaseTexture9 *)upload, (IDirect3DBaseTexture9 *)tex);
        RELEASE(IDirect3DTexture9, upload);
    } else {
        hr = upload_bgra(tex, s, desc[index].data);
    }
    if (FAILED(hr))
        RELEASE(IDirect3DTexture9, tex);
    else
        renderer.muzzle_textures[index] = (VfxTexture){tex, fallback};
    return hr;
}

static bool r99_muzzle_lz4_decode(const unsigned char *src, size_t src_len, unsigned char *dst, size_t dst_len)
{
    size_t i = 0, o = 0;
    while (i < src_len) {
        unsigned tok = src[i++];
        size_t lit = tok >> 4;
        if (lit == 15) {
            unsigned b;
            do { if (i >= src_len) return false; b = src[i++]; lit += b; } while (b == 255);
        }
        if (i + lit > src_len || o + lit > dst_len) return false;
        memcpy(dst + o, src + i, lit);
        i += lit; o += lit;
        if (i == src_len) return o == dst_len;
        if (i + 2 > src_len) return false;
        size_t off = (size_t)src[i] | ((size_t)src[i + 1] << 8);
        i += 2;
        if (!off || off > o) return false;
        size_t match = (tok & 15u) + 4u;
        if ((tok & 15u) == 15u) {
            unsigned b;
            do { if (i >= src_len) return false; b = src[i++]; match += b; } while (b == 255);
        }
        if (o + match > dst_len) return false;
        while (match--) { dst[o] = dst[o - off]; ++o; }
    }
    return o == dst_len;
}

static HRESULT create_r99_muzzle_texture(IDirect3DDevice9 *dev, unsigned index)
{
    static const struct { UINT size; const unsigned char *lz4; UINT lz4_len; } desc[R99_MUZZLE_TEX_COUNT] = {
        [R99_MUZZLE_TEX_FINGER] = {R99_MUZZLE_FINGER_SIZE, r99_muzzle_finger_lz4, sizeof(r99_muzzle_finger_lz4)},
        [R99_MUZZLE_TEX_BASE]   = {R99_MUZZLE_BASE_SIZE,   r99_muzzle_base_lz4,   sizeof(r99_muzzle_base_lz4)},
        [R99_MUZZLE_TEX_SPARK]  = {R99_MUZZLE_SPARK_SIZE,  r99_muzzle_spark_lz4,  sizeof(r99_muzzle_spark_lz4)},
        [R99_MUZZLE_TEX_SMOKE]  = {R99_MUZZLE_SMOKE_SIZE,  r99_muzzle_smoke_lz4,  sizeof(r99_muzzle_smoke_lz4)},
    };
    const UINT s = desc[index].size;
    const size_t raw_bytes = (size_t)s * (size_t)s * 4u;
    unsigned char *bgra = malloc(raw_bytes);
    if (!bgra)
        return E_OUTOFMEMORY;
    if (!r99_muzzle_lz4_decode(desc[index].lz4, desc[index].lz4_len, bgra, raw_bytes)) {
        free(bgra);
        return E_INVALIDARG;
    }
    IDirect3DTexture9 *tex = NULL, *upload = NULL;
    HRESULT hr = DEVICE(CreateTexture, s, s, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, NULL);
    const bool fallback = FAILED(hr);
    if (fallback) {
        hr = DEVICE(CreateTexture, s, s, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &upload, NULL);
        if (SUCCEEDED(hr))
            hr = upload_bgra(upload, s, bgra);
        if (SUCCEEDED(hr))
            hr = DEVICE(CreateTexture, s, s, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL);
        if (SUCCEEDED(hr))
            hr = DEVICE(UpdateTexture, (IDirect3DBaseTexture9 *)upload, (IDirect3DBaseTexture9 *)tex);
        RELEASE(IDirect3DTexture9, upload);
    } else {
        hr = upload_bgra(tex, s, bgra);
    }
    free(bgra);
    if (FAILED(hr))
        RELEASE(IDirect3DTexture9, tex);
    else
        renderer.r99_muzzle_textures[index] = (VfxTexture){tex, fallback};
    return hr;
}

static HRESULT ensure_r99_muzzle_resources(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    if (!renderer.r99_smoke_ps)
        TRY(DEVICE(CreatePixelShader, (const DWORD *)r99_muzzle_smoke_ps30_cso, &renderer.r99_smoke_ps));
    for (unsigned i = 0; i < R99_MUZZLE_TEX_COUNT; ++i)
        if (!renderer.r99_muzzle_textures[i].texture)
            TRY(create_r99_muzzle_texture(dev, i));
    return D3D_OK;
}

// Optional: retain expanded triangles if the device cannot allocate the static IB.
// One attempt per resource lifetime, under the render lock.
static void init_shell_indices(IDirect3DDevice9 *dev)
{
    renderer.shell_attempted = true;
    if (!dev->lpVtbl->CreateIndexBuffer || !dev->lpVtbl->DrawIndexedPrimitive ||
        !dev->lpVtbl->SetIndices) return;
    VfxShellLayout *l = renderer.shells;
    if (!l[0].count) vfx_shell_layouts(l);
    const UINT bytes = (l[0].count + l[1].count) * sizeof(uint16_t);
    IDirect3DIndexBuffer9 *ib = NULL;
    if (FAILED(DEVICE(CreateIndexBuffer, bytes, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16,
                      D3DPOOL_DEFAULT, &ib, NULL))) return;
    uint16_t *data = NULL;
    if (SUCCEEDED(IDirect3DIndexBuffer9_Lock(ib, 0, bytes, (void **)&data, 0))) {
        memcpy(data, l[0].indices, l[0].count * sizeof(*data));
        memcpy(data + l[0].count, l[1].indices, l[1].count * sizeof(*data));
        if (SUCCEEDED(IDirect3DIndexBuffer9_Unlock(ib))) {
            renderer.shell_ib = ib;
            return;
        }
    }
    IDirect3DIndexBuffer9_Release(ib);
}

static HRESULT ensure_particle_stream(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    static const D3DVERTEXELEMENT9 elements[] = {
        {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
        {0, 12, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
        {0, 28, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1},
        {0, 44, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2},
        D3DDECL_END()
    };
    if (!renderer.vs)
        TRY(DEVICE(CreateVertexShader, (const DWORD *)vfx_particle_vs30_cso, &renderer.vs));
    if (!renderer.decl)
        TRY(DEVICE(CreateVertexDeclaration, elements, &renderer.decl));
    if (!renderer.dynamic_vb)
        TRY(DEVICE(CreateVertexBuffer, VERTEX_CAPACITY * sizeof(VfxVertex),
                   D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &renderer.dynamic_vb, NULL));
    return S_OK;
}

static HRESULT ensure_resources(IDirect3DDevice9 *dev)
{
    static const uint32_t *const shaders[] = {
        vfx_glow_ps30_cso, vfx_vent_shell_ps30_cso, vfx_drift_ps30_cso,
        vfx_plume_ps30_cso, vfx_electric_ps30_cso, vfx_muzzle_ps30_cso
    };
    HRESULT hr;
    TRY(ensure_particle_stream(dev));
    for (unsigned i = 0; i < PS_COUNT; ++i)
        if (!renderer.ps[i])
            TRY(DEVICE(CreatePixelShader, (const DWORD *)shaders[i], &renderer.ps[i]));
    for (unsigned i = 0; i < VFX_TEX_COUNT; ++i)
        if (!renderer.textures[i].texture)
            TRY(create_texture(dev, i));
    for (unsigned i = 0; i < VFX_MUZZLE_TEX_COUNT; ++i)
        if (!renderer.muzzle_textures[i].texture)
            TRY(create_muzzle_texture(dev, i));
    if (!renderer.state_block)
        TRY(DEVICE(CreateStateBlock, D3DSBT_ALL, &renderer.state_block));
    if (!renderer.shell_attempted) init_shell_indices(dev);
    return D3D_OK;
}

typedef struct {
    unsigned texture, shader;
    D3DTEXTUREADDRESS address;
    float peak, twist;
    float colors[3][4];
} Pass;

static const Pass passes[PASS_COUNT] = {
    [PASS_GLOW] = {VFX_TEX_GLOW_SOFT, PS_GLOW, D3DTADDRESS_CLAMP, 1.55f, 0,
                   {{0.98f, 0.94f, 1.0f, 2.2f}, {1.0f, 1.0f, 1.0f, 0}, {0.50f, 0.24f, 1.0f, 0}}},
    [PASS_SHELL] = {VFX_TEX_NOISE_VORONOI, PS_VENT_SHELL, D3DTADDRESS_WRAP, 2.15f, 0,
                    {{0.98f, 0.94f, 1.0f, 2.6f}, {1.0f, 1.0f, 1.0f, 0}, {0.48f, 0.24f, 1.0f, 0}}},
    [PASS_DRIFT] = {VFX_TEX_GLOW_SOFT, PS_DRIFT, D3DTADDRESS_CLAMP, 1.85f, 0,
                    {{1.0f, 0.97f, 1.0f, 2.4f}, {0.78f, 0.60f, 1.0f, 0}, {0.52f, 0.28f, 1.0f, 0}}},
    [PASS_PLUME] = {VFX_TEX_PLUME_ATLAS, PS_PLUME, D3DTADDRESS_CLAMP, 1.38f, 0.0f,
                    {{1.0f, 0.96f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 0}, {0.60f, 0.34f, 1.0f, 0}}},
    [PASS_RIBBON] = {VFX_TEX_ARC_RIBBON, PS_ELECTRIC, D3DTADDRESS_CLAMP, 2.05f, 0.0f,
                     {{1.0f, 0.97f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 0}, {0.52f, 0.26f, 1.0f, 0.0f}}},
    [PASS_FORK] = {VFX_TEX_FORK_ATLAS, PS_ELECTRIC, D3DTADDRESS_CLAMP, 1.95f, 0.0f,
                   {{1.0f, 0.97f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 0}, {0.56f, 0.28f, 1.0f, 0.0f}}},
    [PASS_MUZZLE_CLOUD] = {R99_MUZZLE_TEX_BASE,   PS_MUZZLE, D3DTADDRESS_CLAMP, 1.45f, 0.0f, {{0}}},
    [PASS_MUZZLE_JET]   = {R99_MUZZLE_TEX_FINGER, PS_MUZZLE, D3DTADDRESS_CLAMP, 1.50f, 0.0f, {{0}}},
    [PASS_MUZZLE_CORE]  = {R99_MUZZLE_TEX_SPARK,  PS_MUZZLE, D3DTADDRESS_CLAMP, 0.65f, 0.0f, {{0}}}
};

static float brightness_scale(bool present, float value)
{
    return present && isfinite(value) && value >= 0 ? (value > 2 ? 2 : value) : 1;
}

// Retain the authored rt03 constants exactly. SM3 uses white-hot cores,
// vertex RGB for the body and a more saturated fringe. Drift has no vertex tint.
static void tint_pass(float constants[4][4], unsigned pass, const VfxSimInput *sim)
{
    if (sim->skin_variant == 0 || sim->skin_variant >= PBR_SKINS || pass >= PASS_MUZZLE_CLOUD)
        return;
    const VfxPalette *p = vfx_palette(sim);
    const uint8_t *rgb = p->glow;
    if (pass == PASS_SHELL) rgb = p->shell;
    if (pass == PASS_PLUME) rgb = p->plume;
    if (pass == PASS_RIBBON || pass == PASS_FORK) rgb = p->electric;
    for (unsigned c = 0; c < 3; ++c) {
        const float t = rgb[c] / 255.f;
        constants[1][c] = .88f + .12f * t;
        constants[2][c] = pass == PASS_DRIFT ? t : 1.f;
        constants[3][c] = t * t;
    }
}

static HRESULT draw_r99_muzzle_batches(IDirect3DDevice9 *dev, const float vp[16], unsigned *vertices_drawn)
{
    static const struct { D3DRENDERSTATETYPE state; DWORD value; } states[] = {
        {D3DRS_ZENABLE, D3DZB_TRUE}, {D3DRS_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRS_ZWRITEENABLE, FALSE},
        {D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_ALPHABLENDENABLE, TRUE},
        {D3DRS_SRCBLEND, D3DBLEND_ONE}, {D3DRS_DESTBLEND, D3DBLEND_ONE}, {D3DRS_BLENDOP, D3DBLENDOP_ADD},
        {D3DRS_SEPARATEALPHABLENDENABLE, FALSE}, {D3DRS_ALPHATESTENABLE, FALSE}, {D3DRS_FOGENABLE, FALSE},
        {D3DRS_SCISSORTESTENABLE, FALSE}, {D3DRS_STENCILENABLE, FALSE}, {D3DRS_COLORWRITEENABLE, 0xF},
        {D3DRS_SRGBWRITEENABLE, FALSE}, {D3DRS_FILLMODE, D3DFILL_SOLID}, {D3DRS_CLIPPLANEENABLE, 0},
        {D3DRS_DEPTHBIAS, 0}, {D3DRS_SLOPESCALEDEPTHBIAS, 0},
    };
    const VfxSimBatch *batch = &renderer.batch;
    const unsigned counts[4] = {
        batch->r99_smoke_count, batch->r99_base_count, batch->r99_finger_count, batch->r99_spark_count
    };
    const VfxVertex *const verts[4] = {
        batch->r99_smoke, batch->r99_base, batch->r99_finger, batch->r99_spark
    };
    const unsigned tex_idx[4] = {
        R99_MUZZLE_TEX_SMOKE, R99_MUZZLE_TEX_BASE, R99_MUZZLE_TEX_FINGER, R99_MUZZLE_TEX_SPARK
    };
    const float peaks[4] = {1.0f, 1.30f, 1.35f, 0.60f};
    unsigned total = 0;
    for (unsigned i = 0; i < 4; ++i)
        total += counts[i];
    if (!total)
        return D3D_OK;

    HRESULT hr;
    VfxVertex *mapped;
    TRY(IDirect3DVertexBuffer9_Lock(renderer.dynamic_vb, 0, total * sizeof(*mapped),
                                    (void **)&mapped, D3DLOCK_DISCARD));
    for (unsigned i = 0; i < 4; ++i) {
        memcpy(mapped, verts[i], counts[i] * sizeof(*mapped));
        mapped += counts[i];
    }
    TRY(IDirect3DVertexBuffer9_Unlock(renderer.dynamic_vb));
    for (unsigned i = 0; i < sizeof(states) / sizeof(*states); ++i)
        TRY(DEVICE(SetRenderState, states[i].state, states[i].value));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_MIPMAPLODBIAS, 0));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_MAXMIPLEVEL, 0));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_SRGBTEXTURE, FALSE));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP));
    TRY(DEVICE(SetSamplerState, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP));
    TRY(DEVICE(SetVertexDeclaration, renderer.decl));
    TRY(DEVICE(SetVertexShader, renderer.vs));
    TRY(DEVICE(SetVertexShaderConstantF, 0, vp, 4));
    TRY(DEVICE(SetStreamSource, 0, renderer.dynamic_vb, 0, sizeof(VfxVertex)));
    TRY(DEVICE(SetStreamSourceFreq, 0, 1));
    unsigned first = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (!counts[i])
            continue;
        const bool is_smoke = i == 0;
        TRY(DEVICE(SetRenderState, D3DRS_SRCBLEND, is_smoke ? D3DBLEND_SRCALPHA : D3DBLEND_ONE));
        TRY(DEVICE(SetRenderState, D3DRS_DESTBLEND, is_smoke ? D3DBLEND_INVSRCALPHA : D3DBLEND_ONE));
        TRY(DEVICE(SetTexture, 0, (IDirect3DBaseTexture9 *)renderer.r99_muzzle_textures[tex_idx[i]].texture));
        TRY(DEVICE(SetPixelShader, is_smoke ? renderer.r99_smoke_ps : renderer.ps[PS_MUZZLE]));
        float c0[4] = {0.0f, peaks[i], 1.0f, 1.0f};
        TRY(DEVICE(SetPixelShaderConstantF, 0, c0, 1));
        TRY(DEVICE(DrawPrimitive, D3DPT_TRIANGLELIST, first, counts[i] / 3));
        ++renderer.stats.draw_calls;
        first += counts[i];
    }
    *vertices_drawn = total;
    return D3D_OK;
}

static HRESULT draw_batches(IDirect3DDevice9 *dev, const VfxSimInput *sim, float bright, const float vp[16], unsigned *vertices_drawn)
{
    static const struct { D3DRENDERSTATETYPE state; DWORD value; } states[] = {
        {D3DRS_ZENABLE, D3DZB_TRUE}, {D3DRS_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRS_ZWRITEENABLE, FALSE},
        {D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_ALPHABLENDENABLE, TRUE},
        {D3DRS_SRCBLEND, D3DBLEND_ONE}, {D3DRS_DESTBLEND, D3DBLEND_ONE}, {D3DRS_BLENDOP, D3DBLENDOP_ADD},
        {D3DRS_SEPARATEALPHABLENDENABLE, FALSE}, {D3DRS_ALPHATESTENABLE, FALSE}, {D3DRS_FOGENABLE, FALSE},
        {D3DRS_SCISSORTESTENABLE, FALSE}, {D3DRS_STENCILENABLE, FALSE}, {D3DRS_COLORWRITEENABLE, 0xF},
        {D3DRS_SRGBWRITEENABLE, FALSE}, {D3DRS_FILLMODE, D3DFILL_SOLID}, {D3DRS_CLIPPLANEENABLE, 0},
        {D3DRS_DEPTHBIAS, 0}, {D3DRS_SLOPESCALEDEPTHBIAS, 0},
    };
    const VfxSimBatch *batch = &renderer.batch;
    const bool evo_visible = bright > 0.001f;
    const unsigned counts[PASS_COUNT] = {
        evo_visible ? batch->glow_count : 0u,
        evo_visible ? batch->shell_count : 0u,
        evo_visible ? batch->drift_count : 0u,
        evo_visible ? batch->plume_count : 0u,
        evo_visible ? batch->ribbon_count : 0u,
        evo_visible ? batch->fork_count : 0u,
        batch->muzzle_cloud_count, batch->muzzle_jet_count, batch->muzzle_core_count
    };
    const VfxVertex *const vertices[PASS_COUNT] = {
        batch->glow, batch->shell, batch->drift, batch->plume, batch->ribbon, batch->fork,
        batch->muzzle_cloud, batch->muzzle_jet, batch->muzzle_core
    };
    unsigned total = 0;
    for (unsigned i = 0; i < PASS_COUNT; ++i)
        total += counts[i];
    if (!total)
        return D3D_OK;

    HRESULT hr;
    VfxVertex *mapped;
    TRY(IDirect3DVertexBuffer9_Lock(renderer.dynamic_vb, 0, total * sizeof(*mapped),
                                  (void **)&mapped, D3DLOCK_DISCARD));
    for (unsigned i = 0; i < PASS_COUNT; ++i) {
        memcpy(mapped, vertices[i], counts[i] * sizeof(*mapped));
        mapped += counts[i];
    }
    TRY(IDirect3DVertexBuffer9_Unlock(renderer.dynamic_vb));
    for (unsigned i = 0; i < sizeof(states) / sizeof(*states); ++i)
        TRY(DEVICE(SetRenderState, states[i].state, states[i].value));
    for (DWORD sampler = 0; sampler < 2; ++sampler) {
        TRY(DEVICE(SetSamplerState, sampler, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR));
        TRY(DEVICE(SetSamplerState, sampler, D3DSAMP_MINFILTER, D3DTEXF_LINEAR));
        TRY(DEVICE(SetSamplerState, sampler, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR));
        TRY(DEVICE(SetSamplerState, sampler, D3DSAMP_MIPMAPLODBIAS, 0));
        TRY(DEVICE(SetSamplerState, sampler, D3DSAMP_MAXMIPLEVEL, 0));
        TRY(DEVICE(SetSamplerState, sampler, D3DSAMP_SRGBTEXTURE, FALSE));
    }
    TRY(DEVICE(SetSamplerState, 1, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP));
    TRY(DEVICE(SetSamplerState, 1, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP));
    TRY(DEVICE(SetVertexDeclaration, renderer.decl));
    TRY(DEVICE(SetVertexShader, renderer.vs));
    TRY(DEVICE(SetVertexShaderConstantF, 0, vp, 4));
    TRY(DEVICE(SetStreamSource, 0, renderer.dynamic_vb, 0, sizeof(VfxVertex)));
    TRY(DEVICE(SetStreamSourceFreq, 0, 1));
    const float pass_time = fmodf(sim->time_sec, 4096.0f);
    unsigned first = 0;
    for (unsigned i = 0; i < PASS_COUNT; ++i) {
        if (!counts[i])
            continue;
        const Pass *pass = &passes[i];
        const bool is_muzzle = pass->shader == PS_MUZZLE;
        float constants[4][4] = {{pass_time, pass->peak * (is_muzzle ? 1.0f : bright), 1, 1}};
        memcpy(constants[1], pass->colors, sizeof(pass->colors));
        tint_pass(constants, i, sim);
        constants[2][3] = pass->twist;
        TRY(DEVICE(SetSamplerState, 0, D3DSAMP_ADDRESSU, pass->address));
        TRY(DEVICE(SetSamplerState, 0, D3DSAMP_ADDRESSV, i == PASS_RIBBON ? D3DTADDRESS_WRAP : pass->address));
        IDirect3DTexture9 *tex0 = is_muzzle ? renderer.r99_muzzle_textures[pass->texture].texture
                                            : renderer.textures[pass->texture].texture;
        TRY(DEVICE(SetTexture, 0, (IDirect3DBaseTexture9 *)tex0));
        const unsigned noise = i == PASS_SHELL ? VFX_TEX_FLOW_MAP : VFX_TEX_NOISE_VORONOI;
        TRY(DEVICE(SetTexture, 1, (IDirect3DBaseTexture9 *)renderer.textures[noise].texture));
        TRY(DEVICE(SetPixelShader, renderer.ps[pass->shader]));
        TRY(DEVICE(SetPixelShaderConstantF, 0, &constants[0][0], is_muzzle ? 1 : 4));
        if (i == PASS_SHELL && renderer.shell_ib) {
            const unsigned mode = renderer.shell_mode;
            TRY(DEVICE(SetIndices, renderer.shell_ib));
            TRY(DEVICE(DrawIndexedPrimitive, D3DPT_TRIANGLELIST, (INT)first, 0, counts[i],
                       mode ? renderer.shells[0].count : 0, renderer.shells[mode].count / 3));
        } else {
            TRY(DEVICE(DrawPrimitive, D3DPT_TRIANGLELIST, first, counts[i] / 3));
        }
        ++renderer.stats.draw_calls;
        first += counts[i];
    }
    *vertices_drawn = total;
    return D3D_OK;
}

static bool valid_gpu_vp(const float vp[16])
{
    for (unsigned i = 0; i < 16; ++i)
        if (!isfinite(vp[i]))
            return false;
    const float w_length2 = vp[12] * vp[12] + vp[13] * vp[13] + vp[14] * vp[14];
    return w_length2 > 1e-4f &&
           (vp[0] || vp[1] || vp[2] || vp[3]) && (vp[4] || vp[5] || vp[6] || vp[7]);
}

static void camera_from_gpu_vp(const float vp[16], VfxSimInput *sim)
{
    // The eye is the intersection of the clip-x, clip-y and clip-w zero planes.
    const float *x = vp, *y = vp + 4, *w = vp + 12;
    const double y_cross_w[3] = {y[1] * (double)w[2] - y[2] * (double)w[1],
                                y[2] * (double)w[0] - y[0] * (double)w[2],
                                y[0] * (double)w[1] - y[1] * (double)w[0]};
    const double det = x[0] * y_cross_w[0] + x[1] * y_cross_w[1] + x[2] * y_cross_w[2];
    if (fabs(det) <= 1e-10)
        return;
    const double w_length = sqrt(w[0] * (double)w[0] + w[1] * (double)w[1] + w[2] * (double)w[2]);
    float origin[3];
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
        const double w_cross_x = w[j] * (double)x[k] - w[k] * (double)x[j];
        const double x_cross_y = x[j] * (double)y[k] - x[k] * (double)y[j];
        origin[i] = (float)(-(x[3] * y_cross_w[i] + y[3] * w_cross_x + w[3] * x_cross_y) / det);
        if (!isfinite(origin[i]))
            return;
    }
    memcpy(sim->cam_origin, origin, sizeof(origin));
    for (unsigned i = 0; i < 3; ++i)
        sim->cam_forward[i] = (float)(w[i] / w_length);
}

static long render_r99_frame(IDirect3DDevice9 *dev,const VfxFrameSnapshot *snap);

static HRESULT render_frame(IDirect3DDevice9 *dev, const VfxFrameSnapshot *snap)
{
    HRESULT hr;
    D3DVIEWPORT9 viewport;
    DWORD srgb;
    TRY(DEVICE(GetViewport, &viewport));
    if (!viewport.Width || !viewport.Height)
        return S_FALSE;
    float gpu_vp[16] = {0}, ctx_vp[16];
    const bool used_gpu_vp = !snap->pbr.world && dev->lpVtbl->GetVertexShaderConstantF &&
        SUCCEEDED(IDirect3DDevice9_GetVertexShaderConstantF(dev, 8, gpu_vp, 4)) && valid_gpu_vp(gpu_vp);
    VfxSimInput sim = snap->sim;
    sim.skin_variant = snap->pbr.skin_variant;
    if (used_gpu_vp) {
        camera_from_gpu_vp(gpu_vp, &sim);
    } else {
        for (unsigned r = 0; r < 4; ++r)
            for (unsigned c = 0; c < 4; ++c) {
                float value = 0;
                for (unsigned k = 0; k < 4; ++k)
                    value += snap->projection[r * 4 + k] * snap->view[k * 4 + c];
                if (!isfinite(value))
                    return E_INVALIDARG;
                ctx_vp[r * 4 + c] = value;
            }
    }
    TRY(ensure_resources(dev));
    if (snap->pbr.r99) {
        TRY(ensure_r99_muzzle_resources(dev));
        vfx_sim_build_r99_muzzle(&sim, &renderer.batch);
    } else {
        if (renderer.shell_ib)
            vfx_sim_build_indexed(&sim, &renderer.batch, renderer.shells, &renderer.shell_mode);
        else
            vfx_sim_build(&sim, &renderer.batch);
        if (renderer.batch.muzzle_cloud_count || renderer.batch.muzzle_jet_count || renderer.batch.muzzle_core_count)
            TRY(ensure_r99_muzzle_resources(dev));
    }
    TRY(DEVICE(GetRenderState, D3DRS_SRGBWRITEENABLE, &srgb));
    TRY(IDirect3DStateBlock9_Capture(renderer.state_block));
    IDirect3DVertexBuffer9 *stream = NULL;
    UINT offset = 0, stride = 0;
    if (dev->lpVtbl->GetStreamSource)
        TRY(DEVICE(GetStreamSource, 0, &stream, &offset, &stride));
    unsigned vertices_drawn = 0;
    float bright = brightness_scale(snap->has_vfx_bright, snap->vfx_bright_scale);
    const HRESULT drawn = snap->pbr.r99
        ? draw_r99_muzzle_batches(dev, used_gpu_vp ? gpu_vp : ctx_vp, &vertices_drawn)
        : draw_batches(dev, &sim, bright, used_gpu_vp ? gpu_vp : ctx_vp, &vertices_drawn);
    HRESULT applied = IDirect3DStateBlock9_Apply(renderer.state_block);
    // A NULL stream keeps the last bound stride even after D3DSBT_ALL::Apply.
    if (dev->lpVtbl->GetStreamSource && !stream) {
        const HRESULT prime = DEVICE(SetStreamSource, 0, renderer.dynamic_vb, offset, stride);
        const HRESULT clear = DEVICE(SetStreamSource, 0, NULL, offset, stride);
        if (FAILED(prime) || FAILED(clear))
            applied = FAILED(prime) ? prime : clear;
    }
    RELEASE(IDirect3DVertexBuffer9, stream);
    const HRESULT restored_srgb = DEVICE(SetRenderState, D3DRS_SRGBWRITEENABLE, srgb);
    const HRESULT restored_viewport = DEVICE(SetViewport, &viewport);
    if (FAILED(applied) || FAILED(restored_srgb) || FAILED(restored_viewport)) {
        // A failed restore is a hard failure. Do not touch another game frame.
        renderer.stats.consecutive_errors = ERROR_LIMIT - 1;
        return FAILED(applied) ? applied : FAILED(restored_srgb) ? restored_srgb : restored_viewport;
    }
    if (SUCCEEDED(drawn) && vertices_drawn) {
        ++renderer.stats.frames_drawn;
        renderer.stats.last_used_gpu_vp = used_gpu_vp;
        renderer.stats.last_used_bones = snap->used_bones;
        renderer.stats.last_vp_w = viewport.Width;
        renderer.stats.last_vp_h = viewport.Height;
        renderer.stats.last_vp_minz = viewport.MinZ;
        renderer.stats.last_vp_maxz = viewport.MaxZ;
        renderer.stats.last_total_verts = vertices_drawn;
    }
    return drawn;
}

static bool vfx_d3d9_execute_frame(const VfxFrameSnapshot *snap)
{
    bool drawn = false;
    AcquireSRWLockExclusive(&render_lock);
    if (atomic_read(&renderer.enabled) && vfx_d3d9_is_ready() && !renderer.in_reset &&
        snap->device_generation == (uint32_t)atomic_read(&renderer.generation) &&
        (snap->pbr.world || snap->view_epoch == (uint32_t)atomic_read(&renderer.view_epoch)) &&
        snap->epoch == (uint32_t)atomic_read(&renderer.epoch)) {
        drawn = snap->pbr.r99 ? render_r99_frame(renderer.device,snap)==S_OK : pbr_d3d9_render_frame(renderer.device, &snap->pbr, snap->view, snap->projection) == S_OK;
        const bool r99_muzzle = snap->pbr.r99 && !snap->pbr.world &&
                                (snap->sim.r99_muzzle_count > 0 || (snap->sim.muzzle_active && snap->sim.muzzle_pose.valid));
        const HRESULT hr = renderer.stats.failed || (snap->pbr.r99 && !r99_muzzle) || snap->material_only || (snap->pbr.world && !drawn) ?
                           S_FALSE : render_frame(renderer.device, snap);
        if (FAILED(hr))
            record_failure(hr);
        else if (hr == D3D_OK)
            renderer.stats.consecutive_errors = 0;
    }
    ReleaseSRWLockExclusive(&render_lock);
    return drawn;
}

static LONG SDK_THISCALL functor_add_ref(Functor *self)
{
    return InterlockedIncrement(&self->refs);
}

static LONG SDK_THISCALL functor_release(Functor *self)
{
    return InterlockedDecrement(&self->refs);
}

static void *SDK_THISCALL functor_destroy(Functor *self, unsigned flags)
{
    (void)flags;
    // The remaining reference is already released by the owner.
    return self;
}

static void SDK_THISCALL functor_invoke(Functor *self)
{
    vfx_d3d9_execute_frame(&self->snapshot);
}

static const FunctorVtable functor_vtable = {
    functor_add_ref, functor_release, functor_destroy, functor_invoke
};

bool vfx_d3d9_submit_frame(const VfxFrameSnapshot *snap, void *call_queue)
{
    if (!vfx_d3d9_is_ready())
        return false;
    if (!call_queue)
        return vfx_d3d9_execute_frame(snap);
    bool queued = false;
    InterlockedIncrement(&publishers);
    if (vfx_d3d9_is_ready()) {
        const unsigned start = (unsigned)InterlockedIncrement(&queue_cursor);
        const unsigned offset = snap->pbr.world ? QUEUE_CAPACITY : 0;
        const unsigned capacity = snap->pbr.world ? WORLD_QUEUE_CAPACITY : QUEUE_CAPACITY;
        for (unsigned i = 0; i < capacity; ++i) {
            Functor *slot = &queue_slots[offset + (start + i) % capacity];
            if (InterlockedCompareExchange(&slot->refs, 1, 0) != 0)
                continue;
            slot->vtable = &functor_vtable;
            memcpy(&slot->snapshot,snap,offsetof(VfxFrameSnapshot,r99_fx));
            if(snap->pbr.r99) r99_copy_fx(&slot->snapshot.r99_fx,&snap->r99_fx);
            MemoryBarrier();
            typedef void (SDK_THISCALL *QueueFn)(void *, Functor *);
            const QueueFn queue = (*(const QueueFn **)call_queue)[CALLQUEUE_QueueFunctorInternal];
            // Retail QueueFunctorInternal's temporary AddRef/Release is balanced.
            // The initial ref transfers to the queue and survives until Invoke/Release.
            queue(call_queue, slot);
            queued = true;
            break;
        }
        if (!queued)
            InterlockedIncrement(&queue_drops);
    }
    InterlockedDecrement(&publishers);
    return queued;
}

static void vfx_d3d9_execute_threat(bool begin, uint32_t generation, uint32_t epoch, uint32_t frame_id)
{
    AcquireSRWLockExclusive(&render_lock);
    if (atomic_read(&renderer.enabled) && vfx_d3d9_is_ready() && !renderer.in_reset &&
        generation == (uint32_t)atomic_read(&renderer.generation) &&
        epoch == (uint32_t)atomic_read(&renderer.epoch)) {
        if (begin) r99_threat_begin(renderer.device, frame_id);
        else r99_threat_end(renderer.device);
    }
    ReleaseSRWLockExclusive(&render_lock);
}

static LONG SDK_THISCALL threat_add_ref(ThreatFunctor *self)
{
    return InterlockedIncrement(&self->refs);
}

static LONG SDK_THISCALL threat_release(ThreatFunctor *self)
{
    return InterlockedDecrement(&self->refs);
}

static void *SDK_THISCALL threat_destroy(ThreatFunctor *self, unsigned flags)
{
    (void)flags;
    return self;
}

static void SDK_THISCALL threat_invoke(ThreatFunctor *self)
{
    vfx_d3d9_execute_threat(self->begin, self->device_generation, self->epoch, self->frame_id);
}

static const ThreatFunctorVtable threat_vtable = {
    threat_add_ref, threat_release, threat_destroy, threat_invoke
};

bool vfx_d3d9_submit_threat(bool begin, uint32_t frame_id, void *call_queue)
{
    if (!vfx_d3d9_is_ready())
        return false;
    const uint32_t gen = (uint32_t)atomic_read(&renderer.generation);
    const uint32_t ep = (uint32_t)atomic_read(&renderer.epoch);
    if (!call_queue) {
        vfx_d3d9_execute_threat(begin, gen, ep, frame_id);
        return true;
    }
    bool queued = false;
    InterlockedIncrement(&publishers);
    if (vfx_d3d9_is_ready()) {
        const unsigned start = (unsigned)InterlockedIncrement(&threat_cursor);
        for (unsigned i = 0; i < THREAT_QUEUE_CAPACITY; ++i) {
            ThreatFunctor *slot = &threat_slots[(start + i) % THREAT_QUEUE_CAPACITY];
            if (InterlockedCompareExchange(&slot->refs, 1, 0) != 0)
                continue;
            slot->vtable = &threat_vtable;
            slot->device_generation = gen;
            slot->epoch = ep;
            slot->frame_id = frame_id;
            slot->begin = begin;
            MemoryBarrier();
            typedef void (SDK_THISCALL *QueueThreatFn)(void *, ThreatFunctor *);
            const QueueThreatFn queue = (*(const QueueThreatFn **)call_queue)[CALLQUEUE_QueueFunctorInternal];
            queue(call_queue, slot);
            queued = true;
            break;
        }
    }
    InterlockedDecrement(&publishers);
    return queued;
}

static bool callbacks_pending(void)
{
    if (atomic_read(&publishers) || atomic_read(&resets_in_flight))
        return true;
    for (unsigned i = 0; i < QUEUE_CAPACITY + WORLD_QUEUE_CAPACITY; ++i)
        if (atomic_read(&queue_slots[i].refs))
            return true;
    for (unsigned i = 0; i < THREAT_QUEUE_CAPACITY; ++i)
        if (atomic_read(&threat_slots[i].refs))
            return true;
    return false;
}

bool vfx_d3d9_shutdown(void)
{
    InterlockedExchange(&shutting_down, 1);
    InterlockedExchange(&renderer.ready, 0);
    const DWORD start = GetTickCount();
    while (callbacks_pending() && GetTickCount() - start < 100)
        Sleep(1);

    AcquireSRWLockExclusive(&render_lock);
    InterlockedIncrement(&renderer.epoch);
    bool detached = true;
    for (unsigned i = 0; i < RESET_TABLE_CAPACITY; ++i) {
        ResetHook *hook = &renderer.reset_hooks[i];
        if (hook->installed) {
            hook->installed = !replace_reset(hook->table, hook_Reset, hook->original);
            detached &= !hook->installed;
        }
    }
    const bool pending = callbacks_pending();
    if (!detached || pending) {
        // A foreign hook or outstanding queue entry can still call this DLL.
        HMODULE module;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           (LPCWSTR)(uintptr_t)&hook_Reset, &module);
    }
    pbr_d3d9_shutdown();
    release_resources();
    RELEASE(IDirect3DDevice9, renderer.device);
    renderer.in_reset = false;
    ReleaseSRWLockExclusive(&render_lock);
    return detached && !pending;
}

#include "pbr_d3d9.c"

