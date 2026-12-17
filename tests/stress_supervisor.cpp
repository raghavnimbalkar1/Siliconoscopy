// Run only through scripts/test-workloads inside the private Alpine build VM.
#include "jobs/stress.hpp"
#include "helper/linux.hpp"
#include <csignal>
#include <iostream>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>

using namespace siliconoscopy;
using helper::require;
namespace {
constexpr char group[] = "/sys/fs/cgroup/silicon-stress";

void checkRun(const std::string& command, const std::string& action) {
    int sockets[2];
    require(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0, "socketpair");
    if (action == "early") shutdown(sockets[0], SHUT_WR);
    pid_t worker = fork();
    require(worker >= 0, "fork");
    if (!worker) {
        close(sockets[0]);
        try {
            auto reply = jobs::supervise(sockets[1], command);
            std::cerr << action << " " << reply << '\n';
            bool ok = action == "timeout" ? reply.starts_with("Completed")
                                          : reply.starts_with("Stopped");
            _exit(ok ? 0 : 1);
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            _exit(2);
        }
    }
    close(sockets[1]);
    int leader = 0;
    if (action != "early") {
        char start[4]{};
        require(recv(sockets[0], start, sizeof(start), MSG_WAITALL) == 4 &&
                std::string_view(start, 4) == "RUN\n", "did not start");
        usleep(650000);
        std::ifstream(std::string(group)+"/cgroup.procs") >> leader;
        require(leader > 0 && getpgid(leader) == leader, "leader not isolated");
        std::ifstream status("/proc/"+std::to_string(leader)+"/status");
        std::string line;
        while (std::getline(status, line) && !line.starts_with("Uid:")) {}
        require(line.starts_with("Uid:\t65534"), "privileged workload");
        if (action == "cancel") shutdown(sockets[0], SHUT_WR);
        if (action == "disconnect") close(sockets[0]);
    }
    int status{};
    require(waitpid(worker, &status, 0) == worker && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "workload failed");
    if (action != "disconnect") close(sockets[0]);
    require(!std::filesystem::exists(group) && (!leader || (kill(-leader, 0) == -1 && errno == ESRCH)),
            "workload still active");
}
void stalledSmart(const std::string& box) {
    const auto query = fork();
    require(query >= 0, "fork query");
    if (!query) {
        require(chroot(box.c_str()) == 0 && chdir("/") == 0, "test root");
        const helper::Boot boot;
        const auto id = helper::diskId("/sys/block/sda");
        try {
            helper::hardware(-1, "READ " + id + "0", boot);
            _exit(1);
        } catch (const std::exception& error) {
            require(std::string_view(error.what()) == "Drive no longer present", "stale ID accepted");
            std::cerr << "Rejected stale disk generation before opening the replacement\n";
        }
        try {
            helper::hardware(-1, "SMART " + id, boot);
        } catch (const std::exception& error) {
            std::cerr << "SMART " << error.what() << '\n';
            _exit(std::string_view(error.what()) == "Query exceeded time or output limit" ? 0 : 1);
        }
        _exit(1);
    }
    for (int i = 0; i < 100 && !std::filesystem::exists(box+"/pending"); ++i) usleep(20000);
    require(std::filesystem::exists(box+"/pending"), "SMART did not start");
    checkRun("STRESS BOTH 60", "cancel");
    int status{};
    require(waitpid(query, &status, WNOHANG) == 0, "SMART completed before Stop");
    std::cerr << "Stop completed while SMART still pending\n";
    require(waitpid(query, &status, 0) == query && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "missing SMART timeout");
}
} // namespace

int main(int argc, char** argv) try {
    require(geteuid() == 0 && std::filesystem::exists("/var/tmp/silicon-build/root/boot/vmlinuz-lts"),
            "requires disposable Alpine build VM");
    const auto start = jobs::Clock::now();
    for (auto seconds : jobs::seconds) {
        jobs::Deadline deadline{start, seconds};
        const auto end = start + std::chrono::seconds(seconds);
        require(!deadline.expired(end-std::chrono::milliseconds(1)) && deadline.expired(end), "deadline");
    }
    const bool extended = argc == 2 && std::string_view(argv[1]) == "--extended";
    if (argc == 3 && std::string_view(argv[1]) == "--stalled-smart") {
        stalledSmart(argv[2]);
    } else if (extended) {
        checkRun("STRESS CPU 300", "timeout");
        checkRun("STRESS RAM 900", "timeout");
    } else {
        checkRun("STRESS BOTH 900", "early");
        checkRun("STRESS CPU 300", "cancel");
        checkRun("STRESS RAM 900", "disconnect");
        checkRun("STRESS BOTH 60", "cancel");
        checkRun("STRESS BOTH 60", "timeout");
    }
    std::cout << "Supervisor checks passed\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
