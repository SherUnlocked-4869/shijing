#include "pch.h"
#include "App.h"
#include "AppTypes.h"
#include "Ui/Ui.h"

#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    shijing::ui::debugLog(L"wWinMain enter");
    shijing::ui::installCrashTrace();
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    shijing::ui::debugLog(L"wWinMain apartment ok");
    AppOptions options = parseAppOptions(GetCommandLineW());
    winrt::Microsoft::UI::Xaml::Application::Start([options = std::move(options)](auto&&) mutable {
        winrt::make<App>(std::move(options));
    });
    return 0;
}
