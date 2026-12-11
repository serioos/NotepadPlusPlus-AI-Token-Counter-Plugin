#pragma once

#include <cstddef>
#include <limits>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#endif

namespace tokencount {

inline std::wstring formatWithCommas(size_t value) {
    std::wstring s = std::to_wstring(value);
    int insertPos = static_cast<int>(s.length()) - 3;
    while (insertPos > 0) {
        s.insert(static_cast<size_t>(insertPos), L",");
        insertPos -= 3;
    }
    return s;
}

#ifdef _WIN32
inline std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    if (utf8.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    const int srcLen = static_cast<int>(utf8.size());
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), srcLen, nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), srcLen, wide.data(), needed);
    return wide;
}
#endif

} // namespace tokencount
