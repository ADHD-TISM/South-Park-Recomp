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

# --- RecompLauncher's setup step (prepare) and Play without a ROM -----------------------------
# Returns the exit code; the step's output is in $script:said.
function Setup([string]$data, [string]$rom) {
    $a = @('--prepare', '--data', "`"$(Join-Path $dir $data)`"")
    if ($rom) { $a += "`"--rom=$rom`"" }
    $out = Join-Path $dir 'setup.out'; $err = Join-Path $dir 'setup.err'
    $p = Start-Process -FilePath $exe -ArgumentList $a -PassThru -WorkingDirectory $dir -RedirectStandardOutput $out -RedirectStandardError $err
    $null = $p.Handle
    if (-not $p.WaitForExit(40000)) { $p.Kill(); return 'hung' }
    $script:said = "$(Get-Content $out | Select-Object -Last 1)$(if ((Get-Item $err).Length) { ' | stderr: ' + (Get-Content $err -Raw).Trim() })"
    return $p.ExitCode
}
function Marker([string]$data) {
    $f = Join-Path $dir "$data\setup.done"
    if (-not (Test-Path $f)) { return 'none' }
    if ((Get-Content $f -Raw) -match 'southpark\.n64\.br') { return 'br' } else { return 'us' }
}
# Play as the launcher does it: which game runs after 12 s ('us', 'br' or 'exit N').
function Play([string]$data) {
    $p = Start-Process -FilePath $exe -ArgumentList @('--data', "`"$(Join-Path $dir $data)`"") -PassThru -WorkingDirectory $dir
    $null = $p.Handle; Start-Sleep 12
    if ($p.HasExited) { return "exit $($p.ExitCode)" }
    $c = Child
    $game = if ($c) { 'br' } else { 'us' }
    if ($c) { $null = $c.CloseMainWindow() } else { $null = $p.CloseMainWindow() }
    if (-not $p.WaitForExit(15000)) { $p.Kill(); return "$game, did not close" }
    return $game
}
function Check([string]$name, $got, $want) { Report $name ("$got" -eq "$want") "got $got, want $want" }

$brCopy = 'southpark.n64.br.1.0.z64'; $usCopy = 'southpark.n64.us.1.0.z64'
$damaged = Join-Path $dir 'damaged.z64'
$bytes = [IO.File]::ReadAllBytes($br); $bytes[0x800000] = $bytes[0x800000] -bxor 1; [IO.File]::WriteAllBytes($damaged, $bytes)
$v64 = Join-Path $dir 'br.v64'
$bytes = [IO.File]::ReadAllBytes($br); for ($i = 0; $i -lt $bytes.Length; $i += 2) { $t = $bytes[$i]; $bytes[$i] = $bytes[$i + 1]; $bytes[$i + 1] = $t }; [IO.File]::WriteAllBytes($v64, $bytes)

Check 'setup: Brazilian ROM, exit code' (Setup 's1' $br) 0
Report 'setup: Brazilian ROM, last line' ($said -eq 'progress 1.00 ROM checked and copied') $said
Check 'setup: marker says Brazil' (Marker 's1') 'br'
Report 'setup: Brazilian copy kept' (Test-Path (Join-Path $dir "s1\$brCopy")) ''
Check 'Play with no ROM starts the Brazilian game' (Play 's1') 'br'
Check 'setup again with no ROM' "$(Setup 's1' '') $said" '0 progress 1.00 Already built'
Check 'setup again, the ROM gone' "$(Setup 's1' (Join-Path $dir 'gone.z64')) $said" '0 progress 1.00 Already built'
Check 'marker still Brazil' (Marker 's1') 'br'
Check 'setup: USA ROM in the same folder' (Setup 's1' $us) 0
Check 'marker says USA' (Marker 's1') 'us'
Check 'Play with no ROM starts the USA game' (Play 's1') 'us'
Check 'back to the Brazilian ROM' "$(Setup 's1' $br) $said" '0 progress 1.00 Already built'
Check 'marker says Brazil again' (Marker 's1') 'br'

Check 'USA set up' (Setup 's2' $us) 0
$code = Setup 's2' $damaged
Report 'then a damaged Brazilian ROM: wrong-input' ($code -eq 3 -and $said -match '^wrong-input game That is South Park \(Brazil\), but the file is damaged') "code $code, $said"
Check 'the USA setup is kept' (Marker 's2') 'us'
Check 'and plays' (Play 's2') 'us'
$p = Start-Us $br 's2'; Start-Sleep 12; $p.Kill(); Start-Sleep 2
Check 'a direct Brazilian start leaves the USA setup' (Marker 's2') 'us'

Check 'setup: Brazilian .v64' "$(Setup 's3' $v64) $(Marker 's3')" '0 br'
Check 'setup: Brazilian ROM second in a zip' "$(Setup 's4' $zip) $(Marker 's4')" '0 br'
[IO.File]::WriteAllText((Join-Path $dir 's4\setup.done'), '')
Check 'empty marker, no ROM: the copy that is there' "$(Setup 's4' '') $(Marker 's4')" '0 br'
Remove-Item (Join-Path $dir "s3\$brCopy")
Check 'the Brazilian copy gone: Play exits 3' (Play 's3') 'exit 3'
Check 'and the marker is gone' (Marker 's3') 'none'
Check 'setup with nothing kept and no ROM' (Setup 's5' '') 1

# Both games set up, Brazil last; its copy and its ROM go: never the USA game by itself.
$null = Setup 's6' $us; $null = Setup 's6' $br
Remove-Item (Join-Path $dir "s6\$brCopy")
Check 'Brazilian copy gone, USA copy there: Play exits 3' (Play 's6') 'exit 3'
Check 'then setup with no ROM asks for it' "$(Setup 's6' '') $(Marker 's6')" '1 none'
Check 'and the Brazilian ROM sets it up again' "$(Setup 's6' $br) $(Marker 's6') $(Play 's6')" '0 br br'
# An empty marker and no copy: Play takes the marker away, so the launcher asks for the setup.
New-Item -ItemType Directory (Join-Path $dir 's7') | Out-Null
[IO.File]::WriteAllText((Join-Path $dir 's7\setup.done'), '')
Check 'empty marker, nothing kept: Play' "$(Play 's7') $(Marker 's7')" 'exit 3 none'
# Only the first line of a marker left: not taken for the USA game.
$null = Setup 's6' $us; $null = Setup 's6' $br
[IO.File]::WriteAllText((Join-Path $dir 's6\setup.done'), "South Park: Recompiled 9.9.9`n")
$null = Play 's6'
Check 'setup puts a cut-short marker right' "$(Setup 's6' $br) $(Marker 's6') $(Test-Path (Join-Path $dir 's6\setup.last'))" '0 br False'
# By hand (no launcher), the USA program plays the USA game whatever was set up last.
$env:RECOMPLAUNCHER = $null
Check 'started by hand: the USA game' (Play 's6') 'us'
$env:RECOMPLAUNCHER = '1'
# A marker another program holds: code 5, not the other game.
$hold = [IO.File]::Open((Join-Path $dir 's6\setup.done'), 'Open', 'ReadWrite', 'None')
Check 'marker held by another program: Play' (Play 's6') 'exit 5'
$hold.Dispose()
Check 'and after that' (Play 's6') 'br'

# v0.2.2 wrote no game in the marker: the USA one.
[IO.File]::WriteAllText((Join-Path $dir 's2\setup.done'), "South Park: Recompiled 0.2.2`n")
Check 'a v0.2.2 setup plays the USA game' (Play 's2') 'us'

Remove-Item $child
$p = Start-Us $br 'd3'; $done = $p.WaitForExit(15000)
Report 'Brazilian program missing: exit code 1' ($done -and $p.ExitCode -eq 1) ''
if (-not $done) { $p.Kill() }
$code = Setup 's1' $br
Report 'setup with the Brazilian program missing: exit code 1' ($code -eq 1) "code $code, $said"
Remove-Item -Recurse -Force $z, $zip
Write-Output "handofftest: $fails failures"
exit $fails
