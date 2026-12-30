#include "evo_state.h"
#include "vent_anim_data.h"

#include <assert.h>
#include <math.h>
#include <string.h>

static const float emission_base[][3] = {
    {0.50f, 0.50f, 0.50f}, {1.40f, 0.85f, 1.75f},
    {2.20f, 1.15f, 2.80f}, {3.20f, 1.55f, 4.20f}
};
static const float emission_peak[3] = {6.80f, 2.80f, 9.00f};
static const float emission_pulse[3] = {5.20f, 2.20f, 7.00f};
static const float shell_base[][3] = {
    {0.0f, 0.0f, 0.0f}, {0.22f, 0.08f, 0.36f},
    {0.38f, 0.14f, 0.62f}, {0.55f, 0.22f, 0.88f}
};
static const float shell_peak[3] = {4.20f, 1.95f, 5.80f};
static const float shell_encore[3] = {4.60f, 2.75f, 5.20f};
static const float flow_strength_base[4] = {0.26f, 0.48f, 0.72f, 0.90f};
static const float flow_rgb_base[4][3] = {
    {0.72f, 0.30f, 1.00f}, {0.88f, 0.40f, 1.22f},
    {1.05f, 0.48f, 1.45f}, {1.20f, 0.58f, 1.68f}
};
static const float flow_rgb_peak[3] = {1.65f, 0.95f, 2.20f};
static const float flow_rgb_encore[3] = {1.85f, 1.25f, 2.05f};
static const float vent_blend_duration = 0.25f;
static const float fx_rise = 0.10f;
static const float fx_duration = 1.05f;
static const float pi = 3.14159265358979323846f;

_Static_assert(EVO_VENT_COUNT == VENT_BONE_COUNT, "viewmodel pose count");
_Static_assert(sizeof(vent_idle_table) / sizeof(*vent_idle_table) == EVO_MAX_STAGE + 1,
               "vent idle clips must cover all stages");

static float smooth(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

typedef struct { float phase, value; } ShellKey;

static float sample_shell_curve(const ShellKey *keys, unsigned count, float phase)
{
    for (unsigned i = 1; i < count; ++i) {
        if (phase <= keys[i].phase) {
            const float fraction = (phase - keys[i - 1].phase) / (keys[i].phase - keys[i - 1].phase);
            return keys[i - 1].value + (keys[i].value - keys[i - 1].value) * fraction;
        }
    }
    return keys[count - 1].value;
}

static float sample_shell_flicker(unsigned stage, float time)
{
    // Graph Scalar samples from P_flat_s4_body_mdl_2/3/4_rt3.
    static const ShellKey stage1[] = {
        {0.0f, 0.0f}, {0.028526f, 1.0f}, {0.071315f, 1.0f}, {0.090333f, 0.315421f},
        {0.118859f, 0.995327f}, {0.198098f, 0.086449f}, {0.240887f, 0.373832f},
        {0.347068f, 0.063084f}, {0.470681f, 0.808411f}, {0.657686f, 0.016355f},
        {0.741680f, 0.287383f}, {1.0f, 0.0f},
    };
    static const ShellKey stage2[] = {
        {0.0f, 0.0f}, {0.057052f, 1.0f}, {0.155309f, 0.070093f}, {0.190174f, 0.535047f},
        {0.296355f, 0.862150f}, {0.470681f, 0.971963f}, {0.695721f, 0.184579f},
        {0.762282f, 0.829439f}, {0.839937f, 0.210280f}, {1.0f, 0.0f},
    };
    static const ShellKey stage3[] = {
        {0.0f, 0.0f}, {0.106181f, 1.0f}, {0.410460f, 0.890187f},
        {0.757528f, 0.121495f}, {1.0f, 0.0f},
    };
    static const struct { const ShellKey *keys; unsigned count, cycles; } patterns[] = {
        {stage1, sizeof(stage1) / sizeof(*stage1), 8},
        {stage2, sizeof(stage2) / sizeof(*stage2), 7},
        {stage3, sizeof(stage3) / sizeof(*stage3), 10},
    };
    if (!stage)
        return 0.0f;
    const float phase = fmodf(time * (VENT_FPS / (VENT_IDLE_FRAMES - 1)) * patterns[stage - 1].cycles, 1.0f);
    return 0.55f + 0.45f * sample_shell_curve(patterns[stage - 1].keys, patterns[stage - 1].count, phase);
}

static float sample_shell_burst(float elapsed)
{
    static const ShellKey keys[] = {
        {0.0f, 0.0f}, {0.022f, 1.0f}, {0.149f, 1.0f}, {0.461f, 0.383f},
        {0.777f, 0.054f}, {1.0f, 0.0f},
    };
    return sample_shell_curve(keys, sizeof(keys) / sizeof(*keys), elapsed / 0.50f);
}

static void sample_vents(const float table[][EVO_VENT_COUNT], unsigned last_frame, float time,
                         float poses[EVO_VENT_COUNT])
{
    const float frame = fminf(time * VENT_FPS, (float)last_frame);
    const unsigned f0 = (unsigned)frame;
    const unsigned f1 = f0 < last_frame ? f0 + 1 : f0;
    const float fraction = frame - f0;
    for (unsigned i = 0; i < EVO_VENT_COUNT; ++i)
        poses[i] = table[f0][i] + (table[f1][i] - table[f0][i]) * fraction;
}

static void start_vent_blend(EvoState *state)
{
    const float remaining = 1.0f - smooth(state->vent_blend_elapsed / vent_blend_duration);
    if (remaining > 0.0f) {
        // Preserve the current idle mix if another stage arrives before the blend ends.
        float previous[EVO_VENT_COUNT], current[EVO_VENT_COUNT];
        sample_vents(vent_idle_table[state->vent_prev_stage], VENT_IDLE_FRAMES - 1,
                     state->vent_idle_time, previous);
        sample_vents(vent_idle_table[state->stage], VENT_IDLE_FRAMES - 1,
                     state->vent_idle_time, current);
        for (unsigned i = 0; i < EVO_VENT_COUNT; ++i)
            state->vent_blend_offset[i] = (previous[i] + state->vent_blend_offset[i] - current[i]) * remaining;
    } else {
        memset(state->vent_blend_offset, 0, sizeof(state->vent_blend_offset));
    }
    state->vent_prev_stage = state->stage;
    state->vent_blend_elapsed = 0.0f;
}

static uint32_t evo_sound_bag_random(EvoSoundBag *bag)
{
    uint32_t x = bag->rng ? bag->rng : 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return bag->rng = x;
}

void evo_sound_bag_init(EvoSoundBag *bag, unsigned count, uint32_t seed)
{
    assert(count >= 1 && count <= sizeof(bag->bag));
    *bag = (EvoSoundBag){.count = (unsigned char)count, .rng = seed};
    evo_sound_bag_reset(bag);
}

void evo_sound_bag_reset(EvoSoundBag *bag)
{
    bag->cursor = bag->count;
    bag->has_last = false;
}

unsigned evo_sound_bag_next(EvoSoundBag *bag)
{
    const unsigned count = bag->count;
    if (bag->cursor >= count) {
        for (unsigned i = 0; i < count; ++i)
            bag->bag[i] = (unsigned char)i;
        for (unsigned i = count - 1; i > 0; --i) {
            const unsigned j = evo_sound_bag_random(bag) % (i + 1);
            const unsigned char saved = bag->bag[i];
            bag->bag[i] = bag->bag[j];
            bag->bag[j] = saved;
        }
        if (bag->has_last && count > 1 && bag->bag[0] == bag->last) {
            const unsigned j = 1 + evo_sound_bag_random(bag) % (count - 1);
            bag->bag[0] = bag->bag[j];
            bag->bag[j] = bag->last;
        }
        bag->cursor = 0;
    }
    const unsigned char picked = bag->bag[bag->cursor++];
    bag->last = picked;
    bag->has_last = true;
    return picked;
}

void evo_reset_score(EvoState *state)
{
    state->start_max = false;
    state->score = 0;
    state->last_tier = 0;
    state->stage = 0;
    state->encore_count = 0;
    state->next_recent = 0;
    memset(state->recent, 0, sizeof(state->recent));
    memcpy(state->emission_rgb, emission_base[0], sizeof(state->emission_rgb));
    memcpy(state->vent_poses, vent_idle_table[0][0], sizeof(state->vent_poses));
    state->vent_idle_time = 0.0f;
    state->vent_kill_elapsed = 0.0f;
    state->vent_kill_active = false;
    state->vent_prev_stage = 0;
    state->vent_blend_elapsed = vent_blend_duration;
    memset(state->vent_blend_offset, 0, sizeof(state->vent_blend_offset));
    memcpy(state->shell_rgb, shell_base[0], sizeof(state->shell_rgb));
    state->flow_strength = state->flow_strength_start = flow_strength_base[0];
    memcpy(state->flow_rgb, flow_rgb_base[0], sizeof(state->flow_rgb));
    memcpy(state->flow_rgb_start, state->flow_rgb, sizeof(state->flow_rgb_start));
    state->shell_variant = 0;
    state->fx_elapsed = 0.0f;
    state->breath_time = 0.0f;
    state->fx_trigger = EVO_TRIGGER_NONE;
    state->fx_active = false;
}

bool evo_on_level_name(EvoState *state, const char *name)
{
    char canonical[EVO_LEVEL_NAME_SIZE];
    size_t length = 0;
    const char *map = canonical;

    if (!name)
        return false;
    for (; *name; ++name) {
        char ch = *name;
        if (ch >= 'A' && ch <= 'Z')
            ch += 'a' - 'A';
        if (ch == '\\')
            ch = '/';
        if (length + 1 >= sizeof(canonical) ||
            !((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
              ch == '_' || ch == '-' || ch == '/' || ch == '.'))
            return false;
        canonical[length++] = ch;
    }
    if (length >= 4 && !memcmp(canonical + length - 4, ".bsp", 4))
        length -= 4;
    canonical[length] = '\0';
    if (!strncmp(map, "maps/", 5))
        map += 5;
    if (!*map || *map == '/' || canonical[length - 1] == '/' ||
        strchr(map, '.') || strstr(map, "//") || !strcmp(map, state->level_name))
        return false;

    strcpy(state->level_name, map);
    evo_reset_score(state);
    return true;
}

EvoRules evo_rules_default(void)
{
    return (EvoRules){EVO_POINTS_PER_TIER, 1, 5, 20, true};
}

void evo_sync_tier_pts(EvoState *state, unsigned tier_pts)
{
    if (!tier_pts)
        return;
    state->last_tier = state->score / tier_pts;
    // Point tiers count completed triggers; promotions occur only at 1, 3 and 5.
    const uint64_t tier = state->last_tier;
    const unsigned stage = state->start_max || tier >= 5 ? EVO_MAX_STAGE : tier >= 3 ? 2 : tier >= 1 ? 1 : 0;
    if (stage != state->stage) {
        start_vent_blend(state);
        state->stage = stage;
    }
}

EvoTrigger evo_add_points_ex(EvoState *state, unsigned points, const EvoRules *rules)
{
    if (!points || !rules->tier_pts || state->score > UINT64_MAX - points)
        return EVO_TRIGGER_NONE;
    const uint64_t old_tier = state->last_tier;
    const unsigned old_stage = state->stage;
    state->score += points;
    evo_sync_tier_pts(state, rules->tier_pts);
    if (state->stage > old_stage)
        return EVO_TRIGGER_LEVELUP;
    if (old_stage < EVO_MAX_STAGE && state->last_tier > old_tier)
        return EVO_TRIGGER_PULSE;
    if (old_stage >= EVO_MAX_STAGE && state->last_tier > old_tier && rules->max_stage_evo) {
        state->encore_count += state->last_tier - old_tier;
        return EVO_TRIGGER_ENCORE;
    }
    return EVO_TRIGGER_NONE;
}

EvoTrigger evo_complete_next_tier(EvoState *state, const EvoRules *rules)
{
    if (!rules->tier_pts || (state->stage >= EVO_MAX_STAGE && !rules->max_stage_evo))
        return EVO_TRIGGER_NONE;
    return evo_add_points_ex(state, rules->tier_pts - (unsigned)(state->score % rules->tier_pts), rules);
}

EvoTrigger evo_add_points(EvoState *state, unsigned points, bool holding_ak47)
{
    (void)holding_ak47;
    const EvoRules rules = evo_rules_default();
    return evo_add_points_ex(state, points, &rules);
}

static bool same_victim(EvoVictim a, EvoVictim b)
{
    if (a.user_id > 0 && b.user_id > 0)
        return a.user_id == b.user_id;
    return a.entity_id > 0 && a.entity_id == b.entity_id;
}

// Only a matched LYT session uses the provisional identity queue.
static void remove_candidate(EvoWaiting *q, unsigned i)
{
    --q->count;
    memmove(q->entries + i, q->entries + i + 1, (q->count - i) * sizeof(q->entries[0]));
}

bool evo_take_candidate(EvoWaiting *q, EvoVictim victim, uint64_t now, bool *sent)
{
    for (unsigned i = 0; i < q->count; ++i) {
        const EvoUnverified *entry = &q->entries[i];
        if (now - entry->at <= EVO_DEDUP_MS && same_victim(entry->victim, victim)) {
            if (sent) *sent |= entry->feedback_sent;
            remove_candidate(q, i);
            return true;
        }
    }
    return false;
}

bool evo_wait_special(EvoWaiting *q, const EvoState *state, EvoVictim victim, uint64_t now, bool feedback_sent)
{
    if ((victim.user_id <= 0 && victim.entity_id <= 0) || q->count == EVO_RECENT_KILLS)
        return false;
    for (unsigned i = 0; i < q->count; ++i)
        if (now - q->entries[i].at <= EVO_DEDUP_MS && same_victim(q->entries[i].victim, victim))
            return false;
    for (unsigned i = 0; i < EVO_RECENT_KILLS; ++i) {
        const EvoRecentKill *entry = &state->recent[i];
        if (entry->kill >= EVO_KILL_SPECIAL && now - entry->timestamp_ms <= EVO_DEDUP_MS &&
            same_victim(entry->victim, victim))
            return false;
    }
    q->entries[q->count++] = (EvoUnverified){victim, now, feedback_sent};
    return true;
}

bool evo_due_special(EvoWaiting *q, uint64_t now, EvoUnverified *out)
{
    if (!q->count || now - q->entries[0].at < EVO_LYT_IDENTITY_MS)
        return false;
    *out = q->entries[0];
    remove_candidate(q, 0);
    return true;
}

static EvoTrigger credit_kill(EvoState *state, EvoRecentKill *entry, const EvoRules *rules, bool one_kill)
{
    if (entry->completed)
        return EVO_TRIGGER_NONE;
    if (one_kill || (entry->kill == EVO_KILL_BOSS && !rules->boss_pts)) {
        entry->completed = true;
        return entry->crossed ? EVO_TRIGGER_NONE : evo_complete_next_tier(state, rules);
    }
    const unsigned points = entry->kill == EVO_KILL_COMMON ? rules->common_pts :
                            entry->kill == EVO_KILL_SPECIAL ? rules->special_pts : rules->boss_pts;
    if (points <= entry->credited)
        return EVO_TRIGGER_NONE;
    const uint64_t before = state->last_tier;
    const uint64_t encore = state->encore_count;
    if (entry->kill == EVO_KILL_SPECIAL && rules->tier_pts) {
        // Remember what this kill would have earned as a boss, before any later kills.
        entry->boss_target = rules->boss_pts ? rules->boss_pts :
            (state->stage >= EVO_MAX_STAGE && !rules->max_stage_evo ? 0 :
             rules->tier_pts - (unsigned)(state->score % rules->tier_pts));
    }
    const EvoTrigger trigger = evo_add_points_ex(state, points - entry->credited, rules);
    entry->encore_delta = (unsigned)(state->encore_count - encore);
    entry->credited = points;
    entry->crossed |= state->last_tier != before;
    return trigger;
}

EvoTrigger evo_record_kill_status(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                                  uint64_t timestamp_ms, const EvoRules *rules, bool one_kill,
                                  bool *out_new_kill)
{
    return evo_record_kill_observed(state, kill, victim, source, timestamp_ms, rules, one_kill, out_new_kill, NULL);
}

EvoTrigger evo_record_kill_observed(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                                  uint64_t timestamp_ms, const EvoRules *rules, bool one_kill,
                                  bool *out_new_kill, EvoDecision *decision)
{
    if (decision)
        *decision = EVO_NEW;
    if (out_new_kill)
        *out_new_kill = false;
    if (kill != EVO_KILL_COMMON && kill != EVO_KILL_SPECIAL && kill != EVO_KILL_BOSS)
        return EVO_TRIGGER_NONE;
    if (victim.entity_id <= 0 && victim.user_id <= 0) {
        if (out_new_kill)
            *out_new_kill = true;
        EvoRecentKill anonymous = {.kill = kill};
        return credit_kill(state, &anonymous, rules, one_kill);
    }

    for (unsigned i = 0; i < EVO_RECENT_KILLS; ++i) {
        const unsigned index = (state->next_recent + EVO_RECENT_KILLS - 1 - i) % EVO_RECENT_KILLS;
        EvoRecentKill *recent = &state->recent[index];
        if (!recent->kill)
            break;
        if (timestamp_ms - recent->timestamp_ms > EVO_DEDUP_MS ||
            !same_victim(recent->victim, victim) ||
            (recent->source == source && recent->kill != EVO_KILL_BOSS && kill != EVO_KILL_BOSS &&
             !(recent->kill == EVO_KILL_SPECIAL && kill == EVO_KILL_SPECIAL && source == EVO_SOURCE_PLAYER_DEATH)))
            continue;

        // Preserve the identity from each event so later aliases can match either ID.
        if (victim.entity_id > 0)
            recent->victim.entity_id = victim.entity_id;
        if (victim.user_id > 0)
            recent->victim.user_id = victim.user_id;

        if (decision)
            *decision = kill <= recent->kill ? EVO_DUPLICATE : EVO_UPGRADE;
        if (kill <= recent->kill)
            return EVO_TRIGGER_NONE;

        const EvoKill prev_kill = recent->kill;
        recent->kill = kill;
        recent->source = source;
        if (prev_kill == EVO_KILL_SPECIAL && kill == EVO_KILL_BOSS && !recent->completed) {
            // An immediate native SI can later be identified as a disguised boss.
            // Correct only that victim's contribution; never replay feedback.
            recent->completed = true;
            if (recent->boss_target >= recent->credited)
                return evo_add_points_ex(state, recent->boss_target - recent->credited, rules);
            const unsigned extra = recent->credited - recent->boss_target;
            if (state->score >= extra) {
                const uint64_t old = state->last_tier;
                state->score -= extra;
                evo_sync_tier_pts(state,rules->tier_pts);
                if (state->last_tier < old) {
                    uint64_t drop = old - state->last_tier;
                    if (drop > recent->encore_delta) drop = recent->encore_delta;
                    if (state->encore_count >= drop) state->encore_count -= drop;
                }
            }
            return EVO_TRIGGER_NONE;
        }
        if (out_new_kill && prev_kill == EVO_KILL_COMMON)
            *out_new_kill = true;
        return credit_kill(state, recent, rules, one_kill);
    }

    EvoRecentKill *recent = &state->recent[state->next_recent];
    *recent = (EvoRecentKill){.victim = victim, .timestamp_ms = timestamp_ms, .kill = kill, .source = source};
    state->next_recent = (state->next_recent + 1) % EVO_RECENT_KILLS;
    if (out_new_kill)
        *out_new_kill = true;
    return credit_kill(state, recent, rules, one_kill);
}

EvoTrigger evo_record_kill_ex(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                              uint64_t timestamp_ms, const EvoRules *rules, bool one_kill)
{
    return evo_record_kill_status(state, kill, victim, source, timestamp_ms, rules, one_kill, NULL);
}

EvoTrigger evo_record_kill(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                           uint64_t timestamp_ms, bool holding_ak47)
{
    (void)holding_ak47;
    const EvoRules rules = evo_rules_default();
    return evo_record_kill_ex(state, kill, victim, source, timestamp_ms, &rules, false);
}

void evo_trigger_stage_fx(EvoState *state, EvoTrigger trigger)
{
    if (trigger == EVO_TRIGGER_NONE)
        return;
    memcpy(state->emission_start, state->emission_rgb, sizeof(state->emission_start));
    memcpy(state->shell_start, state->shell_rgb, sizeof(state->shell_start));
    state->flow_strength_start = state->flow_strength;
    memcpy(state->flow_rgb_start, state->flow_rgb, sizeof(state->flow_rgb_start));
    state->vent_kill_active = false;
    state->vent_kill_elapsed = 0.0f;
    state->fx_elapsed = 0.0f;
    state->fx_trigger = trigger;
    state->fx_active = true;
}

static void tick_vents(EvoState *state, float step)
{
    // Apex never triggers kill_reactive_layer (ACT_VM_HITCENTER) in-game;
    // evolution only moves the vents through the 0.25s idle stage blend.
    (void)vent_kill_table;

    // The last idle key repeats frame zero, closing 100 intervals at 30 Hz.
    const float idle_duration = (VENT_IDLE_FRAMES - 1) / VENT_FPS;
    state->vent_idle_time = (float)fmod((double)state->vent_idle_time + step, idle_duration);
    sample_vents(vent_idle_table[state->stage], VENT_IDLE_FRAMES - 1,
                 state->vent_idle_time, state->vent_poses);
    state->vent_blend_elapsed = fminf(state->vent_blend_elapsed + step, vent_blend_duration);
    if (state->vent_blend_elapsed < vent_blend_duration) {
        const float remaining = 1.0f - smooth(state->vent_blend_elapsed / vent_blend_duration);
        float previous[EVO_VENT_COUNT];
        sample_vents(vent_idle_table[state->vent_prev_stage], VENT_IDLE_FRAMES - 1,
                     state->vent_idle_time, previous);
        for (unsigned i = 0; i < EVO_VENT_COUNT; ++i) {
            const float idle = state->vent_poses[i];
            state->vent_poses[i] = fminf(fmaxf(idle + (previous[i] + state->vent_blend_offset[i] - idle) *
                                             remaining, 0.0f), 1.0f);
        }
    }
}

static float pulse_value(float base, float start, float peak, float time)
{
    if (time < fx_rise)
        return start + (peak - start) * smooth(time / fx_rise);
    return base + (peak - base) * (1.0f - smooth((time - fx_rise) / (fx_duration - fx_rise)));
}

void evo_tick(EvoState *state, float dt)
{
    const float step = isfinite(dt) ? fmaxf(dt, 0.0f) : 0.0f;
    const unsigned stage = state->stage;
    tick_vents(state, step);
    state->breath_time = (float)fmod((double)state->breath_time + step, pi);
    const float wave = stage == EVO_MAX_STAGE ? sinf(2.0f * state->breath_time) : 0.0f;
    const float breath = 1.0f + 0.12f * wave;
    const float flow_breath = 1.0f + 0.05f * wave;
    if (state->fx_active) {
        state->fx_elapsed = fminf(state->fx_elapsed + step, fx_duration);
        state->fx_active = state->fx_elapsed < fx_duration;
    }
    const float *emission = state->fx_trigger == EVO_TRIGGER_PULSE ? emission_pulse : emission_peak;
    const float *shell = state->fx_trigger == EVO_TRIGGER_ENCORE ? shell_encore : shell_peak;
    const float shell_flicker = sample_shell_flicker(stage, state->vent_idle_time);
    const float shell_burst = state->fx_active && state->fx_elapsed < 0.50f ? sample_shell_burst(state->fx_elapsed) : 0.0f;
    const float *flow_peak = state->fx_trigger == EVO_TRIGGER_ENCORE ? flow_rgb_encore : flow_rgb_peak;
    const float strength_base = flow_strength_base[stage] * flow_breath;
    const float strength = state->fx_active ?
        pulse_value(strength_base, state->flow_strength_start, 1.0f, state->fx_elapsed) : strength_base;
    state->flow_strength = fminf(fmaxf(strength, 0.0f), 1.0f);
    state->shell_variant = state->fx_active || stage >= 2 ? 2 : stage;
    for (unsigned i = 0; i < 3; ++i) {
        const float body_base = emission_base[stage][i] * breath;
        const float glow_base = shell_base[stage][i] * shell_flicker;
        state->emission_rgb[i] = state->fx_active ?
            pulse_value(body_base, state->emission_start[i], emission[i], state->fx_elapsed) : body_base;
        state->shell_rgb[i] = glow_base + (shell[i] - glow_base) * shell_burst;
        const float flow_base = flow_rgb_base[stage][i] * flow_breath;
        state->flow_rgb[i] = state->fx_active ?
            pulse_value(flow_base, state->flow_rgb_start[i], flow_peak[i], state->fx_elapsed) : flow_base;
    }
}
