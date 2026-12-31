#pragma once

#include "shijing/types.h"

namespace shijing::ui {

struct RenderColor {
    float r = 0, g = 0, b = 0, a = 1;
};

enum class CanvasBackground { Checkerboard, White, Black };

// 画布背景模式（照片外部区域）：
//   Neutral  使用 canvasBg 纯色（默认，保持既有行为）；
//   Cinema   纯黑影院；
//   Lightbox 纯白灯箱；
//   Ambient  使用顶部/中心柔光/底部三色的纵向环境光渐变；
//            backdrop 颜色默认透明（a=0）视为未设置，绘制时安全回退 canvasBg。
enum class CanvasBackdrop { Neutral, Cinema, Lightbox, Ambient };

struct RenderView {
    double scale = 1.0;
    double offsetX = 0.0;
    double offsetY = 0.0;
    float canvasW = 1.0f;
    float canvasH = 1.0f;
    bool hasImage = false;
    double imageW = 0.0;
    double imageH = 0.0;
    CanvasBackground background = CanvasBackground::Checkerboard;
    RenderColor canvasBg{};
    RenderColor checkerA{};
    RenderColor checkerB{};
    RenderColor matte{};
    CanvasBackdrop backdrop = CanvasBackdrop::Neutral;
    // 环境光三色：主窗口传入 renderer.ambientTop()/ambientBottom()/ambientGlow() 或过渡色。
    // 默认 a=0（未设置）；任一颜色无效/不可用时 Ambient 回退 canvasBg。
    RenderColor backdropTop{ 0.0f, 0.0f, 0.0f, 0.0f };
    RenderColor backdropBottom{ 0.0f, 0.0f, 0.0f, 0.0f };
    RenderColor backdropGlow{ 0.0f, 0.0f, 0.0f, 0.0f };
    // 0..1 的渐变强度：向 canvasBg 插值；0 或非有限值回退 canvasBg。
    float backdropStrength = 1.0f;
};

// 渲染所有者：所有 D3D11 / D2D 调用都在 UI 线程串行发生。
class CanvasRenderer {
public:
    CanvasRenderer() = default;
    ~CanvasRenderer();
    CanvasRenderer(const CanvasRenderer&) = delete;
    CanvasRenderer& operator=(const CanvasRenderer&) = delete;

    // 绑定 SwapChainPanel，失败时返回 false 并暴露 lastError()。
    bool attach(const winrt::Microsoft::UI::Xaml::Controls::SwapChainPanel& panel);
    void detach();
    bool resize(float pixelW, float pixelH, float compositionScaleX, float compositionScaleY);
    bool setFrame(const shijing::DecodedFrame& frame);
    void clearFrame();
    bool hasFrame() const { return hasFrame_; }
    const shijing::DecodedFrame& frame() const { return frame_; }
    void setView(const RenderView& view);
    // 仅在状态变化时调用；返回是否成功提交。设备丢失时内部尝试一次重建。
    bool render();
    void markDirty() { dirty_ = true; }
    bool dirty() const { return dirty_; }
    bool attached() const { return attached_; }
    const std::wstring& lastError() const { return lastError_; }
    std::uint64_t gpuBytes() const { return gpuBytes_; }
    std::uint64_t renderCount() const { return renderCount_; }
    // 恢复成功次数（真实错误恢复与测试注入恢复均计入）。
    std::uint64_t recoverCount() const { return recoverCount_; }
    // 已由 render() 处理的模拟设备丢失次数。
    std::uint64_t simulatedLossCount() const { return simulatedLossCount_; }
    // 测试注入：下一次 render() 模拟设备丢失并走 recoverDevice() 重建路径；仅在已附加时生效。
    bool simulateDeviceLossForTest();
    double lastDrawMs() const { return lastDrawMs_; }
    double lastPresentMs() const { return lastPresentMs_; }
    // 以当前帧与视图离屏重放 D2D 绘制并保存 PNG（验证/截图用，不改变交换链状态）。
    bool saveSnapshotPng(const std::wstring& path);

    // 当前帧的环境光（仅在 setFrame()/上传时由边缘采样计算一次）。
    // 含 alpha 的帧不可用；不可用时 ambientAvailable() 为 false，三色 getter 返回透明色（a=0）。
    bool ambientAvailable() const { return ambientAvailable_; }
    RenderColor ambientTop() const { return ambientAvailable_ ? ambientTop_ : RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f }; }
    RenderColor ambientBottom() const { return ambientAvailable_ ? ambientBottom_ : RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f }; }
    RenderColor ambientGlow() const { return ambientAvailable_ ? ambientGlow_ : RenderColor{ 0.0f, 0.0f, 0.0f, 0.0f }; }

private:
    bool createDevice();
    bool createSwapChain();
    bool createTarget();
    void destroyTarget();
    void destroyDevice();
    bool uploadFrame();
    void releaseImage();
    bool ensureCheckerBrush();
    bool ensureBackdropBrush(const RenderColor& top, const RenderColor& glow, const RenderColor& bottom);
    void computeAmbient();
    void resetAmbient();
    bool drawOnce();
    bool recoverDevice();

    winrt::Microsoft::UI::Xaml::Controls::SwapChainPanel panel_{ nullptr };
    winrt::com_ptr<ID3D11Device> d3dDevice_;
    winrt::com_ptr<ID3D11DeviceContext> d3dContext_;
    winrt::com_ptr<IDXGISwapChain1> swapChain_;
    winrt::com_ptr<IDXGISwapChain2> swapChain2_;
    winrt::com_ptr<ID2D1Factory1> d2dFactory_;
    winrt::com_ptr<ID2D1Device> d2dDevice_;
    winrt::com_ptr<ID2D1DeviceContext> d2dContext_;
    winrt::com_ptr<IDXGISurface> backBufferSurface_;
    winrt::com_ptr<ID2D1Bitmap1> targetBitmap_;
    winrt::com_ptr<ID2D1Bitmap> imageBitmap_;
    winrt::com_ptr<ID2D1Bitmap> checkerBitmap_;
    winrt::com_ptr<ID2D1BitmapBrush> checkerBrush_;
    RenderColor checkerBrushA_{}, checkerBrushB_{};
    float checkerBrushSize_ = 0.0f;
    winrt::com_ptr<ID2D1LinearGradientBrush> backdropBrush_;
    RenderColor backdropBrushTop_{ 0.0f, 0.0f, 0.0f, 0.0f };
    RenderColor backdropBrushGlow_{ 0.0f, 0.0f, 0.0f, 0.0f };
    RenderColor backdropBrushBottom_{ 0.0f, 0.0f, 0.0f, 0.0f };
    bool ambientComputed_ = false;
    bool ambientAvailable_ = false;
    RenderColor ambientTop_{ 0.0f, 0.0f, 0.0f, 0.0f };
    RenderColor ambientBottom_{ 0.0f, 0.0f, 0.0f, 0.0f };
    RenderColor ambientGlow_{ 0.0f, 0.0f, 0.0f, 0.0f };
    shijing::DecodedFrame frame_;
    RenderView view_;
    bool attached_ = false;
    bool hasFrame_ = false;
    bool dirty_ = true;
    float pixelW_ = 1.0f;
    float canvasW_ = 1.0f;
    float pixelH_ = 1.0f;
    float canvasH_ = 1.0f;
    float scaleX_ = 1.0f;
    float scaleY_ = 1.0f;
    std::uint64_t gpuBytes_ = 0;
    std::uint64_t renderCount_ = 0;
    std::uint64_t recoverCount_ = 0;
    std::uint64_t simulatedLossCount_ = 0;
    bool simulatedLossPending_ = false;
    double lastDrawMs_ = 0.0;
    double lastPresentMs_ = 0.0;
    std::wstring lastError_;
};

} // namespace shijing::ui
