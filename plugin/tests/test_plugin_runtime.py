"""Check plugin diagnostics written during the x86 DLL smoke scenarios."""

from pathlib import Path
import os
import re
import shutil
import subprocess
import sys


# Reuse the x86 ABI fixture and load the actual version-stamped candidate DLL.
FIRE_FIXTURE = r"""
#define main legacy_smoke_main
#include "test_plugin_smoke.c"
#undef main

static void calc(ViewModel *target, const float angles[3])
{
    const unsigned calls = calc_calls;
    METHOD(CalcViewModelView, target, PVM_CalcViewModelView)(target, &player, camera_pos, angles);
    assert(calc_calls == calls + 1);
}

static void seed_fire(int base, int layer)
{
    vm.sequence = base;
    vm.layer_sequence = layer;
    set_vm_layer(&vm, layer);
    vm.vm_layers[1] = vm.vm_layers[0];
    vm.vm_layers[1].owner = &vm_second;
    vm.vm_layers[2] = vm.vm_layers[0];
    vm.vm_layers[2].sequence = base;
    vm.vm_layers[2].owner = NULL;
}

static void check_fire(int base, int layer, int owned_layer, int foreign_layer, int owned_base)
{
    assert(vm.sequence == base && vm.layer_sequence == layer);
    assert(vm.vm_layers[0].sequence == owned_layer && vm.vm_layers[1].sequence == foreign_layer);
    assert(vm.vm_layers[2].sequence == owned_base && !vm.vm_layers[2].owner);
    assert(vm.vm_layers[0].weight == 1.0f && vm.vm_layers[0].cycle == 0.25f &&
           vm.vm_layers[0].order == 0 && vm.vm_layers[0].owner == &vm);
}

static void test_fire_rewrite(void)
{
    const int bases[] = {VM_SEQ_FIRE, VM_SEQ_FIRE_VAR1, VM_SEQ_FIRE_VAR2};
    const int layers[] = {VM_SEQ_FIRE_LAYER, VM_SEQ_FIRE_VAR1_LAYER, VM_SEQ_FIRE_VAR2_LAYER};
    for (unsigned i = 0; i < ARRAY_COUNT(layers); ++i) {
        keys[VK_XBUTTON2] = true;
        seed_fire(bases[i], layers[i]);
        frame(80);
        near(frame(80), fov_at(1.15), 2e-5);
        check_fire(bases[i], layers[i], VM_SEQ_ADS_FIRE_LAYER, layers[i], VM_SEQ_ADS_FIRE);
        seed_fire(layers[i], bases[i]);
        calc(&vm, fake_engine_angles);
        assert(last_calc_sequence == layers[i]);
        check_fire(layers[i], bases[i], VM_SEQ_ADS_FIRE, bases[i], VM_SEQ_ADS_FIRE_LAYER);

        seed_fire(bases[i], layers[i]);
        weapon_entity.reload = 1;
        calc(&vm, fake_engine_angles);
        check_fire(bases[i], layers[i], layers[i], layers[i], bases[i]);
        weapon_entity.reload = 0;
        player.incap = 1;
        calc(&vm, fake_engine_angles);
        check_fire(bases[i], layers[i], layers[i], layers[i], bases[i]);
        player.incap = 0;
        player.life = 1;
        calc(&vm, fake_engine_angles);
        check_fire(bases[i], layers[i], layers[i], layers[i], bases[i]);
        player.life = 0;
        calc(&vm, fake_engine_angles);
        check_fire(bases[i], layers[i], VM_SEQ_ADS_FIRE_LAYER, layers[i], VM_SEQ_ADS_FIRE);

        keys[VK_XBUTTON2] = false;
        frame(80);
        near(frame(80), 90.0, 1e-6);
        check_fire(bases[i], layers[i], VM_SEQ_FIRE_LAYER, layers[i], VM_SEQ_FIRE);
        assert(last_calc_sequence == bases[i]);
        seed_fire(VM_SEQ_ADS_FIRE_LAYER, VM_SEQ_ADS_FIRE);
        calc(&vm, fake_engine_angles);
        assert(last_calc_sequence == VM_SEQ_ADS_FIRE_LAYER);
        check_fire(VM_SEQ_ADS_FIRE_LAYER, VM_SEQ_ADS_FIRE, VM_SEQ_FIRE, VM_SEQ_ADS_FIRE, VM_SEQ_FIRE_LAYER);
    }
    puts("PASS ADS overlay-only sequence rewrites: all 6 source IDs, both netvars unchanged, null/foreign owner, exit and reload/incap/dead");
}

static void check_hip_calc(ViewModel *target, const float angles[3], unsigned extra_set_calls)
{
    const unsigned origins = local_origin_sets, rotations = local_angles_sets;
    calc(target, angles);
    assert(!memcmp(last_eye_pos, camera_pos, sizeof(last_eye_pos)));
    assert(!memcmp(last_eye_ang, angles, sizeof(last_eye_ang)));
    assert(local_origin_sets == origins + 1 + extra_set_calls &&
           local_angles_sets == rotations + 1 + extra_set_calls);
    if (!extra_set_calls) {
        for (unsigned i = 0; i < 3; ++i) {
            near(target->local_origin[i], camera_pos[i] + walk_bob[i], 1e-6);
            near(target->local_angles[i], angles[i] + mouse_lag[i], 1e-6);
        }
    }
}

static void test_hipfire_calc(void)
{
    fake_engine_angles[0] = 0.0f;
    fake_engine_angles[1] = 0.0f;
    fake_engine_angles[2] = 0.0f;
    vm.sequence = VM_SEQ_FIRE;
    vm.anim_overlay_count = 0;
    frame(100);
    const unsigned gets = get_view_angles_calls, sets = set_view_angles_calls;
    const ViewSetup small_hit = punch_frame(10, -0.5f, 1.5f, -1.25f);
    near(small_hit.angles[0], -0.5, 1e-7);
    near(small_hit.angles[1], 1.5, 1e-7);
    near(small_hit.angles[2], -1.25, 1e-7);
    check_hip_calc(&vm, small_hit.angles, 0);

    const ViewSetup tank_idle = punch_frame(10, -15.0f, 1.5f, -1.25f);
    near(tank_idle.angles[0], -15.0, 1e-7);
    check_hip_calc(&vm, tank_idle.angles, 0);
    punch_frame(20, -2.0f, 0, 0); // Tank recovery must not count as a shot.
    const ViewSetup jump = punch_frame(30, -7.0f, 1.5f, -1.25f); // No event or clip delta.
    near(jump.angles[0], -2.1, 1e-6);
    near(jump.angles[1], 0.30, 1e-7);
    assert(jump.angles[2] == 0.0f);
    check_hip_calc(&vm, jump.angles, 1);
    for (unsigned i = 0; i < 3; ++i)
        near(vm.local_angles[i], mouse_lag[i], 1e-6); // Strip the residual, not native lag/roll.
    const double rad = 0.0174532925199433;
    const double p = mouse_lag[0] * rad, y = mouse_lag[1] * rad;
    const double fwd[] = {cos(p) * cos(y), cos(p) * sin(y), -sin(p)};
    for (unsigned i = 0; i < 3; ++i)
        near(vm.local_origin[i], camera_pos[i] + walk_bob[i] - 0.28 * fwd[i], 1e-6);
    ViewModel other = {.vtable = vm_slots};
    check_hip_calc(&other, jump.angles, 0);
    const ViewSetup kick = punch_frame(10, -4.49f, 1.5f, -1.25f);
    near(kick.angles[0], -4.49 * 0.30, 1e-6);
    assert(kick.angles[2] == 0.0f);
    check_hip_calc(&vm, kick.angles, 1);
    assert(vm.local_origin[0] < camera_pos[0] + walk_bob[0] - 0.28f &&
           vm.local_angles[0] < mouse_lag[0] &&
           fabsf(vm.local_angles[1] - mouse_lag[1]) > 0.01f &&
           fabsf(vm.local_angles[2] - mouse_lag[2]) > 0.01f);

    const float hit_pitches[] = {2.5f, -15.0f};
    for (unsigned i = 0; i < ARRAY_COUNT(hit_pitches); ++i) {
        const ViewSetup hit = punch_frame(10, hit_pitches[i], 1.5f, -1.25f);
        assert(hit.angles[0] == hit_pitches[i] && hit.angles[1] == 1.5f && hit.angles[2] == -1.25f);
        check_hip_calc(&vm, hit.angles, 1); // Existing weapon spring is still model-only.
    }
    weapon_entity.reload = 1;
    const ViewSetup reload = punch_frame(10, -0.5f, 1.5f, -1.25f);
    check_hip_calc(&vm, reload.angles, 0);
    weapon_entity.reload = 0;
    set_vm_layer(&vm, VM_SEQ_MELEE_LAYER);
    const ViewSetup shove = punch_frame(10, -0.5f, 1.5f, -1.25f);
    check_hip_calc(&vm, shove.angles, 0);
    vm.anim_overlay_count = 0;
    for (unsigned i = 0; i < 15; ++i)
        punch_frame(100, 0, 0, 0);
    const ViewSetup expired = punch_frame(10, -0.5f, 1.5f, -1.25f);
    assert(expired.angles[0] == -0.5f && expired.angles[1] == 1.5f && expired.angles[2] == -1.25f);
    check_hip_calc(&vm, expired.angles, 0);
    punch_frame(10, 0, 0, 0);
    assert(get_view_angles_calls == gets && set_view_angles_calls == sets && fake_engine_angles[0] == 0.0f);
    puts("PASS hipfire OverrideView 70/80/100 and airborne punch trigger; CalcViewModelView native input, post-original setters, idle/reload/shove");
}

int main(void)
{
    wchar_t ini[1024], log[1024];
    make_path(ini, L"left4dead2\neko\kanouaya_flatline.ini");
    make_path(log, L"left4dead2\neko\kanouaya_skin.log");
    _wremove(ini);
    _wremove(log);
    install_fixtures();
    HMODULE dll = load_plugin();
    engine_factory_ready = client_factory_ready = true;
    event_table_ready = classes_ready = late_cvars_registered = true;
    fake_client_engine = &engine;
    METHOD(Launch, instance, L4N_OnGameLaunch)(instance);
    module_loaded("engine");
    module_loaded("client");
    METHOD(HudProcessInput, &client, CLIENT016_HudProcessInput)(&client, true);
    assert(game_listener && mode_slots[CLIENTMODE_OverrideView] != (Slot)original_override);
    frame(20);
    assert(vm_slots[PVM_CalcViewModelView] != preexisting_calc);
    test_fire_rewrite();
    test_hipfire_calc();

    // Retain ADS pitch recovery and tactical reload coverage on the loaded DLL.
    fake_engine_angles[2] = 3.28484f;
    keys[VK_XBUTTON2] = true;
    frame(80);
    near(frame(80), fov_at(1.15), 2e-5);
    test_ads_camera_punch();
    test_retail_reload_and_overlay_melee();
    assert(FreeLibrary(dll));
    return 0;
}
"""


def check_v0201_dll(candidate):
    candidate = candidate.resolve(strict=True)
    plugin = candidate.parents[2]
    project = plugin.parents[1]
    version = candidate.parent.name
    scratch = plugin.parent / "work" / version / "plugin-build"
    fixture_dir = scratch / "fire-runtime"
    fixture_dir.mkdir(exist_ok=True)
    source = fixture_dir / "test_fire_runtime.c"
    executable = fixture_dir / "test_fire_runtime.exe"
    source.write_text(FIRE_FIXTURE.lstrip(), encoding="ascii")
    env = dict(os.environ, TEMP=str(fixture_dir), TMP=str(fixture_dir),
               ZIG_LOCAL_CACHE_DIR=str(scratch / "zig-local"),
               ZIG_GLOBAL_CACHE_DIR=str(scratch / "zig-global"))
    zig = project / "tools/zig-windows-x86_64-0.14.0/zig.exe"
    # Select build.ps1's version-stamped smoke copy, not the original template.
    command = [str(zig), "cc", "-target", "x86-windows-gnu", "-std=c11", "-O2",
               "-Wall", "-Wextra", "-Werror", "-UNDEBUG", "-I" + str(plugin / "src"),
               "-I" + str(scratch / "tmp" / version), "-I" + str(plugin / "tests"),
               str(source), "-o", str(executable)]
    print(">", subprocess.list2cmdline(command), flush=True)
    subprocess.run(command, cwd=fixture_dir, env=env, check=True)
    shutil.copyfile(candidate, fixture_dir / candidate.name)
    print(">", executable, flush=True)
    subprocess.run([str(executable)], cwd=fixture_dir, check=True)


if len(sys.argv) == 3 and sys.argv[1] == "--fire-dll":
    check_v0201_dll(Path(sys.argv[2]))
    raise SystemExit(0)

log_path = Path(sys.argv[1])
log = log_path.read_text(encoding="utf-8")
restored = re.findall(r"Flatline skin restored=(\d+)", log)
assert restored and restored[0] == "0" and restored[-1] == "3", restored
diag = [x for x in log.splitlines() if "EvoDiag event=" in x]
for reason in ("unclassified", "aborted", "missing_weapon", "wrong_weapon", "no_attacker", "other_attacker"):
    assert any(f'result={reason} victim="(4)Jockey__"' in row and "before=80 after=80" in row for row in diag), reason
assert "EvoDiag limited local=0" in log
assert sum('result=other_attacker victim="(4)Jockey__"' in row for row in diag) <= 20
assert any('local=1 result=credited victim="Hunter"' in row and "via=name kind=special before=80 after=100" in row for row in diag)
assert any("event=tank_killed local=1 result=upgrade " in row and "before=100 after=100" in row for row in diag)
assert any("event=tank_killed local=1 result=duplicate " in row and "before=100 after=100" in row for row in diag)
assert any("event=tank_killed local=1 result=upgrade " in row and "before=23 after=20" in row for row in diag)
print("PASS EvoDiag rejection, local scoring, boss precedence, duplicate, text and rate limit")


def checked_pointer(pattern):
    assert any(int(address, 16) for address in re.findall(pattern + r"(?:0[xX])?([0-9a-fA-F]+)", log)), pattern


assert "Kanouaya Skin 0.9.8 launch" in log
assert "DrawModelExecute hook installed slot=19" in log
assert "netvar DT_TerrorPlayer.m_vecPunchAngle offset=4612 (0x1204) recv_type=2" in log
assert "netvar DT_BaseViewModel.m_nSequence offset=2212 (0x8A4) recv_type=0" in log
assert "netvar DT_BaseViewModel.m_nLayerSequence offset=2996 (0xBB4) recv_type=0" in log
arms_locks = re.findall(r"ADS arms lock first frame: ([^\n]*)", log)
assert len(arms_locks) == 1 and re.fullmatch(
    r"source=vm_c9c gun_bones=3 matched=2 parent_chain=1 fallback=0 delta=0\.00000 reused=1", arms_locks[0],
), arms_locks
active = log.index("VFX active backend=d3d9")
inactive = log.index("VFX d3d9 inactive failed=1 hr=0x", active)
assert active < inactive
first_frames = re.findall(r"VFX d3d9 first frame: ([^\n]*)", log)
assert len(first_frames) == 1 and re.fullmatch(
    r"matrix=gpu_c8 bones=1 viewport=1280x720\(0\.050\.\.0\.980\) verts=[1-9]\d* draws=[1-9]\d*",
    first_frames[0],
), first_frames
assert "sound precache mask=0x1FFF expected=0x1FFF" in log
assert "FlatlinePBR" not in log and "parameter=$emissiontint" not in log
assert "parameter=$emissiveblend" not in log
for name, original in (("l4n_vm_sway", 2), ("l4n_vm_allow_movex", 1), ("l4n_vm_allow_camera_animation", 3)):
    checked_pointer(rf"ADS cvar {name} bound=1 cvar=")
    edges = re.findall(rf"ADS cvar {name} (suppressed original={original} value=0|restored value={original})\n", log)
    assert len(edges) >= 4 and edges == [f"suppressed original={original} value=0", f"restored value={original}"] * (len(edges) // 2), name
for name in ("flatline_s4_glow_slow", "flatline_s4_glow_fast"):
    match = re.search(rf"emission material=\S+/{name} bound=1 var=(\w+) parameter=\$color2", log)
    assert match and int(match[1], 16), name

bindings = {"callpair": {}, "prologue": {}}
for original, origin, angles, path in re.findall(
    r"CalcViewModelView hook table=\S+ slot=222 original=(\w+) "
    r"SetLocalOrigin=(\w+) SetLocalAngles=(\w+) path=(\w+)", log,
):
    entry, setters = int(original, 16), (int(origin, 16), int(angles, 16))
    assert entry and all(setters) and setters[0] != setters[1]
    assert bindings[path].setdefault(entry, setters) == setters
assert len(bindings["callpair"]) == 2 and bindings["callpair"] == bindings["prologue"]
assert len(set(bindings["callpair"].values())) == 1
assert "path=unresolved" not in log

for score, stage, action in ((20, 1, "LEVELUP"), (40, 1, "PULSE"), (60, 2, "LEVELUP"),
                             (80, 2, "PULSE"), (100, 3, "LEVELUP"), (120, 3, "ENCORE")):
    assert re.search(rf"score={score} tier={score // 20} stage={stage} encore=\d+ action=EVO_TRIGGER_{action}", log)
assert "HUD simulate delta=20 score=20 tier=1 stage=1 encore=0 action=EVO_TRIGGER_LEVELUP" in log
assert "deferred_evo" in log and "map_transitioning cleared on active gameplay frame" in log
assert "HUD score reset level=" in log
reload_blocks = re.split(
    r"reload start clip=(-?\d+) pre_clip=(\d+) shots=(\d+) tactical_opt=([01]) mode=(tactical|empty)\n", log
)
retail_reloads = []
for i in range(1, len(reload_blocks), 6):
    clip, pre_clip, shots, option, mode, body = reload_blocks[i:i + 6]
    applied = re.findall(r"reload tactical applied ([^\n]*)", body)
    assert len(applied) <= 1 and (mode == "tactical" or not applied), (mode, applied)
    assert clip != "40", reload_blocks[i:i + 5]
    if clip == "0":
        retail_reloads.append((pre_clip, shots, option, mode, applied))
layer_swap = ["overlays=1"]
assert retail_reloads == [
    ("25", "0", "1", "tactical", layer_swap),
    ("0", "0", "1", "empty", []),
    ("0", "1", "1", "empty", []),
    ("1", "0", "1", "tactical", layer_swap),
    ("2", "0", "1", "tactical", layer_swap),
    ("25", "0", "0", "empty", []),
], retail_reloads
assert "HUD low_ammo_cue=0" in log and "HUD low_ammo_cue=1" in log
disabled_tac = log.index("HUD tactical_reload=0")
reenabled_tac = log.index("HUD tactical_reload=1", disabled_tac)
assert "reload start clip=0 pre_clip=25 shots=0 tactical_opt=0 mode=empty" in log[disabled_tac:reenabled_tac]
enabled = log.index("HUD one_kill_evo=1")
disabled = log.index("HUD one_kill_evo=0", enabled)
kills = re.findall(
    r"infected_death delta=\d+ score=(\d+) tier=\d+ stage=(\d+) encore=(\d+) action=EVO_TRIGGER_(\w+)",
    log[enabled:disabled],
)
assert kills == [("20", "1", "0", "LEVELUP"), ("40", "1", "0", "PULSE"),
                 ("60", "2", "0", "LEVELUP"), ("80", "2", "0", "PULSE")], kills
assert "L4N destructor: hooks restored=1" in log
print("PASS x86 runtime logs: D3D9 active/failure, GPU/bones frame, setters, punch netvar, "
      "2 shell bindings, 3 ConVars, evolution, layer sequence netvar and six retail reload cases")

if log_path.resolve().parents[2].name == "v0.20.1":
    check_v0201_dll(log_path.resolve().parents[2] / "flatline_evo.dll")
