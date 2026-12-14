#include "ui/dashboard.hpp"
#include "report/export.hpp"
#include <imgui_impl_sdlrenderer2.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sstream>

using namespace siliconoscopy;
using namespace std::chrono_literals;
namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void deadlines() {
    const auto start = Clock::time_point{} + 100s;
    for (auto mode : jobs::modes) {
        for (auto seconds : jobs::seconds) {
            jobs::Plan plan{mode, seconds};
            auto request = jobs::parse(plan.command());
            check(request.mode == plan.mode && request.duration == seconds, "invalid preset");
            jobs::Deadline deadline{start, seconds};
            const auto end = start+std::chrono::seconds(seconds);
            check(!deadline.expired(start) && !deadline.expired(end-1ms) &&
                  deadline.expired(end) && deadline.expired(end+1s), "deadline boundary");
        }
    }
    for (auto invalid : {"STRESS RAM 59", "STRESS CPU 60 extra", "STRESS /bin/sh 300",
                         "STRESS BOTH 0", "STRESS GPU 900", "STRESS CPU 60\n"})
        check(!jobs::parse(invalid).duration, "invalid stress request accepted");
    check(jobs::memoryMiB(512) == 0 && jobs::memoryMiB(700) == 92 &&
          jobs::memoryMiB(2048) == 512, "memory reserve");
}

void tones() {
    for (auto channel : {ui::Tone::left, ui::Tone::right, ui::Tone::stereo}) {
        const auto data = ui::samples(channel);
        check(data.size() == 72000 && data.front() == 0 && data.back() == 0, "tone duration or envelope");
        int rising = 0, previous = 0;
        for (size_t i = 0; i < data.size(); i += 2) {
            if (channel == ui::Tone::left) check(!data[i+1], "left channel leakage");
            if (channel == ui::Tone::right) check(!data[i], "right channel leakage");
            if (channel == ui::Tone::stereo) check(data[i] == data[i+1], "stereo phase error");
            int value = data[i] + data[i+1];
            if (previous <= 0 && value > 0) ++rising;
            previous = value;
            check(std::abs(data[i]) <= 3000 && std::abs(data[i+1]) <= 3000, "excess gain");
        }
        check(rising == 330, "expected 440 Hz for 750 ms");
    }
}

SDL_Event stroke(SDL_Scancode code, Uint32 type = SDL_KEYDOWN) {
    SDL_Event event{};
    event.type = type;
    event.key.keysym.scancode = code;
    return event;
}

void keyboard() {
    ui::Keys keys;
    keys.process(stroke(SDL_SCANCODE_RCTRL));
    keys.process(stroke(SDL_SCANCODE_KP_7));
    keys.process(stroke(SDL_SCANCODE_AUDIOPLAY));
    keys.process(stroke(SDL_SCANCODE_KP_7));
    check(keys.held.count() == 3 && keys.rollover == 3, "missing simultaneous keys");
    keys.process(stroke(SDL_SCANCODE_KP_7, SDL_KEYUP));
    check(keys.held.count() == 2 && keys.seen.count() == 3, "lost key history");
    SDL_Event lost{};
    lost.type = SDL_WINDOWEVENT;
    lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    keys.process(lost);
    check(keys.held.none() && keys.seen.count() == 3 && keys.rollover == 3, "stuck keys after focus loss");
}

void draw(const Source& fixture, SDL_Surface* surface, SDL_Renderer* renderer) {
    Sampler sampler(fixture);
    Dashboard dashboard("fonts");
    auto& io = ImGui::GetIO();
    io.DisplaySize = {800, 600};
    io.IniFilename = nullptr;
    auto frame = [&](const char* save = nullptr) {
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui::NewFrame();
        check(dashboard.draw(sampler), "unexpected exit");
        ImGui::Render();
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
        if (save && std::getenv("SILICON_TEST_FRAMES"))
            check(SDL_SaveBMP(surface, save) == 0, "screenshot write failed");
    };
    auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
    };
    auto limit = Clock::now()+5s;
    while (sampler.snapshot()->capture.sensors.empty()) {
        check(Clock::now() < limit, "fixture missing");
        std::this_thread::sleep_for(10ms);
    }
    press(ImGuiKey_5);
    press(ImGuiKey_M);
    press(ImGuiKey_D);
    frame("stress.bmp");
    press(ImGuiKey_6);
    frame("hardware.bmp");
    press(ImGuiKey_P);
    constexpr std::array<Uint32, 6> solid{0xff0000, 0x00ff00, 0x0000ff, 0xffffff, 0, 0x808080};
    for (int i = 0; i < 6; ++i) {
        frame();
        auto pixel = static_cast<Uint32*>(surface->pixels);
        check(std::all_of(pixel, pixel+800*600, [&](auto value) { return (value & 0xffffff) == solid[i]; }),
              "pixel field not solid");
        SDL_Event click{};
        click.type = SDL_MOUSEBUTTONDOWN;
        check(dashboard.event(i%2 ? click : stroke(SDL_SCANCODE_SPACE)), "pixel input leaked");
    }
    press(ImGuiKey_K);
    for (auto code : {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_A, SDL_SCANCODE_E, SDL_SCANCODE_1, SDL_SCANCODE_KP_7})
        check(dashboard.event(stroke(code)), "keyboard shortcut leaked");
    frame("keyboard.bmp");
    check(dashboard.event(stroke(SDL_SCANCODE_ESCAPE)), "keyboard escape leaked");
    frame();
    dashboard.event(stroke(SDL_SCANCODE_ESCAPE, SDL_KEYUP));
    frame();
    press(ImGuiKey_Y);
    press(ImGuiKey_L);
    limit = Clock::now()+5s;
    while (dashboard.animating()) {
        check(Clock::now() < limit, "audio did not drain");
        std::this_thread::sleep_for(50ms);
        frame();
    }
    press(ImGuiKey_N);
    frame("observations.bmp");
    // Check the exported pair, including the intentional disagreement between
    // successful playback and an operator who reported a failed speaker.
    std::ostringstream output;
    struct Restore {
        std::streambuf* stream;
        ~Restore() { std::cout.rdbuf(stream); }
    } restore{std::cout.rdbuf(output.rdbuf())};
    press(ImGuiKey_E);
    while (dashboard.animating()) {
        check(Clock::now() < limit+5s, "report did not finish");
        std::this_thread::sleep_for(20ms);
        frame();
    }
    const std::string marker = "Report saved in ";
    const auto log = output.str();
    check(log.starts_with(marker) && log.ends_with('\n'), "missing report path");
    const std::filesystem::path folder(log.substr(marker.size(), log.size()-marker.size()-1));
    check(folder.filename().string().starts_with("capture-"), "unexpected capture name");
    for (auto name : {"report.json", "report.html"}) {
        std::ifstream file(folder / name);
        std::string text(std::istreambuf_iterator<char>(file), {});
        for (auto field : {"Unique keys", "Left playback", "Played", "Left observation", "Fail", "Run status"})
            check(text.find(field) != text.npos, "missing verification field");
        std::filesystem::remove(folder/name);
    }
    std::filesystem::remove(folder);
}
} // namespace

int main(int argc, char** argv) try {
    check(argc == 2, "fixture path");
    deadlines();
    keyboard();
    tones();
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    check(SDL_Init(SDL_INIT_TIMER) == 0, "timer unavailable");
    auto surface = SDL_CreateRGBSurfaceWithFormat(0, 800, 600, 32, SDL_PIXELFORMAT_ARGB8888);
    check(surface != nullptr, "no surface");
    auto renderer = SDL_CreateSoftwareRenderer(surface);
    check(renderer != nullptr, "no software renderer");
    ImGui::CreateContext();
    check(ImGui_ImplSDLRenderer2_Init(renderer), "no ImGui renderer");
    draw({argv[1]}, surface, renderer);
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
