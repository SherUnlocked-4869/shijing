# 拾景缓存/性能模块（`shijing::cache`）

无 WinUI / App pch 依赖的独立 C++20 库；只使用标准库、`shijing/types.h` 与 Windows API。
本轮没有修改 App/vcxproj，以下说明供后续集成使用。

## 预算常量

`include/shijing/cache/CacheLimits.h`：

| 常量 | 值 | 用途 |
| --- | --- | --- |
| `kCpuFrameCacheCapBytes` | 64 MiB | `FrameCache` 默认上限 |
| `kGpuFrameCacheCapBytes` | 128 MiB | App 的 GPU 资源缓存上限（本库不直接分配 GPU） |
| `kInFlightDecodeCapBytes` | 128 MiB | `BudgetTracker` 默认上限 |
| `kDiskThumbnailCacheCapBytes` / `kDiskThumbnailCacheHardMaxBytes` | 512 MiB | `DiskThumbnailCache` 默认/硬上限 |

## 文件与 API 摘要

| 头文件 | 内容 |
| --- | --- |
| `DiskThumbnailCache.h` | `makeThumbnailKey`、`isValidThumbnailKey`、`DiskThumbnailCache` |
| `FrameCache.h` | CPU `DecodedFrame` LRU（`std::string` 键，`shared_ptr<DecodedFrame>` 值） |
| `BudgetTracker.h` | 线程安全的在途字节预算 |
| `IdleTrimPolicy.h` | 空闲 30 秒降内存目标计算（纯逻辑） |
| `CacheLimits.h` | 上述预算常量 |

### `DiskThumbnailCache`

- 默认根目录 `defaultRoot()` = `%LOCALAPPDATA%\Shijing\thumbnails`；构造参数 `root` 可指定
  （测试用临时目录）。库只读写 root，不会写图片所在目录。
- 键：`makeThumbnailKey(entry, targetWidth, targetHeight, formatVersion = kThumbnailCacheFormatVersion)`，
  返回 32 位小写十六进制（SHA-256 截断 128 bit）。输入为 `formatVersion`、目标宽高、
  `revision.identityKey`、`relativePath`、`name`、`revision.size`、`revision.modifiedMs`；
  不含 `entry.path` / `revision.changeGen`，因此同目录整体移动后可命中。
- 文件名 `<key>.sjthumb`；临时文件 `.tmp-<pid>-<seq>`。条目布局见 `src/DiskThumbnailCache.cpp` 顶部注释
  （148 字节固定头 + 32 字节 key + 像素 + 4 字节 CRC-32；小端）。
- `put` 只接受合法 BGRA8 预乘 `DecodedFrame`：宽高 > 0、`stride % 4 == 0`、`stride >= width*4`、
  `pixels.size() == stride*height`、quality/format 在枚举范围内；完整恢复 ticket、quality、
  ImageMetadata、stride、pixels、decodeMs、queueMs、requestId、limitedPreview。
- 写路径：同目录临时文件写全 -> `FlushFileBuffers` -> `CloseHandle` ->
  `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`。目标被另一实例读者短暂占用时，
  仅对 `ERROR_ACCESS_DENIED / ERROR_SHARING_VIOLATION / ERROR_LOCK_VIOLATION` 做最多 100 次、每次 1 ms
  的重试；目标为目录等永久错误立即失败。失败时清理临时文件。
- 读取时校验 magic、版本、flags、keyLength/key、headerBytes、totalFileBytes、pixelBytes、尺寸/stride/边界、
  quality/format/布尔字段、保留字段与整文件 CRC；损坏或超过当前预算的条目会被删除并返回 miss。
- 淘汰：`totalBytes > maxBytes` 时按 LRU 删除。访问顺序在会话内用内存 LRU 表；启动 `scan()` 以文件的
  最后写入时间作为冷热初始顺序（读取不更新文件时间）。总用量为编码后的磁盘字节数（含头/键/CRC）。
- `setMaxBytes` 与构造参数被限制到 `[0, 512 MiB]`；`setMaxBytes` 立即按 LRU 淘汰。
- 禁用：`setEnabled(false)` 后 `get` 返回 miss、`put` 不写；已有文件与内存索引保留（设置页仍能显示占用），
  `setEnabled(true)` 会 `scan()` 重建索引。`clear()` 在禁用时也能清空文件与索引。
- `scan()`、`cleanupStaleTemps(maxAge = 24h)`、`stats()`、`resetStats()`、`ready()`、`root()` 均已提供。
  启动扫描/再次启用时删除超过 24 小时的同格式临时文件，不碰 root 下其它文件。
- 线程安全：同一实例所有公开方法由内部 mutex 串行化（含磁盘 I/O）。

### `FrameCache`

`get/put/clear/trim/trimTo/setMaxBytes/bytes/entryCount/maxBytes/setEvictCallback`。
计数口径为 `frame->pixels.size()`（与旧 App 一致）；默认 64 MiB。内部 mutex，线程安全。
`get` 命中移到 MRU 并返回同一 `shared_ptr`。`put(nullptr)` 或大于上限的帧返回 `false` 且不改动已有条目；
同键覆盖按新帧字节重算但不触发 evict 回调。evict 回调在释放内部锁后同步调用（可重入缓存、可查询 `bytes()`），
覆盖容量淘汰、`trim/trimTo/setMaxBytes` 与 `clear`；回调抛异常被吞掉。`trimTo(target, keepKey)` 用于空闲降内存，
`keepKey` 即使自身大于 target 也会保留。

### `BudgetTracker`

`tryReserve(bytes)`（不超上限才成功，bytes==0 总成功）、`release(bytes)`（返回实际释放字节，超量截断）、
`inFlightBytes/cap/peakBytes/setCap/resetPeak/stats`。内部 mutex，可从 UI/解码/预读线程调用。
`setCap` 低于当前在途量时不强制回收已有预留，只阻止新预留，直到在途量回到新上限内。

### `IdleTrimPolicy`

纯逻辑，不依赖 WinUI 定时器，默认 30 秒；`noteActivity(now)/noteActivity()/isIdle(now)/targets(now,
currentFrameBytes, visibleThumbnailBytes)`；另有纯函数 `computeIdleTrimTargets(...)`。空闲时目标为
当前帧像素字节数与可见缩略图资源字节数（未空闲时目标字段为 0，必须先检查 `idle`）。类本身不内部同步，预期在 UI 线程使用。

## 测试

```powershell
tests/CacheTests/run-tests.ps1 -Config Release   # 默认即 Release
tests/CacheTests/run-tests.ps1 -Config Debug
tests/CacheTests/run-tests.ps1 -Config Release -Rebuild
```

CMake 工程构建到 `out/cache`，测试 exe 为 `out/cache/bin/<Config>/CacheTests.exe`；测试临时数据只写
`out/cache/test-temp/run-<pid>`，运行结束清理。与 WIC 测试脚本一样在去重环境块中启动 cmake/MSBuild。
最近一次本地验证：Release 与 Debug 均为 `SUMMARY: 18 tests, 789 checks, 0 failures (18 passed)`，
Release 另重复运行 5 次全通过。

## App 后续集成点（MainWindow / DecodeService）

> 本轮写权限限制在 `src/Shijing.Cache/**`、`tests/CacheTests/**`、`out/cache/**`，以下为建议接线，未改 App。

### 构建接入

1. 把 `src/Shijing.Cache/src/*.cpp` 加入 App 工程（`PrecompiledHeader=NotUsing`，**不要**包含 App `pch.h`），
   或让 App 链接 CMake 静态库 `shijing_cache`；包含目录加 `src/Shijing.Core/include` 与 `src/Shijing.Cache/include`。
2. 公共头文件为纯标准 C++ + `shijing/types.h`；实现需要 `NOMINMAX`、`WIN32_LEAN_AND_MEAN`，使用 `/utf-8`、C++20。

### 1) `DiskThumbnailCache` 接到 `MainWindow::RequestThumbnail`

在 `MainWindow` 增加成员（一次构造、长期复用）：

```cpp
shijing::cache::DiskThumbnailCache thumbDiskCache_;
```

`RequestThumbnail(entry, tw, th, callback)` 中：

```cpp
const std::string diskKey = shijing::cache::makeThumbnailKey(entry, tw, th);
```

- 先保留现有 `thumbSources_` 命中 / `thumbPending_` 合并回调的快速路径；未命中时查磁盘：
  `shijing::DecodedFrame cachedFrame;` `if (thumbDiskCache_.get(diskKey, cachedFrame))`，用
  `MakeSoftwareBitmapSource(cachedFrame)` 得到 `SoftwareBitmapSource`，插入 `thumbSources_`/`thumbLru_`、
  `TrimThumbnailCache()`，再回调并 return。`MakeSoftwareBitmapSource` 失败时继续走解码，不要回调空源。
- 未命中才提交解码。在解码完成回调里（可以在 worker 线程、`queue.TryEnqueue` 之前，`put` 线程安全）
  加 `if (shared->ok) thumbDiskCache_.put(diskKey, shared->frame);`，然后再走现有 UI 线程构 bitmap 的逻辑。
  这样磁盘写入/Flush 不占 UI 线程；`put` 失败（禁用、超限、IO）不影响正常展示。
- `get` 会在内部锁内做一次磁盘读取；基线缩略图通常很小，命中路径可留在 UI 线程。若后续发现滚动卡顿，
  可把磁盘命中检查移到解码 worker，再统一用 DispatcherQueue 回调 UI。
- 键已包含目标 `tw/th` 与文件版本元数据；尺寸或文件版本变化自然 miss，不需要手动失效。
- 打开目录时不要把 `root` 改成图片目录；使用默认根目录或设置中独立路径。

### 2) `FrameCache` 替换 `frameCache_` 手写 LRU

`MainWindow.h`：`#include "shijing/cache/FrameCache.h"`，用 `shijing::cache::FrameCache frameCache_;`
替换 `frameCache_` + `frameCacheLru_` + `frameCacheBytes_`（`kFrameCacheCap` 可删）。`FrameCache::put` 默认上限即
64 MiB，语义对齐旧代码（按 `pixels.size()` 计数、单帧超上限拒绝、同键覆盖、按 LRU 淘汰）。

键需从 `std::wstring` 改为 `std::string`（UTF-8 或稳定哈希）。推荐让 `MakeCacheKey` 返回 `std::string`，
并复用稳定哈希（`makeThumbnailKey` 本身不含 quality，因此 CPU 帧键要附加 quality）：

```cpp
std::string MainWindow::MakeCacheKey(const shijing::FileEntry& entry, shijing::DecodeQuality quality,
                                     std::uint32_t tw, std::uint32_t th) const {
    return shijing::cache::makeThumbnailKey(entry, tw, th) +
           "|q" + std::to_string(static_cast<int>(quality));
}
```

然后替换实现：`CacheGet(key)` -> `frameCache_.get(key)`；`CachePut(key, frame)` ->
`frameCache_.put(key, std::move(frame))`；`CacheClear()` -> `frameCache_.clear()`；
预读里的 `frameCache_.find(key) != end()` 改为 `frameCache_.get(key) != nullptr`（命中会 touch，可接受；
如不想 touch 可后续给 `FrameCache` 增加 `contains`）。需要 telemetry 时用 `setEvictCallback`。

### 3) `BudgetTracker` 接入 `DecodeService` / 预读

推荐由 `DecodeService` 持有一个 `shijing::cache::BudgetTracker budget_;`（默认 128 MiB，线程安全），
或在 `MainWindow` 持有并在 `submit` 之前调用：

- 估算单任务像素字节：`uint64_t bytes = uint64_t(targetWidth) * targetHeight * 4`（按实际输出尺寸估算，
  预读/缩略图可用其目标尺寸；也可加解码器中间缓冲的保守余量）。
- 在提交前 `if (!budget_.tryReserve(bytes))`：缩略图/预读可直接跳过本次任务（或延后），交互任务可降级尺寸后重试；
  `tryReserve` 成功后再 `decode_.submit(...)`。
- 每个任务必须且只释放一次：把 `reservedBytes` 存在 job 上，在成功/失败/取消/异常/`stop()` 所有路径
  `budget_.release(reservedBytes)`（RAII guard 最稳妥）。建议在回调完成、帧的所有权交给调用方后再 release，
  使预留覆盖真正在途的内存；取消/停止路径同样要 release。
- `PrefetchNeighbors`：先检查 `FrameCache` 是否已有该键，再对未命中邻居 `tryReserve`，失败就跳过预读，
  不要把预读队列堆满。`FrameCache` 管已缓存帧，`BudgetTracker` 管尚未交付的在途帧，两者不要混用同一个上限。
- GPU 128 MiB 预算目前为常量 `kGpuFrameCacheCapBytes`；若后续显存/纹理缓存可配置，可直接用同一常量作为
  对应 GPU 资源管理的上限或传入构造参数。

### 4) 空闲 30 秒降内存

`MainWindow` 增加 `shijing::cache::IdleTrimPolicy idlePolicy_;`，在选图/滚动/缩放/换目录等交互处
`idlePolicy_.noteActivity()`；现有 30 秒 `DispatcherQueueTimer` 触发时：

```cpp
const auto targets = idlePolicy_.targets(std::chrono::steady_clock::now(),
    currentFrame ? currentFrame->pixels.size() : 0, visibleThumbnailBytes);
if (targets.idle) {
    frameCache_.trimTo(targets.cpuFrameTargetBytes, currentFrameKey); // 保留当前帧
    // 内存中的缩略图源缓存按 targets.thumbnailTargetBytes 从 LRU 尾淘汰，保留可见范围
}
```

`visibleThumbnailBytes` 由网格/胶片条的可见范围与每张缩略图尺寸估算；磁盘缩略图缓存是持久缓存，不参与该降内存。

### 5) 设置页需要暴露的磁盘缓存方法

- 启用开关：`enabled()` / `setEnabled(bool)`（禁用不删文件、不读不写；重新启用会 scan）。
- 占用显示：`usageBytes()`（字节）、`entryCount()`、`maxBytes()`、`stats()`、`root()`。
- 清空：`clear()`（启用/禁用状态均可用；只删本库命名格式的条目与临时文件）。
- 预算：`setMaxBytes(bytes)`（自动限制到 512 MiB 硬上限并立即 LRU 淘汰；测试可用小值）。
- 诊断/清理：`scan()`、`cleanupStaleTemps()`、`resetStats()`、`ready()`。

## 已知限制 / 取舍

- 同实例方法由 mutex 串行化，包括磁盘 I/O；高并发场景下 `put/get` 在 UI 线程可能造成延迟（建议 put 放 worker）。
- 多实例并发同键读写在普通路径可用（原子替换 + 短重试）；但多实例同时 `scan()` / `clear()` 没有跨进程协调，
  一个实例的 `clear()` 可能删掉另一个实例正在写的 `.tmp`；App 应只持有一个 `DiskThumbnailCache`。
- 淘汰/损坏删除为 best-effort：文件被其它进程独占而删不掉时 `stats().ioErrors` 会计数，内存索引仍移除，
  重启 `scan()` 时会重新发现并按预算淘汰。
- 缓存是未压缩的原始 BGRA 像素（含头/键/CRC）；单条目大于当前 `maxBytes` 的 put 会被拒绝。
- 启动 `scan()` 会完整读取并校验每个缓存条目（上限 512 MiB）；目录枚举/读取异常计入 `stats().ioErrors`，不影响其它条目。
- 键不包含文件内容哈希，调用方必须保证 `FileEntry` 的 size/modified/identity 能代表文件版本；同一键写入不同帧
  会原子覆盖旧条目（不会损坏）。
- 没有把缓存/预算集成进 App（本轮禁止修改 MainWindow/DecodeService/vcxproj）；测试只覆盖独立库本身。
