#pragma once

#include "Ui/Theme.h"
#include "Widgets/Thumbnail.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace shijing::ui {

// 「流光」悬浮动态胶片带：透明底、固定槽位命中、虚拟化池化。
// 垂直布局（DIP，均相对 root 顶）：root 高 104；样式基线 y=96。
//   普通项高 34 → top 62；当前项高 48 → top 48；悬停项高 64 且上浮 8 → top 24。
//   相邻项按槽位距离平滑放大并上浮（+35%/+15%/+5%，上浮 8/4/2）。
// 拖动扫图预览高 120、底边 y=14（top=-106），向上溢出 root 边界悬浮在胶片带上方；
// 父级与祖先请不要设置 Clip / CornerRadius，否则预览会被裁剪。
class ThumbnailStrip {
public:
    static constexpr double kStripHeightDip = 104.0;

    ThumbnailStrip();
    ~ThumbnailStrip();
    ThumbnailStrip(const ThumbnailStrip&) = delete;
    ThumbnailStrip& operator=(const ThumbnailStrip&) = delete;

    winrt::Microsoft::UI::Xaml::FrameworkElement root() const { return root_; }
    void setRequester(ThumbnailRequester requester) { requester_ = std::move(requester); }
    void setOnSelect(std::function<void(int)> callback) { onSelect_ = std::move(callback); }
    // 拖动扫图：目标索引变化时实时回调；松开 / 取消 / 捕获丢失时吸附到最近目标并回调 onScrubEnd。
    void setOnScrub(std::function<void(int)> callback) { onScrub_ = std::move(callback); }
    void setOnScrubEnd(std::function<void(int)> callback) { onScrubEnd_ = std::move(callback); }
    void setPalette(const Palette& palette);
    void setEntries(const std::vector<FileEntry>& entries);
    void setCurrent(int index);
    void relayout();
    void setActive(bool active);
    void scrollToCurrent();
    // 减少动态效果：不做缓动（居中 / 吸附直接定位），并停用悬停波浪。
    void setMotion(bool reduce);
    // 悬停波浪开关（默认开启；减少动态效果开启或没有 UI 调度器时不启用）。
    void setHoverWave(bool enabled);
    // 约 104 DIP（普通项、当前项、悬停上浮余量）；拖动预览向上溢出 root。
    double stripHeight() const { return kStripHeightDip; }
    double verticalExtent() const { return kStripHeightDip; }

private:
    struct Cell {
        // 视觉宿主：底边中心缩放 + 上浮；不参与命中测试、不裁剪。
        winrt::Microsoft::UI::Xaml::Controls::Grid host{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Border shadow{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Border frame{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Image image{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::FontIcon placeholder{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::CompositeTransform transform{ nullptr };
        // 固定命中 / 自动化槽位（透明 Button，独立于视觉缩放，命中区域不随波浪变化）。
        winrt::Microsoft::UI::Xaml::Controls::Button hit{ nullptr };
        int boundIndex = -1;
        int styledCurrent = -1;
        int z = -1;
        std::uint64_t generation = 0;
        bool used = false;
        double aspect = 1.5;
        double baseWidth = 0.0;
        double height = 34.0;
        double lift = 0.0;
        std::shared_ptr<int> clickIndex;
    };

    Cell makeCell();
    void bindCell(Cell& cell, int index);
    void unbindCell(Cell& cell);
    void onThumbReady(std::uint64_t generation, const winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource& source, double aspect);
    void layoutVisible();
    void ensureVisibleRange();
    void updatePositions();
    void updateCellGeometry(Cell& cell, int index);
    void applyCellVisual(Cell& cell, int index);
    void snapVisuals();
    void refreshCurrentStyles();
    void refreshPalette();
    void updateClip();
    void updateScrims();
    void updateEdgeBrushes();
    void updatePreview(bool reload);
    void hidePreview();
    void updateHoverFromPoint(double x, double y, bool inside);
    void requestAnimation();
    void startTimer();
    void stopTimer();
    void onTick();
    void onSizeChanged(double width);
    void resetPointerState();
    void abortActivePress();
    void finishScrub();
    void updateScrub(double pointerX);
    void onPointerPressed(const winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs& e);
    void onPointerMoved(const winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs& e);
    void onPointerReleased(const winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs& e);
    void onPointerAborted();
    void onPointerExited();
    void onPointerHover(const winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs& e);
    double inset() const;
    double maxOffset() const;
    double desiredOffset(int index) const;
    double slotCenterX(int index) const;
    int targetIndexForOffset(double offset) const;
    int indexAtPoint(double x, double y) const;
    void targetFor(int index, double& outHeight, double& outLift) const;

    winrt::Microsoft::UI::Xaml::Controls::Grid root_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Canvas ribbon_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Border edgeLeft_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Border edgeRight_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Grid previewHost_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Border previewShadow_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Border previewFrame_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Image previewImage_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::FontIcon previewPlaceholder_{ nullptr };
    winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer timer_{ nullptr };

    std::vector<Cell> cells_;
    std::vector<int> indexToCell_;
    std::vector<FileEntry> entries_;
    std::vector<double> aspects_;
    ThumbnailRequester requester_;
    std::function<void(int)> onSelect_;
    std::function<void(int)> onScrub_;
    std::function<void(int)> onScrubEnd_;
    Palette palette_;
    int current_ = -1;
    double viewportW_ = 0.0;
    double scrollOffset_ = 0.0;
    double scrollTarget_ = 0.0;
    bool scrollAnimating_ = false;
    bool pendingCenter_ = false;
    bool active_ = false;
    bool reduceMotion_ = false;
    bool hoverWaveEnabled_ = true;
    bool hoverActive_ = false;
    double hoverX_ = 0.0;
    double hoverY_ = 0.0;
    double hoverStrength_ = 0.0;
    bool timerRunning_ = false;
    double lastTickMs_ = 0.0;
    bool pressed_ = false;
    bool pressMoved_ = false;
    bool scrubbing_ = false;
    bool pointerCaptured_ = false;
    std::uint32_t pressPointerId_ = 0;
    double pressX_ = 0.0;
    double pressY_ = 0.0;
    double dragStartScroll_ = 0.0;
    int pressIndex_ = -1;
    int lastScrubTarget_ = -1;
    int previewTarget_ = -1;
    int rangeFirst_ = -2;
    int rangeLast_ = -2;
    std::uint64_t entriesGeneration_ = 0;
    std::uint64_t nextGeneration_ = 1;
};

} // namespace shijing::ui
