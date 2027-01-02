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
