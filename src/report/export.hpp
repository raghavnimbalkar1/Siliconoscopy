#pragma once

#include "collectors/diagnostics.hpp"

namespace siliconoscopy::report {
std::string utc(std::chrono::system_clock::time_point time);
std::filesystem::path save(const Capture& capture, const Metrics& stress = {}, const Metrics& checks = {});
} // namespace siliconoscopy::report
