#include "collectors/inputs.hpp"

#include <cmath>

namespace siliconoscopy::inputs {
namespace {
void addPack(Metrics& out, const fs::path& pack) {
    const std::string name = pack.filename().string();
    const std::string path = "/sys/class/power_supply/" + name + "/";
    const std::string prefix = name + " / ";
    std::string kind = "energy";
    auto full = scaled(pack / "energy_full", 1e6);
    auto design = scaled(pack / "energy_full_design", 1e6);
    // Do not mix watt-hours from one pair with ampere-hours from another.
    if (!full || !design || *design == 0) {
        const auto charge = scaled(pack / "charge_full", 1e6);
        const auto rated = scaled(pack / "charge_full_design", 1e6);
        if (charge && rated && *rated > 0) {
            kind = "charge";
            full = charge;
            design = rated;
        }
    }
    const std::string unit = kind == "energy" ? "Wh" : "Ah";
    Number health;
    if (full && design && *design > 0) health = 100.0 * *full / *design;
    addNumber(out, prefix + "Health", path + kind + "_full / " + kind + "_full_design",
              health, "%", "Missing capacities or invalid design value");
    addText(out, prefix + "Status", path + "status", read(pack / "status"));
    addNumber(out, prefix + "Full capacity", path + kind + "_full", full, unit);
    addNumber(out, prefix + "Design capacity", path + kind + "_full_design", design, unit);

    const auto volts = scaled(pack / "voltage_now", 1e6);
    auto power = integer(read(pack / "power_now"));
    std::string powerSource = path + "power_now";
    if (power) {
        power = std::abs(*power) / 1e6;
    } else {
        powerSource = path + "current_now × voltage_now";
        auto current = integer(read(pack / "current_now"));
        if (current && volts) power = std::abs(*current * *volts) / 1e6;
    }
    addNumber(out, prefix + "Power", powerSource, power, "W");
    addNumber(out, prefix + "Voltage", path + "voltage_now", volts, "V");
    addNumber(out, prefix + "Cycles", path + "cycle_count", scaled(pack / "cycle_count"), "cycles");
}
} // namespace

Metrics batteries(const Source& source) {
    Metrics out;
    bool complete;
    for (const auto& pack : entries(source.root / "sys/class/power_supply", &complete)) {
        const auto type = read(pack / "type");
        if (type.empty() && !pack.filename().string().starts_with("BAT")) {
            complete = false;
            continue;
        }
        if (!type.empty() && type != "Battery") continue;
        if (read(pack / "scope") == "Device" || read(pack / "present") == "0") continue;
        addPack(out, pack);
    }
    if (out.empty()) {
        addText(out, "Power supply", "/sys/class/power_supply",
                complete ? "AC desktop / no battery detected" : "", "Power supply scan unavailable");
    }
    return out;
}
} // namespace siliconoscopy
