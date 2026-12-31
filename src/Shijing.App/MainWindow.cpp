#include "pch.h"
#include "MainWindow.h"
#include "shijing/navigation.h"

#include <winrt/Windows.Graphics.h>

#include <algorithm>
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
        const int w = std::min(1180, std::max(560, static_cast<int>(work.Width) - 48));
        const int h = std::min(760, std::max(480, static_cast<int>(work.Height) - 48));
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

    root_.Loaded([this](auto&&, auto&&) { OnLoaded(); });
    Closed([this](auto&&, auto&&) { OnClosed(); });

    decode_.start();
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
    debugLog(L"OnLoaded: loaded_=true");
    firstOpenAtMs_ = steadyMs();
    InitStorage();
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
    if (gridHost_) gridHost_.Visibility(gridVisible ? Visibility::Visible : Visibility::Collapsed);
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
    const bool quick = QuickLook();
    const bool stripVisible = !quick && !gridMode_ && entriesComplete_ && !entries_.empty();
    if (stripHost_) stripHost_.Visibility(stripVisible ? Visibility::Visible : Visibility::Collapsed);
    strip_.setActive(stripVisible);
    if (stripHost_ && stripVisible) strip_.relayout();
    const bool bottomVisible = !quick && !gridMode_;
    if (bottomBar_) bottomBar_.Visibility(bottomVisible ? Visibility::Visible : Visibility::Collapsed);
    if (mainRoot_ && mainRoot_.RowDefinitions().Size() > 2) {
        mainRoot_.RowDefinitions().GetAt(2).Height(GridLength(bottomVisible ? 48.0 : 0.0, GridUnitType::Pixel));
    }
    if (modeToggle_) modeToggle_.Visibility(quick ? Visibility::Collapsed : Visibility::Visible);
    if (sidebarToggleBtn_) sidebarToggleBtn_.Visibility(quick ? Visibility::Collapsed : Visibility::Visible);
    if (quickBar_) quickBar_.Visibility((quick && !gridMode_ && quickBarShown_) ? Visibility::Visible : Visibility::Collapsed);
    grid_.setActive(gridVisible);
    if (gridHost_ && gridVisible) {
        grid_.relayout();
    }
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
    SaveProgressNow();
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
    SaveProgressNow();
    StopWatcher();
    CancelFrameJobs();
    CancelPrefetchJobs();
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
        if (currentFolderId_ >= 0) {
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
            if (!restoreHasSaved_) restoreGridMode_ = true; // 首次打开目录默认网格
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
    (void)userInitiated;
    if (closed_ || tempList_ || currentDir_.empty() || activeFolderSession_ == 0) return;
    if (!entriesComplete_) { watcherPending_ = true; return; }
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
    if (next >= 0 && next != selectedIndex_) SelectIndex(next, true);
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
    prefetchJobIds_.clear();
    prefetchInFlight_.clear();
}

std::wstring MainWindow::MakeCacheKey(const shijing::FileEntry& entry, shijing::DecodeQuality quality,
                                     std::uint32_t tw, std::uint32_t th) const {
    std::wstring key = entry.path;
    key += L"|"; key += entry.revision.identityKey;
    key += L"|"; key += std::to_wstring(entry.revision.modifiedMs);
    key += L"|"; key += std::to_wstring(entry.revision.size);
    key += L"|"; key += std::to_wstring(entry.revision.changeGen);
    key += L"|"; key += std::to_wstring(static_cast<int>(quality));
    key += L"|"; key += std::to_wstring(tw);
    key += L"x"; key += std::to_wstring(th);
    return key;
}

std::shared_ptr<shijing::DecodedFrame> MainWindow::CacheGet(const std::wstring& key) {
    auto it = frameCache_.find(key);
    if (it == frameCache_.end()) return nullptr;
    frameCacheLru_.remove(key);
    frameCacheLru_.push_front(key);
    return it->second;
}

void MainWindow::CachePut(const std::wstring& key, std::shared_ptr<shijing::DecodedFrame> frame) {
    if (!frame) return;
    const std::size_t bytes = frame->pixels.size();
    if (bytes > kFrameCacheCap) return;
    auto it = frameCache_.find(key);
    if (it != frameCache_.end()) {
        frameCacheBytes_ -= it->second->pixels.size();
        frameCacheLru_.remove(key);
    }
    frameCache_[key] = std::move(frame);
    frameCacheLru_.push_front(key);
    frameCacheBytes_ += bytes;
    while (frameCacheBytes_ > kFrameCacheCap && !frameCacheLru_.empty()) {
        const auto victim = frameCacheLru_.back();
        if (victim == key) break;
        frameCacheLru_.pop_back();
        auto vit = frameCache_.find(victim);
        if (vit != frameCache_.end()) {
            frameCacheBytes_ -= vit->second->pixels.size();
            frameCache_.erase(vit);
        }
    }
}

void MainWindow::CacheClear() {
    frameCache_.clear();
    frameCacheLru_.clear();
    frameCacheBytes_ = 0;
}

void MainWindow::BeginSelection(const shijing::FileEntry& entry, int index) {
    debugLog(L"BeginSelection " + entry.name);
    if (closed_ || entries_.empty()) return;
    selectedIndex_ = index;
    if (presentedIsError_) {
        presentedIsError_ = false;
        errorContext_ = ErrorContext::None;
        presentedIndex_ = -1;
        emptyKind_ = EmptyKind::None;
    }
    CancelFrameJobs();
    CancelPrefetchJobs();
    loadingDetail_ = false;
    detailFailed_ = false;
    refreshingFit_ = false;
    loadingTarget_ = true;
    requestStartMs_ = steadyMs();
    lastPresentLatencyMs_ = -1.0;
    lastPresentCacheHit_ = false;
    frameIsNative_ = false;
    emptyKind_ = EmptyKind::None;

    const shijing::Ticket ticket{ activeFolderSession_, ++selectionSerial_, static_cast<std::uint64_t>(entry.revision.changeGen), ++viewSerial_ };
    desiredTicket_ = ticket;
    gate_.select(ticket);

    const auto dims = FitTargetDims();
    const std::wstring cacheKey = MakeCacheKey(entry, shijing::DecodeQuality::Fit, dims.first, dims.second);
    UpdateAllUi();
    PrefetchNeighbors(index, dims.first, dims.second);

    if (auto cached = CacheGet(cacheKey)) {
        if (gate_.accept(ticket, shijing::DecodeQuality::Fit)) {
            if (PresentFrame(cached, ticket, shijing::DecodeQuality::Fit, true, steadyMs())) {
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
        const std::wstring key = MakeCacheKey(entry, shijing::DecodeQuality::Fit, tw, th);
        if (frameCache_.find(key) != frameCache_.end()) continue;
        if (prefetchInFlight_.find(key) != prefetchInFlight_.end()) continue;
        prefetchInFlight_.insert(key);
        shijing::imaging::DecodeOptions opts;
        opts.path = entry.path;
        opts.quality = shijing::DecodeQuality::Fit;
        opts.targetWidth = tw;
        opts.targetHeight = th;
        auto weak = get_weak();
        auto queue = dispatcher_;
        const auto session = activeFolderSession_;
        const std::uint64_t id = decode_.submit(shijing::app::DecodePriority::Prefetch, std::move(opts),
            [weak, queue, session, key](const shijing::imaging::DecodeOutcome& outcome) {
                auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
                queue.TryEnqueue([weak, session, key, shared]() {
                    if (auto self = weak.get()) self->OnPrefetchResult(session, key, *shared);
                });
            });
        prefetchJobIds_.push_back(id);
    }
}

void MainWindow::OnPrefetchResult(std::uint64_t session, const std::wstring& cacheKey, const shijing::imaging::DecodeOutcome& outcome) {
    if (closed_ || session != activeFolderSession_) return;
    prefetchInFlight_.erase(cacheKey);
    if (!outcome.ok) return;
    auto frame = std::make_shared<shijing::DecodedFrame>(outcome.frame);
    if (frame->meta.sourceWidth == 0) frame->meta.sourceWidth = frame->meta.width;
    if (frame->meta.sourceHeight == 0) frame->meta.sourceHeight = frame->meta.height;
    CachePut(cacheKey, std::move(frame));
}

void MainWindow::OnFitResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::wstring& cacheKey, bool cacheHit) {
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
    if (!PresentFrame(frame, ticket, shijing::DecodeQuality::Fit, false, steadyMs())) {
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

void MainWindow::OnDetailResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::wstring& cacheKey) {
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
        PresentFrame(frame, ticket, shijing::DecodeQuality::Detail, false, steadyMs());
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
    if (!NeedsDetailNow()) return;
    if (loadingDetail_ || gate_.shownQuality() >= static_cast<int>(shijing::DecodeQuality::Detail)) return;
    if (gate_.shownQuality() < 0) return;
    RequestDetail();
}

void MainWindow::RequestDetail() {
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
    const shijing::Ticket ticket = desiredTicket_;
    const std::wstring key = MakeCacheKey(*entry, shijing::DecodeQuality::Detail, 0, 0);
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
    refreshingFit_ = false;
    frameIsNative_ = frame->meta.width >= frame->meta.sourceWidth && frame->meta.height >= frame->meta.sourceHeight;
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
    if (quality == shijing::DecodeQuality::Fit && canvasMetricsValid_ && !loadingDetail_ && !NeedsDetailNow()) {
        const auto dims = FitTargetDims();
        PrefetchNeighbors(selectedIndex_, dims.first, dims.second);
    }
    UpdateLoadingChip();
    UpdateInfoPanel();
    NextOperationMs();
    OnProgressDebounce();
    return true;
}

void MainWindow::HandleFitFailure(const shijing::ViewerError& errorRaw) {
    if (closed_) return;
    shijing::ViewerError error = errorRaw;
    if (error.title.empty()) error.title = L"无法打开这张图片";
    fitJobId_ = 0;
    CancelPrefetchJobs();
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
}

void MainWindow::OnResizeDebounce() {
    if (closed_ || gridMode_ || !hasCurrentFrame_ || loadingTarget_ || rendererFailed_) return;
    if (presentedIndex_ != selectedIndex_ || selectedIndex_ < 0) return;
    const shijing::FileEntry* entry = SelectedEntry();
    if (!entry) return;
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
    const std::wstring cacheKey = MakeCacheKey(*entry, shijing::DecodeQuality::Fit, dims.first, dims.second);
    UpdateLoadingChip();
    if (auto cached = CacheGet(cacheKey)) {
        if (gate_.accept(desiredTicket_, shijing::DecodeQuality::Fit)) {
            if (PresentFrame(cached, desiredTicket_, shijing::DecodeQuality::Fit, true, steadyMs())) return;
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
        callback(it->second.try_as<SoftwareBitmapSource>());
        return;
    }
    auto pit = thumbPending_.find(key);
    if (pit != thumbPending_.end()) {
        pit->second.callbacks.push_back(std::move(callback));
        return;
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
        [weak, queue, key](const shijing::imaging::DecodeOutcome& outcome) {
            auto shared = std::make_shared<shijing::imaging::DecodeOutcome>(outcome);
            queue.TryEnqueue([weak, key, shared]() {
                auto self = weak.get();
                if (!self) return;
                auto pit = self->thumbPending_.find(key);
                if (pit == self->thumbPending_.end()) return;
                auto callbacks = std::move(pit->second.callbacks);
                self->thumbPending_.erase(pit);
                SoftwareBitmapSource src{ nullptr };
                if (shared->ok) {
                    try { src = self->MakeSoftwareBitmapSource(shared->frame).try_as<SoftwareBitmapSource>(); } catch (...) { src = nullptr; }
                }
                if (src) {
                    self->thumbSources_.insert_or_assign(key, src);
                    self->thumbLru_.push_front(key);
                    self->TrimThumbnailCache();
                }
                for (auto& cb : callbacks) {
                    try { cb(src); } catch (...) {}
                }
            });
        });
}

void MainWindow::TrimThumbnailCache() {
    while (thumbLru_.size() > kThumbCacheMax) {
        const auto key = thumbLru_.back();
        thumbLru_.pop_back();
        thumbSources_.erase(key);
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
    UpdateLoadingChip();
    UpdateEmptyState();
    UpdateCanvasVisibility();
    if (mainRoot_ && mainRoot_.RowDefinitions().Size() > 2) {
        const bool bottomVisible = !QuickLook() && !gridMode_;
        mainRoot_.RowDefinitions().GetAt(2).Height(GridLength(bottomVisible ? 48.0 : 0.0, GridUnitType::Pixel));
    }
}

void MainWindow::UpdateHeader() {
    if (!folderLabel_ || !fileLabel_) return;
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
    fileLabel_.Text(hstring(fileText));
    ToolTipService::SetToolTip(folderLabel_, box_value(hstring(folderTip)));
    ToolTipService::SetToolTip(fileLabel_, box_value(hstring(fileTip)));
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
    if (dimsLabel_.Text() != hstring(dims)) dimsLabel_.Text(hstring(dims));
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
}

void MainWindow::UpdateLoadingChip() {
    if (!loadingChip_) return;
    ChipMode mode = ChipMode::Hidden;
    std::wstring text;
    if (loadingTarget_) {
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
            emptyDesc_.Text(L"从一张照片开始。打开本地图片或文件夹，也可以直接把图片、文件夹拖到这里。");
            emptyOpenImageBtn_.Visibility(Visibility::Visible);
            emptyOpenFolderBtn_.Visibility(Visibility::Visible);
            emptyRelocateBtn_.Visibility(Visibility::Collapsed);
            emptyDropHint_.Text(L"支持 JPG、JPEG 与 PNG · 原图不会被修改");
            break;
        case EmptyKind::EmptyFolder:
            emptyTitle_.Text(L"这里还没有支持的图片");
            emptyDesc_.Text(L"把 JPG、JPEG 或 PNG 图片放进这个文件夹，或打开其他位置看看。");
            emptyOpenImageBtn_.Visibility(Visibility::Visible);
            emptyOpenFolderBtn_.Visibility(Visibility::Visible);
            emptyRelocateBtn_.Visibility(Visibility::Collapsed);
            emptyDropHint_.Text(hstring(currentDir_.empty() ? L"" : currentDir_));
            break;
        case EmptyKind::Offline:
            emptyTitle_.Text(L"上次浏览的文件夹暂时无法访问");
            emptyDesc_.Text(L"它可能位于已断开的移动硬盘或离线的网络位置。位置恢复后可以重试，原有收藏与进度仍会保留。");
            emptyOpenImageBtn_.Visibility(Visibility::Visible);
            emptyOpenFolderBtn_.Visibility(Visibility::Collapsed);
            emptyRelocateBtn_.Visibility(Visibility::Visible);
            emptyDropHint_.Text(hstring(currentDir_.empty() ? L"" : currentDir_));
            break;
        default:
            break;
    }
    UpdateCanvasVisibility();
}

void MainWindow::ShowInitialEmpty() {
    CancelFrameJobs();
    CancelPrefetchJobs();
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
    RebuildSidebar();
    // 保留 gridMode_ 由上层恢复决定。
    if (renderer_.hasFrame()) renderer_.clearFrame();
    fallbackImage_.Source(nullptr);
    fallbackSource_ = nullptr;
    RefreshListWidgets();
    UpdateAllUi();
}

void MainWindow::ShowEmptyFolder() {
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
