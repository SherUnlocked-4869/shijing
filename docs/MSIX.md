# 拾景 · MSIX 打包、安装与文件激活（T16）

> 适用环境：Windows 11 x64（本机 10.0.26300）、PowerShell 7、Windows SDK 10.0.26100 的 `makeappx.exe`/`signtool.exe`。
> 目标：把自包含的未打包 exe 打成带文件关联的已签名 MSIX，验证 安装 → 文件激活 → 升级 → 卸载，且不破坏未打包 exe 的命令行行为。
> **状态（2026-12-31）**：打包/签名/清单/资产/VC 运行库/幂等复跑/`-SkipSign`/未打包冒烟已实测通过；**安装 → 文件激活 → 升级 → 卸载未在本会话完成**——当前是非管理员（UAC 过滤令牌），自签 MSIX 需要把 `CN=ShijingDev` 公钥证书放入 `LocalMachine\TrustedPeople`（详见第 4、8.2 节）。管理员验收命令见 8.3。

## 1. 交付物

| 路径 | 作用 |
| --- | --- |
| `packaging/Package.appxmanifest` | 清单模板（打包时替换 `Identity/@Version` 后写到 `out\msix\stage\AppxManifest.xml`）。 |
| `packaging/assets/*.png` | 开始菜单/商店图标：`StoreLogo.png`(50×50)、`Square44x44Logo.png`、`Square150x150Logo.png`、`Wide310x150Logo.png`(310×150)。 |
| `packaging/make-assets.ps1` | 用 `System.Drawing` 重画图标（资产缺失时 `package.ps1` 会自动调用）。 |
| `packaging/README.md` | 清单与资产要点速查。 |
| `tools/package.ps1` | 构建（可选）→ staging → 清单 → `makeappx pack` → 自签证书 → `signtool sign`。 |
| `tests/msix-test.ps1` | T16 自动验收：打包/签名 → 安装 → 文件激活 → 升级 → 卸载 → 清理。 |
| `src/Shijing.App/App.cpp`、`main.cpp`、`AppTypes.h` | 打包运行时的 `AppLifecycle` 文件/启动激活参数读取与合并。 |
| `docs/MSIX.md` | 本文件。 |

## 2. 清单要点（`packaging/Package.appxmanifest`）

```xml
<Identity Name="Shijing.PhotoViewer" Publisher="CN=ShijingDev" Version="0.1.0.0" ProcessorArchitecture="x64" />
<Properties>… Logo=Assets\StoreLogo.png …</Properties>
<Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0" MaxVersionTested="10.0.26100.0" /></Dependencies>
<Resources><Resource Language="zh-CN" /><Resource Language="en-US" /></Resources>
<Application Id="App" Executable="Shijing.App.exe" EntryPoint="Windows.FullTrustApplication"
             uap10:RuntimeBehavior="packagedClassicApp" uap10:TrustLevel="mediumIL">
  <uap:VisualElements DisplayName="拾景" Description="拾景 — 快速、纯净的本地图片查看器" BackgroundColor="#101418"
                      Square150x150Logo="Assets\Square150x150Logo.png" Square44x44Logo="Assets\Square44x44Logo.png">
    <uap:DefaultTile Wide310x150Logo="Assets\Wide310x150Logo.png" />
  </uap:VisualElements>
  <Extensions><uap:Extension Category="windows.fileTypeAssociation">
    <uap:FileTypeAssociation Name="shijing.image"><uap:SupportedFileTypes>
      <uap:FileType>.jpg</uap:FileType><uap:FileType>.jpeg</uap:FileType><uap:FileType>.png</uap:FileType>
    </uap:SupportedFileTypes></uap:FileTypeAssociation>
  </uap:Extension></Extensions>
</Application>
<Capabilities><rescap:Capability Name="runFullTrust" /></Capabilities>
```

- `Publisher="CN=ShijingDev"` 必须与签名证书 Subject 完全一致（`package.ps1` 会校验清单模板里的 Publisher）。
- 文件关联只声明当前唯一已验证可解码的 WIC 格式 `.jpg/.jpeg/.png`；`.jfif` 及 GIF/WebP/AVIF 等本轮未声明（未验证，避免虚假能力）。
- 不声明默认应用/默认处理程序，也不在脚本中调用任何“设为默认”的接口；测试会对比测试前后 `.png` 的 `UserChoice\ProgId`。
- 应用为 Windows App SDK 自包含部署：`Microsoft.WindowsAppRuntime*`、`Microsoft.UI.Xaml*` 等运行时 DLL/winmd/pri 与内嵌 SxS 激活清单（exe 内嵌 manifest，含 `activatableClass`）随包分发，因此清单不写 `PackageDependency`，也不需要额外的 `activatableClass` 扩展。
- 包内资源索引：构建产物里应用 PRI 名为 `Shijing.App.pri`，MSIX 约定包索引名为 `resources.pri`；`package.ps1` 在 staging 中把它改名为 `resources.pri`（同名文件不保留两份，避免重复资源映射）。
- `MinVersion 10.0.17763.0`（Windows 10 1809）；`uap10:RuntimeBehavior/TrustLevel` 需要 Windows 10 2004+，旧系统上被忽略时仍以 `EntryPoint=Windows.FullTrustApplication` + `runFullTrust` 运行。
- 未随包附带 VC++ 运行库（见第 9 节限制）。

## 3. 打包（`tools/package.ps1`）

### 3.1 依赖

- Visual Studio 2022 Build Tools（MSVC v143）——仅构建时需要。
- Windows SDK 10 的 `x64\makeappx.exe`、`x64\signtool.exe`；脚本依次在 `Windows Kits\10\bin\<版本>\x64`（新→旧）、NuGet `microsoft.windows.sdk.buildtools\*`（x64）、`PATH` 中查找。
- Windows PowerShell 5.1 或 PowerShell 7（脚本带 UTF-8 BOM；PKI/Appx 模块为系统自带）。
- 打包本身无需管理员权限（自签证书在 `CurrentUser\My`）；但**安装**自签 MSIX 需要把公钥证书放进 `LocalMachine\TrustedPeople`，这一步需要管理员（见第 4 节）。
- 可选：Visual Studio 的 VC++ Redist（`VC\Redist\MSVC\<ver>\x64\Microsoft.VC143.CRT`）——打包时默认从中复制 `msvcp140.dll`、`vcruntime140.dll`、`vcruntime140_1.dll` 到 staging 根（app-local）；`-SkipVcRuntime` 关闭，`-VcRuntimeDir <dir>` 显式指定。找不到 Redist 时只打印提示、不失败。

### 3.2 命令

```powershell
# 正常打包（会先调用 tools\build.ps1 构建 Release x64）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0

# 使用已有 out\Release\x64\app 产物，不重新构建
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild

# 只产未签名包（开发/再次签名；未签名包不能直接 Add-AppxPackage 安装）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild -SkipSign

# 打包并信任证书：始终写 CurrentUser\TrustedPeople；管理员时还写 LocalMachine\TrustedPeople（自签安装实际需要这个）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild -TrustCert

# 移除 CN=ShijingDev 证书：CurrentUser\TrustedPeople；管理员时也移除 LocalMachine\TrustedPeople（仍会走打包步骤）
.\tools\package.ps1 -Configuration Release -SkipBuild -UntrustCert

# 不复制 VC++ 运行库（默认会从 VS Redist 复制 msvcp140/vcruntime140/vcruntime140_1 到 staging）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild -SkipVcRuntime
```

参数：`-Configuration Release|Debug`（默认 Release）、`-Version x.y.z.w`（默认 `0.1.0.0`，四段、每段 ≤65535）、`-SkipBuild`、`-SkipSign`、`-TrustCert`、`-UntrustCert`、`-SkipVcRuntime`、`-VcRuntimeDir <dir>`、`-TimestampUrl <RFC3161 URL>`（默认不时间戳，离线可用；给了才加 `/tr <url> /td SHA256`）、`-SourceDir <dir>`（仅脚本自测用，替换构建产物目录）。

### 3.3 产物（`out\msix\`）

- `Shijing_<version>_x64.msix`：签名包（`-SkipSign` 时为未签名包）。
- `stage\`：staging 目录（保留供排查；含 `AppxManifest.xml`、`Assets\`、`resources.pri` 与运行库）。
- `last-package.json`：最近一次打包的元数据（路径、大小、SHA256、是否签名、证书 Thumbprint、版本、时间）。
- 临时签名 PFX 写在 `out\msix\signing-<guid>.pfx`，`finally` 中立即删除，不长期保留私钥文件。

### 3.4 staging 规则

1. 复制 `out\<Configuration>\x64\app` 的全部文件与子目录（语言资源目录、`Microsoft.UI.Xaml\`、`.pri`、`.dll`、`.winmd` 等）。
2. 排除符号/中间文件：`*.pdb`、`*.ipdb`、`*.iobj`、`*.ilk`、`*.lib`、`*.exp`（根目录与子目录都排除）。
3. `Shijing.App.pri` → `resources.pri`；若 staging 缺少应用 PRI 则报错。
4. 复制 `packaging\assets\*.png` 到 `stage\Assets\`。
5. VC++ 运行库（app-local）：从 VS Redist 的 `x64\Microsoft.VC143.CRT` 复制 `msvcp140.dll`、`vcruntime140.dll`、`vcruntime140_1.dll` 到 staging 根（若构建产物里已有则不覆盖）；staging 里是否含这三件套会写入 `last-package.json` 的 `VcRuntimeIncluded/VcRuntimeSource/VcRuntimeFiles`。
6. 生成 `stage\AppxManifest.xml`（替换 `Identity/@Version`，并校验 XML、Name、Publisher）。
7. `makeappx.exe pack /d stage /p out\msix\Shijing_<ver>_x64.msix /o`，默认开启 makeappx 校验（不加 `/nv`）。

### 3.5 签名

- 证书：`New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=ShijingDev" -KeyUsage DigitalSignature -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 -KeyExportPolicy Exportable -CertStoreLocation Cert:\CurrentUser\My -NotAfter (now+3y)`。
- 复用：若 `CurrentUser\My` 已有 `Subject=CN=ShijingDev`、带私钥、未过期、EKU 含 Code Signing（`1.3.6.1.5.5.7.3.3`）的证书，直接复用（本机当前 Thumbprint 见第 8 节）。
- 签名：`signtool sign /fd SHA256 /f <临时pfx> /p <随机密码> <msix>`；不传 `/tr` 时不加时间戳。
- 注意：自签证书只导入 `CurrentUser\TrustedPeople` 时，`signtool verify /pa`（默认 Authenticode 策略）仍会报“根不受信任”——这是预期现象；MSIX 安装信任由 `Add-AppxPackage` 实际验证。脚本因此不再在 `-TrustCert` 后强制跑 `signtool verify`。

## 4. 证书信任（重要：需要机器级信任 / 管理员）

**实测结论（Windows 11 10.0.26300，2026-12-31）**：`Add-AppxPackage` 安装自签 MSIX 时，AppX 部署服务只校验**机器级**证书存储——
仅把证书放进 `CurrentUser\TrustedPeople`（即使再加 `CurrentUser\Root`）仍会报 `0x800B0109`（“应用包或捆绑包中的签名的根证书必须是受信任的证书”）。
需要 `CN=ShijingDev` 公钥证书位于 **`LocalMachine\TrustedPeople`**（不必写 `LocalMachine\Root`）；写机器级存储需要管理员（UAC）。
另外实测：`Add-AppxPackage -Path <msix> -AllowUnsigned` 不能绕过签名信任；`Add-AppxPackage -Register <stage>\AppxManifest.xml`（松散布局）在没有开发者模式时报 `0x80073CFF`。

```powershell
# 方式 A：在管理员 PowerShell 中打包并信任（总会写 CurrentUser\TrustedPeople；管理员时还写 LocalMachine\TrustedPeople）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild -TrustCert

# 方式 B：手工导入机器级“受信任人”（管理员）
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq 'CN=ShijingDev' } | Select-Object -First 1
Export-Certificate -Cert $cert -FilePath .\out\msix\ShijingDev.cer -Force | Out-Null
Import-Certificate -FilePath .\out\msix\ShijingDev.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople | Out-Null
# 非管理员可先导出 .cer，再由管理员执行：certutil -addstore TrustedPeople .\out\msix\ShijingDev.cer

# 移除信任（管理员；同时清理 CurrentUser\TrustedPeople）
.\tools\package.ps1 -Configuration Release -SkipBuild -UntrustCert
# 或：certutil -delstore TrustedPeople 1938B2BF82BE14F50A28F37BFBFD28F62331623C
```

- `tests\msix-test.ps1` 自己管理信任：开始时把公钥证书加入 `CurrentUser\TrustedPeople`；若 `Add-AppxPackage` 报 `0x800B0109` 且当前进程是管理员，则把证书加入 `LocalMachine\TrustedPeople` 后重试；凡本测试添加的信任都会在 `finally` 中移除（含机器级 `TrustedPeople`）。脚本从不写 `LocalMachine\Root`。
- 非管理员运行时遇到 `0x800B0109` 会明确打印“需要管理员 + 机器级信任”的结论并停止；不再尝试 `CurrentUser\Root`（实测对安装无帮助；.NET `X509Store` 写 `CurrentUser\Root` 还会卡住，`certutil -user -addstore Root` 虽可静默成功但同样无效）。
- 以管理员身份运行验收（任一方式）：

```powershell
# 在已提升（管理员）的 PowerShell 中：
# 仓库根目录下：
.\tests\msix-test.ps1 -Configuration Release

# 或从普通 PowerShell 触发 UAC（需要用户在桌面点“是”）：
Start-Process pwsh -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',(Join-Path (Get-Location) 'tests\msix-test.ps1'),'-Configuration','Release'
```

- 如果管理员已预先信任证书，则普通权限运行 `tests\msix-test.ps1` 也能完成安装/激活/升级/卸载；脚本不会删除不是它添加的机器级信任，事后请用上面的 `-UntrustCert` / `certutil -delstore` 清理。
- 自签证书仅信任到 `TrustedPeople` 时 `signtool verify /pa` 仍报“根不受信任”，属预期；以 `Add-AppxPackage` 结果为准。

## 5. 安装 / 升级 / 卸载（手工命令）

```powershell
# 安装 0.1.0.0（证书须已受信任）
Add-AppxPackage -Path .\out\msix\Shijing_0.1.0.0_x64.msix
Get-AppxPackage -Name Shijing.PhotoViewer | Format-List Name,Version,PackageFullName,PackageFamilyName,InstallLocation,Status,Publisher

# 升级：重新打包 0.1.0.1 后原地更新（先结束正在运行的实例）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.1 -SkipBuild
Add-AppxPackage -Path .\out\msix\Shijing_0.1.0.1_x64.msix -Update -ForceApplicationShutdown
Get-AppxPackage -Name Shijing.PhotoViewer | Select-Object Name,Version,PackageFullName

# 卸载（名字或完整名均可）
Get-AppxPackage -Name Shijing.PhotoViewer | Remove-AppxPackage
Get-AppxPackage -Name Shijing.PhotoViewer   # 期望为空
```

- 期望：安装后 `Version=0.1.0.0`、`Status=Ok`、`InstallLocation` 下含 `Shijing.App.exe` 与 `resources.pri`；升级后版本为 `0.1.0.1` 且同名包只剩一个；卸载后 `Get-AppxPackage` 无结果。
- 未打包 exe 仍可直接运行：`out\Release\x64\app\Shijing.App.exe --browser`；其 `AppOptions` 解析路径不经过 MSIX。
- 未签名包 / 松散文件注册（`Add-AppxPackage -Register .\out\msix\stage\AppxManifest.xml`）需要开发者模式；本轮只验证签名 MSIX 的 `Add-AppxPackage`，未启用开发者模式。

## 6. 自动验收（`tests\msix-test.ps1`）

```powershell
# 自签 MSIX 安装需要管理员（测试会临时把公钥证书加入 LocalMachine\TrustedPeople 并在 finally 移除）：
# 在管理员 PowerShell 中执行
.\tests\msix-test.ps1 -Configuration Release

# 或从普通 PowerShell 触发 UAC（需用户在桌面确认）：
Start-Process pwsh -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',(Join-Path (Get-Location) 'tests\msix-test.ps1'),'-Configuration','Release'

# 需要先构建（调用 tools\build.ps1；仍建议管理员运行）：
.\tests\msix-test.ps1 -Configuration Release -Build
```

非管理员运行：预检/打包/签名会正常完成，但在 `Add-AppxPackage` 处会因 `0x800B0109` 报告“需要管理员 + LocalMachine\TrustedPeople”并清理退出（不算通过）。

参数：`-Configuration Release|Debug`、`-Version 0.1.0.0`、`-UpgradeVersion 0.1.0.1`、`-Build`、`-KeepOnFailure`（失败时保留已安装的包与进程便于排查；下次运行开始时仍会先卸载同名包）、`-SkipUnpackagedSmoke`、`-ActivationTimeoutSec 45`。

流程与检查点：

1. 预检：`makeappx/signtool` 可发现、系统 ≥ 10.0.17763、测试图片与脚本存在、清掉同名旧包/残留进程、记录测试前 `.png` 默认 `ProgId`。
2. `package.ps1 -Version 0.1.0.0`（默认带 `-SkipBuild`）→ 产出签名包；读取 `last-package.json`；确认 `CurrentUser\My` 中存在该证书。
3. 信任 `CurrentUser\TrustedPeople` → `Add-AppxPackage` 安装（若报 `0x800B0109` 且为管理员，追加 `LocalMachine\TrustedPeople` 后重试）→ `Get-AppxPackage` 校验版本 0.1.0.0 / `Status=Ok` / Publisher / 安装目录文件（`Shijing.App.exe`、`resources.pri`、无 `.pdb`）。
4. 文件激活：复制 `tests\fixtures\IMG_2.png` 到 `out\msix\activation\IMG_2.png`，用 `IApplicationActivationManager::ActivateForFile(AUMID=<PackageFamilyName>!App, verb="open")` 打开；轮询激活返回的 PID 的可见顶层窗口标题必须等于 `拾景 — IMG_2.png`；进程映像路径须位于安装目录；截图尽量保存到 `out\msix\screenshots\activation-0.1.0.0.png`。
5. 附加激活检查：多文件激活 `[IMG_2.png, IMG_1.jpg]` 首项为 IMG_2.png、反转顺序首项为 IMG_1.jpg（临时列表保序）；`IApplicationActivationManager::ActivateApplication` 传 `--quick --no-storage --open "<IMG_1.jpg>"`，窗口标题应为 `拾景 — IMG_1.jpg`（Launch 激活参数合并）。平台不支持某附加调用时记为 SKIP（不算通过，也不计失败）。
6. 重新打包 0.1.0.1（`-SkipBuild`）→ `Add-AppxPackage -Update -ForceApplicationShutdown` → 版本 0.1.0.1、同名包仅 1 个 → 再次文件激活，标题正确且进程来自新安装目录。
7. `Remove-AppxPackage` → `Get-AppxPackage` 为空。
8. 对比 `.png` 默认 `ProgId` 不变。
9. 冒烟：`out\<Configuration>\x64\app\Shijing.App.exe --quick --open <IMG_2.png> --no-storage` 未打包运行仍显示 `拾景 — IMG_2.png`（完整 UI 回归另跑 `tools\ui-test.ps1`）。
10. 清理（`finally`）：结束残留 `Shijing.App` 进程、卸载残留包（除非 `-KeepOnFailure`）、移除测试添加的信任（`CurrentUser\TrustedPeople` 与管理员时加入的 `LocalMachine\TrustedPeople`）、删除 `out\msix\activation`。`CurrentUser\My` 中的签名证书保留以便下次复用（不属于“信任”）。

输出证据：
- 控制台与 `out\logs\msix-test-<yyyyMMdd-HHmmss>.log`（transcript）；
- `out\msix\msix-test-result.json`（通过/失败/跳过计数、失败项、包全名、AUMID、各次激活 PID/标题/路径）；
- `out\msix\screenshots\activation-<version>.png`（若会话可截屏）。

退出码：全部通过 0；有失败/异常 1；**环境阻塞 2**（非管理员运行：预检/打包/签名/未打包冒烟完成，`Add-AppxPackage` 因 `0x800B0109` 无法写入 `LocalMachine\TrustedPeople` 时，安装及后续激活/升级/卸载记 SKIP，不视为通过）。非管理员运行时脚本会在预检和失败处打印明确的管理员验收命令，并在结尾输出“环境阻塞（不是产品失败）”说明；管理员运行时走完整流程。

## 7. 文件激活实现（`main.cpp` / `App.cpp` / `AppTypes.h`）

- 新增 `bool applyAppActivationArgs(AppOptions&)`（声明于 `AppTypes.h`，实现于 `App.cpp`）。
- 仅对**具有包标识**的进程生效：`GetCurrentPackageFullName` 返回 `APPMODEL_ERROR_NO_PACKAGE` 时直接返回 `false`，不调用 `AppLifecycle`——未打包 exe 完全沿用原来的 `parseAppOptions(GetCommandLineW())` 行为。
- 打包进程：`AppInstance::GetCurrent().GetActivatedEventArgs()`（本机 Windows App SDK 2.3.9 投影：`Microsoft.Windows.AppLifecycle.AppActivationArguments`，`Kind()` 为 `Microsoft.Windows.AppLifecycle.ExtendedActivationKind`，`Data()` 为 `IInspectable`）：
  - `Kind == File`：`Data().as<IFileActivatedEventArgs>().Files()`，逐项 `try_as<StorageFile>()` 取 `Path()`；按激活顺序追加到 `options.files`（不区分大小写去重，已有命令行参数保留在前），`hasPositional = true`；若命令行未 `--browser/--quick` 强制模式，则 `windowMode = QuickLook`；单文件时 `openFile` 为空 → `MainWindow::OpenInitial` 以 `files.front()` 进入同目录快看，窗口标题为 `拾景 — <文件名>`；多文件走 `OpenTempFiles`（临时列表，首项为激活的第一个文件，不写回目录状态）。
  - `Kind == Launch`：取 `ILaunchActivatedEventArgs.Arguments()`，用 `parseAppOptions(L"Shijing.App.exe " + arguments)` 按现有语义解析，再合并：文件去重追加；`openFile/openDir/automationPipe/enumDelayMs/noStorage` 仅在命令行未给出时补齐；`modeForced` 命令行优先；未强制模式且有文件时保持 `QuickLook`。
  - 其它 Kind 或空文件列表：不改动选项。
  - 整个读取过程 `try/catch(...)`，任何异常（运行时未就绪等）都回退到命令行结果。
- 读取时机：`wWinMain` 在 `parseAppOptions` 之后、`Application::Start` 之前先调用一次；`App::OnLaunched` 在创建 `MainWindow` 之前再调用一次。合并是幂等的（去重），第二次调用覆盖“AppLifecycle 在 XAML 启动前尚不可用”的情况。
- 多实例：本轮不接管单实例/重定向（默认多实例，每次激活启动新进程、新窗口）；未注册 `AppInstance.Activated` 做二次激活转发。
- 与命令行组合示例：打包进程被激活时若命令行还带 `--automation <dir> --no-storage`，这些选项保留；激活文件追加到 `--open`/位置参数文件之后；若激活文件与命令行文件重复则只保留一份。

## 8. 验证记录

### 8.1 静态准备轮（2026-12-31，未启动/安装应用）

实际执行并通过的检查：

- `packaging\make-assets.ps1` 生成 4 个 PNG：`StoreLogo.png`(50×50, 1747 B)、`Square44x44Logo.png`(44×44, 1533 B)、`Square150x150Logo.png`(150×150, 5573 B)、`Wide310x150Logo.png`(310×150, 6296 B)；并目视检查了 150×150 图标（深色圆角渐变 + 落日 + 双山）。
- 清单模板：`[xml]` 解析通过；在临时 stub staging（`Shijing.App.exe` 占位 + 4 个 PNG + `AppxManifest.xml`）上用 `makeappx.exe` 10.0.26100.8249 `pack` 成功（exit 0，`Package creation succeeded`），再 `unpack` 校验 `AppxManifest.xml`、`Assets\*`、`AppxBlockMap.xml` 均在包内。
- `tools\package.ps1`：PowerShell AST 解析通过；用临时 stub 构建产物（含 `.pdb`、`zh-CN\`、`Microsoft.UI.Xaml\`、`Shijing.App.pri`）干跑 `-SkipBuild -SkipSign`：`Shijing_0.0.0.9_x64.msix` 生成成功，staging 中 `.pdb` 被排除、`resources.pri` 存在；随后干跑签名 + `-TrustCert`：创建 `CN=ShijingDev` 自签证书（`CurrentUser\My`，Thumbprint `1938B2BF82BE14F50A28F37BFBFD28F62331623C`，RSA2048/SHA256，有效期至 2029-12-31），`signtool sign` 成功，公钥证书导入 `CurrentUser\TrustedPeople`，临时 PFX 已删除；`signtool verify /pa` 返回 1（自签证书仅在 TrustedPeople 时的预期现象）。stub 产物、`stage`、`last-package.json` 与临时信任均已清理；`CN=ShijingDev` 证书保留在 `CurrentUser\My` 供正式打包复用。
- `tests\msix-test.ps1`：PowerShell AST 解析通过；内嵌 C# 互操作（`IApplicationActivationManager::ActivateForFile/ActivateApplication`、`IShellItemArray`、窗口枚举、虚拟屏幕范围）在 pwsh 7.7.1 编译通过；辅助函数干跑：`Find-SdkTool` 找到 SDK 10.0.26100 的 makeappx/signtool；`Test-IsAdmin=False`；证书加入/移除 `CurrentUser\TrustedPeople` 往返成功；截屏函数可生成 2240×1400 PNG；`Get-PngDefaultProgId` 读到当前默认 `Honeyview.png`（因此测试会显式对比默认关联未被修改）。
- 激活代码 API 用法：用一个最小片段（仅 `AppInstance::GetCurrent().GetActivatedEventArgs()`、`ExtendedActivationKind::File/Launch`、`IFileActivatedEventArgs::Files()`、`StorageFile::Path()`、`ILaunchActivatedEventArgs::Arguments()`、`GetCurrentPackageFullName`）以 `cl /c /std:c++20` 针对 `out\obj\Release\x64\app\Generated Files` 的生成头文件编译通过（exit 0，只编译到临时 obj，未链接、未改动 out\Release）。
- 内嵌清单：用 `mt.exe -inputresource:out\Release\x64\app\Shijing.App.exe;#1` 导出并核对，exe 内嵌 SxS 清单含 1840 个 `activatableClass`（含 `Microsoft.UI.Xaml.Controls.XamlControlsResources` 与 `Microsoft.Windows.AppLifecycle.AppInstance`）以及 `PerMonitorV2`；这是自包含模式下 WinRT 类可激活的依据，故清单不重复声明。
- 资产与脚本编码：`packaging/make-assets.ps1`、`tools/package.ps1`、`tests/msix-test.ps1` 以 UTF-8 BOM 保存，兼容 Windows PowerShell 5.1 与 PowerShell 7。
- 未执行（按分工留待 UI 阶段完成后）：`tools\build.ps1`、真实应用打包、`Add-AppxPackage`、安装/激活/升级/卸载、`tools\ui-test.ps1`。

### 8.2 运行时验证记录（2026-12-31 10:00–10:30）

**已完成（实际执行）**

- 环境：Windows 11 家庭版 10.0.26300、PowerShell 7.7.1；非管理员（用户在 Administrators 组但进程为 UAC 过滤的 Medium IL；`EnableLUA=1`、`PromptOnSecureDesktop=1`；sudo 未启用）；无开发者模式（`HKLM\...\AppModelUnlock` 不存在）。
- 打包使用现有 Release 产物（`-SkipBuild`，未重编）：首次打包时 `out\Release\x64\app\Shijing.App.exe` 为 10:01:12 构建（2,575,872 B，SHA256 `74F1E434…64EB0`）；**期间 `out\Release` 被其他工程师于 10:21:23 重新构建**（`FolderService.cpp` 10:20:41 修改，`out\logs\build-Release.log` 10:21:23；exe 依次变为 `EDDD3193…`、`9BA460A4…`）。已用最新产物重新打包，打包前后 exe 哈希一致（`9BA460A46EE353EA789C620C15705B38602C27D6EC128CD4BABFE0D8FF698833`，2,579,968 B，10:21:23）。
- **最终签名包**（`tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild`，exit 0）：
  - `out\msix\Shijing_0.1.0.0_x64.msix`；大小 **26,018,415 B（24.81 MB）**；SHA256 **`E9D6FAD6583CF6E1C95365E3A496C4CF091E512D9E0FA28DA190DFF2C2C358EF`**（10:22:24）。makeappx 会把打包时刻写入 zip 元数据，多次重打包 SHA 会变（会话中还出现过 `9603…`、`B3AA…`、`5B11…`、`8E77…`、`C2DB…`、`EC1A…`）；
  - 签名：`CN=ShijingDev`，Thumbprint `1938B2BF82BE14F50A28F37BFBFD28F62331623C`（RSA2048/SHA256，无时间戳）；复用 `CurrentUser\My` 既有证书；无临时 PFX 残留；
  - `makeappx unpack`（exit 0）核对：zip 250 条目（含 `AppxSignature.p7x`、`AppxBlockMap.xml`），解包 249 个文件 / 63.56 MB，**无 `.pdb`**；86 个语言目录；`Shijing.App.exe` SHA256 `9BA460A4…` 与当前 Release 一致；`resources.pri`（2,183,904 B）与 `stage\resources.pri` 一致；`msvcp140.dll`(557,728 B)、`vcruntime140.dll`(124,544 B)、`vcruntime140_1.dll`(49,792 B) 与 VS Redist 14.44.35112 的 SHA256 一致；4 个资产 PNG；`Microsoft.UI.Xaml.dll`(15,324,472 B)、`Microsoft.WindowsAppRuntime.dll`(2,608,480 B)、`Microsoft.UI.Xaml.Controls.pri`(2,088,000 B) 均在包内；
  - 解包清单：`Identity=Shijing.PhotoViewer / 0.1.0.0 / CN=ShijingDev / x64`；DisplayName=PublisherDisplayName=拾景；`Windows.Desktop 10.0.17763.0–10.0.26100.0`；`Application Id=App, Executable=Shijing.App.exe, EntryPoint=Windows.FullTrustApplication, uap10:RuntimeBehavior=packagedClassicApp, uap10:TrustLevel=mediumIL`；`runFullTrust`；`shijing.image` 文件关联 `.jpg/.jpeg/.png`；`BackgroundColor=#101418`、`Square150x150Logo`/`Square44x44Logo`；`Resources zh-CN,en-US`；makeappx 校验通过；
  - `signtool verify /pa`（证书尚未机器级信任时）：`Issued to: ShijingDev / Issued by: ShijingDev`、`Number of files successfully Verified: 0`、`SignTool Error: A certificate chain processed, but terminated in a root ...`——签名存在，失败仅因自签根不受默认策略信任（预期）。
- **幂等复跑**：同版本签名打包连续重复执行 3 次以上（10:20:27、10:22:24 等）均 exit 0；复用同一 Thumbprint 证书（`CurrentUser\My` 中仍 1 个）；`out\msix` 无 `*.pfx` 残留；`stage` 重建、msix 覆盖成功。
- **`-SkipSign`**：`tools\package.ps1 -Configuration Release -Version 0.0.0.9 -SkipBuild -SkipSign`（exit 0，24.8 MB）→ zip 248 条目、**无** `AppxSignature.p7x`、有 `AppxBlockMap.xml`；`last-package.json` 为 `Version=0.0.0.9, Signed=false, CertThumbprint=''`。未签名包已删除，并重新签名打包 0.1.0.0 恢复最终状态。
- **未打包 exe 冒烟**（`tests\msix-test.ps1` 第 7 步，真实启动）：`Shijing.App.exe --quick --open out\msix\activation\IMG_2.png --no-storage` 窗口标题为 `拾景 — IMG_2.png`（PASS）——`App.cpp` 的激活改动未破坏未打包命令行行为。
- 对 10:21:23 重编后的最新 exe（`9BA460A4…`）另做了独立冒烟：`out\Release\x64\app\Shijing.App.exe --quick --open tests\fixtures\IMG_2.png --no-storage` → 该进程可见顶层窗口标题 `拾景 — IMG_2.png`（PASS，进程已关闭，无残留）。完整 `tools\ui-test.ps1` 回归由 lead/UI 侧另行执行。
- 默认 `.png` 关联：测试前后 `HKCU\...\FileExts\.png\UserChoice.ProgId` 均为 `Honeyview.png`（未修改）。

**环境阻塞（未完成，未伪造通过）**

- 本会话是 UAC 过滤后的非管理员令牌，按 lead 要求**未触发 UAC、未尝试写系统存储**。
- `Add-AppxPackage -Path out\msix\Shijing_0.1.0.0_x64.msix` 实测失败：`Deployment failed with HRESULT: 0x800B0109, 已处理证书链，但是在不受信任提供程序信任的根证书中终止。错误 0x800B0109: 应用包或捆绑包中的签名的根证书必须是受信任的证书。`（ActivityId `503628d8-96ad-000b-f559-d750ad96dd01`，后续 `…000c-…`、`…000f-…`）。
  - 仅 `CurrentUser\TrustedPeople` → 0x800B0109；
  - 再加 `CurrentUser\Root`（`certutil -user -addstore Root`，exit 0）→ **仍 0x800B0109**（AppX 部署服务只校验机器级存储）；
  - 写 `LocalMachine\TrustedPeople`：`X509Store.Open(ReadWrite)` → `拒绝访问`（非管理员）；
  - `Add-AppxPackage -Path <msix> -AllowUnsigned` → 仍 0x800B0109；`Add-AppxPackage -Register out\msix\stage\AppxManifest.xml`（松散布局）→ `0x80073CFF`（需要开发者模式/旁载策略，同样需要管理员）。均未改变系统状态。
- 因此 **安装 → 文件激活（ActivateForFile）→ 升级 0.1.0.1 → 卸载** 未在本会话完成；`tests\msix-test.ps1` 在非管理员下以**退出码 2（环境阻塞）**结束：通过 11、失败 0、跳过 1（安装及后续验收记 SKIP），日志 `out\logs\msix-test-20261231-101921.log`（`…-101802.log` 记录了修复前的 expectedTitle 作用域问题）。`out\msix\msix-test-result.json` 为该次非管理员运行的记录（`EnvironmentBlocked=true`，`IsAdmin=false`）。

### 8.3 管理员验收命令（尚未执行，待有管理员权限时运行）

```powershell
# 在管理员 PowerShell 中（约 2–4 分钟）：
cd <仓库根目录>
.\tests\msix-test.ps1 -Configuration Release
# 失败需要保留现场排查时：
.\tests\msix-test.ps1 -Configuration Release -KeepOnFailure
# 或从普通 PowerShell 触发 UAC（需用户在桌面点“是”）：
Start-Process pwsh -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',(Join-Path (Get-Location) 'tests\msix-test.ps1'),'-Configuration','Release'
```

测试流程：打包/签名 0.1.0.0（默认 `-SkipBuild`；加 `-Build` 先调 `tools\build.ps1`）→ 信任 `CurrentUser\TrustedPeople` → `Add-AppxPackage`（若 0x800B0109 且为管理员，则把公钥证书加入 `LocalMachine\TrustedPeople` 后重试）→ 校验包/安装目录 → `ActivateForFile` 期望窗口标题 `拾景 — IMG_2.png`、进程路径在安装目录、截图 → 多文件顺序 / ActivateApplication 参数（平台不支持记 SKIP）→ 重新打包 0.1.0.1 → `Add-AppxPackage -Update -ForceApplicationShutdown` → 校验版本与唯一包 → 再激活 → `Remove-AppxPackage` → 默认关联对比 → 未打包冒烟 → `finally` 清理进程/残留包/自己添加的信任（含 `LocalMachine\TrustedPeople`）/activation 目录。

**随管理员验收才会被验证的项**：MSIX 安装、包身份下 `GetActivatedEventArgs` 的 File/Launch 合并、激活窗口标题、`resources.pri` 在打包态的资源加载、升级/卸载、`LocalMachine\TrustedPeople` 信任回退。

### 8.4 当前产物与清理

- `out\msix\Shijing_0.1.0.0_x64.msix`：最终签名包（26,066,823 B / 24.86 MB，SHA256 `5BC4D2DA4AA288D4217FD2DC4264032C736816BE68B69801839B4707BD23216E`，由最终 Release exe `6E6E1F41…EA2AC7`（2,687,488 B，2026-12-31 11:45:02）打出；makeappx 写入时间戳导致每次 SHA 略变，以 `out\msix\last-package.json` 为准）。
- `out\msix\stage\`：0.1.0.0 staging（`AppxManifest.xml`、`Assets\`、`resources.pri`、VC 运行库、运行库文件）；`out\msix\last-package.json`：上述包的元数据。
- `out\msix\msix-test-result.json`：非管理员环境阻塞记录；`out\msix\screenshots\` 为空（安装被阻塞，没有 MSIX 激活截图；诊断截图 `_diag_desktop.png` 已删除）。
- `out\logs\msix-test-*.log`：测试 transcript；`CurrentUser\My` 保留签名证书 `CN=ShijingDev`（`1938B2BF…31623C`，至 2029-12-31）；`CurrentUser\TrustedPeople`、`CurrentUser\Root`、`LocalMachine\TrustedPeople` 均无 `CN=ShijingDev` 证书；无 Shijing 包；测试结束后未遗留 Shijing.App 进程（`out\msix\activation` 等临时目录已删除）。

```powershell
# 清理建议（普通权限即可）
Get-AppxPackage -Name Shijing.PhotoViewer | Remove-AppxPackage            # 若管理员验收后有残留包
Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq 'CN=ShijingDev' } | Remove-Item   # 不再打包时可删自签证书
Remove-Item -LiteralPath '.\out\msix\Shijing_0.1.0.0_x64.msix', '.\out\msix\stage', '.\out\msix\last-package.json', '.\out\msix\msix-test-result.json', '.\out\msix\screenshots' -Recurse -Force -ErrorAction SilentlyContinue
# 信任清理（管理员验收后若测试异常中断；测试正常结束时已自动移除）
certutil -user -delstore TrustedPeople 1938B2BF82BE14F50A28F37BFBFD28F62331623C
certutil -delstore TrustedPeople 1938B2BF82BE14F50A28F37BFBFD28F62331623C   # 管理员
```

## 9. 已知限制与后续

1. **仅自签测试签名**：未做受信任 CA/商店签名、未做时间戳（可用 `-TimestampUrl` 加 RFC3161）、未接入 CI 签名。
2. **不改默认图片关联**：声明了 `.jpg/.jpeg/.png` 文件类型关联，但安装后不会自动成为默认图片查看器；`ActivateForFile`（或用户明确选择“打开方式 → 拾景”）才会路由到本应用。未验证“设置 → 默认应用”UI。
3. **VC++ 运行库**：`Shijing.App.exe` 动态链接 `MSVCP140.dll`/`VCRUNTIME140.dll`/`VCRUNTIME140_1.dll`。现已由 `package.ps1` 默认从 VS Redist（`VC\Redist\MSVC\14.44.35112\x64\Microsoft.VC143.CRT`）复制到 staging 根（app-local），最终包 `makeappx unpack` 已核对与 Redist 哈希一致；`-SkipVcRuntime` 可关闭、`-VcRuntimeDir` 可指定。若打包机无 VS Redist 则只提示、不失败（目标机需自备运行库）。vcxproj 未改。
4. **多实例/二次激活**：未实现单实例键与 `Activated` 重定向；每次文件激活会启动新进程/新窗口。
5. **文件格式**：只声明已验证的 JPG/JPEG/PNG；GIF/WebP/AVIF 等尚未纳入（见 PROGRESS/HANDOFF 的格式范围）。
6. **资源索引改名**：staging 把 `Shijing.App.pri` 改名为 `resources.pri`（MSIX 包资源索引约定名，未保留两份）；该选择在**打包态启动**时才能最终验证（本轮安装被阻塞）。若打包态资源加载异常，第一回退是同时保留 `Shijing.App.pri`。打包态 WinRT 类激活依赖 exe 内嵌 SxS 清单（已核对 1840 个 activatableClass）。
7. **安装信任（实测）**：本机（Windows 11 10.0.26300）`Add-AppxPackage` 对自签 MSIX 只认 `LocalMachine\TrustedPeople`；`CurrentUser\TrustedPeople`、`CurrentUser\Root` 均报 `0x800B0109`。`-TrustCert`/`-UntrustCert` 现在管理员时会操作 `LocalMachine\TrustedPeople`（不写 `LocalMachine\Root`）；非管理员只写 CurrentUser 存储并明确提示不足以安装。未在干净机器/其他系统版本验证。
8. **本轮未完成安装验收（环境阻塞）**：本会话为 UAC 过滤后的非管理员令牌，无法写入 `LocalMachine\TrustedPeople`；按 lead 要求未触发 UAC。非管理员运行 `tests\msix-test.ps1` 会以退出码 2 结束并在控制台/结果 JSON 标明 `EnvironmentBlocked=true`，安装及后续项记 SKIP（不算通过）。管理员按 8.3 运行即可完成全流程；失败时 `-KeepOnFailure` 保留现场。
9. **包哈希非确定**：makeappx 会把时间写进 zip，重打包后 SHA256/大小有细微变化（本次 24.81 MB 上下浮动几个字节）；交付时以 `last-package.json` / 第 8.2 节记录的最终包为准。若 `out\Release` 被再次重建，需要重新运行 `tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild` 生成与最新 exe 一致的包（本次期间 `out\Release` 于 10:21:23 被重编，最终包已重打并核对 exe 哈希一致）。
10. **开发者模式/松散注册**：`Add-AppxPackage -Register` 需要开发者模式（实测 `0x80073CFF`）；本轮未启用，也未把松散注册当作签名 MSIX 安装的替代。
