$ErrorActionPreference='Stop'
$zig=(Resolve-Path 'F:/Gemini/l4d2_apex_flatline_toptier/tools/zig-windows-x86_64-0.14.0/zig.exe').Path
Set-Location $PSScriptRoot
$env:ZIG_LOCAL_CACHE_DIR="$pwd\work\v1.2.0\plugin-build\zig-local"
$env:ZIG_GLOBAL_CACHE_DIR="$pwd\work\v1.2.0\plugin-build\zig-global"
$flags=@('cc','-target','x86-windows-gnu','-std=c11','-O2','-Wall','-Wextra','-Werror','-UNDEBUG','-Isrc')
$common=@('src/ads_state.c','src/plugin_config.c','src/evo_state.c','src/vfx_sim.c','src/r99_evo.c','src/flatline_gunfire_mixer.c','-luser32')
$pack=(Resolve-Path '../release_v1/bin/neko/plugins/kanouaya_r99/audio/kanouaya_r99_sfx.ksfx').Path
foreach($id in @('evo','ads','audio')){
 $exe="build/v1.2.0/test_r99_$id.exe"
 $extra=switch($id){'evo' {$common;'src/flatline_audio_wasapi.c';'-DFL_AUDIO_TEST='} 'ads' {'src/ads_state.c','src/plugin_config.c';'-luser32'} 'audio' {$common;'src/weapon_registry.c';'src/plugin_log.c';'src/plugin_menu.c';'src/weapon_runtime.c';'src/weapon_events.c';'src/weapon_audio.c';'src/vfx_d3d9.c'}}
 & $zig @flags "tests/test_r99_$id.c" @extra -o $exe
 if($LASTEXITCODE){exit $LASTEXITCODE}
 if($id -eq 'ads'){& "./$exe"}else{& "./$exe" $pack}
 if($LASTEXITCODE){exit $LASTEXITCODE}
}

