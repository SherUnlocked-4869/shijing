# 拾景 UI 自动化辅助：通过应用内 --automation 文件通道驱动真实窗口（不需要桌面会话解锁）。
$script:AutoDir = $null

function Set-AutomationDir {
    param([Parameter(Mandatory=$true)][string]$Directory)
    $script:AutoDir = $Directory
}

function Send-AutoCommand {
    param([Parameter(Mandatory=$true)][string]$Command, [int]$TimeoutMs = 15000)
    if (-not $script:AutoDir) { throw 'Automation dir not set' }
    $ackPath = Join-Path $script:AutoDir 'ack.txt'
    $seq = 1
    if (Test-Path $ackPath) {
        $first = Get-Content $ackPath -TotalCount 1 -ErrorAction SilentlyContinue
        if ($first -match '^\d+$') { $seq = [int]$first + 1 }
    }
    [System.IO.File]::WriteAllText((Join-Path $script:AutoDir 'cmd.txt'), "$seq`n$Command", [System.Text.UTF8Encoding]::new($false))
    $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 40
        $ack = Get-Content $ackPath -ErrorAction SilentlyContinue
        if ($ack -and $ack[0] -eq "$seq") {
            $msg = ($ack | Select-Object -Skip 2) -join ' '
            return [pscustomobject]@{ Seq = $seq; Ok = ($ack[1] -eq 'OK'); Message = $msg }
        }
    }
    throw "automation timeout (seq $seq): $Command"
}

function Get-AutomationState {
    $r = Send-AutoCommand -Command 'state'
    if (-not $r.Ok) { throw "state command failed: $($r.Message)" }
    $h = @{}
    Get-Content (Join-Path $script:AutoDir 'state.txt') -Encoding UTF8 | ForEach-Object {
        $i = $_.IndexOf('=')
        if ($i -gt 0) { $h[$_.Substring(0, $i)] = $_.Substring($i + 1) }
    }
    return $h
}

function Wait-AutomationState {
    param([Parameter(Mandatory=$true)][scriptblock]$Condition, [int]$TimeoutMs = 10000, [string]$Label = 'condition')
    $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
    $last = $null
    do {
        $last = Get-AutomationState
        if (& $Condition $last) { return $last }
        Start-Sleep -Milliseconds 80
    } while ((Get-Date) -lt $deadline)
    $keys = 'entries','entriesComplete','selectedIndex','presentedIndex','selectedName','presentedName','hasFrame','loadingTarget','loadingDetail','errorContext','emptyKind','grid','quality','scale','fitMode'
    $summary = ($keys | ForEach-Object { "$_=$($last[$_])" }) -join ' '
    throw "timeout waiting for $Label ($summary)"
}

function Quote-Arg {
    param([string]$Value)
    if ($Value -match '[\s"]') { return '"' + ($Value -replace '"', '\"') + '"' }
    return $Value
}

function Start-ShijingApp {
    param([Parameter(Mandatory=$true)][string]$Exe, [string[]]$Arguments = @(), [string]$LocalAppData = '', [string]$AutomationDir = '', [int]$StartDelayMs = 150)
    if ($LocalAppData) { $env:LOCALAPPDATA = $LocalAppData }
    if ($AutomationDir) {
        Remove-Item -LiteralPath $AutomationDir -Recurse -Force -ErrorAction SilentlyContinue
        New-Item -ItemType Directory -Force -Path $AutomationDir | Out-Null
        Set-AutomationDir $AutomationDir
        $Arguments = @($Arguments) + @('--automation', (Quote-Arg $AutomationDir))
    }
    $argLine = ($Arguments | ForEach-Object { Quote-Arg $_ }) -join ' '
    $proc = Start-Process -FilePath $Exe -ArgumentList $argLine -PassThru
    Start-Sleep -Milliseconds $StartDelayMs
    return $proc
}

function Close-ShijingApp {
    param($Process)
    try { $null = Send-AutoCommand -Command 'quit' -TimeoutMs 4000 } catch {}
    if ($Process -and -not $Process.HasExited) {
        if (-not $Process.WaitForExit(2500)) { try { $Process.Kill() } catch {} }
    }
    Start-Sleep -Milliseconds 250
}
