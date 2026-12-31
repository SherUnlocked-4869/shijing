cmake_minimum_required(VERSION 3.20)
project(ShijingStorageTests LANGUAGES C CXX)

# 仓库根目录（本文件位于 tests/StorageTests/）
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SQLITE_DIR "${REPO_ROOT}/third_party/sqlite")
set(STORAGE_DIR "${REPO_ROOT}/src/Shijing.Storage")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# SQLite amalgamation：必须以 C（不是 C++）编译原版 sqlite3.c。
add_library(shijing_sqlite STATIC "${SQLITE_DIR}/sqlite3.c")
target_include_directories(shijing_sqlite PUBLIC "${SQLITE_DIR}")
target_compile_definitions(shijing_sqlite PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_OMIT_LOAD_EXTENSION
    SQLITE_DQS=0
    SQLITE_DEFAULT_MEMSTATUS=0
)
if(MSVC)
    # 第三方源码不参与本仓库的 /W4 告警口径
    target_compile_options(shijing_sqlite PRIVATE /W0)
endif()

# 存储层（纯 C++20，不依赖 WinUI/COM）
add_library(shijing_storage STATIC "${STORAGE_DIR}/LibraryStore.cpp")
target_include_directories(shijing_storage PUBLIC "${STORAGE_DIR}")
target_compile_features(shijing_storage PUBLIC cxx_std_20)
target_link_libraries(shijing_storage PUBLIC shijing_sqlite)
if(MSVC)
    target_compile_options(shijing_storage PRIVATE /W4 /utf-8 /permissive- /EHsc)
endif()

# 测试可执行文件 + ctest 分组
set(STORAGE_TEST_SOURCES
    main.cpp
    schema.cpp
    folders.cpp
    favorites.cpp
    browse_state.cpp
    settings.cpp
    history.cpp
    relink.cpp
    unicode.cpp
)
add_executable(StorageTests ${STORAGE_TEST_SOURCES})
target_link_libraries(StorageTests PRIVATE shijing_storage)
target_include_directories(StorageTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(StorageTests PRIVATE /W4 /utf-8 /permissive- /EHsc)
endif()

enable_testing()
foreach(group schema folders favorites browse_state settings history relink unicode)
    add_test(NAME storage.${group} COMMAND StorageTests ${group})
endforeach()
