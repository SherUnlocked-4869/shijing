#pragma once

// 拾景动画解码公共接口与内部容器解析声明。
//
// 设计：
//  * 容器解析（GIF / 动画 WebP / APNG）与 WIC 逐帧解码/合成都在 WicDecoder.cpp 中实现；
//    本头文件只声明公共 API 与内部解析结果，不依赖 WIC/Win32。这样 App 工程
//    （**\*.cpp + 预编译头）唯一需要编译的解码实现仍是 WicDecoder.cpp（NotUsing PCH）。
//  * probeAnimation() 只扫描容器结构与 WIC 文件头，不解码像素、不分配整图缓冲。
//  * AVIF / HEIF / 多页 TIFF 等按静图处理（frameCount=1）；若将来系统 WIC 暴露可播放
//    多帧再扩展。HEIF 缺少系统解码扩展时由 decodeFile 返回 UnsupportedFormat。
//
// 线程：与 decodeFile 相同，须在已 CoInitializeEx 的后台线程调用；不持有全局状态。

#include "shijing/types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace shijing::imaging {

// decodeFile 的 DecodeOptions::frameIndex 取此值表示“请求默认图/海报帧”：
// APNG 的默认图不参与动画时返回海报静帧；其余情况等价于 frameIndex = 0。
constexpr std::uint32_t kDefaultImageFrame = 0xFFFFFFFFu;

// 动画信息（probeAnimation 的返回值；全部为显示方向上的语义）。
struct AnimationInfo {
    bool isAnimated = false;        // 可播放帧数 > 1
    std::uint32_t frameCount = 1;   // 可播放帧数；静图 = 1；探测失败 = 0
    std::uint32_t canvasWidth = 0;  // 画布（已按 EXIF 方向转正）源像素尺寸
    std::uint32_t canvasHeight = 0;
    // 0 = 无限循环；N > 0 = 总共播放 N 次。
    // GIF/WebP 的原始循环字段表示“额外循环次数”，这里统一为 N+1（与主流浏览器一致）；
    // APNG 的 num_plays 本身就是总播放次数，直接使用。静图恒为 0。
    std::uint32_t loopCount = 0;
    // 默认图（容器首帧/海报帧）是否作为动画帧参与播放。
    // GIF/WebP 恒为 true；APNG 首个 fcTL 在 IDAT 之后时为 false（默认图是独立静帧）。
    bool defaultImageParticipates = true;
    // 每帧显示时长（毫秒）；时长字段为 0 的帧按 100ms 归一（浏览器惯例）。
    std::vector<std::uint32_t> frameDurationsMs;
    std::uint32_t totalDurationMs = 0;
    ImageFormat format = ImageFormat::Unknown;
};

// 便宜探测：解析容器帧表与 WIC 头部信息，不解码像素。失败时 *error 有值且 frameCount=0。
AnimationInfo probeAnimation(const std::wstring& path, ViewerError* error = nullptr);

namespace detail {

// 随机读回调：成功读满 bytes 字节返回 true。由调用方（WicDecoder）提供文件句柄。
using ReadAt = std::function<bool(std::uint64_t offset, void* dst, std::size_t bytes)>;

// ---- GIF ------------------------------------------------------------------
struct GifFrameInfo {
    std::uint32_t left = 0;
    std::uint32_t top = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t delayCs = 0;   // 1/100 秒（GCE Delay）
    std::uint8_t disposal = 0;   // 0..3（4..7 按 0 处理）
    bool transparent = false;    // GCE 透明色标志
};
struct GifInfo {
    std::uint32_t width = 0;     // 逻辑屏幕（画布）尺寸
    std::uint32_t height = 0;
    bool hasLoop = false;        // 存在 NETSCAPE2.0/ANIMEXTS1.0 循环扩展
    std::uint32_t loopRaw = 0;   // 原始循环字段（0 = 无限）
    bool anyTransparent = false;
    std::vector<GifFrameInfo> frames;
};
// 解析 GIF 结构（不读 LZW 数据）；要求文件结构完整（走到 trailer）。失败填 error 并返回 false。
bool ParseGif(const ReadAt& read, std::uint64_t fileSize, GifInfo& out, ViewerError& error);

// ---- WebP -----------------------------------------------------------------
struct WebpFrameInfo {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t durationMs = 0;
    bool blend = true;              // true = alpha blend；false = 不混合（直接替换）
    bool disposeToBackground = false;
    std::uint64_t dataOffset = 0;   // ANMF 帧数据（ALPH/VP8/VP8L 子块）在文件内的起始偏移
    std::uint64_t dataSize = 0;
};
struct WebpInfo {
    bool animated = false;          // 存在 ANIM + ANMF（动画容器）
    bool hasAlphaFlag = false;      // VP8X alpha 标志
    std::uint32_t canvasWidth = 0;
    std::uint32_t canvasHeight = 0;
    std::uint32_t loopRaw = 0;      // ANIM loop_count 原始值（0 = 无限）
    std::vector<WebpFrameInfo> frames;
};
// 解析 RIFF/WEBP 动画结构；失败（截断/坏块/动画缺 ANIM 等）填 error 并返回 false。
bool ParseWebp(const ReadAt& read, std::uint64_t fileSize, WebpInfo& out, ViewerError& error);

// ---- APNG -----------------------------------------------------------------
struct ApngFrameInfo {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t delayNum = 0;
    std::uint32_t delayDen = 100;
    std::uint8_t disposeOp = 0;        // 0 NONE / 1 BACKGROUND / 2 PREVIOUS
    std::uint8_t blendOp = 0;          // 0 SOURCE / 1 OVER
    bool isDefaultImage = false;       // 该帧数据来自 IDAT（默认图参与动画）
    std::vector<std::uint8_t> data;    // 压缩帧数据（fdAT 已去掉 4 字节序号）；collectData=false 时为空
};
struct ApngInfo {
    bool hasAcTL = false;
    bool animated = false;             // acTL + 至少一帧 fcTL
    std::uint32_t canvasWidth = 0;
    std::uint32_t canvasHeight = 0;
    std::uint32_t numPlays = 0;        // acTL num_plays（0 = 无限）
    bool defaultImageParticipates = false;
    std::vector<std::uint8_t> ihdr;    // 13 字节 IHDR 数据
    bool hasTrns = false;
    // 重建独立帧 PNG 需要原样复制的 IDAT 前辅助块（整块：长度+类型+数据+CRC）。
    std::vector<std::vector<std::uint8_t>> prefixChunks;
    std::vector<ApngFrameInfo> frames;
};
// 解析 PNG 的 APNG 块。普通 PNG 返回 ok=true 且 hasAcTL=false / animated=false。
// collectData=true 时把每帧压缩数据拷入 frames[i].data（解码用）；false 时只扫描块头。
// 截断、块边界错误、fdAT/fcTL 序号不连续、acTL 帧数不一致等返回 false + error。
bool ParsePngAnimation(const ReadAt& read, std::uint64_t fileSize, bool collectData, ApngInfo& out,
                       ViewerError& error);

} // namespace detail
} // namespace shijing::imaging
