[CmdletBinding()]
param(
    [ValidateSet('WarmSwitch','ColdOpen','FastFlip')][string]$Scenario = 'WarmSwitch',
    [ValidateRange(1, 1000)][int]$Samples = 100,
    [ValidateSet('Debug','Release')][string]$Configuration = 'Debug',
    [string]$App = '',
    [string]$Csv = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App（请先运行 tools\build.ps1）" }
. (Join-Path $PSScriptRoot 'automation-common.ps1')
$benchData = Join-Path $root 'tests\benchdata'
$imgA = Join-Path $benchData 'bench_A.jpg'
$imgB = Join-Path $benchData 'bench_B.jpg'
if (-not (Test-Path -LiteralPath $imgA) -or -not (Test-Path -LiteralPath $imgB)) { throw '缺少 tests/benchdata/bench_A.jpg / bench_B.jpg；可运行 tools/make_benchdata.py 生成。' }
$outDir = Join-Path $root 'out\bench'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$runId = (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + $Scenario
if (-not $Csv) { $Csv = Join-Path $outDir ("$Scenario.csv") }
$gpu = 'unknown'
try { $gpu = (Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Name) } catch {}
$os = [System.Environment]::OSVersion.VersionString
$dpiText = '100%'
$script:OrigLocal = $env:LOCALAPPDATA
$rows = New-Object System.Collections.Generic.List[object]
$inappValues = New-Object System.Collections.Generic.List[double]
$wallValues = New-Object System.Collections.Generic.List[double]
$cacheHits = 0; $errorCount = 0

function Get-P95([double[]]$Values) {
    if (-not $Values -or $Values.Count -eq 0) { return $null }
    $sorted = $Values | Sort-Object
    $idx = [Math]::Ceiling(0.95 * $sorted.Count) - 1
    return $sorted[[Math]::Min([int]$idx, $sorted.Count - 1)]
}
function Get-P50([double[]]$Values) {
    if (-not $Values -or $Values.Count -eq 0) { return $null }
    $sorted = $Values | Sort-Object
    $idx = [Math]::Ceiling(0.50 * $sorted.Count) - 1
    return $sorted[[Math]::Min([int]$idx, $sorted.Count - 1)]
}
function Add-Row {
    param([hashtable]$Fields)
    $rows.Add([pscustomobject][ordered]@{
        run_id = $runId; scenario = $Fields.scenario; sample = $Fields.sample; build = $Configuration; os = $os; gpu = $gpu;
        dpi = $dpiText; format = 'JPEG'; pixels = '4000x3000'; cache_hit = $Fields.cache_hit;
        first_submit_ms = $Fields.first_submit_ms; first_visible_ms = ''; fit_visible_ms = $Fields.fit_visible_ms;
        peak_private_mib = ''; result = $Fields.result; wall_ms = $Fields.wall_ms; decode_ms = $Fields.decode_ms; draw_ms = $Fields.draw_ms; present_ms = $Fields.present_ms;
        private_mib_at_sample = $Fields.private_mib; peak_working_set_mib = $Fields.working_set; wrong_frame = $Fields.wrong_frame; notes = $Fields.notes
    })
}

Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 250

try {
if ($Scenario -eq 'WarmSwitch') {
    $local = Join-Path $outDir 'local-warm'; New-Item -ItemType Directory -Force -Path $local | Out-Null
    $auto = Join-Path $outDir 'auto-warm'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--browser','--open',$imgA,'--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.hasFrame -eq '1' -and $s.loadingTarget -eq '0' -and $s.prefetchInFlight -eq '0' } -TimeoutMs 15000 -Label 'WarmSwitch ready'
        $dpiText = "$([Math]::Round(100 * [double]$ready.compScaleX))%"
        for ($i = 0; $i -lt $Samples; $i++) {
            $script:BenchTarget = ($i + 1) % 2
            $script:BenchWant = if ($script:BenchTarget -eq 1) { 'bench_B.jpg' } else { 'bench_A.jpg' }
            $sw = [System.Diagnostics.Stopwatch]::StartNew()
            $r = Send-AutoCommand -Command "select $($script:BenchTarget)" -TimeoutMs 10000
            $st = Wait-AutomationState -Condition { param($s) $s.loadingTarget -eq '0' -and $s.selectedIndex -eq $script:BenchTarget -and $s.presentedIndex -eq $script:BenchTarget -and $s.presentedName -eq $script:BenchWant -and $s.hasFrame -eq '1' -and $s.errorContext -eq '0' } -TimeoutMs 10000 -Label "WarmSwitch sample $i"
            $sw.Stop()
            $inapp = [double]$st.lastPresentLatencyMs
            if ($inapp -lt 0) { $inapp = 0 }
            $wall = $sw.Elapsed.TotalMilliseconds
            $hit = ($st.lastPresentCacheHit -eq '1')
            if ($hit) { $cacheHits++ }
            $ok = ($st.presentedName -eq $script:BenchWant -and $st.selectedName -eq $script:BenchWant)
            if (-not $ok) { $errorCount++ }
            $inappValues.Add($inapp); $wallValues.Add($wall)
            $privateMiB = [Math]::Round($proc.PrivateMemorySize64 / 1MB, 1)
            $wsMiB = ''; try { $wsMiB = [Math]::Round($proc.PeakWorkingSet64 / 1MB, 1) } catch {}
            Add-Row @{ scenario = 'WarmSwitch'; sample = $i; cache_hit = $(if($hit){1}else{0}); first_submit_ms = [Math]::Round($inapp,3); fit_visible_ms = ''; result = $(if($ok){'ok'}else{'error'}); wall_ms = [Math]::Round($wall,3); decode_ms = $st.frameDecodeMs; draw_ms = $st.rendererDrawMs; present_ms = $st.rendererPresentMs; private_mib = $privateMiB; working_set = $wsMiB; wrong_frame = $(if($ok){0}else{1}); notes = "$($script:BenchTarget)->$($st.presentedName)" }
            try { $null = Wait-AutomationState -Condition { param($s) $s.prefetchInFlight -eq '0' } -TimeoutMs 3000 -Label 'prefetch settle' } catch { Write-Host '  [warn] prefetch settle timeout' -ForegroundColor Yellow }
        }
    } finally { Close-ShijingApp $proc }
}
elseif ($Scenario -eq 'ColdOpen') {
    for ($i = 0; $i -lt $Samples; $i++) {
        $local = Join-Path $outDir ('local-cold-' + $i); New-Item -ItemType Directory -Force -Path $local | Out-Null
        $auto = Join-Path $outDir ('auto-cold-' + $i)
        Remove-Item -LiteralPath $auto -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $auto | Out-Null
        $env:LOCALAPPDATA = $local; Set-AutomationDir $auto
        $argLine = @('--open', (Quote-Arg $imgA), '--quick', '--no-storage', '--automation', (Quote-Arg $auto)) -join ' '
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $proc = Start-Process -FilePath $App -ArgumentList $argLine -PassThru
        try {
            $st = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq 'bench_A.jpg' -and $s.loadingTarget -eq '0' -and $s.errorContext -eq '0' } -TimeoutMs 15000 -Label "ColdOpen sample $i"
            $sw.Stop()
            $wall = $sw.Elapsed.TotalMilliseconds
            $inapp = [double]$st.lastPresentLatencyMs
            if ($inapp -lt 0) { $inapp = 0 }
            $dpiText = "$([Math]::Round(100 * [double]$st.compScaleX))%"
            $inappValues.Add($inapp); $wallValues.Add($wall)
            $ok = ($st.presentedName -eq 'bench_A.jpg' -and $st.hasFrame -eq '1')
            if (-not $ok) { $errorCount++ }
            $privateMiB = [Math]::Round($proc.PrivateMemorySize64 / 1MB, 1)
            $wsMiB = ''; try { $wsMiB = [Math]::Round($proc.PeakWorkingSet64 / 1MB, 1) } catch {}
            Add-Row @{ scenario = 'ColdOpen'; sample = $i; cache_hit = 0; first_submit_ms = [Math]::Round($inapp,3); fit_visible_ms = [Math]::Round($wall,3); result = $(if($ok){'ok'}else{'error'}); wall_ms = [Math]::Round($wall,3); decode_ms = $st.frameDecodeMs; draw_ms = $st.rendererDrawMs; present_ms = $st.rendererPresentMs; private_mib = $privateMiB; working_set = $wsMiB; wrong_frame = $(if($ok){0}else{1}); notes = "wall_ms 为进程启动到首帧状态可观测；fit_visible_ms 列记录该值；first_submit_ms 为应用内 BeginSelection→Present 成功；processToFirstFrameMs=$($st.processToFirstFrameMs)（应用内进程入口→首帧提交，ms）" }
        } finally { Close-ShijingApp $proc }
    }
}
elseif ($Scenario -eq 'FastFlip') {
    $local = Join-Path $outDir 'local-fast'; New-Item -ItemType Directory -Force -Path $local | Out-Null
    $auto = Join-Path $outDir 'auto-fast'
    $proc = Start-ShijingApp -Exe $App -Arguments @('--open',$imgA,'--quick','--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.hasFrame -eq '1' -and $s.selectedName -eq 'bench_A.jpg' -and $s.prefetchInFlight -eq '0' } -TimeoutMs 15000 -Label 'FastFlip ready'
        for ($i = 0; $i -lt $Samples; $i++) {
            $null = Send-AutoCommand -Command 'select 0' -TimeoutMs 5000
            $null = Wait-AutomationState -Condition { param($s) $s.loadingTarget -eq '0' -and $s.presentedName -eq 'bench_A.jpg' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label 'FastFlip reset'
            try { $null = Wait-AutomationState -Condition { param($s) $s.prefetchInFlight -eq '0' } -TimeoutMs 3000 } catch {}
            for ($j = 0; $j -lt 44; $j++) {
                $target = 1 - ($j % 2)
                $null = Send-AutoCommand -Command "select $target" -TimeoutMs 5000
            }
            # 第 45 次为最后输入，目标为 index 1（bench_B）；从这一次开始计时停止延迟
            $sw = [System.Diagnostics.Stopwatch]::StartNew()
            $null = Send-AutoCommand -Command 'select 1' -TimeoutMs 5000
            $st = Wait-AutomationState -Condition { param($s) $s.loadingTarget -eq '0' -and $s.selectedIndex -eq '1' -and $s.presentedIndex -eq '1' -and $s.presentedName -eq 'bench_B.jpg' -and $s.hasFrame -eq '1' } -TimeoutMs 8000 -Label "FastFlip settle $i"
            $sw.Stop()
            $wall = $sw.Elapsed.TotalMilliseconds
            $inapp = [double]$st.lastPresentLatencyMs
            if ($inapp -lt 0) { $inapp = 0 }
            $ok = ($st.presentedName -eq 'bench_B.jpg' -and $st.errorContext -eq '0')
            if (-not $ok) { $errorCount++ }
            $inappValues.Add($inapp); $wallValues.Add($wall)
            $privateMiB = [Math]::Round($proc.PrivateMemorySize64 / 1MB, 1)
            $wsMiB = ''; try { $wsMiB = [Math]::Round($proc.PeakWorkingSet64 / 1MB, 1) } catch {}
            Add-Row @{ scenario = 'FastFlip'; sample = $i; cache_hit = $st.lastPresentCacheHit; first_submit_ms = [Math]::Round($inapp,3); fit_visible_ms = ''; result = $(if($ok){'ok'}else{'error'}); wall_ms = [Math]::Round($wall,3); decode_ms = $st.frameDecodeMs; draw_ms = $st.rendererDrawMs; present_ms = $st.rendererPresentMs; private_mib = $privateMiB; working_set = $wsMiB; wrong_frame = $(if($ok){0}else{1}); notes = '45 inputs (~16Hz via automation tick) final target bench_B；inapp_ms=最后一次输入起应用内到提交成功；wall_ms=最后一次输入起至状态稳定（含自动化轮询延迟）' }
        }
    } finally { Close-ShijingApp $proc }
}
} finally {
    $env:LOCALAPPDATA = $script:OrigLocal
    try { Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {}
}

$rows | Export-Csv -LiteralPath $Csv -Encoding UTF8
$arrIn = $inappValues.ToArray(); $arrWall = $wallValues.ToArray()
$drawVals = @($rows | ForEach-Object { if ($_.draw_ms -ne $null -and $_.draw_ms -ne '') { [double]$_.draw_ms } })
$presVals = @($rows | ForEach-Object { if ($_.present_ms -ne $null -and $_.present_ms -ne '') { [double]$_.present_ms } })
$summary = @(
    "scenario=$Scenario",
    "samples=$Samples",
    "run_id=$runId",
    "build=$Configuration",
    "os=$os",
    "gpu=$gpu",
    "dpi=$dpiText",
    ("inapp_ms_p50=" + [Math]::Round([double](Get-P50 $arrIn), 3)),
    ("inapp_ms_p95=" + [Math]::Round([double](Get-P95 $arrIn), 3)),
    ("wall_ms_p50=" + [Math]::Round([double](Get-P50 $arrWall), 3)),
    ("wall_ms_p95=" + [Math]::Round([double](Get-P95 $arrWall), 3)),
    ("cache_hits=$cacheHits"),
    ("errors=$errorCount"),
    ("draw_ms_p50=" + [Math]::Round([double](Get-P50 $drawVals), 3)),
    ("draw_ms_p95=" + [Math]::Round([double](Get-P95 $drawVals), 3)),
    ("present_ms_p50=" + [Math]::Round([double](Get-P50 $presVals), 3)),
    ("present_ms_p95=" + [Math]::Round([double](Get-P95 $presVals), 3)),
    "csv=$Csv"
)
$summary | ForEach-Object { Write-Host $_ }
$summaryPath = Join-Path $outDir ("$Scenario-summary.txt")
Set-Content -LiteralPath $summaryPath -Value $summary -Encoding UTF8
Write-Host "summary=$summaryPath"
if ($errorCount -gt 0) { exit 1 }
exit 0
