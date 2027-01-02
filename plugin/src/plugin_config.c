#include "ads_state.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { KEY_MBUTTON = 0x04, KEY_XBUTTON1 = 0x05, KEY_XBUTTON2 = 0x06, KEY_MENU = 0x12 };
const int ads_keys[ADS_KEY_COUNT] = {KEY_XBUTTON2, KEY_XBUTTON1, KEY_MBUTTON, 'V', KEY_MENU, 'C'};
const int optic_keys[ADS_KEY_COUNT] = {KEY_XBUTTON1, KEY_XBUTTON2, 'B', 'T', 'N', KEY_MBUTTON};

const unsigned ads_evo_options[ADS_EVO_FIELDS][ADS_EVO_OPTIONS] = {
    {10, 20, 30, 40}, {1, 2, 3, 4}, {1, 3, 5, 10}, {3, 5, 10, ADS_EVO_BOSS_INSTANT}
};
static const unsigned default_pts[ADS_EVO_FIELDS] = {20, 1, 5, 20};

typedef struct {
    unsigned evo_pts[ADS_EVO_FIELDS];
    int dark_bright_pct, vfx_bright_pct, evo_volume_pct, preset_id, volume_pct, threat_mode;
    bool max_stage_fx, independent, low_ammo_cue_setting;
    bool sprint_anim_setting, crouch_anim_setting, kill_feedback_setting;
    ChapterOptions chapters;
} WeaponSettings;

enum { R99_DEFAULT_VFX_PCT = 100 };
static WeaponSettings slots[WEAPON_COUNT] = {
    [WEAPON_FLATLINE] = {{20,1,5,20}, 100,100,100,1,100,R99_THREAT_OFF, true,true,true, true,true,true, {0}},
    [WEAPON_R99] = {{20,1,5,20}, 100,R99_DEFAULT_VFX_PCT,100,1,100,R99_THREAT_ALL, false,true,true, true,true,false, {0}}
};

// The smallest step is also the minimum numeric value. Boss 0 is a separate mode.
const AdsPointRange ads_point_ranges[ADS_EVO_FIELDS] = {
    [ADS_EVO_TIER] = {5, 10, 100},
    [ADS_EVO_COMMON] = {1, 0, 10},
    [ADS_EVO_SPECIAL] = {1, 5, 50},
    [ADS_EVO_BOSS] = {1, 5, 100}
};

static unsigned valid_points(unsigned field, unsigned value)
{
    const AdsPointRange *range = &ads_point_ranges[field];
    if (field == ADS_EVO_BOSS && value == ADS_EVO_BOSS_INSTANT)
        return value;
    if (value && value <= (unsigned)range->limit && value % (unsigned)range->step == 0)
        return value;
    return default_pts[field];
}

unsigned ads_config_evo_pts_get(WeaponId weapon, unsigned field) { return slots[weapon].evo_pts[field]; }
void ads_config_evo_pts_set(WeaponId weapon, unsigned field, unsigned value) { slots[weapon].evo_pts[field] = valid_points(field, value); }
bool ads_config_evo_max_stage_fx_get(WeaponId weapon) { return slots[weapon].max_stage_fx; }
void ads_config_evo_max_stage_fx_set(WeaponId weapon, bool enabled) { slots[weapon].max_stage_fx = enabled; }
static int quantize_appearance(long value);
int ads_config_dark_bright_pct_get(WeaponId weapon) { return slots[weapon].dark_bright_pct; }
void ads_config_dark_bright_pct_set(WeaponId weapon, int pct) { slots[weapon].dark_bright_pct = quantize_appearance(pct); }
int ads_config_vfx_bright_pct_get(WeaponId weapon) { return slots[weapon].vfx_bright_pct; }
void ads_config_vfx_bright_pct_set(WeaponId weapon, int pct) { slots[weapon].vfx_bright_pct = quantize_appearance(pct); }
bool ads_config_indep_gunfire_get(WeaponId weapon) { return slots[weapon].independent; }
void ads_config_indep_gunfire_set(WeaponId weapon, bool enabled) { slots[weapon].independent = enabled; }
int ads_config_gunfire_preset_get(WeaponId weapon) { return slots[weapon].preset_id; }
void ads_config_gunfire_preset_set(WeaponId weapon, int p) { slots[weapon].preset_id = p >= 0 && p <= 2 ? p : 1; }
int ads_config_evo_vol_pct_get(WeaponId weapon) { return slots[weapon].evo_volume_pct; }
void ads_config_evo_vol_pct_set(WeaponId weapon, int pct)
{
    slots[weapon].evo_volume_pct = (pct == 0 || (pct >= 60 && pct <= 130 && pct % 10 == 0)) ? pct : 100;
}
int ads_config_gunfire_vol_pct_get(WeaponId weapon) { return slots[weapon].volume_pct; }
void ads_config_gunfire_vol_pct_set(WeaponId weapon, int v) { slots[weapon].volume_pct = v >= 60 && v <= 140 && v % 10 == 0 ? v : 100; }
int ads_config_threat_mode_get(WeaponId weapon) { return slots[weapon].threat_mode; }
void ads_config_threat_mode_set(WeaponId weapon, int mode)
{
    slots[weapon].threat_mode = (mode >= 0 && mode < R99_THREAT_MODES) ? mode : R99_THREAT_ALL;
}

ChapterOptions *ads_chapter_options(WeaponId weapon) { return &slots[weapon].chapters; }

bool ads_r99_rotate_skin(WeaponId weapon, AdsConfig *cfg,unsigned skin_count)
{
    ChapterOptions *opt=ads_chapter_options(weapon);
    if(!(weapon == WEAPON_R99) || !opt->random_skin || skin_count<2) return false;
    // A two-entry shuffle bag has exactly one non-repeating choice.
    cfg->skin_variant=cfg->skin_variant==1?0:1;
    if(opt->skins_used==3) opt->skins_used=0;
    opt->skins_used|=1u<<cfg->skin_variant;
    return true;
}

bool ads_config_low_ammo_cue_get(WeaponId weapon) { return slots[weapon].low_ammo_cue_setting; }
void ads_config_low_ammo_cue_set(WeaponId weapon, bool enabled) { slots[weapon].low_ammo_cue_setting = enabled; }
void ads_config_low_ammo_cue_reset_default(WeaponId weapon) { slots[weapon].low_ammo_cue_setting = true; }
bool ads_config_sprint_anim_get(WeaponId weapon) { return slots[weapon].sprint_anim_setting; }
void ads_config_sprint_anim_set(WeaponId weapon, bool enabled) { slots[weapon].sprint_anim_setting = enabled; }
bool ads_config_crouch_anim_get(WeaponId weapon) { return slots[weapon].crouch_anim_setting; }
void ads_config_crouch_anim_set(WeaponId weapon, bool enabled) { slots[weapon].crouch_anim_setting = enabled; }
bool ads_config_kill_feedback_get(WeaponId weapon) { return slots[weapon].kill_feedback_setting; }
void ads_config_kill_feedback_set(WeaponId weapon, bool enabled) { slots[weapon].kill_feedback_setting = enabled; }

static void config_fields_defaults(WeaponId weapon, AdsConfig *cfg)
{
    *cfg = (AdsConfig){.weapon=weapon, .optic = (weapon == WEAPON_R99) ? 1 : 0, .ads_vk = KEY_XBUTTON2, .optic_vk = KEY_XBUTTON1,
                       .skin_variant = 0, .metal_pct = 100, .gloss_pct = 100,
                       .fov_zoom = true, .one_kill_evo = false, .tactical_reload = true};
}

void ads_config_defaults(WeaponId weapon, AdsConfig *cfg)
{
    config_fields_defaults(weapon, cfg);
    slots[weapon].chapters = (ChapterOptions){0};
    ads_config_low_ammo_cue_reset_default(weapon);
    slots[weapon].sprint_anim_setting = true;
    slots[weapon].crouch_anim_setting = true;
    slots[weapon].kill_feedback_setting = !(weapon == WEAPON_R99);
    slots[weapon].independent = true;
    memcpy(slots[weapon].evo_pts, default_pts, sizeof(slots[weapon].evo_pts));
    slots[weapon].max_stage_fx = !(weapon == WEAPON_R99);
    slots[weapon].preset_id = 1;
    slots[weapon].volume_pct = 100;
    slots[weapon].threat_mode = (weapon == WEAPON_R99) ? R99_THREAT_ALL : R99_THREAT_OFF;
    slots[weapon].dark_bright_pct = 100;
    slots[weapon].vfx_bright_pct = (weapon == WEAPON_R99) ? R99_DEFAULT_VFX_PCT : 100;
    slots[weapon].evo_volume_pct = 100;
}

static FILE *open_ini(const wchar_t *path, bool write)
{
    if (!path)
        return NULL;
#ifdef _WIN32
    // The Windows CRT opener preserves Unicode paths. Parsing uses standard C stdio.
    return _wfopen(path, write ? L"wb" : L"rb");
#else
    char narrow[4096];
    const size_t count = wcstombs(narrow, path, sizeof(narrow));
    return count < sizeof(narrow) ? fopen(narrow, write ? "wb" : "rb") : NULL;
#endif
}

static bool valid_key(long value, const int keys[ADS_KEY_COUNT])
{
    for (unsigned i = 0; i < ADS_KEY_COUNT; ++i)
        if (keys[i] == value)
            return true;
    return false;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s))
        ++s;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1]))
        *--end = '\0';
    return s;
}

static int clamp_appearance(long value, int max)
{
    return value < 0 ? 0 : value > max ? max : (int)value;
}

static int quantize_appearance(long value)
{
    const int pct = value < ADS_APPEARANCE_MIN_PCT ? ADS_APPEARANCE_MIN_PCT
                  : value > ADS_APPEARANCE_MAX_PCT ? ADS_APPEARANCE_MAX_PCT : (int)value;
    return (pct - ADS_APPEARANCE_MIN_PCT + ADS_APPEARANCE_STEP_PCT / 2) / ADS_APPEARANCE_STEP_PCT *
           ADS_APPEARANCE_STEP_PCT + ADS_APPEARANCE_MIN_PCT;
}

bool ads_config_load_ini(WeaponId weapon, AdsConfig *cfg, const wchar_t *path)
{
    if (weapon <= WEAPON_NONE || weapon >= WEAPON_COUNT) return false;
    FILE *file = open_ini(path, false);
    if (!file)
        return false;
    AdsConfig parsed;
    ChapterOptions options = {0};
    config_fields_defaults(weapon, &parsed);
    bool parsed_low_ammo = true, parsed_max = !(weapon == WEAPON_R99);
    bool parsed_sprint = true, parsed_crouch = true, parsed_kill_fb = !(weapon == WEAPON_R99);
    bool legacy_r99_indep_off = false;
    unsigned points[ADS_EVO_FIELDS];
    memcpy(points, default_pts, sizeof(points));
    long dark = 100, vfx = (weapon == WEAPON_R99) ? R99_DEFAULT_VFX_PCT : 100;
    int preset = 1, volume = 100, evo_volume = 100;
    int threat_mode = (weapon == WEAPON_R99) ? R99_THREAT_ALL : R99_THREAT_OFF;
    char line[256];
    bool first = true;
    while (fgets(line, sizeof(line), file)) {
        const bool bom = first && !strncmp(line, "\xef\xbb\xbf", 3);
        first = false;
        if (!strchr(line, '\n') && !feof(file)) {
            int ch;
            do { ch = fgetc(file); } while (ch != '\n' && ch != EOF);
            continue;
        }
        char *name = trim(line + (bom ? 3 : 0));
        char *value = strchr(name, '=');
        if (!value || *name == ';' || *name == '#' || *name == '[')
            continue;
        *value++ = '\0';
        name = trim(name);
        char *comment = strpbrk(value, ";#");
        if (comment)
            *comment = '\0';
        value = trim(value);
        // Legacy setting: D3D9 is now the only backend.
        if (!strcmp(name, "vfx_backend") || !strcmp(name, "gunfire_preset"))
            continue;
        if (!strcmp(name, "indep_gunfire")) {
            if ((weapon == WEAPON_R99) && !strcmp(value, "0")) legacy_r99_indep_off = true;
            continue;
        }
        char *end;
        errno = 0;
        const long n = strtol(value, &end, 0);
        if (end == value || *end || errno == ERANGE)
            continue;
        if (!strcmp(name, "optic") && n >= 0 && n < ADS_OPTIC_COUNT)
            parsed.optic = (int)n;
        else if (!strcmp(name, "ads_vk") && valid_key(n, ads_keys))
            parsed.ads_vk = (int)n;
        else if (!strcmp(name, "optic_vk") && valid_key(n, optic_keys))
            parsed.optic_vk = (int)n;
        else if (!strcmp(name, "ads_toggle") && (n == 0 || n == 1))
            parsed.ads_toggle = n != 0;
        else if (!strcmp(name, "fov_zoom") && (n == 0 || n == 1))
            parsed.fov_zoom = n != 0;
        else if (!strcmp(name, "one_kill_evo") && (n == 0 || n == 1))
            parsed.one_kill_evo = n != 0;
        else if (!strcmp(name, "tactical_reload") && (n == 0 || n == 1))
            parsed.tactical_reload = n != 0;
        else if (!strcmp(name, "low_ammo_cue") && (n == 0 || n == 1))
            parsed_low_ammo = n != 0;
        else if (!strcmp(name, "sprint_anim") && (n == 0 || n == 1))
            parsed_sprint = n != 0;
        else if (!strcmp(name, "crouch_anim") && (n == 0 || n == 1))
            parsed_crouch = n != 0;
        else if (!strcmp(name, "kill_feedback") && (n == 0 || n == 1))
            parsed_kill_fb = n != 0;
        else if (!strcmp(name, "evo_max_stage_fx") && (n == 0 || n == 1))
            parsed_max = n != 0;
        else if (!strcmp(name, "evo_tier_pts"))
            points[ADS_EVO_TIER] = valid_points(ADS_EVO_TIER, n);
        else if (!strcmp(name, "evo_common_pts"))
            points[ADS_EVO_COMMON] = valid_points(ADS_EVO_COMMON, n);
        else if (!strcmp(name, "evo_special_pts"))
            points[ADS_EVO_SPECIAL] = valid_points(ADS_EVO_SPECIAL, n);
        else if (!strcmp(name, "evo_boss_pts"))
            points[ADS_EVO_BOSS] = valid_points(ADS_EVO_BOSS, n);
        else if (!strcmp(name, "gunfire_sound"))
            preset = n;
        else if (!strcmp(name, "gunfire_vol_pct"))
            volume = n;
        else if (!strcmp(name, "evo_vol_pct"))
            evo_volume = n;
        else if (!strcmp(name, "dark_bright_pct"))
            dark = n;
        else if (!strcmp(name, "vfx_bright_pct"))
            vfx = n;
        else if (!strcmp(name, "evo_start_max") && (n == 0 || n == 1))
            options.start_max = n;
        else if (!strcmp(name, "random_skin") && (n == 0 || n == 1))
            options.random_skin = n;
        else if (!strcmp(name, "skins_used") && n >= 0 && n <= ((weapon == WEAPON_R99)?3:15))
            options.skins_used = (unsigned)n;
        else if (!strcmp(name, "skin_variant"))
            parsed.skin_variant = (weapon == WEAPON_R99) ? (n == 1) : clamp_appearance(n, 3);
        else if (!strcmp(name, "metallic_pct") || ((weapon == WEAPON_R99) && !strcmp(name, "metal_pct")))
            parsed.metal_pct = quantize_appearance(n);
        else if (!strcmp(name, "gloss_pct"))
            parsed.gloss_pct = quantize_appearance(n);
        else if ((weapon == WEAPON_R99) && !strcmp(name, "threat_highlight_mode") && n >= 0 && n < R99_THREAT_MODES)
            threat_mode = (int)n;
    }
    const bool read_ok = !ferror(file);
    if (fclose(file) || !read_ok)
        return false;
    *cfg = parsed;
    if (!options.random_skin || !(options.skins_used & (1u << parsed.skin_variant)))
        options.skins_used = 0;
    slots[weapon].chapters = options;
    /* Auto-migrate V1 R-99 INI (where indep_gunfire=0 was written before gunfire existed). */
    if (legacy_r99_indep_off && !parsed_low_ammo) parsed_low_ammo = true;
    slots[weapon].low_ammo_cue_setting = parsed_low_ammo;
    slots[weapon].sprint_anim_setting = parsed_sprint;
    slots[weapon].crouch_anim_setting = parsed_crouch;
    slots[weapon].kill_feedback_setting = parsed_kill_fb;
    slots[weapon].independent = true;
    memcpy(slots[weapon].evo_pts, points, sizeof(points));
    slots[weapon].max_stage_fx = parsed_max;
    ads_config_gunfire_preset_set(weapon, preset);
    ads_config_gunfire_vol_pct_set(weapon, volume);
    ads_config_evo_vol_pct_set(weapon, evo_volume);
    slots[weapon].dark_bright_pct = quantize_appearance(dark);
    slots[weapon].vfx_bright_pct = quantize_appearance(vfx);
    slots[weapon].threat_mode = threat_mode;
    return true;
}

bool ads_config_save_ini(WeaponId weapon, const AdsConfig *cfg, const wchar_t *path)
{
    if (weapon <= WEAPON_NONE || weapon >= WEAPON_COUNT || cfg->optic < 0 || cfg->optic >= ADS_OPTIC_COUNT ||
        !valid_key(cfg->ads_vk, ads_keys) || !valid_key(cfg->optic_vk, optic_keys))
        return false;
    FILE *file = open_ini(path, true);
    if (!file)
        return false;
    const bool written = fprintf(file, "[%s]\noptic=%d\nads_vk=%d\noptic_vk=%d\n"
                                 "ads_toggle=%d\nfov_zoom=%d\none_kill_evo=%d\ntactical_reload=%d\n"
                                 "skin_variant=%d\nmetallic_pct=%d\ngloss_pct=%d\nlow_ammo_cue=%d\n"
                                 "indep_gunfire=%d\ngunfire_sound=%d\ngunfire_vol_pct=%d\nevo_vol_pct=%d\ndark_bright_pct=%d\nvfx_bright_pct=%d\n"
                                 "evo_tier_pts=%u\nevo_common_pts=%u\nevo_special_pts=%u\nevo_boss_pts=%u\nevo_max_stage_fx=%d\n"
                                 "sprint_anim=%d\ncrouch_anim=%d\nkill_feedback=%d\nevo_start_max=%d\nrandom_skin=%d\nskins_used=%u\n",
                                 (weapon == WEAPON_R99) ? "kanouaya_r99" : "kanouaya_flatline", cfg->optic, cfg->ads_vk, cfg->optic_vk,
                                 cfg->ads_toggle, cfg->fov_zoom, cfg->one_kill_evo, cfg->tactical_reload,
                                 (weapon == WEAPON_R99) ? (cfg->skin_variant == 1) : clamp_appearance(cfg->skin_variant, 3), quantize_appearance(cfg->metal_pct),
                                 quantize_appearance(cfg->gloss_pct), slots[weapon].low_ammo_cue_setting,
                                 slots[weapon].independent, slots[weapon].preset_id, slots[weapon].volume_pct, slots[weapon].evo_volume_pct, slots[weapon].dark_bright_pct, slots[weapon].vfx_bright_pct,
                                 slots[weapon].evo_pts[ADS_EVO_TIER], slots[weapon].evo_pts[ADS_EVO_COMMON], slots[weapon].evo_pts[ADS_EVO_SPECIAL],
                                 slots[weapon].evo_pts[ADS_EVO_BOSS], slots[weapon].max_stage_fx,
                                 slots[weapon].sprint_anim_setting, slots[weapon].crouch_anim_setting, slots[weapon].kill_feedback_setting, slots[weapon].chapters.start_max,
                                 slots[weapon].chapters.random_skin, slots[weapon].chapters.skins_used) >= 0 &&
                                 (!(weapon == WEAPON_R99) || fprintf(file, "threat_highlight_mode=%d\n", slots[weapon].threat_mode) >= 0);
    return fclose(file) == 0 && written;
}
