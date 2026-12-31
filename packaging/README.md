# packaging — MSIX 打包输入

- `Package.appxmanifest`：清单生成源。`tools/package.ps1` 会替换 `Identity/@Version` 后写到 `out\msix\stage\AppxManifest.xml`。
- `assets/`：开始菜单/商店图标（PNG，44/50/150/310×150），由 `make-assets.ps1` 生成并已提交。
- `make-assets.ps1`：用 System.Drawing 重画图标（资产缺失时 `package.ps1` 会自动调用）。

清单要点：

- Identity `Shijing.PhotoViewer`，Publisher `CN=ShijingDev`，x64，`MinVersion 10.0.17763.0`。
- `Application Id="App"`、`Executable="Shijing.App.exe"`、`EntryPoint="Windows.FullTrustApplication"`，
  `uap10:RuntimeBehavior="packagedClassicApp"`、`uap10:TrustLevel="mediumIL"`，能力 `rescap:Capability runFullTrust`。
- 文件关联 `windows.fileTypeAssociation`（`shijing.image`）只声明 `.jpg`/`.jpeg`/`.png`（当前唯一已验证可解码的格式）。
- 不包含任何“设为默认应用/默认处理程序”的声明或脚本。
- 应用为 Windows App SDK 自包含部署：运行库与 SxS 激活清单随 exe 分发，因此清单中不写 `PackageDependency` / activatableClass。

staging 要点（由 `tools/package.ps1` 执行，详见 `docs/MSIX.md`）：

- 复制 `out\<Configuration>\x64\app` 全部文件，排除 `*.pdb` 等符号文件；
- `Shijing.App.pri` → `resources.pri`（MSIX 包资源索引约定名）；
- 复制 `assets\*.png` 到 `stage\Assets\`；
- 从 VS Redist `Microsoft.VC143.CRT` 复制 `msvcp140.dll`、`vcruntime140.dll`、`vcruntime140_1.dll`（app-local；`-SkipVcRuntime` 可关闭）；
- 写入 `AppxManifest.xml` → `makeappx pack` → `signtool sign`（自签 `CN=ShijingDev`）。
- 自签 MSIX **安装**需要 `CN=ShijingDev` 公钥证书在 `LocalMachine\TrustedPeople`（管理员），见 `docs/MSIX.md` 第 4 节。
