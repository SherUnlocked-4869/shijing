#pragma once

#include "shijing/types.h"

#include <functional>

namespace shijing::ui {

// aspect = 缩略图/原图宽高比（width / height），供胶片带与原始比例网格排版使用。
using ThumbnailCallback = std::function<void(winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource, double aspect)>;
using ThumbnailRequester = std::function<void(const FileEntry&, std::uint32_t, std::uint32_t, ThumbnailCallback)>;

} // namespace shijing::ui
