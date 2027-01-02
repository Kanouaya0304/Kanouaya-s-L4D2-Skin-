#pragma once
#include "weapon_registry.h"
bool weapon_event_matches(WeaponId id, const char *weapon);
WeaponId weapon_event_number(int number);
WeaponId weapon_death_event(const char *name);
WeaponId weapon_boss_event(const char *name, int number, WeaponId held, bool prior_flatline, bool prior_r99);
