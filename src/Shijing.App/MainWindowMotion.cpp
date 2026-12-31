#include "pch.h"
#include "MainWindow.h"
#include "Ui/FluidDesign.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <optional>
#include <thread>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Animation;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Microsoft::UI::Xaml::Input;
using namespace winrt::Microsoft::UI::Xaml::Automation;
using namespace winrt::Microsoft::UI::Input;
using namespace winrt::Windows::Foundation;
using namespace shijing::ui;
using namespace shijing::ui::fluid;

namespace {
constexpr wchar_t kGlyphHamburger[] = L"\uE700";
constexpr wchar_t kGlyphBack[] = L"\uE72B";
constexpr wchar_t kGlyphChevronDown[] = L"\uE70D";

std::string QuoteJson(const std::wstring& value) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), utf8.data(), n, nullptr, nullptr);
    std::string out = "\"";
    for (char c : utf8) { if (c == '\\' || c == '\"') out.push_back('\\'); out.push_back(c); }
    out.push_back('\"');
    return out;
}

std::wstring UnquoteJson(const std::string& raw) {
    std::string s = raw;
    if (s.size() >= 2 && s.front() == '\"' && s.back() == '\"') s = s.substr(1, s.size() - 2);
    std::wstring out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '\\' && i + 1 < s.size()) c = s[++i];
        if (static_cast<unsigned char>(c) < 0x80) out.push_back(static_cast<wchar_t>(c));
        else if (i + 1 < s.size()) {
            wchar_t buf[2]{};
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.data() + i, 2, buf, 1);
            if (n == 1) { out.push_back(buf[0]); ++i; }
        }
    }
    return out;
}

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
double easeOutCubic(double t) { t = clamp01(t); const double u = 1.0 - t; return 1.0 - u * u * u; }

bool SystemAnimationsDisabled() {
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) return enabled == FALSE;
    return false;
}

DoubleAnimation MakeAnim(double to, int ms, int delayMs = 0) {
    DoubleAnimation a;
    a.To(to);
    a.Duration(Duration{ std::chrono::milliseconds(std::max(1, ms)) });
    (void)delayMs;
    CubicEase ease;
    ease.EasingMode(EasingMode::EaseOut);
    a.EasingFunction(ease);
    return a;
}

void AddOpacityAnim(Storyboard& sb, const UIElement& target, double to, int ms, int delayMs = 0) {
    if (!target) return;
    auto a = MakeAnim(to, ms, delayMs);
    Storyboard::SetTarget(a, target);
    Storyboard::SetTargetProperty(a, L"Opacity");
    sb.Children().Append(a);
}

Rect FitRectForAspect(double aspect, double cw, double ch) {
    aspect = std::clamp(aspect, 0.05, 20.0);
    const double fit = std::min(cw / aspect, ch);
    const double w = aspect * fit;
    const double h = fit;
    return Rect{ static_cast<float>((cw - w) * 0.5), static_cast<float>((ch - h) * 0.5), static_cast<float>(w), static_cast<float>(h) };
}

RenderColor ToRenderColorWin(const winrt::Windows::UI::Color& c) {
    return RenderColor{ c.R / 255.0f, c.G / 255.0f, c.B / 255.0f, c.A / 255.0f };
}

RenderColor LerpColor(const RenderColor& a, const RenderColor& b, double t) {
    const float k = static_cast<float>(clamp01(t));
    return RenderColor{ a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k };
}

bool IsDescendantOf(const DependencyObject& node, const DependencyObject& ancestor) {
    if (!node || !ancestor) return false;
    DependencyObject cur = node;
    for (int depth = 0; depth < 64 && cur; ++depth) {
        if (cur == ancestor) return true;
        try { cur = VisualTreeHelper::GetParent(cur); } catch (...) { return false; }
    }
    return false;
}

std::wstring PercentText(double scale) {
    if (scale <= 0.0) return L"—";
    const double p = scale * 100.0;
    if (p < 10.0) { wchar_t buf[24]; swprintf_s(buf, L"%.1f%%", p); return buf; }
    return std::to_wstring(static_cast<int>(std::lround(p))) + L"%";
}
} // namespace

// ============================================================ 设置存取与偏好

std::wstring MainWindow::LoadFluidString(const char* key, const std::wstring& fallback) const {
    if (!storeReady_ || options_.noStorage) return fallback;
    std::string err;
    auto raw = store_.getSetting(key, &err);
    if (!raw.has_value() || raw->empty()) return fallback;
    return UnquoteJson(*raw);
}

bool MainWindow::LoadFluidBool(const char* key, bool fallback) const {
    if (!storeReady_ || options_.noStorage) return fallback;
    std::string err;
    auto raw = store_.getSetting(key, &err);
    if (!raw.has_value()) return fallback;
    if (*raw == "true" || *raw == "1") return true;
    if (*raw == "false" || *raw == "0") return false;
    return fallback;
}

void MainWindow::SaveFluidString(const char* key, const std::wstring& value) {
    if (!storeReady_ || options_.noStorage) return;
    std::string err;
    (void)store_.setSetting(key, QuoteJson(value), &err);
}

void MainWindow::SaveFluidBool(const char* key, bool value) {
    if (!storeReady_ || options_.noStorage) return;
    std::string err;
    (void)store_.setSetting(key, value ? "true" : "false", &err);
}

void MainWindow::LoadFluidSettings() {
    // 读取新设置；缺失/非法值回退默认，不迁移/不破坏旧库（沿用 setting 表通用键值）。
    auto loadStr = [&](const char* key, const wchar_t* fallback) { return LoadFluidString(key, fallback); };
    auto s = loadStr("fluid.gridStyle", L"immersive");
    if (s == L"immersive" || s == L"aspect" || s == L"file") gridStyleSetting_ = s;
    s = loadStr("fluid.motionPreset", L"balanced");
    if (s == L"fluid" || s == L"balanced" || s == L"speed") motionPreset_ = s;
    reduceMotionSetting_ = LoadFluidBool("fluid.reduceMotion", reduceMotionSetting_);
    followSystemMotion_ = LoadFluidBool("fluid.followSystemMotion", followSystemMotion_);
    s = loadStr("fluid.glassEnabled", glassEnabledSetting_ ? L"true" : L"false");
    glassEnabledSetting_ = (s == L"true" || s == L"1");
    s = loadStr("fluid.ambientEnabled", ambientEnabledSetting_ ? L"true" : L"false");
    ambientEnabledSetting_ = (s == L"true" || s == L"1");
    s = loadStr("fluid.canvasBackdrop", L"auto");
    if (s == L"auto" || s == L"cinema" || s == L"lightbox" || s == L"ambient") canvasBackdropSetting_ = s;
    s = loadStr("fluid.viewerHeaderMode", L"auto");
    if (s == L"auto" || s == L"file") viewerHeaderMode_ = s;
    showFilenamesSetting_ = LoadFluidBool("fluid.showFilenames", showFilenamesSetting_);
    s = loadStr("fluid.defaultOpenMode", L"grid");
    if (s == L"grid" || s == L"single") defaultOpenMode_ = s;
    s = loadStr("fluid.wheelMode", L"anchor");
    if (s == L"anchor" || s == L"fine") wheelModeSetting_ = s;
    s = loadStr("fluid.autoHideSeconds", L"4");
    try { autoHideSeconds_ = std::clamp(std::stoi(std::string(s.begin(), s.end())), 0, 30); } catch (...) { autoHideSeconds_ = 4; }
    s = loadStr("fluid.filmstripMode", L"always");
    if (s == L"always" || s == L"hidden") filmstripModeSetting_ = s;
    s = loadStr("fluid.filmstripSize", L"medium");
    if (s == L"small" || s == L"medium" || s == L"large") filmstripSizeSetting_ = s;
    restoreProgressSetting_ = LoadFluidBool("fluid.restoreProgress", restoreProgressSetting_);
    s = loadStr("fluid.defaultZoom", L"fit");
    if (s == L"fit" || s == L"actual") defaultZoomSetting_ = s;
    SetGridViewStyle(gridStyleSetting_ == L"aspect" ? 1 : (gridStyleSetting_ == L"file" ? 2 : 0), false);
    ApplyMotionPreferences();
    ApplyBackdropPreferences();
}

void MainWindow::ApplyMotionPreferences() {
    const bool reduceEffective = reduceMotionSetting_ || (followSystemMotion_ && SystemAnimationsDisabled());
    motionProfile_ = makeMotionProfile(motionPreset_, reduceEffective);
    const bool fast = motionProfile_.reduce || motionProfile_.preset == L"speed";
    grid_.setMotion(fast);
    grid_.setShowFilenames(showFilenamesSetting_ || gridStyleSetting_ == L"file");
    strip_.setMotion(fast);
    strip_.setHoverWave(allowFilmstripWave(motionProfile_));
    if (stripScale_ && stripHost_) {
        const double sc = filmstripSizeSetting_ == L"small" ? 0.88 : (filmstripSizeSetting_ == L"large" ? 1.12 : 1.0);
        stripScale_.ScaleX(sc); stripScale_.ScaleY(sc);
        stripScale_.CenterX(stripHost_.Width() * 0.5); stripScale_.CenterY(stripHost_.Height());
    }
    if (fast || !allowAmbient(motionProfile_)) {
        if (ambientTimer_) ambientTimer_.Stop();
        ambientAnimating_ = false;
    }
    // 主题重算玻璃材质（极速/减少动态效果/关闭透明效果时降级实体）。
    ApplyThemeToUi();
    ScheduleAmbientTransition();
}

void MainWindow::ApplyBackdropPreferences() {
    ScheduleAmbientTransition();
    RenderCanvasNow();
}

void MainWindow::ScheduleAmbientTransition() {
    const bool ambientOn = canvasBackdropSetting_ == L"ambient" && ambientEnabledSetting_ && allowAmbient(motionProfile_) && renderer_.ambientAvailable();
    if (!ambientOn) {
        if (ambientTimer_) ambientTimer_.Stop();
        ambientAnimating_ = false;
        ambientTopCur_ = RenderColor{ 0, 0, 0, 0 };
        ambientBottomCur_ = RenderColor{ 0, 0, 0, 0 };
        ambientGlowCur_ = RenderColor{ 0, 0, 0, 0 };
        return;
    }
    if (ambientTopCur_.a <= 0.01f) {
        const RenderColor neutral = ToRenderColorWin(palette_.canvas);
        ambientTopCur_ = ambientBottomCur_ = ambientGlowCur_ = neutral;
    }
    ambientTopFrom_ = ambientTopCur_;
    ambientBottomFrom_ = ambientBottomCur_;
    ambientGlowFrom_ = ambientGlowCur_;
    ambientAnimFromMs_ = steadyMs();
    ambientAnimating_ = true;
    ambientSerial_++;
    if (!ambientTimer_) {
        const auto targetTop = renderer_.ambientTop();
        ambientTopCur_ = targetTop;
        ambientBottomCur_ = renderer_.ambientBottom();
        ambientGlowCur_ = renderer_.ambientGlow();
        ambientAnimating_ = false;
        RenderCanvasNow();
        return;
    }
    ambientTimer_.Stop();
    ambientTimer_.Interval(std::chrono::milliseconds(16));
    ambientTimer_.Start();
}

void MainWindow::OnAmbientTick() {
    if (!ambientAnimating_) { if (ambientTimer_) ambientTimer_.Stop(); return; }
    const int total = durationMs(560, motionProfile_);
    const double raw = total <= 1 ? 1.0 : (steadyMs() - ambientAnimFromMs_) / static_cast<double>(total);
    const double t = easeOutCubic(raw);
    ambientTopCur_ = LerpColor(ambientTopFrom_, renderer_.ambientTop(), t);
    ambientBottomCur_ = LerpColor(ambientBottomFrom_, renderer_.ambientBottom(), t);
    ambientGlowCur_ = LerpColor(ambientGlowFrom_, renderer_.ambientGlow(), t);
    RenderCanvasNow();
    if (raw >= 1.0) {
        ambientAnimating_ = false;
        if (ambientTimer_) ambientTimer_.Stop();
    }
}

// ============================================================ 模式、顶部与自动沉浸

void MainWindow::OnSidebarToggleClicked() {
    if (!gridMode_ && !QuickLook()) { SetGridMode(true); return; }
    ToggleSidebar();
}

void MainWindow::OnTopLeftButton() { OnSidebarToggleClicked(); }

void MainWindow::UpdateModeChrome() {
    if (!root_ || !titleBar_ || !chromeLayer_) return;
    const bool quick = QuickLook();
    const bool gallery = gridMode_ && !quick;
    const bool viewer = !gridMode_ && !quick && (!entries_.empty() || !currentDir_.empty() || hasCurrentFrame_ || loadingTarget_ || errorContext_ != ErrorContext::None);
    if (viewer && !viewerModeActive_) {
        viewerModeActive_ = true;
        sidebarWasOpenBeforeViewer_ = sidebarOpen_;
        if (sidebarOpen_) { sidebarOpen_ = false; sidebarAutoCollapsedForViewer_ = true; }
        chromeVisible_ = !(transitionActive_ && transitionOpening_);
        sideNavVisible_ = false;
        if (prevBtn_) { prevBtn_.Opacity(0); prevBtn_.IsHitTestVisible(false); }
        if (nextBtn_) { nextBtn_.Opacity(0); nextBtn_.IsHitTestVisible(false); }
        chromeHover_ = false;
        chromeFocusHold_ = false;
        lastChromeWakeMs_ = steadyMs();
    } else if (!viewer && viewerModeActive_) {
        viewerModeActive_ = false;
        if (sidebarWasOpenBeforeViewer_ && !quick) { sidebarOpen_ = true; }
        sidebarWasOpenBeforeViewer_ = false;
        chromeVisible_ = true;
        chromeHover_ = false;
        chromeFocusHold_ = false;
        CloseZoomMenu();
        if (chromeTimer_) chromeTimer_.Stop();
    }
    if (topLeftPill_) topLeftPill_.Visibility(quick ? Visibility::Collapsed : Visibility::Visible);
    if (galleryActions_) galleryActions_.Visibility(gallery ? Visibility::Visible : Visibility::Collapsed);
    if (sidebarToggleBtn_) {
        if (auto ic = sidebarToggleBtn_.Content().try_as<FontIcon>()) ic.Glyph(viewer ? kGlyphBack : kGlyphHamburger);
        setToolTip(sidebarToggleBtn_, viewer ? L"返回照片墙" : L"显示或隐藏侧栏");
        AutomationProperties::SetHelpText(sidebarToggleBtn_, hstring(viewer ? L"返回照片墙（G）" : L"显示或隐藏侧栏"));
    }
    if (brandMark_) brandMark_.Visibility(viewer || quick ? Visibility::Collapsed : Visibility::Visible);
    if (brandText_) brandText_.Visibility(viewer || quick ? Visibility::Collapsed : Visibility::Visible);
    if (titleDivider_) titleDivider_.Visibility(viewer || quick ? Visibility::Collapsed : Visibility::Visible);
    if (gridCountLabel_) gridCountLabel_.Visibility(gallery ? Visibility::Visible : Visibility::Collapsed);
    if (viewerCenterPill_) viewerCenterPill_.Visibility((viewer && rootWidthDip_ >= 620.0) ? Visibility::Visible : Visibility::Collapsed);
    if (viewerRightPill_) viewerRightPill_.Visibility(viewer ? Visibility::Visible : Visibility::Collapsed);
    const bool chromeMode = viewer || quick;
    chromeLayer_.Visibility(chromeMode ? Visibility::Visible : Visibility::Collapsed);
    if (prevBtn_) {
        prevBtn_.Visibility(quick ? Visibility::Collapsed : Visibility::Visible);
    }
    if (nextBtn_) nextBtn_.Visibility(quick ? Visibility::Collapsed : Visibility::Visible);
    if (bottomBar_) bottomBar_.Visibility(chromeMode ? Visibility::Visible : Visibility::Collapsed);
    if (controlIsland_) controlIsland_.Visibility(viewer ? Visibility::Visible : Visibility::Collapsed);
    if (indexPill_) indexPill_.Visibility((viewer && filmstripModeSetting_ != L"hidden") ? Visibility::Visible : Visibility::Collapsed);
    if (zoomMenu_ && !viewer) CloseZoomMenu();
    if (galleryActions_) {
        // 响应式隐藏（收藏/排序等）由 ApplyResponsiveLayout 控制；这里只控制整组显示。
    }
    if (!chromeMode) {
        chromeLayer_.Opacity(1);
        for (const auto& el : { static_cast<UIElement>(topLeftPill_), static_cast<UIElement>(viewerCenterPill_), static_cast<UIElement>(viewerRightPill_), static_cast<UIElement>(prevBtn_), static_cast<UIElement>(nextBtn_), static_cast<UIElement>(bottomBar_) }) {
            if (el) el.Opacity(1);
        }
        if (chromeBottomShift_) chromeBottomShift_.TranslateY(0);
    }
    UpdateSidebarLayout();
    UpdateFilmstripChrome();
    if (viewer) {
        UpdateChromeState(chromeVisible_, false);
        if (chromeVisible_) ScheduleChromeHide();
    } else if (quick) {
        chromeLayer_.IsHitTestVisible(quickBarShown_);
        if (quickBar_) quickBar_.Visibility(quickBarShown_ ? Visibility::Visible : Visibility::Collapsed);
        if (topLeftPill_) topLeftPill_.IsHitTestVisible(true);
    }
    UpdateViewerCenterInfo();
}

bool MainWindow::ChromeInteractionHold() const {
    if (QuickLook()) {
        return dialogOpen_ || moreMenuOpen_ || chromeHover_ || dragging_ || zoomMenuOpen_;
    }
    return dialogOpen_ || moreMenuOpen_ || zoomMenuOpen_ || zoomSliderRevealed_ || dragging_ || chromeHover_ || chromeFocusHold_;
}

void MainWindow::UpdateChromeState(bool visible, bool animate) {
    if (!chromeLayer_ || gridMode_ || QuickLook()) return;
    chromeVisible_ = visible;
    chromeLayer_.IsHitTestVisible(visible);
    if (topLeftPill_) topLeftPill_.IsHitTestVisible(visible);
    const bool animateNow = animate && !motionProfile_.reduce && motionProfile_.preset != L"speed";
    auto applyNow = [&]() {
        const double op = visible ? 1.0 : 0.0;
        for (const auto& el : { static_cast<UIElement>(topLeftPill_), static_cast<UIElement>(viewerCenterPill_), static_cast<UIElement>(viewerRightPill_), static_cast<UIElement>(bottomBar_) }) {
            if (el) el.Opacity(op);
        }
        const double sideOp = (visible && sideNavVisible_) ? 1.0 : 0.0;
        if (prevBtn_) { prevBtn_.Opacity(sideOp); prevBtn_.IsHitTestVisible(sideOp > 0.5); }
        if (nextBtn_) { nextBtn_.Opacity(sideOp); nextBtn_.IsHitTestVisible(sideOp > 0.5); }
        if (chromeBottomShift_) chromeBottomShift_.TranslateY(visible ? 0.0 : 10.0);
        if (topLeftPill_) topLeftPill_.IsHitTestVisible(visible);
    };
    if (!animateNow) {
        if (chromeStoryboard_) { try { chromeStoryboard_.Stop(); } catch (...) {} }
        applyNow();
        return;
    }
    if (chromeStoryboard_) { try { chromeStoryboard_.Stop(); } catch (...) {} }
    Storyboard sb;
    const int baseMs = durationMs(200, motionProfile_);
    const double to = visible ? 1.0 : 0.0;
    // 错峰：左右翻页先退/后进，胶片与岛屿次之，顶部信息最后。
    const double sideTo = (visible && sideNavVisible_) ? 1.0 : 0.0;
    AddOpacityAnim(sb, prevBtn_, sideTo, baseMs, visible ? 20 : 0);
    AddOpacityAnim(sb, nextBtn_, sideTo, baseMs, visible ? 20 : 0);
    if (prevBtn_) prevBtn_.IsHitTestVisible(sideTo > 0.5);
    if (nextBtn_) nextBtn_.IsHitTestVisible(sideTo > 0.5);
    AddOpacityAnim(sb, bottomBar_, to, baseMs, visible ? 8 : 12);
    AddOpacityAnim(sb, topLeftPill_, to, baseMs, visible ? 28 : 30);
    AddOpacityAnim(sb, viewerCenterPill_, to, baseMs, visible ? 32 : 36);
    AddOpacityAnim(sb, viewerRightPill_, to, baseMs, visible ? 32 : 36);
    if (chromeBottomShift_) {
        auto shift = MakeAnim(visible ? 0.0 : 10.0, baseMs);
        Storyboard::SetTarget(shift, chromeBottomShift_);
        Storyboard::SetTargetProperty(shift, L"TranslateY");
        sb.Children().Append(shift);
    }
    chromeStoryboard_ = sb;
    try { sb.Begin(); } catch (...) { applyNow(); }
}

void MainWindow::UpdateSideNav(bool show, bool animate) {
    const bool viewer = !gridMode_ && !QuickLook() && !transitionActive_;
    const bool want = show && viewer;
    if (sideNavVisible_ == want && !animate) return;
    sideNavVisible_ = want;
    if (!prevBtn_ || !nextBtn_) return;
    const double target = (want && chromeVisible_) ? 1.0 : 0.0;
    if (sideNavStoryboard_) { try { sideNavStoryboard_.Stop(); } catch (...) {} sideNavStoryboard_ = nullptr; }
    prevBtn_.IsHitTestVisible(target > 0.5);
    nextBtn_.IsHitTestVisible(target > 0.5);
    if (!animate || motionProfile_.reduce || motionProfile_.preset == L"speed") {
        prevBtn_.Opacity(target); nextBtn_.Opacity(target);
        return;
    }
    Storyboard sb;
    const int ms = durationMs(160, motionProfile_);
    auto a1 = MakeAnim(target, ms); Storyboard::SetTarget(a1, prevBtn_); Storyboard::SetTargetProperty(a1, L"Opacity"); sb.Children().Append(a1);
    auto a2 = MakeAnim(target, ms); Storyboard::SetTarget(a2, nextBtn_); Storyboard::SetTargetProperty(a2, L"Opacity"); sb.Children().Append(a2);
    sideNavStoryboard_ = sb;
    try { sb.Begin(); } catch (...) { prevBtn_.Opacity(target); nextBtn_.Opacity(target); }
}

void MainWindow::WakeChrome(bool force) {
    if (gridMode_) return;
    if (QuickLook()) { if (!transitionActive_) ShowQuickBar(false); return; }
    if (transitionActive_) return;
    const bool wasVisible = chromeVisible_;
    chromeVisible_ = true;
    lastChromeWakeMs_ = steadyMs();
    if (lastInputWasKeyboard_) UpdateSideNav(true, true);
    if (!wasVisible || force) UpdateChromeState(true, true);
    if (ChromeInteractionHold()) {
        if (chromeTimer_) chromeTimer_.Stop();
    } else {
        ScheduleChromeHide();
    }
}

void MainWindow::ScheduleChromeHide() {
    if (!chromeTimer_ || QuickLook() || gridMode_) return;
    chromeTimer_.Stop();
    if (autoHideSeconds_ <= 0) return;
    if (ChromeInteractionHold()) return;
    chromeTimer_.Interval(std::chrono::milliseconds(autoHideSeconds_ * 1000));
    chromeTimer_.Start();
}

void MainWindow::OnChromeIdle() {
    if (QuickLook() || gridMode_ || !chromeVisible_) return;
    if (ChromeInteractionHold()) { if (chromeTimer_) { chromeTimer_.Interval(std::chrono::milliseconds(1200)); chromeTimer_.Start(); } return; }
    chromeVisible_ = false;
    UpdateChromeState(false, true);
}

void MainWindow::UpdateChromeHoverState() {
    if (ChromeInteractionHold()) { if (chromeTimer_) chromeTimer_.Stop(); }
    else if (!gridMode_ && (chromeVisible_ || QuickLook())) ScheduleChromeHide();
}

void MainWindow::NoteChromeFocus() {
    auto weak = get_weak();
    dispatcher_.TryEnqueue([weak]() {
        auto self = weak.get();
        if (!self || self->closed_ || !self->root_) return;
        bool hold = false;
        try {
            if (auto xr = self->root_.XamlRoot()) {
                const auto focused = FocusManager::GetFocusedElement(xr);
                if (focused) {
                    bool keyboardish = self->lastInputWasKeyboard_;
                    if (auto ctrl = focused.try_as<Control>()) {
                        if (ctrl.FocusState() == FocusState::Pointer) keyboardish = false;
                    }
                    if (keyboardish) {
                        auto dep = focused.try_as<DependencyObject>();
                        hold = IsDescendantOf(dep, self->chromeLayer_) || IsDescendantOf(dep, self->topLeftPill_);
                    }
                }
            }
        } catch (...) {}
        self->chromeFocusHold_ = hold && !self->gridMode_ && !self->QuickLook();
        if (self->chromeFocusHold_) { if (self->chromeTimer_) self->chromeTimer_.Stop(); }
        else if (!self->gridMode_ && !self->QuickLook() && self->chromeVisible_) self->ScheduleChromeHide();
    });
}

void MainWindow::HandleViewerPointerMove(double x, double y) {
    const double dx = x - lastViewerPointerX_;
    const double dy = y - lastViewerPointerY_;
    const bool moved = std::abs(dx) + std::abs(dy) > 5.0;
    if (lastViewerPointerX_ < -9000.0) {
        lastViewerPointerX_ = x; lastViewerPointerY_ = y;
        return;
    }
    lastViewerPointerX_ = x; lastViewerPointerY_ = y;
    if (!moved) return;
    lastInputWasKeyboard_ = false;
    if (QuickLook()) { ShowQuickBar(false); return; }
    if (gridMode_) return;
    const bool nearEdge = (x < 120.0 || x > rootWidthDip_ - 120.0);
    if (nearEdge != sideNavVisible_) UpdateSideNav(nearEdge, true);
    viewerBottomHover_ = (y > rootHeightDip_ - 150.0) && (y <= rootHeightDip_ + 1.0);
    if (filmstripModeSetting_ == L"auto" || viewerBottomHover_) UpdateFilmstripChrome();
    WakeChrome(false);
}

// ============================================================ 网格样式 / 胶片带 / 快看进入图库

void MainWindow::SetGridViewStyle(int style, bool persist) {
    GridStyle st = GridStyle::Immersive;
    const wchar_t* setting = L"immersive";
    if (style == 1) { st = GridStyle::Aspect; setting = L"aspect"; }
    else if (style == 2) { st = GridStyle::File; setting = L"file"; }
    gridStyleSetting_ = setting;
    grid_.setStyle(st);
    grid_.setShowFilenames(showFilenamesSetting_ || st == GridStyle::File);
    if (persist) SaveFluidString("fluid.gridStyle", gridStyleSetting_);
    UpdateModeButtons();
    if (gridMode_ && gridHost_) {
        grid_.relayout();
    }
}

void MainWindow::ShowGridStyleMenu() {
    if (!galleryStyleBtn_) return;
    MenuFlyout flyout;
    struct Option { const wchar_t* label; const wchar_t* hint; int style; };
    const Option opts[] = {
        { L"沉浸网格", L"等尺寸裁切 · 照片成为内容", 0 },
        { L"原始比例", L"保留宽高比 · 按行自然排列", 1 },
        { L"文件模式", L"完整缩略图 · 文件名与信息", 2 },
    };
    const int cur = gridStyleSetting_ == L"aspect" ? 1 : (gridStyleSetting_ == L"file" ? 2 : 0);
    for (const auto& o : opts) {
        auto item = makeMenuItem(o.label);
        if (o.style == cur) item.Icon(makeGlyphIcon(L"\uE73E", 14, L"fg:accent"));
        item.Click([this, style = o.style](auto&&, auto&&) { SetGridViewStyle(style, true); });
        flyout.Items().Append(item);
    }
    flyout.ShowAt(galleryStyleBtn_);
}

void MainWindow::ToggleFilmstrip() {
    if (gridMode_) return;
    if (QuickLook()) {
        filmstripQuickForced_ = !filmstripQuickForced_;
        if (!quickBarShown_) ShowQuickBar(false);
        else UpdateFilmstripChrome();
        ShowQuickBar(false);
        return;
    }
    if (filmstripModeSetting_ == L"hidden") filmstripTempShown_ = !filmstripTempShown_;
    else filmstripOn_ = !filmstripOn_;
    UpdateFilmstripChrome();
    if (!filmstripOn_ && filmstripModeSetting_ != L"hidden") {
        // 胶片带关闭时保留底部工具条，仅让胶片带淡出；再次按 B 恢复。
        ShowToast(L"胶片带已隐藏 · 按 B 可恢复");
    }
}

void MainWindow::UpdateFilmstripChrome() {
    if (!stripHost_) return;
    const bool quick = QuickLook();
    const bool viewer = !gridMode_ && !quick;
    bool show = false;
    if (viewer) {
        show = (filmstripModeSetting_ == L"hidden" ? filmstripTempShown_ : filmstripOn_) && entriesComplete_ && !entries_.empty();
        if (filmstripModeSetting_ == L"auto" && !viewerBottomHover_) show = filmstripOn_;
    } else if (quick) {
        show = quickBarShown_ && filmstripQuickForced_ && !entries_.empty();
    }
    stripHost_.Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    if (stripHost_ && show) {
        if (stripScale_ && stripHost_.Width() > 0) {
            const double sc = filmstripSizeSetting_ == L"small" ? 0.88 : (filmstripSizeSetting_ == L"large" ? 1.12 : 1.0);
            stripScale_.CenterX(stripHost_.Width() * 0.5); stripScale_.CenterY(stripHost_.Height());
        }
    }
    strip_.setActive(show);
    if (show) strip_.relayout();
    if (indexPill_) indexPill_.Visibility((viewer && show) ? Visibility::Visible : Visibility::Collapsed);
}

void MainWindow::EnterGalleryFromQuickLook() {
    if (!QuickLook()) return;
    NoteUserActivity();
    quickAsBrowser_ = true;
    if (quickBar_) { quickBar_.Visibility(Visibility::Collapsed); quickBar_.Opacity(0); }
    quickBarShown_ = false;
    filmstripQuickForced_ = false;
    if (quickBarTimer_) quickBarTimer_.Stop();
    if (viewerModeActive_) { viewerModeActive_ = false; }
    if (sidebarWasOpenBeforeViewer_) { sidebarOpen_ = true; sidebarWasOpenBeforeViewer_ = false; }
    else { sidebarOpen_ = true; }
    CloseZoomMenu();
    gridMode_ = true;
    if (selectedIndex_ < 0 && !entries_.empty()) selectedIndex_ = 0;
    gridFocus_ = selectedIndex_ >= 0 ? selectedIndex_ : (entries_.empty() ? -1 : 0);
    ResetAnimationState();
    RefreshListWidgets();
    EnsureFolderVisit();
    RefreshSidebarData();
    ApplyResponsiveLayout(rootWidthDip_);
    UpdateAllUi();
    UpdateModeChrome();
    auto weak = get_weak();
    dispatcher_.TryEnqueue([weak]() {
        auto self = weak.get();
        if (!self) return;
        self->grid_.relayout();
        self->grid_.setCurrent(self->gridFocus_, true);
        self->grid_.focusCurrent(true);
    });
    NextOperationMs();
    SaveProgressNow();
}

// ============================================================ 智能控制岛与倍率 HUD

void MainWindow::AnimateZoomSlider(bool reveal) {
    if (!zoomSlider_ || !zoomSliderHost_ || !fitBtn_) return;
    if (zoomSliderRevealed_ == reveal) return;
    zoomSliderRevealed_ = reveal;
    if (zoomSliderStoryboard_) { try { zoomSliderStoryboard_.Stop(); } catch (...) {} }
    const double targetW = reveal ? 124.0 : 0.0;
    if (motionProfile_.reduce || motionProfile_.preset == L"speed") {
        zoomSlider_.Visibility(reveal ? Visibility::Visible : Visibility::Collapsed);
        zoomSlider_.Width(targetW);
        zoomSlider_.Opacity(reveal ? 1.0 : 0.0);
        fitBtn_.Visibility(reveal ? Visibility::Collapsed : Visibility::Visible);
        if (!reveal) UpdateFilmstripChrome();
        return;
    }
    if (reveal) {
        zoomSlider_.Visibility(Visibility::Visible);
        fitBtn_.Visibility(Visibility::Collapsed);
    }
    Storyboard sb;
    const int ms = durationMs(190, motionProfile_);
    auto widthAnim = MakeAnim(targetW, ms);
    widthAnim.EnableDependentAnimation(true);
    Storyboard::SetTarget(widthAnim, zoomSlider_);
    Storyboard::SetTargetProperty(widthAnim, L"Width");
    sb.Children().Append(widthAnim);
    auto opAnim = MakeAnim(reveal ? 1.0 : 0.0, ms);
    Storyboard::SetTarget(opAnim, zoomSlider_);
    Storyboard::SetTargetProperty(opAnim, L"Opacity");
    sb.Children().Append(opAnim);
    zoomSliderStoryboard_ = sb;
    auto weak = get_weak();
    sb.Completed([weak, reveal](auto&&, auto&&) {
        auto self = weak.get();
        if (!self) return;
        if (!reveal && !self->zoomSliderRevealed_) {
            self->zoomSlider_.Visibility(Visibility::Collapsed);
            self->zoomSlider_.Width(0);
            self->zoomSlider_.Opacity(0);
            if (self->fitBtn_) self->fitBtn_.Visibility(Visibility::Visible);
        }
    });
    try { sb.Begin(); } catch (...) {}
}

void MainWindow::OpenZoomMenu() {
    if (!zoomMenu_) return;
    if (zoomMenuOpen_) return;
    zoomMenuOpen_ = true;
    if (chromeTimer_) chromeTimer_.Stop();
    zoomMenu_.Visibility(Visibility::Visible);
    zoomMenu_.Opacity(0);
    if (zoomMenuTransform_) { zoomMenuTransform_.TranslateY(8); zoomMenuTransform_.ScaleX(0.96); zoomMenuTransform_.ScaleY(0.96); }
    if (zoomMenuTransform_) { zoomMenuTransform_.CenterX(118); zoomMenuTransform_.CenterY(150); }
    if (zoomMenuStoryboard_) { try { zoomMenuStoryboard_.Stop(); } catch (...) {} }
    Storyboard sb;
    const int ms = durationMs(170, motionProfile_);
    auto op = MakeAnim(1.0, ms); Storyboard::SetTarget(op, zoomMenu_); Storyboard::SetTargetProperty(op, L"Opacity"); sb.Children().Append(op);
    if (zoomMenuTransform_) {
        auto ty = MakeAnim(0.0, ms); Storyboard::SetTarget(ty, zoomMenuTransform_); Storyboard::SetTargetProperty(ty, L"TranslateY"); sb.Children().Append(ty);
        auto sx = MakeAnim(1.0, ms); Storyboard::SetTarget(sx, zoomMenuTransform_); Storyboard::SetTargetProperty(sx, L"ScaleX"); sb.Children().Append(sx);
        auto sy = MakeAnim(1.0, ms); Storyboard::SetTarget(sy, zoomMenuTransform_); Storyboard::SetTargetProperty(sy, L"ScaleY"); sb.Children().Append(sy);
    }
    zoomMenuStoryboard_ = sb;
    try { sb.Begin(); } catch (...) { zoomMenu_.Opacity(1); }
}

void MainWindow::CloseZoomMenu() {
    if (!zoomMenu_ || !zoomMenuOpen_) return;
    zoomMenuOpen_ = false;
    if (zoomMenuCustomRow_) zoomMenuCustomRow_.Visibility(Visibility::Collapsed);
    if (zoomMenuStoryboard_) { try { zoomMenuStoryboard_.Stop(); } catch (...) {} }
    if (motionProfile_.reduce || motionProfile_.preset == L"speed") { zoomMenu_.Visibility(Visibility::Collapsed); zoomMenu_.Opacity(0); }
    else {
        Storyboard sb;
        auto op = MakeAnim(0.0, 130); Storyboard::SetTarget(op, zoomMenu_); Storyboard::SetTargetProperty(op, L"Opacity"); sb.Children().Append(op);
        zoomMenuStoryboard_ = sb;
        auto weak = get_weak();
        sb.Completed([weak](auto&&, auto&&) { auto self = weak.get(); if (self && !self->zoomMenuOpen_ && self->zoomMenu_) { self->zoomMenu_.Visibility(Visibility::Collapsed); } });
        try { sb.Begin(); } catch (...) { zoomMenu_.Visibility(Visibility::Collapsed); }
    }
    if (!gridMode_ && !QuickLook()) ScheduleChromeHide();
}

void MainWindow::ApplyZoomPreset(double scale, bool fit) {
    CloseZoomMenu();
    if (!CanInteractWithFrame() || !viewport_.hasImage()) return;
    NoteUserActivity();
    if (fit) { ResetFit(); ShowZoomHud(); return; }
    double px = 0, py = 0; CenterPhysical(px, py);
    AnimateZoomTo(scale, px, py, false);
    ShowZoomHud();
}

void MainWindow::ApplyCustomZoom() {
    if (!zoomCustomBox_) return;
    std::wstring s(zoomCustomBox_.Text().c_str());
    s.erase(std::remove_if(s.begin(), s.end(), [](wchar_t c) { return c == L'%' || c == L' ' || c == L'\t'; }), s.end());
    wchar_t* end = nullptr;
    const double pct = std::wcstod(s.c_str(), &end);
    if (s.empty() || end == s.c_str() || !std::isfinite(pct) || pct < 10.0 || pct > 800.0) {
        ShowToast(L"请输入 10%–800% 之间的倍率");
        return;
    }
    zoomCustomBox_.Text(L"");
    ApplyZoomPreset(pct / 100.0, false);
}

void MainWindow::OnZoomSliderChanged(double value) {
    if (!CanInteractWithFrame() || !viewport_.hasImage()) return;
    const double target = std::clamp(value, 0.10, 8.0);
    double px = 0, py = 0; CenterPhysical(px, py);
    NoteUserActivity();
    StopZoomAnimation();
    ZoomTo(target, px, py);
    ShowZoomHud();
}

void MainWindow::UpdateZoomControls(double scale) {
    if (!zoomSlider_) return;
    zoomHudBaseScale_ = scale;
    if (scale <= 0.0) return;
    const double pct = std::clamp(scale * 100.0, 10.0, 800.0);
    zoomSlider_.Maximum(std::max(800.0, pct));
    if (std::abs(zoomSlider_.Value() - pct) > 0.5) zoomSlider_.Value(pct);
}

void MainWindow::ShowZoomHud() {
    if (!zoomHudPill_ || !zoomHudText_ || gridMode_) return;
    if (zoomHudPill_.Visibility() == Visibility::Collapsed || zoomHudPill_.Opacity() < 0.01) {
        zoomHudText_.Text(hstring(PercentText(viewport_.hasImage() ? viewport_.scale() : 0.0)));
        zoomHudPill_.Visibility(Visibility::Visible);
        try {
            zoomHudPill_.Opacity(0);
            Storyboard sb;
            auto op = MakeAnim(1.0, durationMs(120, motionProfile_)); Storyboard::SetTarget(op, zoomHudPill_); Storyboard::SetTargetProperty(op, L"Opacity"); sb.Children().Append(op);
            zoomHudStoryboard_ = sb;
            sb.Begin();
        } catch (...) { zoomHudPill_.Opacity(1); }
    } else {
        zoomHudText_.Text(hstring(PercentText(viewport_.hasImage() ? viewport_.scale() : 0.0)));
        zoomHudPill_.Opacity(1);
    }
    zoomHudSerial_++;
    // DispatcherQueueTimer 的 Stop→改 Interval→Start 在部分 Windows App SDK 版本上保留旧到期时间，
    // 这里每次重新创建一个一次性 800ms 定时器，保证“停止缩放约 800ms 后淡出”的时序稳定。
    if (zoomHudTimer_) zoomHudTimer_.Stop();
    zoomHudTimer_ = dispatcher_.CreateTimer();
    zoomHudTimer_.Interval(std::chrono::milliseconds(800));
    zoomHudTimer_.IsRepeating(false);
    zoomHudTimer_.Tick([this](auto&&, auto&&) { HideZoomHud(); });
    zoomHudTimer_.Start();
}

void MainWindow::HideZoomHud() {
    if (!zoomHudPill_ || zoomHudPill_.Visibility() != Visibility::Visible) return;
    const int serial = zoomHudSerial_;
    if (motionProfile_.reduce) { zoomHudPill_.Opacity(0); zoomHudPill_.Visibility(Visibility::Collapsed); return; }
    Storyboard sb;
    auto op = MakeAnim(0.0, durationMs(180, motionProfile_)); Storyboard::SetTarget(op, zoomHudPill_); Storyboard::SetTargetProperty(op, L"Opacity"); sb.Children().Append(op);
    zoomHudStoryboard_ = sb;
    sb.Completed([this, serial](auto&&, auto&&) {
        if (zoomHudSerial_ == serial && zoomHudPill_) { zoomHudPill_.Visibility(Visibility::Collapsed); zoomHudPill_.Opacity(0); }
    });
    try { sb.Begin(); } catch (...) { zoomHudPill_.Opacity(0); zoomHudPill_.Visibility(Visibility::Collapsed); }
}

void MainWindow::StopZoomAnimation() {
    if (zoomAnimTimer_) zoomAnimTimer_.Stop();
    zoomAnimating_ = false;
}

void MainWindow::AnimateZoomTo(double targetScale, double px, double py, bool fitAtEnd) {
    if (!CanInteractWithFrame() || !viewport_.hasImage()) return;
    StopZoomAnimation();
    if (!allowOpenTransition(motionProfile_) || !zoomAnimTimer_) {
        if (fitAtEnd) ResetFit(); else ZoomTo(targetScale, px, py);
        return;
    }
    const double from = viewport_.scale();
    const auto limits = shijing::zoomLimits(viewport_.fitFactor());
    const double to = fitAtEnd ? viewport_.fitFactor() : std::clamp(targetScale, limits.minScale, limits.maxScale);
    if (std::abs(to - from) < 1e-4) { if (fitAtEnd) ResetFit(); else ZoomTo(to, px, py); return; }
    zoomAnimating_ = true;
    zoomAnimFromMs_ = steadyMs();
    zoomAnimFromScale_ = from;
    zoomAnimToScale_ = to;
    zoomAnimPx_ = px;
    zoomAnimPy_ = py;
    zoomAnimFitAtEnd_ = fitAtEnd;
    if (detailFailed_) detailFailed_ = false;
    zoomAnimTimer_.Interval(std::chrono::milliseconds(15));
    zoomAnimTimer_.Start();
}

void MainWindow::OnZoomAnimTick() {
    if (!zoomAnimating_) { if (zoomAnimTimer_) zoomAnimTimer_.Stop(); return; }
    const int total = std::max(1, durationMs(230, motionProfile_));
    const double raw = (steadyMs() - zoomAnimFromMs_) / static_cast<double>(total);
    const double t = easeOutCubic(raw);
    const double scale = zoomAnimFromScale_ + (zoomAnimToScale_ - zoomAnimFromScale_) * t;
    viewport_.zoomTo(scale, zoomAnimPx_, zoomAnimPy_);
    RenderCanvasNow();
    UpdateZoomUi();
    UpdateLoadingChip();
    EnsureDetailIfNeeded();
    if (raw >= 1.0) {
        zoomAnimating_ = false;
        if (zoomAnimTimer_) zoomAnimTimer_.Stop();
        if (zoomAnimFitAtEnd_) {
            viewport_.fit();
        } else {
            viewport_.zoomTo(zoomAnimToScale_, zoomAnimPx_, zoomAnimPy_);
            if (std::abs(viewport_.scale() - 1.0) < 0.004) viewport_.snapAt100();
        }
        RenderCanvasNow();
        UpdateZoomUi();
        UpdateLoadingChip();
        UpdateInfoPanel();
        EnsureDetailIfNeeded();
    }
}
