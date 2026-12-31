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
#include <initializer_list>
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

// ---- M4 多格式/动画测试辅助 -------------------------------------------------
Bgra AtSafe(const DecodedFrame& f, std::uint32_t x, std::uint32_t y) {
    if (x >= f.meta.width || y >= f.meta.height || f.stride < f.meta.width * 4 ||
        f.pixels.size() < static_cast<std::size_t>(f.stride) * f.meta.height) {
        return {0, 0, 0, 0};
    }
    return At(f, x, y);
}

void ExpectPx(Harness& h, const DecodedFrame& f, std::uint32_t x, std::uint32_t y, Bgra expected, int tol,
              const std::string& name) {
    if (x >= f.meta.width || y >= f.meta.height || f.stride < f.meta.width * 4 ||
        f.pixels.size() < static_cast<std::size_t>(f.stride) * f.meta.height) {
        h.Check(false, name, "pixel (" + std::to_string(x) + "," + std::to_string(y) + ") outside decoded frame");
        return;
    }
    const Bgra got = At(f, x, y);
    h.Check(MaxDiff(got, expected) <= tol, name,
            "got " + Px(got) + " expected " + Px(expected) + " tol " + std::to_string(tol));
}

DecodeOptions FrameOpt(const std::wstring& path, DecodeQuality q, std::uint32_t frameIndex,
                       std::uint32_t tw = 0, std::uint32_t th = 0, std::uint64_t budget = 64'000'000,
                       bool allowLimited = true) {
    DecodeOptions o = Opt(path, q, tw, th, budget, allowLimited);
    o.frameIndex = frameIndex;
    return o;
}

std::string AnimSummary(const AnimationInfo& a) {
    std::string s = "animated=" + std::to_string(a.isAnimated) + " frames=" + std::to_string(a.frameCount) +
                    " canvas=" + std::to_string(a.canvasWidth) + "x" + std::to_string(a.canvasHeight) +
                    " loop=" + std::to_string(a.loopCount) + " defaultParticipates=" +
                    std::to_string(a.defaultImageParticipates) + " totalMs=" + std::to_string(a.totalDurationMs) +
                    " durations=";
    for (std::uint32_t d : a.frameDurationsMs) s += std::to_string(d) + ",";
    return s;
}

bool DurationsAre(const AnimationInfo& a, std::initializer_list<std::uint32_t> expected) {
    if (a.frameDurationsMs.size() != expected.size()) return false;
    std::size_t i = 0;
    for (std::uint32_t d : expected) {
        if (a.frameDurationsMs[i++] != d) return false;
    }
    return true;
}

bool SamePixels(const DecodedFrame& a, const DecodedFrame& b) {
    return a.stride == b.stride && a.meta.width == b.meta.width && a.meta.height == b.meta.height &&
           a.pixels == b.pixels;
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

// ===========================================================================
// M4：多格式静图 + 动画（GIF / 动画 WebP / APNG）
// ===========================================================================

void TestStaticFormats(Harness& h, const std::wstring& dir) {
    std::cout << "\n== M4 static formats: BMP/GIF/TIFF/ICO/WebP/AVIF/HEIC (content sniffing) ==\n";
    struct PC {
        const wchar_t* file;
        ImageFormat fmt;
    };
    const PC pcs[] = {
        {L"sample.bmp", ImageFormat::Bmp},    {L"sample.gif", ImageFormat::Gif},
        {L"sample.tiff", ImageFormat::Tiff},  {L"sample.ico", ImageFormat::Ico},
        {L"sample.webp", ImageFormat::WebP},  {L"sample.avif", ImageFormat::Avif},
        {L"sample.heic", ImageFormat::Heif},  {L"anim_gif.gif", ImageFormat::Gif},
        {L"anim_webp.webp", ImageFormat::WebP}, {L"anim_apng.png", ImageFormat::Png},
        {L"alpha.webp", ImageFormat::WebP},   {L"truncated.bmp", ImageFormat::Bmp},
        {L"orient_tiff_6.tiff", ImageFormat::Tiff}, {L"orient_webp_6.webp", ImageFormat::WebP},
    };
    for (const auto& c : pcs) {
        ViewerError e;
        e.code = ViewerError::Code::DecodeFailed;
        const ImageFormat f = probeFormat(Fix(dir, c.file), &e);
        h.Check(f == c.fmt && e.code == ViewerError::Code::None, std::string("m4-probe/") + Narrow(c.file) + " -> " + FormatName(c.fmt),
                "got " + FormatName(f));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"sample.bmp"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 24 && o.frame.meta.format == ImageFormat::Bmp &&
                    o.frame.meta.orientation == 1 && !o.frame.meta.hasAlpha && !o.frame.meta.animated &&
                    o.frame.meta.frameCount == 1 && o.frame.meta.frameIndex == 0 && o.frame.meta.frameDurationMs == 0 &&
                    o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                "m4-bmp/detail-32x24-noalpha-not-animated", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 10, 10, {60, 120, 180, 255}, 0, "m4-bmp/pixel(10,10)-solid-color-bgra");
            ExpectPx(h, o.frame, 0, 0, {60, 120, 180, 255}, 0, "m4-bmp/pixel(0,0)-top-left-not-flipped");
            ExpectPx(h, o.frame, 31, 23, {60, 120, 180, 255}, 0, "m4-bmp/pixel(31,23)-bottom-right");
        }
        const DecodeOutcome fit = decodeFile(Opt(Fix(dir, L"sample.bmp"), DecodeQuality::Fit, 16, 16));
        h.Check(fit.ok && fit.frame.meta.width == 16 && fit.frame.meta.height == 12 && fit.frame.quality == DecodeQuality::Fit &&
                    BufferMatchesMeta(fit), "m4-bmp/fit-16x16 -> 16x12", FrameSummary(fit));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"sample.gif"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 24 && o.frame.meta.format == ImageFormat::Gif &&
                    !o.frame.meta.hasAlpha && !o.frame.meta.animated && o.frame.meta.frameCount == 1 &&
                    o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                "m4-gif-static/detail-32x24-noalpha", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 1, 1, {200, 150, 60, 255}, 0, "m4-gif-static/background-bgra");
            ExpectPx(h, o.frame, 16, 12, {40, 200, 240, 255}, 0, "m4-gif-static/yellow-rect-bgra");
            ExpectPx(h, o.frame, 30, 20, {200, 150, 60, 255}, 0, "m4-gif-static/background-outside-rect");
            ExpectPx(h, o.frame, 0, 0, {200, 150, 60, 255}, 0, "m4-gif-static/corner-background");
        }
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"sample.tiff"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 24 && o.frame.meta.format == ImageFormat::Tiff &&
                    !o.frame.meta.hasAlpha && !o.frame.meta.animated && BufferMatchesMeta(o),
                "m4-tiff/detail-32x24-noalpha", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 1, 1, {200, 150, 60, 255}, 0, "m4-tiff/background-bgra");
            ExpectPx(h, o.frame, 16, 12, {40, 200, 240, 255}, 0, "m4-tiff/yellow-rect-bgra");
            ExpectPx(h, o.frame, 30, 20, {200, 150, 60, 255}, 0, "m4-tiff/background-outside-rect");
        }
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"sample.ico"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 32 && o.frame.meta.format == ImageFormat::Ico &&
                    o.frame.meta.hasAlpha && o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                "m4-ico/detail-32x32-hasAlpha", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 16, 16, {40, 230, 250, 255}, 0, "m4-ico/center-yellow-opaque");
            ExpectPx(h, o.frame, 8, 16, {200, 110, 30, 255}, 0, "m4-ico/left-blue-opaque");
            ExpectPx(h, o.frame, 1, 1, {0, 0, 0, 0}, 0, "m4-ico/corner-transparent-zeroed");
            ExpectPx(h, o.frame, 8, 8, {100, 55, 15, 128}, 1, "m4-ico/semi-ring-premultiplied");
            h.Check(PremultipliedInvariant(o.frame), "m4-ico/all-pixels-RGB<=A");
        }
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"sample.webp"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 48 && o.frame.meta.height == 32 && o.frame.meta.format == ImageFormat::WebP &&
                    !o.frame.meta.hasAlpha && !o.frame.meta.animated && BufferMatchesMeta(o),
                "m4-webp-static/detail-48x32-noalpha", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 1, 1, {160, 60, 90, 255}, 0, "m4-webp-static/bg-purple-lossless");
            ExpectPx(h, o.frame, 24, 16, {40, 120, 230, 255}, 0, "m4-webp-static/rect-orange-lossless");
            ExpectPx(h, o.frame, 41, 25, {40, 120, 230, 255}, 0, "m4-webp-static/rect-bottom-right");
        }
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"alpha.webp"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 24 && o.frame.meta.format == ImageFormat::WebP &&
                    o.frame.meta.hasAlpha && BufferMatchesMeta(o),
                "m4-webp-alpha/detail-32x24-hasAlpha", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 1, 1, {0, 0, 0, 0}, 0, "m4-webp-alpha/transparent-bg-zeroed");
            ExpectPx(h, o.frame, 8, 6, {25, 50, 100, 128}, 1, "m4-webp-alpha/semi-block-premultiplied");
            ExpectPx(h, o.frame, 16, 6, {160, 90, 20, 255}, 0, "m4-webp-alpha/opaque-block");
            h.Check(PremultipliedInvariant(o.frame), "m4-webp-alpha/all-pixels-RGB<=A");
        }
        const DecodeOutcome fit = decodeFile(Opt(Fix(dir, L"alpha.webp"), DecodeQuality::Fit, 16, 16));
        h.Check(fit.ok && fit.frame.meta.width == 16 && fit.frame.meta.height == 12 && fit.frame.meta.hasAlpha &&
                    fit.frame.quality == DecodeQuality::Fit && BufferMatchesMeta(fit) && PremultipliedInvariant(fit.frame),
                "m4-webp-alpha/fit-16x12-premultiplied-invariant", FrameSummary(fit));
    }
    {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"sample.avif"), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.width == 48 && o.frame.meta.height == 32 && o.frame.meta.format == ImageFormat::Avif &&
                    !o.frame.meta.hasAlpha && !o.frame.meta.animated && BufferMatchesMeta(o),
                "m4-avif/detail-48x32-not-animated", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 1, 1, {162, 69, 89, 255}, 45, "m4-avif/approx-bg-purple");
            ExpectPx(h, o.frame, 24, 16, {35, 126, 240, 255}, 45, "m4-avif/approx-rect-orange");
        }
    }
    {
        // HEIC：本机装有 Microsoft HEIF/HEVC 扩展时应可解码；缺失时必须是清晰的 UnsupportedFormat。
        ViewerError e;
        const ImageFormat f = probeFormat(Fix(dir, L"sample.heic"), &e);
        h.Check(f == ImageFormat::Heif && e.code == ViewerError::Code::None, "m4-heic/probeFormat-Heif", FormatName(f));
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, L"sample.heic"), DecodeQuality::Detail));
        if (o.ok) {
            h.Check(o.frame.meta.width == 64 && o.frame.meta.height == 48 && o.frame.meta.format == ImageFormat::Heif &&
                        !o.frame.meta.hasAlpha && !o.frame.meta.animated && BufferMatchesMeta(o),
                    "m4-heic/detail-64x48 (system HEIF decoder available)", FrameSummary(o));
            if (o.ok) {
                ExpectPx(h, o.frame, 10, 8, {30, 150, 220, 255}, 20, "m4-heic/top-band-cyan");
                ExpectPx(h, o.frame, 32, 32, {30, 60, 230, 255}, 20, "m4-heic/box-blue");
                ExpectPx(h, o.frame, 60, 40, {200, 190, 60, 255}, 20, "m4-heic/bg-yellow");
            }
        } else {
            h.Check(o.error.code == ViewerError::Code::UnsupportedFormat && NoPixels(o) && !o.error.message.empty() &&
                        !o.error.title.empty(),
                    "m4-heic/no-system-codec -> UnsupportedFormat-no-pixels", FrameSummary(o));
        }
        // 仅含 ftyp 的 HEIC 头：有解码器时 DecodeFailed，缺解码器时 UnsupportedFormat；都不得崩溃、不得产像素。
        const DecodeOutcome bad = decodeFile(Opt(Fix(dir, L"sniff_heic.bin"), DecodeQuality::Detail));
        h.Check(!bad.ok && (bad.error.code == ViewerError::Code::UnsupportedFormat ||
                            bad.error.code == ViewerError::Code::DecodeFailed) &&
                    NoPixels(bad) && !bad.error.message.empty(),
                "m4-heic/ftyp-only-stub -> clear-error-no-pixels", FrameSummary(bad));
    }
    // 方向：TIFF IFD0 Orientation=6 / WebP EXIF Orientation=6（左半红、右半绿，显示尺寸 64x48）。
    for (const wchar_t* name : {L"orient_tiff_6.tiff", L"orient_webp_6.webp"}) {
        const std::string pfx = std::string("m4-orient/") + Narrow(name) + "/";
        const ImageFormat expectedFmt =
            std::wstring(name).find(L".tiff") != std::wstring::npos ? ImageFormat::Tiff : ImageFormat::WebP;
        ImageMetadata m;
        ViewerError e;
        const bool mok = readMetadata(Fix(dir, name), m, &e);
        h.Check(mok && m.orientation == 6 && m.width == 64 && m.height == 48 && m.sourceWidth == 64 &&
                    m.sourceHeight == 48 && m.format == expectedFmt && !m.animated && m.frameCount == 1,
                pfx + "metadata-orientation-6-64x48",
                mok ? "orient=" + std::to_string(m.orientation) + " " + std::to_string(m.width) + "x" +
                          std::to_string(m.height)
                    : CodeName(e.code));
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, name), DecodeQuality::Detail));
        h.Check(o.ok && o.frame.meta.orientation == 6 && o.frame.meta.width == 64 && o.frame.meta.height == 48 &&
                    o.frame.meta.sourceWidth == 64 && o.frame.meta.sourceHeight == 48 &&
                    o.frame.meta.format == expectedFmt && BufferMatchesMeta(o),
                pfx + "detail-oriented-64x48", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 16, 10, {40, 40, 220, 255}, 0, pfx + "left-half-red (EXIF=6 applied)");
            ExpectPx(h, o.frame, 48, 10, {70, 180, 40, 255}, 0, pfx + "right-half-green (EXIF=6 applied)");
            ExpectPx(h, o.frame, 31, 40, {40, 40, 220, 255}, 0, pfx + "left-bottom-red (no vertical flip)");
        }
        const DecodeOutcome f = decodeFile(Opt(Fix(dir, name), DecodeQuality::Fit, 32, 32));
        h.Check(f.ok && f.frame.meta.orientation == 6 && f.frame.meta.width == 32 && f.frame.meta.height == 24 &&
                    f.frame.quality == DecodeQuality::Fit && BufferMatchesMeta(f),
                pfx + "fit-32x32 -> 32x24", FrameSummary(f));
        if (f.ok) {
            ExpectPx(h, f.frame, 4, 6, {40, 40, 220, 255}, 12, pfx + "fit-left-red");
            ExpectPx(h, f.frame, 28, 6, {70, 180, 40, 255}, 12, pfx + "fit-right-green");
        }
    }
    {
        // 多页 TIFF 不是动画：probeAnimation 报 frameCount=1，请求第 2 页返回 DecodeFailed。
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, L"multipage.tiff"), &e);
        h.Check(e.code == ViewerError::Code::None && !a.isAnimated && a.frameCount == 1 && a.canvasWidth == 32 &&
                    a.canvasHeight == 24,
                "m4-multipage-tiff/not-an-animation (frameCount=1)", AnimSummary(a) + " err=" + CodeName(e.code));
        const DecodeOutcome p1 = decodeFile(FrameOpt(Fix(dir, L"multipage.tiff"), DecodeQuality::Detail, 0));
        h.Check(p1.ok && p1.frame.meta.width == 32 && p1.frame.meta.height == 24 && !p1.frame.meta.animated &&
                    p1.frame.meta.frameCount == 1,
                "m4-multipage-tiff/frame-0-ok", FrameSummary(p1));
        if (p1.ok) ExpectPx(h, p1.frame, 16, 12, {200, 150, 60, 255}, 0, "m4-multipage-tiff/frame-0-is-first-page");
        const DecodeOutcome p2 = decodeFile(FrameOpt(Fix(dir, L"multipage.tiff"), DecodeQuality::Detail, 1));
        h.Check(!p2.ok && p2.error.code == ViewerError::Code::DecodeFailed && NoPixels(p2) && !p2.error.message.empty(),
                "m4-multipage-tiff/frameIndex-1 -> DecodeFailed-no-pixels", FrameSummary(p2));
        const DecodeOutcome pdef = decodeFile(FrameOpt(Fix(dir, L"multipage.tiff"), DecodeQuality::Detail, kDefaultImageFrame));
        h.Check(pdef.ok && pdef.frame.meta.frameIndex == 0, "m4-multipage-tiff/kDefaultImageFrame == frame 0",
                FrameSummary(pdef));
    }
}

void TestStaticErrors(Harness& h, const std::wstring& dir) {
    std::cout << "\n== M4 static errors / truncation ==\n";
    struct TC {
        const wchar_t* file;
        bool allowUnsupported;
    };
    const TC cases[] = {
        {L"truncated.bmp", false},  {L"truncated.tiff", false}, {L"truncated.ico", false},
        {L"truncated.webp", false}, {L"truncated.avif", true},  {L"truncated.heic", true},
    };
    for (const auto& c : cases) {
        const DecodeOutcome o = decodeFile(Opt(Fix(dir, c.file), DecodeQuality::Detail));
        const bool codeOk = o.error.code == ViewerError::Code::DecodeFailed ||
                            (c.allowUnsupported && o.error.code == ViewerError::Code::UnsupportedFormat);
        h.Check(!o.ok && codeOk && NoPixels(o) && !o.error.message.empty() && !o.error.title.empty(),
                std::string("m4-errors/") + Narrow(c.file) + " -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    for (const wchar_t* name : {L"stripes_1px.png", L"orient_1.jpg", L"sample.webp", L"sample.bmp"}) {
        const DecodeOutcome o = decodeFile(FrameOpt(Fix(dir, name), DecodeQuality::Fit, 1));
        h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o) && !o.error.message.empty(),
                std::string("m4-errors/") + Narrow(name) + " frameIndex=1 -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = decodeFile(FrameOpt(Fix(dir, L"stripes_1px.png"), DecodeQuality::Detail, kDefaultImageFrame));
        const DecodeOutcome d = decodeFile(Opt(Fix(dir, L"stripes_1px.png"), DecodeQuality::Detail));
        h.Check(o.ok && d.ok && SamePixels(o.frame, d.frame),
                "m4-errors/still-kDefaultImageFrame-equals-frame-0", FrameSummary(o));
    }
}

void TestAnimationProbe(Harness& h, const std::wstring& dir) {
    std::cout << "\n== M4 animation probe: GIF / animated WebP / APNG ==\n";
    {
        ViewerError e;
        e.code = ViewerError::Code::DecodeFailed;
        const AnimationInfo a = probeAnimation(Fix(dir, L"anim_gif.gif"), &e);
        h.Check(e.code == ViewerError::Code::None && a.isAnimated && a.frameCount == 4 && a.canvasWidth == 64 &&
                    a.canvasHeight == 48 && a.loopCount == 2 && a.defaultImageParticipates &&
                    a.format == ImageFormat::Gif,
                "anim-probe/gif frames=4 loop=2 (NETSCAPE 1 -> total plays 2)", AnimSummary(a));
        h.Check(DurationsAre(a, {100, 50, 150, 20}) && a.totalDurationMs == 320,
                "anim-probe/gif durations 100/50/150/20 total=320", AnimSummary(a));
    }
    {
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, L"anim_webp.webp"), &e);
        h.Check(e.code == ViewerError::Code::None && a.isAnimated && a.frameCount == 5 && a.canvasWidth == 64 &&
                    a.canvasHeight == 48 && a.loopCount == 3 && a.defaultImageParticipates &&
                    a.format == ImageFormat::WebP,
                "anim-probe/webp frames=5 loop=3 (ANIM loop 2 -> total plays 3)", AnimSummary(a));
        h.Check(DurationsAre(a, {100, 50, 150, 20, 30}) && a.totalDurationMs == 350,
                "anim-probe/webp durations 100/50/150/20/30 total=350", AnimSummary(a));
    }
    {
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, L"anim_apng.png"), &e);
        h.Check(e.code == ViewerError::Code::None && a.isAnimated && a.frameCount == 4 && a.canvasWidth == 64 &&
                    a.canvasHeight == 48 && a.loopCount == 3 && a.defaultImageParticipates &&
                    a.format == ImageFormat::Png,
                "anim-probe/apng frames=4 loop=3 (num_plays) default-image-participates", AnimSummary(a));
        h.Check(DurationsAre(a, {100, 50, 150, 20}) && a.totalDurationMs == 320,
                "anim-probe/apng durations 100/50/150/20 total=320", AnimSummary(a));
    }
    {
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, L"anim_apng_nodefault.png"), &e);
        h.Check(e.code == ViewerError::Code::None && a.isAnimated && a.frameCount == 3 && a.canvasWidth == 64 &&
                    a.canvasHeight == 48 && a.loopCount == 0 && !a.defaultImageParticipates,
                "anim-probe/apng-nodefault frames=3 loop=infinite default-image-excluded", AnimSummary(a));
        h.Check(DurationsAre(a, {100, 100, 100}) && a.totalDurationMs == 300,
                "anim-probe/apng-nodefault durations 100/100/100 total=300", AnimSummary(a));
    }
    {
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, L"anim_apng_rgb.png"), &e);
        h.Check(e.code == ViewerError::Code::None && a.isAnimated && a.frameCount == 2 && a.loopCount == 2 &&
                    a.defaultImageParticipates && DurationsAre(a, {30, 70}) && a.totalDurationMs == 100,
                "anim-probe/apng-rgb frames=2 loop=2 durations 30/70", AnimSummary(a));
    }
    {
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, L"anim_apng_indexed.png"), &e);
        h.Check(e.code == ViewerError::Code::None && a.isAnimated && a.frameCount == 3 && a.loopCount == 0 &&
                    a.defaultImageParticipates && DurationsAre(a, {100, 50, 150}) && a.totalDurationMs == 300,
                "anim-probe/apng-indexed frames=3 loop=infinite durations 100/50/150", AnimSummary(a));
    }
    struct SC {
        const wchar_t* file;
        std::uint32_t w;
        std::uint32_t h;
    };
    const SC stills[] = {
        {L"sample.gif", 32, 24},   {L"sample.bmp", 32, 24},    {L"sample.tiff", 32, 24},
        {L"sample.ico", 32, 32},   {L"sample.webp", 48, 32},   {L"sample.avif", 48, 32},
        {L"stripes_1px.png", 64, 32}, {L"orient_1.jpg", 640, 480},
        {L"orient_webp_6.webp", 64, 48},
    };
    for (const auto& c : stills) {
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, c.file), &e);
        h.Check(e.code == ViewerError::Code::None && !a.isAnimated && a.frameCount == 1 && a.canvasWidth == c.w &&
                    a.canvasHeight == c.h && a.loopCount == 0 && a.totalDurationMs == 0 && a.defaultImageParticipates &&
                    a.frameDurationsMs.size() == 1 && a.frameDurationsMs[0] == 0,
                std::string("anim-probe/still-") + Narrow(c.file), AnimSummary(a) + " err=" + CodeName(e.code));
    }
    {
        // HEIC：有系统 HEIF 解码器时按静图探测；缺失时 probeAnimation 必须给出可读错误而非崩溃。
        ViewerError e;
        const AnimationInfo a = probeAnimation(Fix(dir, L"sample.heic"), &e);
        const bool stillOk = e.code == ViewerError::Code::None && !a.isAnimated && a.frameCount == 1 &&
                             a.canvasWidth == 64 && a.canvasHeight == 48 && a.loopCount == 0;
        const bool missingCodec = a.frameCount == 0 && e.code == ViewerError::Code::UnsupportedFormat && !e.message.empty();
        h.Check(stillOk || missingCodec, "anim-probe/still-sample.heic (still, or UnsupportedFormat without HEIF codec)",
                AnimSummary(a) + " err=" + CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"anim_gif.gif"), m, &e);
        h.Check(ok && m.animated && m.frameCount == 4 && m.frameIndex == 0 && m.frameDurationMs == 100 &&
                    m.width == 64 && m.height == 48 && m.format == ImageFormat::Gif && m.hasAlpha,
                "anim-meta/gif animated-frameCount4-duration100-64x48-hasAlpha",
                ok ? "animated=" + std::to_string(m.animated) + " fc=" + std::to_string(m.frameCount) + " dur=" +
                         std::to_string(m.frameDurationMs)
                   : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"anim_apng_nodefault.png"), m, &e);
        h.Check(ok && m.animated && m.frameCount == 3 && m.frameIndex == 0 && m.frameDurationMs == 100 &&
                    m.width == 64 && m.height == 48 && m.format == ImageFormat::Png,
                "anim-meta/apng-nodefault frameCount=3-duration100 (playable frames exclude default image)",
                ok ? "fc=" + std::to_string(m.frameCount) + " dur=" + std::to_string(m.frameDurationMs) : CodeName(e.code));
    }
    {
        ImageMetadata m;
        ViewerError e;
        const bool ok = readMetadata(Fix(dir, L"sample.gif"), m, &e);
        h.Check(ok && !m.animated && m.frameCount == 1 && m.frameDurationMs == 0 && m.width == 32 && m.height == 24,
                "anim-meta/sample.gif still-frameCount1-duration0",
                ok ? "animated=" + std::to_string(m.animated) + " fc=" + std::to_string(m.frameCount) : CodeName(e.code));
    }
    {
        ViewerError e;
        e.code = ViewerError::Code::DecodeFailed;
        const AnimationInfo a = probeAnimation(Fix(dir, L"no_such_anim_file.gif"), &e);
        h.Check(!a.isAnimated && a.frameCount == 0 && e.code == ViewerError::Code::NotFound && !e.message.empty(),
                "anim-probe/missing -> frameCount0 NotFound", CodeName(e.code));
    }
    {
        ViewerError e;
        const AnimationInfo a = probeAnimation(dir, &e);
        h.Check(!a.isAnimated && a.frameCount == 0 && e.code == ViewerError::Code::AccessDenied,
                "anim-probe/directory -> frameCount0 AccessDenied", CodeName(e.code));
    }
    for (const wchar_t* name : {L"bad_apng_frames.png", L"bad_webp_noanim.webp", L"truncated_anim_gif.gif",
                                L"truncated_anim_webp.webp", L"truncated_anim_apng.png"}) {
        ViewerError e;
        e.code = ViewerError::Code::None;
        const AnimationInfo a = probeAnimation(Fix(dir, name), &e);
        h.Check(!a.isAnimated && a.frameCount == 0 && e.code == ViewerError::Code::DecodeFailed && !e.message.empty(),
                std::string("anim-probe/broken-") + Narrow(name) + " -> frameCount0 DecodeFailed",
                AnimSummary(a) + " err=" + CodeName(e.code));
    }
}

void TestGifAnimation(Harness& h, const std::wstring& dir) {
    std::cout << "\n== M4 animation pixels: anim_gif.gif (disposal 0/2/3, transparency, delays, loop) ==\n";
    const std::wstring path = Fix(dir, L"anim_gif.gif");
    const auto frame = [&](std::uint32_t index, DecodeQuality q = DecodeQuality::Detail, std::uint32_t tw = 0,
                           std::uint32_t th = 0, std::uint64_t budget = 64'000'000, bool allowLimited = true) {
        return decodeFile(FrameOpt(path, q, index, tw, th, budget, allowLimited));
    };
    struct FM {
        std::uint32_t index;
        std::uint32_t duration;
        bool hasAlpha;
    };
    const FM metas[] = {{0, 100, false}, {1, 50, false}, {2, 150, true}, {3, 20, true}};
    for (const auto& m : metas) {
        const DecodeOutcome o = frame(m.index);
        const std::string pfx = "anim-gif/frame-" + std::to_string(m.index) + "/";
        h.Check(o.ok && o.frame.meta.width == 64 && o.frame.meta.height == 48 && o.frame.meta.sourceWidth == 64 &&
                    o.frame.meta.sourceHeight == 48 && o.frame.meta.format == ImageFormat::Gif &&
                    o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                pfx + "ok-64x48-gif-detail", FrameSummary(o));
        h.Check(o.ok && o.frame.meta.animated && o.frame.meta.frameCount == 4 && o.frame.meta.frameIndex == m.index &&
                    o.frame.meta.frameDurationMs == m.duration && o.frame.meta.hasAlpha == m.hasAlpha,
                pfx + "meta-animated-frameCount4-frameIndex-duration-hasAlpha",
                FrameSummary(o) + " idx=" + std::to_string(o.frame.meta.frameIndex) + " dur=" +
                    std::to_string(o.frame.meta.frameDurationMs) + " alpha=" + std::to_string(o.frame.meta.hasAlpha));
        if (o.ok) h.Check(PremultipliedInvariant(o.frame), pfx + "all-pixels-RGB<=A");
    }
    if (const DecodeOutcome f0 = frame(0); f0.ok) {
        ExpectPx(h, f0.frame, 1, 1, {40, 40, 220, 255}, 0, "anim-gif/frame-0/top-left-red");
        ExpectPx(h, f0.frame, 40, 30, {40, 40, 220, 255}, 0, "anim-gif/frame-0/center-red");
        ExpectPx(h, f0.frame, 63, 47, {40, 40, 220, 255}, 0, "anim-gif/frame-0/bottom-right-red");
    }
    if (const DecodeOutcome f1 = frame(1); f1.ok) {
        // 子矩形 (16,12)-(47,35) 绿色；左上 8x8 透明洞 -> 露出底层红色。
        ExpectPx(h, f1.frame, 17, 13, {40, 40, 220, 255}, 0, "anim-gif/frame-1/transparent-hole-shows-red");
        ExpectPx(h, f1.frame, 23, 19, {40, 40, 220, 255}, 0, "anim-gif/frame-1/hole-bottom-right-shows-red");
        ExpectPx(h, f1.frame, 24, 13, {70, 180, 40, 255}, 0, "anim-gif/frame-1/rect-green-right-of-hole");
        ExpectPx(h, f1.frame, 40, 30, {70, 180, 40, 255}, 0, "anim-gif/frame-1/rect-green-center");
        ExpectPx(h, f1.frame, 16, 12, {40, 40, 220, 255}, 0, "anim-gif/frame-1/rect-top-left-is-hole");
        ExpectPx(h, f1.frame, 15, 11, {40, 40, 220, 255}, 0, "anim-gif/frame-1/outside-rect-red-top-left");
        ExpectPx(h, f1.frame, 62, 12, {40, 40, 220, 255}, 0, "anim-gif/frame-1/outside-rect-red-right");
    }
    if (const DecodeOutcome f2 = frame(2); f2.ok) {
        // frame 1 disposal=2 -> 其矩形恢复为透明；frame 2 蓝色矩形 (32,24)-(63,47)。
        ExpectPx(h, f2.frame, 20, 14, {0, 0, 0, 0}, 0, "anim-gif/frame-2/frame-1-rect-cleared-to-transparent");
        ExpectPx(h, f2.frame, 40, 30, {210, 70, 40, 255}, 0, "anim-gif/frame-2/blue-rect-over-cleared-area");
        ExpectPx(h, f2.frame, 48, 40, {210, 70, 40, 255}, 0, "anim-gif/frame-2/blue-rect-over-red");
        ExpectPx(h, f2.frame, 48, 20, {40, 40, 220, 255}, 0, "anim-gif/frame-2/red-outside-cleared-rect");
        ExpectPx(h, f2.frame, 0, 0, {40, 40, 220, 255}, 0, "anim-gif/frame-2/corner-red");
    }
    if (const DecodeOutcome f3 = frame(3); f3.ok) {
        // frame 2 disposal=3 -> 恢复 frame 2 绘制前的画面（frame 1 已清除的透明区 + 红色）；
        // frame 3 黄色矩形 (8,32)-(23,47)。
        ExpectPx(h, f3.frame, 40, 30, {0, 0, 0, 0}, 0, "anim-gif/frame-3/frame-2-restore-previous-transparent");
        ExpectPx(h, f3.frame, 56, 40, {40, 40, 220, 255}, 0, "anim-gif/frame-3/frame-2-restore-previous-red");
        ExpectPx(h, f3.frame, 12, 40, {30, 220, 240, 255}, 0, "anim-gif/frame-3/yellow-rect");
        ExpectPx(h, f3.frame, 20, 34, {30, 220, 240, 255}, 0, "anim-gif/frame-3/yellow-inside-cleared-area");
        ExpectPx(h, f3.frame, 20, 14, {0, 0, 0, 0}, 0, "anim-gif/frame-3/transparent-area-persists");
        ExpectPx(h, f3.frame, 48, 40, {40, 40, 220, 255}, 0, "anim-gif/frame-3/red-persists-bottom-right");
    }
    {
        const DecodeOutcome d = frame(kDefaultImageFrame);
        const DecodeOutcome f0 = frame(0);
        h.Check(d.ok && f0.ok && SamePixels(d.frame, f0.frame) && d.frame.meta.frameIndex == 0,
                "anim-gif/kDefaultImageFrame-equals-frame-0", FrameSummary(d));
    }
    for (std::uint32_t bad : {4u, 5u, 999u}) {
        const DecodeOutcome o = frame(bad);
        h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o) && !o.error.message.empty(),
                "anim-gif/frameIndex-" + std::to_string(bad) + " -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        // Fit 缩放 + 帧序号：先合成再缩放（frame 2 请求 32x32 -> 32x24）。
        const DecodeOutcome o = frame(2, DecodeQuality::Fit, 32, 32);
        h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 24 && o.frame.meta.sourceWidth == 64 &&
                    o.frame.meta.sourceHeight == 48 && o.frame.quality == DecodeQuality::Fit &&
                    o.frame.meta.frameIndex == 2 && o.frame.meta.frameDurationMs == 150 && o.frame.meta.animated &&
                    o.frame.meta.frameCount == 4 && BufferMatchesMeta(o),
                "anim-gif/fit-32x32-frame-2 -> 32x24-frameIndex-preserved",
                FrameSummary(o) + " idx=" + std::to_string(o.frame.meta.frameIndex));
        if (o.ok) {
            const Bgra transparent = AtSafe(o.frame, 10, 7); // 源 (20,14)
            h.Check(transparent.a == 0, "anim-gif/fit/transparent-area-alpha-0", Px(transparent));
            ExpectPx(h, o.frame, 20, 15, {210, 70, 40, 255}, 6, "anim-gif/fit/blue-rect-scaled");
            ExpectPx(h, o.frame, 1, 1, {40, 40, 220, 255}, 6, "anim-gif/fit/red-corner-scaled");
            h.Check(PremultipliedInvariant(o.frame), "anim-gif/fit/all-pixels-RGB<=A");
        }
    }
    {
        // 预算降级：Detail 超出 maxOutputPixels，allowLimitedPreview -> Fit + limitedPreview，仍返回请求帧。
        const DecodeOutcome o = frame(1, DecodeQuality::Detail, 0, 0, 300, true);
        const std::uint64_t px = static_cast<std::uint64_t>(o.frame.meta.width) * o.frame.meta.height;
        const double aspect = o.frame.meta.height ? static_cast<double>(o.frame.meta.width) / o.frame.meta.height : 0.0;
        h.Check(o.ok && px <= 300 && o.frame.quality == DecodeQuality::Fit && o.frame.limitedPreview &&
                    o.frame.meta.limitedPreview && o.frame.meta.frameIndex == 1 && o.frame.meta.frameDurationMs == 50 &&
                    o.frame.meta.animated && BufferMatchesMeta(o) && std::abs(aspect - 64.0 / 48.0) <= 0.05,
                "anim-gif/detail-budget300-frame-1 -> Fit-limitedPreview",
                FrameSummary(o) + " px=" + std::to_string(px) + " aspect=" + std::to_string(aspect));
        const DecodeOutcome big = frame(1, DecodeQuality::Detail, 0, 0, 300, false);
        h.Check(!big.ok && big.error.code == ViewerError::Code::TooLarge && NoPixels(big),
                "anim-gif/detail-budget300-allowLimited=false -> TooLarge-no-pixels", FrameSummary(big));
    }
    {
        std::atomic<bool> cancel{true};
        DecodeOptions o = FrameOpt(path, DecodeQuality::Detail, 2);
        o.cancel = &cancel;
        const DecodeOutcome out = decodeFile(o);
        h.Check(!out.ok && out.error.code == ViewerError::Code::Unknown && out.error.message == L"已取消" && NoPixels(out),
                "anim-gif/cancel-pre-cancelled-frame-2 -> cancelled-no-pixels", FrameSummary(out));
    }
}

void TestWebpAnimation(Harness& h, const std::wstring& dir) {
    std::cout << "\n== M4 animation pixels: anim_webp.webp (ANMF rect, blend/no-blend, dispose background) ==\n";
    const std::wstring path = Fix(dir, L"anim_webp.webp");
    const auto frame = [&](std::uint32_t index, DecodeQuality q = DecodeQuality::Detail, std::uint32_t tw = 0,
                           std::uint32_t th = 0, std::uint64_t budget = 64'000'000, bool allowLimited = true) {
        return decodeFile(FrameOpt(path, q, index, tw, th, budget, allowLimited));
    };
    struct FM {
        std::uint32_t index;
        std::uint32_t duration;
        bool hasAlpha;
    };
    const FM metas[] = {{0, 100, false}, {1, 50, false}, {2, 150, true}, {3, 20, true}, {4, 30, true}};
    for (const auto& m : metas) {
        const DecodeOutcome o = frame(m.index);
        const std::string pfx = "anim-webp/frame-" + std::to_string(m.index) + "/";
        h.Check(o.ok && o.frame.meta.width == 64 && o.frame.meta.height == 48 && o.frame.meta.sourceWidth == 64 &&
                    o.frame.meta.sourceHeight == 48 && o.frame.meta.format == ImageFormat::WebP &&
                    o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                pfx + "ok-64x48-webp-detail", FrameSummary(o));
        h.Check(o.ok && o.frame.meta.animated && o.frame.meta.frameCount == 5 && o.frame.meta.frameIndex == m.index &&
                    o.frame.meta.frameDurationMs == m.duration && o.frame.meta.hasAlpha == m.hasAlpha,
                pfx + "meta-animated-frameCount5-frameIndex-duration-hasAlpha",
                FrameSummary(o) + " idx=" + std::to_string(o.frame.meta.frameIndex) + " dur=" +
                    std::to_string(o.frame.meta.frameDurationMs) + " alpha=" + std::to_string(o.frame.meta.hasAlpha));
        if (o.ok) h.Check(PremultipliedInvariant(o.frame), pfx + "all-pixels-RGB<=A");
    }
    if (const DecodeOutcome f0 = frame(0); f0.ok) {
        ExpectPx(h, f0.frame, 1, 1, {40, 40, 220, 255}, 0, "anim-webp/frame-0/top-left-red");
        ExpectPx(h, f0.frame, 40, 30, {40, 40, 220, 255}, 0, "anim-webp/frame-0/center-red");
    }
    if (const DecodeOutcome f1 = frame(1); f1.ok) {
        // 半透明绿 (40,180,70,128) alpha-blend 到红底 -> 预乘 BGRA ≈ (55,110,130,255)。
        ExpectPx(h, f1.frame, 40, 20, {55, 110, 130, 255}, 3, "anim-webp/frame-1/semi-green-blended-over-red");
        ExpectPx(h, f1.frame, 16, 12, {55, 110, 130, 255}, 3, "anim-webp/frame-1/blend-at-rect-top-left");
        ExpectPx(h, f1.frame, 15, 11, {40, 40, 220, 255}, 0, "anim-webp/frame-1/outside-rect-red");
        ExpectPx(h, f1.frame, 0, 0, {40, 40, 220, 255}, 0, "anim-webp/frame-1/corner-red");
    }
    if (const DecodeOutcome f2 = frame(2); f2.ok) {
        // 半透明蓝 (40,70,210,128) no-blend 直接替换 -> 预乘 BGRA ≈ (105,35,20,128)，不与红底混合。
        ExpectPx(h, f2.frame, 40, 30, {105, 35, 20, 128}, 2, "anim-webp/frame-2/semi-blue-replaced-not-blended");
        ExpectPx(h, f2.frame, 48, 40, {105, 35, 20, 128}, 2, "anim-webp/frame-2/replaced-rect-bottom-right");
        ExpectPx(h, f2.frame, 20, 14, {55, 110, 130, 255}, 3, "anim-webp/frame-2/previous-green-blend-kept");
        ExpectPx(h, f2.frame, 48, 20, {40, 40, 220, 255}, 0, "anim-webp/frame-2/red-outside-rects");
    }
    if (const DecodeOutcome f3 = frame(3); f3.ok) {
        ExpectPx(h, f3.frame, 12, 36, {30, 220, 240, 255}, 1, "anim-webp/frame-3/yellow-rect");
        ExpectPx(h, f3.frame, 40, 30, {105, 35, 20, 128}, 2, "anim-webp/frame-3/semi-blue-kept");
        ExpectPx(h, f3.frame, 20, 14, {55, 110, 130, 255}, 3, "anim-webp/frame-3/green-blend-kept");
    }
    if (const DecodeOutcome f4 = frame(4); f4.ok) {
        // frame 3 dispose-to-background -> 其矩形 (8,32)-(23,47) 清为透明；frame 4 白色 (0,0)-(7,7)。
        ExpectPx(h, f4.frame, 2, 2, {255, 255, 255, 255}, 0, "anim-webp/frame-4/white-rect");
        ExpectPx(h, f4.frame, 12, 36, {0, 0, 0, 0}, 0, "anim-webp/frame-4/frame-3-rect-disposed-to-transparent");
        ExpectPx(h, f4.frame, 40, 30, {105, 35, 20, 128}, 2, "anim-webp/frame-4/semi-blue-kept");
        ExpectPx(h, f4.frame, 20, 14, {55, 110, 130, 255}, 3, "anim-webp/frame-4/green-blend-kept");
        ExpectPx(h, f4.frame, 0, 0, {255, 255, 255, 255}, 0, "anim-webp/frame-4/white-corner");
    }
    {
        const DecodeOutcome d = frame(kDefaultImageFrame);
        const DecodeOutcome f0 = frame(0);
        h.Check(d.ok && f0.ok && SamePixels(d.frame, f0.frame) && d.frame.meta.frameIndex == 0,
                "anim-webp/kDefaultImageFrame-equals-frame-0", FrameSummary(d));
    }
    for (std::uint32_t bad : {5u, 6u, 999u}) {
        const DecodeOutcome o = frame(bad);
        h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o) && !o.error.message.empty(),
                "anim-webp/frameIndex-" + std::to_string(bad) + " -> DecodeFailed-no-pixels", FrameSummary(o));
    }
    {
        const DecodeOutcome o = frame(3, DecodeQuality::Fit, 32, 32);
        h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 24 && o.frame.meta.sourceWidth == 64 &&
                    o.frame.meta.sourceHeight == 48 && o.frame.quality == DecodeQuality::Fit &&
                    o.frame.meta.frameIndex == 3 && o.frame.meta.frameDurationMs == 20 && o.frame.meta.hasAlpha &&
                    BufferMatchesMeta(o),
                "anim-webp/fit-32x32-frame-3 -> 32x24-frameIndex-preserved", FrameSummary(o));
        if (o.ok) {
            ExpectPx(h, o.frame, 6, 18, {30, 220, 240, 255}, 6, "anim-webp/fit/yellow-rect-scaled");
            ExpectPx(h, o.frame, 20, 15, {105, 35, 20, 128}, 8, "anim-webp/fit/semi-blue-scaled");
            ExpectPx(h, o.frame, 10, 7, {55, 110, 130, 255}, 8, "anim-webp/fit/green-blend-scaled");
            h.Check(PremultipliedInvariant(o.frame), "anim-webp/fit/all-pixels-RGB<=A");
        }
    }
    {
        const DecodeOutcome o = frame(4, DecodeQuality::Detail, 0, 0, 300, true);
        const std::uint64_t px = static_cast<std::uint64_t>(o.frame.meta.width) * o.frame.meta.height;
        h.Check(o.ok && px <= 300 && o.frame.quality == DecodeQuality::Fit && o.frame.limitedPreview &&
                    o.frame.meta.frameIndex == 4 && o.frame.meta.frameDurationMs == 30 && BufferMatchesMeta(o),
                "anim-webp/detail-budget300-frame-4 -> Fit-limitedPreview", FrameSummary(o) + " px=" + std::to_string(px));
    }
    {
        std::atomic<bool> cancel{true};
        DecodeOptions o = FrameOpt(path, DecodeQuality::Detail, 4);
        o.cancel = &cancel;
        const DecodeOutcome out = decodeFile(o);
        h.Check(!out.ok && out.error.code == ViewerError::Code::Unknown && out.error.message == L"已取消" && NoPixels(out),
                "anim-webp/cancel-pre-cancelled-frame-4 -> cancelled-no-pixels", FrameSummary(out));
    }
}

void TestApngAnimation(Harness& h, const std::wstring& dir) {
    std::cout << "\n== M4 animation pixels: APNG (dispose 0/1/2, blend SOURCE/OVER, default image variants) ==\n";
    {
        const std::wstring path = Fix(dir, L"anim_apng.png");
        const auto frame = [&](std::uint32_t index, DecodeQuality q = DecodeQuality::Detail, std::uint32_t tw = 0,
                               std::uint32_t th = 0, std::uint64_t budget = 64'000'000, bool allowLimited = true) {
            return decodeFile(FrameOpt(path, q, index, tw, th, budget, allowLimited));
        };
        struct FM {
            std::uint32_t index;
            std::uint32_t duration;
            bool hasAlpha;
        };
        const FM metas[] = {{0, 100, false}, {1, 50, false}, {2, 150, true}, {3, 20, true}};
        for (const auto& m : metas) {
            const DecodeOutcome o = frame(m.index);
            const std::string pfx = "anim-apng/frame-" + std::to_string(m.index) + "/";
            h.Check(o.ok && o.frame.meta.width == 64 && o.frame.meta.height == 48 && o.frame.meta.sourceWidth == 64 &&
                        o.frame.meta.sourceHeight == 48 && o.frame.meta.format == ImageFormat::Png &&
                        o.frame.quality == DecodeQuality::Detail && BufferMatchesMeta(o),
                    pfx + "ok-64x48-png-detail", FrameSummary(o));
            h.Check(o.ok && o.frame.meta.animated && o.frame.meta.frameCount == 4 && o.frame.meta.frameIndex == m.index &&
                        o.frame.meta.frameDurationMs == m.duration && o.frame.meta.hasAlpha == m.hasAlpha,
                    pfx + "meta-animated-frameCount4-frameIndex-duration-hasAlpha",
                    FrameSummary(o) + " idx=" + std::to_string(o.frame.meta.frameIndex) + " dur=" +
                        std::to_string(o.frame.meta.frameDurationMs) + " alpha=" + std::to_string(o.frame.meta.hasAlpha));
            if (o.ok) h.Check(PremultipliedInvariant(o.frame), pfx + "all-pixels-RGB<=A");
        }
        if (const DecodeOutcome f0 = frame(0); f0.ok) {
            ExpectPx(h, f0.frame, 1, 1, {40, 40, 220, 255}, 0, "anim-apng/frame-0/default-image-red");
            ExpectPx(h, f0.frame, 40, 30, {40, 40, 220, 255}, 0, "anim-apng/frame-0/center-red");
        }
        if (const DecodeOutcome f1 = frame(1); f1.ok) {
            // 半透明绿 OVER 红底（blend_op=1）-> 预乘 BGRA ≈ (55,110,130,255)。
            ExpectPx(h, f1.frame, 40, 20, {55, 110, 130, 255}, 2, "anim-apng/frame-1/semi-green-OVER-red");
            ExpectPx(h, f1.frame, 17, 13, {55, 110, 130, 255}, 2, "anim-apng/frame-1/blend-at-rect-origin");
            ExpectPx(h, f1.frame, 15, 11, {40, 40, 220, 255}, 0, "anim-apng/frame-1/outside-rect-red");
            ExpectPx(h, f1.frame, 0, 0, {40, 40, 220, 255}, 0, "anim-apng/frame-1/corner-red");
        }
        if (const DecodeOutcome f2 = frame(2); f2.ok) {
            // frame 1 dispose=BACKGROUND -> 其矩形清为透明；frame 2 SOURCE 蓝色矩形 (32,24)-(63,47)。
            ExpectPx(h, f2.frame, 20, 14, {0, 0, 0, 0}, 0, "anim-apng/frame-2/frame-1-rect-cleared-to-transparent");
            ExpectPx(h, f2.frame, 40, 30, {210, 70, 40, 255}, 0, "anim-apng/frame-2/blue-rect-over-cleared-area");
            ExpectPx(h, f2.frame, 48, 40, {210, 70, 40, 255}, 0, "anim-apng/frame-2/blue-rect-over-red");
            ExpectPx(h, f2.frame, 48, 20, {40, 40, 220, 255}, 0, "anim-apng/frame-2/red-outside-cleared-rect");
            ExpectPx(h, f2.frame, 0, 0, {40, 40, 220, 255}, 0, "anim-apng/frame-2/corner-red");
        }
        if (const DecodeOutcome f3 = frame(3); f3.ok) {
            // frame 2 dispose=PREVIOUS -> 恢复 frame 2 绘制前（frame 1 已清除的透明区 + 红）；
            // frame 3 OVER 黄色矩形 (8,32)-(23,47)。
            ExpectPx(h, f3.frame, 40, 30, {0, 0, 0, 0}, 0, "anim-apng/frame-3/frame-2-restore-previous-transparent");
            ExpectPx(h, f3.frame, 56, 40, {40, 40, 220, 255}, 0, "anim-apng/frame-3/frame-2-restore-previous-red");
            ExpectPx(h, f3.frame, 12, 40, {30, 220, 240, 255}, 0, "anim-apng/frame-3/yellow-rect");
            ExpectPx(h, f3.frame, 20, 34, {30, 220, 240, 255}, 0, "anim-apng/frame-3/yellow-inside-cleared-area");
            ExpectPx(h, f3.frame, 20, 14, {0, 0, 0, 0}, 0, "anim-apng/frame-3/transparent-area-persists");
            ExpectPx(h, f3.frame, 48, 40, {40, 40, 220, 255}, 0, "anim-apng/frame-3/red-persists-bottom-right");
        }
        {
            const DecodeOutcome d = frame(kDefaultImageFrame);
            const DecodeOutcome f0 = frame(0);
            h.Check(d.ok && f0.ok && SamePixels(d.frame, f0.frame) && d.frame.meta.frameIndex == 0,
                    "anim-apng/kDefaultImageFrame-equals-frame-0-when-default-participates", FrameSummary(d));
        }
        for (std::uint32_t bad : {4u, 5u, 999u}) {
            const DecodeOutcome o = frame(bad);
            h.Check(!o.ok && o.error.code == ViewerError::Code::DecodeFailed && NoPixels(o) && !o.error.message.empty(),
                    "anim-apng/frameIndex-" + std::to_string(bad) + " -> DecodeFailed-no-pixels", FrameSummary(o));
        }
        {
            const DecodeOutcome o = frame(2, DecodeQuality::Fit, 32, 32);
            h.Check(o.ok && o.frame.meta.width == 32 && o.frame.meta.height == 24 && o.frame.meta.sourceWidth == 64 &&
                        o.frame.meta.sourceHeight == 48 && o.frame.quality == DecodeQuality::Fit &&
                        o.frame.meta.frameIndex == 2 && o.frame.meta.frameDurationMs == 150 && o.frame.meta.animated &&
                        BufferMatchesMeta(o),
                    "anim-apng/fit-32x32-frame-2 -> 32x24-frameIndex-preserved", FrameSummary(o));
            if (o.ok) {
                const Bgra transparent = AtSafe(o.frame, 10, 7); // 源 (20,14)
                h.Check(transparent.a == 0, "anim-apng/fit/transparent-area-alpha-0", Px(transparent));
                ExpectPx(h, o.frame, 20, 15, {210, 70, 40, 255}, 6, "anim-apng/fit/blue-rect-scaled");
                ExpectPx(h, o.frame, 1, 1, {40, 40, 220, 255}, 6, "anim-apng/fit/red-corner-scaled");
                h.Check(PremultipliedInvariant(o.frame), "anim-apng/fit/all-pixels-RGB<=A");
            }
        }
        {
            const DecodeOutcome o = frame(2, DecodeQuality::Detail, 0, 0, 300, true);
            const std::uint64_t px = static_cast<std::uint64_t>(o.frame.meta.width) * o.frame.meta.height;
            h.Check(o.ok && px <= 300 && o.frame.quality == DecodeQuality::Fit && o.frame.limitedPreview &&
                        o.frame.meta.limitedPreview && o.frame.meta.frameIndex == 2 && BufferMatchesMeta(o),
                    "anim-apng/detail-budget300-frame-2 -> Fit-limitedPreview",
                    FrameSummary(o) + " px=" + std::to_string(px));
            const DecodeOutcome big = frame(2, DecodeQuality::Detail, 0, 0, 300, false);
            h.Check(!big.ok && big.error.code == ViewerError::Code::TooLarge && NoPixels(big),
                    "anim-apng/detail-budget300-allowLimited=false -> TooLarge-no-pixels", FrameSummary(big));
        }
        {
            std::atomic<bool> cancel{true};
            DecodeOptions opt = FrameOpt(path, DecodeQuality::Detail, 3);
            opt.cancel = &cancel;
            const DecodeOutcome out = decodeFile(opt);
            h.Check(!out.ok && out.error.code == ViewerError::Code::Unknown && out.error.message == L"已取消" &&
                        NoPixels(out),
                    "anim-apng/cancel-pre-cancelled-frame-3 -> cancelled-no-pixels", FrameSummary(out));
        }
    }
    {
        // 默认图不参与动画：可播放帧只有 3 帧；kDefaultImageFrame 返回海报静帧。
        const std::wstring path = Fix(dir, L"anim_apng_nodefault.png");
        const auto frame = [&](std::uint32_t index, DecodeQuality q = DecodeQuality::Detail, std::uint32_t tw = 0,
                               std::uint32_t th = 0) { return decodeFile(FrameOpt(path, q, index, tw, th)); };
        const DecodeOutcome f0 = frame(0);
        h.Check(f0.ok && f0.frame.meta.width == 64 && f0.frame.meta.height == 48 && f0.frame.meta.format == ImageFormat::Png &&
                    f0.frame.meta.animated && f0.frame.meta.frameCount == 3 && f0.frame.meta.frameIndex == 0 &&
                    f0.frame.meta.frameDurationMs == 100 && !f0.frame.meta.hasAlpha,
                "anim-apng-nodefault/frame-0-is-first-fdAT-frame-not-poster", FrameSummary(f0));
        if (f0.ok) {
            ExpectPx(h, f0.frame, 1, 1, {160, 160, 20, 255}, 0, "anim-apng-nodefault/frame-0/teal-full-canvas");
            ExpectPx(h, f0.frame, 40, 30, {160, 160, 20, 255}, 0, "anim-apng-nodefault/frame-0/center-teal");
        }
        const DecodeOutcome f1 = frame(1);
        h.Check(f1.ok && f1.frame.meta.frameIndex == 1 && f1.frame.meta.frameCount == 3 && f1.frame.meta.frameDurationMs == 100,
                "anim-apng-nodefault/frame-1-meta", FrameSummary(f1));
        if (f1.ok) {
            ExpectPx(h, f1.frame, 20, 20, {30, 220, 240, 255}, 0, "anim-apng-nodefault/frame-1/yellow-rect");
            ExpectPx(h, f1.frame, 0, 0, {160, 160, 20, 255}, 0, "anim-apng-nodefault/frame-1/teal-corner");
            ExpectPx(h, f1.frame, 40, 20, {160, 160, 20, 255}, 0, "anim-apng-nodefault/frame-1/teal-right");
        }
        const DecodeOutcome f2 = frame(2);
        h.Check(f2.ok && f2.frame.meta.frameIndex == 2 && f2.frame.meta.hasAlpha, "anim-apng-nodefault/frame-2-meta-hasAlpha",
                FrameSummary(f2));
        if (f2.ok) {
            ExpectPx(h, f2.frame, 2, 2, {255, 255, 255, 255}, 0, "anim-apng-nodefault/frame-2/white-rect");
            ExpectPx(h, f2.frame, 20, 20, {0, 0, 0, 0}, 0, "anim-apng-nodefault/frame-2/frame-1-disposed-to-transparent");
            ExpectPx(h, f2.frame, 40, 20, {160, 160, 20, 255}, 0, "anim-apng-nodefault/frame-2/teal-persists");
        }
        {
            const DecodeOutcome poster = frame(kDefaultImageFrame);
            h.Check(poster.ok && poster.frame.meta.width == 64 && poster.frame.meta.height == 48 &&
                        poster.frame.meta.frameIndex == kDefaultImageFrame && poster.frame.meta.frameDurationMs == 0 &&
                        poster.frame.meta.animated && poster.frame.meta.frameCount == 3 && !poster.frame.meta.hasAlpha &&
                        BufferMatchesMeta(poster),
                    "anim-apng-nodefault/kDefaultImageFrame -> poster (magenta) with sentinel frameIndex",
                    FrameSummary(poster) + " idx=" + std::to_string(poster.frame.meta.frameIndex));
            if (poster.ok) {
                ExpectPx(h, poster.frame, 1, 1, {200, 40, 200, 255}, 0, "anim-apng-nodefault/poster/magenta");
                ExpectPx(h, poster.frame, 32, 24, {200, 40, 200, 255}, 0, "anim-apng-nodefault/poster/center-magenta");
            }
            const DecodeOutcome posterFit = decodeFile(FrameOpt(path, DecodeQuality::Fit, kDefaultImageFrame, 32, 32));
            h.Check(posterFit.ok && posterFit.frame.meta.width == 32 && posterFit.frame.meta.height == 24 &&
                        posterFit.frame.quality == DecodeQuality::Fit && posterFit.frame.meta.frameIndex == kDefaultImageFrame &&
                        BufferMatchesMeta(posterFit),
                    "anim-apng-nodefault/poster-fit-32x32 -> 32x24", FrameSummary(posterFit));
            if (posterFit.ok) ExpectPx(h, posterFit.frame, 2, 2, {200, 40, 200, 255}, 6, "anim-apng-nodefault/poster-fit/magenta");
        }
        {
            const DecodeOutcome bad = frame(3);
            h.Check(!bad.ok && bad.error.code == ViewerError::Code::DecodeFailed && NoPixels(bad) && !bad.error.message.empty(),
                    "anim-apng-nodefault/frameIndex-3 -> DecodeFailed (default image is not a playable frame)", FrameSummary(bad));
        }
    }
    {
        // RGB 颜色类型 APNG
        const DecodeOutcome f0 = decodeFile(FrameOpt(Fix(dir, L"anim_apng_rgb.png"), DecodeQuality::Detail, 0));
        h.Check(f0.ok && f0.frame.meta.width == 64 && f0.frame.meta.height == 48 && f0.frame.meta.animated &&
                    f0.frame.meta.frameCount == 2 && f0.frame.meta.frameDurationMs == 30 && !f0.frame.meta.hasAlpha,
                "anim-apng-rgb/frame-0-meta", FrameSummary(f0));
        if (f0.ok) ExpectPx(h, f0.frame, 40, 20, {40, 40, 220, 255}, 0, "anim-apng-rgb/frame-0/red");
        const DecodeOutcome f1 = decodeFile(FrameOpt(Fix(dir, L"anim_apng_rgb.png"), DecodeQuality::Detail, 1));
        h.Check(f1.ok && f1.frame.meta.animated && f1.frame.meta.frameIndex == 1 && f1.frame.meta.frameDurationMs == 70 &&
                    !f1.frame.meta.hasAlpha && BufferMatchesMeta(f1),
                "anim-apng-rgb/frame-1-meta", FrameSummary(f1));
        if (f1.ok) {
            ExpectPx(h, f1.frame, 40, 20, {70, 180, 40, 255}, 0, "anim-apng-rgb/frame-1/green-rect");
            ExpectPx(h, f1.frame, 16, 12, {70, 180, 40, 255}, 0, "anim-apng-rgb/frame-1/green-rect-top-left");
            ExpectPx(h, f1.frame, 0, 0, {40, 40, 220, 255}, 0, "anim-apng-rgb/frame-1/red-outside");
            ExpectPx(h, f1.frame, 15, 11, {40, 40, 220, 255}, 0, "anim-apng-rgb/frame-1/red-outside-adjacent");
        }
        const DecodeOutcome fit = decodeFile(FrameOpt(Fix(dir, L"anim_apng_rgb.png"), DecodeQuality::Fit, 1, 32, 32));
        h.Check(fit.ok && fit.frame.meta.width == 32 && fit.frame.meta.height == 24 && fit.frame.meta.frameIndex == 1 &&
                    fit.frame.quality == DecodeQuality::Fit && BufferMatchesMeta(fit),
                "anim-apng-rgb/fit-32x32-frame-1 -> 32x24", FrameSummary(fit));
        if (fit.ok) {
            ExpectPx(h, fit.frame, 20, 10, {70, 180, 40, 255}, 10, "anim-apng-rgb/fit/green-rect-scaled");
            ExpectPx(h, fit.frame, 1, 1, {40, 40, 220, 255}, 10, "anim-apng-rgb/fit/red-corner-scaled");
        }
    }
    {
        // 索引色 + tRNS APNG：独立帧 PNG 必须复制 PLTE 与 tRNS（否则透明洞会变黑/不透明）。
        const std::wstring path = Fix(dir, L"anim_apng_indexed.png");
        const DecodeOutcome f0 = decodeFile(FrameOpt(path, DecodeQuality::Detail, 0));
        h.Check(f0.ok && f0.frame.meta.animated && f0.frame.meta.frameCount == 3 && !f0.frame.meta.hasAlpha &&
                    BufferMatchesMeta(f0),
                "anim-apng-indexed/frame-0-meta", FrameSummary(f0));
        if (f0.ok) ExpectPx(h, f0.frame, 40, 20, {40, 40, 220, 255}, 0, "anim-apng-indexed/frame-0/red");
        const DecodeOutcome f1 = decodeFile(FrameOpt(path, DecodeQuality::Detail, 1));
        h.Check(f1.ok && f1.frame.meta.frameIndex == 1 && f1.frame.meta.frameDurationMs == 50 && !f1.frame.meta.hasAlpha &&
                    BufferMatchesMeta(f1),
                "anim-apng-indexed/frame-1-meta", FrameSummary(f1));
        if (f1.ok) {
            ExpectPx(h, f1.frame, 17, 13, {40, 40, 220, 255}, 0, "anim-apng-indexed/frame-1/tRNS-hole-shows-red (PLTE/tRNS kept)");
            ExpectPx(h, f1.frame, 40, 20, {70, 180, 40, 255}, 0, "anim-apng-indexed/frame-1/green-rect");
            ExpectPx(h, f1.frame, 0, 0, {40, 40, 220, 255}, 0, "anim-apng-indexed/frame-1/red-corner");
        }
        const DecodeOutcome f2 = decodeFile(FrameOpt(path, DecodeQuality::Detail, 2));
        h.Check(f2.ok && f2.frame.meta.frameIndex == 2 && f2.frame.meta.frameDurationMs == 150 && !f2.frame.meta.hasAlpha,
                "anim-apng-indexed/frame-2-meta", FrameSummary(f2));
        if (f2.ok) {
            ExpectPx(h, f2.frame, 40, 30, {210, 70, 40, 255}, 0, "anim-apng-indexed/frame-2/blue-rect");
            ExpectPx(h, f2.frame, 17, 13, {40, 40, 220, 255}, 0, "anim-apng-indexed/frame-2/red-hole-persists");
            ExpectPx(h, f2.frame, 20, 14, {40, 40, 220, 255}, 0, "anim-apng-indexed/frame-2/red-inside-hole");
        }
    }
}

void TestAnimationErrors(Harness& h, const std::wstring& dir) {
    std::cout << "\n== M4 animation errors: truncated/broken containers ==\n";
    for (const wchar_t* name : {L"truncated_anim_gif.gif", L"truncated_anim_webp.webp", L"truncated_anim_apng.png",
                                L"bad_apng_frames.png", L"bad_webp_noanim.webp"}) {
        const DecodeOutcome o = decodeFile(FrameOpt(Fix(dir, name), DecodeQuality::Detail, 0));
        h.Check(!o.ok && (o.error.code == ViewerError::Code::DecodeFailed ||
                          o.error.code == ViewerError::Code::UnsupportedFormat) &&
                    NoPixels(o) && !o.error.message.empty() && !o.error.title.empty(),
                std::string("m4-anim-errors/") + Narrow(name) + " -> error-no-pixels", FrameSummary(o));
        const DecodeOutcome o2 = decodeFile(FrameOpt(Fix(dir, name), DecodeQuality::Fit, kDefaultImageFrame));
        h.Check(!o2.ok && NoPixels(o2), std::string("m4-anim-errors/") + Narrow(name) + " kDefaultImageFrame -> error-no-pixels",
                FrameSummary(o2));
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
    TestStaticFormats(h, fixtures);
    TestStaticErrors(h, fixtures);
    TestAnimationProbe(h, fixtures);
    TestGifAnimation(h, fixtures);
    TestWebpAnimation(h, fixtures);
    TestApngAnimation(h, fixtures);
    TestAnimationErrors(h, fixtures);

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
