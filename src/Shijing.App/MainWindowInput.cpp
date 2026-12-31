#include "pch.h"
#include "MainWindow.h"
#include "shijing/navigation.h"

#include <shellapi.h>
#include <algorithm>
#include <cmath>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Storage;
using namespace shijing::ui;
namespace ws = winrt::Windows::Storage;

namespace {
std::wstring sortLabelText(shijing::SortSpec spec) {
    if (spec.field == shijing::SortField::Modified) return spec.descending ? L"修改时间 ↓" : L"修改时间 ↑";
    if (spec.field == shijing::SortField::Size) return spec.descending ? L"大小 ↓" : L"大小 ↑";
    return spec.descending ? L"名称 ↓" : L"名称 ↑";
}
} // namespace

// ============================================================ 指针与缩放

bool MainWindow::CanvasToPhysical(const winrt::Windows::Foundation::Point& dip, double& px, double& py) const {
    if (!canvasMetricsValid_ || canvasScaleX_ <= 0.0f || canvasScaleY_ <= 0.0f) return false;
    px = static_cast<double>(dip.X) * canvasScaleX_;
    py = static_cast<double>(dip.Y) * canvasScaleY_;
    return true;
}

void MainWindow::CenterPhysical(double& px, double& py) const {
    px = canvasPhysicalW_ > 0.0 ? canvasPhysicalW_ * 0.5 : 900.0;
    py = canvasPhysicalH_ > 0.0 ? canvasPhysicalH_ * 0.5 : 600.0;
}

void MainWindow::OnCanvasWheel(const IInspectable&, PointerRoutedEventArgs const& e) {
    if (!CanInteractWithFrame() || !renderer_.hasFrame()) return;
    auto pt = e.GetCurrentPoint(canvasInput_);
    auto props = pt.Properties();
    if (props.IsHorizontalMouseWheel()) return;
    const int delta = props.MouseWheelDelta();
    if (delta == 0) return;
    double px = 0, py = 0;
    if (!CanvasToPhysical(pt.Position(), px, py)) return;
    const double clamped = std::clamp(static_cast<double>(delta), -960.0, 960.0);
    double factor = std::pow(1.15, clamped / 120.0);
    ZoomBy(factor, px, py);
    if (QuickLook()) ShowQuickBar(false);
    e.Handled(true);
}

void MainWindow::ZoomBy(double factor, double px, double py) {
    if (!CanInteractWithFrame() || !viewport_.hasImage() || factor <= 0.0) return;
    if (detailFailed_) { detailFailed_ = false; }
    viewport_.zoomBy(factor, px, py);
    if (std::abs(viewport_.scale() - 1.0) < 0.004) viewport_.snapAt100();
    RenderCanvasNow();
    UpdateZoomUi();
    UpdateLoadingChip();
    EnsureDetailIfNeeded();
    UpdateInfoPanel();
}

void MainWindow::ZoomTo(double scale, double px, double py) {
    if (!CanInteractWithFrame() || !viewport_.hasImage()) return;
    if (detailFailed_) detailFailed_ = false;
    viewport_.zoomTo(scale, px, py);
    if (std::abs(viewport_.scale() - 1.0) < 0.004) viewport_.snapAt100();
    RenderCanvasNow();
    UpdateZoomUi();
    UpdateLoadingChip();
    EnsureDetailIfNeeded();
    UpdateInfoPanel();
}

void MainWindow::ResetFit() {
    if (closed_ || gridMode_ || !hasCurrentFrame_ || loadingTarget_ || rendererFailed_ || !viewport_.hasImage()) return;
    viewport_.fit();
    RenderCanvasNow();
    UpdateZoomUi();
    UpdateLoadingChip();
    UpdateInfoPanel();
}

void MainWindow::ToggleActualAt(double px, double py) {
    if (!CanInteractWithFrame() || !viewport_.hasImage()) return;
    if (!viewport_.fitMode() && viewport_.at100()) {
        ResetFit();
    } else {
        ZoomTo(1.0, px, py);
    }
}

void MainWindow::OnCanvasPointerPressed(const IInspectable&, PointerRoutedEventArgs const& e) {
    if (!CanInteractWithFrame()) return;
    const auto pt = e.GetCurrentPoint(canvasInput_);
    const auto pos = pt.Position();
    const auto type = e.Pointer().PointerDeviceType();
    if (type == winrt::Microsoft::UI::Input::PointerDeviceType::Touch) {
        touchTracking_ = true;
        touchPointerId_ = e.Pointer().PointerId();
        touchStart_ = pos;
        touchLast_ = pos;
        if (viewport_.canPan()) {
            dragging_ = true;
            dragPointerId_ = touchPointerId_;
            double px = 0, py = 0;
            if (CanvasToPhysical(pos, px, py)) { lastPointerX_ = px; lastPointerY_ = py; }
            canvasInput_.CapturePointer(e.Pointer());
        }
        return;
    }
    if (!pt.Properties().IsLeftButtonPressed()) return;
    if (!viewport_.canPan()) return;
    if (!viewport_.hasImage()) return;
    dragging_ = true;
    dragPointerId_ = e.Pointer().PointerId();
    double px = 0, py = 0;
    if (CanvasToPhysical(pos, px, py)) { lastPointerX_ = px; lastPointerY_ = py; }
    canvasInput_.CapturePointer(e.Pointer());
    e.Handled(true);
}

void MainWindow::OnCanvasPointerMoved(const IInspectable&, PointerRoutedEventArgs const& e) {
    if (QuickLook()) ShowQuickBar(false);
    if (dragging_ && e.Pointer().PointerId() == dragPointerId_) {
        if (!CanInteractWithFrame()) { dragging_ = false; return; }
        const auto pt = e.GetCurrentPoint(canvasInput_);
        double px = 0, py = 0;
        if (CanvasToPhysical(pt.Position(), px, py)) {
            const double dx = px - lastPointerX_;
            const double dy = py - lastPointerY_;
            lastPointerX_ = px; lastPointerY_ = py;
            viewport_.panBy(dx, dy);
            RenderCanvasNow();
        }
        e.Handled(true);
        return;
    }
    if (touchTracking_ && e.Pointer().PointerId() == touchPointerId_) {
        touchLast_ = e.GetCurrentPoint(canvasInput_).Position();
    }
}

void MainWindow::OnCanvasPointerReleased(const IInspectable&, PointerRoutedEventArgs const& e) {
    const auto pid = e.Pointer().PointerId();
    if (dragging_ && pid == dragPointerId_) {
        dragging_ = false;
        try { canvasInput_.ReleasePointerCapture(e.Pointer()); } catch (...) {}
        e.Handled(true);
    }
    if (touchTracking_ && pid == touchPointerId_) {
        touchTracking_ = false;
        const auto pos = e.GetCurrentPoint(canvasInput_).Position();
        const double dx = pos.X - touchStart_.X;
        const double dy = pos.Y - touchStart_.Y;
        if (!viewport_.canPan() && std::abs(dx) > 40.0 && std::abs(dx) > std::abs(dy) * 1.5) {
            StepNavigation(dx < 0 ? shijing::NavKey::Next : shijing::NavKey::Previous, false);
        }
    }
}

void MainWindow::OnCanvasPointerCanceled(const IInspectable&, PointerRoutedEventArgs const&) {
    dragging_ = false;
    touchTracking_ = false;
}

void MainWindow::OnCanvasDoubleTapped(const IInspectable&, DoubleTappedRoutedEventArgs const& e) {
    if (!CanInteractWithFrame()) return;
    double px = 0, py = 0;
    if (!CanvasToPhysical(e.GetPosition(canvasInput_), px, py)) return;
    ToggleActualAt(px, py);
    if (QuickLook()) ShowQuickBar(false);
    e.Handled(true);
}

void MainWindow::OnCanvasPointerExited(const IInspectable&, PointerRoutedEventArgs const&) {
    if (QuickLook() && !dragging_) ScheduleQuickBarHide();
}

// ============================================================ 网格与模式

void MainWindow::ToggleGrid() {
    if (QuickLook()) return;
    SetGridMode(!gridMode_);
}

void MainWindow::SetGridMode(bool grid) {
    if (gridMode_ == grid) return;
    if (grid && !entriesComplete_) { ShowToast(L"正在读取文件夹，请稍候…"); return; }
    if (grid && currentDir_.empty()) { ShowToast(L"先打开一个文件夹，再使用网格浏览"); return; }
    gridMode_ = grid;
    if (gridMode_) {
        dragging_ = false;
        touchTracking_ = false;
        gridFocus_ = selectedIndex_ >= 0 ? selectedIndex_ : (entries_.empty() ? -1 : 0);
        if (quickBar_) quickBar_.Visibility(Visibility::Collapsed);
        quickBarShown_ = false;
        RefreshListWidgets();
    }
    UpdateAllUi();
    if (gridMode_) {
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() {
            if (auto self = weak.get()) {
                self->grid_.relayout();
                self->grid_.setCurrent(self->gridFocus_, false);
                self->grid_.focusCurrent();
            }
        });
    } else {
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() {
            if (auto self = weak.get()) {
                self->OnCanvasMetricsChanged();
                self->RenderCanvasNow();
                self->FocusMain();
                if (self->QuickLook()) { self->ShowQuickBar(false); self->ScheduleQuickBarHide(); }
            }
        });
    }
    NextOperationMs();
    SaveProgressNow();
}

void MainWindow::OnGridOpen(int index) {
    if (index < 0 || index >= static_cast<int>(entries_.size())) return;
    const bool same = (index == selectedIndex_);
    gridFocus_ = index;
    gridMode_ = false;
    UpdateAllUi();
    if (same) {
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() {
            if (auto self = weak.get()) { self->OnCanvasMetricsChanged(); self->RenderCanvasNow(); self->FocusMain(); }
        });
        NextOperationMs();
        SaveProgressNow();
    } else {
        SelectIndex(index, true);
    }
}

void MainWindow::RebuildGridEntries() {
    RefreshListWidgets();
}

void MainWindow::UpdateGridHeader() {
    if (!gridCountLabel_) return;
    const int n = static_cast<int>(entries_.size());
    std::wstring text = L"共 " + std::to_wstring(n) + L" 张图片";
    gridCountLabel_.Text(hstring(text));
    if (sortBtn_) setTextButtonLabel(sortBtn_, sortLabelText(sort_));
}

void MainWindow::MoveGridFocus(shijing::NavKey key, bool vertical) {
    const int n = static_cast<int>(entries_.size());
    if (n <= 0) return;
    int cur = gridFocus_;
    if (cur < 0 || cur >= n) cur = selectedIndex_ >= 0 ? selectedIndex_ : 0;
    const int cols = std::max(1, grid_.columns());
    int next = cur;
    switch (key) {
        case shijing::NavKey::Previous: next = vertical ? cur - cols : cur - 1; break;
        case shijing::NavKey::Next: next = vertical ? cur + cols : cur + 1; break;
        case shijing::NavKey::First: next = 0; break;
        case shijing::NavKey::Last: next = n - 1; break;
    }
    next = std::clamp(next, 0, n - 1);
    gridFocus_ = next;
    grid_.setCurrent(next, true);
    grid_.focusCurrent();
}

void MainWindow::SetSort(shijing::SortSpec spec) {
    if (entries_.empty()) { sort_ = spec; UpdateGridHeader(); return; }
    const auto oldSelOpt = (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(entries_.size()))
        ? std::optional<shijing::FileEntry>(entries_[static_cast<std::size_t>(selectedIndex_)]) : std::nullopt;
    const auto oldPresOpt = (presentedIndex_ >= 0 && presentedIndex_ < static_cast<int>(entries_.size()))
        ? std::optional<shijing::FileEntry>(entries_[static_cast<std::size_t>(presentedIndex_)]) : std::nullopt;
    const auto oldFocusOpt = (gridFocus_ >= 0 && gridFocus_ < static_cast<int>(entries_.size()))
        ? std::optional<shijing::FileEntry>(entries_[static_cast<std::size_t>(gridFocus_)]) : std::nullopt;
    const double oldOffset = gridMode_ ? grid_.verticalOffset() : 0.0;
    sort_ = spec;
    shijing::sortEntries(entries_, sort_);
    if (oldSelOpt) {
        const int idx = shijing::findByIdentity(entries_, oldSelOpt->revision.identityKey) >= 0
            ? shijing::findByIdentity(entries_, oldSelOpt->revision.identityKey)
            : shijing::findByRelativePath(entries_, oldSelOpt->revision.relativePath);
        if (idx >= 0) selectedIndex_ = idx;
    }
    if (oldPresOpt) {
        const int idx = shijing::findByIdentity(entries_, oldPresOpt->revision.identityKey) >= 0
            ? shijing::findByIdentity(entries_, oldPresOpt->revision.identityKey)
            : shijing::findByRelativePath(entries_, oldPresOpt->revision.relativePath);
        if (idx >= 0) presentedIndex_ = idx;
    }
    if (oldFocusOpt) {
        const int idx = shijing::findByIdentity(entries_, oldFocusOpt->revision.identityKey) >= 0
            ? shijing::findByIdentity(entries_, oldFocusOpt->revision.identityKey)
            : shijing::findByRelativePath(entries_, oldFocusOpt->revision.relativePath);
        if (idx >= 0) gridFocus_ = idx;
    }
    gridFocus_ = selectedIndex_ >= 0 ? selectedIndex_ : gridFocus_;
    RefreshListWidgets();
    if (gridMode_) {
        grid_.setVerticalOffset(oldOffset);
        grid_.relayout();
        grid_.ensureVisible(gridFocus_);
    }
    UpdateAllUi();
    NextOperationMs();
    SaveProgressNow();
}

// ============================================================ 键盘

bool MainWindow::IsTextEditingFocus() const {
    try {
        if (!root_ || !root_.XamlRoot()) return false;
        const auto focused = FocusManager::GetFocusedElement(root_.XamlRoot());
        if (!focused) return false;
        return focused.try_as<TextBox>() != nullptr || focused.try_as<PasswordBox>() != nullptr ||
               focused.try_as<RichEditBox>() != nullptr || focused.try_as<AutoSuggestBox>() != nullptr;
    } catch (...) { return false; }
}

bool MainWindow::IsDialogOpen() const {
    return dialogOpen_;
}

void MainWindow::FocusMain() {
    try {
        if (gridMode_) { grid_.focusCurrent(); return; }
        if (!QuickLook() && sidebarToggleBtn_ && sidebarToggleBtn_.Visibility() == Visibility::Visible) {
            sidebarToggleBtn_.Focus(FocusState::Programmatic);
        } else if (favoriteBtn_) {
            favoriteBtn_.Focus(FocusState::Programmatic);
        } else if (moreBtn_) {
            moreBtn_.Focus(FocusState::Programmatic);
        }
    } catch (...) {}
}

void MainWindow::OnPreviewKeyDown(const IInspectable&, KeyRoutedEventArgs const& e) {
    if (closed_) return;
    const auto key = e.Key();
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (IsDialogOpen()) {
        if (key == winrt::Windows::System::VirtualKey::Escape) { CloseDialog(); e.Handled(true); }
        return;
    }
    if (IsTextEditingFocus()) return;
    if (HandleKey(key, ctrl, shift, alt)) e.Handled(true);
}

bool MainWindow::HandleKey(winrt::Windows::System::VirtualKey key, bool ctrl, bool shift, bool alt) {
    if (closed_) return false;
    auto consume = [&]() { if (QuickLook() && key != winrt::Windows::System::VirtualKey::Escape) ShowQuickBar(false); return true; };

    if (ctrl && !alt && key == winrt::Windows::System::VirtualKey::O) {
        if (shift) OpenFolderPicker(); else OpenImagePicker();
        return consume();
    }
    if (ctrl && !alt && key == winrt::Windows::System::VirtualKey::D) {
        ToggleFavoriteCurrent();
        return consume();
    }
    if (key == winrt::Windows::System::VirtualKey::F5) { OnRefreshCommand(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::F11) { ToggleFullscreen(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::Escape) { HandleEscape(); return true; }
    if (ctrl || alt) return false;

    if (key == winrt::Windows::System::VirtualKey::G) { ToggleGrid(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::I) { ToggleInfo(); return consume(); }

    if (gridMode_) {
        switch (key) {
            case winrt::Windows::System::VirtualKey::Left: MoveGridFocus(shijing::NavKey::Previous, false); return consume();
            case winrt::Windows::System::VirtualKey::Right: MoveGridFocus(shijing::NavKey::Next, false); return consume();
            case winrt::Windows::System::VirtualKey::Up: MoveGridFocus(shijing::NavKey::Previous, true); return consume();
            case winrt::Windows::System::VirtualKey::Down: MoveGridFocus(shijing::NavKey::Next, true); return consume();
            case winrt::Windows::System::VirtualKey::Home: MoveGridFocus(shijing::NavKey::First, false); return consume();
            case winrt::Windows::System::VirtualKey::End: MoveGridFocus(shijing::NavKey::Last, false); return consume();
            case winrt::Windows::System::VirtualKey::Enter:
                if (gridFocus_ >= 0) OnGridOpen(gridFocus_);
                return consume();
            default: break;
        }
        return false;
    }

    const int vk = static_cast<int>(key);
    if (vk == 0xBB) { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.3, px, py); return consume(); }
    if (vk == 0xBD) { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.0 / 1.3, px, py); return consume(); }
    switch (key) {
        case winrt::Windows::System::VirtualKey::Left: StepNavigation(shijing::NavKey::Previous, true); return consume();
        case winrt::Windows::System::VirtualKey::Right: StepNavigation(shijing::NavKey::Next, true); return consume();
        case winrt::Windows::System::VirtualKey::Home: StepNavigation(shijing::NavKey::First, true); return consume();
        case winrt::Windows::System::VirtualKey::End: StepNavigation(shijing::NavKey::Last, true); return consume();
        case winrt::Windows::System::VirtualKey::Number0: ResetFit(); return consume();
        case winrt::Windows::System::VirtualKey::Number1: { double px = 0, py = 0; CenterPhysical(px, py); ToggleActualAt(px, py); return consume(); }
        case winrt::Windows::System::VirtualKey::Add: { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.3, px, py); return consume(); }
        case winrt::Windows::System::VirtualKey::Subtract: { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.0 / 1.3, px, py); return consume(); }
        default: return false;
    }
}


void MainWindow::HandleEscape() {
    if (infoVisible_) { ToggleInfo(); return; }
    if (fullscreen_) { ExitFullscreen(); return; }
    if (gridMode_) { SetGridMode(false); return; }
    if (QuickLook()) { Close(); return; }
    if (hasCurrentFrame_ && !viewport_.fitMode() && rendererAttached_ && !rendererFailed_) { ResetFit(); return; }
}

// ============================================================ 选择器与拖放

void MainWindow::OpenImagePicker() {
    try {
        winrt::Windows::Storage::Pickers::FileOpenPicker picker;
        picker.ViewMode(winrt::Windows::Storage::Pickers::PickerViewMode::Thumbnail);
        picker.SuggestedStartLocation(winrt::Windows::Storage::Pickers::PickerLocationId::PicturesLibrary);
        for (const wchar_t* ext : { L".jpg", L".jpeg", L".png", L".bmp", L".gif", L".tif", L".tiff", L".webp" }) {
            picker.FileTypeFilter().Append(ext);
        }
        HWND hwnd = nullptr;
        if (auto native = try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
        if (hwnd) {
            if (auto init = picker.try_as<::IInitializeWithWindow>()) init->Initialize(hwnd);
        }
        auto weak = get_weak();
        auto queue = dispatcher_;
        picker.PickMultipleFilesAsync().Completed([weak, queue](IAsyncOperation<winrt::Windows::Foundation::Collections::IVectorView<StorageFile>> const& op, AsyncStatus status) {
            if (status != AsyncStatus::Completed) return;
            std::vector<std::wstring> paths;
            try {
                for (const auto& file : op.GetResults()) paths.push_back(file.Path().c_str());
            } catch (...) {}
            queue.TryEnqueue([weak, paths = std::move(paths)]() {
                if (auto self = weak.get()) self->OnFilesPicked(paths);
            });
        });
    } catch (...) {
        ShowToast(L"无法打开文件选择器");
    }
}

void MainWindow::OpenFolderPicker() {
    try {
        winrt::Windows::Storage::Pickers::FolderPicker picker;
        picker.SuggestedStartLocation(winrt::Windows::Storage::Pickers::PickerLocationId::PicturesLibrary);
        picker.FileTypeFilter().Append(L"*");
        HWND hwnd = nullptr;
        if (auto native = try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
        if (hwnd) {
            if (auto init = picker.try_as<::IInitializeWithWindow>()) init->Initialize(hwnd);
        }
        auto weak = get_weak();
        auto queue = dispatcher_;
        picker.PickSingleFolderAsync().Completed([weak, queue](IAsyncOperation<StorageFolder> const& op, AsyncStatus status) {
            if (status != AsyncStatus::Completed) return;
            std::wstring dir;
            try { if (auto folder = op.GetResults()) dir = folder.Path().c_str(); } catch (...) {}
            queue.TryEnqueue([weak, dir = std::move(dir)]() {
                if (auto self = weak.get()) self->OnFolderPicked(dir);
            });
        });
    } catch (...) {
        ShowToast(L"无法打开文件夹选择器");
    }
}

void MainWindow::OnFilesPicked(const std::vector<std::wstring>& files) {
    if (files.empty()) return;
    if (files.size() == 1) {
        if (gridMode_) { gridMode_ = false; }
        StartFolderSession(directoryOf(files.front()), files.front());
    } else {
        OpenTempFiles(files);
    }
}

void MainWindow::OnFolderPicked(const std::wstring& dir) {
    if (dir.empty()) return;
    OpenFolder(dir, true);
}

void MainWindow::OnDragOver(const IInspectable&, DragEventArgs const& e) {
    try {
        if (e.DataView().Contains(winrt::Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())) {
            e.AcceptedOperation(winrt::Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
            e.Handled(true);
        }
    } catch (...) {}
}

void MainWindow::OnDrop(const IInspectable&, DragEventArgs const& e) {
    try {
        if (!e.DataView().Contains(winrt::Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())) return;
        auto deferral = e.GetDeferral();
        auto weak = get_weak();
        auto queue = dispatcher_;
        e.DataView().GetStorageItemsAsync().Completed([deferral, weak, queue](IAsyncOperation<winrt::Windows::Foundation::Collections::IVectorView<ws::IStorageItem>> const& op, AsyncStatus status) mutable {
            std::vector<ws::IStorageItem> items;
            try {
                if (status == AsyncStatus::Completed) {
                    for (const auto& item : op.GetResults()) items.push_back(item);
                }
            } catch (...) {}
            queue.TryEnqueue([weak, items = std::move(items)]() mutable {
                if (auto self = weak.get()) self->HandleDroppedItems(items);
            });
            try { deferral.Complete(); } catch (...) {}
        });
    } catch (...) {}
}

void MainWindow::HandleDroppedItems(const std::vector<ws::IStorageItem>& items) {
    std::vector<std::wstring> files;
    std::vector<std::wstring> folders;
    for (const auto& item : items) {
        if (!item) continue;
        const std::wstring path = normalizeDisplayPath(item.Path().c_str());
        if (item.IsOfType(ws::StorageItemTypes::Folder) || isDirectoryPath(path)) folders.push_back(path);
        else if (!path.empty()) files.push_back(path);
    }
    if (!files.empty() && !folders.empty()) { ShowToast(L"请分批拖入图片或文件夹"); return; }
    if (folders.size() > 1) { ShowToast(L"一次只能打开一个文件夹"); return; }
    if (!folders.empty()) { OpenFolder(folders.front(), true); return; }
    if (files.empty()) return;
    OnFilesPicked(files);
}

// ============================================================ 命令与全屏

void MainWindow::OnRefreshCommand() {
    if (tempList_) { ShowToast(L"临时列表不支持刷新文件夹"); return; }
    if (currentDir_.empty()) return;
    if (!watcher_.running()) StartWatcher(currentDir_);
    RefreshSnapshot(true);
    ShowToast(L"正在刷新文件夹…");
}

void MainWindow::OpenInExplorer() {
    std::wstring target = currentDir_;
    if (const auto* e = DisplayedEntry()) target = e->path;
    else if (const auto* s = SelectedEntry()) target = s->path;
    if (target.empty()) return;
    std::wstring args;
    if (isDirectoryPath(target)) args = L"\"" + target + L"\"";
    else args = L"/select,\"" + target + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void MainWindow::EnterFullscreen() {
    if (fullscreen_) return;
    try {
        auto appWindow = AppWindow();
        const auto pos = appWindow.Position();
        const auto size = appWindow.Size();
        savedWindowRect_ = Rect{ static_cast<float>(pos.X), static_cast<float>(pos.Y), static_cast<float>(size.Width), static_cast<float>(size.Height) };
        savedMaximized_ = false;
        if (auto presenter = appWindow.Presenter().try_as<winrt::Microsoft::UI::Windowing::OverlappedPresenter>()) {
            savedMaximized_ = presenter.State() == winrt::Microsoft::UI::Windowing::OverlappedPresenterState::Maximized;
        }
        appWindow.SetPresenter(winrt::Microsoft::UI::Windowing::AppWindowPresenterKind::FullScreen);
        fullscreen_ = true;
        UpdateZoomUi();
    } catch (...) { ShowToast(L"无法进入全屏"); }
}

void MainWindow::ExitFullscreen() {
    if (!fullscreen_) return;
    try {
        auto appWindow = AppWindow();
        appWindow.SetPresenter(winrt::Microsoft::UI::Windowing::AppWindowPresenterKind::Default);
        appWindow.MoveAndResize(winrt::Windows::Graphics::RectInt32{
            static_cast<int>(savedWindowRect_.X), static_cast<int>(savedWindowRect_.Y),
            static_cast<int>(savedWindowRect_.Width), static_cast<int>(savedWindowRect_.Height) });
        if (savedMaximized_) {
            if (auto presenter = appWindow.Presenter().try_as<winrt::Microsoft::UI::Windowing::OverlappedPresenter>()) presenter.Maximize();
        }
    } catch (...) {}
    fullscreen_ = false;
    UpdateZoomUi();
    ApplyThemeToUi();
}

void MainWindow::ToggleFullscreen() {
    if (fullscreen_) ExitFullscreen(); else EnterFullscreen();
    if (QuickLook()) ShowQuickBar(false);
}

void MainWindow::ToggleInfo() {
    infoVisible_ = !infoVisible_;
    if (infoPanel_) infoPanel_.Visibility(infoVisible_ ? Visibility::Visible : Visibility::Collapsed);
    if (infoVisible_) UpdateInfoPanel();
    if (QuickLook()) ShowQuickBar(false);
}

void MainWindow::ShowMoreMenu(const FrameworkElement& anchor) {
    if (!anchor) return;
    MenuFlyout flyout;
    auto openImage = makeMenuItem(L"打开图片…", L"\uE8E5");
    openImage.Click([this](auto&&, auto&&) { OpenImagePicker(); });
    flyout.Items().Append(openImage);
    auto openFolder = makeMenuItem(L"打开文件夹…", L"\uE838");
    openFolder.Click([this](auto&&, auto&&) { OpenFolderPicker(); });
    flyout.Items().Append(openFolder);
    flyout.Items().Append(MenuFlyoutSeparator{});
    auto fav = makeMenuItem(L"收藏 / 取消收藏当前文件夹", L"\uE734");
    fav.Click([this](auto&&, auto&&) { ToggleFavoriteCurrent(); });
    flyout.Items().Append(fav);
    auto explorer = makeMenuItem(L"在资源管理器中打开", L"\uE838");
    explorer.Click([this](auto&&, auto&&) { OpenInExplorer(); });
    flyout.Items().Append(explorer);
    auto refresh = makeMenuItem(L"刷新文件夹", L"\uE72C");
    refresh.Click([this](auto&&, auto&&) { OnRefreshCommand(); });
    flyout.Items().Append(refresh);
    flyout.Items().Append(MenuFlyoutSeparator{});
    auto info = makeMenuItem(infoVisible_ ? L"隐藏图片信息" : L"显示图片信息", L"\uE946");
    info.Click([this](auto&&, auto&&) { ToggleInfo(); });
    flyout.Items().Append(info);
    auto full = makeMenuItem(fullscreen_ ? L"退出全屏" : L"进入全屏", L"\uE740");
    full.Click([this](auto&&, auto&&) { ToggleFullscreen(); });
    flyout.Items().Append(full);
    auto settings = makeMenuItem(L"设置", L"\uE713");
    settings.Click([this](auto&&, auto&&) { OpenSettings(); });
    flyout.Items().Append(settings);
    flyout.Items().Append(MenuFlyoutSeparator{});
    auto about = makeMenuItem(L"关于拾景", L"\uE946");
    about.Click([this](auto&&, auto&&) { ShowToast(L"拾景 0.1.0 · 本地原生图片查看器 · 原图只读"); });
    flyout.Items().Append(about);
    if (QuickLook()) {
        auto close = makeMenuItem(L"关闭", L"\uE711");
        close.Click([this](auto&&, auto&&) { Close(); });
        flyout.Items().Append(close);
    }
    flyout.ShowAt(anchor);
    if (QuickLook() && quickBarTimer_) quickBarTimer_.Stop();
}

