#include "pch.h"
#include "Widgets/ThumbnailStrip.h"
#include "Ui/Ui.h"

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Windows::Foundation;

namespace shijing::ui {
namespace {

// 布局常量（DIP，相对 root）：基线 y=96；普通 34 / 当前 48 / 悬停 64 且上浮 8。
constexpr double kBaseH = 34.0;
constexpr double kCurH = 48.0;
constexpr double kHoverH = 64.0;
constexpr double kLiftMax = 8.0;
constexpr double kSlotW = 62.0;
constexpr double kRibbonBottom = 96.0;
// 两端渐隐（等效 OpacityMask）：按单元中心到视口边缘的距离平滑衰减，叠层渐变作降级遮罩。
constexpr double kFadeW = 30.0;
constexpr std::uint8_t kEdgeScrimAlpha = 0;
// 拖动预览：高 120，底边 y=14（悬停最高视觉 top=24），向上悬浮并溢出 root。
constexpr double kPreviewH = 120.0;
constexpr double kPreviewTop = 14.0 - kPreviewH;
constexpr double kPreviewMinW = 72.0;
constexpr double kPreviewMaxW = 280.0;
constexpr double kHitTop = 14.0;
constexpr double kHoverZoneTop = 22.0;
constexpr int kPoolMargin = 5;
constexpr double kClickSlop = 4.0;
constexpr double kDragThreshold = 4.0;
constexpr double kDefaultAspect = 1.5;
constexpr double kMinAspect = 0.5;
constexpr double kMaxAspect = 2.4;

// 悬停波浪：槽位距离 d（0=正上方，1/2/3=相邻）处的放大倍率与上浮比例。
// 在整数槽位处取 +88%(=>64)/+35%/+15%/+5%/0 与 1/1/0.5/0.25/0，整数点之间平滑插值。
constexpr double kBoost[5] = { kHoverH / kBaseH - 1.0, 0.35, 0.15, 0.05, 0.0 };
constexpr double kLift[5] = { 1.0, 1.0, 0.5, 0.25, 0.0 };

double clampAspectValue(double aspect) {
    if (!std::isfinite(aspect) || aspect <= 0.05) return kDefaultAspect;
    return std::clamp(aspect, kMinAspect, kMaxAspect);
}

double smoothStep01(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

double kernelAt(const double (&table)[5], double d) {
    if (!std::isfinite(d)) return 0.0;
    d = std::abs(d);
    if (d >= 4.0) return 0.0;
    const int i = static_cast<int>(d);
    const double t = d - static_cast<double>(i);
    const double s = smoothStep01(t);
    return table[i] + (table[i + 1] - table[i]) * s;
}

double easeApproach(double current, double target, double dt, double tau) {
    return current + (target - current) * (1.0 - std::exp(-dt / tau));
}

winrt::Windows::Foundation::Point makePoint(double x, double y) {
    winrt::Windows::Foundation::Point p{};
    p.X = static_cast<float>(x);
    p.Y = static_cast<float>(y);
    return p;
}

LinearGradientBrush makeEdgeGradient(bool fromLeft, Color color) {
    LinearGradientBrush brush{};
    brush.StartPoint(makePoint(fromLeft ? 0.0 : 1.0, 0.5));
    brush.EndPoint(makePoint(fromLeft ? 1.0 : 0.0, 0.5));
    GradientStopCollection stops{};
    GradientStop a{};
    a.Offset(0.0);
    a.Color(withAlpha(color, kEdgeScrimAlpha));
    GradientStop b{};
    b.Offset(1.0);
    b.Color(withAlpha(color, 0));
    stops.Append(a);
    stops.Append(b);
    brush.GradientStops(stops);
    return brush;
}

} // namespace

// ============================================================ 构造 / 析构

ThumbnailStrip::ThumbnailStrip() : palette_(lightPalette()) {
    root_ = Grid{};
    root_.Height(kStripHeightDip);
    root_.HorizontalAlignment(HorizontalAlignment::Stretch);
    root_.VerticalAlignment(VerticalAlignment::Bottom);
    // 透明但可命中：整条区域接收指针（子视觉全部不参与命中测试）。
    root_.Background(makeBrush(withAlpha(palette_.primary, 0)));
    setRole(root_, L"bg:transparent");

    ribbon_ = Canvas{};
    ribbon_.IsHitTestVisible(false);
    ribbon_.HorizontalAlignment(HorizontalAlignment::Stretch);
    ribbon_.VerticalAlignment(VerticalAlignment::Top);
    root_.Children().Append(ribbon_);

    // 叠层渐变降级遮罩（逐项边缘淡出之外的兜底）；不参与命中，位于预览之下。
    edgeLeft_ = Border{};
    edgeLeft_.HorizontalAlignment(HorizontalAlignment::Left);
    edgeLeft_.VerticalAlignment(VerticalAlignment::Top);
    edgeLeft_.Margin(Thickness{ 0.0, kHitTop, 0.0, 0.0 });
    edgeLeft_.IsHitTestVisible(false);
    edgeLeft_.Visibility(Visibility::Collapsed);
    Canvas::SetZIndex(edgeLeft_, 40);
    root_.Children().Append(edgeLeft_);

    edgeRight_ = Border{};
    edgeRight_.HorizontalAlignment(HorizontalAlignment::Right);
    edgeRight_.VerticalAlignment(VerticalAlignment::Top);
    edgeRight_.Margin(Thickness{ 0.0, kHitTop, 0.0, 0.0 });
    edgeRight_.IsHitTestVisible(false);
    edgeRight_.Visibility(Visibility::Collapsed);
    Canvas::SetZIndex(edgeRight_, 40);
    root_.Children().Append(edgeRight_);

    // 拖动预览：高 120，悬浮在胶片带上方（向上溢出 root）；不参与命中。
    previewHost_ = Grid{};
    previewHost_.HorizontalAlignment(HorizontalAlignment::Left);
    previewHost_.VerticalAlignment(VerticalAlignment::Top);
    previewHost_.Width(kPreviewMinW);
    previewHost_.Height(kPreviewH);
    previewHost_.IsHitTestVisible(false);
    previewHost_.Visibility(Visibility::Collapsed);
    Canvas::SetZIndex(previewHost_, 60);

    previewShadow_ = Border{};
    previewShadow_.CornerRadius(CornerRadius{ 13, 13, 13, 13 });
    previewShadow_.Background(makeBrush(withAlpha(palette_.shadow, 115)));
    previewShadow_.Margin(Thickness{ -4.0, -2.0, -4.0, -6.0 });
    previewHost_.Children().Append(previewShadow_);

    previewFrame_ = Border{};
    previewFrame_.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    previewFrame_.Background(makeBrush(palette_.card));
    previewFrame_.BorderBrush(makeBrush(withAlpha(palette_.border, 150)));
    previewFrame_.BorderThickness(Thickness{ 1.0, 1.0, 1.0, 1.0 });

    Grid previewInner{};
    previewPlaceholder_ = makeIcon(L"\uE8B9", 26);
    previewPlaceholder_.Foreground(makeBrush(palette_.muted));
    previewPlaceholder_.Opacity(0.55);
    previewPlaceholder_.HorizontalAlignment(HorizontalAlignment::Center);
    previewPlaceholder_.VerticalAlignment(VerticalAlignment::Center);
    previewImage_ = Image{};
    previewImage_.Stretch(Stretch::UniformToFill);
    previewInner.Children().Append(previewPlaceholder_);
    previewInner.Children().Append(previewImage_);
    previewFrame_.Child(previewInner);
    previewHost_.Children().Append(previewFrame_);
    root_.Children().Append(previewHost_);

    root_.SizeChanged([this](auto&&, SizeChangedEventArgs const& args) {
        if (args.NewSize().Width > 1.0) onSizeChanged(args.NewSize().Width);
    });
    root_.Loaded([this](auto&&, RoutedEventArgs const&) {
        if (active_) relayout();
    });
    root_.PointerPressed([this](auto&&, PointerRoutedEventArgs const& e) { onPointerPressed(e); });
    root_.PointerMoved([this](auto&&, PointerRoutedEventArgs const& e) { onPointerMoved(e); });
    root_.PointerReleased([this](auto&&, PointerRoutedEventArgs const& e) { onPointerReleased(e); });
    root_.PointerCanceled([this](auto&&, PointerRoutedEventArgs const&) { onPointerAborted(); });
    root_.PointerCaptureLost([this](auto&&, PointerRoutedEventArgs const&) { onPointerAborted(); });
    root_.PointerExited([this](auto&&, PointerRoutedEventArgs const&) { onPointerExited(); });
    root_.PointerEntered([this](auto&&, PointerRoutedEventArgs const& e) { onPointerHover(e); });

    // 单次动画定时器：仅动画期间运行，收敛后自动 Stop；空闲不常驻。
    try {
        auto queue = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        if (queue) {
            timer_ = queue.CreateTimer();
            timer_.Interval(std::chrono::milliseconds(15));
            timer_.IsRepeating(true);
            timer_.Tick([this](auto&&, auto&&) { onTick(); });
        }
    } catch (...) {
        timer_ = nullptr;
    }

    updateEdgeBrushes();
}

ThumbnailStrip::~ThumbnailStrip() {
    stopTimer();
    timer_ = nullptr;
    // 不在析构时调用 ReleasePointerCaptures：窗口销毁期间释放指针捕获会让 WinUI 等待约 10 秒，
    // 析构/窗口销毁本身会由框架自动清理捕获。
}

// ============================================================ 公共接口

void ThumbnailStrip::setPalette(const Palette& palette) {
    palette_ = palette;
    refreshPalette();
}

void ThumbnailStrip::setEntries(const std::vector<FileEntry>& entries) {
    entries_ = entries;
    ++entriesGeneration_;
    resetPointerState();
    stopTimer();
    scrollAnimating_ = false;
    hoverStrength_ = 0.0;
    for (auto& cell : cells_) {
        cell.used = false;
        unbindCell(cell);
    }
    aspects_.assign(entries_.size(), kDefaultAspect);
    indexToCell_.assign(entries_.size(), -1);
    const int n = static_cast<int>(entries_.size());
    if (n == 0) current_ = -1;
    else if (current_ >= n) current_ = n - 1;
    scrollOffset_ = 0.0;
    scrollTarget_ = 0.0;
    pendingCenter_ = current_ >= 0;
    if (viewportW_ > 1.0 && current_ >= 0) {
        scrollOffset_ = scrollTarget_ = desiredOffset(current_);
        pendingCenter_ = false;
    }
    if (active_) {
        layoutVisible();
        updatePositions();
        snapVisuals();
    } else {
        updateScrims();
    }
}

void ThumbnailStrip::setCurrent(int index) {
    if (index < -1 || index >= static_cast<int>(entries_.size())) return;
    const bool changed = current_ != index;
    current_ = index;
    refreshCurrentStyles();
    if (!changed) return;
    if (current_ < 0) {
        pendingCenter_ = false;
        requestAnimation();
        return;
    }
    if (scrubbing_) {
        // 拖动中由手势控制位移；仅更新尺寸目标，避免与扫图抢滚动。
        requestAnimation();
        return;
    }
    scrollToCurrent();
}

void ThumbnailStrip::scrollToCurrent() {
    if (current_ < 0 || entries_.empty()) return;
    if (!active_ || viewportW_ < 1.0) {
        pendingCenter_ = true;
        return;
    }
    if (scrubbing_) return;
    const double dest = desiredOffset(current_);
    scrollTarget_ = dest;
    pendingCenter_ = false;
    if (reduceMotion_ || !timer_) {
        scrollOffset_ = dest;
        scrollAnimating_ = false;
        updatePositions();
        snapVisuals();
        return;
    }
    scrollAnimating_ = std::abs(dest - scrollOffset_) > 0.2;
    if (!scrollAnimating_) scrollOffset_ = dest;
    updatePositions();
    requestAnimation();
}

void ThumbnailStrip::relayout() {
    if (!active_) return;
    const double w = root_.ActualWidth();
    if (w < 2.0) return; // 等待 SizeChanged / Loaded
    onSizeChanged(w);
}

void ThumbnailStrip::setActive(bool active) {
    if (active_ == active) {
        if (active) relayout();
        return;
    }
    active_ = active;
    if (!active) {
        resetPointerState();
        stopTimer();
        scrollAnimating_ = false;
        for (auto& cell : cells_) {
            cell.used = false;
            unbindCell(cell);
        }
        pendingCenter_ = current_ >= 0;
        updateScrims();
        return;
    }
    pendingCenter_ = current_ >= 0;
    const double w = root_.ActualWidth();
    if (w > 1.0) viewportW_ = w;
    hoverActive_ = false;
    hoverStrength_ = 0.0;
    if (viewportW_ > 1.0) {
        updateClip();
        if (current_ >= 0 && !entries_.empty()) {
            scrollOffset_ = scrollTarget_ = desiredOffset(current_);
            pendingCenter_ = false;
        } else {
            scrollOffset_ = scrollTarget_ = 0.0;
        }
        scrollAnimating_ = false;
        layoutVisible();
        updatePositions();
        snapVisuals();
    }
}

void ThumbnailStrip::setMotion(bool reduce) {
    if (reduceMotion_ == reduce) return;
    reduceMotion_ = reduce;
    if (reduce) {
        hoverActive_ = false;
        if (scrollAnimating_) {
            scrollOffset_ = scrollTarget_;
            scrollAnimating_ = false;
        }
        snapVisuals();
    } else {
        requestAnimation();
    }
}

void ThumbnailStrip::setHoverWave(bool enabled) {
    if (hoverWaveEnabled_ == enabled) return;
    hoverWaveEnabled_ = enabled;
    if (!enabled) hoverActive_ = false;
    requestAnimation();
}

// ============================================================ 单元池与虚拟化

ThumbnailStrip::Cell ThumbnailStrip::makeCell() {
    Cell cell;
    cell.clickIndex = std::make_shared<int>(-1);

    // 视觉宿主（不参与命中；缩放/平移只影响视觉，不影响槽位）。
    cell.host = Grid{};
    cell.host.Height(kBaseH);
    cell.host.Width(kBaseH * kDefaultAspect);
    cell.host.HorizontalAlignment(HorizontalAlignment::Left);
    cell.host.VerticalAlignment(VerticalAlignment::Top);
    cell.host.IsHitTestVisible(false);
    cell.host.Visibility(Visibility::Collapsed);
    cell.transform = CompositeTransform{};
    cell.host.RenderTransform(cell.transform);

    cell.shadow = Border{};
    cell.shadow.CornerRadius(CornerRadius{ 9, 9, 9, 9 });
    cell.shadow.Background(makeBrush(withAlpha(palette_.shadow, 110)));
    cell.shadow.Margin(Thickness{ -2.0, -1.0, -2.0, -4.0 });
    cell.shadow.IsHitTestVisible(false);
    cell.shadow.Opacity(0.0);
    cell.host.Children().Append(cell.shadow);

    cell.frame = Border{};
    cell.frame.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    cell.frame.Background(makeBrush(palette_.subtle));
    cell.frame.BorderThickness(Thickness{ 1.0, 1.0, 1.0, 1.0 });
    cell.frame.BorderBrush(makeBrush(withAlpha(palette_.border, 120)));
    cell.frame.IsHitTestVisible(false);

    Grid inner{};
    cell.placeholder = makeIcon(L"\uE8B9", 16);
    cell.placeholder.Foreground(makeBrush(palette_.muted));
    cell.placeholder.Opacity(0.55);
    cell.placeholder.HorizontalAlignment(HorizontalAlignment::Center);
    cell.placeholder.VerticalAlignment(VerticalAlignment::Center);
    cell.image = Image{};
    cell.image.Stretch(Stretch::UniformToFill);
    cell.image.HorizontalAlignment(HorizontalAlignment::Stretch);
    cell.image.VerticalAlignment(VerticalAlignment::Stretch);
    inner.Children().Append(cell.placeholder);
    inner.Children().Append(cell.image);
    cell.frame.Child(inner);
    cell.host.Children().Append(cell.frame);
    Canvas::SetTop(cell.host, kRibbonBottom - kBaseH);
    ribbon_.Children().Append(cell.host);

    // 固定槽位：透明 Button 仅作为自动化/命中矩形载体（命中由 root 几何计算）。
    cell.hit = Button{};
    cell.hit.Width(kSlotW);
    cell.hit.Height(kStripHeightDip - kHitTop);
    cell.hit.Padding(Thickness{ 0.0, 0.0, 0.0, 0.0 });
    cell.hit.BorderThickness(Thickness{ 0.0, 0.0, 0.0, 0.0 });
    cell.hit.Background(makeBrush(withAlpha(palette_.primary, 0)));
    cell.hit.IsHitTestVisible(false);
    cell.hit.IsTabStop(false);
    cell.hit.UseSystemFocusVisuals(false);
    cell.hit.Visibility(Visibility::Collapsed);
    cell.hit.Click([this, idx = cell.clickIndex](auto&&, RoutedEventArgs const&) {
        if (!active_ || !onSelect_) return;
        const int i = *idx;
        if (i < 0 || i >= static_cast<int>(entries_.size())) return;
        const auto gen = entriesGeneration_;
        onSelect_(i);
        if (gen != entriesGeneration_) return;
        requestAnimation();
    });
    Canvas::SetTop(cell.hit, kHitTop);
    ribbon_.Children().Append(cell.hit);
    return cell;
}

void ThumbnailStrip::unbindCell(Cell& cell) {
    if (cell.boundIndex >= 0 && !cells_.empty()) {
        const int slot = static_cast<int>(&cell - cells_.data());
        const int old = cell.boundIndex;
        if (old >= 0 && old < static_cast<int>(indexToCell_.size()) && slot >= 0 && indexToCell_[old] == slot) {
            indexToCell_[old] = -1;
        }
    }
    cell.generation = ++nextGeneration_;
    cell.boundIndex = -1;
    cell.used = false;
    cell.styledCurrent = -1;
    cell.z = -1;
    cell.height = kBaseH;
    cell.lift = 0.0;
    if (cell.clickIndex) *cell.clickIndex = -1;
    if (cell.image) cell.image.Source(nullptr);
    if (cell.host) cell.host.Visibility(Visibility::Collapsed);
    if (cell.hit) cell.hit.Visibility(Visibility::Collapsed);
}

void ThumbnailStrip::bindCell(Cell& cell, int index) {
    cell.used = true;
    cell.boundIndex = index;
    cell.generation = ++nextGeneration_;
    cell.aspect = clampAspectValue(aspects_[static_cast<std::size_t>(index)]);
    cell.baseWidth = 0.0;
    cell.height = (index == current_) ? kCurH : kBaseH;
    cell.lift = 0.0;
    cell.styledCurrent = -1;
    cell.z = -1;
    if (cell.clickIndex) *cell.clickIndex = index;
    if (cell.image) cell.image.Source(nullptr);
    const auto& entry = entries_[static_cast<std::size_t>(index)];
    if (cell.hit) {
        ToolTipService::SetToolTip(cell.hit, box_value(hstring(entry.name)));
        Automation::AutomationProperties::SetName(cell.hit, hstring(L"缩略图 " + std::to_wstring(index + 1) + L" / " + std::to_wstring(entries_.size()) + L"：" + entry.name));
        Automation::AutomationProperties::SetHelpText(cell.hit, hstring(L"按 Enter 或单击切换到这张图片"));
        Automation::AutomationProperties::SetItemStatus(cell.hit, hstring(index == current_ ? L"已选中" : L"未选中"));
    }
    if (!requester_) return;
    const std::uint64_t gen = cell.generation;
    requester_(entry, 160, 160, [this, gen](SoftwareBitmapSource src, double aspect) {
        onThumbReady(gen, src, aspect);
    });
}

void ThumbnailStrip::onThumbReady(std::uint64_t generation, const SoftwareBitmapSource& source, double aspect) {
    if (!source) return;
    int slot = -1;
    for (int k = 0; k < static_cast<int>(cells_.size()); ++k) {
        if (cells_[static_cast<std::size_t>(k)].generation == generation) { slot = k; break; }
    }
    if (slot < 0) return;
    Cell& cell = cells_[static_cast<std::size_t>(slot)];
    const int idx = cell.boundIndex;
    if (idx < 0 || idx >= static_cast<int>(entries_.size())) return;
    cell.image.Source(source);
    const double a = clampAspectValue(aspect);
    if (idx < static_cast<int>(aspects_.size()) && std::abs(a - aspects_[static_cast<std::size_t>(idx)]) > 0.001) {
        aspects_[static_cast<std::size_t>(idx)] = a;
    }
    cell.aspect = a;
    if (cell.used && active_ && viewportW_ > 0.5) {
        updateCellGeometry(cell, idx);
        applyCellVisual(cell, idx);
    }
    if (previewHost_ && previewTarget_ == idx && previewHost_.Visibility() == Visibility::Visible) {
        updatePreview(true);
    }
    requestAnimation();
}

void ThumbnailStrip::layoutVisible() {
    if (!active_ || viewportW_ < 1.0 || entries_.empty()) {
        rangeFirst_ = -2;
        rangeLast_ = -2;
        for (auto& cell : cells_) {
            if (cell.boundIndex >= 0) {
                cell.used = false;
                unbindCell(cell);
            }
        }
        updateScrims();
        return;
    }
    for (auto& cell : cells_) cell.used = false;
    const int n = static_cast<int>(entries_.size());
    const int first = std::clamp(static_cast<int>(std::floor((scrollOffset_ - inset()) / kSlotW)) - kPoolMargin, 0, n - 1);
    const int last = std::clamp(static_cast<int>(std::ceil((scrollOffset_ + viewportW_ - inset()) / kSlotW)) + kPoolMargin, 0, n - 1);
    rangeFirst_ = first;
    rangeLast_ = last;
    for (int i = first; i <= last; ++i) {
        int slot = (i < static_cast<int>(indexToCell_.size())) ? indexToCell_[static_cast<std::size_t>(i)] : -1;
        if (slot < 0 || slot >= static_cast<int>(cells_.size()) || cells_[static_cast<std::size_t>(slot)].boundIndex != i) {
            slot = -1;
            for (int k = 0; k < static_cast<int>(cells_.size()); ++k) {
                if (!cells_[static_cast<std::size_t>(k)].used && cells_[static_cast<std::size_t>(k)].boundIndex < 0) { slot = k; break; }
            }
            if (slot < 0) {
                // 回收本轮尚未用到、且属于可见范围之外的旧单元。
                for (int k = 0; k < static_cast<int>(cells_.size()); ++k) {
                    auto& c = cells_[static_cast<std::size_t>(k)];
                    if (!c.used && c.boundIndex >= 0) {
                        unbindCell(c);
                        slot = k;
                        break;
                    }
                }
            }
            if (slot < 0) {
                cells_.push_back(makeCell());
                slot = static_cast<int>(cells_.size()) - 1;
            }
            auto& cell = cells_[static_cast<std::size_t>(slot)];
            cell.used = true;
            bindCell(cell, i);
            if (i < static_cast<int>(indexToCell_.size())) indexToCell_[static_cast<std::size_t>(i)] = slot;
        }
        auto& cell = cells_[static_cast<std::size_t>(slot)];
        cell.used = true;
        updateCellGeometry(cell, i);
        applyCellVisual(cell, i);
    }
    for (int k = 0; k < static_cast<int>(cells_.size()); ++k) {
        auto& c = cells_[static_cast<std::size_t>(k)];
        if (!c.used && c.boundIndex >= 0) unbindCell(c);
    }
    updateScrims();
}

void ThumbnailStrip::ensureVisibleRange() {
    if (!active_ || viewportW_ < 1.0 || entries_.empty()) return;
    const int n = static_cast<int>(entries_.size());
    const int first = std::clamp(static_cast<int>(std::floor((scrollOffset_ - inset()) / kSlotW)) - kPoolMargin, 0, n - 1);
    const int last = std::clamp(static_cast<int>(std::ceil((scrollOffset_ + viewportW_ - inset()) / kSlotW)) + kPoolMargin, 0, n - 1);
    if (first != rangeFirst_ || last != rangeLast_) layoutVisible();
}

// ============================================================ 几何

double ThumbnailStrip::inset() const {
    const double content = static_cast<double>(entries_.size()) * kSlotW;
    return std::max(0.0, (viewportW_ - content) * 0.5);
}

double ThumbnailStrip::maxOffset() const {
    const double content = static_cast<double>(entries_.size()) * kSlotW;
    return std::max(0.0, content - viewportW_);
}

double ThumbnailStrip::desiredOffset(int index) const {
    const double target = inset() + (static_cast<double>(index) + 0.5) * kSlotW - viewportW_ * 0.5;
    return std::clamp(target, 0.0, maxOffset());
}

double ThumbnailStrip::slotCenterX(int index) const {
    return inset() + (static_cast<double>(index) + 0.5) * kSlotW - scrollOffset_;
}

int ThumbnailStrip::targetIndexForOffset(double offset) const {
    const int n = static_cast<int>(entries_.size());
    if (n <= 0) return -1;
    const double raw = (viewportW_ * 0.5 + offset - inset()) / kSlotW - 0.5;
    const int i = static_cast<int>(std::llround(raw));
    return std::clamp(i, 0, n - 1);
}

int ThumbnailStrip::indexAtPoint(double x, double y) const {
    const int n = static_cast<int>(entries_.size());
    if (n <= 0 || viewportW_ < 1.0) return -1;
    if (y < kHoverZoneTop || y > kStripHeightDip + 2.0) return -1;
    const double local = x + scrollOffset_ - inset();
    if (local < 0.0 || local >= static_cast<double>(n) * kSlotW) return -1;
    const int i = static_cast<int>(std::floor(local / kSlotW));
    return std::clamp(i, 0, n - 1);
}

void ThumbnailStrip::targetFor(int index, double& outHeight, double& outLift) const {
    const double base = (index == current_) ? kCurH : kBaseH;
    double h = base;
    double lift = 0.0;
    const double strength = (hoverWaveEnabled_ && !reduceMotion_) ? std::clamp(hoverStrength_, 0.0, 1.0) : 0.0;
    if (strength > 0.0005 && viewportW_ > 0.5) {
        const double d = std::abs(hoverX_ - slotCenterX(index)) / kSlotW;
        if (d < 4.0) {
            h = std::min(kHoverH, base * (1.0 + strength * kernelAt(kBoost, d)));
            lift = strength * kLiftMax * kernelAt(kLift, d);
        }
    }
    outHeight = h;
    outLift = lift;
}

// ============================================================ 布局与视觉

void ThumbnailStrip::updateClip() {
    if (!ribbon_ || viewportW_ < 0.5) return;
    RectangleGeometry geo{ nullptr };
    if (auto existing = ribbon_.Clip()) geo = existing.try_as<RectangleGeometry>();
    if (!geo) {
        geo = RectangleGeometry{};
        ribbon_.Clip(geo);
    }
    winrt::Windows::Foundation::Rect r{};
    r.X = 0.0f;
    r.Y = 0.0f;
    r.Width = static_cast<float>(viewportW_);
    r.Height = static_cast<float>(kStripHeightDip);
    geo.Rect(r);
    ribbon_.Width(viewportW_);
    ribbon_.Height(kStripHeightDip);
}

void ThumbnailStrip::updateScrims() {
    if (!edgeLeft_ || !edgeRight_) return;
    if (!active_ || entries_.empty() || viewportW_ < 1.0) {
        edgeLeft_.Visibility(Visibility::Collapsed);
        edgeRight_.Visibility(Visibility::Collapsed);
        return;
    }
    const double contentW = static_cast<double>(entries_.size()) * kSlotW;
    const double contentLeft = inset() - scrollOffset_;
    const double contentRight = inset() + contentW - scrollOffset_;
    edgeLeft_.Width(kFadeW);
    edgeLeft_.Height(kStripHeightDip - kHitTop);
    edgeRight_.Width(kFadeW);
    edgeRight_.Height(kStripHeightDip - kHitTop);
    edgeLeft_.Visibility(contentLeft < -0.5 ? Visibility::Visible : Visibility::Collapsed);
    edgeRight_.Visibility(contentRight > viewportW_ + 0.5 ? Visibility::Visible : Visibility::Collapsed);
}

void ThumbnailStrip::updateEdgeBrushes() {
    if (edgeLeft_) edgeLeft_.Background(makeEdgeGradient(true, palette_.toolbar));
    if (edgeRight_) edgeRight_.Background(makeEdgeGradient(false, palette_.toolbar));
}

void ThumbnailStrip::updateCellGeometry(Cell& cell, int index) {
    if (!cell.host || viewportW_ < 0.5) return;
    const double center = slotCenterX(index);
    const double baseW = std::max(1.0, kBaseH * clampAspectValue(cell.aspect));
    if (std::abs(baseW - cell.baseWidth) > 0.01) {
        cell.baseWidth = baseW;
        cell.host.Width(baseW);
        cell.transform.CenterX(baseW * 0.5);
        cell.transform.CenterY(kBaseH);
    }
    Canvas::SetLeft(cell.host, center - cell.baseWidth * 0.5);
    if (cell.hit) Canvas::SetLeft(cell.hit, center - kSlotW * 0.5);
}

void ThumbnailStrip::applyCellVisual(Cell& cell, int index) {
    if (!cell.host || !active_ || viewportW_ < 0.5) return;
    const double cx = slotCenterX(index);
    // 1) 底边中心缩放 + 上浮（只动视觉，不动命中槽位）。
    const double scale = std::clamp(cell.height / kBaseH, 0.5, 3.0);
    if (std::abs(cell.transform.ScaleX() - scale) > 0.0005) {
        cell.transform.ScaleX(scale);
        cell.transform.ScaleY(scale);
    }
    if (std::abs(cell.transform.TranslateY() + cell.lift) > 0.01) {
        cell.transform.TranslateY(-cell.lift);
    }
    // 2) 两端柔和渐隐：按单元中心到视口边缘的距离平滑淡出（等效 OpacityMask，不依赖不存在的 UIElement.OpacityMask）。
    const double edgeDist = std::min(cx, viewportW_ - cx);
    const double fade = smoothStep01(std::clamp(edgeDist / kFadeW, 0.0, 1.0));
    const double halfW = 0.5 * cell.baseWidth * scale;
    const bool outside = (cx + halfW < -1.0) || (cx - halfW > viewportW_ + 1.0);
    const double op = outside ? 0.0 : fade;
    if (std::abs(cell.host.Opacity() - op) > 0.005) cell.host.Opacity(op);
    const auto hostVis = (outside || op <= 0.001) ? Visibility::Collapsed : Visibility::Visible;
    if (cell.host.Visibility() != hostVis) cell.host.Visibility(hostVis);
    if (cell.hit) {
        const auto hitVis = outside ? Visibility::Collapsed : Visibility::Visible;
        if (cell.hit.Visibility() != hitVis) cell.hit.Visibility(hitVis);
    }
    // 3) 当前项轻装饰：accent 细描边 + 柔和阴影；不抢眼。
    const int cur = (index == current_) ? 1 : 0;
    if (cell.styledCurrent != cur) {
        cell.styledCurrent = cur;
        const double t = cur ? 1.5 : 1.0;
        cell.frame.BorderThickness(Thickness{ t, t, t, t });
        cell.frame.BorderBrush(makeBrush(cur ? withAlpha(palette_.accent, 235) : withAlpha(palette_.border, 120)));
    }
    const double boostNorm = std::clamp((cell.height - kBaseH) / (kHoverH - kBaseH), 0.0, 1.0);
    const double shadowOp = std::min(0.8, (cur ? 0.42 : 0.0) + boostNorm * 0.38);
    if (std::abs(cell.shadow.Opacity() - shadowOp) > 0.01) cell.shadow.Opacity(shadowOp);
    // 4) 层叠：越高越靠上；当前项由高度本身自然优先。
    const int z = 10 + static_cast<int>(std::lround(cell.height * 10.0));
    if (cell.z != z) {
        cell.z = z;
        Canvas::SetZIndex(cell.host, z);
    }
}

void ThumbnailStrip::updatePositions() {
    if (!active_ || viewportW_ < 0.5) return;
    ensureVisibleRange();
    for (auto& cell : cells_) {
        if (!cell.used || cell.boundIndex < 0) continue;
        updateCellGeometry(cell, cell.boundIndex);
        applyCellVisual(cell, cell.boundIndex);
    }
    updateScrims();
    if (previewHost_ && previewHost_.Visibility() == Visibility::Visible && previewTarget_ >= 0) updatePreview(false);
}

void ThumbnailStrip::snapVisuals() {
    if (scrollAnimating_) {
        scrollOffset_ = scrollTarget_;
        scrollAnimating_ = false;
    }
    if (!timer_ || reduceMotion_) {
        hoverStrength_ = (hoverActive_ && hoverWaveEnabled_ && !reduceMotion_ && timer_) ? 1.0 : 0.0;
    }
    if (active_ && viewportW_ >= 0.5) {
        updatePositions();
        for (auto& cell : cells_) {
            if (!cell.used || cell.boundIndex < 0) continue;
            double th = kBaseH, tl = 0.0;
            targetFor(cell.boundIndex, th, tl);
            cell.height = th;
            cell.lift = tl;
            applyCellVisual(cell, cell.boundIndex);
        }
    }
    stopTimer();
}

void ThumbnailStrip::refreshCurrentStyles() {
    for (auto& cell : cells_) {
        if (!cell.hit || cell.boundIndex < 0) continue;
        const bool isCurrent = cell.boundIndex == current_;
        Automation::AutomationProperties::SetItemStatus(cell.hit, hstring(isCurrent ? L"已选中" : L"未选中"));
        cell.styledCurrent = -1;
        if (cell.used && active_ && viewportW_ > 0.5) applyCellVisual(cell, cell.boundIndex);
    }
}

void ThumbnailStrip::refreshPalette() {
    if (!root_) return;
    root_.Background(makeBrush(withAlpha(palette_.primary, 0)));
    for (auto& cell : cells_) {
        if (!cell.host) continue;
        cell.shadow.Background(makeBrush(withAlpha(palette_.shadow, 110)));
        cell.frame.Background(makeBrush(palette_.subtle));
        cell.placeholder.Foreground(makeBrush(palette_.muted));
        if (cell.hit) cell.hit.Background(makeBrush(withAlpha(palette_.primary, 0)));
        cell.styledCurrent = -1;
    }
    if (previewShadow_) previewShadow_.Background(makeBrush(withAlpha(palette_.shadow, 115)));
    if (previewFrame_) {
        previewFrame_.Background(makeBrush(palette_.card));
        previewFrame_.BorderBrush(makeBrush(withAlpha(palette_.border, 150)));
    }
    if (previewPlaceholder_) previewPlaceholder_.Foreground(makeBrush(palette_.muted));
    updateEdgeBrushes();
    for (auto& cell : cells_) {
        if (cell.used && cell.boundIndex >= 0) applyCellVisual(cell, cell.boundIndex);
    }
}

// ============================================================ 预览

void ThumbnailStrip::updatePreview(bool reload) {
    if (!previewHost_) return;
    const int target = previewTarget_;
    if (!active_ || target < 0 || target >= static_cast<int>(entries_.size()) || viewportW_ < 1.0) {
        hidePreview();
        return;
    }
    if (reload) {
        previewImage_.Source(nullptr);
        previewPlaceholder_.Visibility(Visibility::Visible);
        for (const auto& c : cells_) {
            if (c.boundIndex == target && c.used && c.image) {
                if (auto src = c.image.Source()) {
                    previewImage_.Source(src);
                    previewPlaceholder_.Visibility(Visibility::Collapsed);
                }
                break;
            }
        }
    }
    const double aspect = clampAspectValue(aspects_[static_cast<std::size_t>(target)]);
    const double w = std::clamp(kPreviewH * aspect, kPreviewMinW, kPreviewMaxW);
    const double cx = slotCenterX(target);
    const double maxLeft = std::max(6.0, viewportW_ - w - 6.0);
    const double left = std::clamp(cx - w * 0.5, 6.0, maxLeft);
    previewHost_.Width(w);
    previewHost_.Height(kPreviewH);
    previewHost_.Margin(Thickness{ left, kPreviewTop, 0.0, 0.0 });
    previewHost_.Visibility(Visibility::Visible);
}

void ThumbnailStrip::hidePreview() {
    previewTarget_ = -1;
    if (previewHost_) previewHost_.Visibility(Visibility::Collapsed);
    if (previewImage_) previewImage_.Source(nullptr);
    if (previewPlaceholder_) previewPlaceholder_.Visibility(Visibility::Visible);
}

// ============================================================ 悬停波浪与动画

void ThumbnailStrip::updateHoverFromPoint(double x, double y, bool inside) {
    if (!active_ || viewportW_ < 0.5) return;
    const bool over = inside && y >= kHoverZoneTop && y <= kStripHeightDip + 2.0 && x >= -2.0 && x <= viewportW_ + 2.0;
    const bool next = over && hoverWaveEnabled_ && !reduceMotion_ && !pressed_;
    hoverActive_ = next;
    hoverX_ = x;
    hoverY_ = y;
    if (hoverWaveEnabled_ && !reduceMotion_ && !timer_) hoverStrength_ = next ? 1.0 : 0.0;
    requestAnimation();
}

void ThumbnailStrip::requestAnimation() {
    if (!active_) {
        stopTimer();
        return;
    }
    if (reduceMotion_ || !timer_) {
        snapVisuals();
        return;
    }
    bool needed = scrollAnimating_;
    if (!needed) {
        const double hoverTarget = (hoverActive_ && hoverWaveEnabled_) ? 1.0 : 0.0;
        if (std::abs(hoverStrength_ - hoverTarget) > 0.0005) needed = true;
    }
    if (!needed) {
        for (const auto& cell : cells_) {
            if (!cell.used || cell.boundIndex < 0) continue;
            double th = kBaseH, tl = 0.0;
            targetFor(cell.boundIndex, th, tl);
            if (std::abs(cell.height - th) > 0.03 || std::abs(cell.lift - tl) > 0.03) { needed = true; break; }
        }
    }
    if (needed) startTimer();
    else stopTimer();
}

void ThumbnailStrip::startTimer() {
    if (timerRunning_ || !timer_ || !active_) return;
    lastTickMs_ = steadyMs();
    timerRunning_ = true;
    try {
        timer_.Start();
    } catch (...) {
        timerRunning_ = false;
    }
}

void ThumbnailStrip::stopTimer() {
    if (timerRunning_ && timer_) {
        try { timer_.Stop(); } catch (...) {}
    }
    timerRunning_ = false;
}

void ThumbnailStrip::onTick() {
    if (!timerRunning_) return;
    if (!active_) {
        stopTimer();
        return;
    }
    if (reduceMotion_) {
        snapVisuals();
        return;
    }
    const double now = steadyMs();
    double dt = (now - lastTickMs_) * 0.001;
    lastTickMs_ = now;
    if (!std::isfinite(dt) || !(dt > 0.0)) dt = 0.015;
    dt = std::clamp(dt, 0.004, 0.05);
    bool animating = false;

    // 悬停强度（指针进出时淡入淡出；指针在带内移动时强度保持 1）。
    const double hoverTarget = (hoverActive_ && hoverWaveEnabled_) ? 1.0 : 0.0;
    if (std::abs(hoverTarget - hoverStrength_) > 0.0005) {
        hoverStrength_ = easeApproach(hoverStrength_, hoverTarget, dt, 0.06);
        if (std::abs(hoverTarget - hoverStrength_) < 0.002) hoverStrength_ = hoverTarget;
        else animating = true;
    } else {
        hoverStrength_ = hoverTarget;
    }

    // 当前项居中：单一目标、指数逼近，不排队、可随时改目标。
    if (scrollAnimating_) {
        const double diff = scrollTarget_ - scrollOffset_;
        if (std::abs(diff) < 0.3) {
            scrollOffset_ = scrollTarget_;
            scrollAnimating_ = false;
            updatePositions();
        } else {
            scrollOffset_ += diff * (1.0 - std::exp(-dt / 0.08));
            updatePositions();
            animating = true;
        }
    }

    const double k = 1.0 - std::exp(-dt / 0.05);
    for (auto& cell : cells_) {
        if (!cell.used || cell.boundIndex < 0) continue;
        double th = kBaseH, tl = 0.0;
        targetFor(cell.boundIndex, th, tl);
        cell.height += (th - cell.height) * k;
        if (std::abs(th - cell.height) < 0.02) cell.height = th;
        else animating = true;
        cell.lift += (tl - cell.lift) * k;
        if (std::abs(tl - cell.lift) < 0.02) cell.lift = tl;
        else animating = true;
        applyCellVisual(cell, cell.boundIndex);
    }

    if (!animating) {
        // 归一化后停表：空闲不常驻定时器。
        for (auto& cell : cells_) {
            if (!cell.used || cell.boundIndex < 0) continue;
            double th = kBaseH, tl = 0.0;
            targetFor(cell.boundIndex, th, tl);
            if (cell.height != th || cell.lift != tl) {
                cell.height = th;
                cell.lift = tl;
                applyCellVisual(cell, cell.boundIndex);
            }
        }
        stopTimer();
    }
}

void ThumbnailStrip::onSizeChanged(double width) {
    if (width < 1.0) return;
    viewportW_ = width;
    if (!active_) return;
    updateClip();
    if (scrubbing_) {
        scrollOffset_ = std::clamp(scrollOffset_, 0.0, maxOffset());
        scrollTarget_ = scrollOffset_;
        scrollAnimating_ = false;
    } else if (current_ >= 0 && !entries_.empty()) {
        scrollOffset_ = scrollTarget_ = desiredOffset(current_);
        scrollAnimating_ = false;
        pendingCenter_ = false;
    } else {
        scrollOffset_ = 0.0;
        scrollTarget_ = 0.0;
        scrollAnimating_ = false;
    }
    layoutVisible();
    updatePositions();
    requestAnimation();
}

// ============================================================ 指针：点击选择 / 拖动扫图

void ThumbnailStrip::resetPointerState() {
    pressed_ = false;
    pressMoved_ = false;
    scrubbing_ = false;
    pointerCaptured_ = false;
    pressIndex_ = -1;
    lastScrubTarget_ = -1;
    hoverActive_ = false;
    hoverStrength_ = 0.0;
    try {
        if (root_) root_.ReleasePointerCaptures();
    } catch (...) {}
    hidePreview();
}

void ThumbnailStrip::onPointerPressed(PointerRoutedEventArgs const& e) {
    if (!active_ || entries_.empty() || viewportW_ < 1.0) return;
    const auto point = e.GetCurrentPoint(root_);
    if (e.Pointer().PointerDeviceType() == winrt::Microsoft::UI::Input::PointerDeviceType::Mouse &&
        (point.Properties().IsRightButtonPressed() || !point.Properties().IsLeftButtonPressed())) {
        return;
    }
    if (pressed_) abortActivePress(); // 防御性清理（不遗留捕获/预览）
    scrollAnimating_ = false;
    scrollTarget_ = scrollOffset_;
    pressed_ = true;
    pressMoved_ = false;
    scrubbing_ = false;
    pointerCaptured_ = false;
    pressPointerId_ = e.Pointer().PointerId();
    pressX_ = point.Position().X;
    pressY_ = point.Position().Y;
    dragStartScroll_ = scrollOffset_;
    pressIndex_ = indexAtPoint(pressX_, pressY_);
    lastScrubTarget_ = -1;
    try {
        pointerCaptured_ = root_.CapturePointer(e.Pointer());
    } catch (...) {
        pointerCaptured_ = false;
    }
    e.Handled(true);
}

void ThumbnailStrip::onPointerMoved(PointerRoutedEventArgs const& e) {
    if (!root_) return;
    const auto pos = e.GetCurrentPoint(root_).Position();
    if (pressed_ && e.Pointer().PointerId() == pressPointerId_) {
        const double dx = pos.X - pressX_;
        const double dy = pos.Y - pressY_;
        if (!scrubbing_) {
            if (std::abs(dx) > kClickSlop || std::abs(dy) > kClickSlop) pressMoved_ = true;
            if (std::abs(dx) > kDragThreshold && maxOffset() > 0.5) {
                scrubbing_ = true;
                pressMoved_ = true;
                hoverActive_ = false;
                scrollAnimating_ = false;
                lastScrubTarget_ = -1;
                updateScrub(pos.X);
                requestAnimation();
                e.Handled(true);
            }
        } else {
            updateScrub(pos.X);
            e.Handled(true);
        }
        return;
    }
    if (!pressed_) updateHoverFromPoint(pos.X, pos.Y, true);
}

void ThumbnailStrip::onPointerReleased(PointerRoutedEventArgs const& e) {
    if (!pressed_ || e.Pointer().PointerId() != pressPointerId_) return;
    const auto pos = e.GetCurrentPoint(root_).Position();
    const bool moved = pressMoved_ || std::abs(pos.X - pressX_) > kClickSlop || std::abs(pos.Y - pressY_) > kClickSlop;
    const bool wasScrubbing = scrubbing_;
    const int clickIndex = pressIndex_;
    pressed_ = false;
    pressMoved_ = false;
    scrubbing_ = false;
    pressIndex_ = -1;
    pointerCaptured_ = false;
    try { root_.ReleasePointerCapture(e.Pointer()); } catch (...) {}
    if (wasScrubbing) {
        finishScrub();
    } else if (!moved && clickIndex >= 0 && clickIndex < static_cast<int>(entries_.size()) && onSelect_) {
        const auto gen = entriesGeneration_;
        onSelect_(clickIndex);
        if (gen != entriesGeneration_) return;
        requestAnimation();
    } else {
        hoverActive_ = false;
        requestAnimation();
    }
    e.Handled(true);
}

void ThumbnailStrip::onPointerHover(PointerRoutedEventArgs const& e) {
    if (!root_ || pressed_) return;
    const auto pos = e.GetCurrentPoint(root_).Position();
    updateHoverFromPoint(pos.X, pos.Y, true);
}

void ThumbnailStrip::onPointerExited() {
    if (pressed_ && scrubbing_ && !pointerCaptured_) {
        abortActivePress();
        return;
    }
    hoverActive_ = false;
    requestAnimation();
}

void ThumbnailStrip::onPointerAborted() {
    if (!pressed_) return;
    abortActivePress();
}

void ThumbnailStrip::abortActivePress() {
    if (!pressed_) return;
    const bool wasScrubbing = scrubbing_;
    pressed_ = false;
    pressMoved_ = false;
    scrubbing_ = false;
    pressIndex_ = -1;
    pointerCaptured_ = false;
    try {
        if (root_) root_.ReleasePointerCaptures();
    } catch (...) {}
    hoverActive_ = false;
    if (wasScrubbing) finishScrub();
    else {
        hidePreview();
        requestAnimation();
    }
}

void ThumbnailStrip::updateScrub(double pointerX) {
    const double dest = std::clamp(dragStartScroll_ - (pointerX - pressX_), 0.0, maxOffset());
    if (std::abs(dest - scrollOffset_) > 0.01) {
        scrollOffset_ = dest;
        scrollTarget_ = dest;
        updatePositions();
    }
    const int target = targetIndexForOffset(scrollOffset_);
    if (target >= 0 && target != lastScrubTarget_) {
        lastScrubTarget_ = target;
        previewTarget_ = target;
        updatePreview(true);
        requestAnimation();
        if (onScrub_) {
            const auto gen = entriesGeneration_;
            onScrub_(target);
            if (gen != entriesGeneration_) return;
        }
    } else if (previewHost_ && previewHost_.Visibility() == Visibility::Visible) {
        updatePreview(false);
    }
}

void ThumbnailStrip::finishScrub() {
    const int target = lastScrubTarget_;
    lastScrubTarget_ = -1;
    hidePreview();
    if (target < 0 || target >= static_cast<int>(entries_.size())) {
        hoverActive_ = false;
        requestAnimation();
        return;
    }
    const double dest = desiredOffset(target);
    const double old = scrollOffset_;
    scrollTarget_ = dest;
    if (reduceMotion_ || !timer_) {
        scrollOffset_ = dest;
        scrollAnimating_ = false;
    } else {
        scrollAnimating_ = std::abs(dest - old) > 0.2;
        if (!scrollAnimating_) scrollOffset_ = dest;
    }
    if (std::abs(scrollOffset_ - old) > 0.001) updatePositions();
    else updateScrims();
    if (scrollAnimating_) startTimer();
    if (onScrubEnd_) {
        const auto gen = entriesGeneration_;
        onScrubEnd_(target);
        if (gen != entriesGeneration_) return;
    }
    hoverActive_ = false;
    requestAnimation();
}

} // namespace shijing::ui
