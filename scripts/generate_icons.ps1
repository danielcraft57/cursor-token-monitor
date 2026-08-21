$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$assets = Join-Path $root 'assets'
New-Item -ItemType Directory -Force -Path $assets | Out-Null

function New-RoundedRectPath([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
  $p = New-Object System.Drawing.Drawing2D.GraphicsPath
  $d = $r * 2
  $p.AddArc($x, $y, $d, $d, 180, 90)
  $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
  $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
  $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
  $p.CloseFigure()
  return $p
}

function New-IconBitmap([int]$size) {
  $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
  $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
  $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
  $g.Clear([System.Drawing.Color]::Transparent)

  $pad = [Math]::Max(1, [int]($size * 0.04))
  $corner = [Math]::Max(3, $size * 0.22)
  $bgPath = New-RoundedRectPath $pad $pad ($size - 2 * $pad) ($size - 2 * $pad) $corner
  $bg = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 11, 18, 32))
  $g.FillPath($bg, $bgPath)
  $bg.Dispose()
  $bgPath.Dispose()

  $cx = $size / 2.0
  $cy = $size / 2.0
  $radius = $size * 0.28
  $thickness = [Math]::Max(2, $size * 0.11)
  $box = New-Object System.Drawing.RectangleF ($cx - $radius), ($cy - $radius), ($radius * 2), ($radius * 2)

  $penTrack = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 30, 41, 59), $thickness)
  $penTrack.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
  $penTrack.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
  $g.DrawArc($penTrack, $box, 0, 360)
  $penTrack.Dispose()

  $lgRect = New-Object System.Drawing.RectangleF ($box.X), ($box.Y), ($box.Width), ($box.Height)
  $lg = New-Object System.Drawing.Drawing2D.LinearGradientBrush (
    $lgRect,
    [System.Drawing.Color]::FromArgb(255, 52, 211, 153),
    [System.Drawing.Color]::FromArgb(255, 56, 189, 248),
    [System.Drawing.Drawing2D.LinearGradientMode]::ForwardDiagonal
  )
  $penRing = New-Object System.Drawing.Pen $lg, $thickness
  $penRing.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
  $penRing.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
  $g.DrawArc($penRing, $box, -90, 250)
  $penRing.Dispose()
  $lg.Dispose()

  $dotR = [Math]::Max(2, $size * 0.085)
  $dot = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 52, 211, 153))
  $g.FillEllipse($dot, $cx - $dotR, $cy - $dotR, $dotR * 2, $dotR * 2)
  $dot.Dispose()

  $g.Dispose()
  return $bmp
}

function Save-Ico([System.Drawing.Bitmap[]]$bitmaps, [string]$path) {
  $ms = New-Object System.IO.MemoryStream
  $bw = New-Object System.IO.BinaryWriter $ms
  $bw.Write([uint16]0)
  $bw.Write([uint16]1)
  $bw.Write([uint16]$bitmaps.Count)

  $frames = New-Object System.Collections.Generic.List[byte[]]
  foreach ($bmp in $bitmaps) {
    $png = New-Object System.IO.MemoryStream
    $bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)
    $frames.Add($png.ToArray()) | Out-Null
    $png.Dispose()
  }

  $offset = 6 + (16 * $bitmaps.Count)
  for ($i = 0; $i -lt $bitmaps.Count; $i++) {
    $bmp = $bitmaps[$i]
    $w = if ($bmp.Width -ge 256) { 0 } else { [byte]$bmp.Width }
    $h = if ($bmp.Height -ge 256) { 0 } else { [byte]$bmp.Height }
    $bw.Write([byte]$w)
    $bw.Write([byte]$h)
    $bw.Write([byte]0)
    $bw.Write([byte]0)
    $bw.Write([uint16]1)
    $bw.Write([uint16]32)
    $bw.Write([uint32]$frames[$i].Length)
    $bw.Write([uint32]$offset)
    $offset += $frames[$i].Length
  }
  foreach ($frame in $frames) { $bw.Write($frame) }
  $bw.Flush()
  [System.IO.File]::WriteAllBytes($path, $ms.ToArray())
  $bw.Dispose()
  $ms.Dispose()
}

$pngPath = Join-Path $assets 'icon.png'
$icoPath = Join-Path $assets 'icon.ico'
$master = New-IconBitmap 256
$master.Save($pngPath, [System.Drawing.Imaging.ImageFormat]::Png)

$sizes = @(16, 24, 32, 48, 64, 128, 256)
$frames = @()
foreach ($s in $sizes) {
  $frames += , (New-IconBitmap $s)
}
Save-Ico $frames $icoPath

foreach ($b in $frames) { $b.Dispose() }
$master.Dispose()

Write-Output "PNG: $pngPath"
Write-Output "ICO: $icoPath"
