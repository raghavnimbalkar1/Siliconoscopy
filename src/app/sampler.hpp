#pragma once

#include "collectors/diagnostics.hpp"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace siliconoscopy {

using Clock = std::chrono::steady_clock;

struct Reading {
    Clock::time_point time;
    std::optional<double> value;
};

struct Telemetry {
    Capture capture;
    std::map<std::string, std::deque<Reading>> history;
    Clock::time_point resumeAt{};
};

class Sampler {
public:
    explicit Sampler(Source source);
    ~Sampler();

    std::shared_ptr<const Telemetry> snapshot() const;
    void delayFiveSeconds();

private:
    void sample(const Source& source);
    void publish(const Telemetry& data);

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_ = false;
    bool delayRequested_ = false;
    std::shared_ptr<const Telemetry> latest_ = std::make_shared<Telemetry>();
    std::thread worker_;
};

} // namespace siliconoscopy
