<#
.SYNOPSIS
  构建并运行拾景缓存/性能模块测试（tests/CacheTests）。

.DESCRIPTION
  默认用 Visual Studio 17 2022 生成器配置到 out/cache（-A x64），构建 Release，
  然后运行 out/cache/bin/Release/CacheTests.exe，打印每个用例和 SUMMARY。

  测试只使用 out/cache/test-temp 下的临时目录；不会读取或修改真实用户缓存。
  与 tests/WicDecodeTest/run_tests.ps1 一样，cmake/MSBuild 在去重后的子进程环境中启动，
  避免 NO_PROXY 与 no_proxy 仅大小写不同导致 MSBuild 的 CL 任务崩溃。

.PARAMETER BuildDir   构建目录，默认 <repo>/out/cache
.PARAMETER Config     配置，默认 Release
.PARAMETER Generator  生成器，默认 "Visual Studio 17 2022"
.PARAMETER Rebuild     先删除构建目录再配置
.PARAMETER NoRun       只构建，不运行测试
.EXAMPLE
  tests/CacheTests/run-tests.ps1 -Config Debug -Rebuild
#>
[CmdletBinding()]
param(
    [string]$BuildDir = "",
    [string]$Config = "Release",
    [string]$Generator = "Visual Studio 17 2022",
    [switch]$Rebuild,
    [switch]$NoRun
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = (Resolve-Path (Join-Path $here "..\..")).Path
if (-not $BuildDir) { $BuildDir = Join-Path $repo "out\cache" }
$BuildDir = [System.IO.Path]::GetFullPath($BuildDir)

function Invoke-CleanEnv {
    param([string]$Exe, [string]$Arguments)
    $psi = [System.Diagnostics.ProcessStartInfo]::new($Exe, $Arguments)
    $psi.UseShellExecute = $false
    # 用大小写不敏感的字典重建环境块，消除仅大小写不同的重复变量。
    $psi.EnvironmentVariables.Clear()
    $vars = [System.Environment]::GetEnvironmentVariables()
    foreach ($key in $vars.Keys) { $psi.EnvironmentVariables[[string]$key] = [string]$vars[$key] }
    $proc = [System.Diagnostics.Process]::Start($psi)
    $proc.WaitForExit()
    return $proc.ExitCode
}

$cmake = (Get-Command cmake -ErrorAction Stop).Source
if ($Rebuild -and (Test-Path $BuildDir)) {
    $resolved = (Resolve-Path $BuildDir).Path
    if (-not $resolved.StartsWith($repo + [System.IO.Path]::DirectorySeparatorChar, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to remove BuildDir outside repository: $resolved"
    }
    Remove-Item -Recurse -Force $resolved
}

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

$exe = Join-Path $BuildDir "bin\$Config\CacheTests.exe"
if (-not (Test-Path $exe)) {
    $exe = Get-ChildItem -Path $BuildDir -Recurse -Filter CacheTests.exe -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($exe) { $exe = $exe.FullName }
}
if (-not $exe -or -not (Test-Path $exe)) { Write-Host "CacheTests.exe not found under $BuildDir"; exit 1 }
if ($NoRun) { Write-Host "BUILD OK: $exe"; exit 0 }

Write-Host "== run: $exe"
& $exe
$testCode = $LASTEXITCODE
Write-Host "== CacheTests exit code: $testCode"
exit $testCode
