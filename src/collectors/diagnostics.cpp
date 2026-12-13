#include "collectors/inputs.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace siliconoscopy {
Number Metric::number() const {
    if (const auto* n = std::get_if<double>(&value)) return *n;
    return std::nullopt;
}

std::string Metric::display() const {
    if (const auto* text = std::get_if<std::string>(&value)) return *text;
    const auto n = number();
    if (!n) return "Unavailable";
    std::ostringstream out;
    out << std::fixed << std::setprecision(std::floor(*n) == *n ? 0 : 2) << *n;
    std::string result = out.str();
    if (result.find('.') != std::string::npos) {
        while (result.back() == '0') result.pop_back();
        if (result.back() == '.') result.pop_back();
    }
    if (!unit.empty()) result += (unit == "%" ? "" : " ") + unit;
    return result;
}

Capture collect(const Source& source) {
    Capture result;
    result.simulated = source.simulated;
    result.kernel = inputs::read(source.root / "proc/sys/kernel/osrelease");
    result.overview = inputs::systemInfo(source);
    result.sensors = inputs::sensors(source);
    result.storage = inputs::drives(source);
    result.battery = inputs::batteries(source);
    result.sampledAt = std::chrono::system_clock::now();
    return result;
}

namespace inputs {
std::string trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == text.npos) return {};
    return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

std::string read(const fs::path& path) {
    std::ifstream input(path);
    std::string value;
    std::getline(input, value);
    return trim(value);
}

Number integer(std::string_view text) {
    long long number;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
    return static_cast<double>(number);
}

Number scaled(const fs::path& path, double divisor) {
    const auto n = integer(read(path));
    if (!n || *n < 0) return std::nullopt;
    return *n / divisor;
}

std::vector<fs::path> entries(const fs::path& path, bool* complete) {
    std::vector<fs::path> result;
    std::error_code error;
    fs::directory_iterator it(path, error);
    while (!error && it != fs::directory_iterator{}) {
        result.push_back(it->path());
        it.increment(error);
    }
    if (complete) *complete = !error;
    std::sort(result.begin(), result.end());
    return result;
}

void addText(Metrics& out, std::string label, std::string origin, std::string value,
             std::string missing, bool warning) {
    Metric field{std::move(label), std::move(origin), {}, {}, {}, warning};
    if (value.empty()) field.reason = std::move(missing);
    else field.value = std::move(value);
    out.push_back(std::move(field));
}

void addNumber(Metrics& out, std::string label, std::string origin, Number value,
               std::string unit, std::string missing) {
    Metric field{std::move(label), std::move(origin), std::move(unit), {}, {}};
    if (value && std::isfinite(*value)) field.value = *value;
    else field.reason = std::move(missing);
    out.push_back(std::move(field));
}
} // namespace inputs
} // namespace siliconoscopy
