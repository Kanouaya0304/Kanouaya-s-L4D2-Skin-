// Private D3D9 resources, owned by vfx_d3d9 under the renderer lock.
// A state block does not restore RT0 or depth. The caller retains both until cleanup.
#pragma once
#include "fl_arc_mips.h"
#include "fl_plume_mips.h"
enum { H_SCENE,H_LIGHT,H_L16,H_L4,H_E0,H_E1,H_B,H_TMP,H_W,H_TMPW,H_LUT,H_N };
typedef struct {
    IDirect3DTexture9 *tex;
    IDirect3DSurface9 *rt;
    UINT w,h;
} HdrSurface;
static struct {
    HdrSurface targets[H_N];
    IDirect3DTexture9 *arc;
    IDirect3DTexture9 *plume[2];
    IDirect3DPixelShader9 *plume_ps;
    IDirect3DSurface9 *ms;
    IDirect3DPixelShader9 *ps[13];
    D3DSURFACE_DESC desc;
    float kernel[11][4];
    unsigned current;
    bool valid,blocked;
} hdr;
static void hdr_release_plume(void)
{
    RELEASE(IDirect3DPixelShader9,hdr.plume_ps);
    for(unsigned i=0;i<2;i++) RELEASE(IDirect3DTexture9,hdr.plume[i]);
}
static void hdr_release(void)
{
    hdr_release_plume();
    for(unsigned i=0;i<H_N;i++){
        RELEASE(IDirect3DSurface9,hdr.targets[i].rt);
        RELEASE(IDirect3DTexture9,hdr.targets[i].tex);
    }
    RELEASE(IDirect3DTexture9,hdr.arc);
    RELEASE(IDirect3DSurface9,hdr.ms);
    for(unsigned i=0;i<13;i++) RELEASE(IDirect3DPixelShader9,hdr.ps[i]);
    memset(&hdr,0,sizeof hdr);
}
// Upload once per HDR allocation; no per-frame conversion. A8R8G8B8
// avoids depending on filterable A8L8 or managed resources under D3D9Ex.
static HRESULT hdr_upload_arc(IDirect3DDevice9 *dev)
{
    IDirect3DTexture9 *upload=NULL;
    HRESULT hr;
    TRY(DEVICE(CreateTexture,128,512,10,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&upload,NULL));
    size_t at=0;
    for(UINT i=0;i<10;i++){
        UINT w=i<8?128u>>i:1u,h=512u>>i;
        D3DLOCKED_RECT r;
        hr=IDirect3DTexture9_LockRect(upload,i,&r,NULL,0);
        if(FAILED(hr)) break;
        if(!r.pBits||r.Pitch<(INT)(w*4)||at+2*w*h>sizeof arc_la)hr=E_FAIL;
        else for(UINT y=0;y<h;y++){
            DWORD *row=(DWORD*)((BYTE*)r.pBits+y*r.Pitch);
            for(UINT x=0;x<w;x++,at+=2)
                row[x]=((DWORD)arc_la[at+1]<<24)|((DWORD)arc_la[at]*0x10101u);
        }
        HRESULT unlocked=IDirect3DTexture9_UnlockRect(upload,i);
        if(SUCCEEDED(hr))hr=unlocked;
        if(FAILED(hr))break;
    }
    if(SUCCEEDED(hr)&&at!=sizeof arc_la)hr=E_FAIL;
    if(SUCCEEDED(hr))hr=DEVICE(CreateTexture,128,512,10,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&hdr.arc,NULL);
    if(SUCCEEDED(hr))hr=DEVICE(UpdateTexture,(IDirect3DBaseTexture9*)upload,(IDirect3DBaseTexture9*)hdr.arc);
    RELEASE(IDirect3DTexture9,upload);
    return hr;
}
// Optional only: failure must not take down the accepted HDR ribbon.
static HRESULT hdr_plume_resources(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    size_t at=0;
    for(unsigned layer=0;layer<2;layer++){
        IDirect3DTexture9 *staging=NULL;
        TRY(DEVICE(CreateTexture,256,256,9,0,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&staging,NULL));
        for(UINT level=0;level<9;level++){
            UINT w=256u>>level;
            D3DLOCKED_RECT r;
            hr=IDirect3DTexture9_LockRect(staging,level,&r,NULL,0);
            if(FAILED(hr))break;
            if(!r.pBits||r.Pitch<(INT)(w*4)||at+4*w*w>sizeof plume_bgra)hr=E_FAIL;
            else for(UINT y=0;y<w;y++,at+=4*w)
                memcpy((BYTE*)r.pBits+y*r.Pitch,plume_bgra+at,4*w);
            HRESULT unlock=IDirect3DTexture9_UnlockRect(staging,level);
            if(SUCCEEDED(hr))hr=unlock;
            if(FAILED(hr))break;
        }
        if(SUCCEEDED(hr))hr=DEVICE(CreateTexture,256,256,9,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&hdr.plume[layer],NULL);
        if(SUCCEEDED(hr))hr=DEVICE(UpdateTexture,(IDirect3DBaseTexture9*)staging,(IDirect3DBaseTexture9*)hdr.plume[layer]);
        RELEASE(IDirect3DTexture9,staging);
        if(FAILED(hr))return hr;
    }
    if(at!=sizeof plume_bgra)return E_FAIL;
    return DEVICE(CreatePixelShader,(const DWORD*)flplume,&hdr.plume_ps);
}
static void hdr_init_plume(IDirect3DDevice9 *dev)
{
    if(FAILED(hdr_plume_resources(dev))){
        hdr_release_plume();
        OutputDebugStringA("Flatline B18: plume atlas fallback until HDR reset.\n");
    }
}
static HRESULT hdr_alloc(IDirect3DDevice9 *dev,const D3DSURFACE_DESC *d)
{
    HRESULT hr;
    hdr_release();
    hdr.desc=*d;
    TRY(hdr_upload_arc(dev));
    const unsigned char *const code[]={flpost0,flpost1,flpost2,flpost3,flpost4,flpost5,flpost6,
                                      flcard0,flcard1,flcard2,flcard3,flhdrshell,flpost7};
    for(unsigned i=0;i<13;i++)
        TRY(DEVICE(CreatePixelShader,(const DWORD*)code[i],&hdr.ps[i]));
    for(unsigned i=0;i<H_N;i++){
        HdrSurface *s=hdr.targets+i;
        s->w=d->Width;s->h=d->Height;
        if(i==H_LUT){s->w=1089;s->h=33;}
        else if(i>=H_B){
            unsigned div=i>=H_W?16:4;
            s->w=(s->w+div-1)/div;s->h=(s->h+div-1)/div;
        }else if(i>=H_L16)s->w=s->h=i==H_L16?16:i==H_L4?4:1;
        TRY(DEVICE(CreateTexture,s->w,s->h,1,D3DUSAGE_RENDERTARGET,
            i==H_SCENE?d->Format:D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&s->tex,NULL));
        TRY(IDirect3DTexture9_GetSurfaceLevel(s->tex,0,&s->rt));
    }
    if(d->MultiSampleType)
        TRY(DEVICE(CreateRenderTarget,d->Width,d->Height,D3DFMT_A16B16G16R16F,
                                d->MultiSampleType,d->MultiSampleQuality,FALSE,&hdr.ms,NULL));
    unsigned n=(18*d->Height+540)/1080;
    if(n>40)return D3DERR_NOTAVAILABLE;
    float norm=1;
    hdr.kernel[0][0]=1;
    for(unsigned j=1;j<=n/2;j++){
        float x=8.f*j/(n+1),w=expf(-.5f*x*x);
        unsigned slot=(j+1)/2;
        hdr.kernel[slot][0]+=w;
        hdr.kernel[slot][1]+=w*j;
        norm+=2*w;
    }
    for(unsigned j=0;j<11;j++){
        float *p=hdr.kernel[j];
        if(p[0]>0)p[1]/=p[0];
        p[0]/=norm;
    }
    hdr_init_plume(dev);
    return D3D_OK;
}
static HRESULT hdr_tex(IDirect3DDevice9 *dev,unsigned unit,unsigned id)
{
    return DEVICE(SetTexture,unit,id<H_N?(IDirect3DBaseTexture9*)hdr.targets[id].tex:NULL);
}
static HRESULT hdr_screen(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    const DWORD rs[][2]={{D3DRS_ZENABLE,FALSE},{D3DRS_ZWRITEENABLE,FALSE},{D3DRS_STENCILENABLE,FALSE},
        {D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_ALPHABLENDENABLE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE},
        {D3DRS_SRGBWRITEENABLE,FALSE},{D3DRS_COLORWRITEENABLE,15},{D3DRS_SCISSORTESTENABLE,FALSE},
        {D3DRS_FOGENABLE,FALSE},{D3DRS_CLIPPLANEENABLE,0},{D3DRS_FILLMODE,D3DFILL_SOLID},
        {D3DRS_SEPARATEALPHABLENDENABLE,FALSE},{D3DRS_MULTISAMPLEMASK,0xffffffff}};
    for(unsigned i=0;i<sizeof(rs)/sizeof(rs[0]);i++)TRY(DEVICE(SetRenderState,rs[i][0],rs[i][1]));
    TRY(DEVICE(SetVertexShader,NULL));
    TRY(DEVICE(SetStreamSourceFreq,0,1));
    TRY(DEVICE(SetFVF,D3DFVF_XYZRHW|D3DFVF_TEX1));
    for(unsigned i=0;i<=5;i++){
        TRY(hdr_tex(dev,i,H_N));
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_SRGBTEXTURE,FALSE));
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_MINFILTER,D3DTEXF_LINEAR));
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR));
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_MIPFILTER,D3DTEXF_NONE));
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP));
        TRY(DEVICE(SetSamplerState,i,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP));
    }
    return D3D_OK;
}
static HRESULT hdr_pass(IDirect3DDevice9 *dev,unsigned shader,unsigned src,unsigned dst,
                        IDirect3DSurface9 *host,bool vertical)
{
    HRESULT hr;
    const HdrSurface *from=&hdr.targets[src];
    const UINT w=host?hdr.desc.Width:hdr.targets[dst].w,h=host?hdr.desc.Height:hdr.targets[dst].h;
    const float c[8]={vertical?0.f:1.f/from->w,shader==5&&!vertical?0.f:1.f/from->h,
        hdr.desc.Format==D3DFMT_A16B16G16R16F?0.f:1.f,hdr.valid?0.f:1.f,1,1,0,0};
    const float quad[4][6]={{-.5f,-.5f,0,1,0,0},{w-.5f,-.5f,0,1,1,0},
                            {-.5f,h-.5f,0,1,0,1},{w-.5f,h-.5f,0,1,1,1}};
    TRY(hdr_tex(dev,0,H_N));
    TRY(DEVICE(SetRenderTarget,0,host?host:hdr.targets[dst].rt));
    TRY(hdr_tex(dev,0,src));
    TRY(DEVICE(SetPixelShaderConstantF,0,c,2));
    TRY(DEVICE(SetPixelShader,hdr.ps[shader]));
    return DEVICE(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,quad,sizeof quad[0]);
}
static HRESULT hdr_begin(IDirect3DDevice9 *dev,IDirect3DSurface9 *host,IDirect3DSurface9 *depth,
                         const D3DVIEWPORT9 *vp)
{
    HRESULT hr;
    TRY(DEVICE(StretchRect,host,NULL,hdr.targets[H_SCENE].rt,NULL,D3DTEXF_NONE));
    if(hdr.ms&&depth)TRY(DEVICE(SetDepthStencilSurface,NULL));
    TRY(hdr_screen(dev));
    if(!hdr.valid)TRY(hdr_pass(dev,12,H_SCENE,H_LUT,NULL,false));
    TRY(hdr_pass(dev,0,H_SCENE,H_L16,NULL,false));
    TRY(hdr_pass(dev,1,H_L16,H_L4,NULL,false));
    TRY(hdr_tex(dev,1,hdr.valid?H_E0+hdr.current:H_L4));
    TRY(hdr_pass(dev,2,H_L4,H_E0+(hdr.current^1),NULL,false));
    TRY(DEVICE(SetRenderTarget,0,hdr.ms?hdr.ms:hdr.targets[H_LIGHT].rt));
    if(hdr.ms&&depth)TRY(DEVICE(SetDepthStencilSurface,depth));
    TRY(DEVICE(SetViewport,vp));
    TRY(DEVICE(Clear,0,NULL,D3DCLEAR_TARGET,0,1,0));
    TRY(hdr_tex(dev,3,H_E0+(hdr.current^1)));
    return D3D_OK;
}
static HRESULT hdr_finish(IDirect3DDevice9 *dev,IDirect3DSurface9 *host,IDirect3DSurface9 *depth)
{
    HRESULT hr;
    if(hdr.ms){
        TRY(DEVICE(SetRenderTarget,0,host));
        TRY(DEVICE(StretchRect,hdr.ms,NULL,hdr.targets[H_LIGHT].rt,NULL,D3DTEXF_NONE));
        if(depth)TRY(DEVICE(SetDepthStencilSurface,NULL));
    }
    TRY(hdr_screen(dev));
    TRY(hdr_tex(dev,3,H_E0+(hdr.current^1)));
    TRY(DEVICE(SetPixelShaderConstantF,2,&hdr.kernel[0][0],11));
    TRY(hdr_pass(dev,3,H_LIGHT,H_B,NULL,false));
    TRY(hdr_pass(dev,5,H_B,H_TMP,NULL,false));
    TRY(hdr_pass(dev,5,H_TMP,H_B,NULL,true));
    TRY(hdr_pass(dev,4,H_B,H_W,NULL,false));
    TRY(hdr_pass(dev,5,H_W,H_TMPW,NULL,false));
    TRY(hdr_pass(dev,5,H_TMPW,H_W,NULL,true));
    TRY(DEVICE(SetRenderTarget,0,host));
    if(hdr.ms&&depth)TRY(DEVICE(SetDepthStencilSurface,depth));
    TRY(hdr_tex(dev,1,H_B));
    TRY(hdr_tex(dev,2,H_W));
    TRY(hdr_tex(dev,4,H_SCENE));
    TRY(hdr_tex(dev,5,H_LUT));
    TRY(DEVICE(SetRenderState,D3DRS_COLORWRITEENABLE,7));
    TRY(DEVICE(SetRenderState,D3DRS_SRCBLEND,D3DBLEND_ONE));
    TRY(DEVICE(SetRenderState,D3DRS_DESTBLEND,D3DBLEND_ONE));
    TRY(DEVICE(SetRenderState,D3DRS_BLENDOP,D3DBLENDOP_ADD));
    TRY(DEVICE(SetRenderState,D3DRS_ALPHABLENDENABLE,TRUE));
    TRY(hdr_pass(dev,6,H_LIGHT,H_N,host,false));
    hdr.current^=1;hdr.valid=true;
    return D3D_OK;
}
