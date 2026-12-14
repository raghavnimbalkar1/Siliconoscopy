#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <string_view>

namespace siliconoscopy::jobs {
using Clock = std::chrono::steady_clock;
inline constexpr std::array modes{"CPU", "RAM", "BOTH"};
inline constexpr std::array seconds{60, 300, 900};

struct Plan {
    std::string mode;
    int duration = 0;

    std::string command() const { return "STRESS " + mode + " " + std::to_string(duration); }
};

inline Plan parse(std::string_view request) {
    for (auto mode : modes) {
        for (int duration : seconds) {
            Plan candidate{mode, duration};
            if (request == candidate.command()) return candidate;
        }
    }
    return {};
}

// Leave 512 MiB for the system and at least 96 MiB for worker overhead.
inline int memoryMiB(int available) {
    return std::max(0, std::min(available / 4, available - 512 - 96));
}

struct Deadline {
    Clock::time_point start;
    int seconds;
    bool expired(Clock::time_point now) const {
        return now >= start + std::chrono::seconds(seconds);
    }
};

#ifdef __linux__
std::string supervise(int client, const std::string& request);
#endif
} // namespace siliconoscopy::jobs
