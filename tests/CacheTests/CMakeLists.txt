cmake_minimum_required(VERSION 3.20)
project(ShijingCacheTests LANGUAGES CXX)

# 独立测试工程（C++20 / MSVC / x64）。构建到 out/cache：
#   tests/CacheTests/run-tests.ps1 -Config Release
#   tests/CacheTests/run-tests.ps1 -Config Debug
# 测试只写 <BuildDir>/test-temp 下由 run-<pid> 命名的目录，不触碰真实用户缩略图缓存。

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(SHIJING_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# 多配置生成器输出到 bin/<Config>/，单配置生成器输出到 bin/。必须在 add_executable 之前设置。
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# 把构建目录（out/cache/test-temp）注入测试，测试用宽路径，避免中文仓库路径经窄 argv 传递。
set(CACHE_TEST_WORK_ROOT "${CMAKE_BINARY_DIR}/test-temp")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/test_workdir.h.in"
               "${CMAKE_CURRENT_BINARY_DIR}/test_workdir.h" @ONLY)

add_subdirectory("${SHIJING_REPO_ROOT}/src/Shijing.Cache" "${CMAKE_BINARY_DIR}/shijing_cache")

add_executable(CacheTests
    test_main.cpp
    test_key.cpp
    test_disk_cache.cpp
    test_frame_cache.cpp
    test_budget.cpp
    test_idle_policy.cpp
)

target_link_libraries(CacheTests PRIVATE shijing_cache)
target_include_directories(CacheTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_compile_features(CacheTests PRIVATE cxx_std_20)
target_compile_definitions(CacheTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

if (MSVC)
    target_compile_options(CacheTests PRIVATE /utf-8 /W4 /permissive- /Zc:__cplusplus /EHsc)
    target_link_options(CacheTests PRIVATE /SUBSYSTEM:CONSOLE)
endif()
