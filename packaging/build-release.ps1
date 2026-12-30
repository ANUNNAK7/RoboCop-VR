#requires -Version 7.2
[CmdletBinding()]
param(
    [string]$Zig,
    [string]$Python,
    [string]$CacheRoot,
    [switch]$PackageOnly
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$root=Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root
try {
    if (!$Python) { $Python=(Get-Command python.exe).Source }
    if (!$CacheRoot) { $CacheRoot=Join-Path $root '.qa/downloads' }
    $cache=(New-Item -ItemType Directory -Force -Path $CacheRoot).FullName
    $work=(New-Item -ItemType Directory -Force -Path '.qa/pack').FullName
    $out=(New-Item -ItemType Directory -Force -Path 'release').FullName
    function Get-RcvrInput([string]$Url,[string]$Sha) {
        $file=Join-Path $cache $Url.Split('/')[-1]
        if (!(Test-Path -LiteralPath $file)) {
            $part=$file+'.'+[guid]::NewGuid().ToString('N')+'.part'
            Invoke-WebRequest -Uri $Url -OutFile $part -TimeoutSec 120
            if ((Get-FileHash -LiteralPath $part).Hash -ne $Sha) { throw "Download mismatch $Url" }
            [IO.File]::Move($part,$file)
        }
        if ((Get-FileHash -LiteralPath $file).Hash -ne $Sha) { throw "Wrong version $file" }
        return $file
    }
    $ue=Get-RcvrInput 'https://github.com/UE4SS-RE/RE-UE4SS/releases/download/v4.0.0/UE4SS_v4.0.0.zip' '251AD0D1381A241750E036F5918CBF2B5D7EC58EBC608CB2DD09D459D0C81E45'
    $rs=Get-RcvrInput 'https://reshade.me/downloads/ReShade_Setup_6.9.1_Addon.exe' 'BBC176D567B1C4F68B91F1362FB24F3F607104A494F431D99427C2D819551F5A'
    $wix=Get-RcvrInput 'https://github.com/wixtoolset/wix3/releases/download/wix3141rtm/wix314-binaries.zip' '6AC824E1642D6F7277D0ED7EA09411A508F6116BA6FAE0AA5F2C7DAA2FF43D31'
    if (!$PackageOnly) {
        & ./tools/build_native.ps1 -Zig $Zig -Python $Python -UE4SSArchive $ue
        if ($LASTEXITCODE) {throw 'Native build failed'}
    }
    $version=([regex]::Match([IO.File]::ReadAllText("$root/tools/build_native.ps1"),'RCVR-Native-(\d+\.\d+\.\d+)')).Groups[1].Value
    if (!$version) {throw 'Missing version'}
    $name="RCVR-Native-$version"
    $pack=Join-Path $root "build/$name"
    if ((Get-Item "$pack/RCVR.exe").VersionInfo.FileVersion -ne "$version.0" -or
        (Get-FileHash "$pack/UE4SS_v4.0.0.zip").Hash -ne (Get-FileHash $ue).Hash) {throw 'Package mismatch'}
    $run=(New-Item -ItemType Directory -Path "$work/$([guid]::NewGuid().ToString('N'))").FullName
    Expand-Archive -LiteralPath $wix -DestinationPath "$run/wix"
    $payload=(New-Item -ItemType Directory -Path "$run/files").FullName
    foreach($n in 'RCVR.exe','RCVR-Host.exe','RCVR.addon64','README.txt','LICENSE-OpenXR.txt','UE4SS_v4.0.0.zip'){
        Copy-Item -LiteralPath "$pack/$n" -Destination $payload
    }
    Copy-Item -LiteralPath $rs -Destination $payload
    foreach($n in 'ReShade','FidelityFX','UE4SS'){
        Copy-Item -LiteralPath "packaging/licenses/$n.txt" -Destination "$payload/LICENSE-$n.txt"
    }
    & $Python -B packaging/guides.py --payload $payload
    if ($LASTEXITCODE) {throw 'Guide generation failed'}
    $scriptDir=(New-Item -ItemType Directory -Path "$payload/RCVRStereo/Scripts").FullName
    $scripts=@(Get-ChildItem -LiteralPath "$pack/RCVRStereo/Scripts" -File -Filter '*.lua' | Sort-Object Name)
    if($scripts.Count -ne 46 -or $scripts.Name -contains 'rcvr_paths.lua'){throw 'Review Lua list before release'}
    foreach($entry in $scripts){
        if ($entry.Name -notmatch '^[a-z0-9_]+\.lua$') {throw 'Unexpected script name'}
        Copy-Item -LiteralPath $entry.FullName -Destination $scriptDir
    }
    $line=0
    $manifest=@()
    foreach($dir in $payload,$scriptDir) {
        $manifest+=if ($dir -eq $payload) {'<?if $(var.Group) = app ?>'} else {'<?if $(var.Group) = lua ?>'}
        foreach($file in Get-ChildItem -LiteralPath $dir -File | Sort-Object Name){
            $id=if($file.Name -eq 'RCVR.exe'){'LauncherExe'}else{'RcvrFile'+$line}
            $relative=[IO.Path]::GetRelativePath($payload,$file.FullName)
            $manifest+=('<File Id="{0}" Source="$(var.Payload)\{1}" />' -f $id,$relative)
            $line++
        }
        $manifest+='<?endif?>'
    }
    [IO.File]::WriteAllLines("$run/Files.wxi",@('<Include>')+$manifest+@('</Include>'))
    $installers=@()
    foreach($lang in 'en','ru'){
        $culture,$lcid,$cp=if($lang -eq 'ru'){'ru-ru',1049,1251}else{'en-us',1033,1252}
        $msi="$out/$name-$lang-x64.msi"
        $obj="$run/Setup.$lang.wixobj"
        & "$run/wix/candle.exe" -nologo -arch x64 "-dVersion=$version" "-dPayload=$payload" "-dIconPath=$root\.qa\native03\RCVR.ico" "-dLang=$lang" "-dLcid=$lcid" "-dCp=$cp" "-I$run" -out $obj packaging/Setup.wxs
        if($LASTEXITCODE){throw "WiX compile failed ($lang)"}
        # Per-user installation only. ICE91 flags lack of per-machine support.
        & "$run/wix/light.exe" -nologo -sice:ICE91 -ext "$run/wix/WixUIExtension.dll" "-cultures:$culture" -loc "packaging/Setup.$lang.wxl" -spdb -out $msi $obj
        if($LASTEXITCODE){throw "MSI generation failed ($lang)"}
        $installers+=$msi
    }
    & $Python -B packaging/export_source.py $out
    if ($LASTEXITCODE) {throw 'Source audit failed'}
    $notes=if(Test-Path 'packaging/public/RELEASE.md'){'packaging/public/RELEASE.md'}else{'RELEASE.md'}
    Copy-Item -LiteralPath $notes -Destination "$out/RELEASE.md" -Force
    $files=$installers+@("$out/$name-source.zip","$out/RELEASE.md")
    foreach($type in 'setup','portable'){
        $path="$out/$name-$type.zip"
        $archive=[IO.Compression.ZipArchive]::new([IO.File]::Create($path),[IO.Compression.ZipArchiveMode]::Create)
        try {
            if($type -eq 'setup'){
                foreach($installer in $installers){
                    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$installer,[IO.Path]::GetFileName($installer))
                }
                $entries=Get-ChildItem -LiteralPath $payload -File -Filter '*.txt' | Where-Object Name -ne 'README.txt'
            } else {
                $entries=Get-ChildItem -LiteralPath $payload -Recurse -File
            }
            foreach($item in $entries | Sort-Object FullName){
                $entry=[IO.Path]::GetRelativePath($payload,$item.FullName).Replace('\','/')
                if($type -eq 'portable'){$entry='RCVR Native/'+$entry}
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$item.FullName,$entry)
            }
        } finally { $archive.Dispose() }
        $files+=$path
    }
    $sums=foreach($file in $files){(Get-FileHash -LiteralPath $file).Hash.ToLowerInvariant()+'  '+[IO.Path]::GetFileName($file)}
    [IO.File]::WriteAllLines("$out/SHA256SUMS.txt",[string[]]$sums,[Text.Encoding]::ASCII)
    $sums
} finally {Pop-Location}
