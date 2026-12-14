#pragma once

#include "jobs/stress.hpp"
#include "ui/console.hpp"
#include <atomic>
#include <future>

namespace siliconoscopy::ui {
class Stress {
public:
    ~Stress();
    bool active() const { return worker_.valid(); }
    void stop();
    void update(const Telemetry& sample);
    void draw(const Console& c, Rect area, const Telemetry& sample, bool live, TestInput input);
    Metrics report() const;

private:
    int mode_ = 0, duration_ = 0;
    unsigned run_ = 0;
    jobs::Plan last_;
    std::string result_ = "Ready";
    Clock::time_point began_{}, ended_{};
    std::map<std::string, Metric> peaks_;
    std::atomic_bool stop_{false}, started_{false};
    std::future<std::string> worker_;
};
} // namespace siliconoscopy::ui
