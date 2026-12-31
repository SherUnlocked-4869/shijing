#pragma once

#include "shijing/types.h"

#include <functional>

namespace shijing::ui {

using ThumbnailCallback = std::function<void(winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource)>;
using ThumbnailRequester = std::function<void(const FileEntry&, std::uint32_t, std::uint32_t, ThumbnailCallback)>;

} // namespace shijing::ui
