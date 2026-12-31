#pragma once

namespace shijing::ui {

using winrt::Windows::UI::Color;
using winrt::Microsoft::UI::Xaml::DependencyObject;
using winrt::Microsoft::UI::Xaml::FrameworkElement;
using winrt::Microsoft::UI::Xaml::Media::SolidColorBrush;

struct Palette {
    Color page;
    Color sidebar;
    Color toolbar;
    Color canvas;
    Color card;
    Color cardGlass;
    Color primary;
    Color secondary;
    Color muted;
    Color accent;
    Color onAccent;
    Color selected;
    Color hover;
    Color border;
    Color subtle;
    Color danger;
    Color dangerSoft;
    Color chip;
    Color scrim;
    Color input;
    Color checkerA;
    Color checkerB;
    Color shadow;
    Color white;
    Color black;
};

Color argb(std::uint32_t value);
Color withAlpha(Color c, std::uint8_t alpha);
SolidColorBrush makeBrush(Color c);
Palette lightPalette();
Palette darkPalette();
Palette paletteFor(bool dark);

// Tag 形如 "bg:card|bd:subtle|fg:primary"，递归应用到整棵可视树。
void setRole(const DependencyObject& element, const wchar_t* role);
void applyRoleToElement(const DependencyObject& element, const std::wstring& role, const Palette& palette);
void applyThemeToTree(const DependencyObject& root, const Palette& palette);

} // namespace shijing::ui
