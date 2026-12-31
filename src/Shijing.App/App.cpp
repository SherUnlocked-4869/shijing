#include "pch.h"
#include "App.h"
#include "MainWindow.h"
#include "Ui/Ui.h"

#include <shellapi.h>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Markup;
using namespace winrt::Microsoft::UI::Xaml::XamlTypeInfo;
using namespace winrt::Microsoft::UI::Xaml::Controls;

namespace {
bool startsWith(const std::wstring& s, const wchar_t* prefix) {
    return s.rfind(prefix, 0) == 0;
}

bool looksLikeImage(const std::wstring& path) {
    const auto dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot);
    for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
    return ext == L".jpg" || ext == L".jpeg" || ext == L".png" || ext == L".bmp" || ext == L".gif" ||
           ext == L".webp" || ext == L".tif" || ext == L".tiff" || ext == L".jfif" || ext == L".avif" || ext == L".heic" || ext == L".heif";
}
} // namespace

AppOptions parseAppOptions(const std::wstring& commandLine) {
    AppOptions o;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(commandLine.empty() ? L"" : commandLine.c_str(), &argc);
    std::vector<std::wstring> args;
    if (argv) {
        for (int i = 0; i < argc; ++i) args.emplace_back(argv[i]);
        LocalFree(argv);
    }
    std::vector<std::wstring> files;
    std::vector<std::wstring> dirs;
    bool forceBrowser = false, forceQuick = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const auto& a = args[i];
        if (a == L"--browser") { forceBrowser = true; o.modeForced = true; }
        else if (a == L"--quick") { forceQuick = true; o.modeForced = true; }
        else if (a == L"--no-storage") { o.noStorage = true; }
        else if (a == L"--open" && i + 1 < args.size()) { o.openFile = args[++i]; files.push_back(o.openFile); }
        else if (a == L"--dir" && i + 1 < args.size()) { dirs.push_back(args[++i]); }
        else if (a == L"--enum-delay" && i + 1 < args.size()) { try { o.enumDelayMs = std::max(0, std::stoi(args[++i])); } catch (...) {} }
        else if (a == L"--automation" && i + 1 < args.size()) { o.automationPipe = args[++i]; }
        else if (a == L"--" ) { continue; }
        else if (!a.empty() && a[0] == L'-' && a.size() > 1) { /* 忽略未知选项 */ }
        else {
            std::error_code ec;
            if (std::filesystem::is_directory(std::filesystem::path(a), ec)) dirs.push_back(a);
            else files.push_back(a);
            o.hasPositional = true;
        }
    }
    o.files = files;
    if (!dirs.empty()) o.openDir = dirs.front();
    if (!files.empty() && !dirs.empty()) o.mixedRequested = true;
    if (!o.openFile.empty() && files.size() > 0 && files.front() != o.openFile) o.files.insert(o.files.begin(), o.openFile);
    if (files.size() > 1) {
        // 多文件作为临时列表；仅保留文件。
    }
    if (forceQuick) o.windowMode = shijing::WindowMode::QuickLook;
    else if (forceBrowser) o.windowMode = shijing::WindowMode::Browser;
    else if (!files.empty()) o.windowMode = shijing::WindowMode::QuickLook;
    else o.windowMode = shijing::WindowMode::Browser;
    return o;
}

App::App(AppOptions options) : options_(std::move(options)) {}

App::~App() = default;

void App::OnLaunched(LaunchActivatedEventArgs const&) {
    shijing::ui::debugLog(L"App::OnLaunched enter");
    Resources().MergedDictionaries().Append(XamlControlsResources());
    shijing::ui::debugLog(L"App::OnLaunched resources ok");
    auto window = winrt::make<MainWindow>(options_);
    shijing::ui::debugLog(L"App::OnLaunched window made");
    window_ = window;
    window_.Activate();
    shijing::ui::debugLog(L"App::OnLaunched window activated");
}

IXamlType App::GetXamlType(winrt::Windows::UI::Xaml::Interop::TypeName const& type) {
    return provider_.GetXamlType(type);
}

IXamlType App::GetXamlType(hstring const& fullName) {
    return provider_.GetXamlType(fullName);
}

winrt::com_array<XmlnsDefinition> App::GetXmlnsDefinitions() {
    return provider_.GetXmlnsDefinitions();
}
