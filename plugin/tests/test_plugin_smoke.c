#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#undef near

#include "sdk_offsets.h"
#include "vent_anim_data.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define VFX_D3D9_MOCK_ONLY
#include "test_vfx_d3d9.c"
#undef VFX_D3D9_MOCK_ONLY
#include "vfx_vent_shell_mesh.h"

typedef void (*Slot)(void);
typedef struct { Slot *vtable; } Object;
typedef void (SDK_THISCALL *HudProcessInput)(void *, bool);
typedef void (SDK_THISCALL *OverrideView)(void *, void *);
typedef void (SDK_THISCALL *CalcViewModelView)(void *, void *, const float *, const float *);
typedef void (SDK_THISCALL *Launch)(void *);
typedef void (SDK_THISCALL *ModuleLoaded)(void *, const char *, uintptr_t);
typedef void (SDK_THISCALL *DeviceCreated)(void *, void *, bool);
typedef void (SDK_THISCALL *DrawModelExecute)(void *, const void *, const void *, void *);
typedef const char *(SDK_THISCALL *RequestMenu)(void *, bool);
typedef void *(SDK_THISCALL *Destroy)(void *, unsigned);
typedef const char *(__cdecl *HudAction)(void *);

#define METHOD(type, object, index) ((type)((Object *)(object))->vtable[index])
#define INSTALL(table, index, fn) ((table)[index] = (Slot)(fn))

enum {
    VM_HANDLE = 201, WEAPON_HANDLE = 202, SECOND_VM_HANDLE = 203, ARMS_VM_HANDLE = 204, LOCAL_USER = 9,
    RETAIL_LOCAL_OFFSET = 0x11A4, RETAIL_PUNCH_OFFSET = 0x60, RETAIL_VIEWMODEL_OFFSET = 0x1410, PORTS = 12
};
typedef struct {
    unsigned char padding[RETAIL_PUNCH_OFFSET];
    float punch_angle[3];
} PlayerLocalData;
typedef struct {
    Slot *vtable;
    unsigned char local_padding[RETAIL_LOCAL_OFFSET - sizeof(Slot *)];
    PlayerLocalData local;
    unsigned char vm_padding[RETAIL_VIEWMODEL_OFFSET - RETAIL_LOCAL_OFFSET - sizeof(PlayerLocalData)];
    uint32_t vm_handle, arms_vm_handle, weapon_handle;
    unsigned char life, incap;
    int team, zombie_class;
} Player;

typedef struct {
    unsigned char order_padding[0x08];
    int order, sequence;
    unsigned char weight_padding[0x04];
    float weight;
    unsigned char cycle_padding[0x04];
    float cycle;
    void *owner;
} FakeAnimLayer;

typedef struct {
    Slot *vtable, *renderable_vtable;
    int16_t model;
    int body;
    float pose[24];
    unsigned char origin_padding[VM_LOCAL_ORIGIN_OFFSET - 16 - 24 * sizeof(float)];
    float local_origin[3];
    unsigned char angles_padding[VM_LOCAL_ANGLES_OFFSET - VM_LOCAL_ORIGIN_OFFSET - 3 * sizeof(float)];
    float local_angles[3];
    unsigned char sequence_padding[0x8A4 - VM_LOCAL_ANGLES_OFFSET - 3 * sizeof(float)];
    int sequence;
    unsigned char overlay_padding[0x958 - 0x8A4 - sizeof(int)];
    FakeAnimLayer *anim_overlay;
    unsigned char count_padding[0x964 - 0x958 - sizeof(FakeAnimLayer *)];
    int anim_overlay_count;
    unsigned char layer_sequence_padding[0xBB4 - 0x964 - sizeof(int)];
    int layer_sequence;
    unsigned char arms_padding[VM_ARMS_HANDLE_OFFSET - 0xBB4 - sizeof(int)];
    uint32_t arms_handle;
    FakeAnimLayer vm_layers[4];
} ViewModel;

typedef struct {
    Slot *vtable;
    unsigned char reload;
    int clip;
} Weapon;

typedef struct {
    unsigned char prefix[VIEWSETUP_FOV_OFFSET];
    float fov, sentinel, origin[3], angles[3];
} ViewSetup;

_Static_assert(offsetof(ViewModel, local_origin) == VM_LOCAL_ORIGIN_OFFSET &&
               offsetof(ViewModel, local_angles) == VM_LOCAL_ANGLES_OFFSET, "retail local transform");
_Static_assert(offsetof(ViewSetup, origin) == VIEWSETUP_ORIGIN_OFFSET &&
               offsetof(ViewSetup, angles) == VIEWSETUP_ANGLES_OFFSET, "retail camera transform");
_Static_assert(offsetof(Player, vm_handle) == RETAIL_VIEWMODEL_OFFSET, "retail viewmodel handle");
_Static_assert(offsetof(Player, local) + offsetof(PlayerLocalData, punch_angle) == 0x1204, "retail player punch");
_Static_assert(offsetof(Player, arms_vm_handle) == RETAIL_VIEWMODEL_OFFSET + 4, "adjacent arms handle");
_Static_assert(offsetof(ViewModel, renderable_vtable) == SDK_ENTITY_RENDERABLE_OFFSET, "renderable subobject");
_Static_assert(offsetof(ViewModel, arms_handle) == VM_ARMS_HANDLE_OFFSET, "retail viewmodel arms handle");
_Static_assert(offsetof(ViewModel, sequence) == 0x8A4, "retail viewmodel base sequence");
_Static_assert(offsetof(ViewModel, anim_overlay) == VM_ANIM_OVERLAY_PTR_OFFSET &&
               offsetof(ViewModel, anim_overlay_count) == VM_ANIM_OVERLAY_COUNT_OFFSET &&
               offsetof(ViewModel, layer_sequence) == 0xBB4, "retail viewmodel overlay fields");
_Static_assert(sizeof(FakeAnimLayer) == ANIM_LAYER_STRIDE &&
               offsetof(FakeAnimLayer, order) == ANIM_LAYER_ORDER_OFFSET &&
               offsetof(FakeAnimLayer, sequence) == ANIM_LAYER_SEQUENCE_OFFSET &&
               offsetof(FakeAnimLayer, weight) == ANIM_LAYER_WEIGHT_OFFSET &&
               offsetof(FakeAnimLayer, cycle) == ANIM_LAYER_CYCLE_OFFSET &&
               offsetof(FakeAnimLayer, owner) == ANIM_LAYER_OWNER_OFFSET, "retail C_AnimationLayer");
_Static_assert(sizeof(void *) == 4 && offsetof(ViewSetup, fov) == 0x34, "x86 fixture layout");
_Static_assert(ENGINEVGUI_IsGameUIVisible == 2, "retail slot 1 is GetPanel");
_Static_assert(CVAR_FindVar == 12, "retail FindVar slot");

typedef struct {
    Slot *vtable;
    const char *name;
    int attacker, victim, weapon_id, entityid;
    const char *weapon, *victim_name;
    bool minigun, blast, melee_only, aborted;
} GameEvent;

typedef struct {
    Slot *vtable;
    unsigned calls;
    float x, y, z;
} MaterialVar;

typedef struct {
    Slot *vtable;
    const char *name;
    MaterialVar var;
} Material;

typedef struct FakeConVar {
    unsigned char prefix[0x18];
    Slot *iconvar;
    struct FakeConVar *parent;
    unsigned char padding[0x0C];
    float real;
    int integer;
    unsigned sets;
} FakeConVar;

_Static_assert(offsetof(FakeConVar, iconvar) == CONVAR_ICONVAR_OFFSET &&
               offsetof(FakeConVar, parent) == CONVAR_PARENT_OFFSET &&
               offsetof(FakeConVar, real) == CONVAR_FLOAT_OFFSET &&
               offsetof(FakeConVar, integer) == CONVAR_INT_OFFSET, "retail ConVar layout");

static Slot engine_slots[ENGINE013_GetLevelName + 1], gui_slots[3];
static Slot client_slots[CLIENT016_HudProcessInput + 1], mode_slots[CLIENTMODE_OverrideView + 1];
static Slot vm_slots[PVM_CalcViewModelView + 1], second_vm_slots[PVM_CalcViewModelView + 1];
static Slot renderable_slots[RENDERABLE_GetAttachmentMatrix + 1], base_slots[PLAYER_GetPunchAngle + 1];
static Slot entity_slots[ENTS_GetClientEntityFromHandle + 1], event_manager_slots[EVENTS_RemoveListener + 1];
static Slot event_slots[EVENT_GetString + 1], model_slots[MODEL_GetStudiomodel + 1];
static Slot sound_slots[SOUND_EmitAmbientSound + 1], material_slots[MAT_FindVar + 1];
static Slot var_slots[MATVAR_SetVecValue_3 + 1], matsys_slots[MATSYS080_GetRenderContext + 1];
static Slot draw_slots[MODELRENDER_DrawModelExecute + 1], ctx_slots[MATCTX_GetToneMappingScaleLinear + 1];
static Slot queue_slots[CALLQUEUE_QueueFunctorInternal + 1];
static Slot cvar_slots[CVAR_FindVar + 1], iconvar_slots[ICONVAR_SetValue_Float + 1];
static Object cvar = {cvar_slots};
static FakeConVar shoulder_root, shoulder_mode = {.parent = &shoulder_root};
static FakeConVar sway_root = {.real = 2.0f, .integer = 2}, movex_root = {.real = 1.0f, .integer = 1};
static FakeConVar sway = {.iconvar = iconvar_slots, .parent = &sway_root, .integer = 99};
static FakeConVar movex = {.iconvar = iconvar_slots, .parent = &movex_root, .integer = 99};
static FakeConVar camera_root = {.real = 3.0f, .integer = 3};
static FakeConVar camera_anim = {.iconvar = iconvar_slots, .parent = &camera_root, .integer = 99};
static bool late_cvars_registered;
static unsigned late_cvar_binds;
static Object engine = {engine_slots}, gui = {gui_slots}, client = {client_slots}, mode = {mode_slots};
static Object entities = {entity_slots}, models = {model_slots}, sound = {sound_slots};
static Object event_manager = {event_manager_slots}, material_system = {matsys_slots};
static Object model_render = {draw_slots}, render_context = {ctx_slots}, render_queue = {queue_slots};
static Player player = {.vtable = base_slots, .vm_handle = VM_HANDLE, .arms_vm_handle = UINT32_MAX,
                        .weapon_handle = WEAPON_HANDLE, .team = 2};
static Weapon weapon_entity = {.vtable = base_slots, .clip = 30};
static ViewModel vm = {.vtable = vm_slots, .renderable_vtable = renderable_slots, .model = 1,
                       .sequence = VM_SEQ_IDLE, .arms_handle = ARMS_VM_HANDLE};
static ViewModel vm_second = {.vtable = second_vm_slots, .renderable_vtable = renderable_slots, .model = 1,
                              .sequence = VM_SEQ_IDLE, .arms_handle = UINT32_MAX};
static ViewModel vm_arms = {.vtable = base_slots, .renderable_vtable = renderable_slots, .model = 2};
static ViewModel *current_vm = &vm;
static Slot preexisting_calc;
enum { GLOW_SLOW, GLOW_FAST };
#define MATERIAL(basename) {.vtable = material_slots, .name = "models/weapons/apex_flatline_toptier_kanou/" basename, \
                        .var = {.vtable = var_slots}}
static Material materials[] = {
    MATERIAL("flatline_s4_glow_slow"), MATERIAL("flatline_s4_glow_fast"),
    MATERIAL("flatline_main"), MATERIAL("flatline_piston"),
    MATERIAL("flatline_hcog_1x"), MATERIAL("flatline_hcog_2x"),
    MATERIAL("flatline_reticle_1x"), MATERIAL("flatline_reticle_2x"),
};
#undef MATERIAL
static unsigned material_lookups, width_calls[6];
static int SDK_THISCALL mapping_width(void *self)
{
    unsigned index = (unsigned)((Material *)self - materials);
    assert(index >= 2 && index < 8);
    ++width_calls[index - 2];
    return 512;
}
static const char *const sound_names[] = {
    "ui/apex_flatline_toptier_kanou/evo_lvl1_01.wav", "ui/apex_flatline_toptier_kanou/evo_lvl1_02.wav",
    "ui/apex_flatline_toptier_kanou/evo_lvl2_01.wav", "ui/apex_flatline_toptier_kanou/evo_lvl2_02.wav",
    "ui/apex_flatline_toptier_kanou/evo_lvl3_01.wav", "ui/apex_flatline_toptier_kanou/evo_lvl3_02.wav",
    "ui/apex_flatline_toptier_kanou/evo_lvl3_03.wav",
    "weapons/apex_flatline_toptier_kanou/optic_attach_1x.wav", "weapons/apex_flatline_toptier_kanou/optic_attach_2x.wav",
    "weapons/apex_flatline_toptier_kanou/optic_drop.wav",
    "ui/apex_flatline_toptier_kanou/lowammo_early.wav",
    "ui/apex_flatline_toptier_kanou/lowammo_late.wav",
    "ui/apex_flatline_toptier_kanou/lowammo_last.wav"
};
static const char *const attachment_names[PORTS] = {
    "fx_l_hex_01", "fx_r_hex_01", "fx_l_hex_02", "fx_r_hex_02", "fx_l_hex_04", "fx_r_hex_04",
    "fx_l_top_01", "fx_r_top_01", "fx_l_top_02", "fx_r_top_02", "fx_l_top_03", "fx_r_top_03"
};
static const char *const game_event_names[] = {
    "infected_death", "player_death", "witch_killed", "tank_killed",
    "round_start", "map_transition", "game_newmap", "weapon_fire"
};
enum { GAME_EVENT_COUNT = sizeof(game_event_names) / sizeof(*game_event_names),
       ALL_GAME_EVENTS = (1u << GAME_EVENT_COUNT) - 1u };
enum { SOUND_CUES = sizeof(sound_names) / sizeof(*sound_names) };
static unsigned precache_calls[SOUND_CUES], sound_calls[SOUND_CUES];
static unsigned ambient_sound_calls;
static struct { unsigned cue; bool pulse; float volume; } played_sounds[512];
static unsigned lookup_calls, override_calls, calc_calls, counter_calls, pulse_calls;
static unsigned core_lookups, setup_bones_calls, render_context_calls;
static unsigned model_draws, context_draw, context_refs, matrix_reads, pose_reads, d3d9_attempts;
static unsigned expected_probe_reads, expected_vfx_matrix_reads = 2;
static bool probe_context;
static const void *capture_draw_source;
static const void *captured_draw_state, *captured_draw_info;
static int captured_body;
static unsigned capture_draw_count;
static bool captured_draw_copy;
static float captured_draw_bones[86][3][4];
enum { FIXTURE_LEFT_HAND, FIXTURE_RIGHT_HAND, FIXTURE_BASE, FIXTURE_BONE_COUNT };
static const float (*setup_bones_pose)[3][4];
// Extend the existing fake client PE's writable image so the retail RVA is mapped.
static unsigned char client_globals_rva_space[CLIENT_GPGLOBALS_RVA + sizeof(void *)];
static const float fixture_curtime = 123.45f;
static float fake_globals[GLOBALVARS_CURTIME_OFFSET / sizeof(float) + 1];
// Camera forward +X, left +Y, up +Z; origin (9,-7,11).
static float render_view[16] = {0, -1, 0, -7, 0, 0, 1, -11, -1, 0, 0, 9, 0, 0, 0, 1};
static unsigned expected_pose_reads = PORTS;
static int last_calc_sequence, last_draw_sequence, last_draw_overlay_sequence;
__attribute__((used)) unsigned local_origin_sets, local_angles_sets;
static bool context_flushed, queue_enabled;
static void *queued_functor;
static float camera_pos[3] = {9, -7, 11};
static float fake_engine_angles[3] = {0, 0, 3.28484f};
static unsigned get_view_angles_calls, set_view_angles_calls;
static const float walk_bob[3] = {2, -3, 4};
static const float mouse_lag[3] = {-5, 6, 7};
static float last_eye_pos[3], last_eye_ang[3];
static const char *map_name = "maps/smoke_one.bsp";
static bool connected = true, in_ui, cursor_visible, focused = true, keys[256];
static bool reenter_override, classes_ready, client_factory_ready, engine_factory_ready, event_table_ready;
__attribute__((used)) void *fake_client_engine;
static unsigned client_mode_calls, hud_input_calls;
static bool last_hud_active;
static void *game_listener, *instance;
static unsigned add_calls, failed_add_calls, remove_calls, registered_events;
static ULONGLONG clock_ms = 1000;

static void near(double actual, double expected, double tolerance)
{
    if (fabs(actual - expected) <= tolerance)
        return;
    fprintf(stderr, "actual %.9f, expected %.9f (+/- %.9f)\n", actual, expected, tolerance);
    assert(false);
}

static void *SDK_THISCALL get_base(void *self) { return self; }
static bool SDK_THISCALL engine_connected(void *self) { assert(self == &engine); return connected; }
static bool SDK_THISCALL ui_visible(void *self) { assert(self == &gui); return in_ui; }

static unsigned SDK_THISCALL unexpected_get_panel(void *self, int panel)
{
    (void)self;
    (void)panel;
    assert(false && "slot 1 is GetPanel(VGuiPanel_t), which the plugin must not call");
    return 0;
}

static int SDK_THISCALL local_index(void *self) { assert(self == &engine); return 1; }
static const char *SDK_THISCALL level_name(void *self) { assert(self == &engine); return map_name; }

static void SDK_THISCALL get_view_angles(void *self, float *angles)
{
    assert(self == &engine);
    ++get_view_angles_calls;
    memcpy(angles, fake_engine_angles, sizeof(fake_engine_angles));
}

static void SDK_THISCALL set_view_angles(void *self, const float *angles)
{
    assert(self == &engine && isfinite(angles[0]) && fabsf(angles[0]) <= 89.0f &&
           fabsf(angles[0] - fake_engine_angles[0]) > 1e-6f);
    assert(angles[1] == fake_engine_angles[1] && angles[2] == fake_engine_angles[2]);
    ++set_view_angles_calls;
    memcpy(fake_engine_angles, angles, sizeof(fake_engine_angles));
}

static bool SDK_THISCALL player_info(void *self, int index, player_info_s *out)
{
    assert(self == &engine);
    if (index != 1)
        return false;
    strcpy(out->name, "Local");
    out->userID = LOCAL_USER;
    return true;
}

static int SDK_THISCALL player_index(void *self, int user)
{
    assert(self == &engine);
    return user == LOCAL_USER ? 1 : user;
}

static Slot lyt_slots[UNKNOWN_GetBaseEntity+1];
static Object lyt_proxy = {lyt_slots};
static bool lyt_fixture, retail_lyt, invalid_lyt, late_lyt;
static unsigned rules_reads;
static Player boss_player = {.vtable=base_slots, .team=3, .zombie_class=8};
// Fixture ABI must stay independent of the plugin enum, or a wrong slot passes both.
enum { RETAIL_CLASS = 1, RETAIL_NOTIFY = 2 };
static Slot boss_net_slots[3], first_net_slots[3];
static Object first_net = {first_net_slots};
static unsigned first_class_reads;
static void SDK_THISCALL unexpected_notification(void *self, int type)
{
    (void)self;
    (void)type;
    assert(!"Class lookup called a notification method");
}
static Object boss_net = {boss_net_slots};
static ClientClass boss_cls = {.m_pNetworkName="CTerrorPlayer"};
static void *SDK_THISCALL entity_at(void *self, int index)
{
    assert(self == &entities);
    if (lyt_fixture && index == 13) return &boss_player;
    if (lyt_fixture && index == 12) return &lyt_proxy;
    return index == 1 ? &player : NULL;
}

static void *SDK_THISCALL entity_from_handle(void *self, uint32_t handle)
{
    assert(self == &entities);
    if (handle == VM_HANDLE)
        return &vm;
    if (handle == SECOND_VM_HANDLE)
        return &vm_second;
    if (handle == ARMS_VM_HANDLE)
        return &vm_arms;
    return handle == WEAPON_HANDLE ? &weapon_entity : NULL;
}

static void select_viewmodel(ViewModel *viewmodel)
{
    current_vm = viewmodel;
    player.vm_handle = viewmodel == &vm ? VM_HANDLE : SECOND_VM_HANDLE;
}

static const int ak_model = 1, other_model = 2, smg_model = 3;
static unsigned char ak_header[240], smg_header[205780];
static bool missing_ak, missing_smg;
static void put_field(unsigned char *hdr, unsigned offset, unsigned value)
{
    memcpy(hdr+offset,&value,4);
}
static void init_models(void)
{
    static const unsigned fields[][3] = {
        {0,0x54534449,0x54534449},{4,49,49},{8,2878524923u,711419453u},
        {76,345972,222996},{156,86,92},{160,664,664},{188,47,38},
        {204,14,3},{224,4,1},{232,5,3},{236,325784,205204}
    };
    for (size_t i=0;i<sizeof(fields)/sizeof(fields[0]);++i) {
        put_field(ak_header,fields[i][0],fields[i][1]);
        put_field(smg_header,fields[i][0],fields[i][2]);
    }
    strcpy((char*)ak_header+12,"v_models/v_rifle_ak47.mdl");
    strcpy((char*)smg_header+12,"v_models/v_silenced_smg.mdl");
    const unsigned verts[]={8864,834,1639,1876};
    for(unsigned i=0;i<4;++i) put_field(smg_header,205252+i*148+80,verts[i]);
}
static int SDK_THISCALL model_index(void *self,const char *path)
{
    assert(self==&models);
    if (!strcmp(path,"models/v_models/v_rifle_ak47.mdl")) return 1;
    if (!strcmp(path,"models/v_models/v_silenced_smg.mdl")) return 3;
    return -1;
}
static const void *SDK_THISCALL studio_model(void *self,const void *model)
{
    assert(self==&models);
    if(model==&ak_model && !missing_ak) return ak_header;
    if(model==&smg_model && !missing_smg) return smg_header;
    return NULL;
}
static const void *SDK_THISCALL get_model(void *self, int id)
{
    assert(self == &models);
    return id == 1 ? &ak_model : id == 2 ? &other_model : id == 3 ? &smg_model : NULL;
}

static const char *SDK_THISCALL model_name(void *self, const void *model)
{
    assert(self == &models);
    if (model==&smg_model) return "models/v_models/v_silenced_smg.mdl";
    return model == &ak_model ? "models/v_models/v_rifle_ak47.mdl" : "models/v_models/v_pistol.mdl";
}

static void *SDK_THISCALL find_material(void *self, const char *name, const char *group,
                                            bool complain, const char *prefix)
{
    assert(self == &material_system && !strcmp(group, "Model textures") && !complain && !prefix);
    ++material_lookups;
    for (unsigned i = 0; i < sizeof(materials) / sizeof(*materials); ++i)
        if (!strcmp(name, materials[i].name))
            return &materials[i];
    return NULL;
}

static const char *SDK_THISCALL material_name(void *self)
{
    return ((Material *)self)->name;
}

static void *SDK_THISCALL find_var(void *self, const char *name, bool *found, bool complain)
{
    Material *mat = self;
    assert(!complain);
    *found = true;
    assert(mat == &materials[GLOW_SLOW] || mat == &materials[GLOW_FAST]);
    assert(!strcmp(name, "$color2"));
    return &mat->var;
}

static void SDK_THISCALL set_vec(void *self, float x, float y, float z)
{
    MaterialVar *var = self;
    ++var->calls;
    var->x = x;
    var->y = y;
    var->z = z;
}

static unsigned sound_index(const char *name)
{
    for (unsigned i = 0; i < SOUND_CUES; ++i)
        if (!strcmp(name, sound_names[i]))
            return i;
    fprintf(stderr, "Unrecognized sample: %s\n", name);
    abort();
}

static unsigned native_calls;
static unsigned deploy_plays;
static int recipient = 1;
static int SDK_THISCALL recipient_count(void *self) { (void)self; return 1; }
static int SDK_THISCALL recipient_index(void *self,int i) { (void)self; assert(i==0); return recipient; }
static void SDK_THISCALL native_emit(void *self, void *filter, int ent, int channel, const char *sample,
    float volume, int level, int flags, int pitch, const void *origin, const void *dir, void *origins,
    int update, float time, int speaker)
{
    if (strstr(sample, "deploy_1.wav") || !strcmp(sample, "AK47.Deploy")) {
        ++deploy_plays;
        return;
    }
    assert(self == &sound && filter == &player && ent == 1 && channel == 2 &&
           !strcmp(sample, "weapons/rifle_ak47/gunfire/rifle_fire_1.wav"));
    assert(volume == .5f && level == 70 && flags == 0 && pitch == 99 && origin == &vm &&
           dir == &weapon_entity && origins == &entities && update == 1 && time == .25f && speaker == -1);
    ++native_calls;
}

static bool SDK_THISCALL precache(void *self, const char *name, bool preload, bool ui)
{
    assert(self == &sound && preload && !ui);
    ++precache_calls[sound_index(name)];
    return true;
}

static void SDK_THISCALL ambient(void *self, const char *name, float volume, int pitch, int flags, float when)
{
    assert(self == &sound && pitch == 100 && !flags && when == 0.0f);
    const unsigned i = sound_index(name);
    assert(precache_calls[i] && ambient_sound_calls < sizeof(played_sounds) / sizeof(*played_sounds));
    played_sounds[ambient_sound_calls].volume = volume;
    const bool pulse = i < 10 && fabsf(volume - 0.95f) < 1e-6f;
    if (i >= 10) {
        assert(volume >= 0.54f && volume <= 1.001f);
    } else if (pulse) {
        assert(i < 4);
        ++pulse_calls;
    } else {
        near(volume, 1.00f, 1e-6);
    }
    played_sounds[ambient_sound_calls].cue = i;
    played_sounds[ambient_sound_calls++].pulse = pulse;
    ++sound_calls[i];
}

static void assert_single_evo_sound(unsigned before, unsigned stage, bool pulse)
{
    assert(stage >= 1 && stage <= 3);
    assert(ambient_sound_calls == before + 1);
    const unsigned base = 2 * (stage - 1), count = stage == 3 ? 3 : 2;
    assert(played_sounds[before].cue >= base && played_sounds[before].cue < base + count);
    assert(played_sounds[before].pulse == pulse);
}

static void *SDK_THISCALL find_cvar(void *self, const char *name)
{
    assert(self == &cvar);
    if (!strcmp(name, "volume") || !strcmp(name, "snd_mute_losefocus")) return NULL;
    if (!strcmp(name, "c_thirdpersonshoulder")) return &shoulder_mode;
    if (!strcmp(name, "l4n_vm_sway"))
        return &sway;
    const bool movex_name = !strcmp(name, "l4n_vm_allow_movex");
    assert(movex_name || !strcmp(name, "l4n_vm_allow_camera_animation"));
    if (!late_cvars_registered)
        return NULL;
    ++late_cvar_binds;
    return movex_name ? &movex : &camera_anim;
}

static void SDK_THISCALL set_int_cvar(void *self, int value)
{
    assert(self == &sway.iconvar || self == &movex.iconvar || self == &camera_anim.iconvar);
    FakeConVar *convar = (FakeConVar *)((char *)self - offsetof(FakeConVar, iconvar));
    FakeConVar *root = convar->parent;
    ++root->sets;
    root->integer = value;
    root->real = (float)value;
}

static void SDK_THISCALL original_override(void *self, void *view)
{
    ViewSetup *v = view;
    assert(self == &mode && v->sentinel == 4321.0f);
    ++override_calls;
    v->fov = 90.0f;
    memcpy(v->origin, camera_pos, sizeof(camera_pos));
    // Retail supplies CViewSetup angles with the native punch already applied.
    for (unsigned i = 0; i < 3; ++i)
        v->angles[i] = fake_engine_angles[i] + player.local.punch_angle[i];
    if (reenter_override) {
        reenter_override = false;
        METHOD(OverrideView, &mode, CLIENTMODE_OverrideView)(self, view);
    }
}

extern void SDK_THISCALL original_calc(void *, void *, const float *, const float *);
extern unsigned char smoke_origin_call_pair[];

static Slot install_preexisting_calc(void)
{
    unsigned char *jump = VirtualAlloc(NULL, 5, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    assert(jump);
    jump[0] = 0xe9;
    const uint32_t rel32 = (uintptr_t)original_calc - (uintptr_t)(jump + 5);
    memcpy(jump + 1, &rel32, sizeof(rel32));
    DWORD old;
    assert(VirtualProtect(jump, 5, PAGE_EXECUTE_READ, &old));
    assert(FlushInstructionCache(GetCurrentProcess(), jump, 5));
    MEMORY_BASIC_INFORMATION memory;
    assert(VirtualQuery(jump, &memory, sizeof(memory)) && memory.Type == MEM_PRIVATE &&
           memory.AllocationBase != (void *)GetModuleHandleW(NULL));
    return (Slot)(void *)jump;
}

static void disable_callpair_signature(void)
{
    // Change the encoding of mov ecx, esi without changing the fixture's behavior.
    unsigned char *mov = smoke_origin_call_pair + 4;
    assert(mov[0] == 0x8b && mov[1] == 0xce);
    DWORD old, ignored;
    assert(VirtualProtect(mov, 2, PAGE_EXECUTE_READWRITE, &old));
    mov[0] = 0x89;
    mov[1] = 0xf1;
    assert(VirtualProtect(mov, 2, old, &ignored));
    assert(FlushInstructionCache(GetCurrentProcess(), mov, 2));
}

__attribute__((used)) void __cdecl capture_calc(void *self, void *owner, const float *pos, const float *ang,
                                               float *bobbed_pos, float *lagged_ang)
{
    assert(self && owner == &player);
    ++calc_calls;
    last_calc_sequence = ((ViewModel *)self)->sequence;
    memcpy(last_eye_pos, pos, sizeof(last_eye_pos));
    memcpy(last_eye_ang, ang, sizeof(last_eye_ang));
    for (unsigned i = 0; i < 3; ++i) {
        bobbed_pos[i] = pos[i] + walk_bob[i];
        lagged_ang[i] = ang[i] + mouse_lag[i];
    }
}

__attribute__((used)) void *__cdecl capture_client_mode(void)
{
    assert(fake_client_engine == &engine);
    ++client_mode_calls;
    return &mode;
}

__attribute__((used)) void __cdecl capture_hud_process_input(bool active)
{
    ++hud_input_calls;
    last_hud_active = active;
}

extern void SDK_THISCALL fake_hud_process_input(void *, bool);

// Model the retail opcode boundaries in this executable's real PE sections.
__asm__(
    ".text\n"
    ".globl _fake_hud_process_input\n"
    "_fake_hud_process_input:\n"
    ".byte 0x55,0x8b,0xec\n"
    "call _fake_get_client_mode\n"
    "pushl 8(%ebp)\n"
    "call _capture_hud_process_input\n"
    "addl $4, %esp\n"
    "popl %ebp\n"
    "retl $4\n"
    "_fake_get_client_mode:\n"
    ".byte 0x8b,0x0d\n"
    ".long _fake_client_engine\n"
    ".byte 0x8b,0x01\n"
    "jmp _capture_client_mode\n"
    ".p2align 4\n"
    ".globl _original_calc\n"
    "_original_calc:\n"
    ".byte 0x55,0x8b,0xec\n"
    "subl $60, %esp\n"
    "pushl %esi\n"
    "movl %ecx, %esi\n"
    "leal -48(%ebp), %eax\n"
    "pushl %eax\n"
    "leal -60(%ebp), %eax\n"
    "pushl %eax\n"
    "pushl 16(%ebp)\n"
    "pushl 12(%ebp)\n"
    "pushl 8(%ebp)\n"
    "pushl %esi\n"
    "call _capture_calc\n"
    "addl $24, %esp\n"
    ".globl _smoke_origin_call_pair\n"
    "_smoke_origin_call_pair:\n"
    ".byte 0x8d,0x45,0xc4,0x50,0x8b,0xce\n"
    "call smoke_set_origin\n"
    ".byte 0x8d,0x4d,0xd0,0x51,0x8b,0xce\n"
    "call smoke_set_angles\n"
    "popl %esi\n"
    "leave\n"
    "retl $12\n"
    ".macro smoke_set_local name, offset, counter\n"
    "\\name:\n"
    ".byte 0x55,0x8b,0xec,0x56,0x57,0x8b,0x7d,0x08,0xf3,0x0f,0x10,0x07,0x8b,0xf1,0x0f,0x2e,0x86\n"
    ".long \\offset\n"
    ".byte 0x9f,0xf6,0xc4,0x44\n"
    "addl $\\offset, %esi\n"
    "xchgl %esi, %edi\n"
    "movsl\n"
    "movsl\n"
    "movsl\n"
    "incl \\counter\n"
    "popl %edi\n"
    "popl %esi\n"
    "leave\n"
    "retl $4\n"
    ".endm\n"
    "smoke_set_local smoke_set_origin, 0xa0, _local_origin_sets\n"
    "smoke_set_local smoke_set_angles, 0xc4, _local_angles_sets\n"
);

static int SDK_THISCALL lookup_attachment(void *self, const char *name)
{
    assert(self == &current_vm->renderable_vtable);
    ++lookup_calls;
    if (!strcmp(name, "evo_core")) {
        ++core_lookups;
        return PORTS + 1;
    }
    for (unsigned i = 0; i < PORTS; ++i)
        if (!strcmp(name, attachment_names[i]))
            return (int)i + 1;
    assert(false);
    return 0;
}

static bool SDK_THISCALL add_listener(void *self, void *listener, const char *name, bool server)
{
    assert(self == &event_manager && listener && (!game_listener || game_listener == listener) && !server);
    unsigned i = 0;
    while (i < GAME_EVENT_COUNT && strcmp(name, game_event_names[i]))
        ++i;
    assert(i < GAME_EVENT_COUNT && !(registered_events & (1u << i)));
    if (!event_table_ready) {
        ++failed_add_calls;
        return false;
    }
    registered_events |= 1u << i;
    game_listener = listener;
    ++add_calls;
    return true;
}

static void SDK_THISCALL remove_listener(void *self, void *listener)
{
    assert(self == &event_manager && listener == game_listener);
    game_listener = NULL;
    registered_events = 0;
    ++remove_calls;
}

static const char *SDK_THISCALL event_name(void *self) { return ((GameEvent *)self)->name; }

static int SDK_THISCALL event_int(void *self, const char *key, int fallback)
{
    GameEvent *e = self;
    if (!strcmp(key, "attacker") || (!strcmp(key, "userid") && !strcmp(e->name, "witch_killed")))
        return e->attacker;
    if (!strcmp(key, "userid") || !strcmp(key, "infected_id") || !strcmp(key, "witchid"))
        return e->victim;
    if (!strcmp(key, "entityid")) return e->entityid;
    if (!strcmp(key, "weapon_id"))
        return e->weapon_id;
    return fallback;
}

static bool SDK_THISCALL event_bool(void *self, const char *key, bool fallback)
{
    GameEvent *e = self;
    if (!strcmp(key, "abort"))
        return e->aborted;
    if (!strcmp(key, "minigun"))
        return e->minigun;
    if (!strcmp(key, "blast"))
        return e->blast;
    if (!strcmp(key, "melee_only"))
        return e->melee_only;
    return fallback;
}

static const char *SDK_THISCALL event_string(void *self, const char *key, const char *fallback)
{
    GameEvent *e = self;
    if (!strcmp(key, "weapon") && e->weapon)
        return e->weapon;
    if (!strcmp(key, "victimname") && e->victim_name)
        return e->victim_name;
    return fallback;
}

#define PROP(name, kind, object, field) \
    {.m_pVarName = name, .m_RecvType = kind, .m_Offset = offsetof(object, field)}
#define TABLE(name, props) \
    {.m_pNetTableName = name, .m_pProps = props, .m_nProps = sizeof(props) / sizeof(*(props))}

static RecvProp pose_props[] = { {.m_pVarName = "000", .m_RecvType = SDK_DPT_FLOAT} };
static RecvTable pose_array = TABLE("pose_array", pose_props);
static RecvProp anim_props[] = {
    {.m_pVarName = "m_flPoseParameter", .m_RecvType = SDK_DPT_DATATABLE,
     .m_pDataTable = &pose_array, .m_Offset = offsetof(ViewModel, pose)}
};
static RecvTable anim_table = TABLE("DT_BaseAnimating", anim_props);
static RecvProp vm_props[] = {
    PROP("m_nModelIndex", SDK_DPT_INT, ViewModel, model),
    PROP("m_nBody", SDK_DPT_INT, ViewModel, body),
    PROP("m_nSequence", SDK_DPT_INT, ViewModel, sequence),
    PROP("m_nLayerSequence", SDK_DPT_INT, ViewModel, layer_sequence),
    {.m_pVarName = "baseclass", .m_RecvType = SDK_DPT_DATATABLE, .m_pDataTable = &anim_table}
};
static RecvTable vm_table = TABLE("DT_BaseViewModel", vm_props);
static RecvProp base_player_props[] = {
    {.m_pVarName = "m_hViewModel[0]", .m_RecvType = SDK_DPT_INT, .m_bInsideArray = true,
     .m_Offset = RETAIL_VIEWMODEL_OFFSET},
    {.m_pVarName = "m_hViewModel[1]", .m_RecvType = SDK_DPT_INT, .m_bInsideArray = true,
     .m_Offset = RETAIL_VIEWMODEL_OFFSET + 4},
    {.m_pVarName = "m_hViewModel", .m_RecvType = SDK_DPT_ARRAY}
};
static RecvTable base_player_table = TABLE("DT_BasePlayer", base_player_props);
static RecvProp local_props[] = {PROP("m_vecPunchAngle", SDK_DPT_VECTOR, PlayerLocalData, punch_angle)};
static RecvTable local_table = TABLE("DT_Local", local_props);
static RecvProp player_props[] = {
    {.m_pVarName = "baseclass", .m_RecvType = SDK_DPT_DATATABLE, .m_pDataTable = &base_player_table},
    {.m_pVarName = "m_Local", .m_RecvType = SDK_DPT_DATATABLE, .m_pDataTable = &local_table,
     .m_Offset = offsetof(Player, local)},
    PROP("m_hActiveWeapon", SDK_DPT_INT, Player, weapon_handle),
    PROP("m_isIncapacitated", SDK_DPT_INT, Player, incap),
    PROP("m_iTeamNum", SDK_DPT_INT, Player, team),
    PROP("m_zombieClass", SDK_DPT_INT, Player, zombie_class),
    PROP("m_lifeState", SDK_DPT_INT, Player, life)
};
static RecvTable player_table = TABLE("DT_TerrorPlayer", player_props);
static RecvProp weapon_props[] = {
    PROP("m_bInReload", SDK_DPT_INT, Weapon, reload), PROP("m_iClip1", SDK_DPT_INT, Weapon, clip)
};
static RecvTable weapon_table = TABLE("DT_TerrorWeapon", weapon_props);
static ClientClass weapon_class = {.m_pRecvTable = &weapon_table, .m_pNetworkName="CRifle_AK47"};
static Slot weapon_net_slots[3];
static Object weapon_net = {weapon_net_slots};
static const ClientClass *SDK_THISCALL weapon_class_of(void *self)
{
    assert(self==&weapon_net);
    return &weapon_class;
}
static void *SDK_THISCALL weapon_network(void *self,int index)
{
    assert(self==&entities);
    return index==WEAPON_HANDLE && current_vm->model!=2 ? &weapon_net : NULL;
}
static ClientClass vm_class = {.m_pRecvTable = &vm_table, .m_pNext = &weapon_class};
static ClientClass player_class = {.m_pRecvTable = &player_table, .m_pNext = &vm_class};

static struct { int pad; char hud[15][128]; } fake_rules;
static void __cdecl lyt_rules_proxy(const RecvProp *p, void **out, void *data, int id)
{
    assert(p && data == &lyt_proxy && id == 12);
    ++rules_reads;
    *out = &fake_rules;
}
static RecvProp lyt_elem = {.m_RecvType=4, .m_StringBufferSize=128, .m_Offset=4};
static RecvProp lyt_text[] = {{.m_pVarName="m_szScriptedHUDStringSet", .m_RecvType=SDK_DPT_ARRAY,
    .m_nElements=15, .m_ElementStride=128, .m_pArrayProp=&lyt_elem}};
// Match the 0.35.31 retail trace (50 props, array base 0, count 15,
// stride 128, NULL descriptor) using the SDK's adjacent varTemplate.
static RecvProp retail_text[50];
static RecvTable lyt_table = TABLE("DT_TerrorGameRules",lyt_text);
static RecvProp lyt_props[] = {{.m_pVarName="terror_gamerules_data", .m_RecvType=SDK_DPT_DATATABLE,
    .m_DataTableProxyFn=lyt_rules_proxy, .m_pDataTable=&lyt_table}};
static RecvTable lyt_proxy_table = TABLE("DT_TerrorGameRulesProxy",lyt_props);
static ClientClass lyt_class = {.m_pRecvTable=&lyt_proxy_table, .m_pNetworkName="CTerrorGameRulesProxy"};
static const ClientClass *SDK_THISCALL lyt_class_of(void *self)
{
    if (self == &first_net) {
        ++first_class_reads;
        return &player_class;
    }
    if (self == &boss_net) return &boss_cls;
    assert(self == &lyt_proxy);
    return &lyt_class;
}
static void *SDK_THISCALL lyt_network(void *self, int index)
{
    assert(self == &entities);
    if (index==WEAPON_HANDLE) return weapon_network(self,index);
    // These are retired NPC slots: even a diagnostic lookup is a failure.
    assert(index != 901 && index != 902 && index != 903);
    if (index == 1) return &first_net;
    if (index == 13) return &boss_net;
    return index == 12 ? &lyt_proxy : NULL;
}
static const ClientClass *SDK_THISCALL get_classes(void *self)
{
    assert(self == &client);
    return classes_ready ? &player_class : NULL;
}

static void SDK_THISCALL original_model_draw(void *self, const void *state, const void *info, void *bones)
{
    assert(self == &model_render && !context_refs && !expected_probe_reads);
    captured_draw_state = state;
    captured_draw_info = info;
    if (info) memcpy(&captured_body, (const char *)info + 0x38, sizeof(captured_body));
    if (capture_draw_count) {
        assert(bones && capture_draw_count <= sizeof(captured_draw_bones) / sizeof(captured_draw_bones[0]));
        captured_draw_copy = bones != capture_draw_source;
        memcpy(captured_draw_bones, bones, capture_draw_count * sizeof(captured_draw_bones[0]));
    } else if (capture_draw_source == NULL) {
        captured_draw_copy = bones != NULL;
    }
    last_draw_sequence = current_vm->sequence;
    last_draw_overlay_sequence = current_vm->anim_overlay_count > 0 ? current_vm->vm_layers[0].sequence : -1;
    ++model_draws;
}

static void *SDK_THISCALL get_render_context(void *self)
{
    assert(self == &material_system && !context_refs);
    ++render_context_calls;
    probe_context = expected_probe_reads != 0;
    if (!probe_context) {
        assert(model_draws > context_draw);
        context_draw = model_draws;
    }
    context_refs = 1;
    context_flushed = false;
    matrix_reads = pose_reads = 0;
    return &render_context;
}

static void SDK_THISCALL get_matrix(void *self, int type, float *out)
{
    assert(self == &render_context && context_refs == 1 && !context_flushed);
    assert(type == MATERIAL_VIEW + (int)matrix_reads && matrix_reads < 2);
    static const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    memcpy(out, type == MATERIAL_VIEW ? render_view : identity, sizeof(identity));
    ++matrix_reads;
}

static const float smoke_base[3][4] = {{0, 0, 1, 7}, {1, 0, 0, 8}, {0, 1, 0, 9}};
static const float smoke_core_local[3][4] = {{0, -1, 0, 0}, {1, 0, 0, 3.49f}, {0, 0, 1, 4.08f}};

static bool SDK_THISCALL get_attachment_matrix(void *self, int index, float mat[3][4])
{
    assert(self == &current_vm->renderable_vtable);
    assert(matrix_reads == 2 && !context_flushed);
    assert(context_refs == 1 && index == (int)pose_reads + 1);
    const float pose[3][4] = {{1, 0, 0, 0}, {0, 1, 0, (float)index}, {0, 0, 1, 0}};
    if (index == PORTS + 1) {
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned c = 0; c < 4; ++c)
                mat[r][c] = smoke_base[r][0] * smoke_core_local[0][c] +
                            smoke_base[r][1] * smoke_core_local[1][c] +
                            smoke_base[r][2] * smoke_core_local[2][c] +
                            (c == 3 ? smoke_base[r][3] : 0.0f);
    } else {
        memcpy(mat, pose, sizeof(pose));
    }
    ++pose_reads;
    return true;
}

static bool SDK_THISCALL setup_viewmodel_bones(void *self, void *out, int max_bones, int mask, float curtime)
{
    assert(self == &current_vm->renderable_vtable && !context_refs);
    assert(out && max_bones == 256 && mask == 0x7FF00 && curtime == fixture_curtime);
    assert(current_vm->sequence == VM_SEQ_IDLE);
    ++setup_bones_calls;
    if (!setup_bones_pose)
        return false;
    memcpy(out, setup_bones_pose, FIXTURE_BONE_COUNT * sizeof(*setup_bones_pose));
    return true;
}

static void SDK_THISCALL flush_render_context(void *self, bool hardware)
{
    assert(self == &render_context && !probe_context && !hardware && pose_reads == expected_pose_reads &&
           matrix_reads == expected_vfx_matrix_reads && !context_flushed);
    context_flushed = true;
}

static void *SDK_THISCALL get_render_queue(void *self)
{
    assert(self == &render_context && context_refs == 1 && context_flushed);
    return queue_enabled ? &render_queue : NULL;
}

static int SDK_THISCALL release_render_context(void *self)
{
    assert(self == &render_context && context_refs == 1);
    if (probe_context) {
        assert(!context_flushed && matrix_reads == expected_probe_reads && !pose_reads);
        expected_probe_reads = 0;
    } else {
        assert(context_flushed);
    }
    return (int)--context_refs;
}

typedef int (SDK_THISCALL *FunctorRef)(void *);
typedef void (SDK_THISCALL *FunctorInvoke)(void *);

static void SDK_THISCALL queue_functor(void *self, void *functor)
{
    assert(self == &render_queue && context_refs == 1 && !queued_functor);
    assert(METHOD(FunctorRef, functor, FUNCTOR_AddRef)(functor) == 2);
    queued_functor = functor;
    assert(METHOD(FunctorRef, functor, FUNCTOR_Release)(functor) == 1);
}

static HRESULT STDMETHODCALLTYPE reject_viewport(IDirect3DDevice9 *dev, D3DVIEWPORT9 *viewport)
{
    (void)dev;
    (void)viewport;
    ++d3d9_attempts;
    return D3DERR_INVALIDCALL;
}

static MockDevice d3d9_device;

__declspec(dllexport) void *__cdecl CreateInterface(const char *name, int *result)
{
    const struct { const char *name; void *object; const bool *ready; } factories[] = {
        {"VEngineClient013", &engine, &engine_factory_ready},
        {"VEngineVGui001", &gui, &engine_factory_ready},
        {"VModelInfoClient004", &models, &engine_factory_ready},
        {"VEngineModel016", &model_render, &engine_factory_ready},
        {"IEngineSoundClient003", &sound, &engine_factory_ready},
        {"GAMEEVENTSMANAGER002", &event_manager, &engine_factory_ready},
        {"VClient016", &client, &client_factory_ready},
        {"VClientEntityList003", &entities, &client_factory_ready},
        {"VMaterialSystem080", &material_system, &engine_factory_ready},
        {"VEngineCvar007", &cvar, &engine_factory_ready},
    };
    for (unsigned i = 0; i < sizeof(factories) / sizeof(*factories); ++i) {
        if (*factories[i].ready && !strcmp(factories[i].name, name)) {
            if (result)
                *result = 0;
            return factories[i].object;
        }
    }
    if (result)
        *result = 1;
    return NULL;
}

static const float *SDK_THISCALL fixture_punch(void *self)
{
    return ((Player *)self)->local.punch_angle;
}

static void SDK_THISCALL fixture_format(void *self, int index, float mat[3][4])
{
    (void)self;
    (void)index;
    mat[0][3] += 1.0f;
}

static void install_fixtures(void)
{
    INSTALL(engine_slots, ENGINE_IsConnected, engine_connected);
    INSTALL(engine_slots, ENGINE_IsInGame, engine_connected);
    INSTALL(engine_slots, ENGINE_GetLocalPlayer, local_index);
    INSTALL(engine_slots, ENGINE_GetViewAngles, get_view_angles);
    INSTALL(engine_slots, ENGINE_SetViewAngles, set_view_angles);
    INSTALL(engine_slots, ENGINE013_GetLevelName, level_name);
    INSTALL(engine_slots, ENGINE_GetPlayerInfo, player_info);
    INSTALL(engine_slots, ENGINE_GetPlayerForUserID, player_index);
    INSTALL(gui_slots, 1, unexpected_get_panel);
    INSTALL(gui_slots, 2, ui_visible);
    INSTALL(client_slots, CLIENT016_GetAllClasses, get_classes);
    INSTALL(client_slots, CLIENT016_HudProcessInput, fake_hud_process_input);
    INSTALL(mode_slots, CLIENTMODE_OverrideView, original_override);
    preexisting_calc = install_preexisting_calc();
    INSTALL(base_slots, PLAYER_GetPunchAngle, fixture_punch);
    INSTALL(vm_slots, PVM_FormatViewModelAttachment, fixture_format);
    INSTALL(second_vm_slots, PVM_FormatViewModelAttachment, fixture_format);
    INSTALL(vm_slots, PVM_CalcViewModelView, preexisting_calc);
    INSTALL(second_vm_slots, PVM_CalcViewModelView, original_calc);
    INSTALL(vm_slots, UNKNOWN_GetBaseEntity, get_base);
    INSTALL(second_vm_slots, UNKNOWN_GetBaseEntity, get_base);
    INSTALL(base_slots, UNKNOWN_GetBaseEntity, get_base);
    INSTALL(renderable_slots, RENDERABLE_LookupAttachment, lookup_attachment);
    INSTALL(renderable_slots, RENDERABLE_GetAttachmentMatrix, get_attachment_matrix);
    INSTALL(renderable_slots, RENDERABLE_SetupBones, setup_viewmodel_bones);
    INSTALL(entity_slots, ENTS_GetClientEntity, entity_at);
    INSTALL(entity_slots, ENTS_GetClientEntityFromHandle, entity_from_handle);
    INSTALL(event_manager_slots, EVENTS_AddListener, add_listener);
    INSTALL(event_manager_slots, EVENTS_RemoveListener, remove_listener);
    INSTALL(event_slots, EVENT_GetName, event_name);
    INSTALL(event_slots, EVENT_GetBool, event_bool);
    INSTALL(event_slots, EVENT_GetInt, event_int);
    INSTALL(event_slots, EVENT_GetString, event_string);
    init_models();
    INSTALL(weapon_net_slots, NETWORKABLE_GetClientClass, weapon_class_of);
    INSTALL(entity_slots, ENTS_GetClientNetworkable, weapon_network);
    INSTALL(model_slots, MODEL_GetModelIndex, model_index);
    INSTALL(model_slots, MODEL_GetStudiomodel, studio_model);
    INSTALL(model_slots, MODEL_GetModel, get_model);
    INSTALL(model_slots, MODEL_GetModelName, model_name);
    INSTALL(matsys_slots, MATSYS080_FindMaterial, find_material);
    INSTALL(matsys_slots, MATSYS080_GetRenderContext, get_render_context);
    INSTALL(draw_slots, MODELRENDER_DrawModelExecute, original_model_draw);
    INSTALL(ctx_slots, MATCTX_GetMatrix_VMatrix, get_matrix);
    INSTALL(ctx_slots, MATCTX_Flush, flush_render_context);
    INSTALL(ctx_slots, MATCTX_GetCallQueue, get_render_queue);
    INSTALL(ctx_slots, MATCTX_Release, release_render_context);
    INSTALL(queue_slots, CALLQUEUE_QueueFunctorInternal, queue_functor);
    INSTALL(material_slots, MAT_GetName, material_name);
    INSTALL(material_slots, MAT_GetMappingWidth, mapping_width);
    INSTALL(material_slots, MAT_FindVar, find_var);
    INSTALL(var_slots, MATVAR_SetVecValue_3, set_vec);
    INSTALL(cvar_slots, CVAR_FindVar, find_cvar);
    INSTALL(iconvar_slots, ICONVAR_SetValue_Int, set_int_cvar);
    INSTALL(sound_slots, SOUND_EmitSound, native_emit);
    INSTALL(sound_slots, SOUND_PrecacheSound, precache);
    INSTALL(sound_slots, SOUND_EmitAmbientSound, ambient);
}

static HMODULE WINAPI fake_module_handle(LPCWSTR name)
{
    return GetModuleHandleW(name && !wcscmp(name, L"vstdlib.dll") ? NULL : name);
}

static BOOL WINAPI fake_frequency(LARGE_INTEGER *out) { out->QuadPart = 1000; return TRUE; }
static ULONGLONG WINAPI fake_tick_count(void) { return clock_ms; }

static BOOL WINAPI fake_counter(LARGE_INTEGER *out)
{
    ++counter_calls;
    out->QuadPart = (LONGLONG)clock_ms;
    return TRUE;
}

static HWND WINAPI fake_foreground(void)
{
    return (HWND)(uintptr_t)(focused ? 1 : 2);
}

static DWORD WINAPI fake_window_pid(HWND window, DWORD *pid)
{
    assert((uintptr_t)window == (focused ? 1u : 2u));
    *pid = GetCurrentProcessId() + !focused;
    return 1;
}

static SHORT WINAPI fake_key_state(int key)
{
    assert(key > 0 && key < 256);
    return keys[key] ? (SHORT)0x8000u : 0;
}

static BOOL WINAPI fake_cursor(PCURSORINFO cursor)
{
    assert(cursor->cbSize == sizeof(*cursor));
    cursor->flags = cursor_visible ? CURSOR_SHOWING : 0;
    return TRUE;
}

// Replace Windows fixture imports on the loaded test DLL only.
static bool replace_import(HMODULE dll, const char *name, uintptr_t replacement)
{
    unsigned char *image = (unsigned char *)dll;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)image;
    assert(dos->e_magic == IMAGE_DOS_SIGNATURE);
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(image + dos->e_lfanew);
    assert(nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.Machine == IMAGE_FILE_MACHINE_I386);
    const DWORD rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    assert(rva);
    const IMAGE_IMPORT_DESCRIPTOR *section = (const IMAGE_IMPORT_DESCRIPTOR *)(image + rva);
    for (; section->Name; ++section) {
        if (!section->OriginalFirstThunk)
            continue;
        const IMAGE_THUNK_DATA32 *lookup = (const IMAGE_THUNK_DATA32 *)(image + section->OriginalFirstThunk);
        IMAGE_THUNK_DATA32 *iat = (IMAGE_THUNK_DATA32 *)(image + section->FirstThunk);
        for (; lookup->u1.AddressOfData; ++lookup, ++iat) {
            if (IMAGE_SNAP_BY_ORDINAL32(lookup->u1.Ordinal))
                continue;
            const IMAGE_IMPORT_BY_NAME *found = (const IMAGE_IMPORT_BY_NAME *)(image + lookup->u1.AddressOfData);
            if (strcmp((const char *)found->Name, name))
                continue;
            DWORD protection, ignored;
            assert(VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), PAGE_READWRITE, &protection));
            iat->u1.Function = (DWORD)replacement;
            assert(VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), protection, &ignored));
            return true;
        }
    }
    fprintf(stderr, "Missing smoke import: %s\n", name);
    return false;
}

static void make_path(wchar_t path[1024], const wchar_t *suffix)
{
    const DWORD count = GetModuleFileNameW(NULL, path, 1024);
    assert(count && count < 1024);
    wchar_t *slash = wcsrchr(path, L'\\');
    assert(slash && (size_t)(slash + 1 - path) + wcslen(suffix) < 1024);
    wcscpy(slash + 1, suffix);
}

static HMODULE load_plugin(void)
{
    wchar_t path[1024];
    make_path(path, L"Kanouaya_Skin.dll");
    HMODULE dll = LoadLibraryW(path);
    if (!dll)
        fprintf(stderr, "LoadLibraryW failed: %lu\n", (unsigned long)GetLastError());
    assert(dll);
    const struct { const char *name; uintptr_t fn; } hooks[] = {
        {"GetModuleHandleW", (uintptr_t)fake_module_handle},
        {"QueryPerformanceCounter", (uintptr_t)fake_counter},
        {"QueryPerformanceFrequency", (uintptr_t)fake_frequency},
        {"GetTickCount64", (uintptr_t)fake_tick_count},
        {"GetForegroundWindow", (uintptr_t)fake_foreground},
        {"GetWindowThreadProcessId", (uintptr_t)fake_window_pid},
        {"GetAsyncKeyState", (uintptr_t)fake_key_state},
        {"GetCursorInfo", (uintptr_t)fake_cursor},
    };
    for (unsigned i = 0; i < sizeof(hooks) / sizeof(*hooks); ++i)
        assert(replace_import(dll, hooks[i].name, hooks[i].fn));
    typedef void *(__cdecl *GetInstance)(void);
    GetInstance get_instance = (GetInstance)(void *)GetProcAddress(dll, "GetL4NPluginInstance");
    assert(get_instance && (instance = get_instance()));
    typedef unsigned (SDK_THISCALL *GetVersion)(void *);
    assert(METHOD(GetVersion, instance, L4N_GetInterfaceVersion)(instance) == 2);
    typedef const char *(SDK_THISCALL *GetPluginVersion)(void *);
    assert(!strcmp(METHOD(GetPluginVersion, instance, L4N_GetName)(instance), "Kanouaya的皮肤"));
    assert(!strcmp(METHOD(GetPluginVersion, instance, L4N_GetVersion)(instance), "0.9.8"));
    return dll;
}

static void module_loaded(const char *name)
{
    const HMODULE host = GetModuleHandleW(NULL);
    assert(host && GetProcAddress(host, "CreateInterface"));
    METHOD(ModuleLoaded, instance, L4N_OnModuleLoaded)(instance, name, (uintptr_t)host);
}

static const char *menu(bool title)
{
    const char *result = METHOD(RequestMenu, instance, L4N_RequestHudMenu)(instance, title);
    assert(result);
    return result;
}

static ViewSetup frame_view(unsigned elapsed_ms)
{
    clock_ms += elapsed_ms;
    ViewSetup view = {.fov = -123.0f, .sentinel = 4321.0f};
    METHOD(OverrideView, &mode, CLIENTMODE_OverrideView)(&mode, &view);
    assert(view.sentinel == 4321.0f);
    return view;
}

static float frame(unsigned elapsed_ms)
{
    return frame_view(elapsed_ms).fov;
}

static void emit_event(GameEvent event)
{
    assert(game_listener);
    event.vtable = event_slots;
    typedef void (SDK_THISCALL *Fire)(void *, void *);
    METHOD(Fire, game_listener, LISTENER_FireGameEvent)(game_listener, &event);
}

typedef struct {
    HudAction callback;
    unsigned id;
} HudItem;

#define ARRAY_COUNT(a) (sizeof(a) / sizeof(*(a)))

static void check_hud_page(const char *source, const char *title, bool refresh,
                           const char *const labels[], unsigned count, HudItem items[])
{
    char expected[256];
    assert(source && count <= 9);
    snprintf(expected, sizeof(expected), "\"%s\" {\n%s", title, refresh ? "\t\"_refresh\" \"1\"\n" : "");
    if (strncmp(source, expected, strlen(expected)))
        fprintf(stderr, "Expected HUD header: %sActual HUD: %s\n", expected, source);
    assert(!strncmp(source, expected, strlen(expected)));
    const char *row = source + strlen(expected);
    for (unsigned i = 0; i < count; ++i) {
        snprintf(expected, sizeof(expected), "\t\"%s\" { ", labels[i]);
        assert(!strncmp(row, expected, strlen(expected)));
        row += strlen(expected);
        unsigned address, id;
        int length = 0;
        assert(sscanf(row, "\"callback\" \"0x%x\" \"user_data\" \"0x%x\" }%n",
                      &address, &id, &length) == 2 && address && id && length > 0);
        assert(row[length] == '\n');
        row += length + 1;
        if (items)
            items[i] = (HudItem){(HudAction)(uintptr_t)address, id};
    }
    // Only the requested options, with two scalar properties each. Any static
    // submenu, empty block, misplaced _refresh or additional option fails here.
    assert(!strcmp(row, "}\n"));
}

static const char *click(HudItem item)
{
    const char *result = item.callback((void *)(uintptr_t)item.id);
    assert(result);
    return result;
}

static const char *const root_labels[] = {"平行步枪最高段位","R-99派对终结者"};
static const char *const flatline_labels[] = {"外观", "瞄具", "进化", "音效", "杂项"};
static const char *const recolor_labels[] = {"最高段位（当前）", "散热器", "重金属", "过热", "返回"};

static void check_flatline(const char *source, HudItem items[5])
{
    check_hud_page(source, "平行步枪最高段位", true, flatline_labels, ARRAY_COUNT(flatline_labels), items);
}

static void open_flatline(HudItem items[5])
{
    HudItem root[2];
    check_hud_page(menu(false), "Kanouaya的皮肤", false, root_labels, ARRAY_COUNT(root_labels), root);
    check_flatline(click(root[0]), items);
}

static void check_appearance_page(const char *source, unsigned metal, unsigned gloss, const char *recolor, HudItem items[7])
{
    char metal_label[32], gloss_label[32];
    snprintf(metal_label, sizeof(metal_label), "金属度：%u%%", metal);
    snprintf(gloss_label, sizeof(gloss_label), "高光度：%u%%", gloss);
    const char *const labels[] = {recolor, metal_label, gloss_label, "暗处亮度：100%", "特效亮度：100%", "随机换色：关", "返回"};
    check_hud_page(source, "外观", true, labels, ARRAY_COUNT(labels), items);
}

static const char *open_evo(void)
{
    HudItem flatline[5];
    open_flatline(flatline);
    return click(flatline[2]);
}

static void evo_title(char *out, size_t size, unsigned score, unsigned stage, unsigned encore)
{
    snprintf(out, size, "进化 · 阶段 %u | 积分 %u | Encore %u", stage, score, encore);
}

static void check_evo_page(const char *source, bool refresh, unsigned score, unsigned stage,
                           unsigned encore, bool one_kill, HudItem items[7])
{
    char heading[128];
    evo_title(heading, sizeof(heading), score, stage, encore);
    const char *const labels[] = {
        "一键触发", "重置本局积分",
        one_kill ? "杀一测试：开" : "杀一测试：关", "满阶段进化：开", "自定义进化", "默认满级：关", "返回"
    };
    check_hud_page(source, heading, refresh, labels, ARRAY_COUNT(labels), items);
}

static void assert_score(unsigned score, unsigned stage, unsigned encore)
{
    const char *source = open_evo();
    check_evo_page(source, true, score, stage, encore,
                   strstr(source, "\"杀一测试：开\"") != NULL, NULL);
}

static void assert_shell(double red, double green, double blue, double tolerance)
{
    for (unsigned i = GLOW_SLOW; i <= GLOW_FAST; ++i) {
        const MaterialVar *var = &materials[i].var;
        assert(var->calls);
        near(var->x, red, tolerance);
        near(var->y, green, tolerance);
        near(var->z, blue, tolerance);
    }
}

static void assert_idle_shell(unsigned stage)
{
    const double base[][3] = {{0, 0, 0}, {0.22, 0.08, 0.36}, {0.38, 0.14, 0.62}, {0.55, 0.22, 0.88}};
    const double scale = materials[GLOW_FAST].var.z / base[stage][2];
    assert(scale >= 0.55 - 1e-6 && scale <= 1.0 + 1e-6);
    assert_shell(base[stage][0] * scale, base[stage][1] * scale, base[stage][2] * scale, 1e-6);
}

static void test_bind_and_evo(void)
{
    assert(!game_listener && mode_slots[CLIENTMODE_OverrideView] == (Slot)original_override);
    METHOD(Launch, instance, L4N_OnGameLaunch)(instance);
    assert(!game_listener && mode_slots[CLIENTMODE_OverrideView] == (Slot)original_override);
    assert(!strcmp(menu(true), "Kanouaya的皮肤"));
    const char *empty = menu(false);
    assert(empty && !strstr(empty,root_labels[0]) && !strstr(empty,root_labels[1]));

    engine_factory_ready = true;
    module_loaded("engine.dll");
    METHOD(DeviceCreated, instance, L4N_OnD3DDeviceCreated)(instance, NULL, false);
    assert(!game_listener && !add_calls && failed_add_calls >= GAME_EVENT_COUNT);
    assert(client_slots[CLIENT016_HudProcessInput] == (Slot)fake_hud_process_input);
    client_factory_ready = true;
    module_loaded("client");
    assert(!fake_client_engine && !client_mode_calls && !hud_input_calls);
    assert(client_slots[CLIENT016_HudProcessInput] != (Slot)fake_hud_process_input);
    module_loaded("materialsystem");
    const unsigned failures = failed_add_calls;
    module_loaded("unrelated.dll");
    assert(failed_add_calls == failures);
    menu(false); // A regular init attempt also has to honor the NULL engine guard.
    assert(!client_mode_calls && !game_listener && !registered_events);
    assert(mode_slots[CLIENTMODE_OverrideView] == (Slot)original_override);

    fake_client_engine = &engine;
    event_table_ready = classes_ready = true;
    METHOD(HudProcessInput, &client, CLIENT016_HudProcessInput)(&client, true);
    assert(mode_slots[CLIENTMODE_OverrideView] != (Slot)original_override);
    assert(game_listener && add_calls == GAME_EVENT_COUNT && registered_events == ALL_GAME_EVENTS);
    assert(client_slots[CLIENT016_HudProcessInput] == (Slot)fake_hud_process_input);
    assert(client_mode_calls == 2 && hud_input_calls == 1 && last_hud_active);
    assert(vm_slots[PVM_CalcViewModelView] == preexisting_calc);
    for (unsigned i = 0; i < sizeof(vm.pose) / sizeof(*vm.pose); ++i)
        vm.pose[i] = -1.0f;
    check_evo_page(open_evo(), true, 0, 0, 0, false, NULL);
    HudItem owned_root[2];
    check_hud_page(menu(false),"Kanouaya的皮肤",false,root_labels,2,owned_root);
    missing_ak=true;
    const char *only_smg=menu(false);
    assert(!strstr(only_smg,root_labels[0]) && strstr(only_smg,root_labels[1]));
    assert(!strstr(click(owned_root[0]),"换色"));
    missing_smg=true;
    empty=menu(false);
    assert(!strstr(empty,root_labels[0]) && !strstr(empty,root_labels[1]));
    missing_ak=false;
    const char *only_ak=menu(false);
    assert(strstr(only_ak,root_labels[0]) && !strstr(only_ak,root_labels[1]));
    missing_smg=false;
    ak_header[8]^=1; smg_header[8]^=1;
    empty=menu(false);
    assert(!strstr(empty,root_labels[0]) && !strstr(empty,root_labels[1]));
    assert(vm_slots[PVM_CalcViewModelView]==preexisting_calc);
    emit_event((GameEvent){.name="infected_death",.attacker=LOCAL_USER,.weapon_id=26,.victim=822});
    emit_event((GameEvent){.name="infected_death",.attacker=LOCAL_USER,.weapon_id=7,.victim=823});
    init_models();
    assert_score(0,0,0);
    puts("PASS ownership: HUD both/single/none, stale action, foreign checksum, no ADS or progression");
    const unsigned calls_before = override_calls, counters_before = counter_calls;
    reenter_override = true;
    near(frame(20), 90, 1e-6);
    assert(override_calls == calls_before + 2 && counter_calls == counters_before + 1);
    typedef const float *(SDK_THISCALL *GetPunch)(void *);
    typedef void (SDK_THISCALL *FormatAttachment)(void *, int, float (*)[4]);
    assert(base_slots[PLAYER_GetPunchAngle] != (Slot)fixture_punch);
    assert(METHOD(GetPunch, &player, PLAYER_GetPunchAngle)(&player) == player.local.punch_angle);
    assert(vm_slots[PVM_FormatViewModelAttachment] != (Slot)fixture_format);
    float attachment[3][4] = {{0}};
    METHOD(FormatAttachment, &vm, PVM_FormatViewModelAttachment)(&vm, 0, attachment);
    near(attachment[0][3], 1, 1e-6);
    assert(vm_slots[PVM_CalcViewModelView] != preexisting_calc);
    assert_shell(0, 0, 0, 1e-6);
    for (unsigned i = 0; i < VENT_BONE_COUNT; ++i)
        near(vm.pose[i], vent_idle_table[0][0][i], 1e-6);
    for (unsigned i = VENT_BONE_COUNT; i < sizeof(vm.pose) / sizeof(*vm.pose); ++i)
        assert(vm.pose[i] == -1.0f);
    const unsigned initial_slow_writes = materials[GLOW_SLOW].var.calls;
    const unsigned initial_fast_writes = materials[GLOW_FAST].var.calls;
    const unsigned initial_lookups = lookup_calls;
    const unsigned initial_material_lookups = material_lookups;
    assert(initial_material_lookups == 2 + 6);
    for (unsigned i = 0; i < 6; ++i)
        assert(width_calls[i] == 1);
    frame(20);
    assert(materials[GLOW_SLOW].var.calls == initial_slow_writes &&
           materials[GLOW_FAST].var.calls == initial_fast_writes);
    assert(lookup_calls == initial_lookups);
    assert(material_lookups == initial_material_lookups);
    for (unsigned i = 0; i < VENT_BONE_COUNT; ++i)
        near(vm.pose[i], 0.4 * vent_idle_table[0][0][i] + 0.6 * vent_idle_table[0][1][i], 1e-6);
    assert(vm.body == 0);
    vm.body = 99;
    vm.pose[0] = -1;
    const float eye[3] = {0};
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, eye, eye);
    assert(vm.body == 0);
    near(vm.pose[0], 0.4 * vent_idle_table[0][0][0] + 0.6 * vent_idle_table[0][1][0], 1e-6);
    for (unsigned i = 0; i < SOUND_CUES; ++i)
        assert(precache_calls[i] == 1);
    puts("PASS retail launch order, NULL engine guard, first HudProcessInput binding and retirement, viewmodel handle at 0x1410, frame reentry");

    GameEvent common = {.name = "infected_death", .attacker = LOCAL_USER, .victim = 100, .weapon_id = 26};
    GameEvent rejected = common;
    rejected.attacker = 17;
    emit_event(rejected);
    rejected = common;
    rejected.weapon_id = 1;
    emit_event(rejected);
    rejected = common;
    rejected.minigun = true;
    emit_event(rejected);
    rejected = common;
    rejected.blast = true;
    emit_event(rejected);
    assert_score(0, 0, 0);
    if (lyt_fixture) {
        frame(100);
        if (invalid_lyt) {
            for (unsigned i = 0; i < 5; ++i) frame(1100);
            emit_event((GameEvent){.name="weapon_fire",.victim=LOCAL_USER,.weapon="rifle_ak47"});
            strcpy(fake_rules.hud[9],"Local  ︻╦╦═─  Hunter");
            strcpy(fake_rules.hud[1],"特感\n4");
            frame(900);
            assert(rules_reads == 0);
            assert_score(0,0,0);
            emit_event((GameEvent){.name="player_death", .attacker=LOCAL_USER,.victim=200,
                                  .weapon="rifle_ak47",.victim_name="Hunter"});
            assert_score(5,0,0);
            frame(550);
            assert_score(5,0,0);
            puts("PASS LYT rejected undersized template without reading rules; native SI remains active");
            exit(0);
        }
        if (late_lyt) {
            assert(rules_reads == 0);
            retail_text[49].m_pArrayProp = &lyt_elem;
            frame(1100);
        }
        assert(first_class_reads > 0 && rules_reads > 0);
        puts("PASS first pickup: player at index 1 precedes rules proxy, no notification dispatch");
        GameEvent fire = {.name="weapon_fire", .victim=LOCAL_USER, .weapon="rifle_ak47"};
        emit_event(fire);
        strcpy(fake_rules.hud[9],"Local  ︻╦╦═─  Hunter");
        unsigned read_base = rules_reads;
        frame(19);
        assert(rules_reads == read_base);
        frame(1);
        assert(rules_reads == read_base+1);
        frame(80);
        assert_score(0,0,0);
        strcpy(fake_rules.hud[1],"特感\n4");
        frame(900);
        assert_score(5,0,0);
        frame(300);
        assert_score(5,0,0);
        emit_event(fire);
        strcpy(fake_rules.hud[10],"Local  ︻╦╦═─  Jockey");
        frame(80);
        emit_event((GameEvent){.name="player_death", .attacker=LOCAL_USER, .victim=200,
                   .weapon="rifle_ak47", .victim_name="Jockey"});
        strcpy(fake_rules.hud[1],"特感\n5");
        frame(950);
        assert_score(10,0,0);
        map_name = "maps/lyt_next.bsp";
        frame(100);
        assert_score(0,0,0);
        emit_event(fire);
        strcpy(fake_rules.hud[11],"Local  ︻╦╦═─  Boomer");
        frame(100);
        vm.model = 2;
        frame(100);
        strcpy(fake_rules.hud[1],"特感\n6");
        vm.model = 1;
        frame(600);
        assert_score(0,0,0);
        emit_event(fire);
        strcpy(fake_rules.hud[12],"Local  ︻╦╦═─  Charger");
        frame(90);
        map_name = "maps/lyt_last.bsp";
        strcpy(fake_rules.hud[1],"特感\n7");
        frame(550);
        assert_score(0,0,0);
        --weapon_entity.clip;
        strcpy(fake_rules.hud[13],"Local  →⊙ ︻╦╦═─  Hunter");
        frame(80);
        strcpy(fake_rules.hud[1],"特感\n8");
        frame(130);
        assert_score(0,0,0);
        frame(20);
        assert_score(5,0,0);
        emit_event((GameEvent){.name="player_death", .attacker=LOCAL_USER, .victim=210,
                   .weapon="rifle_ak47", .victim_name="Hunter"});
        frame(210);
        assert_score(5,0,0);
        puts("PASS LYT early rank 150ms and late native handoff without double score");
        // A disguised Tank has a real class 8 even when its display name looks like an SI.
        map_name = "maps/boss_1.bsp";
        frame(80);
        GameEvent death = {.name="player_death", .attacker=LOCAL_USER, .victim=13,
                           .weapon="rifle_ak47", .victim_name="Hunter"};
        emit_event(death);
        assert_score(20,1,0);
        death.victim_name="金钟罩坦克";
        emit_event(death);
        assert_score(20,1,0);
        map_name = "maps/boss_2.bsp";
        frame(80);
        boss_player.zombie_class = 0;
        emit_event(death);
        assert_score(0,0,0);
        boss_player.zombie_class = 3;
        death.victim_name="(4)Hunter";
        emit_event(death);
        assert_score(5,0,0);
        death.victim=301;
        emit_event(death);
        death.victim=302;
        emit_event(death);
        emit_event(death);
        frame(199);
        assert_score(5,0,0);
        frame(1);
        assert_score(15,0,0);
        map_name = "maps/boss_3.bsp";
        frame(80);
        death.victim=303;
        emit_event(death);
        GameEvent witch={.name="witch_killed",.attacker=LOCAL_USER,.victim=303,.weapon_id=26};
        clock_ms+=500;
        emit_event(witch);
        emit_event(death);
        emit_event(witch);
        frame(510);
        assert_score(20,1,0);
        death.victim=304;
        emit_event(death);
        map_name = "maps/boss_4.bsp";
        frame(550);
        assert_score(0,0,0);
        GameEvent npc={.name="player_death",.attacker=LOCAL_USER,.entityid=901,
                       .weapon="rifle_ak47",.victim_name="Witch"};
        emit_event(npc);
        witch.victim=901;
        emit_event(witch);
        assert_score(20,1,0);
        npc.entityid=902;
        npc.victim_name="";
        emit_event(npc);
        witch.victim=902;
        witch.weapon_id=-1;
        emit_event(witch);
        assert_score(40,1,0);
        witch.victim=903;
        witch.attacker=17;
        emit_event(witch);
        witch.attacker=LOCAL_USER;
        witch.melee_only=true;
        emit_event(witch);
        assert_score(40,1,0);
        frame(550);
        assert_score(40,1,0);
        puts("PASS Witch retired NPC slots: named, unnamed, duplicate, metadata missing, teammate and melee");
        puts("PASS Boss arbitration: class 8 vs SI name, custom Tank, unknown class, burst, Witch, reverse alias and map reset");
        puts("PASS LYT switch, changelevel and clip-only fallback");
        if (retail_lyt) puts("PASS LYT retail unlinked 15x128, SDK sibling, full DLL scoring");
        if (late_lyt) puts("PASS LYT late descriptor bound after map load");
        puts("PASS LYT DLL fallback 0->5 and native precedence 5->10");
        exit(0);
    }
    const unsigned evo_begin = ambient_sound_calls;
    emit_event((GameEvent){.name = "map_transition"});
    for (unsigned tier = 1; tier <= 6; ++tier) {
        const unsigned stage = tier >= 5 ? 3 : (tier + 1) / 2;
        const int victim = 100 + (int)tier * 100;
        const GameEvent boss = {.name = tier % 2 ? "witch_killed" : "tank_killed", .attacker = LOCAL_USER,
                                .victim = victim + 40, .weapon_id = -1};
        emit_event(boss);
        emit_event(boss);
        assert_score(tier * 20, stage, tier > 5 ? tier - 5 : 0);
        frame(60);
        assert(vm.body == 6);
        assert_single_evo_sound(evo_begin + tier - 1, stage, tier == 2 || tier == 4);
        if (tier > 5)
            assert_shell(4.60, 2.75, 5.20, 1e-6);
        else
            assert_shell(4.20, 1.95, 5.80, 1e-6);
        frame(40);
        frame(475);
        assert(vm.body == 6);
        assert_idle_shell(stage);
        frame(475);
        assert(vm.body == (stage == 1 ? 3 : 6));
        assert_idle_shell(stage);
    }
    assert(pulse_calls == 2);
    assert(sound_calls[0] + sound_calls[1] == 2 && sound_calls[2] + sound_calls[3] == 2);
    vm.model = 2;
    common.victim = 900;
    for (int i = 0; i < 20; ++i) {
        ++common.victim;
        emit_event(common);
    }
    frame(20);
    assert_score(140, 3, 2);
    assert(ambient_sound_calls == evo_begin + 6);  // Away from the Flatline, no cue or draw.
    vm.model = 1;
    frame(20);
    assert_single_evo_sound(evo_begin + 6, 3, false);
    for (unsigned tier = 8; tier <= 14; ++tier) {
        const unsigned before = ambient_sound_calls;
        for (unsigned i = 0; i < 20; ++i) {
            ++common.victim;
            emit_event(common);
        }
        frame(60);
        assert_score(tier * 20, 3, tier - 5);
        assert_single_evo_sound(before, 3, false);
    }
    assert(ambient_sound_calls == evo_begin + 14);
    const unsigned lvl3_begin = evo_begin + 4;
    for (unsigned cycle = 0; cycle < 3; ++cycle) {
        unsigned seen = 0;
        for (unsigned i = 0; i < 3; ++i) {
            const unsigned offset = 3 * cycle + i;
            const unsigned cue = played_sounds[lvl3_begin + offset].cue;
            assert(cue >= 4 && cue <= 6);
            assert(!offset || cue != played_sounds[lvl3_begin + offset - 1].cue);
            seen |= 1u << (cue - 4);
        }
        assert(seen == 0x7);
    }
    player.incap = 1;
    frame(20);
    player.incap = 0;
    player.life = 1;
    emit_event((GameEvent){.name = "player_death", .victim = LOCAL_USER});
    frame(20);
    player.life = 0;
    emit_event((GameEvent){.name = "map_transition"});
    frame(20);
    assert_score(280, 3, 9);
    connected = false;
    emit_event((GameEvent){.name = "game_newmap"});
    connected = true;
    map_name = "maps/smoke_two.bsp";
    emit_event((GameEvent){.name = "game_newmap"});
    frame(20);
    assert_score(280, 3, 9);
    assert(vm.body == 6);
    emit_event((GameEvent){.name = "game_newmap"});
    emit_event((GameEvent){.name = "round_start"});
    assert_score(280, 3, 9);
    connected = false;
    menu(false);
    connected = true;
    assert_score(0, 0, 0);
    puts("PASS same BSP rejoin after disconnect");
    map_name = "maps/unrelated.bsp";
    frame(20);
    assert_score(0, 0, 0);
    assert_shell(0, 0, 0, 1e-6);
    assert(vm.body == 0);
    puts("PASS chapter carry score, stage, Encore; restart and new campaign");
    puts("PASS retail scoring, 14 pose writes, four shell stages, deferred replay and 9 stage 3 shuffle draws, map reset");
}

static double fov_at(double zoom)
{
    return 2 * atan(1 / zoom) * 180 / acos(-1);
}

static void assert_cvars(int sway_value, int movex_value, int camera_value)
{
    assert(sway_root.integer == sway_value && sway_root.real == (float)sway_value);
    assert(movex_root.integer == movex_value && movex_root.real == (float)movex_value);
    assert(camera_root.integer == camera_value && camera_root.real == (float)camera_value);
    assert(sway.integer == 99 && movex.integer == 99 && camera_anim.integer == 99);
}

static void assert_eye(ViewModel *target, double fwd, double right, double up, double unroll)
{
    const float pos[] = {9, -7, 11}, angles[] = {0, 0, 3.28484f};
    const unsigned before = calc_calls;
    METHOD(CalcViewModelView, target, PVM_CalcViewModelView)(target, &player, pos, angles);
    assert(calc_calls == before + 1);
    const double r = angles[2] * acos(-1) / 180;
    near(last_eye_pos[0], pos[0] + fwd, 1e-5);
    near(last_eye_pos[1], pos[1] - cos(r) * right - sin(r) * up, 1e-5);
    near(last_eye_pos[2], pos[2] - sin(r) * right + cos(r) * up, 1e-5);
    near(last_eye_ang[0], 0, 1e-6);
    near(last_eye_ang[1], 0, 1e-6);
    near(last_eye_ang[2], angles[2] + unroll, 1e-6);
    for (unsigned i = 0; i < 3; ++i) {
        near(target->local_origin[i], last_eye_pos[i] + (unroll == 0 ? walk_bob[i] : 0), 1e-6);
        near(target->local_angles[i], last_eye_ang[i] + (unroll == 0 ? mouse_lag[i] : 0), 1e-6);
    }
}

typedef struct { const void *studiohdr, *hardware; void *renderable; } FixtureDrawState;
typedef struct {
    char prefix[DME_INFO_RENDERABLE_OFFSET];
    void *renderable;
    const void *model;
    char tail[DME_INFO_FLAGS_OFFSET - DME_INFO_MODEL_OFFSET - sizeof(void *)];
    uint32_t flags;
    int entity, skin, body, hitboxset, instance;
} DrawInfo;
_Static_assert(sizeof(DrawInfo)==0x44, "draw ABI");
_Static_assert(offsetof(FixtureDrawState, studiohdr) == DME_STATE_STUDIOHDR_OFFSET &&
               offsetof(FixtureDrawState, renderable) == DME_STATE_RENDERABLE_OFFSET, "draw fixture state");
_Static_assert(offsetof(DrawInfo, flags) == DME_INFO_FLAGS_OFFSET, "draw fixture flags");
typedef struct {
    int32_t nameindex, flags, localbone;
    float local[3][4];
    int32_t unused[8];
} StudioAttachment;
typedef struct {
    int32_t nameindex, parent;
    unsigned char rest[STUDIOBONE_STRIDE - 2 * sizeof(int32_t)];
} StudioBone;
typedef struct {
    uint32_t magic, version;
    char to_length[68];
    int32_t length;
    char to_numbones[76];
    int32_t numbones, boneindex;
    char to_numattach[STUDIOHDR_NUMATTACH_OFFSET - STUDIOHDR_BONEINDEX_OFFSET - sizeof(int32_t)];
    int32_t numattach, attachindex;
    StudioAttachment attachments[23];
    char names[PORTS + 1][12];
    StudioBone bones[FIXTURE_BONE_COUNT];
    char bone_names[FIXTURE_BONE_COUNT][32];
} StudioHeader;
_Static_assert(sizeof(StudioBone) == STUDIOBONE_STRIDE &&
               offsetof(StudioBone, parent) == STUDIOBONE_PARENT_OFFSET, "studio bone layout");
_Static_assert(sizeof(StudioAttachment) == STUDIOATTACH_STRIDE &&
               offsetof(StudioAttachment, localbone) == STUDIOATTACH_BONE_OFFSET &&
               offsetof(StudioAttachment, local) == STUDIOATTACH_LOCAL_OFFSET, "studio attachment layout");
_Static_assert(offsetof(StudioHeader, length) == STUDIOHDR_LENGTH_OFFSET &&
               offsetof(StudioHeader, numbones) == STUDIOHDR_NUMBONES_OFFSET &&
               offsetof(StudioHeader, boneindex) == STUDIOHDR_BONEINDEX_OFFSET &&
               offsetof(StudioHeader, numattach) == STUDIOHDR_NUMATTACH_OFFSET &&
               offsetof(StudioHeader, attachindex) == STUDIOHDR_ATTACHINDEX_OFFSET, "studio header layout");

static void check_closed_loop_draw(FixtureDrawState *state, DrawInfo *info, void *bones, unsigned count,
                                   unsigned probe_reads, bool corrected)
{
    capture_draw_source = bones;
    capture_draw_count = count;
    captured_draw_copy = !corrected;
    expected_probe_reads = probe_reads;
    METHOD(DrawModelExecute, &model_render, MODELRENDER_DrawModelExecute)(&model_render, state, info, bones);
    assert(captured_draw_copy == corrected && !context_refs && !expected_probe_reads);
    assert(captured_draw_state == state);
    if (d3d9_device.refs >= 2 && info->model == &ak_model && current_vm->body==73)
        assert(captured_body == 2 && info->body == 0);
    else assert(captured_draw_info == info);
    capture_draw_source = NULL;
    capture_draw_count = 0;
}

static void assert_iron_lock(double forward, double roll)
{
    const float *origin = camera_pos;
    const float anchor[] = {0, 5.6668011f, 4.7820120f};
    const float (*base)[4] = captured_draw_bones[FIXTURE_BASE];
    for (unsigned r = 0; r < 3; ++r) {
        double point = base[r][3] - origin[r];
        for (unsigned c = 0; c < 3; ++c)
            point += (double)base[r][c] * anchor[c];
        near(point, r == 0 ? forward : 0, 1e-3);
        near(base[r][2], r == 0 ? 1 : 0, 1e-6);
    }
    near(atan2(base[2][0], base[1][0]) * 180 / acos(-1), roll, 1e-4);
}

static void assert_rigid_sleeve(const float before[FIXTURE_BONE_COUNT][3][4],
                               const float after[FIXTURE_BONE_COUNT][3][4])
{
    const float (*hand_in)[4] = before[FIXTURE_LEFT_HAND], (*hand_out)[4] = after[FIXTURE_LEFT_HAND];
    const float (*sleeve_in)[4] = before[FIXTURE_BASE], (*sleeve_out)[4] = after[FIXTURE_BASE];
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned col = 0; col < 4; ++col) {
            // The hands are orthonormal: transposed rotation gives the parent-local sleeve pose.
            double local_in = 0, local_out = 0;
            for (unsigned k = 0; k < 3; ++k) {
                local_in += hand_in[k][r] * ((double)sleeve_in[k][col] - (col == 3 ? hand_in[k][3] : 0));
                local_out += hand_out[k][r] * ((double)sleeve_out[k][col] - (col == 3 ? hand_out[k][3] : 0));
            }
            near(local_out, local_in, 1e-5);
        }
}

static void fixture_bone(StudioHeader *studio, int i, const char *name, int parent)
{
    assert(strlen(name) < sizeof(studio->bone_names[i]));
    strcpy(studio->bone_names[i], name);
    studio->bones[i].nameindex = (char *)studio->bone_names[i] - (char *)&studio->bones[i];
    studio->bones[i].parent = parent;
}

static void assert_arms_lock_log(void)
{
    wchar_t path[1024];
    make_path(path, L"left4dead2\\neko\\kanouaya_skin.log");
    FILE *file = _wfopen(path, L"rb");
    assert(file);
    unsigned locks = 0;
    char line[2048];
    const char expected[] =
        "ADS arms lock first frame: source=vm_c9c gun_bones=3 matched=2 parent_chain=1 fallback=0 delta=0.00000 reused=1";
    while (fgets(line, sizeof(line), file)) {
        const char *entry = strstr(line, "ADS arms lock first frame:");
        if (entry) {
            assert(!strncmp(entry, expected, sizeof(expected) - 1) &&
                   (entry[sizeof(expected) - 1] == '\n' || entry[sizeof(expected) - 1] == '\r'));
            ++locks;
        }
    }
    assert(!ferror(file) && fclose(file) == 0 && locks == 1);
}

static void test_closed_loop_draw(bool hipfire)
{
    StudioHeader studio = {.magic = 0x54534449, .version = 49, .length = sizeof(studio),
                           .numbones = FIXTURE_BONE_COUNT, .boneindex = offsetof(StudioHeader, bones),
                           .numattach = 2, .attachindex = offsetof(StudioHeader, attachments)};
    strcpy(studio.names[0], "evo_core");
    strcpy(studio.names[1], "muzzlesmoke");
    studio.attachments[0].nameindex = (char *)studio.names[1] - (char *)&studio.attachments[0];
    studio.attachments[0].localbone = FIXTURE_BASE;
    for (unsigned i = 0; i < 3; ++i)
        studio.attachments[0].local[i][i] = 1;
    studio.attachments[0].local[2][3] = 4;
    studio.attachments[1].nameindex = (char *)studio.names[0] - (char *)&studio.attachments[1];
    studio.attachments[1].localbone = FIXTURE_BASE;
    StudioHeader arms_studio = {.magic = 0x54534449, .version = 49, .length = sizeof(arms_studio),
                                .numbones = FIXTURE_BONE_COUNT, .boneindex = offsetof(StudioHeader, bones)};
    fixture_bone(&studio, FIXTURE_LEFT_HAND, "ValveBiped.Bip01_L_Hand", -1);
    fixture_bone(&studio, FIXTURE_RIGHT_HAND, "ValveBiped.Bip01_R_Hand", -1);
    fixture_bone(&studio, FIXTURE_BASE, "def_c_base", -1);
    fixture_bone(&arms_studio, FIXTURE_LEFT_HAND, "ValveBiped.Bip01_L_Hand", -1);
    fixture_bone(&arms_studio, FIXTURE_RIGHT_HAND, "ValveBiped.Bip01_R_Hand", -1);
    fixture_bone(&arms_studio, FIXTURE_BASE, "custom_anime_sleeve", FIXTURE_LEFT_HAND);
    FixtureDrawState gun_state = {.studiohdr = &studio, .renderable = &current_vm->renderable_vtable};
    DrawInfo gun_info = {.renderable = gun_state.renderable, .model = &ak_model, .flags = STUDIO_RENDER_FLAG};
    FixtureDrawState arm_state = {.studiohdr = &arms_studio, .renderable = &vm_arms.renderable_vtable};
    DrawInfo arm_info = {.renderable = arm_state.renderable, .model = &other_model, .flags = STUDIO_RENDER_FLAG};
    const float c = 0.7880108f, s = 0.6156615f;
    float gun[FIXTURE_BONE_COUNT][3][4] = {
        {{1, 0, 0, 17}, {0, 1, 0, -9}, {0, 0, 1, 8}},
        {{0, 0, 1, 12}, {1, 0, 0, -2}, {0, 1, 0, 8}},
        {{-s, 0, c, 20}, {c, 0, s, -12}, {0, 1, 0, 7}}
    };
    float arms[FIXTURE_BONE_COUNT][3][4] = {
        {{1, 0, 0, 23}, {0, 1, 0, -9}, {0, 0, 1, 8}},
        {{0, 0, 1, 18}, {1, 0, 0, -2}, {0, 1, 0, 8}},
        {{0, 0, 1, 24}, {1, 0, 0, -7}, {0, 1, 0, 11}}
    };
    const unsigned calls_before = setup_bones_calls;
    if (hipfire) {
        check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 1, false);
        assert(setup_bones_calls == calls_before && !memcmp(captured_draw_bones, gun, sizeof(gun)));
        return;
    }
    float gun_orig[FIXTURE_BONE_COUNT][3][4], arm_orig[FIXTURE_BONE_COUNT][3][4];
    float gun_fixed[FIXTURE_BONE_COUNT][3][4], arm_fixed[FIXTURE_BONE_COUNT][3][4];
    memcpy(gun_orig, gun, sizeof(gun));
    memcpy(arm_orig, arms, sizeof(arms));
    const unsigned prior_context_draw = context_draw, prior_attempts = d3d9_attempts;
    const unsigned lookups_before = core_lookups;

    // Retail order: the primary entity owns the arms handle, and slot 1 is invalid.
    assert(vm.arms_handle == ARMS_VM_HANDLE && player.arms_vm_handle == UINT32_MAX);
    setup_bones_pose = gun_orig;
    vm.sequence = VM_SEQ_IDLE; // ADS must not dirty the base sequence before arms setup.
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 2, true);
    assert(setup_bones_calls == calls_before + 1 && !memcmp(arm_orig, arms, sizeof(arms)));
    memcpy(arm_fixed, captured_draw_bones, sizeof(arm_fixed));
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    assert_iron_lock(14.5, 0);
    typedef void (SDK_THISCALL *FormatAttachment)(void *, int, float (*)[4]);
    float muzzle[3][4] = {{0}};
    METHOD(FormatAttachment, current_vm, PVM_FormatViewModelAttachment)(current_vm, 0, muzzle);
    // Fixture MATERIAL_VIEW has zero roll; OverrideView has a rolled camera.
    float offset[3];
    for (unsigned i = 0; i < 3; ++i) {
        const float *row = captured_draw_bones[FIXTURE_BASE][i];
        offset[i] = row[3] + 4 * row[2] - camera_pos[i];
    }
    const double roll = fake_engine_angles[2] * 0.017453292519943295;
    near(muzzle[0][3], camera_pos[0] + offset[0] + 1, 1e-5);
    near(muzzle[1][3], camera_pos[1] + cos(roll) * offset[1] - sin(roll) * offset[2], 1e-5);
    near(muzzle[2][3], camera_pos[2] + sin(roll) * offset[1] + cos(roll) * offset[2], 1e-5);
    assert(!memcmp(arm_fixed, captured_draw_bones, 2 * sizeof(arm_fixed[0])));
    assert_rigid_sleeve(arm_orig, arm_fixed);
    assert_arms_lock_log();

    Object world_renderable = {renderable_slots};
    FixtureDrawState world_state = {.studiohdr = &studio, .renderable = &world_renderable};
    DrawInfo world_info = {.renderable = world_state.renderable, .model = &other_model, .flags = STUDIO_RENDER_FLAG};
    const unsigned draws_before = model_draws, contexts_before = render_context_calls;
    const unsigned matrices_before = matrix_reads, poses_before = pose_reads;
    for (unsigned i = 0; i < 2000; ++i)
        check_closed_loop_draw(&world_state, &world_info, gun, FIXTURE_BONE_COUNT, 0, false);
    assert(model_draws == draws_before + 2000 && render_context_calls == contexts_before &&
           matrix_reads == matrices_before && pose_reads == poses_before && !context_refs);
    assert(!memcmp(captured_draw_bones, gun_orig, sizeof(gun_orig)));

    // Reverse order on a new frame: reject the self handle and use player slot 1.
    vm.arms_handle = VM_HANDLE;
    player.arms_vm_handle = ARMS_VM_HANDLE;
    frame(1);
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    assert_iron_lock(14.5, 0);
    memcpy(gun_fixed, captured_draw_bones, sizeof(gun_fixed));
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 1, true);
    assert(setup_bones_calls == calls_before + 2);
    assert(!memcmp(gun_fixed, captured_draw_bones, 2 * sizeof(gun_fixed[0])));
    assert_rigid_sleeve(arm_orig, captured_draw_bones);
    render_view[3] += 0.1f;
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 1, true);
    assert(setup_bones_calls == calls_before + 3);
    assert(memcmp(gun_fixed[0], captured_draw_bones[0], sizeof(gun_fixed[0])));
    render_view[3] = -7;
    arm_info.flags |= STUDIO_SKIP_DEPTH_MASK;
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 0, false);
    arm_info.flags = STUDIO_RENDER_FLAG;
    check_closed_loop_draw(&gun_state, &gun_info, NULL, 0, 0, false);
    check_closed_loop_draw(&arm_state, &arm_info, NULL, 0, 0, false);
    setup_bones_pose = NULL;
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 2, false);
    assert(setup_bones_calls == calls_before + 4);
    fake_globals[GLOBALVARS_CURTIME_OFFSET / sizeof(float)] = NAN;
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 2, false);
    assert(setup_bones_calls == calls_before + 4);
    fake_globals[GLOBALVARS_CURTIME_OFFSET / sizeof(float)] = fixture_curtime;
    setup_bones_pose = gun_orig;
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 2, true);
    assert(setup_bones_calls == calls_before + 5);
    memcpy(arm_fixed, captured_draw_bones, sizeof(arm_fixed));
    // A new gun pose in the same view must prefer its own sight alignment.
    gun[FIXTURE_BASE][1][3] += 0.25f;
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    assert_iron_lock(14.5, 0);
    assert(memcmp(arm_fixed[0], captured_draw_bones[0], sizeof(arm_fixed[0])));
    memcpy(gun, gun_orig, sizeof(gun));
    arms_studio.numbones = 257;
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 0, false);
    arms_studio.numbones = FIXTURE_BONE_COUNT;
    frame(1);
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 2, true);
    assert(setup_bones_calls == calls_before + 6);
    vm.arms_handle = UINT32_MAX;
    player.arms_vm_handle = UINT32_MAX;
    frame(1);
    check_closed_loop_draw(&arm_state, &arm_info, arms, FIXTURE_BONE_COUNT, 0, false);
    setup_bones_pose = NULL;
    vm.arms_handle = ARMS_VM_HANDLE;
    player.arms_vm_handle = ARMS_VM_HANDLE;  // Retain the plain-netvar fallback fixture for the second load.
    frame(1);
    assert(core_lookups == lookups_before);

    GameEvent fire = {.name = "weapon_fire", .victim = LOCAL_USER + 1, .weapon = "rifle_ak47"};
    emit_event(fire);
    fire.victim = LOCAL_USER;
    fire.weapon = "smg";
    emit_event(fire);
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    assert_iron_lock(14.5, 0);
    const double ads_back_step = 0.20;
    const double single_shot_fwd = 14.5 - ads_back_step;
    fire.weapon = "rifle_ak47";
    --weapon_entity.clip;
    frame(1);
    emit_event(fire);
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    assert_iron_lock(single_shot_fwd, 0.0);
    clock_ms += 39;
    emit_event(fire);
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    assert_iron_lock(single_shot_fwd, 0.0);
    ++clock_ms;
    emit_event(fire);
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    // A second accepted event adds displacement but only changes roll velocity.
    assert_iron_lock(14.5 - 2.0 * ads_back_step, 0.0);
    for (unsigned i = 0; i < 10; ++i)
        frame(100);
    fire.weapon = "";
    emit_event(fire);
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    assert_iron_lock(single_shot_fwd, 0.0);
    --weapon_entity.clip;
    frame(1);
    check_closed_loop_draw(&gun_state, &gun_info, gun, FIXTURE_BONE_COUNT, 2, true);
    // The clip report is a duplicate; a single 1 ms spring step follows the event.
    const double dt = 0.001;
    const double back_vel = -13.5 + (440.0 * ads_back_step + 32.0 * 13.5) * dt;
    const double roll_vel = 2.0 * (1.0 - 30.0 * dt);
    assert_iron_lock(single_shot_fwd + back_vel * dt, roll_vel * dt * 0.25);
    for (unsigned i = 0; i < 10; ++i)
        frame(100);
    weapon_entity.clip = 30;
    frame(1);
    assert(!memcmp(gun_orig, gun, sizeof(gun)) && !memcmp(arm_orig, arms, sizeof(arms)));
    assert(context_draw == prior_context_draw && d3d9_attempts == prior_attempts);
    puts("PASS ADS SetupBones current time and full mask, arms-first reuse, exact hands, rigid sleeve, gun-first, failure rejection, 2000 world draws and recoil");
}

static ViewSetup punch_frame(unsigned elapsed_ms, float pitch, float yaw, float roll)
{
    const float raw[3] = {pitch, yaw, roll};
    memcpy(player.local.punch_angle, raw, sizeof(raw));
    const ViewSetup view = frame_view(elapsed_ms);
    assert(!memcmp(player.local.punch_angle, raw, sizeof(raw)));
    return view;
}

static float ads_pitch_frame(unsigned elapsed_ms, float raw_pitch, float raw_yaw, float raw_roll,
                             float *max_error)
{
    const float native[3] = {fake_engine_angles[0] + raw_pitch, fake_engine_angles[1] + raw_yaw,
                             fake_engine_angles[2] + raw_roll};
    const unsigned gets = get_view_angles_calls;
    const ViewSetup view = punch_frame(elapsed_ms, raw_pitch, raw_yaw, raw_roll);
    assert(get_view_angles_calls == gets + 1);
    const float error = fabsf(view.angles[0] - fake_engine_angles[0]);
    assert(error < 1e-5f);
    *max_error = fmaxf(*max_error, error);
    // CalcViewModelView consumes plugin.cam_angles; pass it the unfiltered retail values.
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, camera_pos, native);
    assert(fabsf(last_eye_ang[0] - fake_engine_angles[0]) < 1e-5f);
    near(last_eye_ang[1], view.angles[1], 1e-6);
    near(vm.local_angles[0], view.angles[0], 1e-6);
    if (raw_yaw == 0.4f && raw_roll == -0.2f) {
        near(view.angles[1], fake_engine_angles[1] + 0.10f, 1e-6);
        near(view.angles[2], fake_engine_angles[2], 1e-6);
    }
    return fake_engine_angles[0];
}

static void test_ads_camera_punch(void)
{
    assert(keys[VK_XBUTTON2] && current_vm == &vm && weapon_entity.clip == 30);
    // Start a fresh ADS session instead of inheriting the previous draw test's recoil tail.
    keys[VK_XBUTTON2] = false;
    frame(70);
    near(frame(70), 90.0, 1e-6);
    fake_engine_angles[0] = 0.0f;
    keys[VK_XBUTTON2] = true;
    frame(80);
    near(frame(80), fov_at(1.15), 2e-5);

    const ViewSetup down = punch_frame(10, 3.0f, 0.4f, -0.2f);
    near(down.angles[0], 3.0, 1e-6);
    near(down.angles[1], 0.4, 1e-6);
    near(punch_frame(10, 0, 0, 0).angles[0], 0.0, 1e-6);
    near(punch_frame(10, -15.0f, 0, 0).angles[0], -15.0, 1e-6);
    near(punch_frame(10, -0.5f, 0, 0).angles[0], 0.0, 1e-6); // No false burst from the hit.
    near(punch_frame(10, -0.5f, 45.0f, 0).angles[0], -0.5, 1e-6);
    near(punch_frame(10, -0.5f, NAN, 0).angles[0], -0.5, 1e-6);
    punch_frame(10, 0, 0, 0);

    const float ramp_low[] = {-0.80f, -1.35f, -1.75f, -2.08f};
    const float ramp_high[] = {-0.65f, -1.18f, -1.58f, -1.88f};
    const float ceiling = -2.18f, pulse_decay = expf(-0.01f / 0.055f);
    float ramp_end[4], micro = 0.0f, plateau_oscillation = 0.0f, peak = 0.0f, max_error = 0.0f;
    for (unsigned shot = 0; shot < 6; ++shot) {
        if (shot != 1)
            --weapon_entity.clip; // Shot 2 must come from the native punch spike alone.
        if (shot == 2)
            emit_event((GameEvent){.name = "weapon_fire", .victim = LOCAL_USER, .weapon = "rifle_ak47"});
        const float before = fake_engine_angles[0];
        float previous = ads_pitch_frame(0, -2.0f, 0.4f, -0.2f, &max_error);
        near(previous - before, -0.14, 1e-6); // All trigger paths still deduplicate to one kick.
        micro -= 0.14f;
        float shot_min = previous, shot_max = previous;
        for (unsigned tick = 1; tick <= 13; ++tick) {
            const float angle = ads_pitch_frame(10, fminf(0.0f, -2.0f + 0.2f * tick), 0, 0, &max_error);
            micro *= pulse_decay;
            assert(angle - micro >= ceiling - 2e-6f && angle >= -2.38f);
            if (shot < 4)
                assert(angle < previous);
            previous = angle;
            shot_min = fminf(shot_min, angle);
            shot_max = fmaxf(shot_max, angle);
        }
        peak = fminf(peak, shot_min);
        if (shot < 4) {
            assert(previous >= ramp_low[shot] && previous <= ramp_high[shot]);
            ramp_end[shot] = previous;
        } else {
            near(previous - micro, ceiling, 0.009);
            plateau_oscillation = fmaxf(plateau_oscillation, shot_max - shot_min);
            assert(plateau_oscillation <= 0.20f);
        }
    }

    const float hits[] = {-15.0f, 2.5f};
    for (unsigned i = 0; i < sizeof(hits) / sizeof(*hits); ++i) {
        const ViewSetup hit = punch_frame(10, hits[i], 0.4f, -0.2f);
        near(hit.angles[0], fake_engine_angles[0] + hits[i], 1e-6);
        near(hit.angles[1], fake_engine_angles[1] + 0.4f, 1e-6);
        near(hit.angles[2], fake_engine_angles[2] - 0.2f, 1e-6);
        micro *= pulse_decay;
    }

    const float ceased = fake_engine_angles[0];
    for (unsigned ms = 160; ms <= 290; ms += 10) {
        const float before = fake_engine_angles[0];
        const float angle = ads_pitch_frame(10, 0.0f, 0, 0, &max_error);
        micro *= pulse_decay;
        if (ms <= 180)
            near(angle, ceased, 0.02);
        else
            assert(angle > before && angle - before <= 0.16f && angle <= 0.0f);
    }
    const float restart_before = fake_engine_angles[0], restart_hold = restart_before - micro;
    const float restart_step = 0.25f * (restart_hold - ceiling) + 0.17f;
    near(restart_hold, -1.0, 0.05);
    near(restart_step, 0.465, 0.015);
    --weapon_entity.clip;
    near(ads_pitch_frame(0, -2.0f, 0, 0, &max_error), restart_before - 0.14f, 2e-6);
    micro -= 0.14f;
    for (unsigned tick = 1; tick <= 18; ++tick) {
        const float before = fake_engine_angles[0];
        const float angle = ads_pitch_frame(10, fminf(0.0f, -2.0f + 0.2f * tick), 0, 0, &max_error);
        micro *= pulse_decay;
        const float hold = angle - micro;
        near(hold, restart_hold + restart_step * expm1(-0.01 * tick / 0.038), 3e-6);
        assert(hold >= ceiling && angle < before && angle - before >= -0.16f);
    }
    for (unsigned ms = 190; ms <= 800; ms += 10) {
        const float before = fake_engine_angles[0];
        const float angle = ads_pitch_frame(10, 0.0f, 0, 0, &max_error);
        assert(angle > before && angle - before <= 0.16f && angle <= 0.0f);
    }
    const float untouched_recovery = fake_engine_angles[0];
    assert(fabsf(untouched_recovery) < 0.05f);

    for (unsigned i = 0; i < 6; ++i)
        ads_pitch_frame(100, 0.0f, 0, 0, &max_error);
    near(fake_engine_angles[0], 0.0, 1e-5);
    for (unsigned shot = 0; shot < 6; ++shot) {
        if (shot == 4) {
            fake_engine_angles[0] += 1.95f;
            const float corrected = fake_engine_angles[0];
            near(corrected, 0.0, 0.05);
            const unsigned sets = set_view_angles_calls;
            near(ads_pitch_frame(0, 0.0f, 0, 0, &max_error), corrected, 1e-6);
            assert(set_view_angles_calls == sets);
        }
        --weapon_entity.clip;
        ads_pitch_frame(0, -2.0f, 0, 0, &max_error);
        for (unsigned tick = 1; tick <= 13; ++tick)
            ads_pitch_frame(10, fminf(0.0f, -2.0f + 0.2f * tick), 0, 0, &max_error);
    }
    for (unsigned ms = 140; ms <= 800; ms += 10) {
        const float before = fake_engine_angles[0];
        const float angle = ads_pitch_frame(10, 0.0f, 0, 0, &max_error);
        assert(angle >= before && angle - before <= 0.16f && angle <= 1.95f + 1e-6f);
    }
    const float manual_recovery = fake_engine_angles[0];
    near(manual_recovery, 1.95f, 0.05f);

    keys[VK_XBUTTON2] = false;
    frame(70);
    near(frame(70), 90.0, 1e-6);
    // Drain the ADS recovery tail before isolating the hipfire filter.
    for (unsigned ms = 0; ms < 600; ms += 50)
        frame(50);
    near(fake_engine_angles[0], 1.95f, 0.001f);
    const float hip_pitch = 7.5f;
    fake_engine_angles[0] = hip_pitch;
    const unsigned gets = get_view_angles_calls, sets = set_view_angles_calls;
    --weapon_entity.clip;
    const ViewSetup hip = punch_frame(10, -2.4f, 0.4f, -0.2f);
    near(hip.angles[0], hip_pitch - 0.72f, 1e-6);
    near(hip.angles[1], fake_engine_angles[1] + 0.08f, 1e-6);
    near(hip.angles[2], fake_engine_angles[2], 1e-6);
    assert(get_view_angles_calls == gets && set_view_angles_calls == sets && fake_engine_angles[0] == hip_pitch);
    // The following optic geometry fixtures use a level camera.
    fake_engine_angles[0] = 0.0f;
    weapon_entity.clip = 30;
    punch_frame(10, 0, 0, 0);
    keys[VK_XBUTTON2] = true;
    frame(80);
    near(frame(80), fov_at(1.15), 2e-5);
    printf("PASS OverrideView 6-shot ADS burst: ramp %.3f / %.3f / %.3f / %.3f deg; "
           "peak %.3f deg, post-trigger oscillation <= %.3f deg, max view-pitch error %.9f deg; "
           "recovery %.3f deg, refire step %.3f deg, manual recovery settled at %.3f deg; "
           "same-frame viewmodel, read-only punch, filtered hipfire and hits intact\n",
           ramp_end[0], ramp_end[1], ramp_end[2], ramp_end[3], peak, plateau_oscillation, max_error,
           untouched_recovery, restart_step, manual_recovery);
}

static void test_shove_during_ads(void)
{
    assert(keys[VK_XBUTTON2] && !keys[VK_RBUTTON]);
    weapon_entity.clip = 30;
    vm.sequence = VM_SEQ_FIRE_LAYER;
    frame(10);
    for (unsigned shot = 0; shot < 4; ++shot) {
        --weapon_entity.clip;
        frame(10);
        for (unsigned i = 0; i < 12; ++i)
            frame(10);
    }
    assert(fake_engine_angles[0] < -1.85f);
    keys[VK_RBUTTON] = true;
    float max_step = 0.0f;
    for (unsigned i = 0; i < 50; ++i) {
        if (i == 1)
            vm.sequence = VM_SEQ_MELEE;
        else if (i == 2)
            vm.sequence = VM_SEQ_MELEE_LAYER;
        else if (i == 3) {
            vm.sequence = VM_SEQ_IDLE;
            keys[VK_RBUTTON] = false;
        }
        const float before = fake_engine_angles[0];
        const ViewSetup view = punch_frame(16, 2.5f, 0.4f, -0.2f);
        near(view.fov, 90.0, 1e-6);
        const float delta = fake_engine_angles[0] - before;
        assert(delta >= 0 && delta <= 0.25f && fake_engine_angles[0] <= 1e-6f);
        max_step = fmaxf(max_step, delta);
        near(view.angles[0], fake_engine_angles[0] + 2.5f, 1e-6);
        near(view.angles[1], fake_engine_angles[1] + 0.4f, 1e-6);
        near(view.angles[2], fake_engine_angles[2] - 0.2f, 1e-6);
        if (i == 0) {
            assert(vm.sequence == VM_SEQ_FIRE_LAYER && fake_engine_angles[0] < -1.5f);
            assert_cvars(2, 1, 3);
        } else if (i == 1 || i == 2) {
            const int expected = i == 1 ? VM_SEQ_MELEE : VM_SEQ_MELEE_LAYER;
            assert(vm.sequence == expected);
            METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, camera_pos, view.angles);
            assert(last_calc_sequence == expected && vm.sequence == expected);
        }
    }
    assert(fabsf(fake_engine_angles[0]) < 0.01f && keys[VK_XBUTTON2]);
    keys[VK_XBUTTON2] = false;
    weapon_entity.clip = 30;
    punch_frame(16, 0, 0, 0);
    keys[VK_XBUTTON2] = true;
    frame(80);
    near(frame(80), fov_at(1.15), 2e-5);
    printf("PASS right mouse shove: frame-zero ADS exit, 9/10 untouched, hold cancelled, "
           "800 ms pitch recovery max %.3f deg/frame\n", max_step);
}

static void set_vm_layer(ViewModel *model, int sequence)
{
    memset(model->vm_layers, 0, sizeof(model->vm_layers));
    for (unsigned i = 0; i < ARRAY_COUNT(model->vm_layers); ++i)
        model->vm_layers[i].order = ANIM_LAYER_MAX_ORDER;
    model->anim_overlay = model->vm_layers;
    model->anim_overlay_count = ARRAY_COUNT(model->vm_layers);
    model->vm_layers[0] = (FakeAnimLayer){.order = 0, .sequence = sequence, .weight = 1.0f,
                                         .cycle = 0.25f, .owner = model};
}

static void start_retail_reload(ViewModel *model)
{
    weapon_entity.clip = 0;  // Prediction has already transferred the rounds back to reserve.
    weapon_entity.reload = 1;
    model->sequence = VM_SEQ_IDLE;
    model->layer_sequence = VM_SEQ_RELOAD_LAYER;
    set_vm_layer(model, VM_SEQ_RELOAD_LAYER);
}

static void finish_retail_reload(ViewModel *model)
{
    weapon_entity.reload = 0;
    model->sequence = VM_SEQ_IDLE;
    model->vm_layers[0].order = ANIM_LAYER_MAX_ORDER;
    // Retail keeps m_nLayerSequence at the last layer until another layered animation.
}

static void assert_retail_reload(int overlay_sequence)
{
    assert(vm.sequence == VM_SEQ_IDLE && vm.layer_sequence == VM_SEQ_RELOAD_LAYER &&
           vm.vm_layers[0].sequence == overlay_sequence);
}

static void assert_layered_tactical_log(void)
{
    wchar_t path[1024];
    make_path(path, L"left4dead2\\neko\\kanouaya_skin.log");
    FILE *file = _wfopen(path, L"rb");
    assert(file);
    bool launched = false;
    unsigned applications = 0;
    char line[2048];
    while (fgets(line, sizeof(line), file)) {
        // The reused fixture may append to a previous invocation's log.
        if (strstr(line, "Kanouaya Skin ") && strstr(line, " launch")) {
            launched = true;
            applications = 0;
        } else if (launched && strstr(line, "reload tactical applied overlays=1")) {
            ++applications;
        }
    }
    assert(launched);
    assert(!ferror(file) && fclose(file) == 0 && applications == 1);
}

static void test_retail_reload_and_overlay_melee(void)
{
    assert(current_vm == &vm && keys[VK_XBUTTON2]);
    weapon_entity.clip = 25;
    near(frame(45), fov_at(1.15), 2e-5);
    start_retail_reload(&vm);
    vm.vm_layers[1] = vm.vm_layers[0];
    vm.vm_layers[1].owner = &vm_second;  // Another entity's layer must never be rewritten.
    frame(70);
    assert_retail_reload(VM_SEQ_RELOAD_TAC_LAYER);
    assert(vm.vm_layers[1].sequence == VM_SEQ_RELOAD_LAYER);

    // Only the active tactical overlay now sustains the latch. Check a fresh
    // network write and an ownerless matching slot (mutable even if inactive).
    weapon_entity.reload = 0;
    vm.layer_sequence = VM_SEQ_RELOAD;
    vm.vm_layers[2].sequence = VM_SEQ_RELOAD;
    near(frame(70), 90, 1e-6);
    assert(vm.sequence == VM_SEQ_IDLE && vm.layer_sequence == VM_SEQ_RELOAD &&
           vm.vm_layers[2].sequence == VM_SEQ_RELOAD_TAC);
    vm.sequence = VM_SEQ_RELOAD;
    vm.vm_layers[0].sequence = VM_SEQ_RELOAD_LAYER; // Simulate a fresh animation packet.
    frame(16);
    assert(vm.sequence == VM_SEQ_RELOAD && vm.layer_sequence == VM_SEQ_RELOAD &&
           vm.vm_layers[0].sequence == VM_SEQ_RELOAD_TAC_LAYER);
    vm.sequence = VM_SEQ_RELOAD_LAYER;
    vm.layer_sequence = VM_SEQ_RELOAD_LAYER;
    vm.vm_layers[0].sequence = VM_SEQ_RELOAD_LAYER;
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, camera_pos, fake_engine_angles);
    assert(last_calc_sequence == VM_SEQ_RELOAD_LAYER && vm.sequence == VM_SEQ_RELOAD_LAYER &&
           vm.layer_sequence == VM_SEQ_RELOAD_LAYER && vm.vm_layers[0].sequence == VM_SEQ_RELOAD_TAC_LAYER);
    finish_retail_reload(&vm);
    frame(80);
    near(frame(80), fov_at(1.15), 2e-5);
    assert(vm.sequence == VM_SEQ_IDLE && vm.layer_sequence == VM_SEQ_RELOAD_LAYER);
    assert_layered_tactical_log();

    const GameEvent fire = {.name = "weapon_fire", .victim = LOCAL_USER, .weapon = "rifle_ak47"};
    keys[VK_XBUTTON2] = false;
    weapon_entity.clip = 1;
    frame(70);
    near(frame(70), 90, 1e-6);
    weapon_entity.clip = 0;
    emit_event(fire);
    frame(16);
    frame(60);
    start_retail_reload(&vm);
    frame(16);
    assert_retail_reload(VM_SEQ_RELOAD_LAYER);
    weapon_entity.clip = 40;
    frame(16);
    assert_retail_reload(VM_SEQ_RELOAD_LAYER);  // Refill cannot reclassify the in-flight empty reload.
    finish_retail_reload(&vm);
    frame(16);

    weapon_entity.clip = 1;
    frame(45);
    start_retail_reload(&vm);
    emit_event(fire);  // Last shot and prediction's auto-reload occur before the same OverrideView.
    frame(16);
    assert_retail_reload(VM_SEQ_RELOAD_LAYER);
    finish_retail_reload(&vm);
    frame(16);

    keys[VK_XBUTTON2] = true;
    for (int clip = 1; clip <= 2; ++clip) {
        weapon_entity.clip = clip;
        frame(80);
        near(frame(80), fov_at(1.15), 2e-5);
        const float pitch = fake_engine_angles[0];
        const unsigned sets = set_view_angles_calls;
        const unsigned before_reload = ambient_sound_calls;
        start_retail_reload(&vm);
        assert(weapon_entity.reload && !weapon_entity.clip);
        const ViewSetup view = frame_view(16);  // ADS is still easing out: a false impulse would write pitch.
        assert(ambient_sound_calls == before_reload);
        assert(view.fov < 90.0f && set_view_angles_calls == sets && fake_engine_angles[0] == pitch);
        assert_retail_reload(VM_SEQ_RELOAD_TAC_LAYER);
        finish_retail_reload(&vm);
        frame(70);
    }
    weapon_entity.clip = 30;
    near(frame(80), fov_at(1.15), 2e-5);
    puts("PASS retail reload: 25/1/2-round tactical layers, no clip-dump recoil, post-shot and "
         "same-frame empty reloads, stale layer netvar release and in-flight latch");

    set_vm_layer(&vm, VM_SEQ_MELEE_LAYER);
    vm.sequence = VM_SEQ_IDLE;
    vm.vm_layers[0].cycle = 1.0f;
    near(frame(16), fov_at(1.15), 2e-5);
    vm.vm_layers[0].cycle = 0.25f;
    vm.vm_layers[0].weight = 0.0f;
    near(frame(16), fov_at(1.15), 2e-5);
    vm.vm_layers[0].weight = 1.0f;
    vm.anim_overlay_count = ANIM_LAYER_MAX_ORDER + 1;
    near(frame(16), fov_at(1.15), 2e-5);
    vm.anim_overlay_count = ARRAY_COUNT(vm.vm_layers);
    vm.sequence = VM_SEQ_IDLE;
    near(frame(16), 90, 1e-6);
    assert_cvars(2, 1, 3);
    assert(vm.sequence == VM_SEQ_IDLE && vm.vm_layers[0].sequence == VM_SEQ_MELEE_LAYER);
    vm.vm_layers[0].order = ANIM_LAYER_MAX_ORDER;
    frame(80);
    near(frame(80), fov_at(1.15), 2e-5);
    puts("PASS overlay melee: immediate ADS cancellation, sequence 10 untouched; "
         "completed, zero-weight and out-of-bounds layers rejected");
}

static void test_ads_hooks(void)
{
    clock_ms += 300; // Close the menu opened by the score assertions.
    frame(20);
    assert(!late_cvar_binds);
    late_cvars_registered = true;
    clock_ms += 1000;
    frame(20);
    assert(late_cvar_binds == 2);
    assert_cvars(2, 1, 3);
    test_closed_loop_draw(true);
    const unsigned before_enter = ambient_sound_calls;
    keys[VK_XBUTTON2] = true;
    near(frame(80), fov_at(1.075), 2e-5);
    assert(vm.sequence == VM_SEQ_IDLE);
    assert_cvars(0, 0, 0);
    const unsigned sway_sets = sway_root.sets;
    const float swung_pos[3] = {3, -11, 15}, swung_ang[3] = {0, 0, 3.28484f};
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
    near(last_eye_pos[0], 0.5 * (swung_pos[0] + camera_pos[0] - 4.38234), 1e-6);
    near(vm.local_origin[0], last_eye_pos[0] + 0.5 * walk_bob[0], 1e-6);
    near(vm.local_angles[1], last_eye_ang[1] + 0.5 * mouse_lag[1], 1e-6);
    assert(frame(75) < 90);
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
    assert(!memcmp(vm.local_origin, last_eye_pos, sizeof(last_eye_pos)) &&
           !memcmp(vm.local_angles, last_eye_ang, sizeof(last_eye_ang)));
    near(frame(5), fov_at(1.15), 2e-5);
    assert(sway_root.sets == sway_sets && ambient_sound_calls == before_enter);
    const unsigned calls_before = calc_calls;
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
    assert(calc_calls == calls_before + 1);
    near(vm.local_origin[0], camera_pos[0] - 4.38234, 1e-6);
    near(vm.local_angles[1], fake_engine_angles[1], 1e-6);
    assert(vm.body == 0 && ambient_sound_calls == before_enter);
    test_closed_loop_draw(false);
    test_ads_camera_punch();
    test_shove_during_ads();
    // Former idle/fire/reload/melee IDs now belong to helping, pickup and vent layers.
    const int retired[] = {15, 18, 19, 20, 21, 22, 23};
    for (unsigned i = 0; i < ARRAY_COUNT(retired); ++i) {
        const int seq = retired[i];
        vm.sequence = vm.layer_sequence = seq;
        set_vm_layer(&vm, seq);
        METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
        assert(last_calc_sequence == seq && vm.sequence == seq && vm.layer_sequence == seq &&
               vm.vm_layers[0].sequence == seq);
        vm.sequence = VM_SEQ_IDLE;
        near(frame(16), fov_at(1.15), 2e-5);
        assert(vm.vm_layers[0].sequence == seq && vm.layer_sequence == seq);
    }
    puts("PASS retired slots 15/18/19/20/21/22/23: no fire rewrite or reload/melee suppression");
    const int fire_sequences[][2] = {
        {VM_SEQ_FIRE, VM_SEQ_ADS_FIRE}, {VM_SEQ_FIRE_LAYER, VM_SEQ_ADS_FIRE_LAYER},
        {VM_SEQ_FIRE_VAR1, VM_SEQ_ADS_FIRE}, {VM_SEQ_FIRE_VAR1_LAYER, VM_SEQ_ADS_FIRE_LAYER},
        {VM_SEQ_FIRE_VAR2, VM_SEQ_ADS_FIRE}, {VM_SEQ_FIRE_VAR2_LAYER, VM_SEQ_ADS_FIRE_LAYER}
    };
    for (unsigned i = 0; i < ARRAY_COUNT(fire_sequences); ++i) {
        const int from = fire_sequences[i][0], to = fire_sequences[i][1];
        vm.sequence = vm.layer_sequence = from;
        set_vm_layer(&vm, from);
        METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
        assert(last_calc_sequence == from && vm.sequence == from && vm.layer_sequence == from &&
               vm.vm_layers[0].sequence == to);
        set_vm_layer(&vm, from);
        near(frame(16), fov_at(1.15), 2e-5);
        assert(vm.sequence == from && vm.layer_sequence == from && vm.vm_layers[0].sequence == to);
        near(frame(16), fov_at(1.15), 2e-5);
        assert(vm.sequence == from && vm.layer_sequence == from && vm.vm_layers[0].sequence == to);
    }
    weapon_entity.reload = 1;
    vm.sequence = vm.layer_sequence = VM_SEQ_FIRE;
    set_vm_layer(&vm, VM_SEQ_FIRE);
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
    assert(last_calc_sequence == VM_SEQ_FIRE && vm.vm_layers[0].sequence == VM_SEQ_FIRE);
    weapon_entity.reload = 0;
    player.incap = 1;
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
    assert(last_calc_sequence == VM_SEQ_FIRE && vm.vm_layers[0].sequence == VM_SEQ_FIRE);
    player.incap = 0;
    METHOD(CalcViewModelView, &vm, PVM_CalcViewModelView)(&vm, &player, swung_pos, swung_ang);
    assert(last_calc_sequence == VM_SEQ_FIRE && vm.vm_layers[0].sequence == VM_SEQ_ADS_FIRE);
    const double optics[][4] = {
        {-4.38234, -5.79817, 1.20984, 1.15},
        {-5.00033, -5.83918, 0.95507, 1.25},
        {-5.78032, -5.79817, 0.54517, 1.65}
    };
    assert_eye(&vm, optics[0][0], optics[0][1], optics[0][2], -3.28484);
    ViewModel same_table = {.vtable = vm_slots};
    assert_eye(&same_table, 0, 0, 0, 0);
    for (unsigned step = 1; step <= 3; ++step) {
        const unsigned old = step - 1, next = step % 3;
        unsigned played[SOUND_CUES];
        memcpy(played, sound_calls, sizeof(played));
        const unsigned selected = 6 + step;
        keys[VK_XBUTTON1] = true;
        const double blend = 1 - exp(-0.01 / 0.055);
        near(frame(10), fov_at(optics[old][3] + (optics[next][3] - optics[old][3]) * blend), 2e-5);
        assert(vm.body == (int)next);
        for (unsigned cue = 0; cue < SOUND_CUES; ++cue)
            assert(sound_calls[cue] == played[cue] + (cue == selected));
        frame(20);
        assert(vm.body == (int)next && sound_calls[selected] == played[selected] + 1);
        keys[VK_XBUTTON1] = false;
        float fov = 0;
        for (unsigned f = 0; f < 9; ++f)
            fov = frame(100);
        near(fov, fov_at(optics[next][3]), 2e-5);
        assert_eye(&vm, optics[next][0], optics[next][1], optics[next][2], -3.28484);
    }
    const unsigned before_exit = ambient_sound_calls;
    in_ui = true;
    near(frame(70), fov_at(1.075), 2e-5);
    assert_cvars(0, 0, 0);
    near(frame(70), 90, 1e-6);
    assert(vm.sequence == VM_SEQ_FIRE && vm.layer_sequence == VM_SEQ_FIRE &&
           vm.vm_layers[0].sequence == VM_SEQ_FIRE && ambient_sound_calls == before_exit);
    assert_cvars(2, 1, 3);
    in_ui = false;
    vm.sequence = VM_SEQ_IDLE;
    near(frame(80), fov_at(1.075), 2e-5);
    near(frame(80), fov_at(1.15), 2e-5);
    cursor_visible = true;
    near(frame(70), fov_at(1.075), 2e-5);
    near(frame(70), 90, 1e-6);
    assert(vm.sequence == VM_SEQ_IDLE);
    cursor_visible = false;
    frame(80);
    frame(80);
    test_retail_reload_and_overlay_melee();
    player.incap = 1;
    frame(70);
    assert_cvars(2, 1, 3);
    near(frame(70), 90, 1e-6);
    player.incap = 0;
    frame(80);
    frame(80);
    player.life = 1;
    emit_event((GameEvent){.name = "player_death", .victim = LOCAL_USER});
    assert_cvars(2, 1, 3);
    frame(70);
    near(frame(70), 90, 1e-6);
    player.life = 0;
    frame(80);
    frame(80);
    focused = false;
    near(frame(70), fov_at(1.075), 2e-5);
    near(frame(70), 90, 1e-6);
    assert_eye(&vm, 0, 0, 0, 0);
    focused = true;
    frame(80);
    assert_cvars(0, 0, 0);
    sway_root.integer = 7;
    sway_root.real = 7.0f;
    frame(20);
    assert_cvars(0, 0, 0);
    Slot recipients[5]={0};
    INSTALL(recipients,FILTER_GetRecipientCount,recipient_count);
    INSTALL(recipients,FILTER_GetRecipientIndex,recipient_index);
    Object filter={recipients};
    typedef __typeof__(&native_emit) Play;
    Play play=METHOD(Play,&sound,SOUND_EmitSound);
    const char *wav=")weapons/rifle_ak47/gunother/rifle_deploy_1.wav";
#define PLAY(e,path,f) play(&sound,&filter,e,2,path,1.f,70,f,100,NULL,NULL,NULL,0,0,-1)
    PLAY(1,wav,0);
    PLAY(VM_HANDLE,"AK47.Deploy",0);
    assert(deploy_plays==1);
    PLAY(77,wav,0);
    PLAY(1,wav,4);
    recipient=2;
    PLAY(1,wav,0);
    recipient=1;
    assert(deploy_plays==4);
    ak_header[8]^=1; // same slot and pointer, different loaded replacement
    PLAY(1,wav,0); // stale deploy state before the next frame
    assert(deploy_plays==5);
    frame(20);
    assert_cvars(2, 1, 3);
    PLAY(1,wav,0);
    assert(deploy_plays==6);
    ak_header[8]^=1;
    frame(80);
    assert_cvars(0, 0, 0);
    PLAY(WEAPON_HANDLE,wav,0);
    clock_ms += 310;
    PLAY(1,wav,0);
    PLAY(-1,"AK47.Deploy",0);
    assert(deploy_plays==7);
    clock_ms += 790;
    PLAY(1,wav,0);
    assert(deploy_plays==8);
#undef PLAY
    puts("PASS deploy duplicate suppression, remote/control/nonlocal passthrough, re-equip and expiry");
    emit_event((GameEvent){.name = "map_transition"});
    assert_cvars(2, 1, 3);
    player.life = 1;
    frame(80);
    player.life = 0;
    assert_cvars(2, 1, 3);
    const unsigned sets_after_restore = sway_root.sets + movex_root.sets + camera_root.sets;
    keys[VK_XBUTTON2] = false;
    map_name = "maps/smoke_three.bsp";
    emit_event((GameEvent){.name = "game_newmap"});
    frame(20);
    assert_cvars(2, 1, 3);
    assert(sway_root.sets + movex_root.sets + camera_root.sets == sets_after_restore);
    select_viewmodel(&vm_second);
    frame(20);
    assert(second_vm_slots[PVM_CalcViewModelView] != (Slot)original_calc);
    puts("PASS stabilized silent ADS, idle and six fire sequence mappings, three managed ConVars");
}

static void assert_restored(void)
{
    assert(sound_slots[SOUND_EmitSound] == (Slot)native_emit);
    assert(client_slots[CLIENT016_HudProcessInput] == (Slot)fake_hud_process_input);
    assert(mode_slots[CLIENTMODE_OverrideView] == (Slot)original_override);
    assert(vm_slots[PVM_CalcViewModelView] == preexisting_calc);
    assert(base_slots[PLAYER_GetPunchAngle] == (Slot)fixture_punch);
    assert(vm_slots[PVM_FormatViewModelAttachment] == (Slot)fixture_format);
    assert(second_vm_slots[PVM_FormatViewModelAttachment] == (Slot)fixture_format);
    assert(second_vm_slots[PVM_CalcViewModelView] == (Slot)original_calc);
    assert(draw_slots[MODELRENDER_DrawModelExecute] == (Slot)original_model_draw);
    assert(!game_listener && !registered_events);
}

static void assert_shell_base(const VfxVertex *vertices, unsigned count)
{
    assert(count >= PORTS * 6 + VFX_SHELL_INDEX_COUNT);
    const VfxVertex *shell = vertices + PORTS * 6;
    for (unsigned i = 0; i < VFX_SHELL_INDEX_COUNT; ++i) {
        const float *local = vfx_shell_fast_verts[vfx_shell_fast_indices[i]].pos;
        near(shell[i].pos[0], 7 + local[2], 1e-5);
        near(shell[i].pos[1], 8 + local[0], 1e-5);
        near(shell[i].pos[2], 9 + local[1], 1e-5);
    }
}

static void assert_bone_vertices(const VfxVertex *vertices, unsigned count)
{
    assert(captured_draw_copy && count >= PORTS * 6 + VFX_SHELL_INDEX_COUNT);
    const VfxVertex *shell = vertices + PORTS * 6;
    const float (*base)[4] = captured_draw_bones[63];
    for (unsigned i = 0; i < VFX_SHELL_INDEX_COUNT; ++i) {
        const float *local = vfx_shell_fast_verts[vfx_shell_fast_indices[i]].pos;
        for (unsigned r = 0; r < 3; ++r)
            near(shell[i].pos[r], base[r][0] * local[0] + base[r][1] * local[1] +
                 base[r][2] * local[2] + base[r][3], 1e-5);
    }
    for (unsigned i = 0; i < PORTS; ++i) {
        const VfxVertex *quad = vertices + 6 * i;
        const float (*bone)[4] = captured_draw_bones[80 - 3 * i];
        // Attachment local t=(1,2,3), with the glow center displaced -0.20 along local X=-Z_bone.
        for (unsigned r = 0; r < 3; ++r)
            near((quad[0].pos[r] + quad[5].pos[r]) * 0.5f,
                 bone[r][0] + 2 * bone[r][1] + 3.2f * bone[r][2] + bone[r][3], 1e-5);
    }
}

static void test_d3d9_hook(void)
{
    assert(draw_slots[MODELRENDER_DrawModelExecute] != (Slot)original_model_draw);
    init_device(&d3d9_device, false);
    const float gpu_vp[16] = {0, 2, 0, -2, 0, 0, 3, -18, 1.01f, 0, 0, 11.5f, 1, 0, 0, 12};
    memcpy(d3d9_device.gpu_vp, gpu_vp, sizeof(gpu_vp));
    memcpy(d3d9_device.expected_vp, gpu_vp, sizeof(gpu_vp));
    d3d9_device.gpu_read_result = D3D_OK;
    METHOD(DeviceCreated, instance, L4N_OnD3DDeviceCreated)(instance, &d3d9_device.iface, false);
    assert(d3d9_device.refs == 2 && d3d9_device.table.Reset != overlay_reset);
    current_vm->body = 73;
    frame(20);
    assert(current_vm->body == 73);
    // The fixture binds Mouse4 to toggle ADS and Mouse5 to cycle optics.
    keys[VK_XBUTTON1]=true; frame(20);
    keys[VK_XBUTTON1]=false;
    for (unsigned j=0;j<15;j++) frame(20);
    shoulder_root.integer=1;
    const unsigned before_shoulder=set_view_angles_calls;
    for(int k=0;k<12;k++) {
        float pitch=(k%2) ? -3.f : -1.f;
        ViewSetup native=punch_frame(16,pitch,1.f,.5f);
        assert(set_view_angles_calls==before_shoulder && native.fov==90);
        assert(native.angles[0]==fake_engine_angles[0]+pitch);
        assert(native.angles[1]==fake_engine_angles[1]+1.f);
        assert(native.angles[2]==fake_engine_angles[2]+.5f);
    }
    shoulder_root.integer=0;
    punch_frame(16,0,0,0);
    assert(set_view_angles_calls==before_shoulder);
    puts("PASS shoulder native punch and return without residual aim writes");
    const unsigned aim_writes=set_view_angles_calls;
    const float saved_yaw=fake_engine_angles[1];
    for (unsigned optic=0;optic<3;optic++) {
        keys[VK_XBUTTON2]=true; frame(20);
        keys[VK_XBUTTON2]=false;
        for (int j=0;j<60;j++) {
            fake_engine_angles[1]=(float)(j*5-150);
            ViewSetup v=punch_frame(16,0,0,0);
            assert(v.fov==90 && v.angles[1]==fake_engine_angles[1]);
            assert(current_vm->body==73 && set_view_angles_calls==aim_writes);
        }
    }
    fake_engine_angles[1]=saved_yaw;
    keys[VK_XBUTTON1]=true; frame(20);
    keys[VK_XBUTTON1]=false;
    for (unsigned j=0;j<15;j++) frame(20);
    assert_cvars(0,0,0);
    puts("PASS 180 hip turns across all optics: native yaw, FOV, predicted body and no SetViewAngles");

    StudioHeader studio = {.magic = 0x54534449, .version = 49, .length = sizeof(studio), .numbones = 86,
                           .numattach = 23, .attachindex = offsetof(StudioHeader, attachments)};
    float bones[86][3][4] = {0};
    for (unsigned i = 0; i < PORTS; ++i) {
        StudioAttachment *entry = &studio.attachments[21 - i];
        strcpy(studio.names[i], attachment_names[i]);
        entry->nameindex = (char *)studio.names[i] - (char *)entry;
        entry->localbone = 80 - 3 * (int)i;
        const float local[3][4] = {{0, 0, 1, 1}, {0, 1, 0, 2}, {-1, 0, 0, 3}};
        const float world[3][4] = {{0, -1, 0, (float)(10 + i * 3)}, {1, 0, 0, 20}, {0, 0, 1, 30}};
        memcpy(entry->local, local, sizeof(local));
        memcpy(bones[entry->localbone], world, sizeof(world));
    }
    StudioAttachment *core = &studio.attachments[22];
    strcpy(studio.names[PORTS], "evo_core");
    core->nameindex = (char *)studio.names[PORTS] - (char *)core;
    core->localbone = 63;
    memcpy(core->local, smoke_core_local, sizeof(core->local));
    memcpy(bones[core->localbone], smoke_base, sizeof(smoke_base));
    FixtureDrawState state = {.studiohdr = &studio, .renderable = &current_vm->renderable_vtable};
    DrawInfo info = {.renderable = state.renderable, .model = &ak_model, .flags = STUDIO_RENDER_FLAG};
    DrawModelExecute execute = METHOD(DrawModelExecute, &model_render, MODELRENDER_DrawModelExecute);
    const unsigned first_draw = model_draws;
    execute(&model_render, &state, NULL, NULL);
    execute(&model_render, NULL, &info, NULL);
    info.flags = 0;
    execute(&model_render, &state, &info, NULL);
    info.flags = STUDIO_RENDER_FLAG | 0x40000000;
    execute(&model_render, &state, &info, NULL);
    info.flags = STUDIO_RENDER_FLAG | 0x10000000;
    execute(&model_render, &state, &info, NULL);
    info.flags = STUDIO_RENDER_FLAG;
    info.model = &other_model;
    execute(&model_render, &state, &info, NULL);
    info.model = &ak_model;
    state.renderable = &vm.renderable_vtable;
    assert(state.renderable != info.renderable);
    execute(&model_render, &state, &info, NULL);
    assert(model_draws == first_draw + 7 && !context_draw && !d3d9_attempts);

    state.renderable = info.renderable;
    expected_pose_reads = 0;
    expected_vfx_matrix_reads = 0; // Corrected VFX reuses the pre-draw view and projection.
    d3d9_device.inspect_vertices = assert_bone_vertices;
    current_vm->sequence = current_vm->layer_sequence = VM_SEQ_FIRE;
    set_vm_layer(current_vm, VM_SEQ_FIRE);
    check_closed_loop_draw(&state, &info, bones, 86, 2, true);
    assert(last_draw_sequence == VM_SEQ_FIRE && last_draw_overlay_sequence == VM_SEQ_ADS_FIRE &&
           current_vm->layer_sequence == VM_SEQ_FIRE);
    assert(current_vm->body==73 && info.body==0 && captured_body==2);
    assert(context_draw == first_draw + 8 && d3d9_device.draws && d3d9_device.gpu_reads == 1 && !context_refs);
    frame(20);  // Poll the successful GPU + bones frame before exercising the fallback.
    queue_enabled = true;
    current_vm->sequence = current_vm->layer_sequence = VM_SEQ_FIRE_LAYER;
    set_vm_layer(current_vm, VM_SEQ_FIRE_LAYER);
    check_closed_loop_draw(&state, &info, bones, 86, 2, true);
    assert(last_draw_sequence == VM_SEQ_FIRE_LAYER && last_draw_overlay_sequence == VM_SEQ_ADS_FIRE_LAYER &&
           current_vm->layer_sequence == VM_SEQ_FIRE_LAYER);
    assert(context_draw == first_draw + 9 && d3d9_device.gpu_reads == 1 && !context_refs && queued_functor);
    METHOD(FunctorInvoke, queued_functor, FUNCTOR_Invoke)(queued_functor);
    assert(METHOD(FunctorRef, queued_functor, FUNCTOR_Release)(queued_functor) == 0);
    assert(d3d9_device.gpu_reads == 2);
    queued_functor = NULL;
    queue_enabled = false;
    expected_pose_reads = PORTS + 1;
    expected_vfx_matrix_reads = 2;
    d3d9_device.inspect_vertices = assert_shell_base;
    execute(&model_render, &state, &info, NULL);
    assert(pose_reads == PORTS + 1 && d3d9_device.gpu_reads == 3);
    studio.magic = 0;
    check_closed_loop_draw(&state, &info, bones, 86, 2, false);
    assert(pose_reads == PORTS + 1 && d3d9_device.gpu_reads == 4);
    d3d9_device.table.GetViewport = reject_viewport;
    for (unsigned i = 0; i < 3; ++i)
        execute(&model_render, &state, &info, NULL);
    assert(context_draw == first_draw + 14 && d3d9_attempts == 3 && !context_refs);
    frame(20);
    assert(current_vm->body == 8);
    execute(&model_render, &state, &info, NULL);
    assert(model_draws == first_draw + 15 && context_draw == first_draw + 14 && d3d9_attempts == 3);
    puts("PASS DrawModelExecute ADS, corrected 12 port poses and shell, QC inverse fallback, GPU c8, queued draws and D3D9 failure");
}

static void read_config_text(char ini[512])
{
    wchar_t path[1024];
    make_path(path, L"left4dead2\\neko\\kanouaya_flatline.ini");
    FILE *file = _wfopen(path, L"rb");
    assert(file);
    const size_t count = fread(ini, 1, 511, file);
    assert(count > 0 && feof(file) && fclose(file) == 0);
    ini[count] = '\0';
}

static void exercise_choices(HudItem parent[], unsigned index, const char *parent_title,
                             const char *const parent_labels[], unsigned parent_count,
                             const char *title, const char *key, const char *const names[],
                             const int values[], unsigned count, unsigned initial, unsigned final)
{
    HudItem items[9];
    char heading[128], rows[9][64], ini[512], setting[64];
    const char *labels[9], *expected[9];
    assert(count <= ARRAY_COUNT(items) && index < parent_count && parent_count <= ARRAY_COUNT(expected));
    memcpy(expected, parent_labels, parent_count * sizeof(*expected));
    expected[index] = heading;
    for (unsigned step = 0; step <= count; ++step) {
        const unsigned selected = step ? (final + count - step) % count : initial;
        snprintf(heading, sizeof(heading), "%s：%s", title, names[selected]);
        if (step)
            check_hud_page(click(items[selected]), parent_title, true, expected, parent_count, parent);
        read_config_text(ini);
        snprintf(setting, sizeof(setting), "\n%s=%d\n", key, values[selected]);
        assert(strstr(ini, setting));
        for (unsigned i = 0; i < count; ++i) {
            snprintf(rows[i], sizeof(rows[i]), "%s%s", names[i], i == selected ? "（当前）" : "");
            labels[i] = rows[i];
        }
        if (count < 9) labels[count] = "返回";
        check_hud_page(click(parent[index]), heading, true, labels, count + (count < 9), items);
    }
    // Full lists have no back row; reselect the current value to leave them.
    check_hud_page(click(items[count < 9 ? count : final]), parent_title, true, expected, parent_count, parent);
}

static void check_points(const char *source, unsigned field, int value, HudItem items[9])
{
    static const char *const titles[] = {"进化积分","小丧尸积分","特感积分","Tank/女巫积分"};
    static const char *const keys[] = {"evo_tier_pts","evo_common_pts","evo_special_pts","evo_boss_pts"};
    static const int presets[][4] = {{10,20,30,40},{1,2,3,4},{1,3,5,10},{3,5,10,0}};
    char heading[128], rows[4][64], ini[512], setting[64];
    const char *labels[9];
    if (value) snprintf(heading, sizeof(heading), "%s：%d 分", titles[field], value);
    else snprintf(heading, sizeof(heading), "%s：直接进化", titles[field]);
    for (int i = 0; i < 4; ++i) {
        const int pts = presets[field][i];
        const char *mark = pts == value ? "（当前）" : "";
        if (pts) snprintf(rows[i], sizeof(rows[i]), "%d 分%s", pts, mark);
        else snprintf(rows[i], sizeof(rows[i]), "直接进化%s", mark);
        labels[i] = rows[i];
    }
    labels[4] = field ? "+1" : "+5";
    labels[5] = field ? "-1" : "-5";
    labels[6] = field == 1 ? "返回" : field ? "+5" : "+10";
    labels[7] = field ? "-5" : "-10";
    labels[8] = "返回";
    check_hud_page(source, heading, true, labels, field == 1 ? 7 : 9, items);
    read_config_text(ini);
    snprintf(setting, sizeof(setting), "\n%s=%d\n", keys[field], value);
    assert(strstr(ini, setting));
}

static void exercise_points(HudItem fields[], unsigned field, int initial, unsigned final_slot,
                            int final_value, const char *const custom[])
{
    HudItem items[9];
    check_points(click(fields[field]), field, initial, items);
    // Actual callback slots (zero based), with an explicit oracle for each refreshed page.
    static const int sequence[][15][2] = {
        {{0,10},{1,20},{2,30},{3,40},{4,45},{5,40},{6,50},{7,40},{0,10},{7,5},{5,5},{3,40},{6,50},{-1,0}},
        {{0,1},{1,2},{2,3},{3,4},{4,5},{4,6},{5,5},{0,1},{5,1},{3,4},{4,5},{-1,0}},
        {{0,1},{1,3},{2,5},{3,10},{4,11},{5,10},{6,15},{7,10},{1,3},{7,1},{5,1},{3,10},{6,15},{6,20},{-1,0}},
        {{0,3},{1,5},{2,10},{3,0},{5,0},{4,1},{5,1},{3,0},{6,5},{7,1},{2,10},{6,15},{6,20},{-1,0}}
    };
    for (unsigned i = 0; i < ARRAY_COUNT(sequence[field]); ++i) {
        const int slot = sequence[field][i][0];
        if (slot < 0) break;
        check_points(click(items[slot]), field, sequence[field][i][1], items);
    }
    static const int start[] = {50,5,20,20}, cap[] = {100,10,50,100}, step[] = {10,1,5,5};
    for (int pts = start[field]; pts < cap[field]; pts += step[field])
        check_points(click(items[field == 1 ? 4 : 6]), field, pts + step[field], items);
    check_points(click(items[4]), field, cap[field], items);
    if (field != 1) {
        check_points(click(items[6]), field, cap[field], items);
        check_points(click(items[5]), field, cap[field] - (field ? 1 : 5), items);
        check_points(click(items[6]), field, cap[field], items);
    }
    if (field == 0 && final_value == 50) {
        check_points(click(items[3]), field, 40, items);
        check_points(click(items[6]), field, 50, items);
    } else if (field == 3 && final_value == 20) {
        check_points(click(items[2]), field, 10, items);
        check_points(click(items[6]), field, 15, items);
        check_points(click(items[6]), field, 20, items);
    } else {
        check_points(click(items[final_slot]), field, final_value, items);
        check_points(click(items[final_slot]), field, final_value, items);
    }
    check_hud_page(click(items[field == 1 ? 6 : 8]), "自定义进化", true, custom, 5, fields);
}

static void test_misc_menu(void)
{
    assert(sound_slots[SOUND_EmitSound] != (Slot)native_emit);
    typedef __typeof__(&native_emit) Emit;
    METHOD(Emit, &sound, SOUND_EmitSound)(&sound, &player, 1, 2, "weapons/rifle_ak47/gunfire/rifle_fire_1.wav",
        .5f, 70, 0, 99, &vm, &weapon_entity, &entities, 1, .25f, -1);
    assert(native_calls == 1);
    HudItem flatline[5], misc[6], audio[4];
    const char *const enabled[] = {"战术换弹：开", "低弹药提示：开", "跑步持枪：开", "下蹲持枪：开", "特感击杀反馈：开", "返回"};
    const char *const muted[] = {"战术换弹：开", "低弹药提示：关", "跑步持枪：开", "下蹲持枪：开", "特感击杀反馈：开", "返回"};
    const char *const disabled[] = {"战术换弹：关", "低弹药提示：开", "跑步持枪：开", "下蹲持枪：开", "特感击杀反馈：开", "返回"};
    const char *const no_sprint[] = {"战术换弹：开", "低弹药提示：开", "跑步持枪：关", "下蹲持枪：开", "特感击杀反馈：开", "返回"};
    const char *const no_crouch[] = {"战术换弹：开", "低弹药提示：开", "跑步持枪：开", "下蹲持枪：关", "特感击杀反馈：开", "返回"};
    const char *const no_killfb[] = {"战术换弹：开", "低弹药提示：开", "跑步持枪：开", "下蹲持枪：开", "特感击杀反馈：关", "返回"};
    char ini[512];
    open_flatline(flatline);
    check_hud_page(click(flatline[4]), "杂项", true, enabled, ARRAY_COUNT(enabled), misc);
    check_hud_page(click(misc[0]), "杂项", true, disabled, ARRAY_COUNT(disabled), misc);
    read_config_text(ini);
    assert(strstr(ini, "tactical_reload=0\n"));

    const int clip = weapon_entity.clip;
    weapon_entity.clip = 25;
    frame(20);
    start_retail_reload(current_vm);
    frame(20);
    assert(current_vm->sequence == VM_SEQ_IDLE && current_vm->layer_sequence == VM_SEQ_RELOAD_LAYER &&
           current_vm->vm_layers[0].sequence == VM_SEQ_RELOAD_LAYER);
    current_vm->sequence = VM_SEQ_RELOAD;
    frame(20);
    assert(current_vm->sequence == VM_SEQ_RELOAD);

    check_hud_page(click(misc[0]), "杂项", true, enabled, ARRAY_COUNT(enabled), misc);
    read_config_text(ini);
    assert(strstr(ini, "tactical_reload=1\n"));
    current_vm->sequence = VM_SEQ_RELOAD_LAYER;
    frame(20);
    assert(current_vm->sequence == VM_SEQ_RELOAD_LAYER && current_vm->layer_sequence == VM_SEQ_RELOAD_LAYER &&
           current_vm->vm_layers[0].sequence == VM_SEQ_RELOAD_LAYER);  // Re-enabling cannot reclassify it.
    finish_retail_reload(current_vm);
    weapon_entity.clip = clip;
    frame(20);
    for (int pass = 0; pass < 2; ++pass) {
        weapon_entity.clip = 11;
        frame(20);
        float previous = 0;
        for (int left = 10; left >= 0; --left) {
            const unsigned before = ambient_sound_calls;
            weapon_entity.clip = left;
            frame(20);
            if (left >= 6 || pass) {
                assert(ambient_sound_calls == before);
                continue;
            }
            assert(ambient_sound_calls == before + 1);
            assert(played_sounds[before].cue == (left >= 5 ? 10u : left ? 11u : 12u));
            const float volume = played_sounds[before].volume;
            assert(left ? volume > previous : volume == previous);
            near(volume, left ? 0.55f + 0.45f * (5 - left) / 4.0f : 1.0f, 1e-6);
            previous = volume;
        }
        check_hud_page(click(misc[1]), "杂项", true, pass ? enabled : muted, ARRAY_COUNT(enabled), misc);
        read_config_text(ini);
        assert(strstr(ini, pass ? "low_ammo_cue=1\n" : "low_ammo_cue=0\n"));
    }
    weapon_entity.clip = clip;
    frame(20);
    check_hud_page(click(misc[2]), "杂项", true, no_sprint, ARRAY_COUNT(no_sprint), misc);
    read_config_text(ini);
    assert(strstr(ini, "sprint_anim=0\n"));
    check_hud_page(click(misc[2]), "杂项", true, enabled, ARRAY_COUNT(enabled), misc);
    read_config_text(ini);
    assert(strstr(ini, "sprint_anim=1\n"));
    check_hud_page(click(misc[3]), "杂项", true, no_crouch, ARRAY_COUNT(no_crouch), misc);
    read_config_text(ini);
    assert(strstr(ini, "crouch_anim=0\n"));
    check_hud_page(click(misc[3]), "杂项", true, enabled, ARRAY_COUNT(enabled), misc);
    read_config_text(ini);
    assert(strstr(ini, "crouch_anim=1\n"));
    check_hud_page(click(misc[4]), "杂项", true, no_killfb, ARRAY_COUNT(no_killfb), misc);
    read_config_text(ini);
    assert(strstr(ini, "kill_feedback=0\n"));
    check_hud_page(click(misc[4]), "杂项", true, enabled, ARRAY_COUNT(enabled), misc);
    read_config_text(ini);
    assert(strstr(ini, "kill_feedback=1\n"));
    check_flatline(click(misc[5]), flatline);
    read_config_text(ini);
    assert(strstr(ini, "indep_gunfire=1\n"));
    const char *audio_labels[] = {"枪声音效：02 灵动变调", "独立枪声音量：100%", "进化音效音量：100%", "返回"};
    check_hud_page(click(flatline[3]), "音效", true, audio_labels, ARRAY_COUNT(audio_labels), audio);
    const char *presets[] = {"01 自然微调", "02 灵动变调", "03 六变体丰富"};
    const int ids[] = {0, 1, 2};
    const char *volumes[] = {"关闭", "60%", "70%", "80%", "90%", "100%", "110%", "120%", "130%", "140%"};
    const int percentages[] = {0, 60, 70, 80, 90, 100, 110, 120, 130, 140};
    exercise_choices(audio, 0, "音效", audio_labels, ARRAY_COUNT(audio_labels),
                     "枪声音效", "gunfire_sound", presets, ids, 3, 1, 1);
    exercise_choices(audio, 1, "音效", audio_labels, ARRAY_COUNT(audio_labels),
                     "独立枪声音量", "gunfire_vol_pct", volumes + 1, percentages + 1, 9, 4, 4);
    exercise_choices(audio, 2, "音效", audio_labels, ARRAY_COUNT(audio_labels),
                     "进化音效音量", "evo_vol_pct", volumes, percentages, 9, 5, 0);
    exercise_choices(audio, 2, "音效", audio_labels, ARRAY_COUNT(audio_labels),
                     "进化音效音量", "evo_vol_pct", volumes, percentages, 9, 0, 5);
    check_flatline(click(audio[3]), flatline);
    check_hud_page(click(flatline[4]), "杂项", true, enabled, ARRAY_COUNT(enabled), misc);
    read_config_text(ini);
    assert(!strstr(ini,"gunfire_preset=") && strstr(ini,"gunfire_sound=1\n") && strstr(ini,"gunfire_vol_pct=100\n"));
    assert(SOUND_CUES == 13);
    puts("PASS last six ramp, final shot, reload suppression and persisted low ammo toggle");
    puts("PASS Misc tactical reload menu, INI persistence, disabled 7/8 and in-flight latch");
}

static void test_appearance_menu(void)
{
    const char *const names_skin[] = {"最高段位","散热器","重金属","过热"};
    HudItem flatline[5], appearance[7], skins[5];
    open_flatline(flatline);
    check_appearance_page(click(flatline[0]), 100, 100, "换色：最高段位", appearance);
    check_hud_page(click(appearance[0]), "换色", true, recolor_labels, ARRAY_COUNT(recolor_labels), skins);
    char after[512];
    for (unsigned i = 0; i < ARRAY_COUNT(names_skin); ++i) {
        char title[80], current[64], key[32];
        const char *labels_skin[] = {names_skin[0],names_skin[1],names_skin[2],names_skin[3],"返回"};
        snprintf(title, sizeof(title), "换色 · 当前：%s", names_skin[i]);
        snprintf(current, sizeof(current), "%s（当前）", names_skin[i]);
        labels_skin[i] = current;
        check_hud_page(click(skins[i]), title, true, labels_skin, ARRAY_COUNT(labels_skin), skins);
        read_config_text(after);
        snprintf(key, sizeof(key), "skin_variant=%u\n", i);
        assert(strstr(after,key));
    }
    const char *titles[] = {"金属度", "高光度", "暗处亮度", "特效亮度"};
    const char *keys[] = {"metallic_pct", "gloss_pct", "dark_bright_pct", "vfx_bright_pct"};
    const unsigned final[] = {6, 3, 4, 4};
    const char *names[] = {"60%", "70%", "80%", "90%", "100%", "110%", "120%", "130%", "140%"};
    const int values[] = {60,70,80,90,100,110,120,130,140};
    const char *labels[] = {"换色：过热", "金属度：100%", "高光度：100%", "暗处亮度：100%", "特效亮度：100%", "随机换色：关", "返回"};
    check_hud_page(click(skins[4]), "外观", true, labels, ARRAY_COUNT(labels), appearance);
    char saved[4][48];
    for (unsigned j = 0; j < 4; ++j) {
        exercise_choices(appearance, j + 1, "外观", labels, ARRAY_COUNT(labels),
                         titles[j], keys[j], names, values, 9, 4, final[j]);
        snprintf(saved[j], sizeof(saved[j]), "%s：%s", titles[j], names[final[j]]);
        labels[j + 1] = saved[j];
    }
    check_flatline(click(appearance[6]), flatline);
    read_config_text(after);
    assert(!strstr(after, "b05_shader="));
    assert(strstr(after, "skin_variant=3\nmetallic_pct=120\ngloss_pct=90\n"));
    check_appearance_page(click(flatline[0]), 120, 90, "换色：过热", appearance);
    const char *random_page = click(appearance[5]);
    assert(strstr(random_page,"随机换色：开"));
    unsigned previous = 3, mask = 0;
    char level[64];
    for (unsigned i=0; i<12; ++i) {
        if (i) {
            emit_event((GameEvent){.name="map_transition"});
            snprintf(level,sizeof(level),"maps/custom%u.bsp",i);
            map_name = level;
            emit_event((GameEvent){.name="game_newmap"});
            frame(20);
        }
        read_config_text(after);
        const char *key = strstr(after,"skin_variant=");
        unsigned skin;
        assert(key && sscanf(key,"skin_variant=%u",&skin)==1 && skin<4 && skin!=previous);
        assert(!(mask & (1u<<skin)));
        mask |= 1u<<skin;
        previous = skin;
        char history[48];
        snprintf(history,sizeof(history),"random_skin=1\nskins_used=%u\n",mask);
        assert(strstr(after,history));
        if ((i%4)==3) { assert(mask==15); mask=0; }
        emit_event((GameEvent){.name="game_newmap"});
        emit_event((GameEvent){.name="round_start"});
        frame(20);
        char again[512];
        read_config_text(again);
        assert(!strcmp(after,again));
    }
    assert(strstr(click(skins[3]),"当前：过热"));
    read_config_text(after);
    assert(strstr(after,"random_skin=0\nskins_used=0\n"));
    map_name = "maps/smoke_three.bsp";
    frame(20);
    check_appearance_page(click(flatline[0]),120,90,"换色：过热",NULL);
    puts("PASS random skin: 3 complete cycles, duplicate map events, manual override");
    puts("PASS appearance: recolor, 4 x 9 selected presets, persisted INI");
}

static void check_optic_page(const char *source, const char *heading, bool refresh, bool toggle,
                             bool keys_rotated, bool optic_key_rotated, bool fov_zoom, HudItem items[5])
{
    const char *const labels[] = {
        toggle ? "开镜方式：切换" : "开镜方式：按住",
        keys_rotated ? "开镜热键：Mouse4" : "开镜热键：Mouse5",
        optic_key_rotated ? "切镜热键：Mouse5" : "切镜热键：Mouse4",
        fov_zoom ? "FOV 变倍：开" : "FOV 变倍：关", "返回"
    };
    check_hud_page(source, heading, refresh, labels, ARRAY_COUNT(labels), items);
}

static void test_optic_menu(void)
{
    HudItem flatline[5], optic[5];
    open_flatline(flatline);
    check_optic_page(click(flatline[1]), "瞄具 · 当前：原配机瞄 (1.15x)", true, false, false, false, true, NULL);
    clock_ms += 300;
    frame(20);
    for (unsigned i = 0; i < 2; ++i) {
        keys[VK_XBUTTON1] = true;
        frame(20);
        assert(current_vm->body == (int)i + 1);
        keys[VK_XBUTTON1] = false;
        frame(20);
    }
    const char *const heading = "瞄具 · 当前：2x HCOG (1.65x)";
    check_optic_page(click(flatline[1]), heading, true, false, false, false, true, optic);
    check_optic_page(click(optic[0]), heading, true, true, false, false, true, optic);
    const char *ads[] = {"Mouse5", "Mouse4", "中键", "V", "Alt", "C"};
    const char *switches[] = {"Mouse4", "Mouse5", "B", "T", "N", "中键"};
    const int ads_codes[] = {6, 5, 4, 'V', 18, 'C'};
    const int switch_codes[] = {5, 6, 'B', 'T', 'N', 4};
    const char *optic_labels[] = {"开镜方式：切换", "开镜热键：Mouse5", "切镜热键：Mouse4", "FOV 变倍：开", "返回"};
    exercise_choices(optic, 1, heading, optic_labels, ARRAY_COUNT(optic_labels),
                     "开镜热键", "ads_vk", ads, ads_codes, 6, 0, 1);
    optic_labels[1] = "开镜热键：Mouse4";
    exercise_choices(optic, 2, heading, optic_labels, ARRAY_COUNT(optic_labels),
                     "切镜热键", "optic_vk", switches, switch_codes, 6, 0, 1);

    check_optic_page(click(optic[3]), heading, true, true, true, true, false, optic);
    check_flatline(click(optic[4]), flatline);
    char ini[512];
    read_config_text(ini);
    assert(strstr(ini, "optic=2\n") && strstr(ini, "ads_vk=5\n") && strstr(ini, "optic_vk=6\n") &&
           strstr(ini, "ads_toggle=1\n") && strstr(ini, "fov_zoom=0\n"));
    puts("PASS optic submenu: hotkey updates heading, five optic/audio choice pages return to live parents, mark current, refresh and persist all 33 options");
}

static void test_one_kill_evo(void)
{
    HudItem evo[7];
    check_evo_page(open_evo(), true, 60, 2, 0, false, evo);
    const char *max_page = click(evo[5]);
    assert(strstr(max_page,"默认满级：开") && strstr(max_page,"阶段 3 | 积分 60"));
    assert(strstr(click(evo[0]),"阶段 3 | 积分 80 | Encore 1"));
    check_evo_page(click(evo[5]), true, 80, 2, 1, false, evo);
    assert(strstr(click(evo[5]),"默认满级：开"));
    assert(strstr(click(evo[1]),"阶段 3 | 积分 0 | Encore 0"));
    check_evo_page(click(evo[5]), true, 0, 0, 0, false, evo);
    puts("PASS start max: real score preserved, Encore, reset, disable");
    check_evo_page(click(evo[1]), true, 0, 0, 0, false, evo);
    check_evo_page(click(evo[2]), true, 0, 0, 0, true, evo);
    char ini[512];
    read_config_text(ini);
    assert(strstr(ini, "one_kill_evo=1\n"));
    GameEvent common = {.name = "infected_death", .attacker = LOCAL_USER, .weapon_id = 26};
    const unsigned scores[] = {20, 40, 60, 80};
    for (unsigned k = 0; k < ARRAY_COUNT(scores); ++k) {
        const unsigned sound_before = ambient_sound_calls;
        common.victim = 1200 + (int)k;
        emit_event(common);
        check_evo_page(open_evo(), true, scores[k], 1 + k / 2, 0, true, evo);
        frame(20);
        assert_single_evo_sound(sound_before, 1 + k / 2, k % 2 != 0);
    }

    const GameEvent special = {.name = "player_death", .attacker = LOCAL_USER, .victim = 1210,
                               .weapon = "rifle_ak47", .victim_name = "Hunter"};
    GameEvent diag = special;
    diag.victim_name = "(4)Jockey\n\"";
    emit_event(diag);
    diag.aborted = true;
    emit_event(diag);
    diag.aborted = false;
    diag.weapon = NULL;
    emit_event(diag);
    diag.weapon = "other";
    emit_event(diag);
    diag.attacker = 0;
    emit_event(diag);
    diag.attacker = LOCAL_USER + 1;
    for (int i = 0; i < 25; ++i)
        emit_event(diag);
    assert_score(80, 2, 0);
    emit_event(special);
    assert_score(100, 3, 0);
    clock_ms += 200;
    const GameEvent boss = {.name = "tank_killed", .attacker = LOCAL_USER, .victim = special.victim,
                            .weapon_id = 26};
    emit_event(boss);
    assert_score(100, 3, 0);  // Same kill, already completed, no extra Encore.
    emit_event(boss);
    check_evo_page(open_evo(), true, 100, 3, 0, true, evo);

    check_evo_page(click(evo[2]), true, 100, 3, 0, false, evo);
    read_config_text(ini);
    assert(strstr(ini, "one_kill_evo=0\n"));
    common.victim = 1211;
    emit_event(common);
    assert_score(101, 3, 0);
    frame(20);
    const unsigned before = ambient_sound_calls;
    const char *capped[] = {"一键触发", "重置本局积分", "杀一测试：关", "满阶段进化：关", "自定义进化", "默认满级：关", "返回"};
    check_hud_page(click(evo[3]), "进化 · 阶段 3 | 积分 101 | 已满", true, capped, ARRAY_COUNT(capped), evo);
    check_hud_page(click(evo[0]), "进化 · 阶段 3 | 积分 101 | 已满 · 已满阶段", true, capped, ARRAY_COUNT(capped), evo);
    check_hud_page(open_evo(), "进化 · 阶段 3 | 积分 101 | 已满", true, capped, ARRAY_COUNT(capped), evo);
    check_evo_page(click(evo[3]), true, 101, 3, 0, false, evo);
    check_evo_page(click(evo[1]), true, 0, 0, 0, false, NULL);
    frame(20);
    assert(ambient_sound_calls == before);
    const char *custom[] = {"进化积分：20 分", "小丧尸积分：1 分", "特感积分：5 分", "Tank/女巫积分：20 分", "返回"};
    HudItem fields[5];
    check_hud_page(click(evo[4]), "自定义进化", true, custom, ARRAY_COUNT(custom), fields);
    exercise_points(fields, 0, 20, 1, 20, custom);
    exercise_points(fields, 1, 1, 0, 1, custom);
    exercise_points(fields, 2, 5, 2, 5, custom);
    custom[3] = "Tank/女巫积分：直接进化";
    exercise_points(fields, 3, 20, 3, 0, custom);
    puts("PASS point pages: sticky presets, all deltas, boundaries, direct boss, explicit back on all four pages");
    for (int i=0; i<18; ++i) {
        common.victim = 1250+i;
        emit_event(common);
    }
    emit_event(special);
    assert_score(23, 1, 0);
    emit_event(boss);
    emit_event(boss);
    assert_score(20, 1, 0);
    select_viewmodel(&vm);
    frame(20);
    assert_single_evo_sound(before, 1, false);
    select_viewmodel(&vm_second);
    frame(20);
    custom[3] = "Tank/女巫积分：20 分";
    exercise_points(fields, 3, 0, 6, 20, custom);
    check_evo_page(click(fields[4]), true, 20, 1, 0, false, evo);
    check_evo_page(click(evo[1]), true, 0, 0, 0, false, NULL);
    emit_event(common);
    check_evo_page(click(evo[0]), true, 20, 1, 0, false, evo);
    vm_second.model = 2;
    frame(20);
    assert(ambient_sound_calls == before + 1);
    vm_second.model = 1;
    frame(20);
    assert_single_evo_sound(before + 1, 1, false);
    check_evo_page(click(evo[1]), true, 0, 0, 0, false, NULL);
    // Rebase without resetting the sound bags: exercise both variants of stages 1 and 2.
    click(evo[0]);
    frame(20);
    click(evo[0]);
    frame(20);
    check_hud_page(click(evo[4]), "自定义进化", true, custom, ARRAY_COUNT(custom), fields);
    custom[0] = "进化积分：50 分";
    exercise_points(fields, 0, 20, 6, 50, custom);
    check_evo_page(click(fields[4]), true, 40, 0, 0, false, evo);
    click(evo[0]);
    frame(20);
    assert_score(50, 1, 0);
    click(evo[0]);
    frame(20);
    assert_score(100, 1, 0);
    check_hud_page(click(evo[4]), "自定义进化", true, custom, ARRAY_COUNT(custom), fields);
    custom[0] = "进化积分：20 分";
    exercise_points(fields, 0, 50, 1, 20, custom);
    check_evo_page(click(fields[4]), true, 100, 3, 0, false, evo);
    check_evo_page(click(evo[1]), true, 0, 0, 0, false, evo);
    check_flatline(click(evo[6]), NULL);
    for (unsigned i = 0; i < SOUND_CUES; ++i)
        assert(precache_calls[i] && sound_calls[i]);
    puts("PASS 13 cues, custom menu, instant boss, max FX off, pending replay and tier sync");
    puts("PASS one-kill submenu mode: three LEVELUPs, Encore, deduplicated special/boss alias, normal +1 after disabling");
}

static void test_hud_and_destroy(void)
{
    test_misc_menu();
    test_appearance_menu();
    test_optic_menu();
    HudItem root[2], evo[7];
    check_hud_page(menu(false), "Kanouaya的皮肤", false, root_labels, ARRAY_COUNT(root_labels), root);
    assert(!root[0].callback((void *)(uintptr_t)999));
    assert(remove_calls == 0 && add_calls == GAME_EVENT_COUNT);

    check_evo_page(open_evo(), true, 0, 0, 0, false, evo);
    check_evo_page(click(evo[0]), true, 20, 1, 0, false, evo);
    const unsigned before = ambient_sound_calls;
    frame(20);
    assert_single_evo_sound(before, 1, false);
    assert(vm_second.body == 8);
    frame(1050);
    assert(vm_second.body == 5);
    assert_idle_shell(1);
    check_evo_page(click(evo[1]), true, 0, 0, 0, false, evo);
    frame(20);
    assert(vm_second.body == 2);
    check_evo_page(click(evo[0]), true, 20, 1, 0, false, evo);
    frame(20);
    check_evo_page(click(evo[0]), true, 40, 1, 0, false, evo);
    frame(20);
    check_evo_page(click(evo[0]), true, 60, 2, 0, false, evo);
    frame(20);
    clock_ms += 300;
    frame(20);
    keys[VK_XBUTTON1] = true;
    frame(80);
    assert_cvars(0, 0, 0);
    keys[VK_XBUTTON1] = false;
    test_d3d9_hook();
    test_one_kill_evo();
    connected = false;
    HudItem parent[5], appearance[7];
    open_flatline(parent);
    check_appearance_page(click(parent[0]),120,90,"换色：过热",appearance);
    const char *options = click(appearance[5]);
    assert(strstr(options,"随机换色：开") && strstr(options,"换色：过热"));
    assert(strstr(click(evo[5]),"默认满级：开"));
    connected = true;
    assert(METHOD(Destroy, instance, L4N_Dtor)(instance, 1) == instance);
    assert(d3d9_device.table.Reset == overlay_reset && d3d9_device.refs == 1);
    assert_cvars(2, 1, 3);
    assert_restored();
    assert(remove_calls == 1);
    puts("PASS single root entry, in-place navigation, evolution simulate/reset callbacks, and L4N destructor");
}

int main(int argc, char **argv)
{
    wchar_t ini[1024], legacy_ini[1024], log[1024];
    make_path(ini, L"left4dead2\\neko\\kanouaya_flatline.ini");
    make_path(legacy_ini, L"left4dead2\\neko\\flatline_evo_config.ini");
    make_path(log, L"left4dead2\\neko\\kanouaya_skin.log");
    _wremove(ini);
    _wremove(legacy_ini);
    _wremove(log);
    const uintptr_t globals_slot = (uintptr_t)GetModuleHandleW(NULL) + CLIENT_GPGLOBALS_RVA;
    const uintptr_t globals_space = (uintptr_t)client_globals_rva_space;
    assert(globals_slot >= globals_space &&
           globals_slot - globals_space <= sizeof(client_globals_rva_space) - sizeof(void *));
    fake_globals[GLOBALVARS_CURTIME_OFFSET / sizeof(float)] = fixture_curtime;
    void *globals = fake_globals;
    memcpy(client_globals_rva_space + (globals_slot - globals_space), &globals, sizeof(globals));
    install_fixtures();
    retail_lyt = argc == 2 && !strcmp(argv[1], "--lyt-retail");
    invalid_lyt = argc == 2 && !strcmp(argv[1], "--lyt-invalid");
    late_lyt = argc == 2 && !strcmp(argv[1], "--lyt-late");
    lyt_fixture = retail_lyt || invalid_lyt || late_lyt || (argc == 2 && !strcmp(argv[1], "--lyt"));
    if (retail_lyt || invalid_lyt || late_lyt) {
        retail_text[48] = lyt_elem;
        retail_text[48].m_pVarName = late_lyt ? "other[0]" : "m_szScriptedHUDStringSet[0]";
        if (invalid_lyt) retail_text[48].m_StringBufferSize = 64;
        retail_text[49] = lyt_text[0];
        retail_text[49].m_pArrayProp = NULL;
        lyt_table.m_pProps = retail_text;
        lyt_table.m_nProps = ARRAY_COUNT(retail_text);
    }
    if (lyt_fixture) {
        INSTALL(lyt_slots, UNKNOWN_GetBaseEntity, get_base);
        INSTALL(first_net_slots, RETAIL_CLASS, lyt_class_of);
        INSTALL(first_net_slots, RETAIL_NOTIFY, unexpected_notification);
        INSTALL(lyt_slots, RETAIL_CLASS, lyt_class_of);
        INSTALL(lyt_slots, RETAIL_NOTIFY, unexpected_notification);
        INSTALL(boss_net_slots, RETAIL_CLASS, lyt_class_of);
        INSTALL(boss_net_slots, RETAIL_NOTIFY, unexpected_notification);
        INSTALL(entity_slots, ENTS_GetClientNetworkable, lyt_network);
        weapon_class.m_pNext = &lyt_class;
        strcpy(fake_rules.hud[1],"特感\n3");
        strcpy(fake_rules.hud[2],"丧尸\n70");
        strcpy(fake_rules.hud[3],"友伤\n0");
        strcpy(fake_rules.hud[4],"名字\nLocal");
    }
    HMODULE dll = load_plugin();
    test_bind_and_evo();
    test_ads_hooks();
    test_hud_and_destroy();
    assert(FreeLibrary(dll));
    assert_restored();

    disable_callpair_signature();
    fake_client_engine = NULL;
    assert(!strcmp(player_props[player_table.m_nProps - 1].m_pVarName, "m_lifeState"));
    --player_table.m_nProps;
    // Keep the existing plain-name fallback covered on a separate load.
    base_player_props[0].m_pVarName = "m_hViewModel";
    base_player_props[0].m_bInsideArray = false;
    base_player_table.m_nProps = 1; // Remove indexed arms property too: exercise slot-0 +4 fallback.
    dll = load_plugin();
    METHOD(Launch, instance, L4N_OnGameLaunch)(instance);
    HudItem flatline[5];
    connected=false; // Inspect persisted settings before entering the next map.
    const char *unbound=menu(false);
    assert(unbound && !strstr(unbound,root_labels[0]) && !strstr(unbound,root_labels[1]));
    module_loaded("engine");
    module_loaded("client");
    open_flatline(flatline);
    const char *settings = click(flatline[0]);
    assert(strstr(settings,"换色：过热") && strstr(settings,"随机换色：开"));
    connected=true;
    assert(mode_slots[CLIENTMODE_OverrideView] == (Slot)original_override);
    fake_client_engine = &engine;
    emit_event((GameEvent){.name = "round_start"});
    assert(mode_slots[CLIENTMODE_OverrideView] != (Slot)original_override);
    const char *first = open_evo();
    assert(strstr(first,"默认满级：开") && strstr(first,"阶段 3 | 积分 0"));
    frame(20);
    assert(vm_second.body == 8);
    char first_ini[512];
    read_config_text(first_ini);
    assert(strstr(first_ini,"random_skin=1") && !strstr(first_ini,"skin_variant=3") &&
           !strstr(first_ini,"skins_used=0"));
    puts("PASS first entry after reload: max stage, zero points and new skin");
    check_optic_page(click(flatline[1]), "瞄具 · 当前：2x HCOG (1.65x)", true, true, true, true, false, NULL);
    frame(20);
    assert(vm_second.body == 8 && second_vm_slots[PVM_CalcViewModelView] != (Slot)original_calc);
    select_viewmodel(&vm);
    frame(20);
    assert(vm_slots[PVM_CalcViewModelView] != preexisting_calc);
    clock_ms += 300;
    frame(20);
    const unsigned before_ads = ambient_sound_calls;
    keys[VK_XBUTTON1] = true;
    near(frame(80), 90.0f, 1e-6);
    near(frame(80), 90.0f, 1e-6);
    assert(ambient_sound_calls == before_ads);
    assert_cvars(0, 0, 0);
    assert_eye(&vm, -5.78032, -5.79817, 0.54517, -3.28484);
    assert(client_slots[CLIENT016_HudProcessInput] != (Slot)fake_hud_process_input);
    assert(FreeLibrary(dll));
    assert_cvars(2, 1, 3);
    assert_restored();
    assert(remove_calls == 2);
    puts("PASS prologue setter fallback, deferred ClientMode, plain viewmodel fallback, saved config and direct FreeLibrary cleanup");

    classes_ready = event_table_ready = false;
    dll = load_plugin();
    module_loaded("engine");
    const unsigned before_client_load = client_mode_calls;
    module_loaded("client");
    assert(client_mode_calls == before_client_load);
    assert(client_slots[CLIENT016_HudProcessInput] != (Slot)fake_hud_process_input);
    const unsigned before_hud = hud_input_calls;
    METHOD(HudProcessInput, &client, CLIENT016_HudProcessInput)(&client, false);
    assert(hud_input_calls == before_hud + 1 && !last_hud_active);
    assert(mode_slots[CLIENTMODE_OverrideView] != (Slot)original_override && !game_listener);
    assert(client_slots[CLIENT016_HudProcessInput] != (Slot)fake_hud_process_input);
    event_table_ready = true;
    METHOD(HudProcessInput, &client, CLIENT016_HudProcessInput)(&client, true);
    assert(hud_input_calls == before_hud + 2 && last_hud_active);
    assert(registered_events == ALL_GAME_EVENTS);
    assert(client_slots[CLIENT016_HudProcessInput] != (Slot)fake_hud_process_input);
    assert(METHOD(Destroy, instance, L4N_Dtor)(instance, 1) == instance);
    assert_restored();
    assert(remove_calls == 3);
    assert(FreeLibrary(dll));
    assert(VirtualFree((void *)preexisting_calc, 0, MEM_RELEASE));
    puts("PASS incomplete runtime keeps bootstrap active and destructor restores HudProcessInput");
    puts("PLUGIN SMOKE PASS");
    return 0;
}
