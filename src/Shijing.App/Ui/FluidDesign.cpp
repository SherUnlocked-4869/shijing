#include "pch.h"
#include "Ui/FluidDesign.h"
#include "Ui/Ui.h"

#include <algorithm>
#include <cwctype>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Documents;
using namespace winrt::Microsoft::UI::Xaml::Automation;
using namespace winrt::Windows::UI::Text;

namespace shijing::ui::fluid {

MotionProfile makeMotionProfile(const std::wstring& preset, bool reduceMotion) {
    MotionProfile p;
    p.preset = (preset == L"fluid" || preset == L"speed") ? preset : L"balanced";
    p.reduce = reduceMotion;
    return p;
}

int durationMs(int baseMs, const MotionProfile& profile) {
    if (profile.reduce) return baseMs <= 90 ? 0 : 60;
    if (profile.preset == L"speed") return std::max(40, static_cast<int>(baseMs * 0.55));
    if (profile.preset == L"fluid") return std::max(60, static_cast<int>(baseMs * 1.08));
    return baseMs;
}

bool allowOpenTransition(const MotionProfile& p) { return !p.reduce && p.preset != L"speed"; }
bool allowFlipTransition(const MotionProfile& p) { return !p.reduce && p.preset != L"speed"; }
bool allowFilmstripWave(const MotionProfile& p) { return !p.reduce && p.preset != L"speed"; }
bool allowAmbient(const MotionProfile& p) { return !p.reduce && p.preset != L"speed"; }
bool allowRichGlass(const MotionProfile& p) { return !p.reduce && p.preset != L"speed"; }

std::wstring motionPresetName(const std::wstring& preset) {
    if (preset == L"fluid") return L"灵动";
    if (preset == L"speed") return L"极速";
    return L"均衡";
}

std::wstring motionPresetDescription(const std::wstring& preset) {
    if (preset == L"fluid") return L"完整照片展开、完整翻图动画、完整磁吸胶片带与智能环境光，细腻弹性反馈。";
    if (preset == L"speed") return L"极短淡入或直接切换，关闭复杂翻图、胶片带波浪与环境光，优先响应速度。";
    return L"完整照片展开、轻量翻图位移、轻量胶片带放大与标准玻璃效果，均衡流畅。";
}

Border makeGlassPanel(const Palette& palette, int tier, double radius) {
    Border b;
    b.CornerRadius(CornerRadius{ radius, radius, radius, radius });
    b.BorderThickness(Thickness{ 1.0, 1.0, 1.0, 1.0 });
    b.BorderBrush(makeBrush(palette.glassStroke));
    b.Background(tier >= 2 ? static_cast<Brush>(makeBrush(palette.card)) : makeGlassBrush(palette, tier));
    return b;
}

void setAccessibleButton(const Button& button, const std::wstring& name, const std::wstring& tooltip) {
    if (!button) return;
    setAutomationName(button, name);
    if (!tooltip.empty()) setToolTip(button, tooltip);
    AutomationProperties::SetHelpText(button, hstring(tooltip.empty() ? name : tooltip));
    button.UseSystemFocusVisuals(true);
}

Button makeCapsuleButton(const wchar_t* glyph, const std::wstring& text, const std::wstring& automationName, const std::wstring& tooltip) {
    Button b;
    b.MinHeight(36);
    b.Padding(Thickness{ 12, 6, 14, 6 });
    b.CornerRadius(CornerRadius{ 18, 18, 18, 18 });
    b.BorderThickness(Thickness{ 1, 1, 1, 1 });
    b.BorderBrush(makeBrush(argb(0x00000000)));
    b.Background(makeBrush(argb(0x00000000)));
    StackPanel sp;
    sp.Orientation(Orientation::Horizontal);
    sp.Spacing(7);
    sp.VerticalAlignment(VerticalAlignment::Center);
    if (glyph && glyph[0]) {
        auto ic = makeIcon(glyph, 17);
        ic.Foreground(makeBrush(argb(0xFFFFFFFF)));
        setRole(ic, L"fg:primary");
        sp.Children().Append(ic);
    }
    auto tb = makeText(text, 13.0, L"fg:primary", false);
    sp.Children().Append(tb);
    b.Content(sp);
    setRole(b, L"bg:transparent|fg:primary");
    setAccessibleButton(b, automationName, tooltip);
    return b;
}

void configureTabular(const TextBlock& text) {
    if (!text) return;
    try {
        // 等宽数字：序号与缩放倍率跳动时保持宽度稳定。
        Typography::SetNumeralAlignment(text, FontNumeralAlignment::Tabular);
        text.FontFamily(FontFamily(kFontLatin));
    } catch (...) {}
}

void setFontFamilyForText(const TextBlock& text) {
    if (!text) return;
    try {
        const std::wstring s = text.Text().c_str();
        bool hasCjk = false;
        for (const wchar_t ch : s) {
            if (ch >= 0x2E80 && ch != 0x2026 && ch != 0x2014) { hasCjk = true; break; }
        }
        text.FontFamily(FontFamily(hasCjk ? kFontUi : kFontLatin));
    } catch (...) {}
}

} // namespace shijing::ui::fluid
