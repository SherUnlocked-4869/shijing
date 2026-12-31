[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Debug',
    [string]$App = '',
    [string]$ScreensDir = '',
    [switch]$NoScreens
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App（请先运行 tools\build.ps1 -Configuration $Configuration）" }
if (-not $ScreensDir) { $ScreensDir = Join-Path $root 'out\screenshots' }
New-Item -ItemType Directory -Force -Path $ScreensDir | Out-Null
. (Join-Path $PSScriptRoot 'automation-common.ps1')

$uiRoot = Join-Path $root 'out\ui'
$script:TestDir = Join-Path $uiRoot '拾景 测试'
$fixtures = Join-Path $root 'tests\fixtures'
Remove-Item -LiteralPath $script:TestDir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $script:TestDir | Out-Null
$copyNames = @('IMG_1.jpg','IMG_2.png','IMG_10.jpg','IMG_11.jpg')
foreach ($n in $copyNames) { Copy-Item -LiteralPath (Join-Path $fixtures $n) $script:TestDir }
$hashBefore = @{}; $mtimeBefore = @{}
foreach ($n in $copyNames) {
    $p = Join-Path $script:TestDir $n
    $hashBefore[$n] = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash
    $mtimeBefore[$n] = (Get-Item -LiteralPath $p).LastWriteTimeUtc.Ticks
}
Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300
$script:OrigLocalAppData = $env:LOCALAPPDATA
$script:Pass = 0; $script:Fail = 0; $script:Failed = New-Object System.Collections.Generic.List[string]
$script:ScenarioCount = 0; $script:ScenarioFail = 0

function Check {
    param([bool]$Condition, [string]$Name, [string]$Detail = '')
    if ($Condition) {
        $script:Pass++
        Write-Host "  [PASS] $Name" -ForegroundColor DarkGreen
    } else {
        $script:Fail++; $script:ScenarioFail++
        $script:Failed.Add($Name)
        Write-Host "  [FAIL] $Name $Detail" -ForegroundColor Red
    }
}
function Run-UiScenario {
    param([string]$Name, [scriptblock]$Body)
    $script:ScenarioCount++
    $script:ScenarioFail = 0
    Write-Host "`n=== $Name ===" -ForegroundColor Cyan
    try { & $Body } catch {
        $script:Fail++; $script:ScenarioFail++
        $script:Failed.Add("$Name 异常：$($_.Exception.Message)")
        Write-Host "  [FAIL] $Name 异常：$($_.Exception.Message)" -ForegroundColor Red
    } finally {
        try { Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {}
    }
    if ($script:ScenarioFail -eq 0) { Write-Host "  >>> $Name 通过" -ForegroundColor Green }
    else { Write-Host "  >>> $Name 有 $script:ScenarioFail 项失败" -ForegroundColor Red }
}
function New-LocalData {
    param([string]$Name)
    $p = Join-Path $uiRoot ("local-" + ($Name -replace '[^A-Za-z0-9]+','_'))
    Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $p | Out-Null
    return $p
}
function New-AutoDir {
    param([string]$Name)
    $p = Join-Path $uiRoot ("auto-" + ($Name -replace '[^A-Za-z0-9]+','_'))
    Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $p | Out-Null
    return $p
}
function Capture-Ui {
    param([string]$FileName)
    if ($NoScreens) { return }
    $out = Join-Path $ScreensDir $FileName
    $r = Send-AutoCommand -Command "capture $out" -TimeoutMs 20000
    if (-not $r.Ok) { Write-Host "  [warn] UI capture failed: $($r.Message)" -ForegroundColor Yellow }
}
function Capture-Canvas {
    param([string]$FileName)
    if ($NoScreens) { return }
    $out = Join-Path $ScreensDir $FileName
    $r = Send-AutoCommand -Command "capture_canvas $out" -TimeoutMs 20000
    if (-not $r.Ok) { Write-Host "  [warn] canvas capture failed: $($r.Message)" -ForegroundColor Yellow }
}

# ================================================================ T01
Run-UiScenario 'T01 显式打开先出帧，目录枚举不抢焦点' {
    $local = New-LocalData 't01'; $auto = New-AutoDir 't01'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--open', (Join-Path $script:TestDir 'IMG_2.png'), '--quick', '--no-storage', '--enum-delay', '4500') -LocalAppData $local -AutomationDir $auto
    try {
        $early = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.entriesComplete -eq '0' -and $s.presentedName -eq 'IMG_2.png' } -TimeoutMs 3500 -Label 'T01 首帧早于枚举完成'
        Check ($early.presentedName -eq 'IMG_2.png') 'T01 放行前已显示目标 IMG_2.png'
        Check ($early.hasFrame -eq '1' -and $early.entriesComplete -eq '0') 'T01 目标帧在目录枚举完成前呈现'
        Check ($early.title -eq '拾景 — IMG_2.png') 'T01 标题属于目标帧'
        $done = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.selectedIndex -eq '1' -and $s.presentedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label 'T01 排序完成后定位 2/4'
        Check ($done.entries -eq '4' -and $done.selectedIndex -eq '1' -and $done.presentedIndex -eq '1') 'T01 枚举完成后定位 IMG_2（第 2 张 / 共 4 张），未跳回第一张'
        Start-Sleep -Milliseconds 350
        $stable = Get-AutomationState
        Check ($stable.selectedIndex -eq '1' -and $stable.presentedName -eq 'IMG_2.png') 'T01 稳定后仍停留在目标图片'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T02
Run-UiScenario 'T02 损坏 JPEG 报错、可继续翻图；透明 PNG 正常打开' {
    $local = New-LocalData 't02'; $auto = New-AutoDir 't02'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--open', (Join-Path $script:TestDir 'IMG_11.jpg'), '--quick', '--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $err = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.errorContext -eq '1' -and $s.hasFrame -eq '0' -and $s.loadingTarget -eq '0' -and $s.presentedName -eq 'IMG_11.jpg' } -TimeoutMs 6000 -Label 'T02 截断 JPEG 错误态'
        Check ($err.selectedIndex -eq '3' -and $err.errorContext -eq '1' -and $err.hasFrame -eq '0') 'T02 截断 IMG_11.jpg 显示文件错误且不保留旧图'
        Check ($err.title -eq '拾景 — IMG_11.jpg') 'T02 错误态标题指向损坏文件'
        Check ($err.prevEnabled -eq '1' -and $err.nextEnabled -eq '0') 'T02 末项错误时上一张可用、下一张禁用'
        Capture-Ui 'ui-test-t02-error.png'
        $null = Send-AutoCommand -Command 'key 37'
        $ok = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' -and $s.errorContext -eq '0' -and $s.loadingTarget -eq '0' } -TimeoutMs 6000 -Label 'T02 从错误恢复'
        Check ($ok.presentedName -eq 'IMG_10.jpg' -and $ok.hasFrame -eq '1') 'T02 从损坏文件向左仍可继续翻页并显示 IMG_10.jpg'
    } finally { Close-ShijingApp $proc }
    $auto2 = New-AutoDir 't02b'
    $proc2 = Start-ShijingApp -Exe $App -Arguments @('--open', (Join-Path $fixtures 'alpha.png'), '--quick', '--no-storage') -LocalAppData $local -AutomationDir $auto2
    try {
        $a = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq 'alpha.png' -and $s.loadingTarget -eq '0' } -TimeoutMs 6000 -Label 'T02 透明 PNG 打开'
        Check ([int]$a.sourceW -gt 0 -and [int]$a.sourceH -gt 0 -and $a.frameLimitedPreview -eq '0') 'T02 带透明通道的 PNG 解码并呈现'
        Capture-Canvas 'ui-test-t02-alpha-canvas.png'
    } finally { Close-ShijingApp $proc2 }
}

# ================================================================ T03
Run-UiScenario 'T03 自然排序、首尾截停与扫描期按键缓存' {
    $local = New-LocalData 't03'; $auto = New-AutoDir 't03'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--open', (Join-Path $script:TestDir 'IMG_1.jpg'), '--quick', '--no-storage', '--enum-delay', '3000') -LocalAppData $local -AutomationDir $auto
    try {
        $scan = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.entriesComplete -eq '0' -and $s.selectedName -eq 'IMG_1.jpg' } -TimeoutMs 2500 -Label 'T03 扫描期'
        $null = Send-AutoCommand -Command 'key 37'
        $null = Send-AutoCommand -Command 'key 39'
        $queued = Get-AutomationState
        Check ($queued.entriesComplete -eq '0' -and $queued.entries -eq '1') 'T03 扫描期间按键只缓存、不按临时序号翻页'
        $after = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.selectedIndex -eq '1' -and $s.presentedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' } -TimeoutMs 7000 -Label 'T03 放行后停在第二项'
        Check ($after.selectedIndex -eq '1' -and $after.presentedName -eq 'IMG_2.png') 'T03 首项依次按左、右，放行后停在第 2 项且只呈现最终目标'
        $null = Send-AutoCommand -Command 'key 37'; $null = Send-AutoCommand -Command 'key 37'
        Start-Sleep -Milliseconds 200; $first = Get-AutomationState
        Check ($first.selectedIndex -eq '0' -and $first.presentedName -eq 'IMG_1.jpg') 'T03 第一张继续向左停住，不回绕'
        $null = Send-AutoCommand -Command 'key 39'
        $r1 = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' } -TimeoutMs 5000 -Label 'T03 向右到 IMG_2'
        Check ($r1.presentedName -eq 'IMG_2.png' -and $r1.selectedIndex -eq '1') 'T03 向右依次到 IMG_2.png（第 2 项）'
        $null = Send-AutoCommand -Command 'key 39'
        $r2 = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '2' -and $s.presentedName -eq 'IMG_10.jpg' } -TimeoutMs 5000 -Label 'T03 向右到 IMG_10'
        Check ($r2.presentedName -eq 'IMG_10.jpg' -and $r2.selectedIndex -eq '2') 'T03 自然排序使 IMG_10.jpg 紧随 IMG_2.png'
        $null = Send-AutoCommand -Command 'key 39'
        $e = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '3' -and $s.selectedName -eq 'IMG_11.jpg' -and $s.errorContext -eq '1' } -TimeoutMs 5000 -Label 'T03 到损坏项'
        $null = Send-AutoCommand -Command 'key 39'; Start-Sleep -Milliseconds 150; $e2 = Get-AutomationState
        Check ($e2.selectedIndex -eq '3') 'T03 末项继续向右停住，不回绕'
        $null = Send-AutoCommand -Command 'key 37'
        $back = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' } -TimeoutMs 5000 -Label 'T03 左回 IMG_10'
        Check ($back.selectedIndex -eq '2') 'T03 从末尾左回 IMG_10.jpg'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T04
Run-UiScenario 'T04 快速切换/损坏项抢占后只呈现最终目标' {
    $local = New-LocalData 't04'; $auto = New-AutoDir 't04'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--open', (Join-Path $script:TestDir 'IMG_1.jpg'), '--quick', '--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.hasFrame -eq '1' } -TimeoutMs 6000 -Label 'T04 ready'
        foreach ($idx in 1, 2, 3, 2, 1, 2) { $null = Send-AutoCommand -Command "select $idx" }
        $final = Wait-AutomationState -Condition { param($s) $s.loadingTarget -eq '0' -and $s.selectedIndex -eq '2' -and $s.presentedIndex -eq '2' -and $s.presentedName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' -and $s.errorContext -eq '0' } -TimeoutMs 6000 -Label 'T04 最终目标 IMG_10'
        Check ($final.presentedName -eq 'IMG_10.jpg' -and $final.selectedIndex -eq '2') 'T04 连按 1→2→3→2→1→2 后只显示最终目标 IMG_10.jpg'
        Start-Sleep -Milliseconds 350; $stable = Get-AutomationState
        Check ($stable.presentedName -eq 'IMG_10.jpg' -and $stable.presentedIndex -eq '2' -and $stable.errorContext -eq '0') 'T04 迟到结果不会覆盖最终画面或弹出旧错误'
        foreach ($idx in 3, 2, 0) { $null = Send-AutoCommand -Command "select $idx" }
        $a = Wait-AutomationState -Condition { param($s) $s.loadingTarget -eq '0' -and $s.selectedIndex -eq '0' -and $s.presentedIndex -eq '0' -and $s.presentedName -eq 'IMG_1.jpg' -and $s.hasFrame -eq '1' -and $s.errorContext -eq '0' } -TimeoutMs 6000 -Label 'T04 A→B→A'
        Check ($a.presentedName -eq 'IMG_1.jpg' -and $a.hasFrame -eq '1') 'T04 A→损坏项→A 后正确回到 A（IMG_1.jpg），不被错误抢占'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T05
Run-UiScenario 'T05 适应、100%、指针锚定缩放与边界夹紧' {
    $local = New-LocalData 't05'; $auto = New-AutoDir 't05'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--browser', '--open', (Join-Path $script:TestDir 'IMG_2.png'), '--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $fit = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.fitMode -eq '1' } -TimeoutMs 6000 -Label 'T05 fit ready'
        $sw = [double]$fit.sourceW; $sh = [double]$fit.sourceH; $vw = [double]$fit.viewportW; $vh = [double]$fit.viewportH
        $fitExpected = [Math]::Min($vw / $sw, $vh / $sh)
        Check ([Math]::Abs([double]$fit.scale - $fitExpected) -lt 1e-6) 'T05 适应倍率 fit=min(Vw/W,Vh/H)' "scale=$($fit.scale) expected=$fitExpected"
        $ex = ($vw - $sw * $fitExpected) / 2; $ey = ($vh - $sh * $fitExpected) / 2
        Check ([Math]::Abs([double]$fit.offsetX - $ex) -lt 0.05 -and [Math]::Abs([double]$fit.offsetY - $ey) -lt 0.05) 'T05 适应模式图像居中'
        $null = Send-AutoCommand -Command 'key 49'
        $actual = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' -and [Math]::Abs([double]$s.scale - 1.0) -lt 0.0001 } -TimeoutMs 5000 -Label 'T05 100%'
        function Zoom-Axis([double]$offset, [double]$pointer, [double]$oldScale, [double]$newScale, [double]$pixels, [double]$viewport) {
            $len = $pixels * $newScale
            if ($len -le $viewport + 1e-9) { return ($viewport - $len) / 2 }
            $t = $pointer - ($pointer - $offset) * $newScale / $oldScale
            return [Math]::Min(0.0, [Math]::Max($viewport - $len, $t))
        }
        $px = $vw / 2; $py = $vh / 2
        $wantX = Zoom-Axis ([double]$fit.offsetX) $px ([double]$fit.scale) 1.0 $sw $vw
        $wantY = Zoom-Axis ([double]$fit.offsetY) $py ([double]$fit.scale) 1.0 $sh $vh
        Check ([Math]::Abs([double]$actual.offsetX - $wantX) -le 1.0 -and [Math]::Abs([double]$actual.offsetY - $wantY) -le 1.0) 'T05 按 1 切到 100% 并保持中心图像点（居中夹紧后取整误差 ≤1 物理像素，静止时原点为整数）' "got=$($actual.offsetX),$($actual.offsetY) ideal=$([Math]::Round($wantX,3)),$([Math]::Round($wantY,3))"
        Check ([Math]::Abs([double]$actual.offsetX - [Math]::Round([double]$actual.offsetX)) -lt 1e-9 -and [Math]::Abs([double]$actual.offsetY - [Math]::Round([double]$actual.offsetY)) -lt 1e-9) 'T05 100% 原点为整数物理像素'
        Capture-Ui 'ui-test-t05-100-ui.png'; Capture-Canvas 'ui-test-t05-100-canvas.png'
        $null = Send-AutoCommand -Command 'key 48'
        $backFit = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' } -TimeoutMs 4000 -Label 'T05 reset fit'
        Check ([Math]::Abs([double]$backFit.scale - [double]$backFit.fitFactor) -lt 1e-6) 'T05 按 0 恢复适应并居中'
        $null = Send-AutoCommand -Command 'zoom 200'
        $z2 = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.scale - 2.0) -lt 0.0001 -and $s.fitMode -eq '0' } -TimeoutMs 4000 -Label 'T05 200%'
        Check ([Math]::Abs([double]$z2.scale - 2.0) -lt 0.0001) 'T05 数字缩放/按钮可到 200%'
        $det = Wait-AutomationState -Condition { param($s) $s.quality -eq '2' } -TimeoutMs 4000 -Label 'T05 清晰细节到达'
        Check ($det.quality -eq '2' -and $det.frameW -eq $det.sourceW -and $det.frameH -eq $det.sourceH) 'T05 超过适屏所需清晰度后补取原始像素（细节帧）'
        $beforeWheel = Get-AutomationState
        $null = Send-AutoCommand -Command 'wheel 120 300 200'
        Start-Sleep -Milliseconds 250; $afterWheel = Get-AutomationState
        $ppx = 300.0 * [double]$beforeWheel.compScaleX; $ppy = 200.0 * [double]$beforeWheel.compScaleY
        $s0 = [double]$beforeWheel.scale; $s1 = [double]$afterWheel.scale
        $ix0 = ($ppx - [double]$beforeWheel.offsetX) / $s0; $iy0 = ($ppy - [double]$beforeWheel.offsetY) / $s0
        $ix1 = ($ppx - [double]$afterWheel.offsetX) / $s1; $iy1 = ($ppy - [double]$afterWheel.offsetY) / $s1
        $ratio = $s1 / $s0
        Check ([Math]::Abs($ratio - 1.15) -lt 0.0005) 'T05 滚轮一格倍率按 1.15 连续缩放' "ratio=$ratio"
        Check ([Math]::Abs($ix1 - $ix0) -le 1.0 -and [Math]::Abs($iy1 - $iy0) -le 1.0) 'T05 滚轮缩放前后指针下图像点误差不超过 1 物理像素' "err=$([Math]::Round($ix1-$ix0,4)),$([Math]::Round($iy1-$iy0,4))"
        $null = Send-AutoCommand -Command 'key 27'
        $esc = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' -and [Math]::Abs([double]$s.scale - [double]$s.fitFactor) -lt 1e-6 } -TimeoutMs 4000 -Label 'T05 Esc 回适应'
        Check ($esc.fitMode -eq '1') 'T05 正常浏览按 Esc 从自由缩放回到适应（不关窗）'
        $null = Send-AutoCommand -Command 'key 187'; $plus = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' } -TimeoutMs 3000 -Label 'T05 plus'
        Check ([Math]::Abs([double]$plus.scale / [double]$plus.fitFactor - 1.3) -lt 0.001) 'T05 + 放大 1.3 倍'
        $null = Send-AutoCommand -Command 'key 189'; $minus = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' } -TimeoutMs 3000 -Label 'T05 minus'
        Check ([Math]::Abs([double]$minus.scale / [double]$minus.fitFactor - 1.0) -lt 0.005) 'T05 - 缩小到 1/1.3 倍'
        $null = Send-AutoCommand -Command 'key 48'; $null = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' } -TimeoutMs 3000 -Label 'T05 final fit'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T06
Run-UiScenario 'T06 100% 像素对齐、窗口缩放与最小尺寸响应' {
    $local = New-LocalData 't06'; $auto = New-AutoDir 't06'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--browser', '--open', (Join-Path $fixtures 'stripes_1px.png'), '--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.fitMode -eq '1' } -TimeoutMs 6000 -Label 'T06 ready'
        $null = Send-AutoCommand -Command 'key 49'
        $hundred = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' -and [Math]::Abs([double]$s.scale - 1.0) -lt 0.0001 } -TimeoutMs 4000 -Label 'T06 100%'
        Check ($hundred.frameW -eq $hundred.sourceW -and $hundred.frameH -eq $hundred.sourceH) 'T06 100% 使用原始像素帧且比例为 1'
        Check ([Math]::Abs([double]$hundred.offsetX - [Math]::Round([double]$hundred.offsetX)) -lt 1e-9 -and [Math]::Abs([double]$hundred.offsetY - [Math]::Round([double]$hundred.offsetY)) -lt 1e-9) 'T06 100% 稳定后绘制原点对齐整数物理像素'
        Capture-Canvas 'ui-test-t06-stripes-100.png'
        $null = Send-AutoCommand -Command 'resize 900 680'
        $r1 = Wait-AutomationState -Condition { param($s) [double]$s.rootWidthDip -gt 850 -and [double]$s.rootWidthDip -lt 930 } -TimeoutMs 4000 -Label 'T06 resize 900'
        Check ($r1.hasFrame -eq '1' -and [Math]::Abs([double]$r1.scale - 1.0) -lt 0.0001) 'T06 自由缩放（100%）时窗口尺寸变化保持缩放且不崩溃'
        $null = Send-AutoCommand -Command 'resize 620 700'
        $r2 = Wait-AutomationState -Condition { param($s) [double]$s.rootWidthDip -lt 660 -and $s.sidebarOverlay -eq '1' } -TimeoutMs 4000 -Label 'T06 narrow'
        Check ($r2.hasFrame -eq '1' -and [Math]::Abs([double]$r2.scale - 1.0) -lt 0.0001) 'T06 窄窗（≤660 DIP）切换抽屉侧栏且画布仍有效'
        $null = Send-AutoCommand -Command 'toggle_sidebar'; Start-Sleep -Milliseconds 300; $drawer = Get-AutomationState
        Check ($drawer.sidebarOverlay -eq '1' -and $drawer.sidebarOpen -eq '1') 'T06 窄窗可打开覆盖抽屉侧栏'
        Capture-Ui 'ui-test-t06-narrow-drawer.png'
        $null = Send-AutoCommand -Command 'toggle_sidebar'
        $null = Send-AutoCommand -Command 'resize 1180 760'
        $r3 = Wait-AutomationState -Condition { param($s) [double]$s.rootWidthDip -gt 1140 } -TimeoutMs 4000 -Label 'T06 wide again'
        Check ($r3.sidebarOverlay -eq '0' -and $r3.hasFrame -eq '1') 'T06 恢复宽窗后画布重建成功'
        $null = Send-AutoCommand -Command 'key 48'
        $fit = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' -and [Math]::Abs([double]$s.scale - [double]$s.fitFactor) -lt 1e-6 } -TimeoutMs 4000 -Label 'T06 fit after resize'
        $null = Send-AutoCommand -Command 'resize 900 680'
        $fit2 = Wait-AutomationState -Condition { param($s) [double]$s.rootWidthDip -lt 930 -and [double]$s.rootWidthDip -gt 850 -and [Math]::Abs([double]$s.scale - [double]$s.fitFactor) -lt 1e-6 } -TimeoutMs 4000 -Label 'T06 fit recalculated'
        Check ([Math]::Abs([double]$fit2.scale - [double]$fit2.fitFactor) -lt 1e-6 -and $fit2.fitMode -eq '1') 'T06 适应模式随可用画布重算倍率'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T07 / 持久化
Run-UiScenario 'T07–T08 收藏、浏览进度与重启恢复' {
    $local = New-LocalData 't07'; $auto = New-AutoDir 't07'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $script:TestDir) -LocalAppData $local -AutomationDir $auto
    try {
        $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 6000 -Label 'T07 ready'
        Check ($ready.grid -eq '1' -and $ready.recentCount -eq '1') 'T07 首次打开文件夹默认网格，并写入最近访问'
        $null = Send-AutoCommand -Command 'key 71'
        $single = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 3000 -Label 'T07 G 到单图'
        $null = Send-AutoCommand -Command 'key 39'
        $img2 = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' } -TimeoutMs 5000 -Label 'T07 翻到 IMG_2'
        $null = Send-AutoCommand -Command 'key 68 ctrl'; Start-Sleep -Milliseconds 250; $fav = Get-AutomationState
        Check ($fav.favoriteCount -eq '1' -and $fav.favoriteCurrent -eq '1') 'T07 Ctrl+D 收藏当前文件夹'
        Capture-Ui 'ui-test-t07-favorite-ui.png'; Capture-Canvas 'ui-test-t07-favorite-canvas.png'
        $null = Send-AutoCommand -Command 'key 68 ctrl'; Start-Sleep -Milliseconds 250; $unfav = Get-AutomationState
        Check ($unfav.favoriteCount -eq '0' -and $unfav.recentCount -eq '1') 'T07 取消收藏后目录回到最近访问（目录与进度保留）'
        $null = Send-AutoCommand -Command 'key 68 ctrl'; Start-Sleep -Milliseconds 250; $refav = Get-AutomationState
        Check ($refav.favoriteCount -eq '1' -and $refav.favoriteCurrent -eq '1') 'T07 再次收藏只产生一条记录'
        $null = Send-AutoCommand -Command 'key 71'; $g = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' } -TimeoutMs 3000 -Label 'T07 G 回网格'
        Start-Sleep -Milliseconds 500
    } finally { Close-ShijingApp $proc }
    $db = Join-Path $local 'Shijing\library.db'
    Check (Test-Path -LiteralPath $db) 'T07 数据库 library.db 创建在每用户本地数据目录'
    $auto2 = New-AutoDir 't07-restart'
    $proc2 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $local -AutomationDir $auto2
    try {
        $restored = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.selectedName -eq 'IMG_2.png' } -TimeoutMs 6000 -Label 'T07 重启恢复'
        Check ($restored.currentDir -eq $script:TestDir) 'T07 重启后恢复上次目录'
        Check ($restored.grid -eq '1' -and $restored.selectedIndex -eq '1' -and $restored.presentedName -eq 'IMG_2.png') 'T07 重启后恢复网格模式与当前图片 IMG_2'
        Check ($restored.favoriteCount -eq '1' -and $restored.favoriteCurrent -eq '1') 'T07 重启后收藏保持'
        Capture-Ui 'ui-test-t07-restored-grid.png'
    } finally { Close-ShijingApp $proc2 }
}

# ================================================================ 主题与设置
Run-UiScenario '设置、深色主题与重启保持' {
    $local = New-LocalData 'settings'; $auto = New-AutoDir 'settings'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $script:TestDir) -LocalAppData $local -AutomationDir $auto
    try {
        $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 6000 -Label 'settings ready'
        Check ($ready.themeSetting -eq 'system' -and $ready.theme -eq 'light') '设置 默认跟随系统（当前系统为浅色）'
        $null = Send-AutoCommand -Command 'settings_open'; Start-Sleep -Milliseconds 250; $d1 = Get-AutomationState
        Check ($d1.dialogOpen -eq '1') '设置 对话框可打开'
        Capture-Ui 'ui-test-settings-light.png'
        $null = Send-AutoCommand -Command 'set_theme dark'; Start-Sleep -Milliseconds 350; $d2 = Get-AutomationState
        Check ($d2.themeSetting -eq 'dark' -and $d2.theme -eq 'dark' -and $d2.dialogOpen -eq '1') '设置 切换深色主题即时生效且对话框保持'
        $null = Send-AutoCommand -Command 'dialog_close'; Start-Sleep -Milliseconds 200; $d3 = Get-AutomationState
        Check ($d3.dialogOpen -eq '0' -and $d3.theme -eq 'dark') '设置 关闭对话框后主题保持'
        $null = Send-AutoCommand -Command 'set_background white'; Start-Sleep -Milliseconds 200; $d4 = Get-AutomationState
        Check ($d4.background -eq 'white') '设置 背景可切换为白色'
        $null = Send-AutoCommand -Command 'set_background checkerboard'; $null = Send-AutoCommand -Command 'set_theme system'
    } finally { Close-ShijingApp $proc }
    $auto2 = New-AutoDir 'settings-restart'
    $proc2 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $local -AutomationDir $auto2
    try {
        $r = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.storeReady -eq '1' } -TimeoutMs 6000 -Label 'settings restart'
        Check ($r.themeSetting -eq 'system' -and $r.background -eq 'checkerboard') '设置 主题与背景重启后保持'
    } finally { Close-ShijingApp $proc2 }
}

# ================================================================ 文件只读校验
Run-UiScenario '原文件只读校验' {
    foreach ($n in $copyNames) {
        $p = Join-Path $script:TestDir $n
        $h = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash
        $t = (Get-Item -LiteralPath $p).LastWriteTimeUtc.Ticks
        Check ($h -eq $hashBefore[$n]) "原文件内容未改变：$n"
        Check ($t -eq $mtimeBefore[$n]) "原文件最后写入时间未改变：$n"
    }
}

$env:LOCALAPPDATA = $script:OrigLocalAppData
Write-Host "`n================ UI 验收汇总 ================" -ForegroundColor Cyan
Write-Host ("场景：$script:ScenarioCount 个；检查：$($script:Pass + $script:Fail) 项；通过：$script:Pass；失败：$script:Fail")
if ($script:Fail -gt 0) {
    Write-Host '失败项：' -ForegroundColor Red
    foreach ($f in $script:Failed) { Write-Host " - $f" -ForegroundColor Red }
    exit 1
}
Write-Host '全部 UI 验收检查通过。' -ForegroundColor Green
exit 0
