# Make the RecompLauncher catalog art from captures in shots\ (1920x1080, widescreen).
# Usage: pwsh -File tools\catalogart.ps1    Output: dist\catalog-art\
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot -Parent
$out = Join-Path $root 'dist\catalog-art'
New-Item -ItemType Directory -Force $out | Out-Null

function Save-Part([string]$source, [string]$name, [int]$x, [int]$y, [int]$w, [int]$h, [int]$toW, [int]$toH) {
    $img = [System.Drawing.Image]::FromFile((Join-Path $root "shots\$source"))
    $bmp = New-Object System.Drawing.Bitmap $toW, $toH
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.DrawImage($img, (New-Object System.Drawing.Rectangle 0, 0, $toW, $toH), (New-Object System.Drawing.Rectangle $x, $y, $w, $h), [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose(); $img.Dispose()
    $bmp.Save((Join-Path $out $name), [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "$name ${toW}x${toH}"
}

# Icon: the title banner and the town, square, without the "press start" line.
Save-Part 'ttl57.png' 'icon-512.png' 530 0 860 860 512 512
# Backdrop: the title scene, doubled to 4K.
Save-Part 'ttl59.png' 'backdrop-3840x2160.png' 0 0 1920 1080 3840 2160
# Screenshots, as captured.
Save-Part 'ttl60.png' 'shot1-title.png' 0 0 1920 1080 1920 1080
Save-Part 'cat128.png' 'shot2-level1.png' 0 0 1920 1080 1920 1080
Save-Part 'tour2b.png' 'shot3-canyon.png' 0 0 1920 1080 1920 1080
Save-Part 'cat63.png' 'shot4-menu.png' 0 0 1920 1080 1920 1080
