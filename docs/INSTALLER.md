# Windows Setup 安装包（NSIS）· 拾景

> 面向实机安装的可执行安装包；与 MSIX（见 [MSIX.md](MSIX.md)）并存。Setup 为**按当前用户安装**，无需管理员权限/UAC/证书信任；MSIX 仍可作为可选的分发格式（安装需管理员，当前会话未验证安装）。

## 当前产物

| 项 | 值 |
| --- | --- |
| 文件 | `out\setup\Shijing-Setup-0.1.0-x64.exe` |
| 大小 | 16,917,103 字节（约 16.13 MB） |
| SHA-256 | `0A782816190DBFD484679BAB36F2E6BB50866BC05BCFB8183B20CF3C11F803FC` |
| 版本 | 0.1.0（文件版本 0.1.0.0） |
| 构建 | Release x64 应用（238 个应用文件，排除 .pdb 等符号）+ 应用图标 + VC++ 运行库 3 个 DLL |
| 元数据 | `out\setup\last-setup.json`（大小/SHA/VC 运行库/source 等） |
| 构建日志 | `out\logs\setup-build.log` |

## 安装方式（双击即可）

1. 双击 `out\setup\Shijing-Setup-0.1.0-x64.exe`。
2. 按向导选择安装目录（默认 `%LOCALAPPDATA%\Programs\Shijing`）；无需管理员权限，不弹 UAC。
3. 组件页可选：
   - **拾景主程序（必需）**：应用、运行库、开始菜单快捷方式、卸载程序。
   - **创建桌面快捷方式**（默认不勾选）。
   - **将拾景加入图片“打开方式”（默认勾选）**：为 JPG/JPEG/JPE/JFIF/PNG/APNG/BMP/DIB/GIF/TIF/TIFF/ICO/WebP/AVIF/HEIC/HEIF/HIF 注册 `Shijing.Image` ProgID 与 `OpenWithProgids`，**不修改系统默认图片查看器**。
4. 完成页可勾选“运行 拾景”。

安装后：
- 程序：`%LOCALAPPDATA%\Programs\Shijing\Shijing.App.exe`（自包含 Windows App Runtime；自带 `msvcp140.dll` / `vcruntime140.dll` / `vcruntime140_1.dll`，无需另装 VC++ 运行库）。
- 开始菜单：`拾景` 与 `卸载 拾景` 快捷方式。
- 卸载：设置 → 应用 → 已安装的应用 → 拾景；或开始菜单“卸载 拾景”；或运行 `Uninstall.exe`。**卸载会保留 `%LOCALAPPDATA%\Shijing` 下的收藏/历史/缩略图缓存等个人数据**，不会删除图片目录。
- “打开方式”注册只写当前用户注册表（HKCU），卸载时移除本应用创建的 ProgID/OpenWithProgids 值与 `Applications\Shijing.App.exe` 项，不触碰其他查看器的关联。

### 静默安装/卸载（脚本/批量）

```powershell
# 默认路径安装，无界面
Start-Process -FilePath .\out\setup\Shijing-Setup-0.1.0-x64.exe -ArgumentList '/S' -Wait

# 指定目录（/D= 必须为最后一个参数，且路径不放在引号内或由调用方正确转义）
Start-Process -FilePath .\out\setup\Shijing-Setup-0.1.0-x64.exe -ArgumentList '/S','/D=C:\Apps\Shijing' -Wait

# 静默卸载
Start-Process -FilePath "$env:LOCALAPPDATA\Programs\Shijing\Uninstall.exe" -ArgumentList '/S' -Wait
```

## 自动验收

`tests\setup-test.ps1`（本次运行 **29 项全部通过**）：

- 静默安装（`/S /D=<临时目录>`）退出码 0；校验 exe、`Shijing.App.pri`、`Shijing.ico`、`Uninstall.exe`、3 个 VC++ DLL 存在，且无 `.pdb`；已安装 exe 与 stage SHA-256 一致。
- 校验 HKCU 卸载项元数据、开始菜单快捷方式、桌面快捷方式默认不创建、`Shijing.Image` ProgID 与 OpenWith 命令、`.png\OpenWithProgids` 加入 `Shijing.Image` 且默认 `.png` 关联未变（本机 Honeyview.png）。
- 用隔离 `LOCALAPPDATA` 启动已安装 `Shijing.App.exe --browser --open tests\fixtures\IMG_2.png --no-storage`，自动化通道确认首帧 800×600、标题 `拾景 — IMG_2.png`、G 进入网格。
- 静默卸载退出码 0；校验安装目录/主程序/快捷方式/HKCU 卸载项/ProgID/OpenWithProgids 值/`Software\Shijing` 全部清理。
- 运行后系统无 Shijing 实例/包/临时安装目录残留（卸载保留用户数据除外）。

## 重新构建

```powershell
# 需要 NSIS 3.x（makensis.exe；本机位于 D:\tools\nsis，或 C:\Program Files (x86)\NSIS）
.\tools\build-setup.ps1 -Configuration Release -Version 0.1.0
# 复用已有 Release 应用产物：
.\tools\build-setup.ps1 -Configuration Release -Version 0.1.0 -SkipBuild
# 可选：-SkipVcRuntime / -VcRuntimeDir <Microsoft.VC143.CRT 目录> / -Makensis <路径> / -OutDir <目录>
```

构建脚本会：
1. 构建（或使用）`out\<Config>\x64\app`，复制到 `out\setup\stage`（排除 `.pdb/.ipdb/.iobj/.ilk/.lib/.exp`）；
2. 从 VS Redist 查找 `Microsoft.VC143.CRT`/`Microsoft.VC142.CRT` 的 x64 运行库并复制 `msvcp140.dll/vcruntime140.dll/vcruntime140_1.dll`（找不到时警告）；
3. 复制 `packaging\assets\Shijing.ico`（多尺寸 16–256；源为 `Square150x150Logo.png`）到 staging；
4. 若 `packaging\installer\Shijing.nsi` 缺少 UTF-8 BOM 自动补上（NSIS 3 读取中文脚本必需）；
5. 调用 `makensis` 生成 `out\setup\Shijing-Setup-<Version>-x64.exe`，写入 `out\setup\last-setup.json`。

脚本：[packaging/installer/Shijing.nsi](../packaging/installer/Shijing.nsi)、[tools/build-setup.ps1](../tools/build-setup.ps1)、[tests/setup-test.ps1](../tests/setup-test.ps1)。

## 与 MSIX 的差异/限制

- Setup 是普通 NSIS EXE，**不需要证书信任或管理员权限**；MSIX 是可选格式，当前签名包见 [MSIX.md](MSIX.md)，其安装/文件激活/升级/卸载仍需管理员（本会话未验证）。
- Setup 默认按当前用户安装（应用数据仍在 `%LOCALAPPDATA%\Shijing`）；如需全机器安装可后续增加 per-machine 模式/签名分发。
- Setup 未做代码签名/时间戳（本地构建）；若从网络传输可能触发 SmartScreen 提示，本地文件可直接运行。
- “打开方式”只注册 OpenWith，不改变默认图片查看器；MSIX 的 `windows.fileTypeAssociation` 只在打包激活时生效且未改默认关联。
- 安装包不包含 PDB/源码；产物 `out/` 不入库，可在任意 clone 上按上面命令重建。
