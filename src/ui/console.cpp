#include "ui/console.hpp"

#include <algorithm>
#include <cmath>

namespace siliconoscopy::ui {
using namespace std::chrono_literals;

bool Rect::hovered() const {
    return ImGui::IsMouseHoveringRect({x, y}, {right(), bottom()}, false);
}

bool Rect::clicked() const {
    if (!hovered()) return false;
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return ImGui::IsMouseClicked(ImGuiMouseButton_Left);
}

Console::Console(ImFont* face)
    : font(face), draw(ImGui::GetBackgroundDrawList()),
      width(ImGui::GetIO().DisplaySize.x), height(ImGui::GetIO().DisplaySize.y),
      cell(face->GetCharAdvance('M')), line(std::round(face->FontSize * 1.32f)), margin(2 * cell) {}

void Console::fill(Rect r, ImU32 ink) const {
    draw->AddRectFilled({r.x, r.y}, {r.right(), r.bottom()}, ink);
}

void Console::outline(Rect r, ImU32 ink) const {
    draw->AddRect({r.x, r.y}, {r.right(), r.bottom()}, ink);
}

void Console::rule(float x, float y, float length, ImU32 ink) const {
    fill({x, std::round(y), length, 1}, ink);
}

float Console::measure(std::string_view text) const {
    return font->CalcTextSizeA(font->FontSize, FLT_MAX, 0, text.data(), text.data() + text.size()).x;
}

void Console::print(float x, float y, std::string_view value, ImU32 ink, float limit) const {
    if (value.empty()) return;
    const float size = font->FontSize;
    const char* begin = value.data();
    const char* end = begin + value.size();
    const ImVec2 pos{std::round(x), std::round(y + (line - size) / 2)};
    // Ask ImGui for the last whole glyph that fits, including multibyte units.
    if (limit > 3 * cell && measure(value) > limit) {
        const char* cut = nullptr;
        const auto fit = font->CalcTextSizeA(size, limit - 3 * cell + 0.5f, 0, begin, end, &cut);
        draw->AddText(font, size, pos, ink, begin, cut);
        draw->AddText(font, size, {pos.x + fit.x, pos.y}, ink, "...");
        return;
    }
    draw->AddText(font, size, pos, ink, begin, end);
}

void Console::center(Rect area, std::string_view label, ImU32 ink) const {
    const float span = std::min(area.w, measure(label));
    print(area.x + (area.w - span) / 2, area.y + (area.h - line) / 2, label, ink, area.w);
}

void Console::right(float x, float y, std::string_view label, ImU32 ink) const {
    print(x - measure(label), y, label, ink);
}

Range range(const std::deque<Reading>& samples, Clock::time_point now) {
    Range result;
    for (const auto& sample : samples) {
        if (!sample.value || now - sample.time > 60s) continue;
        const double n = *sample.value;
        if (!result.minimum || n < *result.minimum) result.minimum = n;
        if (!result.maximum || n > *result.maximum) result.maximum = n;
    }
    return result;
}

void Console::plot(Rect area, const Metric& sensor, const std::deque<Reading>& samples,
                   Clock::time_point start, Clock::time_point end) const {
    if (area.h < line * 4) return;
    const auto now = Clock::now();
    const auto bounds = range(samples, now);
    rule(area.x, area.y, area.w, color::border);
    print(area.x + cell, area.y + 4, sensor.label, color::cyan, area.w - 32 * cell);
    right(area.right() - cell, area.y + 4, "60 s history  /  " + sensor.unit, color::secondary);
    if (!bounds.minimum) {
        center(area, "No samples in the last minute", color::secondary);
        return;
    }
    const bool rpm = sensor.unit == "RPM";
    const double step = rpm ? 500 : 5;
    const double low = std::floor(*bounds.minimum / step) * step;
    const double high = std::max(low + step, std::ceil(*bounds.maximum / step) * step);
    const Rect grid{area.x + 8 * cell, area.y + 1.7f * line, area.w - 11 * cell, area.h - 3 * line};
    for (int i = 0; i <= 4; ++i) {
        const float x = grid.x + i * grid.w / 4;
        fill({x, grid.y, 1, grid.h}, color::rule);
        center({x-3*cell, grid.bottom()+2, 6*cell, line}, i == 4 ? "now" : std::to_string(15*i-60)+"s",
               color::secondary);
    }
    for (int i = 0; i <= 2; ++i) {
        const float y = grid.y + i * grid.h / 2;
        rule(grid.x, y, grid.w, color::rule);
        Metric tick;
        tick.value = high - i * (high-low) / 2;
        right(grid.x - cell, y-line/2, tick.display(), color::secondary);
    }
    for (auto marker : {start, end}) {
        const float age = std::chrono::duration<float>(now-marker).count();
        if (marker != Clock::time_point{} && age >= 0 && age <= 60)
            fill({grid.right()-grid.w*age/60, grid.y, 1, grid.h}, marker == start ? color::good : color::amber);
    }
    const bool smooth = draw->Flags & ImDrawListFlags_AntiAliasedLines;
    draw->Flags &= ~ImDrawListFlags_AntiAliasedLines;
    const Reading* previous = nullptr;
    ImVec2 from;
    for (const auto& sample : samples) {
        const auto age = std::chrono::duration<float>(now - sample.time).count();
        if (!sample.value || age > 60) {
            previous = nullptr;
            continue;
        }
        const float level = static_cast<float>((*sample.value-low) / (high-low));
        const ImVec2 to{std::round(grid.right() - grid.w * age / 60),
                        std::round(grid.bottom() - level * grid.h)};
        if (previous && sample.time - previous->time < 2s) {
            draw->AddLine(from, to, color::cyan, 2);
        } else {
            fill({to.x-1, to.y-1, 3, 3}, color::cyan);
        }
        previous = &sample;
        from = to;
    }
    if (previous) fill({from.x-2, from.y-2, 5, 5}, color::text);
    if (smooth) draw->Flags |= ImDrawListFlags_AntiAliasedLines;
}

} // namespace siliconoscopy::ui
