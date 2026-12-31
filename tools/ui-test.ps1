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

# alpha.png 的像素尺寸（用于验证同路径覆盖写后重新解码出的新尺寸）。
$alphaBytes = [System.IO.File]::ReadAllBytes((Join-Path $fixtures 'alpha.png'))
$script:AlphaW = ([int]$alphaBytes[16] -shl 24) -bor ([int]$alphaBytes[17] -shl 16) -bor ([int]$alphaBytes[18] -shl 8) -bor [int]$alphaBytes[19]
$script:AlphaH = ([int]$alphaBytes[20] -shl 24) -bor ([int]$alphaBytes[21] -shl 16) -bor ([int]$alphaBytes[22] -shl 8) -bor [int]$alphaBytes[23]

# ================================================================ T01
Run-UiScenario 'T01 显式打开先出帧，目录枚举不抢焦点' {
    $local = New-LocalData 't01'; $auto = New-AutoDir 't01'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--open', (Join-Path $script:TestDir 'IMG_2.png'), '--quick', '--no-storage', '--enum-delay', '4500') -LocalAppData $local -AutomationDir $auto
    try {
        $early = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.entriesComplete -eq '0' -and $s.presentedName -eq 'IMG_2.png' } -TimeoutMs 3500 -Label 'T01 首帧早于枚举完成'
        Check ($early.presentedName -eq 'IMG_2.png') 'T01 放行前已显示目标 IMG_2.png'
        Check ($early.sidebarHint -match '本次浏览不保存记录' -and $early.sidebarHint -notmatch '暂不可用') 'T01 --no-storage 侧栏提示为“本次浏览不保存记录”而非“不可用”'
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
        # 启动初期窗口/底栏布局可能还在稳定；等画布几何稳定后再取基准，避免拿旧视口算理想偏移。
        Start-Sleep -Milliseconds 350
        $fit = Get-AutomationState
        $sw = [double]$fit.sourceW; $sh = [double]$fit.sourceH; $vw = [double]$fit.viewportW; $vh = [double]$fit.viewportH
        $fitExpected = [Math]::Min($vw / $sw, $vh / $sh)
        Check ([Math]::Abs([double]$fit.scale - $fitExpected) -lt 1e-6) 'T05 适应倍率 fit=min(Vw/W,Vh/H)' "scale=$($fit.scale) expected=$fitExpected"
        $ex = ($vw - $sw * $fitExpected) / 2; $ey = ($vh - $sh * $fitExpected) / 2
        Check ([Math]::Abs([double]$fit.offsetX - $ex) -lt 0.05 -and [Math]::Abs([double]$fit.offsetY - $ey) -lt 0.05) 'T05 适应模式图像居中'
        $null = Send-AutoCommand -Command 'key 49'
        $actual = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' -and [Math]::Abs([double]$s.scale - 1.0) -lt 0.0001 -and [Math]::Abs([double]$s.viewportW - $vw) -lt 0.5 -and [Math]::Abs([double]$s.viewportH - $vh) -lt 0.5 } -TimeoutMs 5000 -Label 'T05 100%'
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
        $det = Wait-AutomationState -Condition { param($s) ($s.quality -eq '2' -or ($s.frameW -eq $s.sourceW -and $s.frameH -eq $s.sourceH)) -and [Math]::Abs([double]$s.scale - 2.0) -lt 0.0001 } -TimeoutMs 4000 -Label 'T05 清晰细节到达'
        Check ($det.frameW -eq $det.sourceW -and $det.frameH -eq $det.sourceH) 'T05 超过适屏所需清晰度后持有原始像素（细节帧或适屏帧已是源尺寸）' "quality=$($det.quality) frame=$($det.frameW)x$($det.frameH) source=$($det.sourceW)x$($det.sourceH)"
        # 先放大到 300% 使照片横向/纵向都超出视口；这样滚轮指针锚点检验不会被“小图居中/边界夹紧”干扰。
        $null = Send-AutoCommand -Command 'zoom 300'
        $null = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.scale - 3.0) -lt 0.01 -and $s.fitMode -eq '0' } -TimeoutMs 4000 -Label 'T05 300%'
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

# ================================================================ T07A / 重新关联与离线恢复
Run-UiScenario 'T07A 收藏离线与重新关联（保留 ID/进度、冲突拒绝、离线恢复）' {
    $local = New-LocalData 't07a'; $auto = New-AutoDir 't07a'
    $base = Join-Path $uiRoot 'relink'
    Remove-Item -LiteralPath $base -Recurse -Force -ErrorAction SilentlyContinue
    $src = Join-Path $base '相册 原'; $dst = Join-Path $base '相册 新'; $other = Join-Path $base '另一个 收藏'
    New-Item -ItemType Directory -Force -Path $src, $other | Out-Null
    foreach ($n in $copyNames) { Copy-Item -LiteralPath (Join-Path $fixtures $n) (Join-Path $src $n) }
    Copy-Item -LiteralPath (Join-Path $fixtures 'IMG_1.jpg') (Join-Path $other 'only.jpg')
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $src) -LocalAppData $local -AutomationDir $auto
    try {
        $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label 'T07A ready'
        Check ($ready.grid -eq '1' -and $ready.favoriteCount -eq '0') 'T07A 首次打开目录默认网格且无收藏'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 3000 -Label 'T07A single'
        $null = Send-AutoCommand -Command 'select 1'
        $null = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 6000 -Label 'T07A IMG_2'
        $null = Send-AutoCommand -Command 'key 68 ctrl'
        $fav = Wait-AutomationState -Condition { param($s) $s.favoriteCount -eq '1' -and $s.favoriteCurrent -eq '1' } -TimeoutMs 4000 -Label 'T07A favorite'
        $folderId = $fav.currentFolderId
        Check ($folderId -match '^\d+$' -and [int]$folderId -gt 0) 'T07A 收藏含图片的目录并记录 folder id'
        Check ($fav.favoriteNames -eq '相册 原' -and $fav.favoriteOfflineCount -eq '0') 'T07A 侧栏收藏名称与在线状态'
        Start-Sleep -Milliseconds 400
    } finally { Close-ShijingApp $proc }
    Rename-Item -LiteralPath $src -NewName '相册 新'
    Check ((-not (Test-Path -LiteralPath $src)) -and (Test-Path -LiteralPath $dst)) 'T07A 目录改名后原路径离线'
    $auto2 = New-AutoDir 't07a-restart'
    $proc2 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $local -AutomationDir $auto2
    try {
        $off = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' -and $s.favoriteCount -eq '1' } -TimeoutMs 8000 -Label 'T07A offline restart'
        Check ($off.currentDir -eq $src -and $off.emptyKind -eq '3' -and $off.favoriteOfflineCount -eq '1') 'T07A 重启后收藏显示离线，上次目录保留为离线空态'
        Capture-Ui 'ui-test-t07a-offline.png'
        $r = Send-AutoCommand -Command 'relink_favorite 0 nothing-here'
        Check (-not $r.Ok) 'T07A 重新关联到不可访问路径被拒'
        Start-Sleep -Milliseconds 150; $stillOff = Get-AutomationState
        Check ($stillOff.favoriteOfflineCount -eq '1' -and $stillOff.favoriteNames -eq '相册 原' -and $stillOff.currentDir -eq $src) 'T07A 失败的重新关联不改变收藏与当前目录'
        $r2 = Send-AutoCommand -Command "relink_favorite 0 $dst"
        Check ($r2.Ok) 'T07A 重新关联到新路径成功'
        $re = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.currentDir -eq $dst -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T07A relinked'
        Check ($re.currentFolderId -eq $folderId) 'T07A 重新关联保留 folder id'
        Check ($re.favoriteCount -eq '1' -and $re.favoriteOfflineCount -eq '0' -and $re.favoriteNames -eq '相册 新') 'T07A 重新关联后收藏数与在线状态更新且不新增收藏'
        Check ($re.grid -eq '0' -and $re.selectedIndex -eq '1' -and $re.presentedName -eq 'IMG_2.png') 'T07A 重新关联后恢复原模式/相对文件/进度（IMG_2，2/4）'
        Capture-Ui 'ui-test-t07a-relinked.png'
        $null = Send-AutoCommand -Command "open_folder $other"
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '1' -and $s.currentDir -eq $other } -TimeoutMs 6000 -Label 'T07A other dir'
        $null = Send-AutoCommand -Command 'key 68 ctrl'
        $two = Wait-AutomationState -Condition { param($s) $s.favoriteCount -eq '2' -and $s.favoriteCurrent -eq '1' } -TimeoutMs 4000 -Label 'T07A second favorite'
        $orderBefore = $two.favoriteOrder; $idBefore = $two.currentFolderId
        $conf = Send-AutoCommand -Command "relink_favorite 0 $other"
        Check (-not $conf.Ok) 'T07A 重新关联到其它收藏目录（冲突）被拒绝'
        Start-Sleep -Milliseconds 200; $afterConf = Get-AutomationState
        Check ($afterConf.favoriteCount -eq '2' -and $afterConf.favoriteOrder -eq $orderBefore -and $afterConf.currentDir -eq $other -and $afterConf.currentFolderId -eq $idBefore) 'T07A 冲突被拒后收藏顺序/当前目录/ID 原样保留'
        Check ($afterConf.favoriteOfflineCount -eq '0') 'T07A 冲突被拒后收藏在线状态不变（不静默合并）'
        Rename-Item -LiteralPath $dst -NewName '相册 临时'
        $null = Send-AutoCommand -Command 'refresh'
        $offAgain = Wait-AutomationState -Condition { param($s) $s.favoriteOfflineCount -eq '1' } -TimeoutMs 5000 -Label 'T07A offline again'
        Check ($offAgain.favoriteOfflineCount -eq '1') 'T07A 目录再次离线后刷新侧栏显示离线'
        Rename-Item -LiteralPath (Join-Path $base '相册 临时') -NewName '相册 新'
        $null = Send-AutoCommand -Command 'refresh'
        $onAgain = Wait-AutomationState -Condition { param($s) $s.favoriteOfflineCount -eq '0' } -TimeoutMs 5000 -Label 'T07A online again'
        Check ($onAgain.favoriteOfflineCount -eq '0') 'T07A 目录恢复后刷新侧栏恢复在线'
        $null = Send-AutoCommand -Command 'favorite_open 0'
        $open = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.currentDir -eq $dst -and $s.presentedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' -and $s.selectedIndex -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T07A open recovered from sidebar'
        Check ($open.grid -eq '0' -and $open.selectedIndex -eq '1' -and $open.presentedName -eq 'IMG_2.png') 'T07A 目录恢复后从侧栏点击可正常打开并恢复进度'
    } finally { Close-ShijingApp $proc2 }
}

# ================================================================ T08A / 收藏拖拽排序
Run-UiScenario 'T08A 收藏拖拽排序（即时更新并重启保持）' {
    $local = New-LocalData 't08a'; $auto = New-AutoDir 't08a'
    $base = Join-Path $uiRoot 'favorder'
    Remove-Item -LiteralPath $base -Recurse -Force -ErrorAction SilentlyContinue
    foreach ($n in @('favA','favB','favC')) {
        $d = Join-Path $base $n; New-Item -ItemType Directory -Force -Path $d | Out-Null
        Copy-Item -LiteralPath (Join-Path $fixtures 'IMG_1.jpg') (Join-Path $d 'IMG_1.jpg')
        Copy-Item -LiteralPath (Join-Path $fixtures 'IMG_2.png') (Join-Path $d 'IMG_2.png')
    }
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', (Join-Path $base 'favA')) -LocalAppData $local -AutomationDir $auto
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '2' -and $s.storeReady -eq '1' } -TimeoutMs 8000 -Label 'T08A ready'
        $null = Send-AutoCommand -Command 'key 68 ctrl'; $null = Wait-AutomationState -Condition { param($s) $s.favoriteCount -eq '1' } -TimeoutMs 4000 -Label 'T08A fav A'
        $null = Send-AutoCommand -Command "open_folder $(Join-Path $base 'favB')"; $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.currentDir -eq (Join-Path $base 'favB') } -TimeoutMs 6000 -Label 'T08A dir B'
        $null = Send-AutoCommand -Command 'key 68 ctrl'; $null = Wait-AutomationState -Condition { param($s) $s.favoriteCount -eq '2' } -TimeoutMs 4000 -Label 'T08A fav B'
        $null = Send-AutoCommand -Command "open_folder $(Join-Path $base 'favC')"; $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.currentDir -eq (Join-Path $base 'favC') } -TimeoutMs 6000 -Label 'T08A dir C'
        $null = Send-AutoCommand -Command 'key 68 ctrl'
        $s0 = Wait-AutomationState -Condition { param($s) $s.favoriteCount -eq '3' -and $s.favoriteOrder -eq 'favA|favB|favC' } -TimeoutMs 4000 -Label 'T08A fav C'
        Check ($s0.favoriteOrder -eq 'favA|favB|favC') 'T08A 三个收藏初始顺序正确'
        $null = Send-AutoCommand -Command 'favorite_reorder 2 0'
        $s1 = Wait-AutomationState -Condition { param($s) $s.favoriteOrder -eq 'favC|favA|favB' } -TimeoutMs 4000 -Label 'T08A reorder end to front'
        Check ($s1.favoriteOrder -eq 'favC|favA|favB' -and $s1.favoriteNames -eq 'favC|favA|favB') 'T08A 收藏从末尾重排到首位立即生效'
        $null = Send-AutoCommand -Command 'favorite_reorder 0 2'
        $s2 = Wait-AutomationState -Condition { param($s) $s.favoriteOrder -eq 'favA|favB|favC' } -TimeoutMs 4000 -Label 'T08A reorder front to end'
        Check ($s2.favoriteOrder -eq 'favA|favB|favC') 'T08A 收藏从首位移到末尾'
        $null = Send-AutoCommand -Command 'favorite_reorder 1 0'
        $s3 = Wait-AutomationState -Condition { param($s) $s.favoriteOrder -eq 'favB|favA|favC' } -TimeoutMs 4000 -Label 'T08A reorder middle to front'
        Check ($s3.favoriteOrder -eq 'favB|favA|favC' -and $s3.favoriteCount -eq '3') 'T08A 收藏重排后顺序与数量正确'
        Start-Sleep -Milliseconds 300
    } finally { Close-ShijingApp $proc }
    $auto2 = New-AutoDir 't08a-restart'
    $proc2 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $local -AutomationDir $auto2
    try {
        $r = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' -and $s.favoriteCount -eq '3' } -TimeoutMs 8000 -Label 'T08A restart'
        Check ($r.favoriteOrder -eq 'favB|favA|favC' -and $r.favoriteNames -eq 'favB|favA|favC') 'T08A 重排后的收藏顺序重启后保持'
    } finally { Close-ShijingApp $proc2 }
}

# ================================================================ T09A / 监听、溢出与版本变化
Run-UiScenario 'T09A 监听刷新、溢出注入与文件版本变化' {
    $local = New-LocalData 't09a'; $auto = New-AutoDir 't09a'
    $dir = Join-Path $uiRoot 'watch'
    Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    foreach ($n in @('IMG_1.jpg','IMG_2.png','IMG_10.jpg')) { Copy-Item -LiteralPath (Join-Path $fixtures $n) (Join-Path $dir $n) }
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $dir) -LocalAppData $local -AutomationDir $auto
    try {
        $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '3' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label 'T09A ready'
        Check ($ready.watcherRunning -eq '1' -and $ready.grid -eq '1') 'T09A 打开目录后监听运行、默认网格'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 3000 -Label 'T09A single'
        $null = Send-AutoCommand -Command 'select 1'
        $null = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 6000 -Label 'T09A IMG_2'
        $rc0 = [int](Get-AutomationState).refreshCount
        Rename-Item -LiteralPath (Join-Path $dir 'IMG_2.png') -NewName 'IMG_2_renamed.png'
        $ren = Wait-AutomationState -Condition { param($s) $s.entries -eq '3' -and $s.selectedName -eq 'IMG_2_renamed.png' -and $s.presentedName -eq 'IMG_2_renamed.png' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T09A rename current'
        Check ([int]$ren.refreshCount -gt $rc0) 'T09A 真实重命名自动触发刷新'
        Check ($ren.selectedIndex -eq '1' -and $ren.presentedName -eq 'IMG_2_renamed.png') 'T09A 重命名当前文件后按身份/相对路径保持目标'
        $rc1 = [int]$ren.refreshCount
        $null = Send-AutoCommand -Command 'watcher_overflow'
        $ov = Wait-AutomationState -Condition { param($s) [int]$s.refreshCount -gt $rc1 -and $s.selectedName -eq 'IMG_2_renamed.png' -and $s.presentedName -eq 'IMG_2_renamed.png' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T09A overflow rescan'
        Check ($ov.selectedIndex -eq '1' -and $ov.entries -eq '3') 'T09A 监听溢出注入触发全量重扫并保持选择'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' } -TimeoutMs 3000 -Label 'T09A grid'
        $g0 = Get-AutomationState
        Copy-Item -LiteralPath (Join-Path $fixtures 'IMG_10.jpg') -Destination (Join-Path $dir 'IMG_20.jpg')
        $add = Wait-AutomationState -Condition { param($s) $s.entries -eq '4' -and $s.grid -eq '1' -and $s.selectedName -eq 'IMG_2_renamed.png' } -TimeoutMs 8000 -Label 'T09A add file'
        Check ($add.entries -eq '4' -and $add.selectedName -eq $g0.selectedName -and $add.gridFocus -eq $g0.gridFocus) 'T09A 新增文件后自动刷新且网格选择/焦点保持'
        $gBefore = Get-AutomationState; $rcG = [int]$gBefore.refreshCount
        $null = Send-AutoCommand -Command 'watcher_overflow'
        $gAfter = Wait-AutomationState -Condition { param($s) [int]$s.refreshCount -gt $rcG -and $s.grid -eq '1' } -TimeoutMs 8000 -Label 'T09A grid overflow'
        Check ($gAfter.gridFocus -eq $gBefore.gridFocus -and $gAfter.selectedIndex -eq $gBefore.selectedIndex) 'T09A 网格模式溢出重扫保持焦点与选择'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 3000 -Label 'T09A single again'
        Remove-Item -LiteralPath (Join-Path $dir 'IMG_2_renamed.png')
        $del = Wait-AutomationState -Condition { param($s) $s.entries -eq '3' -and $s.presentedName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.errorContext -eq '0' } -TimeoutMs 8000 -Label 'T09A delete current'
        Check ($del.selectedIndex -eq '1' -and $del.selectedName -eq 'IMG_10.jpg' -and $del.presentedName -eq 'IMG_10.jpg') 'T09A 删除当前文件后按规则回退到相邻图片（IMG_10.jpg）'
        $dec0 = [int]$del.decodeCompleted
        Copy-Item -LiteralPath (Join-Path $fixtures 'alpha.png') -Destination (Join-Path $dir 'IMG_10.jpg') -Force
        $ver = Wait-AutomationState -Condition { param($s) $s.selectedName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and [int]$s.sourceW -eq $script:AlphaW -and [int]$s.sourceH -eq $script:AlphaH } -TimeoutMs 8000 -Label 'T09A version change'
        Check ([int]$ver.decodeCompleted -gt $dec0) 'T09A 同路径覆盖写（大小/时间变化）使缓存失效并重新解码'
        Check ([int]$ver.sourceW -eq $script:AlphaW -and [int]$ver.sourceH -eq $script:AlphaH) 'T09A 重新解码后帧尺寸反映新内容' "src=$($ver.sourceW)x$($ver.sourceH)"
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T10A / 网格锚点
Run-UiScenario 'T10A 网格锚点精确保存与恢复（列数变化/排序/底部）' {
    $local = New-LocalData 't10a'; $auto = New-AutoDir 't10a'
    $dir = Join-Path $uiRoot 'grid'
    Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    foreach ($i in 1..80) { Copy-Item -LiteralPath (Join-Path $fixtures 'IMG_1.jpg') (Join-Path $dir ('g_{0:d2}.jpg' -f $i)) }
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $dir) -LocalAppData $local -AutomationDir $auto
    $anchorIdx = 0; $within = 0.0; $savedSel = ''; $savedIdx = ''; $savedTopName = ''
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '80' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.grid -eq '1' } -TimeoutMs 9000 -Label 'T10A ready'
        $null = Send-AutoCommand -Command 'resize 1000 700'
        $null = Wait-AutomationState -Condition { param($s) [double]$s.rootWidthDip -gt 950 -and [double]$s.rootWidthDip -lt 1050 -and $s.grid -eq '1' } -TimeoutMs 5000 -Label 'T10A resize'
        Start-Sleep -Milliseconds 450
        $null = Send-AutoCommand -Command 'grid_scroll_to 1760'
        $mid = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.gridVerticalOffset - 1760) -le 2.0 -and [int]$s.gridVisibleCells -gt 0 } -TimeoutMs 4000 -Label 'T10A middle'
        $anchorIdx = [int]$mid.gridTopIndex; $within = [double]$mid.gridTopOffset; $savedSel = $mid.selectedName; $savedIdx = $mid.selectedIndex; $savedTopName = $mid.gridTopName
        Check ($anchorIdx -ge 4 -and [double]$mid.gridVerticalOffset -ge 1500) 'T10A 可滚动到网格中部（顶部锚点非首行）' "top=$anchorIdx offset=$($mid.gridVerticalOffset)"
        Check ([int]$mid.gridVisibleCells -ge 4 -and [int]$mid.gridVisibleCells -le 150) 'T10A 网格可见单元数量有界（仅可见行附近）' "visible=$($mid.gridVisibleCells) pool=$($mid.gridCellCount) cols=$($mid.gridColumns)"
        Capture-Ui 'ui-test-t10a-grid-middle.png'
        Start-Sleep -Milliseconds 350
    } finally { Close-ShijingApp $proc }
    $auto2 = New-AutoDir 't10a-restart'
    $proc2 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $local -AutomationDir $auto2
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' -and $s.entries -eq '80' -and $s.grid -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 9000 -Label 'T10A restart'
        Start-Sleep -Milliseconds 650
        $r = Get-AutomationState
        $cols = [int]$r.gridColumns
        $expTop = [int]([Math]::Floor($anchorIdx / $cols) * $cols)
        $expName = ('g_{0:d2}.jpg' -f ($expTop + 1))
        Check ($r.gridTopIndex -eq "$expTop") 'T10A 重启后顶部锚点下标按当前列数精确恢复' "got=$($r.gridTopIndex) want=$expTop cols=$cols"
        Check ($r.gridTopName -eq $expName) 'T10A 重启后顶部锚点名称一致' "got=$($r.gridTopName) want=$expName"
        Check ([Math]::Abs([double]$r.gridTopOffset - $within) -le 2.0) 'T10A 重启后锚点行内偏移恢复（±2 DIP）' "got=$($r.gridTopOffset) want=$within"
        Check ([double]$r.gridVerticalOffset -gt 100.0) 'T10A 重启后滚动位置恢复（非顶部）' "offset=$($r.gridVerticalOffset)"
        Check ($r.selectedName -eq $savedSel -and $r.presentedName -eq $savedSel -and $r.selectedIndex -eq $savedIdx) 'T10A 重启后当前图片保持' "got=$($r.selectedName)"
        Capture-Ui 'ui-test-t10a-grid-restored.png'
        $colsBefore = $r.gridColumns
        $restoredTop = [int]$r.gridTopIndex
        $null = Send-AutoCommand -Command 'resize 1500 800'
        $wide = Wait-AutomationState -Condition { param($s) [double]$s.rootWidthDip -gt 1430 -and $s.gridColumns -ne $colsBefore } -TimeoutMs 5000 -Label 'T10A wider columns'
        Start-Sleep -Milliseconds 400; $wide = Get-AutomationState
        $cols2 = [int]$wide.gridColumns
        $expTop2 = [int]([Math]::Floor($restoredTop / $cols2) * $cols2)
        $expName2 = ('g_{0:d2}.jpg' -f ($expTop2 + 1))
        Check ($wide.gridTopIndex -eq "$expTop2" -and $wide.gridTopName -eq $expName2) 'T10A 窗口变宽列数变化后仍按锚点定位同一项所在行' "got=$($wide.gridTopName)@$($wide.gridTopIndex) want=$expName2@$expTop2 cols=$cols2"
        Check ([Math]::Abs([double]$wide.gridTopOffset - $within) -le 2.0) 'T10A 列数变化后锚点行内偏移保持（±2 DIP）' "got=$($wide.gridTopOffset) want=$within"
        Check ($wide.selectedName -eq $savedSel -and $wide.presentedName -eq $savedSel) 'T10A 列数变化后当前图片保持'
        $sortAnchorIdx = [int]$wide.gridTopIndex; $sortWithin = [double]$wide.gridTopOffset
        $null = Send-AutoCommand -Command 'sort name desc'
        Start-Sleep -Milliseconds 450; $sorted = Get-AutomationState
        $cols3 = [int]$sorted.gridColumns
        $newAnchor = 79 - $sortAnchorIdx
        $expTop3 = [int]([Math]::Floor($newAnchor / $cols3) * $cols3)
        $expName3 = ('g_{0:d2}.jpg' -f (80 - $expTop3))
        Check ($sorted.entries -eq '80' -and [int]$sorted.gridTopIndex -ge 0 -and [int]$sorted.gridTopIndex -lt 80 -and [double]$sorted.gridVerticalOffset -le ([double]$sorted.gridMaxOffset + 2.0) -and [int]$sorted.gridColumns -ge 1) 'T10A 排序切换后网格状态有效不崩溃'
        Check ($sorted.gridTopIndex -eq "$expTop3" -and $sorted.gridTopName -eq $expName3) 'T10A 排序切换后锚点优先：按同一相对路径定位新行' "got=$($sorted.gridTopName)@$($sorted.gridTopIndex) want=$expName3@$expTop3"
        Check ([Math]::Abs([double]$sorted.gridTopOffset - $sortWithin) -le 2.0) 'T10A 排序切换后锚点行内偏移保持（±2 DIP）' "got=$($sorted.gridTopOffset) want=$sortWithin"
        Check ($sorted.selectedName -eq $savedSel -and $sorted.presentedName -eq $savedSel) 'T10A 排序切换后当前项按身份/相对路径保持'
        $null = Send-AutoCommand -Command 'grid_scroll_to 999999'
        $bot = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.gridVerticalOffset - [double]$s.gridMaxOffset) -le 2.0 -and $s.grid -eq '1' } -TimeoutMs 4000 -Label 'T10A bottom'
        Start-Sleep -Milliseconds 350; $bot = Get-AutomationState
        $botName = $bot.gridTopName; $botWithin = [double]$bot.gridTopOffset; $botSel = $bot.selectedName; $botIdx = $bot.selectedIndex
        Check ([double]$bot.gridVerticalOffset -ge ([double]$bot.gridMaxOffset - 2.0)) 'T10A 可滚动到网格底部'
        Start-Sleep -Milliseconds 250
    } finally { Close-ShijingApp $proc2 }
    $auto3 = New-AutoDir 't10a-bottom'
    $proc3 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $local -AutomationDir $auto3
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' -and $s.entries -eq '80' -and $s.grid -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 9000 -Label 'T10A bottom restart'
        Start-Sleep -Milliseconds 650
        $b = Get-AutomationState
        $cols4 = [int]$b.gridColumns
        $anchorNew = 80 - [int]($botName -replace '[^0-9]','')
        $expTop4 = [int]([Math]::Floor($anchorNew / $cols4) * $cols4)
        $expName4 = ('g_{0:d2}.jpg' -f (80 - $expTop4))
        Check ($b.gridTopIndex -eq "$expTop4" -and $b.gridTopName -eq $expName4) 'T10A 底部锚点在重启后按当前列数精确定位' "got=$($b.gridTopName)@$($b.gridTopIndex) want=$expName4@$expTop4 anchorNew=$anchorNew"
        Check ([Math]::Abs([double]$b.gridTopOffset - $botWithin) -le 2.0) 'T10A 底部锚点行内负偏移恢复（±2 DIP）' "got=$($b.gridTopOffset) want=$botWithin"
        Check ($b.selectedName -eq $botSel -and $b.selectedIndex -eq $botIdx -and $b.presentedName -eq $botSel) 'T10A 底部恢复后当前图片保持'
    } finally { Close-ShijingApp $proc3 }
}

# ================================================================ T11A / 紧凑布局
Run-UiScenario 'T11A ≤525 DIP 紧凑布局（保留主操作，次要操作进更多菜单）' {
    $local = New-LocalData 't11a'; $auto = New-AutoDir 't11a'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $script:TestDir) -LocalAppData $local -AutomationDir $auto
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.grid -eq '1' } -TimeoutMs 8000 -Label 'T11A ready'
        $null = Send-AutoCommand -Command 'resize 500 700'
        $c = Wait-AutomationState -Condition { param($s) $s.compactLayout -eq '1' -and [double]$s.rootWidthDip -lt 560 } -TimeoutMs 5000 -Label 'T11A compact'
        Check ($c.compactLayout -eq '1') 'T11A 500×700 DIP 进入紧凑布局（compactLayout=1）' "root=$($c.rootWidthDip)"
        Check ($c.sidebarToggleVisible -eq '1' -and $c.modeToggleVisible -eq '1' -and $c.moreBtnVisible -eq '1') 'T11A 保留侧栏切换、模式切换与更多入口'
        Check ($c.favoriteBtnVisible -eq '0' -and $c.bottomSecondaryVisible -eq '0') 'T11A 收藏/信息/全屏等次要按钮隐藏'
        Check ($c.navControlsVisible -eq '1' -and $c.zoomControlsVisible -eq '1') 'T11A 翻图（上一张/下一张）与倍率（-/百分比/+/适应）控件仍可见'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 3000 -Label 'T11A single'
        $null = Send-AutoCommand -Command 'key 39'
        $n = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 6000 -Label 'T11A next'
        Check ($n.presentedName -eq 'IMG_2.png' -and $n.prevEnabled -eq '1' -and $n.nextEnabled -eq '1') 'T11A 紧凑布局下翻图仍可用'
        $null = Send-AutoCommand -Command 'key 187'
        $z = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' -and [double]$s.fitFactor -gt 0 } -TimeoutMs 4000 -Label 'T11A zoom in'
        Check ([Math]::Abs(([double]$z.scale / [double]$z.fitFactor) - 1.3) -lt 0.001) 'T11A 紧凑布局下倍率放大仍可用（+ 1.3 倍）'
        $null = Send-AutoCommand -Command 'key 48'; $null = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '1' } -TimeoutMs 3000 -Label 'T11A fit'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' } -TimeoutMs 3000 -Label 'T11A grid'
        Check ((Get-AutomationState).grid -eq '1') 'T11A 紧凑布局下网格/单图模式切换可用'
        $null = Send-AutoCommand -Command 'more_open'
        $mo = Wait-AutomationState -Condition { param($s) $s.moreMenuOpen -eq '1' } -TimeoutMs 3000 -Label 'T11A more open'
        Check ($mo.moreMenuOpen -eq '1') 'T11A 紧凑布局下可打开“更多”菜单'
        $null = Send-AutoCommand -Command 'key 27'
        $mc = Wait-AutomationState -Condition { param($s) $s.moreMenuOpen -eq '0' } -TimeoutMs 3000 -Label 'T11A more esc'
        Check ($mc.moreMenuOpen -eq '0' -and $mc.dialogOpen -eq '0') 'T11A Esc 关闭“更多”菜单（不误触其他 Esc 行为）'
        $null = Send-AutoCommand -Command 'resize 1180 760'
        $w = Wait-AutomationState -Condition { param($s) $s.compactLayout -eq '0' -and [double]$s.rootWidthDip -gt 1100 } -TimeoutMs 5000 -Label 'T11A wide again'
        Check ($w.favoriteBtnVisible -eq '1' -and $w.bottomSecondaryVisible -eq '1' -and $w.modeToggleVisible -eq '1') 'T11A 恢复宽窗后次要按钮还原'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T11B / Ctrl+滚轮列宽
Run-UiScenario 'T11B Ctrl+滚轮调整列宽（96–280 有界，锚点/焦点保持）' {
    $local = New-LocalData 't11b'; $auto = New-AutoDir 't11b'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $script:TestDir) -LocalAppData $local -AutomationDir $auto
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.grid -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label 'T11B ready'
        $null = Send-AutoCommand -Command 'resize 1000 700'
        $null = Wait-AutomationState -Condition { param($s) [double]$s.rootWidthDip -gt 950 -and [double]$s.rootWidthDip -lt 1050 -and $s.grid -eq '1' } -TimeoutMs 5000 -Label 'T11B resize'
        Start-Sleep -Milliseconds 400
        $g0 = Get-AutomationState
        Check ([double]$g0.gridColumnWidthDip -eq 160) 'T11B 默认列宽目标 160 DIP'
        $null = Send-AutoCommand -Command 'grid_column_wheel 120'
        $g1 = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.gridColumnWidthDip - 172) -lt 0.01 } -TimeoutMs 3000 -Label 'T11B width 172'
        Check ([double]$g1.gridColumnWidthDip -eq 172) 'T11B 滚轮一格列宽 +12 DIP（160→172）'
        Check ($g1.gridTopName -eq $g0.gridTopName -and $g1.gridFocusName -eq $g0.gridFocusName -and $g1.selectedName -eq $g0.selectedName) 'T11B 调列宽后顶部锚点与当前焦点项保持'
        $null = Send-AutoCommand -Command 'grid_column_wheel 1200'
        $g2 = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.gridColumnWidthDip - 280) -lt 0.01 } -TimeoutMs 3000 -Label 'T11B width 280'
        Check ([double]$g2.gridColumnWidthDip -eq 280) 'T11B 列宽上限 280 DIP'
        $null = Send-AutoCommand -Command 'grid_column_wheel -2400'
        $g3 = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.gridColumnWidthDip - 96) -lt 0.01 } -TimeoutMs 3000 -Label 'T11B width 96'
        Check ([double]$g3.gridColumnWidthDip -eq 96) 'T11B 列宽下限 96 DIP'
        Check ([int]$g3.gridColumns -ge 1 -and [int]$g3.gridColumns -ne [int]$g2.gridColumns) 'T11B 列宽变化后列数随之重算' "cols=$($g2.gridColumns)->$($g3.gridColumns)"
        Check ($g3.gridTopName -eq $g0.gridTopName -and $g3.gridFocusName -eq $g0.gridFocusName -and $g3.selectedName -eq $g0.selectedName) 'T11B 列数变化后顶部锚点与当前项保持'
        Check ([int]$g3.gridVisibleCells -ge 1 -and [int]$g3.gridVisibleCells -le 200) 'T11B 列宽缩到最小时可见单元数量仍有界' "visible=$($g3.gridVisibleCells) pool=$($g3.gridCellCount)"
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T11C / 信息面板跟随网格焦点
Run-UiScenario 'T11C 信息面板跟随网格焦点（名称/序号，单图显示呈现项）' {
    $local = New-LocalData 't11c'; $auto = New-AutoDir 't11c'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $script:TestDir) -LocalAppData $local -AutomationDir $auto
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.grid -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label 'T11C ready'
        $null = Send-AutoCommand -Command 'toggle_info'
        $i0 = Wait-AutomationState -Condition { param($s) $s.infoVisible -eq '1' -and $s.infoName -eq 'IMG_1.jpg' -and $s.infoIndex -eq '1 / 4' } -TimeoutMs 4000 -Label 'T11C info top'
        Check ($i0.infoName -eq $i0.gridFocusName -and $i0.infoName -eq 'IMG_1.jpg' -and $i0.infoIndex -eq '1 / 4') 'T11C 网格模式信息面板显示当前焦点项（名称/序号）'
        $null = Send-AutoCommand -Command 'key 39'
        $i1 = Wait-AutomationState -Condition { param($s) $s.gridFocus -eq '1' -and $s.infoName -eq 'IMG_2.png' -and $s.infoIndex -eq '2 / 4' } -TimeoutMs 4000 -Label 'T11C info next'
        Check ($i1.infoName -eq 'IMG_2.png' -and $i1.infoName -eq $i1.gridFocusName -and $i1.infoIndex -eq '2 / 4') 'T11C 网格焦点右移后信息面板跟随（IMG_2，2/4）'
        $null = Send-AutoCommand -Command 'key 40'
        $i2 = Wait-AutomationState -Condition { param($s) $s.infoName -eq 'IMG_11.jpg' -and $s.infoName -eq $s.gridFocusName } -TimeoutMs 4000 -Label 'T11C info down'
        Check ($i2.infoName -eq 'IMG_11.jpg' -and $i2.infoIndex -eq '4 / 4') 'T11C 网格焦点下移后信息面板更新到末项（4/4）'
        $null = Send-AutoCommand -Command 'toggle_grid'
        $s2 = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.infoName -eq $s.presentedName } -TimeoutMs 4000 -Label 'T11C single info'
        Check ($s2.infoName -eq 'IMG_1.jpg' -and $s2.infoName -eq $s2.presentedName) 'T11C 回单图模式信息面板显示呈现项'
        $null = Send-AutoCommand -Command 'toggle_grid'
        $s3 = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' -and $s.infoName -eq $s.gridFocusName } -TimeoutMs 4000 -Label 'T11C grid info again'
        Check ($s3.infoName -eq 'IMG_1.jpg' -and $s3.infoName -eq $s3.gridFocusName) 'T11C 再进网格后信息面板跟随网格焦点'
        $null = Send-AutoCommand -Command 'grid_open 2'
        $s4 = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.selectedIndex -eq '2' -and $s.presentedName -eq 'IMG_10.jpg' -and $s.infoName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 6000 -Label 'T11C grid open'
        Check ($s4.infoName -eq 'IMG_10.jpg' -and $s4.infoIndex -eq '3 / 4') 'T11C 打开网格单元后信息面板跟随当前呈现项（IMG_10，3/4）'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T12 / 高对比度、Tab 顺序与焦点
Run-UiScenario 'T12 高对比度调色板、Tab 顺序与对话框内焦点约束' {
    $local = New-LocalData 't12'; $auto = New-AutoDir 't12'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $script:TestDir) -LocalAppData $local -AutomationDir $auto
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.grid -eq '1' } -TimeoutMs 8000 -Label 'T12 ready'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 3000 -Label 'T12 single'
        $b = Wait-AutomationState -Condition { param($s) $s.effectiveTheme -eq 'light' } -TimeoutMs 4000 -Label 'T12 baseline theme'
        Check ($b.highContrast -eq '0' -and $b.effectiveTheme -eq 'light' -and $b.palettePage -eq 'FFF5F5F7') 'T12 默认浅色主题与浅色调色板' "theme=$($b.effectiveTheme) page=$($b.palettePage)"
        $null = Send-AutoCommand -Command 'set_theme dark'
        $d = Wait-AutomationState -Condition { param($s) $s.effectiveTheme -eq 'dark' } -TimeoutMs 4000 -Label 'T12 dark'
        Check ($d.theme -eq 'dark' -and $d.palettePage -eq 'FF161618' -and $d.palettePrimary -eq 'FFF5F5F7') 'T12 深色主题生效（调色板变化）'
        $null = Send-AutoCommand -Command 'set_high_contrast 1'
        $hc = Wait-AutomationState -Condition { param($s) $s.highContrast -eq '1' -and $s.effectiveTheme -eq 'highcontrast' } -TimeoutMs 4000 -Label 'T12 high contrast'
        Check ($hc.highContrast -eq '1' -and $hc.effectiveTheme -eq 'highcontrast') 'T12 开启高对比度后优先于自定义深色主题'
        Check ($hc.palettePage -eq 'FF000000' -and $hc.palettePrimary -eq 'FFFFFFFF' -and $hc.paletteAccent -eq 'FFFFFF00' -and $hc.palettePrimary -ne $d.palettePrimary) 'T12 高对比度调色板：黑底/白字/高亮色' "page=$($hc.palettePage) fg=$($hc.palettePrimary) accent=$($hc.paletteAccent)"
        Check ($hc.paletteCanvas -eq 'FF000000' -and $hc.paletteCheckerA -eq 'FF000000' -and $hc.paletteCheckerB -eq 'FFFFFFFF') 'T12 画布背景与棋盘格使用高对比色'
        $null = Send-AutoCommand -Command 'settings_open'
        $dlg = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '1' -and $s.focusedAutomationName -eq '关闭设置' } -TimeoutMs 4000 -Label 'T12 hc settings'
        Check ($dlg.dialogOpen -eq '1' -and $dlg.highContrast -eq '1' -and $dlg.focusedAutomationName -eq '关闭设置') 'T12 高对比度下设置对话框可打开且焦点进入对话框'
        Capture-Ui 'ui-test-t12-highcontrast-settings.png'
        $null = Send-AutoCommand -Command 'dialog_close'
        $cl = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '0' -and $s.focusedAutomationName -eq '切换侧栏' } -TimeoutMs 4000 -Label 'T12 close dialog focus main'
        Check ($cl.dialogOpen -eq '0' -and $cl.focusedAutomationName -eq '切换侧栏') 'T12 关闭对话框后焦点回主区域（侧栏切换按钮）'
        $null = Send-AutoCommand -Command 'key 9'
        $t1 = Wait-AutomationState -Condition { param($s) $s.focusedAutomationName -eq '图片信息' } -TimeoutMs 4000 -Label 'T12 tab main'
        Check ($t1.focusedAutomationName -eq '图片信息') 'T12 Tab 从主控件移动到下一个可交互控件（单图右上操作组）'
        $null = Send-AutoCommand -Command 'key 9 shift'
        $t2 = Wait-AutomationState -Condition { param($s) $s.focusedAutomationName -eq '切换侧栏' } -TimeoutMs 4000 -Label 'T12 shift tab main'
        Check ($t2.focusedAutomationName -eq '切换侧栏') 'T12 Shift+Tab 回到上一个控件'
        $null = Send-AutoCommand -Command 'key 71'
        $g0 = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' -and $s.focusedAutomationName -eq 'IMG_1.jpg' } -TimeoutMs 5000 -Label 'T12 grid focus'
        $null = Send-AutoCommand -Command 'key 9'
        $g1 = Wait-AutomationState -Condition { param($s) $s.focusedAutomationName -ne 'IMG_1.jpg' -and $s.focusedAutomationName -ne '' -and $s.grid -eq '1' } -TimeoutMs 4000 -Label 'T12 grid tab'
        Check (@('IMG_2.png','IMG_10.jpg','IMG_11.jpg') -contains $g1.focusedAutomationName) 'T12 网格内 Tab 移到相邻单元' "focus=$($g1.focusedAutomationName)"
        $null = Send-AutoCommand -Command 'key 9 shift'
        $g2 = Wait-AutomationState -Condition { param($s) $s.focusedAutomationName -eq 'IMG_1.jpg' } -TimeoutMs 4000 -Label 'T12 grid shift tab'
        Check ($g2.focusedAutomationName -eq 'IMG_1.jpg') 'T12 网格内 Shift+Tab 返回原单元'
        $null = Send-AutoCommand -Command 'key 71'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 3000 -Label 'T12 single again'
        $null = Send-AutoCommand -Command 'key 68 ctrl'
        $null = Wait-AutomationState -Condition { param($s) $s.favoriteCount -eq '1' } -TimeoutMs 4000 -Label 'T12 favorite'
        $null = Send-AutoCommand -Command 'rename_favorite 0'
        $rd = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '1' -and $s.focusedAutomationName -eq '收藏显示名称' } -TimeoutMs 4000 -Label 'T12 rename dialog'
        Check ($rd.dialogOpen -eq '1' -and $rd.focusedAutomationName -eq '收藏显示名称') 'T12 重命名对话框打开后焦点在文本框'
        $mainNames = @('切换侧栏','单图视图','网格视图','收藏当前文件夹','取消收藏当前文件夹','更多操作','IMG_1.jpg','IMG_2.png','IMG_10.jpg','IMG_11.jpg')
        $leaked = $false; $seen = @()
        for ($i = 0; $i -lt 6; $i++) {
            $null = Send-AutoCommand -Command 'key 9'; Start-Sleep -Milliseconds 170
            $st = Get-AutomationState; $seen += $st.focusedAutomationName
            if ($mainNames -contains $st.focusedAutomationName) { $leaked = $true }
        }
        Check (-not $leaked) 'T12 文本框内 Tab 不逃逸到主界面' "seen=$($seen -join ',')"
        Check (($seen -contains '取消重命名') -and ($seen -contains '保存别名')) 'T12 对话框内 Tab 可达取消/保存按钮' "seen=$($seen -join ',')"
        $null = Send-AutoCommand -Command 'key 9 shift'; Start-Sleep -Milliseconds 170
        $bs = Get-AutomationState
        Check ($mainNames -notcontains $bs.focusedAutomationName) 'T12 对话框内 Shift+Tab 不逃逸' "focus=$($bs.focusedAutomationName)"
        $null = Send-AutoCommand -Command 'key 27'
        $esc = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '0' -and $s.focusedAutomationName -eq '切换侧栏' } -TimeoutMs 4000 -Label 'T12 rename esc'
        Check ($esc.dialogOpen -eq '0' -and $esc.focusedAutomationName -eq '切换侧栏') 'T12 文本编辑对话框 Esc 关闭后焦点回主区域'
        $null = Send-AutoCommand -Command 'settings_open'
        $sd = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '1' -and $s.focusedAutomationName -eq '关闭设置' } -TimeoutMs 4000 -Label 'T12 settings dialog'
        $firstFocus = $sd.focusedAutomationName
        $leaked2 = $false; $loop = $false
        for ($i = 0; $i -lt 64; $i++) {
            $null = Send-AutoCommand -Command 'key 9'; Start-Sleep -Milliseconds 150
            $st2 = Get-AutomationState
            if ($mainNames -contains $st2.focusedAutomationName) { $leaked2 = $true }
            if ($i -ge 1 -and $st2.focusedAutomationName -eq $firstFocus) { $loop = $true }
        }
        Check (-not $leaked2) 'T12 设置对话框内连续 Tab 不逃逸到主界面'
        Check ($loop) 'T12 设置对话框内 Tab 在对话框控件间循环并回到首个控件' "first=$firstFocus"
        $null = Send-AutoCommand -Command 'key 27'
        $cl2 = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '0' -and $s.focusedAutomationName -eq '切换侧栏' } -TimeoutMs 4000 -Label 'T12 settings esc'
        Check ($cl2.focusedAutomationName -eq '切换侧栏') 'T12 设置对话框 Esc 关闭后焦点回主区域'
        $null = Send-AutoCommand -Command 'set_high_contrast 0'
        $off = Wait-AutomationState -Condition { param($s) $s.highContrast -eq '0' -and $s.effectiveTheme -eq 'dark' } -TimeoutMs 4000 -Label 'T12 hc off'
        Check ($off.effectiveTheme -eq 'dark' -and $off.palettePage -eq 'FF161618' -and $off.palettePrimary -eq 'FFF5F5F7') 'T12 关闭高对比度恢复原深色主题与调色板'
        $null = Send-AutoCommand -Command 'set_theme system'
        $null = Wait-AutomationState -Condition { param($s) $s.effectiveTheme -eq 'light' } -TimeoutMs 4000 -Label 'T12 theme system'
    } finally { Close-ShijingApp $proc }
}


# ================================================================ T14A / 磁盘缩略图缓存
Run-UiScenario 'T14A 磁盘缩略图缓存持久化/开关/清空与重启' {
    $local = New-LocalData 't14a'
    $dirA = Join-Path $uiRoot 'cache-a'
    $dirB = Join-Path $uiRoot 'cache-b'
    Remove-Item -LiteralPath $dirA,$dirB -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dirA,$dirB | Out-Null
    $namesA = @('alpha.png','sample.bmp','sample.webp','IMG_1.jpg')
    $sourceB = @('alpha.png','sample.bmp','sample.webp','IMG_1.jpg')
    $namesB = @('beta_alpha.png','beta_sample.bmp','beta_sample.webp','beta_IMG_1.jpg')
    foreach ($n in $namesA) { Copy-Item -LiteralPath (Join-Path $fixtures $n) (Join-Path $dirA $n) }
    for ($i = 0; $i -lt $namesB.Count; $i++) { Copy-Item -LiteralPath (Join-Path $fixtures $sourceB[$i]) (Join-Path $dirB $namesB[$i]) }
    $hashOf = {
        param([string]$Directory)
        (Get-ChildItem -LiteralPath $Directory -File | Sort-Object Name | ForEach-Object { (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }) -join '|'
    }
    $hashA0 = & $hashOf $dirA
    $hashB0 = & $hashOf $dirB
    # --no-storage 分支：完全不创建/写入磁盘缩略图缓存。
    $localNo = New-LocalData 't14a-nostorage'
    $autoNo = New-AutoDir 't14a-nostorage'
    $procNo = Start-ShijingApp -Exe $App -Arguments @('--dir', $dirA, '--no-storage') -LocalAppData $localNo -AutomationDir $autoNo
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.hasFrame -eq '1' -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' } -TimeoutMs 10000 -Label 'T14A --no-storage ready'
        Start-Sleep -Milliseconds 300
        $ns = Get-AutomationState
        Check ($ns.diskCacheEnabled -eq '0' -and $ns.diskCacheReady -eq '0' -and $ns.diskCacheBytes -eq '0' -and $ns.diskCacheEntries -eq '0' -and $ns.diskCacheMaxBytes -eq '0' -and $ns.diskCachePuts -eq '0') 'T14A --no-storage 不创建磁盘缓存（enabled/ready/bytes/entries/max 均为 0）' "enabled=$($ns.diskCacheEnabled) ready=$($ns.diskCacheReady) bytes=$($ns.diskCacheBytes)"
        Check (-not (Test-Path -LiteralPath (Join-Path $localNo 'Shijing\thumbnails'))) 'T14A --no-storage 不创建缩略图缓存目录'
    } finally { Close-ShijingApp $procNo }
    $auto = New-AutoDir 't14a'
    $thumbDir = Join-Path $local 'Shijing\thumbnails'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $dirA) -LocalAppData $local -AutomationDir $auto
    try {
        $warm = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' -and [int]$s.diskCacheEntries -ge 2 -and [int]$s.diskCacheBytes -gt 0 } -TimeoutMs 12000 -Label 'T14A 首次缩略图落盘'
        Check ($warm.diskCacheEnabled -eq '1' -and $warm.diskCacheReady -eq '1' -and $warm.diskCacheMaxBytes -eq '536870912') 'T14A 磁盘缓存默认启用、就绪且上限 512 MiB' "enabled=$($warm.diskCacheEnabled) ready=$($warm.diskCacheReady) max=$($warm.diskCacheMaxBytes)"
        Check ([int]$warm.diskCacheEntries -ge 2 -and [int]$warm.diskCacheBytes -gt 0) 'T14A 缩略图完成写入磁盘缓存（至少 2 项且字节数 > 0）' "entries=$($warm.diskCacheEntries) bytes=$($warm.diskCacheBytes)"
        $files = @(Get-ChildItem -LiteralPath $thumbDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -eq '.sjthumb' })
        $sum = ($files | Measure-Object -Property Length -Sum).Sum
        Check ($files.Count -ge 2 -and $sum -gt 0) 'T14A 缓存文件实际落在隔离 LOCALAPPDATA\Shijing\thumbnails 下' "files=$($files.Count) sum=$sum dir=$thumbDir"
        $tmpLeft = @(Get-ChildItem -LiteralPath $thumbDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -like '.tmp-*' })
        Check ($tmpLeft.Count -eq 0) 'T14A 写入完成后没有残留临时文件'
        $namesAfterA = @(Get-ChildItem -LiteralPath $dirA -File | Sort-Object Name | ForEach-Object { $_.Name })
        Check (($namesAfterA -join '|') -eq (($namesA | Sort-Object) -join '|')) 'T14A 原图目录没有新增缓存文件'
        Check ((& $hashOf $dirA) -eq $hashA0) 'T14A 原图内容哈希未变化'
        # scan_thumb_cache 命令：重建索引但不应改变条目/字节/puts。
        $null = Send-AutoCommand -Command 'scan_thumb_cache'
        $afterScan = Wait-AutomationState -Condition { param($s) $s.diskCacheReady -eq '1' -and $s.diskCacheEnabled -eq '1' -and [int]$s.diskCacheEntries -ge 2 } -TimeoutMs 4000 -Label 'T14A scan_thumb_cache'
        Check ([int]$afterScan.diskCacheEntries -eq [int]$warm.diskCacheEntries -and [int64]$afterScan.diskCacheBytes -eq [int64]$warm.diskCacheBytes -and $afterScan.diskCachePuts -eq $warm.diskCachePuts) 'T14A scan_thumb_cache 重建索引且条目/字节/puts 保持' "entries=$($afterScan.diskCacheEntries) bytes=$($afterScan.diskCacheBytes)"
        # 设置对话框真实控件：Tab 到磁盘缓存开关与清空按钮。
        $null = Send-AutoCommand -Command 'settings_open'
        $null = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '1' } -TimeoutMs 4000 -Label 'T14A settings open'
        $foundDiskToggle = $false; $foundDiskClear = $false
        for ($i = 0; $i -lt 64; $i++) {
            $st = Get-AutomationState
            if ($st.focusedAutomationName -eq '磁盘缩略图缓存') { $foundDiskToggle = $true }
            if ($st.focusedAutomationName -eq '清空磁盘缩略图缓存') { $foundDiskClear = $true }
            if ($foundDiskToggle -and $foundDiskClear) { break }
            $null = Send-AutoCommand -Command 'key 9'; Start-Sleep -Milliseconds 90
        }
        Check ($foundDiskToggle -and $foundDiskClear) 'T14A 设置对话框包含磁盘缓存开关与清空按钮'
        Capture-Ui 'ui-test-t14a-disk-settings.png'
        $null = Send-AutoCommand -Command 'key 27'
        $null = Wait-AutomationState -Condition { param($s) $s.dialogOpen -eq '0' } -TimeoutMs 4000 -Label 'T14A settings close'

        $entriesBefore = [int]$warm.diskCacheEntries
        $bytesBefore = [int64]$warm.diskCacheBytes
        $null = Send-AutoCommand -Command 'set_disk_cache 0'
        $off = Wait-AutomationState -Condition { param($s) $s.diskCacheEnabled -eq '0' -and $s.diskCacheReady -eq '1' } -TimeoutMs 4000 -Label 'T14A disabled'
        Check ($off.diskCacheEnabled -eq '0' -and [int]$off.diskCacheEntries -eq $entriesBefore -and [int64]$off.diskCacheBytes -eq $bytesBefore) 'T14A 关闭磁盘缓存后保留已有文件与占用' "enabled=$($off.diskCacheEnabled) entries=$($off.diskCacheEntries) bytes=$($off.diskCacheBytes)"
        $null = Send-AutoCommand -Command "open_folder $dirB"
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.currentDir -eq $dirB -and $s.entries -eq '4' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' } -TimeoutMs 12000 -Label 'T14A dirB 缩略图（禁用）'
        Start-Sleep -Milliseconds 350
        $bState = Get-AutomationState
        Check ($bState.diskCacheEnabled -eq '0' -and [int]$bState.diskCacheEntries -eq $entriesBefore -and [int64]$bState.diskCacheBytes -eq $bytesBefore) 'T14A 禁用时打开新目录/解码缩略图不增加缓存项或字节' "entries=$($bState.diskCacheEntries) bytes=$($bState.diskCacheBytes)"
        Check ($bState.diskCachePuts -eq $off.diskCachePuts -and $bState.diskCacheHits -eq $off.diskCacheHits) 'T14A 禁用时 get 不读、put 不写（hits/puts 不增长）'
        Check (@(Get-ChildItem -LiteralPath $dirB -File -Filter '*.sjthumb' -ErrorAction SilentlyContinue).Count -eq 0) 'T14A 禁用时新目录不会出现缓存文件'
        Check ((& $hashOf $dirB) -eq $hashB0) 'T14A 禁用时新目录原图内容哈希未变化'

        $null = Send-AutoCommand -Command 'clear_thumb_cache'
        $cleared = Wait-AutomationState -Condition { param($s) $s.diskCacheEntries -eq '0' -and $s.diskCacheBytes -eq '0' } -TimeoutMs 4000 -Label 'T14A cleared'
        Check ($cleared.diskCacheEntries -eq '0' -and $cleared.diskCacheBytes -eq '0') 'T14A clear_thumb_cache 后条目与字节归零'
        Check (@(Get-ChildItem -LiteralPath $thumbDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -eq '.sjthumb' }).Count -eq 0) 'T14A clear_thumb_cache 同时删除磁盘上的 .sjthumb 文件'
        $rcBefore = [int]$cleared.refreshCount
        $null = Send-AutoCommand -Command 'refresh'
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and [int]$s.refreshCount -gt $rcBefore -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' } -TimeoutMs 10000 -Label 'T14A 清空后刷新重建缩略图'
        Start-Sleep -Milliseconds 350
        $refreshed = Get-AutomationState
        Check ($refreshed.diskCacheEnabled -eq '0' -and $refreshed.diskCacheEntries -eq '0' -and $refreshed.diskCacheBytes -eq '0') 'T14A 清空后禁用状态刷新/重建缩略图仍不写盘' "entries=$($refreshed.diskCacheEntries) bytes=$($refreshed.diskCacheBytes)"

        $null = Send-AutoCommand -Command 'set_disk_cache 1'
        $null = Wait-AutomationState -Condition { param($s) $s.diskCacheEnabled -eq '1' -and $s.diskCacheReady -eq '1' } -TimeoutMs 4000 -Label 'T14A enabled'
        $null = Send-AutoCommand -Command "open_folder $dirA"
        $rewarm = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.currentDir -eq $dirA -and $s.entries -eq '4' -and $s.hasFrame -eq '1' -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' -and [int]$s.diskCacheEntries -ge 2 -and [int]$s.diskCacheBytes -gt 0 } -TimeoutMs 12000 -Label 'T14A 重新启用后重建'
        Check ($rewarm.diskCacheEnabled -eq '1' -and [int]$rewarm.diskCacheEntries -ge 2) 'T14A 重新启用后重开目录缩略图重建并写回缓存' "entries=$($rewarm.diskCacheEntries) bytes=$($rewarm.diskCacheBytes)"
        Check ((& $hashOf $dirA) -eq $hashA0) 'T14A 缓存重建后原图内容仍未变化'
    } finally { Close-ShijingApp $proc }

    $auto2 = New-AutoDir 't14a-restart'
    $proc2 = Start-ShijingApp -Exe $App -Arguments @('--dir', $dirA) -LocalAppData $local -AutomationDir $auto2
    try {
        $restart = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' -and [int]$s.diskCacheEntries -ge 2 -and [int]$s.diskCacheHits -ge 1 } -TimeoutMs 12000 -Label 'T14A 重启命中复用'
        Check ($restart.diskCacheEnabled -eq '1' -and $restart.diskCacheReady -eq '1') 'T14A 重启后 diskCacheEnabled=1 保持'
        Check ([int]$restart.diskCacheEntries -ge 2 -and [int]$restart.diskCacheHits -ge 1) 'T14A 重启后磁盘缓存存在且缩略图命中复用' "entries=$($restart.diskCacheEntries) hits=$($restart.diskCacheHits)"
        $null = Send-AutoCommand -Command 'set_disk_cache 0'
        $null = Wait-AutomationState -Condition { param($s) $s.diskCacheEnabled -eq '0' } -TimeoutMs 4000 -Label 'T14A 关闭后准备重启'
    } finally { Close-ShijingApp $proc2 }

    $auto3 = New-AutoDir 't14a-disabled-restart'
    $proc3 = Start-ShijingApp -Exe $App -Arguments @('--dir', $dirA) -LocalAppData $local -AutomationDir $auto3
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' } -TimeoutMs 12000 -Label 'T14A 关闭状态重启'
        Start-Sleep -Milliseconds 350
        $persistedOff = Get-AutomationState
        Check ($persistedOff.diskCacheEnabled -eq '0' -and $persistedOff.diskCacheReady -eq '1') 'T14A 关闭设置重启后 diskCacheEnabled=0 持久化'
        Check ($persistedOff.diskCacheHits -eq '0' -and $persistedOff.diskCachePuts -eq '0') 'T14A 关闭重启后不读取/写入磁盘缓存' "hits=$($persistedOff.diskCacheHits) puts=$($persistedOff.diskCachePuts)"
        Check ([int]$persistedOff.diskCacheEntries -ge 2 -and [int64]$persistedOff.diskCacheBytes -gt 0) 'T14A 关闭重启后已有缓存文件/占用仍保留' "entries=$($persistedOff.diskCacheEntries) bytes=$($persistedOff.diskCacheBytes)"
        Check (@(Get-ChildItem -LiteralPath $dirA -File -Filter '*.sjthumb' -ErrorAction SilentlyContinue).Count -eq 0) 'T14A 关闭重启后原图目录仍无缓存文件'
        Check ((& $hashOf $dirA) -eq $hashA0) 'T14A 关闭重启后原图内容哈希未变化'
    } finally { Close-ShijingApp $proc3 }
}

# ================================================================ T14B / 空闲降内存与预读预算
Run-UiScenario 'T14B 空闲 30 秒策略（测试阈值）降内存、预读预算释放与交互恢复' {
    $local = New-LocalData 't14b'; $auto = New-AutoDir 't14b'
    $dir = Join-Path $uiRoot 'idle'
    Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    foreach ($n in @('alpha.png','sample.bmp','sample.webp','IMG_1.jpg')) { Copy-Item -LiteralPath (Join-Path $fixtures $n) (Join-Path $dir $n) }
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $dir) -LocalAppData $local -AutomationDir $auto
    try {
        $null = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.storeReady -eq '1' -and $s.hasFrame -eq '1' -and $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' } -TimeoutMs 10000 -Label 'T14B ready'
        $null = Send-AutoCommand -Command 'key 71'
        $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' } -TimeoutMs 4000 -Label 'T14B single'
        for ($i = 0; $i -lt 4; $i++) {
            $null = Send-AutoCommand -Command "select $i"
            $null = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq "$i" -and $s.presentedIndex -eq "$i" -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.presentedName -ne '' } -TimeoutMs 7000 -Label "T14B visit $i"
        }
        $null = Send-AutoCommand -Command 'select 0'
        $null = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '0' -and $s.presentedIndex -eq '0' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.loadingDetail -eq '0' } -TimeoutMs 7000 -Label 'T14B back to first'
        $null = Wait-AutomationState -Condition { param($s) $s.thumbPendingCount -eq '0' -and $s.decodePending -eq '0' -and $s.prefetchInFlight -eq '0' -and $s.prefetchReservedBytes -eq '0' } -TimeoutMs 8000 -Label 'T14B pending settled'
        Start-Sleep -Milliseconds 250
        $before = Get-AutomationState
        Check ([int]$before.frameCacheBytes -gt [int]$before.currentFrameBytes) 'T14B 空闲前帧缓存含多张图且大于当前单帧' "cache=$($before.frameCacheBytes) current=$($before.currentFrameBytes)"
        Check ([int]$before.thumbCacheCount -gt 0) 'T14B 空闲前内存缩略图缓存非空' "thumb=$($before.thumbCacheCount)"
        Check ($before.prefetchReservedBytes -eq '0' -and $before.prefetchInFlight -eq '0' -and $before.prefetchBudgetRejected -eq '0') 'T14B 预读结束后在途预算已释放且无拒绝' "reserved=$($before.prefetchReservedBytes) rejected=$($before.prefetchBudgetRejected)"

        $null = Send-AutoCommand -Command 'set_idle_ms 200'
        $idle = Wait-AutomationState -Condition { param($s) [int]$s.idleTrimCount -ge 1 -and [double]$s.idleDelayMs -eq 200 } -TimeoutMs 5000 -Label 'T14B 200ms 空闲裁剪'
        Check ($idle.hasFrame -eq '1' -and $idle.presentedName -eq $before.presentedName -and $idle.selectedIndex -eq $before.selectedIndex) 'T14B 空闲裁剪后当前帧与呈现项保持' "frame=$($idle.hasFrame) name=$($idle.presentedName)"
        Check ([int]$idle.thumbCacheCount -eq 0) 'T14B 空闲裁剪清空内存缩略图映射' "thumb=$($before.thumbCacheCount)->$($idle.thumbCacheCount)"
        Check ([int]$idle.frameCacheBytes -lt [int]$before.frameCacheBytes -and [int]$idle.frameCacheBytes -le [int]$idle.currentFrameBytes -and [int]$idle.frameCacheBytes -gt 0) 'T14B 空闲裁剪后帧缓存收缩到不超过当前单帧且保留当前帧' "frameCache=$($before.frameCacheBytes)->$($idle.frameCacheBytes) current=$($idle.currentFrameBytes)"
        Check ($idle.prefetchInFlight -eq '0' -and $idle.prefetchReservedBytes -eq '0' -and $idle.prefetchBudgetRejected -eq '0') 'T14B 空闲裁剪取消未完成预读并释放在途预算' "inFlight=$($idle.prefetchInFlight) reserved=$($idle.prefetchReservedBytes) rejected=$($idle.prefetchBudgetRejected)"
        Check ([double]$idle.lastIdleTrimMs -gt 0 -and [double]$idle.idleDelayMs -eq 200) 'T14B 记录空闲裁剪时间与可调阈值' "lastTrim=$($idle.lastIdleTrimMs) delay=$($idle.idleDelayMs)"
        Capture-Ui 'ui-test-t14b-idle-trimmed.png'

        $null = Send-AutoCommand -Command 'key 39'
        $next = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '1' -and $s.presentedIndex -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.errorContext -eq '0' } -TimeoutMs 7000 -Label 'T14B 裁剪后翻页'
        Check ($next.hasFrame -eq '1' -and $next.selectedIndex -eq '1') 'T14B 空闲裁剪后翻页仍正常'
        $scaleBefore = [double]$next.scale
        $null = Send-AutoCommand -Command 'wheel 120 300 200'
        $zoomed = Wait-AutomationState -Condition { param($s) $s.fitMode -eq '0' -and [Math]::Abs([double]$s.scale - ($scaleBefore * 1.15)) -lt 0.01 -and $s.hasFrame -eq '1' } -TimeoutMs 5000 -Label 'T14B 裁剪后滚轮缩放'
        Check ($zoomed.fitMode -eq '0' -and $zoomed.hasFrame -eq '1') 'T14B 空闲裁剪后滚轮缩放仍正常'

        $beforeNow = Get-AutomationState
        $trimTarget = [int]$beforeNow.idleTrimCount + 1
        $null = Send-AutoCommand -Command 'idle_trim_now'
        $forced = Wait-AutomationState -Condition { param($s) [int]$s.idleTrimCount -ge $trimTarget } -TimeoutMs 3000 -Label 'T14B idle_trim_now'
        Check ($forced.hasFrame -eq '1' -and $forced.presentedName -eq $beforeNow.presentedName) 'T14B idle_trim_now 立即裁剪且不丢当前帧' "count=$($beforeNow.idleTrimCount)->$($forced.idleTrimCount)"
        Check ([int]$forced.thumbCacheCount -eq 0 -and [int]$forced.frameCacheBytes -le [int]$forced.currentFrameBytes -and $forced.prefetchReservedBytes -eq '0') 'T14B idle_trim_now 清空缩略图映射、裁剪帧缓存并释放在途预算' "thumb=$($forced.thumbCacheCount) frameCache=$($forced.frameCacheBytes) current=$($forced.currentFrameBytes) reserved=$($forced.prefetchReservedBytes)"
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T13A / 动画 GIF
Run-UiScenario 'T13A 动画 GIF 播放/暂停/seek/Space 与循环结束' {
    $local = New-LocalData 't13a'; $auto = New-AutoDir 't13a'
    $gif = Join-Path $fixtures 'anim_gif.gif'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--open', $gif, '--quick', '--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $loaded = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' } -TimeoutMs 8000 -Label 'T13A loaded'
        Check ($loaded.animated -eq '1' -and $loaded.animationLoaded -eq '1' -and $loaded.animationFrameCount -eq '4') 'T13A GIF 首帧后探测到 4 帧动画'
        Check ($loaded.animationLoopCount -eq '2' -and $loaded.animationFormat -eq 'GIF') 'T13A GIF 总播放 2 次、格式 GIF'
        Check ([int]$loaded.animationFrameDurationMs -gt 0 -and [int]$loaded.animationFrameDurationMs -le 1000) 'T13A GIF 当前帧时长已导出' "dur=$($loaded.animationFrameDurationMs)"
        Check ($loaded.animationDefaultImageParticipates -eq '1') 'T13A GIF 默认图参与播放'
        Check ($loaded.animationQuickPlayButtonVisible -eq '1' -and ($loaded.animationQuickPlayButtonName -eq '暂停动画' -or $loaded.animationQuickPlayButtonName -eq '播放动画')) 'T13A 快看浮动工具栏出现播放/暂停按钮' "visible=$($loaded.animationQuickPlayButtonVisible) name=$($loaded.animationQuickPlayButtonName)"
        $end = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameIndex -eq '3' -and $s.animationLoopsCompleted -eq '2' -and $s.presentedFrameIndex -eq '3' } -TimeoutMs 5000 -Label 'T13A loop end'
        Check ($end.animationFrameIndex -eq '3' -and $end.presentedFrameIndex -eq '3' -and $end.animationLoopsCompleted -eq '2') 'T13A 播完 2 轮后停在最后一帧（playing=0、帧 3）' "idx=$($end.animationFrameIndex) loops=$($end.animationLoopsCompleted) playing=$($end.animationPlaying)"
        Check ($end.animationPlayButtonName -eq '播放动画') 'T13A 循环结束按钮名称为播放动画'
        $null = Send-AutoCommand -Command 'anim_seek 1'
        $s1 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '1' -and $s.presentedFrameIndex -eq '1' -and $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13A seek 1'
        Check ($s1.animationFrameIndex -eq '1' -and $s1.presentedFrameIndex -eq '1' -and $s1.animationPlaying -eq '0') 'T13A anim_seek 1 呈现帧 1 并保持暂停'
        $cap1 = Join-Path $ScreensDir 'ui-test-t13a-gif-frame1.png'
        $r1 = Send-AutoCommand -Command "capture_canvas $cap1" -TimeoutMs 15000
        Check ($r1.Ok) 'T13A 帧 1 画布快照成功'
        $null = Send-AutoCommand -Command 'anim_seek 3'
        $s3 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '3' -and $s.presentedFrameIndex -eq '3' -and $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13A seek 3'
        Check ($s3.animationFrameIndex -eq '3' -and $s3.presentedFrameIndex -eq '3') 'T13A anim_seek 3 呈现末帧'
        $cap3 = Join-Path $ScreensDir 'ui-test-t13a-gif-frame3.png'
        $r3 = Send-AutoCommand -Command "capture_canvas $cap3" -TimeoutMs 15000
        Check ($r3.Ok) 'T13A 帧 3 画布快照成功'
        $h1 = (Get-FileHash -LiteralPath $cap1 -Algorithm SHA256).Hash
        $h3 = (Get-FileHash -LiteralPath $cap3 -Algorithm SHA256).Hash
        Check ($h1 -ne $h3) 'T13A 不同动画帧的画布像素快照哈希不同'
        $null = Send-AutoCommand -Command 'anim_play'
        $p1 = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' } -TimeoutMs 3000 -Label 'T13A play'
        Check ($p1.animationPlaying -eq '1' -and $p1.animationPlayButtonName -eq '暂停动画') 'T13A anim_play 恢复播放且按钮名称为暂停动画'
        $null = Send-AutoCommand -Command 'anim_pause'
        $p2 = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13A pause'
        $idxPaused = $p2.animationFrameIndex; $pfPaused = $p2.presentedFrameIndex
        Start-Sleep -Milliseconds 650; $stable = Get-AutomationState
        Check ($stable.animationPlaying -eq '0' -and $stable.animationFrameIndex -eq $idxPaused -and $stable.presentedFrameIndex -eq $pfPaused) 'T13A 暂停后 650ms 帧号不变' "idx=$idxPaused pf=$pfPaused"
        $null = Send-AutoCommand -Command 'anim_seek 2'
        $null = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '2' -and $s.animationFrameInFlight -eq '0' -and $s.animationPlaying -eq '0' } -TimeoutMs 4000 -Label 'T13A seek 2'
        $null = Send-AutoCommand -Command 'key 32'
        $sp = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' } -TimeoutMs 3000 -Label 'T13A space play'
        Check ($sp.animationPlaying -eq '1') 'T13A Space 从暂停恢复播放'
        $null = Send-AutoCommand -Command 'key 32'
        $sp2 = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' } -TimeoutMs 3000 -Label 'T13A space pause'
        Check ($sp2.animationPlaying -eq '0') 'T13A Space 暂停播放'
        $null = Send-AutoCommand -Command 'anim_toggle'
        $tg = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' } -TimeoutMs 3000 -Label 'T13A toggle play'
        Check ($tg.animationPlaying -eq '1') 'T13A anim_toggle 切换为播放'
        $null = Send-AutoCommand -Command 'anim_toggle'
        $tg2 = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' } -TimeoutMs 3000 -Label 'T13A toggle pause'
        Check ($tg2.animationPlaying -eq '0') 'T13A anim_toggle 切换为暂停'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T13B / 动画 WebP 与 APNG
Run-UiScenario 'T13B 动画 WebP 与 APNG（帧数/时长/循环/海报策略/seek）' {
    $local = New-LocalData 't13b'; $auto = New-AutoDir 't13b'
    $dir = Join-Path $uiRoot 'anim'
    Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    foreach ($n in @('anim_webp.webp','anim_apng.png','anim_apng_nodefault.png','anim_apng_indexed.png','anim_apng_rgb.png','IMG_1.jpg')) { Copy-Item -LiteralPath (Join-Path $fixtures $n) (Join-Path $dir $n) }
    $proc = Start-ShijingApp -Exe $App -Arguments @('--browser', '--open', (Join-Path $dir 'anim_webp.webp'), '--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $w = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq 'anim_webp.webp' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' } -TimeoutMs 8000 -Label 'T13B webp loaded'
        Check ($w.animationFrameCount -eq '5' -and $w.animationLoopCount -eq '3' -and $w.animationFormat -eq 'WebP' -and $w.animationDefaultImageParticipates -eq '1') 'T13B 动画 WebP：5 帧、总播放 3 次、默认图参与' "count=$($w.animationFrameCount) loop=$($w.animationLoopCount) fmt=$($w.animationFormat)"
        Check ($w.animationPlayButtonVisible -eq '1') 'T13B 浏览器单图底栏出现播放/暂停按钮'
        Check ([int]$w.animationFrameDurationMs -gt 0) 'T13B WebP 帧时长已导出' "dur=$($w.animationFrameDurationMs)"
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13B webp pause'
        $null = Send-AutoCommand -Command 'anim_seek 2'
        $w2 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '2' -and $s.presentedFrameIndex -eq '2' -and $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13B webp seek2'
        Check ($w2.animationFrameIndex -eq '2' -and $w2.presentedFrameIndex -eq '2') 'T13B WebP anim_seek 2 呈现帧 2'
        Check ($w2.animationFrameDurationMs -eq '150') 'T13B WebP 帧 2 时长为 150ms' "dur=$($w2.animationFrameDurationMs)"
        $cap2 = Join-Path $ScreensDir 'ui-test-t13b-webp-frame2.png'
        $null = Send-AutoCommand -Command "capture_canvas $cap2" -TimeoutMs 15000
        $null = Send-AutoCommand -Command 'anim_seek 4'
        $w4 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '4' -and $s.presentedFrameIndex -eq '4' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13B webp seek4'
        Check ($w4.animationFrameIndex -eq '4' -and $w4.animationFrameDurationMs -eq '30') 'T13B WebP seek 4 呈现帧 4 且时长 30ms' "dur=$($w4.animationFrameDurationMs)"
        $cap4 = Join-Path $ScreensDir 'ui-test-t13b-webp-frame4.png'
        $null = Send-AutoCommand -Command "capture_canvas $cap4" -TimeoutMs 15000
        Check (((Get-FileHash -LiteralPath $cap2 -Algorithm SHA256).Hash) -ne ((Get-FileHash -LiteralPath $cap4 -Algorithm SHA256).Hash)) 'T13B WebP 不同帧画布快照哈希不同'
        $null = Send-AutoCommand -Command 'anim_play'
        $wp = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' -and $s.animationFrameIndex -ne '4' } -TimeoutMs 4000 -Label 'T13B webp play advances'
        Check ($wp.animationPlaying -eq '1' -and $wp.animationFrameIndex -ne '4') 'T13B WebP anim_play 从当前帧继续播放并推进' "idx=$($wp.animationFrameIndex)"
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13B webp pause2'
        # APNG（默认图参与，num_plays=3）
        $null = Send-AutoCommand -Command "open_file $(Join-Path $dir 'anim_apng.png')"
        $a = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'anim_apng.png' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T13B apng loaded'
        Check ($a.animationFrameCount -eq '4' -and $a.animationLoopCount -eq '3' -and $a.animationFormat -eq 'APNG' -and $a.animationDefaultImageParticipates -eq '1') 'T13B APNG：4 帧、总播放 3 次、默认图参与、格式 APNG' "count=$($a.animationFrameCount) loop=$($a.animationLoopCount) fmt=$($a.animationFormat)"
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13B apng pause'
        $null = Send-AutoCommand -Command 'anim_seek 1'
        $a1 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '1' -and $s.presentedFrameIndex -eq '1' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13B apng seek1'
        Check ($a1.animationFrameDurationMs -eq '50') 'T13B APNG 帧 1 时长为 50ms' "dur=$($a1.animationFrameDurationMs)"
        $capA1 = Join-Path $ScreensDir 'ui-test-t13b-apng-frame1.png'
        $null = Send-AutoCommand -Command "capture_canvas $capA1" -TimeoutMs 15000
        $null = Send-AutoCommand -Command 'anim_seek 3'
        $a3 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '3' -and $s.presentedFrameIndex -eq '3' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13B apng seek3'
        Check ($a3.animationFrameDurationMs -eq '20') 'T13B APNG 帧 3 时长为 20ms' "dur=$($a3.animationFrameDurationMs)"
        $capA3 = Join-Path $ScreensDir 'ui-test-t13b-apng-frame3.png'
        $null = Send-AutoCommand -Command "capture_canvas $capA3" -TimeoutMs 15000
        Check (((Get-FileHash -LiteralPath $capA1 -Algorithm SHA256).Hash) -ne ((Get-FileHash -LiteralPath $capA3 -Algorithm SHA256).Hash)) 'T13B APNG 不同帧画布快照哈希不同'
        # APNG 默认图不参与（nodefault，无限循环）
        $null = Send-AutoCommand -Command "open_file $(Join-Path $dir 'anim_apng_nodefault.png')"
        $n = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'anim_apng_nodefault.png' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T13B nodefault loaded'
        Check ($n.animationFrameCount -eq '3' -and $n.animationLoopCount -eq '0' -and $n.animationDefaultImageParticipates -eq '0' -and $n.animationFormat -eq 'APNG') 'T13B nodefault APNG：3 个可播放帧、无限循环、默认图不参与' "count=$($n.animationFrameCount) loop=$($n.animationLoopCount) def=$($n.animationDefaultImageParticipates)"
        Check ($n.animationFrameIndex -eq '0' -and $n.presentedFrameIndex -eq '0') 'T13B nodefault 首播放帧为帧 0（不是海报哨兵）' "idx=$($n.animationFrameIndex) pf=$($n.presentedFrameIndex)"
        $nap = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' -and $s.animationFrameIndex -ne '0' } -TimeoutMs 3000 -Label 'T13B nodefault advances'
        Check ($nap.animationPlaying -eq '1' -and [int]$nap.animationFrameIndex -ge 1) 'T13B nodefault 自动播放并推进首播放帧（未卡在海报）' "idx=$($nap.animationFrameIndex)"
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13B nodefault pause'
        $null = Send-AutoCommand -Command 'anim_seek 0'
        $n0 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '0' -and $s.presentedFrameIndex -eq '0' -and $s.animationFrameInFlight -eq '0' -and $s.animationPlaying -eq '0' } -TimeoutMs 4000 -Label 'T13B nodefault seek0'
        $capN0 = Join-Path $ScreensDir 'ui-test-t13b-nodefault-frame0.png'
        $null = Send-AutoCommand -Command "capture_canvas $capN0" -TimeoutMs 15000
        $null = Send-AutoCommand -Command 'anim_seek 2'
        $n2 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '2' -and $s.presentedFrameIndex -eq '2' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13B nodefault seek2'
        Check ($n2.animationFrameDurationMs -eq '100') 'T13B nodefault 帧时长归一为 100ms' "dur=$($n2.animationFrameDurationMs)"
        $capN2 = Join-Path $ScreensDir 'ui-test-t13b-nodefault-frame2.png'
        $null = Send-AutoCommand -Command "capture_canvas $capN2" -TimeoutMs 15000
        Check (((Get-FileHash -LiteralPath $capN0 -Algorithm SHA256).Hash) -ne ((Get-FileHash -LiteralPath $capN2 -Algorithm SHA256).Hash)) 'T13B nodefault 播放帧 0 与帧 2 画布快照不同（非海报）'
        # 索引色 APNG（无限循环）
        $null = Send-AutoCommand -Command "open_file $(Join-Path $dir 'anim_apng_indexed.png')"
        $ix = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'anim_apng_indexed.png' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T13B indexed loaded'
        Check ($ix.animationFrameCount -eq '3' -and $ix.animationLoopCount -eq '0' -and $ix.animationFormat -eq 'APNG') 'T13B 索引色 APNG：3 帧、无限循环' "count=$($ix.animationFrameCount) loop=$($ix.animationLoopCount)"
        $ixp = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' -and ($s.animationFrameIndex -eq '1' -or $s.animationFrameIndex -eq '2') } -TimeoutMs 3000 -Label 'T13B indexed advances'
        Check ($ixp.animationPlaying -eq '1') 'T13B 索引色 APNG 自动播放并推进'
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13B indexed pause'
        # RGB APNG（2 帧，总播放 2 次）
        $null = Send-AutoCommand -Command "open_file $(Join-Path $dir 'anim_apng_rgb.png')"
        $rg = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'anim_apng_rgb.png' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 8000 -Label 'T13B rgb loaded'
        Check ($rg.animationFrameCount -eq '2' -and $rg.animationLoopCount -eq '2' -and $rg.animationDefaultImageParticipates -eq '1') 'T13B RGB APNG：2 帧、总播放 2 次、默认图参与'
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13B rgb pause'
        $null = Send-AutoCommand -Command 'anim_seek 1'
        $rg1 = Wait-AutomationState -Condition { param($s) $s.animationFrameIndex -eq '1' -and $s.presentedFrameIndex -eq '1' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 4000 -Label 'T13B rgb seek1'
        Check ($rg1.animationFrameDurationMs -eq '70') 'T13B RGB APNG 帧 1 时长为 70ms' "dur=$($rg1.animationFrameDurationMs)"
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T13C / 动画切图与网格
Run-UiScenario 'T13C 动画切图/取消/网格停止与恢复' {
    $local = New-LocalData 't13c'; $auto = New-AutoDir 't13c'
    $dir = Join-Path $uiRoot 'anim-mix'
    Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    foreach ($n in @('IMG_1.jpg','IMG_2.png','anim_gif.gif','anim_apng_nodefault.png')) { Copy-Item -LiteralPath (Join-Path $fixtures $n) (Join-Path $dir $n) }
    $proc = Start-ShijingApp -Exe $App -Arguments @('--browser', '--open', (Join-Path $dir 'anim_gif.gif')) -LocalAppData $local -AutomationDir $auto
    try {
        $g = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'anim_gif.gif' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label 'T13C loaded'
        Check ($g.animationPlayButtonVisible -eq '1' -and $g.animationPlayButtonName -ne '') 'T13C 单图底栏出现播放/暂停按钮' "visible=$($g.animationPlayButtonVisible) name=$($g.animationPlayButtonName)"
        $null = Send-AutoCommand -Command 'anim_play'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' } -TimeoutMs 3000 -Label 'T13C playing'
        $null = Send-AutoCommand -Command 'key 39'
        $jpg = Wait-AutomationState -Condition { param($s) $s.selectedName -eq 'IMG_1.jpg' -and $s.presentedName -eq 'IMG_1.jpg' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.errorContext -eq '0' } -TimeoutMs 6000 -Label 'T13C switch to jpg'
        Check ($jpg.animated -eq '0' -and $jpg.animationPlaying -eq '0' -and $jpg.animationLoaded -eq '0') 'T13C 播放中切到静态 JPG 后动画状态清空'
        Check ($jpg.animationPlayButtonVisible -eq '0') 'T13C 静态图不显示播放按钮'
        Start-Sleep -Milliseconds 650; $stable = Get-AutomationState
        Check ($stable.presentedName -eq 'IMG_1.jpg' -and $stable.animated -eq '0' -and $stable.presentedFrameIndex -eq '0' -and $stable.presentedIndex -eq $stable.selectedIndex) 'T13C 切换后 650ms 无旧动画帧覆盖当前 JPG' "name=$($stable.presentedName) idx=$($stable.presentedFrameIndex)"
        $null = Send-AutoCommand -Command 'key 37'
        $g2 = Wait-AutomationState -Condition { param($s) $s.selectedName -eq 'anim_gif.gif' -and $s.presentedName -eq 'anim_gif.gif' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.animationPlaying -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 6000 -Label 'T13C back to gif'
        Check ($g2.animationPlaying -eq '1' -and $g2.presentedName -eq 'anim_gif.gif') 'T13C 切回动画重新显示并自动播放'
        $null = Send-AutoCommand -Command 'key 71'
        $grid = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' } -TimeoutMs 4000 -Label 'T13C grid'
        Check ($grid.animated -eq '0' -and $grid.animationPlaying -eq '0' -and $grid.animationLoaded -eq '0') 'T13C 进入网格后动画停止并清空状态'
        Check ($grid.animationPlayButtonVisible -eq '0') 'T13C 网格模式不显示播放按钮'
        Start-Sleep -Milliseconds 550; $g3 = Get-AutomationState
        Check ($g3.grid -eq '1' -and $g3.animated -eq '0' -and $g3.animationFrameInFlight -eq '0' -and [int]$g3.gridVisibleCells -gt 0 -and $g3.presentedName -eq 'anim_gif.gif') 'T13C 网格中等待 550ms 稳定且无旧动画帧覆盖' "grid=$($g3.grid) animated=$($g3.animated) cells=$($g3.gridVisibleCells)"
        $null = Send-AutoCommand -Command 'grid_open 1'
        $go = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.selectedName -eq 'anim_gif.gif' -and $s.presentedName -eq 'anim_gif.gif' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.animationPlaying -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 7000 -Label 'T13C grid open gif'
        Check ($go.grid -eq '0' -and $go.animationPlaying -eq '1' -and $go.presentedName -eq 'anim_gif.gif') 'T13C 从网格打开动画项恢复单图并自动播放'
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' } -TimeoutMs 3000 -Label 'T13C pause before grid'
        $null = Send-AutoCommand -Command 'key 71'
        $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' -and $s.animated -eq '0' } -TimeoutMs 4000 -Label 'T13C grid again'
        $null = Send-AutoCommand -Command 'key 71'
        $back = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.presentedName -eq 'anim_gif.gif' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.animationPlaying -eq '1' -and $s.loadingTarget -eq '0' } -TimeoutMs 7000 -Label 'T13C G back single'
        Check ($back.grid -eq '0' -and $back.animationPlaying -eq '1') 'T13C G 离开网格回到单图后动画重新探测并自动播放'
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' } -TimeoutMs 3000 -Label 'T13C final pause'
    } finally { Close-ShijingApp $proc }
}

# ================================================================ T13D / 动画播放与空闲裁剪
Run-UiScenario 'T13D 动画播放期间保持活跃、暂停后可空闲裁剪' {
    $local = New-LocalData 't13d'; $auto = New-AutoDir 't13d'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--browser', '--open', (Join-Path $fixtures 'anim_apng_nodefault.png'), '--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $loaded = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.animated -eq '1' -and $s.animationLoaded -eq '1' -and $s.animationFrameCount -eq '3' -and $s.animationPlaying -eq '1' } -TimeoutMs 8000 -Label 'T13D loaded'
        Check ($loaded.animationPlaying -eq '1' -and $loaded.animationLoopCount -eq '0') 'T13D 无限循环动画自动播放'
        $null = Send-AutoCommand -Command 'set_idle_ms 200'
        Start-Sleep -Milliseconds 150; $s0 = Get-AutomationState
        Start-Sleep -Milliseconds 1050; $s1 = Get-AutomationState
        Check ($s1.animationPlaying -eq '1' -and [int]$s1.idleTrimCount -eq [int]$s0.idleTrimCount) 'T13D 播放期间持续活跃（帧请求/呈现），空闲裁剪不触发' "trim=$($s0.idleTrimCount)->$($s1.idleTrimCount) playing=$($s1.animationPlaying)"
        Check ([int]$s1.animationFrameIndex -ne [int]$s0.animationFrameIndex -or $s1.animationFrameInFlight -eq '1') 'T13D 播放期间帧持续推进或解码在途' "idx=$($s0.animationFrameIndex)->$($s1.animationFrameIndex)"
        $null = Send-AutoCommand -Command 'anim_pause'
        $paused = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' -and $s.animationFrameInFlight -eq '0' } -TimeoutMs 3000 -Label 'T13D paused'
        $pIdx = $paused.animationFrameIndex; $pPf = $paused.presentedFrameIndex
        $trim = Wait-AutomationState -Condition { param($s) [int]$s.idleTrimCount -gt [int]$s0.idleTrimCount } -TimeoutMs 5000 -Label 'T13D paused idle trim'
        Check ($trim.hasFrame -eq '1' -and $trim.animationFrameIndex -eq $pIdx -and $trim.presentedFrameIndex -eq $pPf -and $trim.animationPlaying -eq '0') 'T13D 暂停后空闲裁剪生效且当前动画帧保持' "idx=$($trim.animationFrameIndex) pf=$($trim.presentedFrameIndex)"
        Check ($trim.presentedName -eq 'anim_apng_nodefault.png') 'T13D 空闲裁剪后呈现项保持'
        $null = Send-AutoCommand -Command 'anim_play'
        $res = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '1' -and $s.animationFrameIndex -ne $pIdx } -TimeoutMs 3000 -Label 'T13D resume after trim'
        Check ($res.animationPlaying -eq '1' -and $res.hasFrame -eq '1') 'T13D 空闲裁剪后恢复播放仍正常推进' "idx=$($res.animationFrameIndex)"
        $null = Send-AutoCommand -Command 'anim_pause'
        $null = Wait-AutomationState -Condition { param($s) $s.animationPlaying -eq '0' } -TimeoutMs 3000 -Label 'T13D final pause'
    } finally { Close-ShijingApp $proc }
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
