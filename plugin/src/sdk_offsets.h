#ifndef SDK_OFFSETS_H
#define SDK_OFFSETS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !defined(_WIN32) || !(defined(__i386__) || defined(_M_IX86))
#error This SDK mirror is for Windows x86.
#endif
#define SDK_THISCALL __attribute__((thiscall))

enum {
    L4N_Dtor = 0,  // l4n_plugin.h:8
    L4N_GetInterfaceVersion = 1,  // l4n_plugin.h:10
    L4N_GetName = 2,  // l4n_plugin.h:12
    L4N_GetVersion = 3,  // l4n_plugin.h:13
    L4N_OnModuleLoaded = 4,  // l4n_plugin.h:15
    L4N_OnGameLaunch = 5,  // l4n_plugin.h:16
    L4N_OnD3DCreated = 6,  // l4n_plugin.h:18
    L4N_OnD3DDeviceCreated = 7,  // l4n_plugin.h:19
    L4N_RequestHudMenu = 8,  // l4n_plugin.h:48
    EVENT_GetName = 1,  // igameevents.h:69
    EVENT_GetBool = 5,  // igameevents.h:76
    EVENT_GetInt = 6,  // igameevents.h:77
    EVENT_GetString = 9,  // igameevents.h:80
    LISTENER_Dtor = 0,  // igameevents.h:95
    LISTENER_FireGameEvent = 1,  // igameevents.h:99
    LISTENER_GetEventDebugID = 2,  // igameevents.h:101
    EVENTS_AddListener = 3,  // igameevents.h:116
    EVENTS_FindListener = 4,  // igameevents.h:119
    EVENTS_RemoveListener = 5,  // igameevents.h:122
    ENGINE_GetPlayerInfo = 8,  // cdll_int.h:214
    ENGINE_GetPlayerForUserID = 9,  // cdll_int.h:217
    ENGINE_GetLocalPlayer = 12,  // cdll_int.h:226
    ENGINE_GetViewAngles = 19,  // cdll_int.h:246
    ENGINE_SetViewAngles = 20,  // cdll_int.h:248
    ENGINE_IsInGame = 26,  // cdll_int.h:265
    ENGINE_IsConnected = 27,  // cdll_int.h:267
    ENGINE_GetLevelName = 51,  // cdll_int.h:339
    CLIENT015_GetAllClasses = 6,  // cdll_int.h:528
    ENTS_GetClientNetworkable = 0,  // icliententitylist.h:32
    ENTS_GetClientEntity = 3,  // icliententitylist.h:38
    ENTS_GetClientEntityFromHandle = 4,  // icliententitylist.h:39
    MODEL_GetStudiomodel = 30, // ivmodelinfo.h:101
    MODEL_GetModel = 1,  // ivmodelinfo.h:62
    MODEL_GetModelIndex = 2,  // ivmodelinfo.h:64
    MODEL_GetModelName = 3,  // ivmodelinfo.h:67
    MODEL_GetModelMaterialCount = 17,  // ivmodelinfo.h:81
    MODEL_GetModelMaterials = 18,  // ivmodelinfo.h:82
    MATSYS079_FindMaterial = 70,  // imaterialsystem.h:801
    MATSYS080_FindMaterial = 71,  // Retail CMaterialSystem, RVA 0x18FC0.
    MAT_GetName = 0,
    MAT_GetMappingWidth = 4,  // Retail IMaterial: PrecacheVars, then m_MappingWidth.
    MAT_FindVar = 11,  // imaterial.h:487
    MATVAR_SetFloatValue = 3,  // imaterialvar.h:86
    MATVAR_SDK_SetVecValue_Array = 9,  // imaterialvar.h:100
    MATVAR_SDK_SetVecValue_2 = 10,  // imaterialvar.h:101
    MATVAR_SDK_SetVecValue_3 = 11,  // imaterialvar.h:102
    MATVAR_SDK_SetVecValue_4 = 12,  // imaterialvar.h:103
    MATVAR_SetVecValue_3 = 10,  // Retail CMaterialVar, RVA 0x1BE90, ret 0xC.

    // L4D2 retail prefix has Connect before the SDK's Init.
    // 3918831/l4d2-portal, BaseClientDLL.h:6-13.
    CLIENT016_GetAllClasses = CLIENT015_GetAllClasses + 1,
    CLIENT016_HudProcessInput = 9,
    // L4D2 retail adds HideLoadingPlaque before Con_NPrintf.
    // 3918831/l4d2-portal, EngineClient.h:74-98.
    ENGINE013_GetLevelName = ENGINE_GetLevelName + 1,
    ENGINEVGUI_IsGameUIVisible = 2,  // Retail CEngineVGui: destructor, GetPanel, IsGameUIVisible.
    CLIENTMODE_OverrideView = 19,
    VIEWSETUP_FOV_OFFSET = 0x34,
    VIEWSETUP_ORIGIN_OFFSET = 0x3C,
    VIEWSETUP_ANGLES_OFFSET = 0x48,
    PLAYER_GetPunchAngle = 311,
    PVM_FormatViewModelAttachment = 214,
    CLIENT_GET_FINAL_AIM_START_RVA = 0x252B10,
    CLIENT_GET_FINAL_AIM_END_RVA = 0x252B5F,
    PVM_CalcViewModelView = 222,
    VM_LOCAL_ORIGIN_OFFSET = 0xA0,
    VM_LOCAL_ANGLES_OFFSET = 0xC4,
    VM_ARMS_HANDLE_OFFSET = 0xC9C,  // Retail C_TerrorViewModel::DrawModel (client RVA 0x288A9B: IClientRenderable + 0xC98).
    // Retail C_BaseAnimatingOverlay::m_AnimOverlay / C_AnimationLayer.
    VM_ANIM_OVERLAY_PTR_OFFSET = 0x958,
    VM_ANIM_OVERLAY_COUNT_OFFSET = 0x964,
    ANIM_LAYER_STRIDE = 0x24,
    ANIM_LAYER_ORDER_OFFSET = 0x08,
    ANIM_LAYER_SEQUENCE_OFFSET = 0x0C,
    ANIM_LAYER_WEIGHT_OFFSET = 0x14,
    ANIM_LAYER_CYCLE_OFFSET = 0x1C,
    ANIM_LAYER_OWNER_OFFSET = 0x20,
    ANIM_LAYER_MAX_ORDER = 15,
    SOUND_PrecacheSound = 0,
    SOUND_EmitSound = 5,
    SOUND_EmitAmbientSound = 12,
    FILTER_GetRecipientCount = 3, // Retail engine.dll 0x1B29: mov edx, [eax+0x0C]
    FILTER_GetRecipientIndex = 4, // Retail engine.dll 0x1B42: mov edx, [eax+0x10]
    // Retail Windows x86, Phase 1 l4n_audio_cvar_abi_audit.md, section 1.
    CVAR_FindVar = 12,
    CONVAR_PARENT_OFFSET = 0x1C,
    CONVAR_ICONVAR_OFFSET = 0x18,
    CONVAR_FLOAT_OFFSET = 0x2C,
    CONVAR_INT_OFFSET = 0x30,
    ICONVAR_SetValue_Int = 1,
    ICONVAR_SetValue_Float = 2,
    PATTACH_POINT_FOLLOW = 5,  // Retail particle attachment names, client RVA 0x6D7D14.

    // hl2sdk/l4d2: public/ihandleentity.h:21-23 and public/iclientunknown.h:29-33.
    UNKNOWN_GetBaseEntity = 7,
    // Retail VClientEntityList003 networkable, not the SDK's longer vtable.
    // Slot 2 takes an argument; using it as a getter unbalances the x86 stack.
    // verify_sdk.py checks the getter and its returned ClientClass on disk.
    NETWORKABLE_GetClientClass = 1,
    // hl2sdk/l4d2: public/iclientrenderable.h:69-85, public/icliententity.h:30,
    // game/client/c_baseentity.h:171. The offset describes the SDK base layout only.
    RENDERABLE_GetModel = 9,
    RENDERABLE_SetupBones = 13,  // Retail C_TerrorViewModel IClientRenderable, client RVA 0x3C380, ret 0x10.
    RENDERABLE_LookupAttachment = 33,
    RENDERABLE_GetAttachmentMatrix = 34,
    SDK_ENTITY_RENDERABLE_OFFSET = 4,

    // Retail L4D2 render path, audited by verify_sdk.py.
    MODELRENDER_ForcedMaterialOverride = 1,
    MODELRENDER_DrawModelExecute = 19,
    STUDIORENDER_DrawModelArray2 = 43,
    STUDIORENDER_DrawModelArray = 44,
    DME_STATE_STUDIOHDR_OFFSET = 0x00,
    DME_STATE_RENDERABLE_OFFSET = 0x08,
    DME_INFO_RENDERABLE_OFFSET = 0x18,
    DME_INFO_MODEL_OFFSET = 0x1C,
    DME_INFO_FLAGS_OFFSET = 0x2C,
    STUDIOHDR_LENGTH_OFFSET = 76,
    STUDIOHDR_NUMBONES_OFFSET = 156,
    STUDIOHDR_BONEINDEX_OFFSET = 160,
    STUDIOBONE_STRIDE = 216,
    STUDIOBONE_PARENT_OFFSET = 4,
    STUDIOHDR_NUMATTACH_OFFSET = 240,
    STUDIOHDR_ATTACHINDEX_OFFSET = 244,
    STUDIOATTACH_STRIDE = 92,
    STUDIOATTACH_BONE_OFFSET = 8,
    STUDIOATTACH_LOCAL_OFFSET = 12,
    STUDIO_RENDER_FLAG = 0x1,
    STUDIO_SKIP_DEPTH_MASK = 0x50000000,
    BONE_USED_BY_ANYTHING = 0x7FF00,
    CLIENT_GPGLOBALS_RVA = 0x6C49A8,  // Retail CGlobalVarsBase* gpGlobals, referenced at client RVA 0x184B.
    GLOBALVARS_CURTIME_OFFSET = 0x0C,
    MATSYS080_GetRenderContext = 96,
    MATCTX_AddRef = 0,
    MATCTX_Release = 1,
    MATCTX_Flush = 4,
    MATCTX_GetMatrix_VMatrix = 30,
    MATCTX_GetCallQueue = 142,
    MATCTX_GetToneMappingScaleLinear = 146,
    MATERIAL_VIEW = 0,
    MATERIAL_PROJECTION = 1,
    CALLQUEUE_QueueFunctorInternal = 0,
    FUNCTOR_AddRef = 0,
    FUNCTOR_Release = 1,
    FUNCTOR_Dtor = 2,
    FUNCTOR_Invoke = 3,
    D3D9_Reset = 16,

    // hl2sdk/l4d2: public/dt_common.h:104-110.
    SDK_DPT_INT = 0,
    SDK_DPT_FLOAT = 1,
    SDK_DPT_VECTOR = 2,
    SDK_DPT_ARRAY = 5,
    SDK_DPT_DATATABLE = 6,
    SDK_MAX_DATATABLE_PROPS = 4096
};

// const.h:38,62,86 provides the three array bounds. datamap.h:316-320,406
// expands DECLARE_BYTESWAP_DATADESC to static declarations and friend functions.
typedef struct player_info_s {
    _Alignas(8) uint64_t xuid;
    char name[32];
    int userID;
    char guid[33];
    uint32_t friendsID;
    char friendsName[32];
    bool fakeplayer;
    bool ishltv;
    uint32_t customFiles[4];
    unsigned char filesDownloaded;
} player_info_s;

typedef struct RecvTable RecvTable;
typedef struct RecvProp RecvProp;
typedef struct ClientClass ClientClass;

struct ClientClass {
    void *(__cdecl *m_pCreateFn)(int, int);
    void *(__cdecl *m_pCreateEventFn)(void);
    const char *m_pNetworkName;
    RecvTable *m_pRecvTable;
    ClientClass *m_pNext;
    int m_ClassID;
};

struct RecvProp {
    const char *m_pVarName;
    int m_RecvType;
    int m_Flags;
    int m_StringBufferSize;
    bool m_bInsideArray;
    const void *m_pExtraData;
    RecvProp *m_pArrayProp;
    void (__cdecl *m_ArrayLengthProxy)(void *, int, int);
    void (__cdecl *m_ProxyFn)(const void *, void *, void *);
    void (__cdecl *m_DataTableProxyFn)(const RecvProp *, void **, void *, int);
    RecvTable *m_pDataTable;
    int m_Offset;
    int m_ElementStride;
    int m_nElements;
    const char *m_pParentArrayPropName;
};

struct RecvTable {
    RecvProp *m_pProps;
    int m_nProps;
    void *m_pDecoder;
    const char *m_pNetTableName;
    bool m_bInitialized;
    bool m_bInMainList;
};

#define ABI_FIELD(type, field, offset) \
    _Static_assert(offsetof(type, field) == offset, #type "." #field " offset")

_Static_assert(sizeof(void *) == 4 && sizeof(bool) == 1, "SDK scalar types");
_Static_assert(_Alignof(player_info_s) == 8, "MSVC x86 player_info_s alignment");
_Static_assert(sizeof(player_info_s) == 144, "player_info_s size");
ABI_FIELD(player_info_s, xuid, 0);  // cdll_int.h:69
ABI_FIELD(player_info_s, name, 8);  // cdll_int.h:71
ABI_FIELD(player_info_s, userID, 40);  // cdll_int.h:73
ABI_FIELD(player_info_s, guid, 44);  // cdll_int.h:75
ABI_FIELD(player_info_s, friendsID, 80);  // cdll_int.h:77
ABI_FIELD(player_info_s, friendsName, 84);  // cdll_int.h:79
ABI_FIELD(player_info_s, fakeplayer, 116);  // cdll_int.h:81
ABI_FIELD(player_info_s, ishltv, 117);  // cdll_int.h:83
ABI_FIELD(player_info_s, customFiles, 120);  // cdll_int.h:85
ABI_FIELD(player_info_s, filesDownloaded, 136);  // cdll_int.h:87

_Static_assert(sizeof(ClientClass) == 24, "ClientClass size");
ABI_FIELD(ClientClass, m_pCreateFn, 0);  // client_class.h:70
ABI_FIELD(ClientClass, m_pCreateEventFn, 4);  // client_class.h:71
ABI_FIELD(ClientClass, m_pNetworkName, 8);  // client_class.h:72
ABI_FIELD(ClientClass, m_pRecvTable, 12);  // client_class.h:73
ABI_FIELD(ClientClass, m_pNext, 16);  // client_class.h:74
ABI_FIELD(ClientClass, m_ClassID, 20);  // client_class.h:75

_Static_assert(sizeof(RecvProp) == 60, "RecvProp size");
ABI_FIELD(RecvProp, m_pVarName, 0);  // dt_recv.h:137
ABI_FIELD(RecvProp, m_RecvType, 4);  // dt_recv.h:138
ABI_FIELD(RecvProp, m_Flags, 8);  // dt_recv.h:139
ABI_FIELD(RecvProp, m_StringBufferSize, 12);  // dt_recv.h:140
ABI_FIELD(RecvProp, m_bInsideArray, 16);  // dt_recv.h:145
ABI_FIELD(RecvProp, m_pExtraData, 20);  // dt_recv.h:148
ABI_FIELD(RecvProp, m_pArrayProp, 24);  // dt_recv.h:151
ABI_FIELD(RecvProp, m_ArrayLengthProxy, 28);  // dt_recv.h:152
ABI_FIELD(RecvProp, m_ProxyFn, 32);  // dt_recv.h:154
ABI_FIELD(RecvProp, m_DataTableProxyFn, 36);  // dt_recv.h:155
ABI_FIELD(RecvProp, m_pDataTable, 40);  // dt_recv.h:157
ABI_FIELD(RecvProp, m_Offset, 44);  // dt_recv.h:158
ABI_FIELD(RecvProp, m_ElementStride, 48);  // dt_recv.h:160
ABI_FIELD(RecvProp, m_nElements, 52);  // dt_recv.h:161
ABI_FIELD(RecvProp, m_pParentArrayPropName, 56);  // dt_recv.h:165

_Static_assert(sizeof(RecvTable) == 20, "RecvTable size");
ABI_FIELD(RecvTable, m_pProps, 0);  // dt_recv.h:198
ABI_FIELD(RecvTable, m_nProps, 4);  // dt_recv.h:199
ABI_FIELD(RecvTable, m_pDecoder, 8);  // dt_recv.h:203
ABI_FIELD(RecvTable, m_pNetTableName, 12);  // dt_recv.h:205
ABI_FIELD(RecvTable, m_bInitialized, 16);  // dt_recv.h:210
ABI_FIELD(RecvTable, m_bInMainList, 17);  // dt_recv.h:211

#undef ABI_FIELD
#endif
