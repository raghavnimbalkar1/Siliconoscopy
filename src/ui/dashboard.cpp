#include "ui/dashboard.hpp"
#include "report/export.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace siliconoscopy {
namespace {

constexpr std::array<std::string_view, 6> tabs{
    "Overview", "Thermals", "Storage", "Battery", "Stress tests", "Hardware"
};
constexpr std::array<std::string_view, 6> sectionTitles{
    "System information", "Sensor details", "Drive information",
    "Battery information", "Workload status", "Connected devices"
};
constexpr ImU32 background = IM_COL32(15, 19, 23, 255);
constexpr ImU32 sidebar = IM_COL32(20, 25, 30, 255);
constexpr ImU32 panel = IM_COL32(26, 32, 38, 255);
constexpr ImU32 border = IM_COL32(46, 55, 63, 255);
constexpr ImU32 muted = IM_COL32(160, 174, 184, 255);
constexpr ImU32 white = IM_COL32(237, 242, 245, 255);
constexpr ImU32 green = IM_COL32(166, 235, 137, 255);
constexpr ImU32 amber = IM_COL32(247, 197, 112, 255);

ImDrawList* canvas() { return ImGui::GetWindowDrawList(); }

bool shortcut(ImGuiKey key) {
    return !ImGui::IsPopupOpen("Report") && ImGui::IsKeyPressed(key, false);
}

std::string sensorTitle(const Metric& field) {
    if (field.label.starts_with("coretemp / Package") || field.label.starts_with("x86_pkg_temp"))
        return "CPU package";
    if (field.label.starts_with("nvme / Composite")) return "NVMe temperature";
    if (field.label.ends_with(" / GPU")) return "GPU temperature";
    if (field.label.ends_with(" / CPU fan")) return "CPU fan";
    return field.label;
}

void text(ImFont* font, float size, float x, float y, ImU32 color, std::string_view label) {
    canvas()->AddText(font, size, {x, y}, color, label.data(), label.data() + label.size());
}

void fitted(ImFont* font, float px, float x, float y, float width, ImU32 color, const std::string& value) {
    // Clip unusually long firmware and device names without splitting a UTF-8 character.
    canvas()->PushClipRect({x, y-2}, {x+width, y+px+3}, true);
    text(font, px, x, y, color, value);
    canvas()->PopClipRect();
}

void card(ImVec2 origin, ImVec2 size) {
    const ImVec2 end{origin.x + size.x, origin.y + size.y};
    canvas()->AddRectFilled(origin, end, panel, 12);
    canvas()->AddRect(origin, end, border, 12);
}

// Icons share a 20-pixel grid so the hit targets and text can scale independently.
void icon(int id, float x, float y, ImU32 color) {
    auto line = [&](float x1, float y1, float x2, float y2) {
        canvas()->AddLine({x+x1, y+y1}, {x+x2, y+y2}, color, 1.7f);
    };
    auto box = [&](float x1, float y1, float x2, float y2) {
        canvas()->AddRect({x+x1, y+y1}, {x+x2, y+y2}, color, 2, 0, 1.6f);
    };
    switch (id) {
    case 0:
        box(1, 1, 8, 8);
        box(12, 1, 19, 8);
        box(1, 12, 8, 19);
        box(12, 12, 19, 19);
        break;
    case 1:
        box(7, 1, 13, 15);
        canvas()->AddCircleFilled({x+10, y+15}, 4.5f, color);
        line(10, 8, 10, 15);
        break;
    case 2:
        box(1, 2, 19, 9);
        box(1, 12, 19, 19);
        line(5, 5, 7, 5);
        line(5, 15, 7, 15);
        break;
    case 3:
        box(0, 4, 17, 16);
        line(20, 8, 20, 12);
        canvas()->AddRectFilled({x+3, y+7}, {x+11, y+13}, color, 1);
        break;
    case 4:
        line(0, 11, 5, 11);
        line(5, 11, 9, 2);
        line(9, 2, 13, 18);
        line(13, 18, 16, 11);
        line(16, 11, 20, 11);
        break;
    case 5:
        box(0, 2, 20, 15);
        line(10, 15, 10, 19);
        line(5, 19, 15, 19);
        break;
    }
}

bool button(const char* id, ImVec2 pos, ImVec2 size, ImU32 fill, ImU32 hover) {
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    canvas()->AddRectFilled(pos, {pos.x + size.x, pos.y + size.y}, hovered ? hover : fill, 7);
    return clicked;
}

ImFont* loadFont(const std::filesystem::path& file, float pixels) {
    auto* font = ImGui::GetIO().Fonts->AddFontFromFileTTF(file.c_str(), pixels);
    if (!font) throw std::runtime_error("Unable to load " + file.string());
    return font;
}

std::string decimal(double value) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.1f", value);
    return buffer;
}
} // namespace

Dashboard::Dashboard(const std::filesystem::path& fonts)
    : regular_(loadFont(fonts / "Lato-Regular.ttf", 18)),
      bold_(loadFont(fonts / "Lato-Bold.ttf", 21)),
      heading_(loadFont(fonts / "Lato-Bold.ttf", 34)),
      number_(loadFont(fonts / "Lato-Bold.ttf", 64)) {}

bool Dashboard::draw(Sampler& sampler) {
    const auto size = ImGui::GetIO().DisplaySize;
    if (size.x <= 0 || size.y <= 0) return true;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("Dashboard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings);
    const bool compact = size.x < 980;
    const float rail = compact ? 74 : 220;
    const float margin = size.x < 1100 ? 22 : 36;
    const float left = rail + margin;
    const float width = size.x - left - margin;
    const float top = size.y < 660 ? 72 : 98;
    canvas()->AddRectFilled({0, 0}, size, background);
    canvas()->AddRectFilled({0, 0}, {rail, size.y}, sidebar);
    canvas()->AddLine({rail, 0}, {rail, size.y}, border);
    canvas()->AddRectFilled({20, 23}, {54, 57}, green, 9);
    icon(4, 27, 30, background);
    if (!compact) text(bold_, 23, 65, 28, white, "Siliconoscopy");

    // Resolve input first so the sidebar and page change on the same frame.
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        const float y = 92 + i * 50;
        if (button(tabs[i].data(), {13, y}, {rail - 26, 44}, sidebar,
                   IM_COL32(46, 57, 61, 255)) || shortcut(ImGuiKey(ImGuiKey_1 + i))) {
            if (selected_ != i) page_ = 0;
            selected_ = i;
        }
        if (compact && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tabs[i].data());
    }
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        const float y = 92 + i * 50;
        const bool active = selected_ == i;
        if (active) canvas()->AddRectFilled({13, y}, {rail-13, y+44}, IM_COL32(43, 62, 49, 255), 7);
        icon(i, 27, y + 12, active ? green : muted);
        if (!compact) {
            text(bold_, 18, 62, y + 12, active ? green : muted, tabs[i]);
            text(regular_, 15, rail - 38, y + 14, muted, std::to_string(i+1));
        }
    }
    const bool quit = button("Quit", {13, size.y-62}, {rail-26, 44}, sidebar, border)
        || shortcut(ImGuiKey_Escape);
    text(bold_, 17, 23, size.y-49, muted, compact ? "Esc" : "Quit");
    if (!compact) text(regular_, 15, rail-54, size.y-48, muted, "Esc");
    text(heading_, 34, left, (top-34)/2, white, tabs[selected_]);
    const auto snapshot = sampler.snapshot();
    const bool starting = snapshot->capture.sampledAt == std::chrono::system_clock::time_point{};
    const bool simulated = snapshot->capture.simulated;
    const float tagX = size.x-margin-319;
    canvas()->AddRectFilled({tagX, top/2-16}, {tagX+153, top/2+16},
                            simulated ? IM_COL32(52, 44, 32, 255) : IM_COL32(32, 56, 42, 255), 16);
    canvas()->AddCircleFilled({tagX+17, top/2}, 4, simulated ? amber : green);
    text(bold_, 16, tagX+30, top/2-8, simulated ? amber : green,
         starting ? "Scanning..." : simulated ? "Simulated data" : "Live Linux");
    if (!starting) exportButton(snapshot, {tagX+167, top/2-19});
    const float chartHeight = snapshot->capture.sensors.empty() ? 96.0f :
                              std::clamp(size.y*0.36f, 176.0f, 320.0f);
    chart(*snapshot, sampler, {left, top}, {width, chartHeight});
    facts(snapshot->capture, {left, top+chartHeight+18}, width);
    ImGui::End();
    return !quit;
}

void Dashboard::chart(const Telemetry& data, Sampler& sampler, ImVec2 origin, ImVec2 size) {
    using namespace std::chrono;
    const auto now = Clock::now();
    const bool delayed = data.resumeAt > now;
    const bool compact = size.y < 218;
    const float inset = compact ? 18 : 25;
    const float left = origin.x + inset;
    const float top = origin.y + inset;
    const float right = origin.x + size.x - inset;
    const float bottom = origin.y + size.y - inset;
    card(origin, size);
    const auto& sensors = data.capture.sensors;
    if (sensors.empty()) {
        text(bold_, 21, left, top, white, "Temperature and fans");
        text(regular_, 18, left, top + 35, muted, "No readable sensor channels detected.");
        if (!data.capture.kernel.empty()) {
            fitted(regular_, 17, right-220, top+2, 220, muted, "Linux " + data.capture.kernel);
        }
        return;
    }
    auto selected = std::find_if(sensors.begin(), sensors.end(),
                                 [&](const Metric& item) { return item.source == sensorSource_; });
    if (selected == sensors.end()) selected = sensors.begin();
    const bool multiple = sensors.size() > 1;
    const float chartLeft = left + std::clamp(size.x * 0.31f, 220.0f, 310.0f);
    if (multiple && (button("sensor", {left-4, top-4}, {chartLeft-left-57, 26}, panel, border) ||
                     shortcut(ImGuiKey_S))) {
        if (++selected == sensors.end()) selected = sensors.begin();
    }
    sensorSource_ = selected->source;
    const auto& history = data.history.at(sensorSource_);
    const bool fan = selected->unit == "RPM";
    const float labelWidth = chartLeft-left-85;
    fitted(bold_, 17, left, top, labelWidth, white, sensorTitle(*selected));
    if (multiple) {
        text(bold_, 17, left+labelWidth+5, top, green, ">");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nNext sensor (S)", selected->label.c_str());
    }
    const auto current = selected->number();
    const float digits = fan ? 40 : (compact ? 46 : 60);
    const std::string value = !current ? "--" : fan ? std::to_string(std::llround(*current)) : decimal(*current);
    const float valueY = top + (compact ? 26 : 39);
    text(number_, digits, left, valueY, white, value);
    if (current) {
        const float valueWidth = number_->CalcTextSizeA(digits, FLT_MAX, 0, value.c_str()).x;
        text(bold_, 24, left+valueWidth+6, valueY+7, green, selected->unit);
    }
    std::string status = current ? "Sampling at 1 Hz" : "Waiting for sensor";
    if (!selected->reason.empty()) status = selected->reason;
    if (delayed) {
        const auto remaining = ceil<seconds>(data.resumeAt - now).count();
        status = "Delayed  ·  " + std::to_string(remaining) + " s left";
    }
    const ImU32 statusColor = delayed || !current ? amber : green;
    canvas()->AddCircleFilled({left+4, valueY+digits+13}, 4, statusColor);
    text(regular_, 16, left+16, valueY+digits+5, statusColor, status);
    const float controlY = bottom-32;
    if (delayed) {
        text(regular_, 16, left, controlY+7, muted, "Showing last sample");
    } else if (data.capture.simulated) {
        if (button("delay", {left, controlY}, {144, 32}, IM_COL32(48, 60, 66, 255), IM_COL32(61, 78, 84, 255))
            || shortcut(ImGuiKey_D)) {
            sampler.delayFiveSeconds();
        }
        text(bold_, 16, left+13, controlY+7, white, "Delay 5 seconds");
        text(regular_, 14, left+122, controlY+8, muted, "D");
    }

    const float chartTop = top+9;
    const float chartBottom = std::round(bottom-26);
    double low = fan ? 0 : 35;
    double high = fan ? 2000 : 55;
    const double step = fan ? 500 : 5;
    for (const auto& reading : history) {
        if (!reading.value) continue;
        low = std::min(low, std::floor(*reading.value / step) * step);
        high = std::max(high, std::ceil(*reading.value / step) * step);
    }
    for (int i = 0; i <= 4; ++i) {
        const float y = chartTop+(chartBottom-chartTop)*i/4;
        const auto label = std::llround(high-(high-low)*i/4);
        canvas()->AddLine({chartLeft, y}, {right, y}, border);
        text(regular_, 14, chartLeft-(fan ? 41 : 31), y-7, muted, std::to_string(label)+(fan ? "" : "°"));
    }
    text(regular_, 14, chartLeft, bottom-11, muted, "60 s ago");
    text(regular_, 14, (chartLeft+right)/2-12, bottom-11, muted, "30 s");
    text(regular_, 14, right-27, bottom-11, muted, "Now");

    // Real timestamps preserve missing intervals, including the deliberate delay.
    std::optional<ImVec2> previous;
    Clock::time_point previousTime;
    // Shared edges of adjacent fill strips must be solid to avoid vertical seams.
    const auto savedFlags = canvas()->Flags;
    canvas()->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    for (const auto& reading : history) {
        const auto age = duration<float>(now - reading.time).count();
        if (!reading.value || age > 60) {
            previous.reset();
            continue;
        }
        // SDL's software renderer treats flat strips as rectangles. Align their
        // boundaries to pixels so rounding never leaves a column unpainted.
        const float x = std::round(right - age / 60 * (right-chartLeft));
        const float y = std::round(chartBottom - (*reading.value-low)/(high-low)*(chartBottom-chartTop));
        if (previous && reading.time - previousTime < 2s) {
            canvas()->AddQuadFilled(*previous, {x,y}, {x,chartBottom}, {previous->x,chartBottom},
                                    IM_COL32(154, 228, 134, 24));
            canvas()->AddLine(*previous, {x, y}, green, 2.5f);
        }
        previous = ImVec2{x,y};
        previousTime = reading.time;
    }
    canvas()->Flags = savedFlags;
    if (previous) {
        canvas()->AddCircleFilled(*previous, 9, IM_COL32(166, 235, 137, 42));
        canvas()->AddCircleFilled(*previous, 4, green);
    }
    if (ImGui::IsMouseHoveringRect({chartLeft, chartTop}, {right, chartBottom})) {
        ImGui::SetTooltip("%s\n%s", selected->label.c_str(), selected->source.c_str());
    }
}

void Dashboard::facts(const Capture& capture, ImVec2 origin, float width) {
    const std::array<const Metrics*, 6> pages{
        &capture.overview, &capture.sensors, &capture.storage, &capture.battery, nullptr, nullptr
    };
    const auto* fields = pages[selected_];
    const int count = fields ? static_cast<int>(fields->size()) : 0;
    const float room = ImGui::GetIO().DisplaySize.y - origin.y - 12;
    const int maxRows = capture.sensors.empty() ? std::clamp(static_cast<int>((room-57)/72), 3, 6) : 3;
    const int perPage = maxRows * 2;
    const int total = std::max(1, (count + perPage - 1) / perPage);
    const float left = origin.x + 24;
    const float right = origin.x + width - 24;
    const int rows = std::clamp((count + 1) / 2, 1, maxRows);
    const float rowHeight = std::clamp((room-57)/rows, 60.0f, 86.0f);
    card(origin, {width, 57 + rows * rowHeight});
    text(bold_, 20, left, origin.y+18, white, sectionTitles[selected_]);
    if (total > 1) {
        const float y = origin.y + 12;
        if (button("previous", {right-138, y}, {32, 32}, border, sidebar) ||
            shortcut(ImGuiKey_LeftArrow)) --page_;
        if (button("next", {right-32, y}, {32, 32}, border, sidebar) ||
            shortcut(ImGuiKey_RightArrow)) ++page_;
        text(bold_, 19, right-128, y+6, green, "<");
        text(bold_, 19, right-22, y+6, green, ">");
        page_ = (page_ + total) % total;
        text(regular_, 16, right-89, y+7, white, std::to_string(page_+1)+" / "+std::to_string(total));
    } else page_ = 0;
    const float start = origin.y + 57;
    canvas()->AddLine({origin.x, start}, {origin.x+width, start}, border);
    if (!fields || count == 0) {
        text(regular_, 18, left, start+21, muted, !fields ? "Tests unavailable in this build" : "No readings available");
        return;
    }
    const int offset = page_ * perPage;
    for (int i = 0; i < perPage && offset + i < count; ++i) {
        const auto& field = fields->at(offset + i);
        const float x = left + (i%2)*width/2;
        const float y = start + (i/2)*rowHeight;
        const auto display = field.display();
        const float cell = width/2 - 42;
        if (selected_ == 1 && button(field.source.c_str(), {x-6, y+3}, {cell+12, rowHeight-6}, panel, border)) {
            sensorSource_ = field.source;
        }
        fitted(regular_, 16, x, y+rowHeight/2-20, cell, muted, field.label);
        const auto valueColor = field.warning ? amber : field.reason.empty() ? white : muted;
        const auto& description = field.reason.empty() ? display : field.reason;
        fitted(bold_, 19, x, y+rowHeight/2+2, cell, valueColor, description);
        if (!ImGui::IsPopupOpen("Report") && ImGui::IsMouseHoveringRect({x,y}, {x+cell,y+rowHeight})) {
            ImGui::SetTooltip("%s  ·  %s\n%s\n%s", field.label.c_str(), description.c_str(),
                              field.source.c_str(), report::utc(capture.sampledAt).c_str());
        }
        if (i%2 == 0 && i+2 < perPage && offset+i+2 < count) {
            canvas()->AddLine({x, y+rowHeight}, {right, y+rowHeight}, border);
        }
    }
}

void Dashboard::exportButton(const std::shared_ptr<const Telemetry>& snapshot, ImVec2 origin) {
    using namespace std::chrono_literals;
    const bool busy = exportJob_.valid();
    const bool clicked = button("export", origin, {152, 38}, busy ? border : green, green);
    text(bold_, 17, origin.x+18, origin.y+10, busy ? white : background, busy ? "Saving..." : "Export report");
    if (!busy) text(regular_, 16, origin.x+128, origin.y+11, background, "E");
    try {
        if (!busy && (clicked || shortcut(ImGuiKey_E))) {
            exportJob_ = std::async(std::launch::async, [snapshot] { return report::save(snapshot->capture); });
        }
        if (busy && exportJob_.wait_for(0s) == std::future_status::ready) {
            const auto folder = exportJob_.get();
            exportPath_ = folder.string();
            exportMessage_ = "HTML and JSON saved in temporary storage";
            std::cout << exportMessage_ << '\n' << exportPath_ << std::endl;
            ImGui::OpenPopup("Report");
        }
    } catch (const std::exception& error) {
        exportPath_.clear();
        exportMessage_ = error.what();
        ImGui::OpenPopup("Report");
    }
    if (!ImGui::IsPopupOpen("Report")) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({570, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {22, 20});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, panel);
    ImGui::PushStyleColor(ImGuiCol_Button, border);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(56, 80, 65, 255));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(3, 8, 12, 180));
    if (ImGui::BeginPopupModal("Report", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PushFont(bold_);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(exportPath_.empty() ? amber : green),
                           "%s", exportPath_.empty() ? "Export failed" : "Report saved");
        ImGui::PopFont();
        ImGui::Spacing();
        ImGui::TextWrapped("%s", exportMessage_.c_str());
        if (!exportPath_.empty()) ImGui::TextWrapped("%s", exportPath_.c_str());
        ImGui::Spacing();
        ImGui::Spacing();
        if (ImGui::Button("Close", {90, 32}) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        if (!exportPath_.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("Copy path", {110, 32})) ImGui::SetClipboardText(exportPath_.c_str());
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(3);
}

} // namespace siliconoscopy
