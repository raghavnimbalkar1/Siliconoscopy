#include "helper/linux.hpp"

#include <array>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <linux/loop.h>
#include <sys/mount.h>
#include <sys/syscall.h>

namespace siliconoscopy::helper {
namespace {
constexpr char target[] = "/run/live/export";
constexpr char safe[] = "/run/silicon-safe";
constexpr unsigned long flags = MS_NOSUID | MS_NOEXEC | MS_NODEV;
using Sector = std::array<unsigned char, 512>;

Sector sector(int fd) {
    Sector data{};
    require(pread(fd, data.data(), data.size(), 0) == 512 && data[510] == 0x55 && data[511] == 0xaa,
            "Cannot verify report partition");
    return data;
}

unsigned long long little32(const Sector& data, int at) {
    unsigned long long value{};
    for (int i = 3; i >= 0; --i) value = value*256 + data[at+i];
    return value;
}

void checkLayout(const Boot& boot, const fs::path& sys, int disk, int reports) {
    int logical{};
    require(ioctl(disk, BLKSSZGET, &logical) == 0 && logical == 512, "Unsupported USB sector size");
    const auto table = sector(disk);
    const int types[] = {0x17, 0xef, 0x0c};
    unsigned long long end{};
    for (int i = 0; i < 3; ++i) {
        const int entry = 446+i*16;
        const auto part = sys / (sys.filename().string() + std::to_string(i+1));
        const auto first = little32(table, entry+8);
        const auto size = little32(table, entry+12);
        require(table[entry+4] == types[i] && first == end && size &&
                (!i || size == (i == 1 ? 8192 : 131072)) &&
                line(part/"start") == std::to_string(first) && line(part/"size") == std::to_string(size),
                "USB partition layout changed");
        end += size;
    }
    require(table[498] == 0, "Unexpected fourth partition");
    const auto fat = sector(reports);
    require(little32(fat, 67) == std::stoul(boot.digest.substr(0, 8), nullptr, 16) &&
            !memcmp(&fat[71], "SC_REPORTS FAT32   ", 19), "USB volume identity changed");
}

void copy(const fs::path& file, const std::string& bytes) {
    Fd out(file, O_WRONLY | O_CREAT | O_EXCL);
    if (out < 0) throw std::runtime_error(errno == ENOSPC ? "Report volume full" : "Cannot create USB report");
    for (size_t done = 0; done < bytes.size();) {
        auto count = write(out, bytes.data()+done, bytes.size()-done);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error(errno == ENOSPC ? "Report volume full" : "USB write interrupted");
        done += count;
    }
    require(fsync(out) == 0, "USB file flush failed");
}

void stage(const std::string& name, const std::string& html, const std::string& json) {
    const auto staging = fs::path(target) / ("." + name + ".tmp");
    const auto finished = fs::path(target) / name;
    if (mkdir(staging.c_str(), 0700) != 0)
        throw std::runtime_error(errno == ENOSPC ? "Report volume full" : "USB staging failed");
    try {
        std::cerr << "SILICON: USB staging " << name << '\n';
        copy(staging / "report.html", html);
        copy(staging / "report.json", json);
        Fd root(target, O_DIRECTORY | O_RDONLY);
        require(syncfs(root) == 0, "USB staging flush failed");
        require(syscall(SYS_renameat2, AT_FDCWD, staging.c_str(), AT_FDCWD, finished.c_str(), RENAME_NOREPLACE) == 0,
                "Could not publish USB directory");
        require(syncfs(root) == 0, "USB directory flush failed");
    } catch (...) {
        unlink((staging / "report.html").c_str());
        unlink((staging / "report.json").c_str());
        rmdir(staging.c_str());
        throw;
    }
}

void protect(int fd, int value) {
    require(ioctl(fd, BLKROSET, &value) == 0, "Cannot set USB protection");
}

// All ioctls used to restore protection target the original open descriptors.
// On unplug these cannot follow a replacement device that reuses the name.
struct Window {
    int parent, data;
    bool mounted = false;
    bool closed = false;
    void finish() {
        const bool clean = !mounted || umount(target) == 0;
        if (clean) mounted = false;
        int ro = 1;
        const bool part = ioctl(data, BLKROSET, &ro) == 0;
        const bool disk = ioctl(parent, BLKROSET, &ro) == 0;
        int a{}, b{};
        require(clean && part && disk && ioctl(parent, BLKROGET, &a) == 0 &&
                ioctl(data, BLKROGET, &b) == 0 && a && b, "USB cleanup incomplete");
        closed = true;
        std::ofstream(safe) << "ready\n";
        std::cerr << "SILICON: USB unmounted and protected\n";
    }
    ~Window() {
        if (!closed) {
            try { finish(); }
            catch (...) { std::cerr << "SILICON: USB cleanup incomplete\n"; }
        }
    }
};
} // namespace

std::string publish(const Boot& boot, const std::string& name, const std::string& html, const std::string& json) {
    require(boot.path.starts_with("/dev/sd") && boot.location.find("/usb") != std::string::npos,
            "No boot USB");
    Fd guard("/run/live/guard.lock", O_CREAT | O_RDWR);
    lock(guard);
    const auto base = fs::path(boot.path).filename();
    const auto sys = fs::path("/sys/block") / base;
    auto present = [&] {
        require(diskId(sys) == boot.id && fs::canonical(sys) == boot.location, "Boot USB absent or replaced");
    };
    present();
    Fd disk(boot.path), iso(boot.path+"1"), efi(boot.path+"2"), data(boot.path+"3");
    auto number = [&](int index) { return line(sys / (base.string()+std::to_string(index)) / "dev"); };
    verify(disk, line(sys/"dev"), boot.id);
    verify(iso, number(1), boot.id);
    verify(efi, number(2), boot.id);
    verify(data, number(3), boot.id);
    checkLayout(boot, sys, disk, data);
    fs::create_directory(target);
    require(unlink(safe) == 0, "Previous USB session not closed");
    Window window{disk, data};
    require(mount((boot.path+"3").c_str(), target, "vfat", flags | MS_RDONLY, "umask=077") == 0,
            "Cannot inspect USB filesystem");
    window.mounted = true;
    require(line(fs::path(target)/"SILICON.ID") == boot.digest, "USB marker mismatch");
    require(umount(target) == 0, "Cannot close USB inspection");
    window.mounted = false;
    present();
    // Partition read-only flags may be inherited from the parent. Make the
    // boot and EFI flags explicit before opening the parent write window.
    protect(iso, 1);
    protect(efi, 1);
    protect(disk, 0);
    verify(iso, number(1), boot.id);
    verify(efi, number(2), boot.id);
    protect(data, 0);
    Fd raw(boot.path+"3", O_RDWR);
    verify(raw, number(3), boot.id, false);
    present();
    // Mount a loop device bound to this exact descriptor. A hotplug during
    // mount must never redirect writes to a new /dev/sdX3.
    Fd control("/dev/loop-control", O_RDWR);
    int index = ioctl(control, LOOP_CTL_GET_FREE);
    require(index > 0, "No USB loop available");
    const auto loopName = "/dev/loop" + std::to_string(index);
    Fd loop(loopName, O_RDWR);
    loop_config config{};
    config.fd = raw;
    config.info.lo_flags = LO_FLAGS_AUTOCLEAR;
    require(ioctl(loop, LOOP_CONFIGURE, &config) == 0, "Cannot bind USB descriptor");
    require(mount(loopName.c_str(), target, "vfat", flags, "umask=077") == 0, "Cannot mount USB reports");
    window.mounted = true;
    stage(name, html, json);
    require(umount(target) == 0, "USB unmount failed");
    window.mounted = false;
    require(fsync(loop) == 0 && fsync(raw) == 0, "USB flush failed");
    present();
    window.finish();
    return "SC_REPORTS/" + name;
}
} // namespace siliconoscopy::helper
