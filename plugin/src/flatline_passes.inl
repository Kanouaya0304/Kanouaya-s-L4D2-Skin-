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
    [PASS_RIBBON] = {VFX_TEX_ARC_RIBBON, PS_ELECTRIC, D3DTADDRESS_CLAMP, 3.075f, 0.0f,
                     {{1.0f, 0.97f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 0}, {0.52f, 0.26f, 1.0f, 0.0f}}},
    [PASS_FORK] = {VFX_TEX_FORK_ATLAS, PS_ELECTRIC, D3DTADDRESS_CLAMP, 1.95f, 0.0f,
                   {{1.0f, 0.97f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 0}, {0.56f, 0.28f, 1.0f, 0.0f}}},
    [PASS_MUZZLE_CLOUD] = {R99_MUZZLE_TEX_BASE,   PS_MUZZLE, D3DTADDRESS_CLAMP, 1.45f, 0.0f, {{0}}},
    [PASS_MUZZLE_JET]   = {R99_MUZZLE_TEX_FINGER, PS_MUZZLE, D3DTADDRESS_CLAMP, 1.50f, 0.0f, {{0}}},
    [PASS_MUZZLE_CORE]  = {R99_MUZZLE_TEX_SPARK,  PS_MUZZLE, D3DTADDRESS_CLAMP, 0.65f, 0.0f, {{0}}}
};
