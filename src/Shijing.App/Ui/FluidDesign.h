#pragma once

// 流光 Fluid Gallery 设计系统：设计 Token、字体、材质与动效配置的单一来源。
// 颜色/角色仍由 Ui/Theme.* 管理；本文件只集中尺寸、动效曲线与通用构建辅助，避免散落硬编码。

#include "Ui/Theme.h"

#include <string>

namespace shijing::ui::fluid {

// ---------- Spacing / Radius / Sizing (DIP) ----------
inline constexpr double kTopBarHeight = 54.0;
inline constexpr double kEdgeMargin = 12.0;
inline constexpr double kSidebarDefaultWidth = 218.0;
inline constexpr double kSidebarMinWidth = 184.0;
inline constexpr double kSidebarMaxWidth = 320.0;
inline constexpr double kSidebarRadius = 20.0;
inline constexpr double kInspectorWidth = 320.0;
inline constexpr double kInspectorRadius = 22.0;
inline constexpr double kSettingsRadius = 24.0;
inline constexpr double kIslandRadius = 24.0;
inline constexpr double kGridRadius = 7.0;
inline constexpr double kGridGap = 4.0;
inline constexpr double kGridMargin = 24.0;
inline constexpr double kControlSize = 36.0;
inline constexpr double kTouchSize = 44.0;
inline constexpr double kSmallRadius = 9.0;
inline constexpr double kMenuRadius = 14.0;

// ---------- Typography ----------
inline constexpr const wchar_t* kFontUi = L"Microsoft YaHei UI";
inline constexpr const wchar_t* kFontLatin = L"Segoe UI Variable Text";
inline constexpr const wchar_t* kFontDisplay = L"Segoe UI Variable Display";
inline constexpr const wchar_t* kFontIcon = L"Segoe Fluent Icons";

// ---------- Responsive Breakpoints (DIP) ----------
inline constexpr double kBpDesktopFull = 1440.0;
inline constexpr double kBpDesktop = 1100.0;
inline constexpr double kBpCompactSidebar = 800.0;
inline constexpr double kBpAutoCollapseSidebar = 600.0;
inline constexpr double kBpNarrow = 400.0;

// ---------- Motion ----------
struct MotionProfile {
    std::wstring preset = L"balanced"; // fluid / balanced / speed
    bool reduce = false;
};

MotionProfile makeMotionProfile(const std::wstring& preset, bool reduceMotion);
// 根据预设与减少动态效果缩放基准时长（ms）。减少动态效果时返回 0/极短。
int durationMs(int baseMs, const MotionProfile& profile);
bool allowOpenTransition(const MotionProfile& profile);
bool allowFlipTransition(const MotionProfile& profile);
bool allowFilmstripWave(const MotionProfile& profile);
bool allowAmbient(const MotionProfile& profile);
bool allowRichGlass(const MotionProfile& profile);
std::wstring motionPresetName(const std::wstring& preset);
std::wstring motionPresetDescription(const std::wstring& preset);

// ---------- Build helpers ----------
winrt::Microsoft::UI::Xaml::Controls::Border makeGlassPanel(const Palette& palette, int tier, double radius);
winrt::Microsoft::UI::Xaml::Controls::Button makeCapsuleButton(const wchar_t* glyph, const std::wstring& text, const std::wstring& automationName, const std::wstring& tooltip);
void configureTabular(const winrt::Microsoft::UI::Xaml::Controls::TextBlock& text);
void setFontFamilyForText(const winrt::Microsoft::UI::Xaml::Controls::TextBlock& text);
void setAccessibleButton(const winrt::Microsoft::UI::Xaml::Controls::Button& button, const std::wstring& name, const std::wstring& tooltip);

} // namespace shijing::ui::fluid
