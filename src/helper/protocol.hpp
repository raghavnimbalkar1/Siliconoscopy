#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

namespace siliconoscopy::helper {
inline constexpr char endpoint[] = "/run/silicon-helper.sock";
inline constexpr std::size_t limit = 2 * 1024 * 1024;

// Never use a caller-supplied pathname. A handle includes Linux's disk
// sequence number because unplugging a disk can free its major:minor pair.
inline bool validId(std::string_view id) {
    if (id.empty() || id.size() > 44) return false;
    int separators = 0;
    bool digit = false;
    for (const char c : id) {
        if (c >= '0' && c <= '9') digit = true;
        else if (c == ':' && digit) { ++separators; digit = false; }
        else return false;
    }
    return digit && separators == 2;
}

inline bool validCapture(std::string_view name) {
    return name.size() == 14 && name.starts_with("capture-") &&
           std::all_of(name.begin()+8, name.end(), [](unsigned char c) { return std::isalnum(c); });
}
} // namespace siliconoscopy::helper
