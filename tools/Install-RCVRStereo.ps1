# Windows PowerShell 5.1 and PowerShell 7. Check is read-only.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('rc','ub')][string]$Game,
    [Parameter(Mandatory)][string]$GameRoot,
    [ValidateSet('Check','Install','Remove')][string]$Action = 'Check',
    [string]$ArchivePath,
    [string]$ModulePath,
    [string]$BackupRoot
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$utf8 = [Text.UTF8Encoding]::new($false,$true)
$archiveHash = '251AD0D1381A241750E036F5918CBF2B5D7EC58EBC608CB2DD09D459D0C81E45'
$vendor = @{
    'dwmapi.dll' = '21FAFB3E49958E2B16721D57D5C1AF3EFCAAAE6D91A430BB6124A67E80F5FB42'
    'ue4ss/UE4SS.dll' = '3843D81A8280096B0DE3C750EEBF15507E374C250DC551CBF07E7BE7ACC1E2BA'
    'ue4ss/LICENSE' = '99E1D8F8B7CB68E8B2313380AE3B0C8115E39DFBC443FCF21FD67AB74CE1D57E'
    'ue4ss/Mods/shared/UEHelpers/UEHelpers.lua' = '7476F02EEF0C87BFEAB169F2FFE2E704363FAEAAE4BF9F1BDA574B1E34F4A0E9'
    # Original settings with EnableDumping changed to zero. Both consoles already disabled.
    'ue4ss/UE4SS-settings.ini' = '248F786E8DE85A7C2C9D6BA7B08493485D854C3B16C7D9BF8CAFCB16A469C348'
}
$binDir = 'Game/Binaries/Win64'
$mod = 'ue4ss/Mods/RCVRStereo'
$pathsFile = "$mod/Scripts/rcvr_paths.lua"
$receipt = "$mod/RCVR-v2.txt"
$channel = "$mod/frame.rcvr"
$scripts = @('main.lua','display.lua','rig.lua','family_camera.lua','stream.lua','avatar.lua','grasp.lua','controls.lua','equipment_vr.lua','weapon.lua','fire.lua','hud.lua','story_hud.lua','cast_vr.lua','weapon_hud.lua','surface_grip.lua','grip_fingers.lua','rack_vr.lua','cartridge_vr.lua','holster_vr.lua','scanner.lua','action.lua','hands_vr.lua','contact_vr.lua','props_vr.lua','glass_vr.lua','armor_vr.lua','impact_vr.lua','audio_vr.lua','menu_vr.lua','arms.lua','pose.lua','support.lua','motion.lua','palms.lua','prop.lua','sweep.lua','inventory.lua','reload.lua','reload_visual.lua','view_aim.lua','holster.lua','shoulder.lua','gait.lua','armor.lua','impact.lua')
$folders = @('ue4ss','ue4ss/Mods','ue4ss/Mods/shared','ue4ss/Mods/shared/UEHelpers',
             $mod,"$mod/Scripts","$mod/QA")
$runtime = [ordered]@{
    'ue4ss' = '^(UE4SS([_-][0-9.-]+)?\.log(\.\d+|\.bak)?|imgui\.ini)$'
    'ue4ss/cache' = '^([A-Za-z0-9_-][A-Za-z0-9_.-]*\.cache|[a-f0-9]{8,64}(\.(bin|aob|dat))?|(UE4SS|cache|index|aob|signatures|vtable|offsets)[A-Za-z0-9_.-]*\.(bin|aob|dat))$'
    'ue4ss/VS' = '^(UE4SS|Output)[A-Za-z0-9_.-]*\.log$'
    'ue4ss/Output' = '^UE4SS[A-Za-z0-9_.-]*\.log$'
    "$mod/QA" = '^(pair_[0-9]{1,10}_[LR]\.png|state\.txt|bind\.rcvr)$'
}

function Get-StereoPath([string]$Value) {
    if (!$Value -or $Value -match '^[\\/]|^[A-Za-z]:($|[^\\/])|[\x00-\x1f*?"<>|]|(^|[\\/])\.\.([\\/]|$)' -or
        ($Value -replace '^[A-Za-z]:','') -match ':| ([\\/]|$)|[^\\/]\.([\\/]|$)' -or $Value.Contains(']]')) {
        throw "Unsafe local path: $Value"
    }
    $full = [IO.Path]::GetFullPath([IO.Path]::Combine((Get-Location).ProviderPath,$Value))
    if ($full -notmatch '^[A-Za-z]:\\.' -or $full.Contains(']]')) { throw "Expected a local directory or file: $Value" }
    return $full.TrimEnd('\')
}

function Assert-StereoPath([string]$Path) {
    # Never resolve a junction first. Inspect every existing component itself.
    $nodes=[Collections.Generic.Stack[string]]::new()
    for ($p=$Path; $p; $p=[IO.Path]::GetDirectoryName($p)) { $nodes.Push($p) }
    foreach ($p in $nodes) {
        try { $attr=[IO.File]::GetAttributes($p) }
        catch [IO.DirectoryNotFoundException] { continue }
        catch [IO.FileNotFoundException] { continue }
        if ($attr -band [IO.FileAttributes]::ReparsePoint) { throw "Reparse point: $p" }
    }
}

function Get-StereoChild([string]$ParentPath, [string]$Relative) {
    $p=[IO.Path]::GetFullPath([IO.Path]::Combine($ParentPath,$Relative))
    if (!$p.StartsWith($ParentPath+'\',[StringComparison]::OrdinalIgnoreCase)) { throw "Outside parent: $p" }
    Assert-StereoPath $p
    return $p
}

function Assert-StereoClosed {
    if (Get-Process -Name $exe,"$exe-Win64-Shipping" -ErrorAction SilentlyContinue) {
        throw "Close $exe before $Action."
    }
}

function Get-StereoHash([byte[]]$Bytes) {
    $sha=[Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash($Bytes)).Replace('-','') }
    finally { $sha.Dispose() }
}

function Get-StereoConfig([string]$RootPath) {
    $folder=$RootPath.Replace('\','/') + "/$binDir/$mod"
    return ,$utf8.GetBytes("return {root=[[$folder]]}`n")
}

function Get-StereoFileHash([string]$Path) {
    Assert-StereoPath $Path
    if (![IO.File]::Exists($Path)) { throw "Missing file: $Path" }
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}

function Read-StereoArchive([hashtable]$Payload) {
    Add-Type -AssemblyName System.IO.Compression
    $path=Get-StereoPath $ArchivePath
    Assert-StereoPath $path
    $stream=[IO.File]::OpenRead($path)
    try {
        $hash=(Get-FileHash -Algorithm SHA256 -InputStream $stream).Hash
        if ($hash -ne $archiveHash) { throw 'Expected the original UE4SS v4.0.0 ZIP.' }
        $stream.Position=0
        $zip=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Read)
        try {
            foreach ($key in $vendor.Keys) {
                $entry=$zip.GetEntry($key)
                if (!$entry) { throw "Missing archive entry: $key" }
                $inputStream=$entry.Open()
                $buffer=[IO.MemoryStream]::new()
                try { $inputStream.CopyTo($buffer); $bytes=$buffer.ToArray() }
                finally { $buffer.Dispose(); $inputStream.Dispose() }
                if ($key -eq 'ue4ss/UE4SS-settings.ini') {
                    $bytes=$utf8.GetBytes($utf8.GetString($bytes).Replace('EnableDumping = 1','EnableDumping = 0'))
                }
                if ((Get-StereoHash $bytes) -ne $vendor[$key]) { throw "Bad package file: $key" }
                $Payload[$key]=$bytes
            }
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
}

function Read-StereoModule([hashtable]$Payload) {
    $source=Get-StereoPath $ModulePath
    foreach ($name in $scripts) {
        $path=Get-StereoChild $source "Scripts/$name"
        # Developer tree only. In packaged builds all modules are siblings.
        if ($name -in @('grasp.lua','arms.lua','pose.lua','support.lua','motion.lua','palms.lua','prop.lua','sweep.lua','inventory.lua','reload.lua','reload_visual.lua','view_aim.lua','holster.lua','shoulder.lua','gait.lua','armor.lua','impact.lua') -and [IO.Path]::GetFileName($PSScriptRoot) -eq 'tools') {
            $project=[IO.Path]::GetDirectoryName($PSScriptRoot)
            if ($source -eq [IO.Path]::Combine($project,'native\bridge\ue4ss\RCVRStereo')) {
                $path=Get-StereoChild $project "src/rcvr/$name"
            }
        }
        if (![IO.File]::Exists($path) -or ([IO.FileInfo]$path).Length -gt 4194304) {
            throw "Invalid Lua source: $path"
        }
        $bytes=[IO.File]::ReadAllBytes($path)
        if ([string]::IsNullOrWhiteSpace($utf8.GetString($bytes))) { throw "Empty Lua source: $path" }
        $Payload["$mod/Scripts/$name"]=$bytes
    }
}

function Get-StereoOwned {
    $file=Get-StereoChild $bin $receipt
    if (![IO.File]::Exists($file) -or ([IO.FileInfo]$file).Length -gt 32768) { throw 'Missing or invalid RCVR receipt.' }
    $data=[IO.File]::ReadAllText($file,$utf8) | ConvertFrom-Json
    if ($data.owner -cne 'RCVR-Stereo-v2' -or $data.game -ne $Game -or $data.root -isnot [string] -or
        ![string]::Equals($data.root,$root,[StringComparison]::OrdinalIgnoreCase) -or
        $data.archive -ne $archiveHash) { throw 'Receipt belongs to another installation.' }
    # Pin the original path spelling, including case. Never use the receipt to locate files.
    $pins[$pathsFile]=Get-StereoHash (Get-StereoConfig $data.root)
    $results=@{}
    $results[$receipt]=Get-StereoFileHash $file
    $familyKey = "$mod/Scripts/family_camera.lua"
    if (!$data.files.PSObject.Properties[$familyKey] -and !(Test-Path -LiteralPath (Join-Path $bin $familyKey))) {
        $expected = @($expected | Where-Object { $_ -ne $familyKey })
    }
    if (@($data.files.PSObject.Properties).Count -ne $expected.Count) { throw 'Invalid receipt file list.' }
    # Paths always come from this script, never from a receipt supplied on disk.
    foreach ($key in $expected) {
        $hash=$data.files.$key
        if ($hash -notmatch '^[0-9A-Fa-f]{64}$' -or
            ($pins.ContainsKey($key) -and $hash -ne $pins[$key])) { throw "Invalid owner digest: $key" }
        $path=Get-StereoChild $bin $key
        $actual=Get-StereoFileHash $path
        if ($key -eq $channel) {
            # The second 256 bytes may carry the optional IK02 pose.
            if (([IO.FileInfo]$path).Length -ne 512 -or [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($path),0,4) -cne 'RCV2') {
                throw 'Invalid stereo frame channel.'
            }
        } elseif ($actual -ne $hash) { throw "Changed file, leaving installation untouched: $path" }
        $results[$key]=$actual
    }
    foreach ($dir in $runtime.Keys) {
        $path=Get-StereoChild $bin $dir
        if (![IO.Directory]::Exists($path)) { continue }
        foreach ($item in (Get-ChildItem -LiteralPath $path -File -Force)) {
            if ($item.Name -match $runtime[$dir]) {
                Assert-StereoPath $item.FullName
                if ($item.Name -eq 'state.txt' -and ($item.Length -gt 64 -or
                    [IO.File]::ReadAllText($item.FullName) -cnotmatch '^\d{1,10} (MONO(?: VRP?| MOVIE| POPUP| TABS| CUT| DIALOG)?|STEREO(?: DIALOG| CUT| ACTION| (?:DASH|MELEE|SHIELD|INVENTORY|WAVE|SKILLS|TIME|FIREMODE|HEAL|NIGHT) [0-9]{1,10})?|ERROR)\r?\n?$')) { continue }
                if ($item.Name -eq 'bind.rcvr' -and ($item.Length -ne 328 -or
                    [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($item.FullName),0,4) -cne 'BND2')) { continue }
                $results["$dir/$($item.Name)"]=Get-StereoFileHash $item.FullName
            }
        }
    }
    return $results
}

function Remove-StereoEmptyFolders([string]$ParentPath) {
    $dirs=@($folders)+@($runtime.Keys)
    foreach ($rel in ($dirs | Sort-Object -Unique -Descending)) {
        $path=Get-StereoChild $ParentPath $rel
        if ([IO.Directory]::Exists($path) -and !(Get-ChildItem -LiteralPath $path -Force)) {
            [IO.Directory]::Delete($path,$false)
        }
    }
}

function Assert-StereoClean {
    foreach ($name in @('ue4ss','dwmapi.dll','UE4SS.dll','UE4SS-settings.ini','UE4SS_Signatures',
        'Mods/mods.txt','xinput1_3.dll','xinput1_4.dll','dinput8.dll','version.dll','winhttp.dll',
        'winmm.dll','dxgi.dll','dsound.dll','UEVRBackend.dll')) {
        $path=Get-StereoChild $bin $name
        if (Test-Path -LiteralPath $path) { throw "Existing loader or conflicting file: $path" }
    }
}

$Game=$Game.ToLowerInvariant()
$exe=if ($Game -eq 'rc') {'RoboCop'} else {'RoboCopUnfinishedBusiness'}
$root=Get-StereoPath $GameRoot
$bin=Get-StereoChild $root $binDir
if (![IO.File]::Exists((Get-StereoChild $root "$exe.exe")) -or
    ![IO.File]::Exists((Get-StereoChild $bin "$exe-Win64-Shipping.exe"))) {
    throw "Invalid game root for $Game."
}
Assert-StereoClosed
$modRoot=(Get-StereoChild $bin $mod).Replace('\','/')
$initial=[byte[]]::new(512)
[Text.Encoding]::ASCII.GetBytes('RCV2').CopyTo($initial,0)
$payload=@{
    'ue4ss/Mods/mods.txt'=$utf8.GetBytes("RCVRStereo : 1`n")
    $pathsFile=Get-StereoConfig $root
    $channel=$initial
}
$pins=$vendor.Clone()
foreach ($item in $payload.Keys) { $pins[$item]=Get-StereoHash $payload[$item] }
$expected=@($pins.Keys) + @($scripts | ForEach-Object { "$mod/Scripts/$_" })
$installed=[IO.File]::Exists((Get-StereoChild $bin $receipt))

if ($Action -eq 'Remove') {
    if (!$BackupRoot) { throw 'Remove requires -BackupRoot outside the game.' }
    $outRoot=Get-StereoPath $BackupRoot
    if ($outRoot -eq $root -or $outRoot.StartsWith($root+'\',[StringComparison]::OrdinalIgnoreCase)) {
        throw 'BackupRoot must be outside the game.'
    }
    $out=Get-StereoChild $outRoot ("RCVR-$Game-"+[Guid]::NewGuid().ToString('N'))
    $owned=Get-StereoOwned
    foreach ($key in $owned.Keys) {
        $from=Get-StereoChild $bin $key
        $to=Get-StereoChild $out $key
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($to))
        Assert-StereoPath $to
        [IO.File]::Copy($from,$to,$false)
        if ((Get-StereoFileHash $to) -ne $owned[$key]) { throw "Backup verification failed: $to" }
    }
    Assert-StereoClosed
    $order=@('dwmapi.dll')+@($owned.Keys | Where-Object {$_ -ne 'dwmapi.dll' -and $_ -ne $receipt})+@($receipt)
    foreach ($key in $order) {
        $path=Get-StereoChild $bin $key
        if ((Get-StereoFileHash $path) -ne $owned[$key]) { throw "File changed during backup: $path" }
        Remove-Item -LiteralPath $path
    }
    Remove-StereoEmptyFolders $bin
    [pscustomobject]@{Game=$Game;Status='Removed';Backup=$out;Files=$owned.Count;Remaining=[IO.Directory]::Exists((Get-StereoChild $bin 'ue4ss'))}
    return
}

if ($installed -and $Action -eq 'Check') {
    if ($ArchivePath -and (Get-StereoFileHash (Get-StereoPath $ArchivePath)) -ne $archiveHash) {
        throw 'Expected the original UE4SS v4.0.0 ZIP.'
    }
    if ($ModulePath) {
        Read-StereoModule $payload
        foreach ($name in $scripts) { $pins["$mod/Scripts/$name"]=Get-StereoHash $payload["$mod/Scripts/$name"] }
    }
    $owned=Get-StereoOwned
    [pscustomobject]@{Game=$Game;Status='Installed';Root=$modRoot;Files=$owned.Count}
    return
}
Assert-StereoClean
if ($ArchivePath -or $Action -eq 'Install') { Read-StereoArchive $payload }
if ($ModulePath -or $Action -eq 'Install') { Read-StereoModule $payload }
if ($Action -eq 'Check') {
    [pscustomobject]@{Game=$Game;Status='Available';Root=$modRoot}
    return
}
if ($Action -ne 'Install') { throw 'Explicit Install required.' }
$hashes=[ordered]@{}
foreach ($key in ($expected | Sort-Object)) { $hashes[$key]=Get-StereoHash $payload[$key] }
$manifest=[ordered]@{owner='RCVR-Stereo-v2';game=$Game;root=$root;archive=$archiveHash;files=$hashes}
$payload[$receipt]=$utf8.GetBytes(($manifest | ConvertTo-Json -Depth 4 -Compress))
$hashes[$receipt]=Get-StereoHash $payload[$receipt]
$stage=Get-StereoChild $bin ('.RCVR-stage-'+[Guid]::NewGuid().ToString('N'))
$published=$false
try {
    foreach ($dir in $folders) {
        [void][IO.Directory]::CreateDirectory((Get-StereoChild $stage $dir))
    }
    foreach ($key in $payload.Keys) {
        $path=Get-StereoChild $stage $key
        $stream=[IO.File]::Open($path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
        try { $stream.Write($payload[$key],0,$payload[$key].Length) } finally { $stream.Dispose() }
        if ((Get-StereoFileHash $path) -ne $hashes[$key]) { throw "Staging verification failed: $key" }
    }
    Assert-StereoClosed
    Assert-StereoClean
    [IO.Directory]::Move((Get-StereoChild $stage 'ue4ss'),(Get-StereoChild $bin 'ue4ss'))
    $published=$true
    Assert-StereoClosed
    [IO.File]::Move((Get-StereoChild $stage 'dwmapi.dll'),(Get-StereoChild $bin 'dwmapi.dll'))
} catch {
    if ($published) {
        [IO.Directory]::Move((Get-StereoChild $bin 'ue4ss'),(Get-StereoChild $stage 'ue4ss'))
    }
    foreach ($key in $hashes.Keys) {
        $path=Get-StereoChild $stage $key
        if ([IO.File]::Exists($path) -and (Get-StereoFileHash $path) -eq $hashes[$key]) {
            Remove-Item -LiteralPath $path
        }
    }
    Remove-StereoEmptyFolders $stage
    throw
} finally {
    Assert-StereoPath $stage
    if ([IO.Directory]::Exists($stage) -and !(Get-ChildItem -LiteralPath $stage -Force)) {
        [IO.Directory]::Delete($stage,$false)
    }
}
[pscustomobject]@{Game=$Game;Status='Installed';Root=$modRoot;Files=$hashes.Count}
