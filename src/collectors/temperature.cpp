#include "collectors/temperature.hpp"

#include <fstream>

namespace siliconoscopy {
namespace {
using namespace std::chrono_literals;

std::string firstLine(const std::filesystem::path& path) {
    std::ifstream input(path);
    std::string line;
    std::getline(input, line);
    return line;
}

std::optional<double> readTemperature(const std::filesystem::path& path, std::string& error) {
    std::ifstream input(path);
    if (!input) {
        error = "Sensor unavailable";
        return std::nullopt;
    }
    int millidegrees;
    char trailing;
    if (!(input >> millidegrees) || (input >> trailing)) {
        error = "Invalid sensor value";
        return std::nullopt;
    }
    error.clear();
    return millidegrees / 1000.0;
}
} // namespace

TemperatureSampler::TemperatureSampler(std::filesystem::path fixture)
    : worker_(&TemperatureSampler::sample, this, std::move(fixture)) {}

TemperatureSampler::~TemperatureSampler() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_one();
    worker_.join();
}

void TemperatureSampler::delayFiveSeconds() {
    {
        std::lock_guard lock(mutex_);
        if (latest_->resumeAt > Clock::now()) return;
        delayRequested_ = true;
    }
    wake_.notify_one();
}

std::shared_ptr<const Telemetry> TemperatureSampler::snapshot() const {
    std::lock_guard lock(mutex_);
    return latest_;
}

void TemperatureSampler::publish(const Telemetry& data) {
    auto next = std::make_shared<const Telemetry>(data);
    std::lock_guard lock(mutex_);
    latest_.swap(next);
}

void TemperatureSampler::sample(const std::filesystem::path& fixture) {
    const auto sensor = fixture / "sys/class/hwmon/hwmon0";
    Telemetry data;
    data.chip = firstLine(sensor / "name");
    data.channel = firstLine(sensor / "temp1_label");

    // Optional recorded samples give a new fixture session its initial chart.
    std::ifstream trace(fixture / "history_millidegrees");
    int value;
    while (data.history.size() < 60 && trace >> value) {
        data.history.push_back({{}, value / 1000.0});
    }
    auto timestamp = Clock::now() - 1s * data.history.size();
    for (auto& reading : data.history) {
        reading.time = timestamp;
        timestamp += 1s;
    }

    for (;;) {
        auto temperature = readTemperature(sensor / "temp1_input", data.error);
        const auto now = Clock::now();
        data.history.push_back({now, temperature});
        while (now - data.history.front().time > 60s) data.history.pop_front();
        publish(data);

        std::unique_lock lock(mutex_);
        wake_.wait_until(lock, now + 1s, [this] { return stopping_ || delayRequested_; });
        if (stopping_) return;
        if (delayRequested_) {
            delayRequested_ = false;
            data.resumeAt = Clock::now() + 5s;
            lock.unlock();
            publish(data);
            lock.lock();
            if (wake_.wait_until(lock, data.resumeAt, [this] { return stopping_; })) return;
            data.resumeAt = {};
        }
    }
}

} // namespace siliconoscopy
