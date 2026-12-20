#ifndef FL_KMAT_FORMAT_H
#define FL_KMAT_FORMAT_H
#include <stdint.h>
#include <stddef.h>
#define KMAT_MAGIC "KNMAT001"
enum { KMAT_VERSION=3,PBR_SKINS=4,PBR_CHUNKS=49,PBR_OPTICS=36,PBR_WHITE=46,PBR_OPTIC_MESH=47,PBR_RAMP=31,PBR_ALT_MESH=32,PBR_MAX_BONES=24,PBR_ALWAYS=0,PBR_IRON_SIGHT_ONLY=1,
       PBR_RAW=0,PBR_LZ4=1,PBR_TEXTURES=9,PBR_PARTS=5 };
enum KMATTexture { PBR_TEX_ALBEDO, PBR_TEX_NORMAL, PBR_TEX_GAC, PBR_TEX_SPECULAR, PBR_TEX_EMISSIVE_MAIN, PBR_TEX_EMISSIVE_PISTON, PBR_TEX_MULTIPLY, PBR_TEX_DISTORTION, PBR_CUBE_OUTDOOR };
typedef struct { float angle,scale[2],center[2],speed[2]; } KMATTransform;
typedef struct { KMATTransform flow,warp; float distortion[2],fade[3],albedo[3],emission[3]; } KMATMaterial;
typedef struct { char magic[8]; uint32_t version,bone_count,chunk_count,body_crc32; KMATMaterial material[2]; } KMATHeader;
typedef struct { char name[32]; float poseToBone[3][4]; uint32_t mdl_index; } KMATBone;
typedef struct { float pos[3],normal[3],uv[2],tangent[4],flow_uv[2]; uint8_t bone_idx[4]; float bone_wt[2]; } KMATVertex;
/* LE: header, bones, then (v2+) 3 pairs of KMATMaterial, then interleaved chunks.
   v1 = rt03 only (14 chunks); v2 adds rt01/main/rt02 in menu order.
   14..28 = 3 x [albedo, normal, GAC+iridescence mask, specular, emissive].
   29..30 = direction/stretch A/B, 31 = sRGB ramp row, 32..35 = UV1 versions of 10..13.
   v3 adds 36..45: 1x/2x [base,slope,GAC,F0,emission], 46 white, 47..48 frames.
   ids 0..8: a=side b=mips c=srgb; BGRA8 except id8 RGBA16F mip-major +X,-X,+Y,-Y,+Z,-Z.
   ids 9..13: a=vertices b=indices c=material | flags<<8; vertex array then uint32 indices.
   body CRC covers everything after header. Chunk CRC covers decoded bytes. */
typedef struct { uint32_t id,a,b,c,codec,raw_size,comp_size,crc32; } KMATChunk;
_Static_assert(sizeof(KMATVertex)==68 && offsetof(KMATVertex,uv)==24 && offsetof(KMATVertex,tangent)==32 &&
 offsetof(KMATVertex,flow_uv)==48 && offsetof(KMATVertex,bone_idx)==56 && offsetof(KMATVertex,bone_wt)==60,"vertex ABI");
_Static_assert(sizeof(KMATHeader)==224 && sizeof(KMATMaterial)==100 && sizeof(KMATBone)==84 && sizeof(KMATChunk)==32,"pack ABI");
#endif
