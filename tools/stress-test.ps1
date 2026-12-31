# 拾景 · 万张目录压测（不纳入 tools\ui-test.ps1，默认不影响常规 UI 回归速度）。
# 生成/复用 out\stress\10k 下 10000 个极小有效 PNG，启动 Release 应用测量：
#   枚举完成、首帧/网格首屏（外部可观测 + 应用内）、滚动到中部/底部、可见单元、缩略图在途/缓存、内存、原文件只读。
# 结果写入 out\stress\stress-results.csv 与 out\stress\stress-summary.txt。原始数据只在本机 out\ 下，不入库。
[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [string]$App = '',
    [int]$Count = 10000,
    [int]$Runs = 20,
    [string]$SourceImage = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App（请先运行 tools\build.ps1 -Configuration $Configuration）" }
if (-not $SourceImage) { $SourceImage = Join-Path $root 'tests\fixtures\stripes_1px.png' }
if (-not (Test-Path -LiteralPath $SourceImage)) { throw "未找到源图片：$SourceImage" }
. (Join-Path $PSScriptRoot 'automation-common.ps1')
$outDir = Join-Path $root 'out\stress'
$dataDir = Join-Path $outDir '10k'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

# ---------- 生成/复用数据 ----------
$existing = @(Get-ChildItem -LiteralPath $dataDir -Filter 'img_*.png' -ErrorAction SilentlyContinue)
if ($existing.Count -ne $Count) {
    Remove-Item -LiteralPath $dataDir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
    $srcBytes = [System.IO.File]::ReadAllBytes($SourceImage)
    for ($i = 1; $i -le $Count; $i++) { [System.IO.File]::WriteAllBytes((Join-Path $dataDir ('img_{0:d5}.png' -f $i)), $srcBytes) }
    Write-Host "[stress] generated $Count PNGs ($($srcBytes.Length) bytes each) in $dataDir"
} else {
    Write-Host "[stress] reusing $Count PNGs in $dataDir"
}
$dataBytes = (Get-ChildItem -LiteralPath $dataDir -Filter 'img_*.png' | Measure-Object -Property Length -Sum).Sum

# 抽样原文件只读校验（首/尾 + 等距 10 个）
$samplePaths = @()
$step = [Math]::Max(1, [int]($Count / 10))
for ($i = 1; $i -le $Count; $i += $step) { $samplePaths += (Join-Path $dataDir ('img_{0:d5}.png' -f $i)) }
$lastPath = Join-Path $dataDir ('img_{0:d5}.png' -f $Count)
if ($samplePaths -notcontains $lastPath) { $samplePaths += $lastPath }
$sampleBefore = @{}
foreach ($p in $samplePaths) {
    $fi = Get-Item -LiteralPath $p
    $sampleBefore[$p] = @((Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash, $fi.LastWriteTimeUtc.Ticks, $fi.Length)
}

function Get-ProcessMemory {
    param($Process)
    $Process.Refresh()
    return [pscustomobject]@{
        WorkingSetMiB = [Math]::Round($Process.WorkingSet64 / 1MB, 1)
        PrivateMiB = [Math]::Round($Process.PrivateMemorySize64 / 1MB, 1)
        PeakWorkingSetMiB = [Math]::Round($Process.PeakWorkingSet64 / 1MB, 1)
    }
}

$rows = New-Object System.Collections.Generic.List[object]
for ($run = 1; $run -le $Runs; $run++) {
    $local = Join-Path $outDir "local-run$run"
    Remove-Item -LiteralPath $local -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $local | Out-Null
    $auto = Join-Path $outDir "auto-run$run"
    Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 250
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $proc = Start-ShijingApp -Exe $App -Arguments @('--dir', $dataDir) -LocalAppData $local -AutomationDir $auto -StartDelayMs 60
    try {
        $enum = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq "$Count" } -TimeoutMs 40000 -Label "stress enum run$run"
        $enumMs = $sw.Elapsed.TotalMilliseconds
        $first = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq "$Count" -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.grid -eq '1' } -TimeoutMs 40000 -Label "stress first frame run$run"
        $firstMs = $sw.Elapsed.TotalMilliseconds
        Start-Sleep -Milliseconds 450
        $s0 = Get-AutomationState
        $mem0 = Get-ProcessMemory $proc
        $maxOff = [double]$s0.gridMaxOffset
        $midTarget = [Math]::Round($maxOff / 2.0, 1)
        $swMid = [System.Diagnostics.Stopwatch]::StartNew()
        $null = Send-AutoCommand -Command "grid_scroll_to $midTarget" -TimeoutMs 15000
        $midState = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.gridVerticalOffset - $midTarget) -le 2.0 -and [int]$s.gridVisibleCells -gt 0 } -TimeoutMs 15000 -Label "stress mid scroll run$run"
        $midMs = $swMid.Elapsed.TotalMilliseconds
        Start-Sleep -Milliseconds 200
        $swBot = [System.Diagnostics.Stopwatch]::StartNew()
        $null = Send-AutoCommand -Command 'grid_scroll_to 999999' -TimeoutMs 15000
        $botState = Wait-AutomationState -Condition { param($s) [Math]::Abs([double]$s.gridVerticalOffset - [double]$s.gridMaxOffset) -le 2.0 -and [int]$s.gridVisibleCells -gt 0 } -TimeoutMs 15000 -Label "stress bottom scroll run$run"
        $botMs = $swBot.Elapsed.TotalMilliseconds
        $maxThumbPending = 0; $maxDecodePending = 0; $maxVisible = 0
        for ($k = 0; $k -lt 10; $k++) {
            $st = Get-AutomationState
            $maxThumbPending = [Math]::Max($maxThumbPending, [int]$st.thumbPendingCount)
            $maxDecodePending = [Math]::Max($maxDecodePending, [int]$st.decodePending)
            $maxVisible = [Math]::Max($maxVisible, [int]$st.gridVisibleCells)
            Start-Sleep -Milliseconds 120
        }
        $deadline = (Get-Date).AddSeconds(8)
        do {
            $settle = Get-AutomationState
            if ($settle.thumbPendingCount -eq '0' -and $settle.decodePending -eq '0') { break }
            Start-Sleep -Milliseconds 150
        } while ((Get-Date) -lt $deadline)
        $after = Get-AutomationState
        $mem = Get-ProcessMemory $proc
        $row = [pscustomobject]@{
            Run = $run
            Files = $Count
            EnumExternalMs = [Math]::Round($enumMs, 1)
            FirstScreenExternalMs = [Math]::Round($firstMs, 1)
            InAppEnumCompleteMs = $enum.enumCompleteMs
            InAppFirstFrameMs = $first.firstFrameAfterOpenMs
            ScrollMiddleMs = [Math]::Round($midMs, 1)
            ScrollBottomMs = [Math]::Round($botMs, 1)
            GridColumns = $after.gridColumns
            GridVisibleCells = $after.gridVisibleCells
            GridVisibleCellsMax = $maxVisible
            GridCellPool = $after.gridCellCount
            ThumbCacheCount = $after.thumbCacheCount
            ThumbPendingMax = $maxThumbPending
            DecodePendingMax = $maxDecodePending
            DecodeCompleted = $after.decodeCompleted
            FrameCacheBytes = $after.frameCacheBytes
            WorkingSetMiBAtEnd = $mem.WorkingSetMiB
            PrivateMiBAtEnd = $mem.PrivateMiB
            PeakWorkingSetMiB = $mem.PeakWorkingSetMiB
            RootWidthDip = $after.rootWidthDip
            ViewportW = $after.viewportW
            ViewportH = $after.viewportH
            SidebarWidthDip = $after.sidebarWidth
            CompScaleX = $after.compScaleX
            EnumEntries = $enum.entries
            UsedSidebar = $after.sidebarOpen
            DataBytes = $dataBytes
        }
        $rows.Add($row)
        Write-Host ("[stress] run {0}: enum {1} ms, first-screen {2} ms (in-app enum {3} / first {4} ms), scroll mid {5} / bottom {6} ms, visible {7} (max {8}), pool {9}, thumb cache {10}, pending max {11}, private {12} MiB, ws {13} MiB" -f $run, $row.EnumExternalMs, $row.FirstScreenExternalMs, $row.InAppEnumCompleteMs, $row.InAppFirstFrameMs, $row.ScrollMiddleMs, $row.ScrollBottomMs, $row.GridVisibleCells, $row.GridVisibleCellsMax, $row.GridCellPool, $row.ThumbCacheCount, $row.ThumbPendingMax, $row.PrivateMiBAtEnd, $row.WorkingSetMiBAtEnd)
    } finally {
        Close-ShijingApp $proc
    }
}

# ---------- 原文件只读校验 ----------
$readOnlyOk = $true; $readOnlyChecked = 0
foreach ($p in $samplePaths) {
    $fi = Get-Item -LiteralPath $p
    $h = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash
    $before = $sampleBefore[$p]
    $readOnlyChecked++
    if ($h -ne $before[0] -or $fi.LastWriteTimeUtc.Ticks -ne $before[1] -or $fi.Length -ne $before[2]) { $readOnlyOk = $false }
}

function Get-Percentile {
    param([double[]]$Values, [double]$P)
    if (-not $Values -or $Values.Count -eq 0) { return 0 }
    $sorted = $Values | Sort-Object
    $idx = [Math]::Min($sorted.Count - 1, [Math]::Max(0, [int][Math]::Ceiling($P * $sorted.Count) - 1))
    return [Math]::Round($sorted[$idx], 1)
}
$enumVals = @($rows | ForEach-Object { [double]$_.EnumExternalMs })
$firstVals = @($rows | ForEach-Object { [double]$_.FirstScreenExternalMs })
$inAppEnumVals = @($rows | ForEach-Object { [double]$_.InAppEnumCompleteMs })
$inAppFirstVals = @($rows | ForEach-Object { [double]$_.InAppFirstFrameMs })
$midVals = @($rows | ForEach-Object { [double]$_.ScrollMiddleMs })
$botVals = @($rows | ForEach-Object { [double]$_.ScrollBottomMs })
$summary = New-Object System.Collections.Generic.List[string]
$summary.Add('拾景 · 万张目录压测结果')
$summary.Add("时间：$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')")
$summary.Add("构建：$Configuration x64；数据集：$dataDir（$Count 个 PNG，共 $dataBytes 字节）；运行次数：$Runs")
$summary.Add("口径：外部毫秒从 Start-Process 到自动化 state 读到目标状态（含 60ms 自动化轮询与 WinUI 启动）；应用内毫秒为 OnLoaded→枚举完成 / 首帧提交（steady_clock），不含进程启动。")
$summary.Add('')
$summary.Add('| 指标 | 样本数 | P50 (ms) | P95 (ms) | 最大 (ms) |')
$summary.Add('| --- | ---: | ---: | ---: | ---: |')
$summary.Add("| 枚举完成（外部，entries=$Count） | $($enumVals.Count) | $(Get-Percentile $enumVals 0.5) | $(Get-Percentile $enumVals 0.95) | $(($enumVals | Measure-Object -Maximum).Maximum) |")
$summary.Add("| 首帧/网格首屏可观测（外部） | $($firstVals.Count) | $(Get-Percentile $firstVals 0.5) | $(Get-Percentile $firstVals 0.95) | $(($firstVals | Measure-Object -Maximum).Maximum) |")
$summary.Add("| 应用内枚举完成 | $($inAppEnumVals.Count) | $(Get-Percentile $inAppEnumVals 0.5) | $(Get-Percentile $inAppEnumVals 0.95) | $(($inAppEnumVals | Measure-Object -Maximum).Maximum) |")
$summary.Add("| 应用内首帧提交 | $($inAppFirstVals.Count) | $(Get-Percentile $inAppFirstVals 0.5) | $(Get-Percentile $inAppFirstVals 0.95) | $(($inAppFirstVals | Measure-Object -Maximum).Maximum) |")
$summary.Add("| 滚动到中部响应（命令往返+状态） | $($midVals.Count) | $(Get-Percentile $midVals 0.5) | $(Get-Percentile $midVals 0.95) | $(($midVals | Measure-Object -Maximum).Maximum) |")
$summary.Add("| 滚动到底部响应（命令往返+状态） | $($botVals.Count) | $(Get-Percentile $botVals 0.5) | $(Get-Percentile $botVals 0.95) | $(($botVals | Measure-Object -Maximum).Maximum) |")
$summary.Add('')
$summary.Add('每轮实测（完整字段见 stress-results.csv）：')
foreach ($row in $rows) {
    $summary.Add(("- run{0}: enum={1}ms first={2}ms inAppEnum={3}ms inAppFirst={4}ms scrollMid={5}ms scrollBottom={6}ms visible={7}(max {8}) pool={9} thumbCache={10} thumbPendingMax={11} decodePendingMax={12} private={13}MiB ws={14}MiB peak={15}MiB gridColumns={16} sidebarDip={17}" -f $row.Run, $row.EnumExternalMs, $row.FirstScreenExternalMs, $row.InAppEnumCompleteMs, $row.InAppFirstFrameMs, $row.ScrollMiddleMs, $row.ScrollBottomMs, $row.GridVisibleCells, $row.GridVisibleCellsMax, $row.GridCellPool, $row.ThumbCacheCount, $row.ThumbPendingMax, $row.DecodePendingMax, $row.PrivateMiBAtEnd, $row.WorkingSetMiBAtEnd, $row.PeakWorkingSetMiB, $row.GridColumns, $row.SidebarWidthDip))
}
$summary.Add('')
$summary.Add("目标对照：万张首屏 P95 ≤ 1000 ms —— 外部可观测 P95 = $(Get-Percentile $firstVals 0.95) ms（$(if ((Get-Percentile $firstVals 0.95) -le 1000) { '达标' } else { '未达，主因见下' })）；应用内首帧提交 P95 = $(Get-Percentile $inAppFirstVals 0.95) ms。")
$summary.Add("可见单元有界：最大 $((($rows | ForEach-Object { [int]$_.GridVisibleCellsMax }) | Measure-Object -Maximum).Maximum)，单元格池（复用池）最大 $((($rows | ForEach-Object { [int]$_.GridCellPool }) | Measure-Object -Maximum).Maximum)；缩略图缓存上限 260，在途最大 $((($rows | ForEach-Object { [int]$_.ThumbPendingMax }) | Measure-Object -Maximum).Maximum)。")
$summary.Add("原文件只读抽样：$readOnlyChecked 个文件 SHA-256 / mtime / 长度前后一致 = $readOnlyOk。")
$summary.Add('说明：“外部可观测”包含 WinUI 3 / Windows App Runtime 进程启动与自动化通道建立（既有 ColdOpen 基线外部首帧 P95 已约 0.9 s），不是屏幕可见耗时；“应用内”从 OnLoaded 开始计，不含进程启动。锁屏/虚拟显示环境下的数字不能替代解锁物理桌面的用户可见延迟。')
$summaryText = $summary -join "`n"
Set-Content -LiteralPath (Join-Path $outDir 'stress-summary.txt') -Value $summaryText -Encoding UTF8
$rows | Export-Csv -LiteralPath (Join-Path $outDir 'stress-results.csv') -Encoding UTF8
Write-Host ''
Write-Host $summaryText
if (-not $readOnlyOk) { Write-Host '[stress] 原文件只读校验失败！' -ForegroundColor Red; exit 2 }
exit 0
