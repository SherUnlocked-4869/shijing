#pragma once

// 内部实现：CRC-32/IEEE（多项式 0xEDB88320，初值/终值异或 0xFFFFFFFF）。

#include <array>
#include <cstddef>
#include <cstdint>

namespace shijing::cache::detail {

inline std::uint32_t crc32(const std::uint8_t* data, std::size_t length) noexcept {
    static constexpr std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit) {
                value = (value & 1u) ? (0xedb88320u ^ (value >> 1)) : (value >> 1);
            }
            t[i] = value;
        }
        return t;
    }();
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < length; ++i) {
        crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    }
    return ~crc;
}

} // namespace shijing::cache::detail
