#include "weapon_registry.h"
#include <stdint.h>
#include <string.h>

#include "ads_state.h"

static const int ak_motion[] = {
    VM_SEQ_IDLE, VM_SEQ_FIRE, VM_SEQ_FIRE_LAYER, VM_SEQ_FIRE_VAR1,
    VM_SEQ_FIRE_VAR1_LAYER, VM_SEQ_FIRE_VAR2, VM_SEQ_FIRE_VAR2_LAYER
};
static const int smg_motion[] = {
    R99_SEQ_IDLE, R99_SEQ_FIRE, R99_SEQ_FIRE_LAYER, R99_SEQ_FIRE_VAR1, R99_SEQ_FIRE_VAR1_LAYER
};
#define MOTION(ids) ids, sizeof(ids) / sizeof((ids)[0])
static const WeaponProfile profiles[WEAPON_COUNT] = {
    [WEAPON_FLATLINE] = {WEAPON_FLATLINE, 26, "CRifle_AK47", "models/v_models/v_rifle_ak47.mdl",
                         "ak47", "平行步枪最高段位", L"\\kanouaya_flatline.ini",
                         true, ADS_VM_DEPLOY, ADS_VM_DEPLOY_LAYER, MOTION(ak_motion)},
    [WEAPON_R99] = {WEAPON_R99, 7, "CSMG_Silenced", "models/v_models/v_silenced_smg.mdl",
                    "smg_silenced", "R-99派对终结者", L"\\kanouaya_r99.ini",
                    false, R99_SEQ_DEPLOY, R99_SEQ_DEPLOY_LAYER, MOTION(smg_motion)},
#ifdef TEST_EXTRA_PROFILE
#include "extra_profile.inl"
#endif
};

const WeaponProfile *weapon_profile(WeaponId id)
{
    return id > WEAPON_NONE && id < WEAPON_COUNT && profiles[id].id == id ? profiles + id : NULL;
}

bool weapon_motion_sequence(const WeaponProfile *profile, int seq)
{
    if (!profile) return false;
    if (seq < 0) return true;
    for (size_t i=0; i<profile->motion_count; ++i)
        if (seq == profile->motion[i]) return true;
    return false;
}

// Candidate only. Class and actual loaded studio header must still match.
WeaponId weapon_from_view(const char *name)
{
    if (name) for (unsigned i=1; i<WEAPON_COUNT; ++i) {
        const WeaponProfile *p = weapon_profile((WeaponId)i);
        if (p && !_stricmp(name, strrchr(p->view_path, '/') + 1)) return p->id;
    }
    return WEAPON_NONE;
}

bool flatline_header_match(const void *header, bool world)
{
    const unsigned char *h = header;
    const char *name = world ? "w_models/weapons/w_rifle_ak47.mdl" : "v_models/v_rifle_ak47.mdl";
    static const uint32_t fields[][3] = {
        {0,0x54534449,0x54534449}, {4,49,49}, {8,2878524923u,4182231042u},
        {76,345972,3452}, {156,86,1}, {160,664,664}, {188,47,1},
        {204,14,8}, {224,4,4}, {232,5,3}, {236,325784,1588}
    };
    for (unsigned i=0; i<sizeof(fields)/sizeof(fields[0]); ++i)
        if (memcmp(h+fields[i][0], &fields[i][1+world], 4)) return false;
    return !memcmp(h+12,name,strlen(name)+1);
}
