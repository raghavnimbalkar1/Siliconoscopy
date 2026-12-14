#include "jobs/stress.hpp"
#include "helper/linux.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <grp.h>
#include <iostream>
#include <poll.h>
#include <pwd.h>
#include <sstream>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <vector>

namespace siliconoscopy::jobs {
namespace {
using namespace helper;
using namespace std::chrono_literals;
const fs::path base = "/sys/fs/cgroup";
const fs::path group = base / "silicon-stress";

bool put(const fs::path& path, const std::string& value) {
    Fd fd(path, O_WRONLY);
    return fd >= 0 && write(fd, value.data(), value.size()) == ssize_t(value.size());
}

int availableMemory() {
    std::ifstream memory("/proc/meminfo");
    std::string field;
    while (memory >> field) {
        if (field == "MemAvailable:") {
            long long kb{};
            memory >> kb;
            return static_cast<int>(std::clamp(kb / 1024, 0LL, 1048576LL));
        }
        std::getline(memory, field);
    }
    return 0;
}

bool cancelled(int client, int delay) {
    pollfd peer{client, POLLIN, 0};
    return poll(&peer, 1, delay) > 0;
}

// Only the matching channel's own critical threshold can trigger a stop.
bool criticalTemperature() {
    auto reached = [](const fs::path& input, const fs::path& limit) {
        long long value{}, trip{};
        return (std::ifstream(limit) >> trip) && trip > 0 &&
               (std::ifstream(input) >> value) && value >= trip;
    };
    std::error_code ec;
    for (auto& chip : fs::directory_iterator("/sys/class/hwmon", ec)) {
        for (auto& item : fs::directory_iterator(chip.path(), ec)) {
            auto file = item.path().filename().string();
            if (file.starts_with("temp") && file.ends_with("_crit") &&
                reached(chip.path()/(file.substr(0, file.size()-5)+"_input"), item.path())) return true;
        }
    }
    for (auto& zone : fs::directory_iterator("/sys/class/thermal", ec)) {
        if (!zone.path().filename().string().starts_with("thermal_zone")) continue;
        for (auto& item : fs::directory_iterator(zone.path(), ec)) {
            auto file = item.path().filename().string();
            if (file.starts_with("trip_point_") && file.ends_with("_type") && line(item.path()) == "critical" &&
                reached(zone.path()/"temp", zone.path()/(file.substr(0, file.size()-4)+"temp"))) return true;
        }
    }
    return false;
}

// A socket disconnect, exception and ordinary completion all use this owner.
// The service worker is a subreaper, so it adopts and waits for orphaned workers.
struct Run {
    pid_t pid = -1;
    bool closed = false;
    bool finish() {
        if (closed) return true;
        if (pid > 0) {
            if (!put(group/"cgroup.kill", "1")) return false;
            int status{};
            for (;;) {
                pid_t result = waitpid(-1, &status, 0);
                if (result > 0 || errno == EINTR) continue;
                if (errno != ECHILD) return false;
                break;
            }
            if (kill(-pid, 0) == 0 || errno != ESRCH) return false;
        }
        if (line(group/"cgroup.events") != "populated 0" || rmdir(group.c_str()) != 0) return false;
        closed = true;
        std::cerr << "SILICON: stress cleaned pgid=" << pid << " group=empty cgroup=removed\n";
        return true;
    }
    ~Run() { if (!closed && !finish()) std::cerr << "SILICON: stress cleanup failed\n"; }
};

std::string run(int client, const Plan& plan, int ram, int cpus, Run& owner) {
    const auto* account = getpwnam("nobody");
    require(account && account->pw_uid != 0 && account->pw_gid != 0, "No workload account");
    std::vector<std::string> args{"/usr/bin/stress-ng", "--verify", "--metrics-brief", "--abort", "--oomable",
                                  "--timeout", std::to_string(plan.duration)+"s"};
    if (cpus) args.insert(args.end(), {"--cpu", std::to_string(cpus)});
    if (ram) args.insert(args.end(), {"--vm", "1", "--vm-bytes", std::to_string(ram)+"M", "--vm-keep", "--vm-method", "checkerboard"});
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    // Do not let the child exec or create descendants until its limits apply.
    int gate[2];
    require(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, gate) == 0, "Cannot create start gate");
    Fd parent(gate[0]), child(gate[1]);
    int pipefd[2];
    require(pipe2(pipefd, O_CLOEXEC) == 0, "Cannot capture workload output");
    Fd input(pipefd[0]), output(pipefd[1]);
    require(fcntl(input, F_SETFL, O_NONBLOCK) == 0, "Cannot monitor workload");
    owner.pid = fork();
    const auto pid = owner.pid;
    require(pid >= 0, "Cannot launch workload");
    if (!pid) {
        close(parent);
        close(client);
        char go;
        if (setpgid(0, 0) || dup2(output, 1) < 0 || dup2(output, 2) < 0 ||
            chdir("/tmp") || setpriority(PRIO_PROCESS, 0, 10) || setgroups(0, nullptr) ||
            setgid(account->pw_gid) || setuid(account->pw_uid) ||
            prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || recv(child, &go, 1, 0) != 1) _exit(126);
        char path[] = "PATH=/usr/bin:/bin", locale[] = "LC_ALL=C", temp[] = "TMPDIR=/tmp";
        char* env[]{path, locale, temp, nullptr};
        execve(argv[0], argv.data(), env);
        _exit(127);
    }
    close(child.value);
    child.value = -1;
    close(output.value);
    output.value = -1;
    require(setpgid(pid, pid) == 0 && put(group/"cgroup.procs", std::to_string(pid)), "Cannot isolate workers");
    if (cancelled(client, 0)) return "Stopped during startup";
    require(send(parent, "1", 1, MSG_NOSIGNAL) == 1, "Workload setup failed");
    const Deadline deadline{Clock::now(), plan.duration};
    const auto details = plan.mode + " " + std::to_string(plan.duration) + "s CPU=" +
                         std::to_string(cpus) + " RAM=" + std::to_string(ram) + "MiB";
    std::cerr << "SILICON: stress running " << details << " pgid=" << pid << '\n';
    send(client, "RUN\n", 4, MSG_NOSIGNAL);
    auto checkAt = deadline.start + 1s;
    auto forceAt = Clock::time_point::max();
    std::string stop, log;
    int status{};
    for (;;) {
        char buffer[4096];
        for (int i = 0; i < 8; ++i) {
            auto n = read(input, buffer, sizeof(buffer));
            if (n <= 0) break;
            log.append(buffer, n);
            if (log.size() > 16384) log.erase(0, log.size()-16384);
        }
        const auto now = Clock::now();
        const auto waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) break;
        require(waited >= 0 || errno == EINTR, "Workload supervision lost");
        if (stop.empty()) {
            if (cancelled(client, 50)) stop = "Stopped";
            else if (now >= checkAt) {
                if (criticalTemperature()) stop = "Critical temperature";
                checkAt = now + 1s;
            }
            if (stop.empty() && deadline.expired(now)) stop = "Duration reached";
            if (!stop.empty()) {
                // stress-ng has its own timeout. Let it finish verification and
                // print metrics before falling back to a group-wide kill.
                if (stop != "Duration reached") kill(-pid, SIGTERM);
                forceAt = now + (stop == "Duration reached" ? 6500ms : 1500ms);
            }
        } else {
            if (stop == "Duration reached" && (cancelled(client, 0) || (now >= checkAt && criticalTemperature()))) {
                stop = "Stopped";
                kill(-pid, SIGTERM);
                forceAt = now + 1500ms;
            }
            if (now >= checkAt) checkAt = now + 1s;
            if (now >= forceAt) {
                require(put(group/"cgroup.kill", "1"), "Cannot stop workers");
                forceAt = Clock::time_point::max();
                stop += " (forced)";
            }
            usleep(20000);
        }
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-deadline.start);
    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    if (stop.empty()) stop = code == 0 && elapsed >= 1s * (plan.duration-1) ? "Completed" : "Failed";
    if (stop == "Duration reached" && code == 0) stop = "Completed";
    if (code && stop == "Duration reached") stop = "Failed";
    if (code || stop == "Failed") std::cerr << log.substr(0, 1024) << '\n';
    auto result = stop + ", " + std::to_string(elapsed.count()) + " ms, exit " + std::to_string(code);
    if (const auto fail = log.find("stress-ng: fail:"); fail != log.npos)
        result += " " + log.substr(fail, std::min<size_t>(160, log.find('\n', fail)-fail));
    std::cerr << "SILICON: stress result " << result << '\n';
    return result + " / " + details;
}
} // namespace

std::string supervise(int client, const std::string& request) {
    const auto plan = parse(request);
    require(plan.duration, "Unsupported workload or duration");
    Fd mutex("/run/silicon-stress.lock", O_CREAT | O_RDWR);
    lock(mutex);
    if (cancelled(client, 0)) return "Stopped during startup";
    const int available = availableMemory();
    const int ram = plan.mode == "CPU" ? 0 : memoryMiB(available);
    const int cpus = plan.mode == "RAM" ? 0 : std::clamp<long>(sysconf(_SC_NPROCESSORS_ONLN)-1, 1, 64);
    require(available >= 608 && (plan.mode == "CPU" || ram >= 32), "Insufficient free memory");
    require(!criticalTemperature(), "Critical temperature already reached");
    require(prctl(PR_SET_CHILD_SUBREAPER, 1) == 0 &&
            put(base/"cgroup.subtree_control", "+cpu +memory +pids") && mkdir(group.c_str(), 0755) == 0,
            "Workload isolation unavailable");
    Run owner;
    const auto quota = std::max(1, cpus) * 90000;
    require(put(group/"memory.max", std::to_string((ram+96)*1048576LL)) &&
            put(group/"pids.max", std::to_string(cpus+16)) &&
            put(group/"cpu.max", std::to_string(quota)+" 100000") &&
            fs::exists(group/"cgroup.kill"), "Cannot apply workload limits");
    auto result = run(client, plan, ram, cpus, owner);
    require(owner.finish(), "Workload cleanup incomplete");
    return result;
}
} // namespace siliconoscopy::jobs
