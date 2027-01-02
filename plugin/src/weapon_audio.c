#include "weapon_audio.h"
#include "flatline_gunfire_mixer.h"
#include <string.h>

bool normalize_sample(const char *sample, char *path, size_t capacity)
{
    if (!sample || !path || !capacity) return false;
    sample += strspn(sample, "*#)(@^><~!?");
    size_t n = 0;
    while (sample[n]) {
        if (n == capacity - 1) return false;
        path[n] = sample[n] == '\\' ? '/' : sample[n];
        ++n;
    }
    path[n] = 0;
    return true;
}

bool deploy_sample(const char *path)
{
    return !_stricmp(path, "weapons/rifle_ak47/gunother/rifle_deploy_1.wav") ||
           !_stricmp(path, "AK47.Deploy");
}

bool inspect_sample(const char *path)
{
    return !_stricmp(path, "KanouFlatline.Inspect") || !_stricmp(path, "weapons/apex_flatline_toptier_kanou/inspect_basic_new.wav");
}

bool gun_sample(const char *path)
{
    return !_stricmp(path, "weapons/rifle_ak47/gunfire/rifle_fire_1.wav") ||
           !_stricmp(path, "weapons/rifle_ak47/gunfire/rifle_fire_1_incendiary.wav") ||
           !_stricmp(path, "weapons/apex_flatline_toptier_kanou/gunfire/rifle_fire_2.wav") ||
           !_stricmp(path, "weapons/apex_flatline_toptier_kanou/gunfire/rifle_fire_3.wav");
}

unsigned action_sample(const char *path)
{
    if (deploy_sample(path)) return FL_DEPLOY;
    static const char *const names[][2] = {
        {"AK47.ClipOut", "weapons/rifle_ak47/gunother/rifle_clip_out_1.wav"},
        {"AK47.ClipIn", "weapons/rifle_ak47/gunother/rifle_clip_in_1.wav"},
        {"AK47.ClipLocked", "weapons/rifle_ak47/gunother/rifle_clip_locked_1.wav"},
        {"KanouFlatline.ReloadCharge", "weapons/apex_flatline_toptier_kanou/reload_charge.wav"},
        {"AK47.SlideBack", "weapons/rifle_ak47/gunother/rifle_slideback.wav"},
        {"AK47.SlideForward", "weapons/rifle_ak47/gunother/rifle_slideforward.wav"}
    };
    if (_strnicmp(path,"weapons/",8) && _strnicmp(path,"AK47.",5) && _strnicmp(path,"KanouFlatline.",14)) return 0;
    for (unsigned i=0; i<sizeof(names)/sizeof(names[0]); ++i)
        if (!_stricmp(path,names[i][0]) || !_stricmp(path,names[i][1])) return FL_OUT+i;
    return 0;
}

