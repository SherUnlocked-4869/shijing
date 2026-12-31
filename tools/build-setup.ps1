# 构建「拾景」Windows Setup 安装包（NSIS，按当前用户安装，无需管理员/UAC）。
# 用法：pwsh -File tools\build-setup.ps1 -Configuration Release -Version 0.1.0
# 产物：out\setup\Shijing-Setup-<Version>-x64.exe 与 last-setup.json
[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '0.1.0',
    [string]$Makensis = '',
    [string]$VcRuntimeDir = '',
    [switch]$SkipBuild,
    [switch]$SkipVcRuntime,
    [string]$OutDir = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $OutDir) { $OutDir = Join-Path $root 'out\setup' }
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$logDir = Join-Path $root 'out\logs'; New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$log = Join-Path $logDir 'setup-build.log'
function Write-Note([string]$m) { Write-Host "[setup] $m" }

if (-not $SkipBuild) {
    Write-Note "构建应用：$Configuration x64"
    $buildOut = & pwsh -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\build.ps1') -Configuration $Configuration -Platform x64 2>&1
    $buildCode = $LASTEXITCODE
    $buildOut | Set-Content -LiteralPath (Join-Path $logDir "setup-build-app-$Configuration.log") -Encoding UTF8
    if ($buildCode -ne 0) { throw "应用构建失败（exit $buildCode），见 out\logs\setup-build-app-$Configuration.log" }
}
$appDir = Join-Path $root "out\$Configuration\x64\app"
if (-not (Test-Path -LiteralPath (Join-Path $appDir 'Shijing.App.exe'))) { throw "未找到应用产物：$appDir\Shijing.App.exe（先运行 tools\build.ps1）" }

# ---- NSIS 编译器 ----
if (-not $Makensis) {
    $cands = @(
        (Get-Command makensis.exe -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source),
        (Get-Command makensis -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source),
        'D:\tools\nsis\makensis.exe',
        'C:\Program Files (x86)\NSIS\makensis.exe',
        'C:\Program Files\NSIS\makensis.exe'
    ) | Where-Object { $_ -and (Test-Path -LiteralPath $_) }
    if (-not $cands) { throw '未找到 makensis.exe（NSIS 3.x）；请安装 NSIS 或用 -Makensis 指定' }
    $Makensis = $cands[0]
}
if (-not (Test-Path -LiteralPath $Makensis)) { throw "makensis 不存在：$Makensis" }
Write-Note "makensis: $Makensis"

# ---- staging ----
$stage = Join-Path $OutDir 'stage'
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null
$excludeExt = @('.pdb', '.ipdb', '.iobj', '.ilk', '.lib', '.exp')
$files = Get-ChildItem -LiteralPath $appDir -Recurse -File | Where-Object { $excludeExt -notcontains $_.Extension.ToLowerInvariant() }
foreach ($f in $files) {
    $rel = $f.FullName.Substring($appDir.Length).TrimStart('\')
    $dest = Join-Path $stage $rel
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dest) | Out-Null
    Copy-Item -LiteralPath $f.FullName -Destination $dest -Force
}
$iconSrc = Join-Path $root 'packaging\assets\Shijing.ico'
if (-not (Test-Path -LiteralPath $iconSrc)) { throw "缺少图标：$iconSrc" }
Copy-Item -LiteralPath $iconSrc -Destination (Join-Path $stage 'Shijing.ico') -Force
Write-Note "staging：$($files.Count) 个应用文件 + Shijing.ico -> $stage"

# ---- VC++ 运行库（app-local）----
$vcRuntime = [ordered]@{ Included = $false; Source = ''; Files = @() }
if (-not $SkipVcRuntime) {
    if (-not $VcRuntimeDir) {
        $vsCandidates = @()
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            try { $vsCandidates += (& $vswhere -latest -products * -property installationPath 2>$null) } catch {}
        }
        $vsCandidates += @('C:\Program Files\Microsoft Visual Studio\2022\BuildTools','C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools','C:\Program Files\Microsoft Visual Studio\2022\Community')
        foreach ($vs in ($vsCandidates | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -Unique)) {
            $redistRoot = Join-Path $vs 'VC\Redist\MSVC'
            if (-not (Test-Path -LiteralPath $redistRoot)) { continue }
            $found = Get-ChildItem -LiteralPath $redistRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending | ForEach-Object {
                foreach ($crt in @('Microsoft.VC143.CRT','Microsoft.VC142.CRT')) {
                    $p = Join-Path $_.FullName "x64\$crt"
                    if (Test-Path -LiteralPath (Join-Path $p 'msvcp140.dll')) { $p; break }
                }
            } | Select-Object -First 1
            if ($found) { $VcRuntimeDir = $found; break }
        }
    }
    if ($VcRuntimeDir -and (Test-Path -LiteralPath $VcRuntimeDir)) {
        $copied = @()
        foreach ($n in @('msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll')) {
            $src = Join-Path $VcRuntimeDir $n
            if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination (Join-Path $stage $n) -Force; $copied += $n }
        }
        $vcRuntime.Included = ($copied.Count -eq 3); $vcRuntime.Source = $VcRuntimeDir; $vcRuntime.Files = $copied
        if ($copied.Count -eq 3) { Write-Note "VC++ 运行库已入包：$($copied -join ', ') <- $VcRuntimeDir" }
        else { Write-Note "警告：VC++ 运行库不完整（$($copied -join ', ')，需要 msvcp140/vcruntime140/vcruntime140_1）；目标机需已装 VC++ 2015-2022 x64 运行库" }
    } else {
        Write-Note '警告：未找到 VS Redist 的 Microsoft.VC143.CRT；目标机需已装 VC++ 2015-2022 x64 运行库（可用 -VcRuntimeDir 指定）'
    }
} else { Write-Note '跳过 VC++ 运行库复制（-SkipVcRuntime）' }

# ---- makensis ----
$nsi = Join-Path $root 'packaging\installer\Shijing.nsi'
if (-not (Test-Path -LiteralPath $nsi)) { throw "缺少 NSIS 脚本：$nsi" }
# NSIS 3 需要 UTF-8 BOM 才能按 Unicode 读取含中文的脚本；若检出时丢失 BOM 则自动补上。
$nsiBytes = [System.IO.File]::ReadAllBytes($nsi)
if (-not ($nsiBytes.Length -ge 3 -and $nsiBytes[0] -eq 0xEF -and $nsiBytes[1] -eq 0xBB -and $nsiBytes[2] -eq 0xBF)) {
    $nsiText = [System.IO.File]::ReadAllText($nsi, [System.Text.Encoding]::UTF8)
    [System.IO.File]::WriteAllText($nsi, $nsiText, [System.Text.UTF8Encoding]::new($true))
}
$outFile = Join-Path $OutDir "Shijing-Setup-$Version-x64.exe"
if (Test-Path -LiteralPath $outFile) { Remove-Item -LiteralPath $outFile -Force }
$version4 = "$Version.0"
$nsisArgs = @(
    "/DSTAGE=$stage",
    "/DOUTFILE=$outFile",
    "/DICON=$iconSrc",
    "/DAPP_VERSION=$Version",
    "/DAPP_VERSION4=$version4",
    $nsi
)
Write-Note "打包：$outFile"
$makOut = & $Makensis @nsisArgs 2>&1
$makCode = $LASTEXITCODE
$makOut | Set-Content -LiteralPath $log -Encoding UTF8
$makOut | Select-Object -Last 12 | ForEach-Object { Write-Host $_ }
if ($makCode -ne 0 -or -not (Test-Path -LiteralPath $outFile)) { throw "makensis 失败（exit $makCode），完整日志：$log" }
$item = Get-Item -LiteralPath $outFile
$hash = (Get-FileHash -LiteralPath $outFile -Algorithm SHA256).Hash
$meta = [ordered]@{
    BuiltAt = (Get-Date).ToString('yyyy-MM-ddTHH:mm:ssK'); Configuration = $Configuration; Version = $Version; Version4 = $version4;
    File = $outFile; SizeBytes = $item.Length; Sha256 = $hash; StagedAppFiles = $files.Count;
    VcRuntimeIncluded = $vcRuntime.Included; VcRuntimeSource = $vcRuntime.Source; VcRuntimeFiles = @($vcRuntime.Files);
    Makensis = $Makensis; Script = $nsi
}
$meta | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $OutDir 'last-setup.json') -Encoding UTF8
Write-Note "完成：$outFile（$([Math]::Round($item.Length / 1MB, 2)) MB）"
Write-Note "SHA256：$hash"
Write-Note "日志：$log"
Write-Note "元数据：$(Join-Path $OutDir 'last-setup.json')"
exit 0
