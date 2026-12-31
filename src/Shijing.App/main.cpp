#include "pch.h"
#include "App.h"
#include "AppTypes.h"
#include "Ui/Ui.h"

#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    shijing::ui::markProcessEntry();
    shijing::ui::debugLog(L"wWinMain enter");
    shijing::ui::installCrashTrace();
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    shijing::ui::debugLog(L"wWinMain apartment ok");
    AppOptions options = parseAppOptions(GetCommandLineW());
    // 打包（MSIX）进程：尽早合并 AppLifecycle 的文件/启动激活参数；未打包时此调用为空操作。
    applyAppActivationArgs(options);
    winrt::Microsoft::UI::Xaml::Application::Start([options = std::move(options)](auto&&) mutable {
        winrt::make<App>(std::move(options));
    });
    return 0;
}
