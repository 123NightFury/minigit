// 编码工具：UTF-8 合法性检查与本地编码（Windows 下为 GBK）转 UTF-8。

#pragma once

#include <string>

namespace minigit {

// 判断字节串是否为合法 UTF-8，也用于识别二进制内容。
bool isValidUtf8(const std::string& text);

// 本地编码转 UTF-8；已是 UTF-8 或非 Windows 平台原样返回。
std::string toUtf8(const std::string& text);

}
