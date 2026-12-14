#include "ui/stress.hpp"
#include "collectors/inputs.hpp"
#include "helper/client.hpp"

#include <algorithm>
#include <cstdio>

namespace siliconoscopy::ui {
using namespace std::chrono_literals;

Stress::~Stress() {
    stop();
    if (active()) worker_.wait();
}

void Stress::stop() {
    if (active()) stop_ = true;
}

void Stress::update(const Telemetry& sample) {
    if (!active()) return;
    if (started_ && began_ == Clock::time_point{}) began_ = Clock::now();
    if (started_) {
        for (const auto& sensor : sample.capture.sensors) {
            if (sensor.unit != "°C" || !sensor.number()) continue;
            auto& peak = peaks_[sensor.source];
            if (!peak.number() || sensor.number() > peak.number()) peak = sensor;
        }
    }
    if (worker_.wait_for(0s) == std::future_status::ready) {
        ended_ = Clock::now();
        result_ = worker_.get();
    } else result_ = stop_ ? "Stopping..." : started_ ? "Running" : "Starting...";
}

void Stress::draw(const Console& c, Rect box, const Telemetry& sample, bool live, TestInput input) {
    const float x = box.x + c.cell*2;
    const float top = box.y + c.line;
    auto choice = [&](float y, std::string_view title, int& index, auto labels) {
        c.print(x, y, title, color::cyan);
        for (int i = 0; i < 3; ++i) {
            Rect item{x+(17+15*i)*c.cell, y-3, 14*c.cell, c.line+6};
            if (!input.locked && !active() && item.clicked()) index = i;
            if (index == i) c.fill(item, color::selected);
            else c.outline(item, color::rule);
            c.center(item, labels[i], index == i ? color::cyan : color::secondary);
        }
    };
    if (!active()) {
        mode_ = (mode_+3+input.move+input.pressed(ImGuiKey_M))%3;
        if (input.pressed(ImGuiKey_D)) duration_ = (duration_+1)%3;
    }
    choice(top, "[M] Workload", mode_, std::array{"CPU", "RAM", "CPU + RAM"});
    choice(top+2*c.line, "[D] Duration", duration_, std::array{"1 min", "5 min", "15 min"});
    const Rect action{x, top+4*c.line, 20*c.cell, 1.5f*c.line};
    const bool fire = !input.locked && (input.activate || action.clicked());
    if (fire && active()) stop();
    else if (fire && live) {
        last_ = {jobs::modes[mode_], jobs::seconds[duration_]};
        ++run_;
        peaks_.clear();
        began_ = ended_ = {};
        stop_ = started_ = false;
        result_ = "Starting...";
        worker_ = std::async(std::launch::async, [this, command = last_.command()] {
            return helper::workload(command, stop_, started_);
        });
    }
    c.fill(action, active() ? color::alarm : live ? color::cyan : color::border);
    c.center(action, active() ? "[X] Stop test" : "[Enter] Start", color::screen);
    std::string state = result_;
    if (active() && began_ != Clock::time_point{}) {
        auto remaining = std::max(0, last_.duration - int(std::chrono::duration_cast<std::chrono::seconds>(
            Clock::now()-began_).count()));
        char clock[32];
        std::snprintf(clock, sizeof(clock), "   %02d:%02d remaining", remaining/60, remaining%60);
        state += clock;
    }
    c.print(action.right()+2*c.cell, action.y+c.line*.25f, live ? state : "Preview only",
            state.starts_with("ERR") || state.starts_with("Failed") || state.starts_with("Critical")
                ? color::alarm : color::text,
            box.right()-action.right()-4*c.cell);
    const float info = top+6.2f*c.line;
    const auto& sensors = sample.capture.sensors;
    auto channel = std::find_if(sensors.begin(), sensors.end(), [](const auto& s) {
        return s.unit == "°C" && s.number().has_value();
    });
    if (channel == sensors.end()) {
        c.print(x, info, "No temperature readings available", color::amber);
        c.print(x, info+c.line*1.5f, "Automatic thermal protection depends on reported critical limits.", color::secondary);
        return;
    }
    std::string current = "Current  " + channel->display();
    if (auto found = peaks_.find(channel->source); found != peaks_.end())
        current += "    Run peak  " + found->second.display();
    c.print(x, info, current, color::text);
    c.plot({box.x+2, info+1.5f*c.line, box.w-4, box.bottom()-info-1.5f*c.line},
           *channel, sample.history.at(channel->source), began_, ended_);
}

Metrics Stress::report() const {
    Metrics fields;
    inputs::addText(fields, "Run status", "stress-ng", run_ ? result_ : "Not started", {},
                    result_.starts_with("Failed") || result_.starts_with("Critical") ||
                    result_.starts_with("ERR") || result_.find("forced") != result_.npos);
    if (!run_) return fields;
    inputs::addNumber(fields, "Run", "Supervisor", run_, "");
    inputs::addText(fields, "Workload", "stress-ng", last_.mode);
    inputs::addNumber(fields, "Selected duration", "Supervisor", last_.duration, "s");
    if (peaks_.empty()) inputs::addText(fields, "Peak temperature", "Thermal sensors", {}, "No readings during run");
    for (auto& [source, metric] : peaks_)
        inputs::addNumber(fields, "Peak / "+metric.label, source, metric.number(), "°C");
    return fields;
}
} // namespace siliconoscopy::ui
