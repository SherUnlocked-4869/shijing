[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Debug',
    [ValidateSet('x64')][string]$Platform = 'x64',
    [switch]$SkipUi
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$logDir = Join-Path $root 'out\logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$results = New-Object System.Collections.Generic.List[object]

function Invoke-CleanProcess {
    param([string]$File, [string[]]$Arguments, [string]$WorkDir)
    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $File
    foreach ($a in $Arguments) { $psi.ArgumentList.Add($a) }
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = $WorkDir
    $vars = [System.Environment]::GetEnvironmentVariables()
    $psi.Environment.Clear()
    foreach ($k in $vars.Keys) { $psi.Environment[[string]$k] = [string]$vars[$k] }
    $p = [System.Diagnostics.Process]::Start($psi)
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    $p.WaitForExit()
    return [pscustomobject]@{ ExitCode = $p.ExitCode; Output = $outTask.Result; Error = $errTask.Result }
}

function Add-Result {
    param([string]$Suite, [bool]$Ok, [string]$Detail, [string]$Log)
    $results.Add([pscustomobject]@{ Suite = $Suite; Ok = $Ok; Detail = $Detail; Log = $Log })
    if ($Ok) { Write-Host "[PASS] $Suite — $Detail" -ForegroundColor Green }
    else { Write-Host "[FAIL] $Suite — $Detail" -ForegroundColor Red }
}

# ---------------------------------------------------------------- 1. 纯 C++ 核心（交接书 7.2 / T03 / T04 / T05 逻辑）
$coreLog = Join-Path $logDir "core-$Configuration.log"
$coreScript = Join-Path $root 'tests\CoreTests\run-tests.ps1'
if (Test-Path -LiteralPath $coreScript) {
    $coreOut = & pwsh -NoProfile -ExecutionPolicy Bypass -File $coreScript -Configuration $Configuration 2>&1
    $coreCode = $LASTEXITCODE
    $coreOut | Set-Content -LiteralPath $coreLog -Encoding UTF8
    $coreOut | Select-Object -Last 16 | ForEach-Object { Write-Host $_ }
    $checks = (($coreOut | Select-String -Pattern '通过\s*[:：]\s*(\d+)|passed\s*[:：]\s*(\d+)' -AllMatches) | Select-Object -Last 1)
    Add-Result 'CoreTests' ($coreCode -eq 0) ("exit=$coreCode；日志 $coreLog") $coreLog
} else { Add-Result 'CoreTests' $false '缺少 tests/CoreTests/run-tests.ps1' '' }

# ---------------------------------------------------------------- 2. WIC 解码器（方向/透明/截断/预算）
$wicLog = Join-Path $logDir "wic-$Configuration.log"
$wicScript = Join-Path $root 'tests\WicDecodeTest\run_tests.ps1'
if (Test-Path -LiteralPath $wicScript) {
    $wicOut = & pwsh -NoProfile -ExecutionPolicy Bypass -File $wicScript -Config $Configuration 2>&1
    $wicCode = $LASTEXITCODE
    $wicOut | Set-Content -LiteralPath $wicLog -Encoding UTF8
    $wicOut | Select-Object -Last 12 | ForEach-Object { Write-Host $_ }
    Add-Result 'WicDecodeTest' ($wicCode -eq 0) ("exit=$wicCode；日志 $wicLog") $wicLog
} else { Add-Result 'WicDecodeTest' $false '缺少 tests/WicDecodeTest/run_tests.ps1' '' }

# ---------------------------------------------------------------- 3. 存储层（SQLite 迁移/收藏/历史/重连）
$storageBuild = Join-Path $root 'out\storage'
$storageLog = Join-Path $logDir "storage-$Configuration.log"
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source)
if (-not $cmake) { $cmake = 'cmake.exe' }
$ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
$storageOk = $false; $storageDetail = ''
if ((Test-Path -LiteralPath $cmake) -and (Test-Path -LiteralPath $ctest)) {
    $steps = @(
        @{ Name = 'configure'; Exe = $cmake; Args = @('-S', (Join-Path $root 'tests\StorageTests'), '-B', $storageBuild, '-G', 'Visual Studio 17 2022', '-A', 'x64') },
        @{ Name = 'build'; Exe = $cmake; Args = @('--build', $storageBuild, '--config', $Configuration) },
        @{ Name = 'ctest'; Exe = $ctest; Args = @('--test-dir', $storageBuild, '-C', $Configuration, '--output-on-failure') }
    )
    $logs = New-Object System.Collections.Generic.List[string]
    $failedStep = ''
    foreach ($step in $steps) {
        $r = Invoke-CleanProcess -File $step.Exe -Arguments $step.Args -WorkDir $root
        $logs.Add("== $($step.Name) (exit $($r.ExitCode)) ==")
        if ($r.Output) { $logs.Add($r.Output.TrimEnd()) }
        if ($r.Error) { $logs.Add($r.Error.TrimEnd()) }
        if ($r.ExitCode -ne 0) { $failedStep = $step.Name; break }
    }
    $logs | Set-Content -LiteralPath $storageLog -Encoding UTF8
    $logs | Select-Object -Last 14 | ForEach-Object { Write-Host $_ }
    $storageOk = ($failedStep -eq '')
    $storageDetail = if ($storageOk) { "configure/build/ctest 通过；日志 $storageLog" } else { "$failedStep 失败（exit != 0）；日志 $storageLog" }
} else { $storageDetail = '未找到 cmake/ctest' }
Add-Result 'StorageTests' $storageOk $storageDetail $storageLog

# ---------------------------------------------------------------- 3b. 缓存/预算模块（磁盘缩略图缓存、FrameCache、BudgetTracker、IdleTrim）
$cacheLog = Join-Path $logDir "cache-$Configuration.log"
$cacheScript = Join-Path $root 'tests\CacheTests\run-tests.ps1'
if (Test-Path -LiteralPath $cacheScript) {
    $cacheOut = & pwsh -NoProfile -ExecutionPolicy Bypass -File $cacheScript -Config $Configuration 2>&1
    $cacheCode = $LASTEXITCODE
    $cacheOut | Set-Content -LiteralPath $cacheLog -Encoding UTF8
    $cacheOut | Select-Object -Last 8 | ForEach-Object { Write-Host $_ }
    Add-Result 'CacheTests' ($cacheCode -eq 0) ("exit=$cacheCode；日志 $cacheLog") $cacheLog
} else { Add-Result 'CacheTests' $false '缺少 tests/CacheTests/run-tests.ps1' '' }

# ---------------------------------------------------------------- 4. UI 集成（真实 WinUI 窗口 + 自动化通道）
$uiLog = Join-Path $logDir "ui-$Configuration.log"
$appExe = Join-Path $root "out\$Configuration\$Platform\app\Shijing.App.exe"
if ($SkipUi) {
    Add-Result 'UiIntegration' $true '按 -SkipUi 跳过' ''
} elseif (-not (Test-Path -LiteralPath $appExe)) {
    Add-Result 'UiIntegration' $false "未找到 $appExe（先运行 tools/build.ps1 -Configuration $Configuration）" ''
} else {
    Write-Host '== UI 集成测试（真实窗口；可能需要 1–2 分钟）=='
    $uiOut = & pwsh -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\ui-test.ps1') -Configuration $Configuration -App $appExe 2>&1
    $uiCode = $LASTEXITCODE
    $uiOut | Set-Content -LiteralPath $uiLog -Encoding UTF8
    $uiOut | Select-Object -Last 24 | ForEach-Object { Write-Host $_ }
    Add-Result 'UiIntegration' ($uiCode -eq 0) ("exit=$uiCode；日志 $uiLog") $uiLog
}

$failed = @($results | Where-Object { -not $_.Ok })
Write-Host "`n================ 测试汇总 ================" -ForegroundColor Cyan
foreach ($r in $results) {
    $tag = if ($r.Ok) { 'PASS' } else { 'FAIL' }
    Write-Host ("{0,-16} {1}  {2}" -f $r.Suite, $tag, $r.Detail)
}
if ($failed.Count -gt 0) { exit 1 }
Write-Host '全部测试套件通过。' -ForegroundColor Green
exit 0
