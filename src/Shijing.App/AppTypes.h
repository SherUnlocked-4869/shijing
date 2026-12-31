#pragma once

#include "shijing/types.h"

#include <string>
#include <vector>

struct AppOptions {
    shijing::WindowMode windowMode = shijing::WindowMode::Browser;
    bool modeForced = false;
    std::vector<std::wstring> files;
    std::wstring openFile;
    std::wstring openDir;
    std::wstring automationPipe;
    int enumDelayMs = 0;
    bool noStorage = false;
    bool mixedRequested = false;
    bool hasPositional = false;
};

AppOptions parseAppOptions(const std::wstring& commandLine);
