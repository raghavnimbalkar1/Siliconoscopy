#pragma once

#include "app/sampler.hpp"
#include <imgui.h>
#include <string_view>

namespace siliconoscopy::ui {

namespace color {
constexpr ImU32 screen = IM_COL32(8, 17, 30, 255);
constexpr ImU32 bar = IM_COL32(25, 52, 116, 255);
constexpr ImU32 strip = IM_COL32(18, 36, 59, 255);
constexpr ImU32 border = IM_COL32(77, 111, 147, 255);
constexpr ImU32 rule = IM_COL32(39, 60, 84, 255);
constexpr ImU32 selected = IM_COL32(27, 73, 124, 255);
constexpr ImU32 text = IM_COL32(224, 234, 245, 255);
constexpr ImU32 secondary = IM_COL32(152, 179, 205, 255);
constexpr ImU32 cyan = IM_COL32(125, 223, 243, 255);
constexpr ImU32 amber = IM_COL32(255, 210, 110, 255);
constexpr ImU32 alarm = IM_COL32(255, 134, 117, 255);
constexpr ImU32 good = IM_COL32(129, 227, 172, 255);
} // namespace color

struct Rect {
    float x, y, w, h;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool hovered() const;
    bool clicked() const;
};

// Keyboard and clickable footer shortcuts drive the same test controls.
struct TestInput {
    bool locked;
    int move;
    bool activate;
    bool pressed(ImGuiKey key) const { return !locked && ImGui::IsKeyPressed(key, false); }
};

// All console dimensions derive from the same fixed-width character cell.
struct Console {
    explicit Console(ImFont* face);

    ImFont* font;
    ImDrawList* draw;
    float width, height, cell, line, margin;

    void fill(Rect area, ImU32 color) const;
    void outline(Rect area, ImU32 color) const;
    void rule(float x, float y, float length, ImU32 color) const;
    float measure(std::string_view text) const;
    void print(float x, float y, std::string_view value, ImU32 color, float limit = 0) const;
    void center(Rect area, std::string_view value, ImU32 color) const;
    void right(float x, float y, std::string_view value, ImU32 color) const;
    void plot(Rect area, const Metric& sensor, const std::deque<Reading>& samples,
              Clock::time_point start = {}, Clock::time_point end = {}) const;
};

struct Range {
    Number minimum;
    Number maximum;
};
Range range(const std::deque<Reading>& samples, Clock::time_point now);

} // namespace siliconoscopy::ui
