#pragma once

// 拾景缓存/性能模块的统一预算常量。
// CPU 帧缓存、GPU 资源缓存、解码/预读在途字节与磁盘缩略图缓存是四个独立的预算。

#include <cstdint>

namespace shijing::cache {

inline constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;

// App 内存中的 DecodedFrame LRU（FrameCache 的默认上限）。
inline constexpr std::uint64_t kCpuFrameCacheCapBytes = 64ULL * kMiB;

// GPU 侧资源（纹理/缩略图源）预算；由 App 的 GPU 资源管理使用，本库不直接分配 GPU 资源。
inline constexpr std::uint64_t kGpuFrameCacheCapBytes = 128ULL * kMiB;

// 同时处于解码/预读管线中的像素字节上限（BudgetTracker 的默认上限）。
inline constexpr std::uint64_t kInFlightDecodeCapBytes = 128ULL * kMiB;

// 磁盘缩略图缓存的默认上限与不可突破的硬上限（512 MiB）。
inline constexpr std::uint64_t kDiskThumbnailCacheCapBytes = 512ULL * kMiB;
inline constexpr std::uint64_t kDiskThumbnailCacheHardMaxBytes = 512ULL * kMiB;

} // namespace shijing::cache
