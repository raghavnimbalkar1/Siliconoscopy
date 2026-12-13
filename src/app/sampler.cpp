#include "app/sampler.hpp"

#include <fstream>

namespace siliconoscopy {
namespace {
using namespace std::chrono_literals;

void updateHistory(Telemetry& data, Clock::time_point now) {
    for (const auto& sensor : data.capture.sensors) {
        data.history[sensor.source].push_back({now, sensor.number()});
    }
    // A disappearing channel must leave a gap even when the whole device vanishes.
    for (auto it = data.history.begin(); it != data.history.end();) {
        auto& readings = it->second;
        while (!readings.empty() && now - readings.front().time > 60s) readings.pop_front();
        if (readings.empty()) it = data.history.erase(it);
        else ++it;
    }
}

void seedHistory(Telemetry& data, const Source& source) {
    if (!source.simulated || data.capture.sensors.empty()) return;
    std::ifstream trace(source.root / "history_millidegrees");
    auto& readings = data.history[data.capture.sensors.front().source];
    int value;
    while (readings.size() < 60 && trace >> value) readings.push_back({{}, value / 1000.0});
    auto time = Clock::now() - 1s * readings.size();
    for (auto& reading : readings) {
        reading.time = time;
        time += 1s;
    }
}
} // namespace

Sampler::Sampler(Source source)
    : worker_(&Sampler::sample, this, std::move(source)) {}

Sampler::~Sampler() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_one();
    worker_.join();
}

void Sampler::delayFiveSeconds() {
    {
        std::lock_guard lock(mutex_);
        if (latest_->resumeAt > Clock::now()) return;
        delayRequested_ = true;
    }
    wake_.notify_one();
}

std::shared_ptr<const Telemetry> Sampler::snapshot() const {
    std::lock_guard lock(mutex_);
    return latest_;
}

void Sampler::publish(const Telemetry& data) {
    auto next = std::make_shared<const Telemetry>(data);
    std::lock_guard lock(mutex_);
    latest_.swap(next);
}

void Sampler::sample(const Source& source) {
    Telemetry data;
    bool first = true;
    for (;;) {
        data.capture = collect(source);
        if (first) seedHistory(data, source);
        first = false;
        const auto now = Clock::now();
        updateHistory(data, now);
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
