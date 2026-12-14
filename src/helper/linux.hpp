#pragma once

#include "helper/protocol.hpp"
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace siliconoscopy::helper {
namespace fs = std::filesystem;

inline void require(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

struct Fd {
    int value;
    explicit Fd(int fd) : value(fd) {}
    explicit Fd(const fs::path& path, int flags = O_RDONLY)
        : value(open(path.c_str(), flags | O_CLOEXEC | O_NOFOLLOW, 0600)) {}
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() { if (value >= 0) close(value); }
    operator int() const { return value; }
};

inline std::string line(const fs::path& path) {
    std::string value;
    std::getline(std::ifstream(path), value);
    return value;
}

struct Boot {
    std::string path, media, digest, id, location;
    Boot() {
        std::ifstream input("/run/live/identity");
        require(bool(input >> path >> media >> digest >> id >> location) && validId(id) &&
                digest.size() == 64 && media.size() == 22, "Missing boot identity");
    }
};

inline std::string diskId(const fs::path& sys) {
    return line(sys / "dev") + ":" + line(sys / "diskseq");
}

inline void verify(int fd, const std::string& number, const std::string& id, bool guarded = true) {
    struct stat st{};
    unsigned long long seq{};
    int ro{};
    require(fstat(fd, &st) == 0 && S_ISBLK(st.st_mode) &&
            number == std::to_string(major(st.st_rdev)) + ":" + std::to_string(minor(st.st_rdev)) &&
            ioctl(fd, static_cast<int>(BLKGETDISKSEQ), &seq) == 0 && id.ends_with(":" + std::to_string(seq)),
            "Device removed or replaced");
    if (guarded) require(ioctl(fd, BLKROGET, &ro) == 0 && ro == 1, "Disk is not protected");
}

inline void lock(int fd) {
    require(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0, "Operation already running");
}

std::string hardware(int client, const std::string& command, const Boot& boot);
std::string publish(const Boot& boot, const std::string& name, const std::string& html, const std::string& json);
} // namespace siliconoscopy::helper
