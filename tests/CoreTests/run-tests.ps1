param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug'
)

# 在本机部分会话中，进程环境块同时含 NO_PROXY/no_proxy 等仅大小写不同的重复项，
# MSBuild 调用 CL 时会因 Hashtable 重复键失败。本脚本为子进程重建去重后的环境，
# 不改动系统设置，然后从仓库根执行与交接书相同的 CMake/CTest 命令。
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

function Invoke-CleanProcess {
    param(
        [Parameter(Mandatory = $true)][string]$File,
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [Parameter(Mandatory = $true)][string]$WorkingDirectory
    )
    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $File
    foreach ($argument in $Arguments) { $psi.ArgumentList.Add($argument) }
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = $WorkingDirectory
    $variables = [System.Environment]::GetEnvironmentVariables()
    $psi.Environment.Clear()
    foreach ($key in $variables.Keys) { $psi.Environment[[string]$key] = [string]$variables[$key] }
    $process = [System.Diagnostics.Process]::Start($psi)
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $process.WaitForExit()
    return [pscustomobject]@{ Output = $stdout.Result; Error = $stderr.Result; ExitCode = $process.ExitCode }
}

function Invoke-Step {
    param([string]$Title, [string]$File, [string[]]$Arguments)
    Write-Host "== $Title =="
    $result = Invoke-CleanProcess -File $File -Arguments $Arguments -WorkingDirectory $repoRoot
    if ($result.Output) { Write-Host $result.Output.TrimEnd() }
    if ($result.Error) { Write-Host $result.Error.TrimEnd() }
    if ($result.ExitCode -ne 0) {
        Write-Host "$Title failed with exit code $($result.ExitCode)"
        exit $result.ExitCode
    }
}

Push-Location $repoRoot
try {
    Invoke-Step 'configure' 'cmake' @('-S', 'tests/CoreTests', '-B', 'out/core', '-G', 'Visual Studio 17 2022', '-A', 'x64')
    Invoke-Step 'build' 'cmake' @('--build', 'out/core', '--config', $Configuration)
    Invoke-Step 'ctest' 'ctest' @('--test-dir', 'out/core', '-C', $Configuration, '--output-on-failure')
} finally {
    Pop-Location
}
