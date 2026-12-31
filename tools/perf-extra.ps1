# M5 性能补充测量（Phase 2 使用，需先构建 Release 应用）：
#   A. 空闲资源：--browser --open bench_A.jpg --no-storage，首帧/预读稳定后等 32s 让 30s 空闲裁剪触发，
#      再纯空闲观察 60s（期间不发任何自动化命令），用 GetProcessMemoryInfo / GetProcessTimes 取 CPU%、PrivateUsage、WorkingSet。
#   B. 交互帧节奏：自动化 wheel 命令循环（确定性、锁屏也可运行）；-WithSendInput 额外尝试真实 60Hz 滚轮（需解锁桌面且窗口能到前台）。
# 注意：交互结果只代表应用渲染提交节奏，不是屏幕可见帧率；自动化采样受 60ms UI tick 与 ack 延迟限制。
[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [string]$App = '',
    [int]$IdleSettleSec = 32,
    [int]$IdleMeasureSec = 60,
    [int]$InteractionSec = 8,
    [switch]$WithSendInput,
    [int]$SendInputSec = 6,
    [string]$OutDir = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App（请先运行 tools\build.ps1）" }
$benchA = Join-Path $root 'tests\benchdata\bench_A.jpg'
if (-not (Test-Path -LiteralPath $benchA)) { throw '缺少 tests/benchdata/bench_A.jpg；可运行 tools/make_benchdata.py 生成。' }
. (Join-Path $PSScriptRoot 'automation-common.ps1')
$exe = (Resolve-Path -LiteralPath $App).Path
if (-not $OutDir) { $OutDir = Join-Path $root 'out\perf-extra' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$logPath = Join-Path $OutDir "perf-extra-$stamp.txt"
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
function Get-Stat {
    param([double[]]$Values)
    if (-not $Values -or $Values.Count -eq 0) { return [pscustomobject]@{ Avg = 0.0; Min = 0.0; Max = 0.0; Count = 0 } }
    $m = $Values | Measure-Object -Average -Minimum -Maximum
    return [pscustomobject]@{
        Avg   = [Math]::Round([double]$m.Average, 3)
        Min   = [Math]::Round([double]$m.Minimum, 3)
        Max   = [Math]::Round([double]$m.Maximum, 3)
        Count = [int]$m.Count
    }
}

# ---- Win32 采样（GetProcessMemoryInfo / GetProcessTimes）与可选的 SendInput 滚轮辅助 ----
if (-not ('ShijingPerfNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
public static class ShijingPerfNative {
    [StructLayout(LayoutKind.Sequential)]
    public struct PROCESS_MEMORY_COUNTERS_EX {
        public uint cb;
        public uint PageFaultCount;
        public UIntPtr PeakWorkingSetSize;
        public UIntPtr WorkingSetSize;
        public UIntPtr QuotaPeakPagedPoolUsage;
        public UIntPtr QuotaPagedPoolUsage;
        public UIntPtr QuotaPeakNonPagedPoolUsage;
        public UIntPtr QuotaNonPagedPoolUsage;
        public UIntPtr PagefileUsage;
        public UIntPtr PeakPagefileUsage;
        public UIntPtr PrivateUsage;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)]
    private struct POINT { public int X; public int Y; }
    [DllImport("psapi.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessMemoryInfo(IntPtr hProcess, out PROCESS_MEMORY_COUNTERS_EX counters, uint cb);
    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessTimes(IntPtr hProcess, out long creationTime, out long exitTime, out long kernelTime, out long userTime);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] [return: MarshalAs(UnmanagedType.Bool)] private static extern bool GetCursorPos(out POINT point);
    [DllImport("user32.dll")] private static extern void mouse_event(uint flags, int dx, int dy, int data, UIntPtr extraInfo);
    [StructLayout(LayoutKind.Explicit)]
    private struct PDH_FMT_COUNTERVALUE { [FieldOffset(0)] public uint CStatus; [FieldOffset(8)] public double doubleValue; }
    [DllImport("pdh.dll", CharSet = CharSet.Unicode)] private static extern uint PdhOpenQuery(string dataSource, UIntPtr userData, out IntPtr query);
    [DllImport("pdh.dll", CharSet = CharSet.Unicode)] private static extern uint PdhAddEnglishCounter(IntPtr query, string path, UIntPtr userData, out IntPtr counter);
    [DllImport("pdh.dll")] private static extern uint PdhCollectQueryData(IntPtr query);
    [DllImport("pdh.dll")] private static extern uint PdhGetFormattedCounterValue(IntPtr counter, uint format, out uint type, out PDH_FMT_COUNTERVALUE value);
    [DllImport("pdh.dll")] private static extern uint PdhCloseQuery(IntPtr query);
    public static double GetPrivateWorkingSetBytes(string processName) {
        for (int i = 0; i < 8; ++i) {
            string inst = i == 0 ? processName : processName + "#" + i;
            IntPtr query;
            if (PdhOpenQuery(null, UIntPtr.Zero, out query) != 0) return -1;
            double value = -1;
            try {
                IntPtr counter;
                if (PdhAddEnglishCounter(query, "\\Process(" + inst + ")\\Working Set - Private", UIntPtr.Zero, out counter) == 0 &&
                    PdhCollectQueryData(query) == 0) {
                    PDH_FMT_COUNTERVALUE v; uint t;
                    if (PdhGetFormattedCounterValue(counter, 0x00000200, out t, out v) == 0) value = v.doubleValue;
                }
            } finally { PdhCloseQuery(query); }
            if (value >= 0) return value;
        }
        return -1;
    }
    public static bool IsForeground(IntPtr hWnd) { return GetForegroundWindow() == hWnd; }
    public static bool TryActivate(IntPtr hWnd) { ShowWindow(hWnd, 9); SetForegroundWindow(hWnd); return true; }
    public static bool TryGetWindowCenter(IntPtr hWnd, out int x, out int y) {
        x = 0; y = 0; RECT r;
        if (!GetWindowRect(hWnd, out r)) return false;
        x = (r.Left + r.Right) / 2; y = (r.Top + r.Bottom) / 2; return true;
    }
    public static bool TryGetWindowTitlePoint(IntPtr hWnd, out int x, out int y) {
        x = 0; y = 0; RECT r;
        if (!GetWindowRect(hWnd, out r)) return false;
        x = (r.Left + r.Right) / 2; y = r.Top + 24; return true;
    }
    public static void ClickAt(int x, int y) {
        SetCursorPos(x, y);
        System.Threading.Thread.Sleep(30);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero);
        System.Threading.Thread.Sleep(30);
        mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
    }
    public static bool TryGetCursorPos(out int x, out int y) {
        x = 0; y = 0; POINT p;
        if (!GetCursorPos(out p)) return false;
        x = p.X; y = p.Y; return true;
    }
    public static bool TrySetCursorPos(int x, int y) { return SetCursorPos(x, y); }
    public static void Wheel(int delta) { mouse_event(0x0800, 0, 0, delta, UIntPtr.Zero); }
    public static PROCESS_MEMORY_COUNTERS_EX GetMemory(IntPtr hProcess) {
        var c = new PROCESS_MEMORY_COUNTERS_EX();
        c.cb = (uint)Marshal.SizeOf(typeof(PROCESS_MEMORY_COUNTERS_EX));
        if (!GetProcessMemoryInfo(hProcess, out c, c.cb)) throw new Win32Exception(Marshal.GetLastWin32Error());
        return c;
    }
    public static double GetCpuSeconds(IntPtr hProcess) {
        long creation, exit, kernel, user;
        if (!GetProcessTimes(hProcess, out creation, out exit, out kernel, out user)) throw new Win32Exception(Marshal.GetLastWin32Error());
        return (kernel + user) / 1e7;
    }
}
'@
}

function Get-NativeMem {
    param($Process)
    $Process.Refresh()
    $m = [ShijingPerfNative]::GetMemory($Process.Handle)
    return [pscustomobject]@{
        PrivateMiB       = [Math]::Round($m.PrivateUsage.ToUInt64() / 1MB, 2)
        WorkingSetMiB    = [Math]::Round($m.WorkingSetSize.ToUInt64() / 1MB, 2)
        PagefileMiB      = [Math]::Round($m.PagefileUsage.ToUInt64() / 1MB, 2)
        PeakWorkingSetMiB = [Math]::Round($m.PeakWorkingSetSize.ToUInt64() / 1MB, 2)
        PeakPagefileMiB  = [Math]::Round($m.PeakPagefileUsage.ToUInt64() / 1MB, 2)
    }
}

function Get-PrivateWorkingSetMiB {
    param([string]$ProcessName)
    try {
        $bytes = [ShijingPerfNative]::GetPrivateWorkingSetBytes($ProcessName)
        if ($bytes -ge 0) { return [Math]::Round($bytes / 1MB, 2) }
    } catch {}
    return $null
}

function Invoke-SendInputWheel {
    param($Process, [int]$Seconds = 6, [int]$Hz = 60)
    $Process.Refresh()
    $hwnd = [IntPtr]$Process.MainWindowHandle
    if ($hwnd -eq [IntPtr]::Zero) { return [pscustomobject]@{ Ran = $false; Reason = '进程无主窗口句柄' } }
    $cx = 0; $cy = 0
    if (-not [ShijingPerfNative]::TryGetWindowCenter($hwnd, [ref]$cx, [ref]$cy)) { return [pscustomobject]@{ Ran = $false; Reason = 'GetWindowRect 失败' } }
    $tx = 0; $ty = 0
    $hasTitle = [ShijingPerfNative]::TryGetWindowTitlePoint($hwnd, [ref]$tx, [ref]$ty)
    [void][ShijingPerfNative]::TryActivate($hwnd)
    Start-Sleep -Milliseconds 300
    if (-not [ShijingPerfNative]::IsForeground($hwnd) -and $hasTitle) {
        # 与 desktop-acceptance 相同：点击标题栏使窗口取得前台焦点，再重试一次。
        [ShijingPerfNative]::ClickAt($tx, $ty)
        Start-Sleep -Milliseconds 450
    }
    if (-not [ShijingPerfNative]::IsForeground($hwnd)) { return [pscustomobject]@{ Ran = $false; Reason = '应用窗口未处于前台（桌面可能锁屏或前台切换被拒绝）' } }
    $ox = 0; $oy = 0
    $hadOld = [ShijingPerfNative]::TryGetCursorPos([ref]$ox, [ref]$oy)
    [void][ShijingPerfNative]::TrySetCursorPos($cx, $cy)
    Start-Sleep -Milliseconds 150
    try {
        $base = Get-AutomationState
        $baseFrames = [long]$base.rendererFrames
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $intervalMs = 1000.0 / [Math]::Max(1, $Hz)
        $sent = 0
        $next = 0.0
        while ($sw.Elapsed.TotalMilliseconds -lt ($Seconds * 1000)) {
            $delta = if (($sent % 2) -eq 0) { -60 } else { 60 }
            [ShijingPerfNative]::Wheel($delta)
            $sent++
            $next += $intervalMs
            $wait = $next - $sw.Elapsed.TotalMilliseconds
            if ($wait -gt 1.0) { Start-Sleep -Milliseconds ([int][Math]::Floor($wait)) } else { [System.Threading.Thread]::SpinWait(50) }
        }
        $sw.Stop()
        $sentElapsed = $sw.Elapsed.TotalSeconds
        Start-Sleep -Milliseconds 350
        $end = Get-AutomationState
        $framesDelta = [long]$end.rendererFrames - $baseFrames
        $inHz = 0.0; $effHz = 0.0
        if ($sentElapsed -gt 0) { $inHz = [Math]::Round($sent / $sentElapsed, 2); $effHz = [Math]::Round($framesDelta / $sentElapsed, 2) }
        return [pscustomobject]@{
            Ran = $true; Reason = ''; Seconds = [Math]::Round($sentElapsed, 3); SentEvents = $sent
            InputHz = $inHz; FramesDelta = $framesDelta; EffectiveSubmitHz = $effHz
            EndHasFrame = $end.hasFrame; EndFailed = $end.rendererFailed; EndName = $end.presentedName
            EndErrorContext = $end.errorContext; EndFrames = [long]$end.rendererFrames
            DrawMs = [double]$end.rendererDrawMs; PresentMs = [double]$end.rendererPresentMs; BaseFrames = $baseFrames
        }
    } finally {
        if ($hadOld) { [void][ShijingPerfNative]::TrySetCursorPos($ox, $oy) }
    }
}

$origLocal = $env:LOCALAPPDATA
$proc = $null
$totalSw = [System.Diagnostics.Stopwatch]::StartNew()
try {
    Emit '=== M5 性能补充测量（perf-extra）==='
    Emit ("time={0}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
    Emit ("build={0} exe={1}" -f $Configuration, $exe)
    Emit ("bench_image={0} bytes={1}" -f $benchA, (Get-Item -LiteralPath $benchA).Length)
    $cpuName = 'unknown'
    try { $cpuName = (Get-CimInstance Win32_Processor -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Name) } catch {}
    $gpu = 'unknown'
    try { $gpu = (Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Name) } catch {}
    Emit ("os={0} logicalCpus={1} cpu={2} gpu={3}" -f [Environment]::OSVersion.VersionString, [Environment]::ProcessorCount, $cpuName, $gpu)
    Emit ("idle_settle_sec={0} idle_measure_sec={1} interaction_sec={2} withSendInput={3}" -f $IdleSettleSec, $IdleMeasureSec, $InteractionSec, [bool]$WithSendInput)
    Emit 'scope=启动参数 --browser --open bench_A.jpg --no-storage；自动化目录启用（60ms cmd 轮询）；空闲 60s 期间不发送任何自动化命令。'

    $auto = Join-Path $OutDir 'auto-perf'
    $local = Join-Path $OutDir 'local-perf'
    Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 250
    Remove-Item -LiteralPath $auto -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $local -Recurse -Force -ErrorAction SilentlyContinue

    $proc = Start-ShijingApp -Exe $exe -Arguments @('--browser', '--open', $benchA, '--no-storage') -LocalAppData $local -AutomationDir $auto
    Emit ("app_pid={0}" -f $proc.Id)
    $ready = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.hasFrame -eq '1' -and $s.presentedName -eq 'bench_A.jpg' -and $s.loadingTarget -eq '0' -and $s.loadingDetail -eq '0' -and $s.prefetchInFlight -eq '0' -and $s.decodePending -eq '0' -and $s.errorContext -eq '0' -and $s.rendererFailed -eq '0' } -TimeoutMs 20000 -Label 'perf ready'
    Emit ('ready_state: ' + (Format-State $ready @('hasFrame','presentedName','sourceW','sourceH','frameW','frameH','rendererFrames','prefetchInFlight','decodePending','idleTrimCount','idleDelayMs','rendererAttached')))
    Check ($ready.hasFrame -eq '1' -and $ready.presentedName -eq 'bench_A.jpg' -and $ready.rendererFailed -eq '0') '应用就绪：首帧呈现、bench_A 正确、rendererFailed=0' "hasFrame=$($ready.hasFrame) presented=$($ready.presentedName) failed=$($ready.rendererFailed)"

    # ================= A. 空闲资源 =================
    Emit ''
    Emit '--- A. 空闲资源（等待 30s 空闲裁剪后，纯空闲观察 60s）---'
    Start-Sleep -Seconds $IdleSettleSec
    $postSettle = Wait-AutomationState -Condition { param($s) [int]$s.idleTrimCount -ge 1 } -TimeoutMs 12000 -Label '30s 空闲裁剪'
    Emit ('settle_state: ' + (Format-State $postSettle @('idleTrimCount','idleDelayMs','lastIdleTrimMs','hasFrame','presentedName','rendererFrames','rendererFailed','frameCacheBytes','gpuBytes','prefetchInFlight')))
    Check ([int]$postSettle.idleTrimCount -ge 1 -and $postSettle.hasFrame -eq '1' -and $postSettle.presentedName -eq 'bench_A.jpg' -and $postSettle.rendererFailed -eq '0') '等待 32s 后 30s 空闲裁剪已触发（idleTrimCount≥1）、当前帧保留、rendererFailed=0' "idleTrimCount=$($postSettle.idleTrimCount) hasFrame=$($postSettle.hasFrame)"
    Start-Sleep -Milliseconds 1500

    # 纯空闲观察窗口：不发送任何自动化命令，仅采样 Win32 计数器。
    $proc.Refresh()
    $hProcess = $proc.Handle
    $idleWallSw = [System.Diagnostics.Stopwatch]::StartNew()
    $cpu0 = [ShijingPerfNative]::GetCpuSeconds($hProcess)
    $mem0 = Get-NativeMem $proc
    $pws0 = Get-PrivateWorkingSetMiB 'Shijing.App'
    Start-Sleep -Seconds $IdleMeasureSec
    $idleWallSw.Stop()
    $cpu1 = [ShijingPerfNative]::GetCpuSeconds($hProcess)
    $mem1 = Get-NativeMem $proc
    $pws1 = Get-PrivateWorkingSetMiB 'Shijing.App'
    $aliveIdle = -not $proc.HasExited
    $idleElapsed = $idleWallSw.Elapsed.TotalSeconds
    $cpuDelta = $cpu1 - $cpu0
    if ($cpuDelta -lt 0) { $cpuDelta = 0.0 }
    $cpuOneCorePct = 0.0
    if ($idleElapsed -gt 0) { $cpuOneCorePct = 100.0 * $cpuDelta / $idleElapsed }
    $cpuMachinePct = $cpuOneCorePct / [Math]::Max(1, [Environment]::ProcessorCount)
    $postIdle = Get-AutomationState
    Emit ("idle_window_sec={0:F3}" -f $idleElapsed)
    Emit ("idle_cpu_sec={0:F4} idle_cpu_one_core_pct={1:F3} idle_cpu_machine_pct={2:F4} logicalCpus={3}" -f $cpuDelta, $cpuOneCorePct, $cpuMachinePct, [Environment]::ProcessorCount)
    Emit ("idle_private_usage_mib={0} idle_working_set_mib={1} idle_pagefile_usage_mib={2} idle_peak_working_set_mib={3}" -f $mem1.PrivateMiB, $mem1.WorkingSetMiB, $mem1.PagefileMiB, $mem1.PeakWorkingSetMiB)
    Emit ("idle_private_working_set_mib={0}" -f $(if ($null -ne $pws1) { $pws1 } else { 'n/a' }))
    Emit ("idle_mem_before: private_usage_mib={0} working_set_mib={1} private_working_set_mib={2}" -f $mem0.PrivateMiB, $mem0.WorkingSetMiB, $(if ($null -ne $pws0) { $pws0 } else { 'n/a' }))
    Emit ('idle_post_state: ' + (Format-State $postIdle @('idleTrimCount','hasFrame','presentedName','rendererFailed','rendererFrames')))
    Emit 'idle_note=CPU% 为观察窗口内 GetProcessTimes(kernel+user) 增量/墙钟：one_core=占单个逻辑核百分比，machine=除以逻辑处理器数（任务管理器口径）。PrivateUsage 是 PROCESS_MEMORY_COUNTERS_EX 的私有提交字节；idle_private_working_set_mib 是通过 PDH 英文计数器 \Process(Shijing.App)\Working Set - Private 读取的“私有工作集”（n/a 表示 PDH 不可用）；WorkingSetSize 为总工作集。100MiB 为争取目标，WinUI 运行时基线需单列。'
    Check ($aliveIdle -and $postIdle.hasFrame -eq '1' -and $postIdle.presentedName -eq 'bench_A.jpg' -and $postIdle.rendererFailed -eq '0') '60s 空闲观察期间进程存活、当前帧保持、rendererFailed=0' "alive=$aliveIdle hasFrame=$($postIdle.hasFrame) presented=$($postIdle.presentedName)"
    Check ([int]$postIdle.idleTrimCount -ge 1) '空闲观察结束后 idleTrimCount≥1' "idleTrimCount=$($postIdle.idleTrimCount)"
    Check ($cpuOneCorePct -le 5.0) '空闲 CPU 低（单核折算 ≤5%）' "oneCore=$([Math]::Round($cpuOneCorePct,3))% machine=$([Math]::Round($cpuMachinePct,4))%"
    if ($cpuOneCorePct -gt 1.0) { Emit ("  [WARN] 空闲 CPU 单核折算 {0:F3}% > 1%，请结合环境核对" -f $cpuOneCorePct) }
    if ($mem1.PrivateMiB -gt 100.0) { Emit ("  [WARN] 空闲私有提交 {0}MiB 高于争取目标 100MiB（WinUI 运行时基线需单列）" -f $mem1.PrivateMiB) }
    else { Emit ("  [INFO] 空闲私有提交 {0}MiB ≤100MiB" -f $mem1.PrivateMiB) }
    if ($null -ne $pws1) {
        if ($pws1 -gt 100.0) { Emit ("  [WARN] 空闲私有工作集 {0}MiB 高于争取目标 100MiB（WinUI 运行时基线需单列）" -f $pws1) }
        else { Emit ("  [INFO] 空闲私有工作集 {0}MiB ≤100MiB" -f $pws1) }
    }

    # ================= B. 交互帧节奏（自动化 wheel 循环） =================
    Emit ''
    Emit '--- B. 交互帧节奏（自动化 wheel 命令循环）---'
    if ($proc.HasExited) { throw '进程已在空闲阶段退出，无法进行交互测量' }
    $null = Send-AutoCommand -Command 'zoom 150' -TimeoutMs 15000
    $prep = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.loadingDetail -eq '0' -and $s.loadingTarget -eq '0' -and $s.rendererFailed -eq '0' -and [double]$s.scale -gt 1.2 } -TimeoutMs 20000 -Label '交互准备（zoom 150）'
    Start-Sleep -Milliseconds 400
    $base = Get-AutomationState
    $baseFrames = [long]$base.rendererFrames
    Emit ('interaction_base: ' + (Format-State $base @('hasFrame','presentedName','scale','quality','rendererFrames','rendererDrawMs','rendererPresentMs','loadingDetail','prefetchInFlight')))
    $samples = New-Object System.Collections.Generic.List[object]
    $cmdFail = 0
    $allSw = [System.Diagnostics.Stopwatch]::StartNew()
    $prevMs = 0.0
    $iter = 0
    while ($allSw.Elapsed.TotalSeconds -lt $InteractionSec) {
        $delta = if (($iter % 2) -eq 0) { -60 } else { 60 }
        $ackSw = [System.Diagnostics.Stopwatch]::StartNew()
        $ack = Send-AutoCommand -Command "wheel $delta 0 0" -TimeoutMs 10000
        $ackSw.Stop()
        if (-not $ack.Ok) { $cmdFail++ }
        $st = Get-AutomationState
        $nowMs = $allSw.Elapsed.TotalMilliseconds
        $samples.Add([pscustomobject]@{
            index              = $iter
            command            = "wheel $delta 0 0"
            command_ok         = [int]$ack.Ok
            ack_ms             = [Math]::Round($ackSw.Elapsed.TotalMilliseconds, 2)
            sample_interval_ms = [Math]::Round(($nowMs - $prevMs), 2)
            rendererFrames     = [long]$st.rendererFrames
            draw_ms            = [double]$st.rendererDrawMs
            present_ms         = [double]$st.rendererPresentMs
            scale              = [double]$st.scale
            hasFrame           = $st.hasFrame
            rendererFailed     = $st.rendererFailed
            presentedName      = $st.presentedName
        })
        $prevMs = $nowMs
        $iter++
    }
    $allSw.Stop()
    $endState = Get-AutomationState
    $framesDelta = [long]$endState.rendererFrames - $baseFrames
    $wallSec = $allSw.Elapsed.TotalSeconds
    $effectiveHz = 0.0; $cmdHz = 0.0
    if ($wallSec -gt 0) { $effectiveHz = $framesDelta / $wallSec; $cmdHz = $samples.Count / $wallSec }
    $intervals = @($samples | ForEach-Object { [double]$_.sample_interval_ms })
    $draws = @($samples | ForEach-Object { [double]$_.draw_ms })
    $presents = @($samples | ForEach-Object { [double]$_.present_ms })
    $perSampleFrames = New-Object System.Collections.Generic.List[double]
    $prevF = $baseFrames
    foreach ($smp in $samples) { $perSampleFrames.Add([double]($smp.rendererFrames - $prevF)); $prevF = $smp.rendererFrames }
    $ivStat = Get-Stat $intervals
    $drawStat = Get-Stat $draws
    $presStat = Get-Stat $presents
    $pfStat = Get-Stat $perSampleFrames.ToArray()
    $endMem = Get-NativeMem $proc
    $pwsEnd = Get-PrivateWorkingSetMiB 'Shijing.App'
    Emit ("interaction_window_sec={0:F3} interaction_commands={1} interaction_cmd_fail={2} interaction_samples={3}" -f $wallSec, $samples.Count, $cmdFail, $samples.Count)
    Emit ("interaction_frames_delta={0} interaction_effective_submit_hz={1:F2} interaction_command_hz={2:F2}" -f $framesDelta, $effectiveHz, $cmdHz)
    Emit ("interaction_sample_interval_ms: avg={0} min={1} max={2}" -f $ivStat.Avg, $ivStat.Min, $ivStat.Max)
    Emit ("interaction_frames_per_sample: avg={0} min={1} max={2}" -f $pfStat.Avg, $pfStat.Min, $pfStat.Max)
    Emit ("interaction_draw_ms_per_sample: avg={0} max={1} ; interaction_present_ms_per_sample: avg={2} max={3}" -f $drawStat.Avg, $drawStat.Max, $presStat.Avg, $presStat.Max)
    Emit ('interaction_end_state: ' + (Format-State $endState @('hasFrame','presentedName','scale','quality','rendererFrames','rendererDrawMs','rendererPresentMs','loadingDetail','rendererFailed')))
    Emit ("interaction_end_mem: private_usage_mib={0} working_set_mib={1} private_working_set_mib={2}" -f $endMem.PrivateMiB, $endMem.WorkingSetMiB, $(if ($null -ne $pwsEnd) { $pwsEnd } else { 'n/a' }))
    Emit 'interaction_note=wheel 命令经应用内 60ms 自动化 tick 轮询执行；每个采样点=一条命令 + 一次 state 命令，间隔受 60ms tick 与 40ms ack 轮询影响（非 60Hz）。effective_submit_hz=rendererFrames 增量/墙钟，是应用渲染提交节奏，不是屏幕可见帧率（未做 DWM/录屏核对）。draw_ms/present_ms 取每个采样点 state 中最后一次 render 的值。'
    $csvPath = Join-Path $OutDir "perf-extra-$stamp-interaction.csv"
    try { $samples | Export-Csv -LiteralPath $csvPath -Encoding UTF8; Emit ("interaction_csv={0}" -f $csvPath) } catch { Emit ("  [warn] 写交互 CSV 失败：$($_.Exception.Message)") }
    Check ($cmdFail -eq 0) '交互循环中自动化命令全部 OK' "fail=$cmdFail"
    Check ($samples.Count -ge 10 -and $framesDelta -gt 0 -and $framesDelta -ge $samples.Count) '每个 wheel 命令都带来渲染提交（rendererFrames 增量 ≥ 命令数）' "samples=$($samples.Count) framesDelta=$framesDelta"
    Check ($endState.hasFrame -eq '1' -and $endState.rendererFailed -eq '0' -and $endState.presentedName -eq 'bench_A.jpg' -and $endState.errorContext -eq '0') '交互后 hasFrame=1、rendererFailed=0、当前图不变、无错误态' "hasFrame=$($endState.hasFrame) failed=$($endState.rendererFailed) presented=$($endState.presentedName) errorContext=$($endState.errorContext)"

    # ================= B2. 可选：真实 SendInput 60Hz 滚轮 =================
    if ($WithSendInput -and -not $proc.HasExited) {
        Emit ''
        Emit '--- B2. 真实 SendInput 鼠标滚轮（目标约 60Hz）---'
        $si = Invoke-SendInputWheel -Process $proc -Seconds $SendInputSec -Hz 60
        if ($si.Ran) {
            Emit ("sendinput_events={0} sendinput_window_sec={1} sendinput_input_hz={2} sendinput_frames_delta={3} sendinput_effective_submit_hz={4}" -f $si.SentEvents, $si.Seconds, $si.InputHz, $si.FramesDelta, $si.EffectiveSubmitHz)
            Emit ("sendinput_end_state: hasFrame={0} rendererFailed={1} presentedName={2} errorContext={3} rendererFrames={4} rendererDrawMs={5} rendererPresentMs={6}" -f $si.EndHasFrame, $si.EndFailed, $si.EndName, $si.EndErrorContext, $si.EndFrames, $si.DrawMs, $si.PresentMs)
            Emit 'sendinput_note=通过 mouse_event(MOUSEEVENTF_WHEEL) 在应用窗口中心以约 60Hz 交替发送 ±60 滚轮（光标移入后恢复）；交互期间不轮询 state，仅前后各采样一次。effective_submit_hz=rendererFrames 增量/墙钟，是应用渲染提交节奏，仍非屏幕可见帧率。'
            Check ($si.EndHasFrame -eq '1' -and $si.EndFailed -eq '0' -and $si.EndName -eq 'bench_A.jpg' -and $si.EndErrorContext -eq '0' -and $si.FramesDelta -gt 0) '真实 SendInput 60Hz 滚轮：帧提交增长、hasFrame=1、rendererFailed=0、无错误态' "framesDelta=$($si.FramesDelta) hasFrame=$($si.EndHasFrame) failed=$($si.EndFailed)"
        } else {
            Emit ("sendinput_skipped=1 reason={0}" -f $si.Reason)
            Emit '  [WARN] 真实 SendInput 未执行（需解锁桌面且应用窗口能到前台）；自动化模式结果仍有效。'
        }
    }
} catch {
    $script:Fail++
    $script:Failed.Add("异常：$($_.Exception.Message)")
    Emit "  [FAIL] 异常：$($_.Exception.Message)"
} finally {
    $totalSw.Stop()
    if ($proc) { try { Close-ShijingApp $proc } catch {} }
    $env:LOCALAPPDATA = $origLocal
    try { Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {}
}
Emit ''
Emit ("perf-extra：通过 {0} 项，失败 {1} 项，总耗时 {2:F1}s" -f $script:Pass, $script:Fail, $totalSw.Elapsed.TotalSeconds)
if ($script:Fail -gt 0) { $script:Failed | ForEach-Object { Emit "  - $_" } }
Emit ("report={0}" -f $logPath)
Save-Report
if ($script:Fail -gt 0) { exit 1 }
exit 0
