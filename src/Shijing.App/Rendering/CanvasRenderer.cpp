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
        dirty_ = true;
        return false;
    }
    frame_ = frame;
    hasFrame_ = true;
    if (attached_ && d2dContext_) {
        if (!uploadFrame()) {
            hasFrame_ = false;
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

bool CanvasRenderer::drawOnce() {
    if (!d2dContext_ || !targetBitmap_ || !swapChain_) return false;
    const auto t0 = std::chrono::steady_clock::now();
    d2dContext_->BeginDraw();
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2dContext_->Clear(toD2D(view_.canvasBg));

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
            d2dContext_->DrawBitmap(imageBitmap_.get(),
                                    D2D1::RectF(0.0f, 0.0f, static_cast<float>(frame_.meta.width), static_cast<float>(frame_.meta.height)),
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
        rt->Clear(toD2D(v.canvasBg));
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
                rt->DrawBitmap(image.get(), D2D1::RectF(0.0f, 0.0f, static_cast<float>(frame_.meta.width), static_cast<float>(frame_.meta.height)), 1.0f, interp);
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
