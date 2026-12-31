#include "shijing/cache/DiskThumbnailCache.h"

#include "Sha256.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string_view>
#include <vector>

static_assert(sizeof(wchar_t) == 2, "thumbnail keys assume UTF-16 wchar_t (Windows)");

namespace shijing::cache {
namespace {

constexpr char kKeyDomain[] = "shijing.thumbnail.key.v1";

void appendU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xffu));
}

void appendU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
    }
}

void appendWide(std::vector<std::uint8_t>& out, const std::wstring& value) {
    if (value.size() > 0xffffffffu) throw std::length_error("thumbnail key field too long");
    appendU32(out, static_cast<std::uint32_t>(value.size()));
    for (const wchar_t unit : value) {
        const auto code = static_cast<std::uint16_t>(unit);
        out.push_back(static_cast<std::uint8_t>(code & 0xffu));
        out.push_back(static_cast<std::uint8_t>((code >> 8) & 0xffu));
    }
}

} // namespace

bool isValidThumbnailKey(std::string_view key) noexcept {
    if (key.size() != 32) return false;
    for (const char c : key) {
        const bool digit = (c >= '0' && c <= '9');
        const bool lowerHex = (c >= 'a' && c <= 'f');
        if (!digit && !lowerHex) return false;
    }
    return true;
}

std::string makeThumbnailKey(const shijing::FileEntry& entry,
                             std::uint32_t targetWidth,
                             std::uint32_t targetHeight,
                             std::uint32_t formatVersion) {
    std::vector<std::uint8_t> input;
    input.reserve(256 + (entry.revision.identityKey.size() + entry.relativePath.size() + entry.name.size()) * 2);
    input.insert(input.end(), kKeyDomain, kKeyDomain + sizeof(kKeyDomain) - 1);
    appendU32(input, formatVersion);
    appendU32(input, targetWidth);
    appendU32(input, targetHeight);
    appendWide(input, entry.revision.identityKey);
    appendWide(input, entry.relativePath);
    appendWide(input, entry.name);
    appendU64(input, static_cast<std::uint64_t>(entry.revision.size));
    appendU64(input, static_cast<std::uint64_t>(entry.revision.modifiedMs));

    detail::Sha256 sha;
    sha.update(input.data(), input.size());
    const std::array<std::uint8_t, 32> digest = sha.finish();
    static constexpr char kHex[] = "0123456789abcdef";
    std::string key;
    key.resize(32);
    for (std::size_t i = 0; i < 16; ++i) {
        key[i * 2 + 0] = kHex[(digest[i] >> 4) & 0x0fu];
        key[i * 2 + 1] = kHex[digest[i] & 0x0fu];
    }
    return key;
}

} // namespace shijing::cache
