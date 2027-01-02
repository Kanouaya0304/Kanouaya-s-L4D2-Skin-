#include "plugin_menu.h"
#include <stdio.h>
#include <stdarg.h>
#include <inttypes.h>
#include <string.h>

static _Thread_local char hud_menu[8192];
const int evo_vol_options[] = {0, 60, 70, 80, 90, 100, 110, 120, 130};
static const char *const gun_presets[] = {"01 自然微调", "02 灵动变调", "03 六变体丰富"};
const char *const skin_labels[] = {"最高段位", "散热器", "重金属", "过热"};
static const char *const point_labels[] = {"进化积分", "小丧尸积分", "特感积分", "Tank/女巫积分"};

const char *const r99_skins[] = {"派对终结者","击杀快乐"};
static const char *const r99_optics_ui[ADS_OPTIC_COUNT] = {"机瞄","1x 经典红点","1x 数字化威胁"};
static const char *const r99_threat_ui[R99_THREAT_MODES] = {"关闭","全部感染者","仅特感与Boss"};

int point_delta(unsigned field, unsigned slot)
{
    const AdsPointRange *range = &ads_point_ranges[field];
    const int step = slot < 2 ? range->step : range->large_step;
    return slot % 2 ? -step : step;
}

static const char *point_label(char buf[16], unsigned value)
{
    if (value == ADS_EVO_BOSS_INSTANT)
        return "直接进化";
    snprintf(buf, 16, "%u 分", value);
    return buf;
}
static const char *const optic_names[ADS_OPTIC_COUNT] = {
    "原配机瞄 (1.15x)", "1x 红点 (1.25x)", "2x HCOG (1.65x)"
};
static const char *const ads_key_names[ADS_KEY_COUNT] = {"Mouse5", "Mouse4", "中键", "V", "Alt", "C"};
static const char *const optic_key_names[ADS_KEY_COUNT] = {"Mouse4", "Mouse5", "B", "T", "N", "中键"};

static unsigned key_index(int key, const int keys[ADS_KEY_COUNT])
{
    for (unsigned i = 0; i < ADS_KEY_COUNT; ++i)
        if (keys[i] == key)
            return i;
    return 0;
}

static bool menu_append(size_t *used, const char *format, ...)
{
    const size_t remaining = sizeof(hud_menu) - *used;
    va_list args;
    va_start(args, format);
    const int count = vsnprintf(hud_menu + *used, remaining, format, args);
    va_end(args);
    if (count < 0 || (size_t)count >= remaining)
        return false;
    *used += (size_t)count;
    return true;
}

static bool menu_action(const MenuView *v, size_t *used, unsigned action, const char *format, ...)
{
    char label[128];
    va_list args;
    va_start(args, format);
    const int count = vsnprintf(label, sizeof(label), format, args);
    va_end(args);
    return count >= 0 && (size_t)count < sizeof(label) &&
           menu_append(used, "\t\"%s\" { \"callback\" \"0x%X\" \"user_data\" \"0x%X\" }\n",
                       label, (unsigned)(uintptr_t)v->callback, action | ((v->weapon == WEAPON_R99) ? R99_MENU_FLAG : 0));
}

static bool menu_choices(const MenuView *v, size_t *used, const char *const names[], unsigned count, unsigned selected, unsigned base)
{
    for (unsigned i = 0; i < count; ++i)
        if (!menu_action(v, used, base + i, "%s%s", names[i], i == selected ? "（当前）" : ""))
            return false;
    return true;
}

static const char *volume_label(char text[16], int pct)
{
    if (!pct) return "关闭";
    snprintf(text, 16, "%d%%", pct);
    return text;
}

static bool menu_appearance_presets(const MenuView *v, size_t *used, int selected, unsigned base)
{
    for (unsigned i = 0; i < HUD_APPEARANCE_PRESET_COUNT; ++i) {
        const int pct = ADS_APPEARANCE_MIN_PCT + (int)i * ADS_APPEARANCE_STEP_PCT;
        if (!menu_action(v, used, base + i, "%d%%%s", pct, pct == selected ? "（当前）" : ""))
            return false;
    }
    return true;
}

const char *menu_format(const MenuView *v, HudMenu page, bool refresh, const char *notice)
{
    const bool r99 = (v->weapon == WEAPON_R99);
    const EvoState *s = &v->state->evo;
    const AdsConfig *cfg = &v->state->config;
    char heading[128], volume[16];
    const char *page_title = heading;
    switch (page) {
    case MENU_ROOT:       page_title = v->title; break;
    case MENU_FLATLINE:   page_title = r99 ? weapon_profile(WEAPON_R99)->title : weapon_profile(WEAPON_FLATLINE)->title; break;
    case MENU_APPEARANCE: page_title = "外观"; break;
    case MENU_RECOLOR:    page_title = "换色"; break;
    case MENU_ADS_KEY:
        snprintf(heading, sizeof(heading), "开镜热键：%s", ads_key_names[key_index(cfg->ads_vk, ads_keys)]);
        break;
    case MENU_OPTIC_KEY:
        snprintf(heading, sizeof(heading), "切镜热键：%s", optic_key_names[key_index(cfg->optic_vk, optic_keys)]);
        break;
    case MENU_GUN_PRESET:
        snprintf(heading, sizeof(heading), "枪声音效：%s", gun_presets[ads_config_gunfire_preset_get(v->weapon)]);
        break;
    case MENU_GUN_VOLUME:
        snprintf(heading, sizeof(heading), "独立枪声音量：%d%%", ads_config_gunfire_vol_pct_get(v->weapon));
        break;
    case MENU_EVO_VOLUME:
        snprintf(heading, sizeof(heading), "进化音效音量：%s", volume_label(volume, ads_config_evo_vol_pct_get(v->weapon)));
        break;
    case MENU_MISC:       page_title = "杂项"; break;
    case MENU_METAL:      snprintf(heading, sizeof(heading), "金属度：%d%%", cfg->metal_pct); break;
    case MENU_GLOSS:      snprintf(heading, sizeof(heading), "高光度：%d%%", cfg->gloss_pct); break;
    case MENU_DARK_BRIGHT: snprintf(heading, sizeof(heading), "暗处亮度：%d%%", ads_config_dark_bright_pct_get(v->weapon)); break;
    case MENU_VFX_BRIGHT:  snprintf(heading, sizeof(heading), "特效亮度：%d%%", ads_config_vfx_bright_pct_get(v->weapon)); break;
    case MENU_OPTIC:      snprintf(heading, sizeof(heading), "瞄具 · 当前：%s", (r99 ? r99_optics_ui : optic_names)[cfg->optic]); break;
    case MENU_EVO:
        snprintf(heading, sizeof(heading), "进化 · 阶段 %u | 积分 %" PRIu64 " | Encore %" PRIu64,
                 s->stage, s->score, s->encore_count);
        if (s->stage >= EVO_MAX_STAGE && !ads_config_evo_max_stage_fx_get(v->weapon))
            snprintf(heading, sizeof(heading), "进化 · 阶段 %u | 积分 %" PRIu64 " | 已满", s->stage, s->score);
        break;
    case MENU_AUDIO: page_title = "音效"; break;
    case MENU_EVO_CUSTOM: page_title = "自定义进化"; break;
    case MENU_EVO_TIER_PTS: case MENU_EVO_COMMON_PTS:
    case MENU_EVO_SPECIAL_PTS: case MENU_EVO_BOSS_PTS:
        snprintf(heading, sizeof(heading), "%s：%s", point_labels[page - MENU_EVO_TIER_PTS],
                 point_label(volume, ads_config_evo_pts_get(v->weapon, page - MENU_EVO_TIER_PTS)));
        break;
    }

    size_t used = 0;
    if (!menu_append(&used, "\"%s%s%s\" {\n", page_title, notice ? " · " : "", notice ? notice : "") ||
        (refresh && !menu_append(&used, "\t\"_refresh\" \"1\"\n")))
        return NULL;

    bool ok = false;
    switch (page) {
    case MENU_ROOT:
        ok = (!v->mounted[WEAPON_FLATLINE] || menu_action(v, &used, MENU_FLATLINE, "%s", weapon_profile(WEAPON_FLATLINE)->title)) &&
             (!v->mounted[WEAPON_R99] || menu_action(v, &used, R99_MENU_FLAG | MENU_FLATLINE, "%s", weapon_profile(WEAPON_R99)->title));
        break;
    case MENU_FLATLINE:
        ok = menu_action(v, &used, MENU_APPEARANCE, "外观") &&
             menu_action(v, &used, MENU_OPTIC, "瞄具") &&
             menu_action(v, &used, MENU_EVO, "进化") &&
             menu_action(v, &used, MENU_AUDIO, "音效") &&
             menu_action(v, &used, MENU_MISC, "杂项");
        break;
    case MENU_APPEARANCE:
        ok = menu_action(v, &used, MENU_RECOLOR, "换色：%s", r99 ? r99_skins[v->skin] : skin_labels[cfg->skin_variant]) &&
             menu_action(v, &used, MENU_METAL, "金属度：%d%%", cfg->metal_pct) &&
             menu_action(v, &used, MENU_GLOSS, "高光度：%d%%", cfg->gloss_pct) &&
             menu_action(v, &used, MENU_DARK_BRIGHT, "暗处亮度：%d%%", ads_config_dark_bright_pct_get(v->weapon)) &&
             menu_action(v, &used, MENU_VFX_BRIGHT, "特效亮度：%d%%", ads_config_vfx_bright_pct_get(v->weapon)) &&
             menu_action(v, &used, HUD_RANDOM_SKIN, "随机换色：%s", ads_chapter_options(v->weapon)->random_skin && (!r99 || v->count>=2) ? "开" : "关");
        break;
    case MENU_RECOLOR: {
        if (r99) {
            ok = true;
            for (int i=0; i<2 && ok; ++i)
                ok = menu_action(v, &used, HUD_SKIN_CURRENT+i, "%s%s",r99_skins[i],v->skin==(unsigned)i?"（当前）":"");
            break;
        }
        unsigned selected = v->single_skin ? 0 : cfg->skin_variant;
        ok = true;
        for (unsigned i = 0; i < sizeof(skin_labels) / sizeof(*skin_labels) && ok; ++i)
            ok = menu_action(v, &used, HUD_SKIN_CURRENT + i, "%s%s", skin_labels[i], i == selected ? "（当前）" : "");
        break;
    }
    case MENU_METAL:
        ok = menu_appearance_presets(v, &used, cfg->metal_pct, HUD_METAL_BASE);
        break;
    case MENU_GLOSS:
        ok = menu_appearance_presets(v, &used, cfg->gloss_pct, HUD_GLOSS_BASE);
        break;
    case MENU_DARK_BRIGHT:
        ok = menu_appearance_presets(v, &used, ads_config_dark_bright_pct_get(v->weapon), HUD_DARK_BASE);
        break;
    case MENU_VFX_BRIGHT:
        ok = menu_appearance_presets(v, &used, ads_config_vfx_bright_pct_get(v->weapon), HUD_VFX_BASE);
        break;
    case MENU_OPTIC:
        ok = (!r99 || (menu_action(v, &used,R99_OPTIC_SWITCH,"当前瞄具：%s",r99_optics_ui[cfg->optic]) &&
                       menu_action(v, &used,R99_THREAT_MODE_SWITCH,"热成像高亮：%s",r99_threat_ui[ads_config_threat_mode_get(v->weapon)]))) &&
             menu_action(v, &used, HUD_ADS_MODE, "开镜方式：%s", cfg->ads_toggle ? "切换" : "按住") &&
             menu_action(v, &used, MENU_ADS_KEY, "开镜热键：%s", ads_key_names[key_index(cfg->ads_vk, ads_keys)]) &&
             menu_action(v, &used, MENU_OPTIC_KEY, "切镜热键：%s", optic_key_names[key_index(cfg->optic_vk, optic_keys)]) &&
             menu_action(v, &used, HUD_FOV, "FOV 变倍：%s", cfg->fov_zoom ? "开" : "关");
        break;
    case MENU_MISC:
        ok = menu_action(v, &used, HUD_TACTICAL_RELOAD, "战术换弹：%s", cfg->tactical_reload ? "开" : "关") &&
             menu_action(v, &used, HUD_LOW_AMMO_CUE, "低弹药提示：%s", ads_config_low_ammo_cue_get(v->weapon) ? "开" : "关") &&
             menu_action(v, &used, HUD_SPRINT_ANIM, "跑步持枪：%s", ads_config_sprint_anim_get(v->weapon) ? "开" : "关") &&
             menu_action(v, &used, HUD_CROUCH_ANIM, "下蹲持枪：%s", ads_config_crouch_anim_get(v->weapon) ? "开" : "关") &&
             menu_action(v, &used, HUD_KILL_FEEDBACK, "特感击杀反馈：%s", ads_config_kill_feedback_get(v->weapon) ? "开" : "关");
        break;
    case MENU_AUDIO:
        ok = (r99 || menu_action(v, &used, MENU_GUN_PRESET, "枪声音效：%s", gun_presets[ads_config_gunfire_preset_get(v->weapon)])) &&
             menu_action(v, &used, MENU_GUN_VOLUME, "独立枪声音量：%d%%", ads_config_gunfire_vol_pct_get(v->weapon)) &&
             menu_action(v, &used, MENU_EVO_VOLUME, "进化音效音量：%s", volume_label(volume, ads_config_evo_vol_pct_get(v->weapon)));
        break;
    case MENU_ADS_KEY:
        ok = menu_choices(v, &used, ads_key_names, ADS_KEY_COUNT, key_index(cfg->ads_vk, ads_keys), HUD_ADS_KEY_BASE);
        break;
    case MENU_OPTIC_KEY:
        ok = menu_choices(v, &used, optic_key_names, ADS_KEY_COUNT, key_index(cfg->optic_vk, optic_keys), HUD_OPTIC_KEY_BASE);
        break;
    case MENU_GUN_PRESET:
        ok = menu_choices(v, &used, gun_presets, FL_PRESET_COUNT, ads_config_gunfire_preset_get(v->weapon), HUD_GUN_PRESET_BASE);
        break;
    case MENU_GUN_VOLUME:
    case MENU_EVO_VOLUME: {
        const bool evo = page == MENU_EVO_VOLUME;
        const int current = evo ? ads_config_evo_vol_pct_get(v->weapon) : ads_config_gunfire_vol_pct_get(v->weapon);
        const unsigned base = evo ? HUD_EVO_VOLUME_BASE : HUD_GUN_VOLUME_BASE;
        ok = true;
        for (int i = 0; ok && i < 9; ++i) {
            const int pct = evo ? evo_vol_options[i] : 60 + i * 10;
            ok = menu_action(v, &used, base + i, "%s%s", volume_label(volume, pct), pct == current ? "（当前）" : "");
        }
        break;
    }
    case MENU_EVO:
        ok = menu_action(v, &used, HUD_ADD_SCORE, "一键触发") &&
             menu_action(v, &used, HUD_RESET_SCORE, "重置本局积分") &&
             menu_action(v, &used, HUD_ONE_KILL_EVO, "杀一测试：%s", cfg->one_kill_evo ? "开" : "关") &&
             menu_action(v, &used, HUD_MAX_STAGE_EVO, "满阶段进化：%s", ads_config_evo_max_stage_fx_get(v->weapon) ? "开" : "关") &&
             menu_action(v, &used, MENU_EVO_CUSTOM, "自定义进化") &&
             menu_action(v, &used, HUD_START_MAX, "默认满级：%s", ads_chapter_options(v->weapon)->start_max ? "开" : "关");
        break;
    case MENU_EVO_CUSTOM:
        ok = true;
        for (unsigned i = 0; ok && i < ADS_EVO_FIELDS; ++i)
            ok = menu_action(v, &used, MENU_EVO_TIER_PTS + i, "%s：%s", point_labels[i],
                             point_label(volume, ads_config_evo_pts_get(v->weapon, i)));
        break;
    case MENU_EVO_TIER_PTS: case MENU_EVO_COMMON_PTS:
    case MENU_EVO_SPECIAL_PTS: case MENU_EVO_BOSS_PTS: {
        const unsigned field = page - MENU_EVO_TIER_PTS;
        const unsigned base = HUD_POINTS_BASE + field * HUD_POINT_SLOTS;
        ok = true;
        for (unsigned i = 0; ok && i < ADS_EVO_OPTIONS; ++i) {
            const unsigned value = ads_evo_options[field][i];
            ok = menu_action(v, &used, base + i, "%s%s",
                             point_label(volume, value), value == ads_config_evo_pts_get(v->weapon, field) ? "（当前）" : "");
        }
        for (unsigned i = 0; ok && i < HUD_POINT_SLOTS - ADS_EVO_OPTIONS; ++i) {
            const int delta = point_delta(field, i);
            if (delta)
                ok = menu_action(v, &used, base + ADS_EVO_OPTIONS + i, "%+d", delta);
        }
        break;
    }
    }

    // Zero means no back row: entry pages and full nine-choice lists.
    static const HudMenu back[MENU_PAGE_LAST + 1] = {
        [MENU_APPEARANCE] = MENU_FLATLINE,
        [MENU_RECOLOR] = MENU_APPEARANCE,
        [MENU_OPTIC] = MENU_FLATLINE,
        [MENU_ADS_KEY] = MENU_OPTIC,
        [MENU_OPTIC_KEY] = MENU_OPTIC,
        [MENU_EVO] = MENU_FLATLINE,
        [MENU_EVO_CUSTOM] = MENU_EVO,
        [MENU_EVO_TIER_PTS] = MENU_EVO_CUSTOM,
        [MENU_EVO_COMMON_PTS] = MENU_EVO_CUSTOM,
        [MENU_EVO_SPECIAL_PTS] = MENU_EVO_CUSTOM,
        [MENU_EVO_BOSS_PTS] = MENU_EVO_CUSTOM,
        [MENU_AUDIO] = MENU_FLATLINE,
        [MENU_GUN_PRESET] = MENU_AUDIO,
        [MENU_MISC] = MENU_FLATLINE
    };
    if (ok && back[page])
        ok = menu_action(v, &used, back[page], "返回");
    return ok && menu_append(&used, "}\n") ? hud_menu : NULL;
}

