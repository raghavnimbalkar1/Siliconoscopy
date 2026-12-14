#pragma once

#include <atomic>
#include <filesystem>
#include <string>

namespace siliconoscopy::helper {
bool enabled();
std::string cached(const std::string& command);
std::string readSpeed(const std::string& id, const std::atomic_bool& stop);
std::string copyReport(const std::filesystem::path& directory);
} // namespace siliconoscopy::helper
