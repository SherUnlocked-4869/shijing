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
    // 流光设计系统扩展：玻璃描边/按压高光、强调色柔和底、是否启用透明材质（高对比度/关闭透明效果时降级实体）。
    Color glassStroke;
    Color glassHover;
    Color accentSoft;
    Color shadowSoft;
    bool glassEnabled = true;
};

Color argb(std::uint32_t value);
Color withAlpha(Color c, std::uint8_t alpha);
SolidColorBrush makeBrush(Color c);
Palette lightPalette();
Palette darkPalette();
Palette paletteFor(bool dark);
// 高对比度调色板：黑底/白字/高亮色。useSystemColors=true 时取系统高对比度颜色（GetSysColor），
// false 时使用固定的高对比黑底配色（用于测试模拟）。
Palette highContrastPalette(bool useSystemColors);
// 玻璃材质画刷：tier 0=轻透玻璃、1=柔雾玻璃、2=实体面板；不支持/降级时返回半透明/实体纯色。
winrt::Microsoft::UI::Xaml::Media::Brush makeGlassBrush(const Palette& palette, int tier);

// Tag 形如 "bg:card|bd:subtle|fg:primary"，递归应用到整棵可视树。
void setRole(const DependencyObject& element, const wchar_t* role);
void applyRoleToElement(const DependencyObject& element, const std::wstring& role, const Palette& palette);
void applyThemeToTree(const DependencyObject& root, const Palette& palette);

} // namespace shijing::ui
