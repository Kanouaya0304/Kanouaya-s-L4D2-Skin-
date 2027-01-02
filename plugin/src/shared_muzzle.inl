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
        renderer.shared_muzzle[index] = (VfxTexture){tex, fallback};
    return hr;
}

static HRESULT ensure_shared_muzzle(IDirect3DDevice9 *dev)
{
    HRESULT hr;
    // Both guns use finger/base/spark. Smoke belongs exclusively to R99.
    for (unsigned i = 0; i < R99_MUZZLE_TEX_SMOKE; ++i)
        if (!renderer.shared_muzzle[i].texture)
            TRY(create_r99_muzzle_texture(dev, i));
    return D3D_OK;
}
