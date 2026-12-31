# M5 大图预算验收：20000x20000 合法 PNG -> Fit 首帧 -> zoom 100 触发 Detail 受限预览（<=33.5M 像素）
# -> 滚轮/回 Fit/切图后进程仍存活且内存受控。需 Release 应用已构建（Phase 2 使用），不纳入默认 ui-test。
[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [string]$App = '',
    [int]$Size = 20000,
    [string]$Image = '',
    [int]$TimeoutSec = 90,
    [int]$MaxMemoryMiB = 1800
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App（请先运行 tools\build.ps1）" }
. (Join-Path $PSScriptRoot 'automation-common.ps1')
$exe = (Resolve-Path -LiteralPath $App).Path
$outRoot = Join-Path $root 'out\large'
New-Item -ItemType Directory -Force -Path $outRoot | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$logPath = Join-Path $outRoot ("large-image-test-$stamp.log")
$script:Log = New-Object System.Collections.Generic.List[string]
$script:Pass = 0
$script:Fail = 0
$script:Failed = New-Object System.Collections.Generic.List[string]
$script:MaxDetailPixels = [long]33600000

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
function Get-ProcMem {
    param($Process)
    $Process.Refresh()
    return [pscustomobject]@{
        PrivateMiB        = [Math]::Round($Process.PrivateMemorySize64 / 1MB, 1)
        WorkingSetMiB     = [Math]::Round($Process.WorkingSet64 / 1MB, 1)
        PeakWorkingSetMiB = [Math]::Round($Process.PeakWorkingSet64 / 1MB, 1)
        PeakPagefileMiB   = [Math]::Round($Process.PeakPagedMemorySize64 / 1MB, 1)
    }
}
function Format-State {
    param($State, [string[]]$Keys)
    return (($Keys | ForEach-Object { "$_=$($State[$_])" }) -join ' ')
}
function Read-PngHeader {
    param([string]$Path)
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $buf = New-Object byte[] 33
        $n = $fs.Read($buf, 0, 33)
        if ($n -lt 29) { return $null }
        if ([BitConverter]::ToString($buf, 0, 8) -ne '89-50-4E-47-0D-0A-1A-0A') { return $null }
        if ([Text.Encoding]::ASCII.GetString($buf, 12, 4) -ne 'IHDR') { return $null }
        $w = ([long]$buf[16] -shl 24) -bor ([long]$buf[17] -shl 16) -bor ([long]$buf[18] -shl 8) -bor [long]$buf[19]
        $h = ([long]$buf[20] -shl 24) -bor ([long]$buf[21] -shl 16) -bor ([long]$buf[22] -shl 8) -bor [long]$buf[23]
        return [pscustomobject]@{ Width = $w; Height = $h; BitDepth = [int]$buf[24]; ColorType = [int]$buf[25] }
    } finally { $fs.Dispose() }
}

$origLocal = $env:LOCALAPPDATA
$proc = $null
try {
    Emit '=== M5 大图预算验收（20000x20000）==='
    Emit ("time={0} build={1} exe={2} size={3} maxMemoryMiB={4}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $Configuration, $exe, $Size, $MaxMemoryMiB)

    # 清理旧文件/旧运行目录（仅限 out\large 与本轮样本）。
    $auto = Join-Path $outRoot 'auto-large'
    $local = Join-Path $outRoot 'local-large'
    $switchDir = Join-Path $outRoot 'switch-small'
    Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 250
    foreach ($p in @($auto, $local, $switchDir)) { Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue }
    Get-ChildItem -LiteralPath $outRoot -Filter 'large_*.png' -File -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    if ($Image) { $imagePath = [System.IO.Path]::GetFullPath($Image) } else { $imagePath = Join-Path $outRoot "large_$Size.png" }
    Remove-Item -LiteralPath $imagePath -Force -ErrorAction SilentlyContinue
    $script:ImgName = Split-Path -Leaf $imagePath

    # 1) 生成大图
    $python = Get-Command python -ErrorAction SilentlyContinue
    if (-not $python) { $python = Get-Command py -ErrorAction SilentlyContinue }
    if (-not $python) { throw '未找到 Python（生成大图样本需要 python 或 py）' }
    $gen = Join-Path $PSScriptRoot 'make_large_image.py'
    $genSw = [System.Diagnostics.Stopwatch]::StartNew()
    $genOut = & $python.Source $gen --width $Size --height $Size --output $imagePath 2>&1
    $genExit = $LASTEXITCODE
    $genSw.Stop()
    foreach ($line in @($genOut)) { Emit "  gen: $line" }
    Emit ("  gen_elapsed_ms={0}" -f [Math]::Round($genSw.Elapsed.TotalMilliseconds, 1))
    if ($genExit -ne 0) { throw "生成大图失败（exit $genExit）" }
    $hdr = Read-PngHeader $imagePath
    $fileInfo = Get-Item -LiteralPath $imagePath
    Emit ("  image={0} bytes={1} header={2}" -f $imagePath, $fileInfo.Length, $(if ($hdr) { "$($hdr.Width)x$($hdr.Height) bitDepth=$($hdr.BitDepth) colorType=$($hdr.ColorType)" } else { 'invalid' }))
    Check ($null -ne $hdr -and $hdr.Width -eq $Size -and $hdr.Height -eq $Size -and $hdr.BitDepth -eq 8 -and $hdr.ColorType -eq 0) "生成合法 8-bit 灰度 PNG，尺寸 $($Size)x$($Size)" "header=$($hdr.Width)x$($hdr.Height) bytes=$($fileInfo.Length)"

    # 小图夹具目录：切图时只枚举 1 个文件，避免无关目录扫描干扰。
    New-Item -ItemType Directory -Force -Path $switchDir | Out-Null
    $smallImg = Join-Path $switchDir 'IMG_2.png'
    Copy-Item -LiteralPath (Join-Path $root 'tests\fixtures\IMG_2.png') -Destination $smallImg -Force

    # 2) 启动 Release 应用（--quick --open large.png --no-storage），等 Fit 首帧
    $waitMs = $TimeoutSec * 1000
    $proc = Start-ShijingApp -Exe $exe -Arguments @('--quick', '--open', $imagePath, '--no-storage') -LocalAppData $local -AutomationDir $auto
    Emit ("  app_pid={0}" -f $proc.Id)
    $fitSw = [System.Diagnostics.Stopwatch]::StartNew()
    $fit = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq $script:ImgName -and $s.loadingTarget -eq '0' -and $s.errorContext -eq '0' -and $s.rendererFailed -eq '0' } -TimeoutMs $waitMs -Label '大图 Fit 首帧'
    $fitSw.Stop()
    Emit ("  fit_wait_ms={0}" -f [Math]::Round($fitSw.Elapsed.TotalMilliseconds, 1))
    Emit ('  fit_state: ' + (Format-State $fit @('hasFrame','presentedName','sourceW','sourceH','frameW','frameH','frameLimitedPreview','scale','fitMode','rendererFailed','rendererFrames','rendererDrawMs','rendererPresentMs','gpuBytes','currentFrameBytes')))
    $memFit = Get-ProcMem $proc
    Emit ("  fit_mem: privateMiB={0} workingSetMiB={1} peakWorkingSetMiB={2} peakPagefileMiB={3}" -f $memFit.PrivateMiB, $memFit.WorkingSetMiB, $memFit.PeakWorkingSetMiB, $memFit.PeakPagefileMiB)
    Check ($fit.hasFrame -eq '1' -and $fit.presentedName -eq $script:ImgName) '大图 Fit 首帧已呈现' "hasFrame=$($fit.hasFrame) presentedName=$($fit.presentedName)"
    Check ($fit.sourceW -eq "$Size" -and $fit.sourceH -eq "$Size") "Fit 状态源尺寸为 $($Size)x$($Size)" "source=$($fit.sourceW)x$($fit.sourceH)"
    Check ($fit.frameLimitedPreview -eq '0') 'Fit 帧未降级（frameLimitedPreview=0）' "frameLimitedPreview=$($fit.frameLimitedPreview)"
    Check ($null -ne $fit.scale -and $fit.fitMode -eq '1' -and [double]$fit.scale -lt 0.5) 'Fit 视图缩放较小（fitMode=1、scale<0.5）' "fitMode=$($fit.fitMode) scale=$($fit.scale)"
    Check ($fit.rendererFailed -eq '0' -and $fit.hasFrame -eq '1' -and $fit.rendererAttached -eq '1') 'Fit 状态渲染器正常（rendererFailed=0、rendererAttached=1）' "rendererFailed=$($fit.rendererFailed) attached=$($fit.rendererAttached)"
    Check (([long]$fit.frameW * [long]$fit.frameH) -lt $script:MaxDetailPixels -and [long]$fit.frameW -lt $Size -and [long]$fit.frameW -gt 0) 'Fit 解码帧远小于原图' "frame=$($fit.frameW)x$($fit.frameH)"

    # 3) zoom 100 -> NeedsDetailNow -> Detail 预算降级（128MiB/4 ≈ 33.5M 像素）
    $zoomSw = [System.Diagnostics.Stopwatch]::StartNew()
    $zoomAck = Send-AutoCommand -Command 'zoom 100' -TimeoutMs 15000
    Check ($zoomAck.Ok) 'zoom 100 命令执行成功' "message=$($zoomAck.Message)"
    $detail = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.frameLimitedPreview -eq '1' -and $s.loadingDetail -eq '0' -and $s.loadingTarget -eq '0' -and $s.rendererFailed -eq '0' -and $s.errorContext -eq '0' -and $s.presentedName -eq $script:ImgName -and ([long]$s.frameW * [long]$s.frameH) -le $script:MaxDetailPixels -and [long]$s.frameW -ge 3000 } -TimeoutMs $waitMs -Label '大图 Detail 受限预览'
    $zoomSw.Stop()
    Emit ("  detail_wait_ms={0}" -f [Math]::Round($zoomSw.Elapsed.TotalMilliseconds, 1))
    Emit ('  detail_state: ' + (Format-State $detail @('hasFrame','presentedName','selectedName','sourceW','sourceH','frameW','frameH','frameLimitedPreview','currentFrameBytes','gpuBytes','loadingDetail','loadingTarget','rendererFailed','rendererFrames','rendererDrawMs','rendererPresentMs','errorContext','detailFailed')))
    $memDetail = Get-ProcMem $proc
    Emit ("  detail_mem: privateMiB={0} workingSetMiB={1} peakWorkingSetMiB={2} peakPagefileMiB={3}" -f $memDetail.PrivateMiB, $memDetail.WorkingSetMiB, $memDetail.PeakWorkingSetMiB, $memDetail.PeakPagefileMiB)
    $fw = [long]$detail.frameW
    $fh = [long]$detail.frameH
    Check ($detail.frameLimitedPreview -eq '1') 'zoom 100 触发 Detail 预算降级（frameLimitedPreview=1）' "frameLimitedPreview=$($detail.frameLimitedPreview)"
    Check ($fw -ge 3000 -and $fh -ge 3000) "Detail 帧尺寸足够大（$($fw)x$($fh)，宽高均 ≥3000）" "frame=$($fw)x$($fh)"
    Check (($fw * $fh) -le $script:MaxDetailPixels) "Detail 输出像素 ≤ 33.6M（$($fw * $fh)）" "pixels=$($fw * $fh)"
    Check ($detail.sourceW -eq "$Size" -and $detail.sourceH -eq "$Size") "Detail 帧保留源尺寸 $($Size)x$($Size)" "source=$($detail.sourceW)x$($detail.sourceH)"
    Check ([long]$detail.currentFrameBytes -gt 0 -and [long]$detail.currentFrameBytes -le 134217728) 'Detail 帧缓冲 ≤128MiB' "currentFrameBytes=$($detail.currentFrameBytes)"
    Check ([long]$detail.gpuBytes -gt 0 -and [long]$detail.gpuBytes -le 134217728) 'Detail GPU 上传字节 ≤128MiB' "gpuBytes=$($detail.gpuBytes)"
    Check ($detail.rendererFailed -eq '0' -and $detail.hasFrame -eq '1' -and $detail.loadingDetail -eq '0' -and $detail.errorContext -eq '0') 'Detail 后渲染正常、无错误态' "rendererFailed=$($detail.rendererFailed) hasFrame=$($detail.hasFrame) loadingDetail=$($detail.loadingDetail) errorContext=$($detail.errorContext)"
    Check ($detail.presentedName -eq $script:ImgName -and $detail.selectedName -eq $script:ImgName) 'Detail 后当前图仍为大图' "presented=$($detail.presentedName) selected=$($detail.selectedName)"
    Check ($memDetail.PrivateMiB -le $MaxMemoryMiB -and $memDetail.WorkingSetMiB -le $MaxMemoryMiB -and $memDetail.PeakWorkingSetMiB -le $MaxMemoryMiB) "Detail 内存受控（Private=$($memDetail.PrivateMiB)MiB WS=$($memDetail.WorkingSetMiB)MiB PeakWS=$($memDetail.PeakWorkingSetMiB)MiB 上限=$($MaxMemoryMiB)MiB）" "private=$($memDetail.PrivateMiB) workingSet=$($memDetail.WorkingSetMiB) peakWS=$($memDetail.PeakWorkingSetMiB)"

    # 4) 持续滚轮缩放（Detail 帧保持）
    $wheelOk = $true
    foreach ($cmd in @('wheel 120 400 300', 'wheel -240 400 300', 'wheel 120 400 300')) {
        $r = Send-AutoCommand -Command $cmd -TimeoutMs 15000
        if (-not $r.Ok) { $wheelOk = $false; Emit "  wheel_fail: $cmd -> $($r.Message)" }
        Start-Sleep -Milliseconds 120
    }
    $afterWheel = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.rendererFailed -eq '0' -and $s.presentedName -eq $script:ImgName -and $s.errorContext -eq '0' } -TimeoutMs 15000 -Label 'wheel 后状态'
    Emit ('  after_wheel: ' + (Format-State $afterWheel @('hasFrame','frameW','frameH','frameLimitedPreview','scale','rendererFailed','rendererFrames','rendererDrawMs','rendererPresentMs','gpuBytes')))
    Check ($wheelOk -and $afterWheel.hasFrame -eq '1' -and $afterWheel.rendererFailed -eq '0' -and $afterWheel.presentedName -eq $script:ImgName) 'Detail 后连续滚轮缩放不崩溃、帧保持' "hasFrame=$($afterWheel.hasFrame) rendererFailed=$($afterWheel.rendererFailed)"

    # 5) 回到 Fit
    $fitAck = Send-AutoCommand -Command 'zoom_fit' -TimeoutMs 15000
    $afterFit = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.rendererFailed -eq '0' -and $s.presentedName -eq $script:ImgName -and $s.errorContext -eq '0' -and $s.fitMode -eq '1' } -TimeoutMs 15000 -Label 'zoom_fit 后状态'
    Emit ('  after_zoom_fit: ' + (Format-State $afterFit @('hasFrame','frameW','frameH','frameLimitedPreview','scale','fitMode','rendererFailed','rendererFrames')))
    Check ($fitAck.Ok -and $afterFit.fitMode -eq '1' -and $afterFit.hasFrame -eq '1' -and $afterFit.rendererFailed -eq '0') 'Detail 后回到 Fit 不崩溃' "fitMode=$($afterFit.fitMode) hasFrame=$($afterFit.hasFrame) rendererFailed=$($afterFit.rendererFailed)"

    # 6) 切到小图再切回大图
    $openSmall = Send-AutoCommand -Command ('open_file ' + $smallImg) -TimeoutMs 15000
    $smallState = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.loadingTarget -eq '0' -and $s.rendererFailed -eq '0' -and $s.errorContext -eq '0' } -TimeoutMs 20000 -Label '切到小图'
    Emit ('  switch_small: ' + (Format-State $smallState @('hasFrame','presentedName','sourceW','sourceH','frameW','frameH','rendererFailed')))
    Check ($openSmall.Ok -and $smallState.presentedName -eq 'IMG_2.png' -and $smallState.hasFrame -eq '1' -and $smallState.rendererFailed -eq '0') '从 20000x20000 大图切到小图正常' "presented=$($smallState.presentedName) hasFrame=$($smallState.hasFrame)"
    $openLarge = Send-AutoCommand -Command ('open_file ' + $imagePath) -TimeoutMs 15000
    $back = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq $script:ImgName -and $s.loadingTarget -eq '0' -and $s.rendererFailed -eq '0' -and $s.errorContext -eq '0' } -TimeoutMs $waitMs -Label '切回大图'
    Emit ('  switch_back: ' + (Format-State $back @('hasFrame','presentedName','sourceW','sourceH','frameW','frameH','frameLimitedPreview','rendererFailed')))
    Check ($openLarge.Ok -and $back.presentedName -eq $script:ImgName -and $back.hasFrame -eq '1' -and $back.rendererFailed -eq '0' -and $back.sourceW -eq "$Size") '切回大图正常（Fit 首帧）' "presented=$($back.presentedName) sourceW=$($back.sourceW)"

    # 7) 收尾：进程存活、渲染正常、内存仍受控
    $final = Get-AutomationState
    $memFinal = Get-ProcMem $proc
    Emit ('  final_state: ' + (Format-State $final @('hasFrame','presentedName','sourceW','sourceH','frameW','frameH','frameLimitedPreview','rendererFailed','rendererFrames','gpuBytes')))
    Emit ("  final_mem: privateMiB={0} workingSetMiB={1} peakWorkingSetMiB={2} peakPagefileMiB={3}" -f $memFinal.PrivateMiB, $memFinal.WorkingSetMiB, $memFinal.PeakWorkingSetMiB, $memFinal.PeakPagefileMiB)
    $alive = -not $proc.HasExited
    Check ($alive -and $final.hasFrame -eq '1' -and $final.rendererFailed -eq '0' -and $memFinal.PrivateMiB -le $MaxMemoryMiB -and $memFinal.PeakWorkingSetMiB -le $MaxMemoryMiB) '全流程后进程存活、渲染正常、内存受控' "alive=$alive private=$($memFinal.PrivateMiB)MiB peakWS=$($memFinal.PeakWorkingSetMiB)MiB"
} catch {
    $script:Fail++
    $script:Failed.Add("异常：$($_.Exception.Message)")
    Emit "  [FAIL] 异常：$($_.Exception.Message)"
} finally {
    if ($proc) { try { Close-ShijingApp $proc } catch {} }
    $env:LOCALAPPDATA = $origLocal
    try { Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {}
}
Emit ''
Emit ("M5 大图预算验收：通过 {0} 项，失败 {1} 项" -f $script:Pass, $script:Fail)
if ($script:Fail -gt 0) { $script:Failed | ForEach-Object { Emit "  - $_" } }
Emit ("log={0}" -f $logPath)
Save-Report
if ($script:Fail -gt 0) { exit 1 }
exit 0
