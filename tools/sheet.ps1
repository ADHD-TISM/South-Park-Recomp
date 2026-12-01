# Contact sheet: tile screenshots into one picture, 4 per row, each labelled with its name.
# Usage: sheet.ps1 -Out shots/sheet.png -Files a.png,b.png,...
param([string]$Out, [string[]]$Files, [int]$Cols = 4, [int]$W = 400, [int]$H = 300)
Add-Type -AssemblyName System.Drawing
$rows = [math]::Ceiling($Files.Count / $Cols)
$sheet = New-Object System.Drawing.Bitmap ($Cols * $W), ($rows * $H)
$g = [System.Drawing.Graphics]::FromImage($sheet)
$font = New-Object System.Drawing.Font 'Consolas', 12
for ($i = 0; $i -lt $Files.Count; $i++) {
    $img = [System.Drawing.Image]::FromFile((Resolve-Path $Files[$i]).Path)
    $x = ($i % $Cols) * $W; $y = [math]::Floor($i / $Cols) * $H
    $g.DrawImage($img, $x, $y, $W, $H)
    $g.DrawString([IO.Path]::GetFileNameWithoutExtension($Files[$i]), $font, [System.Drawing.Brushes]::Red, $x + 4, $y + 4)
    $img.Dispose()
}
$g.Dispose()
$sheet.Save((Join-Path (Get-Location) $Out), [System.Drawing.Imaging.ImageFormat]::Png)
$sheet.Dispose()
