#include "collectors/inputs.hpp"

#include <algorithm>
#include <set>

namespace siliconoscopy::inputs {
namespace {
void addSensor(Metrics& out, const fs::path& root, const fs::path& file,
               const std::string& label, bool fan) {
    const auto raw = read(file);
    auto value = integer(raw);
    if (fan && value && *value < 0) value.reset();
    if (!fan && value) *value /= 1000.0;
    addNumber(out, label, "/" + file.lexically_relative(root).string(), value, fan ? "RPM" : "°C",
              raw.empty() ? "Sensor unavailable" : "Invalid sensor value");
}

// Prefer a CPU package measurement to individual cores. A GPU or disk must
// never be presented as the CPU just because it happened to enumerate first.
int priority(const Metric& sensor) {
    if (sensor.unit == "RPM") return 4;
    const auto& label = sensor.label;
    if (label.find("Package id") != label.npos || label.find("Tctl") != label.npos) return 0;
    if (label.starts_with("coretemp") || label.starts_with("k10temp") ||
        label.starts_with("zenpower") || label.starts_with("x86_pkg_temp") ||
        label.starts_with("cpu")) return 1;
    return 2;
}
} // namespace

Metrics sensors(const Source& source) {
    Metrics out;
    for (const auto& chip : entries(source.root / "sys/class/hwmon")) {
        std::string name = read(chip / "name");
        if (name.empty()) name = chip.filename().string();
        std::set<std::string> channels;
        for (const auto& path : entries(chip)) {
            const std::string field = path.filename().string();
            if (!field.starts_with("temp") && !field.starts_with("fan")) continue;
            if (field.ends_with("_input") || field.ends_with("_label")) {
                channels.insert(field.substr(0, field.size() - 6));
            }
        }
        for (const auto& channel : channels) {
            auto label = read(chip / (channel + "_label"));
            if (label.empty()) label = channel;
            addSensor(out, source.root, chip / (channel + "_input"), name + " / " + label,
                      channel.starts_with("fan"));
        }
    }
    for (const auto& zone : entries(source.root / "sys/class/thermal")) {
        if (!zone.filename().string().starts_with("thermal_zone")) continue;
        auto name = read(zone / "type");
        if (name.empty()) name = zone.filename().string();
        addSensor(out, source.root, zone / "temp", name, false);
    }
    std::stable_sort(out.begin(), out.end(), [](const Metric& a, const Metric& b) {
        return priority(a) < priority(b);
    });
    return out;
}
} // namespace siliconoscopy
