#include "pch.h"
#include "MainWindow.h"

#include <shellapi.h>

#include <algorithm>
#include <filesystem>
#include <limits>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Windows::Foundation;
using namespace shijing::storage;
using namespace shijing::ui;

namespace {
GridLength Px(double v) { return GridLength(v, GridUnitType::Pixel); }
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
    sidebarWidthDip_ = std::clamp(settings_.sidebarWidthDip, 168.0, 320.0);
    historyOperationEpoch_ = settings_.historyEpoch;
    try {
        if (themeSetting_ == L"light") root_.RequestedTheme(ElementTheme::Light);
        else if (themeSetting_ == L"dark") root_.RequestedTheme(ElementTheme::Dark);
        else root_.RequestedTheme(ElementTheme::Default);
    } catch (...) {}
    startupRestoreDir_.reset();
    if (settings_.lastBrowserFolderId.has_value()) {
        if (auto rec = store_.findFolderById(*settings_.lastBrowserFolderId, &err)) startupRestoreDir_ = rec->path;
    }
    RefreshSidebarData();
    ApplyThemeToUi();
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
    if (const auto* e = SelectedEntry()) st.gridAnchorRel = e->revision.relativePath;
    st.gridOffsetDip = gridMode_ ? grid_.verticalOffset() : 0.0;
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
    sidebarHost_.Width(184);
    sidebarHost_.HorizontalAlignment(HorizontalAlignment::Left);
    sidebarHost_.VerticalAlignment(VerticalAlignment::Stretch);
    sidebarHost_.BorderThickness(Thickness{ 0, 0, 1, 0 });
    sidebarHost_.Tag(box_value(hstring(L"bg:sidebar|bd:border")));
    sidebarHost_.Background(makeBrush(palette_.sidebar));
    sidebarHost_.BorderBrush(makeBrush(palette_.border));

    Grid layout;
    AddRow(layout, GridLength(0.0, GridUnitType::Auto));
    AddRow(layout, GridLength(1.0, GridUnitType::Star));
    AddRow(layout, GridLength(0.0, GridUnitType::Auto));

    Border header;
    header.Padding(Thickness{ 16, 14, 12, 8 });
    TextBlock appTitle = makeText(L"图库", 12, L"fg:muted", true);
    header.Child(appTitle);
    Grid::SetRow(header, 0);
    layout.Children().Append(header);

    ScrollViewer scroller;
    scroller.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroller.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
    scroller.VerticalScrollMode(ScrollMode::Enabled);
    StackPanel content;
    content.Padding(Thickness{ 8, 4, 8, 10 });
    content.Spacing(2);

    TextBlock favHeader = makeText(L"收藏", 11.5, L"fg:secondary", true);
    favHeader.Margin(Thickness{ 8, 2, 8, 4 });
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
    recentHeader_.Margin(Thickness{ 8, 14, 8, 4 });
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
    footer.BorderThickness(Thickness{ 0, 1, 0, 0 });
    footer.Tag(box_value(hstring(L"bd:border")));
    footer.BorderBrush(makeBrush(palette_.border));
    footer.Padding(Thickness{ 8, 8, 8, 8 });
    Button settingsBtn;
    settingsBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
    settingsBtn.HorizontalContentAlignment(HorizontalAlignment::Left);
    settingsBtn.Padding(Thickness{ 10, 8, 10, 8 });
    settingsBtn.MinHeight(38);
    settingsBtn.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    settingsBtn.BorderThickness(Thickness{ 0, 0, 0, 0 });
    settingsBtn.Background(makeBrush(withAlpha(palette_.primary, 0)));
    StackPanel sp;
    sp.Orientation(Orientation::Horizontal);
    sp.Spacing(9);
    auto gear = makeGlyphIcon(L"\uE713", 15, L"fg:primary");
    sp.Children().Append(gear);
    sp.Children().Append(makeText(L"设置", 13, L"fg:primary"));
    settingsBtn.Content(sp);
    setRole(settingsBtn, L"bg:transparent|fg:primary");
    setAutomationName(settingsBtn, L"设置");
    setToolTip(settingsBtn, L"设置与快捷键");
    settingsBtn.Click([this](auto&&, auto&&) { OpenSettings(); });
    footer.Child(settingsBtn);
    Grid::SetRow(footer, 2);
    layout.Children().Append(footer);

    sidebarHost_.Child(layout);
}

void MainWindow::UpdateSidebarLayout() {
    if (!bodyGrid_ || !sidebarHost_) return;
    const bool quick = QuickLook();
    const bool narrow = rootWidthDip_ <= 660.0;
    if (narrow && !sidebarNarrowInitialized_) {
        sidebarNarrowInitialized_ = true;
        sidebarOpen_ = false;
    }
    sidebarOverlay_ = narrow && !quick;
    const bool visible = !quick && sidebarOpen_;
    if (narrow) {
        bodyGrid_.ColumnDefinitions().GetAt(0).Width(GridLength(0.0, GridUnitType::Pixel));
        bodyGrid_.ColumnDefinitions().GetAt(1).Width(GridLength(1.0, GridUnitType::Star));
        Grid::SetColumnSpan(sidebarHost_, 2);
        sidebarHost_.HorizontalAlignment(HorizontalAlignment::Left);
        sidebarHost_.Width(268);
        sidebarHost_.Visibility(visible ? Visibility::Visible : Visibility::Collapsed);
        if (sidebarScrim_) sidebarScrim_.Visibility((visible && !quick) ? Visibility::Visible : Visibility::Collapsed);
        Canvas::SetZIndex(sidebarHost_, 10);
        if (sidebarScrim_) Canvas::SetZIndex(sidebarScrim_, 9);
    } else {
        bodyGrid_.ColumnDefinitions().GetAt(0).Width(GridLength(visible ? sidebarWidthDip_ : 0.0, GridUnitType::Pixel));
        bodyGrid_.ColumnDefinitions().GetAt(1).Width(GridLength(1.0, GridUnitType::Star));
        Grid::SetColumnSpan(sidebarHost_, 1);
        sidebarHost_.HorizontalAlignment(HorizontalAlignment::Stretch);
        sidebarHost_.Width(std::numeric_limits<double>::quiet_NaN());
        sidebarHost_.Visibility(visible ? Visibility::Visible : Visibility::Collapsed);
        if (sidebarScrim_) sidebarScrim_.Visibility(Visibility::Collapsed);
        Canvas::SetZIndex(sidebarHost_, 0);
    }
}

void MainWindow::ToggleSidebar() {
    if (QuickLook()) return;
    sidebarOpen_ = !sidebarOpen_;
    UpdateSidebarLayout();
    FocusMain();
}

Grid MainWindow::BuildSidebarRow(const FolderRecord& record, bool isFavorite) {
    const bool current = samePathKey(record.path, currentDir_);
    const bool offline = !isDirectoryPath(record.path);
    const std::wstring displayName = record.alias.empty() ? fileNameOf(record.path) : record.alias;
    const std::wstring key = LibraryStore::normalizePathKey(record.path);

    Grid row;
    row.Height(36);
    row.Margin(Thickness{ 0, 1, 0, 1 });
    AddCol(row, GridLength(3.0, GridUnitType::Pixel));
    AddCol(row, GridLength(24.0, GridUnitType::Pixel));
    AddCol(row, GridLength(1.0, GridUnitType::Star));
    AddCol(row, GridLength(0.0, GridUnitType::Auto));
    AddCol(row, GridLength(28.0, GridUnitType::Pixel));

    Button hit;
    hit.HorizontalAlignment(HorizontalAlignment::Stretch);
    hit.VerticalAlignment(VerticalAlignment::Stretch);
    hit.Padding(Thickness{ 0, 0, 0, 0 });
    hit.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    hit.BorderThickness(Thickness{ 0, 0, 0, 0 });
    hit.Background(makeBrush(current ? palette_.selected : withAlpha(palette_.primary, 0)));
    setRole(hit, current ? L"bg:selected|fg:primary" : L"bg:transparent|fg:primary");
    setAutomationName(hit, (current ? L"当前文件夹：" : L"打开文件夹：") + displayName + (offline ? L"，离线" : L""));
    setToolTip(hit, record.path + (record.alias.empty() ? L"" : L"\n别名：" + record.alias));
    Grid::SetColumnSpan(hit, 5);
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
    accent.Visibility(current ? Visibility::Visible : Visibility::Collapsed);
    Grid::SetColumn(accent, 0);
    row.Children().Append(accent);

    auto folderIcon = makeGlyphIcon(L"\uE8B7", 15, current ? L"fg:accent" : L"fg:secondary");
    folderIcon.HorizontalAlignment(HorizontalAlignment::Center);
    folderIcon.VerticalAlignment(VerticalAlignment::Center);
    folderIcon.IsHitTestVisible(false);
    Grid::SetColumn(folderIcon, 1);
    row.Children().Append(folderIcon);

    auto name = makeText(displayName.empty() ? record.path : displayName, 13, current ? L"fg:accent" : (offline ? L"fg:muted" : L"fg:primary"), current);
    name.TextTrimming(TextTrimming::CharacterEllipsis);
    name.HorizontalAlignment(HorizontalAlignment::Stretch);
    name.Margin(Thickness{ 4, 0, 6, 0 });
    name.IsHitTestVisible(false);
    Grid::SetColumn(name, 2);
    row.Children().Append(name);

    std::wstring countText;
    if (offline) countText = L"离线";
    else if (record.hasLastKnownCount) countText = std::to_wstring(record.lastKnownCount);
    auto count = makeText(countText, 11.5, offline ? L"fg:muted" : L"fg:muted");
    count.VerticalAlignment(VerticalAlignment::Center);
    count.Margin(Thickness{ 0, 0, 6, 0 });
    count.IsHitTestVisible(false);
    Grid::SetColumn(count, 3);
    row.Children().Append(count);

    Button star = makeIconButton(isFavorite ? L"\uE735" : L"\uE734", isFavorite ? L"取消收藏" : L"收藏", isFavorite ? L"取消收藏" : L"收藏此文件夹", 28, 13);
    if (auto ic = star.Content().try_as<FontIcon>()) {
        ic.Glyph(isFavorite ? L"\uE735" : L"\uE734");
        applyRoleToElement(ic, isFavorite ? L"fg:accent" : L"fg:secondary", palette_);
    }
    star.VerticalAlignment(VerticalAlignment::Center);
    star.HorizontalAlignment(HorizontalAlignment::Center);
    Grid::SetColumn(star, 4);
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
        favEmptyHint_.Text(L"本地记录暂不可用。\n本次浏览仍可正常查看图片。");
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
    favoriteBtn_.Visibility(Visibility::Visible);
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
        ShowToast(L"文件夹当前离线：" + fileNameOf(record.path));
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
    std::vector<std::int64_t> ids;
    ids.reserve(favorites_.size());
    int idx = -1;
    for (std::size_t i = 0; i < favorites_.size(); ++i) {
        ids.push_back(favorites_[i].id);
        if (favorites_[i].id == record.id) idx = static_cast<int>(i);
    }
    const int target = idx + delta;
    if (idx < 0 || target < 0 || target >= static_cast<int>(ids.size())) return;
    std::swap(ids[static_cast<std::size_t>(idx)], ids[static_cast<std::size_t>(target)]);
    std::string err;
    if (store_.reorderFavorites(ids, &err)) RefreshSidebarData();
    else ShowToast(L"无法调整收藏顺序");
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
    const double offset = restoreGridOffset_;
    const bool hasSaved = restoreHasSaved_;
    dispatcher_.TryEnqueue([weak, offset, hasSaved]() {
        if (auto self = weak.get()) {
            self->grid_.relayout();
            if (hasSaved) self->grid_.setVerticalOffset(offset);
            else self->grid_.ensureVisible(self->gridFocus_);
            self->grid_.setCurrent(self->gridFocus_, false);
            self->grid_.focusCurrent();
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
    FocusMain();
}

void MainWindow::BuildSettingsDialog() {
    if (!dialogBody_) return;
    dialogBody_.Children().Clear();

    Grid header;
    AddCol(header, GridLength(1.0, GridUnitType::Star));
    AddCol(header, GridLength(0.0, GridUnitType::Auto));
    auto title = makeText(L"设置", 20, L"fg:primary", true);
    header.Children().Append(title);
    auto close = makeIconButton(L"\uE711", L"关闭设置", L"关闭 (Esc)", 32, 14);
    close.Click([this](auto&&, auto&&) { CloseDialog(); });
    Grid::SetColumn(close, 1);
    header.Children().Append(close);
    dialogBody_.Children().Append(header);

    auto sectionTitle = [&](const wchar_t* text, double topMargin = 6.0) {
        auto tb = makeText(text, 12.5, L"fg:accent", true);
        tb.Margin(Thickness{ 0, topMargin, 0, 0 });
        dialogBody_.Children().Append(tb);
    };
    auto segmented = [&](const wchar_t* label, std::initializer_list<std::pair<std::wstring, std::wstring>> options,
                         const std::wstring& current, std::function<void(const std::wstring&)> onPick) {
        Grid row;
        row.Margin(Thickness{ 0, 2, 0, 2 });
        AddCol(row, GridLength(132.0, GridUnitType::Pixel));
        AddCol(row, GridLength(1.0, GridUnitType::Star));
        auto lab = makeText(label, 13, L"fg:primary");
        row.Children().Append(lab);
        StackPanel sp;
        sp.Orientation(Orientation::Horizontal);
        sp.Spacing(4);
        for (const auto& [value, text] : options) {
            Button b;
            b.Padding(Thickness{ 12, 6, 12, 6 });
            b.MinHeight(32);
            b.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
            b.BorderThickness(Thickness{ 1, 1, 1, 1 });
            const bool active = (value == current);
            b.Background(makeBrush(active ? palette_.accent : palette_.subtle));
            b.Foreground(makeBrush(active ? palette_.onAccent : palette_.primary));
            b.BorderBrush(makeBrush(active ? palette_.accent : palette_.border));
            b.Content(box_value(hstring(text)));
            setAutomationName(b, text);
            b.Click([this, value, onPick](auto&&, auto&&) {
                onPick(value);
                auto weak = get_weak();
                dispatcher_.TryEnqueue([weak]() { if (auto self = weak.get()) self->BuildSettingsDialog(); });
            });
            sp.Children().Append(b);
        }
        Grid::SetColumn(sp, 1);
        row.Children().Append(sp);
        dialogBody_.Children().Append(row);
    };

    sectionTitle(L"外观");
    segmented(L"主题", { { L"system", L"跟随系统" }, { L"light", L"浅色" }, { L"dark", L"深色" } }, themeSetting_,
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
    segmented(L"透明区域", { { L"checkerboard", L"棋盘格" }, { L"white", L"白色" }, { L"black", L"黑色" } }, backgroundSetting_,
        [this](const std::wstring& v) {
            backgroundSetting_ = v;
            if (storeReady_) { std::string e; store_.setBackground(wideToUtf8(v), &e); }
            if (hasCurrentFrame_) RenderCanvasNow();
        });

    sectionTitle(L"浏览记录");
    Grid historyRow;
    AddCol(historyRow, GridLength(1.0, GridUnitType::Star));
    AddCol(historyRow, GridLength(0.0, GridUnitType::Auto));
    StackPanel historyText;
    historyText.Spacing(2);
    historyText.Children().Append(makeText(L"记录最近访问", 13, L"fg:primary"));
    auto hd = makeText(L"关闭后不再保存非收藏目录的进度，收藏的文件夹不受影响。", 12, L"fg:secondary");
    hd.TextWrapping(TextWrapping::Wrap);
    historyText.Children().Append(hd);
    historyRow.Children().Append(historyText);
    ToggleSwitch toggle;
    toggle.IsOn(settings_.historyEnabled);
    toggle.MinWidth(0);
    toggle.OnContent(box_value(hstring(L"开")));
    toggle.OffContent(box_value(hstring(L"关")));
    toggle.VerticalAlignment(VerticalAlignment::Center);
    setAutomationName(toggle, L"记录最近访问");
    toggle.Toggled([this, toggle](auto&&, auto&&) {
        if (!storeReady_ || !dialogOpen_) return;
        const bool on = toggle.IsOn();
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
    });
    Grid::SetColumn(toggle, 1);
    historyRow.Children().Append(toggle);
    dialogBody_.Children().Append(historyRow);

    StackPanel actionRow;
    actionRow.Orientation(Orientation::Horizontal);
    actionRow.Spacing(8);
    auto clearHistory = MakeSecondaryDialogButton(L"\uE81C", L"清除浏览历史", L"清除浏览历史");
    clearHistory.IsEnabled(storeReady_);
    clearHistory.Click([this](auto&&, auto&&) {
        if (!storeReady_) return;
        std::string err;
        std::int64_t newEpoch = 0;
        if (!store_.clearHistory(epochMs(), &newEpoch, &err)) { ShowToast(L"无法清除浏览历史"); return; }
        settings_.historyEpoch = newEpoch;
        historyOperationEpoch_ = newEpoch;
        settings_.lastBrowserFolderId.reset();
        currentFolderId_ = -1;
        folderVisitDone_ = false;
        if (tempList_ || QuickLook() || currentDir_.empty()) {
            RefreshSidebarData();
        } else if (auto existing = store_.findFolderByPath(currentDir_, &err)) {
            // 当前文件夹若仍是收藏，则继续保留其独立进度。
            currentFolderId_ = existing->id;
            folderVisitDone_ = true;
            RefreshSidebarData();
        } else {
            RefreshSidebarData();
        }
        ShowToast(L"已清除历史记录，收藏与独立进度保留");
    });
    actionRow.Children().Append(clearHistory);
    auto clearCache = MakeSecondaryDialogButton(L"\uE74D", L"清空内存缓存", L"清空内存缓存");
    clearCache.Click([this](auto&&, auto&&) {
        CacheClear();
        thumbSources_.clear();
        thumbLru_.clear();
        ShowToast(L"已清空内存缓存，收藏与设置未受影响");
    });
    actionRow.Children().Append(clearCache);
    dialogBody_.Children().Append(actionRow);

    sectionTitle(L"快捷键");
    auto shortcuts = makeText(L"← / → 翻图　↑ / ↓ 网格移动　Enter 打开　G 单图↔网格\n1 适应↔100%　0 适应并居中　+ / - 缩放　滚轮以指针为锚点缩放\n双击图片切换适应与 100%　I 图片信息　F11 全屏　F5 刷新\nCtrl+O 打开图片　Ctrl+Shift+O 打开文件夹　Ctrl+D 收藏当前文件夹\nEsc 逐层关闭信息、全屏、网格或返回适应", 12, L"fg:secondary");
    shortcuts.TextWrapping(TextWrapping::Wrap);
    shortcuts.LineHeight(20);
    dialogBody_.Children().Append(shortcuts);

    auto about = makeText(L"拾景 0.1.0 · 本地原生图片查看器。图片不会上传，原图保持只读。", 12, L"fg:muted");
    about.TextWrapping(TextWrapping::Wrap);
    dialogBody_.Children().Append(about);

    Grid footer;
    AddCol(footer, GridLength(1.0, GridUnitType::Star));
    AddCol(footer, GridLength(0.0, GridUnitType::Auto));
    auto done = MakePrimaryButton(L"\uE73E", L"完成", L"完成");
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
    dialogOpen_ = true;
    dialogKind_ = DialogKind::Settings;
    dialogCard_.Width(540);
    dialogCard_.MaxHeight(640);
    BuildSettingsDialog();
    dialogLayer_.Visibility(Visibility::Visible);
}

void MainWindow::OpenRenameFavorite(const FolderRecord& record) {
    if (!storeReady_) { ShowToast(L"本地记录暂不可用"); return; }
    renameTarget_ = record;
    dialogOpen_ = true;
    dialogKind_ = DialogKind::Rename;
    dialogCard_.Width(440);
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

