#include "helper/client.hpp"
#include "helper/protocol.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <map>
#ifdef __linux__
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace siliconoscopy::helper {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

bool enabled() {
#ifdef __linux__
    const auto* live = std::getenv("SILICONOSCOPY_LIVE");
    return live && std::string_view(live) == "1";
#else
    return false;
#endif
}

namespace {
std::string exchangeRequest(const std::string& request, const std::atomic_bool* stop = nullptr,
                            std::atomic_bool* started = nullptr) {
#ifdef __linux__
    if (!enabled()) return "ERR Live system required";
    struct Connection {
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        ~Connection() { if (fd >= 0) close(fd); }
    } peer;
    sockaddr_un address{AF_UNIX, {}};
    std::copy_n(endpoint, sizeof(endpoint), address.sun_path);
    timeval timeout{5, 0};
    if (peer.fd < 0 || setsockopt(peer.fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) ||
        connect(peer.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)))
        return "ERR Hardware service unavailable";
    for (size_t offset = 0; offset < request.size();) {
        auto n = send(peer.fd, request.data()+offset, request.size()-offset, MSG_NOSIGNAL);
        if (n <= 0) return "ERR Request failed";
        offset += n;
    }
    std::string response;
    auto deadline = Clock::now() + 30s;
    bool stopping = false;
    while (Clock::now() < deadline && response.size() <= limit) {
        if (stop && stop->load() && !stopping) {
            if (!started) return "ERR Read cancelled";
            // The same private connection carries Stop, independent of any pending drive request.
            shutdown(peer.fd, SHUT_WR);
            stopping = true;
            deadline = Clock::now() + 10s;
        }
        pollfd socket{peer.fd, POLLIN, 0};
        int ready = poll(&socket, 1, 100);
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0) break;
        char buffer[8192];
        const auto bytes = recv(peer.fd, buffer, sizeof(buffer), 0);
        if (bytes == 0 && !response.empty()) return response;
        if (bytes <= 0) break;
        response.append(buffer, bytes);
        if (started && !started->load() && response.starts_with("RUN\n")) {
            response.erase(0, 4);
            *started = true;
            if (!stopping) deadline = Clock::now() + 930s;
        }
    }
    return "ERR No complete reply from service";
#else
    (void)request;
    (void)stop;
    (void)started;
    return "ERR Linux required";
#endif
}
} // namespace

// Owned by the sampler thread. A slow disk never holds up the next temperature sample.
std::string cached(const std::string& command) {
    struct Entry {
        std::future<std::string> pending;
        Clock::time_point refresh{};
        std::string latest = "ERR Query pending";
    };
    thread_local std::map<std::string, Entry> cache;
    const auto now = Clock::now();
    // A removed disk will never request its old ID again. Collect finished
    // replies across all IDs so hotplug cannot exhaust the four query slots.
    for (auto& [id, entry] : cache) {
        if (!entry.pending.valid() || entry.pending.wait_for(0s) != std::future_status::ready) continue;
        entry.latest = entry.pending.get();
        entry.refresh = entry.latest.starts_with("ERR ") ? now+10s :
                        id == "DMI" ? Clock::time_point::max() : now+60s;
    }
    auto& item = cache[command];
    if (!item.pending.valid() && now >= item.refresh) {
        std::erase_if(cache, [&](const auto& pair) {
            return pair.first != command && !pair.second.pending.valid() && pair.second.refresh < now-60s;
        });
        const auto active = std::count_if(cache.begin(), cache.end(), [](const auto& pair) {
            return pair.second.pending.valid();
        });
        if (active < 4)
            item.pending = std::async(std::launch::async, [command] { return exchangeRequest(command+"\n"); });
    }
    return item.latest;
}

std::string readSpeed(const std::string& id, const std::atomic_bool& stop) {
    if (!validId(id)) return "ERR Select a protected data disk";
    return exchangeRequest("READ " + id + "\n", &stop);
}

std::string workload(const std::string& command, const std::atomic_bool& stop, std::atomic_bool& started) {
    return exchangeRequest(command+"\n", &stop, &started);
}

std::string copyReport(const std::filesystem::path& directory) {
    auto load = [&](const char* file) {
        std::ifstream in(directory / file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const auto name = directory.filename().string();
    const auto html = load("report.html");
    const auto json = load("report.json");
    if (!html.ends_with("</html>\n") || !json.ends_with("}\n") ||
        html.find(name) == html.npos || json.find(name) == json.npos) return "ERR RAM report incomplete";
    std::cout << "SILICON: RAM pair " << name << " html=" << html.size() << " json=" << json.size() << std::endl;
    if (!validCapture(name) || html.size() > limit || json.size() > limit) return "ERR USB report limit exceeded";
    return exchangeRequest("SAVE " + name + " " + std::to_string(html.size()) + " " +
                           std::to_string(json.size()) + "\n" + html + json);
}
} // namespace siliconoscopy::helper
