#include "pch.h"
#include "MainWindow.h"
#include "Ui/FluidDesign.h"

#include <algorithm>
#include <chrono>
#include <cmath>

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
constexpr wchar_t kGlyphHamburger[] = L"\uE700";
constexpr wchar_t kGlyphBack[] = L"\uE72B";
constexpr wchar_t kGlyphStar[] = L"\uE734";
constexpr wchar_t kGlyphStarFill[] = L"\uE735";
constexpr wchar_t kGlyphFullscreen[] = L"\uE740";
constexpr wchar_t kGlyphBackWindow[] = L"\uE73F";

Storyboard FadeStoryboard(const UIElement& target, double from, double to, int ms, int delayMs = 0) {
    Storyboard sb;
    DoubleAnimation a;
    a.From(from);
    a.To(to);
    a.Duration(Duration{ std::chrono::milliseconds(std::max(1, ms)) });
    (void)delayMs;
    CubicEase ease;
    ease.EasingMode(EasingMode::EaseOut);
    a.EasingFunction(ease);
    Storyboard::SetTarget(a, target);
    Storyboard::SetTargetProperty(a, L"Opacity");
    sb.Children().Append(a);
    return sb;
}
} // namespace

shijing::ui::Palette MainWindow::CurrentPalette() const { return palette_; }

void MainWindow::SetThemedRole(const FrameworkElement& element, const wchar_t* role) {
    if (!element) return;
    setRole(element, role);
    applyRoleToElement(element, role, palette_);
}

Border MainWindow::MakeCard() {
    Border b;
    b.CornerRadius(CornerRadius{ 18, 18, 18, 18 });
    b.BorderThickness(Thickness{ 1, 1, 1, 1 });
    b.Padding(Thickness{ 16, 14, 16, 14 });
    b.Background(makeGlassBrush(palette_, 1));
    b.BorderBrush(makeBrush(palette_.glassStroke));
    return b;
}

Button MainWindow::MakePrimaryButton(const wchar_t* glyph, const std::wstring& text, const std::wstring& automationName) {
    Button b;
    b.Padding(Thickness{ 17, 8, 18, 8 });
    b.MinHeight(42);
    b.CornerRadius(CornerRadius{ 14, 14, 14, 14 });
    b.BorderThickness(Thickness{ 0, 0, 0, 0 });
    b.Background(makeBrush(palette_.accent));
    b.Foreground(makeBrush(palette_.onAccent));
    StackPanel sp;
    sp.Orientation(Orientation::Horizontal);
    sp.Spacing(7);
    sp.VerticalAlignment(VerticalAlignment::Center);
    if (glyph && glyph[0]) {
        auto ic = makeIcon(glyph, 16);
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

// ============================================================ 主题与响应式

void MainWindow::RefreshFluidChrome() {
    if (!root_) return;
    if (gridHost_) gridHost_.Background(makeBrush(palette_.page));
    if (canvasHost_) canvasHost_.Background(makeBrush(palette_.page));
    if (errorOverlay_) errorOverlay_.Background(makeBrush(palette_.canvas));
    if (titleBar_) titleBar_.Background(makeBrush(withAlpha(argb(0xFF000000), 0)));
    // 角色化元素已由 applyThemeToTree 统一刷新；这里更新动态图标与玻璃/模式状态。
    UpdateModeButtons();
    UpdateGridHeader();
    UpdateViewerCenterInfo();
    RefreshInspectorFields();
}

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
    palette_ = highContrastActive_ ? highContrastPalette(systemHc) : paletteFor(themeDark_);
    palette_.glassEnabled = !highContrastActive_ && glassEnabledSetting_ && allowRichGlass(motionProfile_) && !motionProfile_.reduce;
    highContrastPalette_ = highContrastActive_;
    try {
        if (root_) {
            const ElementTheme desired = themeSetting_ == L"light" ? ElementTheme::Light : (themeSetting_ == L"dark" ? ElementTheme::Dark : ElementTheme::Default);
            if (root_.RequestedTheme() != desired) root_.RequestedTheme(desired);
            root_.Background(makeBrush(palette_.page));
        }
    } catch (...) {}
    // 主题/材质签名未变化时不重建整棵控件树的画刷（AcrylicBrush 创建成本较高，启动阶段会被多次调用）。
    const bool paletteSame = themeAppliedOnce_ && appliedThemeDark_ == themeDark_ && appliedHighContrast_ == highContrastActive_ &&
        appliedGlass_ == palette_.glassEnabled;
    if (!paletteSame) {
        if (root_) applyThemeToTree(root_, palette_);
        grid_.setPalette(palette_);
        strip_.setPalette(palette_);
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
        themeAppliedOnce_ = true;
        appliedThemeDark_ = themeDark_;
        appliedHighContrast_ = highContrastActive_;
        appliedGlass_ = palette_.glassEnabled;
    }
    RefreshFluidChrome();
    UpdateModeButtons();
    UpdateZoomUi();
    UpdateLoadingChip();
    UpdateInfoPanel();
    UpdateModeChrome();
    debugLog(L"ApplyThemeToUi: before RenderCanvasNow");
    RenderCanvasNow();
    debugLog(L"ApplyThemeToUi exit");
}

void MainWindow::ApplyResponsiveLayout(double widthDip) {
    debugLog(L"ApplyResponsiveLayout " + std::to_wstring(widthDip));
    if (!root_) return;
    const bool tiny = widthDip < 400.0;
    const bool compact = widthDip < 600.0;
    const bool medium = widthDip >= 800.0;
    const bool wide = widthDip >= 1100.0;
    const bool full = widthDip >= 1440.0;
    compactLayout_ = compact;
    if (modeSingleText_) modeSingleText_.Visibility(medium ? Visibility::Visible : Visibility::Collapsed);
    if (modeGridText_) modeGridText_.Visibility(medium ? Visibility::Visible : Visibility::Collapsed);
    if (sortBtn_) sortBtn_.Visibility(medium ? Visibility::Visible : Visibility::Collapsed);
    if (galleryStyleBtn_) galleryStyleBtn_.Visibility(medium ? Visibility::Visible : Visibility::Collapsed);
    if (favoriteBtn_) favoriteBtn_.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
    if (infoBtn_) infoBtn_.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
    if (fullscreenBtn_) fullscreenBtn_.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
    if (brandText_) brandText_.Visibility(widthDip >= 520.0 ? Visibility::Visible : Visibility::Collapsed);
    if (brandMark_) brandMark_.Visibility(widthDip >= 420.0 ? Visibility::Visible : Visibility::Collapsed);
    if (folderLabel_) {
        folderLabel_.Visibility(tiny ? Visibility::Collapsed : Visibility::Visible);
        folderLabel_.MaxWidth(full ? 300.0 : (wide ? 220.0 : (medium ? 170.0 : 128.0)));
    }
    if (gridCountLabel_) gridCountLabel_.Visibility(widthDip >= 560.0 ? Visibility::Visible : Visibility::Collapsed);
    if (titleDivider_) titleDivider_.Visibility(widthDip >= 480.0 ? Visibility::Visible : Visibility::Collapsed);
    if (viewerCenterTitle_) {
        const double maxW = widthDip < 900.0 ? 210.0 : (wide ? 380.0 : 300.0);
        viewerCenterTitle_.MaxWidth(maxW);
    }
    if (viewerCenterSub_) viewerCenterSub_.MaxWidth(widthDip < 900.0 ? 200.0 : 360.0);
    if (galleryActions_) galleryActions_.Margin(Thickness{ 0, 7, 144.0, 0 });
    if (viewerRightPill_) viewerRightPill_.Margin(Thickness{ 0, 6, 144.0, 0 });
    if (modeToggle_ && !QuickLook()) modeToggle_.Visibility(widthDip >= 420.0 ? Visibility::Visible : Visibility::Collapsed);
    if (stripHost_) {
        double sw = std::clamp(widthDip * 0.64, 320.0, 760.0);
        if (widthDip < 520.0) sw = std::max(260.0, widthDip - 28.0);
        stripHost_.Width(sw);
    }
    if (bottomBar_) bottomBar_.Height(214);
    if (infoPanel_) {
        if (compact) {
            infoPanel_.Width(std::min(540.0, std::max(280.0, widthDip - 20.0)));
            infoPanel_.HorizontalAlignment(HorizontalAlignment::Center);
            infoPanel_.VerticalAlignment(VerticalAlignment::Bottom);
            infoPanel_.Margin(Thickness{ 0, 0, 0, 10 });
            infoPanel_.MaxHeight(std::max(240.0, rootHeightDip_ * 0.62));
        } else {
            infoPanel_.Width(kInspectorWidth);
            infoPanel_.HorizontalAlignment(HorizontalAlignment::Right);
            infoPanel_.VerticalAlignment(VerticalAlignment::Top);
            infoPanel_.Margin(Thickness{ 0, 68, 14, 0 });
            infoPanel_.MaxHeight(std::max(300.0, rootHeightDip_ - 150.0));
        }
    }
    if (dialogCard_) {
        dialogCard_.Width(std::min(720.0, std::max(320.0, widthDip - 24.0)));
        dialogCard_.MaxHeight(std::max(360.0, rootHeightDip_ - 48.0));
    }
    UpdateSidebarLayout();
    UpdateModeChrome();
    debugLog(L"ApplyResponsiveLayout done");
}

void MainWindow::OnRootSizeChanged(const IInspectable&, SizeChangedEventArgs const& args) {
    rootWidthDip_ = args.NewSize().Width;
    rootHeightDip_ = args.NewSize().Height;
    ApplyResponsiveLayout(rootWidthDip_);
    if (stripHost_ && stripHost_.Visibility() == Visibility::Visible) strip_.relayout();
    if (gridHost_ && gridHost_.Visibility() == Visibility::Visible) grid_.relayout();
}

// ============================================================ 菜单与状态刷新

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
            label.FontWeight(active ? winrt::Windows::UI::Text::FontWeights::SemiBold() : winrt::Windows::UI::Text::FontWeights::Normal());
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
    if (galleryStyleBtn_) {
        const wchar_t* label = gridStyleSetting_ == L"aspect" ? L"原始比例" : (gridStyleSetting_ == L"file" ? L"文件" : L"沉浸");
        setTextButtonLabel(galleryStyleBtn_, label);
    }
}

// ============================================================ Toast 与快看工具栏

void MainWindow::ShowToast(const std::wstring& text, const std::wstring& actionLabel, std::function<void()> action) {
    if (!toast_) return;
    toastText_.Text(hstring(text));
    toastAction_ = actionLabel.empty() ? nullptr : std::move(action);
    if (actionLabel.empty()) {
        toastActionBtn_.Visibility(Visibility::Collapsed);
    } else {
        toastActionBtn_.Visibility(Visibility::Visible);
        setTextButtonLabel(toastActionBtn_, actionLabel);
    }
    toast_.Visibility(Visibility::Visible);
    try {
        toast_.Opacity(0);
        auto sb = FadeStoryboard(toast_, 0, 1, 180);
        sb.Begin();
    } catch (...) { toast_.Opacity(1); }
    if (toastTimer_) { toastTimer_.Stop(); toastTimer_.Start(); }
}

void MainWindow::HideToast() {
    toastAction_ = nullptr;
    if (toast_) { toast_.Visibility(Visibility::Collapsed); toast_.Opacity(0); }
    if (toastTimer_) toastTimer_.Stop();
}

void MainWindow::ShowQuickBar(bool animate) {
    (void)animate;
    if (!quickBar_ || !QuickLook() || gridMode_) return;
    if (!entriesComplete_ && entries_.empty()) return;
    quickBar_.Visibility(Visibility::Visible);
    quickBarShown_ = true;
    if (chromeLayer_) chromeLayer_.IsHitTestVisible(true);
    UpdateFilmstripChrome();
    try {
        quickBar_.Opacity(0);
        auto sb = FadeStoryboard(quickBar_, 0, 1, 170);
        bottomStoryboard_ = sb;
        sb.Begin();
    } catch (...) { quickBar_.Opacity(1); }
    if (quickBarTimer_) {
        quickBarTimer_.Stop();
        quickBarTimer_.Start();
    }
}

void MainWindow::HideQuickBar() {
    if (!quickBar_) return;
    if (QuickLook() && quickBarShown_ && ChromeInteractionHold()) {
        if (quickBarTimer_) { quickBarTimer_.Stop(); quickBarTimer_.Start(); }
        return;
    }
    quickBar_.Visibility(Visibility::Collapsed);
    quickBar_.Opacity(0);
    quickBarShown_ = false;
    filmstripQuickForced_ = false;
    if (chromeLayer_) chromeLayer_.IsHitTestVisible(false);
    if (QuickLook()) {
        if (stripHost_) stripHost_.Visibility(Visibility::Collapsed);
        if (indexPill_) indexPill_.Visibility(Visibility::Collapsed);
    }
}

void MainWindow::ScheduleQuickBarHide() {
    if (!QuickLook() || !quickBar_) return;
    if (!quickBarTimer_) return;
    quickBarTimer_.Stop();
    quickBarTimer_.Start();
}

// ============================================================ 检查器数据

void MainWindow::UpdateInfoPanel() {
    if (!infoPanel_) return;
    const bool gridInfo = gridMode_ && gridFocus_ >= 0 && gridFocus_ < static_cast<int>(entries_.size());
    const shijing::FileEntry* e = gridInfo ? &entries_[static_cast<std::size_t>(gridFocus_)] : DisplayedEntry();
    if (!e && !QuickLook() && !gridInfo) e = SelectedEntry();
    if (!e) {
        if (infoName_) infoName_.Text(L"—");
        if (infoDims_) infoDims_.Text(L"—");
        if (infoFormat_) infoFormat_.Text(L"—");
        if (infoSize_) infoSize_.Text(L"—");
        if (infoModified_) infoModified_.Text(L"—");
        if (infoFolder_) infoFolder_.Text(L"—");
        if (infoIndex_) infoIndex_.Text(L"—");
        if (infoQuality_) infoQuality_.Text(L"—");
        RefreshInspectorFields();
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
        RefreshInspectorFields();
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
    RefreshInspectorFields();
}
