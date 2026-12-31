#pragma once

#include "Ui/Theme.h"
#include "Widgets/Thumbnail.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace shijing::ui {

// 照片墙样式。
//  Immersive：等尺寸方图裁切（UniformToFill），紧致间距，无卡片外框/底色，悬停时显示文件名。
//  Aspect：按缩略图原始宽高比做 justified 行排布（每行等高并填满可用宽度，最后一行左对齐）。
//  File：完整缩略图（Uniform）+ 文件名/格式/大小，素材管理模式。
enum class GridStyle { Immersive, Aspect, File };

// 虚拟化照片墙：只创建可见行 ±2 行的单元并复用池，不创建全量 UI。
class ImageGrid {
public:
    ImageGrid();
    ~ImageGrid();

    winrt::Microsoft::UI::Xaml::FrameworkElement root() const { return root_; }
    void setRequester(ThumbnailRequester requester) { requester_ = std::move(requester); }
    void setOnOpen(std::function<void(int)> callback) { onOpen_ = std::move(callback); }
    // 指针单击选中且选中项变化时触发；键盘 setCurrent 不触发（调用方自行维护焦点/信息面板）。
    void setOnSelectionChanged(std::function<void(int)> callback) { onSelectionChanged_ = std::move(callback); }
    void setPalette(const Palette& palette);
    void setEntries(const std::vector<FileEntry>& entries);
    void setCurrent(int index, bool ensureVisible = false);
    int current() const { return current_; }
    int count() const { return static_cast<int>(entries_.size()); }
    // 均匀网格返回列数；Aspect 样式返回首行项数（仅用于粗略的上下导航）。
    int columns() const { return columns_; }
    int rowOf(int index) const;
    void ensureVisible(int index);
    void setActive(bool active);
    void focusCurrent(bool ensureVisibleNow = true);
    double verticalOffset() const;
    void setVerticalOffset(double offset);
    void relayout();

    // 样式与显示选项。
    void setStyle(GridStyle style);
    GridStyle style() const { return style_; }
    void setShowFilenames(bool show);
    bool showFilenames() const { return showFilenames_; }
    // reduce=true：关闭悬停过渡与重排补间，直接落位（系统“减少动态效果”时调用）。
    void setMotion(bool reduce);
    bool motionReduced() const { return reduceMotion_; }

    // 列宽目标（DIP）：96–280，默认 160；Ctrl+滚轮经 adjustTargetColumnWidthAt/Wheel 调整。
    void setTargetColumnWidthDip(double dip);
    double targetColumnWidthDip() const { return targetColumnW_; }
    bool adjustTargetColumnWidthByWheel(double delta);
    // 以 root 坐标系中的指针位置为视觉锚点缩放列宽（delta 与滚轮一致：120 ≈ +12 DIP），
    // 尽量保持锚点下照片的屏幕位置稳定，并做平滑重排（reduceMotion 时直接落位）。
    bool adjustTargetColumnWidthAt(double delta, double anchorX, double anchorY);

    // 顶部可见锚点：当前顶部可见行首项的下标，以及滚动偏移相对其行顶的差值（可为负）。
    int topAnchorIndex() const;
    double topAnchorOffsetDip() const;
    // 恢复锚点：滚动到 rowTop(anchorIndex) + offsetWithinRowDip（夹紧到 [0, max]）。
    bool restoreAnchor(int anchorIndex, double offsetWithinRowDip);
    // 布局就绪后恢复锚点：还未测量/激活时挂起，待 SizeChanged/relayout/setActive 应用（避免夹紧到 0）。
    void requestAnchorRestore(int anchorIndex, double offsetWithinRowDip);
    double maxVerticalOffset() const;
    int visibleCellCount() const;
    int cellCount() const { return static_cast<int>(cells_.size()); }

    // 指定项照片（不含文件名/焦点环）在 root 坐标系中的矩形（DIP，含滚动偏移）。
    bool cellRectOf(int index, winrt::Windows::Foundation::Rect& rectInRoot);
    // 该索引最近一次收到的缩略图源：可见单元直接返回当前源，单元被回收后仍可从有界 LRU 缓存取回；
    // 尚未解码/不可见且已淘汰时返回 nullptr。
    winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource thumbnailOf(int index) const;
    // 该索引已知的原始宽高比（width / height）；收到缩略图回调后更新为真实值，未知时为 1.5。
    double aspectOf(int index) const;

private:
    struct Row {
        int first = 0;
        int count = 0;
        double top = 0.0;    // 行顶（内容坐标，已含边距）
        double height = 0.0; // 行高（照片/卡片高度，不含行间距）
    };
    struct Box {
        double x = 0.0;
        double y = 0.0;
        double w = 0.0;
        double h = 0.0;
    };
    struct Cell {
        winrt::Microsoft::UI::Xaml::Controls::Button button{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Grid content{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::RowDefinition mediaRow{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::RowDefinition captionRow{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Border cardBack{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Border photoArea{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Grid photoGrid{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Image image{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::FontIcon placeholder{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Border hoverOverlay{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::TextBlock nameOverlay{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::StackPanel caption{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::TextBlock captionName{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::TextBlock captionInfo{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::ScaleTransform scale{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::TranslateTransform translate{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::TranslateTransform nameTranslate{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::Animation::Storyboard hoverIn{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::Animation::Storyboard hoverOut{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::Animation::Storyboard reflow{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource thumbnail{ nullptr };
        int boundIndex = -1;
        std::uint64_t generation = 0;
        double canvasX = 0.0;
        double canvasY = 0.0;
        double reflowOldScreenX = 0.0;
        double reflowOldScreenY = 0.0;
        int reflowOldIndex = -1;
        bool hovered = false;
        bool hasSource = false;
    };

    std::unique_ptr<Cell> makeCell();
    void bindCell(Cell& cell, int index);
    void resetCellVisual(Cell& cell);
    void stopCellAnimations(Cell& cell);
    void applyCellState(Cell& cell);
    void applyCellGeometry(Cell& cell, const Box& box);
    void applyHoverVisual(Cell& cell, bool hovered, bool animate);
    void refreshAllCellVisuals();
    void buildCellAnimations(Cell& cell);
    winrt::Microsoft::UI::Xaml::Media::LinearGradientBrush makeHoverGradient() const;
    double restOpacity() const;

    void updateGeometry();
    void buildAspectLayout(int n, double& contentH);
    double targetRowHeight() const;
    std::wstring stableKeyOf(int index) const;
    bool recordAspect(const std::wstring& key, double aspect);
    void cacheThumbnail(const std::wstring& key, const winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource& source);
    winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource cachedThumbnail(const std::wstring& key) const;
    void scheduleAspectReflow();
    void settleAspectLayout();
    void ensureAspectTimer();
    int rowIndexForOffset(double y) const;
    void captureReflowOrigins(double oldOffset);
    void startReflowAnimation(Cell& cell, double dx, double dy);
    void layoutVisible(double topOverride = -1.0);
    void collapseAllCells();
    void relayoutPreservingAnchor();
    void relayoutPreservingAnchorAnimated(bool animate);
    bool changeColumnWidth(double nextTarget, bool pointerAnchor, double anchorX, double anchorY);
    void tryApplyPendingAnchor();
    void updateStableAnchorFromOffset(double offset);

    void ensureRing(std::size_t slot, winrt::Microsoft::UI::Xaml::Controls::Border& ring);
    void updateRings();
    void beginRingHide();
    void revealRingsNow();
    void ensureRingTimer();
    void onRingTimer();

    winrt::Microsoft::UI::Xaml::Controls::Grid root_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::ScrollViewer scroller_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Grid contentHost_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Canvas canvas_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Canvas ringLayer_{ nullptr };
    std::vector<winrt::Microsoft::UI::Xaml::Controls::Border> rings_;
    std::vector<std::unique_ptr<Cell>> cells_;
    std::vector<FileEntry> entries_;
    std::vector<Row> rows_;
    std::vector<Box> boxes_;
    std::unordered_map<std::wstring, double> aspects_;
    // 有界 LRU：最近绑定过的缩略图源（按 路径+版本 键保存），供 thumbnailOf 与单元复用时立即显示。
    std::unordered_map<std::wstring, winrt::Microsoft::UI::Xaml::Media::Imaging::SoftwareBitmapSource> thumbCache_;
    std::vector<std::wstring> thumbOrder_;
    ThumbnailRequester requester_;
    std::function<void(int)> onOpen_;
    std::function<void(int)> onSelectionChanged_;
    Palette palette_;
    GridStyle style_ = GridStyle::Immersive;
    bool showFilenames_ = true;
    bool reduceMotion_ = false;
    int current_ = -1;
    int columns_ = 4;
    double viewportW_ = 0.0;
    double viewportH_ = 0.0;
    double targetColumnW_ = 160.0;
    int pendingAnchorIndex_ = -1;
    double pendingAnchorOffsetDip_ = 0.0;
    // 逻辑锚点：跨多次 SizeChanged/relayout 保持同一顶部项与行内偏移（不依赖延迟生效的滚动值）。
    int stableAnchorIndex_ = -1;
    double stableAnchorOffsetDip_ = 0.0;
    bool pendingEnsureVisible_ = false;
    bool active_ = false;
    bool reflowAnimatePending_ = false;
    bool aspectLayoutDirty_ = false;
    bool hideRings_ = false;
    std::uint64_t nextGeneration_ = 1;
    winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer aspectTimer_{ nullptr };
    winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer ringTimer_{ nullptr };
};

} // namespace shijing::ui
