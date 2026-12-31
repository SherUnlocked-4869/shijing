cmake_minimum_required(VERSION 3.20)
project(ShijingCache LANGUAGES CXX)

# 独立静态库：无 WinUI / App pch 依赖。可单独构建，也可被 tests/CacheTests add_subdirectory。
# 后续 App 集成时可直接把这些源文件加入 vcxproj（不依赖 pch），或链接此 CMake 目标。

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(SHIJING_CACHE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}" ABSOLUTE)
get_filename_component(SHIJING_CORE_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../Shijing.Core/include" ABSOLUTE)

add_library(shijing_cache STATIC
    "${SHIJING_CACHE_ROOT}/src/BudgetTracker.cpp"
    "${SHIJING_CACHE_ROOT}/src/DiskThumbnailCache.cpp"
    "${SHIJING_CACHE_ROOT}/src/FrameCache.cpp"
    "${SHIJING_CACHE_ROOT}/src/IdleTrimPolicy.cpp"
    "${SHIJING_CACHE_ROOT}/src/ThumbnailKey.cpp"
)

target_include_directories(shijing_cache PUBLIC
    "${SHIJING_CACHE_ROOT}/include"
    "${SHIJING_CORE_INCLUDE}"
)
target_compile_features(shijing_cache PUBLIC cxx_std_20)
target_compile_definitions(shijing_cache PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

if (MSVC)
    # 源文件为 UTF-8；/W4 下保持零警告。Windows API 只在 .cpp 内使用，公共头文件保持纯 std。
    target_compile_options(shijing_cache PRIVATE /utf-8 /W4 /permissive- /Zc:__cplusplus /EHsc)
endif()
