[CmdletBinding()]
param(
    [string]$Zig,
    [switch]$CompileOnly,
    [switch]$SkipCompile,
    [string]$Python,
    [string]$ReShadeSDK = 'native\vendor\reshade',
    [string]$FidelityFXSDK = 'native\vendor\fidelityfx',
    [string]$UE4SSArchive = '.qa\native02\UE4SS_v4.0.0.zip',
    [switch]$ProbeEyes,
    [switch]$HardwareTest
)
$ErrorActionPreference = 'Stop'
if ($CompileOnly -and $SkipCompile) { throw 'Conflicting build modes' }
$root = Split-Path -Parent $PSScriptRoot
$oldGlobal = $env:ZIG_GLOBAL_CACHE_DIR
$oldLocal = $env:ZIG_LOCAL_CACHE_DIR
Push-Location -LiteralPath $root
function Assert-RcvrExit([string]$step) {
    if ($LASTEXITCODE -ne 0) { throw "$step failed ($LASTEXITCODE)" }
}
function New-RcvrIcon([string]$file) {
    # Monogram shared with Launcher.cs. PNG-compressed frames in an ICO.
    $frames = foreach ($s in 16,32,48,64,128,256) {
        $bitmap = [Drawing.Bitmap]::new($s,$s)
        $g = [Drawing.Graphics]::FromImage($bitmap)
        $buffer = [IO.MemoryStream]::new()
        $pen = [Drawing.Pen]::new([Drawing.Color]::FromArgb(120,244,195),5)
        try {
            $g.Clear([Drawing.Color]::FromArgb(16,25,32))
            $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
            $g.ScaleTransform(($s / 64),($s / 64))
            $pen.LineJoin = 'Round'
            $pen.StartCap = 'Round'
            $pen.EndCap = 'Round'
            $g.DrawLines($pen,[Drawing.Point[]]@([Drawing.Point]::new(9,29),[Drawing.Point]::new(17,17),
                [Drawing.Point]::new(47,17),[Drawing.Point]::new(55,29),[Drawing.Point]::new(9,29)))
            $g.DrawLine($pen,13,39,51,39)
            $g.DrawLine($pen,22,49,42,49)
            $bitmap.Save($buffer,[Drawing.Imaging.ImageFormat]::Png)
            [pscustomobject]@{Size = [byte]($s % 256); Bytes = $buffer.ToArray()}
        } finally { $g.Dispose(); $bitmap.Dispose(); $pen.Dispose(); $buffer.Dispose() }
    }
    $writer = [IO.BinaryWriter]::new([IO.File]::Create($file))
    try {
        $writer.Write([uint16]0); $writer.Write([uint16]1); $writer.Write([uint16]$frames.Count)
        $offset = 6 + 16 * $frames.Count
        foreach ($frame in $frames) {
            $writer.Write($frame.Size); $writer.Write($frame.Size); $writer.Write([uint16]0)
            $writer.Write([uint16]1); $writer.Write([uint16]32)
            $writer.Write([int]$frame.Bytes.Length); $writer.Write([int]$offset)
            $offset += $frame.Bytes.Length
        }
        foreach ($frame in $frames) { $writer.Write([byte[]]$frame.Bytes) }
    } finally { $writer.Dispose() }
}
try {
    Add-Type -AssemblyName System.Drawing
    # Never package a metadata-only observer in a user-facing release.
    $work = if ($ProbeEyes) { '.qa\native11\probe' } else { '.qa\native03' }
    $stage = "$work\stage"
    $name = 'RCVR-Native-0.9.22'
    $out = if ($ProbeEyes) { "$work\$name" } else { "build\$name" }
    foreach ($folder in $stage,"$work\core",".qa\native11",".qa\native\zigcache",".qa\native\ziglocal") {
        $null = New-Item -ItemType Directory -Force -Path $folder
    }
    $env:ZIG_GLOBAL_CACHE_DIR = (Resolve-Path ".qa\native\zigcache").Path
    $env:ZIG_LOCAL_CACHE_DIR = (Resolve-Path ".qa\native\ziglocal").Path
    $specs = @('core_test','stereo_test','xr_test','rig_test','gesture_test','avatar_test')
    if (!$SkipCompile) {
        if (!$Zig) {
            $Zig = ".qa\native\toolchain\ziglang\zig.exe"
            if (!(Test-Path -LiteralPath $Zig)) { $Zig = (Get-Command zig.exe).Source }
        }
        $compiler = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
        $flags = @('c++','-std=c++17','-target','x86_64-windows-gnu','-O2','-s','-Inative',
            '-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-Wno-cast-function-type-mismatch')
        $libs = @('-ld3d11','-ld3d12','-lbcrypt','-ldxgi','-ld3dcompiler_47','-lole32','-luser32','-lgdi32','-ldxguid',
            '-lapi-ms-win-core-winrt-l1-1-0','-lapi-ms-win-core-winrt-string-l1-1-0')
        $fi=@()
        if(Test-Path -LiteralPath (Join-Path $FidelityFXSDK 'ffx_api.h')){
            $fi=@('-DRCVR_VENDOR_FG','-DRCVR_LIVE_FG_HOST','-isystem',$FidelityFXSDK,'-lwintrust')
        }
        & $Zig @flags @fi -municode native/host/main.cpp -o "$stage\RCVR-Host.exe" @libs
        Assert-RcvrExit 'Host build'
        foreach ($test in $specs) {
            & $Zig @flags "native/core/tests/$test.cpp" -o "$work\core\$test.exe"
            Assert-RcvrExit $test
        }
        & $Zig @flags native/screen/tests/capture_test.cpp -o "$work\capture_test.exe" @libs
        Assert-RcvrExit 'WGC fixture build'
        & $Zig @flags -municode native/host/tests/session_test.cpp -o "$work\session_test.exe" @libs
        Assert-RcvrExit 'Session fixture build'
        & $Zig @flags native/host/tests/family_optics_test.cpp -o "$work\family_optics_test.exe" @libs
        Assert-RcvrExit 'Family optics build'
        & $Zig @flags native/host/tests/direct_frontier_test.cpp -o "$work\direct_frontier_test.exe" @libs
        Assert-RcvrExit 'Direct marker order build'
        & $Zig @flags native/host/tests/mirror_test.cpp -o "$work\mirror_test.exe" @libs
        Assert-RcvrExit 'Mirror fixture build'
        & $Zig @flags native/host/tests/temporal_test.cpp -o "$work\temporal_test.exe" @libs
        Assert-RcvrExit 'Temporal filter fixture build'
        & $Zig @flags native/host/tests/menu_test.cpp -o "$work\menu_test.exe" @libs
        Assert-RcvrExit 'Menu fixture build'
        & $Zig @flags -municode native/host/tests/desktop_test.cpp -o "$work\desktop_test.exe" @libs
        Assert-RcvrExit 'Desktop test build'
        & $Zig @flags native/host/tests/direct_test.cpp -o "$work\direct_test.exe" @libs
        Assert-RcvrExit 'D3D12 interop test build'
        & $Zig @flags -isystem $ReShadeSDK native/direct/tests/eye_targets_test.cpp -o "$work\eye_targets_test.exe" -luser32
        Assert-RcvrExit 'Texture metadata test build'
        & $Zig @flags native/direct/tests/eye_composite_warp.cpp -o "$work\eye_composite_warp.exe" -ld3d12 -ld3dcompiler_47 -ldxgi -ldxguid
        Assert-RcvrExit 'Software eye compositor build'
        $probeArgs = @()
        if ($ProbeEyes) { $probeArgs += '-DRCVR_EYE_DIAGNOSTIC' }
        & $Zig @flags @probeArgs -shared -isystem $ReShadeSDK native/direct/addon.cpp -o "$stage\RCVR.addon64" -ldxgi -ld3d12 -ldxguid -luser32 -ld3dcompiler_47
        Assert-RcvrExit 'ReShade add-on build'
        $pin = (Get-FileHash -LiteralPath "$stage\RCVR.addon64" -Algorithm SHA256).Hash
        [IO.File]::WriteAllText((Join-Path $root "$work\direct.sha256"),$pin,[Text.Encoding]::ASCII)
        New-RcvrIcon (Join-Path $root "$work\RCVR.ico")
        & $compiler /nologo /target:winexe /platform:x64 /langversion:5 /codepage:65001 /optimize+ /warnaserror+ /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.IO.Compression.dll /r:System.IO.Compression.FileSystem.dll /r:System.Web.Extensions.dll "/resource:$work\direct.sha256,DirectSHA256" "/win32icon:$work\RCVR.ico" "/out:$stage\RCVR.exe" native\launcher\Launcher.cs native\launcher\Adapter.cs native\launcher\DirectInstall.cs
        Assert-RcvrExit 'Launcher build'
        Write-Output 'PASS native build'
    }
    if ($CompileOnly) { return }
    & "$work\family_optics_test.exe"
    Assert-RcvrExit 'Family optics'
    & "$work\direct_frontier_test.exe"
    Assert-RcvrExit 'Direct marker order'
    foreach ($test in $specs) {
        & "$work\core\$test.exe" --bench
        Assert-RcvrExit $test
    }
    & "$work\desktop_test.exe" --packet "$work\sample.rcvr"
    Assert-RcvrExit 'Desktop packet'
    if ($Python) {
        & $Python -B native/core/tests/compare_lua.py "$work\core\core_test.exe"
        Assert-RcvrExit 'Lua parity'
        foreach ($script in 'test_camera','test_view_mode','test_family_camera','test_cast_vr','test_cast_dispatch','test_display','test_rig','test_rig_optics','test_menu_vr','test_audio_vr','test_hands_vr','test_contact_vr','test_props_vr','test_glass_vr','test_armor_vr','test_impact_vr','test_avatar','test_controls','test_equipment_vr','test_weapon','test_surface_chain','test_fire','test_hud','test_story_hud','test_weapon_hud','test_grip_fingers','test_rack_vr','test_cartridge_vr','test_holster','test_breach','test_scanner','test_action') {
            & $Python -B "native/bridge/ue4ss/$script.py"
            Assert-RcvrExit $script
        }
        & $Python -B native/bridge/ue4ss/test_stream.py "$work\sample.rcvr" "$work\desktop_test.exe"
        Assert-RcvrExit 'C++ Lua session'
        & $Python -B tools/check_stereo_pair.py --selftest
        Assert-RcvrExit 'Stereo pair analysis'
    }
    & "$work\eye_composite_warp.exe"
    Assert-RcvrExit 'Software eye compositor'
    & "$work\session_test.exe"
    Assert-RcvrExit 'Mock XR + WARP'
    & "$work\mirror_test.exe"
    Assert-RcvrExit 'Spectator framing'
    & "$work\eye_targets_test.exe"
    Assert-RcvrExit 'Texture metadata replay'
    & "$work\temporal_test.exe"
    Assert-RcvrExit 'Temporal filter on WARP'
    & "$work\menu_test.exe"
    Assert-RcvrExit 'Quest menu routing'
    & "$stage\RCVR-Host.exe" --selftest "$work\eye.bmp"
    Assert-RcvrExit 'Host selftest'
    $bmp = [Drawing.Image]::FromFile((Resolve-Path "$work\eye.bmp").Path)
    try { $bmp.Save((Join-Path $root "$work\eye.png"),[Drawing.Imaging.ImageFormat]::Png) }
    finally { $bmp.Dispose() }
    & "$stage\RCVR.exe" --selftest "$work\report.txt" "$work\launcher.png" "$work\active.png" "$work\desktop.png" | Out-Null
    Assert-RcvrExit 'Launcher selftest'
    Get-Content "$work\report.txt" | Where-Object { $_ -like 'PASS*' }
    & "$stage\RCVR.exe" --selftest-ru "$work\report-ru.txt" "$work\launcher-ru.png" "$work\active-ru.png" "$work\desktop-ru.png" | Out-Null
    Assert-RcvrExit 'Russian launcher selftest'
    if ($HardwareTest) {
        if (Get-Process -Name 'RoboCop*','RCVR*','UEVR*' -ErrorAction SilentlyContinue) {
            throw 'Close the game and VR host before running the standalone GPU test.'
        }
        & "$work\direct_test.exe"
        Assert-RcvrExit 'D3D12/D3D11 exchange'
        & "$work\capture_test.exe"
        Assert-RcvrExit 'Hardware capture'
    }
    Copy-Item -LiteralPath 'native\vendor\openxr\LICENSE' -Destination "$stage\LICENSE-OpenXR.txt"
    Copy-Item -LiteralPath 'native\GUIDE.txt' -Destination "$stage\README.txt"
    $null = New-Item -ItemType Directory -Force -Path $out
    $vendor = (Get-FileHash -LiteralPath $UE4SSArchive -Algorithm SHA256).Hash
    if ($vendor -ne '251AD0D1381A241750E036F5918CBF2B5D7EC58EBC608CB2DD09D459D0C81E45') {
        throw 'Official UE4SS 4.0.0 archive required'
    }
    Copy-Item -LiteralPath $UE4SSArchive -Destination "$stage\UE4SS_v4.0.0.zip"
    Copy-Item -LiteralPath 'tools\Install-RCVRStereo.ps1' -Destination "$stage\Install-RCVRStereo.ps1"
    if ((Get-FileHash "$stage\RCVR.addon64").Hash -ne (Get-Content "$work\direct.sha256" -Raw)) {throw 'Add-on changed since build'}
    $allowed = @('RCVR.exe','RCVR-Host.exe','RCVR.addon64','README.txt','LICENSE-OpenXR.txt','UE4SS_v4.0.0.zip','Install-RCVRStereo.ps1')
    $items = foreach ($file in $allowed) {
        Copy-Item -LiteralPath "$stage\$file" -Destination "$out\$file"
        (Resolve-Path "$out\$file").Path
    }
    $module = "$out\RCVRStereo\Scripts"
    $null = New-Item -ItemType Directory -Force -Path $module
    $modules = foreach ($script in 'main.lua','rig.lua','family_camera.lua','cast_vr.lua','stream.lua','display.lua','avatar.lua','controls.lua','equipment_vr.lua','weapon.lua','fire.lua','hud.lua','story_hud.lua','weapon_hud.lua','surface_grip.lua','grip_fingers.lua','rack_vr.lua','cartridge_vr.lua','holster_vr.lua','scanner.lua','action.lua','hands_vr.lua','contact_vr.lua','props_vr.lua','glass_vr.lua','armor_vr.lua','impact_vr.lua','audio_vr.lua','menu_vr.lua') {
        Copy-Item -LiteralPath "native\bridge\ue4ss\RCVRStereo\Scripts\$script" -Destination "$module\$script"
        "RCVRStereo\Scripts\$script"
    }
    foreach ($file in 'grasp.lua','arms.lua','pose.lua','support.lua','motion.lua','palms.lua','prop.lua','sweep.lua','inventory.lua','reload.lua','reload_visual.lua','view_aim.lua','holster.lua','shoulder.lua','gait.lua','armor.lua','impact.lua') {
        Copy-Item -LiteralPath "src\rcvr\$file" -Destination "$module\$file"
        $modules += "RCVRStereo\Scripts\$file"
    }
    # Explicit file allowlist. Keep subdirectories in the ZIP and never add
    # local paths, gameplay captures or pre-existing artifacts from a folder.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $stream=[IO.File]::Open((Join-Path $root "$out.zip"),[IO.FileMode]::Create)
    try {
        $zip=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($rel in ($allowed+$modules)) {
                $source=(Resolve-Path -LiteralPath "$out\$rel").Path
                $null=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$source,$rel.Replace('\','/'))
            }
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
    Get-FileHash -Algorithm SHA256 -LiteralPath "$out.zip" | Format-List Path,Hash
} finally {
    $env:ZIG_GLOBAL_CACHE_DIR = $oldGlobal
    $env:ZIG_LOCAL_CACHE_DIR = $oldLocal
    Pop-Location
}
