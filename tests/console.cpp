#include "ui/dashboard.hpp"

#include <iostream>
#include <stdexcept>

using namespace siliconoscopy;
using namespace std::chrono_literals;

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void checkHistory() {
    const auto now = Clock::now();
    const std::deque<Reading> samples{{now - 61s, 99}, {now - 60s, 0}, {now - 1s, {}}, {now, 42.5}};
    const auto bounds = ui::range(samples, now);
    check(bounds.minimum == 0 && bounds.maximum == 42.5, "Invalid 60-second range");
    check(!ui::range(samples, now + 61s).minimum, "Expired values still visible");
    check(!ui::range({{now, {}}}, now).maximum, "Missing sample became a number");
}

void checkDashboard(const Source& source) {
    Sampler sampler(source);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {760, 540};
    Dashboard dashboard("fonts");
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsAlpha8(&pixels, &width, &height);

    const auto deadline = Clock::now() + 5s;
    while (sampler.snapshot()->capture.sensors.empty()) {
        check(Clock::now() < deadline, "Could not load the laptop fixture");
        std::this_thread::sleep_for(10ms);
    }
    const auto snapshot = sampler.snapshot();
    const auto& data = snapshot->capture;
    const auto frame = [&] {
        ImGui::NewFrame();
        bool running = dashboard.draw(sampler);
        ImGui::Render();
        return running;
    };
    const auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        check(frame(), "Unexpected exit on key down");
        io.AddKeyEvent(key, false);
        check(frame(), "Unexpected exit on key up");
    };
    check(frame() && ImGui::GetDrawData()->TotalVtxCount > 0, "Empty initial frame");
    check(dashboard.selectedSource() == data.overview.front().source, "Unexpected initial row");
    press(ImGuiKey_End);
    check(dashboard.selectedSource() == data.overview.back().source, "Cannot reach last row");
    press(ImGuiKey_Home);
    press(ImGuiKey_RightArrow);
    press(ImGuiKey_DownArrow);
    press(ImGuiKey_Enter);
    press(ImGuiKey_3);
    check(dashboard.selectedSource() == data.sensors.at(1).source, "Details did not lock navigation");
    press(ImGuiKey_Escape);
    press(ImGuiKey_3);
    check(dashboard.selectedSource() == data.storage.front().source, "Storage shortcut failed");
    io.DisplaySize = {800, 600};
    io.AddMousePosEvent(200, 50);
    io.AddMouseButtonEvent(0, true);
    check(frame(), "Mouse selection failed");
    io.AddMouseButtonEvent(0, false);
    check(frame() && dashboard.selectedSource() == data.sensors.at(1).source, "Lost selected sensor");
    press(ImGuiKey_S);
    check(dashboard.selectedSource() == data.sensors.at(2).source, "Cannot cycle sensors");

    io.DisplaySize = {1280, 800};
    press(ImGuiKey_4);
    check(dashboard.selectedSource() == data.battery.front().source, "Cannot reach battery");
    press(ImGuiKey_Tab);
    check(dashboard.selectedSource().empty(), "Stress view retained a reading");
    press(ImGuiKey_6);
    press(ImGuiKey_RightArrow);
    check(dashboard.selectedSource() == data.overview.front().source, "Cannot wrap to System");
    io.AddKeyEvent(ImGuiKey_Escape, true);
    check(!frame(), "Escape did not exit from the main screen");
}
} // namespace

int main(int argc, char** argv) try {
    check(argc == 2, "Expected the laptop fixture path");
    checkHistory();
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    checkDashboard(Source{argv[1]});
    ImGui::DestroyContext();
    return 0;
} catch (const std::exception& error) {
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
    std::cerr << error.what() << '\n';
    return 1;
}
