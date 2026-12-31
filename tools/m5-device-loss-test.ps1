# M5 设备丢失恢复验收：有帧时 renderer_device_lost 连续注入两次 → recoverCount/simulatedLossCount +1、
# rendererFrames 增长、hasFrame=1/rendererFailed=0、presentedName/frameW/frameH 不变、capture_canvas/wheel/select 正常；
# 无帧时命令返回 ERR 且进程不崩溃、计数不变。不纳入默认 ui-test。
[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [string]$App = '',
    [string]$OutDir = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App（请先运行 tools\build.ps1 -Configuration $Configuration）" }
. (Join-Path $PSScriptRoot 'automation-common.ps1')
$exe = (Resolve-Path -LiteralPath $App).Path
$fixtures = Join-Path $root 'tests\fixtures'
if (-not $OutDir) { $OutDir = Join-Path $root 'out\m5\devloss' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$logPath = Join-Path $OutDir ("m5-device-loss-" + (Get-Date -Format 'yyyyMMdd-HHmmss') + ".log")
$script:Log = New-Object System.Collections.Generic.List[string]
$script:Pass = 0
$script:Fail = 0
$script:Failed = New-Object System.Collections.Generic.List[string]

function Emit {
    param([string]$Line = '')
    Write-Host $Line
    [void]$script:Log.Add($Line)
}
function Check {
    param([bool]$Cond, [string]$Name, [string]$Detail = '')
    if ($Cond) {
        $script:Pass++
        Emit "  [PASS] $Name"
    } else {
        $script:Fail++
        $script:Failed.Add($Name)
        Emit "  [FAIL] $Name $Detail"
    }
}
function Save-Report {
    try { Set-Content -LiteralPath $logPath -Value $script:Log -Encoding UTF8 }
    catch { Write-Host "  [warn] 写日志失败：$($_.Exception.Message)" }
}
function Format-State {
    param($State, [string[]]$Keys)
    return (($Keys | ForEach-Object { "$_=$($State[$_])" }) -join ' ')
}
function New-CleanDir {
    param([string]$Name)
    $p = Join-Path $OutDir $Name
    Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $p | Out-Null
    return $p
}
function Get-PngInfo {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 24) { return $null }
    if ([BitConverter]::ToString($bytes, 0, 8) -ne '89-50-4E-47-0D-0A-1A-0A') { return $null }
    $w = ([long]$bytes[16] -shl 24) -bor ([long]$bytes[17] -shl 16) -bor ([long]$bytes[18] -shl 8) -bor [long]$bytes[19]
    $h = ([long]$bytes[20] -shl 24) -bor ([long]$bytes[21] -shl 16) -bor ([long]$bytes[22] -shl 8) -bor [long]$bytes[23]
    return [pscustomobject]@{ Width = $w; Height = $h; Bytes = $bytes.Length }
}

function Invoke-DeviceLossInjection {
    param([int]$Round, [string]$ExpectedName)
    $before = Get-AutomationState
    $rcBefore = [int]$before.rendererRecoverCount
    $scBefore = [int]$before.rendererSimulatedLossCount
    $framesBefore = [long]$before.rendererFrames
    $fwBefore = [long]$before.frameW
    $fhBefore = [long]$before.frameH
    Emit ('  inject#' + $Round + ' before: ' + (Format-State $before @('presentedName','frameW','frameH','rendererFrames','rendererRecoverCount','rendererSimulatedLossCount','hasFrame','rendererFailed')))
    $ack = Send-AutoCommand -Command 'renderer_device_lost' -TimeoutMs 30000
    Emit ("  inject#$Round ack: ok=$($ack.Ok) message=$($ack.Message)")
    Check ($ack.Ok) "注入 #$Round renderer_device_lost 命令返回 OK" "message=$($ack.Message)"
    $script:DevRcBefore = $rcBefore
    $script:DevScBefore = $scBefore
    $script:DevFramesBefore = $framesBefore
    $script:DevFwBefore = $fwBefore
    $script:DevFhBefore = $fhBefore
    $script:DevExpectedName = $ExpectedName
    $st = Wait-AutomationState -Condition { param($s) [int]$s.rendererRecoverCount -ge ($script:DevRcBefore + 1) -and [int]$s.rendererSimulatedLossCount -ge ($script:DevScBefore + 1) -and [long]$s.rendererFrames -gt $script:DevFramesBefore -and $s.hasFrame -eq '1' -and $s.rendererFailed -eq '0' -and $s.rendererAttached -eq '1' -and $s.presentedName -eq $script:DevExpectedName -and [long]$s.frameW -eq $script:DevFwBefore -and [long]$s.frameH -eq $script:DevFhBefore } -TimeoutMs 15000 -Label "devloss round $Round recovered"
    Emit ('  inject#' + $Round + ' after: ' + (Format-State $st @('presentedName','frameW','frameH','rendererFrames','rendererRecoverCount','rendererSimulatedLossCount','hasFrame','rendererFailed','rendererAttached','loadingTarget','errorContext')))
    Check ([int]$st.rendererRecoverCount -eq ($rcBefore + 1) -and [int]$st.rendererSimulatedLossCount -eq ($scBefore + 1)) "注入 #$Round 后 recoverCount/simulatedLossCount 各 +1" "recover=$rcBefore->$($st.rendererRecoverCount) simulated=$scBefore->$($st.rendererSimulatedLossCount)"
    Check ([long]$st.rendererFrames -gt $framesBefore) "注入 #$Round 后 rendererFrames 增长" "frames=$framesBefore->$($st.rendererFrames)"
    Check ($st.hasFrame -eq '1' -and $st.rendererFailed -eq '0' -and $st.rendererAttached -eq '1') "注入 #$Round 恢复后 hasFrame=1、rendererFailed=0、rendererAttached=1" "hasFrame=$($st.hasFrame) failed=$($st.rendererFailed) attached=$($st.rendererAttached)"
    Check ($st.presentedName -eq $ExpectedName -and [long]$st.frameW -eq $fwBefore -and [long]$st.frameH -eq $fhBefore) "注入 #$Round 后 presentedName/frameW/frameH 不变" "name=$($st.presentedName) frame=$($st.frameW)x$($st.frameH) before=$($fwBefore)x$($fhBefore)"
    return $st
}

$origLocal = $env:LOCALAPPDATA
$proc1 = $null
$proc2 = $null
try {
    Emit '=== M5 设备丢失恢复验收 ==='
    Emit ("time={0} build={1} exe={2}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $Configuration, $exe)
    Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 300

    # ============ A. 有帧：连续注入两次 ============
    Emit ''
    Emit '--- A. 打开图片后注入 renderer_device_lost 两次 ---'
    $pics = New-CleanDir 'pics'
    foreach ($f in @('IMG_1.jpg', 'IMG_2.png', 'IMG_10.jpg', 'IMG_11.jpg')) {
        Copy-Item -LiteralPath (Join-Path $fixtures $f) -Destination $pics
    }
    $localA = New-CleanDir 'local-A'
    $autoA = Join-Path $OutDir 'auto-A'
    $proc1 = Start-ShijingApp -Exe $exe -Arguments @('--browser', '--open', (Join-Path $pics 'IMG_1.jpg'), '--no-storage') -LocalAppData $localA -AutomationDir $autoA
    Emit ("  app1_pid={0}" -f $proc1.Id)
    $base = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.hasFrame -eq '1' -and $s.presentedName -eq 'IMG_1.jpg' -and $s.selectedIndex -eq '0' -and $s.loadingTarget -eq '0' -and $s.loadingDetail -eq '0' -and $s.refreshingFit -eq '0' -and $s.prefetchInFlight -eq '0' -and $s.errorContext -eq '0' -and $s.rendererFailed -eq '0' -and $s.rendererAttached -eq '1' } -TimeoutMs 15000 -Label 'devloss ready'
    Emit ('  baseline_state: ' + (Format-State $base @('hasFrame','presentedName','selectedName','selectedIndex','frameW','frameH','sourceW','sourceH','rendererAttached','rendererFailed','rendererFrames','rendererRecoverCount','rendererSimulatedLossCount','prefetchInFlight','loadingDetail')))
    $rc0 = [int]$base.rendererRecoverCount
    $sc0 = [int]$base.rendererSimulatedLossCount
    $frames0 = [long]$base.rendererFrames
    Check ($base.hasFrame -eq '1' -and $base.rendererFailed -eq '0' -and $base.rendererAttached -eq '1' -and $base.presentedName -eq 'IMG_1.jpg') '基线：图片已呈现、rendererAttached=1、rendererFailed=0'

    # 注入 #1（IMG_1.jpg）
    $st1 = Invoke-DeviceLossInjection -Round 1 -ExpectedName 'IMG_1.jpg'

    # wheel：缩放改变且帧保持
    $wheelBase = Get-AutomationState
    $script:ScaleBefore = [double]$wheelBase.scale
    $wheelAck = Send-AutoCommand -Command 'wheel 120 300 200' -TimeoutMs 15000
    $afterWheel = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.rendererFailed -eq '0' -and $s.presentedName -eq 'IMG_1.jpg' -and $s.errorContext -eq '0' -and [Math]::Abs([double]$s.scale - $script:ScaleBefore) -gt 0.0001 } -TimeoutMs 15000 -Label 'wheel after injection 1'
    Emit ('  after_inject1_wheel: ' + (Format-State $afterWheel @('hasFrame','presentedName','scale','rendererFailed','rendererFrames','rendererDrawMs','rendererPresentMs')))
    Check ($wheelAck.Ok -and $afterWheel.hasFrame -eq '1' -and $afterWheel.rendererFailed -eq '0' -and $afterWheel.presentedName -eq 'IMG_1.jpg') '注入 #1 后滚轮缩放正常（scale 变化、帧保持、rendererFailed=0）' "scale=$($script:ScaleBefore)->$($afterWheel.scale) failed=$($afterWheel.rendererFailed)"

    # capture_canvas
    $cap1 = Join-Path $OutDir 'capture-after-inject1.png'
    Remove-Item -LiteralPath $cap1 -Force -ErrorAction SilentlyContinue
    $capAck1 = Send-AutoCommand -Command ('capture_canvas ' + $cap1) -TimeoutMs 30000
    $capInfo1 = Get-PngInfo $cap1
    Emit ("  capture1: ok=$($capAck1.Ok) bytes=$($capInfo1.Bytes) size=$($capInfo1.Width)x$($capInfo1.Height)")
    Check ($capAck1.Ok -and $null -ne $capInfo1 -and [long]$capInfo1.Width -gt 0 -and [long]$capInfo1.Height -gt 0 -and [long]$capInfo1.Bytes -gt 100) '注入 #1 后 capture_canvas 成功且生成合法 PNG' "ok=$($capAck1.Ok) file=$cap1"

    # select 1 -> IMG_2.png
    $null = Send-AutoCommand -Command 'select 1' -TimeoutMs 15000
    $sel1 = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'IMG_2.png' -and $s.selectedName -eq 'IMG_2.png' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.rendererFailed -eq '0' -and $s.errorContext -eq '0' -and $s.prefetchInFlight -eq '0' } -TimeoutMs 15000 -Label 'after inject1 select IMG_2'
    Check ($sel1.presentedName -eq 'IMG_2.png' -and $sel1.hasFrame -eq '1' -and $sel1.rendererFailed -eq '0') '注入 #1 后翻页/切图正常（select 1 → IMG_2.png）' "presented=$($sel1.presentedName) failed=$($sel1.rendererFailed)"

    # 注入 #2（IMG_2.png）
    $st2 = Invoke-DeviceLossInjection -Round 2 -ExpectedName 'IMG_2.png'

    # wheel 反向 + select 2 -> IMG_10.jpg
    $wheel2Base = Get-AutomationState
    $script:ScaleBefore2 = [double]$wheel2Base.scale
    $wheelAck2 = Send-AutoCommand -Command 'wheel -120 300 200' -TimeoutMs 15000
    $afterWheel2 = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.rendererFailed -eq '0' -and $s.presentedName -eq 'IMG_2.png' -and $s.errorContext -eq '0' -and [Math]::Abs([double]$s.scale - $script:ScaleBefore2) -gt 0.0001 } -TimeoutMs 15000 -Label 'wheel after injection 2'
    Check ($wheelAck2.Ok -and $afterWheel2.hasFrame -eq '1' -and $afterWheel2.rendererFailed -eq '0' -and $afterWheel2.presentedName -eq 'IMG_2.png') '注入 #2 后滚轮缩放正常（scale 变化、帧保持、rendererFailed=0）' "scale=$($script:ScaleBefore2)->$($afterWheel2.scale) failed=$($afterWheel2.rendererFailed)"
    $null = Send-AutoCommand -Command 'select 2' -TimeoutMs 15000
    $sel2 = Wait-AutomationState -Condition { param($s) $s.presentedName -eq 'IMG_10.jpg' -and $s.selectedName -eq 'IMG_10.jpg' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.rendererFailed -eq '0' -and $s.errorContext -eq '0' -and $s.prefetchInFlight -eq '0' } -TimeoutMs 15000 -Label 'after inject2 select IMG_10'
    Check ($sel2.presentedName -eq 'IMG_10.jpg' -and $sel2.hasFrame -eq '1' -and $sel2.rendererFailed -eq '0') '注入 #2 后翻页/切图正常（select 2 → IMG_10.jpg）' "presented=$($sel2.presentedName) failed=$($sel2.rendererFailed)"
    $cap2 = Join-Path $OutDir 'capture-after-inject2.png'
    Remove-Item -LiteralPath $cap2 -Force -ErrorAction SilentlyContinue
    $capAck2 = Send-AutoCommand -Command ('capture_canvas ' + $cap2) -TimeoutMs 30000
    $capInfo2 = Get-PngInfo $cap2
    Emit ("  capture2: ok=$($capAck2.Ok) bytes=$($capInfo2.Bytes) size=$($capInfo2.Width)x$($capInfo2.Height)")
    Check ($capAck2.Ok -and $null -ne $capInfo2 -and [long]$capInfo2.Width -gt 0 -and [long]$capInfo2.Height -gt 0 -and [long]$capInfo2.Bytes -gt 100) '注入 #2 后 capture_canvas 成功且生成合法 PNG' "ok=$($capAck2.Ok) file=$cap2"

    $final = Get-AutomationState
    $alive1 = -not $proc1.HasExited
    Emit ('  final_state: ' + (Format-State $final @('hasFrame','presentedName','frameW','frameH','rendererFrames','rendererRecoverCount','rendererSimulatedLossCount','rendererFailed','rendererAttached','errorContext')))
    Check ($alive1 -and $final.hasFrame -eq '1' -and $final.rendererFailed -eq '0' -and $final.presentedName -eq 'IMG_10.jpg' -and [int]$final.rendererRecoverCount -eq ($rc0 + 2) -and [int]$final.rendererSimulatedLossCount -eq ($sc0 + 2)) '两次注入结束：进程存活、计数共 +2、hasFrame=1、rendererFailed=0、当前图为 IMG_10.jpg' "alive=$alive1 recover=$($final.rendererRecoverCount) simulated=$($final.rendererSimulatedLossCount) presented=$($final.presentedName)"
    try { Close-ShijingApp $proc1 } catch {}
    $proc1 = $null

    # ============ B. 无帧：注入失败不崩溃 ============
    Emit ''
    Emit '--- B. 无帧时 renderer_device_lost 返回 ERR 且不崩溃 ---'
    $localB = New-CleanDir 'local-B'
    $autoB = Join-Path $OutDir 'auto-B'
    $proc2 = Start-ShijingApp -Exe $exe -Arguments @('--browser', '--no-storage') -LocalAppData $localB -AutomationDir $autoB
    Emit ("  app2_pid={0}" -f $proc2.Id)
    $empty0 = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.hasFrame -eq '0' -and $s.loadingTarget -eq '0' -and $s.emptyKind -eq '1' } -TimeoutMs 15000 -Label 'empty state ready'
    Start-Sleep -Milliseconds 300
    $eBefore = Get-AutomationState
    Emit ('  empty_before: ' + (Format-State $eBefore @('hasFrame','entries','emptyKind','rendererAttached','rendererRecoverCount','rendererSimulatedLossCount','rendererFailed')))
    $ackBad = Send-AutoCommand -Command 'renderer_device_lost' -TimeoutMs 15000
    Emit ("  empty_inject ack: ok=$($ackBad.Ok) message=$($ackBad.Message)")
    Check (-not $ackBad.Ok) '无帧时 renderer_device_lost 返回 ERR（不注入）' "ok=$($ackBad.Ok) message=$($ackBad.Message)"
    Start-Sleep -Milliseconds 300
    $eAfter = Get-AutomationState
    Emit ('  empty_after: ' + (Format-State $eAfter @('hasFrame','entries','emptyKind','rendererAttached','rendererRecoverCount','rendererSimulatedLossCount','rendererFailed')))
    $alive2 = -not $proc2.HasExited
    Check ($alive2 -and $eAfter.hasFrame -eq '0' -and $eAfter.rendererFailed -eq '0' -and [int]$eAfter.rendererRecoverCount -eq [int]$eBefore.rendererRecoverCount -and [int]$eAfter.rendererSimulatedLossCount -eq [int]$eBefore.rendererSimulatedLossCount) '无帧 ERR 后进程存活、hasFrame=0、rendererFailed=0、恢复/模拟计数不变' "alive=$alive2 hasFrame=$($eAfter.hasFrame) failed=$($eAfter.rendererFailed) recover=$($eBefore.rendererRecoverCount)->$($eAfter.rendererRecoverCount) simulated=$($eBefore.rendererSimulatedLossCount)->$($eAfter.rendererSimulatedLossCount)"
    try { Close-ShijingApp $proc2 } catch {}
    $proc2 = $null
} catch {
    $script:Fail++
    $script:Failed.Add("异常：$($_.Exception.Message)")
    Emit "  [FAIL] 异常：$($_.Exception.Message)"
} finally {
    if ($proc1) { try { Close-ShijingApp $proc1 } catch {} }
    if ($proc2) { try { Close-ShijingApp $proc2 } catch {} }
    $env:LOCALAPPDATA = $origLocal
    try { Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {}
}
Emit ''
Emit ("M5 设备丢失恢复验收：通过 {0} 项，失败 {1} 项" -f $script:Pass, $script:Fail)
if ($script:Fail -gt 0) { $script:Failed | ForEach-Object { Emit "  - $_" } }
Emit ("log={0}" -f $logPath)
Save-Report
if ($script:Fail -gt 0) { exit 1 }
exit 0
