# Each program refuses the other release's ROM with a message that names the right download,
# in a normal start and in RecompLauncher's setup step.
# Usage: pwsh -File tools/regiontest.ps1 -Work <scratch folder>    (build both programs first)
param([string]$Work)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dir = Join-Path ([IO.Path]::GetFullPath($Work, (Get-Location).Path)) 'regiontest'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
New-Item -ItemType Directory -Force $dir | Out-Null
$programs = @{ us = (Join-Path $root 'build\SouthParkRecompiled.exe'); br = (Join-Path $root 'build-br\SouthParkBrazilRecompiled.exe') }
$roms = @{ us = (Join-Path $root 'South Park (USA).z64'); br = (Join-Path $root 'South Park (Brazil).z64') }
$want = @{ us = 'South Park: Recompiled \(Brazil\)'; br = 'It plays in South Park: Recompiled, a separate download' }
$env:RECOMPLAUNCHER = '1'; $env:SP_NOPAD = '1'; $env:SP_VOLUME = '0'; $env:SP_NOACTIVATE = '1'; $env:SP_WINDOW = '2760,40,640,480'
$fails = 0
function Report([string]$name, [bool]$ok, [string]$detail) {
    if (-not $ok) { $script:fails++ }
    Write-Output ("{0}  {1}  {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $detail)
}
function Run([string]$exe, [string[]]$arguments) {
    $out = Join-Path $dir 'out.txt'; $err = Join-Path $dir 'err.txt'
    $p = Start-Process -FilePath $exe -ArgumentList $arguments -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
    $null = $p.Handle
    if (-not $p.WaitForExit(30000)) { $p.Kill(); return @{ code = 'hung'; text = '' } }
    return @{ code = $p.ExitCode; text = ((Get-Content $out, $err -Raw) -join "`n") }
}
foreach ($game in 'us', 'br') {
    $other = if ($game -eq 'us') { 'br' } else { 'us' }
    $data = Join-Path $dir "data_$game"
    $r = Run $programs[$game] @('--data', "`"$data`"", '--rom', "`"$($roms[$other])`"")
    Report "$game program, $other ROM: exit 3 and names the download" ($r.code -eq 3 -and $r.text -match $want[$game]) "code $($r.code)"
    $r = Run $programs[$game] @('--prepare', '--data', "`"$data`"", "`"--rom=$($roms[$other])`"")
    $last = ($r.text.Trim() -split "`n")[-1]
    Report "$game setup step, $other ROM: wrong-input" ($r.code -eq 3 -and $last -match "^wrong-input game .*$($want[$game])") "code $($r.code), $last"
    Report "$game setup step, $other ROM: nothing set up" (-not (Test-Path (Join-Path $data 'setup.done'))) ''
    $r = Run $programs[$game] @('--prepare', '--data', "`"$data`"", "`"--rom=$($roms[$game])`"")
    Report "$game setup step, own ROM" ($r.code -eq 0 -and (Test-Path (Join-Path $data 'setup.done'))) "code $($r.code)"
    $zip = Join-Path $dir "other_$game.zip"
    Compress-Archive -Path $roms[$other] -DestinationPath $zip
    $r = Run $programs[$game] @('--prepare', '--data', "`"$data`"", "`"--rom=$zip`"")
    Report "$game setup step, $other ROM in a zip: wrong-input" ($r.code -eq 3 -and $r.text -match $want[$game]) "code $($r.code)"
}
Write-Output "regiontest: $fails failures"
exit $fails
