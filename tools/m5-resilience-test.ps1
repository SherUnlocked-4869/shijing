# M5 健壮性验收：存储不可用/损坏降级、历史关闭与清历史、多窗口旧历史不复活（不纳入默认 ui-test）。
[CmdletBinding()]
param([ValidateSet('Debug','Release')][string]$Configuration='Release', [string]$App='')
$ErrorActionPreference='Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $App) { $App = Join-Path $root "out\$Configuration\x64\app\Shijing.App.exe" }
if (-not (Test-Path -LiteralPath $App)) { throw "未找到应用：$App" }
. (Join-Path $PSScriptRoot 'automation-common.ps1')
$uiRoot = Join-Path $root 'out\m5'; New-Item -ItemType Directory -Force -Path $uiRoot | Out-Null
$fixtures = Join-Path $root 'tests\fixtures'
$script:Pass=0; $script:Fail=0; $script:Failed=New-Object System.Collections.Generic.List[string]
function Check { param([bool]$cond,[string]$name,[string]$detail=''); if($cond){$script:Pass++; Write-Host "  [PASS] $name" -ForegroundColor DarkGreen}else{$script:Fail++; $script:Failed.Add($name); Write-Host "  [FAIL] $name $detail" -ForegroundColor Red} }
function New-Folder { param([string]$name,[string[]]$files=@('IMG_1.jpg','IMG_2.png','IMG_10.jpg','IMG_11.jpg')); $p=Join-Path $uiRoot $name; Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $p | Out-Null; foreach($f in $files){ Copy-Item -LiteralPath (Join-Path $fixtures $f) $p }; return $p }
function New-Local { param([string]$name); $p=Join-Path $uiRoot ('local-'+$name); Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $p | Out-Null; return $p }
function New-Auto { param([string]$name); $p=Join-Path $uiRoot ('auto-'+$name); Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $p | Out-Null; return $p }
$origLocal = $env:LOCALAPPDATA
Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 250
try {

Write-Host "`n=== A. 存储不可用/损坏时优雅降级 ===" -ForegroundColor Cyan
$blocked = Join-Path $uiRoot 'blocked-localappdata-file'; Remove-Item -LiteralPath $blocked -Force -ErrorAction SilentlyContinue; Set-Content -LiteralPath $blocked -Value 'not a directory' -Encoding ASCII
$autoA = New-Auto 'blocked'
$pA = Start-ShijingApp -Exe $App -Arguments @('--browser','--open',(Join-Path $fixtures 'IMG_2.png')) -LocalAppData $blocked -AutomationDir $autoA
try {
  $sA = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.loadingTarget -eq '0' } -TimeoutMs 10000 -Label 'blocked localappdata still browses'
  Check ($sA.storeReady -eq '0' -and $sA.hasFrame -eq '1' -and $sA.presentedName -eq 'IMG_2.png') 'LOCALAPPDATA 不可创建目录时仍可浏览图片且 storeReady=0' "storeReady=$($sA.storeReady) hasFrame=$($sA.hasFrame)"
  Check ($sA.errorContext -eq '0' -and $sA.rendererFailed -eq '0') '存储失败不把图片显示拖入错误态/渲染失败' "err=$($sA.errorContext) rfail=$($sA.rendererFailed)"
} finally { Close-ShijingApp $pA }

$corruptLocal = New-Local 'corrupt'; New-Item -ItemType Directory -Force -Path (Join-Path $corruptLocal 'Shijing') | Out-Null; Set-Content -LiteralPath (Join-Path $corruptLocal 'Shijing\library.db') -Value 'this is not a sqlite database file' -Encoding ASCII
$autoB = New-Auto 'corrupt'
$pB = Start-ShijingApp -Exe $App -Arguments @('--browser','--open',(Join-Path $fixtures 'IMG_2.png')) -LocalAppData $corruptLocal -AutomationDir $autoB
try {
  $sB = Wait-AutomationState -Condition { param($s) $s.hasFrame -eq '1' -and $s.presentedName -eq 'IMG_2.png' -and $s.loadingTarget -eq '0' } -TimeoutMs 10000 -Label 'corrupt db still browses'
  Check ($sB.storeReady -eq '0' -and $sB.hasFrame -eq '1' -and $sB.presentedName -eq 'IMG_2.png') 'library.db 损坏时 storeReady=0 且仍可正常看图' "storeReady=$($sB.storeReady) hasFrame=$($sB.hasFrame)"
  Check ($sB.sidebarHint -match '本地记录暂不可用') '损坏数据库提示本地记录暂不可用' "hint=$($sB.sidebarHint)"
} finally { Close-ShijingApp $pB }

Write-Host "`n=== B. 多窗口旧历史不复活（clear_history） ===" -ForegroundColor Cyan
$folderA = New-Folder 'mw-A'; $folderB = New-Folder 'mw-B' @('alpha.png','sample.bmp','sample.webp')
$localMW = New-Local 'multiwindow'
 $autoMW1 = New-Auto 'mw1'
 $autoMW2 = New-Auto 'mw2'
 $p1 = Start-ShijingApp -Exe $App -Arguments @('--dir',$folderA) -LocalAppData $localMW -AutomationDir $autoMW1
try {
  $mw1 = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' -and $s.entries -eq '4' } -TimeoutMs 10000 -Label 'mw window1 ready'
  Check ($mw1.recentCount -ge '1') '窗口1 打开目录后写入最近访问' "recent=$($mw1.recentCount)"
   $p2 = Start-ShijingApp -Exe $App -Arguments @('--dir',$folderB) -LocalAppData $localMW -AutomationDir $autoMW2
  try {
    $mw2 = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' -and $s.entries -eq '3' } -TimeoutMs 10000 -Label 'mw window2 ready'
    $null = Send-AutoCommand -Command 'clear_history'
    $bcleared = Wait-AutomationState -Condition { param($s) $s.historyEpoch -ge '1' -and $s.recentCount -eq '0' } -TimeoutMs 4000 -Label 'mw window2 cleared'
    Check ($bcleared.historyEpoch -ge '1' -and $bcleared.recentCount -eq '0') '窗口2 清历史成功（纪元递增，最近列表清空）' "epoch=$($bcleared.historyEpoch)"
     # 旧窗口1 用旧纪元继续翻页/保存，不应复活历史；命令必须发到窗口1 自己的自动化目录
     Set-AutomationDir $autoMW1
    $null = Send-AutoCommand -Command 'select 1'; $null = Wait-AutomationState -Condition { param($s) $s.selectedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' } -TimeoutMs 5000 -Label 'mw window1 navigate after clear'
    Start-Sleep -Milliseconds 700
    $null = Send-AutoCommand -Command 'refresh'; Start-Sleep -Milliseconds 400
   } finally { Set-AutomationDir $autoMW2; Close-ShijingApp $p2 }
 } finally { Set-AutomationDir $autoMW1; Close-ShijingApp $p1 }
$p3 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $localMW -AutomationDir (New-Auto 'mw3')
try {
  $mw3 = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' } -TimeoutMs 10000 -Label 'mw window3 ready'
  Check ($mw3.recentCount -eq '0') '旧窗口清历史后的迟到写入未复活非收藏历史（新窗口 recentCount=0）' "recent=$($mw3.recentCount)"
  Check ($mw3.emptyKind -eq '1') '清历史后启动指针清除，新窗口显示引导空态' "emptyKind=$($mw3.emptyKind)"
} finally { Close-ShijingApp $p3 }

Write-Host "`n=== C. 关闭历史/清历史保留收藏进度、非收藏不复活 ===" -ForegroundColor Cyan
$folderF = New-Folder 'hist-F'; $folderG = New-Folder 'hist-G' @('alpha.png','sample.bmp','sample.webp')
$localH = New-Local 'history'
$pH = Start-ShijingApp -Exe $App -Arguments @('--dir',$folderF) -LocalAppData $localH -AutomationDir (New-Auto 'hist1')
try {
  $h0 = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.grid -eq '1' } -TimeoutMs 10000 -Label 'hist ready'
  $null = Send-AutoCommand -Command 'favorite_toggle'; $null = Wait-AutomationState -Condition { param($s) $s.favoriteCount -eq '1' -and $s.favoriteCurrent -eq '1' } -TimeoutMs 4000 -Label 'hist favorite'
  $null = Send-AutoCommand -Command 'grid_open 1'; $null = Wait-AutomationState -Condition { param($s) $s.grid -eq '0' -and $s.selectedIndex -eq '1' -and $s.presentedName -eq 'IMG_2.png' } -TimeoutMs 5000 -Label 'hist open IMG_2'
  Start-Sleep -Milliseconds 700
  $null = Send-AutoCommand -Command 'set_history 0'
  $ho = Wait-AutomationState -Condition { param($s) $s.historyEnabled -eq '0' -and $s.favoriteCount -eq '1' -and $s.recentCount -eq '0' } -TimeoutMs 4000 -Label 'history off'
  Check ($ho.historyEnabled -eq '0' -and $ho.favoriteCount -eq '1' -and $ho.recentCount -eq '0') '关闭历史清最近访问，但收藏保留'
  $null = Send-AutoCommand -Command ('open_folder ' + $folderG)
  $hg = Wait-AutomationState -Condition { param($s) $s.entriesComplete -eq '1' -and $s.entries -eq '3' -and $s.currentDir -eq $folderG } -TimeoutMs 8000 -Label 'history off open G'
  $null = Send-AutoCommand -Command 'select 1'; Start-Sleep -Milliseconds 700
  $hg2 = Get-AutomationState
  Check ($hg2.recentCount -eq '0' -and $hg2.favoriteCount -eq '1') '关闭历史后打开非收藏目录不写入最近访问，收藏不受影响' "recent=$($hg2.recentCount) fav=$($hg2.favoriteCount)"
} finally { Close-ShijingApp $pH }
$pH2 = Start-ShijingApp -Exe $App -Arguments @('--browser') -LocalAppData $localH -AutomationDir (New-Auto 'hist2')
try {
  $h2 = Wait-AutomationState -Condition { param($s) $s.storeReady -eq '1' -and $s.entriesComplete -eq '1' } -TimeoutMs 10000 -Label 'hist restart'
  Check ($h2.historyEnabled -eq '0' -and $h2.favoriteCount -eq '1' -and $h2.recentCount -eq '0') '重启后历史关闭/收藏保留状态持久化' "hist=$($h2.historyEnabled) fav=$($h2.favoriteCount) recent=$($h2.recentCount)"
  Check ($h2.emptyKind -eq '1') '关闭历史后启动不恢复已清的非收藏目录'
  $null = Send-AutoCommand -Command 'favorite_open 0'
  $hf = Wait-AutomationState -Condition { param($s) $s.currentDir -eq $folderF -and $s.entriesComplete -eq '1' -and $s.entries -eq '4' -and $s.presentedName -eq 'IMG_2.png' -and $s.selectedIndex -eq '1' } -TimeoutMs 8000 -Label 'favorite progress restored'
  Check ($hf.selectedIndex -eq '1' -and $hf.selectedName -eq 'IMG_2.png' -and $hf.grid -eq '0') '清历史/关闭历史后收藏目录的模式与当前图进度保留（IMG_2.png，单图）' "idx=$($hf.selectedIndex) name=$($hf.selectedName) grid=$($hf.grid)"
} finally { Close-ShijingApp $pH2 }

} finally { $env:LOCALAPPDATA = $origLocal; try { Get-Process Shijing.App -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {} }
Write-Host "`nM5 健壮性验收：通过 $script:Pass 项，失败 $script:Fail 项"
if ($script:Fail -gt 0) { $script:Failed | ForEach-Object { Write-Host "  - $_" }; exit 1 }
exit 0
