#pragma once

namespace shijing::ui {

double steadyMs();
// 启动耗时埋点（GetTickCount64，毫秒）：进程入口 -> 窗口激活 -> OnLoaded -> 首帧。
void markProcessEntry();
std::uint64_t processEntryTickMs();
std::uint64_t processUptimeMs();
void markWindowActivated();
double processToWindowActivatedMs();
void debugLog(const std::wstring& message);
void installCrashTrace();
std::int64_t epochMs();
std::wstring formatTime(std::int64_t epochMsValue);
std::wstring formatFileSize(std::int64_t bytes);
std::wstring fileNameOf(const std::wstring& path);
std::wstring directoryOf(const std::wstring& path);
std::wstring joinPath(const std::wstring& dir, const std::wstring& name);
std::wstring lowerExtension(const std::wstring& path);
bool pathExists(const std::wstring& path);
bool isDirectoryPath(const std::wstring& path);
std::wstring normalizeDisplayPath(const std::wstring& path);
std::wstring truncateMiddle(const std::wstring& text, std::size_t maxChars);

winrt::Microsoft::UI::Xaml::Controls::FontIcon makeIcon(const wchar_t* glyph, double size = 16.0);
winrt::Microsoft::UI::Xaml::Controls::Button makeIconButton(const wchar_t* glyph, const wchar_t* automationName, const wchar_t* tooltip, double size = 36.0, double glyphSize = 16.0);
winrt::Microsoft::UI::Xaml::Controls::Button makeTextButton(const wchar_t* glyph, const wchar_t* text, const wchar_t* automationName, const wchar_t* tooltip = L"");
winrt::Microsoft::UI::Xaml::Controls::TextBlock makeText(const std::wstring& text, double size = 13.0, const wchar_t* role = L"fg:primary", bool semibold = false);
winrt::Microsoft::UI::Xaml::Controls::FontIcon makeGlyphIcon(const wchar_t* glyph, double size, const wchar_t* role = L"fg:primary");
void setAutomationName(const winrt::Microsoft::UI::Xaml::FrameworkElement& element, const std::wstring& name);
void setAutomationHelp(const winrt::Microsoft::UI::Xaml::FrameworkElement& element, const std::wstring& help);
void setToolTip(const winrt::Microsoft::UI::Xaml::DependencyObject& element, const std::wstring& tip);
winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem makeMenuItem(const wchar_t* text, const wchar_t* glyph = nullptr);
winrt::Microsoft::UI::Xaml::Controls::Border makeDivider(bool horizontal = true);
winrt::Microsoft::UI::Xaml::Media::SolidColorBrush brushFrom(const winrt::Windows::UI::Color& c);
void setTextButtonLabel(const winrt::Microsoft::UI::Xaml::Controls::Button& button, const std::wstring& text);
void setButtonGlyphAndText(const winrt::Microsoft::UI::Xaml::Controls::Button& button, const wchar_t* glyph, const std::wstring& text);

} // namespace shijing::ui
