# SQLite（原生 C 源码，third_party）

本目录是「拾景」本地存储层（`src/Shijing.Storage`）使用的 **官方 SQLite amalgamation 原版源码**，未做任何修改。

## 版本与来源

| 项目 | 值 |
| --- | --- |
| 版本 | **SQLite 3.55.0**（发布日 2026-12-07，`SQLITE_VERSION_NUMBER = 3055000`） |
| 官方下载页 | <https://www.sqlite.org/download.html> |
| 下载地址 | <https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip> |
| 下载日期 | 2026-12-31 |
| 压缩包 | `sqlite-amalgamation-3550000.zip`，3,076,745 字节 |
| 压缩包 SHA3-256 | `d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214`（与 sqlite.org 下载页公布值一致） |
| 压缩包 SHA-256 | `c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782` |

从压缩包中只取用了 `sqlite3.c` 与 `sqlite3.h`（未取 `shell.c`、`sqlite3ext.h`）：

| 文件 | 字节数 | SHA3-256 | SHA-256 |
| --- | --- | --- | --- |
| `sqlite3.c` | 9,796,105 | `0ec0baba5c3f7d2a1b50193495f90d4336bf218d7d10ee29af0c7dedf16d3156` | `d16663a4682aed21b2e595c68d94758b94c1efba655636093cf18f12b4c1df5a` |
| `sqlite3.h` | 699,967 | `f821ac60994e722952dafe717d3a6c46cb10092e4d2ae426f96b5012408dcbf2` | `40f64c4288bb9ec835d5f8926bfcbb610e715af625d4041a4d82beaaa3945ed6` |

许可：SQLite 为公有领域（public domain），见 <https://www.sqlite.org/copyright.html>。

重新校验（PowerShell，Python 3 自带 hashlib）：

```powershell
python -c "import hashlib,pathlib; [print(p.name, p.stat().st_size, hashlib.sha3_256(p.read_bytes()).hexdigest()) for p in map(pathlib.Path, ['third_party/sqlite/sqlite3.c','third_party/sqlite/sqlite3.h'])]"
```

## 编译方式（必须按 C 编译，按 C++ 编译会失败）

`sqlite3.c` 是 C11 源码。本仓库测试工程（`tests/StorageTests/CMakeLists.txt`）以 `add_library(shijing_sqlite STATIC ".../sqlite3.c")` 直接编译，CMake 按扩展名以 **C** 编译器编译；`LibraryStore.cpp` 以 C++20 编译并链接它。实际验证的编译器为 MSVC 19.44（Visual Studio 2022 BuildTools，x64）。

已验证的编译宏（定义在 `tests/StorageTests/CMakeLists.txt`；接入 App 时请保持一致）：

| 宏 | 值 | 说明 |
| --- | --- | --- |
| `SQLITE_THREADSAFE` | `1` | 序列化模式，允许 `LibraryStore` 的连接被互斥量保护并跨线程使用（配合 `SQLITE_OPEN_FULLMUTEX`）。 |
| `SQLITE_OMIT_LOAD_EXTENSION` | （定义） | 不编译扩展加载；本层不使用 `sqlite3_load_extension`。 |
| `SQLITE_DQS` | `0` | 不把双引号字符串当作字符串字面量；本层 SQL 全部使用绑定参数，双引号仅作标识符。 |
| `SQLITE_DEFAULT_MEMSTATUS` | `0` | 关闭内存统计（本层不使用 `sqlite3_status` 等接口）。 |

未启用 FTS、JSON1 扩展加载、R-Tree、加密等可选组件（本层不需要；JSON 仅在 setting.value_json 中以 TEXT 保存，不依赖 SQLite 的 JSON 函数）。Windows 下不需要额外的链接库（无 pthread/dl）。

### 接入 App 的 vcxproj（参考）

`Shijing.App.vcxproj` 当前给所有 `ClCompile` 全局设置了 `<PrecompiledHeader>Use</PrecompiledHeader>`（App 自己的 `pch.h`），因此新增的 SQLite 与存储层源文件**必须逐文件覆盖**以下设置，否则会因找不到 `pch.h` 或按 C++ 编译而失败：

```xml
<ItemGroup>
  <ClCompile Include="..\..\third_party\sqlite\sqlite3.c">
    <PrecompiledHeader>NotUsing</PrecompiledHeader>
    <CompileAs>CompileAsC</CompileAs>
    <WarningLevel>TurnOffAllWarnings</WarningLevel>
    <SDLCheck>false</SDLCheck>
    <ConformanceMode>false</ConformanceMode>
    <PreprocessorDefinitions>SQLITE_THREADSAFE=1;SQLITE_OMIT_LOAD_EXTENSION;SQLITE_DQS=0;SQLITE_DEFAULT_MEMSTATUS=0;%(PreprocessorDefinitions)</PreprocessorDefinitions>
  </ClCompile>
  <ClCompile Include="..\..\src\Shijing.Storage\LibraryStore.cpp">
    <PrecompiledHeader>NotUsing</PrecompiledHeader>
  </ClCompile>
</ItemGroup>
<ItemGroup>
  <ClInclude Include="..\..\src\Shijing.Storage\LibraryStore.h" />
  <ClInclude Include="..\..\third_party\sqlite\sqlite3.h" />
</ItemGroup>
```

并把 `src\Shijing.Storage` 与 `third_party\sqlite` 加入 App 的 `AdditionalIncludeDirectories`（`LibraryStore.cpp` 内部 `#include <sqlite3.h>`；App 的界面代码 `#include "LibraryStore.h"`）。`LibraryStore.h` 本身不包含 `sqlite3.h`。

说明：`SqlCompile` 的 `CompileAs` 对 `.c` 文件默认就是 C，这里显式写出是防止项目将来全局改成 `CompileAsCpp`。`WarningLevel` 关闭仅针对第三方源码（本层自写代码在测试工程里以 `/W4` 零告警通过）。

## 升级步骤

1. 从 <https://www.sqlite.org/download.html> 取得新版 `sqlite-amalgamation-<版本号>.zip`，用下载页公布的 SHA3-256 校验压缩包。
2. 替换本目录的 `sqlite3.c`、`sqlite3.h`，更新本 README 的版本、URL、日期、字节数与哈希。
3. 若无破坏性 API 变化，`LibraryStore.cpp` 无需改动；运行 `tests/StorageTests`（见 `src/Shijing.Storage/README.md`）。测试里有一条断言当前链接版本为 `3.55.0`（`schema.cpp`），升级时同步更新。
4. 在提交信息中记录旧/新版本号与压缩包 SHA3-256。

## 当前锁定版本的运行时验证

`tests/StorageTests` 的 `schema.new_database_creates_exact_schema` 断言 `sqlite3_libversion() == "3.55.0"`；其余测试在真实 WAL 数据库上验证迁移、约束、事务回滚、只读降级与 busy 超时行为。
