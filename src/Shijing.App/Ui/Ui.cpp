#include "pch.h"
#include "Ui/Ui.h"
#include "Ui/Theme.h"

#include <chrono>
#include <atomic>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Automation;

namespace shijing::ui {

double steadyMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

namespace {
std::atomic<std::uint64_t> g_processEntryTick{ 0 };
std::atomic<std::uint64_t> g_windowActivatedTick{ 0 };
} // namespace

void markProcessEntry() {
    std::uint64_t expected = 0;
    const auto now = static_cast<std::uint64_t>(GetTickCount64());
    g_processEntryTick.compare_exchange_strong(expected, now, std::memory_order_relaxed);
}

std::uint64_t processEntryTickMs() {
    return g_processEntryTick.load(std::memory_order_relaxed);
}

std::uint64_t processUptimeMs() {
    const std::uint64_t entry = g_processEntryTick.load(std::memory_order_relaxed);
    if (entry == 0) return 0;
    const std::uint64_t now = static_cast<std::uint64_t>(GetTickCount64());
    return now >= entry ? now - entry : 0;
}

void markWindowActivated() {
    std::uint64_t expected = 0;
    const auto now = static_cast<std::uint64_t>(GetTickCount64());
    g_windowActivatedTick.compare_exchange_strong(expected, now, std::memory_order_relaxed);
}

double processToWindowActivatedMs() {
    const std::uint64_t entry = g_processEntryTick.load(std::memory_order_relaxed);
    const std::uint64_t activated = g_windowActivatedTick.load(std::memory_order_relaxed);
    if (entry == 0 || activated == 0 || activated < entry) return -1.0;
    return static_cast<double>(activated - entry);
}

void debugLog(const std::wstring& message) {
    static std::mutex logMutex;
    wchar_t path[1024]{};
    const DWORD n = GetEnvironmentVariableW(L"SHIJING_LOG", path, 1023);
    if (n == 0 || n >= 1023) return;
    std::lock_guard lock(logMutex);
    try {
        std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::app);
        if (!out) return;
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, message.c_str(), static_cast<int>(message.size()), nullptr, 0, nullptr, nullptr);
        std::string utf8(static_cast<std::size_t>(std::max(bytes, 0)), '\0');
        if (bytes > 0) WideCharToMultiByte(CP_UTF8, 0, message.c_str(), static_cast<int>(message.size()), utf8.data(), bytes, nullptr, nullptr);
        out << utf8 << "\n";
    } catch (...) {}
}

namespace {
LONG CALLBACK crashTraceHandler(EXCEPTION_POINTERS* info) {
    if (!info || !info->ExceptionRecord || info->ExceptionRecord->ExceptionCode != 0xC0000005) return EXCEPTION_CONTINUE_SEARCH;
    static volatile LONG once = 0;
    if (InterlockedExchange(&once, 1) != 0) return EXCEPTION_CONTINUE_SEARCH;
    wchar_t buf[128];
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    swprintf_s(buf, L"CRASH base=0x%llX address=0x%llX rva=0x%llX", static_cast<unsigned long long>(base),
               static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress)),
               static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress) - base));
    debugLog(buf);
    void* frames[64]{};
    const USHORT n = CaptureStackBackTrace(0, 48, frames, nullptr);
    for (USHORT i = 0; i < n; ++i) {
        swprintf_s(buf, L"FRAME[%u]=0x%llX", i, static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(frames[i])));
        debugLog(buf);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
} // namespace

void installCrashTrace() {
    wchar_t env[8]{};
    if (GetEnvironmentVariableW(L"SHIJING_TRACE", env, 8) > 0) {
        AddVectoredExceptionHandler(1, crashTraceHandler);
    }
}

std::int64_t epochMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::wstring formatTime(std::int64_t ms) {
    if (ms <= 0) return L"—";
    const std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm local{};
    localtime_s(&local, &t);
    wchar_t buf[64];
    wcsftime(buf, 64, L"%Y-%m-%d %H:%M", &local);
    return buf;
}

std::wstring formatFileSize(std::int64_t bytes) {
    if (bytes < 0) return L"—";
    if (bytes < 1024) return std::to_wstring(bytes) + L" B";
    const wchar_t* units[] = { L"KB", L"MB", L"GB", L"TB" };
    double v = static_cast<double>(bytes);
    int unit = -1;
    do { v /= 1024.0; ++unit; } while (v >= 1024.0 && unit < 3);
    wchar_t buf[64];
    if (v >= 100.0) swprintf_s(buf, L"%.0f %s", v, units[unit]);
    else if (v >= 10.0) swprintf_s(buf, L"%.1f %s", v, units[unit]);
    else swprintf_s(buf, L"%.2f %s", v, units[unit]);
    return buf;
}

std::wstring normalizeDisplayPath(const std::wstring& path) {
    if (path.empty()) return path;
    std::filesystem::path p(path);
    auto s = p.lexically_normal().wstring();
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

std::wstring fileNameOf(const std::wstring& path) {
    std::filesystem::path p(normalizeDisplayPath(path));
    auto name = p.filename().wstring();
    if (name.empty()) name = normalizeDisplayPath(path);
    return name;
}

std::wstring directoryOf(const std::wstring& path) {
    std::filesystem::path p(normalizeDisplayPath(path));
    auto dir = p.parent_path().wstring();
    if (dir.empty()) dir = p.root_name().wstring();
    return dir;
}

std::wstring joinPath(const std::wstring& dir, const std::wstring& name) {
    std::filesystem::path p(dir);
    p /= name;
    return p.lexically_normal().wstring();
}

std::wstring lowerExtension(const std::wstring& path) {
    const auto pos = path.find_last_of(L".");
    const auto slash = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos || (slash != std::wstring::npos && pos < slash)) return L"";
    std::wstring ext = path.substr(pos);
    for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
    return ext;
}

bool pathExists(const std::wstring& path) {
    std::error_code ec;
    return std::filesystem::exists(std::filesystem::path(path), ec);
}

bool isDirectoryPath(const std::wstring& path) {
    std::error_code ec;
    return std::filesystem::is_directory(std::filesystem::path(path), ec);
}

std::wstring truncateMiddle(const std::wstring& text, std::size_t maxChars) {
    if (text.size() <= maxChars || maxChars < 4) return text;
    const std::size_t left = (maxChars - 1) / 2;
    const std::size_t right = maxChars - 1 - left;
    return text.substr(0, left) + L"…" + text.substr(text.size() - right);
}

FontIcon makeIcon(const wchar_t* glyph, double size) {
    FontIcon icon;
    icon.Glyph(glyph);
    icon.FontFamily(FontFamily(L"Segoe Fluent Icons"));
    icon.FontSize(size);
    return icon;
}

void setAutomationName(const FrameworkElement& element, const std::wstring& name) {
    AutomationProperties::SetName(element, hstring(name));
}

void setAutomationHelp(const FrameworkElement& element, const std::wstring& help) {
    if (help.empty()) return;
    AutomationProperties::SetHelpText(element, hstring(help));
}

void setToolTip(const DependencyObject& element, const std::wstring& tip) {
    if (tip.empty()) return;
    ToolTipService::SetToolTip(element, box_value(hstring(tip)));
}

Button makeIconButton(const wchar_t* glyph, const wchar_t* automationName, const wchar_t* tooltip, double size, double glyphSize) {
    Button b;
    b.Width(size);
    b.Height(size);
    b.MinWidth(size);
    b.MinHeight(size);
    b.Padding(Thickness{ 0, 0, 0, 0 });
    b.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
    b.BorderThickness(Thickness{ 0, 0, 0, 0 });
    b.HorizontalContentAlignment(HorizontalAlignment::Center);
    b.VerticalContentAlignment(VerticalAlignment::Center);
    b.Background(brushFrom(argb(0x00000000)));
    auto icon = makeIcon(glyph, glyphSize);
    setRole(icon, L"fg:primary");
    b.Content(icon);
    setRole(b, L"bg:transparent|fg:primary");
    setAutomationName(b, automationName);
    setToolTip(b, tooltip);
    b.UseSystemFocusVisuals(true);
    AutomationProperties::SetHelpText(b, hstring(tooltip && tooltip[0] ? tooltip : automationName));
    return b;
}

Button makeTextButton(const wchar_t* glyph, const wchar_t* text, const wchar_t* automationName, const wchar_t* tooltip) {
    Button b;
    b.Padding(Thickness{ 10, 6, 10, 6 });
    b.MinHeight(34);
    b.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
    b.BorderThickness(Thickness{ 0, 0, 0, 0 });
    b.HorizontalContentAlignment(HorizontalAlignment::Center);
    b.VerticalContentAlignment(VerticalAlignment::Center);
    b.Background(brushFrom(argb(0x00000000)));
    StackPanel sp;
    sp.Orientation(Orientation::Horizontal);
    sp.Spacing(6);
    sp.VerticalAlignment(VerticalAlignment::Center);
    if (glyph && glyph[0]) {
        auto icon = makeIcon(glyph, 15);
        setRole(icon, L"fg:primary");
        sp.Children().Append(icon);
    }
    auto tb = makeText(text, 13, L"fg:primary");
    sp.Children().Append(tb);
    b.Content(sp);
    setRole(b, L"bg:transparent|fg:primary");
    setAutomationName(b, automationName);
    setToolTip(b, tooltip);
    b.UseSystemFocusVisuals(true);
    AutomationProperties::SetHelpText(b, hstring(tooltip && tooltip[0] ? tooltip : automationName));
    return b;
}

TextBlock makeText(const std::wstring& text, double size, const wchar_t* role, bool semibold) {
    TextBlock tb;
    tb.Text(hstring(text));
    tb.FontSize(size);
    tb.TextWrapping(TextWrapping::NoWrap);
    tb.VerticalAlignment(VerticalAlignment::Center);
    if (semibold) tb.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
    setRole(tb, role);
    return tb;
}

FontIcon makeGlyphIcon(const wchar_t* glyph, double size, const wchar_t* role) {
    auto icon = makeIcon(glyph, size);
    setRole(icon, role);
    return icon;
}

MenuFlyoutItem makeMenuItem(const wchar_t* text, const wchar_t* glyph) {
    MenuFlyoutItem item;
    item.Text(hstring(text));
    if (glyph && glyph[0]) {
        item.Icon(makeIcon(glyph, 14));
    }
    return item;
}

Border makeDivider(bool horizontal) {
    Border b;
    if (horizontal) {
        b.Height(1);
        b.HorizontalAlignment(HorizontalAlignment::Stretch);
    } else {
        b.Width(1);
        b.VerticalAlignment(VerticalAlignment::Stretch);
    }
    setRole(b, L"bg:border");
    return b;
}

SolidColorBrush brushFrom(const winrt::Windows::UI::Color& c) { return SolidColorBrush(c); }

void setTextButtonLabel(const Button& button, const std::wstring& text) {
    if (!button) return;
    if (auto sp = button.Content().try_as<StackPanel>()) {
        for (uint32_t i = 0; i < sp.Children().Size(); ++i) {
            if (auto tb = sp.Children().GetAt(i).try_as<TextBlock>()) {
                tb.Text(hstring(text));
                return;
            }
        }
    } else if (button.Content().try_as<hstring>()) {
        button.Content(box_value(hstring(text)));
    }
}

void setButtonGlyphAndText(const Button& button, const wchar_t* glyph, const std::wstring& text) {
    if (!button) return;
    if (auto sp = button.Content().try_as<StackPanel>()) {
        for (uint32_t i = 0; i < sp.Children().Size(); ++i) {
            const auto child = sp.Children().GetAt(i);
            if (auto ic = child.try_as<FontIcon>(); ic && glyph && glyph[0]) ic.Glyph(hstring(glyph));
            if (auto tb = child.try_as<TextBlock>()) tb.Text(hstring(text));
        }
    }
}

} // namespace shijing::ui
