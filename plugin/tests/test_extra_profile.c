#include "weapon_runtime.h"
#include "weapon_events.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    const WeaponId id = weapon_from_view("RIG.MDL");
    assert(id == WEAPON_FIXTURE && weapon_event_number(987) == id);
    assert(weapon_death_event("weapon_fixture") == id);
    assert(weapon_boss_event(NULL,-1,id,false,false) == id);
    assert(weapon_boss_event("unknown",987,id,false,false) == WEAPON_NONE);
    assert(weapon_boss_event(NULL,999,id,false,false) == WEAPON_NONE);
    const WeaponProfile *p = weapon_profile(id);
    assert(p && p->deploy == 88 && p->deploy_layer == 89);
    assert(weapon_motion_sequence(p,91) && !weapon_motion_sequence(p,92));
    assert(!weapon_motion_sequence(NULL,91));
    WeaponRuntime rt = {0};
    rt.weapons[id].evo.score = 17;
    for (WeaponId a=WEAPON_NONE; a<WEAPON_COUNT; ++a)
        for (WeaponId b=WEAPON_NONE; b<WEAPON_COUNT; ++b)
            for (WeaponId cue=WEAPON_NONE; cue<WEAPON_COUNT; ++cue) {
                rt.active = a;
                WeaponTransition t = weapon_transition(&rt,b,cue);
                bool reset = a!=b && (a>=WEAPON_R99 || b>=WEAPON_R99);
                assert(rt.active==b && t.reset_view==reset);
                assert(t.stop_audio==(reset && (b==WEAPON_NONE || cue!=b)));
                assert(rt.weapons[id].evo.score==17 && !rt.weapons[WEAPON_R99].evo.score);
            }
    WeaponTransition invalid=weapon_transition(&rt,WEAPON_COUNT,WEAPON_NONE);
    assert(rt.active==WEAPON_NONE && invalid.reset_view && invalid.stop_audio);
    puts("PASS extra profile: identity, events, motion, 64 transitions and invalid ID");
    return 0;
}
