static HRESULT ensure_r99_draw(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    TRY(ensure_particle_stream(dev));
    if (!renderer.state_block)
        TRY(DEVICE(CreateStateBlock, D3DSBT_ALL, &renderer.state_block));
    if (!renderer.ps[PS_MUZZLE])
        TRY(DEVICE(CreatePixelShader, (const DWORD *)vfx_muzzle_ps30_cso, &renderer.ps[PS_MUZZLE]));
    if (!renderer.r99_smoke_ps)
        TRY(DEVICE(CreatePixelShader, (const DWORD *)r99_muzzle_smoke_ps30_cso, &renderer.r99_smoke_ps));
    TRY(ensure_shared_muzzle(dev));
    if (!renderer.shared_muzzle[R99_MUZZLE_TEX_SMOKE].texture)
        TRY(create_r99_muzzle_texture(dev, R99_MUZZLE_TEX_SMOKE));
    return D3D_OK;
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
        TRY(DEVICE(SetTexture, 0, (IDirect3DBaseTexture9 *)renderer.shared_muzzle[tex_idx[i]].texture));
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
