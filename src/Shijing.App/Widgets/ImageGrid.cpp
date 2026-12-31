#include "pch.h"
#include <winrt/Microsoft.UI.Xaml.Media.Animation.h>

#include "Widgets/ImageGrid.h"
#include "Ui/FluidDesign.h"
#include "Ui/Ui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Animation;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Windows::Foundation;

namespace shijing::ui {

namespace {
constexpr double kAspectGap = 4.0;
constexpr double kAspectMargin = 24.0;
constexpr double kAspectRadius = 6.0;
constexpr double kFileMargin = 18.0;
constexpr double kFileGap = 14.0;
constexpr double kFileCardRadius = 10.0;
constexpr double kFilePhotoRadius = 7.0;
constexpr double kFileSidePad = 5.0;
constexpr double kFileTopPad = 4.0;
constexpr double kFileCaptionH = 34.0;
constexpr double kMinTargetColumn = 96.0;
constexpr double kMaxTargetColumn = 280.0;
constexpr double kDefaultAspect = 1.5;
constexpr double kRingGap = 2.0;       // 照片与描边之间的透明间隔
constexpr double kRingThickness = 2.0; // 选中/焦点环描边宽度
constexpr double kRingPad = kRingGap + kRingThickness;
constexpr double kHoverScale = 1.015;
constexpr double kRestOpacity = 0.93;
constexpr double kFileRestOpacity = 0.97;
constexpr double kNameRestY = 4.0;
constexpr double kHoverInMs = 140.0;
constexpr double kHoverOutMs = 170.0;
constexpr double kReflowMs = 220.0;
constexpr double kAspectSettleMs = 240.0;
constexpr double kRingRevealMs = 260.0;
constexpr std::size_t kThumbCacheMax = 48;

Duration xamlDuration(double ms) {
    Duration d;
    d.TimeSpan = TimeSpan{ static_cast<std::int64_t>(std::llround(ms * 10000.0)) };
    d.Type = DurationType::TimeSpan;
    return d;
}

IReference<double> boxDouble(double value) {
    return box_value(value).as<IReference<double>>();
}

DoubleAnimation makeToAnimation(DependencyObject const& target, wchar_t const* property, double to, double ms) {
    DoubleAnimation anim;
    anim.To(boxDouble(to));
    anim.Duration(xamlDuration(ms));
    CubicEase ease;
    ease.EasingMode(EasingMode::EaseOut);
    anim.EasingFunction(ease);
    Storyboard::SetTarget(anim, target);
    Storyboard::SetTargetProperty(anim, hstring(property));
    return anim;
}

DoubleAnimation makeFromToAnimation(DependencyObject const& target, wchar_t const* property, double from, double to, double ms) {
    DoubleAnimation anim;
    anim.From(boxDouble(from));
    anim.To(boxDouble(to));
    anim.Duration(xamlDuration(ms));
    CubicEase ease;
    ease.EasingMode(EasingMode::EaseOut);
    anim.EasingFunction(ease);
    Storyboard::SetTarget(anim, target);
    Storyboard::SetTargetProperty(anim, hstring(property));
    return anim;
}

std::wstring captionInfoOf(const FileEntry& entry) {
    std::wstring info = formatDisplayName(entry.format);
    if (entry.revision.size > 0) {
        info += L" · ";
        info += formatFileSize(entry.revision.size);
    }
    return info;
}
} // namespace

// ============================================================ 构造与基础

ImageGrid::ImageGrid() : palette_(lightPalette()) {
    root_ = Grid{};
    scroller_ = ScrollViewer{};
    contentHost_ = Grid{};
    canvas_ = Canvas{};
    ringLayer_ = Canvas{};
    root_.HorizontalAlignment(HorizontalAlignment::Stretch);
    root_.VerticalAlignment(VerticalAlignment::Stretch);
    setRole(root_, L"bg:page");

    scroller_.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
    scroller_.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroller_.HorizontalScrollMode(ScrollMode::Disabled);
    scroller_.VerticalScrollMode(ScrollMode::Enabled);
    scroller_.ZoomMode(ZoomMode::Disabled);
    setRole(scroller_, L"bg:page");

    contentHost_.HorizontalAlignment(HorizontalAlignment::Left);
    contentHost_.VerticalAlignment(VerticalAlignment::Top);
    setRole(contentHost_, L"bg:page");

    canvas_.HorizontalAlignment(HorizontalAlignment::Left);
    canvas_.VerticalAlignment(VerticalAlignment::Top);
    setRole(canvas_, L"bg:page");

    // 焦点环覆盖层：独立于单元裁剪，画在所有照片之上，不参与命中测试。
    ringLayer_.HorizontalAlignment(HorizontalAlignment::Stretch);
    ringLayer_.VerticalAlignment(VerticalAlignment::Stretch);
    ringLayer_.IsHitTestVisible(false);
    // 焦点环覆盖层必须透明：仅绘制描边，不得用页面底色遮住下层照片。
    setRole(ringLayer_, L"bg:transparent");

    contentHost_.Children().Append(canvas_);
    contentHost_.Children().Append(ringLayer_);
    scroller_.Content(contentHost_);
    root_.Children().Append(scroller_);

    root_.SizeChanged([this](auto&&, SizeChangedEventArgs const& args) {
        viewportW_ = args.NewSize().Width;
        viewportH_ = args.NewSize().Height;
        if (!active_ || viewportW_ < 2.0 || viewportH_ < 2.0) return;
        reflowAnimatePending_ = false;
        if (pendingAnchorIndex_ >= 0) {
            tryApplyPendingAnchor();
            if (pendingEnsureVisible_) { pendingEnsureVisible_ = false; ensureVisible(current_); }
            return;
        }
        if (stableAnchorIndex_ < 0 || stableAnchorIndex_ >= count()) updateStableAnchorFromOffset(scroller_.VerticalOffset());
        updateGeometry();
        if (stableAnchorIndex_ >= 0 && stableAnchorIndex_ < count()) restoreAnchor(stableAnchorIndex_, stableAnchorOffsetDip_);
        else layoutVisible();
        if (pendingEnsureVisible_) { pendingEnsureVisible_ = false; ensureVisible(current_); }
    });
    scroller_.ViewChanged([this](auto&&, ScrollViewerViewChangedEventArgs const&) {
        layoutVisible();
        updateStableAnchorFromOffset(scroller_.VerticalOffset());
    });
    root_.PointerWheelChanged([this](auto&&, PointerRoutedEventArgs const& e) {
        if (!active_) return;
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (!ctrl) return; // 非 Ctrl 滚轮：交给 ScrollViewer 正常滚动。
        const auto point = e.GetCurrentPoint(root_);
        const auto props = point.Properties();
        if (props.IsHorizontalMouseWheel()) return;
        const int delta = props.MouseWheelDelta();
        if (delta == 0) return;
        const auto pos = point.Position();
        adjustTargetColumnWidthAt(static_cast<double>(std::clamp(delta, -960, 960)), pos.X, pos.Y);
        e.Handled(true);
    });
    debugLog(L"ImageGrid ctor exit");
}

ImageGrid::~ImageGrid() {
    try { if (aspectTimer_) aspectTimer_.Stop(); } catch (...) {}
    try { if (ringTimer_) ringTimer_.Stop(); } catch (...) {}
}

void ImageGrid::setPalette(const Palette& palette) {
    palette_ = palette;
    applyRoleToElement(root_, L"bg:page", palette_);
    applyRoleToElement(scroller_, L"bg:page", palette_);
    applyRoleToElement(contentHost_, L"bg:page", palette_);
    applyRoleToElement(canvas_, L"bg:page", palette_);
    applyRoleToElement(ringLayer_, L"bg:transparent", palette_);
    refreshAllCellVisuals();
}

void ImageGrid::setShowFilenames(bool show) {
    if (showFilenames_ == show) return;
    showFilenames_ = show;
    refreshAllCellVisuals();
}

void ImageGrid::setMotion(bool reduce) {
    if (reduceMotion_ == reduce) return;
    reduceMotion_ = reduce;
    reflowAnimatePending_ = false;
    refreshAllCellVisuals();
}

void ImageGrid::setStyle(GridStyle style) {
    if (style_ == style) return;
    style_ = style;
    // 先按新样式重置所有单元的悬停/动画基值，再重建几何（保留顶部锚点）。
    refreshAllCellVisuals();
    if (viewportW_ < 2.0) {
        viewportW_ = root_.ActualWidth();
        viewportH_ = root_.ActualHeight();
    }
    if (active_ && pendingAnchorIndex_ >= 0) {
        tryApplyPendingAnchor();
    } else if (viewportW_ >= 2.0) {
        relayoutPreservingAnchor();
    } else {
        updateGeometry();
    }
    revealRingsNow();
    if (style_ == GridStyle::Aspect) scheduleAspectReflow();
}

double ImageGrid::restOpacity() const {
    return style_ == GridStyle::File ? kFileRestOpacity : kRestOpacity;
}

LinearGradientBrush ImageGrid::makeHoverGradient() const {
    LinearGradientBrush brush;
    brush.StartPoint(winrt::Windows::Foundation::Point{ 0.0, 0.0 });
    brush.EndPoint(winrt::Windows::Foundation::Point{ 0.0, 1.0 });
    GradientStop top;
    top.Color(withAlpha(palette_.black, 0));
    top.Offset(0.0);
    GradientStop bottom;
    bottom.Color(withAlpha(palette_.black, 184));
    bottom.Offset(1.0);
    auto stops = brush.GradientStops();
    stops.Append(top);
    stops.Append(bottom);
    return brush;
}

// ============================================================ 数据与条目

void ImageGrid::setEntries(const std::vector<FileEntry>& entries) {
    entries_ = entries;
    if (current_ >= count()) current_ = -1;
    for (auto& cp : cells_) {
        Cell& cell = *cp;
        cell.generation = ++nextGeneration_;
        cell.boundIndex = -1;
        stopCellAnimations(cell);
        resetCellVisual(cell);
        cell.button.Visibility(Visibility::Collapsed);
    }
    reflowAnimatePending_ = false;
    aspectLayoutDirty_ = false;
    try { if (aspectTimer_) aspectTimer_.Stop(); } catch (...) {}
    updateGeometry();
    if (pendingAnchorIndex_ >= 0) tryApplyPendingAnchor();
    else layoutVisible();
    revealRingsNow();
}

void ImageGrid::setCurrent(int index, bool ensureVisibleNow) {
    if (index < -1 || index >= count()) return;
    current_ = index;
    for (auto& cp : cells_) applyCellState(*cp);
    if (ensureVisibleNow && current_ >= 0) ensureVisible(current_);
    revealRingsNow();
}

int ImageGrid::rowOf(int index) const {
    if (index < 0 || index >= count() || rows_.empty()) return -1;
    int lo = 0;
    int hi = static_cast<int>(rows_.size()) - 1;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        const Row& row = rows_[static_cast<std::size_t>(mid)];
        if (index >= row.first + row.count) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

void ImageGrid::ensureVisible(int index) {
    if (index < 0 || index >= count()) return;
    if (viewportH_ <= 1.0) viewportH_ = std::max(1.0, root_.ActualHeight());
    if (viewportH_ <= 1.0) { pendingEnsureVisible_ = true; return; }
    if (rows_.empty() || boxes_.size() != entries_.size()) {
        if (entries_.empty()) return;
        updateGeometry();
    }
    const int row = rowOf(index);
    if (row < 0) return;
    const Row& r = rows_[static_cast<std::size_t>(row)];
    const double itemTop = r.top;
    const double itemBottom = r.top + r.height;
    const double offset = scroller_.VerticalOffset();
    double target = offset;
    if (itemTop < offset + 8.0) target = std::max(0.0, itemTop - 8.0);
    else if (itemBottom > offset + viewportH_ - 8.0) target = std::min(maxVerticalOffset(), itemBottom - viewportH_ + 8.0);
    if (std::abs(target - offset) > 0.5) {
        updateStableAnchorFromOffset(target);
        scroller_.ScrollToVerticalOffset(target);
        layoutVisible(target);
    } else {
        layoutVisible(offset);
    }
}

void ImageGrid::focusCurrent(bool ensureVisibleNow) {
    if (current_ < 0) return;
    if (ensureVisibleNow) ensureVisible(current_);
    for (auto& cp : cells_) {
        Cell& cell = *cp;
        if (cell.boundIndex == current_ && cell.button && cell.button.Visibility() == Visibility::Visible) {
            cell.button.Focus(FocusState::Keyboard);
            return;
        }
    }
}

double ImageGrid::verticalOffset() const {
    return scroller_.VerticalOffset();
}

void ImageGrid::setVerticalOffset(double offset) {
    if (!std::isfinite(offset)) return;
    if (boxes_.size() != entries_.size() || (rows_.empty() && !entries_.empty())) updateGeometry();
    const double maxOff = maxVerticalOffset();
    const double target = std::clamp(offset, 0.0, maxOff);
    updateStableAnchorFromOffset(target);
    scroller_.ScrollToVerticalOffset(target);
    layoutVisible(target);
}

void ImageGrid::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    if (active_) {
        viewportW_ = root_.ActualWidth();
        viewportH_ = root_.ActualHeight();
        if (pendingAnchorIndex_ >= 0) {
            tryApplyPendingAnchor();
        } else if (viewportW_ >= 2.0 && viewportH_ >= 2.0) {
            if (stableAnchorIndex_ < 0 || stableAnchorIndex_ >= count()) updateStableAnchorFromOffset(scroller_.VerticalOffset());
            updateGeometry();
            if (stableAnchorIndex_ >= 0 && stableAnchorIndex_ < count()) restoreAnchor(stableAnchorIndex_, stableAnchorOffsetDip_);
            else layoutVisible();
        }
        if (aspectLayoutDirty_ && style_ == GridStyle::Aspect) scheduleAspectReflow();
        revealRingsNow();
    } else {
        try { if (aspectTimer_) aspectTimer_.Stop(); } catch (...) {}
        try { if (ringTimer_) ringTimer_.Stop(); } catch (...) {}
        hideRings_ = false;
        reflowAnimatePending_ = false;
        collapseAllCells();
        if (ringLayer_) ringLayer_.Opacity(1.0);
    }
}

void ImageGrid::relayout() {
    if (!active_) return;
    if (root_.ActualWidth() < 2.0 || root_.ActualHeight() < 2.0) return;
    viewportW_ = root_.ActualWidth();
    viewportH_ = root_.ActualHeight();
    reflowAnimatePending_ = false;
    if (pendingAnchorIndex_ >= 0) { tryApplyPendingAnchor(); return; }
    relayoutPreservingAnchor();
}

void ImageGrid::collapseAllCells() {
    for (auto& cp : cells_) {
        Cell& cell = *cp;
        cell.generation = ++nextGeneration_;
        cell.boundIndex = -1;
        stopCellAnimations(cell);
        resetCellVisual(cell);
        if (cell.button) cell.button.Visibility(Visibility::Collapsed);
    }
    updateRings();
}

// ============================================================ 几何与锚点

double ImageGrid::targetRowHeight() const {
    return std::clamp(targetColumnW_ * 0.66, 72.0, 260.0);
}

void ImageGrid::updateGeometry() {
    if (viewportW_ <= 0.0) viewportW_ = std::max(1.0, root_.ActualWidth());
    if (viewportH_ <= 0.0) viewportH_ = std::max(1.0, root_.ActualHeight());
    const int n = count();
    rows_.clear();
    boxes_.assign(static_cast<std::size_t>(n), Box{});
    double contentH = 0.0;
    if (style_ == GridStyle::Aspect) {
        buildAspectLayout(n, contentH);
    } else {
        const bool file = (style_ == GridStyle::File);
        const double margin = file ? kFileMargin : fluid::kGridMargin;
        const double gap = file ? kFileGap : fluid::kGridGap;
        const double avail = std::max(80.0, viewportW_ - 2.0 * margin);
        columns_ = std::max(1, static_cast<int>(std::floor((avail + gap) / (targetColumnW_ + gap))));
        const double colW = std::max(20.0, (avail - static_cast<double>(columns_ - 1) * gap) / static_cast<double>(columns_));
        double cellH = colW;
        if (file) {
            const double imageH = std::round(std::max(1.0, colW - 2.0 * kFileSidePad) * 0.66);
            cellH = imageH + kFileTopPad + kFileCaptionH;
        }
        const int rowCount = n == 0 ? 0 : (n + columns_ - 1) / columns_;
        rows_.resize(static_cast<std::size_t>(rowCount));
        for (int r = 0; r < rowCount; ++r) {
            Row row;
            row.first = r * columns_;
            row.count = std::min(columns_, n - row.first);
            row.top = margin + static_cast<double>(r) * (cellH + gap);
            row.height = cellH;
            rows_[static_cast<std::size_t>(r)] = row;
            for (int c = 0; c < row.count; ++c) {
                Box box;
                box.x = margin + static_cast<double>(c) * (colW + gap);
                box.y = row.top;
                box.w = colW;
                box.h = cellH;
                boxes_[static_cast<std::size_t>(row.first + c)] = box;
            }
        }
        contentH = rowCount == 0
            ? 0.0
            : 2.0 * margin + static_cast<double>(rowCount) * cellH + static_cast<double>(rowCount - 1) * gap;
    }
    canvas_.Width(std::max(viewportW_, 1.0));
    canvas_.Height(std::max(contentH, std::max(viewportH_, 1.0)));
}

void ImageGrid::buildAspectLayout(int n, double& contentH) {
    const double margin = kAspectMargin;
    const double gap = kAspectGap;
    const double targetRowH = targetRowHeight();
    const double avail = std::max(120.0, viewportW_ - 2.0 * margin);
    columns_ = 1;
    double y = margin;
    int i = 0;
    while (i < n) {
        int count = 0;
        double sumAspect = 0.0;
        double h = targetRowH;
        for (int j = i; j < n; ++j) {
            sumAspect += aspectOf(j);
            count = j - i + 1;
            const double rowGaps = gap * static_cast<double>(count - 1);
            h = (avail - rowGaps) / std::max(0.01, sumAspect);
            if (j == n - 1 || h <= targetRowH) break;
        }
        if (count <= 0) break;
        const bool lastRow = (i + count >= n);
        h = std::max(24.0, h);
        if (lastRow) h = std::max(24.0, std::min(h, targetRowH));
        Row row;
        row.first = i;
        row.count = count;
        row.top = y;
        row.height = h;
        if (rows_.empty()) columns_ = count;
        rows_.push_back(row);
        double x = margin;
        for (int k = 0; k < count; ++k) {
            double w = h * aspectOf(i + k);
            if (!lastRow && k == count - 1) w = std::max(8.0, margin + avail - x);
            else if (x + w > margin + avail) w = std::max(8.0, margin + avail - x);
            Box box;
            box.x = x;
            box.y = y;
            box.w = w;
            box.h = h;
            boxes_[static_cast<std::size_t>(i + k)] = box;
            x += w + gap;
        }
        y += h + gap;
        i += count;
    }
    contentH = rows_.empty() ? 0.0 : (y - gap + margin);
}

double ImageGrid::aspectOf(int index) const {
    if (index < 0 || index >= count()) return kDefaultAspect;
    const auto it = aspects_.find(stableKeyOf(index));
    if (it == aspects_.end()) return kDefaultAspect;
    const double a = it->second;
    if (!std::isfinite(a) || a <= 0.0) return kDefaultAspect;
    return std::clamp(a, 0.12, 12.0);
}

std::wstring ImageGrid::stableKeyOf(int index) const {
    if (index < 0 || index >= count()) return {};
    const auto& e = entries_[static_cast<std::size_t>(index)];
    // 路径 + 文件版本：排序/换列宽保持命中，文件被修改后自动失效（重新解码并更新比例）。
    return e.path + L"|" + std::to_wstring(e.revision.modifiedMs) + L"|" + std::to_wstring(e.revision.size);
}

bool ImageGrid::recordAspect(const std::wstring& key, double aspect) {
    if (key.empty() || !std::isfinite(aspect) || aspect <= 0.0) return false;
    const double a = std::clamp(aspect, 0.12, 12.0);
    const auto it = aspects_.find(key);
    const double old = it != aspects_.end() ? it->second : kDefaultAspect;
    aspects_.insert_or_assign(key, a);
    if (std::abs(old - a) <= 0.02) return false;
    if (style_ == GridStyle::Aspect) aspectLayoutDirty_ = true;
    return true;
}

void ImageGrid::cacheThumbnail(const std::wstring& key, const SoftwareBitmapSource& source) {
    if (key.empty() || !source) return;
    thumbCache_.insert_or_assign(key, source);
    const auto it = std::find(thumbOrder_.begin(), thumbOrder_.end(), key);
    if (it != thumbOrder_.end()) thumbOrder_.erase(it);
    thumbOrder_.insert(thumbOrder_.begin(), key);
    while (thumbOrder_.size() > kThumbCacheMax) {
        const std::wstring victim = thumbOrder_.back();
        thumbOrder_.pop_back();
        thumbCache_.erase(victim);
    }
}

SoftwareBitmapSource ImageGrid::cachedThumbnail(const std::wstring& key) const {
    if (key.empty()) return nullptr;
    const auto it = thumbCache_.find(key);
    return it != thumbCache_.end() ? it->second : nullptr;
}

int ImageGrid::rowIndexForOffset(double y) const {
    if (rows_.empty()) return -1;
    if (y <= rows_.front().top) return 0;
    int lo = 0;
    int hi = static_cast<int>(rows_.size()) - 1;
    while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (rows_[static_cast<std::size_t>(mid)].top <= y) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

int ImageGrid::topAnchorIndex() const {
    if (entries_.empty() || rows_.empty()) return -1;
    const int row = rowIndexForOffset(scroller_.VerticalOffset());
    if (row < 0) return -1;
    return rows_[static_cast<std::size_t>(row)].first;
}

double ImageGrid::topAnchorOffsetDip() const {
    const int idx = topAnchorIndex();
    if (idx < 0) return 0.0;
    const int row = rowOf(idx);
    if (row < 0) return 0.0;
    return scroller_.VerticalOffset() - rows_[static_cast<std::size_t>(row)].top;
}

double ImageGrid::maxVerticalOffset() const {
    const double h = canvas_.Height();
    if (!std::isfinite(h) || h <= 0.0) return 0.0;
    return std::max(0.0, h - std::max(viewportH_, 1.0));
}

void ImageGrid::updateStableAnchorFromOffset(double offset) {
    if (entries_.empty() || rows_.empty() || boxes_.size() != entries_.size()) {
        stableAnchorIndex_ = -1;
        stableAnchorOffsetDip_ = 0.0;
        return;
    }
    const double clamped = std::clamp(offset, 0.0, maxVerticalOffset());
    const int row = std::max(0, rowIndexForOffset(clamped));
    stableAnchorIndex_ = rows_[static_cast<std::size_t>(row)].first;
    stableAnchorOffsetDip_ = clamped - rows_[static_cast<std::size_t>(row)].top;
}

bool ImageGrid::restoreAnchor(int anchorIndex, double offsetWithinRowDip) {
    if (anchorIndex < 0 || anchorIndex >= count() || rows_.empty() || boxes_.size() != entries_.size()) return false;
    const int row = rowOf(anchorIndex);
    if (row < 0) return false;
    const double rowTop = rows_[static_cast<std::size_t>(row)].top;
    const double target = std::clamp(rowTop + offsetWithinRowDip, 0.0, maxVerticalOffset());
    updateStableAnchorFromOffset(target);
    scroller_.ScrollToVerticalOffset(target);
    layoutVisible(target);
    return true;
}

void ImageGrid::requestAnchorRestore(int anchorIndex, double offsetWithinRowDip) {
    pendingAnchorIndex_ = anchorIndex;
    pendingAnchorOffsetDip_ = offsetWithinRowDip;
    if (viewportW_ < 2.0 || viewportH_ < 2.0) {
        if (root_.ActualWidth() >= 2.0 && root_.ActualHeight() >= 2.0) {
            viewportW_ = root_.ActualWidth();
            viewportH_ = root_.ActualHeight();
        }
    }
    tryApplyPendingAnchor();
}

void ImageGrid::tryApplyPendingAnchor() {
    if (pendingAnchorIndex_ < 0 || !active_) return;
    if (viewportW_ < 2.0 || viewportH_ < 2.0) return;
    if (pendingAnchorIndex_ >= count()) { pendingAnchorIndex_ = -1; return; }
    updateGeometry();
    const int row = rowOf(pendingAnchorIndex_);
    if (row < 0) { pendingAnchorIndex_ = -1; return; }
    const double rowTop = rows_[static_cast<std::size_t>(row)].top;
    pendingAnchorIndex_ = -1;
    const double target = std::clamp(rowTop + pendingAnchorOffsetDip_, 0.0, maxVerticalOffset());
    updateStableAnchorFromOffset(target);
    scroller_.ScrollToVerticalOffset(target);
    layoutVisible(target);
}

void ImageGrid::relayoutPreservingAnchor() {
    if (entries_.empty()) {
        stableAnchorIndex_ = -1;
        stableAnchorOffsetDip_ = 0.0;
        updateGeometry();
        layoutVisible();
        return;
    }
    if (stableAnchorIndex_ < 0 || stableAnchorIndex_ >= count()) updateStableAnchorFromOffset(scroller_.VerticalOffset());
    updateGeometry();
    if (stableAnchorIndex_ >= 0 && stableAnchorIndex_ < count()) restoreAnchor(stableAnchorIndex_, stableAnchorOffsetDip_);
    else layoutVisible();
}

void ImageGrid::captureReflowOrigins(double oldOffset) {
    reflowAnimatePending_ = true;
    for (auto& cp : cells_) {
        Cell& c = *cp;
        const bool vis = c.boundIndex >= 0 && c.button && c.button.Visibility() == Visibility::Visible;
        c.reflowOldIndex = vis ? c.boundIndex : -1;
        if (vis) {
            const double tx = c.translate ? c.translate.X() : 0.0;
            const double ty = c.translate ? c.translate.Y() : 0.0;
            c.reflowOldScreenX = c.canvasX + tx;
            c.reflowOldScreenY = c.canvasY + ty - oldOffset;
        }
    }
}

void ImageGrid::startReflowAnimation(Cell& cell, double dx, double dy) {
    try { if (cell.reflow) cell.reflow.Stop(); } catch (...) {}
    cell.translate.X(dx);
    cell.translate.Y(dy);
    Storyboard sb;
    auto kids = sb.Children();
    kids.Append(makeFromToAnimation(cell.translate, L"X", dx, 0.0, kReflowMs));
    kids.Append(makeFromToAnimation(cell.translate, L"Y", dy, 0.0, kReflowMs));
    cell.reflow = sb;
    try {
        sb.Begin();
    } catch (...) {
        cell.translate.X(0.0);
        cell.translate.Y(0.0);
    }
}

void ImageGrid::relayoutPreservingAnchorAnimated(bool animate) {
    if (!active_) return;
    if (viewportW_ < 2.0 || viewportH_ < 2.0) {
        viewportW_ = root_.ActualWidth();
        viewportH_ = root_.ActualHeight();
        if (viewportW_ < 2.0 || viewportH_ < 2.0) return;
    }
    if (entries_.empty() || rows_.empty()) { updateGeometry(); layoutVisible(); return; }
    if (stableAnchorIndex_ < 0 || stableAnchorIndex_ >= count()) updateStableAnchorFromOffset(scroller_.VerticalOffset());
    const double oldOffset = scroller_.VerticalOffset();
    const bool anim = animate && !reduceMotion_;
    if (anim) {
        captureReflowOrigins(oldOffset);
        beginRingHide();
    }
    updateGeometry();
    if (stableAnchorIndex_ >= 0 && stableAnchorIndex_ < count()) {
        const double target = std::clamp(rows_[static_cast<std::size_t>(rowOf(stableAnchorIndex_))].top + stableAnchorOffsetDip_, 0.0, maxVerticalOffset());
        updateStableAnchorFromOffset(target);
        scroller_.ScrollToVerticalOffset(target);
        layoutVisible(target);
    } else {
        layoutVisible(oldOffset);
    }
    reflowAnimatePending_ = false;
}

void ImageGrid::settleAspectLayout() {
    try { if (aspectTimer_) aspectTimer_.Stop(); } catch (...) {}
    if (!active_ || style_ != GridStyle::Aspect || !aspectLayoutDirty_ || entries_.empty()) return;
    aspectLayoutDirty_ = false;
    if (viewportW_ < 2.0 || viewportH_ < 2.0) return;
    relayoutPreservingAnchorAnimated(!reduceMotion_);
}

void ImageGrid::ensureAspectTimer() {
    if (aspectTimer_) return;
    try {
        auto queue = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        if (!queue) return;
        aspectTimer_ = queue.CreateTimer();
        aspectTimer_.Interval(std::chrono::milliseconds(static_cast<int>(kAspectSettleMs)));
        aspectTimer_.IsRepeating(false);
        aspectTimer_.Tick([this](auto&&, auto&&) { settleAspectLayout(); });
    } catch (...) {
        aspectTimer_ = nullptr;
    }
}

void ImageGrid::scheduleAspectReflow() {
    if (!active_ || style_ != GridStyle::Aspect || !aspectLayoutDirty_ || entries_.empty()) return;
    ensureAspectTimer();
    if (!aspectTimer_) return;
    try {
        aspectTimer_.Stop();
        aspectTimer_.Start();
    } catch (...) {}
}

// ============================================================ 单元创建与绑定

std::unique_ptr<ImageGrid::Cell> ImageGrid::makeCell() {
    auto holder = std::make_unique<Cell>();
    Cell& c = *holder;
    Cell* raw = holder.get();

    c.button = Button{};
    c.button.Padding(Thickness{ 0, 0, 0, 0 });
    c.button.MinWidth(0.0);
    c.button.MinHeight(0.0);
    c.button.BorderThickness(Thickness{ 0, 0, 0, 0 });
    c.button.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    c.button.VerticalContentAlignment(VerticalAlignment::Stretch);
    c.button.HorizontalAlignment(HorizontalAlignment::Left);
    c.button.VerticalAlignment(VerticalAlignment::Top);
    c.button.UseSystemFocusVisuals(false);
    c.button.IsDoubleTapEnabled(true);
    c.button.Background(makeBrush(withAlpha(palette_.page, 0)));
    c.button.BorderBrush(makeBrush(withAlpha(palette_.page, 0)));
    try {
        // 去掉 Button 默认的指针悬停/按下底色，悬停反馈由图片缩放/渐变/文字负责。
        const auto clear = makeBrush(withAlpha(palette_.page, 0));
        auto res = c.button.Resources();
        res.Insert(box_value(hstring(L"ButtonBackgroundPointerOver")), clear);
        res.Insert(box_value(hstring(L"ButtonBackgroundPressed")), clear);
        res.Insert(box_value(hstring(L"ButtonBackgroundDisabled")), clear);
        res.Insert(box_value(hstring(L"ButtonBorderBrushPointerOver")), clear);
        res.Insert(box_value(hstring(L"ButtonBorderBrushPressed")), clear);
        res.Insert(box_value(hstring(L"ButtonBorderBrushDisabled")), clear);
    } catch (...) {}

    c.content = Grid{};
    // 内容不参与命中测试：指针始终命中 Button 自身，悬停/按下不会被内部子元素打断。
    c.content.IsHitTestVisible(false);
    c.mediaRow = RowDefinition{};
    c.captionRow = RowDefinition{};
    c.mediaRow.Height(GridLength(0.0, GridUnitType::Pixel));
    c.captionRow.Height(GridLength(1.0, GridUnitType::Star));
    auto rowDefs = c.content.RowDefinitions();
    rowDefs.Append(c.mediaRow);
    rowDefs.Append(c.captionRow);

    // File 样式的卡片底/边框：独立于 Button 模板状态，避免默认悬停/按下底色覆盖卡片。
    c.cardBack = Border{};
    c.cardBack.HorizontalAlignment(HorizontalAlignment::Stretch);
    c.cardBack.VerticalAlignment(VerticalAlignment::Stretch);
    c.cardBack.IsHitTestVisible(false);
    c.cardBack.Visibility(Visibility::Collapsed);
    c.cardBack.CornerRadius(CornerRadius{ kFileCardRadius, kFileCardRadius, kFileCardRadius, kFileCardRadius });
    c.cardBack.BorderThickness(Thickness{ 1, 1, 1, 1 });
    Grid::SetRow(c.cardBack, 0);
    Grid::SetRowSpan(c.cardBack, 2);

    c.photoArea = Border{};
    c.photoArea.HorizontalAlignment(HorizontalAlignment::Left);
    c.photoArea.VerticalAlignment(VerticalAlignment::Top);
    c.photoArea.Background(makeBrush(palette_.subtle));
    Grid::SetRow(c.photoArea, 0);

    c.photoGrid = Grid{};
    c.placeholder = makeIcon(L"\uE8B9", 24);
    c.placeholder.Foreground(makeBrush(palette_.muted));
    c.placeholder.Opacity(0.55);
    c.placeholder.HorizontalAlignment(HorizontalAlignment::Center);
    c.placeholder.VerticalAlignment(VerticalAlignment::Center);
    c.placeholder.IsHitTestVisible(false);
    c.photoGrid.Children().Append(c.placeholder);

    c.image = Image{};
    c.image.Stretch(Stretch::UniformToFill);
    c.image.HorizontalAlignment(HorizontalAlignment::Stretch);
    c.image.VerticalAlignment(VerticalAlignment::Stretch);
    c.image.RenderTransformOrigin(winrt::Windows::Foundation::Point{ 0.5, 0.5 });
    c.scale = ScaleTransform{};
    c.scale.ScaleX(1.0);
    c.scale.ScaleY(1.0);
    c.image.RenderTransform(c.scale);
    c.image.Opacity(restOpacity());
    c.image.IsHitTestVisible(false);
    c.photoGrid.Children().Append(c.image);

    c.hoverOverlay = Border{};
    c.hoverOverlay.VerticalAlignment(VerticalAlignment::Bottom);
    c.hoverOverlay.HorizontalAlignment(HorizontalAlignment::Stretch);
    c.hoverOverlay.Height(72.0);
    c.hoverOverlay.Background(makeHoverGradient());
    c.hoverOverlay.Opacity(0.0);
    c.hoverOverlay.IsHitTestVisible(false);
    c.photoGrid.Children().Append(c.hoverOverlay);

    c.nameOverlay = TextBlock{};
    c.nameOverlay.FontSize(12.5);
    c.nameOverlay.Foreground(makeBrush(palette_.white));
    c.nameOverlay.TextTrimming(TextTrimming::CharacterEllipsis);
    c.nameOverlay.TextWrapping(TextWrapping::NoWrap);
    c.nameOverlay.HorizontalAlignment(HorizontalAlignment::Stretch);
    c.nameOverlay.VerticalAlignment(VerticalAlignment::Bottom);
    c.nameOverlay.Margin(Thickness{ 9.0, 0.0, 9.0, 7.0 });
    c.nameOverlay.Opacity(0.0);
    c.nameOverlay.IsHitTestVisible(false);
    c.nameTranslate = TranslateTransform{};
    c.nameTranslate.X(0.0);
    c.nameTranslate.Y(kNameRestY);
    c.nameOverlay.RenderTransform(c.nameTranslate);
    c.photoGrid.Children().Append(c.nameOverlay);

    c.photoArea.Child(c.photoGrid);

    c.caption = StackPanel{};
    c.caption.Orientation(Orientation::Vertical);
    c.caption.Spacing(1.0);
    c.caption.Margin(Thickness{ 9.0, 1.0, 9.0, 3.0 });
    c.caption.VerticalAlignment(VerticalAlignment::Top);
    c.caption.HorizontalAlignment(HorizontalAlignment::Stretch);
    c.caption.Visibility(Visibility::Collapsed);

    c.captionName = TextBlock{};
    c.captionName.FontSize(12.5);
    c.captionName.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
    c.captionName.Foreground(makeBrush(palette_.primary));
    c.captionName.TextTrimming(TextTrimming::CharacterEllipsis);
    c.captionName.TextWrapping(TextWrapping::NoWrap);
    c.caption.Children().Append(c.captionName);

    c.captionInfo = TextBlock{};
    c.captionInfo.FontSize(10.5);
    c.captionInfo.Foreground(makeBrush(palette_.secondary));
    c.captionInfo.TextTrimming(TextTrimming::CharacterEllipsis);
    c.captionInfo.TextWrapping(TextWrapping::NoWrap);
    c.caption.Children().Append(c.captionInfo);

    c.content.Children().Append(c.cardBack);
    c.content.Children().Append(c.photoArea);
    c.content.Children().Append(c.caption);
    Grid::SetRow(c.caption, 1);
    c.button.Content(c.content);

    // 重排补间使用独立的 TranslateTransform，与悬停的缩放/透明度动画互不干扰。
    c.translate = TranslateTransform{};
    c.translate.X(0.0);
    c.translate.Y(0.0);
    c.button.RenderTransform(c.translate);

    c.button.Click([this, raw](auto&&, RoutedEventArgs const&) {
        const int idx = raw->boundIndex;
        if (idx < 0 || idx >= count()) return;
        const bool changed = (current_ != idx);
        current_ = idx;
        for (auto& cp : cells_) applyCellState(*cp);
        revealRingsNow();
        if (changed && onSelectionChanged_) onSelectionChanged_(idx);
    });
    c.button.DoubleTapped([this, raw](auto&&, DoubleTappedRoutedEventArgs const& e) {
        const int idx = raw->boundIndex;
        if (idx >= 0 && idx < count() && onOpen_) {
            e.Handled(true);
            onOpen_(idx);
        }
    });
    c.button.PointerEntered([this, raw](auto&&, PointerRoutedEventArgs const& e) {
        if (!active_) return;
        if (e.Pointer().PointerDeviceType() == winrt::Microsoft::UI::Input::PointerDeviceType::Touch) return;
        if (raw->boundIndex < 0 || raw->hovered) return;
        raw->hovered = true;
        applyHoverVisual(*raw, true, true);
    });
    c.button.PointerExited([this, raw](auto&&, PointerRoutedEventArgs const&) {
        if (!raw->hovered) return;
        raw->hovered = false;
        applyHoverVisual(*raw, false, true);
    });
    c.button.PointerCanceled([this, raw](auto&&, PointerRoutedEventArgs const&) {
        if (!raw->hovered) return;
        raw->hovered = false;
        applyHoverVisual(*raw, false, true);
    });
    c.button.GotFocus([this, raw](auto&&, RoutedEventArgs const&) {
        applyCellState(*raw);
        if (!hideRings_) updateRings();
    });
    c.button.LostFocus([this, raw](auto&&, RoutedEventArgs const&) {
        applyCellState(*raw);
        if (!hideRings_) updateRings();
    });

    buildCellAnimations(c);
    return holder;
}

void ImageGrid::resetCellVisual(Cell& cell) {
    stopCellAnimations(cell);
    cell.hovered = false;
    cell.hasSource = false;
    cell.thumbnail = nullptr;
    cell.image.Source(nullptr);
    cell.scale.ScaleX(1.0);
    cell.scale.ScaleY(1.0);
    cell.image.Opacity(restOpacity());
    cell.hoverOverlay.Opacity(0.0);
    cell.nameOverlay.Opacity(0.0);
    cell.nameOverlay.Text(hstring{});
    cell.nameTranslate.Y(kNameRestY);
    cell.translate.X(0.0);
    cell.translate.Y(0.0);
    cell.placeholder.Visibility(Visibility::Visible);
}

void ImageGrid::stopCellAnimations(Cell& cell) {
    auto stopOne = [](Storyboard const& sb) {
        if (!sb) return;
        try { sb.Stop(); } catch (...) {}
    };
    stopOne(cell.hoverIn);
    stopOne(cell.hoverOut);
    if (cell.reflow) {
        stopOne(cell.reflow);
        cell.reflow = nullptr;
    }
}

void ImageGrid::applyCellGeometry(Cell& cell, const Box& box) {
    cell.canvasX = box.x;
    cell.canvasY = box.y;
    Canvas::SetLeft(cell.button, box.x);
    Canvas::SetTop(cell.button, box.y);
    cell.button.Width(box.w);
    cell.button.Height(box.h);
    cell.content.Width(box.w);
    cell.content.Height(box.h);
    if (style_ == GridStyle::File) {
        const double imageH = std::max(1.0, box.h - kFileTopPad - kFileCaptionH);
        cell.mediaRow.Height(GridLength(imageH + kFileTopPad, GridUnitType::Pixel));
        cell.captionRow.Height(GridLength(kFileCaptionH, GridUnitType::Pixel));
        cell.photoArea.Width(std::max(1.0, box.w - 2.0 * kFileSidePad));
        cell.photoArea.Height(imageH);
        cell.photoArea.Margin(Thickness{ kFileSidePad, kFileTopPad, 0.0, 0.0 });
        cell.photoArea.CornerRadius(CornerRadius{ kFilePhotoRadius, kFilePhotoRadius, kFilePhotoRadius, kFilePhotoRadius });
        cell.image.Stretch(Stretch::Uniform);
    } else {
        const double r = style_ == GridStyle::Aspect ? kAspectRadius : fluid::kGridRadius;
        cell.mediaRow.Height(GridLength(std::max(1.0, box.h), GridUnitType::Pixel));
        cell.captionRow.Height(GridLength(0.0, GridUnitType::Pixel));
        cell.photoArea.Width(std::max(1.0, box.w));
        cell.photoArea.Height(std::max(1.0, box.h));
        cell.photoArea.Margin(Thickness{ 0.0, 0.0, 0.0, 0.0 });
        cell.photoArea.CornerRadius(CornerRadius{ r, r, r, r });
        cell.image.Stretch(Stretch::UniformToFill);
    }
}

void ImageGrid::applyCellState(Cell& cell) {
    if (!cell.button) return;
    const bool selected = (cell.boundIndex >= 0 && cell.boundIndex == current_);
    const bool file = (style_ == GridStyle::File);
    const bool namesOnHover = !file;
    const bool showCaption = showFilenames_ && file;
    cell.placeholder.Foreground(makeBrush(palette_.muted));
    cell.placeholder.Visibility(cell.hasSource ? Visibility::Collapsed : Visibility::Visible);
    cell.photoArea.Background(makeBrush(palette_.subtle));
    cell.hoverOverlay.Background(makeHoverGradient());
    cell.hoverOverlay.Visibility(file ? Visibility::Collapsed : Visibility::Visible);
    cell.nameOverlay.Foreground(makeBrush(palette_.white));
    cell.nameOverlay.Visibility(namesOnHover ? Visibility::Visible : Visibility::Collapsed);
    if (namesOnHover && !cell.hovered) {
        cell.nameOverlay.Opacity(showFilenames_ ? 0.95 : 0.0);
        cell.nameTranslate.Y(showFilenames_ ? 0.0 : kNameRestY);
    }
    cell.caption.Visibility(showCaption ? Visibility::Visible : Visibility::Collapsed);
    cell.captionName.Foreground(makeBrush(palette_.primary));
    cell.captionInfo.Foreground(makeBrush(palette_.secondary));
    if (cell.cardBack) {
        if (file) {
            const Color bg = selected ? palette_.selected : (cell.hovered ? palette_.hover : palette_.card);
            cell.cardBack.Visibility(Visibility::Visible);
            cell.cardBack.Background(makeBrush(bg));
            cell.cardBack.BorderBrush(makeBrush(selected ? withAlpha(palette_.accent, 120) : palette_.border));
        } else {
            cell.cardBack.Visibility(Visibility::Collapsed);
        }
    }
    // Button 模板始终透明：悬停/选中/焦点视觉全部由卡片底层与覆盖环承担。
    const Color clear = withAlpha(palette_.page, 0);
    cell.button.Background(makeBrush(clear));
    cell.button.BorderBrush(makeBrush(clear));
    cell.button.BorderThickness(Thickness{ 0, 0, 0, 0 });
    cell.button.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
    Automation::AutomationProperties::SetItemStatus(cell.button, hstring(selected ? L"已选中" : L"未选中"));
}

void ImageGrid::buildCellAnimations(Cell& cell) {
    if (!cell.scale || !cell.image) return;
    const bool namesOnHover = style_ != GridStyle::File;
    const double restNameOpacity = showFilenames_ ? 0.95 : 0.0;
    const double restNameY = showFilenames_ ? 0.0 : kNameRestY;
    const double rest = restOpacity();
    auto build = [&](bool hovered) {
        Storyboard sb;
        auto kids = sb.Children();
        const double ms = hovered ? kHoverInMs : kHoverOutMs;
        kids.Append(makeToAnimation(cell.scale, L"ScaleX", hovered ? kHoverScale : 1.0, ms));
        kids.Append(makeToAnimation(cell.scale, L"ScaleY", hovered ? kHoverScale : 1.0, ms));
        kids.Append(makeToAnimation(cell.image, L"Opacity", hovered ? 1.0 : rest, ms));
        if (style_ != GridStyle::File) {
            kids.Append(makeToAnimation(cell.hoverOverlay, L"Opacity", hovered ? 1.0 : 0.0, ms));
        }
        if (namesOnHover) {
            kids.Append(makeToAnimation(cell.nameOverlay, L"Opacity", hovered ? 1.0 : restNameOpacity, ms));
            kids.Append(makeToAnimation(cell.nameTranslate, L"Y", hovered ? 0.0 : restNameY, ms));
        }
        return sb;
    };
    cell.hoverIn = build(true);
    cell.hoverOut = build(false);
}

void ImageGrid::applyHoverVisual(Cell& cell, bool hovered, bool animate) {
    cell.hovered = hovered;
    if (animate && !reduceMotion_ && cell.hoverIn && cell.hoverOut) {
        try {
            // 不 Stop 另一条 Storyboard：后启动的动画自然接管当前值，快速划过不会排队或跳变。
            if (hovered) cell.hoverIn.Begin();
            else cell.hoverOut.Begin();
        } catch (...) {}
    } else {
        auto stopOne = [](Storyboard const& sb) {
            if (!sb) return;
            try { sb.Stop(); } catch (...) {}
        };
        stopOne(cell.hoverIn);
        stopOne(cell.hoverOut);
        const bool namesOnHover = style_ != GridStyle::File;
        cell.scale.ScaleX(hovered ? kHoverScale : 1.0);
        cell.scale.ScaleY(hovered ? kHoverScale : 1.0);
        cell.image.Opacity(hovered ? 1.0 : restOpacity());
        cell.hoverOverlay.Opacity((style_ != GridStyle::File && hovered) ? 1.0 : 0.0);
        cell.nameOverlay.Opacity(namesOnHover ? (hovered ? 1.0 : (showFilenames_ ? 0.95 : 0.0)) : 0.0);
        cell.nameTranslate.Y(namesOnHover ? (hovered || showFilenames_ ? 0.0 : kNameRestY) : kNameRestY);
    }
    if (style_ == GridStyle::File) applyCellState(cell);
}

void ImageGrid::refreshAllCellVisuals() {
    for (auto& cp : cells_) {
        Cell& cell = *cp;
        stopCellAnimations(cell);
        cell.translate.X(0.0);
        cell.translate.Y(0.0);
        cell.scale.ScaleX(1.0);
        cell.scale.ScaleY(1.0);
        cell.image.Opacity(restOpacity());
        cell.hoverOverlay.Opacity(0.0);
        cell.nameOverlay.Opacity(0.0);
        cell.nameTranslate.Y(kNameRestY);
        buildCellAnimations(cell);
        applyCellState(cell);
        if (cell.hovered) applyHoverVisual(cell, true, false);
    }
    try { if (ringTimer_) ringTimer_.Stop(); } catch (...) {}
    hideRings_ = false;
    if (ringLayer_) ringLayer_.Opacity(1.0);
    updateRings();
}

void ImageGrid::bindCell(Cell& cell, int index) {
    cell.boundIndex = index;
    resetCellVisual(cell);
    const auto& entry = entries_[static_cast<std::size_t>(index)];
    const std::wstring key = stableKeyOf(index);

    cell.captionName.Text(hstring(entry.name));
    cell.captionInfo.Text(hstring(captionInfoOf(entry)));
    cell.nameOverlay.Text(hstring(entry.name));
    ToolTipService::SetToolTip(cell.button, box_value(hstring(entry.name)));
    Automation::AutomationProperties::SetName(cell.button, hstring(entry.name));
    Automation::AutomationProperties::SetHelpText(cell.button, hstring(L"第 " + std::to_wstring(index + 1) + L" 张，共 " + std::to_wstring(entries_.size()) + L" 张。单击选择，双击或按 Enter 打开单图视图"));

    // 最近绑定过的源（LRU）立即显示，避免滚动回看时闪烁；回调仍会补齐生成号与比例。
    if (const auto cached = cachedThumbnail(key)) {
        cell.thumbnail = cached;
        cell.hasSource = true;
        cell.image.Source(cached);
    }
    applyCellState(cell);

    const std::uint64_t gen = ++nextGeneration_;
    cell.generation = gen;
    if (!requester_) return;

    std::uint32_t tw = 240;
    std::uint32_t th = 240;
    if (style_ == GridStyle::File) {
        double w = targetColumnW_;
        double h = w * 0.66;
        if (index < static_cast<int>(boxes_.size())) {
            w = boxes_[static_cast<std::size_t>(index)].w;
            h = std::max(1.0, boxes_[static_cast<std::size_t>(index)].h - kFileTopPad - kFileCaptionH);
        }
        tw = static_cast<std::uint32_t>(std::lround(std::max(240.0, std::max(20.0, w - 2.0 * kFileSidePad) * 2.0)));
        th = static_cast<std::uint32_t>(std::lround(std::max(160.0, h * 2.0)));
    } else if (style_ == GridStyle::Aspect) {
        const auto side = static_cast<std::uint32_t>(std::lround(std::max(320.0, targetRowHeight() * 2.0)));
        tw = side;
        th = side;
    } else if (index < static_cast<int>(boxes_.size())) {
        const double w = boxes_[static_cast<std::size_t>(index)].w;
        tw = static_cast<std::uint32_t>(std::lround(std::max(240.0, w * 2.0)));
        th = tw;
    }

    requester_(entry, tw, th, [this, gen, key](SoftwareBitmapSource src, double aspect) {
        if (src) cacheThumbnail(key, src);
        for (auto& cp : cells_) {
            Cell& c = *cp;
            if (c.generation == gen) {
                if (src) {
                    c.thumbnail = src;
                    c.hasSource = true;
                    c.image.Source(src);
                    c.placeholder.Visibility(Visibility::Collapsed);
                }
                break;
            }
        }
        if (recordAspect(key, aspect)) scheduleAspectReflow();
    });
}

// ============================================================ 可见窗口布局

void ImageGrid::layoutVisible(double topOverride) {
    if (!active_) { reflowAnimatePending_ = false; return; }
    if (viewportW_ < 2.0 || viewportH_ < 2.0) {
        viewportW_ = root_.ActualWidth();
        viewportH_ = root_.ActualHeight();
        if (viewportW_ < 2.0 || viewportH_ < 2.0) { reflowAnimatePending_ = false; return; }
        updateGeometry();
    }
    if (entries_.empty() || rows_.empty()) {
        reflowAnimatePending_ = false;
        collapseAllCells();
        if (!hideRings_) updateRings();
        return;
    }
    if (boxes_.size() != entries_.size()) updateGeometry();
    const double top = topOverride >= 0.0 ? topOverride : scroller_.VerticalOffset();
    const int rowCount = static_cast<int>(rows_.size());
    int firstRow = rowIndexForOffset(top) - 2;
    int lastRow = rowIndexForOffset(top + std::max(viewportH_, 1.0)) + 2;
    firstRow = std::clamp(firstRow, 0, rowCount - 1);
    lastRow = std::clamp(lastRow, 0, rowCount - 1);
    const int firstIdx = rows_[static_cast<std::size_t>(firstRow)].first;
    const int lastIdx = std::min(count() - 1, rows_[static_cast<std::size_t>(lastRow)].first + rows_[static_cast<std::size_t>(lastRow)].count - 1);
    const bool animateReflow = reflowAnimatePending_ && !reduceMotion_;
    reflowAnimatePending_ = false;

    std::vector<char> used(cells_.size(), 0);
    for (int idx = firstIdx; idx <= lastIdx; ++idx) {
        int chosen = -1;
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            if (!used[i] && cells_[i]->boundIndex == idx) { chosen = static_cast<int>(i); break; }
        }
        if (chosen < 0) {
            for (std::size_t i = 0; i < cells_.size(); ++i) {
                if (!used[i] && cells_[i]->boundIndex < 0) { chosen = static_cast<int>(i); break; }
            }
        }
        if (chosen < 0) {
            for (std::size_t i = 0; i < cells_.size(); ++i) {
                if (!used[i]) { chosen = static_cast<int>(i); break; }
            }
        }
        if (chosen < 0) {
            auto np = makeCell();
            chosen = static_cast<int>(cells_.size());
            canvas_.Children().Append(np->button);
            cells_.push_back(std::move(np));
            used.push_back(0);
        }
        used[static_cast<std::size_t>(chosen)] = 1;
        Cell& cell = *cells_[static_cast<std::size_t>(chosen)];
        const Box& box = boxes_[static_cast<std::size_t>(idx)];
        const bool rebound = (cell.boundIndex != idx);
        if (rebound) bindCell(cell, idx);
        applyCellGeometry(cell, box);
        if (animateReflow && !rebound && cell.reflowOldIndex == idx) {
            const double dx = cell.reflowOldScreenX - box.x;
            const double dy = cell.reflowOldScreenY - (box.y - top);
            if (std::abs(dx) > 0.5 || std::abs(dy) > 0.5) startReflowAnimation(cell, dx, dy);
        }
        cell.button.Visibility(Visibility::Visible);
    }
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        if (i < used.size() && used[i]) continue;
        Cell& cell = *cells_[i];
        if (cell.button.Visibility() != Visibility::Collapsed) {
            cell.button.Visibility(Visibility::Collapsed);
            cell.generation = ++nextGeneration_;
            cell.boundIndex = -1;
            stopCellAnimations(cell);
            resetCellVisual(cell);
        }
    }
    if (!hideRings_ && !animateReflow) updateRings();
}

// ============================================================ 列宽与重排

void ImageGrid::setTargetColumnWidthDip(double dip) {
    if (!std::isfinite(dip)) return;
    const double clamped = std::clamp(dip, kMinTargetColumn, kMaxTargetColumn);
    if (std::abs(clamped - targetColumnW_) < 0.01) return;
    targetColumnW_ = clamped;
    if (viewportW_ < 2.0) {
        viewportW_ = root_.ActualWidth();
        viewportH_ = root_.ActualHeight();
    }
    if (viewportW_ >= 2.0) relayoutPreservingAnchor();
    else updateGeometry();
}

bool ImageGrid::adjustTargetColumnWidthByWheel(double delta) {
    if (!active_ || !std::isfinite(delta) || delta == 0.0) return false;
    const double next = targetColumnW_ + (delta / 120.0) * 12.0;
    return changeColumnWidth(next, false, 0.0, 0.0);
}

bool ImageGrid::adjustTargetColumnWidthAt(double delta, double anchorX, double anchorY) {
    if (!active_ || !std::isfinite(delta) || delta == 0.0) return false;
    const double next = targetColumnW_ + (delta / 120.0) * 12.0;
    return changeColumnWidth(next, true, anchorX, anchorY);
}

bool ImageGrid::changeColumnWidth(double nextTarget, bool pointerAnchor, double anchorX, double anchorY) {
    if (!active_ || !std::isfinite(nextTarget) || !std::isfinite(anchorX) || !std::isfinite(anchorY)) return false;
    const double clamped = std::clamp(nextTarget, kMinTargetColumn, kMaxTargetColumn);
    if (std::abs(clamped - targetColumnW_) < 0.01) return false;

    const double oldOffset = scroller_.VerticalOffset();
    int anchorItem = -1;
    double fy = 0.0;
    double screenY = 0.0;
    if (!entries_.empty() && boxes_.size() == entries_.size() && !rows_.empty()) {
        if (pointerAnchor) {
            // 指针下/最近的照片作为视觉锚点：记录指针在照片高度方向的比例位置。
            const double contentY = oldOffset + anchorY;
            double best = std::numeric_limits<double>::max();
            for (int i = 0; i < static_cast<int>(boxes_.size()); ++i) {
                const Box& b = boxes_[static_cast<std::size_t>(i)];
                const double bw = std::max(b.w, 1.0);
                const double bh = std::max(b.h, 1.0);
                const double cx = std::clamp(anchorX, b.x, b.x + bw);
                const double cy = std::clamp(contentY, b.y, b.y + bh);
                const double dx = anchorX - cx;
                const double dy = contentY - cy;
                const double d = dx * dx + dy * dy;
                if (d < best) {
                    best = d;
                    anchorItem = i;
                    fy = std::clamp((contentY - b.y) / bh, 0.0, 1.0);
                }
            }
            if (anchorItem >= 0) screenY = anchorY;
        } else {
            const int idx = topAnchorIndex();
            if (idx >= 0 && idx < static_cast<int>(boxes_.size())) {
                anchorItem = idx;
                fy = 0.0;
                screenY = boxes_[static_cast<std::size_t>(idx)].y - oldOffset;
            }
        }
    }

    targetColumnW_ = clamped;
    if (viewportW_ < 2.0) {
        viewportW_ = root_.ActualWidth();
        viewportH_ = root_.ActualHeight();
    }
    if (viewportW_ < 2.0 || viewportH_ < 2.0) { updateGeometry(); return true; }

    const bool animate = !reduceMotion_;
    if (animate) {
        captureReflowOrigins(oldOffset);
        beginRingHide();
    }
    updateGeometry();
    if (anchorItem >= 0 && anchorItem < static_cast<int>(boxes_.size())) {
        const Box& nb = boxes_[static_cast<std::size_t>(anchorItem)];
        const double newOffset = std::clamp(nb.y + fy * nb.h - screenY, 0.0, maxVerticalOffset());
        updateStableAnchorFromOffset(newOffset);
        scroller_.ScrollToVerticalOffset(newOffset);
        layoutVisible(newOffset);
    } else {
        layoutVisible();
    }
    reflowAnimatePending_ = false;
    if (!animate) revealRingsNow();
    return true;
}

// ============================================================ 焦点环覆盖层

void ImageGrid::ensureRing(std::size_t slot, Border& ring) {
    while (rings_.size() <= slot) {
        Border b;
        b.IsHitTestVisible(false);
        b.Visibility(Visibility::Collapsed);
        b.BorderBrush(makeBrush(palette_.accent));
        b.BorderThickness(Thickness{ kRingThickness, kRingThickness, kRingThickness, kRingThickness });
        if (ringLayer_) ringLayer_.Children().Append(b);
        rings_.push_back(b);
    }
    ring = rings_[slot];
}

void ImageGrid::updateRings() {
    if (!ringLayer_) return;
    int slot = 0;
    if (!hideRings_) {
        auto place = [this, &slot](int index, double opacity) {
            if (index < 0 || index >= static_cast<int>(boxes_.size())) return;
            bool visibleCell = false;
            for (auto& cp : cells_) {
                if (cp->boundIndex == index && cp->button && cp->button.Visibility() == Visibility::Visible) { visibleCell = true; break; }
            }
            if (!visibleCell) return;
            Border ring{ nullptr };
            ensureRing(static_cast<std::size_t>(slot), ring);
            ++slot;
            if (!ring) return;
            const Box& b = boxes_[static_cast<std::size_t>(index)];
            double x = b.x;
            double y = b.y;
            double w = b.w;
            double h = b.h;
            double r = kFileCardRadius;
            if (style_ == GridStyle::File) {
                x -= 0.5;
                y -= 0.5;
                w += 1.0;
                h += 1.0;
                r = kFileCardRadius + 0.5;
            } else {
                x -= kRingPad;
                y -= kRingPad;
                w += 2.0 * kRingPad;
                h += 2.0 * kRingPad;
                r = (style_ == GridStyle::Aspect ? kAspectRadius : fluid::kGridRadius) + kRingPad;
            }
            Canvas::SetLeft(ring, x);
            Canvas::SetTop(ring, y);
            ring.Width(std::max(1.0, w));
            ring.Height(std::max(1.0, h));
            ring.CornerRadius(CornerRadius{ r, r, r, r });
            ring.BorderThickness(Thickness{ kRingThickness, kRingThickness, kRingThickness, kRingThickness });
    ring.BorderBrush(makeBrush(withAlpha(palette_.accent, 225)));
            ring.Opacity(opacity);
            ring.Visibility(Visibility::Visible);
        };
        if (current_ >= 0) place(current_, 1.0);
        for (auto& cp : cells_) {
            if (cp->boundIndex >= 0 && cp->boundIndex != current_ && cp->button && cp->button.Visibility() == Visibility::Visible &&
                cp->button.FocusState() != FocusState::Unfocused) {
                place(cp->boundIndex, 0.85);
                break;
            }
        }
    }
    for (std::size_t i = static_cast<std::size_t>(slot); i < rings_.size(); ++i) {
        rings_[i].Visibility(Visibility::Collapsed);
    }
    ringLayer_.Opacity(hideRings_ ? 0.0 : 1.0);
}

void ImageGrid::ensureRingTimer() {
    if (ringTimer_) return;
    try {
        auto queue = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        if (!queue) return;
        ringTimer_ = queue.CreateTimer();
        ringTimer_.Interval(std::chrono::milliseconds(static_cast<int>(kRingRevealMs)));
        ringTimer_.IsRepeating(false);
        ringTimer_.Tick([this](auto&&, auto&&) { onRingTimer(); });
    } catch (...) {
        ringTimer_ = nullptr;
    }
}

void ImageGrid::beginRingHide() {
    if (!ringLayer_) return;
    hideRings_ = true;
    ringLayer_.Opacity(0.0);
    for (auto& ring : rings_) ring.Visibility(Visibility::Collapsed);
    ensureRingTimer();
    if (ringTimer_) {
        try {
            ringTimer_.Stop();
            ringTimer_.Start();
        } catch (...) {}
    } else {
        hideRings_ = false;
        ringLayer_.Opacity(1.0);
    }
}

void ImageGrid::onRingTimer() {
    try { if (ringTimer_) ringTimer_.Stop(); } catch (...) {}
    hideRings_ = false;
    if (ringLayer_) ringLayer_.Opacity(1.0);
    updateRings();
}

void ImageGrid::revealRingsNow() {
    try { if (ringTimer_) ringTimer_.Stop(); } catch (...) {}
    hideRings_ = false;
    if (ringLayer_) ringLayer_.Opacity(1.0);
    updateRings();
}

// ============================================================ 查询接口

int ImageGrid::visibleCellCount() const {
    int n = 0;
    for (const auto& cp : cells_) {
        if (cp->button && cp->button.Visibility() == Visibility::Visible) ++n;
    }
    return n;
}

bool ImageGrid::cellRectOf(int index, winrt::Windows::Foundation::Rect& rectInRoot) {
    if (index < 0 || index >= static_cast<int>(boxes_.size()) || !canvas_ || !root_) return false;
    const Box& b = boxes_[static_cast<std::size_t>(index)];
    double px = b.x;
    double py = b.y;
    double pw = b.w;
    double ph = b.h;
    if (style_ == GridStyle::File) {
        px += kFileSidePad;
        py += kFileTopPad;
        pw = std::max(0.0, pw - 2.0 * kFileSidePad);
        ph = std::max(0.0, ph - kFileTopPad - kFileCaptionH);
    }
    try {
        const auto origin = canvas_.TransformToVisual(root_).TransformPoint(winrt::Windows::Foundation::Point{ static_cast<float>(px), static_cast<float>(py) });
        rectInRoot = winrt::Windows::Foundation::Rect{ static_cast<float>(origin.X), static_cast<float>(origin.Y), static_cast<float>(pw), static_cast<float>(ph) };
        return true;
    } catch (...) {
        return false;
    }
}

SoftwareBitmapSource ImageGrid::thumbnailOf(int index) const {
    if (index < 0 || index >= count()) return nullptr;
    for (const auto& cp : cells_) {
        const Cell& c = *cp;
        if (c.boundIndex == index && c.button && c.button.Visibility() == Visibility::Visible && c.hasSource && c.thumbnail) {
            return c.thumbnail;
        }
    }
    return cachedThumbnail(stableKeyOf(index));
}

} // namespace shijing::ui
