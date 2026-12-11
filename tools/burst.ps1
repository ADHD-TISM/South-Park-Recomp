# Flicker check: capture N frames of the game window quickly and print, for each,
# the mean brightness and the mean difference from the previous frame.
# Usage: burst.ps1 -Count 24 -DelayMs 20 [-Save prefix]
param([int]$Count = 24, [int]$DelayMs = 20, [string]$Save = "")

Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public class SpBurst {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();

    public static Bitmap Grab(IntPtr h) {
        RECT r; GetClientRect(h, out r);
        Bitmap bmp = new Bitmap(r.R - r.L, r.B - r.T, PixelFormat.Format32bppArgb);
        using (Graphics g = Graphics.FromImage(bmp)) {
            IntPtr hdc = g.GetHdc();
            PrintWindow(h, hdc, 3);
            g.ReleaseHdc(hdc);
        }
        return bmp;
    }

    // Sample every 8th pixel. Returns mean luma of a, and mean absolute difference to b (b may be null).
    public static double[] Stats(Bitmap a, Bitmap b) {
        Rectangle rect = new Rectangle(0, 0, a.Width, a.Height);
        BitmapData da = a.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
        BitmapData db = b != null ? b.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb) : null;
        double sum = 0, diff = 0; int n = 0;
        byte[] ra = new byte[da.Stride]; byte[] rb = new byte[da.Stride];
        for (int y = 0; y < a.Height; y += 8) {
            Marshal.Copy(IntPtr.Add(da.Scan0, y * da.Stride), ra, 0, da.Stride);
            if (db != null) Marshal.Copy(IntPtr.Add(db.Scan0, y * db.Stride), rb, 0, db.Stride);
            for (int x = 0; x < a.Width; x += 8) {
                int i = x * 4;
                sum += (ra[i] + ra[i + 1] + ra[i + 2]) / 3.0;
                if (db != null) diff += (Math.Abs(ra[i] - rb[i]) + Math.Abs(ra[i + 1] - rb[i + 1]) + Math.Abs(ra[i + 2] - rb[i + 2])) / 3.0;
                n++;
            }
        }
        a.UnlockBits(da); if (db != null) b.UnlockBits(db);
        return new double[] { sum / n, diff / n };
    }
}
"@
[SpBurst]::SetProcessDPIAware() | Out-Null
$proc = Get-Process $(if ($env:SP_EXE) { $env:SP_EXE } else { "SouthParkRecompiled" }) -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { Write-Output "window not found"; exit 1 }
$h = $proc.MainWindowHandle
$frames = @()
$sw = [Diagnostics.Stopwatch]::StartNew()
for ($i = 0; $i -lt $Count; $i++) {
    $frames += ,@($sw.ElapsedMilliseconds, [SpBurst]::Grab($h))
    Start-Sleep -Milliseconds $DelayMs
}
$prev = $null
for ($i = 0; $i -lt $frames.Count; $i++) {
    $bmp = $frames[$i][1]
    $s = [SpBurst]::Stats($bmp, $prev)
    "{0,3} t={1,5}ms luma={2,6:F1} diff={3,6:F1}" -f $i, $frames[$i][0], $s[0], $s[1]
    if ($Save -ne "") { $bmp.Save(("{0}{1:D2}.png" -f $Save, $i), [System.Drawing.Imaging.ImageFormat]::Png) }
    $prev = $bmp
}
