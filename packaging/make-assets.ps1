[CmdletBinding()]
param(
    [string]$OutDir = ''
)
# 生成「拾景」MSIX 所需的 PNG 资产（深色渐变 + 落日 + 山峦的矢量式图形，不依赖字体）。
# 产物已随仓库提交（packaging/assets）；仅在资产缺失或想重新生成时运行本脚本。
$ErrorActionPreference = 'Stop'
if (-not $OutDir) { $OutDir = Join-Path $PSScriptRoot 'assets' }
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Add-Type -AssemblyName System.Drawing

function New-RoundedRectPath {
    param([System.Drawing.RectangleF]$Rect, [single]$Radius)
    $path = [System.Drawing.Drawing2D.GraphicsPath]::new()
    $d = [single]($Radius * 2)
    $path.AddArc($Rect.X, $Rect.Y, $d, $d, 180, 90)
    $path.AddArc($Rect.Right - $d, $Rect.Y, $d, $d, 270, 90)
    $path.AddArc($Rect.Right - $d, $Rect.Bottom - $d, $d, $d, 0, 90)
    $path.AddArc($Rect.X, $Rect.Bottom - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    return $path
}

function New-ShijingLogo {
    param([int]$Width, [int]$Height, [string]$Path)
    $bmp = [System.Drawing.Bitmap]::new($Width, $Height, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
        $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
        $g.Clear([System.Drawing.Color]::Transparent)

        $m = [Math]::Min($Width, $Height)
        $rect = [System.Drawing.RectangleF]::new(0, 0, $Width, $Height)
        $shape = New-RoundedRectPath -Rect $rect -Radius ([single]($m * 0.16))
        $rectI = [System.Drawing.Rectangle]::new(0, 0, $Width, $Height)
        $bg = [System.Drawing.Drawing2D.LinearGradientBrush]::new($rectI,
            [System.Drawing.Color]::FromArgb(255, 34, 52, 72),
            [System.Drawing.Color]::FromArgb(255, 9, 14, 22),
            [System.Drawing.Drawing2D.LinearGradientMode]::Vertical)
        $g.FillPath($bg, $shape)
        $g.SetClip($shape)

        # 落日
        $sunBrush = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(255, 246, 184, 92))
        $sunX = $Width * 0.66; $sunY = $Height * 0.28; $sunR = $m * 0.11
        $g.FillEllipse($sunBrush, [single]($sunX - $sunR), [single]($sunY - $sunR), [single]($sunR * 2), [single]($sunR * 2))

        # 远山（冷蓝）
        $far = [System.Drawing.PointF[]]@(
            [System.Drawing.PointF]::new($Width * 0.02, $Height * 0.86),
            [System.Drawing.PointF]::new($Width * 0.32, $Height * 0.40),
            [System.Drawing.PointF]::new($Width * 0.47, $Height * 0.62),
            [System.Drawing.PointF]::new($Width * 0.62, $Height * 0.44),
            [System.Drawing.PointF]::new($Width * 0.98, $Height * 0.86))
        $farBrush = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(255, 64, 101, 132))
        $g.FillPolygon($farBrush, $far)

        # 近山（青绿）
        $near = [System.Drawing.PointF[]]@(
            [System.Drawing.PointF]::new($Width * 0.00, $Height * 0.92),
            [System.Drawing.PointF]::new($Width * 0.24, $Height * 0.58),
            [System.Drawing.PointF]::new($Width * 0.41, $Height * 0.76),
            [System.Drawing.PointF]::new($Width * 0.56, $Height * 0.55),
            [System.Drawing.PointF]::new($Width * 1.00, $Height * 0.92))
        $nearBrush = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(255, 76, 156, 140))
        $g.FillPolygon($nearBrush, $near)

        # 前景暗带
        $bandBrush = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(255, 20, 42, 50))
        $g.FillRectangle($bandBrush, [single]0, [single]($Height * 0.92), [single]$Width, [single]($Height * 0.08))

        $g.ResetClip()
        $penWidth = [single][Math]::Max(1.0, $m * 0.02)
        $borderPen = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(80, 255, 255, 255), $penWidth)
        $g.DrawPath($borderPen, $shape)

        $borderPen.Dispose(); $bandBrush.Dispose(); $nearBrush.Dispose(); $farBrush.Dispose(); $sunBrush.Dispose(); $bg.Dispose(); $shape.Dispose()
    } finally {
        $g.Dispose()
    }
    try {
        $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $bmp.Dispose()
    }
}

$targets = @(
    @{ Name = 'StoreLogo.png'; Width = 50; Height = 50 },
    @{ Name = 'Square44x44Logo.png'; Width = 44; Height = 44 },
    @{ Name = 'Square150x150Logo.png'; Width = 150; Height = 150 },
    @{ Name = 'Wide310x150Logo.png'; Width = 310; Height = 150 }
)
foreach ($t in $targets) {
    $path = Join-Path $OutDir $t.Name
    New-ShijingLogo -Width $t.Width -Height $t.Height -Path $path
    Write-Host ("[assets] {0} ({1}x{2}, {3} bytes)" -f $t.Name, $t.Width, $t.Height, (Get-Item -LiteralPath $path).Length)
}
Write-Host "[assets] 完成：$OutDir"