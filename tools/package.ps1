[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [ValidateSet('x64')][string]$Platform = 'x64',
    [string]$Version = '0.1.0.0',
    [switch]$SkipBuild,
    [switch]$SkipSign,
    [switch]$TrustCert,
    [switch]$UntrustCert,
    [string]$TimestampUrl = '',
    [string]$SourceDir = '',
    [switch]$SkipVcRuntime,
    [string]$VcRuntimeDir = ''
)
<#
.SYNOPSIS
  把 out\<Configuration>\x64\app 的已构建产物打成签名 MSIX（拾景 / Shijing.PhotoViewer）。
.DESCRIPTION
  步骤：可选构建（tools\build.ps1）→ 准备 staging（排除符号文件）→ 生成 AppxManifest.xml →
        makeappx pack → 自签代码签名证书（CN=ShijingDev，CurrentUser\My）→ signtool 签名。
  默认产出：out\msix\Shijing_<Version>_x64.msix 与 out\msix\last-package.json。
  -TrustCert 会把公钥证书导入信任存储：总是写 CurrentUser\TrustedPeople；若是管理员还会写 LocalMachine\TrustedPeople
  （实测 AppX 部署服务只认机器级存储，自签 MSIX 安装需要 LocalMachine\TrustedPeople；不写 LocalMachine\Root）。
  -UntrustCert 从 CurrentUser\TrustedPeople 移除 CN=ShijingDev 证书，管理员时也从 LocalMachine\TrustedPeople 移除；
  tests\msix-test.ps1 自行管理信任与清理。
  -SkipSign 产出未签名 msix（不能直接 Add-AppxPackage 安装，仅用于开发/再次签名）。
  -SourceDir 仅用于脚本自测（替换默认构建产物目录），正常打包不要传。
  默认会把 VC++ 运行库（msvcp140.dll / vcruntime140.dll / vcruntime140_1.dll）从 Visual Studio Redist 的
  Microsoft.VC143.CRT 复制到 staging 根（app-local），让干净机器无需预装 VC++ 运行库；-SkipVcRuntime 关闭，
  -VcRuntimeDir 可显式指定 Redist 目录。
#>
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$appDir = if ($SourceDir) { [System.IO.Path]::GetFullPath($SourceDir) } else { Join-Path $root "out\$Configuration\$Platform\app" }
$outDir = Join-Path $root 'out\msix'
$stageDir = Join-Path $outDir 'stage'
$assetDir = Join-Path $root 'packaging\assets'
$manifestTemplate = Join-Path $root 'packaging\Package.appxmanifest'
$infoPath = Join-Path $outDir 'last-package.json'
$subject = 'CN=ShijingDev'
$publisher = 'CN=ShijingDev'
$packageName = 'Shijing.PhotoViewer'

function Write-Step { param([string]$Message) Write-Host "[package] $Message" -ForegroundColor Cyan }
function Write-Note { param([string]$Message) Write-Host "[package] $Message" -ForegroundColor DarkGray }
function Fail { param([string]$Message) throw "[package] $Message" }

function Invoke-Tool {
    # 运行原生工具并捕获输出/退出码；不把 stderr 当 PowerShell 错误（PS 7.3+ 的可选行为显式关闭）。
    param([Parameter(Mandatory)][string]$FilePath, [string[]]$Arguments = @())
    $hasNativePref = $null -ne (Get-Variable -Name PSNativeCommandUseErrorActionPreference -ErrorAction SilentlyContinue)
    $savedNative = $null
    if ($hasNativePref) { $savedNative = $PSNativeCommandUseErrorActionPreference; $PSNativeCommandUseErrorActionPreference = $false }
    try {
        $lines = @(& $FilePath @Arguments 2>&1 | ForEach-Object { $_.ToString() })
        return [pscustomobject]@{ ExitCode = $LASTEXITCODE; Output = $lines }
    } finally {
        if ($hasNativePref) { $PSNativeCommandUseErrorActionPreference = $savedNative }
    }
}

function Show-ToolResult {
    param($Result, [int]$Tail = 3)
    $lines = @($Result.Output)
    if ($lines.Count -le $Tail) { $lines | ForEach-Object { Write-Note $_ } }
    else { $lines | Select-Object -Last $Tail | ForEach-Object { Write-Note $_ } }
}

function Find-SdkTool {
    # 查找顺序：Windows Kits 10 各版本 x64（新→旧）→ NuGet Microsoft.Windows.SDK.BuildTools → PATH。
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

function Get-ShijingSigningCert {
    # 复用 CurrentUser\My 中仍有效、带私钥、EKU 含 Code Signing 的 CN=ShijingDev 证书（取有效期最长的）。
    Get-ChildItem -Path 'Cert:\CurrentUser\My' -ErrorAction SilentlyContinue |
        Where-Object {
            $_.Subject -eq $subject -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date) -and
            (@($_.EnhancedKeyUsageList | Where-Object { $_.ObjectId -eq '1.3.6.1.5.5.7.3.3' }).Count -gt 0)
        } |
        Sort-Object NotAfter -Descending |
        Select-Object -First 1
}

function Test-IsAdmin {
    try {
        $principal = [System.Security.Principal.WindowsPrincipal]::new([System.Security.Principal.WindowsIdentity]::GetCurrent())
        return $principal.IsInRole([System.Security.Principal.WindowsBuiltInRole]::Administrator)
    } catch { return $false }
}

function Add-TrustedPeopleCert {
    param([Parameter(Mandatory)][System.Security.Cryptography.X509Certificates.X509Certificate2]$Certificate, [ValidateSet('CurrentUser', 'LocalMachine')][string]$Location = 'CurrentUser')
    $publicOnly = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($Certificate.RawData)
    $store = [System.Security.Cryptography.X509Certificates.X509Store]::new('TrustedPeople', $Location)
    $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
    try {
        $existing = $store.Certificates.Find([System.Security.Cryptography.X509Certificates.X509FindType]::FindByThumbprint, $Certificate.Thumbprint, $false)
        if ($existing.Count -eq 0) { $store.Add($publicOnly) }
    } finally { $store.Close() }
}

function Remove-TrustedPeopleCerts {
    param([string]$CertSubject = 'CN=ShijingDev', [ValidateSet('CurrentUser', 'LocalMachine')][string]$Location = 'CurrentUser')
    $store = [System.Security.Cryptography.X509Certificates.X509Store]::new('TrustedPeople', $Location)
    $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
    $removed = 0
    try {
        foreach ($c in @($store.Certificates)) {
            if ($c.Subject -eq $CertSubject) { $store.Remove($c); $removed++ }
        }
    } finally { $store.Close() }
    return $removed
}

function Find-VcRuntimeRedistDir {
    # 找 Visual Studio 的 VC++ x64 运行库目录（Microsoft.VC143.CRT）；找不到返回 $null。
    param([string]$Arch = 'x64')
    $roots = New-Object System.Collections.Generic.List[string]
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        foreach ($p in @(& $vswhere -all -products * -property installationPath 2>$null)) {
            if ($p -and ($roots -notcontains [string]$p)) { $roots.Add([string]$p) }
        }
    }
    foreach ($base in @(${env:ProgramFiles(x86)}, $env:ProgramFiles)) {
        if (-not $base) { continue }
        foreach ($edition in @('BuildTools', 'Community', 'Professional', 'Enterprise')) {
            $p = Join-Path $base "Microsoft Visual Studio\2022\$edition"
            if ((Test-Path -LiteralPath $p) -and ($roots -notcontains $p)) { $roots.Add($p) }
        }
    }
    foreach ($vs in $roots) {
        $redistRoot = Join-Path $vs 'VC\Redist\MSVC'
        if (-not (Test-Path -LiteralPath $redistRoot)) { continue }
        foreach ($ver in @(Get-ChildItem -LiteralPath $redistRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending)) {
            $crt = Join-Path $ver.FullName "$Arch\Microsoft.VC143.CRT"
            if (Test-Path -LiteralPath $crt) { return $crt }
        }
    }
    return $null
}

# ---------------------------------------------------------------- 参数与前置检查
if ($Version -notmatch '^\d{1,5}(\.\d{1,5}){3}$') { Fail "-Version 需要四段数字（x.y.z.w），当前：'$Version'" }
foreach ($part in $Version.Split('.')) { if ([int]$part -gt 65535) { Fail "-Version 每段需 ≤ 65535，当前：$Version" } }
if (-not (Test-Path -LiteralPath $manifestTemplate)) { Fail "缺少清单模板：$manifestTemplate" }

if (-not $SkipBuild) {
    Write-Step "构建 $Configuration/$Platform（tools\build.ps1）..."
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration -Platform $Platform
    if ($LASTEXITCODE -ne 0) { Fail "构建失败（退出码 $LASTEXITCODE），详见 out\logs\build-$Configuration.log" }
} else {
    Write-Step "跳过构建（-SkipBuild），使用现有产物：$appDir"
}

$exe = Join-Path $appDir 'Shijing.App.exe'
if (-not (Test-Path -LiteralPath $exe)) { Fail "未找到应用产物：$exe（先运行 tools\build.ps1 -Configuration $Configuration，或去掉 -SkipBuild）" }

# ---------------------------------------------------------------- 资产
$assetNames = @('StoreLogo.png', 'Square44x44Logo.png', 'Square150x150Logo.png', 'Wide310x150Logo.png')
$needAssets = @($assetNames | Where-Object { -not (Test-Path -LiteralPath (Join-Path $assetDir $_)) })
if ($needAssets.Count -gt 0) {
    Write-Step "资产缺失（$($needAssets -join ', ')），重新生成 packaging\assets ..."
    & (Join-Path $root 'packaging\make-assets.ps1') -OutDir $assetDir
    foreach ($n in $assetNames) { if (-not (Test-Path -LiteralPath (Join-Path $assetDir $n))) { Fail "资产生成失败：$n" } }
}

# ---------------------------------------------------------------- staging
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$outFull = [System.IO.Path]::GetFullPath($outDir)
$stageFull = [System.IO.Path]::GetFullPath($stageDir)
if (-not $stageFull.StartsWith($outFull + [System.IO.Path]::DirectorySeparatorChar, [System.StringComparison]::OrdinalIgnoreCase)) { Fail "staging 路径异常：$stageFull" }
if (Test-Path -LiteralPath $stageFull) { Remove-Item -LiteralPath $stageFull -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stageFull | Out-Null
Write-Step "准备 staging：$stageFull"

$symbolExtensions = @('.pdb', '.ipdb', '.iobj', '.ilk', '.lib', '.exp')
foreach ($f in @(Get-ChildItem -LiteralPath $appDir -File)) {
    if ($f.Extension -in $symbolExtensions) { continue }
    Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $stageFull $f.Name) -Force
}
foreach ($d in @(Get-ChildItem -LiteralPath $appDir -Directory)) {
    Copy-Item -LiteralPath $d.FullName -Destination (Join-Path $stageFull $d.Name) -Recurse -Force
}
# 目录深处也排除符号/中间文件，保留 .pri、.dll、.winmd、语言资源与 Microsoft.UI.Xaml 目录。
foreach ($f in @(Get-ChildItem -LiteralPath $stageFull -Recurse -File)) {
    if ($f.Extension -in $symbolExtensions) { Remove-Item -LiteralPath $f.FullName -Force }
}
# MSIX 包资源索引约定名为 resources.pri；应用构建产物名为 Shijing.App.pri，这里改名放入包根。
$appPri = Join-Path $stageFull 'Shijing.App.pri'
$pkgPri = Join-Path $stageFull 'resources.pri'
if (Test-Path -LiteralPath $appPri) {
    Move-Item -LiteralPath $appPri -Destination $pkgPri -Force
    Write-Note "包资源索引：Shijing.App.pri -> resources.pri"
} elseif (-not (Test-Path -LiteralPath $pkgPri)) {
    Fail "staging 中缺少应用资源索引（Shijing.App.pri / resources.pri）"
}
$stageAssets = Join-Path $stageFull 'Assets'
New-Item -ItemType Directory -Force -Path $stageAssets | Out-Null
foreach ($f in @(Get-ChildItem -LiteralPath $assetDir -File -Filter '*.png')) {
    Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $stageAssets $f.Name) -Force
}

# VC++ 运行库（可选，默认尝试）：Shijing.App.exe 动态依赖 MSVCP140/VCRUNTIME140/VCRUNTIME140_1，
# 从 VS Redist 的 Microsoft.VC143.CRT 复制到 staging 根（app-local），使干净机器无需预装 VC++ 运行库。
$vcRuntimeInfo = [ordered]@{ Included = $false; Source = ''; Files = @() }
$vcNames = @('msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')
if (-not $SkipVcRuntime) {
    $vcDir = if ($VcRuntimeDir) { $VcRuntimeDir } else { Find-VcRuntimeRedistDir }
    if ($vcDir -and (Test-Path -LiteralPath $vcDir)) {
        $copiedVc = New-Object System.Collections.Generic.List[string]
        foreach ($n in $vcNames) {
            $src = Join-Path $vcDir $n
            $dst = Join-Path $stageFull $n
            if ((Test-Path -LiteralPath $src) -and -not (Test-Path -LiteralPath $dst)) {
                Copy-Item -LiteralPath $src -Destination $dst -Force
                $copiedVc.Add($n)
            }
        }
        $presentVc = @($vcNames | Where-Object { Test-Path -LiteralPath (Join-Path $stageFull $_) })
        if ($presentVc.Count -eq $vcNames.Count) {
            $vcRuntimeInfo.Included = $true
            $vcRuntimeInfo.Source = if ($copiedVc.Count -gt 0) { $vcDir } else { 'app dir（构建产物已含）' }
            $vcRuntimeInfo.Files = @($presentVc)
            Write-Note "VC++ 运行库（app-local）：$($presentVc -join ', ') <- $($vcRuntimeInfo.Source)"
        } else {
            Write-Note "警告：VC++ 运行库不完整（已有：$($presentVc -join ', ') 或空；需要 msvcp140/vcruntime140/vcruntime140_1）；请检查 -VcRuntimeDir=$vcDir"
        }
    } else {
        Write-Note '未找到 VS Redist 的 Microsoft.VC143.CRT（可用 -VcRuntimeDir 指定）；目标机需已装 VC++ 2015-2022 x64 运行库'
    }
} else {
    Write-Note '跳过 VC++ 运行库复制（-SkipVcRuntime）'
}

# ---------------------------------------------------------------- 清单
Write-Step "生成 AppxManifest.xml（版本 $Version）"
$templateText = [System.IO.File]::ReadAllText($manifestTemplate, [System.Text.Encoding]::UTF8)
try { [xml]$null = $templateText } catch { Fail "清单模板 XML 解析失败：$($_.Exception.Message)" }
$versionPattern = '(<Identity\b[^>]*?\bVersion=")[^"]*(")'
if ($templateText -notmatch $versionPattern) { Fail "清单模板未找到 Identity/@Version" }
$manifestText = [regex]::Replace($templateText, $versionPattern, ('${1}' + $Version + '${2}'))
try { [xml]$manifestXml = $manifestText } catch { Fail "生成的清单 XML 解析失败：$($_.Exception.Message)" }
$identity = $manifestXml.Package.Identity
if ($null -eq $identity) { Fail "清单缺少 Identity" }
if ($identity.Version -ne $Version) { Fail "清单版本替换失败：$($identity.Version)" }
if ($identity.Publisher -ne $publisher) { Fail "清单 Publisher 应为 $publisher，实际 $($identity.Publisher)" }
if ($identity.Name -ne $packageName) { Fail "清单 Identity Name 异常：$($identity.Name)" }
[System.IO.File]::WriteAllText((Join-Path $stageFull 'AppxManifest.xml'), $manifestText, [System.Text.UTF8Encoding]::new($false))

# ---------------------------------------------------------------- makeappx
$makeappx = Find-SdkTool 'makeappx'
if (-not $makeappx) { Fail "未找到 makeappx.exe（需要 Windows SDK 10 或 NuGet Microsoft.Windows.SDK.BuildTools）" }
Write-Step "makeappx：$makeappx"
$msixName = "Shijing_${Version}_${Platform}.msix"
$msixPath = Join-Path $outDir $msixName
Write-Step "打包 -> $msixPath"
$packResult = Invoke-Tool -FilePath $makeappx -Arguments @('pack', '/d', $stageFull, '/p', $msixPath, '/o')
if ($packResult.ExitCode -ne 0) { $packResult.Output | ForEach-Object { Write-Host "  $_" }; Fail "makeappx 打包失败（退出码 $($packResult.ExitCode)）" }
Show-ToolResult -Result $packResult -Tail 1

# ---------------------------------------------------------------- 签名
$signed = $false
$certThumbprint = ''
if ($SkipSign) {
    Write-Step "跳过签名（-SkipSign）：产出未签名 msix，不能直接 Add-AppxPackage 安装"
    if ($TrustCert) { Write-Note "-SkipSign 时忽略 -TrustCert（没有新签名证书需要信任）" }
} else {
    $signtool = Find-SdkTool 'signtool'
    if (-not $signtool) { Fail "未找到 signtool.exe（需要 Windows SDK 10 或 NuGet Microsoft.Windows.SDK.BuildTools）；可用 -SkipSign 产出未签名包" }
    Write-Step "signtool：$signtool"
    $cert = Get-ShijingSigningCert
    if (-not $cert) {
        Write-Step "创建自签代码签名证书 $subject（CurrentUser\My，RSA 2048 / SHA256，有效期 3 年）"
        $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $subject -FriendlyName 'Shijing Dev Code Signing' -KeyUsage DigitalSignature -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 -KeyExportPolicy Exportable -CertStoreLocation 'Cert:\CurrentUser\My' -NotAfter ((Get-Date).AddYears(3))
    } else {
        Write-Step "复用签名证书：$($cert.Thumbprint)（有效期至 $($cert.NotAfter.ToString('yyyy-MM-dd'))）"
    }
    $certThumbprint = $cert.Thumbprint
    $pfxPath = Join-Path $outDir ("signing-" + [guid]::NewGuid().ToString('N') + ".pfx")
    $pwdText = [guid]::NewGuid().ToString('N')
    $securePwd = ConvertTo-SecureString -String $pwdText -AsPlainText -Force
    try {
        Export-PfxCertificate -Cert $cert -FilePath $pfxPath -Password $securePwd -Force | Out-Null
        $signArgs = @('sign', '/fd', 'SHA256', '/f', $pfxPath, '/p', $pwdText)
        if ($TimestampUrl) {
            $signArgs += @('/tr', $TimestampUrl, '/td', 'SHA256')
            Write-Step "签名（SHA256 + RFC3161 时间戳 $TimestampUrl）"
        } else {
            Write-Step "签名（SHA256，不添加时间戳，可离线）"
        }
        $signArgs += $msixPath
        $signResult = Invoke-Tool -FilePath $signtool -Arguments $signArgs
        if ($signResult.ExitCode -ne 0) { $signResult.Output | ForEach-Object { Write-Host "  $_" }; Fail "signtool 签名失败（退出码 $($signResult.ExitCode)）" }
        Show-ToolResult -Result $signResult -Tail 2
        $signed = $true
    } finally {
        # 临时 PFX（含私钥）无论成功失败都立即删除。
        if (Test-Path -LiteralPath $pfxPath) { Remove-Item -LiteralPath $pfxPath -Force -ErrorAction SilentlyContinue }
    }
    if ($TrustCert) {
        Add-TrustedPeopleCert -Certificate $cert -Location 'CurrentUser'
        Write-Step "已将 $subject 公钥证书导入 CurrentUser\TrustedPeople"
        if (Test-IsAdmin) {
            Add-TrustedPeopleCert -Certificate $cert -Location 'LocalMachine'
            Write-Step "已将 $subject 公钥证书导入 LocalMachine\TrustedPeople（自签 MSIX 安装信任所需；不会写 LocalMachine\Root）"
        } else {
            Write-Note "注意：自签 MSIX 安装需要证书在 LocalMachine\TrustedPeople；当前非管理员只写入了 CurrentUser\TrustedPeople，Add-AppxPackage 仍会报 0x800B0109"
            Write-Note "请以管理员身份运行（import 到 LocalMachine\TrustedPeople），或先用管理员执行 -TrustCert；signtool verify /pa 对自签证书报根不受信任属预期"
        }
    }
}

if ($UntrustCert) {
    $removedUser = Remove-TrustedPeopleCerts -CertSubject $subject -Location 'CurrentUser'
    $removedMachine = 0
    if (Test-IsAdmin) {
        $removedMachine = Remove-TrustedPeopleCerts -CertSubject $subject -Location 'LocalMachine'
        Write-Step "已移除 $subject 证书：CurrentUser\TrustedPeople $removedUser 个；LocalMachine\TrustedPeople $removedMachine 个"
    } else {
        Write-Step "已移除 $subject 证书：CurrentUser\TrustedPeople $removedUser 个（非管理员未处理 LocalMachine\TrustedPeople）"
    }
}

# ---------------------------------------------------------------- 结果
$item = Get-Item -LiteralPath $msixPath
$sha = (Get-FileHash -LiteralPath $msixPath -Algorithm SHA256).Hash
$info = [ordered]@{
    PackageName = $packageName
    Version = $Version
    ApplicationId = 'App'
    Configuration = $Configuration
    Platform = $Platform
    MsixPath = $msixPath
    MsixFileName = $msixName
    SizeBytes = $item.Length
    Sha256 = $sha
    Signed = $signed
    CertSubject = if ($signed) { $subject } else { '' }
    CertThumbprint = $certThumbprint
    Publisher = $publisher
    TimestampUrl = $TimestampUrl
    StagingDir = $stageFull
    SourceAppDir = $appDir
    VcRuntimeIncluded = $vcRuntimeInfo.Included
    VcRuntimeSource = $vcRuntimeInfo.Source
    VcRuntimeFiles = @($vcRuntimeInfo.Files)
    CreatedAt = (Get-Date).ToString('o')
}
[System.IO.File]::WriteAllText($infoPath, ($info | ConvertTo-Json -Depth 4), [System.Text.UTF8Encoding]::new($false))
Write-Step "完成：$msixPath（$([math]::Round($item.Length / 1MB, 2)) MB）"
Write-Step "SHA256：$sha"
if ($signed) { Write-Step "签名：是；证书 $subject；Thumbprint $certThumbprint" } else { Write-Step "签名：否（-SkipSign，未签名包不能直接 Add-AppxPackage 安装）" }
Write-Note "元数据：$infoPath"
Write-Note "安装/激活/升级/卸载验收：tests\msix-test.ps1"
exit 0
