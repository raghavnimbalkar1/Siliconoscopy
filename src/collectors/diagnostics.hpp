#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace siliconoscopy {

struct Source {
    std::filesystem::path root;
    bool simulated = true;
};

using Number = std::optional<double>;

struct Metric {
    std::string label;
    std::string source;
    std::string unit;
    std::variant<std::monostate, double, std::string> value;
    std::string reason;
    bool warning = false;
    std::string deviceId{}; // Ephemeral kernel identity for the storage action only.

    Number number() const;
    std::string display() const;
};

using Metrics = std::vector<Metric>;

// Every field in a capture shares the timestamp of the same polling pass.
struct Capture {
    std::chrono::system_clock::time_point sampledAt;
    bool simulated = true;
    std::string kernel;
    Metrics overview;
    Metrics sensors;
    Metrics storage;
    Metrics battery;
};

Capture collect(const Source& source);
Metrics parseSmart(const std::string& device, const std::string& payload);

} // namespace siliconoscopy
