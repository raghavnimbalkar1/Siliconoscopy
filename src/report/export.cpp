#include "report/export.hpp"

#include <nlohmann/json.hpp>

#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/statfs.h>
#endif

namespace siliconoscopy::report {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;

std::string escape(std::string_view text) {
    std::string result;
    for (char c : text) {
        switch (c) {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        case '"': result += "&quot;"; break;
        case '\'': result += "&#39;"; break;
        default: result += c;
        }
    }
    return result;
}

fs::path temporaryVolume() {
#ifdef __linux__
    // The development guest may put /tmp on its virtual system disk.
    constexpr unsigned long tmpfsMagic = 0x01021994;
    for (const auto* mount : {"/tmp", "/dev/shm"}) {
        struct statfs info{};
        if (::statfs(mount, &info) == 0 && info.f_type == tmpfsMagic) return mount;
    }
    throw std::runtime_error("No RAM-backed report directory available");
#else
    return fs::temp_directory_path();
#endif
}

void privateDirectory(const fs::path& path) {
    if (::mkdir(path.c_str(), 0700) < 0 && errno != EEXIST) {
        throw std::runtime_error("Cannot create report directory");
    }
    struct stat info{};
    if (::lstat(path.c_str(), &info) < 0 || !S_ISDIR(info.st_mode) ||
        info.st_uid != ::geteuid() || (info.st_mode & 0077)) {
        throw std::runtime_error("Report directory must be private");
    }
}

void write(const fs::path& path, const std::string& text) {
    std::ofstream file;
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.open(path);
    file << text;
    file.close();
}

void render(const Capture& capture, const fs::path& directory, const std::string& id,
            const Metrics& stress, const Metrics& checks) {
    const auto time = utc(capture.sampledAt);
    const std::string mode = capture.simulated ? "Simulated data" : "Live Linux";
    const auto kernel = capture.kernel.empty() ? "Unavailable" : capture.kernel;
    Json document = {{"schema_version", 1}, {"capture_id", id}, {"sampled_at", time},
                     {"simulated", capture.simulated}, {"kernel", kernel}};
    std::ostringstream html;
    html << R"(<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Siliconoscopy diagnostic report</title>
<style>
body{max-width:960px;margin:3rem auto;padding:0 4%;font:16px/1.5 system-ui;color:#192729}
h2{color:#226148;margin-top:2rem}table{border-collapse:collapse;width:100%;table-layout:fixed}
th,td{text-align:left;border-bottom:1px solid #cddbd7;padding:.5rem;overflow-wrap:anywhere}
th{width:26%}td:last-child{color:#4c6165;font:13px monospace}
.warning{color:#ac3909;font-weight:bold}tr{break-inside:avoid}
</style><body><h1>Siliconoscopy</h1><p>)" << mode << " · " << time << " · " << id
         << "</p><p>Kernel " << escape(kernel) << "</p>";
    auto section = [&](const char* key, const char* title, const Metrics& fields) {
        auto& items = document[key] = Json::array();
        html << "<h2>" << title << "</h2>";
        if (fields.empty()) html << "<p>No readings available</p>";
        html << "<table>";
        for (const auto& field : fields) {
            Json value = nullptr;
            if (auto n = field.number()) value = *n;
            else if (auto text = std::get_if<std::string>(&field.value)) value = *text;
            const auto display = field.display();
            items.push_back({{"label", field.label}, {"source", field.source}, {"sampled_at", time},
                             {"value", value}, {"unit", field.unit}, {"display", display},
                             {"available", !value.is_null()}, {"reason", field.reason}, {"warning", field.warning}});
            html << "<tr><th>" << escape(field.label) << "</th><td"
                 << (field.warning ? " class=\"warning\"" : "") << ">" << escape(display);
            if (!field.reason.empty()) html << " · " << escape(field.reason);
            html << "</td><td>" << escape(field.source) << "</td></tr>";
        }
        html << "</table>";
    };
    section("overview", "System and firmware", capture.overview);
    section("sensors", "Temperatures and fans", capture.sensors);
    section("storage", "Storage health", capture.storage);
    section("battery", "Power supplies", capture.battery);
    if (!stress.empty()) section("stress", "CPU and memory stress", stress);
    if (!checks.empty()) section("verification", "Interactive verification", checks);
    html << "</body></html>\n";
    write(directory / "report.json", document.dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
    write(directory / "report.html", html.str());
}
} // namespace

std::string utc(std::chrono::system_clock::time_point time) {
    const auto seconds = std::chrono::system_clock::to_time_t(time);
    std::tm calendar{};
    gmtime_r(&seconds, &calendar);
    std::ostringstream out;
    out << std::put_time(&calendar, "%Y-%m-%dT%H:%M:%SZ");
    return out.str();
}

fs::path save(const Capture& capture, const Metrics& stress, const Metrics& checks) {
    const auto base = temporaryVolume() / "siliconoscopy";
    privateDirectory(base);
    const auto reports = base / "reports";
    privateDirectory(reports);
    auto pattern = (reports / ".capture-XXXXXX").string();
    if (!::mkdtemp(pattern.data())) throw std::runtime_error("Cannot stage report");
    const fs::path staging(pattern);
    const auto destination = reports / staging.filename().string().substr(1);
    try {
        render(capture, staging, destination.filename().string(), stress, checks);
        fs::rename(staging, destination);
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        throw;
    }
    return destination;
}
} // namespace siliconoscopy::report
