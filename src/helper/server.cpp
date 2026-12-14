#include "jobs/stress.hpp"
#include "helper/linux.hpp"

#include <cerrno>
#include <csignal>
#include <iostream>
#include <sstream>
#include <pwd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>

namespace siliconoscopy::helper {
namespace {
std::string receive(int client, size_t count) {
    require(count > 0 && count <= limit, "Invalid report length");
    std::string data(count, '\0');
    require(recv(client, data.data(), count, MSG_WAITALL) == static_cast<ssize_t>(count),
            "Incomplete request");
    return data;
}

std::string dispatch(int client, const Boot& boot) {
    timeval timeout{5, 0};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    std::string command;
    while (true) {
        char c;
        require(command.size() < 100 && recv(client, &c, 1, 0) == 1, "Invalid request");
        if (c == '\n') break;
        command += c;
    }
    if (command.starts_with("STRESS ")) return jobs::supervise(client, command);
    if (!command.starts_with("SAVE ")) return hardware(client, command, boot);
    std::istringstream fields(command.substr(5));
    std::string name, extra;
    size_t htmlSize{}, jsonSize{};
    require(bool(fields >> name >> htmlSize >> jsonSize) && !(fields >> extra) && validCapture(name),
            "Invalid capture");
    const auto html = receive(client, htmlSize);
    const auto json = receive(client, jsonSize);
    return publish(boot, name, html, json);
}
} // namespace

void run() {
    require(geteuid() == 0, "Service requires the live system");
    const Boot boot;
    umask(0022);
    fs::create_directory("/run/silicon-results");
    std::ofstream("/run/silicon-boot-id") << boot.id << '\n';
    std::ofstream("/run/silicon-safe") << "ready\n";
    std::cerr << "SILICON: boot medium safe to remove\n";
    const auto* account = getpwnam("diag");
    require(account != nullptr && account->pw_uid != 0, "Missing diagnostic account");
    const auto uid = account->pw_uid;
    Fd server(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    sockaddr_un address{AF_UNIX, {}};
    std::copy_n(endpoint, sizeof(endpoint), address.sun_path);
    unlink(endpoint);
    umask(0077);
    require(bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
            chown(endpoint, 0, account->pw_gid) == 0 && chmod(endpoint, 0660) == 0 &&
            listen(server, 8) == 0, "Cannot open local diagnostic socket");
    // A blocked drive must never hold up the UI or another disk. Bound the
    // number of workers and reap children before admitting more work.
    int active = 0;
    for (;;) {
        while (active > 0 && waitpid(-1, nullptr, active >= 8 ? 0 : WNOHANG) > 0) --active;
        pollfd pending{server, POLLIN, 0};
        if (poll(&pending, 1, 500) <= 0) continue;
        Fd client(accept4(server, nullptr, nullptr, SOCK_CLOEXEC));
        if (client < 0) continue;
        ucred peer{};
        socklen_t size = sizeof(peer);
        if (getsockopt(client, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 || peer.uid != uid) continue;
        const pid_t child = fork();
        if (child < 0) continue;
        if (child > 0) { ++active; continue; }
        close(server);
        std::string reply;
        try {
            reply = dispatch(client, boot);
        } catch (const std::exception& error) {
            reply = std::string("ERR ") + error.what();
            std::cerr << "SILICON: " << reply << '\n';
        }
        for (size_t offset = 0; offset < reply.size();) {
            auto n = send(client, reply.data()+offset, reply.size()-offset, MSG_NOSIGNAL);
            if (n <= 0) break;
            offset += n;
        }
        _exit(0);
    }
}
} // namespace siliconoscopy::helper

int main() try {
    siliconoscopy::helper::run();
} catch (const std::exception& error) {
    std::cerr << "SILICON: helper failed: " << error.what() << '\n';
    return 1;
}
