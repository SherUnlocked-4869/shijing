// 拾景 · 本地存储层（LibraryStore）— M2 持久化基础
//
// 纯 C++20 + SQLite，不依赖 WinUI/COM（实现文件使用 Win32 UTF-16<->UTF-8 转换）。
// 数据库 schema 来自交接书 9.1（迁移 001，user_version = 1）。表结构/索引逐字保留，
// 见 LibraryStore.cpp 的 kSchema001Sql 与 tests/StorageTests/schema.cpp 的逐字比对测试。
//
// 通用约定
//  - 路径/别名接口用 std::wstring（Windows UTF-16）；数据库内统一以 UTF-8 TEXT 存储。
//  - setting 的键与 value_json 是 UTF-8 std::string；value_json 按 JSON 文本保存（不校验通用
//    值的 JSON 合法性，类型化 setter 总是写入合法 JSON）。
//  - 所有公开方法都先清空 *error；返回后 *error 非空即失败。写失败（SQLITE_BUSY、只读、
//    损坏、约束冲突、参数非法）返回 false / std::nullopt / 空 vector，并给出诊断；绝不抛异常。
//    例外：touchFolderForVisit 的“历史门控跳过”与 markVisit 的“不满足历史条件/目录已不存在”
//    不是失败：返回 true（或 nullopt）且 *error 为空，具体见各方法说明。
//  - 所有 SQL 使用绑定参数，不拼接用户字符串。
//  - 实例内部用互斥锁串行化；连接以 SQLITE_OPEN_FULLMUTEX 打开，可跨线程调用。
//  - 每个连接在 open 时设置并验证：PRAGMA foreign_keys=ON、busy_timeout=2000、
//    journal_mode=WAL（确认返回 "wal"）、synchronous=NORMAL；随后读取 user_version。
//    user_version==0 时在 BEGIN IMMEDIATE 内执行迁移 001；> 当前版本时拒绝打开（不降级）。
//  - 本层只访问数据库文件；除 open 创建数据库父目录外不读写任何图片/目录。原文件与目录
//    内容、时间戳、缩略图等都不由本层改动。
//
// 线程/事务注意
//  - LibraryStore 不提供嵌套事务；每个写方法自成一个短事务（BEGIN IMMEDIATE ... COMMIT）。
//  - 本层不缓存写队列；调用方应在自己的存储线程上串行调用（内部锁只是兜底）。
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace shijing::storage {

// 当前 schema 版本（PRAGMA user_version）。交接书 9.1 的迁移 001 = 1。
inline constexpr int kCurrentSchemaVersion = 1;

// ---------- setting 键名（交接书 9.2 首批键；getSetting/setSetting 使用同名 UTF-8 键）----------
inline constexpr std::string_view kSettingTheme = "theme";
inline constexpr std::string_view kSettingHistoryEnabled = "historyEnabled";
inline constexpr std::string_view kSettingHistoryEpoch = "historyEpoch";
inline constexpr std::string_view kSettingLastBrowserFolderId = "lastBrowserFolderId";
inline constexpr std::string_view kSettingSidebarWidthDip = "sidebarWidthDip";
inline constexpr std::string_view kSettingBackground = "background";
inline constexpr std::string_view kSettingLockViewport = "lockViewport";
inline constexpr std::string_view kSettingDiskCacheEnabled = "diskCacheEnabled";
// 内部扩展键：最近访问上限（setMaxRecent 写入；缺省 20）。不属于 SettingsSnapshot。
inline constexpr std::string_view kSettingMaxRecent = "maxRecent";

// ---------- 类型化设置的允许取值（写入时校验）----------
inline constexpr std::string_view kThemeSystem = "system";
inline constexpr std::string_view kThemeLight = "light";
inline constexpr std::string_view kThemeDark = "dark";

inline constexpr std::string_view kBackgroundCheckerboard = "checkerboard";
inline constexpr std::string_view kBackgroundWhite = "white";
inline constexpr std::string_view kBackgroundBlack = "black";

// 最近访问默认上限（交接书 3.1：默认最多 20 个）。
inline constexpr int kDefaultMaxRecent = 20;
// 侧栏宽度默认值（DIP）；合法 UI 范围 168–320 由界面层约束，本层只要求有限且非负。
inline constexpr double kDefaultSidebarWidthDip = 184.0;

// folder 行 + 可选 favorite 行的合并视图（收藏记录与目录记录在库中分离）。
struct FolderRecord {
    std::int64_t id = 0;              // folder.id（目录主键；收藏/进度关联键；relink 不变）
    std::wstring path;                // folder.display_path：显示路径，按传入原样保存（保留大小写/分隔符）
    std::wstring pathKey;             // folder.path_key：normalizePathKey(path) 的结果
    std::wstring alias;               // favorite.alias：空 = 无别名（数据库为 NULL）
    bool favorite = false;            // favorite 中存在对应行
    bool pinned = false;              // favorite.pinned（非收藏恒为 false）
    std::int64_t sortRank = 0;        // favorite.sort_rank（非收藏恒为 0）
    std::int64_t addedMs = 0;         // favorite.added_ms（非收藏恒为 0）
    std::int64_t lastVisitMs = 0;     // folder.last_visit_ms；仅 hasLastVisit==true 时有意义
    bool hasLastVisit = false;        // false 表示 last_visit_ms IS NULL（无访问历史）
    std::int64_t lastKnownCount = 0;  // folder.last_known_count；仅 hasLastKnownCount==true 时有意义
    bool hasLastKnownCount = false;   // false 表示 last_known_count IS NULL（从未统计，显示“离线”而非 0）
    std::wstring volumeFileKey;       // folder.volume_file_key：空 = NULL（不透明标识，按原样、区分大小写比较）
};

// browse_state 一行（每目录至多一条）。空字符串字段表示数据库 NULL。
struct BrowseStateRecord {
    inline static constexpr std::wstring_view kModeSingle = L"single";
    inline static constexpr std::wstring_view kModeGrid = L"grid";
    inline static constexpr std::wstring_view kSortName = L"name";
    inline static constexpr std::wstring_view kSortModified = L"modified";
    inline static constexpr std::wstring_view kSortSize = L"size";

    std::wstring mode = L"single";       // 只接受 L"single" / L"grid"
    std::wstring sortBy = L"name";       // 只接受 L"name" / L"modified" / L"size"
    bool descending = false;
    std::wstring currentFileKey;         // 空 = NULL；卷内文件身份（不透明）
    std::wstring currentRel;             // 空 = NULL；相对路径（中文/空格/emoji 均可）
    std::int64_t lastIndex = 0;          // 从 0 开始；仅 hasLastIndex==true 时有意义
    bool hasLastIndex = false;           // false 表示 last_index IS NULL（没有历史下标）
    std::wstring gridAnchorRel;          // 空 = NULL；网格顶部锚点相对路径
    double gridOffsetDip = 0.0;          // 必须是有限数；负值允许
    std::int64_t changedMs = 0;          // 操作发生时间（不是落库时间）；新旧判定用
};

// 启动设置快照；缺失或无法解析的键使用缺省值（loadSettings 不写数据库）。
struct SettingsSnapshot {
    std::string theme = "system";              // system / light / dark
    bool historyEnabled = true;                // 缺省 1
    std::int64_t historyEpoch = 0;             // 缺省 0；清历史/关闭历史时递增
    std::optional<std::int64_t> lastBrowserFolderId;  // 缺省缺失
    double sidebarWidthDip = 184.0;            // 缺省 184
    std::string background = "checkerboard";   // checkerboard / white / black
    bool lockViewport = false;                 // 缺省 0
    bool diskCacheEnabled = true;              // 缺省 1
};

class LibraryStore {
public:
    LibraryStore() noexcept;
    ~LibraryStore();
    LibraryStore(const LibraryStore&) = delete;
    LibraryStore& operator=(const LibraryStore&) = delete;

    // ------------------------------------------------------------------ 路径键
    // 纯词法规范化，不访问文件系统：
    //   1) '/' 一律换成 '\'；2) 仅 ASCII A-Z 转小写（其余字符原样保留；不做 Unicode 大小写折叠）；
    //   3) 折叠重复分隔符；去掉空段与 "." 段；".." 弹栈（不能越过根；相对路径保留前导 ".."）；
    //   4) 根：UNC "\\server\share"、盘符 "x:\" 或 "x:"、前导 "\" 均保留；除盘符根 "x:\" 外不保留尾随 '\'。
    // 例：L"D:\\Photos\\Trip\\" -> L"d:\photos\trip"；L"//Server/Share/Dir/" -> L"\\server\share\dir"。
    // 说明：大小写敏感目录与 Unicode 大小写变体不在这里等价；它们应通过 volumeFileKey（卷内身份）去重。
    [[nodiscard]] static std::wstring normalizePathKey(std::wstring_view path);

    // ------------------------------------------------------------------ 连接
    // 打开/创建数据库并完成连接配置与迁移。父目录不存在时创建。已打开时先关闭旧连接。
    // 仅支持文件路径：":memory:" 等特殊名因无法启用 WAL 而会被 journal_mode 验证拒绝。
    // dbPath 为空、目录无法创建、连接配置/迁移失败、user_version 高于 kCurrentSchemaVersion
    // （拒绝降级，不改动库内容）时返回 false 并给出 error；失败后 isOpen()==false。
    bool open(const std::wstring& dbPath, std::string* error = nullptr);
    void close() noexcept;
    [[nodiscard]] bool isOpen() const noexcept;
    // 已打开的连接的 PRAGMA user_version；未打开返回 -1。
    [[nodiscard]] int schemaVersion() const noexcept;

    // ------------------------------------------------------------------ 目录（folder）
    // 创建或更新目录记录并写 last_visit_ms=nowMs，返回合并后的记录。
    // 去重：按 path_key（规范化路径）或 volume_file_key（identityKey 非空时）查找已有行。
    //   - 仅命中其一：更新该行的 path_key/display_path/volume_file_key/last_visit_ms。
    //   - 两者都命中同一行：更新该行。
    //   - 分别命中两个不同的行：视为冲突，返回 nullopt + error，两边都不改动（不静默合并）。
    //   - 都未命中：插入新行（last_known_count 为 NULL；收藏字段为默认值）。
    // 把同一路径换一种大小写/斜杠/尾随分隔符再调用，只会更新同一行的 display_path 与 path_key。
    // 同一路径换新的 identityKey：保留目录 ID，只更新 volume_file_key。
    // identityKey 为空表示“本次未取得卷身份”：新目录的 volume_file_key 存 NULL（多个 NULL 允许）；
    // 已有目录保留原卷键不变。要显式清除卷键请用 relinkFolder(folderId, path, L"")。
    // 注意：本方法无条件写 last_visit_ms（历史开关/纪元门控由调用方负责；需要原子门控请用
    // touchFolderForVisit，或随后调用 markVisit）。
    std::optional<FolderRecord> touchFolder(const std::wstring& path, const std::wstring& identityKey,
                                            std::int64_t nowMs, std::string* error = nullptr);

    // 历史感知的 touchFolder。在同一个写事务内读取库中的 historyEnabled/historyEpoch：
    //   gate = historyEnabled(调用方传入) && 库内 historyEnabled && operationHistoryEpoch == 库内 historyEpoch。
    //   gate 通过：与 touchFolder 相同（创建或更新并写 last_visit_ms），*recorded=true。
    //   gate 不通过：不写 last_visit_ms、不创建新目录；若目录已存在（按 path_key/volume_file_key），
    //     仍更新其显示路径/卷键（identityKey 为空时保留原卷键；保留原历史状态与收藏），*recorded=false，返回该记录；
    //     若目录不存在：返回 nullopt、*recorded=false 且 *error 为空（正常跳过，不是失败）。
    // 用于 T15：旧纪元的异步访问任务不会让已清除/未记录的历史复活。
    std::optional<FolderRecord> touchFolderForVisit(const std::wstring& path, const std::wstring& identityKey,
                                                    std::int64_t nowMs, std::int64_t operationHistoryEpoch,
                                                    bool historyEnabled, bool* recorded = nullptr,
                                                    std::string* error = nullptr);

    // 以下查找失败（未找到或出错）都返回 nullopt；出错时 *error 非空，未找到时 *error 为空。
    std::optional<FolderRecord> findFolderById(std::int64_t id, std::string* error = nullptr) const;
    // 入参可以是任意写法的路径（内部先 normalizePathKey）；空路径直接返回 nullopt。
    std::optional<FolderRecord> findFolderByPath(const std::wstring& path, std::string* error = nullptr) const;
    // identityKey 为空直接返回 nullopt。
    std::optional<FolderRecord> findFolderByVolumeKey(const std::wstring& identityKey, std::string* error = nullptr) const;

    // 收藏列表：ORDER BY pinned DESC, sort_rank ASC, folder_id ASC（交接书 favorite_order）。
    std::vector<FolderRecord> listFavorites(std::string* error = nullptr) const;
    // 最近访问：非收藏（favorite 中无行）且 last_visit_ms 非空，ORDER BY last_visit_ms DESC, id DESC。
    // limit<=0 返回空；缺省 20。出错时返回空且 *error 非空。
    std::vector<FolderRecord> listRecent(int limit = kDefaultMaxRecent, std::string* error = nullptr) const;

    // ------------------------------------------------------------------ 收藏（favorite）
    // 收藏 folderId。目录不存在返回 false；已经是收藏时成功且不做任何改动（保留别名/置顶/排序/
    // added_ms）。新收藏的 sort_rank = 当前最大 sort_rank + 1（追加到末尾），pinned=0，alias=NULL。
    bool addFavorite(std::int64_t folderId, std::int64_t nowMs, std::string* error = nullptr);
    // 取消收藏：只 DELETE favorite 中该行；folder 与 browse_state 保持不变。本来不是收藏时成功且无改动。
    bool removeFavorite(std::int64_t folderId, std::string* error = nullptr);
    // 设置别名；alias 为空表示清除别名（存 NULL）。只作用于已收藏的目录（否则 false + error）。
    bool setFavoriteAlias(std::int64_t folderId, const std::wstring& alias, std::string* error = nullptr);
    bool setFavoritePinned(std::int64_t folderId, bool pinned, std::string* error = nullptr);
    // 事务内按 folderIdsInOrder 的顺序把 sort_rank 依次写成 0..n-1；未列出的收藏保持原有相对顺序
    // （按旧 sort_rank, folder_id），排在其后继续编号。ids 必须都是当前收藏且不重复，否则 false +
    // error 且不改动任何行。空列表是成功的空操作。置顶仍由 pinned DESC 优先。
    bool reorderFavorites(const std::vector<std::int64_t>& folderIdsInOrder, std::string* error = nullptr);
    // 更新 folder.last_known_count（必须 >=0；目录不存在返回 false）。成功统计值不会被“离线”清零；
    // 无法访问时调用方不应调用本方法。
    bool setFolderCount(std::int64_t folderId, std::int64_t count, std::string* error = nullptr);

    // ------------------------------------------------------------------ 浏览状态（browse_state）
    // 没有记录（或目录不存在）返回 nullopt；出错时 *error 非空。
    std::optional<BrowseStateRecord> getBrowseState(std::int64_t folderId, std::string* error = nullptr) const;
    // 交接书 9.2 的 upsert：ON CONFLICT(folder_id) DO UPDATE ... WHERE excluded.changed_ms >=
    // browse_state.changed_ms。较旧（严格小于已存 changed_ms）的写入被忽略：返回 true、
    // *written=false、不报错；相同毫秒允许覆盖（>=，后成功提交者生效）：*written=true。
    // 目录必须已存在（否则 false + error）。mode/sortBy/字段取值范围在此校验。成功即已提交（自动提交事务）。
    bool putBrowseState(std::int64_t folderId, const BrowseStateRecord& state, bool* written = nullptr,
                        std::string* error = nullptr);

    // ------------------------------------------------------------------ 设置（setting）
    // 读取原始 JSON 文本；键不存在返回 nullopt（*error 为空）；键为空直接返回 nullopt。出错时 *error 非空。
    std::optional<std::string> getSetting(const std::string& key, std::string* error = nullptr) const;
    // 写入/覆盖原始 JSON 文本（键与值都必须非空；值原样保存，不解析）。value_json 非法 JSON 不会在此被拒绝，
    // 但类型化读取会回退到缺省值。
    bool setSetting(const std::string& key, const std::string& valueJson, std::string* error = nullptr);
    // 读取全部设置并解析为快照；缺失或无法解析的字段用缺省值（缺省见 SettingsSnapshot）。
    // 不写数据库。只有 SQLite 读取失败时返回的默认快照同时带非空 *error。
    SettingsSnapshot loadSettings(std::string* error = nullptr) const;
    // 类型化写入（均校验取值）：
    bool setTheme(const std::string& theme, std::string* error = nullptr);            // system/light/dark
    // 关闭历史（false）时在同一事务内：写 historyEnabled=false、递增 historyEpoch、
    // 清空所有 folder.last_visit_ms、删除所有未收藏目录（级联删其 browse_state）、删除
    // lastBrowserFolderId（等同 clearHistory）。再次设 false 会继续递增纪元并再清理。
    // 开启（true）只写开关，不改纪元、不清数据。
    bool setHistoryEnabled(bool enabled, std::string* error = nullptr);
    // 设置/清除启动指针；非空时必须指向已存在的 folder（否则 false + error），nullopt 删除该设置。
    bool setLastBrowserFolder(std::optional<std::int64_t> folderId, std::string* error = nullptr);
    // 侧栏宽度：必须是有限且非负的数（UI 的 168–320 DIP 范围由界面层约束）。
    bool setSidebarWidth(double dips, std::string* error = nullptr);
    bool setBackground(const std::string& background, std::string* error = nullptr);  // checkerboard/white/black
    bool setLockViewport(bool locked, std::string* error = nullptr);
    bool setDiskCacheEnabled(bool enabled, std::string* error = nullptr);

    // ------------------------------------------------------------------ 历史（最近访问）
    // 仅当 historyEnabled(调用方传入) && 库内 historyEnabled && operationHistoryEpoch == currentHistoryEpoch
    // && operationHistoryEpoch == 库内 historyEpoch 时，才在写事务内更新 folder.last_visit_ms=nowMs。
    // 否则（并返回真）不写历史：*recorded=false、*error 为空。目录已不存在（例如被清除历史删掉）时
    // 同样跳过：*recorded=false、*error 为空。数据库出错才返回 false + error。
    // 写入成功后在同一事务内按 maxRecent 上限清理未收藏历史目录（见 setMaxRecent），但绝不删除
    // 本次访问的目录，也不删除收藏。
    bool markVisit(std::int64_t folderId, std::int64_t nowMs, std::int64_t operationHistoryEpoch,
                   std::int64_t currentHistoryEpoch, bool historyEnabled, bool* recorded = nullptr,
                   std::string* error = nullptr);
    // 设置最近访问上限并立即清理：持久化 maxRecent=limit（limit>=0），只保留 last_visit_ms 最新的
    // limit 个未收藏目录（NULL 视为最旧；同时间按 id 大者优先）。收藏绝不删除；收藏的 browse_state 不动。
    // 若 lastBrowserFolderId 指向被删目录则一并清除。limit=0 删除全部未收藏目录。
    bool setMaxRecent(int limit, std::string* error = nullptr);
    // 清除历史（单事务）：historyEpoch+1、清空所有 folder.last_visit_ms、删除所有未收藏目录
    // （其 browse_state 级联删除）、删除 lastBrowserFolderId 设置。收藏行（别名/置顶/排序/added_ms）
    // 与收藏的 browse_state、last_known_count 完全保留。新纪元通过 newEpoch 或 loadSettings 读取。
    // nowMs 为接口保留参数，当前不写入数据库。失败时不改变任何数据。
    bool clearHistory(std::int64_t nowMs, std::int64_t* newEpoch = nullptr, std::string* error = nullptr);

    // ------------------------------------------------------------------ 重新关联
    // 把 folderId 的路径/卷键更新为 newPath/newIdentityKey（newIdentityKey 为空表示清除卷键）。
    // 保留目录 ID、收藏（别名/置顶/排序/added_ms）、last_known_count、browse_state 与 last_visit_ms。
    // 先在事务内检查：若新的 path_key 或 volume_file_key 已被其它目录占用，返回 false + error 且
    // 不做任何修改（不合并记录）。newPath 为空、规范化后为空、目录不存在也返回 false + error。
    // 不检查新路径是否存在、不校验文件；重复目标也不会被覆盖。
    bool relinkFolder(std::int64_t folderId, const std::wstring& newPath, const std::wstring& newIdentityKey,
                      std::string* error = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace shijing::storage
