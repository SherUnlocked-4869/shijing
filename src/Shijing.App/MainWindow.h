#pragma once

#include "AppTypes.h"
#include "Files/FolderService.h"
#include "Imaging/DecodeService.h"
#include "Imaging/PhotoMetadata.h"
#include "LibraryStore.h"
#include "Rendering/CanvasRenderer.h"
#include "Ui/Theme.h"
#include "Ui/Ui.h"
#include "Ui/FluidDesign.h"
#include "Widgets/ImageGrid.h"
#include "Widgets/ThumbnailStrip.h"
#include "shijing/cache/BudgetTracker.h"
#include "shijing/cache/CacheLimits.h"
#include "shijing/cache/DiskThumbnailCache.h"
#include "shijing/cache/FrameCache.h"
#include "shijing/navigation.h"
#include "shijing/present_gate.h"
#include "shijing/viewport.h"

#include <chrono>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mx = winrt::Microsoft::UI::Xaml;
namespace mxc = winrt::Microsoft::UI::Xaml::Controls;
namespace mxm = winrt::Microsoft::UI::Xaml::Media;
namespace mxa = winrt::Microsoft::UI::Xaml::Media::Animation;
namespace mxd = winrt::Microsoft::UI::Dispatching;

class MainWindow : public mx::WindowT<MainWindow> {
public:
    explicit MainWindow(AppOptions options);
    ~MainWindow();

private:
    enum class EmptyKind { None, Initial, EmptyFolder, Offline, FolderError };
    enum class ChipMode { Hidden, Spinner, DetailFailed };
    struct ThumbPending {
        std::vector<shijing::ui::ThumbnailCallback> callbacks;
    };
    struct ToastState {
        std::function<void()> action;
        std::wstring actionLabel;
    };

    // ---------- UI 构建 ----------
    void BuildUi();
    void BuildTopBar();
    void BuildCanvasHost();
    void BuildBottomBar();
    void BuildQuickBar();
    void BuildOverlays();
    void BuildLoadingChip();
    void BuildEmptyState();
    void BuildErrorOverlay();
    void BuildInfoPanel();
    mxc::Button MakePrimaryButton(const wchar_t* glyph, const std::wstring& text, const std::wstring& automationName);
    mxc::Border MakeCard();
    // ---------- 流光 Fluid Gallery ----------
    void BuildFluidTopBar();
    void BuildFluidCanvasHost();
    void BuildFluidChrome();
    void BuildZoomIsland();
    void BuildZoomMenu();
    void BuildQuickBarFluid();
    void BuildDropOverlay();
    void BuildTransitionLayer();
    void BuildFluidEmptyState();
    void BuildFluidInfoPanel();
    void BuildFluidOverlays();
    void RefreshFluidChrome();
    void UpdateModeChrome();
    void UpdateChromeState(bool visible, bool animate);
    void UpdateSideNav(bool show, bool animate);
    void WakeChrome(bool force = false);
    void ScheduleChromeHide();
    void OnChromeIdle();
    void NoteChromeFocus();
    void UpdateChromeHoverState();
    bool ChromeInteractionHold() const;
    void ApplyMotionPreferences();
    void ApplyBackdropPreferences();
    void ScheduleAmbientTransition();
    void OnAmbientTick();
    void LoadFluidSettings();
    void SaveFluidString(const char* key, const std::wstring& value);
    void SaveFluidBool(const char* key, bool value);
    std::wstring LoadFluidString(const char* key, const std::wstring& fallback) const;
    bool LoadFluidBool(const char* key, bool fallback) const;
    void SetGridViewStyle(int style, bool persist);
    void ShowGridStyleMenu();
    void ToggleFilmstrip();
    void UpdateFilmstripChrome();
    void EnterGalleryFromQuickLook();
    void OnTopLeftButton();
    void OnSidebarToggleClicked();
    void AnimateShowPanel(const mx::UIElement& element, bool show, bool slideFromRight, bool slideVertically, int ms, mxa::Storyboard& storyboard, double hiddenOffset = 0.0);
    // ---------- 原位展开 / 收拢转场 ----------
    void StartOpenFromGrid(int index);
    void StartCloseToGrid();
    void CompleteTransition(bool opened);
    void AbortTransition();
    void MaybeCompleteOpenTransition();
    void CancelTransitionStoryboard();
    void StartFlipIn(int direction);
    void StartEdgeBounce(int direction);
    void CancelFlipAnimations();
    // ---------- 智能控制岛 / 倍率 HUD ----------
    void AnimateZoomSlider(bool reveal);
    void OpenZoomMenu();
    void CloseZoomMenu();
    void ApplyZoomPreset(double scale, bool fit);
    void ApplyCustomZoom();
    void OnZoomSliderChanged(double value);
    void UpdateZoomControls(double scale);
    void ShowZoomHud();
    void HideZoomHud();
    void AnimateZoomTo(double targetScale, double px, double py, bool fitAtEnd);
    void StopZoomAnimation();
    void OnZoomAnimTick();
    // ---------- 元数据与欢迎页封面 ----------
    void SchedulePhotoMetadata();
    void RequestPhotoMetadataNow();
    void RefreshInspectorFields();
    void UpdateViewerCenterInfo();
    void RefreshEmptyRecentCovers();
    void HandleViewerPointerMove(double x, double y);
    void ShowDropOverlay(bool show, const std::wstring& title, const std::wstring& desc);
    void OnLoaded();
    void OnClosed();
    void OnRootSizeChanged(const winrt::Windows::Foundation::IInspectable&, mx::SizeChangedEventArgs const& args);
    void ApplyResponsiveLayout(double widthDip);
    void ApplyThemeToUi();
    void SetThemedRole(const mx::FrameworkElement& element, const wchar_t* role);
    shijing::ui::Palette CurrentPalette() const;

    // ---------- 画布渲染 ----------
    void EnsureRenderer();
    void OnCanvasMetricsChanged();
    void RenderCanvasNow();
    shijing::ui::RenderView BuildRenderView() const;
    void UpdateCanvasVisibility();
    shijing::ui::CanvasBackground CurrentBackground() const;
    bool PresentInFallback(const std::shared_ptr<shijing::DecodedFrame>& frame);

    // ---------- 打开与目录会话 ----------
    void OpenInitial();
    void OpenFolder(const std::wstring& dir, bool interactive = true);
    void OpenTempFiles(const std::vector<std::wstring>& files);
    void StartFolderSession(const std::wstring& dir, const std::wstring& targetFile, const std::wstring& targetRel = L"");
    void EnumerateAsync(std::uint64_t session, std::uint64_t seq, shijing::SortSpec sort, const std::wstring& dir, bool initialTarget);
    void OnSnapshotArrived(shijing::FolderSnapshot snapshot, bool initialTarget);
    void StartWatcher(const std::wstring& dir);
    void StopWatcher();
    void ScheduleWatcherRefresh();
    void RefreshSnapshot(bool userInitiated);
    void OnWatcherEvent(bool overflowOrError);
    void ReconcileAfterSort();
    void RefreshListWidgets();

    // ---------- 选择、导航与解码 ----------
    void SelectIndex(int index, bool userInitiated = true);
    void StepNavigation(shijing::NavKey key, bool fromKey = false);
    void BeginSelection(const shijing::FileEntry& entry, int index);
    std::pair<std::uint32_t, std::uint32_t> FitTargetDims() const;
    void SubmitFitForCurrent();
    void RequestDetail();
    void EnsureDetailIfNeeded();
    bool NeedsDetailNow() const;
    void CancelFrameJobs();
    void CancelPrefetchJobs();
    void PrefetchNeighbors(int centerIndex, std::uint32_t tw, std::uint32_t th);
    void OnFitResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::string& cacheKey, bool cacheHit);
    void OnDetailResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::string& cacheKey);
    void OnPrefetchResult(std::uint64_t session, const std::string& cacheKey, std::uint64_t jobId, const shijing::imaging::DecodeOutcome& outcome);
    bool ReleasePrefetchReservation(std::uint64_t jobId);
    bool PresentFrame(const std::shared_ptr<shijing::DecodedFrame>& frame, const shijing::Ticket& ticket,
                      shijing::DecodeQuality quality, bool cacheHit, double startedAtMs);
    void HandleFitFailure(const shijing::ViewerError& error);
    void OnResizeDebounce();
    void OnProgressDebounce();

    // ---------- 动画播放（GIF / 动画 WebP / APNG）----------
    void ResetAnimationState();
    void UpdateAnimationUi();
    void StartAnimationProbe(std::uint64_t selSerial, std::uint64_t folderSerial, const std::wstring& path);
    void OnAnimationProbed(std::uint64_t selSerial, std::uint64_t folderSerial, shijing::imaging::AnimationInfo info, const shijing::ViewerError& error);
    void RequestAnimationFrame(std::uint32_t frameIndex);
    void OnAnimationFrameResult(shijing::Ticket ticket, std::uint32_t frameIndex, shijing::DecodeQuality quality, const std::string& cacheKey, shijing::imaging::DecodeOutcome outcome);
    void OnAnimationTimer();
    void ScheduleAnimationTimer();
    void AnimationPlay();
    void AnimationPause();
    void ToggleAnimationPlayback();
    bool AnimationSeek(int frameIndex);
    shijing::DecodeQuality AnimationFrameQuality() const;
    std::uint32_t AnimationFrameDurationMs() const;

    std::string MakeCacheKey(const shijing::FileEntry& entry, shijing::DecodeQuality quality,
                             std::uint32_t tw, std::uint32_t th, std::uint32_t frameIndex = 0) const;
    std::shared_ptr<shijing::DecodedFrame> CacheGet(const std::string& key);
    void CachePut(const std::string& key, std::shared_ptr<shijing::DecodedFrame> frame);
    void CacheClear();

    // ---------- 缩略图 ----------
    void RequestThumbnail(const shijing::FileEntry& entry, std::uint32_t tw, std::uint32_t th,
                          shijing::ui::ThumbnailCallback callback);
    mxm::ImageSource MakeSoftwareBitmapSource(const shijing::DecodedFrame& frame);
    void TrimThumbnailCache();
    void InitThumbnailDiskCache();
    bool SetDiskCacheEnabledFromUi(bool on);
    bool ClearThumbnailDiskCache();
    bool ScanThumbnailDiskCache();
    std::wstring DiskCacheStatsLine() const;
    void RefreshDiskCacheStatsLabel();
    void NoteUserActivity();
    void OnIdleTick();
    void PerformIdleTrim();

    // ---------- 单图交互 ----------
    void OnCanvasWheel(const winrt::Windows::Foundation::IInspectable&, mx::Input::PointerRoutedEventArgs const& e);
    void OnCanvasPointerPressed(const winrt::Windows::Foundation::IInspectable&, mx::Input::PointerRoutedEventArgs const& e);
    void OnCanvasPointerMoved(const winrt::Windows::Foundation::IInspectable&, mx::Input::PointerRoutedEventArgs const& e);
    void OnCanvasPointerReleased(const winrt::Windows::Foundation::IInspectable&, mx::Input::PointerRoutedEventArgs const& e);
    void OnCanvasPointerCanceled(const winrt::Windows::Foundation::IInspectable&, mx::Input::PointerRoutedEventArgs const& e);
    void OnCanvasDoubleTapped(const winrt::Windows::Foundation::IInspectable&, mx::Input::DoubleTappedRoutedEventArgs const& e);
    void OnCanvasPointerExited(const winrt::Windows::Foundation::IInspectable&, mx::Input::PointerRoutedEventArgs const& e);
    bool CanvasToPhysical(const winrt::Windows::Foundation::Point& dip, double& px, double& py) const;
    void ZoomBy(double factor, double px, double py);
    void ZoomTo(double scale, double px, double py);
    void ResetFit();
    void ToggleActualAt(double px, double py);
    void CenterPhysical(double& px, double& py) const;
    bool CanInteractWithFrame() const;

    // ---------- 网格 / 模式 ----------
    void ToggleGrid();
    void SetGridMode(bool grid);
    void RebuildGridEntries();
    void UpdateGridHeader();
    void OnGridOpen(int index);
    void MoveGridFocus(shijing::NavKey key, bool vertical);
    void SetSort(shijing::SortSpec spec);
    void ApplySortMenu();
    void UpdateModeButtons();

    // ---------- 键盘 / 命令 / 对话框 ----------
    void OnPreviewKeyDown(const winrt::Windows::Foundation::IInspectable&, mx::Input::KeyRoutedEventArgs const& e);
    bool HandleKey(winrt::Windows::System::VirtualKey key, bool ctrl, bool shift, bool alt);
    void HandleEscape();
    bool IsTextEditingFocus() const;
    bool IsDialogOpen() const;
    bool MoveFocusByTab(bool backward);
    void MoveFocusInDialog(bool backward);
    void FocusFirstInDialog();
    std::wstring FocusedAutomationName() const;
    void FocusMain();
    void OpenImagePicker();
    void OpenFolderPicker();
    void OnFilesPicked(const std::vector<std::wstring>& files);
    void OnFolderPicked(const std::wstring& dir);
    void PickFolderThen(std::function<void(const std::wstring&)> onPicked);
    void OnRelinkFolderPicked(std::int64_t folderId, const std::wstring& dir);
    void OnDragOver(const winrt::Windows::Foundation::IInspectable&, mx::DragEventArgs const& e);
    void OnDrop(const winrt::Windows::Foundation::IInspectable&, mx::DragEventArgs const& e);
    void HandleDroppedItems(const std::vector<winrt::Windows::Storage::IStorageItem>& items);
    void OnRefreshCommand();
    void ToggleFullscreen();
    void EnterFullscreen();
    void ExitFullscreen();
    void ToggleInfo();
    void UpdateInfoPanel();
    bool SystemHighContrastOn() const;
    void ToggleFavoriteCurrent();
    void OpenInExplorer();
    void ShowMoreMenu(const mx::FrameworkElement& anchor, std::optional<winrt::Windows::Foundation::Point> at = std::nullopt);
    void OpenSettings();
    void OpenRenameFavorite(const shijing::storage::FolderRecord& record);
    void CloseDialog();
    void HandleErrorRetry();
    void HandleErrorNext();
    void HandleErrorSecondary();
    void RetryDetail();
    void ShowToast(const std::wstring& text, const std::wstring& actionLabel = L"", std::function<void()> action = nullptr);
    void HideToast();

    // ---------- 状态刷新 ----------
    void UpdateHeader();
    void UpdateNavUi();
    void UpdateZoomUi();
    void UpdateLoadingChip();
    void UpdateEmptyState();
    void UpdateAllUi();
    void ShowInitialEmpty();
    void ShowEmptyFolder();
    void ShowFolderError(const shijing::ViewerError& error);
    void ShowFileError(const shijing::ViewerError& error);
    void HideEmptyAndError();
    void SetEmptyKind(EmptyKind kind);
    void SetErrorSecondary(const wchar_t* glyph, const std::wstring& text, bool visible);
    const shijing::FileEntry* SelectedEntry() const;
    const shijing::FileEntry* DisplayedEntry() const;
    bool QuickLook() const { return options_.windowMode == shijing::WindowMode::QuickLook && !quickAsBrowser_; }

    // ---------- 快速查看浮动工具栏 ----------
    void ShowQuickBar(bool animate);
    void ScheduleQuickBarHide();
    void HideQuickBar();

    // ---------- 存储（下一阶段接入） ----------
    void SaveProgressNow();
    void LoadStateForOpenFolder();
    void InitStorage();
    void RefreshSidebarData();
    void RebuildSidebar();
    void UpdateFavoriteButton();
    void EnsureFolderVisit();
    void UpdateFolderCount();
    std::int64_t NextOperationMs();
    mxc::Grid BuildSidebarRow(const shijing::storage::FolderRecord& record, bool isFavorite);
    void ToggleFavoriteForRecord(const shijing::storage::FolderRecord& record);
    void AddFavoriteForPath(const std::wstring& path, bool announce = true);
    void RemoveFavoriteFlow(const shijing::storage::FolderRecord& record);
    void OpenFolderFromSidebar(const shijing::storage::FolderRecord& record);
    void MoveFavorite(const shijing::storage::FolderRecord& record, int delta);
    void ReorderFavoriteTo(std::int64_t id, int targetIndex);
    bool RelinkFavorite(const shijing::storage::FolderRecord& record, const std::wstring& newPath);
    void RelinkFavoriteWithPicker(const shijing::storage::FolderRecord& record);
    void HandleFavoriteDrop(const std::wstring& text, int targetIndex);
    void SetSidebarWidthDip(double dip, bool persist);
    void SetHistoryEnabledFromUi(bool on);
    void ClearHistoryFromUi();
    void UpdateSidebarLayout();
    void BuildSidebar();
    void PendingRestoreAfterSnapshot();
    int TakeRestoredIndex(bool& targetMissing);
    void ApplyRestoredGridLayout();
    void BuildSettingsDialog();
    void SetupAutomation();
    void PollAutomation();
    void ExecuteAutomationCommand(int seq, const std::wstring& line);
    void CompleteAutomationCommand(int seq, bool ok, const std::wstring& message, bool writeState = true);
    void WriteAutomationState();
    void CaptureUiToPng(const std::wstring& path, std::function<void(bool)> done);
    void ToggleSidebar();

    // ---------- 字段 ----------
    AppOptions options_;
    bool themeDark_ = false;
    shijing::ui::Palette palette_ = shijing::ui::paletteFor(false);
    std::wstring themeSetting_ = L"system";
    std::wstring backgroundSetting_ = L"checkerboard";
    bool loaded_ = false;
    bool closed_ = false;
    double rootWidthDip_ = 1200.0;
    double rootHeightDip_ = 760.0;
    mxd::DispatcherQueue dispatcher_{ nullptr };

    mxc::Grid root_{ nullptr };
    mx::GridLength topBarHeight_{ 52.0, mx::GridUnitType::Pixel };
    mxc::Grid titleBar_{ nullptr };
    mxc::Border dragRegion_{ nullptr };
    mxc::Grid topContent_{ nullptr };
    mxc::Button sidebarToggleBtn_{ nullptr };
    mxc::Border brandMark_{ nullptr };
    mxc::TextBlock brandText_{ nullptr };
    mxc::TextBlock folderLabel_{ nullptr };
    mxc::TextBlock fileLabel_{ nullptr };
    mxc::Border titleDivider_{ nullptr };
    mxc::Border modeToggle_{ nullptr };
    mxc::Button modeSingleBtn_{ nullptr };
    mxc::Button modeGridBtn_{ nullptr };
    mxc::TextBlock modeSingleText_{ nullptr };
    mxc::TextBlock modeGridText_{ nullptr };
    mxc::Button favoriteBtn_{ nullptr };
    mxc::Button moreBtn_{ nullptr };

    mxc::Grid bodyRoot_{ nullptr };
    mxc::Grid mainRoot_{ nullptr };
    mxc::Border stripHost_{ nullptr };
    mxc::Grid bottomBar_{ nullptr };
    mxc::Grid canvasHost_{ nullptr };
    mxc::SwapChainPanel swapPanel_{ nullptr };
    mxc::Image fallbackImage_{ nullptr };
    mxc::Grid canvasInput_{ nullptr };
    mxc::Grid gridHost_{ nullptr };
    mxc::Grid gridHeader_{ nullptr };
    mxc::TextBlock gridCountLabel_{ nullptr };
    mxc::Button sortBtn_{ nullptr };
    mxc::Border emptyState_{ nullptr };
    mxc::Border errorOverlay_{ nullptr };
    mxc::Border infoPanel_{ nullptr };
    mxc::Border quickBar_{ nullptr };
    mxc::Border loadingChip_{ nullptr };
    mxc::ProgressRing loadingRing_{ nullptr };
    mxc::TextBlock loadingText_{ nullptr };
    mxc::Button chipRetryBtn_{ nullptr };
    mxc::Border toast_{ nullptr };
    mxc::TextBlock toastText_{ nullptr };
    mxc::Button toastActionBtn_{ nullptr };
    std::function<void()> toastAction_;
    mxd::DispatcherQueueTimer toastTimer_{ nullptr };
    mxd::DispatcherQueueTimer quickBarTimer_{ nullptr };

    // 底栏
    mxc::Button prevBtn_{ nullptr };
    mxc::TextBlock indexLabel_{ nullptr };
    mxc::Button nextBtn_{ nullptr };
    mxc::TextBlock dimsLabel_{ nullptr };
    mxc::Button zoomOutBtn_{ nullptr };
    mxc::Button zoomLabelBtn_{ nullptr };
    mxc::Button zoomInBtn_{ nullptr };
    mxc::Button fitBtn_{ nullptr };
    mxc::Button infoBtn_{ nullptr };
    mxc::Button fullscreenBtn_{ nullptr };

    // 快速查看浮动工具栏
    mxc::Button quickPrevBtn_{ nullptr };
    mxc::TextBlock quickIndexLabel_{ nullptr };
    mxc::Button quickNextBtn_{ nullptr };
    mxc::Button quickZoomOutBtn_{ nullptr };
    mxc::Button quickZoomLabelBtn_{ nullptr };
    mxc::Button quickZoomInBtn_{ nullptr };
    mxc::Button quickFitBtn_{ nullptr };
    mxc::Button quickInfoBtn_{ nullptr };
    mxc::Button quickFullscreenBtn_{ nullptr };
    mxc::Button playPauseBtn_{ nullptr };
    mxc::Button quickPlayPauseBtn_{ nullptr };

    // 空态 / 错误 / 信息成员
    mxc::TextBlock emptyTitle_{ nullptr };
    mxc::TextBlock emptyDesc_{ nullptr };
    mxc::Button emptyOpenImageBtn_{ nullptr };
    mxc::Button emptyOpenFolderBtn_{ nullptr };
    mxc::Button emptyRelocateBtn_{ nullptr };
    mxc::TextBlock emptyDropHint_{ nullptr };
    EmptyKind emptyKind_ = EmptyKind::None;

    mxc::TextBlock errorTitle_{ nullptr };
    mxc::TextBlock errorFile_{ nullptr };
    mxc::TextBlock errorMessage_{ nullptr };
    mxc::FontIcon errorIcon_{ nullptr };
    mxc::Button errorRetryBtn_{ nullptr };
    mxc::Button errorNextBtn_{ nullptr };
    mxc::Button errorSecondaryBtn_{ nullptr };
    mxc::TextBlock errorSecondaryText_{ nullptr };
    mxc::FontIcon errorSecondaryIcon_{ nullptr };
    enum class ErrorContext { None, File, Folder, EmptyFolder, Offline };
    ErrorContext errorContext_ = ErrorContext::None;
    shijing::ViewerError currentError_;
    std::wstring errorFilePath_;

    mxc::TextBlock infoName_{ nullptr };
    mxc::TextBlock infoDims_{ nullptr };
    mxc::TextBlock infoFormat_{ nullptr };
    mxc::TextBlock infoSize_{ nullptr };
    mxc::TextBlock infoModified_{ nullptr };
    mxc::TextBlock infoFolder_{ nullptr };
    mxc::TextBlock infoIndex_{ nullptr };
    mxc::TextBlock infoQuality_{ nullptr };

    shijing::ui::ThumbnailStrip strip_;
    shijing::ui::ImageGrid grid_;
    bool gridMode_ = false;
    int gridFocus_ = -1;

    // 会话与文件状态
    std::uint64_t folderSerial_ = 0;
    std::uint64_t activeFolderSession_ = 0;
    std::uint64_t snapshotSeq_ = 0;
    std::uint64_t selectionSerial_ = 0;
    std::uint64_t viewSerial_ = 0;
    std::wstring currentDir_;
    std::vector<shijing::FileEntry> entries_;
    bool entriesComplete_ = false;
    bool tempList_ = false;
    bool accessible_ = true;
    std::wstring openedTargetPath_;
    std::wstring openedTargetRel_;
    shijing::SortSpec sort_{ shijing::SortField::Name, false };
    int selectedIndex_ = -1;
    int presentedIndex_ = -1;
    bool presentedIsError_ = false;
    bool hasCurrentFrame_ = false;
    bool frameIsNative_ = false;
    bool loadingTarget_ = false;
    bool refreshingFit_ = false;
    bool loadingDetail_ = false;
    bool detailFailed_ = false;
    bool watcherPending_ = false;
    bool rescanQueued_ = false;
    int refreshInFlight_ = 0;
    shijing::DeferredNavigation deferred_;
    shijing::Ticket desiredTicket_{};
    shijing::PresentGate gate_;
    shijing::Viewport viewport_;
    mxm::ImageSource fallbackSource_{ nullptr };
    std::optional<shijing::FileEntry> displayedEntryCache_;

    // 服务与渲染
    shijing::app::DecodeService decode_{ 2 };
    shijing::app::DirectoryWatcher watcher_;
    shijing::ui::CanvasRenderer renderer_;
    bool rendererAttached_ = false;
    bool rendererFailed_ = false;
    std::wstring rendererError_;
    double canvasPhysicalW_ = 0.0;
    double canvasPhysicalH_ = 0.0;
    float canvasScaleX_ = 1.0f;
    float canvasScaleY_ = 1.0f;
    bool canvasMetricsValid_ = false;
    std::uint64_t fitJobId_ = 0;
    std::uint64_t detailJobId_ = 0;
    std::vector<std::uint64_t> prefetchJobIds_;
    std::unordered_map<std::uint64_t, std::uint64_t> prefetchJobBytes_;
    std::unordered_set<std::string> prefetchInFlight_;
    shijing::cache::BudgetTracker prefetchBudget_{ shijing::cache::kInFlightDecodeCapBytes };
    mxd::DispatcherQueueTimer resizeTimer_{ nullptr };
    mxd::DispatcherQueueTimer watchTimer_{ nullptr };
    mxd::DispatcherQueueTimer idleTimer_{ nullptr };
    bool resizeTimerRunning_ = false;

    // 动画播放状态（M4）：探测信息、当前帧、播放/循环、在途动画 job。
    bool animated_ = false;
    bool animationLoaded_ = false;
    bool animProbePending_ = false;
    shijing::imaging::AnimationInfo animInfo_{};
    std::uint32_t animationFrame_ = 0;
    bool animationPlaying_ = false;
    std::uint32_t animationLoopsCompleted_ = 0;
    std::uint64_t animJobId_ = 0;
    bool animInFlight_ = false;
    std::uint32_t animInFlightFrame_ = 0;
    mxd::DispatcherQueueTimer animTimer_{ nullptr };

    // 指针交互
    bool dragging_ = false;
    std::uint32_t dragPointerId_ = 0;
    double lastPointerX_ = 0.0;
    double lastPointerY_ = 0.0;
    bool touchTracking_ = false;
    std::uint32_t touchPointerId_ = 0;
    winrt::Windows::Foundation::Point touchStart_{ 0, 0 };
    winrt::Windows::Foundation::Point touchLast_{ 0, 0 };
    bool syncingScroll_ = false;
    bool pressActive_ = false;
    bool pressMoved_ = false;
    bool pressIsMouse_ = false;
    winrt::Windows::Foundation::Point pressStartDip_{ 0, 0 };

    // CPU 帧缓存（64 MiB；FrameCache 内部按 pixels.size() 做 LRU，命中键保存当前帧供空闲裁剪保留）
    shijing::cache::FrameCache frameCache_{ shijing::cache::kCpuFrameCacheCapBytes };
    std::string currentFrameCacheKey_;

    // 缩略图缓存与去重
    std::unordered_map<std::wstring, mxm::ImageSource> thumbSources_;
    std::unordered_map<std::wstring, double> thumbAspects_;
    std::unordered_map<std::wstring, mxm::ImageSource> folderCovers_;
    std::unordered_set<std::wstring> folderCoverPending_;
    std::unordered_map<std::wstring, ThumbPending> thumbPending_;
    std::list<std::wstring> thumbLru_;
    static constexpr std::size_t kThumbCacheMax = 260;
    std::shared_ptr<shijing::cache::DiskThumbnailCache> thumbDiskCache_;

    // 视觉/布局状态
    bool quickBarShown_ = false;
    bool infoVisible_ = false;
    bool fullscreen_ = false;
    winrt::Windows::Foundation::Rect savedWindowRect_{ 0, 0, 1180, 760 };
    bool savedMaximized_ = false;
    double lastInputActivityMs_ = 0.0;
    double idleDelayMs_ = 30000.0;
    double lastIdleTrimAtMs_ = -1.0;
    std::uint64_t idleTrimCount_ = 0;
    double lastObservedGridOffset_ = 0.0;
    double firstOpenAtMs_ = 0.0;
    std::wstring lastLoadingText_;

    // 模态对话框
    mxc::Grid dialogLayer_{ nullptr };
    mxc::Border dialogCard_{ nullptr };
    mxc::StackPanel dialogBody_{ nullptr };
    mxc::TextBlock diskCacheStatsText_{ nullptr };
    bool dialogOpen_ = false;
    enum class DialogKind { None, Settings, Rename };
    DialogKind dialogKind_ = DialogKind::None;
    shijing::storage::FolderRecord renameTarget_;

    // 侧栏与存储
    shijing::storage::LibraryStore store_;
    bool storeReady_ = false;
    bool storeWarned_ = false;
    shijing::storage::SettingsSnapshot settings_;
    std::vector<shijing::storage::FolderRecord> favorites_;
    std::vector<shijing::storage::FolderRecord> recents_;
    std::int64_t currentFolderId_ = -1;
    std::int64_t historyOperationEpoch_ = 0;
    std::int64_t lastOperationMs_ = 0;
    mxd::DispatcherQueueTimer progressTimer_{ nullptr };
    mxc::Grid bodyGrid_{ nullptr };
    mxc::Border sidebarHost_{ nullptr };
    mxc::Grid sidebarScrim_{ nullptr };
    mxc::StackPanel favListPanel_{ nullptr };
    mxc::StackPanel recentListPanel_{ nullptr };
    mxc::TextBlock favEmptyHint_{ nullptr };
    mxc::TextBlock recentEmptyHint_{ nullptr };
    mxc::TextBlock recentHeader_{ nullptr };
    bool sidebarOpen_ = true;
    bool sidebarOverlay_ = false;
    double sidebarWidthDip_ = 184.0;
    bool sidebarNarrowInitialized_ = false;
    mxc::Border sidebarGrip_{ nullptr };
    bool sidebarResizing_ = false;
    std::uint32_t sidebarResizePointerId_ = 0;
    double sidebarResizeStartX_ = 0.0;
    double sidebarResizeStartWidth_ = 184.0;

    // 更多菜单 / 紧凑布局 / 高对比度
    mxc::MenuFlyout moreFlyout_{ nullptr };
    bool moreMenuOpen_ = false;
    bool compactLayout_ = false;
    bool highContrastSim_ = false;
    bool highContrastActive_ = false;
    bool lastSystemHighContrast_ = false;
    int dialogFocusTries_ = 0;
    mxd::DispatcherQueueTimer highContrastTimer_{ nullptr };
    mxd::DispatcherQueueTimer dialogFocusTimer_{ nullptr };
    int refreshCount_ = 0;
    double enumCompleteAtMs_ = -1.0;

    // 文件夹状态恢复
    bool restorePending_ = false;
    bool restoreHasSaved_ = false;
    bool restoreHadIndex_ = false;
    std::int64_t restoreLastIndex_ = -1;
    std::wstring restoreIdentity_;
    std::wstring restoreRel_;
    std::wstring restoreGridAnchor_;
    double restoreGridOffset_ = 0.0;
    bool restoreGridMode_ = false;
    bool folderVisitDone_ = false;
    bool restoreApplyOffset_ = false;
    double requestStartMs_ = 0.0;
    double lastPresentLatencyMs_ = -1.0;
    bool lastPresentCacheHit_ = false;
    double firstFrameAtMs_ = -1.0;
    double processToLoadedMs_ = -1.0;
    double processToFirstFrameMs_ = -1.0;
    std::optional<std::wstring> startupRestoreDir_;

    // ================= 流光 Fluid Gallery：新界面、材质、动效与设置 =================
    mxc::Border topLeftPill_{ nullptr };
    mxc::StackPanel galleryActions_{ nullptr };
    mxc::Button galleryStyleBtn_{ nullptr };
    mxc::Border viewerCenterPill_{ nullptr };
    mxc::TextBlock viewerCenterTitle_{ nullptr };
    mxc::TextBlock viewerCenterSub_{ nullptr };
    mxc::Border viewerRightPill_{ nullptr };
    mxc::Button viewerMoreBtn_{ nullptr };
    mxc::Button errorPrevBtn_{ nullptr };

    mxc::Grid chromeLayer_{ nullptr };
    mxc::Border indexPill_{ nullptr };
    mxc::Border controlIsland_{ nullptr };
    mxc::Border zoomSliderHost_{ nullptr };
    mxc::Slider zoomSlider_{ nullptr };
    mxc::TextBlock zoomSliderLabel_{ nullptr };
    mxc::Border zoomMenu_{ nullptr };
    mxc::Border zoomMenuCustomRow_{ nullptr };
    mxc::TextBox zoomCustomBox_{ nullptr };
    mxc::Border zoomHudPill_{ nullptr };
    mxc::TextBlock zoomHudText_{ nullptr };
    mxc::Border dropOverlay_{ nullptr };
    mxc::Border dropCard_{ nullptr };
    mxc::TextBlock dropTitle_{ nullptr };
    mxc::TextBlock dropDesc_{ nullptr };

    mxc::Canvas transitionCanvas_{ nullptr };
    mxc::Border transitionPhoto_{ nullptr };
    mxc::Image transitionImage_{ nullptr };
    mxm::CompositeTransform transitionTransform_{ nullptr };
    mxm::ScaleTransform stripScale_{ nullptr };
    mxa::Storyboard transitionStoryboard_{ nullptr };
    mxa::Storyboard gridFadeStoryboard_{ nullptr };
    mxa::Storyboard chromeStoryboard_{ nullptr };
    mxa::Storyboard sideNavStoryboard_{ nullptr };
    mxa::Storyboard panelStoryboard_{ nullptr };
    mxa::Storyboard infoStoryboard_{ nullptr };
    mxa::Storyboard bottomStoryboard_{ nullptr };
    mxa::Storyboard zoomSliderStoryboard_{ nullptr };
    mxa::Storyboard zoomMenuStoryboard_{ nullptr };
    mxa::Storyboard zoomHudStoryboard_{ nullptr };
    mxa::Storyboard flipStoryboard_{ nullptr };
    mxa::Storyboard edgeStoryboard_{ nullptr };
    mxm::CompositeTransform swapTransform_{ nullptr };
    mxm::TranslateTransform bottomShift_{ nullptr };
    mxm::CompositeTransform chromeBottomShift_{ nullptr };
    mxm::CompositeTransform zoomMenuTransform_{ nullptr };
    mxm::CompositeTransform infoTransform_{ nullptr };

    mxd::DispatcherQueueTimer chromeTimer_{ nullptr };
    mxd::DispatcherQueueTimer zoomHudTimer_{ nullptr };
    mxd::DispatcherQueueTimer zoomAnimTimer_{ nullptr };
    mxd::DispatcherQueueTimer zoomMenuAnimTimer_{ nullptr };
    mxd::DispatcherQueueTimer metadataTimer_{ nullptr };
    mxd::DispatcherQueueTimer transitionGuardTimer_{ nullptr };
    mxd::DispatcherQueueTimer ambientTimer_{ nullptr };
    mxd::DispatcherQueueTimer emptyHoverTimer_{ nullptr };
    mxd::DispatcherQueueTimer loadingDelayTimer_{ nullptr };
    mxd::DispatcherQueueTimer postPresentTimer_{ nullptr };

    // 视图与动效状态
    std::wstring gridStyleSetting_ = L"immersive";     // immersive / aspect / file
    std::wstring motionPreset_ = L"balanced";          // fluid / balanced / speed
    bool reduceMotionSetting_ = false;
    bool followSystemMotion_ = true;
    bool glassEnabledSetting_ = true;
    bool ambientEnabledSetting_ = true;
    std::wstring canvasBackdropSetting_ = L"auto";     // auto / cinema / lightbox / ambient
    std::wstring viewerHeaderMode_ = L"auto";          // auto / file
    bool showFilenamesSetting_ = false;
    std::wstring defaultOpenMode_ = L"grid";           // grid / single
    std::wstring wheelModeSetting_ = L"anchor";        // anchor / fine
    int autoHideSeconds_ = 4;
    std::wstring filmstripModeSetting_ = L"always";    // always / auto / off
    std::wstring filmstripSizeSetting_ = L"medium";    // small / medium / large
    bool restoreProgressSetting_ = true;
    std::wstring defaultZoomSetting_ = L"fit";         // fit / actual
    shijing::ui::fluid::MotionProfile motionProfile_{};
    bool highContrastPalette_ = false;
    bool themeAppliedOnce_ = false;
    bool appliedThemeDark_ = false;
    bool appliedHighContrast_ = false;
    bool appliedGlass_ = false;
    bool chromeVisible_ = true;
    bool chromeHover_ = false;
    bool sideNavVisible_ = false;
    bool chromeFocusHold_ = false;
    bool lastInputWasKeyboard_ = false;
    bool filmstripOn_ = true;
    bool filmstripQuickForced_ = false;
    bool zoomSliderRevealed_ = false;
    bool zoomMenuOpen_ = false;
    bool gridFadingForOpen_ = false;
    bool suppressTransition_ = false;
    bool pendingCloseTransition_ = false;
    bool viewerModeActive_ = false;
    bool filmstripTempShown_ = false;
    bool viewerBottomHover_ = false;
    bool loadingChipForced_ = false;
    double loadingBeganAtMs_ = 0.0;
    bool openedFromGallery_ = false;
    double lastMetadataAtMs_ = -1000.0;
    bool sidebarWasOpenBeforeViewer_ = false;
    bool sidebarAutoCollapsedForViewer_ = false;
    double lastViewerPointerX_ = -10000.0;
    double lastViewerPointerY_ = -10000.0;
    bool clockChromeWake_ = false;
    bool quickAsBrowser_ = false;
    int previewedIndex_ = -1;
    std::uint64_t lastFilmstripScrubMs_ = 0.0;
    double lastChromeWakeMs_ = 0.0;
    double lastEdgeBounceMs_ = -1000.0;
    std::wstring lastGridStyleMenu_ = L"";

    // 转场状态
    bool transitionActive_ = false;
    bool transitionOpening_ = false;
    bool transitionStoryboardDone_ = false;
    bool transitionFrameReady_ = false;
    int transitionIndex_ = -1;
    std::uint64_t transitionSerial_ = 0;
    winrt::Windows::Foundation::Rect transitionFromRect_{};
    winrt::Windows::Foundation::Rect transitionToRect_{};

    // 翻图 / 缩打动效
    int pendingFlipDirection_ = 0;
    double lastFlipStartMs_ = -1000.0;
    bool zoomAnimating_ = false;
    double zoomAnimFromMs_ = 0.0;
    double zoomAnimFromScale_ = 1.0;
    double zoomAnimToScale_ = 1.0;
    double zoomAnimPx_ = 0.0;
    double zoomAnimPy_ = 0.0;
    bool zoomAnimFitAtEnd_ = false;
    double zoomHudBaseScale_ = 0.0;
    int zoomHudSerial_ = 0;

    // 环境光过渡
    shijing::ui::RenderColor ambientTopCur_{0,0,0,0};
    shijing::ui::RenderColor ambientBottomCur_{0,0,0,0};
    shijing::ui::RenderColor ambientGlowCur_{0,0,0,0};
    shijing::ui::RenderColor ambientTopFrom_{0,0,0,0};
    shijing::ui::RenderColor ambientBottomFrom_{0,0,0,0};
    shijing::ui::RenderColor ambientGlowFrom_{0,0,0,0};
    double ambientAnimFromMs_ = 0.0;
    bool ambientAnimating_ = false;
    std::uint64_t ambientFrameStamp_ = 0;
    std::uint64_t ambientSerial_ = 0;

    // 元数据
    shijing::imaging::PhotoMetadataInfo photoMeta_{};
    std::wstring photoMetaPath_;
    std::uint64_t photoMetaSerial_ = 0;
    std::uint64_t photoMetaSelectionSerial_ = 0;
    bool photoMetaPending_ = false;
    std::unordered_map<std::wstring, mxc::Button> infoExtraRows_;
    std::unordered_map<std::wstring, mxc::TextBlock> infoExtraValues_;
    mxc::StackPanel infoShootingSection_{ nullptr };
    mxc::StackPanel infoProSection_{ nullptr };
    mxc::TextBlock infoHeroTitle_{ nullptr };
    mxc::TextBlock infoHeroSub_{ nullptr };
    mxc::Grid emptyPhotoStack_{ nullptr };
    mxc::StackPanel emptyRecentPanel_{ nullptr };
    mxc::Border emptyRecentStrip_{ nullptr };

    // 自动化测试通道
    bool automationEnabled_ = false;
    std::wstring automationDir_;
    std::int64_t automationLastSeq_ = 0;
    mxd::DispatcherQueueTimer automationTimer_{ nullptr };

    // 窗口委托所需的弱引用类型由 WindowT 提供；get_weak() 在成员函数中使用。
};
