cmake_minimum_required(VERSION 3.20)
project(WicDecodeTest LANGUAGES CXX)

# 独立测试工程：直接编译生产实现 src/Shijing.App/Imaging/WicDecoder.cpp（不复制代码）。
# WicDecoder.cpp 同时包含 GIF/WebP/APNG 动画容器解析、逐帧合成与 WIC 静图/动画解码
# （单一翻译单元，App 工程的 **\*.cpp 自动纳入时不会新增需要 PCH 配置的 .cpp）。
# 用法（仓库根目录）:
#   cmake -S tests/WicDecodeTest -B out/wic-agent -G "Visual Studio 17 2022" -A x64
#   cmake --build out/wic-agent --config Debug
#   out/wic-agent/bin/Debug/WicDecodeTest.exe tests/fixtures
# 或直接运行 tests/WicDecodeTest/run_tests.ps1（见该脚本与 README 中的环境说明）。

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(SHIJING_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SHIJING_DECODER_SOURCE "${SHIJING_REPO_ROOT}/src/Shijing.App/Imaging/WicDecoder.cpp")

if (NOT EXISTS "${SHIJING_DECODER_SOURCE}")
    message(FATAL_ERROR "production decoder source not found: ${SHIJING_DECODER_SOURCE}")
endif()

# 统一输出位置：多配置生成器在 bin/<Config>/，单配置生成器（NMake）在 bin/。
# 必须在 add_executable 之前设置，目标才会继承。
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_executable(WicDecodeTest
    test_main.cpp
    "${SHIJING_DECODER_SOURCE}")

# 注意：故意不把 src/Shijing.App 加入 include 路径。这样 WicDecoder.cpp 里的
# __has_include("pch.h") 在独立测试中为假，不依赖 App 的 WinRT 预编译头；
# 在 App 工程中若 pch.h 位于 include 路径上，会作为第一个 include 生效
# （也可在 App 工程中给 WicDecoder.cpp 设 PrecompiledHeader=NotUsing，同样可编译）。
target_include_directories(WicDecodeTest PRIVATE
    "${SHIJING_REPO_ROOT}/src/Shijing.Core/include"
    "${SHIJING_REPO_ROOT}/src/Shijing.App/Imaging")

target_compile_definitions(WicDecodeTest PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

if (MSVC)
    target_compile_options(WicDecodeTest PRIVATE /utf-8 /W4 /permissive- /EHsc /Zc:__cplusplus)
    target_link_options(WicDecodeTest PRIVATE /SUBSYSTEM:CONSOLE)
endif()

# windowscodecs: WIC COM 类/接口；ole32: CoCreateInstance/PropVariantClear；shell32: CommandLineToArgvW。
target_link_libraries(WicDecodeTest PRIVATE windowscodecs ole32 shell32)
