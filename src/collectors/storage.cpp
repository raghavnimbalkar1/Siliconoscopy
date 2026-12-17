#include "helper/client.hpp"
#include "helper/protocol.hpp"
#include "collectors/inputs.hpp"

#include <nlohmann/json.hpp>

#include <fstream>
#include <iterator>

namespace siliconoscopy {
namespace {
using Json = nlohmann::json;

const Json* field(const Json& json, const char* path) {
    const Json::json_pointer key(path);
    return json.contains(key) ? &json.at(key) : nullptr;
}

Number numeric(const Json& json, const char* path) {
    const auto* value = field(json, path);
    if (!value || !value->is_number_integer()) return {};
    return value->get<double>();
}

std::string warnings(int bits) {
    std::string result;
    const char* meanings[] = {"Command error", "Device unavailable", "SMART query error",
                              "Disk failing", "Threshold exceeded", "Past threshold failure",
                              "Error log entries", "Self-test errors"};
    for (unsigned bit = 0; bit < 8; ++bit) {
        if (!(bits & (1 << bit))) continue;
        if (!result.empty()) result += ", ";
        result += meanings[bit];
    }
    return result;
}

std::string readRecording(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) return {};
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
} // namespace

Metrics parseSmart(const std::string& device, const std::string& payload) {
    using namespace inputs;
    Metrics out;
    const std::string source = "smartctl -a -j /dev/" + device;
    const std::string prefix = device + " / ";
    auto json = Json::parse(payload, nullptr, false);
    if (!json.is_object()) {
        addText(out, prefix + "SMART", source, "", "Invalid SMART JSON", true);
        return out;
    }
    const auto code = numeric(json, "/smartctl/exit_status");
    const bool validCode = code && *code >= 0 && *code <= 255;
    const int bits = validCode ? static_cast<int>(*code) : 0;
    const auto* passed = field(json, "/smart_status/passed");
    const bool reported = passed && passed->is_boolean();
    const bool failed = (bits & 8) || (reported && !passed->get<bool>());
    std::string status;
    if (failed) status = "Failed";
    else if (bits != 0) status = "Warning";
    else if (reported) status = "Passed";
    addText(out, prefix + "SMART", source, status, "Health not reported", failed || bits != 0);

    const auto* log = field(json, "/nvme_smart_health_information_log");
    auto hours = numeric(json, "/power_on_time/hours");
    auto temp = numeric(json, "/temperature/current");
    Number wear;
    if (log) {
        if (!hours) hours = numeric(*log, "/power_on_hours");
        if (!temp) temp = numeric(*log, "/temperature");
        wear = numeric(*log, "/percentage_used");
    }
    addNumber(out, prefix + "Temperature", source, temp, "°C");
    addNumber(out, prefix + "Power-on time", source, hours && *hours >= 0 ? hours : Number{}, "h");
    addNumber(out, prefix + "Wear used", source, wear && *wear >= 0 ? wear : Number{}, "%",
              "No supported wear indicator");
    addNumber(out, prefix + "SMART exit code", source, validCode ? code : Number{}, "");
    if (bits) addText(out, prefix + "SMART evidence", source, warnings(bits), "", true);
    return out;
}

namespace inputs {
Metrics drives(const Source& source) {
    Metrics out;
    const bool live = !source.simulated && helper::enabled();
    const auto boot = live ? read("/run/silicon-boot-id") : std::string{};
    bool dataDisk = false;
    bool complete;
    for (const auto& disk : entries(source.root / "sys/block", &complete)) {
        const auto name = disk.filename().string();
        if (!name.starts_with("sd") && !name.starts_with("nvme") && !name.starts_with("vd") &&
            !name.starts_with("mmcblk") && !name.starts_with("hd")) continue;
        if (name.find("boot") != name.npos || name.ends_with("rpmb")) continue;
        const std::string path = "/sys/block/" + name + "/";
        const auto first = out.size();
        const auto prefix = name + " / ";
        addText(out, prefix + "Drive", path + "device/model", read(disk / "device/model"));
        const auto sectors = scaled(disk / "size");
        addNumber(out, prefix + "Capacity", path + "size",
                  sectors ? Number(*sectors * 512.0 / 1e9) : Number{}, "GB");
        // Report the kernel's whole-device flag independently of filesystem mounts.
        const auto flag = read(disk / "ro");
        const auto access = flag == "1" ? "Read-only" : flag == "0" ? "Writable" : "";
        addText(out, prefix + "Block access", path + "ro", access, "Unknown", flag != "1");
        std::string recording;
        if (source.simulated) recording = readRecording(source.root / "commands/smartctl" / (name + ".json"));
        if (live) {
            const auto id = read(disk / "dev") + ":" + read(disk / "diskseq");
            if (id == boot) {
                addText(out, prefix + "Role", path + "dev", "Boot medium");
                continue;
            }
            dataDisk = true;
            if (flag != "1" || !helper::validId(id)) continue;
            bool scanned;
            int partitions = 0;
            for (const auto& child : entries(disk, &scanned)) {
                const auto part = child.filename().string();
                if (!part.starts_with(name) || read(child / "partition").empty()) continue;
                ++partitions;
                const auto record = "/run/silicon-volumes/" + id + "-" + part;
                auto decision = read(record);
                addText(out, prefix + part, record, decision, "No boot-time mount",
                        decision.starts_with("Closed"));
            }
            if (scanned && !partitions)
                addText(out, prefix + "Layout", path, "Unpartitioned");
            recording = helper::cached("SMART " + id);
            auto speed = read("/run/silicon-results/" + id);
            addText(out, prefix + "Read speed", "Sequential read /dev/" + name, speed, "Press B to test");
            auto smart = recording.starts_with("ERR ") ? Metrics{} : parseSmart(name, recording);
            if (smart.empty())
                addText(smart, prefix + "SMART", "smartctl -a -j /dev/" + name, {}, recording.substr(4));
            out.insert(out.end(), smart.begin(), smart.end());
            for (auto i = first; i < out.size(); ++i) out[i].deviceId = id;
        } else if (recording.empty()) {
            addText(out, prefix + "SMART", "smartctl -a -j /dev/" + name, {},
                    source.simulated ? "No recorded SMART data" : "Requires helper");
        } else {
            auto smart = parseSmart(name, recording);
            out.insert(out.end(), smart.begin(), smart.end());
        }
    }
    if (live && !dataDisk && complete) {
        addText(out, "Storage", "/sys/block", "No internal drives detected");
    } else if (out.empty()) {
        addText(out, "Drives", "/sys/block", complete ? "No supported drives detected" : "",
                "Drive scan unavailable");
    }
    return out;
}
} // namespace inputs
} // namespace siliconoscopy
