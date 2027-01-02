#include "vfx_sim.h"
#include "vfx_vent_shell_mesh.h"
#include "fl_shell_edges.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#define TAU 6.28318530718f
#define PI (0.5f * TAU)
enum { ARC_POINTS = 8, ROPE_SEGMENTS = (ARC_POINTS - 1) * 2, PLUME_EMISSIONS = 25 };
static const float surge_duration = 1.0f;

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
#include "flatline_art.h"

const VfxPalette *vfx_palette(const VfxSimInput *in)
{
    const FlatlineArt *art = flatline_art(in);
    return in->stage == 3 ? art->max : art->normal;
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

static float hash_u32(uint32_t seed)
{
    seed ^= seed >> 16;
    seed *= 0x85ebca6bu;
    seed ^= seed >> 13;
    seed *= 0xc2b2ae35u;
    seed ^= seed >> 16;
    return (float)(seed >> 8) * (1.0f / 16777216.0f);
}

static bool plain_fx(const VfxSimInput *in)
{
    return flatline_art(in)->plain;
}

// OP160: shuffle the previous permutation, not three independent draws.
// Replay from the event seed so skipped frames and expired particles cannot change the order.
static void shuffle_plume(unsigned order[3], uint32_t seed)
{
    for (unsigned n=3; n>1; --n) {
        unsigned j=(unsigned)(hash_u32(seed+(3u-n)*3u)*n);
        if (j>=n) j=n-1;
        unsigned tmp=order[n-1];
        order[n-1]=order[j];
        order[j]=tmp;
    }
}

// EABA390ACD1109C0: looping [0,1], fixed [0], fixed [1].
// Material mode 4: OP143 indexes (system time - birth) * rate.
// All three 1P systems have rate zero; use the first frame of each sequence.
static unsigned plume_tile(unsigned sequence)
{
    return sequence == 2u;
}

static void plumes(const VfxSimInput *in, VfxSimBatch *batch, Port p, unsigned index)
{
    const float age = in->burst_age;
    if (age <= 0 || age >= .63f) return;
    const VfxPalette *palette = vfx_palette(in);
    const float ads = clamp(in->ads_eased, 0, 1);
    const float energy = in->burst_is_levelup ? .40f : .33f;
    const float offset = flatline_art(in)->plume_offset;
    const uint32_t stream = (index+1u)*0x9e3779b9u ^ in->arc_event*0x85ebca6bu;
    unsigned order[3]={0,1,2};
    for (unsigned k=0; k<PLUME_EMISSIONS; ++k) {
        const float elapsed = age - k*.020f;
        if (elapsed <= 0) break;
        const uint32_t seed = stream + 7u*k;
        if (k%3u==0) shuffle_plume(order,seed+3u);
        const float u = hash_u32(seed), u2 = u*u;
        const float life = .12f + .03f*u2*u2*u;
        if (elapsed >= life) continue;
        const float alpha = fminf(1, (1-elapsed/life)/(1-.378764f));
        const float theta = TAU*hash_u32(seed+1);
        const float a = .6f*cosf(theta), b = .6f*sinf(theta);
        const Vec3 root = (index & 1u) ? point(p,offset,b,-a) : point(p,offset,-a,-b);
        // Current position anchors the strip. Its historical endpoint lies
        // opposite the signed velocity (-2 X); only direction survives clamping.
        const Vec3 tip = add(root,scale(p.x,5));
        const Vec3 side = unit(cross(p.x,to_camera(in,root)),p.y);
        // OP99 is the full strip width, not the displacement of each rail.
        const float width = .5f+.5f*hash_u32(seed+2);
        const Vec3 w = scale(side,.5f*width);
        const float tile = .5f*(float)plume_tile(order[k%3u]);
        const float mix = hash_u32(seed+4), phase = hash_u32(seed+5);
        VfxVertex corners[4];
        for (unsigned j=0; j<4; ++j) {
            const Vec3 v = add(j<2 ? root : tip,scale(w,(j&1) ? 1 : -1));
            corners[j] = vertex(v,tile+((j&1) ? .499f : .001f),j<2 ? 0 : 1,
                                phase,ads,energy,0,alpha);
            for (unsigned c=0;c<3;++c)
                corners[j].col[c]=(palette->plume[c]+(palette->plume_end[c]-palette->plume[c])*mix)/255.f;
        }
        quad(batch->plume,&batch->plume_count,MAX_PLUME_VERTS,
             corners[0],corners[1],corners[2],corners[3]);
    }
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
        {0, 0}, {0.033281f, 1}, {0.128368f, 1}, {0.179081f, 0.142523f},
        {0.383518f, 0.056075f}, {1, 0}
    };
    return sample_curve(u, keys, sizeof(keys) / sizeof(keys[0]));
}

static float fork_alpha_curve(float u)
{
    static const AlphaKey keys[] = {
        {0, 0}, {0.023772f, 0.990654f}, {0.144216f, 0.532710f},
        {0.488114f, 0.170561f}, {1, 0.002336f}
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

// Centripetal Hermite segment. Width is constant across a generation,
// so the fourth component of each control-point difference is zero.
static Vec3 sub3(Vec3 a, Vec3 b) { return add(a, scale(b,-1)); }
static float knot(Vec3 d) { return sqrtf(sqrtf(dot(d,d))) + .001f; }

static void emit_apex_rope(const VfxSimInput *in, VfxSimBatch *batch, Port p,
                           const Vec3 pts[ARC_POINTS], uint32_t seed, float half_w,
                           float energy, float alpha, float alpha2, float v_scale, float clock)
{
    if (batch->ribbon_count > MAX_RIBBON_VERTS - ROPE_SEGMENTS * 12) return;
    VfxVertex rail[ROPE_SEGMENTS+1][3];
    const float phase = hash_u32(seed+19u);
    const float mirror = hash_u32(seed+20u)<.5f?-1.f:1.f;
    const float start = clock*.2f + phase*(1000.f/512.f);
    float v = start-floorf(start);
    for (unsigned j=0; j+1<ARC_POINTS; ++j) {
        Vec3 a=pts[j], b=pts[j+1];
        Vec3 prev=sub3(a,pts[j?j-1:0]), d=sub3(b,a);
        Vec3 next=sub3(pts[j+2<ARC_POINTS?j+2:j+1],b);
        float h=knot(d), l=knot(prev), r=knot(next);
        Vec3 m=add(d,scale(sub3(scale(prev,1/l),scale(add(prev,d),1/(l+h))),h));
        Vec3 n=add(d,scale(sub3(scale(next,1/r),scale(add(next,d),1/(r+h))),h));
        Vec3 q=sub3(scale(d,3),add(scale(m,2),n));
        Vec3 c=sub3(add(m,n),scale(d,2));
        float dv=sqrtf(dot(d,d))*v_scale;
        for (unsigned k=0; k<(j+2==ARC_POINTS?3u:2u); ++k) {
            unsigned i=2*j+k;
            float t=.5f*k;
            Vec3 pos=add(a,scale(add(m,scale(add(q,scale(c,t)),t)),t));
            Vec3 tangent=add(m,scale(add(scale(q,2),scale(c,3*t)),t));
            Vec3 accel=add(scale(q,2),scale(c,6*t));
            Vec3 normal=cross(scale(to_camera(in,pos),-1),tangent);
            Vec3 side=unit(normal,p.y);
            float curvature=dot(accel,side);
            float opacity=alpha*fminf(1.f,.25f*(i<7?i:ROPE_SEGMENTS-i));
            for (int lane=-1; lane<=1; ++lane) {
                float offset=lane*half_w;
                // Keep the inner edge inside the projected radius of curvature.
                // Crop U with the edge rather than stretching the texture.
                if (offset*curvature>0.925f*dot(normal,normal))
                    offset=.925f*dot(normal,normal)/curvature;
                float u=.5f+.5f*offset/half_w;
                rail[i][lane+1]=electric_color(in,vertex(add(pos,scale(side,offset)),
                    u,v+t*dv,phase,alpha2,energy,0,opacity));
                // Direct SDR keeps B15's separate sampling convention.
                rail[i][lane+1].uv[2]=mirror;
                rail[i][lane+1].uv[3]=(float)i/ROPE_SEGMENTS;
            }
        }
        v+=dv;
    }
    for (unsigned i=0; i<ROPE_SEGMENTS; ++i)
        for (unsigned k=0; k<2; ++k)
            quad(batch->ribbon,&batch->ribbon_count,MAX_RIBBON_VERTS,
                 rail[i][k],rail[i][k+1],rail[i+1][k],rail[i+1][k+1]);
}

// Ring axes from the local port frames. On the left, model Y maps to -Z
// and model Z to Y. Keep the signed basis separate from the fork billboards.
static void emit_arc(const VfxSimInput *in, VfxSimBatch *batch, Port p, unsigned index,
                     ArcKind kind, uint32_t seed, float age)
{
    const bool kill = kind == ARC_KILL_01;
    if (age <= 0 || age >= 0.7f) return;
    const float alpha = rope_alpha_curve(age / 0.7f) * electric_dim(in);
    const float t = age / (kill ? 1.0f : 2.0f);
    const float peak = 0.187005f;
    const float pulse = t < peak ? t / peak : (1.0f - t) / (1.0f - peak);
    const float width = (kill ? 1.0f : 0.5f)
                      * (0.30f + (kill ? 0.70f : 1.20f) * pulse);
    const float energy = kill ? 2.85f : kind == ARC_LOOP_01 ? 2.35f :
                         kind == ARC_LOOP_SM ? 2.40f : 2.45f;
    const bool left = index < 6 && !(index & 1u);
    const Vec3 y = left ? scale(p.z, -1) : p.y, z = left ? p.y : p.z;
    Vec3 a, b;
    switch (kind) {
    case ARC_LOOP_01: a = scale(z, -1); b = y; break;
    case ARC_LOOP_02: a = z; b = scale(p.x, -1); break;
    case ARC_LOOP_SM: a = scale(p.x, -0.5f); b = scale(y, 0.5f); break;
    default: a = scale(p.x, -1); b = z; break;
    }
    const Vec3 center = add(p.origin, scale(p.x, kind == ARC_LOOP_01 || kind == ARC_LOOP_02 ? -0.5f : 0));
    Vec3 pts[ARC_POINTS];
    for (unsigned i = 0; i < ARC_POINTS; ++i) {
        const float theta = (i + 1) * (TAU / ARC_POINTS);
        Vec3 v = add(center, add(scale(a, cosf(theta)), scale(b, sinf(theta))));
        if (!kill) {
            const uint32_t k = seed + 30u + i * 3u;
            v = add(v, scale(p.x, 0.4f * (hash_u32(k) - 0.5f)));
            v = add(v, scale(y, 0.4f * (hash_u32(k + 1) - 0.5f)));
            v = add(v, scale(z, 0.4f * (hash_u32(k + 2) - 0.5f)));
        }
        pts[i] = v;
    }
    emit_apex_rope(in,batch,p,pts,seed,width,energy,alpha,
                   rope_alpha_curve(age/.3f),kill?.2f:.3f,kill?in->burst_age:in->time_sec);
}

// Random access to a jittered clock. Each 64-interval block permutes all
// strata once, so the sum is known without replaying elapsed game time.
// The permutation changes each block; repeated views never advance a clock.
static void idle_arc_schedule(const VfxSimInput *in, VfxSimBatch *batch, Port p,
                              unsigned index, ArcKind kind)
{
    const uint32_t stream = (index * 4u + (uint32_t)kind + 1u) * 0x9e3779b9u;
    const float a = kind == ARC_LOOP_01 ? 1.6f : kind == ARC_LOOP_02 ? 1.2f :
                    flatline_art(in)->arc_offset;
    const float b = kind == ARC_LOOP_01 ? 1.2f : 1.8f;
    const double span = 32.0 * ((double)a + b);
    const double time = in->time_sec + a * hash_u32(stream);
    const int block = (int)floor(time / span);
    double age = time - block * span;
    const uint32_t key = stream + (uint32_t)block * 0x85ebca6bu;
    const unsigned salt = (unsigned)(hash_u32(key + 1u) * 65536.0f);
    unsigned i = 0;
    for (; i < 63; ++i) {
        unsigned bin = (i ^ salt) & 63u;
        bin = ((bin ^ (bin >> 3)) * 29u + (salt >> 6)) & 63u;
        bin ^= bin >> 2;
        const double dt = a + ((double)b - a) * ((bin + 0.5) / 64.0);
        if (age <= dt) break;
        age -= dt;
    }
    emit_arc(in, batch, p, index, kind, key + i * 0x1000193u, (float)age);
}

static void strike_arc(const VfxSimInput *in, VfxSimBatch *batch, Port p,
                       unsigned index, uint32_t seed)
{
    float age = in->burst_age;
    seed ^= in->arc_event * 0x85ebca6bu;
    // Within the existing 1 s event window there can be at most three restarts.
    for (unsigned i = 0; i < 3; ++i) {
        const float dt = 0.30f + 0.20f * hash_u32(seed + 11u);
        if (age <= dt) break;
        age -= dt;
        seed += 0x1000193u;
    }
    emit_arc(in, batch, p, index, ARC_KILL_01, seed, age);
}

static void kill_forks(const VfxSimInput *in, VfxSimBatch *batch, Port p, unsigned index,
                       float age, uint32_t surge_seed)
{
    Vec3 up, fwd;
    port_axes(p, index, &up, &fwd);
    // Approximate OP24 noise deterministically. Re-evaluation never advances the clock.
    float next = 0;
    for (unsigned k = 0; k < 20 && next < surge_duration && next < age; ++k) {
        const uint32_t seed = surge_seed + 0x42c66047u + k * 0x9e3779b9u;
        const float birth = next;
        next += 1.0f / (10.0f + 10.0f * hash_u32(seed + 1u));
        const float life = 0.20f + 0.10f * hash_u32(seed);
        const float elapsed = age - birth;
        if (elapsed <= 0.0f || elapsed >= life)
            continue;
        // 1901166BF280D1A7: sequence 0 loops all four tiles, but OP160 selects only 1..3.
        static const unsigned fork_tiles[]={0,1,2};
        const unsigned pick=(unsigned)(hash_u32(seed + 2u)*3.0f);
        const unsigned frame=fork_tiles[pick<3 ? pick : 2];
        const float u = 0.5f * (frame % 2), v = 0.5f * (frame / 2);
        const float uv[4] = {u + 0.015f, v + 0.015f, u + 0.485f, v + 0.485f};
        const float angle = TAU * hash_u32(seed + 3u);
        const float distance = .10f * hash_u32(seed + 4u);
        const float x = distance * (2*hash_u32(seed + 5u)-1);
        const float radius = 1.0f;
        const float spin = TAU * hash_u32(seed + 6u);
        const float radial = sqrtf(fmaxf(0, distance*distance-x*x));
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

float vfx_shell_base_energy(const VfxSimInput *in)
{
    return in->stage < 4 ? flatline_art(in)->energy[in->stage] : 0.f;
}

static void build_vent_shell(const VfxSimInput *in, VfxSimBatch *batch,
                             const VfxShellLayout layouts[2], unsigned *shell_mode)
{
    Port base;
    if (!read_port(&in->base_pose, 0, &base))
        return;
    _Static_assert((int)VFX_SHELL_INDEX_COUNT == (int)MAX_SHELL_VERTS, "Shell triangle-list capacity");
    const float shell_age = in->burst_age - .10f;
    const bool burst = in->burst_active && shell_age >= 0 && shell_age < .50f &&
                       (!plain_fx(in) || in->stage == 3);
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
        {shell_stage2, sizeof(shell_stage2) / sizeof(*shell_stage2), 2.0f, 0.4f},
        {shell_stage3, sizeof(shell_stage3) / sizeof(*shell_stage3), 0.50f, 0.5f},
    };
    const unsigned stage = in->stage;
    float flicker = 1.0f;
    if (stage) {
        const bool short_cycle = plain_fx(in) && stage == 2;
        const float period = short_cycle ? .50f : graphs[stage].period;
        const float phase = fmodf(fmaxf(0,in->time_sec-.10f),period) / period;
        const float minimum = short_cycle ? .50f : graphs[stage].minimum;
        flicker = minimum + (1.0f - minimum) *
                  sample_curve(phase, graphs[stage].keys, graphs[stage].count);
    }
    const float pulse = burst ? sample_curve(shell_age / 0.50f, shell_kill,
                                             sizeof(shell_kill) / sizeof(*shell_kill)) : 0;
    const VfxPalette *palette = vfx_palette(in);
    float tint[3];
    for (unsigned c = 0; c < 3; ++c)
        tint[c] = (palette->shell[c] + (palette->shell_kill[c] - palette->shell[c]) * pulse) / 255.0f;
    const float ads = clamp(in->ads_eased, 0, 1);
    const float alpha = flicker * (1.0f - 0.19f * ads);
    const float energy = vfx_shell_base_energy(in) + flatline_art(in)->surge * pulse;

    VfxVertex expanded_source[VFX_SHELL_VERT_COUNT];
    const VfxShellLayout *layout = layouts ? &layouts[fast] : NULL;
    VfxVertex *transformed = layout ? batch->shell : expanded_source;
    const unsigned count = layout ? layout->vertices : VFX_SHELL_VERT_COUNT;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned source = layout ? layout->source[i] : i;
        const VfxShellVert *v = &mesh[source];
        const Vec3 world_p = add(base.origin, rotate(base, vec3(v->pos)));
        const Vec3 world_n = rotate(base, vec3(v->nrm));
        // Interpolate signed N.V for the HDR silhouette. Keep SDR facing unchanged.
        const float signed_nv = dot(world_n, to_camera(in, world_p));
        const float nv = fabsf(signed_nv);
        const float facing = clamp(nv, 0, 1);
        transformed[i] = (VfxVertex){{world_p.x, world_p.y, world_p.z}, {v->uv[0], v->uv[1], signed_nv, (float)shell_interior[fast][source]},
                                     {facing, ads, energy, fast}, {tint[0], tint[1], tint[2], v->alpha * alpha}};
    }
    if (layout) {
        *shell_mode = fast;
        batch->shell_count = count;
        return;
    }
    for (unsigned i = 0; i < VFX_SHELL_INDEX_COUNT; i += 3) {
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
    static const float glow_large[] = {40,20,20,20}, glow_small[] = {20,10,10,20};
    static const float glow_uv[] = {0, 0, 1, 1};
    const float dim = 1.0f - 0.65f * clamp(in->ads_eased, 0, 1);
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i) {
        Port p;
        if (!read_port(&in->attachments[i], i, &p))
            continue;
        if (bursting && i < 6) {
            plumes(in, batch, p, i);
            const uint32_t seed = 0xb76445d9u + i * 0x9e3779b9u + 0x1000193u;
            if (in->burst_age < surge_duration)
                strike_arc(in, batch, p, i, seed);
            if (in->burst_age < surge_duration + 0.30f)
                kill_forks(in, batch, p, i, in->burst_age, seed);
        }
        if (i >= 4 && i < 6 && stage < 2)
            continue;
        const bool top = i >= 6;
        enum { LEFT_HEX_04 = 4, RIGHT_HEX_04 = 5, RIGHT_TOP_01 = 7 };
        // At full evolution the forward caps already have an emissive shell.
        // Only the camera-facing halo spills beyond them; keep the arc schedule.
        const bool front_cap = i == LEFT_HEX_04 || i == RIGHT_HEX_04;
        if (!(front_cap && stage == 3)) {
            const unsigned first = batch->glow_count;
            const float opacity = !top ? glow_large[stage] :
                                  (stage == 3 && i == RIGHT_TOP_01 ? 10 : glow_small[stage]);
            billboard(in,p,p.origin,2.0f,TAU*hash_u32(i+1u),glow_uv,in->ads_eased,1.0f,
                      opacity * dim / 255.0f,false,batch->glow,&batch->glow_count,MAX_GLOW_VERTS);
            for (unsigned j = first; j < batch->glow_count; ++j) {
                for (unsigned c = 0; c < 3; ++c)
                    batch->glow[j].col[c] = glow[c] / 255.0f;
            }
        }
        if (bursting && in->burst_age < surge_duration)
            continue;
        if (stage >= 1 && !top)
            idle_arc_schedule(in, batch, p, i, ARC_LOOP_02);
        if (stage == 3 && i < 4)
            idle_arc_schedule(in, batch, p, i, ARC_LOOP_01);
        // FX_R_TOP_01 stays on SM_glow_2 (no loop_sm child) in all four skins.
        if (stage == 3 && top && i != RIGHT_TOP_01)
            idle_arc_schedule(in, batch, p, i, ARC_LOOP_SM);
    }
    build_vent_shell(in, batch, layouts, shell_mode);
    build_drift(in, batch);
    build_muzzle_flash(in, batch, 1.0f, 1.0f);
}
