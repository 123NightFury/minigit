// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现 Windows 代码页到 UTF-8 的转换（其它平台直接原样返回）
// 人工修改：待补充
// ==========================================
#include "Encoding.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace minigit
{

bool isValidUtf8(const std::string& text)
{
    std::size_t i = 0;
    while (i < text.size())
    {
        const auto byte = static_cast<unsigned char>(text[i]);
        std::size_t extra = 0;

        if (byte < 0x80) {
            extra = 0;
        }
        else if ((byte & 0xE0) == 0xC0) {
            extra = 1;
        }
        else if ((byte & 0xF0) == 0xE0) {
            extra = 2;
        }
        else if ((byte & 0xF8) == 0xF0) {
            extra = 3;
        }
        else {
            return false;
        }

        if (i + extra >= text.size()) {
            return false;
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

std::string toUtf8(const std::string& text)
{
    if (text.empty() || isValidUtf8(text)) {
        return text;
    }

#ifdef _WIN32
    // 第一步：本地代码页（GBK）-> UTF-16 宽字符
    const int wide_length =
        MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (wide_length <= 0) {
        return text;
    }

    std::wstring wide(static_cast<std::size_t>(wide_length), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                        wide_length);

    // 第二步：UTF-16 宽字符 -> UTF-8
    const int utf8_length =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_length, nullptr, 0, nullptr, nullptr);
    if (utf8_length <= 0) {
        return text;
    }

    std::string utf8(static_cast<std::size_t>(utf8_length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_length, utf8.data(), utf8_length, nullptr,
                        nullptr);
    return utf8;
#else
    return text; // Linux / macOS 的 argv 本来就是 UTF-8
#endif
}

} // namespace minigit
