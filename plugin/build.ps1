param(
    [string]$Zig = (Join-Path $PSScriptRoot '..\..\l4d2_apex_flatline_toptier\tools\zig-windows-x86_64-0.14.0\zig.exe'),
    [ValidatePattern('^\d+\.\d+\.\d+$')]
    [string]$Version = '1.0.0'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Zig = (Resolve-Path -LiteralPath $Zig).Path
$outputTree = "build/v$Version"
$scratch = if ([version]$Version -ge [version]'0.17.3') {
    Join-Path $PSScriptRoot "work\v$Version\plugin-build"
} else {
    Join-Path $PSScriptRoot 'build'
}
$tempRoot = Join-Path $scratch 'tmp'
$versionedSources = Join-Path $tempRoot "v$Version"
$logRoot = Join-Path $PSScriptRoot "logs\v$Version"
$buildLog = Join-Path $logRoot 'build_plugin.log'

function Write-Log {
    param([string]$Message, [string]$Path = $buildLog)
    Write-Host $Message
    Add-Content -LiteralPath $Path -Encoding UTF8 -Value $Message
}

function Invoke-Checked {
    param([string]$Command, [string[]]$Arguments, [string]$Log = $buildLog)
    Write-Log ('> ' + [IO.Path]::GetFileName($Command) + ' ' + ($Arguments -join ' ')) $Log
    $savedErrorPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & $Command @Arguments 2>&1 | ForEach-Object { Write-Log "$_" $Log }
        $exitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $savedErrorPreference
    }
    Write-Log "Exit code: $exitCode" $Log
    if ($exitCode -ne 0) {
        throw "$Command exited with code $exitCode (see $Log)"
    }
}

function Write-VersionedSource {
    param([string]$Source, [string]$Marker)
    $original = [IO.File]::ReadAllText((Join-Path $PSScriptRoot $Source))
    if ([regex]::Matches($original, [regex]::Escape($Marker)).Count -ne 1) {
        throw "Expected one version marker in $Source"
    }
    $destination = Join-Path $versionedSources ([IO.Path]::GetFileName($Source))
    $updated = $original.Replace($Marker, $Marker.Replace('0.9.8', $Version))
    [IO.File]::WriteAllText($destination, $updated)
    return $destination
}

Push-Location $PSScriptRoot
$previousLocalCache = $env:ZIG_LOCAL_CACHE_DIR
$previousGlobalCache = $env:ZIG_GLOBAL_CACHE_DIR
$previousTemp = $env:TEMP
$previousTmp = $env:TMP
try {
    New-Item -ItemType Directory -Force -Path $versionedSources, $outputTree, $logRoot | Out-Null
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $scratch 'zig-local'
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $scratch 'zig-global'
    $env:TEMP = $tempRoot
    $env:TMP = $env:TEMP
    "$(Get-Date -Format o) Flatline build" | Set-Content -LiteralPath $buildLog -Encoding UTF8
    $zigVersion = & $Zig version
    if ($LASTEXITCODE -ne 0 -or $zigVersion -ne '0.14.0') {
        throw "Expected Zig 0.14.0, got '$zigVersion'"
    }
    Write-Log "Zig $zigVersion"
    # Materialize the version in build copies of the existing version-bearing sources.
    $pluginSource = Write-VersionedSource 'src/plugin_main.c' '#define PLUGIN_VERSION "0.9.8"'
    $smokeSource = Write-VersionedSource 'tests/test_plugin_smoke.c' '(instance), "0.9.8"));'
    $runtimeCheck = Write-VersionedSource 'tests/test_plugin_runtime.py' 'Kanouaya Skin 0.9.8 launch'
    $flags = @('cc', '-target', 'x86-windows-gnu', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-Isrc')
    $core = @('src/evo_state.c', 'src/ads_state.c')
    $audio = @('src/flatline_gunfire_mixer.c', 'src/flatline_audio_wasapi.c')
    $vfx = @('src/vfx_sim.c', 'src/vfx_d3d9.c', 'src/r99_evo.c')
    Invoke-Checked $Zig ($flags + @('-shared', $pluginSource) + $core + $vfx + $audio +
        @('-o', "$outputTree/Kanouaya_Skin.dll", '-luser32'))
    Invoke-Checked $Zig ($flags + @('-UNDEBUG', 'tests/test_evo_ads.c') + $core +
        @('-o', "$outputTree/test_evo_ads.exe"))
    Invoke-Checked $Zig ($flags + @('-UNDEBUG', '-Itests', $smokeSource, '-o', "$outputTree/test_plugin_smoke.exe"))
    Invoke-Checked $Zig ($flags + @('-UNDEBUG', 'tests/test_vfx_d3d9.c', 'src/ads_state.c') + $vfx +
        @('-o', "$outputTree/test_vfx_d3d9.exe"))

    Invoke-Checked $Zig ($flags + @('-UNDEBUG', '-DFL_AUDIO_TEST', 'tests/test_gunfire_audio.c') + $core + $vfx + $audio +
        @('-o', "$outputTree/test_gunfire_audio.exe", '-luser32'))
    Invoke-Checked $Zig ($flags + @('-UNDEBUG', 'tests/test_audio_route.c', 'src/flatline_gunfire_mixer.c',
        '-o', "$outputTree/test_audio_route.exe", '-luser32'))
    $pack = "$outputTree/kanouaya_flatline_sfx.ksfx"
    Invoke-Checked py @('-3.10','-B','audio/build.py',$pack)
    Invoke-Checked py @('-3.10','-B','pbr/compile.py','--check')
    $checks = @(
        @{ Log = 'test_audio_route.log'; Command = "./$outputTree/test_audio_route.exe"; Arguments = @() }
        @{ Log = 'test_gunfire_audio.log'; Command = "./$outputTree/test_gunfire_audio.exe"; Arguments = @($pack) }
        @{ Log = 'verify_sdk.log'; Command = 'py'; Arguments = @('-3.10', '-B', 'verify_sdk.py', '--check', 'src/sdk_offsets.h') }
        @{ Log = 'verify_pe.log'; Command = 'py'; Arguments = @('-3.10', '-B', 'verify_pe.py', "$outputTree/Kanouaya_Skin.dll", '--version', $Version) }
        @{ Log = 'test_evo_ads.log'; Command = "./$outputTree/test_evo_ads.exe"; Arguments = @() }
        @{ Log = 'test_lyt_retail.log'; Command = "./$outputTree/test_plugin_smoke.exe"; Arguments = @('--lyt-retail') }
        @{ Log = 'test_lyt_invalid.log'; Command = "./$outputTree/test_plugin_smoke.exe"; Arguments = @('--lyt-invalid') }
        @{ Log = 'test_lyt_late.log'; Command = "./$outputTree/test_plugin_smoke.exe"; Arguments = @('--lyt-late') }
        @{ Log = 'test_lyt.log'; Command = "./$outputTree/test_plugin_smoke.exe"; Arguments = @('--lyt') }
        @{ Log = 'test_plugin_smoke.log'; Command = "./$outputTree/test_plugin_smoke.exe"; Arguments = @() }
        @{ Log = 'test_vfx_d3d9.log'; Command = "./$outputTree/test_vfx_d3d9.exe"; Arguments = @() }
        @{ Log = 'test_plugin_runtime.log'; Command = 'py'; Arguments = @('-3.10', '-B', $runtimeCheck, "$outputTree/left4dead2/neko/kanouaya_skin.log") }
    )
    foreach ($check in $checks) {
        $destination = Join-Path $logRoot $check.Log
        "$(Get-Date -Format o) Flatline verification" | Set-Content -LiteralPath $destination -Encoding UTF8
        if ($check.Log -eq 'test_plugin_smoke.log') {
            $prevDebug = $env:FLATLINE_DEBUG
            try {
                $env:FLATLINE_DEBUG = '1'
                Invoke-Checked $check.Command $check.Arguments $destination
            } finally { $env:FLATLINE_DEBUG = $prevDebug }
        } else { Invoke-Checked $check.Command $check.Arguments $destination }
    }
    Copy-Item -LiteralPath "$outputTree/left4dead2/neko/kanouaya_skin.log" -Destination (Join-Path $logRoot 'runtime_fixture.log')
    $releaseDll = Join-Path (Split-Path $PSScriptRoot -Parent) 'release_v1\bin\neko\plugins\Kanouaya_Skin.dll'
    New-Item -ItemType Directory -Path (Split-Path $releaseDll -Parent) -Force | Out-Null
    Copy-Item -LiteralPath "$outputTree/Kanouaya_Skin.dll" -Destination $releaseDll -Force
    Write-Log 'PASS: unified plugin verification.'
} finally {
    $env:ZIG_LOCAL_CACHE_DIR = $previousLocalCache
    $env:ZIG_GLOBAL_CACHE_DIR = $previousGlobalCache
    $env:TEMP = $previousTemp
    $env:TMP = $previousTmp
    Pop-Location
}
