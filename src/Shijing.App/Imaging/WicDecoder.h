#pragma once

#include "shijing/types.h"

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
};

struct DecodeOutcome {
    bool ok = false;
    DecodedFrame frame;
    ViewerError error;
    double headerMs = 0.0;
};

// 在后台线程调用。调用方负责 COM 初始化（CoInitializeEx）。返回拥有所有权的 BGRA 像素。
DecodeOutcome decodeFile(const DecodeOptions& options);
// 仅探测容器，不分配整图像素。
ImageFormat probeFormat(const std::wstring& path, ViewerError* error = nullptr);
// 完整读取文件头/方向/尺寸（供信息面板和测试使用）。
bool readMetadata(const std::wstring& path, ImageMetadata& out, ViewerError* error = nullptr);

} // namespace shijing::imaging
