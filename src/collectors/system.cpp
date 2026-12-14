#include "helper/client.hpp"
#include "collectors/inputs.hpp"

#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace siliconoscopy::inputs {
namespace {
using Fields = std::map<std::string, std::string>;

void parseField(Fields& fields, const std::string& line) {
    const auto pos = line.find(':');
    if (pos == std::string::npos) return;
    fields[trim(line.substr(0, pos))] = trim(line.substr(pos + 1));
}

void processor(Metrics& out, const fs::path& root) {
    const std::string origin = "/proc/cpuinfo";
    const std::string cpu = "/sys/devices/system/cpu/";
    std::ifstream input(root / "proc/cpuinfo");
    std::string line;
    std::set<std::pair<std::string, std::string>> cores;
    std::set<std::string> threads;
    Fields first;
    bool complete = true;
    bool sysfsTopology = false;
    while (input) {
        Fields record;
        while (std::getline(input, line) && !line.empty()) parseField(record, line);
        const auto& id = record["processor"];
        if (!integer(id) || !threads.insert(id).second) continue;
        if (first.empty()) first = record;
        const auto topology = root / "sys/devices/system/cpu" / ("cpu" + id) / "topology";
        auto package = read(topology / "physical_package_id");
        auto core = read(topology / "core_id");
        if (package.empty() || core.empty()) {
            package = record["physical id"];
            core = record["core id"];
        } else {
            sysfsTopology = true;
        }
        if (!integer(package) || !integer(core) || package == "-1" || core == "-1") complete = false;
        else cores.emplace(package, core);
    }
    addText(out, "Processor", origin, first["model name"]);
    addNumber(out, "Physical cores", sysfsTopology ? cpu + "cpu*/topology + " + origin : origin,
              complete && !cores.empty() ? Number(cores.size()) : std::nullopt, "", "Incomplete topology");
    addNumber(out, "Online threads", origin, threads.empty() ? std::nullopt : Number(threads.size()), "");

    const auto policy = cpu + "cpu" + first["processor"] + "/cpufreq/";
    auto current = scaled(root / (policy.substr(1) + "scaling_cur_freq"), 1000);
    std::string clockSource = policy + "scaling_cur_freq";
    if (!current) {
        std::istringstream mhz(first["cpu MHz"]);
        double value;
        char extra;
        if ((mhz >> value) && !(mhz >> extra) && std::isfinite(value) && value > 0) current = value;
        clockSource = origin;
    }
    addNumber(out, "Sampled clock", clockSource, current, "MHz");
    addNumber(out, "Maximum clock", policy + "cpuinfo_max_freq",
              scaled(root / (policy.substr(1) + "cpuinfo_max_freq"), 1000), "MHz");
}

void memory(Metrics& out, const fs::path& root) {
    std::ifstream input(root / "proc/meminfo");
    std::string line;
    Fields fields;
    while (std::getline(input, line)) parseField(fields, line);
    for (const auto* key : {"MemTotal", "MemAvailable"}) {
        const auto& text = fields[key];
        auto kib = text.ends_with(" kB") ? integer(text.substr(0, text.size() - 3)) : std::nullopt;
        if (kib && *kib < 0) kib.reset();
        addNumber(out, std::string_view(key) == "MemTotal" ? "Usable memory" : "Available memory",
                  "/proc/meminfo", kib ? Number(*kib / 1048576) : std::nullopt, "GiB");
    }
}

void memorySlots(Metrics& out, const Source& source) {
    const std::string origin = "dmidecode --type 16,17";
    std::string payload;
    if (source.simulated) {
        std::ifstream file(source.root / "commands/dmidecode.txt");
        payload.assign(std::istreambuf_iterator<char>(file), {});
    } else if (helper::enabled()) payload = helper::cached("DMI");
    if (payload.empty() || payload.starts_with("ERR ")) {
        addText(out, "Memory slots", origin, {}, !payload.empty() ? payload.substr(4) :
                source.simulated ? "No recorded DMI output" : "Requires helper");
        return;
    }
    std::istringstream input(payload);
    std::string line;
    Number slots;
    std::vector<Fields> modules;
    while (std::getline(input, line)) {
        if (line != "Physical Memory Array" && line != "Memory Device") continue;
        Fields fields;
        while (std::getline(input, line) && !trim(line).empty()) parseField(fields, line);
        if (fields.contains("Number Of Devices")) {
            auto count = integer(fields["Number Of Devices"]);
            if (count && *count >= 0) slots = slots.value_or(0) + *count;
        } else if (fields.contains("Size")) {
            modules.push_back(std::move(fields));
        }
    }
    if (!slots && !modules.empty()) slots = modules.size();
    addNumber(out, "Memory slots", origin, slots, "", "No memory devices reported");
    for (auto& module : modules) {
        const auto slot = module["Locator"].empty() ? "Memory module" : module["Locator"];
        if (module["Size"] == "No Module Installed") {
            addText(out, slot, origin, "Empty");
            continue;
        }
        addText(out, slot, origin, module["Size"] == "Unknown" ? "" : module["Size"]);
        auto speed = module["Configured Memory Speed"];
        if (speed.empty() || speed == "Unknown") speed = module["Speed"];
        if (speed.ends_with(" MT/s")) {
            addNumber(out, slot + " speed", origin, integer(speed.substr(0, speed.size() - 5)), "MT/s");
        } else {
            addText(out, slot + " speed", origin, speed == "Unknown" ? "" : speed);
        }
    }
}
} // namespace

Metrics systemInfo(const Source& source) {
    Metrics out;
    processor(out, source.root);
    memory(out, source.root);
    const std::string dmi = "sys/devices/virtual/dmi/id/";
    for (const auto& [key, label] : {std::pair{"board_vendor", "Board vendor"}, {"board_name", "Motherboard"},
                                     {"bios_version", "BIOS version"}, {"bios_date", "BIOS date"}}) {
        addText(out, label, "/" + dmi + key, read(source.root / (dmi + key)));
    }
    memorySlots(out, source);
    return out;
}
} // namespace siliconoscopy
