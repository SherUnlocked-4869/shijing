# 验证 Setup 安装包：静默按当前用户安装 -> 校验文件/注册表/快捷方式 -> 启动已安装程序 -> 静默卸载 -> 校验清理。
[CmdletBinding()]
param(
    [string]$Installer = '',
    [string]$InstallDir = '',
    [switch]$KeepInstall
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Installer) {
    $meta = Join-Path $root 'out\setup\last-setup.json'
    if (Test-Path -LiteralPath $meta) { $Installer = (Get-Content -LiteralPath $meta -Raw | ConvertFrom-Json).File }
    if (-not $Installer) { $Installer = (Get-ChildItem (Join-Path $root 'out\setup') -Filter 'Shijing-Setup-*.exe' | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName }
}
if (-not $Installer -or -not (Test-Path -LiteralPath $Installer)) { throw "未找到 Setup 安装包：$Installer（先运行 tools\build-setup.ps1）" }
if (-not $InstallDir) { $InstallDir = Join-Path $env:TEMP 'ShijingSetupTest' }
$InstallDir = [System.IO.Path]::GetFullPath($InstallDir)
$pass = 0; $fail = 0; $failed = New-Object System.Collections.Generic.List[string]
function Check { param([bool]$cond,[string]$name,[string]$detail=''); if($cond){$script:pass++; Write-Host "  [PASS] $name" -ForegroundColor DarkGreen}else{$script:fail++; $script:failed.Add($name); Write-Host "  [FAIL] $name $detail" -ForegroundColor Red} }
function Get-ExpectedExeHash { $meta=Join-Path $root 'out\setup\last-setup.json'; if(Test-Path $meta){ $dir=Join-Path $root 'out\setup\stage'; $f=Join-Path $dir 'Shijing.App.exe'; if(Test-Path $f){ return (Get-FileHash $f -Algorithm SHA256).Hash } }; return '' }
$expectedExeHash = Get-ExpectedExeHash
$uninstKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Shijing'
$openWith = 'HKCU:\Software\Classes\.png\OpenWithProgids'
$progId = 'HKCU:\Software\Classes\Shijing.Image'
$startMenu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\拾景.lnk'
$uninstLnk = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\卸载 拾景.lnk'
$desktopLnk = Join-Path ([Environment]::GetFolderPath('Desktop')) '拾景.lnk'
Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 200
if (Test-Path -LiteralPath $InstallDir) { Remove-Item -LiteralPath $InstallDir -Recurse -Force }
Write-Host "`n=== 安装（NSIS /S /D=$InstallDir）===" -ForegroundColor Cyan
$p = Start-Process -FilePath $Installer -ArgumentList @('/S', "/D=$InstallDir") -PassThru -Wait
Check ($p.ExitCode -eq 0) '安装程序静默安装退出码为 0' "exit=$($p.ExitCode)"
$exe = Join-Path $InstallDir 'Shijing.App.exe'
Check (Test-Path -LiteralPath $exe) '已安装 Shijing.App.exe'
Check (Test-Path -LiteralPath (Join-Path $InstallDir 'Shijing.App.pri')) '已安装 Shijing.App.pri（资源索引）'
$vcOk = @('msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll') | ForEach-Object { Test-Path -LiteralPath (Join-Path $InstallDir $_) }
Check (($vcOk | Where-Object { -not $_ }).Count -eq 0) 'VC++ 运行库已随装（msvcp140/vcruntime140/vcruntime140_1）'
Check (Test-Path -LiteralPath (Join-Path $InstallDir 'Shijing.ico')) '应用图标已安装'
Check (Test-Path -LiteralPath (Join-Path $InstallDir 'Uninstall.exe')) '卸载程序已安装'
Check ((Get-ChildItem -LiteralPath $InstallDir -Filter '*.pdb' -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count -eq 0) '安装目录不含 PDB 符号文件'
if ($expectedExeHash) { $instHash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash; Check ($instHash -eq $expectedExeHash) '已安装 exe 与 stage 一致（SHA-256）' "installed=$instHash expected=$expectedExeHash" }
Check (Test-Path -LiteralPath $uninstKey) 'HKCU 卸载项已写入'
$un = Get-ItemProperty -LiteralPath $uninstKey -ErrorAction SilentlyContinue
Check ($un.DisplayName -eq '拾景' -and $un.DisplayVersion -eq '0.1.0' -and $un.InstallLocation -eq $InstallDir) '卸载项元数据正确（DisplayName/DisplayVersion/InstallLocation）' "name=$($un.DisplayName) ver=$($un.DisplayVersion) loc=$($un.InstallLocation)"
Check (Test-Path -LiteralPath (Join-Path $InstallDir 'Shijing.App.exe')) '卸载项 UninstallString 目标存在'
Check (Test-Path -LiteralPath $startMenu) '开始菜单快捷方式已创建'
Check (Test-Path -LiteralPath $uninstLnk) '开始菜单卸载快捷方式已创建'
Check (-not (Test-Path -LiteralPath $desktopLnk)) '默认未创建桌面快捷方式（可选任务 /o）'
Check (Test-Path -LiteralPath $progId) 'OpenWith ProgID（Shijing.Image）已注册'
$cmd = (Get-ItemProperty -LiteralPath (Join-Path $progId 'shell\open\command') -ErrorAction SilentlyContinue).'(default)'
Check ($cmd -match 'Shijing\.App\.exe' -and $cmd -match '--quick' -and $cmd -match '--open' -and $cmd -match '%1') 'OpenWith 命令正确（--quick --open "%1"）' "cmd=$cmd"
$ow = Get-ItemProperty -LiteralPath $openWith -ErrorAction SilentlyContinue
Check ($null -ne $ow -and $null -ne $ow.'Shijing.Image') '.png OpenWithProgids 已加入 Shijing.Image（未改默认关联）'
$defaultPng = (Get-ItemProperty -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.png\UserChoice' -ErrorAction SilentlyContinue).ProgId
Write-Host "  [info] 当前 .png UserChoice ProgId（未改动）= $defaultPng"

Write-Host "`n=== 启动已安装程序（隔离 LOCALAPPDATA + 自动化校验）===" -ForegroundColor Cyan
. (Join-Path $root 'tools\automation-common.ps1')
$origLocal = $env:LOCALAPPDATA
$local = Join-Path $env:TEMP 'shijing-setup-local'; Remove-Item -LiteralPath $local -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $local | Out-Null
$auto = Join-Path $env:TEMP 'shijing-setup-auto'
try {
    $proc = Start-ShijingApp -Exe $exe -Arguments @('--browser','--open',(Join-Path $root 'tests\fixtures\IMG_2.png'),'--no-storage') -LocalAppData $local -AutomationDir $auto
    try {
        $st = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.loadingTarget -eq '0' -and $s.rendererFailed -eq '0' } -TimeoutMs 12000 -Label 'installed app ready'
        Check ($st.presentedName -eq 'IMG_2.png' -and $st.hasFrame -eq '1' -and $st.sourceW -eq '800' -and $st.sourceH -eq '600') '已安装程序真实启动并显示 IMG_2.png（800×600，渲染正常）' "name=$($st.presentedName) size=$($st.sourceW)x$($st.sourceH) rfail=$($st.rendererFailed)"
        Check ($st.title -eq '拾景 — IMG_2.png') '已安装程序窗口标题正确' "title=$($st.title)"
        $null = Send-AutoCommand -Command 'key 71'
        $grid = Wait-AutomationState -Condition { param($s) $s.grid -eq '1' -and $s.hasFrame -eq '1' } -TimeoutMs 5000 -Label 'installed app grid'
        Check ($grid.grid -eq '1') '已安装程序可进入网格视图'
    } finally { Close-ShijingApp $proc }
} finally { $env:LOCALAPPDATA = $origLocal }

Write-Host "`n=== 卸载 ===" -ForegroundColor Cyan
if (-not $KeepInstall) {
    $unExe = Join-Path $InstallDir 'Uninstall.exe'
    $up = Start-Process -FilePath $unExe -ArgumentList '/S' -PassThru -Wait
    Check ($up.ExitCode -eq 0) '卸载程序静默退出码为 0' "exit=$($up.ExitCode)"
    Start-Sleep -Milliseconds 800
    Check (-not (Test-Path -LiteralPath $exe)) '卸载后安装目录主程序已删除'
    Check (-not (Test-Path -LiteralPath $InstallDir)) '卸载后安装目录已清理'
    Check (-not (Test-Path -LiteralPath $startMenu)) '卸载后开始菜单快捷方式已清理'
    Check (-not (Test-Path -LiteralPath $uninstLnk)) '卸载后开始菜单卸载快捷方式已清理'
    Check (-not (Test-Path -LiteralPath $uninstKey)) '卸载后 HKCU 卸载项已删除'
    Check (-not (Test-Path -LiteralPath $progId)) '卸载后 OpenWith ProgID 已删除'
    $ow2 = Get-ItemProperty -LiteralPath $openWith -ErrorAction SilentlyContinue
    Check ($null -eq $ow2 -or $null -eq $ow2.'Shijing.Image') '卸载后 .png OpenWithProgids 值已移除'
    Check (-not (Test-Path -LiteralPath 'HKCU:\Software\Shijing')) '卸载后 Software\Shijing 已清理'
} else { Write-Host '  [info] -KeepInstall：跳过卸载' }
Write-Host "`nSetup 安装包验收：通过 $pass 项，失败 $fail 项"
if ($fail -gt 0) { $failed | ForEach-Object { Write-Host "  - $_" }; exit 1 }
exit 0
