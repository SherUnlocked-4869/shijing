#pragma once

#include "AppTypes.h"
#include "Files/FolderService.h"
#include "Imaging/DecodeService.h"
#include "LibraryStore.h"
#include "Rendering/CanvasRenderer.h"
#include "Ui/Theme.h"
#include "Ui/Ui.h"
#include "Widgets/ImageGrid.h"
#include "Widgets/ThumbnailStrip.h"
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
    void OnFitResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::wstring& cacheKey, bool cacheHit);
    void OnDetailResult(shijing::Ticket ticket, shijing::imaging::DecodeOutcome outcome, const std::wstring& cacheKey);
    void OnPrefetchResult(std::uint64_t session, const std::wstring& cacheKey, const shijing::imaging::DecodeOutcome& outcome);
    bool PresentFrame(const std::shared_ptr<shijing::DecodedFrame>& frame, const shijing::Ticket& ticket,
                      shijing::DecodeQuality quality, bool cacheHit, double startedAtMs);
    void HandleFitFailure(const shijing::ViewerError& error);
    void OnResizeDebounce();
    void OnProgressDebounce();

    std::wstring MakeCacheKey(const shijing::FileEntry& entry, shijing::DecodeQuality quality,
                              std::uint32_t tw, std::uint32_t th) const;
    std::shared_ptr<shijing::DecodedFrame> CacheGet(const std::wstring& key);
    void CachePut(const std::wstring& key, std::shared_ptr<shijing::DecodedFrame> frame);
    void CacheClear();

    // ---------- 缩略图 ----------
    void RequestThumbnail(const shijing::FileEntry& entry, std::uint32_t tw, std::uint32_t th,
                          shijing::ui::ThumbnailCallback callback);
    mxm::ImageSource MakeSoftwareBitmapSource(const shijing::DecodedFrame& frame);
    void TrimThumbnailCache();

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
    void FocusMain();
    void OpenImagePicker();
    void OpenFolderPicker();
    void OnFilesPicked(const std::vector<std::wstring>& files);
    void OnFolderPicked(const std::wstring& dir);
    void OnDragOver(const winrt::Windows::Foundation::IInspectable&, mx::DragEventArgs const& e);
    void OnDrop(const winrt::Windows::Foundation::IInspectable&, mx::DragEventArgs const& e);
    void HandleDroppedItems(const std::vector<winrt::Windows::Storage::IStorageItem>& items);
    void OnRefreshCommand();
    void ToggleFullscreen();
    void EnterFullscreen();
    void ExitFullscreen();
    void ToggleInfo();
    void UpdateInfoPanel();
    void ToggleFavoriteCurrent();
    void OpenInExplorer();
    void ShowMoreMenu(const mx::FrameworkElement& anchor);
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
    bool QuickLook() const { return options_.windowMode == shijing::WindowMode::QuickLook; }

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
    mxc::Border bottomBar_{ nullptr };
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
    std::unordered_set<std::wstring> prefetchInFlight_;
    mxd::DispatcherQueueTimer resizeTimer_{ nullptr };
    mxd::DispatcherQueueTimer watchTimer_{ nullptr };
    bool resizeTimerRunning_ = false;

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

    // CPU 帧缓存（64 MiB 软上限）
    std::unordered_map<std::wstring, std::shared_ptr<shijing::DecodedFrame>> frameCache_;
    std::list<std::wstring> frameCacheLru_;
    std::size_t frameCacheBytes_ = 0;
    static constexpr std::size_t kFrameCacheCap = 64u * 1024u * 1024u;

    // 缩略图缓存与去重
    std::unordered_map<std::wstring, mxm::ImageSource> thumbSources_;
    std::unordered_map<std::wstring, ThumbPending> thumbPending_;
    std::list<std::wstring> thumbLru_;
    static constexpr std::size_t kThumbCacheMax = 260;

    // 视觉/布局状态
    bool quickBarShown_ = false;
    bool infoVisible_ = false;
    bool fullscreen_ = false;
    winrt::Windows::Foundation::Rect savedWindowRect_{ 0, 0, 1180, 760 };
    bool savedMaximized_ = false;
    double lastInputActivityMs_ = 0.0;
    double firstOpenAtMs_ = 0.0;
    std::wstring lastLoadingText_;

    // 模态对话框
    mxc::Grid dialogLayer_{ nullptr };
    mxc::Border dialogCard_{ nullptr };
    mxc::StackPanel dialogBody_{ nullptr };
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
    std::optional<std::wstring> startupRestoreDir_;

    // 自动化测试通道
    bool automationEnabled_ = false;
    std::wstring automationDir_;
    std::int64_t automationLastSeq_ = 0;
    mxd::DispatcherQueueTimer automationTimer_{ nullptr };

    // 窗口委托所需的弱引用类型由 WindowT 提供；get_weak() 在成员函数中使用。
};
