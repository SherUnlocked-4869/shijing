#include "pch.h"
#include "MainWindow.h"
#include "Ui/FluidDesign.h"

#include <algorithm>
#include <cmath>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Microsoft::UI::Xaml::Shapes;
using namespace winrt::Microsoft::UI::Xaml::Automation;
using namespace winrt::Windows::Foundation;
using namespace shijing::ui;
using namespace shijing::ui::fluid;

namespace {
constexpr wchar_t kGlyphHamburger[] = L"\uE700";
constexpr wchar_t kGlyphBack[] = L"\uE72B";
constexpr wchar_t kGlyphPhoto[] = L"\uE8B9";
constexpr wchar_t kGlyphGrid[] = L"\uE80A";
constexpr wchar_t kGlyphMore[] = L"\uE712";
constexpr wchar_t kGlyphStar[] = L"\uE734";
constexpr wchar_t kGlyphLeft[] = L"\uE76B";
constexpr wchar_t kGlyphRight[] = L"\uE76C";
constexpr wchar_t kGlyphZoomIn[] = L"\uE8A3";
constexpr wchar_t kGlyphZoomOut[] = L"\uE71F";
constexpr wchar_t kGlyphInfo[] = L"\uE946";
constexpr wchar_t kGlyphFullscreen[] = L"\uE740";
constexpr wchar_t kGlyphClose[] = L"\uE711";
constexpr wchar_t kGlyphOpenFile[] = L"\uE8E5";
constexpr wchar_t kGlyphOpenFolder[] = L"\uE838";
constexpr wchar_t kGlyphSort[] = L"\uE8CB";
constexpr wchar_t kGlyphRefresh[] = L"\uE72C";
constexpr wchar_t kGlyphWarning[] = L"\uE7BA";
constexpr wchar_t kGlyphError[] = L"\uE783";
constexpr wchar_t kGlyphStyle[] = L"\uE8A1";
constexpr wchar_t kGlyphPlay[] = L"\uE768";
constexpr wchar_t kGlyphPause[] = L"\uE769";
constexpr wchar_t kGlyphCopy[] = L"\uE8C8";

GridLength Px(double v) { return GridLength(v, GridUnitType::Pixel); }
GridLength Star() { return GridLength(1.0, GridUnitType::Star); }
void AddRow(Grid const& g, GridLength h) { RowDefinition r; r.Height(h); g.RowDefinitions().Append(r); }
void AddCol(Grid const& g, GridLength w) { ColumnDefinition c; c.Width(w); g.ColumnDefinitions().Append(c); }

StackPanel MakeStack(bool horizontal, double spacing) {
    StackPanel sp;
    sp.Orientation(horizontal ? Orientation::Horizontal : Orientation::Vertical);
    sp.Spacing(spacing);
    return sp;
}

Border MakeGlassBorder(const Palette& p, int tier, double radius) {
    Border b;
    b.CornerRadius(CornerRadius{ radius, radius, radius, radius });
    b.BorderThickness(Thickness{ 1, 1, 1, 1 });
    b.BorderBrush(makeBrush(p.glassStroke));
    b.Background(tier >= 2 ? static_cast<Brush>(makeBrush(p.card)) : makeGlassBrush(p, tier));
    return b;
}

Button MakeToolbarGlyph(const wchar_t* glyph, const std::wstring& name, const std::wstring& tip, double size = 34.0, double glyphSize = 17.0) {
    Button b = makeIconButton(glyph, name.c_str(), tip.c_str(), size, glyphSize);
    b.CornerRadius(CornerRadius{ size * 0.5, size * 0.5, size * 0.5, size * 0.5 });
    setRole(b, L"bg:transparent|fg:primary");
    b.UseSystemFocusVisuals(true);
    return b;
}

void StyleGlyphButton(Button& b, const wchar_t* glyph, double glyphSize) {
    if (!b) return;
    auto ic = makeIcon(glyph, glyphSize);
    ic.Foreground(makeBrush(argb(0xFFFFFFFF)));
    setRole(ic, L"fg:primary");
    b.Content(ic);
}

void ApplyTextBlockFont(const TextBlock& tb) {
    if (!tb) return;
    try {
        const std::wstring s = tb.Text().c_str();
        bool cjk = false;
        for (wchar_t ch : s) { if (ch >= 0x2E80 && ch != 0x2026 && ch != 0x2014 && ch != 0x00B7) { cjk = true; break; } }
        tb.FontFamily(FontFamily(cjk ? kFontUi : kFontLatin));
    } catch (...) {}
}

LinearGradientBrush MakePhotoCardBrush(const Palette& p, int index) {
    using namespace winrt::Windows::UI;
    struct Stop { Color a; Color b; };
    Color c1 = p.accent, c2 = p.secondary;
    if (index == 0) { c1 = argb(0xFF7DB7D9); c2 = argb(0xFF3A6C8E); }
    else if (index == 1) { c1 = argb(0xFFF1B58A); c2 = argb(0xFFB4685A); }
    else { c1 = argb(0xFF9C8FD8); c2 = argb(0xFF4F4A8A); }
    if (p.page == argb(0xFF161618)) {
        if (index == 0) { c1 = argb(0xFF4E7F9E); c2 = argb(0xFF253F55); }
        else if (index == 1) { c1 = argb(0xFFB0785D); c2 = argb(0xFF6A3E39); }
        else { c1 = argb(0xFF746AA8); c2 = argb(0xFF38345E); }
    }
    LinearGradientBrush br;
    br.StartPoint(Point{ 0.1f, 0.0f });
    br.EndPoint(Point{ 0.9f, 1.0f });
    GradientStop s1; s1.Color(c1); s1.Offset(0.0);
    GradientStop s2; s2.Color(c2); s2.Offset(1.0);
    br.GradientStops().Append(s1);
    br.GradientStops().Append(s2);
    return br;
}

Border MakePhotoCard(const Palette& p, int index) {
    Border card;
    card.Width(112);
    card.Height(84);
    card.CornerRadius(CornerRadius{ 12, 12, 12, 12 });
    card.BorderThickness(Thickness{ 1, 1, 1, 1 });
    card.BorderBrush(makeBrush(p.glassStroke));
    card.Background(MakePhotoCardBrush(p, index));
    card.RenderTransformOrigin(Point{ 0.5, 0.5 });
    // 抽象的山峦/光斑，形成拾景自己的「叠层照片」视觉，不使用外部图片资产。
    Grid art;
    winrt::Microsoft::UI::Xaml::Shapes::Ellipse sun;
    sun.Width(26); sun.Height(26); sun.HorizontalAlignment(HorizontalAlignment::Right); sun.VerticalAlignment(VerticalAlignment::Top);
    sun.Margin(Thickness{ 0, 14, 16, 0 });
    sun.Fill(makeBrush(argb(0x66FFFFFF)));
    art.Children().Append(sun);
    Border ridgeBack;
    ridgeBack.HorizontalAlignment(HorizontalAlignment::Stretch); ridgeBack.VerticalAlignment(VerticalAlignment::Bottom);
    ridgeBack.Height(42); ridgeBack.CornerRadius(CornerRadius{ 40, 40, 0, 0 });
    ridgeBack.Margin(Thickness{ -18, 0, 36, -8 });
    ridgeBack.Background(makeBrush(argb(0x33000000)));
    art.Children().Append(ridgeBack);
    Border ridgeFront;
    ridgeFront.HorizontalAlignment(HorizontalAlignment::Stretch); ridgeFront.VerticalAlignment(VerticalAlignment::Bottom);
    ridgeFront.Height(32); ridgeFront.CornerRadius(CornerRadius{ 32, 32, 0, 0 });
    ridgeFront.Margin(Thickness{ 36, 0, -24, -10 });
    ridgeFront.Background(makeBrush(argb(0x55000000)));
    art.Children().Append(ridgeFront);
    card.Child(art);
    return card;
}

} // namespace

// ============================================================ 主界面组装

void MainWindow::BuildUi() {
    root_ = Grid{};
    root_.Tag(box_value(hstring(L"bg:page")));
    root_.Background(makeBrush(palette_.page));
    root_.AllowDrop(true);
    root_.DragOver([this](auto&& s, auto&& e) { OnDragOver(s, e); });
    root_.Drop([this](auto&& s, auto&& e) { OnDrop(s, e); });
    root_.DragLeave([this](auto&&, auto&&) { ShowDropOverlay(false, L"", L""); });
    root_.PreviewKeyDown([this](auto&& s, auto&& e) { OnPreviewKeyDown(s, e); });
    root_.SizeChanged([this](auto&& s, auto&& e) { OnRootSizeChanged(s, e); });
    root_.ActualThemeChanged([this](auto&&, auto&&) { debugLog(L"root ActualThemeChanged"); ApplyThemeToUi(); });
    root_.GotFocus([this](auto&&, auto&&) { NoteChromeFocus(); });
    root_.LostFocus([this](auto&&, auto&&) { NoteChromeFocus(); });

    debugLog(L"BuildUi: canvas host start");
    BuildCanvasHost();
    debugLog(L"BuildUi: canvas host done; top bar start");
    BuildTopBar();
    debugLog(L"BuildUi: top bar done; chrome start");
    if (dragRegion_) {
        dragRegion_.PointerMoved([this](auto&&, auto&&) {
            lastInputWasKeyboard_ = false;
            if (QuickLook()) ShowQuickBar(false);
            else if (!gridMode_) WakeChrome(false);
        });
    }
    debugLog(L"BuildUi: chrome start");
    BuildFluidChrome();
    debugLog(L"BuildUi: chrome done; overlays start");
    BuildOverlays();
    debugLog(L"BuildUi: overlays done");

    sidebarScrim_ = Grid{};
    sidebarScrim_.Visibility(Visibility::Collapsed);
    sidebarScrim_.Background(makeBrush(palette_.scrim));
    sidebarScrim_.Tag(box_value(hstring(L"bg:scrim")));
    Canvas::SetZIndex(sidebarScrim_, 20);
    sidebarScrim_.PointerPressed([this](auto&&, auto&&) { sidebarOpen_ = false; UpdateSidebarLayout(); UpdateModeChrome(); });
    debugLog(L"BuildUi: sidebar start");
    BuildSidebar();
    debugLog(L"BuildUi: sidebar done; info start");
    BuildInfoPanel();
    debugLog(L"BuildUi: info done");
    Canvas::SetZIndex(sidebarHost_, 21);

    // z 顺序：画布/照片墙 → 标题与顶部胶囊 → 悬浮侧栏 → 看图控制层 → 检查器 → 提示/拖放/模态。
    root_.Children().Append(canvasHost_);
    root_.Children().Append(titleBar_);
    root_.Children().Append(sidebarScrim_);
    root_.Children().Append(sidebarHost_);
    root_.Children().Append(chromeLayer_);
    root_.Children().Append(infoPanel_);
    root_.Children().Append(toast_);
    root_.Children().Append(dropOverlay_);
    root_.Children().Append(dialogLayer_);

    Content(root_);
}

void MainWindow::BuildCanvasHost() {
    canvasHost_ = Grid{};
    canvasHost_.Tag(box_value(hstring(L"bg:page")));
    canvasHost_.Background(makeBrush(palette_.page));
    canvasHost_.HorizontalAlignment(HorizontalAlignment::Stretch);
    canvasHost_.VerticalAlignment(VerticalAlignment::Stretch);

    swapPanel_ = SwapChainPanel{};
    swapPanel_.HorizontalAlignment(HorizontalAlignment::Stretch);
    swapPanel_.VerticalAlignment(VerticalAlignment::Stretch);
    swapPanel_.SizeChanged([this](auto&&, auto&&) { OnCanvasMetricsChanged(); });
    swapPanel_.CompositionScaleChanged([this](auto&&, auto&&) { OnCanvasMetricsChanged(); });
    swapPanel_.Loaded([this](auto&&, auto&&) { debugLog(L"swapPanel Loaded"); EnsureRenderer(); OnCanvasMetricsChanged(); });
    swapTransform_ = CompositeTransform{};
    swapPanel_.RenderTransform(swapTransform_);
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
    canvasInput_.RightTapped([this](auto&&, RightTappedRoutedEventArgs const& e) {
        NoteUserActivity();
        ShowMoreMenu(canvasInput_, e.GetPosition(canvasInput_));
        e.Handled(true);
    });
    canvasHost_.Children().Append(canvasInput_);

    gridHost_ = Grid{};
    gridHost_.Visibility(Visibility::Collapsed);
    gridHost_.Tag(box_value(hstring(L"bg:page")));
    gridHost_.Background(makeBrush(palette_.page));
    gridHost_.HorizontalAlignment(HorizontalAlignment::Stretch);
    gridHost_.VerticalAlignment(VerticalAlignment::Stretch);
    grid_.setRequester([this](const shijing::FileEntry& entry, std::uint32_t tw, std::uint32_t th, ThumbnailCallback cb) {
        RequestThumbnail(entry, tw, th, std::move(cb));
    });
    grid_.setOnOpen([this](int index) { OnGridOpen(index); });
    grid_.setOnSelectionChanged([this](int index) {
        if (index < 0 || index >= static_cast<int>(entries_.size())) return;
        gridFocus_ = index;
        selectedIndex_ = index;
        UpdateInfoPanel();
        if (infoVisible_) SchedulePhotoMetadata();
        NextOperationMs();
        OnProgressDebounce();
    });
    gridHost_.Children().Append(grid_.root());
    grid_.root().RightTapped([this](auto&&, RightTappedRoutedEventArgs const& e) {
        NoteUserActivity();
        ShowMoreMenu(grid_.root(), e.GetPosition(grid_.root()));
        e.Handled(true);
    });
    canvasHost_.Children().Append(gridHost_);

    BuildTransitionLayer();
    BuildEmptyState();
    canvasHost_.Children().Append(emptyState_);
    BuildErrorOverlay();
    canvasHost_.Children().Append(errorOverlay_);
    BuildLoadingChip();
    canvasHost_.Children().Append(loadingChip_);
}

void MainWindow::BuildTransitionLayer() {
    transitionCanvas_ = Canvas{};
    transitionCanvas_.HorizontalAlignment(HorizontalAlignment::Stretch);
    transitionCanvas_.VerticalAlignment(VerticalAlignment::Stretch);
    transitionCanvas_.IsHitTestVisible(false);
    transitionCanvas_.Visibility(Visibility::Collapsed);
    transitionTransform_ = CompositeTransform{};
    transitionPhoto_ = Border{};
    transitionPhoto_.Width(10);
    transitionPhoto_.Height(10);
    transitionPhoto_.CornerRadius(CornerRadius{ 7, 7, 7, 7 });
    transitionPhoto_.Background(makeBrush(argb(0xFF000000)));
    transitionPhoto_.RenderTransform(transitionTransform_);
    transitionPhoto_.IsHitTestVisible(false);
    transitionPhoto_.Opacity(0);
    transitionImage_ = Image{};
    transitionImage_.Stretch(Stretch::UniformToFill);
    transitionImage_.IsHitTestVisible(false);
    transitionPhoto_.Child(transitionImage_);
    transitionCanvas_.Children().Append(transitionPhoto_);
    canvasHost_.Children().Append(transitionCanvas_);
}

void MainWindow::BuildTopBar() {
    titleBar_ = Grid{};
    titleBar_.Height(kTopBarHeight);
    titleBar_.VerticalAlignment(VerticalAlignment::Top);
    titleBar_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    titleBar_.HorizontalAlignment(HorizontalAlignment::Stretch);

    dragRegion_ = Border{};
    dragRegion_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    dragRegion_.HorizontalAlignment(HorizontalAlignment::Stretch);
    dragRegion_.VerticalAlignment(VerticalAlignment::Stretch);
    titleBar_.Children().Append(dragRegion_);

    // 左侧悬浮胶囊：同时承担图库侧栏开关与单图「返回照片墙」入口，保持键盘焦点名称兼容。
    topLeftPill_ = MakeGlassBorder(palette_, 0, 22);
    topLeftPill_.Height(42);
    topLeftPill_.HorizontalAlignment(HorizontalAlignment::Left);
    topLeftPill_.VerticalAlignment(VerticalAlignment::Top);
    topLeftPill_.Margin(Thickness{ kEdgeMargin, 6, 0, 0 });
    topLeftPill_.Padding(Thickness{ 4, 4, 14, 4 });
    setRole(topLeftPill_, L"bg:glass|bd:glassstroke");
    StackPanel leftRow = MakeStack(true, 5);
    leftRow.VerticalAlignment(VerticalAlignment::Center);
    sidebarToggleBtn_ = MakeToolbarGlyph(kGlyphHamburger, L"切换侧栏", L"显示或隐藏侧栏", 34, 18);
    sidebarToggleBtn_.Click([this](auto&&, auto&&) { OnSidebarToggleClicked(); });
    leftRow.Children().Append(sidebarToggleBtn_);
    brandMark_ = Border{};
    brandMark_.Width(22); brandMark_.Height(22);
    brandMark_.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
    brandMark_.Background(makeBrush(palette_.accent));
    setRole(brandMark_, L"bg:accent");
    auto markIcon = makeGlyphIcon(kGlyphPhoto, 12, L"fg:onaccent");
    markIcon.HorizontalAlignment(HorizontalAlignment::Center);
    markIcon.VerticalAlignment(VerticalAlignment::Center);
    brandMark_.Child(markIcon);
    leftRow.Children().Append(brandMark_);
    brandText_ = makeText(L"拾景", 14, L"fg:primary", true);
    brandText_.Margin(Thickness{ 0, 0, 2, 0 });
    leftRow.Children().Append(brandText_);
    titleDivider_ = makeDivider(false);
    titleDivider_.Width(1); titleDivider_.Height(16); titleDivider_.Margin(Thickness{ 2, 0, 4, 0 });
    titleDivider_.VerticalAlignment(VerticalAlignment::Center);
    titleDivider_.Opacity(0.6);
    leftRow.Children().Append(titleDivider_);
    folderLabel_ = makeText(L"", 14, L"fg:primary", true);
    folderLabel_.TextTrimming(TextTrimming::CharacterEllipsis);
    folderLabel_.MaxWidth(210);
    folderLabel_.Margin(Thickness{ 2, 0, 0, 0 });
    leftRow.Children().Append(folderLabel_);
    gridCountLabel_ = makeText(L"", 12, L"fg:secondary");
    gridCountLabel_.Margin(Thickness{ 4, 1, 2, 0 });
    leftRow.Children().Append(gridCountLabel_);
    topLeftPill_.Child(leftRow);
    titleBar_.Children().Append(topLeftPill_);

    // 图库右上操作组（单图/网格切换、排序、网格样式、收藏、更多）。
    galleryActions_ = MakeStack(true, 4);
    galleryActions_.HorizontalAlignment(HorizontalAlignment::Right);
    galleryActions_.VerticalAlignment(VerticalAlignment::Top);
    galleryActions_.Margin(Thickness{ 0, 7, 144, 0 });

    modeToggle_ = MakeGlassBorder(palette_, 0, 21);
    modeToggle_.Height(40);
    modeToggle_.Padding(Thickness{ 3, 3, 3, 3 });
    setRole(modeToggle_, L"bg:glass|bd:glassstroke");
    StackPanel modeStack = MakeStack(true, 1);
    auto makeMode = [&](const wchar_t* glyph, const wchar_t* text, const wchar_t* name, TextBlock& textOut) {
        Button b;
        b.Height(34);
        b.MinHeight(34);
        b.Padding(Thickness{ 10, 4, 12, 4 });
        b.CornerRadius(CornerRadius{ 17, 17, 17, 17 });
        b.BorderThickness(Thickness{ 0, 0, 0, 0 });
        b.Background(makeBrush(withAlpha(palette_.primary, 0)));
        StackPanel sp = MakeStack(true, 5);
        sp.VerticalAlignment(VerticalAlignment::Center);
        auto ic = makeGlyphIcon(glyph, 15, L"fg:primary");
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
    galleryActions_.Children().Append(modeToggle_);

    sortBtn_ = makeTextButton(kGlyphSort, L"名称 ↑", L"排序方式", L"更改排序方式");
    sortBtn_.Height(38); sortBtn_.MinHeight(38);
    sortBtn_.Padding(Thickness{ 10, 5, 12, 5 });
    sortBtn_.CornerRadius(CornerRadius{ 19, 19, 19, 19 });
    setRole(sortBtn_, L"bg:transparent|fg:primary");
    sortBtn_.Click([this](auto&&, auto&&) { ApplySortMenu(); });
    galleryActions_.Children().Append(sortBtn_);

    galleryStyleBtn_ = makeTextButton(kGlyphStyle, L"沉浸", L"网格样式", L"切换网格样式：沉浸 / 原始比例 / 文件");
    galleryStyleBtn_.Height(38); galleryStyleBtn_.MinHeight(38);
    galleryStyleBtn_.Padding(Thickness{ 10, 5, 12, 5 });
    galleryStyleBtn_.CornerRadius(CornerRadius{ 19, 19, 19, 19 });
    setRole(galleryStyleBtn_, L"bg:transparent|fg:primary");
    galleryStyleBtn_.Click([this](auto&&, auto&&) { ShowGridStyleMenu(); });
    galleryActions_.Children().Append(galleryStyleBtn_);

    favoriteBtn_ = MakeToolbarGlyph(kGlyphStar, L"收藏当前文件夹", L"收藏当前文件夹 (Ctrl+D)", 36, 17);
    favoriteBtn_.Margin(Thickness{ 2, 0, 0, 0 });
    favoriteBtn_.Click([this](auto&&, auto&&) { ToggleFavoriteCurrent(); });
    galleryActions_.Children().Append(favoriteBtn_);

    moreBtn_ = MakeToolbarGlyph(kGlyphMore, L"更多操作", L"更多", 36, 18);
    moreBtn_.Click([this](auto&&, auto&&) { ShowMoreMenu(moreBtn_); });
    galleryActions_.Children().Append(moreBtn_);
    titleBar_.Children().Append(galleryActions_);

    // 单图顶部中央：拍摄时间/文件名 + 尺寸（真正的居中胶囊，不占布局空间）。
    viewerCenterPill_ = MakeGlassBorder(palette_, 0, 22);
    viewerCenterPill_.Height(42);
    viewerCenterPill_.HorizontalAlignment(HorizontalAlignment::Center);
    viewerCenterPill_.VerticalAlignment(VerticalAlignment::Top);
    viewerCenterPill_.Margin(Thickness{ 0, 6, 0, 0 });
    viewerCenterPill_.Padding(Thickness{ 18, 4, 18, 4 });
    viewerCenterPill_.Visibility(Visibility::Collapsed);
    setRole(viewerCenterPill_, L"bg:glass|bd:glassstroke");
    StackPanel centerStack = MakeStack(false, 0);
    viewerCenterTitle_ = makeText(L"", 13, L"fg:primary", true);
    viewerCenterTitle_.HorizontalAlignment(HorizontalAlignment::Center);
    viewerCenterTitle_.TextAlignment(TextAlignment::Center);
    viewerCenterTitle_.MaxWidth(360);
    viewerCenterTitle_.TextTrimming(TextTrimming::CharacterEllipsis);
    viewerCenterTitle_.FontSize(13);
    viewerCenterSub_ = makeText(L"", 11, L"fg:secondary");
    viewerCenterSub_.HorizontalAlignment(HorizontalAlignment::Center);
    viewerCenterSub_.TextAlignment(TextAlignment::Center);
    viewerCenterSub_.MaxWidth(360);
    viewerCenterSub_.TextTrimming(TextTrimming::CharacterEllipsis);
    centerStack.Children().Append(viewerCenterTitle_);
    centerStack.Children().Append(viewerCenterSub_);
    viewerCenterPill_.Child(centerStack);

    // 单图右上操作组：信息 / 全屏 / 更多。
    viewerRightPill_ = MakeGlassBorder(palette_, 0, 22);
    viewerRightPill_.Height(42);
    viewerRightPill_.HorizontalAlignment(HorizontalAlignment::Right);
    viewerRightPill_.VerticalAlignment(VerticalAlignment::Top);
    viewerRightPill_.Margin(Thickness{ 0, 6, 144, 0 });
    viewerRightPill_.Padding(Thickness{ 4, 4, 4, 4 });
    viewerRightPill_.Visibility(Visibility::Collapsed);
    setRole(viewerRightPill_, L"bg:glass|bd:glassstroke");
    StackPanel rightRow = MakeStack(true, 2);
    infoBtn_ = MakeToolbarGlyph(kGlyphInfo, L"图片信息", L"图片信息 (I)", 34, 18);
    infoBtn_.Click([this](auto&&, auto&&) { ToggleInfo(); });
    fullscreenBtn_ = MakeToolbarGlyph(kGlyphFullscreen, L"全屏", L"全屏 (F11)", 34, 18);
    fullscreenBtn_.Click([this](auto&&, auto&&) { ToggleFullscreen(); });
    viewerMoreBtn_ = MakeToolbarGlyph(kGlyphMore, L"更多操作", L"更多", 34, 18);
    viewerMoreBtn_.Click([this](auto&&, auto&&) { ShowMoreMenu(viewerMoreBtn_); });
    rightRow.Children().Append(infoBtn_);
    rightRow.Children().Append(fullscreenBtn_);
    rightRow.Children().Append(viewerMoreBtn_);
    viewerRightPill_.Child(rightRow);
}

void MainWindow::BuildFluidChrome() {
    chromeLayer_ = Grid{};
    chromeLayer_.HorizontalAlignment(HorizontalAlignment::Stretch);
    chromeLayer_.VerticalAlignment(VerticalAlignment::Stretch);
    // 不设背景：整层透明网格不参与命中，只有实际胶囊/按钮/胶片带接收指针，画布其余区域始终可操作。
    chromeLayer_.Background(nullptr);
    chromeLayer_.IsHitTestVisible(true);
    chromeLayer_.PointerEntered([this](auto&&, auto&&) { chromeHover_ = true; UpdateChromeHoverState(); });
    chromeLayer_.PointerExited([this](auto&&, auto&&) { chromeHover_ = false; UpdateChromeHoverState(); });

    chromeLayer_.Children().Append(viewerCenterPill_);
    chromeLayer_.Children().Append(viewerRightPill_);

    prevBtn_ = MakeToolbarGlyph(kGlyphLeft, L"上一张", L"上一张 (←)", 44, 20);
    prevBtn_.CornerRadius(CornerRadius{ 22, 22, 22, 22 });
    prevBtn_.HorizontalAlignment(HorizontalAlignment::Left);
    prevBtn_.VerticalAlignment(VerticalAlignment::Center);
    prevBtn_.Margin(Thickness{ 18, 0, 0, 0 });
    setRole(prevBtn_, L"bg:glass|bd:glassstroke|fg:primary");
    prevBtn_.Opacity(0);
    prevBtn_.IsHitTestVisible(false);
    prevBtn_.GotFocus([this](auto&&, auto&&) { UpdateSideNav(true, true); });
    prevBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Previous, false); });
    chromeLayer_.Children().Append(prevBtn_);

    nextBtn_ = MakeToolbarGlyph(kGlyphRight, L"下一张", L"下一张 (→)", 44, 20);
    nextBtn_.CornerRadius(CornerRadius{ 22, 22, 22, 22 });
    nextBtn_.HorizontalAlignment(HorizontalAlignment::Right);
    nextBtn_.VerticalAlignment(VerticalAlignment::Center);
    nextBtn_.Margin(Thickness{ 0, 0, 18, 0 });
    setRole(nextBtn_, L"bg:glass|bd:glassstroke|fg:primary");
    nextBtn_.Opacity(0);
    nextBtn_.IsHitTestVisible(false);
    nextBtn_.GotFocus([this](auto&&, auto&&) { UpdateSideNav(true, true); });
    nextBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Next, false); });
    chromeLayer_.Children().Append(nextBtn_);

    bottomBar_ = Grid{};
    bottomBar_.HorizontalAlignment(HorizontalAlignment::Stretch);
    bottomBar_.VerticalAlignment(VerticalAlignment::Bottom);
    bottomBar_.Height(214);
    bottomBar_.Background(nullptr);
    chromeBottomShift_ = CompositeTransform{};
    bottomBar_.RenderTransform(chromeBottomShift_);

    strip_.setRequester([this](const shijing::FileEntry& entry, std::uint32_t tw, std::uint32_t th, ThumbnailCallback cb) {
        RequestThumbnail(entry, tw, th, std::move(cb));
    });
    strip_.setOnSelect([this](int index) { SelectIndex(index, true); });
    strip_.setOnScrub([this](int index) {
        if (index < 0 || index >= static_cast<int>(entries_.size())) return;
        const double now = steadyMs();
        if (now - lastFilmstripScrubMs_ < 34.0 && index != selectedIndex_) {
            // 拖动中高频目标：仅在稳定步进时刷新主画布，胶片带自身保持实时反馈。
            previewedIndex_ = index;
            return;
        }
        lastFilmstripScrubMs_ = now;
        previewedIndex_ = index;
        if (index != selectedIndex_) {
            pendingFlipDirection_ = 0;
            SelectIndex(index, true);
        }
    });
    strip_.setOnScrubEnd([this](int index) {
        previewedIndex_ = -1;
        if (index >= 0 && index < static_cast<int>(entries_.size()) && index != selectedIndex_) {
            pendingFlipDirection_ = 0;
            SelectIndex(index, true);
        }
        WakeChrome(true);
    });
    stripHost_ = Border{};
    stripHost_.HorizontalAlignment(HorizontalAlignment::Center);
    stripHost_.VerticalAlignment(VerticalAlignment::Bottom);
    stripHost_.Margin(Thickness{ 0, 0, 0, 106 });
    stripHost_.Padding(Thickness{ 0, 0, 0, 0 });
    stripHost_.BorderThickness(Thickness{ 0, 0, 0, 0 });
    stripHost_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    stripHost_.Width(620);
    stripHost_.Height(std::max(92.0, strip_.verticalExtent()));
    stripScale_ = ScaleTransform{};
    stripHost_.RenderTransform(stripScale_);
    stripHost_.RenderTransformOrigin(Point{ 0.5, 1.0 });
    stripHost_.Child(strip_.root());
    bottomBar_.Children().Append(stripHost_);

    indexPill_ = MakeGlassBorder(palette_, 0, 14);
    indexPill_.HorizontalAlignment(HorizontalAlignment::Center);
    indexPill_.VerticalAlignment(VerticalAlignment::Bottom);
    indexPill_.Margin(Thickness{ 0, 0, 0, 66 });
    indexPill_.Padding(Thickness{ 12, 3, 12, 3 });
    indexPill_.IsHitTestVisible(false);
    setRole(indexPill_, L"bg:glass|bd:glassstroke");
    indexLabel_ = makeText(L"0 / 0", 12.5, L"fg:secondary");
    indexLabel_.MinWidth(54);
    indexLabel_.TextAlignment(TextAlignment::Center);
    configureTabular(indexLabel_);
    indexPill_.Child(indexLabel_);
    bottomBar_.Children().Append(indexPill_);

    BuildZoomIsland();
    bottomBar_.Children().Append(controlIsland_);
    BuildZoomMenu();
    BuildQuickBarFluid();
    bottomBar_.Children().Append(quickBar_);
    chromeLayer_.Children().Append(bottomBar_);
    // 倍率菜单直接挂在整窗控制层，按窗口高度测量，避免被底部 214 DIP 容器压缩裁切。
    chromeLayer_.Children().Append(zoomMenu_);

    zoomHudPill_ = MakeGlassBorder(palette_, 0, 16);
    zoomHudPill_.HorizontalAlignment(HorizontalAlignment::Center);
    zoomHudPill_.VerticalAlignment(VerticalAlignment::Top);
    zoomHudPill_.Margin(Thickness{ 0, 66, 0, 0 });
    zoomHudPill_.Padding(Thickness{ 14, 5, 14, 5 });
    zoomHudPill_.Visibility(Visibility::Collapsed);
    zoomHudPill_.Opacity(0);
    zoomHudPill_.IsHitTestVisible(false);
    setRole(zoomHudPill_, L"bg:glass|bd:glassstroke");
    zoomHudText_ = makeText(L"100%", 13, L"fg:primary", true);
    configureTabular(zoomHudText_);
    zoomHudPill_.Child(zoomHudText_);
    chromeLayer_.Children().Append(zoomHudPill_);

    zoomMenuTransform_ = CompositeTransform{};
    zoomMenu_.RenderTransform(zoomMenuTransform_);
}

void MainWindow::BuildZoomIsland() {
    controlIsland_ = MakeGlassBorder(palette_, 0, 24);
    controlIsland_.HorizontalAlignment(HorizontalAlignment::Center);
    controlIsland_.VerticalAlignment(VerticalAlignment::Bottom);
    controlIsland_.Height(46);
    controlIsland_.MinHeight(46);
    controlIsland_.Margin(Thickness{ 0, 0, 0, 12 });
    controlIsland_.Padding(Thickness{ 5, 4, 5, 4 });
    setRole(controlIsland_, L"bg:glass|bd:glassstroke");

    StackPanel row = MakeStack(true, 1);
    row.VerticalAlignment(VerticalAlignment::Center);
    zoomOutBtn_ = MakeToolbarGlyph(kGlyphZoomOut, L"缩小", L"缩小 (-)", 36, 17);
    zoomOutBtn_.Click([this](auto&&, auto&&) { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.0 / 1.3, px, py); ShowZoomHud(); });
    row.Children().Append(zoomOutBtn_);

    zoomSliderHost_ = Border{};
    zoomSliderHost_.VerticalAlignment(VerticalAlignment::Center);
    zoomSliderHost_.Height(32);
    zoomSliderHost_.Padding(Thickness{ 0, 0, 0, 0 });
    zoomSliderHost_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    zoomSlider_ = Slider{};
    zoomSlider_.Minimum(10);
    zoomSlider_.Maximum(800);
    zoomSlider_.Value(100);
    zoomSlider_.StepFrequency(1);
    zoomSlider_.Width(0);
    zoomSlider_.Opacity(0);
    zoomSlider_.Visibility(Visibility::Collapsed);
    zoomSlider_.VerticalAlignment(VerticalAlignment::Center);
    AutomationProperties::SetName(zoomSlider_, hstring(L"缩放滑杆"));
    zoomSlider_.ValueChanged([this](auto&&, auto&& e) {
        if (zoomSlider_.Opacity() <= 0.01) return;
        if (std::abs(e.NewValue() - zoomHudBaseScale_ * 100.0) < 0.5) return;
        OnZoomSliderChanged(e.NewValue() / 100.0);
    });
    zoomSliderHost_.Child(zoomSlider_);
    row.Children().Append(zoomSliderHost_);

    zoomLabelBtn_ = makeTextButton(nullptr, L"适应", L"切换适应与 100%", L"选择缩放倍率");
    zoomLabelBtn_.MinWidth(66);
    zoomLabelBtn_.MinHeight(36);
    zoomLabelBtn_.Height(36);
    zoomLabelBtn_.Padding(Thickness{ 8, 4, 8, 4 });
    zoomLabelBtn_.CornerRadius(CornerRadius{ 18, 18, 18, 18 });
    setRole(zoomLabelBtn_, L"bg:transparent|fg:primary");
    if (auto tb = zoomLabelBtn_.Content().try_as<TextBlock>()) { configureTabular(tb); }
    zoomLabelBtn_.Click([this](auto&&, auto&&) { if (zoomMenuOpen_) CloseZoomMenu(); else OpenZoomMenu(); });
    row.Children().Append(zoomLabelBtn_);

    zoomInBtn_ = MakeToolbarGlyph(kGlyphZoomIn, L"放大", L"放大 (+)", 36, 17);
    zoomInBtn_.Click([this](auto&&, auto&&) { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.3, px, py); ShowZoomHud(); });
    row.Children().Append(zoomInBtn_);

    fitBtn_ = makeTextButton(nullptr, L"适应", L"适应窗口", L"适应窗口并居中 (0)");
    fitBtn_.MinHeight(36);
    fitBtn_.Height(36);
    fitBtn_.Padding(Thickness{ 10, 5, 12, 5 });
    fitBtn_.CornerRadius(CornerRadius{ 18, 18, 18, 18 });
    setRole(fitBtn_, L"bg:transparent|fg:primary");
    fitBtn_.Click([this](auto&&, auto&&) { CloseZoomMenu(); ResetFit(); });
    row.Children().Append(fitBtn_);
    playPauseBtn_ = MakeToolbarGlyph(kGlyphPlay, L"播放动画", L"播放动画 (Space)", 36, 17);
    playPauseBtn_.Visibility(Visibility::Collapsed);
    playPauseBtn_.Click([this](auto&&, auto&&) { ToggleAnimationPlayback(); });
    row.Children().Append(playPauseBtn_);
    controlIsland_.Child(row);

    controlIsland_.PointerEntered([this](auto&&, auto&&) {
        chromeHover_ = true;
        AnimateZoomSlider(true);
        UpdateChromeHoverState();
    });
    controlIsland_.PointerExited([this](auto&&, auto&&) {
        chromeHover_ = false;
        if (!zoomMenuOpen_) AnimateZoomSlider(false);
        UpdateChromeHoverState();
    });
}

void MainWindow::BuildZoomMenu() {
    zoomMenu_ = MakeGlassBorder(palette_, 1, 18);
    zoomMenu_.Width(236);
    zoomMenu_.HorizontalAlignment(HorizontalAlignment::Center);
    zoomMenu_.VerticalAlignment(VerticalAlignment::Bottom);
    zoomMenu_.Margin(Thickness{ 0, 0, 0, 58 });
    zoomMenu_.Padding(Thickness{ 8, 8, 8, 8 });
    zoomMenu_.Visibility(Visibility::Collapsed);
    zoomMenu_.Opacity(0);
    setRole(zoomMenu_, L"bg:glasssoft|bd:glassstroke");

    StackPanel stack = MakeStack(false, 2);
    auto head = makeText(L"缩放", 11.5, L"fg:secondary", true);
    head.Margin(Thickness{ 10, 4, 8, 4 });
    stack.Children().Append(head);

    auto addPreset = [&](const wchar_t* label, const wchar_t* hint, std::function<void()> action, const wchar_t* automation) {
        Button b;
        b.HorizontalAlignment(HorizontalAlignment::Stretch);
        b.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        b.Padding(Thickness{ 10, 5, 10, 5 });
        b.MinHeight(34);
        b.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
        b.BorderThickness(Thickness{ 0, 0, 0, 0 });
        b.Background(makeBrush(withAlpha(palette_.primary, 0)));
        b.Tag(box_value(hstring(L"bg:transparent|fg:primary")));
        Grid g;
        AddCol(g, Star());
        AddCol(g, GridLength(0.0, GridUnitType::Auto));
        auto t = makeText(label, 13, L"fg:primary");
        g.Children().Append(t);
        if (hint && hint[0]) {
            auto h = makeText(hint, 11.5, L"fg:muted");
            Grid::SetColumn(h, 1);
            g.Children().Append(h);
        }
        b.Content(g);
        setAutomationName(b, automation);
        b.Click([this, action = std::move(action)](auto&&, auto&&) { action(); });
        stack.Children().Append(b);
    };
    addPreset(L"适应窗口", L"0", [this]() { ApplyZoomPreset(0.0, true); }, L"缩放 适应窗口");
    addPreset(L"实际大小", L"1", [this]() { ApplyZoomPreset(1.0, false); }, L"缩放 实际大小");
    addPreset(L"25%", L"", [this]() { ApplyZoomPreset(0.25, false); }, L"缩放 25%");
    addPreset(L"50%", L"", [this]() { ApplyZoomPreset(0.50, false); }, L"缩放 50%");
    addPreset(L"100%", L"", [this]() { ApplyZoomPreset(1.0, false); }, L"缩放 100%");
    addPreset(L"200%", L"", [this]() { ApplyZoomPreset(2.0, false); }, L"缩放 200%");
    addPreset(L"400%", L"", [this]() { ApplyZoomPreset(4.0, false); }, L"缩放 400%");

    Border sep = makeDivider(true);
    sep.Margin(Thickness{ 8, 4, 8, 4 });
    sep.Opacity(0.6);
    stack.Children().Append(sep);

    Button customToggle;
    customToggle.HorizontalAlignment(HorizontalAlignment::Stretch);
    customToggle.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    customToggle.Padding(Thickness{ 10, 5, 10, 5 });
    customToggle.MinHeight(34);
    customToggle.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    customToggle.BorderThickness(Thickness{ 0, 0, 0, 0 });
    customToggle.Background(makeBrush(withAlpha(palette_.primary, 0)));
    setRole(customToggle, L"bg:transparent|fg:primary");
    auto customText = makeText(L"自定义倍率…", 13, L"fg:primary");
    customToggle.Content(customText);
    setAutomationName(customToggle, L"自定义倍率");
    customToggle.Click([this](auto&&, auto&&) {
        if (!zoomMenuCustomRow_) return;
        const bool show = zoomMenuCustomRow_.Visibility() != Visibility::Visible;
        zoomMenuCustomRow_.Visibility(show ? Visibility::Visible : Visibility::Collapsed);
        if (show) { try { zoomCustomBox_.Focus(FocusState::Programmatic); } catch (...) {} }
    });
    stack.Children().Append(customToggle);

    zoomMenuCustomRow_ = Border{};
    zoomMenuCustomRow_.Visibility(Visibility::Collapsed);
    zoomMenuCustomRow_.Margin(Thickness{ 4, 4, 4, 2 });
    zoomMenuCustomRow_.Padding(Thickness{ 2, 2, 2, 2 });
    StackPanel customRow = MakeStack(true, 6);
    zoomCustomBox_ = TextBox{};
    zoomCustomBox_.Width(112);
    zoomCustomBox_.Height(34);
    zoomCustomBox_.Padding(Thickness{ 10, 5, 8, 5 });
    zoomCustomBox_.PlaceholderText(hstring(L"例如 156%"));
    zoomCustomBox_.FontSize(13);
    setAutomationName(zoomCustomBox_, L"自定义缩放百分比");
    zoomCustomBox_.KeyDown([this](auto&&, auto&& e) { if (e.Key() == winrt::Windows::System::VirtualKey::Enter) { ApplyCustomZoom(); e.Handled(true); } });
    customRow.Children().Append(zoomCustomBox_);
    Button applyBtn = makeTextButton(nullptr, L"应用", L"应用自定义缩放", L"应用自定义缩放百分比");
    applyBtn.MinHeight(34);
    applyBtn.Padding(Thickness{ 10, 5, 10, 5 });
    applyBtn.CornerRadius(CornerRadius{ 10, 10, 10, 10 });
    applyBtn.Click([this](auto&&, auto&&) { ApplyCustomZoom(); });
    customRow.Children().Append(applyBtn);
    zoomMenuCustomRow_.Child(customRow);
    stack.Children().Append(zoomMenuCustomRow_);
    zoomMenu_.Child(stack);
    zoomMenu_.PointerEntered([this](auto&&, auto&&) { chromeHover_ = true; });
    zoomMenu_.PointerExited([this](auto&&, auto&&) { chromeHover_ = false; UpdateChromeHoverState(); });
}

void MainWindow::BuildQuickBarFluid() {
    quickBar_ = MakeGlassBorder(palette_, 0, 26);
    quickBar_.Visibility(Visibility::Collapsed);
    quickBar_.HorizontalAlignment(HorizontalAlignment::Center);
    quickBar_.VerticalAlignment(VerticalAlignment::Bottom);
    quickBar_.Margin(Thickness{ 0, 0, 0, 12 });
    quickBar_.Padding(Thickness{ 8, 5, 8, 5 });
    quickBar_.Height(50);
    setRole(quickBar_, L"bg:glass|bd:glassstroke");
    quickBar_.PointerEntered([this](auto&&, auto&&) { if (quickBarTimer_) quickBarTimer_.Stop(); chromeHover_ = true; UpdateChromeHoverState(); });
    quickBar_.PointerExited([this](auto&&, auto&&) { chromeHover_ = false; ScheduleQuickBarHide(); UpdateChromeHoverState(); });

    StackPanel bar = MakeStack(true, 2);
    bar.VerticalAlignment(VerticalAlignment::Center);
    quickPrevBtn_ = MakeToolbarGlyph(kGlyphLeft, L"上一张", L"上一张 (←)", 36, 17);
    quickPrevBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Previous, false); });
    quickIndexLabel_ = makeText(L"0 / 0", 12.5, L"fg:secondary");
    quickIndexLabel_.MinWidth(66);
    quickIndexLabel_.TextAlignment(TextAlignment::Center);
    configureTabular(quickIndexLabel_);
    quickNextBtn_ = MakeToolbarGlyph(kGlyphRight, L"下一张", L"下一张 (→)", 36, 17);
    quickNextBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Next, false); });
    quickPlayPauseBtn_ = MakeToolbarGlyph(kGlyphPlay, L"播放动画", L"播放动画 (Space)", 36, 17);
    quickPlayPauseBtn_.Visibility(Visibility::Collapsed);
    quickPlayPauseBtn_.Click([this](auto&&, auto&&) { ToggleAnimationPlayback(); });
    bar.Children().Append(quickPrevBtn_);
    bar.Children().Append(quickIndexLabel_);
    bar.Children().Append(quickNextBtn_);
    bar.Children().Append(quickPlayPauseBtn_);
    Border sep1 = makeDivider(false); sep1.Height(20); sep1.Margin(Thickness{ 6, 0, 6, 0 }); sep1.Opacity(0.7); bar.Children().Append(sep1);
    quickZoomOutBtn_ = MakeToolbarGlyph(kGlyphZoomOut, L"缩小", L"缩小 (-)", 36, 17);
    quickZoomOutBtn_.Click([this](auto&&, auto&&) { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.0 / 1.3, px, py); });
    quickZoomLabelBtn_ = makeTextButton(nullptr, L"适应", L"切换适应与 100%", L"在适应窗口和 100% 之间切换 (1)");
    quickZoomLabelBtn_.MinWidth(58); quickZoomLabelBtn_.MinHeight(36); quickZoomLabelBtn_.Height(36);
    quickZoomLabelBtn_.Padding(Thickness{ 6, 4, 6, 4 });
    quickZoomLabelBtn_.CornerRadius(CornerRadius{ 18, 18, 18, 18 });
    setRole(quickZoomLabelBtn_, L"bg:transparent|fg:primary");
    if (auto tb = quickZoomLabelBtn_.Content().try_as<TextBlock>()) configureTabular(tb);
    quickZoomLabelBtn_.Click([this](auto&&, auto&&) { double px = 0, py = 0; CenterPhysical(px, py); ToggleActualAt(px, py); });
    quickZoomInBtn_ = MakeToolbarGlyph(kGlyphZoomIn, L"放大", L"放大 (+)", 36, 17);
    quickZoomInBtn_.Click([this](auto&&, auto&&) { double px = 0, py = 0; CenterPhysical(px, py); ZoomBy(1.3, px, py); });
    quickFitBtn_ = MakeToolbarGlyph(L"\uE9A6", L"适应窗口", L"适应窗口并居中 (0)", 36, 17);
    quickFitBtn_.Click([this](auto&&, auto&&) { ResetFit(); });
    bar.Children().Append(quickZoomOutBtn_);
    bar.Children().Append(quickZoomLabelBtn_);
    bar.Children().Append(quickZoomInBtn_);
    bar.Children().Append(quickFitBtn_);
    Border sep2 = makeDivider(false); sep2.Height(20); sep2.Margin(Thickness{ 6, 0, 6, 0 }); sep2.Opacity(0.7); bar.Children().Append(sep2);
    quickInfoBtn_ = MakeToolbarGlyph(kGlyphInfo, L"图片信息", L"图片信息 (I)", 36, 17);
    quickInfoBtn_.Click([this](auto&&, auto&&) { ToggleInfo(); });
    quickFullscreenBtn_ = MakeToolbarGlyph(kGlyphFullscreen, L"全屏", L"全屏 (F11)", 36, 17);
    quickFullscreenBtn_.Click([this](auto&&, auto&&) { ToggleFullscreen(); });
    bar.Children().Append(quickInfoBtn_);
    bar.Children().Append(quickFullscreenBtn_);
    quickBar_.Child(bar);
}

void MainWindow::BuildLoadingChip() {
    loadingChip_ = MakeGlassBorder(palette_, 0, 16);
    loadingChip_.Visibility(Visibility::Collapsed);
    loadingChip_.HorizontalAlignment(HorizontalAlignment::Center);
    loadingChip_.VerticalAlignment(VerticalAlignment::Top);
    loadingChip_.Margin(Thickness{ 0, 64, 0, 0 });
    loadingChip_.Padding(Thickness{ 12, 6, 12, 6 });
    setRole(loadingChip_, L"bg:glass|bd:glassstroke");
    StackPanel row = MakeStack(true, 8);
    row.VerticalAlignment(VerticalAlignment::Center);
    loadingRing_ = ProgressRing{};
    loadingRing_.Width(14); loadingRing_.Height(14);
    // 空闲时不运行无限动画：ProgressRing 仅在真正加载时激活（也避免窗口关闭后 XAML 等待动画收尾）。
    loadingRing_.IsActive(false);
    loadingRing_.Foreground(makeBrush(palette_.accent));
    loadingRing_.Tag(box_value(hstring(L"fg:accent")));
    loadingText_ = makeText(L"", 12.5, L"fg:primary");
    chipRetryBtn_ = makeTextButton(nullptr, L"重试", L"重新加载细节", L"重新加载细节");
    chipRetryBtn_.MinHeight(28); chipRetryBtn_.Padding(Thickness{ 8, 2, 8, 2 }); chipRetryBtn_.FontSize(12);
    chipRetryBtn_.Visibility(Visibility::Collapsed);
    chipRetryBtn_.Click([this](auto&&, auto&&) { RetryDetail(); });
    row.Children().Append(loadingRing_);
    row.Children().Append(loadingText_);
    row.Children().Append(chipRetryBtn_);
    loadingChip_.Child(row);
}

void MainWindow::BuildEmptyState() {
    emptyState_ = Border{};
    emptyState_.HorizontalAlignment(HorizontalAlignment::Stretch);
    emptyState_.VerticalAlignment(VerticalAlignment::Stretch);
    emptyState_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    emptyState_.Visibility(Visibility::Collapsed);

    StackPanel stack = MakeStack(false, 10);
    stack.HorizontalAlignment(HorizontalAlignment::Center);
    stack.VerticalAlignment(VerticalAlignment::Center);
    stack.MaxWidth(560);
    stack.Padding(Thickness{ 24, 24, 24, 24 });
    stack.Margin(Thickness{ 0, 0, 0, 26 });

    // 原创「拾景叠层照片」图形：三张抽象照片卡片，悬停时轻微展开。
    emptyPhotoStack_ = Grid{};
    emptyPhotoStack_.Width(184); emptyPhotoStack_.Height(118);
    emptyPhotoStack_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyPhotoStack_.Margin(Thickness{ 0, 0, 0, 8 });
    Border cardLeft = MakePhotoCard(palette_, 0);
    Border cardMid = MakePhotoCard(palette_, 1);
    Border cardRight = MakePhotoCard(palette_, 2);
    cardLeft.HorizontalAlignment(HorizontalAlignment::Center); cardLeft.VerticalAlignment(VerticalAlignment::Center);
    cardMid.HorizontalAlignment(HorizontalAlignment::Center); cardMid.VerticalAlignment(VerticalAlignment::Center);
    cardRight.HorizontalAlignment(HorizontalAlignment::Center); cardRight.VerticalAlignment(VerticalAlignment::Center);
    auto tLeft = CompositeTransform{}; auto tMid = CompositeTransform{}; auto tRight = CompositeTransform{};
    tLeft.TranslateX(-30); tLeft.TranslateY(8); tLeft.Rotation(-9);
    tMid.TranslateY(-2); tMid.Rotation(1);
    tRight.TranslateX(30); tRight.TranslateY(10); tRight.Rotation(10);
    cardLeft.RenderTransform(tLeft); cardMid.RenderTransform(tMid); cardRight.RenderTransform(tRight);
    cardLeft.Width(106); cardLeft.Height(80); cardMid.Width(110); cardMid.Height(84); cardRight.Width(106); cardRight.Height(80);
    // 中间卡片放在最上层。
    emptyPhotoStack_.Children().Append(cardLeft);
    emptyPhotoStack_.Children().Append(cardRight);
    emptyPhotoStack_.Children().Append(cardMid);
    auto spreadBoard = std::make_shared<mxa::Storyboard>();
    auto animateCards = [spreadBoard](bool spread, const CompositeTransform& l, const CompositeTransform& r, const CompositeTransform& m) {
        try { spreadBoard->Stop(); } catch (...) {}
        mxa::Storyboard sb;
        auto makeAnim = [&](const CompositeTransform& t, const wchar_t* path, double from, double to) {
            mxa::DoubleAnimation a;
            a.From(from); a.To(to);
            a.Duration(Duration{ std::chrono::milliseconds(spread ? 230 : 180) });
            winrt::Microsoft::UI::Xaml::Media::Animation::CubicEase ease;
            ease.EasingMode(winrt::Microsoft::UI::Xaml::Media::Animation::EasingMode::EaseOut);
            a.EasingFunction(ease);
            mxa::Storyboard::SetTarget(a, t);
            mxa::Storyboard::SetTargetProperty(a, path);
            sb.Children().Append(a);
        };
        makeAnim(l, L"TranslateX", spread ? -34.0 : -30.0, spread ? -56.0 : -30.0);
        makeAnim(l, L"Rotation", spread ? -9.0 : -9.0, spread ? -15.0 : -9.0);
        makeAnim(r, L"TranslateX", spread ? 34.0 : 30.0, spread ? 56.0 : 30.0);
        makeAnim(r, L"Rotation", spread ? 10.0 : 10.0, spread ? 16.0 : 10.0);
        makeAnim(m, L"TranslateY", spread ? -2.0 : -2.0, spread ? -10.0 : -2.0);
        *spreadBoard = sb;
        try { sb.Begin(); } catch (...) {}
    };
    emptyPhotoStack_.PointerEntered([animateCards, tLeft, tRight, tMid](auto&&, auto&&) { animateCards(true, tLeft, tRight, tMid); });
    emptyPhotoStack_.PointerExited([animateCards, tLeft, tRight, tMid](auto&&, auto&&) { animateCards(false, tLeft, tRight, tMid); });
    stack.Children().Append(emptyPhotoStack_);

    emptyTitle_ = makeText(L"拾景", 30, L"fg:primary", true);
    emptyTitle_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyTitle_.TextAlignment(TextAlignment::Center);
    emptyTitle_.CharacterSpacing(60);
    try { emptyTitle_.FontFamily(FontFamily(kFontUi)); } catch (...) {}
    stack.Children().Append(emptyTitle_);

    emptyDesc_ = makeText(L"从一张照片开始", 15, L"fg:secondary");
    emptyDesc_.TextWrapping(TextWrapping::Wrap);
    emptyDesc_.TextAlignment(TextAlignment::Center);
    emptyDesc_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyDesc_.MaxWidth(440);
    emptyDesc_.LineHeight(23);
    stack.Children().Append(emptyDesc_);

    StackPanel buttons = MakeStack(true, 10);
    buttons.HorizontalAlignment(HorizontalAlignment::Center);
    buttons.Margin(Thickness{ 0, 10, 0, 0 });
    emptyOpenImageBtn_ = MakePrimaryButton(kGlyphOpenFile, L"打开图片", L"打开图片 (Ctrl+O)");
    emptyOpenImageBtn_.Click([this](auto&&, auto&&) { OpenImagePicker(); });
    emptyOpenFolderBtn_ = makeTextButton(kGlyphOpenFolder, L"打开文件夹", L"打开文件夹 (Ctrl+Shift+O)", L"打开本地文件夹");
    emptyOpenFolderBtn_.Padding(Thickness{ 16, 8, 16, 8 }); emptyOpenFolderBtn_.MinHeight(42);
    emptyOpenFolderBtn_.CornerRadius(CornerRadius{ 14, 14, 14, 14 });
    emptyOpenFolderBtn_.Background(makeBrush(palette_.card));
    emptyOpenFolderBtn_.BorderThickness(Thickness{ 1, 1, 1, 1 }); emptyOpenFolderBtn_.BorderBrush(makeBrush(palette_.glassStroke));
    emptyOpenFolderBtn_.Tag(box_value(hstring(L"bg:card|bd:glassstroke|fg:primary")));
    emptyOpenFolderBtn_.Click([this](auto&&, auto&&) { OpenFolderPicker(); });
    emptyRelocateBtn_ = makeTextButton(kGlyphRefresh, L"重新定位文件夹", L"重新定位文件夹", L"");
    emptyRelocateBtn_.Visibility(Visibility::Collapsed);
    emptyRelocateBtn_.Click([this](auto&&, auto&&) { OpenFolderPicker(); });
    buttons.Children().Append(emptyOpenImageBtn_);
    buttons.Children().Append(emptyOpenFolderBtn_);
    buttons.Children().Append(emptyRelocateBtn_);
    stack.Children().Append(buttons);

    emptyRecentPanel_ = MakeStack(false, 8);
    emptyRecentPanel_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyRecentPanel_.Margin(Thickness{ 0, 14, 0, 0 });
    stack.Children().Append(emptyRecentPanel_);

    emptyDropHint_ = makeText(L"也可以把图片或文件夹拖到窗口里", 12.5, L"fg:muted");
    emptyDropHint_.HorizontalAlignment(HorizontalAlignment::Center);
    emptyDropHint_.TextAlignment(TextAlignment::Center);
    emptyDropHint_.Margin(Thickness{ 0, 8, 0, 0 });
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

    Border card = MakeGlassBorder(palette_, 1, 24);
    card.Width(470);
    card.MaxWidth(560);
    card.Padding(Thickness{ 30, 28, 30, 26 });
    card.HorizontalAlignment(HorizontalAlignment::Center);
    card.VerticalAlignment(VerticalAlignment::Center);
    setRole(card, L"bg:glasssoft|bd:glassstroke");

    StackPanel stack = MakeStack(false, 9);
    stack.HorizontalAlignment(HorizontalAlignment::Center);
    Border iconHost;
    iconHost.Width(56); iconHost.Height(56);
    iconHost.CornerRadius(CornerRadius{ 28, 28, 28, 28 });
    iconHost.HorizontalAlignment(HorizontalAlignment::Center);
    iconHost.Background(makeBrush(palette_.accentSoft));
    iconHost.Tag(box_value(hstring(L"bg:accentsoft")));
    errorIcon_ = makeGlyphIcon(kGlyphWarning, 24, L"fg:accent");
    errorIcon_.HorizontalAlignment(HorizontalAlignment::Center);
    errorIcon_.VerticalAlignment(VerticalAlignment::Center);
    iconHost.Child(errorIcon_);
    stack.Children().Append(iconHost);
    errorTitle_ = makeText(L"无法打开这张图片", 19, L"fg:primary", true);
    errorTitle_.HorizontalAlignment(HorizontalAlignment::Center);
    errorTitle_.TextAlignment(TextAlignment::Center);
    stack.Children().Append(errorTitle_);
    errorFile_ = makeText(L"", 13, L"fg:secondary");
    errorFile_.HorizontalAlignment(HorizontalAlignment::Center);
    errorFile_.TextAlignment(TextAlignment::Center);
    errorFile_.TextTrimming(TextTrimming::CharacterEllipsis);
    errorFile_.MaxWidth(410);
    stack.Children().Append(errorFile_);
    errorMessage_ = makeText(L"", 13, L"fg:secondary");
    errorMessage_.TextWrapping(TextWrapping::Wrap);
    errorMessage_.TextAlignment(TextAlignment::Center);
    errorMessage_.HorizontalAlignment(HorizontalAlignment::Center);
    errorMessage_.MaxWidth(410);
    errorMessage_.LineHeight(20);
    stack.Children().Append(errorMessage_);

    StackPanel buttons = MakeStack(true, 8);
    buttons.HorizontalAlignment(HorizontalAlignment::Center);
    buttons.Margin(Thickness{ 0, 10, 0, 0 });
    errorRetryBtn_ = MakePrimaryButton(kGlyphRefresh, L"重试", L"重试");
    errorRetryBtn_.Click([this](auto&&, auto&&) { HandleErrorRetry(); });
    errorPrevBtn_ = makeTextButton(kGlyphLeft, L"上一张", L"上一张", L"上一张");
    errorPrevBtn_.Padding(Thickness{ 12, 7, 14, 7 }); errorPrevBtn_.MinHeight(40); errorPrevBtn_.CornerRadius(CornerRadius{ 12, 12, 12, 12 });
    errorPrevBtn_.Click([this](auto&&, auto&&) { StepNavigation(shijing::NavKey::Previous, false); });
    errorNextBtn_ = makeTextButton(kGlyphRight, L"下一张", L"下一张", L"下一张");
    errorNextBtn_.Padding(Thickness{ 12, 7, 14, 7 }); errorNextBtn_.MinHeight(40); errorNextBtn_.CornerRadius(CornerRadius{ 12, 12, 12, 12 });
    errorNextBtn_.Click([this](auto&&, auto&&) { HandleErrorNext(); });
    errorSecondaryBtn_ = makeTextButton(kGlyphOpenFolder, L"打开文件夹", L"打开文件夹", L"打开文件夹");
    errorSecondaryBtn_.Padding(Thickness{ 12, 7, 14, 7 }); errorSecondaryBtn_.MinHeight(40); errorSecondaryBtn_.CornerRadius(CornerRadius{ 12, 12, 12, 12 });
    errorSecondaryBtn_.Click([this](auto&&, auto&&) { HandleErrorSecondary(); });
    errorSecondaryText_ = nullptr;
    errorSecondaryIcon_ = nullptr;
    buttons.Children().Append(errorRetryBtn_);
    buttons.Children().Append(errorPrevBtn_);
    buttons.Children().Append(errorNextBtn_);
    buttons.Children().Append(errorSecondaryBtn_);
    stack.Children().Append(buttons);
    card.Child(stack);
    errorOverlay_.Child(card);
}

void MainWindow::BuildInfoPanel() {
    infoPanel_ = MakeGlassBorder(palette_, 1, kInspectorRadius);
    infoPanel_.Visibility(Visibility::Collapsed);
    infoPanel_.Opacity(0);
    infoPanel_.Width(kInspectorWidth);
    infoPanel_.HorizontalAlignment(HorizontalAlignment::Right);
    infoPanel_.VerticalAlignment(VerticalAlignment::Top);
    infoPanel_.Margin(Thickness{ 0, 68, 14, 0 });
    infoPanel_.Padding(Thickness{ 0, 0, 0, 0 });
    setRole(infoPanel_, L"bg:glasssoft|bd:glassstroke");
    infoTransform_ = CompositeTransform{};
    infoTransform_.TranslateX(28);
    infoPanel_.RenderTransform(infoTransform_);

    Grid layout;
    AddRow(layout, GridLength(0.0, GridUnitType::Auto));
    AddRow(layout, Star());
    Grid header;
    header.Padding(Thickness{ 18, 15, 10, 8 });
    AddCol(header, Star());
    AddCol(header, GridLength(0.0, GridUnitType::Auto));
    auto headTitle = makeText(L"信息", 16, L"fg:primary", true);
    header.Children().Append(headTitle);
    auto close = MakeToolbarGlyph(kGlyphClose, L"关闭图片信息", L"关闭 (Esc)", 30, 12);
    close.Click([this](auto&&, auto&&) { if (infoVisible_) ToggleInfo(); });
    Grid::SetColumn(close, 1);
    header.Children().Append(close);
    layout.Children().Append(header);

    ScrollViewer scroll;
    scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
    scroll.Padding(Thickness{ 18, 0, 14, 18 });
    StackPanel stack = MakeStack(false, 12);
    infoHeroTitle_ = makeText(L"—", 17, L"fg:primary", true);
    infoHeroTitle_.TextWrapping(TextWrapping::Wrap);
    infoHeroSub_ = makeText(L"", 12, L"fg:secondary");
    infoHeroSub_.TextWrapping(TextWrapping::Wrap);
    stack.Children().Append(infoHeroTitle_);
    stack.Children().Append(infoHeroSub_);

    auto addSection = [&](const wchar_t* title, StackPanel& section) {
        section = MakeStack(false, 2);
        section.Margin(Thickness{ 0, 4, 0, 0 });
        auto t = makeText(title, 11.5, L"fg:secondary", true);
        t.Margin(Thickness{ 4, 0, 0, 4 });
        t.CharacterSpacing(25);
        section.Children().Append(t);
        stack.Children().Append(section);
    };

    auto addRow = [&](StackPanel& parent, const wchar_t* label, TextBlock& value, const wchar_t* key) {
        value = makeText(L"—", 13, L"fg:primary");
        value.TextWrapping(TextWrapping::Wrap);
        StackPanel content = MakeStack(false, 1);
        auto lab = makeText(label, 11.5, L"fg:muted");
        content.Children().Append(lab);
        content.Children().Append(value);
        Button row;
        row.HorizontalAlignment(HorizontalAlignment::Stretch);
        row.HorizontalContentAlignment(HorizontalAlignment::Left);
        row.Padding(Thickness{ 6, 5, 6, 5 });
        row.MinHeight(38);
        row.CornerRadius(CornerRadius{ 9, 9, 9, 9 });
        row.BorderThickness(Thickness{ 0, 0, 0, 0 });
        row.Background(makeBrush(withAlpha(palette_.primary, 0)));
        setRole(row, L"bg:transparent|fg:primary");
        row.Content(content);
        setToolTip(row, std::wstring(L"点击复制：") + label);
        setAutomationName(row, std::wstring(L"复制") + label);
        row.UseSystemFocusVisuals(true);
        row.Click([this, value, label](auto&&, auto&&) {
            try {
                winrt::Windows::ApplicationModel::DataTransfer::DataPackage dp;
                dp.SetText(hstring(value.Text()));
                winrt::Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(dp);
                ShowToast(std::wstring(L"已复制 ") + label);
            } catch (...) { ShowToast(L"复制失败"); }
        });
        parent.Children().Append(row);
        if (key && key[0]) {
            infoExtraRows_[std::wstring(key)] = row;
            infoExtraValues_[std::wstring(key)] = value;
        }
    };

    StackPanel basic = MakeStack(false, 2);
    stack.Children().Append(basic);
    auto addSectionTo = [&](StackPanel& parent, const wchar_t* title, StackPanel& section) {
        section = MakeStack(false, 2);
        auto t = makeText(title, 11.5, L"fg:secondary", true);
        t.Margin(Thickness{ 6, 6, 0, 2 });
        t.CharacterSpacing(25);
        section.Children().Append(t);
        stack.Children().Append(section);
    };
    addSectionTo(stack, L"基本信息", basic);
    addRow(basic, L"文件名", infoName_, L"");
    TextBlock tmpDate;
    addRow(basic, L"拍摄时间", tmpDate, L"dateTaken");
    addRow(basic, L"分辨率", infoDims_, L"");
    addRow(basic, L"文件大小", infoSize_, L"");
    addRow(basic, L"图片格式", infoFormat_, L"");
    addRow(basic, L"文件位置", infoFolder_, L"");
    addRow(basic, L"修改时间", infoModified_, L"");
    addRow(basic, L"序号", infoIndex_, L"");
    addRow(basic, L"呈现质量", infoQuality_, L"");

    StackPanel shooting = nullptr;
    addSectionTo(stack, L"拍摄信息", shooting);
    infoShootingSection_ = shooting;
    TextBlock tmp;
    addRow(shooting, L"相机", tmp, L"camera");
    addRow(shooting, L"镜头", tmp, L"lens");
    addRow(shooting, L"曝光", tmp, L"exposure");
    addRow(shooting, L"ISO", tmp, L"iso");
    addRow(shooting, L"焦距", tmp, L"focal");

    StackPanel pro = nullptr;
    addSectionTo(stack, L"专业信息", pro);
    infoProSection_ = pro;
    addRow(pro, L"色彩空间", tmp, L"colorSpace");
    addRow(pro, L"位深", tmp, L"bitDepth");
    addRow(pro, L"透明通道", tmp, L"alpha");
    addRow(pro, L"动画", tmp, L"animation");
    addRow(pro, L"受限预览", tmp, L"limited");

    scroll.Content(stack);
    Grid::SetRow(scroll, 1);
    layout.Children().Append(scroll);
    infoPanel_.Child(layout);
}

void MainWindow::BuildOverlays() {
    // Toast：底部居中、轻量玻璃。
    toast_ = MakeGlassBorder(palette_, 1, 18);
    toast_.Visibility(Visibility::Collapsed);
    toast_.Opacity(0);
    toast_.HorizontalAlignment(HorizontalAlignment::Center);
    toast_.VerticalAlignment(VerticalAlignment::Bottom);
    toast_.Margin(Thickness{ 0, 0, 0, 160 });
    toast_.Padding(Thickness{ 14, 8, 8, 8 });
    setRole(toast_, L"bg:glasssoft|bd:glassstroke");
    StackPanel row = MakeStack(true, 8);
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

    // 拖放提示层。
    BuildDropOverlay();

    // 模态对话框层（设置 / 重命名 / 自定义）。
    dialogLayer_ = Grid{};
    dialogLayer_.Visibility(Visibility::Collapsed);
    Canvas::SetZIndex(dialogLayer_, 80);
    dialogLayer_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    auto scrim = Border{};
    scrim.Background(makeBrush(palette_.scrim));
    scrim.Tag(box_value(hstring(L"bg:scrim")));
    scrim.PointerPressed([this](auto&&, auto&&) { CloseDialog(); });
    dialogLayer_.Children().Append(scrim);
    dialogCard_ = Border{};
    dialogCard_.Width(560);
    dialogCard_.MaxHeight(640);
    dialogCard_.CornerRadius(CornerRadius{ kSettingsRadius, kSettingsRadius, kSettingsRadius, kSettingsRadius });
    dialogCard_.Padding(Thickness{ 24, 20, 24, 20 });
    dialogCard_.BorderThickness(Thickness{ 1, 1, 1, 1 });
    dialogCard_.HorizontalAlignment(HorizontalAlignment::Center);
    dialogCard_.VerticalAlignment(VerticalAlignment::Center);
    dialogCard_.Background(makeBrush(palette_.card));
    dialogCard_.BorderBrush(makeBrush(palette_.glassStroke));
    dialogCard_.Tag(box_value(hstring(L"bg:card|bd:glassstroke")));
    dialogCard_.PointerPressed([this](auto&&, auto&&) {});
    ScrollViewer scroll;
    scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
    dialogBody_ = StackPanel{};
    dialogBody_.Spacing(12);
    scroll.Content(dialogBody_);
    dialogCard_.Child(scroll);
    dialogLayer_.Children().Append(dialogCard_);
}

void MainWindow::BuildDropOverlay() {
    dropOverlay_ = Border{};
    dropOverlay_.Visibility(Visibility::Collapsed);
    dropOverlay_.Opacity(0);
    dropOverlay_.HorizontalAlignment(HorizontalAlignment::Stretch);
    dropOverlay_.VerticalAlignment(VerticalAlignment::Stretch);
    dropOverlay_.Background(makeBrush(withAlpha(argb(0xFF000000), 0x66)));
    dropOverlay_.BorderThickness(Thickness{ 3, 3, 3, 3 });
    dropOverlay_.BorderBrush(makeBrush(palette_.accent));
    dropOverlay_.Tag(box_value(hstring(L"bg:scrim|bd:accent")));
    dropOverlay_.IsHitTestVisible(false);
    Canvas::SetZIndex(dropOverlay_, 60);

    dropCard_ = MakeGlassBorder(palette_, 1, 24);
    dropCard_.Width(380);
    dropCard_.Padding(Thickness{ 28, 26, 28, 24 });
    dropCard_.HorizontalAlignment(HorizontalAlignment::Center);
    dropCard_.VerticalAlignment(VerticalAlignment::Center);
    setRole(dropCard_, L"bg:glasssoft|bd:glassstroke");
    StackPanel stack = MakeStack(false, 8);
    stack.HorizontalAlignment(HorizontalAlignment::Center);
    auto icon = makeGlyphIcon(kGlyphOpenFile, 30, L"fg:accent");
    icon.HorizontalAlignment(HorizontalAlignment::Center);
    stack.Children().Append(icon);
    dropTitle_ = makeText(L"松开以打开", 19, L"fg:primary", true);
    dropTitle_.HorizontalAlignment(HorizontalAlignment::Center);
    dropDesc_ = makeText(L"图片 · 文件夹", 13, L"fg:secondary");
    dropDesc_.HorizontalAlignment(HorizontalAlignment::Center);
    stack.Children().Append(dropTitle_);
    stack.Children().Append(dropDesc_);
    dropCard_.Child(stack);
    dropOverlay_.Child(dropCard_);
}
