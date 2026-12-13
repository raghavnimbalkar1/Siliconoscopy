#pragma once

#include "collectors/diagnostics.hpp"

#include <string_view>

namespace siliconoscopy::inputs {
namespace fs = std::filesystem;

std::string trim(std::string_view text);
std::string read(const fs::path& path);
Number integer(std::string_view text);
Number scaled(const fs::path& path, double divisor = 1);
std::vector<fs::path> entries(const fs::path& path, bool* complete = nullptr);

void addText(Metrics& out, std::string label, std::string origin, std::string value,
             std::string missing = "Not reported", bool warning = false);
void addNumber(Metrics& out, std::string label, std::string origin, Number value,
               std::string unit, std::string missing = "Not reported");

Metrics systemInfo(const Source& source);
Metrics sensors(const Source& source);
Metrics batteries(const Source& source);
Metrics drives(const Source& source);
} // namespace siliconoscopy::inputs
