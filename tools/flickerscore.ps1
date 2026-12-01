# Rank the bursts from tools/flickerhunt.sh by flicker: for each frame triple (A, B, C), count
# sampled pixels where B differs from A by more than -Threshold and C is back within half of it.
# A still scene scores 0; moving enemies or a turning camera score low; flicker scores high.
# Usage: powershell -File tools\flickerscore.ps1 [-Dir shots\fl] [-Threshold 40] [-Step 2]
param([string]$Dir = "shots\fl", [int]$Threshold = 40, [int]$Step = 2)
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public class SpFlick {
    public static byte[] Load(string path, out int w, out int h) {
        using (Bitmap bmp = new Bitmap(path)) {
            w = bmp.Width; h = bmp.Height;
            BitmapData d = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            byte[] px = new byte[w * h * 4];
            Marshal.Copy(d.Scan0, px, 0, px.Length);
            bmp.UnlockBits(d);
            return px;
        }
    }
    static int Diff(byte[] a, byte[] b, int i) {
        return Math.Abs(a[i] - b[i]) + Math.Abs(a[i + 1] - b[i + 1]) + Math.Abs(a[i + 2] - b[i + 2]);
    }
    // Returns { flicker pixels, changed pixels, worst triple index }.
    public static long[] Score(string[] files, int threshold, int step) {
        int w, h;
        if (step < 1) { step = 1; }
        byte[] a = Load(files[0], out w, out h), b = Load(files[1], out w, out h);
        long flick = 0, changed = 0, worst = 0, worstAt = 0;
        for (int f = 2; f < files.Length; f++) {
            byte[] c = Load(files[f], out w, out h);
            if (c.Length != a.Length || b.Length != a.Length) { a = b; b = c; continue; }
            long here = 0;
            for (int y = 0; y < h; y += step) {
                for (int x = 0; x < w; x += step) {
                    int i = (y * w + x) * 4;
                    int ab = Diff(a, b, i);
                    if (ab > threshold) {
                        changed++;
                        if (Diff(a, c, i) < threshold / 2) { here++; }
                    }
                }
            }
            flick += here;
            if (here > worst) { worst = here; worstAt = f - 1; }
            a = b; b = c;
        }
        return new long[] { flick, changed, worstAt };
    }
}
"@
$groups = Get-ChildItem $Dir -Filter *.png | Group-Object { $_.Name.Split('_')[0] } | Sort-Object { [int]$_.Name }
foreach ($g in $groups) {
    $files = $g.Group | Sort-Object Name | ForEach-Object { $_.FullName }
    if ($files.Count -lt 3) { continue }
    $r = [SpFlick]::Score($files, $Threshold, $Step)
    "{0,5} s  flicker {1,7}  changed {2,8}  worst frame {3,2}" -f $g.Name, $r[0], $r[1], $r[2]
}
