// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义本地编码 <-> UTF-8 的转换（解决 Windows 下中文参数乱码/崩溃）
// 人工修改：待补充
// ==========================================
#pragma once

#include <string>

namespace minigit
{

/// 这段字节是不是合法的 UTF-8？
bool isValidUtf8(const std::string& text);

/// 把"操作系统本地编码"的文本转成 UTF-8。
///
/// 【为什么需要】
/// Windows 的 main(int argc, char** argv) 拿到的参数是**当前系统代码页**编码的。
/// 中文版 Windows 的代码页是 936（GBK），于是 `minigit commit -m "第一次提交"`
/// 传进来的是 GBK 字节。而 JSON 规范要求字符串必须是 UTF-8，
/// nlohmann/json 一旦遇到 GBK 字节就会抛 "invalid UTF-8 byte"。
///
/// 【做法】GBK -> 宽字符（UTF-16）-> UTF-8，这是 Windows 上标准的两步转换。
/// 已经是 UTF-8 的输入（例如单元测试里直接构造的字符串）原样返回，不会二次转码。
std::string toUtf8(const std::string& text);

} // namespace minigit
