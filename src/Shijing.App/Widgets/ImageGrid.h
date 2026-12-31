#pragma once

#include "Ui/Theme.h"
#include "Widgets/Thumbnail.h"

#include <functional>
#include <memory>
#include <vector>

namespace shijing::ui {

// 虚拟化网格：列宽目标 160 DIP、间距 14、边距 18；只创建可见行 ±2 行的单元。
class ImageGrid {
public:
    ImageGrid();
    winrt::Microsoft::UI::Xaml::FrameworkElement root() const { return root_; }
    void setRequester(ThumbnailRequester requester) { requester_ = std::move(requester); }
    void setOnOpen(std::function<void(int)> callback) { onOpen_ = std::move(callback); }
    void setPalette(const Palette& palette);
    void setEntries(const std::vector<FileEntry>& entries);
    void setCurrent(int index, bool ensureVisible = false);
    int current() const { return current_; }
    int count() const { return static_cast<int>(entries_.size()); }
    int columns() const { return columns_; }
    int rowOf(int index) const;
    void ensureVisible(int index);
    void setActive(bool active);
    void focusCurrent();
    double verticalOffset() const;
    void setVerticalOffset(double offset);
    void relayout();

private:
    struct Cell {
        winrt::Microsoft::UI::Xaml::Controls::Button button{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Image image{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::TextBlock name{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Border imageHost{ nullptr };
        int boundIndex = -1;
        std::uint64_t generation = 0;
        std::shared_ptr<int> clickIndex;
    };
    Cell makeCell();
    void bindCell(Cell& cell, int index);
    void applyCellStyle(Cell& cell);
    void layoutVisible();
    void updateGeometry();

    winrt::Microsoft::UI::Xaml::Controls::Grid root_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::ScrollViewer scroller_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Canvas canvas_{ nullptr };
    std::vector<Cell> cells_;
    std::vector<FileEntry> entries_;
    ThumbnailRequester requester_;
    std::function<void(int)> onOpen_;
    Palette palette_;
    int current_ = -1;
    int columns_ = 4;
    double viewportW_ = 0.0;
    double viewportH_ = 0.0;
    double cellW_ = 160.0;
    double imageH_ = 106.0;
    double cellH_ = 134.0;
    double rowStride_ = 148.0;
    bool pendingEnsureVisible_ = false;
    bool active_ = false;
    std::uint64_t nextGeneration_ = 1;
};

} // namespace shijing::ui
