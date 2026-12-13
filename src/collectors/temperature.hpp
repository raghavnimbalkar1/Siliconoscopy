#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace siliconoscopy {

using Clock = std::chrono::steady_clock;

struct Reading {
    Clock::time_point time;
    std::optional<double> celsius;
};

struct Telemetry {
    std::string chip;
    std::string channel;
    std::string error;
    std::deque<Reading> history;
    Clock::time_point resumeAt{};
};

class TemperatureSampler {
public:
    explicit TemperatureSampler(std::filesystem::path fixture);
    ~TemperatureSampler();

    std::shared_ptr<const Telemetry> snapshot() const;
    void delayFiveSeconds();

private:
    void sample(const std::filesystem::path& fixture);
    void publish(const Telemetry& data);

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_ = false;
    bool delayRequested_ = false;
    std::shared_ptr<const Telemetry> latest_ = std::make_shared<Telemetry>();
    std::thread worker_;
};

} // namespace siliconoscopy
