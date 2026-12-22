param(
    [string]$Zig = 'zig',
    [ValidatePattern('^\d+\.\d+\.\d+$')]
    [string]$Version = '0.35.56',
    [switch]$TestsOnly
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Push-Location $PSScriptRoot
try {
    $zigVersion = & $Zig version
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to run '$Zig version'. Install Zig 0.14.0 or pass -Zig <path-to-zig.exe>."
    }
    Write-Host "Using Zig $zigVersion"

    $outDir = Join-Path $PSScriptRoot "build\v$Version"
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null

    $flags = @('cc', '-target', 'x86-windows-gnu', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-Isrc')
    $core = @('src/evo_state.c', 'src/ads_state.c')

    # Pure-code unit tests (zero generated binary asset headers required)
    Write-Host 'Building pure-code unit tests...'
    & $Zig @flags -UNDEBUG tests/test_audio_route.c src/flatline_gunfire_mixer.c -o "$outDir/test_audio_route.exe" -luser32
    if ($LASTEXITCODE -ne 0) { throw 'test_audio_route build failed' }
    & "$outDir/test_audio_route.exe"
    if ($LASTEXITCODE -ne 0) { throw 'test_audio_route failed' }

    if (Test-Path (Join-Path $PSScriptRoot 'src/vent_anim_data.h')) {
        & $Zig @flags -UNDEBUG tests/test_evo_ads.c @core -o "$outDir/test_evo_ads.exe"
        if ($LASTEXITCODE -ne 0) { throw 'test_evo_ads build failed' }
        & "$outDir/test_evo_ads.exe"
        if ($LASTEXITCODE -ne 0) { throw 'test_evo_ads failed' }
    } else {
        Write-Host 'Note: skipped test_evo_ads (requires optional generated src/vent_anim_data.h).'
    }

    Write-Host 'PASS: pure-code unit tests built and passed.'
    if ($TestsOnly) { return }

    # Full DLL build requires generated asset headers + compiled PBR shader header
    $requiredGenerated = @(
        'src/pbr_shaders_cso.h',
        'src/vfx_textures_dds.h',
        'src/vfx_muzzle_assets.h',
        'src/ammo_display_assets.h',
        'src/vfx_vent_shell_mesh.h',
        'src/vent_anim_data.h',
        'src/shell_eject_assets.h'
    )
    $missing = $requiredGenerated | Where-Object { -not (Test-Path (Join-Path $PSScriptRoot $_)) }
    if ($missing.Count -gt 0) {
        throw ("Missing generated headers required for full DLL build: " + ($missing -join ', ') +
               ". Run 'py -3 pbr/compile.py' for pbr_shaders_cso.h, or use -TestsOnly for pure-code tests.")
    }

    $tmpDir = Join-Path $outDir 'tmp'
    New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
    $pluginSrc = Join-Path $tmpDir 'plugin_main.c'
    $orig = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'src/plugin_main.c'))
    [IO.File]::WriteAllText($pluginSrc, $orig.Replace('#define PLUGIN_VERSION "0.9.8"', "#define PLUGIN_VERSION `"$Version`""))

    $vfx = @('src/vfx_sim.c', 'src/vfx_d3d9.c')
    $audio = @('src/flatline_gunfire_mixer.c', 'src/flatline_audio_wasapi.c')

    & $Zig @flags -shared $pluginSrc @core @vfx @audio -o "$outDir/Kanouaya_Skin.dll" -luser32
    if ($LASTEXITCODE -ne 0) { throw 'Kanouaya_Skin.dll build failed' }

    Write-Host "PASS: built $outDir/Kanouaya_Skin.dll"
} finally {
    Pop-Location
}
