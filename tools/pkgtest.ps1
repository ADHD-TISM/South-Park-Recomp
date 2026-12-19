# Test a release zip the way a player and RecompLauncher start it.
# Usage: pwsh -File tools/pkgtest.ps1 -Zip dist\SouthParkRecompiled-v0.1.0-Windows-x64.zip -Rom "South Park (USA).z64" -Work <scratch folder>
# The Brazilian zip: add -Program SouthParkBrazilRecompiled -RomName "South Park (Brazil).z64".
# Unpacks to dist\pkgtest. Its own files (ROM copies in other byte orders, deleted at the end; prepare.txt)
# go to a new folder -Work\pkgtest-<process id>, so no file already in -Work is written or deleted.
param([string]$Zip, [string]$Rom, [string]$Work, [string]$Program = 'SouthParkRecompiled', [string]$RomName = 'South Park (USA).z64')
$pakName = if ($Program -eq 'SouthParkBrazilRecompiled') { 'controllerpak-br.mpk' } else { 'controllerpak.mpk' }
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$Zip = (Resolve-Path -LiteralPath $Zip).Path; $Rom = (Resolve-Path -LiteralPath $Rom).Path
$test = Join-Path $root 'dist\pkgtest'
if (Test-Path -LiteralPath $test) { Remove-Item -LiteralPath $test -Recurse -Force }
Expand-Archive -LiteralPath $Zip -DestinationPath $test
$exe = Join-Path $test "$Program.exe"
$Work = Join-Path $Work "pkgtest-$PID"
New-Item -ItemType Directory -Force $Work | Out-Null
$fails = 0
function Report([string]$name, [bool]$ok, [string]$detail) {
    if (-not $ok) { $script:fails++ }
    Write-Output ("{0}  {1}  {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $detail)
}
function Start-Game([string[]]$arguments) {
    $params = @{ FilePath = $exe; PassThru = $true; WorkingDirectory = $test }
    if ($arguments) { $params.ArgumentList = $arguments }
    $p = Start-Process @params
    $null = $p.Handle
    return $p
}
function Stop-Game($p, [int]$waitMs = 15000) {
    # Returns the exit code after a normal window close, or 'killed'.
    if ($p.HasExited) { return $p.ExitCode }
    $p.Refresh()
    $null = $p.CloseMainWindow()
    if ($p.WaitForExit($waitMs)) { return $p.ExitCode }
    $p.Kill(); $p.WaitForExit(); return 'killed'
}
function Problems([string]$log) {
    if (-not (Test-Path -LiteralPath $log)) { return -1 }
    return @(Select-String -LiteralPath $log -Pattern 'crash\]|Failed to find|stalled').Count
}
function Arg([string]$path) { return '"' + $path + '"' }

$env:SP_EXE = $Program  # tools/shot.ps1 finds the window by program name
$env:SP_VOLUME = '50'; $env:SP_NOPAD = '1'; $env:SP_NOACTIVATE = '1'; $env:SP_MONITOR = 'auto'; $env:SP_WINDOW = '2760,40,640,480'

# --- A: as RecompLauncher starts it, to the main menu --------------------------------------
$data = Join-Path $test 'recompdata'
New-Item -ItemType Directory -Force $data | Out-Null
$cfg = Join-Path $data 'settings.cfg'
Set-Content -LiteralPath $cfg -Value "aspect = expand`nvolume = 50`ncontrol_style = n64" -NoNewline
$cfgBefore = Get-Content -LiteralPath $cfg -Raw
$env:RECOMPLAUNCHER = '1'; $env:RECOMPLAUNCHER_MODE = 'desktop'; $env:RECOMPLAUNCHER_DATA = $data
$env:SP_PAD_SCRIPT = '36000:START;36300:-;41000:START;41300:-;47000:START;47300:-;53000:A;53300:-;59000:START;59300:-'
# The setup step first (prepare in recomplauncher.json), then Play with no ROM.
$stepOut = Join-Path $Work 'prepare.txt'
$step = Start-Process -FilePath $exe -ArgumentList @('--prepare', '--data', (Arg $data), (Arg "--rom=$Rom")) -PassThru -WorkingDirectory $test -RedirectStandardOutput $stepOut
$null = $step.Handle
$ended = $step.WaitForExit(30000)
if (-not $ended) { $step.Kill() }
Report 'A setup step' ($ended -and $step.ExitCode -eq 0 -and (Test-Path -LiteralPath (Join-Path $data 'setup.done'))) "$(Get-Content -LiteralPath $stepOut | Select-Object -Last 1)"
Report 'A setup step leaves the settings file' ((Get-Content -LiteralPath $cfg -Raw) -eq $cfgBefore) ''
$p = Start-Game @('--data', (Arg $data))
Start-Sleep -Seconds 66
$shot = Join-Path $root 'shots\pkgtestA.png'
$shotOut = & (Join-Path $PSScriptRoot 'shot.ps1') -Out $shot
$alive = -not $p.HasExited
$code = Stop-Game $p
$log = Join-Path $data 'logs\southpark.log'
Report 'A launcher start, runs 66 s' $alive "$shotOut"
Report 'A window close exit code' ($code -eq 0) "code $code"
Report 'A log file' ((Problems $log) -eq 0) "problem lines $(Problems $log), $log"
Report 'A pak file made' (Test-Path -LiteralPath (Join-Path $data $pakName)) ''
Report 'A settings file untouched' ((Get-Content -LiteralPath $cfg -Raw) -eq $cfgBefore) ''
Report 'A nothing written beside the program' (-not (Test-Path -LiteralPath (Join-Path $test 'userdata'))) ''
$env:SP_PAD_SCRIPT = $null

# --- B: wrong ROM gives exit code 3, no message box ------------------------------------------
$dataB = Join-Path $test 'dataB'
$bad = Join-Path $Work 'wrong.z64'
[IO.File]::WriteAllBytes($bad, (New-Object byte[] 1048576))
$p = Start-Game @('--data', (Arg $dataB), '--rom', (Arg $bad))
$exited = $p.WaitForExit(15000)
if (-not $exited) { $p.Kill() }
Report 'B wrong ROM exit code' ($exited -and $p.ExitCode -eq 3) "exited $exited code $(if ($exited) { $p.ExitCode })"
$dataB2 = Join-Path $test 'dataB2'
$p = Start-Game @('--data', (Arg $dataB2), '--rom', (Arg (Join-Path $Work 'none.z64')))
$exited = $p.WaitForExit(15000)
if (-not $exited) { $p.Kill() }
Report 'B missing ROM exit code' ($exited -and $p.ExitCode -eq 3) "exited $exited code $(if ($exited) { $p.ExitCode })"

# --- C: other byte orders ---------------------------------------------------------------------
$bytes = [IO.File]::ReadAllBytes($Rom)
foreach ($kind in 'v64', 'n64') {
    $copy = New-Object byte[] $bytes.Length
    if ($kind -eq 'v64') { for ($i = 0; $i -lt $bytes.Length; $i += 2) { $copy[$i] = $bytes[$i + 1]; $copy[$i + 1] = $bytes[$i] } }
    else { for ($i = 0; $i -lt $bytes.Length; $i += 4) { $copy[$i] = $bytes[$i + 3]; $copy[$i + 1] = $bytes[$i + 2]; $copy[$i + 2] = $bytes[$i + 1]; $copy[$i + 3] = $bytes[$i] } }
    $swapped = Join-Path $Work "rom.$kind"
    [IO.File]::WriteAllBytes($swapped, $copy)
    $dataC = Join-Path $test "data_$kind"
    $p = Start-Game @('--data', (Arg $dataC), '--rom', (Arg $swapped))
    Start-Sleep -Seconds 20
    $alive = -not $p.HasExited
    $code = Stop-Game $p
    $logC = Join-Path $dataC 'logs\southpark.log'
    $running = (Test-Path -LiteralPath $logC) -and @(Select-String -LiteralPath $logC -Pattern 'vm region').Count -ge 2
    Report "C .$kind ROM runs" ($alive -and $running -and (Problems $logC) -eq 0) "alive $alive, game code running $running, exit $code"
    Remove-Item -LiteralPath $swapped
}
Remove-Item -LiteralPath $bad

# --- D: plain start, no arguments, no launcher -------------------------------------------------
$env:RECOMPLAUNCHER = $null; $env:RECOMPLAUNCHER_MODE = $null; $env:RECOMPLAUNCHER_DATA = $null
$beside = Join-Path $test $RomName
Copy-Item -LiteralPath $Rom -Destination $beside
$p = Start-Game @()
Start-Sleep -Seconds 20
$alive = -not $p.HasExited
$code = Stop-Game $p
$logD = Join-Path $test 'userdata\logs\southpark.log'
$running = (Test-Path -LiteralPath $logD) -and @(Select-String -LiteralPath $logD -Pattern 'vm region').Count -ge 2
Report 'D plain start runs, logs to userdata' ($alive -and $running -and (Problems $logD) -eq 0) "alive $alive, game code running $running"
Report 'D window close exit code' ($code -eq 0) "code $code"
Report 'D settings file written with defaults' ((Test-Path -LiteralPath (Join-Path $test 'userdata\settings.cfg')) -and (Get-Content -LiteralPath (Join-Path $test 'userdata\settings.cfg') -Raw) -match 'invert_look = no') ''
Remove-Item -LiteralPath $beside

Write-Output "pkgtest: $fails failures"
exit $fails
