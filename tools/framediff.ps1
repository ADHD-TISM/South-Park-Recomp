# Flicker locator: compare consecutive saved frames (from burst.ps1 -Save) and print,
# for each pair, where the picture changed, as a coarse grid of cells.
# Usage: framediff.ps1 -Prefix shots/b/l_ -Count 40 [-Threshold 24] [-Cols 24] [-Rows 18]
# Each cell shows 0-9: tenths of its pixels that changed by more than Threshold. '.' = none.
# -Flicker: count only pixels that changed and then changed back in the next frame (A, B, A).
param([string]$Prefix, [int]$Count = 40, [int]$Threshold = 24, [int]$Cols = 24, [int]$Rows = 18, [switch]$Flicker)

Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;
public class SpDiff {
    public static byte[] Load(string path, out int w, out int h) {
        using (Bitmap b = new Bitmap(path)) {
            w = b.Width; h = b.Height;
            BitmapData d = b.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            byte[] px = new byte[w * h * 4];
            for (int y = 0; y < h; y++) Marshal.Copy(IntPtr.Add(d.Scan0, y * d.Stride), px, y * w * 4, w * 4);
            b.UnlockBits(d);
            return px;
        }
    }
    public static string Grid(byte[] a, byte[] b, byte[] n, int w, int h, int threshold, int cols, int rows, out int changed) {
        int[] hit = new int[cols * rows]; int[] all = new int[cols * rows];
        changed = 0;
        for (int y = 0; y < h; y++) {
            int cy = y * rows / h;
            for (int x = 0; x < w; x++) {
                int i = (y * w + x) * 4;
                int d = Math.Max(Math.Abs(a[i] - b[i]), Math.Max(Math.Abs(a[i + 1] - b[i + 1]), Math.Abs(a[i + 2] - b[i + 2])));
                int c = cy * cols + x * cols / w;
                all[c]++;
                if (d > threshold && n != null) {
                    int back = Math.Max(Math.Abs(a[i] - n[i]), Math.Max(Math.Abs(a[i + 1] - n[i + 1]), Math.Abs(a[i + 2] - n[i + 2])));
                    if (back > threshold / 3) d = 0;
                }
                if (d > threshold) { hit[c]++; changed++; }
            }
        }
        StringBuilder sb = new StringBuilder();
        for (int r = 0; r < rows; r++) {
            sb.Append("    ");
            for (int c = 0; c < cols; c++) {
                int k = r * cols + c;
                if (hit[k] == 0) sb.Append('.');
                else sb.Append((char)('0' + Math.Min(9, hit[k] * 10 / all[k])));
            }
            sb.Append('\n');
        }
        return sb.ToString();
    }
}
"@
$frames = @()
for ($i = 0; $i -lt $Count; $i++) {
    $path = (Resolve-Path ("{0}{1:D2}.png" -f $Prefix, $i)).Path
    $w = 0; $h = 0
    $frames += ,([SpDiff]::Load($path, [ref]$w, [ref]$h))
}
$last = if ($Flicker) { $Count - 1 } else { $Count }
for ($i = 1; $i -lt $last; $i++) {
    $changed = 0
    $next = if ($Flicker) { $frames[$i + 1] } else { $null }
    $grid = [SpDiff]::Grid($frames[$i - 1], $frames[$i], $next, $w, $h, $Threshold, $Cols, $Rows, [ref]$changed)
    "{0:D2} -> {1:D2}: {2} pixels {3}" -f ($i - 1), $i, $changed, $(if ($Flicker) { "changed and came back" } else { "changed" })
    if ($changed -gt 200) { $grid }
}
