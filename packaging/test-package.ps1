#requires -Version 7.2
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Msi)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$root=Split-Path -Parent $PSScriptRoot
$source=(Resolve-Path -LiteralPath $Msi).Path
$checks=Join-Path (Split-Path -Parent $source) 'SHA256SUMS.txt'
$digest=(Get-FileHash -LiteralPath $source).Hash
if((Get-Content -LiteralPath $checks) -notcontains ($digest+'  '+[IO.Path]::GetFileName($source))){throw 'Unexpected MSI'}
$work=Join-Path $root ('.qa\package-test\'+[guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($work)
$image=Join-Path $work 'image'
$log=Join-Path $work 'admin.log'
$test=Start-Process -FilePath "$env:WINDIR\System32\msiexec.exe" -WindowStyle Hidden -Wait -PassThru -ArgumentList ('/a "'+$source+'" /qn /norestart TARGETDIR="'+$image+'" /l*v "'+$log+'"')
if($test.ExitCode){throw "Administrative image failed: $($test.ExitCode) $log"}
$launchers=@(Get-ChildItem -LiteralPath $image -Recurse -File -Filter 'RCVR.exe')
if($launchers.Count -ne 1){throw "Expected one launcher: $image"}
$folder=$launchers[0].Directory.FullName
$version=$launchers[0].VersionInfo.FileVersion -replace '\.0$',''
$pack=Join-Path $root "build\RCVR-Native-$version"
$modules=@(Get-ChildItem -LiteralPath "$pack\RCVRStereo\Scripts" -File -Filter '*.lua')
if($modules.Count -ne 46){throw 'Unexpected script count'}
$expected=@{}
foreach($name in 'RCVR.exe','RCVR-Host.exe','RCVR.addon64','README.txt','LICENSE-OpenXR.txt','UE4SS_v4.0.0.zip'){
    $expected[$name]=(Get-FileHash -LiteralPath "$pack\$name").Hash
}
foreach($name in 'FidelityFX','ReShade','UE4SS'){
    $expected["LICENSE-$name.txt"]=(Get-FileHash -LiteralPath "$PSScriptRoot\licenses\$name.txt").Hash
}
$public=if(Test-Path "$PSScriptRoot\public\LICENSE"){"$PSScriptRoot\public"}else{$root}
$expected['LICENSE.txt']=(Get-FileHash -LiteralPath "$public\LICENSE").Hash
foreach($name in 'INSTALL.en','INSTALL.ru','CONTROLS.en','CONTROLS.ru','SOURCE'){
    $path=Join-Path $folder "$name.txt"
    $text=[IO.File]::ReadAllText($path)
    if(!$text.Contains($version) -or $text.Contains([char]0xfffd)){throw "Invalid guide $name"}
    if($name -eq 'SOURCE'){
        if(!$text.Contains("RCVR-Native-$version-source.zip")){throw 'Wrong source link'}
    }else{
        $doc=[IO.File]::ReadAllText("$root\docs\$name.md").Replace('**','')
        foreach($row in $doc.Split([char]10)){
            if($row.StartsWith('|---')){continue}
            foreach($field in $row.TrimStart('#').Split('|')){
                if(!$text.Contains($field.Trim())){throw "Missing guide content in $name"}
            }
        }
    }
    $expected["$name.txt"]=(Get-FileHash -LiteralPath $path).Hash
}
$expected['ReShade_Setup_6.9.1_Addon.exe']='BBC176D567B1C4F68B91F1362FB24F3F607104A494F431D99427C2D819551F5A'
foreach($mod in $modules){$expected['RCVRStereo\Scripts\'+$mod.Name]=(Get-FileHash -LiteralPath $mod.FullName).Hash}
$actual=@(Get-ChildItem -LiteralPath $folder -File -Recurse)
if($actual.Count -ne $expected.Count){throw 'Unexpected payload'}
foreach($rel in $expected.Keys){
    if((Get-FileHash -LiteralPath (Join-Path $folder $rel)).Hash -ne $expected[$rel]){throw "Mismatch $rel"}
}
Write-Output "PASS $($actual.Count) MSI files $version"
# The launcher uses System.Web.Extensions. Run this fixture under .NET
# Framework instead of loading the launcher into a PowerShell Core process.
$fixture=Join-Path $work 'AdapterTest.exe'
& "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:exe /platform:x64 "/out:$fixture" "$PSScriptRoot\AdapterTest.cs"
if($LASTEXITCODE){throw 'Adapter test compilation failed'}
foreach($key in 'rc','ub'){
    $exe=if($key -eq 'rc'){'RoboCop'}else{'RoboCopUnfinishedBusiness'}
    $game=Join-Path $work "Steam Library\$key"
    $bin=Join-Path $game 'Game\Binaries\Win64'
    $ship=Join-Path $bin "$exe-Win64-Shipping.exe"
    $backup=Join-Path $work 'backups'
    [void][IO.Directory]::CreateDirectory($bin)
    foreach($path in $ship,"$game\$exe.exe","$bin\unrelated.txt"){[IO.File]::WriteAllText($path,'fixture')}
    & $fixture $key $ship $folder $backup install
    if($LASTEXITCODE){throw 'Mock install failed'}
    foreach($name in 'dwmapi.dll','ue4ss\UE4SS.dll','ue4ss\Mods\RCVRStereo\RCVR-v2.txt','dxgi.dll','RCVR.addon64','RCVR-Direct-v1.txt'){
        if(!(Test-Path -LiteralPath "$bin\$name")){throw "Missing $name"}
    }
    foreach($file in $modules){
        if((Get-FileHash -LiteralPath "$bin\ue4ss\Mods\RCVRStereo\Scripts\$($file.Name)").Hash -ne $expected['RCVRStereo\Scripts\'+$file.Name]){throw 'Wrong Lua file'}
    }
    & $fixture $key $ship $folder $backup remove
    if($LASTEXITCODE){throw 'Mock removal failed'}
    if(@(Get-ChildItem -LiteralPath $game -File -Recurse).Count -ne 3 -or [IO.File]::ReadAllText("$bin\unrelated.txt") -ne 'fixture'){throw 'Uninstall changed unrelated files'}
    Write-Output "PASS $key adapter and Direct installed and removed in mock game"
}
Write-Output "Administrative image only, no game launched. Log: $log"
