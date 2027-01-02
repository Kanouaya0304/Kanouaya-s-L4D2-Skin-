#include "shell_eject_assets.h"
#include "r99_shell_eject_assets.h"
#include "shell_eject_shaders_cso.h"
// Included once by vfx_d3d9.c. Device lifetime and queue serialization belong to VFX.
#include "pbr_d3d9.h"
#include "pbr_r99.h"
#include "pbr_r99_assets.h"
#include "pbr_shaders_cso.h"
#include "pbr_surfaces.h"
#include "world_rig.h"
#include "ammo_display_assets.h"
#include "r99_ammo_display_assets.h"
#include "ammo_display_shaders_cso.h"
#include <stdlib.h>
#include <cpuid.h>
#include <wmmintrin.h>
#include <wchar.h>

typedef struct {
    IDirect3DVertexBuffer9 *vb;
    IDirect3DIndexBuffer9 *ib;
    UINT vertices, indices, material, panel_indices;
} PBRMesh;

typedef struct {
    IDirect3DTexture9 *tex[2];
    IDirect3DSurface9 *rt[2];
    IDirect3DVertexShader9 *vs;
    IDirect3DPixelShader9 *filter,*copy;
    float transform[4][4],time,stage,brightness;
    uint32_t epoch,view_epoch;
    ULONGLONG tick;
    unsigned index,optic,skin;
    bool valid;
    HRESULT status;
} R99History;

typedef struct {
    IDirect3DTexture9 *tex, *empty_tex;
    IDirect3DSurface9 *tex_surf, *msaa_surf, *saved_rt;
    D3DVIEWPORT9 saved_vp;
    DWORD saved_scissor, saved_cwe;
    UINT w, h;
    D3DMULTISAMPLE_TYPE msaa;
    DWORD msaa_q;
    uint32_t cleared_frame_id;
    bool has_draws, active_nest, has_saved_vp;
    unsigned diag_begin_ok, diag_skip_sz, diag_begin_err, diag_lens_drawn, diag_lens_threat;
} R99Threat;

typedef struct {
    R99History history;
    R99Threat threat;
    IDirect3DPixelShader9 *lens_ps,*cro_lens_ps,*fx_ps[7];
    IDirect3DVertexBuffer9 *hcog_lens_vb;
    IDirect3DIndexBuffer9 *hcog_lens_ib;
    bool has_cro;
    wchar_t path[1024];
    bool compact, compact_failed, pipelines_warmed;
    PBRD3D9Stats stats;
    KMATHeader header;
    KMATBone bones[PBR_MAX_BONES];
    BYTE *data;
    DWORD size;
    IDirect3DDevice9 *device; // borrowed
    IDirect3DBaseTexture9 *textures[PBR_WHITE+1];
    PBRMesh parts[32];
    KMATMaterial variants[PBR_SKINS-1][2];
    IDirect3DPixelShader9 *variant_ps, *world_ps[2];
    IDirect3DVertexDeclaration9 *layout;
    IDirect3DVertexShader9 *vs[2];
    IDirect3DPixelShader9 *ps[2];
    IDirect3DTexture9 *plate, *ammo;
    IDirect3DVertexBuffer9 *ammo_vb;
    IDirect3DIndexBuffer9 *ammo_ib;
    IDirect3DVertexDeclaration9 *ammo_layout;
    IDirect3DVertexShader9 *ammo_vs;
    IDirect3DPixelShader9 *ammo_ps;
    IDirect3DTexture9 *shell_eject_tex[3];
    IDirect3DVertexBuffer9 *shell_eject_vb;
    IDirect3DIndexBuffer9 *shell_eject_ib;
    IDirect3DVertexDeclaration9 *shell_eject_layout;
    IDirect3DVertexShader9 *shell_eject_vs;
    IDirect3DPixelShader9 *shell_eject_ps;
    IDirect3DSurface9 *rt, *ds;
    DWORD crc_table[16][256];
    bool crc_fold;
    bool latency_checked, latency_changed;
} PBRContext;
// The active context is scoped to the render owner's exclusive lock.
// Producers never use this selector; they read published stats or named contexts.
static PBRContext flatline_pbr, r99_pbr;
static PBRContext *active_pack=&flatline_pbr;
#define bm (*active_pack)
#define R99_PACK (active_pack==&r99_pbr)

// The producer needs the last completed frame, not a fence on the GPU submission.
// Only copy plain data; never retain COM pointers after the render lock is released.
static SRWLOCK stats_lock = SRWLOCK_INIT;
static PBRD3D9Stats published_stats, published_r99_stats;
static void publish_pbr_stats(void)
{
    AcquireSRWLockExclusive(&stats_lock);
    PBRD3D9Stats *dst=R99_PACK?&published_r99_stats:&published_stats;
    *dst=bm.stats;
    dst->compact_rg=bm.layout && bm.compact;
    ReleaseSRWLockExclusive(&stats_lock);
}

// The frame limit is device-wide. Only hold it for active PBR draws and never
// undo a subsequent change made by another owner. Plain D3D9 remains untouched.
static HRESULT pbr_ex(IDirect3DDevice9Ex **out)
{
    static const GUID iid={0xb18b10ce,0x2649,0x405a,{0x87,0x0f,0x95,0xf7,0x77,0xd4,0x31,0x3a}};
    if(!bm.device || !bm.device->lpVtbl->QueryInterface) return E_NOINTERFACE;
    return IDirect3DDevice9_QueryInterface(bm.device,&iid,(void**)out);
}

static void pbr_limit_latency(void)
{
    if(bm.latency_checked) return;
    bm.latency_checked=true;
    IDirect3DDevice9Ex *ex=NULL;
    bm.stats.prior_latency=bm.stats.current_latency=0;
    HRESULT hr=pbr_ex(&ex);
    if(hr==E_NOINTERFACE) InterlockedExchange(&plain_device,1);
    if(SUCCEEDED(hr)) {
        UINT old=0;
        hr=IDirect3DDevice9Ex_GetMaximumFrameLatency(ex,&old);
        if(SUCCEEDED(hr)) {
            bm.stats.prior_latency=bm.stats.current_latency=old;
            if(old>1 && old<=20) {
                hr=IDirect3DDevice9Ex_SetMaximumFrameLatency(ex,1);
                if(SUCCEEDED(hr)) {
                    bm.latency_changed=true;
                    hr=IDirect3DDevice9Ex_GetMaximumFrameLatency(ex,&bm.stats.current_latency);
                }
            }
        }
        IDirect3DDevice9Ex_Release(ex);
    }
    bm.stats.latency_hr=hr;
}

static void restore_pack_latency(void)
{
    if(bm.latency_changed) {
        IDirect3DDevice9Ex *ex=NULL;
        HRESULT hr=pbr_ex(&ex);
        if(SUCCEEDED(hr)) {
            UINT current=0;
            hr=IDirect3DDevice9Ex_GetMaximumFrameLatency(ex,&current);
            if(SUCCEEDED(hr) && current==1)
                hr=IDirect3DDevice9Ex_SetMaximumFrameLatency(ex,bm.stats.prior_latency);
            IDirect3DDevice9Ex_Release(ex);
        }
        bm.stats.latency_hr=hr;
        publish_pbr_stats();
    }
    // A non-Ex interface stays non-Ex until a new device arrives.
    bm.latency_checked=bm.latency_checked && bm.stats.latency_hr==E_NOINTERFACE;
    bm.latency_changed=false;
}

void pbr_restore_latency(void)
{
    restore_pack_latency();
    active_pack=&r99_pbr;
    restore_pack_latency();
    active_pack=&flatline_pbr;
}

static void r99_history_drop(R99History *h)
{
    for(unsigned i=0;i<2;i++) {
        RELEASE(IDirect3DSurface9,h->rt[i]);
        RELEASE(IDirect3DTexture9,h->tex[i]);
    }
    RELEASE(IDirect3DVertexShader9,h->vs);
    RELEASE(IDirect3DPixelShader9,h->filter);
    RELEASE(IDirect3DPixelShader9,h->copy);
    *h=(R99History){0};
}

static HRESULT r99_history_create(IDirect3DDevice9 *dev,R99History *h,UINT w,UINT height)
{
    HRESULT hr;
    TRY(DEVICE(CreateVertexShader,(const DWORD*)r99_history_vs30,&h->vs));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_history_ps30,&h->filter));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_history_copy_ps30,&h->copy));
    for(unsigned i=0;i<2;i++) {
        TRY(DEVICE(CreateTexture,w,height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&h->tex[i],NULL));
        if(!h->tex[i] || !h->tex[i]->lpVtbl->GetSurfaceLevel) return E_FAIL;
        TRY(IDirect3DTexture9_GetSurfaceLevel(h->tex[i],0,&h->rt[i]));
        if(!h->rt[i]) return E_FAIL;
    }
    return S_OK;
}

static void r99_threat_drop(R99Threat *t, bool drop_empty)
{
    RELEASE(IDirect3DSurface9,t->saved_rt);
    RELEASE(IDirect3DSurface9,t->msaa_surf);
    RELEASE(IDirect3DSurface9,t->tex_surf);
    RELEASE(IDirect3DTexture9,t->tex);
    if(drop_empty) RELEASE(IDirect3DTexture9,t->empty_tex);
    t->w=t->h=0;
    t->msaa=D3DMULTISAMPLE_NONE;
    t->msaa_q=0;
    t->has_draws=false;
    t->active_nest=false;
    t->has_saved_vp=false;
}

static void r99_threat_begin(IDirect3DDevice9 *dev, uint32_t frame_id)
{
    R99Threat *t=&r99_pbr.threat;
    if(!dev || dev!=r99_pbr.device || !r99_pbr.stats.ready || !r99_pbr.has_cro) return;
    if(t->active_nest) return;
    const UINT scale=r99_pbr.stats.rt_scale?r99_pbr.stats.rt_scale:1u;
    const UINT main_w=r99_pbr.stats.rt_w/scale, main_h=r99_pbr.stats.rt_h/scale;
    if(!main_w || !main_h) return;
    IDirect3DSurface9 *saved_rt=NULL, *saved_ds=NULL;
    if(FAILED(DEVICE(GetRenderTarget,0,&saved_rt)) || !saved_rt) {
        t->diag_begin_err++;
        return;
    }
    if(FAILED(DEVICE(GetDepthStencilSurface,&saved_ds)) || !saved_ds) {
        t->diag_begin_err++;
        RELEASE(IDirect3DSurface9,saved_rt);
        return;
    }
    D3DSURFACE_DESC rdesc={0};
    HRESULT hr=IDirect3DSurface9_GetDesc(saved_rt,&rdesc);
    RELEASE(IDirect3DSurface9,saved_ds);
    if(FAILED(hr) || !rdesc.Width || !rdesc.Height) {
        t->diag_begin_err++;
        RELEASE(IDirect3DSurface9,saved_rt);
        return;
    }
    // Reject non-main render targets (RTT drop shadows, glow buffers, reflections)
    // so they never clobber the main-view threat buffer.
    if(rdesc.Width!=main_w || rdesc.Height!=main_h) {
        t->diag_skip_sz++;
        RELEASE(IDirect3DSurface9,saved_rt);
        return;
    }
    if(t->w!=rdesc.Width || t->h!=rdesc.Height || t->msaa!=rdesc.MultiSampleType ||
       t->msaa_q!=rdesc.MultiSampleQuality || !t->tex_surf) {
        r99_threat_drop(t,false);
        hr=DEVICE(CreateTexture,rdesc.Width,rdesc.Height,1,D3DUSAGE_RENDERTARGET,
                  D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&t->tex,NULL);
        if(SUCCEEDED(hr) && t->tex && t->tex->lpVtbl->GetSurfaceLevel)
            hr=IDirect3DTexture9_GetSurfaceLevel(t->tex,0,&t->tex_surf);
        else hr=E_FAIL;
        if(SUCCEEDED(hr) && rdesc.MultiSampleType!=D3DMULTISAMPLE_NONE)
            hr=DEVICE(CreateRenderTarget,rdesc.Width,rdesc.Height,D3DFMT_A8R8G8B8,
                      rdesc.MultiSampleType,rdesc.MultiSampleQuality,FALSE,&t->msaa_surf,NULL);
        if(FAILED(hr)) {
            t->diag_begin_err++;
            r99_threat_drop(t,false);
            RELEASE(IDirect3DSurface9,saved_rt);
            return;
        }
        t->w=rdesc.Width;
        t->h=rdesc.Height;
        t->msaa=rdesc.MultiSampleType;
        t->msaa_q=rdesc.MultiSampleQuality;
    }
    t->has_saved_vp=SUCCEEDED(DEVICE(GetViewport,&t->saved_vp));
    t->saved_scissor=FALSE;
    t->saved_cwe=0xFu;
    DEVICE(GetRenderState,D3DRS_SCISSORTESTENABLE,&t->saved_scissor);
    DEVICE(GetRenderState,D3DRS_COLORWRITEENABLE,&t->saved_cwe);
    IDirect3DSurface9 *target=t->msaa_surf?t->msaa_surf:t->tex_surf;
    if(FAILED(DEVICE(SetRenderTarget,0,target))) {
        t->diag_begin_err++;
        t->has_saved_vp=false;
        RELEASE(IDirect3DSurface9,saved_rt);
        return;
    }
    if(!t->has_draws || t->cleared_frame_id!=frame_id) {
        if(t->saved_scissor) DEVICE(SetRenderState,D3DRS_SCISSORTESTENABLE,FALSE);
        if(t->saved_cwe!=0xFu) DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,0xFu);
        // Neon-magenta sentinel (1, 0, 1); natural infected pixels overwrite this with dist >> 0.06.
        DEVICE(Clear,0,NULL,D3DCLEAR_TARGET,0x00ff00ffu,1.f,0);
        if(t->saved_scissor) DEVICE(SetRenderState,D3DRS_SCISSORTESTENABLE,t->saved_scissor);
        t->cleared_frame_id=frame_id;
        t->has_draws=true;
    } else if(t->saved_cwe!=0xFu) {
        DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,0xFu);
    }
    t->saved_rt=saved_rt;
    t->active_nest=true;
    t->diag_begin_ok++;
}

static void r99_threat_end(IDirect3DDevice9 *dev)
{
    R99Threat *t=&r99_pbr.threat;
    if(!t->active_nest) return;
    if(dev && dev==r99_pbr.device) {
        if(t->saved_rt) DEVICE(SetRenderTarget,0,t->saved_rt);
        if(t->has_saved_vp) DEVICE(SetViewport,&t->saved_vp);
        if(t->saved_cwe!=0xFu) DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,t->saved_cwe);
    }
    RELEASE(IDirect3DSurface9,t->saved_rt);
    t->has_saved_vp=false;
    t->active_nest=false;
}

static void pbr_drop_targets(void)
{
    if(!R99_PACK) flsoft_release();
    r99_history_drop(&bm.history);
    r99_threat_drop(&bm.threat,false);
    RELEASE(IDirect3DSurface9,bm.rt);
    RELEASE(IDirect3DSurface9,bm.ds);
    RELEASE(IDirect3DTexture9,bm.plate);
    bm.stats.rt_w = bm.stats.rt_h = bm.stats.rt_scale = 0;
}

static void pbr_free(void)
{
    restore_pack_latency();
    for(unsigned i=0;i<7;i++) RELEASE(IDirect3DPixelShader9,bm.fx_ps[i]);
    RELEASE(IDirect3DPixelShader9,bm.lens_ps);
    RELEASE(IDirect3DPixelShader9,bm.cro_lens_ps);
    RELEASE(IDirect3DVertexBuffer9,bm.hcog_lens_vb);
    RELEASE(IDirect3DIndexBuffer9,bm.hcog_lens_ib);
    r99_threat_drop(&bm.threat,true);
    pbr_drop_targets();
    RELEASE(IDirect3DTexture9,bm.ammo);
    RELEASE(IDirect3DVertexBuffer9,bm.ammo_vb);
    RELEASE(IDirect3DIndexBuffer9,bm.ammo_ib);
    RELEASE(IDirect3DVertexDeclaration9,bm.ammo_layout);
    RELEASE(IDirect3DVertexShader9,bm.ammo_vs);
    RELEASE(IDirect3DPixelShader9,bm.ammo_ps);
    for(int i=0;i<3;i++) RELEASE(IDirect3DTexture9,bm.shell_eject_tex[i]);
    RELEASE(IDirect3DVertexBuffer9,bm.shell_eject_vb);
    RELEASE(IDirect3DIndexBuffer9,bm.shell_eject_ib);
    RELEASE(IDirect3DVertexDeclaration9,bm.shell_eject_layout);
    RELEASE(IDirect3DVertexShader9,bm.shell_eject_vs);
    RELEASE(IDirect3DPixelShader9,bm.shell_eject_ps);
    RELEASE(IDirect3DVertexDeclaration9,bm.layout);
    for (unsigned i=0;i<2;i++) {
        RELEASE(IDirect3DVertexShader9,bm.vs[i]);
        RELEASE(IDirect3DPixelShader9,bm.ps[i]);
    }
    RELEASE(IDirect3DPixelShader9,bm.variant_ps);
    for(unsigned i=0;i<2;i++) RELEASE(IDirect3DPixelShader9,bm.world_ps[i]);
    bm.stats.world_ready=false;
    for (unsigned i=0;i<=PBR_WHITE;i++) RELEASE(IDirect3DBaseTexture9,bm.textures[i]);
    for (unsigned i=0;i<32;i++) {
        RELEASE(IDirect3DVertexBuffer9,bm.parts[i].vb);
        RELEASE(IDirect3DIndexBuffer9,bm.parts[i].ib);
    }
    free(bm.data);
    bm.data=NULL;
    bm.stats.ready=bm.stats.pack_loaded=false;
}

static DWORD pbr_crc_update(const BYTE *p, DWORD n, DWORD crc)
{
    // Slicing-by-16 IEEE CRC32. The input can be unaligned.
    while(n>=16) {
        DWORD x;
        memcpy(&x,p,4);
        x^=crc;
        crc=bm.crc_table[15][x&255]^bm.crc_table[14][(x>>8)&255]^
            bm.crc_table[13][(x>>16)&255]^bm.crc_table[12][x>>24]^
            bm.crc_table[11][p[4]]^bm.crc_table[10][p[5]]^bm.crc_table[9][p[6]]^bm.crc_table[8][p[7]]^
            bm.crc_table[7][p[8]]^bm.crc_table[6][p[9]]^bm.crc_table[5][p[10]]^bm.crc_table[4][p[11]]^
            bm.crc_table[3][p[12]]^bm.crc_table[2][p[13]]^bm.crc_table[1][p[14]]^bm.crc_table[0][p[15]];
        p+=16; n-=16;
    }
    while(n--) crc=(crc>>8)^bm.crc_table[0][(crc^*p++)&255];
    return crc;
}

// Fold successive 128-bit blocks of reflected IEEE CRC32. Finish with the
// same scalar table for the last block and 0..15 remaining bytes (not CRC32C).
__attribute__((target("sse2,pclmul"),noinline))
static DWORD pbr_crc_fold(const BYTE *p, DWORD n)
{
    const __m128i powers=_mm_set_epi64x(0xccaa009eLL,0x1751997d0LL);
    __m128i x=_mm_xor_si128(_mm_loadu_si128((const __m128i *)p),_mm_cvtsi32_si128(-1));
    p+=16; n-=16;
    while(n>=16) {
        __m128i lo=_mm_clmulepi64_si128(x,powers,0x00);
        __m128i hi=_mm_clmulepi64_si128(x,powers,0x11);
        x=_mm_xor_si128(_mm_xor_si128(lo,hi),_mm_loadu_si128((const __m128i *)p));
        p+=16; n-=16;
    }
    BYTE tail[16];
    _mm_storeu_si128((__m128i *)tail,x);
    return ~pbr_crc_update(p,n,pbr_crc_update(tail,16,0));
}

static DWORD pbr_crc(const BYTE *p, DWORD n)
{
    if(bm.crc_fold && n>=128) return pbr_crc_fold(p,n);
    return ~pbr_crc_update(p,n,~0u);
}

static bool pbr_length(const BYTE *s, UINT n, UINT *p, UINT *len)
{
    if (*len==15) {
        UINT b;
        do {
            if (*p>=n || *len>UINT32_MAX-255) return false;
            b=s[(*p)++];
            *len+=b;
        } while (b==255);
    }
    return true;
}

static bool pbr_decode(const BYTE *s, UINT n, BYTE *o, UINT size)
{
    UINT p=0,q=0;
    while(p<n) {
        UINT token=s[p++],lit=token>>4,match=token&15;
        if(!pbr_length(s,n,&p,&lit)||lit>n-p||lit>size-q) return false;
        // Short copy fast path stays in both buffers. Any extra bytes
        // are beyond q+lit and are never used as match history.
        if(lit<=16 && n-p>=16 && size-q>=16) memcpy(o+q,s+p,16);
        else if(lit) memcpy(o+q,s+p,lit);
        p+=lit;
        q+=lit;
        if(p==n) return q==size;
        if(n-p<2) return false;
        UINT d=s[p]+256u*s[p+1];
        p+=2;
        if(!d||d>q||!pbr_length(s,n,&p,&match)||size-q<4||match>size-q-4) return false;
        match+=4;
        if(d>=16 && match<=16 && size-q>=16) memcpy(o+q,o+q-d,16);
        else if(d>=match) memcpy(o+q,o+q-d,match);
        else if(d==1) memset(o+q,o[q-1],match);
        else {
            // Expand a repeating pattern by doubling initialized history.
            // Each memcpy reads only previously written, non-overlapping bytes.
            UINT step=d;
            if(d>=16) {
                UINT k=0;
                for(;match-k>=16;k+=16) memcpy(o+q+k,o+q+k-d,16);
                if(k<match) memcpy(o+q+k,o+q+k-d,match-k);
            } else {
                memcpy(o+q,o+q-d,d);
                while(step<match) {
                    UINT count=step<match-step?step:match-step;
                    memcpy(o+q+step,o+q,count);
                    step+=count;
                }
            }
        }
        q+=match;
    }
    return false;
}

static bool pbr_finite(const void *data, size_t count)
{
    const BYTE *p=data;
    for(size_t i=0;i<count;i++) {
        float f;
        memcpy(&f,p+i*4,4);
        if(!isfinite(f)||fabsf(f)>1e8f) return false;
    }
    return true;
}

static unsigned r99_pack_skins(const KMATHeader *h)
{
    if(h->bone_count!=28) return 0;
    if(h->version==1 && h->chunk_count==R99_KMAT_V1_CHUNKS) return 1;
    if(h->version==2 && h->chunk_count==R99_KMAT_V2_CHUNKS) return R99_SKINS;
    if(h->version==3 && h->chunk_count==R99_KMAT_CHUNKS) return R99_SKINS;
    return 0;
}

static HRESULT pbr_load(void)
{
    wchar_t path[1024];
    if(!bm.path[0]) {
        HMODULE module;
        const wchar_t *tail=R99_PACK?L"kanouaya_r99\\renderer\\kanouaya_r99_pbr.kmat":L"kanouaya_flatline\\renderer\\kanouaya_flatline_pbr.kmat";
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCWSTR)&bm,&module)) return E_FAIL;
        DWORD len=GetModuleFileNameW(module,path,1024);
        if(!len||len>=1024) return E_FAIL;
        wchar_t *slash=wcsrchr(path,L'\\');
        if(!slash||slash-path+1+wcslen(tail)+1>1024) return E_FAIL;
        memcpy(slash+1,tail,(wcslen(tail)+1)*sizeof(*tail));
    } else wcscpy(path,bm.path);
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    LARGE_INTEGER size;
    DWORD got=0;
    bool ok=GetFileSizeEx(file,&size)&&size.QuadPart>=224&&size.QuadPart<=128*1024*1024;
    if(ok) {
        bm.size=size.LowPart;
        bm.data=malloc(bm.size);
        ok=bm.data&&ReadFile(file,bm.data,bm.size,&got,NULL)&&got==bm.size;
    }
    CloseHandle(file);
    if(!ok) { free(bm.data); bm.data=NULL; return E_FAIL; }
    unsigned eax,ebx,ecx,edx;
    bm.crc_fold=__get_cpuid(1,&eax,&ebx,&ecx,&edx) && (ecx & bit_PCLMUL) && (edx & bit_SSE2);
    for(DWORD i=0;i<256;i++) {
        DWORD x=i;
        for(int k=0;k<8;k++) x=(x>>1)^((x&1)?0xedb88320u:0);
        bm.crc_table[0][i]=x;
    }
    for(DWORD i=0;i<256;i++) {
        DWORD x=bm.crc_table[0][i];
        for(int j=1;j<16;j++) {
            x=(x>>8)^bm.crc_table[0][x&255];
            bm.crc_table[j][i]=x;
        }
    }
    KMATHeader *h=&bm.header;
    memcpy(h,bm.data,sizeof(*h));
    if(memcmp(h->magic,R99_PACK?R99_KMAT_MAGIC:KMAT_MAGIC,8)||!h->bone_count||
       h->bone_count>PBR_MAX_BONES||!(R99_PACK?r99_pack_skins(h):((h->version==1&&h->chunk_count==14)||
       (h->version==2&&h->chunk_count==36)||
       (h->version==KMAT_VERSION&&h->chunk_count==PBR_CHUNKS)))||!pbr_finite(h->material,50)||
       bm.size<sizeof(*h)+sizeof(KMATBone)*h->bone_count||
       pbr_crc(bm.data+sizeof(*h),bm.size-sizeof(*h))!=h->body_crc32) {
        free(bm.data); bm.data=NULL;
        return E_INVALIDARG;
    }
    memcpy(bm.bones,bm.data+sizeof(*h),sizeof(KMATBone)*h->bone_count);
    for(UINT i=0;i<h->bone_count;i++) {
        KMATBone *b=&bm.bones[i];
        if(!b->name[0]||!memchr(b->name,0,32)||!pbr_finite(b->poseToBone,12)) {
            free(bm.data); bm.data=NULL;
            return E_INVALIDARG;
        }
        const UINT expected_r99 = i<27 ? 65u+i : 0u;
        if(R99_PACK && b->mdl_index!=expected_r99) {
            free(bm.data); bm.data=NULL;
            return E_INVALIDARG;
        }
        for(UINT j=0;j<i;j++) if(!strcmp(b->name,bm.bones[j].name)) {
            free(bm.data); bm.data=NULL;
            return E_INVALIDARG;
        }
    }
    if(!R99_PACK && h->version>=2) {
        UINT pos=sizeof(*h)+h->bone_count*sizeof(KMATBone);
        if(bm.size-pos<sizeof(bm.variants)||!pbr_finite(bm.data+pos,150)) {
            free(bm.data); bm.data=NULL;
            return E_INVALIDARG;
        }
        memcpy(bm.variants,bm.data+pos,sizeof(bm.variants));
    }
    bm.has_cro=R99_PACK && h->version>=3 && h->chunk_count==R99_KMAT_CHUNKS;
    bm.stats.skin_count=R99_PACK?r99_pack_skins(h):(h->version>=2?PBR_SKINS:1);
    bm.stats.ready=bm.stats.pack_loaded=true;
    return S_OK;
}

static void pbr_failure(HRESULT hr, bool fatal)
{
    bm.stats.last_error=hr;
    bm.stats.failures++;
    if(++bm.stats.consecutive_errors>=ERROR_LIMIT||fatal) {
        pbr_free();
        bm.stats.failed=true;
    }
}

void pbr_d3d9_on_lost_device(void)
{
    active_pack=&r99_pbr;
    pbr_free();
    bm.device=NULL;
    active_pack=&flatline_pbr;
    pbr_free();
    bm.device=NULL;
    publish_pbr_stats();
}

static HRESULT pbr_upload(IDirect3DDevice9 *dev);
static bool pbr_warmup_pipelines(IDirect3DDevice9 *dev);

static void init_pack(void *device)
{
    pbr_free();
    bm.latency_checked=false;
    InterlockedExchange(&plain_device,0);
    bm.device=device;
    bm.pipelines_warmed=false;
    bm.stats.failed=false;
    bm.stats.last_error=bm.stats.consecutive_errors=0;
    if(device) {
        ULONGLONG start=GetTickCount64();
        HRESULT hr=pbr_load();
        if(!bm.path[0] && (hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
                            hr==HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND))) {
            publish_pbr_stats();
            return;
        }
        if(FAILED(hr)) pbr_failure(hr,true);
        else {
            // Run on the device creation/reset thread, never issue D3D calls on a worker.
            hr=pbr_upload(bm.device);
            if(SUCCEEDED(hr)) {
                // VFX initialization remains retryable on a later render if the driver isn't ready.
                if(!R99_PACK && SUCCEEDED(ensure_resources(bm.device)))
                    bm.pipelines_warmed=pbr_warmup_pipelines(bm.device);
            }
            if(FAILED(hr)) {
                pbr_free();
                bm.stats.ready=bm.stats.pack_loaded=!R99_PACK;
                pbr_failure(hr,false);
            }
        }
        bm.stats.warmup_ms=(unsigned)(GetTickCount64()-start);
        bm.stats.warmup_hr=hr;
    }
    publish_pbr_stats();
}

void pbr_d3d9_on_device(void *device)
{
    init_pack(device);
    active_pack=&r99_pbr;
    init_pack(device);
    active_pack=&flatline_pbr;
}

void pbr_d3d9_shutdown(void)
{
    active_pack=&r99_pbr;
    pbr_free();
    memset(&bm,0,sizeof(bm));
    active_pack=&flatline_pbr;
    pbr_free();
    memset(&bm,0,sizeof(bm));
    publish_pbr_stats();
}

void pbr_d3d9_set_pack_path(const wchar_t *path)
{
    AcquireSRWLockExclusive(&render_lock);
    UINT n=0;
    while(path&&n<1024&&path[n]) n++;
    if(n>=1024) {
        bm.path[0]=L'?';
        bm.path[1]=0;
    } else if(path) memcpy(bm.path,path,(n+1)*sizeof(*path));
    else bm.path[0]=0;
    init_pack(bm.device);
    ReleaseSRWLockExclusive(&render_lock);
}

PBRD3D9Stats pbr_d3d9_get_stats(void)
{
    AcquireSRWLockShared(&stats_lock);
    PBRD3D9Stats stats=published_stats;
    ReleaseSRWLockShared(&stats_lock);
    return stats;
}

PBRD3D9Stats pbr_d3d9_get_r99_stats(void)
{
    AcquireSRWLockShared(&stats_lock);
    PBRD3D9Stats stats=published_r99_stats;
    ReleaseSRWLockShared(&stats_lock);
    return stats;
}

bool pbr_d3d9_is_ready(void) { return pbr_d3d9_get_stats().ready; }

bool pbr_d3d9_get_bone_table(KMATBone out[PBR_MAX_BONES], uint32_t *count)
{
    if(!out||!count) return false;
    AcquireSRWLockShared(&render_lock);
    *count=bm.stats.pack_loaded?bm.header.bone_count:0;
    memcpy(out,bm.bones,*count*sizeof(*out));
    ReleaseSRWLockShared(&render_lock);
    return *count!=0;
}

static void pbr_mul3x4(float out[3][4],const float a[3][4],const float b[3][4])
{
    for(unsigned i=0;i<3;++i) for(unsigned j=0;j<4;++j)
        out[i][j]=a[i][0]*b[0][j]+a[i][1]*b[1][j]+a[i][2]*b[2][j]+(j==3?a[i][3]:0.f);
}

bool r99_pbr_pose(PBRFrameSnapshot *s,const float (*bones)[3][4],const float (*panel_local)[3][4],bool world,unsigned optic)
{
    if(!s || !bones) return false;
    AcquireSRWLockShared(&render_lock);
    const PBRContext *ctx=&r99_pbr;
    bool ready=ctx->stats.ready && !ctx->stats.failed && (!world || ctx->stats.world_ready) && ctx->header.bone_count==28;
    if(ready) {
        memset(s->bones,0,sizeof(s->bones));
        if(world) {
            const KMATBone *bone=&ctx->bones[27];
            pbr_mul3x4(s->bones[27],bones[bone->mdl_index],bone->poseToBone);
        } else {
            const float (*base)[4]=bones[ctx->bones[0].mdl_index];
            pbr_mul3x4(s->bones[0],base,ctx->bones[0].poseToBone);
            for(unsigned p=0;p<24;++p) {
                if(panel_local) {
                    float panel_world[3][4];
                    pbr_mul3x4(panel_world,base,panel_local[p]);
                    pbr_mul3x4(s->bones[1+p],panel_world,ctx->bones[1+p].poseToBone);
                } else {
                    pbr_mul3x4(s->bones[1+p],bones[ctx->bones[1+p].mdl_index],ctx->bones[1+p].poseToBone);
                }
            }
            for(unsigned k=25;k<27;++k) {
                const KMATBone *bone=&ctx->bones[k];
                pbr_mul3x4(s->bones[k],bones[bone->mdl_index],bone->poseToBone);
            }
        }
        s->bone_count=28;
        s->r99=true;
        s->world=world;
        s->optic=(uint8_t)(optic==2 && ctx->has_cro ? 2 : optic==1 ? 1 : 0);
        s->draw_iron_sight=!s->optic;
        // World submits a coherent skin + FX snapshot before pose setup.
        // VM selects its skin after pose setup.
        if(!world) s->skin_variant=0;
        s->has_ammo=false;
        s->shell_count=0;
        ready=pbr_finite(s->bones,28*12);
    }
    s->active=ready;
    ReleaseSRWLockShared(&render_lock);
    return ready;
}

bool r99_pbr_has_cro(void)
{
    AcquireSRWLockShared(&render_lock);
    bool ok=r99_pbr.stats.ready && r99_pbr.has_cro;
    ReleaseSRWLockShared(&render_lock);
    return ok;
}

void r99_pbr_threat_diag(unsigned *begin_ok,unsigned *skip_sz,unsigned *begin_err,unsigned *lens_drawn,unsigned *lens_threat)
{
    AcquireSRWLockShared(&render_lock);
    if(begin_ok) *begin_ok=r99_pbr.threat.diag_begin_ok;
    if(skip_sz) *skip_sz=r99_pbr.threat.diag_skip_sz;
    if(begin_err) *begin_err=r99_pbr.threat.diag_begin_err;
    if(lens_drawn) *lens_drawn=r99_pbr.threat.diag_lens_drawn;
    if(lens_threat) *lens_threat=r99_pbr.threat.diag_lens_threat;
    ReleaseSRWLockShared(&render_lock);
}

static UINT pbr_tex_slot(UINT id)
{
    if(!R99_PACK || id<24) return id;
    if(id>=R99_CRO_ALBEDO) return id-R99_CRO_ALBEDO+37;
    return id>=R99_RT01_ALBEDO ? id-R99_RT01_ALBEDO+23 : id-9;
}

static bool pbr_two_channel(UINT slot)
{
    // R99 body normals, flow A, HCOG, alternate normal and CRO normal.
    if(R99_PACK) return slot==1 || slot==7 || slot==10 || slot==24 || slot==38;
    return slot==1 || slot==7 || slot==15 || slot==20 || slot==25 || slot==37 || slot==42;
}

static bool pbr_can_pack(IDirect3DDevice9 *dev)
{
    IDirect3D9 *api=NULL;
    D3DDEVICE_CREATION_PARAMETERS params;
    D3DDISPLAYMODE mode;
    if(!dev->lpVtbl->GetCreationParameters || !dev->lpVtbl->GetDisplayMode || !dev->lpVtbl->GetDirect3D ||
       FAILED(DEVICE(GetCreationParameters,&params)) || FAILED(DEVICE(GetDisplayMode,0,&mode)) ||
       FAILED(DEVICE(GetDirect3D,&api)) || !api) return false;
    HRESULT hr=IDirect3D9_CheckDeviceFormat(api,params.AdapterOrdinal,params.DeviceType,
        mode.Format,D3DUSAGE_QUERY_FILTER,D3DRTYPE_TEXTURE,D3DFMT_A8L8);
    IDirect3D9_Release(api);
    return SUCCEEDED(hr);
}

static HRESULT pbr_texture(IDirect3DDevice9 *dev,const KMATChunk *c,const BYTE *data)
{
    IDirect3DBaseTexture9 *stage=NULL;
    bool cube=c->id==8;
    const UINT height=R99_PACK ? r99_tex_heights[c->id] : c->a;
    const bool compact=bm.compact && pbr_two_channel(pbr_tex_slot(c->id));
    HRESULT hr=S_OK;
    for(int i=0;i<2;i++) {
        D3DPOOL pool=i?D3DPOOL_DEFAULT:D3DPOOL_SYSTEMMEM;
        IDirect3DBaseTexture9 **dst=i?&bm.textures[pbr_tex_slot(c->id)]:&stage;
        hr=cube?DEVICE(CreateCubeTexture,c->a,c->b,0,D3DFMT_A16B16G16R16F,pool,(IDirect3DCubeTexture9**)dst,NULL):
                DEVICE(CreateTexture,c->a,height,c->b,0,compact?D3DFMT_A8L8:D3DFMT_A8R8G8B8,pool,(IDirect3DTexture9**)dst,NULL);
        if(FAILED(hr)) goto done;
    }
    for(UINT mip=0;mip<c->b;mip++) {
        UINT n=(c->a>>mip)?(c->a>>mip):1u, row=n*(cube?8:4);
        for(UINT f=0;f<(cube?6u:1u);f++) {
            D3DLOCKED_RECT lock;
            hr=cube?IDirect3DCubeTexture9_LockRect((IDirect3DCubeTexture9*)stage,f,mip,&lock,NULL,0):
                    IDirect3DTexture9_LockRect((IDirect3DTexture9*)stage,mip,&lock,NULL,0);
            if(FAILED(hr)) goto done;
            bool valid=lock.pBits&&lock.Pitch>=(int)(compact?n*2:row);
            UINT rows=(height>>mip)?(height>>mip):1u;
            if(valid && !compact && lock.Pitch==(int)row) {
                memcpy(lock.pBits,data,rows*row);
                data+=rows*row;
            } else if(valid) for(UINT y=0;y<rows;y++,data+=row) {
                BYTE *dst=(BYTE*)lock.pBits+y*lock.Pitch;
                if(!compact) memcpy(dst,data,row);
                else for(UINT x=0;x<n;x++) {
                    dst[2*x]=data[4*x+2];
                    dst[2*x+1]=data[4*x+1];
                }
            }
            hr=cube?IDirect3DCubeTexture9_UnlockRect((IDirect3DCubeTexture9*)stage,f,mip):
                    IDirect3DTexture9_UnlockRect((IDirect3DTexture9*)stage,mip);
            if(!valid) hr=E_FAIL;
            if(FAILED(hr)) goto done;
        }
    }
    hr=DEVICE(UpdateTexture,stage,bm.textures[pbr_tex_slot(c->id)]);
done:
    if(compact && FAILED(hr)) bm.compact_failed=true;
    RELEASE(IDirect3DBaseTexture9,stage);
    return hr;
}

static bool r99_panel_triangle(const KMATVertex *v,const UINT *idx)
{
    for(unsigned j=0;j<3;j++) {
        const unsigned bone=v[idx[j]].bone_idx[0];
        if(bone<1 || bone>24) return false;
    }
    return true;
}

static HRESULT pbr_mesh(IDirect3DDevice9 *dev,const KMATChunk *c,const BYTE *data)
{
    HRESULT hr;
    PBRMesh *m=&bm.parts[R99_PACK?(c->id>=R99_CRO_VM_MESH?27+c->id-R99_CRO_VM_MESH:c->id>=R99_RT01_GLITCH_BASE?22+c->id-R99_RT01_GLITCH_BASE:c->id>=32?c->id-23:c->id-15):c->id>=PBR_OPTIC_MESH?9+c->id-PBR_OPTIC_MESH:c->id>=PBR_ALT_MESH?5+c->id-PBR_ALT_MESH:c->id-9];
    UINT vb=c->a*sizeof(KMATVertex),ib=c->b*4;
    const KMATVertex *v=(const KMATVertex*)data;
    const UINT *idx=(const UINT*)(data+vb);
    for(UINT i=0;i<c->a;i++)
        if(!pbr_finite(v+i,14)||!pbr_finite(v[i].bone_wt,2)||
           v[i].bone_idx[0]>=bm.header.bone_count||v[i].bone_idx[1]>=bm.header.bone_count) return E_INVALIDARG;
    for(UINT i=0;i<c->b;i++) if(idx[i]>=c->a) return E_INVALIDARG;
    m->vertices=c->a;
    m->indices=c->b;
    m->material=c->c&255;
    // Retain the exact original draw order. A second range in the same IB
    // references only triangles wholly attached to the 24 moving panels.
    m->panel_indices=0;
    const bool panel_body=R99_PACK && m==&bm.parts[0];
    if(panel_body) {
        for(UINT i=0;i+2<c->b;i+=3)
            if(r99_panel_triangle(v,idx+i)) m->panel_indices+=3;
    }
    void *p;
    TRY(DEVICE(CreateVertexBuffer,vb,D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&m->vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(m->vb,0,vb,&p,0));
    memcpy(p,data,vb);
    TRY(IDirect3DVertexBuffer9_Unlock(m->vb));
    TRY(DEVICE(CreateIndexBuffer,ib+4*m->panel_indices,D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&m->ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(m->ib,0,ib,&p,0));
    memcpy(p,data+vb,ib);
    if(m->panel_indices) {
        UINT *tail=(UINT *)p+c->b;
        for(UINT i=0;i+2<c->b;i+=3)
            if(r99_panel_triangle(v,idx+i)) {
                memcpy(tail,idx+i,3*sizeof(UINT));
                tail+=3;
            }
    }
    return IDirect3DIndexBuffer9_Unlock(m->ib);
}

static bool pbr_shape(const KMATChunk *c)
{
    if(!c->comp_size||!c->raw_size||c->codec>PBR_LZ4||
       (c->codec==PBR_RAW&&c->raw_size!=c->comp_size)) return false;
    if(R99_PACK) {
        if(c->id>=R99_KMAT_CHUNKS) return false;
        const unsigned *shape=r99_shapes[c->id];
        return c->a==shape[0] && c->b==shape[1] && c->c==shape[2] && c->raw_size==shape[3];
    }
    if(c->id>=PBR_OPTICS && c->id<=PBR_WHITE) {
        UINT side=c->id==PBR_WHITE?1:c->id<41?1024:512;
        UINT slot=(c->id-PBR_OPTICS)%5;
        return c->a==side && c->b==(side==1?1u:side==1024?11u:10u) &&
               c->c==(slot==0||slot>=3) && c->raw_size==4*((4*side*side-1)/3);
    }
    if(c->id>=PBR_OPTIC_MESH) {
        if(c->id>=PBR_CHUNKS) return false;
        bool first=c->id==PBR_OPTIC_MESH;
        return !c->c && c->a==(first?1872u:2458u) && c->b==(first?6138u:8382u) &&
               c->raw_size==68*c->a+4*c->b;
    }
    if(c->id>=14&&c->id<=PBR_RAMP) {
        UINT side=c->id==PBR_RAMP?128:2048;
        UINT slot=(c->id-14)%5;
        UINT srgb=c->id==PBR_RAMP||(c->id<29&&(slot==0||slot>=3));
        return c->a==side&&c->b==(side==128?8u:12u)&&c->c==srgb&&
               c->raw_size==4*((4*side*side-1)/3);
    }
    if(c->id<9) {
        UINT side=c->id<6?2048:c->id==6?512:256;
        UINT total=0,levels=0;
        for(UINT n=side;n;n>>=1) { total+=n*n*(c->id==8?48:4); levels++; }
        return c->a==side&&c->b==levels&&c->raw_size==total&&c->c==((0x79u>>c->id)&1);
    }
    static const UINT flags[]={0,1,0,256,257};
    return c->c==flags[c->id>=PBR_ALT_MESH?1+c->id-PBR_ALT_MESH:c->id-9]&&c->a&&c->a<=262144&&c->b&&c->b<=1572864&&
           !(c->b%3)&&c->raw_size==68*c->a+4*c->b;
}

#define AMMO_ROW(l,r,y,z,ny,nz,v,k) \
    {l,y+.012f*(ny),z+.012f*(nz),0,v,k},{r,y+.012f*(ny),z+.012f*(nz),1,v,k}
static HRESULT pbr_upload_shell_eject(IDirect3DDevice9 *dev)
{
    static const D3DVERTEXELEMENT9 decl[]={
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_NORMAL,0},
        {0,24,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},
        {0,32,D3DDECLTYPE_FLOAT4,0,D3DDECLUSAGE_TANGENT,0},D3DDECL_END()
    };
    HRESULT hr;
    void *data;
    const void *vertices=R99_PACK?r99_shell_eject_vertices:shell_eject_vertices;
    const void *indices=R99_PACK?r99_shell_eject_indices:shell_eject_indices;
    const UINT vertices_bytes=R99_PACK?sizeof(r99_shell_eject_vertices):sizeof(shell_eject_vertices);
    const UINT indices_bytes=R99_PACK?sizeof(r99_shell_eject_indices):sizeof(shell_eject_indices);
    TRY(DEVICE(CreateVertexBuffer,vertices_bytes,D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&bm.shell_eject_vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(bm.shell_eject_vb,0,vertices_bytes,&data,0));
    memcpy(data,vertices,vertices_bytes);
    TRY(IDirect3DVertexBuffer9_Unlock(bm.shell_eject_vb));
    TRY(DEVICE(CreateIndexBuffer,indices_bytes,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&bm.shell_eject_ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(bm.shell_eject_ib,0,indices_bytes,&data,0));
    memcpy(data,indices,indices_bytes);
    TRY(IDirect3DIndexBuffer9_Unlock(bm.shell_eject_ib));
    TRY(DEVICE(CreateVertexDeclaration,decl,&bm.shell_eject_layout));
    TRY(DEVICE(CreateVertexShader,(const DWORD*)shell_eject_vs30,&bm.shell_eject_vs));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)shell_eject_ps30,&bm.shell_eject_ps));
    static const BYTE *const blocks[2][3]={
        {shell_eject_col_ao,shell_eject_spc_gls,shell_eject_nml},
        {r99_shell_eject_col_ao,r99_shell_eject_spc_gls,r99_shell_eject_nml}
    };
    static const UINT sizes[2][3]={
        {sizeof(shell_eject_col_ao),sizeof(shell_eject_spc_gls),sizeof(shell_eject_nml)},
        {sizeof(r99_shell_eject_col_ao),sizeof(r99_shell_eject_spc_gls),sizeof(r99_shell_eject_nml)}
    };
    enum { W=128, ROW=W*4, SIZE=ROW*W };
    for(int i=0;i<3;i++)
        TRY(DEVICE(CreateTexture,W,W,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&bm.shell_eject_tex[i],NULL));
    IDirect3DTexture9 *stage=NULL;
    TRY(DEVICE(CreateTexture,W,W,1,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,NULL));
    BYTE *raw=malloc(SIZE);
    if(!raw) hr=E_OUTOFMEMORY;
    for(int i=0;i<3 && SUCCEEDED(hr);i++) {
        D3DLOCKED_RECT lock;
        if(!pbr_decode(blocks[R99_PACK][i],sizes[R99_PACK][i],raw,SIZE)) { hr=E_INVALIDARG; break; }
        hr=IDirect3DTexture9_LockRect(stage,0,&lock,NULL,0);
        if(FAILED(hr)) break;
        for(int y=0;y<W;y++) memcpy((BYTE*)lock.pBits+y*lock.Pitch,raw+y*ROW,ROW);
        hr=IDirect3DTexture9_UnlockRect(stage,0);
        if(SUCCEEDED(hr)) hr=DEVICE(UpdateTexture,(IDirect3DBaseTexture9*)stage,
                                                (IDirect3DBaseTexture9*)bm.shell_eject_tex[i]);
    }
    free(raw);
    RELEASE(IDirect3DTexture9,stage);
    return hr;
}

static HRESULT pbr_upload_counter(IDirect3DDevice9 *dev,const void *verts,UINT vb_size,
    const WORD *idx,UINT ib_size,const BYTE *packed,UINT packed_size,const BYTE *ps,int W,int H)
{
    static const D3DVERTEXELEMENT9 decl[]={
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()
    };
    HRESULT hr;
    void *data;
    TRY(DEVICE(CreateVertexBuffer,vb_size,D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&bm.ammo_vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(bm.ammo_vb,0,vb_size,&data,0));
    memcpy(data,verts,vb_size);
    TRY(IDirect3DVertexBuffer9_Unlock(bm.ammo_vb));
    TRY(DEVICE(CreateIndexBuffer,ib_size,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&bm.ammo_ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(bm.ammo_ib,0,ib_size,&data,0));
    memcpy(data,idx,ib_size);
    TRY(IDirect3DIndexBuffer9_Unlock(bm.ammo_ib));
    TRY(DEVICE(CreateVertexDeclaration,decl,&bm.ammo_layout));
    TRY(DEVICE(CreateVertexShader,(const DWORD*)ammo_display_vs30,&bm.ammo_vs));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)ps,&bm.ammo_ps));
    TRY(DEVICE(CreateTexture,W,H,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&bm.ammo,NULL));
    IDirect3DTexture9 *stage=NULL;
    TRY(DEVICE(CreateTexture,W,H,1,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,NULL));
    BYTE *raw=malloc(W*H*2);
    D3DLOCKED_RECT lock;
    if(!raw) hr=E_OUTOFMEMORY;
    else if(!pbr_decode(packed,packed_size,raw,W*H*2)) hr=E_INVALIDARG;
    else if(SUCCEEDED(hr=IDirect3DTexture9_LockRect(stage,0,&lock,NULL,0))) {
        for(int y=0;y<H;++y) {
            DWORD *dst=(DWORD*)((BYTE*)lock.pBits+y*lock.Pitch);
            const BYTE *r=raw+y*W*2;
            for(int x=0;x<W;++x) dst[x]=0xff000000u|(r[2*x]<<16)|(r[2*x+1]<<8);
        }
        hr=IDirect3DTexture9_UnlockRect(stage,0);
    }
    if(SUCCEEDED(hr)) hr=DEVICE(UpdateTexture,(IDirect3DBaseTexture9*)stage,(IDirect3DBaseTexture9*)bm.ammo);
    RELEASE(IDirect3DTexture9,stage);
    free(raw);
    return hr;
}

static HRESULT pbr_upload_r99_hcog_lens(IDirect3DDevice9 *dev)
{
    // Exact 1P 1x HCOG reticle quad from vm_sight_hcog_1x.smd (bound to def_c_base = bone 0).
    static const KMATVertex verts[4]={
        {{-0.246616069f,5.800764444f,6.95f},{0,0,-1},{0,0},{1,0,0,1},{0,0},{0,0,0,0},{1,0}},
        {{-0.246616069f,6.293996581f,6.95f},{0,0,-1},{0,1},{1,0,0,1},{0,1},{0,0,0,0},{1,0}},
        {{+0.246616069f,6.293996581f,6.95f},{0,0,-1},{1,1},{1,0,0,1},{1,1},{0,0,0,0},{1,0}},
        {{+0.246616069f,5.800764444f,6.95f},{0,0,-1},{1,0},{1,0,0,1},{1,0},{0,0,0,0},{1,0}},
    };
    static const UINT idx[6]={0,1,2,0,2,3};
    HRESULT hr;
    void *data;
    TRY(DEVICE(CreateVertexBuffer,sizeof(verts),D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&bm.hcog_lens_vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(bm.hcog_lens_vb,0,sizeof(verts),&data,0));
    memcpy(data,verts,sizeof(verts));
    TRY(IDirect3DVertexBuffer9_Unlock(bm.hcog_lens_vb));
    TRY(DEVICE(CreateIndexBuffer,sizeof(idx),D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&bm.hcog_lens_ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(bm.hcog_lens_ib,0,sizeof(idx),&data,0));
    memcpy(data,idx,sizeof(idx));
    return IDirect3DIndexBuffer9_Unlock(bm.hcog_lens_ib);
}

static HRESULT pbr_upload_flatline_optic_lens(IDirect3DDevice9 *dev)
{
    // 1P Flatline reticle quads (bound to def_front_top = KMAT bone 1):
    // [0..3]: 1x HCOG centered on ads_sight_calibs[1] (-0.041, 5.9215657, 6.90) with R-99's exact +-0.246616069 quad size.
    // [4..7]: 2x Bruiser exact vm_sight_hcog_2x quad (v=0 top, v=1 bottom).
    static const KMATVertex verts[8]={
        {{-0.287616069f,6.168181769f,6.90f},{0,0,-1},{0,0},{1,0,0,1},{0,0},{0,0,0,0},{1,0}},
        {{+0.205616069f,6.168181769f,6.90f},{0,0,-1},{1,0},{1,0,0,1},{1,0},{0,0,0,0},{1,0}},
        {{+0.205616069f,5.674949631f,6.90f},{0,0,-1},{1,1},{1,0,0,1},{1,1},{0,0,0,0},{1,0}},
        {{-0.287616069f,5.674949631f,6.90f},{0,0,-1},{0,1},{1,0,0,1},{0,1},{0,0,0,0},{1,0}},
        {{-0.509500000f,6.840970000f,6.88f},{0,0,-1},{0,0},{1,0,0,1},{0,0},{0,0,0,0},{1,0}},
        {{+0.509500000f,6.840970000f,6.88f},{0,0,-1},{1,0},{1,0,0,1},{1,0},{0,0,0,0},{1,0}},
        {{+0.509500000f,5.821960000f,6.88f},{0,0,-1},{1,1},{1,0,0,1},{1,1},{0,0,0,0},{1,0}},
        {{-0.509500000f,5.821960000f,6.88f},{0,0,-1},{0,1},{1,0,0,1},{0,1},{0,0,0,0},{1,0}},
    };
    static const UINT idx[12]={0,1,2,0,2,3, 4,5,6,4,6,7};
    HRESULT hr;
    void *data;
    TRY(DEVICE(CreateVertexBuffer,sizeof(verts),D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&bm.hcog_lens_vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(bm.hcog_lens_vb,0,sizeof(verts),&data,0));
    memcpy(data,verts,sizeof(verts));
    TRY(IDirect3DVertexBuffer9_Unlock(bm.hcog_lens_vb));
    TRY(DEVICE(CreateIndexBuffer,sizeof(idx),D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&bm.hcog_lens_ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(bm.hcog_lens_ib,0,sizeof(idx),&data,0));
    memcpy(data,idx,sizeof(idx));
    return IDirect3DIndexBuffer9_Unlock(bm.hcog_lens_ib);
}

static HRESULT pbr_upload_r99_ammo(IDirect3DDevice9 *dev)
{
    return pbr_upload_counter(dev,r99_ammo_verts,sizeof(r99_ammo_verts),r99_ammo_idx,sizeof(r99_ammo_idx),
        r99_ammo_lz4,sizeof(r99_ammo_lz4),r99_ammo_ps30,R99_AMMO_ATLAS_W,R99_AMMO_ATLAS_H);
}

static HRESULT pbr_upload_ammo(IDirect3DDevice9 *dev)
{
    static const float verts[][6]={
        AMMO_ROW(0.221f,-0.222f,4.6171f,2.61481f,0.57337868f,-0.81929048f,0,0),
        AMMO_ROW(0.221f,-0.222f,4.22933f,2.34343f,0.57337868f,-0.81929048f,1,0),
        AMMO_ROW(0.221f,-0.222f,4.22933f,2.34343f,0.57337868f,-0.81929048f,0,1),
        AMMO_ROW(0.221f,-0.222f,3.96644f,2.15945f,0.57337868f,-0.81929048f,.702f,1),
        AMMO_ROW(0.206f,-0.207f,3.94105f,2.13699f,0.77522575f,-0.63168428f,.776f,1),
        AMMO_ROW(0.109f,-0.110f,3.879f,2.06084f,0.77522575f,-0.63168428f,1,1),
        AMMO_ROW(0.183f,-0.184f,4.733f,2.53076f,-0.71041096f,-0.70378709f,0,2),
        AMMO_ROW(0.201f,-0.202f,4.665f,2.5994f,-0.71041096f,-0.70378709f,1,2)
    };
    static const WORD idx[]={0,1,2,2,1,3,4,5,6,6,5,7,6,7,8,8,7,9,8,9,10,10,9,11,12,13,14,14,13,15};
#undef AMMO_ROW
    return pbr_upload_counter(dev,verts,sizeof(verts),idx,sizeof(idx),
        ammo_display_lz4,sizeof(ammo_display_lz4),ammo_display_ps30,512,768);
}

static HRESULT pbr_chunks(IDirect3DDevice9 *dev,BYTE **scratch)
{
    HRESULT hr;
    const BYTE *encoded[R99_KMAT_CHUNKS]={0};
    KMATChunk prior[R99_KMAT_CHUNKS];
    UINT capacity=0;
    UINT p=sizeof(KMATHeader)+bm.header.bone_count*sizeof(KMATBone);
    if(!R99_PACK && bm.header.version>=2) p+=sizeof(bm.variants);
    for(UINT i=0;i<bm.header.chunk_count;i++) {
        KMATChunk c;
        if(bm.size-p<sizeof(c)) return E_INVALIDARG;
        memcpy(&c,bm.data+p,sizeof(c));
        p+=sizeof(c);
        if(c.id!=i||c.comp_size>bm.size-p||!pbr_shape(&c)) return E_INVALIDARG;
        bool texture=R99_PACK?(r99_tex_heights[i]!=0):i<9||(i>=14&&i<=PBR_RAMP)||(i>=PBR_OPTICS&&i<=PBR_WHITE);
        if(texture && i!=8) {
            // Share immutable 2D resources only after a verified upload in THIS
            // pack. Require identical storage, metadata and every encoded byte.
            UINT prev=0;
            for(;prev<i;prev++) {
                if(!encoded[prev] || (bm.compact && pbr_two_channel(pbr_tex_slot(i))!=pbr_two_channel(pbr_tex_slot(prev)))) continue;
                const KMATChunk *v=&prior[prev];
                if((!R99_PACK || r99_tex_heights[i]==r99_tex_heights[prev]) && c.a==v->a && c.b==v->b && c.c==v->c && c.codec==v->codec &&
                   c.raw_size==v->raw_size && c.comp_size==v->comp_size && c.crc32==v->crc32 &&
                   !memcmp(encoded[prev],bm.data+p,c.comp_size)) break;
            }
            if(prev<i) {
                bm.textures[pbr_tex_slot(i)]=bm.textures[pbr_tex_slot(prev)];
                IDirect3DBaseTexture9_AddRef(bm.textures[pbr_tex_slot(i)]);
                p+=c.comp_size;
                continue;
            }
        }
        if(c.raw_size>capacity) {
            free(*scratch);
            *scratch=malloc(c.raw_size);
            if(!*scratch) return E_OUTOFMEMORY;
            capacity=c.raw_size;
        }
        BYTE *raw=*scratch;
        bool ok=true;
        if(c.codec) ok=pbr_decode(bm.data+p,c.comp_size,raw,c.raw_size);
        else memcpy(raw,bm.data+p,c.raw_size);
        if(!ok||pbr_crc(raw,c.raw_size)!=c.crc32) hr=E_INVALIDARG;
        else hr=texture?pbr_texture(dev,&c,raw):pbr_mesh(dev,&c,raw);
        if(FAILED(hr)) return hr;
        if(texture && i!=8) {
            encoded[i]=bm.data+p;
            prior[i]=c;
        }
        p+=c.comp_size;
    }
    if(p!=bm.size) return E_INVALIDARG;
    return S_OK;
}

static HRESULT pbr_upload(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    if(bm.layout) return S_OK;
    if(!bm.data) {
        DWORD crc=bm.header.body_crc32;
        KMATHeader saved=bm.header;
        KMATBone table[PBR_MAX_BONES];
        memcpy(table,bm.bones,sizeof(table));
        hr=pbr_load();
        if(FAILED(hr)||crc!=bm.header.body_crc32||saved.bone_count!=bm.header.bone_count) {
            free(bm.data); bm.data=NULL;
            bm.header=saved;
            memcpy(bm.bones,table,sizeof(table));
            return E_INVALIDARG;
        }
    }
    bm.compact=bm.header.version==3 && pbr_can_pack(dev);
    for(;;) {
        bm.compact_failed=false;
        const DWORD *base=(const DWORD*)(R99_PACK?(bm.compact?r99_body_compact_ps30:r99_body_ps30):bm.compact?pbr_mat_compact_ps30:pbr_mat_ps30);
        const DWORD *variant=(const DWORD*)(bm.compact?pbr_variant_compact_ps30:pbr_variant_ps30);
        hr=DEVICE(CreatePixelShader,base,&bm.ps[0]);
        // A packed body and world must agree on the second channel.
        if(SUCCEEDED(hr) && R99_PACK && bm.compact)
            hr=DEVICE(CreatePixelShader,(const DWORD*)r99_world_compact_ps30,&bm.world_ps[0]);
        if(SUCCEEDED(hr) && !R99_PACK && bm.header.version>=2)
            hr=DEVICE(CreatePixelShader,variant,&bm.variant_ps);
        if(FAILED(hr)) bm.compact_failed=bm.compact;
        else {
            BYTE *scratch=NULL;
            hr=pbr_chunks(dev,&scratch);
            free(scratch);
        }
        if(SUCCEEDED(hr)) break;
        if(!bm.compact_failed) return hr;
        // One retry on unsupported packed resources only, never bypass a pack error.
        BYTE *source=bm.data;
        bm.data=NULL;
        pbr_free();
        bm.data=source;
        bm.stats.ready=bm.stats.pack_loaded=true;
        bm.compact=false;
    }
    free(bm.data);
    bm.data=NULL;
    static const D3DVERTEXELEMENT9 decl[]={
        {0,0,2,0,0,0},{0,12,2,0,3,0},{0,24,1,0,5,0},{0,32,3,0,6,0},
        {0,48,1,0,5,1},{0,56,5,0,2,0},{0,60,1,0,1,0},D3DDECL_END()
    };
    TRY(DEVICE(CreateVertexShader,(const DWORD*)(R99_PACK?r99_skin_vs30:pbr_skin_vs30),&bm.vs[0]));
    TRY(DEVICE(CreateVertexShader,(const DWORD*)(R99_PACK?r99_resolve_vs30:pbr_resolve_vs30),&bm.vs[1]));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)pbr_resolve_ps30,&bm.ps[1]));
    if(R99_PACK) {
        TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_glitch_cutout_ps30,&bm.fx_ps[0]));
        TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_glitch_trans_ps30,&bm.fx_ps[1]));
        TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_fx_sprite_ps30,&bm.fx_ps[2]));
        if(bm.stats.skin_count>=2) {
            TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_glitch_trans_rt_ps30,&bm.fx_ps[3]));
            TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_rt01_g2t_ps30,&bm.fx_ps[4]));
            TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_rt01_g2_ps30,&bm.fx_ps[5]));
            TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_rt01_hex_ps30,&bm.fx_ps[6]));
        }
        TRY(pbr_upload_r99_ammo(dev));
        TRY(pbr_upload_shell_eject(dev));
        TRY(pbr_upload_r99_hcog_lens(dev));
        (void)r99_lens_ps;
        TRY(DEVICE(CreatePixelShader,(const DWORD*)optic_lens_ps30,&bm.lens_ps));
        if(bm.has_cro) {
            TRY(DEVICE(CreatePixelShader,(const DWORD*)r99_cro_lens_ps30,&bm.cro_lens_ps));
            TRY(DEVICE(CreateTexture,1,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&bm.threat.empty_tex,NULL));
            IDirect3DTexture9 *stage=NULL;
            TRY(DEVICE(CreateTexture,1,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,NULL));
            D3DLOCKED_RECT lock;
            if(SUCCEEDED(hr=IDirect3DTexture9_LockRect(stage,0,&lock,NULL,0))) {
                *(DWORD*)lock.pBits=0x00ff00ffu;
                hr=IDirect3DTexture9_UnlockRect(stage,0);
            }
            if(SUCCEEDED(hr)) hr=DEVICE(UpdateTexture,(IDirect3DBaseTexture9*)stage,(IDirect3DBaseTexture9*)bm.threat.empty_tex);
            RELEASE(IDirect3DTexture9,stage);
            if(FAILED(hr)) return hr;
        }
        bm.stats.world_ready=bm.compact ? bm.world_ps[0]!=NULL : SUCCEEDED(DEVICE(CreatePixelShader,(const DWORD*)r99_world_ps30,&bm.world_ps[0]));
        return DEVICE(CreateVertexDeclaration,decl,&bm.layout);
    }
    TRY(pbr_upload_ammo(dev));
    TRY(pbr_upload_shell_eject(dev));
    TRY(pbr_upload_flatline_optic_lens(dev));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)optic_lens_ps30,&bm.lens_ps));
    // The optional world programs must never prevent a viewmodel upload.
    bool compatible=bm.header.version==3 && bm.header.bone_count==22;
    for(unsigned k=0;compatible && k<22;k++)
        compatible=!strcmp(bm.bones[k].name,world_bones[k]);
    if(compatible) {
        const DWORD *base=(const DWORD*)(bm.compact?pbr_world_compact_ps30:pbr_world_ps30);
        const DWORD *alt=(const DWORD*)(bm.compact?pbr_world_variant_compact_ps30:pbr_world_variant_ps30);
        bm.stats.world_ready=SUCCEEDED(DEVICE(CreatePixelShader,base,&bm.world_ps[0])) &&
                             SUCCEEDED(DEVICE(CreatePixelShader,alt,&bm.world_ps[1]));
    }
    return DEVICE(CreateVertexDeclaration,decl,&bm.layout);
}

static HRESULT pbr_targets(IDirect3DDevice9 *dev,UINT w,UINT h)
{
    UINT scale=bm.stats.rt_scale;
    if(scale&&bm.stats.rt_w==w*scale&&bm.stats.rt_h==h*scale) return S_OK;
    pbr_drop_targets();
    HRESULT hr=E_FAIL;
    for(scale=(w<=1920&&h<=1080)?2:1;scale;scale--) {
        UINT x=w*scale,y=h*scale;
        hr=DEVICE(CreateTexture,x,y,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&bm.plate,NULL);
        if(SUCCEEDED(hr) && (!bm.plate || !bm.plate->lpVtbl->GetSurfaceLevel)) hr=E_FAIL;
        if(SUCCEEDED(hr)) hr=IDirect3DTexture9_GetSurfaceLevel(bm.plate,0,&bm.rt);
        if(SUCCEEDED(hr)) hr=DEVICE(CreateDepthStencilSurface,x,y,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&bm.ds,NULL);
        if(SUCCEEDED(hr) && (!bm.rt || !bm.ds)) hr=E_FAIL;
        if(SUCCEEDED(hr)) {
            bm.stats.rt_w=x;
            bm.stats.rt_h=y;
            bm.stats.rt_scale=scale;
            if(R99_PACK) {
                HRESULT optional=r99_history_create(dev,&bm.history,x,y);
                if(FAILED(optional)) {
                    r99_history_drop(&bm.history);
                    bm.history.status=optional;
                    OutputDebugStringA("R99: temporal glass unavailable; using current frame.\n");
                }
            }
            break;
        }
        pbr_drop_targets();
    }
    return hr;
}

typedef struct {
    IDirect3DSurface9 *rt,*ds;
    IDirect3DBaseTexture9 *cube;
    IDirect3DStateBlock9 *block;
    IDirect3DVertexBuffer9 *stream;
    UINT offset, stride;
    D3DVIEWPORT9 vp;
    DWORD srgb,cube_srgb;
    PBROverrideEnv env;
} PBRHost;

static float pbr_clamp(float v,float lo,float hi) { return v<lo?lo:v>hi?hi:v; }

// Native phong stores four five-register lights in VS c27..46.
// Pack enabled lights densely for both the skin VS and the PBR PS.
static void pbr_pack_lights(PBROverrideEnv *e,const BOOL enabled[4])
{
    for(unsigned k=0;k<4;k++) {
        float (*src)[4]=e->light_info+5*k;
        if(!enabled[k]||!pbr_finite(src,20)) continue;
        unsigned idx=e->lights++;
        float (*light)[4]=e->light_info+5*idx;
        if(idx!=k) memcpy(light,src,5*sizeof(*light));
        float *color=light[0],*dir=light[1],*pos=light[2];
        if(color[3]>.5f) {
            float dist2=0,pos2=0,len2=0;
            for(int j=0;j<3;j++) {
                float d=pos[j]-e->eye[j];
                dist2+=d*d;
                pos2+=pos[j]*pos[j];
                len2+=dir[j]*dir[j];
            }
            if((dist2<1e-4f||pos2<1e-4f)&&len2>0) {
                float scale=10000.f/sqrtf(len2);
                for(int j=0;j<3;j++) pos[j]=e->eye[j]-dir[j]*scale;
            }
        }
        for(int j=0;j<3;j++) {
            if(color[j]<0) color[j]=0;
            if(idx<3) {
                e->native[2*idx][j]=color[j];
                e->native[2*idx+1][j]=pos[j];
            } else {
                e->native[j][3]=color[j];
                e->native[j+3][3]=pos[j];
            }
        }
    }
    if(e->lights<4) memset(e->light_info+5*e->lights,0,(4-e->lights)*5*sizeof(*e->light_info));
}

static HRESULT pbr_capture(IDirect3DDevice9 *dev,PBRHost *h,const float *view,const float *proj,
                           const PBROverrideEnv *override,float db,bool world)
{
    HRESULT hr;
    D3DSURFACE_DESC desc;
    TRY(DEVICE(GetStreamSource,0,&h->stream,&h->offset,&h->stride));
    TRY(DEVICE(GetRenderTarget,0,&h->rt));
    TRY(DEVICE(GetDepthStencilSurface,&h->ds));
    TRY(DEVICE(GetViewport,&h->vp));
    if(!h->vp.Width||!h->vp.Height) return E_INVALIDARG;
    TRY(DEVICE(GetRenderState,D3DRS_SRGBWRITEENABLE,&h->srgb));
    // Material and VFX passes run serially under render_lock. Always capture
    // fresh state; release_default drops the shared block before device reset.
    if (!renderer.state_block)
        TRY(DEVICE(CreateStateBlock,D3DSBT_ALL,&renderer.state_block));
    h->block=renderer.state_block;
    IDirect3DStateBlock9_AddRef(h->block);
    TRY(IDirect3DStateBlock9_Capture(h->block));
    TRY(IDirect3DSurface9_GetDesc(h->rt,&desc));
    bm.stats.last_host_rt_fmt=desc.Format;
    bm.stats.last_host_srgb=h->srgb!=0;
    // World replacement skips the stock draw. c4..c9, c27 and sampler 8
    // still belong to an unrelated object, even when every value is finite.
    if(world) {
        PBROverrideEnv *e=&h->env;
        for(int i=0;i<16;i++)
            for(int j=0;j<4;j++) e->vp[i]+=proj[(i/4)*4+j]*view[j*4+i%4];
        for(int i=0;i<3;i++) {
            e->eye[i]=-(view[i]*view[3]+view[4+i]*view[7]+view[8+i]*view[11]);
            e->axes[i][i]=e->tint[i]=1.f;
        }
        if(!pbr_finite(e->vp,16)||!pbr_finite(e->eye,3)) return E_INVALIDARG;
        e->eye[3]=e->light_scale=1.f;
        // World-space sky/ground fill plus the material pack's own reflection probe.
        // Neutral diffuse fill after brightness scaling, independent of scene and skin.
        const float world_fill=.50f;
        static const float fill[6]={.17f,.17f,.17f,.17f,.29f,.09f};
        for(int i=0;i<6;i++)
            for(int j=0;j<3;j++) e->ambient[i][j]=fill[i]*db+world_fill;
        e->env_scale=.46f*db;
        // Classify the original room, not the supplemental model light.
        bm.stats.last_room_luma=.17666667f*db;
        bm.stats.last_num_lights=0;
        bm.stats.last_has_map_cube=false;
        bm.stats.last_light_scale=1.f;
        return S_OK;
    }
    TRY(DEVICE(GetTexture,8,&h->cube));
    if(h->cube&&IDirect3DBaseTexture9_GetType(h->cube)!=D3DRTYPE_CUBETEXTURE)
        RELEASE(IDirect3DBaseTexture9,h->cube);
    if(h->cube) TRY(DEVICE(GetSamplerState,8,D3DSAMP_SRGBTEXTURE,&h->cube_srgb));
    bm.stats.last_has_map_cube=h->cube!=NULL;
    PBROverrideEnv *e=&h->env;
    if(override) {
        *e=*override;
        if(e->lights>4) return E_INVALIDARG;
    } else {
        BOOL enabled[4];
        float scale[4];
        TRY(DEVICE(GetVertexShaderConstantF,8,e->vp,4));
        if(!valid_gpu_vp(e->vp)) {
            for(int i=0;i<16;i++) {
                e->vp[i]=0;
                for(int j=0;j<4;j++) e->vp[i]+=proj[(i/4)*4+j]*view[j*4+i%4];
            }
            if(!pbr_finite(e->vp,16)) return E_INVALIDARG;
        }
        TRY(DEVICE(GetVertexShaderConstantF,27,e->light_info[0],20));
        TRY(DEVICE(GetVertexShaderConstantB,0,enabled,4));
        TRY(DEVICE(GetPixelShaderConstantF,11,e->eye,1));
        if(!pbr_finite(e->eye,3)) TRY(DEVICE(GetVertexShaderConstantF,2,e->eye,1));
        if(!pbr_finite(e->eye,3)) {
            for(int i=0;i<3;i++) e->eye[i]=-(view[i]*view[3]+view[4+i]*view[7]+view[8+i]*view[11]);
            if(!pbr_finite(e->eye,3)) return E_INVALIDARG;
        }
        e->eye[3]=1;
        TRY(DEVICE(GetPixelShaderConstantF,4,e->ambient[0],6));
        TRY(DEVICE(GetPixelShaderConstantF,30,scale,1));
        e->light_scale=isfinite(scale[0])&&scale[0]>1e-4f&&scale[0]<64?scale[0]:1;
        pbr_pack_lights(e,enabled);
        bool lit=false;
        for(int i=0;i<6;i++) {
            e->ambient[i][3]=0;
            for(int j=0;j<3;j++) {
                float a=e->ambient[i][j]*e->light_scale;
                e->ambient[i][j]=isfinite(a)&&a>0?a:0;
                lit|=e->ambient[i][j]>0;
            }
        }
        if(!lit) for(int i=0;i<6;i++) {
            const float dark[]={.015f,.016f,.020f};
            for(int j=0;j<3;j++) e->ambient[i][j]=dark[j]*db;
        }
    }
    float avg[3]={0};
    for(int i=0;i<6;i++) for(int j=0;j<3;j++) avg[j]+=e->ambient[i][j]/6;
    float luma=avg[0]*.2126f+avg[1]*.7152f+avg[2]*.0722f;
    if(!override) {
        float ratio=pbr_clamp(luma/.33f,0,4);
        float darkness=pbr_clamp((.26f-luma)/.26f,0,1);
        if(db!=1 && darkness>0) {
            for(int i=0;i<6;i++) for(int j=0;j<3;j++) {
                if(db>1) e->ambient[i][j]+=(db-1)*darkness*.055f;
                else e->ambient[i][j]*=1-(1-db)*darkness*.65f;
            }
        }
        float base_env=pbr_clamp(.72f*(.45f*ratio+.55f*sqrtf(ratio)),.22f*db,.88f);
        e->env_scale=pbr_clamp(base_env*(1+(db-1)*darkness*.55f),0,.95f);
        for(int j=0;j<3;j++) {
            e->axes[j][j]=1;
            e->tint[j]=pbr_clamp(.6f+.4f*avg[j]/(luma>.03f?luma:.03f),.65f,1.35f);
        }
        e->tint[3]=h->cube?.22f*pbr_clamp(luma*2.5f,0,1):0;
    }
    bm.stats.last_num_lights=e->lights;
    bm.stats.last_light_scale=e->light_scale;
    bm.stats.last_room_luma=luma;
    return S_OK;
}

static HRESULT pbr_sampler(IDirect3DDevice9 *dev,UINT i,IDirect3DBaseTexture9 *tex,DWORD srgb,bool resolve)
{
    HRESULT hr;
    DWORD mode=(i>=9||resolve)?D3DTADDRESS_CLAMP:D3DTADDRESS_WRAP;
    TRY(DEVICE(SetTexture,i,tex));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_ADDRESSU,mode));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_ADDRESSV,mode));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_MINFILTER,D3DTEXF_LINEAR));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_MAXMIPLEVEL,0));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_MIPMAPLODBIAS,0));
    TRY(DEVICE(SetSamplerState,i,D3DSAMP_MIPFILTER,resolve?D3DTEXF_NONE:D3DTEXF_LINEAR));
    return DEVICE(SetSamplerState,i,D3DSAMP_SRGBTEXTURE,srgb);
}

static void pbr_transform(float dst[2][4],const KMATTransform *t)
{
    // No new CRT imports: reduce to [-pi,pi] and evaluate the paired series once per material.
    double a=remainderf(t->angle,6.28318530718f),c=1,s=a,x=1,y=a;
    for(int n=2;n<=20;n+=2) {
        x*=-a*a/(n*(n-1));
        y*=-a*a/(n*(n+1));
        c+=x; s+=y;
    }
    dst[0][0]=(float)c; dst[0][1]=(float)s;
    memcpy(dst[0]+2,t->scale,8);
    memcpy(dst[1],t->center,8);
    memcpy(dst[1]+2,t->speed,8);
}

// Only for the material pass. In resolve c2 holds the viewport.
static HRESULT pbr_bind_surface(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,
                                const PBROverrideEnv *e,const PBRSurface *m,UINT skin,bool live)
{
    HRESULT hr;
    float room=bm.stats.last_room_luma;
    float indoor=pbr_clamp((room-.025f)/.075f,0,1)*pbr_clamp((.32f-room)/.14f,0,1);
    float lift=live && s->skin_variant<bm.stats.skin_count ?
        m->lift*(1.f-.45f*pbr_clamp(room/.55f,0,1)) : 0.f;
    float appearance[4]={s->metal_scale*m->metal,s->gloss_scale*m->gloss,m->masked_lod_cut,m->gold_env_gain};
    float env[4]={e->env_scale,m->probe_bias,128,(float)skin};
    float count[4]={(float)e->lights,e->light_scale,live?m->indoor_trim*indoor:0.f,lift};
    TRY(DEVICE(SetPixelShaderConstantF,2,appearance,1));
    TRY(DEVICE(SetPixelShaderConstantF,18,env,1));
    TRY(DEVICE(SetPixelShaderConstantF,28,count,1));
    return S_OK;
}

// A cursor is local to consecutive FX draws with no intervening stream or
// index changes. Each instance still submits its own constants and triangles.
static HRESULT r99_draw_part(IDirect3DDevice9 *dev,unsigned index,const PBRMesh **cursor)
{
    HRESULT hr;
    const PBRMesh *m=&bm.parts[index];
    if(!cursor || *cursor!=m) {
        TRY(DEVICE(SetStreamSource,0,m->vb,0,sizeof(KMATVertex)));
        TRY(DEVICE(SetIndices,m->ib));
        if(cursor) *cursor=m;
    }
    return DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,m->vertices,0,m->indices/3);
}

static HRESULT r99_draw_mesh(IDirect3DDevice9 *dev,unsigned index)
{
    return r99_draw_part(dev,index,NULL);
}

static unsigned r99_skin(const PBRFrameSnapshot *s)
{
    return s->skin_variant==1 && bm.stats.skin_count>=2 ? 1u : 0u;
}

static HRESULT r99_bind_body(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const PBROverrideEnv *e,bool live,
                             const R99FxFrame *fx,const float base[3][4],bool body_pass)
{
    HRESULT hr;
    unsigned skin=r99_skin(s);
    // T8 and T9 are shared. T7 is also the RT cutout/transparent color.
    static const UINT slots[2][7]={{0,1,2,3,4,6,7},{23,24,25,26,27,28,7}};
    for(UINT i=0;i<7;i++)
        TRY(pbr_sampler(dev,i,bm.textures[slots[skin][i]],i==0||i==3||i==4||i==5,false));
    const bool party_body=body_pass && s->skin_variant==0;
    const PBRSurface body={.map_mip=1,.lift=body_pass ? (skin==1 ? .30f : .50f) : .25f,
                           .metal=party_body ? 1.30f : 1.f,.gloss=party_body ? 1.10f : 1.f};
    float vb=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    float light[2][4]={0};
    if(fx && fx->dlight.radius>0 && fx->dlight.col[0]+fx->dlight.col[1]+fx->dlight.col[2]>0) {
        const R99FxDlight *dl=&fx->dlight;
        for(unsigned j=0;j<3;j++) {
            light[0][j]=base[j][3]+base[j][0]*dl->pos[0]+base[j][1]*dl->pos[1]+base[j][2]*dl->pos[2];
            light[1][j]=dl->col[j]*3.5f*vb;
        }
        light[0][3]=1.f/(dl->radius*dl->radius);
        light[1][3]=1.f;
    }
    TRY(DEVICE(SetPixelShaderConstantF,29,light[0],2));
    float em = (s->world ? s->main_tint_scale*.22f :
                skin ? r99_vm_body_emission(s->main_tint_scale) : r99_vm_body_layer(s->main_tint_scale))*vb;
    float t=s->time_sec;
    float ps[3][4]={{em,em,em,1.f},{0,0,t,0},{0}};
    // RT01 publishes discrete stage scalars 0/1.5/4/10, before user brightness.
    // Only the primary world body: signed flow cancels the white pedestal
    // under the animated ILM mask. The shader clamps surface+glow before film.
    // Keep WPN particles, optic constants and the VM on their native paths.
    if(body_pass && s->world && skin==1 && s->main_tint_scale==10.f) {
        ps[0][0]=-1.6f*em;
        ps[0][1]=-1.4f*em;
        ps[0][2]=4.f*em;
    }
    TRY(pbr_sampler(dev,7,bm.textures[5],0,false));
    static const float tf[6][4]={{1,0,1,1},{0},{1,0,1,1},{0},{1,1,1,1},{1,1,1,1}};
    TRY(pbr_bind_surface(dev,s,e,&body,0,live));
    TRY(DEVICE(SetPixelShaderConstantF,3,ps[0],3));
    TRY(DEVICE(SetPixelShaderConstantF,12,tf[0],6));
    return S_OK;
}

static HRESULT r99_parts(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,bool resolve,
                         const PBROverrideEnv *e,bool live,const VfxFrameSnapshot *snap)
{
    HRESULT hr;
    TRY(DEVICE(SetVertexShader,bm.vs[resolve]));
    TRY(DEVICE(SetPixelShader,s->world?bm.world_ps[0]:bm.ps[resolve]));
    if(!resolve) {
        const float no_displacement[4]={0};
        TRY(DEVICE(SetVertexShaderConstantF,12,no_displacement,1));
        TRY(r99_bind_body(dev,s,e,live,snap?&snap->r99_fx:NULL,snap?snap->sim.base_pose.mat:NULL,true));
    }
    TRY(r99_draw_mesh(dev,s->world?5:0));
    if(!s->world) TRY(r99_draw_mesh(dev,1));
    if(!s->optic) return r99_draw_mesh(dev,s->world?6:2);
    if(s->optic==2 && bm.has_cro) {
        if(!resolve) {
            for(UINT i=0;i<4;i++) TRY(DEVICE(SetTexture,i,bm.textures[37+i]));
            TRY(DEVICE(SetTexture,4,bm.textures[13]));
            TRY(pbr_bind_surface(dev,s,e,&pbr_optic,0,live));
            float ps[3][4]={{0,0,0,pbr_optic.map_mip},{0,0,0,1},{0}};
            TRY(DEVICE(SetPixelShaderConstantF,3,ps[0],3));
        }
        return r99_draw_mesh(dev,s->world?29:27);
    }
    if(!resolve) {
        for(UINT i=0;i<5;i++) TRY(DEVICE(SetTexture,i,bm.textures[9+i]));
        TRY(pbr_bind_surface(dev,s,e,&pbr_optic,0,live));
        float glow=pbr_optic.emission*brightness_scale(s->has_brightness,s->vfx_bright_scale);
        float ps[3][4]={{glow,glow,glow,pbr_optic.map_mip},{0,0,0,1},{0}};
        TRY(DEVICE(SetPixelShaderConstantF,3,ps[0],3));
    }
    TRY(r99_draw_mesh(dev,s->world?7:3));
    // VM retains the native translucent pass. World draws replace the host draw.
    if(!s->world) return S_OK;
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
    TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
    TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(pbr_sampler(dev,0,bm.textures[14],1,false));
    TRY(DEVICE(SetPixelShader,bm.lens_ps));
    static const float mode1x[4]={0,0,0,0};
    TRY(DEVICE(SetPixelShaderConstantF,0,mode1x,1));
    return r99_draw_mesh(dev,8);
}

static HRESULT pbr_parts(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,bool resolve,bool depth,
                         const PBROverrideEnv *e,bool live,const VfxFrameSnapshot *snap)
{
    HRESULT hr;
    if(R99_PACK) return r99_parts(dev,s,resolve,e,live,snap);
    TRY(DEVICE(SetVertexShader,depth?flsoft.vs:bm.vs[resolve]));
    UINT skin=s->skin_variant<bm.stats.skin_count?s->skin_variant:0;
    // All four Flatline main and piston materials default to rate zero: E * exp(-rate * ln E) = E.
    // Only c3.rgb feeds both glow paths; leave surface lighting and resolve alone.
    const float exposure=live && !s->world && s->skin_variant<bm.stats.skin_count &&
        isfinite(s->vm_camera_scale) && s->vm_camera_scale>0.f ? s->vm_camera_scale : 1.f;
    const PBRSurface *surface=&pbr_surfaces[skin];
    if(!resolve) TRY(pbr_bind_surface(dev,s,e,surface,skin,live));
    TRY(DEVICE(SetPixelShader,depth ? flsoft.body[skin!=0] : s->world ? bm.world_ps[skin!=0] : (skin&&!resolve?bm.variant_ps:bm.ps[resolve])));
    if(skin&&!resolve) TRY(pbr_sampler(dev,11,bm.textures[PBR_RAMP],1,false));
    UINT bound=0, bound_direction=0;
    for(UINT i=0;i<(s->draw_iron_sight?5u:3u);i++) {
        PBRMesh *m=&bm.parts[skin&&i?4+i:i];
        if(!resolve) {
            const KMATMaterial *a=skin?&bm.variants[skin-1][m->material]:&bm.header.material[m->material];
            bool edge=!m->material||skin==3;
            if(skin) {
                // rt01 piston references the main texture set, not the rt01 body.
                UINT set=skin==1&&m->material?2:skin;
                if(set!=bound) {
                    UINT base=14+5*(set-1);
                    for(UINT j=0;j<5;j++) TRY(DEVICE(SetTexture,j,bm.textures[base+j]));
                    bound=set;
                }
                UINT direction=(set==1||(skin==3&&m->material))?30:29;
                if(direction!=bound_direction) {
                    if(!bound_direction) TRY(pbr_sampler(dev,7,bm.textures[direction],0,false));
                    else TRY(DEVICE(SetTexture,7,bm.textures[direction]));
                    bound_direction=direction;
                }
            }
            float ps[3][4]={{0,0,0,surface->map_mip},{a->distortion[0],a->distortion[1],s->time_sec,skin==2&&m->material},{0,0,0,edge}};
            float tf[6][4]={{0}};
            float vb=brightness_scale(s->has_brightness,s->vfx_bright_scale);
            for(int j=0;j<3;j++) ps[0][j]=a->emission[j]*surface->emission*(edge?s->main_tint_scale*vb:1)*exposure;
            memcpy(ps[2],a->fade,12);
            pbr_transform(tf,&a->flow);
            pbr_transform(tf+2,&a->warp);
            for(int j=0;j<3;j++) tf[4][j]=s->instance_rgb[j]*vb;
            memcpy(tf[5],a->albedo,12);
            tf[4][3]=tf[5][3]=1;
            if(!skin) TRY(DEVICE(SetTexture,4,bm.textures[4+m->material]));
            TRY(DEVICE(SetPixelShaderConstantF,3,ps[0],3));
            TRY(DEVICE(SetPixelShaderConstantF,12,tf[0],6));
        }
        TRY(DEVICE(SetStreamSource,0,m->vb,0,sizeof(KMATVertex)));
        TRY(DEVICE(SetIndices,m->ib));
        TRY(DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,m->vertices,0,m->indices/3));
    }
    // Reuse the PBR material and resolve programs. The native additive reticle
    // remains a separate mesh and must never write opaque pixels into the plate.
    if(!s->draw_iron_sight && s->optic>=1 && s->optic<=2 && bm.header.version>=3) {
        PBRMesh *frame=&bm.parts[8+s->optic];
        if(!resolve) {
            TRY(DEVICE(SetPixelShader,depth?flsoft.body[0]:bm.ps[0]));
            for(UINT j=0;j<5;j++)
                TRY(DEVICE(SetTexture,j,bm.textures[PBR_OPTICS+5*(s->optic-1)+j]));
            TRY(pbr_bind_surface(dev,s,e,&pbr_optic,0,live));
            TRY(DEVICE(SetTexture,5,bm.textures[PBR_WHITE]));
            float glow=pbr_optic.emission*brightness_scale(s->has_brightness,s->vfx_bright_scale);
            float ps[3][4]={{glow,glow,glow,pbr_optic.map_mip},{0},{0}};
            float tf[6][4]={{1,0,1,1},{0},{1,0,1,1},{0},{1,1,1,1},{1,1,1,1}};
            TRY(DEVICE(SetPixelShaderConstantF,3,ps[0],3));
            TRY(DEVICE(SetPixelShaderConstantF,12,tf[0],6));
        }
        TRY(DEVICE(SetStreamSource,0,frame->vb,0,sizeof(KMATVertex)));
        TRY(DEVICE(SetIndices,frame->ib));
        TRY(DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,frame->vertices,0,frame->indices/3));
    }
    return S_OK;
}

// Bone zero and VP are still bound at c16 and c8 from the material pass.
// Each pair is left (+X), right (-X); shared seams use identical positions.
static DWORD pbr_bits(float f) { DWORD v; memcpy(&v,&f,4); return v; }

static HRESULT pbr_draw_r99_ammo(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const PBROverrideEnv *e)
{
    if(!R99_PACK || s->world || !s->has_ammo || !s->draw_iron_sight || s->optic) return S_OK;
    PBRAmmoDisplay a=r99_ammo_display(s);
    float vb=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    float vb_norm=pbr_clamp(vb/1.2f,.5f,1.5f);
    float state[4]={(float)a.clip,(float)a.lights,(float)a.tier,vb_norm};
    HRESULT hr;
    TRY(DEVICE(SetVertexDeclaration,bm.ammo_layout));
    TRY(DEVICE(SetVertexShader,bm.ammo_vs));
    TRY(DEVICE(SetPixelShader,bm.ammo_ps));
    TRY(DEVICE(SetPixelShaderConstantF,0,state,1));
    TRY(pbr_sampler(dev,0,(IDirect3DBaseTexture9*)bm.ammo,0,true));
    TRY(DEVICE(SetVertexShaderConstantF,8,e->vp,4));
    TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[0][0],3));
    TRY(DEVICE(SetRenderState,D3DRS_ZENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_ZFUNC,D3DCMP_LESSEQUAL));
    TRY(DEVICE(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
    TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
    TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
    TRY(DEVICE(SetStreamSource,0,bm.ammo_vb,0,6*sizeof(float)));
    TRY(DEVICE(SetIndices,bm.ammo_ib));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,pbr_bits(-.00025f)));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,pbr_bits(-2.0f)));
    hr=DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,R99_AMMO_VERTS,0,R99_AMMO_TRIS);
    HRESULT bias=DEVICE(SetRenderState,D3DRS_DEPTHBIAS,0);
    HRESULT slope=DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0);
    HRESULT blend=DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE);
    HRESULT layout=DEVICE(SetVertexDeclaration,bm.layout);
    return FAILED(hr)?hr:FAILED(bias)?bias:FAILED(slope)?slope:FAILED(blend)?blend:layout;
}

static HRESULT pbr_draw_ammo(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,UINT triangles)
{
    PBRAmmoDisplay a=pbr_ammo_display(s);
    float vb=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    float intensity=.55f+.45f*pbr_clamp(vb,.5f,1.5f);
    if(!a.clip) {
        // Real time, independent of the animated material flow speed.
        float t=(unsigned)(GetTickCount64()%600)/300.f;
        if(t>1) t=2-t;
        intensity*=.22f+.78f*t*t*(3-2*t);
    }
    float state[4]={(float)a.clip,(float)a.lights,(float)a.tier,intensity};
    HRESULT hr;
    TRY(DEVICE(SetVertexDeclaration,bm.ammo_layout));
    TRY(DEVICE(SetVertexShader,bm.ammo_vs));
    TRY(DEVICE(SetPixelShader,bm.ammo_ps));
    TRY(DEVICE(SetPixelShaderConstantF,0,state,1));
    TRY(pbr_sampler(dev,0,(IDirect3DBaseTexture9*)bm.ammo,0,true));
    // Z test, LESSEQUAL and two-sided rasterization inherited from Pass 1.
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
    TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
    TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
    TRY(DEVICE(SetStreamSource,0,bm.ammo_vb,0,6*sizeof(float)));
    TRY(DEVICE(SetIndices,bm.ammo_ib));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,pbr_bits(-.00025f)));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,pbr_bits(-2.0f)));
    TRY(DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,16,0,triangles));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE));
    return DEVICE(SetVertexDeclaration,bm.layout);
}



static HRESULT pbr_draw_shell_eject(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const PBROverrideEnv *e,UINT triangles)
{
    if(!s->shell_count || s->world) return S_OK;
    if(s->shell_count>SHELL_EJECT_MAX) return E_INVALIDARG;
    HRESULT hr;
    TRY(DEVICE(SetRenderState,D3DRS_ZENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_ZFUNC,D3DCMP_LESSEQUAL));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    for(UINT i=0;i<3;i++)
        TRY(pbr_sampler(dev,i,(IDirect3DBaseTexture9*)bm.shell_eject_tex[i],i!=2,false));
    const UINT vertices=R99_PACK?sizeof(r99_shell_eject_vertices)/sizeof(r99_shell_eject_vertices[0]):
                                  sizeof(shell_eject_vertices)/sizeof(shell_eject_vertices[0]);
    if(R99_PACK) {
        // Shell VS uses the original c96/c116 layout, not the extended R-99 bone palette.
        const float enabled[4]={e->lights>0,e->lights>1,e->lights>2,e->lights>3};
        TRY(DEVICE(SetVertexShaderConstantF,8,e->vp,4));
        TRY(DEVICE(SetVertexShaderConstantF,96,e->light_info[0],20));
        TRY(DEVICE(SetVertexShaderConstantF,116,enabled,1));
        TRY(DEVICE(SetPixelShaderConstantF,6,e->ambient[0],6));
        TRY(DEVICE(SetPixelShaderConstantF,32,e->native[0],6));
        TRY(DEVICE(SetRenderState,D3DRS_STENCILENABLE,FALSE));
    }
    TRY(DEVICE(SetVertexDeclaration,bm.shell_eject_layout));
    TRY(DEVICE(SetVertexShader,bm.shell_eject_vs));
    TRY(DEVICE(SetPixelShader,bm.shell_eject_ps));
    TRY(DEVICE(SetStreamSource,0,bm.shell_eject_vb,0,sizeof(shell_eject_vertices[0])));
    TRY(DEVICE(SetIndices,bm.shell_eject_ib));
    TRY(DEVICE(SetVertexShaderConstantF,20,e->eye,1));
    TRY(DEVICE(SetPixelShaderConstantF,1,e->tint,1));
    for(unsigned i=0;i<s->shell_count;i++) {
        const ShellEjectInstance *b=&s->shells[i];
        float params[4]={e->env_scale,b->age_norm,(float)e->lights,e->light_scale};
        TRY(DEVICE(SetPixelShaderConstantF,2,params,1));
        TRY(DEVICE(SetVertexShaderConstantF,16,b->mat[0],3));
        TRY(DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,vertices,
                   0,triangles));
    }
    return S_OK;
}

static HRESULT pbr_base_states(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    static const DWORD states[][2]={
        {D3DRS_ZENABLE,TRUE},{D3DRS_ZWRITEENABLE,TRUE},{D3DRS_ZFUNC,D3DCMP_LESSEQUAL},
        {D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_ALPHABLENDENABLE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE},
        {D3DRS_FOGENABLE,FALSE},{D3DRS_STENCILENABLE,FALSE},{D3DRS_SCISSORTESTENABLE,FALSE},
        {D3DRS_COLORWRITEENABLE,15},{D3DRS_SRGBWRITEENABLE,FALSE},{D3DRS_DEPTHBIAS,0},
        {D3DRS_SLOPESCALEDEPTHBIAS,0},{D3DRS_CLIPPLANEENABLE,0},{D3DRS_FILLMODE,D3DFILL_SOLID},
        {D3DRS_MULTISAMPLEMASK,0xffffffff}
    };
    for(UINT i=0;i<sizeof(states)/sizeof(*states);i++) TRY(DEVICE(SetRenderState,states[i][0],states[i][1]));
    return S_OK;
}

static HRESULT pbr_warm_target(IDirect3DDevice9 *dev,IDirect3DSurface9 *rt,IDirect3DSurface9 *ds)
{
    HRESULT hr;
    const D3DVIEWPORT9 pixel={0,0,1,1,0,1};
    TRY(DEVICE(SetDepthStencilSurface,NULL));
    TRY(DEVICE(SetRenderTarget,0,rt));
    TRY(DEVICE(SetDepthStencilSurface,ds));
    return DEVICE(SetViewport,&pixel);
}

static HRESULT pbr_warm_mesh(IDirect3DDevice9 *dev,bool resolve,IDirect3DPixelShader9 *ps)
{
    HRESULT hr;
    const PBRMesh *mesh=&bm.parts[0];
    TRY(DEVICE(SetVertexDeclaration,bm.layout));
    TRY(DEVICE(SetVertexShader,bm.vs[resolve]));
    TRY(DEVICE(SetPixelShader,ps));
    TRY(DEVICE(SetStreamSource,0,mesh->vb,0,sizeof(KMATVertex)));
    TRY(DEVICE(SetIndices,mesh->ib));
    return DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,mesh->vertices,0,1);
}

static HRESULT pbr_warm_draws(IDirect3DDevice9 *dev,PBRHost *scratch,D3DFORMAT format,IDirect3DTexture9 **tex)
{
    HRESULT hr;
    static const float constants[117][4]={
        [0]={1},[1]={0,1},[2]={0,0,1},[3]={0,0,0,1},
        [8]={1},[9]={0,1},[10]={0,0,1},[11]={0,0,0,1},
        [16]={1},[17]={0,1},[18]={0,0,1}
    };
    const PBRFrameSnapshot frame={.ammo_clip=1,.shell_count=1,.shells={{.mat={{1},{0,1},{0,0,1}}}}};
    TRY(pbr_warm_target(dev,bm.rt,bm.ds));
    TRY(pbr_base_states(dev));
    TRY(DEVICE(SetStreamSourceFreq,0,1));
    TRY(DEVICE(SetVertexShaderConstantF,0,constants[0],117));
    TRY(DEVICE(SetPixelShaderConstantF,0,constants[0],38));
    for(UINT i=0;i<7;i++) TRY(pbr_sampler(dev,i,bm.textures[i+(i>=5)],i==0||i==3||i==4||i==5,false));
    TRY(pbr_sampler(dev,9,bm.textures[8],0,false));
    TRY(pbr_sampler(dev,10,bm.textures[8],0,false));
    TRY(pbr_warm_mesh(dev,false,bm.ps[0]));
    if(bm.variant_ps) {
        TRY(pbr_sampler(dev,7,bm.textures[29],0,false));
        TRY(pbr_sampler(dev,11,bm.textures[PBR_RAMP],1,false));
        TRY(pbr_warm_mesh(dev,false,bm.variant_ps));
    }
    TRY(pbr_draw_ammo(dev,&frame,1));

    hr=DEVICE(CreateTexture,16,16,1,D3DUSAGE_RENDERTARGET,format,D3DPOOL_DEFAULT,tex,NULL);
    if(FAILED(hr)) {
        RELEASE(IDirect3DTexture9,*tex);
        TRY(DEVICE(CreateTexture,16,16,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,tex,NULL));
    }
    if(!*tex || !(*tex)->lpVtbl->GetSurfaceLevel) return E_FAIL;
    TRY(IDirect3DTexture9_GetSurfaceLevel(*tex,0,&scratch->rt));
    TRY(DEVICE(CreateDepthStencilSurface,16,16,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&scratch->ds,NULL));
    if(!scratch->rt || !scratch->ds) return E_FAIL;
    TRY(pbr_warm_target(dev,scratch->rt,scratch->ds));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,pbr_bits(-.00003f)));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,pbr_bits(-.5f)));
    TRY(pbr_sampler(dev,0,(IDirect3DBaseTexture9*)bm.plate,0,true));
    TRY(pbr_warm_mesh(dev,true,bm.ps[1]));
    TRY(pbr_draw_shell_eject(dev,&frame,&scratch->env,1));
    if(bm.stats.world_ready) {
        for(UINT i=0;i<3;i++) TRY(pbr_sampler(dev,i,bm.textures[i],i==0,false));
        for(UINT i=0;i<2;i++) TRY(pbr_warm_mesh(dev,false,bm.world_ps[i]));
    }

    void *mapped=NULL;
    TRY(IDirect3DVertexBuffer9_Lock(renderer.dynamic_vb,0,3*sizeof(VfxVertex),&mapped,D3DLOCK_DISCARD));
    if(mapped) memset(mapped,0,3*sizeof(VfxVertex));
    TRY(IDirect3DVertexBuffer9_Unlock(renderer.dynamic_vb));
    if(!mapped) return E_FAIL;
    TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_ONE));
    TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_ONE));
    TRY(DEVICE(SetVertexDeclaration,renderer.decl));
    TRY(DEVICE(SetVertexShader,renderer.vs));
    TRY(DEVICE(SetStreamSource,0,renderer.dynamic_vb,0,sizeof(VfxVertex)));
    for(UINT i=0;i<2;i++) TRY(pbr_sampler(dev,i,(IDirect3DBaseTexture9*)renderer.textures[i].texture,0,false));
    for(UINT i=0;i<PS_COUNT;i++) {
        TRY(DEVICE(SetPixelShader,renderer.ps[i]));
        TRY(DEVICE(DrawPrimitive,D3DPT_TRIANGLELIST,0,1));
    }
    return S_OK;
}

// Only run on creation/reset. Never return early while holding host or scratch surfaces.
static bool pbr_warmup_pipelines(IDirect3DDevice9 *dev)
{
    const IDirect3DDevice9Vtbl *v=dev?dev->lpVtbl:NULL;
    if(!v || !v->GetBackBuffer) return false;
    IDirect3DSurface9 *back=NULL;
    D3DSURFACE_DESC desc;
    HRESULT hr=DEVICE(GetBackBuffer,0,0,D3DBACKBUFFER_TYPE_MONO,&back);
    if(!back) return false;
    if(SUCCEEDED(hr)) hr=back->lpVtbl->GetDesc?IDirect3DSurface9_GetDesc(back,&desc):E_FAIL;
    RELEASE(IDirect3DSurface9,back);
    if(FAILED(hr) || !desc.Width || !desc.Height || !v->CreateTexture || !v->CreateDepthStencilSurface ||
       FAILED(pbr_targets(dev,desc.Width,desc.Height))) return false;

    IDirect3DStateBlock9 *block=renderer.state_block;
    IDirect3DVertexBuffer9 *vb=renderer.dynamic_vb;
    if(!bm.rt || !bm.ds || !bm.layout || !block || !block->lpVtbl->Capture || !block->lpVtbl->Apply ||
       !vb || !vb->lpVtbl->Lock || !vb->lpVtbl->Unlock || !v->BeginScene || !v->EndScene ||
       !v->GetRenderTarget || !v->GetDepthStencilSurface || !v->GetViewport || !v->SetRenderTarget ||
       !v->SetDepthStencilSurface || !v->SetViewport || !v->SetRenderState || !v->SetSamplerState ||
       !v->GetStreamSource || !v->GetRenderState || !v->SetTexture || !v->SetStreamSource || !v->SetStreamSourceFreq || !v->SetIndices ||
       !v->SetVertexDeclaration || !v->SetVertexShader || !v->SetPixelShader ||
       !v->SetVertexShaderConstantF || !v->SetPixelShaderConstantF ||
       !v->DrawIndexedPrimitive || !v->DrawPrimitive) return false;

    PBRHost host={0},scratch={0};
    IDirect3DTexture9 *tex=NULL;
    bool ok=false;
    if(FAILED(DEVICE(GetRenderTarget,0,&host.rt)) || !host.rt) goto done;
    hr=DEVICE(GetDepthStencilSurface,&host.ds);
    // A windowed device without automatic depth has no current DS.
    if(FAILED(hr) && hr!=D3DERR_NOTFOUND) goto done;
    if(FAILED(DEVICE(GetStreamSource,0,&host.stream,&host.offset,&host.stride)) ||
       FAILED(DEVICE(GetRenderState,D3DRS_SRGBWRITEENABLE,&host.srgb)) ||
       FAILED(DEVICE(GetViewport,&host.vp)) || FAILED(IDirect3DStateBlock9_Capture(block)) ||
       FAILED(IDirect3DDevice9_BeginScene(dev))) goto done;
    ok=SUCCEEDED(pbr_warm_draws(dev,&scratch,desc.Format,&tex));
    if(FAILED(IDirect3DDevice9_EndScene(dev))) ok=false;
    if(FAILED(DEVICE(SetDepthStencilSurface,NULL))) ok=false;
    if(FAILED(DEVICE(SetRenderTarget,0,host.rt))) ok=false;
    if(FAILED(DEVICE(SetDepthStencilSurface,host.ds))) ok=false;
    if(FAILED(DEVICE(SetViewport,&host.vp))) ok=false;
    if(FAILED(IDirect3DStateBlock9_Apply(block))) ok=false;
    // Mirror pbr_d3d9_render_override: NULL streams do not restore stride on D3D9.
    if(!host.stream && FAILED(DEVICE(SetStreamSource,0,bm.parts[0].vb,host.offset,host.stride))) ok=false;
    if(FAILED(DEVICE(SetStreamSource,0,host.stream,host.offset,host.stride))) ok=false;
    if(FAILED(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,host.srgb))) ok=false;
done:
    RELEASE(IDirect3DSurface9,scratch.rt);
    RELEASE(IDirect3DTexture9,tex);
    RELEASE(IDirect3DSurface9,scratch.ds);
    RELEASE(IDirect3DVertexBuffer9,host.stream);
    RELEASE(IDirect3DSurface9,host.rt);
    RELEASE(IDirect3DSurface9,host.ds);
    return ok;
}

// The original draw has already populated the host depth surface. All four
// layers share the PBR capture/restore boundary, including on failed draws.
static HRESULT r99_sprites(IDirect3DDevice9 *dev,const R99FxSpriteBatch *batch,
                           const float base[3][4],const float vp[16],const float eye[3],float bright,bool viewmodel)
{
    if(!batch->count) return S_OK;
    HRESULT hr;
    // Do not inherit the preceding model pass: VM transparencies now precede resolve.
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(ensure_particle_stream(dev));
    TRY(DEVICE(SetVertexDeclaration,renderer.decl));
    TRY(DEVICE(SetVertexShader,renderer.vs));
    TRY(DEVICE(SetVertexShaderConstantF,0,vp,4));
    TRY(DEVICE(SetPixelShader,bm.fx_ps[2]));
    TRY(DEVICE(SetStreamSource,0,renderer.dynamic_vb,0,sizeof(VfxVertex)));
    float axes[2][3];
    for(unsigned k=0;k<2;k++) {
        const float *v=vp+4*k;
        float inv=1.f/sqrtf(fmaxf(1e-12f,v[0]*v[0]+v[1]*v[1]+v[2]*v[2]));
        for(unsigned j=0;j<3;j++) axes[k][j]=v[j]*inv;
    }
    static const unsigned slots[]={21,20,19,22};
    static const unsigned corners[]={0,1,2,2,1,3};
    unsigned counts[4]={0};
    VfxVertex *vertices;
    TRY(IDirect3DVertexBuffer9_Lock(renderer.dynamic_vb,0,6*batch->count*sizeof(*vertices),
                                   (void**)&vertices,D3DLOCK_DISCARD));
    for(unsigned k=0;k<4;k++) for(unsigned i=0;i<batch->count;i++) {
        const R99FxSprite *p=&batch->items[i];
        if(p->type!=k) continue;
        float center[3];
        for(unsigned j=0;j<3;j++)
            center[j]=base[j][3]+base[j][0]*p->pos[0]+base[j][1]*p->pos[1]+base[j][2]*p->pos[2];
        float side[3],along[3];
        bool trail=k==R99_LINE || k==R99_GLOW;
        if(trail) {
            // OP 143: snapshot already applies the renderer-specific direction.
            float dir[3],mid[3],len2=0;
            for(unsigned j=0;j<3;j++) {
                dir[j]=base[j][0]*p->trail_dir[0]+base[j][1]*p->trail_dir[1]+base[j][2]*p->trail_dir[2];
                len2+=dir[j]*dir[j];
            }
            float inv=1.f/sqrtf(fmaxf(len2,1e-12f));
            for(unsigned j=0;j<3;j++) {
                dir[j]=len2>1e-12f?dir[j]*inv:-axes[1][j];
                along[j]=dir[j]*p->height;
                mid[j]=center[j]+.5f*along[j]-eye[j];
            }
            side[0]=mid[1]*dir[2]-mid[2]*dir[1];
            side[1]=mid[2]*dir[0]-mid[0]*dir[2];
            side[2]=mid[0]*dir[1]-mid[1]*dir[0];
            len2=side[0]*side[0]+side[1]*side[1]+side[2]*side[2];
            inv=1.f/sqrtf(fmaxf(len2,1e-12f));
            for(unsigned j=0;j<3;j++) side[j]=len2>1e-12f?side[j]*inv:axes[0][j];
        } else {
            float co=cosf(p->angle),si=sinf(p->angle);
            for(unsigned j=0;j<3;j++) {
                side[j]=axes[0][j]*co+axes[1][j]*si;
                along[j]=(axes[1][j]*co-axes[0][j]*si)*p->height;
            }
        }
        for(unsigned q=0;q<6;q++) {
            float u=corners[q]&1,v=corners[q]>>1;
            VfxVertex *dst=vertices++;
            *dst=(VfxVertex){.uv={u,v}};
            memcpy(dst->col,p->col,sizeof(p->col));
            float dx=(2*u-1)*p->width,dy=trail?v:1-2*v;
            for(unsigned j=0;j<3;j++)
                dst->pos[j]=center[j]+side[j]*dx+along[j]*dy;
        }
        counts[k]+=6;
    }
    TRY(IDirect3DVertexBuffer9_Unlock(renderer.dynamic_vb));
    bool sprite_bound=false;
    for(unsigned k=0,start=0;k<4;k++) if(counts[k]) {
        // The weapon glow is a local overlay, unlike free debris and trails.
        bool local_glow=viewmodel && k==R99_GLOW;
        if(local_glow) {
            D3DVIEWPORT9 vp_host;
            TRY(DEVICE(GetViewport,&vp_host));
            if(!vp_host.Width || !vp_host.Height) return E_INVALIDARG;
            float bounds[4]={(float)vp_host.X,(float)vp_host.Y,1.f/vp_host.Width,1.f/vp_host.Height};
            TRY(DEVICE(SetPixelShaderConstantF,1,bounds,1));
            TRY(pbr_sampler(dev,1,(IDirect3DBaseTexture9*)bm.plate,0,true));
        }
        float params[4]={0,bright,k!=0,local_glow};
        TRY(DEVICE(SetPixelShaderConstantF,0,params,1));
        if(!sprite_bound) {
            TRY(pbr_sampler(dev,0,bm.textures[slots[k]],TRUE,false));
            TRY(DEVICE(SetSamplerState,0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP));
            TRY(DEVICE(SetSamplerState,0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP));
            sprite_bound=true;
        } else TRY(DEVICE(SetTexture,0,bm.textures[slots[k]]));
        TRY(DEVICE(SetRenderState,D3DRS_ZENABLE,k!=R99_LIGHT));
        TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,k?D3DBLEND_ONE:D3DBLEND_SRCALPHA));
        TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,k?D3DBLEND_ONE:D3DBLEND_INVSRCALPHA));
        TRY(DEVICE(DrawPrimitive,D3DPT_TRIANGLELIST,start,counts[k]/3));
        start+=counts[k];
    }
    return S_OK;
}

static bool r99_transparent(unsigned mode)
{
    return mode==R99_FX_MODE_TRANSPARENT || mode==R99_FX_MODE_TRANSPARENT_RT ||
           mode==R99_FX_MODE_G2_TRANSPARENT || mode==R99_FX_MODE_HEX;
}

// Only valid inside one uninterrupted group of FX model draws.
// The first use sets every sampler state; later modes only change texture and transfer.
typedef struct { unsigned count,srgb; } R99FxSamplers;
static HRESULT r99_bind_fx(IDirect3DDevice9 *dev,unsigned mode,unsigned skin,R99FxSamplers *bound)
{
    // Slot numbers after KMAT upload. The sampler transfer function follows
    // the source texture, not the sampler index (notably Hex T3 vs T2).
    static const struct { BYTE ps,count,srgb,slot[6]; } map[]={
        [R99_FX_MODE_CUTOUT]         ={0,4,1,{15,16,17,18}},
        [R99_FX_MODE_TRANSPARENT]    ={1,4,1,{15,16,17,18}},
        [R99_FX_MODE_TRANSPARENT_RT] ={3,4,1,{28,16,17,18}},
        [R99_FX_MODE_G2_TRANSPARENT] ={4,6,11,{15,29,16,30,17,18}},
        [R99_FX_MODE_G2_OPAQUE]      ={5,5,7,{15,29,30,17,18}},
        [R99_FX_MODE_HEX]            ={6,6,11,{31,32,33,34,35,36}}
    };
    HRESULT hr;
    for(UINT i=0;i<map[mode].count;i++) {
        UINT slot=skin && mode==R99_FX_MODE_CUTOUT && !i?28:map[mode].slot[i];
        DWORD srgb=(map[mode].srgb>>i)&1;
        if(i>=bound->count) {
            TRY(pbr_sampler(dev,i,bm.textures[slot],srgb,false));
            bound->count=i+1;
        } else {
            TRY(DEVICE(SetTexture,i,bm.textures[slot]));
            if(((bound->srgb>>i)&1)!=srgb)
                TRY(DEVICE(SetSamplerState,i,D3DSAMP_SRGBTEXTURE,srgb));
        }
        bound->srgb=(bound->srgb&~(1u<<i))|(srgb<<i);
    }
    return DEVICE(SetPixelShader,bm.fx_ps[map[mode].ps]);
}

// N34 (front_02) is the resident opaque surface, not a post effect.
// Write it into the private weapon color/depth targets before glass and Hex.
static bool r99_resident_front(const R99FxModelInst *m)
{
    return m->mode==R99_FX_MODE_G2_OPAQUE && m->part==24;
}

static HRESULT r99_window(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const VfxFrameSnapshot *snap,float exposure)
{
    if(!snap) return S_OK;
    const R99FxFrame *fx=&snap->r99_fx;
    float bright=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    if(bright<=0) return S_OK;
    HRESULT hr;
    bool bound=false;
    R99FxSamplers samplers={0};
    unsigned last=0,skin=r99_skin(s);
    if(skin) for(unsigned i=0;i<fx->count;i++) {
        const R99FxModelInst *m=&fx->models[i];
        if(!r99_resident_front(m) || m->mod[3]<=0) continue;
        TRY(r99_bind_fx(dev,m->mode,skin,&samplers));
        float world[3][4],params[4]={s->time_sec,bright*r99_emission_response(m,exposure),1,1};
        pbr_mul3x4(world,snap->sim.base_pose.mat,m->local);
        TRY(DEVICE(SetVertexShaderConstantF,16,world[0],3));
        TRY(DEVICE(SetPixelShaderConstantF,0,params,1));
        TRY(DEVICE(SetPixelShaderConstantF,1,m->mod,1));
        TRY(r99_draw_mesh(dev,m->part));
        TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[0][0],3));
    }
    // The pulse may overlap moving panels, not the sight or the HUD.
    // Extend the old glass stencil only where the panel won the depth test.
    bool pulse=false;
    for(unsigned i=0;i<fx->count;i++)
        if(fx->models[i].part==9 && fx->models[i].local[0][0]>1.f) pulse=true;
    if(pulse) {
            TRY(DEVICE(SetRenderState,D3DRS_TWOSIDEDSTENCILMODE,FALSE));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILREF,1));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILMASK,1));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILWRITEMASK,1));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILFAIL,D3DSTENCILOP_KEEP));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILZFAIL,D3DSTENCILOP_KEEP));
        PBRMesh *body=&bm.parts[0];
        if(body->panel_indices) {
            TRY(DEVICE(SetRenderState,D3DRS_STENCILENABLE,TRUE));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILFUNC,D3DCMP_ALWAYS));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILPASS,D3DSTENCILOP_REPLACE));
            TRY(DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,0));
            TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
            TRY(DEVICE(SetRenderState,D3DRS_ZFUNC,D3DCMP_EQUAL));
            TRY(DEVICE(SetStreamSource,0,body->vb,0,sizeof(KMATVertex)));
            TRY(DEVICE(SetIndices,body->ib));
            TRY(DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,body->vertices,body->indices,body->panel_indices/3));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILENABLE,FALSE));
            TRY(DEVICE(SetRenderState,D3DRS_ZFUNC,D3DCMP_LESSEQUAL));
            TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,TRUE));
            TRY(DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,15));
        }
    }
    const PBRMesh *window_mesh=NULL;
    for(unsigned i=0;i<fx->count;i++) {
        const R99FxModelInst *m=&fx->models[i];
        if(!r99_transparent(m->mode) || m->mod[3]<=0 || (!skin && m->mode!=R99_FX_MODE_TRANSPARENT)) continue;
        if(last!=m->mode) {
            TRY(r99_bind_fx(dev,m->mode,skin,&samplers));
            last=m->mode;
        }
        if(!bound) {
            TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
            TRY(DEVICE(SetRenderState,D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
            TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
            TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_ONE));
            TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
            bound=true;
        }
        if(pulse) {
            bool mark=m->part==9 && m->local[0][0]<=1.f;
            TRY(DEVICE(SetRenderState,D3DRS_STENCILENABLE,m->part==9));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILFUNC,mark?D3DCMP_ALWAYS:D3DCMP_EQUAL));
            TRY(DEVICE(SetRenderState,D3DRS_STENCILPASS,mark?D3DSTENCILOP_REPLACE:D3DSTENCILOP_KEEP));
        }
        const float emission=r99_emission_response(m,exposure);
        bool glitch=m->mode==R99_FX_MODE_TRANSPARENT || m->mode==R99_FX_MODE_TRANSPARENT_RT;
        float params[4]={s->time_sec,bright,1,glitch?.21404114f+3.f*bright*emission:bright*emission};
        TRY(DEVICE(SetPixelShaderConstantF,0,params,1));
        float world[3][4];
        pbr_mul3x4(world,snap->sim.base_pose.mat,m->local);
        TRY(DEVICE(SetVertexShaderConstantF,16,world[0],3));
        TRY(DEVICE(SetPixelShaderConstantF,1,m->mod,1));
        TRY(r99_draw_part(dev,m->part,&window_mesh));
    }
    if(bound) {
        if(pulse) TRY(DEVICE(SetRenderState,D3DRS_STENCILENABLE,FALSE));
        TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[0][0],3));
        TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE));
        TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,TRUE));
    }
    return S_OK;
}

// Body resolve only rasterizes the gun silhouette. Hex can extend beyond
// it, as can front_02. Resolve both with the host depth test.
// Resolve returns straight RGB; the FP16 pass itself stays premultiplied.
static HRESULT r99_resolve_extensions(IDirect3DDevice9 *dev,const VfxFrameSnapshot *snap)
{
    HRESULT hr;
    bool bound=false;
    const PBRMesh *extension_mesh=NULL;
    for(unsigned i=0;i<snap->r99_fx.count;i++) {
        const R99FxModelInst *m=&snap->r99_fx.models[i];
        if((m->mode!=R99_FX_MODE_HEX && !r99_resident_front(m)) || m->mod[3]<=0) continue;
        if(!bound) {
            TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
            TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
            bound=true;
        }
        float world[3][4];
        pbr_mul3x4(world,snap->sim.base_pose.mat,m->local);
        TRY(DEVICE(SetVertexShaderConstantF,16,world[0],3));
        TRY(r99_draw_part(dev,m->part,&extension_mesh));
    }
    if(bound) TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE));
    return S_OK;
}

static HRESULT r99_layers(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const PBROverrideEnv *e,
                          bool live,const VfxFrameSnapshot *snap)
{
    if(!snap) return S_OK;
    const R99FxFrame *fx=&snap->r99_fx;
    float bright=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    if((!fx->count && !fx->sprites.count) || bright<=0) return S_OK;
    // Glass, Hex and the resident front were already drawn into the VM plate.
    // Leave state setup intact when a sprite or a downstream shell needs it.
    if(!s->world && !fx->sprites.count && !s->shell_count) {
        unsigned i=0;
        while(i<fx->count && (r99_transparent(fx->models[i].mode) ||
              r99_resident_front(&fx->models[i]))) ++i;
        if(i==fx->count) return S_OK;
    }
    const float (*base)[4]=snap->sim.base_pose.mat;
    HRESULT hr;
    TRY(pbr_base_states(dev));
    TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
    TRY(DEVICE(SetVertexShader,bm.vs[0]));
    TRY(DEVICE(SetVertexShaderConstantF,8,e->vp,4));
    float params[4]={s->time_sec,bright,s->world?0.f:1.f,0};
    const unsigned skin=r99_skin(s);
    R99FxSamplers samplers={0};
    static const unsigned passes[]={R99_FX_MODE_WPN_PBR,R99_FX_MODE_CUTOUT,R99_FX_MODE_G2_OPAQUE,
        R99_FX_MODE_TRANSPARENT,R99_FX_MODE_TRANSPARENT_RT,R99_FX_MODE_G2_TRANSPARENT,R99_FX_MODE_HEX};
    for(unsigned pass=0;pass<sizeof(passes)/sizeof(passes[0]);pass++) {
        unsigned mode=passes[pass];
        if((!skin && mode>R99_FX_MODE_TRANSPARENT) || (!s->world && r99_transparent(mode))) continue;
        // WPN and cutout also have empty passes. Never bind a full material
        // for an absent model; preserve the exact order of every live draw.
        unsigned first=0;
        while(first<fx->count && (fx->models[first].mode!=mode ||
              (!s->world && r99_resident_front(&fx->models[first])))) ++first;
        if(first==fx->count) continue;
        const float displacement[4]={mode==R99_FX_MODE_CUTOUT?1.f:0.f,0,0,0};
        TRY(DEVICE(SetVertexShaderConstantF,12,displacement,1));
        if(mode==R99_FX_MODE_WPN_PBR) {
            if(!bm.world_ps[0]) continue;
            TRY(DEVICE(SetPixelShader,bm.world_ps[0]));
            TRY(DEVICE(SetPixelShaderConstantF,0,e->eye,1));
            TRY(DEVICE(SetPixelShaderConstantF,1,e->tint,1));
            TRY(r99_bind_body(dev,s,e,live,fx,base,false));
        } else {
            bool transparent=r99_transparent(mode);
            TRY(r99_bind_fx(dev,mode,skin,&samplers));
            TRY(DEVICE(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
            TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,transparent));
            TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,!transparent));
            if(transparent) {
                TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_ONE));
                TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            }
            TRY(DEVICE(SetPixelShaderConstantF,0,params,1));
        }
        // CAST winding differs from the body only for the VM WPN pass.
        const bool cull=!s->world && mode==R99_FX_MODE_WPN_PBR;
        if(cull) TRY(DEVICE(SetRenderState,D3DRS_CULLMODE,D3DCULL_CW));
        const PBRMesh *pass_mesh=NULL;
        for(unsigned i=first;i<fx->count;i++) {
            const R99FxModelInst *m=&fx->models[i];
            if(m->mode!=mode || (!s->world && r99_resident_front(m))) continue;
            float world[3][4];
            pbr_mul3x4(world,base,m->local);
            if(m->use_particle_basis) {
                // OP135 +110=1: [C,-B,A], A=default normal +Z, B=+X,
                // C=+Y at zero normal rotation. Undo the CAST (y,z,x)
                // row permutation before applying this basis. Keep CP origin.
                for(unsigned j=0;j<3;j++) {
                    world[0][j]=-m->local[0][j];
                    world[1][j]= m->local[2][j];
                    world[2][j]= m->local[1][j];
                }
            }
            TRY(DEVICE(SetVertexShaderConstantF,16,world[0],3));
            if(!s->world && (mode==R99_FX_MODE_CUTOUT || mode==R99_FX_MODE_G2_OPAQUE)) {
                float value=bright*r99_emission_response(m,s->vm_camera_scale);
                if(value!=params[1]) {
                    params[1]=value;
                    TRY(DEVICE(SetPixelShaderConstantF,0,params,1));
                }
            }
            if(mode==R99_FX_MODE_WPN_PBR) {
                // Separate OP135 white instance, MATL 2D253F25095AED41, cb23.yzw.
                if(!s->world) {
                    const float gain=.001f*powf(4.f,2.2f)*bright;
                    float tint[4]={m->mod[0]*gain,m->mod[1]*gain,m->mod[2]*gain,1};
                    TRY(DEVICE(SetPixelShaderConstantF,3,tint,1));
                }
            } else TRY(DEVICE(SetPixelShaderConstantF,1,m->mod,1));
            TRY(r99_draw_part(dev,m->part,&pass_mesh));
        }
        if(cull) TRY(DEVICE(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    }
    return r99_sprites(dev,&fx->sprites,base,e->vp,e->eye,bright,!s->world);
}

// History is scoped to the render owner and the private weapon plate. It
// never sees the host backbuffer, ammo digits, cutouts, sprites or world guns.
static HRESULT r99_history_draw(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,
                                const VfxFrameSnapshot *snap,const PBROverrideEnv *e)
{
    R99History *h=&bm.history;
    unsigned skin=r99_skin(s);
    if(h->skin!=skin) h->valid=false;
    h->skin=skin;
    bool valid=h->valid;
    h->valid=false;
    if(skin || !snap || !h->rt[0] || s->skip_glass_history || !isfinite(s->time_sec)) return S_OK;
    float bright=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    if(bright<=0) return S_OK;
    const R99FxModelInst *glass=NULL;
    for(unsigned i=0;i<snap->r99_fx.count;i++) {
        const R99FxModelInst *m=&snap->r99_fx.models[i];
        if(m->part==9 && m->mode==R99_FX_MODE_TRANSPARENT && m->local[0][0]==1.f && m->mod[3]>0) {
            glass=m;
            break;
        }
    }
    if(!glass) return S_OK;
    float base[3][4],transform[4][4];
    pbr_mul3x4(base,snap->sim.base_pose.mat,glass->local);
    for(unsigned i=0;i<4;i++) {
        const float *v=e->vp+4*i;
        for(unsigned j=0;j<4;j++)
            transform[i][j]=v[0]*base[0][j]+v[1]*base[1][j]+v[2]*base[2][j]+(j==3?v[3]:0);
    }
    if(!pbr_finite(transform,16)) return S_OK;
    const ULONGLONG now=GetTickCount64();
    const float dt=s->time_sec-h->time;
    valid=valid && h->epoch==snap->epoch && h->view_epoch==snap->view_epoch &&
        h->optic==s->optic && h->stage==s->main_tint_scale && h->brightness==bright &&
        dt>0 && dt<=.1f && now-h->tick<=100;
    const unsigned dst=1-h->index;
    const float width=(float)bm.stats.rt_w,height=(float)bm.stats.rt_h;
    const float params[2][4]={{1/width,1/height,width,height},{valid,8.f*height/1440.f,0,0}};
    HRESULT hr;
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderTarget,0,h->rt[dst]));
    TRY(DEVICE(Clear,0,NULL,D3DCLEAR_TARGET,0,1,0));
    TRY(DEVICE(SetVertexShader,h->vs));
    TRY(DEVICE(SetVertexShaderConstantF,0,valid?h->transform[0]:transform[0],4));
    TRY(DEVICE(SetVertexShaderConstantF,16,base[0],3));
    TRY(DEVICE(SetPixelShader,h->filter));
    TRY(DEVICE(SetPixelShaderConstantF,0,params[0],2));
    TRY(pbr_sampler(dev,0,(IDirect3DBaseTexture9*)bm.plate,0,true));
    TRY(pbr_sampler(dev,1,(IDirect3DBaseTexture9*)(valid?h->tex[h->index]:bm.plate),0,true));
    for(UINT i=0;i<2;i++) {
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_MINFILTER,D3DTEXF_POINT));
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_MAGFILTER,D3DTEXF_POINT));
    }
    TRY(r99_draw_mesh(dev,9));
    TRY(DEVICE(SetTexture,1,NULL));
    TRY(DEVICE(SetTexture,0,NULL));
    TRY(DEVICE(SetRenderTarget,0,bm.rt));
    if(valid) {
        TRY(DEVICE(SetPixelShader,h->copy));
        TRY(DEVICE(SetTexture,0,(IDirect3DBaseTexture9*)h->tex[dst]));
        TRY(DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,7));
        TRY(r99_draw_mesh(dev,9));
        TRY(DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,15));
        TRY(DEVICE(SetTexture,0,NULL));
    }
    TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[0][0],3));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,TRUE));
    memcpy(h->transform,transform,sizeof(transform));
    h->valid=true;
    h->index=dst;
    h->time=s->time_sec;
    h->epoch=snap->epoch;
    h->view_epoch=snap->view_epoch;
    h->stage=s->main_tint_scale;
    h->brightness=bright;
    h->optic=s->optic;
    h->tick=now;
    return S_OK;
}

static HRESULT pbr_draw_optic_lens(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const PBROverrideEnv *e)
{
    if(!bm.lens_ps || !bm.hcog_lens_vb || !bm.hcog_lens_ib) return S_OK;
    const unsigned bone_slot=R99_PACK?0u:1u;
    if(s->bone_count<=bone_slot) return S_OK;
    const bool is_2x=!R99_PACK && s->optic==2;
    HRESULT hr;
    static const float zero[4]={0};
    const float mode[4]={is_2x?1.f:0.f,0,0,0};
    TRY(DEVICE(SetVertexDeclaration,bm.layout));
    TRY(DEVICE(SetVertexShader,bm.vs[0]));
    TRY(DEVICE(SetPixelShader,bm.lens_ps));
    TRY(DEVICE(SetVertexShaderConstantF,8,e->vp,4));
    if(R99_PACK) TRY(DEVICE(SetVertexShaderConstantF,12,zero,1));
    TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[bone_slot][0],3));
    TRY(DEVICE(SetPixelShaderConstantF,0,mode,1));
    TRY(DEVICE(SetRenderState,D3DRS_ZENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_ZFUNC,D3DCMP_LESSEQUAL));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
    TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
    TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
    TRY(DEVICE(SetStreamSource,0,bm.hcog_lens_vb,0,sizeof(KMATVertex)));
    TRY(DEVICE(SetIndices,bm.hcog_lens_ib));
    hr=DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,is_2x?8:4,is_2x?6:0,2);
    HRESULT blend=DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE);
    return FAILED(hr)?hr:blend;
}

static HRESULT r99_draw_cro_lens(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const PBRHost *h,const VfxFrameSnapshot *snap)
{
    if(!bm.has_cro || !bm.cro_lens_ps || !bm.parts[28].vb || !bm.parts[28].ib) return S_OK;
    HRESULT hr;
    R99Threat *t=&bm.threat;
    bool have_threat=t->has_draws && t->tex && t->tex_surf;
    if(have_threat && t->msaa_surf) {
        if(FAILED(DEVICE(StretchRect,t->msaa_surf,NULL,t->tex_surf,NULL,D3DTEXF_NONE)))
            have_threat=false;
    }
    IDirect3DTexture9 *src=have_threat ? t->tex : t->empty_tex;
    t->has_draws=false;
    t->diag_lens_drawn++;
    if(have_threat) t->diag_lens_threat++;
    if(!src) return S_OK;
    float vb=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    float vb_norm=pbr_clamp(vb/1.2f,.5f,1.5f);
    float vp[4]={(float)h->vp.X,(float)h->vp.Y,1.f/(float)h->vp.Width,1.f/(float)h->vp.Height};
    float params[4]={snap?snap->sim.ads_eased:0.f,have_threat?1.f:0.f,vb_norm,s->time_sec};
    static const float zero[4]={0};
    TRY(DEVICE(SetVertexDeclaration,bm.layout));
    TRY(DEVICE(SetVertexShader,bm.vs[0]));
    TRY(DEVICE(SetPixelShader,bm.cro_lens_ps));
    TRY(DEVICE(SetVertexShaderConstantF,8,h->env.vp,4));
    TRY(DEVICE(SetVertexShaderConstantF,12,zero,1));
    TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[0][0],3));
    TRY(DEVICE(SetPixelShaderConstantF,0,vp,1));
    TRY(DEVICE(SetPixelShaderConstantF,1,params,1));
    TRY(pbr_sampler(dev,0,(IDirect3DBaseTexture9*)src,0,true));
    TRY(DEVICE(SetRenderState,D3DRS_ZENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_ZFUNC,D3DCMP_LESSEQUAL));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
    TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
    TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
    hr=r99_draw_mesh(dev,28);
    HRESULT blend=DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE);
    return FAILED(hr)?hr:blend;
}

static HRESULT pbr_draw(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,PBRHost *h,bool live_mode,const VfxFrameSnapshot *snap)
{
    HRESULT hr;
    PBROverrideEnv *e=&h->env;
    D3DVIEWPORT9 plate={0,0,bm.stats.rt_w,bm.stats.rt_h,0,1};
    if(!s->world) {
        TRY(DEVICE(SetDepthStencilSurface,NULL));
        TRY(DEVICE(SetRenderTarget,0,bm.rt));
        TRY(DEVICE(SetDepthStencilSurface,bm.ds));
        TRY(DEVICE(SetViewport,&plate));
    }
    TRY(pbr_base_states(dev));
    if(s->world) {
        TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    }
    TRY(DEVICE(SetVertexDeclaration,bm.layout));
    TRY(DEVICE(SetStreamSourceFreq,0,1));
    TRY(DEVICE(SetVertexShaderConstantF,8,e->vp,4));
    TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[0][0],3*s->bone_count));
    TRY(DEVICE(SetVertexShaderConstantF,R99_PACK?100:96,e->light_info[0],20));
    float enabled[4]={e->lights>0,e->lights>1,e->lights>2,e->lights>3};
    TRY(DEVICE(SetVertexShaderConstantF,R99_PACK?120:116,enabled,1));
    TRY(DEVICE(SetPixelShaderConstantF,0,e->eye,1));
    TRY(DEVICE(SetPixelShaderConstantF,1,e->tint,1));
    TRY(DEVICE(SetPixelShaderConstantF,6,e->ambient[0],6));
    TRY(DEVICE(SetPixelShaderConstantF,19,e->axes[0],3));
    TRY(DEVICE(SetPixelShaderConstantF,32,e->native[0],6));
    if(!R99_PACK) for(UINT i=0;i<7;i++) TRY(pbr_sampler(dev,i,bm.textures[i+(i>=5)],i==0||i==3||i==4||i==5,false));
    TRY(pbr_sampler(dev,9,h->cube?h->cube:bm.textures[8],h->cube_srgb,false));
    TRY(pbr_sampler(dev,10,bm.textures[8],0,false));
    const bool depth=!R99_PACK && !s->world && snap && !snap->material_only &&
        brightness_scale(snap->has_vfx_bright,snap->vfx_bright_scale)>.001f &&
        flsoft_begin(dev,plate.Width,plate.Height,bm.compact);
    if(depth) {
        // Clear both targets together. Always detach RT1 even on early shader/draw failure.
        hr=DEVICE(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0);
        if(SUCCEEDED(hr)) hr=pbr_parts(dev,s,false,true,e,live_mode,snap);
        HRESULT detach=DEVICE(SetRenderTarget,1,NULL);
        if(FAILED(detach)) return detach;
        if(SUCCEEDED(hr)) {
            flsoft.viewport=h->vp;
            memcpy(flsoft.vp,e->vp,sizeof(flsoft.vp));
            flsoft.ready=true;
        } else {
            flsoft_disable();
            TRY(DEVICE(SetViewport,&plate));
        }
    }
    if(!depth || !flsoft.ready) {
        if(!s->world) TRY(DEVICE(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|(R99_PACK?D3DCLEAR_STENCIL:0),0,1,0));
        TRY(pbr_parts(dev,s,false,false,e,live_mode,snap));
    }
    if(s->world) return R99_PACK?r99_layers(dev,s,e,live_mode,snap):S_OK;
    // The FP16 resolve below uses display.x. c30 is a direct-light scale,
    // not t61. Do not multiply transparent radiance by an unrelated gain.
    const float resolve_exposure=1.f;
    if(R99_PACK) {
        TRY(r99_window(dev,s,snap,s->vm_camera_scale));
        TRY(r99_history_draw(dev,s,snap,e));
        TRY(pbr_draw_r99_ammo(dev,s,e));
    }
    if(!R99_PACK && s->has_ammo) TRY(pbr_draw_ammo(dev,s,10));

    TRY(DEVICE(SetDepthStencilSurface,NULL));
    TRY(DEVICE(SetRenderTarget,0,h->rt));
    TRY(DEVICE(SetDepthStencilSurface,h->ds));
    TRY(DEVICE(SetViewport,&h->vp));
    const bool cro_takeover=R99_PACK && s->optic==2 && bm.has_cro;
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,cro_takeover));
    TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,cro_takeover?0:pbr_bits(-.00003f)));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,cro_takeover?0:pbr_bits(-.5f)));
    TRY(pbr_sampler(dev,0,(IDirect3DBaseTexture9*)bm.plate,0,true));
    float x=1.f/h->vp.Width,y=1.f/h->vp.Height;
    float vb=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    // R99 VM: the plate already contains the user's emission boost.
    // Above unity keep the bloom mix at its authored 100% value.
    // Preserve fade-down and the other pack's original response.
    const float bloom_scale=pbr_clamp(vb,0,R99_PACK?1.f:1.6f);
    float params[3][4]={{resolve_exposure,1,x,y},{.50f*bloom_scale,1.25f,1.25f,1.07f},{(float)h->vp.X,(float)h->vp.Y,x,y}};
    TRY(DEVICE(SetPixelShaderConstantF,0,params[0],3));
    TRY(pbr_parts(dev,s,true,false,e,live_mode,snap));
    if(cro_takeover) TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    if(R99_PACK && snap && r99_skin(s) && vb>0) TRY(r99_resolve_extensions(dev,snap));
    if(cro_takeover) TRY(r99_draw_cro_lens(dev,s,h,snap));
    else if(!s->world && (R99_PACK ? s->optic==1 : (!s->draw_iron_sight && (s->optic==1 || s->optic==2))))
        TRY(pbr_draw_optic_lens(dev,s,e));
    if(R99_PACK) {
        TRY(r99_layers(dev,s,e,live_mode,snap));
        return pbr_draw_shell_eject(dev,s,e,sizeof(r99_shell_eject_indices)/sizeof(WORD)/3);
    }
    return pbr_draw_shell_eject(dev,s,e,sizeof(shell_eject_indices)/sizeof(WORD)/3);
}

static long render_pack(void *device,const PBRFrameSnapshot *s,const float *view,
                                 const float *projection,const PBROverrideEnv *override,const VfxFrameSnapshot *snap)
{
    IDirect3DDevice9 *dev=device;
    if(!s||!s->active||!bm.stats.ready||!dev||dev!=bm.device) return S_FALSE;
    if(s->world && !bm.stats.world_ready) return S_FALSE;
    PBRHost h={0};
    HRESULT hr=E_INVALIDARG,restore=S_OK;
    if(s->bone_count==bm.header.bone_count&&pbr_finite(s->bones,12*s->bone_count))
        hr=pbr_capture(dev,&h,view,projection,override,brightness_scale(s->has_brightness,s->dark_bright_scale),s->world);
    if(SUCCEEDED(hr)) {
        hr=pbr_upload(dev);
        if(FAILED(hr)) {
            pbr_free();
            // Retry transient upload failures on a later frame with the same validated table.
            bm.stats.ready=bm.stats.pack_loaded=true;
        } else if(!s->world) hr=pbr_targets(dev,h.vp.Width,h.vp.Height);
    }
    if(SUCCEEDED(hr)) {
        hr=pbr_draw(dev,s,&h,override==NULL,snap);
#define RESTORE(call) do { HRESULT r=(call); if(FAILED(r)) restore=r; } while(0)
        RESTORE(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,0));
        RESTORE(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0));
        RESTORE(DEVICE(SetRenderTarget,0,h.rt));
        RESTORE(DEVICE(SetDepthStencilSurface,h.ds));
        RESTORE(DEVICE(SetViewport,&h.vp));
        RESTORE(IDirect3DStateBlock9_Apply(h.block));
        // D3D9 ignores the stride argument for NULL streams. Prime it while bound.
        if(!h.stream) RESTORE(DEVICE(SetStreamSource,0,bm.parts[0].vb,h.offset,h.stride));
        RESTORE(DEVICE(SetStreamSource,0,h.stream,h.offset,h.stride));
        RESTORE(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,h.srgb));
#undef RESTORE
    }
    if(R99_PACK && !s->world && (FAILED(hr)||FAILED(restore))) bm.history.valid=false;
    RELEASE(IDirect3DVertexBuffer9,h.stream);
    RELEASE(IDirect3DStateBlock9,h.block);
    RELEASE(IDirect3DBaseTexture9,h.cube);
    RELEASE(IDirect3DSurface9,h.ds);
    RELEASE(IDirect3DSurface9,h.rt);
    if(FAILED(restore)) {
        pbr_failure(restore,true);
        renderer.stats.consecutive_errors=ERROR_LIMIT-1;
        record_failure(restore);
        publish_pbr_stats();
        return restore;
    }
    if(s->world) {
        if(R99_PACK) {
            bm.stats.world_result=hr;
            if(hr==S_OK && snap) {
                ++bm.stats.world_draws;
                bm.stats.world_skin=r99_skin(s);
                bm.stats.world_models=snap->r99_fx.count;
                bm.stats.world_sprites=snap->r99_fx.sprites.count;
            }
        }
        if(FAILED(hr)) bm.stats.world_ready=false;
        publish_pbr_stats();
        return hr;
    }
    if(FAILED(hr)) pbr_failure(hr,false);
    else {
        if(!override) pbr_limit_latency();
        bm.stats.frames_drawn++;
        bm.stats.last_error=bm.stats.consecutive_errors=0;
    }
    publish_pbr_stats();
    return hr;
}

static long render_r99_frame(IDirect3DDevice9 *dev,const VfxFrameSnapshot *snap)
{
    active_pack=&r99_pbr;
    long result=render_pack(dev,&snap->pbr,snap->view,snap->projection,NULL,snap);
    active_pack=&flatline_pbr;
    return result;
}

static long render_flatline_frame(IDirect3DDevice9 *dev,const VfxFrameSnapshot *snap)
{
    active_pack=&flatline_pbr;
    return render_pack(dev,&snap->pbr,snap->view,snap->projection,NULL,snap);
}

long pbr_d3d9_render_override(void *device,const PBRFrameSnapshot *s,const float *view,
                               const float *projection,const PBROverrideEnv *override)
{
    active_pack=s && s->r99?&r99_pbr:&flatline_pbr;
    long result=render_pack(device,s,view,projection,override,NULL);
    active_pack=&flatline_pbr;
    return result;
}

long pbr_d3d9_render_frame(void *device,const PBRFrameSnapshot *s,const float *view,const float *projection)
{
    return pbr_d3d9_render_override(device,s,view,projection,NULL);
}
