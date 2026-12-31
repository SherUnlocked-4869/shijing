#include "pch.h"
#include "Ui/Theme.h"

#include <string>
#include <vector>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Documents;

namespace shijing::ui {

Color argb(std::uint32_t v) {
    Color c{};
    c.A = static_cast<std::uint8_t>((v >> 24) & 0xFF);
    c.R = static_cast<std::uint8_t>((v >> 16) & 0xFF);
    c.G = static_cast<std::uint8_t>((v >> 8) & 0xFF);
    c.B = static_cast<std::uint8_t>(v & 0xFF);
    return c;
}

Color withAlpha(Color c, std::uint8_t alpha) { c.A = alpha; return c; }

SolidColorBrush makeBrush(Color c) { return SolidColorBrush(c); }

Palette lightPalette() {
    Palette p{};
    p.page = argb(0xFFF5F5F7);
    p.sidebar = argb(0xFFF5F5F7);
    p.toolbar = argb(0xFFF5F5F7);
    p.canvas = argb(0xFFEEEEF0);
    p.card = argb(0xFFFFFFFF);
    p.cardGlass = argb(0xF2FFFFFF);
    p.primary = argb(0xFF1D1D1F);
    p.secondary = argb(0xFF6E6E73);
    p.muted = argb(0xFF86868B);
    p.accent = argb(0xFF007AFF);
    p.onAccent = argb(0xFFFFFFFF);
    p.selected = argb(0xFFE6F0FF);
    p.hover = argb(0x0F000000);
    p.border = argb(0x141D1D1F);
    p.subtle = argb(0xFFF0F0F2);
    p.danger = argb(0xFFD70015);
    p.dangerSoft = argb(0xFFFDECEC);
    p.chip = argb(0xE6FFFFFF);
    p.scrim = argb(0x66101012);
    p.input = argb(0xFFFFFFFF);
    p.checkerA = argb(0xFFFFFFFF);
    p.checkerB = argb(0xFFDADAE0);
    p.shadow = argb(0x26000000);
    p.white = argb(0xFFFFFFFF);
    p.black = argb(0xFF000000);
    p.glassStroke = argb(0xCCFFFFFF);
    p.glassHover = argb(0x14000000);
    p.accentSoft = argb(0x1F007AFF);
    p.shadowSoft = argb(0x14000000);
    p.glassEnabled = true;
    return p;
}

Palette darkPalette() {
    Palette p{};
    p.page = argb(0xFF161618);
    p.sidebar = argb(0xFF161618);
    p.toolbar = argb(0xFF161618);
    p.canvas = argb(0xFF101012);
    p.card = argb(0xFF2C2C2E);
    p.cardGlass = argb(0xF22C2C2E);
    p.primary = argb(0xFFF5F5F7);
    p.secondary = argb(0xFFA1A1A6);
    p.muted = argb(0xFF86868B);
    p.accent = argb(0xFF0A84FF);
    p.onAccent = argb(0xFFFFFFFF);
    p.selected = argb(0xFF1D3553);
    p.hover = argb(0x1AFFFFFF);
    p.border = argb(0x1AFFFFFF);
    p.subtle = argb(0xFF242426);
    p.danger = argb(0xFFFF453A);
    p.dangerSoft = argb(0xFF3A2224);
    p.chip = argb(0xF21F1F22);
    p.scrim = argb(0x99000000);
    p.input = argb(0xFF1C1C1E);
    p.checkerA = argb(0xFF2B2B2F);
    p.checkerB = argb(0xFF1E1E21);
    p.shadow = argb(0x66000000);
    p.white = argb(0xFFFFFFFF);
    p.black = argb(0xFF000000);
    p.glassStroke = argb(0x33FFFFFF);
    p.glassHover = argb(0x1AFFFFFF);
    p.accentSoft = argb(0x260A84FF);
    p.shadowSoft = argb(0x40000000);
    p.glassEnabled = true;
    return p;
}

Palette paletteFor(bool dark) { return dark ? darkPalette() : lightPalette(); }

Palette highContrastPalette(bool useSystemColors) {
    Palette p{};
    auto sys = [](int index) {
        const COLORREF r = GetSysColor(index);
        Color c{};
        c.A = 255;
        c.R = GetRValue(r);
        c.G = GetGValue(r);
        c.B = GetBValue(r);
        return c;
    };
    Color window = argb(0xFF000000);
    Color windowText = argb(0xFFFFFFFF);
    Color highlight = argb(0xFFFFFF00);
    Color highlightText = argb(0xFF000000);
    Color grayText = argb(0xFFC8C8C8);
    if (useSystemColors) {
        window = sys(COLOR_WINDOW);
        windowText = sys(COLOR_WINDOWTEXT);
        highlight = sys(COLOR_HIGHLIGHT);
        highlightText = sys(COLOR_HIGHLIGHTTEXT);
        grayText = sys(COLOR_GRAYTEXT);
    }
    p.page = window;
    p.sidebar = window;
    p.toolbar = window;
    p.canvas = window;
    p.card = window;
    p.cardGlass = window;
    p.primary = windowText;
    p.secondary = windowText;
    p.muted = grayText;
    p.accent = highlight;
    p.onAccent = highlightText;
    // 选中态保持窗口底色，用高亮色文字/描边标识，避免高对比主题下高亮底与高亮字同色而不可读。
    p.selected = window;
    p.hover = window;
    p.border = windowText;
    p.subtle = window;
    p.danger = windowText;
    p.dangerSoft = window;
    p.chip = window;
    p.scrim = withAlpha(argb(0xFF000000), 0xCC);
    p.input = window;
    p.checkerA = window;
    p.checkerB = windowText;
    p.shadow = argb(0xFF000000);
    p.white = windowText;
    p.black = window;
    p.glassStroke = windowText;
    p.glassHover = window;
    p.accentSoft = window;
    p.shadowSoft = window;
    p.glassEnabled = false;
    return p;
}

Brush makeGlassBrush(const Palette& p, int tier) {
    if (!p.glassEnabled) {
        // 系统关闭透明效果 / 高对比度 / 极速预设：降级为实体面板，保证对比度与可读性。
        return SolidColorBrush(tier >= 2 ? p.card : p.cardGlass);
    }
    try {
        AcrylicBrush a;
        a.TintColor(tier >= 2 ? p.card : p.card);
        a.TintOpacity(tier >= 2 ? 0.78 : 0.62);
        a.FallbackColor(tier >= 2 ? p.card : withAlpha(p.card, 0xEB));
        a.AlwaysUseFallback(false);
        return a;
    } catch (...) {
        return SolidColorBrush(withAlpha(p.card, 0xEF));
    }
}

namespace {
Color colorForToken(const std::wstring& token, const Palette& p) {
    if (token == L"page") return p.page;
    if (token == L"sidebar") return p.sidebar;
    if (token == L"toolbar") return p.toolbar;
    if (token == L"canvas") return p.canvas;
    if (token == L"card") return p.card;
    if (token == L"glass") return p.cardGlass;
    if (token == L"primary") return p.primary;
    if (token == L"secondary") return p.secondary;
    if (token == L"muted") return p.muted;
    if (token == L"accent") return p.accent;
    if (token == L"onaccent") return p.onAccent;
    if (token == L"selected") return p.selected;
    if (token == L"hover") return p.hover;
    if (token == L"border") return p.border;
    if (token == L"subtle") return p.subtle;
    if (token == L"danger") return p.danger;
    if (token == L"dangersoft") return p.dangerSoft;
    if (token == L"chip") return p.chip;
    if (token == L"scrim") return p.scrim;
    if (token == L"input") return p.input;
    if (token == L"shadow") return p.shadow;
    if (token == L"white") return p.white;
    if (token == L"black") return p.black;
    if (token == L"transparent") return withAlpha(p.primary, 0);
    if (token == L"glassstroke") return p.glassStroke;
    if (token == L"glasshover") return p.glassHover;
    if (token == L"accentsoft") return p.accentSoft;
    if (token == L"shadows oft") return p.shadowSoft;
    if (token == L"shadowsoft") return p.shadowSoft;
    return p.primary;
}

std::vector<std::wstring> splitRole(const std::wstring& role) {
    std::vector<std::wstring> out;
    std::size_t start = 0;
    while (start <= role.size()) {
        const auto pos = role.find(L'|', start);
        out.push_back(role.substr(start, pos == std::wstring::npos ? std::wstring::npos : pos - start));
        if (pos == std::wstring::npos) break;
        start = pos + 1;
    }
    return out;
}
} // namespace

void setRole(const DependencyObject& element, const wchar_t* role) {
    if (auto fe = element.try_as<FrameworkElement>()) {
        fe.Tag(box_value(hstring(role)));
    }
}

void applyRoleToElement(const DependencyObject& element, const std::wstring& role, const Palette& p) {
    if (role.empty()) return;
    for (const auto& part : splitRole(role)) {
        const auto colon = part.find(L':');
        if (colon == std::wstring::npos) continue;
        const std::wstring kind = part.substr(0, colon);
        const std::wstring token = part.substr(colon + 1);
        winrt::Windows::UI::Color c = colorForToken(token, p);
        if (kind == L"bg") {
            winrt::Microsoft::UI::Xaml::Media::Brush brush = nullptr;
            if (token == L"glass" || token == L"glasslight") brush = makeGlassBrush(p, 0);
            else if (token == L"glasssoft") brush = makeGlassBrush(p, 1);
            else if (token == L"glasssolid") brush = makeGlassBrush(p, 2);
            else brush = makeBrush(c);
            if (auto panel = element.try_as<Panel>()) panel.Background(brush);
            else if (auto border = element.try_as<Border>()) border.Background(brush);
            else if (auto control = element.try_as<Control>()) control.Background(brush);
        } else if (kind == L"fg") {
            auto brush = makeBrush(c);
            if (auto tb = element.try_as<TextBlock>()) tb.Foreground(brush);
            else if (auto fi = element.try_as<FontIcon>()) fi.Foreground(brush);
            else if (auto control = element.try_as<Control>()) control.Foreground(brush);
            else if (auto rich = element.try_as<RichTextBlock>()) rich.Foreground(brush);
        } else if (kind == L"bd") {
            auto brush = makeBrush(c);
            if (auto border = element.try_as<Border>()) border.BorderBrush(brush);
            else if (auto control = element.try_as<Control>()) control.BorderBrush(brush);
        }
    }
}

void applyThemeToTree(const DependencyObject& root, const Palette& palette) {
    if (!root) return;
    if (auto fe = root.try_as<FrameworkElement>()) {
        if (auto tag = fe.Tag()) {
            if (auto s = tag.try_as<hstring>()) {
                applyRoleToElement(root, std::wstring(s->c_str()), palette);
            }
        }
    }
    const int count = VisualTreeHelper::GetChildrenCount(root);
    for (int i = 0; i < count; ++i) {
        applyThemeToTree(VisualTreeHelper::GetChild(root, i), palette);
    }
}

} // namespace shijing::ui
