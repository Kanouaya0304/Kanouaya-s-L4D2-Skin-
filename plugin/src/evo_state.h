#ifndef EVO_STATE_H
#define EVO_STATE_H

#include <stdbool.h>
#include <stdint.h>

enum {
    EVO_POINTS_PER_TIER = 20,
    EVO_MAX_STAGE = 3,
    EVO_DEDUP_MS = 500,
    EVO_LYT_IDENTITY_MS = 200,
    EVO_RECENT_KILLS = 128,
    EVO_LEVEL_NAME_SIZE = 260,
    EVO_VENT_COUNT = 14
};

typedef enum {
    EVO_KILL_COMMON = 1,
    EVO_KILL_SPECIAL = 5,
    EVO_KILL_BOSS = 20
} EvoKill;

typedef enum {
    EVO_TRIGGER_NONE,
    EVO_TRIGGER_LEVELUP,
    EVO_TRIGGER_PULSE,
    EVO_TRIGGER_ENCORE
} EvoTrigger;

typedef enum {
    EVO_SOURCE_INFECTED_DEATH,
    EVO_SOURCE_PLAYER_DEATH,
    EVO_SOURCE_BOSS_EVENT,
    EVO_SOURCE_LYT_HUD
} EvoKillSource;

typedef struct {
    int entity_id;
    int user_id;
} EvoVictim;

typedef struct {
    EvoVictim victim;
    uint64_t timestamp_ms;
    EvoKill kill;
    /* Share the existing 32-bit source slot; the containing plugin ABI is fixed. */
    unsigned source : 8;
    unsigned credited : 8;
    unsigned crossed : 1;
    unsigned completed : 1;
    unsigned boss_target : 8;
    unsigned encore_delta : 6;
} EvoRecentKill;

typedef struct {
    uint64_t score;
    uint64_t last_tier;
    uint64_t encore_count;
    unsigned stage;
    char level_name[EVO_LEVEL_NAME_SIZE];
    EvoRecentKill recent[EVO_RECENT_KILLS];
    unsigned next_recent;
    float emission_rgb[3];
    float vent_poses[EVO_VENT_COUNT];
    float vent_idle_time;
    float retract_from[EVO_VENT_COUNT];
    float retract_left;
    float vent_kill_elapsed;
    bool vent_kill_active;
    bool start_max; // Occupies existing padding; score always tracks real points.
    float shell_rgb[3];
    float flow_strength;
    float flow_rgb[3];
    unsigned shell_variant;
    float fx_elapsed;
    float emission_start[3];
    float shell_start[3];
    float flow_strength_start;
    float flow_rgb_start[3];
    float breath_time;
    EvoTrigger fx_trigger;
    bool fx_active;
} EvoState;

typedef struct {
    unsigned char bag[4];
    unsigned char count;
    unsigned char cursor;
    unsigned char last;
    bool has_last;
    uint32_t rng;
} EvoSoundBag;

/* A bag must be initialized with 1..4 variants before use. */
void evo_sound_bag_init(EvoSoundBag *bag, unsigned count, uint32_t seed);
void evo_sound_bag_reset(EvoSoundBag *bag);
unsigned evo_sound_bag_next(EvoSoundBag *bag);

_Static_assert(sizeof(EvoRecentKill) == 24, "recent kill ABI");

typedef struct {
    unsigned tier_pts, common_pts, special_pts, boss_pts;
    bool max_stage_evo;
} EvoRules;

// Separate from EvoState: the host's embedded state layout must not change.
typedef struct {
    EvoVictim victim;
    uint64_t at;
    bool feedback_sent;
} EvoUnverified;
typedef struct {
    EvoUnverified entries[EVO_RECENT_KILLS];
    unsigned count;
} EvoWaiting;
bool evo_take_candidate(EvoWaiting *q, EvoVictim victim, uint64_t now, bool *sent);
bool evo_wait_special(EvoWaiting *q, const EvoState *state, EvoVictim victim, uint64_t now, bool feedback_sent);
bool evo_due_special(EvoWaiting *q, uint64_t now, EvoUnverified *out);

EvoRules evo_rules_default(void);
void evo_sync_tier_pts(EvoState *state, unsigned tier_pts);
EvoTrigger evo_add_points_ex(EvoState *state, unsigned points, const EvoRules *rules);
EvoTrigger evo_complete_next_tier(EvoState *state, const EvoRules *rules);
typedef enum { EVO_NEW, EVO_DUPLICATE, EVO_UPGRADE } EvoDecision;
EvoTrigger evo_record_kill_observed(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                                  uint64_t timestamp_ms, const EvoRules *rules, bool one_kill,
                                  bool *out_new_kill, EvoDecision *decision);
EvoTrigger evo_record_kill_status(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                                  uint64_t timestamp_ms, const EvoRules *rules, bool one_kill,
                                  bool *out_new_kill);
EvoTrigger evo_record_kill_ex(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                              uint64_t timestamp_ms, const EvoRules *rules, bool one_kill);
void evo_reset_score(EvoState *state);
void evo_retract_vents(EvoState *state, const float from[EVO_VENT_COUNT]);
bool evo_on_level_name(EvoState *state, const char *name);
EvoTrigger evo_add_points(EvoState *state, unsigned points, bool holding_ak47);
EvoTrigger evo_record_kill(EvoState *state, EvoKill kill, EvoVictim victim, EvoKillSource source,
                           uint64_t timestamp_ms, bool holding_ak47);
void evo_trigger_stage_fx(EvoState *state, EvoTrigger trigger);
void evo_tick(EvoState *state, float dt);

#endif
