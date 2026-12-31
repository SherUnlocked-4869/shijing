#pragma once

#include "Ui/Theme.h"
#include "Widgets/Thumbnail.h"

#include <functional>
#include <vector>

namespace shijing::ui {

// 横向虚拟化缩略带：只创建可见范围 ±2 个单元，尺寸 74 DIP 高。
class ThumbnailStrip {
public:
    ThumbnailStrip();
    winrt::Microsoft::UI::Xaml::FrameworkElement root() const { return root_; }
    void setRequester(ThumbnailRequester requester) { requester_ = std::move(requester); }
    void setOnSelect(std::function<void(int)> callback) { onSelect_ = std::move(callback); }
    void setPalette(const Palette& palette);
    void setEntries(const std::vector<FileEntry>& entries);
    void setCurrent(int index);
    void relayout();
    void setActive(bool active);
    void scrollToCurrent();
    double verticalExtent() const { return 74.0; }

private:
    struct Cell {
        winrt::Microsoft::UI::Xaml::Controls::Button border{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Image image{ nullptr };
        int boundIndex = -1;
        std::uint64_t generation = 0;
        bool used = false;
        std::shared_ptr<int> clickIndex;
    };
    Cell makeCell();
    void bindCell(Cell& cell, int index);
    void layoutVisible();
    void refreshCurrentStyles();
    void updateExtent();

    winrt::Microsoft::UI::Xaml::Controls::Grid root_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::ScrollViewer scroller_{ nullptr };
    winrt::Microsoft::UI::Xaml::Controls::Canvas canvas_{ nullptr };
    std::vector<Cell> cells_;
    std::vector<FileEntry> entries_;
    std::vector<bool> cellUsed_;
    ThumbnailRequester requester_;
    std::function<void(int)> onSelect_;
    Palette palette_;
    int current_ = -1;
    double viewportW_ = 0.0;
    double viewportH_ = 0.0;
    bool pendingEnsureVisible_ = false;
    bool active_ = false;
    std::uint64_t nextGeneration_ = 1;
};

} // namespace shijing::ui
