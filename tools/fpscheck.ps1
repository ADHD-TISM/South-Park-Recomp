# Presented frame rate check: start level 1 by script, turn the camera, grab the window as fast
# as possible for a few seconds and count how many grabs differ from the one before.
# Usage: pwsh -File tools\fpscheck.ps1 -Framerate original|native|60|120|240|display [-Seconds 4]
# Prints grabs per second and distinct pictures per second. The grab rate limits what can be
# seen: distinct pictures per second cannot exceed it.
param([string]$Framerate = "original", [int]$Seconds = 4)
$root = Split-Path $PSScriptRoot -Parent
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public class SpFps {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    // Grab the window repeatedly for `ms` milliseconds; returns { grabs, distinct }.
    public static int[] Run(IntPtr h, int ms) {
        RECT r; GetClientRect(h, out r);
        int w = r.R - r.L, hgt = r.B - r.T;
        Bitmap bmp = new Bitmap(w, hgt, PixelFormat.Format32bppArgb);
        byte[] cur = new byte[w * hgt * 4], prev = new byte[w * hgt * 4];
        int grabs = 0, distinct = 0;
        var watch = System.Diagnostics.Stopwatch.StartNew();
        while (watch.ElapsedMilliseconds < ms) {
            using (Graphics g = Graphics.FromImage(bmp)) {
                IntPtr hdc = g.GetHdc();
                PrintWindow(h, hdc, 3);
                g.ReleaseHdc(hdc);
            }
            BitmapData d = bmp.LockBits(new Rectangle(0, 0, w, hgt), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            Marshal.Copy(d.Scan0, cur, 0, cur.Length);
            bmp.UnlockBits(d);
            bool same = true;
            for (int i = 0; i < cur.Length; i += 64) { if (cur[i] != prev[i] || cur[i + 1] != prev[i + 1]) { same = false; break; } }
            if (!same) distinct++;
            grabs++;
            byte[] t = prev; prev = cur; cur = t;
        }
        return new int[] { grabs, distinct };
    }
}
"@
$env:SP_VOLUME = '50'; $env:SP_NOPAD = '1'; $env:SP_NOACTIVATE = '1'; $env:SP_MONITOR = 'auto'; $env:SP_WINDOW = '2760,40,640,480'
$base = Get-Content -LiteralPath (Join-Path $root 'tools\level1.padscript') -Raw
$env:SP_PAD_SCRIPT = $base.Trim() + ';126000:RIGHT;160000:-'
# A fresh scratch data folder each run, never build\userdata (the owner's saves); last, so it wins.
$data = Join-Path $root 'shots\data-fpscheck'
Remove-Item -LiteralPath $data -Recurse -Force -ErrorAction SilentlyContinue
$arguments = '--rom "' + (Join-Path $root 'South Park (USA).z64') + '" --set framerate=' + $Framerate + ' --data "' + $data + '"'
$p = Start-Process -FilePath (Join-Path $root 'build\SouthParkRecompiled.exe') -ArgumentList $arguments -PassThru -WorkingDirectory (Join-Path $root 'build')
Start-Sleep -Seconds 132
$p.Refresh()
$result = [SpFps]::Run($p.MainWindowHandle, $Seconds * 1000)
"framerate=$Framerate : {0:N1} grabs per second, {1:N1} distinct pictures per second" -f ($result[0] / $Seconds), ($result[1] / $Seconds)
$null = $p.CloseMainWindow()
if (-not $p.WaitForExit(10000)) { $p.Kill() }
