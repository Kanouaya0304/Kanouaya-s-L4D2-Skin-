#pragma once
#include "weapon_registry.h"
#include "plugin_log.h"
#include "ads_state.h"
#include "evo_state.h"

typedef struct {
    AdsConfig config;
    EvoState evo;
    EvoWaiting waiting;
    wchar_t path[PLUGIN_PATH_SIZE];
} WeaponState;

typedef struct {
    WeaponState weapons[WEAPON_COUNT];
    WeaponId active;
} WeaponRuntime;

typedef struct { bool reset_view, stop_audio; } WeaponTransition;
WeaponTransition weapon_transition(WeaponRuntime *rt, WeaponId next, WeaponId dispatched);
bool weapon_save(const WeaponRuntime *rt, WeaponId id);
EvoRules weapon_rules(WeaponId weapon);
void weapon_defaults(WeaponRuntime *rt);
void weapon_load(WeaponRuntime *rt, const wchar_t *dir);
void weapon_sync_stage(WeaponRuntime *rt, WeaponId weapon);
