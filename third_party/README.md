# third_party

第三方库源码目录。**默认不入库**（见根目录 `.gitignore`），首次 `cmake ..` 时会自动下载到 `_deps/`。

## 版本锁定

| 库 | 版本 | 用途 | 链接目标 |
| --- | --- | --- | --- |
| [nlohmann/json](https://github.com/nlohmann/json) | `v3.11.3` | `.minigit/*.json` 的读写 | `nlohmann_json::nlohmann_json`（纯头文件） |
| [Catch2](https://github.com/catchorg/Catch2) | `v3.7.1` | 单元测试框架 | `Catch2::Catch2WithMain` |
| [FTXUI](https://github.com/ArthurSonzogni/FTXUI) | `v5.0.0` | 终端交互界面 | `ftxui::component` |

## 三种获取方式（任选其一）

1. **让 CMake 自动下**（推荐，什么都没不用做）：
   ```bash
   cmake ..
   ```
   找不到本地源码时会用 FetchContent 从 codeload 下载对应 tag。

2. **手动放源码**（GitHub 慢或者断网时用这个）：
   ```text
   third_party/nlohmann_json/     <- 解压 json-3.11.3.tar.gz，保证有 single_include/nlohmann/json.hpp
   third_party/Catch2/            <- 解压 Catch2-3.7.1.tar.gz，保证有 CMakeLists.txt
   third_party/ftxui/             <- 解压 FTXUI-5.0.0.tar.gz，保证有 CMakeLists.txt
   ```
   CMake 检测到目录就直接 `add_subdirectory`，不再联网。

3. **改成本地包管理器**：`vcpkg install nlohmann-json catch2 ftxui`，然后把 `CMakeLists.txt` 里的
   `add_subdirectory` 换成 `find_package`（改动前先和对方说一声）。

## 注意

- 不要把 `third_party/` 里的东西提交进仓库（会让仓库变成 100MB+，克隆极慢）。
- 升级版本只改 `CMakeLists.txt` 顶部的三个 `MINIGIT_*_TAG` 变量，并同步更新上表。
