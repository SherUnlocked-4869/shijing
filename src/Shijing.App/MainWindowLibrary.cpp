#include "pch.h"
#include "MainWindow.h"

#include <shellapi.h>

#include <algorithm>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <sstream>
#include <thread>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Microsoft::UI::Xaml::Automation;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::ApplicationModel::DataTransfer;
using namespace shijing::storage;
using namespace shijing::ui;
using namespace shijing::ui::fluid;

namespace {
GridLength Px(double v) { return GridLength(v, GridUnitType::Pixel); }
GridLength Star() { return GridLength(1.0, GridUnitType::Star); }
StackPanel MakeStackInline(bool horizontal, double spacing) {
    StackPanel sp;
    sp.Orientation(horizontal ? Orientation::Horizontal : Orientation::Vertical);
    sp.Spacing(spacing);
    return sp;
}
void AddRow(Grid const& g, GridLength h) { RowDefinition r; r.Height(h); g.RowDefinitions().Append(r); }
void AddCol(Grid const& g, GridLength w) { ColumnDefinition c; c.Width(w); g.ColumnDefinitions().Append(c); }

std::string wideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}
std::wstring trimWs(std::wstring s) {
    const auto notSpace = [](wchar_t c) { return c != L' ' && c != L'\t' && c != L'\r' && c != L'\n'; };
    while (!s.empty() && !notSpace(s.front())) s.erase(s.begin());
    while (!s.empty() && !notSpace(s.back())) s.pop_back();
    return s;
}
bool samePathKey(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || b.empty()) return false;
    return LibraryStore::normalizePathKey(a) == LibraryStore::normalizePathKey(b);
}
Button MakeSecondaryDialogButton(const wchar_t* glyph, const std::wstring& text, const std::wstring& name) {
    auto b = makeTextButton(glyph, text.c_str(), name.c_str(), L"");
    b.Padding(Thickness{ 14, 7, 14, 7 });
    b.MinHeight(36);
    b.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
    b.BorderThickness(Thickness{ 1, 1, 1, 1 });
    setRole(b, L"bg:card|bd:border|fg:primary");
    return b;
}
} // namespace

// ============================================================ 存储初始化与设置

void MainWindow::InitStorage() {
    if (options_.noStorage) return;
    std::wstring base;
    wchar_t buf[1024]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 1023);
    if (n > 0 && n < 1023) base = buf;
    if (base.empty()) {
        storeReady_ = false;
        storeWarned_ = true;
        return;
    }
    std::error_code ec;
    const std::filesystem::path appDir = std::filesystem::path(base) / L"Shijing";
    std::filesystem::create_directories(appDir, ec);
    std::string err;
    if (!store_.open((appDir / L"library.db").wstring(), &err)) {
        storeReady_ = false;
        storeWarned_ = true;
        return;
    }
    storeReady_ = true;
    settings_ = store_.loadSettings(&err);
    themeSetting_ = utf8ToWide(settings_.theme);
    if (themeSetting_ != L"light" && themeSetting_ != L"dark") themeSetting_ = L"system";
    backgroundSetting_ = utf8ToWide(settings_.background);
    if (backgroundSetting_ != L"white" && backgroundSetting_ != L"black") backgroundSetting_ = L"checkerboard";
    // 新默认悬浮侧栏约 218 DIP；若旧库已有宽度设置则原样保留并夹紧到新范围。
    const bool hasSavedSidebar = store_.getSetting("sidebarWidthDip", &err).has_value();
    sidebarWidthDip_ = std::clamp(hasSavedSidebar ? settings_.sidebarWidthDip : 218.0, 184.0, 320.0);
    LoadFluidSettings();
    UpdateSidebarLayout();
    historyOperationEpoch_ = settings_.historyEpoch;
    try {
        if (themeSetting_ == L"light") root_.RequestedTheme(ElementTheme::Light);
        else if (themeSetting_ == L"dark") root_.RequestedTheme(ElementTheme::Dark);
        else root_.RequestedTheme(ElementTheme::Default);
    } catch (...) {}
    startupRestoreDir_.reset();
    if (restoreProgressSetting_ && settings_.lastBrowserFolderId.has_value()) {
        if (auto rec = store_.findFolderById(*settings_.lastBrowserFolderId, &err)) startupRestoreDir_ = rec->path;
    }
    RefreshSidebarData();
    ApplyThemeToUi();
}

void MainWindow::InitThumbnailDiskCache() {
    thumbDiskCache_.reset();
    if (options_.noStorage) return; // --no-storage：完全不落盘，state 中 enabled/ready/bytes 均为 0
    try {
        thumbDiskCache_ = std::make_shared<shijing::cache::DiskThumbnailCache>(
            shijing::cache::DiskThumbnailCache::defaultRoot(),
            shijing::cache::kDiskThumbnailCacheCapBytes);
        // 设置已在 InitStorage 读取；关闭时保留索引/占用但不读不写，再次启用会 scan。
        thumbDiskCache_->setEnabled(settings_.diskCacheEnabled);
    } catch (...) {
        thumbDiskCache_.reset();
    }
}

void MainWindow::LoadStateForOpenFolder() {
    if (startupRestoreDir_.has_value() && !startupRestoreDir_->empty()) {
        const std::wstring dir = normalizeDisplayPath(*startupRestoreDir_);
        if (isDirectoryPath(dir)) {
            OpenFolder(dir, false);
            return;
        }
        // 上次目录离线：保留启动指针与进度，显示恢复入口。
        CancelFrameJobs();
        CancelPrefetchJobs();
        StopWatcher();
        ++folderSerial_;
        activeFolderSession_ = folderSerial_;
        entries_.clear();
        entriesComplete_ = true;
        accessible_ = false;
        selectedIndex_ = -1;
        presentedIndex_ = -1;
        presentedIsError_ = false;
        hasCurrentFrame_ = false;
        loadingTarget_ = false;
        loadingDetail_ = false;
        detailFailed_ = false;
        refreshingFit_ = false;
        errorContext_ = ErrorContext::None;
        currentDir_ = dir;
        emptyKind_ = EmptyKind::Offline;
        if (renderer_.hasFrame()) renderer_.clearFrame();
        fallbackImage_.Source(nullptr);
        fallbackSource_ = nullptr;
        RefreshListWidgets();
        UpdateAllUi();
        return;
    }
    ShowInitialEmpty();
}

std::int64_t MainWindow::NextOperationMs() {
    std::int64_t now = epochMs();
    if (now <= lastOperationMs_) now = lastOperationMs_ + 1;
    lastOperationMs_ = now;
    return now;
}

void MainWindow::SaveProgressNow() {
    if (progressTimer_) progressTimer_.Stop();
    if (!storeReady_ || QuickLook() || tempList_ || currentDir_.empty()) return;
    if (!entriesComplete_ || selectedIndex_ < 0) return;
    if (currentFolderId_ < 0) return;
    BrowseStateRecord st;
    st.mode = gridMode_ ? L"grid" : L"single";
    st.sortBy = sort_.field == shijing::SortField::Modified ? L"modified" : (sort_.field == shijing::SortField::Size ? L"size" : L"name");
    st.descending = sort_.descending;
    if (const auto* e = SelectedEntry()) {
        st.currentFileKey = e->revision.identityKey;
        st.currentRel = e->revision.relativePath;
    }
    st.lastIndex = std::max<std::int64_t>(0, selectedIndex_);
    st.hasLastIndex = true;
    // 网格锚点：保存“顶部可见行首项”的相对路径与相对其行顶的偏移（DIP），恢复时按当前列数重算行顶。
    if (gridMode_) {
        const int anchorIdx = grid_.topAnchorIndex();
        if (anchorIdx >= 0 && anchorIdx < static_cast<int>(entries_.size())) {
            st.gridAnchorRel = entries_[static_cast<std::size_t>(anchorIdx)].revision.relativePath;
            st.gridOffsetDip = grid_.topAnchorOffsetDip();
        } else {
            if (const auto* e = SelectedEntry()) st.gridAnchorRel = e->revision.relativePath;
            st.gridOffsetDip = grid_.verticalOffset();
        }
    } else {
        if (const auto* e = SelectedEntry()) st.gridAnchorRel = e->revision.relativePath;
        st.gridOffsetDip = 0.0;
    }
    st.changedMs = lastOperationMs_ > 0 ? lastOperationMs_ : NextOperationMs();
    std::string err;
    bool written = false;
    if (!store_.putBrowseState(currentFolderId_, st, &written, &err)) {
        if (!storeWarned_) {
            storeWarned_ = true;
            ShowToast(L"浏览进度未能保存，原图片不受影响");
        }
    }
}

void MainWindow::RefreshSidebarData() {
    if (storeReady_) {
        std::string err;
        favorites_ = store_.listFavorites(&err);
        recents_ = store_.listRecent(20, &err);
    } else {
        favorites_.clear();
        recents_.clear();
    }
    RebuildSidebar();
    UpdateFavoriteButton();
}

void MainWindow::EnsureFolderVisit() {
    if (!storeReady_ || tempList_ || QuickLook() || currentDir_.empty() || folderVisitDone_) return;
    folderVisitDone_ = true;
    std::string err;
    bool recorded = false;
    auto rec = store_.touchFolderForVisit(currentDir_, L"", epochMs(), historyOperationEpoch_, settings_.historyEnabled, &recorded, &err);
    if (rec) {
        currentFolderId_ = rec->id;
        if (recorded) {
            store_.setLastBrowserFolder(currentFolderId_, &err);
            settings_.lastBrowserFolderId = currentFolderId_;
        }
    } else if (err.empty()) {
        currentFolderId_ = -1;
        // 历史已关闭或已被其它窗口清除：同步最新纪元。
        if (auto fresh = store_.loadSettings(&err); err.empty()) {
            settings_.historyEpoch = fresh.historyEpoch;
            settings_.historyEnabled = fresh.historyEnabled;
            historyOperationEpoch_ = fresh.historyEpoch;
        }
    } else if (!storeWarned_) {
        storeWarned_ = true;
        ShowToast(L"浏览记录暂不可用，本次会话仍可正常看图");
    }
}

void MainWindow::UpdateFolderCount() {
    if (!storeReady_ || tempList_ || QuickLook() || currentFolderId_ < 0 || !entriesComplete_ || !accessible_) return;
    std::string err;
    if (store_.setFolderCount(currentFolderId_, static_cast<std::int64_t>(entries_.size()), &err)) {
        RefreshSidebarData();
    }
}

// ============================================================ 侧栏


void MainWindow::BuildSidebar() {
    sidebarHost_ = Border{};
    sidebarHost_.Width(218);
    sidebarHost_.CornerRadius(CornerRadius{ kSidebarRadius, kSidebarRadius, kSidebarRadius, kSidebarRadius });
    sidebarHost_.BorderThickness(Thickness{ 1, 1, 1, 1 });
    sidebarHost_.BorderBrush(makeBrush(palette_.glassStroke));
    sidebarHost_.Background(makeGlassBrush(palette_, 1));
    sidebarHost_.Tag(box_value(hstring(L"bg:glasssoft|bd:glassstroke")));
    sidebarHost_.Padding(Thickness{ 0, 0, 0, 0 });

    Grid layout;
    AddRow(layout, GridLength(0.0, GridUnitType::Auto));
    AddRow(layout, GridLength(1.0, GridUnitType::Star));
    AddRow(layout, GridLength(0.0, GridUnitType::Auto));

    // 顶部身份区：克制的小标记，不与顶部悬浮胶囊争夺注意力。
    Grid header;
    header.Padding(Thickness{ 16, 16, 12, 8 });
    AddCol(header, GridLength(0.0, GridUnitType::Auto));
    AddCol(header, GridLength(1.0, GridUnitType::Star));
    Border mark;
    mark.Width(24); mark.Height(24);
    mark.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    mark.Background(makeBrush(palette_.accent));
    mark.Tag(box_value(hstring(L"bg:accent")));
    auto markIcon = makeGlyphIcon(L"\uE8B9", 13, L"fg:onaccent");
    markIcon.HorizontalAlignment(HorizontalAlignment::Center);
    markIcon.VerticalAlignment(VerticalAlignment::Center);
    mark.Child(markIcon);
    header.Children().Append(mark);
    auto appTitle = makeText(L"图库", 14, L"fg:primary", true);
    appTitle.Margin(Thickness{ 8, 0, 0, 0 });
    Grid::SetColumn(appTitle, 1);
    header.Children().Append(appTitle);
    Grid::SetRow(header, 0);
    layout.Children().Append(header);

    ScrollViewer scroller;
    scroller.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroller.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
    scroller.VerticalScrollMode(ScrollMode::Enabled);
    StackPanel content;
    content.Padding(Thickness{ 9, 4, 9, 12 });
    content.Spacing(2);

    auto makeQuickAction = [&](const wchar_t* glyph, const wchar_t* label, const wchar_t* automation, std::function<void()> action) {
        Button b;
        b.HorizontalAlignment(HorizontalAlignment::Stretch);
        b.HorizontalContentAlignment(HorizontalAlignment::Left);
        b.Height(36);
        b.MinHeight(36);
        b.Padding(Thickness{ 10, 5, 10, 5 });
        b.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
        b.BorderThickness(Thickness{ 0, 0, 0, 0 });
        b.Background(makeBrush(withAlpha(palette_.primary, 0)));
        b.Tag(box_value(hstring(L"bg:transparent|fg:primary")));
        StackPanel sp = MakeStackInline(true, 9);
        sp.VerticalAlignment(VerticalAlignment::Center);
        sp.Children().Append(makeGlyphIcon(glyph, 17, L"fg:primary"));
        sp.Children().Append(makeText(label, 13, L"fg:primary"));
        b.Content(sp);
        setAutomationName(b, automation);
        b.UseSystemFocusVisuals(true);
        b.Click([action = std::move(action)](auto&&, auto&&) { action(); });
        return b;
    };
    content.Children().Append(makeQuickAction(L"\uE8E5", L"打开图片", L"打开图片", [this]() { OpenImagePicker(); }));
    content.Children().Append(makeQuickAction(L"\uE838", L"打开文件夹", L"打开文件夹", [this]() { OpenFolderPicker(); }));

    TextBlock favHeader = makeText(L"收藏", 11.5, L"fg:secondary", true);
    favHeader.Margin(Thickness{ 10, 14, 8, 4 });
    content.Children().Append(favHeader);
    favListPanel_ = StackPanel{};
    favListPanel_.Spacing(2);
    content.Children().Append(favListPanel_);
    favEmptyHint_ = makeText(L"还没有收藏的文件夹。\n浏览时按 Ctrl+D 即可收藏。", 12, L"fg:muted");
    favEmptyHint_.TextWrapping(TextWrapping::Wrap);
    favEmptyHint_.LineHeight(18);
    favEmptyHint_.Margin(Thickness{ 10, 2, 10, 8 });
    content.Children().Append(favEmptyHint_);

    recentHeader_ = makeText(L"最近访问", 11.5, L"fg:secondary", true);
    recentHeader_.Margin(Thickness{ 10, 14, 8, 4 });
    content.Children().Append(recentHeader_);
    recentListPanel_ = StackPanel{};
    recentListPanel_.Spacing(2);
    content.Children().Append(recentListPanel_);
    recentEmptyHint_ = makeText(L"最近打开的文件夹会出现在这里。", 12, L"fg:muted");
    recentEmptyHint_.TextWrapping(TextWrapping::Wrap);
    recentEmptyHint_.LineHeight(18);
    recentEmptyHint_.Margin(Thickness{ 10, 2, 10, 8 });
    content.Children().Append(recentEmptyHint_);

    scroller.Content(content);
    Grid::SetRow(scroller, 1);
    layout.Children().Append(scroller);

    Border footer;
    footer.Padding(Thickness{ 9, 8, 9, 10 });
    Button settingsBtn;
    settingsBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
    settingsBtn.HorizontalContentAlignment(HorizontalAlignment::Left);
    settingsBtn.Padding(Thickness{ 10, 8, 10, 8 });
    settingsBtn.MinHeight(38);
    settingsBtn.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    settingsBtn.BorderThickness(Thickness{ 0, 0, 0, 0 });
    settingsBtn.Background(makeBrush(withAlpha(palette_.primary, 0)));
    settingsBtn.Tag(box_value(hstring(L"bg:transparent|fg:primary")));
    StackPanel sp = MakeStackInline(true, 9);
    sp.VerticalAlignment(VerticalAlignment::Center);
    sp.Children().Append(makeGlyphIcon(L"\uE713", 16, L"fg:primary"));
    sp.Children().Append(makeText(L"设置", 13, L"fg:primary"));
    settingsBtn.Content(sp);
    setAutomationName(settingsBtn, L"设置");
    setToolTip(settingsBtn, L"设置与快捷键 (Ctrl+,)");
    settingsBtn.UseSystemFocusVisuals(true);
    AutomationProperties::SetHelpText(settingsBtn, hstring(L"打开设置与快捷键"));
    settingsBtn.Click([this](auto&&, auto&&) { OpenSettings(); });
    footer.Child(settingsBtn);
    Grid::SetRow(footer, 2);
    layout.Children().Append(footer);

    Grid host;
    host.Children().Append(layout);
    sidebarGrip_ = Border{};
    sidebarGrip_.Width(9);
    sidebarGrip_.HorizontalAlignment(HorizontalAlignment::Right);
    sidebarGrip_.VerticalAlignment(VerticalAlignment::Stretch);
    sidebarGrip_.Background(makeBrush(withAlpha(palette_.primary, 1)));
    sidebarGrip_.Tag(box_value(hstring(L"bg:transparent")));
    AutomationProperties::SetName(sidebarGrip_, hstring(L"调整侧栏宽度"));
    AutomationProperties::SetHelpText(sidebarGrip_, hstring(L"按住左右拖动调整侧栏宽度（184–320 DIP），松开后保存"));
    sidebarGrip_.PointerPressed([this](auto&&, PointerRoutedEventArgs const& e) {
        if (sidebarOverlay_ || sidebarResizing_ || !root_) return;
        const auto pt = e.GetCurrentPoint(root_);
        sidebarResizing_ = true;
        sidebarResizePointerId_ = e.Pointer().PointerId();
        sidebarResizeStartX_ = pt.Position().X;
        sidebarResizeStartWidth_ = sidebarWidthDip_;
        try { sidebarGrip_.CapturePointer(e.Pointer()); } catch (...) {}
        e.Handled(true);
    });
    sidebarGrip_.PointerMoved([this](auto&&, PointerRoutedEventArgs const& e) {
        if (!sidebarResizing_ || e.Pointer().PointerId() != sidebarResizePointerId_ || !root_) return;
        const auto pt = e.GetCurrentPoint(root_);
        const double next = std::clamp(sidebarResizeStartWidth_ + (pt.Position().X - sidebarResizeStartX_), 184.0, 320.0);
        SetSidebarWidthDip(next, false);
        e.Handled(true);
    });
    sidebarGrip_.PointerReleased([this](auto&&, PointerRoutedEventArgs const& e) {
        if (!sidebarResizing_ || e.Pointer().PointerId() != sidebarResizePointerId_) return;
        sidebarResizing_ = false;
        try { sidebarGrip_.ReleasePointerCapture(e.Pointer()); } catch (...) {}
        SetSidebarWidthDip(sidebarWidthDip_, true);
    });
    sidebarGrip_.PointerCanceled([this](auto&&, PointerRoutedEventArgs const&) {
        if (!sidebarResizing_) return;
        sidebarResizing_ = false;
        SetSidebarWidthDip(sidebarWidthDip_, true);
    });
    sidebarGrip_.PointerCaptureLost([this](auto&&, PointerRoutedEventArgs const&) {
        if (!sidebarResizing_) return;
        sidebarResizing_ = false;
        SetSidebarWidthDip(sidebarWidthDip_, true);
    });
    host.Children().Append(sidebarGrip_);
    sidebarHost_.Child(host);
}

void MainWindow::UpdateSidebarLayout() {
    if (!sidebarHost_) return;
    const bool quick = QuickLook();
    const bool narrow = rootWidthDip_ < 800.0;
    if (narrow && !sidebarNarrowInitialized_) {
        sidebarNarrowInitialized_ = true;
        if (!viewerModeActive_ && !quick) sidebarOpen_ = false;
    }
    if (!narrow) sidebarNarrowInitialized_ = false;
    sidebarOverlay_ = narrow;
    const bool visible = !quick && sidebarOpen_;
    sidebarHost_.HorizontalAlignment(HorizontalAlignment::Left);
    sidebarHost_.VerticalAlignment(VerticalAlignment::Stretch);
    sidebarHost_.Margin(Thickness{ 12, 64, 0, 12 });
    sidebarHost_.Visibility(visible ? Visibility::Visible : Visibility::Collapsed);
    if (sidebarGrip_) sidebarGrip_.Visibility((visible && !narrow) ? Visibility::Visible : Visibility::Collapsed);
    if (sidebarScrim_) sidebarScrim_.Visibility((visible && narrow) ? Visibility::Visible : Visibility::Collapsed);
    if (narrow) {
        sidebarHost_.Width(std::min(286.0, std::max(224.0, rootWidthDip_ - 24.0)));
        Canvas::SetZIndex(sidebarHost_, 21);
        if (sidebarScrim_) Canvas::SetZIndex(sidebarScrim_, 20);
    } else {
        sidebarHost_.Width(sidebarWidthDip_);
        Canvas::SetZIndex(sidebarHost_, 21);
    }
    if (gridHost_) {
        const double leftInset = (gridMode_ && visible && !narrow) ? (sidebarWidthDip_ + 24.0) : 0.0;
        gridHost_.Margin(Thickness{ leftInset, 54.0, 0.0, 0.0 });
    }
}

void MainWindow::ToggleSidebar() {
    if (QuickLook()) return;
    NoteUserActivity();
    sidebarOpen_ = !sidebarOpen_;
    if (sidebarHost_) sidebarHost_.Opacity(1);
    if (sidebarScrim_) sidebarScrim_.Opacity(1);
    UpdateSidebarLayout();
    if (sidebarOpen_) WakeChrome(false);
    FocusMain();
}

Grid MainWindow::BuildSidebarRow(const FolderRecord& record, bool isFavorite) {
    const bool current = samePathKey(record.path, currentDir_);
    const bool offline = !isDirectoryPath(record.path);
    const std::wstring displayName = record.alias.empty() ? fileNameOf(record.path) : record.alias;
    const std::wstring key = LibraryStore::normalizePathKey(record.path);

    Grid row;
    row.Height(42);
    row.Margin(Thickness{ 0, 2, 0, 2 });
    row.AllowDrop(isFavorite);
    AddCol(row, GridLength(isFavorite ? 14.0 : 0.0, GridUnitType::Pixel));
    AddCol(row, GridLength(3.0, GridUnitType::Pixel));
    AddCol(row, GridLength(34.0, GridUnitType::Pixel));
    AddCol(row, GridLength(1.0, GridUnitType::Star));
    AddCol(row, GridLength(0.0, GridUnitType::Auto));
    AddCol(row, GridLength(28.0, GridUnitType::Pixel));

    auto beginDrag = [id = record.id](UIElement const&, DragStartingEventArgs const& args) {
        try {
            args.Data().SetText(hstring(L"shijing-favorite:" + std::to_wstring(id)));
            args.AllowedOperations(DataPackageOperation::Move);
        } catch (...) {}
    };
    if (isFavorite) {
        Border handle;
        handle.Width(14);
        handle.HorizontalAlignment(HorizontalAlignment::Stretch);
        handle.VerticalAlignment(VerticalAlignment::Stretch);
        handle.Background(makeBrush(withAlpha(palette_.primary, 1)));
        handle.CanDrag(true);
        handle.DragStarting(beginDrag);
        auto grip = makeGlyphIcon(L"\uE700", 9, L"fg:muted");
        grip.HorizontalAlignment(HorizontalAlignment::Center);
        grip.VerticalAlignment(VerticalAlignment::Center);
        grip.IsHitTestVisible(false);
        AutomationProperties::SetName(handle, hstring(L"拖动排序收藏：" + displayName));
        AutomationProperties::SetHelpText(handle, hstring(L"按住并拖动到列表中的新位置；也可在右键菜单中上移或下移"));
        handle.Child(grip);
        Grid::SetColumn(handle, 0);
        row.Children().Append(handle);
    }

    Button hit;
    hit.HorizontalAlignment(HorizontalAlignment::Stretch);
    hit.VerticalAlignment(VerticalAlignment::Stretch);
    hit.Padding(Thickness{ 0, 0, 0, 0 });
    hit.CornerRadius(CornerRadius{ 11, 11, 11, 11 });
    hit.BorderThickness(Thickness{ 0, 0, 0, 0 });
    hit.Background(makeBrush(current ? palette_.selected : withAlpha(palette_.primary, 0)));
    setRole(hit, current ? L"bg:selected|fg:primary" : L"bg:transparent|fg:primary");
    setAutomationName(hit, (current ? L"当前文件夹：" : L"打开文件夹：") + displayName + (offline ? L"，离线" : L""));
    setToolTip(hit, record.path + (record.alias.empty() ? L"" : L"\n别名：" + record.alias));
    AutomationProperties::SetHelpText(hit, hstring(offline ? L"文件夹当前离线。可在右键菜单或“重新关联…”中指向新的位置。" : L"按 Enter 打开这个文件夹"));
    hit.UseSystemFocusVisuals(true);
    hit.CanDrag(isFavorite);
    if (isFavorite) hit.DragStarting(beginDrag);
    hit.AllowDrop(isFavorite);
    hit.DragOver([this](auto&&, DragEventArgs const& e) {
        try {
            e.AcceptedOperation(DataPackageOperation::Move);
            e.DragUIOverride().Caption(L"重新排序收藏");
            e.Handled(true);
        } catch (...) {}
    });
    hit.Drop([this, record, row](IInspectable const&, DragEventArgs const& e) {
        try {
            if (!e.DataView().Contains(StandardDataFormats::Text())) return;
            auto deferral = e.GetDeferral();
            auto weak = get_weak();
            auto queue = dispatcher_;
            const double y = e.GetPosition(row).Y;
            const double h = row.ActualHeight() > 1.0 ? row.ActualHeight() : 36.0;
            auto op = e.DataView().GetTextAsync();
            op.Completed([weak, queue, record, y, h, deferral](IAsyncOperation<hstring> const& async, AsyncStatus status) mutable {
                std::wstring text;
                try { if (status == AsyncStatus::Completed) text = async.GetResults().c_str(); } catch (...) {}
                queue.TryEnqueue([weak, text = std::move(text), record, y, h]() {
                    if (auto self = weak.get()) {
                        int rowIndex = -1;
                        for (std::size_t i = 0; i < self->favorites_.size(); ++i) {
                            if (self->favorites_[i].id == record.id) { rowIndex = static_cast<int>(i); break; }
                        }
                        if (rowIndex < 0) return;
                        const int slot = rowIndex + ((y > h * 0.5) ? 1 : 0);
                        self->HandleFavoriteDrop(text, slot);
                    }
                });
                try { deferral.Complete(); } catch (...) {}
            });
        } catch (...) {}
    });
    Grid::SetColumnSpan(hit, 6);
    row.Children().Append(hit);
    hit.Click([this, record](auto&&, auto&&) { OpenFolderFromSidebar(record); });

    Border accent;
    accent.Width(3);
    accent.Height(18);
    accent.CornerRadius(CornerRadius{ 1.5, 1.5, 1.5, 1.5 });
    accent.HorizontalAlignment(HorizontalAlignment::Left);
    accent.VerticalAlignment(VerticalAlignment::Center);
    accent.Background(makeBrush(palette_.accent));
    accent.Tag(box_value(hstring(L"bg:accent")));
    accent.IsHitTestVisible(false);
    accent.Visibility(Visibility::Collapsed);
    Grid::SetColumn(accent, 1);
    row.Children().Append(accent);

    Border cover;
    cover.Width(30); cover.Height(30);
    cover.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
    cover.Background(makeBrush(palette_.subtle));
    cover.VerticalAlignment(VerticalAlignment::Center);
    cover.HorizontalAlignment(HorizontalAlignment::Center);
    cover.IsHitTestVisible(false);
    Grid coverGrid;
    auto folderIcon = makeGlyphIcon(offline ? L"\uE7BA" : L"\uE8B7", 14, offline ? L"fg:muted" : L"fg:secondary");
    folderIcon.HorizontalAlignment(HorizontalAlignment::Center);
    folderIcon.VerticalAlignment(VerticalAlignment::Center);
    folderIcon.IsHitTestVisible(false);
    coverGrid.Children().Append(folderIcon);
    Image coverImage;
    coverImage.Stretch(Stretch::UniformToFill);
    coverImage.IsHitTestVisible(false);
    auto cachedCover = folderCovers_.find(key);
    if (cachedCover != folderCovers_.end() && cachedCover->second) {
        coverImage.Source(cachedCover->second);
        folderIcon.Opacity(0);
    }
    coverGrid.Children().Append(coverImage);
    cover.Child(coverGrid);
    Grid::SetColumn(cover, 2);
    row.Children().Append(cover);
    if (!offline && cachedCover == folderCovers_.end() && folderCoverPending_.find(key) == folderCoverPending_.end() && folderCoverPending_.size() < 24) {
        folderCoverPending_.insert(key);
        const std::wstring coverPath = record.path;
        auto weak = get_weak();
        auto queue = dispatcher_;
        try {
            std::thread([weak, queue, coverPath, key, folderIcon]() {
                auto snap = shijing::app::enumerateFolder(coverPath, 0, 0, shijing::SortSpec{}, 0);
                if (!snap.complete || snap.entries.empty()) {
                    queue.TryEnqueue([weak, key]() { if (auto self = weak.get()) self->folderCoverPending_.erase(key); });
                    return;
                }
                auto entry = snap.entries.front();
                queue.TryEnqueue([weak, entry, key, folderIcon]() {
                    auto self = weak.get();
                    if (!self) return;
                    self->RequestThumbnail(entry, 128, 128, [weak, key, folderIcon](SoftwareBitmapSource src, double) {
                        auto s = weak.get();
                        if (!s) return;
                        s->folderCoverPending_.erase(key);
                        if (src) {
                            s->folderCovers_.insert_or_assign(key, src);
                            if (!s->gridMode_ && s->emptyKind_ == EmptyKind::Initial) s->RefreshEmptyRecentCovers();
                            else if (s->sidebarHost_ && s->sidebarHost_.Visibility() == Visibility::Visible) s->RebuildSidebar();
                        }
                    });
                });
            }).detach();
        } catch (...) {
            folderCoverPending_.erase(key);
        }
    }

    auto name = makeText(displayName.empty() ? record.path : displayName, 13, offline ? L"fg:muted" : L"fg:primary", current);
    name.TextTrimming(TextTrimming::CharacterEllipsis);
    name.HorizontalAlignment(HorizontalAlignment::Stretch);
    name.Margin(Thickness{ 2, 0, 6, 0 });
    name.IsHitTestVisible(false);
    Grid::SetColumn(name, 3);
    row.Children().Append(name);

    std::wstring countText;
    if (offline) countText = L"离线";
    else if (record.hasLastKnownCount) countText = std::to_wstring(record.lastKnownCount);
    if (offline) {
        // 离线入口：可见的“重新关联…”链接按钮（走目录选择器，独立回调）。
        Button relink = makeTextButton(nullptr, L"重新关联…", L"重新关联文件夹", L"选择该收藏现在所在的新文件夹");
        relink.FontSize(11.5);
        relink.Padding(Thickness{ 4, 2, 4, 2 });
        relink.MinHeight(24);
        relink.VerticalAlignment(VerticalAlignment::Center);
        relink.Margin(Thickness{ 0, 0, 4, 0 });
        relink.Click([this, record](auto&&, auto&&) { RelinkFavoriteWithPicker(record); });
        Grid::SetColumn(relink, 4);
        row.Children().Append(relink);
    } else {
        auto count = makeText(countText, 11.5, L"fg:muted");
        count.VerticalAlignment(VerticalAlignment::Center);
        count.Margin(Thickness{ 0, 0, 6, 0 });
        count.IsHitTestVisible(false);
        Grid::SetColumn(count, 4);
        row.Children().Append(count);
    }

    Button star = makeIconButton(isFavorite ? L"\uE735" : L"\uE734", isFavorite ? L"取消收藏" : L"收藏", isFavorite ? L"取消收藏" : L"收藏此文件夹", 28, 13);
    if (auto ic = star.Content().try_as<FontIcon>()) {
        ic.Glyph(isFavorite ? L"\uE735" : L"\uE734");
        applyRoleToElement(ic, isFavorite ? L"fg:accent" : L"fg:secondary", palette_);
    }
    star.VerticalAlignment(VerticalAlignment::Center);
    star.HorizontalAlignment(HorizontalAlignment::Center);
    Grid::SetColumn(star, 5);
    star.Click([this, record](auto&&, auto&&) { ToggleFavoriteForRecord(record); });
    row.Children().Append(star);

    MenuFlyout menu;
    auto openItem = makeMenuItem(L"打开", L"\uE8B7");
    openItem.Click([this, record](auto&&, auto&&) { OpenFolderFromSidebar(record); });
    menu.Items().Append(openItem);
    auto explorerItem = makeMenuItem(L"在资源管理器中打开", L"\uE838");
    explorerItem.Click([this, record](auto&&, auto&&) {
        if (isDirectoryPath(record.path)) ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + record.path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        else ShowToast(L"文件夹当前离线");
    });
    menu.Items().Append(explorerItem);
    if (offline) {
        auto relinkItem = makeMenuItem(L"重新关联文件夹…", L"\uE71B");
        relinkItem.Click([this, record](auto&&, auto&&) { RelinkFavoriteWithPicker(record); });
        menu.Items().Append(relinkItem);
    }
    if (isFavorite) {
        menu.Items().Append(MenuFlyoutSeparator{});
        auto renameItem = makeMenuItem(L"重命名收藏…", L"\uE8AC");
        renameItem.Click([this, record](auto&&, auto&&) { OpenRenameFavorite(record); });
        menu.Items().Append(renameItem);
        auto pinItem = makeMenuItem(record.pinned ? L"取消置顶" : L"置顶", L"\uE718");
        pinItem.Click([this, record](auto&&, auto&&) {
            if (!storeReady_) return;
            std::string err;
            if (store_.setFavoritePinned(record.id, !record.pinned, &err)) RefreshSidebarData();
            else ShowToast(L"无法修改置顶状态");
        });
        menu.Items().Append(pinItem);
        auto upItem = makeMenuItem(L"上移", L"\uE70E");
        upItem.Click([this, record](auto&&, auto&&) { MoveFavorite(record, -1); });
        menu.Items().Append(upItem);
        auto downItem = makeMenuItem(L"下移", L"\uE70D");
        downItem.Click([this, record](auto&&, auto&&) { MoveFavorite(record, 1); });
        menu.Items().Append(downItem);
        menu.Items().Append(MenuFlyoutSeparator{});
        auto removeItem = makeMenuItem(L"取消收藏", L"\uE734");
        removeItem.Click([this, record](auto&&, auto&&) { RemoveFavoriteFlow(record); });
        menu.Items().Append(removeItem);
    } else {
        menu.Items().Append(MenuFlyoutSeparator{});
        auto addItem = makeMenuItem(L"收藏此文件夹", L"\uE734");
        addItem.Click([this, record](auto&&, auto&&) { AddFavoriteForPath(record.path); });
        menu.Items().Append(addItem);
    }
    hit.ContextFlyout(menu);
    return row;
}

void MainWindow::RebuildSidebar() {
    if (!favListPanel_ || !recentListPanel_) return;
    favListPanel_.Children().Clear();
    recentListPanel_.Children().Clear();
    if (!storeReady_) {
        favEmptyHint_.Text(options_.noStorage ? L"本次浏览不保存记录。\n收藏与历史不会写入磁盘。" : L"本地记录暂不可用。\n本次浏览仍可正常查看图片。");
        favEmptyHint_.Visibility(Visibility::Visible);
        recentEmptyHint_.Visibility(Visibility::Collapsed);
        recentHeader_.Visibility(Visibility::Collapsed);
        return;
    }
    favEmptyHint_.Text(L"还没有收藏的文件夹。\n浏览时按 Ctrl+D 即可收藏。");
    favEmptyHint_.Visibility(favorites_.empty() ? Visibility::Visible : Visibility::Collapsed);
    for (const auto& rec : favorites_) favListPanel_.Children().Append(BuildSidebarRow(rec, true));
    recentHeader_.Visibility(Visibility::Visible);
    if (!settings_.historyEnabled) {
        recentEmptyHint_.Text(L"最近访问已关闭。\n收藏的文件夹仍会保留。");
        recentEmptyHint_.Visibility(Visibility::Visible);
    } else if (recents_.empty()) {
        recentEmptyHint_.Text(L"最近打开的文件夹会出现在这里。");
        recentEmptyHint_.Visibility(Visibility::Visible);
    } else {
        recentEmptyHint_.Visibility(Visibility::Collapsed);
    }
    for (const auto& rec : recents_) recentListPanel_.Children().Append(BuildSidebarRow(rec, false));
}

void MainWindow::UpdateFavoriteButton() {
    if (!favoriteBtn_) return;
    bool can = storeReady_ && !tempList_ && !currentDir_.empty();
    bool fav = false;
    if (can) {
        for (const auto& rec : favorites_) {
            if (samePathKey(rec.path, currentDir_)) { fav = true; break; }
        }
    }
    favoriteBtn_.Visibility(compactLayout_ ? Visibility::Collapsed : Visibility::Visible);
    favoriteBtn_.IsEnabled(can);
    if (auto ic = favoriteBtn_.Content().try_as<FontIcon>()) {
        ic.Glyph(fav ? L"\uE735" : L"\uE734");
        applyRoleToElement(ic, fav ? L"fg:accent" : L"fg:primary", palette_);
    }
    setToolTip(favoriteBtn_, fav ? L"取消收藏当前文件夹 (Ctrl+D)" : L"收藏当前文件夹 (Ctrl+D)");
    setAutomationName(favoriteBtn_, fav ? L"取消收藏当前文件夹" : L"收藏当前文件夹");
}

void MainWindow::OpenFolderFromSidebar(const FolderRecord& record) {
    if (!isDirectoryPath(record.path)) {
        const FolderRecord rec = record;
        ShowToast(L"文件夹当前离线：" + fileNameOf(record.path), L"重新关联…", [this, rec]() { RelinkFavoriteWithPicker(rec); });
        return;
    }
    if (sidebarOverlay_) {
        sidebarOpen_ = false;
        UpdateSidebarLayout();
    }
    OpenFolder(record.path, true);
}

void MainWindow::AddFavoriteForPath(const std::wstring& path, bool announce) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用，无法收藏"); return; }
    if (path.empty()) return;
    std::string err;
    FolderRecord rec;
    if (auto existing = store_.findFolderByPath(path, &err)) {
        rec = *existing;
    } else {
        auto touched = store_.touchFolder(path, L"", epochMs(), &err);
        if (!touched) { ShowToast(L"无法收藏该文件夹"); return; }
        rec = *touched;
    }
    if (rec.favorite) { if (announce) ShowToast(L"已收藏"); return; }
    if (!store_.addFavorite(rec.id, epochMs(), &err)) { ShowToast(L"无法收藏该文件夹"); return; }
    RefreshSidebarData();
    if (announce) ShowToast(L"已收藏文件夹");
}

void MainWindow::RemoveFavoriteFlow(const FolderRecord& record) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用"); return; }
    std::string err;
    if (!store_.removeFavorite(record.id, &err)) { ShowToast(L"无法取消收藏"); return; }
    RefreshSidebarData();
    const std::int64_t id = record.id;
    ShowToast(L"已取消收藏", L"撤销", [this, id]() {
        if (!storeReady_) return;
        std::string e;
        if (store_.addFavorite(id, epochMs(), &e)) { RefreshSidebarData(); ShowToast(L"已恢复收藏"); }
        else ShowToast(L"无法恢复收藏");
    });
}

void MainWindow::ToggleFavoriteForRecord(const FolderRecord& record) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用，无法收藏"); return; }
    if (record.favorite) {
        RemoveFavoriteFlow(record);
        return;
    }
    std::string err;
    FolderRecord rec = record;
    if (!rec.favorite) {
        if (rec.id <= 0) {
            auto existing = store_.findFolderByPath(rec.path, &err);
            if (!existing) { ShowToast(L"无法收藏该文件夹"); return; }
            rec = *existing;
        }
        if (!store_.addFavorite(rec.id, epochMs(), &err)) { ShowToast(L"无法收藏该文件夹"); return; }
    }
    RefreshSidebarData();
    ShowToast(L"已收藏文件夹");
}

void MainWindow::ToggleFavoriteCurrent() {
    if (tempList_ || currentDir_.empty()) { ShowToast(L"临时列表没有单一文件夹，无法收藏"); return; }
    if (!storeReady_) { ShowToast(L"本地记录暂不可用，无法收藏"); return; }
    std::string err;
    FolderRecord rec;
    bool found = false;
    for (const auto& f : favorites_) {
        if (samePathKey(f.path, currentDir_)) { rec = f; found = true; break; }
    }
    if (!found) {
        for (const auto& r : recents_) {
            if (samePathKey(r.path, currentDir_)) { rec = r; found = true; break; }
        }
    }
    if (!found) {
        if (auto existing = store_.findFolderByPath(currentDir_, &err)) { rec = *existing; found = true; }
    }
    if (!found) {
        auto touched = store_.touchFolder(currentDir_, L"", epochMs(), &err);
        if (!touched) { ShowToast(L"无法收藏当前文件夹"); return; }
        rec = *touched;
        currentFolderId_ = rec.id;
    }
    if (rec.favorite) {
        RemoveFavoriteFlow(rec);
    } else {
        if (!store_.addFavorite(rec.id, epochMs(), &err)) { ShowToast(L"无法收藏当前文件夹"); return; }
        RefreshSidebarData();
        ShowToast(L"已收藏文件夹");
    }
}

void MainWindow::MoveFavorite(const FolderRecord& record, int delta) {
    if (!storeReady_) return;
    int idx = -1;
    for (std::size_t i = 0; i < favorites_.size(); ++i) {
        if (favorites_[i].id == record.id) { idx = static_cast<int>(i); break; }
    }
    if (idx < 0) return;
    ReorderFavoriteTo(record.id, idx + delta);
}

void MainWindow::ReorderFavoriteTo(std::int64_t id, int targetIndex) {
    if (!storeReady_) return;
    std::vector<std::int64_t> ids;
    ids.reserve(favorites_.size());
    int from = -1;
    for (std::size_t i = 0; i < favorites_.size(); ++i) {
        ids.push_back(favorites_[i].id);
        if (favorites_[i].id == id) from = static_cast<int>(i);
    }
    if (from < 0) return;
    ids.erase(ids.begin() + from);
    const int target = std::clamp(targetIndex, 0, static_cast<int>(ids.size()));
    ids.insert(ids.begin() + target, id);
    std::string err;
    if (store_.reorderFavorites(ids, &err)) RefreshSidebarData();
    else ShowToast(L"无法调整收藏顺序");
}

void MainWindow::HandleFavoriteDrop(const std::wstring& text, int slotIndex) {
    // 文本形如 "shijing-favorite:<folderId>"；slotIndex 是相对当前（删除前）列表的插入位置。
    static const std::wstring prefix = L"shijing-favorite:";
    if (text.rfind(prefix, 0) != 0) return;
    std::int64_t id = 0;
    try { id = std::stoll(text.substr(prefix.size())); } catch (...) { return; }
    int from = -1;
    for (std::size_t i = 0; i < favorites_.size(); ++i) {
        if (favorites_[i].id == id) { from = static_cast<int>(i); break; }
    }
    if (from < 0) return;
    int slot = std::clamp(slotIndex, 0, static_cast<int>(favorites_.size()));
    if (from < slot) --slot; // 移除源项后，其后的插入位置上移一格
    ReorderFavoriteTo(id, slot);
}

bool MainWindow::RelinkFavorite(const FolderRecord& record, const std::wstring& newPathRaw) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用，无法重新关联"); return false; }
    const std::wstring newPath = normalizeDisplayPath(newPathRaw);
    if (newPath.empty()) { ShowToast(L"没有选择文件夹"); return false; }
    std::string err;
    auto current = store_.findFolderById(record.id, &err);
    if (!current) { ShowToast(L"找不到该收藏记录"); return false; }
    if (!isDirectoryPath(newPath)) {
        ShowToast(L"所选位置不存在或无法访问，请选择仍可访问的文件夹");
        return false;
    }
    if (samePathKey(current->path, newPath)) {
        ShowToast(L"所选文件夹与原文件夹相同，无需重新关联");
        return false;
    }
    const std::wstring identity = shijing::app::directoryIdentityKey(newPath);
    if (!store_.relinkFolder(record.id, newPath, identity, &err)) {
        // 新路径/卷身份已被其它记录占用：relinkFolder 不改动任何行，这里也不合并、不刷新收藏。
        ShowToast(L"无法重新关联：该文件夹已被其它收藏或最近记录使用");
        return false;
    }
    RefreshSidebarData();
    ShowToast(L"已重新关联文件夹");
    // 打开新位置：按 folder id 读取 browse_state，以身份/相对路径恢复原图片与进度；
    // 相对文件不存在时走目标缺失提示（定位到相邻图片）。
    OpenFolder(newPath, true);
    return true;
}

void MainWindow::OnRelinkFolderPicked(std::int64_t folderId, const std::wstring& dir) {
    if (dir.empty()) return;
    std::string err;
    auto rec = store_.findFolderById(folderId, &err);
    if (!rec) { ShowToast(L"找不到该收藏记录"); return; }
    RelinkFavorite(*rec, dir);
}

void MainWindow::RelinkFavoriteWithPicker(const FolderRecord& record) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用，无法重新关联"); return; }
    const std::int64_t id = record.id;
    PickFolderThen([this, id](const std::wstring& dir) { OnRelinkFolderPicked(id, dir); });
}

void MainWindow::SetSidebarWidthDip(double dip, bool persist) {
    if (!std::isfinite(dip)) return;
    const double next = std::clamp(dip, 184.0, 320.0);
    sidebarWidthDip_ = next;
    UpdateSidebarLayout();
    if (persist) {
        settings_.sidebarWidthDip = next;
        if (storeReady_) {
            std::string err;
            if (!store_.setSidebarWidth(next, &err) && !storeWarned_) {
                storeWarned_ = true;
                ShowToast(L"侧栏宽度未能保存，本次会话仍可使用");
            }
        }
    }
}

void MainWindow::SetHistoryEnabledFromUi(bool on) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用，无法修改历史记录设置"); return; }
    if (on == settings_.historyEnabled) return;
    std::string err;
    if (on) {
        if (!store_.setHistoryEnabled(true, &err)) { ShowToast(L"无法修改历史记录设置"); return; }
        settings_.historyEnabled = true;
        RefreshSidebarData();
    } else {
        if (!store_.setHistoryEnabled(false, &err)) { ShowToast(L"无法关闭历史记录"); return; }
        auto fresh = store_.loadSettings(&err);
        settings_ = fresh;
        settings_.historyEnabled = false;
        historyOperationEpoch_ = settings_.historyEpoch;
        currentFolderId_ = -1;
        folderVisitDone_ = false;
        if (!tempList_ && !currentDir_.empty()) {
            std::string e2;
            if (auto rec = store_.findFolderByPath(currentDir_, &e2)) { currentFolderId_ = rec->id; folderVisitDone_ = true; }
        }
        RefreshSidebarData();
        ShowToast(L"已关闭历史记录并清除未收藏的访问记录");
    }
    if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
}

void MainWindow::ClearHistoryFromUi() {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用，无法清除历史"); return; }
    std::string err;
    std::int64_t newEpoch = 0;
    if (!store_.clearHistory(epochMs(), &newEpoch, &err)) { ShowToast(L"无法清除浏览历史"); return; }
    settings_.historyEpoch = newEpoch;
    historyOperationEpoch_ = newEpoch;
    settings_.lastBrowserFolderId.reset();
    currentFolderId_ = -1;
    folderVisitDone_ = false;
    if (!tempList_ && !QuickLook() && !currentDir_.empty()) {
        if (auto existing = store_.findFolderByPath(currentDir_, &err)) {
            // 当前文件夹若仍是收藏，则继续保留其独立进度。
            currentFolderId_ = existing->id;
            folderVisitDone_ = true;
        }
    }
    RefreshSidebarData();
    ShowToast(L"已清除历史记录，收藏与独立进度保留");
    if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
}

// ============================================================ 磁盘缩略图缓存（UI 共享逻辑）

std::wstring MainWindow::DiskCacheStatsLine() const {
    if (!thumbDiskCache_) return L"磁盘缓存不可用（本次浏览不保存）";
    const std::uint64_t bytes = thumbDiskCache_->usageBytes();
    const std::uint64_t maxBytes = thumbDiskCache_->maxBytes();
    const std::uint64_t maxMiB = maxBytes / (1024ULL * 1024ULL);
    std::wostringstream text;
    text << L"已用 " << std::fixed << std::setprecision(1)
         << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << L" MiB / "
         << maxMiB << L" MiB · " << thumbDiskCache_->entryCount() << L" 项";
    return text.str();
}

void MainWindow::RefreshDiskCacheStatsLabel() {
    if (!diskCacheStatsText_ || !dialogOpen_ || dialogKind_ != DialogKind::Settings) return;
    diskCacheStatsText_.Text(hstring(DiskCacheStatsLine()));
}

bool MainWindow::SetDiskCacheEnabledFromUi(bool on) {
    NoteUserActivity();
    if (!thumbDiskCache_ || !thumbDiskCache_->ready()) {
        ShowToast(options_.noStorage ? L"本次浏览不保存，磁盘缩略图缓存不可用" : L"磁盘缩略图缓存暂不可用");
        return false;
    }
    if (thumbDiskCache_->enabled() != on) {
        // 禁用不删文件、不读不写；重新启用会 scan 重建索引。
        thumbDiskCache_->setEnabled(on);
    }
    settings_.diskCacheEnabled = on;
    if (storeReady_) {
        std::string err;
        if (!store_.setSetting(std::string(shijing::storage::kSettingDiskCacheEnabled), on ? "true" : "false", &err)) {
            ShowToast(L"无法保存磁盘缓存设置，本次会话仍生效");
        }
    }
    if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
    return true;
}

bool MainWindow::ClearThumbnailDiskCache() {
    NoteUserActivity();
    if (!thumbDiskCache_) {
        ShowToast(L"本次浏览不保存，磁盘缩略图缓存不可用");
        return false;
    }
    thumbDiskCache_->clear();
    // 同时清内存映射并重建列表，触发可见缩略图重新解码/写入；原图目录保持只读。
    thumbSources_.clear();
    thumbLru_.clear();
    RefreshListWidgets();
    if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
    ShowToast(L"已清空磁盘缩略图缓存");
    return true;
}

bool MainWindow::ScanThumbnailDiskCache() {
    NoteUserActivity();
    if (!thumbDiskCache_) return false;
    const bool ok = thumbDiskCache_->scan();
    if (dialogOpen_ && dialogKind_ == DialogKind::Settings) BuildSettingsDialog();
    return ok;
}

// ============================================================ 文件夹恢复

int MainWindow::TakeRestoredIndex(bool& targetMissing) {
    targetMissing = false;
    int idx = 0;
    if (!restorePending_) return idx;
    restorePending_ = false;
    if (restoreGridMode_) gridMode_ = true;
    if (restoreHasSaved_) {
        const bool hasTarget = restoreHadIndex_ || !restoreIdentity_.empty() || !restoreRel_.empty();
        if (hasTarget) {
            auto r = shijing::resolveSelection(entries_, restoreIdentity_, restoreRel_, restoreLastIndex_);
            if (r.index >= 0) idx = r.index;
            targetMissing = !r.found;
        }
        restoreApplyOffset_ = true;
    }
    return idx;
}

void MainWindow::ApplyRestoredGridLayout() {
    if (!gridMode_ || restoreApplyOffset_ == false) return;
    restoreApplyOffset_ = false;
    auto weak = get_weak();
    const std::wstring anchorRel = restoreGridAnchor_;
    const double offset = restoreGridOffset_;
    const bool hasSaved = restoreHasSaved_;
    dispatcher_.TryEnqueue([weak, anchorRel, offset, hasSaved]() {
        if (auto self = weak.get()) {
            bool restored = false;
            if (hasSaved && !anchorRel.empty()) {
                // 锚点优先：按相对路径定位顶部锚点项，用当前列数计算行顶并恢复行内偏移；
                // 网格尚未测量/激活时由 ImageGrid 挂起，待布局就绪后应用（不会夹紧到 0）。
                const int anchorIdx = shijing::findByRelativePath(self->entries_, anchorRel);
                if (anchorIdx >= 0) { self->grid_.requestAnchorRestore(anchorIdx, offset); restored = true; }
            }
            if (!restored && hasSaved && anchorRel.empty() && offset > 0.5) {
                self->grid_.requestAnchorRestore(0, offset); // 旧数据兼容：只有相对顶部的绝对偏移
                restored = true;
            }
            if (!restored) { self->grid_.relayout(); self->grid_.ensureVisible(self->gridFocus_); }
            self->grid_.setCurrent(self->gridFocus_, false);
            self->grid_.focusCurrent(false);
        }
    });
}

// ============================================================ 模态对话框

void MainWindow::CloseDialog() {
    if (!dialogOpen_) return;
    dialogOpen_ = false;
    dialogKind_ = DialogKind::None;
    if (dialogLayer_) dialogLayer_.Visibility(Visibility::Collapsed);
    if (dialogBody_) dialogBody_.Children().Clear();
    diskCacheStatsText_ = nullptr;
    FocusMain();
}


void MainWindow::BuildSettingsDialog() {
    if (!dialogBody_) return;
    dialogBody_.Children().Clear();
    diskCacheStatsText_ = nullptr;
    dialogBody_.Spacing(14);

    // 头部：关闭按钮是可视树中的第一个可交互控件（自动化验收与焦点约束依赖此顺序）。
    Grid header;
    AddCol(header, GridLength(1.0, GridUnitType::Star));
    AddCol(header, GridLength(0.0, GridUnitType::Auto));
    StackPanel headText = MakeStackInline(false, 1);
    headText.Children().Append(makeText(L"设置", 22, L"fg:primary", true));
    auto sub = makeText(L"外观、浏览与动效均即时生效并保存在本机", 12, L"fg:secondary");
    headText.Children().Append(sub);
    header.Children().Append(headText);
    auto close = makeIconButton(L"\uE711", L"关闭设置", L"关闭 (Esc)", 32, 14);
    close.CornerRadius(CornerRadius{ 16, 16, 16, 16 });
    close.Click([this](auto&&, auto&&) { CloseDialog(); });
    Grid::SetColumn(close, 1);
    header.Children().Append(close);
    dialogBody_.Children().Append(header);

    const bool narrow = rootWidthDip_ < 760.0;
    StackPanel leftCol = MakeStackInline(false, 12);
    StackPanel rightCol = MakeStackInline(false, 12);
    auto rebuild = [this]() {
        auto weak = get_weak();
        dispatcher_.TryEnqueue([weak]() { if (auto self = weak.get()) { self->BuildSettingsDialog(); } });
    };

    auto addGroup = [&](StackPanel& column, const wchar_t* title, const wchar_t* subtitle) {
        Border group = Border{};
        group.CornerRadius(CornerRadius{ 16, 16, 16, 16 });
        group.BorderThickness(Thickness{ 1, 1, 1, 1 });
        group.BorderBrush(makeBrush(palette_.border));
        group.Background(makeBrush(withAlpha(palette_.card, 0xB8)));
        group.Tag(box_value(hstring(L"bg:card|bd:border")));
        group.Padding(Thickness{ 16, 13, 16, 12 });
        StackPanel inner = MakeStackInline(false, 5);
        inner.Children().Append(makeText(title, 14, L"fg:primary", true));
        if (subtitle && subtitle[0]) {
            auto d = makeText(subtitle, 11.5, L"fg:secondary");
            d.TextWrapping(TextWrapping::Wrap);
            inner.Children().Append(d);
        }
        StackPanel content = MakeStackInline(false, 4);
        content.Margin(Thickness{ 0, 4, 0, 0 });
        inner.Children().Append(content);
        group.Child(inner);
        column.Children().Append(group);
        return content;
    };

    auto segmented = [&](StackPanel& parent, const wchar_t* label, std::initializer_list<std::pair<std::wstring, std::wstring>> options,
                         const std::wstring& current, std::function<void(const std::wstring&)> onPick) {
        Grid row;
        row.Margin(Thickness{ 0, 3, 0, 3 });
        AddCol(row, GridLength(narrow ? 104.0 : 112.0, GridUnitType::Pixel));
        AddCol(row, Star());
        auto lab = makeText(label, 13, L"fg:primary");
        lab.TextWrapping(TextWrapping::Wrap);
        row.Children().Append(lab);
        StackPanel sp = MakeStackInline(true, 4);
        sp.VerticalAlignment(VerticalAlignment::Center);
        for (const auto& [value, text] : options) {
            Button b;
            b.Padding(Thickness{ 11, 5, 11, 5 });
            b.MinHeight(32);
            b.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
            b.BorderThickness(Thickness{ 1, 1, 1, 1 });
            const bool active = (value == current);
            b.Background(makeBrush(active ? palette_.selected : withAlpha(palette_.card, 0)));
            b.Foreground(makeBrush(active ? palette_.accent : palette_.primary));
            b.BorderBrush(makeBrush(active ? palette_.accent : palette_.border));
            b.Content(box_value(hstring(text)));
            setAutomationName(b, text);
            b.UseSystemFocusVisuals(true);
            AutomationProperties::SetHelpText(b, hstring(L"立即应用此选项"));
            b.Click([this, value, onPick, rebuild](auto&&, auto&&) {
                onPick(value);
                rebuild();
            });
            sp.Children().Append(b);
        }
        Grid::SetColumn(sp, 1);
        row.Children().Append(sp);
        parent.Children().Append(row);
    };

    auto toggleRow = [&](StackPanel& parent, const wchar_t* label, const wchar_t* desc, bool value,
                         const std::wstring& automationName, std::function<void(bool)> onChanged) {
        Grid row;
        row.Margin(Thickness{ 0, 3, 0, 3 });
        AddCol(row, Star());
        AddCol(row, GridLength(0.0, GridUnitType::Auto));
        StackPanel text = MakeStackInline(false, 1);
        text.Children().Append(makeText(label, 13, L"fg:primary"));
        auto d = makeText(desc, 11.5, L"fg:secondary");
        d.TextWrapping(TextWrapping::Wrap);
        text.Children().Append(d);
        row.Children().Append(text);
        ToggleSwitch toggle;
        toggle.IsOn(value);
        toggle.MinWidth(0);
        toggle.OnContent(box_value(hstring(L"开")));
        toggle.OffContent(box_value(hstring(L"关")));
        toggle.VerticalAlignment(VerticalAlignment::Center);
        setAutomationName(toggle, automationName);
        toggle.UseSystemFocusVisuals(true);
        AutomationProperties::SetHelpText(toggle, hstring(desc));
        toggle.Toggled([this, toggle, onChanged](auto&&, auto&&) {
            if (!dialogOpen_) return;
            onChanged(toggle.IsOn());
        });
        Grid::SetColumn(toggle, 1);
        row.Children().Append(toggle);
        parent.Children().Append(row);
    };

    // ---------------- 左栏：外观 / 浏览 ----------------
    StackPanel appearance = addGroup(leftCol, L"外观", L"跟随系统主题与材质，保持照片为视觉中心。");
    segmented(appearance, L"主题", { { L"system", L"跟随系统" }, { L"light", L"浅色" }, { L"dark", L"深色" } }, themeSetting_,
        [this](const std::wstring& v) {
            themeSetting_ = v;
            if (storeReady_) { std::string e; store_.setTheme(wideToUtf8(v), &e); }
            try {
                if (v == L"light") root_.RequestedTheme(ElementTheme::Light);
                else if (v == L"dark") root_.RequestedTheme(ElementTheme::Dark);
                else root_.RequestedTheme(ElementTheme::Default);
            } catch (...) {}
            ApplyThemeToUi();
        });
    segmented(appearance, L"网格样式", { { L"0", L"沉浸" }, { L"1", L"原始比例" }, { L"2", L"文件" } },
        gridStyleSetting_ == L"aspect" ? L"1" : (gridStyleSetting_ == L"file" ? L"2" : L"0"),
        [this](const std::wstring& v) { SetGridViewStyle(v == L"1" ? 1 : (v == L"2" ? 2 : 0), true); });
    toggleRow(appearance, L"显示文件名", L"在照片墙中常显文件名；悬停仍会显示轻量标题。", showFilenamesSetting_, L"显示文件名",
        [this](bool on) { showFilenamesSetting_ = on; SaveFluidBool("fluid.showFilenames", on); ApplyMotionPreferences(); });
    toggleRow(appearance, L"玻璃效果", L"关闭或系统禁用透明效果时使用实体面板，保证对比度与可读性。", glassEnabledSetting_, L"玻璃效果",
        [this](bool on) { glassEnabledSetting_ = on; SaveFluidBool("fluid.glassEnabled", on); ApplyMotionPreferences(); });
    toggleRow(appearance, L"智能环境光", L"仅从边缘颜色生成柔和背景光，不改动照片像素；透明图片默认关闭。", ambientEnabledSetting_, L"智能环境光",
        [this](bool on) { ambientEnabledSetting_ = on; SaveFluidBool("fluid.ambientEnabled", on); ApplyBackdropPreferences(); });
    segmented(appearance, L"画布背景", { { L"auto", L"自动" }, { L"cinema", L"影院" }, { L"lightbox", L"灯箱" }, { L"ambient", L"环境光" } }, canvasBackdropSetting_,
        [this](const std::wstring& v) {
            canvasBackdropSetting_ = v;
            SaveFluidString("fluid.canvasBackdrop", v);
            ApplyBackdropPreferences();
        });
    segmented(appearance, L"透明区域", { { L"checkerboard", L"棋盘格" }, { L"white", L"白色" }, { L"black", L"黑色" } }, backgroundSetting_,
        [this](const std::wstring& v) {
            backgroundSetting_ = v;
            if (storeReady_) { std::string e; store_.setBackground(wideToUtf8(v), &e); }
            if (hasCurrentFrame_) RenderCanvasNow();
        });

    StackPanel browsing = addGroup(leftCol, L"浏览", L"默认行为、胶片带与自动隐藏时间。");
    segmented(browsing, L"默认打开", { { L"grid", L"照片墙" }, { L"single", L"单图" } }, defaultOpenMode_,
        [this](const std::wstring& v) { defaultOpenMode_ = v; SaveFluidString("fluid.defaultOpenMode", v); });
    segmented(browsing, L"默认缩放", { { L"fit", L"适应窗口" }, { L"actual", L"100%" } }, defaultZoomSetting_,
        [this](const std::wstring& v) { defaultZoomSetting_ = v; SaveFluidString("fluid.defaultZoom", v); });
    segmented(browsing, L"滚轮行为", { { L"anchor", L"指针锚点" }, { L"fine", L"精细缩放" } }, wheelModeSetting_,
        [this](const std::wstring& v) { wheelModeSetting_ = v; SaveFluidString("fluid.wheelMode", v); });
    toggleRow(browsing, L"浏览位置记忆", L"关闭后不再读取或写入各文件夹进度；收藏与已保存进度仍保留。", restoreProgressSetting_, L"浏览位置记忆",
        [this](bool on) { restoreProgressSetting_ = on; SaveFluidBool("fluid.restoreProgress", on); });
    segmented(browsing, L"自动隐藏", { { L"2", L"2 秒" }, { L"4", L"4 秒" }, { L"8", L"8 秒" }, { L"0", L"从不" } },
        std::to_wstring(autoHideSeconds_),
        [this](const std::wstring& v) {
            try { autoHideSeconds_ = std::clamp(std::stoi(v), 0, 30); } catch (...) { autoHideSeconds_ = 4; }
            SaveFluidString("fluid.autoHideSeconds", std::to_wstring(autoHideSeconds_));
            WakeChrome(false);
        });
    segmented(browsing, L"胶片带显示", { { L"always", L"始终" }, { L"hidden", L"按 B 显示" } }, filmstripModeSetting_,
        [this](const std::wstring& v) { filmstripModeSetting_ = v; filmstripTempShown_ = false; SaveFluidString("fluid.filmstripMode", v); UpdateFilmstripChrome(); });
    segmented(browsing, L"胶片带大小", { { L"small", L"小" }, { L"medium", L"中" }, { L"large", L"大" } }, filmstripSizeSetting_,
        [this](const std::wstring& v) { filmstripSizeSetting_ = v; SaveFluidString("fluid.filmstripSize", v); ApplyMotionPreferences(); });

    // ---------------- 右栏：动效 / 存储与隐私 / 快捷键 ----------------
    StackPanel motion = addGroup(rightCol, L"动效", L"所有动效均可被新操作打断或接管，不阻塞翻图与打开。");
    segmented(motion, L"动效预设", { { L"fluid", L"灵动" }, { L"balanced", L"均衡" }, { L"speed", L"极速" } }, motionPreset_,
        [this](const std::wstring& v) {
            motionPreset_ = v;
            SaveFluidString("fluid.motionPreset", motionPreset_);
            ApplyMotionPreferences();
        });
    auto presetDesc = makeText(motionPresetDescription(motionPreset_), 11.5, L"fg:secondary");
    presetDesc.TextWrapping(TextWrapping::Wrap);
    presetDesc.Margin(Thickness{ 0, 2, 0, 4 });
    motion.Children().Append(presetDesc);
    toggleRow(motion, L"减少动态效果", L"关闭照片展开、翻图位移与波浪放大，仅保留必要的即时反馈。", reduceMotionSetting_, L"减少动态效果",
        [this](bool on) { reduceMotionSetting_ = on; SaveFluidBool("fluid.reduceMotion", on); ApplyMotionPreferences(); });
    toggleRow(motion, L"跟随系统动画设置", L"系统关闭「显示动画」时自动减少动态效果。", followSystemMotion_, L"跟随系统动画设置",
        [this](bool on) { followSystemMotion_ = on; SaveFluidBool("fluid.followSystemMotion", on); ApplyMotionPreferences(); });

    StackPanel storage = addGroup(rightCol, L"存储与隐私", L"仅保存在本机；原图目录只读，不收集或上传任何内容。");
    toggleRow(storage, L"记录最近访问", L"关闭后不再保存非收藏目录的进度，收藏的文件夹不受影响。", settings_.historyEnabled, L"记录最近访问",
        [this](bool on) { SetHistoryEnabledFromUi(on); });
    const bool diskAvailable = thumbDiskCache_ && thumbDiskCache_->ready();
    toggleRow(storage, L"磁盘缩略图缓存", L"只写入 LOCALAPPDATA\\Shijing\\thumbnails，默认上限 512 MiB。", diskAvailable && thumbDiskCache_->enabled(), L"磁盘缩略图缓存",
        [this](bool on) { (void)SetDiskCacheEnabledFromUi(on); });
    diskCacheStatsText_ = makeText(DiskCacheStatsLine().c_str(), 11.5, L"fg:secondary");
    diskCacheStatsText_.TextWrapping(TextWrapping::Wrap);
    diskCacheStatsText_.Margin(Thickness{ 0, 0, 0, 4 });
    storage.Children().Append(diskCacheStatsText_);
    StackPanel storageActions = MakeStackInline(true, 7);
    storageActions.Margin(Thickness{ 0, 2, 0, 2 });
    auto clearDiskCache = MakeSecondaryDialogButton(L"\uE74D", L"清空磁盘缓存", L"清空磁盘缩略图缓存");
    clearDiskCache.IsEnabled(diskAvailable);
    clearDiskCache.Click([this, rebuild](auto&&, auto&&) { (void)ClearThumbnailDiskCache(); rebuild(); });
    auto clearHistory = MakeSecondaryDialogButton(L"\uE81C", L"清除浏览历史", L"清除浏览历史");
    clearHistory.IsEnabled(storeReady_);
    clearHistory.Click([this, rebuild](auto&&, auto&&) { ClearHistoryFromUi(); rebuild(); });
    auto clearCache = MakeSecondaryDialogButton(L"\uE74D", L"清空内存缓存", L"清空内存缓存");
    clearCache.Click([this](auto&&, auto&&) {
        CacheClear();
        thumbSources_.clear();
        thumbAspects_.clear();
        thumbLru_.clear();
        folderCovers_.clear();
        ShowToast(L"已清空内存缓存，收藏与设置未受影响");
    });
    storageActions.Children().Append(clearDiskCache);
    storageActions.Children().Append(clearHistory);
    storage.Children().Append(storageActions);
    StackPanel storageActions2 = MakeStackInline(true, 7);
    storageActions2.Margin(Thickness{ 0, 0, 0, 2 });
    storageActions2.Children().Append(clearCache);
    storage.Children().Append(storageActions2);
    auto privacy = makeText(L"拾景不联网、不上传图片，也不修改原图；关闭或清除历史不影响收藏的文件夹与独立进度。", 11.5, L"fg:muted");
    privacy.TextWrapping(TextWrapping::Wrap);
    privacy.Margin(Thickness{ 0, 4, 0, 0 });
    storage.Children().Append(privacy);

    StackPanel shortcuts = addGroup(rightCol, L"快捷键", L"键盘与鼠标习惯保持 Windows 原生效率。");
    auto shortcutText = makeText(
        L"← / →  上一张 / 下一张        Home / End  首张 / 末张\n"
        L"↑ / ↓  网格移动        Enter  打开选中照片\n"
        L"G  照片墙 ↔ 单图        B  显示 / 隐藏胶片带\n"
        L"H  显示 / 隐藏辅助界面        I  图片信息\n"
        L"0  适应窗口        1  适应 ↔ 100%        + / -  缩放\n"
        L"F11  全屏        Space  播放 / 暂停动画\n"
        L"Ctrl+O  打开图片        Ctrl+Shift+O  打开文件夹\n"
        L"Ctrl+D  收藏当前文件夹        Ctrl+,  设置\n"
        L"Esc  逐层关闭：菜单 → 信息 → 全屏 → 缩放/返回照片墙；快看模式 Esc 关窗",
        11.5, L"fg:secondary");
    shortcutText.TextWrapping(TextWrapping::Wrap);
    shortcutText.LineHeight(20);
    shortcuts.Children().Append(shortcutText);
    StackPanel resetRow = MakeStackInline(true, 7);
    resetRow.Margin(Thickness{ 0, 6, 0, 2 });
    auto resetFluid = MakeSecondaryDialogButton(L"\uE777", L"恢复默认外观与动效", L"恢复默认外观与动效");
    resetFluid.Click([this, rebuild](auto&&, auto&&) {
        gridStyleSetting_ = L"immersive";
        motionPreset_ = L"balanced";
        reduceMotionSetting_ = false;
        followSystemMotion_ = true;
        glassEnabledSetting_ = true;
        ambientEnabledSetting_ = true;
        canvasBackdropSetting_ = L"auto";
        viewerHeaderMode_ = L"auto";
        showFilenamesSetting_ = false;
        defaultOpenMode_ = L"grid";
        wheelModeSetting_ = L"anchor";
        autoHideSeconds_ = 4;
        filmstripModeSetting_ = L"always";
        filmstripSizeSetting_ = L"medium";
        restoreProgressSetting_ = true;
        defaultZoomSetting_ = L"fit";
        const std::pair<const char*, std::wstring> sv[] = {
            { "fluid.gridStyle", gridStyleSetting_ }, { "fluid.motionPreset", motionPreset_ },
            { "fluid.canvasBackdrop", canvasBackdropSetting_ }, { "fluid.viewerHeaderMode", viewerHeaderMode_ },
            { "fluid.defaultOpenMode", defaultOpenMode_ }, { "fluid.wheelMode", wheelModeSetting_ },
            { "fluid.filmstripMode", filmstripModeSetting_ }, { "fluid.filmstripSize", filmstripSizeSetting_ },
            { "fluid.defaultZoom", defaultZoomSetting_ },
        };
        for (const auto& kv : sv) SaveFluidString(kv.first, kv.second);
        SaveFluidBool("fluid.reduceMotion", false);
        SaveFluidBool("fluid.followSystemMotion", true);
        SaveFluidBool("fluid.glassEnabled", true);
        SaveFluidBool("fluid.ambientEnabled", true);
        SaveFluidBool("fluid.showFilenames", false);
        SaveFluidBool("fluid.restoreProgress", true);
        SaveFluidString("fluid.autoHideSeconds", L"4");
        SetGridViewStyle(0, false);
        ApplyMotionPreferences();
        ApplyBackdropPreferences();
        ShowToast(L"已恢复默认外观与动效");
        rebuild();
    });
    resetRow.Children().Append(resetFluid);
    shortcuts.Children().Append(resetRow);

    if (narrow) {
        StackPanel single = MakeStackInline(false, 12);
        single.Children().Append(appearance);
        single.Children().Append(browsing);
        single.Children().Append(motion);
        single.Children().Append(storage);
        single.Children().Append(shortcuts);
        dialogBody_.Children().Append(single);
    } else {
        Grid columns;
        AddCol(columns, Star());
        AddCol(columns, GridLength(14.0, GridUnitType::Pixel));
        AddCol(columns, Star());
        Grid::SetColumn(leftCol, 0);
        Grid::SetColumn(rightCol, 2);
        columns.Children().Append(leftCol);
        columns.Children().Append(rightCol);
        dialogBody_.Children().Append(columns);
    }

    Grid footer;
    AddCol(footer, GridLength(1.0, GridUnitType::Star));
    AddCol(footer, GridLength(0.0, GridUnitType::Auto));
    auto about = makeText(L"拾景 0.1.0 · 本地原生图片查看器", 11.5, L"fg:muted");
    footer.Children().Append(about);
    auto done = MakePrimaryButton(L"\uE73E", L"完成", L"完成");
    done.MinWidth(92);
    done.Click([this](auto&&, auto&&) { CloseDialog(); });
    Grid::SetColumn(done, 1);
    footer.Children().Append(done);
    dialogBody_.Children().Append(footer);
}

void MainWindow::OpenSettings() {
    if (!storeReady_) {
        ShowToast(L"本地记录暂不可用，设置无法保存");
        return;
    }
    NoteUserActivity();
    dialogOpen_ = true;
    dialogFocusTries_ = 0;
    dialogKind_ = DialogKind::Settings;
    dialogCard_.Width(std::min(880.0, std::max(320.0, rootWidthDip_ - 24.0)));
    dialogCard_.MaxHeight(std::max(360.0, rootHeightDip_ - 36.0));
    dialogCard_.Padding(Thickness{ 24, 20, 24, 18 });
    BuildSettingsDialog();
    dialogLayer_.Visibility(Visibility::Visible);
    FocusFirstInDialog();
}

void MainWindow::OpenRenameFavorite(const FolderRecord& record) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用"); return; }
    renameTarget_ = record;
    dialogOpen_ = true;
    dialogFocusTries_ = 0;
    dialogKind_ = DialogKind::Rename;
    dialogCard_.Width(std::min(440.0, std::max(300.0, rootWidthDip_ - 24.0)));
    dialogCard_.MaxHeight(360);
    dialogLayer_.Visibility(Visibility::Visible);
    dialogBody_.Children().Clear();
    auto title = makeText(L"重命名收藏", 19, L"fg:primary", true);
    dialogBody_.Children().Append(title);
    auto pathText = makeText(record.path, 12, L"fg:secondary");
    pathText.TextTrimming(TextTrimming::CharacterEllipsis);
    dialogBody_.Children().Append(pathText);
    auto label = makeText(L"显示名称", 12.5, L"fg:secondary");
    dialogBody_.Children().Append(label);
    TextBox box;
    box.PlaceholderText(hstring(L"留空则显示文件夹原名"));
    box.Text(hstring(record.alias));
    box.MaxLength(120);
    setAutomationName(box, L"收藏显示名称");
    box.UseSystemFocusVisuals(true);
    AutomationProperties::SetHelpText(box, hstring(L"输入新的显示名称；Tab 在当前对话框内移动焦点"));
    dialogBody_.Children().Append(box);
    auto hint = makeText(L"只修改拾景中的别名，不会重命名磁盘上的文件夹。", 12, L"fg:muted");
    hint.TextWrapping(TextWrapping::Wrap);
    dialogBody_.Children().Append(hint);
    auto save = [this, box]() {
        if (!storeReady_) return;
        const std::wstring alias = trimWs(std::wstring(box.Text()));
        std::string err;
        if (store_.setFavoriteAlias(renameTarget_.id, alias, &err)) {
            CloseDialog();
            RefreshSidebarData();
        } else {
            ShowToast(L"无法保存别名");
        }
    };
    StackPanel buttons;
    buttons.Orientation(Orientation::Horizontal);
    buttons.Spacing(8);
    buttons.HorizontalAlignment(HorizontalAlignment::Right);
    auto cancel = MakeSecondaryDialogButton(nullptr, L"取消", L"取消重命名");
    cancel.Click([this](auto&&, auto&&) { CloseDialog(); });
    auto ok = MakePrimaryButton(L"\uE74E", L"保存", L"保存别名");
    ok.Click([save](auto&&, auto&&) { save(); });
    box.KeyDown([save](IInspectable const&, KeyRoutedEventArgs const& e) {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter) { save(); e.Handled(true); }
    });
    buttons.Children().Append(cancel);
    buttons.Children().Append(ok);
    dialogBody_.Children().Append(buttons);
    auto weak = get_weak();
    dispatcher_.TryEnqueue([weak, box]() { if (auto self = weak.get()) { box.Focus(FocusState::Programmatic); box.SelectAll(); } });
}
