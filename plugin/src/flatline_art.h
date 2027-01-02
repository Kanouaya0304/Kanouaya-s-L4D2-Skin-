#pragma once
#include "vfx_sim.h"

// B33: independent skin rows; identical palettes may be shared by pointer.
typedef struct {
    const VfxPalette *normal, *max;
    float energy[4];
    float surge, plume_offset, arc_offset;
    bool plain;
} FlatlineArt;

static const VfxPalette rt03 = {
        {174,125,255}, {158,107,255}, {171,107,255}, {174,125,255}, {213,125,255}, {152,125,255}
    };
static const VfxPalette rt01 = {
        {115,255,234}, {115,255,234}, {115,255,234}, {115,255,234}, {115,255,234}, {252,241,121}
    };
static const VfxPalette warm[2] = {
        {{255,184,115}, {255,164,57}, {255,132,57}, {255,132,57}, {255,132,57}, {151,202,255}},
        {{255,184,115}, {255,182,96}, {255,132,57}, {255,132,57}, {255,132,57}, {151,202,255}}
    };

static inline const FlatlineArt *flatline_art(const VfxSimInput *in)
{
    static const FlatlineArt skins[] = {
        {&rt03,&rt03,{1,1.7f,2.5f,3},2.f,-.6f,.5f,false},
        {&rt01,&rt01,{.5f,.75f,1,1},2.f,-.6f,.5f,false},
        {warm,warm+1,{.5f,1,.6f,1},2.f,-.5f,1.5f,true},
        {warm,warm+1,{.5f,1,.6f,1},2.f,-.5f,1.5f,true}
    };
    return &skins[in->skin_variant < sizeof skins / sizeof *skins ? in->skin_variant : 0];
}

typedef struct { bool adapt_steady; float lift; } FlatlineDisplay;
static inline FlatlineDisplay flatline_display(unsigned stage)
{
    static const FlatlineDisplay stages[] = {
        {true,0.f}, {true,0.f}, {false,0.f}, {false,.15f}
    };
    return stage < 4 ? stages[stage] : (FlatlineDisplay){0};
}
