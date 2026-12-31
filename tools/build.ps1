[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Debug',
    [ValidateSet('x64')][string]$Platform = 'x64',
    [switch]$SkipRestore
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$sln = Join-Path $root 'Shijing.sln'
$logDir = Join-Path $root 'out\logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$msbuild = $null
if (Test-Path $vswhere) {
    $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    if ($install) {
        $candidate = Join-Path $install 'MSBuild\Current\Bin\amd64\MSBuild.exe'
        if (Test-Path $candidate) { $msbuild = $candidate }
    }
}
if (-not $msbuild) {
    $fallback = Join-Path $root 'out\msbuild-clean.cmd'
    if (Test-Path $fallback) { $msbuild = $fallback } else { throw '未找到 MSBuild（需要 Visual Studio 2022 或 Build Tools 的 C++ 工具链）。' }
}
if (-not (Test-Path $sln)) { throw "未找到解决方案：$sln" }

# 本机环境常同时携带 NO_PROXY/no_proxy 等大小写重复变量，MSVC 的 CL 任务会因此抛 MSB6001。
# 仅清理子进程 cmd 的变量副本，不修改系统/用户环境。
$cmdFile = Join-Path $root "out\msbuild-$Configuration-$Platform.cmd"
$cmdLines = @(
    '@echo off',
    'set "no_proxy="',
    'set "http_proxy="',
    'set "https_proxy="',
    'set "all_proxy="',
    'pushd "%~dp0.."',
    'set "SolutionDir=%CD%\"',
    ''
)
if (-not $SkipRestore) {
    $cmdLines += "`"$msbuild`" Shijing.sln /t:Restore /p:Configuration=$Configuration /p:Platform=$Platform /nologo /v:minimal"
    $cmdLines += 'if errorlevel 1 exit /b %errorlevel%'
}
$cmdLines += "`"$msbuild`" Shijing.sln /t:Build /p:Configuration=$Configuration /p:Platform=$Platform /nologo /v:minimal"
$cmdLines += 'exit /b %errorlevel%'
Set-Content -LiteralPath $cmdFile -Value $cmdLines -Encoding ASCII

$log = Join-Path $logDir "build-$Configuration.log"
Write-Host "[build] $Configuration | $Platform | $(if($SkipRestore){'跳过还原'}else{'还原并编译'})"
& cmd.exe /d /c "`"$cmdFile`"" 2>&1 | Tee-Object -FilePath $log | Select-Object -Last 40
$code = $LASTEXITCODE
if ($code -ne 0) {
    Write-Host "[build] 失败（退出码 $code）。完整日志：$log" -ForegroundColor Red
    exit $code
}
$exe = Join-Path $root "out\$Configuration\$Platform\app\Shijing.App.exe"
Write-Host "[build] 成功：$exe" -ForegroundColor Green
Write-Host "[build] 日志：$log"
exit 0
