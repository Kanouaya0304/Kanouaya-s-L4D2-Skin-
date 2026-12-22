#include "shell_eject_assets.h"
#include "shell_eject_shaders_cso.h"
// Included once by vfx_d3d9.c. Device lifetime and queue serialization belong to VFX.
#include "pbr_d3d9.h"
#include "pbr_shaders_cso.h"
#include "pbr_surfaces.h"
#include "world_rig.h"
#include "ammo_display_assets.h"
#include "ammo_display_shaders_cso.h"
#include <stdlib.h>
#include <cpuid.h>
#include <wmmintrin.h>
#include <wchar.h>

typedef struct {
    IDirect3DVertexBuffer9 *vb;
    IDirect3DIndexBuffer9 *ib;
    UINT vertices, indices, material;
} PBRMesh;

static struct {
    wchar_t path[1024];
    bool compact, compact_failed;
    PBRD3D9Stats stats;
    KMATHeader header;
    KMATBone bones[PBR_MAX_BONES];
    BYTE *data;
    DWORD size;
    IDirect3DDevice9 *device; // borrowed
    IDirect3DBaseTexture9 *textures[PBR_WHITE+1];
    PBRMesh parts[11];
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
} bm;

// The producer needs the last completed frame, not a fence on the GPU submission.
// Only copy plain data; never retain COM pointers after the render lock is released.
static SRWLOCK stats_lock = SRWLOCK_INIT;
static PBRD3D9Stats published_stats;
static void publish_pbr_stats(void)
{
    AcquireSRWLockExclusive(&stats_lock);
    published_stats=bm.stats;
    published_stats.compact_rg=bm.layout && bm.compact;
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

void pbr_restore_latency(void)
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

static void pbr_drop_targets(void)
{
    RELEASE(IDirect3DSurface9,bm.rt);
    RELEASE(IDirect3DSurface9,bm.ds);
    RELEASE(IDirect3DTexture9,bm.plate);
    bm.stats.rt_w = bm.stats.rt_h = bm.stats.rt_scale = 0;
}

static void pbr_free(void)
{
    pbr_restore_latency();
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
    for (unsigned i=0;i<11;i++) {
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

static HRESULT pbr_load(void)
{
    wchar_t path[1024];
    if(!bm.path[0]) {
        HMODULE module;
        const wchar_t tail[]=L"kanouaya_flatline\\renderer\\kanouaya_flatline_pbr.kmat";
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCWSTR)&bm,&module)) return E_FAIL;
        DWORD len=GetModuleFileNameW(module,path,1024);
        if(!len||len>=1024) return E_FAIL;
        wchar_t *slash=wcsrchr(path,L'\\');
        if(!slash||slash-path+1+sizeof(tail)/sizeof(*tail)>1024) return E_FAIL;
        memcpy(slash+1,tail,sizeof(tail));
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
    if(memcmp(h->magic,KMAT_MAGIC,8)||!h->bone_count||
       h->bone_count>PBR_MAX_BONES||!((h->version==1&&h->chunk_count==14)||
       (h->version==2&&h->chunk_count==36)||
       (h->version==KMAT_VERSION&&h->chunk_count==PBR_CHUNKS))||!pbr_finite(h->material,50)||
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
        for(UINT j=0;j<i;j++) if(!strcmp(b->name,bm.bones[j].name)) {
            free(bm.data); bm.data=NULL;
            return E_INVALIDARG;
        }
    }
    if(h->version>=2) {
        UINT pos=sizeof(*h)+h->bone_count*sizeof(KMATBone);
        if(bm.size-pos<sizeof(bm.variants)||!pbr_finite(bm.data+pos,150)) {
            free(bm.data); bm.data=NULL;
            return E_INVALIDARG;
        }
        memcpy(bm.variants,bm.data+pos,sizeof(bm.variants));
    }
    bm.stats.skin_count=h->version>=2?PBR_SKINS:1;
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
    pbr_free();
    bm.device=NULL;
    publish_pbr_stats();
}

static HRESULT pbr_upload(IDirect3DDevice9 *dev);

void pbr_d3d9_on_device(void *device)
{
    pbr_free();
    bm.latency_checked=false;
    InterlockedExchange(&plain_device,0);
    bm.device=device;
    bm.stats.failed=false;
    bm.stats.last_error=bm.stats.consecutive_errors=0;
    if(device) {
        ULONGLONG start=GetTickCount64();
        HRESULT hr=pbr_load();
        if(FAILED(hr)) pbr_failure(hr,true);
        else {
            // Run on the device creation/reset thread, never issue D3D calls on a worker.
            hr=pbr_upload(bm.device);
            if(SUCCEEDED(hr)) {
                // VFX initialization remains retryable on a later render if the driver isn't ready.
                ensure_resources(bm.device);
            }
            if(FAILED(hr)) {
                pbr_free();
                bm.stats.ready=bm.stats.pack_loaded=true;
                pbr_failure(hr,false);
            }
        }
        bm.stats.warmup_ms=(unsigned)(GetTickCount64()-start);
        bm.stats.warmup_hr=hr;
    }
    publish_pbr_stats();
}

void pbr_d3d9_shutdown(void)
{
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
    pbr_d3d9_on_device(bm.device);
    ReleaseSRWLockExclusive(&render_lock);
}

PBRD3D9Stats pbr_d3d9_get_stats(void)
{
    AcquireSRWLockShared(&stats_lock);
    PBRD3D9Stats stats=published_stats;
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

static bool pbr_two_channel(UINT slot)
{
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
    const bool compact=bm.compact && pbr_two_channel(c->id);
    HRESULT hr=S_OK;
    for(int i=0;i<2;i++) {
        D3DPOOL pool=i?D3DPOOL_DEFAULT:D3DPOOL_SYSTEMMEM;
        IDirect3DBaseTexture9 **dst=i?&bm.textures[c->id]:&stage;
        hr=cube?DEVICE(CreateCubeTexture,c->a,c->b,0,D3DFMT_A16B16G16R16F,pool,(IDirect3DCubeTexture9**)dst,NULL):
                DEVICE(CreateTexture,c->a,c->a,c->b,0,compact?D3DFMT_A8L8:D3DFMT_A8R8G8B8,pool,(IDirect3DTexture9**)dst,NULL);
        if(FAILED(hr)) goto done;
    }
    for(UINT mip=0;mip<c->b;mip++) {
        UINT n=c->a>>mip, row=n*(cube?8:4);
        for(UINT f=0;f<(cube?6u:1u);f++) {
            D3DLOCKED_RECT lock;
            hr=cube?IDirect3DCubeTexture9_LockRect((IDirect3DCubeTexture9*)stage,f,mip,&lock,NULL,0):
                    IDirect3DTexture9_LockRect((IDirect3DTexture9*)stage,mip,&lock,NULL,0);
            if(FAILED(hr)) goto done;
            bool valid=lock.pBits&&lock.Pitch>=(int)(compact?n*2:row);
            if(valid) for(UINT y=0;y<n;y++,data+=row) {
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
    hr=DEVICE(UpdateTexture,stage,bm.textures[c->id]);
done:
    if(compact && FAILED(hr)) bm.compact_failed=true;
    RELEASE(IDirect3DBaseTexture9,stage);
    return hr;
}

static HRESULT pbr_mesh(IDirect3DDevice9 *dev,const KMATChunk *c,const BYTE *data)
{
    HRESULT hr;
    PBRMesh *m=&bm.parts[c->id>=PBR_OPTIC_MESH?9+c->id-PBR_OPTIC_MESH:c->id>=PBR_ALT_MESH?5+c->id-PBR_ALT_MESH:c->id-9];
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
    void *p;
    TRY(DEVICE(CreateVertexBuffer,vb,D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&m->vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(m->vb,0,vb,&p,0));
    memcpy(p,data,vb);
    TRY(IDirect3DVertexBuffer9_Unlock(m->vb));
    TRY(DEVICE(CreateIndexBuffer,ib,D3DUSAGE_WRITEONLY,D3DFMT_INDEX32,D3DPOOL_DEFAULT,&m->ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(m->ib,0,ib,&p,0));
    memcpy(p,data+vb,ib);
    return IDirect3DIndexBuffer9_Unlock(m->ib);
}

static bool pbr_shape(const KMATChunk *c)
{
    if(!c->comp_size||!c->raw_size||c->codec>PBR_LZ4||
       (c->codec==PBR_RAW&&c->raw_size!=c->comp_size)) return false;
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
    TRY(DEVICE(CreateVertexBuffer,sizeof(shell_eject_vertices),D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&bm.shell_eject_vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(bm.shell_eject_vb,0,sizeof(shell_eject_vertices),&data,0));
    memcpy(data,shell_eject_vertices,sizeof(shell_eject_vertices));
    TRY(IDirect3DVertexBuffer9_Unlock(bm.shell_eject_vb));
    TRY(DEVICE(CreateIndexBuffer,sizeof(shell_eject_indices),D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&bm.shell_eject_ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(bm.shell_eject_ib,0,sizeof(shell_eject_indices),&data,0));
    memcpy(data,shell_eject_indices,sizeof(shell_eject_indices));
    TRY(IDirect3DIndexBuffer9_Unlock(bm.shell_eject_ib));
    TRY(DEVICE(CreateVertexDeclaration,decl,&bm.shell_eject_layout));
    TRY(DEVICE(CreateVertexShader,(const DWORD*)shell_eject_vs30,&bm.shell_eject_vs));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)shell_eject_ps30,&bm.shell_eject_ps));
    static const BYTE *const blocks[]={shell_eject_col_ao,shell_eject_spc_gls,shell_eject_nml};
    static const UINT sizes[]={sizeof(shell_eject_col_ao),sizeof(shell_eject_spc_gls),sizeof(shell_eject_nml)};
    enum { W=128, ROW=W*4, SIZE=ROW*W };
    for(int i=0;i<3;i++)
        TRY(DEVICE(CreateTexture,W,W,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&bm.shell_eject_tex[i],NULL));
    IDirect3DTexture9 *stage=NULL;
    TRY(DEVICE(CreateTexture,W,W,1,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,NULL));
    BYTE *raw=malloc(SIZE);
    if(!raw) hr=E_OUTOFMEMORY;
    for(int i=0;i<3 && SUCCEEDED(hr);i++) {
        D3DLOCKED_RECT lock;
        if(!pbr_decode(blocks[i],sizes[i],raw,SIZE)) { hr=E_INVALIDARG; break; }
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

static HRESULT pbr_upload_ammo(IDirect3DDevice9 *dev)
{
    static const D3DVERTEXELEMENT9 decl[]={
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()
    };
    HRESULT hr;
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
    void *data;
    TRY(DEVICE(CreateVertexBuffer,sizeof(verts),D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&bm.ammo_vb,NULL));
    TRY(IDirect3DVertexBuffer9_Lock(bm.ammo_vb,0,sizeof(verts),&data,0));
    memcpy(data,verts,sizeof(verts));
    TRY(IDirect3DVertexBuffer9_Unlock(bm.ammo_vb));
    TRY(DEVICE(CreateIndexBuffer,sizeof(idx),D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&bm.ammo_ib,NULL));
    TRY(IDirect3DIndexBuffer9_Lock(bm.ammo_ib,0,sizeof(idx),&data,0));
    memcpy(data,idx,sizeof(idx));
    TRY(IDirect3DIndexBuffer9_Unlock(bm.ammo_ib));
    TRY(DEVICE(CreateVertexDeclaration,decl,&bm.ammo_layout));
    TRY(DEVICE(CreateVertexShader,(const DWORD*)ammo_display_vs30,&bm.ammo_vs));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)ammo_display_ps30,&bm.ammo_ps));
    enum { W=512,H=768 };
    TRY(DEVICE(CreateTexture,W,H,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&bm.ammo,NULL));
    IDirect3DTexture9 *stage=NULL;
    TRY(DEVICE(CreateTexture,W,H,1,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,NULL));
    BYTE *raw=malloc(W*H*2);
    D3DLOCKED_RECT lock;
    if(!raw) hr=E_OUTOFMEMORY;
    else if(!pbr_decode(ammo_display_lz4,sizeof(ammo_display_lz4),raw,W*H*2)) hr=E_INVALIDARG;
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

static HRESULT pbr_chunks(IDirect3DDevice9 *dev,BYTE **scratch)
{
    HRESULT hr;
    const BYTE *encoded[PBR_CHUNKS]={0};
    KMATChunk prior[PBR_CHUNKS];
    UINT capacity=0;
    UINT p=sizeof(KMATHeader)+bm.header.bone_count*sizeof(KMATBone);
    if(bm.header.version>=2) p+=sizeof(bm.variants);
    for(UINT i=0;i<bm.header.chunk_count;i++) {
        KMATChunk c;
        if(bm.size-p<sizeof(c)) return E_INVALIDARG;
        memcpy(&c,bm.data+p,sizeof(c));
        p+=sizeof(c);
        if(c.id!=i||c.comp_size>bm.size-p||!pbr_shape(&c)) return E_INVALIDARG;
        bool texture=i<9||(i>=14&&i<=PBR_RAMP)||(i>=PBR_OPTICS&&i<=PBR_WHITE);
        if(texture && i!=8) {
            // Share immutable 2D resources only after a verified upload in THIS
            // pack. Require identical storage, metadata and every encoded byte.
            UINT prev=0;
            for(;prev<i;prev++) {
                if(!encoded[prev] || (bm.compact && pbr_two_channel(i)!=pbr_two_channel(prev))) continue;
                const KMATChunk *v=&prior[prev];
                if(c.a==v->a && c.b==v->b && c.c==v->c && c.codec==v->codec &&
                   c.raw_size==v->raw_size && c.comp_size==v->comp_size && c.crc32==v->crc32 &&
                   !memcmp(encoded[prev],bm.data+p,c.comp_size)) break;
            }
            if(prev<i) {
                bm.textures[i]=bm.textures[prev];
                IDirect3DBaseTexture9_AddRef(bm.textures[i]);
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
        const DWORD *base=(const DWORD*)(bm.compact?pbr_mat_compact_ps30:pbr_mat_ps30);
        const DWORD *variant=(const DWORD*)(bm.compact?pbr_variant_compact_ps30:pbr_variant_ps30);
        hr=DEVICE(CreatePixelShader,base,&bm.ps[0]);
        if(SUCCEEDED(hr) && bm.header.version>=2)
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
    TRY(DEVICE(CreateVertexShader,(const DWORD*)pbr_skin_vs30,&bm.vs[0]));
    TRY(DEVICE(CreateVertexShader,(const DWORD*)pbr_resolve_vs30,&bm.vs[1]));
    TRY(DEVICE(CreatePixelShader,(const DWORD*)pbr_resolve_ps30,&bm.ps[1]));
    TRY(pbr_upload_ammo(dev));
    TRY(pbr_upload_shell_eject(dev));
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
        if(SUCCEEDED(hr)) hr=IDirect3DTexture9_GetSurfaceLevel(bm.plate,0,&bm.rt);
        if(SUCCEEDED(hr)) hr=DEVICE(CreateDepthStencilSurface,x,y,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&bm.ds,NULL);
        if(SUCCEEDED(hr)) {
            bm.stats.rt_w=x;
            bm.stats.rt_h=y;
            bm.stats.rt_scale=scale;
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

static HRESULT pbr_parts(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,bool resolve,
                         const PBROverrideEnv *e,bool live)
{
    HRESULT hr;
    TRY(DEVICE(SetVertexShader,bm.vs[resolve]));
    UINT skin=s->skin_variant<bm.stats.skin_count?s->skin_variant:0;
    const PBRSurface *surface=&pbr_surfaces[skin];
    if(!resolve) TRY(pbr_bind_surface(dev,s,e,surface,skin,live));
    TRY(DEVICE(SetPixelShader,s->world ? bm.world_ps[skin!=0] : (skin&&!resolve?bm.variant_ps:bm.ps[resolve])));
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
            for(int j=0;j<3;j++) ps[0][j]=a->emission[j]*surface->emission*(edge?s->main_tint_scale*vb:1);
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
            TRY(DEVICE(SetPixelShader,bm.ps[0]));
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

static HRESULT pbr_draw_ammo(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s)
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
    TRY(DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,16,0,10));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,FALSE));
    return DEVICE(SetVertexDeclaration,bm.layout);
}



static HRESULT pbr_draw_shell_eject(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,const PBROverrideEnv *e)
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
        TRY(DEVICE(DrawIndexedPrimitive,D3DPT_TRIANGLELIST,0,0,sizeof(shell_eject_vertices)/sizeof(shell_eject_vertices[0]),
                   0,sizeof(shell_eject_indices)/sizeof(WORD)/3));
    }
    return S_OK;
}

static HRESULT pbr_draw(IDirect3DDevice9 *dev,const PBRFrameSnapshot *s,PBRHost *h,bool live_mode)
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
    static const DWORD states[][2]={
        {D3DRS_ZENABLE,TRUE},{D3DRS_ZWRITEENABLE,TRUE},{D3DRS_ZFUNC,D3DCMP_LESSEQUAL},
        {D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_ALPHABLENDENABLE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE},
        {D3DRS_FOGENABLE,FALSE},{D3DRS_STENCILENABLE,FALSE},{D3DRS_SCISSORTESTENABLE,FALSE},
        {D3DRS_COLORWRITEENABLE,15},{D3DRS_SRGBWRITEENABLE,FALSE},{D3DRS_DEPTHBIAS,0},
        {D3DRS_SLOPESCALEDEPTHBIAS,0},{D3DRS_CLIPPLANEENABLE,0},{D3DRS_FILLMODE,D3DFILL_SOLID},
        {D3DRS_MULTISAMPLEMASK,0xffffffff}
    };
    for(UINT i=0;i<sizeof(states)/sizeof(*states);i++) TRY(DEVICE(SetRenderState,states[i][0],states[i][1]));
    if(s->world) {
        TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    } else TRY(DEVICE(Clear,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
    TRY(DEVICE(SetVertexDeclaration,bm.layout));
    TRY(DEVICE(SetStreamSourceFreq,0,1));
    TRY(DEVICE(SetVertexShaderConstantF,8,e->vp,4));
    TRY(DEVICE(SetVertexShaderConstantF,16,s->bones[0][0],3*s->bone_count));
    TRY(DEVICE(SetVertexShaderConstantF,96,e->light_info[0],20));
    float enabled[4]={e->lights>0,e->lights>1,e->lights>2,e->lights>3};
    TRY(DEVICE(SetVertexShaderConstantF,116,enabled,1));
    TRY(DEVICE(SetPixelShaderConstantF,0,e->eye,1));
    TRY(DEVICE(SetPixelShaderConstantF,1,e->tint,1));
    TRY(DEVICE(SetPixelShaderConstantF,6,e->ambient[0],6));
    TRY(DEVICE(SetPixelShaderConstantF,19,e->axes[0],3));
    TRY(DEVICE(SetPixelShaderConstantF,32,e->native[0],6));
    for(UINT i=0;i<7;i++) TRY(pbr_sampler(dev,i,bm.textures[i+(i>=5)],i==0||i==3||i==4||i==5,false));
    TRY(pbr_sampler(dev,9,h->cube?h->cube:bm.textures[8],h->cube_srgb,false));
    TRY(pbr_sampler(dev,10,bm.textures[8],0,false));
    TRY(pbr_parts(dev,s,false,e,live_mode));
    if(s->world) return S_OK;
    if(s->has_ammo) TRY(pbr_draw_ammo(dev,s));

    TRY(DEVICE(SetDepthStencilSurface,NULL));
    TRY(DEVICE(SetRenderTarget,0,h->rt));
    TRY(DEVICE(SetDepthStencilSurface,h->ds));
    TRY(DEVICE(SetViewport,&h->vp));
    TRY(DEVICE(SetRenderState,D3DRS_ZWRITEENABLE,FALSE));
    TRY(DEVICE(SetRenderState,D3DRS_SRGBWRITEENABLE,TRUE));
    TRY(DEVICE(SetRenderState,D3DRS_DEPTHBIAS,pbr_bits(-.00003f)));
    TRY(DEVICE(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,pbr_bits(-.5f)));
    TRY(pbr_sampler(dev,0,(IDirect3DBaseTexture9*)bm.plate,0,true));
    float x=1.f/h->vp.Width,y=1.f/h->vp.Height;
    float vb=brightness_scale(s->has_brightness,s->vfx_bright_scale);
    float params[3][4]={{1,1,x,y},{.50f*pbr_clamp(vb,0,1.6f),1.25f,1.25f,1.07f},{(float)h->vp.X,(float)h->vp.Y,x,y}};
    TRY(DEVICE(SetPixelShaderConstantF,0,params[0],3));
    TRY(pbr_parts(dev,s,true,e,live_mode));
    return pbr_draw_shell_eject(dev,s,e);
}

long pbr_d3d9_render_override(void *device,const PBRFrameSnapshot *s,const float *view,
                                 const float *projection,const PBROverrideEnv *override)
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
        hr=pbr_draw(dev,s,&h,override==NULL);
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

long pbr_d3d9_render_frame(void *device,const PBRFrameSnapshot *s,const float *view,const float *projection)
{
    return pbr_d3d9_render_override(device,s,view,projection,NULL);
}
