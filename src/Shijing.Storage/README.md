# Shijing.Storage — 本地 SQLite 存储层（M2 持久化基础）

纯 C++20 + SQLite 的 `LibraryStore`，不依赖 WinUI/COM，供原生 App 与独立测试复用。实现交接书 §9.1 的迁移 001（`user_version = 1`）、§9.2 的写入规则，以及 §3/§11（T07、T08、T15）中与存储相关的验收点。

## 文件

| 文件 | 说明 |
| --- | --- |
| `LibraryStore.h` | 公开接口、数据记录类型、setting 键名与取值常量（自文档化注释）。不包含 `sqlite3.h`。 |
| `LibraryStore.cpp` | 实现：连接配置与验证、迁移 001（内嵌 DDL，逐字照抄 §9.1）、路径键规范化、全部读写 API、Win32 UTF-16⇄UTF-8 转换。 |
| `README.md` | 本文件：约定、决策、集成方式、测试说明、未验证项。 |

SQLite 原版 amalgamation 在 [`third_party/sqlite/`](../../third_party/sqlite/README.md)（3.55.0，须按 C 编译）。测试在 [`tests/StorageTests/`](../../tests/StorageTests/)。

## 公开 API 摘要（完整注释见头文件）

```cpp
namespace shijing::storage {

inline constexpr int kCurrentSchemaVersion = 1;
inline constexpr int kDefaultMaxRecent = 20;
inline constexpr double kDefaultSidebarWidthDip = 184.0;
// setting 键：theme, historyEnabled, historyEpoch, lastBrowserFolderId, sidebarWidthDip,
//            background, lockViewport, diskCacheEnabled；内部扩展键 maxRecent
// 取值常量：kThemeSystem/Light/Dark；kBackgroundCheckerboard/White/Black

struct FolderRecord {                 // folder LEFT JOIN favorite 的合并视图
    std::int64_t id; std::wstring path; std::wstring pathKey; std::wstring alias;
    bool favorite; bool pinned; std::int64_t sortRank; std::int64_t addedMs;
    std::int64_t lastVisitMs; bool hasLastVisit;          // false = last_visit_ms IS NULL
    std::int64_t lastKnownCount; bool hasLastKnownCount;  // false = last_known_count IS NULL（离线）
    std::wstring volumeFileKey;                           // 空 = NULL
};
struct BrowseStateRecord {
    std::wstring mode;        // L"single" | L"grid"
    std::wstring sortBy;      // L"name" | L"modified" | L"size"
    bool descending;
    std::wstring currentFileKey;      // 空 = NULL
    std::wstring currentRel;          // 空 = NULL
    std::int64_t lastIndex; bool hasLastIndex;  // false = last_index IS NULL
    std::wstring gridAnchorRel;       // 空 = NULL
    double gridOffsetDip; std::int64_t changedMs;
};
struct SettingsSnapshot {
    std::string theme = "system"; bool historyEnabled = true; std::int64_t historyEpoch = 0;
    std::optional<std::int64_t> lastBrowserFolderId;
    double sidebarWidthDip = 184.0; std::string background = "checkerboard";
    bool lockViewport = false; bool diskCacheEnabled = true;
};

class LibraryStore {
    bool open(const std::wstring& dbPath, std::string* error = nullptr);
    void close() noexcept;
    bool isOpen() const noexcept;
    int schemaVersion() const noexcept;                 // 未打开返回 -1

    static std::wstring normalizePathKey(std::wstring_view path);

    std::optional<FolderRecord> touchFolder(path, identityKey, nowMs, error);
    std::optional<FolderRecord> touchFolderForVisit(path, identityKey, nowMs,
        operationHistoryEpoch, historyEnabled, bool* recorded, error);   // 历史门控版
    std::optional<FolderRecord> findFolderById(id, error) const;
    std::optional<FolderRecord> findFolderByPath(path, error) const;
    std::optional<FolderRecord> findFolderByVolumeKey(identityKey, error) const;
    std::vector<FolderRecord> listFavorites(error) const;               // pinned DESC, sort_rank, folder_id
    std::vector<FolderRecord> listRecent(int limit = 20, error) const;  // 非收藏且 last_visit 非空

    bool addFavorite(folderId, nowMs, error);      // 幂等；追加到末尾；目录不存在报错
    bool removeFavorite(folderId, error);          // 只删 favorite 行；幂等
    bool setFavoriteAlias(folderId, alias, error); // 空别名 = 清除；非收藏报错
    bool setFavoritePinned(folderId, pinned, error);
    bool reorderFavorites(ids, error);             // 列出的 ids → 0..n-1；其余保持相对顺序排后
    bool setFolderCount(folderId, count, error);   // count >= 0

    std::optional<BrowseStateRecord> getBrowseState(folderId, error) const;
    bool putBrowseState(folderId, state, bool* written, error);  // changed_ms >= 保留

    std::optional<std::string> getSetting(key, error) const;      // 原始 value_json（UTF-8）
    bool setSetting(key, valueJson, error);                       // 原始写入（不解析）
    SettingsSnapshot loadSettings(error) const;                   // 只读；缺省/容错
    bool setTheme(theme, error);                 // system/light/dark
    bool setHistoryEnabled(enabled, error);      // false 时顺带清历史（见下）
    bool setLastBrowserFolder(optional<id>, error);
    bool setSidebarWidth(dips, error);           // 有限、非负
    bool setBackground(background, error);       // checkerboard/white/black
    bool setLockViewport(locked, error);
    bool setDiskCacheEnabled(enabled, error);

    bool markVisit(folderId, nowMs, operationHistoryEpoch, currentHistoryEpoch,
                   historyEnabled, bool* recorded, error);       // 历史门控
    bool setMaxRecent(int limit, error);         // 持久化上限并立即裁剪
    bool clearHistory(nowMs, std::int64_t* newEpoch, error);
    bool relinkFolder(folderId, newPath, newIdentityKey, error);
};
}
```

错误约定：每个公开方法进入时清空 `*error`；**返回后 `*error` 非空即失败**。失败（SQLITE_BUSY、只读、损坏、约束冲突、参数非法）不抛异常，返回 `false` / `nullopt` / 空 vector。返回 `optional`/`vector` 的失败没有额外布尔值，以 `*error` 区分。`markVisit` 的“门控未通过/目录不存在”和 `touchFolderForVisit` 的“门控跳过”不是失败：返回 `true`（或 `nullopt`）且 `*error` 为空，结果通过 `recorded`/`written` 输出参数告知。

## 关键约定与决策

### 连接与迁移
- `open` 每次建立连接都：`sqlite3_busy_timeout(2000)` 并读 `PRAGMA busy_timeout` 验证；`PRAGMA foreign_keys=ON` 并读回验证；读 `PRAGMA user_version`；`PRAGMA journal_mode=WAL` 并验证返回 `wal`；`PRAGMA synchronous=NORMAL`（连接级，验证为 1）。父目录不存在时用 `std::filesystem::create_directories` 创建。数据库以 `SQLITE_OPEN_READWRITE | CREATE | FULLMUTEX` 打开。
- **先读 `user_version`**：高于 `kCurrentSchemaVersion` 时立即返回失败（消息含 "newer ... refusing to open or downgrade"），此时尚未切换 journal_mode，也不写任何内容。
- `user_version == 0` 时在 `BEGIN IMMEDIATE` 内重新读版本，仍为 0 才执行 001 DDL 并 `PRAGMA user_version = 1`；任一步失败整个事务回滚（旧表/旧数据/旧版本原样保留），随后关闭连接。已为 1 的库（包括别的进程刚迁移完）不会重复执行。迁移 001 的 4 张表与 3 个索引的 SQL 原文与交接书 §9.1 逐字一致，由测试对比 `sqlite_master.sql` 固定。
- 仅支持文件路径的数据库；`:memory:` 因无法得到 `wal` 而会被 `journal_mode` 验证拒绝。
- 只读数据库实测：`open` 会以只读方式成功（若库本身已是 WAL），读操作可用，所有写操作返回失败 + 明确的 SQLite 错误（`attempt to write a readonly database`）；不会崩溃。不是 WAL 的只读库会在 `journal_mode` 验证处打开失败并给出 error。

### 路径键与路径
- `normalizePathKey` 是**纯词法**规则，不访问文件系统、不判断目录是否存在：`/`→`\`；仅 ASCII A-Z 小写（中文、emoji、带重音字母等非 ASCII 原样保留，不做 Unicode 大小写折叠）；折叠重复分隔符；去掉空段与 `.`；`..` 弹栈（不越过根，相对路径保留前导 `..`）；保留 UNC（`\\server\share`）、盘符（`x:\` 或驱动器相对的 `x:`）、前导 `\` 根；除盘符根 `x:\` 外不保留尾随分隔符。`\\?\D:\Photos` 之类的设备前缀按普通 UNC 处理（与 `D:\Photos` 不互相等价）。
- `display_path` **按调用方传入的原样字符串保存**（保留大小写、斜杠、尾随分隔符），不因规范化而丢大小写；`findFolderByPath` 先规范化再按 `path_key` 精确匹配，不改写显示路径。大小写敏感目录/Unicode 大小写变体不在路径键里合并——那应通过调用方提供的 `volumeFileKey`（卷内文件身份）去重。
- `identityKey`/`volumeFileKey` 是不透明字符串：原样保存、区分大小写比较；空字符串表示“本次未取得卷身份”：新目录存 NULL（允许多个 NULL），**已有目录保留原卷键**（避免暂时取不到身份时丢掉去重依据）。要显式清除卷键用 `relinkFolder(folderId, path, L"")`。“按卷与身份去重”依赖调用方构造稳定的 `identityKey`（例如卷序列号 + 目录文件 ID），本层不访问文件系统、不计算它。
- `touchFolder`：按 `path_key` 或 `volume_file_key` 命中已有行并更新同一行；若路径命中目录 A 而卷键命中另一个目录 B（`A != B`），返回 `nullopt` + error，**两边都不改动**（不静默合并）；都未命中则插入。同一路径换新卷键保留目录 ID 只更新卷键；同一卷键换路径会更新该行的 `path_key/display_path`；传入空 `identityKey` 时已有目录保留原卷键、新目录存 NULL。`last_visit_ms` **无条件**写成传入的 `nowMs`。
- 历史策略由上层/门控 API 负责：`touchFolder` 本身不检查 `historyEnabled`/`historyEpoch`；非收藏目录在关闭历史或旧纪元时**不要调用它**，改用 `touchFolderForVisit`（同一写事务内查库内开关与纪元：通过则等同 touchFolder；不通过则不写 `last_visit`、不创建新目录、已存在目录仍更新显示路径/卷键，返回记录且 `recorded=false`；不存在则 `nullopt` + `recorded=false` + 空 error）。`markVisit` 用于单独更新访问时间并裁剪。

### 收藏
- 新收藏：`sort_rank = 当前 MAX(sort_rank)+1`（追加末尾），`pinned=0`，`alias=NULL`，`added_ms=nowMs`。重复 `addFavorite` 成功且完全不改动已有行（保留别名/置顶/排序/added_ms）。
- `removeFavorite` 只 `DELETE FROM favorite`，幂等；`folder`（路径、卷键、`last_visit_ms`、`last_known_count`）与 `browse_state` 均保留。取消后该目录因仍有 `last_visit_ms` 而进入 `listRecent`。别名/置顶/added_ms 属于 favorite 行，重新收藏时重置。
- `listFavorites`：`ORDER BY pinned DESC, sort_rank ASC, folder_id ASC`。`reorderFavorites(ids)`：ids 必须全部是当前收藏且不重复（否则整体回滚并报错）；列出的按顺序拿 0..n-1，**未列出的收藏按旧 `sort_rank, folder_id` 顺序排在其后继续编号**；空列表为成功空操作。置顶仍由 `pinned DESC` 优先。
- `setFavoriteAlias`/`setFavoritePinned`/`setFolderCount` 对非收藏/不存在目录返回 `false` + error。

### 浏览状态
- `putBrowseState` 使用交接书 §9.2 的 `INSERT ... ON CONFLICT(folder_id) DO UPDATE ... WHERE excluded.changed_ms >= browse_state.changed_ms`。严格更旧的写入：返回 `true`、`*written=false`、不报错、不改动；相同毫秒允许覆盖（`>=`，后成功提交者生效）：`*written=true`。目录必须存在。写入前校验：`mode \in {single,grid}`、`sortBy \in {name,modified,size}`（精确小写）、有 `lastIndex` 时 `>= 0`、`gridOffsetDip` 有限（负值允许）。
- 空字符串文本字段（`currentFileKey`/`currentRel`/`gridAnchorRel`）写入为 NULL；读取时 NULL 与空串都表现为空 `std::wstring`。`lastIndex` 用 `hasLastIndex` 区分 NULL。相对路径按 UTF-16 原样往返，不解析、不校验是否仍在目录内（由上层按交接书要求检查）。

### 设置
- `value_json` 保存 UTF-8 JSON 文本：字符串型设置写 JSON 字符串（`"dark"`），布尔写 `true`/`false`，整数/浮点写 JSON 数字（`historyEpoch`、`lastBrowserFolderId`、`sidebarWidthDip`）。`setSetting` 不校验任意值的 JSON 合法性，原样保存。
- `loadSettings` 只读、不写回缺省值；缺失或无法解析的字段用缺省值（`theme=system, historyEnabled=true, historyEpoch=0, lastBrowserFolderId=缺失, sidebarWidthDip=184, background=checkerboard, lockViewport=false, diskCacheEnabled=true`）。解析是容错的：布尔接受 `true/false/1/0`，数字接受带引号的数字文本；`theme`/`background` 不在允许集合、`sidebarWidthDip` 非法（负数/非数字/NaN）时回退缺省值。只有 SQLite 读取失败才使 `*error` 非空（此时返回缺省快照）。
- 类型化 setter 严格校验：`setTheme` 只接受 `system/light/dark`；`setBackground` 只接受 `checkerboard/white/black`（取值来自交接书 §2.2：默认跟随系统/浅色/深色覆盖；透明区棋盘格/白/黑）；`setSidebarWidth` 要求有限且非负（168–320 DIP 的界面约束由界面层做）；`setLastBrowserFolder(non-null)` 要求目录存在，`nullopt` 删除该设置行。
- 内部扩展键 `maxRecent`（不纳入 `SettingsSnapshot`）：`setMaxRecent(limit)` 校验 `limit >= 0`，持久化并立即裁剪。`touchFolder` 不自动裁剪；`markVisit` 成功写入后在同一事务内按上限裁剪但**绝不删除本次访问的目录**；`setMaxRecent` 的裁剪不保留特例（`limit=0` 删光未收藏目录）。裁剪：未收藏目录按 `last_visit_ms DESC, id DESC` 保留前 limit 个（NULL `last_visit_ms` 视为最旧、先删）；收藏绝不删除；若 `lastBrowserFolderId` 指向被删/无效目录则一并清除该设置行。
- `setHistoryEnabled(false)` 按交接书 §9.2 **在同一事务内**：写 `historyEnabled=false`、`historyEpoch+1`、清空所有 `folder.last_visit_ms`、删除全部未收藏目录（级联其 `browse_state`）、删除 `lastBrowserFolderId` 设置行。再次设 `false` 会再次递增并清理。`setHistoryEnabled(true)` 只写 `true`，不改纪元、不清数据。收藏行（别名/置顶/排序/added_ms/last_known_count）、收藏的 `browse_state` 与目录 ID 保留。

### 历史
- `markVisit(folderId, nowMs, operationHistoryEpoch, currentHistoryEpoch, historyEnabled, bool* recorded, error)`：在 `BEGIN IMMEDIATE` 内读取库内 `historyEnabled` 与 `historyEpoch`，仅当 **调用方开关为真 && 库内开关为真 && operation == current（调用方）&& operation == 库内纪元** 时才写 `last_visit_ms=nowMs`，随后按 `maxRecent` 裁剪；写成功时 `*recorded=true`。其余情况（含目录已不存在）`*recorded=false`、`*error` 为空、不新建目录。旧窗口/旧异步任务因纪元过期而不会复活历史，即使它自称的 current 与 operation 相等。
- `clearHistory(nowMs, newEpoch, error)`：单事务，`historyEpoch+1`、全部 `last_visit_ms=NULL`、删除所有未收藏目录（`browse_state` 级联删除）、删除 `lastBrowserFolderId` 设置行；返回新纪元（同时可由 `loadSettings().historyEpoch` 读取）。收藏及其 `browse_state`、`last_known_count` 完全保留。`nowMs` 为接口保留参数，当前不落库。
- `listRecent(limit=20)`：`favorite` 无行且 `last_visit_ms IS NOT NULL`，`ORDER BY last_visit_ms DESC, id DESC`；`limit <= 0` 返回空。收藏的 `last_visit_ms` 即使非空也不出现在 recent。

### 重新关联
- `relinkFolder(folderId, newPath, newIdentityKey)`：写事务内检查 `newPath` 规范化后的 `path_key` 与 `newIdentityKey` 是否被**其它**目录占用（与自身相同的值不算冲突）；冲突返回 `false` + error（消息含冲突目录 ID），不改动任何行、不合并。成功则只更新 `path_key/display_path/volume_file_key`；目录 ID、收藏字段、`last_known_count`、`browse_state`、`last_visit_ms` 保留。`newIdentityKey` 为空 → 卷键置 NULL。不要求新路径存在，也不校验文件（文件系统层面的匹配由上层做）；允许相对路径；空路径/规范化为空（如 `"."`）报错。

### 线程与事务
- 每个公开方法在实例互斥量下执行；连接以 `SQLITE_OPEN_FULLMUTEX` 打开。写方法各自是一个短 `BEGIN IMMEDIATE ... COMMIT` 事务，失败自动 `ROLLBACK`；不提供嵌套事务/长期事务句柄。上层仍应按交接书 §6.2 用单一存储队列串行调用。
- 所有 SQL 均使用绑定参数（迁移与固定的 PRAGMA/常量 SQL 除外）；路径、别名、相对路径、setting 键/值都不拼接进 SQL。测试用含 `'`、`"`、`;`、`--`、`%`、`_`、`[]`、`DROP TABLE` 的输入验证。

## 测试

测试源码在 [`tests/StorageTests/`](../../tests/StorageTests/)，自写框架（`TestFramework.h`，**不使用 assert**；`CHECK` 失败继续、`REQUIRE` 失败返回当前用例；Debug/Release 都计数并返回非零退出码）。每个用例使用独立临时目录/临时数据库（`%TEMP%\shijing_storage_tests_<pid>_<n>_*`，析构清理），不触碰个人照片；唯一涉及真实目录的用例只在临时目录里创建并只读校验自己的文件。

ctest 分组（8 个）：`storage.schema`、`storage.folders`、`storage.favorites`、`storage.browse_state`、`storage.settings`、`storage.history`、`storage.relink`、`storage.unicode`。

| 分组 | 覆盖重点 |
| --- | --- |
| schema | 新库 user_version=1、WAL、4 表 3 索引逐字等于 §9.1、外键/级联/CHECK/UNIQUE/NOT NULL、高版本拒绝且库不被改动、迁移失败整体回滚并保留旧库可重试、busy 超时(~2s)后写失败可恢复、只读库读可用/写报错、损坏库拒绝、未打开调用报错、空路径。 |
| folders | 同路径重复 touch 不重复、大小写/斜杠/尾随分隔符更新同一行且显示路径原样、卷键跨路径去重、同路径换卷键保留 ID、路径与卷键分别命中不同行时报冲突且不改动、无卷键（NULL）多行、空/`".` 路径拒绝、查找规则、目录计数（0 与 NULL 区分、负数拒绝）、recent 过滤/排序/同毫秒/限额。 |
| favorites | 重复收藏幂等且不改字段、追加排序、Unicode/引号/SQL 文本别名往返与清空为 NULL、非收藏报错、置顶组排序与关闭重开保持、重排 0..n-1/未列出排后/非法 ids 回滚/空列表、取消收藏只删 favorite 行且保留 folder+browse_state+计数并进入 recent、重新收藏、真实图片文件的大小/内容/mtime/目录条目不变。 |
| browse_state | 全字段与最小状态往返、空字段存 NULL、重开保持、mode/sort/lastIndex/NaN/Inf 校验、不存在目录报错、changed_ms 旧写忽略/相等可覆盖/新写覆盖/目录间独立/大时间戳、Unicode 与 SQL 元字符相对路径往返。 |
| settings | 缺省值与“不写回”、全部类型化设置往返与重开保持、theme/background/sidebarWidth 非法值拒绝、lastBrowserFolder 校验与清除、关闭历史对 epoch/指针的副作用、通用 JSON（中文键/值、转义、SQL 元字符键）原样往返、空键/空值拒绝、原始写入被类型化读取采用、非法值回退缺省与 1/0 容错解析。 |
| history | markVisit 四重门控（调用方开关、op==current、库内开关、库内纪元）、目录不存在跳过、touchFolderForVisit 门控与不复活、clearHistory 保留收藏及 browse_state/清空非收藏及级联/清 lastBrowserFolderId/纪元递增/可重复/重开保持/旧任务失效、setHistoryEnabled(false) 的原子清理与重启、setMaxRecent 裁剪（收藏不动、NULL 最旧、0 上限、指针悬空清除、上限持久化）、markVisit 自动裁剪但保留本次访问目录。 |
| relink | 保留 ID/收藏（别名/排序/added_ms）/计数/last_visit/browse_state、旧路径与旧卷键失效、冲突（路径、卷键、两者、自路径他卷键、他路径自卷键、未知 ID）一律报错且不合并/不覆盖、自身空操作、空身份清除卷键后按卷键去重仍生效、空/“.” 路径拒绝、仅大小写差异成功且 path_key 规范化。 |
| unicode | 中文/空格/emoji 的真实目录与数据库路径往返、正斜杠变体查找、别名与 browse_state 相对路径往返、settings Unicode JSON 往返、relink 到新 Unicode 路径、normalizePathKey 规则表（盘符/UNC/设备前缀/相对路径/`..`/尾随空格/非 ASCII 保留大小写/通配符字符）、SQL 元字符全部按参数绑定不执行。 |

### 实际执行的命令与结果（2026-12-31，本机）

环境：Windows 11 x64，Visual Studio 2022 BuildTools 17.14.36（MSVC 19.44.35228.0 / 工具集 14.44.35207），Windows SDK 10.0.26100.0，CMake 4.2.8，SQLite 3.55.0。

```powershell
# 仓库根目录
cmake -S tests/StorageTests -B out/storage -G "Visual Studio 17 2022" -A x64
cmake --build out/storage --config Debug
ctest --test-dir out/storage -C Debug --output-on-failure
cmake --build out/storage --config Release
ctest --test-dir out/storage -C Release --output-on-failure

# 直接运行可执行文件（可选按组过滤：schema/folders/favorites/browse_state/settings/history/relink/unicode）
.\out\storage\Debug\StorageTests.exe
.\out\storage\Release\StorageTests.exe
```

结果：Debug 与 Release 均为 **44 个用例全部通过、1650 项检查、0 失败**；ctest 8/8 通过（Debug 与 Release）。用例分组数：schema 9、folders 8、favorites 6、browse_state 4、settings 4、history 6、relink 4、unicode 3。`StorageTests.exe` 无参数运行全部组，带一个组名只运行该组。

**本机环境注意事项（不改仓库文件）**：这台机器的进程环境块同时含大小写两份代理变量（`NO_PROXY` 与 `no_proxy`、`HTTP_PROXY` 与 `http_proxy`、`HTTPS_PROXY` 与 `https_proxy`）。MSBuild/CL 的 Task 在构造环境变量哈希表时会因大小写重复键抛出 `MSB6001`（如 `已添加项。字典中的关键字:“http_proxy”所添加的关键字:“HTTP_PROXY”`），表现为 CMake 的 VS 生成器找不到 C/C++ 编译器，这与代码/CMakeLists 无关。构建前在同一个 PowerShell 会话删除其中一份（本机实测 `Remove-Item Env:http_proxy, Env:https_proxy, Env:no_proxy` 后 VS 生成器与 MSBuild 正常）再运行上面的命令即可；也可以用一个环境变量去重后的干净环境启动 cmake。测试程序本身直接运行不受影响。

## 接入 App（Shijing.App）

1. 把 `third_party/sqlite/sqlite3.c`（按 **C** 编译、关闭预编译头与告警）与 `src/Shijing.Storage/LibraryStore.cpp`（关闭 App 的预编译头）加入 `Shijing.App.vcxproj`；把 `src/Shijing.Storage`、`third_party/sqlite` 加入包含目录。可直接照抄 [`third_party/sqlite/README.md`](../../third_party/sqlite/README.md) 的 vcxproj 片段。
2. 界面代码 `#include "LibraryStore.h"`，在存储线程/队列上持有一个 `LibraryStore`；`open` 时数据库路径用 App 的每用户本地数据目录 + `library.db`（父目录由 `open` 创建）。本层不依赖 COM/WinUI，可在任意线程调用（内部有互斥量，但仍建议单写队列）。
3. 典型调用顺序（建议，非强制）：启动 `open` → `loadSettings`；进入目录 `touchFolder`（收藏或历史开启且纪元匹配时）或 `touchFolderForVisit`，随后 `putBrowseState` 合并进度、`markVisit` 合并最近访问、`setLastBrowserFolder`；添加收藏 `addFavorite`；改名/置顶/拖动 → `setFavoriteAlias/setFavoritePinned/reorderFavorites`；重新关联先在上层核对若干相对路径再 `relinkFolder`；清历史/关闭历史分别用 `clearHistory`/`setHistoryEnabled(false)`。
4. App 负责：计算 `identityKey`（卷身份 + 目录文件 ID）、判断目录是否可访问及是否调用 `setFolderCount`（离线不要写 0）、在访问/写进度前用自己的 `historyEpoch`/`historyEnabled` 快照决定是否调用（`markVisit`/`touchFolderForVisit` 会在库内再次核对）、界面层 168–320 DIP 等约束、相对路径重组后的目录内校验。
5. `error` 在 App 中作为诊断（UTF-8）；只看 `*error` 是否为空判断失败。降级策略（锁超时/只读/损坏时继续会话内浏览并提示未保存）由 App 处理，本层保证不崩溃、不破坏原库。

## 未验证项 / 已知边界

- 未在 App 的 WinUI 工程里实际编译链接（App 工程与 vcxproj 不在本任务写入范围）；已按 App 当前 vcxproj 的全局 PCH/编译设置写明所需覆盖项，并用相同 MSVC 工具链在 CMake VS 工程中验证 `sqlite3.c` 按 C 编译、`LibraryStore.cpp` 按 C++20 编译、`/W4` 零告警。
- 未做真实移动盘拔插/重连、真实卷序列号与文件 ID 计算（`volume_file_key` 由上层提供）；本层用字符串身份模拟。
- 未模拟断电/崩溃时已提交/未提交事务的恢复（任务明确不做“崩溃前未提交”的伪造）；WAL 模式已验证，重连/关闭重开已验证。真实崩溃恢复由 SQLite 负责，未做压力测试。
- 未做多线程并发压力测试；互斥量串行化已实现但测试为单线程。
- 未做 SQLite 升级兼容性测试（仅 3.55.0；升级步骤见 `third_party/sqlite/README.md`）。
- 非 Windows 平台未验证：实现使用 Win32 `WideCharToMultiByte`/`MultiByteToWideChar` 做 UTF-16⇄UTF-8，`wchar_t` 需为 UTF-16。
- 路径键不做 Unicode 大小写折叠、不做长路径前缀（`\\?\`）等价、不做 8.3 短名/符号链接/挂载点解析；大小写敏感目录与这些情形应由 `volumeFileKey` 去重，或由上层在调用前规范化显示路径。
- 只读库的“可打开（只读）”行为依赖库已是 WAL 且底层文件可被 SQLite 以只读方式打开；非 WAL 的只读库会打开失败（返回 error），App 需按降级处理。
- `setSetting/getSetting` 的键与值是 UTF-8 `std::string`；界面显示非 ASCII 原始值需自行转 UTF-16。类型化设置（theme/background 等）只接受文档所列 ASCII 取值。
- 未实现目录/收藏删除的额外 API（交接书未要求）；`clearHistory` 与裁剪是仅有的删除非收藏目录路径，收藏行只能通过取消收藏删除。
