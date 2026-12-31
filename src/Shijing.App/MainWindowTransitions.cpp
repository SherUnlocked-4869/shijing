#include "pch.h"
#include "MainWindow.h"
#include "Ui/FluidDesign.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Animation;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Automation;
using namespace winrt::Windows::Foundation;
using namespace shijing::ui;
using namespace shijing::ui::fluid;

namespace {
double clamp01t(double v) { return std::clamp(v, 0.0, 1.0); }
StackPanel MakeStackT(bool horizontal, double spacing) {
    StackPanel sp;
    sp.Orientation(horizontal ? Orientation::Horizontal : Orientation::Vertical);
    sp.Spacing(spacing);
    return sp;
}

DoubleAnimation TweenTo(double to, int ms, int delayMs = 0) {
    DoubleAnimation a;
    a.To(to);
    a.Duration(Duration{ std::chrono::milliseconds(std::max(1, ms)) });
    (void)delayMs;
    CubicEase ease; ease.EasingMode(EasingMode::EaseOut);
    a.EasingFunction(ease);
    return a;
}

Rect FitRectForAspectT(double aspect, double cw, double ch) {
    aspect = std::clamp(aspect, 0.05, 20.0);
    const double fit = std::min(cw / aspect, ch);
    const double w = aspect * fit;
    const double h = fit;
    return Rect{ static_cast<float>((cw - w) * 0.5), static_cast<float>((ch - h) * 0.5), static_cast<float>(w), static_cast<float>(h) };
}

void AddDoubleAnim(Storyboard& sb, const DependencyObject& target, const wchar_t* property, double to, int ms, int delayMs = 0, bool dependent = false) {
    if (!target) return;
    auto a = TweenTo(to, ms, delayMs);
    if (dependent) a.EnableDependentAnimation(true);
    Storyboard::SetTarget(a, target);
    Storyboard::SetTargetProperty(a, property);
    sb.Children().Append(a);
}

} // namespace

void MainWindow::AnimateShowPanel(const UIElement& element, bool show, bool slideFromRight, bool slideVertically, int ms, Storyboard& storyboard, double hiddenOffset) {
    if (!element) return;
    if (storyboard) { try { storyboard.Stop(); } catch (...) {} }
    const bool animate = !motionProfile_.reduce && motionProfile_.preset != L"speed" && ms > 0;
    double targetX = 0.0, targetY = 0.0;
    auto ct = element == infoPanel_ ? infoTransform_ : element.RenderTransform().try_as<CompositeTransform>();
    const bool useTranslate = ct && (slideFromRight || slideVertically);
    if (useTranslate) {
        if (slideFromRight) targetX = show ? 0.0 : hiddenOffset;
        if (slideVertically) targetY = show ? 0.0 : hiddenOffset;
    }
    if (!animate) {
        element.Opacity(show ? 1.0 : 0.0);
        if (useTranslate) { if (slideFromRight) ct.TranslateX(targetX); if (slideVertically) ct.TranslateY(targetY); }
        element.Visibility(show ? Visibility::Visible : Visibility::Collapsed);
        element.IsHitTestVisible(show);
        return;
    }
    if (show) {
        element.Visibility(Visibility::Visible);
        element.IsHitTestVisible(true);
    }
    Storyboard sb;
    AddDoubleAnim(sb, element, L"Opacity", show ? 1.0 : 0.0, ms);
    if (useTranslate) {
        if (slideFromRight) AddDoubleAnim(sb, ct, L"TranslateX", targetX, ms);
        if (slideVertically) AddDoubleAnim(sb, ct, L"TranslateY", targetY, ms);
    }
    storyboard = sb;
    auto weak = get_weak();
    sb.Completed([weak, show, element](auto&&, auto&&) {
        auto self = weak.get();
        if (!self) return;
        if (!show) { element.Visibility(Visibility::Collapsed); element.IsHitTestVisible(false); }
        else { element.Opacity(1); }
    });
    try { sb.Begin(); } catch (...) { element.Opacity(show ? 1.0 : 0.0); if (!show) element.Visibility(Visibility::Collapsed); }
}

// ============================================================ 原位展开 / 收拢

void MainWindow::CancelTransitionStoryboard() {
    if (transitionStoryboard_) { try { transitionStoryboard_.Stop(); } catch (...) {} transitionStoryboard_ = nullptr; }
    if (gridFadeStoryboard_) { try { gridFadeStoryboard_.Stop(); } catch (...) {} gridFadeStoryboard_ = nullptr; }
    if (transitionGuardTimer_) transitionGuardTimer_.Stop();
}

void MainWindow::StartOpenFromGrid(int index) {
    if (index < 0 || index >= static_cast<int>(entries_.size())) return;
    NoteUserActivity();
    openedFromGallery_ = true;
    const auto& entry = entries_[static_cast<std::size_t>(index)];
    if (transitionActive_) {
        // 连续双击/动画中途再次打开：立即中断旧转场，直接进入新的原位展开，不排队。
        CancelTransitionStoryboard();
        transitionActive_ = false; transitionOpening_ = false; gridFadingForOpen_ = false;
        transitionCanvas_.Visibility(Visibility::Collapsed); transitionPhoto_.Opacity(0);
        gridHost_.Opacity(1); sidebarHost_.Opacity(1);
    }
    Rect startRect{}, targetRect{};
    SoftwareBitmapSource source{ nullptr };
    double aspect = 1.5;
    Rect cellRect{};
    bool haveCell = grid_.cellRectOf(index, cellRect) && gridHost_ && canvasHost_ && transitionCanvas_;
    if (haveCell) {
        try {
            const Point p = grid_.root().TransformToVisual(transitionCanvas_).TransformPoint(Point{ cellRect.X, cellRect.Y });
            startRect = Rect{ static_cast<float>(p.X), static_cast<float>(p.Y), cellRect.Width, cellRect.Height };
            source = grid_.thumbnailOf(index);
        } catch (...) { haveCell = false; }
    }
    if (haveCell) {
        aspect = grid_.aspectOf(index);
        if (!(aspect > 0.01)) aspect = 1.5;
        const double cw = canvasHost_.ActualWidth();
        const double ch = canvasHost_.ActualHeight();
        if (cw < 2.0 || ch < 2.0) haveCell = false;
        else targetRect = FitRectForAspectT(aspect, cw, ch);
    }
    const bool allow = haveCell && source && allowOpenTransition(motionProfile_) && !QuickLook() && startRect.Width > 2.0 && startRect.Height > 2.0;
    if (!allow) {
        // 自然降级：直接进入单图并做短淡入（不伪造空间连续性）。
        gridMode_ = false;
        gridFocus_ = index;
        selectedIndex_ = index;
        RefreshListWidgets();
        BeginSelection(entry, index);
        UpdateAllUi();
        if (swapPanel_) {
            swapPanel_.Opacity(0);
            try {
                Storyboard sb;
                AddDoubleAnim(sb, swapPanel_, L"Opacity", 1.0, 160);
                sb.Begin();
            } catch (...) { swapPanel_.Opacity(1); }
        }
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() { if (auto self = weak.get()) { self->OnCanvasMetricsChanged(); self->RenderCanvasNow(); self->FocusMain(); } });
        NextOperationMs();
        SaveProgressNow();
        return;
    }
    // 开始共享元素转场：网格与侧栏淡出，覆盖层从单元矩形展开到画布 fit 矩形。
    transitionActive_ = true;
    transitionOpening_ = true;
    transitionStoryboardDone_ = false;
    transitionFrameReady_ = false;
    transitionIndex_ = index;
    const uint64_t serial = ++transitionSerial_;
    transitionImage_.Source(source);
    transitionImage_.Stretch(Stretch::UniformToFill);
    transitionPhoto_.Background(makeBrush(argb(0xFF000000)));
    transitionPhoto_.Width(targetRect.Width);
    transitionPhoto_.Height(targetRect.Height);
    Canvas::SetLeft(transitionPhoto_, targetRect.X);
    Canvas::SetTop(transitionPhoto_, targetRect.Y);
    transitionTransform_.CenterX(targetRect.Width * 0.5);
    transitionTransform_.CenterY(targetRect.Height * 0.5);
    transitionTransform_.ScaleX(0.985); transitionTransform_.ScaleY(0.985);
    transitionTransform_.TranslateX(startRect.X - targetRect.X);
    transitionTransform_.TranslateY(startRect.Y - targetRect.Y);
    transitionTransform_.Rotation(0);
    transitionPhoto_.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    transitionPhoto_.Opacity(1);
    transitionCanvas_.Visibility(Visibility::Visible);

    // 模式切换 + 加载目标帧（先证票据、旧画面继续保留在覆盖层之下）。
    gridMode_ = false;
    gridFocus_ = index;
    selectedIndex_ = index;
    gridFadingForOpen_ = true;
    chromeVisible_ = false;
    // 网格与侧栏淡出。
    if (gridFadeStoryboard_) { try { gridFadeStoryboard_.Stop(); } catch (...) {} }
    Storyboard fadeSb;
    const int fadeMs = durationMs(190, motionProfile_);
    gridHost_.Opacity(1);
    AddDoubleAnim(fadeSb, gridHost_, L"Opacity", 0.0, fadeMs);
    if (sidebarHost_ && sidebarHost_.Visibility() == Visibility::Visible) {
        sidebarHost_.Opacity(1);
        AddDoubleAnim(fadeSb, sidebarHost_, L"Opacity", 0.0, fadeMs);
    }
    gridFadeStoryboard_ = fadeSb;
    try { fadeSb.Begin(); } catch (...) {}

    Storyboard sb;
    const int ms = durationMs(330, motionProfile_);
    AddDoubleAnim(sb, transitionPhoto_, L"Width", targetRect.Width, ms, 0, true);
    AddDoubleAnim(sb, transitionPhoto_, L"Height", targetRect.Height, ms, 0, true);
    AddDoubleAnim(sb, transitionTransform_, L"TranslateX", 0.0, ms);
    AddDoubleAnim(sb, transitionTransform_, L"TranslateY", 0.0, ms);
    AddDoubleAnim(sb, transitionTransform_, L"ScaleX", 1.0, ms);
    AddDoubleAnim(sb, transitionTransform_, L"ScaleY", 1.0, ms);
    transitionStoryboard_ = sb;
    auto weak = get_weak();
    sb.Completed([weak, serial](auto&&, auto&&) {
        auto self = weak.get();
        if (!self || self->transitionSerial_ != serial) return;
        self->transitionStoryboardDone_ = true;
        self->MaybeCompleteOpenTransition();
    });
    try { sb.Begin(); } catch (...) { transitionStoryboardDone_ = true; }
    if (transitionGuardTimer_) {
        transitionGuardTimer_.Stop();
        transitionGuardTimer_.Interval(std::chrono::milliseconds(1500));
        transitionGuardTimer_.Start();
    }
    RefreshListWidgets();
    BeginSelection(entry, index);
    UpdateAllUi();
    auto weak2 = get_weak();
    dispatcher_.TryEnqueue([weak2]() { if (auto self = weak2.get()) { self->OnCanvasMetricsChanged(); self->RenderCanvasNow(); } });
}

void MainWindow::MaybeCompleteOpenTransition() {
    if (!transitionActive_ || !transitionOpening_) return;
    if (!transitionStoryboardDone_) return;
    const bool frameReady = (hasCurrentFrame_ && presentedIndex_ == transitionIndex_) || transitionFrameReady_ || presentedIsError_;
    if (!frameReady) return;
    CompleteTransition(true);
}

void MainWindow::StartCloseToGrid() {
    if (QuickLook() || !gridMode_) { pendingCloseTransition_ = false; return; }
    pendingCloseTransition_ = false;
    const int index = selectedIndex_ >= 0 ? selectedIndex_ : gridFocus_;
    const bool allowProfile = allowOpenTransition(motionProfile_);
    auto fadeGridIn = [this]() {
        if (!gridHost_) return;
        if (!allowOpenTransition(motionProfile_)) { gridHost_.Opacity(1); if (sidebarHost_) sidebarHost_.Opacity(1); return; }
        if (gridFadeStoryboard_) { try { gridFadeStoryboard_.Stop(); } catch (...) {} }
        Storyboard sb;
        const int ms = durationMs(190, motionProfile_);
        AddDoubleAnim(sb, gridHost_, L"Opacity", 1.0, ms);
        if (sidebarHost_ && sidebarHost_.Visibility() == Visibility::Visible) AddDoubleAnim(sb, sidebarHost_, L"Opacity", 1.0, ms);
        gridFadeStoryboard_ = sb;
        auto weak = get_weak();
        sb.Completed([weak](auto&&, auto&&) { if (auto self = weak.get()) { if (self->gridHost_) self->gridHost_.Opacity(1); if (self->sidebarHost_) self->sidebarHost_.Opacity(1); } });
        try { sb.Begin(); } catch (...) { gridHost_.Opacity(1); if (sidebarHost_) sidebarHost_.Opacity(1); }
    };
    if (!allowProfile || !hasCurrentFrame_ || !renderer_.hasFrame() || presentedIsError_ || !viewport_.hasImage() || !viewport_.fitMode() || rendererFailed_ || index < 0 || index >= static_cast<int>(entries_.size())) {
        fadeGridIn(); return;
    }
    Rect cellRect{};
    SoftwareBitmapSource source{ nullptr };
    bool have = false;
    try {
        if (root_) root_.UpdateLayout();
        grid_.relayout();
        have = grid_.cellRectOf(index, cellRect);
        if (have) source = grid_.thumbnailOf(index);
    } catch (...) { have = false; }
    const double cw = canvasHost_ ? canvasHost_.ActualWidth() : 0.0;
    const double ch = canvasHost_ ? canvasHost_.ActualHeight() : 0.0;
    if (!have || !source || cw < 2.0 || ch < 2.0 || canvasScaleX_ <= 0.0f || canvasScaleY_ <= 0.0f || !transitionCanvas_) {
        fadeGridIn(); return;
    }
    Rect startRect{};
    try {
        const double sx = static_cast<double>(canvasScaleX_);
        const double sy = static_cast<double>(canvasScaleY_);
        startRect = Rect{ static_cast<float>(viewport_.x() / sx), static_cast<float>(viewport_.y() / sy),
                          static_cast<float>(viewport_.imageW() * viewport_.scale() / sx), static_cast<float>(viewport_.imageH() * viewport_.scale() / sy) };
        const Point p = grid_.root().TransformToVisual(transitionCanvas_).TransformPoint(Point{ cellRect.X, cellRect.Y });
        cellRect = Rect{ static_cast<float>(p.X), static_cast<float>(p.Y), cellRect.Width, cellRect.Height };
    } catch (...) { fadeGridIn(); return; }

    transitionActive_ = true;
    transitionOpening_ = false;
    transitionStoryboardDone_ = false;
    transitionFrameReady_ = true;
    transitionIndex_ = index;
    const uint64_t serial = ++transitionSerial_;
    transitionImage_.Source(source);
    transitionImage_.Stretch(Stretch::UniformToFill);
    transitionPhoto_.Width(cellRect.Width);
    transitionPhoto_.Height(cellRect.Height);
    Canvas::SetLeft(transitionPhoto_, cellRect.X);
    Canvas::SetTop(transitionPhoto_, cellRect.Y);
    transitionTransform_.CenterX(cellRect.Width * 0.5);
    transitionTransform_.CenterY(cellRect.Height * 0.5);
    transitionTransform_.ScaleX(1.0); transitionTransform_.ScaleY(1.0);
    transitionTransform_.TranslateX(startRect.X - cellRect.X);
    transitionTransform_.TranslateY(startRect.Y - cellRect.Y);
    transitionTransform_.Rotation(0);
    transitionPhoto_.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    transitionPhoto_.Opacity(1);
    transitionCanvas_.Visibility(Visibility::Visible);
    gridHost_.Opacity(0);
    if (sidebarHost_ && sidebarHost_.Visibility() == Visibility::Visible) sidebarHost_.Opacity(0);

    Storyboard sb;
    const int ms = durationMs(290, motionProfile_);
    AddDoubleAnim(sb, transitionPhoto_, L"Width", cellRect.Width, ms, 0, true);
    AddDoubleAnim(sb, transitionPhoto_, L"Height", cellRect.Height, ms, 0, true);
    AddDoubleAnim(sb, transitionTransform_, L"TranslateX", 0.0, ms);
    AddDoubleAnim(sb, transitionTransform_, L"TranslateY", 0.0, ms);
    transitionStoryboard_ = sb;
    auto weak = get_weak();
    sb.Completed([weak, serial](auto&&, auto&&) {
        auto self = weak.get();
        if (!self || self->transitionSerial_ != serial) return;
        self->transitionStoryboardDone_ = true;
        self->CompleteTransition(false);
    });
    Storyboard fadeIn;
    AddDoubleAnim(fadeIn, gridHost_, L"Opacity", 1.0, durationMs(230, motionProfile_), durationMs(55, motionProfile_));
    if (sidebarHost_ && sidebarHost_.Visibility() == Visibility::Visible) {
        AddDoubleAnim(fadeIn, sidebarHost_, L"Opacity", 1.0, durationMs(230, motionProfile_), durationMs(55, motionProfile_));
    }
    gridFadeStoryboard_ = fadeIn;
    try { fadeIn.Begin(); } catch (...) { gridHost_.Opacity(1); if (sidebarHost_) sidebarHost_.Opacity(1); }
    try { sb.Begin(); } catch (...) { transitionStoryboardDone_ = true; CompleteTransition(false); }
}

void MainWindow::CompleteTransition(bool opened) {
    CancelTransitionStoryboard();
    if (transitionCanvas_) transitionCanvas_.Visibility(Visibility::Collapsed);
    if (transitionPhoto_) { transitionPhoto_.Opacity(0); transitionPhoto_.Width(10); transitionPhoto_.Height(10); }
    transitionActive_ = false;
    transitionOpening_ = false;
    transitionIndex_ = -1;
    gridFadingForOpen_ = false;
    if (gridHost_) gridHost_.Opacity(1);
    if (sidebarHost_) sidebarHost_.Opacity(1);
    if (opened) {
        chromeVisible_ = true;
        UpdateCanvasVisibility();
        UpdateModeChrome();
        UpdateZoomUi();
        UpdateInfoPanel();
        UpdateChromeState(true, true);
        lastChromeWakeMs_ = steadyMs();
        if (!ChromeInteractionHold()) ScheduleChromeHide();
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() { if (auto self = weak.get()) { self->OnCanvasMetricsChanged(); self->RenderCanvasNow(); } });
    } else {
        chromeVisible_ = true;
        UpdateCanvasVisibility();
        UpdateModeChrome();
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() { if (auto self = weak.get()) { self->grid_.focusCurrent(false); } });
    }
}

void MainWindow::AbortTransition() {
    CancelTransitionStoryboard();
    transitionActive_ = false;
    transitionOpening_ = false;
    transitionIndex_ = -1;
    gridFadingForOpen_ = false;
    transitionStoryboardDone_ = false;
    if (transitionCanvas_) transitionCanvas_.Visibility(Visibility::Collapsed);
    if (transitionPhoto_) transitionPhoto_.Opacity(0);
    if (gridHost_) gridHost_.Opacity(1);
    if (sidebarHost_) sidebarHost_.Opacity(1);
    chromeVisible_ = true;
}

// ============================================================ 翻图与边界反馈

void MainWindow::StartFlipIn(int direction) {
    if (direction == 0 || gridMode_ || transitionActive_ || !swapPanel_ || !swapTransform_) return;
    if (!allowFlipTransition(motionProfile_)) return;
    const double now = steadyMs();
    if (now - lastFlipStartMs_ < 75.0) { pendingFlipDirection_ = 0; CancelFlipAnimations(); return; }
    lastFlipStartMs_ = now;
    if (flipStoryboard_) { try { flipStoryboard_.Stop(); } catch (...) {} }
    const double dx = std::max(16.0, canvasHost_.ActualWidth() * 0.04) * (direction > 0 ? 1.0 : -1.0);
    swapTransform_.TranslateX(dx);
    swapPanel_.Opacity(0.72);
    if (fallbackImage_) fallbackImage_.Opacity(0.72);
    Storyboard sb;
    const int ms = durationMs(160, motionProfile_);
    AddDoubleAnim(sb, swapTransform_, L"TranslateX", 0.0, ms);
    AddDoubleAnim(sb, swapPanel_, L"Opacity", 1.0, ms);
    flipStoryboard_ = sb;
    auto weak = get_weak();
    sb.Completed([weak](auto&&, auto&&) { auto self = weak.get(); if (self && self->swapTransform_) { self->swapTransform_.TranslateX(0); if (self->swapPanel_) self->swapPanel_.Opacity(1); if (self->fallbackImage_) self->fallbackImage_.Opacity(1); } });
    try { sb.Begin(); } catch (...) { swapTransform_.TranslateX(0); swapPanel_.Opacity(1); }
}

void MainWindow::StartEdgeBounce(int direction) {
    if (direction == 0 || gridMode_ || !swapPanel_ || !swapTransform_) return;
    const double now = steadyMs();
    if (now - lastEdgeBounceMs_ < 240.0) return;
    lastEdgeBounceMs_ = now;
    if (motionProfile_.reduce || motionProfile_.preset == L"speed") return;
    if (edgeStoryboard_) { try { edgeStoryboard_.Stop(); } catch (...) {} }
    const double d = 8.0 * (direction > 0 ? 1.0 : -1.0);
    Storyboard sb;
    DoubleAnimation bounce;
    bounce.To(d);
    bounce.Duration(Duration{ std::chrono::milliseconds(85) });
    bounce.AutoReverse(true);
    CubicEase ease; ease.EasingMode(EasingMode::EaseOut);
    bounce.EasingFunction(ease);
    Storyboard::SetTarget(bounce, swapTransform_);
    Storyboard::SetTargetProperty(bounce, L"TranslateX");
    sb.Children().Append(bounce);
    edgeStoryboard_ = sb;
    try { sb.Begin(); } catch (...) { swapTransform_.TranslateX(0); }
}

void MainWindow::CancelFlipAnimations() {
    if (flipStoryboard_) { try { flipStoryboard_.Stop(); } catch (...) {} flipStoryboard_ = nullptr; }
    if (edgeStoryboard_) { try { edgeStoryboard_.Stop(); } catch (...) {} edgeStoryboard_ = nullptr; }
    if (swapTransform_) swapTransform_.TranslateX(0);
    if (swapPanel_) swapPanel_.Opacity(1);
    if (fallbackImage_) fallbackImage_.Opacity(1);
}

// ============================================================ 照片元数据 / 检查器 / 顶部信息

void MainWindow::SchedulePhotoMetadata() {
    if (!metadataTimer_ || QuickLook() && false) return;
    metadataTimer_.Stop();
    metadataTimer_.Interval(std::chrono::milliseconds(130));
    metadataTimer_.Start();
}

void MainWindow::RequestPhotoMetadataNow() {
    int idx = selectedIndex_;
    if (gridMode_ && gridFocus_ >= 0 && gridFocus_ < static_cast<int>(entries_.size())) idx = gridFocus_;
    if (idx < 0 || idx >= static_cast<int>(entries_.size())) {
        photoMeta_ = {}; photoMetaPath_.clear(); photoMetaPending_ = false;
        RefreshInspectorFields(); UpdateViewerCenterInfo(); return;
    }
    const std::wstring path = entries_[static_cast<std::size_t>(idx)].path;
    if (photoMetaPath_ == path && !photoMetaPending_) { RefreshInspectorFields(); UpdateViewerCenterInfo(); return; }
    if (photoMetaPending_ && photoMetaPath_ == path) return;
    photoMetaPending_ = true;
    photoMetaPath_ = path;
    photoMeta_ = {};
    const uint64_t serial = ++photoMetaSerial_;
    auto weak = get_weak();
    auto queue = dispatcher_;
    std::thread([weak, queue, path, serial]() {
        auto info = shijing::imaging::readPhotoMetadata(path);
        queue.TryEnqueue([weak, serial, path, info = std::move(info)]() mutable {
            auto self = weak.get();
            if (!self || self->photoMetaSerial_ != serial) return;
            self->photoMeta_ = std::move(info);
            self->photoMetaPath_ = path;
            self->photoMetaPending_ = false;
            self->UpdateViewerCenterInfo();
            self->RefreshInspectorFields();
        });
    }).detach();
    UpdateViewerCenterInfo();
    RefreshInspectorFields();
}

void MainWindow::UpdateViewerCenterInfo() {
    if (!viewerCenterTitle_ || !viewerCenterSub_) return;
    const shijing::FileEntry* e = SelectedEntry();
    if (!e && presentedIndex_ >= 0 && presentedIndex_ < static_cast<int>(entries_.size())) e = &entries_[static_cast<std::size_t>(presentedIndex_)];
    if (!e) {
        viewerCenterTitle_.Text(L"拾景");
        viewerCenterSub_.Text(L"");
        return;
    }
    std::wstring dims;
    if (hasCurrentFrame_ && renderer_.hasFrame()) {
        const auto& m = renderer_.frame().meta;
        dims = std::to_wstring(m.sourceWidth) + L" × " + std::to_wstring(m.sourceHeight);
    }
    const bool metaMatch = photoMetaPath_ == e->path && photoMeta_.valid && !photoMeta_.dateTaken.empty();
    if (viewerHeaderMode_ == L"auto" && metaMatch) {
        viewerCenterTitle_.Text(hstring(photoMeta_.dateTaken));
        std::wstring sub = e->name;
        if (!dims.empty()) sub += L" · " + dims;
        viewerCenterSub_.Text(hstring(sub));
    } else {
        viewerCenterTitle_.Text(hstring(e->name));
        std::wstring sub = dims.empty() ? (loadingTarget_ ? L"正在载入…" : L"") : dims;
        if (sub.empty() && hasCurrentFrame_ && renderer_.hasFrame()) sub = formatDisplayName(renderer_.frame().meta.format);
        viewerCenterSub_.Text(hstring(sub));
    }
}

void MainWindow::RefreshInspectorFields() {
    if (!infoPanel_) return;
    if (infoHeroTitle_) infoHeroTitle_.Text(infoName_ ? infoName_.Text() : hstring(L"—"));
    if (infoHeroSub_) {
        std::wstring sub = infoIndex_ ? std::wstring(infoIndex_.Text().c_str()) : L"—";
        if (infoDims_ && infoDims_.Text() != hstring(L"—")) sub += L" · " + std::wstring(infoDims_.Text().c_str());
        infoHeroSub_.Text(hstring(sub));
    }
    const int idx = (gridMode_ && gridFocus_ >= 0) ? gridFocus_ : selectedIndex_;
    const shijing::FileEntry* e = (idx >= 0 && idx < static_cast<int>(entries_.size())) ? &entries_[static_cast<std::size_t>(idx)] : nullptr;
    const bool metaMatch = e && photoMetaPath_ == e->path && photoMeta_.valid;
    auto setExtra = [&](const wchar_t* key, const std::wstring& value) -> bool {
        const std::wstring k(key);
        auto vit = infoExtraValues_.find(k);
        if (vit == infoExtraValues_.end()) return false;
        const bool has = !value.empty();
        if (has) vit->second.Text(hstring(value));
        auto rit = infoExtraRows_.find(k);
        if (rit != infoExtraRows_.end()) rit->second.Visibility(has ? Visibility::Visible : Visibility::Collapsed);
        return has;
    };
    setExtra(L"dateTaken", metaMatch ? photoMeta_.dateTaken : std::wstring{});
    std::wstring camera;
    if (metaMatch) {
        if (!photoMeta_.cameraMake.empty() && !photoMeta_.cameraModel.empty()) {
            if (photoMeta_.cameraModel.find(photoMeta_.cameraMake) == std::wstring::npos) camera = photoMeta_.cameraMake + L" " + photoMeta_.cameraModel;
            else camera = photoMeta_.cameraModel;
        } else camera = !photoMeta_.cameraModel.empty() ? photoMeta_.cameraModel : photoMeta_.cameraMake;
    }
    std::wstring exposure = metaMatch ? photoMeta_.fNumber : L"";
    if (metaMatch && !photoMeta_.exposureTime.empty()) { if (!exposure.empty()) exposure += L" · "; exposure += photoMeta_.exposureTime; }
    std::wstring focal = metaMatch ? photoMeta_.focalLength : L"";
    if (metaMatch && !photoMeta_.focalLength35mm.empty() && photoMeta_.focalLength35mm != photoMeta_.focalLength) {
        if (!focal.empty()) focal += L" · ";
        focal += L"等效 " + photoMeta_.focalLength35mm;
    }
    int shootCount = 0;
    shootCount += setExtra(L"camera", camera) ? 1 : 0;
    shootCount += setExtra(L"lens", metaMatch ? photoMeta_.lensModel : std::wstring{}) ? 1 : 0;
    shootCount += setExtra(L"exposure", exposure) ? 1 : 0;
    shootCount += setExtra(L"iso", metaMatch ? photoMeta_.iso : std::wstring{}) ? 1 : 0;
    shootCount += setExtra(L"focal", focal) ? 1 : 0;
    if (infoShootingSection_) infoShootingSection_.Visibility(shootCount > 0 ? Visibility::Visible : Visibility::Collapsed);

    int proCount = 0;
    proCount += setExtra(L"colorSpace", metaMatch ? photoMeta_.colorSpace : std::wstring{}) ? 1 : 0;
    proCount += setExtra(L"bitDepth", metaMatch ? photoMeta_.bitDepth : std::wstring{}) ? 1 : 0;
    const bool frameReady = hasCurrentFrame_ && renderer_.hasFrame();
    std::wstring alpha;
    std::wstring animation;
    std::wstring limited;
    if (frameReady) {
        const auto& m = renderer_.frame().meta;
        alpha = m.hasAlpha ? L"有透明通道" : L"不透明";
        const bool isAnim = (m.animated && m.frameCount > 1) || (animated_ && animationLoaded_ && animInfo_.frameCount > 1);
        if (isAnim) {
            const std::uint32_t frames = (animationLoaded_ && animInfo_.frameCount > 1) ? animInfo_.frameCount : m.frameCount;
            animation = std::to_wstring(frames) + L" 帧可播放";
            if (animationLoaded_) {
                if (animInfo_.loopCount == 0) animation += L" · 无限循环";
                else animation += L" · 循环 " + std::to_wstring(animInfo_.loopCount) + L" 次";
            }
        } else {
            animation = L"静态图片";
        }
        limited = renderer_.frame().limitedPreview ? L"是 · 已按预算降级" : L"否";
    }
    proCount += setExtra(L"alpha", alpha) ? 1 : 0;
    proCount += setExtra(L"animation", animation) ? 1 : 0;
    proCount += setExtra(L"limited", limited) ? 1 : 0;
    if (infoProSection_) infoProSection_.Visibility(proCount > 0 ? Visibility::Visible : Visibility::Collapsed);
}

// ============================================================ 欢迎页最近封面与拖放

void MainWindow::RefreshEmptyRecentCovers() {
    if (!emptyRecentPanel_) return;
    emptyRecentPanel_.Children().Clear();
    if (!emptyRecentPanel_) return;
    emptyRecentPanel_.Visibility(Visibility::Visible);
    if (!storeReady_ || recents_.empty()) {
        emptyRecentPanel_.Visibility(Visibility::Collapsed);
        return;
    }
    auto cap = makeText(L"最近打开", 11.5, L"fg:secondary", true);
    cap.CharacterSpacing(30);
    cap.HorizontalAlignment(HorizontalAlignment::Center);
    emptyRecentPanel_.Children().Append(cap);
    StackPanel row = MakeStackT(true, 10);
    row.HorizontalAlignment(HorizontalAlignment::Center);

    int added = 0;
    for (const auto& rec : recents_) {
        if (added >= 3) break;
        if (!isDirectoryPath(rec.path)) continue;
        const std::wstring displayName = rec.alias.empty() ? fileNameOf(rec.path) : rec.alias;
        Button item;
        item.Width(112);
        item.Padding(Thickness{ 0, 0, 0, 0 });
        item.CornerRadius(CornerRadius{ 12, 12, 12, 12 });
        item.BorderThickness(Thickness{ 1, 1, 1, 1 });
        item.BorderBrush(makeBrush(palette_.glassStroke));
        item.Background(makeBrush(withAlpha(palette_.card, 0x99)));
        item.Tag(box_value(hstring(L"bg:card|bd:glassstroke")));
        item.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        item.VerticalContentAlignment(VerticalAlignment::Top);
        item.UseSystemFocusVisuals(true);
        setAutomationName(item, L"最近打开：" + displayName);
        setToolTip(item, rec.path);
        StackPanel content = MakeStackT(false, 4);
        Border cover;
        cover.Height(66);
        cover.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
        cover.Background(makeBrush(palette_.subtle));
        auto icon = makeGlyphIcon(L"\uE8B9", 22, L"fg:muted");
        icon.HorizontalAlignment(HorizontalAlignment::Center); icon.VerticalAlignment(VerticalAlignment::Center);
        icon.Opacity(0.6);
        Image img; img.Stretch(Stretch::UniformToFill);
        Grid coverGrid; coverGrid.Children().Append(icon); coverGrid.Children().Append(img);
        cover.Child(coverGrid);
        content.Children().Append(cover);
        TextBlock nameText = makeText(displayName, 12, L"fg:primary");
        nameText.TextTrimming(TextTrimming::CharacterEllipsis);
        nameText.Margin(Thickness{ 7, 2, 7, 8 });
        nameText.TextAlignment(TextAlignment::Center);
        content.Children().Append(nameText);
        item.Content(content);
        const std::wstring path = rec.path;
        item.Click([this, path](auto&&, auto&&) { OpenFolder(path, true); });
        row.Children().Append(item);
        added++;

        auto weak = get_weak();
        auto queue = dispatcher_;
        std::thread([weak, queue, path, img]() {
            auto snap = shijing::app::enumerateFolder(path, 0, 0, shijing::SortSpec{}, 0);
            if (!snap.complete || snap.entries.empty()) return;
            auto entry = snap.entries.front();
            queue.TryEnqueue([weak, entry, img]() {
                auto self = weak.get();
                if (!self) return;
                self->RequestThumbnail(entry, 240, 160, [img](SoftwareBitmapSource src, double) {
                    try { if (src) img.Source(src); } catch (...) {}
                });
            });
        }).detach();
    }
    if (added == 0) { emptyRecentPanel_.Visibility(Visibility::Collapsed); return; }
    emptyRecentPanel_.Children().Append(row);
}

void MainWindow::ShowDropOverlay(bool show, const std::wstring& title, const std::wstring& desc) {
    if (!dropOverlay_) return;
    if (show) {
        if (dropTitle_) dropTitle_.Text(hstring(title.empty() ? L"松开以打开" : title));
        if (dropDesc_) dropDesc_.Text(hstring(desc.empty() ? L"图片 · 文件夹" : desc));
        dropOverlay_.Visibility(Visibility::Visible);
        dropOverlay_.Opacity(0);
        try {
            Storyboard sb;
            AddDoubleAnim(sb, dropOverlay_, L"Opacity", 1.0, 150);
            sb.Begin();
        } catch (...) { dropOverlay_.Opacity(1); }
    } else {
        if (!dropOverlay_ || dropOverlay_.Visibility() != Visibility::Visible) return;
        dropOverlay_.Opacity(1);
        dropOverlay_.Visibility(Visibility::Collapsed);
    }
}
