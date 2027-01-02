static HRESULT draw_batches(IDirect3DDevice9 *dev, const VfxSimInput *sim, float bright, const float vp[16], unsigned *vertices_drawn, bool soft, bool linear)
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
        linear?0:batch->muzzle_cloud_count, linear?0:batch->muzzle_jet_count, linear?0:batch->muzzle_core_count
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
        IDirect3DTexture9 *tex0 = is_muzzle ? renderer.shared_muzzle[pass->texture].texture
                                            : renderer.textures[pass->texture].texture;
        const bool split_plume=linear && i==PASS_PLUME && hdr.plume_ps;
        if(split_plume){
            tex0=hdr.plume[0];
            // The 4x4 scene meter is complete before any VFX are drawn.
            TRY(hdr_tex(dev,4,H_L4));
            TRY(DEVICE(SetSamplerState,1,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP));
            TRY(DEVICE(SetSamplerState,1,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP));
        }
        if(linear && i==PASS_RIBBON)tex0=hdr.arc;
        TRY(DEVICE(SetTexture, 0, (IDirect3DBaseTexture9 *)tex0));
        const unsigned noise = i == PASS_SHELL ? VFX_TEX_FLOW_MAP : VFX_TEX_NOISE_VORONOI;
        TRY(DEVICE(SetTexture, 1, (IDirect3DBaseTexture9 *)(split_plume?hdr.plume[1]:renderer.textures[noise].texture)));
        IDirect3DPixelShader9 *depth_ps = i == PASS_PLUME ? flsoft.plume :
            i == PASS_GLOW ? flsoft.glow : pass->shader == PS_ELECTRIC ? flsoft.electric : NULL;
        if(linear){
            const unsigned shader=i==PASS_SHELL?11:i==PASS_PLUME?9:i==PASS_RIBBON?8:i==PASS_FORK?10:7;
            IDirect3DPixelShader9 *linear_ps=split_plume?hdr.plume_ps:hdr.ps[shader];
            // The shared SDR simulator bakes host-only zoom attenuation into vertex alpha.
            // Keep it for vent glow; only the electrical passes cancel it.
            const float ads=fminf(1.f,fmaxf(0.f,sim->ads_eased));
            const float gain=(i==PASS_FORK)?bright/(1.f-.65f*ads):bright;
            // Undo ADS before nonlinear mask erosion, not after it.
            if(i==PASS_RIBBON)constants[0][3]=1.f/(1.f-.65f*ads);
            const float card[4]={i==PASS_RIBBON?16.f:i==PASS_FORK?3.f:1.f,
                                 i==PASS_RIBBON?0.f:.5f,soft?1.f:0.f,gain};
            constants[0][2]=bright;
            // Shared Flatline display treatment; color and base energy remain skin-specific.
            if(i==PASS_SHELL || i==PASS_GLOW || i==PASS_RIBBON || i==PASS_FORK || split_plume)
                constants[0][1]=1.f;
            if(i==PASS_GLOW || i==PASS_SHELL){
                const FlatlineDisplay display=flatline_display(sim->stage);
                const float lift=display.lift;
                if(i==PASS_SHELL){
                    // B31 dark adaptation only on the steady component of stages 0 and 1.
                    const float base=vfx_shell_base_energy(sim);
                    constants[2][3]=display.adapt_steady ? base : 0.f;
                    constants[3][3]=lift*base;
                }else constants[3][3]=lift;
            }
            if(soft&&i!=PASS_SHELL){
                if(!flsoft_bind(dev,linear_ps))return D3DERR_INVALIDCALL;
            }else{
                TRY(DEVICE(SetPixelShader,linear_ps));
                TRY(hdr_tex(dev,2,H_E0+(hdr.current^1)));
                const float neutral[4]={0,0,0,0};
                TRY(DEVICE(SetPixelShaderConstantF,4,neutral,1));
            }
            TRY(DEVICE(SetPixelShaderConstantF,5,card,1));
        }else if (!soft || !depth_ps || !flsoft_bind(dev, depth_ps)) {
            TRY(DEVICE(SetPixelShader, renderer.ps[pass->shader]));
        }
        TRY(DEVICE(SetPixelShaderConstantF, 0, &constants[0][0], is_muzzle ? 1 : 4));
        if (i == PASS_SHELL && renderer.shell_ib) {
            const unsigned mode = renderer.shell_mode;
            TRY(DEVICE(SetIndices, renderer.shell_ib));
            TRY(DEVICE(DrawIndexedPrimitive, D3DPT_TRIANGLELIST, (INT)first, 0, counts[i],
                       mode ? renderer.shells[0].count : 0, renderer.shells[mode].count / 3));
        } else {
            TRY(DEVICE(DrawPrimitive, D3DPT_TRIANGLELIST, first, counts[i] / 3));
        }
        if(split_plume){
            TRY(DEVICE(SetSamplerState,1,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP));
            TRY(DEVICE(SetSamplerState,1,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP));
        }
        ++renderer.stats.draw_calls;
        first += counts[i];
    }
    *vertices_drawn = total;
    return D3D_OK;
}

// The outer D3DSBT_ALL guard owns pipeline state. Keep the host color/depth pair intact.
static HRESULT draw_flatline(IDirect3DDevice9 *dev,const VfxSimInput *sim,float bright,
                             const float vp[16],unsigned *drawn,bool soft,const D3DVIEWPORT9 *view,bool world)
{
    const VfxSimBatch *b=&renderer.batch;
    IDirect3DSurface9 *host=NULL,*depth=NULL,*other=NULL;
    HRESULT hr=S_FALSE;
    bool changed=false,composited=false;
    D3DSURFACE_DESC desc;
    D3DCAPS9 caps;
    unsigned n=0;
    if(world||!dev->lpVtbl->GetRenderTarget||!dev->lpVtbl->GetDeviceCaps||view->X||view->Y||
       hdr.blocked||bright<=.001f||!(b->glow_count||b->shell_count||b->plume_count||b->ribbon_count||b->fork_count))
        goto cleanup;
    if(FAILED(DEVICE(GetDeviceCaps,&caps))||FAILED(DEVICE(GetRenderTarget,0,&host))||!host||
       FAILED(IDirect3DSurface9_GetDesc(host,&desc))||desc.Width!=view->Width||desc.Height!=view->Height||
       (desc.Format!=D3DFMT_A8R8G8B8&&desc.Format!=D3DFMT_X8R8G8B8&&desc.Format!=D3DFMT_A16B16G16R16F))
        goto cleanup;
    for(unsigned i=1;i<caps.NumSimultaneousRTs;i++){
        HRESULT chk=DEVICE(GetRenderTarget,i,&other);
        if(other|| (FAILED(chk)&&chk!=D3DERR_NOTFOUND))goto cleanup;
    }
    HRESULT got=DEVICE(GetDepthStencilSurface,&depth);
    if(FAILED(got)&&got!=D3DERR_NOTFOUND)goto cleanup;
    if(!hdr.ps[0]||desc.Width!=hdr.desc.Width||desc.Height!=hdr.desc.Height||
       desc.Format!=hdr.desc.Format||desc.MultiSampleType!=hdr.desc.MultiSampleType||
       desc.MultiSampleQuality!=hdr.desc.MultiSampleQuality){
        hr=hdr_alloc(dev,&desc);
        if(FAILED(hr))goto cleanup;
    }
    changed=true;
    hr=hdr_begin(dev,host,depth,view);
    if(SUCCEEDED(hr))hr=draw_batches(dev,sim,bright,vp,&n,soft,true);
    if(SUCCEEDED(hr))hr=hdr_finish(dev,host,depth);
    composited=SUCCEEDED(hr);
cleanup:
    if(changed){
        HRESULT rt=DEVICE(SetRenderTarget,0,host);
        HRESULT ds=hdr.ms&&depth?DEVICE(SetDepthStencilSurface,depth):D3D_OK;
        HRESULT vs=DEVICE(SetViewport,view);
        if(FAILED(rt)||FAILED(ds)||FAILED(vs)){
            renderer.stats.consecutive_errors=ERROR_LIMIT-1;
            hr=FAILED(rt)?rt:FAILED(ds)?ds:vs;
            RELEASE(IDirect3DSurface9,depth);
            RELEASE(IDirect3DSurface9,host);
            return hr;
        }
    }
    RELEASE(IDirect3DSurface9,other);
    RELEASE(IDirect3DSurface9,depth);
    RELEASE(IDirect3DSurface9,host);
    if(FAILED(hr)){
        // Never retry a failed allocation/draw on every frame.
        hdr_release();hdr.blocked=true;
        OutputDebugStringA("Flatline B17: HDR unavailable, using direct rendering until reset.\n");
        if(changed){
            HRESULT restore=IDirect3DStateBlock9_Apply(renderer.state_block);
            if(FAILED(restore))return restore;
        }
    }
    if(!composited)return draw_batches(dev,sim,bright,vp,drawn,soft,false);
    *drawn=n;
    if(!b->muzzle_cloud_count&&!b->muzzle_jet_count&&!b->muzzle_core_count)return D3D_OK;
    unsigned muzzle=0;
    hr=draw_batches(dev,sim,0,vp,&muzzle,false,false);
    *drawn+=muzzle;
    return hr;
}
