#include "helper/client.hpp"
#include "helper/protocol.hpp"
#include "collectors/diagnostics.hpp"
#include "report/export.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace siliconoscopy;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

const Metric& find(const Metrics& fields, std::string_view name) {
    for (const auto& field : fields) {
        if (field.label == name) return field;
    }
    throw std::runtime_error("Missing metric: " + std::string(name));
}

void laptop(const Capture& sample) {
    check(find(sample.overview, "Online threads").number() == 16, "Threads");
    check(find(sample.overview, "Physical cores").number() == 12, "Physical topology");
    check(find(sample.overview, "Sampled clock").number() == 2245, "cpufreq preferred");
    check(find(sample.overview, "Maximum clock").number() == 4700, "kHz to MHz");
    check(find(sample.overview, "Memory slots").number() == 2, "DMI slots");
    check(find(sample.overview, "DIMM 0 speed").display() == "3200 MT/s", "DIMM speed");
    check(find(sample.overview, "DIMM 1").display() == "Empty", "Empty slot");
    check(find(sample.overview, "BIOS version").display() == "N3MET18W", "BIOS");
    check(sample.sensors.at(0).number() == 42.5, "Package first");
    check(find(sample.sensors, "thinkpad / CPU fan").display() == "1820 RPM", "RPM");
    check(find(sample.sensors, "nvme / Composite").number() == 33, "NVMe");
    check(find(sample.sensors, "i915 / GPU").number() == 38, "GPU");
    check(find(sample.sensors, "acpitz").number() == 35.8, "Thermal zone");
    check(find(sample.battery, "BAT0 / Health").display() == "80%", "48 / 60 Wh");
    check(find(sample.battery, "BAT0 / Power").display() == "8.6 W", "Power");
    check(find(sample.battery, "BAT0 / Voltage").display() == "11.9 V", "Voltage");
    check(find(sample.battery, "BAT0 / Cycles").number() == 187, "Cycle count");
    check(find(sample.storage, "nvme0n1 / Wear used").number() == 4, "NVMe wear");
    const auto& access = find(sample.storage, "nvme0n1 / Block access");
    check(access.display() == "Read-only" && !access.warning, "Read-only disk");
    check(find(sample.storage, "nvme0n1 / Power-on time").number() == 2148, "NVMe hours");
}

void desktop(const Capture& sample) {
    check(find(sample.battery, "Power supply").display().starts_with("AC desktop"), "No battery");
    check(find(sample.overview, "Physical cores").number() == 2, "Distinct sockets");
    check(find(sample.overview, "Sampled clock").number() == 2199.5, "cpuinfo fallback");
    check(find(sample.overview, "Usable memory").number() == 8, "MemTotal");
    check(find(sample.overview, "Available memory").number() == 6, "MemAvailable");
    check(sample.sensors.at(0).number() == 39.25, "Thermal zone only");
    check(find(sample.storage, "sda / SMART").display() == "Passed", "ATA health");
    const auto& access = find(sample.storage, "sda / Block access");
    check(access.display() == "Writable" && access.warning, "Writable disk with passing SMART");
    check(!find(sample.storage, "sda / Wear used").number(), "Do not guess ATA wear");
}

void batteries() {
    const fs::path root = "battery-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    check(fs::create_directory(root), "Scratch folder already exists");
    const auto pack = root / "sys/class/power_supply/BAT0";
    fs::create_directories(pack);
    auto read = [&] { return collect({root}).battery; };
    std::ofstream(pack / "energy_full") << 0;
    std::ofstream(pack / "energy_full_design") << 60000000;
    check(find(read(), "BAT0 / Health").number() == 0, "Real zero");
    std::ofstream(pack / "energy_full") << 61000000;
    check(find(read(), "BAT0 / Health").number().value() > 100, "Unclamped health");
    std::ofstream(pack / "energy_full_design") << 0;
    std::ofstream(pack / "charge_full_design") << 5000000;
    check(!find(read(), "BAT0 / Health").number(), "Zero design, mismatched units");
    std::ofstream(pack / "charge_full") << 4500000;
    std::ofstream(pack / "current_now") << -2000000;
    std::ofstream(pack / "voltage_now") << 12000000;
    check(find(read(), "BAT0 / Health").number() == 90, "Charge pair");
    check(find(read(), "BAT0 / Power").number() == 24, "Current-derived power");
    fs::remove_all(root);
}

void smart() {
    check(parseSmart("sda", "{broken").at(0).warning, "Invalid JSON");
    check(!parseSmart("sda", "{}").at(0).reason.empty(), "Missing health");
    const auto fields = parseSmart("sda", R"({"smartctl":{"exit_status":8},"smart_status":{"passed":true},
        "nvme_smart_health_information_log":{"percentage_used":107}})");
    check(fields.at(0).display() == "Failed", "Failure bit has priority");
    check(find(fields, "sda / Wear used").number() == 107, "Wear can exceed 100%");
}

void reports(const Capture& sample) {
    const auto folder = report::save(sample);
    auto json = nlohmann::json::parse(std::ifstream(folder / "report.json"));
    std::ifstream file(folder / "report.html");
    const std::string html{std::istreambuf_iterator<char>(file), {}};
    const auto id = json.at("capture_id").get<std::string>();
    const auto timestamp = report::utc(sample.sampledAt);
    check(folder.filename() == id && html.find(id) != html.npos, "Capture ID differs");
    check(json.at("sampled_at") == timestamp && html.find(timestamp) != html.npos, "Time differs");
    check(html.find("A&amp;B &lt;slot 1&gt;") != html.npos && html.find("<slot 1>") == html.npos,
          "Unescaped board vendor");
    check(json.dump().find("A&B <slot 1>") != std::string::npos, "JSON round trip");
    check(json.at("sensors").at(0).at("value") == 39.25, "Numeric JSON");
    for (auto key : {"overview", "sensors", "storage", "battery"}) {
        for (const auto& metric : json.at(key)) {
            check(!metric.at("source").empty() && metric.at("sampled_at") == timestamp, "Metadata");
            if (!metric.at("available").get<bool>()) {
                check(metric.at("value").is_null() && !metric.at("reason").empty(), "Missing value");
            }
            if (!metric.at("value").is_string()) {
                check(html.find(metric.at("display").get<std::string>()) != html.npos, "HTML value");
            }
        }
    }
    fs::remove_all(folder);
}
} // namespace

int main(int argc, char** argv) try {
    check(argc == 3, "Expected scenario and fixtures directory");
    const std::string scenario = argv[1];
    const fs::path fixtures = argv[2];
    if (scenario == "protocol") {
        // A disappeared disk never gets polled again. Its completed request
        // must release a slot even when only the fifth ID is still present.
        if (!helper::enabled()) {
            for (int seq = 1; seq <= 4; ++seq)
                helper::cached("SMART 8:0:" + std::to_string(seq));
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (helper::cached("SMART 8:0:5") == "ERR Query pending") {
                check(std::chrono::steady_clock::now() < limit, "Disconnected drives exhausted query slots");
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        check(helper::validId("259:12:130"), "Kernel identity");
        for (auto bad : {"", "sda", "/dev/sda", "8:0", "8::1", "8:0:1\n", "8:0:1:2", "8:0:../"})
            check(!helper::validId(bad), "Invalid handle accepted");
        check(helper::validCapture("capture-abc123"), "Generated name");
        for (auto bad : {"capture-../dir", "CAPTURE-123456", "capture-1234567", "capture-abc12\n"})
            check(!helper::validCapture(bad), "Invalid name accepted");
    } else if (scenario == "smart") smart();
    else if (scenario == "battery") batteries();
    else if (scenario == "report") reports(collect({fixtures / "desktop"}));
    else {
        const auto sample = collect({fixtures / scenario});
        if (scenario == "laptop") laptop(sample);
        else if (scenario == "desktop") desktop(sample);
        else if (scenario == "missing-sensor") {
            check(!sample.sensors.at(0).number(), "Missing temperature");
            check(!sample.battery.at(0).reason.empty(), "Failed battery scan");
        } else if (scenario == "failing-disk") {
            const auto& access = find(sample.storage, "sda / Block access");
            check(access.reason == "Unknown" && access.warning, "No flag must not imply protection");
            check(find(sample.storage, "sda / SMART").display() == "Failed", "Failed health");
            check(find(sample.storage, "sda / SMART exit code").number() == 76, "Exit bits");
            check(find(sample.storage, "sda / Power-on time").number() == 61300, "Evidence retained");
        } else throw std::runtime_error("Unknown test scenario");
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
