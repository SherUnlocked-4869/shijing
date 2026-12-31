<#
.SYNOPSIS
  构建并运行拾景 WIC 解码器测试（tests/WicDecodeTest）。

.DESCRIPTION
  默认用 Visual Studio 17 2022 生成器配置到 out/wic-agent（-A x64），构建 Debug，
  然后运行 out/wic-agent/bin/Debug/WicDecodeTest.exe，参数为 tests/fixtures。

  本机注意：MSBuild 的 CL 任务会因进程环境块里同时存在 NO_PROXY 与 no_proxy
  （仅大小写不同）而抛 ArgumentException 崩溃。脚本在“去重后的子进程环境”里启动
  cmake/MSBuild（不修改系统或当前用户的环境变量）。

  生成器默认是 Visual Studio 17 2022。若 MSBuild 不可用，可在已加载 MSVC 环境的
  命令行里用 -Generator "NMake Makefiles"（本机中文路径下 NMake 有编码问题，不推荐）。

.PARAMETER BuildDir   构建目录，默认 <repo>/out/wic-agent
.PARAMETER Config     配置，默认 Debug
.PARAMETER Fixtures   样本目录，默认 <repo>/tests/fixtures
.PARAMETER Generator  生成器，默认 "Visual Studio 17 2022"
.PARAMETER Rebuild     先删除构建目录再配置
.PARAMETER NoRun       只构建，不运行测试
#>
[CmdletBinding()]
param(
    [string]$BuildDir = "",
    [string]$Config = "Debug",
    [string]$Fixtures = "",
    [string]$Generator = "Visual Studio 17 2022",
    [switch]$Rebuild,
    [switch]$NoRun
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = (Resolve-Path (Join-Path $here "..\..")).Path
if (-not $BuildDir) { $BuildDir = Join-Path $repo "out\wic-agent" }
if (-not $Fixtures) { $Fixtures = Join-Path $repo "tests\fixtures" }

function Invoke-CleanEnv {
    param([string]$Exe, [string]$Arguments)
    $psi = [System.Diagnostics.ProcessStartInfo]::new($Exe, $Arguments)
    $psi.UseShellExecute = $false
    # 用大小写不敏感的字典重建环境块，消除仅大小写不同的重复变量
    # （NO_PROXY / no_proxy），否则 MSBuild 的 CL 任务会抛 ArgumentException。
    $psi.EnvironmentVariables.Clear()
    $vars = [System.Environment]::GetEnvironmentVariables()
    foreach ($key in $vars.Keys) { $psi.EnvironmentVariables[[string]$key] = [string]$vars[$key] }
    $proc = [System.Diagnostics.Process]::Start($psi)
    $proc.WaitForExit()
    return $proc.ExitCode
}

$cmake = (Get-Command cmake -ErrorAction Stop).Source
if ($Rebuild -and (Test-Path $BuildDir)) { Remove-Item -Recurse -Force $BuildDir }

$configure = "-S `"$here`" -B `"$BuildDir`" -G `"$Generator`""
if ($Generator -like "Visual Studio*") {
    $configure += " -A x64"
} else {
    $configure += " -DCMAKE_BUILD_TYPE=$Config"
}
Write-Host "== configure: cmake $configure"
$code = Invoke-CleanEnv -Exe $cmake -Arguments $configure
if ($code -ne 0) { Write-Host "CONFIGURE FAILED (exit $code)"; exit 1 }

Write-Host "== build: cmake --build `"$BuildDir`" --config $Config"
$code = Invoke-CleanEnv -Exe $cmake -Arguments "--build `"$BuildDir`" --config $Config"
if ($code -ne 0) { Write-Host "BUILD FAILED (exit $code)"; exit 1 }

$exe = Get-ChildItem -Path $BuildDir -Recurse -Filter WicDecodeTest.exe -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $exe) { Write-Host "WicDecodeTest.exe not found under $BuildDir"; exit 1 }
if ($NoRun) { Write-Host "BUILD OK: $($exe.FullName)"; exit 0 }

Write-Host "== run: $($exe.FullName) `"$Fixtures`""
& $exe.FullName $Fixtures
$testCode = $LASTEXITCODE
Write-Host "== WicDecodeTest exit code: $testCode"
exit $testCode
