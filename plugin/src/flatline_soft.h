// Private, frame-local Flatline effect depth input. Called under the render owner's lock.
// The FP16 weapon plate retains its coverage alpha. RT1 stores clip.w directly;
// the weapon and particles use the same projection, so no hardware-Z inversion.
#include "flatline_soft_cso.h"

typedef struct {
    IDirect3DTexture9 *texture;
    IDirect3DSurface9 *target;
    IDirect3DVertexShader9 *vs;
    IDirect3DPixelShader9 *body[2], *plume, *glow, *electric;
    bool unavailable, ready;
    D3DVIEWPORT9 viewport;
    float vp[16];
} FlatSoft;
static FlatSoft flsoft;

static void flsoft_release(void)
{
    RELEASE(IDirect3DSurface9,flsoft.target);
    RELEASE(IDirect3DTexture9,flsoft.texture);
    RELEASE(IDirect3DVertexShader9,flsoft.vs);
    RELEASE(IDirect3DPixelShader9,flsoft.body[0]);
    RELEASE(IDirect3DPixelShader9,flsoft.body[1]);
    RELEASE(IDirect3DPixelShader9,flsoft.plume);
    RELEASE(IDirect3DPixelShader9,flsoft.glow);
    RELEASE(IDirect3DPixelShader9,flsoft.electric);
    memset(&flsoft,0,sizeof(flsoft));
}

static void flsoft_disable(void)
{
    flsoft_release();
    flsoft.unavailable=true;
    OutputDebugStringA("Flatline: optional weapon depth unavailable; using standard plume until target reset.\n");
}

static bool flsoft_create(IDirect3DDevice9 *dev,UINT w,UINT h,bool compact)
{
    D3DCAPS9 caps={0};
    if(!dev->lpVtbl->GetDeviceCaps || !dev->lpVtbl->GetRenderTarget ||
       FAILED(DEVICE(GetDeviceCaps,&caps)) || caps.NumSimultaneousRTs<2) return false;
    D3DFORMAT fmt=(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS)
        ? D3DFMT_R32F : D3DFMT_A16B16G16R16F;
    if(FAILED(DEVICE(CreateTexture,w,h,1,D3DUSAGE_RENDERTARGET,fmt,D3DPOOL_DEFAULT,&flsoft.texture,NULL)) ||
       !flsoft.texture || FAILED(IDirect3DTexture9_GetSurfaceLevel(flsoft.texture,0,&flsoft.target)) ||
       !flsoft.target || FAILED(DEVICE(CreateVertexShader,(const DWORD*)fl_depth_vs,&flsoft.vs)) ||
       !flsoft.vs || FAILED(DEVICE(CreatePixelShader,(const DWORD*)fl_soft_ps,&flsoft.plume)) ||
       !flsoft.plume || FAILED(DEVICE(CreatePixelShader,(const DWORD*)fl_soft_glow_ps,&flsoft.glow)) ||
       !flsoft.glow) return false;
    // An unsupported arc shader must not disable existing soft particles.
    if(FAILED(DEVICE(CreatePixelShader,(const DWORD*)fl_electric_depth_ps,&flsoft.electric)) ||
       !flsoft.electric) {
        RELEASE(IDirect3DPixelShader9,flsoft.electric);
        OutputDebugStringA("Flatline: using standard arcs until target reset.\n");
    }
    const unsigned char *const ps[2][2]={{fl_depth_ps_0_0,fl_depth_ps_0_1},{fl_depth_ps_1_0,fl_depth_ps_1_1}};
    for(unsigned i=0;i<2;i++)
        if(FAILED(DEVICE(CreatePixelShader,(const DWORD*)ps[compact][i],&flsoft.body[i])) ||
           !flsoft.body[i]) return false;
    return true;
}

static bool flsoft_begin(IDirect3DDevice9 *dev,UINT w,UINT h,bool compact)
{
    if(flsoft.unavailable) return false;
    if(!flsoft.target && !flsoft_create(dev,w,h,compact)) {
        flsoft_disable();
        return false;
    }
    // Do not take ownership of a host MRT. RT bindings are not in D3DSBT_ALL.
    IDirect3DSurface9 *other=NULL;
    HRESULT hr=DEVICE(GetRenderTarget,1,&other);
    if(other) { RELEASE(IDirect3DSurface9,other); return false; }
    if(FAILED(hr) && hr!=D3DERR_NOTFOUND) return false;
    if(FAILED(DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE1,15)) ||
       FAILED(DEVICE(SetRenderTarget,1,flsoft.target))) {
        flsoft_disable();
        return false;
    }
    return true;
}

static bool flsoft_matches(const D3DVIEWPORT9 *v,const float *vp)
{
    const D3DVIEWPORT9 *p=&flsoft.viewport;
    return flsoft.ready && v->Width && v->Height && v->X==p->X && v->Y==p->Y &&
           v->Width==p->Width && v->Height==p->Height && !memcmp(vp,flsoft.vp,sizeof(flsoft.vp));
}

static bool flsoft_bind(IDirect3DDevice9 *dev,IDirect3DPixelShader9 *shader)
{
    const D3DVIEWPORT9 *v=&flsoft.viewport;
    const float uv[4]={(float)v->X,(float)v->Y,1.f/v->Width,1.f/v->Height};
    return SUCCEEDED(DEVICE(SetSamplerState,2,D3DSAMP_MINFILTER,D3DTEXF_POINT)) &&
           SUCCEEDED(DEVICE(SetSamplerState,2,D3DSAMP_MAGFILTER,D3DTEXF_POINT)) &&
           SUCCEEDED(DEVICE(SetSamplerState,2,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
           SUCCEEDED(DEVICE(SetSamplerState,2,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP)) &&
           SUCCEEDED(DEVICE(SetSamplerState,2,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP)) &&
           SUCCEEDED(DEVICE(SetSamplerState,2,D3DSAMP_SRGBTEXTURE,FALSE)) &&
           SUCCEEDED(DEVICE(SetPixelShaderConstantF,4,uv,1)) &&
           SUCCEEDED(DEVICE(SetTexture,2,(IDirect3DBaseTexture9*)flsoft.texture)) &&
           SUCCEEDED(DEVICE(SetPixelShader,shader));
}
