// 编码工具实现：UTF-8 合法性检查，以及 Windows 下本地编码（GBK）转 UTF-8。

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

namespace minigit {

// 逐字符检查：按首字节高位确定字节数，并验证后续字节均为 10xxxxxx。
bool isValidUtf8(const std::string& text) {
    std::size_t i = 0;
    while (i < text.size()) {

        const auto byte = static_cast<unsigned char>(text[i]);
        // 首字节决定后面跟几个续字节（0~3）。
        std::size_t extra = 0;

        if (byte < 0x80) {
            extra = 0;
        } else if ((byte & 0xE0) == 0xC0) {
            extra = 1;
        } else if ((byte & 0xF0) == 0xE0) {
            extra = 2;
        } else if ((byte & 0xF8) == 0xF0) {
            extra = 3;
        } else {
            return false;
        }

        // 续字节数量不足，说明是截断的非法 UTF-8。
        if (i + extra >= text.size()) {
            return false;
        }

        // 每个续字节必须形如 10xxxxxx。
        for (std::size_t k = 1; k <= extra; ++k) {
            if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

// 已是合法 UTF-8 则原样返回；Windows 下经 UTF-16 中转成本地编码 → UTF-8。
std::string toUtf8(const std::string& text) {

    if (text.empty() || isValidUtf8(text)) {
        return text;
    }
#ifdef _WIN32

    // 第一步：按当前 ANSI 代码页（中文 Windows 为 GBK）解码为 UTF-16。
    const int wide_length =
        MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);

    if (wide_length <= 0) {
        return text;
    }

    std::wstring wide(static_cast<std::size_t>(wide_length), L'\0');

    MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                        wide_length);

    // 第二步：把 UTF-16 编码为 UTF-8。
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
    return text;
#endif
}

}
