#pragma once

// 测试数据工厂：FileEntry / DecodedFrame。

#include "shijing/types.h"

#include <bit>
#include <cstdint>
#include <string>
#include <vector>

namespace cachetest {

inline shijing::FileEntry makeEntry(const std::wstring& name = L"照片 001.jpg") {
    shijing::FileEntry entry;
    entry.path = L"D:\\图片\\2024\\旅行\\" + name;
    entry.name = name;
    entry.relativePath = L"2024/旅行/" + name;
    entry.revision.identityKey = L"vol:AA11/0001";
    entry.revision.modifiedMs = 1700000000123LL;
    entry.revision.size = 123456789LL;
    entry.revision.changeGen = 7;
    entry.format = shijing::ImageFormat::Jpeg;
    return entry;
}

// stride 可以大于 width*4（含行尾 padding），像素覆盖整个 stride*height。
// uniformFill 非零时整块像素都为该值，方便并发的原子撕裂检测；否则为确定性图案。
inline shijing::DecodedFrame makeFrame(std::uint32_t width = 3, std::uint32_t height = 2,
                                       std::uint32_t stride = 16, std::uint8_t uniformFill = 0) {
    shijing::DecodedFrame frame;
    frame.ticket = shijing::Ticket{ 11, 22, 33, 44 };
    frame.quality = shijing::DecodeQuality::Detail;
    frame.meta.width = width;
    frame.meta.height = height;
    frame.meta.sourceWidth = 4000;
    frame.meta.sourceHeight = 3000;
    frame.meta.format = shijing::ImageFormat::WebP;
    frame.meta.orientation = 6;
    frame.meta.hasAlpha = true;
    frame.meta.limitedPreview = true;
    frame.stride = stride;
    frame.pixels.resize(static_cast<std::size_t>(stride) * height);
    if (uniformFill != 0) {
        for (std::uint8_t& value : frame.pixels) value = uniformFill;
    } else {
        for (std::size_t i = 0; i < frame.pixels.size(); ++i) {
            frame.pixels[i] = static_cast<std::uint8_t>((i * 37u + 11u) & 0xffu);
        }
    }
    frame.decodeMs = 12.75;
    frame.queueMs = 3.5;
    frame.requestId = 0x123456789abcdef0ULL;
    frame.limitedPreview = true;
    return frame;
}

inline bool sameFrame(const shijing::DecodedFrame& a, const shijing::DecodedFrame& b) {
    if (!(a.ticket == b.ticket)) return false;
    if (a.quality != b.quality) return false;
    if (a.meta.width != b.meta.width || a.meta.height != b.meta.height) return false;
    if (a.meta.sourceWidth != b.meta.sourceWidth || a.meta.sourceHeight != b.meta.sourceHeight) return false;
    if (a.meta.format != b.meta.format || a.meta.orientation != b.meta.orientation) return false;
    if (a.meta.hasAlpha != b.meta.hasAlpha || a.meta.limitedPreview != b.meta.limitedPreview) return false;
    if (a.stride != b.stride || a.pixels != b.pixels) return false;
    if (std::bit_cast<std::uint64_t>(a.decodeMs) != std::bit_cast<std::uint64_t>(b.decodeMs)) return false;
    if (std::bit_cast<std::uint64_t>(a.queueMs) != std::bit_cast<std::uint64_t>(b.queueMs)) return false;
    if (a.requestId != b.requestId || a.limitedPreview != b.limitedPreview) return false;
    return true;
}

} // namespace cachetest
