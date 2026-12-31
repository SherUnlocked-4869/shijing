#include "pch.h"
#include "MainWindow.h"

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Automation;
using namespace winrt::Windows::Foundation;
using namespace shijing::ui;

namespace {
constexpr wchar_t kGlyphHamburger[] = L"\uE700";
constexpr wchar_t kGlyphPhoto[] = L"\uE8B9";
constexpr wchar_t kGlyphGrid[] = L"\uE80A";
constexpr wchar_t kGlyphMore[] = L"\uE712";
constexpr wchar_t kGlyphStar[] = L"\uE734";
constexpr wchar_t kGlyphStarFill[] = L"\uE735";
constexpr wchar_t kGlyphLeft[] = L"\uE76B";
constexpr wchar_t kGlyphRight[] = L"\uE76C";
constexpr wchar_t kGlyphZoomIn[] = L"\uE8A3";
constexpr wchar_t kGlyphZoomOut[] = L"\uE71F";
constexpr wchar_t kGlyphInfo[] = L"\uE946";
constexpr wchar_t kGlyphFullscreen[] = L"\uE740";
constexpr wchar_t kGlyphBackWindow[] = L"\uE73F";
constexpr wchar_t kGlyphClose[] = L"\uE711";
constexpr wchar_t kGlyphOpenFile[] = L"\uE8E5";
constexpr wchar_t kGlyphOpenFolder[] = L"\uE838";
constexpr wchar_t kGlyphSort[] = L"\uE8CB";
constexpr wchar_t kGlyphRefresh[] = L"\uE72C";
constexpr wchar_t kGlyphWarning[] = L"\uE7BA";
constexpr wchar_t kGlyphError[] = L"\uE783";
constexpr wchar_t kGlyphRotate[] = L"\uE7AD";
} // namespace

namespace {
GridLength Px(double v) { return GridLength(v, GridUnitType::Pixel); }
GridLength Star() { return GridLength(1.0, GridUnitType::Star); }
void AddRow(Grid const& g, GridLength h) { RowDefinition r; r.Height(h); g.RowDefinitions().Append(r); }
void AddCol(Grid const& g, GridLength w) { ColumnDefinition c; c.Width(w); g.ColumnDefinitions().Append(c); }
Button MakeSecondaryButton(const wchar_t* glyph, const std::wstring& text, const std::wstring& name) {
    auto b = makeTextButton(glyph, text.c_str(), name.c_str(), L"");
    b.Padding(Thickness{ 14, 7, 14, 7 });
    b.MinHeight(38);
    b.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
    b.BorderThickness(Thickness{ 1, 1, 1, 1 });
    setRole(b, L"bg:card|bd:border|fg:primary");
    return b;
}
} // namespace

// ============================================================ 基础构建辅助

shijing::ui::Palette MainWindow::CurrentPalette() const { return palette_; }

void MainWindow::SetThemedRole(const FrameworkElement& element, const wchar_t* role) {
    setRole(element, role);
    applyRoleToElement(element, role, palette_);
}

Border MainWindow::MakeCard() {
    Border b;
    b.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    b.BorderThickness(Thickness{ 1, 1, 1, 1 });
    b.Padding(Thickness{ 16, 14, 16, 14 });
    b.Background(makeBrush(palette_.card));
    b.BorderBrush(makeBrush(palette_.border));
    return b;
}

Button MainWindow::MakePrimaryButton(const wchar_t* glyph, const std::wstring& text, const std::wstring& automationName) {
    Button b;
    b.Padding(Thickness{ 16, 8, 16, 8 });
    b.MinHeight(38);
    b.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
    b.BorderThickness(Thickness{ 0, 0, 0, 0 });
    b.Background(makeBrush(palette_.accent));
    b.Foreground(makeBrush(palette_.onAccent));
    StackPanel sp;
    sp.Orientation(Orientation::Horizontal);
    sp.Spacing(7);
    sp.VerticalAlignment(VerticalAlignment::Center);
    if (glyph && glyph[0]) {
        auto ic = makeIcon(glyph, 15);
        ic.Foreground(makeBrush(palette_.onAccent));
        setRole(ic, L"fg:onaccent");
        sp.Children().Append(ic);
    }
    auto tb = makeText(text, 13.5, L"fg:onaccent", true);
    tb.Foreground(makeBrush(palette_.onAccent));
    sp.Children().Append(tb);
    b.Content(sp);
    setRole(b, L"bg:accent|fg:onaccent");
    setAutomationName(b, automationName);
    b.UseSystemFocusVisuals(true);
    AutomationProperties::SetHelpText(b, hstring(automationName));
    return b;
}

// ============================================================ 界面组装

void MainWindow::BuildUi() {
    root_ = Grid{};
    root_.Tag(box_value(hstring(L"bg:page")));
    root_.Background(makeBrush(palette_.page));
    AddRow(root_, GridLength(52.0, GridUnitType::Pixel));
    AddRow(root_, Star());
    root_.AllowDrop(true);
    root_.DragOver([this](auto&& s, auto&& e) { OnDragOver(s, e); });
    root_.Drop([this](auto&& s, auto&& e) { OnDrop(s, e); });
    root_.PreviewKeyDown([this](auto&& s, auto&& e) { OnPreviewKeyDown(s, e); });
    root_.SizeChanged([this](auto&& s, auto&& e) { OnRootSizeChanged(s, e); });
    root_.ActualThemeChanged([this](auto&&, auto&&) { debugLog(L"root ActualThemeChanged"); ApplyThemeToUi(); });

    BuildTopBar();
    Grid::SetRow(titleBar_, 0);
    root_.Children().Append(titleBar_);

    bodyGrid_ = Grid{};
    AddRow(bodyGrid_, Star());
    AddCol(bodyGrid_, GridLength(184.0, GridUnitType::Pixel));
    AddCol(bodyGrid_, Star());
    Grid::SetRow(bodyGrid_, 1);
    root_.Children().Append(bodyGrid_);

    mainRoot_ = Grid{};
    AddRow(mainRoot_, Star());
    AddRow(mainRoot_, GridLength(0.0, GridUnitType::Auto));
    AddRow(mainRoot_, GridLength(48.0, GridUnitType::Pixel));
    Grid::SetColumn(mainRoot_, 1);
    bodyGrid_.Children().Append(mainRoot_);

    BuildCanvasHost();
    Grid::SetRow(canvasHost_, 0);
    mainRoot_.Children().Append(canvasHost_);

    strip_.setRequester([this](const shijing::FileEntry& entry, std::uint32_t tw, std::uint32_t th, ThumbnailCallback cb) {
        RequestThumbnail(entry, tw, th, std::move(cb));
    });
    strip_.setOnSelect([this](int index) { SelectIndex(index, true); });
    stripHost_ = Border{};
    stripHost_.Height(74);
    stripHost_.BorderThickness(Thickness{ 0, 1, 0, 0 });
    stripHost_.Child(strip_.root());
    stripHost_.Tag(box_value(hstring(L"bg:toolbar|bd:border")));
    Grid::SetRow(stripHost_, 1);
    mainRoot_.Children().Append(stripHost_);

    BuildBottomBar();
    Grid::SetRow(bottomBar_, 2);
    mainRoot_.Children().Append(bottomBar_);

    // 侧栏与遮罩（后加入以位于主区域之上）
    sidebarScrim_ = Grid{};
    sidebarScrim_.Visibility(Visibility::Collapsed);
    sidebarScrim_.Background(makeBrush(palette_.scrim));
    sidebarScrim_.Tag(box_value(hstring(L"bg:scrim")));
    Grid::SetColumnSpan(sidebarScrim_, 2);
    Canvas::SetZIndex(sidebarScrim_, 9);
    sidebarScrim_.PointerPressed([this](auto&&, auto&&) { sidebarOpen_ = false; UpdateSidebarLayout(); });
    bodyGrid_.Children().Append(sidebarScrim_);
    BuildSidebar();
    Grid::SetColumnSpan(sidebarHost_, 2);
    Canvas::SetZIndex(sidebarHost_, 10);
    bodyGrid_.Children().Append(sidebarHost_);

    BuildOverlays();

    Content(root_);
}

void MainWindow::BuildTopBar() {
    titleBar_ = Grid{};
    titleBar_.Height(52);
    titleBar_.Tag(box_value(hstring(L"bg:toolbar")));
    titleBar_.Background(makeBrush(palette_.toolbar));

    dragRegion_ = Border{};
    dragRegion_.Background(makeBrush(withAlpha(palette_.toolbar, 1)));
    dragRegion_.HorizontalAlignment(HorizontalAlignment::Stretch);
    dragRegion_.VerticalAlignment(VerticalAlignment::Stretch);
    dragRegion_.Tag(box_value(hstring(L"bg:toolbar")));
    titleBar_.Children().Append(dragRegion_);

    topContent_ = Grid{};
    topContent_.Padding(Thickness{ 12, 0, 0, 0 });
    topContent_.Height(52);
    AddCol(topContent_, GridLength(0.0, GridUnitType::Auto));
    AddCol(topContent_, Star());
    AddCol(topContent_, GridLength(0.0, GridUnitType::Auto));
    AddCol(topContent_, GridLength(142.0, GridUnitType::Pixel));
    titleBar_.Children().Append(topContent_);

    sidebarToggleBtn_ = makeIconButton(kGlyphHamburger, L"切换侧栏", L"显示或隐藏侧栏", 36, 16);
    sidebarToggleBtn_.Click([this](auto&&, auto&&) { ToggleSidebar(); });
    topContent_.Children().Append(sidebarToggleBtn_);

    Grid titleArea;
    titleArea.Margin(Thickness{ 4, 0, 8, 0 });
    titleArea.VerticalAlignment(VerticalAlignment::Center);
    AddCol(titleArea, GridLength(0.0, GridUnitType::Auto));
    AddCol(titleArea, GridLength(0.0, GridUnitType::Auto));
    AddCol(titleArea, GridLength(0.0, GridUnitType::Auto));
    AddCol(titleArea, Star());
    Grid::SetColumn(titleArea, 1);
    topContent_.Children().Append(titleArea);

    StackPanel brand;
    brand.Orientation(Orientation::Horizontal);
    brand.Spacing(8);
    brand.VerticalAlignment(VerticalAlignment::Center);
    brandMark_ = Border{};
    brandMark_.Width(26);
    brandMark_.Height(26);
    brandMark_.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    brandMark_.Background(makeBrush(palette_.accent));
    brandMark_.Tag(box_value(hstring(L"bg:accent")));
    auto markIcon = makeGlyphIcon(kGlyphPhoto, 14, L"fg:onaccent");
    markIcon.HorizontalAlignment(HorizontalAlignment::Center);
    markIcon.VerticalAlignment(VerticalAlignment::Center);
    brandMark_.Child(markIcon);
    brand.Children().Append(brandMark_);
    brandText_ = makeText(L"拾景", 15.5, L"fg:primary", true);
    brand.Children().Append(brandText_);
    titleArea.Children().Append(brand);

    titleDivider_ = makeDivider(false);
    titleDivider_.Height(18);
    titleDivider_.Margin(Thickness{ 14, 0, 12, 0 });
    titleDivider_.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetColumn(titleDivider_, 1);
    titleArea.Children().Append(titleDivider_);

    folderLabel_ = makeText(L"", 12.5, L"fg:secondary");
    folderLabel_.TextTrimming(TextTrimming::CharacterEllipsis);
    folderLabel_.MaxWidth(210);
    folderLabel_.Margin(Thickness{ 0, 0, 0, 0 });
    Grid::SetColumn(folderLabel_, 2);
    titleArea.Children().Append(folderLabel_);

    fileLabel_ = makeText(L"", 13.5, L"fg:primary", true);
    fileLabel_.TextTrimming(TextTrimming::CharacterEllipsis);
    fileLabel_.HorizontalAlignment(HorizontalAlignment::Left);
    fileLabel_.Margin(Thickness{ 8, 0, 0, 0 });
    Grid::SetColumn(fileLabel_, 3);
    titleArea.Children().Append(fileLabel_);

    StackPanel actions;
    actions.Orientation(Orientation::Horizontal);
    actions.Spacing(4);
    actions.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetColumn(actions, 2);
    topContent_.Children().Append(actions);

    // 模式切换分段按钮
    modeToggle_ = Border{};
    modeToggle_.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
    modeToggle_.Background(makeBrush(palette_.subtle));
    modeToggle_.Padding(Thickness{ 2, 2, 2, 2 });
    modeToggle_.Tag(box_value(hstring(L"bg:subtle")));
    StackPanel modeStack;
    modeStack.Orientation(Orientation::Horizontal);
    modeStack.Spacing(1);
    auto makeMode = [&](const wchar_t* glyph, const wchar_t* text, const wchar_t* name, TextBlock& textOut) {
        Button b;
        b.Height(32);
        b.Padding(Thickness{ 9, 4, 10, 4 });
        b.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
        b.BorderThickness(Thickness{ 0, 0, 0, 0 });
        b.Background(makeBrush(withAlpha(palette_.primary, 0)));
        StackPanel sp;
        sp.Orientation(Orientation::Horizontal);
        sp.Spacing(5);
        sp.VerticalAlignment(VerticalAlignment::Center);
        auto ic = makeGlyphIcon(glyph, 14, L"fg:primary");
        sp.Children().Append(ic);
        textOut = makeText(text, 12.5, L"fg:primary");
        sp.Children().Append(textOut);
        b.Content(sp);
        setAutomationName(b, name);
        setToolTip(b, name);
        b.UseSystemFocusVisuals(true);
        AutomationProperties::SetHelpText(b, hstring(name));
        return b;
    };
    modeSingleBtn_ = makeMode(kGlyphPhoto, L"单图", L"单图视图", modeSingleText_);
    modeGridBtn_ = makeMode(kGlyphGrid, L"网格", L"网格视图", modeGridText_);
    modeSingleBtn_.Click([this](auto&&, auto&&) { SetGridMode(false); });
    modeGridBtn_.Click([this](auto&&, auto&&) { SetGridMode(true); });
    modeStack.Children().Append(modeSingleBtn_);
    modeStack.Children().Append(modeGridBtn_);
    modeToggle_.Child(modeStack);
    actions.Children().Append(modeToggle_);

    favoriteBtn_ = makeIconButton(kGlyphStar, L"收藏当前文件夹", L"收藏当前文件夹 (Ctrl+D)", 36, 16);
    favoriteBtn_.Margin(Thickness{ 4, 0, 0, 0 });
    actions.Children().Append(favoriteBtn_);

    moreBtn_ = makeIconButton(kGlyphMore, L"更多操作", L"更多", 36, 16);
    moreBtn_.Click([this](auto&&, auto&&) { ShowMoreMenu(moreBtn_); });
    actions.Children().Append(moreBtn_);
}

void MainWindow::BuildCanvasHost() {
    canvasHost_ = Grid{};
    canvasHost_.Tag(box_value(hstring(L"bg:canvas")));
    canvasHost_.Background(makeBrush(palette_.canvas));
    canvasHost_.HorizontalAlignment(HorizontalAlignment::Stretch);
    canvasHost_.VerticalAlignment(VerticalAlignment::Stretch);

    swapPanel_ = SwapChainPanel{};
    swapPanel_.HorizontalAlignment(HorizontalAlignment::Stretch);
    swapPanel_.VerticalAlignment(VerticalAlignment::Stretch);
    swapPanel_.SizeChanged([this](auto&&, auto&&) { OnCanvasMetricsChanged(); });
    swapPanel_.CompositionScaleChanged([this](auto&&, auto&&) { OnCanvasMetricsChanged(); });
    swapPanel_.Loaded([this](auto&&, auto&&) { debugLog(L"swapPanel Loaded"); EnsureRenderer(); OnCanvasMetricsChanged(); });
    canvasHost_.Children().Append(swapPanel_);

    fallbackImage_ = Image{};
    fallbackImage_.Stretch(Stretch::Uniform);
    fallbackImage_.HorizontalAlignment(HorizontalAlignment::Stretch);
    fallbackImage_.VerticalAlignment(VerticalAlignment::Stretch);
    fallbackImage_.Visibility(Visibility::Collapsed);
    fallbackImage_.IsHitTestVisible(false);
    canvasHost_.Children().Append(fallbackImage_);

    canvasInput_ = Grid{};
    canvasInput_.HorizontalAlignment(HorizontalAlignment::Stretch);
    canvasInput_.VerticalAlignment(VerticalAlignment::Stretch);
    canvasInput_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    canvasInput_.IsDoubleTapEnabled(true);
    canvasInput_.IsHoldingEnabled(false);
    canvasInput_.PointerWheelChanged([this](auto&& s, auto&& e) { OnCanvasWheel(s, e); });
    canvasInput_.PointerPressed([this](auto&& s, auto&& e) { OnCanvasPointerPressed(s, e); });
    canvasInput_.PointerMoved([this](auto&& s, auto&& e) { OnCanvasPointerMoved(s, e); });
    canvasInput_.PointerReleased([this](auto&& s, auto&& e) { OnCanvasPointerReleased(s, e); });
    canvasInput_.PointerCanceled([this](auto&& s, auto&& e) { OnCanvasPointerCanceled(s, e); });
    canvasInput_.PointerCaptureLost([this](auto&& s, auto&& e) { OnCanvasPointerCanceled(s, e); });
    canvasInput_.DoubleTapped([this](auto&& s, auto&& e) { OnCanvasDoubleTapped(s, e); });
    canvasInput_.PointerExited([this](auto&& s, auto&& e) { OnCanvasPointerExited(s, e); });
    canvasHost_.Children().Append(canvasInput_);

    BuildEmptyState();
    canvasHost_.Children().Append(emptyState_);

    // 网格视图
    gridHost_ = Grid{};
    gridHost_.Visibility(Visibility::Collapsed);
    gridHost_.Tag(box_value(hstring(L"bg:page")));
    gridHost_.Background(makeBrush(palette_.page));
    AddRow(gridHost_, GridLength(46.0, GridUnitType::Pixel));
    AddRow(gridHost_, Star());
    gridHeader_ = Grid{};
    gridHeader_.Padding(Thickness{ 18, 6, 18, 0 });
    AddCol(gridHeader_, Star());
    AddCol(gridHeader_, GridLength(0.0, GridUnitType::Auto));
    gridCountLabel_ = makeText(L"", 13, L"fg:secondary");
    gridHeader_.Children().Append(gridCountLabel_);
    sortBtn_ = makeTextButton(kGlyphSort, L"名称 ↑", L"排序方式", L"更改排序");
    sortBtn_.Padding(Thickness{ 8, 4, 10, 4 });
    sortBtn_.MinHeight(32);
    sortBtn_.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
    sortBtn_.Click([this](auto&&, auto&&) { ApplySortMenu(); });
    Grid::SetColumn(sortBtn_, 1);
    gridHeader_.Children().Append(sortBtn_);
    Grid::SetRow(gridHeader_, 0);
    gridHost_.Children().Append(gridHeader_);

    grid_.setRequester([this](const shijing::FileEntry& entry, std::uint32_t tw, std::uint32_t th, ThumbnailCallback cb) {
        RequestThumbnail(entry, tw, th, std::move(cb));
    });
    grid_.setOnOpen([this](int index) { OnGridOpen(index); });
    auto gridRoot = grid_.root();
    Grid::SetRow(gridRoot, 1);
    gridHost_.Children().Append(gridRoot);
    canvasHost_.Children().Append(gridHost_);

    BuildInfoPanel();
    canvasHost_.Children().Append(infoPanel_);

    BuildLoadingChip();
    canvasHost_.Children().Append(loadingChip_);

    BuildErrorOverlay();
    canvasHost_.Children().Append(errorOverlay_);

    BuildQuickBar();
    canvasHost_.Children().Append(quickBar_);
}

void MainWindow::BuildBottomBar() {
    bottomBar_ = Border{};
    bottomBar_.Height(48);
    bottomBar_.BorderThickness(Thickness{ 0, 1, 0, 0 });
    bottomBar_.Tag(box_value(hstring(L"bg:toolbar|bd:border")));
    bottomBar_.Background(makeBrush(palette_.toolbar));
    bottomBar_.BorderBrush(makeBrush(palette_.border));

    Grid bar;
    bar.Padding(Thickness{ 10, 0, 10, 0 });
    AddCol(bar, GridLength(0.0, GridUnitType::Auto));
    AddCol(bar, Star());
    AddCol(bar, GridLength(0.0, GridUnitType::Auto));
    bottomBar_.Child(bar);

    StackPanel left;
    left.Orientation(Orientation::Horizontal);
    left.Spacing(2);
    left.VerticalAlignment(VerticalAlignment::Center);
    prevBtn_ = makeIconButton(kGlyphLeft, L"上一张", L"上一张 (←)", 34, 15);
    prevBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Previous, false); });
    indexLabel_ = makeText(L"0 / 0", 12.5, L"fg:secondary");
    indexLabel_.MinWidth(82);
    indexLabel_.TextAlignment(TextAlignment::Center);
    nextBtn_ = makeIconButton(kGlyphRight, L"下一张", L"下一张 (→)", 34, 15);
    nextBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Next, false); });
    dimsLabel_ = makeText(L"", 12, L"fg:secondary");
    dimsLabel_.Margin(Thickness{ 12, 0, 0, 0 });
    left.Children().Append(prevBtn_);
    left.Children().Append(indexLabel_);
    left.Children().Append(nextBtn_);
    left.Children().Append(dimsLabel_);
    bar.Children().Append(left);

    StackPanel center;
    center.Orientation(Orientation::Horizontal);
    center.Spacing(2);
    center.HorizontalAlignment(HorizontalAlignment::Center);
    center.VerticalAlignment(VerticalAlignment::Center);
    zoomOutBtn_ = makeIconButton(kGlyphZoomOut, L"缩小", L"缩小 (-)", 34, 15);
    zoomOutBtn_.Click([this](auto&&, auto&&) { double px, py; CenterPhysical(px, py); ZoomBy(1.0 / 1.3, px, py); });
    zoomLabelBtn_ = makeTextButton(nullptr, L"适应", L"切换适应与 100%", L"在适应窗口和 100% 之间切换 (1)");
    zoomLabelBtn_.MinWidth(62);
    zoomLabelBtn_.Padding(Thickness{ 6, 4, 6, 4 });
    zoomLabelBtn_.Click([this](auto&&, auto&&) { double px, py; CenterPhysical(px, py); ToggleActualAt(px, py); });
    zoomInBtn_ = makeIconButton(kGlyphZoomIn, L"放大", L"放大 (+)", 34, 15);
    zoomInBtn_.Click([this](auto&&, auto&&) { double px, py; CenterPhysical(px, py); ZoomBy(1.3, px, py); });
    fitBtn_ = makeTextButton(nullptr, L"适应", L"适应窗口", L"适应窗口并居中 (0)");
    fitBtn_.MinHeight(34);
    fitBtn_.Padding(Thickness{ 10, 5, 10, 5 });
    fitBtn_.Click([this](auto&&, auto&&) { ResetFit(); });
    center.Children().Append(zoomOutBtn_);
    center.Children().Append(zoomLabelBtn_);
    center.Children().Append(zoomInBtn_);
    center.Children().Append(fitBtn_);
    Grid::SetColumn(center, 1);
    bar.Children().Append(center);

    StackPanel right;
    right.Orientation(Orientation::Horizontal);
    right.Spacing(2);
    right.VerticalAlignment(VerticalAlignment::Center);
    playPauseBtn_ = makeIconButton(L"\uE768", L"播放动画", L"播放动画 (Space)", 34, 15);
    playPauseBtn_.Visibility(Visibility::Collapsed);
    playPauseBtn_.Click([this](auto&&, auto&&) { ToggleAnimationPlayback(); });
    right.Children().Append(playPauseBtn_);
    infoBtn_ = makeIconButton(kGlyphInfo, L"图片信息", L"图片信息 (I)", 34, 15);
    infoBtn_.Click([this](auto&&, auto&&) { ToggleInfo(); });
    fullscreenBtn_ = makeIconButton(kGlyphFullscreen, L"全屏", L"全屏 (F11)", 34, 15);
    fullscreenBtn_.Click([this](auto&&, auto&&) { ToggleFullscreen(); });
    right.Children().Append(infoBtn_);
    right.Children().Append(fullscreenBtn_);
    Grid::SetColumn(right, 2);
    bar.Children().Append(right);
}

void MainWindow::BuildQuickBar() {
    quickBar_ = Border{};
    quickBar_.Visibility(Visibility::Collapsed);
    quickBar_.HorizontalAlignment(HorizontalAlignment::Center);
    quickBar_.VerticalAlignment(VerticalAlignment::Bottom);
    quickBar_.Margin(Thickness{ 0, 0, 0, 22 });
    quickBar_.Padding(Thickness{ 8, 6, 8, 6 });
    quickBar_.CornerRadius(CornerRadius{ 14, 14, 14, 14 });
    quickBar_.BorderThickness(Thickness{ 1, 1, 1, 1 });
    quickBar_.Tag(box_value(hstring(L"bg:glass|bd:border")));
    quickBar_.Background(makeBrush(palette_.cardGlass));
    quickBar_.BorderBrush(makeBrush(palette_.border));
    quickBar_.PointerEntered([this](auto&&, auto&&) { if (quickBarTimer_) quickBarTimer_.Stop(); });
    quickBar_.PointerExited([this](auto&&, auto&&) { ScheduleQuickBarHide(); });

    StackPanel bar;
    bar.Orientation(Orientation::Horizontal);
    bar.Spacing(2);
    bar.VerticalAlignment(VerticalAlignment::Center);

    quickPrevBtn_ = makeIconButton(kGlyphLeft, L"上一张", L"上一张 (←)", 34, 15);
    quickPrevBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Previous, false); });
    quickIndexLabel_ = makeText(L"0 / 0", 12.5, L"fg:secondary");
    quickIndexLabel_.MinWidth(72);
    quickIndexLabel_.TextAlignment(TextAlignment::Center);
    quickNextBtn_ = makeIconButton(kGlyphRight, L"下一张", L"下一张 (→)", 34, 15);
    quickNextBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Next, false); });
    bar.Children().Append(quickPrevBtn_);
    bar.Children().Append(quickIndexLabel_);
    bar.Children().Append(quickNextBtn_);
    quickPlayPauseBtn_ = makeIconButton(L"\uE768", L"播放动画", L"播放动画 (Space)", 34, 15);
    quickPlayPauseBtn_.Visibility(Visibility::Collapsed);
    quickPlayPauseBtn_.Click([this](auto&&, auto&&) { ToggleAnimationPlayback(); });
    bar.Children().Append(quickPlayPauseBtn_);
    auto sep1 = makeDivider(false); sep1.Height(20); sep1.Margin(Thickness{ 5, 0, 5, 0 }); bar.Children().Append(sep1);

    quickZoomOutBtn_ = makeIconButton(kGlyphZoomOut, L"缩小", L"缩小 (-)", 34, 15);
    quickZoomOutBtn_.Click([this](auto&&, auto&&) { double px, py; CenterPhysical(px, py); ZoomBy(1.0 / 1.3, px, py); });
    quickZoomLabelBtn_ = makeTextButton(nullptr, L"适应", L"切换适应与 100%", L"在适应窗口和 100% 之间切换 (1)");
    quickZoomLabelBtn_.MinWidth(58);
    quickZoomLabelBtn_.Padding(Thickness{ 6, 4, 6, 4 });
    quickZoomLabelBtn_.Click([this](auto&&, auto&&) { double px, py; CenterPhysical(px, py); ToggleActualAt(px, py); });
    quickZoomInBtn_ = makeIconButton(kGlyphZoomIn, L"放大", L"放大 (+)", 34, 15);
    quickZoomInBtn_.Click([this](auto&&, auto&&) { double px, py; CenterPhysical(px, py); ZoomBy(1.3, px, py); });
    quickFitBtn_ = makeIconButton(L"\uE9A6", L"适应窗口", L"适应窗口并居中 (0)", 34, 15);
    quickFitBtn_.Click([this](auto&&, auto&&) { ResetFit(); });
    bar.Children().Append(quickZoomOutBtn_);
    bar.Children().Append(quickZoomLabelBtn_);
    bar.Children().Append(quickZoomInBtn_);
    bar.Children().Append(quickFitBtn_);
    auto sep2 = makeDivider(false); sep2.Height(20); sep2.Margin(Thickness{ 5, 0, 5, 0 }); bar.Children().Append(sep2);

    quickInfoBtn_ = makeIconButton(kGlyphInfo, L"图片信息", L"图片信息 (I)", 34, 15);
    quickInfoBtn_.Click([this](auto&&, auto&&) { ToggleInfo(); });
    quickFullscreenBtn_ = makeIconButton(kGlyphFullscreen, L"全屏", L"全屏 (F11)", 34, 15);
    quickFullscreenBtn_.Click([this](auto&&, auto&&) { ToggleFullscreen(); });
    bar.Children().Append(quickInfoBtn_);
    bar.Children().Append(quickFullscreenBtn_);
    quickBar_.Child(bar);
}

void MainWindow::BuildLoadingChip() {
    loadingChip_ = Border{};
    loadingChip_.Visibility(Visibility::Collapsed);
    loadingChip_.HorizontalAlignment(HorizontalAlignment::Center);
    loadingChip_.VerticalAlignment(VerticalAlignment::Top);
    loadingChip_.Margin(Thickness{ 0, 14, 0, 0 });
    loadingChip_.Padding(Thickness{ 12, 6, 12, 6 });
    loadingChip_.CornerRadius(CornerRadius{ 16, 16, 16, 16 });
    loadingChip_.BorderThickness(Thickness{ 1, 1, 1, 1 });
    loadingChip_.Tag(box_value(hstring(L"bg:glass|bd:border")));
    loadingChip_.Background(makeBrush(palette_.cardGlass));
    loadingChip_.BorderBrush(makeBrush(palette_.border));
    StackPanel row;
    row.Orientation(Orientation::Horizontal);
    row.Spacing(8);
    row.VerticalAlignment(VerticalAlignment::Center);
    loadingRing_ = ProgressRing{};
    loadingRing_.Width(15);
    loadingRing_.Height(15);
    loadingRing_.IsActive(true);
    loadingRing_.Foreground(makeBrush(palette_.accent));
    loadingRing_.Tag(box_value(hstring(L"fg:accent")));
    row.Children().Append(loadingRing_);
    loadingText_ = makeText(L"", 12.5, L"fg:primary");
    row.Children().Append(loadingText_);
    chipRetryBtn_ = makeTextButton(nullptr, L"重试", L"重新加载细节", L"重新加载细节");
    chipRetryBtn_.MinHeight(26);
    chipRetryBtn_.Padding(Thickness{ 8, 2, 8, 2 });
    chipRetryBtn_.FontSize(12);
    chipRetryBtn_.Visibility(Visibility::Collapsed);
    chipRetryBtn_.Click([this](auto&&, auto&&) { RetryDetail(); });
    row.Children().Append(chipRetryBtn_);
    loadingChip_.Child(row);
}

void MainWindow::BuildEmptyState() {
    emptyState_ = Border{};
    emptyState_.HorizontalAlignment(HorizontalAlignment::Stretch);
    emptyState_.VerticalAlignment(VerticalAlignment::Stretch);
    emptyState_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    emptyState_.Visibility(Visibility::Collapsed);

    StackPanel stack;
    stack.HorizontalAlignment(HorizontalAlignment::Center);
    stack.VerticalAlignment(VerticalAlignment::Center);
    stack.MaxWidth(500);
    stack.Spacing(10);
    stack.Padding(Thickness{ 24, 24, 24, 24 });

    Border mark;
    mark.Width(70);
    mark.Height(70);
    mark.CornerRadius(CornerRadius{ 35, 35, 35, 35 });
    mark.Background(makeBrush(palette_.accent));
    mark.HorizontalAlignment(HorizontalAlignment::Center);
    mark.Tag(box_value(hstring(L"bg:accent")));
    auto markIcon = makeGlyphIcon(kGlyphPhoto, 30, L"fg:onaccent");
    markIcon.HorizontalAlignment(HorizontalAlignment::Center);
    markIcon.VerticalAlignment(VerticalAlignment::Center);
    mark.Child(markIcon);
    stack.Children().Append(mark);

    emptyTitle_ = makeText(L"拾景", 24, L"fg:primary", true);
    emptyTitle_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyTitle_.TextAlignment(TextAlignment::Center);
    stack.Children().Append(emptyTitle_);

    emptyDesc_ = makeText(L"", 14, L"fg:secondary");
    emptyDesc_.TextWrapping(TextWrapping::Wrap);
    emptyDesc_.TextAlignment(TextAlignment::Center);
    emptyDesc_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyDesc_.MaxWidth(430);
    emptyDesc_.LineHeight(22);
    stack.Children().Append(emptyDesc_);

    StackPanel buttons;
    buttons.Orientation(Orientation::Horizontal);
    buttons.Spacing(10);
    buttons.HorizontalAlignment(HorizontalAlignment::Center);
    buttons.Margin(Thickness{ 0, 8, 0, 0 });
    emptyOpenImageBtn_ = MakePrimaryButton(kGlyphOpenFile, L"打开图片", L"打开图片 (Ctrl+O)");
    emptyOpenImageBtn_.Click([this](auto&&, auto&&) { OpenImagePicker(); });
    emptyOpenFolderBtn_ = MakeSecondaryButton(kGlyphOpenFolder, L"打开文件夹", L"打开文件夹 (Ctrl+Shift+O)");
    emptyOpenFolderBtn_.Click([this](auto&&, auto&&) { OpenFolderPicker(); });
    emptyRelocateBtn_ = MakeSecondaryButton(kGlyphRefresh, L"重新定位文件夹", L"重新定位文件夹");
    emptyRelocateBtn_.Visibility(Visibility::Collapsed);
    emptyRelocateBtn_.Click([this](auto&&, auto&&) { OpenFolderPicker(); });
    buttons.Children().Append(emptyOpenImageBtn_);
    buttons.Children().Append(emptyOpenFolderBtn_);
    buttons.Children().Append(emptyRelocateBtn_);
    stack.Children().Append(buttons);

    emptyDropHint_ = makeText(L"也可以把图片或文件夹拖到窗口里", 12.5, L"fg:muted");
    emptyDropHint_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyDropHint_.TextAlignment(TextAlignment::Center);
    stack.Children().Append(emptyDropHint_);

    emptyState_.Child(stack);
}

void MainWindow::BuildErrorOverlay() {
    errorOverlay_ = Border{};
    errorOverlay_.Visibility(Visibility::Collapsed);
    errorOverlay_.HorizontalAlignment(HorizontalAlignment::Stretch);
    errorOverlay_.VerticalAlignment(VerticalAlignment::Stretch);
    errorOverlay_.Tag(box_value(hstring(L"bg:canvas")));
    errorOverlay_.Background(makeBrush(palette_.canvas));

    Border card;
    card.Width(470);
    card.Padding(Thickness{ 28, 26, 28, 24 });
    card.CornerRadius(CornerRadius{ 14, 14, 14, 14 });
    card.BorderThickness(Thickness{ 1, 1, 1, 1 });
    card.HorizontalAlignment(HorizontalAlignment::Center);
    card.VerticalAlignment(VerticalAlignment::Center);
    card.Tag(box_value(hstring(L"bg:card|bd:border")));
    card.Background(makeBrush(palette_.card));
    card.BorderBrush(makeBrush(palette_.border));

    StackPanel stack;
    stack.Spacing(9);
    stack.HorizontalAlignment(HorizontalAlignment::Center);
    Border iconHost;
    iconHost.Width(58);
    iconHost.Height(58);
    iconHost.CornerRadius(CornerRadius{ 29, 29, 29, 29 });
    iconHost.HorizontalAlignment(HorizontalAlignment::Center);
    iconHost.Tag(box_value(hstring(L"bg:dangersoft")));
    iconHost.Background(makeBrush(palette_.dangerSoft));
    errorIcon_ = makeGlyphIcon(kGlyphError, 25, L"fg:danger");
    errorIcon_.HorizontalAlignment(HorizontalAlignment::Center);
    errorIcon_.VerticalAlignment(VerticalAlignment::Center);
    iconHost.Child(errorIcon_);
    stack.Children().Append(iconHost);

    errorTitle_ = makeText(L"无法打开这张图片", 18, L"fg:primary", true);
    errorTitle_.HorizontalAlignment(HorizontalAlignment::Center);
    errorTitle_.TextAlignment(TextAlignment::Center);
    stack.Children().Append(errorTitle_);

    errorFile_ = makeText(L"", 13, L"fg:secondary");
    errorFile_.HorizontalAlignment(HorizontalAlignment::Center);
    errorFile_.TextAlignment(TextAlignment::Center);
    errorFile_.TextTrimming(TextTrimming::CharacterEllipsis);
    errorFile_.MaxWidth(400);
    stack.Children().Append(errorFile_);

    errorMessage_ = makeText(L"", 13, L"fg:secondary");
    errorMessage_.TextWrapping(TextWrapping::Wrap);
    errorMessage_.TextAlignment(TextAlignment::Center);
    errorMessage_.HorizontalAlignment(HorizontalAlignment::Center);
    errorMessage_.MaxWidth(400);
    errorMessage_.LineHeight(20);
    stack.Children().Append(errorMessage_);

    StackPanel buttons;
    buttons.Orientation(Orientation::Horizontal);
    buttons.Spacing(8);
    buttons.HorizontalAlignment(HorizontalAlignment::Center);
    buttons.Margin(Thickness{ 0, 10, 0, 0 });
    errorRetryBtn_ = MakePrimaryButton(kGlyphRefresh, L"重试", L"重试");
    errorRetryBtn_.Click([this](auto&&, auto&&) { HandleErrorRetry(); });
    errorNextBtn_ = MakeSecondaryButton(kGlyphRight, L"下一张", L"下一张");
    errorNextBtn_.Click([this](auto&&, auto&&) { HandleErrorNext(); });
    errorSecondaryBtn_ = MakeSecondaryButton(kGlyphOpenFolder, L"打开文件夹", L"打开文件夹");
    errorSecondaryBtn_.Margin(Thickness{ 0, 0, 0, 0 });
    errorSecondaryBtn_.Click([this](auto&&, auto&&) { HandleErrorSecondary(); });
    errorSecondaryText_ = nullptr;
    errorSecondaryIcon_ = nullptr;
    buttons.Children().Append(errorRetryBtn_);
    buttons.Children().Append(errorNextBtn_);
    buttons.Children().Append(errorSecondaryBtn_);
    stack.Children().Append(buttons);
    card.Child(stack);
    errorOverlay_.Child(card);
}

void MainWindow::BuildInfoPanel() {
    infoPanel_ = Border{};
    infoPanel_.Visibility(Visibility::Collapsed);
    infoPanel_.Width(304);
    infoPanel_.HorizontalAlignment(HorizontalAlignment::Right);
    infoPanel_.VerticalAlignment(VerticalAlignment::Top);
    infoPanel_.Margin(Thickness{ 0, 14, 16, 0 });
    infoPanel_.Padding(Thickness{ 16, 12, 16, 14 });
    infoPanel_.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    infoPanel_.BorderThickness(Thickness{ 1, 1, 1, 1 });
    infoPanel_.Tag(box_value(hstring(L"bg:glass|bd:border")));
    infoPanel_.Background(makeBrush(palette_.cardGlass));
    infoPanel_.BorderBrush(makeBrush(palette_.border));

    StackPanel stack;
    stack.Spacing(7);
    Grid header;
    AddCol(header, Star());
    AddCol(header, GridLength(0.0, GridUnitType::Auto));
    auto title = makeText(L"图片信息", 14, L"fg:primary", true);
    header.Children().Append(title);
    auto close = makeIconButton(kGlyphClose, L"关闭图片信息", L"关闭 (Esc)", 28, 12);
    close.Click([this](auto&&, auto&&) { ToggleInfo(); });
    Grid::SetColumn(close, 1);
    header.Children().Append(close);
    stack.Children().Append(header);
    stack.Children().Append(makeDivider(true));

    auto addRow = [&](const wchar_t* label, TextBlock& value) {
        StackPanel row;
        row.Spacing(2);
        row.Margin(Thickness{ 0, 2, 0, 3 });
        auto l = makeText(label, 11.5, L"fg:muted");
        value = makeText(L"—", 13, L"fg:primary");
        value.TextWrapping(TextWrapping::Wrap);
        row.Children().Append(l);
        row.Children().Append(value);
        stack.Children().Append(row);
    };
    addRow(L"名称", infoName_);
    addRow(L"尺寸", infoDims_);
    addRow(L"格式与方向", infoFormat_);
    addRow(L"文件大小", infoSize_);
    addRow(L"修改时间", infoModified_);
    addRow(L"所在文件夹", infoFolder_);
    addRow(L"序号", infoIndex_);
    addRow(L"呈现质量", infoQuality_);
    infoPanel_.Child(stack);
}

void MainWindow::BuildOverlays() {
    toast_ = Border{};
    toast_.Visibility(Visibility::Collapsed);
    toast_.HorizontalAlignment(HorizontalAlignment::Center);
    toast_.VerticalAlignment(VerticalAlignment::Bottom);
    toast_.Margin(Thickness{ 0, 0, 0, 62 });
    toast_.Padding(Thickness{ 14, 8, 8, 8 });
    toast_.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    toast_.BorderThickness(Thickness{ 1, 1, 1, 1 });
    toast_.Tag(box_value(hstring(L"bg:glass|bd:border")));
    toast_.Background(makeBrush(palette_.cardGlass));
    toast_.BorderBrush(makeBrush(palette_.border));
    StackPanel row;
    row.Orientation(Orientation::Horizontal);
    row.Spacing(8);
    row.VerticalAlignment(VerticalAlignment::Center);
    toastText_ = makeText(L"", 13, L"fg:primary");
    row.Children().Append(toastText_);
    toastActionBtn_ = makeTextButton(nullptr, L"撤销", L"撤销", L"");
    toastActionBtn_.MinHeight(28);
    toastActionBtn_.Padding(Thickness{ 8, 2, 8, 2 });
    toastActionBtn_.Visibility(Visibility::Collapsed);
    toastActionBtn_.Click([this](auto&&, auto&&) {
        if (toastAction_) {
            auto action = toastAction_;
            HideToast();
            action();
        }
    });
    row.Children().Append(toastActionBtn_);
    toast_.Child(row);
    Grid::SetRowSpan(toast_, 2);

    root_.Children().Append(toast_);

    // 模态对话框层
    dialogLayer_ = Grid{};
    dialogLayer_.Visibility(Visibility::Collapsed);
    Grid::SetRowSpan(dialogLayer_, 2);
    Canvas::SetZIndex(dialogLayer_, 60);
    auto scrim = Border{};
    scrim.Background(makeBrush(palette_.scrim));
    scrim.Tag(box_value(hstring(L"bg:scrim")));
    scrim.PointerPressed([this](auto&&, auto&&) { CloseDialog(); });
    dialogLayer_.Children().Append(scrim);
    dialogCard_ = Border{};
    dialogCard_.Width(520);
    dialogCard_.MaxHeight(640);
    dialogCard_.CornerRadius(CornerRadius{ 14, 14, 14, 14 });
    dialogCard_.Padding(Thickness{ 24, 20, 24, 20 });
    dialogCard_.BorderThickness(Thickness{ 1, 1, 1, 1 });
    dialogCard_.HorizontalAlignment(HorizontalAlignment::Center);
    dialogCard_.VerticalAlignment(VerticalAlignment::Center);
    dialogCard_.Background(makeBrush(palette_.card));
    dialogCard_.BorderBrush(makeBrush(palette_.border));
    dialogCard_.Tag(box_value(hstring(L"bg:card|bd:border")));
    dialogCard_.PointerPressed([this](auto&&, auto&&) {});
    ScrollViewer scroll;
    scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
    dialogBody_ = StackPanel{};
    dialogBody_.Spacing(12);
    scroll.Content(dialogBody_);
    dialogCard_.Child(scroll);
    dialogLayer_.Children().Append(dialogCard_);
    root_.Children().Append(dialogLayer_);
}

// ============================================================ 主题与自适应

void MainWindow::ApplyThemeToUi() {
    debugLog(L"ApplyThemeToUi enter");
    bool systemDark = false;
    DWORD value = 1, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        systemDark = (value == 0);
    }
    const bool systemHc = SystemHighContrastOn();
    highContrastActive_ = systemHc || highContrastSim_;
    themeDark_ = (themeSetting_ == L"dark") || (themeSetting_ == L"system" && systemDark);
    // 高对比度优先于自定义 light/dark：真实系统高对比度用系统颜色；测试模拟用固定黑底高对比配色。
    palette_ = highContrastActive_ ? highContrastPalette(systemHc) : paletteFor(themeDark_);
    if (root_) {
        applyThemeToTree(root_, palette_);
        // 主操作按钮文字与图标需显式重新着色。
        if (brandMark_) applyRoleToElement(brandMark_, L"bg:accent", palette_);
        grid_.setPalette(palette_);
        strip_.setPalette(palette_);
    }
    // 系统标题栏按钮跟随主题。
    try {
        auto titleBar = AppWindow().TitleBar();
        auto boxed = box_value(withAlpha(palette_.primary, 0)).as<winrt::Windows::Foundation::IReference<winrt::Windows::UI::Color>>();
        if (titleBar) {
            titleBar.ButtonBackgroundColor(boxed);
            titleBar.ButtonInactiveBackgroundColor(boxed);
            auto fg = box_value(palette_.primary).as<winrt::Windows::Foundation::IReference<winrt::Windows::UI::Color>>();
            titleBar.ButtonForegroundColor(fg);
            titleBar.ButtonHoverForegroundColor(fg);
            titleBar.ButtonHoverBackgroundColor(box_value(withAlpha(palette_.primary, 24)).as<winrt::Windows::Foundation::IReference<winrt::Windows::UI::Color>>());
            titleBar.ButtonPressedBackgroundColor(box_value(withAlpha(palette_.primary, 40)).as<winrt::Windows::Foundation::IReference<winrt::Windows::UI::Color>>());
            titleBar.ButtonInactiveForegroundColor(box_value(palette_.muted).as<winrt::Windows::Foundation::IReference<winrt::Windows::UI::Color>>());
        }
    } catch (...) {}
    UpdateModeButtons();
    UpdateZoomUi();
    UpdateLoadingChip();
    debugLog(L"ApplyThemeToUi: before RenderCanvasNow");
    RenderCanvasNow();
    debugLog(L"ApplyThemeToUi exit");
}

void MainWindow::ApplyResponsiveLayout(double widthDip) {
    debugLog(L"ApplyResponsiveLayout " + std::to_wstring(widthDip));
    if (!root_) return;
    const bool compact = widthDip <= 525.0;
    compactLayout_ = compact;
    const bool showDims = widthDip > 800.0;
    if (dimsLabel_) dimsLabel_.Visibility(showDims ? Visibility::Visible : Visibility::Collapsed);
    const bool wideMode = widthDip > 660.0;
    if (modeSingleText_) modeSingleText_.Visibility(wideMode ? Visibility::Visible : Visibility::Collapsed);
    if (modeGridText_) modeGridText_.Visibility(wideMode ? Visibility::Visible : Visibility::Collapsed);
    const bool showFolder = widthDip > 760.0;
    if (folderLabel_) folderLabel_.Visibility(showFolder ? Visibility::Visible : Visibility::Collapsed);
    if (titleDivider_) titleDivider_.Visibility(showFolder ? Visibility::Visible : Visibility::Collapsed);
    // ≤525 DIP 紧凑布局：保留侧栏切换、模式切换、翻图、倍率与“更多”；次要操作收进更多菜单。
    if (favoriteBtn_) favoriteBtn_.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
    if (infoBtn_) infoBtn_.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
    if (fullscreenBtn_) fullscreenBtn_.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
    if (moreBtn_) moreBtn_.Visibility(Visibility::Visible);
    if (modeToggle_) modeToggle_.Visibility(QuickLook() ? Visibility::Collapsed : Visibility::Visible);
    if (sidebarToggleBtn_) sidebarToggleBtn_.Visibility(QuickLook() ? Visibility::Collapsed : Visibility::Visible);
    UpdateSidebarLayout();
    debugLog(L"ApplyResponsiveLayout done");
}

void MainWindow::OnRootSizeChanged(const IInspectable&, SizeChangedEventArgs const& args) {
    static int sizeLogCount = 0;
    if (sizeLogCount++ < 12) debugLog(L"OnRootSizeChanged " + std::to_wstring(args.NewSize().Width) + L"x" + std::to_wstring(args.NewSize().Height));
    rootWidthDip_ = args.NewSize().Width;
    rootHeightDip_ = args.NewSize().Height;
    ApplyResponsiveLayout(rootWidthDip_);
    debugLog(L"OnRootSizeChanged before strip relayout");
    if (stripHost_ && stripHost_.Visibility() == Visibility::Visible) strip_.relayout();
    debugLog(L"OnRootSizeChanged after strip relayout");
    if (gridHost_ && gridHost_.Visibility() == Visibility::Visible) grid_.relayout();
    debugLog(L"OnRootSizeChanged done");
}

void MainWindow::ApplySortMenu() {
    if (!sortBtn_) return;
    MenuFlyout flyout;
    auto addOption = [&](const wchar_t* label, shijing::SortField field, bool desc) {
        auto item = makeMenuItem(label);
        const bool active = sort_.field == field && sort_.descending == desc;
        if (active) item.Icon(makeGlyphIcon(L"\uE73E", 14, L"fg:accent"));
        item.Click([this, field, desc](auto&&, auto&&) { SetSort(shijing::SortSpec{ field, desc }); });
        flyout.Items().Append(item);
    };
    addOption(L"名称 ↑", shijing::SortField::Name, false);
    addOption(L"名称 ↓", shijing::SortField::Name, true);
    addOption(L"修改时间（新 → 旧）", shijing::SortField::Modified, true);
    addOption(L"修改时间（旧 → 新）", shijing::SortField::Modified, false);
    addOption(L"文件大小（大 → 小）", shijing::SortField::Size, true);
    addOption(L"文件大小（小 → 大）", shijing::SortField::Size, false);
    flyout.ShowAt(sortBtn_);
}

void MainWindow::UpdateModeButtons() {
    if (!modeSingleBtn_ || !modeGridBtn_) return;
    auto style = [&](Button const& button, TextBlock const& label, bool active) {
        if (!button) return;
        button.Background(makeBrush(active ? palette_.selected : withAlpha(palette_.primary, 0)));
        button.Foreground(makeBrush(active ? palette_.accent : palette_.primary));
        if (label) {
            label.Foreground(makeBrush(active ? palette_.accent : palette_.primary));
            if (active) label.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            else label.FontWeight(winrt::Windows::UI::Text::FontWeights::Normal());
        }
        if (auto sp = button.Content().try_as<StackPanel>()) {
            for (uint32_t i = 0; i < sp.Children().Size(); ++i) {
                if (auto ic = sp.Children().GetAt(i).try_as<FontIcon>()) {
                    ic.Foreground(makeBrush(active ? palette_.accent : palette_.secondary));
                }
            }
        }
    };
    style(modeSingleBtn_, modeSingleText_, !gridMode_);
    style(modeGridBtn_, modeGridText_, gridMode_);
    UpdateFavoriteButton();
}

// ============================================================ Toast 与快速查看浮动条

void MainWindow::ShowToast(const std::wstring& text, const std::wstring& actionLabel, std::function<void()> action) {
    if (!toast_) return;
    toastText_.Text(hstring(text));
    toastAction_ = actionLabel.empty() ? nullptr : std::move(action);
    if (actionLabel.empty()) {
        toastActionBtn_.Visibility(Visibility::Collapsed);
    } else {
        toastActionBtn_.Visibility(Visibility::Visible);
        if (auto sp = toastActionBtn_.Content().try_as<StackPanel>()) {
            for (uint32_t i = 0; i < sp.Children().Size(); ++i) {
                if (auto tb = sp.Children().GetAt(i).try_as<TextBlock>()) tb.Text(hstring(actionLabel));
            }
        } else {
            toastActionBtn_.Content(box_value(hstring(actionLabel)));
        }
    }
    toast_.Visibility(Visibility::Visible);
    if (toastTimer_) { toastTimer_.Stop(); toastTimer_.Start(); }
}

void MainWindow::HideToast() {
    toastAction_ = nullptr;
    if (toast_) toast_.Visibility(Visibility::Collapsed);
    if (toastTimer_) toastTimer_.Stop();
}

void MainWindow::ShowQuickBar(bool animate) {
    (void)animate;
    if (!quickBar_ || !QuickLook() || gridMode_) return;
    if (!entriesComplete_ && entries_.empty()) return;
    quickBar_.Visibility(Visibility::Visible);
    quickBarShown_ = true;
    if (quickBarTimer_) {
        quickBarTimer_.Stop();
        quickBarTimer_.Start();
    }
}

void MainWindow::HideQuickBar() {
    if (!quickBar_) return;
    quickBar_.Visibility(Visibility::Collapsed);
    quickBarShown_ = false;
}

void MainWindow::ScheduleQuickBarHide() {
    if (!QuickLook() || !quickBar_) return;
    if (!quickBarTimer_) return;
    quickBarTimer_.Stop();
    quickBarTimer_.Start();
}

// ============================================================ 信息面板

void MainWindow::UpdateInfoPanel() {
    if (!infoPanel_) return;
    // 网格模式跟随 gridFocus_（不读文件、不阻塞 UI）；单图/快看模式显示呈现项。
    const bool gridInfo = gridMode_ && gridFocus_ >= 0 && gridFocus_ < static_cast<int>(entries_.size());
    const shijing::FileEntry* e = gridInfo ? &entries_[static_cast<std::size_t>(gridFocus_)] : DisplayedEntry();
    if (!e && !QuickLook() && !gridInfo) e = SelectedEntry();
    if (!e) {
        infoName_.Text(L"—");
        infoDims_.Text(L"—");
        infoFormat_.Text(L"—");
        infoSize_.Text(L"—");
        infoModified_.Text(L"—");
        infoFolder_.Text(L"—");
        infoIndex_.Text(L"—");
        infoQuality_.Text(L"—");
        return;
    }
    infoName_.Text(hstring(e->name));
    infoFolder_.Text(hstring(currentDir_.empty() ? directoryOf(e->path) : currentDir_));
    infoSize_.Text(hstring(formatFileSize(e->revision.size)));
    infoModified_.Text(hstring(formatTime(e->revision.modifiedMs)));
    int shownIndex = gridInfo ? gridFocus_ : (presentedIsError_ ? selectedIndex_ : (presentedIndex_ >= 0 ? presentedIndex_ : selectedIndex_));
    if (shownIndex >= 0 && !entries_.empty()) {
        infoIndex_.Text(hstring(std::to_wstring(shownIndex + 1) + L" / " + std::to_wstring(entries_.size())));
    } else {
        infoIndex_.Text(L"—");
    }
    if (gridInfo) {
        // 网格项基础信息来自枚举 entry；尺寸只在呈现项恰为该网格焦点且已有帧元数据时显示，否则“—”。
        infoFormat_.Text(hstring(formatDisplayName(e->format)));
        if (hasCurrentFrame_ && renderer_.hasFrame() && presentedIndex_ == gridFocus_) {
            const auto& m = renderer_.frame().meta;
            infoDims_.Text(hstring(std::to_wstring(m.sourceWidth) + L" × " + std::to_wstring(m.sourceHeight)));
            std::wstring fmt = formatDisplayName(m.format);
            fmt += L" · 方向 ";
            fmt += std::to_wstring(m.orientation);
            if (m.hasAlpha) fmt += L" · 透明";
            infoFormat_.Text(hstring(fmt));
            infoQuality_.Text(L"网格浏览 · 已呈现");
        } else {
            infoDims_.Text(L"—");
            infoQuality_.Text(L"网格浏览");
        }
        return;
    }
    if (hasCurrentFrame_ && renderer_.hasFrame()) {
        const auto& m = renderer_.frame().meta;
        infoDims_.Text(hstring(std::to_wstring(m.sourceWidth) + L" × " + std::to_wstring(m.sourceHeight)));
        std::wstring fmt = formatDisplayName(m.format);
        fmt += L" · 方向 ";
        fmt += std::to_wstring(m.orientation);
        if (m.hasAlpha) fmt += L" · 透明";
        if (animated_ && animationLoaded_) fmt += L" · 动画 " + std::to_wstring(animInfo_.frameCount) + L" 帧";
        infoFormat_.Text(hstring(fmt));
        std::wstring quality;
        if (rendererFailed_) quality = L"兼容显示（XAML Writeable 路径）";
        else if (renderer_.frame().meta.width >= m.sourceWidth && renderer_.frame().meta.height >= m.sourceHeight) quality = L"完整原始像素";
        else if (loadingDetail_) quality = L"适屏预览 · 正在加载细节";
        else if (detailFailed_) quality = L"适屏预览 · 细节不可用";
        else quality = L"适屏预览";
        if (renderer_.frame().limitedPreview) quality += L" · 已按预算降级";
        infoQuality_.Text(hstring(quality));
    } else {
        infoDims_.Text(L"—");
        infoFormat_.Text(hstring(formatDisplayName(e->format)));
        infoQuality_.Text(L"—");
    }
}
