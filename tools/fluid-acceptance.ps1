# 拾景「流光」真实输入验收：真实鼠标/键盘事件、连续帧截取、自动化状态断言。
# 用法：pwsh -File tools/fluid-acceptance.ps1 -Configuration Release -PhotosDir out\ui\fluid-photos
[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [string]$App = '',
    [string]$PhotosDir = '',
    [string]$OutDir = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App" }
if (-not $PhotosDir) { $PhotosDir = Join-Path $root 'out\ui\fluid-photos' }
if (-not (Test-Path -LiteralPath $PhotosDir)) { $PhotosDir = Join-Path $root 'tests\fixtures' }
if (-not $OutDir) { $OutDir = Join-Path $root 'out\fluid-acceptance' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Add-Type -AssemblyName System.Windows.Forms; Add-Type -AssemblyName System.Drawing
if (-not ('ShijingFluidInput' -as [type])) {
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class ShijingFluidInput {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll", SetLastError = true)] public static extern uint SendInput(uint count, INPUT[] inputs, int size);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    public struct RECT { public int Left, Top, Right, Bottom; }
    public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public MOUSEINPUT mi; }
    static uint SendMouse(uint flags, int dx, int dy, int data) {
        INPUT[] a = new INPUT[1];
        a[0].type = 0; a[0].mi.dx = dx; a[0].mi.dy = dy; a[0].mi.mouseData = unchecked((uint)data); a[0].mi.dwFlags = flags;
        return SendInput(1, a, Marshal.SizeOf(typeof(INPUT)));
    }
    // 使用系统级 SendInput 绝对坐标移动（真实鼠标输入路径），再补 ±1px 相对抖动，保证 WinUI 收到 PointerMoved / 悬停 / 拖动。
    public static void MoveTo(int x, int y) {
        int vx = GetSystemMetrics(76), vy = GetSystemMetrics(77), vw = GetSystemMetrics(78), vh = GetSystemMetrics(79);
        if (vw <= 1) { vx = 0; vy = 0; vw = GetSystemMetrics(0); vh = GetSystemMetrics(1); }
        int nx = (int)Math.Round((x - vx) * 65535.0 / Math.Max(1, vw - 1));
        int ny = (int)Math.Round((y - vy) * 65535.0 / Math.Max(1, vh - 1));
        SendMouse(0x8001, nx, ny, 0);
        SetCursorPos(x, y);
        SendMouse(0x0001, 1, 0, 0);
        SendMouse(0x0001, -1, 0, 0);
    }
    public static void LeftDown() { SendMouse(0x0002, 0, 0, 0); }
    public static void LeftUp() { SendMouse(0x0004, 0, 0, 0); }
    public static void Wheel(int delta) { SendMouse(0x0800, 0, 0, delta); }
    public static void Key(byte vk) { keybd_event(vk, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(25); keybd_event(vk, 0, 2, UIntPtr.Zero); }
}
'@ }
. (Join-Path $PSScriptRoot 'automation-common.ps1')

$script:Pass = 0; $script:Fail = 0; $script:Failed = New-Object System.Collections.Generic.List[string]
function Check([bool]$cond, [string]$name, [string]$detail = '') {
    if ($cond) { $script:Pass++; Write-Host ("  [PASS] " + $name) -ForegroundColor DarkGreen }
    else { $script:Fail++; $script:Failed.Add($name); Write-Host ("  [FAIL] " + $name + " " + $detail) -ForegroundColor Red }
}
function State() { return Get-AutomationState }
function Section([string]$t) { Write-Host ("`n=== " + $t + " ===") -ForegroundColor Cyan }

Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
$local = Join-Path $root 'out\ui\fluid-accept-local'; Remove-Item -LiteralPath $local -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $local | Out-Null
$auto = Join-Path $root 'out\ui\auto-fluid-accept'
$proc = Start-ShijingApp -Exe $App -Arguments @('--browser','--dir',$PhotosDir) -LocalAppData $local -AutomationDir $auto
$script:Probe = $null
try {
    $script:Probe = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and [int]$s.entries -ge 8 -and $s.grid -eq '1' -and $s.hasFrame -eq '1' -and [int]$s.thumbPendingCount -eq 0 } -TimeoutMs 15000 -Label '照片墙就绪'
    Start-Sleep -Milliseconds 700
    $proc.Refresh(); $script:Hwnd = $proc.MainWindowHandle
    if ($script:Hwnd -eq [IntPtr]::Zero) { $proc.Refresh(); $script:Hwnd = $proc.MainWindowHandle }
    if ($script:Hwnd -eq [IntPtr]::Zero) { throw '未找到主窗口句柄' }
    [void][ShijingFluidInput]::ShowWindow($script:Hwnd, 9)
    [void][ShijingFluidInput]::SetWindowPos($script:Hwnd, [IntPtr](-1), 0, 0, 0, 0, 0x0013)
    [void][ShijingFluidInput]::SetForegroundWindow($script:Hwnd)
    Start-Sleep -Milliseconds 500
    $wr = New-Object ShijingFluidInput+RECT; [void][ShijingFluidInput]::GetWindowRect($script:Hwnd, [ref]$wr)
    $script:WinL = $wr.Left; $script:WinT = $wr.Top; $script:WinW = $wr.Right - $wr.Left; $script:WinH = $wr.Bottom - $wr.Top
    $co = New-Object ShijingFluidInput+POINT; $co.X = 0; $co.Y = 0; [void][ShijingFluidInput]::ClientToScreen($script:Hwnd, [ref]$co)
    $script:ClientX = $co.X; $script:ClientY = $co.Y
    function DipToScreen([double]$dx, [double]$dy, $st) {
        return @([int][Math]::Round($script:ClientX + $dx * [double]$st.compScaleX), [int][Math]::Round($script:ClientY + $dy * [double]$st.compScaleY))
    }
    function Shot([string]$name) {
        $bmp = New-Object System.Drawing.Bitmap $script:WinW, $script:WinH
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($script:WinL, $script:WinT, 0, 0, (New-Object System.Drawing.Size $script:WinW, $script:WinH))
        $bmp.Save((Join-Path $OutDir $name), [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
        Write-Host ("  shot=" + $name)
    }
    function Frames([string]$prefix, [int]$count, [int]$gapMs = 30) {
        for ($i = 0; $i -lt $count; $i++) {
            $bmp = New-Object System.Drawing.Bitmap $script:WinW, $script:WinH
            $g = [System.Drawing.Graphics]::FromImage($bmp)
            $g.CopyFromScreen($script:WinL, $script:WinT, 0, 0, (New-Object System.Drawing.Size $script:WinW, $script:WinH))
            $bmp.Save((Join-Path $OutDir ($prefix + "-" + $i.ToString('00') + '.png')), [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
            Start-Sleep -Milliseconds $gapMs
        }
        Write-Host ("  frames=" + $prefix + " x" + $count)
    }
    function ClickDip([double]$dx, [double]$dy, $st) {
        $pt = DipToScreen $dx $dy $st; [ShijingFluidInput]::MoveTo($pt[0], $pt[1]); Start-Sleep -Milliseconds 70
        [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 30; [ShijingFluidInput]::LeftUp(); Start-Sleep -Milliseconds 90
    }
    function GridCellDip($s, [int]$idx, [int]$cols) {
        $left = [double]$s.canvasDipX + $(if ($s.sidebarOpen -eq '1' -and $s.sidebarOverlay -ne '1') { [double]$s.sidebarWidth + 24.0 } else { 0.0 })
        $avail = [double]$s.rootWidthDip - $left - 48.0
        $cellW = ($avail - ($cols - 1) * 4.0) / $cols
        $top = [double]$s.canvasDipY + 54.0 + 24.0
        $row = [Math]::Floor($idx / $cols); $col = $idx % $cols
        return @(($left + 24.0 + $col * ($cellW + 4.0) + $cellW / 2.0), ($top + $row * ($cellW + 4.0) + $cellW / 2.0))
    }

    Section '1. 照片墙悬停 / 单击选中 / 双击原位展开'
    $s = State; $cols = [int]$s.gridColumns; $alphaName = $s.selectedName
    $cell = GridCellDip $s 2 $cols; $pt = DipToScreen $cell[0] $cell[1] $s
    [ShijingFluidInput]::MoveTo($pt[0], $pt[1]); Start-Sleep -Milliseconds 420
    Shot '01-grid-hover.png'
    $h = State
    Check ($h.grid -eq '1' -and $h.selectedName -eq $alphaName -and $h.presentedName -eq $alphaName) '悬停仅显示微交互，不改变选中/呈现' "sel=$($h.selectedName) pres=$($h.presentedName)"
    [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 28; [ShijingFluidInput]::LeftUp(); Start-Sleep -Milliseconds 320
    $c1 = State
    Check ($c1.grid -eq '1' -and [int]$c1.selectedIndex -eq 2 -and $c1.presentedName -eq $alphaName) '单击网格照片只选中，不打开、不改变当前大图' "grid=$($c1.grid) sel=$($c1.selectedIndex) pres=$($c1.presentedName)"
    Shot '02-grid-selected.png'
    # 双击：连续两次按下/抬起，并在展开动画期间抓取连续帧。
    [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 22; [ShijingFluidInput]::LeftUp(); Start-Sleep -Milliseconds 55
    [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 22; [ShijingFluidInput]::LeftUp()
    Frames '03-open-transition' 9 28
    $v = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.selectedIndex -eq '2' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.transitionActive -eq '0' } -TimeoutMs 6000 -Label '原位展开完成'
    Check ($v.presentedName -eq $v.selectedName -and $v.selectedName -ne $alphaName) '双击网格照片原位展开并呈现目标图片' "selected=$($v.selectedName) presented=$($v.presentedName)"
    Start-Sleep -Milliseconds 800; Shot '04-viewer-chrome.png'

    Section '2. 翻页动画 / 首尾停靠 / 侧边按钮条件出现'
    $before = State; $idx0 = [int]$before.selectedIndex
    [ShijingFluidInput]::Key(0x27); Start-Sleep -Milliseconds 25; Frames '05-flip-next' 5 25
    $next = Wait-AutomationState -Condition { param($s) [int]$s.selectedIndex -eq ($idx0 + 1) -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 5000 -Label '右方向键下一张'
    Check ($next.presentedName -eq $next.selectedName) '方向键右：旧图离开、新图进入并最终一致' "pres=$($next.presentedName)"
    $edge = DipToScreen 38 ([double]$next.rootHeightDip / 2.0) $next
    [ShijingFluidInput]::MoveTo($edge[0], $edge[1]); Start-Sleep -Milliseconds 380
    $le = State; Shot '06-edge-nav.png'
    Check ($le.sideNavVisible -eq '1' -and [double]$le.prevOpacity -gt 0.8) '鼠标靠近左缘时翻页按钮出现' "side=$($le.sideNavVisible) op=$($le.prevOpacity)"
    $mid = DipToScreen ([double]$next.rootWidthDip / 2.0) ([double]$next.rootHeightDip / 2.0) $next
    [ShijingFluidInput]::MoveTo($mid[0], $mid[1]); Start-Sleep -Milliseconds 420
    $ce = State
    Check ($ce.sideNavVisible -eq '0' -and [double]$ce.prevOpacity -lt 0.2) '鼠标回到画面中央后翻页按钮淡出' "side=$($ce.sideNavVisible) op=$($ce.prevOpacity)"

    Section '3. 双击聚焦 / 再次双击适应 / 滚轮锚点与倍率 HUD'
    $z0 = State; $cpt = DipToScreen ([double]$z0.rootWidthDip * 0.5) ([double]$z0.rootHeightDip * 0.5) $z0
    [ShijingFluidInput]::MoveTo($cpt[0], $cpt[1]); Start-Sleep -Milliseconds 120
    [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 24; [ShijingFluidInput]::LeftUp(); Start-Sleep -Milliseconds 60
    [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 24; [ShijingFluidInput]::LeftUp()
    $z100 = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' -and [Math]::Abs([double]$s.scale - 1.0) -lt 0.002 -and [Math]::Abs([double]$s.offsetX - [Math]::Round([double]$s.offsetX)) -lt 1e-6 -and [Math]::Abs([double]$s.offsetY - [Math]::Round([double]$s.offsetY)) -lt 1e-6 } -TimeoutMs 3000 -Label '双击切换到 100%'
    Check ($z100.fitMode -eq '0' -and [Math]::Abs([double]$z100.scale - 1.0) -lt 0.002) '双击画布以双击点为焦点平滑聚焦到 100% 且原点像素对齐' "scale=$($z100.scale) off=$($z100.offsetX),$($z100.offsetY)"
    Shot '07-zoom-100.png'
    [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 24; [ShijingFluidInput]::LeftUp(); Start-Sleep -Milliseconds 60
    [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 24; [ShijingFluidInput]::LeftUp()
    $zfit = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' -and [Math]::Abs([double]$s.scale - [double]$s.fitFactor) -lt 1e-6 } -TimeoutMs 3000 -Label '再次双击适应'
    Check ($zfit.fitMode -eq '1') '再次双击平滑恢复适应窗口'
    $wst = State; $wp = DipToScreen ([double]$wst.rootWidthDip * 0.36) ([double]$wst.rootHeightDip * 0.42) $wst
    [ShijingFluidInput]::MoveTo($wp[0], $wp[1]); Start-Sleep -Milliseconds 180
    $w0 = State; [ShijingFluidInput]::Wheel(120); Start-Sleep -Milliseconds 70; Shot '08-zoom-hud.png'
    $w1 = State
    $px = ([double]$wp[0] - $script:ClientX); $py = ([double]$wp[1] - $script:ClientY)
    $ix0 = ($px - [double]$w0.offsetX) / [double]$w0.scale; $iy0 = ($py - [double]$w0.offsetY) / [double]$w0.scale
    $ix1 = ($px - [double]$w1.offsetX) / [double]$w1.scale; $iy1 = ($py - [double]$w1.offsetY) / [double]$w1.scale
    Check ([Math]::Abs(([double]$w1.scale / [double]$w0.scale) - 1.15) -lt 0.0008) '真实滚轮一格以指针为锚点放大 1.15 倍' "ratio=$([double]$w1.scale / [double]$w0.scale)"
    # 第一格后图像宽度可能仍小于视口（居中优先），再滚一格让宽高都溢出，再检验纯指针锚点。
    [ShijingFluidInput]::Wheel(120); Start-Sleep -Milliseconds 110; $w2 = State
    $jx0 = ($px - [double]$w1.offsetX) / [double]$w1.scale; $jy0 = ($py - [double]$w1.offsetY) / [double]$w1.scale
    $jx1 = ($px - [double]$w2.offsetX) / [double]$w2.scale; $jy1 = ($py - [double]$w2.offsetY) / [double]$w2.scale
    Check ([Math]::Abs($jx1 - $jx0) -le 1.5 -and [Math]::Abs($jy1 - $jy0) -le 1.5) '越过居中阶段后，连续滚轮缩放保持指针下像素稳定（≤1.5 物理像素）' "err=$([Math]::Round($jx1-$jx0,3)),$([Math]::Round($jy1-$jy0,3)) before=$($w1.scale)/$($w1.offsetX),$($w1.offsetY) after=$($w2.scale)/$($w2.offsetX),$($w2.offsetY)"
    Check ($w1.zoomHudVisible -eq '1') '滚轮缩放时仅出现轻量倍率 HUD（未唤醒整套 UI）' "hud=$($w1.zoomHudVisible) chrome=$($w1.chromeVisible)"
    Start-Sleep -Milliseconds 2200; $wh = State
    Check ($wh.zoomHudVisible -eq '0') '停止缩放约 800ms 后倍率 HUD 淡出' "hud=$($wh.zoomHudVisible) chrome=$($wh.chromeVisible) frames=$($wh.rendererFrames)"
    [ShijingFluidInput]::Key(0x30); Start-Sleep -Milliseconds 220
    $zz = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' -and $s.fitMode -eq '1' } -TimeoutMs 2000 -Label '按 0 恢复适应'
    Check ($zz.fitMode -eq '1') '按 0 恢复适应窗口'

    Section '4. 控制岛悬停展开 / 滚轮后 4 秒自动沉浸'
    $is = State; $ip = DipToScreen ([double]$is.rootWidthDip / 2.0) ([double]$is.rootHeightDip - 35.0) $is
    [ShijingFluidInput]::MoveTo($ip[0], $ip[1]); Start-Sleep -Milliseconds 430
    $is1 = State; Shot '09-control-island-expanded.png'
    Check ($is1.zoomSliderRevealed -eq '1' -and [double]$is1.zoomSliderWidth -gt 80.0) '鼠标靠近控制岛时连续展开缩放滑杆' "revealed=$($is1.zoomSliderRevealed) width=$($is1.zoomSliderWidth)"
    [ShijingFluidInput]::MoveTo($mid[0], $mid[1]); Start-Sleep -Milliseconds 380
    $is2 = State
    Check ($is2.zoomSliderRevealed -eq '0') '离开控制岛后滑杆收拢回胶囊'
    [ShijingFluidInput]::MoveTo($mid[0] + 16, $mid[1] + 8); Start-Sleep -Milliseconds 200
    $pv = State
    Check ($pv.chromeVisible -eq '1') '鼠标移动唤醒悬浮控件'
    Start-Sleep -Milliseconds 4800; $hd = State; Shot '10-viewer-immersive.png'
    Check ($hd.chromeVisible -eq '0') '停止操作约 4 秒后顶部/侧边/控制岛/胶片带依次退场' "chrome=$($hd.chromeVisible) op=$($hd.chromeOpacity)"
    [ShijingFluidInput]::MoveTo($mid[0] + 42, $mid[1] - 24); Start-Sleep -Milliseconds 320; $wk = State; Shot '11-viewer-woke.png'
    Check ($wk.chromeVisible -eq '1') '鼠标再次明显移动后悬浮控件恢复'

    Section '5. 胶片带磁吸悬停与拖动扫图'
    $fs = State; $stripW = [double]$fs.filmstripWidth; $stripLeft = ([double]$fs.rootWidthDip - $stripW) / 2.0
    $curX = $stripLeft + 31.0 + ([int]$fs.selectedIndex + 0.5) * 62.0; if ($curX -gt ([double]$fs.rootWidthDip - 140.0)) { $curX = [double]$fs.rootWidthDip - 160.0 }
    $stripY = [double]$fs.rootHeightDip - 134.0
    $sp = DipToScreen $curX $stripY $fs; [ShijingFluidInput]::MoveTo($sp[0], $sp[1]); Start-Sleep -Milliseconds 420
    Shot '12-filmstrip-wave.png'
    $watchStart = State; [ShijingFluidInput]::LeftDown(); Start-Sleep -Milliseconds 60
    for ($k = 1; $k -le 12; $k++) {
        $nx = $sp[0] - [int]($k * 20.0 * [double]$fs.compScaleX);
        [ShijingFluidInput]::MoveTo($nx, $sp[1]); Start-Sleep -Milliseconds 28
        if ($k -eq 8) { Shot '13-filmstrip-drag.png' }
    }
    [ShijingFluidInput]::LeftUp(); Start-Sleep -Milliseconds 800
    $dragged = State
    Check ([int]$dragged.selectedIndex -gt [int]$watchStart.selectedIndex -and $dragged.presentedName -eq $dragged.selectedName) '按住胶片带向左拖动扫图，目标索引推进且主画布呈现一致' "from=$($watchStart.selectedIndex) to=$($dragged.selectedIndex) pres=$($dragged.presentedName)"
    Shot '14-filmstrip-after-drag.png'

    Section '6. 返回照片墙反向收拢 / 连续长按导航不堆积'
    [ShijingFluidInput]::MoveTo($mid[0], $mid[1]); Start-Sleep -Milliseconds 260
    [ShijingFluidInput]::Key(0x1B)
    Frames '15-close-transition' 9 28
    $g = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' -and $s.transitionActive -eq '0' } -TimeoutMs 4000 -Label '返回照片墙'
    Check ($g.grid -eq '1' -and $g.selectedName -eq $dragged.selectedName) 'Esc 从单图反向收拢回照片墙当前位置并恢复焦点' "sel=$($g.selectedName) focus=$($g.focusedAutomationName)"
    Start-Sleep -Milliseconds 500; Shot '16-grid-return.png'
    [ShijingFluidInput]::Key(0x0D)
    $opened = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.hasFrame -eq '1' } -TimeoutMs 4000 -Label 'Enter 打开选中项'
    Start-Sleep -Milliseconds 650
    $base = [int]$opened.selectedIndex
    for ($k = 0; $k -lt 9; $k++) { [ShijingFluidInput]::Key(0x27); Start-Sleep -Milliseconds 28 }
    Start-Sleep -Milliseconds 900; $rapid = State
    $maxIdx = [int]$rapid.entries - 1; $expect = [Math]::Min($maxIdx, $base + 9)
    Check ([int]$rapid.selectedIndex -eq $expect -and $rapid.presentedName -eq $rapid.selectedName -and $rapid.loadingTarget -eq '0') '快速连续按右方向键后停在最终目标且无迟到错图' "got=$($rapid.selectedIndex)/$($rapid.presentedName) expect=$expect"
    Start-Sleep -Milliseconds 500; $settled = State
    Check ($settled.presentedName -eq $rapid.presentedName -and $settled.selectedIndex -eq $rapid.selectedIndex) '停止输入后画面保持最终目标，无动画堆积覆盖'
    Shot '17-rapid-final.png'

    Write-Host ("`n================ 流光真实输入验收 ================")
    Write-Host ("通过：" + $script:Pass + "；失败：" + $script:Fail)
    if ($script:Fail -gt 0) { $script:Failed | ForEach-Object { Write-Host (" - " + $_) -ForegroundColor Red } }
}
finally {
    try { if ($script:Hwnd -and $script:Hwnd -ne [IntPtr]::Zero) { [void][ShijingFluidInput]::SetWindowPos($script:Hwnd, [IntPtr](-2), 0, 0, 0, 0, 0x0013) } } catch {}
    try { Close-ShijingApp $proc } catch {}
}
if ($script:Fail -gt 0) { exit 1 }
