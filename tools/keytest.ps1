# Keyboard check: start the game with focus and press real keys (held 150 ms each) to walk
# from the logos to the main menu and into Options. Proves the keyboard bindings reach the game.
# Usage: pwsh -File tools\keytest.ps1 [-Extra "--set key_a=p"] [-AKey P]
# Screenshots: shots\key64.png (main menu), shots\key72.png (Options, opened with the A key).
param([string]$Extra = "", [string]$AKey = "X")
$root = Split-Path $PSScriptRoot -Parent
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class SpKeys {
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    public static void Tap(byte vk, int ms) {
        byte scan = (byte)MapVirtualKey(vk, 0);
        keybd_event(vk, scan, 0, UIntPtr.Zero);
        System.Threading.Thread.Sleep(ms);
        keybd_event(vk, scan, 2, UIntPtr.Zero);
    }
}
"@
$env:SP_VOLUME = '50'; $env:SP_NOPAD = '1'; $env:SP_MONITOR = 'auto'; $env:SP_WINDOW = '2760,40,640,480'
# A fresh scratch data folder each run, never build\userdata (the owner's saves); last, so it wins.
$data = Join-Path $root 'shots\data-keytest'
Remove-Item -LiteralPath $data -Recurse -Force -ErrorAction SilentlyContinue
$arguments = '--rom "' + (Join-Path $root 'South Park (USA).z64') + '" ' + $Extra + ' --data "' + $data + '"'
$p = Start-Process -FilePath (Join-Path $root 'build\SouthParkRecompiled.exe') -ArgumentList $arguments -PassThru -WorkingDirectory (Join-Path $root 'build')
$start = Get-Date
function Wait-Until([double]$seconds) {
    $left = $seconds - ((Get-Date) - $start).TotalSeconds
    if ($left -gt 0) { Start-Sleep -Milliseconds ([int]($left * 1000)) }
}
function Press([double]$at, [byte]$vk) {
    Wait-Until $at
    $p.Refresh()
    [SpKeys]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
    Start-Sleep -Milliseconds 200
    [SpKeys]::Tap($vk, 150)
}
$enter = 0x0D; $down = 0x53   # S: stick down (arrow keys need the extended-key flag)
$a = [byte][char]$AKey.ToUpper()
Press 36 $enter; Press 41 $enter; Press 47 $enter   # logos
Press 53 $a                                          # A skips the intro
Press 59 $enter                                      # title
Wait-Until 64
& (Join-Path $PSScriptRoot 'shot.ps1') -Out (Join-Path $root 'shots\key64.png')
Press 66 $down                                       # stick down: 150 ms moves 2 rows, to Options
Press 69 $a                                          # A opens it
Wait-Until 72
& (Join-Path $PSScriptRoot 'shot.ps1') -Out (Join-Path $root 'shots\key72.png')
$p.Refresh(); $null = $p.CloseMainWindow()
if (-not $p.WaitForExit(10000)) { $p.Kill() }
"exit code $($p.ExitCode)"
