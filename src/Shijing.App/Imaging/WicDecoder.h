#pragma once

#include "shijing/types.h"
#include "AnimationDecoder.h" // AnimationInfo / probeAnimation / kDefaultImageFrame

#include <atomic>
#include <string>

namespace shijing::imaging {

// 解码选项。Fit 表示按目标尺寸做适配解码（不放大源图）；Detail 表示取原始分辨率，
// 若超出预算且 allowLimitedPreview 为真，则降级为受限预览并置 limitedPreview。
struct DecodeOptions {
    std::wstring path;
    DecodeQuality quality = DecodeQuality::Fit;
    std::uint32_t targetWidth = 0;   // 物理像素；0 表示不限制
    std::uint32_t targetHeight = 0;
    std::uint64_t maxOutputPixels = 64'000'000;
    bool allowLimitedPreview = true;
    const std::atomic<bool>* cancel = nullptr;
    // 动画帧请求：0 = 第一播放帧 / 静图；N = 第 N 个可播放帧（GIF/WebP/APNG）；
    // kDefaultImageFrame(0xFFFFFFFF) = 默认图/海报帧（APNG 默认图不参与动画时返回海报静帧，
    // 其余情况等价于 0）。静图只接受 0 与 kDefaultImageFrame，其它值返回 DecodeFailed。
    // 返回帧同样是 BGRA 预乘，并在合成/解码后按 EXIF 方向与 Fit/Detail 规则缩放。
    std::uint32_t frameIndex = 0;
};

struct DecodeOutcome {
    bool ok = false;
    DecodedFrame frame;
    ViewerError error;
    double headerMs = 0.0;
};

// 在后台线程调用。调用方负责 COM 初始化（CoInitializeEx）。返回拥有所有权的 BGRA 预乘像素。
// 静图：默认 frameIndex=0。动画（GIF / 动画 WebP / APNG）：options.frameIndex 选择可播放帧，
// 先按容器规范完成 disposal/blend 合成，再套用 EXIF 方向与 Fit/Detail 缩放/预算规则；
// 返回的 DecodedFrame::meta 带 animated / frameCount / frameIndex / frameDurationMs。
// 可用 probeAnimation() 先探测帧数、每帧时长与循环次数（便宜，不解像素）。
DecodeOutcome decodeFile(const DecodeOptions& options);
// 仅探测容器，不分配整图像素。
ImageFormat probeFormat(const std::wstring& path, ViewerError* error = nullptr);
// 完整读取文件头/方向/尺寸（供信息面板和测试使用）。
bool readMetadata(const std::wstring& path, ImageMetadata& out, ViewerError* error = nullptr);

} // namespace shijing::imaging
