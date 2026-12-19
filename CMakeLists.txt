cmake_minimum_required(VERSION 3.20)

project(minigit
    VERSION 0.1.0
    DESCRIPTION "一个用 C++20 实现的迷你 Git（课程大作业）"
    LANGUAGES CXX
)

# 全局编译选项
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)          # 给 clangd / VSCode 用

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "构建类型" FORCE)
endif()

# 单元测试目标 test_minigit：A 的 3 套 + B 任务二/任务三的 6 套，共 64 个 TEST_CASE。
option(MINIGIT_BUILD_TESTS "构建 Catch2 单元测试目标 test_minigit" ON)
option(MINIGIT_WITH_TUI "把 FTXUI 链接进主程序：ON 时 minigit log --graph 支持键盘分页（B 任务二依赖它；关掉只是退回一次性打印，图照样出）" ON)
option(MINIGIT_WARNINGS_AS_ERRORS "把编译器警告当作错误" OFF)

# 任务四：Logger 的文件 sink 用 std::mutex；Linux/macOS 需要 Threads，MSVC 下是空目标
find_package(Threads QUIET)

# 三方的版本锁定在这里改，改完记得同步 docs/contract.md
set(MINIGIT_JSON_TAG v3.11.3)
set(MINIGIT_CATCH2_TAG v3.7.1)
set(MINIGIT_FTXUI_TAG v5.0.0)

include(FetchContent)
set(MINIGIT_FETCH_TS_ARGS "")
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
    set(MINIGIT_FETCH_TS_ARGS DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
endif()

# nlohmann/json —— 纯头文件库。
# 注意 1：它自带的 CMakeLists 里 cmake_minimum_required 写的是 3.1，
#         新版 CMake(>=4) 会直接报错，所以这里只取它的头文件目录，不执行它的脚本。
# 注意 2：仓库里 include/nlohmann/json.hpp 是符号链接（指向 single_include/），
#         Windows 上解压可能变成普通文件，所以优先用 single_include/。
set(MINIGIT_JSON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann_json")
if(EXISTS "${MINIGIT_JSON_DIR}/single_include/nlohmann/json.hpp")
    set(MINIGIT_JSON_INCLUDE "${MINIGIT_JSON_DIR}/single_include")
elseif(EXISTS "${MINIGIT_JSON_DIR}/include/nlohmann/json.hpp")
    set(MINIGIT_JSON_INCLUDE "${MINIGIT_JSON_DIR}/include")
else()
    message(STATUS "[minigit] nlohmann/json 本地不存在，正在下载 ${MINIGIT_JSON_TAG} ...")
    FetchContent_Declare(nlohmann_json_src
        URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/${MINIGIT_JSON_TAG}
        ${MINIGIT_FETCH_TS_ARGS}
        SOURCE_SUBDIR do-not-build-this-subdir   # 目录不存在 => 只下载，不 add_subdirectory
    )
    FetchContent_MakeAvailable(nlohmann_json_src)
    set(MINIGIT_JSON_INCLUDE "${nlohmann_json_src_SOURCE_DIR}/single_include")
endif()
message(STATUS "[minigit] nlohmann/json <- ${MINIGIT_JSON_INCLUDE}")

add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json SYSTEM INTERFACE "${MINIGIT_JSON_INCLUDE}")
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)

# Catch2（只在需要测试时处理）
if(MINIGIT_BUILD_TESTS)
    set(CATCH_DEVELOPMENT_BUILD OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)

    set(MINIGIT_CATCH2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Catch2")
    if(EXISTS "${MINIGIT_CATCH2_DIR}/CMakeLists.txt")
        message(STATUS "[minigit] Catch2 <- third_party/Catch2")
        add_subdirectory("${MINIGIT_CATCH2_DIR}" "${CMAKE_BINARY_DIR}/_deps/catch2-build" EXCLUDE_FROM_ALL)
    else()
        message(STATUS "[minigit] Catch2 本地不存在，正在下载 ${MINIGIT_CATCH2_TAG} ...")
        FetchContent_Declare(Catch2
            URL https://codeload.github.com/catchorg/Catch2/tar.gz/refs/tags/${MINIGIT_CATCH2_TAG}
            ${MINIGIT_FETCH_TS_ARGS}
        )
        FetchContent_MakeAvailable(Catch2)
        set(MINIGIT_CATCH2_DIR "${Catch2_SOURCE_DIR}")
    endif()
endif()

# FTXUI（只在需要 TUI 时处理）
if(MINIGIT_WITH_TUI)
    set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(FTXUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(FTXUI_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(FTXUI_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(FTXUI_CLANG_TIDY OFF CACHE BOOL "" FORCE)

    set(MINIGIT_FTXUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ftxui")
    if(EXISTS "${MINIGIT_FTXUI_DIR}/CMakeLists.txt")
        message(STATUS "[minigit] FTXUI <- third_party/ftxui")
        add_subdirectory("${MINIGIT_FTXUI_DIR}" "${CMAKE_BINARY_DIR}/_deps/ftxui-build" EXCLUDE_FROM_ALL)
    else()
        message(STATUS "[minigit] FTXUI 本地不存在，正在下载 ${MINIGIT_FTXUI_TAG} ...")
        FetchContent_Declare(ftxui
            URL https://codeload.github.com/ArthurSonzogni/FTXUI/tar.gz/refs/tags/${MINIGIT_FTXUI_TAG}
            ${MINIGIT_FETCH_TS_ARGS}
        )
        FetchContent_MakeAvailable(ftxui)
    endif()
endif()

# 警告选项：只加在自己的目标上，别去动第三方库
function(minigit_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
        if(MINIGIT_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
        )
        if(MINIGIT_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# 目标一：minigit_core（A 的底层 + 公共基础设施）
# 主程序和测试都链接它 —— 同一份代码只编译一次，测试也永远和主程序行为一致。
add_library(minigit_core STATIC
    src/commit.cpp          # Commit 的 JSON 与 SHA-1
    src/stage.cpp           # 暂存区（索引）
    src/repository.cpp      # 仓库：提交、分支、合并
    src/object_store.cpp    # 对象库：内容寻址存储
    src/atomic_file.cpp     # 原子写文件（RAII）
    src/ignore_rules.cpp    # .gitignore 解析
    src/encoding.cpp        # GBK <-> UTF-8（Windows 中文参数）
    src/logger.cpp          # Logger 是公共基础设施，测试里也要用，所以放进 core
    src/argument_parser.cpp  # B 的任务一 CLI 基础设施（ArgumentParser），测试也要链接它，故放 core
    src/commit_graph.cpp     # B 的任务二：提交历史泳道布局（纯算法，不认识终端也不认识 Repository）
    src/graph_render.cpp     # B 的任务二：泳道布局 -> GitKraken 风格文本/ANSI（配色、对齐、截断）
)
target_include_directories(minigit_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(minigit_core PUBLIC nlohmann_json::nlohmann_json)
target_link_libraries(minigit_core PUBLIC Threads::Threads)   # 任务四 Logger 文件 sink 用 std::mutex
minigit_set_warnings(minigit_core)

# MinGW 下默认动态链接 libstdc++/libgcc/libwinpthread，双击 exe 时若 PATH 里没有
# D:/Apps/ucrt64/bin 就会报"找不到 libstdc++-6.dll"直接打不开。
# 对两个可执行目标静态链接运行库，让它们成为可以单独双击运行的独立程序。
if(MINGW)
    set(MINIGIT_STANDALONE_LINK_OPTIONS -static)
endif()

# 目标二：minigit 可执行程序（B 的 CLI + 入口）
# 只有这个目标链接 FTXUI，测试目标不链接，编译测试会快很多。
add_executable(minigit
    src/main.cpp
    src/cli.cpp
    # graph_viewer.cpp 必须和下面的 MINIGIT_WITH_TUI 宏待在同一个目标里：
    # 它内部用 #ifdef 决定 browseGraphInteractive() 是走 FTXUI 还是退化成纯文本。
    # 若放进 minigit_core，它会以「没开 TUI」的版本被编进静态库，
    # 主程序再定义 MINIGIT_WITH_TUI 也拿不到交互实现（同名符号已被 core 的降级版占掉）。
    src/graph_viewer.cpp     # B 的任务二：log --graph 的输出口（纯文本 / FTXUI 交互分页器）
)
target_link_libraries(minigit PRIVATE minigit_core)
target_compile_definitions(minigit PRIVATE MINIGIT_VERSION="${PROJECT_VERSION}")   # 任务一：版本串由 CMake 下发，help/--version 复用同一处

if(MINIGIT_WITH_TUI)
    target_link_libraries(minigit PRIVATE ftxui::component)
    target_compile_definitions(minigit PRIVATE MINIGIT_WITH_TUI=1)
endif()

minigit_set_warnings(minigit)
if(MINGW)
    target_link_options(minigit PRIVATE ${MINIGIT_STANDALONE_LINK_OPTIONS})
endif()

# 目标三：test_minigit 测试程序（B 的 Catch2 用例）
if(MINIGIT_BUILD_TESTS)
    # ---- 测试源收集 ----
    # 一定会存在的：A 的既有测试 + B 任务二/任务三随包交付的文件
    set(MINIGIT_TEST_SOURCES
        tests/test_stage.cpp
        tests/test_repo.cpp
        tests/test_a_core.cpp        # A 的核心逻辑自测（add/commit/分支/合并）
        tests/test_commit_graph.cpp  # B 任务二：泳道布局 / 渲染 / 时间格式 / 显示宽度
        tests/test_atomic_file.cpp   # B 任务三：正常替换 / 未 commit 不留半文件 / 失败路径
        tests/test_logger.cpp        # B 任务三（校验任务四）：级别门限、去色落盘、幂等挂载、并发
        tests/test_cli_parsing.cpp   # B 任务三：别名、-m 四写法、开关捆绑、终止符、-n 校验
        # 被测代码本身：
        # test_cli_parsing.cpp 用到 parseTokens / wantsVerbose / helpText，
        # 这三个函数的实现体在 src/cli.cpp 里，只链 minigit_core 会 undefined reference，
        # 所以把 cli.cpp 直接编进测试目标（core 不动，主程序照旧）。
        # graph_viewer.cpp 必须跟 cli.cpp 一起进来：cli.cpp 调 showGraph()。
        # 测试目标刻意 **不定义** MINIGIT_WITH_TUI —— graph_viewer.cpp 内部
        # 用 #ifdef + __has_include 自动退化成纯文本实现，于是测试依旧不需要 FTXUI。
        src/cli.cpp
        src/graph_viewer.cpp
    )

    foreach(_optional_test IN ITEMS tests/test_commit.cpp tests/test_object_store.cpp)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_optional_test}")
            list(APPEND MINIGIT_TEST_SOURCES "${_optional_test}")
        else()
            message(STATUS "[minigit] 跳过 ${_optional_test}（文件不存在，不影响其余用例）")
        endif()
    endforeach()

    add_executable(test_minigit ${MINIGIT_TEST_SOURCES})
    target_include_directories(test_minigit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(test_minigit PRIVATE minigit_core Catch2::Catch2WithMain)
    minigit_set_warnings(test_minigit)
    if(MINGW)
        target_link_options(test_minigit PRIVATE ${MINIGIT_STANDALONE_LINK_OPTIONS})
    endif()

    enable_testing()
    add_test(NAME minigit_unit_tests COMMAND test_minigit)

    # 说明：这里故意不用 catch_discover_tests()。
    # 它会把每个中文 TEST_CASE 名字当成 ctest 的独立用例，Windows 控制台按 GBK 传参，
    # 中文用例名会匹配失败（ctest 里一片 "Failed"）。要跑单个用例请直接：
    #   ./test_minigit "重复 init 抛 RepositoryError"
endif()

# 汇总信息：configure 一结束就能看到"用了哪些依赖、生成了哪些目标"
message(STATUS "------------------------------------------------------------")
message(STATUS "minigit ${PROJECT_VERSION}  构建类型: ${CMAKE_BUILD_TYPE}")
message(STATUS "  编译器    : ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  测试目标  : ${MINIGIT_BUILD_TESTS}")
message(STATUS "  FTXUI     : ${MINIGIT_WITH_TUI}")
message(STATUS "------------------------------------------------------------")