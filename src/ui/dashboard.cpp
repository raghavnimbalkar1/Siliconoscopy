#include "ui/dashboard.hpp"
#include "report/export.hpp"
#include "helper/client.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace siliconoscopy {
namespace {
using namespace ui;
using namespace std::chrono_literals;

constexpr std::array<std::string_view, 6> sections{
    "System", "Sensors", "Storage", "Battery", "Stress", "Hardware"
};
constexpr std::array<std::string_view, 6> titles{
    "System information", "Temperatures and fans", "Storage health",
    "Battery information", "CPU and memory tests", "Hardware verification"
};

enum class Action { none, previous, next, up, down, details, sensor, delay, benchmark, exportReport, stopTest, quit };

struct Shortcut {
    const char* key;
    const char* label;
    Action action;
};

Action footer(const Console& c, bool sample, bool storage, bool reading, bool busy, bool locked,
              int section, bool stress) {
    const std::array<Shortcut, 7> hints{{
        {"←→", "Menu", Action::next},
        {"↑↓", section == 4 ? "Mode" : "Row", Action::down},
        {"Enter", section == 4 ? (stress ? "Stop" : "Start") : section == 5 ? "Run" : "Details", Action::details},
        {"S", "Sensor", Action::sensor},
        storage || reading ? Shortcut{"B", reading ? "Cancel" : "Read", Action::benchmark}
                           : Shortcut{"D", "Delay", Action::delay},
        {"E", busy ? "Saving" : "Export", Action::exportReport},
        stress ? Shortcut{"X", "Stop test", Action::stopTest} : Shortcut{"Esc", "Quit", Action::quit}
    }};
    const float height = c.line + 12;
    const float y = c.height - height;
    c.fill({0, y, c.width, height}, color::strip);
    c.rule(0, y, c.width, color::border);
    // Reserve space for the key labels first, then distribute the remaining cells.
    float total = 0;
    for (auto hint : hints) {
        if (!sample && hint.action == Action::delay) continue;
        total += c.measure(hint.key) + c.cell + c.measure(hint.label);
    }
    const float gap = (c.width - 2*c.margin - total) / (sample || storage || reading ? 6 : 5);
    float x = c.margin;
    Action action = Action::none;
    for (auto hint : hints) {
        if (!sample && hint.action == Action::delay) continue;
        const bool pair = hint.action == Action::next || hint.action == Action::down;
        const auto keyWidth = c.measure(hint.key);
        const auto span = keyWidth + c.cell + c.measure(hint.label);
        const Rect box{x-3, y+2, span+6, height-3};
        if ((!locked || hint.action == Action::stopTest) && box.hovered()) {
            c.fill(box, color::selected);
            if (box.clicked()) {
                action = hint.action;
                if (pair && ImGui::GetMousePos().x < x+c.cell) {
                    action = hint.action == Action::next ? Action::previous : Action::up;
                }
            }
        }
        c.print(x, y+6, hint.key, color::cyan);
        c.print(x+keyWidth+c.cell, y+6, hint.label, color::text);
        x += span + gap;
    }
    return action;
}

std::string interfaceName(std::string_view source) {
    if (source.starts_with("/proc/")) return std::string(source.substr(6));
    if (source.find("/cpufreq/") != source.npos) return "cpufreq";
    if (source.find("/topology") != source.npos) return "CPU topology";
    if (source.starts_with("/sys/devices/virtual/dmi")) return "DMI";
    if (source.starts_with("dmidecode")) return "dmidecode";
    if (source.starts_with("Sequential read")) return "Benchmark";
    if (source.starts_with("smartctl")) return "SMART";
    if (source.starts_with("/sys/block")) return "sysfs";
    if (source.starts_with("/sys/class/power_supply")) return "power_supply";
    return "sysfs";
}

std::string display(const Metric& field) {
    return field.reason.empty() ? field.display() : field.reason;
}

void historyColumns(const Console& c, Rect row, const Metric& field, const std::deque<Reading>& samples) {
    const auto bounds = range(samples, Clock::now());
    Metric value;
    value.unit = field.unit;
    value.value = bounds.minimum.value_or(0);
    c.right(row.x + row.w*0.77f, row.y, bounds.minimum ? value.display() : "--", color::text);
    value.value = bounds.maximum.value_or(0);
    c.right(row.right()-2*c.cell, row.y, bounds.maximum ? value.display() : "--", color::text);
}

void heading(const Console& c, const Telemetry& data, bool ready, bool paused) {
    const auto& captured = data.capture;
    const float y = 6;
    c.fill({0, 0, c.width, c.line+12}, color::bar);
    c.print(c.margin, y, "SILICONOSCOPY", color::text);
    c.print(c.margin+16*c.cell, y, "Hardware Diagnostics", color::cyan);

    if (!ready) {
        c.right(c.width-c.margin, y, "SCANNING...", color::text);
        return;
    }
    const auto time = report::utc(captured.sampledAt);
    c.right(c.width-c.margin, y, time.substr(11, 8)+" UTC", color::text);
    c.right(c.width-c.margin-15*c.cell, y, captured.simulated ? "SIMULATED DATA" : "LIVE LINUX",
            captured.simulated ? color::amber : color::good);
    if (paused) {
        const auto seconds = std::chrono::ceil<std::chrono::seconds>(data.resumeAt - Clock::now()).count();
        c.right(c.width-c.margin-33*c.cell, y, "PAUSED " + std::to_string(seconds) + "s", color::amber);
    }
}

void sectionBar(const Console& c, int& section, bool locked) {
    const float y = c.line + 12;
    const float width = c.width / sections.size();
    for (int i = 0; i < static_cast<int>(sections.size()); ++i) {
        Rect tab{i*width, y, width, c.line+10};
        if (!locked && (tab.clicked() || ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_1+i), false))) section = i;
    }
    c.fill({0,y,c.width,c.line+10}, color::strip);
    for (int i = 0; i < static_cast<int>(sections.size()); ++i) {
        Rect tab{i*width, y, width, c.line+10};
        const bool active = section == i;
        if (active) c.fill(tab, color::cyan);
        else if (!locked && tab.hovered()) c.fill(tab, color::selected);
        const auto title = std::to_string(i+1) + " " + std::string(sections[i]);
        c.center(tab, title, active ? color::screen : color::text);
    }
}

void frame(const Console& c, Rect area, std::string_view title, const std::string& position) {
    c.outline(area, color::border);
    const float x = area.x + 2*c.cell;
    const float y = area.y - c.line/2;
    c.fill({x, y, (title.size()+2)*c.cell, c.line}, color::screen);
    c.print(x+c.cell, y, title, color::cyan);
    if (position.empty()) return;
    const float span = (position.size()+2)*c.cell;
    c.fill({area.right()-span-2*c.cell, y, span, c.line}, color::screen);
    c.right(area.right()-3*c.cell, y, position, color::secondary);
}

void drawRow(const Console& c, Rect row, const Metric& field, bool active,
             const std::deque<Reading>* history, bool locked) {
    if (active) {
        c.fill(row, color::selected);
        c.print(row.x+c.cell, row.y, ">", color::cyan);
    } else if (!locked && row.hovered()) c.fill(row, color::strip);
    const float x = row.x + 3*c.cell;
    const float valueX = row.x + row.w*0.36f;
    const float end = row.right()-2*c.cell;
    const auto value = display(field);
    const auto valueInk = field.warning ? color::alarm : !field.reason.empty() ? color::secondary :
                          value == "Passed" ? color::good : color::text;
    c.print(x, row.y, field.label, active ? color::text : color::secondary, valueX-x-2*c.cell);
    if (history) {
        c.print(valueX, row.y, value, valueInk, row.w*0.25f);
        historyColumns(c, row, field, *history);
    } else {
        c.print(valueX, row.y, value, valueInk, end-valueX-16*c.cell);
        c.right(end, row.y, interfaceName(field.source), color::secondary);
    }
}
} // namespace

Dashboard::Dashboard(const std::filesystem::path& fonts) {
    // Rasterize at the sizes we actually use. No host font service is required.
    static constexpr ImWchar glyphs[]{0x20, 0xff, 0x2190, 0x2193, 0};
    constexpr std::array sizes{16.0f, 19.0f, 22.0f, 26.0f, 32.0f};
    const auto file = fonts / "IBMPlexMono-Medium.ttf";
    ImFontConfig config;
    config.PixelSnapH = true;
    config.OversampleH = 2;
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        fonts_[i] = ImGui::GetIO().Fonts->AddFontFromFileTTF(file.c_str(), sizes[i], &config, glyphs);
        if (!fonts_[i]) throw std::runtime_error("Unable to load " + file.string());
    }
}

bool Dashboard::draw(Sampler& sampler) {
    const auto size = ImGui::GetIO().DisplaySize;
    if (size.x <= 0 || size.y <= 0) return true;
    const float scale = std::min(size.x / 1180, size.y / 760);
    const int font = scale < .8f ? 0 : scale < .95f ? 1 : scale < 1.24f ? 2 : scale < 1.6f ? 3 : 4;
    const Console c(fonts_[font]);
    const auto snapshot = sampler.snapshot();
    stress_.update(*snapshot);
    hardware_.update();
    if (hardware_.capture(c)) return true;
    const auto& data = snapshot->capture;
    const bool ready = data.sampledAt != std::chrono::system_clock::time_point{};
    const bool paused = snapshot->resumeAt > Clock::now();
    const bool locked = dialog_.has_value();
    const bool simulated = ready && data.simulated;
    const auto key = [locked](ImGuiKey code, bool repeat = false) {
        return !locked && ImGui::IsKeyPressed(code, repeat);
    };

    c.fill({0, 0, c.width, c.height}, color::screen);
    heading(c, *snapshot, ready, paused);
    const bool live = ready && !simulated && helper::enabled();
    const Action action = footer(c, simulated && section_ < 4, live && section_ == 2, readJob_.valid(),
                                 exportJob_.valid(), locked, section_, stress_.active());
    if (action == Action::stopTest || ImGui::IsKeyPressed(ImGuiKey_X, false)) stress_.stop();
    if (key(ImGuiKey_Escape) || action == Action::quit) {
        if (stress_.active()) stress_.stop();
        else if (readJob_.valid()) stopRead_ = true;
        else if (!exportJob_.valid()) return false;
    }
    const bool readKey = action == Action::benchmark || key(ImGuiKey_B);
    if (readKey && readJob_.valid()) stopRead_ = true;
    if (simulated && section_ < 4 && !paused && (key(ImGuiKey_D) || action == Action::delay)) sampler.delayFiveSeconds();
    if (key(ImGuiKey_LeftArrow) || action == Action::previous) section_ = (section_+5)%6;
    if (key(ImGuiKey_RightArrow) || action == Action::next) section_ = (section_+1)%6;
    if (key(ImGuiKey_Tab)) section_ = (section_ + (ImGui::GetIO().KeyShift ? 5 : 1)) % 6;
    const bool sensorKey = key(ImGuiKey_S) || action == Action::sensor;
    const bool cycle = sensorKey && section_ == 1;
    if (sensorKey) section_ = 1;
    sectionBar(c, section_, locked);

    const float top = c.line*3 + 22;
    const Rect area{c.margin, top, c.width-2*c.margin, c.height-top-2*c.line-12};
    const float context = area.bottom() - 2*c.line - 8;
    bool paged = false;
    if (section_ >= 4) {
        frame(c, area, titles[section_], {});
        Rect content{area.x, area.y, area.w, context-area.y};
        const int move = (key(ImGuiKey_DownArrow) || action == Action::down) -
                         (key(ImGuiKey_UpArrow) || action == Action::up);
        const TestInput input{locked, move, key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter) ||
                                            action == Action::details};
        if (section_ == 4) stress_.draw(c, content, *snapshot, live, input);
        else hardware_.draw(c, content, input, stress_.active() || readJob_.valid() || exportJob_.valid());
        c.print(area.x+2*c.cell, context+4, section_ == 4 ? (live ? "X stops a run from any tab. Limits depend on the sensors." : "Workloads run only in the live image.")
                                                          : "Observations are saved separately from activity.",
                color::secondary);
    } else {
        const std::array<const Metrics*, 4> pages{&data.overview, &data.sensors, &data.storage, &data.battery};
        const auto& fields = *pages[section_];
        const int count = static_cast<int>(fields.size());
        const bool sensors = section_ == 1;
        const float rowTop = area.y + 2*c.line;
        const float available = context - rowTop;
        const float plot = sensors && count ? std::max(4.5f*c.line, available*0.48f) : 0;
        const int capacity = std::max(1, static_cast<int>((available - plot - 4)/c.line));
        auto& focus = focus_[section_];

        // A hardware rescan can reorder rows. Follow the selected source and label.
        auto match = std::find_if(fields.begin(), fields.end(), [&](const Metric& field) {
            return focus.source == field.source && focus.label == field.label;
        });
        if (match != fields.end()) focus.row = static_cast<int>(match-fields.begin());
        if (key(ImGuiKey_UpArrow, true) || action == Action::up) --focus.row;
        if (key(ImGuiKey_DownArrow, true) || action == Action::down) ++focus.row;
        if (key(ImGuiKey_PageUp, true)) focus.row -= capacity;
        if (key(ImGuiKey_PageDown, true)) focus.row += capacity;
        if (key(ImGuiKey_Home)) focus.row = 0;
        if (key(ImGuiKey_End)) focus.row = count-1;
        if (cycle && count) focus.row = (focus.row+1)%count;
        const float wheel = ImGui::GetIO().MouseWheel;
        if (!locked && area.hovered() && wheel != 0) focus.row += wheel > 0 ? -1 : 1;
        focus.row = std::clamp(focus.row, 0, std::max(0, count-1));

        const auto rowBox = [&](int row) {
            return Rect{area.x+2, rowTop+row*c.line, area.w-4, c.line};
        };
        // Scroll only when the cursor leaves the visible rows. Keep the last page full.
        focus.first = std::clamp(focus.first, std::max(0, focus.row + 1 - capacity),
                                 std::min(focus.row, std::max(0, count - capacity)));
        const int first = focus.first;
        const int shown = std::min(capacity, count - first);
        bool details = key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter) || action == Action::details;
        for (int i = 0; !locked && i < shown; ++i) {
            if (rowBox(i).clicked()) {
                details = focus.row == first + i;
                focus.row = first + i;
            }
        }
        const std::string position = !count ? "" : std::to_string(focus.row+1) + " / " + std::to_string(count);
        frame(c, area, titles[section_], position);

        if (fields.empty()) {
            focus = {};
            std::string_view message = "No sensor readings available";
            if (!ready) message = "Scanning hardware...";
            c.print(area.x+3*c.cell, area.y+c.line, message, color::secondary, area.w-6*c.cell);
        } else {
            const auto& field = fields[focus.row];
            if (live && section_ == 2 && readKey && !readJob_.valid() && !exportJob_.valid()) {
                stopRead_ = false;
                readJob_ = std::async(std::launch::async, [this, id = field.deviceId] {
                    return helper::readSpeed(id, stopRead_);
                });
            }
            focus.source = field.source;
            focus.label = field.label;
            const auto header = rowBox(0);
            const float y = rowTop - c.line-4;
            c.print(header.x+3*c.cell, y, sensors ? "CHANNEL" : "PARAMETER", color::cyan);
            c.print(header.x+header.w*0.36f, y, sensors ? "CURRENT" : "VALUE", color::cyan);
            if (sensors) c.right(header.x+header.w*0.77f, y, "MIN", color::cyan);
            c.right(header.right()-2*c.cell, y, sensors ? "MAX" : "INTERFACE", color::cyan);
            c.rule(area.x, rowTop-3, area.w, color::border);
            for (int i = 0; i < shown; ++i) {
                const auto& metric = fields[first+i];
                drawRow(c, rowBox(i), metric, first+i == focus.row,
                        sensors ? &snapshot->history.at(metric.source) : nullptr, locked);
            }
            if (sensors) {
                c.plot({area.x+2, context-plot, area.w-4, plot}, field, snapshot->history.at(field.source));
            }
            c.print(area.x+2*c.cell, context+4, "Source", color::cyan);
            c.print(area.x+12*c.cell, context+4, field.source, color::text, area.w-14*c.cell);
            if (details) {
                const bool longLabel = c.measure(field.label) > std::min(c.width-10*c.cell, 68*c.cell);
                const auto prefix = longLabel ? field.label + "\n" : "";
                dialog_ = Dialog{longLabel ? "Reading details" : field.label,
                                 prefix + display(field) + "\n\n" + field.source + "\n" +
                                 report::utc(data.sampledAt), {}, field.warning};
            }
        }
        paged = count > capacity;
    }
    c.rule(area.x, context, area.w, color::border);
    const float last = context + c.line + 4;
    c.print(area.x+2*c.cell, last, "Kernel", color::cyan);
    c.print(area.x+12*c.cell, last, data.kernel.empty() ? "Not reported" : data.kernel,
            color::secondary, area.w - 44*c.cell);
    if (live) {
        std::error_code error;
        const bool safe = !exportJob_.valid() && std::filesystem::exists("/run/silicon-safe", error);
        c.right(area.right()-2*c.cell, last, safe ? "Safe to remove boot media" : "Keep USB connected",
                safe ? color::good : color::amber);
    } else if (paged) {
        c.right(area.right()-2*c.cell, last, "PgUp/PgDn  Change page", color::secondary);
    } else if (ready) {
        c.right(area.right()-2*c.cell, last, paused ? "Sample held" : "Refresh  1 s", color::secondary);
    }
    if (!dialog_ && readJob_.valid() && readJob_.wait_for(0s) == std::future_status::ready) {
        const auto result = readJob_.get();
        const bool failed = result.starts_with("ERR ");
        dialog_ = Dialog{"Sequential read", failed ? result.substr(4) : result, {}, failed};
    }
    exportReport(snapshot, ready && !readJob_.valid() && !dialog_ && (action == Action::exportReport || key(ImGuiKey_E)));
    // Consume the opening keystroke here so it cannot also dismiss the dialog.
    if (dialog_ && locked) dialog(c);
    return true;
}

void Dashboard::exportReport(const std::shared_ptr<const Telemetry>& snapshot, bool requested) {
    try {
        if (requested && !exportJob_.valid()) {
            exportJob_ = std::async(std::launch::async, [snapshot, stress = stress_.report(), checks = hardware_.report()] {
                Export result{report::save(snapshot->capture, stress, checks), {}, report::utc(snapshot->capture.sampledAt)};
                if (!snapshot->capture.simulated && helper::enabled())
                    result.usb = helper::copyReport(result.folder);
                return result;
            });
        }
        if (!dialog_ && exportJob_.valid() && exportJob_.wait_for(0s) == std::future_status::ready) {
            const auto result = exportJob_.get();
            const auto folder = result.folder.string();
            const bool failed = result.usb.starts_with("ERR ");
            std::string message = "HTML and JSON saved in temporary storage.\n\n" + folder;
            if (!result.usb.empty()) {
                message = (failed ? "USB unavailable. " + result.usb.substr(4) : "USB  " + result.usb) +
                          "\n\nRAM  " + folder + "\nRAM files expire at shutdown.";
                std::cout << (failed ? "RAM fallback " : "USB saved ") << result.usb
                          << " sample=" << result.sampledAt << std::endl;
            }
            dialog_ = Dialog{failed ? "Report saved in RAM" : "Report saved", message, folder, failed};
            std::cout << "Report saved in " << folder << std::endl;
        }
    } catch (const std::exception& error) {
        dialog_ = Dialog{"Export failed", error.what(), {}, true};
    }
}

void Dashboard::dialog(const Console& c) {
    const auto& box = *dialog_;
    const auto ink = box.error ? color::alarm : color::cyan;
    const float w = std::min(c.width-6*c.cell, 72*c.cell);
    const float wrap = w-6*c.cell;
    const auto extent = c.font->CalcTextSizeA(c.font->FontSize, w, wrap, box.message.c_str());
    const float h = std::min(c.height-5*c.line, 5*c.line+extent.y);
    const Rect area{std::round((c.width-w)/2), std::round((c.height-h)/2), w, h};
    c.fill({0,0,c.width,c.height}, IM_COL32(0, 4, 12, 154));
    c.fill(area, color::screen);
    c.outline(area, ink);
    c.fill({area.x,area.y,area.w,c.line+8}, ink);
    c.print(area.x+2*c.cell, area.y+4, box.title, color::screen, w-4*c.cell);
    c.draw->PushClipRect({area.x,area.y}, {area.right(),area.bottom()-2*c.line});
    c.draw->AddText(c.font, c.font->FontSize, {area.x+3*c.cell,area.y+2*c.line},
                    color::text, box.message.c_str(), nullptr, wrap);
    c.draw->PopClipRect();
    c.rule(area.x, area.bottom()-1.5f*c.line, w, color::border);
    const Rect close{area.x+2*c.cell, area.bottom()-1.4f*c.line, 13*c.cell, 1.3f*c.line};
    c.center(close, "[Esc] Close", close.hovered() ? color::text : color::cyan);
    if (!box.copyText.empty()) {
        const Rect copy{area.right()-17*c.cell, close.y, 15*c.cell, close.h};
        c.center(copy, "[C] Copy path", copy.hovered() ? color::text : color::cyan);
        if (copy.clicked() || ImGui::IsKeyPressed(ImGuiKey_C, false)) ImGui::SetClipboardText(box.copyText.c_str());
    }
    if (close.clicked() || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        dialog_.reset();
    }
}
} // namespace siliconoscopy
