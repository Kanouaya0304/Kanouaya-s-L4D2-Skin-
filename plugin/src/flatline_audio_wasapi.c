#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <string.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <math.h>
#include <wchar.h>
#include "flatline_audio_wasapi.h"

typedef enum { SHOT, R99_SHOT, R99_TRIGGER_UP, R99_EMPTY_STOP, STOP_HINT, HARD_STOP, SET_PRESET, PLAY_EVO, R99_EVO, STOP_GUNFIRE, STOP_EVO, PLAY_INSPECT, STOP_INSPECT, PLAY_KNOCKDOWN, PLAY_FX, R99_FX, R99_INSPECT } Kind;
typedef struct { Kind kind; int value; uint32_t epoch; int64_t qpc; float soundtime; } Command;
enum { CAPACITY = 64 };
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "lock-free audio cursors");
static struct {
    _Atomic uint32_t head, tail, epoch;
    Command slots[CAPACITY];
    _Atomic float master_gain, evo_gain, inspect_gain;
    _Atomic int preset;
    _Atomic bool force_stop, force_stop_gunfire, force_stop_evo, force_stop_inspect;
    HANDLE stop_ev, thread;
    wchar_t path[1024], r99_path[1024];
    FlAudioPack r99_pack; /* Worker-owned; kept alive across endpoint changes. */
    _Atomic bool has_flatline, has_r99;
} audio = {.master_gain = 1.0f, .evo_gain = 1.0f, .inspect_gain = 1.0f};

static int64_t qpc_freq;
static struct {
    _Atomic bool pack_loaded, has_fx;
    _Atomic HRESULT init_hr;
    _Atomic float session_vol;
    _Atomic uint32_t buffer_frames, mix_rate, ready_epochs, reconnects;
    _Atomic uint32_t max_queue_depth, max_shots_per_cb, dropped_backlog_shots, timeout_resets;
    _Atomic uint32_t max_cb_ms, underruns;
    _Atomic uint32_t sched_late, max_wait_ms;
} diag = {.session_vol = -1, .init_hr = E_PENDING};

uint32_t flatline_audio_generation(void) { return atomic_load(&diag.ready_epochs); }

void flatline_audio_get_diag(FlAudioDiag *out)
{
    out->pack_loaded = atomic_load(&diag.pack_loaded);
    out->r99_pack_loaded = atomic_load(&audio.has_r99);
    out->init_hr = atomic_load(&diag.init_hr);
    out->buffer_frames = atomic_load(&diag.buffer_frames);
    out->mix_rate = atomic_load(&diag.mix_rate);
    out->session_vol = atomic_load(&diag.session_vol);
    out->ready_epochs = atomic_load(&diag.ready_epochs);
    out->reconnects = atomic_load(&diag.reconnects);
    out->max_queue_depth = atomic_load(&diag.max_queue_depth);
    out->max_shots_per_cb = atomic_load(&diag.max_shots_per_cb);
    out->dropped_backlog_shots = atomic_load(&diag.dropped_backlog_shots);
    out->timeout_resets = atomic_load(&diag.timeout_resets);
    out->max_cb_ms = atomic_load(&diag.max_cb_ms);
    out->sched_late = atomic_load(&diag.sched_late);
    out->max_wait_ms = atomic_load(&diag.max_wait_ms);
    out->underruns = atomic_load(&diag.underruns);
}

/* Each maximum has one writer. */
static void peak(_Atomic uint32_t *counter, uint32_t value)
{
    if (value > atomic_load_explicit(counter, memory_order_relaxed))
        atomic_store_explicit(counter, value, memory_order_relaxed);
}

/* Odd epochs are live. A producer racing a reconnect cannot replay an old shot. */
static bool push(Command c)
{
    uint32_t h = atomic_load_explicit(&audio.head, memory_order_relaxed);
    uint32_t depth = h - atomic_load_explicit(&audio.tail, memory_order_acquire);
    if (depth >= CAPACITY)
        return false;
    peak(&diag.max_queue_depth, depth + 1);
    audio.slots[h % CAPACITY] = c;
    atomic_store_explicit(&audio.head, h + 1, memory_order_release);
    return true;
}

static bool pop(Command *c)
{
    uint32_t t = atomic_load_explicit(&audio.tail, memory_order_relaxed);
    if (t == atomic_load_explicit(&audio.head, memory_order_acquire))
        return false;
    *c = audio.slots[t % CAPACITY];
    atomic_store_explicit(&audio.tail, t + 1, memory_order_release);
    return true;
}

static bool send_command(Kind kind, int value, float soundtime)
{
    uint32_t epoch = atomic_load(&audio.epoch);
    LARGE_INTEGER stamp;
    if (!(epoch & 1) || !QueryPerformanceCounter(&stamp)) return false;
    return push((Command){kind, value, epoch, stamp.QuadPart, soundtime}) && epoch == atomic_load(&audio.epoch);
}

static bool endpoint_ready(void) { return (atomic_load(&audio.epoch) & 1) != 0; }
bool flatline_audio_is_ready(void) { return endpoint_ready() && atomic_load(&audio.has_flatline); }
bool r99_audio_is_ready(void) { return endpoint_ready() && atomic_load(&audio.has_r99); }

unsigned r99_action_sample(const char *normalized)
{
    static const struct { unsigned id; const char *script, *tls_file, *legacy_file; } actions[] = {
        {FL_DEPLOY, "SMG_Silenced.Deploy",
         "weapons/smg_silenced/gunother/smg_silenced_deploy_1.wav",
         "weapons/smg_silenced/gunother/smg_silenced_deploy_1.wav"},
        {FL_OUT, "SMG_Silenced.ClipOut",
         "weapons/smg_silenced/gunother/smg_clip_out_1.wav",
         "weapons/smg/gunother/smg_clip_out_1.wav"},
        {FL_IN, "SMG_Silenced.ClipIn",
         "weapons/smg_silenced/gunother/smg_clip_in_1.wav",
         "weapons/smg/gunother/smg_clip_in_1.wav"},
        {FL_LOCK, "SMG_Silenced.ClipLocked",
         "weapons/smg_silenced/gunother/smg_clip_locked_1.wav",
         "weapons/smg/gunother/smg_clip_locked_1.wav"},
        {FL_BACK, "SMG_Silenced.SlideBack",
         "weapons/smg_silenced/gunother/smg_slideback_1.wav",
         "weapons/smg/gunother/smg_slideback_1.wav"},
        {FL_FORWARD, "SMG_Silenced.SlideForward",
         "weapons/smg_silenced/gunother/smg_slideforward_1.wav",
         "weapons/smg/gunother/smg_slideforward_1.wav"}
    };
    if (!normalized) return 0;
    if (!_strnicmp(normalized, "sound/", 6)) normalized += 6;
    if (_strnicmp(normalized, "weapons/smg", 11) &&
        _strnicmp(normalized, "SMG_Silenced.", 13)) return 0;
    for (unsigned i = 0; i < sizeof(actions)/sizeof(actions[0]); ++i)
        if (!_stricmp(normalized, actions[i].script) ||
            !_stricmp(normalized, actions[i].tls_file) ||
            !_stricmp(normalized, actions[i].legacy_file))
            return actions[i].id;
    return 0;
}

bool r99_gun_sample(const char *normalized)
{
    if (!normalized) return false;
    if (!_strnicmp(normalized, "sound/", 6)) normalized += 6;
    return !_stricmp(normalized, "SMG_Silenced.Fire") ||
           !_stricmp(normalized, "SMG_Silenced.FireIncendiary") ||
           !_stricmp(normalized, "weapons/smg_silenced/gunfire/smg_fire_1.wav") ||
           !_stricmp(normalized, "weapons/smg_silenced/gunfire/smg_fire_1_incendiary.wav");
}

bool r99_audio_trigger_shot_at(int rem, bool low_ammo_enabled, float soundtime)
{
    int encoded = low_ammo_enabled ? (rem >= 0 ? rem : -1) : -2;
    return r99_audio_is_ready() && send_command(R99_SHOT, encoded, soundtime);
}

void r99_audio_trigger_up(void)
{
    if (r99_audio_is_ready()) send_command(R99_TRIGGER_UP, 0, 0.0f);
}

void r99_audio_empty_stop(bool low_ammo_enabled)
{
    if (r99_audio_is_ready()) send_command(R99_EMPTY_STOP, low_ammo_enabled ? 1 : 0, 0.0f);
}

bool r99_audio_fx(unsigned id, float gain)
{
    return ((id >= FL_DEPLOY && id <= FL_LOCK) || id == FL_BACK || id == FL_FORWARD ||
            id == FL_OPTIC1 || id == FL_DROP) && isfinite(gain) && gain > 0 &&
           r99_audio_is_ready() && send_command(R99_FX, (int)id, gain);
}

bool r99_audio_trigger_inspect(float gain)
{
    return isfinite(gain) && gain > 0 && r99_audio_is_ready() && send_command(R99_INSPECT, 0, gain);
}

static bool valid_r99_layers(unsigned atk, unsigned tail, float gain)
{
    return atk < FL_R99_EVO_ATK_COUNT && tail < FL_R99_EVO_TAIL_COUNT && isfinite(gain) && gain > 0;
}

bool r99_audio_trigger_evo_layers(unsigned atk_index, unsigned tail_index, float gain)
{
    return r99_audio_is_ready() && valid_r99_layers(atk_index, tail_index, gain) &&
           send_command(R99_EVO, (int)((atk_index << 8) | tail_index), gain);
}

bool r99_audio_trigger_evo(unsigned evo_index, float gain)
{
    /* Legacy pair 6 used Phase 3 Atk 01 and Tail 03. */
    return r99_audio_trigger_evo_layers(evo_index == 6 ? 4 : evo_index, evo_index, gain);
}

bool flatline_audio_trigger_shot_at(int rem, float soundtime) { return flatline_audio_is_ready() && send_command(SHOT, rem, soundtime); }
bool flatline_audio_trigger_shot(int rem) { return flatline_audio_trigger_shot_at(rem, 0.0f); }
void flatline_audio_notify_stop_hint(void) { send_command(STOP_HINT, 0, 0.0f); }
bool flatline_audio_trigger_evo(unsigned evo_index, float gain)
{
    return flatline_audio_is_ready() && evo_index < FL_CLIP_EVO_COUNT && isfinite(gain) && gain > 0 &&
           send_command(PLAY_EVO, (int)evo_index, gain);
}
bool flatline_audio_fx(unsigned id, float gain)
{
    return id >= FL_DEPLOY && id < FL_FLATLINE_CLIP_COUNT && atomic_load(&diag.has_fx) &&
        isfinite(gain) && gain > 0 && send_command(PLAY_FX, (int)id, gain);
}
bool flatline_audio_trigger_inspect(float gain)
{
    return flatline_audio_is_ready() && isfinite(gain) && gain > 0 && send_command(PLAY_INSPECT, 0, gain);
}
bool flatline_audio_trigger_knockdown(float gain)
{
    return flatline_audio_is_ready() && isfinite(gain) && gain > 0 && send_command(PLAY_KNOCKDOWN, 0, gain);
}
void flatline_audio_stop_inspect(void)
{
    if (!send_command(STOP_INSPECT, 0, 0) && endpoint_ready())
        atomic_store(&audio.force_stop_inspect, true);
}
void flatline_audio_set_inspect_gain(float g)
{
    atomic_store(&audio.inspect_gain, isfinite(g) && g > 0 ? g : 0);
}
void flatline_audio_stop_gunfire(void)
{
    if (!send_command(STOP_GUNFIRE, 0, 0) && endpoint_ready())
        atomic_store(&audio.force_stop_gunfire, true);
}
void flatline_audio_stop_evo(void)
{
    if (!send_command(STOP_EVO, 0, 0) && endpoint_ready())
        atomic_store(&audio.force_stop_evo, true);
}
void flatline_audio_set_evo_gain(float g)
{
    atomic_store(&audio.evo_gain, isfinite(g) && g > 0 ? g : 0);
}
void flatline_audio_hard_stop(void)
{
    if (!send_command(HARD_STOP, 0, 0.0f) && endpoint_ready())
        atomic_store(&audio.force_stop, true);
}
void flatline_audio_set_preset(FlAudioPreset p)
{
    if ((unsigned)p >= FL_PRESET_COUNT) return;
    atomic_store(&audio.preset, p);
    send_command(SET_PRESET, p, 0.0f);
}
void flatline_audio_set_master_gain(float g)
{
    atomic_store(&audio.master_gain, isfinite(g) && g > 0 ? g : 0);
}

static void *load_pack(const wchar_t *path, FlAudioPack *pack, bool r99)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    DWORD got;
    void *data = NULL;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 128 * 1024 * 1024)
        data = malloc(size.LowPart);
    if (data && (!ReadFile(file, data, size.LowPart, &got, NULL) || got != size.LowPart ||
                 !(r99 ? r99_pack_parse : fl_pack_parse)(data, got, pack))) {
        free(data);
        data = NULL;
    }
    CloseHandle(file);
    return data;
}

#ifdef FL_AUDIO_TEST
bool r99_test_load(const wchar_t *path)
{
    static void *data;
    free(data);
    audio.r99_pack = (FlAudioPack){0};
    data = path ? load_pack(path, &audio.r99_pack, true) : NULL;
    audio.has_r99 = data != NULL;
    return audio.has_r99;
}
void fl_test_live(bool live) { audio.has_flatline = live; audio.epoch = live ? 1 : 0; }
float fl_test_gain(void) { return atomic_load(&audio.master_gain); }
bool fl_test_load(const wchar_t *path)
{
    FlAudioPack p;
    void *data = load_pack(path, &p, false);
    if (!data) return false;
    diag.has_fx = p.clips[FL_DEPLOY].frames != 0;
    free(data);
    return true;
}
void fl_test_reset(uint32_t cursor) { audio.head = cursor; audio.tail = cursor; }
bool fl_test_push(int value) { return push((Command){SHOT, value, 0, 0, 0.0f}); }
bool fl_test_pop(int *value)
{
    Command c;
    if (!pop(&c)) return false;
    *value = c.value;
    return c.kind == SHOT;
}
#endif

/* COM ABI: only the slots through the last used method are needed. */
typedef struct {
    void *unknown[2];
    ULONG (WINAPI *release)(void *);
} Base;
#pragma pack(push, 1)
typedef struct {
    WORD tag, channels;
    DWORD rate, bytes_per_sec;
    WORD align, bits, extra, valid;
    DWORD mask;
    GUID format;
} Format;
#pragma pack(pop)
_Static_assert(sizeof(Format) == 40, "WAVEFORMATEXTENSIBLE ABI");
typedef struct {
    Base base;
    HRESULT (WINAPI *initialize)(void *, int, DWORD, LONGLONG, LONGLONG, const Format *, const GUID *);
    HRESULT (WINAPI *size)(void *, UINT *);
    void *latency;
    HRESULT (WINAPI *padding)(void *, UINT *);
    void *supported;
    HRESULT (WINAPI *mix_format)(void *, Format **);
    void *period;
    HRESULT (WINAPI *start)(void *);
    HRESULT (WINAPI *stop)(void *);
    void *reset;
    HRESULT (WINAPI *event)(void *, HANDLE);
    HRESULT (WINAPI *service)(void *, const GUID *, void **);
} AudioClient;
typedef struct {
    Base base;
    HRESULT (WINAPI *buffer)(void *, UINT, BYTE **);
    HRESULT (WINAPI *commit)(void *, UINT, DWORD);
} RenderClient;
#define VT(type, obj) (*(const type *const *)(obj))
static void release(void *obj) { if (obj) VT(Base, obj)->release(obj); }
typedef HRESULT (WINAPI *CreateInstance)(const GUID *, void *, DWORD, const GUID *, void **);
static const GUID cls_enum = {0xbcde0395,0xe52f,0x467c,{0x8e,0x3d,0xc4,0x57,0x92,0x91,0x69,0x2e}};
static const GUID iid_enum = {0xa95664d2,0x9614,0x4f35,{0xa7,0x46,0xde,0x8d,0xb6,0x36,0x17,0xe6}};
static const GUID iid_audio = {0x1cb9ad4c,0xdbfa,0x4c32,{0xb1,0x78,0xc2,0xf5,0x68,0xa7,0x03,0xb2}};
static const GUID iid_render = {0xf294acfc,0x3146,0x4483,{0xa7,0xbf,0xad,0xdc,0xa7,0xc2,0x60,0xe2}};
static const Format wfx = {0xfffe,2,FL_RATE,8*FL_RATE,8,32,22,32,3,
    {3,0,0x10,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}}};

typedef void (WINAPI *TaskFree)(void *);
typedef struct {
    Base base;
    void *set_volume;
    HRESULT (WINAPI *get_volume)(void *, float *);
} SessionVolume;
static const GUID iid_volume = {0x87ce5498,0x68d6,0x44e5,{0x92,0x15,0x6d,0xa4,0x7e,0xf8,0x83,0xd8}};

enum { MAX_PENDING = 8 };
typedef struct { Kind kind; int value; uint64_t target; } Pending;
typedef struct {
    int64_t last_qpc;
    uint64_t frames, next_shot;
    bool st_valid;
    double st_origin, st_last;
    uint64_t st_frame_origin;
    Pending pending[MAX_PENDING];
    unsigned pending_count;
    float evo_gain, inspect_gain;
} Timeline;

static void cancel_pending(Timeline *clock)
{
    clock->pending_count = 0;
    clock->st_valid = false;
}

static void enqueue(Timeline *clock, Pending e)
{
    unsigned i = clock->pending_count++;
    while (i && clock->pending[i-1].target > e.target) {
        clock->pending[i] = clock->pending[i-1];
        --i;
    }
    clock->pending[i] = e;
}

typedef struct {
    float *samples;
    float gun, evo, inspect, gun_step, evo_step, inspect_step;
} Output;

static void render_to(FlGunfireMixer *m, Output *out, unsigned *cursor, unsigned pos)
{
    float gun[512], evo[512], insp[512];
    while (*cursor < pos) {
        unsigned chunk = pos - *cursor;
        if (chunk > 256) chunk = 256;
        fl_mixer_render_buses(m, gun, evo, insp, chunk);
        for (unsigned i = 0; i < 2*chunk; i += 2) {
            out->gun += out->gun_step;
            out->evo += out->evo_step;
            out->inspect += out->inspect_step;
            float l = gun[i], r = gun[i+1], scale = out->gun;
            /* Preserve v0.26 multiplication order on gun-only frames. */
            if ((out->evo && (evo[i] || evo[i+1])) || (out->inspect && (insp[i] || insp[i+1]))) {
                l = l*scale + evo[i]*out->evo + insp[i]*out->inspect;
                r = r*scale + evo[i+1]*out->evo + insp[i+1]*out->inspect;
                scale = 1.f;
            }
            float level = scale * fmaxf(fabsf(l), fabsf(r));
            if (level > .92f) {
                float excess = level - .92f;
                scale *= (.92f + .079f * excess / (.079f + excess)) / level;
            }
            *out->samples++ = l*scale;
            *out->samples++ = r*scale;
        }
        *cursor += chunk;
    }
}

static void dispatch_before(Timeline *clock, FlGunfireMixer *m, Output *out,
                            unsigned *cursor, uint64_t limit)
{
    unsigned i = 0;
    while (i < clock->pending_count && clock->pending[i].target < limit) {
        Pending e = clock->pending[i++];
        unsigned pos = e.target > clock->frames ? (unsigned)(e.target - clock->frames) : 0;
        render_to(m, out, cursor, pos);
        if (e.kind == SHOT) fl_mixer_trigger_shot_ammo(m, e.value);
        else if (e.kind == R99_SHOT) {
            bool low_ammo = e.value != -2;
            int rem = e.value >= 0 ? e.value : -1;
            fl_mixer_trigger_r99_shot_ammo(m, &audio.r99_pack, rem, low_ammo);
        } else if (e.kind == R99_TRIGGER_UP) {
            fl_mixer_r99_trigger_up(m);
        } else if (e.kind == R99_EMPTY_STOP) {
            fl_mixer_r99_empty_stop(m, &audio.r99_pack, e.value != 0);
        } else {
            fl_mixer_notify_stop_hint(m);
            fl_mixer_r99_stop_hint(m);
        }
    }
    if (i) {
        clock->pending_count -= i;
        for (unsigned j = 0; j < clock->pending_count; ++j)
            clock->pending[j] = clock->pending[j+i];
    }
}

static uint64_t shot_target(Timeline *clock, float soundtime, uint64_t now)
{
    const unsigned cushion = FL_RATE * 28 / 1000, max_wait = FL_RATE * 85 / 1000;
    if (!isfinite(soundtime) || soundtime <= 0.0f) {
        clock->st_valid = false;
        return now;
    }
    double since_last = (double)soundtime - clock->st_last;
    double from_origin = (double)soundtime - clock->st_origin;
    uint64_t target;
    if (!clock->st_valid || since_last < 0 || since_last > 0.50 ||
        from_origin < 0 || from_origin > 15.0) {
        clock->st_valid = true;
        clock->st_origin = soundtime;
        target = clock->st_frame_origin = now + cushion;
    } else {
        /* Nonnegative and bounded to 15 s: llround without another CRT import. */
        target = clock->st_frame_origin + (uint64_t)(from_origin * (double)FL_RATE + 0.5);
        if (target < now) {
            atomic_fetch_add(&diag.sched_late, 1);
            clock->st_frame_origin += now - target;
            target = now;
        } else if (target > now + max_wait) {
            clock->st_origin = soundtime;
            target = clock->st_frame_origin = now + max_wait;
        }
    }
    clock->st_last = soundtime;
    peak(&diag.max_wait_ms, (uint32_t)((target - now) * 1000 / FL_RATE));
    return target;
}

static void mix(FlGunfireMixer *m, uint32_t epoch, float *samples, UINT n, float *gain,
                Timeline *clock, int64_t end)
{
    Command c;
    if (!n) return;
    float gun_target = atomic_load(&audio.master_gain);
    float evo_target = atomic_load(&audio.evo_gain);
    float inspect_target = atomic_load(&audio.inspect_gain);
    Output block = {samples, *gain, clock->evo_gain, clock->inspect_gain,
                    (gun_target - *gain)/n, (evo_target - clock->evo_gain)/n,
                    (inspect_target - clock->inspect_gain)/n};
    Output *out = &block;
    unsigned cursor = 0, shots = 0;
    uint32_t prior = m->timeout_resets;
    /* Anchor the block's exclusive end to QPC. Never consume more than one
       ring snapshot, even when the producer keeps publishing commands. */
    uint32_t count = atomic_load(&audio.head) - atomic_load(&audio.tail);
    for (unsigned i = 0; i < count && pop(&c); ++i) {
        if (c.epoch != epoch) continue;
        int64_t age = end > c.qpc ? end - c.qpc : 0;
        bool stale = age * 4 > qpc_freq;
        int64_t back = stale ? n : (age * FL_RATE + qpc_freq / 2) / qpc_freq;
        unsigned at = back >= n ? 0 : back ? n - (unsigned)back : n - 1;
        if (at < cursor) at = cursor;
        uint64_t now = clock->frames + at;
        dispatch_before(clock, m, out, &cursor, now + 1);
        if (c.kind == R99_FX || c.kind == R99_INSPECT) {
            render_to(m, out, &cursor, at);
            if (c.kind == R99_FX) fl_mixer_fx_from(m, &audio.r99_pack, (unsigned)c.value, c.soundtime);
            else fl_mixer_inspect_from(m, &audio.r99_pack, c.soundtime);
        } else if (c.kind == PLAY_FX) {
            render_to(m, out, &cursor, at);
            fl_mixer_fx(m, (unsigned)c.value, c.soundtime);
        } else if (c.kind == PLAY_INSPECT || c.kind == STOP_INSPECT) {
            render_to(m, out, &cursor, at);
            if (c.kind == PLAY_INSPECT) fl_mixer_trigger_inspect(m, c.soundtime);
            else fl_mixer_stop_inspect(m);
        } else if (c.kind == PLAY_KNOCKDOWN) {
            render_to(m, out, &cursor, at);
            fl_mixer_trigger_knockdown(m, c.soundtime);
        } else if (c.kind == PLAY_EVO || c.kind == R99_EVO || c.kind == STOP_EVO) {
            render_to(m, out, &cursor, at);
            if (c.kind == PLAY_EVO) fl_mixer_trigger_evo(m, (unsigned)c.value, c.soundtime);
            else if (c.kind == R99_EVO)
                fl_mixer_trigger_r99_evo_from(m, &audio.r99_pack, (unsigned)c.value >> 8, c.value & 255, c.soundtime);
            else fl_mixer_stop_evo(m);
        } else if (c.kind == HARD_STOP || c.kind == SET_PRESET || c.kind == STOP_GUNFIRE) {
            render_to(m, out, &cursor, at);
            cancel_pending(clock);
            if (c.kind == HARD_STOP) fl_mixer_hard_stop(m);
            else if (c.kind == STOP_GUNFIRE) { fl_mixer_stop_actions(m); fl_mixer_stop_gunfire(m); }
            else fl_mixer_set_preset(m, (FlAudioPreset)c.value);
        } else if (c.kind == R99_SHOT) {
            /* R-99 continuous loop engine dispatches immediately at `at` (zero 28..85ms cushion lag). */
            if (m->inspect_active) {
                render_to(m, out, &cursor, at);
                fl_mixer_interrupt_inspect_on_shot(m);
            }
            bool close = clock->last_qpc && (c.qpc - clock->last_qpc) * 1000 < qpc_freq * 30;
            if (stale || close) {
                atomic_fetch_add(&diag.dropped_backlog_shots, 1);
                /* Never lose the final empty-mag clink when shots bunch within 30ms. */
                if (!stale && c.value == 0) {
                    render_to(m, out, &cursor, at);
                    fl_mixer_r99_empty_stop(m, &audio.r99_pack, true);
                }
                continue;
            }
            clock->last_qpc = c.qpc;
            ++shots;
            render_to(m, out, &cursor, at);
            bool low_ammo = c.value != -2;
            int rem = c.value >= 0 ? c.value : -1;
            fl_mixer_trigger_r99_shot_ammo(m, &audio.r99_pack, rem, low_ammo);
        } else if (c.kind == R99_TRIGGER_UP || c.kind == R99_EMPTY_STOP) {
            /* Immediate FIFO release; clear dedup/timeline anchors so rapid re-fire is instant. */
            clock->last_qpc = 0;
            clock->st_valid = false;
            render_to(m, out, &cursor, at);
            if (c.kind == R99_TRIGGER_UP) fl_mixer_r99_trigger_up(m);
            else fl_mixer_r99_empty_stop(m, &audio.r99_pack, c.value != 0);
        } else if (c.kind == STOP_HINT) {
            if (!clock->pending_count) {
                render_to(m, out, &cursor, at);
                fl_mixer_notify_stop_hint(m);
                fl_mixer_r99_stop_hint(m);
            } else {
                Pending tail = clock->pending[clock->pending_count - 1];
                /* A repeated hint at the same frame is idempotent. With an
                   85 ms horizon and 30 ms spacing, eight shots cannot fit. */
                if (tail.kind == SHOT || tail.kind == R99_SHOT) {
                    if (clock->pending_count == MAX_PENDING) {
                        render_to(m, out, &cursor, at);
                        fl_mixer_notify_stop_hint(m);
                        fl_mixer_r99_stop_hint(m);
                    } else enqueue(clock, (Pending){STOP_HINT, 0, tail.target});
                }
            }
        } else {
            /* The producer already cleared inspect_playing. Do not wait for
               soundtime or lose the interruption to debounce/cancellation. */
            if (m->inspect_active) {
                render_to(m, out, &cursor, at);
                fl_mixer_interrupt_inspect_on_shot(m);
            }
            bool close = clock->last_qpc && (c.qpc - clock->last_qpc) * 1000 < qpc_freq * 30;
            if (stale || close) {
                atomic_fetch_add(&diag.dropped_backlog_shots, 1);
                continue;
            }
            uint64_t target = shot_target(clock, c.soundtime, now);
            if (target < clock->next_shot) {
                atomic_fetch_add(&diag.dropped_backlog_shots, 1);
                continue;
            }
            clock->last_qpc = c.qpc;
            clock->next_shot = target + FL_RATE * 30 / 1000;
            ++shots;
            if (clock->pending_count >= MAX_PENDING) {
                atomic_fetch_add(&diag.dropped_backlog_shots, 1);
                continue;
            }
            enqueue(clock, (Pending){c.kind, c.value, target});
        }
    }
    dispatch_before(clock, m, out, &cursor, clock->frames + n);
    if (atomic_exchange(&audio.force_stop_gunfire, false)) {
        cancel_pending(clock);
        { fl_mixer_stop_actions(m); fl_mixer_stop_gunfire(m); }
    }
    if (atomic_exchange(&audio.force_stop_evo, false)) fl_mixer_stop_evo(m);
    if (atomic_exchange(&audio.force_stop_inspect, false)) fl_mixer_stop_inspect(m);
    if (atomic_exchange(&audio.force_stop, false)) {
        cancel_pending(clock);
        fl_mixer_hard_stop(m);
    }
    int p = atomic_load(&audio.preset);
    if ((int)m->preset != p && !clock->pending_count &&
        atomic_load(&audio.head) == atomic_load(&audio.tail)) {
        clock->st_valid = false;
        fl_mixer_set_preset(m, (FlAudioPreset)p);
    }
    render_to(m, out, &cursor, n);
    clock->frames += n;
    peak(&diag.max_shots_per_cb, shots);
    if (prior != m->timeout_resets)
        atomic_fetch_add(&diag.timeout_resets, m->timeout_resets - prior);
    *gain = gun_target;
    clock->evo_gain = evo_target;
    clock->inspect_gain = inspect_target;
}

static inline void record_callback(bool was_active, UINT padding, int64_t prev_cb_qpc, int64_t end)
{
    if (!was_active) return;
    if (padding == 0) atomic_fetch_add(&diag.underruns, 1);
    if (prev_cb_qpc && end > prev_cb_qpc) {
        uint32_t gap_ms = (uint32_t)(((end - prev_cb_qpc) * 1000) / qpc_freq);
        peak(&diag.max_cb_ms, gap_ms);
    }
}

#ifdef FL_AUDIO_TEST
void fl_test_callback(bool active, unsigned padding, int64_t prev, int64_t end)
{
    record_callback(active, padding, prev, end);
}
static Timeline test_clock;
static float test_gain;
void fl_test_timeline(void)
{
    test_clock = (Timeline){.evo_gain=1, .inspect_gain=1};
    audio.inspect_gain = 1;
    audio.evo_gain = 1;
    test_gain = 1;
    qpc_freq = FL_RATE;
    audio.preset = FL_PRESET_REAL_LIVELY;
    audio.master_gain = 1;
    fl_test_reset(0);
    fl_test_live(true);
}
bool fl_test_shot_timed_at(int64_t qpc, float st) { return push((Command){SHOT,-1,1,qpc,st}); }
bool r99_test_shot_timed_at(int64_t qpc, int rem, bool low_ammo, float st) {
    int enc = low_ammo ? (rem >= 0 ? rem : -1) : -2;
    return push((Command){R99_SHOT, enc, 1, qpc, st});
}
bool r99_test_trigger_up_at(int64_t qpc) { return push((Command){R99_TRIGGER_UP, 0, 1, qpc, 0.0f}); }
bool r99_test_empty_stop_at(int64_t qpc, bool low_ammo) { return push((Command){R99_EMPTY_STOP, low_ammo ? 1 : 0, 1, qpc, 0.0f}); }
bool fl_test_shot_at(int64_t qpc) { return fl_test_shot_timed_at(qpc, 0.0f); }
bool fl_test_hard_stop_at(int64_t qpc) { return push((Command){HARD_STOP,0,1,qpc,0.0f}); }
bool fl_test_evo_at(int64_t qpc, unsigned index, float gain)
{
    return push((Command){PLAY_EVO,(int)index,1,qpc,gain});
}
bool r99_test_evo_layers_at(int64_t qpc, unsigned atk_index, unsigned tail_index, float gain)
{
    return valid_r99_layers(atk_index, tail_index, gain) &&
           push((Command){R99_EVO,(int)((atk_index << 8) | tail_index),1,qpc,gain});
}
bool fl_test_stop_evo_at(int64_t qpc) { return push((Command){STOP_EVO,0,1,qpc,0}); }
bool fl_test_stop_gunfire_at(int64_t qpc) { return push((Command){STOP_GUNFIRE,0,1,qpc,0}); }
bool fl_test_inspect_at(int64_t qpc, float gain) { return push((Command){PLAY_INSPECT,0,1,qpc,gain}); }
bool fl_test_stop_inspect_at(int64_t qpc) { return push((Command){STOP_INSPECT,0,1,qpc,0}); }
bool fl_test_knockdown_at(int64_t qpc, float gain) { return push((Command){PLAY_KNOCKDOWN,0,1,qpc,gain}); }
float fl_test_inspect_gain(void) { return atomic_load(&audio.inspect_gain); }
float fl_test_evo_gain(void) { return atomic_load(&audio.evo_gain); }
bool fl_test_hint_at(int64_t qpc) { return push((Command){STOP_HINT,0,1,qpc,0.0f}); }
void fl_test_mix(FlGunfireMixer *m, float *out, unsigned n, int64_t end)
{
    mix(m, 1, out, n, &test_gain, &test_clock, end);
}
#endif

/* One worker owns all WASAPI interfaces. MMDevice callbacks only publish a
   revision: no device calls, locks, handles or mixer state on a COM thread. */
static _Atomic uint32_t output_revision;
static _Atomic ULONG notification_refs = 1; /* static owner */
static ULONG WINAPI notify_add(IMMNotificationClient *self)
{
    (void)self;
    return atomic_fetch_add(&notification_refs, 1) + 1;
}
static ULONG WINAPI notify_release(IMMNotificationClient *self)
{
    (void)self;
    return atomic_fetch_sub(&notification_refs, 1) - 1;
}
static HRESULT WINAPI notify_query(IMMNotificationClient *self, REFIID iid, void **out)
{
    static const GUID unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const GUID notify = {0x7991eec9,0x7e89,0x4d85,{0x83,0x90,0x6c,0x70,0x3c,0xec,0x60,0xc0}};
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(iid, &unknown) && !IsEqualGUID(iid, &notify)) return E_NOINTERFACE;
    notify_add(self);
    *out = self;
    return S_OK;
}
static HRESULT WINAPI notify_state(IMMNotificationClient *self, LPCWSTR id, DWORD state)
{
    (void)self; (void)id; (void)state; return S_OK;
}
static HRESULT WINAPI notify_device(IMMNotificationClient *self, LPCWSTR id)
{
    (void)self; (void)id; return S_OK;
}
static HRESULT WINAPI notify_default(IMMNotificationClient *self, EDataFlow flow, ERole role, LPCWSTR id)
{
    (void)self; (void)id;
    if (flow == eRender && role == eConsole)
        atomic_fetch_add(&output_revision, 1);
    return S_OK;
}
static HRESULT WINAPI notify_property(IMMNotificationClient *self, LPCWSTR id, const PROPERTYKEY key)
{
    (void)self; (void)id; (void)key; return S_OK;
}
static IMMNotificationClientVtbl notification_vtbl = {
    notify_query, notify_add, notify_release, notify_state, notify_device, notify_device,
    notify_default, notify_property
};
static IMMNotificationClient notification = {&notification_vtbl};

static HRESULT default_render(IMMDeviceEnumerator *enumerator, IMMDevice **device)
{
    return enumerator->lpVtbl->GetDefaultAudioEndpoint(enumerator, eRender, eConsole, device);
}

static HRESULT output_changed(IMMDeviceEnumerator *enumerator, TaskFree task_free, LPCWSTR bound)
{
    IMMDevice *current = NULL;
    HRESULT result = default_render(enumerator, &current);
    if (FAILED(result)) return result;
    LPWSTR id = NULL;
    result = current->lpVtbl->GetId(current, &id);
    if (SUCCEEDED(result)) result = wcscmp(bound, id) ? S_OK : S_FALSE;
    if (id) task_free(id);
    current->lpVtbl->Release(current);
    return result;
}

/* True requests immediate rebinding, not the normal failure backoff. */
static bool stream(CreateInstance create, TaskFree task_free, const FlAudioPack *pack)
{
    void *object = NULL, *client = NULL, *render = NULL;
    IMMDeviceEnumerator *enumerator = NULL;
    IMMDevice *device = NULL;
    LPWSTR bound = NULL;
    bool subscribed = false, reroute = false;
    HANDLE events[] = {audio.stop_ev, CreateEventW(NULL, FALSE, FALSE, NULL)};
    UINT frames;
    FlGunfireMixer mixer;
    Timeline clock = {0};
    float gain = 0;
    const DWORD flags = 0x40000u | 0x80000000u | 0x08000000u;
    HRESULT hr = events[1] ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    diag.buffer_frames = diag.mix_rate = 0;
    diag.session_vol = -1;
    if (!events[1]) goto done;
#define REQUIRE_OK(call) do { hr = (call); if (FAILED(hr)) goto done; } while (0)
    REQUIRE_OK(create(&cls_enum, NULL, 1, &iid_enum, &object));
    enumerator = object;
    subscribed = SUCCEEDED(enumerator->lpVtbl->RegisterEndpointNotificationCallback(enumerator, &notification));
    uint32_t seen = atomic_load(&output_revision);
    REQUIRE_OK(default_render(enumerator, &device));
    REQUIRE_OK(device->lpVtbl->GetId(device, &bound));
    REQUIRE_OK(device->lpVtbl->Activate(device, &iid_audio, 23, NULL, &client));
    const AudioClient *api = VT(AudioClient, client);
    Format *format = NULL;
    if (SUCCEEDED(api->mix_format(client, &format)) && format) {
        diag.mix_rate = format->rate;
        task_free(format);
    }
    REQUIRE_OK(api->initialize(client, 0, flags, 200000, 0, &wfx, NULL));
    REQUIRE_OK(api->event(client, events[1]));
    REQUIRE_OK(api->size(client, &frames));
    if (!frames) { hr = E_UNEXPECTED; goto done; }
    diag.buffer_frames = frames;
    REQUIRE_OK(api->service(client, &iid_render, &render));
    BYTE *bytes;
    REQUIRE_OK(VT(RenderClient, render)->buffer(render, frames, &bytes));
    REQUIRE_OK(VT(RenderClient, render)->commit(render, frames, 2));
    REQUIRE_OK(api->start(client));
#undef REQUIRE_OK
    void *session = NULL;
    if (SUCCEEDED(api->service(client, &iid_volume, &session)) && session) {
        float vol;
        if (SUCCEEDED(VT(SessionVolume, session)->get_volume(session, &vol)))
            diag.session_vol = vol;
        release(session);
    }
    diag.init_hr = S_OK;
    atomic_fetch_add(&diag.ready_epochs, 1);
    fl_mixer_init(&mixer, pack, (FlAudioPreset)atomic_load(&audio.preset), GetTickCount());
    int64_t prev_cb_qpc = 0;
    ULONGLONG next_check = GetTickCount64() + 1000;
    uint32_t epoch = atomic_fetch_add(&audio.epoch, 1) + 1;
    for (;;) {
        DWORD wait = WaitForMultipleObjects(2, events, FALSE, 50);
        if (wait != WAIT_OBJECT_0 + 1 && wait != WAIT_TIMEOUT) break;
        const uint32_t revision = atomic_load(&output_revision);
        // Poll at most once a second only if the notification service was unavailable.
        if (revision != seen || (!subscribed && GetTickCount64() >= next_check)) {
            seen = revision;
            hr = output_changed(enumerator, task_free, bound);
            if (hr != S_FALSE) {
                reroute = hr == S_OK;
                break;
            }
            next_check = GetTickCount64() + 1000;
        }
        UINT padding;
        if (FAILED(VT(AudioClient, client)->padding(client, &padding)) || padding > frames) break;
        if (padding == frames) {
            if (wait == WAIT_TIMEOUT) break;
            continue;
        }
        UINT n = frames - padding;
        if (FAILED(VT(RenderClient, render)->buffer(render, n, &bytes))) break;
        LARGE_INTEGER end;
        QueryPerformanceCounter(&end);
        bool was_active = mixer.active || mixer.r99_empty_active || mixer.evo_active || mixer.inspect_active || mixer.knockdown_active || mixer.fx_active;
        record_callback(was_active, padding, prev_cb_qpc, end.QuadPart);
        mix(&mixer, epoch, (float *)bytes, n, &gain, &clock, end.QuadPart);
        prev_cb_qpc = (mixer.active || mixer.r99_empty_active || mixer.evo_active || mixer.inspect_active || mixer.knockdown_active || mixer.fx_active) ? end.QuadPart : 0;
        if (FAILED(VT(RenderClient, render)->commit(render, n, 0))) break;
    }
    atomic_fetch_add(&audio.epoch, 1);
    VT(AudioClient, client)->stop(client);
done:
    if (FAILED(hr)) diag.init_hr = hr;
    release(render);
    release(client);
    if (subscribed)
        enumerator->lpVtbl->UnregisterEndpointNotificationCallback(enumerator, &notification);
    if (bound) task_free(bound);
    if (device) device->lpVtbl->Release(device);
    if (enumerator) enumerator->lpVtbl->Release(enumerator);
    if (events[1]) CloseHandle(events[1]);
    return reroute;
}

static DWORD WINAPI worker(void *module)
{
    FlAudioPack pack = {0};
    void *data = load_pack(audio.path, &pack, false);
    void *r99 = load_pack(audio.r99_path, &audio.r99_pack, true);
    audio.has_flatline = data != NULL;
    audio.has_r99 = r99 != NULL;
    diag.has_fx = data && pack.clips[FL_DEPLOY].frames;
    diag.pack_loaded = data || r99;
    if (!diag.pack_loaded) diag.init_hr = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    HMODULE ole = diag.pack_loaded ? LoadLibraryW(L"ole32.dll") : NULL;
    if (diag.pack_loaded && !ole) diag.init_hr = HRESULT_FROM_WIN32(GetLastError());
    if (ole) {
        typedef HRESULT (WINAPI *Init)(void *, DWORD);
        typedef void (WINAPI *Uninit)(void);
        Init init = (Init)(void *)GetProcAddress(ole, "CoInitializeEx");
        Uninit uninit = (Uninit)(void *)GetProcAddress(ole, "CoUninitialize");
        CreateInstance create = (CreateInstance)(void *)GetProcAddress(ole, "CoCreateInstance");
        TaskFree task_free = (TaskFree)(void *)GetProcAddress(ole, "CoTaskMemFree");
        HRESULT hr = init && uninit && create && task_free ? init(NULL, 0) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        if (FAILED(hr)) diag.init_hr = hr;
        else {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            /* All stream failures, including DEVICE_INVALIDATED and SERVICE_NOT_RUNNING,
               drop readiness before release and re-enumerate the default endpoint. */
            while (WaitForSingleObject(audio.stop_ev, 0) == WAIT_TIMEOUT) {
                const bool reroute = stream(create, task_free, &pack);
                if (WaitForSingleObject(audio.stop_ev, reroute ? 0 : 250) != WAIT_TIMEOUT) break;
                atomic_fetch_add(&diag.reconnects, 1);
            }
            uninit();
        }
        FreeLibrary(ole);
    }
    audio.has_flatline = audio.has_r99 = false;
    audio.r99_pack = (FlAudioPack){0};
    free(r99);
    free(data);
    FreeLibraryAndExitThread(module, 0);
}

bool flatline_audio_start(FlAudioPreset preset, FlLog log_fn)
{
    if (audio.thread) return true;
    LARGE_INTEGER freq;
    diag.init_hr = E_FAIL;
    diag.has_fx = false;
    diag.pack_loaded = false;
    diag.session_vol = -1;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return false;
    qpc_freq = freq.QuadPart;
    HMODULE module;
    LPCWSTR addr = (LPCWSTR)(uintptr_t)&worker;
    DWORD from = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS;
    if (!GetModuleHandleExW(from | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, addr, &module))
        return false;
    DWORD len = GetModuleFileNameW(module, audio.path, 1024);
    if (!len || len >= 1024) return false;
    wchar_t *slash = wcsrchr(audio.path, L'\\');
    static const wchar_t suffix[] = L"\\kanouaya_flatline\\audio\\kanouaya_flatline_sfx.ksfx";
    static const wchar_t r99_suffix[] = L"\\kanouaya_r99\\audio\\kanouaya_r99_sfx.ksfx";
    _Static_assert(sizeof(r99_suffix) <= sizeof(suffix), "audio path bounds");
    if (!slash || (size_t)(slash - audio.path) + sizeof(suffix)/sizeof(*suffix) > 1024) return false;
    memcpy(audio.r99_path, audio.path, (size_t)(slash - audio.path) * sizeof(wchar_t));
    memcpy(audio.r99_path + (slash - audio.path), r99_suffix, sizeof(r99_suffix));
    memcpy(slash, suffix, sizeof(suffix));
    if (GetFileAttributesW(audio.path) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(audio.r99_path) == INVALID_FILE_ATTRIBUTES) {
        diag.init_hr = HRESULT_FROM_WIN32(GetLastError());
        if (log_fn) log_fn("KanouayaAudio pack absent; using VPK");
        return false;
    }
    /* Own a module reference until the last instruction of the worker. */
    if (!GetModuleHandleExW(from, addr, &module)) return false;
    audio.preset = preset;
    audio.force_stop = false;
    audio.force_stop_gunfire = false;
    audio.force_stop_evo = false;
    audio.force_stop_inspect = false;
    audio.head = audio.tail = 0;
    diag.init_hr = E_PENDING;
    audio.stop_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (audio.stop_ev) audio.thread = CreateThread(NULL, 0, worker, module, 0, NULL);
    if (audio.thread) return true;
    diag.init_hr = HRESULT_FROM_WIN32(GetLastError());
    if (audio.stop_ev) CloseHandle(audio.stop_ev);
    audio.stop_ev = NULL;
    FreeLibrary(module);
    return false;
}

void flatline_audio_shutdown(void)
{
    if (!audio.thread) return;
    SetEvent(audio.stop_ev);
    WaitForSingleObject(audio.thread, INFINITE);
    CloseHandle(audio.thread);
    CloseHandle(audio.stop_ev);
    audio.thread = audio.stop_ev = NULL;
}
