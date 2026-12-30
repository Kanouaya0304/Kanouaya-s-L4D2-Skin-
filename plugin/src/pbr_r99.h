#pragma once
#define R99_KMAT_MAGIC "KNR99M04"
enum { R99_KMAT_V1_CHUNKS=45, R99_KMAT_V2_CHUNKS=64, R99_KMAT_CHUNKS=71, R99_SKINS=2 };
enum {
    // 0..44 retain the v1 layout. 45..50: rt01 main (T7 also trans/cut T0 and T1).
    R99_RT01_ALBEDO=45, R99_RT01_NORMAL=46, R99_RT01_GAC=47,
    R99_RT01_SPECULAR=48, R99_RT01_ILM=49, R99_RT01_T7=50,
    // 51..52: G2T T1/T3 and G2 T1/T2. 53..58: Hex T0..T5.
    R99_RT01_G2_T1=51, R99_RT01_G2_T2=52, R99_RT01_G2T_T3=R99_RT01_G2_T2,
    R99_RT01_HEX_T0=53, R99_RT01_HEX_T1=54, R99_RT01_HEX_T2=55,
    R99_RT01_HEX_T3=56, R99_RT01_HEX_T4=57, R99_RT01_HEX_T5=58,
    // 59..63: CAST LOD0 FX meshes, UV1.y carries vertex alpha.
    R99_RT01_GLITCH_BASE=59, R99_RT01_GLITCH_HEX=60, R99_RT01_FRONT_02=61,
    R99_RT01_HEX_BACK=62, R99_RT01_HEX_FRONT=63,
    // 64..70 (v3): 1x Digital Threat (cro_threat_optic) textures + 1P/lens/3P meshes.
    R99_CRO_ALBEDO=64, R99_CRO_NORMAL=65, R99_CRO_GAC=66, R99_CRO_SPECULAR=67,
    R99_CRO_VM_MESH=68, R99_CRO_LENS_MESH=69, R99_CRO_WORLD_MESH=70
};
#include "pbr_d3d9.h"
#include <string.h>

static inline PBRAmmoDisplay r99_ammo_display(const PBRFrameSnapshot *s)
{
    int n=s->ammo_clip<0?0:s->ammo_clip>99?99:s->ammo_clip;
    int cap=s->ammo_max<=0?50:s->ammo_max>99?99:s->ammo_max;
    return (PBRAmmoDisplay){n,5,5*n>3*cap?0:3*n>cap?1:2};
}

// Require fixed V1 offsets before touching any embedded studio model.
// No pointer supplied by the model is followed.
enum { R99_VM_HEADER_BYTES=205780, R99_WORLD_HEADER_BYTES=1992 };
static inline bool r99_model_match(const void *hdr,bool world)
{
    const unsigned char *p=hdr;
    if(!p || memcmp(p,"IDST\061\0\0\0",8)) return false;
    const char *name=world?"w_models/weapons/w_smg_a.mdl":"v_models/v_silenced_smg.mdl";
    if(memcmp(p+12,name,strlen(name)+1)) return false;
    static const uint32_t fields[][3]={
        {8,711419453u,3753125019u},{76,222996,2868},{156,92,1},{160,664,664},
        {232,3,2},{236,205204,1580}
    };
    for(unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);++i)
        if(memcmp(p+fields[i][0],&fields[i][1+world],4)) return false;
    static const uint32_t counts[2][4]={{8864,834,1639,1876},{3066,499,519,0}};
    const unsigned first=world?1612:205252;
    for(unsigned i=0;i<(world?3u:4u);++i)
        if(memcmp(p+first+148*i+80,&counts[world][i],4)) return false;
    return true;
}

bool r99_pbr_pose(PBRFrameSnapshot *s,const float (*bones)[3][4],const float (*panel_local)[3][4],bool world,unsigned optic);
bool r99_pbr_has_cro(void);
void r99_pbr_threat_diag(unsigned *begin_ok,unsigned *skip_sz,unsigned *begin_err,unsigned *lens_drawn,unsigned *lens_threat);
