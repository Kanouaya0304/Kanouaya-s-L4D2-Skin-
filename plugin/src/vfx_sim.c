#include "vfx_sim.h"
#include "vfx_vent_shell_mesh.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#define TAU 6.28318530718f
#define PI (0.5f * TAU)
enum { ROPE_SEGMENTS = 12, PLUME_EMISSIONS = 14 };
static const float idle_flash_duration = 0.22f;
static const float surge_duration = 0.22f;
static const float surge_starts[] = {0.0f, 0.34f, 0.68f};

typedef enum { ARC_LOOP_01, ARC_LOOP_02, ARC_KILL_01, ARC_LOOP_SM } ArcKind;

typedef struct { float x, y, z; } Vec3;
typedef struct { Vec3 x, y, z, origin; float phase; } Port;

static Vec3 add(Vec3 a, Vec3 b)
{
    return (Vec3){a.x + b.x, a.y + b.y, a.z + b.z};
}

static Vec3 scale(Vec3 v, float s)
{
    return (Vec3){v.x * s, v.y * s, v.z * s};
}

static Vec3 cross(Vec3 a, Vec3 b)
{
    return (Vec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static float dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static Vec3 unit(Vec3 v, Vec3 fallback)
{
    const float squared = dot(v, v);
    return squared > 1e-10f && isfinite(squared) ? scale(v, 1.0f / sqrtf(squared)) : fallback;
}

static float clamp(float value, float low, float high)
{
    return fminf(high, fmaxf(low, value));
}

static Vec3 point(Port p, float x, float y, float z)
{
    return add(add(p.origin, scale(p.x, x)), add(scale(p.y, y), scale(p.z, z)));
}

static Vec3 to_camera(const VfxSimInput *in, Vec3 p)
{
    const Vec3 origin = {in->cam_origin[0], in->cam_origin[1], in->cam_origin[2]};
    const Vec3 forward = {-in->cam_forward[0], -in->cam_forward[1], -in->cam_forward[2]};
    return unit(add(origin, scale(p, -1.0f)), unit(forward, (Vec3){1, 0, 0}));
}

static VfxVertex vertex(Vec3 pos, float u, float v, float phase, float dissolve,
                        float energy, float kind, float alpha)
{
    return (VfxVertex){{pos.x, pos.y, pos.z}, {u, v, u * 1.71f + phase, v * 0.91f},
                       {phase, dissolve, energy, kind}, {1, 1, 1, alpha}};
}

// efct v38: Color Random endpoints override the system color. main and
// rt02 reference the same unsuffixed first-person effects, including blue arcs.
const VfxPalette *vfx_palette(const VfxSimInput *in)
{
    static const VfxPalette rt03 = {
        {174,125,255}, {158,107,255}, {171,107,255}, {174,125,255}, {213,125,255}, {152,125,255}
    };
    static const VfxPalette rt01 = {
        {115,255,234}, {115,255,234}, {115,255,234}, {115,255,234}, {115,255,234}, {252,241,121}
    };
    static const VfxPalette warm[2] = {
        {{255,184,115}, {255,164,57}, {255,132,57}, {255,132,57}, {255,132,57}, {151,202,255}},
        {{255,184,115}, {255,182,96}, {255,132,57}, {255,132,57}, {255,132,57}, {151,202,255}}
    };
    switch (in->skin_variant) {
    case 1: return &rt01;
    case 2: case 3: return &warm[in->stage == 3];
    default: return &rt03;
    }
}

static VfxVertex electric_color(const VfxSimInput *in, VfxVertex v)
{
    const uint8_t *rgb = vfx_palette(in)->electric;
    for (unsigned c = 0; c < 3; ++c)
        v.col[c] = rgb[c] / 255.0f;
    return v;
}

static void quad(VfxVertex *dst, unsigned *count, unsigned capacity,
                 VfxVertex a, VfxVertex b, VfxVertex c, VfxVertex d)
{
    if (*count > capacity - 6)
        return;
    VfxVertex *out = dst + *count;
    out[0] = a;
    out[1] = b;
    out[2] = c;
    out[3] = c;
    out[4] = b;
    out[5] = d;
    *count += 6;
}

static void billboard(const VfxSimInput *in, Port p, Vec3 center, float radius,
                      float spin, const float uv[4], float dissolve, float energy,
                      float alpha, bool electrical, VfxVertex *dst, unsigned *count, unsigned capacity)
{
    const Vec3 normal = to_camera(in, center);
    Vec3 side = unit(cross(normal, p.z), unit(cross(normal, p.y), p.x));
    Vec3 up = unit(cross(side, normal), p.z);
    const float cosine = cosf(spin), sine = sinf(spin);
    const Vec3 right = scale(add(scale(side, cosine), scale(up, sine)), radius);
    up = scale(add(scale(up, cosine), scale(side, -sine)), radius);
    const Vec3 bottom = add(center, scale(up, -1.0f));
    const Vec3 top = add(center, up);
    Vec3 corners[] = {add(bottom, scale(right, -1)), add(bottom, right),
                      add(top, scale(right, -1)), add(top, right)};
    VfxVertex vertices[] = {
        vertex(corners[0], uv[0], uv[3], p.phase, dissolve, energy, electrical, alpha),
        vertex(corners[1], uv[2], uv[3], p.phase, dissolve, energy, electrical, alpha),
        vertex(corners[2], uv[0], uv[1], p.phase, dissolve, energy, electrical, alpha),
        vertex(corners[3], uv[2], uv[1], p.phase, dissolve, energy, electrical, alpha)
    };
    if (electrical)
        for (unsigned i = 0; i < 4; ++i)
            vertices[i] = electric_color(in, vertices[i]);
    quad(dst, count, capacity, vertices[0], vertices[1], vertices[2], vertices[3]);
}

static void port_quad(Port p, float x_local, float radius, const float uv[4],
                      float dissolve, float energy, float alpha,
                      VfxVertex *dst, unsigned *count, unsigned capacity)
{
    const Vec3 center = point(p, x_local, 0, 0);
    const Vec3 right = scale(p.y, radius);
    const Vec3 up = scale(p.z, radius);
    const Vec3 bottom = add(center, scale(up, -1.0f));
    const Vec3 top = add(center, up);
    Vec3 corners[] = {add(bottom, scale(right, -1)), add(bottom, right),
                      add(top, scale(right, -1)), add(top, right)};
    VfxVertex vertices[] = {
        vertex(corners[0], uv[0], uv[3], p.phase, dissolve, energy, 0, alpha),
        vertex(corners[1], uv[2], uv[3], p.phase, dissolve, energy, 0, alpha),
        vertex(corners[2], uv[0], uv[1], p.phase, dissolve, energy, 0, alpha),
        vertex(corners[3], uv[2], uv[1], p.phase, dissolve, energy, 0, alpha)
    };
    quad(dst, count, capacity, vertices[0], vertices[1], vertices[2], vertices[3]);
}

static float hash01(unsigned index, unsigned layer, unsigned k, unsigned salt)
{
    uint32_t bits = 0x9e3779b9u + ((index * 2u + layer) * PLUME_EMISSIONS + k) * 7u + salt;
    bits ^= bits >> 16;
    bits *= 0x7feb352du;
    bits ^= bits >> 15;
    bits *= 0x846ca68bu;
    bits ^= bits >> 16;
    return (float)(bits >> 8) * (1.0f / 16777216.0f);
}

static void plumes(const VfxSimInput *in, VfxSimBatch *batch, Port p, unsigned index)
{
    const VfxPalette *palette = vfx_palette(in);
    const float age = in->burst_age;
    const float onset = 0.045f + (float)(index / 2u) * 0.020f + (float)(index & 1u) * 0.008f;
    if (age <= onset || age >= onset + 0.85f)
        return;
    const float energy = in->burst_is_levelup ? 0.40f : 0.33f;
    const float ads = clamp(in->ads_eased, 0.0f, 1.0f);
    const float spacing = 0.036f;
    const float fade_in_end = 0.18f;
    const float fade_start = 0.378764f;
    const bool front = index >= 4;
    const bool right_side = (index & 1u) != 0;
    const float minor_r = front ? 0.88f : 0.72f;
    const float major_r = front ? 1.02f : 0.81f;
    const float rim_y = right_side ? major_r : minor_r;
    const float rim_z = right_side ? minor_r : major_r;
    for (unsigned k = 0; k < PLUME_EMISSIONS; ++k) {
        const float birth = onset + (float)k * spacing;
        if (age <= birth)
            break;
        const float life = 0.24f + 0.08f * hash01(index, 0, k, 0);
        if (age >= birth + life)
            continue;
        const float t = (age - birth) / life;
        const float fi = clamp(t / fade_in_end, 0.0f, 1.0f);
        const float smooth_in = fi * fi * (3.0f - 2.0f * fi);
        const float fo = t <= fade_start ? 1.0f : clamp(1.0f - (t - fade_start) / (1.0f - fade_start), 0.0f, 1.0f);
        const float smooth_out = fo * fo * (3.0f - 2.0f * fo);
        const float alpha = smooth_in * smooth_out;
        if (alpha <= 0.0f)
            continue;
        const float jitter = (hash01(index, 0, k, 1) - 0.5f) * 0.05f;
        const float theta = fmodf(((float)k / 6.0f) + (float)index * 0.19f + jitter + 1.0f, 1.0f) * TAU;
        const float ct = cosf(theta), st = sinf(theta);
        const Vec3 radial = unit(add(scale(p.y, ct), scale(p.z, st)), p.y);
        const Vec3 root = point(p, -0.30f, rim_y * ct, rim_z * st);
        const Vec3 axis = unit(add(p.x, scale(radial, 0.18f)), p.x);
        const float grow = clamp(t / fade_start, 0.0f, 1.0f);
        const float ease = 1.0f - (1.0f - grow) * (1.0f - grow);
        const float coast = clamp((t - fade_start) / (1.0f - fade_start), 0.0f, 1.0f);
        const float trail_len = 0.24f + 2.64f * ease + 0.08f * coast;
        const Vec3 tip = add(root, scale(axis, trail_len));
        const float half_w = (front ? 0.64f : 0.56f) + (front ? 0.18f : 0.16f) * hash01(index, 0, k, 2);
        const Vec3 tangent = unit(add(scale(p.y, -rim_y * st), scale(p.z, rim_z * ct)), p.z);
        const float tip_scale = 1.00f + 0.52f * ease + 0.02f * coast;
        const Vec3 side_root = scale(tangent, 1.00f * half_w);
        const Vec3 side_tip = scale(tangent, tip_scale * half_w);
        const float tile = (k & 1u) ? 0.5f : 0.0f;
        const float u0 = tile + 0.001f, u1 = tile + 0.499f;
        const float mix = hash01(index, 0, k, 5);
        const float phase = hash01(index, 0, k, 6);
        VfxVertex corners[] = {
            vertex(add(root, scale(side_root, -1)), u0, 0, phase, ads, energy, 0, alpha),
            vertex(add(root, side_root), u1, 0, phase, ads, energy, 0, alpha),
            vertex(add(tip, scale(side_tip, -1)), u0, 1, phase, ads, energy, 0, alpha),
            vertex(add(tip, side_tip), u1, 1, phase, ads, energy, 0, alpha)
        };
        for (unsigned j = 0; j < 4; ++j) {
            for (unsigned c = 0; c < 3; ++c)
                corners[j].col[c] = (palette->plume[c] + (palette->plume_end[c] - palette->plume[c]) * mix) / 255.0f;
        }
        quad(batch->plume, &batch->plume_count, MAX_PLUME_VERTS,
             corners[0], corners[1], corners[2], corners[3]);
    }
}

static float hash_u32(uint32_t seed)
{
    seed ^= seed >> 16;
    seed *= 0x85ebca6bu;
    seed ^= seed >> 13;
    seed *= 0xc2b2ae35u;
    seed ^= seed >> 16;
    return (float)(seed >> 8) * (1.0f / 16777216.0f);
}

typedef struct { float time, alpha; } AlphaKey;

static float sample_curve(float u, const AlphaKey *keys, unsigned count)
{
    if (u <= keys[0].time)
        return keys[0].alpha;
    for (unsigned i = 1; i < count; ++i) {
        if (u <= keys[i].time) {
            const AlphaKey a = keys[i - 1], b = keys[i];
            return a.alpha + (b.alpha - a.alpha) * ((u - a.time) / (b.time - a.time));
        }
    }
    return keys[count - 1].alpha;
}

static float rope_alpha_curve(float u)
{
    static const AlphaKey keys[] = {
        {0, 0}, {0.033f, 1}, {0.128f, 1}, {0.179f, 0.143f}, {0.384f, 0.056f}, {1, 0}
    };
    return sample_curve(u, keys, sizeof(keys) / sizeof(keys[0]));
}

static float fork_alpha_curve(float u)
{
    static const AlphaKey keys[] = {
        {0, 0}, {0.024f, 0.991f}, {0.144f, 0.533f}, {0.488f, 0.171f}, {1, 0}
    };
    return sample_curve(u, keys, sizeof(keys) / sizeof(keys[0]));
}

static float electric_dim(const VfxSimInput *in)
{
    return 1.0f - 0.65f * clamp(in->ads_eased, 0.0f, 1.0f);
}

static void port_axes(Port p, unsigned index, Vec3 *up_axis, Vec3 *fwd_axis)
{
    const bool swapped = index < 6 && (index & 1u) != 0;
    *up_axis = swapped ? p.z : p.y;
    *fwd_axis = swapped ? p.y : p.z;
}

static void emit_apex_rope(const VfxSimInput *in, VfxSimBatch *batch, Port p,
                           const Vec3 pts[ROPE_SEGMENTS + 1], uint32_t seed,
                           float half_w, float energy, float alpha)
{
    if (batch->ribbon_count > MAX_RIBBON_VERTS - ROPE_SEGMENTS * 6)
        return;
    const float phase = hash_u32(seed + 19u);
    const float mirror = hash_u32(seed + 20u) < 0.5f ? -1.0f : 1.0f;
    VfxVertex edges[ROPE_SEGMENTS + 1][2];
    for (unsigned i = 0; i <= ROPE_SEGMENTS; ++i) {
        const Vec3 prev = pts[i > 0 ? i - 1 : i];
        const Vec3 next = pts[i < ROPE_SEGMENTS ? i + 1 : i];
        const Vec3 side = unit(cross(add(next, scale(prev, -1)), to_camera(in, pts[i])), p.y);
        const float s = (float)i / ROPE_SEGMENTS;
        const float taper = s < 0.20f ? 0.20f + 4.0f * s :
                            s > 0.80f ? 0.20f + 4.0f * (1.0f - s) : 1.0f;
        const Vec3 offset = scale(side, half_w * taper);
        edges[i][0] = electric_color(in, vertex(add(pts[i], scale(offset, -1)), 0, s,
                                            phase, mirror, energy, 0, alpha));
        edges[i][1] = electric_color(in, vertex(add(pts[i], offset), 1, s,
                                            phase, mirror, energy, 0, alpha));
    }
    for (unsigned i = 0; i < ROPE_SEGMENTS; ++i)
        quad(batch->ribbon, &batch->ribbon_count, MAX_RIBBON_VERTS,
             edges[i][0], edges[i][1], edges[i + 1][0], edges[i + 1][1]);
}

static void emit_arc(const VfxSimInput *in, VfxSimBatch *batch, Port p, unsigned index,
                     ArcKind kind, uint32_t seed, float age)
{
    const bool kill = kind == ARC_KILL_01;
    const float duration = kill ? surge_duration : idle_flash_duration;
    const float tail = clamp((duration - age) / 0.04f, 0, 1);
    const float alpha = rope_alpha_curve(age / (kill ? 0.95f : 1.10f)) *
                        tail * tail * (3.0f - 2.0f * tail) * electric_dim(in);
    if (alpha <= 0.0f)
        return;

    Vec3 up, fwd, pts[ROPE_SEGMENTS + 1];
    port_axes(p, index, &up, &fwd);
    const bool front = index >= 4;
    const float dr = hash_u32(seed + 1u) - 0.5f;
    float half_w, energy;
    if (kind == ARC_LOOP_01) {
        const float arc_span = 315.0f * (PI / 180.0f);
        const float phi = TAU * hash_u32(seed + 5u);
        for (unsigned i = 0; i <= ROPE_SEGMENTS; ++i) {
            const float s = (float)i / ROPE_SEGMENTS, theta = phi + s * arc_span;
            const float r_i = 0.94f + (hash_u32(seed + 30u + i * 3u) - 0.5f) * 0.24f;
            const float x_i = -0.14f + (hash_u32(seed + 31u + i * 3u) - 0.5f) * 0.12f;
            pts[i] = add(add(p.origin, scale(p.x, x_i)),
                         add(scale(up, r_i * cosf(theta)), scale(fwd, r_i * sinf(theta))));
        }
        half_w = 0.20f + 0.06f * hash_u32(seed + 4u);
        energy = 2.35f;
    } else if (kind == ARC_LOOP_SM) {
        const float arc_span = 315.0f * (PI / 180.0f);
        const float phi = TAU * hash_u32(seed + 5u);
        for (unsigned i = 0; i <= ROPE_SEGMENTS; ++i) {
            const float s = (float)i / ROPE_SEGMENTS, theta = phi + s * arc_span;
            const float r_i = 0.60f + (hash_u32(seed + 30u + i * 3u) - 0.5f) * 0.24f;
            const float z_i = (hash_u32(seed + 31u + i * 3u) - 0.5f) * 0.24f;
            pts[i] = add(add(p.origin, scale(p.x, -r_i * cosf(theta))),
                         add(scale(up, r_i * sinf(theta)), scale(fwd, z_i)));
        }
        half_w = 0.20f + 0.06f * hash_u32(seed + 4u);
        energy = 2.40f;
    } else {
        const float base_r = kill ? (front ? 1.25f : 1.10f) : (front ? 1.15f : 1.00f);
        const float r = base_r + dr * 0.20f;
        const float x_center = kill ? -0.18f : -0.42f;
        const float tilt = (hash_u32(seed + 2u) - 0.5f) * ((kill ? 40.0f : 28.0f) * PI / 180.0f);
        const Vec3 span_dir = add(scale(up, cosf(tilt)), scale(fwd, sinf(tilt)));
        const Vec3 ortho = unit(cross(p.x, span_dir), fwd);
        const float half_arc = ((kill ? 70.0f : 64.0f) +
                                (kill ? 14.0f : 12.0f) * hash_u32(seed + 3u)) * (PI / 180.0f);
        const float wobble_phase = TAU * hash_u32(seed + 5u);
        for (unsigned i = 0; i <= ROPE_SEGMENTS; ++i) {
            const float s = (float)i / ROPE_SEGMENTS, theta = (1.0f - 2.0f * s) * half_arc;
            const float wobble = (kill ? 0.07f : 0.05f) * sinf(PI * s) * sinf(TAU * s + wobble_phase);
            pts[i] = add(add(p.origin, scale(p.x, x_center + r * cosf(theta))),
                         add(scale(span_dir, r * sinf(theta)), scale(ortho, wobble)));
        }
        half_w = (kill ? 0.30f : 0.24f) + 0.10f * hash_u32(seed + 4u);
        energy = kill ? 2.85f : 2.45f;
    }
    emit_apex_rope(in, batch, p, pts, seed, half_w, energy, alpha);
}

static void idle_arc_schedule(const VfxSimInput *in, VfxSimBatch *batch, Port p,
                              unsigned index, ArcKind kind, float min_period, float max_period,
                              uint32_t salt)
{
    const float mean = 0.5f * (min_period + max_period);
    const float jitter_span = 0.5f * (max_period - min_period);
    const uint32_t stream = (index * 4u + (uint32_t)kind + 1u) * 0x9e3779b9u + salt;
    const float time = in->time_sec + mean * hash_u32(stream);
    const int slot = (int)floorf(time / mean);
    for (int offset = 0; offset <= 1; ++offset) {
        const int strike = slot - offset;
        const uint32_t seed = stream + (uint32_t)strike * 0x1000193u;
        // Adjacent offsets differ by at most jitter_span, keeping every gap in range.
        const float birth = strike * mean + jitter_span * hash_u32(seed + 24u);
        const float elapsed = time - birth;
        if (elapsed > 0.0f && elapsed < idle_flash_duration)
            emit_arc(in, batch, p, index, kind, seed, elapsed);
    }
}

static bool kill_surge(float burst_age, unsigned index, float *age, uint32_t *seed)
{
    const uint32_t stream = 0xb76445d9u + index * 0x9e3779b9u;
    for (unsigned strike = 0; strike < sizeof(surge_starts) / sizeof(surge_starts[0]); ++strike) {
        const float elapsed = burst_age - surge_starts[strike];
        if (elapsed >= 0.0f && elapsed < surge_duration) {
            *age = elapsed;
            *seed = stream + (strike + 1u) * 0x1000193u;
            return true;
        }
    }
    return false;
}

static void kill_forks(const VfxSimInput *in, VfxSimBatch *batch, Port p, unsigned index,
                       float age, uint32_t surge_seed)
{
    Vec3 up, fwd;
    port_axes(p, index, &up, &fwd);
    for (unsigned k = 0; k < 3; ++k) {
        const uint32_t seed = surge_seed + 0x42c66047u + k * 0x9e3779b9u;
        const float birth = k * 0.055f + 0.020f * hash_u32(seed + 1u);
        const float life = fminf(0.14f + 0.04f * hash_u32(seed), surge_duration - birth);
        const float elapsed = age - birth;
        if (elapsed <= 0.0f || elapsed >= life)
            continue;
        const unsigned frame = (unsigned)(hash_u32(seed + 2u) * 4.0f);
        const float u = 0.5f * (frame % 2), v = 0.5f * (frame / 2);
        const float uv[4] = {u + 0.015f, v + 0.015f, u + 0.485f, v + 0.485f};
        const float angle = TAU * hash_u32(seed + 3u);
        const float x = 0.14f + 0.10f * hash_u32(seed + 4u);
        const float radius = (index >= 4 ? 1.12f : 1.00f) + 0.30f * hash_u32(seed + 5u);
        const float spin = TAU * hash_u32(seed + 6u);
        const float radial = 0.04f + 0.10f * hash_u32(seed + 7u);
        const Vec3 center = add(add(p.origin, scale(p.x, x)),
                                add(scale(up, radial * cosf(angle)), scale(fwd, radial * sinf(angle))));
        billboard(in, p, center, radius, spin, uv, 0, 2.45f,
                  fork_alpha_curve(elapsed / life) * electric_dim(in), true,
                  batch->fork, &batch->fork_count, MAX_FORK_VERTS);
    }
}

static bool read_port(const VfxAttachPose *pose, unsigned index, Port *p)
{
    if (!pose->valid)
        return false;
    for (unsigned row = 0; row < 3; ++row)
        for (unsigned col = 0; col < 4; ++col)
            if (!isfinite(pose->mat[row][col]))
                return false;
    const float (*m)[4] = pose->mat;
    *p = (Port){
        unit((Vec3){m[0][0], m[1][0], m[2][0]}, (Vec3){1, 0, 0}),
        unit((Vec3){m[0][1], m[1][1], m[2][1]}, (Vec3){0, 1, 0}),
        unit((Vec3){m[0][2], m[1][2], m[2][2]}, (Vec3){0, 0, 1}),
        {m[0][3], m[1][3], m[2][3]},
        fmodf(index * 0.61803399f, 1.0f)
    };
    return true;
}

static Vec3 vec3(const float xyz[3])
{
    return (Vec3){xyz[0], xyz[1], xyz[2]};
}

static Vec3 rotate(Port p, Vec3 v)
{
    return add(add(scale(p.x, v.x), scale(p.y, v.y)), scale(p.z, v.z));
}

// Graph Scalar keys and output intervals from apex_efct_exact_dump.json.
static const AlphaKey shell_stage1[] = {
    {0, 0}, {0.0285260007f, 1}, {0.071314998f, 1}, {0.0903329998f, 0.315420985f},
    {0.118859001f, 0.995326996f}, {0.198098004f, 0.0864489973f},
    {0.240887001f, 0.373831987f}, {0.347068012f, 0.0630839989f},
    {0.470681012f, 0.808411002f}, {0.657685995f, 0.0163550004f},
    {0.741680026f, 0.28738299f}, {1, 0},
};
static const AlphaKey shell_stage2[] = {
    {0, 0}, {0.0570520014f, 1}, {0.155309007f, 0.0700929984f},
    {0.190173998f, 0.535046995f}, {0.296355009f, 0.862150013f},
    {0.470681012f, 0.971962988f}, {0.695720971f, 0.184579f},
    {0.762282014f, 0.829438984f}, {0.839936972f, 0.210280001f}, {1, 0},
};
static const AlphaKey shell_stage3[] = {
    {0, 0}, {0.106181003f, 1}, {0.410459995f, 0.890187025f},
    {0.757528007f, 0.121495001f}, {1, 0},
};
static const AlphaKey shell_kill[] = {
    {0, 0}, {0.0221870001f, 1}, {0.148969993f, 1},
    {0.461172998f, 0.383177996f}, {0.776544988f, 0.0537380017f}, {1, 0},
};

void vfx_shell_layouts(VfxShellLayout layouts[2])
{
    for (unsigned mode = 0; mode < 2; ++mode) {
        VfxShellLayout *layout = &layouts[mode];
        layout->vertices = layout->count = 0;
        uint16_t remap[VFX_SHELL_VERT_COUNT] = {0};
        const uint16_t *indices = mode ? vfx_shell_fast_indices : vfx_shell_slow_indices;
        for (unsigned i = 0; i < VFX_SHELL_INDEX_COUNT; i += 3) {
            if (!mode && (vfx_shell_slow_verts[indices[i]].flags & VFX_NOZZLE_FRONT_HEX))
                continue;
            for (unsigned j = 0; j < 3; ++j) {
                const unsigned v = indices[i+j];
                if (!remap[v]) {
                    layout->source[layout->vertices++] = (uint16_t)v;
                    remap[v] = (uint16_t)layout->vertices;
                }
                layout->indices[layout->count++] = remap[v]-1;
            }
        }
    }
}

static void build_vent_shell(const VfxSimInput *in, VfxSimBatch *batch,
                             const VfxShellLayout layouts[2], unsigned *shell_mode)
{
    Port base;
    if (!read_port(&in->base_pose, 0, &base))
        return;
    _Static_assert((int)VFX_SHELL_INDEX_COUNT == (int)MAX_SHELL_VERTS, "Shell triangle-list capacity");
    const bool burst = in->burst_active && in->burst_age >= 0 && in->burst_age < 0.50f;
    const bool fast = in->stage >= 2 || burst;
    const VfxShellVert *mesh = fast ? vfx_shell_fast_verts : vfx_shell_slow_verts;
    const uint16_t *indices = fast ? vfx_shell_fast_indices : vfx_shell_slow_indices;
    static const struct {
        const AlphaKey *keys;
        unsigned count;
        float period, minimum;
    } graphs[4] = {
        {0},
        {shell_stage1, sizeof(shell_stage1) / sizeof(*shell_stage1), 2.0f, 0.5f},
        {shell_stage2, sizeof(shell_stage2) / sizeof(*shell_stage2), 2.50f, 0.4f},
        {shell_stage3, sizeof(shell_stage3) / sizeof(*shell_stage3), 0.625f, 0.5f},
    };
    // Mapped from the four body particle definitions' f5c values of 1.0, 1.7, 2.5, 3.0.
    static const float stage_energy[] = {0.22f, 0.72f, 1.55f, 2.05f};
    const unsigned stage = in->stage;
    float flicker = 1.0f;
    if (stage) {
        const float phase = fmodf(in->time_sec, graphs[stage].period) / graphs[stage].period;
        const float minimum = graphs[stage].minimum;
        flicker = minimum + (1.0f - minimum) *
                  sample_curve(phase, graphs[stage].keys, graphs[stage].count);
    }
    const float pulse = burst ? sample_curve(in->burst_age / 0.50f, shell_kill,
                                             sizeof(shell_kill) / sizeof(*shell_kill)) : 0;
    const VfxPalette *palette = vfx_palette(in);
    float tint[3];
    for (unsigned c = 0; c < 3; ++c)
        tint[c] = (palette->shell[c] + (palette->shell_kill[c] - palette->shell[c]) * pulse) / 255.0f;
    const float ads = clamp(in->ads_eased, 0, 1);
    const float alpha = flicker * (1.0f - 0.19f * ads);
    const float energy = stage_energy[stage] + 1.25f * pulse;

    VfxVertex expanded_source[VFX_SHELL_VERT_COUNT];
    const VfxShellLayout *layout = layouts ? &layouts[fast] : NULL;
    VfxVertex *transformed = layout ? batch->shell : expanded_source;
    const unsigned count = layout ? layout->vertices : VFX_SHELL_VERT_COUNT;
    for (unsigned i = 0; i < count; ++i) {
        const VfxShellVert *v = &mesh[layout ? layout->source[i] : i];
        const Vec3 world_p = add(base.origin, rotate(base, vec3(v->pos)));
        const Vec3 world_n = rotate(base, vec3(v->nrm));
        const float nv = fabsf(dot(world_n, to_camera(in, world_p)));
        const float graze = 0.22f + 0.78f * powf(clamp(nv, 0, 1), 0.70f);
        transformed[i] = (VfxVertex){{world_p.x, world_p.y, world_p.z}, {v->uv[0], v->uv[1], 0, 0},
                                     {graze, ads, energy, fast}, {tint[0], tint[1], tint[2], v->alpha * alpha}};
    }
    if (layout) {
        *shell_mode = fast;
        batch->shell_count = count;
        return;
    }
    for (unsigned i = 0; i < VFX_SHELL_INDEX_COUNT; i += 3) {
        if (!fast && (mesh[indices[i]].flags & VFX_NOZZLE_FRONT_HEX))
            continue;
        for (unsigned j = 0; j < 3; ++j)
            batch->shell[batch->shell_count++] = transformed[indices[i + j]];
    }
}

void vfx_drift_reset(VfxDriftPool *pool)
{
    *pool = (VfxDriftPool){0};
}

void vfx_drift_tick(VfxDriftPool *pool, VfxSimInput *sim, float dt)
{
    (void)dt;
    // Clear any previous particles while idle and kill emission are disabled.
    vfx_drift_reset(pool);
    sim->drift_count = 0;
}

static void build_drift(const VfxSimInput *in, VfxSimBatch *batch)
{
    static const float uv[] = {0, 0, 1, 1};
    Port base;
    if (!read_port(&in->base_pose, 0, &base))
        return;
    const unsigned count = in->drift_count <= MAX_DRIFT_PARTICLES ? in->drift_count : MAX_DRIFT_PARTICLES;
    for (unsigned i = 0; i < count; ++i) {
        const VfxDriftParticle *p = &in->drift[i];
        const unsigned first = batch->drift_count;
        base.phase = p->seed;
        billboard(in, base, vec3(p->pos), p->radius, p->spin, uv, p->age_norm, p->heat,
                  p->alpha, false, batch->drift, &batch->drift_count, MAX_DRIFT_VERTS);
        for (unsigned j = first; j < batch->drift_count; ++j) {
            batch->drift[j].uv[2] = p->seed * 7.13f;
            batch->drift[j].uv[3] = p->seed * 11.71f;
            batch->drift[j].parm[3] = in->ads_eased;
        }
    }
}

static float muzzle_hash_f(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static void emit_muzzle_quad(Vec3 c00, Vec3 c10, Vec3 c01, Vec3 c11,
                             float u0, float v0, float u1, float v1,
                             const float col[4], VfxVertex *out, unsigned *count, unsigned capacity)
{
    if (*count + 6 > capacity)
        return;
    const Vec3 pts[6] = {c00, c10, c01, c01, c10, c11};
    const float us[6] = {u0, u1, u0, u0, u1, u1};
    const float vs[6] = {v0, v0, v1, v1, v0, v1};
    for (unsigned i = 0; i < 6; ++i) {
        VfxVertex *v = &out[(*count)++];
        v->pos[0] = pts[i].x;
        v->pos[1] = pts[i].y;
        v->pos[2] = pts[i].z;
        v->uv[0] = us[i];
        v->uv[1] = vs[i];
        v->uv[2] = 0.0f;
        v->uv[3] = 0.0f;
        v->parm[0] = 0.0f;
        v->parm[1] = 0.0f;
        v->parm[2] = 0.0f;
        v->parm[3] = 0.0f;
        for (unsigned j = 0; j < 4; ++j)
            v->col[j] = col[j];
    }
}

static void build_muzzle_flash(const VfxSimInput *in, VfxSimBatch *batch,
                               float size_scale, float alpha_scale)
{
    if (!in->muzzle_active || !in->muzzle_pose.valid ||
        !isfinite(in->muzzle_age) || in->muzzle_age < 0.0f || in->muzzle_age >= 0.076f)
        return;
    Port muzzle;
    if (!read_port(&in->muzzle_pose, 0, &muzzle))
        return;
    const float age = in->muzzle_age;
    const float ads = clamp(in->ads_eased, 0.0f, 1.0f);
    const uint32_t seed = in->muzzle_seed ? in->muzzle_seed : 0x517CC1B7u;
    /* Exact L4D2 51 deg vs Apex 70 deg viewmodel vertical FOV projection ratio:
     * tan(39.5 deg / 2) / tan(55.5 deg / 2) = 0.683. */
    const float vm_fov_scale = 0.683f;

    /* Camera billboard basis around muzzle origin. */
    const Vec3 to_cam = unit(add(vec3(in->cam_origin), scale(muzzle.origin, -1.0f)), scale(muzzle.x, -1.0f));
    const Vec3 up_hint = fabsf(to_cam.z) < 0.92f ? (Vec3){0.0f, 0.0f, 1.0f} : (Vec3){0.0f, 1.0f, 0.0f};
    const Vec3 cam_r = unit(cross(up_hint, to_cam), muzzle.z);
    const Vec3 cam_u = cross(to_cam, cam_r);

    /* Layer 1: wpn_mflash_assault_ld_base_main_FP (0x6ADA953B732E5951)
     * Apex EFCT: OP29 num_to_emit=3, OP50 life=0.05..0.075s, OP190 local_vel=(+200,-20,0),
     * OP99 radius=4..6 (exp=0.25) * OP100 (0.40->1.00), OP6 alpha=120..150/255,
     * OP33 alpha graph: (0,0.98) -> (0.246,0.25) -> (0.499,0.066) -> (1,0). */
    static const AlphaKey assault_base_alpha[] = {
        {0.0f, 0.98f}, {0.2463f, 0.25f}, {0.4989f, 0.0656f}, {1.0f, 0.0f}
    };
    for (unsigned k = 0; k < 3u; ++k) {
        const uint32_t bs = seed ^ ((k + 1u) * 0x45D9F3Bu);
        const float life = 0.050f + 0.025f * muzzle_hash_f(bs ^ 1u);
        if (age >= life)
            continue;
        const float t = age / life;
        const float a_curve = sample_curve(t, assault_base_alpha,
                                           sizeof(assault_base_alpha) / sizeof(assault_base_alpha[0]));
        const float r_base = 4.0f + 2.0f * powf(muzzle_hash_f(bs ^ 2u), 0.25f);
        const float r_scale = 0.40f + 0.60f * t;
        const float rad = r_base * r_scale * vm_fov_scale * (1.0f - 0.38f * ads) * size_scale;
        const float alpha = ((120.0f + 30.0f * muzzle_hash_f(bs ^ 3u)) / 255.0f) * a_curve *
                            (1.0f - 0.35f * ads) * alpha_scale;
        const float spin = muzzle_hash_f(bs ^ 4u) * TAU;
        const float fwd = (0.55f + 0.45f * (float)k) * vm_fov_scale * size_scale +
                          160.0f * vm_fov_scale * age * (1.0f - 0.35f * ads) * size_scale;
        const Vec3 center = add(add(muzzle.origin, scale(muzzle.x, fwd)),
                                scale(muzzle.y, -14.0f * vm_fov_scale * age * size_scale));
        const float cs = cosf(spin) * rad, sn = sinf(spin) * rad;
        const Vec3 ax = add(scale(cam_r, cs), scale(cam_u, sn));
        const Vec3 ay = add(scale(cam_u, cs), scale(cam_r, -sn));
        const Vec3 nax = scale(ax, -1.0f), nay = scale(ay, -1.0f);
        const float col[4] = {1.0f, 0.97f, 0.92f, alpha};
        emit_muzzle_quad(add(add(center, ay), nax), add(add(center, ay), ax),
                         add(add(center, nay), nax), add(add(center, nay), ax),
                         0.01f, 0.01f, 0.99f, 0.99f, col,
                         batch->muzzle_cloud, &batch->muzzle_cloud_count, MAX_MUZZLE_CLOUD_VERTS);
    }

    /* Layer 2: wpn_mflash_assault_ld_finger1_FP & finger2_FP (0x96AA885A4F88FD1F / 0x58B6DD26A9846732)
     * Apex EFCT: OP50 life=0.05..0.07s (exp=2.0), OP99 radius=4..6, OP89 offset=(0,-0.25,+/-12),
     * OP95 vel_z=+/-60, OP6 alpha=150..200/255 (exp=5.0), OP33 rapid alpha/radius decay,
     * OP143 render_sprite_trail (camera-facing velocity-aligned, V=0 hot root -> V=1 fine tip). */
    static const AlphaKey assault_finger_alpha[] = {
        {0.0f, 1.0f}, {0.0463f, 1.0f}, {0.2584f, 0.4754f},
        {0.5015f, 0.2295f}, {0.7538f, 0.0328f}, {1.0f, 0.0f}
    };
    const float fscale = (1.0f - 0.38f * ads) * size_scale;
    for (int s = 0; s < 2; ++s) {
        const float side = s == 0 ? -1.0f : 1.0f;
        const uint32_t sseed = seed ^ (s == 0 ? 0x243F6A88u : 0x85A308D3u);
        const float h_life = muzzle_hash_f(sseed ^ 1u);
        const float life = 0.050f + 0.020f * (h_life * h_life);
        if (age >= life)
            continue;
        const float t = age / life;
        const float a_curve = sample_curve(t, assault_finger_alpha,
                                           sizeof(assault_finger_alpha) / sizeof(assault_finger_alpha[0]));
        const float r_curve = t <= 0.08f ? 1.0f : 1.0f - 0.82f * ((t - 0.08f) / 0.92f);
        const float fwd_bias = 0.30f + 0.14f * muzzle_hash_f(sseed ^ 2u);
        const float pitch_j = (muzzle_hash_f(sseed ^ 3u) - 0.50f) * 0.20f;
        const Vec3 dir = unit(add(add(scale(muzzle.x, fwd_bias), scale(muzzle.z, side * 0.94f)),
                                  scale(muzzle.y, pitch_j)), scale(muzzle.z, side));
        const float len = (2.85f + 0.85f * muzzle_hash_f(sseed ^ 4u)) * fscale * (0.85f + 0.30f * t);
        const float hw = (0.78f + 0.24f * muzzle_hash_f(sseed ^ 5u)) * fscale * r_curve;
        const Vec3 root = add(add(muzzle.origin, scale(muzzle.x, 0.15f * size_scale)),
                              add(scale(muzzle.z, side * (0.14f + 1.8f * age * vm_fov_scale) * size_scale),
                                  scale(muzzle.y, -0.06f * size_scale)));
        const Vec3 tip = add(root, scale(dir, len));
        const Vec3 mid = add(root, scale(dir, len * 0.5f));
        const Vec3 to_cam_f = unit(add(vec3(in->cam_origin), scale(mid, -1.0f)), scale(muzzle.x, -1.0f));
        const Vec3 wdir = unit(cross(dir, to_cam_f), muzzle.y);
        const Vec3 wvec = scale(wdir, hw);
        const Vec3 nw = scale(wvec, -1.0f);
        const unsigned tile = sseed & 3u;
        const float u0 = (float)tile * 0.25f + 0.008f;
        const float u1 = (float)tile * 0.25f + 0.242f;
        const float alpha = ((150.0f + 50.0f * powf(muzzle_hash_f(sseed ^ 6u), 5.0f)) / 255.0f) *
                            a_curve * (1.0f - 0.36f * ads) * alpha_scale;
        const float col[4] = {1.0f, 0.95f, 0.88f, alpha};
        emit_muzzle_quad(add(root, nw), add(root, wvec),
                         add(tip, nw), add(tip, wvec),
                         u0, 0.01f, u1, 0.99f, col,
                         batch->muzzle_jet, &batch->muzzle_jet_count, MAX_MUZZLE_JET_VERTS);
    }

    /* Layer 3: wpn_mflash_assault_ld_sparks_FP (0x1688732304978BD8)
     * Apex EFCT: max=4, OP50 life=0.025..0.20s (exp=40 -> 95% die <45ms), OP99 radius=0.15..0.5 (exp=8),
     * OP181 trail=0.009..0.036 (exp=4), OP190 vel=(50..200,-20..20,-400..400), OP55 gravity=-800. */
    const uint32_t ks = seed ^ 0x9E3779B9u;
    const float r_life = muzzle_hash_f(ks ^ 1u);
    const float spark_life = 0.025f + 0.047f * (r_life * r_life);
    if (age < spark_life) {
        const float t = age / spark_life;
        const float v_fwd = 50.0f + 150.0f * muzzle_hash_f(ks ^ 2u);
        const float v_up = (muzzle_hash_f(ks ^ 3u) - 0.5f) * 40.0f;
        const float v_lat = (muzzle_hash_f(ks ^ 4u) - 0.5f) * 800.0f;
        const Vec3 v0 = add(scale(muzzle.x, v_fwd), add(scale(muzzle.y, v_up), scale(muzzle.z, v_lat)));
        const float g = -800.0f;
        Vec3 pos = add(add(muzzle.origin, scale(muzzle.x, 0.30f * size_scale)), scale(v0, age));
        pos.z += 0.5f * g * age * age;
        Vec3 vel = v0;
        vel.z += g * age;
        const float speed = sqrtf(dot(vel, vel));
        if (speed >= 1.0f) {
            const Vec3 vdir = scale(vel, 1.0f / speed);
            const Vec3 to_cam_s = unit(add(vec3(in->cam_origin), scale(pos, -1.0f)), scale(muzzle.x, -1.0f));
            const Vec3 side = unit(cross(vdir, to_cam_s), muzzle.y);
            const float hw = (0.020f + 0.010f * muzzle_hash_f(ks ^ 5u)) * (1.0f - 0.30f * ads) * size_scale;
            const float hl = clamp(speed * (0.0014f + 0.0010f * muzzle_hash_f(ks ^ 6u)), 0.15f, 0.50f) *
                             (1.0f - 0.35f * t) * size_scale;
            const Vec3 head = add(pos, scale(vdir, hl));
            const Vec3 tail = add(pos, scale(vdir, -hl));
            const Vec3 sw = scale(side, hw), nsw = scale(sw, -1.0f);
            const float mix = muzzle_hash_f(ks ^ 7u);
            const float alpha = (0.24f + 0.14f * muzzle_hash_f(ks ^ 8u)) * (1.0f - t) * (1.0f - t) *
                                (1.0f - 0.45f * ads) * alpha_scale;
            const float col[4] = {1.0f, 0.92f + 0.06f * mix, 0.72f + 0.24f * mix, alpha};
            emit_muzzle_quad(add(tail, nsw), add(tail, sw),
                             add(head, nsw), add(head, sw),
                             0.25f, 0.02f, 0.75f, 0.98f, col,
                             batch->muzzle_core, &batch->muzzle_core_count, MAX_MUZZLE_CORE_VERTS);
        }
    }
}

void vfx_sim_build_muzzle_only(const VfxSimInput *input, VfxSimBatch *batch,
                               float size_scale, float alpha_scale)
{
    batch->glow_count = batch->plume_count = batch->ribbon_count = batch->fork_count = 0;
    batch->shell_count = batch->drift_count = 0;
    batch->muzzle_core_count = batch->muzzle_cloud_count = batch->muzzle_jet_count = 0;
    batch->r99_smoke_count = batch->r99_base_count = batch->r99_finger_count = batch->r99_spark_count = 0;
    if (!input || !isfinite(input->ads_eased))
        return;
    build_muzzle_flash(input, batch, size_scale, alpha_scale);
}

static void build_r99_muzzle_shot(const VfxSimInput *in, const Port *live_muzzle,
                                  const R99MuzzleShot *shot, VfxSimBatch *batch)
{
    if (!isfinite(shot->age) || shot->age < 0.0f || shot->age >= 0.40f)
        return;
    const float age = shot->age;
    const float ads = clamp(in->ads_eased, 0.0f, 1.0f);
    const uint32_t seed = shot->seed ? shot->seed : 0x517CC1B7u;

    const Vec3 shot_o = vec3(shot->origin);
    const Vec3 shot_x = unit(vec3(shot->x), (Vec3){1.0f, 0.0f, 0.0f});
    const Vec3 shot_y = unit(vec3(shot->y), (Vec3){0.0f, 1.0f, 0.0f});
    const Vec3 shot_z = unit(vec3(shot->z), (Vec3){0.0f, 0.0f, 1.0f});
    const Vec3 pvel = vec3(shot->player_vel);

    /* OP59 (PositionLockToControlPoint): finger1/finger2 and base follow live locked muzzle. */
    const Vec3 lock_o = live_muzzle ? live_muzzle->origin : shot_o;
    const Vec3 lock_x = live_muzzle ? live_muzzle->x : shot_x;
    const Vec3 lock_y = live_muzzle ? live_muzzle->y : shot_y;
    const Vec3 lock_z = live_muzzle ? live_muzzle->z : shot_z;

    const Vec3 to_cam_lock = unit(add(vec3(in->cam_origin), scale(lock_o, -1.0f)), scale(lock_x, -1.0f));
    const Vec3 up_hint_lock = fabsf(to_cam_lock.z) < 0.92f ? (Vec3){0.0f, 0.0f, 1.0f} : (Vec3){0.0f, 1.0f, 0.0f};
    const Vec3 cam_r_lock = unit(cross(up_hint_lock, to_cam_lock), lock_z);
    const Vec3 cam_u_lock = cross(to_cam_lock, cam_r_lock);

    /* Exact L4D2 51 deg vs Apex 70 deg viewmodel vertical FOV projection ratio:
     * tan(39.5 deg / 2) / tan(55.5 deg / 2) = 0.683. */
    const float vm_fov_scale = 0.683f;

    /* 1. wpn_mflash_smg_ld_finger1_FP & finger2_FP (0x4f302dc9a218c814 / 0xae43e5d444cf0ed9):
     *    Apex EFCT: OP99 radius 4..6, OP89 offset (0, 0.5, +/-10), OP55 drag 0.7,
     *    OP6 alpha 50..75/255, OP143 render_sprite_trail (camera-facing velocity-aligned). */
    if (age < 0.072f) {
        const float t = age / 0.072f;
        const float fade = t < 0.72f ? 1.0f - 0.25f * (t / 0.72f) : (1.0f - (t - 0.72f) / 0.28f) * 0.75f;
        const float damp = (1.0f - expf(-21.0f * age)) / 21.0f; /* OP55 drag 0.7 at 30 Hz */
        const float fscale = 1.0f - 0.36f * ads;
        for (int s = 0; s < 2; ++s) {
            const float side = s == 0 ? -1.0f : 1.0f;
            const uint32_t sseed = seed ^ (s == 0 ? 0x243F6A88u : 0x85A308D3u);
            const unsigned tile = sseed & 3u;
            const float u0 = (float)tile * 0.25f + 0.008f;
            const float u1 = (float)tile * 0.25f + 0.242f;
            const float alpha = (0.38f + 0.14f * muzzle_hash_f(sseed ^ 1u)) * fade * (1.0f - 0.36f * ads);
            const float pitch_j = (muzzle_hash_f(sseed ^ 2u) - 0.45f) * 0.26f;
            const float fwd_bias = 0.36f + 0.16f * muzzle_hash_f(sseed ^ 3u);
            const Vec3 dir = unit(add(add(scale(lock_x, fwd_bias), scale(lock_z, side * 0.90f)),
                                      scale(lock_y, pitch_j)), scale(lock_z, side));
            const float len = (2.60f + 0.80f * muzzle_hash_f(sseed ^ 5u)) * fscale * (0.80f + 4.8f * damp);
            const float hw = (0.76f + 0.26f * muzzle_hash_f(sseed ^ 6u)) * fscale * (0.90f + 0.18f * t);
            const Vec3 root = add(add(lock_o, scale(lock_x, 0.15f)),
                                  add(scale(lock_z, side * (0.10f + 2.2f * damp)), scale(lock_y, 0.04f)));
            const Vec3 tip = add(root, scale(dir, len));
            const Vec3 mid = add(root, scale(dir, len * 0.5f));
            const Vec3 to_cam_f = unit(add(vec3(in->cam_origin), scale(mid, -1.0f)), scale(lock_x, -1.0f));
            const Vec3 wdir = unit(cross(dir, to_cam_f), lock_y);
            const Vec3 wvec = scale(wdir, hw);
            const Vec3 nw = scale(wvec, -1.0f);
            const float col[4] = {1.0f, 0.94f, 0.88f, alpha};
            emit_muzzle_quad(add(root, nw), add(root, wvec),
                             add(tip, nw), add(tip, wvec),
                             u0, 0.01f, u1, 0.99f, col,
                             batch->r99_finger, &batch->r99_finger_count, MAX_R99_MUZZLE_FINGER_VERTS);
        }
    }

    /* 2. wpn_mflash_smg_ld_base_FP (0x0a9306a71b54091a):
     *    Apex EFCT: max=4 layered puffs along +X (OP190 local_vel_x 50..300, OP89 offset +1),
     *    OP50 life 0.07..0.10s, OP99 radius 10..13 * OP100 Radius Scale (start=0.20 -> end=0.40),
     *    OP6 alpha 50..100/255, OP4 fade_out_start 0.025..0.05 -> 1.0, OP14 tint (255,255,255)..(254,226,226). */
    if (age < 0.095f) {
        for (unsigned k = 0; k < 3u; ++k) {
            const uint32_t bs = seed ^ ((k + 1u) * 0x45D9F3Bu);
            const float life = 0.064f + 0.026f * muzzle_hash_f(bs ^ 1u);
            if (age >= life)
                continue;
            const float t = age / life;
            const float fade_start = 0.025f + 0.025f * muzzle_hash_f(bs ^ 2u);
            const float fade = t <= fade_start ? 1.0f : powf(1.0f - (t - fade_start) / (1.0f - fade_start), 1.35f);
            const float r_scale = 0.20f + 0.20f * powf(t, 0.70f); /* OP100: 0.20 -> 0.40 */
            const float rad = (10.0f + 3.0f * muzzle_hash_f(bs ^ 3u)) * r_scale * vm_fov_scale * (1.0f - 0.36f * ads);
            const float alpha = ((50.0f + 50.0f * muzzle_hash_f(bs ^ 4u)) / 255.0f) * fade * (1.0f - 0.34f * ads);
            const float v_fwd = (50.0f + 160.0f * muzzle_hash_f(bs ^ 5u)) * vm_fov_scale * (1.0f - 0.35f * ads);
            const float spin = muzzle_hash_f(bs ^ 6u) * TAU;
            const Vec3 center = add(lock_o, scale(lock_x, 0.68f * (1.0f - 0.30f * ads) + v_fwd * age));
            const float cs = cosf(spin) * rad, sn = sinf(spin) * rad;
            const Vec3 ax = add(scale(cam_r_lock, cs), scale(cam_u_lock, sn));
            const Vec3 ay = add(scale(cam_u_lock, cs), scale(cam_r_lock, -sn));
            const Vec3 nax = scale(ax, -1.0f), nay = scale(ay, -1.0f);
            const float mix = muzzle_hash_f(bs ^ 7u);
            const float col[4] = {
                (255.0f - 1.0f * mix) / 255.0f,
                (255.0f - 29.0f * mix) / 255.0f,
                (255.0f - 29.0f * mix) / 255.0f,
                alpha
            };
            emit_muzzle_quad(add(add(center, ay), nax), add(add(center, ay), ax),
                             add(add(center, nay), nax), add(add(center, nay), ax),
                             0.01f, 0.01f, 0.99f, 0.99f, col,
                             batch->r99_base, &batch->r99_base_count, MAX_R99_MUZZLE_BASE_VERTS);
        }
    }

    /* 3. wpn_mflash_smg_ld_sparks_FP (0xfc8e71e0f177ff79):
     *    Apex EFCT: OP50 life 0.025..0.35s (exp 40 -> 95% die <65ms), OP99 radius 0.2..0.1 (exp 8),
     *    OP181 trail 0.02..0.07 (exp 4). Renders as a single faint hairline micro-fleck. */
    if (age < 0.095f) {
        const uint32_t ks = seed ^ 0x9E3779B9u;
        const float r_life = muzzle_hash_f(ks ^ 1u);
        const float life = 0.025f + 0.070f * (r_life * r_life);
        if (age < life) {
            const float t = age / life;
            const float v_fwd = 180.0f + 160.0f * muzzle_hash_f(ks ^ 2u);
            const float v_lat = (muzzle_hash_f(ks ^ 3u) - 0.5f) * 200.0f;
            const float v_up  = (muzzle_hash_f(ks ^ 4u) - 0.45f) * 140.0f;
            Vec3 v0 = add(pvel, add(scale(shot_x, v_fwd), add(scale(shot_z, v_lat), scale(shot_y, v_up))));
            const float g = -480.0f;
            Vec3 pos = add(add(shot_o, scale(shot_x, 0.35f)), scale(v0, age));
            pos.z += 0.5f * g * age * age;
            Vec3 vel = v0;
            vel.z += g * age;
            const float speed = sqrtf(dot(vel, vel));
            if (speed >= 1.0f) {
                const Vec3 vdir = scale(vel, 1.0f / speed);
                const Vec3 to_cam = unit(add(vec3(in->cam_origin), scale(pos, -1.0f)), scale(shot_x, -1.0f));
                const Vec3 side = unit(cross(vdir, to_cam), shot_y);
                const float hw = (0.018f + 0.008f * muzzle_hash_f(ks ^ 5u)) * (1.0f - 0.30f * ads);
                const float hl = clamp(speed * (0.0016f + 0.0012f * muzzle_hash_f(ks ^ 6u)), 0.16f, 0.55f) *
                                 (1.0f - 0.35f * t);
                const Vec3 head = add(pos, scale(vdir, hl));
                const Vec3 tail = add(pos, scale(vdir, -hl));
                const Vec3 sw = scale(side, hw), nsw = scale(sw, -1.0f);
                const float mix = muzzle_hash_f(ks ^ 7u);
                const float alpha = (0.22f + 0.12f * muzzle_hash_f(ks ^ 8u)) * (1.0f - t) * (1.0f - t) *
                                    (1.0f - 0.45f * ads);
                const float col[4] = {1.0f, 0.94f, 0.80f + 0.16f * mix, alpha};
                emit_muzzle_quad(add(tail, nsw), add(tail, sw),
                                 add(head, nsw), add(head, sw),
                                 0.25f, 0.02f, 0.75f, 0.98f, col,
                                 batch->r99_spark, &batch->r99_spark_count, MAX_R99_MUZZLE_SPARK_VERTS);
            }
        }
    }

    /* 4. wpn_mflash_smg_ld_smoke_FP (0x8ee1576e48305078):
     *    Apex EFCT: OP50 life 0.2..0.4s, OP6 alpha 25..40/255 * OP33 curve (interval_end 0.60 -> 0.06..0.095),
     *    OP99 radius 15 * OP33 curve * vm_fov_scale -> compact soft wisp. */
    const float smoke_life = 0.22f + 0.12f * muzzle_hash_f(seed ^ 0x71u);
    if (age < smoke_life) {
        const float t = age / smoke_life;
        const float drag = 6.0f;
        const float travel = (1.0f - expf(-drag * age)) / drag;
        const float v_fwd = (20.0f + 20.0f * muzzle_hash_f(seed ^ 0x72u)) * vm_fov_scale;
        const float v_up  = (14.0f + 12.0f * muzzle_hash_f(seed ^ 0x73u)) * vm_fov_scale;
        const float v_lat = (muzzle_hash_f(seed ^ 0x74u) - 0.5f) * 20.0f * vm_fov_scale;
        const Vec3 sv = add(scale(pvel, 0.55f),
                            add(scale(shot_x, v_fwd), add(scale(shot_y, v_up), scale(shot_z, v_lat))));
        Vec3 pos = add(add(shot_o, scale(shot_x, 0.55f)), scale(sv, travel));
        pos.z += 9.0f * age;
        const float a_curve = t < 0.12f ? (t / 0.12f) : powf(1.0f - (t - 0.12f) / 0.88f, 1.85f);
        const float alpha = ((25.0f + 15.0f * muzzle_hash_f(seed ^ 0x75u)) / 255.0f) * 0.60f * a_curve *
                            (1.0f - 0.55f * ads);
        const float r_curve = 0.23f + 0.77f * powf(t, 0.60f);
        const float rad = (2.30f + 0.65f * muzzle_hash_f(seed ^ 0x76u)) * r_curve * (1.0f - 0.30f * ads);
        const float spin = muzzle_hash_f(seed ^ 0x77u) * TAU + (muzzle_hash_f(seed ^ 0x78u) - 0.5f) * 1.4f * age;
        const Vec3 to_cam = unit(add(vec3(in->cam_origin), scale(pos, -1.0f)), scale(shot_x, -1.0f));
        const Vec3 up_h = fabsf(to_cam.z) < 0.92f ? (Vec3){0.0f, 0.0f, 1.0f} : (Vec3){0.0f, 1.0f, 0.0f};
        const Vec3 cr = unit(cross(up_h, to_cam), shot_z);
        const Vec3 cu = cross(to_cam, cr);
        const float cs = cosf(spin) * rad, sn = sinf(spin) * rad;
        const Vec3 ax = add(scale(cr, cs), scale(cu, sn));
        const Vec3 ay = add(scale(cu, cs), scale(cr, -sn));
        const Vec3 nax = scale(ax, -1.0f), nay = scale(ay, -1.0f);
        const unsigned tile = (seed >> 2) & 3u;
        const float tx = (float)(tile & 1u) * 0.5f, ty = (float)(tile >> 1u) * 0.5f;
        const float shade = (158.0f + 44.0f * muzzle_hash_f(seed ^ 0x79u)) / 255.0f;
        const float col[4] = {shade, shade, shade * 1.02f, alpha};
        emit_muzzle_quad(add(add(pos, ay), nax), add(add(pos, ay), ax),
                         add(add(pos, nay), nax), add(add(pos, nay), ax),
                         tx + 0.01f, ty + 0.01f, tx + 0.49f, ty + 0.49f, col,
                         batch->r99_smoke, &batch->r99_smoke_count, MAX_R99_MUZZLE_SMOKE_VERTS);
    }
}

void vfx_sim_build_r99_muzzle(const VfxSimInput *input, VfxSimBatch *batch)
{
    batch->glow_count = batch->plume_count = batch->ribbon_count = batch->fork_count = 0;
    batch->shell_count = batch->drift_count = 0;
    batch->muzzle_core_count = batch->muzzle_cloud_count = batch->muzzle_jet_count = 0;
    batch->r99_smoke_count = batch->r99_base_count = batch->r99_finger_count = batch->r99_spark_count = 0;
    if (!input || !isfinite(input->ads_eased))
        return;
    Port live = {0};
    const Port *live_ptr = (input->muzzle_pose.valid && read_port(&input->muzzle_pose, 0, &live)) ? &live : NULL;
    if (input->r99_muzzle_count > 0) {
        const unsigned count = input->r99_muzzle_count > R99_MUZZLE_SHOT_MAX ? R99_MUZZLE_SHOT_MAX : input->r99_muzzle_count;
        for (unsigned i = 0; i < count; ++i)
            build_r99_muzzle_shot(input, live_ptr, &input->r99_muzzle_shots[i], batch);
    } else if (input->muzzle_active && live_ptr && isfinite(input->muzzle_age) &&
               input->muzzle_age >= 0.0f && input->muzzle_age < 0.40f) {
        R99MuzzleShot fallback = {
            .age = input->muzzle_age,
            .origin = {live.origin.x, live.origin.y, live.origin.z},
            .x = {live.x.x, live.x.y, live.x.z},
            .y = {live.y.x, live.y.y, live.y.z},
            .z = {live.z.x, live.z.y, live.z.z},
            .seed = input->muzzle_seed,
        };
        build_r99_muzzle_shot(input, live_ptr, &fallback, batch);
    }
}

void vfx_sim_build(const VfxSimInput *input, VfxSimBatch *batch)
{
    vfx_sim_build_indexed(input, batch, NULL, NULL);
}

void vfx_sim_build_indexed(const VfxSimInput *input, VfxSimBatch *batch,
                           const VfxShellLayout layouts[2], unsigned *shell_mode)
{
    batch->glow_count = batch->plume_count = batch->ribbon_count = batch->fork_count = 0;
    batch->shell_count = batch->drift_count = 0;
    batch->muzzle_core_count = batch->muzzle_cloud_count = batch->muzzle_jet_count = 0;
    batch->r99_smoke_count = batch->r99_base_count = batch->r99_finger_count = batch->r99_spark_count = 0;
    if (input->stage > 3 || !isfinite(input->time_sec) || !isfinite(input->ads_eased))
        return;
    VfxSimInput bounded = *input;
    bounded.time_sec = fmodf(input->time_sec, 4096.0f);
    const VfxSimInput *in = &bounded;
    const uint8_t *glow = vfx_palette(in)->glow;
    const unsigned stage = in->stage;
    const bool bursting = in->burst_active && in->burst_age >= 0.0f && in->burst_age < 1.35f;
    static const float glow_alpha[] = {0.16f, 0.34f, 0.56f, 0.74f};
    static const float large_radius[] = {0.72f, 0.78f, 0.86f, 0.94f};
    static const float small_radius[] = {0.36f, 0.40f, 0.44f, 0.48f};
    static const float glow_uv[] = {0, 0, 1, 1};
    const float dim = 1.0f - 0.65f * clamp(in->ads_eased, 0, 1);
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i) {
        Port p;
        if (!read_port(&in->attachments[i], i, &p))
            continue;
        if (bursting && i < 6)
            plumes(in, batch, p, i);
        if (bursting && i < 6) {
            float age;
            uint32_t seed;
            if (kill_surge(in->burst_age, i, &age, &seed)) {
                emit_arc(in, batch, p, i, ARC_KILL_01, seed, age);
                kill_forks(in, batch, p, i, age, seed);
            }
        }
        if (i >= 4 && i < 6 && stage < 2)
            continue;
        const bool top = i >= 6;
        const float wave = sinf(in->time_sec * 2.6f + p.phase * TAU);
        const unsigned first = batch->glow_count;
        const float radius = top ? small_radius[stage] : large_radius[stage];
        port_quad(p, -0.20f, radius, glow_uv, in->ads_eased, top ? 0.65f : 1.0f,
                  glow_alpha[stage] * dim * (0.94f + 0.06f * wave),
                  batch->glow, &batch->glow_count, MAX_GLOW_VERTS);
        for (unsigned j = first; j < batch->glow_count; ++j) {
            for (unsigned c = 0; c < 3; ++c)
                batch->glow[j].col[c] = glow[c] / 255.0f;
        }
        if (bursting && in->burst_age < 0.95f)
            continue;
        if (stage >= 1 && !top)
            idle_arc_schedule(in, batch, p, i, ARC_LOOP_02, 1.2f, 1.8f, 1u);
        if (stage == 3 && i < 4)
            idle_arc_schedule(in, batch, p, i, ARC_LOOP_01, 1.2f, 1.6f, 2u);
        if (stage == 3 && top)
            idle_arc_schedule(in, batch, p, i, ARC_LOOP_SM, 0.5f, 1.8f, 3u);
    }
    build_vent_shell(in, batch, layouts, shell_mode);
    build_drift(in, batch);
    build_muzzle_flash(in, batch, 1.0f, 1.0f);
}
