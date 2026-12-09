// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：定义本地编码 <-> UTF-8 的转换（解决 Windows 下中文参数乱码/崩溃） ｜ 人工修改：待补充
// ==========================================
#pragma once

#include <string>

namespace minigit {

/// 这段字节是不是合法的 UTF-8？（二进制文件判定也用它）
bool isValidUtf8(const std::string& text);

/// 把"操作系统本地编码"的文本转成 UTF-8。
///
/// Windows 的 argv 是当前代码页编码的（中文版是 GBK/936），而 JSON 规范要求 UTF-8，
/// 于是 `minigit commit -m "第一次提交"` 会让 nlohmann/json 抛 invalid UTF-8 byte。
/// 做法是标准两步转换：GBK -> UTF-16 宽字符 -> UTF-8；已经是 UTF-8 的原样返回。
std::string toUtf8(const std::string& text);

}  // namespace minigit
