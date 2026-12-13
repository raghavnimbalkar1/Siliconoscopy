#include "ui/dashboard.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <fstream>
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

void text(ImFont* font, float size, float x, float y, ImU32 color, std::string_view label) {
    canvas()->AddText(font, size, {x, y}, color, label.data(), label.data() + label.size());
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

Dashboard::Dashboard(const std::filesystem::path& fixture, const std::filesystem::path& fonts)
    : regular_(loadFont(fonts / "Lato-Regular.ttf", 18)),
      bold_(loadFont(fonts / "Lato-Bold.ttf", 21)),
      heading_(loadFont(fonts / "Lato-Bold.ttf", 34)),
      number_(loadFont(fonts / "Lato-Bold.ttf", 64)) {
    std::ifstream file(fixture / "panels.tsv");
    if (!file) throw std::runtime_error("Missing fixture file " + (fixture / "panels.tsv").string());
    std::string line;
    while (std::getline(file, line)) {
        const auto split = line.find('\t');
        const auto value = line.find('\t', split + 1);
        const auto tab = std::find(tabs.begin(), tabs.end(), line.substr(0, split));
        if (split == std::string::npos || value == std::string::npos || tab == tabs.end()) {
            throw std::runtime_error("Invalid row in panels.tsv: " + line);
        }
        panels_[tab - tabs.begin()].push_back({line.substr(split + 1, value - split - 1), line.substr(value + 1)});
    }
}

bool Dashboard::draw(TemperatureSampler& sampler) {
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
                   IM_COL32(46, 57, 61, 255)) || ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_1 + i), false)) {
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
        || ImGui::IsKeyPressed(ImGuiKey_Escape);
    text(bold_, 17, 23, size.y-49, muted, compact ? "Esc" : "Quit");
    if (!compact) text(regular_, 15, rail-54, size.y-48, muted, "Esc");
    text(heading_, 34, left, (top-34)/2, white, tabs[selected_]);
    const float tagX = size.x-margin-153;
    canvas()->AddRectFilled({tagX, top/2-16}, {tagX+153, top/2+16}, IM_COL32(52, 44, 32, 255), 16);
    canvas()->AddCircleFilled({tagX+17, top/2}, 4, amber);
    text(bold_, 16, tagX+30, top/2-8, amber, "Simulated data");

    const auto snapshot = sampler.snapshot();
    const float chartHeight = std::clamp(size.y*0.36f, 176.0f, 320.0f);
    temperature(*snapshot, sampler, {left, top}, {width, chartHeight});
    facts({left, top+chartHeight+18}, width);
    ImGui::End();
    return !quit;
}

void Dashboard::temperature(const Telemetry& data, TemperatureSampler& sampler, ImVec2 origin, ImVec2 size) {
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
    text(bold_, 19, left, top, white, "CPU temperature");
    const auto current = data.history.empty() ? std::nullopt : data.history.back().celsius;
    const float digits = compact ? 46 : 60;
    const std::string value = current ? decimal(*current) : "--";
    const float valueY = top + (compact ? 26 : 39);
    text(number_, digits, left, valueY, white, value);
    if (current) {
        const float valueWidth = number_->CalcTextSizeA(digits, FLT_MAX, 0, value.c_str()).x;
        text(bold_, 24, left+valueWidth+6, valueY+7, green, "°C");
    }
    std::string status = current ? "Sampling at 1 Hz" : "Waiting for sensor";
    if (!data.error.empty()) status = data.error;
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
    } else {
        if (button("delay", {left, controlY}, {144, 32}, IM_COL32(48, 60, 66, 255), IM_COL32(61, 78, 84, 255))
            || ImGui::IsKeyPressed(ImGuiKey_D, false)) {
            sampler.delayFiveSeconds();
        }
        text(bold_, 16, left+13, controlY+7, white, "Delay 5 seconds");
        text(regular_, 14, left+122, controlY+8, muted, "D");
    }

    const float chartLeft = left + std::clamp(size.x * 0.31f, 208.0f, 310.0f);
    const float chartTop = top+9;
    const float chartBottom = std::round(bottom-26);
    double low = 35;
    double high = 55;
    for (const auto& reading : data.history) {
        if (!reading.celsius) continue;
        low = std::min(low, std::floor(*reading.celsius / 5) * 5);
        high = std::max(high, std::ceil(*reading.celsius / 5) * 5);
    }
    for (int i = 0; i <= 4; ++i) {
        const float y = chartTop+(chartBottom-chartTop)*i/4;
        const int label = static_cast<int>(std::round(high-(high-low)*i/4));
        canvas()->AddLine({chartLeft, y}, {right, y}, border);
        text(regular_, 14, chartLeft-31, y-7, muted, std::to_string(label)+"°");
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
    for (const auto& reading : data.history) {
        const auto age = duration<float>(now - reading.time).count();
        if (!reading.celsius || age > 60) {
            previous.reset();
            continue;
        }
        // SDL's software renderer treats flat strips as rectangles. Align their
        // boundaries to pixels so rounding never leaves a column unpainted.
        const float x = std::round(right - age / 60 * (right-chartLeft));
        const float y = std::round(chartBottom - (*reading.celsius-low)/(high-low)*(chartBottom-chartTop));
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
        ImGui::SetTooltip("%s  /  %s", data.chip.c_str(), data.channel.c_str());
    }
}

void Dashboard::facts(ImVec2 origin, float width) {
    const auto& entries = panels_[selected_];
    const float room = ImGui::GetIO().DisplaySize.y - origin.y - 20;
    const float rows = std::max(1.0f, std::ceil(entries.size()/2.0f));
    const float rowHeight = std::clamp((room-57)/rows, 62.0f, 86.0f);
    card(origin, {width, 57+rows*rowHeight});
    text(bold_, 20, origin.x+24, origin.y+18, white, sectionTitles[selected_]);
    const float start = origin.y+57;
    canvas()->AddLine({origin.x, start}, {origin.x+width, start}, border);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& fact = entries[i];
        const float x = origin.x + (i%2)*width/2 + 24;
        const float y = start + (i/2)*rowHeight;
        text(regular_, 16, x, y+rowHeight/2-20, muted, fact.label);
        text(bold_, 19, x, y+rowHeight/2+2, white, fact.value);
        if (i%2 == 0 && i+2 < entries.size()) {
            canvas()->AddLine({x, y+rowHeight}, {origin.x+width-24, y+rowHeight}, border);
        }
    }
}

} // namespace siliconoscopy
