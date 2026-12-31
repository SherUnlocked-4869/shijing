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

// 读取 Windows App SDK（AppLifecycle）的启动/文件激活参数并合并进 options。
// 仅对具有包标识（MSIX 打包）的进程生效；未打包或读取失败时返回 false 且不修改 options。
// 可重复调用：文件按激活顺序去重合并；命令行已强制 --browser/--quick 时不会被覆盖。
bool applyAppActivationArgs(AppOptions& options);
