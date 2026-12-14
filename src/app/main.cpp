#include "ui/dashboard.hpp"
#include "report/export.hpp"

#include <SDL.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {
using namespace siliconoscopy;

struct Session {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    bool platformReady = false;
    bool rendererReady = false;

    void open() {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) < 0) throw std::runtime_error(SDL_GetError());
        window = SDL_CreateWindow("Siliconoscopy", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  1180, 760, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        if (!window) throw std::runtime_error(SDL_GetError());
        SDL_SetWindowMinimumSize(window, 760, 540);
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        if (!renderer) throw std::runtime_error(SDL_GetError());
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        platformReady = ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
        rendererReady = platformReady && ImGui_ImplSDLRenderer2_Init(renderer);
        if (!rendererReady) throw std::runtime_error("Could not initialize the ImGui SDL2 backends");
        SDL_RendererInfo info{};
        SDL_GetRendererInfo(renderer, &info);
        std::cout << "Video " << SDL_GetCurrentVideoDriver() << ", renderer " << info.name << std::endl;
    }

    ~Session() {
        if (rendererReady) ImGui_ImplSDLRenderer2_Shutdown();
        if (platformReady) ImGui_ImplSDL2_Shutdown();
        if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }
};

void run(const Source& source) {
    using namespace std::chrono;
    Session session;
    session.open();
    std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
    if (!base) throw std::runtime_error(SDL_GetError());
    Sampler sampler(source);
    Dashboard dashboard(std::filesystem::path(base.get()) / "fonts");
    dashboard.setWindow(session.window);

    bool running = true;
    auto lastInput = Clock::now();
    while (running) {
        // Static tables update once per second. Sleep between redraws, but wake on input.
        const bool idle = !dashboard.animating() && Clock::now() - lastInput > 500ms;
        SDL_Event event;
        bool pending = idle ? SDL_WaitEventTimeout(&event, 100) : SDL_PollEvent(&event);
        const auto start = Clock::now();
        if (pending) lastInput = start;
        while (pending) {
            if (!dashboard.event(event)) ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT ||
                (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE)) return;
            pending = SDL_PollEvent(&event);
        }
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        running = dashboard.draw(sampler);
        ImGui::Render();
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        SDL_RenderSetScale(session.renderer, scale.x, scale.y);
        SDL_SetRenderDrawColor(session.renderer, 15, 20, 24, 255);
        SDL_RenderClear(session.renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), session.renderer);
        SDL_RenderPresent(session.renderer);
        std::this_thread::sleep_until(start + microseconds(16667));
    }
}
} // namespace

int main(int argc, char** argv) {
    using namespace siliconoscopy;
    const bool exportOnly = argc > 1 && std::string_view(argv[argc - 1]) == "--report";
    const int count = argc - (exportOnly ? 1 : 0);
    Source source;
    if (count == 3 && std::string_view(argv[1]) == "--fixtures") {
        source.root = argv[2];
    } else if (count == 2 && std::string_view(argv[1]) == "--live") {
#ifdef __linux__
        source = {"/", false};
#else
        std::cerr << "Live collection requires Linux. Use --fixtures tests/fixtures/laptop on macOS.\n";
        return 2;
#endif
    } else {
        std::cerr << "Usage: siliconoscopy (--live | --fixtures <directory>) [--report]\n";
        return 2;
    }
    try {
        if (!std::filesystem::is_directory(source.root)) throw std::runtime_error("Input directory unavailable");
        if (exportOnly) std::cout << report::save(collect(source)).string() << '\n';
        else run(source);
    } catch (const std::exception& error) {
        std::cerr << "Siliconoscopy: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
