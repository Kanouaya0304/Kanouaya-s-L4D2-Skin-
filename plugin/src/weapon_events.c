#include "weapon_events.h"
#include <string.h>

// Event hints never confer ownership.
bool weapon_event_matches(WeaponId id, const char *weapon)
{
    const WeaponProfile *p = weapon_profile(id);
    if (!p || !weapon) return false;
    const size_t len = strlen(p->event_token);
    for (; *weapon; ++weapon)
        if (!_strnicmp(weapon,p->event_token,len)) return true;
    return false;
}

WeaponId weapon_event_number(int number)
{
    for (unsigned i=1; i<WEAPON_COUNT; ++i) {
        const WeaponProfile *p = weapon_profile((WeaponId)i);
        if (p && p->event_number == number) return p->id;
    }
    return WEAPON_NONE;
}

WeaponId weapon_death_event(const char *name)
{
    // Preserve the native event's tie-break for compound names.
    if (weapon_event_matches(WEAPON_R99,name)) return WEAPON_R99;
    for (WeaponId id=WEAPON_FLATLINE; id<WEAPON_COUNT; ++id)
        if (id!=WEAPON_R99 && weapon_event_matches(id,name)) return id;
    return WEAPON_NONE;
}

WeaponId weapon_boss_event(const char *name, int number, WeaponId held, bool prior_flatline, bool prior_r99)
{
    // Retail boss reports may omit the killing weapon. Never override a
    // present but unsupported name or number with a held-weapon guess.
    if (name && *name) {
        if (weapon_event_matches(WEAPON_FLATLINE,name)) return WEAPON_FLATLINE;
        return weapon_death_event(name);
    }
    if (number >= 0) return weapon_event_number(number);
    if (prior_flatline || held == WEAPON_FLATLINE) return WEAPON_FLATLINE;
    if (prior_r99 || held == WEAPON_R99) return WEAPON_R99;
    if (weapon_profile(held)) return held;
    return WEAPON_NONE;
}
