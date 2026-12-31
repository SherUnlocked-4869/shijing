// 拾景 WIC 解码器测试（独立控制台程序；直接编译生产 WicDecoder.cpp，不复制实现）。
// 用法: WicDecodeTest.exe <fixtures-dir>
// 所有检查都是运行期判断（不使用 assert）；失败时继续执行并在最后汇总，返回非零。
#include "WicDecoder.h"

#include <Windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace shijing;
using namespace shijing::imaging;

namespace {

struct Harness {
    int pass = 0;
    int fail = 0;
    std::vector<std::string> failures;
    void Check(bool cond, const std::string& name, const std::string& detail = {}) {
        if (cond) {
            ++pass;
            std::cout << "PASS  " << name << "\n";
        } else {
            ++fail;
            failures.push_back(name);
            std::cout << "FAIL  " << name;
            if (!detail.empty()) std::cout << "  -- " << detail;
            std::cout << "\n";
        }
    }
};

std::wstring Fix(const std::wstring& dir, const wchar_t* name) {
    return dir + L"\\" + name;
}

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string CodeName(ViewerError::Code c) {
    switch (c) {
        case ViewerError::Code::None: return "None";
        case ViewerError::Code::NotFound: return "NotFound";
        case ViewerError::Code::AccessDenied: return "AccessDenied";
        case ViewerError::Code::Offline: return "Offline";
        case ViewerError::Code::UnsupportedFormat: return "UnsupportedFormat";
        case ViewerError::Code::DecodeFailed: return "DecodeFailed";
        case ViewerError::Code::TooLarge: return "TooLarge";
        case ViewerError::Code::OutOfMemory: return "OutOfMemory";
        case ViewerError::Code::Database: return "Database";
        case ViewerError::Code::EmptyFolder: return "EmptyFolder";
        case ViewerError::Code::Unknown: return "Unknown";
    }
    return "?";
}

std::string FormatName(ImageFormat f) {
    switch (f) {
        case ImageFormat::Unknown: return "Unknown";
        case ImageFormat::Jpeg: return "Jpeg";
        case ImageFormat::Png: return "Png";
        case ImageFormat::Bmp: return "Bmp";
        case ImageFormat::Gif: return "Gif";
        case ImageFormat::Tiff: return "Tiff";
        case ImageFormat::Ico: return "Ico";
        case ImageFormat::WebP: return "WebP";
        case ImageFormat::Avif: return "Avif";
        case ImageFormat::Heif: return "Heif";
        case ImageFormat::Other: return "Other";
    }
    return "?";
}

struct Bgra {
    int b = 0;
    int g = 0;
    int r = 0;
    int a = 0;
};

Bgra At(const DecodedFrame& f, std::uint32_t x, std::uint32_t y) {
    const std::uint8_t* p = f.pixels.data() + static_cast<std::size_t>(y) * f.stride +
                            static_cast<std::size_t>(x) * 4;
    return {p[0], p[1], p[2], p[3]};
}

int MaxDiff(const Bgra& a, const Bgra& b) {
    return std::max(std::max(std::abs(a.b - b.b), std::abs(a.g - b.g)),
                    std::max(std::abs(a.r - b.r), std::abs(a.a - b.a)));
}

double MeanAbsDiff(const DecodedFrame& a, const DecodedFrame& b) {
    if (a.stride != b.stride || a.pixels.size() != b.pixels.size() || a.pixels.empty()) return 1e9;
    const std::size_t n = a.pixels.size() / 4;
    long long sum = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* p = a.pixels.data() + i * 4;
        const std::uint8_t* q = b.pixels.data() + i * 4;
        sum += std::abs(static_cast<int>(p[0]) - static_cast<int>(q[0]));
        sum += std::abs(static_cast<int>(p[1]) - static_cast<int>(q[1]));
        sum += std::abs(static_cast<int>(p[2]) - static_cast<int>(q[2]));
    }
    return static_cast<double>(sum) / (static_cast<double>(n) * 3.0);
}

std::string Px(const Bgra& p) {
    return "[" + std::to_string(p.b) + "," + std::to_string(p.g) + "," + std::to_string(p.r) + "," +
           std::to_string(p.a) + "]";
}

std::string FrameSummary(const DecodeOutcome& o) {
    std::string s = "ok=" + std::to_string(o.ok) + " code=" + CodeName(o.error.code) +
                    " w=" + std::to_string(o.frame.meta.width) +
                    " h=" + std::to_string(o.frame.meta.height) +
                    " sw=" + std::to_string(o.frame.meta.sourceWidth) +
                    " sh=" + std::to_string(o.frame.meta.sourceHeight) +
                    " orient=" + std::to_string(o.frame.meta.orientation) +
                    " stride=" + std::to_string(o.frame.stride) +
                    " pixels=" + std::to_string(o.frame.pixels.size());
    if (!o.error.message.empty()) s += " msg=\"" + Narrow(o.error.message) + "\"";
    return s;
}

bool NoPixels(const DecodeOutcome& o) {
    return o.frame.pixels.empty() && o.frame.stride == 0 && o.frame.meta.width == 0 &&
           o.frame.meta.height == 0;
}

bool BufferMatchesMeta(const DecodeOutcome& o) {
    const auto& m = o.frame.meta;
    return m.width > 0 && m.height > 0 && o.frame.stride == m.width * 4 &&
           o.frame.pixels.size() == static_cast<std::size_t>(m.width) * m.height * 4;
}

bool PremultipliedInvariant(const DecodedFrame& f) {
    const std::size_t n = f.pixels.size() / 4;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* p = f.pixels.data() + i * 4;
        if (p[0] > p[3] || p[1] > p[3] || p[2] > p[3]) return false;
    }
    return true;
}

DecodeOptions Optimal(const std::wstring& path) {
    DecodeOptions o;
    o.path = path;
    o.quality = DecodeQuality::Fit;
    return o;
}

DecodeOptions Opt(const std::wstring& path, DecodeQuality q, std::uint32_t tw = 0, std::uint32_t th = 0,
                  std::uint64_t budget = 64'000'000, bool allowLimited = true) {
    DecodeOptions o;
    o.path = path;
    o.quality = q;
    o.targetWidth = tw;
    o.targetHeight = th;
    o.maxOutputPixels = budget;
    o.allowLimitedPreview = allowLimited;
    return o;
}

constexpr std::uint32_t kOrientW = 640;
constexpr std::uint32_t kOrientH = 480;

// 基准图采样点：四角块中心、四边中点块中心、中心品红块内 3 点（避开黑色对角线）。
struct SamplePoint {
    std::uint32_t x;
    std::uint32_t y;
    const char* label;
};
const SamplePoint kOrientSamples[] = {
    {60, 60, "TL-red"},      {580, 60, "TR-green"},   {60, 420, "BL-blue"},
    {580, 420, "BR-yellow"}, {320, 46, "top-cyan"},   {320, 433, "bottom-orange"},
    {46, 240, "left-white"}, {593, 240, "right-purple"}, {300, 260, "center-magenta-a"},
    {340, 225, "center-magenta-b"}, {280, 280, "center-magenta-c"},
};

// ---------------------------------------------------------------------------

void TestProbe(Harness& h, const std::wstring& dir) {
    std::cout << "\n== probeFormat (content sniffing, no full decode) ==\n";
    struct Case {
        const wchar_t* file;
        ImageFormat fmt;
    };
    const Case cases[] = {
        {L"orient_1.jpg", ImageFormat::Jpeg},   {L"orient_8.jpg", ImageFormat::Jpeg},
        {L"alpha.png", ImageFormat::Png},       {L"stripes_1px.png", ImageFormat::Png},
        {L"fake_ext_png.jpg", ImageFormat::Png}, {L"IMG_1.jpg", ImageFormat::Jpeg},
        {L"IMG_2.png", ImageFormat::Png},       {L"IMG_10.jpg", ImageFormat::Jpeg},
        {L"IMG_11.jpg", ImageFormat::Jpeg},     {L"truncated.png", ImageFormat::Png},
        {L"orient_png_6.png", ImageFormat::Png}, {L"sample.bmp", ImageFormat::Bmp},
        {L"sample.gif", ImageFormat::Gif},      {L"sample.tiff", ImageFormat::Tiff},
        {L"sample.ico", ImageFormat::Ico},      {L"sample.webp", ImageFormat::WebP},
        {L"sample.avif", ImageFormat::Avif},    {L"sniff_heic.bin", ImageFormat::Heif},
        {L"not_image.jpg", ImageFormat::Other},
    };
    for (const auto& c : cases) {
        ViewerError e;
        e.code = ViewerError::Code::DecodeFailed; // 确保被清零
        const ImageFormat f = probeFormat(Fix(dir, c.file), &e);
        h.Check(f == c.fmt && e.code == ViewerError::Code::None,
                std::string("probe/") + Narrow(c.file) + " -> " + FormatName(c.fmt),
                "got " + FormatName(f) + " code=" + CodeName(e.code));
    }
    {
        ViewerError e;
        const ImageFormat f = probeFormat(Fix(dir, L"definitely_missing_file.jpg"), &e);
        h.Check(f == ImageFormat::Unknown && e.code == ViewerError::Code::NotFound,
                "probe/missing-path -> Unknown + NotFound", "got " + FormatName(f) + " code=" + CodeName(e.code));
    }
    {
        ViewerError e;
        const ImageFormat f = probeFormat(dir, &e); // 传入目录
        h.Check(f == ImageFormat::Unknown && e.code == ViewerError::Code::AccessDenied,
                "probe/directory -> Unknown + AccessDenied", "got " + FormatName(f) + " code=" + CodeName(e.code));
    }
}

void TestMetadata(Harness& h, const std::wstring& dir) {
    std::cout << "\n== readMetadata ==\n";
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"orient_6.jpg"), m, &e);
        h.Check(ok && m.orientation == 6, "meta/orient_6/orientation==6",
                ok ? "orientation=" + std::to_string(m.orientation) : CodeName(e.code));
        h.Check(ok && m.width == 640 && m.height == 480 && m.sourceWidth == 640 && m.sourceHeight == 480,
                "meta/orient_6/width-height-swapped-to-640x480",
                "w=" + std::to_string(m.width) + " h=" + std::to_string(m.height));
        h.Check(ok && m.format == ImageFormat::Jpeg && !m.hasAlpha && !m.limitedPreview && e.code == ViewerError::Code::None,
                "meta/orient_6/format-jpeg-noalpha-not-limited",
                "format=" + FormatName(m.format) + " alpha=" + std::to_string(m.hasAlpha));
    }
    for (int k = 1; k <= 8; ++k) {
        const std::wstring name = L"orient_png_" + std::to_wstring(k) + L".png";
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, name.c_str()), m, &e);
        h.Check(ok && m.orientation == k && m.width == 640 && m.height == 480 && m.sourceWidth == 640 &&
                    m.sourceHeight == 480 && m.format == ImageFormat::Png && !m.limitedPreview,
                "meta/orient_png_" + std::to_string(k) + "/eXIf-orientation-dims-png",
                ok ? "orientation=" + std::to_string(m.orientation) + " " + std::to_string(m.width) + "x" +
                         std::to_string(m.height)
                   : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"orient_1.jpg"), m, &e);
        h.Check(ok && m.orientation == 1 && m.width == 640 && m.height == 480 && m.format == ImageFormat::Jpeg &&
                    m.sourceWidth == 640 && m.sourceHeight == 480,
                "meta/orient_1/normal-640x480", ok ? "" : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"alpha.png"), m, &e);
        h.Check(ok && m.hasAlpha && m.width == 240 && m.height == 160 && m.sourceWidth == 240 &&
                    m.sourceHeight == 160 && m.format == ImageFormat::Png && m.orientation == 1 &&
                    !m.limitedPreview,
                "meta/alpha.png/240x160-hasAlpha-true", ok ? "hasAlpha=" + std::to_string(m.hasAlpha) : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"stripes_1px.png"), m, &e);
        h.Check(ok && !m.hasAlpha && m.width == 64 && m.height == 32 && m.format == ImageFormat::Png,
                "meta/stripes_1px.png/no-alpha-64x32", ok ? "hasAlpha=" + std::to_string(m.hasAlpha) : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"palette_trns.png"), m, &e);
        h.Check(ok && m.hasAlpha && m.format == ImageFormat::Png && m.width == 32 && m.height == 24,
                "meta/palette_trns.png/tRNS-hasAlpha-true", ok ? "hasAlpha=" + std::to_string(m.hasAlpha) : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"IMG_2.png"), m, &e);
        h.Check(ok && m.hasAlpha && m.width == 800 && m.height == 600 && m.orientation == 1,
                "meta/IMG_2.png/800x600-hasAlpha", ok ? "hasAlpha=" + std::to_string(m.hasAlpha) : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"fake_ext_png.jpg"), m, &e);
        h.Check(ok && m.format == ImageFormat::Png && m.width == 96 && m.height == 64 && !m.hasAlpha,
                "meta/fake_ext_png.jpg/content-says-PNG-96x64", ok ? FormatName(m.format) : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"missing_metadata_file.jpg"), m, &e);
        h.Check(!ok && e.code == ViewerError::Code::NotFound, "meta/missing-path -> false + NotFound", CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"not_image.jpg"), m, &e);
        h.Check(!ok && (e.code == ViewerError::Code::UnsupportedFormat || e.code == ViewerError::Code::DecodeFailed),
                "meta/not_image.jpg -> false + Unsupported/DecodeFailed", CodeName(e.code));
    }
}

void TestOrientationJpeg(Harness& h, const std::wstring& dir) {
    std::cout << "\n== EXIF orientation: JPEG samples (sampled + full-frame mean diff) ==\n";
    const DecodeOutcome ref = decodeFile(Opt(Fix(dir, L"orient_1.jpg"), DecodeQuality::Detail));
    h.Check(ref.ok, "orientation/jpeg/1/decode-ok", FrameSummary(ref));
    h.Check(ref.ok && ref.frame.meta.orientation == 1 && ref.frame.meta.width == kOrientW &&
                ref.frame.meta.height == kOrientH && ref.frame.meta.sourceWidth == kOrientW &&
                ref.frame.meta.sourceHeight == kOrientH && ref.frame.quality == DecodeQuality::Detail,
            "orientation/jpeg/1/meta-orientation-1-dims-quality", FrameSummary(ref));
    h.Check(ref.ok && ref.frame.meta.format == ImageFormat::Jpeg && !ref.frame.meta.hasAlpha &&
                !ref.frame.meta.limitedPreview && !ref.frame.limitedPreview &&
                ref.error.code == ViewerError::Code::None,
            "orientation/jpeg/1/meta-format-noalpha-flags", FrameSummary(ref));
    h.Check(ref.ok && BufferMatchesMeta(ref), "orientation/jpeg/1/stride-and-buffer-size", FrameSummary(ref));
    h.Check(ref.ok && ref.frame.decodeMs > 0.0 && ref.headerMs > 0.0 &&
                ref.frame.decodeMs + 1e-9 >= ref.headerMs,
            "orientation/jpeg/1/timing-decodeMs>=headerMs>0", FrameSummary(ref));
    if (!ref.ok) return;

    for (int k = 1; k <= 8; ++k) {
        const std::wstring name = L"orient_" + std::to_wstring(k) + L".jpg";
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, name.c_str()), DecodeQuality::Detail));
        const std::string pfx = "orientation/jpeg/" + std::to_string(k) + "/";
        h.Check(o.ok && o.frame.meta.orientation == k && o.frame.meta.width == kOrientW &&
                    o.frame.meta.height == kOrientH && o.frame.meta.sourceWidth == kOrientW &&
                    o.frame.meta.sourceHeight == kOrientH && o.frame.quality == DecodeQuality::Detail &&
                    o.frame.meta.format == ImageFormat::Jpeg,
                pfx + "meta-orientation-dims-quality", FrameSummary(o));
        h.Check(o.ok && BufferMatchesMeta(o), pfx + "stride-and-buffer-size", FrameSummary(o));
        if (!o.ok) continue;
        int worst = 0;
        std::string worstLabel;
        for (const auto& pt : kOrientSamples) {
            const int d = MaxDiff(At(o.frame, pt.x, pt.y), At(ref.frame, pt.x, pt.y));
            if (d > worst) {
                worst = d;
                worstLabel = pt.label;
            }
        }
        h.Check(worst <= 40, pfx + "11-sample-points-match-base (tol<=40)",
                "worst=" + std::to_string(worst) + " at " + worstLabel);
        const double mean = MeanAbsDiff(o.frame, ref.frame);
        h.Check(mean <= 6.0, pfx + "full-frame-mean-abs-diff<=6.0", "mean=" + std::to_string(mean));
    }
}

void TestOrientationPng(Harness& h, const std::wstring& dir) {
    std::cout << "\n== EXIF orientation: lossless PNG eXIf samples (full pixel equality) ==\n";
    const DecodeOutcome ref = decodeFile(Opt(Fix(dir, L"orient_png_1.png"), DecodeQuality::Detail));
    h.Check(ref.ok, "orientation/png/1/decode-ok", FrameSummary(ref));
    h.Check(ref.ok && ref.frame.meta.orientation == 1 && ref.frame.meta.width == kOrientW &&
                ref.frame.meta.height == kOrientH && ref.frame.meta.format == ImageFormat::Png &&
                ref.frame.quality == DecodeQuality::Detail,
            "orientation/png/1/meta-orientation-1-dims-png", FrameSummary(ref));
    if (!ref.ok) return;
    for (int k = 1; k <= 8; ++k) {
        const std::wstring name = L"orient_png_" + std::to_wstring(k) + L".png";
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, name.c_str()), DecodeQuality::Detail));
        const std::string pfx = "orientation/png/" + std::to_string(k) + "/";
        h.Check(o.ok && o.frame.meta.orientation == k && o.frame.meta.width == kOrientW &&
                    o.frame.meta.height == kOrientH && o.frame.meta.sourceWidth == kOrientW &&
                    o.frame.meta.sourceHeight == kOrientH && o.frame.meta.format == ImageFormat::Png &&
                    o.frame.quality == DecodeQuality::Detail,
                pfx + "meta-orientation-dims-png", FrameSummary(o));
        h.Check(o.ok && BufferMatchesMeta(o) &&
                    o.frame.pixels.size() == ref.frame.pixels.size() &&
                    std::memcmp(o.frame.pixels.data(), ref.frame.pixels.data(), ref.frame.pixels.size()) == 0,
                pfx + "all-pixels-identical-to-orientation-1 (pixel-exact)", FrameSummary(o));
    }
}

void TestOrientationFit(Harness& h, const std::wstring& dir) {
    std::cout << "\n== EXIF orientation + Fit (scaled decode, incl. DCT-scaled fast path) ==\n";
    struct FitCase {
        std::uint32_t tw;
        std::uint32_t th;
        std::uint32_t outW;
        std::uint32_t outH;
        const char* label;
    };
    const FitCase cases[] = {
        {320, 320, 320, 240, "320x320"}, // raw 目标恰为 1/2 DCT 尺寸
        {100, 100, 100, 75, "100x100"},  // 1/4 DCT 后再缩放
    };
    for (const auto& c : cases) {
        const DecodeOutcome ref = decodeFile(Opt(Fix(dir, L"orient_1.jpg"), DecodeQuality::Fit, c.tw, c.th));
        h.Check(ref.ok && ref.frame.meta.width == c.outW && ref.frame.meta.height == c.outH &&
                    ref.frame.quality == DecodeQuality::Fit && BufferMatchesMeta(ref),
                std::string("orientation-fit/") + c.label + "/base-decode", FrameSummary(ref));
        if (!ref.ok) continue;
        for (int k = 1; k <= 8; ++k) {
            const std::wstring name = L"orient_" + std::to_wstring(k) + L".jpg";
            const DecodeOutcome o = decodeFile(Opt(Fix(dir, name.c_str()), DecodeQuality::Fit, c.tw, c.th));
            const std::string pfx = std::string("orientation-fit/") + c.label + "/" + std::to_string(k) + "/";
            h.Check(o.ok && o.frame.meta.orientation == k && o.frame.meta.width == c.outW &&
                        o.frame.meta.height == c.outH && o.frame.meta.sourceWidth == 640 &&
                        o.frame.meta.sourceHeight == 480 && o.frame.quality == DecodeQuality::Fit &&
                        !o.frame.meta.limitedPreview && BufferMatchesMeta(o),
                    pfx + "meta-orientation-dims-fit", FrameSummary(o));
            if (!o.ok) continue;
            int worst = 0;
            for (const auto& pt : kOrientSamples) {
                const std::uint32_t x =
                    std::min(c.outW - 1, static_cast<std::uint32_t>(pt.x) * c.outW / 640);
                const std::uint32_t y =
                    std::min(c.outH - 1, static_cast<std::uint32_t>(pt.y) * c.outH / 480);
                worst = std::max(worst, MaxDiff(At(o.frame, x, y), At(ref.frame, x, y)));
            }
            h.Check(worst <= 30, pfx + "11-scaled-sample-points-match-fit-base (tol<=30)",
                    "worst=" + std::to_string(worst));
            const double mean = MeanAbsDiff(o.frame, ref.frame);
            h.Check(mean <= 6.0, pfx + "full-frame-mean-abs-diff<=6.0", "mean=" + std::to_string(mean));
        }
    }
}

void TestAlpha(Harness& h, const std::wstring& dir) {
    std::cout << "\n== alpha.png: BGRA8 premultiplied alpha ==\n";
    const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"alpha.png"), DecodeQuality::Detail));
    h.Check(o.ok, "alpha/decode-ok", FrameSummary(o));
    h.Check(o.ok && o.frame.meta.width == 240 && o.frame.meta.height == 160 &&
                o.frame.meta.sourceWidth == 240 && o.frame.meta.sourceHeight == 160 &&
                o.frame.meta.hasAlpha && o.frame.meta.format == ImageFormat::Png &&
                o.frame.meta.orientation == 1 && o.frame.quality == DecodeQuality::Detail &&
                !o.frame.meta.limitedPreview && !o.frame.limitedPreview,
            "alpha/meta-240x160-hasAlpha-png-detail", FrameSummary(o));
    h.Check(o.ok && o.frame.stride == 240 * 4 && BufferMatchesMeta(o), "alpha/stride-960-buffer-size",
            FrameSummary(o));
    if (!o.ok) return;

    const auto checkPx = [&](std::uint32_t x, std::uint32_t y, Bgra expected, int tol, const char* name) {
        const Bgra got = At(o.frame, x, y);
        h.Check(MaxDiff(got, expected) <= tol,
                std::string("alpha/") + name + " (" + std::to_string(x) + "," + std::to_string(y) + ")",
                "got " + Px(got) + " expected " + Px(expected) + " tol " + std::to_string(tol));
    };
    // 透明背景（文件里的 RGB 非 0，预乘后必须为 0）
    checkPx(5, 5, {0, 0, 0, 0}, 0, "transparent-bg-zeroed-rgb");
    checkPx(235, 155, {0, 0, 0, 0}, 0, "transparent-bg-zeroed-rgb-corner");
    // 半透明 A: RGBA(200,100,50,128) -> BGRA(25,50,100,128)
    checkPx(60, 50, {25, 50, 100, 128}, 1, "semi-A-premultiplied");
    checkPx(25, 25, {25, 50, 100, 128}, 1, "semi-A-premultiplied-corner");
    // 半透明 B: RGBA(240,80,160,64) -> BGRA(40,20,60,64)
    checkPx(170, 50, {40, 20, 60, 64}, 1, "semi-B-premultiplied");
    // 不透明 C: RGBA(10,120,230,255) -> BGRA(230,120,10,255)
    checkPx(60, 120, {230, 120, 10, 255}, 1, "opaque-C");
    // 半透明 D: RGBA(255,255,255,200) -> BGRA(200,200,200,200)
    checkPx(170, 120, {200, 200, 200, 200}, 1, "semi-D-premultiplied");

    h.Check(PremultipliedInvariant(o.frame), "alpha/all-pixels-RGB<=A (premultiplied invariant)");
    int transparent = 0;
    int semi = 0;
    int opaque = 0;
    int badZero = 0;
    const std::size_t n = o.frame.pixels.size() / 4;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* p = o.frame.pixels.data() + i * 4;
        if (p[3] == 0) {
            ++transparent;
            if (p[0] != 0 || p[1] != 0 || p[2] != 0) ++badZero;
        } else if (p[3] == 255) {
            ++opaque;
        } else {
            ++semi;
        }
    }
    h.Check(transparent > 0 && badZero == 0, "alpha/all-A=0-pixels-have-zero-RGB",
            "transparent=" + std::to_string(transparent) + " bad=" + std::to_string(badZero));
    h.Check(semi > 0 && opaque > 0, "alpha/has-semi-transparent-and-opaque-pixels",
            "semi=" + std::to_string(semi) + " opaque=" + std::to_string(opaque));
}

void TestStripes(Harness& h, const std::wstring& dir) {
    std::cout << "\n== stripes_1px.png: 1px column fidelity ==\n";
    const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"stripes_1px.png"), DecodeQuality::Detail));
    h.Check(o.ok && o.frame.meta.width == 64 && o.frame.meta.height == 32 &&
                o.frame.stride == 64 * 4 && !o.frame.meta.hasAlpha &&
                o.frame.meta.format == ImageFormat::Png && BufferMatchesMeta(o),
            "stripes/detail-64x32-buffer-size", FrameSummary(o));
    if (!o.ok) return;
    int mismatches = 0;
    for (std::uint32_t y = 0; y < 32; ++y) {
        for (std::uint32_t x = 0; x < 64; ++x) {
            const Bgra p = At(o.frame, x, y);
            const int expected = (x % 2 == 0) ? 0 : 255;
            if (p.b != expected || p.g != expected || p.r != expected || p.a != 255) ++mismatches;
        }
    }
    h.Check(mismatches == 0, "stripes/all-2048-pixels-alternate-black-white-exact",
            "mismatches=" + std::to_string(mismatches));
    const Bgra firstBlack = At(o.frame, 0, 0);
    const Bgra secondWhite = At(o.frame, 1, 0);
    h.Check(firstBlack.b == 0 && firstBlack.g == 0 && firstBlack.r == 0 && firstBlack.a == 255 &&
                secondWhite.b == 255 && secondWhite.g == 255 && secondWhite.r == 255 && secondWhite.a == 255,
            "stripes/column0-black-column1-white-bgra",
            "col0=" + Px(firstBlack) + " col1=" + Px(secondWhite));

    // Fit 请求比源图更大：不能放大，应输出 64x32 且与 Detail 像素一致。
    const DecodeOutcome up = decodeFile(Opt(Fix(dir, L"stripes_1px.png"), DecodeQuality::Fit, 128, 64));
    h.Check(up.ok && up.frame.meta.width == 64 && up.frame.meta.height == 32 &&
                up.frame.quality == DecodeQuality::Fit && BufferMatchesMeta(up),
            "fit/128x64-request-does-not-upscale-64x32", FrameSummary(up));
    h.Check(up.ok && up.frame.pixels == o.frame.pixels,
            "fit/128x64-request-pixels-identical-to-detail");
}

void TestFakeExtPng(Harness& h, const std::wstring& dir) {
    std::cout << "\n== fake_ext_png.jpg: PNG content with .jpg extension ==\n";
    ViewerError e;
    h.Check(probeFormat(Fix(dir, L"fake_ext_png.jpg"), &e) == ImageFormat::Png,
            "fakeext/probe-by-content-is-Png");
    const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"fake_ext_png.jpg"), DecodeQuality::Detail));
    h.Check(o.ok && o.frame.meta.width == 96 && o.frame.meta.height == 64 &&
                o.frame.meta.format == ImageFormat::Png && o.frame.quality == DecodeQuality::Detail &&
                !o.frame.meta.hasAlpha && BufferMatchesMeta(o),
            "fakeext/decode-ok-96x64-Png", FrameSummary(o));
    if (!o.ok) return;
    const auto checkPx = [&](std::uint32_t x, std::uint32_t y, Bgra expected, const char* name) {
        const Bgra got = At(o.frame, x, y);
        h.Check(MaxDiff(got, expected) == 0, std::string("fakeext/") + name,
                "got " + Px(got) + " expected " + Px(expected));
    };
    checkPx(10, 10, {40, 40, 220, 255}, "quadrant-TL-red-bgra");
    checkPx(80, 10, {70, 180, 40, 255}, "quadrant-TR-green-bgra");
    checkPx(10, 55, {210, 70, 40, 255}, "quadrant-BL-blue-bgra");
    checkPx(80, 55, {30, 210, 235, 255}, "quadrant-BR-yellow-bgra");
}

void TestBigImages(Harness& h, const std::wstring& dir) {
    std::cout << "\n== IMG_1.jpg / IMG_10.jpg (progressive) / IMG_2.png content ==\n";
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"IMG_1.jpg"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 800 && o.frame.meta.height == 600 &&
                    o.frame.meta.orientation == 1 && o.frame.meta.format == ImageFormat::Jpeg &&
                    o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                "img1/detail-800x600-jpeg", FrameSummary(o));
        if (o.ok) {
            const Bgra top = At(o.frame, 10, 30);
            const Bgra bottom = At(o.frame, 10, 580);
            h.Check(MaxDiff(top, {160, 150, 0, 255}) <= 25, "img1/top-band-teal-rgb", Px(top));
            h.Check(MaxDiff(bottom, {30, 150, 240, 255}) <= 25, "img1/bottom-band-orange-rgb", Px(bottom));
        }
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"IMG_10.jpg"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 800 && o.frame.meta.height == 600 &&
                    o.frame.meta.format == ImageFormat::Jpeg && o.frame.quality == DecodeQuality::Detail &&
                    BufferMatchesMeta(o),
                "img10/progressive-jpeg-detail-800x600", FrameSummary(o));
        if (o.ok) {
            const Bgra top = At(o.frame, 10, 30);
            const Bgra bottom = At(o.frame, 10, 585);
            h.Check(MaxDiff(top, {160, 40, 110, 255}) <= 25, "img10/progressive-top-band-purple-rgb", Px(top));
            h.Check(MaxDiff(bottom, {90, 170, 40, 255}) <= 25, "img10/progressive-bottom-band-green-rgb", Px(bottom));
        }
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"IMG_2.png"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 800 && o.frame.meta.height == 600 &&
                    o.frame.meta.hasAlpha && o.frame.meta.format == ImageFormat::Png &&
                    o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                "img2/detail-800x600-png-hasAlpha", FrameSummary(o));
        if (o.ok) {
            const Bgra corner = At(o.frame, 5, 5);
            h.Check(corner.b == 0 && corner.g == 0 && corner.r == 0 && corner.a == 0,
                    "img2/transparent-corner-zeroed", Px(corner));
            const Bgra inside = At(o.frame, 100, 100);
            h.Check(inside.b == 160 && inside.g == 90 && inside.r == 20 && inside.a == 255,
                    "img2/opaque-rounded-rectangle-color", Px(inside));
            const Bgra band = At(o.frame, 100, 470);
            // RGBA(255,220,60,110) -> BGRA(26,95,110,110) ±1
            h.Check(MaxDiff(band, {26, 95, 110, 110}) <= 1, "img2/semi-transparent-band-premultiplied", Px(band));
            int transparent = 0;
            int semi = 0;
            const std::size_t n = o.frame.pixels.size() / 4;
            for (std::size_t i = 0; i < n; ++i) {
                const std::uint8_t* p = o.frame.pixels.data() + i * 4;
                if (p[3] == 0) ++transparent;
                else if (p[3] < 255) ++semi;
            }
            h.Check(transparent > 0 && semi > 0, "img2/has-transparent-and-semi-pixels",
                    "transparent=" + std::to_string(transparent) + " semi=" + std::to_string(semi));
            h.Check(PremultipliedInvariant(o.frame), "img2/all-pixels-RGB<=A (premultiplied invariant)");
        }
        // 带 alpha 的 Fit 也要保持预乘不变量（走 先预乘→方向→缩放 管线）。
        const DecodeOutcome f = decodeFile(Opt(Fix(dir, L"IMG_2.png"), DecodeQuality::Fit, 400, 400));
        h.Check(f.ok && f.frame.meta.width == 400 && f.frame.meta.height == 300 && f.frame.meta.hasAlpha &&
                    f.frame.quality == DecodeQuality::Fit && !f.frame.meta.limitedPreview && BufferMatchesMeta(f),
                "img2/fit-400x400 -> 400x300-hasAlpha-fit", FrameSummary(f));
        if (f.ok) {
            h.Check(PremultipliedInvariant(f.frame), "img2/fit-all-pixels-RGB<=A (premultiplied after scaling)");
            const Bgra corner = At(f.frame, 2, 2);
            h.Check(corner.a == 0 && corner.b == 0 && corner.g == 0 && corner.r == 0,
                    "img2/fit-transparent-corner-remains-zero", Px(corner));
        }
    }
}

void TestFitDetail(Harness& h, const std::wstring& dir) {
    std::cout << "\n== Fit / Detail sizing and pixel budget ==\n";
    const std::wstring img1 = Fix(dir, L"IMG_1.jpg");
    const auto decode = [&](DecodeQuality q, std::uint32_t tw, std::uint32_t th, std::uint64_t budget,
                            bool allowLimited) {
        return decodeFile(Opt(img1, q, tw, th, budget, allowLimited));
    };
    const auto checkDims = [&](const DecodeOutcome& o, std::uint32_t expectedW, std::uint32_t expectedH,
                               DecodeQuality q, bool limited, const std::string& name) {
        h.Check(o.ok && o.frame.meta.width == expectedW && o.frame.meta.height == expectedH &&
                    o.frame.quality == q && o.frame.limitedPreview == limited &&
                    o.frame.meta.limitedPreview == limited && o.frame.meta.sourceWidth == 800 &&
                    o.frame.meta.sourceHeight == 600 && o.frame.meta.orientation == 1 &&
                    o.frame.meta.format == ImageFormat::Jpeg && !o.frame.meta.hasAlpha &&
                    BufferMatchesMeta(o) && o.error.code == ViewerError::Code::None,
                name, FrameSummary(o));
    };

    {
        const DecodeOutcome o = decode(DecodeQuality::Fit, 400, 400, 64'000'000, true);
        checkDims(o, 400, 300, DecodeQuality::Fit, false, "fit/400x400 -> 400x300");
        h.Check(o.ok && o.frame.stride == 1600 && o.frame.pixels.size() == static_cast<std::size_t>(1600) * 300,
                "fit/400x400 stride-1600-buffer", FrameSummary(o));
        if (o.ok) {
            const Bgra top = At(o.frame, 10, 15);
            const Bgra bottom = At(o.frame, 10, 290);
            h.Check(MaxDiff(top, {160, 150, 0, 255}) <= 30, "fit/400x400 content-top-teal (scaled decode path)",
                    Px(top));
            h.Check(MaxDiff(bottom, {30, 150, 240, 255}) <= 30, "fit/400x400 content-bottom-orange", Px(bottom));
        }
        h.Check(o.ok && o.frame.decodeMs > 0.0 && o.frame.decodeMs + 1e-9 >= o.headerMs && o.headerMs > 0.0,
                "fit/400x400 timing-decodeMs>=headerMs>0", FrameSummary(o));
    }
    checkDims(decode(DecodeQuality::Fit, 2000, 2000, 64'000'000, true), 800, 600, DecodeQuality::Fit, false,
              "fit/2000x2000 -> no-upscale-800x600");
    checkDims(decode(DecodeQuality::Fit, 0, 0, 64'000'000, true), 800, 600, DecodeQuality::Fit, false,
              "fit/0x0 -> source-800x600");
    checkDims(decode(DecodeQuality::Fit, 300, 0, 64'000'000, true), 300, 225, DecodeQuality::Fit, false,
              "fit/300x0 -> 300x225");
    checkDims(decode(DecodeQuality::Fit, 0, 225, 64'000'000, true), 300, 225, DecodeQuality::Fit, false,
              "fit/0x225 -> 300x225");
    checkDims(decode(DecodeQuality::Fit, 500, 500, 64'000'000, true), 500, 375, DecodeQuality::Fit, false,
              "fit/500x500 -> 500x375");
    checkDims(decode(DecodeQuality::Fit, 100, 100, 64'000'000, true), 100, 75, DecodeQuality::Fit, false,
              "fit/100x100 -> 100x75");

    {
        const DecodeOutcome o = decode(DecodeQuality::Fit, 400, 400, 100'000, true);
        const std::uint64_t px = static_cast<std::uint64_t>(o.frame.meta.width) * o.frame.meta.height;
        const double aspect = o.frame.meta.height ? static_cast<double>(o.frame.meta.width) / o.frame.meta.height : 0.0;
        h.Check(o.ok && px <= 100'000 && o.frame.meta.width <= 400 && o.frame.meta.height <= 300 &&
                    o.frame.quality == DecodeQuality::Fit && !o.frame.limitedPreview && BufferMatchesMeta(o) &&
                    std::abs(aspect - 800.0 / 600.0) <= 0.02,
                "fit/400x400 budget=100000 -> clamped-within-budget-aspect-kept",
                FrameSummary(o) + " px=" + std::to_string(px) + " aspect=" + std::to_string(aspect));
    }
    {
        const DecodeOutcome o = decode(DecodeQuality::Fit, 0, 0, 100'000, true);
        const std::uint64_t px = static_cast<std::uint64_t>(o.frame.meta.width) * o.frame.meta.height;
        const double aspect = o.frame.meta.height ? static_cast<double>(o.frame.meta.width) / o.frame.meta.height : 0.0;
        h.Check(o.ok && px <= 100'000 && o.frame.meta.width < 800 && o.frame.meta.height < 600 &&
                    o.frame.quality == DecodeQuality::Fit && !o.frame.limitedPreview && BufferMatchesMeta(o) &&
                    std::abs(aspect - 800.0 / 600.0) <= 0.02,
                "fit/0x0 budget=100000 -> budget-clamped-aspect-kept",
                FrameSummary(o) + " px=" + std::to_string(px) + " aspect=" + std::to_string(aspect));
    }

    checkDims(decode(DecodeQuality::Detail, 400, 300, 480'000, true), 800, 600, DecodeQuality::Detail, false,
              "detail/budget=480000 target=400x300 -> full-800x600-quality-Detail");
    checkDims(decode(DecodeQuality::Detail, 0, 0, 64'000'000, true), 800, 600, DecodeQuality::Detail, false,
              "detail/default-budget -> 800x600-quality-Detail");
    checkDims(decode(DecodeQuality::Detail, 400, 300, 150'000, true), 400, 300, DecodeQuality::Fit, true,
              "detail/budget=150000 target=400x300 allowLimited -> fallback-Fit-400x300-limited");
    {
        const DecodeOutcome o = decode(DecodeQuality::Detail, 400, 300, 100'000, true);
        const std::uint64_t px = static_cast<std::uint64_t>(o.frame.meta.width) * o.frame.meta.height;
        const double aspect = o.frame.meta.height ? static_cast<double>(o.frame.meta.width) / o.frame.meta.height : 0.0;
        h.Check(o.ok && px <= 100'000 && o.frame.meta.width <= 400 && o.frame.meta.height <= 300 &&
                    o.frame.quality == DecodeQuality::Fit && o.frame.limitedPreview &&
                    o.frame.meta.limitedPreview && BufferMatchesMeta(o) &&
                    std::abs(aspect - 800.0 / 600.0) <= 0.02,
                "detail/budget=100000 target=400x300 allowLimited -> Fit-then-budget-limitedPreview",
                FrameSummary(o) + " px=" + std::to_string(px) + " aspect=" + std::to_string(aspect));
    }
    {
        const DecodeOutcome o = decode(DecodeQuality::Detail, 0, 0, 100'000, true);
        const std::uint64_t px = static_cast<std::uint64_t>(o.frame.meta.width) * o.frame.meta.height;
        const double aspect = o.frame.meta.height ? static_cast<double>(o.frame.meta.width) / o.frame.meta.height : 0.0;
        h.Check(o.ok && px <= 100'000 && o.frame.meta.width < 800 && o.frame.meta.height < 600 &&
                    o.frame.quality == DecodeQuality::Fit && o.frame.limitedPreview &&
                    o.frame.meta.limitedPreview && BufferMatchesMeta(o) &&
                    std::abs(aspect - 800.0 / 600.0) <= 0.02,
                "detail/budget=100000 target=0x0 allowLimited -> proportional-limitedPreview",
                FrameSummary(o) + " px=" + std::to_string(px) + " aspect=" + std::to_string(aspect));
    }
    checkDims(decode(DecodeQuality::Detail, 200, 200, 100'000, true), 200, 150, DecodeQuality::Fit, true,
              "detail/budget=100000 target=200x200 allowLimited -> fallback-Fit-200x150-limited");
    {
        const DecodeOutcome o = decode(DecodeQuality::Detail, 0, 0, 100'000, false);
        h.Check(!o.ok && o.error.code == ViewerError::Code::TooLarge && NoPixels(o) && !o.error.message.empty(),
                "detail/budget=100000 allowLimited=false -> TooLarge-no-pixels",
                FrameSummary(o));
    }
}

void TestErrors(Harness& h, const std::wstring& dir) {
    std::cout << "\n== errors, truncation, cancellation ==\n";
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"IMG_11.jpg"), DecodeQuality::Fit));
        h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o) &&
                    !o.error.message.empty() && !o.error.title.empty(),
                "errors/IMG_11.jpg truncated -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"IMG_11.jpg"), DecodeQuality::Detail));
        h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o),
                "errors/IMG_11.jpg truncated-detail -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"IMG_11.jpg"), DecodeQuality::Fit, 200, 200));
        h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o),
                "errors/IMG_11.jpg truncated-fit-200x200 -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"truncated.png"), DecodeQuality::Fit));
        h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o) &&
                    !o.error.message.empty(),
                "errors/truncated.png -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"not_image.jpg"), DecodeQuality::Fit));
        h.Check(!o.ok && (o.error.code == ViewerError::Code::UnsupportedFormat ||
                          o.error.code == ViewerError::Code::DecodeFailed) &&
                    NoPixels(o) && !o.error.message.empty(),
                "errors/not_image.jpg text -> UnsupportedFormat-or-DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"no_such_file_12345.jpg"), DecodeQuality::Fit));
        h.Check(!o.ok && o.error.code == ViewerError::Code::NotFound && NoPixels(o) && !o.error.message.empty(),
                "errors/missing-file -> NotFound-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(dir, DecodeQuality::Fit)); // 目录
        h.Check(!o.ok && o.error.code == ViewerError::Code::AccessDenied && NoPixels(o),
                "errors/directory -> AccessDenied-no-pixels", FrameSummary(o));
    }
    {
        // 运行期创建一个空文件验证空文件分类。
        wchar_t tempDir[MAX_PATH + 1] = {};
        const DWORD tn = GetTempPathW(MAX_PATH, tempDir);
        const std::wstring emptyPath =
            (tn > 0 ? std::wstring(tempDir) : std::wstring(L".")) + L"shijing_wic_empty_" +
            std::to_wstring(GetCurrentProcessId()) + L".jpg";
        HANDLE file = CreateFileW(emptyPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        const bool created = file != INVALID_HANDLE_VALUE;
        if (created) CloseHandle(file);
        if (created) {
            const DecodeOutcome o = decodeFile(Opt(emptyPath, DecodeQuality::Fit));
            h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o),
                    "errors/empty-file -> DecodeFailed-no-pixels", FrameSummary(o));
            DeleteFileW(emptyPath.c_str());
        } else {
            h.Check(false, "errors/empty-file -> DecodeFailed-no-pixels", "could not create temp file");
        }
    }
    {
        std::atomic<bool> cancel{true};
        DecodeOptions o = Opt(Fix(dir, L"IMG_1.jpg"), DecodeQuality::Detail);
        o.cancel = &cancel;
        const DecodeOutcome out = decodeFile(o);
        h.Check(!out.ok && out.error.code == ViewerError::Code::Unknown && out.error.message == L"已取消" &&
                    NoPixels(out),
                "cancel/pre-cancelled -> ok=false Unknown message=已取消 no-pixels", FrameSummary(out));
    }
    {
        // 取消指针为空时正常解码（对照）。
        DecodeOptions o = Opt(Fix(dir, L"IMG_1.jpg"), DecodeQuality::Fit, 200, 200);
        o.cancel = nullptr;
        const DecodeOutcome out = decodeFile(o);
        h.Check(out.ok && out.frame.meta.width == 200 && out.frame.meta.height == 150,
                "cancel/null-pointer-still-decodes", FrameSummary(out));
    }
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 2) {
        std::cout << "usage: WicDecodeTest.exe <fixtures-dir>\n";
        if (argv) LocalFree(argv);
        return 2;
    }
    const std::wstring fixtures = argv[1];
    LocalFree(argv);
    std::cout << "fixtures: " << Narrow(fixtures) << "\n";

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        std::cout << "FATAL: CoInitializeEx failed\n";
        return 2;
    }

    Harness h;
    TestProbe(h, fixtures);
    TestMetadata(h, fixtures);
    TestOrientationJpeg(h, fixtures);
    TestOrientationPng(h, fixtures);
    TestOrientationFit(h, fixtures);
    TestAlpha(h, fixtures);
    TestStripes(h, fixtures);
    TestFakeExtPng(h, fixtures);
    TestBigImages(h, fixtures);
    TestFitDetail(h, fixtures);
    TestErrors(h, fixtures);

    CoUninitialize();

    std::cout << "\n==== SUMMARY ====\n";
    std::cout << "checks: " << (h.pass + h.fail) << ", passed: " << h.pass << ", failed: " << h.fail << "\n";
    if (h.fail != 0) {
        for (const auto& name : h.failures) std::cout << "  failed: " << name << "\n";
        return 1;
    }
    std::cout << "ALL PASS\n";
    return 0;
}
