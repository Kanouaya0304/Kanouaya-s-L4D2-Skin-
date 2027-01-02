#include "weapon_runtime.h"
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#define COBJMACROS
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

// Idle shares only the neutral view history, never weapon ownership.
static WeaponId view_owner(WeaponId id)
{
    const WeaponProfile *p = weapon_profile(id);
    return p && !p->neutral_view ? id : WEAPON_NONE;
}

WeaponTransition weapon_transition(WeaponRuntime *rt, WeaponId next, WeaponId dispatched)
{
    if (!weapon_profile(next)) next = WEAPON_NONE;
    const WeaponId before = rt->active;
    rt->active = next;
    if (view_owner(before) == view_owner(next)) return (WeaponTransition){0};
    return (WeaponTransition){true, next == WEAPON_NONE || next != dispatched};
}

bool weapon_save(const WeaponRuntime *rt, WeaponId id)
{
    if (!weapon_profile(id)) return false;
    const WeaponState *state = &rt->weapons[id];
    const wchar_t *path = state->path;
    wchar_t temporary[PLUGIN_PATH_SIZE];
    if (!path[0] ||
        swprintf(temporary, PLUGIN_PATH_SIZE, L"%ls.tmp", path) < 0)
        return false;
    if (ads_config_save_ini(id, &state->config, temporary) &&
        MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temporary);
    log_line("cannot persist %ls", path);
    return false;
}

EvoRules weapon_rules(WeaponId weapon)
{
    const EvoRules rules = {ads_config_evo_pts_get(weapon, ADS_EVO_TIER), ads_config_evo_pts_get(weapon, ADS_EVO_COMMON),
                            ads_config_evo_pts_get(weapon, ADS_EVO_SPECIAL), ads_config_evo_pts_get(weapon, ADS_EVO_BOSS),
                            ads_config_evo_max_stage_fx_get(weapon)};
    return rules;
}

void weapon_defaults(WeaponRuntime *rt)
{
    for (WeaponId id=WEAPON_FLATLINE; id<WEAPON_COUNT; ++id) {
        ads_config_defaults(id,&rt->weapons[id].config);
        evo_reset_score(&rt->weapons[id].evo);
    }
}

void weapon_load(WeaponRuntime *rt, const wchar_t *dir)
{
    for (WeaponId id=WEAPON_FLATLINE; id<WEAPON_COUNT; ++id) {
        WeaponState *s = &rt->weapons[id];
        const WeaponProfile *profile = weapon_profile(id);
        if (!profile || swprintf(s->path,PLUGIN_PATH_SIZE,L"%ls%ls",dir,profile->ini) < 0) {
            s->path[0]=0;
            log_line("Invalid config path for slot %d", id);
            continue;
        }
        if (ads_config_load_ini(id,&s->config,s->path)) continue;
        if (id == WEAPON_FLATLINE) {
            wchar_t legacy[PLUGIN_PATH_SIZE];
            if (swprintf(legacy,PLUGIN_PATH_SIZE,L"%ls\\flatline_evo_config.ini",dir) > 0)
                ads_config_load_ini(id,&s->config,legacy);
        } else if (GetFileAttributesW(s->path)==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND) {
            weapon_save(rt,id);
        }
    }
}

void weapon_sync_stage(WeaponRuntime *rt, WeaponId weapon)
{
    EvoState *e = &rt->weapons[weapon].evo;
    e->start_max = ads_chapter_options(weapon)->start_max;
    evo_sync_tier_pts(e, ads_config_evo_pts_get(weapon, ADS_EVO_TIER));
    evo_tick(e, 0.f);
}
