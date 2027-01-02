#pragma once
#include "weapon_id.h"
#include <stdbool.h>
#include <stddef.h>
typedef struct {
    WeaponId id;
    int event_number;
    const char *network_class, *view_path, *event_token, *title;
    const wchar_t *ini;
    bool neutral_view;
    int deploy, deploy_layer;
    const int *motion;
    size_t motion_count;
} WeaponProfile;
bool weapon_motion_sequence(const WeaponProfile *profile, int seq);
const WeaponProfile *weapon_profile(WeaponId id);
WeaponId weapon_from_view(const char *name);
bool flatline_header_match(const void *header, bool world);
