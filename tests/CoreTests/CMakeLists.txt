cmake_minimum_required(VERSION 3.20)

project(ShijingCoreTests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SHIJING_CORE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(shijing_core STATIC
    "${SHIJING_CORE_ROOT}/src/Shijing.Core/src/viewport.cpp"
    "${SHIJING_CORE_ROOT}/src/Shijing.Core/src/navigation.cpp"
    "${SHIJING_CORE_ROOT}/src/Shijing.Core/src/present_gate.cpp"
)
target_include_directories(shijing_core PUBLIC "${SHIJING_CORE_ROOT}/src/Shijing.Core/include")
target_compile_features(shijing_core PUBLIC cxx_std_20)

add_executable(shijing_core_tests
    main.cpp
    test_viewport.cpp
    test_navigation.cpp
    test_present_gate.cpp
)
target_link_libraries(shijing_core_tests PRIVATE shijing_core)
target_include_directories(shijing_core_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(shijing_core_tests PRIVATE cxx_std_20)

function(shijing_enable_strict_warnings target)
    if (MSVC)
        # 源码与测试均为 UTF-8；核心代码不含任何 Windows/WinRT 头文件。
        target_compile_options(${target} PRIVATE /utf-8 /W4 /permissive- /Zc:__cplusplus)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

shijing_enable_strict_warnings(shijing_core)
shijing_enable_strict_warnings(shijing_core_tests)

include(CTest)
if (BUILD_TESTING)
    add_test(NAME core.viewport COMMAND shijing_core_tests viewport)
    add_test(NAME core.navigation COMMAND shijing_core_tests navigation)
    add_test(NAME core.present_gate COMMAND shijing_core_tests present_gate)
endif()
