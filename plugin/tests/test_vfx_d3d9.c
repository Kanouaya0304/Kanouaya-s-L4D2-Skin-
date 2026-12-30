#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>

#include "ads_state.h"
#include "sdk_offsets.h"
#include "vfx_d3d9.h"
#include "pbr_surfaces.h"
#ifndef R99_AMMO_TEST
#include "shell_eject_assets.h"
#endif
#include "vfx_textures_dds.h"
#include "vfx_muzzle_assets.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void finite_vertices(const VfxVertex *vertices, unsigned count, unsigned capacity)
{
    assert(count <= capacity && count % 3 == 0);
    for (unsigned i = 0; i < count; ++i) {
        const VfxVertex *v = &vertices[i];
        for (unsigned j = 0; j < 3; ++j)
            assert(isfinite(v->pos[j]));
        for (unsigned j = 0; j < 4; ++j)
            assert(isfinite(v->uv[j]) && isfinite(v->parm[j]) && isfinite(v->col[j]));
    }
}

#ifndef VFX_D3D9_MOCK_ONLY
static VfxSimBatch geom;

static void attach(VfxSimInput *in, unsigned i)
{
    // Local +X points along world +Y. Each port has a distinct world origin.
    const float mat[3][4] = {{0, -1, 0, (float)i * 2}, {1, 0, 0, 10}, {0, 0, 1, 2}};
    in->attachments[i].valid = true;
    memcpy(in->attachments[i].mat, mat, sizeof(mat));
}

static float midpoint(const VfxVertex *verts, unsigned a, unsigned b, unsigned axis)
{
    return (verts[a].pos[axis] + verts[b].pos[axis]) * 0.5f;
}

static float half_width(const VfxVertex *a, const VfxVertex *b)
{
    const float x = a->pos[0] - b->pos[0], y = a->pos[1] - b->pos[1], z = a->pos[2] - b->pos[2];
    return 0.5f * sqrtf(x * x + y * y + z * z);
}

static unsigned check_plume_quad(const VfxVertex *v, unsigned port, float energy,
                                 float ads, float half_w, float ease, float coast)
{
    const float length_expected = 0.24f + 2.64f * ease + 0.08f * coast;
    const float root_x = midpoint(v, 0, 1, 0), root_y = midpoint(v, 0, 1, 1);
    const float root_z = midpoint(v, 0, 1, 2);
    const float dx = midpoint(v, 2, 5, 0) - root_x;
    const float dy = midpoint(v, 2, 5, 1) - root_y;
    const float dz = midpoint(v, 2, 5, 2) - root_z;
    const float length = sqrtf(dx * dx + dy * dy + dz * dz);
    const bool front = port >= 4;
    const bool right_side = (port & 1u) != 0;
    const float minor_r = front ? 0.88f : 0.72f;
    const float major_r = front ? 1.02f : 0.81f;
    const float rim_y = right_side ? major_r : minor_r;
    const float rim_z = right_side ? minor_r : major_r;
    // Local +Y maps to world -X in attach().
    const float rim_x_normalized = (port * 2.0f - root_x) / rim_y;
    const float rim_z_normalized = (root_z - 2.0f) / rim_z;
    assert(fabsf(root_y - 9.70f) < 1e-5f);
    assert(fabsf(rim_x_normalized * rim_x_normalized +
                 rim_z_normalized * rim_z_normalized - 1.0f) < 1e-4f);
    assert(fabsf(length - length_expected) < 1e-4f);
    const float flare = 0.18f;
    assert(fabsf(dy - length / sqrtf(1.0f + flare * flare)) < 1e-5f);
    assert(fabsf(dx + dy * flare * rim_x_normalized) < 1e-5f);
    assert(fabsf(dz - dy * flare * rim_z_normalized) < 1e-5f);
    // World tangent under attach(): -rim_y*sin(theta) along local +Y maps to +X.
    const float tx = rim_y * rim_z_normalized, tz = rim_z * rim_x_normalized;
    const float norm = sqrtf(tx * tx + tz * tz);
    const float tip_w = (1.0f + 0.52f * ease + 0.02f * coast) * half_w;
    assert(fabsf(half_width(v, v + 1) - half_w) < 1e-5f);
    assert(half_w >= (front ? 0.64f : 0.56f) - 1e-5f);
    assert(half_w <= (front ? 0.82f : 0.72f) + 1e-5f);
    assert(fabsf(half_width(v + 2, v + 5) - tip_w) < 1e-5f);

    const unsigned frame = v[0].uv[0] > 0.5f;
    const float tile = frame * 0.5f;
    const float u[] = {tile + 0.001f, tile + 0.499f, tile + 0.001f,
                       tile + 0.001f, tile + 0.499f, tile + 0.499f};
    const float along[] = {0, 0, 1, 1, 0, 1};
    for (unsigned j = 0; j < 6; ++j) {
        const bool tip = along[j] != 0;
        const float offset = (u[j] == u[0] ? -1.0f : 1.0f) * (tip ? tip_w : half_w);
        assert(fabsf(v[j].pos[0] - (root_x + (tip ? dx : 0)) - offset * tx / norm) < 1e-5f);
        assert(fabsf(v[j].pos[1] - (tip ? root_y + dy : 9.70f)) < 1e-5f);
        assert(fabsf(v[j].pos[2] - (root_z + (tip ? dz : 0)) - offset * tz / norm) < 1e-5f);
        const float y = (port * 2.0f - v[j].pos[0]) / rim_y;
        const float z = (v[j].pos[2] - 2.0f) / rim_z;
        assert(y * y + z * z >= 1.0f - 1e-4f);
        assert(v[j].uv[0] == u[j] && v[j].uv[1] == along[j]);
        assert(v[j].col[0] >= 174.0f / 255.0f && v[j].col[0] <= 213.0f / 255.0f);
        assert(v[j].col[1] == 125.0f / 255.0f && v[j].col[2] == 1.0f);
        assert(v[j].col[3] > 0 && v[j].col[3] <= 1.0f);
        assert(!memcmp(v[j].col, v[0].col, sizeof(v[0].col)));
        assert(v[j].parm[1] == ads && v[j].parm[2] == energy);
    }
    return frame;
}

static const VfxVertex *find_plume(float phase)
{
    // Phase is stable as a particle's geometry grows and its alpha fades.
    for (unsigned i = 0; i < geom.plume_count; i += 6)
        if (geom.plume[i].parm[0] == phase)
            return geom.plume + i;
    return NULL;
}

static void test_plumes(void)
{
    enum { PLUME_EMISSIONS = 14, PLUME_PORTS = 6 };
    const float spacing = 0.036f, fade_in_end = 0.18f, fade_start = 0.378764f;
    const float fade_out_span = 1.0f - fade_start;
    const float turn = 6.28318530718f;
    unsigned frames = 0;
    for (unsigned port = 0; port < PLUME_PORTS; ++port) {
        const float onset = 0.045f + (float)(port / 2u) * 0.020f + (float)(port & 1u) * 0.008f;
        const bool upgraded = (port & 1u) != 0;
        const float energy = upgraded ? 0.40f : 0.33f;
        const float ads = port == 0 ? 0.0f : 0.65f;
        VfxSimInput in = {.stage = 3, .time_sec = 1.17f, .cam_origin = {-12, 1, 6},
                          .cam_forward = {1, 0, 0}, .burst_active = true, .burst_age = 0.02f,
                          .burst_is_levelup = upgraded, .ads_eased = ads};
        attach(&in, port);
        vfx_sim_build(&in, &geom);
        assert(!geom.plume_count && geom.ribbon_count);

        float deaths[PLUME_EMISSIONS];
        float shortest = 1.0f, longest = 0.0f;
        for (unsigned k = 0; k < PLUME_EMISSIONS; ++k) {
            const float birth = onset + (float)k * spacing;
            in.burst_age = birth;
            vfx_sim_build(&in, &geom);
            unsigned living = 0;
            for (unsigned j = 0; j < k; ++j)
                living += birth < deaths[j];
            assert(geom.plume_count == 6u * living);

            in.burst_age = birth + 0.001f;
            vfx_sim_build(&in, &geom);
            living = 0;
            for (unsigned j = 0; j < k; ++j)
                living += in.burst_age < deaths[j];
            assert(geom.plume_count == 6u * (living + 1));
            const VfxVertex *particle = geom.plume + geom.plume_count - 6;
            const float phase = particle->parm[0];
            assert(particle->col[3] > 0 && particle->col[3] < 0.002f);
            VfxVertex newborn[6];
            memcpy(newborn, particle, sizeof(newborn));

            in.burst_age = birth - 0.001f;
            vfx_sim_build(&in, &geom);
            assert(!find_plume(phase));

            in.burst_age = birth + 0.20f;
            vfx_sim_build(&in, &geom);
            particle = find_plume(phase);
            assert(particle && particle->col[3] > 0 && particle->col[3] < 1.0f);
            // At 200 ms every supported lifetime is on the strictly monotone Hermite fade-out.
            float lo = 0.0f, hi = 1.0f;
            for (unsigned iter = 0; iter < 24; ++iter) {
                const float mid = (lo + hi) * 0.5f;
                if (mid * mid * (3.0f - 2.0f * mid) < particle->col[3])
                    lo = mid;
                else
                    hi = mid;
            }
            const float life = (in.burst_age - birth) / (1.0f - (lo + hi) * 0.5f * fade_out_span);
            assert(life >= 0.23999f && life <= 0.32001f);
            deaths[k] = birth + life;
            shortest = fminf(shortest, life);
            longest = fmaxf(longest, life);

            // The burst clock, not the varying wall clock, drives all six plume vertices.
            VfxVertex steady[6];
            memcpy(steady, particle, sizeof(steady));
            in.time_sec += 0.013f;
            vfx_sim_build(&in, &geom);
            particle = find_plume(phase);
            assert(particle && !memcmp(steady, particle, sizeof(steady)));

            const float t_birth = (birth + 0.001f - birth) / life;
            const float fi_birth = t_birth / fade_in_end;
            assert(fabsf(newborn[0].col[3] - fi_birth * fi_birth * (3.0f - 2.0f * fi_birth)) < 1e-7f);
            const float remain = 1.0f - t_birth / fade_start;
            const float newborn_length = 0.24f + 2.64f * (1.0f - remain * remain);
            assert(newborn_length > 0.24f && newborn_length < 0.30f);
            // Width sample uses salt 2 of the deterministic emission stream.
            uint32_t bits = 0x9e3779b9u + (port * 2u * PLUME_EMISSIONS + k) * 7u + 2u;
            bits ^= bits >> 16;
            bits *= 0x7feb352du;
            bits ^= bits >> 15;
            bits *= 0x846ca68bu;
            bits ^= bits >> 16;
            const float sample = (float)(bits >> 8) / 16777216.0f;
            const float half_w = port >= 4 ? 0.64f + 0.18f * sample : 0.56f + 0.16f * sample;
            const unsigned frame = check_plume_quad(newborn, port, energy, ads, half_w, 1.0f - remain * remain, 0);
            assert(frame == (k & 1u));
            frames |= 1u << frame;

            const bool front = port >= 4;
            const float minor_r = front ? 0.88f : 0.72f;
            const float major_r = front ? 1.02f : 0.81f;
            const float rim_y = (port & 1u) ? major_r : minor_r;
            const float rim_z = (port & 1u) ? minor_r : major_r;
            const float root_ct = (port * 2.0f - midpoint(newborn, 0, 1, 0)) / rim_y;
            const float root_st = (midpoint(newborn, 0, 1, 2) - 2.0f) / rim_z;
            const float turns = atan2f(root_st, root_ct) / turn;
            assert(fabsf(remainderf(turns - ((float)k / 6.0f + (float)port * 0.19f), 1.0f)) <= 0.02501f);

            // Quarter points distinguish Hermite from a linear fade with the same midpoint.
            const struct { float t, alpha; } fade_in[] = {
                {0.045f, 0.15625f}, {0.09f, 0.5f}, {0.135f, 0.84375f}, {fade_in_end, 1.0f}
            };
            for (unsigned j = 0; j < sizeof(fade_in) / sizeof(*fade_in); ++j) {
                in.burst_age = birth + life * fade_in[j].t;
                vfx_sim_build(&in, &geom);
                particle = find_plume(phase);
                assert(particle && fabsf(particle->col[3] - fade_in[j].alpha) < 1e-5f);
            }

            in.burst_age = birth + life * fade_start * 0.5f;
            vfx_sim_build(&in, &geom);
            particle = find_plume(phase);
            assert(particle && particle->col[3] == 1.0f);
            check_plume_quad(particle, port, energy, ads, half_w, 0.75f, 0);

            in.burst_age = birth + life * 0.28f;
            vfx_sim_build(&in, &geom);
            particle = find_plume(phase);
            assert(particle && particle->col[3] == 1.0f);

            in.burst_age = birth + life * fade_start;
            vfx_sim_build(&in, &geom);
            particle = find_plume(phase);
            assert(particle && particle->col[3] == 1.0f);
            check_plume_quad(particle, port, energy, ads, half_w, 1, 0);

            const float fade_out_alpha[] = {0.84375f, 0.5f, 0.15625f};
            for (unsigned j = 0; j < sizeof(fade_out_alpha) / sizeof(*fade_out_alpha); ++j) {
                const float fraction = (j + 1) * 0.25f;
                in.burst_age = birth + life * (fade_start + fraction * fade_out_span);
                vfx_sim_build(&in, &geom);
                particle = find_plume(phase);
                assert(particle && fabsf(particle->col[3] - fade_out_alpha[j]) < 1e-5f);
                check_plume_quad(particle, port, energy, ads, half_w, 1, fraction);
            }

            in.burst_age = birth + life * 0.999f;
            vfx_sim_build(&in, &geom);
            particle = find_plume(phase);
            const float fo_tail = 0.001f / fade_out_span;
            assert(particle && particle->col[3] > 0.0f &&
                   fabsf(particle->col[3] - fo_tail * fo_tail * (3.0f - 2.0f * fo_tail)) < 1e-7f);
            check_plume_quad(particle, port, energy, ads, half_w, 1, 1.0f - fo_tail);
            in.burst_age = deaths[k] + 0.0001f;
            vfx_sim_build(&in, &geom);
            assert(!find_plume(phase));
        }
        assert(longest - shortest > 0.01f);

        const float emission_end = onset + PLUME_EMISSIONS * spacing;
        in.burst_age = emission_end;
        vfx_sim_build(&in, &geom);
        const float birth_axial_len = 0.24f / sqrtf(1.0f + 0.18f * 0.18f);
        assert(geom.plume_count > 6);
        for (unsigned i = 0; i < geom.plume_count; i += 6) {
            const VfxVertex *v = geom.plume + i;
            assert(midpoint(v, 2, 5, 1) - midpoint(v, 0, 1, 1) > birth_axial_len + 1e-5f);
        }
        unsigned previous_count = geom.plume_count, partial_drops = 0;
        for (unsigned ms = 0; ms <= 285; ++ms) {
            in.burst_age = emission_end + (float)ms * 0.001f;
            vfx_sim_build(&in, &geom);
            unsigned living = 0;
            for (unsigned k = 0; k < PLUME_EMISSIONS; ++k)
                living += in.burst_age < deaths[k];
            assert(geom.plume_count == 6u * living && geom.plume_count <= previous_count);
            partial_drops += geom.plume_count > 0 && geom.plume_count < previous_count;
            previous_count = geom.plume_count;
        }
        assert(partial_drops >= 2 && previous_count == 0);
        in.burst_age = onset + (PLUME_EMISSIONS - 1) * spacing + 0.321f;
        vfx_sim_build(&in, &geom);
        assert(!geom.plume_count);
        in.burst_age = onset + 0.85f;
        vfx_sim_build(&in, &geom);
        assert(!geom.plume_count);
    }
    assert(frames == 3);

    VfxSimInput in = {.stage = 3, .time_sec = 1.17f, .cam_origin = {-12, 1, 6},
                      .cam_forward = {1, 0, 0}, .burst_active = true, .burst_age = 0.160f};
    for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port)
        attach(&in, port);
    const unsigned expected[] = {4, 3, 3, 3, 3, 2};
    const float ads_samples[] = {-0.25f, 0.65f, 1.25f};
    const float ads_clamped[] = {0.0f, 0.65f, 1.0f};
    for (unsigned a = 0; a < sizeof(ads_samples) / sizeof(*ads_samples); ++a) {
        in.ads_eased = ads_samples[a];
        vfx_sim_build(&in, &geom);
        assert(geom.plume_count == 18 * 6);
        unsigned i = 0;
        for (unsigned port = 0; port < PLUME_PORTS; ++port) {
            for (unsigned k = 0; k < expected[port]; ++k, i += 6) {
                const VfxVertex *particle = geom.plume + i;
                assert(fabsf(midpoint(particle, 0, 1, 0) - port * 2.0f) <= 1.02001f);
                assert((particle[0].uv[0] > 0.5f) == ((k & 1u) != 0));
                for (unsigned j = 0; j < 6; ++j)
                    assert(particle[j].parm[1] == ads_clamped[a]);
            }
        }
        assert(i == geom.plume_count);
        VfxVertex original[18 * 6];
        memcpy(original, geom.plume, sizeof(original));
        VfxSimInput moved = in;
        moved.cam_origin[0] = 24;
        vfx_sim_build(&moved, &geom);
        assert(geom.plume_count == i && !memcmp(original, geom.plume, sizeof(original)));
    }
    puts("PASS afterburner: 14 staggered births per vent, 18 live quads at 160 ms, independent life and Hermite fades,"
         " sequential deaths, 2.88/2.96 in (-20%) outer-rim jets, 0.18 flare, camera-independent tangent widths, ADS and alternating atlas");
}

enum { SEGMENTS = 12, ARC_VERTS = 6 * SEGMENTS,
       RIM_ARC = 0, VERTICAL_ARC, SMALL_TOP_ARC, IDLE_ARC_COUNT };

static void check_electric_vertex(const VfxVertex *v, float kind, float energy)
{
    assert(v->col[0] == 152.0f / 255.0f && v->col[1] == 125.0f / 255.0f && v->col[2] == 1);
    assert(v->col[3] > 0.0f && v->col[3] <= 1.0f);
    assert((kind ? v->parm[1] == 0 : fabsf(v->parm[1]) == 1) && v->parm[3] == kind && v->parm[2] == energy);
}

static void bolt_center(const VfxVertex *bolt, unsigned index, unsigned port,
                        float *depth, float *up, float *fwd)
{
    const unsigned a = index == SEGMENTS ? ARC_VERTS - 4 : 6 * index;
    const unsigned b = index == SEGMENTS ? ARC_VERTS - 1 : a + 1;
    const float local_y = port * 2.0f - midpoint(bolt, a, b, 0);
    const float local_z = midpoint(bolt, a, b, 2) - 2.0f;
    const bool swapped = port < 6 && (port & 1u) != 0;
    *depth = midpoint(bolt, a, b, 1) - 10.0f;
    *up = swapped ? local_z : local_y;
    *fwd = swapped ? local_y : local_z;
}

static float check_bolt_strip(const VfxVertex *bolt, unsigned segments, float energy)
{
    const unsigned count = segments * 6;
    finite_vertices(bolt, count, count);
    for (unsigned j = 0; j < segments; ++j) {
        const VfxVertex *quad = bolt + 6 * j;
        for (unsigned k = 0; k < 6; ++k)
            check_electric_vertex(quad + k, 0, energy);
        assert(!memcmp(quad + 2, quad + 3, sizeof(*quad)));
        assert(!memcmp(quad + 1, quad + 4, sizeof(*quad)));
        assert(quad[0].uv[0] == 0 && quad[1].uv[0] == 1);
        assert(quad[0].uv[1] == (float)j / segments && quad[2].uv[1] == (float)(j + 1) / segments);
        if (j + 1 < segments) {
            assert(!memcmp(quad + 2, quad + 6, sizeof(*quad)));
            assert(!memcmp(quad + 5, quad + 7, sizeof(*quad)));
        }
    }
    const unsigned mid = (segments / 2) * 6;
    const float width = half_width(bolt + mid, bolt + mid + 1);
    for (unsigned i = 0; i <= segments; ++i) {
        const unsigned a = i == segments ? count - 4 : i * 6;
        const unsigned b = i == segments ? count - 1 : a + 1;
        const float s = (float)i / segments;
        const float taper = fminf(1, 0.20f + 4 * fminf(s, 1 - s));
        assert(fabsf(half_width(bolt + a, bolt + b) - width * taper) < 1e-5f);
    }
    for (unsigned i = 0; i < count; ++i) {
        assert(!memcmp(bolt[i].parm, bolt[0].parm, sizeof(bolt[0].parm)));
        assert(bolt[i].col[3] == bolt[0].col[3]);
    }
    return width;
}

static float expected_rope_alpha(float age, float scale)
{
    const float u = age / scale;
    const float tail = fminf(1, fmaxf(0, (0.22f - age) / 0.04f));
    float alpha;
    if (u < 0.033f)
        alpha = u / 0.033f;
    else if (u <= 0.128f)
        alpha = 1;
    else if (u <= 0.179f)
        alpha = 1 - 0.857f * (u - 0.128f) / 0.051f;
    else
        alpha = 0.143f - 0.087f * (u - 0.179f) / 0.205f;
    return alpha * tail * tail * (3 - 2 * tail);
}

static void test_idle_curve(void)
{
    VfxSimInput in = {.stage = 1, .cam_origin = {-12, 1, 6}, .cam_forward = {1, 0, 0}};
    attach(&in, 0);
    bool was_dark = false;
    float birth = -1.0f;
    for (unsigned step = 0; step <= 2000; ++step) {
        in.time_sec = step * 0.001f;
        vfx_sim_build(&in, &geom);
        if (geom.ribbon_count && was_dark) {
            assert(geom.ribbon[0].col[3] <= 0.028f);
            birth = in.time_sec - (0.033f * 1.10f) * geom.ribbon[0].col[3];
            break;
        }
        was_dark = !geom.ribbon_count;
    }
    assert(birth >= 0.0f);

    for (unsigned ms = 1; ms < 220; ++ms) {
        const float age = ms * 0.001f;
        in.time_sec = birth + age;
        vfx_sim_build(&in, &geom);
        assert(geom.ribbon_count == ARC_VERTS);
        assert(fabsf(geom.ribbon[0].col[3] - expected_rope_alpha(age, 1.10f)) < 5e-5f);
    }
    in.time_sec = birth + 0.2201f;
    vfx_sim_build(&in, &geom);
    assert(!geom.ribbon_count);
}

static void check_vertical_arch(const VfxVertex *bolt, unsigned port, bool kill)
{
    const bool front = port >= 4;
    const float width = check_bolt_strip(bolt, SEGMENTS, kill ? 2.85f : 2.45f);
    const float min_width = kill ? 0.30f : 0.24f;
    assert(width >= min_width - 1e-5f && width <= min_width + 0.10f + 1e-5f);

    float depth[SEGMENTS + 1], up[SEGMENTS + 1], fwd[SEGMENTS + 1];
    for (unsigned i = 0; i <= SEGMENTS; ++i)
        bolt_center(bolt, i, port, depth + i, up + i, fwd + i);
    const float center = kill ? -0.18f : -0.42f;
    const float r = depth[SEGMENTS / 2] - center;
    const float base = kill ? (front ? 1.25f : 1.10f) : (front ? 1.15f : 1.00f);
    assert(fabsf(r - base) <= 0.10001f);
    const float half_arc = acosf((depth[0] - center) / r);
    const float degrees = half_arc * 57.29578f;
    assert(degrees >= (kill ? 70 : 64) - 0.001f && degrees <= (kill ? 84 : 76) + 0.001f);

    const float du = up[0] - up[SEGMENTS], df = fwd[0] - fwd[SEGMENTS];
    const float span = hypotf(du, df);
    assert(up[0] > 0 && up[SEGMENTS] < 0);
    assert(du / span >= cosf((kill ? 20.001f : 14.001f) / 57.29578f));
    float fwd_min = fwd[0], fwd_max = fwd[0];
    for (unsigned i = 0; i <= SEGMENTS; ++i) {
        const float theta = half_arc * (1.0f - 2.0f * i / SEGMENTS);
        assert(fabsf(depth[i] - center - r * cosf(theta)) < 1e-5f);
        assert(fabsf((up[i] * du + fwd[i] * df) / span - r * sinf(theta)) < 1e-5f);
        assert(fabsf((fwd[i] * du - up[i] * df) / span) <= (kill ? 0.07001f : 0.05001f));
        fwd_min = fminf(fwd_min, fwd[i]);
        fwd_max = fmaxf(fwd_max, fwd[i]);
    }
    assert(du > 2.0f * (fwd_max - fwd_min));
}

static void check_ring_sweep(const float angles[SEGMENTS + 1])
{
    float sweep = 0;
    for (unsigned i = 1; i <= SEGMENTS; ++i) {
        const float delta = remainderf(angles[i] - angles[i - 1], 6.28318530718f) * 57.2957795f;
        assert(fabsf(delta - 315.0f / SEGMENTS) < 0.01f);
        sweep += delta;
    }
    assert(fabsf(sweep - 315.0f) < 0.01f);
}

static void check_perimeter(const VfxVertex *bolt, unsigned port)
{
    const float width = check_bolt_strip(bolt, SEGMENTS, 2.35f);
    assert(width >= 0.20f - 1e-5f && width <= 0.26f + 1e-5f);
    float angles[SEGMENTS + 1];
    for (unsigned i = 0; i <= SEGMENTS; ++i) {
        float depth, up, fwd;
        bolt_center(bolt, i, port, &depth, &up, &fwd);
        const float radial = hypotf(up, fwd);
        assert(depth >= -0.20001f && depth <= -0.07999f);
        assert(radial >= 0.81999f && radial <= 1.06001f);
        angles[i] = atan2f(fwd, up);
    }
    check_ring_sweep(angles);
}

static void check_small_top_arc(const VfxVertex *bolt, unsigned port)
{
    const float width = check_bolt_strip(bolt, SEGMENTS, 2.40f);
    assert(width >= 0.20f - 1e-5f && width <= 0.26f + 1e-5f);
    float angles[SEGMENTS + 1];
    for (unsigned i = 0; i <= SEGMENTS; ++i) {
        float depth, up, fwd;
        bolt_center(bolt, i, port, &depth, &up, &fwd);
        const float radial = hypotf(-depth, up);
        assert(radial >= 0.47999f && radial <= 0.72001f);
        assert(fabsf(fwd) <= 0.12001f);
        angles[i] = atan2f(up, -depth);
    }
    check_ring_sweep(angles);
}

static void test_geometry(void)
{
    const float min_period[] = {1.2f, 1.2f, 0.5f};
    const float max_period[] = {1.6f, 1.8f, 1.8f};
    VfxSimInput in = {.cam_origin = {-12, 1, 6}, .cam_forward = {1, 0, 0}};
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port) {
            const unsigned glow_count = port >= 4 && port < 6 && stage < 2 ? 0 : 6;
            unsigned expected_arcs = 0;
            if ((stage == 1 && port < 4) || (stage >= 2 && port < 6))
                expected_arcs |= 1u << VERTICAL_ARC;
            if (stage == 3 && port < 4)
                expected_arcs |= 1u << RIM_ARC;
            if (stage == 3 && port >= 6)
                expected_arcs |= 1u << SMALL_TOP_ARC;

            unsigned seen = 0, previous = 0, measured = 0, completed = 0;
            unsigned full_steps[IDLE_ARC_COUNT] = {0};
            float started[IDLE_ARC_COUNT] = {-1, -1, -1};
            attach(&in, port);
            for (unsigned step = 0; step <= 1600; ++step) {
                in.time_sec = step * 0.005f;
                vfx_sim_build(&in, &geom);
                assert(geom.glow_count == glow_count && !geom.plume_count && !geom.fork_count);
                if (glow_count)
                    assert(fabsf(midpoint(geom.glow, 0, 5, 1) - 9.80f) < 1e-5f);
                if (!expected_arcs)
                    assert(!geom.ribbon_count);
                unsigned active = 0, full = 0;
                assert(geom.ribbon_count % ARC_VERTS == 0);
                for (unsigned i = 0; i < geom.ribbon_count; i += ARC_VERTS) {
                    const VfxVertex *bolt = geom.ribbon + i;
                    const float energy = bolt[0].parm[2];
                    const unsigned kind = energy == 2.35f ? RIM_ARC :
                                          energy == 2.40f ? SMALL_TOP_ARC : VERTICAL_ARC;
                    const unsigned bit = 1u << kind;
                    const float alpha = bolt[0].col[3];
                    assert((expected_arcs & bit) && !(active & bit));
                    if (kind == RIM_ARC)
                        check_perimeter(bolt, port);
                    else if (kind == SMALL_TOP_ARC)
                        check_small_top_arc(bolt, port);
                    else
                        check_vertical_arch(bolt, port, false);
                    active |= bit;
                    if (alpha == 1.0f)
                        full |= bit;
                }
                seen |= active;
                for (unsigned kind = 0; kind < IDLE_ARC_COUNT; ++kind) {
                    const unsigned bit = 1u << kind;
                    if ((active & bit) && !(previous & bit) && step > 0) {
                        if (started[kind] >= 0.0f) {
                            const float gap = in.time_sec - started[kind];
                            assert(gap >= min_period[kind] - 0.0051f && gap <= max_period[kind] + 0.0051f);
                            measured |= bit;
                        }
                        started[kind] = in.time_sec;
                        full_steps[kind] = 0;
                    } else if (!(active & bit) && (previous & bit) && started[kind] >= 0.0f) {
                        const float duration = in.time_sec - started[kind];
                        assert(duration >= 0.2149f && duration <= 0.2251f);
                        assert(full_steps[kind] >= 20 && full_steps[kind] <= 21);
                        completed |= bit;
                    }
                    if (full & bit)
                        ++full_steps[kind];
                }
                previous = active;
            }
            assert(seen == expected_arcs && measured == expected_arcs && completed == expected_arcs);
            in.attachments[port].valid = false;
        }
    }

    in.time_sec = 1.17f;
    attach(&in, 0);
    vfx_sim_build(&in, &geom);
    const float alpha = geom.glow[0].col[3];
    in.ads_eased = 1;
    vfx_sim_build(&in, &geom);
    assert(fabsf(geom.glow[0].col[3] - alpha * 0.35f) < 1e-6f);
    assert(fabsf(midpoint(geom.glow, 0, 5, 1) - 9.80f) < 1e-5f);
    in.attachments[0].mat[0][0] = NAN;
    vfx_sim_build(&in, &geom);
    assert(!geom.glow_count && !geom.plume_count && !geom.ribbon_count && !geom.fork_count);
    attach(&in, 0);
    in.time_sec = INFINITY;
    vfx_sim_build(&in, &geom);
    assert(!geom.glow_count && !geom.plume_count && !geom.ribbon_count && !geom.fork_count);
    puts("PASS idle lightning: vertical arches, Stage 3 rear base rim arcs and six small top vent rings,"
         " 220 ms flashes, per-kind periods, recessed glow and dark top vents in Stages 0-2");
}

static void check_kill_fork(const VfxVertex *fork, unsigned port, unsigned *frames)
{
    const float depth = midpoint(fork, 0, 5, 1) - 10.0f;
    const float radial_x = midpoint(fork, 0, 5, 0) - port * 2.0f;
    const float radial_z = midpoint(fork, 0, 5, 2) - 2.0f;
    const float radius = half_width(fork, fork + 1);
    const unsigned tile_x = fork[0].uv[0] > 0.5f, tile_y = fork[0].uv[1] > 0.5f;
    const float min_radius = port >= 4 ? 1.12f : 1.00f;
    assert(depth >= 0.14f - 1e-5f && depth <= 0.24f + 1e-5f);
    assert(hypotf(radial_x, radial_z) >= 0.04f - 1e-5f && hypotf(radial_x, radial_z) <= 0.14f + 1e-5f);
    assert(radius >= min_radius - 1e-5f && radius <= min_radius + 0.30f + 1e-5f);
    *frames |= 1u << (tile_x + 2 * tile_y);
    for (unsigned j = 0; j < 6; ++j) {
        check_electric_vertex(fork + j, 1, 2.45f);
        assert(fork[j].uv[0] >= tile_x * 0.5f + 0.015f && fork[j].uv[0] <= tile_x * 0.5f + 0.485f);
        assert(fork[j].uv[1] >= tile_y * 0.5f + 0.015f && fork[j].uv[1] <= tile_y * 0.5f + 0.485f);
    }
}

static float fork_random(uint32_t seed)
{
    seed = (seed ^ (seed >> 16)) * 0x85ebca6bu;
    seed = (seed ^ (seed >> 13)) * 0xc2b2ae35u;
    return ((seed ^ (seed >> 16)) >> 8) / 16777216.0f;
}

static float expected_fork_alpha(float u)
{
    if (u < 0.024f)
        return 0.991f * u / 0.024f;
    if (u < 0.144f)
        return 0.991f - 0.458f * (u - 0.024f) / 0.120f;
    if (u < 0.488f)
        return 0.533f - 0.362f * (u - 0.144f) / 0.344f;
    return 0.171f * (1 - u) / 0.512f;
}

static void check_kill_port(VfxSimInput *in, unsigned port, unsigned *frames)
{
    static const float starts[] = {0.00f, 0.34f, 0.68f};
    const bool top = port >= 6;
    const unsigned sweep_ms = top ? 2751 : 950;
    const float initial_time = in->time_sec;
    bool saw_top_idle = false;
    unsigned seen_forks = 0;
    attach(in, port);
    for (unsigned ms = 0; ms < sweep_ms; ++ms) {
        in->burst_age = ms == 950 ? 0.95f : (ms + 0.5f) * 0.001f;
        if (top)
            in->time_sec = initial_time + in->burst_age;
        vfx_sim_build(in, &geom);
        if (top) {
            assert(!geom.fork_count);
            if (ms < 950 || in->stage < 3)
                assert(!geom.ribbon_count);
            else if (geom.ribbon_count) {
                assert(geom.ribbon_count == ARC_VERTS);
                check_small_top_arc(geom.ribbon, port);
                saw_top_idle = true;
            }
            continue;
        }
        const unsigned strike = ms / 340;
        if (strike >= 3 || ms % 340 >= 220) {
            assert(!geom.ribbon_count && !geom.fork_count);
            continue;
        }
        const float age = in->burst_age - starts[strike];
        assert(geom.ribbon_count == ARC_VERTS);
        check_vertical_arch(geom.ribbon, port, true);
        assert(fabsf(geom.ribbon[0].col[3] - expected_rope_alpha(age, 0.95f)) < 1e-5f);

        unsigned verts = 0;
        const uint32_t surge_seed = 0xb76445d9u + port * 0x9e3779b9u + (strike + 1u) * 0x1000193u;
        for (unsigned k = 0; k < 3; ++k) {
            const uint32_t seed = surge_seed + 0x42c66047u + k * 0x9e3779b9u;
            const float birth = k * 0.055f + 0.020f * fork_random(seed + 1u);
            const float life = fminf(0.14f + 0.04f * fork_random(seed), 0.22f - birth);
            const float elapsed = age - birth;
            if (elapsed <= 0 || elapsed >= life)
                continue;
            assert(verts + 6 <= geom.fork_count);
            const VfxVertex *fork = geom.fork + verts;
            check_kill_fork(fork, port, frames);
            const unsigned frame = (fork[0].uv[0] > 0.5f) + 2u * (fork[0].uv[1] > 0.5f);
            assert(frame == (unsigned)(4.0f * fork_random(seed + 2u)));
            assert(fabsf(fork[0].col[3] - expected_fork_alpha(elapsed / life)) < 1e-5f);
            seen_forks |= 1u << (strike * 3 + k);
            verts += 6;
        }
        assert(geom.fork_count == verts);
    }
    assert(seen_forks == (top ? 0u : 0x1ffu));
    assert(saw_top_idle == (top && in->stage == 3));
    in->time_sec = initial_time;
    in->burst_age = 0.95f;
    vfx_sim_build(in, &geom);
    assert(!geom.fork_count);
    if (top) {
        if (in->stage < 3)
            assert(!geom.ribbon_count);
        else if (geom.ribbon_count) {
            assert(geom.ribbon_count == ARC_VERTS);
            check_small_top_arc(geom.ribbon, port);
        }
    }
    in->attachments[port].valid = false;
}

static void test_kill_lightning(void)
{
    VfxSimInput in = {.time_sec = 1.17f, .cam_origin = {-12, 1, 6}, .burst_active = true};
    unsigned frames = 0;
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port)
            check_kill_port(&in, port, &frames);
    }
    assert(frames == 0xf);
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&in, i);
    for (unsigned variant = 0; variant < 2; ++variant) {
        in.burst_is_levelup = variant != 0;
        in.burst_age = 0.42f;
        in.ads_eased = 0;
        vfx_sim_build(&in, &geom);
        assert(geom.ribbon_count == 6 * ARC_VERTS && geom.fork_count >= 6 * 6);
        const float arc = geom.ribbon[0].col[3], fork = geom.fork[0].col[3];
        in.ads_eased = 1;
        vfx_sim_build(&in, &geom);
        assert(fabsf(geom.ribbon[0].col[3] - arc * 0.35f) < 1e-6f);
        assert(fabsf(geom.fork[0].col[3] - fork * 0.35f) < 1e-6f);
    }
    puts("PASS kill/evolution: three 220 ms vertical strikes, three forks per strike, dark gaps;"
         " top vents return to Stage 3 idle rings only at/after 950 ms");
}

static void test_independent_ports(void)
{
    VfxSimInput in = {.stage = 3, .cam_origin = {-12, 1, 6}};
    VfxVertex ribbons[(6 * 2 + 6) * ARC_VERTS], forks[6 * 3 * 6];
    for (unsigned ms = 0; ms <= 10750; ms += 5) {
        in.burst_active = ms >= 8000;
        in.time_sec = ms * 0.001f;
        in.burst_age = in.time_sec - 8.0f;
        unsigned ribbon_count = 0, fork_count = 0;
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port) {
            attach(&in, port);
            vfx_sim_build(&in, &geom);
            assert(geom.ribbon_count <= (port < 6 ? 2 : 1) * ARC_VERTS);
            assert(geom.fork_count <= (port < 6 ? 3 : 0) * 6);
            assert(ribbon_count + geom.ribbon_count <= sizeof(ribbons) / sizeof(*ribbons));
            assert(fork_count + geom.fork_count <= sizeof(forks) / sizeof(*forks));
            memcpy(ribbons + ribbon_count, geom.ribbon, geom.ribbon_count * sizeof(*ribbons));
            memcpy(forks + fork_count, geom.fork, geom.fork_count * sizeof(*forks));
            ribbon_count += geom.ribbon_count;
            fork_count += geom.fork_count;
            in.attachments[port].valid = false;
        }
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port)
            attach(&in, port);
        vfx_sim_build(&in, &geom);
        assert(geom.ribbon_count == ribbon_count && !memcmp(geom.ribbon, ribbons, ribbon_count * sizeof(*ribbons)));
        assert(geom.fork_count == fork_count && !memcmp(geom.fork, forks, fork_count * sizeof(*forks)));
        for (unsigned port = 0; port < VFX_ATTACHMENT_COUNT; ++port)
            in.attachments[port].valid = false;
    }
    puts("PASS all 12 ports: combined ribbons and forks byte-match isolated ports in Stage 3 idle, burst and recovery");
}

#endif

typedef struct MockDevice MockDevice;
enum { TEXTURE, VS, PS, DECL, VB, STATE, RESOURCE_COUNT };

typedef union {
    IDirect3DTexture9 tex;
    IDirect3DVertexShader9 vs;
    IDirect3DPixelShader9 ps;
    IDirect3DVertexDeclaration9 decl;
    IDirect3DVertexBuffer9 vb;
    IDirect3DIndexBuffer9 ib;
    IDirect3DStateBlock9 state;
} MockInterface;

typedef struct {
    MockInterface iface;
    MockDevice *dev;
    unsigned kind, texture, level;
    D3DPOOL pool;
    unsigned pitch, rows, row_bytes, offset, size;
    unsigned char *data;
} MockResource;

struct MockDevice {
    IDirect3DDevice9 iface;
    IDirect3DDevice9Vtbl table;
    unsigned refs, created[RESOURCE_COUNT], live[RESOURCE_COUNT];
    unsigned uploads[VFX_TEX_COUNT], pool_attempts[3], default_textures, updates;
    unsigned muzzle_uploads[3], muzzle_pool_attempts[3], r99_muzzle_pool_attempts[3];
    unsigned locks, captures, applies, draws, next_vertex, expected_vertices;
    unsigned reset_calls, overlay_reset_calls;
    unsigned draw_texture, noise_texture, draw_shader, draw_pass, draw_mask;
    unsigned gpu_reads;
    bool counter, pistol;
    bool reject_managed, reject_draw, reject_reset, captured;
    HRESULT gpu_read_result;
    float gpu_vp[16], expected_vp[16];
    void (*inspect_vertices)(const VfxVertex *, unsigned);
    DWORD states[256], saved_states[256], sampler[3][16];
    D3DVIEWPORT9 viewport;
};

static MockResource *resource(MockDevice *d, unsigned kind)
{
    MockResource *r = calloc(1, sizeof(*r));
    assert(r);
    r->kind = kind;
    r->dev = d;
    ++d->created[kind];
    ++d->live[kind];
    return r;
}

static ULONG free_resource(MockResource *r)
{
    assert(r->dev->live[r->kind] > 0);
    --r->dev->live[r->kind];
    if (r->kind == TEXTURE && r->pool == D3DPOOL_DEFAULT)
        --r->dev->default_textures;
    free(r->data);
    free(r);
    return 0;
}

#define MOCK_RELEASE(name, type) \
    static ULONG STDMETHODCALLTYPE name(type *p) { return free_resource((MockResource *)p); }
MOCK_RELEASE(tex_release, IDirect3DTexture9)
MOCK_RELEASE(vs_release, IDirect3DVertexShader9)
MOCK_RELEASE(ps_release, IDirect3DPixelShader9)
MOCK_RELEASE(decl_release, IDirect3DVertexDeclaration9)
MOCK_RELEASE(vb_release, IDirect3DVertexBuffer9)
MOCK_RELEASE(state_release, IDirect3DStateBlock9)
#undef MOCK_RELEASE

static HRESULT STDMETHODCALLTYPE tex_lock(IDirect3DTexture9 *tex, UINT level, D3DLOCKED_RECT *rect,
                                          const RECT *subrect, DWORD flags)
{
    MockResource *r = (MockResource *)tex;
    assert(!subrect && !flags && r->pool != D3DPOOL_DEFAULT && !r->data);
    if (r->dev->pistol) {
        assert(!level);
        r->level=0;
        r->row_bytes=128*4;
        r->rows=128;
    } else if (r->texture == VFX_TEX_COUNT+3) {
        assert(!level);
        r->row_bytes = 512*4;
        r->rows = 768;
    } else if (r->texture >= VFX_TEX_COUNT + 10u) {
        static const UINT r99_sz[4] = {256u, 128u, 64u, 256u};
        const UINT sz = r99_sz[r->texture - (VFX_TEX_COUNT + 10u)];
        assert(level == 0 && r->level == 0);
        r->row_bytes = sz * 4u;
        r->rows = sz;
    } else if (r->texture >= VFX_TEX_COUNT) {
        const unsigned m = r->texture - VFX_TEX_COUNT;
        const UINT sz = m == 2 ? VFX_MUZZLE_JET_SIZE : (m == 1 ? VFX_MUZZLE_CLOUD_SIZE : VFX_MUZZLE_CORE_SIZE);
        assert(level == 0 && r->level == 0);
        r->row_bytes = sz * 4u;
        r->rows = sz;
    } else {
        const VfxDxt5TexDesc *desc = &vfx_tex_descs[r->texture];
        assert(level == r->level && level < desc->mip_count);
        r->row_bytes = (((desc->width >> level) + 3) / 4) * 16;
        r->rows = ((desc->height >> level) + 3) / 4;
    }
    r->pitch = r->row_bytes + 16;
    r->data = malloc(r->rows * r->pitch);
    assert(r->data);
    memset(r->data, 0xa5, r->rows * r->pitch);
    *rect = (D3DLOCKED_RECT){(INT)r->pitch, r->data};
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE tex_unlock(IDirect3DTexture9 *tex, UINT level)
{
    MockResource *r = (MockResource *)tex;
    assert(r->data && level == r->level);
    if (r->dev->pistol) {
        for(unsigned y=0;y<128;y++) assert(r->data[y*r->pitch+512]==0xa5);
        ++r->level;
    } else if (r->texture == VFX_TEX_COUNT+3) {
        unsigned cores=0, halos=0;
        for(unsigned y=0;y<r->rows;y++) {
            const BYTE *row=r->data+y*r->pitch;
            for(unsigned x=0;x<r->row_bytes;x+=4) {
                assert(row[x]==0 && row[x+3]==255);
                cores+=row[x+2]==255;
                halos+=row[x+1]>0 && !row[x+2];
            }
            assert(row[r->row_bytes]==0xa5);
        }
        assert(cores && halos);
        ++r->level;
    } else if (r->texture >= VFX_TEX_COUNT + 10u) {
        for (unsigned row = 0; row < r->rows; ++row) {
            const unsigned char *bytes = r->data + row * r->pitch;
            for (unsigned i = r->row_bytes; i < r->pitch; ++i)
                assert(bytes[i] == 0xa5);
        }
        ++r->level;
    } else if (r->texture >= VFX_TEX_COUNT) {
        const unsigned m = r->texture - VFX_TEX_COUNT;
        const unsigned char *src = m == 2 ? vfx_muzzle_jet_bgra :
                                   (m == 1 ? vfx_muzzle_cloud_bgra : vfx_muzzle_core_bgra);
        for (unsigned row = 0; row < r->rows; ++row) {
            const unsigned char *bytes = r->data + row * r->pitch;
            assert(!memcmp(bytes, src + (size_t)row * r->row_bytes, r->row_bytes));
            for (unsigned i = r->row_bytes; i < r->pitch; ++i)
                assert(bytes[i] == 0xa5);
        }
        ++r->level;
        ++r->dev->muzzle_uploads[m];
    } else {
        for (unsigned row = 0; row < r->rows; ++row) {
            const unsigned char *bytes = r->data + row * r->pitch;
            assert(!memcmp(bytes, vfx_tex_blob + r->offset, r->row_bytes));
            for (unsigned i = r->row_bytes; i < r->pitch; ++i)
                assert(bytes[i] == 0xa5);
            r->offset += r->row_bytes;
        }
        ++r->level;
        ++r->dev->uploads[r->texture];
    }
    free(r->data);
    r->data = NULL;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE vb_lock(IDirect3DVertexBuffer9 *buffer, UINT offset, UINT size,
                                         void **out, DWORD flags)
{
    MockResource *r = (MockResource *)buffer;
    if(r->dev->counter && !flags && r->size==size && !offset) {
        *out=r->data;
        return D3D_OK;
    }
    assert(offset == 0 && size > 0 && size <= r->size && flags == D3DLOCK_DISCARD);
    assert(size % sizeof(VfxVertex) == 0);
    *out = r->data;
    r->dev->expected_vertices = size / sizeof(VfxVertex);
    ++r->dev->locks;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE vb_unlock(IDirect3DVertexBuffer9 *buffer)
{
    MockResource *r = (MockResource *)buffer;
    if(r->dev->counter) return D3D_OK;
    finite_vertices((const VfxVertex *)r->data, r->dev->expected_vertices, r->size / sizeof(VfxVertex));
    if (r->dev->inspect_vertices)
        r->dev->inspect_vertices((const VfxVertex *)r->data, r->dev->expected_vertices);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE capture(IDirect3DStateBlock9 *block)
{
    MockDevice *d = ((MockResource *)block)->dev;
    assert(!d->captured);
    d->captured = true;
    ++d->captures;
    d->draw_mask = d->next_vertex = 0;
    memcpy(d->saved_states, d->states, sizeof(d->states));
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE apply(IDirect3DStateBlock9 *block)
{
    MockDevice *d = ((MockResource *)block)->dev;
    assert(d->captured);
    d->captured = false;
    ++d->applies;
    memcpy(d->states, d->saved_states, sizeof(d->states));
    d->states[D3DRS_SRGBWRITEENABLE] = 0;
    d->viewport.Width = 93;
    return D3D_OK;
}

static IDirect3DTexture9Vtbl tex_methods = {.Release = tex_release, .LockRect = tex_lock, .UnlockRect = tex_unlock};
static IDirect3DVertexShader9Vtbl vs_methods = {.Release = vs_release};
static IDirect3DPixelShader9Vtbl ps_methods = {.Release = ps_release};
static IDirect3DVertexDeclaration9Vtbl decl_methods = {.Release = decl_release};
static IDirect3DVertexBuffer9Vtbl vb_methods = {.Release = vb_release, .Lock = vb_lock, .Unlock = vb_unlock};
static IDirect3DStateBlock9Vtbl state_methods = {.Release = state_release, .Capture = capture, .Apply = apply};

static ULONG STDMETHODCALLTYPE device_add_ref(IDirect3DDevice9 *dev)
{
    return ++((MockDevice *)dev)->refs;
}

static ULONG STDMETHODCALLTYPE device_release(IDirect3DDevice9 *dev)
{
    MockDevice *d = (MockDevice *)dev;
    assert(d->refs);
    return --d->refs;
}

static HRESULT STDMETHODCALLTYPE device_reset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *parameters)
{
    MockDevice *d = (MockDevice *)dev;
    assert(parameters && !d->captured && !d->live[VB] && !d->live[STATE] && !d->default_textures);
    ++d->reset_calls;
    return d->reject_reset ? D3DERR_DEVICELOST : D3D_OK;
}

static HRESULT STDMETHODCALLTYPE overlay_reset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *parameters)
{
    ++((MockDevice *)dev)->overlay_reset_calls;
    return device_reset(dev, parameters);
}

static HRESULT STDMETHODCALLTYPE mock_create_texture(IDirect3DDevice9 *dev, UINT w, UINT h, UINT levels,
    DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9 **out, HANDLE *shared)
{
    MockDevice *d = (MockDevice *)dev;
    assert((format == D3DFMT_DXT5 || format == D3DFMT_A8R8G8B8) && !usage && !shared &&
           (unsigned)pool <= D3DPOOL_SYSTEMMEM);
    unsigned i;
    if (d->pistol) {
        assert(w==128 && h==128 && levels==1 && format==D3DFMT_A8R8G8B8);
        i=VFX_TEX_COUNT+4;
    } else if (d->counter && format == D3DFMT_A8R8G8B8 && w==512 && h==768 && levels==1) {
        i=VFX_TEX_COUNT+3;
    } else if (format == D3DFMT_A8R8G8B8 && d->created[PS] >= 7u) {
        static const UINT r99_sz[4] = {256u, 128u, 64u, 256u};
        const unsigned rm = d->r99_muzzle_pool_attempts[pool]++ % 4u;
        assert(w == r99_sz[rm] && h == r99_sz[rm] && levels == 1);
        i = VFX_TEX_COUNT + 10u + rm;
    } else if (format == D3DFMT_A8R8G8B8) {
        const unsigned m = d->muzzle_pool_attempts[pool]++ % 3u;
        const UINT sz = m == 2 ? VFX_MUZZLE_JET_SIZE : (m == 1 ? VFX_MUZZLE_CLOUD_SIZE : VFX_MUZZLE_CORE_SIZE);
        assert(w == sz && h == sz && levels == 1);
        i = VFX_TEX_COUNT + m;
    } else {
        i = d->pool_attempts[pool]++ % VFX_TEX_COUNT;
        const VfxDxt5TexDesc *desc = &vfx_tex_descs[i];
        assert(w == desc->width && h == desc->height && levels == desc->mip_count);
    }
    if (pool == D3DPOOL_MANAGED && d->reject_managed)
        return D3DERR_INVALIDCALL;
    MockResource *r = resource(d, TEXTURE);
    r->iface.tex.lpVtbl = &tex_methods;
    r->pool = pool;
    r->texture = i;
    r->offset = i < VFX_TEX_COUNT ? vfx_tex_descs[i].data_offset : 0;
    if (pool == D3DPOOL_DEFAULT)
        ++d->default_textures;
    *out = &r->iface.tex;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE update_texture(IDirect3DDevice9 *dev, IDirect3DBaseTexture9 *from,
                                                IDirect3DBaseTexture9 *to)
{
    const MockResource *src = (const MockResource *)from, *dst = (const MockResource *)to;
    assert(src->pool == D3DPOOL_SYSTEMMEM && dst->pool == D3DPOOL_DEFAULT && src->texture == dst->texture);
    assert(src->level == (src->texture >= VFX_TEX_COUNT ? 1u : vfx_tex_descs[src->texture].mip_count));
    ++((MockDevice *)dev)->updates;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_vs(IDirect3DDevice9 *dev, const DWORD *code, IDirect3DVertexShader9 **out)
{
    assert(code[0] == 0xfffe0300u);
    MockResource *r = resource((MockDevice *)dev, VS);
    r->iface.vs.lpVtbl = &vs_methods;
    *out = &r->iface.vs;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_ps(IDirect3DDevice9 *dev, const DWORD *code, IDirect3DPixelShader9 **out)
{
    assert(code[0] == 0xffff0300u);
    MockResource *r = resource((MockDevice *)dev, PS);
    r->texture = r->dev->created[PS] - 1;
    r->iface.ps.lpVtbl = &ps_methods;
    *out = &r->iface.ps;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_decl(IDirect3DDevice9 *dev, const D3DVERTEXELEMENT9 *elements,
                                             IDirect3DVertexDeclaration9 **out)
{
    const unsigned offsets[] = {0, 12, 28, 44};
    bool counter = ((MockDevice *)dev)->counter;
    unsigned count = counter ? 2 : 4;
    if(((MockDevice *)dev)->pistol) {
        assert(elements[1].Usage==D3DDECLUSAGE_NORMAL && elements[2].Offset==24 &&
               elements[3].Offset==32 && elements[3].Usage==D3DDECLUSAGE_TANGENT);
        count=4;
    } else
    for (unsigned i = 0; i < count; ++i) {
        assert(elements[i].Stream == 0 && elements[i].Offset == offsets[i]);
        assert(elements[i].Type == (i && !counter ? D3DDECLTYPE_FLOAT4 : D3DDECLTYPE_FLOAT3));
        assert(elements[i].Usage == (i ? D3DDECLUSAGE_TEXCOORD : D3DDECLUSAGE_POSITION));
        assert(elements[i].UsageIndex == (i ? i - 1 : 0));
    }
    assert(elements[count].Stream == 0xff);
    MockResource *r = resource((MockDevice *)dev, DECL);
    r->iface.decl.lpVtbl = &decl_methods;
    *out = &r->iface.decl;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_vb(IDirect3DDevice9 *dev, UINT size, DWORD usage, DWORD fvf,
    D3DPOOL pool, IDirect3DVertexBuffer9 **out, HANDLE *shared)
{
    assert((size == sizeof(VfxVertex) * 9904 && usage == (D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY)) ||
           (((MockDevice *)dev)->counter && usage==D3DUSAGE_WRITEONLY && size%24==0));
    assert(!fvf && !shared && pool == D3DPOOL_DEFAULT);
    MockResource *r = resource((MockDevice *)dev, VB);
    r->size = size;
    r->data = malloc(size);
    assert(r->data);
    r->iface.vb.lpVtbl = &vb_methods;
    *out = &r->iface.vb;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE create_state(IDirect3DDevice9 *dev, D3DSTATEBLOCKTYPE type,
                                              IDirect3DStateBlock9 **out)
{
    assert(type == D3DSBT_ALL);
    MockResource *r = resource((MockDevice *)dev, STATE);
    r->iface.state.lpVtbl = &state_methods;
    *out = &r->iface.state;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE get_view(IDirect3DDevice9 *dev, D3DVIEWPORT9 *view)
{
    *view = ((MockDevice *)dev)->viewport;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_view(IDirect3DDevice9 *dev, const D3DVIEWPORT9 *view)
{
    ((MockDevice *)dev)->viewport = *view;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE get_state(IDirect3DDevice9 *dev, D3DRENDERSTATETYPE state, DWORD *value)
{
    *value = ((MockDevice *)dev)->states[state];
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_state(IDirect3DDevice9 *dev, D3DRENDERSTATETYPE state, DWORD value)
{
    ((MockDevice *)dev)->states[state] = value;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_sampler(IDirect3DDevice9 *dev, DWORD slot, D3DSAMPLERSTATETYPE state, DWORD value)
{
    assert(slot < (((MockDevice *)dev)->pistol?3u:2u) && (unsigned)state < 16);
    ((MockDevice *)dev)->sampler[slot][state] = value;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_texture(IDirect3DDevice9 *dev, DWORD slot, IDirect3DBaseTexture9 *tex)
{
    assert(tex && slot < (((MockDevice *)dev)->pistol?3u:2u));
    unsigned i = ((MockResource *)tex)->texture;
    if (slot == 0)
        ((MockDevice *)dev)->draw_texture = i;
    else
        ((MockDevice *)dev)->noise_texture = i;
    return D3D_OK;
}

#define MOCK_BIND(name, type, expected_kind) \
    static HRESULT STDMETHODCALLTYPE name(IDirect3DDevice9 *dev, type *p) { \
        const MockResource *r = (const MockResource *)p; \
        assert(r && r->dev == (MockDevice *)dev && r->kind == expected_kind); \
        return D3D_OK; \
    }
MOCK_BIND(set_vs, IDirect3DVertexShader9, VS)
MOCK_BIND(set_decl, IDirect3DVertexDeclaration9, DECL)
#undef MOCK_BIND

static HRESULT STDMETHODCALLTYPE set_ps(IDirect3DDevice9 *dev, IDirect3DPixelShader9 *p)
{
    const MockResource *r = (const MockResource *)p;
    assert(r && r->dev == (MockDevice *)dev && r->kind == PS && r->texture < 7);
    r->dev->draw_shader = r->texture;
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_stream(IDirect3DDevice9 *dev, UINT stream, IDirect3DVertexBuffer9 *buffer,
                                            UINT offset, UINT stride)
{
    assert(stream == 0 && offset == 0 && stride == (((MockDevice *)dev)->pistol ? 48u : ((MockDevice *)dev)->counter ? 24u : 60u) && ((MockResource *)buffer)->dev == (MockDevice *)dev);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_freq(IDirect3DDevice9 *dev, UINT stream, UINT divider)
{
    assert(((MockDevice *)dev)->captured && stream == 0 && divider == 1);
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE set_vs_constants(IDirect3DDevice9 *dev, UINT start, const float *data, UINT count)
{
    const MockDevice *d = (const MockDevice *)dev;
    assert(d->captured && start == 0 && count == 4 && !memcmp(data, d->expected_vp, sizeof(d->expected_vp)));
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE get_vs_constants(IDirect3DDevice9 *dev, UINT start, float *data, UINT count)
{
    MockDevice *d = (MockDevice *)dev;
    assert(!d->captured && start == 8 && count == 4);
    ++d->gpu_reads;
    if (SUCCEEDED(d->gpu_read_result))
        memcpy(data, d->gpu_vp, sizeof(d->gpu_vp));
    return d->gpu_read_result;
}

static float expected_brightness = 1.f;
static HRESULT STDMETHODCALLTYPE set_ps_constants(IDirect3DDevice9 *dev, UINT start, const float *data, UINT count)
{
    const float peaks[] = {2.05f, 1.95f, 1.38f, 1.55f, 2.15f, 1.85f};
    const float twists[] = {0, 0, 0.0f, 0, 0, 0};
    const unsigned shaders[] = {4, 4, 3, 0, 1, 2};
    MockDevice *d = (MockDevice *)dev;
    if (d->draw_texture >= VFX_TEX_COUNT + 10u) {
        assert(start == 0 && count == 1);
        const unsigned rm = d->draw_texture - (VFX_TEX_COUNT + 10u);
        assert((rm == 3u && d->draw_shader == 6u) || (rm < 3u && d->draw_shader == 5u));
        d->draw_pass = 10u + rm;
        return D3D_OK;
    }
    if (d->draw_shader == 5) {
        const float mpeaks[] = {1.32f, 0.72f, 1.18f};
        assert(start == 0 && count == 4 && d->draw_texture >= VFX_TEX_COUNT &&
               d->draw_texture < VFX_TEX_COUNT + 3u);
        const unsigned m = d->draw_texture - VFX_TEX_COUNT;
        assert(fabsf(data[1] - mpeaks[m]) < 1e-6f);
        d->draw_pass = d->draw_texture;
        return D3D_OK;
    }
    const unsigned i = d->draw_texture == VFX_TEX_GLOW_SOFT && d->draw_shader == 2
        ? 5 : d->draw_texture;
    assert(start == 0 && count == 4 && i < 6 && data[1] == peaks[i] * expected_brightness && data[11] == twists[i]);
    assert(d->draw_shader == shaders[i]);
    d->draw_pass = i;
    if (i <= VFX_TEX_PLUME_ATLAS) {
        const float colors[][12] = {
            {1, 0.97f, 1, 1, 1, 1, 1, 0, 0.52f, 0.26f, 1, 0},
            {1, 0.97f, 1, 1, 1, 1, 1, 0, 0.56f, 0.28f, 1, 0},
            {1, 0.96f, 1, 1, 1, 1, 1, 0.0f, 0.60f, 0.34f, 1, 0},
        };
        assert(!memcmp(data + 4, colors[i], sizeof(colors[0])));
    }
    if (i >= VFX_TEX_GLOW_SOFT) {
        const float colors[][12] = {
            {0.98f, 0.94f, 1, 2.2f, 1, 1, 1, 0, 0.50f, 0.24f, 1, 0},
            {0.98f, 0.94f, 1, 2.6f, 1, 1, 1, 0, 0.48f, 0.24f, 1, 0},
            {1, 0.97f, 1, 2.4f, 0.78f, 0.60f, 1, 0, 0.52f, 0.28f, 1, 0},
        };
        assert(!memcmp(data + 4, colors[i - VFX_TEX_GLOW_SOFT], sizeof(colors[0])));
    }
    return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE draw(IDirect3DDevice9 *dev, D3DPRIMITIVETYPE type, UINT start, UINT count)
{
    MockDevice *d = (MockDevice *)dev;
    assert(d->captured && type == D3DPT_TRIANGLELIST && count && start == d->next_vertex);
    assert(!(d->draw_mask & (1u << d->draw_pass)));
    d->draw_mask |= 1u << d->draw_pass;
    d->next_vertex += count * 3;
    assert(d->next_vertex <= d->expected_vertices);
    const bool r99_muzzle = d->draw_texture >= VFX_TEX_COUNT + 10u;
    const bool r99_smoke = d->draw_texture == VFX_TEX_COUNT + 13u;
    assert(d->states[D3DRS_ZENABLE] && !d->states[D3DRS_ZWRITEENABLE] &&
           d->states[D3DRS_ZFUNC] == D3DCMP_LESSEQUAL && d->states[D3DRS_COLORWRITEENABLE] == 0xf &&
           !d->states[D3DRS_SRGBWRITEENABLE] &&
           d->states[D3DRS_SRCBLEND] == (r99_smoke ? D3DBLEND_SRCALPHA : D3DBLEND_ONE) &&
           d->states[D3DRS_DESTBLEND] == (r99_smoke ? D3DBLEND_INVSRCALPHA : D3DBLEND_ONE));
    assert(d->sampler[0][D3DSAMP_MIPFILTER] == D3DTEXF_LINEAR);
    const bool shell = d->draw_texture == VFX_TEX_NOISE_VORONOI;
    assert(d->sampler[0][D3DSAMP_ADDRESSU] == (shell ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP) &&
           d->sampler[0][D3DSAMP_ADDRESSV] ==
               (shell || d->draw_texture == VFX_TEX_ARC_RIBBON ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP));
    if (!r99_muzzle) {
        assert(d->sampler[1][D3DSAMP_ADDRESSU] == D3DTADDRESS_WRAP &&
               d->sampler[1][D3DSAMP_ADDRESSV] == D3DTADDRESS_WRAP);
        assert(d->noise_texture == (shell ? VFX_TEX_FLOW_MAP : VFX_TEX_NOISE_VORONOI));
    }
    ++d->draws;
    return d->reject_draw ? D3DERR_INVALIDCALL : D3D_OK;
}

static void init_device(MockDevice *d, bool fallback)
{
    *d = (MockDevice){
        .table = {
            .AddRef = device_add_ref, .Release = device_release, .Reset = overlay_reset,
            .CreateTexture = mock_create_texture, .UpdateTexture = update_texture, .CreateVertexShader = create_vs,
            .CreatePixelShader = create_ps, .CreateVertexDeclaration = create_decl, .CreateVertexBuffer = create_vb,
            .CreateStateBlock = create_state, .GetViewport = get_view, .SetViewport = set_view,
            .GetRenderState = get_state, .SetRenderState = set_state, .SetSamplerState = set_sampler,
            .SetTexture = set_texture, .SetVertexShader = set_vs, .SetPixelShader = set_ps,
            .SetVertexDeclaration = set_decl, .SetStreamSource = set_stream, .SetStreamSourceFreq = set_freq,
            .SetVertexShaderConstantF = set_vs_constants, .SetPixelShaderConstantF = set_ps_constants,
            .GetVertexShaderConstantF = get_vs_constants,
            .DrawPrimitive = draw
        },
        .refs = 1, .reject_managed = fallback, .viewport = {7, 10, 1280, 720, 0.05f, 0.98f},
        .gpu_read_result = D3DERR_INVALIDCALL,
        .expected_vp = {2, 0, 0, 6, 0, 3, 0, -12, 0, 0, 4, 20, 0, 0, 0, 1}
    };
    d->iface.lpVtbl = &d->table;
    d->states[D3DRS_SRGBWRITEENABLE] = TRUE;
    d->states[D3DRS_COLORWRITEENABLE] = 7;
}

#ifdef R99_AMMO_TEST
// Included by test_r99_evo.c alongside the private renderer implementation.
static ULONG STDMETHODCALLTYPE ammo_ib_release(IDirect3DIndexBuffer9 *ib)
{
    return free_resource((MockResource *)ib);
}

static HRESULT STDMETHODCALLTYPE ammo_ib_lock(IDirect3DIndexBuffer9 *ib,UINT off,UINT len,void **out,DWORD flags)
{
    MockResource *r=(MockResource *)ib;
    assert(!off && !flags && len==r->size);
    *out=r->data;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_ib_unlock(IDirect3DIndexBuffer9 *ib)
{
    MockResource *r=(MockResource *)ib;
    if(r->dev->pistol) assert(!memcmp(r->data,r99_shell_eject_indices,sizeof(r99_shell_eject_indices)));
    else assert(!memcmp(r->data,r99_ammo_idx,sizeof(r99_ammo_idx)));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_create_ib(IDirect3DDevice9 *dev,UINT size,DWORD usage,D3DFORMAT fmt,
    D3DPOOL pool,IDirect3DIndexBuffer9 **out,HANDLE *shared)
{
    static IDirect3DIndexBuffer9Vtbl methods={
        .Release=ammo_ib_release,.Lock=ammo_ib_lock,.Unlock=ammo_ib_unlock
    };
    assert(size==(((MockDevice *)dev)->pistol?sizeof(r99_shell_eject_indices):sizeof(r99_ammo_idx)) && usage==D3DUSAGE_WRITEONLY && fmt==D3DFMT_INDEX16);
    assert(pool==D3DPOOL_DEFAULT && !shared);
    MockResource *r=resource((MockDevice *)dev,VB);
    r->size=size;
    r->data=malloc(size);
    assert(r->data);
    r->iface.ib.lpVtbl=&methods;
    *out=&r->iface.ib;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_indices(IDirect3DDevice9 *dev,IDirect3DIndexBuffer9 *ib)
{
    assert(dev==bm.device && ib==(((MockDevice *)dev)->pistol?bm.shell_eject_ib:bm.ammo_ib));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_vs_constants(IDirect3DDevice9 *dev,UINT reg,const float *v,UINT n)
{
    MockDevice *d=(MockDevice *)dev;
    if(d->pistol) {
        assert((reg==8 && n==4 && v[0]==2) || (reg==16 && n==3) || (reg==20 && n==1) ||
               (reg==96 && n==20) || (reg==116 && n==1 && v[0]==1));
        d->draw_mask|=reg==8?1:reg==16?2:reg==20?4:reg==96?8:16;
        return S_OK;
    }
    assert((reg==8 && n==4 && v[0]==2) || (reg==16 && n==3 && v[0]==3));
    d->draw_mask|=reg;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_ps_constants(IDirect3DDevice9 *dev,UINT reg,const float *v,UINT n)
{
    if(((MockDevice *)dev)->pistol) {
        assert(((reg==1 || reg==2) && n==1) || ((reg==6 || reg==32) && n==6));
        return S_OK;
    }
    assert(!reg && n==1 && v[0]==16 && v[1]==5 && v[2]==2 && v[3]==1);
    ((MockDevice *)dev)->draw_mask|=1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ammo_draw(IDirect3DDevice9 *dev,D3DPRIMITIVETYPE type,INT base,UINT first,
    UINT verts,UINT start,UINT triangles)
{
    MockDevice *d=(MockDevice *)dev;
    const DWORD *rs=d->states;
    assert(type==D3DPT_TRIANGLELIST && !base && !first && !start);
    if(d->pistol) {
        assert(verts==154 && triangles==168 && d->draw_mask==31);
        assert(rs[D3DRS_ZENABLE] && rs[D3DRS_ZWRITEENABLE] && !rs[D3DRS_ALPHABLENDENABLE]);
        assert(d->sampler[0][D3DSAMP_SRGBTEXTURE] && d->sampler[1][D3DSAMP_SRGBTEXTURE] &&
               !d->sampler[2][D3DSAMP_SRGBTEXTURE]);
        ++d->draws;
        return S_OK;
    }
    assert(verts==R99_AMMO_VERTS && triangles==R99_AMMO_TRIS);
    assert(d->draw_mask==25 && d->draw_texture==VFX_TEX_COUNT+3);
    assert(rs[D3DRS_ZENABLE] && !rs[D3DRS_ZWRITEENABLE] && rs[D3DRS_ZFUNC]==D3DCMP_LESSEQUAL);
    assert(rs[D3DRS_CULLMODE]==D3DCULL_NONE && rs[D3DRS_DEPTHBIAS]==pbr_bits(-.00025f) &&
           rs[D3DRS_SLOPESCALEDEPTHBIAS]==pbr_bits(-2.0f));
    assert(rs[D3DRS_ALPHABLENDENABLE] && rs[D3DRS_SRCBLEND]==D3DBLEND_SRCALPHA &&
           rs[D3DRS_DESTBLEND]==D3DBLEND_INVSRCALPHA);
    d->draws++;
    return S_OK;
}

static void test_r99_ammo_gpu(void)
{
    MockDevice d;
    init_device(&d,false);
    d.counter=true;
    d.table.CreateIndexBuffer=ammo_create_ib;
    d.table.SetIndices=ammo_indices;
    d.table.SetVertexShaderConstantF=ammo_vs_constants;
    d.table.SetPixelShaderConstantF=ammo_ps_constants;
    d.table.DrawIndexedPrimitive=ammo_draw;
    active_pack=&r99_pbr;
    bm.device=&d.iface;
    MockResource *layout=resource(&d,DECL);
    layout->iface.decl.lpVtbl=&decl_methods;
    bm.layout=&layout->iface.decl;
    assert(pbr_upload_r99_ammo(bm.device)==S_OK && d.updates==1 && d.default_textures==1);
    MockResource *vb=(MockResource *)bm.ammo_vb;
    assert(vb->size==sizeof(r99_ammo_verts) && !memcmp(vb->data,r99_ammo_verts,vb->size));
    PBROverrideEnv e={.vp={2}};
    PBRFrameSnapshot s={.draw_iron_sight=true,.has_ammo=true,.ammo_clip=16,.ammo_max=50,
        .has_brightness=true,.vfx_bright_scale=1.2f};
    s.bones[0][0][0]=3;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK && d.draws==1 &&
           !d.states[D3DRS_ALPHABLENDENABLE] && !d.states[D3DRS_DEPTHBIAS] && !d.states[D3DRS_SLOPESCALEDEPTHBIAS]);
    s.optic=true;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK);
    s.optic=false;
    s.draw_iron_sight=false;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK);
    s.draw_iron_sight=true;
    s.world=true;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK);
    s.world=false;
    s.has_ammo=false;
    assert(pbr_draw_r99_ammo(bm.device,&s,&e)==S_OK && d.draws==1);
    pbr_d3d9_on_lost_device();
    for(unsigned i=0;i<RESOURCE_COUNT;i++) assert(!d.live[i]);
    assert(!r99_pbr.device && !r99_pbr.ammo && !r99_pbr.ammo_ib && !r99_pbr.ammo_vb);
    const float socket[3][4]={{-.816281f,.495396f,-.29710f,-.61704f},
        {.465522f,.868667f,.169428f,3.53208f},{.342014f,0,-.939695f,7.56115f}};
    ShellEjectPool pool={0};
    shell_eject_request(&pool,1000);
    shell_eject_spawn_r99(&pool,socket,1000);
    assert(!pool.pending && pool.next==1 && pool.items[0].life==10.f);
    s=(PBRFrameSnapshot){.active=true,.r99=true,.shell_count=1};
    assert(shell_eject_sample(pool.items,1000,s.shells) && s.shells[0].mat[0][3]<-1.86f);
    ShellEjectInstance end;
    assert(shell_eject_sample(pool.items,9001000,&end) && end.mat[0][3]<-300 && end.mat[2][3]<-7000);
    assert(!shell_eject_sample(pool.items,10001000,&end));
    pool=(ShellEjectPool){0};
    assert(!shell_eject_sample(pool.items,1000,&end));
    d.pistol=true;
    e.lights=1;
    for(unsigned pass=0;pass<2;pass++) {
        active_pack=&r99_pbr;
        bm.device=&d.iface;
        d.draw_mask=0;
        assert(pbr_upload_shell_eject(bm.device)==S_OK && d.updates==4+3*pass && d.default_textures==3);
        vb=(MockResource *)bm.shell_eject_vb;
        assert(vb->size==sizeof(r99_shell_eject_vertices) && !memcmp(vb->data,r99_shell_eject_vertices,vb->size));
        s.world=true;
        assert(pbr_draw_shell_eject(bm.device,&s,&e,168)==S_OK && d.draws==1+pass);
        s.world=false;
        assert(pbr_draw_shell_eject(bm.device,&s,&e,168)==S_OK && d.draws==2+pass);
        pbr_d3d9_on_lost_device();
        for(unsigned i=0;i<RESOURCE_COUNT;i++) assert(!d.live[i]);
        assert(!d.default_textures && !r99_pbr.device);
    }
    puts("PASS R99 shell spawn/expiry, upload, lighting, indexed draw, lost device/reupload, COM zero");
    puts("PASS R99 ammo D3D9: upload, indexed draw, optic/world/invalid suppression, lost device");
}
#endif

#ifndef VFX_D3D9_MOCK_ONLY
static const VfxAttachPose identity_pose = {.valid = true, .mat = {
    {1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}
}};

static void test_vent_shell_and_glow(void)
{
    VfxSimInput in = {.base_pose = identity_pose, .ads_eased = 0.35f,
                      .cam_origin = {-10, 7, 0}, .cam_forward = {1, 0, 0}};
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&in, i);
    const float shell_energy[] = {0.22f, 0.72f, 1.55f, 2.05f};
    const float shell_period[] = {0, 2.0f, 2.50f, 0.625f};
    const float shell_first_peak[] = {0, 0.0285260007f, 0.0570520014f, 0.106181003f};
    const float shell_minimum[] = {1.0f, 0.5f, 0.4f, 0.5f};
    const float glow_alpha[] = {0.16f, 0.34f, 0.56f, 0.74f};
    const float large_radius[] = {0.72f, 0.78f, 0.86f, 0.94f};
    const float small_radius[] = {0.36f, 0.40f, 0.44f, 0.48f};
    static VfxShellLayout layouts[2];
    static VfxSimBatch indexed;
    vfx_shell_layouts(layouts);
    assert(layouts[0].vertices == 720 && layouts[1].vertices == 832);
    VfxVertex slow;
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        vfx_sim_build(&in, &geom);
        assert(geom.shell_count == (stage >= 2 ? 3264u : 2832u));
        unsigned mode = 2;
        vfx_sim_build_indexed(&in, &indexed, layouts, &mode);
        assert(mode == (stage >= 2) && layouts[mode].count == geom.shell_count);
        assert(indexed.shell_count == layouts[mode].vertices);
        for (unsigned v = 0; v < geom.shell_count; ++v) {
            unsigned index = layouts[mode].indices[v];
            assert(index < indexed.shell_count);
            assert(!memcmp(&indexed.shell[index], &geom.shell[v], sizeof(VfxVertex)));
        }
        if (stage == 3) puts("PASS indexed shell exact topology and attributes all stages");
        assert(geom.glow_count == (stage >= 2 ? 72u : 60u));
        finite_vertices(geom.shell, geom.shell_count, MAX_SHELL_VERTS);
        float top_alpha[3] = {0};
        unsigned sample_vertex = 0;
        for (unsigned i = 0; i < geom.shell_count; ++i) {
            const VfxVertex *v = &geom.shell[i];
            if (v->col[3] > geom.shell[sample_vertex].col[3])
                sample_vertex = i;
            assert(v->parm[0] >= 0.22f && v->parm[0] <= 1.0f && v->parm[1] == in.ads_eased);
            assert(v->parm[3] == (stage >= 2));
            assert(v->col[0] == 158.0f / 255.0f && v->col[1] == 107.0f / 255.0f);
            const float z = v->pos[2];
            if (v->pos[1] > 4.2f && z > 6.0f && z < 14.2f) {
                const unsigned port = z < 8.45f ? 0 : (z < 11.5f ? 1 : 2);
                top_alpha[port] = fmaxf(top_alpha[port], v->col[3]);
            }
        }
        assert(top_alpha[0] > top_alpha[1] && top_alpha[1] > top_alpha[2] && top_alpha[2] > 0);
        assert(geom.shell[0].parm[2] == shell_energy[stage]);
        const unsigned count = geom.glow_count;
        VfxVertex original[MAX_GLOW_VERTS];
        memcpy(original, geom.glow, count * sizeof(*original));
        VfxSimInput moved = in;
        moved.cam_origin[0] = 20;
        vfx_sim_build(&moved, &geom);
        assert(geom.glow_count == count && !memcmp(original, geom.glow, count * sizeof(*original)));
        for (unsigned i = 0; i < count; i += 6) {
            const VfxVertex *q = geom.glow + i;
            const float radius = i / 6 < (stage >= 2 ? 6u : 4u) ? large_radius[stage] : small_radius[stage];
            assert(fabsf(half_width(q, q + 1) - radius) < 1e-5f);
            assert(fabsf(half_width(q, q + 2) - radius) < 1e-5f);
            for (unsigned j = 0; j < 6; ++j)
                assert(fabsf(q[j].pos[1] - 9.80f) < 1e-5f);
        }
        const float dim = 1 - 0.65f * in.ads_eased;
        assert(fabsf(geom.glow[0].col[3] - glow_alpha[stage] * dim * 0.94f) < 1e-6f);
        assert(geom.glow[0].col[0] == 174.0f / 255.0f && geom.glow[0].col[1] == 125.0f / 255.0f &&
               geom.glow[0].col[2] == 1.0f && geom.glow[0].parm[1] == in.ads_eased);
        assert(geom.glow[0].parm[2] == 1.0f && geom.glow[geom.glow_count - 1].parm[2] == 0.65f);
        if (stage == 0)
            slow = geom.shell[0];
        const float initial_alpha = geom.shell[sample_vertex].col[3];
        assert(initial_alpha > 0);
        in.time_sec = stage ? shell_first_peak[stage] * shell_period[stage] : 0.35f;
        vfx_sim_build(&in, &geom);
        assert(fabsf(geom.shell[sample_vertex].col[3] * shell_minimum[stage] - initial_alpha) < 1e-6f);
        in.time_sec = shell_period[stage];
        vfx_sim_build(&in, &geom);
        assert(fabsf(geom.shell[sample_vertex].col[3] - initial_alpha) < 1e-6f);
        in.time_sec = 0;
    }
    in.stage = 0;
    in.burst_active = true;
    in.burst_age = 0.05f;
    vfx_sim_build(&in, &geom);
    assert(geom.shell_count == 3264 && geom.shell[0].parm[3] == 1.0f);
    assert(geom.shell[0].parm[2] == shell_energy[0] + 1.25f);
    assert(geom.shell[0].col[0] == 171.0f / 255.0f);
    assert(memcmp(slow.uv, geom.shell[0].uv, sizeof(slow.uv)));
    in.burst_age = 0.50f;
    vfx_sim_build(&in, &geom);
    assert(geom.shell_count == 2832 && geom.shell[0].parm[3] == 0 && geom.shell[0].parm[2] == shell_energy[0]);
    assert(!memcmp(slow.uv, geom.shell[0].uv, sizeof(slow.uv)));
    in.base_pose.valid = false;
    vfx_sim_build(&in, &geom);
    assert(!geom.shell_count && geom.glow_count == 60);
    puts("PASS vent shell/glow: 14 nozzles, closed front mask, original top alpha, stage periods, fast burst and recessed glow");
}

static VfxFrameSnapshot snapshot(void)
{
    VfxFrameSnapshot s = {
        .sim = {.stage = 3, .time_sec = 1.5f, .burst_active = true, .burst_age = 0.07f,
                .cam_origin = {-10, 1, 5}, .cam_forward = {1, 0, 0}},
        .view = {1, 0, 0, 3, 0, 1, 0, -4, 0, 0, 1, 5, 0, 0, 0, 1},
        .projection = {2, 0, 0, 0, 0, 3, 0, 0, 0, 0, 4, 0, 0, 0, 0, 1}
    };
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&s.sim, i);
    assert(vfx_d3d9_prepare_snapshot(&s));
    return s;
}

static MockDevice device;

static void assert_restored(const MockDevice *d)
{
    const D3DVIEWPORT9 expected = {7, 10, 1280, 720, 0.05f, 0.98f};
    assert(d->captures == d->applies && !d->captured);
    assert(d->states[D3DRS_SRGBWRITEENABLE] && d->states[D3DRS_COLORWRITEENABLE] == 7);
    assert(!memcmp(&d->viewport, &expected, sizeof(expected)));
}

static void assert_released(MockDevice *d)
{
    assert(d->table.Reset == overlay_reset && d->refs == 1);
    for (unsigned i = 0; i < RESOURCE_COUNT; ++i)
        assert(!d->live[i]);
    assert(IDirect3DDevice9_Release(&d->iface) == 0);
}

static void test_drift_disabled(void)
{
    VfxDriftPool pool;
    VfxSimInput in = {.base_pose = identity_pose};
    for (unsigned i = 0; i < VFX_ATTACHMENT_COUNT; ++i)
        attach(&in, i);
    for (unsigned stage = 0; stage <= 3; ++stage) {
        in.stage = stage;
        in.burst_active = false;
        vfx_drift_reset(&pool);
        // Seed stale state to verify the tick clears both simulated and batched drift.
        pool.slots[0].active = true;
        in.drift_count = 1;
        geom.drift_count = 6;
        for (unsigned i = 0; i < 150; ++i) {
            in.time_sec = i * 0.02f;
            vfx_drift_tick(&pool, &in, 0.02f);
            assert(in.drift_count == 0 && !pool.slots[0].active);
            vfx_sim_build(&in, &geom);
            assert(geom.drift_count == 0);
        }
        in.burst_active = true;
        const float burst_ages[] = {0, 0.01f, 0.49f, 0.50f, 0.01f};
        for (unsigned i = 0; i < sizeof(burst_ages) / sizeof(*burst_ages); ++i) {
            in.burst_age = burst_ages[i];
            vfx_drift_tick(&pool, &in, i ? 0.02f : 0);
            assert(in.drift_count == 0);
            vfx_sim_build(&in, &geom);
            assert(geom.drift_count == 0);
        }
    }

    const float boundary_dt[] = {-0.01f, 0.251f, NAN, 0};
    for (unsigned i = 0; i < sizeof(boundary_dt) / sizeof(*boundary_dt); ++i) {
        in.base_pose.valid = i < 3;
        in.drift_count = 1;
        pool.has_prev_base = true;
        pool.slots[0].active = true;
        vfx_drift_tick(&pool, &in, boundary_dt[i]);
        assert(in.drift_count == 0 && !pool.has_prev_base && !pool.slots[0].active);
        vfx_sim_build(&in, &geom);
        assert(geom.drift_count == 0);
    }

    init_device(&device, false);
    vfx_d3d9_on_device(&device.iface, false);
    VfxFrameSnapshot frame = snapshot();
    frame.sim.base_pose = identity_pose;
    vfx_drift_tick(&pool, &frame.sim, 0);
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 5 && device.draw_mask == 0x1f && device.next_vertex == device.expected_vertices);
    assert_restored(&device);

    frame.sim.drift_count = 2;
    frame.sim.drift[0] = (VfxDriftParticle){
        .pos = {0, 10.18f, 0}, .radius = 0.06f, .age_norm = 0.2f, .seed = 0.25f, .heat = 2, .alpha = 0.4f
    };
    frame.sim.drift[1] = frame.sim.drift[0];
    frame.sim.drift[1].seed = 0.75f;
    vfx_sim_build(&frame.sim, &geom);
    assert(geom.drift_count == 2 * 6);
    assert(geom.drift[0].uv[2] != geom.drift[6].uv[2]);
    assert(geom.drift[0].parm[0] == frame.sim.drift[0].seed &&
           geom.drift[0].parm[1] == frame.sim.drift[0].age_norm &&
           geom.drift[0].parm[2] == frame.sim.drift[0].heat &&
           geom.drift[0].parm[3] == frame.sim.ads_eased);
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 11 && device.draw_mask == 0x3f && device.next_vertex == device.expected_vertices);
    assert_restored(&device);
    frame.has_vfx_bright = true;
    frame.vfx_bright_scale = 0;
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 11);
    assert_restored(&device);
    frame.vfx_bright_scale = expected_brightness = 2.f;
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 17 && device.draw_mask == 0x3f);
    assert_restored(&device);
    expected_brightness = 1.f;
    puts("PASS particle brightness: zero draws at 0%, all six peaks doubled at 200%");
    assert(vfx_d3d9_shutdown());
    assert_released(&device);
    puts("PASS drift: zero particles and vertices for all stages, kill bursts and reset boundaries; empty and manual D3D9 draws release all resources");
}

static void assert_gpu_facing(const VfxVertex *vertices, unsigned count)
{
    assert(count > geom.glow_count);
    assert(!memcmp(vertices, geom.glow, geom.glow_count * sizeof(*vertices)));
}

static void test_gpu_matrix(void)
{
    MockDevice *d = &device;
    init_device(d, false);
    vfx_d3d9_on_device(&d->iface, false);
    VfxFrameSnapshot s = snapshot();
    s.used_bones = true;
    const float ctx_vp[16] = {2, 0, 0, 6, 0, 3, 0, -12, 0, 0, 4, 20, 0, 0, 0, 1};
    const float gpu_vp[16] = {0, 2, 0, -2, 0, 0, 3, -18, 1.01f, 0, 0, 11.5f, 1, 0, 0, 12};
    memcpy(d->gpu_vp, gpu_vp, sizeof(gpu_vp));
    memcpy(d->expected_vp, gpu_vp, sizeof(gpu_vp));
    d->gpu_read_result = D3D_OK;
    VfxSimInput expected = s.sim;
    const float origin[3] = {-12, 1, 6}, forward[3] = {1, 0, 0};
    memcpy(expected.cam_origin, origin, sizeof(origin));
    memcpy(expected.cam_forward, forward, sizeof(forward));
    vfx_sim_build(&expected, &geom);
    d->inspect_vertices = assert_gpu_facing;
    vfx_d3d9_submit_frame(&s, NULL);
    VfxD3D9Stats stats = vfx_d3d9_get_stats();
    assert(d->gpu_reads == 1 && stats.last_used_gpu_vp && stats.last_used_bones);
    assert(stats.last_vp_w == 1280 && stats.last_vp_h == 720 && stats.last_vp_minz == 0.05f &&
           stats.last_vp_maxz == 0.98f && stats.last_total_verts == d->expected_vertices);

    d->inspect_vertices = NULL;
    s.used_bones = false;
    memcpy(d->expected_vp, ctx_vp, sizeof(ctx_vp));
    for (unsigned i = 0; i < 4; ++i) {
        memcpy(d->gpu_vp, gpu_vp, sizeof(gpu_vp));
        if (i == 0)
            d->gpu_vp[11] = NAN;
        else if (i == 1)
            d->gpu_vp[12] = 0;
        else if (i == 2)
            memset(d->gpu_vp + 4, 0, 4 * sizeof(float));
        else
            d->gpu_read_result = D3DERR_INVALIDCALL;
        vfx_d3d9_submit_frame(&s, NULL);
        stats = vfx_d3d9_get_stats();
        assert(d->gpu_reads == i + 2 && d->draws == 4 * (i + 2) && !stats.last_used_gpu_vp &&
               !stats.last_used_bones && !stats.consecutive_errors && stats.ready);
    }
    assert_restored(d);
    assert(vfx_d3d9_shutdown());
    assert_released(d);
    puts("PASS GPU c8..c11, billboard camera, viewport/bones stats and silent P * V fallback");
}

static void test_shell_eject_socket(void)
{
    const float local[3][4]={
        {-.81796366f,.492239f,-.29771832f,-.95f},
        {.46254203f,.87046009f,.16838677f,3.10f},
        {.34203845f,.00002703f,-.93968594f,-1.50f}
    };
    const float apex[3]={-.3086f,3.2226f,-.1751f};
    ShellEjectPool p={0};
    shell_eject_request(&p,1000);
    shell_eject_spawn(&p,local,151000);
    assert(p.next==1);
    for(int i=0;i<3;i++)
        assert(fabsf(p.items[0].origin[i]-apex[i]-.25f*p.items[0].basis[i][0])<1e-5f);
    shell_eject_request(&p,200000);
    shell_eject_spawn(&p,local,350001);
    assert(!p.pending && p.next==1);

    // Compiled idle and -59.8 degree crouch hold in Source camera space (+Y left).
    const float poses[2][3][4]={
        {{.34203845f,.00002703f,-.93968594f,19.819789f},
         {-.81796366f,.492239f,-.29771832f,-4.445323f},
         {.46254203f,.87046009f,.16838677f,-3.920959f}},
        {{.337418068f,.007288233f,-.941326668f,23.424508936f},
         {-.014182491f,.999895779f,.002657990f,-.382991351f},
         {.941247941f,.012453510f,.337486266f,-4.797728328f}}
    };
    for(int i=0;i<2;i++) {
        ShellEjectPool shots={0};
        shell_eject_request(&shots,1000000);
        shell_eject_spawn(&shots,poses[i],1000000);
        ShellEjectInstance start,mid,next;
        assert(shell_eject_sample(shots.items,1000000,&start));
        assert(shell_eject_sample(shots.items,1007000,&mid));
        assert(shell_eject_sample(shots.items,1007001,&next));
        assert(fabsf(mid.age_norm*shots.items[0].life-.007f)<1e-7f);
        assert(mid.mat[1][3]<start.mat[1][3] && next.mat[1][3]<mid.mat[1][3]);
        assert(start.mat[1][3]<0);
        printf("PASS shell socket pose %d minRight=%.6f, sub-ms travel\n",i,-start.mat[1][3]);
    }
}

static void test_device(bool fallback)
{
    MockDevice *d = &device;
    init_device(d, fallback);
    pbr_d3d9_set_pack_path(L"?:\\missing.fpack");
    vfx_d3d9_on_device(&d->iface, fallback);
    assert(!pbr_d3d9_is_ready() && pbr_d3d9_get_stats().failed);
    wchar_t tmp[MAX_PATH], bad[MAX_PATH];
    assert(GetTempPathW(MAX_PATH,tmp) && GetTempFileNameW(tmp,L"pbr",0,bad));
    FILE *pack = _wfopen(bad,L"wb");
    KMATHeader broken = {0};
    assert(pack && fwrite(&broken,sizeof(broken),1,pack)==1 && !fclose(pack));
    pbr_d3d9_set_pack_path(bad);
    assert(!pbr_d3d9_get_stats().pack_loaded && pbr_d3d9_get_stats().failed);
    assert(DeleteFileW(bad));
    assert(sizeof(shell_eject_vertices)/sizeof(shell_eject_vertices[0])==180 && sizeof(shell_eject_indices)/sizeof(WORD)==648);
    for(int i=0;i<648;i++) assert(shell_eject_indices[i]<180);
    for(int i=0;i<180;i++) {
        const float *v=shell_eject_vertices[i];
        assert(fabsf(v[3]*v[8]+v[4]*v[9]+v[5]*v[10])<.00001f);
        assert(fabsf(v[8]*v[8]+v[9]*v[9]+v[10]*v[10]-1)<.00001f && fabsf(v[11])==1);
    }
    assert(sizeof(shell_eject_col_ao)+sizeof(shell_eject_spc_gls)+sizeof(shell_eject_nml)<3*128*128*4);
    PBRFrameSnapshot shell_frame={.active=true,.shell_count=SHELL_EJECT_MAX};
    assert(pbr_d3d9_render_override(&d->iface,&shell_frame,NULL,NULL,NULL)==S_FALSE);
    assert(!d->captures && !d->draws);

    assert(vfx_d3d9_is_ready() && vfx_d3d9_is_healthy() && d->refs == 2 && d->table.Reset != overlay_reset);
    VfxFrameSnapshot s = snapshot();
    const unsigned generation = vfx_d3d9_get_stats().device_generation;
    d->viewport.Width = 0;
    vfx_d3d9_submit_frame(&s, NULL);
    assert(!d->captures && !d->draws && !d->created[VS]);
    d->viewport.Width = 1280;
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 4 && d->draw_mask == 0xf && d->expected_vertices == d->next_vertex);
    assert(d->locks == 1 && d->captures == 1 && d->live[TEXTURE] == 9);
    assert(d->created[VS] == 1 && d->created[PS] == 6 && d->created[DECL] == 1 &&
           d->created[VB] == 1 && d->created[STATE] == 1);
    for (unsigned i = 0; i < VFX_TEX_COUNT; ++i)
        assert(d->uploads[i] == vfx_tex_descs[i].mip_count);
    for (unsigned i = 0; i < 3; ++i)
        assert(d->muzzle_uploads[i] == 1u);
    assert(d->pool_attempts[D3DPOOL_MANAGED] == 6 && d->muzzle_pool_attempts[D3DPOOL_MANAGED] == 3);
    assert(d->updates == (fallback ? 9u : 0u) && d->default_textures == d->updates);
    assert_restored(d);
    D3DPRESENT_PARAMETERS params = {0};
    d->reject_reset = true;
    assert(IDirect3DDevice9_Reset(&d->iface, &params) == D3DERR_DEVICELOST);
    assert(!pbr_d3d9_is_ready());
    assert(!vfx_d3d9_is_ready() && !d->default_textures && !d->live[VB] && !d->live[STATE]);
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 4);
    d->reject_reset = false;
    assert(IDirect3DDevice9_Reset(&d->iface, &params) == D3D_OK);
    assert(d->reset_calls == 2 && d->overlay_reset_calls == 2 && !d->live[VB] && !d->live[STATE]);
    assert(vfx_d3d9_is_ready() && vfx_d3d9_get_stats().device_generation == generation + 1);
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 4);
    s = snapshot();
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 8 && d->created[VB] == 2 && d->created[STATE] == 2 && d->created[PS] == 6);
    assert(d->updates == (fallback ? 18u : 0u));
    for (unsigned i = 0; i < VFX_TEX_COUNT; ++i)
        assert(d->uploads[i] == vfx_tex_descs[i].mip_count * (fallback ? 2u : 1u));
    for (unsigned i = 0; i < 3; ++i)
        assert(d->muzzle_uploads[i] == (fallback ? 2u : 1u));
    assert_restored(d);

    d->reject_draw = true;
    for (unsigned i = 0; i < 3; ++i) {
        assert(vfx_d3d9_is_ready());
        vfx_d3d9_submit_frame(&s, NULL);
        assert_restored(d);
    }
    const VfxD3D9Stats stats = vfx_d3d9_get_stats();
    assert(stats.failed && !stats.ready && stats.consecutive_errors == 3 && stats.last_error == D3DERR_INVALIDCALL);
    assert(!vfx_d3d9_is_healthy() && !vfx_d3d9_is_ready());
    vfx_d3d9_submit_frame(&s, NULL);
    assert(d->draws == 11);
    assert(vfx_d3d9_shutdown());
    assert_released(d);
    printf("PASS %s: 6 BC3 padded mip uploads, 6 shaders, isolated draws, Reset chain/rebuild, error fallback, COM refs zero\n",
           fallback ? "SYSTEMMEM + UpdateTexture" : "MANAGED");
}

typedef void (*Slot)(void);
typedef struct {
    const Slot *vtable;
    void *calls[32];
    unsigned count;
    HANDLE latch;
    bool delay;
} MockQueue;

typedef LONG (SDK_THISCALL *RefMethod)(void *);
typedef void (SDK_THISCALL *InvokeMethod)(void *);

static void SDK_THISCALL enqueue(void *self, void *functor)
{
    MockQueue *q = self;
    const Slot *methods = *(const Slot **)functor;
    assert(q->count < 32 && methods[FUNCTOR_Dtor]);
    assert(((RefMethod)methods[FUNCTOR_AddRef])(functor) == 2);
    q->calls[q->count++] = functor;
    assert(((RefMethod)methods[FUNCTOR_Release])(functor) == 1);
}

static DWORD WINAPI drain_queue(void *self)
{
    MockQueue *q = self;
    assert(WaitForSingleObject(q->latch, 2000) == WAIT_OBJECT_0);
    if (q->delay)
        Sleep(12);
    for (unsigned i = 0; i < q->count; ++i) {
        void *functor = q->calls[i];
        const Slot *methods = *(const Slot **)functor;
        ((InvokeMethod)methods[FUNCTOR_Invoke])(functor);
        assert(((RefMethod)methods[FUNCTOR_Release])(functor) == 0);
    }
    q->count = 0;
    return 0;
}

static HANDLE start_drain(MockQueue *q, bool delay)
{
    q->delay = delay;
    q->latch = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(q->latch);
    HANDLE thread = CreateThread(NULL, 0, drain_queue, q, 0, NULL);
    assert(thread && SetEvent(q->latch));
    return thread;
}

static void join_drain(MockQueue *q, HANDLE thread)
{
    assert(WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0 && !q->count);
    assert(CloseHandle(thread) && CloseHandle(q->latch));
}

static void test_queue(void)
{
    init_device(&device, false);
    vfx_d3d9_on_device(&device.iface, false);
    VfxFrameSnapshot s = snapshot();
    const unsigned dropped = vfx_d3d9_get_stats().queue_drops;
    const Slot table[] = {[CALLQUEUE_QueueFunctorInternal] = (Slot)enqueue};
    MockQueue q = {.vtable = table};
    for (unsigned i = 0; i < 9; ++i)
        vfx_d3d9_submit_frame(&s, &q);
    assert(q.count == 8 && !device.draws && vfx_d3d9_get_stats().queue_drops == dropped + 1);
    MockQueue world_q = {.vtable = table};
    VfxFrameSnapshot w = s;
    w.pbr.world = true;
    for(unsigned i=0;i<32;i++) assert(vfx_d3d9_submit_frame(&w,&world_q));
    assert(!vfx_d3d9_submit_frame(&w,&world_q));
    join_drain(&world_q,start_drain(&world_q,false));
    assert(!device.draws);
    puts("PASS world queue isolated, saturation returns native fallback");
    join_drain(&q, start_drain(&q, false));
    assert(device.draws == 32);
    vfx_d3d9_submit_frame(&s, &q);
    vfx_d3d9_set_enabled(false);
    vfx_d3d9_set_enabled(true);
    join_drain(&q, start_drain(&q, false));
    assert(device.draws == 32);
    s = snapshot();
    for (unsigned i = 0; i < 8; ++i)
        vfx_d3d9_submit_frame(&s, &q);
    assert(q.count == 8);
    HANDLE draining = start_drain(&q, true);
    assert(vfx_d3d9_shutdown());
    join_drain(&q, draining);
    assert(device.draws == 32);
    assert_released(&device);
    puts("PASS retail CFunctor refs: 8-slot saturation, render-thread drain, menu invalidation and shutdown");
}

static void test_ini(void)
{
    wchar_t temp[MAX_PATH], path[MAX_PATH];
    assert(GetTempPathW(MAX_PATH, temp) > 0 && GetTempFileNameW(temp, L"vfx", 0, path));
    FILE *legacy = _wfopen(path, L"wb");
    assert(legacy && fputs("[flatline_evo]\noptic=1\nvfx_backend=pcf\nads_vk=5\noptic_vk=66\n"
                           "ads_toggle=1\nfov_zoom=0\none_kill_evo=1\n"
                           "skin_variant=2\nmetallic_pct=120\ngloss_pct=80\n", legacy) >= 0 &&
           fclose(legacy) == 0);
    AdsConfig config, loaded;
    assert(ads_config_load_ini(&config, path));
    assert(config.optic == 1 && config.ads_vk == 5 && config.optic_vk == 'B');
    assert(config.ads_toggle && !config.fov_zoom && config.one_kill_evo);
    assert(config.skin_variant == 2 && config.metal_pct == 120 && config.gloss_pct == 80);
    assert(ads_config_save_ini(&config, path));
    FILE *saved = _wfopen(path, L"rb");
    char text[512];
    assert(saved);
    const size_t count = fread(text, 1, sizeof(text) - 1, saved);
    assert(count > 0 && feof(saved) && fclose(saved) == 0);
    text[count] = '\0';
    assert(!strstr(text, "vfx_backend="));
    assert(ads_config_load_ini(&loaded, path));
    assert(loaded.optic == config.optic && loaded.ads_vk == config.ads_vk && loaded.optic_vk == config.optic_vk);
    assert(loaded.ads_toggle == config.ads_toggle && loaded.fov_zoom == config.fov_zoom &&
           loaded.one_kill_evo == config.one_kill_evo);
    assert(loaded.skin_variant == config.skin_variant && loaded.metal_pct == config.metal_pct &&
           loaded.gloss_pct == config.gloss_pct);
    assert(DeleteFileW(path));
    puts("PASS legacy vfx_backend=pcf is ignored, omitted on save, and other INI values round-trip");
}

static void test_pbr_emission(void)
{
    static const float levels[] = {.5f, 1.f, 1.5f, 2.f};
    for (unsigned skin = 0; skin < 4; ++skin) {
        assert(pbr_surfaces[skin].masked_lod_cut == (skin == 0 ? .20f : skin == 3 ? .1f : 0.f));
        assert(pbr_surfaces[skin].gold_env_gain == (skin == 0 ? .05f : 0.f));
        assert(pbr_surfaces[skin].indoor_trim == 0.f);
        assert(pbr_surfaces[skin].emission == 1.f);
        PBRFrameSnapshot frame = {.skin_variant = skin};
        for (unsigned stage = 0; stage < 4; ++stage) {
            for (int k = 0; k <= 2; ++k) {
                pbr_set_emission(&frame, stage, .5f * k);
                for (int c = 0; c < 3; ++c)
                    assert(fabsf(frame.instance_rgb[c] - levels[stage] * (1.f + .225f * k)) < 1e-6f);
                assert(fabsf(frame.main_tint_scale - levels[stage] * (1.f + .175f * k)) < 1e-6f);
            }
        }
    }
    puts("PASS PBR emission: 4 skins x 4 stages x 3 boosts, piston and body");
}

static void test_pbr_ammo(void)
{
    PBRFrameSnapshot s={0};
    assert(!s.has_ammo);
    s.has_ammo=true;
    const int cases[][5]={
        {-1,40,0,0,2},{0,40,0,0,2},{1,40,1,1,2},{9,40,9,1,2},{10,40,10,1,2},
        {11,40,11,2,2},{13,40,13,2,2},{14,40,14,2,1},{20,40,20,2,1},{21,40,21,3,1},
        {24,40,24,3,1},{25,40,25,3,0},{30,40,30,3,0},{31,40,31,4,0},{40,40,40,4,0},
        {11,35,11,2,2},{12,35,12,2,1},{21,35,21,3,1},{22,35,22,3,0},{35,35,35,4,0},
        {9,29,9,2,2},{10,29,10,2,1},{11,29,11,2,1},{17,29,17,3,1},{18,29,18,3,0},
        {24,99,24,1,2},{25,99,25,2,2},{33,99,33,2,2},{34,99,34,2,1},
        {100,120,99,4,0},{1,2,1,2,1},{41,0,41,4,0}};
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);++i) {
        const int *v=cases[i];
        s.ammo_clip=v[0];
        s.ammo_max=v[1];
        PBRAmmoDisplay a=pbr_ammo_display(&s);
        assert(a.clip==v[2] && a.lights==v[3] && a.tier==v[4]);
    }
}

static void test_muzzle_flash(void)
{
    VfxSimInput in = {.stage = 0, .time_sec = 0.5f, .cam_origin = {-12, 0, 0}, .cam_forward = {1, 0, 0},
                      .muzzle_pose = {.valid = true, .mat = {{1, 0, 0, 20}, {0, 1, 0, 2}, {0, 0, 1, -1}}},
                      .muzzle_active = false, .muzzle_age = 0.008f, .muzzle_seed = 0x12345678u};
    vfx_sim_build(&in, &geom);
    assert(!geom.muzzle_core_count && !geom.muzzle_cloud_count && !geom.muzzle_jet_count);

    in.muzzle_active = true;
    vfx_sim_build(&in, &geom);
    assert(geom.muzzle_cloud_count == 18 && geom.muzzle_jet_count == 12 && geom.muzzle_core_count == 6);
    finite_vertices(geom.muzzle_core, geom.muzzle_core_count, MAX_MUZZLE_CORE_VERTS);
    finite_vertices(geom.muzzle_cloud, geom.muzzle_cloud_count, MAX_MUZZLE_CLOUD_VERTS);
    finite_vertices(geom.muzzle_jet, geom.muzzle_jet_count, MAX_MUZZLE_JET_VERTS);
    const float hip_cloud_w = half_width(&geom.muzzle_cloud[0], &geom.muzzle_cloud[1]);
    const float hip_jet_w = half_width(&geom.muzzle_jet[0], &geom.muzzle_jet[1]);

    in.ads_eased = 1.0f;
    vfx_sim_build(&in, &geom);
    const float ads_cloud_w = half_width(&geom.muzzle_cloud[0], &geom.muzzle_cloud[1]);
    const float ads_jet_w = half_width(&geom.muzzle_jet[0], &geom.muzzle_jet[1]);
    assert(ads_cloud_w > 0.0f && ads_cloud_w < hip_cloud_w * 0.7f);
    assert(ads_jet_w > 0.0f && ads_jet_w < hip_jet_w * 0.7f);

    in.ads_eased = 0.0f;
    in.muzzle_age = 0.076f;
    vfx_sim_build(&in, &geom);
    assert(!geom.muzzle_core_count && !geom.muzzle_jet_count && !geom.muzzle_cloud_count);

    init_device(&device, false);
    vfx_d3d9_on_device(&device.iface, false);
    VfxFrameSnapshot frame = snapshot();
    frame.sim.muzzle_pose = in.muzzle_pose;
    frame.sim.muzzle_active = true;
    frame.sim.muzzle_age = 0.008f;
    frame.sim.muzzle_seed = 0x55AA1234u;
    frame.has_vfx_bright = true;
    frame.vfx_bright_scale = 0.0f; // Muzzle flash stays active even if evo VFX brightness is 0.
    vfx_d3d9_submit_frame(&frame, NULL);
    assert(device.draws == 3 && device.draw_mask == ((1u << 10) | (1u << 11) | (1u << 12)));
    assert_restored(&device);
    assert(vfx_d3d9_shutdown());
    assert_released(&device);
    init_device(&device,false);
    vfx_d3d9_on_device(&device.iface,false);
    frame=snapshot();
    frame.pbr.r99=true;
    frame.sim.muzzle_pose=in.muzzle_pose;
    frame.sim.muzzle_active=true;
    frame.sim.muzzle_age=.008f;
    frame.sim.muzzle_seed=123;
    vfx_d3d9_submit_frame(&frame,NULL);
    /* 4 R99 SMG layers: smoke (AlphaBlend) + base + twin fingers + sparks (Additive). */
    assert(device.draws==4 && device.draw_mask==((1u<<10)|(1u<<11)|(1u<<12)|(1u<<13)));
    assert_restored(&device);
    /* Multi-shot burst: older shot (180ms) keeps smoke/sparks alive while new shot (8ms) flashes. */
    frame.sim.r99_muzzle_count = 2;
    frame.sim.r99_muzzle_shots[0] = (R99MuzzleShot){.age=.18f,.origin={20,2,-1},.x={1,0,0},.y={0,1,0},.z={0,0,1},.seed=456};
    frame.sim.r99_muzzle_shots[1] = (R99MuzzleShot){.age=.008f,.origin={20,2,-1},.x={1,0,0},.y={0,1,0},.z={0,0,1},.seed=789};
    const float vp[16]={0,2,0,-2,0,0,3,-18,1.01f,0,0,11.5f,1,0,0,12};
    memcpy(device.gpu_vp,vp,sizeof(vp));
    memcpy(device.expected_vp,vp,sizeof(vp));
    device.gpu_read_result=D3D_OK;
    vfx_d3d9_submit_frame(&frame,NULL);
    assert(device.draws==8 && device.gpu_reads==2 && device.draw_mask==((1u<<10)|(1u<<11)|(1u<<12)|(1u<<13)));
    assert_restored(&device);
    frame.pbr.world=true;
    vfx_d3d9_submit_frame(&frame,NULL);
    assert(device.draws==8);
    assert(vfx_d3d9_shutdown());
    assert_released(&device);
    puts("PASS R99 wpn_muzzleflash_smg_FP 4-layer (AlphaBlend smoke + additive base/fingers/sparks), burst & GPU VP");
    puts("PASS muzzle flash: 3 additive layers (core/jet/cloud), lifetimes, ADS scale, independent of evo brightness, COM refs zero");
}

int main(void)
{
    assert(pbr_optic.masked_lod_cut == 0.f && pbr_optic.gold_env_gain == 0.f);
    test_pbr_emission();
    test_pbr_ammo();
    test_geometry();
    test_idle_curve();
    test_kill_lightning();
    test_independent_ports();
    test_plumes();
    test_shell_eject_socket();
    test_vent_shell_and_glow();
    test_muzzle_flash();
    test_drift_disabled();
    test_gpu_matrix();
    test_device(false);
    test_device(true);
    assert(!pbr_d3d9_get_stats().failed && !pbr_d3d9_is_ready());
    test_queue();
    test_ini();
    return 0;
}
#endif
