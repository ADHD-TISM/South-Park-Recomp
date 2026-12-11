# Test the USA program's hand-off of a Brazilian ROM to SouthParkBrazilRecompiled.exe.
# Usage: pwsh -File tools/handofftest.ps1 -Work <scratch folder>    (build both programs first)
param([string]$Work)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dir = Join-Path ([IO.Path]::GetFullPath($Work, (Get-Location).Path)) 'handoff'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
New-Item -ItemType Directory -Force $dir | Out-Null
Copy-Item (Join-Path $root 'build\SouthParkRecompiled.exe'), (Join-Path $root 'build-br\SouthParkBrazilRecompiled.exe'),
    (Join-Path $root 'build\SDL2.dll'), (Join-Path $root 'build\dxcompiler.dll'), (Join-Path $root 'build\dxil.dll') $dir
$exe = Join-Path $dir 'SouthParkRecompiled.exe'
$child = Join-Path $dir 'SouthParkBrazilRecompiled.exe'
$br = Join-Path $root 'South Park (Brazil).z64'; $us = Join-Path $root 'South Park (USA).z64'
$env:SP_VOLUME = '20'; $env:SP_NOPAD = '1'; $env:SP_NOACTIVATE = '1'; $env:SP_WINDOW = '2760,40,640,480'; $env:RECOMPLAUNCHER = '1'
$fails = 0
function Report([string]$name, [bool]$ok, [string]$detail) {
    if (-not $ok) { $script:fails++ }
    Write-Output ("{0}  {1}  {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $detail)
}
function Start-Us([string]$rom, [string]$data) {
    $p = Start-Process -FilePath $exe -ArgumentList @('--data', "`"$(Join-Path $dir $data)`"", '--rom', "`"$rom`"") -PassThru -WorkingDirectory $dir
    $null = $p.Handle
    return $p
}
function Child { Get-Process SouthParkBrazilRecompiled -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $child } | Select-Object -First 1 }

$p = Start-Us $br 'd1'; Start-Sleep 20; $c = Child
Report 'Brazilian ROM starts the Brazilian program' ($null -ne $c -and -not $p.HasExited) ''
$log = Join-Path $dir 'd1\logs\southpark.log'
Report 'its log is in the data folder' ((Test-Path $log) -and (Get-Content $log -Raw) -match 'vm region') ''
if ($c) { $null = $c.CloseMainWindow() }
$done = $p.WaitForExit(15000)
Report 'window close: the first program ends with code 0' ($done -and $p.ExitCode -eq 0) "ended $done"
if (-not $done) { $p.Kill() }

# d1 now holds a ROM copy; a USA ROM in the same data folder must still start the USA game, and back.
$p = Start-Us $us 'd1'; Start-Sleep 12
Report 'USA ROM runs in the first program' (-not $p.HasExited -and $null -eq (Child)) ''
$null = $p.CloseMainWindow(); if (-not $p.WaitForExit(15000)) { $p.Kill() }
$p = Start-Us $br 'd1'; Start-Sleep 12
Report 'Brazilian ROM again, with both ROM copies there' ($null -ne (Child)) ''
$p.Kill(); Start-Sleep 2
Report 'killing the first program ends the Brazilian one' ($null -eq (Child)) ''

# A zip: another game's file first, then the Brazilian ROM.
$z = Join-Path $dir 'z'; New-Item -ItemType Directory $z | Out-Null
[IO.File]::WriteAllBytes((Join-Path $z 'a.z64'), (New-Object byte[] 1048576)); Copy-Item $br (Join-Path $z 'b.z64')
$zip = Join-Path $dir 'roms.zip'
Compress-Archive -Path (Join-Path $z 'a.z64'), (Join-Path $z 'b.z64') -DestinationPath $zip
$p = Start-Us $zip 'd2'; Start-Sleep 20
Report 'zip with another file before the Brazilian ROM' ($null -ne (Child)) ''
$p.Kill(); Start-Sleep 2

Remove-Item $child
$p = Start-Us $br 'd3'; $done = $p.WaitForExit(15000)
Report 'Brazilian program missing: exit code 1' ($done -and $p.ExitCode -eq 1) ''
if (-not $done) { $p.Kill() }
Remove-Item -Recurse -Force $z, $zip
Write-Output "handofftest: $fails failures"
exit $fails
