#include "pch.h"
#include "MainWindow.h"
#include "shijing/navigation.h"

#include <winrt/Windows.Graphics.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwchar>
#include <thread>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Windows::Foundation;
using namespace shijing::ui;

namespace {
bool sameEntryVersion(const shijing::FileEntry& a, const shijing::FileEntry& b) {
    if (!a.revision.identityKey.empty() && !b.revision.identityKey.empty() && a.revision.identityKey != b.revision.identityKey) return false;
    return a.revision.relativePath == b.revision.relativePath &&
           a.revision.size == b.revision.size &&
           a.revision.modifiedMs == b.revision.modifiedMs;
}

RenderColor toRenderColor(winrt::Windows::UI::Color c) {
    return RenderColor{ c.R / 255.0f, c.G / 255.0f, c.B / 255.0f, c.A / 255.0f };
}

std::wstring formatPercent(double scale) {
    const double p = scale * 100.0;
    if (p <= 0.0) return L"—";
    if (p < 10.0) {
        wchar_t buf[32];
        swprintf_s(buf, L"%.1f%%", p);
        return buf;
    }
    return std::to_wstring(static_cast<int>(std::lround(p))) + L"%";
}

std::wstring sortLabel(shijing::SortSpec spec) {
    if (spec.field == shijing::SortField::Modified) return spec.descending ? L"修改时间 ↓" : L"修改时间 ↑";
    if (spec.field == shijing::SortField::Size) return spec.descending ? L"大小 ↓" : L"大小 ↑";
    return spec.descending ? L"名称 ↓" : L"名称 ↑";
}
} // namespace

// ============================================================ 构造函数与窗口生命周期

MainWindow::MainWindow(AppOptions options) : options_(std::move(options)) {
    debugLog(L"MainWindow ctor enter");
    palette_ = paletteFor(false);
    themeSetting_ = L"system";
    backgroundSetting_ = L"checkerboard";
    Title(L"拾景");
    dispatcher_ = DispatcherQueue();

    try {
        auto appWindow = AppWindow();
        auto area = winrt::Microsoft::UI::Windowing::DisplayArea::GetFromWindowId(
            appWindow.Id(), winrt::Microsoft::UI::Windowing::DisplayAreaFallback::Primary);
        auto work = area.WorkArea();
        // AppWindow / DisplayArea 使用物理像素；按当前系统 DPI 把设计尺寸（DIP）换算成物理像素，
        // 避免 150%/200% 缩放下窗口过小或坐标错位。
        double dpiScale = static_cast<double>(GetDpiForSystem()) / 96.0;
        if (dpiScale < 1.0) dpiScale = 1.0;
        const int workWDip = static_cast<int>(std::lround(static_cast<double>(work.Width) / dpiScale));
        const int workHDip = static_cast<int>(std::lround(static_cast<double>(work.Height) / dpiScale));
        const int wDip = std::min(1180, std::max(560, workWDip - 48));
        const int hDip = std::min(760, std::max(480, workHDip - 48));
        const int w = static_cast<int>(std::lround(static_cast<double>(wDip) * dpiScale));
        const int h = static_cast<int>(std::lround(static_cast<double>(hDip) * dpiScale));
        const int x = work.X + (static_cast<int>(work.Width) - w) / 2;
        const int y = work.Y + (static_cast<int>(work.Height) - h) / 2;
        appWindow.MoveAndResize(winrt::Windows::Graphics::RectInt32{ x, y, w, h });
        savedWindowRect_ = Rect{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h) };
    } catch (...) {}

    debugLog(L"MainWindow ctor before BuildUi");
    BuildUi();
    debugLog(L"MainWindow ctor BuildUi done");
    try { ExtendsContentIntoTitleBar(true); } catch (...) {}
    debugLog(L"MainWindow ctor titlebar extended");
    try { SetTitleBar(dragRegion_); } catch (...) {}

    toastTimer_ = dispatcher_.CreateTimer();
    toastTimer_.Interval(std::chrono::milliseconds(3200));
    toastTimer_.IsRepeating(false);
    toastTimer_.Tick([this](auto&&, auto&&) { HideToast(); });

    quickBarTimer_ = dispatcher_.CreateTimer();
    quickBarTimer_.Interval(std::chrono::milliseconds(1800));
    quickBarTimer_.IsRepeating(false);
    quickBarTimer_.Tick([this](auto&&, auto&&) { HideQuickBar(); });

    resizeTimer_ = dispatcher_.CreateTimer();
    resizeTimer_.Interval(std::chrono::milliseconds(140));
    resizeTimer_.IsRepeating(false);
    resizeTimer_.Tick([this](auto&&, auto&&) { OnResizeDebounce(); });

    watchTimer_ = dispatcher_.CreateTimer();
    watchTimer_.Interval(std::chrono::milliseconds(150));
    watchTimer_.IsRepeating(false);
    watchTimer_.Tick([this](auto&&, auto&&) { watcherPending_ = false; RefreshSnapshot(false); });

    progressTimer_ = dispatcher_.CreateTimer();
    progressTimer_.Interval(std::chrono::milliseconds(300));
    progressTimer_.IsRepeating(false);
    progressTimer_.Tick([this](auto&&, auto&&) { SaveProgressNow(); });

    // 动画逐帧定时器：单次触发；按当前帧时长安排下一帧（呈现后才排下一帧）。
    animTimer_ = dispatcher_.CreateTimer();
    animTimer_.Interval(std::chrono::milliseconds(100));
    animTimer_.IsRepeating(false);
    animTimer_.Tick([this](auto&&, auto&&) { OnAnimationTimer(); });

    // 空闲 30 秒降内存：每秒检查一次；测试可用 set_idle_ms 调低阈值。
    idleTimer_ = dispatcher_.CreateTimer();
    idleTimer_.Interval(std::chrono::milliseconds(1000));
    idleTimer_.IsRepeating(true);
    idleTimer_.Tick([this](auto&&, auto&&) { OnIdleTick(); });

    // 轻量监听系统高对比度切换（SPI_GETHIGHCONTRAST）；变化时重算调色板。
    highContrastTimer_ = dispatcher_.CreateTimer();
    highContrastTimer_.Interval(std::chrono::milliseconds(1000));
    highContrastTimer_.IsRepeating(true);
    highContrastTimer_.Tick([this](auto&&, auto&&) {
        const bool now = SystemHighContrastOn();
        if (now != lastSystemHighContrast_) {
            lastSystemHighContrast_ = now;
            ApplyThemeToUi();
            if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
        }
    });

    // 流光界面定时器：自动沉浸、倍率 HUD、缩放补间、元数据读取、转场兜底与环境光过渡。
    chromeTimer_ = dispatcher_.CreateTimer();
    chromeTimer_.Interval(std::chrono::milliseconds(4000));
    chromeTimer_.IsRepeating(false);
    chromeTimer_.Tick([this](auto&&, auto&&) { OnChromeIdle(); });

    zoomHudTimer_ = dispatcher_.CreateTimer();
    zoomHudTimer_.Interval(std::chrono::milliseconds(800));
    zoomHudTimer_.IsRepeating(false);
    zoomHudTimer_.Tick([this](auto&&, auto&&) { HideZoomHud(); });

    zoomAnimTimer_ = dispatcher_.CreateTimer();
    zoomAnimTimer_.Interval(std::chrono::milliseconds(15));
    zoomAnimTimer_.IsRepeating(true);
    zoomAnimTimer_.Tick([this](auto&&, auto&&) { OnZoomAnimTick(); });

    metadataTimer_ = dispatcher_.CreateTimer();
    metadataTimer_.Interval(std::chrono::milliseconds(130));
    metadataTimer_.IsRepeating(false);
    metadataTimer_.Tick([this](auto&&, auto&&) { RequestPhotoMetadataNow(); });

    transitionGuardTimer_ = dispatcher_.CreateTimer();
    transitionGuardTimer_.Interval(std::chrono::milliseconds(1500));
    transitionGuardTimer_.IsRepeating(false);
    transitionGuardTimer_.Tick([this](auto&&, auto&&) {
        if (transitionActive_ && transitionOpening_) {
            transitionFrameReady_ = true;
            MaybeCompleteOpenTransition();
        }
    });

    ambientTimer_ = dispatcher_.CreateTimer();
    ambientTimer_.Interval(std::chrono::milliseconds(16));
    ambientTimer_.IsRepeating(true);
    ambientTimer_.Tick([this](auto&&, auto&&) { OnAmbientTick(); });

    loadingDelayTimer_ = dispatcher_.CreateTimer();
    loadingDelayTimer_.Interval(std::chrono::milliseconds(120));
    loadingDelayTimer_.IsRepeating(false);
    loadingDelayTimer_.Tick([this](auto&&, auto&&) {
        if (loadingTarget_) { loadingChipForced_ = true; UpdateLoadingChip(); }
    });

    // 冷启动/快看时首帧往往在窗口首次合成前已 Present；稍后再提交一次同一帧，避免首屏等待下一次交互才可见。
    postPresentTimer_ = dispatcher_.CreateTimer();
    postPresentTimer_.Interval(std::chrono::milliseconds(170));
    postPresentTimer_.IsRepeating(false);
    postPresentTimer_.Tick([this](auto&&, auto&&) {
        if (!closed_ && hasCurrentFrame_ && !gridMode_ && !loadingTarget_ && rendererAttached_ && !rendererFailed_ && !transitionActive_) {
            RenderCanvasNow();
        }
    });

    // 对话框首次打开后等待布局生成可视子树，再把焦点送进第一个可交互控件（短延迟重试）。
    dialogFocusTimer_ = dispatcher_.CreateTimer();
    dialogFocusTimer_.Interval(std::chrono::milliseconds(50));
    dialogFocusTimer_.IsRepeating(false);
    dialogFocusTimer_.Tick([this](auto&&, auto&&) { FocusFirstInDialog(); });

    root_.Loaded([this](auto&&, auto&&) { OnLoaded(); });
    Closed([this](auto&&, auto&&) { OnClosed(); });
    Activated([this](auto&&, WindowActivatedEventArgs const& args) {
        try {
            // 窗口重新激活时轻量刷新侧栏在线/离线状态（目录可能刚被拔插或改名）。
            if (args.WindowActivationState() != WindowActivationState::Deactivated) RefreshSidebarData();
            if (args.WindowActivationState() != WindowActivationState::Deactivated && hasCurrentFrame_ && !gridMode_ && rendererAttached_ && !rendererFailed_) {
                RenderCanvasNow();
            }
        } catch (...) {}
    });

    decode_.start();
    motionProfile_ = shijing::ui::fluid::makeMotionProfile(motionPreset_, reduceMotionSetting_);
    debugLog(L"MainWindow ctor before ApplyTheme");
    ApplyThemeToUi();
    debugLog(L"MainWindow ctor exit");
}

MainWindow::~MainWindow() {
    if (!closed_) {
        closed_ = true;
        StopWatcher();
        CancelPrefetchJobs();
        decode_.stop();
        renderer_.detach();
    }
}

void MainWindow::OnLoaded() {
    debugLog(L"OnLoaded enter");
    if (loaded_ || closed_) return;
    loaded_ = true;
    processToLoadedMs_ = static_cast<double>(processUptimeMs());
    debugLog(L"OnLoaded: loaded_=true");
    firstOpenAtMs_ = steadyMs();
    lastSystemHighContrast_ = SystemHighContrastOn();
    if (highContrastTimer_) highContrastTimer_.Start();
    InitStorage();
    InitThumbnailDiskCache();
    ApplyThemeToUi();
    EnsureRenderer();
    debugLog(L"OnLoaded: renderer ensured");
    OnCanvasMetricsChanged();
    debugLog(L"OnLoaded: metrics done");
    FocusMain();
    debugLog(L"OnLoaded: focus done, OpenInitial next");
    OpenInitial();
    debugLog(L"OnLoaded: OpenInitial done");
    if (QuickLook()) {
        ShowQuickBar(false);
        ScheduleQuickBarHide();
    }
    if (options_.mixedRequested) {
        ShowToast(L"图片与文件夹请分批打开，已先打开文件夹");
    } else if (storeWarned_ && !storeReady_ && !options_.noStorage) {
        ShowToast(L"本地记录暂不可用，本次浏览不会保存设置与进度");
    }
    lastInputActivityMs_ = steadyMs();
    lastObservedGridOffset_ = grid_.verticalOffset();
    if (idleTimer_) idleTimer_.Start();
    if (!options_.automationPipe.empty()) SetupAutomation();
}

void MainWindow::OnClosed() {
    debugLog(L"OnClosed enter");
    if (closed_) return;
    closed_ = true;
    SaveProgressNow();
    StopWatcher();
    CancelFrameJobs();
    CancelPrefetchJobs();
    if (quickBarTimer_) quickBarTimer_.Stop();
    if (toastTimer_) toastTimer_.Stop();
    if (watchTimer_) watchTimer_.Stop();
    if (resizeTimer_) resizeTimer_.Stop();
    if (progressTimer_) progressTimer_.Stop();
    if (highContrastTimer_) highContrastTimer_.Stop();
    if (dialogFocusTimer_) dialogFocusTimer_.Stop();
    if (idleTimer_) idleTimer_.Stop();
    if (chromeTimer_) chromeTimer_.Stop();
    if (zoomHudTimer_) zoomHudTimer_.Stop();
    if (zoomAnimTimer_) zoomAnimTimer_.Stop();
    if (metadataTimer_) metadataTimer_.Stop();
    if (transitionGuardTimer_) transitionGuardTimer_.Stop();
    if (ambientTimer_) ambientTimer_.Stop();
    if (loadingDelayTimer_) loadingDelayTimer_.Stop();
    if (postPresentTimer_) postPresentTimer_.Stop();
    ++photoMetaSerial_;
    CancelTransitionStoryboard();
    CancelFlipAnimations();
    if (zoomHudStoryboard_) { try { zoomHudStoryboard_.Stop(); } catch (...) {} }
    if (zoomMenuStoryboard_) { try { zoomMenuStoryboard_.Stop(); } catch (...) {} }
    if (chromeStoryboard_) { try { chromeStoryboard_.Stop(); } catch (...) {} }
    if (infoStoryboard_) { try { infoStoryboard_.Stop(); } catch (...) {} }
    ResetAnimationState();
    if (automationTimer_) automationTimer_.Stop();
    store_.close();
    decode_.stop();
    renderer_.detach();
}

// ============================================================ 渲染器生命周期

void MainWindow::EnsureRenderer() {
    debugLog(L"EnsureRenderer enter");
    if (rendererAttached_ || rendererFailed_ || !swapPanel_) return;
    if (renderer_.attach(swapPanel_)) {
        rendererAttached_ = true;
        debugLog(L"EnsureRenderer: attached");
        rendererError_.clear();
        canvasMetricsValid_ = false;
        OnCanvasMetricsChanged();
    } else {
        rendererFailed_ = true;
        rendererError_ = renderer_.lastError();
        swapPanel_.Visibility(Visibility::Collapsed);
        ShowToast(L"硬件画布不可用，已切换到兼容显示");
        UpdateCanvasVisibility();
        UpdateZoomUi();
    }
}

void MainWindow::OnCanvasMetricsChanged() {
    debugLog(L"OnCanvasMetricsChanged enter");
    if (closed_ || !swapPanel_) return;
    const double w = swapPanel_.ActualWidth();
    const double h = swapPanel_.ActualHeight();
    float sx = 1.0f, sy = 1.0f;
    try { sx = swapPanel_.CompositionScaleX(); sy = swapPanel_.CompositionScaleY(); } catch (...) {}
    if (w < 1.0 || h < 1.0 || sx <= 0.0f || sy <= 0.0f) return;
    const double pw = std::max(1.0, std::round(w * sx));
    const double ph = std::max(1.0, std::round(h * sy));
    if (canvasMetricsValid_ && std::abs(pw - canvasPhysicalW_) < 0.5 && std::abs(ph - canvasPhysicalH_) < 0.5 &&
        std::abs(sx - canvasScaleX_) < 1e-5f && std::abs(sy - canvasScaleY_) < 1e-5f) {
        return;
    }
    canvasPhysicalW_ = pw;
    canvasPhysicalH_ = ph;
    canvasScaleX_ = sx;
    canvasScaleY_ = sy;
    canvasMetricsValid_ = true;

    debugLog(L"OnCanvasMetricsChanged: resize renderer " + std::to_wstring((int)pw) + L"x" + std::to_wstring((int)ph));
    if (rendererAttached_ && !rendererFailed_) {
        if (!renderer_.resize(static_cast<float>(pw), static_cast<float>(ph), sx, sy)) {
            rendererFailed_ = true;
            rendererError_ = renderer_.lastError();
            if (hasCurrentFrame_ && renderer_.hasFrame()) {
                auto copy = std::make_shared<shijing::DecodedFrame>(renderer_.frame());
                PresentInFallback(copy);
            }
            swapPanel_.Visibility(Visibility::Collapsed);
            ShowToast(L"画布设备不可用，已切换到兼容显示");
            UpdateCanvasVisibility();
            UpdateZoomUi();
            UpdateInfoPanel();
            return;
        }
    }

    if (hasCurrentFrame_) {
        debugLog(L"OnCanvasMetricsChanged: viewport");
        viewport_.onViewportChanged(canvasPhysicalW_, canvasPhysicalH_);
        RenderCanvasNow();
        UpdateZoomUi();
        UpdateInfoPanel();
    }
    if (resizeTimer_) {
        resizeTimer_.Stop();
        resizeTimer_.Start();
    }
}

shijing::ui::RenderView MainWindow::BuildRenderView() const {
    RenderView v;
    v.scale = viewport_.scale();
    v.offsetX = viewport_.x();
    v.offsetY = viewport_.y();
    v.canvasW = static_cast<float>(canvasPhysicalW_);
    v.canvasH = static_cast<float>(canvasPhysicalH_);
    v.hasImage = hasCurrentFrame_ && renderer_.hasFrame();
    v.imageW = viewport_.imageW();
    v.imageH = viewport_.imageH();
    v.background = CurrentBackground();
    v.canvasBg = toRenderColor(palette_.canvas);
    v.checkerA = toRenderColor(palette_.checkerA);
    v.checkerB = toRenderColor(palette_.checkerB);
    v.matte = (v.background == CanvasBackground::White) ? RenderColor{ 1, 1, 1, 1 } : RenderColor{ 0, 0, 0, 1 };
    const bool ambientOn = canvasBackdropSetting_ == L"ambient" && ambientEnabledSetting_ &&
        shijing::ui::fluid::allowAmbient(motionProfile_) && renderer_.ambientAvailable() && ambientTopCur_.a > 0.5f;
    if (ambientOn) {
        v.backdrop = CanvasBackdrop::Ambient;
        v.backdropTop = ambientTopCur_;
        v.backdropBottom = ambientBottomCur_;
        v.backdropGlow = ambientGlowCur_;
        v.backdropStrength = 1.0f;
    } else if (canvasBackdropSetting_ == L"cinema") {
        v.backdrop = CanvasBackdrop::Cinema;
    } else if (canvasBackdropSetting_ == L"lightbox") {
        v.backdrop = CanvasBackdrop::Lightbox;
    } else {
        v.backdrop = CanvasBackdrop::Neutral;
    }
    return v;
}

void MainWindow::RenderCanvasNow() {
    if (!rendererAttached_ || rendererFailed_ || !renderer_.attached()) return;
    if (gridMode_ || closed_) return;
    if (canvasPhysicalW_ < 1.0 || canvasPhysicalH_ < 1.0) return;
    renderer_.setView(BuildRenderView());
    if (!renderer_.render()) {
        rendererFailed_ = true;
        rendererError_ = renderer_.lastError();
        if (hasCurrentFrame_ && renderer_.hasFrame()) {
            auto copy = std::make_shared<shijing::DecodedFrame>(renderer_.frame());
            PresentInFallback(copy);
        }
        swapPanel_.Visibility(Visibility::Collapsed);
        ShowToast(L"画布设备不可用，已切换到兼容显示");
        UpdateCanvasVisibility();
        UpdateZoomUi();
        UpdateInfoPanel();
    }
}

shijing::ui::CanvasBackground MainWindow::CurrentBackground() const {
    if (backgroundSetting_ == L"white") return CanvasBackground::White;
    if (backgroundSetting_ == L"black") return CanvasBackground::Black;
    return CanvasBackground::Checkerboard;
}

void MainWindow::UpdateCanvasVisibility() {
    if (!canvasHost_) return;
    const bool gridVisible = gridMode_ && entriesComplete_ && !entries_.empty();
    const bool keepGridForFade = gridFadingForOpen_ && !gridMode_;
    if (gridHost_) gridHost_.Visibility((gridVisible || keepGridForFade) ? Visibility::Visible : Visibility::Collapsed);
    if (canvasInput_) canvasInput_.Visibility(gridMode_ ? Visibility::Collapsed : Visibility::Visible);
    if (swapPanel_) swapPanel_.Visibility((gridMode_ || rendererFailed_ || rendererAttached_ == false) ? Visibility::Collapsed : Visibility::Visible);
    if (fallbackImage_) fallbackImage_.Visibility((!gridMode_ && rendererFailed_ && fallbackSource_) ? Visibility::Visible : Visibility::Collapsed);
    if (emptyState_) {
        const bool show = emptyKind_ != EmptyKind::None && errorContext_ == ErrorContext::None;
        emptyState_.Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    }
    if (errorOverlay_) {
        errorOverlay_.Visibility(errorContext_ != ErrorContext::None ? Visibility::Visible : Visibility::Collapsed);
    }
    grid_.setActive(gridVisible);
    if (gridHost_ && gridVisible) {
        grid_.relayout();
    }
    UpdateModeChrome();
}

bool MainWindow::PresentInFallback(const std::shared_ptr<shijing::DecodedFrame>& frame) {
    if (!frame || frame->meta.width == 0 || frame->meta.height == 0) return false;
    try {
        auto source = MakeSoftwareBitmapSource(*frame);
        if (!source) return false;
        fallbackSource_ = source;
        fallbackImage_.Source(source);
        fallbackImage_.Visibility(Visibility::Visible);
        fallbackImage_.Stretch(Stretch::Uniform);
        swapPanel_.Visibility(Visibility::Collapsed);
        return true;
    } catch (...) {
        return false;
    }
}

// ============================================================ 打开与会话

void MainWindow::OpenInitial() {
    if (options_.windowMode == shijing::WindowMode::QuickLook) {
        if (options_.files.size() > 1) { OpenTempFiles(options_.files); return; }
        const std::wstring file = !options_.openFile.empty() ? options_.openFile : (!options_.files.empty() ? options_.files.front() : L"");
        if (!file.empty()) { StartFolderSession(directoryOf(file), file); return; }
        if (!options_.openDir.empty()) { OpenFolder(options_.openDir, false); return; }
        SetEmptyKind(EmptyKind::Initial);
        UpdateAllUi();
        return;
    }
    if (!options_.openFile.empty()) { StartFolderSession(directoryOf(options_.openFile), options_.openFile); return; }
    if (!options_.openDir.empty()) { OpenFolder(options_.openDir, false); return; }
    if (!options_.files.empty()) {
        if (options_.files.size() > 1) { OpenTempFiles(options_.files); return; }
        StartFolderSession(directoryOf(options_.files.front()), options_.files.front());
        return;
    }
    LoadStateForOpenFolder();
}

void MainWindow::OpenFolder(const std::wstring& dirRaw, bool interactive) {
    (void)interactive;
    const std::wstring dir = normalizeDisplayPath(dirRaw);
    if (dir.empty() || !isDirectoryPath(dir)) {
        currentDir_ = dir;
        entries_.clear(); entriesComplete_ = true; selectedIndex_ = -1; presentedIndex_ = -1;
        hasCurrentFrame_ = false; presentedIsError_ = false; errorContext_ = ErrorContext::None;
        if (!rendererFailed_) renderer_.clearFrame();
        emptyKind_ = EmptyKind::None;
        shijing::ViewerError err;
        err.code = shijing::ViewerError::Code::NotFound;
        err.title = L"无法打开文件夹";
        err.message = dir.empty() ? L"没有指定文件夹" : (L"文件夹不存在或已被移动：" + dir);
        ShowFolderError(err);
        UpdateAllUi();
        return;
    }
    StartFolderSession(dir, L"");
}

void MainWindow::OpenTempFiles(const std::vector<std::wstring>& files) {
    std::vector<std::wstring> unique;
    for (const auto& f : files) {
        const auto norm = normalizeDisplayPath(f);
        if (norm.empty()) continue;
        if (std::find(unique.begin(), unique.end(), norm) == unique.end()) unique.push_back(norm);
    }
    if (unique.empty()) return;
    NoteUserActivity();
    SaveProgressNow();
    if (transitionActive_) AbortTransition();
    CancelTransitionStoryboard();
    CancelFlipAnimations();
    CloseZoomMenu();
    if (chromeTimer_) chromeTimer_.Stop();
    chromeVisible_ = true;
    openedFromGallery_ = false;
    currentFolderId_ = -1;
    restorePending_ = false;
    restoreHasSaved_ = false;
    restoreApplyOffset_ = false;
    restoreGridMode_ = false;
    folderVisitDone_ = false;
    gridMode_ = false;
    gridFocus_ = 0;
    StopWatcher();
    CancelFrameJobs();
    CancelPrefetchJobs();
    currentFrameCacheKey_.clear();
    ResetAnimationState();
    ++folderSerial_;
    activeFolderSession_ = folderSerial_;
    tempList_ = true;
    entriesComplete_ = true;
    accessible_ = true;
    currentDir_ = directoryOf(unique.front());
    openedTargetPath_.clear();
    openedTargetRel_.clear();
    entries_.clear();
    for (const auto& f : unique) entries_.push_back(shijing::app::describeFileEntry(f));
    selectedIndex_ = 0; presentedIndex_ = -1; presentedIsError_ = false;
    hasCurrentFrame_ = false; loadingTarget_ = false; loadingDetail_ = false; detailFailed_ = false; refreshingFit_ = false;
    frameIsNative_ = false; deferred_.clear();
    errorContext_ = ErrorContext::None; emptyKind_ = EmptyKind::None;
    renderer_.clearFrame(); fallbackImage_.Source(nullptr); fallbackSource_ = nullptr;
    RefreshListWidgets();
    RebuildSidebar();
    BeginSelection(entries_[0], 0);
    UpdateAllUi();
    FocusMain();
}

void MainWindow::StartFolderSession(const std::wstring& dirRaw, const std::wstring& targetFileRaw, const std::wstring& targetRel) {
    const std::wstring dir = normalizeDisplayPath(dirRaw);
    NoteUserActivity();
    SaveProgressNow();
    if (transitionActive_) AbortTransition();
    CancelTransitionStoryboard();
    CancelFlipAnimations();
    CloseZoomMenu();
    if (chromeTimer_) chromeTimer_.Stop();
    chromeVisible_ = true;
    openedFromGallery_ = false;
    pendingCloseTransition_ = false;
    StopWatcher();
    CancelFrameJobs();
    CancelPrefetchJobs();
    currentFrameCacheKey_.clear();
    ResetAnimationState();
    ++folderSerial_;
    activeFolderSession_ = folderSerial_;
    snapshotSeq_ = 0;
    currentDir_ = dir;
    tempList_ = false;
    accessible_ = true;
    entriesComplete_ = false;
    openedTargetPath_ = targetFileRaw.empty() ? L"" : normalizeDisplayPath(targetFileRaw);
    openedTargetRel_ = targetRel;
    deferred_.clear();
    entries_.clear();
    selectedIndex_ = -1;
    presentedIndex_ = -1;
    presentedIsError_ = false;
    hasCurrentFrame_ = false;
    loadingTarget_ = false;
    loadingDetail_ = false;
    detailFailed_ = false;
    refreshingFit_ = false;
    frameIsNative_ = false;
    errorContext_ = ErrorContext::None;
    emptyKind_ = EmptyKind::None;
    if (fitJobId_) { decode_.cancel(fitJobId_); fitJobId_ = 0; }
    if (detailJobId_) { decode_.cancel(detailJobId_); detailJobId_ = 0; }
    renderer_.clearFrame();
    fallbackImage_.Source(nullptr);
    fallbackSource_ = nullptr;
    if (gridMode_) { gridMode_ = false; gridFocus_ = -1; }
    grid_.setEntries({});
    strip_.setEntries({});

    if (!openedTargetPath_.empty()) {
        shijing::FileEntry placeholder = shijing::app::describeFileEntry(openedTargetPath_, openedTargetRel_.empty() ? fileNameOf(openedTargetPath_) : openedTargetRel_);
        entries_.push_back(placeholder);
        selectedIndex_ = 0;
    }

    // 读取该目录的排序与浏览状态恢复信息。显式目标优先于历史位置。
    currentFolderId_ = -1;
    folderVisitDone_ = false;
    restorePending_ = false;
    restoreHasSaved_ = false;
    restoreHadIndex_ = false;
    restoreLastIndex_ = -1;
    restoreIdentity_.clear();
    restoreRel_.clear();
    restoreGridAnchor_.clear();
    restoreGridOffset_ = 0.0;
    restoreGridMode_ = false;
    restoreApplyOffset_ = false;
    sort_ = shijing::SortSpec{ shijing::SortField::Name, false };
    const bool explicitTarget = !openedTargetPath_.empty();
    if (storeReady_ && !QuickLook()) {
        std::string serr;
        if (auto rec = store_.findFolderByPath(dir, &serr)) currentFolderId_ = rec->id;
        if (currentFolderId_ >= 0 && restoreProgressSetting_) {
            if (auto bs = store_.getBrowseState(currentFolderId_, &serr)) {
                restoreHasSaved_ = true;
                sort_.field = bs->sortBy == L"modified" ? shijing::SortField::Modified : (bs->sortBy == L"size" ? shijing::SortField::Size : shijing::SortField::Name);
                sort_.descending = bs->descending;
                restoreGridMode_ = (bs->mode == L"grid");
                restoreIdentity_ = bs->currentFileKey;
                restoreRel_ = bs->currentRel;
                restoreHadIndex_ = bs->hasLastIndex;
                restoreLastIndex_ = bs->lastIndex;
                restoreGridAnchor_ = bs->gridAnchorRel;
                restoreGridOffset_ = bs->gridOffsetDip;
            }
        }
        if (!explicitTarget) {
            restorePending_ = true;
            if (!restoreHasSaved_) restoreGridMode_ = (defaultOpenMode_ != L"single"); // 首次打开目录默认网格（或用户设置的默认打开模式）
        } else {
            restorePending_ = false;
            restoreGridMode_ = false;
        }
    }

    StartWatcher(dir);
    const std::uint64_t seq = ++snapshotSeq_;
    EnumerateAsync(activeFolderSession_, seq, sort_, dir, explicitTarget);

    RefreshListWidgets();
    RebuildSidebar();
    if (!entries_.empty()) {
        BeginSelection(entries_[0], 0);
    }
    UpdateAllUi();
    FocusMain();
}

void MainWindow::EnumerateAsync(std::uint64_t session, std::uint64_t seq, shijing::SortSpec sort, const std::wstring& dir, bool initialTarget) {
    auto weak = get_weak();
    auto queue = dispatcher_;
    const int delay = options_.enumDelayMs;
    std::thread([weak, queue, session, seq, sort, dir, initialTarget, delay]() {
        auto snapshot = shijing::app::enumerateFolder(dir, session, seq, sort, delay);
        queue.TryEnqueue([weak, snapshot = std::move(snapshot), initialTarget]() mutable {
            if (auto self = weak.get()) self->OnSnapshotArrived(std::move(snapshot), initialTarget);
        });
    }).detach();
}

void MainWindow::StartWatcher(const std::wstring& dir) {
    StopWatcher();
    if (tempList_ || dir.empty()) return;
    auto weak = get_weak();
    auto queue = dispatcher_;
    watcher_.start(dir, [weak, queue](bool overflowOrError) {
        queue.TryEnqueue([weak, overflowOrError]() {
            if (auto self = weak.get()) self->OnWatcherEvent(overflowOrError);
        });
    });
}

void MainWindow::StopWatcher() { watcher_.stop(); }

void MainWindow::OnWatcherEvent(bool overflowOrError) {
    (void)overflowOrError;
    if (closed_) return;
    if (!entriesComplete_) { watcherPending_ = true; return; }
    ScheduleWatcherRefresh();
}

void MainWindow::ScheduleWatcherRefresh() {
    if (!watchTimer_) return;
    watchTimer_.Stop();
    watchTimer_.Start();
}

void MainWindow::RefreshSnapshot(bool userInitiated) {
    if (closed_ || tempList_ || currentDir_.empty() || activeFolderSession_ == 0) return;
    if (!entriesComplete_) { watcherPending_ = true; return; }
    ++refreshCount_;
    if (userInitiated) RefreshSidebarData();
    const std::uint64_t seq = ++snapshotSeq_;
    EnumerateAsync(activeFolderSession_, seq, sort_, currentDir_, false);
}

void MainWindow::RefreshListWidgets() {
    const int n = static_cast<int>(entries_.size());
    if (selectedIndex_ >= n) selectedIndex_ = n - 1;
    if (gridFocus_ >= n) gridFocus_ = n - 1;
    if (gridFocus_ < 0 && n > 0) gridFocus_ = selectedIndex_ >= 0 ? selectedIndex_ : 0;
    strip_.setEntries(entries_);
    strip_.setCurrent(selectedIndex_);
    grid_.setEntries(entries_);
    grid_.setCurrent(gridFocus_, false);
    UpdateGridHeader();
    UpdateModeButtons();
    UpdateCanvasVisibility();
}

void MainWindow::OnSnapshotArrived(shijing::FolderSnapshot snapshot, bool initialTarget) {
    debugLog(L"OnSnapshotArrived n=" + std::to_wstring(snapshot.entries.size()) + L" ok=" + std::to_wstring(snapshot.accessible ? 1 : 0));
    if (closed_ || snapshot.session != activeFolderSession_ || snapshot.seq != snapshotSeq_) return;
    const bool wasComplete = entriesComplete_;
    if (!wasComplete && snapshot.complete && enumCompleteAtMs_ < 0.0 && firstOpenAtMs_ > 0.0) {
        enumCompleteAtMs_ = std::max(0.0, steadyMs() - firstOpenAtMs_);
    }
    struct WatcherReplay {
        MainWindow* self;
        ~WatcherReplay() {
            if (self && self->watcherPending_ && self->entriesComplete_ && !self->closed_) {
                self->watcherPending_ = false;
                self->ScheduleWatcherRefresh();
            }
        }
    } watcherReplay{ this };
    if (!snapshot.accessible) {
        if (!wasComplete) {
            entriesComplete_ = true;
            accessible_ = false;
            if (initialTarget && !entries_.empty()) {
                selectedIndex_ = 0;
                RefreshListWidgets();
                UpdateAllUi();
                ShowToast(snapshot.error.message.empty() ? L"无法读取文件夹，仅显示当前图片" : snapshot.error.message + L"，仅显示当前图片");
                return;
            }
            CancelFrameJobs();
            CancelPrefetchJobs();
            ResetAnimationState();
            renderer_.clearFrame();
            fallbackImage_.Source(nullptr); fallbackSource_ = nullptr;
            hasCurrentFrame_ = false; presentedIndex_ = -1; presentedIsError_ = false; loadingTarget_ = false;
            selectedIndex_ = -1; entries_.clear();
            RefreshListWidgets();
            ShowFolderError(snapshot.error);
            UpdateAllUi();
            return;
        }
        ShowToast(snapshot.error.message.empty() ? L"文件夹暂时不可访问，已保留当前画面" : snapshot.error.message + L"，已保留当前画面");
        RefreshSidebarData();
        return;
    }

    // 空目录，但显式打开的目标文件仍存在且不在支持列表内（例如咖啡扩展名的 JPEG）：保留单项会话。
    if (snapshot.entries.empty() && initialTarget && !entries_.empty() && pathExists(entries_[0].path)) {
        entriesComplete_ = true;
        accessible_ = true;
        tempList_ = true;
        currentFolderId_ = -1;
        folderVisitDone_ = true;
        StopWatcher();
        selectedIndex_ = 0;
        if (gridFocus_ < 0) gridFocus_ = 0;
        RefreshListWidgets();
        RebuildSidebar();
        UpdateAllUi();
        return;
    }

    if (!tempList_ && !QuickLook()) EnsureFolderVisit();

    if (snapshot.entries.empty()) {
        const bool hadContent = wasComplete && (!entries_.empty() || hasCurrentFrame_);
        CancelFrameJobs();
        CancelPrefetchJobs();
        ResetAnimationState();
        renderer_.clearFrame();
        fallbackImage_.Source(nullptr); fallbackSource_ = nullptr;
        entries_ = snapshot.entries;
        entriesComplete_ = true; accessible_ = true;
        selectedIndex_ = -1; presentedIndex_ = -1; presentedIsError_ = false;
        hasCurrentFrame_ = false; loadingTarget_ = false; loadingDetail_ = false; detailFailed_ = false; refreshingFit_ = false;
        frameIsNative_ = false; deferred_.clear(); errorContext_ = ErrorContext::None; emptyKind_ = EmptyKind::EmptyFolder;
        if (storeReady_ && !tempList_ && !QuickLook() && currentFolderId_ >= 0) {
            std::string e; store_.setFolderCount(currentFolderId_, 0, &e);
        }
        RefreshListWidgets();
        RefreshSidebarData();
        UpdateAllUi();
        if (hadContent) ShowToast(L"这个文件夹里已经没有支持的图片了");
        return;
    }

    const auto oldSelOpt = (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(entries_.size()))
        ? std::optional<shijing::FileEntry>(entries_[static_cast<std::size_t>(selectedIndex_)]) : std::nullopt;
    const auto oldPresOpt = (presentedIndex_ >= 0 && presentedIndex_ < static_cast<int>(entries_.size()))
        ? std::optional<shijing::FileEntry>(entries_[static_cast<std::size_t>(presentedIndex_)]) : std::nullopt;
    const bool oldHasFrame = hasCurrentFrame_;
    const bool oldError = presentedIsError_;
    const int oldSelIndex = selectedIndex_;
    const int oldPresIndex = presentedIndex_;
    const bool oldLoading = loadingTarget_;

    entries_ = snapshot.entries;
    entriesComplete_ = true;
    accessible_ = true;
    emptyKind_ = EmptyKind::None;
    if (storeReady_ && !tempList_ && !QuickLook() && currentFolderId_ >= 0) {
        std::string e; store_.setFolderCount(currentFolderId_, static_cast<std::int64_t>(entries_.size()), &e);
    }
    RefreshSidebarData();

    int resolved = 0;
    bool found = true;
    if (oldSelOpt) {
        auto r = shijing::resolveSelection(entries_, oldSelOpt->revision.identityKey, oldSelOpt->revision.relativePath, oldSelIndex);
        resolved = r.index;
        found = r.found;
    }
    int targetIdx = resolved;
    if (!wasComplete && initialTarget && !deferred_.empty()) {
        targetIdx = shijing::applyDeferredNavigation(resolved, static_cast<int>(entries_.size()), deferred_.takeAll());
    } else {
        deferred_.clear();
    }

    int preservedPresented = -1;
    if (oldPresOpt && (oldHasFrame || oldError)) {
        auto rp = shijing::resolveSelection(entries_, oldPresOpt->revision.identityKey, oldPresOpt->revision.relativePath, oldPresIndex);
        if (rp.found && sameEntryVersion(*oldPresOpt, entries_[rp.index])) preservedPresented = rp.index;
    }
    const bool oldSelSame = oldSelOpt && found && sameEntryVersion(*oldSelOpt, entries_[resolved]);
    const bool targetMoved = (targetIdx != resolved);

    auto adoptTarget = [&](int index, bool clearFrame) {
        selectedIndex_ = index;
        if (clearFrame) {
            renderer_.clearFrame();
            fallbackImage_.Source(nullptr);
            fallbackSource_ = nullptr;
            hasCurrentFrame_ = false;
            presentedIndex_ = -1;
            presentedIsError_ = false;
            frameIsNative_ = false;
            loadingTarget_ = false;
            loadingDetail_ = false;
            detailFailed_ = false;
            refreshingFit_ = false;
        }
        errorContext_ = ErrorContext::None;
        RefreshListWidgets();
        BeginSelection(entries_[static_cast<std::size_t>(index)], index);
        UpdateAllUi();
    };

    if (!oldSelOpt) {
        // 打开目录：优先恢复上次的图片身份与视图模式，否则从首项开始。
        bool missingTarget = false;
        targetIdx = TakeRestoredIndex(missingTarget);
        gridFocus_ = targetIdx;
        adoptTarget(targetIdx, true);
        if (missingTarget) ShowToast(L"上次的图片已不在文件夹中，已定位到相邻图片");
        if (gridMode_) ApplyRestoredGridLayout();
        return;
    }

    if (!found) {
        adoptTarget(targetIdx, true);
        ShowToast(wasComplete ? L"当前图片已被移除，已定位到相邻图片" : L"原图片已不在文件夹中，已定位到相邻图片");
        return;
    }

    if (!oldSelSame) {
        // 同一路径内容被替换：旧纹理与缓存失效，重新解码。
        adoptTarget(targetIdx, oldHasFrame);
        return;
    }

    if (targetMoved) {
        // 扫描期间缓存的方向键把选择移动到了另一张：保留原目标为上一张，直到新目标帧到达。
        selectedIndex_ = targetIdx;
        errorContext_ = ErrorContext::None;
        if (oldError) {
            presentedIsError_ = false;
            errorContext_ = ErrorContext::None;
            presentedIndex_ = hasCurrentFrame_ && preservedPresented >= 0 ? preservedPresented : -1;
        } else if (oldHasFrame && preservedPresented >= 0) {
            presentedIndex_ = preservedPresented;
        }
        RefreshListWidgets();
        BeginSelection(entries_[static_cast<std::size_t>(targetIdx)], targetIdx);
        UpdateAllUi();
        return;
    }

    // 当前选中的文件版本未变化。
    selectedIndex_ = resolved;
    emptyKind_ = EmptyKind::None;
    if (oldError) {
        presentedIndex_ = resolved;
        presentedIsError_ = true;
        RefreshListWidgets();
        UpdateInfoPanel();
        UpdateAllUi();
        return;
    }
    if (oldHasFrame) {
        if (preservedPresented < 0) {
            adoptTarget(resolved, true);
            return;
        }
        presentedIndex_ = preservedPresented;
        RefreshListWidgets();
        UpdateAllUi();
        return;
    }
    if (oldLoading) {
        presentedIndex_ = -1;
        RefreshListWidgets();
        UpdateAllUi();
        return;
    }
    adoptTarget(resolved, true);
}

// ============================================================ 选择与解码

const shijing::FileEntry* MainWindow::SelectedEntry() const {
    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(entries_.size())) return nullptr;
    return &entries_[static_cast<std::size_t>(selectedIndex_)];
}

const shijing::FileEntry* MainWindow::DisplayedEntry() const {
    if (presentedIndex_ < 0 || presentedIndex_ >= static_cast<int>(entries_.size())) return nullptr;
    if (!hasCurrentFrame_ && !presentedIsError_) return nullptr;
    return &entries_[static_cast<std::size_t>(presentedIndex_)];
}

void MainWindow::SelectIndex(int index, bool userInitiated) {
    (void)userInitiated;
    if (index < 0 || index >= static_cast<int>(entries_.size())) return;
    if (index == selectedIndex_ && !presentedIsError_ && (hasCurrentFrame_ || loadingTarget_)) return;
    NoteUserActivity();
    selectedIndex_ = index;
    gridFocus_ = index;
    RefreshListWidgets();
    BeginSelection(entries_[static_cast<std::size_t>(index)], index);
    UpdateAllUi();
}

void MainWindow::StepNavigation(shijing::NavKey key, bool fromKey) {
    (void)fromKey;
    if (gridMode_) {
        MoveGridFocus(key, false);
        return;
    }
    if (!entriesComplete_) {
        deferred_.queue(key);
        return;
    }
    if (entries_.empty()) return;
    const int next = shijing::applyNavigation(selectedIndex_, static_cast<int>(entries_.size()), key);
    if (next < 0 || next == selectedIndex_) {
        if (!gridMode_ && !QuickLook()) {
            const int dir = (key == shijing::NavKey::Next || key == shijing::NavKey::Last) ? 1 : -1;
            StartEdgeBounce(dir);
        }
        return;
    }
    if (!gridMode_) pendingFlipDirection_ = next > selectedIndex_ ? 1 : -1;
    SelectIndex(next, true);
}

std::pair<std::uint32_t, std::uint32_t> MainWindow::FitTargetDims() const {
    if (canvasMetricsValid_ && canvasPhysicalW_ >= 64.0 && canvasPhysicalH_ >= 64.0) {
        return { static_cast<std::uint32_t>(std::min(16384.0, std::ceil(canvasPhysicalW_))),
                 static_cast<std::uint32_t>(std::min(16384.0, std::ceil(canvasPhysicalH_))) };
    }
    return { 1800u, 1200u };
}

void MainWindow::CancelFrameJobs() {
    if (fitJobId_) { decode_.cancel(fitJobId_); fitJobId_ = 0; }
    if (detailJobId_) { decode_.cancel(detailJobId_); detailJobId_ = 0; }
}

void MainWindow::CancelPrefetchJobs() {
    for (auto id : prefetchJobIds_) decode_.cancel(id);
    // 每个预读任务在 jobId->bytes 中只登记一次；取消/新目录/关闭时在此统一释放。
    for (const auto& entry : prefetchJobBytes_) prefetchBudget_.release(entry.second);
    prefetchJobBytes_.clear();
    prefetchJobIds_.clear();
    prefetchInFlight_.clear();
}

bool MainWindow::ReleasePrefetchReservation(std::uint64_t jobId) {
    const auto it = prefetchJobBytes_.find(jobId);
    if (it == prefetchJobBytes_.end()) return false;
    prefetchBudget_.release(it->second);
    prefetchJobBytes_.erase(it);
    prefetchJobIds_.erase(std::remove(prefetchJobIds_.begin(), prefetchJobIds_.end(), jobId), prefetchJobIds_.end());
    return true;
}

std::string MainWindow::MakeCacheKey(const shijing::FileEntry& entry, shijing::DecodeQuality quality,
                                    std::uint32_t tw, std::uint32_t th, std::uint32_t frameIndex) const {
    // 与磁盘缩略图键共用稳定字段（文件身份/相对路径/大小/修改时间/目标尺寸），再附加质量；
    // 不含绝对路径，移动目录后仍可命中。
    std::string key = shijing::cache::makeThumbnailKey(entry, tw, th);
    key += "|q";
    key += std::to_string(static_cast<int>(quality));
    // 动画帧维度：frameIndex=0 时不追加，保持旧调用/旧键兼容；非 0 帧追加 "|fN"。
    if (frameIndex != 0) {
        key += "|f";
        key += std::to_string(frameIndex);
    }
    return key;
}

std::shared_ptr<shijing::DecodedFrame> MainWindow::CacheGet(const std::string& key) {
    return frameCache_.get(key);
}

void MainWindow::CachePut(const std::string& key, std::shared_ptr<shijing::DecodedFrame> frame) {
    frameCache_.put(key, std::move(frame));
}

void MainWindow::CacheClear() {
    frameCache_.clear();
}

void MainWindow::BeginSelection(const shijing::FileEntry& entry, int index) {
    debugLog(L"BeginSelection " + entry.name);
    if (closed_ || entries_.empty()) return;
    NoteUserActivity();
    selectedIndex_ = index;
    currentFrameCacheKey_.clear();
    if (presentedIsError_) {
        presentedIsError_ = false;
        errorContext_ = ErrorContext::None;
        presentedIndex_ = -1;
        emptyKind_ = EmptyKind::None;
    }
    CancelFrameJobs();
    CancelPrefetchJobs();
    ResetAnimationState();
    loadingDetail_ = false;
    detailFailed_ = false;
    refreshingFit_ = false;
    loadingTarget_ = true;
    loadingBeganAtMs_ = steadyMs();
    loadingChipForced_ = false;
    if (loadingDelayTimer_) {
        loadingDelayTimer_.Stop();
        loadingDelayTimer_.Interval(std::chrono::milliseconds(120));
        loadingDelayTimer_.Start();
    }
    requestStartMs_ = steadyMs();
    lastPresentLatencyMs_ = -1.0;
    lastPresentCacheHit_ = false;
    frameIsNative_ = false;
    emptyKind_ = EmptyKind::None;

    const shijing::Ticket ticket{ activeFolderSession_, ++selectionSerial_, static_cast<std::uint64_t>(entry.revision.changeGen), ++viewSerial_ };
    desiredTicket_ = ticket;
    gate_.select(ticket);

    const auto dims = FitTargetDims();
    const std::string cacheKey = MakeCacheKey(entry, shijing::DecodeQuality::Fit, dims.first, dims.second);
    UpdateAllUi();
    PrefetchNeighbors(index, dims.first, dims.second);

    if (auto cached = CacheGet(cacheKey)) {
        if (gate_.accept(ticket, shijing::DecodeQuality::Fit)) {
            if (PresentFrame(cached, ticket, shijing::DecodeQuality::Fit, true, steadyMs())) {
                currentFrameCacheKey_ = cacheKey;
                return;
            }
        }
    }
    if (loadingTarget_) {
        shijing::imaging::DecodeOptions opts;
        opts.path = entry.path;
        opts.quality = shijing::DecodeQuality::Fit;
        opts.targetWidth = dims.first;
        opts.targetHeight = dims.second;
        auto weak = get_weak();
        auto queue = dispatcher_;
        fitJobId_ = decode_.submit(shijing::app::DecodePriority::Interactive, std::move(opts),
            [weak, queue, ticket, cacheKey](const shijing::imaging::DecodeOutcome& outcome) {
                auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
                queue.TryEnqueue([weak, ticket, cacheKey, shared]() {
                    if (auto self = weak.get()) self->OnFitResult(ticket, std::move(*shared), cacheKey, false);
                });
            });
    }
    UpdateLoadingChip();
}

void MainWindow::PrefetchNeighbors(int centerIndex, std::uint32_t tw, std::uint32_t th) {
    if (entries_.size() < 2) return;
    const int n = static_cast<int>(entries_.size());
    for (int delta : { 1, -1 }) {
        const int idx = centerIndex + delta;
        if (idx < 0 || idx >= n) continue;
        const auto& entry = entries_[static_cast<std::size_t>(idx)];
        const std::string key = MakeCacheKey(entry, shijing::DecodeQuality::Fit, tw, th);
        if (frameCache_.get(key) != nullptr) continue;
        if (prefetchInFlight_.find(key) != prefetchInFlight_.end()) continue;
        const std::uint64_t estimate = static_cast<std::uint64_t>(tw) * static_cast<std::uint64_t>(th) * 4ULL;
        if (!prefetchBudget_.tryReserve(estimate)) continue; // 预算满：跳过这一邻居，不阻塞交互解码
        auto idHolder = std::make_shared<std::atomic<std::uint64_t>>(0);
        prefetchInFlight_.insert(key);
        shijing::imaging::DecodeOptions opts;
        opts.path = entry.path;
        opts.quality = shijing::DecodeQuality::Fit;
        opts.targetWidth = tw;
        opts.targetHeight = th;
        auto weak = get_weak();
        auto queue = dispatcher_;
        const auto session = activeFolderSession_;
        std::uint64_t id = 0;
        try {
            id = decode_.submit(shijing::app::DecodePriority::Prefetch, std::move(opts),
            [weak, queue, session, key, idHolder](const shijing::imaging::DecodeOutcome& outcome) {
                auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
                queue.TryEnqueue([weak, session, key, shared, idHolder]() {
                    if (auto self = weak.get()) {
                        self->OnPrefetchResult(session, key, idHolder->load(std::memory_order_acquire), *shared);
                    }
                });
            });
        } catch (...) {
            prefetchInFlight_.erase(key);
            prefetchBudget_.release(estimate);
            throw;
        }
        // submit 返回后 UI 线程才会处理排队的完成回调，因此 holder 在 OnPrefetchResult 前已写入。
        idHolder->store(id, std::memory_order_release);
        prefetchJobIds_.push_back(id);
        prefetchJobBytes_[id] = estimate;
    }
}

void MainWindow::OnPrefetchResult(std::uint64_t session, const std::string& cacheKey, std::uint64_t jobId, const shijing::imaging::DecodeOutcome& outcome) {
    // 只有本次登记仍存在才释放/处理；取消或新目录已经整体释放过时不会双释放。
    if (!ReleasePrefetchReservation(jobId)) return;
    prefetchInFlight_.erase(cacheKey);
    if (closed_ || session != activeFolderSession_) return;
    if (!outcome.ok) return;
    auto frame = std::make_shared<shijing::DecodedFrame>(outcome.frame);
    if (frame->meta.sourceWidth == 0) frame->meta.sourceWidth = frame->meta.width;
    if (frame->meta.sourceHeight == 0) frame->meta.sourceHeight = frame->meta.height;
    CachePut(cacheKey, std::move(frame));
}

void MainWindow::OnFitResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::string& cacheKey, bool cacheHit) {
    debugLog(L"OnFitResult ok=" + std::to_wstring(outcome.ok ? 1 : 0));
    (void)cacheHit;
    if (closed_) return;
    if (!gate_.wanted() || !(*gate_.wanted() == ticket)) return;
    if (fitJobId_ && outcome.ok) fitJobId_ = 0;
    if (!outcome.ok) {
        if (outcome.error.message.find(L"取消") != std::wstring::npos) return;
        HandleFitFailure(outcome.error);
        return;
    }
    auto frame = std::make_shared<shijing::DecodedFrame>(std::move(outcome.frame));
    if (frame->meta.sourceWidth == 0) frame->meta.sourceWidth = frame->meta.width;
    if (frame->meta.sourceHeight == 0) frame->meta.sourceHeight = frame->meta.height;
    CachePut(cacheKey, frame);
    if (!gate_.accept(ticket, shijing::DecodeQuality::Fit)) return;
    if (PresentFrame(frame, ticket, shijing::DecodeQuality::Fit, false, steadyMs())) {
        currentFrameCacheKey_ = cacheKey;
    } else {
        if (closed_) return;
        if (!hasCurrentFrame_) {
            shijing::ViewerError err;
            err.code = shijing::ViewerError::Code::Unknown;
            err.title = L"无法显示这张图片";
            err.message = L"图像已解码，但呈现到画布失败。";
            HandleFitFailure(err);
        }
    }
}

void MainWindow::OnDetailResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::string& cacheKey) {
    if (closed_) return;
    if (!gate_.wanted() || !(*gate_.wanted() == ticket)) return;
    detailJobId_ = 0;
    if (!outcome.ok) {
        if (outcome.error.message.find(L"取消") != std::wstring::npos) return;
        if (!hasCurrentFrame_ || presentedIndex_ != selectedIndex_) return;
        loadingDetail_ = false;
        detailFailed_ = true;
        UpdateLoadingChip();
        UpdateInfoPanel();
        return;
    }
    auto frame = std::make_shared<shijing::DecodedFrame>(std::move(outcome.frame));
    if (frame->meta.sourceWidth == 0) frame->meta.sourceWidth = frame->meta.width;
    if (frame->meta.sourceHeight == 0) frame->meta.sourceHeight = frame->meta.height;
    if (frame->pixels.size() <= 24u * 1024u * 1024u) CachePut(cacheKey, frame);
    if (gate_.accept(ticket, shijing::DecodeQuality::Detail)) {
        if (PresentFrame(frame, ticket, shijing::DecodeQuality::Detail, false, steadyMs())) {
            currentFrameCacheKey_ = cacheKey;
        }
    }
}

bool MainWindow::CanInteractWithFrame() const {
    return !closed_ && !gridMode_ && !rendererFailed_ && hasCurrentFrame_ && !loadingTarget_ && presentedIndex_ == selectedIndex_;
}

bool MainWindow::NeedsDetailNow() const {
    if (!CanInteractWithFrame() || frameIsNative_ || !hasCurrentFrame_ || loadingTarget_) return false;
    if (viewport_.fitMode()) return false;
    const double fit = viewport_.fitFactor();
    return fit > 0.0 && viewport_.scale() > fit * 1.02;
}

void MainWindow::EnsureDetailIfNeeded() {
    if (animated_) {
        // 动画不走静图 Detail 路径：暂停态缩放时按 Detail 重取当前动画帧，播放中由下一帧按需选质量。
        if (animationLoaded_ && !animationPlaying_ && !animInFlight_ && hasCurrentFrame_ && NeedsDetailNow() &&
            gate_.shownQuality() < static_cast<int>(shijing::DecodeQuality::Detail)) {
            RequestAnimationFrame(animationFrame_);
        }
        return;
    }
    if (!NeedsDetailNow()) return;
    if (loadingDetail_ || gate_.shownQuality() >= static_cast<int>(shijing::DecodeQuality::Detail)) return;
    if (gate_.shownQuality() < 0) return;
    RequestDetail();
}

void MainWindow::RequestDetail() {
    if (animated_) return; // 动画帧由 RequestAnimationFrame 选择 Fit/Detail 质量
    if (closed_ || loadingDetail_ || !hasCurrentFrame_ || presentedIndex_ != selectedIndex_ || loadingTarget_) return;
    const shijing::FileEntry* entry = SelectedEntry();
    if (!entry) return;
    if (presentedIndex_ != selectedIndex_ || loadingTarget_) return;
    if (rendererFailed_ || frameIsNative_) return;
    if (!gate_.wanted() || !(*gate_.wanted() == desiredTicket_)) return;
    if (gate_.shownQuality() >= static_cast<int>(shijing::DecodeQuality::Detail)) return;
    loadingDetail_ = true;
    detailFailed_ = false;
    shijing::imaging::DecodeOptions opts;
    opts.path = entry->path;
    opts.quality = shijing::DecodeQuality::Detail;
    opts.targetWidth = 0;
    opts.targetHeight = 0;
    // GPU 预算 128 MiB：Detail BGRA 单帧最多约 33.5M 像素；更大的图由解码器降级为 limitedPreview。
    opts.maxOutputPixels = shijing::cache::kGpuFrameCacheCapBytes / 4ULL;
    const shijing::Ticket ticket = desiredTicket_;
    const std::string key = MakeCacheKey(*entry, shijing::DecodeQuality::Detail, 0, 0);
    auto weak = get_weak();
    auto queue = dispatcher_;
    detailJobId_ = decode_.submit(shijing::app::DecodePriority::Interactive, std::move(opts),
        [weak, queue, ticket, key](const shijing::imaging::DecodeOutcome& outcome) {
            auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
            queue.TryEnqueue([weak, ticket, key, shared]() {
                if (auto self = weak.get()) self->OnDetailResult(ticket, std::move(*shared), key);
            });
        });
    UpdateLoadingChip();
    UpdateInfoPanel();
}

bool MainWindow::PresentFrame(const std::shared_ptr<shijing::DecodedFrame>& frame, const shijing::Ticket& ticket,
                              shijing::DecodeQuality quality, bool cacheHit, double startedAtMs) {
    (void)cacheHit; (void)startedAtMs;
    if (closed_ || !frame || frame->meta.width == 0 || frame->meta.height == 0) return false;
    if (!gate_.accept(ticket, quality)) return false;
    EnsureRenderer();
    const double sourceW = static_cast<double>(frame->meta.sourceWidth);
    const double sourceH = static_cast<double>(frame->meta.sourceHeight);
    const bool hadFrameForTarget = hasCurrentFrame_ && !presentedIsError_ && presentedIndex_ == selectedIndex_ &&
                                   viewport_.hasImage() && std::abs(viewport_.imageW() - sourceW) < 0.5 && std::abs(viewport_.imageH() - sourceH) < 0.5;
    const bool resetViewport = !hadFrameForTarget;
    if (resetViewport) {
        viewport_.setImage(sourceW, sourceH);
        viewport_.setViewport(canvasPhysicalW_ > 0.0 ? canvasPhysicalW_ : 1800.0, canvasPhysicalH_ > 0.0 ? canvasPhysicalH_ : 1200.0);
        viewport_.fit();
        if (defaultZoomSetting_ == L"actual") {
            viewport_.zoomTo(1.0, viewport_.viewportW() * 0.5, viewport_.viewportH() * 0.5);
        }
    }
    bool rendered = false;
    if (!rendererFailed_ && rendererAttached_ && renderer_.attached()) {
        if (renderer_.setFrame(*frame)) {
            rendered = true;
            if (!gridMode_) {
                renderer_.setView(BuildRenderView());
                rendered = renderer_.render();
            }
            if (!rendered) {
                rendererFailed_ = true;
                rendererError_ = renderer_.lastError();
                swapPanel_.Visibility(Visibility::Collapsed);
            }
        }
    }
    if (!rendered) {
        if (!PresentInFallback(frame)) return false;
        if (!rendererFailed_) {
            rendererFailed_ = true;
            ShowToast(L"画布设备不可用，已切换到兼容显示");
        }
    }

    gate_.commit(ticket, quality);
    if (processToFirstFrameMs_ < 0.0) processToFirstFrameMs_ = static_cast<double>(processUptimeMs());
    const bool newTargetPresented = loadingTarget_;
    if (newTargetPresented && requestStartMs_ > 0.0) {
        lastPresentLatencyMs_ = std::max(0.0, steadyMs() - requestStartMs_);
        lastPresentCacheHit_ = cacheHit;
        requestStartMs_ = 0.0;
        if (firstFrameAtMs_ < 0.0) firstFrameAtMs_ = steadyMs();
    }
    hasCurrentFrame_ = true;
    presentedIsError_ = false;
    errorContext_ = ErrorContext::None;
    emptyKind_ = EmptyKind::None;
    presentedIndex_ = selectedIndex_;
    loadingTarget_ = false;
    loadingChipForced_ = false;
    loadingChipForced_ = false;
    refreshingFit_ = false;
    frameIsNative_ = frame->meta.width >= frame->meta.sourceWidth && frame->meta.height >= frame->meta.sourceHeight;
    // 动画：首帧解码成功（含缓存命中）后记录动画状态并在后台探测完整信息；不阻塞首帧/UI。
    if (frame->meta.animated && frame->meta.frameCount > 1 && !gridMode_) {
        if (!animated_ && !animProbePending_) animated_ = true;
        if (frame->meta.frameIndex != shijing::imaging::kDefaultImageFrame) animationFrame_ = frame->meta.frameIndex;
        if (!animationLoaded_ && !animProbePending_) {
            if (const auto* se = SelectedEntry()) {
                animProbePending_ = true;
                StartAnimationProbe(selectionSerial_, activeFolderSession_, se->path);
            }
        }
    }
    if (quality == shijing::DecodeQuality::Detail) {
        loadingDetail_ = false;
        detailFailed_ = false;
    }
    debugLog(L"PresentFrame: rendered, before UpdateAllUi");
    UpdateAllUi();
    debugLog(L"PresentFrame: after UpdateAllUi");
    if (quality == shijing::DecodeQuality::Fit && !frameIsNative_) {
        if (NeedsDetailNow()) EnsureDetailIfNeeded();
    } else if (quality == shijing::DecodeQuality::Fit && frameIsNative_) {
        loadingDetail_ = false;
        detailFailed_ = false;
    }
    if (quality == shijing::DecodeQuality::Fit && canvasMetricsValid_ && !loadingDetail_ && !NeedsDetailNow() &&
        !(frame->meta.animated && frame->meta.frameCount > 1)) {
        const auto dims = FitTargetDims();
        PrefetchNeighbors(selectedIndex_, dims.first, dims.second);
    }
    UpdateLoadingChip();
    UpdateInfoPanel();
    if (newTargetPresented) {
        if (postPresentTimer_) { postPresentTimer_.Stop(); postPresentTimer_.Start(); }
        if (transitionActive_ && transitionOpening_ && presentedIndex_ == transitionIndex_) {
            transitionFrameReady_ = true;
            MaybeCompleteOpenTransition();
        }
        if (pendingFlipDirection_ != 0 && !transitionActive_) {
            const int dir = pendingFlipDirection_;
            pendingFlipDirection_ = 0;
            StartFlipIn(dir);
        }
    }
    ScheduleAmbientTransition();
    // 动画帧呈现不逐帧重置进度定时器：进度由切图/网格/关闭等时机保存；静态图保持原行为。
    if (!(frame->meta.animated && frame->meta.frameCount > 1)) {
        NextOperationMs();
        OnProgressDebounce();
    }
    return true;
}

void MainWindow::HandleFitFailure(const shijing::ViewerError& errorRaw) {
    if (closed_) return;
    shijing::ViewerError error = errorRaw;
    if (error.title.empty()) error.title = L"无法打开这张图片";
    fitJobId_ = 0;
    CancelPrefetchJobs();
    ResetAnimationState();
    currentFrameCacheKey_.clear();
    renderer_.clearFrame();
    fallbackImage_.Source(nullptr);
    fallbackSource_ = nullptr;
    fallbackImage_.Visibility(Visibility::Collapsed);
    hasCurrentFrame_ = false;
    frameIsNative_ = false;
    presentedIsError_ = true;
    presentedIndex_ = selectedIndex_;
    loadingTarget_ = false;
    loadingDetail_ = false;
    detailFailed_ = false;
    refreshingFit_ = false;
    emptyKind_ = EmptyKind::None;
    currentError_ = error;
    ShowFileError(error);
    UpdateAllUi();
    if (transitionActive_ && transitionOpening_) {
        transitionFrameReady_ = true;
        MaybeCompleteOpenTransition();
    }
}

void MainWindow::OnResizeDebounce() {
    if (closed_ || gridMode_ || !hasCurrentFrame_ || loadingTarget_ || rendererFailed_) return;
    if (presentedIndex_ != selectedIndex_ || selectedIndex_ < 0) return;
    const shijing::FileEntry* entry = SelectedEntry();
    if (!entry) return;
    if (animated_ && animationLoaded_) {
        // 动画：播放中由下一帧按新尺寸取 Fit/Detail；暂停态按当前帧重新解码。
        if (!animationPlaying_ && !animInFlight_) RequestAnimationFrame(animationFrame_);
        return;
    }
    EnsureDetailIfNeeded();
    if (!viewport_.fitMode() || refreshingFit_ || !renderer_.hasFrame()) {
        if (!refreshingFit_ && viewport_.fitMode()) {
            const auto dims = FitTargetDims();
            PrefetchNeighbors(selectedIndex_, dims.first, dims.second);
        }
        return;
    }
    const auto& meta = renderer_.frame().meta;
    const double reqW = std::min<double>(meta.sourceWidth, std::max(1.0, std::ceil(canvasPhysicalW_)));
    const double reqH = std::min<double>(meta.sourceHeight, std::max(1.0, std::ceil(canvasPhysicalH_)));
    if (meta.width + 1.0 >= reqW && meta.height + 1.0 >= reqH) {
        const auto dims = FitTargetDims();
        PrefetchNeighbors(selectedIndex_, dims.first, dims.second);
        return;
    }
    CancelPrefetchJobs();
    if (detailJobId_) { decode_.cancel(detailJobId_); detailJobId_ = 0; }
    loadingDetail_ = false;
    detailFailed_ = false;
    refreshingFit_ = true;
    viewSerial_++;
    desiredTicket_.view = viewSerial_;
    gate_.select(desiredTicket_);
    const auto dims = FitTargetDims();
    const std::string cacheKey = MakeCacheKey(*entry, shijing::DecodeQuality::Fit, dims.first, dims.second);
    UpdateLoadingChip();
    if (auto cached = CacheGet(cacheKey)) {
        if (gate_.accept(desiredTicket_, shijing::DecodeQuality::Fit)) {
            if (PresentFrame(cached, desiredTicket_, shijing::DecodeQuality::Fit, true, steadyMs())) {
                currentFrameCacheKey_ = cacheKey;
                return;
            }
        }
    }
    if (!refreshingFit_) return;
    shijing::imaging::DecodeOptions opts;
    opts.path = entry->path;
    opts.quality = shijing::DecodeQuality::Fit;
    opts.targetWidth = dims.first;
    opts.targetHeight = dims.second;
    const shijing::Ticket ticket = desiredTicket_;
    auto weak = get_weak();
    auto queue = dispatcher_;
    fitJobId_ = decode_.submit(shijing::app::DecodePriority::Interactive, std::move(opts),
        [weak, queue, ticket, cacheKey](const shijing::imaging::DecodeOutcome& outcome) {
            auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
            queue.TryEnqueue([weak, ticket, cacheKey, shared]() {
                if (auto self = weak.get()) self->OnFitResult(ticket, std::move(*shared), cacheKey, false);
            });
        });
}

void MainWindow::OnProgressDebounce() {
    if (progressTimer_) {
        progressTimer_.Stop();
        progressTimer_.Start();
    } else {
        SaveProgressNow();
    }
}

// ============================================================ 空闲降内存

void MainWindow::NoteUserActivity() {
    lastInputActivityMs_ = steadyMs();
}

void MainWindow::OnIdleTick() {
    if (closed_) return;
    // 网格滚轮/滚动条没有回调到 MainWindow：用偏移变化作为用户活动，避免滚动中误裁剪。
    const double gridOffset = grid_.verticalOffset();
    if (std::abs(gridOffset - lastObservedGridOffset_) > 0.5) {
        lastObservedGridOffset_ = gridOffset;
        NoteUserActivity();
    }
    RefreshDiskCacheStatsLabel(); // 设置对话框打开时实时刷新磁盘占用
    if (!loaded_ || closed_) return;
    const double now = steadyMs();
    if (lastInputActivityMs_ <= 0.0) { lastInputActivityMs_ = now; return; }
    if (idleDelayMs_ < 0.0) return;
    if (now - lastInputActivityMs_ < idleDelayMs_) return;
    if (lastIdleTrimAtMs_ >= lastInputActivityMs_) return; // 本次空闲周期已裁剪，等下一次用户活动
    PerformIdleTrim();
}

void MainWindow::PerformIdleTrim() {
    if (closed_) return;
    const double now = steadyMs();
    CancelPrefetchJobs(); // 取消未完成预读并释放在途预算
    const bool hasFrame = hasCurrentFrame_ && renderer_.hasFrame();
    const std::uint64_t keepBytes = hasFrame ? static_cast<std::uint64_t>(renderer_.frame().pixels.size()) : 0;
    if (hasFrame && !currentFrameCacheKey_.empty()) {
        frameCache_.trimTo(keepBytes, currentFrameCacheKey_); // 保留当前帧
    } else {
        frameCache_.trimTo(keepBytes);
    }
    // 仅清内存缩略图映射；可视 Image 仍持有引用，渲染帧不清。
    thumbSources_.clear();
    thumbLru_.clear();
    (void)SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    ++idleTrimCount_;
    lastIdleTrimAtMs_ = now;
}

// ============================================================ 缩略图

void MainWindow::RequestThumbnail(const shijing::FileEntry& entry, std::uint32_t tw, std::uint32_t th, ThumbnailCallback callback) {
    if (closed_ || !callback) return;
    std::wstring key = L"thumb|";
    key += entry.path; key += L"|"; key += entry.revision.identityKey;
    key += L"|"; key += std::to_wstring(entry.revision.modifiedMs);
    key += L"|"; key += std::to_wstring(entry.revision.size);
    key += L"|"; key += std::to_wstring(tw) + L"x" + std::to_wstring(th);
    auto it = thumbSources_.find(key);
    if (it != thumbSources_.end()) {
        thumbLru_.remove(key);
        thumbLru_.push_front(key);
        auto aspectIt = thumbAspects_.find(key);
        const double aspect = aspectIt != thumbAspects_.end() ? aspectIt->second : 1.5;
        callback(it->second.try_as<SoftwareBitmapSource>(), aspect);
        return;
    }
    auto pit = thumbPending_.find(key);
    if (pit != thumbPending_.end()) {
        pit->second.callbacks.push_back(std::move(callback));
        return;
    }
    // 磁盘缓存键与内存键独立：内存键沿用旧语义，磁盘键用稳定 128-bit 哈希（目标尺寸/文件版本）。
    const std::shared_ptr<shijing::cache::DiskThumbnailCache> diskCache = thumbDiskCache_;
    const std::string diskKey = diskCache ? shijing::cache::makeThumbnailKey(entry, tw, th) : std::string{};
    if (diskCache && diskCache->enabled()) {
        shijing::DecodedFrame cachedFrame;
        if (diskCache->get(diskKey, cachedFrame)) {
            SoftwareBitmapSource cachedSource{ nullptr };
            try { cachedSource = MakeSoftwareBitmapSource(cachedFrame).try_as<SoftwareBitmapSource>(); } catch (...) { cachedSource = nullptr; }
            if (cachedSource) {
                thumbSources_.insert_or_assign(key, cachedSource);
                const double aspect = cachedFrame.meta.height > 0
                    ? static_cast<double>(cachedFrame.meta.width) / static_cast<double>(cachedFrame.meta.height) : 1.5;
                thumbAspects_.insert_or_assign(key, aspect);
                thumbLru_.remove(key);
                thumbLru_.push_front(key);
                TrimThumbnailCache();
                callback(cachedSource, aspect);
                return;
            }
            // 磁盘帧存在但无法构造位图源时继续走解码，不向调用方回调空源。
        }
    }
    auto& pending = thumbPending_[key];
    pending.callbacks.push_back(std::move(callback));
    shijing::imaging::DecodeOptions opts;
    opts.path = entry.path;
    opts.quality = shijing::DecodeQuality::Fit;
    opts.targetWidth = tw;
    opts.targetHeight = th;
    opts.maxOutputPixels = 4'000'000;
    auto weak = get_weak();
    auto queue = dispatcher_;
    decode_.submit(shijing::app::DecodePriority::Thumbnail, std::move(opts),
        [weak, queue, key, diskCache, diskKey](const shijing::imaging::DecodeOutcome& outcome) {
            auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
            // 在解码工作线程落盘（含 Flush），避免 UI 线程写盘；捕获 shared_ptr 防止窗口关闭竞态。
            if (shared->ok && diskCache && diskCache->enabled()) {
                (void)diskCache->put(diskKey, shared->frame);
            }
            queue.TryEnqueue([weak, key, shared]() {
                auto self = weak.get();
                if (!self) return;
                auto pit = self->thumbPending_.find(key);
                if (pit == self->thumbPending_.end()) return;
                auto callbacks = std::move(pit->second.callbacks);
                self->thumbPending_.erase(pit);
                SoftwareBitmapSource src{ nullptr };
                double aspect = 1.5;
                if (shared->ok) {
                    try { src = self->MakeSoftwareBitmapSource(shared->frame).try_as<SoftwareBitmapSource>(); } catch (...) { src = nullptr; }
                    if (shared->frame.meta.height > 0) {
                        aspect = static_cast<double>(shared->frame.meta.width) / static_cast<double>(shared->frame.meta.height);
                    }
                }
                if (src) {
                    self->thumbSources_.insert_or_assign(key, src);
                    self->thumbAspects_.insert_or_assign(key, aspect);
                    self->thumbLru_.remove(key);
                    self->thumbLru_.push_front(key);
                    self->TrimThumbnailCache();
                }
                for (auto& cb : callbacks) {
                    try { cb(src, aspect); } catch (...) {}
                }
            });
        });
}

void MainWindow::TrimThumbnailCache() {
    while (thumbLru_.size() > kThumbCacheMax) {
        const auto key = thumbLru_.back();
        thumbLru_.pop_back();
        thumbSources_.erase(key);
        thumbAspects_.erase(key);
    }
}

ImageSource MainWindow::MakeSoftwareBitmapSource(const shijing::DecodedFrame& frame) {
    if (frame.meta.width == 0 || frame.meta.height == 0 || frame.pixels.empty()) return nullptr;
    using namespace winrt::Windows::Graphics::Imaging;
    using namespace winrt::Windows::Security::Cryptography;
    const std::size_t needed = static_cast<std::size_t>(frame.stride) * frame.meta.height;
    if (frame.pixels.size() < needed) return nullptr;
    const auto buffer = CryptographicBuffer::CreateFromByteArray(winrt::array_view<const std::uint8_t>(frame.pixels.data(), frame.pixels.data() + needed));
    SoftwareBitmap bmp = SoftwareBitmap::CreateCopyFromBuffer(buffer, BitmapPixelFormat::Bgra8,
        static_cast<std::int32_t>(frame.meta.width), static_cast<std::int32_t>(frame.meta.height), BitmapAlphaMode::Premultiplied);
    SoftwareBitmapSource source;
    source.SetBitmapAsync(bmp);
    return source;
}

// ============================================================ 状态刷新

void MainWindow::UpdateAllUi() {
    debugLog(L"UpdateAllUi enter");
    UpdateHeader();
    UpdateNavUi();
    UpdateZoomUi();
    UpdateInfoPanel();
    debugLog(L"UpdateAllUi: header/nav/zoom/info done");
    UpdateModeButtons();
    UpdateAnimationUi();
    UpdateLoadingChip();
    UpdateEmptyState();
    UpdateCanvasVisibility();
    UpdateViewerCenterInfo();
    if (!gridMode_ || infoVisible_) SchedulePhotoMetadata();
}

void MainWindow::UpdateHeader() {
    if (!folderLabel_) return;
    const shijing::FileEntry* shown = DisplayedEntry();
    std::wstring folderText, fileText, folderTip, fileTip;
    if (shown) {
        const std::wstring dir = currentDir_.empty() ? directoryOf(shown->path) : currentDir_;
        folderText = fileNameOf(dir);
        if (folderText.empty()) folderText = dir;
        fileText = shown->name;
        folderTip = dir;
        fileTip = shown->path;
    } else if (loadingTarget_ && !entries_.empty()) {
        const shijing::FileEntry* target = SelectedEntry();
        if (target) {
            const std::wstring dir = currentDir_.empty() ? directoryOf(target->path) : currentDir_;
            folderText = fileNameOf(dir);
            fileText = target->name;
            folderTip = dir;
            fileTip = target->path;
        }
    } else if (!currentDir_.empty()) {
        folderText = fileNameOf(currentDir_);
        if (folderText.empty()) folderText = currentDir_;
        folderTip = currentDir_;
        if (!entriesComplete_) fileText = L"正在读取文件夹…";
    }
    folderLabel_.Text(hstring(folderText));
    if (fileLabel_) fileLabel_.Text(hstring(fileText));
    ToolTipService::SetToolTip(folderLabel_, box_value(hstring(folderTip)));
    if (fileLabel_) ToolTipService::SetToolTip(fileLabel_, box_value(hstring(fileTip)));
    if (shown) Title(hstring(L"拾景 — " + shown->name));
    else Title(L"拾景");
    if (errorContext_ == ErrorContext::File && !errorFilePath_.empty()) {
        errorFile_.Text(hstring(fileNameOf(errorFilePath_)));
    } else if (errorContext_ == ErrorContext::Folder) {
        errorFile_.Text(hstring(currentDir_));
    }
}

void MainWindow::UpdateNavUi() {
    if (!indexLabel_ || !prevBtn_ || !nextBtn_) return;
    const int n = static_cast<int>(entries_.size());
    const bool haveList = entriesComplete_ && n > 0;
    const bool canPrev = haveList && selectedIndex_ > 0;
    const bool canNext = haveList && selectedIndex_ + 1 < n;
    prevBtn_.IsEnabled(canPrev);
    nextBtn_.IsEnabled(canNext);
    if (quickPrevBtn_) quickPrevBtn_.IsEnabled(canPrev);
    if (quickNextBtn_) quickNextBtn_.IsEnabled(canNext);

    std::wstring text;
    if (!entriesComplete_) {
        text = QuickLook() ? L"正在读取…" : L"正在读取文件夹…";
    } else if (n == 0) {
        text = L"0 / 0";
    } else {
        int shown = selectedIndex_;
        if (!presentedIsError_ && presentedIndex_ >= 0 && (hasCurrentFrame_ || loadingTarget_)) shown = presentedIndex_;
        if (shown < 0) shown = selectedIndex_;
        text = std::to_wstring(shown + 1) + L" / " + std::to_wstring(n);
    }
    if (indexLabel_.Text() != hstring(text)) indexLabel_.Text(hstring(text));
    if (quickIndexLabel_ && quickIndexLabel_.Text() != hstring(text)) quickIndexLabel_.Text(hstring(text));
    if (indexLabel_.Text() == hstring(L"正在读取文件夹…")) indexLabel_.FontSize(11.5);
    else indexLabel_.FontSize(12.5);

    std::wstring dims = L"";
    if (hasCurrentFrame_ && renderer_.hasFrame()) {
        const auto& m = renderer_.frame().meta;
        dims = std::to_wstring(m.sourceWidth) + L" × " + std::to_wstring(m.sourceHeight);
    }
    if (dimsLabel_ && dimsLabel_.Text() != hstring(dims)) dimsLabel_.Text(hstring(dims));
    if (const auto* shownEntry = SelectedEntry()) {
        setToolTip(folderLabel_, currentDir_.empty() ? directoryOf(shownEntry->path) : currentDir_);
        setToolTip(indexLabel_, L"当前图片 " + std::to_wstring(selectedIndex_ + 1) + L" / " + std::to_wstring(n));
    }
}

void MainWindow::UpdateZoomUi() {
    if (!zoomLabelBtn_) return;
    const bool can = CanInteractWithFrame();
    std::wstring label = L"适应";
    if (hasCurrentFrame_ && viewport_.hasImage() && !rendererFailed_) label = formatPercent(viewport_.scale());
    else if (rendererFailed_ && hasCurrentFrame_) label = L"适应";
    setTextButtonLabel(zoomLabelBtn_, label);
    if (quickZoomLabelBtn_) setTextButtonLabel(quickZoomLabelBtn_, label);
    if (zoomOutBtn_) zoomOutBtn_.IsEnabled(can);
    if (zoomInBtn_) zoomInBtn_.IsEnabled(can);
    if (zoomLabelBtn_) zoomLabelBtn_.IsEnabled(can);
    if (fitBtn_) fitBtn_.IsEnabled(can);
    if (quickZoomOutBtn_) quickZoomOutBtn_.IsEnabled(can);
    if (quickZoomInBtn_) quickZoomInBtn_.IsEnabled(can);
    if (quickZoomLabelBtn_) quickZoomLabelBtn_.IsEnabled(can);
    if (quickFitBtn_) quickFitBtn_.IsEnabled(can);
    const bool fitActive = can && viewport_.fitMode();
    if (fitBtn_) SetThemedRole(fitBtn_, fitActive ? L"bg:selected|fg:accent" : L"bg:transparent|fg:primary");
    if (quickFitBtn_) SetThemedRole(quickFitBtn_, fitActive ? L"bg:selected|fg:accent" : L"bg:transparent|fg:primary");
    if (fullscreenBtn_) {
        if (auto ic = fullscreenBtn_.Content().try_as<FontIcon>()) {
            ic.Glyph(fullscreen_ ? L"\uE73F" : L"\uE740");
        }
    }
    if (quickFullscreenBtn_) {
        if (auto ic = quickFullscreenBtn_.Content().try_as<FontIcon>()) {
            ic.Glyph(fullscreen_ ? L"\uE73F" : L"\uE740");
        }
    }
    if (zoomSlider_ && hasCurrentFrame_ && viewport_.hasImage() && !rendererFailed_) {
        UpdateZoomControls(viewport_.scale());
    }
}

void MainWindow::UpdateLoadingChip() {
    if (!loadingChip_) return;
    if (loadingRing_) loadingRing_.IsActive(false);
    ChipMode mode = ChipMode::Hidden;
    std::wstring text;
    if (loadingTarget_) {
        // 100ms 内不显示加载提示：很快完成的切图只呈现结果，不出现转圈闪烁。
        if (!loadingChipForced_ && steadyMs() - loadingBeganAtMs_ < 100.0) {
            loadingChip_.Visibility(Visibility::Collapsed);
            return;
        }
        loadingChipForced_ = true;
        const shijing::FileEntry* target = SelectedEntry();
        text = L"正在打开";
        if (target) text += L" " + target->name;
        text += L"…";
        mode = ChipMode::Spinner;
    } else if (loadingDetail_ && !detailFailed_) {
        text = L"正在加载细节…";
        mode = ChipMode::Spinner;
    } else if (detailFailed_ && hasCurrentFrame_) {
        text = L"细节图加载失败，当前为适屏预览";
        mode = ChipMode::DetailFailed;
    } else if (!entriesComplete_ && entries_.empty() && !currentDir_.empty() && errorContext_ == ErrorContext::None) {
        text = gridMode_ ? L"正在读取文件夹…" : L"正在读取文件夹…";
        mode = ChipMode::Spinner;
    }
    if (mode == ChipMode::Hidden) {
        loadingChip_.Visibility(Visibility::Collapsed);
        loadingChipForced_ = false;
        return;
    }
    loadingChip_.Visibility(Visibility::Visible);
    if (loadingText_.Text() != hstring(text)) loadingText_.Text(hstring(text));
    loadingRing_.Visibility(mode == ChipMode::Spinner ? Visibility::Visible : Visibility::Collapsed);
    loadingRing_.IsActive(mode == ChipMode::Spinner);
    chipRetryBtn_.Visibility(mode == ChipMode::DetailFailed ? Visibility::Visible : Visibility::Collapsed);
}

void MainWindow::SetEmptyKind(EmptyKind kind) {
    emptyKind_ = kind;
    UpdateEmptyState();
}

void MainWindow::UpdateEmptyState() {
    if (!emptyState_ || !emptyTitle_) return;
    switch (emptyKind_) {
        case EmptyKind::Initial:
            emptyTitle_.Text(L"拾景");
            emptyDesc_.Text(L"从一张照片开始");
            emptyOpenImageBtn_.Visibility(Visibility::Visible);
            emptyOpenFolderBtn_.Visibility(Visibility::Visible);
            emptyRelocateBtn_.Visibility(Visibility::Collapsed);
            emptyDropHint_.Text(L"打开本地图片或文件夹，也可以直接拖放到这里 · 原图只读");
            if (emptyRecentPanel_) RefreshEmptyRecentCovers();
            break;
        case EmptyKind::EmptyFolder:
            emptyTitle_.Text(L"这里还没有支持的图片");
            emptyDesc_.Text(L"把 JPG、JPEG 或 PNG 图片放进这个文件夹，或打开其他位置看看。");
            emptyOpenImageBtn_.Visibility(Visibility::Visible);
            emptyOpenFolderBtn_.Visibility(Visibility::Visible);
            emptyRelocateBtn_.Visibility(Visibility::Collapsed);
            emptyDropHint_.Text(hstring(currentDir_.empty() ? L"" : currentDir_));
            if (emptyRecentPanel_) emptyRecentPanel_.Visibility(Visibility::Collapsed);
            break;
        case EmptyKind::Offline:
            emptyTitle_.Text(L"上次浏览的文件夹暂时无法访问");
            emptyDesc_.Text(L"它可能位于已断开的移动硬盘或离线的网络位置。位置恢复后可以重试，原有收藏与进度仍会保留。");
            emptyOpenImageBtn_.Visibility(Visibility::Visible);
            emptyOpenFolderBtn_.Visibility(Visibility::Collapsed);
            emptyRelocateBtn_.Visibility(Visibility::Visible);
            emptyDropHint_.Text(hstring(currentDir_.empty() ? L"" : currentDir_));
            if (emptyRecentPanel_) emptyRecentPanel_.Visibility(Visibility::Collapsed);
            break;
        default:
            break;
    }
    UpdateCanvasVisibility();
}

void MainWindow::ShowInitialEmpty() {
    CancelFrameJobs();
    CancelPrefetchJobs();
    ResetAnimationState();
    entries_.clear();
    entriesComplete_ = true;
    selectedIndex_ = -1;
    presentedIndex_ = -1;
    presentedIsError_ = false;
    hasCurrentFrame_ = false;
    loadingTarget_ = false;
    loadingDetail_ = false;
    detailFailed_ = false;
    refreshingFit_ = false;
    errorContext_ = ErrorContext::None;
    emptyKind_ = EmptyKind::Initial;
    currentDir_.clear();
    currentFolderId_ = -1;
    folderVisitDone_ = false;
    restorePending_ = false;
    restoreHasSaved_ = false;
    restoreApplyOffset_ = false;
    gridMode_ = false;
    gridFocus_ = -1;
    sidebarOpen_ = false;
    sidebarWasOpenBeforeViewer_ = false;
    chromeVisible_ = true;
    openedFromGallery_ = false;
    RebuildSidebar();
    // 保留 gridMode_ 由上层恢复决定。
    if (renderer_.hasFrame()) renderer_.clearFrame();
    fallbackImage_.Source(nullptr);
    fallbackSource_ = nullptr;
    RefreshListWidgets();
    UpdateAllUi();
}

void MainWindow::ShowEmptyFolder() {
    ResetAnimationState();
    selectedIndex_ = -1;
    presentedIndex_ = -1;
    presentedIsError_ = false;
    hasCurrentFrame_ = false;
    loadingTarget_ = false;
    loadingDetail_ = false;
    detailFailed_ = false;
    errorContext_ = ErrorContext::None;
    emptyKind_ = EmptyKind::EmptyFolder;
    UpdateAllUi();
}

void MainWindow::SetErrorSecondary(const wchar_t* glyph, const std::wstring& text, bool visible) {
    if (!errorSecondaryBtn_) return;
    errorSecondaryBtn_.Visibility(visible ? Visibility::Visible : Visibility::Collapsed);
    if (visible) setButtonGlyphAndText(errorSecondaryBtn_, glyph, text);
}

void MainWindow::ShowFolderError(const shijing::ViewerError& error) {
    errorContext_ = ErrorContext::Folder;
    currentError_ = error;
    errorFilePath_ = currentDir_;
    emptyKind_ = EmptyKind::None;
    errorTitle_.Text(hstring(error.title.empty() ? L"无法访问文件夹" : error.title));
    errorFile_.Text(hstring(currentDir_));
    errorMessage_.Text(hstring(error.message.empty() ? L"请检查文件夹是否存在以及是否有访问权限。" : error.message));
    errorRetryBtn_.Visibility(Visibility::Visible);
    if (errorPrevBtn_) errorPrevBtn_.Visibility(Visibility::Collapsed);
    errorNextBtn_.Visibility(Visibility::Collapsed);
    SetErrorSecondary(L"\uE838", L"打开文件夹", true);
    SetThemedRole(errorIcon_, L"fg:danger");
}

void MainWindow::ShowFileError(const shijing::ViewerError& error) {
    errorContext_ = ErrorContext::File;
    currentError_ = error;
    if (const auto* e = SelectedEntry()) errorFilePath_ = e->path;
    emptyKind_ = EmptyKind::None;
    errorTitle_.Text(hstring(error.title.empty() ? L"无法打开这张图片" : error.title));
    errorFile_.Text(hstring(fileNameOf(errorFilePath_)));
    errorMessage_.Text(hstring(error.message.empty() ? L"文件可能已损坏，或当前账户没有读取权限。" : error.message));
    errorRetryBtn_.Visibility(Visibility::Visible);
    if (errorPrevBtn_) errorPrevBtn_.Visibility(selectedIndex_ > 0 ? Visibility::Visible : Visibility::Collapsed);
    const bool canNext = selectedIndex_ + 1 < static_cast<int>(entries_.size());
    errorNextBtn_.Visibility(canNext ? Visibility::Visible : Visibility::Collapsed);
    SetErrorSecondary(L"\uE8E5", L"打开图片", true);
    SetThemedRole(errorIcon_, L"fg:danger");
}

void MainWindow::HideEmptyAndError() {
    emptyKind_ = EmptyKind::None;
    errorContext_ = ErrorContext::None;
    UpdateCanvasVisibility();
}

void MainWindow::RetryDetail() {
    if (!hasCurrentFrame_ || detailFailed_ == false) return;
    detailFailed_ = false;
    RequestDetail();
    UpdateInfoPanel();
}

void MainWindow::HandleErrorRetry() {
    if (errorContext_ == ErrorContext::File) {
        if (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(entries_.size())) {
            errorContext_ = ErrorContext::None;
            presentedIsError_ = false;
            BeginSelection(entries_[static_cast<std::size_t>(selectedIndex_)], selectedIndex_);
            UpdateAllUi();
        }
    } else if (errorContext_ == ErrorContext::Folder) {
        OpenFolder(currentDir_, true);
    }
}

void MainWindow::HandleErrorNext() {
    if (errorContext_ != ErrorContext::File) return;
    if (selectedIndex_ + 1 < static_cast<int>(entries_.size())) SelectIndex(selectedIndex_ + 1, true);
}

void MainWindow::HandleErrorSecondary() {
    if (errorContext_ == ErrorContext::File) OpenImagePicker();
    else OpenFolderPicker();
}

bool MainWindow::SystemHighContrastOn() const {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
        return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
    return false;
}

// ============================================================ 动画播放（GIF / 动画 WebP / APNG）

void MainWindow::ResetAnimationState() {
    if (animTimer_) animTimer_.Stop();
    if (animJobId_) { decode_.cancel(animJobId_); animJobId_ = 0; }
    animInFlight_ = false;
    animInFlightFrame_ = 0;
    animProbePending_ = false;
    animated_ = false;
    animationLoaded_ = false;
    animInfo_ = shijing::imaging::AnimationInfo{};
    animationFrame_ = 0;
    animationPlaying_ = false;
    animationLoopsCompleted_ = 0;
    UpdateAnimationUi();
}

std::uint32_t MainWindow::AnimationFrameDurationMs() const {
    if (!animationLoaded_ || animInfo_.frameDurationsMs.empty()) return 100;
    const std::uint32_t idx = animationFrame_ < animInfo_.frameDurationsMs.size() ? animationFrame_ : 0;
    const std::uint32_t ms = animInfo_.frameDurationsMs[idx];
    return ms == 0 ? 100 : ms;
}

shijing::DecodeQuality MainWindow::AnimationFrameQuality() const {
    return NeedsDetailNow() ? shijing::DecodeQuality::Detail : shijing::DecodeQuality::Fit;
}

void MainWindow::UpdateAnimationUi() {
    const bool show = animated_ && animationLoaded_ && !gridMode_ && !closed_;
    auto apply = [this, show](const mxc::Button& button) {
        if (!button) return;
        button.Visibility(show ? Visibility::Visible : Visibility::Collapsed);
        button.IsEnabled(show && hasCurrentFrame_ && !loadingTarget_);
        if (auto ic = button.Content().try_as<FontIcon>()) {
            ic.Glyph(animationPlaying_ ? L"\uE769" : L"\uE768");
        }
        const std::wstring name = animationPlaying_ ? L"暂停动画" : L"播放动画";
        setAutomationName(button, name);
        setToolTip(button, name + L" (Space)");
        setAutomationHelp(button, name + L" (Space)");
    };
    apply(playPauseBtn_);
    apply(quickPlayPauseBtn_);
}

void MainWindow::StartAnimationProbe(std::uint64_t selSerial, std::uint64_t folderSerial, const std::wstring& path) {
    auto weak = get_weak();
    auto queue = dispatcher_;
    try {
        std::thread([weak, queue, selSerial, folderSerial, path]() {
            ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            shijing::ViewerError err;
            auto info = shijing::imaging::probeAnimation(path, &err);
            ::CoUninitialize();
            queue.TryEnqueue([weak, selSerial, folderSerial, info, err]() {
                if (auto self = weak.get()) self->OnAnimationProbed(selSerial, folderSerial, info, err);
            });
        }).detach();
    } catch (...) {
        animProbePending_ = false;
    }
}

void MainWindow::OnAnimationProbed(std::uint64_t selSerial, std::uint64_t folderSerial, shijing::imaging::AnimationInfo info, const shijing::ViewerError& error) {
    if (closed_ || gridMode_) return;
    if (selSerial != selectionSerial_ || folderSerial != activeFolderSession_) return;
    animProbePending_ = false;
    if (!error.message.empty() || !info.isAnimated || info.frameCount <= 1) {
        // 探测失败/实际不可播放：按静图处理，不显示动画控件。
        debugLog(L"animation probe failed or not animated");
        if (animTimer_) animTimer_.Stop();
        if (animJobId_) { decode_.cancel(animJobId_); animJobId_ = 0; }
        animInFlight_ = false;
        animated_ = false;
        animationLoaded_ = false;
        animationPlaying_ = false;
        UpdateAnimationUi();
        UpdateAllUi();
        return;
    }
    if (info.frameDurationsMs.size() < info.frameCount) info.frameDurationsMs.resize(info.frameCount, 100);
    if (info.totalDurationMs == 0) {
        std::uint32_t total = 0;
        for (int i = 0; i < static_cast<int>(info.frameCount) && i < static_cast<int>(info.frameDurationsMs.size()); ++i) {
            total += info.frameDurationsMs[static_cast<std::size_t>(i)] == 0 ? 100 : info.frameDurationsMs[static_cast<std::size_t>(i)];
        }
        info.totalDurationMs = total;
    }
    animInfo_ = std::move(info);
    animationLoaded_ = true;
    animationLoopsCompleted_ = 0;
    if (animationFrame_ >= animInfo_.frameCount) animationFrame_ = 0;
    debugLog(L"animation probe loaded frames=" + std::to_wstring(animInfo_.frameCount));
    UpdateAllUi();
    // 探测成功即自动播放（从已显示的首个播放帧继续）。
    AnimationPlay();
}

void MainWindow::AnimationPlay() {
    if (closed_ || gridMode_ || !animated_ || !animationLoaded_ || !hasCurrentFrame_) return;
    if (animTimer_) animTimer_.Stop();
    animationPlaying_ = true;
    // loopCount>0 且已完成全部播放次数并停在末帧：再次播放从头开始。
    if (animInfo_.loopCount > 0 && animationLoopsCompleted_ >= animInfo_.loopCount) {
        animationLoopsCompleted_ = 0;
        if (!animInFlight_) RequestAnimationFrame(0);
        UpdateAnimationUi();
        UpdateInfoPanel();
        return;
    }
    ScheduleAnimationTimer();
    UpdateAnimationUi();
    UpdateInfoPanel();
}

void MainWindow::AnimationPause() {
    if (animTimer_) animTimer_.Stop();
    const bool hadInFlight = animInFlight_;
    if (animJobId_) { decode_.cancel(animJobId_); animJobId_ = 0; }
    animInFlight_ = false;
    animInFlightFrame_ = 0;
    const bool wasPlaying = animationPlaying_;
    animationPlaying_ = false;
    if ((wasPlaying || hadInFlight) && animated_ && animationLoaded_) {
        // 使在途动画帧结果失效，同时不改变当前已呈现的帧与视口。
        ++viewSerial_;
        desiredTicket_.view = viewSerial_;
        gate_.select(desiredTicket_);
    }
    UpdateAnimationUi();
    UpdateInfoPanel();
}

void MainWindow::ToggleAnimationPlayback() {
    if (animationPlaying_) AnimationPause();
    else AnimationPlay();
}

bool MainWindow::AnimationSeek(int frameIndex) {
    if (closed_ || gridMode_ || !animated_ || !animationLoaded_) return false;
    if (frameIndex < 0 || frameIndex >= static_cast<int>(animInfo_.frameCount)) return false;
    // 命令语义：seek 先暂停，再请求并呈现指定帧；播放状态保持暂停（用 anim_play/Space 恢复）。
    AnimationPause();
    animationLoopsCompleted_ = 0;
    RequestAnimationFrame(static_cast<std::uint32_t>(frameIndex));
    return true;
}

void MainWindow::ScheduleAnimationTimer() {
    if (!animTimer_ || closed_ || gridMode_ || !animated_ || !animationLoaded_ || !animationPlaying_) return;
    const double ms = std::clamp(static_cast<double>(AnimationFrameDurationMs()), 20.0, 60000.0);
    animTimer_.Stop();
    animTimer_.Interval(std::chrono::milliseconds(static_cast<int>(std::lround(ms))));
    animTimer_.Start();
}

void MainWindow::OnAnimationTimer() {
    if (closed_ || gridMode_ || !animated_ || !animationLoaded_ || !animationPlaying_ || animInFlight_) return;
    const std::uint32_t count = animInfo_.frameCount;
    if (count <= 1) { animationPlaying_ = false; UpdateAnimationUi(); return; }
    if (animationFrame_ + 1 >= count) {
        if (animInfo_.loopCount > 0 && animationLoopsCompleted_ + 1 >= animInfo_.loopCount) {
            // 已播完 loopCount 轮：停在最后一帧。
            ++animationLoopsCompleted_;
            animationPlaying_ = false;
            UpdateAnimationUi();
            UpdateInfoPanel();
            return;
        }
        ++animationLoopsCompleted_;
        RequestAnimationFrame(0);
    } else {
        RequestAnimationFrame(animationFrame_ + 1);
    }
}

void MainWindow::RequestAnimationFrame(std::uint32_t frameIndex) {
    if (closed_ || gridMode_ || !animated_ || !animationLoaded_) return;
    const std::uint32_t count = animInfo_.frameCount;
    if (count <= 1) return;
    frameIndex = frameIndex % count;
    const shijing::FileEntry* entry = SelectedEntry();
    if (!entry || selectedIndex_ != presentedIndex_ || !hasCurrentFrame_ || loadingTarget_) return;
    if (animInFlight_) {
        if (animJobId_) decode_.cancel(animJobId_);
        animJobId_ = 0;
        animInFlight_ = false;
    }
    NoteUserActivity();
    const shijing::DecodeQuality quality = AnimationFrameQuality();
    shijing::Ticket ticket = desiredTicket_;
    ++viewSerial_;
    ticket.view = viewSerial_;
    desiredTicket_ = ticket;
    // 同质量的新动画帧也需上屏：select 重置 shownQuality；已有帧/视口保持不变。
    gate_.select(ticket);
    std::uint32_t tw = 0, th = 0;
    std::string key;
    if (quality == shijing::DecodeQuality::Detail) {
        key = MakeCacheKey(*entry, quality, 0, 0, frameIndex);
    } else {
        const auto dims = FitTargetDims();
        tw = dims.first;
        th = dims.second;
        key = MakeCacheKey(*entry, quality, tw, th, frameIndex);
    }
    if (auto cached = CacheGet(key)) {
        if (gate_.accept(ticket, quality)) {
            if (PresentFrame(cached, ticket, quality, true, steadyMs())) {
                currentFrameCacheKey_ = key;
                animationFrame_ = frameIndex;
                animInFlight_ = false;
                animInFlightFrame_ = 0;
                UpdateAnimationUi();
                UpdateInfoPanel();
                if (animationPlaying_) ScheduleAnimationTimer();
                return;
            }
        }
    }
    shijing::imaging::DecodeOptions opts;
    opts.path = entry->path;
    opts.quality = quality;
    opts.targetWidth = tw;
    opts.targetHeight = th;
    opts.frameIndex = frameIndex;
    if (quality == shijing::DecodeQuality::Detail) {
        // 沿用静图 Detail 的 GPU 预算：单帧 BGRA 最多 128 MiB / 4；更大的图由解码器降级。
        opts.maxOutputPixels = shijing::cache::kGpuFrameCacheCapBytes / 4ULL;
    }
    animInFlight_ = true;
    animInFlightFrame_ = frameIndex;
    auto weak = get_weak();
    auto queue = dispatcher_;
    animJobId_ = decode_.submit(shijing::app::DecodePriority::Interactive, std::move(opts),
        [weak, queue, ticket, frameIndex, quality, key](const shijing::imaging::DecodeOutcome& outcome) {
            auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
            queue.TryEnqueue([weak, ticket, frameIndex, quality, key, shared]() {
                if (auto self = weak.get()) self->OnAnimationFrameResult(ticket, frameIndex, quality, key, std::move(*shared));
            });
        });
}

void MainWindow::OnAnimationFrameResult(shijing::Ticket ticket, std::uint32_t frameIndex, shijing::DecodeQuality quality, const std::string& cacheKey, shijing::imaging::DecodeOutcome outcome) {
    if (closed_) return;
    if (!animated_ || !animationLoaded_ || gridMode_) return;
    if (!gate_.wanted() || !(*gate_.wanted() == ticket)) return;
    animInFlight_ = false;
    animInFlightFrame_ = 0;
    animJobId_ = 0;
    if (!outcome.ok) {
        if (outcome.error.message.find(L"取消") != std::wstring::npos) return;
        debugLog(L"animation frame decode failed");
        animationPlaying_ = false;
        UpdateAnimationUi();
        UpdateInfoPanel();
        return;
    }
    auto frame = std::make_shared<shijing::DecodedFrame>(std::move(outcome.frame));
    if (frame->meta.sourceWidth == 0) frame->meta.sourceWidth = frame->meta.width;
    if (frame->meta.sourceHeight == 0) frame->meta.sourceHeight = frame->meta.height;
    // 校验返回帧号与请求一致（海报哨兵仅用于显式海报请求；本路径均为播放帧）。
    if (frame->meta.frameIndex != frameIndex) {
        debugLog(L"animation frame index mismatch");
        animationPlaying_ = false;
        UpdateAnimationUi();
        UpdateInfoPanel();
        return;
    }
    CachePut(cacheKey, frame);
    if (!gate_.accept(ticket, quality)) return;
    const shijing::FileEntry* entry = SelectedEntry();
    if (!entry || selectedIndex_ != presentedIndex_ || !hasCurrentFrame_) return;
    if (!PresentFrame(frame, ticket, quality, false, steadyMs())) {
        animationPlaying_ = false;
        UpdateAnimationUi();
        UpdateInfoPanel();
        return;
    }
    currentFrameCacheKey_ = cacheKey;
    animationFrame_ = frameIndex;
    UpdateAnimationUi();
    UpdateInfoPanel();
    NoteUserActivity();
    if (animationPlaying_) ScheduleAnimationTimer();
}
