#include "pch.h"
#include "Widgets/ImageGrid.h"
#include "Ui/Ui.h"

#include <algorithm>
#include <cmath>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Input;

namespace shijing::ui {

namespace {
constexpr double kMargin = 18.0;
constexpr double kSpacing = 14.0;
constexpr double kMinTargetColumn = 96.0;
constexpr double kMaxTargetColumn = 280.0;
} // namespace

ImageGrid::ImageGrid() : palette_(lightPalette()) {
    root_ = Grid{};
    scroller_ = ScrollViewer{};
    canvas_ = Canvas{};
    root_.HorizontalAlignment(HorizontalAlignment::Stretch);
    root_.VerticalAlignment(VerticalAlignment::Stretch);
    setRole(root_, L"bg:page");

    scroller_.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
    scroller_.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroller_.HorizontalScrollMode(ScrollMode::Disabled);
    scroller_.VerticalScrollMode(ScrollMode::Enabled);
    scroller_.ZoomMode(ZoomMode::Disabled);
    setRole(scroller_, L"bg:page");
    canvas_.HorizontalAlignment(HorizontalAlignment::Left);
    canvas_.VerticalAlignment(VerticalAlignment::Top);
    setRole(canvas_, L"bg:page");
    scroller_.Content(canvas_);
    root_.Children().Append(scroller_);

    root_.SizeChanged([this](auto&&, SizeChangedEventArgs const& args) {
        viewportW_ = args.NewSize().Width;
        viewportH_ = args.NewSize().Height;
        if (!active_ || viewportW_ < 2.0 || viewportH_ < 2.0) return;
        if (pendingAnchorIndex_ >= 0) {
            tryApplyPendingAnchor();
            if (pendingEnsureVisible_) { pendingEnsureVisible_ = false; ensureVisible(current_); }
            return;
        }
        if (stableAnchorIndex_ < 0) updateStableAnchorFromOffset(scroller_.VerticalOffset());
        updateGeometry();
        if (stableAnchorIndex_ >= 0 && stableAnchorIndex_ < static_cast<int>(entries_.size())) restoreAnchor(stableAnchorIndex_, stableAnchorOffsetDip_);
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
        const auto props = e.GetCurrentPoint(root_).Properties();
        if (props.IsHorizontalMouseWheel()) return;
        const int delta = props.MouseWheelDelta();
        if (delta == 0) return;
        adjustTargetColumnWidthByWheel(static_cast<double>(std::clamp(delta, -960, 960)));
        e.Handled(true);
    });
    debugLog(L"ImageGrid ctor exit");
}

void ImageGrid::setPalette(const Palette& palette) {
    palette_ = palette;
    applyRoleToElement(root_, L"bg:page", palette_);
    applyRoleToElement(scroller_, L"bg:page", palette_);
    applyRoleToElement(canvas_, L"bg:page", palette_);
    for (auto& cell : cells_) {
        if (cell.button) applyCellStyle(cell);
    }
}

void ImageGrid::setEntries(const std::vector<FileEntry>& entries) {
    entries_ = entries;
    if (current_ >= static_cast<int>(entries_.size())) current_ = -1;
    for (auto& cell : cells_) {
        cell.generation = ++nextGeneration_;
        cell.boundIndex = -1;
        if (cell.clickIndex) *cell.clickIndex = -1;
        cell.image.Source(nullptr);
        cell.button.Visibility(Visibility::Collapsed);
    }
    updateGeometry();
    if (pendingAnchorIndex_ >= 0) tryApplyPendingAnchor();
    else layoutVisible();
}

void ImageGrid::updateGeometry() {
    if (viewportW_ <= 0.0) viewportW_ = std::max(1.0, root_.ActualWidth());
    if (viewportH_ <= 0.0) viewportH_ = std::max(1.0, root_.ActualHeight());
    const double avail = std::max(80.0, viewportW_ - 2.0 * kMargin - 14.0);
    columns_ = std::max(1, static_cast<int>(std::floor((avail + kSpacing) / (targetColumnW_ + kSpacing))));
    cellW_ = std::floor((avail - static_cast<double>(columns_ - 1) * kSpacing) / static_cast<double>(columns_));
    imageH_ = std::round(cellW_ * 0.66);
    cellH_ = imageH_ + 27.0;
    rowStride_ = cellH_ + kSpacing;
    const int rows = entries_.empty() ? 0 : (static_cast<int>(entries_.size()) + columns_ - 1) / columns_;
    const double contentH = rows == 0 ? 0.0 : kMargin * 2.0 + rows * cellH_ + (rows - 1) * kSpacing;
    canvas_.Width(std::max(viewportW_, 1.0));
    canvas_.Height(std::max(contentH, viewportH_));
    for (auto& cell : cells_) {
        cell.button.Width(cellW_);
        cell.button.Height(cellH_);
        cell.image.Width(cellW_ - 4.0);
        cell.image.Height(imageH_ - 4.0);
        if (cell.imageHost) cell.imageHost.Height(imageH_);
    }
}

ImageGrid::Cell ImageGrid::makeCell() {
    Cell cell;
    cell.button = Button{};
    cell.button.Padding(Thickness{ 0, 0, 0, 0 });
    cell.button.BorderThickness(Thickness{ 2, 2, 2, 2 });
    cell.button.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    cell.button.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    cell.button.VerticalContentAlignment(VerticalAlignment::Top);
    cell.button.HorizontalAlignment(HorizontalAlignment::Left);
    cell.button.VerticalAlignment(VerticalAlignment::Top);
    cell.button.Width(cellW_);
    cell.button.Height(cellH_);
    cell.button.UseSystemFocusVisuals(true);
    cell.button.Background(makeBrush(withAlpha(palette_.primary, 0)));
    cell.button.BorderBrush(makeBrush(withAlpha(palette_.accent, 0)));

    StackPanel stack;
    stack.HorizontalAlignment(HorizontalAlignment::Stretch);
    stack.VerticalAlignment(VerticalAlignment::Top);
    stack.Spacing(5);

    Border imageHost;
    imageHost.Height(imageH_);
    imageHost.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    imageHost.Background(makeBrush(palette_.subtle));
    imageHost.BorderThickness(Thickness{ 1, 1, 1, 1 });
    imageHost.BorderBrush(makeBrush(palette_.border));
    imageHost.HorizontalAlignment(HorizontalAlignment::Stretch);

    Grid inner;
    inner.Background(makeBrush(palette_.subtle));
    inner.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
    FontIcon ph = makeIcon(L"\uE8B9", 24);
    ph.Foreground(makeBrush(palette_.muted));
    ph.Opacity(0.55);
    ph.HorizontalAlignment(HorizontalAlignment::Center);
    ph.VerticalAlignment(VerticalAlignment::Center);
    inner.Children().Append(ph);
    cell.image = Image{};
    cell.image.Stretch(Stretch::UniformToFill);
    cell.image.HorizontalAlignment(HorizontalAlignment::Stretch);
    cell.image.VerticalAlignment(VerticalAlignment::Stretch);
    cell.image.Width(cellW_ - 4.0);
    cell.image.Height(imageH_ - 4.0);
    inner.Children().Append(cell.image);
    imageHost.Child(inner);
    cell.imageHost = imageHost;
    stack.Children().Append(imageHost);

    cell.name = TextBlock{};
    cell.name.FontSize(12.5);
    cell.name.TextTrimming(TextTrimming::CharacterEllipsis);
    cell.name.TextWrapping(TextWrapping::NoWrap);
    cell.name.HorizontalAlignment(HorizontalAlignment::Stretch);
    cell.name.Margin(Thickness{ 3, 0, 3, 0 });
    cell.name.Foreground(makeBrush(palette_.secondary));
    stack.Children().Append(cell.name);
    cell.button.Content(stack);

    cell.clickIndex = std::make_shared<int>(-1);
    cell.button.Click([this, idx = cell.clickIndex](winrt::Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
        if (*idx >= 0 && onOpen_) onOpen_(*idx);
    });
    return cell;
}

void ImageGrid::bindCell(Cell& cell, int index) {
    cell.boundIndex = index;
    if (cell.clickIndex) *cell.clickIndex = index;
    cell.image.Source(nullptr);
    const auto& entry = entries_[static_cast<std::size_t>(index)];
    cell.name.Text(hstring(entry.name));
    ToolTipService::SetToolTip(cell.button, box_value(hstring(entry.name)));
    Automation::AutomationProperties::SetName(cell.button, hstring(entry.name));
    Automation::AutomationProperties::SetHelpText(cell.button, hstring(L"第 " + std::to_wstring(index + 1) + L" 张，共 " + std::to_wstring(entries_.size()) + L" 张。按 Enter 打开单图视图"));
    applyCellStyle(cell);
    const std::uint64_t gen = ++nextGeneration_;
    cell.generation = gen;
    if (!requester_) return;
    const std::uint32_t tw = static_cast<std::uint32_t>(std::max(240.0, cellW_ * 2.0));
    const std::uint32_t th = static_cast<std::uint32_t>(std::max(160.0, imageH_ * 2.0));
    requester_(entry, tw, th, [this, gen](SoftwareBitmapSource src) {
        for (auto& c : cells_) {
            if (c.generation == gen) {
                if (src && c.boundIndex >= 0) c.image.Source(src);
                break;
            }
        }
    });
}

void ImageGrid::applyCellStyle(Cell& cell) {
    if (!cell.button) return;
    const bool active = cell.boundIndex == current_;
    cell.button.BorderBrush(makeBrush(active ? palette_.accent : withAlpha(palette_.accent, 0)));
    cell.button.Background(makeBrush(active ? palette_.selected : withAlpha(palette_.primary, 0)));
    if (cell.name) cell.name.Foreground(makeBrush(active ? palette_.accent : palette_.secondary));
    Automation::AutomationProperties::SetItemStatus(cell.button, hstring(active ? L"已选中" : L"未选中"));
}

void ImageGrid::layoutVisible() {
    if (!active_) return;
    if (viewportW_ < 2.0 || viewportH_ < 2.0) {
        viewportW_ = root_.ActualWidth();
        viewportH_ = root_.ActualHeight();
        if (viewportW_ < 2.0 || viewportH_ < 2.0) return;
        updateGeometry();
    }
    if (entries_.empty()) {
        for (auto& c : cells_) {
            c.button.Visibility(Visibility::Collapsed);
            c.generation = ++nextGeneration_;
            c.boundIndex = -1;
            if (c.clickIndex) *c.clickIndex = -1;
            c.image.Source(nullptr);
        }
        return;
    }
    const double top = scroller_.VerticalOffset();
    const int rows = (static_cast<int>(entries_.size()) + columns_ - 1) / columns_;
    const int firstRow = std::clamp(static_cast<int>(std::floor((top - kMargin) / rowStride_)) - 2, 0, rows - 1);
    const int lastRow = std::clamp(static_cast<int>(std::floor((top + viewportH_ - kMargin) / rowStride_)) + 2, 0, rows - 1);
    std::vector<int> wanted;
    wanted.reserve(static_cast<std::size_t>((lastRow - firstRow + 1) * columns_));
    for (int r = firstRow; r <= lastRow; ++r) {
        for (int c = 0; c < columns_; ++c) {
            const int idx = r * columns_ + c;
            if (idx >= static_cast<int>(entries_.size())) break;
            wanted.push_back(idx);
        }
    }
    std::vector<char> used(cells_.size(), 0);
    for (int idx : wanted) {
        int chosen = -1;
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            if (!used[i] && cells_[i].boundIndex == idx) { chosen = static_cast<int>(i); break; }
        }
        if (chosen < 0) {
            for (std::size_t i = 0; i < cells_.size(); ++i) {
                if (!used[i] && cells_[i].boundIndex < 0) { chosen = static_cast<int>(i); break; }
            }
        }
        if (chosen < 0) {
            for (std::size_t i = 0; i < cells_.size(); ++i) {
                if (!used[i]) { chosen = static_cast<int>(i); break; }
            }
        }
        if (chosen < 0) {
            cells_.push_back(makeCell());
            canvas_.Children().Append(cells_.back().button);
            used.push_back(0);
            chosen = static_cast<int>(cells_.size()) - 1;
        }
        used[static_cast<std::size_t>(chosen)] = 1;
        Cell& cell = cells_[static_cast<std::size_t>(chosen)];
        if (cell.boundIndex != idx) bindCell(cell, idx);
        const int row = idx / columns_;
        const int col = idx % columns_;
        Canvas::SetLeft(cell.button, kMargin + static_cast<double>(col) * (cellW_ + kSpacing));
        Canvas::SetTop(cell.button, kMargin + static_cast<double>(row) * rowStride_);
        cell.button.Visibility(Visibility::Visible);
    }
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        if (i < used.size() && used[i]) continue;
        Cell& cell = cells_[i];
        if (cell.button.Visibility() != Visibility::Collapsed) {
            cell.button.Visibility(Visibility::Collapsed);
            cell.generation = ++nextGeneration_;
            cell.boundIndex = -1;
            if (cell.clickIndex) *cell.clickIndex = -1;
            cell.image.Source(nullptr);
        }
    }
}

void ImageGrid::setCurrent(int index, bool ensureVisibleNow) {
    if (index < -1 || index >= static_cast<int>(entries_.size())) return;
    current_ = index;
    for (auto& cell : cells_) applyCellStyle(cell);
    if (ensureVisibleNow && current_ >= 0) ensureVisible(current_);
}

int ImageGrid::rowOf(int index) const {
    if (index < 0 || columns_ <= 0) return -1;
    return index / columns_;
}

void ImageGrid::ensureVisible(int index) {
    if (index < 0 || index >= static_cast<int>(entries_.size())) return;
    if (viewportH_ <= 1.0) { viewportH_ = std::max(1.0, root_.ActualHeight()); }
    if (viewportH_ <= 1.0) { pendingEnsureVisible_ = true; return; }
    const double itemTop = kMargin + static_cast<double>(rowOf(index)) * rowStride_;
    const double itemBottom = itemTop + cellH_;
    const double offset = scroller_.VerticalOffset();
    double target = offset;
    if (itemTop < offset + 8.0) target = std::max(0.0, itemTop - 8.0);
    else if (itemBottom > offset + viewportH_ - 8.0) target = std::min(std::max(0.0, canvas_.Height() - viewportH_), itemBottom - viewportH_ + 8.0);
    if (std::abs(target - offset) > 0.5) {
        updateStableAnchorFromOffset(target);
        scroller_.ScrollToVerticalOffset(target);
    }
}

void ImageGrid::focusCurrent(bool ensureVisibleNow) {
    if (current_ < 0) return;
    if (ensureVisibleNow) ensureVisible(current_);
    for (auto& cell : cells_) {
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
    const double target = std::max(0.0, offset);
    updateStableAnchorFromOffset(std::min(target, maxVerticalOffset()));
    scroller_.ScrollToVerticalOffset(target);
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
            if (stableAnchorIndex_ < 0) updateStableAnchorFromOffset(scroller_.VerticalOffset());
            updateGeometry();
            if (stableAnchorIndex_ >= 0 && stableAnchorIndex_ < static_cast<int>(entries_.size())) restoreAnchor(stableAnchorIndex_, stableAnchorOffsetDip_);
            else layoutVisible();
        }
    } else {
        for (auto& c : cells_) {
            c.button.Visibility(Visibility::Collapsed);
            c.generation = ++nextGeneration_;
            c.boundIndex = -1;
            if (c.clickIndex) *c.clickIndex = -1;
            c.image.Source(nullptr);
        }
    }
}

void ImageGrid::relayout() {
    if (!active_) return;
    if (root_.ActualWidth() < 2.0 || root_.ActualHeight() < 2.0) return;
    viewportW_ = root_.ActualWidth();
    viewportH_ = root_.ActualHeight();
    if (pendingAnchorIndex_ >= 0) { tryApplyPendingAnchor(); return; }
    relayoutPreservingAnchor();
}

void ImageGrid::relayoutPreservingAnchor() {
    if (stableAnchorIndex_ < 0) updateStableAnchorFromOffset(scroller_.VerticalOffset());
    updateGeometry();
    if (stableAnchorIndex_ >= 0 && stableAnchorIndex_ < static_cast<int>(entries_.size())) restoreAnchor(stableAnchorIndex_, stableAnchorOffsetDip_);
    else layoutVisible();
}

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
    const double clamped = std::clamp(next, kMinTargetColumn, kMaxTargetColumn);
    if (std::abs(clamped - targetColumnW_) < 0.01) return false;
    setTargetColumnWidthDip(clamped);
    return true;
}

int ImageGrid::topAnchorIndex() const {
    if (entries_.empty() || columns_ <= 0) return -1;
    const int rows = (static_cast<int>(entries_.size()) + columns_ - 1) / columns_;
    const double top = scroller_.VerticalOffset();
    int row = static_cast<int>(std::floor((top - kMargin) / std::max(1.0, rowStride_)));
    row = std::clamp(row, 0, rows - 1);
    return row * columns_;
}

double ImageGrid::topAnchorOffsetDip() const {
    const int idx = topAnchorIndex();
    if (idx < 0) return 0.0;
    const double rowTop = kMargin + static_cast<double>(rowOf(idx)) * rowStride_;
    return scroller_.VerticalOffset() - rowTop;
}

double ImageGrid::maxVerticalOffset() const {
    return std::max(0.0, canvas_.Height() - std::max(viewportH_, 1.0));
}

bool ImageGrid::restoreAnchor(int anchorIndex, double offsetWithinRowDip) {
    if (anchorIndex < 0 || anchorIndex >= static_cast<int>(entries_.size()) || columns_ <= 0) return false;
    const double rowTop = kMargin + static_cast<double>(rowOf(anchorIndex)) * rowStride_;
    const double target = std::clamp(rowTop + offsetWithinRowDip, 0.0, maxVerticalOffset());
    updateStableAnchorFromOffset(target);
    scroller_.ScrollToVerticalOffset(target);
    layoutVisible();
    return true;
}

void ImageGrid::updateStableAnchorFromOffset(double offset) {
    if (entries_.empty() || columns_ <= 0) {
        stableAnchorIndex_ = -1;
        stableAnchorOffsetDip_ = 0.0;
        return;
    }
    const int rows = (static_cast<int>(entries_.size()) + columns_ - 1) / columns_;
    const double clamped = std::clamp(offset, 0.0, maxVerticalOffset());
    int row = static_cast<int>(std::floor((clamped - kMargin) / std::max(1.0, rowStride_)));
    row = std::clamp(row, 0, rows - 1);
    stableAnchorIndex_ = row * columns_;
    stableAnchorOffsetDip_ = clamped - (kMargin + static_cast<double>(row) * rowStride_);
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
    if (pendingAnchorIndex_ >= static_cast<int>(entries_.size())) { pendingAnchorIndex_ = -1; return; }
    updateGeometry();
    const double rowTop = kMargin + static_cast<double>(rowOf(pendingAnchorIndex_)) * rowStride_;
    pendingAnchorIndex_ = -1;
    const double target = std::clamp(rowTop + pendingAnchorOffsetDip_, 0.0, maxVerticalOffset());
    updateStableAnchorFromOffset(target);
    scroller_.ScrollToVerticalOffset(target);
    layoutVisible();
}

int ImageGrid::visibleCellCount() const {
    int n = 0;
    for (const auto& c : cells_) {
        if (c.button && c.button.Visibility() == Visibility::Visible) ++n;
    }
    return n;
}

} // namespace shijing::ui
