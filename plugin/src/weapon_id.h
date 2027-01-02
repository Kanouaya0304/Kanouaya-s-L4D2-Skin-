#pragma once

// Internal identity, not the engine weapon number, skin index or menu bit.
typedef enum {
    WEAPON_NONE = 0,
    WEAPON_FLATLINE,
    WEAPON_R99,
#ifdef TEST_EXTRA_PROFILE
    WEAPON_FIXTURE,
#endif
    WEAPON_COUNT
} WeaponId;
