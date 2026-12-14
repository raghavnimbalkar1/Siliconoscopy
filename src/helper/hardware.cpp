#include "helper/linux.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>

namespace siliconoscopy::helper {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Only fixed commands are reachable. stderr is never mixed with the JSON.
std::string query(const char* tool, std::initializer_list<const char*> arguments, bool smart = false) {
    int ends[2];
    require(pipe2(ends, O_CLOEXEC) == 0, "Cannot create query pipe");
    Fd input(ends[0]);
    std::array<char*, 10> argv{};
    argv[0] = const_cast<char*>(tool);
    size_t i = 1;
    for (auto arg : arguments) argv[i++] = const_cast<char*>(arg);
    char locale[] = "LC_ALL=C";
    char* env[]{locale, nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid{};
    int error = posix_spawn(&pid, tool, &actions, nullptr, argv.data(), env);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    require(error == 0, "Cannot start hardware query");
    const auto deadline = Clock::now() + 8s;
    std::string output;
    int status{};
    for (;;) {
        if (Clock::now() >= deadline || output.size() > limit) {
            kill(pid, SIGKILL);
            waitpid(pid, nullptr, 0);
            throw std::runtime_error("Query exceeded time or output limit");
        }
        pollfd pipe{input, POLLIN, 0};
        if (poll(&pipe, 1, 100) <= 0) continue;
        char buffer[8192];
        const auto count = read(input, buffer, sizeof(buffer));
        if (count > 0) output.append(buffer, count);
        else if (waitpid(pid, &status, WNOHANG) == pid) break;
        else usleep(1000);
    }
    require(WIFEXITED(status) && (smart || WEXITSTATUS(status) == 0) && !output.empty(),
            "Query unavailable on this hardware");
    std::cerr << "SILICON: query " << tool << " status=" << WEXITSTATUS(status)
              << " bytes=" << output.size() << '\n';
    return output;
}

std::string benchmark(int client, const fs::path& path, const std::string& number,
                      const std::string& id, int buffered) {
    Fd mutex("/run/live/benchmark.lock", O_CREAT | O_RDWR);
    lock(mutex);
    constexpr size_t chunk = 1024 * 1024;
    unsigned long long size{};
    int logical{};
    require(ioctl(buffered, static_cast<int>(BLKGETSIZE64), &size) == 0 && ioctl(buffered, BLKSSZGET, &logical) == 0 &&
            logical >= 512 && logical <= static_cast<int>(chunk) && chunk % logical == 0,
            "Unknown disk geometry");
    const auto target = std::min<unsigned long long>(size, 512ULL * chunk);
    const size_t alignment = std::max(logical, 4096);
    void* raw{};
    require(posix_memalign(&raw, alignment, chunk) == 0, "Cannot allocate aligned memory");
    std::unique_ptr<void, decltype(&free)> buffer(raw, free);
    Fd direct(path, O_RDONLY | O_DIRECT);
    if (direct >= 0) verify(direct, number, id);
    else require(errno == EINVAL || errno == EOPNOTSUPP, "Cannot open disk for direct reads");
    bool useDirect = direct >= 0;
    auto start = Clock::now();
    unsigned long long bytes = 0;
    std::string reason;
    while (bytes < target) {
        pollfd peer{client, POLLIN, 0};
        if (poll(&peer, 1, 0) > 0) { reason = "cancelled"; break; }
        if (Clock::now() - start >= 10s) { reason = "time limit"; break; }
        const size_t wanted = std::min<unsigned long long>(chunk, target - bytes);
        const auto count = pread(useDirect ? int(direct) : buffered, buffer.get(), wanted, bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 && bytes == 0 && useDirect && (errno == EINVAL || errno == EOPNOTSUPP)) {
            useDirect = false;
            start = Clock::now();
            continue;
        }
        if (count <= 0) { reason = count == 0 ? "unexpected end" : "read failed"; break; }
        bytes += count;
        if (size_t(count) < wanted && count % logical) { reason = "short read"; break; }
    }
    const auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
    require(bytes && seconds > 0, "No data read");
    std::ostringstream text;
    text << std::fixed << std::setprecision(2) << bytes / double(chunk) / seconds << " MiB/s, "
         << (useDirect ? "direct" : "buffered, cache affected") << ", " << bytes << " bytes in "
         << std::setprecision(4) << seconds << " s";
    if (!reason.empty()) text << " (partial: " << reason << ")";
    std::cerr << "SILICON: sequential read " << text.str() << '\n';
    return text.str();
}
} // namespace

std::string hardware(int client, const std::string& command, const Boot& boot) {
    if (command == "DMI") return query("/usr/sbin/dmidecode", {"--type", "16,17"});
    const bool smart = command.starts_with("SMART ");
    require(smart || command.starts_with("READ "), "Invalid operation");
    auto id = command.substr(smart ? 6 : 5);
    require(validId(id) && id != boot.id, "Boot medium or invalid device");
    for (auto& entry : fs::directory_iterator("/sys/block")) {
        const auto& sys = entry.path();
        const auto name = sys.filename().string();
        if (!(name.starts_with("nvme") || name.starts_with("sd") || name.starts_with("vd") ||
              name.starts_with("mmcblk") || name.starts_with("hd"))) continue;
        if (name.find("boot") != name.npos || name.ends_with("rpmb") || diskId(sys) != id) continue;
        const auto path = fs::path("/dev") / name;
        require(path != boot.path && line(sys/"ro") == "1", "Boot or unprotected disk");
        auto number = line(sys/"dev");
        Fd device(path, O_RDONLY | O_NONBLOCK);
        verify(device, number, id);
        Fd mutex("/run/live/disk-" + id, O_CREAT | O_RDWR);
        lock(mutex);
        if (smart && name.starts_with("mmcblk")) return "ERR eMMC has no standard SMART query";
        // The kernel and path were selected by sysfs enumeration, never by the client.
        auto result = smart ? query("/usr/sbin/smartctl", {"-a", "-j", path.c_str()}, true)
                            : benchmark(client, path, number, id, device);
        verify(device, number, id);
        require(diskId(sys) == id, "Disk changed during query");
        if (!smart) {
            umask(0022);
            std::ofstream output("/run/silicon-results/" + id);
            output << result << '\n';
        }
        return result;
    }
    throw std::runtime_error("Drive no longer present");
}
} // namespace siliconoscopy::helper
