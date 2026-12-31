// 拾景照片元数据读取（真实 EXIF / XMP / ICC；WIC 只读查询）。
//
// 实现要点：
//  * 只用只读 WIC 接口：CreateDecoderFromFilename(GENERIC_READ, WICDecodeMetadataCacheOnDemand)
//    -> GetFrame(0) -> GetMetadataQueryReader / GetColorContexts / GetPixelFormat。不取像素、不改文件。
//  * EXIF：按容器选择 IFD 前缀（JPEG /app1/ifd、TIFF 与 WebP /ifd、PNG /eXIf/ifd、HEIF /exif/ifd 等），
//    再按标准标签号查询 IFD0（/{ushort=N}）与 EXIF IFD（/exif/{ushort=N}）。
//  * XMP / 属性回退：直接标签读不到时查询 System.Photo.*（WIC 通过照片元数据策略解析 XMP）。
//    日期的最后回退 System.Photo.DateTaken 返回 UTC FILETIME（策略把记录时间当本地时间换算），这里换回本地时间展示。
//  * 缺项留空：不写默认值，绝不以文件修改时间代替拍摄时间；只做格式校验与单位格式化。
//  * 色彩空间：优先嵌入 ICC 的 desc 标签（desc / mluc）；其次色彩上下文中的 EXIF ColorSpace；
//    最后查询 EXIF 标签 40961 / System.Image.ColorSpace。
//  * 位深：按帧的实际像素格式映射每通道位深，只查询格式，不做像素转换。
//  * 任何异常或 HRESULT 失败都以空结果兜底；无静态可变状态，不长期持有对象。
#include "pch.h"
#include "PhotoMetadata.h"

#include <objbase.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

namespace shijing::imaging {
namespace {

using Microsoft::WRL::ComPtr;

constexpr std::size_t kMaxTextUnits = 256;          // 输出字符串长度上限
constexpr std::size_t kMaxRawTextUnits = 4096;      // 读取原始元数据字符串的上限
constexpr std::size_t kMaxIccProfileBytes = 4u * 1024u * 1024u;
constexpr UINT kMaxColorContexts = 8;

// ===========================================================================
// 字符串 / PROPVARIANT 基础工具
// ===========================================================================

bool IsSpaceOrControl(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\v' || c == L'\f' ||
           c == 0x00A0 || c == 0x3000 || c < 0x20 || c == 0x7F;
}

// 去除首尾空白/控制字符，把内部连续空白压成一个空格；遇 NUL 停止；截断到 kMaxTextUnits。
std::wstring CleanText(const wchar_t* text, std::size_t length) {
    std::wstring out;
    if (!text) return out;
    out.reserve(std::min<std::size_t>(length, 64));
    bool pendingSpace = false;
    for (std::size_t i = 0; i < length && out.size() < kMaxTextUnits; ++i) {
        const wchar_t c = text[i];
        if (c == L'\0') break;
        if (IsSpaceOrControl(c)) {
            if (!out.empty()) pendingSpace = true;
            continue;
        }
        if (pendingSpace) {
            out.push_back(L' ');
            pendingSpace = false;
        }
        out.push_back(c);
    }
    while (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

// EXIF 规范为 ASCII；非 ASCII 字节多是厂商扩展或 UTF-8：先按严格 UTF-8 解码，失败再回退系统 ANSI 代码页。
std::wstring WidenAnsi(const char* text, std::size_t maxBytes) {
    if (!text) return {};
    std::size_t bytes = 0;
    while (bytes < maxBytes && text[bytes] != '\0') ++bytes;
    if (bytes == 0) return {};
    if (bytes > kMaxRawTextUnits) bytes = kMaxRawTextUnits;
    const int sourceBytes = static_cast<int>(bytes);
    int needed = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, sourceBytes, nullptr, 0);
    UINT codePage = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (needed <= 0) {
        codePage = CP_ACP;
        flags = 0;
        needed = ::MultiByteToWideChar(codePage, flags, text, sourceBytes, nullptr, 0);
    }
    if (needed <= 0 || needed > static_cast<int>(kMaxRawTextUnits)) return {};
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    if (::MultiByteToWideChar(codePage, flags, text, sourceBytes, wide.data(), needed) <= 0) return {};
    return wide;
}

class PropVariant {
public:
    PropVariant() { ::PropVariantInit(&value_); }
    ~PropVariant() { ::PropVariantClear(&value_); }
    PropVariant(const PropVariant&) = delete;
    PropVariant& operator=(const PropVariant&) = delete;
    PROPVARIANT& get() { return value_; }
    const PROPVARIANT& get() const { return value_; }

private:
    PROPVARIANT value_;
};

// 从 PROPVARIANT 提取可展示文本（LPSTR / LPWSTR / BSTR 及其向量取首项）。
std::wstring PropToString(const PROPVARIANT& pv) {
    switch (pv.vt) {
        case VT_LPSTR: {
            if (!pv.pszVal) return {};
            const std::wstring wide = WidenAnsi(pv.pszVal, kMaxRawTextUnits);
            return CleanText(wide.c_str(), wide.size());
        }
        case VT_LPWSTR: {
            if (!pv.pwszVal) return {};
            return CleanText(pv.pwszVal, ::wcsnlen(pv.pwszVal, kMaxRawTextUnits));
        }
        case VT_BSTR: {
            if (!pv.bstrVal) return {};
            return CleanText(pv.bstrVal, ::wcsnlen(pv.bstrVal, kMaxRawTextUnits));
        }
        case VT_VECTOR | VT_LPSTR: {
            if (pv.calpstr.cElems == 0 || !pv.calpstr.pElems || !pv.calpstr.pElems[0]) return {};
            const std::wstring wide = WidenAnsi(pv.calpstr.pElems[0], kMaxRawTextUnits);
            return CleanText(wide.c_str(), wide.size());
        }
        case VT_VECTOR | VT_LPWSTR: {
            if (pv.calpwstr.cElems == 0 || !pv.calpwstr.pElems || !pv.calpwstr.pElems[0]) return {};
            return CleanText(pv.calpwstr.pElems[0], ::wcsnlen(pv.calpwstr.pElems[0], kMaxRawTextUnits));
        }
        case VT_VECTOR | VT_BSTR: {
            if (pv.cabstr.cElems == 0 || !pv.cabstr.pElems || !pv.cabstr.pElems[0]) return {};
            return CleanText(pv.cabstr.pElems[0], ::wcsnlen(pv.cabstr.pElems[0], kMaxRawTextUnits));
        }
        default:
            return {};
    }
}

// 解析 "2.8" 或 "28/10" 形式的数字文本。
bool ParseNumberText(const wchar_t* text, double& out) {
    if (!text) return false;
    const wchar_t* p = text;
    while (*p == L' ' || *p == L'\t') ++p;
    if (*p == L'\0') return false;
    wchar_t* end = nullptr;
    const double numerator = ::wcstod(p, &end);
    if (end == p || !std::isfinite(numerator)) return false;
    while (*end == L' ' || *end == L'\t') ++end;
    double value = numerator;
    if (*end == L'/') {
        const wchar_t* denominatorStart = end + 1;
        wchar_t* end2 = nullptr;
        const double denominator = ::wcstod(denominatorStart, &end2);
        if (end2 == denominatorStart || !std::isfinite(denominator) || denominator == 0.0) return false;
        value = numerator / denominator;
    }
    if (!std::isfinite(value)) return false;
    out = value;
    return true;
}

// 数值型 PROPVARIANT -> double。用于 FNumber / ExposureTime / FocalLength 等 RATIONAL 字段。
// 系统 WIC 解码器把 RATIONAL 返回为 VT_R8；VT_UI8 分支兼容把 (分子,分母) 打包为
// (低 32 位,高 32 位) 的第三方解码器。字符串分支兼容返回 "28/10" 文本的解码器。
bool PropToDouble(const PROPVARIANT& pv, double& out) {
    switch (pv.vt) {
        case VT_R8:
            if (!std::isfinite(pv.dblVal)) return false;
            out = pv.dblVal;
            return true;
        case VT_R4:
            if (!std::isfinite(pv.fltVal)) return false;
            out = static_cast<double>(pv.fltVal);
            return true;
        case VT_UI8: {
            const DWORD denominator = pv.uhVal.HighPart;
            if (denominator == 0) return false;
            out = static_cast<double>(pv.uhVal.LowPart) / static_cast<double>(denominator);
            return std::isfinite(out);
        }
        case VT_I8: out = static_cast<double>(pv.hVal.QuadPart); return std::isfinite(out);
        case VT_UI4: out = static_cast<double>(pv.ulVal); return true;
        case VT_UINT: out = static_cast<double>(pv.uintVal); return true;
        case VT_I4: out = static_cast<double>(pv.lVal); return true;
        case VT_INT: out = static_cast<double>(pv.intVal); return true;
        case VT_UI2: out = static_cast<double>(pv.uiVal); return true;
        case VT_I2: out = static_cast<double>(pv.iVal); return true;
        case VT_UI1: out = static_cast<double>(pv.bVal); return true;
        case VT_I1: out = static_cast<double>(pv.cVal); return true;
        case VT_LPSTR: {
            if (!pv.pszVal) return false;
            const std::wstring text = WidenAnsi(pv.pszVal, kMaxRawTextUnits);
            return ParseNumberText(text.c_str(), out);
        }
        case VT_LPWSTR: return pv.pwszVal && ParseNumberText(pv.pwszVal, out);
        case VT_BSTR: return pv.bstrVal && ParseNumberText(pv.bstrVal, out);
        default: return false;
    }
}

// 非负整数型 PROPVARIANT -> uint32。用于 ISO / 等效焦距 / EXIF ColorSpace；兼容向量取首项。
bool PropToUInt(const PROPVARIANT& pv, std::uint32_t& out) {
    const auto fromDouble = [&out](double v) -> bool {
        if (!std::isfinite(v) || v < -0.5 || v > 4294967295.0) return false;
        const double rounded = std::round(v);
        if (rounded < 0.0 || rounded > 4294967295.0) return false;
        out = static_cast<std::uint32_t>(rounded);
        return true;
    };
    switch (pv.vt) {
        case VT_UI1: out = pv.bVal; return true;
        case VT_UI2: out = pv.uiVal; return true;
        case VT_UI4: out = pv.ulVal; return true;
        case VT_UINT: out = pv.uintVal; return true;
        case VT_I1: if (pv.cVal < 0) return false; out = static_cast<std::uint32_t>(pv.cVal); return true;
        case VT_I2: if (pv.iVal < 0) return false; out = static_cast<std::uint32_t>(pv.iVal); return true;
        case VT_I4: if (pv.lVal < 0) return false; out = static_cast<std::uint32_t>(pv.lVal); return true;
        case VT_INT: if (pv.intVal < 0) return false; out = static_cast<std::uint32_t>(pv.intVal); return true;
        case VT_UI8:
            if (pv.uhVal.QuadPart > 0xFFFFFFFFull) return false;
            out = static_cast<std::uint32_t>(pv.uhVal.QuadPart);
            return true;
        case VT_I8:
            if (pv.hVal.QuadPart < 0 || pv.hVal.QuadPart > 0xFFFFFFFFll) return false;
            out = static_cast<std::uint32_t>(pv.hVal.QuadPart);
            return true;
        case VT_R8: return fromDouble(pv.dblVal);
        case VT_R4: return fromDouble(static_cast<double>(pv.fltVal));
        case VT_VECTOR | VT_UI2:
            if (pv.caui.cElems == 0 || !pv.caui.pElems) return false;
            out = pv.caui.pElems[0];
            return true;
        case VT_VECTOR | VT_I2:
            if (pv.cai.cElems == 0 || !pv.cai.pElems || pv.cai.pElems[0] < 0) return false;
            out = static_cast<std::uint32_t>(pv.cai.pElems[0]);
            return true;
        case VT_VECTOR | VT_UI4:
            if (pv.caul.cElems == 0 || !pv.caul.pElems) return false;
            out = pv.caul.pElems[0];
            return true;
        case VT_VECTOR | VT_I4:
            if (pv.cal.cElems == 0 || !pv.cal.pElems || pv.cal.pElems[0] < 0) return false;
            out = static_cast<std::uint32_t>(pv.cal.pElems[0]);
            return true;
        case VT_VECTOR | VT_R8:
            if (pv.cadbl.cElems == 0 || !pv.cadbl.pElems) return false;
            return fromDouble(pv.cadbl.pElems[0]);
        default: {
            const std::wstring text = PropToString(pv);
            if (text.empty()) return false;
            double value = 0.0;
            return ParseNumberText(text.c_str(), value) && fromDouble(value);
        }
    }
}

// ===========================================================================
// 展示格式（与数据分离：只格式化已读到的真实值，非法/零值不输出）
// ===========================================================================

std::wstring FormatNumber(double value, int maxDecimals) {
    if (!std::isfinite(value)) return {};
    maxDecimals = std::clamp(maxDecimals, 0, 6);
    wchar_t buffer[64] = {};
    if (::swprintf(buffer, _countof(buffer), L"%.*f", maxDecimals, value) < 0) return {};
    std::wstring text(buffer);
    if (text.find(L'.') != std::wstring::npos) {
        while (!text.empty() && text.back() == L'0') text.pop_back();
        if (!text.empty() && text.back() == L'.') text.pop_back();
    }
    if (text == L"-0") text = L"0";
    return text;
}

std::wstring FormatFNumber(double value) {
    if (!std::isfinite(value) || !(value > 0.0) || value > 10000.0) return {};
    const std::wstring number = FormatNumber(value, 2);
    return number.empty() ? std::wstring{} : L"f/" + number;
}

std::wstring FormatExposureTime(double seconds) {
    if (!std::isfinite(seconds) || !(seconds > 0.0) || seconds > 1.0e9) return {};
    if (seconds < 1.0) {
        const double inverse = 1.0 / seconds;
        const double rounded = std::round(inverse);
        // 摄影常见分数快门（1/125、1/250、1/3 等）：倒数接近整数才写成 1/N，否则显示小数秒。
        if (rounded >= 2.0 && rounded <= 1.0e7 &&
            std::fabs(inverse - rounded) <= std::max(1.0e-3, rounded * 1.0e-4)) {
            wchar_t buffer[48] = {};
            if (::swprintf(buffer, _countof(buffer), L"1/%.0f s", rounded) > 0) return buffer;
        }
    }
    const int decimals = seconds < 0.1 ? 4 : (seconds < 1.0 ? 3 : 2);
    const std::wstring number = FormatNumber(seconds, decimals);
    return number.empty() ? std::wstring{} : number + L" s";
}

std::wstring FormatMillimetres(double value) {
    if (!std::isfinite(value) || !(value > 0.0) || value > 1.0e6) return {};
    const std::wstring number = FormatNumber(value, 2);
    return number.empty() ? std::wstring{} : number + L" mm";
}

std::wstring FormatIso(std::uint32_t value) {
    if (value == 0) return {};
    return L"ISO " + std::to_wstring(value);
}

// ===========================================================================
// 日期（只解析真实元数据文本；输出 YYYY-MM-DD HH:MM:SS）
// ===========================================================================

bool ParseFixedDigits(const wchar_t*& p, int count, unsigned& value) {
    unsigned v = 0;
    for (int i = 0; i < count; ++i) {
        if (*p < L'0' || *p > L'9') return false;
        v = v * 10u + static_cast<unsigned>(*p - L'0');
        ++p;
    }
    value = v;
    return true;
}

// 接受 EXIF 的 "YYYY:MM:DD HH:MM:SS"（也兼容 '-'/'/' 分隔与 'T' 分隔、可省略秒、忽略小数秒/尾随时区）。
// 拒绝全零日期与非法日历值（如 2 月 30 日、25 时）。
bool ParseDateTimeText(const wchar_t* text, std::wstring& out) {
    if (!text) return false;
    const wchar_t* p = text;
    while (*p == L' ' || *p == L'\t') ++p;
    unsigned year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (!ParseFixedDigits(p, 4, year)) return false;
    if (*p != L':' && *p != L'-' && *p != L'/') return false;
    const wchar_t separator = *p++;
    if (!ParseFixedDigits(p, 2, month)) return false;
    if (*p++ != separator) return false;
    if (!ParseFixedDigits(p, 2, day)) return false;
    if (*p != L' ' && *p != L'T' && *p != L't' && *p != L'\t') return false;
    ++p;
    while (*p == L' ' || *p == L'\t') ++p;
    if (!ParseFixedDigits(p, 2, hour)) return false;
    if (*p++ != L':') return false;
    if (!ParseFixedDigits(p, 2, minute)) return false;
    if (*p == L':') {
        ++p;
        if (!ParseFixedDigits(p, 2, second)) return false;
        if (*p == L'.' || *p == L',') {
            ++p;
            while (*p >= L'0' && *p <= L'9') ++p;
        }
    }
    if (year < 1 || year > 9999 || month < 1 || month > 12) return false;
    static constexpr unsigned kDaysInMonth[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned maxDay = kDaysInMonth[month - 1];
    const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    if (month == 2 && leap) maxDay = 29;
    if (day < 1 || day > maxDay) return false;
    if (hour > 23 || minute > 59 || second > 59) return false;
    wchar_t buffer[40] = {};
    if (::swprintf(buffer, _countof(buffer), L"%04u-%02u-%02u %02u:%02u:%02u", year, month, day, hour,
                   minute, second) < 0) {
        return false;
    }
    out = buffer;
    return true;
}

// System.Photo.DateTaken 返回 UTC FILETIME：换回本地时间后按同一格式输出。
bool FormatLocalDateTime(const FILETIME& fileTime, std::wstring& out) {
    const ULONGLONG ticks = (static_cast<ULONGLONG>(fileTime.dwHighDateTime) << 32) | fileTime.dwLowDateTime;
    if (ticks == 0) return false;
    SYSTEMTIME utc = {};
    if (!::FileTimeToSystemTime(&fileTime, &utc)) return false;
    SYSTEMTIME local = {};
    if (!::SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) {
        FILETIME localFileTime = {};
        if (!::FileTimeToLocalFileTime(&fileTime, &localFileTime) ||
            !::FileTimeToSystemTime(&localFileTime, &local)) {
            return false;
        }
    }
    if (local.wYear < 1601 || local.wYear > 9999) return false;
    wchar_t buffer[40] = {};
    if (::swprintf(buffer, _countof(buffer), L"%04u-%02u-%02u %02u:%02u:%02u",
                   static_cast<unsigned>(local.wYear), static_cast<unsigned>(local.wMonth),
                   static_cast<unsigned>(local.wDay), static_cast<unsigned>(local.wHour),
                   static_cast<unsigned>(local.wMinute), static_cast<unsigned>(local.wSecond)) < 0) {
        return false;
    }
    out = buffer;
    return true;
}

// ===========================================================================
// 色彩空间：ICC 描述 / EXIF ColorSpace
// ===========================================================================

std::uint32_t ReadBe32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

std::uint16_t ReadBe16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::wstring LowerAscii(std::wstring text) {
    for (wchar_t& c : text) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return text;
}

// 把常见 ICC 描述归并为稳定的名称；未知描述返回空（由调用方决定是否保留原文）。
std::wstring CanonicalColorSpaceName(const std::wstring& description) {
    const std::wstring lower = LowerAscii(description);
    const auto has = [&lower](const wchar_t* needle) { return lower.find(needle) != std::wstring::npos; };
    if (has(L"srgb")) return L"sRGB";
    if (has(L"adobe rgb") || has(L"adobergb") || has(L"adobe-rgb")) return L"Adobe RGB";
    if (has(L"display p3") || has(L"displayp3")) return L"Display P3";
    if (has(L"dci-p3") || has(L"dci p3") || has(L"dcip3")) return L"DCI-P3";
    if (has(L"prophoto")) return L"ProPhoto RGB";
    if (has(L"rec. 2020") || has(L"rec.2020") || has(L"rec2020") || has(L"bt.2020") || has(L"bt2020")) {
        return L"Rec. 2020";
    }
    if (has(L"apple rgb")) return L"Apple RGB";
    if (has(L"color match")) return L"ColorMatch RGB";
    return {};
}

// EXIF ColorSpace 标签（0xA001）与 IWICColorContext::GetExifColorSpace 的取值。
// 1 = sRGB；2 = Adobe RGB（EXIF 非标准扩展，实际少见）；0xFFFF = Uncalibrated。其余视为未知。
std::wstring ColorSpaceFromExifValue(std::uint32_t value) {
    if (value == 1u) return L"sRGB";
    if (value == 2u) return L"Adobe RGB";
    if (value == 0xFFFFu) return L"未校准";
    return {};
}

// 从 ICC 配置文件的 'desc' 标签（v2 的 desc / v4 的 mluc）读取描述文本；仅在头部签名与边界校验通过时。
std::wstring IccDescription(const std::uint8_t* profile, std::size_t size) {
    if (!profile || size < 132) return {};
    if (std::memcmp(profile + 36, "acsp", 4) != 0) return {};
    const std::uint32_t tagCount = ReadBe32(profile + 128);
    if (tagCount == 0 || tagCount > 1024) return {};
    for (std::uint32_t i = 0; i < tagCount; ++i) {
        const std::size_t entry = 132 + static_cast<std::size_t>(i) * 12;
        if (entry + 12 > size) break;
        if (std::memcmp(profile + entry, "desc", 4) != 0) continue;
        const std::uint32_t offset = ReadBe32(profile + entry + 4);
        const std::uint32_t length = ReadBe32(profile + entry + 8);
        if (offset > size || length > size - offset || length < 12) continue;
        const std::uint8_t* tag = profile + offset;
        const std::uint32_t type = ReadBe32(tag);
        std::wstring raw;
        if (type == 0x64657363u) { // 'desc'：ASCII 计数（含结尾 NUL）+ 文本
            const std::uint32_t count = ReadBe32(tag + 8);
            if (count == 0) continue;
            const std::size_t available = static_cast<std::size_t>(length) - 12;
            const std::size_t asciiBytes = std::min<std::size_t>(count, available);
            std::wstring text;
            text.reserve(std::min<std::size_t>(asciiBytes, 80));
            for (std::size_t k = 0; k < asciiBytes && text.size() < 80; ++k) {
                const std::uint8_t c = tag[12 + k];
                if (c == 0) break;
                text.push_back(c >= 0x20 && c < 0x7F ? static_cast<wchar_t>(c) : L' ');
            }
            raw = CleanText(text.c_str(), text.size());
        } else if (type == 0x6D6C7563u) { // 'mluc'：记录数 + (语言/国家/长度/偏移) 记录，UTF-16BE 文本
            const std::uint32_t records = ReadBe32(tag + 8);
            if (records == 0 || records > 64) continue;
            for (std::uint32_t r = 0; r < records && raw.empty(); ++r) {
                const std::size_t record = 16 + static_cast<std::size_t>(r) * 12;
                if (record + 12 > length) break;
                const std::uint32_t recordLength = ReadBe32(tag + record + 4);
                const std::uint32_t recordOffset = ReadBe32(tag + record + 8);
                if (recordOffset > length || recordLength > length - recordOffset) continue;
                std::wstring text;
                for (std::uint32_t k = 0; k + 1 < recordLength && text.size() < 80; k += 2) {
                    const wchar_t c = static_cast<wchar_t>(ReadBe16(tag + recordOffset + k));
                    if (c == 0) break;
                    text.push_back(c < 0x20 ? L' ' : c);
                }
                raw = CleanText(text.c_str(), text.size());
            }
        }
        if (!raw.empty()) return raw;
    }
    return {};
}

// 从帧的色彩上下文解析色彩空间：优先嵌入 ICC 描述（已知名称优先，其次保留原始描述），
// 其次 EXIF ColorSpace 上下文。无可用上下文时返回空，由调用方继续查询标签。
std::wstring ResolveColorSpaceFromContexts(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame) {
    if (!factory || !frame) return {};
    UINT count = 0;
    if (FAILED(frame->GetColorContexts(0, nullptr, &count)) || count == 0 || count > kMaxColorContexts) return {};
    std::vector<ComPtr<IWICColorContext>> contexts(count);
    for (UINT i = 0; i < count; ++i) {
        if (FAILED(factory->CreateColorContext(&contexts[i])) || !contexts[i]) return {};
    }
    std::vector<IWICColorContext*> raw;
    raw.reserve(count);
    for (UINT i = 0; i < count; ++i) raw.push_back(contexts[i].Get());
    UINT actual = 0;
    if (FAILED(frame->GetColorContexts(count, raw.data(), &actual))) return {};
    actual = std::min(actual, count);

    std::wstring iccCanonical;
    std::wstring iccRaw;
    std::wstring exifName;
    for (UINT i = 0; i < actual; ++i) {
        IWICColorContext* context = contexts[i].Get();
        if (!context) continue;
        WICColorContextType type = WICColorContextUninitialized;
        if (FAILED(context->GetType(&type))) continue;
        if (type == WICColorContextProfile) {
            UINT byteCount = 0;
            if (FAILED(context->GetProfileBytes(0, nullptr, &byteCount)) || byteCount == 0 ||
                byteCount > kMaxIccProfileBytes) {
                continue;
            }
            std::vector<std::uint8_t> bytes(byteCount);
            UINT actualBytes = byteCount;
            if (FAILED(context->GetProfileBytes(byteCount, bytes.data(), &actualBytes)) || actualBytes == 0) continue;
            bytes.resize(std::min<std::size_t>(actualBytes, byteCount));
            const std::wstring description = IccDescription(bytes.data(), bytes.size());
            if (description.empty()) continue;
            std::wstring canonical = CanonicalColorSpaceName(description);
            if (!canonical.empty()) {
                if (iccCanonical.empty()) iccCanonical = std::move(canonical);
            } else if (iccRaw.empty()) {
                iccRaw = description;
            }
        } else if (type == WICColorContextExifColorSpace) {
            UINT value = 0;
            if (SUCCEEDED(context->GetExifColorSpace(&value)) && exifName.empty()) {
                exifName = ColorSpaceFromExifValue(static_cast<std::uint32_t>(value));
            }
        }
    }
    if (!iccCanonical.empty()) return iccCanonical;
    if (!iccRaw.empty()) return iccRaw;
    return exifName;
}

// ===========================================================================
// 位深：由 WIC 帧的实际像素格式推导每通道位深
// ===========================================================================

// 返回每通道位深；-1 表示未知格式（调用方可用 bpp/通道数 推导）；
// 0 表示已知但不存在统一的每通道位深（索引色调色板、打包/特殊 HDR 格式）。
int KnownBitsPerChannel(REFGUID pf) {
    const GUID& g = pf;
    if (g == GUID_WICPixelFormat1bppIndexed || g == GUID_WICPixelFormat2bppIndexed ||
        g == GUID_WICPixelFormat4bppIndexed || g == GUID_WICPixelFormat8bppIndexed) {
        return 0;
    }
    if (g == GUID_WICPixelFormatBlackWhite) return 1;
    if (g == GUID_WICPixelFormat2bppGray) return 2;
    if (g == GUID_WICPixelFormat4bppGray) return 4;
    if (g == GUID_WICPixelFormat8bppGray || g == GUID_WICPixelFormat8bppAlpha) return 8;
    if (g == GUID_WICPixelFormat16bppGray || g == GUID_WICPixelFormat16bppGrayFixedPoint ||
        g == GUID_WICPixelFormat16bppGrayHalf) {
        return 16;
    }
    if (g == GUID_WICPixelFormat16bppBGR555 || g == GUID_WICPixelFormat16bppBGR565) return 0;
    if (g == GUID_WICPixelFormat24bppBGR || g == GUID_WICPixelFormat24bppRGB) return 8;
    if (g == GUID_WICPixelFormat32bppBGR || g == GUID_WICPixelFormat32bppBGRA ||
        g == GUID_WICPixelFormat32bppPBGRA || g == GUID_WICPixelFormat32bppRGB ||
        g == GUID_WICPixelFormat32bppRGBA || g == GUID_WICPixelFormat32bppPRGBA ||
        g == GUID_WICPixelFormat32bppCMYK) {
        return 8;
    }
    if (g == GUID_WICPixelFormat32bppGrayFloat || g == GUID_WICPixelFormat32bppGrayFixedPoint) return 32;
    if (g == GUID_WICPixelFormat32bppRGBE || g == GUID_WICPixelFormat32bppRGBA1010102 ||
        g == GUID_WICPixelFormat32bppRGBA1010102XR) {
        return 0;
    }
    if (g == GUID_WICPixelFormat48bppRGB || g == GUID_WICPixelFormat48bppBGR ||
        g == GUID_WICPixelFormat48bppRGBFixedPoint || g == GUID_WICPixelFormat48bppRGBHalf) {
        return 16;
    }
    if (g == GUID_WICPixelFormat64bppRGBA || g == GUID_WICPixelFormat64bppPRGBA ||
        g == GUID_WICPixelFormat64bppPBGRA || g == GUID_WICPixelFormat64bppRGB ||
        g == GUID_WICPixelFormat64bppRGBAFixedPoint || g == GUID_WICPixelFormat64bppRGBAHalf ||
        g == GUID_WICPixelFormat64bppRGBFixedPoint || g == GUID_WICPixelFormat64bppRGBHalf ||
        g == GUID_WICPixelFormat64bppCMYK) {
        return 16;
    }
    if (g == GUID_WICPixelFormat96bppRGBFloat || g == GUID_WICPixelFormat96bppRGBFixedPoint) return 32;
    if (g == GUID_WICPixelFormat128bppRGBAFloat || g == GUID_WICPixelFormat128bppPRGBAFloat ||
        g == GUID_WICPixelFormat128bppRGBFloat || g == GUID_WICPixelFormat128bppRGBAFixedPoint ||
        g == GUID_WICPixelFormat128bppRGBFixedPoint) {
        return 32;
    }
    return -1;
}

std::uint32_t BitsPerChannel(IWICImagingFactory* factory, REFGUID pf) {
    const int known = KnownBitsPerChannel(pf);
    if (known >= 0) return static_cast<std::uint32_t>(known);
    // 未知格式：只有每像素位数能被通道数整除、且结果在合理范围内才推导；否则留空。
    if (!factory) return 0;
    ComPtr<IWICComponentInfo> component;
    if (FAILED(factory->CreateComponentInfo(pf, &component)) || !component) return 0;
    ComPtr<IWICPixelFormatInfo> formatInfo;
    if (FAILED(component.As(&formatInfo)) || !formatInfo) return 0;
    UINT bitsPerPixel = 0;
    UINT channelCount = 0;
    if (FAILED(formatInfo->GetBitsPerPixel(&bitsPerPixel)) ||
        FAILED(formatInfo->GetChannelCount(&channelCount))) {
        return 0;
    }
    if (bitsPerPixel == 0 || channelCount == 0 || bitsPerPixel % channelCount != 0) return 0;
    const UINT bits = bitsPerPixel / channelCount;
    return bits >= 1 && bits <= 64 ? bits : 0;
}

// ===========================================================================
// 元数据查询：按容器选择 IFD 前缀，EXIF 标签 + System.* 属性回退
// ===========================================================================

std::vector<std::wstring> IfdPrefixesForContainer(REFGUID container) {
    const GUID& c = container;
    if (c == GUID_ContainerFormatJpeg) return {L"/app1/ifd", L"/ifd"};
    if (c == GUID_ContainerFormatTiff) return {L"/ifd"};
    if (c == GUID_ContainerFormatPng) return {L"/eXIf/ifd", L"/eXIf", L"/ifd"};
    if (c == GUID_ContainerFormatWebp) return {L"/ifd", L"/EXIF/ifd", L"/exif/ifd"};
    if (c == GUID_ContainerFormatHeif) return {L"/exif/ifd", L"/meta/exif/ifd", L"/ifd"};
    return {L"/ifd", L"/app1/ifd", L"/eXIf/ifd", L"/EXIF/ifd", L"/exif/ifd", L"/meta/exif/ifd"};
}

class MetadataQuery {
public:
    MetadataQuery(IWICMetadataQueryReader* reader, std::vector<std::wstring> ifdPrefixes)
        : reader_(reader), prefixes_(std::move(ifdPrefixes)) {}

    // 标签按给定优先级（外层）依次尝试，每个标签遍历所有 IFD 前缀（内层）。
    template <typename Accept>
    bool TryTags(bool inExifIfd, std::initializer_list<unsigned> tags, Accept&& accept) const {
        if (!reader_) return false;
        for (const unsigned tag : tags) {
            for (const std::wstring& prefix : prefixes_) {
                std::wstring path = prefix;
                path += inExifIfd ? L"/exif/{ushort=" : L"/{ushort=";
                path += std::to_wstring(tag);
                path += L"}";
                PropVariant value;
                if (FAILED(reader_->GetMetadataByName(path.c_str(), &value.get()))) continue;
                if (accept(value.get())) return true;
            }
        }
        return false;
    }

    template <typename Accept>
    bool TryNames(std::initializer_list<const wchar_t*> names, Accept&& accept) const {
        if (!reader_) return false;
        for (const wchar_t* name : names) {
            PropVariant value;
            if (FAILED(reader_->GetMetadataByName(name, &value.get()))) continue;
            if (accept(value.get())) return true;
        }
        return false;
    }

private:
    IWICMetadataQueryReader* reader_ = nullptr;
    std::vector<std::wstring> prefixes_;
};

// 先按 EXIF 标签（含容器前缀）查询，再按 System.* 属性查询；只接受能通过 convert 校验的值。
template <typename Convert>
void TryField(const MetadataQuery& query, bool inExifIfd, std::initializer_list<unsigned> tags,
              std::initializer_list<const wchar_t*> systemNames, Convert&& convert, std::wstring& out) {
    if (!out.empty()) return;
    const auto accept = [&out, &convert](const PROPVARIANT& pv) {
        std::wstring value = convert(pv);
        if (value.empty()) return false;
        out = std::move(value);
        return true;
    };
    if (query.TryTags(inExifIfd, tags, accept)) return;
    query.TryNames(systemNames, accept);
}

std::wstring ConvertText(const PROPVARIANT& pv) { return PropToString(pv); }

std::wstring ConvertDate(const PROPVARIANT& pv) {
    if (pv.vt == VT_FILETIME) {
        std::wstring text;
        return FormatLocalDateTime(pv.filetime, text) ? text : std::wstring{};
    }
    const std::wstring text = PropToString(pv);
    if (text.empty()) return {};
    std::wstring out;
    return ParseDateTimeText(text.c_str(), out) ? out : std::wstring{};
}

std::wstring ConvertFNumber(const PROPVARIANT& pv) {
    double value = 0.0;
    return PropToDouble(pv, value) ? FormatFNumber(value) : std::wstring{};
}

std::wstring ConvertExposureTime(const PROPVARIANT& pv) {
    double value = 0.0;
    return PropToDouble(pv, value) ? FormatExposureTime(value) : std::wstring{};
}

std::wstring ConvertIso(const PROPVARIANT& pv) {
    std::uint32_t value = 0;
    return PropToUInt(pv, value) ? FormatIso(value) : std::wstring{};
}

std::wstring ConvertFocalLength(const PROPVARIANT& pv) {
    double value = 0.0;
    return PropToDouble(pv, value) ? FormatMillimetres(value) : std::wstring{};
}

std::wstring ConvertFocalLength35mm(const PROPVARIANT& pv) {
    std::uint32_t value = 0;
    return PropToUInt(pv, value) ? FormatMillimetres(static_cast<double>(value)) : std::wstring{};
}

std::wstring ConvertExifColorSpace(const PROPVARIANT& pv) {
    std::uint32_t value = 0;
    return PropToUInt(pv, value) ? ColorSpaceFromExifValue(value) : std::wstring{};
}

} // namespace

PhotoMetadataInfo readPhotoMetadata(const std::wstring& path) {
    try {
        if (path.empty()) return {};

        // 调用线程可能未初始化 COM（后台线程），也可能已是 STA（WinUI UI 线程）。
        // S_OK / S_FALSE 都表示本次调用持有引用计数，需要配对 CoUninitialize；
        // RPC_E_CHANGED_MODE 表示线程已在其它套间，沿用现有套间继续。
        const HRESULT comResult = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool releaseCom = SUCCEEDED(comResult);
        struct ComUninitialize {
            bool active;
            ~ComUninitialize() {
                if (active) ::CoUninitialize();
            }
        } comUninitialize{releaseCom};
        if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) return {};

        ComPtr<IWICImagingFactory> factory;
        if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&factory))) ||
            !factory) {
            return {};
        }

        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                      WICDecodeMetadataCacheOnDemand, &decoder)) ||
            !decoder) {
            return {};
        }

        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, &frame)) || !frame) return {};

        PhotoMetadataInfo info;
        info.valid = true;

        // 位深：按帧的实际像素格式推导（不取像素、不做颜色转换）。
        WICPixelFormatGUID pixelFormat = GUID_WICPixelFormatUndefined;
        if (SUCCEEDED(frame->GetPixelFormat(&pixelFormat))) {
            const std::uint32_t bits = BitsPerChannel(factory.Get(), pixelFormat);
            if (bits > 0) {
                info.bitsPerChannel = bits;
                info.bitDepth = std::to_wstring(bits) + L" 位/通道";
            }
        }

        // 色彩空间：先看嵌入 ICC / EXIF 色彩上下文（不依赖元数据查询读取器）。
        info.colorSpace = ResolveColorSpaceFromContexts(factory.Get(), frame.Get());

        GUID container = GUID_NULL;
        if (FAILED(decoder->GetContainerFormat(&container))) container = GUID_NULL;

        ComPtr<IWICMetadataQueryReader> reader;
        if (SUCCEEDED(frame->GetMetadataQueryReader(&reader)) && reader) {
            const MetadataQuery query(reader.Get(), IfdPrefixesForContainer(container));

            // 拍摄时间：DateTimeOriginal > DateTimeDigitized > IFD0 DateTime > System.Photo.DateTaken（XMP 等）。
            TryField(query, true, {36867u, 36868u}, {}, ConvertDate, info.dateTaken);
            if (info.dateTaken.empty()) {
                TryField(query, false, {306u}, {L"System.Photo.DateTaken"}, ConvertDate, info.dateTaken);
            }

            // 相机 / 镜头（EXIF 原始字符串；XMP 通过 System.Photo.* 属性回退）。
            TryField(query, false, {271u}, {L"System.Photo.CameraManufacturer"}, ConvertText, info.cameraMake);
            TryField(query, false, {272u}, {L"System.Photo.CameraModel"}, ConvertText, info.cameraModel);
            TryField(query, true, {42036u}, {L"System.Photo.LensModel"}, ConvertText, info.lensModel);

            // 曝光参数：FNumber(33437) / ExposureTime(33434) / ISO(34855, 34867) / FocalLength(37386) / 35mm 等效(41989)。
            TryField(query, true, {33437u}, {L"System.Photo.FNumber"}, ConvertFNumber, info.fNumber);
            TryField(query, true, {33434u}, {L"System.Photo.ExposureTime"}, ConvertExposureTime, info.exposureTime);
            TryField(query, true, {34855u, 34867u}, {L"System.Photo.ISOSpeed"}, ConvertIso, info.iso);
            TryField(query, true, {37386u}, {L"System.Photo.FocalLength"}, ConvertFocalLength, info.focalLength);
            TryField(query, true, {41989u}, {L"System.Photo.FocalLengthIn35mmFilm"}, ConvertFocalLength35mm,
                     info.focalLength35mm);

            // 色彩空间回退：若帧没有色彩上下文，再查 EXIF ColorSpace(40961) 与 System.Image.ColorSpace。
            if (info.colorSpace.empty()) {
                TryField(query, true, {40961u}, {L"System.Image.ColorSpace"}, ConvertExifColorSpace, info.colorSpace);
            }
        }

        // available 只统计来自 EXIF/XMP/ICC 的表现字段；仅像素格式推导的 bitDepth 不算。
        info.available = !info.dateTaken.empty() || !info.cameraMake.empty() || !info.cameraModel.empty() ||
                         !info.lensModel.empty() || !info.fNumber.empty() || !info.exposureTime.empty() ||
                         !info.iso.empty() || !info.focalLength.empty() || !info.focalLength35mm.empty() ||
                         !info.colorSpace.empty();
        return info;
    } catch (...) {
        // 任何异常（含内存不足）都不向调用方抛出，按失败返回空结构。
        return {};
    }
}

} // namespace shijing::imaging