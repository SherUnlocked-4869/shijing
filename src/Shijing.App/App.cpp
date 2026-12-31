#include "pch.h"
#include "App.h"
#include "MainWindow.h"
#include "Ui/Ui.h"

#include <shellapi.h>
#include <appmodel.h>

#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Microsoft.Windows.AppLifecycle.h>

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

namespace {

// 仅打包（MSIX，具有包标识）进程返回 true；未打包 exe 保持纯命令行行为。
bool hasPackageIdentity() {
    UINT32 length = 0;
    const LONG rc = GetCurrentPackageFullName(&length, nullptr);
    return rc != APPMODEL_ERROR_NO_PACKAGE;
}

bool samePath(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool containsPath(const std::vector<std::wstring>& list, const std::wstring& path) {
    for (const auto& item : list) {
        if (samePath(item, path)) return true;
    }
    return false;
}

// 保持激活顺序追加，已存在的路径（不区分大小写）不重复添加。
void appendUniqueFiles(std::vector<std::wstring>& target, const std::vector<std::wstring>& extra) {
    for (const auto& path : extra) {
        if (path.empty() || containsPath(target, path)) continue;
        target.push_back(path);
    }
}

// 把激活携带的启动参数（由 parseAppOptions 解析）合并进命令行结果；命令行优先，文件去重保序。
void mergeParsedOptions(AppOptions& target, const AppOptions& extra) {
    appendUniqueFiles(target.files, extra.files);
    if (target.openFile.empty()) target.openFile = extra.openFile;
    if (target.openDir.empty()) target.openDir = extra.openDir;
    if (target.automationPipe.empty()) target.automationPipe = extra.automationPipe;
    if (target.enumDelayMs == 0) target.enumDelayMs = extra.enumDelayMs;
    if (!target.noStorage && extra.noStorage) target.noStorage = true;
    target.mixedRequested = target.mixedRequested || extra.mixedRequested;
    target.hasPositional = target.hasPositional || extra.hasPositional;
    if (!target.modeForced && extra.modeForced) {
        target.modeForced = true;
        target.windowMode = extra.windowMode;
    }
    // 与 parseAppOptions 相同的规则：有文件且未强制模式时默认快看。
    if (!target.modeForced && !target.files.empty()) {
        target.windowMode = shijing::WindowMode::QuickLook;
    }
}

} // namespace

bool applyAppActivationArgs(AppOptions& options) {
    // 未打包 exe：不调用 AppLifecycle，命令行行为与原实现完全一致。
    if (!hasPackageIdentity()) return false;
    try {
        using winrt::Microsoft::Windows::AppLifecycle::AppActivationArguments;
        using winrt::Microsoft::Windows::AppLifecycle::AppInstance;
        using winrt::Microsoft::Windows::AppLifecycle::ExtendedActivationKind;

        const AppActivationArguments activation = AppInstance::GetCurrent().GetActivatedEventArgs();
        const ExtendedActivationKind kind = activation.Kind();
        if (kind == ExtendedActivationKind::File) {
            // 文件激活：取 IFileActivatedEventArgs.Files（StorageFile.Path），按激活顺序合并为临时列表。
            const auto fileArgs = activation.Data().as<winrt::Windows::ApplicationModel::Activation::IFileActivatedEventArgs>();
            std::vector<std::wstring> activatedFiles;
            for (const auto& item : fileArgs.Files()) {
                const auto file = item.try_as<winrt::Windows::Storage::StorageFile>();
                if (!file) continue;
                const std::wstring path = file.Path().c_str();
                if (!path.empty()) activatedFiles.push_back(path);
            }
            if (activatedFiles.empty()) return false;
            appendUniqueFiles(options.files, activatedFiles);
            options.hasPositional = true;
            if (!options.modeForced) {
                // 单文件默认快看；命令行 --browser/--quick 已设置 modeForced，此处不覆盖。
                options.windowMode = shijing::WindowMode::QuickLook;
            }
            shijing::ui::debugLog(L"activation: file count=" + std::to_wstring(activatedFiles.size()));
            return true;
        }
        if (kind == ExtendedActivationKind::Launch) {
            // 启动激活：Arguments 按现有命令行语义解析后合并（命令行已有参数优先）。
            const auto launchArgs = activation.Data().try_as<winrt::Windows::ApplicationModel::Activation::ILaunchActivatedEventArgs>();
            if (!launchArgs) return false;
            const std::wstring arguments = launchArgs.Arguments().c_str();
            if (arguments.empty()) return true;
            AppOptions extra = parseAppOptions(L"Shijing.App.exe " + arguments);
            mergeParsedOptions(options, extra);
            shijing::ui::debugLog(L"activation: launch arguments merged");
            return true;
        }
        return false;
    } catch (...) {
        // 未打包运行、Windows App SDK 运行时尚未就绪等：安全回退到命令行解析结果。
        return false;
    }
}

App::App(AppOptions options) : options_(std::move(options)) {}

App::~App() = default;

void App::OnLaunched(LaunchActivatedEventArgs const&) {
    shijing::ui::debugLog(L"App::OnLaunched enter");
    // 若 wWinMain 阶段 AppLifecycle 尚未就绪（读取失败），在创建主窗口前再试一次；合并按路径去重，幂等。
    applyAppActivationArgs(options_);
    Resources().MergedDictionaries().Append(XamlControlsResources());
    shijing::ui::debugLog(L"App::OnLaunched resources ok");
    auto window = winrt::make<MainWindow>(options_);
    shijing::ui::debugLog(L"App::OnLaunched window made");
    window_ = window;
    window_.Activate();
    shijing::ui::markWindowActivated();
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
