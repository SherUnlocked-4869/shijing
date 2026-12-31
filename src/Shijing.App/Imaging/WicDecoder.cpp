// 拾景 WIC 解码器实现（仅使用 Windows 自带 WIC / COM，不使用 WinRT）。
//
// 实现要点 / 取舍：
//  * 格式识别（probeFormat）只读文件头（最多 512 字节），按内容嗅探；未知内容返回 Other。
//  * 方向：优先用 WIC 元数据查询（JPEG 的 /app1/ifd/{ushort=274}、/ifd/{ushort=274}，
//    PNG 的 /eXIf/ifd/{ushort=274} 等），失败再用自带的 EXIF/TIFF 解析（JPEG APP1、PNG eXIf、
//    TIFF IFD0、WebP EXIF）。始终对解码器返回的原始帧应用变换，不依赖解码器自动转正。
//  * 方向变换用两级 IWICBitmapFlipRotator：先纯旋转、再水平镜像。EXIF 1..8 映射到
//    (旋转 0/90/180/270, 是否镜像) 两张表，规避组合 enum 的先后顺序歧义。
//  * 输出统一为 32bppPBGRA（由 WIC FormatConverter 完成预乘）。
//  * Fit：先尝试 IWICBitmapSourceTransform::GetClosestSize + CopyPixels，让 JPEG 解码器做
//    DCT 缩放（快路径；结果仍是原始方向，随后 FormatConverter → 缩放 → FlipRotator）。
//    快路径不适用（解码器没有更小尺寸 / 中间缓冲超限 / 任一步失败）时退回可靠管线：
//      - 源不含 alpha 且需要缩放：Scaler(原生格式) → FlipRotator → FormatConverter；
//      - 源含 alpha 或上面失败：FormatConverter(PBGRA，先预乘) → FlipRotator → Scaler
//        （保证半透明边缘不会被当成直通 alpha 错误插值）。
//  * 预乘 alpha 源的缩放用 WICBitmapInterpolationModeLinear（凸组合保持 RGB<=A）；
//    无 alpha 源才用 HighQualityCubic（失败回退 Fant）。
//  * 容器完整性：JPEG 顺序解析标记直到真正的 EOI；PNG 逐块检查边界并要求完整 IEND
//    （CRC 不单独校验，交给 WIC）；其它容器依赖 WIC。完整性校验在 WIC 解码前进行。
//  * 所有像素尺寸都经过受检乘法与上限检查；预算内的 Detail 才按原图分配。
//  * DecodeQuality::Preview 按 Fit 语义处理，结果 quality 报 Fit（接口只定义了 Fit/Detail 语义）。

#if defined(__has_include)
#  if __has_include("pch.h")
#    include "pch.h" // App 工程中必须是第一个 include，以满足 PrecompiledHeader=Use
#  endif
#endif

#include "WicDecoder.h"
#include "AnimationDecoder.h"

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

// ===========================================================================
// 动画容器解析实现（GIF / 动画 WebP / APNG）。纯容器解析，不依赖 WIC。
// 说明：解析器与 WIC 解码/合成放在同一翻译单元（PrecompiledHeader=NotUsing），
// 这样 App 工程的 **\*.cpp + /Yu pch.h 不会误编译一个新 .cpp。
// ===========================================================================
namespace shijing::imaging::detail {
namespace {

ViewerError Bad(const std::wstring& message) {
    ViewerError e;
    e.code = ViewerError::Code::DecodeFailed;
    e.title = L"图片解码失败";
    e.message = message;
    return e;
}

std::wstring Number(std::uint64_t v) { return std::to_wstring(v); }

// ---------------------------------------------------------------------------
// 小端/大端读取（带边界检查的 offset 只读视图）
// ---------------------------------------------------------------------------
struct View {
    const ReadAt& read;
    std::uint64_t size;

    bool Bytes(std::uint64_t off, void* dst, std::size_t n) const {
        if (off > size || n > size - off) return false;
        return read(off, dst, n);
    }
    bool U8(std::uint64_t off, std::uint8_t& v) const {
        if (off >= size) return false;
        return read(off, &v, 1);
    }
    bool U16LE(std::uint64_t off, std::uint16_t& v) const {
        std::uint8_t b[2];
        if (!Bytes(off, b, 2)) return false;
        v = static_cast<std::uint16_t>(b[0] | (static_cast<std::uint16_t>(b[1]) << 8));
        return true;
    }
    bool U24LE(std::uint64_t off, std::uint32_t& v) const {
        std::uint8_t b[3];
        if (!Bytes(off, b, 3)) return false;
        v = static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) |
            (static_cast<std::uint32_t>(b[2]) << 16);
        return true;
    }
    bool U32LE(std::uint64_t off, std::uint32_t& v) const {
        std::uint8_t b[4];
        if (!Bytes(off, b, 4)) return false;
        v = static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) |
            (static_cast<std::uint32_t>(b[2]) << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
        return true;
    }
    bool U32BE(std::uint64_t off, std::uint32_t& v) const {
        std::uint8_t b[4];
        if (!Bytes(off, b, 4)) return false;
        v = (static_cast<std::uint32_t>(b[0]) << 24) | (static_cast<std::uint32_t>(b[1]) << 16) |
            (static_cast<std::uint32_t>(b[2]) << 8) | static_cast<std::uint32_t>(b[3]);
        return true;
    }
};

bool IsFourCC(const std::uint8_t* p, const char* cc) { return std::memcmp(p, cc, 4) == 0; }

// 跳过一个 GIF 数据子块序列（size 字节 + 数据 ... 以 0 长度结束）。
// 返回值：是否结构完整；total 为载荷字节总数（不含长度字节）。
bool SkipGifSubBlocks(const View& v, std::uint64_t& pos, std::uint64_t* total = nullptr) {
    std::uint64_t sum = 0;
    for (;;) {
        std::uint8_t n = 0;
        if (!v.U8(pos, n)) return false;
        ++pos;
        if (n == 0) break;
        if (pos > v.size || n > v.size - pos) return false;
        pos += n;
        sum += n;
    }
    if (total) *total = sum;
    return true;
}

} // namespace

// ===========================================================================
// GIF
// ===========================================================================
bool ParseGif(const ReadAt& read, std::uint64_t fileSize, GifInfo& out, ViewerError& error) {
    out = GifInfo{};
    const View v{read, fileSize};
    std::uint8_t hdr[6];
    if (!v.Bytes(0, hdr, 6) || (std::memcmp(hdr, "GIF87a", 6) != 0 && std::memcmp(hdr, "GIF89a", 6) != 0)) {
        error = Bad(L"GIF 文件头无效。");
        return false;
    }
    std::uint8_t lsd[7];
    if (!v.Bytes(6, lsd, 7)) {
        error = Bad(L"GIF 文件不完整（逻辑屏幕描述符被截断）。");
        return false;
    }
    out.width = static_cast<std::uint32_t>(lsd[0] | (static_cast<std::uint16_t>(lsd[1]) << 8));
    out.height = static_cast<std::uint32_t>(lsd[2] | (static_cast<std::uint16_t>(lsd[3]) << 8));
    if (out.width == 0 || out.height == 0) {
        error = Bad(L"GIF 画布尺寸无效（宽或高为 0）。");
        return false;
    }
    const std::uint8_t packed = lsd[4];
    std::uint64_t pos = 13;
    if (packed & 0x80) {
        const std::uint64_t gctBytes = 3ull * (1ull << ((packed & 7) + 1));
        if (gctBytes > fileSize - pos) {
            error = Bad(L"GIF 文件不完整（全局调色板被截断）。");
            return false;
        }
        pos += gctBytes;
    }

    bool hasGce = false;
    std::uint32_t gceDelay = 0;
    std::uint8_t gceDisposal = 0;
    bool gceTransparent = false;
    bool sawTrailer = false;

    for (;;) {
        std::uint8_t introducer = 0;
        if (!v.U8(pos, introducer)) break; // 没有 trailer：截断
        ++pos;
        if (introducer == 0x3B) {
            sawTrailer = true;
            break;
        }
        if (introducer == 0x00) continue; // 容忍填充字节
        if (introducer == 0x21) {
            std::uint8_t label = 0;
            if (!v.U8(pos, label)) break;
            ++pos;
            if (label == 0xF9) {
                // 图形控制扩展：块大小必须为 4，随后是 terminator 0。
                std::uint8_t block[5];
                if (!v.Bytes(pos, block, 5) || block[0] != 4 || block[4] != 0) {
                    error = Bad(L"GIF 图形控制扩展已损坏。");
                    return false;
                }
                pos += 5;
                const std::uint8_t gcePacked = block[1];
                gceDisposal = static_cast<std::uint8_t>((gcePacked >> 2) & 0x07);
                if (gceDisposal > 3) gceDisposal = 0; // 4..7 保留，按不处置处理
                gceTransparent = (gcePacked & 0x01) != 0;
                gceDelay = static_cast<std::uint32_t>(block[2] | (static_cast<std::uint16_t>(block[3]) << 8));
                hasGce = true;
            } else if (label == 0xFF) {
                // 应用扩展：block size + 标识；NETSCAPE2.0/ANIMEXTS1.0 携带循环次数。
                std::uint8_t n = 0;
                if (!v.U8(pos, n)) break;
                ++pos;
                std::uint8_t app[11] = {};
                const bool isApp = (n == 11 && v.Bytes(pos, app, 11));
                if (n > fileSize - pos) break;
                pos += n;
                const bool netscape = isApp && (std::memcmp(app, "NETSCAPE2.0", 11) == 0 ||
                                                std::memcmp(app, "ANIMEXTS1.0", 11) == 0);
                // 应用扩展的子块序列。
                for (;;) {
                    std::uint8_t s = 0;
                    if (!v.U8(pos, s)) {
                        error = Bad(L"GIF 文件不完整（应用扩展被截断）。");
                        return false;
                    }
                    ++pos;
                    if (s == 0) break;
                    if (s > fileSize - pos) {
                        error = Bad(L"GIF 文件不完整（应用扩展被截断）。");
                        return false;
                    }
                    if (netscape && s >= 3 && !out.hasLoop) {
                        std::uint8_t d[3];
                        if (v.Bytes(pos, d, 3) && d[0] == 1) {
                            out.hasLoop = true;
                            out.loopRaw = static_cast<std::uint32_t>(d[1] | (static_cast<std::uint16_t>(d[2]) << 8));
                        }
                    }
                    pos += s;
                }
            } else {
                if (!SkipGifSubBlocks(v, pos)) {
                    error = Bad(L"GIF 文件不完整（扩展块被截断）。");
                    return false;
                }
            }
            continue;
        }
        if (introducer == 0x2C) {
            std::uint8_t d[9];
            if (!v.Bytes(pos, d, 9)) {
                error = Bad(L"GIF 文件不完整（图像描述符被截断）。");
                return false;
            }
            pos += 9;
            GifFrameInfo f;
            f.left = static_cast<std::uint32_t>(d[0] | (static_cast<std::uint16_t>(d[1]) << 8));
            f.top = static_cast<std::uint32_t>(d[2] | (static_cast<std::uint16_t>(d[3]) << 8));
            f.width = static_cast<std::uint32_t>(d[4] | (static_cast<std::uint16_t>(d[5]) << 8));
            f.height = static_cast<std::uint32_t>(d[6] | (static_cast<std::uint16_t>(d[7]) << 8));
            if (f.width == 0 || f.height == 0) {
                error = Bad(L"GIF 图像帧尺寸无效（宽或高为 0）。");
                return false;
            }
            const std::uint8_t ipacked = d[8];
            if (ipacked & 0x80) {
                const std::uint64_t lctBytes = 3ull * (1ull << ((ipacked & 7) + 1));
                if (lctBytes > fileSize - pos) {
                    error = Bad(L"GIF 文件不完整（局部调色板被截断）。");
                    return false;
                }
                pos += lctBytes;
            }
            std::uint8_t minCode = 0;
            if (!v.U8(pos, minCode) || minCode < 2 || minCode > 11) {
                error = Bad(L"GIF 图像数据缺少有效的 LZW 最小码长。");
                return false;
            }
            ++pos;
            if (!SkipGifSubBlocks(v, pos)) {
                error = Bad(L"GIF 文件不完整（图像数据被截断）。");
                return false;
            }
            f.delayCs = hasGce ? gceDelay : 0;
            f.disposal = hasGce ? gceDisposal : 0;
            f.transparent = hasGce && gceTransparent;
            out.anyTransparent = out.anyTransparent || f.transparent;
            out.frames.push_back(f);
            hasGce = false;
            gceDelay = 0;
            gceDisposal = 0;
            gceTransparent = false;
            continue;
        }
        error = Bad(L"GIF 数据块结构无效。");
        return false;
    }
    if (!sawTrailer) {
        error = Bad(L"GIF 文件不完整（缺少结束标记 0x3B，或数据被截断）。");
        return false;
    }
    if (out.frames.empty()) {
        error = Bad(L"GIF 文件不包含任何图像帧。");
        return false;
    }
    return true;
}

// ===========================================================================
// WebP (RIFF)
// ===========================================================================
bool ParseWebp(const ReadAt& read, std::uint64_t fileSize, WebpInfo& out, ViewerError& error) {
    out = WebpInfo{};
    const View v{read, fileSize};
    std::uint8_t hdr[12];
    if (!v.Bytes(0, hdr, 12) || !IsFourCC(hdr, "RIFF") || !IsFourCC(hdr + 8, "WEBP")) {
        error = Bad(L"WebP 文件头无效。");
        return false;
    }
    std::uint32_t riffSize = 0;
    v.U32LE(4, riffSize);
    if (static_cast<std::uint64_t>(riffSize) + 8 > fileSize) {
        error = Bad(L"WebP 文件不完整（RIFF 声明长度超出文件大小）。");
        return false;
    }
    const std::uint64_t end = 8ull + riffSize;
    if (end < 12) {
        error = Bad(L"WebP 文件头已损坏。");
        return false;
    }

    bool hasVP8X = false;
    bool hasAnim = false;
    bool hasAnmf = false;
    bool sawBitstream = false;
    std::uint64_t pos = 12;
    while (pos + 8 <= end) {
        std::uint8_t ch[8];
        if (!v.Bytes(pos, ch, 8)) {
            error = Bad(L"WebP 文件不完整（块头被截断）。");
            return false;
        }
        std::uint32_t csize = 0;
        v.U32LE(pos + 4, csize);
        const std::uint64_t data = pos + 8;
        if (csize > end - data) {
            error = Bad(L"WebP 文件不完整（块数据超出文件范围）。");
            return false;
        }
        if (IsFourCC(ch, "VP8X")) {
            if (csize < 10) {
                error = Bad(L"WebP VP8X 块已损坏。");
                return false;
            }
            std::uint8_t d[10];
            v.Bytes(data, d, 10);
            hasVP8X = true;
            out.hasAlphaFlag = (d[0] & 0x10) != 0;
            std::uint32_t w24 = 0, h24 = 0;
            v.U24LE(data + 4, w24);
            v.U24LE(data + 7, h24);
            out.canvasWidth = w24 + 1;
            out.canvasHeight = h24 + 1;
        } else if (IsFourCC(ch, "ANIM")) {
            if (csize < 6) {
                error = Bad(L"WebP ANIM 块已损坏。");
                return false;
            }
            std::uint16_t loop = 0;
            v.U16LE(data + 4, loop);
            hasAnim = true;
            out.loopRaw = loop;
        } else if (IsFourCC(ch, "ANMF")) {
            if (csize < 16) {
                error = Bad(L"WebP ANMF 块已损坏。");
                return false;
            }
            std::uint8_t d[16];
            v.Bytes(data, d, 16);
            if (!hasVP8X || out.canvasWidth == 0 || out.canvasHeight == 0) {
                error = Bad(L"WebP ANMF 块出现在 VP8X 画布信息之前。");
                return false;
            }
            std::uint32_t x = 0, y = 0, w = 0, h = 0, dur = 0;
            v.U24LE(data + 0, x);
            v.U24LE(data + 3, y);
            v.U24LE(data + 6, w);
            v.U24LE(data + 9, h);
            v.U24LE(data + 12, dur);
            WebpFrameInfo f;
            f.x = x * 2;
            f.y = y * 2;
            f.width = w + 1;
            f.height = h + 1;
            f.durationMs = dur;
            f.blend = (d[15] & 0x01) == 0;
            f.disposeToBackground = (d[15] & 0x02) != 0;
            f.dataOffset = data + 16;
            f.dataSize = csize - 16;
            if (f.x > out.canvasWidth || f.width > out.canvasWidth - f.x || f.y > out.canvasHeight ||
                f.height > out.canvasHeight - f.y) {
                error = Bad(L"WebP ANMF 帧矩形超出画布。");
                return false;
            }
            // 校验帧数据由完整的子块组成，且至少包含 VP8/VP8L 码流。
            {
                std::uint64_t p = 0;
                bool bitstream = false;
                while (p + 8 <= f.dataSize) {
                    std::uint8_t sub[8];
                    if (!v.Bytes(f.dataOffset + p, sub, 8)) {
                        error = Bad(L"WebP ANMF 帧数据被截断。");
                        return false;
                    }
                    std::uint32_t ssize = 0;
                    v.U32LE(f.dataOffset + p + 4, ssize);
                    const std::uint64_t payload = p + 8;
                    if (ssize > f.dataSize - payload) {
                        error = Bad(L"WebP ANMF 帧数据子块越界。");
                        return false;
                    }
                    if (IsFourCC(sub, "VP8 ") || IsFourCC(sub, "VP8L")) bitstream = true;
                    p = payload + ssize + (ssize & 1u);
                }
                if (!bitstream) {
                    error = Bad(L"WebP ANMF 帧缺少 VP8/VP8L 图像数据。");
                    return false;
                }
            }
            hasAnmf = true;
            out.frames.push_back(f);
        } else if (IsFourCC(ch, "VP8 ") || IsFourCC(ch, "VP8L")) {
            sawBitstream = true;
        }
        pos = data + csize;
        if (csize & 1u) {
            if (pos < end) ++pos; // 奇数块后有 1 字节填充
        }
    }

    if (hasAnmf || hasAnim) {
        if (!hasVP8X) {
            error = Bad(L"WebP 动画缺少 VP8X 画布信息。");
            return false;
        }
        if (!hasAnim) {
            error = Bad(L"WebP 动画缺少 ANIM 块。");
            return false;
        }
        if (out.frames.empty()) {
            error = Bad(L"WebP 动画不包含任何 ANMF 帧。");
            return false;
        }
        out.animated = true;
    } else if (!hasVP8X && !sawBitstream) {
        error = Bad(L"WebP 文件不包含图像数据。");
        return false;
    }
    return true;
}

// ===========================================================================
// APNG (PNG chunks)
// ===========================================================================
namespace {

struct PngChunkHead {
    std::uint32_t len = 0;
    std::uint8_t type[4] = {};
    std::uint64_t dataOff = 0; // 数据起始（文件偏移）
    std::uint64_t nextOff = 0; // 下一块起始
};

bool ReadPngChunk(const View& v, std::uint64_t pos, PngChunkHead& c) {
    if (pos > v.size || v.size - pos < 8) return false;
    std::uint8_t h[8];
    if (!v.Bytes(pos, h, 8)) return false;
    c.len = (static_cast<std::uint32_t>(h[0]) << 24) | (static_cast<std::uint32_t>(h[1]) << 16) |
            (static_cast<std::uint32_t>(h[2]) << 8) | static_cast<std::uint32_t>(h[3]);
    std::memcpy(c.type, h + 4, 4);
    if (c.len > 0x7FFFFFFFu) return false;
    c.dataOff = pos + 8;
    const std::uint64_t total = static_cast<std::uint64_t>(c.len) + 12; // len+type+data+crc
    if (total > v.size - pos) return false;
    c.nextOff = pos + total;
    return true;
}

bool PrefixTypeWanted(const std::uint8_t* type) {
    return IsFourCC(type, "PLTE") || IsFourCC(type, "tRNS") || IsFourCC(type, "gAMA") ||
           IsFourCC(type, "cHRM") || IsFourCC(type, "sRGB") || IsFourCC(type, "iCCP") ||
           IsFourCC(type, "sBIT");
}

} // namespace

bool ParsePngAnimation(const ReadAt& read, std::uint64_t fileSize, bool collectData, ApngInfo& out,
                       ViewerError& error) {
    out = ApngInfo{};
    const View v{read, fileSize};
    static const std::uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    std::uint8_t sig[8];
    if (!v.Bytes(0, sig, 8) || std::memcmp(sig, kSig, 8) != 0) {
        error = Bad(L"PNG 文件头无效。");
        return false;
    }

    bool sawIhdr = false;
    bool sawIdat = false;
    bool sawIend = false;
    bool firstFctlBeforeIdat = false;
    bool anyFctl = false;
    std::int64_t expectedSeq = 0;
    std::uint32_t declaredFrames = 0;

    std::uint64_t pos = 8;
    for (;;) {
        if (pos == fileSize) break; // 没有 IEND → 截断
        PngChunkHead c;
        if (!ReadPngChunk(v, pos, c)) {
            error = Bad(L"PNG 文件不完整或已损坏（数据块越界）。");
            return false;
        }
        const std::uint8_t* t = c.type;
        if (IsFourCC(t, "IHDR")) {
            if (sawIhdr || pos != 8 || c.len != 13) {
                error = Bad(L"PNG IHDR 块无效。");
                return false;
            }
            std::uint8_t d[13];
            if (!v.Bytes(c.dataOff, d, 13)) {
                error = Bad(L"PNG 文件不完整（IHDR 被截断）。");
                return false;
            }
            out.ihdr.assign(d, d + 13);
            out.canvasWidth = (static_cast<std::uint32_t>(d[0]) << 24) | (static_cast<std::uint32_t>(d[1]) << 16) |
                              (static_cast<std::uint32_t>(d[2]) << 8) | static_cast<std::uint32_t>(d[3]);
            out.canvasHeight = (static_cast<std::uint32_t>(d[4]) << 24) | (static_cast<std::uint32_t>(d[5]) << 16) |
                               (static_cast<std::uint32_t>(d[6]) << 8) | static_cast<std::uint32_t>(d[7]);
            if (out.canvasWidth == 0 || out.canvasHeight == 0) {
                error = Bad(L"PNG 画布尺寸无效（宽或高为 0）。");
                return false;
            }
            sawIhdr = true;
        } else if (!sawIhdr) {
            error = Bad(L"PNG 首个数据块不是 IHDR。");
            return false;
        } else if (IsFourCC(t, "acTL")) {
            if (sawIdat || out.hasAcTL || c.len != 8) {
                error = Bad(L"PNG acTL 块位置或长度无效。");
                return false;
            }
            std::uint32_t d[2];
            if (!v.U32BE(c.dataOff, d[0]) || !v.U32BE(c.dataOff + 4, d[1])) {
                error = Bad(L"PNG 文件不完整（acTL 被截断）。");
                return false;
            }
            out.hasAcTL = true;
            declaredFrames = d[0];
            out.numPlays = d[1];
            if (declaredFrames == 0) {
                error = Bad(L"APNG acTL 声明的帧数为 0。");
                return false;
            }
        } else if (IsFourCC(t, "fcTL")) {
            if (!out.hasAcTL) {
                error = Bad(L"APNG fcTL 块出现在 acTL 之前。");
                return false;
            }
            if (c.len != 26) {
                error = Bad(L"APNG fcTL 块长度无效。");
                return false;
            }
            std::uint8_t d[26];
            if (!v.Bytes(c.dataOff, d, 26)) {
                error = Bad(L"PNG 文件不完整（fcTL 被截断）。");
                return false;
            }
            const auto be32 = [&](int off) {
                return (static_cast<std::uint32_t>(d[off]) << 24) | (static_cast<std::uint32_t>(d[off + 1]) << 16) |
                       (static_cast<std::uint32_t>(d[off + 2]) << 8) | static_cast<std::uint32_t>(d[off + 3]);
            };
            const auto be16 = [&](int off) {
                return static_cast<std::uint32_t>(d[off] | (static_cast<std::uint16_t>(d[off + 1]) << 8));
            };
            const std::uint32_t seq = be32(0);
            if (static_cast<std::int64_t>(seq) != expectedSeq) {
                error = Bad(L"APNG fcTL/fdAT 序列号不连续。");
                return false;
            }
            ++expectedSeq;
            ApngFrameInfo f;
            f.width = be32(4);
            f.height = be32(8);
            f.x = be32(12);
            f.y = be32(16);
            f.delayNum = be16(20);
            f.delayDen = be16(22);
            f.disposeOp = d[24];
            f.blendOp = d[25];
            if (f.width == 0 || f.height == 0 || f.disposeOp > 2 || f.blendOp > 1) {
                error = Bad(L"APNG fcTL 帧参数无效。");
                return false;
            }
            if (f.x > out.canvasWidth || f.width > out.canvasWidth - f.x || f.y > out.canvasHeight ||
                f.height > out.canvasHeight - f.y) {
                error = Bad(L"APNG 帧矩形超出画布。");
                return false;
            }
            if (!sawIdat && !anyFctl) firstFctlBeforeIdat = true;
            if (!sawIdat) f.isDefaultImage = true;
            anyFctl = true;
            out.frames.push_back(std::move(f));
        } else if (IsFourCC(t, "IDAT")) {
            if (!sawIdat) {
                sawIdat = true;
                if (out.hasAcTL && firstFctlBeforeIdat && !out.frames.empty()) {
                    out.frames[0].isDefaultImage = true;
                }
            }
            if (collectData && out.hasAcTL && firstFctlBeforeIdat && !out.frames.empty() &&
                out.frames[0].isDefaultImage) {
                const std::size_t old = out.frames[0].data.size();
                if (c.len > 0x7FFFFFFFu - old) {
                    error = Bad(L"APNG 帧数据过大。");
                    return false;
                }
                out.frames[0].data.resize(old + c.len);
                if (c.len > 0 && !v.Bytes(c.dataOff, out.frames[0].data.data() + old, c.len)) {
                    error = Bad(L"PNG 文件不完整（IDAT 被截断）。");
                    return false;
                }
            }
        } else if (IsFourCC(t, "fdAT")) {
            if (!out.hasAcTL || !sawIdat) {
                error = Bad(L"APNG fdAT 块位置无效（缺少 acTL 或 IDAT）。");
                return false;
            }
            if (c.len < 4 || out.frames.empty()) {
                error = Bad(L"APNG fdAT 块无效（缺少序列号或对应的 fcTL）。");
                return false;
            }
            std::uint32_t seq = 0;
            if (!v.U32BE(c.dataOff, seq)) {
                error = Bad(L"PNG 文件不完整（fdAT 被截断）。");
                return false;
            }
            if (static_cast<std::int64_t>(seq) != expectedSeq) {
                error = Bad(L"APNG fcTL/fdAT 序列号不连续。");
                return false;
            }
            ++expectedSeq;
            if (collectData) {
                auto& data = out.frames.back().data;
                const std::size_t add = c.len - 4;
                const std::size_t old = data.size();
                if (add > 0x7FFFFFFFu - old) {
                    error = Bad(L"APNG 帧数据过大。");
                    return false;
                }
                data.resize(old + add);
                if (add > 0 && !v.Bytes(c.dataOff + 4, data.data() + old, add)) {
                    error = Bad(L"PNG 文件不完整（fdAT 被截断）。");
                    return false;
                }
            }
        } else if (IsFourCC(t, "IEND")) {
            if (c.len != 0) {
                error = Bad(L"PNG IEND 块长度无效。");
                return false;
            }
            sawIend = true;
            break;
        } else if (!sawIdat && PrefixTypeWanted(t)) {
            if (IsFourCC(t, "tRNS")) out.hasTrns = true;
            const std::size_t whole = static_cast<std::size_t>(c.len) + 12;
            std::vector<std::uint8_t> raw(whole);
            if (!v.Bytes(pos, raw.data(), whole)) {
                error = Bad(L"PNG 文件不完整（辅助块被截断）。");
                return false;
            }
            out.prefixChunks.push_back(std::move(raw));
        }
        pos = c.nextOff;
    }

    if (!sawIhdr) {
        error = Bad(L"PNG 缺少 IHDR 块。");
        return false;
    }
    if (!sawIend) {
        error = Bad(L"PNG 文件不完整或已损坏（缺少完整的 IEND 数据块）。");
        return false;
    }
    if (!out.hasAcTL) return true; // 普通 PNG

    if (!anyFctl || out.frames.empty()) {
        error = Bad(L"APNG 声明了 acTL 但没有 fcTL 帧。");
        return false;
    }
    if (declaredFrames != out.frames.size()) {
        error = Bad(L"APNG 的 acTL 声明帧数与实际 fcTL 帧数不一致。");
        return false;
    }
    out.defaultImageParticipates = firstFctlBeforeIdat;
    if (firstFctlBeforeIdat) {
        const ApngFrameInfo& f0 = out.frames[0];
        if (!f0.isDefaultImage || f0.width != out.canvasWidth || f0.height != out.canvasHeight || f0.x != 0 ||
            f0.y != 0) {
            error = Bad(L"APNG 默认图参与动画时，首帧必须覆盖整个画布。");
            return false;
        }
    }
    if (collectData) {
        for (std::size_t i = 0; i < out.frames.size(); ++i) {
            if (out.frames[i].data.empty()) {
                error = Bad(L"APNG 第 " + Number(i) + L" 帧缺少图像数据。");
                return false;
            }
        }
    }
    out.animated = true;
    return true;
}

} // namespace shijing::imaging::detail

namespace shijing::imaging {
namespace {

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

constexpr std::uint32_t kMaxSourceDimension = 1u << 20; // 1,048,576 像素/边
constexpr std::uint64_t kMaxIntermediatePixels = 64'000'000;
constexpr std::uint64_t kMaxIntermediateBytes = 512ull * 1024 * 1024;
constexpr std::size_t kReadChunk = 64 * 1024;
constexpr std::size_t kHeadBytes = 512;
constexpr std::size_t kMaxPngExifChunk = 1u << 20;

double MsBetween(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

// ---- 错误 -----------------------------------------------------------------

ViewerError MakeError(ViewerError::Code code, const wchar_t* title, std::wstring message) {
    ViewerError e;
    e.code = code;
    e.title = title;
    e.message = std::move(message);
    return e;
}

ViewerError CancelledError() {
    return MakeError(ViewerError::Code::Unknown, L"已取消", L"已取消");
}

ViewerError OutOfMemoryError() {
    return MakeError(ViewerError::Code::OutOfMemory, L"内存不足",
                     L"内存不足，无法完成图片解码。请关闭其他程序后重试，或改用更小的预览尺寸。");
}

ViewerError::Code CodeFromWin32(DWORD err) {
    switch (err) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_NAME:
        case ERROR_BAD_PATHNAME:
        case ERROR_INVALID_DRIVE:
            return ViewerError::Code::NotFound;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            return ViewerError::Code::AccessDenied;
        case ERROR_NOT_READY:
        case ERROR_DEV_NOT_EXIST:
        case ERROR_BAD_NETPATH:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_HOST_UNREACHABLE:
        case ERROR_NETNAME_DELETED:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_DEVICE_NOT_CONNECTED:
        case ERROR_REM_NOT_LIST:
        case ERROR_BAD_NET_RESP:
            return ViewerError::Code::Offline;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:
            return ViewerError::Code::OutOfMemory;
        case ERROR_CRC:
        case ERROR_IO_DEVICE:
            return ViewerError::Code::DecodeFailed;
        default:
            return ViewerError::Code::Unknown;
    }
}

std::wstring Win32Detail(DWORD err) {
    return L"（系统错误码 " + std::to_wstring(static_cast<unsigned long>(err)) + L"）";
}

ViewerError OpenError(DWORD err, const std::wstring& path) {
    switch (CodeFromWin32(err)) {
        case ViewerError::Code::NotFound:
            return MakeError(ViewerError::Code::NotFound, L"无法打开文件",
                             L"找不到文件：" + path + L"。请确认文件是否已被移动或删除。");
        case ViewerError::Code::AccessDenied:
            return MakeError(ViewerError::Code::AccessDenied, L"无法打开文件",
                             L"没有权限读取该文件：" + path + L"。请检查文件权限，或文件是否被其他程序独占打开。");
        case ViewerError::Code::Offline:
            return MakeError(ViewerError::Code::Offline, L"无法打开文件",
                             L"文件所在的网络位置或设备当前不可用：" + path + L"。请检查连接后重试。");
        case ViewerError::Code::OutOfMemory:
            return OutOfMemoryError();
        default:
            return MakeError(ViewerError::Code::Unknown, L"无法打开文件",
                             L"无法打开文件：" + path + Win32Detail(err) + L"。");
    }
}

ViewerError ReadError(DWORD err, const std::wstring& path) {
    switch (CodeFromWin32(err)) {
        case ViewerError::Code::NotFound:
        case ViewerError::Code::AccessDenied:
        case ViewerError::Code::Offline:
        case ViewerError::Code::OutOfMemory:
            return OpenError(err, path);
        default:
            return MakeError(ViewerError::Code::DecodeFailed, L"读取文件失败",
                             L"读取文件内容失败，文件可能已损坏，或所在设备/网络位置不可用" + Win32Detail(err) + L"。");
    }
}

ViewerError ErrorFromHr(HRESULT hr, ImageFormat format) {
    if (hr == E_OUTOFMEMORY || hr == WINCODEC_ERR_INSUFFICIENTBUFFER) return OutOfMemoryError();
    if (hr == E_ACCESSDENIED) {
        return MakeError(ViewerError::Code::AccessDenied, L"无法访问文件", L"没有权限读取该文件。");
    }
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        const DWORD e = HRESULT_CODE(hr);
        switch (CodeFromWin32(e)) {
            case ViewerError::Code::NotFound:
                return MakeError(ViewerError::Code::NotFound, L"无法打开文件", L"找不到文件，或文件的路径无效。");
            case ViewerError::Code::AccessDenied:
                return MakeError(ViewerError::Code::AccessDenied, L"无法访问文件", L"没有权限读取该文件。");
            case ViewerError::Code::Offline:
                return MakeError(ViewerError::Code::Offline, L"设备不可用",
                                 L"文件所在的网络位置或设备当前不可用，请检查连接后重试。");
            case ViewerError::Code::OutOfMemory:
                return OutOfMemoryError();
            default:
                break;
        }
    }
    switch (hr) {
        case WINCODEC_ERR_COMPONENTNOTFOUND:
        case WINCODEC_ERR_COMPONENTINITIALIZEFAILURE:
            return MakeError(ViewerError::Code::UnsupportedFormat, L"不支持的图片格式",
                             std::wstring(L"系统中没有可用的 ") + formatDisplayName(format) +
                                 L" 解码组件，无法打开此文件。");
        case WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT:
        case WINCODEC_ERR_UNSUPPORTEDOPERATION:
        case WINCODEC_ERR_UNSUPPORTEDVERSION:
            return MakeError(ViewerError::Code::UnsupportedFormat, L"不支持的图片格式",
                             L"当前系统不支持该图片的编码方式，无法解码。");
        case WINCODEC_ERR_UNKNOWNIMAGEFORMAT:
        case WINCODEC_ERR_BADIMAGE:
        case WINCODEC_ERR_BADHEADER:
        case WINCODEC_ERR_FRAMEMISSING:
        case WINCODEC_ERR_UNEXPECTEDMETADATATYPE:
        case WINCODEC_ERR_VALUEOUTOFRANGE:
            return MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                             L"图片数据已损坏或不完整，无法解码。");
        case E_INVALIDARG:
            return MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                             L"图片数据或尺寸参数无效，无法解码。");
        case CO_E_NOTINITIALIZED:
            return MakeError(ViewerError::Code::Unknown, L"解码失败",
                             L"解码线程尚未初始化 COM，无法调用 Windows 图像组件。");
        default:
            break;
    }
    wchar_t hex[16] = {};
    swprintf_s(hex, L"%08X", static_cast<unsigned>(hr));
    return MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                     std::wstring(L"图片解码失败（错误 0x") + hex + L"）。");
}

// ---- 文件读取 -------------------------------------------------------------

class FileHandle {
public:
    FileHandle() = default;
    ~FileHandle() { Close(); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;

    bool Open(const std::wstring& path, DWORD* lastError) {
        Close();
        handle_ = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            if (lastError) *lastError = GetLastError();
            return false;
        }
        return true;
    }

    bool Size(std::uint64_t* out) const {
        LARGE_INTEGER li{};
        if (!GetFileSizeEx(handle_, &li) || li.QuadPart < 0) return false;
        *out = static_cast<std::uint64_t>(li.QuadPart);
        return true;
    }

    // 从 offset 读 bytes 字节到 dst；*got 为实际读到的字节数。返回是否读满。
    bool ReadAt(std::uint64_t offset, void* dst, std::size_t bytes, std::size_t* got) const {
        if (got) *got = 0;
        auto* out = static_cast<std::uint8_t*>(dst);
        std::size_t done = 0;
        while (done < bytes) {
            LARGE_INTEGER pos{};
            pos.QuadPart = static_cast<LONGLONG>(offset + done);
            if (!SetFilePointerEx(handle_, pos, nullptr, FILE_BEGIN)) break;
            const DWORD want = static_cast<DWORD>(std::min<std::size_t>(bytes - done, 1u << 20));
            DWORD now = 0;
            if (!ReadFile(handle_, out + done, want, &now, nullptr)) break;
            if (now == 0) break;
            done += now;
        }
        if (got) *got = done;
        return done == bytes;
    }

    bool ReadExact(std::uint64_t offset, void* dst, std::size_t bytes) const {
        std::size_t got = 0;
        return ReadAt(offset, dst, bytes, &got) && got == bytes;
    }

private:
    void Close() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

// 带 64KB 缓冲的顺序读取器（支持在文件大小范围内 seek，用于回退到标记起点）。
class SequentialReader {
public:
    SequentialReader(const FileHandle& file, std::uint64_t size)
        : file_(file), size_(size), buffer_(kReadChunk) {}

    std::uint64_t Position() const { return pos_; }
    bool Seek(std::uint64_t p) {
        if (p > size_) return false;
        pos_ = p;
        return true;
    }
    bool Skip(std::uint64_t n) {
        if (n > size_ - pos_) return false;
        pos_ += n;
        return true;
    }
    bool ReadByte(std::uint8_t& value) {
        if (pos_ >= size_) return false;
        if (!Buffered()) return false;
        value = buffer_[static_cast<std::size_t>(pos_ - bufStart_)];
        ++pos_;
        return true;
    }
    bool ReadExact(void* dst, std::size_t n) {
        auto* out = static_cast<std::uint8_t*>(dst);
        while (n > 0) {
            if (pos_ >= size_) return false;
            if (!Buffered()) return false;
            const std::size_t avail = static_cast<std::size_t>(bufStart_ + bufLen_ - pos_);
            const std::size_t take = std::min(avail, n);
            std::memcpy(out, buffer_.data() + static_cast<std::size_t>(pos_ - bufStart_), take);
            pos_ += take;
            out += take;
            n -= take;
        }
        return true;
    }

private:
    bool Buffered() {
        if (pos_ >= bufStart_ && pos_ < bufStart_ + bufLen_) return true;
        return Fill();
    }
    bool Fill() {
        bufStart_ = pos_;
        const std::uint64_t remain = size_ - pos_;
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(remain, kReadChunk));
        bufLen_ = 0;
        if (want == 0) return false;
        std::size_t got = 0;
        file_.ReadAt(pos_, buffer_.data(), want, &got);
        bufLen_ = got;
        return got != 0;
    }

    const FileHandle& file_;
    std::uint64_t size_ = 0;
    std::uint64_t pos_ = 0;
    std::uint64_t bufStart_ = 0;
    std::size_t bufLen_ = 0;
    std::vector<std::uint8_t> buffer_;
};

// ---- 容器嗅探 -------------------------------------------------------------

std::uint16_t Rd16(const std::uint8_t* p, bool little) {
    return little ? static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8))
                  : static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::uint32_t Rd32(const std::uint8_t* p, bool little) {
    if (little) {
        return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
               (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
    }
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

ImageFormat SniffFormat(const std::uint8_t* b, std::size_t n) {
    if (n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return ImageFormat::Jpeg;
    static const std::uint8_t kPng[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (n >= 8 && std::memcmp(b, kPng, 8) == 0) return ImageFormat::Png;
    if (n >= 2 && b[0] == 'B' && b[1] == 'M') return ImageFormat::Bmp;
    if (n >= 6 && (std::memcmp(b, "GIF87a", 6) == 0 || std::memcmp(b, "GIF89a", 6) == 0)) {
        return ImageFormat::Gif;
    }
    if (n >= 4 && ((b[0] == 'I' && b[1] == 'I' && b[2] == 0x2A && b[3] == 0x00) ||
                   (b[0] == 'M' && b[1] == 'M' && b[2] == 0x00 && b[3] == 0x2A))) {
        return ImageFormat::Tiff;
    }
    if (n >= 4 && b[0] == 0x00 && b[1] == 0x00 && b[2] == 0x01 && b[3] == 0x00) {
        return ImageFormat::Ico;
    }
    if (n >= 12 && std::memcmp(b, "RIFF", 4) == 0 && std::memcmp(b + 8, "WEBP", 4) == 0) {
        return ImageFormat::WebP;
    }
    if (n >= 12 && std::memcmp(b + 4, "ftyp", 4) == 0) {
        const auto brandIs = [&](std::size_t off, const char* s) {
            return off + 4 <= n && std::memcmp(b + off, s, 4) == 0;
        };
        bool avif = false;
        bool heif = false;
        const auto classify = [&](std::size_t off) {
            if (brandIs(off, "avif") || brandIs(off, "avis")) {
                avif = true;
                return;
            }
            if (brandIs(off, "heic") || brandIs(off, "heix") || brandIs(off, "hevc") ||
                brandIs(off, "hevx") || brandIs(off, "heim") || brandIs(off, "heis") ||
                brandIs(off, "hevm") || brandIs(off, "hevs") || brandIs(off, "mif1") ||
                brandIs(off, "msf1")) {
                heif = true;
            }
        };
        classify(8); // major brand
        const std::uint32_t boxSize = Rd32(b, false);
        std::size_t boxEnd = n;
        if (boxSize >= 16 && static_cast<std::size_t>(boxSize) < boxEnd) boxEnd = boxSize;
        for (std::size_t off = 16; off + 4 <= boxEnd; off += 4) classify(off); // compatible brands
        if (avif) return ImageFormat::Avif;
        if (heif) return ImageFormat::Heif;
        return ImageFormat::Other;
    }
    return ImageFormat::Other;
}

// ---- EXIF 方向解析 --------------------------------------------------------

int OrientationFromIfdEntries(const std::uint8_t* entries, std::size_t count, bool little) {
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t* e = entries + i * 12;
        const std::uint16_t tag = Rd16(e, little);
        if (tag != 0x0112) continue;
        const std::uint16_t type = Rd16(e + 2, little);
        if (type != 3) return 0; // SHORT
        const std::uint32_t cnt = Rd32(e + 4, little);
        if (cnt < 1) return 0;
        const std::uint16_t v = Rd16(e + 8, little);
        return (v >= 1 && v <= 8) ? static_cast<int>(v) : 0;
    }
    return 0;
}

// data 指向 TIFF 头（"II*\0" 或 "MM\0*"），可为完整文件或 eXIf 块内容。
int ParseTiffOrientation(const std::uint8_t* data, std::size_t n) {
    if (n < 8) return 0;
    bool little = false;
    if (data[0] == 'I' && data[1] == 'I') {
        little = true;
    } else if (data[0] == 'M' && data[1] == 'M') {
        little = false;
    } else {
        return 0;
    }
    if (Rd16(data + 2, little) != 42) return 0;
    const std::uint32_t ifd = Rd32(data + 4, little);
    const std::size_t base = static_cast<std::size_t>(ifd);
    if (base > n || n - base < 2) return 0;
    const std::uint16_t count = Rd16(data + base, little);
    const std::size_t avail = (n - base - 2) / 12;
    const std::size_t use = std::min<std::size_t>(count, avail);
    return OrientationFromIfdEntries(data + base + 2, use, little);
}

int ReadTiffOrientation(const FileHandle& file, std::uint64_t fileSize) {
    std::uint8_t head[8];
    if (fileSize < 8 || !file.ReadExact(0, head, 8)) return 0;
    bool little = false;
    if (head[0] == 'I' && head[1] == 'I') {
        little = true;
    } else if (head[0] == 'M' && head[1] == 'M') {
        little = false;
    } else {
        return 0;
    }
    if (Rd16(head + 2, little) != 42) return 0;
    const std::uint32_t ifd = Rd32(head + 4, little);
    if (static_cast<std::uint64_t>(ifd) + 2 > fileSize) return 0;
    std::uint8_t countBytes[2];
    if (!file.ReadExact(ifd, countBytes, 2)) return 0;
    const std::uint16_t count = Rd16(countBytes, little);
    const std::uint64_t need = 2 + static_cast<std::uint64_t>(count) * 12;
    if (need > 65536 || static_cast<std::uint64_t>(ifd) + need > fileSize) return 0;
    std::vector<std::uint8_t> entries(static_cast<std::size_t>(need));
    if (!file.ReadExact(ifd, entries.data(), entries.size())) return 0;
    return OrientationFromIfdEntries(entries.data() + 2, count, little);
}

struct JpegScan {
    bool ok = false;        // 结构解析成功
    bool hasEoi = false;    // 找到真正的 EOI 标记
    int orientation = 0;    // 0 表示未找到
};

JpegScan ScanJpeg(const FileHandle& file, std::uint64_t fileSize, bool requireEoi) {
    JpegScan res;
    if (fileSize < 4) return res;
    SequentialReader r(file, fileSize);
    std::uint8_t soi[2];
    if (!r.ReadExact(soi, 2) || soi[0] != 0xFF || soi[1] != 0xD8) return res;

    for (;;) {
        std::uint8_t b = 0;
        if (!r.ReadByte(b)) return res;
        if (b != 0xFF) return res; // 段间出现非标记字节：结构损坏
        do {
            if (!r.ReadByte(b)) return res;
        } while (b == 0xFF);
        const std::uint8_t marker = b;
        if (marker == 0xD9) {
            res.hasEoi = true;
            res.ok = true;
            return res;
        }
        if (marker == 0x00) return res;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue; // 独立标记
        std::uint8_t lenBytes[2];
        if (!r.ReadExact(lenBytes, 2)) return res;
        const std::uint16_t segLen =
            static_cast<std::uint16_t>((static_cast<std::uint16_t>(lenBytes[0]) << 8) | lenBytes[1]);
        if (segLen < 2) return res;
        const std::uint64_t payload = static_cast<std::uint64_t>(segLen - 2);

        if (marker == 0xE1 && payload > 0) {
            std::vector<std::uint8_t> seg(static_cast<std::size_t>(payload));
            if (!r.ReadExact(seg.data(), seg.size())) return res;
            if (seg.size() >= 6 && std::memcmp(seg.data(), "Exif\0\0", 6) == 0 && res.orientation == 0) {
                const int o = ParseTiffOrientation(seg.data() + 6, seg.size() - 6);
                if (o >= 1 && o <= 8) res.orientation = o;
            }
        } else if (marker == 0xDA) {
            if (!r.Skip(payload)) return res;
            if (!requireEoi) {
                res.ok = true;
                return res; // 读元数据时无需扫熵编码数据
            }
            for (;;) {
                std::uint8_t c = 0;
                if (!r.ReadByte(c)) return res; // 熵数据提前结束：截断
                if (c != 0xFF) continue;
                const std::uint64_t ffPos = r.Position() - 1;
                if (!r.ReadByte(c)) return res;
                while (c == 0xFF) {
                    if (!r.ReadByte(c)) return res;
                }
                if (c == 0x00) continue;                 // 字节填充
                if (c >= 0xD0 && c <= 0xD7) continue;    // RST
                if (c == 0xD9) {
                    res.hasEoi = true;
                    res.ok = true;
                    return res;
                }
                // 其它标记（渐进式 JPEG 的后续扫描/DHT 等）：退回标记起点交给外层解析。
                if (!r.Seek(ffPos)) return res;
                break;
            }
        } else {
            if (!r.Skip(payload)) return res;
        }
    }
}

int ReadWebpOrientation(const FileHandle& file, std::uint64_t fileSize) {
    if (fileSize < 12) return 0;
    std::uint8_t head[12];
    if (!file.ReadExact(0, head, 12)) return 0;
    if (std::memcmp(head, "RIFF", 4) != 0 || std::memcmp(head + 8, "WEBP", 4) != 0) return 0;
    const std::uint64_t end = std::min<std::uint64_t>(fileSize, 8ull + Rd32(head + 4, true));
    SequentialReader r(file, fileSize);
    std::uint64_t pos = 12;
    while (pos + 8 <= end) {
        if (!r.Seek(pos)) break;
        std::uint8_t ch[8];
        if (!r.ReadExact(ch, 8)) break;
        const std::uint32_t len = Rd32(ch, true);
        const std::uint64_t dataStart = pos + 8;
        if (dataStart + len > end) break;
        if (std::memcmp(ch + 4, "EXIF", 4) == 0 && len > 0) {
            const std::size_t take = static_cast<std::size_t>(std::min<std::uint64_t>(len, kMaxPngExifChunk));
            std::vector<std::uint8_t> data(take);
            if (r.ReadExact(data.data(), take)) {
                const std::uint8_t* p = data.data();
                std::size_t n = take;
                if (n >= 6 && std::memcmp(p, "Exif\0\0", 6) == 0) {
                    p += 6;
                    n -= 6;
                }
                const int o = ParseTiffOrientation(p, n);
                if (o >= 1 && o <= 8) return o;
            }
        }
        pos = dataStart + len + (len & 1u);
    }
    return 0;
}

// ---- PNG 结构/元数据遍历 --------------------------------------------------

struct PngInfo {
    bool valid = false;    // IHDR 已解析且合法
    bool complete = false; // 完整走到了 IEND，且所有块边界都在文件内
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint8_t bitDepth = 0;
    std::uint8_t colorType = 0;
    bool hasTrns = false;
    int exifOrientation = 0;
    bool HasAlpha() const { return colorType == 4 || colorType == 6 || hasTrns; }
};

void InspectPng(const FileHandle& file, std::uint64_t fileSize, PngInfo& info) {
    info = PngInfo{};
    SequentialReader r(file, fileSize);
    if (!r.Seek(8)) return;
    bool sawIhdr = false;
    bool sawIend = false;
    bool broken = false;
    while (true) {
        if (r.Position() + 8 > fileSize) {
            broken = true;
            break;
        }
        std::uint8_t hdr[8];
        if (!r.ReadExact(hdr, 8)) {
            broken = true;
            break;
        }
        const std::uint32_t len = Rd32(hdr, false);
        const std::uint8_t* type = hdr + 4;
        if (len > 0x7FFFFFFFu) {
            broken = true;
            break;
        }
        // 数据 + 4 字节 CRC 必须完整落在文件内
        if (static_cast<std::uint64_t>(len) + 4 > fileSize - r.Position()) {
            broken = true;
            break;
        }
        const bool isIhdr = std::memcmp(type, "IHDR", 4) == 0;
        const bool isIend = std::memcmp(type, "IEND", 4) == 0;
        const bool isTrns = std::memcmp(type, "tRNS", 4) == 0;
        const bool isExif = std::memcmp(type, "eXIf", 4) == 0;
        if (isIhdr) {
            if (len != 13 || sawIhdr) {
                broken = true;
                break;
            }
            std::uint8_t d[13];
            if (!r.ReadExact(d, 13)) {
                broken = true;
                break;
            }
            const std::uint32_t w = Rd32(d, false);
            const std::uint32_t h = Rd32(d + 4, false);
            const std::uint8_t depth = d[8];
            const std::uint8_t color = d[9];
            const bool depthOk = depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
            const bool colorOk = color == 0 || color == 2 || color == 3 || color == 4 || color == 6;
            if (w == 0 || h == 0 || !depthOk || !colorOk) {
                broken = true;
                break;
            }
            info.width = w;
            info.height = h;
            info.bitDepth = depth;
            info.colorType = color;
            sawIhdr = true;
            if (!r.Skip(4)) {
                broken = true;
                break;
            }
        } else if (isIend) {
            if (len != 0) {
                broken = true;
                break;
            }
            if (!r.Skip(4)) {
                broken = true;
                break;
            }
            sawIend = true;
            break;
        } else if (isExif) {
            bool dataConsumed = false;
            if (len > 0 && len <= kMaxPngExifChunk) {
                std::vector<std::uint8_t> data(len);
                if (!r.ReadExact(data.data(), len)) {
                    broken = true;
                    break;
                }
                dataConsumed = true;
                const std::uint8_t* p = data.data();
                std::size_t n = data.size();
                if (n >= 6 && std::memcmp(p, "Exif\0\0", 6) == 0) {
                    p += 6;
                    n -= 6;
                }
                if (info.exifOrientation == 0) {
                    const int o = ParseTiffOrientation(p, n);
                    if (o >= 1 && o <= 8) info.exifOrientation = o;
                }
            }
            // 已读走数据时只需跳过 CRC；否则跳过数据 + CRC。
            const std::uint64_t skipBytes = dataConsumed ? 4ull : static_cast<std::uint64_t>(len) + 4;
            if (!r.Skip(skipBytes)) {
                broken = true;
                break;
            }
        } else {
            if (isTrns) info.hasTrns = true;
            if (!r.Skip(static_cast<std::uint64_t>(len) + 4)) {
                broken = true;
                break;
            }
        }
    }
    info.valid = sawIhdr;
    info.complete = sawIhdr && sawIend && !broken;
}

// ---- WIC 辅助 -------------------------------------------------------------

bool PixelFormatHasAlpha(const WICPixelFormatGUID& pf) {
    return IsEqualGUID(pf, GUID_WICPixelFormat32bppBGRA) || IsEqualGUID(pf, GUID_WICPixelFormat32bppRGBA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat32bppPBGRA) || IsEqualGUID(pf, GUID_WICPixelFormat32bppPRGBA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppRGBA) || IsEqualGUID(pf, GUID_WICPixelFormat64bppBGRA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppPRGBA) || IsEqualGUID(pf, GUID_WICPixelFormat64bppPBGRA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppRGBAHalf) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppPRGBAHalf) ||
           IsEqualGUID(pf, GUID_WICPixelFormat128bppRGBAFloat) ||
           IsEqualGUID(pf, GUID_WICPixelFormat128bppPRGBAFloat) ||
           IsEqualGUID(pf, GUID_WICPixelFormat32bppRGBA1010102) ||
           IsEqualGUID(pf, GUID_WICPixelFormat32bppRGBA1010102XR);
}

int PropVarToInt(const PROPVARIANT& pv) {
    switch (pv.vt) {
        case VT_UI1: return static_cast<int>(pv.bVal);
        case VT_UI2: return static_cast<int>(pv.uiVal);
        case VT_UI4: return pv.ulVal <= 0x7FFFFFFFul ? static_cast<int>(pv.ulVal) : 0;
        case VT_I1: return static_cast<int>(pv.cVal);
        case VT_I2: return static_cast<int>(pv.iVal);
        case VT_I4: return static_cast<int>(pv.lVal);
        case VT_UINT: return pv.uintVal <= 0x7FFFFFFFu ? static_cast<int>(pv.uintVal) : 0;
        case VT_INT: return pv.intVal;
        default: return 0;
    }
}

// 查询 WIC 元数据中的 Orientation；按各容器常见路径依次尝试并验证取值 1..8。
int OrientationFromWic(IWICBitmapFrameDecode* frame, ImageFormat format) {
    if (!frame) return 0;
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader)) || !reader) return 0;

    const wchar_t* paths[10] = {};
    int count = 0;
    switch (format) {
        case ImageFormat::Jpeg:
            paths[count++] = L"/app1/ifd/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::Png:
            paths[count++] = L"/eXIf/ifd/{ushort=274}";
            paths[count++] = L"/eXIf/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::Tiff:
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::WebP:
            paths[count++] = L"/EXIF/ifd/{ushort=274}";
            paths[count++] = L"/exif/ifd/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::Avif:
        case ImageFormat::Heif:
            paths[count++] = L"/exif/ifd/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            paths[count++] = L"/meta/exif/ifd/{ushort=274}";
            break;
        default:
            break;
    }
    if (count < 9) paths[count++] = L"/ifd/{ushort=274}";
    if (count < 10) paths[count++] = L"/app1/ifd/{ushort=274}";

    for (int i = 0; i < count; ++i) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        const HRESULT hr = reader->GetMetadataByName(paths[i], &pv);
        int v = 0;
        if (SUCCEEDED(hr)) v = PropVarToInt(pv);
        PropVariantClear(&pv);
        if (v >= 1 && v <= 8) return v;
    }
    return 0;
}

// 应用 EXIF 方向：先旋转、再把“水平镜像”作为第二级。
// 映射（u,v 为显示坐标，raw(x,y) 为原始帧坐标）：
//   1: raw(u,v)       2: raw(W-1-u,v)    3: raw(W-1-u,H-1-v)  4: raw(u,H-1-v)
//   5: raw(v,u)       6: raw(v,H-1-u)    7: raw(W-1-v,H-1-u)  8: raw(W-1-v,u)
// 注：显示尺寸在 5..8 时与原始宽高互换。
bool ApplyOrientation(IWICImagingFactory* factory, IWICBitmapSource* source, int orientation,
                      ComPtr<IWICBitmapSource>& out) {
    if (!factory || !source) return false;
    int rotation = 0;
    bool flipHorizontal = false;
    switch (orientation) {
        case 2: flipHorizontal = true; break;
        case 3: rotation = 180; break;
        case 4: rotation = 180; flipHorizontal = true; break;
        case 5: rotation = 90; flipHorizontal = true; break;
        case 6: rotation = 90; break;
        case 7: rotation = 270; flipHorizontal = true; break;
        case 8: rotation = 270; break;
        default: break;
    }
    ComPtr<IWICBitmapSource> current(source);
    const auto stage = [&](WICBitmapTransformOptions opt) -> bool {
        ComPtr<IWICBitmapFlipRotator> rotator;
        if (FAILED(factory->CreateBitmapFlipRotator(&rotator)) || !rotator) return false;
        if (FAILED(rotator->Initialize(current.Get(), opt))) return false;
        current = rotator;
        return true;
    };
    if (rotation == 90) {
        if (!stage(WICBitmapTransformRotate90)) return false;
    } else if (rotation == 180) {
        if (!stage(WICBitmapTransformRotate180)) return false;
    } else if (rotation == 270) {
        if (!stage(WICBitmapTransformRotate270)) return false;
    }
    if (flipHorizontal) {
        if (!stage(WICBitmapTransformFlipHorizontal)) return false;
    }
    out = current;
    return true;
}

// 可靠管线 B：frame → FormatConverter(PBGRA) → 方向 → （需要时）Scaler → CopyPixels。
HRESULT DecodeRobust(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, int orientation,
                     std::uint32_t outW, std::uint32_t outH, std::uint32_t sourceW,
                     std::uint32_t sourceH, bool sourceHasAlpha, std::uint32_t outStride,
                     std::uint8_t* outPixels) {
    const bool scaling = (outW != sourceW) || (outH != sourceH);
    const std::uint32_t rawOutW = (orientation >= 5) ? outH : outW;
    const std::uint32_t rawOutH = (orientation >= 5) ? outW : outH;
    const UINT bufferSize = static_cast<UINT>(static_cast<std::uint64_t>(outStride) * outH);

    const auto copyFrom = [&](IWICBitmapSource* src) -> HRESULT {
        return src->CopyPixels(nullptr, outStride, bufferSize, outPixels);
    };

    // 管线 A（省内存，仅无 alpha 源）：原生格式直接缩放 → 方向 → PBGRA。
    if (scaling && !sourceHasAlpha) {
        ComPtr<IWICBitmapScaler> scaler;
        HRESULT hr = factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(hr)) {
            hr = scaler->Initialize(frame, rawOutW, rawOutH, WICBitmapInterpolationModeHighQualityCubic);
            if (FAILED(hr)) {
                hr = scaler->Initialize(frame, rawOutW, rawOutH, WICBitmapInterpolationModeFant);
            }
        }
        if (SUCCEEDED(hr)) {
            ComPtr<IWICBitmapSource> oriented;
            if (ApplyOrientation(factory, scaler.Get(), orientation, oriented)) {
                ComPtr<IWICFormatConverter> converter;
                hr = factory->CreateFormatConverter(&converter);
                if (SUCCEEDED(hr)) {
                    hr = converter->Initialize(oriented.Get(), GUID_WICPixelFormat32bppPBGRA,
                                               WICBitmapDitherTypeNone, nullptr, 0.0,
                                               WICBitmapPaletteTypeCustom);
                }
                if (SUCCEEDED(hr)) {
                    hr = copyFrom(converter.Get());
                    if (SUCCEEDED(hr)) return S_OK;
                }
            }
        }
        // 任何一步失败都继续走管线 B。
    }

    // 管线 B：先预乘转换（保证透明边缘正确），再方向，再缩放。
    ComPtr<IWICFormatConverter> converter;
    HRESULT hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return hr;
    hr = converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;
    ComPtr<IWICBitmapSource> oriented;
    if (!ApplyOrientation(factory, converter.Get(), orientation, oriented)) return E_FAIL;
    ComPtr<IWICBitmapSource> finalSource = oriented;
    if (scaling) {
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (FAILED(hr)) return hr;
        // 预乘 alpha 源用线性插值，避免三次插值过冲破坏 RGB<=A 的预乘不变量。
        const WICBitmapInterpolationMode mode = sourceHasAlpha
            ? WICBitmapInterpolationModeLinear
            : WICBitmapInterpolationModeHighQualityCubic;
        hr = scaler->Initialize(finalSource.Get(), outW, outH, mode);
        if (FAILED(hr)) {
            hr = scaler->Initialize(finalSource.Get(), outW, outH, WICBitmapInterpolationModeFant);
        }
        if (FAILED(hr)) return hr;
        finalSource = scaler;
    }
    return copyFrom(finalSource.Get());
}

enum class FastResult { Ok, NotApplicable, OutOfMemory, Cancelled };

// Fit 快路径：让解码器（典型为 JPEG）用 IWICBitmapSourceTransform 直接解出较小的中间图。
// 输出尺寸已按方向换算成原始帧空间的 rawOutW × rawOutH；中间图尺寸 cw × ch 必须
// 不小于请求且严格小于原图（确实省了工作），并受中间缓冲上限约束。
FastResult TryScaledDecode(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, int orientation,
                           std::uint32_t rawW, std::uint32_t rawH, bool sourceHasAlpha,
                           std::uint32_t outW, std::uint32_t outH, std::uint32_t outStride,
                           std::uint8_t* outPixels, const std::atomic<bool>* cancel) {
    const std::uint32_t rawOutW = (orientation >= 5) ? outH : outW;
    const std::uint32_t rawOutH = (orientation >= 5) ? outW : outH;
    const auto cancelled = [cancel]() {
        return cancel != nullptr && cancel->load(std::memory_order_relaxed);
    };
    if (cancelled()) return FastResult::Cancelled;

    ComPtr<IWICBitmapSourceTransform> transform;
    if (FAILED(frame->QueryInterface(IID_PPV_ARGS(&transform))) || !transform) {
        return FastResult::NotApplicable;
    }
    UINT cw = rawOutW;
    UINT ch = rawOutH;
    if (FAILED(transform->GetClosestSize(&cw, &ch))) return FastResult::NotApplicable;
    if (cw == 0 || ch == 0 || cw < rawOutW || ch < rawOutH || cw > rawW || ch > rawH) {
        return FastResult::NotApplicable;
    }
    const std::uint64_t intermediatePixels = static_cast<std::uint64_t>(cw) * ch;
    if (intermediatePixels >= static_cast<std::uint64_t>(rawW) * rawH) {
        return FastResult::NotApplicable; // 没有比整图更小，快路径没有收益
    }
    if (intermediatePixels > kMaxIntermediatePixels) return FastResult::NotApplicable;

    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppPBGRA;
    if (FAILED(transform->GetClosestPixelFormat(&pf)) || IsEqualGUID(pf, GUID_WICPixelFormatUndefined)) {
        return FastResult::NotApplicable;
    }
    UINT bitsPerPixel = 0;
    {
        ComPtr<IWICComponentInfo> component;
        if (FAILED(factory->CreateComponentInfo(pf, &component)) || !component) {
            return FastResult::NotApplicable;
        }
        ComPtr<IWICPixelFormatInfo> formatInfo;
        if (FAILED(component.As(&formatInfo)) || !formatInfo) return FastResult::NotApplicable;
        if (FAILED(formatInfo->GetBitsPerPixel(&bitsPerPixel)) || bitsPerPixel == 0 || bitsPerPixel > 128) {
            return FastResult::NotApplicable;
        }
    }
    const std::uint64_t nativeStride = (static_cast<std::uint64_t>(cw) * bitsPerPixel + 7) / 8;
    const std::uint64_t nativeBytes = nativeStride * ch;
    if (nativeStride > 0xFFFFFFFFull || nativeBytes > 0xFFFFFFFFull ||
        nativeBytes > kMaxIntermediateBytes) {
        return FastResult::NotApplicable;
    }

    std::vector<std::uint8_t> native;
    try {
        native.resize(static_cast<std::size_t>(nativeBytes));
    } catch (const std::bad_alloc&) {
        return FastResult::OutOfMemory;
    } catch (const std::length_error&) {
        return FastResult::OutOfMemory;
    }
    if (cancelled()) return FastResult::Cancelled;
    HRESULT hr = transform->CopyPixels(nullptr, cw, ch, &pf, WICBitmapTransformRotate0,
                                        static_cast<UINT>(nativeStride),
                                        static_cast<UINT>(nativeBytes), native.data());
    if (FAILED(hr)) return FastResult::NotApplicable;
    if (cancelled()) return FastResult::Cancelled;

    ComPtr<IWICBitmap> memoryBitmap;
    hr = factory->CreateBitmapFromMemory(cw, ch, pf, static_cast<UINT>(nativeStride),
                                         static_cast<UINT>(nativeBytes), native.data(), &memoryBitmap);
    if (FAILED(hr) || !memoryBitmap) return FastResult::NotApplicable;

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter) return FastResult::NotApplicable;
    hr = converter->Initialize(memoryBitmap.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return FastResult::NotApplicable;
    ComPtr<IWICBitmapSource> current = converter;

    if (cw != rawOutW || ch != rawOutH) {
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (FAILED(hr) || !scaler) return FastResult::NotApplicable;
        // 预乘数据用线性插值：凸组合保持 RGB<=A，三次插值可能过冲。
        const WICBitmapInterpolationMode mode = sourceHasAlpha
            ? WICBitmapInterpolationModeLinear
            : WICBitmapInterpolationModeHighQualityCubic;
        hr = scaler->Initialize(current.Get(), rawOutW, rawOutH, mode);
        if (FAILED(hr)) {
            hr = scaler->Initialize(current.Get(), rawOutW, rawOutH, WICBitmapInterpolationModeFant);
        }
        if (FAILED(hr)) return FastResult::NotApplicable;
        current = scaler;
    }

    ComPtr<IWICBitmapSource> finalSource;
    if (!ApplyOrientation(factory, current.Get(), orientation, finalSource)) return FastResult::NotApplicable;
    UINT finalW = 0;
    UINT finalH = 0;
    if (FAILED(finalSource->GetSize(&finalW, &finalH)) || finalW != outW || finalH != outH) {
        return FastResult::NotApplicable;
    }
    if (cancelled()) return FastResult::Cancelled;
    const UINT bufferSize = static_cast<UINT>(static_cast<std::uint64_t>(outStride) * outH);
    hr = finalSource->CopyPixels(nullptr, outStride, bufferSize, outPixels);
    if (FAILED(hr)) return FastResult::NotApplicable;
    if (cancelled()) return FastResult::Cancelled;
    return FastResult::Ok;
}

// ---- 动画逐帧合成（GIF / 动画 WebP / APNG）------------------------------

// 预乘 BGRA 的 source-over 合成：out = src + dst * (1 - src.a)。
inline void BlendPremulOver(std::uint8_t* dst, const std::uint8_t* src) {
    const std::uint32_t a = src[3];
    if (a == 255) {
        dst[0] = src[0];
        dst[1] = src[1];
        dst[2] = src[2];
        dst[3] = 255;
        return;
    }
    if (a == 0) return;
    const std::uint32_t inv = 255 - a;
    for (int c = 0; c < 3; ++c) {
        const std::uint32_t v = src[c] + (static_cast<std::uint32_t>(dst[c]) * inv + 127) / 255;
        dst[c] = static_cast<std::uint8_t>(v > 255 ? 255 : v);
    }
    const std::uint32_t outA = a + (static_cast<std::uint32_t>(dst[3]) * inv + 127) / 255;
    dst[3] = static_cast<std::uint8_t>(outA > 255 ? 255 : outA);
}

void ClearCanvasRect(std::vector<std::uint8_t>& canvas, std::uint32_t cw, std::uint32_t ch, std::uint32_t x,
                     std::uint32_t y, std::uint32_t w, std::uint32_t h) {
    if (x >= cw || y >= ch) return;
    const std::uint32_t ww = std::min(w, cw - x);
    const std::uint32_t hh = std::min(h, ch - y);
    for (std::uint32_t row = 0; row < hh; ++row) {
        std::memset(canvas.data() + (static_cast<std::size_t>(y + row) * cw + x) * 4, 0,
                    static_cast<std::size_t>(ww) * 4);
    }
}

// 把 src（sw x sh，预乘 BGRA）放到画布 (x,y)。blend=true 为 source-over，false 为替换（含 alpha）。
void DrawPremulRect(std::vector<std::uint8_t>& canvas, std::uint32_t cw, std::uint32_t ch,
                    const std::uint8_t* src, std::uint32_t sw, std::uint32_t sh, std::uint32_t x, std::uint32_t y,
                    bool blend) {
    if (x >= cw || y >= ch) return;
    const std::uint32_t ww = std::min(sw, cw - x);
    const std::uint32_t hh = std::min(sh, ch - y);
    for (std::uint32_t row = 0; row < hh; ++row) {
        std::uint8_t* d = canvas.data() + (static_cast<std::size_t>(y + row) * cw + x) * 4;
        const std::uint8_t* s = src + static_cast<std::size_t>(row) * sw * 4;
        if (!blend) {
            std::memcpy(d, s, static_cast<std::size_t>(ww) * 4);
        } else {
            for (std::uint32_t col = 0; col < ww; ++col) BlendPremulOver(d + col * 4, s + col * 4);
        }
    }
}

bool HasNonOpaquePixel(const std::vector<std::uint8_t>& pixels) {
    const std::size_t n = pixels.size() / 4;
    for (std::size_t i = 0; i < n; ++i) {
        if (pixels[i * 4 + 3] != 255) return true;
    }
    return false;
}

ViewerError AnimationTooLarge(std::uint32_t w, std::uint32_t h) {
    return MakeError(ViewerError::Code::TooLarge, L"动画画布过大",
                     L"动画画布 " + std::to_wstring(w) + L" × " + std::to_wstring(h) +
                         L" 像素超出可安全合成的上限。");
}

// 任意 WIC 源 → 预乘 BGRA 像素（子块/单帧解码）。
HRESULT WicSourceToBgra(IWICImagingFactory* factory, IWICBitmapSource* source,
                        std::vector<std::uint8_t>& pixels, std::uint32_t& w, std::uint32_t& h) {
    UINT fw = 0, fh = 0;
    HRESULT hr = source->GetSize(&fw, &fh);
    if (FAILED(hr)) return hr;
    if (fw == 0 || fh == 0 || fw > kMaxSourceDimension || fh > kMaxSourceDimension) return E_INVALIDARG;
    const std::uint64_t bytes = static_cast<std::uint64_t>(fw) * fh * 4;
    if (bytes > 0xFFFFFFF0ull) return WINCODEC_ERR_INSUFFICIENTBUFFER;
    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter) return FAILED(hr) ? hr : E_FAIL;
    hr = converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;
    pixels.resize(static_cast<std::size_t>(bytes));
    hr = converter->CopyPixels(nullptr, fw * 4, static_cast<UINT>(bytes), pixels.data());
    if (FAILED(hr)) {
        pixels.clear();
        return hr;
    }
    w = fw;
    h = fh;
    return S_OK;
}

// 解码内存中的完整图像（APNG 重建帧 PNG / WebP 独立帧）→ 预乘 BGRA。data 为可写缓冲（WIC 流不复制）。
HRESULT DecodeMemoryImageToBgra(IWICImagingFactory* factory, std::vector<std::uint8_t>& data,
                                std::vector<std::uint8_t>& pixels, std::uint32_t& w, std::uint32_t& h) {
    if (data.empty() || data.size() > 0xFFFFFFFFull) return E_INVALIDARG;
    ComPtr<IWICStream> stream;
    HRESULT hr = factory->CreateStream(&stream);
    if (FAILED(hr) || !stream) return FAILED(hr) ? hr : E_FAIL;
    hr = stream->InitializeFromMemory(data.data(), static_cast<DWORD>(data.size()));
    if (FAILED(hr)) return hr;
    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) return FAILED(hr) ? hr : E_FAIL;
    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) return FAILED(hr) ? hr : E_FAIL;
    return WicSourceToBgra(factory, frame.Get(), pixels, w, h);
}

std::uint32_t Crc32Update(std::uint32_t crc, const std::uint8_t* data, std::size_t n) {
    static const std::uint32_t* table = [] {
        static std::uint32_t t[256];
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    crc = ~crc;
    for (std::size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

void AppendPngChunk(std::vector<std::uint8_t>& out, const char* type, const std::uint8_t* data,
                    std::size_t n) {
    const std::size_t start = out.size();
    out.resize(start + 12 + n);
    std::uint8_t* p = out.data() + start;
    p[0] = static_cast<std::uint8_t>(n >> 24);
    p[1] = static_cast<std::uint8_t>(n >> 16);
    p[2] = static_cast<std::uint8_t>(n >> 8);
    p[3] = static_cast<std::uint8_t>(n);
    std::memcpy(p + 4, type, 4);
    if (n > 0) std::memcpy(p + 8, data, n);
    const std::uint32_t crc = Crc32Update(0, p + 4, 4 + n);
    p[8 + n] = static_cast<std::uint8_t>(crc >> 24);
    p[9 + n] = static_cast<std::uint8_t>(crc >> 16);
    p[10 + n] = static_cast<std::uint8_t>(crc >> 8);
    p[11 + n] = static_cast<std::uint8_t>(crc);
}

// 用 APNG 的 IHDR 字段、IDAT 前辅助块（PLTE/tRNS/色彩块）与帧压缩数据拼出独立 PNG 字节流。
std::vector<std::uint8_t> BuildApngFramePng(const detail::ApngInfo& apng,
                                            const detail::ApngFrameInfo& frame) {
    std::vector<std::uint8_t> out;
    out.reserve(8 + 25 + frame.data.size() + 256);
    static const std::uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    out.insert(out.end(), kSig, kSig + 8);
    std::uint8_t ihdr[13] = {};
    if (apng.ihdr.size() == 13) std::memcpy(ihdr, apng.ihdr.data(), 13);
    ihdr[0] = static_cast<std::uint8_t>(frame.width >> 24);
    ihdr[1] = static_cast<std::uint8_t>(frame.width >> 16);
    ihdr[2] = static_cast<std::uint8_t>(frame.width >> 8);
    ihdr[3] = static_cast<std::uint8_t>(frame.width);
    ihdr[4] = static_cast<std::uint8_t>(frame.height >> 24);
    ihdr[5] = static_cast<std::uint8_t>(frame.height >> 16);
    ihdr[6] = static_cast<std::uint8_t>(frame.height >> 8);
    ihdr[7] = static_cast<std::uint8_t>(frame.height);
    AppendPngChunk(out, "IHDR", ihdr, 13);
    for (const auto& chunk : apng.prefixChunks) out.insert(out.end(), chunk.begin(), chunk.end());
    constexpr std::size_t kIdatChunk = 1u << 20;
    std::size_t off = 0;
    while (off < frame.data.size()) {
        const std::size_t n = std::min(kIdatChunk, frame.data.size() - off);
        AppendPngChunk(out, "IDAT", frame.data.data() + off, n);
        off += n;
    }
    AppendPngChunk(out, "IEND", nullptr, 0);
    return out;
}

// GIF：WIC 逐帧子矩形解码 + 预乘画布合成。disposal：0/1 保留，2 清为透明，3 恢复绘制前画面。
HRESULT ComposeGifFrame(IWICImagingFactory* factory, IWICBitmapDecoder* decoder, const detail::GifInfo& gif,
                        std::uint32_t target, std::vector<std::uint8_t>& out,
                        const std::atomic<bool>* cancel) {
    if (!factory || !decoder) return E_FAIL;
    const std::uint32_t cw = gif.width, ch = gif.height;
    std::vector<std::uint8_t> canvas(static_cast<std::size_t>(cw) * ch * 4, 0);
    std::vector<std::uint8_t> saved;
    bool savedValid = false;
    for (std::uint32_t i = 0; i <= target; ++i) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return E_ABORT;
        const detail::GifFrameInfo& f = gif.frames[i];
        if (i > 0) {
            const detail::GifFrameInfo& prev = gif.frames[i - 1];
            if (prev.disposal == 2) {
                ClearCanvasRect(canvas, cw, ch, prev.left, prev.top, prev.width, prev.height);
            } else if (prev.disposal == 3 && savedValid) {
                canvas = saved;
            }
        }
        if (f.disposal == 3) {
            saved = canvas;
            savedValid = true;
        }
        ComPtr<IWICBitmapFrameDecode> frame;
        HRESULT hr = decoder->GetFrame(i, &frame);
        if (FAILED(hr) || !frame) return FAILED(hr) ? hr : E_FAIL;
        std::vector<std::uint8_t> src;
        std::uint32_t sw = 0, sh = 0;
        hr = WicSourceToBgra(factory, frame.Get(), src, sw, sh);
        if (FAILED(hr)) return hr;
        if (sw != f.width || sh != f.height) return E_FAIL; // 描述符与解码器尺寸不一致：拒绝猜测
        DrawPremulRect(canvas, cw, ch, src.data(), sw, sh, f.left, f.top, /*blend=*/true);
        if (cancel && cancel->load(std::memory_order_relaxed)) return E_ABORT;
    }
    out = std::move(canvas);
    return S_OK;
}

// WebP：把 ANMF 内的 ALPH/VP8/VP8L 子块重新包成独立 RIFF/WEBP 交给 WIC 解码，再按规范合成。
HRESULT ComposeWebpFrame(IWICImagingFactory* factory, const FileHandle& file, const detail::WebpInfo& webp,
                         std::uint32_t target, std::vector<std::uint8_t>& out,
                         const std::atomic<bool>* cancel) {
    const std::uint32_t cw = webp.canvasWidth, ch = webp.canvasHeight;
    std::vector<std::uint8_t> canvas(static_cast<std::size_t>(cw) * ch * 4, 0);
    std::vector<std::uint8_t> riff;
    for (std::uint32_t i = 0; i <= target; ++i) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return E_ABORT;
        const detail::WebpFrameInfo& f = webp.frames[i];
        if (i > 0) {
            const detail::WebpFrameInfo& prev = webp.frames[i - 1];
            if (prev.disposeToBackground) {
                ClearCanvasRect(canvas, cw, ch, prev.x, prev.y, prev.width, prev.height);
            }
        }
        if (f.dataSize == 0 || f.dataSize > 0x7FFFFFFFull) return E_FAIL;
        std::vector<std::uint8_t> payload(static_cast<std::size_t>(f.dataSize));
        if (!file.ReadExact(f.dataOffset, payload.data(), payload.size())) return E_FAIL;
        riff.resize(12 + payload.size());
        std::memcpy(riff.data(), "RIFF", 4);
        const std::uint32_t riffSize = static_cast<std::uint32_t>(4 + payload.size());
        riff[4] = static_cast<std::uint8_t>(riffSize);
        riff[5] = static_cast<std::uint8_t>(riffSize >> 8);
        riff[6] = static_cast<std::uint8_t>(riffSize >> 16);
        riff[7] = static_cast<std::uint8_t>(riffSize >> 24);
        std::memcpy(riff.data() + 8, "WEBP", 4);
        std::memcpy(riff.data() + 12, payload.data(), payload.size());
        std::vector<std::uint8_t> src;
        std::uint32_t sw = 0, sh = 0;
        HRESULT hr = DecodeMemoryImageToBgra(factory, riff, src, sw, sh);
        if (FAILED(hr)) return hr;
        if (sw != f.width || sh != f.height) return E_FAIL;
        DrawPremulRect(canvas, cw, ch, src.data(), sw, sh, f.x, f.y, /*blend=*/f.blend);
        if (cancel && cancel->load(std::memory_order_relaxed)) return E_ABORT;
    }
    out = std::move(canvas);
    return S_OK;
}

// APNG：每帧重建独立 PNG 交给 WIC 解码，再按 dispose_op/blend_op 合成。
HRESULT ComposeApngFrame(IWICImagingFactory* factory, const detail::ApngInfo& apng, std::uint32_t target,
                         std::vector<std::uint8_t>& out, const std::atomic<bool>* cancel) {
    const std::uint32_t cw = apng.canvasWidth, ch = apng.canvasHeight;
    std::vector<std::uint8_t> canvas(static_cast<std::size_t>(cw) * ch * 4, 0);
    std::vector<std::uint8_t> saved;
    bool savedValid = false;
    for (std::uint32_t i = 0; i <= target; ++i) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return E_ABORT;
        const detail::ApngFrameInfo& f = apng.frames[i];
        if (i > 0) {
            const detail::ApngFrameInfo& prev = apng.frames[i - 1];
            if (prev.disposeOp == 1) {
                ClearCanvasRect(canvas, cw, ch, prev.x, prev.y, prev.width, prev.height);
            } else if (prev.disposeOp == 2 && savedValid) {
                canvas = saved;
            }
        }
        if (f.disposeOp == 2) {
            saved = canvas;
            savedValid = true;
        }
        std::vector<std::uint8_t> png = BuildApngFramePng(apng, f);
        std::vector<std::uint8_t> src;
        std::uint32_t sw = 0, sh = 0;
        HRESULT hr = DecodeMemoryImageToBgra(factory, png, src, sw, sh);
        if (FAILED(hr)) return hr;
        if (sw != f.width || sh != f.height) return E_FAIL;
        // 首帧（无论是否来自默认图）规范要求按 SOURCE 处理。
        const bool blend = !(i == 0 || f.blendOp == 0);
        DrawPremulRect(canvas, cw, ch, src.data(), sw, sh, f.x, f.y, blend);
        if (cancel && cancel->load(std::memory_order_relaxed)) return E_ABORT;
    }
    out = std::move(canvas);
    return S_OK;
}

// 把已合成的预乘画布（原始方向 rawW x rawH）按方向 → 缩放输出到 outPixels。
HRESULT FinishCanvasFrame(IWICImagingFactory* factory, const std::vector<std::uint8_t>& canvas,
                          std::uint32_t rawW, std::uint32_t rawH, int orientation, bool hasAlpha,
                          std::uint32_t outW, std::uint32_t outH, std::uint32_t outStride,
                          std::uint8_t* outPixels) {
    if (orientation == 1 && outW == rawW && outH == rawH) {
        if (outStride == rawW * 4) {
            std::memcpy(outPixels, canvas.data(), static_cast<std::size_t>(rawW) * rawH * 4);
        } else {
            for (std::uint32_t row = 0; row < rawH; ++row) {
                std::memcpy(outPixels + static_cast<std::size_t>(row) * outStride,
                            canvas.data() + static_cast<std::size_t>(row) * rawW * 4,
                            static_cast<std::size_t>(rawW) * 4);
            }
        }
        return S_OK;
    }
    ComPtr<IWICBitmap> bitmap;
    HRESULT hr = factory->CreateBitmapFromMemory(rawW, rawH, GUID_WICPixelFormat32bppPBGRA, rawW * 4,
                                                  static_cast<UINT>(canvas.size()),
                                                  const_cast<BYTE*>(canvas.data()), &bitmap);
    if (FAILED(hr) || !bitmap) return FAILED(hr) ? hr : E_FAIL;
    ComPtr<IWICBitmapSource> current = bitmap;
    if (orientation != 1) {
        ComPtr<IWICBitmapSource> oriented;
        if (!ApplyOrientation(factory, current.Get(), orientation, oriented)) return E_FAIL;
        current = oriented;
    }
    UINT curW = 0, curH = 0;
    hr = current->GetSize(&curW, &curH);
    if (FAILED(hr)) return hr;
    if (curW != outW || curH != outH) {
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (FAILED(hr) || !scaler) return FAILED(hr) ? hr : E_FAIL;
        // 预乘画布用线性插值，保持 RGB<=A；无 alpha 的动画才用三次插值。
        const WICBitmapInterpolationMode mode =
            hasAlpha ? WICBitmapInterpolationModeLinear : WICBitmapInterpolationModeHighQualityCubic;
        hr = scaler->Initialize(current.Get(), outW, outH, mode);
        if (FAILED(hr)) hr = scaler->Initialize(current.Get(), outW, outH, WICBitmapInterpolationModeFant);
        if (FAILED(hr)) return hr;
        current = scaler;
    }
    const UINT bufferSize = static_cast<UINT>(static_cast<std::uint64_t>(outStride) * outH);
    return current->CopyPixels(nullptr, outStride, bufferSize, outPixels);
}

// ---- 头部读取 -------------------------------------------------------------

struct AnimationParse {
    enum class Kind { None, Gif, Webp, Apng };
    Kind kind = Kind::None;
    detail::GifInfo gif;
    detail::WebpInfo webp;
    detail::ApngInfo apng;
};

struct HeaderInfo {
    ImageFormat format = ImageFormat::Unknown;
    std::uint32_t rawWidth = 0;
    std::uint32_t rawHeight = 0;
    std::uint32_t sourceWidth = 0;  // 按 EXIF 转正后的原始像素宽
    std::uint32_t sourceHeight = 0;
    int orientation = 1;
    bool hasAlpha = false;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    AnimationParse anim;
    std::uint32_t frameCount = 1;   // 可播放帧数（GIF/WebP/APNG）；其它格式恒为 1
    bool animated = false;          // frameCount > 1
};

std::uint32_t NormalizedDurationMs(std::uint32_t ms) { return ms == 0 ? 100u : ms; }

std::uint32_t ApngFrameDurationMs(const detail::ApngFrameInfo& f) {
    const std::uint32_t den = f.delayDen == 0 ? 100u : f.delayDen;
    const std::uint64_t ms = (static_cast<std::uint64_t>(f.delayNum) * 1000u + den / 2) / den;
    return NormalizedDurationMs(static_cast<std::uint32_t>(std::min<std::uint64_t>(ms, 0xFFFFFFFFull)));
}

// 统一时间表：每帧时长（已归一）、总播放次数（0=无限）、默认图是否参与动画。
struct AnimationSchedule {
    std::vector<std::uint32_t> durationsMs;
    std::uint32_t loopCount = 0;
    bool defaultImageParticipates = true;
};

AnimationSchedule MakeSchedule(const HeaderInfo& hi) {
    AnimationSchedule s;
    switch (hi.anim.kind) {
        case AnimationParse::Kind::Gif:
            s.defaultImageParticipates = true;
            if (hi.anim.gif.frames.size() <= 1) {
                s.durationsMs.push_back(0);
                break;
            }
            for (const auto& f : hi.anim.gif.frames) s.durationsMs.push_back(NormalizedDurationMs(f.delayCs * 10u));
            // 无 NETSCAPE 扩展：只播一次；loopRaw=0：无限；否则总播放次数 = loopRaw + 1。
            s.loopCount = hi.anim.gif.hasLoop ? (hi.anim.gif.loopRaw == 0 ? 0 : hi.anim.gif.loopRaw + 1) : 1;
            break;
        case AnimationParse::Kind::Webp:
            s.defaultImageParticipates = true;
            if (hi.anim.webp.frames.size() <= 1) {
                s.durationsMs.push_back(0);
                break;
            }
            for (const auto& f : hi.anim.webp.frames) s.durationsMs.push_back(NormalizedDurationMs(f.durationMs));
            s.loopCount = hi.anim.webp.loopRaw == 0 ? 0 : hi.anim.webp.loopRaw + 1;
            break;
        case AnimationParse::Kind::Apng:
            s.defaultImageParticipates = hi.anim.apng.defaultImageParticipates;
            if (hi.anim.apng.frames.size() <= 1) {
                s.durationsMs.push_back(0);
                break;
            }
            for (const auto& f : hi.anim.apng.frames) s.durationsMs.push_back(ApngFrameDurationMs(f));
            s.loopCount = hi.anim.apng.numPlays;
            break;
        default:
            s.durationsMs.push_back(0);
            break;
    }
    return s;
}

bool ReadHeader(const std::wstring& path, bool validateContainer, HeaderInfo& hi, ViewerError& err) {
    FileHandle file;
    DWORD winErr = 0;
    if (!file.Open(path, &winErr)) {
        err = OpenError(winErr, path);
        return false;
    }
    std::uint64_t fileSize = 0;
    if (!file.Size(&fileSize)) {
        err = ReadError(GetLastError(), path);
        return false;
    }
    if (fileSize == 0) {
        err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败", L"文件为空，无法解码。");
        return false;
    }

    std::uint8_t head[kHeadBytes];
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(fileSize, kHeadBytes));
    std::size_t got = 0;
    if (!file.ReadAt(0, head, want, &got) || got != want) {
        err = ReadError(GetLastError(), path);
        return false;
    }
    const ImageFormat format = SniffFormat(head, got);
    if (format == ImageFormat::Other || format == ImageFormat::Unknown) {
        err = MakeError(ViewerError::Code::UnsupportedFormat, L"不支持的图片格式",
                        L"无法识别该文件的内容，它不是受支持的图片格式。");
        return false;
    }

    hi = HeaderInfo{};
    hi.format = format;
    const detail::ReadAt readAt = [&file](std::uint64_t offset, void* dst, std::size_t bytes) {
        return file.ReadExact(offset, dst, bytes);
    };
    int fallbackOrientation = 0;
    bool pngHasAlpha = false;

    // 先做容器级完整性校验 / 动画帧表解析，并顺手取得自研 EXIF 方向作为 WIC 元数据查询的后备。
    if (format == ImageFormat::Png) {
        PngInfo pi;
        InspectPng(file, fileSize, pi);
        if (!pi.valid) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败", L"PNG 文件头已损坏，无法解码。");
            return false;
        }
        if (validateContainer && !pi.complete) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                            L"PNG 文件不完整或已损坏（缺少完整的 IEND 数据块）。");
            return false;
        }
        fallbackOrientation = pi.exifOrientation;
        pngHasAlpha = pi.HasAlpha();
        detail::ApngInfo apng;
        ViewerError apngErr;
        if (!detail::ParsePngAnimation(readAt, fileSize, /*collectData=*/validateContainer, apng, apngErr)) {
            err = std::move(apngErr);
            return false;
        }
        if (apng.animated) {
            hi.anim.kind = AnimationParse::Kind::Apng;
            hi.anim.apng = std::move(apng);
        }
    } else if (format == ImageFormat::Jpeg) {
        const JpegScan scan = ScanJpeg(file, fileSize, validateContainer);
        if (!scan.ok || (validateContainer && !scan.hasEoi)) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                            validateContainer
                                ? L"JPEG 文件不完整或已损坏（缺少结束标记 EOI，或文件在扫描数据中被截断）。"
                                : L"JPEG 文件头已损坏，无法解析。");
            return false;
        }
        fallbackOrientation = scan.orientation;
    } else if (format == ImageFormat::Tiff) {
        fallbackOrientation = ReadTiffOrientation(file, fileSize);
    } else if (format == ImageFormat::Gif) {
        ViewerError gifErr;
        if (!detail::ParseGif(readAt, fileSize, hi.anim.gif, gifErr)) {
            err = std::move(gifErr);
            return false;
        }
        hi.anim.kind = AnimationParse::Kind::Gif;
        fallbackOrientation = 1; // GIF 无 EXIF 方向
    } else if (format == ImageFormat::WebP) {
        fallbackOrientation = ReadWebpOrientation(file, fileSize);
        ViewerError webpErr;
        if (!detail::ParseWebp(readAt, fileSize, hi.anim.webp, webpErr)) {
            err = std::move(webpErr);
            return false;
        }
        if (hi.anim.webp.animated) hi.anim.kind = AnimationParse::Kind::Webp;
    }

    switch (hi.anim.kind) {
        case AnimationParse::Kind::Gif: hi.frameCount = static_cast<std::uint32_t>(hi.anim.gif.frames.size()); break;
        case AnimationParse::Kind::Webp: hi.frameCount = static_cast<std::uint32_t>(hi.anim.webp.frames.size()); break;
        case AnimationParse::Kind::Apng: hi.frameCount = static_cast<std::uint32_t>(hi.anim.apng.frames.size()); break;
        default: hi.frameCount = 1; break;
    }
    hi.animated = hi.anim.kind != AnimationParse::Kind::None && hi.frameCount > 1;

    // WIC 工厂。
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) {
        err = ErrorFromHr(hr, format);
        return false;
    }

    // 动画 WebP：画布/方向/alpha 全部来自容器解析，不依赖 WIC 对动画容器的多帧支持；
    // 逐帧像素由 ANMF 子码流单独交给 WIC 静态 WebP 解码器。
    if (hi.anim.kind == AnimationParse::Kind::Webp) {
        const detail::WebpInfo& w = hi.anim.webp;
        if (w.canvasWidth == 0 || w.canvasHeight == 0) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败", L"WebP 动画画布尺寸无效。");
            return false;
        }
        if (w.canvasWidth > kMaxSourceDimension || w.canvasHeight > kMaxSourceDimension) {
            err = MakeError(ViewerError::Code::TooLarge, L"图片过大",
                            L"图片尺寸超出可安全处理的上限（" + std::to_wstring(w.canvasWidth) + L" × " +
                                std::to_wstring(w.canvasHeight) + L" 像素）。");
            return false;
        }
        const int orientation = (fallbackOrientation >= 1 && fallbackOrientation <= 8) ? fallbackOrientation : 1;
        hi.rawWidth = w.canvasWidth;
        hi.rawHeight = w.canvasHeight;
        hi.orientation = orientation;
        hi.sourceWidth = orientation >= 5 ? hi.rawHeight : hi.rawWidth;
        hi.sourceHeight = orientation >= 5 ? hi.rawWidth : hi.rawHeight;
        hi.hasAlpha = true; // 画布从透明开始；缩小时保守使用预乘线性插值
        hi.factory = factory;
        return true;
    }

    // WIC：流、解码器、frame 0。
    ComPtr<IWICStream> stream;
    hr = factory->CreateStream(&stream);
    if (FAILED(hr) || !stream) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    hr = stream->InitializeFromFilename(path.c_str(), GENERIC_READ);
    if (FAILED(hr)) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    UINT rawW = 0;
    UINT rawH = 0;
    hr = frame->GetSize(&rawW, &rawH);
    if (FAILED(hr)) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    if (hi.anim.kind == AnimationParse::Kind::Gif) {
        // WIC 的 GIF frame 0 是首帧子矩形；画布尺寸来自逻辑屏幕描述符。
        rawW = hi.anim.gif.width;
        rawH = hi.anim.gif.height;
        UINT wicFrames = 0;
        if (SUCCEEDED(decoder->GetFrameCount(&wicFrames)) && wicFrames < hi.frameCount) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                            L"GIF 帧表与系统解码器不一致，无法逐帧解码。");
            return false;
        }
    }
    if (rawW == 0 || rawH == 0) {
        err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败", L"图片尺寸无效（宽或高为 0）。");
        return false;
    }
    if (rawW > kMaxSourceDimension || rawH > kMaxSourceDimension) {
        err = MakeError(ViewerError::Code::TooLarge, L"图片过大",
                        L"图片尺寸超出可安全处理的上限（" + std::to_wstring(rawW) + L" × " +
                            std::to_wstring(rawH) + L" 像素）。");
        return false;
    }
    WICPixelFormatGUID pixelFormat{};
    (void)frame->GetPixelFormat(&pixelFormat); // 失败时保持零值（未定义），不影响后续

    int orientation = OrientationFromWic(frame.Get(), format);
    if (orientation < 1 || orientation > 8) orientation = fallbackOrientation;
    if (orientation < 1 || orientation > 8) orientation = 1;

    bool hasAlpha = false;
    if (format == ImageFormat::Jpeg) {
        hasAlpha = false; // JPEG 没有 alpha，位图透明通道由 PBGRA 转换补 255
    } else if (format == ImageFormat::Png) {
        hasAlpha = pngHasAlpha || PixelFormatHasAlpha(pixelFormat) || hi.anim.kind == AnimationParse::Kind::Apng;
    } else if (format == ImageFormat::Gif) {
        hasAlpha = hi.anim.gif.anyTransparent || hi.anim.gif.frames.size() > 1;
    } else {
        hasAlpha = PixelFormatHasAlpha(pixelFormat);
    }

    hi.format = format;
    hi.rawWidth = rawW;
    hi.rawHeight = rawH;
    hi.orientation = orientation;
    if (orientation >= 5) {
        hi.sourceWidth = rawH;
        hi.sourceHeight = rawW;
    } else {
        hi.sourceWidth = rawW;
        hi.sourceHeight = rawH;
    }
    hi.hasAlpha = hasAlpha;
    hi.factory = factory;
    hi.decoder = decoder;
    hi.frame = frame;
    return true;
}


// ---- 输出尺寸规划 ---------------------------------------------------------

struct Dim {
    std::uint32_t w = 0;
    std::uint32_t h = 0;
};

// Fit：在目标框内等比缩小（不放大），再等比压到像素预算内。budget 必须 >= 1。
Dim FitDimensions(std::uint32_t sw, std::uint32_t sh, std::uint32_t tw, std::uint32_t th,
                  std::uint64_t budget) {
    // 不放大：目标框先夹到源尺寸；0 表示该轴不限制。
    const std::uint32_t boxW = (tw == 0 || tw > sw) ? sw : tw;
    const std::uint32_t boxH = (th == 0 || th > sh) ? sh : th;
    std::uint64_t w = 0;
    std::uint64_t h = 0;
    if (static_cast<std::uint64_t>(sw) * boxH <= static_cast<std::uint64_t>(sh) * boxW) {
        h = boxH;
        w = static_cast<std::uint64_t>(sw) * boxH / sh;
        if (w == 0) w = 1;
        if (w > boxW) w = boxW;
    } else {
        w = boxW;
        h = static_cast<std::uint64_t>(sh) * boxW / sw;
        if (h == 0) h = 1;
        if (h > boxH) h = boxH;
    }
    if (w * h > budget) {
        const double factor =
            std::sqrt(static_cast<double>(budget) / (static_cast<double>(w) * static_cast<double>(h)));
        std::uint64_t w2 = static_cast<std::uint64_t>(std::floor(static_cast<double>(w) * factor));
        std::uint64_t h2 = static_cast<std::uint64_t>(std::floor(static_cast<double>(h) * factor));
        if (w2 < 1) w2 = 1;
        if (h2 < 1) h2 = 1;
        while (w2 * h2 > budget) {
            if (w2 >= h2) {
                if (w2 > 1) {
                    --w2;
                } else if (h2 > 1) {
                    --h2;
                } else {
                    break;
                }
            } else {
                if (h2 > 1) {
                    --h2;
                } else if (w2 > 1) {
                    --w2;
                } else {
                    break;
                }
            }
        }
        w = w2;
        h = h2;
    }
    Dim d;
    d.w = static_cast<std::uint32_t>(w);
    d.h = static_cast<std::uint32_t>(h);
    return d;
}

struct DecodePlan {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    DecodeQuality quality = DecodeQuality::Fit;
    bool limitedPreview = false;
    bool tooLarge = false;
};

DecodePlan MakePlan(DecodeQuality requested, std::uint32_t sw, std::uint32_t sh, std::uint32_t tw,
                    std::uint32_t th, std::uint64_t maxPixels, bool allowLimitedPreview) {
    const std::uint64_t budget = maxPixels == 0 ? 1 : maxPixels;
    const std::uint64_t fullPixels = static_cast<std::uint64_t>(sw) * sh;
    DecodePlan p;
    if (requested == DecodeQuality::Detail) {
        if (fullPixels <= budget) {
            p.width = sw;
            p.height = sh;
            p.quality = DecodeQuality::Detail;
            p.limitedPreview = false;
            return p;
        }
        if (!allowLimitedPreview) {
            p.tooLarge = true;
            return p;
        }
        // 超出预算：回退为 Fit（先适配目标框，再按预算等比缩小），标记为受限预览。
        const Dim d = FitDimensions(sw, sh, tw, th, budget);
        p.width = d.w;
        p.height = d.h;
        p.quality = DecodeQuality::Fit;
        p.limitedPreview = true;
        return p;
    }
    // Fit 与 Preview 都按 Fit 处理。
    const Dim d = FitDimensions(sw, sh, tw, th, budget);
    p.width = d.w;
    p.height = d.h;
    p.quality = DecodeQuality::Fit;
    p.limitedPreview = false;
    return p;
}

} // namespace

// ---- 公开接口 -------------------------------------------------------------

ImageFormat probeFormat(const std::wstring& path, ViewerError* error) {
    if (error) *error = ViewerError{};
    FileHandle file;
    DWORD winErr = 0;
    if (!file.Open(path, &winErr)) {
        if (error) *error = OpenError(winErr, path);
        return ImageFormat::Unknown;
    }
    std::uint64_t fileSize = 0;
    if (!file.Size(&fileSize)) {
        if (error) *error = ReadError(GetLastError(), path);
        return ImageFormat::Unknown;
    }
    if (fileSize == 0) {
        if (error) {
            *error = MakeError(ViewerError::Code::DecodeFailed, L"无法打开图片",
                               L"文件为空，无法识别图片格式。");
        }
        return ImageFormat::Unknown;
    }
    std::uint8_t head[kHeadBytes];
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(fileSize, kHeadBytes));
    std::size_t got = 0;
    if (!file.ReadAt(0, head, want, &got) || got != want) {
        if (error) *error = ReadError(GetLastError(), path);
        return ImageFormat::Unknown;
    }
    return SniffFormat(head, got);
}

bool readMetadata(const std::wstring& path, ImageMetadata& out, ViewerError* error) {
    if (error) *error = ViewerError{};
    HeaderInfo hi;
    ViewerError err;
    if (!ReadHeader(path, false, hi, err)) {
        if (error) *error = std::move(err);
        return false;
    }
    out = ImageMetadata{};
    out.width = hi.sourceWidth;
    out.height = hi.sourceHeight;
    out.sourceWidth = hi.sourceWidth;
    out.sourceHeight = hi.sourceHeight;
    out.format = hi.format;
    out.orientation = hi.orientation;
    out.hasAlpha = hi.hasAlpha;
    out.limitedPreview = false;
    out.animated = hi.animated;
    out.frameCount = hi.anim.kind == AnimationParse::Kind::None ? 1 : hi.frameCount;
    out.frameIndex = 0;
    if (hi.animated) {
        const AnimationSchedule s = MakeSchedule(hi);
        out.frameDurationMs = s.durationsMs.empty() ? 0 : s.durationsMs[0];
    }
    return true;
}

AnimationInfo probeAnimation(const std::wstring& path, ViewerError* error) {
    if (error) *error = ViewerError{};
    AnimationInfo info;
    HeaderInfo hi;
    ViewerError err;
    if (!ReadHeader(path, false, hi, err)) {
        if (error) *error = std::move(err);
        info.isAnimated = false;
        info.frameCount = 0;
        return info;
    }
    const AnimationSchedule s = MakeSchedule(hi);
    info.format = hi.format;
    info.isAnimated = hi.animated;
    info.frameCount = hi.anim.kind == AnimationParse::Kind::None ? 1 : hi.frameCount;
    info.canvasWidth = hi.sourceWidth;
    info.canvasHeight = hi.sourceHeight;
    info.loopCount = s.loopCount;
    info.defaultImageParticipates = s.defaultImageParticipates;
    info.frameDurationsMs = s.durationsMs;
    std::uint64_t total = 0;
    for (const std::uint32_t d : s.durationsMs) total += d;
    info.totalDurationMs = static_cast<std::uint32_t>(std::min<std::uint64_t>(total, 0xFFFFFFFFull));
    return info;
}

DecodeOutcome decodeFile(const DecodeOptions& options) {
    const Clock::time_point start = Clock::now();
    DecodeOutcome out;
    Clock::time_point headerEnd = start;
    bool headerDone = false;

    const auto cancelled = [&options]() {
        return options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed);
    };
    const auto finishError = [&](ViewerError e) -> DecodeOutcome {
        out.ok = false;
        out.frame = DecodedFrame{};
        out.error = std::move(e);
        const Clock::time_point now = Clock::now();
        out.frame.decodeMs = MsBetween(start, now);
        out.headerMs = headerDone ? MsBetween(start, headerEnd) : out.frame.decodeMs;
        return out;
    };
    const auto finishSuccess = [&]() -> DecodeOutcome {
        out.ok = true;
        out.error = ViewerError{};
        const Clock::time_point now = Clock::now();
        out.frame.decodeMs = MsBetween(start, now);
        out.headerMs = MsBetween(start, headerEnd);
        return out;
    };

    if (cancelled()) return finishError(CancelledError());

    HeaderInfo hi;
    ViewerError headerError;
    if (!ReadHeader(options.path, /*validateContainer=*/true, hi, headerError)) {
        return finishError(std::move(headerError));
    }
    headerEnd = Clock::now();
    headerDone = true;
    if (cancelled()) return finishError(CancelledError());

    // 帧序号：静图仅接受 0 / kDefaultImageFrame；动画帧序号从 0 开始（0 = 首帧/首播放帧）。
    const bool hasAnimation = hi.anim.kind != AnimationParse::Kind::None;
    const std::uint32_t requestedFrame = options.frameIndex;
    std::uint32_t playableIndex = 0;
    bool useDefaultPoster = false;
    if (hasAnimation) {
        if (requestedFrame == kDefaultImageFrame) {
            if (hi.anim.kind == AnimationParse::Kind::Apng && !hi.anim.apng.defaultImageParticipates) {
                useDefaultPoster = true; // APNG 默认图不参与动画：返回海报静帧
            } else {
                playableIndex = 0;
            }
        } else if (requestedFrame >= hi.frameCount) {
            return finishError(MakeError(ViewerError::Code::DecodeFailed, L"帧序号无效",
                                         L"请求的帧序号 " + std::to_wstring(requestedFrame) +
                                             L" 超出动画帧数（共 " + std::to_wstring(hi.frameCount) + L" 帧）。"));
        } else {
            playableIndex = requestedFrame;
        }
    } else if (requestedFrame != 0 && requestedFrame != kDefaultImageFrame) {
        return finishError(MakeError(ViewerError::Code::DecodeFailed, L"帧序号无效",
                                     L"该图片不是多帧动画，无法请求帧序号 " + std::to_wstring(requestedFrame) + L"。"));
    }

    const DecodePlan plan =
        MakePlan(options.quality, hi.sourceWidth, hi.sourceHeight, options.targetWidth,
                 options.targetHeight, options.maxOutputPixels, options.allowLimitedPreview);
    if (plan.tooLarge) {
        return finishError(MakeError(
            ViewerError::Code::TooLarge, L"图片过大",
            L"图片像素数超过当前允许的输出上限，且未允许生成受限预览。请允许受限预览或缩小视图尺寸。"));
    }
    const std::uint64_t budget = options.maxOutputPixels == 0 ? 1 : options.maxOutputPixels;
    const std::uint64_t outPixels = static_cast<std::uint64_t>(plan.width) * plan.height;
    if (plan.width == 0 || plan.height == 0 || outPixels == 0 || outPixels > budget) {
        return finishError(OutOfMemoryError()); // 规划结果异常，保险处理
    }
    if (outPixels > std::numeric_limits<std::size_t>::max() / 4) {
        return finishError(OutOfMemoryError());
    }
    const std::uint64_t outBytes = outPixels * 4;
    if (outBytes > 0xFFFFFFFFull) {
        return finishError(MakeError(ViewerError::Code::TooLarge, L"图片过大",
                                     L"解码输出超过单次缓冲上限（4 GiB），无法安全解码。"));
    }
    if (cancelled()) return finishError(CancelledError());

    std::vector<std::uint8_t> pixels;
    try {
        pixels.resize(static_cast<std::size_t>(outBytes));
    } catch (const std::bad_alloc&) {
        return finishError(OutOfMemoryError());
    } catch (const std::length_error&) {
        return finishError(OutOfMemoryError());
    }
    const std::uint32_t stride = plan.width * 4;
    if (cancelled()) return finishError(CancelledError());

    if (!hasAnimation || useDefaultPoster) {
        // 既有静图管线（APNG 默认海报也走这里：WIC frame 0 即默认图）。
        bool decoded = false;
        const bool scaling = plan.width != hi.sourceWidth || plan.height != hi.sourceHeight;
        if (scaling) {
            const FastResult fast = TryScaledDecode(hi.factory.Get(), hi.frame.Get(), hi.orientation,
                                                    hi.rawWidth, hi.rawHeight, hi.hasAlpha, plan.width,
                                                    plan.height, stride, pixels.data(), options.cancel);
            if (fast == FastResult::Cancelled) return finishError(CancelledError());
            if (fast == FastResult::OutOfMemory) return finishError(OutOfMemoryError());
            decoded = fast == FastResult::Ok;
        }
        if (!decoded) {
            const HRESULT hr = DecodeRobust(hi.factory.Get(), hi.frame.Get(), hi.orientation, plan.width,
                                            plan.height, hi.sourceWidth, hi.sourceHeight, hi.hasAlpha,
                                            stride, pixels.data());
            if (FAILED(hr)) return finishError(ErrorFromHr(hr, hi.format));
        }
    } else {
        // 动画帧：先按容器规范合成“原始方向”的预乘画布，再按 EXIF 方向与 Fit/Detail 规划缩放输出。
        const std::uint64_t canvasPixels = static_cast<std::uint64_t>(hi.rawWidth) * hi.rawHeight;
        if (canvasPixels > kMaxIntermediatePixels) return finishError(AnimationTooLarge(hi.rawWidth, hi.rawHeight));
        std::vector<std::uint8_t> canvas;
        try {
            canvas.resize(static_cast<std::size_t>(canvasPixels) * 4);
        } catch (const std::bad_alloc&) {
            return finishError(OutOfMemoryError());
        } catch (const std::length_error&) {
            return finishError(OutOfMemoryError());
        }
        HRESULT hr = E_FAIL;
        try {
            if (hi.anim.kind == AnimationParse::Kind::Gif) {
                hr = ComposeGifFrame(hi.factory.Get(), hi.decoder.Get(), hi.anim.gif, playableIndex, canvas,
                                     options.cancel);
            } else if (hi.anim.kind == AnimationParse::Kind::Webp) {
                FileHandle animFile;
                DWORD animErr = 0;
                if (!animFile.Open(options.path, &animErr)) return finishError(OpenError(animErr, options.path));
                hr = ComposeWebpFrame(hi.factory.Get(), animFile, hi.anim.webp, playableIndex, canvas,
                                      options.cancel);
            } else if (hi.anim.kind == AnimationParse::Kind::Apng) {
                hr = ComposeApngFrame(hi.factory.Get(), hi.anim.apng, playableIndex, canvas, options.cancel);
            }
            if (SUCCEEDED(hr) && !cancelled()) {
                hr = FinishCanvasFrame(hi.factory.Get(), canvas, hi.rawWidth, hi.rawHeight, hi.orientation,
                                       hi.hasAlpha, plan.width, plan.height, stride, pixels.data());
            }
        } catch (const std::bad_alloc&) {
            return finishError(OutOfMemoryError()); // 帧缓冲/重建 PNG 分配失败
        } catch (const std::length_error&) {
            return finishError(OutOfMemoryError());
        }
        if (hr == E_ABORT) return finishError(CancelledError());
        if (cancelled()) return finishError(CancelledError());
        if (FAILED(hr)) return finishError(ErrorFromHr(hr, hi.format));
    }
    // “拷贝后”检查取消：若已取消则丢弃已解码像素，不能当作成功结果返回。
    if (cancelled()) return finishError(CancelledError());

    const AnimationSchedule schedule = MakeSchedule(hi);
    std::uint32_t frameDuration = 0;
    if (hasAnimation && !useDefaultPoster && hi.animated && playableIndex < schedule.durationsMs.size()) {
        frameDuration = schedule.durationsMs[playableIndex];
    }

    out.frame.quality = plan.quality;
    out.frame.meta.width = plan.width;
    out.frame.meta.height = plan.height;
    out.frame.meta.sourceWidth = hi.sourceWidth;
    out.frame.meta.sourceHeight = hi.sourceHeight;
    out.frame.meta.format = hi.format;
    out.frame.meta.orientation = hi.orientation;
    out.frame.meta.hasAlpha = HasNonOpaquePixel(pixels);
    out.frame.meta.limitedPreview = plan.limitedPreview;
    out.frame.meta.animated = hi.animated;
    out.frame.meta.frameCount = hasAnimation ? hi.frameCount : 1;
    out.frame.meta.frameIndex = useDefaultPoster ? kDefaultImageFrame : (hasAnimation ? playableIndex : 0);
    out.frame.meta.frameDurationMs = frameDuration;
    out.frame.stride = stride;
    out.frame.pixels = std::move(pixels);
    out.frame.limitedPreview = plan.limitedPreview;
    return finishSuccess();
}

} // namespace shijing::imaging
