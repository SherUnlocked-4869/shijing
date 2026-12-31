# 真实桌面验收：真实 OS 窗口、系统截屏、真实鼠标/键盘输入（不依赖 CUA）。
[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [string]$App = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App" }
Add-Type -AssemblyName System.Windows.Forms; Add-Type -AssemblyName System.Drawing
if (-not ('ShijingDesktop' -as [type])) {
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class ShijingDesktop {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int cmd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, int data, UIntPtr extra);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    public struct RECT { public int Left, Top, Right, Bottom; }
    public struct POINT { public int X, Y; }
}
'@ }
. (Join-Path $PSScriptRoot 'automation-common.ps1')
$outDir = Join-Path $root 'out\desktop'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$local = Join-Path $root 'out\ui\local-desktop'; Remove-Item -LiteralPath $local -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $local | Out-Null
$auto = Join-Path $root 'out\ui\auto-desktop'
$fixtures = Join-Path $root 'tests\fixtures'
Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
$pass = 0; $fail = 0; $failed = New-Object System.Collections.Generic.List[string]
function Check { param([bool]$cond, [string]$name, [string]$detail=''); if($cond){$script:pass++; Write-Host "  [PASS] $name" -ForegroundColor DarkGreen}else{$script:fail++; $script:failed.Add($name); Write-Host "  [FAIL] $name $detail" -ForegroundColor Red} }
function Capture-Window {
    param([IntPtr]$hwnd, [string]$name)
    $r = New-Object ShijingDesktop+RECT; [void][ShijingDesktop]::GetWindowRect($hwnd, [ref]$r)
    $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size $w,$h))
    $p = Join-Path $outDir $name
    $bmp.Save($p, [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
    return $p
}
function Send-Key { param([byte]$vk); [ShijingDesktop]::keybd_event($vk, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 40; [ShijingDesktop]::keybd_event($vk, 0, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 120 }
$proc = Start-ShijingApp -Exe $App -Arguments @('--browser','--open',(Join-Path $root 'out\ui\拾景 测试\IMG_2.png'),'--no-storage') -LocalAppData $local -AutomationDir $auto
try {
    $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.fitMode -eq '1' } -TimeoutMs 10000 -Label 'desktop ready'
    Start-Sleep -Milliseconds 450
    $s = Get-AutomationState
    $proc.Refresh(); $hwnd = $proc.MainWindowHandle
    if ($hwnd -eq [IntPtr]::Zero) { $proc.Refresh(); $hwnd = $proc.MainWindowHandle }
    $script:Others = @(Get-Process | Where-Object { $_.MainWindowHandle -ne 0 -and $_.Id -ne $proc.Id -and $_.MainWindowHandle -ne $hwnd } | Select-Object -ExpandProperty MainWindowHandle -Unique)
    foreach ($oh in $script:Others) { try { [void][ShijingDesktop]::ShowWindow($oh, 6) } catch {} }
    [void][ShijingDesktop]::ShowWindow($hwnd, 9); [void][ShijingDesktop]::SetForegroundWindow($hwnd); Start-Sleep -Milliseconds 350
    $wr0 = New-Object ShijingDesktop+RECT; [void][ShijingDesktop]::GetWindowRect($hwnd, [ref]$wr0)
    [void][ShijingDesktop]::SetCursorPos([int](($wr0.Left+$wr0.Right)/2), [int]($wr0.Top+24)); [ShijingDesktop]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 30; [ShijingDesktop]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 500
    $fg = [ShijingDesktop]::GetForegroundWindow(); Check ($fg -eq $hwnd) '真实窗口取得前台焦点' "hwnd=$hwnd fg=$fg"
    $wr = New-Object ShijingDesktop+RECT; [void][ShijingDesktop]::GetWindowRect($hwnd, [ref]$wr)
    Check (($wr.Right - $wr.Left) -gt 600 -and ($wr.Bottom - $wr.Top) -gt 400) 'OS 窗口中存在可见尺寸' "rect=$($wr.Left),$($wr.Top),$($wr.Right),$($wr.Bottom)"
    $cr = New-Object ShijingDesktop+RECT; [void][ShijingDesktop]::GetClientRect($hwnd, [ref]$cr)
    $origin = New-Object ShijingDesktop+POINT; $origin.X = 0; $origin.Y = 0; [void][ShijingDesktop]::ClientToScreen($hwnd, [ref]$origin)
    $scaledCanvasW = [double]$s.canvasDipW * [double]$s.compScaleX
    $scaledCanvasH = [double]$s.canvasDipH * [double]$s.compScaleY
    Check ([Math]::Abs([double]$s.viewportW - $scaledCanvasW) -le 2.0 -and [Math]::Abs([double]$s.viewportH - $scaledCanvasH) -le 2.0 -and [double]$s.compScaleX -gt 0.99) '画布物理视口 = DIP×CompositionScale（高 DPI 像素对齐）' "viewport=$($s.viewportW)x$($s.viewportH) expected=$([Math]::Round($scaledCanvasW,1))x$([Math]::Round($scaledCanvasH,1)) comp=$($s.compScaleX)"
    $shot = Capture-Window $hwnd 'desktop-01-single.png'; Write-Host "  shot=$shot"
    $scale = [double]$s.compScaleX; $cx = [int]($origin.X + ([double]$s.canvasDipX + [double]$s.canvasDipW/2) * $scale); $cy = [int]($origin.Y + ([double]$s.canvasDipY + [double]$s.canvasDipH/2) * $scale)
    [void][ShijingDesktop]::SetCursorPos($cx, $cy); Start-Sleep -Milliseconds 180
    [ShijingDesktop]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 25; [ShijingDesktop]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 180
    [ShijingDesktop]::mouse_event(0x0800, 0, 0, 120, [UIntPtr]::Zero); Start-Sleep -Milliseconds 320
    $wheel = Get-AutomationState
    $ratio = [double]$wheel.scale / [double]$s.scale
    Check ($wheel.fitMode -eq '0' -and [Math]::Abs($ratio - 1.15) -lt 0.01) '真实鼠标滚轮一格按 1.15 倍缩放' "before=$($s.scale) after=$($wheel.scale) ratio=$ratio"
    $shot2 = Capture-Window $hwnd 'desktop-02-wheel-zoom.png'
    Send-Key 0x30
    $fit = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' } -TimeoutMs 3000 -Label 'real key 0 fit'
    Check ($fit.fitMode -eq '1') '真实键盘 0 恢复适应'
    # 双击中心：适应 -> 100%
    [void][ShijingDesktop]::SetCursorPos($cx, $cy); Start-Sleep -Milliseconds 120
    for($i=0; $i -lt 2; $i++){ [ShijingDesktop]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 35; [ShijingDesktop]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 55 }
    $actual = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' -and [Math]::Abs([double]$s.scale - 1.0) -lt 0.0001 -and $s.loadingTarget -eq '0' } -TimeoutMs 5000 -Label 'real double click 100%'
    Check ([Math]::Abs([double]$actual.scale - 1.0) -lt 0.0001) '真实鼠标双击从适应切到 100%'
    $shot3 = Capture-Window $hwnd 'desktop-03-doubleclick-100.png'
    # 真实拖拽：先真实滚轮再放大到图像溢出视口，向上拖动应产生负向平移并保持夹紧
    for ($n=0; $n -lt 4; $n++) { [ShijingDesktop]::mouse_event(0x0800, 0, 0, 120, [UIntPtr]::Zero); Start-Sleep -Milliseconds 90 }
    Start-Sleep -Milliseconds 320
    $preDrag = Get-AutomationState
    $y0 = [double]$preDrag.offsetY; $x0 = [double]$preDrag.offsetX
    Check (([double]$preDrag.imageH * [double]$preDrag.scale) -gt [double]$preDrag.viewportH -and [double]$preDrag.scale -gt 1.4) '真实滚轮连续放大后图像溢出视口（可平移）' "scale=$($preDrag.scale) scaledH=$([double]$preDrag.imageH*[double]$preDrag.scale) canvasH=$($preDrag.viewportH)"
    [ShijingDesktop]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
    for($k=1; $k -le 6; $k++){ [ShijingDesktop]::mouse_event(0x0001, 0, -14, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 25 }
    [ShijingDesktop]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 220
    $drag = Get-AutomationState
    $scaledH = [double]$drag.imageH * [double]$drag.scale
    Check ([Math]::Abs([double]$drag.offsetY - $y0) -gt 10 -and [double]$drag.offsetY -ge ([double]$drag.viewportH - $scaledH - 1.5) -and [double]$drag.offsetY -le 1.0) '真实鼠标竖直拖动产生平移且不露白（边界夹紧）' "y0=$y0 y1=$($drag.offsetY) canvasH=$($drag.viewportH) scaledH=$scaledH"
    $shot4 = Capture-Window $hwnd 'desktop-04-drag-pan.png'
    Send-Key 0x27
    $next = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '2' -and $s.presentedName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' } -TimeoutMs 5000 -Label 'real key right'
    Check ($next.presentedName -eq 'IMG_10.jpg') '真实键盘方向键翻到下一张 IMG_10.jpg'
    $shot5 = Capture-Window $hwnd 'desktop-05-next.png'
    Send-Key 0x47
    $grid = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' -and $s.entriesComplete -eq '1' } -TimeoutMs 4000 -Label 'real key G grid'
    Start-Sleep -Milliseconds 400
    Check ($grid.grid -eq '1') '真实键盘 G 进入网格'
    $shot6 = Capture-Window $hwnd 'desktop-06-grid.png'
    Send-Key 0x47
    $single = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.hasFrame -eq '1' } -TimeoutMs 4000 -Label 'real key G single'
    Check ($single.grid -eq '0') '真实键盘 G 回单图'
    Send-Key 0x25
    $prev = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' } -TimeoutMs 4000 -Label 'real key left'
    Check ($prev.presentedName -eq 'IMG_2.png') '真实键盘左方向键回到 IMG_2.png'
    Write-Host "\n真实桌面验收：通过 $pass 项，失败 $fail 项；证据目录 $outDir"
    if ($fail -gt 0) { $failed | ForEach-Object { Write-Host "  - $_" }; exit 1 }
} finally { Close-ShijingApp $proc; foreach ($oh in $script:Others) { try { [void][ShijingDesktop]::ShowWindow($oh, 9) } catch {} } }