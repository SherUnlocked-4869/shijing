[CmdletBinding()]
param(
    [ValidateSet('Release','Debug')][string]$Configuration = 'Release',
    [string]$Version = '0.1.0.0',
    [string]$UpgradeVersion = '0.1.0.1',
    [switch]$Build,
    [switch]$KeepOnFailure,
    [switch]$SkipUnpackagedSmoke,
    [int]$ActivationTimeoutSec = 45
)
<#
.SYNOPSIS
  拾景 T16 自动验收：打包/签名 → 安装 → 文件激活（窗口标题）→ 升级 → 卸载 → 清理。
.DESCRIPTION
  1) 调 tools\package.ps1 生成并签名 <Version>（默认 0.1.0.0）、安装、校验 Get-AppxPackage 版本与状态；
  2) 从 tests\fixtures 复制 IMG_2.png 到 out\msix\activation，通过 IApplicationActivationManager::ActivateForFile
     以 AUMID（<PackageFamilyName>!App）激活，等待该进程可见窗口标题等于“拾景 — IMG_2.png”（并尽量截图留证）；
  3) 再附加验证：多文件激活（临时列表以第一个文件为首）、ActivateApplication 带 --open 参数（Launch 激活）；
  4) 用 package.ps1 生成 <UpgradeVersion>（0.1.0.1）并用 Add-AppxPackage -Update -ForceApplicationShutdown 升级，
     校验版本并再次文件激活；
  5) Remove-AppxPackage 卸载，确认 Get-AppxPackage 不再返回该包；
  6) 清理：结束测试启动的进程、卸载失败残留包（-KeepOnFailure 时保留，便于排查）、移除测试添加的证书信任（CurrentUser\TrustedPeople、
     回退时加入的 CurrentUser\Root / LocalMachine\TrustedPeople）、删除 activation 临时目录。
  证书信任：实测 AppX 部署服务只校验机器级证书存储——自签包需要 CN=ShijingDev 公钥证书位于 LocalMachine\TrustedPeople
  （CurrentUser\TrustedPeople 与 CurrentUser\Root 都不足以消除 0x800B0109）。脚本仍会把公钥证书加入 CurrentUser\TrustedPeople，
  若 Add-AppxPackage 报 0x800B0109 且当前进程是管理员，则把证书加入 LocalMachine\TrustedPeople 后重试；非管理员会明确报告该阻塞。
  所有由本脚本添加的信任都会在结束时移除，不写入 LocalMachine\Root，也不修改系统默认图片关联。
  **请以管理员身份运行本测试**（或由管理员预先把公钥证书导入 LocalMachine\TrustedPeople）。
  -Build：让第一次 package.ps1 先调用 tools\build.ps1；默认 -SkipBuild（使用现有产物，只改变清单版本号）。
  退出码：全部检查通过 0；有失败/异常 1；环境阻塞 2（非管理员无法安装自签包：打包/签名已完成，安装/激活/升级/卸载记为 SKIP，不算通过）。
  失败时可用 -KeepOnFailure 保留已安装的包/进程便于排查（下次运行开始时仍会先清理同名包）。
#>
$ErrorActionPreference = 'Stop'

$root = if ($PSScriptRoot) { Split-Path -Parent $PSScriptRoot } else { (Get-Location).Path }
$packageScript = Join-Path $root 'tools\package.ps1'
$outDir = Join-Path $root 'out\msix'
$logsDir = Join-Path $root 'out\logs'
$fixtures = Join-Path $root 'tests\fixtures'
$activationDir = Join-Path $outDir 'activation'
$screenshotDir = Join-Path $outDir 'screenshots'
$packageName = 'Shijing.PhotoViewer'
$publisher = 'CN=ShijingDev'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$logPath = Join-Path $logsDir "msix-test-$stamp.log"

$script:Pass = 0; $script:Fail = 0; $script:SkipCount = 0
$script:Failed = New-Object System.Collections.Generic.List[string]
$script:TrustChanges = @()
$script:PackageInstalled = $false
$script:TranscriptOn = $false
$script:Result = [ordered]@{}
$script:EnvBlocked = $false

function Check {
    param([bool]$Condition, [string]$Name, [string]$Detail = '')
    if ($Condition) { $script:Pass++; Write-Host "  [PASS] $Name" -ForegroundColor DarkGreen }
    else { $script:Fail++; $script:Failed.Add($Name); Write-Host "  [FAIL] $Name $Detail" -ForegroundColor Red }
}
function Skip {
    param([string]$Name, [string]$Reason = '')
    $script:SkipCount++; Write-Host "  [SKIP] $Name $Reason" -ForegroundColor Yellow
}

# ============================================================ C# 互操作（激活/窗口标题/截屏范围）
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class ShijingMsixHelper
{
    [ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IApplicationActivationManager
    {
        [PreserveSig] int ActivateApplication([In] string appUserModelId, [In] string arguments, [In] int options, [Out] out uint processId);
        [PreserveSig] int ActivateForFile([In] string appUserModelId, [In] IShellItemArray itemArray, [In] string verb, [Out] out uint processId);
        [PreserveSig] int ActivateForProtocol([In] string appUserModelId, [In] IShellItemArray itemArray, [Out] out uint processId);
    }

    [ComImport, Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")]
    private class ApplicationActivationManager { }

    [ComImport, Guid("b63ea76d-1f85-456f-a19c-48159efa858b"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellItemArray { }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = false)]
    private static extern void SHParseDisplayName(string pszName, IntPtr pbc, out IntPtr ppidl, uint sfgaoIn, out uint psfgaoOut);

    [DllImport("shell32.dll", PreserveSig = false)]
    private static extern void SHCreateShellItemArrayFromIDLists(uint cidl, [In] IntPtr[] rgpidl, [MarshalAs(UnmanagedType.Interface)] out IShellItemArray ppsiItemArray);

    // IApplicationActivationManager::ActivateForFile：以应用身份打开一个或多个文件（相当于“打开方式”）。
    public static uint ActivateForFile(string appUserModelId, string[] files, string verb)
    {
        if (files == null || files.Length == 0) throw new ArgumentException("至少需要一个文件");
        IntPtr[] pidls = new IntPtr[files.Length];
        IShellItemArray array = null;
        try
        {
            for (int i = 0; i < files.Length; i++)
            {
                IntPtr pidl;
                uint attrs;
                SHParseDisplayName(files[i], IntPtr.Zero, out pidl, 0, out attrs);
                pidls[i] = pidl;
            }
            SHCreateShellItemArrayFromIDLists((uint)pidls.Length, pidls, out array);
            var mgr = (IApplicationActivationManager)new ApplicationActivationManager();
            uint pid;
            int hr = mgr.ActivateForFile(appUserModelId, array, verb, out pid);
            if (hr < 0) Marshal.ThrowExceptionForHR(hr);
            return pid;
        }
        finally
        {
            if (array != null) Marshal.ReleaseComObject(array);
            foreach (IntPtr p in pidls) { if (p != IntPtr.Zero) Marshal.FreeCoTaskMem(p); }
        }
    }

    // IApplicationActivationManager::ActivateApplication：启动时传参数（验证 Launch 激活参数合并）。
    public static uint ActivateApplication(string appUserModelId, string arguments, int options)
    {
        var mgr = (IApplicationActivationManager)new ApplicationActivationManager();
        uint pid;
        int hr = mgr.ActivateApplication(appUserModelId, arguments ?? string.Empty, options, out pid);
        if (hr < 0) Marshal.ThrowExceptionForHR(hr);
        return pid;
    }

    private delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetWindowTextLength(IntPtr hWnd);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] private static extern int GetSystemMetrics(int nIndex);

    // 枚举某进程所有可见顶层窗口标题（窗口标题形如“拾景 — IMG_2.png”）。
    public static string[] GetVisibleWindowTitles(int processId)
    {
        var titles = new List<string>();
        EnumWindows((hWnd, lParam) =>
        {
            uint pid;
            GetWindowThreadProcessId(hWnd, out pid);
            if (pid == (uint)processId && IsWindowVisible(hWnd))
            {
                int len = GetWindowTextLength(hWnd);
                if (len > 0)
                {
                    var sb = new StringBuilder(len + 2);
                    GetWindowText(hWnd, sb, sb.Capacity);
                    titles.Add(sb.ToString());
                }
            }
            return true;
        }, IntPtr.Zero);
        return titles.ToArray();
    }

    // 虚拟屏幕范围（物理像素）：x, y, width, height。
    public static int[] GetVirtualScreenBounds()
    {
        return new int[] { GetSystemMetrics(76), GetSystemMetrics(77), GetSystemMetrics(78), GetSystemMetrics(79) };
    }
}
'@

# ============================================================ 辅助函数
function Test-IsAdmin {
    try {
        $principal = [System.Security.Principal.WindowsPrincipal]::new([System.Security.Principal.WindowsIdentity]::GetCurrent())
        return $principal.IsInRole([System.Security.Principal.WindowsBuiltInRole]::Administrator)
    } catch { return $false }
}

function Find-SdkTool {
    param([Parameter(Mandatory)][string]$Name)
    $fileName = "$Name.exe"
    $candidates = New-Object System.Collections.Generic.List[string]
    $kitsRoots = @()
    if (${env:ProgramFiles(x86)}) { $kitsRoots += (Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin') }
    if ($env:ProgramFiles) { $kitsRoots += (Join-Path $env:ProgramFiles 'Windows Kits\10\bin') }
    foreach ($kitsRoot in $kitsRoots) {
        if (-not (Test-Path -LiteralPath $kitsRoot)) { continue }
        foreach ($ver in @(Get-ChildItem -LiteralPath $kitsRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending)) {
            $p = Join-Path $ver.FullName "x64\$fileName"
            if (Test-Path -LiteralPath $p) { $candidates.Add($p) }
        }
    }
    $nugetRoot = if ($env:NUGET_PACKAGES) { $env:NUGET_PACKAGES } else { Join-Path $env:USERPROFILE '.nuget\packages' }
    $buildTools = Join-Path $nugetRoot 'microsoft.windows.sdk.buildtools'
    if (Test-Path -LiteralPath $buildTools) {
        foreach ($pkgVer in @(Get-ChildItem -LiteralPath $buildTools -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending)) {
            $found = @(Get-ChildItem -LiteralPath $pkgVer.FullName -Recurse -Filter $fileName -ErrorAction SilentlyContinue | Where-Object { $_.FullName -match '\\x64\\' } | Sort-Object FullName)
            foreach ($f in $found) { $candidates.Add($f.FullName) }
        }
    }
    $cmd = Get-Command $fileName -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd) { $candidates.Add($cmd.Source) }
    foreach ($c in $candidates) { if ($c -and (Test-Path -LiteralPath $c)) { return $c } }
    return $null
}

function Add-CertToStore {
    param([Parameter(Mandatory)][System.Security.Cryptography.X509Certificates.X509Certificate2]$Certificate, [Parameter(Mandatory)][string]$StoreName, [string]$Location = 'CurrentUser')
    $store = [System.Security.Cryptography.X509Certificates.X509Store]::new($StoreName, $Location)
    $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
    $added = $false
    try {
        $existing = $store.Certificates.Find([System.Security.Cryptography.X509Certificates.X509FindType]::FindByThumbprint, $Certificate.Thumbprint, $false)
        if ($existing.Count -eq 0) {
            $store.Add([System.Security.Cryptography.X509Certificates.X509Certificate2]::new($Certificate.RawData))
            $added = $true
        }
    } finally { $store.Close() }
    return $added
}

function Remove-CertFromStore {
    param([Parameter(Mandatory)][string]$Thumbprint, [Parameter(Mandatory)][string]$StoreName, [string]$Location = 'CurrentUser')
    $removed = 0
    try {
        $store = [System.Security.Cryptography.X509Certificates.X509Store]::new($StoreName, $Location)
        $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
        try {
            foreach ($c in @($store.Certificates.Find([System.Security.Cryptography.X509Certificates.X509FindType]::FindByThumbprint, $Thumbprint, $false))) {
                $store.Remove($c); $removed++
            }
        } finally { $store.Close() }
    } catch { Write-Host "  [warn] 移除 $Location\$StoreName 证书失败：$($_.Exception.Message)" -ForegroundColor Yellow }
    return $removed
}

function Stop-ShijingAppProcesses {
    $procs = @(Get-Process -Name 'Shijing.App' -ErrorAction SilentlyContinue)
    foreach ($p in $procs) { try { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } catch {} }
    if ($procs.Count -gt 0) { Start-Sleep -Milliseconds 600 }
    return $procs.Count
}

function Close-AppProcess {
    param([int]$ProcessId)
    $p = Get-Process -Id $ProcessId -ErrorAction SilentlyContinue
    if (-not $p) { return }
    try { [void]$p.CloseMainWindow() } catch {}
    try { if (-not $p.WaitForExit(4000)) { Stop-Process -Id $ProcessId -Force -ErrorAction SilentlyContinue } } catch {}
}

function Get-PngDefaultProgId {
    # 记录用户当前 .png 默认处理程序（UserChoice），仅用于前后对比确认测试未改动默认关联。
    try { return [string](Get-ItemProperty -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.png\UserChoice' -ErrorAction Stop).ProgId }
    catch { return '' }
}

function Save-ScreenShot {
    param([string]$Path)
    try {
        Add-Type -AssemblyName System.Drawing
        $b = [ShijingMsixHelper]::GetVirtualScreenBounds()
        if ($b[2] -le 0 -or $b[3] -le 0) { return $false }
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
        $bmp = [System.Drawing.Bitmap]::new([int]$b[2], [int]$b[3])
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        try {
            $g.CopyFromScreen([int]$b[0], [int]$b[1], 0, 0, [System.Drawing.Size]::new([int]$b[2], [int]$b[3]))
            $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
        } finally { $g.Dispose(); $bmp.Dispose() }
        return (Test-Path -LiteralPath $Path)
    } catch {
        Write-Host "  [info] 截图失败（不阻塞测试）：$($_.Exception.Message)" -ForegroundColor DarkGray
        return $false
    }
}

function Wait-AppWindowTitle {
    param([Parameter(Mandatory)][int]$ProcessId, [Parameter(Mandatory)][string]$ExpectedTitle, [int]$TimeoutSec = 45)
    $out = [ordered]@{ TitleFound = $false; Titles = @(); Path = ''; Exited = $false }
    $start = Get-Date
    $seen = $false
    while (((Get-Date) - $start).TotalSeconds -lt $TimeoutSec) {
        $proc = Get-Process -Id $ProcessId -ErrorAction SilentlyContinue
        if ($proc) {
            $seen = $true
            $titles = @([ShijingMsixHelper]::GetVisibleWindowTitles($ProcessId))
            if ($titles.Count -gt 0) { $out.Titles = $titles }
            if ($titles -contains $ExpectedTitle) { $out.TitleFound = $true; break }
        } elseif ($seen -or ((Get-Date) - $start).TotalSeconds -gt 8) {
            $out.Exited = $true
            break
        }
        Start-Sleep -Milliseconds 400
    }
    $proc = Get-Process -Id $ProcessId -ErrorAction SilentlyContinue
    if ($proc) { try { $out.Path = [string]$proc.Path } catch {} }
    return [pscustomobject]$out
}

function Resolve-NewAppProcessId {
    # ActivateForFile/ActivateApplication 通常直接返回 PID；若返回 0，则用激活前后新出现的 Shijing.App 进程兜底。
    param([int]$ReturnedPid, [int[]]$BeforeIds = @(), [int]$TimeoutSec = 12)
    if ($ReturnedPid -gt 0) { return $ReturnedPid }
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        $new = @(Get-Process -Name 'Shijing.App' -ErrorAction SilentlyContinue | Where-Object { $BeforeIds -notcontains $_.Id } | Sort-Object StartTime)
        if ($new.Count -gt 0) { return [int]$new[0].Id }
        Start-Sleep -Milliseconds 300
    }
    return 0
}

function Invoke-FileActivation {
    param(
        [Parameter(Mandatory)][string]$Aumid,
        [Parameter(Mandatory)][string[]]$Files,
        [Parameter(Mandatory)][string]$ExpectedTitle,
        [Parameter(Mandatory)][string]$Label,
        [string]$ScreenshotName = '',
        [int]$TimeoutSec = 45
    )
    $info = [ordered]@{ Started = $false; Pid = 0; TitleFound = $false; Titles = @(); Path = ''; Error = '' }
    $beforeIds = @(Get-Process -Name 'Shijing.App' -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id)
    try { $returnedPid = [int][ShijingMsixHelper]::ActivateForFile($Aumid, [string[]]$Files, 'open') }
    catch { $info.Error = $_.Exception.Message; return [pscustomobject]$info }
    $activatedPid = Resolve-NewAppProcessId -ReturnedPid $returnedPid -BeforeIds $beforeIds
    if ($activatedPid -le 0) { $info.Error = 'ActivateForFile 未返回 PID，且未发现新的 Shijing.App 进程'; return [pscustomobject]$info }
    $info.Started = $true; $info.Pid = $activatedPid
    Write-Host "  [info] $Label：ActivateForFile 返回 PID=$returnedPid（采用 PID=$activatedPid）；等待窗口标题 `"$ExpectedTitle`"（最长 $TimeoutSec 秒）"
    $wait = Wait-AppWindowTitle -ProcessId $activatedPid -ExpectedTitle $ExpectedTitle -TimeoutSec $TimeoutSec
    $info.TitleFound = $wait.TitleFound; $info.Titles = @($wait.Titles); $info.Path = $wait.Path
    if ($info.TitleFound -and $ScreenshotName) {
        Start-Sleep -Milliseconds 900
        $shotPath = Join-Path $screenshotDir $ScreenshotName
        if (Save-ScreenShot -Path $shotPath) { Write-Host "  [info] 截图：$shotPath" }
    }
    Close-AppProcess -ProcessId $activatedPid
    return [pscustomobject]$info
}

function Invoke-LaunchActivation {
    param([Parameter(Mandatory)][string]$Aumid, [string]$Arguments = '', [Parameter(Mandatory)][string]$ExpectedTitle, [int]$TimeoutSec = 45)
    $info = [ordered]@{ Started = $false; Pid = 0; TitleFound = $false; Titles = @(); Path = ''; Error = '' }
    $beforeIds = @(Get-Process -Name 'Shijing.App' -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id)
    try { $returnedPid = [int][ShijingMsixHelper]::ActivateApplication($Aumid, $Arguments, 0) }
    catch { $info.Error = $_.Exception.Message; return [pscustomobject]$info }
    $activatedPid = Resolve-NewAppProcessId -ReturnedPid $returnedPid -BeforeIds $beforeIds
    if ($activatedPid -le 0) { $info.Error = 'ActivateApplication 未返回 PID，且未发现新的 Shijing.App 进程'; return [pscustomobject]$info }
    $info.Started = $true; $info.Pid = $activatedPid
    Write-Host "  [info] ActivateApplication 返回 PID=$returnedPid（采用 PID=$activatedPid）；参数：$Arguments"
    $wait = Wait-AppWindowTitle -ProcessId $activatedPid -ExpectedTitle $ExpectedTitle -TimeoutSec $TimeoutSec
    $info.TitleFound = $wait.TitleFound; $info.Titles = @($wait.Titles); $info.Path = $wait.Path
    Close-AppProcess -ProcessId $activatedPid
    return [pscustomobject]$info
}

function Install-Msix {
    param([Parameter(Mandatory)][string]$Path, [switch]$Update, [switch]$ForceShutdown, [Parameter(Mandatory)][System.Security.Cryptography.X509Certificates.X509Certificate2]$Certificate)
    $lastMessage = ''
    for ($attempt = 1; $attempt -le 4; $attempt++) {
        try {
            $params = @{ Path = $Path; ErrorAction = 'Stop' }
            if ($Update) { $params['Update'] = $true }
            if ($ForceShutdown) { $params['ForceApplicationShutdown'] = $true }
            Add-AppxPackage @params
            return [pscustomobject]@{ Success = $true; Attempt = $attempt; Error = '' }
        } catch {
            $lastMessage = $_.Exception.Message
            Write-Host "  [warn] Add-AppxPackage 第 $attempt 次失败：$lastMessage" -ForegroundColor Yellow
            $trustIssue = ($lastMessage -match '800B0109') -or ($lastMessage -match '不受信任') -or ($lastMessage -match 'not trusted') -or ($lastMessage -match 'untrusted') -or ($lastMessage -match '证书链')
            if (-not $trustIssue) { break }
            if ($attempt -eq 1) {
                # 实测（Win11 10.0.26300）：Add-AppxPackage 只认机器级证书存储；CurrentUser\TrustedPeople / CurrentUser\Root 均不能消除 0x800B0109。
                if (-not $script:IsAdmin) {
                    Write-Host "  [info] 自签包安装信任需要机器级证书存储：AppX 部署服务忽略 CurrentUser\TrustedPeople / CurrentUser\Root（实测 0x800B0109）。当前进程非管理员，无法写入 LocalMachine\TrustedPeople。" -ForegroundColor Yellow
                    Write-Host "  [info] 解决：以管理员身份运行本测试（会临时把公钥证书加入 LocalMachine\TrustedPeople 并在结束时移除），或由管理员预先把 CN=ShijingDev 公钥证书导入 LocalMachine\TrustedPeople。" -ForegroundColor Yellow
                    break
                }
                Write-Host "  [info] 证书信任不足（0x800B0109）：把公钥证书加入 LocalMachine\TrustedPeople（管理员；测试结束会移除）后重试。" -ForegroundColor Yellow
                try {
                    if (Add-CertToStore -Certificate $Certificate -StoreName 'TrustedPeople' -Location 'LocalMachine') {
                        $script:TrustChanges += @{ Location = 'LocalMachine'; Store = 'TrustedPeople'; Thumbprint = $Certificate.Thumbprint }
                    }
                } catch { Write-Host "  [warn] 加入 LocalMachine\TrustedPeople 失败：$($_.Exception.Message)" -ForegroundColor Yellow; break }
            } else { break }
        }
    }
    return [pscustomobject]@{ Success = $false; Attempt = 0; Error = $lastMessage }
}

function Invoke-Packaging {
    param([string]$TargetVersion, [switch]$DoBuild)
    # 注意：数组 splat（@array）是“位置参数”，不能用它传 -Name value；这里显式命名调用。
    if ($DoBuild) {
        Write-Host "  [info] tools\package.ps1 -Configuration $Configuration -Version $TargetVersion"
        & $packageScript -Configuration $Configuration -Version $TargetVersion
    } else {
        Write-Host "  [info] tools\package.ps1 -Configuration $Configuration -Version $TargetVersion -SkipBuild"
        & $packageScript -Configuration $Configuration -Version $TargetVersion -SkipBuild
    }
    if ($LASTEXITCODE -ne 0) { throw "package.ps1 失败（版本 $TargetVersion，退出码 $LASTEXITCODE）" }
    $info = Get-Content -Raw -LiteralPath (Join-Path $outDir 'last-package.json') -Encoding UTF8 | ConvertFrom-Json
    if ($info.Version -ne $TargetVersion) { throw "last-package.json 版本不符：$($info.Version) != $TargetVersion" }
    return $info
}

# ============================================================ 开始
New-Item -ItemType Directory -Force -Path $logsDir, $outDir, $screenshotDir | Out-Null
try { Start-Transcript -LiteralPath $logPath -Force | Out-Null; $script:TranscriptOn = $true } catch { Write-Host "[warn] 无法开始 transcript：$($_.Exception.Message)" }
$script:IsAdmin = Test-IsAdmin
try {
    Write-Host "=== 拾景 MSIX 验收（T16）：$packageName $Version -> $UpgradeVersion ===" -ForegroundColor Cyan
    Write-Host "  时间：$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')；配置：$Configuration；管理员：$($script:IsAdmin)"
    if (-not $script:IsAdmin) {
        Write-Host "  [warn] 非管理员会话：自签 MSIX 安装需要把 $publisher 公钥证书放进 LocalMachine\TrustedPeople（机器级信任）；CurrentUser 存储实测无效。" -ForegroundColor Yellow
        Write-Host "  [warn] 本次会完成预检/打包/签名（及未打包冒烟）；安装/激活/升级/卸载会记为 [环境阻塞]，退出码 2。" -ForegroundColor Yellow
        Write-Host "  [warn] 管理员验收：在管理员 PowerShell 中运行 tests\msix-test.ps1 -Configuration Release（失败可加 -KeepOnFailure；测试会自行添加并在结束时移除 LocalMachine\TrustedPeople 信任）。" -ForegroundColor Yellow
    }

    Write-Host "`n=== 0. 预检 ===" -ForegroundColor Cyan
    $makeappx = Find-SdkTool 'makeappx'
    $signtool = Find-SdkTool 'signtool'
    Check ($null -ne $makeappx) 'makeappx.exe 可用' '未找到（需要 Windows SDK 10 或 NuGet Microsoft.Windows.SDK.BuildTools）'
    Check ($null -ne $signtool) 'signtool.exe 可用' '未找到（需要 Windows SDK 10 或 NuGet Microsoft.Windows.SDK.BuildTools）'
    if ($makeappx) { Write-Host "  [info] makeappx：$makeappx" }
    if ($signtool) { Write-Host "  [info] signtool：$signtool" }
    if (-not $makeappx -or -not $signtool) { throw '缺少 makeappx/signtool，无法继续（见 docs\MSIX.md 依赖说明）' }
    $os = Get-CimInstance Win32_OperatingSystem
    Write-Host "  [info] 系统：$($os.Caption) $($os.Version)"
    Check ([Environment]::OSVersion.Version -ge [version]'10.0.17763.0') '系统版本 ≥ 10.0.17763.0（清单 MinVersion）'
    $unlock = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock' -ErrorAction SilentlyContinue
    $allowTrusted = if ($unlock) { $unlock.AllowAllTrustedApps } else { $null }
    $allowDev = if ($unlock) { $unlock.AllowDevelopmentWithoutDevLicense } else { $null }
    Write-Host "  [info] AppModelUnlock：AllowAllTrustedApps=$allowTrusted；AllowDevelopmentWithoutDevLicense=$allowDev（Windows 10 1803+ 默认允许签名包旁加载；测试不依赖开发者模式）"
    Check (Test-Path -LiteralPath (Join-Path $fixtures 'IMG_2.png')) '测试图片 tests\fixtures\IMG_2.png 存在'
    Check (Test-Path -LiteralPath $packageScript) 'tools\package.ps1 存在'

    # 清理既有同名包/进程，保证测试起点干净
    $killed = Stop-ShijingAppProcesses
    if ($killed -gt 0) { Write-Host "  [info] 启动前结束了 $killed 个残留 Shijing.App 进程" }
    $pre = @(Get-AppxPackage -Name $packageName -ErrorAction SilentlyContinue)
    if ($pre.Count -gt 0) {
        Write-Host "  [info] 发现旧包：$($pre[0].PackageFullName)，先卸载以保证测试起点干净"
        foreach ($p in $pre) { try { Remove-AppxPackage -Package $p.PackageFullName -ErrorAction Stop } catch { Write-Host "  [warn] 卸载旧包失败：$($_.Exception.Message)" -ForegroundColor Yellow } }
        Start-Sleep -Milliseconds 600
    }
    $preAfter = @(Get-AppxPackage -Name $packageName -ErrorAction SilentlyContinue)
    Check ($preAfter.Count -eq 0) '测试开始前系统里没有 Shijing.PhotoViewer（旧测试残留已清理）'
    $pngDefaultBefore = Get-PngDefaultProgId
    Write-Host "  [info] 当前 .png 默认 ProgId（测试前）：'$pngDefaultBefore'"

    $pkgInfo1 = Invoke-Packaging -TargetVersion $Version -DoBuild:$Build
    $pkg1 = [string]$pkgInfo1.MsixPath
    Check (Test-Path -LiteralPath $pkg1) "package.ps1 产出 $pkg1"
    Check ($pkgInfo1.Signed -eq $true) "0.1.0.0 包已签名（$($pkgInfo1.CertThumbprint)）"
    $item1 = Get-Item -LiteralPath $pkg1
    Write-Host "  [info] 包大小：$([math]::Round($item1.Length / 1MB, 2)) MB；SHA256：$($pkgInfo1.Sha256)"
    $cert = Get-ChildItem -Path 'Cert:\CurrentUser\My' -ErrorAction SilentlyContinue | Where-Object { $_.Thumbprint -eq $pkgInfo1.CertThumbprint } | Select-Object -First 1
    Check ($null -ne $cert -and $cert.HasPrivateKey) "签名证书在 CurrentUser\My（$($pkgInfo1.CertThumbprint)）"
    if (-not $cert) { throw '找不到签名证书，无法继续' }

    Write-Host "`n=== 1. 证书信任与安装 $Version ===" -ForegroundColor Cyan
    if (Add-CertToStore -Certificate $cert -StoreName 'TrustedPeople' -Location 'CurrentUser') {
        $script:TrustChanges += @{ Location = 'CurrentUser'; Store = 'TrustedPeople'; Thumbprint = $cert.Thumbprint }
        Write-Host "  [info] 已把 $publisher 公钥证书加入 CurrentUser\TrustedPeople（测试结束移除）"
    } else {
        Write-Host "  [info] CurrentUser\TrustedPeople 中已存在该证书"
    }
    $install1 = Install-Msix -Path $pkg1 -Certificate $cert
    if ($install1.Success) {
        Check $true "Add-AppxPackage 安装 $Version 成功"
    } elseif ((-not $script:IsAdmin) -and ($install1.Error -match '800B0109')) {
        # 环境阻塞（不是产品失败）：非管理员无法写 LocalMachine\TrustedPeople；AppX 部署服务不读 CurrentUser 存储。
        $script:EnvBlocked = $true
        Skip "Add-AppxPackage 安装 $Version（以及之后的激活/升级/卸载验收）" '环境阻塞：非管理员无法写入 LocalMachine\TrustedPeople（0x800B0109）；请用管理员 PowerShell 运行本脚本'
    } else {
        Check $false "Add-AppxPackage 安装 $Version 成功" "第 $($install1.Attempt) 次尝试失败：$($install1.Error)"
    }
    $expectedTitle = '拾景 — IMG_2.png'
    # ======== 以下到“默认关联未被修改”之前，都属于安装成功后的验收（需要管理员环境）；环境阻塞时整段跳过。 ========
    if ($install1.Success) {
    $script:PackageInstalled = $true

    $p1 = Get-AppxPackage -Name $packageName -ErrorAction Stop | Select-Object -First 1
    Check ($null -ne $p1) 'Get-AppxPackage 列出 Shijing.PhotoViewer'
    if (-not $p1) { throw '安装后 Get-AppxPackage 未列出 Shijing.PhotoViewer' }
    Check ($p1.Version.ToString() -eq $Version) "已安装版本为 $Version" "实际 $($p1.Version)"
    Check ($p1.Status.ToString() -eq 'Ok') '包状态为 Ok' "实际 $($p1.Status)"
    Check ($p1.Publisher -eq $publisher) "发布者为 $publisher" "实际 $($p1.Publisher)"
    Check (Test-Path -LiteralPath (Join-Path $p1.InstallLocation 'Shijing.App.exe')) '安装目录包含 Shijing.App.exe'
    Check (Test-Path -LiteralPath (Join-Path $p1.InstallLocation 'resources.pri')) '安装目录包含 resources.pri（包资源索引）'
    Check (-not (Test-Path -LiteralPath (Join-Path $p1.InstallLocation 'Shijing.App.pdb'))) '安装目录未包含 .pdb 符号文件'
    $pfn = [string]$p1.PackageFamilyName
    $aumid = "$pfn!App"
    Write-Host "  [info] PackageFullName：$($p1.PackageFullName)"
    Write-Host "  [info] PackageFamilyName：$pfn"
    Write-Host "  [info] AUMID：$aumid"
    Write-Host "  [info] InstallLocation：$($p1.InstallLocation)"
    $script:Result.PackageFullName1 = [string]$p1.PackageFullName
    $script:Result.Aumid = $aumid

    Write-Host "`n=== 2. 文件激活（$Version） ===" -ForegroundColor Cyan
    Remove-Item -LiteralPath $activationDir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $activationDir | Out-Null
    $actFile = Join-Path $activationDir 'IMG_2.png'
    Copy-Item -LiteralPath (Join-Path $fixtures 'IMG_2.png') -Destination $actFile -Force
    Copy-Item -LiteralPath (Join-Path $fixtures 'IMG_1.jpg') -Destination (Join-Path $activationDir 'IMG_1.jpg') -Force
    [void](Stop-ShijingAppProcesses)
    $act1 = Invoke-FileActivation -Aumid $aumid -Files @($actFile) -ExpectedTitle $expectedTitle -Label "0.1.0.0 单文件激活" -ScreenshotName "activation-$Version.png" -TimeoutSec $ActivationTimeoutSec
    if (-not $act1.Started) {
        Check $false "ActivateForFile 启动应用（$Version）" $act1.Error
    } else {
        Check $true "ActivateForFile 返回进程 PID=$($act1.Pid)"
        Check $act1.TitleFound "文件激活窗口标题为 `"$expectedTitle`"" "实际可见窗口标题：$($act1.Titles -join ' | ')"
        if ($act1.Path) { Check $act1.Path.StartsWith([string]$p1.InstallLocation, [System.StringComparison]::OrdinalIgnoreCase) '激活进程的映像路径位于安装目录（确为打包实例）' "实际 Path：$($act1.Path)" }
        else { Skip '激活进程映像路径位于安装目录' '（无法读取进程 Path，可能受权限限制）' }
        Write-Host "  [info] 激活进程 Path：$($act1.Path)；标题：$($act1.Titles -join ' | ')"
    }
    $script:Result.Activation1 = $act1

    Write-Host "`n=== 2b. 附加激活检查（多文件顺序 / Launch 参数） ===" -ForegroundColor Cyan
    $multiA = Invoke-FileActivation -Aumid $aumid -Files @($actFile, (Join-Path $activationDir 'IMG_1.jpg')) -ExpectedTitle $expectedTitle -Label '多文件激活 [IMG_2.png, IMG_1.jpg]' -TimeoutSec $ActivationTimeoutSec
    if (-not $multiA.Started) { Skip '多文件激活（临时列表，首项为 IMG_2.png）' "ActivateForFile 失败：$($multiA.Error)" }
    else { Check $multiA.TitleFound '多文件激活：临时列表首项为 IMG_2.png（保持激活顺序）' "实际标题：$($multiA.Titles -join ' | ')" }
    $multiB = Invoke-FileActivation -Aumid $aumid -Files @((Join-Path $activationDir 'IMG_1.jpg'), $actFile) -ExpectedTitle '拾景 — IMG_1.jpg' -Label '多文件激活 [IMG_1.jpg, IMG_2.png]' -TimeoutSec $ActivationTimeoutSec
    if (-not $multiB.Started) { Skip '多文件激活（顺序反转，首项为 IMG_1.jpg）' "ActivateForFile 失败：$($multiB.Error)" }
    else { Check $multiB.TitleFound '多文件激活：临时列表首项为 IMG_1.jpg（顺序随激活参数）' "实际标题：$($multiB.Titles -join ' | ')" }
    $launchArgs = "--quick --no-storage --open `"$(Join-Path $activationDir 'IMG_1.jpg')`""
    $launchA = Invoke-LaunchActivation -Aumid $aumid -Arguments $launchArgs -ExpectedTitle '拾景 — IMG_1.jpg' -TimeoutSec $ActivationTimeoutSec
    if (-not $launchA.Started) { Skip 'Launch 激活（ActivateApplication 传 --open 参数）' "ActivateApplication 失败/不支持：$($launchA.Error)" }
    else { Check $launchA.TitleFound 'Launch 激活：Arguments 中的 --open IMG_1.jpg 被合并并显示' "实际标题：$($launchA.Titles -join ' | ')" }
    $script:Result.MultiFileA = $multiA; $script:Result.MultiFileB = $multiB; $script:Result.Launch = $launchA

    Write-Host "`n=== 3. 打包并升级到 $UpgradeVersion ===" -ForegroundColor Cyan
    $pkgInfo2 = Invoke-Packaging -TargetVersion $UpgradeVersion
    $pkg2 = [string]$pkgInfo2.MsixPath
    Check (Test-Path -LiteralPath $pkg2) "package.ps1 产出 $pkg2"
    Check ($pkgInfo2.Signed -eq $true) "$UpgradeVersion 包已签名"
    [void](Stop-ShijingAppProcesses)
    $install2 = Install-Msix -Path $pkg2 -Update -ForceShutdown -Certificate $cert
    Check $install2.Success "Add-AppxPackage -Update -ForceApplicationShutdown 升级到 $UpgradeVersion 成功" "第 $($install2.Attempt) 次尝试失败：$($install2.Error)"
    if (-not $install2.Success) { throw "升级到 $UpgradeVersion 失败：$($install2.Error)" }
    $p2 = Get-AppxPackage -Name $packageName -ErrorAction Stop | Select-Object -First 1
    if (-not $p2) { Check $false "升级后 Get-AppxPackage 仍列出 $packageName" ''; throw '升级后找不到包' }
    $allPkgs = @(Get-AppxPackage -Name $packageName -ErrorAction SilentlyContinue)
    Check ($p2.Version.ToString() -eq $UpgradeVersion) "升级后 Get-AppxPackage 版本为 $UpgradeVersion" "实际 $($p2.Version)"
    Check ($allPkgs.Count -eq 1) '升级后同名包只有 1 个（旧版本已替换）' "实际 $($allPkgs.Count) 个：$($allPkgs | ForEach-Object { $_.PackageFullName } | Out-String)"
    Check (Test-Path -LiteralPath (Join-Path $p2.InstallLocation 'Shijing.App.exe')) "升级后安装目录（$($p2.InstallLocation)）包含 Shijing.App.exe"
    Write-Host "  [info] 升级后 PackageFullName：$($p2.PackageFullName)"
    $script:Result.PackageFullName2 = [string]$p2.PackageFullName

    Write-Host "`n=== 4. 升级后再次文件激活（$UpgradeVersion） ===" -ForegroundColor Cyan
    $act2 = Invoke-FileActivation -Aumid $aumid -Files @($actFile) -ExpectedTitle $expectedTitle -Label "0.1.0.1 单文件激活" -ScreenshotName "activation-$UpgradeVersion.png" -TimeoutSec $ActivationTimeoutSec
    if (-not $act2.Started) { Check $false "升级后 ActivateForFile 启动应用（$UpgradeVersion）" $act2.Error }
    else {
        Check $act2.TitleFound "升级后文件激活窗口标题为 `"$expectedTitle`"" "实际可见窗口标题：$($act2.Titles -join ' | ')"
        if ($act2.Path) { Check $act2.Path.StartsWith([string]$p2.InstallLocation, [System.StringComparison]::OrdinalIgnoreCase) "升级后激活进程映像路径位于新版本安装目录（$UpgradeVersion）" "实际 Path：$($act2.Path)" }
        else { Skip '升级后激活进程映像路径位于安装目录' '（无法读取进程 Path）' }
    }
    $script:Result.Activation2 = $act2

    Write-Host "`n=== 5. 卸载 ===" -ForegroundColor Cyan
    [void](Stop-ShijingAppProcesses)
    $fullNameToRemove = [string]$p2.PackageFullName
    Remove-AppxPackage -Package $fullNameToRemove -ErrorAction Stop
    Start-Sleep -Milliseconds 800
    $remaining = @(Get-AppxPackage -Name $packageName -ErrorAction SilentlyContinue)
    Check ($remaining.Count -eq 0) 'Remove-AppxPackage 后 Get-AppxPackage 不再返回 Shijing.PhotoViewer' "仍存在：$($remaining | ForEach-Object { $_.PackageFullName } | Out-String)"
    $script:PackageInstalled = $false
    } # end if ($install1.Success) —— 安装成功后的验收

    Write-Host "`n=== 6. 默认关联未被修改 ===" -ForegroundColor Cyan
    $pngDefaultAfter = Get-PngDefaultProgId
    Check ($pngDefaultAfter -eq $pngDefaultBefore) '测试前后 .png 默认 ProgId 不变（未修改系统默认图片关联）' "测试前：'$pngDefaultBefore'；测试后：'$pngDefaultAfter'"

    if (-not $SkipUnpackagedSmoke) {
        Write-Host "`n=== 7. 未打包 exe 冒烟（命令行兼容） ===" -ForegroundColor Cyan
        $exePath = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe"
        if (-not (Test-Path -LiteralPath $exePath)) { Skip '未打包 exe 冒烟' "找不到 $exePath" }
        else {
            [void](Stop-ShijingAppProcesses)
            $smokeArgs = @('--quick', '--open', (Join-Path $activationDir 'IMG_2.png'), '--no-storage')
            $smoke = Start-Process -FilePath $exePath -ArgumentList $smokeArgs -PassThru
            $smokeWait = Wait-AppWindowTitle -ProcessId $smoke.Id -ExpectedTitle $expectedTitle -TimeoutSec 30
            Check $smokeWait.TitleFound "未打包 exe 命令行 --quick --open IMG_2.png --no-storage 仍显示 `"$expectedTitle`"" "实际标题：$($smokeWait.Titles -join ' | ')"
            Close-AppProcess -ProcessId $smoke.Id
            $script:Result.UnpackagedSmoke = $smokeWait
        }
    }
} catch {
    $script:Fail++
    $script:Failed.Add("异常中止：$($_.Exception.Message)")
    Write-Host "`n[FAIL] 测试异常中止：$($_.Exception.Message)" -ForegroundColor Red
} finally {
    Write-Host "`n=== 清理 ===" -ForegroundColor Cyan
    try { $n = Stop-ShijingAppProcesses; if ($n -gt 0) { Write-Host "  [info] 结束残留 Shijing.App 进程：$n 个" } } catch { Write-Host "  [warn] 结束进程失败：$($_.Exception.Message)" -ForegroundColor Yellow }
    if ($script:PackageInstalled -and -not $KeepOnFailure) {
        try {
            $left = @(Get-AppxPackage -Name $packageName -ErrorAction SilentlyContinue)
            foreach ($p in $left) { Remove-AppxPackage -Package $p.PackageFullName -ErrorAction Stop; Write-Host "  [info] 已卸载残留包：$($p.PackageFullName)" }
            $script:PackageInstalled = $false
        } catch { Write-Host "  [warn] 卸载残留包失败：$($_.Exception.Message)" -ForegroundColor Yellow }
    } elseif ($script:PackageInstalled -and $KeepOnFailure) {
        Write-Host "  [info] -KeepOnFailure：保留已安装的包（便于排查），下次运行测试开始时会清理"
    }
    # 仅移除本测试添加的证书信任（不删除 CurrentUser\My 里的签名证书本身）
    for ($i = $script:TrustChanges.Count - 1; $i -ge 0; $i--) {
        $t = $script:TrustChanges[$i]
        $removed = Remove-CertFromStore -Thumbprint $t.Thumbprint -StoreName $t.Store -Location $t.Location
        Write-Host "  [info] 移除 $($t.Location)\$($t.Store) 中测试证书（$($t.Thumbprint)）：$removed 个"
    }
    try { if (Test-Path -LiteralPath $activationDir) { Remove-Item -LiteralPath $activationDir -Recurse -Force } } catch { Write-Host "  [warn] 删除 activation 临时目录失败：$($_.Exception.Message)" -ForegroundColor Yellow }
}

Write-Host "`n=== 结果 ===" -ForegroundColor Cyan
Write-Host ("通过 {0}，失败 {1}，跳过 {2}" -f $script:Pass, $script:Fail, $script:SkipCount)
if ($script:EnvBlocked) {
    Write-Host "`n=== 环境阻塞（不是产品失败）===" -ForegroundColor Yellow
    Write-Host "当前会话是非管理员令牌：AppX 部署服务只校验机器级证书存储，自签 MSIX 安装需要 $publisher 公钥证书位于 LocalMachine\TrustedPeople（本会话写入被拒绝）。" -ForegroundColor Yellow
    Write-Host "安装/文件激活/升级/卸载未在本会话验证，已记为 SKIP（退出码 2），不视为通过。" -ForegroundColor Yellow
    Write-Host "管理员验收命令（PowerShell）：" -ForegroundColor Yellow
    Write-Host "  & '$PSCommandPath' -Configuration $Configuration" -ForegroundColor Yellow
    Write-Host "  # 失败排查可加 -KeepOnFailure；测试会自行把证书加入 LocalMachine\TrustedPeople 并在 finally 移除" -ForegroundColor Yellow
    Write-Host "  # 也可从普通 PowerShell 触发 UAC（需在桌面点 '是'）：" -ForegroundColor Yellow
    Write-Host "  Start-Process pwsh -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File','$PSCommandPath','-Configuration','$Configuration'" -ForegroundColor Yellow
}
if ($script:Failed.Count -gt 0) {
    Write-Host '失败项：' -ForegroundColor Red
    $script:Failed | ForEach-Object { Write-Host "  - $_" -ForegroundColor Red }
}
$script:Result.Timestamp = (Get-Date).ToString('o')
$script:Result.Configuration = $Configuration
$script:Result.Version = $Version
$script:Result.UpgradeVersion = $UpgradeVersion
$script:Result.Pass = $script:Pass
$script:Result.Fail = $script:Fail
$script:Result.Skip = $script:SkipCount
$script:Result.EnvironmentBlocked = $script:EnvBlocked
$script:Result.IsAdmin = $script:IsAdmin
$script:Result.Failed = @($script:Failed)
$script:Result.Log = $logPath
try { [System.IO.File]::WriteAllText((Join-Path $outDir 'msix-test-result.json'), ($script:Result | ConvertTo-Json -Depth 6), [System.Text.UTF8Encoding]::new($false)) } catch { Write-Host "  [warn] 写结果 JSON 失败：$($_.Exception.Message)" -ForegroundColor Yellow }
Write-Host "结果 JSON：$(Join-Path $outDir 'msix-test-result.json')"
Write-Host "日志：$logPath"
if ($script:TranscriptOn) { try { Stop-Transcript | Out-Null } catch {} }
if ($script:Fail -gt 0) { exit 1 } elseif ($script:EnvBlocked) { exit 2 } else { exit 0 }
