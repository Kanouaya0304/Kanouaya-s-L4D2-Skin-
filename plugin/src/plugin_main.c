#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>

#include "ads_state.h"
#include "flatline_audio_wasapi.h"
#include "evo_state.h"
#include "r99_evo.h"
#include "lyt_hud.h"
#include "sdk_offsets.h"
#include "vfx_d3d9.h"
#include "world_rig.h"
#include "pbr_r99.h"

#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

typedef void (*VtableEntry)(void);
typedef void *(__cdecl *CreateInterfaceFn)(const char *, int *);
typedef bool (SDK_THISCALL *BoolMethod)(void *);
typedef int (SDK_THISCALL *IntMethod)(void *);
typedef int (SDK_THISCALL *IntOfInt)(void *, int);
typedef void *(SDK_THISCALL *PtrMethod)(void *);
typedef void *(SDK_THISCALL *PtrOfInt)(void *, int);
typedef const char *(SDK_THISCALL *NameMethod)(void *);
typedef void (SDK_THISCALL *GetViewAnglesFn)(void *, float *);
typedef void (SDK_THISCALL *SetViewAnglesFn)(void *, const float *);
typedef void (SDK_THISCALL *HudProcessInputFn)(void *, bool);
typedef void (SDK_THISCALL *OverrideViewFn)(void *, void *);
typedef void (SDK_THISCALL *DrawModelExecuteFn)(void *, const void *, const void *, void *);
typedef void (SDK_THISCALL *CalcViewModelViewFn)(void *, void *, const float *, const float *);
typedef void *(__cdecl *GetClientModeFn)(void);
typedef void (SDK_THISCALL *SetLocalVectorFn)(void *, const float *);
typedef void (SDK_THISCALL *GetMatrix)(void *, int, float *);
typedef int (SDK_THISCALL *LookupAttachment)(void *, const char *);
typedef bool (SDK_THISCALL *AttachmentMatrix)(void *, int, float (*)[4]);
typedef bool (SDK_THISCALL *SetupBonesFn)(void *, void *, int, int, float);

_Static_assert(ATOMIC_POINTER_LOCK_FREE == 2, "DrawModelExecute pointer publication must be lock-free");

typedef struct {
    VtableEntry *slot;
    VtableEntry original;
    VtableEntry replacement;
    SetLocalVectorFn set_origin, set_angles;
} VtableHook;

enum { MAX_VIEWMODEL_HOOKS = 16, MAX_PENDING_FX = 16, PLUGIN_PATH_SIZE = 1024 };
enum { MAX_DRAW_BONES = 256, MAX_BONE_NAME_LEN = 64 };
typedef enum {
    SOUND_EVO_LVL1_01, SOUND_EVO_LVL1_02,
    SOUND_EVO_LVL2_01, SOUND_EVO_LVL2_02,
    SOUND_EVO_LVL3_01, SOUND_EVO_LVL3_02, SOUND_EVO_LVL3_03,
    SOUND_OPTIC_1X, SOUND_OPTIC_2X, SOUND_OPTIC_DROP,
    SOUND_LOW_AMMO_EARLY, SOUND_LOW_AMMO_LATE, SOUND_LOW_AMMO_LAST, SOUND_COUNT
} SoundCue;

typedef struct {
    uint32_t viewmodel_handle;
    SoundCue cue;
    EvoTrigger trigger;
} PendingFx;

#define FLATLINE_MATERIAL_DIR "models/weapons/apex_flatline_toptier_kanou/"
static const char *const shell_materials[] = {"flatline_s4_glow_slow", "flatline_s4_glow_fast"};
enum {
    SHELL_MATERIAL_COUNT = sizeof(shell_materials) / sizeof(*shell_materials),
    ATTACHMENT_COUNT = 12
};
_Static_assert((int)ATTACHMENT_COUNT == (int)VFX_ATTACHMENT_COUNT, "VFX attachment order");

typedef struct {
    int active_weapon;
    int viewmodel;
    int viewmodel_arms;
    int clip1;
    int punch_angle;
    int model_index;
    int body;
    int pose;
    int team;
    int zombie_class;
    int sequence;
    int layer_sequence, cycle;
    int reload;
    int incap;
    int life_state;
    int is_ghost;
} Netvars;

typedef struct {
    const char *name;
    void *cvar;
    int original;
    bool suppressed, access_failed;
} ManagedIntCvar;

typedef struct {
    bool valid, has_projection, from_arms;
    uint32_t vm_handle;
    float view[16], projection[16], world_corr[3][4], ref_base_origin[3], cam_origin[3];
    AdsArmsSyncStats last_arms_sync_stats;
    int32_t last_arms_gun_bones;
} AdsBoneCorrection;

enum { FLASHLIGHT_POSE = 3, RENDER_POSES = 4 };
typedef struct {
    const void *model;
    uint32_t vm_handle;
    struct {
        bool valid;
        int index;
        float local[3][4];
    } poses[RENDER_POSES];
} RenderAttachments;

typedef struct {
    HMODULE engine_module, client_module, material_module, studiorender_module;
    void *engine, *client, *entities, *events, *models, *model_render, *studio_render, *sound, *materials, *engine_vgui;
    void *cvar;
    Netvars net;
    ULONGLONG cvar_retry_after;
    EvoState evo;
    AdsConfig config;
    AdsState ads;
    wchar_t config_path[PLUGIN_PATH_SIZE], log_path[PLUGIN_PATH_SIZE];
    VtableHook bootstrap_hook, view_hook, draw_hook, studio_array_hook, studio_array1_hook, vm_hooks[MAX_VIEWMODEL_HOOKS];
    _Atomic(VtableEntry) draw_original, studio_array_original, studio_array1_original;
    GetClientModeFn get_client_mode;
    bool map_transitioning;
    void *active_ak47_vm, *active_arms_vm;
    uint32_t active_weapon_handle;
    int16_t active_model_index;
    _Atomic(void *) fast_vm_renderable, fast_arms_renderable;
    const char *active_arms_source;
    bool arms_lock_first_logged;
    void *ads_player, *ads_weapon;
    void *recoil_weapon;
    int last_weapon_clip;
    int shots_since_tick;
    ULONGLONG last_recoil_ms;
    float last_raw_punch[3];
    bool has_last_raw_punch, hipfire_suppress_jolt;
    VtableHook format_hooks[MAX_VIEWMODEL_HOOKS], punch_hooks[MAX_VIEWMODEL_HOOKS];
    RenderAttachments rendered;
    AdsBoneCorrection ads_bone_corr;
    unsigned ads_bone_epoch;
    const void *active_model;
    const void *gun_skeleton_model;
    int32_t gun_skeleton_numbones, gun_skeleton_base_bone;
    char gun_bone_names[MAX_DRAW_BONES][MAX_BONE_NAME_LEN];
    const void *evo_core_model;
    int evo_core_attach;
    uint32_t active_vm_handle, burst_handle;
    ULONGLONG vfx_clock_start, burst_started;
    VfxDriftPool drift_pool;
    ULONGLONG last_drift_ms;
    bool vfx_clock_started, burst_active, burst_is_levelup, d3d9_was_active;
    bool vfx_first_frame_logged;
    const void *shell_model;
    void *shell_vars[SHELL_MATERIAL_COUNT];
    float last_shell[3];
    float cam_origin[3], cam_angles[3];
    bool camera_valid;
    LARGE_INTEGER frame_frequency, last_frame;
    ULONGLONG hud_block_until;
    PendingFx pending[MAX_PENDING_FX];
    unsigned pending_count;
    unsigned registered;
    unsigned event_attempts;
    unsigned precached;
    bool configured;
    bool netvars_resolved;
    bool client_mode_probed;
    bool frame_running;
    bool reload_active, reload_is_tactical, reload_tactical_logged;
    bool r99_rapid_animation;
    // Keep cold ConVar bookkeeping out of the x86 draw fastpath layout.
    ManagedIntCvar sway_cvars[3];
    void *shoulder_cvar;
    bool shoulder;
} PluginState;

typedef struct {
    const void *model;
    const char *arms_source;
    void *viewmodel, *arms_vm, *active_weapon, *player;
    uint32_t viewmodel_handle, arms_vm_handle, weapon_handle;
    int16_t model_index;
    int local_index, weapon_index;
    int vm_seq, weapon_clip;
    float punch_angle[3];
    bool has_punch;
    bool holding_r99, holding_ak47, in_reload, incap, dead;
    bool vm_overlay_reload, vm_overlay_melee, vm_overlay_deploy, shove_pressed;
    float vm_deploy_cycle;
} GameContext;

typedef struct {
    int seq;
    float cycle, start;
} InspectTrack;

static struct {
    VtableHook sound_emit_hook;
    _Atomic(VtableEntry) sound_emit_original;
    int local_player_index, local_weapon_entindex, last_clip;
    int pending_low_clip;
    ULONGLONG low_until;
    bool local_r99, local_active_ak47, stopped, evo_disabled, started, init_logged, volume_ok;
    bool r99_lmb_was_down, r99_empty_sent;
    unsigned mute_attempts;
    uint32_t logged_audio_generation;
    ULONGLONG shoulder_active_ms, last_drawn_ms, started_ms, last_capture;
    unsigned plays, filter_skipped, indep, dedup_swallowed, vpk, fallback_mask;
    _Atomic unsigned ctrl_filtered;
    _Atomic DWORD last_control;
    unsigned hints;
    ULONGLONG last_shot, last_indep_ms, retry;
    void *volume, *mute, *weapon;
    int64_t qpc_freq, last_shot_qpc;
    uint16_t dt_ms[48];
    unsigned dt_count, nz_soundtime;
    float max_soundtime;
    float last_st;
    uint16_t st_dt_min, st_dt_max;
    bool have_st_dt;
    int local_viewmodel_entindex;
    bool inspect_playing, inspect_anim_active;
    InspectTrack inspect_base, inspect_layer;
    ULONGLONG inspect_started_ms, inspect_pending_until, inspect_seen_ms;
} audio_rt;

// Deduplicate across both the mixer and the native fallback.
// Track the equip boundary, not just a global sound cooldown.
static struct {
    int player, weapon, vm;
    void *held;
    ULONGLONG first_ms, equipped_ms;
    unsigned repeats, second_ms, gap_at_ms;
    float max_gap;
    ULONGLONG part_ms[FL_FORWARD-FL_OUT+1];
    bool heard, reported;
} deploy;

// The installed viewmodel binds KanouFlatline.Inspect to all three slots.
enum { VM_SEQ_ITEM_LOOP = 19, VM_SEQ_ITEM_LOOP_LAYER = 20, VM_SEQ_FIDGET = 37 };

static void stop_inspect_if_playing(void)
{
    audio_rt.inspect_pending_until = 0;
    if (!audio_rt.inspect_playing) return;
    flatline_audio_stop_inspect();
    audio_rt.inspect_playing = false;
}

static void reset_gunfire_runtime(void)
{
    audio_rt.low_until = 0;
    audio_rt.stopped = true;
    audio_rt.hints = 0;
    audio_rt.local_r99 = false;
    audio_rt.local_active_ak47 = false;
    audio_rt.r99_lmb_was_down = false;
    audio_rt.r99_empty_sent = false;
    audio_rt.last_clip = -1;
    audio_rt.shoulder_active_ms = 0;
    audio_rt.last_drawn_ms = 0;
    audio_rt.last_shot = 0; /* Preserve UI suppression through focus/weapon transitions. */
    audio_rt.last_shot_qpc = 0;
    audio_rt.last_st = 0;
    audio_rt.weapon = NULL;
    audio_rt.local_viewmodel_entindex = 0;
    audio_rt.inspect_anim_active = false;
    audio_rt.inspect_base = audio_rt.inspect_layer = (InspectTrack){0};
    audio_rt.inspect_pending_until = 0;
}

static void deactivate_gunfire_audio(void)
{
    stop_inspect_if_playing();
    if (!audio_rt.stopped) flatline_audio_stop_gunfire();
    reset_gunfire_runtime();
}

static void deactivate_audio(void)
{
    memset(&deploy,0,sizeof(deploy));
    flatline_audio_hard_stop();
    audio_rt.inspect_playing = false;
    reset_gunfire_runtime();
    audio_rt.evo_disabled = false;
}

static void sync_evo_disabled(bool disabled)
{
    if (disabled && !audio_rt.evo_disabled) flatline_audio_stop_evo();
    audio_rt.evo_disabled = disabled;
}

static PluginState plugin = {.sway_cvars = {
    {.name = "l4n_vm_sway"}, {.name = "l4n_vm_allow_movex"}, {.name = "l4n_vm_allow_camera_animation"}
}};
/* Accessed under the plugin lock, never from the DrawModelExecute fast path. */
static struct {
    EvoTrigger evo_deferred_trigger;
} evo_rt = {EVO_TRIGGER_NONE};

static struct {
    int net_vel, net_flags, net_ducking, net_ducked, net_view_z;
    const unsigned char *duck_button;
    bool has_prev_cam, has_prev_view_z;
    float prev_cam[3], prev_view_z;
    AdsLocoState state;
    bool muzzle_active;
    ULONGLONG muzzle_started_ms;
    uint32_t muzzle_seed, muzzle_seq;
} loco_rt;

static EvoWaiting waiting_si;

// Extended INI fields are selected only while processing a slot under the plugin lock.
static AdsConfig r99_config;
static wchar_t r99_path[PLUGIN_PATH_SIZE];
static bool active_r99;
static AdsConfig *slot_config(bool r99) { return r99 ? &r99_config : &plugin.config; }
static void reset_active_ads(void)
{
    const bool prev = ads_select_r99(active_r99);
    ads_reset(&plugin.ads, slot_config(active_r99));
    ads_select_r99(prev);
}

static void reset_evo_queue(void)
{
    waiting_si.count = 0;
    plugin.pending_count = 0;
    evo_rt.evo_deferred_trigger = EVO_TRIGGER_NONE;
}
static EvoSoundBag evo_sound_bags[3];
static bool evo_sound_bags_ready;

typedef struct { ULONGLONG last_ms; double phase; } FlowClock;
static FlowClock vm_flow, world_flow;

typedef struct {
    unsigned atk_idx, tail_idx;
    EvoTrigger trigger;
} R99PendingFx;

/* Independent R-99 Party Starter evolution runtime (strictly isolated from Flatline). */
static struct {
    EvoState evo;
    R99PanelState panels;
    R99VfxState fx;
    bool fx_trigger;
    EvoWaiting waiting_si;
    R99PendingFx pending[MAX_PENDING_FX];
    unsigned pending_count;
    EvoTrigger deferred_trigger;
    EvoSoundBag atk_bags[3], tail_bags[3];
    bool sound_bags_ready;
} r99_evo_rt;

static void r99_reset_evo_queue(void)
{
    // Entropy only at queue reset; no per-draw changes to the shared simulation.
    LARGE_INTEGER stamp={0};
    QueryPerformanceCounter(&stamp);
    r99_evo_rt.fx=(R99VfxState){.run_seed=stamp.LowPart^(unsigned)stamp.HighPart^GetCurrentProcessId()};
    r99_evo_rt.fx_trigger=false;
    r99_evo_rt.waiting_si.count = 0;
    r99_evo_rt.pending_count = 0;
    r99_evo_rt.deferred_trigger = EVO_TRIGGER_NONE;
}

static void r99_ensure_evo_sound_bags(void)
{
    if (r99_evo_rt.sound_bags_ready)
        return;
    const uint64_t tick = GetTickCount64();
    const uint32_t seed = (uint32_t)tick ^ (uint32_t)(tick >> 32) ^
                          ((uint32_t)GetCurrentProcessId() * 0x9E3779B1u);
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t phase_seed = seed + i * 0x9E3779B9u;
        evo_sound_bag_init(&r99_evo_rt.atk_bags[i], 2, phase_seed + 0x517CC1B7u);
        evo_sound_bag_init(&r99_evo_rt.tail_bags[i], i == 2 ? 3 : 2, phase_seed + 0xB5297A4Du);
    }
    r99_evo_rt.sound_bags_ready = true;
}

static void r99_reset_evo_sound_bags(void)
{
    r99_ensure_evo_sound_bags();
    for (unsigned i = 0; i < 3; ++i) {
        evo_sound_bag_reset(&r99_evo_rt.atk_bags[i]);
        evo_sound_bag_reset(&r99_evo_rt.tail_bags[i]);
    }
}

static unsigned r99_next_layer(EvoSoundBag *bag)
{
    /* Cross-bag repeat suppression would lock two 2-way selectors in phase. */
    if (bag->cursor == bag->count)
        evo_sound_bag_reset(bag);
    return evo_sound_bag_next(bag);
}

static void r99_pick_evo_layers(unsigned stage, unsigned *atk_idx, unsigned *tail_idx)
{
    r99_ensure_evo_sound_bags();
    const unsigned i = stage == 1 ? 0 : stage == 2 ? 1 : 2;
    *atk_idx = 2 * i + r99_next_layer(&r99_evo_rt.atk_bags[i]);
    *tail_idx = 2 * i + r99_next_layer(&r99_evo_rt.tail_bags[i]);
}

static CRITICAL_SECTION lock;
static INIT_ONCE lock_once = INIT_ONCE_STATIC_INIT;
static _Thread_local char hud_menu[8192];

static const char title[] = "Kanouaya的皮肤";
static const char *const events[] = {
    "infected_death", "player_death", "witch_killed", "tank_killed",
    "round_start", "map_transition", "game_newmap", "weapon_fire"
};
enum { EVENT_COUNT = sizeof(events) / sizeof(*events), ALL_EVENTS = (1u << EVENT_COUNT) - 1u };
#define PLUGIN_VERSION "0.9.8"

#define EVO_SOUND_DIR "ui/apex_flatline_toptier_kanou/"
#define SOUND_DIR "weapons/apex_flatline_toptier_kanou/"
static const char *const sounds[SOUND_COUNT] = {
    EVO_SOUND_DIR "evo_lvl1_01.wav", EVO_SOUND_DIR "evo_lvl1_02.wav",
    EVO_SOUND_DIR "evo_lvl2_01.wav", EVO_SOUND_DIR "evo_lvl2_02.wav",
    EVO_SOUND_DIR "evo_lvl3_01.wav", EVO_SOUND_DIR "evo_lvl3_02.wav", EVO_SOUND_DIR "evo_lvl3_03.wav",
    SOUND_DIR "optic_attach_1x.wav", SOUND_DIR "optic_attach_2x.wav", SOUND_DIR "optic_drop.wav",
    EVO_SOUND_DIR "lowammo_early.wav", EVO_SOUND_DIR "lowammo_late.wav", EVO_SOUND_DIR "lowammo_last.wav"
};
#undef EVO_SOUND_DIR
#undef SOUND_DIR
static const float sound_volumes[SOUND_COUNT] = {
    1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f,
    1.00f, 1.00f, 1.00f
};

static void ensure_evo_sound_bags(void)
{
    if (evo_sound_bags_ready)
        return;
    const uint64_t tick = GetTickCount64();
    const uint32_t seed = (uint32_t)tick ^ (uint32_t)(tick >> 32) ^
                          ((uint32_t)GetCurrentProcessId() * 0x85EBCA6Bu);
    evo_sound_bag_init(&evo_sound_bags[0], 2, seed + 0x9E3779B9u);
    evo_sound_bag_init(&evo_sound_bags[1], 2, seed + 0x3C6EF372u);
    evo_sound_bag_init(&evo_sound_bags[2], 3, seed + 0xDAA66D2Bu);
    evo_sound_bags_ready = true;
}

static void reset_evo_sound_bags(void)
{
    ensure_evo_sound_bags();
    for (unsigned i = 0; i < sizeof(evo_sound_bags) / sizeof(*evo_sound_bags); ++i)
        evo_sound_bag_reset(&evo_sound_bags[i]);
}

static SoundCue pick_evo_sound(unsigned stage)
{
    ensure_evo_sound_bags();
    if (stage == 1)
        return (SoundCue)(SOUND_EVO_LVL1_01 + evo_sound_bag_next(&evo_sound_bags[0]));
    if (stage == 2)
        return (SoundCue)(SOUND_EVO_LVL2_01 + evo_sound_bag_next(&evo_sound_bags[1]));
    return (SoundCue)(SOUND_EVO_LVL3_01 + evo_sound_bag_next(&evo_sound_bags[2]));
}

static BOOL CALLBACK init_lock(PINIT_ONCE once, PVOID param, PVOID *context)
{
    (void)once;
    (void)param;
    (void)context;
    InitializeCriticalSection(&lock);
    return TRUE;
}

// Only the thread performing the fallback lookup must bypass formatting.
static _Thread_local bool in_internal_attach_query;
static _Thread_local unsigned plugin_lock_depth;

static void lock_plugin(void)
{
    InitOnceExecuteOnce(&lock_once, init_lock, NULL, NULL);
    if (!plugin_lock_depth) EnterCriticalSection(&lock);
    ++plugin_lock_depth;
}

static void unlock_plugin(void)
{
    if (!--plugin_lock_depth) LeaveCriticalSection(&lock);
}

static bool rebind_runtime(bool defer_client_mode);

static void reset_drift(void)
{
    vfx_drift_reset(&plugin.drift_pool);
    plugin.last_drift_ms = 0;
}

static void reset_raw_punch_tracking(void)
{
    memset(plugin.last_raw_punch, 0, sizeof(plugin.last_raw_punch));
    plugin.has_last_raw_punch = false;
}

static ShellEjectPool shell_eject_pool;

typedef struct {
    uint64_t born_us;
    float origin[3], x[3], y[3], z[3], player_vel[3];
    uint32_t seed;
    bool active;
} R99MuzzleItem;

typedef struct {
    R99MuzzleItem items[R99_MUZZLE_SHOT_MAX];
    unsigned next, pending;
    uint32_t seq;
    uint64_t requested_us;
} R99MuzzlePool;

static R99MuzzlePool r99_muzzle_pool;

static void r99_muzzle_request(R99MuzzlePool *p, uint64_t now_us)
{
    if (p->pending < R99_MUZZLE_SHOT_MAX)
        ++p->pending;
    ++p->seq;
    p->requested_us = now_us;
}

static void r99_muzzle_spawn(R99MuzzlePool *p, const float m[3][4], const float player_vel[3], uint64_t now_us)
{
    if (now_us < p->requested_us)
        return;
    if (now_us - p->requested_us > 150000)
        p->pending = 0;
    while (p->pending) {
        const uint32_t seq = p->seq - --p->pending;
        R99MuzzleItem *it = &p->items[p->next];
        p->next = (p->next + 1u) % R99_MUZZLE_SHOT_MAX;
        it->born_us = now_us;
        it->active = true;
        it->seed = (seq * 0x9E3779B9u) ^ (uint32_t)now_us;
        for (int i = 0; i < 3; ++i) {
            it->x[i] = m[i][0];
            it->y[i] = m[i][1];
            it->z[i] = m[i][2];
            it->origin[i] = m[i][3];
            it->player_vel[i] = player_vel[i];
        }
    }
}

static bool r99_muzzle_has_live(const R99MuzzlePool *p, uint64_t now_us)
{
    if (p->pending)
        return true;
    for (unsigned i = 0; i < R99_MUZZLE_SHOT_MAX; ++i) {
        const R99MuzzleItem *it = &p->items[i];
        if (it->active && now_us >= it->born_us && (now_us - it->born_us) < 400000u)
            return true;
    }
    return false;
}

static void r99_muzzle_sample(const R99MuzzlePool *p, uint64_t now_us, VfxSimInput *sim)
{
    sim->r99_muzzle_count = 0;
    for (unsigned i = 0; i < R99_MUZZLE_SHOT_MAX; ++i) {
        const R99MuzzleItem *it = &p->items[i];
        if (!it->active || now_us < it->born_us)
            continue;
        const float age = (float)(now_us - it->born_us) * 1e-6f;
        if (age >= 0.40f)
            continue;
        R99MuzzleShot *out = &sim->r99_muzzle_shots[sim->r99_muzzle_count++];
        out->age = age;
        out->seed = it->seed;
        memcpy(out->origin, it->origin, sizeof(out->origin));
        memcpy(out->x, it->x, sizeof(out->x));
        memcpy(out->y, it->y, sizeof(out->y));
        memcpy(out->z, it->z, sizeof(out->z));
        memcpy(out->player_vel, it->player_vel, sizeof(out->player_vel));
    }
}
static bool flatline_materials_prepared;

// Called under the plugin lock. Keep elapsed time continuous if the clock changes.
static uint64_t shell_clock_us(void)
{
    static uint64_t last_raw, elapsed;
    static bool was_qpc;
    LARGE_INTEGER counter;
    const LONGLONG hz = plugin.frame_frequency.QuadPart;
    const bool qpc = hz > 0 && QueryPerformanceCounter(&counter);
    const uint64_t raw = qpc ? (uint64_t)((double)counter.QuadPart * 1000000.0 / hz)
                             : GetTickCount64() * 1000ULL;
    if (!last_raw)
        elapsed = raw;
    else if (qpc == was_qpc && raw >= last_raw)
        elapsed += raw - last_raw;
    last_raw = raw;
    was_qpc = qpc;
    return elapsed;
}

static void discard_vfx(bool all)
{
    plugin.reload_active = false;
    plugin.reload_is_tactical = false;
    plugin.reload_tactical_logged = false;
    plugin.shots_since_tick = 0;
    atomic_store_explicit(&plugin.fast_vm_renderable, NULL, memory_order_relaxed);
    atomic_store_explicit(&plugin.fast_arms_renderable, NULL, memory_order_relaxed);
    plugin.ads_bone_corr.valid = false;
    ++plugin.ads_bone_epoch;
    plugin.rendered = (RenderAttachments){0};
    plugin.active_arms_vm = NULL;
    plugin.active_arms_source = NULL;
    plugin.gun_skeleton_model = NULL;
    plugin.gun_skeleton_numbones = 0;
    plugin.gun_skeleton_base_bone = -1;
    plugin.burst_active = false;
    plugin.hipfire_suppress_jolt = false;
    loco_rt.muzzle_active = false;
    shell_eject_pool = (ShellEjectPool){0};
    r99_muzzle_pool = (R99MuzzlePool){0};
    reset_raw_punch_tracking();
    reset_drift();
    if(all) vfx_d3d9_discard_frames();
    else vfx_d3d9_discard_viewmodel();
}

static void track_pbr_ammo(const void *weapon, int clip);

static void reset_recoil_tracking(void)
{
    track_pbr_ammo(NULL, -1);
    plugin.recoil_weapon = NULL;
    plugin.last_weapon_clip = -1;
    plugin.shots_since_tick = 0;
    plugin.reload_tactical_logged = false;
    plugin.last_recoil_ms = 0;
    reset_raw_punch_tracking();
}

static void trigger_recoil_once(ULONGLONG now)
{
    if (!plugin.shoulder && now >= plugin.last_recoil_ms + 40) {
        const uint64_t now_us = shell_clock_us();
        shell_eject_request(&shell_eject_pool, now_us);
        if (active_r99)
            r99_muzzle_request(&r99_muzzle_pool, now_us);
        ads_trigger_recoil(&plugin.ads);
        plugin.last_recoil_ms = now;
        loco_rt.muzzle_active = true;
        loco_rt.muzzle_started_ms = now;
        loco_rt.muzzle_seed = (++loco_rt.muzzle_seq * 0x9E3779B9u) ^ (uint32_t)now;
    }
}

// World draws can run independently of the viewmodel and of menu callbacks.
static _Atomic unsigned world_skin, r99_world_skin;

static unsigned r99_skin_count(void)
{
    PBRD3D9Stats stats=pbr_d3d9_get_r99_stats();
    return stats.pack_loaded ? stats.skin_count : 0;
}

static unsigned r99_current_skin(void)
{
    return r99_config.skin_variant==1 && r99_skin_count()>=2 ? 1u : 0u;
}

static _Atomic unsigned world_diag;
// Render callbacks publish only counters. The game thread owns logging.
enum { RW_NAME=1, RW_MATCH=2, RW_MAIN=4, RW_ROOT=8, RW_POSE=16,
       RW_CAMERA=32, RW_SUBMIT=64, RW_RIGID=128, RW_NOSHADOW=256, RW_ARRAY=512,
       RW_ARRAY_COLOR=1024, RW_ARRAY_SENT=2048, RW_BAD_POSE=4096, RW_ARRAY_FAIL=8192,
       RW_ARRAY_SKIP=16384, RW_DEPTH=32768, RW_OUTLINE=65536, RW_OTHER=131072, RW_ARRAY1=262144 };
static _Atomic unsigned rw_array_flags,rw_stride;
static _Atomic unsigned rw_path, rw_flags;
static unsigned rw_last_path, rw_last_selection, rw_last_draw, rw_start_draw, rw_reports;
static ULONGLONG rw_next;
static void rw_mark(unsigned bits)
{
    if((atomic_load_explicit(&rw_path,memory_order_relaxed)&bits)!=bits)
        atomic_fetch_or_explicit(&rw_path,bits,memory_order_relaxed);
}
typedef struct {
    void *materials;
    unsigned stage;
    ULONGLONG start, burst;
    bool active, levelup;
    float poses[EVO_VENT_COUNT];
    float r99_metal, r99_gloss, r99_dark, r99_vfx_bright, r99_emissive;
    uint8_t r99_optic;
    PBRFrameSnapshot pbr;
    R99FxFrame r99_fx; // Flatline consumes only the prefix.
} WorldFrame;
static WorldFrame world_frame;
static SRWLOCK world_lock=SRWLOCK_INIT;

typedef struct {
    void *materials, *entities;
    uintptr_t client_base;
    int mode, team_off, life_off, ghost_off;
    uint32_t frame_id;
    float cam_origin[3], cam_forward[3];
} ThreatCapture;
static ThreatCapture threat_cap;
static SRWLOCK threat_lock = SRWLOCK_INIT;
static _Atomic int threat_active;
static _Atomic uint32_t threat_draws;
static _Atomic unsigned th_diag_calls, th_diag_flags, th_diag_cone, th_diag_matched, th_diag_sub;

static void publish_world(void);
static void clear_world(void)
{
    AcquireSRWLockExclusive(&world_lock);
    world_frame.materials=NULL;
    ReleaseSRWLockExclusive(&world_lock);
    AcquireSRWLockExclusive(&threat_lock);
    threat_cap.materials = NULL;
    threat_cap.entities = NULL;
    threat_cap.mode = R99_THREAT_OFF;
    atomic_store_explicit(&threat_active, 0, memory_order_release);
    ReleaseSRWLockExclusive(&threat_lock);
}

static bool verbose_log;
static bool save_config(void);
static void init_config(void)
{
    if (plugin.configured)
        return;
    plugin.configured = true;
    ads_select_r99(true);
    ads_config_defaults(&r99_config);
    ads_select_r99(false);
    ads_config_defaults(&plugin.config);
    evo_reset_score(&plugin.evo);
    evo_reset_score(&r99_evo_rt.evo);
    r99_panel_reset(&r99_evo_rt.panels, 0);
    reset_evo_queue();
    r99_reset_evo_queue();
    reset_evo_sound_bags();
    r99_reset_evo_sound_bags();
    wchar_t path[PLUGIN_PATH_SIZE];
    const DWORD len = GetModuleFileNameW(NULL, path, (DWORD)(sizeof(path) / sizeof(*path)));
    wchar_t *slash = len && len < sizeof(path) / sizeof(*path) ? wcsrchr(path, L'\\') : NULL;
    if (slash && (size_t)(slash - path) + 64 < sizeof(path) / sizeof(*path)) {
        wcscpy(slash + 1, L"left4dead2");
        CreateDirectoryW(path, NULL);
        wcscat(path, L"\\neko");
        CreateDirectoryW(path, NULL);
        swprintf(plugin.config_path, PLUGIN_PATH_SIZE, L"%ls\\kanouaya_flatline.ini", path);
        swprintf(plugin.log_path, PLUGIN_PATH_SIZE, L"%ls\\kanouaya_skin.log", path);
        wchar_t opt[2];
        verbose_log = GetEnvironmentVariableW(L"FLATLINE_DEBUG", opt, 2)==1 && opt[0]==L'1';
        if (!ads_config_load_ini(&plugin.config, plugin.config_path)) {
            wchar_t legacy_cfg[PLUGIN_PATH_SIZE];
            if (swprintf(legacy_cfg, PLUGIN_PATH_SIZE, L"%ls\\flatline_evo_config.ini", path) > 0)
                ads_config_load_ini(&plugin.config, legacy_cfg);
        }
    }
    if (slash && plugin.config_path[0]) {
        swprintf(r99_path, PLUGIN_PATH_SIZE, L"%ls\\kanouaya_r99.ini", path);
        ads_select_r99(true);
        if (!ads_config_load_ini(&r99_config, r99_path) && GetFileAttributesW(r99_path) == INVALID_FILE_ATTRIBUTES &&
            GetLastError() == ERROR_FILE_NOT_FOUND)
            save_config();
        ads_select_r99(false);
    }
    atomic_store_explicit(&world_skin, plugin.config.skin_variant, memory_order_relaxed);
    ads_reset(&plugin.ads, &plugin.config);
    ads_loco_reset(&loco_rt.state);
    loco_rt.has_prev_cam = false;
    loco_rt.has_prev_view_z = false;
    loco_rt.muzzle_active = false;
    shell_eject_pool = (ShellEjectPool){0};
    r99_muzzle_pool = (R99MuzzlePool){0};
}

// All log writes occur under lock.
static void log_line(const char *format, ...)
{
    if (!plugin.log_path[0])
        return;
    SYSTEMTIME time;
    GetLocalTime(&time);
    char line[2048];
    int n = snprintf(line,sizeof(line),"[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
        time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
    if(n<0 || n>=(int)sizeof(line)-1) return;
    va_list args;
    va_start(args,format);
    int len=vsnprintf(line+n,sizeof(line)-n,format,args);
    va_end(args);
    if(len<0) return;
    n += len < (int)sizeof(line)-n ? len : (int)sizeof(line)-n-1;
    line[n++]='\n';
    static SRWLOCK log_lock=SRWLOCK_INIT;
    AcquireSRWLockExclusive(&log_lock);
    bool ok=false;
    for(unsigned attempt=0;attempt<2;attempt++) {
        HANDLE f=CreateFileW(plugin.log_path,FILE_APPEND_DATA|FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
        if(f==INVALID_HANDLE_VALUE) break;
        LARGE_INTEGER size;
        if(!GetFileSizeEx(f,&size)){CloseHandle(f);break;}
        if(size.QuadPart+n<=512*1024) {
            DWORD wrote=0;
            ok=WriteFile(f,line,(DWORD)n,&wrote,NULL) && wrote==(DWORD)n;
            CloseHandle(f);
            break;
        }
        CloseHandle(f);
        wchar_t old[PLUGIN_PATH_SIZE+8];
        if(attempt || swprintf(old,PLUGIN_PATH_SIZE+8,L"%ls.1",plugin.log_path)<0 ||
           !MoveFileExW(plugin.log_path,old,MOVEFILE_REPLACE_EXISTING)) break;
    }
    ReleaseSRWLockExclusive(&log_lock);
    if(!ok) OutputDebugStringA("Flatline: log write or rotation failed\n");
}

#define TRACE_LOG(...) do { if(verbose_log) log_line(__VA_ARGS__); } while(0)

static bool save_config(void)
{
    const wchar_t *path = ads_is_r99() ? r99_path : plugin.config_path;
    wchar_t temporary[PLUGIN_PATH_SIZE];
    if (!path[0] ||
        swprintf(temporary, PLUGIN_PATH_SIZE, L"%ls.tmp", path) < 0)
        return false;
    if (ads_config_save_ini(slot_config(ads_is_r99()), temporary) &&
        MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temporary);
    log_line("cannot persist %ls", path);
    return false;
}

static bool memory_access(const void *ptr, size_t size, bool write)
{
    if (!ptr || !size)
        return false;
    uintptr_t cursor = (uintptr_t)ptr;
    size_t remaining = size;
    while (remaining > 0) {
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQuery((const void *)cursor, &info, sizeof(info)) || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;

        const DWORD access = info.Protect & 0xff;
        if (access == PAGE_EXECUTE)
            return false;
        if (write && access != PAGE_READWRITE && access != PAGE_WRITECOPY &&
            access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY)
            return false;
        const size_t offset = cursor - (uintptr_t)info.BaseAddress;
        if (offset >= info.RegionSize)
            return false;
        const size_t available = info.RegionSize - offset;
        if (available >= remaining)
            return true;
        cursor += available;
        remaining -= available;
    }
    return true;
}

static bool executable_address(const void *ptr)
{
    MEMORY_BASIC_INFORMATION info;
    if (!ptr || !VirtualQuery(ptr, &info, sizeof(info)) || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const DWORD access = info.Protect & 0xff;
    return access == PAGE_EXECUTE || access == PAGE_EXECUTE_READ ||
           access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
}

static VtableEntry *vtable_of(void *object)
{
    VtableEntry *table = NULL;
    if (memory_access(object, sizeof(table), false))
        memcpy(&table, object, sizeof(table));
    return table;
}

static VtableEntry vslot(void *object, unsigned slot)
{
    const VtableEntry *table = vtable_of(object);
    if (!memory_access(table, (slot + 1) * sizeof(*table), false) ||
        !executable_address((const void *)table[slot]))
        return NULL;
    return table[slot];
}

#define METHOD(type, object, slot) ((type)vslot((object), (slot)))

static bool vtable_hook_install(VtableHook *hook, VtableEntry *table, unsigned index,
                                VtableEntry replacement, _Atomic(VtableEntry) *published_original)
{
    if (!memory_access(table, (index + 1) * sizeof(*table), false))
        return false;
    VtableEntry *slot = &table[index];
    if (hook->slot)
        return hook->slot == slot && *slot == replacement;
    const VtableEntry original = *slot;
    if (original == replacement || !executable_address((const void *)original))
        return false;
    DWORD protection;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection))
        return false;
    *hook = (VtableHook){.slot = slot, .original = original, .replacement = replacement};
    // A lock-free hook can be called as soon as the new slot is published.
    if (published_original)
        atomic_store_explicit(published_original, original, memory_order_release);
    void *previous = InterlockedCompareExchangePointer((void *volatile *)slot,
                                                        (void *)replacement, (void *)original);
    DWORD ignored;
    VirtualProtect(slot, sizeof(*slot), protection, &ignored);
    if (previous == (void *)original)
        return true;
    *hook = (VtableHook){0};
    return false;
}

static bool vtable_hook_uninstall(VtableHook *hook)
{
    VtableEntry *slot = hook->slot;
    if (!memory_access(slot, sizeof(*slot), false) || *slot != hook->replacement) {
        *hook = (VtableHook){0};
        return true;
    }
    DWORD protection;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection))
        return false;
    InterlockedCompareExchangePointer((void *volatile *)slot, (void *)hook->original,
                                      (void *)hook->replacement);
    DWORD ignored;
    VirtualProtect(slot, sizeof(*slot), protection, &ignored);
    *hook = (VtableHook){0};
    return true;
}

static void *bind_interface(HMODULE module, const char *version)
{
    CreateInterfaceFn factory = module ?
        (CreateInterfaceFn)(void *)GetProcAddress(module, "CreateInterface") : NULL;
    void *value = factory ? factory(version, NULL) : NULL;
    TRACE_LOG("CreateInterface %s = %p", version, value);
    return value;
}

static void bind_ads_cvars(bool initial)
{
    typedef void *(SDK_THISCALL *FindCvar)(void *, const char *);
    FindCvar find = METHOD(FindCvar, plugin.cvar, CVAR_FindVar);
    if (find && !plugin.shoulder_cvar)
        plugin.shoulder_cvar = find(plugin.cvar, "c_thirdpersonshoulder");
    for (unsigned i = 0; i < sizeof(plugin.sway_cvars) / sizeof(*plugin.sway_cvars); ++i) {
        ManagedIntCvar *managed = &plugin.sway_cvars[i];
        if (!managed->cvar) {
            managed->cvar = find ? find(plugin.cvar, managed->name) : NULL;
            if (initial || managed->cvar)
                log_line("ADS cvar %s bound=%d cvar=%p", managed->name, managed->cvar != NULL, managed->cvar);
        }
    }
    plugin.cvar_retry_after = GetTickCount64() + 1000;
}

static bool read_cvar_value(void *cvar, int offset, void *value)
{
    if (!cvar) return false;
    const unsigned char *parent = (const unsigned char *)cvar + CONVAR_PARENT_OFFSET;
    const unsigned char *root;
    if (!memory_access(parent, sizeof(root), false))
        return false;
    memcpy(&root, parent, sizeof(root));
    if (!root || !memory_access(root + offset, sizeof(uint32_t), false))
        return false;
    memcpy(value, root + offset, sizeof(uint32_t));
    return true;
}

static bool read_cvar_int(void *cvar, int *value)
{
    return read_cvar_value(cvar, CONVAR_INT_OFFSET, value);
}

static void update_managed_cvar(ManagedIntCvar *managed, bool suppress)
{
    if (!managed->cvar || (!suppress && !managed->suppressed))
        return;
    typedef void (SDK_THISCALL *SetInt)(void *, int);
    void *iconvar = (unsigned char *)managed->cvar + CONVAR_ICONVAR_OFFSET;
    const int target = suppress ? 0 : managed->original;
    int current;
    const bool readable = read_cvar_int(managed->cvar, &current);
    SetInt set = readable && current != target ? METHOD(SetInt, iconvar, ICONVAR_SetValue_Int) : NULL;
    if (!readable || (current != target && !set)) {
        if (!managed->access_failed)
            log_line("ADS cvar %s %s failed: unusable ConVar ABI", managed->name, suppress ? "suppress" : "restore");
        managed->access_failed = true;
        return;
    }
    managed->access_failed = false;
    if (suppress && !managed->suppressed) {
        managed->original = current;
        log_line("ADS cvar %s suppressed original=%d value=0", managed->name, current);
    } else if (!suppress) {
        log_line("ADS cvar %s restored value=%d", managed->name, target);
    }
    managed->suppressed = suppress;
    if (set)
        set(iconvar, target);
}

static void update_ads_cvars(bool suppress, bool inspecting)
{
    for (unsigned i = 0; i < sizeof(plugin.sway_cvars) / sizeof(*plugin.sway_cvars); ++i)
        update_managed_cvar(&plugin.sway_cvars[i], suppress || (inspecting && i < 2));
}

// A transition can span many inactive frames and multiple game_newmap events.
static bool chapter_pending;

static bool in_game(void)
{
    BoolMethod connected = METHOD(BoolMethod, plugin.engine, ENGINE_IsConnected);
    BoolMethod playing = METHOD(BoolMethod, plugin.engine, ENGINE_IsInGame);
    if (!connected || !playing)
        return false;
    if (!connected(plugin.engine)) {
        // After leaving a server, even a same-name BSP is a new session.
        if (!chapter_pending) {
            plugin.evo.level_name[0] = 0;
            r99_evo_rt.evo.level_name[0] = 0;
        }
        return false;
    }
    return playing(plugin.engine);
}

static struct {
    const ClientClass *cls;
    const RecvProp *data, *deferred;
    bool read_ok, warned, rank_warned;
    unsigned passes, attempts;
    int offset[15], index, cursor;
    uint64_t next;
    LytTrack track;
    LytSounds sounds;
    uint64_t settled_feed[7]; // By SI type, only for the initial HUD -> native handoff.
    bool native, announced;
} lyt;

static void lyt_reset(void)
{
    memset(&lyt.track, 0, sizeof(lyt.track));
    lyt.sounds = (LytSounds){0};
    memset(lyt.settled_feed,0,sizeof(lyt.settled_feed));
    lyt.index = lyt.cursor = 0;
    lyt.read_ok = lyt.warned = lyt.rank_warned = false;
    lyt.passes = lyt.attempts = 0;
    lyt.next = 0;
    lyt.native = lyt.announced = false;
}

static void r99_sync_start_stage(bool animate)
{
    const bool prev = ads_select_r99(true);
    r99_evo_rt.evo.start_max = ads_chapter_options()->start_max;
    evo_sync_tier_pts(&r99_evo_rt.evo, ads_config_evo_pts_get(ADS_EVO_TIER));
    evo_tick(&r99_evo_rt.evo, 0.f);
    if (!animate)
        r99_panel_reset(&r99_evo_rt.panels, r99_evo_rt.evo.stage);
    else if (r99_evo_rt.evo.stage > r99_evo_rt.panels.stage)
        r99_evo_rt.fx_trigger=true;
    ads_select_r99(prev);
}

static void sync_start_stage(void)
{
    const bool prev = ads_select_r99(false);
    plugin.evo.start_max = ads_chapter_options()->start_max;
    evo_sync_tier_pts(&plugin.evo, ads_config_evo_pts_get(ADS_EVO_TIER));
    evo_tick(&plugin.evo, 0.f);
    ads_select_r99(prev);
}

static void rotate_skin(void)
{
    ChapterOptions *opt = ads_chapter_options();
    const unsigned current = (unsigned)plugin.config.skin_variant;
    const unsigned all = (1u << PBR_SKINS) - 1u;
    if (opt->skins_used == all)
        opt->skins_used = 0;
    unsigned choices[PBR_SKINS], count = 0;
    for (unsigned i = 0; i < PBR_SKINS; ++i)
        if (i != current && !(opt->skins_used & (1u << i)))
            choices[count++] = i;
    if (!count)
        return;
    LARGE_INTEGER counter = {0};
    QueryPerformanceCounter(&counter);
    const unsigned next = choices[(counter.LowPart ^ (unsigned)GetTickCount64()) % count];
    opt->skins_used |= 1u << next;
    plugin.config.skin_variant = (int)next;
    atomic_store_explicit(&world_skin, next, memory_order_relaxed);
    log_line("chapter skin=%u->%u used=%u", current, next, opt->skins_used);
}

static void reset_r99_lens_alpha(bool restore);

static void update_level(void)
{
    NameMethod get_level = METHOD(NameMethod, plugin.engine, ENGINE013_GetLevelName);
    const char *name = get_level ? get_level(plugin.engine) : NULL;
    const uint64_t score = plugin.evo.score, encore = plugin.evo.encore_count;
    const uint64_t r99_score = r99_evo_rt.evo.score, r99_encore = r99_evo_rt.evo.encore_count;
    if (evo_on_level_name(&plugin.evo, name)) {
        evo_on_level_name(&r99_evo_rt.evo, name);
        flatline_materials_prepared = false;
        atomic_store(&world_diag,0);
        atomic_store(&rw_path,0);
        atomic_store(&rw_flags,0);
        atomic_store(&rw_array_flags,0);
        atomic_store(&rw_stride,0);
        rw_last_path=rw_last_selection=rw_last_draw=~0u;
        rw_start_draw=pbr_d3d9_get_r99_stats().world_draws;
        rw_reports=0;
        rw_next=GetTickCount64()+1000;
        const bool carry = chapter_pending;
        chapter_pending = false;
        if (carry) {
            plugin.evo.score = score;
            plugin.evo.encore_count = encore;
            r99_evo_rt.evo.score = r99_score;
            r99_evo_rt.evo.encore_count = r99_encore;
        }
        sync_start_stage();
        r99_sync_start_stage(false);
        const bool previous_slot=ads_select_r99(false);
        if (ads_chapter_options()->random_skin) {
            rotate_skin();
            if (!save_config())
                log_line("chapter skin history not persisted");
        }
        ads_select_r99(true);
        if(ads_r99_rotate_skin(&r99_config,r99_skin_count()) && !save_config())
            log_line("R99 chapter skin history not persisted");
        ads_select_r99(previous_slot);
        lyt_reset();
        deactivate_audio();
        reset_evo_sound_bags();
        r99_reset_evo_sound_bags();
        discard_vfx(true);
        reset_recoil_tracking();
        update_ads_cvars(false, false);
        plugin.map_transitioning = false;
        reset_evo_queue();
        r99_reset_evo_queue();
        plugin.shell_model = NULL;
    reset_r99_lens_alpha(false);
        plugin.precached = 0;
        reset_active_ads();
        ads_loco_reset(&loco_rt.state);
        loco_rt.has_prev_cam = false;
        loco_rt.has_prev_view_z = false;
        log_line("level=%s score_reset=%d score=%" PRIu64 " stage=%u skin=%d r99_score=%" PRIu64 " r99_stage=%u",
                 plugin.evo.level_name, !carry, plugin.evo.score, plugin.evo.stage, plugin.config.skin_variant,
                 r99_evo_rt.evo.score, r99_evo_rt.evo.stage);
        log_line("EvoDiag active local_limit=60 other_limit=20 window_ms=60000");
    }
}

enum { MAX_CLASS_LIST = 1024, MAX_TABLE_DEPTH = 24, MAX_NETVAR_OFFSET = 65535 };

static bool valid_table(const RecvTable *table)
{
    return memory_access(table, sizeof(*table), false) && table->m_pNetTableName &&
           table->m_nProps > 0 && table->m_nProps <= SDK_MAX_DATATABLE_PROPS &&
           memory_access(table->m_pProps, (size_t)table->m_nProps * sizeof(RecvProp), false);
}

static const RecvTable *find_table(const RecvTable *table, const char *name,
                                  unsigned depth, unsigned *remaining)
{
    if (!*remaining || !depth || !valid_table(table))
        return NULL;
    --*remaining;
    if (!strcmp(table->m_pNetTableName, name))
        return table;
    for (int i = 0; i < table->m_nProps; ++i) {
        const RecvProp *prop = &table->m_pProps[i];
        if (prop->m_RecvType == SDK_DPT_DATATABLE) {
            const RecvTable *child = find_table(prop->m_pDataTable, name, depth - 1, remaining);
            if (child)
                return child;
        }
    }
    return NULL;
}

static const RecvProp *find_prop(const RecvTable *table, const char *name, int base,
                                unsigned depth, unsigned *remaining, int *offset)
{
    if (!*remaining || !depth || !valid_table(table))
        return NULL;
    --*remaining;

    const bool allow_array_elem = strchr(name, '[') != NULL;
    for (int i = 0; i < table->m_nProps; ++i) {
        const RecvProp *prop = &table->m_pProps[i];
        if (prop->m_pVarName && (allow_array_elem || !prop->m_bInsideArray) &&
            !strcmp(prop->m_pVarName, name) &&
            prop->m_Offset >= 0 && prop->m_Offset <= MAX_NETVAR_OFFSET - base) {
            *offset = base + prop->m_Offset;
            return prop;
        }
    }
    for (int i = 0; i < table->m_nProps; ++i) {
        const RecvProp *prop = &table->m_pProps[i];
        if (prop->m_RecvType == SDK_DPT_DATATABLE && prop->m_Offset >= 0 &&
            prop->m_Offset <= MAX_NETVAR_OFFSET - base) {
            const RecvProp *child = find_prop(prop->m_pDataTable, name, base + prop->m_Offset,
                                              depth - 1, remaining, offset);
            if (child)
                return child;
        }
    }
    return NULL;
}

static int netvar(const ClientClass *classes, const char *table_name, const char *prop_name, int type)
{
    const RecvTable *table = NULL;
    unsigned remaining = 8192;
    for (unsigned i = 0; i < MAX_CLASS_LIST && memory_access(classes, sizeof(*classes), false);
         ++i, classes = classes->m_pNext) {
        table = find_table(classes->m_pRecvTable, table_name, MAX_TABLE_DEPTH, &remaining);
        if (table || !remaining)
            break;
    }

    int offset = -1;
    remaining = 8192;
    const RecvProp *prop = find_prop(table, prop_name, 0, MAX_TABLE_DEPTH, &remaining, &offset);
    if (prop && type != prop->m_RecvType) {
        // RecvPropArray uses its element descriptor; RecvPropArray3 uses an inline table.
        if (prop->m_RecvType == SDK_DPT_ARRAY &&
            memory_access(prop->m_pArrayProp, sizeof(*prop->m_pArrayProp), false) &&
            prop->m_pArrayProp->m_RecvType == type && prop->m_pArrayProp->m_Offset >= 0 &&
            prop->m_pArrayProp->m_Offset <= MAX_NETVAR_OFFSET) {
            // InternalRecvPropArray stores the first element's object-relative offset in the array.
            if (!offset)
                offset = prop->m_pArrayProp->m_Offset;
        } else if (prop->m_RecvType == SDK_DPT_DATATABLE && valid_table(prop->m_pDataTable) &&
                   prop->m_pDataTable->m_pProps[0].m_RecvType == type &&
                   prop->m_pDataTable->m_pProps[0].m_Offset >= 0 &&
                   prop->m_pDataTable->m_pProps[0].m_Offset <= MAX_NETVAR_OFFSET - offset) {
            offset += prop->m_pDataTable->m_pProps[0].m_Offset;
        } else {
            offset = -1;
        }
    }
    TRACE_LOG("netvar %s.%s offset=%d (0x%X) recv_type=%d", table_name, prop_name,
             offset, (unsigned)offset, prop ? prop->m_RecvType : -1);
    return offset;
}

static void lyt_bind(const ClientClass *classes);

static bool resolve_netvars(void)
{
    typedef const ClientClass *(SDK_THISCALL *GetClasses)(void *);
    GetClasses get_classes = METHOD(GetClasses, plugin.client, CLIENT016_GetAllClasses);
    const ClientClass *classes = get_classes ? get_classes(plugin.client) : NULL;
    if (!classes)
        return false;
    lyt_bind(classes);
    // Retail +duck/-duck share the same kbutton_t. Verify both push operands
    // before using the primary local slot (GetButtonBits at client+131730).
    const unsigned char *client = (const unsigned char *)plugin.client_module;
    loco_rt.duck_button = NULL;
    if (client && memory_access(client + 0x132AB9, 5, false) &&
        memory_access(client + 0x132B39, 5, false) &&
        client[0x132AB9] == 0x68 && client[0x132B39] == 0x68) {
        const unsigned char *button = client + 0x759E20;
        if (!memcmp(client + 0x132ABA, &button, sizeof(button)) &&
            !memcmp(client + 0x132B3A, &button, sizeof(button)))
            loco_rt.duck_button = button;
    }
    Netvars *n = &plugin.net;
    const int active = netvar(classes, "DT_TerrorPlayer", "m_hActiveWeapon", SDK_DPT_INT);
    const int base_active = netvar(classes, "DT_BasePlayer", "m_hActiveWeapon", SDK_DPT_INT);
    n->active_weapon = active > 0 ? active : base_active;
    n->viewmodel = netvar(classes, "DT_TerrorPlayer", "m_hViewModel[0]", SDK_DPT_INT);
    if (n->viewmodel <= 0)
        n->viewmodel = netvar(classes, "DT_BasePlayer", "m_hViewModel[0]", SDK_DPT_INT);
    if (n->viewmodel <= 0)
        n->viewmodel = netvar(classes, "DT_TerrorPlayer", "m_hViewModel", SDK_DPT_INT);
    if (n->viewmodel <= 0)
        n->viewmodel = netvar(classes, "DT_BasePlayer", "m_hViewModel", SDK_DPT_INT);
    n->viewmodel_arms = netvar(classes, "DT_TerrorPlayer", "m_hViewModel[1]", SDK_DPT_INT);
    if (n->viewmodel_arms <= 0)
        n->viewmodel_arms = netvar(classes, "DT_BasePlayer", "m_hViewModel[1]", SDK_DPT_INT);
    if (n->viewmodel_arms <= 0 && n->viewmodel > 0)
        n->viewmodel_arms = n->viewmodel + sizeof(uint32_t);
    n->clip1 = netvar(classes, "DT_BaseCombatWeapon", "m_iClip1", SDK_DPT_INT);
    if (n->clip1 <= 0)
        n->clip1 = netvar(classes, "DT_TerrorWeapon", "m_iClip1", SDK_DPT_INT);
    n->punch_angle = netvar(classes, "DT_TerrorPlayer", "m_vecPunchAngle", SDK_DPT_VECTOR);
    if (n->punch_angle <= 0)
        n->punch_angle = netvar(classes, "DT_BasePlayer", "m_vecPunchAngle", SDK_DPT_VECTOR);
    n->model_index = netvar(classes, "DT_BaseViewModel", "m_nModelIndex", SDK_DPT_INT);
    n->body = netvar(classes, "DT_BaseViewModel", "m_nBody", SDK_DPT_INT);
    n->pose = netvar(classes, "DT_BaseAnimating", "m_flPoseParameter", SDK_DPT_FLOAT);
    n->team = netvar(classes, "DT_TerrorPlayer", "m_iTeamNum", SDK_DPT_INT);
    n->zombie_class = netvar(classes, "DT_TerrorPlayer", "m_zombieClass", SDK_DPT_INT);
    n->sequence = netvar(classes, "DT_BaseViewModel", "m_nSequence", SDK_DPT_INT);
    n->cycle = netvar(classes, "DT_BaseAnimating", "m_flCycle", SDK_DPT_FLOAT);
    n->layer_sequence = netvar(classes, "DT_BaseViewModel", "m_nLayerSequence", SDK_DPT_INT);
    n->reload = netvar(classes, "DT_BaseCombatWeapon", "m_bInReload", SDK_DPT_INT);
    if (n->reload <= 0)
        n->reload = netvar(classes, "DT_TerrorWeapon", "m_bInReload", SDK_DPT_INT);
    n->incap = netvar(classes, "DT_TerrorPlayer", "m_isIncapacitated", SDK_DPT_INT);
    n->life_state = netvar(classes, "DT_BasePlayer", "m_lifeState", SDK_DPT_INT);
    if (n->life_state <= 0)
        n->life_state = netvar(classes, "DT_TerrorPlayer", "m_lifeState", SDK_DPT_INT);
    n->is_ghost = netvar(classes, "DT_TerrorPlayer", "m_isGhost", SDK_DPT_INT);
    loco_rt.net_vel = netvar(classes, "DT_TerrorPlayer", "m_vecVelocity[0]", SDK_DPT_FLOAT);
    if (loco_rt.net_vel <= 0)
        loco_rt.net_vel = netvar(classes, "DT_BasePlayer", "m_vecVelocity[0]", SDK_DPT_FLOAT);
    if (loco_rt.net_vel <= 0)
        loco_rt.net_vel = netvar(classes, "DT_TerrorPlayer", "m_vecVelocity", SDK_DPT_VECTOR);
    if (loco_rt.net_vel <= 0)
        loco_rt.net_vel = netvar(classes, "DT_BasePlayer", "m_vecVelocity", SDK_DPT_VECTOR);
    loco_rt.net_flags = netvar(classes, "DT_TerrorPlayer", "m_fFlags", SDK_DPT_INT);
    if (loco_rt.net_flags <= 0)
        loco_rt.net_flags = netvar(classes, "DT_BasePlayer", "m_fFlags", SDK_DPT_INT);
    loco_rt.net_ducking = netvar(classes, "DT_TerrorPlayer", "m_bDucking", SDK_DPT_INT);
    if (loco_rt.net_ducking <= 0)
        loco_rt.net_ducking = netvar(classes, "DT_BasePlayer", "m_bDucking", SDK_DPT_INT);
    loco_rt.net_ducked = netvar(classes, "DT_TerrorPlayer", "m_bDucked", SDK_DPT_INT);
    if (loco_rt.net_ducked <= 0)
        loco_rt.net_ducked = netvar(classes, "DT_BasePlayer", "m_bDucked", SDK_DPT_INT);
    loco_rt.net_view_z = netvar(classes, "DT_TerrorPlayer", "m_vecViewOffset[2]", SDK_DPT_FLOAT);
    if (loco_rt.net_view_z <= 0)
        loco_rt.net_view_z = netvar(classes, "DT_BasePlayer", "m_vecViewOffset[2]", SDK_DPT_FLOAT);
    return true;
}

static bool read_netvar(const void *base, int offset, void *out, size_t size)
{
    if (!base || offset <= 0)
        return false;
    const void *field = (const unsigned char *)base + offset;
    if (!memory_access(field, size, false))
        return false;
    memcpy(out, field, size);
    return true;
}

static bool read_player_punch(const void *player, float raw[3])
{
    if (!read_netvar(player, plugin.net.punch_angle, raw, 3 * sizeof(float)))
        return false;
    // Only accumulated upward pitch can cross the old 45 degree guard.
    return isfinite(raw[0]) && raw[0] >= -90.0f && raw[0] < 45.0f &&
           isfinite(raw[1]) && fabsf(raw[1]) < 45.0f &&
           isfinite(raw[2]) && fabsf(raw[2]) < 45.0f;
}

static void *entity_at(int index)
{
    PtrOfInt get_entity = METHOD(PtrOfInt, plugin.entities, ENTS_GetClientEntity);
    return index > 0 && get_entity ? get_entity(plugin.entities, index) : NULL;
}

static void *base_entity(void *entity)
{
    PtrMethod get_base = METHOD(PtrMethod, entity, UNKNOWN_GetBaseEntity);
    return get_base ? get_base(entity) : NULL;
}

#include "lyt_client.h"

static const char *basename_of(const char *path)
{
    const char *base = path;
    for (; *path; ++path)
        if (*path == '/' || *path == '\\')
            base = path + 1;
    return base;
}

static bool module_name_matches(const char *name, const char *stem, const char *dll_name)
{
    if (!name)
        return false;
    const char *base = basename_of(name);
    return !_stricmp(base, stem) || !_stricmp(base, dll_name);
}

static void *entity_from_handle(uint32_t handle)
{
    // CBaseHandle is one unsigned long, passed by value on MSVC x86.
    typedef void *(SDK_THISCALL *GetFromHandle)(void *, uint32_t);
    GetFromHandle get = METHOD(GetFromHandle, plugin.entities, ENTS_GetClientEntityFromHandle);
    return get && handle != UINT32_MAX ? base_entity(get(plugin.entities, handle)) : NULL;
}

typedef void *(SDK_THISCALL *FindMaterialFn)(void *, const char *, const char *, bool, const char *);
typedef void (SDK_THISCALL *SetMaterialVec3Fn)(void *, float, float, float);
typedef void (SDK_THISCALL *SetMaterialFloatFn)(void *, float);

static void *bind_material_var(void *material, const char *path, const char *parameter, unsigned slot, void *previous)
{
    typedef void *(SDK_THISCALL *FindVar)(void *, const char *, bool *, bool);
    FindVar find_var = METHOD(FindVar, material, MAT_FindVar);
    bool found = false;
    void *var = find_var ? find_var(material, parameter, &found, false) : NULL;
    const bool bound = found && vslot(var, slot);
    if (!bound || var != previous)
        log_line("emission material=%s bound=%d var=%p parameter=%s", path, bound, var, parameter);
    return bound ? var : NULL;
}

static const void *r99_lens_model;
static void *r99_lens_alpha_var;
static int r99_lens_alpha_state = -1;

static void reset_r99_lens_alpha(bool restore)
{
    if (restore && r99_lens_alpha_var && r99_lens_alpha_state == 1) {
        SetMaterialFloatFn set_float = METHOD(SetMaterialFloatFn, r99_lens_alpha_var, MATVAR_SetFloatValue);
        if (set_float)
            set_float(r99_lens_alpha_var, 1.0f);
    }
    r99_lens_model = NULL;
    r99_lens_alpha_var = NULL;
    r99_lens_alpha_state = -1;
}

static void sync_r99_lens_alpha(const void *model, bool hide)
{
    if (!plugin.materials)
        return;
    const int want = hide ? 1 : 0;
    if (hide && model && model != r99_lens_model) {
        FindMaterialFn find_material = METHOD(FindMaterialFn, plugin.materials, MATSYS080_FindMaterial);
        void *mat = find_material ? find_material(plugin.materials, "models/weapons/kanouaya_r99/v_lens",
                                                  "Model textures", false, NULL) : NULL;
        r99_lens_alpha_var = mat ? bind_material_var(mat, "models/weapons/kanouaya_r99/v_lens", "$alpha",
                                                     MATVAR_SetFloatValue, r99_lens_alpha_var) : NULL;
        r99_lens_model = model;
        r99_lens_alpha_state = -1;
    }
    if (!r99_lens_alpha_var || r99_lens_alpha_state == want)
        return;
    SetMaterialFloatFn set_float = METHOD(SetMaterialFloatFn, r99_lens_alpha_var, MATVAR_SetFloatValue);
    if (set_float) {
        set_float(r99_lens_alpha_var, hide ? 0.0f : 1.0f);
        r99_lens_alpha_state = want;
    }
}

static void set_material_rgb(void *var, const float rgb[3])
{
    SetMaterialVec3Fn set_vec = METHOD(SetMaterialVec3Fn, var, MATVAR_SetVecValue_3);
    if (set_vec)
        set_vec(var, rgb[0], rgb[1], rgb[2]);
}

static void update_shell_emission(const void *model, const float rgb[3])
{
    const bool first = model != plugin.shell_model;
    if (!model || (!first && !memcmp(rgb, plugin.last_shell, sizeof(plugin.last_shell))))
        return;

    if (first) {
        FindMaterialFn find_material = METHOD(FindMaterialFn, plugin.materials, MATSYS080_FindMaterial);
        if (!find_material)
            return;
        for (unsigned i = 0; i < SHELL_MATERIAL_COUNT; ++i) {
            char path[sizeof(FLATLINE_MATERIAL_DIR) + 32];
            snprintf(path, sizeof(path), FLATLINE_MATERIAL_DIR "%s", shell_materials[i]);
            void *material = find_material(plugin.materials, path, "Model textures", false, NULL);
            plugin.shell_vars[i] = bind_material_var(material, path, "$color2", MATVAR_SetVecValue_3, plugin.shell_vars[i]);
        }
    }
    for (unsigned i = 0; i < SHELL_MATERIAL_COUNT; ++i)
        set_material_rgb(plugin.shell_vars[i], rgb);
    plugin.shell_model = model;
    memcpy(plugin.last_shell, rgb, sizeof(plugin.last_shell));
}

static bool write_netvar(void *base, int offset, const void *value, size_t bytes)
{
    if (!base || offset <= 0)
        return false;
    unsigned char *field = (unsigned char *)base + offset;
    if (!memory_access(field, bytes, true))
        return false;
    memcpy(field, value, bytes);
    return true;
}

static bool vm_anim_layers(const void *vm, void **layers, int *count, bool write)
{
    return read_netvar(vm, VM_ANIM_OVERLAY_PTR_OFFSET, layers, sizeof(*layers)) &&
           read_netvar(vm, VM_ANIM_OVERLAY_COUNT_OFFSET, count, sizeof(*count)) &&
           *layers && *count > 0 && *count <= ANIM_LAYER_MAX_ORDER &&
           memory_access(*layers, (size_t)*count * ANIM_LAYER_STRIDE, write);
}

static bool vm_overlay_track(const void *vm, int seq_a, int seq_b, InspectTrack *track)
{
    void *layers;
    int count;
    if (!vm_anim_layers(vm, &layers, &count, false))
        return false;
    for (int i = 0; i < count; ++i) {
        const unsigned char *layer = (const unsigned char *)layers + i * ANIM_LAYER_STRIDE;
        void *owner;
        int order, seq;
        float weight, cycle;
        memcpy(&owner, layer + ANIM_LAYER_OWNER_OFFSET, sizeof(owner));
        if (owner && owner != vm)
            continue;
        memcpy(&order, layer + ANIM_LAYER_ORDER_OFFSET, sizeof(order));
        memcpy(&seq, layer + ANIM_LAYER_SEQUENCE_OFFSET, sizeof(seq));
        memcpy(&weight, layer + ANIM_LAYER_WEIGHT_OFFSET, sizeof(weight));
        memcpy(&cycle, layer + ANIM_LAYER_CYCLE_OFFSET, sizeof(cycle));
        if (order >= 0 && order < ANIM_LAYER_MAX_ORDER &&
            isfinite(weight) && weight > 0.001f && isfinite(cycle) && cycle < 0.999f &&
            (seq == seq_a || seq == seq_b)) {
            if (track) {
                track->seq = seq;
                track->cycle = cycle;
                memcpy(&track->start, layer, sizeof(track->start));
            }
            return true;
        }
    }
    return false;
}

static bool vm_overlay_has_active_seq(const void *vm, int seq_a, int seq_b)
{
    return vm_overlay_track(vm, seq_a, seq_b, NULL);
}

// Recheck the network class at sound dispatch: Uzi shares the reload samples
// and can become active between OverrideView and EmitSound.
static bool weapon_slot(int index, bool r99)
{
    PtrOfInt get = METHOD(PtrOfInt, plugin.entities, ENTS_GetClientNetworkable);
    void *net = index > 0 && get ? get(plugin.entities, index) : NULL;
    typedef const ClientClass *(SDK_THISCALL *GetClass)(void *);
    GetClass fn = METHOD(GetClass, net, NETWORKABLE_GetClientClass);
    const ClientClass *cls = fn ? fn(net) : NULL;
    const char *expected = r99 ? "CSMG_Silenced" : "CRifle_AK47";
    return memory_access(cls,sizeof(*cls),false) &&
        memory_access(cls->m_pNetworkName,strlen(expected)+1,false) &&
        !strcmp(cls->m_pNetworkName,expected);
}

// Signatures from the shipped v49 MDLs. Never infer a mounted replacement
// from the slot, a loose pack, or a VPK filename. Read only fixed header fields.
static bool flatline_model_match(const void *header, bool world)
{
    if (!memory_access(header, 240, false)) return false;
    const unsigned char *h = header;
    const char *name = world ? "w_models/weapons/w_rifle_ak47.mdl" : "v_models/v_rifle_ak47.mdl";
    static const uint32_t fields[][3] = {
        {0,0x54534449,0x54534449}, {4,49,49}, {8,2878524923u,4182231042u},
        {76,345972,3452}, {156,86,1}, {160,664,664}, {188,47,1},
        {204,14,8}, {224,4,4}, {232,5,3}, {236,325784,1588}
    };
    for (unsigned i=0; i<sizeof(fields)/sizeof(fields[0]); ++i)
        if (memcmp(h+fields[i][0], &fields[i][1+world], 4)) return false;
    return !memcmp(h+12,name,strlen(name)+1);
}

static bool owned_view(const void *model, bool r99)
{
    typedef const void *(SDK_THISCALL *Studio)(void *, const void *);
    Studio studio = METHOD(Studio,plugin.models,MODEL_GetStudiomodel);
    const void *hdr = studio && model ? studio(plugin.models,model) : NULL;
    if (!r99) return flatline_model_match(hdr,false);
    return memory_access(hdr,R99_VM_HEADER_BYTES,false) && r99_model_match(hdr,false);
}

// Menus and late kill reports can arrive while a different slot is equipped.
// Query the engine's winning precached model, not the files on disk.
static bool mounted_view(bool r99)
{
    typedef int (SDK_THISCALL *Index)(void *, const char *);
    typedef const void *(SDK_THISCALL *Model)(void *, int);
    Index index = METHOD(Index,plugin.models,MODEL_GetModelIndex);
    Model model = METHOD(Model,plugin.models,MODEL_GetModel);
    const char *path = r99 ? "models/v_models/v_silenced_smg.mdl" : "models/v_models/v_rifle_ak47.mdl";
    const int id = index && model ? index(plugin.models,path) : -1;
    return id > 0 && owned_view(model(plugin.models,id),r99);
}

static GameContext game_context(void)
{
    GameContext game = {.vm_seq = -1, .viewmodel_handle = UINT32_MAX, .arms_vm_handle = UINT32_MAX,
                        .weapon_clip = -1, .dead = true};
    if (!in_game())
        return game;

    update_level();
    IntMethod get_local = METHOD(IntMethod, plugin.engine, ENGINE_GetLocalPlayer);
    game.local_index = get_local ? get_local(plugin.engine) : 0;
    void *player = base_entity(entity_at(game.local_index));
    if (!player)
        return game;
    game.player = player;
    game.dead = false;
    game.has_punch = read_player_punch(player, game.punch_angle);

    typedef const void *(SDK_THISCALL *GetModel)(void *, int);
    typedef const char *(SDK_THISCALL *GetModelName)(void *, const void *);
    GetModel get_model = METHOD(GetModel, plugin.models, MODEL_GetModel);
    GetModelName get_name = METHOD(GetModelName, plugin.models, MODEL_GetModelName);
    uint32_t handle;
    if (!read_netvar(player, plugin.net.viewmodel, &game.viewmodel_handle, sizeof(handle)))
        return game;
    game.viewmodel = entity_from_handle(game.viewmodel_handle);
    if (read_netvar(game.viewmodel, VM_ARMS_HANDLE_OFFSET, &handle, sizeof(handle))) {
        void *arms = entity_from_handle(handle);
        if (arms && arms != game.viewmodel) {
            game.arms_vm = arms;
            game.arms_vm_handle = handle;
            game.arms_source = "vm_c9c";
        }
    }
    if (!game.arms_vm && read_netvar(player, plugin.net.viewmodel_arms, &handle, sizeof(handle))) {
        void *arms = entity_from_handle(handle);
        if (arms && arms != game.viewmodel) {
            game.arms_vm = arms;
            game.arms_vm_handle = handle;
            game.arms_source = "vm_slot1";
        }
    }
    if (read_netvar(player, plugin.net.active_weapon, &handle, sizeof(handle))) {
        game.weapon_handle = handle;
        game.active_weapon = entity_from_handle(handle);
        if (game.active_weapon) game.weapon_index = (int)(handle & 0xfff);
    }
    read_netvar(game.active_weapon, plugin.net.clip1, &game.weapon_clip, sizeof(game.weapon_clip));
    unsigned char flag;
    if (read_netvar(player, plugin.net.life_state, &flag, sizeof(flag)) && flag != 0)
        game.dead = true;
    if (read_netvar(player, plugin.net.incap, &flag, sizeof(flag)))
        game.incap = flag != 0;
    if (read_netvar(game.active_weapon, plugin.net.reload, &flag, sizeof(flag)))
        game.in_reload = flag != 0;
    read_netvar(game.viewmodel, plugin.net.sequence, &game.vm_seq, sizeof(game.vm_seq));
    if (game.viewmodel) {
        InspectTrack dep_track = {0};
        game.vm_overlay_reload = vm_overlay_has_active_seq(game.viewmodel, VM_SEQ_RELOAD, VM_SEQ_RELOAD_LAYER) ||
                                 vm_overlay_has_active_seq(game.viewmodel, VM_SEQ_RELOAD_TAC, VM_SEQ_RELOAD_TAC_LAYER);
        game.vm_overlay_melee = vm_overlay_has_active_seq(game.viewmodel, VM_SEQ_MELEE, VM_SEQ_MELEE_LAYER);
        if (vm_overlay_track(game.viewmodel, ADS_VM_DEPLOY, ADS_VM_DEPLOY_LAYER, &dep_track)) {
            game.vm_overlay_deploy = true;
            game.vm_deploy_cycle = dep_track.cycle;
        }
    }
    int16_t index;  // The SDK's C_BaseEntity declares m_nModelIndex as short.
    if (!read_netvar(game.viewmodel, plugin.net.model_index, &index, sizeof(index)) ||
        index <= 0 || !get_model || !get_name)
        return game;

    game.model_index = index;
    game.model = get_model(plugin.models, index);
    const char *name = game.model ? get_name(plugin.models, game.model) : NULL;
    game.holding_ak47 = game.active_weapon && name && !_stricmp(basename_of(name), "v_rifle_ak47.mdl") &&
        weapon_slot(game.weapon_index,false) && owned_view(game.model,false);
    game.holding_r99 = game.active_weapon && name && !_stricmp(basename_of(name), "v_silenced_smg.mdl") &&
        weapon_slot(game.weapon_index,true) && owned_view(game.model,true);
    if (game.holding_r99) {
        InspectTrack dep_track = {0};
        game.vm_overlay_reload = vm_overlay_has_active_seq(game.viewmodel,R99_SEQ_RELOAD,R99_SEQ_RELOAD_LAYER) ||
            vm_overlay_has_active_seq(game.viewmodel,R99_SEQ_RELOAD_TAC,R99_SEQ_RELOAD_TAC_LAYER);
        game.vm_overlay_melee = vm_overlay_has_active_seq(game.viewmodel, R99_SEQ_MELEE, R99_SEQ_MELEE_LAYER);
        if (vm_overlay_track(game.viewmodel, R99_SEQ_DEPLOY, R99_SEQ_DEPLOY_LAYER, &dep_track)) {
            game.vm_overlay_deploy = true;
            game.vm_deploy_cycle = dep_track.cycle;
        } else {
            game.vm_overlay_deploy = false;
            game.vm_deploy_cycle = 0.0f;
        }
    }
    return game;
}

typedef struct {
    const unsigned char *data;
    size_t size;
} ByteSpan;

static ByteSpan module_section(HMODULE module, const char *name)
{
    const unsigned char *base = (const unsigned char *)module;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)module;
    if (!memory_access(dos, sizeof(*dos), false) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        dos->e_lfanew < (LONG)sizeof(*dos) || dos->e_lfanew > 4096)
        return (ByteSpan){0};
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + dos->e_lfanew);
    if (!memory_access(nt, sizeof(*nt), false) || nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->FileHeader.SizeOfOptionalHeader != sizeof(nt->OptionalHeader))
        return (ByteSpan){0};
    const IMAGE_SECTION_HEADER *sections = (const IMAGE_SECTION_HEADER *)(nt + 1);
    const unsigned count = nt->FileHeader.NumberOfSections;
    if (!count || count > 96 || !memory_access(sections, count * sizeof(*sections), false))
        return (ByteSpan){0};
    for (unsigned i = 0; i < count; ++i) {
        const IMAGE_SECTION_HEADER *s = &sections[i];
        const size_t limit = nt->OptionalHeader.SizeOfImage;
        const size_t size = s->Misc.VirtualSize;
        if (!strncmp((const char *)s->Name, name, IMAGE_SIZEOF_SHORT_NAME) &&
            s->VirtualAddress < limit && size && size <= limit - s->VirtualAddress &&
            memory_access(base + s->VirtualAddress, size, false))
            return (ByteSpan){base + s->VirtualAddress, size};
    }
    return (ByteSpan){0};
}

static const unsigned char *find_bytes(ByteSpan span, const void *bytes, size_t size)
{
    const unsigned char first = *(const unsigned char *)bytes;
    while (span.size >= size) {
        const unsigned char *at = memchr(span.data, first, span.size - size + 1);
        if (!at)
            break;
        if (!memcmp(at, bytes, size))
            return at;
        span.size -= (size_t)(at - span.data) + 1;
        span.data = at + 1;
    }
    return NULL;
}

static const char *const attachment_names[ATTACHMENT_COUNT] = {
    "fx_l_hex_01", "fx_r_hex_01", "fx_l_hex_02", "fx_r_hex_02", "fx_l_hex_04", "fx_r_hex_04",
    "fx_l_top_01", "fx_r_top_01", "fx_l_top_02", "fx_r_top_02", "fx_l_top_03", "fx_r_top_03"
};

static bool use_d3d9_vfx(void)
{
    return plugin.draw_hook.slot && plugin.materials && vfx_d3d9_is_ready();
}

static void update_vfx_backend(void)
{
    const bool d3d9 = use_d3d9_vfx();
    if (d3d9 == plugin.d3d9_was_active)
        return;
    if (d3d9) {
        log_line("VFX active backend=d3d9");
    } else {
        reset_drift();
        const VfxD3D9Stats stats = vfx_d3d9_get_stats();
        log_line("VFX d3d9 inactive failed=%d hr=0x%08lX", stats.failed, (unsigned long)stats.last_error);
    }
    plugin.d3d9_was_active = d3d9;
}

static void prepare_flatline_materials(void)
{
    if (flatline_materials_prepared || !plugin.materials)
        return;
    FindMaterialFn find = METHOD(FindMaterialFn, plugin.materials, MATSYS080_FindMaterial);
    if (!find)
        return;
    static const char *const paths[] = {
        FLATLINE_MATERIAL_DIR "flatline_main", FLATLINE_MATERIAL_DIR "flatline_piston",
        FLATLINE_MATERIAL_DIR "flatline_hcog_1x", FLATLINE_MATERIAL_DIR "flatline_hcog_2x",
        FLATLINE_MATERIAL_DIR "flatline_reticle_1x", FLATLINE_MATERIAL_DIR "flatline_reticle_2x"
    };
    flatline_materials_prepared = true;
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); ++i) {
        void *mat = find(plugin.materials, paths[i], "Model textures", false, NULL);
        if (!mat)
            continue;
        IntMethod width = METHOD(IntMethod, mat, MAT_GetMappingWidth);
        if (width)
            width(mat);
    }
}

static void prepare_sounds(void)
{
    enum { ALL_SOUNDS = (1u << SOUND_COUNT) - 1u, ATTEMPTED = 1u << SOUND_COUNT };
    if (plugin.precached & ATTEMPTED)
        return;
    typedef bool (SDK_THISCALL *PrecacheSound)(void *, const char *, bool, bool);
    PrecacheSound precache = METHOD(PrecacheSound, plugin.sound, SOUND_PrecacheSound);
    if (!precache)
        return;
    for (unsigned i = 0; i < SOUND_COUNT; ++i)
        if (precache(plugin.sound, sounds[i], true, false))
            plugin.precached |= 1u << i;
    log_line("sound precache mask=0x%X expected=0x%X", plugin.precached, ALL_SOUNDS);
    plugin.precached |= ATTEMPTED;
}

// Producers are serialized by the plugin lock. Counts mean queue admission, not audible output.
typedef struct { unsigned queued, native, duplicate, missed; } FxRoutes;
static FxRoutes routes[3]; // deploy, reload, optic
static ULONGLONG fx_report_at;
static bool fx_dirty;
static bool route_fx(unsigned id,float gain)
{
    FxRoutes *r=&routes[id==FL_DEPLOY ? 0 : id<FL_OPTIC1 ? 1 : 2];
    bool accepted=ads_config_indep_gunfire_get() && flatline_audio_fx(id,gain);
    if(accepted) ++r->queued;
    else if(id<FL_OPTIC1) ++r->native;
    fx_dirty=true;
    return accepted;
}

static bool play_sound_at(SoundCue cue, float gain)
{
    typedef void (SDK_THISCALL *EmitAmbientSound)(void *, const char *, float, int, int, float);
    EmitAmbientSound emit = METHOD(EmitAmbientSound, plugin.sound, SOUND_EmitAmbientSound);
    if (!emit || !(plugin.precached & (1u << cue))) return false;
    emit(plugin.sound, sounds[cue], sound_volumes[cue] * gain, 100, 0, 0.0f);
    return true;
}

static void play_evo_sound_at(SoundCue cue, float gain)
{
    const bool prev = ads_select_r99(false);
    const int evo_pct = ads_config_evo_vol_pct_get();
    const bool indep = ads_config_indep_gunfire_get();
    ads_select_r99(prev);
    if (evo_pct <= 0) return;
    if (cue >= SOUND_EVO_LVL1_01 && cue <= SOUND_EVO_LVL3_03 &&
        indep && flatline_audio_is_ready() &&
        flatline_audio_trigger_evo((unsigned)(cue - SOUND_EVO_LVL1_01), gain)) return;
    float vpk_gain = gain * (evo_pct / 100.0f);
    if (vpk_gain > 1.0f) vpk_gain = 1.0f;
    play_sound_at(cue, vpk_gain);
}

static void r99_play_evo_layers_at(unsigned atk_idx, unsigned tail_idx, float gain)
{
    const bool prev = ads_select_r99(true);
    const int evo_pct = ads_config_evo_vol_pct_get();
    ads_select_r99(prev);
    if (evo_pct <= 0) return;
    r99_audio_trigger_evo_layers(atk_idx, tail_idx, gain);
}

static void play_low_ammo_for_clip(int remaining_clip)
{
    if (active_r99) return;
    const ULONGLONG now=GetTickCount64();
    const bool rejected=audio_rt.low_until && now<=audio_rt.low_until && remaining_clip==audio_rt.pending_low_clip;
    audio_rt.low_until=0;
    if (!rejected && ((ads_config_indep_gunfire_get() && flatline_audio_is_ready() && audio_rt.local_active_ak47) ||
        (audio_rt.last_indep_ms && now - audio_rt.last_indep_ms < 250))) return;
    if (!ads_config_low_ammo_cue_get() || remaining_clip < 0 || remaining_clip >= 6)
        return;
    if (remaining_clip == 0) {
        play_sound_at(SOUND_LOW_AMMO_LAST, 1.00f);
        return;
    }
    const float frac = (float)(5 - remaining_clip) / 4.0f;
    const float gain = 0.55f + 0.45f * frac;
    const SoundCue cue = remaining_clip >= 5 ? SOUND_LOW_AMMO_EARLY : SOUND_LOW_AMMO_LATE;
    play_sound_at(cue, gain);
}

static void play_optic_sound(int optic)
{
    static const SoundCue cues[ADS_OPTIC_COUNT] = {SOUND_OPTIC_DROP, SOUND_OPTIC_1X, SOUND_OPTIC_2X};
    static const unsigned ids[ADS_OPTIC_COUNT] = {FL_DROP, FL_OPTIC1, FL_OPTIC2};
    if ((unsigned)optic >= ADS_OPTIC_COUNT) return;
    if (active_r99) {
        fx_dirty = true;
        const unsigned r99_id = optic ? FL_OPTIC1 : FL_DROP;
        if (r99_audio_fx(r99_id, 1.f)) { ++routes[2].queued; return; }
        // R99-only installations have no Flatline VPK. Precache on fallback only.
        const char *path = optic ? "weapons/smg_silenced/gunother/kanouaya_r99_attach_1.wav" :
                                   "weapons/smg_silenced/gunother/kanouaya_r99_drop_1.wav";
        typedef bool (SDK_THISCALL *Precache)(void *,const char *,bool,bool);
        typedef void (SDK_THISCALL *Emit)(void *,const char *,float,int,int,float);
        Precache cache = METHOD(Precache,plugin.sound,SOUND_PrecacheSound);
        Emit emit = METHOD(Emit,plugin.sound,SOUND_EmitAmbientSound);
        if (cache && emit && cache(plugin.sound,path,true,false)) {
            emit(plugin.sound,path,1.f,100,0,0.f);
            ++routes[2].native;
        } else ++routes[2].missed;
        return;
    }
    if (route_fx(ids[optic], 1.f)) return;
    if (play_sound_at(cues[optic],1.f)) ++routes[2].native;
    else ++routes[2].missed;
}

static void defer_trigger(EvoTrigger trigger)
{
    const EvoTrigger old = evo_rt.evo_deferred_trigger;
    if (old == EVO_TRIGGER_NONE || old == EVO_TRIGGER_PULSE || trigger == EVO_TRIGGER_LEVELUP)
        evo_rt.evo_deferred_trigger = trigger;
    TRACE_LOG("deferred_evo trigger=%d merged=%d", trigger, evo_rt.evo_deferred_trigger);
}

static void defer_pending(void)
{
    for (unsigned i = 0; i < plugin.pending_count; ++i)
        defer_trigger(plugin.pending[i].trigger);
    plugin.pending_count = 0;
}
static void r99_defer_trigger(EvoTrigger trigger)
{
    const EvoTrigger old = r99_evo_rt.deferred_trigger;
    if (old == EVO_TRIGGER_NONE || old == EVO_TRIGGER_PULSE || trigger == EVO_TRIGGER_LEVELUP)
        r99_evo_rt.deferred_trigger = trigger;
    TRACE_LOG("r99_deferred_evo trigger=%d merged=%d", trigger, r99_evo_rt.deferred_trigger);
}

static void r99_defer_pending(void)
{
    for (unsigned i = 0; i < r99_evo_rt.pending_count; ++i)
        r99_defer_trigger(r99_evo_rt.pending[i].trigger);
    r99_evo_rt.pending_count = 0;
}

static void r99_queue_stage_fx(GameContext game, EvoTrigger trigger)
{
    if (trigger == EVO_TRIGGER_NONE)
        return;
    if (!game.holding_r99 || game.dead || game.incap || plugin.map_transitioning ||
        r99_evo_rt.pending_count == MAX_PENDING_FX) {
        r99_defer_trigger(trigger);
        return;
    }
    evo_trigger_stage_fx(&r99_evo_rt.evo, trigger);
    R99PendingFx *fx = &r99_evo_rt.pending[r99_evo_rt.pending_count++];
    fx->trigger = trigger;
    r99_pick_evo_layers(r99_evo_rt.evo.stage, &fx->atk_idx, &fx->tail_idx);
}

static void queue_stage_fx(GameContext game, EvoTrigger trigger)
{
    if (trigger == EVO_TRIGGER_NONE)
        return;
    if (!game.holding_ak47 || game.dead || game.incap || plugin.map_transitioning ||
        plugin.pending_count == MAX_PENDING_FX) {
        defer_trigger(trigger);
        return;
    }
    evo_trigger_stage_fx(&plugin.evo, trigger);
    const SoundCue cue = pick_evo_sound(plugin.evo.stage);
    plugin.pending[plugin.pending_count++] = (PendingFx){game.viewmodel_handle, cue, trigger};
}

static int user_id_of(int index)
{
    typedef bool (SDK_THISCALL *GetPlayerInfo)(void *, int, player_info_s *);
    GetPlayerInfo get_info = METHOD(GetPlayerInfo, plugin.engine, ENGINE_GetPlayerInfo);
    // Allow space for extra retail fields while using the SDK-confirmed userID prefix.
    union { player_info_s sdk; unsigned char space[512]; } info = {0};
    return index > 0 && get_info && get_info(plugin.engine, index, &info.sdk) ? info.sdk.userID : 0;
}

static int index_of_user(int user_id)
{
    IntOfInt get_index = METHOD(IntOfInt, plugin.engine, ENGINE_GetPlayerForUserID);
    return user_id > 0 && get_index ? get_index(plugin.engine, user_id) : 0;
}

static bool weapon_contains_ak47(const char *weapon)
{
    if (!weapon)
        return false;
    for (; *weapon; ++weapon)
        if (!_strnicmp(weapon, "ak47", sizeof("ak47") - 1))
            return true;
    return false;
}

static bool weapon_contains_smg_silenced(const char *weapon)
{
    if (!weapon)
        return false;
    for (; *weapon; ++weapon)
        if (!_strnicmp(weapon, "smg_silenced", sizeof("smg_silenced") - 1))
            return true;
    return false;
}

static EvoKill named_infected(const char *name, unsigned *si_type)
{
    if (!name)
        return 0;
    if (name[0] == '(' && name[1] >= '0' && name[1] <= '9') {
        const char *end = name + 2;
        while (*end >= '0' && *end <= '9') ++end;
        if (*end == ')') name = end + 1;
    }
    if (!_stricmp(name, "Tank") || !_stricmp(name, "Witch"))
        return EVO_KILL_BOSS;
    for (unsigned i = 0; i < sizeof(lyt_si_names) / sizeof(*lyt_si_names); ++i)
        if (!_stricmp(name, lyt_si_names[i])) {
            *si_type = i + 1;
            return EVO_KILL_SPECIAL;
        }
    return !_stricmp(name, "Infected") ? EVO_KILL_COMMON : 0;
}

typedef struct {
    const char *network;
    int team, zombie;
} EvoEntityInfo;

static EvoKill classify_victim(EvoVictim *victim, EvoEntityInfo *info)
{
    if (victim->entity_id <= 0 || victim->entity_id > 2047)
        return 0;
    PtrOfInt get_network = METHOD(PtrOfInt, plugin.entities, ENTS_GetClientNetworkable);
    void *network = victim->entity_id > 0 && get_network ?
                    get_network(plugin.entities, victim->entity_id) : NULL;
    typedef const ClientClass *(SDK_THISCALL *GetClass)(void *);
    GetClass get_class = METHOD(GetClass, network, NETWORKABLE_GetClientClass);
    const ClientClass *cls = get_class ? get_class(network) : NULL;
    if (!memory_access(cls, sizeof(*cls), false) || !cls->m_pNetworkName)
        return 0;
    // Keep only static labels, never a borrowed engine pointer for later logging.
    if (!memory_access(cls->m_pNetworkName, sizeof("CTerrorPlayer"), false)) return 0;
    if (!strcmp(cls->m_pNetworkName, "Witch")) {
        if (info) info->network = "Witch";
        return EVO_KILL_BOSS;
    }
    if (!strcmp(cls->m_pNetworkName, "Infected")) {
        if (info) info->network = "Infected";
        return EVO_KILL_COMMON;
    }
    if (strcmp(cls->m_pNetworkName, "CTerrorPlayer"))
        return 0;
    if (info) info->network = "CTerrorPlayer";

    void *base = base_entity(entity_at(victim->entity_id));
    int team;
    if (!read_netvar(base, plugin.net.team, &team, sizeof(team)))
        return 0;
    if (info)
        info->team = team;
    if (team != 3)
        return 0;
    if (!victim->user_id)
        victim->user_id = user_id_of(victim->entity_id);
    int zombie_class;
    const bool known = read_netvar(base, plugin.net.zombie_class, &zombie_class, sizeof(zombie_class));
    if (info && known)
        info->zombie = zombie_class;
    if (!known) return 0;
    if (zombie_class == 8 || zombie_class == 7) return EVO_KILL_BOSS;
    return zombie_class >= 1 && zombie_class <= 6 ? EVO_KILL_SPECIAL : 0;
}

static const char *trigger_name(EvoTrigger trigger)
{
    switch (trigger) {
    case EVO_TRIGGER_LEVELUP: return "EVO_TRIGGER_LEVELUP";
    case EVO_TRIGGER_PULSE: return "EVO_TRIGGER_PULSE";
    case EVO_TRIGGER_ENCORE: return "EVO_TRIGGER_ENCORE";
    default: return "EVO_TRIGGER_NONE";
    }
}

static void log_score(const char *source, uint64_t before, EvoTrigger trigger)
{
    const EvoState *s = &plugin.evo;
    TRACE_LOG("%s delta=%" PRIu64 " score=%" PRIu64 " tier=%" PRIu64 " stage=%u encore=%" PRIu64 " action=%s",
             source, s->score - before, s->score, s->last_tier, s->stage, s->encore_count,
             trigger_name(trigger));
}

static EvoRules current_evo_rules_for(bool r99)
{
    const bool prev = ads_select_r99(r99);
    const EvoRules rules = {ads_config_evo_pts_get(ADS_EVO_TIER), ads_config_evo_pts_get(ADS_EVO_COMMON),
                            ads_config_evo_pts_get(ADS_EVO_SPECIAL), ads_config_evo_pts_get(ADS_EVO_BOSS),
                            ads_config_evo_max_stage_fx_get()};
    ads_select_r99(prev);
    return rules;
}

static void bind_client_mode(void);

// Called under the plugin lock. Reserve separate space for local events in busy games.
static bool diag_allow(bool local)
{
    static uint64_t window;
    static unsigned counts[2];
    const uint64_t now = GetTickCount64();
    if (now - window >= 60000) {
        window = now;
        counts[0] = counts[1] = 0;
    }
    unsigned *count = &counts[local];
    const unsigned limit = local ? 60 : 20;
    if (*count < limit) {
        ++*count;
        return true;
    }
    if (*count == limit) {
        ++*count;
        log_line("EvoDiag limited local=%d window_ms=60000 limit=%u", local, limit);
    }
    return false;
}

// Bound event strings, keep UTF-8 codepoints whole and prevent forged log lines.
static void diag_text(char out[65], const char *src)
{
    unsigned n = 0;
    while (src && *src && n < 64) {
        unsigned char c = (unsigned char)*src;
        if (c < 128) {
            out[n++] = c < 32 || c == 127 || c == '"' || c == '\\' ? '_' : *src;
            ++src;
            continue;
        }
        unsigned bytes = c < 194 || c > 244 ? 0 : c < 224 ? 2 : c < 240 ? 3 : 4;
        if (n + bytes > 64)
            break;
        if (!bytes || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src,
                                            (int)strnlen(src, bytes), NULL, 0)) {
            out[n++] = '?';
            ++src;
            continue;
        }
        memcpy(out+n, src, bytes);
        n += bytes;
        src += bytes;
    }
    out[n] = 0;
}

static bool play_kill_feedback_for(GameContext game, bool r99)
{
    const bool prev = ads_select_r99(r99);
    const bool enabled = ads_config_kill_feedback_get();
    ads_select_r99(prev);
    return enabled && !game.dead && !game.incap && !plugin.map_transitioning &&
           flatline_audio_is_ready() && flatline_audio_trigger_knockdown(1.25f);
}

static EvoTrigger credit_evo_for(bool r99, GameContext game, EvoKill kind, EvoVictim victim,
                                 EvoKillSource source, EvoDecision *decision, bool trace, bool feedback_sent)
{
    EvoState *evo = r99 ? &r99_evo_rt.evo : &plugin.evo;
    const EvoRules rules = current_evo_rules_for(r99);
    const bool one_kill = slot_config(r99)->one_kill_evo;
    bool is_new_kill = false;
    EvoTrigger trigger = evo_record_kill_observed(evo, kind, victim, source, GetTickCount64(),
                                                 &rules, one_kill, &is_new_kill, decision);
    if (trace) log_line("EvoPath r99=%d step=scored fresh=%d score=%" PRIu64, r99, is_new_kill, evo->score);
    if (!feedback_sent && is_new_kill && (kind == EVO_KILL_SPECIAL || kind == EVO_KILL_BOSS))
        play_kill_feedback_for(game, r99);
    if (trace) log_line("EvoPath r99=%d step=feedback_done", r99);
    if (r99) r99_queue_stage_fx(game, trigger);
    else queue_stage_fx(game, trigger);
    if (trace) log_line("EvoPath r99=%d step=queue_done", r99);
    return trigger;
}

static void lyt_tick(GameContext game, bool active, bool clip_shot)
{
    if (lyt.native || (!lyt.data && (!lyt.deferred || lyt.attempts >= 3))) return;
    if (!active || !game.player) {
        if (lyt.track.name[0]) memset(&lyt.track, 0, sizeof(lyt.track));
        return;
    }
    uint64_t now = GetTickCount64();
    if (clip_shot && lyt.track.name[0]) lyt.track.shot = now;
    if (now < lyt.next) return;
    if (!lyt.data) {
        // The linked descriptor may become available only after joining a map.
        if (!lyt_offsets(lyt.deferred)) {
            if (++lyt.attempts == 3) log_line("LYT EMS layout unsupported; native only this round");
            lyt.next = now + 1000;
            return;
        }
        lyt.data = lyt.deferred;
        lyt.deferred = NULL;
    }
    lyt.next = now + (lyt.announced ? 20 : 50);
    LytHud hud = {0};
    if (!lyt_read(&hud)) {
        memset(&lyt.track, 0, sizeof(lyt.track));
        return;
    }
    if (strncmp(hud.slot[1], "特感\n", strlen("特感\n"))) {
        lyt.next = now + 500;
        memset(&lyt.track, 0, sizeof(lyt.track));
        return;
    }
    typedef bool (SDK_THISCALL *Info)(void *, int, player_info_s *);
    Info get = METHOD(Info, plugin.engine, ENGINE_GetPlayerInfo);
    union { player_info_s sdk; unsigned char space[512]; } info = {0};
    int total = -1;
    if (get && get(plugin.engine, game.local_index, &info.sdk) &&
        memchr(info.sdk.name, 0, sizeof(info.sdk.name)))
        total = lyt_rank(&hud, info.sdk.name);
    if (total < 0 && !lyt.rank_warned) {
        log_line("LYT HUD special column present; no unique complete local row");
        lyt.rank_warned = true;
    }
    if (total >= 0 && !lyt.announced) {
        lyt.announced = true;
        lyt.next = now + 20;
        log_line("LYT HUD matched local_special=%d", total);
    }
    const int old = lyt.track.total;
    unsigned added = lyt_sample_for(&lyt.track, &hud, info.sdk.name, total, now, active_r99);
    unsigned sent = 0;
    for (unsigned i = 0; i < lyt.track.fresh_count; ++i) {
        lyt.settled_feed[lyt.track.fresh[i]]=0;
        if (!play_kill_feedback_for(game, active_r99)) continue;
        sent |= 1u << i;
        lyt_remember_sound(&lyt.sounds, lyt.track.fresh[i], now);
    }
    const unsigned played = lyt_sound_mask(&lyt.track, added, sent);
    if (lyt.track.fresh_count)
        TRACE_LOG("LYT timing feed_ms=%" PRIu64 " rows=%u",now,lyt.track.fresh_count);
    if (lyt.track.rank_delta)
        TRACE_LOG("LYT timing rank_ms=%" PRIu64 " delta=%u total=%d",now,lyt.track.rank_delta,total);
    if (lyt.track.fresh_count)
        TRACE_LOG("LYT feedback new=%u queued_mask=%u credits=%u", lyt.track.fresh_count, sent, added);
    if (!added && old != total && total >= 0 && diag_allow(true))
        log_line("LYT local_special=%d pending=%u", total, lyt.track.pending);
    for (unsigned i = 0; i < added; ++i) {
        EvoState *target_evo = active_r99 ? &r99_evo_rt.evo : &plugin.evo;
        uint64_t before = target_evo->score;
        EvoDecision decision;
        EvoTrigger trigger = credit_evo_for(active_r99, game, EVO_KILL_SPECIAL, (EvoVictim){0}, EVO_SOURCE_LYT_HUD, &decision, false,
                                            (played & (1u << i)) != 0);
        const LytTiming row=lyt.track.settled[i];
        lyt.settled_feed[row.type]=row.feed;
        const uint64_t credit=GetTickCount64();
        log_line("LYT timing type=%u r99=%d feed_ms=%" PRIu64 " rank_ms=%" PRIu64 " credit_ms=%" PRIu64
                 " elapsed_ms=%" PRIu64,row.type,active_r99,row.feed,row.rank,credit,credit-row.feed);
        if (diag_allow(true))
            log_line("EvoDiag event=lyt_hud local=1 result=credited kind=special before=%" PRIu64
                     " after=%" PRIu64 " stage=%u action=%s r99=%d", before, target_evo->score,
                     target_evo->stage, trigger_name(trigger), active_r99);
    }
}

static void SDK_THISCALL fire_event(void *self, void *event)
{
    (void)self;
    lock_plugin();
    if (!plugin.view_hook.slot && plugin.client)
        bind_client_mode();
    NameMethod get_name = METHOD(NameMethod, event, EVENT_GetName);
    const char *name = get_name ? get_name(event) : NULL;
    if (!name)
        goto done;

    if (!strcmp(name, "round_start") || !strcmp(name, "map_transition") || !strcmp(name, "game_newmap")) {
        lyt_reset();
        if (!strcmp(name, "round_start")) {
            waiting_si.count = 0;
            r99_evo_rt.waiting_si.count = 0;
            plugin.map_transitioning = false;
        } else {
            discard_vfx(true);
            reset_recoil_tracking();
            update_ads_cvars(false, false);
            reset_active_ads();
            ads_loco_reset(&loco_rt.state);
            loco_rt.has_prev_cam = false;
            loco_rt.has_prev_view_z = false;
            plugin.active_ak47_vm = NULL;
            deactivate_audio();
            plugin.map_transitioning = true;
            clear_world();
            reset_evo_queue();
            r99_reset_evo_queue();
        }
        const bool transition = !strcmp(name, "map_transition");
        if (transition)
            chapter_pending = plugin.evo.level_name[0] != 0;
        if (in_game())
            update_level();
        if (transition) {
            plugin.map_transitioning = true;
            clear_world();
        }
        log_line("event %s level=%s", name, plugin.evo.level_name);
        goto done;
    }

    const bool witch = !strcmp(name, "witch_killed");
    const bool death = !strcmp(name, "player_death");
    static unsigned trace_count[2];
    static uint64_t trace_window;
    const uint64_t now = GetTickCount64();
    if (now - trace_window >= 60000) { trace_window = now; trace_count[0] = trace_count[1] = 0; }
    const bool trace = (witch || death) && trace_count[witch] < 10;
    if (trace) {
        ++trace_count[witch];
        log_line("EvoPath event=%s step=enter", name);
    }
    const GameContext game = game_context();
    const int local_user = user_id_of(game.local_index);
    typedef int (SDK_THISCALL *GetInt)(void *, const char *, int);
    typedef bool (SDK_THISCALL *GetBool)(void *, const char *, bool);

    typedef const char *(SDK_THISCALL *GetString)(void *, const char *, const char *);
    GetInt get_int = METHOD(GetInt, event, EVENT_GetInt);
    const bool player_event = death;
    const bool hud_handoff=lyt.announced && !lyt.native;
    const uint64_t last_hud_shot=lyt.track.shot;
    // The target plugin hides ALL player_death events, even teammates. A native
    // stream is authoritative for this round and cancels any pending HUD credit.
    if (player_event && !lyt.native) {
        if (lyt.announced) log_line("LYT native player_death present; fallback disabled for round");
        lyt.native = true;
        memset(&lyt.track, 0, sizeof(lyt.track));
    }
    const bool observe = player_event || witch || !strcmp(name, "tank_killed");
    if (local_user <= 0 || !get_int) {
        if (observe && diag_allow(false))
            log_line("EvoDiag event=%s result=%s", name, !get_int ? "no_reader" : "no_local_user");
        goto done;
    }
    if (!strcmp(name, "weapon_fire")) {
        // Last round and auto-reload may arrive in the same frame. Count it
        // for pre-reload clip reconstruction only; leave Fire to the engine.
        if (game.holding_r99 && get_int(event,"userid",0)==local_user) {
            GetString get_string = METHOD(GetString,event,EVENT_GetString);
            const char *w = get_string ? get_string(event,"weapon","") : "";
            if (w && (!*w || !_stricmp(w,"smg_silenced") || !_stricmp(w,"weapon_smg_silenced"))) {
                if (lyt.track.name[0] && *w && !game.dead && !game.incap && !plugin.map_transitioning)
                    lyt.track.shot = GetTickCount64();
                if (game.active_weapon == plugin.recoil_weapon && plugin.shots_since_tick < 16) {
                    ++plugin.shots_since_tick;
                    if (!game.dead && !game.incap && !plugin.map_transitioning)
                        trigger_recoil_once(GetTickCount64());
                }
            }
        }
        if (get_int(event, "userid", 0) == local_user && game.holding_ak47 &&
            !game.dead && !game.incap && !plugin.map_transitioning) {
            GetString get_string = METHOD(GetString, event, EVENT_GetString);
            const char *weapon = get_string ? get_string(event, "weapon", "") : "";
            if (weapon && (weapon_contains_ak47(weapon) || !weapon[0])) {
                if (lyt.track.name[0] && *weapon) lyt.track.shot = GetTickCount64();
                if (plugin.shots_since_tick < 16)
                    ++plugin.shots_since_tick;
                trigger_recoil_once(GetTickCount64());
            }
        }
        goto done;
    }
    GetBool get_bool = METHOD(GetBool, event, EVENT_GetBool);
    if (!strcmp(name, "player_death") && get_int(event, "userid", 0) == local_user &&
        !(get_bool && get_bool(event, "abort", false))) {
        deactivate_gunfire_audio();
        sync_evo_disabled(true);
        discard_vfx(false);
        reset_recoil_tracking();
        update_ads_cvars(false, false);
        plugin.active_ak47_vm = NULL;
        defer_pending();
        r99_defer_pending();
    }

    int attacker = get_int(event, witch ? "userid" : "attacker", 0);
    const bool local = attacker == local_user;
    const bool diagnostic = observe && diag_allow(local);
    EvoEntityInfo info = {"-", -1, -1};
    EvoVictim victim = {0};
    EvoKill kind = 0;
    const char *result = "unknown", *match = "-";
    bool kill_for_r99 = false;
    uint64_t before = plugin.evo.score;
    EvoTrigger trigger = EVO_TRIGGER_NONE;
    bool aborted = false, melee_only = false;
    unsigned si_type = 0;
    bool feedback_sent = false;
    if (trace) log_line("EvoPath event=%s step=context local=%d", name, local);
    // Snapshot event fields once, before scoring or playing any feedback.
    // The diagnostic tail must not call the engine or revisit a dying entity.
    char weapon_text[65] = "", victim_text[65] = "";
    int diagnostic_weapon_id = -1;
    if (!local) {
        if (!diagnostic)
            goto done;
        result = attacker > 0 ? "other_attacker" : "no_attacker";
        GetString read = METHOD(GetString, event, EVENT_GetString);
        if (read && player_event) diag_text(victim_text, read(event, "victimname", ""));
        if (read) diag_text(weapon_text, read(event, "weapon", ""));
        diagnostic_weapon_id = get_int(event, "weapon_id", -1);
        victim.user_id = witch ? 0 : get_int(event, "userid", 0);
        victim.entity_id = index_of_user(victim.user_id);
        if (victim.entity_id <= 0)
            victim.entity_id = get_int(event, witch ? "witchid" : player_event ? "entityid" : "tankid", 0);
        aborted = player_event && get_bool && get_bool(event, "abort", false);
        melee_only = !player_event && get_bool && get_bool(event, "melee_only", false);
        goto report;
    }
    EvoKillSource source;
    if (!strcmp(name, "infected_death")) {
        source = EVO_SOURCE_INFECTED_DEATH;
        victim.entity_id = get_int(event, "infected_id", 0);
        const int weapon = get_int(event, "weapon_id", -1);
        diagnostic_weapon_id = weapon;
        const bool minigun = get_bool && get_bool(event, "minigun", false);
        const bool blast = get_bool && get_bool(event, "blast", false);
        const bool is_ak47 = weapon == 26;
        const bool is_r99 = weapon == 7;
        const bool eligible = get_bool && (is_ak47 || is_r99) && !minigun && !blast;
        kill_for_r99 = is_r99;
        TRACE_LOG("infected_death attacker=%d infected_id=%d weapon_id=%d id_is_ak47=%d id_is_r99=%d "
                 "holding_ak47=%d holding_r99=%d minigun=%d blast=%d%s",
                 attacker, victim.entity_id, weapon, is_ak47, is_r99, game.holding_ak47, game.holding_r99,
                 minigun, blast, eligible ? "" : " skipped_other");
        if (!eligible)
            goto done;
        kind = classify_victim(&victim, &info);
        if (!kind && info.team == 3)
            goto done; // Unresolved player class is not a common infected.
        if (!kind)
            kind = EVO_KILL_COMMON;
    } else if (!strcmp(name, "player_death")) {
        source = EVO_SOURCE_PLAYER_DEATH;
        aborted = get_bool && get_bool(event, "abort", false);
        victim.user_id = get_int(event, "userid", 0);
        const int live_index = index_of_user(victim.user_id);
        victim.entity_id = live_index > 0 ? live_index : get_int(event, "entityid", 0);
        GetString get_string = METHOD(GetString, event, EVENT_GetString);
        const char *victim_name = get_string ? get_string(event, "victimname", "") : "";
        const EvoKill named = named_infected(victim_name, &si_type);
        if (diagnostic || verbose_log) diag_text(victim_text, victim_name);
        const char *weapon = get_string ? get_string(event, "weapon", "") : "";
        const bool is_ak47 = weapon_contains_ak47(weapon);
        const bool is_r99 = weapon_contains_smg_silenced(weapon);
        const bool eligible = is_ak47 || is_r99;
        kill_for_r99 = is_r99;
        const bool missing_weapon = !weapon || !*weapon;
        if (diagnostic || verbose_log) diag_text(weapon_text, weapon);
        if (diagnostic) diagnostic_weapon_id = get_int(event, "weapon_id", -1);
        if (trace) log_line("EvoPath event=%s step=fields userid=%d entity=%d named=%d r99=%d",
                            name, victim.user_id, victim.entity_id, named, kill_for_r99);
        kind = 0;
        if (eligible && !aborted) {
            EvoKill entity = 0;
            // Non-player deaths (including Witch) can carry a retired entityid.
            // Only inspect a live player resolved via its userid, never the raw death index.
            if (named != EVO_KILL_BOSS && victim.user_id > 0 && live_index > 0)
                entity = classify_victim(&victim, &info);
            // Boss evidence wins over an SI-like display name. Never classify
            // a survivor or an unknown class as SI solely by team membership.
            if (entity == EVO_KILL_BOSS || (entity && named != EVO_KILL_BOSS)) {
                kind = entity;
                match = "entity";
            } else if (info.team == -1 || info.team == 3) {
                kind = named;
                match = "name";
            }
        }
        TRACE_LOG("player_death attacker=%d victim_userid=%d entity_id=%d victimname=%s "
                 "weapon=%s holding_ak47=%d holding_r99=%d kill_kind=%d%s",
                 attacker, victim.user_id, victim.entity_id, victim_text,
                 weapon_text, game.holding_ak47, game.holding_r99, kind, eligible ? "" : " skipped_other");
        if (!kind) {
            result = aborted ? "aborted" : missing_weapon ? "missing_weapon" :
                     !eligible ? "wrong_weapon" : "unclassified";
            goto report;
        }
    } else if (witch || !strcmp(name, "tank_killed")) {
        source = EVO_SOURCE_BOSS_EVENT;
        kind = EVO_KILL_BOSS;
        if (witch) {
            victim.entity_id = get_int(event, "witchid", 0);
        } else {
            victim.user_id = get_int(event, "userid", 0);
            victim.entity_id = index_of_user(victim.user_id);
            if (victim.entity_id <= 0)
                victim.entity_id = get_int(event, "tankid", 0);
        }
        melee_only = get_bool && get_bool(event, "melee_only", false);
        GetString get_string = METHOD(GetString, event, EVENT_GetString);
        const char *weapon = get_string ? get_string(event, "weapon", "") : "";
        if (diagnostic) diag_text(weapon_text, weapon);
        const bool has_weapon = weapon && *weapon;
        const bool ak_weapon = has_weapon && weapon_contains_ak47(weapon);
        const bool r99_weapon = has_weapon && weapon_contains_smg_silenced(weapon);
        const int weapon_id = get_int(event, "weapon_id", -1);
        diagnostic_weapon_id = weapon_id;
        if (trace) log_line("EvoPath event=%s step=fields entity=%d", name, victim.entity_id);
        // Retail boss-only events omit the killing weapon. Preserve the Stage 0
        // held-weapon fallback when weapon-bearing metadata is unavailable.
        const bool prior_ak = evo_take_candidate(&waiting_si, victim, GetTickCount64(), &feedback_sent);
        const bool prior_r99 = evo_take_candidate(&r99_evo_rt.waiting_si, victim, GetTickCount64(), &feedback_sent);
        const bool from_ak47 = has_weapon ? ak_weapon :
                               weapon_id >= 0 ? weapon_id == 26 : (prior_ak || game.holding_ak47);
        const bool from_r99 = has_weapon ? r99_weapon :
                              weapon_id >= 0 ? weapon_id == 7 : (prior_r99 || game.holding_r99);
        kill_for_r99 = !from_ak47 && from_r99;
        const bool eligible = get_bool && (from_ak47 || from_r99) && !melee_only;
        TRACE_LOG("%s attacker=%d victim_userid=%d entity_id=%d holding_ak47=%d holding_r99=%d melee_only=%d%s",
                 name, attacker, victim.user_id, victim.entity_id, game.holding_ak47, game.holding_r99, melee_only,
                 eligible ? "" : " skipped_other");
        match = "boss_event";
        if (!eligible) {
            result = !get_bool ? "no_bool_reader" : melee_only ? "melee_only" : "wrong_weapon";
            goto report;
        }
    } else {
        goto done;
    }

    // Validate before consuming feedback, queuing provisional points or crediting kills.
    if (!(kill_for_r99 ? game.holding_r99 : game.holding_ak47) &&
        (weapon_slot(game.weapon_index,kill_for_r99) || !mounted_view(kill_for_r99))) {
        result = "unowned_model";
        goto report;
    }
    EvoState *target_evo = kill_for_r99 ? &r99_evo_rt.evo : &plugin.evo;
    EvoWaiting *target_wait = kill_for_r99 ? &r99_evo_rt.waiting_si : &waiting_si;
    before = target_evo->score;

    EvoDecision decision;
    if (info.zombie >= 1 && info.zombie <= 6) si_type = (unsigned)info.zombie;
    feedback_sent |= kind == EVO_KILL_SPECIAL && lyt.sounds.next &&
        lyt_consume_sound(&lyt.sounds, si_type, GetTickCount64());
    // A scoreboard credit can now land before the old 350 ms handoff window ends.
    // Only bridge a matching type on the first native event, never after another shot.
    if (hud_handoff && kind==EVO_KILL_SPECIAL && si_type>=1 && si_type<=6) {
        const uint64_t feed=lyt.settled_feed[si_type];
        if(feed && last_hud_shot<=feed && GetTickCount64()-feed<=LYT_HANDOFF_MS) {
            lyt.native=true;
            memset(&lyt.track,0,sizeof(lyt.track));
            result="hud_already_credited";
            goto report;
        }
    }
    if (kind == EVO_KILL_SPECIAL && source == EVO_SOURCE_PLAYER_DEATH && !strcmp(match, "name")) {
        if (victim.user_id <= 0 && victim.entity_id <= 0) {
            result = "not_queued";
            goto report;
        }
        // An EMS layout alone is not evidence of LYT. Native kills settle in this callback.
        if (lyt.announced) {
            const bool accepted=evo_wait_special(target_wait, target_evo, victim, GetTickCount64(), feedback_sent);
            if (accepted && !feedback_sent)
                target_wait->entries[target_wait->count-1].feedback_sent=play_kill_feedback_for(game, kill_for_r99);
            result = accepted ? "pending_identity" : "not_queued";
            goto report;
        }
    }
    if ((kind == EVO_KILL_SPECIAL || kind == EVO_KILL_BOSS) && source != EVO_SOURCE_BOSS_EVENT)
        evo_take_candidate(target_wait, victim, GetTickCount64(), &feedback_sent);
    if (source == EVO_SOURCE_INFECTED_DEATH && kind == EVO_KILL_SPECIAL) {
        lyt.native = true;
        memset(&lyt.track, 0, sizeof(lyt.track));
    }
    if (trace) log_line("EvoPath event=%s r99=%d step=before_score kind=%d", name, kill_for_r99, kind);
    trigger = credit_evo_for(kill_for_r99, game, kind, victim, source, &decision, trace, feedback_sent);
    result = decision == EVO_NEW ? "credited" : decision == EVO_UPGRADE ? "upgrade" : "duplicate";
    if (!kill_for_r99) log_score(name, before, trigger);
    else TRACE_LOG("R99 %s delta=%" PRIu64 " score=%" PRIu64 " tier=%" PRIu64 " stage=%u encore=%" PRIu64 " action=%s",
                   name, target_evo->score - before, target_evo->score, target_evo->last_tier,
                   target_evo->stage, target_evo->encore_count, trigger_name(trigger));
report:
    if (diagnostic || (!observe && (kind == EVO_KILL_SPECIAL || kind == EVO_KILL_BOSS) && diag_allow(true))) {
        const EvoState *rep_evo = kill_for_r99 ? &r99_evo_rt.evo : &plugin.evo;
        log_line("EvoDiag event=%s local=%d result=%s victim=\"%s\" weapon=\"%s\" weapon_id=%d "
                 "held=%d abort=%d melee=%d entity=%d class=%s team=%d zombie=%d via=%s kind=%s "
                 "before=%" PRIu64 " after=%" PRIu64 " stage=%u action=%s%s",
                 name, local, result, victim_text, weapon_text, diagnostic_weapon_id,
                 kill_for_r99 ? game.holding_r99 : game.holding_ak47, aborted, melee_only, victim.entity_id,
                 info.network, info.team, info.zombie, match,
                 kind == EVO_KILL_SPECIAL ? "special" : kind == EVO_KILL_BOSS ? "boss" :
                 kind == EVO_KILL_COMMON ? "common" : "-", before, rep_evo->score, rep_evo->stage,
                 trigger_name(trigger), kill_for_r99 ? " r99=1" : "");
    }
done:
    unlock_plugin();
}

static void *SDK_THISCALL destroy_listener(void *self, unsigned flags)
{
    (void)flags;
    return self;
}

static int SDK_THISCALL event_debug_id(void *self)
{
    (void)self;
    return 42;  // igameevents.h:89, EVENT_DEBUG_ID_INIT
}

static const struct {
    void *(SDK_THISCALL *destroy)(void *, unsigned);
    void (SDK_THISCALL *fire)(void *, void *);
    int (SDK_THISCALL *debug_id)(void *);
} listener_vtable = {destroy_listener, fire_event, event_debug_id};
static struct { const void *vtable; } listener = {&listener_vtable};

enum { VECTOR_SETTER_PREFIX_LENGTH = 24 };

static SetLocalVectorFn local_vector_setter(ByteSpan text, const unsigned char *call,
                                            const unsigned char prefix[VECTOR_SETTER_PREFIX_LENGTH])
{
    int32_t displacement;
    memcpy(&displacement, call + 1, sizeof(displacement));
    const uintptr_t address = (uintptr_t)(call + 5) + (uintptr_t)displacement;
    const uintptr_t start = (uintptr_t)text.data;
    const unsigned char *target = (const unsigned char *)address;
    if (text.size < VECTOR_SETTER_PREFIX_LENGTH || address < start ||
        address - start > text.size - VECTOR_SETTER_PREFIX_LENGTH ||
        memcmp(target, prefix, VECTOR_SETTER_PREFIX_LENGTH) || !executable_address(target))
        return NULL;
    return (SetLocalVectorFn)(const void *)target;
}

static SetLocalVectorFn unique_vector_prologue(ByteSpan text,
                                                const unsigned char prefix[VECTOR_SETTER_PREFIX_LENGTH])
{
    const unsigned char *at = find_bytes(text, prefix, VECTOR_SETTER_PREFIX_LENGTH);
    if (!at || !executable_address(at))
        return NULL;
    ByteSpan rest = {at + 1, text.size - (size_t)(at + 1 - text.data)};
    return find_bytes(rest, prefix, VECTOR_SETTER_PREFIX_LENGTH) ? NULL : (SetLocalVectorFn)(const void *)at;
}

static struct {
    HMODULE module;
    SetLocalVectorFn set_origin, set_angles;
    const char *path;
} setter_cache;

static const char *resolve_viewmodel_setters(void)
{
    static const unsigned char origin_prefix[VECTOR_SETTER_PREFIX_LENGTH] = {
        0x55, 0x8b, 0xec, 0x56, 0x57, 0x8b, 0x7d, 0x08, 0xf3, 0x0f, 0x10, 0x07,
        0x8b, 0xf1, 0x0f, 0x2e, 0x86, VM_LOCAL_ORIGIN_OFFSET, 0, 0, 0, 0x9f, 0xf6, 0xc4
    };
    static const unsigned char angles_prefix[VECTOR_SETTER_PREFIX_LENGTH] = {
        0x55, 0x8b, 0xec, 0x56, 0x57, 0x8b, 0x7d, 0x08, 0xf3, 0x0f, 0x10, 0x07,
        0x8b, 0xf1, 0x0f, 0x2e, 0x86, VM_LOCAL_ANGLES_OFFSET, 0, 0, 0, 0x9f, 0xf6, 0xc4
    };
    static const unsigned char origin_call[] = {0x8d, 0x45, 0xc4, 0x50, 0x8b, 0xce, 0xe8};
    static const unsigned char angles_call[] = {0x8d, 0x4d, 0xd0, 0x51, 0x8b, 0xce, 0xe8};
    enum { PAIR_LENGTH = 22, ANGLES_START = 11 };
    const ByteSpan text = module_section(plugin.client_module, ".text");
    const unsigned char *pair = NULL;
    ByteSpan rest = text;
    const unsigned char *at;
    while ((at = find_bytes(rest, origin_call, sizeof(origin_call)))) {
        if (rest.size - (size_t)(at - rest.data) < PAIR_LENGTH)
            break;
        rest = (ByteSpan){at + 1, rest.size - (size_t)(at + 1 - rest.data)};
        if (memcmp(at + ANGLES_START, angles_call, sizeof(angles_call)))
            continue;
        if (pair) {
            pair = NULL;
            break;
        }
        pair = at;
    }
    if (pair && executable_address(pair)) {
        const SetLocalVectorFn origin = local_vector_setter(text, pair + 6, origin_prefix);
        const SetLocalVectorFn angles = local_vector_setter(text, pair + 17, angles_prefix);
        if (origin && angles) {
            setter_cache.set_origin = origin;
            setter_cache.set_angles = angles;
            return "callpair";
        }
    }
    const SetLocalVectorFn origin = unique_vector_prologue(text, origin_prefix);
    const SetLocalVectorFn angles = unique_vector_prologue(text, angles_prefix);
    if (origin && angles) {
        setter_cache.set_origin = origin;
        setter_cache.set_angles = angles;
        return "prologue";
    }
    return "unresolved";
}

static const char *bind_viewmodel_setters(VtableHook *hook)
{
    if (!setter_cache.path || setter_cache.module != plugin.client_module) {
        setter_cache.module = plugin.client_module;
        setter_cache.set_origin = setter_cache.set_angles = NULL;
        setter_cache.path = resolve_viewmodel_setters();
    }
    if (hook) {
        hook->set_origin = setter_cache.set_origin;
        hook->set_angles = setter_cache.set_angles;
    }
    return setter_cache.path;
}

static bool is_hip_fire_base(int seq)
{
    return seq == VM_SEQ_FIRE || seq == VM_SEQ_FIRE_VAR1 || seq == VM_SEQ_FIRE_VAR2;
}

static bool is_hip_fire_layer(int seq)
{
    return seq == VM_SEQ_FIRE_LAYER || seq == VM_SEQ_FIRE_VAR1_LAYER || seq == VM_SEQ_FIRE_VAR2_LAYER;
}

static int ads_fire_sequence(int seq, bool to_ads)
{
    if (to_ads) {
        if (is_hip_fire_base(seq))
            return VM_SEQ_ADS_FIRE;
        if (is_hip_fire_layer(seq))
            return VM_SEQ_ADS_FIRE_LAYER;
    } else {
        if (seq == VM_SEQ_ADS_FIRE)
            return VM_SEQ_FIRE;
        if (seq == VM_SEQ_ADS_FIRE_LAYER)
            return VM_SEQ_FIRE_LAYER;
    }
    return seq;
}

static void enforce_ads_sequence(void *vm)
{
    if (plugin.map_transitioning)
        return;
    const bool tactical = plugin.reload_active && plugin.reload_is_tactical && slot_config(active_r99)->tactical_reload;
    const bool to_ads = plugin.ads.aiming || plugin.ads.eased > 0.35f;
    if (!tactical) {
        if (plugin.reload_active || (!to_ads && plugin.ads.eased > 0.0001f))
            return;
        unsigned char flag;
        if ((read_netvar(plugin.ads_weapon, plugin.net.reload, &flag, sizeof(flag)) && flag) ||
            (read_netvar(plugin.ads_player, plugin.net.incap, &flag, sizeof(flag)) && flag) ||
            (read_netvar(plugin.ads_player, plugin.net.life_state, &flag, sizeof(flag)) && flag))
            return;
    }

    // The server-owned base and layer sequence netvars must stay prediction-clean.
    void *layers;
    int count;
    if (!vm_anim_layers(vm, &layers, &count, true))
        return;
    unsigned overlays_rewritten = 0;
    for (int i = 0; i < count; ++i) {
        unsigned char *layer = (unsigned char *)layers + i * ANIM_LAYER_STRIDE;
        void *owner;
        int seq;
        memcpy(&owner, layer + ANIM_LAYER_OWNER_OFFSET, sizeof(owner));
        if (owner && owner != vm)
            continue;
        memcpy(&seq, layer + ANIM_LAYER_SEQUENCE_OFFSET, sizeof(seq));
        const int sequence = active_r99 ? r99_overlay_sequence(seq,tactical,to_ads) : tactical ? (seq == VM_SEQ_RELOAD ? VM_SEQ_RELOAD_TAC :
                                        seq == VM_SEQ_RELOAD_LAYER ? VM_SEQ_RELOAD_TAC_LAYER : seq) :
                                        ads_fire_sequence(seq, to_ads);
        if (sequence != seq) {
            memcpy(layer + ANIM_LAYER_SEQUENCE_OFFSET, &sequence, sizeof(sequence));
            ++overlays_rewritten;
        }
    }
    if (tactical && !plugin.reload_tactical_logged && overlays_rewritten > 0) {
        plugin.reload_tactical_logged = true;
        TRACE_LOG("reload tactical applied overlays=%u", overlays_rewritten);
    }
}

static void write_evo_model(void *vm)
{
    write_netvar(vm, plugin.net.pose, plugin.evo.vent_poses, sizeof(plugin.evo.vent_poses));
    // Never feed a cosmetic optic back into the predicted viewmodel in D3D mode.
    if (use_d3d9_vfx() && plugin.d3d9_was_active) return;
    const int body = plugin.config.optic + 3 * (int)plugin.evo.shell_variant;
    write_netvar(vm, plugin.net.body, &body, sizeof(body));
}
static bool recoil_clip_edge(void *weapon, int clip)
{
    return weapon && weapon == plugin.recoil_weapon && clip >= 0 &&
           plugin.last_weapon_clip > clip && plugin.last_weapon_clip - clip <= 2;
}

static bool recoil_pitch_edge(float pitch, bool air)
{
    // Keep the initial shot discriminator separate from filtering a confirmed burst.
    const float limit = air ? 35.0f : ADS_MAX_RECOIL_PITCH_DEG;
    return plugin.has_last_raw_punch && pitch >= -limit && plugin.last_raw_punch[0] <= 0.0f &&
           pitch < plugin.last_raw_punch[0] - 0.65f;
}

// The engine reuses a viewmodel entity across weapon changes. Reject a stale
// frame snapshot before touching poses, recoil, hands or draw state.
static bool frame_owner_current(void)
{
    uint32_t handle;
    int16_t index;
    return plugin.active_ak47_vm && plugin.ads_player && !plugin.map_transitioning &&
        read_netvar(plugin.ads_player,plugin.net.active_weapon,&handle,sizeof(handle)) &&
        handle==plugin.active_weapon_handle &&
        read_netvar(plugin.ads_player,plugin.net.viewmodel,&handle,sizeof(handle)) &&
        handle==plugin.active_vm_handle &&
        read_netvar(plugin.active_ak47_vm,plugin.net.model_index,&index,sizeof(index)) &&
        index==plugin.active_model_index;
}

static void SDK_THISCALL hook_calc_viewmodel_view(void *self, void *owner, const float eye_pos[3],
                                                 const float eye_ang[3])
{
    lock_plugin();
    const bool ours = self == plugin.active_ak47_vm && frame_owner_current();
    if (ours) enforce_ads_sequence(self);
    if (ours && !active_r99)
        write_evo_model(self);
    VtableEntry *table = vtable_of(self);
    CalcViewModelViewFn original = NULL;
    SetLocalVectorFn set_origin = NULL, set_angles = NULL;
    if (table) {
        for (unsigned i = 0; i < MAX_VIEWMODEL_HOOKS; ++i) {
            const VtableHook *hook = &plugin.vm_hooks[i];
            if (hook->slot == &table[PVM_CalcViewModelView]) {
                original = (CalcViewModelViewFn)hook->original;
                set_origin = hook->set_origin;
                set_angles = hook->set_angles;
                break;
            }
        }
    }
    AdsState ads = plugin.ads;
    const AdsLocoState loco_snap = loco_rt.state;
    const bool adjust = ours && ads.eased > 0.0001f;
    const bool hip_pose = ours && !adjust;
    const bool hip_jolt = hip_pose && !plugin.hipfire_suppress_jolt;
    bool has_punch = plugin.has_last_raw_punch;
    float raw_punch[3];
    memcpy(raw_punch, plugin.last_raw_punch, sizeof(raw_punch));
    // CalcView adds player+0x1204 directly at client+208F1. Last OverrideView's
    // sample is stale, especially on the first predicted shot and during decay.
    float vm_eye[3], live[3];
    int flags = 0;
    if ((adjust || hip_pose) && owner && owner == plugin.ads_player &&
        read_netvar(owner, loco_rt.net_flags, &flags, sizeof(flags)) &&
        (!(flags & 1) || ads.airborne_recoil_timer > 0.0f) && read_player_punch(owner, live)) {
        int clip = -1;
        const bool edge = !plugin.hipfire_suppress_jolt &&
            (recoil_pitch_edge(live[0], true) ||
             (read_netvar(plugin.ads_weapon, plugin.net.clip1, &clip, sizeof(clip)) &&
              recoil_clip_edge(plugin.ads_weapon, clip)));
        ads_prepare_vm_eye(&ads, !(flags & 1), edge, live, eye_ang, vm_eye);
        eye_ang = vm_eye;
        memcpy(raw_punch, live, sizeof(live));
        has_punch = true;
    }
    const bool stabilize = adjust && plugin.camera_valid && set_origin && set_angles;
    float view_pos[3], view_ang[3];
    if (stabilize)
        ads_blend_viewmodel_pose(eye_pos, eye_ang, plugin.cam_origin, plugin.cam_angles,
                                 ads.eased, view_pos, view_ang);
    unlock_plugin();
    if (!original)
        return;
    if (adjust) {
        float pos[3], ang[3];
        ads_apply_viewmodel_pose(stabilize ? view_pos : eye_pos, stabilize ? view_ang : eye_ang,
                                 ads.cur_shift_fwd, ads.cur_shift_right,
                                 ads.cur_shift_up, ads.cur_unroll_deg, ads.eased, pos, ang);
        original(self, owner, pos, ang);
        if (stabilize && ads.eased >= 0.995f) {
            set_origin(self, pos);
            set_angles(self, ang);
        } else if (stabilize) {
            const unsigned char *base = self;
            const float *origin = (const float *)(base + VM_LOCAL_ORIGIN_OFFSET);
            const float *angles = (const float *)(base + VM_LOCAL_ANGLES_OFFSET);
            float loco_pos[3], loco_ang[3], final_pos[3], final_ang[3];
            ads_apply_locomotion(&loco_snap, origin, angles, ads.eased, loco_pos, loco_ang);
            ads_blend_viewmodel_pose(loco_pos, loco_ang, pos, ang, ads.eased, final_pos, final_ang);
            set_origin(self, final_pos);
            set_angles(self, final_ang);
        }
    } else if (hip_pose) {
        // Feed the corrected eye into native lag and Left4Neko sway, not a post-lag offset.
        original(self, owner, eye_pos, eye_ang);
        if (set_origin && set_angles) {
            const unsigned char *base = self;
            const float *origin = (const float *)(base + VM_LOCAL_ORIGIN_OFFSET);
            const float *angles = (const float *)(base + VM_LOCAL_ANGLES_OFFSET);
            float final_pos[3], final_ang[3];
            if (hip_jolt) {
                ads_apply_hipfire_jolt(&ads, origin, angles, raw_punch, has_punch, final_pos, final_ang);
            } else {
                memcpy(final_pos, origin, sizeof(final_pos));
                memcpy(final_ang, angles, sizeof(final_ang));
            }
            if (ads.airborne_recoil_timer > 0.0f && ads.jolt_burst_timer < 0.45f)
                TRACE_LOG("jump VM eye=%.3f original=%.3f jolt=%.3f", eye_ang[0], angles[0], final_ang[0]);
            ads_apply_locomotion(&loco_snap, final_pos, final_ang, ads.eased, final_pos, final_ang);
            bool changed = false;
            for (unsigned i = 0; i < 3; ++i) {
                if (!isfinite(final_pos[i]) || !isfinite(final_ang[i]))
                    return;
                changed |= fabsf(final_pos[i] - origin[i]) > 1e-6f ||
                           fabsf(final_ang[i] - angles[i]) > 1e-6f;
            }
            if (changed) {
                set_origin(self, final_pos);
                set_angles(self, final_ang);
            }
        }
    } else {
        original(self, owner, eye_pos, eye_ang);
    }
}

typedef const float *(SDK_THISCALL *GetPunchFn)(void *);
typedef void (SDK_THISCALL *FormatAttachFn)(void *, int, float (*)[4]);

static VtableHook *find_hook(VtableHook hooks[], VtableEntry *slot)
{
    VtableHook *unused = NULL;
    for (unsigned i = 0; i < MAX_VIEWMODEL_HOOKS; ++i) {
        if (hooks[i].slot == slot)
            return &hooks[i];
        if (!hooks[i].slot && !unused)
            unused = &hooks[i];
    }
    return unused;
}

static bool install_effect_hook(VtableHook hooks[], VtableEntry *table, unsigned index,
                                VtableEntry replacement, const char *name)
{
    if (!table)
        return false;
    VtableHook *hook = find_hook(hooks, &table[index]);
    if (!hook)
        return false;
    if (hook->slot)
        return *hook->slot == replacement;
    if (!vtable_hook_install(hook, table, index, replacement, NULL))
        return false;
    log_line("%s hook table=%p slot=%u", name, (void *)table, index);
    return true;
}

static const float *SDK_THISCALL hook_player_get_punch_angle(void *self)
{
    static _Thread_local float filtered[3];
    const uintptr_t ret_addr = (uintptr_t)__builtin_return_address(0);
    lock_plugin();
    VtableEntry *table = *(VtableEntry **)self;
    const VtableHook *hook = find_hook(plugin.punch_hooks, &table[PLAYER_GetPunchAngle]);
    GetPunchFn original = hook ? (GetPunchFn)hook->original : NULL;
    const uintptr_t base = (uintptr_t)plugin.client_module;
    const bool laser = base && ret_addr >= base + CLIENT_GET_FINAL_AIM_START_RVA &&
        ret_addr < base + CLIENT_GET_FINAL_AIM_END_RVA && self == plugin.ads_player &&
        plugin.ads_weapon && frame_owner_current();
    AdsState ads_snap;
    if (laser)
        ads_snap = plugin.ads;
    unlock_plugin();
    const float *raw = original ? original(self) : NULL;
    if (!laser || !raw)
        return raw;
    ads_filter_laser_punch(&ads_snap, raw, filtered);
    return filtered;
}

static void SDK_THISCALL hook_format_viewmodel_attachment(void *self, int index, float mat[3][4])
{
    lock_plugin();
    VtableEntry *table = *(VtableEntry **)self;
    const VtableHook *hook = find_hook(plugin.format_hooks, &table[PVM_FormatViewModelAttachment]);
    FormatAttachFn original = hook ? (FormatAttachFn)hook->original : NULL;
    if (self == plugin.active_ak47_vm && !in_internal_attach_query && mat && plugin.camera_valid && frame_owner_current()) {
        const RenderAttachments *cache = &plugin.rendered;
        const AdsBoneCorrection *corr = &plugin.ads_bone_corr;
        const float w = plugin.ads.eased;
        const bool hip_fire = w <= 0.0001f && plugin.ads.jolt_burst_timer < 0.45f;
        bool restored = false;
        if ((w >= 0.995f || hip_fire) && cache->model == plugin.active_model &&
            cache->vm_handle == plugin.active_vm_handle) {
            const unsigned count = hip_fire ? FLASHLIGHT_POSE : RENDER_POSES;
            for (unsigned i = 0; i < count; ++i) {
                if (cache->poses[i].valid && cache->poses[i].index == index) {
                    restored = ads_reconstruct_attach_world(plugin.cam_origin, plugin.cam_angles,
                                                            cache->poses[i].local, mat);
                    break;
                }
            }
        }
        if (!restored && w > 0.0001f && corr->valid && corr->vm_handle == plugin.active_vm_handle)
            ads_apply_world_corr_at_origin(corr->world_corr, corr->cam_origin, plugin.cam_origin, mat, mat);
    }
    unlock_plugin();
    // The engine owns the final viewmodel FOV projection.
    if (original)
        original(self, index, mat);
}

static bool hook_viewmodel(void *viewmodel)
{
    VtableEntry *table = vtable_of(viewmodel);
    if (!memory_access(table, (PVM_CalcViewModelView + 1) * sizeof(*table), false))
        return false;
    VtableHook *free_hook = find_hook(plugin.vm_hooks, &table[PVM_CalcViewModelView]);
    if (!install_effect_hook(plugin.format_hooks, table, PVM_FormatViewModelAttachment,
                             (VtableEntry)hook_format_viewmodel_attachment, "FormatViewModelAttachment"))
        return false;
    if (free_hook && free_hook->slot)
        return *free_hook->slot == free_hook->replacement;
    if (!free_hook || !vtable_hook_install(free_hook, table, PVM_CalcViewModelView,
                                          (VtableEntry)hook_calc_viewmodel_view, NULL))
        return false;
    const char *path = bind_viewmodel_setters(free_hook);
    log_line("CalcViewModelView hook table=%p slot=%u original=%p SetLocalOrigin=%p SetLocalAngles=%p path=%s",
             (void *)table, PVM_CalcViewModelView, (void *)free_hook->original,
             (void *)free_hook->set_origin, (void *)free_hook->set_angles, path);
    return true;
}

static float frame_dt(void)
{
    LARGE_INTEGER now;
    if (!plugin.frame_frequency.QuadPart || !QueryPerformanceCounter(&now))
        return 0.0f;
    const LONGLONG previous = plugin.last_frame.QuadPart;
    plugin.last_frame = now;
    return previous ? (float)((double)(now.QuadPart - previous) / plugin.frame_frequency.QuadPart)
                    : 0.0f;
}

static bool game_foreground(void)
{
    DWORD pid = 0;
    HWND foreground = GetForegroundWindow();
    return foreground && GetWindowThreadProcessId(foreground, &pid) && pid == GetCurrentProcessId();
}

static bool game_ui_blocked(void)
{
    BoolMethod visible = METHOD(BoolMethod, plugin.engine_vgui, ENGINEVGUI_IsGameUIVisible);
    CURSORINFO cursor = {.cbSize = sizeof(cursor)};
    return (visible && visible(plugin.engine_vgui)) ||
           (GetCursorInfo(&cursor) && (cursor.flags & CURSOR_SHOWING));
}

static void *entity_renderable(void *entity)
{
    return entity ? (char *)entity + SDK_ENTITY_RENDERABLE_OFFSET : NULL;
}

// Called under lock. Cache a negative lookup too; the index belongs to the model,
// not to the entity, and does not need to be looked up for every draw.
static int cached_evo_core_attachment(void)
{
    if (plugin.evo_core_model != plugin.active_model) {
        void *renderable = entity_renderable(plugin.active_ak47_vm);
        LookupAttachment lookup = METHOD(LookupAttachment, renderable, RENDERABLE_LookupAttachment);
        plugin.evo_core_attach = lookup ? lookup(renderable, "evo_core") : 0;
        if (lookup || !plugin.active_model)
            plugin.evo_core_model = plugin.active_model;
    }
    return plugin.evo_core_attach;
}

static bool normalize_sample(const char *sample, char *path, size_t capacity)
{
    if (!sample) return false;
    sample += strspn(sample, "*#)(@^><~!?");
    size_t n = 0;
    while (sample[n]) {
        if (n == capacity - 1) return false;
        path[n] = sample[n] == '\\' ? '/' : sample[n];
        ++n;
    }
    path[n] = 0;
    return true;
}

static bool deploy_sample(const char *path)
{
    return !_stricmp(path, "weapons/rifle_ak47/gunother/rifle_deploy_1.wav") ||
           !_stricmp(path, "AK47.Deploy");
}

static bool inspect_sample(const char *path)
{
    return !_stricmp(path, "KanouFlatline.Inspect") || !_stricmp(path, "weapons/apex_flatline_toptier_kanou/inspect_basic_new.wav");
}

static bool gun_sample(const char *path)
{
    return !_stricmp(path, "weapons/rifle_ak47/gunfire/rifle_fire_1.wav") ||
           !_stricmp(path, "weapons/rifle_ak47/gunfire/rifle_fire_1_incendiary.wav") ||
           !_stricmp(path, "weapons/apex_flatline_toptier_kanou/gunfire/rifle_fire_2.wav") ||
           !_stricmp(path, "weapons/apex_flatline_toptier_kanou/gunfire/rifle_fire_3.wav");
}

/* All producers hold lock, including callbacks from engine sound dispatch.
   Do not mute a shot until the renderer actually accepted the command. */
enum { FB_NOT_READY=1, FB_INACTIVE=2, FB_REMOTE=4, FB_CLIP=8, FB_FULL=16 };

static bool fallback_shot(unsigned reason)
{
    ++audio_rt.vpk;
    audio_rt.fallback_mask |= reason;
    return false;
}

static bool filter_targets_local(void *filter, int local_idx)
{
    if (!filter || local_idx <= 0) return false;
    typedef int (SDK_THISCALL *CountFn)(void *);
    typedef int (SDK_THISCALL *IndexFn)(void *, int);
    CountFn get_count = METHOD(CountFn, filter, FILTER_GetRecipientCount);
    IndexFn get_index = METHOD(IndexFn, filter, FILTER_GetRecipientIndex);
    if (!get_count || !get_index) return false;
    int n = get_count(filter);
    if (n <= 0 || n > 64) return false;
    for (int i = 0; i < n; ++i)
        if (get_index(filter, i) == local_idx) return true;
    return false;
}

static bool start_inspect(float volume, ULONGLONG now, const char *source)
{
    // The base sequence and overlay can dispatch the same first-frame sound.
    if (audio_rt.inspect_playing) return true;
    if (!(audio_rt.local_r99 ? r99_audio_trigger_inspect(volume) : flatline_audio_trigger_inspect(volume > 1.f ? 1.f : volume))) return false;
    audio_rt.inspect_pending_until = 0;
    audio_rt.inspect_playing = true;
    audio_rt.inspect_started_ms = audio_rt.inspect_seen_ms = now;
    TRACE_LOG("KanouayaAudio inspect start=%s", source);
    return true;
}

static bool replace_inspect(void *self, void *filter, int ent, float volume)
{
    if (!audio_rt.local_active_ak47 || !ads_config_indep_gunfire_get() ||
        self != plugin.sound || !flatline_audio_is_ready()) return false;
    const ULONGLONG now = GetTickCount64();
    if (!audio_rt.last_drawn_ms || now - audio_rt.last_drawn_ms > 250) return false;
    if (ent != -1 && (ent <= 0 || (ent != audio_rt.local_player_index &&
        ent != audio_rt.local_weapon_entindex && ent != audio_rt.local_viewmodel_entindex))) return false;
    if (!filter_targets_local(filter, audio_rt.local_player_index)) return false;
    return start_inspect(volume, now, "event");
}

static bool replace_r99_shot(void *self, void *filter, int ent, float soundtime)
{
    ULONGLONG now = GetTickCount64();
    audio_rt.last_capture = now;
    ++audio_rt.plays;
    const bool prev_r99 = ads_select_r99(true);
    const bool indep_on = ads_config_indep_gunfire_get();
    const bool low_ammo = ads_config_low_ammo_cue_get();
    ads_select_r99(prev_r99);
    if (!audio_rt.local_r99 || !indep_on)
        return fallback_shot(FB_INACTIVE);
    if (self != plugin.sound || (ent != -1 && ent != audio_rt.local_player_index &&
        (ent <= 0 || ent != audio_rt.local_weapon_entindex))) return fallback_shot(FB_REMOTE);
    if (!filter_targets_local(filter, audio_rt.local_player_index)) {
        ++audio_rt.filter_skipped;
        return false;
    }
    if (audio_rt.last_shot && now - audio_rt.last_shot < 35) {
        ++audio_rt.dedup_swallowed;
        int cur_dup;
        if (r99_audio_is_ready() &&
            read_netvar(audio_rt.weapon, plugin.net.clip1, &cur_dup, sizeof(cur_dup)) &&
            cur_dup == 0 && !audio_rt.r99_empty_sent) {
            audio_rt.r99_empty_sent = true;
            audio_rt.last_clip = 0;
            r99_audio_empty_stop(low_ammo);
        }
        return true;
    }
    if (!r99_audio_is_ready()) return fallback_shot(FB_NOT_READY);
    const ULONGLONG seen = plugin.shoulder ? audio_rt.shoulder_active_ms : audio_rt.last_drawn_ms;
    if (!seen || now - seen > 250)
        return fallback_shot(FB_INACTIVE);
    int cur;
    if (!read_netvar(audio_rt.weapon, plugin.net.clip1, &cur, sizeof(cur)) || cur < 0)
        return fallback_shot(FB_CLIP);
    int rem = cur == 0 || cur < audio_rt.last_clip ? cur : cur - 1;
    if (!r99_audio_trigger_shot_at(rem, low_ammo, soundtime))
        return fallback_shot(r99_audio_is_ready() ? FB_FULL : FB_NOT_READY);
    audio_rt.inspect_pending_until = 0;
    audio_rt.inspect_playing = false;
    ++audio_rt.indep;
    audio_rt.last_clip = rem;
    audio_rt.last_shot = audio_rt.last_indep_ms = now;
    return true;
}

static bool replace_shot(void *self, void *filter, int ent, float soundtime)
{
    ULONGLONG now = GetTickCount64();
    audio_rt.last_capture = now;
    ++audio_rt.plays;
    if (!audio_rt.local_active_ak47 || !ads_config_indep_gunfire_get())
        return fallback_shot(FB_INACTIVE);
    if (self != plugin.sound || (ent != -1 && ent != audio_rt.local_player_index &&
        (ent <= 0 || ent != audio_rt.local_weapon_entindex))) return fallback_shot(FB_REMOTE);
    // Prediction replays can have no recipients. Leave them to the engine before dedup.
    if (!filter_targets_local(filter, audio_rt.local_player_index)) {
        ++audio_rt.filter_skipped;
        return false;
    }
    if (audio_rt.last_shot && now - audio_rt.last_shot < 25) {
        ++audio_rt.dedup_swallowed;
        return true;
    }
    if (!flatline_audio_is_ready()) return fallback_shot(FB_NOT_READY);
    // Third person hides the VM. Only a recent validated local weapon tick
    // can replace its draw heartbeat, never a teammate or a dropped world gun.
    const ULONGLONG seen = plugin.shoulder ? audio_rt.shoulder_active_ms : audio_rt.last_drawn_ms;
    if (!seen || now - seen > 250)
        return fallback_shot(FB_INACTIVE);
    int cur;
    if (!read_netvar(audio_rt.weapon, plugin.net.clip1, &cur, sizeof(cur)) || cur < 0)
        return fallback_shot(FB_CLIP);
    /* Compare against the previous frame or the previous accepted prediction.
       A smaller count already includes this shot; an unchanged count does not. */
    int rem = cur == 0 || cur < audio_rt.last_clip ? cur : cur - 1;
    int cue = ads_config_low_ammo_cue_get() ? rem : -1;
    audio_rt.low_until=0;
    if (!flatline_audio_trigger_shot_at(cue, soundtime)) {
        // Only the matching clip transition may supply a missing low-ammo cue.
        if(cue>=0 && cue<6) {
            audio_rt.pending_low_clip=cue;
            audio_rt.low_until=now+250;
        }
        return fallback_shot(flatline_audio_is_ready() ? FB_FULL : FB_NOT_READY);
    }
    audio_rt.inspect_pending_until = 0;
    audio_rt.inspect_playing = false;
    ++audio_rt.indep;
    LARGE_INTEGER qpc;
    if (!audio_rt.qpc_freq && QueryPerformanceFrequency(&qpc))
        audio_rt.qpc_freq = qpc.QuadPart;
    QueryPerformanceCounter(&qpc);
    if (audio_rt.last_shot_qpc && audio_rt.qpc_freq > 0 && audio_rt.dt_count < 48) {
        int64_t delta = (qpc.QuadPart - audio_rt.last_shot_qpc) * 1000 / audio_rt.qpc_freq;
        audio_rt.dt_ms[audio_rt.dt_count++] = (uint16_t)(delta < 0 ? 0 : delta > 65535 ? 65535 : delta);
    }
    audio_rt.last_shot_qpc = qpc.QuadPart;
    if (isfinite(soundtime) && soundtime > 0) {
        if (audio_rt.last_st > 0 && soundtime >= audio_rt.last_st) {
            double ms = ((double)soundtime - audio_rt.last_st) * 1000;
            uint16_t dt = ms >= 65535 ? 65535 : (uint16_t)(ms + 0.5);
            if (!audio_rt.have_st_dt || dt < audio_rt.st_dt_min) audio_rt.st_dt_min = dt;
            if (dt > audio_rt.st_dt_max) audio_rt.st_dt_max = dt;
            audio_rt.have_st_dt = true;
        }
        audio_rt.last_st = soundtime;
    } else audio_rt.last_st = 0;
    if (isfinite(soundtime) && fabsf(soundtime) > 1e-6f) {
        ++audio_rt.nz_soundtime;
        if (fabsf(soundtime) > audio_rt.max_soundtime) audio_rt.max_soundtime = fabsf(soundtime);
    }
    audio_rt.last_clip = rem;
    audio_rt.last_shot = audio_rt.last_indep_ms = now;
    return true;
}

static void sync_deploy(const GameContext *g, bool active, float dt)
{
    const ULONGLONG now = GetTickCount64();
    const bool changed = !active || deploy.held != g->active_weapon || deploy.player != g->local_index;
    if (deploy.held && !deploy.reported && dt*1000.f > deploy.max_gap) {
        deploy.max_gap = dt*1000.f;
        deploy.gap_at_ms = (unsigned)(now - deploy.equipped_ms);
    }
    if (deploy.held && !deploy.reported && (now - deploy.equipped_ms >= 1800 || changed)) {
        if (deploy.repeats || deploy.max_gap >= 45.0f || !deploy.heard)
            log_line("Flatline pickup heard=%d first_ms=%u duplicates=%u second_delta_ms=%u max_frame_gap_ms=%.1f gap_end_ms=%u",
                     deploy.heard, deploy.heard ? (unsigned)(deploy.first_ms-deploy.equipped_ms) : 0,
                     deploy.repeats, deploy.second_ms, deploy.max_gap, deploy.gap_at_ms);
        deploy.reported = true;
    }
    if (changed) {
        memset(&deploy, 0, sizeof(deploy));
        if (!active) return;
        deploy.held = g->active_weapon;
        deploy.player = g->local_index;
        deploy.equipped_ms = now;
    }
    deploy.weapon = g->weapon_index;
    deploy.vm = g->viewmodel_handle == UINT32_MAX ? 0 : (int)(g->viewmodel_handle & 0xfff);
    if (changed) deploy.max_gap = dt*1000.f;
}

static unsigned action_sample(const char *path)
{
    if (deploy_sample(path)) return FL_DEPLOY;
    static const char *const names[][2] = {
        {"AK47.ClipOut", "weapons/rifle_ak47/gunother/rifle_clip_out_1.wav"},
        {"AK47.ClipIn", "weapons/rifle_ak47/gunother/rifle_clip_in_1.wav"},
        {"AK47.ClipLocked", "weapons/rifle_ak47/gunother/rifle_clip_locked_1.wav"},
        {"KanouFlatline.ReloadCharge", "weapons/apex_flatline_toptier_kanou/reload_charge.wav"},
        {"AK47.SlideBack", "weapons/rifle_ak47/gunother/rifle_slideback.wav"},
        {"AK47.SlideForward", "weapons/rifle_ak47/gunother/rifle_slideforward.wav"}
    };
    if (_strnicmp(path,"weapons/",8) && _strnicmp(path,"AK47.",5) && _strnicmp(path,"KanouFlatline.",14)) return 0;
    for (unsigned i=0; i<sizeof(names)/sizeof(names[0]); ++i)
        if (!_stricmp(path,names[i][0]) || !_stricmp(path,names[i][1])) return FL_OUT+i;
    return 0;
}

static bool route_action(void *self, void *filter, int ent, unsigned id, float volume)
{
    if (self != plugin.sound || !deploy.held || deploy.player <= 0 ||
        (ent != -1 && (ent <= 0 || (ent != deploy.player && ent != deploy.weapon && ent != deploy.vm))) ||
        !filter_targets_local(filter, deploy.player)) return false;
    const ULONGLONG now = GetTickCount64();
    if (id < FL_DEPLOY || id > FL_FORWARD) return false;
    if (id != FL_DEPLOY) {
        ULONGLONG *last = &deploy.part_ms[id-FL_OUT];
        if (*last && now-*last < 100) { ++routes[1].duplicate; fx_dirty=true; return true; }
        *last = now;
        return route_fx(id,volume);
    }
    // Anchor at the first play; duplicate events must not extend the window.
    if (deploy.heard && now - deploy.first_ms < 1100) {
        if (!deploy.repeats) deploy.second_ms = (unsigned)(now - deploy.first_ms);
        ++deploy.repeats;
        ++routes[0].duplicate; fx_dirty=true;
        return true;
    }
    if (!deploy.heard) deploy.first_ms = now;
    deploy.heard = true;
    return route_fx(id,volume);
}

static bool route_r99_action(void *self, bool local, const GameContext *game, int ent, unsigned id, float gain)
{
    if (self != plugin.sound || plugin.map_transitioning ||
        id < FL_DEPLOY || id > FL_FORWARD || id == FL_CHARGE) return false;
    const GameContext g = *game;
    if (!local || !g.holding_r99 || g.dead || g.incap || g.local_index <= 0 ||
        (ent != -1 && (ent <= 0 || (ent != g.local_index && ent != g.weapon_index &&
         ent != (int)(g.viewmodel_handle & 0xfff))))) return false;
    sync_deploy(&g,true,0.f);
    if ((id == FL_LOCK || id == FL_BACK || id == FL_FORWARD) &&
        ((active_r99 && plugin.ads_weapon == g.active_weapon && plugin.reload_is_tactical) ||
         g.vm_seq == R99_SEQ_RELOAD_TAC || g.vm_seq == R99_SEQ_RELOAD_TAC_LAYER ||
         vm_overlay_has_active_seq(g.viewmodel,R99_SEQ_RELOAD_TAC,R99_SEQ_RELOAD_TAC_LAYER))) return true;
    ULONGLONG *last = id == FL_DEPLOY ? &deploy.first_ms : &deploy.part_ms[id-FL_OUT];
    const ULONGLONG now = GetTickCount64();
    if (*last && now-*last < (id == FL_DEPLOY ? 1100u : 100u)) return true;
    if (!r99_audio_is_ready()) return false;
    // EmitSound can precede OverrideView. Retire the old owner BEFORE
    // queueing this action; select_weapon/sync_audio must not stop it again.
    if (audio_rt.weapon != g.active_weapon || !audio_rt.local_r99) {
        deactivate_gunfire_audio();
        audio_rt.weapon = g.active_weapon;
        audio_rt.local_r99 = true;
        audio_rt.stopped = false;
    }
    if (!r99_audio_fx(id,gain)) return false;
    *last = now;
    if (id == FL_DEPLOY) deploy.heard = true;
    return true;
}

// A switch can precede the next frame tick. Never suppress a native sample
// on the strength of the previous owner's draw heartbeat or dedup window.
static bool live_audio_owner(bool r99, const void *owner)
{
    if (!owner || plugin.map_transitioning) return false;
    const GameContext g = game_context();
    return !g.dead && !g.incap && g.active_weapon == owner &&
           (r99 ? g.holding_r99 : g.holding_ak47);
}

static void dispatch_sample(bool (*owns)(bool,const void *), void *self, void *filter, int ent, int channel,
    const char *sample, float volume, int level, int flags, int pitch, const void *origin,
    const void *direction, void *origins, int update, float time, int speaker)
{
    typedef void (SDK_THISCALL *Emit)(void *, void *, int, int, const char *, float, int,
        int, int, const void *, const void *, void *, int, float, int);
    Emit original = (Emit)atomic_load_explicit(&audio_rt.sound_emit_original, memory_order_acquire);
    char path[96];
    const bool valid = normalize_sample(sample, path, sizeof(path));
    const unsigned r99_id = valid ? r99_action_sample(path) : 0;
    if (r99_id) {
        lock_plugin();
        const bool play = !(flags & (1 | 2 | 4 | 32)) && isfinite(volume) && volume > 0;
        const GameContext g = game_context();
        const bool local = filter_targets_local(filter,g.local_index);
        const bool handled = play && route_r99_action(self,local,&g,ent,r99_id,volume);
        static unsigned seen;
        const unsigned bit = 1u << (r99_id-FL_DEPLOY + (handled ? 0 : 8));
        if (g.holding_r99 && (!(seen & bit) || verbose_log)) {
            seen |= bit;
            log_line("R99Audio sample=%s ent=%d flags=%d vol=%.3f local=%d seq=%d tac=%d handled=%d",
                     sample,ent,flags,volume,local,g.vm_seq,plugin.reload_is_tactical,handled);
        }
        unlock_plugin();
        if (handled) return;
    }
    unsigned action = valid ? action_sample(path) : 0;
    if (action && !(flags & (1 | 2 | 4 | 32)) && isfinite(volume) && volume > 0) {
        lock_plugin();
        const bool handled = !active_r99 && owns(false,deploy.held) && route_action(self, filter, ent, action, volume);
        unlock_plugin();
        if (handled) return;
    } else if (valid && inspect_sample(path)) {
        if (flags & 4) {
            lock_plugin();
            if (audio_rt.local_active_ak47 && owns(false,audio_rt.weapon)) stop_inspect_if_playing();
            unlock_plugin();
        } else if (!(flags & (1 | 2 | 4 | 32)) && isfinite(volume) && volume > 0) {
            lock_plugin();
            bool handled = audio_rt.local_active_ak47 && owns(false,audio_rt.weapon) && replace_inspect(self, filter, ent, volume);
            unlock_plugin();
            if (handled) return;
        }
    } else if (valid && r99_gun_sample(path)) {
        if ((flags & (1 | 2 | 4 | 32)) != 0 || !isfinite(volume) || volume <= 0.0f) {
            atomic_store(&audio_rt.last_control, GetTickCount());
            atomic_fetch_add(&audio_rt.ctrl_filtered, 1);
        } else {
            lock_plugin();
            bool handled = audio_rt.local_r99 && owns(true,audio_rt.weapon) && replace_r99_shot(self, filter, ent, time);
            unlock_plugin();
            if (handled) return;
        }
    } else if (valid && gun_sample(path)) {
        if ((flags & (1 | 2 | 4 | 32)) != 0 || !isfinite(volume) || volume <= 0.0f) {
            atomic_store(&audio_rt.last_control, GetTickCount());
            atomic_fetch_add(&audio_rt.ctrl_filtered, 1);
        } else {
            lock_plugin();
            bool handled = audio_rt.local_active_ak47 && owns(false,audio_rt.weapon) && replace_shot(self, filter, ent, time);
            unlock_plugin();
            if (handled) return;
        }
    }
    original(self, filter, ent, channel, sample, volume, level, flags, pitch,
             origin, direction, origins, update, time, speaker);
}

static void SDK_THISCALL hook_EmitSound(void *self, void *filter, int ent, int channel,
    const char *sample, float volume, int level, int flags, int pitch, const void *origin,
    const void *direction, void *origins, int update, float time, int speaker)
{
    dispatch_sample(live_audio_owner,self,filter,ent,channel,sample,volume,level,flags,pitch,
                    origin,direction,origins,update,time,speaker);
}

/* Only the frame callback writes logs. Routing totals are per burst;
   worker peaks and failure counters are cumulative across reconnects. */
static void report_audio(ULONGLONG now, float vol, float gain)
{
    bool ready = flatline_audio_is_ready() || r99_audio_is_ready();
    bool init = audio_rt.started && !audio_rt.init_logged &&
                (ready || now - audio_rt.started_ms >= 1500);
    unsigned ctrl = atomic_load(&audio_rt.ctrl_filtered);
    bool burst = (audio_rt.plays || ctrl) && now - audio_rt.last_capture >= 600 &&
                 (!ctrl || GetTickCount() - atomic_load(&audio_rt.last_control) >= 600);
    if(fx_dirty && now>=fx_report_at) {
        for(unsigned i=0;i<3;i++) {
            const FxRoutes *r=&routes[i];
            if(r->missed || (verbose_log && (r->queued || r->native || r->duplicate)))
                log_line("KanouayaAudio fx=%s queued=%u native=%u duplicate=%u missed=%u",
                    i==0?"deploy":i==1?"reload":"optic",r->queued,r->native,r->duplicate,r->missed);
        }
        memset(routes,0,sizeof(routes));
        fx_dirty=false;
        fx_report_at=now+5000;
    }
    const uint32_t generation = flatline_audio_generation();
    const bool reopened = audio_rt.started && ready && generation != audio_rt.logged_audio_generation;
    if (!init && !burst && !reopened) return;
    FlAudioDiag d;
    flatline_audio_get_diag(&d);
    int preset = ads_config_gunfire_preset_get();
    if (init || reopened) {
        audio_rt.logged_audio_generation = generation;
        log_line("KanouayaAudio output generation=%u reconnects=%u ready=%d mix_hz=%u r99_pack=%d",
                 generation, d.reconnects, ready, d.mix_rate, d.r99_pack_loaded);
    }
    if (init) {
        log_line("KanouayaAudio init pack=%d ready=%d hr=0x%08X buf=%u mix_hz=%u sess_vol=%.3f cvar_vol=%.3f(ok=%d) preset=%d gain=%.3f",
                 d.pack_loaded, ready, (unsigned)d.init_hr, d.buffer_frames, d.mix_rate,
                 d.session_vol, vol, audio_rt.volume_ok, preset, gain);
        audio_rt.init_logged = true;
    }
    if (burst) {
        atomic_fetch_sub(&audio_rt.ctrl_filtered, ctrl);
        if(verbose_log) {
            log_line("KanouayaAudio burst hook=%u ctrl=%u filt=%u indep=%u dedup=%u vpk=%u(mask=0x%X) max_q=%u max_cb=%u drop=%u timeout=%u recon=%u vol=%.3f gain=%.3f preset=%d",
                     audio_rt.plays + ctrl, ctrl, audio_rt.filter_skipped, audio_rt.indep, audio_rt.dedup_swallowed,
                     audio_rt.vpk, audio_rt.fallback_mask, d.max_queue_depth, d.max_shots_per_cb,
                     d.dropped_backlog_shots, d.timeout_resets, d.reconnects, vol, gain, preset);
            char dt[48 * 6] = {0}; /* 48 five-digit values, 47 commas and NUL. */
            size_t used = 0;
            for (unsigned i = 0; i < audio_rt.dt_count; ++i)
                used += snprintf(dt + used, sizeof(dt) - used, "%s%u", i ? "," : "", (unsigned)audio_rt.dt_ms[i]);
            log_line("KanouayaAudio timing cb_max=%u underrun=%u nz_st=%u(max=%.3f) n=%u dt=[%s] late=%u max_wait=%u st_dt=%u..%u",
                     d.max_cb_ms, d.underruns, audio_rt.nz_soundtime, audio_rt.max_soundtime, audio_rt.dt_count, dt,
                     d.sched_late, d.max_wait_ms, (unsigned)audio_rt.st_dt_min, (unsigned)audio_rt.st_dt_max);
        }
        audio_rt.last_st = 0;
        audio_rt.st_dt_min = audio_rt.st_dt_max = 0;
        audio_rt.have_st_dt = false;
        audio_rt.dt_count = audio_rt.nz_soundtime = 0;
        audio_rt.max_soundtime = 0;
        audio_rt.last_shot_qpc = 0;
        audio_rt.plays = audio_rt.filter_skipped = audio_rt.indep = audio_rt.dedup_swallowed = 0;
        audio_rt.vpk = audio_rt.fallback_mask = 0;
    }
}

static void sync_audio(const GameContext *g, bool active, bool reload, bool focused, bool blocked)
{
    ULONGLONG now = GetTickCount64();
    if (plugin.cvar && (!audio_rt.volume || (!audio_rt.mute && audio_rt.mute_attempts < 3)) && now >= audio_rt.retry) {
        typedef void *(SDK_THISCALL *Find)(void *, const char *);
        Find find = METHOD(Find, plugin.cvar, CVAR_FindVar);
        if (find) {
            if (!audio_rt.volume) audio_rt.volume = find(plugin.cvar, "volume");
            if (!audio_rt.mute && audio_rt.mute_attempts < 3) {
                ++audio_rt.mute_attempts;
                audio_rt.mute = find(plugin.cvar, "snd_mute_losefocus");
            }
        }
        audio_rt.retry = now + 1000;
    }
    float vol = 1;
    int mute = 1;
    audio_rt.volume_ok = read_cvar_value(audio_rt.volume, CONVAR_FLOAT_OFFSET, &vol);
    read_cvar_int(audio_rt.mute, &mute);
    bool silent = !focused && mute;
    if (!isfinite(vol) || vol < 0) vol = 0;
    if (vol > 2) vol = 2;
    float gain = silent ? 0 : vol * 1.65f * (ads_config_gunfire_vol_pct_get() / 100.0f);
    flatline_audio_set_master_gain(gain);
    flatline_audio_set_inspect_gain(silent ? 0.0f : vol);
    flatline_audio_set_evo_gain(silent ? 0.0f : vol * (ads_config_evo_vol_pct_get() / 100.0f));
    sync_evo_disabled(g->dead || g->incap);
    report_audio(now, vol, gain);
    if (!active || blocked || silent || (!g->holding_r99 && !ads_config_indep_gunfire_get()) || g->local_index <= 0) {
        deactivate_gunfire_audio();
        return;
    }
    if (audio_rt.weapon != g->active_weapon) deactivate_gunfire_audio();
    audio_rt.weapon = g->active_weapon;
    audio_rt.stopped = false;
    audio_rt.local_player_index = g->local_index;
    audio_rt.local_weapon_entindex = g->weapon_index;
    audio_rt.local_viewmodel_entindex = (int)(g->viewmodel_handle & 0xfff);
    audio_rt.local_active_ak47 = !g->holding_r99;
    audio_rt.local_r99 = g->holding_r99;
    audio_rt.shoulder_active_ms = plugin.shoulder ? now : 0;
    if (g->holding_r99) {
        const bool lmb_down = focused && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
        if (audio_rt.r99_lmb_was_down && !lmb_down) {
            audio_rt.last_shot = 0;
            r99_audio_trigger_up();
        }
        audio_rt.r99_lmb_was_down = lmb_down;
        if (g->weapon_clip > 0) {
            audio_rt.r99_empty_sent = false;
        } else if (g->weapon_clip == 0 && audio_rt.last_clip > 0 && audio_rt.last_clip <= 3 &&
                   !audio_rt.r99_empty_sent &&
                   audio_rt.last_indep_ms && now - audio_rt.last_indep_ms < 350u) {
            /* Always trigger empty-mag clink even if L4D2 auto-reload starts on the same frame.
               Guarded by last_clip<=3 so mid-mag tactical reload (which zeros m_iClip1) never misfires. */
            audio_rt.r99_empty_sent = true;
            r99_audio_empty_stop(ads_config_low_ammo_cue_get());
            audio_rt.hints = reload ? 1u : 0u;
        }
        if (!(audio_rt.last_shot && now - audio_rt.last_shot < 50u && g->weapon_clip > audio_rt.last_clip))
            audio_rt.last_clip = g->weapon_clip;
        unsigned hints = reload ? 1u : 0u;
        if (hints & ~audio_rt.hints) flatline_audio_notify_stop_hint();
        audio_rt.hints = hints;
        return;
    }
    if (!(audio_rt.last_shot && now - audio_rt.last_shot < 110u && g->weapon_clip > audio_rt.last_clip))
        audio_rt.last_clip = g->weapon_clip;
    unsigned hints = (reload ? 1u : 0u) | (g->weapon_clip == 0 ? 2u : 0u);
    if (hints & ~audio_rt.hints) flatline_audio_notify_stop_hint();
    audio_rt.hints = hints;
}

static bool inspect_slot(int seq)
{
    return (!active_r99 && seq == VM_SEQ_FIDGET) || seq == VM_SEQ_ITEM_LOOP || seq == VM_SEQ_ITEM_LOOP_LAYER;
}

// Locate the retail lookat controller via its module-owned sway ConVar, not
// GetModuleHandle("left4neko.dll"): two different images share that name.
static unsigned char *lookat_controller(void)
{
    MEMORY_BASIC_INFORMATION info;
    void *sway = plugin.sway_cvars[0].cvar;
    if (!sway || !VirtualQuery(sway, &info, sizeof(info)) || info.Type != MEM_IMAGE) return NULL;
    unsigned char *image = info.AllocationBase;
    if ((uintptr_t)sway - (uintptr_t)image != 0x20FDF0) return NULL;
    unsigned char *state = image + 0x1E8528;
    static const unsigned char init[] = {0x89,0x41,0x0c,0xc7,0x41,0x1c,0,0,0,0,0xc7,0x41,0x10,0,0,0,0};
    if (!memory_access(image + 0xC70D8, 6, false) ||
        memcmp(image + 0xC70D8, "\x3b\x05", 2) ||
        memcmp(image + 0xC70DA, &state, sizeof(state)) ||
        !memory_access(image + 0xC75FD, sizeof(init), false) ||
        memcmp(image + 0xC75FD, init, sizeof(init)) ||
        !memory_access(state, 0x19, true)) return NULL;
    return state;
}

// Mirror L4N C7870(false) for the local weapon only. Never call a private
// function or follow its weapon handle after the engine has changed owners.
static void cancel_lookat(const GameContext *game, unsigned char *state)
{
    const int none = -1;
    if (state && game->active_weapon) {
        void *weapon;
        int seq;
        memcpy(&weapon, state, sizeof(weapon));
        memcpy(&seq, state + 4, sizeof(seq));
        if (weapon == game->active_weapon && inspect_slot(seq)) {
            state[0x18] = 0;
            memset(state, 0, sizeof(weapon));
            memcpy(state + 4, &none, sizeof(none));
        }
    }
    void *layers, *owner;
    int count, seq;
    if (!vm_anim_layers(game->viewmodel, &layers, &count, true)) return;
    unsigned char *first = layers;
    memcpy(&owner, first + ANIM_LAYER_OWNER_OFFSET, sizeof(owner));
    memcpy(&seq, first + ANIM_LAYER_SEQUENCE_OFFSET, sizeof(seq));
    if ((owner && owner != game->viewmodel) || !inspect_slot(seq)) return;
    // Do not erase a shove that already replaced the inspection.
    memcpy(first + ANIM_LAYER_SEQUENCE_OFFSET, &none, sizeof(none));
    const float no_loop = -1.f;
    write_netvar(game->viewmodel, 0x980, &no_loop, sizeof(no_loop));
}

static void tick_weapon_motion(AdsLocoState *motion, AdsLocoInput input, bool inspecting)
{
    // Blocking alone eases out an existing sprint/slide and retains lateral sway.
    if (inspecting) ads_loco_reset(motion);
    else ads_loco_tick(motion, input);
}

static bool inspect_restart(InspectTrack prev, InspectTrack cur)
{
    // Ignore small prediction corrections and mid-animation loop points.
    if (!cur.seq || prev.seq != cur.seq) return false;
    // L4N writes layer start time and zero cycle together (RVA 0xC7600).
    // After a shove even two zero-cycle samples can be distinct launches.
    return (cur.cycle <= .10f && prev.cycle > cur.cycle + .01f) ||
           (!audio_rt.inspect_anim_active && isfinite(cur.start) && cur.start > prev.start);
}

static bool vm_cycle(const void *vm, float *cycle)
{
    // DT_BaseAnimating::m_flCycle, client RVA 0x2B5B0.
    const int offset = plugin.net.cycle > 0 ? plugin.net.cycle : 0x65C;
    return read_netvar(vm, offset, cycle, sizeof(*cycle)) && isfinite(*cycle);
}

// Only normalize the frame-local copy, never write a predicted base sequence.
static bool melee_sequence(int seq)
{
    return seq == (active_r99 ? R99_SEQ_MELEE : VM_SEQ_MELEE) ||
           seq == (active_r99 ? R99_SEQ_MELEE_LAYER : VM_SEQ_MELEE_LAYER);
}

// A completed shove must not cancel every later lookat on overlay zero.
static int motion_sequence(const GameContext *game)
{
    int seq = game->vm_seq;
    float cycle;
    if ((inspect_slot(seq) || melee_sequence(seq)) &&
        vm_cycle(game->viewmodel, &cycle) && cycle >= .999f) return active_r99 ? R99_SEQ_IDLE : VM_SEQ_IDLE;
    return seq;
}

static bool tick_inspect(const GameContext *game, bool active, bool clip_shot, bool punch_shot,
                         bool in_reload_state, ULONGLONG now)
{
    const bool shove = active && (game->shove_pressed || game->vm_overlay_melee ||
        melee_sequence(game->vm_seq));
    InspectTrack base = {0}, layer = {0};
    if (active && inspect_slot(game->vm_seq)) {
        float cycle = 0;
        if ((!game->viewmodel || vm_cycle(game->viewmodel, &cycle)) && cycle < .999f)
            base = (InspectTrack){.seq = game->vm_seq, .cycle = cycle};
    }
    if (active && game->viewmodel &&
        !vm_overlay_track(game->viewmodel, VM_SEQ_ITEM_LOOP, VM_SEQ_ITEM_LOOP_LAYER, &layer))
        if (!active_r99) vm_overlay_track(game->viewmodel, VM_SEQ_FIDGET, VM_SEQ_FIDGET, &layer);

    // Snapshot before cancellation: a prediction replay of this exact layer
    // must not look like a new launch, even if there was no idle sample.
    if (shove) {
        stop_inspect_if_playing();
        cancel_lookat(game, lookat_controller());
    }

    const bool restart = inspect_restart(audio_rt.inspect_base, base) ||
                         inspect_restart(audio_rt.inspect_layer, layer);
    const bool fresh = (base.seq && base.seq != audio_rt.inspect_base.seq) ||
                       (layer.seq && layer.seq != audio_rt.inspect_layer.seq);
    audio_rt.inspect_base = base;
    audio_rt.inspect_layer = layer;
    // A missing overlay sample or a loop wrap is not a second key press.
    // The 316-frame animation ends ~37 ms before the WAV.
    if (audio_rt.local_r99 && audio_rt.inspect_playing && (base.seq || layer.seq))
        audio_rt.inspect_seen_ms = now;
    const bool grace = audio_rt.local_r99 && audio_rt.inspect_playing &&
                       now - audio_rt.inspect_seen_ms <= 120;
    const bool entered = restart || (fresh && !audio_rt.inspect_anim_active);
    const bool in_inspect_anim = (base.seq || layer.seq) && (entered || audio_rt.inspect_anim_active || audio_rt.inspect_playing);
    const ULONGLONG inspect_age = now >= audio_rt.inspect_started_ms ? now - audio_rt.inspect_started_ms : 0;
    // Motion belongs to the viewmodel, even with independent audio disabled.
    const bool inspecting = !shove && (base.seq || layer.seq);
    if (shove || !active || game->active_weapon != audio_rt.weapon || clip_shot || punch_shot ||
        in_reload_state || plugin.hipfire_suppress_jolt || plugin.ads.aiming || plugin.ads.eased > 0.01f ||
        (audio_rt.inspect_playing && !restart && ((!in_inspect_anim && !grace && inspect_age >= 150) || inspect_age >= 11500))) {
        audio_rt.inspect_anim_active = false;
        stop_inspect_if_playing();
        return inspecting;
    }
    audio_rt.inspect_anim_active = in_inspect_anim;
    if (!audio_rt.local_r99 && restart && audio_rt.inspect_playing && inspect_age >= 200) stop_inspect_if_playing();
    // The first draw after a menu/weapon transition may follow this tick.
    // Keep just this entry eligible, never re-arm on a held sequence or after STOP.
    if (!in_inspect_anim || (!audio_rt.local_active_ak47 && !audio_rt.local_r99) || audio_rt.inspect_playing ||
        (!audio_rt.local_r99 && !ads_config_indep_gunfire_get())) {
        audio_rt.inspect_pending_until = 0;
        return inspecting;
    }
    if (entered) audio_rt.inspect_pending_until = now + 250;
    if (!audio_rt.inspect_pending_until) return inspecting;
    if (now > audio_rt.inspect_pending_until) {
        audio_rt.inspect_pending_until = 0;
        log_line("KanouayaAudio inspect expired seq=%d skin=%d drawn=%d ready=%d",
                 game->vm_seq, plugin.config.skin_variant, audio_rt.last_drawn_ms != 0, (audio_rt.local_r99 ? r99_audio_is_ready() : flatline_audio_is_ready()));
        return inspecting;
    }
    if (audio_rt.local_r99 ? (!plugin.shoulder && r99_audio_is_ready()) :
        (audio_rt.last_drawn_ms && now - audio_rt.last_drawn_ms <= 250 && flatline_audio_is_ready()))
        start_inspect(1.f, now, entered ? "animation" : "animation-resume");
    return inspecting;
}

static void select_weapon(bool r99)
{
    ads_select_r99(r99);
    if (active_r99 == r99) return;
    active_r99 = r99;
    if (!r99 || !audio_rt.local_r99) deactivate_gunfire_audio();
    flatline_audio_set_preset((FlAudioPreset)ads_config_gunfire_preset_get());
    discard_vfx(false);
    reset_recoil_tracking();
    ads_reset(&plugin.ads,slot_config(r99));
    ads_loco_reset(&loco_rt.state);
    loco_rt.has_prev_cam = loco_rt.has_prev_view_z = false;
}

static void report_r99_world(void)
{
    if(!rw_next || rw_reports>=48 || GetTickCount64()<rw_next) return;
    rw_next=GetTickCount64()+250;
    unsigned path=atomic_load_explicit(&rw_path,memory_order_relaxed);
    const PBRD3D9Stats st=pbr_d3d9_get_r99_stats();
    const unsigned draws=st.world_draws-rw_start_draw;
    unsigned selection=r99_evo_rt.fx.skin | (r99_evo_rt.evo.stage<<4) | ((unsigned)r99_config.optic<<8);
    unsigned result=(draws!=0) | (st.world_skin<<1) | ((st.world_models!=0)<<3) |
                    ((st.world_sprites!=0)<<4) | (st.world_ready<<5) | ((st.world_result<0)<<6);
    if(path==rw_last_path && selection==rw_last_selection && result==rw_last_draw) return;
    rw_last_path=path; rw_last_selection=selection; rw_last_draw=result; ++rw_reports;
    log_line("R99World path=%05X flags=%08X array=%08X stride=%u ready=%u requested=%u stage=%u optic=%u draws=%u skin=%u models=%u sprites=%u hr=%08lX",
        path,atomic_load_explicit(&rw_flags,memory_order_relaxed),
        atomic_load(&rw_array_flags),atomic_load(&rw_stride),st.world_ready,
        r99_evo_rt.fx.skin,r99_evo_rt.evo.stage,(unsigned)r99_config.optic,draws,
        st.world_skin,st.world_models,st.world_sprites,(unsigned long)st.world_result);
}

static void tick_frame(void *view_setup)
{
    // A matching view matrix alone cannot distinguish two stationary frames.
    plugin.ads_bone_corr.valid = false;
    ++plugin.ads_bone_epoch;
    const float dt = frame_dt();
    if (!plugin.netvars_resolved)
        plugin.netvars_resolved = resolve_netvars();
    GameContext game = game_context();
    select_weapon(game.holding_r99);
    AdsConfig *cfg = slot_config(active_r99);
    const bool supported = game.holding_ak47 || game.holding_r99;
    if (plugin.map_transitioning && in_game() && game.player && !game.dead && game.viewmodel && game.active_weapon) {
        plugin.map_transitioning = false;
        log_line("map_transitioning cleared on active gameplay frame");
    }
    if (supported && game.player)
        install_effect_hook(plugin.punch_hooks, vtable_of(game.player), PLAYER_GetPunchAngle,
                            (VtableEntry)hook_player_get_punch_angle, "GetPunchAngle");
    report_r99_world();
    const unsigned diag=atomic_load_explicit(&world_diag,memory_order_relaxed);
    if((diag&7) && (diag&7)!=((diag>>3)&7)) {
        log_line("WorldPBR candidate=%u bones=%u submitted=%u stage=%u skin=%d",
                 diag&1,(diag>>1)&1,(diag>>2)&1,plugin.evo.stage,cfg->skin_variant);
        atomic_fetch_or_explicit(&world_diag,(diag&7)<<3,memory_order_relaxed);
    }
    // OverrideView has already applied the native shoulder transform. No VM
    // camera corrections or latent first-person recoil may cross this boundary.
    int mode = 0;
    const bool shoulder = read_cvar_int(plugin.shoulder_cvar, &mode) && mode != 0;
    if (shoulder != plugin.shoulder) {
        plugin.shoulder = shoulder;
        ads_reset(&plugin.ads, cfg);
        reset_raw_punch_tracking();
        plugin.last_recoil_ms = 0;
        loco_rt.muzzle_active = false;
        shell_eject_pool = (ShellEjectPool){0};
    r99_muzzle_pool = (R99MuzzlePool){0};
        vfx_d3d9_discard_viewmodel();
        log_line("Flatline shoulder=%d camera=%s", shoulder, shoulder ? "native" : "viewmodel");
    }
    const bool viewmodel_hooked = !shoulder && supported && hook_viewmodel(game.viewmodel);
    const bool active = supported && !game.dead && !game.incap && !plugin.map_transitioning;
    if ((plugin.active_ak47_vm || plugin.reload_active) &&
        (!active || plugin.ads_weapon != game.active_weapon ||
         (plugin.active_ak47_vm && (plugin.active_ak47_vm != game.viewmodel ||
                                   plugin.active_model != game.model ||
                                   plugin.active_vm_handle != game.viewmodel_handle))))
        discard_vfx(false);
    if (active) game.vm_seq = motion_sequence(&game);
    const bool in_reload_state = active && (game.in_reload ||
        game.vm_seq == VM_SEQ_RELOAD || game.vm_seq == VM_SEQ_RELOAD_LAYER ||
        game.vm_seq == (active_r99 ? R99_SEQ_RELOAD_TAC : VM_SEQ_RELOAD_TAC) ||
        game.vm_seq == (active_r99 ? R99_SEQ_RELOAD_TAC_LAYER : VM_SEQ_RELOAD_TAC_LAYER) || game.vm_overlay_reload);
    plugin.hipfire_suppress_jolt = in_reload_state || game.vm_overlay_melee ||
                                  melee_sequence(game.vm_seq);
    if (in_reload_state && !plugin.reload_active) {
        // Retail prediction has normally already emptied m_iClip1 by OverrideView.
        int pre_reload_clip = 0;
        if (game.weapon_clip > 0) {
            pre_reload_clip = game.weapon_clip;
        } else if (game.active_weapon == plugin.recoil_weapon && plugin.last_weapon_clip >= 0) {
            pre_reload_clip = plugin.last_weapon_clip - plugin.shots_since_tick;
            if (pre_reload_clip < 0)
                pre_reload_clip = 0;
        }
        plugin.reload_active = true;
        plugin.reload_is_tactical = cfg->tactical_reload && pre_reload_clip > 0;
        plugin.reload_tactical_logged = false;
        TRACE_LOG("reload start clip=%d pre_clip=%d shots=%d tactical_opt=%d mode=%s",
                 game.weapon_clip, pre_reload_clip, plugin.shots_since_tick, cfg->tactical_reload,
                 plugin.reload_is_tactical ? "tactical" : "empty");
    } else if (!in_reload_state) {
        plugin.reload_active = false;
        plugin.reload_is_tactical = false;
        plugin.reload_tactical_logged = false;
    }
    plugin.active_ak47_vm = active && viewmodel_hooked ? game.viewmodel : NULL;
    plugin.active_arms_vm = plugin.active_ak47_vm ? game.arms_vm : NULL;
    plugin.active_arms_source = plugin.active_arms_vm ? game.arms_source : NULL;
    plugin.ads_player = active ? game.player : NULL;
    plugin.ads_weapon = active ? game.active_weapon : NULL;
    if (!active_r99) track_pbr_ammo(plugin.ads_weapon, game.weapon_clip);
    plugin.active_model = plugin.active_ak47_vm ? game.model : NULL;
    plugin.active_vm_handle = game.viewmodel_handle;
    plugin.active_weapon_handle = game.weapon_handle;
    plugin.active_model_index = game.model_index;
    if (!active_r99 && plugin.evo_core_model != plugin.active_model)
        cached_evo_core_attachment();
    // These are only rejection hints. A candidate is revalidated under lock.
    atomic_store_explicit(&plugin.fast_vm_renderable, entity_renderable(plugin.active_ak47_vm), memory_order_relaxed);
    atomic_store_explicit(&plugin.fast_arms_renderable, entity_renderable(plugin.active_arms_vm), memory_order_relaxed);
    const bool focused = game_foreground();
    const bool blocked = game_ui_blocked();
    // The post-menu input debounce is not proof that the game is still paused.
    // Keep ADS/optic keys blocked without tearing down current audio and visibility.
    const bool ui_blocked = !focused || blocked || GetTickCount64() < plugin.hud_block_until;
    sync_deploy(&game, active, dt);
    sync_audio(&game, active, in_reload_state, focused, blocked);
    bool player_on_ground = true, player_flag_ducking = false;
    int player_flags = 0;
    if (game.player && read_netvar(game.player, loco_rt.net_flags, &player_flags, sizeof(player_flags))) {
        player_on_ground = (player_flags & 1) != 0;
        player_flag_ducking = (player_flags & 2) != 0;
    }
    const AdsInput input = {
        .dt = dt,
        .ads_key_down = focused && (GetAsyncKeyState(cfg->ads_vk) & 0x8000) != 0,
        .optic_key_down = focused && (GetAsyncKeyState(cfg->optic_vk) & 0x8000) != 0,
        .holding_ak47 = plugin.active_ak47_vm != NULL,
        .in_reload = in_reload_state,
        .vm_seq = (game.vm_overlay_melee && !melee_sequence(game.vm_seq)) ?
                  (active_r99 ? R99_SEQ_MELEE_LAYER : VM_SEQ_MELEE_LAYER) : game.vm_seq,
        .incap = game.incap,
        .dead = game.dead,
        .ui_blocked = ui_blocked,
        .shove_key_down = focused && !ui_blocked && (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0,
        .airborne = !player_on_ground
    };
    if (!active) {
        defer_pending();
        r99_defer_pending();
    } else if (active_r99) {
        defer_pending();
        if (r99_evo_rt.deferred_trigger != EVO_TRIGGER_NONE) {
            const EvoTrigger trigger = r99_evo_rt.deferred_trigger;
            r99_evo_rt.deferred_trigger = EVO_TRIGGER_NONE;
            if (trigger == EVO_TRIGGER_LEVELUP && r99_evo_rt.evo.stage >= 1)
                r99_panel_on_stage(&r99_evo_rt.panels, r99_evo_rt.evo.stage - 1, r99_evo_rt.evo.stage);
            r99_queue_stage_fx(game, trigger);
        }
    } else {
        r99_defer_pending();
        if (evo_rt.evo_deferred_trigger != EVO_TRIGGER_NONE) {
            const EvoTrigger trigger = evo_rt.evo_deferred_trigger;
            evo_rt.evo_deferred_trigger = EVO_TRIGGER_NONE;
            queue_stage_fx(game, trigger);
        }
    }
    evo_tick(&plugin.evo, dt);
    evo_tick(&r99_evo_rt.evo, dt);
    game.shove_pressed = input.shove_key_down && !plugin.ads.prev_shove_key;
    const AdsEvents edges = ads_tick(&plugin.ads, cfg, input);
    const bool clip_shot = active && !in_reload_state && recoil_clip_edge(game.active_weapon, game.weapon_clip);
    if (game.player && !plugin.map_transitioning) {
        EvoWaiting *wq = active_r99 ? &r99_evo_rt.waiting_si : &waiting_si;
        if (wq->count && (supported || mounted_view(active_r99))) {
            EvoUnverified ready;
            uint64_t now = GetTickCount64();
            while (evo_due_special(wq, now, &ready)) {
                const EvoVictim victim = ready.victim;
                EvoState *te = active_r99 ? &r99_evo_rt.evo : &plugin.evo;
                const uint64_t before = te->score;
                EvoDecision decision;
                const EvoTrigger resolved = credit_evo_for(active_r99, game, EVO_KILL_SPECIAL, victim,
                                                           EVO_SOURCE_PLAYER_DEATH, &decision, false, ready.feedback_sent);
                if (diag_allow(true))
                    log_line("EvoDiag event=si_resolved local=1 result=%s entity=%d before=%" PRIu64
                             " after=%" PRIu64 " action=%s%s",
                             decision == EVO_DUPLICATE ? "duplicate" : "credited", victim.entity_id,
                             before, te->score, trigger_name(resolved), active_r99 ? " r99=1" : "");
                const uint64_t credit=GetTickCount64();
                log_line("LYT timing identity_ms=%" PRIu64 " credit_ms=%" PRIu64 " elapsed_ms=%" PRIu64,
                         ready.at,credit,credit-ready.at);
            }
        }
    }
    lyt_tick(game, active, clip_shot);
    const float raw_pitch = game.punch_angle[0];
    const bool punch_shot = active && !plugin.hipfire_suppress_jolt && game.has_punch &&
        recoil_pitch_edge(raw_pitch, !player_on_ground || plugin.ads.airborne_recoil_timer > 0.0f);
    const bool inspecting = tick_inspect(&game, active, clip_shot, punch_shot, in_reload_state, GetTickCount64());
    plugin.r99_rapid_animation = active_r99 && (in_reload_state || inspecting || game.vm_overlay_melee || melee_sequence(game.vm_seq));
    if (game.holding_ak47 && game.local_index > 0) {
        prepare_sounds();
        prepare_flatline_materials();
    }
    if (active_r99 && game.local_index > 0) {
        const PBRD3D9Stats rstats = pbr_d3d9_get_r99_stats();
        const bool hide_v_lens = use_d3d9_vfx() && plugin.d3d9_was_active &&
                                 rstats.ready && !rstats.failed && r99_config.optic == 1;
        sync_r99_lens_alpha(plugin.active_model ? plugin.active_model : game.active_weapon, hide_v_lens);
    } else if (r99_lens_alpha_state == 1) {
        sync_r99_lens_alpha(r99_lens_model, false);
    }
    if (!active_r99 && clip_shot)
        play_low_ammo_for_clip(game.weapon_clip);
    const ULONGLONG frame_now = GetTickCount64();
    if (clip_shot || punch_shot)
        trigger_recoil_once(frame_now);
    if (!active || !viewmodel_hooked) {
        ads_loco_reset(&loco_rt.state);
        loco_rt.has_prev_cam = false;
        loco_rt.has_prev_view_z = false;
    } else {
        float vel[3] = {0};
        bool have_vel = read_netvar(game.player, loco_rt.net_vel, vel, sizeof(vel)) &&
                        isfinite(vel[0]) && isfinite(vel[1]);
        if (!have_vel || !isfinite(vel[2])) vel[2]=0;
        if (!have_vel && plugin.camera_valid && loco_rt.has_prev_cam && dt > 1e-4f && dt < 0.25f) {
            const float vx = (plugin.cam_origin[0] - loco_rt.prev_cam[0]) / dt;
            const float vy = (plugin.cam_origin[1] - loco_rt.prev_cam[1]) / dt;
            if (isfinite(vx) && isfinite(vy) && vx * vx + vy * vy < 900.0f * 900.0f) {
                vel[0] = vx;
                vel[1] = vy;
                have_vel = true;
            }
        }
        if (plugin.camera_valid) {
            memcpy(loco_rt.prev_cam, plugin.cam_origin, sizeof(loco_rt.prev_cam));
            loco_rt.has_prev_cam = true;
        } else {
            loco_rt.has_prev_cam = false;
        }
        bool on_ground = player_on_ground, ducking = player_flag_ducking;
        unsigned char duck_trans = 0, duck_held = 0;
        const bool have_trans = read_netvar(game.player, loco_rt.net_ducking, &duck_trans, sizeof(duck_trans));
        const bool have_held = read_netvar(game.player, loco_rt.net_ducked, &duck_held, sizeof(duck_held));
        float view_z = 0.0f;
        const bool have_vz = read_netvar(game.player, loco_rt.net_view_z, &view_z, sizeof(view_z)) && isfinite(view_z);
        if (have_trans || have_held) {
            // Source 1 CGameMovement::Duck updates m_bDucking & m_bDucked together in CPlayerLocalData.
            // During transition (m_bDucking == 1), prefer view_z direction so 1-frame FL_DUCKING skew
            // never flip-flops crouch; fall back to !m_bDucked on frame 1 before view_z shifts.
            const bool eff_held = (have_held && duck_held == 1) || ducking;
            const bool eff_trans = have_trans && duck_trans == 1;
            if (!eff_trans) {
                ducking = eff_held;
            } else if (have_vz && loco_rt.has_prev_view_z && fabsf(view_z - loco_rt.prev_view_z) > 0.02f) {
                ducking = view_z < loco_rt.prev_view_z;
            } else {
                ducking = !(have_held && duck_held == 1);
            }
        }
        int duck_bits = 0;
        if (!ui_blocked && read_netvar(loco_rt.duck_button, 8, &duck_bits, sizeof(duck_bits)) &&
            (duck_bits & 3) != 0)
            ducking = true;
        if (have_vz) {
            loco_rt.prev_view_z = view_z;
            loco_rt.has_prev_view_z = true;
        } else {
            loco_rt.has_prev_view_z = false;
        }
        for(int i=0;i<3;i++) shell_eject_pool.player[i]=have_vel?vel[i]:0;
        float vel_fwd = 0.0f, vel_right = 0.0f, speed_xy = 0.0f;
        if (have_vel && plugin.camera_valid) {
            const float yaw = plugin.cam_angles[1] * 0.017453292519943295f;
            const float cy = cosf(yaw), sy = sinf(yaw);
            vel_fwd = vel[0] * cy + vel[1] * sy;
            vel_right = vel[0] * sy - vel[1] * cy;
            speed_xy = sqrtf(vel[0] * vel[0] + vel[1] * vel[1]);
        }
        const int dep_seq = active_r99 ? R99_SEQ_DEPLOY : ADS_VM_DEPLOY;
        const int dep_layer_seq = active_r99 ? R99_SEQ_DEPLOY_LAYER : ADS_VM_DEPLOY_LAYER;
        bool in_deploy = game.vm_overlay_deploy;
        float deploy_cycle = game.vm_deploy_cycle;
        if (!in_deploy && (game.vm_seq == dep_seq || game.vm_seq == dep_layer_seq)) {
            in_deploy = true;
            if (!vm_cycle(game.viewmodel, &deploy_cycle))
                deploy_cycle = 0.0f;
        }
        // Keep deploy raise/rack clean through 76% cycle; hand off into sprint/crouch on the final 24% settle tail.
        const bool deploy_blocking = in_deploy && deploy_cycle < 0.76f;
        const bool deploy_handoff = in_deploy && deploy_cycle >= 0.76f;
        const bool loco_valid_seq = in_deploy || (active_r99 ?
            (game.vm_seq == R99_SEQ_IDLE || game.vm_seq == R99_SEQ_FIRE || game.vm_seq == R99_SEQ_FIRE_LAYER ||
             game.vm_seq == R99_SEQ_FIRE_VAR1 || game.vm_seq == R99_SEQ_FIRE_VAR1_LAYER || game.vm_seq < 0) :
            (game.vm_seq == VM_SEQ_IDLE || game.vm_seq == VM_SEQ_FIRE ||
             game.vm_seq == VM_SEQ_FIRE_LAYER || game.vm_seq == VM_SEQ_FIRE_VAR1 ||
             game.vm_seq == VM_SEQ_FIRE_VAR1_LAYER || game.vm_seq == VM_SEQ_FIRE_VAR2 ||
             game.vm_seq == VM_SEQ_FIRE_VAR2_LAYER || game.vm_seq < 0));
        const bool recent_shot = plugin.ads.jolt_burst_timer < 0.28f ||
            (plugin.last_recoil_ms && frame_now >= plugin.last_recoil_ms &&
             frame_now - plugin.last_recoil_ms < 280);
        const bool sprint_blocked = !loco_valid_seq || in_reload_state || plugin.hipfire_suppress_jolt ||
            inspecting || recent_shot || plugin.ads.aiming || plugin.ads.eased > 0.01f ||
            plugin.ads.shove_grace_timer > 0.0f;
        // Hipfire shooting stays crouched (authentic Apex behavior); ADS crossfades via hip_w.
        const bool crouch_blocked = !loco_valid_seq || deploy_blocking || in_reload_state || plugin.hipfire_suppress_jolt ||
            inspecting || plugin.ads.shove_grace_timer > 0.0f;
        tick_weapon_motion(&loco_rt.state, (AdsLocoInput){
            .dt = dt,
            .vel_fwd = vel_fwd,
            .vel_right = vel_right,
            .speed_xy = speed_xy,
            .on_ground = on_ground,
            .ducking = ducking,
            .sprint_enabled = ads_config_sprint_anim_get(),
            .sprint_blocked = sprint_blocked,
            .deploy_active = deploy_blocking,
            .deploy_handoff = deploy_handoff,
            .crouch_enabled = ads_config_crouch_anim_get(),
            .crouch_blocked = crouch_blocked,
            .ads_eased = plugin.ads.eased
        }, inspecting);
    }
    plugin.recoil_weapon = active ? game.active_weapon : NULL;
    plugin.last_weapon_clip = active ? game.weapon_clip : -1;
    plugin.shots_since_tick = 0;
    plugin.has_last_raw_punch = active && game.has_punch;
    if (plugin.has_last_raw_punch)
        memcpy(plugin.last_raw_punch, game.punch_angle, sizeof(plugin.last_raw_punch));
    const bool aim_weapon_active = active && viewmodel_hooked;
    GetViewAnglesFn get_va = METHOD(GetViewAnglesFn, plugin.engine, ENGINE_GetViewAngles);
    SetViewAnglesFn set_va = METHOD(SetViewAnglesFn, plugin.engine, ENGINE_SetViewAngles);
    float applied_aim_delta = 0.0f;
    if (aim_weapon_active && get_va && set_va && ads_needs_engine_aim_pitch(&plugin.ads)) {
        float va[3];
        get_va(plugin.engine, va);
        if (isfinite(va[0]) && isfinite(va[1]) && isfinite(va[2])) {
            float new_pitch = va[0];
            applied_aim_delta = ads_step_engine_aim_pitch(&plugin.ads, va[0], aim_weapon_active, &new_pitch);
            if (fabsf(applied_aim_delta) > 1e-6f) {
                va[0] = new_pitch;
                set_va(plugin.engine, va);
            } else {
                applied_aim_delta = 0.0f;
            }
        } else {
            ads_step_engine_aim_pitch(&plugin.ads, 0.0f, false, NULL);
        }
    } else if (!aim_weapon_active || !get_va || !set_va) {
        ads_step_engine_aim_pitch(&plugin.ads, 0.0f, false, NULL);
    }
    if (aim_weapon_active && view_setup &&
        ((game.has_punch && (game.punch_angle[0] != 0 || game.punch_angle[1] != 0 || game.punch_angle[2] != 0)) ||
         fabsf(applied_aim_delta) > 1e-6f)) {
        unsigned char *field = (unsigned char *)view_setup + VIEWSETUP_ANGLES_OFFSET;
        float view_angles[3];
        if (memory_access(field, sizeof(view_angles), true)) {
            memcpy(view_angles, field, sizeof(view_angles));
            ads_apply_view_punch_filter(&plugin.ads, game.has_punch ? game.punch_angle : NULL,
                                        applied_aim_delta, view_angles);
            if (verbose_log && get_va && !player_on_ground && raw_pitch < 0.0f) {
                float engine_angles[3], before;
                get_va(plugin.engine, engine_angles);
                memcpy(&before, field, sizeof(before));
                TRACE_LOG("jump flags=%x offsets=%x/%x clipShot=%d punchShot=%d timer=%.3f ads=%.3f raw=%.3f engineAfter=%.3f delta=%.3f view=%.3f->%.3f",
                          (unsigned)player_flags, (unsigned)loco_rt.net_flags, (unsigned)plugin.net.punch_angle,
                          clip_shot, punch_shot, plugin.ads.airborne_recoil_timer, plugin.ads.eased,
                          raw_pitch, engine_angles[0], applied_aim_delta, before, view_angles[0]);
            }
            memcpy(field, view_angles, sizeof(view_angles));
            memcpy(plugin.cam_angles, view_angles, sizeof(view_angles));
        }
    }
    if (supported && plugin.cvar && GetTickCount64() >= plugin.cvar_retry_after) {
        for (unsigned i = 0; i < sizeof(plugin.sway_cvars) / sizeof(*plugin.sway_cvars); ++i) {
            if (!plugin.shoulder_cvar || !plugin.sway_cvars[i].cvar) {
                bind_ads_cvars(false);
                break;
            }
        }
    }
    update_ads_cvars(active && plugin.ads.eased > 0.0001f, inspecting);
    if (active && !shoulder)
        enforce_ads_sequence(game.viewmodel);
    if (active && edges.optic_switched) {
        if (active_r99 && cfg->optic == 2 && !r99_pbr_has_cro()) cfg->optic = 0;
        save_config();
        play_optic_sound(cfg->optic);
    }

    update_vfx_backend();
    if (game.holding_r99) {
        if (!plugin.d3d9_was_active) {
            int vm_body = cfg->optic == 2 ? 0 : cfg->optic;
            write_netvar(game.viewmodel,plugin.net.body,&vm_body,sizeof(int));
        }
    } else if (game.holding_ak47) {
        if (!(use_d3d9_vfx() && plugin.d3d9_was_active)) {
            float shell[3];
            const float brightness = ads_config_vfx_bright_pct_get() / 100.f;
            for (int j = 0; j < 3; ++j)
                shell[j] = plugin.evo.shell_rgb[j] * brightness;
            update_shell_emission(game.model, shell);
        }
        write_evo_model(game.viewmodel);
    } else {
        plugin.shell_model = NULL;
    reset_r99_lens_alpha(false);
    }
    if (!plugin.vfx_first_frame_logged) {
        const VfxD3D9Stats stats = vfx_d3d9_get_stats();
        if (stats.frames_drawn > 0) {
            log_line("VFX d3d9 first frame: matrix=%s bones=%d viewport=%ux%u(%.3f..%.3f) verts=%u draws=%u",
                     stats.last_used_gpu_vp ? "gpu_c8" : "ctx_vp", stats.last_used_bones,
                     stats.last_vp_w, stats.last_vp_h, stats.last_vp_minz, stats.last_vp_maxz,
                     stats.last_total_verts, stats.draw_calls);
            plugin.vfx_first_frame_logged = true;
        }
    }
    if (active) {
        if (active_r99) {
            for (unsigned i = 0; i < r99_evo_rt.pending_count; ++i) {
                const R99PendingFx *fx = &r99_evo_rt.pending[i];
                r99_evo_rt.fx_trigger=true;
                r99_play_evo_layers_at(fx->atk_idx, fx->tail_idx, fx->trigger == EVO_TRIGGER_PULSE ? 0.95f : 1.0f);
            }
            r99_evo_rt.pending_count = 0;
        } else {
            for (unsigned i = 0; i < plugin.pending_count; ++i) {
                const PendingFx *fx = &plugin.pending[i];
                plugin.burst_active = true;
                plugin.burst_handle = game.viewmodel_handle;
                plugin.burst_started = GetTickCount64();
                plugin.burst_is_levelup = fx->trigger != EVO_TRIGGER_PULSE;
                play_evo_sound_at(fx->cue, fx->trigger == EVO_TRIGGER_PULSE ? 0.95f : 1.0f);
            }
            plugin.pending_count = 0;
        }
        if (viewmodel_hooked && view_setup && plugin.ads.eased > 0.0001f && cfg->fov_zoom) {
            unsigned char *field = (unsigned char *)view_setup + VIEWSETUP_FOV_OFFSET;
            float fov;
            if (memory_access(field, sizeof(fov), true)) {
                memcpy(&fov, field, sizeof(fov));
                if (isfinite(fov) && fov > 0.0f && fov < 180.0f) {
                    fov = ads_compute_fov(fov, plugin.ads.cur_fov_scale, plugin.ads.eased, true);
                    memcpy(field, &fov, sizeof(fov));
                }
            }
        }
    }
    // Pending score changes must reach the panel and particle clocks in the same frame.
    r99_panel_tick(&r99_evo_rt.panels, r99_evo_rt.evo.stage, dt);
    r99_vfx_tick_skin(&r99_evo_rt.fx,r99_evo_rt.evo.stage,r99_current_skin(),dt,r99_evo_rt.fx_trigger);
    r99_evo_rt.fx_trigger=false;
}

static void SDK_THISCALL hook_override_view(void *self, void *view_setup)
{
    lock_plugin();
    OverrideViewFn original = (OverrideViewFn)plugin.view_hook.original;
    const bool outer = !plugin.frame_running;
    if (outer)
        plugin.frame_running = true;
    if (original)
        original(self, view_setup);
    if (outer) {
        const unsigned char *view = view_setup;
        plugin.camera_valid = false;
        if (memory_access(view, VIEWSETUP_ANGLES_OFFSET + sizeof(plugin.cam_angles), false)) {
            memcpy(plugin.cam_origin, view + VIEWSETUP_ORIGIN_OFFSET, sizeof(plugin.cam_origin));
            memcpy(plugin.cam_angles, view + VIEWSETUP_ANGLES_OFFSET, sizeof(plugin.cam_angles));
            plugin.camera_valid = true;
            for (unsigned i = 0; i < 3; ++i)
                plugin.camera_valid &= isfinite(plugin.cam_origin[i]) && isfinite(plugin.cam_angles[i]);
        }
        tick_frame(view_setup);
        ads_select_r99(false);
        publish_world();
        plugin.frame_running = false;
    }
    unlock_plugin();
}

static bool finite_pose(const float mat[3][4])
{
    for (unsigned row = 0; row < 3; ++row)
        for (unsigned col = 0; col < 4; ++col)
            if (!isfinite(mat[row][col]))
                return false;
    return true;
}

static void base_from_core(const float core[3][4], VfxAttachPose *base)
{
    if (!finite_pose(core))
        return;
    // QC evo_core uses Rz(90) and t=(0,3.49,4.08). Right-multiply by
    // inverse(M_local): R_base = R_core * Rz(-90), t_base = t_core - R_base*t.
    for (unsigned r = 0; r < 3; ++r) {
        base->mat[r][0] = -core[r][1];
        base->mat[r][1] = core[r][0];
        base->mat[r][2] = core[r][2];
        base->mat[r][3] = core[r][3] - 3.49f * base->mat[r][1] - 4.08f * base->mat[r][2];
    }
    base->valid = finite_pose(base->mat);
}

typedef float Matrix3x4[3][4];
typedef struct {
    const unsigned char *hdr;
    int32_t length, count, index, numbones;
} StudioAttachments;

static bool read_studio_bone_count(const void *studiohdr, int32_t *numbones)
{
    const unsigned char *hdr = studiohdr;
    if (!memory_access(hdr, STUDIOHDR_NUMBONES_OFFSET + sizeof(*numbones), false))
        return false;
    uint32_t magic;
    memcpy(&magic, hdr, sizeof(magic));
    memcpy(numbones, hdr + STUDIOHDR_NUMBONES_OFFSET, sizeof(*numbones));
    return magic == 0x54534449 && *numbones > 0 && *numbones <= MAX_DRAW_BONES;
}

static bool read_studio_bone_table(const void *studiohdr, int32_t *count_out,
                                   const char *names_out[MAX_DRAW_BONES], int *parents_out)
{
    const unsigned char *hdr = studiohdr;
    const size_t header_size = STUDIOHDR_BONEINDEX_OFFSET + sizeof(int32_t);
    if (!memory_access(hdr, header_size, false))
        return false;
    uint32_t magic;
    int32_t length, count, index;
    memcpy(&magic, hdr, sizeof(magic));
    memcpy(&length, hdr + STUDIOHDR_LENGTH_OFFSET, sizeof(length));
    memcpy(&count, hdr + STUDIOHDR_NUMBONES_OFFSET, sizeof(count));
    memcpy(&index, hdr + STUDIOHDR_BONEINDEX_OFFSET, sizeof(index));
    if (magic != 0x54534449 || count <= 0 || count > MAX_DRAW_BONES ||
        index < (int32_t)header_size || length < index ||
        (size_t)count * STUDIOBONE_STRIDE > (size_t)(length - index) ||
        (size_t)length > UINTPTR_MAX - (uintptr_t)hdr || !memory_access(hdr, (size_t)length, false))
        return false;

    for (int32_t i = 0; i < count; ++i) {
        const int32_t offset = index + i * STUDIOBONE_STRIDE;
        const unsigned char *entry = hdr + offset;
        int32_t nameindex, parent;
        memcpy(&nameindex, entry, sizeof(nameindex));
        memcpy(&parent, entry + STUDIOBONE_PARENT_OFFSET, sizeof(parent));
        names_out[i] = "";
        if (nameindex > 0 && nameindex < length - offset &&
            memchr(entry + nameindex, '\0', (size_t)(length - offset - nameindex)))
            names_out[i] = (const char *)entry + nameindex;
        if (parents_out)
            parents_out[i] = parent;
    }
    *count_out = count;
    return true;
}

static bool read_client_curtime(HMODULE client_module, float *out_curtime)
{
    if (!client_module)
        return false;
    const char *slot = (const char *)client_module + CLIENT_GPGLOBALS_RVA;
    const char *globals;
    if (!memory_access(slot, sizeof(globals), false))
        return false;
    memcpy(&globals, slot, sizeof(globals));
    if (!globals || !memory_access(globals + GLOBALVARS_CURTIME_OFFSET, sizeof(*out_curtime), false))
        return false;
    memcpy(out_curtime, globals + GLOBALVARS_CURTIME_OFFSET, sizeof(*out_curtime));
    return isfinite(*out_curtime);
}

static bool read_studio_attachments(const void *studiohdr, StudioAttachments *out)
{
    const unsigned char *hdr = studiohdr;
    const size_t header_size = STUDIOHDR_ATTACHINDEX_OFFSET + sizeof(int32_t);
    int32_t length, numbones, numattach, attachindex;
    if (!read_studio_bone_count(hdr, &numbones) || !memory_access(hdr, header_size, false))
        return false;
    memcpy(&length, hdr + STUDIOHDR_LENGTH_OFFSET, sizeof(length));
    memcpy(&numattach, hdr + STUDIOHDR_NUMATTACH_OFFSET, sizeof(numattach));
    memcpy(&attachindex, hdr + STUDIOHDR_ATTACHINDEX_OFFSET, sizeof(attachindex));
    if (numattach <= 0 || numattach > 128 || attachindex < (int32_t)header_size || attachindex > length ||
        (size_t)length > UINTPTR_MAX - (uintptr_t)hdr)
        return false;
    const size_t table_size = (size_t)numattach * STUDIOATTACH_STRIDE;
    if (table_size > (size_t)(length - attachindex) || !memory_access(hdr + attachindex, table_size, false))
        return false;
    *out = (StudioAttachments){hdr, length, numattach, attachindex, numbones};
    return true;
}

static const unsigned char *studio_attachment_entry(const StudioAttachments *a, int32_t i,
                                                     int32_t *bone, const char **name, size_t *name_space)
{
    const int32_t offset = a->index + i * STUDIOATTACH_STRIDE;
    const unsigned char *entry = a->hdr + offset;
    int32_t nameindex;
    memcpy(&nameindex, entry, sizeof(nameindex));
    memcpy(bone, entry + STUDIOATTACH_BONE_OFFSET, sizeof(*bone));
    if (nameindex <= 0 || nameindex >= a->length - offset || *bone < 0 || *bone >= a->numbones)
        return NULL;
    *name = (const char *)entry + nameindex;
    *name_space = (size_t)(a->length - offset - nameindex);
    return entry;
}

static void cache_render_attachments(const void *studiohdr, const Matrix3x4 *bones,
                                     const float *view, uint32_t handle, const void *model)
{
    static const char *const names[RENDER_POSES] = {
        "muzzle_flash", "attach_muzzle", "muzzlesmoke", "flashlight"
    };
    StudioAttachments a;
    RenderAttachments cache = {.model = model, .vm_handle = handle};
    if (bones && (view || plugin.camera_valid) && read_studio_attachments(studiohdr, &a) &&
        memory_access(bones, (size_t)a.numbones * sizeof(Matrix3x4), false)) {
        unsigned found = 0;
        for (int32_t i = 0; i < a.count && found < RENDER_POSES; ++i) {
            int32_t bone;
            const char *name;
            size_t available;
            const unsigned char *entry = studio_attachment_entry(&a, i, &bone, &name, &available);
            if (!entry || !memory_access(name, available < sizeof("attach_muzzle") ?
                                          available : sizeof("attach_muzzle"), false))
                continue;
            for (unsigned j = 0; j < RENDER_POSES; ++j) {
                const size_t size = strlen(names[j]) + 1;
                if (cache.poses[j].valid || size > available || memcmp(name, names[j], size))
                    continue;
                Matrix3x4 local, world;
                memcpy(local, entry + STUDIOATTACH_LOCAL_OFFSET, sizeof(local));
                ads_apply_bone_lock(bones[bone], &local, &world, 1);
                cache.poses[j].index = i;
                cache.poses[j].valid = view && ads_extract_attach_in_cam(view, world, cache.poses[j].local);
                if (!cache.poses[j].valid && plugin.camera_valid)
                    cache.poses[j].valid = ads_extract_attach_in_cam_pose(plugin.cam_origin,
                        plugin.cam_angles, world, cache.poses[j].local);
                found += cache.poses[j].valid;
                break;
            }
        }
    }
    plugin.rendered = cache;
}

static bool read_studio_bone_info(const void *studiohdr, int32_t *out_numbones, int32_t *out_base_bone)
{
    StudioAttachments a;
    if (read_studio_attachments(studiohdr, &a)) {
        for (int32_t i = 0; i < a.count; ++i) {
            int32_t bone;
            const char *name;
            size_t available;
            if (studio_attachment_entry(&a, i, &bone, &name, &available) &&
                available >= sizeof("evo_core") && memory_access(name, sizeof("evo_core"), false) &&
                !memcmp(name, "evo_core", sizeof("evo_core"))) {
                *out_numbones = a.numbones;
                *out_base_bone = bone;
                return true;
            }
        }
    }
    const char *names[MAX_DRAW_BONES];
    int32_t count = 0;
    if (read_studio_bone_table(studiohdr, &count, names, NULL)) {
        for (int32_t i = 0; i < count; ++i) {
            if (names[i] && !strcmp(names[i], "def_c_base")) {
                *out_numbones = count;
                *out_base_bone = i;
                return true;
            }
        }
    }
    return false;
}

static bool resolve_attachments_from_bones(const void *studiohdr, const void *bones,
                                           VfxAttachPose out[ATTACHMENT_COUNT], unsigned *bound,
                                           VfxAttachPose *base_out, VfxAttachPose *muzzle_out, VfxAttachPose *shell_out)
{
    StudioAttachments a;
    if (!bones || !read_studio_attachments(studiohdr, &a))
        return false;
    if (!memory_access(bones, (size_t)a.numbones * sizeof(Matrix3x4), false))
        return true;

    for (int32_t i = 0; i < a.count && ((out && bound && *bound < ATTACHMENT_COUNT) || (base_out && !base_out->valid) ||
                                        (shell_out && !shell_out->valid) || (muzzle_out && !muzzle_out->valid)); ++i) {
        int32_t bone;
        const char *name;
        size_t available;
        const unsigned char *entry = studio_attachment_entry(&a, i, &bone, &name, &available);
        if (!entry)
            continue;
        if (base_out && available >= sizeof("evo_core") && memory_access(name,sizeof("evo_core"),false) &&
            !memcmp(name, "evo_core", sizeof("evo_core"))) {
            memcpy(base_out->mat, (const Matrix3x4 *)bones + bone, sizeof(base_out->mat));
            base_out->valid = finite_pose(base_out->mat);
            continue;
        }
        VfxAttachPose *target=NULL;
        if (shell_out && !shell_out->valid && available >= sizeof("shell") &&
            memory_access(name,sizeof("shell"),false) && !memcmp(name,"shell",sizeof("shell")))
            target=shell_out;
        else if (muzzle_out && !muzzle_out->valid && available >= sizeof("muzzle_flash") &&
                 memory_access(name,sizeof("muzzle_flash"),false) &&
                 !memcmp(name,"muzzle_flash",sizeof("muzzle_flash")))
            target=muzzle_out;
        if(target) {
            Matrix3x4 b, local;
            memcpy(b, (const unsigned char *)bones + bone * sizeof(b), sizeof(b));
            memcpy(local, entry + STUDIOATTACH_LOCAL_OFFSET, sizeof(local));
            bool finite = true;
            for (unsigned r = 0; r < 3; ++r) {
                for (unsigned c = 0; c < 4; ++c) {
                    const float value = b[r][0] * local[0][c] + b[r][1] * local[1][c] +
                                        b[r][2] * local[2][c] + (c == 3 ? b[r][3] : 0.0f);
                    target->mat[r][c] = value;
                    finite &= isfinite(value);
                }
            }
            target->valid = finite;
            continue;
        }
        if (!out || !bound)
            continue;
        const size_t name_size = sizeof("fx_l_hex_01");
        if (available < name_size || !memory_access(name, name_size, false))
            continue;

        for (unsigned point = 0; point < ATTACHMENT_COUNT; ++point) {
            VfxAttachPose *pose = &out[point];
            if (pose->valid || memcmp(name, attachment_names[point], name_size))
                continue;
            Matrix3x4 b, local;
            memcpy(b, (const unsigned char *)bones + bone * sizeof(b), sizeof(b));
            memcpy(local, entry + STUDIOATTACH_LOCAL_OFFSET, sizeof(local));
            bool finite = true;
            for (unsigned r = 0; r < 3; ++r) {
                for (unsigned c = 0; c < 4; ++c) {
                    const float value = b[r][0] * local[0][c] + b[r][1] * local[1][c] +
                                        b[r][2] * local[2][c] + (c == 3 ? b[r][3] : 0.0f);
                    pose->mat[r][c] = value;
                    finite &= isfinite(value);
                }
            }
            pose->valid = finite;
            *bound += finite;
            break;
        }
    }
    return true;
}

static bool is_viewmodel_draw(const void *state, const void *info, const void *vm, const void *expected_model)
{
    const char *const data = info;
    const char *const draw_state = state;
    if (!vm ||
        !memory_access(data, DME_INFO_FLAGS_OFFSET + sizeof(uint32_t), false) ||
        !memory_access(draw_state, DME_STATE_RENDERABLE_OFFSET + sizeof(void *), false))
        return false;
    uint32_t flags;
    void *from_info, *from_state;
    memcpy(&flags, data + DME_INFO_FLAGS_OFFSET, sizeof(flags));
    memcpy(&from_info, data + DME_INFO_RENDERABLE_OFFSET, sizeof(from_info));
    memcpy(&from_state, draw_state + DME_STATE_RENDERABLE_OFFSET, sizeof(from_state));
    const void *expected = (const char *)vm + SDK_ENTITY_RENDERABLE_OFFSET;
    if (!(flags & STUDIO_RENDER_FLAG) || (flags & STUDIO_SKIP_DEPTH_MASK) ||
        from_info != expected || from_state != expected)
        return false;
    const void *model;
    memcpy(&model, data + DME_INFO_MODEL_OFFSET, sizeof(model));
    return !expected_model || model == expected_model;
}

static bool capture_draw_matrices(void *materials, float view[16], float *projection)
{
    PtrMethod context = METHOD(PtrMethod, materials, MATSYS080_GetRenderContext);
    void *ctx = context ? context(materials) : NULL;
    IntMethod release = METHOD(IntMethod, ctx, MATCTX_Release);
    GetMatrix matrix = METHOD(GetMatrix, ctx, MATCTX_GetMatrix_VMatrix);
    if (release) {
        if (matrix) {
            matrix(ctx, MATERIAL_VIEW, view);
            if (projection)
                matrix(ctx, MATERIAL_PROJECTION, projection);
        }
        release(ctx);
    }
    return release && matrix;
}

static bool same_draw_view(const float lhs[16], const float rhs[16])
{
    for (unsigned i = 0; i < 16; ++i)
        if (!(fabsf(lhs[i] - rhs[i]) < 1e-4f))
            return false;
    return true;
}

static bool compute_draw_bone_lock(AdsBoneCorrection *corr, const Matrix3x4 base, const AdsState *ads)
{
    if (!ads_compute_bone_lock(corr->view, base, ads->cur_anchor_local, ads->cur_target_fwd_x,
                               ads->recoil_fwd_x, ads->recoil_roll_deg, ads->eased, corr->world_corr))
        return false;
    for (unsigned r = 0; r < 3; ++r) {
        corr->ref_base_origin[r] = base[r][3];
        corr->cam_origin[r] = -(corr->view[r] * corr->view[3] + corr->view[4 + r] * corr->view[7] +
                                corr->view[8 + r] * corr->view[11]);
    }
    corr->has_projection = true;
    corr->valid = true;
    return true;
}

static void log_first_arms_lock(const AdsBoneCorrection *corr, float delta, bool reused)
{
    if (!plugin.arms_lock_first_logged) {
        plugin.arms_lock_first_logged = true;
        log_line("ADS arms lock first frame: source=%s gun_bones=%d matched=%u parent_chain=%u fallback=%u delta=%.5f reused=%d",
                 plugin.active_arms_source, corr->last_arms_gun_bones, corr->last_arms_sync_stats.matched_bones,
                 corr->last_arms_sync_stats.parent_chain_bones, corr->last_arms_sync_stats.fallback_bones,
                 delta, reused);
    }
}

static struct {
    const void *model, *hdr;
    bool mapped, logged, failure_logged;
    int mdl_bone_idx[PBR_MAX_BONES], mdl_count;
    Matrix3x4 pose_to_bone[PBR_MAX_BONES];
    uint32_t bone_count, generation;
    const void *ammo_weapon;
    int ammo_clip, ammo_max;
} pbr_rt;

static void track_pbr_ammo(const void *weapon, int clip)
{
    if (!weapon || weapon != pbr_rt.ammo_weapon) {
        pbr_rt.ammo_weapon = weapon;
        pbr_rt.ammo_clip = -1;
        pbr_rt.ammo_max = weapon ? 40 : 0;
    }
    if (weapon && clip >= 0) {
        pbr_rt.ammo_clip = clip > 99 ? 99 : clip;
        if (pbr_rt.ammo_clip > pbr_rt.ammo_max)
            pbr_rt.ammo_max = pbr_rt.ammo_clip;
    }
}

static void fill_evo_material(PBRFrameSnapshot *s, unsigned skins, ULONGLONG now, FlowClock *flow)
{
    static const float base[4][3] = {
        {.50f,.50f,.50f}, {1.40f,.85f,1.75f}, {2.20f,1.15f,2.80f}, {3.20f,1.55f,4.20f}
    };
    unsigned stage = plugin.evo.stage;
    if (stage >= 4) return;
    float fs = plugin.evo.flow_strength;
    if (flow->last_ms && now >= flow->last_ms && now - flow->last_ms < 1000)
        flow->phase += (now - flow->last_ms) * .001 * (.20 + .70 * fs + .75 * fs * fs);
    flow->last_ms = now;
    s->time_sec = (float)flow->phase;
    float boost = 0;
    if (plugin.evo.fx_active)
        for (int j = 0; j < 3; ++j)
            boost += (plugin.evo.emission_rgb[j] / base[stage][j] - 1.f) / 3.f;
    boost = fminf(1.f, fmaxf(0.f, boost));
    s->skin_variant = skins == PBR_SKINS ? plugin.config.skin_variant : 0;
    pbr_set_emission(s, stage, boost);
    s->metal_scale = plugin.config.metal_pct / 100.f;
    s->gloss_scale = plugin.config.gloss_pct / 100.f;
}

static void fill_pbr(PBRFrameSnapshot *s, const void *model, const void *hdr,
                     const Matrix3x4 *bones, ULONGLONG now, unsigned generation)
{
    enum { ADS_OPTIC_IRON = 0 };
    const PBRD3D9Stats stats = pbr_d3d9_get_stats();
    if (stats.failed && !pbr_rt.failure_logged) {
        log_line("KanouayaPBR fallback VertexLitGeneric hr=%08lx failures=%u", stats.last_error, stats.failures);
        pbr_rt.failure_logged = true;
    }
    if (!stats.ready || !bones) return;
    pbr_rt.failure_logged = false;
    if (stats.frames_drawn && !pbr_rt.logged) {
        log_line("KanouayaPBR %ux%u (scale=%u) host_fmt=%u num_lights=%u light_scale=%.4f room_luma=%.4f has_map_cube=%d host_srgb=%d",
                 stats.rt_w, stats.rt_h, stats.rt_scale, stats.last_host_rt_fmt, stats.last_num_lights,
                 stats.last_light_scale, stats.last_room_luma, stats.last_has_map_cube, stats.last_host_srgb);
        log_line("KanouayaPBR skin=%d warmup_ms=%u hr=%08lx frame_limit=%u->%u latency_hr=%08lx compact_rg=%d",
                 plugin.config.skin_variant, stats.warmup_ms, stats.warmup_hr,
                 stats.prior_latency, stats.current_latency, stats.latency_hr, stats.compact_rg);
        pbr_rt.logged = true;
    }
    if (model != pbr_rt.model || hdr != pbr_rt.hdr || generation != pbr_rt.generation || !pbr_rt.mapped) {
        const char *names[MAX_DRAW_BONES];
        KMATBone table[PBR_MAX_BONES];
        pbr_rt.mapped = false;
        if (!read_studio_bone_table(hdr, &pbr_rt.mdl_count, names, NULL) ||
            !pbr_d3d9_get_bone_table(table, &pbr_rt.bone_count)) return;
        for (unsigned k = 0; k < pbr_rt.bone_count; ++k) {
            int i = 0;
            while (i < pbr_rt.mdl_count && strcmp(table[k].name, names[i])) ++i;
            if (i == pbr_rt.mdl_count) return;
            pbr_rt.mdl_bone_idx[k] = i;
            memcpy(pbr_rt.pose_to_bone[k], table[k].poseToBone, sizeof(Matrix3x4));
        }
        pbr_rt.model = model;
        pbr_rt.hdr = hdr;
        pbr_rt.generation = generation;
        pbr_rt.mapped = true;
    }
    if (!memory_access(bones, pbr_rt.mdl_count * sizeof(Matrix3x4), false)) return;
    s->has_ammo = false;
    if (plugin.ads_weapon) {
        int live_clip;
        if (plugin.net.clip1 > 0 &&
            read_netvar(plugin.ads_weapon, plugin.net.clip1, &live_clip, sizeof(live_clip)) && live_clip >= 0)
            track_pbr_ammo(plugin.ads_weapon, live_clip);
        if (plugin.ads_weapon == pbr_rt.ammo_weapon && pbr_rt.ammo_clip >= 0) {
            s->has_ammo = true;
            s->ammo_clip = pbr_rt.ammo_clip;
            s->ammo_max = pbr_rt.ammo_max;
        }
    }
    s->bone_count = pbr_rt.bone_count;
    for (unsigned k = 0; k < s->bone_count; ++k) {
        ads_apply_bone_lock(bones[pbr_rt.mdl_bone_idx[k]], &pbr_rt.pose_to_bone[k], &s->bones[k], 1);
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned c = 0; c < 4; ++c)
                if (!isfinite(s->bones[k][r][c])) return;
    }
    fill_evo_material(s, stats.skin_count, now, &vm_flow);
    s->optic = (uint8_t)plugin.config.optic;
    s->draw_iron_sight = s->optic == ADS_OPTIC_IRON;
    s->active = true;
}

// L4D2 x86 ModelRenderInfo_t: copy only this draw, never mutate a networked entity.
typedef struct {
    unsigned char prefix[0x34];
    int skin, body, hitboxset;
    unsigned short instance, padding;
} FlatlineDrawInfo;
_Static_assert(sizeof(FlatlineDrawInfo)==0x44 && offsetof(FlatlineDrawInfo,skin)==0x34,
               "L4D2 x86 ModelRenderInfo_t");

_Static_assert(offsetof(FlatlineDrawInfo, body)==0x38, "x86 body");

static __attribute__((noinline)) void draw_viewmodel_execute(void *self, const void *state, const void *info, void *bones)
{
    const DrawModelExecuteFn original =
        (DrawModelExecuteFn)atomic_load_explicit(&plugin.draw_original, memory_order_acquire);
    void *const state_rend = *(void *const *)((const char *)state + DME_STATE_RENDERABLE_OFFSET);
    lock_plugin();
    void *const vm = plugin.active_ak47_vm;
    const void *model = plugin.active_model;
    void *const arms = state_rend == entity_renderable(plugin.active_arms_vm) ? plugin.active_arms_vm : NULL;
    if (!vm || !model || !frame_owner_current() || !is_viewmodel_draw(state, info, arms ? arms : vm, arms ? NULL : model)) {
        unlock_plugin();
        original(self, state, info, bones);
        return;
    }
    // A held model alone is not proof of a first-person camera.
    if (!arms && (audio_rt.local_active_ak47 || audio_rt.local_r99)) audio_rt.last_drawn_ms = GetTickCount64();
    enforce_ads_sequence(vm);
    FlatlineDrawInfo local_info;
    const bool cro_takeover = !arms && active_r99 && r99_config.optic == 2 && r99_pbr_has_cro() &&
        use_d3d9_vfx() && plugin.d3d9_was_active;
    if (!arms && use_d3d9_vfx() && plugin.d3d9_was_active) {
        memcpy(&local_info, info, sizeof(local_info));
        local_info.body = (active_r99 && r99_config.optic == 2) ? 0 : slot_config(active_r99)->optic;
        info = &local_info;
    }
    const AdsState ads_snap = plugin.ads;
    void *materials = plugin.materials;
    const bool lock_bones = bones && ads_snap.eased > 0.0001f && materials;
    const uint32_t handle = plugin.active_vm_handle;
    const void *weapon = plugin.ads_weapon;
    const unsigned epoch = plugin.ads_bone_epoch;
    const AdsBoneCorrection cached = plugin.ads_bone_corr;
    const bool cached_for_vm = cached.valid && cached.vm_handle == handle;
    const int evo_core_attach = (arms || active_r99) ? 0 : cached_evo_core_attachment();
    const void *studiohdr;
    memcpy(&studiohdr, (const char *)state + DME_STATE_STUDIOHDR_OFFSET, sizeof(studiohdr));
    char gun_names[MAX_DRAW_BONES][MAX_BONE_NAME_LEN];
    int32_t gun_numbones = 0, gun_base_bone = -1;
    HMODULE client_module = NULL;
    if (!arms && plugin.gun_skeleton_model != model && model == plugin.active_model) {
        const char *names[MAX_DRAW_BONES];
        int32_t count, table_count, base;
        if (read_studio_bone_info(studiohdr, &count, &base) &&
            read_studio_bone_table(studiohdr, &table_count, names, NULL) && count == table_count) {
            for (int32_t i = 0; i < count; ++i) {
                const size_t len = strlen(names[i]);
                // A truncated name must never match another model's bone.
                if (len < MAX_BONE_NAME_LEN)
                    memcpy(plugin.gun_bone_names[i], names[i], len + 1);
                else
                    plugin.gun_bone_names[i][0] = '\0';
            }
            plugin.gun_skeleton_numbones = count;
            plugin.gun_skeleton_base_bone = base;
            plugin.gun_skeleton_model = model;
        }
    } else if (arms && lock_bones) {
        client_module = plugin.client_module;
        if (plugin.gun_skeleton_model == model && plugin.gun_skeleton_numbones > 0 &&
            plugin.gun_skeleton_base_bone >= 0 && plugin.gun_skeleton_base_bone < plugin.gun_skeleton_numbones) {
            gun_numbones = plugin.gun_skeleton_numbones;
            gun_base_bone = plugin.gun_skeleton_base_bone;
            memcpy(gun_names, plugin.gun_bone_names, (size_t)gun_numbones * sizeof(gun_names[0]));
        }
    }
    unlock_plugin();

    Matrix3x4 fixed_bones[MAX_DRAW_BONES];
    void *draw_bones = bones;
    AdsBoneCorrection corr = {.vm_handle = handle};
    void *const renderable = entity_renderable(vm);
    int32_t numbones;
    if (arms) {
        const bool has_gun_skeleton = gun_numbones > 0;
        const char *arms_names[MAX_DRAW_BONES];
        int arms_parents[MAX_DRAW_BONES];
        if (lock_bones && (has_gun_skeleton || cached_for_vm) &&
            read_studio_bone_table(studiohdr, &numbones, arms_names, arms_parents) &&
            memory_access(bones, (size_t)numbones * sizeof(Matrix3x4), false) &&
            capture_draw_matrices(materials, corr.view, cached_for_vm ? NULL : corr.projection)) {
            const bool reuse = cached_for_vm && same_draw_view(corr.view, cached.view);
            bool corrected = false;
            float curtime;
            if (has_gun_skeleton && read_client_curtime(client_module, &curtime)) {
                Matrix3x4 gun_bones[MAX_DRAW_BONES];
                SetupBonesFn setup_bones = METHOD(SetupBonesFn, renderable, RENDERABLE_SetupBones);
                // Bonemerge alone does not refresh def_c_base. Run the full setup after releasing the context.
                if (setup_bones && setup_bones(renderable, gun_bones, MAX_DRAW_BONES, BONE_USED_BY_ANYTHING, curtime)) {
                    if (reuse) {
                        corr = cached;
                    } else if (compute_draw_bone_lock(&corr, gun_bones[gun_base_bone], &ads_snap)) {
                        corr.from_arms = true;
                        corr.has_projection = !cached_for_vm;
                    }
                    if (corr.valid) {
                        ads_apply_bone_lock(corr.world_corr, gun_bones, gun_bones, (unsigned)gun_numbones);
                        const char *gun_name_ptrs[MAX_DRAW_BONES];
                        for (int32_t i = 0; i < gun_numbones; ++i)
                            gun_name_ptrs[i] = gun_names[i];
                        ads_sync_arms_bones(corr.world_corr, bones, arms_names, arms_parents, (unsigned)numbones,
                                            gun_bones, gun_name_ptrs, (unsigned)gun_numbones, fixed_bones,
                                            &corr.last_arms_sync_stats);
                        corr.last_arms_gun_bones = gun_numbones;
                        corrected = true;
                    }
                }
            } else if (!has_gun_skeleton && reuse) {
                ads_apply_bone_lock(cached.world_corr, bones, fixed_bones, (unsigned)numbones);
                corrected = true;
            }
            if (corrected) {
                lock_plugin();
                const bool current = epoch == plugin.ads_bone_epoch && vm == plugin.active_ak47_vm &&
                    arms == plugin.active_arms_vm && model == plugin.active_model &&
                    handle == plugin.active_vm_handle && weapon == plugin.ads_weapon &&
                    (!reuse || plugin.ads_bone_corr.valid);
                if (current) {
                    draw_bones = fixed_bones;
                    if (corr.valid && !cached_for_vm)
                        plugin.ads_bone_corr = corr;
                    else if (corr.valid && !corr.from_arms)
                        log_first_arms_lock(&corr, 0.0f, true);
                }
                unlock_plugin();
            }
        }
        original(self, state, info, draw_bones);
        return;
    }

    int32_t base_bone;
    const bool have_view = bones && materials &&
        capture_draw_matrices(materials, corr.view, lock_bones ? corr.projection : NULL);
    if (lock_bones && have_view &&
        read_studio_bone_info(studiohdr, &numbones, &base_bone) &&
        memory_access(bones, (size_t)numbones * sizeof(Matrix3x4), false))
        compute_draw_bone_lock(&corr, ((const Matrix3x4 *)bones)[base_bone], &ads_snap);

    lock_plugin();
    const bool current = epoch == plugin.ads_bone_epoch && vm == plugin.active_ak47_vm &&
        model == plugin.active_model && handle == plugin.active_vm_handle && weapon == plugin.ads_weapon;
    if (current && corr.valid) {
        const bool arms_first = cached_for_vm && cached.from_arms && plugin.ads_bone_corr.valid &&
            same_draw_view(corr.view, cached.view);
        if (arms_first) {
            float distance_squared = 0.0f;
            for (unsigned r = 0; r < 3; ++r) {
                const float d = corr.ref_base_origin[r] - cached.ref_base_origin[r];
                distance_squared += d * d;
            }
            const float delta = sqrtf(distance_squared);
            const bool reused = delta < 0.01f;
            if (reused)
                memcpy(corr.world_corr, cached.world_corr, sizeof(corr.world_corr));
            log_first_arms_lock(&cached, delta, reused);
        } else {
            plugin.ads_bone_corr = corr;
        }
        ads_apply_bone_lock(corr.world_corr, bones, fixed_bones, (unsigned)numbones);
        draw_bones = fixed_bones;
    } else {
        corr.valid = false;
        if (current)
            plugin.ads_bone_corr.valid = false;
    }
    if (current && active_r99 && draw_bones && memory_access(studiohdr,R99_VM_HEADER_BYTES,false) &&
        r99_model_match(studiohdr,false) && memory_access(draw_bones,92*sizeof(Matrix3x4),false)) {
        if(draw_bones!=fixed_bones) {
            memcpy(fixed_bones,draw_bones,92*sizeof(Matrix3x4));
            draw_bones=fixed_bones;
        }
        float panel_local[R99_EVO_PANEL_COUNT][3][4];
        r99_panel_eval_local(&r99_evo_rt.panels,panel_local);
        r99_apply_panels(fixed_bones,panel_local);
    }
    if (current)
        cache_render_attachments(studiohdr, draw_bones, have_view ? corr.view : NULL, handle, model);
    unlock_plugin();
    // Skip native v_silenced_smg draw only when 1x Digital Threat PBR writes full depth + silhouette.
    uint32_t vm_flags = 0;
    memcpy(&vm_flags, (const char *)info + DME_INFO_FLAGS_OFFSET, sizeof(vm_flags));
    const bool skip_native = current && cro_takeover && !(vm_flags & 0x80) &&
        memory_access(studiohdr, R99_VM_HEADER_BYTES, false) && r99_model_match(studiohdr, false) &&
        draw_bones && memory_access(draw_bones, 92 * sizeof(Matrix3x4), false);
    // The pre-draw material context has already been released, including on the fallback path.
    if (!skip_native)
        original(self, state, info, draw_bones);

    lock_plugin();
    VfxFrameSnapshot snapshot = {0};
    const ULONGLONG now = GetTickCount64();
    const bool submit = epoch == plugin.ads_bone_epoch && vm == plugin.active_ak47_vm &&
        model == plugin.active_model && handle == plugin.active_vm_handle && weapon == plugin.ads_weapon &&
        materials == plugin.materials &&
        use_d3d9_vfx() && plugin.d3d9_was_active && !plugin.map_transitioning &&
        vfx_d3d9_prepare_snapshot(&snapshot);
    const bool need_shell = submit && shell_eject_pool.pending && !plugin.shoulder;
    const bool need_r99_muzzle = submit && active_r99 && !plugin.shoulder &&
                                 r99_muzzle_has_live(&r99_muzzle_pool, shell_clock_us());
    if (submit) {
        const float muzzle_age = loco_rt.muzzle_active && now >= loco_rt.muzzle_started_ms ?
                                 (float)(now - loco_rt.muzzle_started_ms) * 0.001f : 1.0f;
        if (loco_rt.muzzle_active && muzzle_age < 0.076f) {
            snapshot.sim.muzzle_active = true;
            snapshot.sim.muzzle_age = muzzle_age;
            snapshot.sim.muzzle_seed = loco_rt.muzzle_seed;
        } else {
            loco_rt.muzzle_active = false;
        }
    }
    if (submit && active_r99) {
        static bool r99_pbr_logged = false, r99_pbr_fail_logged = false;
        const PBRD3D9Stats rstats = pbr_d3d9_get_r99_stats();
        if (rstats.failed && !r99_pbr_fail_logged) {
            log_line("KanouayaR99PBR fallback VertexLitGeneric hr=%08lx failures=%u", rstats.last_error, rstats.failures);
            r99_pbr_fail_logged = true;
        }
        if (rstats.ready && rstats.frames_drawn && !r99_pbr_logged) {
            log_line("KanouayaR99PBR %ux%u (scale=%u) host_fmt=%u num_lights=%u light_scale=%.4f room_luma=%.4f has_map_cube=%d host_srgb=%d warmup_ms=%u hr=%08lx",
                     rstats.rt_w, rstats.rt_h, rstats.rt_scale, rstats.last_host_rt_fmt, rstats.last_num_lights,
                     rstats.last_light_scale, rstats.last_room_luma, rstats.last_has_map_cube, rstats.last_host_srgb,
                     rstats.warmup_ms, rstats.warmup_hr);
            r99_pbr_logged = true;
        }
        if (!plugin.vfx_clock_started) {
            plugin.vfx_clock_start = now;
            plugin.vfx_clock_started = true;
        }
        uint32_t flags;
        memcpy(&flags,(const char *)info+DME_INFO_FLAGS_OFFSET,sizeof(flags));
        snapshot.material_only = false;
        if (!(flags & 0x80) && memory_access(studiohdr,R99_VM_HEADER_BYTES,false) &&
            r99_model_match(studiohdr,false) && memory_access(draw_bones,92*sizeof(Matrix3x4),false)) {
            if (r99_pbr_pose(&snapshot.pbr,draw_bones,NULL,false,r99_config.optic)) {
                // r99_pbr_pose clears has_ammo on every pose; never cache across weapons.
                int live_clip;
                if (!snapshot.pbr.world && snapshot.pbr.draw_iron_sight && !snapshot.pbr.optic &&
                    plugin.ads_weapon && plugin.net.clip1 > 0 &&
                    read_netvar(plugin.ads_weapon, plugin.net.clip1, &live_clip, sizeof(live_clip)) &&
                    live_clip >= 0) {
                    snapshot.pbr.has_ammo = true;
                    snapshot.pbr.ammo_clip = live_clip;
                    snapshot.pbr.ammo_max = live_clip > 50 ? live_clip : 50;
                }
                snapshot.pbr.skin_variant=r99_evo_rt.fx.skin;
                snapshot.pbr.main_tint_scale = r99_evo_emissive_scalar_skin(&r99_evo_rt.evo, &r99_evo_rt.panels,r99_evo_rt.fx.skin);
                snapshot.pbr.has_brightness = true;
                snapshot.pbr.metal_scale = r99_config.metal_pct / 100.f;
                snapshot.pbr.gloss_scale = r99_config.gloss_pct / 100.f;
                const bool prev = ads_select_r99(true);
                snapshot.pbr.dark_bright_scale = ads_config_dark_bright_pct_get() / 100.f;
                snapshot.pbr.vfx_bright_scale = ads_config_vfx_bright_pct_get() * (1.2f / 100.f);
                ads_select_r99(prev);
                snapshot.has_vfx_bright = true;
                snapshot.vfx_bright_scale = snapshot.pbr.vfx_bright_scale;
                snapshot.sim.ads_eased = plugin.ads.eased;
                r99_vfx_snapshot(&r99_evo_rt.fx,false,plugin.ads.eased,&snapshot.r99_fx);
                snapshot.pbr.time_sec = snapshot.r99_fx.time;
                snapshot.pbr.skip_glass_history = plugin.r99_rapid_animation || plugin.reload_active ||
                    (plugin.ads.eased > 0.f && plugin.ads.eased < 1.f);
                memcpy(snapshot.sim.base_pose.mat, ((const Matrix3x4 *)draw_bones)[65], sizeof(Matrix3x4));
                snapshot.sim.base_pose.valid = finite_pose(snapshot.sim.base_pose.mat);
                snapshot.used_bones = snapshot.sim.base_pose.valid;
            }
        }
        if (!snapshot.pbr.active) snapshot.material_only = true;
    } else if (submit) {
        if (!plugin.vfx_clock_started) {
            plugin.vfx_clock_start = now;
            plugin.vfx_clock_started = true;
        }
        snapshot.sim.time_sec = (float)((now - plugin.vfx_clock_start) % 4096000) * 0.001f;
        snapshot.sim.stage = plugin.evo.stage;
        snapshot.sim.ads_eased = plugin.ads.eased;
        snapshot.sim.burst_age = (float)(now - plugin.burst_started) * 0.001f;
        snapshot.sim.burst_active = plugin.burst_active && snapshot.sim.burst_age < 1.35f &&
                                    plugin.burst_handle == handle;
        snapshot.sim.burst_is_levelup = plugin.burst_is_levelup;
        uint32_t flags;
        memcpy(&flags, (const char *)info + DME_INFO_FLAGS_OFFSET, sizeof(flags));
        snapshot.has_vfx_bright = true;
        snapshot.vfx_bright_scale = ads_config_vfx_bright_pct_get() / 100.f;
        snapshot.pbr.has_brightness = true;
        snapshot.pbr.dark_bright_scale = ads_config_dark_bright_pct_get() / 100.f;
        snapshot.pbr.vfx_bright_scale = snapshot.vfx_bright_scale;
        if (!(flags & 0x80))
            fill_pbr(&snapshot.pbr, model, studiohdr, draw_bones, now, snapshot.device_generation);
    }
    unlock_plugin();
    if (!submit || (snapshot.material_only && !snapshot.pbr.active))
        return;

    typedef void (SDK_THISCALL *Flush)(void *, bool);
    PtrMethod context = METHOD(PtrMethod, materials, MATSYS080_GetRenderContext);
    void *ctx = context ? context(materials) : NULL;
    GetMatrix matrix = METHOD(GetMatrix, ctx, MATCTX_GetMatrix_VMatrix);
    Flush flush = METHOD(Flush, ctx, MATCTX_Flush);
    PtrMethod get_queue = METHOD(PtrMethod, ctx, MATCTX_GetCallQueue);
    IntMethod release = METHOD(IntMethod, ctx, MATCTX_Release);
    if (matrix && flush && get_queue && release) {
        if (corr.valid && corr.has_projection) {
            memcpy(snapshot.view, corr.view, sizeof(snapshot.view));
            memcpy(snapshot.projection, corr.projection, sizeof(snapshot.projection));
        } else {
            matrix(ctx, MATERIAL_VIEW, snapshot.view);
            matrix(ctx, MATERIAL_PROJECTION, snapshot.projection);
        }
        for (unsigned i = 0; i < 3; ++i) {
            snapshot.sim.cam_origin[i] = -(snapshot.view[i] * snapshot.view[3] +
                snapshot.view[4 + i] * snapshot.view[7] + snapshot.view[8 + i] * snapshot.view[11]);
            snapshot.sim.cam_forward[i] = -snapshot.view[8 + i];
        }
        const bool r99 = snapshot.pbr.r99;
        if ((r99 || snapshot.pbr.skin_variant==0) && snapshot.pbr.active && !snapshot.pbr.world) {
            // Retail x86 returns Vector via caller-provided storage. Only
            // use contexts validated in verify_sdk, not an unknown wrapper.
            typedef float *(SDK_THISCALL *ToneScale)(void *,float *);
            ToneScale get_scale=METHOD(ToneScale,ctx,MATCTX_GetToneMappingScaleLinear);
            const uintptr_t module=(uintptr_t)GetModuleHandleW(L"materialsystem.dll");
            const uintptr_t entry=(uintptr_t)get_scale-module;
            float rgb[3]={0};
            if (module && get_scale && (entry==0x2AE00 || entry==0x14B60))
                get_scale(ctx,rgb);
            snapshot.pbr.vm_camera_scale=r99_exposure_scalar(rgb);
            static _Thread_local ULONGLONG next_trace;
            if (verbose_log && GetTickCount64()>=next_trace) {
                next_trace=GetTickCount64()+500;
                log_line("%sExposure rgb=%.5f,%.5f,%.5f E=%.5f skin=%u scalar=%.2f", r99?"R99":"RT03",
                    rgb[0],rgb[1],rgb[2],snapshot.pbr.vm_camera_scale,
                    snapshot.pbr.skin_variant,snapshot.pbr.main_tint_scale);
            }
        }
        const bool want_shell = need_shell && snapshot.pbr.active && !snapshot.pbr.world;
        const bool want_muzzle = snapshot.sim.muzzle_active || (r99 && need_r99_muzzle);
        unsigned bound = 0;
        VfxAttachPose shell_pose={0};
        const bool bone_path = resolve_attachments_from_bones(studiohdr, draw_bones,
            r99 ? NULL : snapshot.sim.attachments, &bound, r99 ? NULL : &snapshot.sim.base_pose,
            !r99 || want_muzzle ? &snapshot.sim.muzzle_pose : NULL,
            !r99 || want_shell ? &shell_pose : NULL);
        if (!r99) snapshot.used_bones = bone_path && (bound > 0 || snapshot.sim.base_pose.valid);
        if ((want_shell && !shell_pose.valid) || (!r99 && (!bone_path || !snapshot.sim.base_pose.valid)) ||
            (want_muzzle && !snapshot.sim.muzzle_pose.valid)) {
            AttachmentMatrix attachment = METHOD(AttachmentMatrix, renderable, RENDERABLE_GetAttachmentMatrix);
            if (attachment) {
                LookupAttachment lookup = METHOD(LookupAttachment, renderable, RENDERABLE_LookupAttachment);
                if (!r99 && !bone_path) {
                    for (unsigned i = 0; lookup && i < ATTACHMENT_COUNT; ++i) {
                        VfxAttachPose *pose = &snapshot.sim.attachments[i];
                        const int index = lookup(renderable, attachment_names[i]);
                        pose->valid = index > 0 && attachment(renderable, index, pose->mat);
                        bound += pose->valid;
                    }
                }
                if (!r99 && !snapshot.sim.base_pose.valid) {
                    float core[3][4];
                    const bool nested = in_internal_attach_query;
                    in_internal_attach_query = true;
                    const bool got_core = evo_core_attach > 0 && attachment(renderable, evo_core_attach, core);
                    in_internal_attach_query = nested;
                    if (got_core) {
                        Matrix3x4 fixed_core;
                        if (corr.valid)
                            ads_apply_bone_lock(corr.world_corr, &core, &fixed_core, 1);
                        base_from_core(corr.valid ? fixed_core : core, &snapshot.sim.base_pose);
                    }
                }
                if (want_shell && !shell_pose.valid && lookup) {
                    const int shell_idx = lookup(renderable, "shell");
                    float m[3][4];
                    const bool nested = in_internal_attach_query;
                    in_internal_attach_query = true;
                    const bool got_m = shell_idx > 0 && attachment(renderable, shell_idx, m);
                    in_internal_attach_query = nested;
                    if (got_m) {
                        if (corr.valid)
                            ads_apply_bone_lock(corr.world_corr, &m, &shell_pose.mat, 1);
                        else
                            memcpy(shell_pose.mat, m, sizeof(m));
                        shell_pose.valid = finite_pose(shell_pose.mat);
                    }
                }
                if (want_muzzle && !snapshot.sim.muzzle_pose.valid && lookup) {
                    const int muzzle_idx = lookup(renderable, "muzzle_flash");
                    float m[3][4];
                    const bool nested = in_internal_attach_query;
                    in_internal_attach_query = true;
                    const bool got_m = muzzle_idx > 0 && attachment(renderable, muzzle_idx, m);
                    in_internal_attach_query = nested;
                    if (got_m) {
                        if (corr.valid)
                            ads_apply_bone_lock(corr.world_corr, &m, &snapshot.sim.muzzle_pose.mat, 1);
                        else
                            memcpy(snapshot.sim.muzzle_pose.mat, m, sizeof(m));
                        snapshot.sim.muzzle_pose.valid = finite_pose(snapshot.sim.muzzle_pose.mat);
                    }
                }
            }
        }
        // Advance on the producer before copying the snapshot into the render queue.
        lock_plugin();
        const bool current = epoch == plugin.ads_bone_epoch && vm == plugin.active_ak47_vm &&
            model == plugin.active_model &&
            handle == plugin.active_vm_handle && weapon == plugin.ads_weapon &&
            use_d3d9_vfx() && plugin.d3d9_was_active && !plugin.map_transitioning;
        if(current && snapshot.pbr.active && !snapshot.pbr.world && !plugin.shoulder) {
            const uint64_t shell_now_us = shell_clock_us();
            if(shell_eject_pool.pending && shell_pose.valid) {
                if(r99) shell_eject_spawn_r99(&shell_eject_pool,shell_pose.mat,shell_now_us);
                else shell_eject_spawn(&shell_eject_pool,shell_pose.mat,shell_now_us);
            }
            for(unsigned i=0;i<SHELL_EJECT_MAX;i++)
                if(shell_eject_sample(&shell_eject_pool.items[i],shell_now_us,&snapshot.pbr.shells[snapshot.pbr.shell_count]))
                    ++snapshot.pbr.shell_count;
            if(r99) {
                if(r99_muzzle_pool.pending && snapshot.sim.muzzle_pose.valid)
                    r99_muzzle_spawn(&r99_muzzle_pool,snapshot.sim.muzzle_pose.mat,shell_eject_pool.player,shell_now_us);
                r99_muzzle_sample(&r99_muzzle_pool,shell_now_us,&snapshot.sim);
            }
        }
        if (!r99 && current && now >= plugin.last_drift_ms) {
            const float dt = plugin.last_drift_ms ? (float)(now - plugin.last_drift_ms) * 0.001f : 0;
            vfx_drift_tick(&plugin.drift_pool, &snapshot.sim, dt);
            plugin.last_drift_ms = snapshot.sim.base_pose.valid ? now : 0;
        }
        unlock_plugin();
        if (current && (snapshot.pbr.active || bound || snapshot.sim.base_pose.valid ||
                        (snapshot.sim.muzzle_active && snapshot.sim.muzzle_pose.valid))) {
            flush(ctx, false);
            void *queue = get_queue(ctx);
            if (!queue || vslot(queue, CALLQUEUE_QueueFunctorInternal))
                vfx_d3d9_submit_frame(&snapshot, queue);
            else
                vfx_d3d9_report_failure(D3DERR_INVALIDCALL);
        } else if (current) {
            vfx_d3d9_report_failure(D3DERR_INVALIDCALL);
        }
    } else {
        vfx_d3d9_report_failure(D3DERR_INVALIDCALL);
    }
    if (release)
        release(ctx);
}

// One coherent gameplay sample per tick. Never hold world_lock across engine calls.
static void publish_world(void)
{
    if(!plugin.materials || plugin.map_transitioning || plugin.evo.stage>EVO_MAX_STAGE) {
        clear_world();
        return;
    }
    const ULONGLONG now=GetTickCount64();
    WorldFrame f={0};
    f.materials=plugin.materials;
    f.r99_metal=r99_config.metal_pct/100.f;
    f.r99_gloss=r99_config.gloss_pct/100.f;
    const bool previous=ads_select_r99(true);
    f.r99_dark=ads_config_dark_bright_pct_get()/100.f;
    f.r99_vfx_bright=ads_config_vfx_bright_pct_get()*(1.2f/100.f);
    const int r99_threat_mode = ads_config_threat_mode_get();
    ads_select_r99(previous);
    f.r99_optic=(uint8_t)r99_config.optic;
    f.r99_emissive=r99_evo_emissive_scalar_skin(&r99_evo_rt.evo, &r99_evo_rt.panels,r99_evo_rt.fx.skin);
    r99_vfx_snapshot(&r99_evo_rt.fx,true,0,&f.r99_fx);
    f.stage=plugin.evo.stage;
    if(!plugin.vfx_clock_started) {
        plugin.vfx_clock_start=now;
        plugin.vfx_clock_started=true;
    }
    f.start=plugin.vfx_clock_start;
    f.burst=plugin.burst_started;
    f.active=plugin.burst_active;
    f.levelup=plugin.burst_is_levelup;
    memcpy(f.poses,plugin.evo.vent_poses,sizeof(f.poses));
    f.pbr.has_brightness=true;
    f.pbr.dark_bright_scale=ads_config_dark_bright_pct_get()/100.f;
    f.pbr.vfx_bright_scale=ads_config_vfx_bright_pct_get()/100.f;
    fill_evo_material(&f.pbr,PBR_SKINS,now,&world_flow);
    AcquireSRWLockExclusive(&world_lock);
    // Publish the material selector and its particle snapshot under the same lock.
    atomic_store_explicit(&r99_world_skin,r99_evo_rt.fx.skin,memory_order_relaxed);
    memcpy(&world_frame,&f,offsetof(WorldFrame,r99_fx));
    r99_copy_fx(&world_frame.r99_fx,&f.r99_fx);
    ReleaseSRWLockExclusive(&world_lock);

    const bool th_on = active_r99 && r99_config.optic == 2 && r99_threat_mode != R99_THREAT_OFF &&
        plugin.ads.eased > 0.18f && !plugin.shoulder && plugin.camera_valid &&
        plugin.materials && plugin.entities && r99_pbr_has_cro() && !plugin.map_transitioning;
    AcquireSRWLockExclusive(&threat_lock);
    threat_cap.frame_id++;
    if (th_on) {
        const float pitch = plugin.cam_angles[0] * (3.14159265f / 180.f);
        const float yaw = plugin.cam_angles[1] * (3.14159265f / 180.f);
        const float cp = cosf(pitch);
        threat_cap.materials = plugin.materials;
        threat_cap.entities = plugin.entities;
        threat_cap.client_base = (uintptr_t)plugin.client_module;
        threat_cap.mode = r99_threat_mode;
        threat_cap.team_off = plugin.net.team;
        threat_cap.life_off = plugin.net.life_state;
        threat_cap.ghost_off = plugin.net.is_ghost;
        memcpy(threat_cap.cam_origin, plugin.cam_origin, sizeof(threat_cap.cam_origin));
        threat_cap.cam_forward[0] = cp * cosf(yaw);
        threat_cap.cam_forward[1] = cp * sinf(yaw);
        threat_cap.cam_forward[2] = -sinf(pitch);
    } else {
        threat_cap.mode = R99_THREAT_OFF;
    }
    atomic_store_explicit(&threat_draws, 0, memory_order_relaxed);
    atomic_store_explicit(&threat_active, th_on ? r99_threat_mode : 0, memory_order_release);
    ReleaseSRWLockExclusive(&threat_lock);

    if (th_on && verbose_log) {
        static ULONGLONG last_th_log = 0;
        static unsigned last_th_calls = 0;
        const unsigned calls = atomic_load_explicit(&th_diag_calls, memory_order_relaxed);
        if ((now - last_th_log >= 8000 || !last_th_log) && calls != last_th_calls) {
            unsigned bok = 0, bskip = 0, berr = 0, ldraw = 0, lth = 0;
            r99_pbr_threat_diag(&bok, &bskip, &berr, &ldraw, &lth);
            log_line("R99ThreatDiag mode=%d calls=%u flags=%u cone=%u match=%u sub=%u begin=%u skip_sz=%u err=%u lens=%u/%u",
                     r99_threat_mode, calls,
                     atomic_load_explicit(&th_diag_flags, memory_order_relaxed),
                     atomic_load_explicit(&th_diag_cone, memory_order_relaxed),
                     atomic_load_explicit(&th_diag_matched, memory_order_relaxed),
                     atomic_load_explicit(&th_diag_sub, memory_order_relaxed),
                     bok, bskip, berr, lth, ldraw);
            last_th_log = now;
            last_th_calls = calls;
        }
    }
}

// Positions in the KMAT bind space are already local to ValveBiped.weapon_bone.
// Preserve the engine's animated, merged or dropped root. No entity or bone writes.
static bool world_pose(VfxFrameSnapshot *snap, const Matrix3x4 root, const float poses[EVO_VENT_COUNT])
{
    if (!finite_pose(root)) return false;
    for (unsigned i=0;i<3;i++) {
        float n=0;
        for (unsigned j=0;j<3;j++) n+=root[i][j]*root[i][j];
        if (n<.25f || n>4.f || fabsf(root[i][3])>65536.f) return false;
    }
    PBRFrameSnapshot *s=&snap->pbr;
    s->world=true;
    s->bone_count=sizeof(world_bones)/sizeof(*world_bones);
    for(unsigned i=0;i<s->bone_count;i++) memcpy(s->bones[i],root,sizeof(Matrix3x4));
    for(unsigned i=0;i<EVO_VENT_COUNT;i++) {
        if(!isfinite(poses[i]) || poses[i]<0 || poses[i]>1) return false;
        for(unsigned r=0;r<3;r++)
            for(unsigned j=0;j<3;j++)
                s->bones[world_motion[i].bone][r][3]+=root[r][j]*world_motion[i].delta[j]*poses[i];
    }
    memcpy(snap->sim.base_pose.mat,root,sizeof(Matrix3x4));
    snap->sim.base_pose.valid=snap->used_bones=true;
    for(unsigned i=0;i<VFX_ATTACHMENT_COUNT;i++) {
        VfxAttachPose *a=&snap->sim.attachments[i];
        ads_apply_bone_lock(s->bones[world_fx[i].bone], &world_fx[i].local, &a->mat, 1);
        a->valid=true;
    }
    return true;
}

static bool world_camera(VfxFrameSnapshot *s)
{
    for(unsigned i=0;i<16;i++)
        if(!isfinite(s->view[i]) || !isfinite(s->projection[i])) return false;
    if(fabsf(s->projection[0])<.01f || fabsf(s->projection[5])<.01f ||
       fabsf(s->projection[14])<.01f || fabsf(s->projection[15])>.01f) return false;
    float dist=0;
    for(unsigned i=0;i<3;i++) {
        s->sim.cam_origin[i]=-(s->view[i]*s->view[3]+s->view[4+i]*s->view[7]+s->view[8+i]*s->view[11]);
        s->sim.cam_forward[i]=-s->view[8+i];
        const float d=s->sim.base_pose.mat[i][3]-s->sim.cam_origin[i];
        dist+=d*d;
    }
    s->material_only=dist>768.f*768.f;
    return isfinite(dist);
}

static bool world_state(VfxFrameSnapshot *s, const Matrix3x4 root, ULONGLONG now, void **materials)
{
    AcquireSRWLockShared(&world_lock);
    WorldFrame f;
    memcpy(&f,&world_frame,offsetof(WorldFrame,r99_fx));
    ReleaseSRWLockShared(&world_lock);
    *materials=f.materials;
    if(!f.materials) return false;
    s->pbr=f.pbr;
    if(!world_pose(s,root,f.poses)) return false;
    s->sim.time_sec=(float)((now>=f.start?now-f.start:0)%4096000)*.001f;
    s->sim.stage=f.stage;
    s->sim.burst_age=f.active && now>=f.burst ? (float)(now-f.burst)*.001f : 2.f;
    s->sim.burst_active=s->sim.burst_age<1.35f;
    s->sim.burst_is_levelup=f.levelup;
    s->has_vfx_bright=true;
    s->vfx_bright_scale=s->pbr.vfx_bright_scale;
    s->sim.skin_variant=s->pbr.skin_variant;
    s->pbr.draw_iron_sight=true;
    s->pbr.active=true;
    return true;
}

static bool world_color_pass(uint32_t flags,bool r99)
{
    if(!(flags&STUDIO_RENDER_FLAG) || (flags&STUDIO_SKIP_DEPTH_MASK)) return false;
    // model_types.h: STUDIO_NOSHADOWS (0x80) is not a depth pass.
    // Do not take over outlines. Keep the Flatline pass policy unchanged.
    return !(flags & (r99 ? 0x800u : 0x80u));
}

// Only this exact one-bone MDL has a rigid, single-frame idle. If no
// custom palette is supplied, compose model-to-world with its bind root.
static bool r99_model_root(const Matrix3x4 *transform,Matrix3x4 root)
{
    if(!memory_access(transform,sizeof(*transform),false) || !finite_pose(*transform)) return false;
    const Matrix3x4 bind={{1,0,0,0},{0,0,-1,0},{0,1,0,-.012386739f}};
    for(unsigned i=0;i<3;i++) {
        const float *row=(*transform)[i];
        float n=row[0]*row[0]+row[1]*row[1]+row[2]*row[2];
        if(n<.25f || n>4.f || fabsf(row[3])>65536.f) return false;
    }
    Matrix3x4 composed;
    ads_apply_bone_lock(*transform,&bind,&composed,1);
    memcpy(root,composed,sizeof(composed));
    return finite_pose(root);
}

static bool r99_rigid_root(const void *state,Matrix3x4 root)
{
    const Matrix3x4 *transform;
    memcpy(&transform,(const char *)state+3*sizeof(void *),sizeof(transform));
    return r99_model_root(transform,root);
}

static __attribute__((noinline)) bool submit_world_frame(const void *bones,bool r99);

static bool submit_world(const FlatlineDrawInfo *info, const void *bones, bool r99)
{
    uint32_t flags;
    memcpy(&flags,info->prefix+DME_INFO_FLAGS_OFFSET,sizeof(flags));
    if(!world_color_pass(flags,r99)) {
        if(r99) rw_mark(flags&STUDIO_SKIP_DEPTH_MASK ? RW_DEPTH : flags&0x800u ? RW_OUTLINE : RW_OTHER);
        if(r99 && !(atomic_load_explicit(&rw_path,memory_order_relaxed)&RW_MAIN))
            atomic_store_explicit(&rw_flags,flags,memory_order_relaxed);
        return false;
    }
    if(r99) {
        rw_mark(RW_MAIN | (flags&0x80u ? RW_NOSHADOW : 0));
        atomic_store_explicit(&rw_flags,flags,memory_order_relaxed);
    } else atomic_fetch_or_explicit(&world_diag,bones?3u:1u,memory_order_relaxed);
    return submit_world_frame(bones,r99);
}

static __attribute__((noinline)) bool submit_world_frame(const void *bones,bool r99)
{
    if(!bones || !vfx_d3d9_is_ready() || !memory_access(bones,sizeof(Matrix3x4),false)) return false;
    const PBRD3D9Stats stats=pbr_d3d9_get_stats();
    if(!r99 && (!stats.ready || !stats.world_ready || stats.failed || stats.skin_count!=PBR_SKINS)) return false;
    VfxFrameSnapshot s={0};
    if(!vfx_d3d9_prepare_snapshot(&s)) return false;
    void *materials=NULL;
    if(r99) {
        AcquireSRWLockShared(&world_lock);
        rw_mark(RW_ROOT);
        materials=world_frame.materials;
        s.pbr.has_brightness=true;
        s.pbr.metal_scale=world_frame.r99_metal;
        s.pbr.gloss_scale=world_frame.r99_gloss;
        s.pbr.dark_bright_scale=world_frame.r99_dark;
        s.pbr.vfx_bright_scale=world_frame.r99_vfx_bright;
        s.pbr.skin_variant=atomic_load_explicit(&r99_world_skin,memory_order_relaxed);
        s.pbr.main_tint_scale=world_frame.r99_emissive;
        s.pbr.time_sec=world_frame.r99_fx.time;
        r99_copy_fx(&s.r99_fx,&world_frame.r99_fx);
        // Bone 0 already maps def_c_base to (x,-z,y) with the MDL bind offset.
        memcpy(s.sim.base_pose.mat,bones,sizeof(Matrix3x4));
        s.sim.base_pose.valid=finite_pose(s.sim.base_pose.mat);
        const uint8_t woptic = world_frame.r99_optic;
        ReleaseSRWLockShared(&world_lock);
        if(!materials || !s.sim.base_pose.valid || !r99_pbr_pose(&s.pbr,bones,NULL,true,woptic)) return false;
        rw_mark(RW_POSE);
    } else if(!world_state(&s,*(const Matrix3x4 *)bones,GetTickCount64(),&materials)) return false;
    typedef void (SDK_THISCALL *Flush)(void *, bool);
    PtrMethod context=METHOD(PtrMethod,materials,MATSYS080_GetRenderContext);
    void *ctx=context?context(materials):NULL;
    GetMatrix matrix=METHOD(GetMatrix,ctx,MATCTX_GetMatrix_VMatrix);
    Flush flush=METHOD(Flush,ctx,MATCTX_Flush);
    PtrMethod get_queue=METHOD(PtrMethod,ctx,MATCTX_GetCallQueue);
    IntMethod release=METHOD(IntMethod,ctx,MATCTX_Release);
    bool submitted=false;
    if(matrix && flush && get_queue && release) {
        matrix(ctx,MATERIAL_VIEW,s.view);
        matrix(ctx,MATERIAL_PROJECTION,s.projection);
        if(world_camera(&s)) {
            if(r99) rw_mark(RW_CAMERA);
            if(r99 && s.material_only) s.r99_fx.count=s.r99_fx.sprites.count=0;
            flush(ctx,false);
            void *queue=get_queue(ctx);
            if(!queue || vslot(queue,CALLQUEUE_QueueFunctorInternal))
                submitted=vfx_d3d9_submit_frame(&s,queue);
        }
    }
    if(release) release(ctx);
    if(submitted && r99) rw_mark(RW_SUBMIT);
    else if(submitted) atomic_fetch_or_explicit(&world_diag,4,memory_order_relaxed);
    return submitted;
}

static bool flatline_world_draw(const void *state, const void *info, FlatlineDrawInfo *out)
{
    if (!state || !info) return false;
    const unsigned char *hdr;
    memcpy(&hdr, (const char *)state + DME_STATE_STUDIOHDR_OFFSET, sizeof(hdr));
    // Fast reject before the memory probe on unrelated draws.
    if (!hdr || memcmp(hdr+8,"\x02\xc8\x47\xf9",4) || !flatline_model_match(hdr,true)) return false;
    const unsigned skin = atomic_load_explicit(&world_skin, memory_order_relaxed);
    if (skin >= PBR_SKINS) return false;
    memcpy(out, info, sizeof(*out));
    out->skin = (int)skin;
    return true;
}

static bool threat_entity_matches(const ThreatCapture *tc, int ent_idx)
{
    if (ent_idx <= 0 || ent_idx > 2047 || !tc->entities)
        return false;
    PtrOfInt get_net = METHOD(PtrOfInt, tc->entities, ENTS_GetClientNetworkable);
    void *net = get_net ? get_net(tc->entities, ent_idx) : NULL;
    typedef const ClientClass *(SDK_THISCALL *GetClass)(void *);
    GetClass get_cls = METHOD(GetClass, net, NETWORKABLE_GetClientClass);
    const ClientClass *cls = get_cls ? get_cls(net) : NULL;
    if (!memory_access(cls, sizeof(*cls), false) || !cls->m_pNetworkName ||
        !memory_access(cls->m_pNetworkName, sizeof("CTerrorPlayer"), false))
        return false;
    if (!strcmp(cls->m_pNetworkName, "Infected"))
        return tc->mode == R99_THREAT_ALL;
    if (!strcmp(cls->m_pNetworkName, "Witch") || !strcmp(cls->m_pNetworkName, "Hunter") ||
        !strcmp(cls->m_pNetworkName, "Boomer") || !strcmp(cls->m_pNetworkName, "Smoker") ||
        !strcmp(cls->m_pNetworkName, "Tank") || !strcmp(cls->m_pNetworkName, "Charger") ||
        !strcmp(cls->m_pNetworkName, "Jockey") || !strcmp(cls->m_pNetworkName, "Spitter"))
        return true;
    if (!strcmp(cls->m_pNetworkName, "CTerrorPlayer")) {
        PtrOfInt get_ent = METHOD(PtrOfInt, tc->entities, ENTS_GetClientEntity);
        void *ent = get_ent ? get_ent(tc->entities, ent_idx) : NULL;
        int team = 0;
        unsigned char life = 1;
        if (!ent || !read_netvar(ent, tc->team_off, &team, sizeof(team)) || team != 3)
            return false;
        if (tc->life_off > 0 && (!read_netvar(ent, tc->life_off, &life, sizeof(life)) || life != 0))
            return false;
        if (tc->ghost_off > 0) {
            unsigned char ghost = 0;
            if (read_netvar(ent, tc->ghost_off, &ghost, sizeof(ghost)) && ghost)
                return false;
        }
        return true;
    }
    return false;
}

static __attribute__((noinline)) void maybe_capture_threat(void *self, const void *state,
                                                           const void *info, void *bones,
                                                           DrawModelExecuteFn original)
{
    static bool in_threat = false;
    if (in_threat) return;
    atomic_fetch_add_explicit(&th_diag_calls, 1, memory_order_relaxed);
    if (atomic_load_explicit(&threat_draws, memory_order_relaxed) >= 96) return;
    uint32_t flags = 0;
    int ent_idx = 0;
    memcpy(&flags, (const char *)info + DME_INFO_FLAGS_OFFSET, sizeof(flags));
    memcpy(&ent_idx, (const char *)info + 0x30, sizeof(ent_idx));
    // Skip shadow/SSAO depth passes and glow outline passes (0x800), but allow STUDIO_NOSHADOWS (0x80).
    if (!(flags & STUDIO_RENDER_FLAG) || (flags & (STUDIO_SKIP_DEPTH_MASK | 0x800u))) return;
    if (ent_idx <= 0 || ent_idx > 2047 || !memory_access(bones, sizeof(Matrix3x4), false)) return;
    atomic_fetch_add_explicit(&th_diag_flags, 1, memory_order_relaxed);

    AcquireSRWLockShared(&threat_lock);
    ThreatCapture tc = threat_cap;
    ReleaseSRWLockShared(&threat_lock);
    if (!tc.mode || !tc.materials || !tc.entities) return;

    // Fast central cone cull around ADS sight line to keep horde draw calls low.
    const float (*m)[4] = (const float (*)[4])bones;
    const float dx = m[0][3] - tc.cam_origin[0];
    const float dy = m[1][3] - tc.cam_origin[1];
    const float dz = m[2][3] - tc.cam_origin[2];
    const float fwd = dx * tc.cam_forward[0] + dy * tc.cam_forward[1] + dz * tc.cam_forward[2];
    if (!isfinite(fwd) || fwd < 4.f || fwd > 3200.f) return;
    const float lat2 = (dx * dx + dy * dy + dz * dz) - fwd * fwd;
    const float max_lat = fwd * 0.55f + 80.f;
    if (lat2 > max_lat * max_lat) return;
    atomic_fetch_add_explicit(&th_diag_cone, 1, memory_order_relaxed);

    if (!threat_entity_matches(&tc, ent_idx)) return;
    atomic_fetch_add_explicit(&th_diag_matched, 1, memory_order_relaxed);

    typedef void (SDK_THISCALL *FlushFn)(void *, bool);
    PtrMethod get_ctx = METHOD(PtrMethod, tc.materials, MATSYS080_GetRenderContext);
    void *ctx = get_ctx ? get_ctx(tc.materials) : NULL;
    FlushFn flush = METHOD(FlushFn, ctx, MATCTX_Flush);
    PtrMethod get_queue = METHOD(PtrMethod, ctx, MATCTX_GetCallQueue);
    IntMethod release = METHOD(IntMethod, ctx, MATCTX_Release);
    if (flush && get_queue && release) {
        flush(ctx, false);
        void *queue = get_queue(ctx);
        if ((!queue || vslot(queue, CALLQUEUE_QueueFunctorInternal)) &&
            vfx_d3d9_submit_threat(true, tc.frame_id, queue)) {
            // Re-draw with the entity's exact native shader for bit-exact Z invariance
            // against Pass 1, overwriting the neon-magenta sentinel only on unoccluded pixels.
            in_threat = true;
            original(self, state, info, bones);
            in_threat = false;
            flush(ctx, false);
            vfx_d3d9_submit_threat(false, tc.frame_id, queue);
            atomic_fetch_add_explicit(&threat_draws, 1, memory_order_relaxed);
            atomic_fetch_add_explicit(&th_diag_sub, 1, memory_order_relaxed);
        }
    }
    if (release) release(ctx);
}

typedef struct {
    const void *studiohdr;
    const void *hwdata;
    void *instance_data;
    int count;
} StudioModelArray2Entry;
_Static_assert(sizeof(StudioModelArray2Entry) == 16, "Retail StudioModelArray2Entry");

typedef void (SDK_THISCALL *DrawModelArray2Fn)(void *, const void *, int, StudioModelArray2Entry *, int, int);

typedef struct {
    int flashlight_count;
    const void *flashlights;
    const void *studiohdr;
    const void *hwdata;
} StudioModelArrayInfo;
_Static_assert(sizeof(StudioModelArrayInfo) == 16, "Retail StudioModelArrayInfo");
typedef void (SDK_THISCALL *DrawModelArrayFn)(void *, const StudioModelArrayInfo *, int, void *, int, int);

static bool threat_hdr_matches(const void *hdr, int mode)
{
    if (!hdr || !memory_access(hdr, 76, false) || memcmp(hdr, "IDST", 4) != 0)
        return false;
    char name[65];
    const unsigned char *raw = (const unsigned char *)hdr + 12;
    unsigned n = 0;
    for (; n < 64 && raw[n]; ++n) {
        unsigned char ch = raw[n];
        if (ch == '\\') ch = '/';
        else if (ch >= 'A' && ch <= 'Z') ch = (unsigned char)(ch + ('a' - 'A'));
        name[n] = (char)ch;
    }
    name[n] = '\0';
    const char *p = name;
    if (!strncmp(p, "models/", 7)) p += 7;
    if (strncmp(p, "infected/", 9) != 0)
        return false;
    if (strstr(p, "gibs") || strstr(p, "limbs") || strstr(p, "anim_") ||
        strstr(p, "smoker_tongue") || strstr(p, "ragdoll"))
        return false;
    if (!strncmp(p + 9, "common_", 7))
        return mode == R99_THREAT_ALL;
    return true;
}

static bool threat_array_entry_matches(const ThreatCapture *tc, const StudioModelArray2Entry *e, int stride)
{
    if (!e || !e->studiohdr || !e->instance_data || e->count <= 0)
        return false;
    // Retail L4D2 C_BaseAnimating IClientModelRenderable subobject sits at +0x638
    // and is stored at StudioArrayInstanceData_t +0x4C (stride 0x60).
    if (stride >= 0x60 && tc->client_base && memory_access((const char *)e->instance_data + 0x4C, sizeof(void *), false)) {
        void *pmr = NULL;
        memcpy(&pmr, (const char *)e->instance_data + 0x4C, sizeof(pmr));
        if (pmr && memory_access(pmr, sizeof(uintptr_t), false)) {
            uintptr_t vt = 0;
            memcpy(&vt, pmr, sizeof(vt));
            const uintptr_t rva = vt >= tc->client_base ? vt - tc->client_base : 0;
            if (rva == 0x54207Cu) // C_ClientRagdoll: never highlight corpses
                return false;
            if (rva == 0x60BB28u) // C_Infected (including custom Workshop skins)
                return tc->mode == R99_THREAT_ALL;
            if (rva == 0x60C520u) // C_Witch
                return true;
            if (rva == 0x5B6390u) { // C_TerrorPlayer: check team == 3, alive, non-ghost
                const char *ent = (const char *)pmr - 0x638;
                int team = 0;
                unsigned char life = 1, ghost = 0;
                if (!read_netvar(ent, tc->team_off, &team, sizeof(team)) || team != 3)
                    return false;
                if (tc->life_off > 0 && (!read_netvar(ent, tc->life_off, &life, sizeof(life)) || life != 0))
                    return false;
                if (tc->ghost_off > 0 && read_netvar(ent, tc->ghost_off, &ghost, sizeof(ghost)) && ghost)
                    return false;
                return true;
            }
        }
    }
    return threat_hdr_matches(e->studiohdr, tc->mode);
}

static void native_array(void *self, const void *pInfo, int count,
                                              StudioModelArray2Entry *pModelData, int stride, int flags)
{
    static bool in_array_threat = false;
    const DrawModelArray2Fn original =
        (DrawModelArray2Fn)atomic_load_explicit(&plugin.studio_array_original, memory_order_acquire);
    if (!original) return;
    original(self, pInfo, count, pModelData, stride, flags);
    if (in_array_threat || !atomic_load_explicit(&threat_active, memory_order_relaxed))
        return;
    if (!pInfo || !pModelData || count <= 0 || count > 4096 || stride < 0x50)
        return;
    atomic_fetch_add_explicit(&th_diag_calls, (unsigned)count, memory_order_relaxed);
    if (!(flags & STUDIO_RENDER_FLAG) || (flags & (STUDIO_SKIP_DEPTH_MASK | 0x800)))
        return;
    atomic_fetch_add_explicit(&th_diag_flags, (unsigned)count, memory_order_relaxed);

    AcquireSRWLockShared(&threat_lock);
    ThreatCapture tc = threat_cap;
    ReleaseSRWLockShared(&threat_lock);
    if (!tc.mode || !tc.materials)
        return;
    if (!memory_access(pModelData, (size_t)count * sizeof(*pModelData), false))
        return;

    StudioModelArray2Entry filtered[64];
    int fcount = 0;
    for (int i = 0; i < count && fcount < 64; ++i) {
        if (threat_array_entry_matches(&tc, &pModelData[i], stride))
            filtered[fcount++] = pModelData[i];
    }
    if (!fcount)
        return;
    atomic_fetch_add_explicit(&th_diag_matched, (unsigned)fcount, memory_order_relaxed);

    typedef void (SDK_THISCALL *FlushFn)(void *, bool);
    PtrMethod get_ctx = METHOD(PtrMethod, tc.materials, MATSYS080_GetRenderContext);
    void *ctx = get_ctx ? get_ctx(tc.materials) : NULL;
    FlushFn flush = METHOD(FlushFn, ctx, MATCTX_Flush);
    PtrMethod get_queue = METHOD(PtrMethod, ctx, MATCTX_GetCallQueue);
    IntMethod release = METHOD(IntMethod, ctx, MATCTX_Release);
    if (flush && get_queue && release) {
        flush(ctx, false);
        void *queue = get_queue(ctx);
        if ((!queue || vslot(queue, CALLQUEUE_QueueFunctorInternal)) &&
            vfx_d3d9_submit_threat(true, tc.frame_id, queue)) {
            in_array_threat = true;
            original(self, pInfo, fcount, filtered, stride, flags);
            in_array_threat = false;
            flush(ctx, false);
            vfx_d3d9_submit_threat(false, tc.frame_id, queue);
            atomic_fetch_add_explicit(&th_diag_sub, 1, memory_order_relaxed);
        }
    }
    if (release) release(ctx);
}

// StudioRender array flags are not ModelRenderInfo flags: 0 = entire,
// 1 = opaque. Do not claim translucent-only, shadow, wire or override work.
static bool r99_array_color(unsigned flags)
{
    return !(flags & ~(1u|4u|8u|16u|32u));
}

// Slot 44 draws one model with a flat instance array, including weapon clones.
static void SDK_THISCALL hook_DrawModelArray(void *self,const StudioModelArrayInfo *info,int count,
                                            void *instances,int stride,int flags)
{
    const DrawModelArrayFn original=(DrawModelArrayFn)atomic_load_explicit(
        &plugin.studio_array1_original,memory_order_acquire);
    if(!original) return;
    if(!info || !instances || count<=0 || count>4096 || stride<0x48) {
        original(self,info,count,instances,stride,flags);
        return;
    }
    const unsigned char *hdr=info->studiohdr;
    if(!hdr || memcmp(hdr+8,"\x9b\x24\xb4\xdf",4) ||
       !memory_access(hdr,R99_WORLD_HEADER_BYTES,false) || !r99_model_match(hdr,true)) {
        original(self,info,count,instances,stride,flags);
        return;
    }
    rw_mark(RW_ARRAY|RW_ARRAY1);
    atomic_store_explicit(&rw_array_flags,(unsigned)flags,memory_order_relaxed);
    atomic_store_explicit(&rw_stride,(unsigned)stride,memory_order_relaxed);
    // Exclude depth overrides and both halves of split draws.
    if(stride!=0x48 || !r99_array_color((unsigned)flags) || (flags&1u)) {
        rw_mark(RW_ARRAY_SKIP);
        original(self,info,count,instances,stride,flags);
        return;
    }
    rw_mark(RW_ARRAY_COLOR);
    if(!info->hwdata || !memory_access(instances,(size_t)count*(size_t)stride,false)) {
        original(self,info,count,instances,stride,flags);
        return;
    }
    unsigned char *data=instances;
    int first=0;
    for(int j=0;j<count;++j) {
        const Matrix3x4 *pose;
        memcpy(&pose,data+(size_t)j*stride+12,sizeof(pose));
        Matrix3x4 root;
        if(!r99_model_root(pose,root)) { rw_mark(RW_BAD_POSE); continue; }
        if(!submit_world_frame(&root,true)) { rw_mark(RW_ARRAY_FAIL); continue; }
        rw_mark(RW_ARRAY_SENT);
        if(j>first) original(self,info,j-first,data+(size_t)first*stride,stride,flags);
        first=j+1;
    }
    if(first<count) original(self,info,count-first,data+(size_t)first*stride,stride,flags);
}

static void SDK_THISCALL hook_DrawModelArray2(void *self,const void *info,int count,
                                              StudioModelArray2Entry *data,int stride,int flags)
{
    if(!info || !data || count<=0 || count>4096 || stride<0x50 ||
       !atomic_load_explicit(&plugin.studio_array_original,memory_order_acquire)) {
        native_array(self,info,count,data,stride,flags);
        return;
    }
    int begin=0;
    for(int i=0;i<count;++i) {
        StudioModelArray2Entry *entry=data+i;
        // Live engine studio headers, as for DrawModelExecute. Reject other
        // model checksums before doing any virtual-memory queries.
        const unsigned char *hdr=entry->studiohdr;
        if(!hdr || memcmp(hdr+8,"\x9b\x24\xb4\xdf",4) ||
           !memory_access(hdr,R99_WORLD_HEADER_BYTES,false) || !r99_model_match(hdr,true)) continue;
        rw_mark(RW_ARRAY);
        atomic_store_explicit(&rw_array_flags,(unsigned)flags,memory_order_relaxed);
        atomic_store_explicit(&rw_stride,(unsigned)stride,memory_order_relaxed);
        if(!r99_array_color((unsigned)flags)) { rw_mark(RW_ARRAY_SKIP); continue; }
        rw_mark(RW_ARRAY_COLOR);
        if(stride!=0x60 || !entry->hwdata || entry->count<1 || entry->count>4096 ||
           !memory_access(entry->instance_data,(size_t)entry->count*stride,false)) continue;
        unsigned char *instances=entry->instance_data;
        int first=0;
        for(int j=0;j<entry->count;++j) {
            // Retail StudioArrayInstance prefix: lod, body, skin, poseToWorld.
            // For this one-bone rigid mesh poseToWorld is model-to-world,
            // not the root matrix supplied by DrawModelExecute.
            const Matrix3x4 *pose;
            memcpy(&pose,instances+(size_t)j*stride+12,sizeof(pose));
            Matrix3x4 root;
            if(!r99_model_root(pose,root)) { rw_mark(RW_BAD_POSE); continue; }
            if(!submit_world_frame(&root,true)) { rw_mark(RW_ARRAY_FAIL); continue; }
            rw_mark(RW_ARRAY_SENT);
            // Never change host descriptors. Forward untouched runs, including
            // failed instances in a mixed entry, exactly once.
            if(i>begin) native_array(self,info,i-begin,data+begin,stride,flags);
            begin=i+1;
            if(j>first) {
                StudioModelArray2Entry run=*entry;
                run.instance_data=instances+(size_t)first*stride;
                run.count=j-first;
                native_array(self,info,1,&run,stride,flags);
            }
            first=j+1;
        }
        if(first && first<entry->count) {
            StudioModelArray2Entry run=*entry;
            run.instance_data=instances+(size_t)first*stride;
            run.count=entry->count-first;
            native_array(self,info,1,&run,stride,flags);
        }
    }
    if(begin<count) native_array(self,info,count-begin,data+begin,stride,flags);
}

static void SDK_THISCALL hook_DrawModelExecute(void *self, const void *state, const void *info, void *bones)
{
    void *const vm_rend = atomic_load_explicit(&plugin.fast_vm_renderable, memory_order_relaxed);
    void *const arms_rend = atomic_load_explicit(&plugin.fast_arms_renderable, memory_order_relaxed);
    if ((vm_rend || arms_rend) && state && info) {
        // The engine supplies live DrawModelState/ModelRenderInfo references.
        void *const state_rend = *(void *const *)((const char *)state + DME_STATE_RENDERABLE_OFFSET);
        if (state_rend && (state_rend == vm_rend || state_rend == arms_rend)) {
            draw_viewmodel_execute(self, state, info, bones);
            return;
        }
    }
    const DrawModelExecuteFn original =
        (DrawModelExecuteFn)atomic_load_explicit(&plugin.draw_original, memory_order_acquire);
    FlatlineDrawInfo local;
    const bool world=flatline_world_draw(state,info,&local);
    if(world && submit_world(&local,bones,false)) return;
    if(!world && state && info) {
        const unsigned char *hdr;
        memcpy(&hdr,(const char *)state+DME_STATE_STUDIOHDR_OFFSET,sizeof(hdr));
        if(hdr && !memcmp(hdr+12,"w_models/weapons/w_smg_a.mdl",sizeof("w_models/weapons/w_smg_a.mdl"))) {
            rw_mark(RW_NAME);
            if(memory_access(hdr,R99_WORLD_HEADER_BYTES,false) && r99_model_match(hdr,true)) {
                rw_mark(RW_MATCH);
                Matrix3x4 rigid;
                const void *palette=bones;
                if(!palette && r99_rigid_root(state,rigid)) {
                    palette=&rigid;
                    rw_mark(RW_RIGID);
                }
                if(submit_world(info,palette,true)) return;
            }
        }
    }
    original(self,state,world ? &local : info,bones);
    if(!world && atomic_load_explicit(&threat_active, memory_order_relaxed) && state && info && bones)
        maybe_capture_threat(self, state, info, bones, original);
}

static void probe_client_mode(void)
{
    if (plugin.client_mode_probed)
        return;
    plugin.client_mode_probed = true;
    const unsigned char *code = (const unsigned char *)vslot(plugin.client, CLIENT016_HudProcessInput);
    static const unsigned char prefix[] = {0x55, 0x8b, 0xec, 0xe8};
    if (memory_access(code, 8, false) && !memcmp(code, prefix, sizeof(prefix))) {
        int32_t relative;
        memcpy(&relative, code + sizeof(prefix), sizeof(relative));
        const void *target = (const void *)((uintptr_t)(code + 8) + (uintptr_t)relative);
        MEMORY_BASIC_INFORMATION info;
        if (executable_address(target) && VirtualQuery(target, &info, sizeof(info)) &&
            info.AllocationBase == (void *)plugin.client_module)
            plugin.get_client_mode = (GetClientModeFn)target;
    }
    if (!plugin.get_client_mode)
        log_line("GetClientMode unavailable: VClient016::HudProcessInput signature mismatch");
}

static bool client_mode_ready(GetClientModeFn fn)
{
    const unsigned char *code = (const unsigned char *)fn;
    if (!memory_access(code, 8, false))
        return false;
    // Retail GetClientMode dereferences this global before CHLClient::Init sets it.
    if (code[0] == 0x8b && code[1] == 0x0d && code[6] == 0x8b && code[7] == 0x01) {
        uint32_t address;
        memcpy(&address, code + 2, sizeof(address));
        if (!memory_access((const void *)(uintptr_t)address, sizeof(void *), false))
            return false;
        void *engine_ptr = *(void *const *)(uintptr_t)address;
        return engine_ptr != NULL;
    }
    return true;
}

static void bind_client_mode(void)
{
    if (plugin.view_hook.slot || !client_mode_ready(plugin.get_client_mode))
        return;
    void *mode = plugin.get_client_mode();
    if (mode && vtable_hook_install(&plugin.view_hook, vtable_of(mode), CLIENTMODE_OverrideView,
                                    (VtableEntry)hook_override_view, NULL))
        log_line("GetClientMode=%p OverrideView hook slot=%u",
                 (void *)plugin.get_client_mode, CLIENTMODE_OverrideView);
}

static bool runtime_ready(void)
{
    return plugin.view_hook.slot && plugin.registered == ALL_EVENTS && plugin.netvars_resolved;
}

static void try_init_runtime(bool defer_client_mode);

static void SDK_THISCALL hook_hud_process_input(void *self, bool active)
{
    lock_plugin();
    HudProcessInputFn original = (HudProcessInputFn)plugin.bootstrap_hook.original;
    try_init_runtime(false);
    if (runtime_ready() && vtable_hook_uninstall(&plugin.bootstrap_hook))
        log_line("bootstrap_hook retired");
    unlock_plugin();
    if (original)
        original(self, active);
}

static void register_events(void)
{
    if (!plugin.events || plugin.registered == ALL_EVENTS)
        return;
    typedef bool (SDK_THISCALL *AddListener)(void *, void *, const char *, bool);
    AddListener add = METHOD(AddListener, plugin.events, EVENTS_AddListener);
    if (!add)
        return;
    for (unsigned i = 0; i < EVENT_COUNT; ++i) {
        const unsigned bit = 1u << i;
        if (plugin.registered & bit)
            continue;
        const bool registered = add(plugin.events, &listener, events[i], false);
        if (registered)
            plugin.registered |= bit;
        if (registered || !(plugin.event_attempts & bit))
            log_line("listener %s registered=%d", events[i], registered);
        plugin.event_attempts |= bit;
    }
}

// Identify the loaded plugin copy when diagnosing duplicate installations.
static void log_plugin_origin(void)
{
    static const char anchor = 0;
    HMODULE self;
    char path[MAX_PATH];
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, &anchor, &self))
        return;
    DWORD len = GetModuleFileNameA(self, path, sizeof(path));
    if (len && len < sizeof(path)) {
        const char *base = strrchr(path, '\\');
        HMODULE by_name = GetModuleHandleA(base ? base + 1 : path);
        log_line("Plugin image=%s attributes=%08lx same_name_match=%d", path, GetFileAttributesA(path), by_name == self);
    }
}

static void try_init_runtime(bool defer_client_mode)
{
    init_config();
    if (!plugin.frame_frequency.QuadPart)
        QueryPerformanceFrequency(&plugin.frame_frequency);
    if (!plugin.engine_module)
        plugin.engine_module = GetModuleHandleW(L"engine.dll");
    if (!plugin.client_module)
        plugin.client_module = GetModuleHandleW(L"client.dll");
    if (plugin.client_module)
        bind_viewmodel_setters(NULL);
    if (!plugin.material_module)
        plugin.material_module = GetModuleHandleW(L"materialsystem.dll");

    if (plugin.engine_module) {
        if (!plugin.engine)
            plugin.engine = bind_interface(plugin.engine_module, "VEngineClient013");
        if (!plugin.events)
            plugin.events = bind_interface(plugin.engine_module, "GAMEEVENTSMANAGER002");
        if (!plugin.models)
            plugin.models = bind_interface(plugin.engine_module, "VModelInfoClient004");
        if (!plugin.model_render)
            plugin.model_render = bind_interface(plugin.engine_module, "VEngineModel016");
        if (!plugin.sound)
            plugin.sound = bind_interface(plugin.engine_module, "IEngineSoundClient003");
        if (!plugin.engine_vgui)
            plugin.engine_vgui = bind_interface(plugin.engine_module, "VEngineVGui001");
    }
    if (plugin.client_module) {
        if (!plugin.client)
            plugin.client = bind_interface(plugin.client_module, "VClient016");
        if (!plugin.entities)
            plugin.entities = bind_interface(plugin.client_module, "VClientEntityList003");
    }
    if (plugin.material_module && !plugin.materials)
        plugin.materials = bind_interface(plugin.material_module, "VMaterialSystem080");
    if (plugin.sound && !audio_rt.sound_emit_hook.slot &&
        vtable_hook_install(&audio_rt.sound_emit_hook, vtable_of(plugin.sound), SOUND_EmitSound,
                            (VtableEntry)hook_EmitSound, &audio_rt.sound_emit_original))
        log_line("EmitSound hook installed slot=%d", SOUND_EmitSound);
    if (!defer_client_mode && !audio_rt.started && audio_rt.sound_emit_hook.slot) {
        audio_rt.started = true;
        audio_rt.started_ms = GetTickCount64();
        audio_rt.init_logged = false;
        flatline_audio_start((FlAudioPreset)ads_config_gunfire_preset_get(), log_line);
    }
    if (plugin.model_render && !plugin.draw_hook.slot &&
        vtable_hook_install(&plugin.draw_hook, vtable_of(plugin.model_render),
                            MODELRENDER_DrawModelExecute, (VtableEntry)hook_DrawModelExecute, &plugin.draw_original)) {
        log_line("DrawModelExecute hook installed slot=%d", MODELRENDER_DrawModelExecute);
    }
    if (!plugin.studiorender_module)
        plugin.studiorender_module = GetModuleHandleW(L"studiorender.dll");
    if (plugin.studiorender_module && !plugin.studio_render)
        plugin.studio_render = bind_interface(plugin.studiorender_module, "VStudioRender026");
    if (plugin.studio_render && !plugin.studio_array_hook.slot &&
        vtable_hook_install(&plugin.studio_array_hook, vtable_of(plugin.studio_render),
                            STUDIORENDER_DrawModelArray2, (VtableEntry)hook_DrawModelArray2, &plugin.studio_array_original)) {
        log_line("DrawModelArray2 hook installed slot=%d", STUDIORENDER_DrawModelArray2);
    }
    if (plugin.studio_render && !plugin.studio_array1_hook.slot &&
        vtable_hook_install(&plugin.studio_array1_hook, vtable_of(plugin.studio_render),
                            STUDIORENDER_DrawModelArray, (VtableEntry)hook_DrawModelArray, &plugin.studio_array1_original)) {
        log_line("DrawModelArray hook installed slot=%d", STUDIORENDER_DrawModelArray);
    }
    if (!plugin.cvar) {
        const HMODULE vstdlib = GetModuleHandleW(L"vstdlib.dll");
        if (vstdlib && (plugin.cvar = bind_interface(vstdlib, "VEngineCvar007")))
            bind_ads_cvars(true);
    }

    if (plugin.client) {
        probe_client_mode();
        if (!plugin.netvars_resolved)
            plugin.netvars_resolved = resolve_netvars();
        if (!defer_client_mode)
            bind_client_mode();
    }
    register_events();
    if (plugin.client && !plugin.bootstrap_hook.slot && !runtime_ready() &&
        vtable_hook_install(&plugin.bootstrap_hook, vtable_of(plugin.client),
                            CLIENT016_HudProcessInput, (VtableEntry)hook_hud_process_input, NULL))
        log_line("bootstrap_hook installed");
}

static void SDK_THISCALL on_module_loaded(void *self, const char *name, uintptr_t handle)
{
    (void)self;
    lock_plugin();
    init_config();
    log_line("OnModuleLoaded name=%s handle=%p", name ? name : "(null)", (void *)handle);

    const bool engine = module_name_matches(name, "engine", "engine.dll");
    const bool client = module_name_matches(name, "client", "client.dll");
    const bool material = module_name_matches(name, "materialsystem", "materialsystem.dll");
    const bool studiorender = module_name_matches(name, "studiorender", "studiorender.dll");
    const bool vstdlib = module_name_matches(name, "vstdlib", "vstdlib.dll");
    const bool changed = handle &&
        ((engine && plugin.engine_module && plugin.engine_module != (HMODULE)handle) ||
         (client && plugin.client_module && plugin.client_module != (HMODULE)handle) ||
         (material && plugin.material_module && plugin.material_module != (HMODULE)handle) ||
         (studiorender && plugin.studiorender_module && plugin.studiorender_module != (HMODULE)handle));
    if (handle) {
        if (engine)
            plugin.engine_module = (HMODULE)handle;
        else if (client)
            plugin.client_module = (HMODULE)handle;
        else if (material)
            plugin.material_module = (HMODULE)handle;
        else if (studiorender)
            plugin.studiorender_module = (HMODULE)handle;
    }
    if (changed)
        rebind_runtime(true);
    else if (engine || client || material || studiorender || vstdlib)
        try_init_runtime(true);
    unlock_plugin();
}

static void SDK_THISCALL on_launch(void *self)
{
    (void)self;
    lock_plugin();
    init_config();
    reset_evo_sound_bags();
    r99_reset_evo_sound_bags();
    log_line("Kanouaya Skin " PLUGIN_VERSION " launch");
    log_line("Flatline skin restored=%d", plugin.config.skin_variant);
    log_plugin_origin();
    try_init_runtime(false);
    unlock_plugin();
}

static bool unbind_runtime(void)
{
    clear_world();
    update_ads_cvars(false, false);
    plugin.active_ak47_vm = NULL;
    plugin.active_model = NULL;
    plugin.evo_core_model = NULL;
    plugin.evo_core_attach = 0;
    plugin.d3d9_was_active = false;
    discard_vfx(true);
    reset_recoil_tracking();
    if (!vfx_d3d9_shutdown())
        log_line("VFX shutdown retained a chained Reset or in-flight callback");
    bool restored = vtable_hook_uninstall(&plugin.bootstrap_hook);
    deactivate_audio();
    audio_rt.mute = audio_rt.volume = NULL;
    audio_rt.retry = 0;
    audio_rt.mute_attempts = 0;
    VtableHook *sound = &audio_rt.sound_emit_hook;
    if ((memory_access(sound->slot, sizeof(VtableEntry), false) && *sound->slot != sound->replacement) ||
        !vtable_hook_uninstall(sound)) {
        HMODULE module;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           (LPCWSTR)(uintptr_t)&hook_EmitSound, &module);
        restored = false;
    }
    // Keep draw_original available to callbacks already entered or chained to us.
    if (memory_access(plugin.draw_hook.slot, sizeof(VtableEntry), false) &&
        *plugin.draw_hook.slot != plugin.draw_hook.replacement) {
        // A hook installed after ours can still forward to this DLL.
        HMODULE module;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           (LPCWSTR)(uintptr_t)&hook_DrawModelExecute, &module);
        restored = false;
    } else if (!vtable_hook_uninstall(&plugin.draw_hook)) {
        restored = false;
    }
    if (memory_access(plugin.studio_array_hook.slot, sizeof(VtableEntry), false) &&
        *plugin.studio_array_hook.slot != plugin.studio_array_hook.replacement) {
        HMODULE module;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           (LPCWSTR)(uintptr_t)&hook_DrawModelArray2, &module);
        restored = false;
    } else if (!vtable_hook_uninstall(&plugin.studio_array_hook)) {
        restored = false;
    }
    if (memory_access(plugin.studio_array1_hook.slot, sizeof(VtableEntry), false) &&
        *plugin.studio_array1_hook.slot != plugin.studio_array1_hook.replacement) {
        HMODULE module;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           (LPCWSTR)(uintptr_t)&hook_DrawModelArray, &module);
        restored = false;
    } else if (!vtable_hook_uninstall(&plugin.studio_array1_hook)) {
        restored = false;
    }
    if (!vtable_hook_uninstall(&plugin.view_hook))
        restored = false;
    for (unsigned i = 0; i < MAX_VIEWMODEL_HOOKS; ++i) {
        if (!vtable_hook_uninstall(&plugin.vm_hooks[i]))
            restored = false;
        if (!vtable_hook_uninstall(&plugin.format_hooks[i]))
            restored = false;
        if (!vtable_hook_uninstall(&plugin.punch_hooks[i]))
            restored = false;
    }
    typedef void (SDK_THISCALL *RemoveListener)(void *, void *);
    RemoveListener remove = METHOD(RemoveListener, plugin.events, EVENTS_RemoveListener);
    if (plugin.registered && remove)
        remove(plugin.events, &listener);
    plugin.registered = 0;
    plugin.event_attempts = 0;
    plugin.camera_valid = false;
    reset_evo_queue();
    r99_reset_evo_queue();
    return restored;
}

static void *SDK_THISCALL destroy_plugin(void *self, unsigned flags)
{
    (void)flags;
    lock_plugin();
    reset_evo_sound_bags();
    r99_reset_evo_sound_bags();
    log_line("L4N destructor: hooks restored=%d", unbind_runtime());
    unlock_plugin();
    flatline_audio_shutdown();
    audio_rt.started = false;
    return self;
}

static bool rebind_runtime(bool defer_client_mode)
{
    memset(&setter_cache, 0, sizeof(setter_cache));
    flatline_materials_prepared = false;
    bool dxvk;
    IDirect3DDevice9 *device = vfx_d3d9_retain_device(&dxvk);
    const bool restored = unbind_runtime();
    if (device) {
        vfx_d3d9_on_device(device, dxvk);
        IDirect3DDevice9_Release(device);
    }
    if (!restored) {
        log_line("runtime rebind: unable to restore an active vtable slot");
        return false;
    }
    plugin.engine = plugin.engine_vgui = plugin.client = plugin.entities = NULL;
    plugin.events = plugin.models = plugin.model_render = plugin.studio_render = plugin.sound = plugin.materials = NULL;
    plugin.cvar = NULL;
    plugin.shoulder_cvar = NULL;
    plugin.shoulder = false;
    for (unsigned i = 0; i < sizeof(plugin.sway_cvars) / sizeof(*plugin.sway_cvars); ++i) {
        ManagedIntCvar *managed = &plugin.sway_cvars[i];
        if (!managed->suppressed)
            *managed = (ManagedIntCvar){.name = managed->name};
    }
    ads_reset(&plugin.ads, &plugin.config);
    ads_loco_reset(&loco_rt.state);
    loco_rt.net_vel = loco_rt.net_flags = loco_rt.net_ducking = loco_rt.net_ducked = loco_rt.net_view_z = 0;
    loco_rt.has_prev_cam = false;
    loco_rt.has_prev_view_z = false;
    loco_rt.muzzle_active = false;
    shell_eject_pool = (ShellEjectPool){0};
    r99_muzzle_pool = (R99MuzzlePool){0};
    memset(&lyt, 0, sizeof(lyt));
    plugin.netvars_resolved = plugin.client_mode_probed = false;
    plugin.get_client_mode = NULL;
    plugin.shell_model = NULL;
    reset_r99_lens_alpha(false);
    plugin.last_frame.QuadPart = 0;
    plugin.precached = 0;
    try_init_runtime(defer_client_mode);
    return plugin.view_hook.slot != NULL;
}

typedef enum {
    MENU_ROOT, MENU_FLATLINE, MENU_APPEARANCE, MENU_RECOLOR, MENU_METAL, MENU_GLOSS, MENU_DARK_BRIGHT, MENU_VFX_BRIGHT, MENU_OPTIC, MENU_EVO, MENU_MISC,
    MENU_AUDIO, MENU_EVO_CUSTOM, MENU_EVO_TIER_PTS, MENU_EVO_COMMON_PTS, MENU_EVO_SPECIAL_PTS, MENU_EVO_BOSS_PTS,
    MENU_ADS_KEY, MENU_OPTIC_KEY, MENU_GUN_PRESET, MENU_GUN_VOLUME, MENU_EVO_VOLUME,
    MENU_PAGE_LAST = MENU_EVO_VOLUME
} HudMenu;

enum {
    // Page IDs above are also the callback data for navigation.
    HUD_ADS_MODE = MENU_PAGE_LAST + 1, HUD_FOV,
    HUD_ADD_SCORE, HUD_RESET_SCORE, HUD_ONE_KILL_EVO, HUD_TACTICAL_RELOAD, HUD_LOW_AMMO_CUE,
    HUD_SPRINT_ANIM, HUD_CROUCH_ANIM, HUD_KILL_FEEDBACK,
    HUD_MAX_STAGE_EVO, HUD_START_MAX, HUD_RANDOM_SKIN,
    HUD_SKIN_CURRENT, HUD_SKIN_HEAT_SINK, HUD_SKIN_HEAVY_METAL, HUD_SKIN_HEAT_WAVE,
    HUD_APPEARANCE_PRESET_COUNT = (ADS_APPEARANCE_MAX_PCT - ADS_APPEARANCE_MIN_PCT) / ADS_APPEARANCE_STEP_PCT + 1,
    HUD_METAL_BASE = HUD_SKIN_HEAT_WAVE + 1,
    HUD_GLOSS_BASE = HUD_METAL_BASE + HUD_APPEARANCE_PRESET_COUNT,
    HUD_DARK_BASE = HUD_GLOSS_BASE + HUD_APPEARANCE_PRESET_COUNT,
    HUD_VFX_BASE = HUD_DARK_BASE + HUD_APPEARANCE_PRESET_COUNT,
    HUD_ADS_KEY_BASE = HUD_VFX_BASE + HUD_APPEARANCE_PRESET_COUNT,
    HUD_OPTIC_KEY_BASE = HUD_ADS_KEY_BASE + ADS_KEY_COUNT,
    HUD_GUN_PRESET_BASE = HUD_OPTIC_KEY_BASE + ADS_KEY_COUNT,
    HUD_GUN_VOLUME_BASE = HUD_GUN_PRESET_BASE + FL_PRESET_COUNT,
    HUD_EVO_VOLUME_BASE = HUD_GUN_VOLUME_BASE + 9,
    HUD_POINTS_BASE = HUD_EVO_VOLUME_BASE + 9,
    HUD_POINT_SLOTS = ADS_EVO_OPTIONS + 4,
    HUD_ACTION_COUNT = HUD_POINTS_BASE + ADS_EVO_FIELDS * HUD_POINT_SLOTS
};

static const int evo_vol_options[] = {0, 60, 70, 80, 90, 100, 110, 120, 130};
static const char *const gun_presets[] = {"01 自然微调", "02 灵动变调", "03 六变体丰富"};
static const char flatline_title[] = "平行步枪最高段位";
static const char *const skin_labels[] = {"最高段位", "散热器", "重金属", "过热"};
static const char *const point_labels[] = {"进化积分", "小丧尸积分", "特感积分", "Tank/女巫积分"};

enum { R99_MENU_FLAG = 0x10000, R99_OPTIC_SWITCH = HUD_ACTION_COUNT, R99_THREAT_MODE_SWITCH };
static const char r99_title[] = "R-99派对终结者";
static const char *const r99_skins[] = {"派对终结者","击杀快乐"};
static const char *const r99_optics_ui[ADS_OPTIC_COUNT] = {"机瞄","1x 经典红点","1x 数字化威胁"};
static const char *const r99_threat_ui[R99_THREAT_MODES] = {"关闭","全部感染者","仅特感与Boss"};

static int point_delta(unsigned field, unsigned slot)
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

static const char *make_menu(HudMenu page, bool refresh, const char *notice);

static const char *slot_action(uintptr_t action);
static const char *__cdecl hud_action(void *data)
{
    uintptr_t value = (uintptr_t)data;
    lock_plugin();
    try_init_runtime(false);
    const bool prev = ads_select_r99((value & R99_MENU_FLAG) != 0);
    const uintptr_t action = value & ~((uintptr_t)R99_MENU_FLAG);
    const char *menu = (action == MENU_ROOT || mounted_view(ads_is_r99()))
        ? slot_action(action) : make_menu(MENU_ROOT,true,NULL);
    ads_select_r99(prev);
    unlock_plugin();
    return menu;
}

static const char *slot_action(uintptr_t action)
{
    const bool r99 = ads_is_r99();
    AdsConfig *cfg = slot_config(r99);
    bool config_changed = false;
    const char *notice = NULL;
    char recolor_notice[64];
    HudMenu page = MENU_ROOT;
    plugin.hud_block_until = GetTickCount64() + 250;
    if (action > MENU_ROOT && action <= MENU_PAGE_LAST) {
        // Replace the current page: Left4Neko would otherwise pop a stale snapshot.
        const char *menu = make_menu((HudMenu)action, true, NULL);
        return menu;
    }

    switch (action) {
    case R99_OPTIC_SWITCH:
        if (!r99) return NULL;
        cfg->optic = (cfg->optic + 1) % ADS_OPTIC_COUNT;
        if (cfg->optic == 2 && !r99_pbr_has_cro()) {
            cfg->optic = 0;
            notice = "请更新 R-99 材质包至 V3";
        }
        if (active_r99) play_optic_sound(cfg->optic);
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case R99_THREAT_MODE_SWITCH:
        if (!r99) return NULL;
        ads_config_threat_mode_set((ads_config_threat_mode_get() + 1) % R99_THREAT_MODES);
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case HUD_ADS_MODE:
        cfg->ads_toggle = !cfg->ads_toggle;
        if (active_r99 == r99) plugin.ads.toggle_latched = false;
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case HUD_FOV:
        cfg->fov_zoom = !cfg->fov_zoom;
        config_changed = true;
        page = MENU_OPTIC;
        break;
    case HUD_ADD_SCORE: {
        const GameContext game = game_context();
        EvoState *target_evo = r99 ? &r99_evo_rt.evo : &plugin.evo;
        const uint64_t before = target_evo->score;
        const EvoRules rules = current_evo_rules_for(r99);
        if (target_evo->stage >= EVO_MAX_STAGE && !rules.max_stage_evo)
            notice = "已满阶段";
        const EvoTrigger trigger = evo_complete_next_tier(target_evo, &rules);
        if (r99) {
            r99_queue_stage_fx(game, trigger);
            TRACE_LOG("R99 HUD simulate delta=%" PRIu64 " score=%" PRIu64 " stage=%u action=%s",
                      target_evo->score - before, target_evo->score, target_evo->stage, trigger_name(trigger));
        } else {
            queue_stage_fx(game, trigger);
            log_score("HUD simulate", before, trigger);
        }
        page = MENU_EVO;
        break;
    }
    case HUD_RESET_SCORE:
        flatline_audio_stop_evo();
        discard_vfx(true);
        if (r99) {
            evo_reset_score(&r99_evo_rt.evo);
            r99_sync_start_stage(false);
            r99_reset_evo_sound_bags();
            r99_reset_evo_queue();
            log_line("R99 HUD score reset level=%s", r99_evo_rt.evo.level_name);
        } else {
            memset(&lyt.track, 0, sizeof(lyt.track));
            lyt.sounds = (LytSounds){0};
            memset(lyt.settled_feed,0,sizeof(lyt.settled_feed));
            evo_reset_score(&plugin.evo);
            sync_start_stage();
            reset_evo_sound_bags();
            reset_evo_queue();
            plugin.shell_model = NULL;
    reset_r99_lens_alpha(false);
            log_line("HUD score reset level=%s", plugin.evo.level_name);
        }
        page = MENU_EVO;
        break;
    case HUD_ONE_KILL_EVO:
        cfg->one_kill_evo = !cfg->one_kill_evo;
        config_changed = true;
        log_line("%sHUD one_kill_evo=%d", r99 ? "R99 " : "", cfg->one_kill_evo);
        page = MENU_EVO;
        break;
    case HUD_START_MAX:
        ads_chapter_options()->start_max = !ads_chapter_options()->start_max;
        discard_vfx(true);
        flatline_audio_stop_evo();
        if (r99) {
            r99_evo_rt.pending_count = 0;
            r99_evo_rt.deferred_trigger = EVO_TRIGGER_NONE;
            r99_evo_rt.evo.fx_active = false;
            r99_sync_start_stage(true);
        } else {
            plugin.pending_count = 0;
            evo_rt.evo_deferred_trigger = EVO_TRIGGER_NONE;
            plugin.evo.fx_active = false;
            sync_start_stage();
        }
        config_changed = true;
        page = MENU_EVO;
        break;
    case HUD_RANDOM_SKIN: {
        ChapterOptions *opt = ads_chapter_options();
        const PBRD3D9Stats renderer = pbr_d3d9_get_stats();
        if (r99 && r99_skin_count()<2) {
            notice = "请更新 R-99 材质包至 V2";
        } else if (!r99 && !opt->random_skin && renderer.pack_loaded && renderer.skin_count == 1) {
            notice = "当前材质包仅支持最高段位，请更新材质包";
        } else {
            opt->random_skin = !opt->random_skin;
            opt->skins_used = 0;
            if (opt->random_skin && in_game() && !chapter_pending) {
                if (r99 && r99_evo_rt.evo.level_name[0])
                    ads_r99_rotate_skin(cfg,r99_skin_count());
                else if (!r99 && plugin.evo.level_name[0])
                    rotate_skin();
            }
            config_changed = true;
        }
        page = MENU_APPEARANCE;
        break;
    }
    case HUD_MAX_STAGE_EVO:
        ads_config_evo_max_stage_fx_set(!ads_config_evo_max_stage_fx_get());
        config_changed = true;
        page = MENU_EVO;
        break;
    case HUD_LOW_AMMO_CUE:
        ads_config_low_ammo_cue_set(!ads_config_low_ammo_cue_get());
        config_changed = true;
        log_line("HUD low_ammo_cue=%d", ads_config_low_ammo_cue_get());
        page = MENU_MISC;
        break;
    case HUD_SPRINT_ANIM:
        ads_config_sprint_anim_set(!ads_config_sprint_anim_get());
        config_changed = true;
        log_line("HUD sprint_anim=%d", ads_config_sprint_anim_get());
        page = MENU_MISC;
        break;
    case HUD_CROUCH_ANIM:
        ads_config_crouch_anim_set(!ads_config_crouch_anim_get());
        config_changed = true;
        log_line("HUD crouch_anim=%d", ads_config_crouch_anim_get());
        page = MENU_MISC;
        break;
    case HUD_KILL_FEEDBACK:
        ads_config_kill_feedback_set(!ads_config_kill_feedback_get());
        config_changed = true;
        log_line("HUD kill_feedback=%d", ads_config_kill_feedback_get());
        page = MENU_MISC;
        break;
    case HUD_TACTICAL_RELOAD:
        cfg->tactical_reload = !cfg->tactical_reload;
        config_changed = true;
        log_line("HUD tactical_reload=%d", cfg->tactical_reload);
        page = MENU_MISC;
        break;
    default:
        if (action >= HUD_SKIN_CURRENT && action <= HUD_SKIN_HEAT_WAVE) {
            int selected = action - HUD_SKIN_CURRENT;
            const PBRD3D9Stats renderer = pbr_d3d9_get_stats();
            if (r99) {
                if (selected > 1) return NULL;
                if (selected && r99_skin_count()<2) {
                    notice = "请更新 R-99 材质包至 V2";
                } else {
                    ChapterOptions *opt=ads_chapter_options();
                    config_changed=cfg->skin_variant!=selected || opt->random_skin;
                    opt->random_skin=false;
                    opt->skins_used=0;
                    cfg->skin_variant=selected;
                    snprintf(recolor_notice,sizeof(recolor_notice),"当前：%s",r99_skins[selected]);
                    notice=recolor_notice;
                }
            } else if (selected && renderer.pack_loaded && renderer.skin_count == 1) {
                notice = "当前材质包仅支持最高段位，请更新材质包";
            } else {
                config_changed = cfg->skin_variant != selected || ads_chapter_options()->random_skin;
                ads_chapter_options()->random_skin = false;
                ads_chapter_options()->skins_used = 0;
                cfg->skin_variant = selected;
                atomic_store_explicit(&world_skin, (unsigned)selected, memory_order_relaxed);
                snprintf(recolor_notice, sizeof(recolor_notice), "当前：%s", skin_labels[selected]);
                notice = recolor_notice;
            }
            page = MENU_RECOLOR;
        } else if (action >= HUD_METAL_BASE && action < HUD_ADS_KEY_BASE) {
            const unsigned offset = (unsigned)action - HUD_METAL_BASE;
            const int pct = ADS_APPEARANCE_MIN_PCT + (int)(offset % HUD_APPEARANCE_PRESET_COUNT) * ADS_APPEARANCE_STEP_PCT;
            switch (offset / HUD_APPEARANCE_PRESET_COUNT) {
            case 0: cfg->metal_pct = pct; break;
            case 1: cfg->gloss_pct = pct; break;
            case 2: ads_config_dark_bright_pct_set(pct); break;
            case 3: ads_config_vfx_bright_pct_set(pct); break;
            }
            page = MENU_APPEARANCE;
            config_changed = true;
        } else if (action >= HUD_POINTS_BASE && action < HUD_ACTION_COUNT) {
            const unsigned offset = (unsigned)action - HUD_POINTS_BASE;
            const unsigned field = offset / HUD_POINT_SLOTS;
            const unsigned slot = offset % HUD_POINT_SLOTS;
            const unsigned current = ads_config_evo_pts_get(field);
            unsigned value;
            if (slot < ADS_EVO_OPTIONS) {
                value = ads_evo_options[field][slot];
            } else {
                const AdsPointRange *range = &ads_point_ranges[field];
                const int delta = point_delta(field, slot - ADS_EVO_OPTIONS);
                if (!delta) {
                    return NULL;
                }
                int next = (int)current + delta;
                // Only the explicit preset enters instant mode. Minus cannot leave it.
                if (current == ADS_EVO_BOSS_INSTANT && delta < 0)
                    next = ADS_EVO_BOSS_INSTANT;
                else if (next < range->step)
                    next = range->step;
                else if (next > range->limit)
                    next = range->limit;
                value = (unsigned)next;
            }
            if (current != value) {
                ads_config_evo_pts_set(field, value);
                if (field == ADS_EVO_TIER) {
                    if (r99) {
                        evo_sync_tier_pts(&r99_evo_rt.evo, value);
                        if (r99_evo_rt.evo.stage > r99_evo_rt.panels.stage)
                            r99_evo_rt.fx_trigger=true;
                    } else {
                        evo_sync_tier_pts(&plugin.evo, value);
                    }
                }
                config_changed = true;
            }
            page = (HudMenu)(MENU_EVO_TIER_PTS + field);
        } else if (action >= HUD_ADS_KEY_BASE && action < HUD_POINTS_BASE) {
            config_changed = true;
            page = action < HUD_GUN_PRESET_BASE ? MENU_OPTIC : MENU_AUDIO;
            if (action < HUD_OPTIC_KEY_BASE) {
                cfg->ads_vk = ads_keys[action - HUD_ADS_KEY_BASE];
            } else if (action < HUD_GUN_PRESET_BASE) {
                cfg->optic_vk = optic_keys[action - HUD_OPTIC_KEY_BASE];
            } else if (action < HUD_GUN_VOLUME_BASE) {
                const int preset = (int)action - HUD_GUN_PRESET_BASE;
                ads_config_gunfire_preset_set(preset);
                flatline_audio_set_preset((FlAudioPreset)preset);
            } else if (action < HUD_EVO_VOLUME_BASE) {
                ads_config_gunfire_vol_pct_set(60 + ((int)action - HUD_GUN_VOLUME_BASE) * 10);
            } else {
                const int pct = evo_vol_options[action - HUD_EVO_VOLUME_BASE];
                ads_config_evo_vol_pct_set(pct);
                if (!pct) flatline_audio_stop_evo();
            }
        } else {
            return NULL;
        }
        break;
    }
    if (r99 && config_changed && r99_evo_rt.fx.skin!=r99_current_skin()) {
        r99_vfx_tick_skin(&r99_evo_rt.fx,r99_evo_rt.evo.stage,r99_current_skin(),0,false);
        publish_world();
    }
    if (config_changed && !save_config())
        notice = "配置保存失败";
    const char *menu = make_menu(page, true, notice);
    return menu;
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

static bool menu_action(size_t *used, unsigned action, const char *format, ...)
{
    char label[128];
    va_list args;
    va_start(args, format);
    const int count = vsnprintf(label, sizeof(label), format, args);
    va_end(args);
    return count >= 0 && (size_t)count < sizeof(label) &&
           menu_append(used, "\t\"%s\" { \"callback\" \"0x%X\" \"user_data\" \"0x%X\" }\n",
                       label, (unsigned)(uintptr_t)hud_action, action | (ads_is_r99() ? R99_MENU_FLAG : 0));
}

static bool menu_choices(size_t *used, const char *const names[], unsigned count, unsigned selected, unsigned base)
{
    for (unsigned i = 0; i < count; ++i)
        if (!menu_action(used, base + i, "%s%s", names[i], i == selected ? "（当前）" : ""))
            return false;
    return true;
}

static const char *volume_label(char text[16], int pct)
{
    if (!pct) return "关闭";
    snprintf(text, 16, "%d%%", pct);
    return text;
}

static bool menu_appearance_presets(size_t *used, int selected, unsigned base)
{
    for (unsigned i = 0; i < HUD_APPEARANCE_PRESET_COUNT; ++i) {
        const int pct = ADS_APPEARANCE_MIN_PCT + (int)i * ADS_APPEARANCE_STEP_PCT;
        if (!menu_action(used, base + i, "%d%%%s", pct, pct == selected ? "（当前）" : ""))
            return false;
    }
    return true;
}

static const char *make_menu(HudMenu page, bool refresh, const char *notice)
{
    const bool r99 = ads_is_r99();
    const EvoState *s = r99 ? &r99_evo_rt.evo : &plugin.evo;
    const AdsConfig *cfg = slot_config(r99);
    char heading[128], volume[16];
    const char *page_title = heading;
    switch (page) {
    case MENU_ROOT:       page_title = title; break;
    case MENU_FLATLINE:   page_title = r99 ? r99_title : flatline_title; break;
    case MENU_APPEARANCE: page_title = "外观"; break;
    case MENU_RECOLOR:    page_title = "换色"; break;
    case MENU_ADS_KEY:
        snprintf(heading, sizeof(heading), "开镜热键：%s", ads_key_names[key_index(cfg->ads_vk, ads_keys)]);
        break;
    case MENU_OPTIC_KEY:
        snprintf(heading, sizeof(heading), "切镜热键：%s", optic_key_names[key_index(cfg->optic_vk, optic_keys)]);
        break;
    case MENU_GUN_PRESET:
        snprintf(heading, sizeof(heading), "枪声音效：%s", gun_presets[ads_config_gunfire_preset_get()]);
        break;
    case MENU_GUN_VOLUME:
        snprintf(heading, sizeof(heading), "独立枪声音量：%d%%", ads_config_gunfire_vol_pct_get());
        break;
    case MENU_EVO_VOLUME:
        snprintf(heading, sizeof(heading), "进化音效音量：%s", volume_label(volume, ads_config_evo_vol_pct_get()));
        break;
    case MENU_MISC:       page_title = "杂项"; break;
    case MENU_METAL:      snprintf(heading, sizeof(heading), "金属度：%d%%", cfg->metal_pct); break;
    case MENU_GLOSS:      snprintf(heading, sizeof(heading), "高光度：%d%%", cfg->gloss_pct); break;
    case MENU_DARK_BRIGHT: snprintf(heading, sizeof(heading), "暗处亮度：%d%%", ads_config_dark_bright_pct_get()); break;
    case MENU_VFX_BRIGHT:  snprintf(heading, sizeof(heading), "特效亮度：%d%%", ads_config_vfx_bright_pct_get()); break;
    case MENU_OPTIC:      snprintf(heading, sizeof(heading), "瞄具 · 当前：%s", (r99 ? r99_optics_ui : optic_names)[cfg->optic]); break;
    case MENU_EVO:
        snprintf(heading, sizeof(heading), "进化 · 阶段 %u | 积分 %" PRIu64 " | Encore %" PRIu64,
                 s->stage, s->score, s->encore_count);
        if (s->stage >= EVO_MAX_STAGE && !ads_config_evo_max_stage_fx_get())
            snprintf(heading, sizeof(heading), "进化 · 阶段 %u | 积分 %" PRIu64 " | 已满", s->stage, s->score);
        break;
    case MENU_AUDIO: page_title = "音效"; break;
    case MENU_EVO_CUSTOM: page_title = "自定义进化"; break;
    case MENU_EVO_TIER_PTS: case MENU_EVO_COMMON_PTS:
    case MENU_EVO_SPECIAL_PTS: case MENU_EVO_BOSS_PTS:
        snprintf(heading, sizeof(heading), "%s：%s", point_labels[page - MENU_EVO_TIER_PTS],
                 point_label(volume, ads_config_evo_pts_get(page - MENU_EVO_TIER_PTS)));
        break;
    }

    size_t used = 0;
    if (!menu_append(&used, "\"%s%s%s\" {\n", page_title, notice ? " · " : "", notice ? notice : "") ||
        (refresh && !menu_append(&used, "\t\"_refresh\" \"1\"\n")))
        return NULL;

    bool ok = false;
    switch (page) {
    case MENU_ROOT:
        ok = (!mounted_view(false) || menu_action(&used, MENU_FLATLINE, "%s", flatline_title)) &&
             (!mounted_view(true) || menu_action(&used, R99_MENU_FLAG | MENU_FLATLINE, "%s", r99_title));
        break;
    case MENU_FLATLINE:
        ok = menu_action(&used, MENU_APPEARANCE, "外观") &&
             menu_action(&used, MENU_OPTIC, "瞄具") &&
             menu_action(&used, MENU_EVO, "进化") &&
             menu_action(&used, MENU_AUDIO, "音效") &&
             menu_action(&used, MENU_MISC, "杂项");
        break;
    case MENU_APPEARANCE:
        ok = menu_action(&used, MENU_RECOLOR, "换色：%s", r99 ? r99_skins[r99_current_skin()] : skin_labels[cfg->skin_variant]) &&
             menu_action(&used, MENU_METAL, "金属度：%d%%", cfg->metal_pct) &&
             menu_action(&used, MENU_GLOSS, "高光度：%d%%", cfg->gloss_pct) &&
             menu_action(&used, MENU_DARK_BRIGHT, "暗处亮度：%d%%", ads_config_dark_bright_pct_get()) &&
             menu_action(&used, MENU_VFX_BRIGHT, "特效亮度：%d%%", ads_config_vfx_bright_pct_get()) &&
             menu_action(&used, HUD_RANDOM_SKIN, "随机换色：%s", ads_chapter_options()->random_skin && (!r99 || r99_skin_count()>=2) ? "开" : "关");
        break;
    case MENU_RECOLOR: {
        if (r99) {
            ok = true;
            for (int i=0; i<2 && ok; ++i)
                ok = menu_action(&used, HUD_SKIN_CURRENT+i, "%s%s",r99_skins[i],r99_current_skin()==(unsigned)i?"（当前）":"");
            break;
        }
        const PBRD3D9Stats renderer = pbr_d3d9_get_stats();
        unsigned selected = renderer.pack_loaded && renderer.skin_count == 1 ? 0 : cfg->skin_variant;
        ok = true;
        for (unsigned i = 0; i < sizeof(skin_labels) / sizeof(*skin_labels) && ok; ++i)
            ok = menu_action(&used, HUD_SKIN_CURRENT + i, "%s%s", skin_labels[i], i == selected ? "（当前）" : "");
        break;
    }
    case MENU_METAL:
        ok = menu_appearance_presets(&used, cfg->metal_pct, HUD_METAL_BASE);
        break;
    case MENU_GLOSS:
        ok = menu_appearance_presets(&used, cfg->gloss_pct, HUD_GLOSS_BASE);
        break;
    case MENU_DARK_BRIGHT:
        ok = menu_appearance_presets(&used, ads_config_dark_bright_pct_get(), HUD_DARK_BASE);
        break;
    case MENU_VFX_BRIGHT:
        ok = menu_appearance_presets(&used, ads_config_vfx_bright_pct_get(), HUD_VFX_BASE);
        break;
    case MENU_OPTIC:
        ok = (!r99 || (menu_action(&used,R99_OPTIC_SWITCH,"当前瞄具：%s",r99_optics_ui[cfg->optic]) &&
                       menu_action(&used,R99_THREAT_MODE_SWITCH,"热成像高亮：%s",r99_threat_ui[ads_config_threat_mode_get()]))) &&
             menu_action(&used, HUD_ADS_MODE, "开镜方式：%s", cfg->ads_toggle ? "切换" : "按住") &&
             menu_action(&used, MENU_ADS_KEY, "开镜热键：%s", ads_key_names[key_index(cfg->ads_vk, ads_keys)]) &&
             menu_action(&used, MENU_OPTIC_KEY, "切镜热键：%s", optic_key_names[key_index(cfg->optic_vk, optic_keys)]) &&
             menu_action(&used, HUD_FOV, "FOV 变倍：%s", cfg->fov_zoom ? "开" : "关");
        break;
    case MENU_MISC:
        ok = menu_action(&used, HUD_TACTICAL_RELOAD, "战术换弹：%s", cfg->tactical_reload ? "开" : "关") &&
             menu_action(&used, HUD_LOW_AMMO_CUE, "低弹药提示：%s", ads_config_low_ammo_cue_get() ? "开" : "关") &&
             menu_action(&used, HUD_SPRINT_ANIM, "跑步持枪：%s", ads_config_sprint_anim_get() ? "开" : "关") &&
             menu_action(&used, HUD_CROUCH_ANIM, "下蹲持枪：%s", ads_config_crouch_anim_get() ? "开" : "关") &&
             menu_action(&used, HUD_KILL_FEEDBACK, "特感击杀反馈：%s", ads_config_kill_feedback_get() ? "开" : "关");
        break;
    case MENU_AUDIO:
        ok = (r99 || menu_action(&used, MENU_GUN_PRESET, "枪声音效：%s", gun_presets[ads_config_gunfire_preset_get()])) &&
             menu_action(&used, MENU_GUN_VOLUME, "独立枪声音量：%d%%", ads_config_gunfire_vol_pct_get()) &&
             menu_action(&used, MENU_EVO_VOLUME, "进化音效音量：%s", volume_label(volume, ads_config_evo_vol_pct_get()));
        break;
    case MENU_ADS_KEY:
        ok = menu_choices(&used, ads_key_names, ADS_KEY_COUNT, key_index(cfg->ads_vk, ads_keys), HUD_ADS_KEY_BASE);
        break;
    case MENU_OPTIC_KEY:
        ok = menu_choices(&used, optic_key_names, ADS_KEY_COUNT, key_index(cfg->optic_vk, optic_keys), HUD_OPTIC_KEY_BASE);
        break;
    case MENU_GUN_PRESET:
        ok = menu_choices(&used, gun_presets, FL_PRESET_COUNT, ads_config_gunfire_preset_get(), HUD_GUN_PRESET_BASE);
        break;
    case MENU_GUN_VOLUME:
    case MENU_EVO_VOLUME: {
        const bool evo = page == MENU_EVO_VOLUME;
        const int current = evo ? ads_config_evo_vol_pct_get() : ads_config_gunfire_vol_pct_get();
        const unsigned base = evo ? HUD_EVO_VOLUME_BASE : HUD_GUN_VOLUME_BASE;
        ok = true;
        for (int i = 0; ok && i < 9; ++i) {
            const int pct = evo ? evo_vol_options[i] : 60 + i * 10;
            ok = menu_action(&used, base + i, "%s%s", volume_label(volume, pct), pct == current ? "（当前）" : "");
        }
        break;
    }
    case MENU_EVO:
        ok = menu_action(&used, HUD_ADD_SCORE, "一键触发") &&
             menu_action(&used, HUD_RESET_SCORE, "重置本局积分") &&
             menu_action(&used, HUD_ONE_KILL_EVO, "杀一测试：%s", cfg->one_kill_evo ? "开" : "关") &&
             menu_action(&used, HUD_MAX_STAGE_EVO, "满阶段进化：%s", ads_config_evo_max_stage_fx_get() ? "开" : "关") &&
             menu_action(&used, MENU_EVO_CUSTOM, "自定义进化") &&
             menu_action(&used, HUD_START_MAX, "默认满级：%s", ads_chapter_options()->start_max ? "开" : "关");
        break;
    case MENU_EVO_CUSTOM:
        ok = true;
        for (unsigned i = 0; ok && i < ADS_EVO_FIELDS; ++i)
            ok = menu_action(&used, MENU_EVO_TIER_PTS + i, "%s：%s", point_labels[i],
                             point_label(volume, ads_config_evo_pts_get(i)));
        break;
    case MENU_EVO_TIER_PTS: case MENU_EVO_COMMON_PTS:
    case MENU_EVO_SPECIAL_PTS: case MENU_EVO_BOSS_PTS: {
        const unsigned field = page - MENU_EVO_TIER_PTS;
        const unsigned base = HUD_POINTS_BASE + field * HUD_POINT_SLOTS;
        ok = true;
        for (unsigned i = 0; ok && i < ADS_EVO_OPTIONS; ++i) {
            const unsigned value = ads_evo_options[field][i];
            ok = menu_action(&used, base + i, "%s%s",
                             point_label(volume, value), value == ads_config_evo_pts_get(field) ? "（当前）" : "");
        }
        for (unsigned i = 0; ok && i < HUD_POINT_SLOTS - ADS_EVO_OPTIONS; ++i) {
            const int delta = point_delta(field, i);
            if (delta)
                ok = menu_action(&used, base + ADS_EVO_OPTIONS + i, "%+d", delta);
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
        ok = menu_action(&used, back[page], "返回");
    return ok && menu_append(&used, "}\n") ? hud_menu : NULL;
}

static const char *SDK_THISCALL request_menu(void *self, bool request_title)
{
    (void)self;
    lock_plugin();
    try_init_runtime(false);
    if (!request_title) {
        plugin.hud_block_until = GetTickCount64() + 250;
        if (in_game())
            update_level();
    }
    const char *menu = request_title ? title : make_menu(MENU_ROOT, false, NULL);
    unlock_plugin();
    return menu;
}

static unsigned SDK_THISCALL version_number(void *self) { (void)self; return 2; }
static const char *SDK_THISCALL plugin_name(void *self) { (void)self; return title; }
static const char *SDK_THISCALL plugin_version(void *self) { (void)self; return PLUGIN_VERSION; }
static void SDK_THISCALL d3d_created(void *self, void *d3d) { (void)self; (void)d3d; }
static void SDK_THISCALL device_created(void *self, void *device, bool dxvk)
{
    (void)self;
    lock_plugin();
    try_init_runtime(false);
    vfx_d3d9_set_enabled(true);
    vfx_d3d9_on_device(device, dxvk);
    unlock_plugin();
}

static const struct {
    void *(SDK_THISCALL *destroy)(void *, unsigned);
    unsigned (SDK_THISCALL *interface_version)(void *);
    const char *(SDK_THISCALL *name)(void *);
    const char *(SDK_THISCALL *version)(void *);
    void (SDK_THISCALL *module_loaded)(void *, const char *, uintptr_t);
    void (SDK_THISCALL *game_launch)(void *);
    void (SDK_THISCALL *d3d_created)(void *, void *);
    void (SDK_THISCALL *device_created)(void *, void *, bool);
    const char *(SDK_THISCALL *request_menu)(void *, bool);
} l4n_vtable = {
    destroy_plugin, version_number, plugin_name, plugin_version, on_module_loaded,
    on_launch, d3d_created, device_created, request_menu
};

_Static_assert(sizeof(l4n_vtable) == (L4N_RequestHudMenu + 1) * sizeof(VtableEntry), "L4N v2 slots");
_Static_assert(sizeof(listener_vtable) == (LISTENER_GetEventDebugID + 1) * sizeof(VtableEntry),
               "listener slots");

__declspec(dllexport) void *__cdecl GetL4NPluginInstance(void)
{
    static struct { const void *vtable; } instance = {&l4n_vtable};
    return &instance;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved)
{
    (void)module;
    if (reason == DLL_PROCESS_DETACH && !reserved && plugin.configured) {
        // L4N can call the destructor first. Direct FreeLibrary must also
        // remove the listener and restore the vtable slots while the DLL is mapped.
        unbind_runtime();
        DeleteCriticalSection(&lock);
    }
    return TRUE;
}
