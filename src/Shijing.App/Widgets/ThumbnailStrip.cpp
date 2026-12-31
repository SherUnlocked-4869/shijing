#include "pch.h"
#include "Widgets/ThumbnailStrip.h"
#include "Ui/Ui.h"

#include <algorithm>
#include <cmath>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Shapes;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Windows::Foundation;

namespace shijing::ui {

namespace {
constexpr double kStride = 80.0;
constexpr double kEdge = 5.0;
constexpr double kCellTop = 12.0;
constexpr double kCellW = 74.0;
constexpr double kCellH = 50.0;
constexpr double kExtentH = 74.0;
} // namespace

ThumbnailStrip::ThumbnailStrip() : palette_(lightPalette()) {
    root_ = Grid{};
    scroller_ = ScrollViewer{};
    canvas_ = Canvas{};
    root_.Height(kExtentH);
    root_.HorizontalAlignment(HorizontalAlignment::Stretch);
    setRole(root_, L"bg:toolbar");
    debugLog(L"ThumbnailStrip ctor: root set");

    scroller_.HorizontalScrollBarVisibility(ScrollBarVisibility::Hidden);
    scroller_.VerticalScrollBarVisibility(ScrollBarVisibility::Disabled);
    scroller_.HorizontalScrollMode(ScrollMode::Enabled);
    scroller_.VerticalScrollMode(ScrollMode::Disabled);
    scroller_.IsHorizontalRailEnabled(true);
    scroller_.ZoomMode(ZoomMode::Disabled);
    scroller_.HorizontalAlignment(HorizontalAlignment::Stretch);
    scroller_.VerticalAlignment(VerticalAlignment::Stretch);
    setRole(scroller_, L"bg:toolbar");

    canvas_.Height(kExtentH);
    canvas_.VerticalAlignment(VerticalAlignment::Top);
    setRole(canvas_, L"bg:toolbar");
    debugLog(L"ThumbnailStrip ctor: props set");
    scroller_.Content(canvas_);
    root_.Children().Append(scroller_);
    debugLog(L"ThumbnailStrip ctor: content set");

    root_.SizeChanged([this](auto&&, SizeChangedEventArgs const& args) {
        viewportW_ = args.NewSize().Width;
        viewportH_ = args.NewSize().Height;
        if (!active_) return;
        updateExtent();
        layoutVisible();
        if (pendingEnsureVisible_) { pendingEnsureVisible_ = false; scrollToCurrent(); }
    });
    debugLog(L"ThumbnailStrip ctor: size handler set");
    scroller_.ViewChanged([this](auto&&, ScrollViewerViewChangedEventArgs const&) {
        layoutVisible();
    });
    debugLog(L"ThumbnailStrip ctor exit");
}

void ThumbnailStrip::setPalette(const Palette& palette) {
    palette_ = palette;
    applyRoleToElement(root_, L"bg:toolbar", palette_);
    applyRoleToElement(scroller_, L"bg:toolbar", palette_);
    applyRoleToElement(canvas_, L"bg:toolbar", palette_);
    for (auto& cell : cells_) {
        if (cell.border) {
            applyRoleToElement(cell.border, L"bg:subtle", palette_);
            setRole(cell.border, L"bg:subtle|bd:transparent");
        }
    }
    refreshCurrentStyles();
}

void ThumbnailStrip::setEntries(const std::vector<FileEntry>& entries) {
    entries_ = entries;
    if (current_ >= static_cast<int>(entries_.size())) current_ = -1;
    for (auto& cell : cells_) {
        cell.generation = ++nextGeneration_;
        cell.boundIndex = -1;
        cell.used = false;
        cell.image.Source(nullptr);
        cell.border.Visibility(Visibility::Collapsed);
    }
    updateExtent();
    layoutVisible();
}

void ThumbnailStrip::updateExtent() {
    const double contentW = kEdge * 2.0 + static_cast<double>(entries_.size()) * kStride;
    if (viewportW_ <= 0.0) viewportW_ = std::max(1.0, root_.ActualWidth());
    canvas_.Width(std::max(viewportW_, contentW));
    canvas_.Height(kExtentH);
}

ThumbnailStrip::Cell ThumbnailStrip::makeCell() {
    Cell cell;
    cell.border = Button{};
    cell.border.Width(kCellW);
    cell.border.Height(kCellH);
    cell.border.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    cell.border.BorderThickness(Thickness{ 2, 2, 2, 2 });
    cell.border.Background(makeBrush(palette_.subtle));
    cell.border.BorderBrush(makeBrush(withAlpha(palette_.accent, 0)));
    cell.border.Padding(Thickness{ 2, 2, 2, 2 });
    cell.border.HorizontalContentAlignment(HorizontalAlignment::Center);
    cell.border.VerticalContentAlignment(VerticalAlignment::Center);
    cell.border.UseSystemFocusVisuals(true);
    cell.border.HorizontalAlignment(HorizontalAlignment::Left);
    cell.border.VerticalAlignment(VerticalAlignment::Top);

    Grid inner;
    inner.CornerRadius(CornerRadius{ 5, 5, 5, 5 });
    inner.Background(makeBrush(palette_.subtle));
    FontIcon ph = makeIcon(L"\uE8B9", 18);
    ph.Foreground(makeBrush(palette_.muted));
    ph.HorizontalAlignment(HorizontalAlignment::Center);
    ph.VerticalAlignment(VerticalAlignment::Center);
    ph.Opacity(0.55);
    inner.Children().Append(ph);

    cell.image = Image{};
    cell.image.Stretch(Stretch::UniformToFill);
    cell.image.Width(66);
    cell.image.Height(42);
    cell.image.HorizontalAlignment(HorizontalAlignment::Center);
    cell.image.VerticalAlignment(VerticalAlignment::Center);
    inner.Children().Append(cell.image);
    cell.border.Content(inner);
    cell.border.Tag(box_value(hstring(L"bg:subtle|bd:transparent")));
    cell.clickIndex = std::make_shared<int>(-1);
    cell.border.Click([this, idx = cell.clickIndex](winrt::Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
        if (*idx >= 0 && onSelect_) onSelect_(*idx);
    });
    return cell;
}

void ThumbnailStrip::bindCell(Cell& cell, int index) {
    cell.used = true;
    cell.boundIndex = index;
    cell.image.Source(nullptr);
    const auto& entry = entries_[static_cast<std::size_t>(index)];
    ToolTipService::SetToolTip(cell.border, box_value(hstring(entry.name)));
    Automation::AutomationProperties::SetName(cell.border, hstring(L"缩略图 " + std::to_wstring(index + 1) + L" / " + std::to_wstring(entries_.size()) + L"：" + entry.name));
    Automation::AutomationProperties::SetHelpText(cell.border, hstring(L"按 Enter 或单击切换到这张图片"));
    if (cell.clickIndex) *cell.clickIndex = index;
    const std::uint64_t gen = ++nextGeneration_;
    cell.generation = gen;
    if (!requester_) return;
    requester_(entry, 160, 110, [this, gen](SoftwareBitmapSource src) {
        for (auto& c : cells_) {
            if (c.generation == gen) {
                if (src && c.boundIndex >= 0) c.image.Source(src);
                break;
            }
        }
    });
}

void ThumbnailStrip::layoutVisible() {
    if (!active_) return;
    if (viewportW_ <= 0.0) {
        viewportW_ = std::max(1.0, root_.ActualWidth());
        if (viewportW_ <= 1.0) return;
    }
    for (auto& c : cells_) c.used = false;
    if (!entries_.empty()) {
        const double offset = scroller_.HorizontalOffset();
        const int first = std::max(0, static_cast<int>(std::floor((offset - kEdge) / kStride)) - 2);
        const int last = std::min(static_cast<int>(entries_.size()) - 1,
                                  static_cast<int>(std::ceil((offset + viewportW_ - kEdge) / kStride)) + 2);
        int poolIndex = 0;
        for (int i = first; i <= last; ++i) {
            if (poolIndex >= static_cast<int>(cells_.size())) {
                cells_.push_back(makeCell());
                canvas_.Children().Append(cells_.back().border);
            }
            auto& cell = cells_[static_cast<std::size_t>(poolIndex++)];
            Canvas::SetLeft(cell.border, kEdge + static_cast<double>(i) * kStride);
            Canvas::SetTop(cell.border, kCellTop);
            cell.border.Visibility(Visibility::Visible);
            if (cell.boundIndex != i) bindCell(cell, i);
            else cell.used = true;
        }
    }
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        if (!cells_[i].used) {
            cells_[i].generation = ++nextGeneration_;
            cells_[i].boundIndex = -1;
            if (cells_[i].clickIndex) *cells_[i].clickIndex = -1;
            cells_[i].image.Source(nullptr);
            cells_[i].border.Visibility(Visibility::Collapsed);
        }
    }
    refreshCurrentStyles();
}

void ThumbnailStrip::refreshCurrentStyles() {
    for (auto& cell : cells_) {
        if (!cell.border || cell.boundIndex < 0) continue;
        const bool active = cell.boundIndex == current_;
        cell.border.BorderBrush(makeBrush(active ? palette_.accent : withAlpha(palette_.accent, 0)));
        if (active) cell.border.BorderThickness(Thickness{ 2, 2, 2, 2 });
        Automation::AutomationProperties::SetItemStatus(cell.border, hstring(active ? L"已选中" : L"未选中"));
    }
}

void ThumbnailStrip::setCurrent(int index) {
    if (index < -1 || index >= static_cast<int>(entries_.size())) return;
    const bool changed = current_ != index;
    current_ = index;
    refreshCurrentStyles();
    if (changed && current_ >= 0) scrollToCurrent();
}

void ThumbnailStrip::scrollToCurrent() {
    if (current_ < 0 || entries_.empty()) return;
    if (viewportW_ <= 1.0) { pendingEnsureVisible_ = true; return; }
    const double itemLeft = kEdge + static_cast<double>(current_) * kStride;
    const double itemRight = itemLeft + kCellW;
    const double offset = scroller_.HorizontalOffset();
    double target = offset;
    if (itemLeft < offset + 8.0) target = std::max(0.0, itemLeft - 8.0);
    else if (itemRight > offset + viewportW_ - 8.0) target = std::min(std::max(0.0, canvas_.Width() - viewportW_), itemRight - viewportW_ + 8.0);
    if (std::abs(target - offset) > 0.5) scroller_.ScrollToHorizontalOffset(target);
}

void ThumbnailStrip::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    if (active_) {
        viewportW_ = std::max(1.0, root_.ActualWidth());
        updateExtent();
        layoutVisible();
    } else {
        for (auto& cell : cells_) {
            cell.used = false;
            cell.boundIndex = -1;
            cell.generation = ++nextGeneration_;
            if (cell.clickIndex) *cell.clickIndex = -1;
            cell.image.Source(nullptr);
            cell.border.Visibility(Visibility::Collapsed);
        }
    }
}

void ThumbnailStrip::relayout() {
    if (!active_) return;
    if (root_.ActualWidth() < 2.0) return;
    viewportW_ = root_.ActualWidth();
    updateExtent();
    layoutVisible();
}

} // namespace shijing::ui
