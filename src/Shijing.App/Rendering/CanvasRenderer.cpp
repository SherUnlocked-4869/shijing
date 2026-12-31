#include "pch.h"
#include "Rendering/CanvasRenderer.h"

#include <chrono>
#include <cmath>
#include <cwchar>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml::Controls;

namespace shijing::ui {

namespace {
constexpr DXGI_FORMAT kSwapFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

std::wstring hrText(const wchar_t* what, HRESULT hr) {
    wchar_t buf[256];
    swprintf_s(buf, L"%s (0x%08X)", what, static_cast<unsigned>(hr));
    return buf;
}

D2D1_COLOR_F toD2D(RenderColor c) {
    return D2D1::ColorF(c.r, c.g, c.b, c.a);
}

UINT32 toBgra(RenderColor c) {
    auto ch = [](float v) -> UINT32 { return static_cast<UINT32>(std::lround(std::clamp(static_cast<double>(v), 0.0, 1.0) * 255.0)); };
    UINT32 r = ch(c.r), g = ch(c.g), b = ch(c.b), a = ch(c.a);
    return (a << 24) | (r << 16) | (g << 8) | b;
}
// ---- 画布背景 / 环境光 ----------------------------------------------------

constexpr float kAmbientNeutralSat = 0.06f; // 平均饱和度低于此值视为黑白/低饱和图，保持中性
constexpr float kAmbientMaxSat = 0.24f;     // 环境光饱和度上限（HSL），保持克制

struct Rgb { float r, g, b; };
struct Hsl { float h, s, l; };

bool finiteColor(const RenderColor& c) {
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::isfinite(c.a);
}

// canvasBg 清屏色：非有限值回退不透明黑，其余仅做范围钳制；有效输入与原行为完全一致。
RenderColor sanitizeSolid(RenderColor c) {
    if (!finiteColor(c)) return RenderColor{ 0.0f, 0.0f, 0.0f, 1.0f };
    c.r = std::clamp(c.r, 0.0f, 1.0f);
    c.g = std::clamp(c.g, 0.0f, 1.0f);
    c.b = std::clamp(c.b, 0.0f, 1.0f);
    c.a = std::clamp(c.a, 0.0f, 1.0f);
    return c;
}

// 环境光颜色有效性：有限且可见（默认 a=0 视为未设置）。
bool usableBackdropColor(const RenderColor& c) { return finiteColor(c) && c.a > 0.001f; }

Hsl rgbToHsl(float r, float g, float b) {
    const float mx = std::max({ r, g, b });
    const float mn = std::min({ r, g, b });
    const float l = (mx + mn) * 0.5f;
    const float d = mx - mn;
    if (d <= 1e-6f) return Hsl{ 0.0f, 0.0f, l };
    const float s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
    float h;
    if (mx == r) h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    else if (mx == g) h = (b - r) / d + 2.0f;
    else h = (r - g) / d + 4.0f;
    return Hsl{ h / 6.0f, std::clamp(s, 0.0f, 1.0f), l };
}

float hue2rgb(float p, float q, float t) {
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

Rgb hslToRgb(float h, float s, float l) {
    h = h - std::floor(h);
    if (s <= 0.0f) return Rgb{ l, l, l };
    const float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
    const float p = 2.0f * l - q;
    return Rgb{ hue2rgb(p, q, h + 1.0f / 3.0f), hue2rgb(p, q, h), hue2rgb(p, q, h - 1.0f / 3.0f) };
}

// 解析后的画布背景：clearColor 始终有效；gradient 为 true 时在 clearColor 之上铺环境光渐变。
// 渐变停止点：0 = 顶部亮色，0.46 = 中心柔光，1 = 底部深色（与 drawOnce 缓存画刷共用）。
struct ResolvedBackdrop {
    RenderColor clearColor{ 0.0f, 0.0f, 0.0f, 1.0f };
    bool gradient = false;
    RenderColor top{}, glow{}, bottom{};
};

constexpr float kBackdropGlowStop = 0.46f;

ResolvedBackdrop resolveBackdrop(const RenderView& view, bool ambientAvailable) {
    ResolvedBackdrop out;
    out.clearColor = sanitizeSolid(view.canvasBg);
    switch (view.backdrop) {
    case CanvasBackdrop::Cinema:
        out.clearColor = RenderColor{ 0.0f, 0.0f, 0.0f, 1.0f };
        return out;
    case CanvasBackdrop::Lightbox:
        out.clearColor = RenderColor{ 1.0f, 1.0f, 1.0f, 1.0f };
        return out;
    case CanvasBackdrop::Ambient: {
        // 帧不支持环境光（含 alpha / 未计算）或颜色未设置/无效 => 回退 canvasBg。
        if (!ambientAvailable || !usableBackdropColor(view.backdropTop) ||
            !usableBackdropColor(view.backdropBottom) || !usableBackdropColor(view.backdropGlow)) {
            break;
        }
        const float strength = std::isfinite(view.backdropStrength)
            ? std::clamp(view.backdropStrength, 0.0f, 1.0f) : 0.0f;
        if (strength <= 0.002f) break;
        // 颜色 alpha 与 backdropStrength 共同决定向 canvasBg 的过渡（alpha=1 且 strength=1 时为原色）。
        auto blend = [&out, strength](const RenderColor& c) -> RenderColor {
            const float t = std::clamp(c.a, 0.0f, 1.0f) * strength;
            const float r = out.clearColor.r + (std::clamp(c.r, 0.0f, 1.0f) - out.clearColor.r) * t;
            const float g = out.clearColor.g + (std::clamp(c.g, 0.0f, 1.0f) - out.clearColor.g) * t;
            const float b = out.clearColor.b + (std::clamp(c.b, 0.0f, 1.0f) - out.clearColor.b) * t;
            return RenderColor{ std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f), 1.0f };
        };
        out.top = blend(view.backdropTop);
        out.glow = blend(view.backdropGlow);
        out.bottom = blend(view.backdropBottom);
        out.gradient = true;
        return out;
    }
    case CanvasBackdrop::Neutral:
    default:
        break;
    }
    return out;
}

// 在任意 D2D 渲染目标（设备上下文或 WIC 离屏目标）上绘制背景；先清屏，再整屏铺一个线性渐变 brush。
template <typename Target>
void paintBackdrop(Target* rt, const ResolvedBackdrop& bg, float w, float h) {
    if (!rt) return;
    rt->Clear(toD2D(bg.clearColor));
    if (!bg.gradient || w <= 0.0f || h <= 0.0f) return;
    const D2D1_GRADIENT_STOP stops[3] = {
        { 0.0f, toD2D(bg.top) },
        { kBackdropGlowStop, toD2D(bg.glow) },
        { 1.0f, toD2D(bg.bottom) },
    };
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    if (FAILED(rt->CreateGradientStopCollection(stops, 3, collection.put()))) return;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props =
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, h));
    winrt::com_ptr<ID2D1LinearGradientBrush> brush;
    if (FAILED(rt->CreateLinearGradientBrush(&props, nullptr, collection.get(), brush.put()))) return;
    rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, w, h), brush.get());
}

// ---- 画布背景 / 环境光结束 ------------------------------------------------
} // namespace

CanvasRenderer::~CanvasRenderer() { detach(); }

bool CanvasRenderer::attach(const SwapChainPanel& panel) {
    detach();
    if (!panel) { lastError_ = L"画布面板为空"; return false; }
    panel_ = panel;
    attached_ = true;
    if (!createDevice() || !createSwapChain()) {
        detach();
        return false;
    }
    if (!resize(pixelW_, pixelH_, scaleX_, scaleY_)) {
        detach();
        return false;
    }
    if (hasFrame_ && !uploadFrame()) {
        lastError_ = L"渲染资源初始化时上传图像失败";
    }
    dirty_ = true;
    return true;
}

void CanvasRenderer::detach() {
    releaseImage();
    if (panel_) {
        try {
            winrt::com_ptr<ISwapChainPanelNative> native;
            if (SUCCEEDED(get_unknown(panel_)->QueryInterface(__uuidof(ISwapChainPanelNative), native.put_void()))) {
                native->SetSwapChain(nullptr);
            }
        } catch (...) {}
    }
    destroyTarget();
    if (swapChain2_) { swapChain2_ = nullptr; }
    swapChain_ = nullptr;
    d2dContext_ = nullptr;
    d2dDevice_ = nullptr;
    d2dFactory_ = nullptr;
    d3dContext_ = nullptr;
    d3dDevice_ = nullptr;
    checkerBitmap_ = nullptr;
    checkerBrush_ = nullptr;
    attached_ = false;
    simulatedLossPending_ = false;
    panel_ = nullptr;
    dirty_ = true;
}

bool CanvasRenderer::createDevice() {
    d3dDevice_ = nullptr; d3dContext_ = nullptr;
    d2dFactory_ = nullptr; d2dDevice_ = nullptr; d2dContext_ = nullptr;
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL actual{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                                   d3dDevice_.put(), &actual, d3dContext_.put());
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                               d3dDevice_.put(), &actual, d3dContext_.put());
    }
    if (FAILED(hr)) { lastError_ = hrText(L"无法创建 Direct3D 11 设备", hr); return false; }

    D2D1_FACTORY_OPTIONS fopts{};
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fopts, d2dFactory_.put_void());
    if (FAILED(hr)) { lastError_ = hrText(L"无法创建 Direct2D 工厂", hr); return false; }
    com_ptr<IDXGIDevice> dxgiDevice = d3dDevice_.as<IDXGIDevice>();
    if (!dxgiDevice) { lastError_ = L"无法取得 DXGI 设备"; return false; }
    hr = d2dFactory_->CreateDevice(dxgiDevice.get(), d2dDevice_.put());
    if (FAILED(hr)) { lastError_ = hrText(L"无法创建 Direct2D 设备", hr); return false; }
    hr = d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2dContext_.put());
    if (FAILED(hr)) { lastError_ = hrText(L"无法创建 Direct2D 上下文", hr); return false; }
    d2dContext_->SetDpi(96.0f, 96.0f);
    return true;
}

bool CanvasRenderer::createSwapChain() {
    swapChain_ = nullptr;
    swapChain2_ = nullptr;
    if (!panel_ || !d3dDevice_) return false;
    com_ptr<IDXGIFactory1> factory1;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(factory1.put()));
    if (FAILED(hr)) { lastError_ = hrText(L"无法创建 DXGI 工厂", hr); return false; }
    auto factory2 = factory1.try_as<IDXGIFactory2>();
    if (!factory2) { lastError_ = L"当前 DXGI 不支持合成交换链"; return false; }

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(std::max(1.0f, std::round(pixelW_)));
    desc.Height = static_cast<UINT>(std::max(1.0f, std::round(pixelH_)));
    desc.Format = kSwapFormat;
    desc.Stereo = FALSE;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    hr = factory2->CreateSwapChainForComposition(d3dDevice_.get(), &desc, nullptr, swapChain_.put());
    if (FAILED(hr)) {
        // 部分环境不接受预乘 alpha，退回不透明合成。
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        hr = factory2->CreateSwapChainForComposition(d3dDevice_.get(), &desc, nullptr, swapChain_.put());
    }
    if (FAILED(hr)) { lastError_ = hrText(L"无法创建合成交换链", hr); return false; }
    swapChain2_ = swapChain_.try_as<IDXGISwapChain2>();

    com_ptr<ISwapChainPanelNative> native;
    hr = get_unknown(panel_)->QueryInterface(__uuidof(ISwapChainPanelNative), native.put_void());
    if (FAILED(hr)) { lastError_ = hrText(L"无法取得 SwapChainPanel 本机接口", hr); return false; }
    native->SetSwapChain(swapChain_.get());
    return true;
}

void CanvasRenderer::destroyTarget() {
    if (d2dContext_) {
        d2dContext_->SetTarget(nullptr);
        if (checkerBrush_) { checkerBrush_ = nullptr; checkerBitmap_ = nullptr; }
    }
    // 渐变画刷绑定设备上下文，目标/设备重建时一并释放，下次绘制按键值重建。
    backdropBrush_ = nullptr;
    targetBitmap_ = nullptr;
    backBufferSurface_ = nullptr;
}

bool CanvasRenderer::createTarget() {
    if (!swapChain_ || !d2dContext_) return false;
    HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(backBufferSurface_.put()));
    if (FAILED(hr)) { lastError_ = hrText(L"无法取得交换链后台缓冲", hr); return false; }
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(kSwapFormat, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    hr = d2dContext_->CreateBitmapFromDxgiSurface(backBufferSurface_.get(), &props, targetBitmap_.put());
    if (FAILED(hr)) { lastError_ = hrText(L"无法创建 D2D 目标位图", hr); return false; }
    d2dContext_->SetTarget(targetBitmap_.get());
    d2dContext_->SetDpi(96.0f, 96.0f);
    checkerBrush_ = nullptr; checkerBitmap_ = nullptr;
    return true;
}

bool CanvasRenderer::resize(float pixelW, float pixelH, float compositionScaleX, float compositionScaleY) {
    pixelW_ = std::max(1.0f, pixelW);
    pixelH_ = std::max(1.0f, pixelH);
    scaleX_ = std::max(0.01f, compositionScaleX);
    scaleY_ = std::max(0.01f, compositionScaleY);
    canvasW_ = pixelW_ / scaleX_;
    canvasH_ = pixelH_ / scaleY_;
    if (!attached_ || !swapChain_ || !d2dContext_) return false;
    const UINT w = static_cast<UINT>(std::max(1.0f, std::round(pixelW_)));
    const UINT h = static_cast<UINT>(std::max(1.0f, std::round(pixelH_)));
    destroyTarget();
    HRESULT hr = swapChain_->ResizeBuffers(2, w, h, kSwapFormat, 0);
    if (FAILED(hr)) { lastError_ = hrText(L"调整交换链大小失败", hr); return false; }
    if (swapChain2_) {
        DXGI_MATRIX_3X2_F m{};
        m._11 = 1.0f / scaleX_;
        m._22 = 1.0f / scaleY_;
        m._12 = 0.0f; m._21 = 0.0f; m._31 = 0.0f; m._32 = 0.0f;
        swapChain2_->SetMatrixTransform(&m);
    }
    if (!createTarget()) return false;
    view_.canvasW = pixelW_;
    view_.canvasH = pixelH_;
    dirty_ = true;
    return true;
}

void CanvasRenderer::releaseImage() {
    imageBitmap_ = nullptr;
    gpuBytes_ = 0;
}

bool CanvasRenderer::setFrame(const DecodedFrame& frame) {
    if (frame.meta.width == 0 || frame.meta.height == 0 || frame.pixels.empty()) {
        hasFrame_ = false;
        frame_ = DecodedFrame{};
        releaseImage();
        resetAmbient();
        dirty_ = true;
        return false;
    }
    frame_ = frame;
    hasFrame_ = true;
    // 环境光只在换帧时做一次低成本边缘采样，绝不逐帧处理像素。
    computeAmbient();
    if (attached_ && d2dContext_) {
        if (!uploadFrame()) {
            hasFrame_ = false;
            resetAmbient();
            return false;
        }
    }
    dirty_ = true;
    return true;
}

void CanvasRenderer::clearFrame() {
    hasFrame_ = false;
    frame_ = DecodedFrame{};
    releaseImage();
    resetAmbient();
    dirty_ = true;
}

bool CanvasRenderer::uploadFrame() {
    releaseImage();
    if (!hasFrame_ || !d2dContext_) return true;
    const auto& m = frame_.meta;
    if (m.width == 0 || m.height == 0 || frame_.pixels.empty()) return false;
    const auto expected = static_cast<std::size_t>(frame_.stride) * m.height;
    if (expected > frame_.pixels.size()) { lastError_ = L"图像步长与缓冲大小不一致"; return false; }
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    HRESULT hr = d2dContext_->CreateBitmap(D2D1::SizeU(m.width, m.height), frame_.pixels.data(), frame_.stride, &props, imageBitmap_.put());
    if (FAILED(hr)) { lastError_ = hrText(L"上传图像纹理失败", hr); imageBitmap_ = nullptr; return false; }
    gpuBytes_ = frame_.stride * static_cast<std::uint64_t>(m.height);
    // 设备恢复后重新上传时若尚未采样（或需要重采样），在此补算一次。
    if (!ambientComputed_) computeAmbient();
    return true;
}

void CanvasRenderer::setView(const RenderView& view) {
    view_ = view;
    dirty_ = true;
}

bool CanvasRenderer::ensureCheckerBrush() {
    const float sq = std::max(4.0f, std::round(12.0f * scaleX_));
    const bool sameColors = checkerBrush_ && checkerBrushA_.r == view_.checkerA.r && checkerBrushA_.g == view_.checkerA.g &&
        checkerBrushA_.b == view_.checkerA.b && checkerBrushA_.a == view_.checkerA.a &&
        checkerBrushB_.r == view_.checkerB.r && checkerBrushB_.g == view_.checkerB.g &&
        checkerBrushB_.b == view_.checkerB.b && checkerBrushB_.a == view_.checkerB.a &&
        checkerBrushSize_ == sq;
    if (sameColors) return true;
    checkerBrush_ = nullptr; checkerBitmap_ = nullptr;
    const UINT n = static_cast<UINT>(std::max(2.0f, std::round(2.0f * sq)));
    const UINT half = n / 2;
    std::vector<UINT32> pixels(static_cast<std::size_t>(n) * n);
    const UINT32 a = toBgra(view_.checkerA), b = toBgra(view_.checkerB);
    for (UINT y = 0; y < n; ++y) {
        for (UINT x = 0; x < n; ++x) {
            const bool even = ((x < half) == (y < half));
            pixels[static_cast<std::size_t>(y) * n + x] = even ? a : b;
        }
    }
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    HRESULT hr = d2dContext_->CreateBitmap(D2D1::SizeU(n, n), pixels.data(), n * 4, &props, checkerBitmap_.put());
    if (FAILED(hr)) { lastError_ = hrText(L"创建棋盘格位图失败", hr); return false; }
    hr = d2dContext_->CreateBitmapBrush(checkerBitmap_.get(), nullptr, nullptr, checkerBrush_.put());
    if (FAILED(hr)) { lastError_ = hrText(L"创建棋盘格画刷失败", hr); return false; }
    checkerBrush_->SetExtendModeX(D2D1_EXTEND_MODE_WRAP);
    checkerBrush_->SetExtendModeY(D2D1_EXTEND_MODE_WRAP);
    checkerBrush_->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    checkerBrushA_ = view_.checkerA;
    checkerBrushB_ = view_.checkerB;
    checkerBrushSize_ = sq;
    return true;
}

bool CanvasRenderer::ensureBackdropBrush(const RenderColor& top, const RenderColor& glow, const RenderColor& bottom) {
    if (!d2dContext_) return false;
    auto same = [](const RenderColor& a, const RenderColor& b) {
        return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
    };
    if (backdropBrush_ && same(backdropBrushTop_, top) && same(backdropBrushGlow_, glow) && same(backdropBrushBottom_, bottom)) {
        return true;
    }
    backdropBrush_ = nullptr;
    const D2D1_GRADIENT_STOP stops[3] = {
        { 0.0f, toD2D(top) },
        { kBackdropGlowStop, toD2D(glow) },
        { 1.0f, toD2D(bottom) },
    };
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    HRESULT hr = d2dContext_->CreateGradientStopCollection(stops, 3, collection.put());
    if (FAILED(hr)) { lastError_ = hrText(L"创建环境光渐变停止点失败", hr); return false; }
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props =
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, pixelH_));
    hr = d2dContext_->CreateLinearGradientBrush(&props, nullptr, collection.get(), backdropBrush_.put());
    if (FAILED(hr)) { lastError_ = hrText(L"创建环境光渐变画刷失败", hr); return false; }
    backdropBrushTop_ = top;
    backdropBrushGlow_ = glow;
    backdropBrushBottom_ = bottom;
    return true;
}

void CanvasRenderer::resetAmbient() {
    ambientComputed_ = false;
    ambientAvailable_ = false;
    ambientTop_ = RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
    ambientBottom_ = RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
    ambientGlow_ = RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
}

// 低成本边缘采样环境光：仅在 setFrame()/上传时执行一次，最多约 2.7k 次像素读取（6×128×2 + 6×96×2）。
// 采样区域：顶部条带、底部条带（各占约 1/8 高度、最多 64 行，取 6 行 × 128 列）；
//           左侧条带、右侧条带（各占约 1/8 宽度、最多 64 列，取 6 列 × 96 行）。
// 生成：顶部亮色、底部深色、中心柔光色；HSL 饱和度上限 0.24，平均饱和度过低时保持中性灰阶。
void CanvasRenderer::computeAmbient() {
    ambientComputed_ = true;
    ambientAvailable_ = false;
    ambientTop_ = RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
    ambientBottom_ = RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
    ambientGlow_ = RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f };
    if (!hasFrame_) return;
    const auto& meta = frame_.meta;
    // 含透明像素的帧（格式声明或解码结果）不参与环境光，由调用方退回中性背景。
    if (meta.width == 0 || meta.height == 0 || meta.hasAlpha) return;
    const std::uint32_t W = meta.width, H = meta.height;
    const std::size_t stride = frame_.stride;
    if (stride < static_cast<std::size_t>(W) * 4) return;
    if (static_cast<std::size_t>(stride) * H > frame_.pixels.size()) return;
    const std::uint8_t* base = frame_.pixels.data();

    struct Acc { double r = 0.0, g = 0.0, b = 0.0, sat = 0.0; std::uint32_t n = 0; };
    bool opaque = true;
    auto take = [&](Acc& acc, std::uint32_t x, std::uint32_t y) {
        const std::uint8_t* p = base + static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) * 4;
        if (p[3] != 255) { opaque = false; return; } // BGRA8 预乘：非全不透明即视为透明帧
        const double b = p[0], g = p[1], r = p[2];
        acc.r += r; acc.g += g; acc.b += b; ++acc.n;
        const double mx = std::max({ r, g, b });
        const double mn = std::min({ r, g, b });
        acc.sat += (mx > 0.0) ? (mx - mn) / mx : 0.0;
    };
    auto sampleWithin = [](std::uint32_t start, std::uint32_t size, std::uint32_t idx, std::uint32_t count) -> std::uint32_t {
        if (count <= 1) return start + size / 2;
        if (size <= 1) return start;
        return start + static_cast<std::uint32_t>((static_cast<std::uint64_t>(idx) * (size - 1)) / (count - 1));
    };
    auto sampleSpan = [](std::uint32_t dim, std::uint32_t idx, std::uint32_t count) -> std::uint32_t {
        if (count <= 1 || dim <= 1) return dim / 2;
        return static_cast<std::uint32_t>((static_cast<std::uint64_t>(idx) * (dim - 1)) / (count - 1));
    };

    const std::uint32_t bandY = std::clamp<std::uint32_t>(H / 8u, 1u, 64u);
    const std::uint32_t bandX = std::clamp<std::uint32_t>(W / 8u, 1u, 64u);
    const std::uint32_t xCount = std::min<std::uint32_t>(W, 128u);
    const std::uint32_t yCount = std::min<std::uint32_t>(H, 96u);
    const std::uint32_t bandYCount = std::min<std::uint32_t>(bandY, 6u);
    const std::uint32_t bandXCount = std::min<std::uint32_t>(bandX, 6u);

    Acc topAcc, bottomAcc, sideAcc;
    for (std::uint32_t j = 0; j < bandYCount; ++j) {
        const std::uint32_t yTop = sampleWithin(0u, bandY, j, bandYCount);
        const std::uint32_t yBottom = sampleWithin(H - bandY, bandY, j, bandYCount);
        for (std::uint32_t i = 0; i < xCount; ++i) {
            const std::uint32_t x = sampleSpan(W, i, xCount);
            take(topAcc, x, yTop);
            take(bottomAcc, x, yBottom);
        }
    }
    for (std::uint32_t j = 0; j < yCount; ++j) {
        const std::uint32_t y = sampleSpan(H, j, yCount);
        for (std::uint32_t i = 0; i < bandXCount; ++i) {
            const std::uint32_t xl = sampleWithin(0u, bandX, i, bandXCount);
            const std::uint32_t xr = sampleWithin(W - bandX, bandX, i, bandXCount);
            take(sideAcc, xl, y);
            take(sideAcc, xr, y);
        }
    }
    if (!opaque || topAcc.n == 0 || bottomAcc.n == 0 || sideAcc.n == 0) return;

    auto rgb = [](double r, double g, double b, double n) -> Rgb {
        return Rgb{ static_cast<float>(r / n / 255.0), static_cast<float>(g / n / 255.0), static_cast<float>(b / n / 255.0) };
    };
    const Rgb topAvg = rgb(topAcc.r, topAcc.g, topAcc.b, topAcc.n);
    const Rgb bottomAvg = rgb(bottomAcc.r, bottomAcc.g, bottomAcc.b, bottomAcc.n);
    const Rgb glowAvg = rgb(topAcc.r + bottomAcc.r + sideAcc.r,
                            topAcc.g + bottomAcc.g + sideAcc.g,
                            topAcc.b + bottomAcc.b + sideAcc.b,
                            static_cast<double>(topAcc.n + bottomAcc.n + sideAcc.n));
    const double satSum = topAcc.sat + bottomAcc.sat + sideAcc.sat;
    const double satN = static_cast<double>(topAcc.n + bottomAcc.n + sideAcc.n);
    const float meanSat = satN > 0.0 ? static_cast<float>(satSum / satN) : 0.0f;
    const bool neutralImage = meanSat < kAmbientNeutralSat;

    auto shape = [neutralImage](const Rgb& c, float lBase, float lSpan, float lMin, float lMax, float satScale) -> Hsl {
        Hsl h = rgbToHsl(c.r, c.g, c.b);
        h.s = neutralImage ? 0.0f : std::min(h.s * satScale, kAmbientMaxSat);
        h.l = std::clamp(lBase + (h.l - 0.5f) * lSpan, lMin, lMax);
        return h;
    };
    Hsl top = shape(topAvg, 0.32f, 0.35f, 0.20f, 0.44f, 0.85f);
    Hsl glow = shape(glowAvg, 0.50f, 0.30f, 0.38f, 0.62f, 0.70f);
    Hsl bottom = shape(bottomAvg, 0.13f, 0.28f, 0.07f, 0.24f, 0.85f);
    // 顶部必须高于底部，中心柔光高于顶部，保证“上亮下深 + 克制中心提亮”。
    if (top.l < bottom.l + 0.08f) {
        const float mid = 0.5f * (top.l + bottom.l);
        top.l = std::min(0.50f, mid + 0.04f);
        bottom.l = std::max(0.06f, mid - 0.04f);
    }
    if (glow.l < top.l + 0.06f) glow.l = std::min(0.68f, top.l + 0.06f);
    auto colorOf = [](const Hsl& h) -> RenderColor {
        const Rgb c = hslToRgb(h.h, h.s, h.l);
        return RenderColor{ std::clamp(c.r, 0.0f, 1.0f), std::clamp(c.g, 0.0f, 1.0f), std::clamp(c.b, 0.0f, 1.0f), 1.0f };
    };
    ambientTop_ = colorOf(top);
    ambientGlow_ = colorOf(glow);
    ambientBottom_ = colorOf(bottom);
    ambientAvailable_ = true;
}
bool CanvasRenderer::drawOnce() {
    if (!d2dContext_ || !targetBitmap_ || !swapChain_) return false;
    const auto t0 = std::chrono::steady_clock::now();
    d2dContext_->BeginDraw();
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    // 背景先于照片绘制：清屏后用至多一个缓存线性渐变画刷整屏铺环境光（Neutral/Cinema/Lightbox 仅清屏）。
    const ResolvedBackdrop backdrop = resolveBackdrop(view_, ambientAvailable_);
    d2dContext_->Clear(toD2D(backdrop.clearColor));
    if (backdrop.gradient && ensureBackdropBrush(backdrop.top, backdrop.glow, backdrop.bottom)) {
        d2dContext_->FillRectangle(D2D1::RectF(0.0f, 0.0f, pixelW_, pixelH_), backdropBrush_.get());
    }

    if (view_.hasImage && hasFrame_ && imageBitmap_) {
        const float ix = static_cast<float>(view_.offsetX);
        const float iy = static_cast<float>(view_.offsetY);
        const float iw = static_cast<float>(view_.imageW * view_.scale);
        const float ih = static_cast<float>(view_.imageH * view_.scale);
        const D2D1_RECT_F imageRect = D2D1::RectF(ix, iy, ix + iw, iy + ih);
        const D2D1_RECT_F clipRect = D2D1::RectF(std::max(0.0f, ix), std::max(0.0f, iy),
                                                 std::min(pixelW_, ix + iw), std::min(pixelH_, iy + ih));
        if (clipRect.right > clipRect.left && clipRect.bottom > clipRect.top) {
            d2dContext_->PushAxisAlignedClip(&clipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            if (view_.background == CanvasBackground::Checkerboard) {
                if (ensureCheckerBrush() && checkerBrush_) {
                    const float cell = 2.0f * checkerBrushSize_;
                    float tx = std::fmod(ix, cell);
                    float ty = std::fmod(iy, cell);
                    if (tx > 0) tx -= cell;
                    if (ty > 0) ty -= cell;
                    checkerBrush_->SetTransform(D2D1::Matrix3x2F::Translation(tx, ty));
                    d2dContext_->FillRectangle(imageRect, checkerBrush_.get());
                }
            } else {
                com_ptr<ID2D1SolidColorBrush> solid;
                if (SUCCEEDED(d2dContext_->CreateSolidColorBrush(toD2D(view_.matte), solid.put()))) {
                    d2dContext_->FillRectangle(imageRect, solid.get());
                }
            }
            const auto interp = view_.scale < 0.75 ? D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC : D2D1_INTERPOLATION_MODE_LINEAR;
            d2dContext_->SetTransform(D2D1::Matrix3x2F::Scale(static_cast<float>(view_.scale), static_cast<float>(view_.scale)) *
                                      D2D1::Matrix3x2F::Translation(ix, iy));
            // Fit/Detail 帧可能已按目标尺寸缩放（frame.meta.width 小于 sourceWidth）；视口变换永远定义在源图像素坐标系中，
            // 因此纹理必须铺满“源像素矩形”，否则大图适屏时会只画到源尺寸的一部分，露出背景/棋盘格。
            const float dstW = static_cast<float>(view_.imageW > 0.0 ? view_.imageW : (frame_.meta.sourceWidth > 0 ? frame_.meta.sourceWidth : frame_.meta.width));
            const float dstH = static_cast<float>(view_.imageH > 0.0 ? view_.imageH : (frame_.meta.sourceHeight > 0 ? frame_.meta.sourceHeight : frame_.meta.height));
            d2dContext_->DrawBitmap(imageBitmap_.get(),
                                    D2D1::RectF(0.0f, 0.0f, dstW, dstH),
                                    1.0f, interp);
            d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
            d2dContext_->PopAxisAlignedClip();
        }
    }

    HRESULT hr = d2dContext_->EndDraw();
    if (FAILED(hr)) { lastError_ = hrText(L"Direct2D 绘制失败", hr); return false; }
    const auto t1 = std::chrono::steady_clock::now();
    lastDrawMs_ = std::chrono::duration<double, std::milli>(t1 - t0).count();
    // 交换链为双缓冲 FLIP_SEQUENTIAL：以 1 个垂直同步间隔提交，避免在遮挡/锁屏环境下队列堆积后阻塞更久。
    hr = swapChain_->Present(1, 0);
    const auto t2 = std::chrono::steady_clock::now();
    lastPresentMs_ = std::chrono::duration<double, std::milli>(t2 - t1).count();
    if (FAILED(hr)) { lastError_ = hrText(L"呈现交换链失败", hr); return false; }
    return true;
}

bool CanvasRenderer::recoverDevice() {
    if (!panel_) return false;
    releaseImage();
    destroyTarget();
    swapChain2_ = nullptr;
    swapChain_ = nullptr;
    const float pw = pixelW_, ph = pixelH_, sx = scaleX_, sy = scaleY_;
    const bool wasDirty = true; (void)wasDirty;
    // 释放旧的 D2D/D3D 资源后按当前尺寸重建。
    d2dContext_ = nullptr; d2dDevice_ = nullptr; d2dFactory_ = nullptr;
    d3dContext_ = nullptr; d3dDevice_ = nullptr;
    checkerBrush_ = nullptr; checkerBitmap_ = nullptr;
    // 设备重建后由 uploadFrame() 重新采样环境光颜色（同一帧，结果一致但状态重新建立）。
    ambientComputed_ = false;
    if (!createDevice()) return false;
    if (!createSwapChain()) return false;
    if (!resize(pw, ph, sx, sy)) return false;
    if (hasFrame_ && !uploadFrame()) return false;
    dirty_ = true;
    return true;
}

bool CanvasRenderer::simulateDeviceLossForTest() {
    // 只做标记，不在此处触碰 D3D/D2D；资源释放与重建统一在下一次 render()（UI 线程）完成。
    if (!attached_ || !panel_) return false;
    simulatedLossPending_ = true;
    dirty_ = true;
    return true;
}

bool CanvasRenderer::render() {
    if (!attached_) return false;
    const bool simulatedLoss = simulatedLossPending_;
    const bool resourcesReady = swapChain_ && targetBitmap_ && d2dContext_;
    if (!simulatedLoss && !dirty_) return resourcesReady;
    // 先消费本次请求；任何失败都把 dirty_ 留为 true，下一次 render() 可继续恢复/重绘，避免静默“成功”。
    dirty_ = false;
    if (simulatedLoss) {
        simulatedLossPending_ = false;
        ++simulatedLossCount_;
        lastError_.clear();
        // 释放 target/device/swapchain 并按当前尺寸、当前帧重建、重新上传。
        if (!recoverDevice()) { dirty_ = true; return false; }
        ++recoverCount_;
        dirty_ = false;
        if (drawOnce()) { ++renderCount_; return true; }
        dirty_ = true;
        return false;
    }
    if (resourcesReady && drawOnce()) { ++renderCount_; return true; }
    // 真实设备丢失（或资源未就绪）：走既有恢复路径，重建后重绘一次。
    if (!recoverDevice()) { dirty_ = true; return false; }
    ++recoverCount_;
    dirty_ = false;
    if (drawOnce()) { ++renderCount_; return true; }
    dirty_ = true;
    return false;
}

bool CanvasRenderer::saveSnapshotPng(const std::wstring& path) {
    if (!hasFrame_ || frame_.meta.width == 0 || frame_.meta.height == 0 || frame_.pixels.empty()) return false;
    try {
        const UINT w = static_cast<UINT>(std::max(1.0f, std::round(view_.canvasW > 1.0f ? view_.canvasW : pixelW_)));
        const UINT h = static_cast<UINT>(std::max(1.0f, std::round(view_.canvasH > 1.0f ? view_.canvasH : pixelH_)));
        winrt::com_ptr<IWICImagingFactory> wic;
        check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())));
        winrt::com_ptr<IWICBitmap> target;
        check_hresult(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, target.put()));
        winrt::com_ptr<ID2D1Factory> factory;
        check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, factory.put_void()));
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f, D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);
        winrt::com_ptr<ID2D1RenderTarget> rt;
        check_hresult(factory->CreateWicBitmapRenderTarget(target.get(), &props, rt.put()));
        D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        winrt::com_ptr<ID2D1Bitmap> image;
        check_hresult(rt->CreateBitmap(D2D1::SizeU(frame_.meta.width, frame_.meta.height), frame_.pixels.data(), frame_.stride, &bp, image.put()));

        RenderView v = view_;
        v.canvasW = static_cast<float>(w);
        v.canvasH = static_cast<float>(h);
        if (v.imageW <= 0.0) v.imageW = static_cast<double>(frame_.meta.sourceWidth ? frame_.meta.sourceWidth : frame_.meta.width);
        if (v.imageH <= 0.0) v.imageH = static_cast<double>(frame_.meta.sourceHeight ? frame_.meta.sourceHeight : frame_.meta.height);

        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        // 离屏快照与 drawOnce 使用同一套背景解析与渐变绘制（照片仍在其上）。
        paintBackdrop(rt.get(), resolveBackdrop(v, ambientAvailable_), static_cast<float>(w), static_cast<float>(h));
        if (v.hasImage || true) {
            const float ix = static_cast<float>(v.offsetX);
            const float iy = static_cast<float>(v.offsetY);
            const float iw = static_cast<float>(v.imageW * v.scale);
            const float ih = static_cast<float>(v.imageH * v.scale);
            const D2D1_RECT_F imageRect = D2D1::RectF(ix, iy, ix + iw, iy + ih);
            const D2D1_RECT_F clipRect = D2D1::RectF(std::max(0.0f, ix), std::max(0.0f, iy),
                                                     std::min(static_cast<float>(w), ix + iw), std::min(static_cast<float>(h), iy + ih));
            if (clipRect.right > clipRect.left && clipRect.bottom > clipRect.top) {
                rt->PushAxisAlignedClip(&clipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                if (v.background == CanvasBackground::Checkerboard) {
                    const float sq = std::max(4.0f, std::round(12.0f * (scaleX_ > 0.0f ? scaleX_ : 1.0f)));
                    const UINT n = static_cast<UINT>(std::max(4.0f, std::round(2.0f * sq)));
                    const UINT half = n / 2;
                    std::vector<UINT32> pixels(static_cast<std::size_t>(n) * n);
                    const UINT32 ca = toBgra(v.checkerA), cb = toBgra(v.checkerB);
                    for (UINT y = 0; y < n; ++y) for (UINT x = 0; x < n; ++x) pixels[static_cast<std::size_t>(y) * n + x] = (((x < half) == (y < half)) ? ca : cb);
                    winrt::com_ptr<ID2D1Bitmap> checker;
                    check_hresult(rt->CreateBitmap(D2D1::SizeU(n, n), pixels.data(), n * 4, &bp, checker.put()));
                    winrt::com_ptr<ID2D1BitmapBrush> brush;
                    check_hresult(rt->CreateBitmapBrush(checker.get(), nullptr, nullptr, brush.put()));
                    brush->SetExtendModeX(D2D1_EXTEND_MODE_WRAP);
                    brush->SetExtendModeY(D2D1_EXTEND_MODE_WRAP);
                    brush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                    const float cell = 2.0f * sq;
                    float tx = std::fmod(ix, cell);
                    float ty = std::fmod(iy, cell);
                    if (tx > 0) tx -= cell;
                    if (ty > 0) ty -= cell;
                    brush->SetTransform(D2D1::Matrix3x2F::Translation(tx, ty));
                    rt->FillRectangle(imageRect, brush.get());
                } else {
                    winrt::com_ptr<ID2D1SolidColorBrush> solid;
                    check_hresult(rt->CreateSolidColorBrush(toD2D(v.matte), solid.put()));
                    rt->FillRectangle(imageRect, solid.get());
                }
                const D2D1_BITMAP_INTERPOLATION_MODE interp = D2D1_BITMAP_INTERPOLATION_MODE_LINEAR;
                rt->SetTransform(D2D1::Matrix3x2F::Scale(static_cast<float>(v.scale), static_cast<float>(v.scale)) *
                                 D2D1::Matrix3x2F::Translation(ix, iy));
                const float dstW = static_cast<float>(v.imageW > 0.0 ? v.imageW : (frame_.meta.sourceWidth > 0 ? frame_.meta.sourceWidth : frame_.meta.width));
                const float dstH = static_cast<float>(v.imageH > 0.0 ? v.imageH : (frame_.meta.sourceHeight > 0 ? frame_.meta.sourceHeight : frame_.meta.height));
                rt->DrawBitmap(image.get(), D2D1::RectF(0.0f, 0.0f, dstW, dstH), 1.0f, interp);
                rt->SetTransform(D2D1::Matrix3x2F::Identity());
                rt->PopAxisAlignedClip();
            }
        }
        HRESULT hr = rt->EndDraw();
        if (FAILED(hr)) return false;

        const UINT stride = w * 4;
        std::vector<BYTE> pixels(static_cast<std::size_t>(stride) * h);
        WICRect rc{ 0, 0, static_cast<INT>(w), static_cast<INT>(h) };
        check_hresult(target->CopyPixels(&rc, stride, static_cast<UINT>(pixels.size()), pixels.data()));
        winrt::com_ptr<IWICStream> stream;
        check_hresult(wic->CreateStream(stream.put()));
        check_hresult(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
        winrt::com_ptr<IWICBitmapEncoder> encoder;
        check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()));
        check_hresult(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache));
        winrt::com_ptr<IWICBitmapFrameEncode> outFrame;
        winrt::com_ptr<IPropertyBag2> bag;
        check_hresult(encoder->CreateNewFrame(outFrame.put(), bag.put()));
        check_hresult(outFrame->Initialize(bag.get()));
        check_hresult(outFrame->SetSize(w, h));
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        check_hresult(outFrame->SetPixelFormat(&fmt));
        check_hresult(outFrame->WritePixels(h, stride, static_cast<UINT>(pixels.size()), pixels.data()));
        check_hresult(outFrame->Commit());
        check_hresult(encoder->Commit());
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace shijing::ui
