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
using namespace winrt::Microsoft::UI::Xaml::Automation;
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
// 按可视树顺序收集可交互控件（可见、启用、IsTabStop）；折叠分支整体跳过，不进入控件的模板内部。
void CollectFocusablesRec(const DependencyObject& node, std::vector<Control>& out) {
    if (!node) return;
    if (auto ui = node.try_as<UIElement>()) {
        try { if (ui.Visibility() != Visibility::Visible) return; } catch (...) { return; }
    }
    if (auto control = node.try_as<Control>()) {
        try {
            if (control.IsTabStop() && control.IsEnabled()) out.push_back(control);
            if (control.IsTabStop()) return; // Button/TextBox/ToggleSwitch 等内容不作为独立 Tab 停靠点
        } catch (...) { return; }
    }
    const int count = VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count; ++i) {
        CollectFocusablesRec(VisualTreeHelper::GetChild(node, i), out);
    }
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
    NoteUserActivity();
    lastInputWasKeyboard_ = false;
    StopZoomAnimation();
    CloseZoomMenu();
    auto pt = e.GetCurrentPoint(canvasInput_);
    auto props = pt.Properties();
    if (props.IsHorizontalMouseWheel()) return;
    const int delta = props.MouseWheelDelta();
    if (delta == 0) return;
    double px = 0, py = 0;
    if (!CanvasToPhysical(pt.Position(), px, py)) return;
    const double clamped = std::clamp(static_cast<double>(delta), -960.0, 960.0);
    const double step = wheelModeSetting_ == L"fine" ? 0.5 : 1.0;
    double factor = std::pow(1.15, (clamped / 120.0) * step);
    ZoomBy(factor, px, py);
    ShowZoomHud();
    if (QuickLook()) ShowQuickBar(false);
    e.Handled(true);
}

void MainWindow::ZoomBy(double factor, double px, double py) {
    if (!CanInteractWithFrame() || !viewport_.hasImage() || factor <= 0.0) return;
    NoteUserActivity();
    StopZoomAnimation();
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
    NoteUserActivity();
    StopZoomAnimation();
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
    NoteUserActivity();
    StopZoomAnimation();
    viewport_.fit();
    RenderCanvasNow();
    UpdateZoomUi();
    UpdateLoadingChip();
    UpdateInfoPanel();
}

void MainWindow::ToggleActualAt(double px, double py) {
    if (!CanInteractWithFrame() || !viewport_.hasImage()) return;
    NoteUserActivity();
    if (!viewport_.fitMode() && viewport_.at100()) {
        AnimateZoomTo(viewport_.fitFactor(), px, py, true);
    } else {
        AnimateZoomTo(1.0, px, py, false);
    }
}

void MainWindow::OnCanvasPointerPressed(const IInspectable&, PointerRoutedEventArgs const& e) {
    if (!CanInteractWithFrame()) return;
    NoteUserActivity();
    lastInputWasKeyboard_ = false;
    StopZoomAnimation();
    CloseZoomMenu();
    const auto pt = e.GetCurrentPoint(canvasInput_);
    const auto pos = pt.Position();
    const auto props = pt.Properties();
    if (props.IsXButton1Pressed()) { StepNavigation(shijing::NavKey::Previous, false); e.Handled(true); return; }
    if (props.IsXButton2Pressed()) { StepNavigation(shijing::NavKey::Next, false); e.Handled(true); return; }
    if (props.IsMiddleButtonPressed()) { ResetFit(); e.Handled(true); return; }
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
    if (!props.IsLeftButtonPressed()) return;
    if (!viewport_.hasImage()) return;
    pressActive_ = true;
    pressMoved_ = false;
    pressIsMouse_ = true;
    pressStartDip_ = pos;
    if (viewport_.canPan()) {
        dragging_ = true;
        dragPointerId_ = e.Pointer().PointerId();
        double px = 0, py = 0;
        if (CanvasToPhysical(pos, px, py)) { lastPointerX_ = px; lastPointerY_ = py; }
        canvasInput_.CapturePointer(e.Pointer());
        e.Handled(true);
    }
}

void MainWindow::OnCanvasPointerMoved(const IInspectable&, PointerRoutedEventArgs const& e) {
    {
        const auto posDip = e.GetCurrentPoint(canvasInput_).Position();
        HandleViewerPointerMove(posDip.X, posDip.Y);
    }
    if (dragging_ && e.Pointer().PointerId() == dragPointerId_) {
        if (!CanInteractWithFrame()) { dragging_ = false; return; }
        NoteUserActivity();
        const auto pt = e.GetCurrentPoint(canvasInput_);
        const double ddx = pt.Position().X - pressStartDip_.X;
        const double ddy = pt.Position().Y - pressStartDip_.Y;
        if (std::abs(ddx) + std::abs(ddy) > 3.0) pressMoved_ = true;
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
        NoteUserActivity();
        touchLast_ = e.GetCurrentPoint(canvasInput_).Position();
    }
}

void MainWindow::OnCanvasPointerReleased(const IInspectable&, PointerRoutedEventArgs const& e) {
    NoteUserActivity();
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
        } else if (std::abs(dx) + std::abs(dy) < 6.0) {
            if (chromeVisible_) { chromeVisible_ = false; UpdateChromeState(false, true); }
            else WakeChrome(true);
        }
    }
    if (pressActive_ && pressIsMouse_ && pid == dragPointerId_) {
        // 平移拖动已由上方清理；只有无位移的单击才切换辅助界面显隐。
    }
    if (pressActive_ && pressIsMouse_ && !pressMoved_) {
        pressActive_ = false;
        pressIsMouse_ = false;
        if (QuickLook()) {
            if (quickBarShown_) HideQuickBar(); else ShowQuickBar(false);
        } else if (chromeVisible_ && !ChromeInteractionHold()) {
            chromeVisible_ = false;
            UpdateChromeState(false, true);
        } else {
            WakeChrome(true);
        }
        e.Handled(true);
    } else {
        pressActive_ = false;
        pressIsMouse_ = false;
    }
    if (chromeVisible_ && !ChromeInteractionHold() && !gridMode_ && !QuickLook() && !transitionActive_) ScheduleChromeHide();
}

void MainWindow::OnCanvasPointerCanceled(const IInspectable&, PointerRoutedEventArgs const&) {
    dragging_ = false;
    touchTracking_ = false;
    pressActive_ = false;
    pressMoved_ = false;
    pressIsMouse_ = false;
}

void MainWindow::OnCanvasDoubleTapped(const IInspectable&, DoubleTappedRoutedEventArgs const& e) {
    if (!CanInteractWithFrame()) return;
    NoteUserActivity();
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
    NoteUserActivity();
    if (transitionActive_) {
        // 动画进行中立即中断；后续按新目标模式继续，不排队播放。
        CancelTransitionStoryboard();
        transitionActive_ = false;
        transitionOpening_ = false;
        gridFadingForOpen_ = false;
        transitionCanvas_.Visibility(Visibility::Collapsed);
        transitionPhoto_.Opacity(0);
        gridHost_.Opacity(1);
        sidebarHost_.Opacity(1);
        chromeVisible_ = true;
    }
    if (grid) {
        const bool canTransition = !QuickLook() && allowOpenTransition(motionProfile_) && !suppressTransition_ &&
            hasCurrentFrame_ && renderer_.hasFrame() && !presentedIsError_ && viewport_.fitMode() && !rendererFailed_;
        gridMode_ = true;
        pendingCloseTransition_ = canTransition;
        dragging_ = false;
        touchTracking_ = false;
        pressActive_ = false;
        gridFocus_ = selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(entries_.size()) ? selectedIndex_ : (entries_.empty() ? -1 : 0);
        if (quickBar_) quickBar_.Visibility(Visibility::Collapsed);
        quickBarShown_ = false;
        filmstripQuickForced_ = false;
        CloseZoomMenu();
        CancelFlipAnimations();
        ResetAnimationState();
        RefreshListWidgets();
        UpdateAllUi();
        if (canTransition) {
            if (gridHost_) gridHost_.Opacity(0);
            if (sidebarHost_ && sidebarHost_.Visibility() == Visibility::Visible) sidebarHost_.Opacity(0);
        }
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() {
            if (auto self = weak.get()) {
                if (self->pendingCloseTransition_) {
                    self->StartCloseToGrid();
                } else {
                    self->grid_.relayout();
                    self->grid_.setCurrent(self->gridFocus_, false);
                    self->grid_.focusCurrent();
                    if (self->gridHost_) self->gridHost_.Opacity(1);
                    if (self->sidebarHost_) self->sidebarHost_.Opacity(1);
                }
            }
        });
    } else {
        const int idx = (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(entries_.size())) ? selectedIndex_
            : (gridFocus_ >= 0 && gridFocus_ < static_cast<int>(entries_.size()) ? gridFocus_ : -1);
        if (idx >= 0) {
            // 回单图：优先从当前缩略图原位展开；不等待异步结果，不阻塞切换。
            StartOpenFromGrid(idx);
        } else {
            gridMode_ = false;
            UpdateAllUi();
        }
    }
    NextOperationMs();
    SaveProgressNow();
}

void MainWindow::OnGridOpen(int index) {
    if (index < 0 || index >= static_cast<int>(entries_.size())) return;
    NoteUserActivity();
    StartOpenFromGrid(index);
    NextOperationMs();
    SaveProgressNow();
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
    NoteUserActivity();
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
    UpdateInfoPanel();
    if (infoVisible_) SchedulePhotoMetadata();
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
    // 排序前记录顶部可见锚点的相对路径与行内偏移；排序后按新顺序定位同一项，锚点优先于当前项。
    std::wstring anchorRel;
    double anchorWithin = 0.0;
    if (gridMode_) {
        const int anchorIdx = grid_.topAnchorIndex();
        if (anchorIdx >= 0 && anchorIdx < static_cast<int>(entries_.size())) {
            anchorRel = entries_[static_cast<std::size_t>(anchorIdx)].revision.relativePath;
            anchorWithin = grid_.topAnchorOffsetDip();
        }
    }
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
        grid_.relayout();
        const int newAnchor = anchorRel.empty() ? -1 : shijing::findByRelativePath(entries_, anchorRel);
        if (newAnchor >= 0) grid_.restoreAnchor(newAnchor, anchorWithin);
        else {
            grid_.setVerticalOffset(oldOffset);
            grid_.ensureVisible(gridFocus_);
        }
        grid_.setCurrent(gridFocus_, false);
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

std::wstring MainWindow::FocusedAutomationName() const {
    try {
        if (!root_ || !root_.XamlRoot()) return L"";
        const auto focused = FocusManager::GetFocusedElement(root_.XamlRoot());
        if (!focused) return L"";
        if (auto fe = focused.try_as<FrameworkElement>()) {
            return std::wstring(AutomationProperties::GetName(fe).c_str());
        }
    } catch (...) {}
    return L"";
}

bool MainWindow::MoveFocusByTab(bool backward) {
    try {
        if (!root_ || !root_.XamlRoot()) return false;
        // 自行按可视树顺序在可交互控件间循环（与真实 Tab 一致），确保可预测且不会跳到不可见分支。
        std::vector<Control> list;
        CollectFocusablesRec(root_, list);
        if (list.empty()) return false;
        const auto focused = FocusManager::GetFocusedElement(root_.XamlRoot());
        int current = -1;
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (focused && focused == list[i]) { current = static_cast<int>(i); break; }
        }
        const int n = static_cast<int>(list.size());
        int next = 0;
        if (current < 0) next = backward ? n - 1 : 0;
        else next = (current + (backward ? -1 : 1) + n) % n;
        try { list[static_cast<std::size_t>(next)].Focus(FocusState::Programmatic); } catch (...) {}
        return true;
    } catch (...) { return false; }
}

void MainWindow::MoveFocusInDialog(bool backward) {
    try {
        if (!dialogOpen_ || !dialogCard_ || !root_ || !root_.XamlRoot()) return;
        std::vector<Control> list;
        CollectFocusablesRec(dialogCard_, list);
        if (list.empty()) return;
        const auto focused = FocusManager::GetFocusedElement(root_.XamlRoot());
        int current = -1;
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (focused && focused == list[i]) { current = static_cast<int>(i); break; }
        }
        int next = 0;
        if (current >= 0) next = (current + (backward ? -1 : 1) + static_cast<int>(list.size())) % static_cast<int>(list.size());
        else next = backward ? static_cast<int>(list.size()) - 1 : 0;
        try { list[static_cast<std::size_t>(next)].Focus(FocusState::Programmatic); } catch (...) {}
    } catch (...) {}
}

void MainWindow::FocusFirstInDialog() {
    auto weak = get_weak();
    dispatcher_.TryEnqueue([weak]() {
        if (auto self = weak.get()) {
            if (!self->dialogOpen_ || !self->dialogCard_) return;
            try {
                std::vector<Control> list;
                CollectFocusablesRec(self->dialogCard_, list);
                if (!list.empty()) { list.front().Focus(FocusState::Programmatic); return; }
                // 对话框刚打开时模板/可视子树可能尚未生成：短暂重试，避免焦点留在主界面。
                if (++self->dialogFocusTries_ > 30) return;
                if (self->dialogFocusTimer_) { self->dialogFocusTimer_.Stop(); self->dialogFocusTimer_.Start(); }
            } catch (...) {}
        }
    });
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
    lastInputWasKeyboard_ = true;
    const auto key = e.Key();
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (IsDialogOpen()) {
        if (key == winrt::Windows::System::VirtualKey::Escape) { CloseDialog(); e.Handled(true); }
        else if (key == winrt::Windows::System::VirtualKey::Tab) { MoveFocusInDialog(shift); e.Handled(true); }
        return;
    }
    if (key == winrt::Windows::System::VirtualKey::Tab) { if (HandleKey(key, ctrl, shift, alt)) e.Handled(true); return; }
    if (IsTextEditingFocus()) return;
    if (HandleKey(key, ctrl, shift, alt)) e.Handled(true);
}

bool MainWindow::HandleKey(winrt::Windows::System::VirtualKey key, bool ctrl, bool shift, bool alt) {
    if (closed_) return false;
    NoteUserActivity();
    lastInputWasKeyboard_ = true;
    auto consume = [&]() {
        if (key == winrt::Windows::System::VirtualKey::Escape) return true;
        if (QuickLook()) ShowQuickBar(false);
        else if (!gridMode_) WakeChrome(false);
        return true;
    };

    // Tab/Shift+Tab：对话框内只在对话框控件之间循环（不逃逸到主界面）；主界面走 XAML 焦点引擎。
    if (key == winrt::Windows::System::VirtualKey::Tab) {
        if (IsDialogOpen()) MoveFocusInDialog(shift);
        else MoveFocusByTab(shift);
        return true;
    }
    if (key == winrt::Windows::System::VirtualKey::Escape) {
        if (IsDialogOpen()) { CloseDialog(); return true; }
        if (moreMenuOpen_) {
            try { if (moreFlyout_) moreFlyout_.Hide(); } catch (...) {}
            moreMenuOpen_ = false;
            return true;
        }
    }

    if (ctrl && !alt && key == winrt::Windows::System::VirtualKey::O) {
        if (shift) OpenFolderPicker(); else OpenImagePicker();
        return consume();
    }
    if (ctrl && !alt && key == winrt::Windows::System::VirtualKey::D) {
        ToggleFavoriteCurrent();
        return consume();
    }
    if (ctrl && !alt && static_cast<int>(key) == 0xBC) { OpenSettings(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::F5) { OnRefreshCommand(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::F11) { ToggleFullscreen(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::Escape) { HandleEscape(); return true; }
    if (ctrl || alt) return false;

    if (key == winrt::Windows::System::VirtualKey::G) { ToggleGrid(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::I) { ToggleInfo(); return consume(); }
    if (key == winrt::Windows::System::VirtualKey::B) {
        if (!gridMode_) { ToggleFilmstrip(); return consume(); }
        return false;
    }
    if (key == winrt::Windows::System::VirtualKey::H) {
        if (gridMode_) return false;
        if (QuickLook()) { if (quickBarShown_) HideQuickBar(); else ShowQuickBar(false); return true; }
        if (chromeVisible_) { chromeVisible_ = false; UpdateChromeState(false, true); }
        else { WakeChrome(true); }
        return true;
    }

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

    if (key == winrt::Windows::System::VirtualKey::Space) {
        // 单图/快看：动画存在时 Space 播放/暂停；对话框/文本编辑聚焦时不触发。
        if (IsDialogOpen() || IsTextEditingFocus()) return false;
        if (!animated_ || !animationLoaded_) return false;
        ToggleAnimationPlayback();
        return consume();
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
    if (zoomMenuOpen_) { CloseZoomMenu(); return; }
    if (infoVisible_) { ToggleInfo(); return; }
    if (fullscreen_) { ExitFullscreen(); return; }
    if (transitionActive_) {
        if (transitionOpening_) {
            // 展开途中返回：中断覆盖层并直接恢复网格，不排队播放完整收拢动画。
            AbortTransition();
            suppressTransition_ = true;
            SetGridMode(true);
            suppressTransition_ = false;
        } else {
            // 收拢途中再次按 Esc：直接完成收拢。
            transitionStoryboardDone_ = true;
            CompleteTransition(false);
        }
        return;
    }
    if (gridMode_) { SetGridMode(false); return; }
    if (QuickLook()) { Close(); return; }
    if (hasCurrentFrame_ && !viewport_.fitMode() && rendererAttached_ && !rendererFailed_) { ResetFit(); return; }
    if (openedFromGallery_ && hasCurrentFrame_) { SetGridMode(true); return; }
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

// 独立的目录选择回调：打开文件夹、重新关联收藏等流程各自传入回调，不共用 OnFolderPicked。
void MainWindow::PickFolderThen(std::function<void(const std::wstring&)> onPicked) {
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
        picker.PickSingleFolderAsync().Completed([weak, queue, onPicked = std::move(onPicked)](IAsyncOperation<StorageFolder> const& op, AsyncStatus status) {
            if (status != AsyncStatus::Completed) return;
            std::wstring dir;
            try { if (auto folder = op.GetResults()) dir = folder.Path().c_str(); } catch (...) {}
            queue.TryEnqueue([weak, dir = std::move(dir), onPicked]() {
                if (auto self = weak.get()) onPicked(dir);
            });
        });
    } catch (...) {
        ShowToast(L"无法打开文件夹选择器");
    }
}

void MainWindow::OpenFolderPicker() {
    PickFolderThen([this](const std::wstring& dir) { OnFolderPicked(dir); });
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
            ShowDropOverlay(true, L"松开以打开", L"图片 · 多文件 · 文件夹");
        }
    } catch (...) {}
}

void MainWindow::OnDrop(const IInspectable&, DragEventArgs const& e) {
    try {
        ShowDropOverlay(false, L"", L"");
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
    ShowDropOverlay(false, L"", L"");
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
    NoteUserActivity();
    const bool show = !infoVisible_;
    infoVisible_ = show;
    if (infoPanel_) {
        if (show) {
            UpdateInfoPanel();
            if (infoTransform_) infoTransform_.TranslateX(28);
            AnimateShowPanel(infoPanel_, true, true, false, shijing::ui::fluid::durationMs(250, motionProfile_), infoStoryboard_, 28.0);
            SchedulePhotoMetadata();
        } else {
            AnimateShowPanel(infoPanel_, false, true, false, shijing::ui::fluid::durationMs(210, motionProfile_), infoStoryboard_, 28.0);
        }
    }
    if (QuickLook()) ShowQuickBar(false);
}

void MainWindow::ShowMoreMenu(const FrameworkElement& anchor, std::optional<Point> at) {
    if (!anchor) return;
    NoteUserActivity();
    MenuFlyout flyout;
    moreFlyout_ = flyout;
    moreMenuOpen_ = true;
    flyout.Closed([this](auto&&, auto&&) {
        moreMenuOpen_ = false;
        if (QuickLook()) ScheduleQuickBarHide();
        else if (!gridMode_) WakeChrome(false);
    });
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
    auto sidebarItem = makeMenuItem(sidebarOpen_ ? L"隐藏侧栏" : L"显示侧栏", L"\uE700");
    sidebarItem.Click([this](auto&&, auto&&) { ToggleSidebar(); });
    flyout.Items().Append(sidebarItem);
    auto gridItem = makeMenuItem(gridMode_ ? L"单图视图" : L"网格视图", gridMode_ ? L"\uE8B9" : L"\uE80A");
    gridItem.Click([this](auto&&, auto&&) { SetGridMode(!gridMode_); });
    flyout.Items().Append(gridItem);
    if (gridMode_) {
        const auto addStyle = [&](const wchar_t* label, int style, const wchar_t* key) {
            auto item = makeMenuItem(label);
            const bool active = (key == L"aspect" && gridStyleSetting_ == L"aspect") || (key == L"file" && gridStyleSetting_ == L"file") || (key == L"immersive" && gridStyleSetting_ == L"immersive");
            if (active) item.Icon(makeGlyphIcon(L"\uE73E", 14, L"fg:accent"));
            item.Click([this, style](auto&&, auto&&) { SetGridViewStyle(style, true); });
            flyout.Items().Append(item);
        };
        auto sortHeader = makeMenuItem(L"网格样式");
        sortHeader.IsEnabled(false);
        flyout.Items().Append(sortHeader);
        addStyle(L"沉浸网格", 0, L"immersive");
        addStyle(L"原始比例", 1, L"aspect");
        addStyle(L"文件模式", 2, L"file");
    }
    if (!gridMode_ && !QuickLook()) {
        auto filmItem = makeMenuItem(L"显示 / 隐藏胶片带 (B)", L"\uE8A1");
        filmItem.Click([this](auto&&, auto&&) { ToggleFilmstrip(); });
        flyout.Items().Append(filmItem);
    }
    if (QuickLook()) {
        auto galleryItem = makeMenuItem(L"在图库中打开", L"\uE80A");
        galleryItem.Click([this](auto&&, auto&&) { EnterGalleryFromQuickLook(); });
        flyout.Items().Append(galleryItem);
    }
    flyout.Items().Append(MenuFlyoutSeparator{});
    if (animated_ && animationLoaded_) {
        auto animItem = makeMenuItem(animationPlaying_ ? L"暂停动画" : L"播放动画", animationPlaying_ ? L"\uE769" : L"\uE768");
        animItem.Click([this](auto&&, auto&&) { ToggleAnimationPlayback(); });
        flyout.Items().Append(animItem);
        flyout.Items().Append(MenuFlyoutSeparator{});
    }
    auto info = makeMenuItem(infoVisible_ ? L"隐藏图片信息" : L"显示图片信息", L"\uE946");
    info.Click([this](auto&&, auto&&) { ToggleInfo(); });
    flyout.Items().Append(info);
    auto full = makeMenuItem(fullscreen_ ? L"退出全屏" : L"进入全屏", L"\uE740");
    full.Click([this](auto&&, auto&&) { ToggleFullscreen(); });
    flyout.Items().Append(full);
    auto fitItem = makeMenuItem(L"适应窗口", L"\uE9A6");
    fitItem.Click([this](auto&&, auto&&) { ResetFit(); });
    flyout.Items().Append(fitItem);
    auto actualItem = makeMenuItem(L"实际大小 (100%)", L"\uE8A3");
    actualItem.Click([this](auto&&, auto&&) { double px = 0, py = 0; CenterPhysical(px, py); ToggleActualAt(px, py); });
    flyout.Items().Append(actualItem);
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
    if (at.has_value()) flyout.ShowAt(anchor, *at);
    else flyout.ShowAt(anchor);
    if (QuickLook() && quickBarTimer_) quickBarTimer_.Stop();
}
