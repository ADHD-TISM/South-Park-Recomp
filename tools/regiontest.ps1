# Each program refuses the other release's ROM with a message that names the right download,
# in a normal start and in RecompLauncher's setup step.
# Usage: pwsh -File tools/regiontest.ps1 -Work <scratch folder>    (build both programs first)
param([string]$Work)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dir = Join-Path ([IO.Path]::GetFullPath($Work, (Get-Location).Path)) 'regiontest'
if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
New-Item -ItemType Directory -Force $dir | Out-Null
$programs = @{ us = (Join-Path $root 'build\SouthParkRecompiled.exe'); br = (Join-Path $root 'build-br\SouthParkBrazilRecompiled.exe') }
$roms = @{ us = (Join-Path $root 'South Park (USA).z64'); br = (Join-Path $root 'South Park (Brazil).z64') }
$want = @{ us = 'South Park: Recompiled \(Brazil\)'; br = 'It plays in South Park: Recompiled, a separate download' }
$env:RECOMPLAUNCHER = '1'; $env:SP_NOPAD = '1'; $env:SP_VOLUME = '0'; $env:SP_NOACTIVATE = '1'; $env:SP_MONITOR = 'auto'; $env:SP_WINDOW = '2760,40,640,480'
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
    return @{ code = $p.ExitCode; text = ((Get-Content -LiteralPath $out, $err -Raw) -join "`n") }
}
foreach ($game in 'us', 'br') {
    $other = if ($game -eq 'us') { 'br' } else { 'us' }
    $data = Join-Path $dir "data_$game"
    $r = Run $programs[$game] @('--data', "`"$data`"", '--rom', "`"$($roms[$other])`"")
    $log = Get-Content -LiteralPath (Join-Path $data 'logs\southpark.log') -Raw -ErrorAction SilentlyContinue   # the reason is logged there under RECOMPLAUNCHER
    Report "$game program, $other ROM: exit 3 and names the download" ($r.code -eq 3 -and ($r.text + $log) -match $want[$game]) "code $($r.code)"
    $r = Run $programs[$game] @('--prepare', '--data', "`"$data`"", "`"--rom=$($roms[$other])`"")
    $last = ($r.text.Trim() -split "`n")[-1]
    Report "$game setup step, $other ROM: wrong-input" ($r.code -eq 3 -and $last -match "^wrong-input game .*$($want[$game])") "code $($r.code), $last"
    Report "$game setup step, $other ROM: nothing set up" (-not (Test-Path -LiteralPath (Join-Path $data 'setup.done'))) ''
    $r = Run $programs[$game] @('--prepare', '--data', "`"$data`"", "`"--rom=$($roms[$game])`"")
    Report "$game setup step, own ROM" ($r.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $data 'setup.done'))) "code $($r.code)"
    $zip = Join-Path $dir "other_$game.zip"
    Compress-Archive -LiteralPath $roms[$other] -DestinationPath $zip
    $r = Run $programs[$game] @('--prepare', '--data', "`"$(Join-Path $dir "fresh_$game")`"", "`"--rom=$zip`"")   # $data is set up by now
    Report "$game setup step, $other ROM in a zip: wrong-input" ($r.code -eq 3 -and $r.text -match $want[$game]) "code $($r.code)"
}
# A zip with both ROMs, in both orders: each program takes its own.
$z = Join-Path $dir 'z'; New-Item -ItemType Directory -Force $z | Out-Null
Copy-Item -LiteralPath $roms.us -Destination (Join-Path $z 'us.z64'); Copy-Item -LiteralPath $roms.br -Destination (Join-Path $z 'br.z64')
foreach ($order in @('us', 'br'), @('br', 'us')) {
    $zip = Join-Path $dir "both_$($order -join '_').zip"
    Compress-Archive -LiteralPath ($order | ForEach-Object { Join-Path $z "$_.z64" }) -DestinationPath $zip
    foreach ($game in 'us', 'br') {
        $data = Join-Path $dir "zip_$($order -join '_')_$game"
        $r = Run $programs[$game] @('--prepare', '--data', "`"$data`"", "`"--rom=$zip`"")
        Report "$game setup step, zip with $($order -join ' then ')" ($r.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $data 'setup.done'))) "code $($r.code)"
    }
}
# An update: set up, then the remembered ROM path now holds the other release. The kept copy is used.
foreach ($game in 'us', 'br') {
    $other = if ($game -eq 'us') { 'br' } else { 'us' }
    $r = Run $programs[$game] @('--prepare', '--data', "`"$(Join-Path $dir "data_$game")`"", "`"--rom=$($roms[$other])`"")
    Report "$game setup step again after setup, $other ROM given: kept copy used" ($r.code -eq 0) "code $($r.code)"
}
# A plain start after setup, with the other ROM given: the kept copy plays (the window opens).
foreach ($game in 'us', 'br') {
    $other = if ($game -eq 'us') { 'br' } else { 'us' }
    $p = Start-Process -FilePath $programs[$game] -ArgumentList @('--data', "`"$(Join-Path $dir "data_$game")`"", '--rom', "`"$($roms[$other])`"") -PassThru
    $null = $p.Handle
    $running = -not $p.WaitForExit(12000)
    if ($running) { $null = $p.CloseMainWindow(); if (-not $p.WaitForExit(15000)) { $p.Kill() } }
    Report "$game start after setup, $other ROM given: kept copy plays" $running "exit $(if (-not $running) { $p.ExitCode })"
}
Write-Output "regiontest: $fails failures"
exit $fails
